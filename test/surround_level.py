#!/usr/bin/env python3
"""A mono song between two stereo ones with Real Surround Sound on and off, through the built hciplayer in real MIPS.

The room takes stereo only (patch/surround.c); peq_player.c's sur_level brings a song it can't take down to a song in it.
Here the same music, in the middle, is a stereo file, a mono file and a stereo file again, joined by real preloads, as
FLAC and as MP3, on the jacks and over Bluetooth's 48 kHz; and stereo at 32 kHz, a rate with no room. Off, what comes
out is the file, sample for sample (FLAC on the jacks), and the three are equally loud. On, they still are; and on the
jacks the mono file is itself at 0.543 from its first sample to its last, so nothing ramps or ticks at a join.
Usage: test/surround_level.py BUILD_DIR   (about half a minute; ffmpeg and lame make the files)"""
import array, concurrent.futures, math, os, pathlib, shutil, struct, subprocess, sys, tempfile
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from hci_emu import Emu

ROOT = pathlib.Path(__file__).resolve().parents[1]
AUTH, OUTPUT_WAY = 0x430884, 0xb12294
RATE, SECONDS, LEVEL = 44100, 2, 0.543
N = RATE * SECONDS


def ffmpeg(*args): subprocess.check_call(['ffmpeg', '-v', 'error', '-y', *map(str, args)])


def generate(d):
    for name, rate, seed in ('m', RATE, 1), ('r', 32000, 2):
        ffmpeg('-f', 'lavfi', '-i', f'anoisesrc=d={SECONDS + 1}:c=pink:r={rate}:seed={seed}:a=0.3', '-ac', 1,
               '-af', f'atrim=end_sample={rate * SECONDS}', '-c:a', 'pcm_s16le', d/f'{name}.wav')
    # both sides the mono file's own samples: ffmpeg's -ac 2 is a copy, pan says so
    ffmpeg('-i', d/'m.wav', '-af', 'pan=stereo|c0=c0|c1=c0', '-c:a', 'pcm_s16le', d/'s.wav')
    ffmpeg('-i', d/'r.wav', '-af', 'pan=stereo|c0=c0|c1=c0', '-c:a', 'flac', d/'r32.flac')
    for name in 's', 'm':
        ffmpeg('-i', d/f'{name}.wav', '-c:a', 'flac', d/f'{name}.flac')
        subprocess.check_call(['lame', '--quiet', '-q', '2', '-b', '256', *(['-m', 'm'] if name == 'm' else []), d/f'{name}.wav', d/f'{name}.mp3'])
        shutil.copy(d/f'{name}.flac', d/f'{name}2.flac'), shutil.copy(d/f'{name}.mp3', d/f'{name}2.mp3')


def play(build, work, songs, way, on, fade=0):
    """The songs joined; [(rate, channels, left samples)] a stretch of one kind each, in 16-bit steps."""
    tmp = pathlib.Path(tempfile.mkdtemp(prefix='run-', dir=work))
    assets = ROOT/'assets/surround'
    e = Emu(build/'peq/hciplayer', work/'root', tmp, log=tmp/'log', msa=True, fsmap={
        '/mnt/mmc': str(work/'aud'), **{f'/etc/surround-{r}.wav': str(assets/f'surround-{r}.wav') for r in (44100, 48000)}})
    (e.tmp/'tmp_q2surround').write_bytes(struct.pack('<i', on))
    if fade: (e.tmp/'tmp_q2xfade').write_bytes(struct.pack('<i', fade))
    e.hook_fn(AUTH, lambda e: 0)
    e.alsa_active = True
    if any(s.endswith('.mp3') for s in songs):  # one block of it is longer than this emulator can translate whole
        e.split_ours(str(build/'peq/peq.elf'), 'dct_slots')
    chunks = []
    e.on_write = lambda e, data, n, p: chunks.append((p.rate, p.ch, p.fmt, data))
    def run(s): e.run(until=(e.clock - 10**12) / 1e9 + s)
    run(.3)
    e.w32(OUTPUT_WAY, way)
    if way:
        for c in '{mcl-setvol\\%d}' % (100 << 8 | 100), '{mcl-softvolflag\\1}': e.send_cmd(c)
        run(.05)
    first, *rest = songs
    e.send_cmd('{set-songurl\\/mnt/mmc/%s|ss=0|0|0|1|0|90}' % first)
    run(.05)
    e.send_cmd('{mcl-seteq\\0|0|0|0|0|0|0|0|0|0|1}')
    for song in rest:
        e.send_cmd('{set-gapless\\/mnt/mmc/%s|ss=0|0|0|1|90}' % song)
        run(SECONDS)
    idle = 0
    for _ in range(80):
        n = len(chunks)
        run(.1)
        idle = idle + 1 if len(chunks) == n else 0
        if idle >= 8: break
    out = []
    for rate, ch, fmt, data in chunks:
        a = array.array('h' if fmt == 2 else 'i', data)
        k = 1 if fmt == 2 else 1 / 65536
        assert fmt in (2, 10), fmt
        if not out or out[-1][:2] != (rate, ch): out.append((rate, ch, []))
        out[-1][2].extend(a[::ch] if k == 1 else (x * k for x in a[::ch]))
    return out


def level(x): return 10 * math.log10(max(sum(v * v for v in x) / max(len(x), 1), 1e-9))


def case(args):
    build, work, kind, way, on = args
    lines, bad = [], []
    def check(name, ok, got):
        lines.append(f'  {"ok  " if ok else "FAIL"} {name}: {got}')
        if not ok: bad.append(name)
    where = f'{kind} {"Bluetooth" if way else "jacks"} {"on" if on else "off"}'
    if kind == 'r32':
        out = play(build, work, ['r32.flac'], way, on)
        x = [v for _, _, part in out for v in part]
        src = array.array('h', (work/'aud/r.wav').read_bytes()[-32000 * SECONDS * 2:])
        want = LEVEL if on else 1
        # The filter comes in with what is decoded after the command, 0.55 s in (the buffer is half a second): from a second on
        off = max(abs(v - s * want) for v, s in zip(x[32000:], src[32000:]))
        check(f'{where}: {want} of the file', len(x) == len(src) and off <= (1 if on else 0), f'{len(x)} frames, off by at most {off:.2f}')
        return lines, bad
    if kind == 'fade':
        # Half a second of Crossfade at each change: on against off, every tenth of a second, joins and all.
        x, y = ([v for _, _, part in play(build, work, ['s.flac', 'm.flac', 's2.flac'], way, on, 500) for v in part] for on in (0, 1))
        w = RATE // 10
        down = [level(y[i:i + w]) - level(x[i:i + w]) for i in range(RATE, len(x) - w, w)]  # the filter is in by a second
        check('fade: faded, and as long on as off', len(x) == len(y) and len(x) < 3 * N - RATE // 2, f'{len(x)} and {len(y)} frames of {3 * N}')
        check('fade: down by the same all through', max(abs(d + 5.3) for d in down) < 1.5, f'{min(down):.2f} to {max(down):.2f} dB')
        return lines, bad
    out = play(build, work, [f's.{kind}', f'm.{kind}', f's2.{kind}'], way, on)
    x = [v for _, _, part in out for v in part]
    n = N * out[0][0] // RATE
    check(f'{where}: three whole songs', abs(len(x) - 3 * n) <= 40, f'{len(x)} frames of {3 * n}, {[(r, c, len(p)) for r, c, p in out]}')
    half = n // 2
    a, b, c = level(x[half:n]), level(x[n + half:2 * n]), level(x[2 * n + half:3 * n])  # the same half of the same music
    check(f'{where}: mono as loud as stereo', abs(b - a) < (.5 if on else .05) and abs(b - c) < (.5 if on else .05), f'{a:.2f}, {b:.2f}, {c:.2f} dB')
    if kind == 'flac' and not way:
        src = array.array('h', (work/'aud/m.wav').read_bytes()[-2 * N:])
        want = LEVEL if on else 1
        off = max(abs(v - s * want) for v, s in zip(x[N:2 * N], src))
        check(f'{where}: mono is the file at {want}, first sample to last', off <= (1 if on else 0), f'off by at most {off:.2f}')
        if not on:
            check(f'{where}: stereo is the file', x[:N] == list(src) and x[2 * N:3 * N] == list(src), 'compared')
    return lines, bad


def main():
    build = pathlib.Path(sys.argv[1])
    work = pathlib.Path(tempfile.mkdtemp(prefix='level-', dir=build))
    try:
        subprocess.check_call(['unsquashfs', '-q', '-n', '-d', work/'root', build/'stock.squashfs', 'lib', 'usr/lib', 'usr/bin/hciplayer'], stdout=subprocess.DEVNULL)
        (work/'aud').mkdir()
        generate(work/'aud')
        cases = [(build, work, kind, way, on) for kind in ('flac', 'mp3') for way in (0, 1) for on in (0, 1)] + [(build, work, 'r32', 0, on) for on in (0, 1)] + [(build, work, 'fade', 0, None)]
        failed = []
        with concurrent.futures.ProcessPoolExecutor(min(5, os.cpu_count() or 1)) as pool:
            for lines, bad in pool.map(case, cases):
                print('\n'.join(lines), flush=True)
                failed += bad
    finally:
        shutil.rmtree(work, ignore_errors=True)
    if failed:
        print(f'surround_level: {len(failed)} FAILED: {failed}')
        sys.exit(1)
    print('surround_level: mono and 32 kHz songs level with the room, on and off, FLAC and MP3, jacks and Bluetooth')


if __name__ == '__main__':
    main()
