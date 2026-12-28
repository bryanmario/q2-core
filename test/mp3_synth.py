#!/usr/bin/env python3
"""MP3s in the real hciplayer (hci_emu.py) with its synthesis on the SIMD unit (patch/mp3_synth.c), against the same
player without the unit, where the firmware's own libmad does it: every sample that reaches the output, through broken
frames, a seek, a preloaded change and a crossfade's two decoders. And the unit's self-test: a filter that is wrong by
one bit is never used. And that no vector lies across an edge on the stack, which gives the same sound but can trap.
Usage: test/mp3_synth.py BUILD_DIR"""
import pathlib, random, re, shutil, struct, subprocess, sys
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]/'tools'))
from build import symbols
from hci_emu import Emu
from peq import MP3_SYNTH

build = pathlib.Path(sys.argv[1]).resolve()
work = build/'mp3_synth'
root, aud = work/'root', work/'aud'
syms = symbols(build/'peq'/'peq.elf')
failures = []


def check(ok, what):
    print(('ok   ' if ok else 'FAIL ') + what, flush=True)
    failures.extend([] if ok else [what])


def setup():
    shutil.rmtree(work, ignore_errors=True)
    aud.mkdir(parents=True)
    subprocess.run(['unsquashfs', '-no-progress', '-d', root, '-f', build/'stock.squashfs', 'lib', 'usr/lib'], check=True, stdout=subprocess.DEVNULL)
    def mp3(name, rate, channels, gain, *options):
        source = f'anoisesrc=d=3:c=pink:r={rate}:seed=3:a=0.5,volume={gain},tremolo=f=5:d=0.9'
        subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i', source, '-ac', str(channels), *options, aud/name], check=True)
    mp3('stereo.mp3', 44100, 2, 1, '-c:a', 'libmp3lame', '-b:a', '320k')
    mp3('loud.mp3', 48000, 2, 9, '-c:a', 'libmp3lame', '-q:a', '0')
    mp3('mono.mp3', 32000, 1, 1, '-c:a', 'libmp3lame', '-b:a', '64k')
    mp3('low.mp3', 22050, 2, 1, '-c:a', 'libmp3lame', '-b:a', '56k')
    mp3('two.mp3', 44100, 2, 1, '-f', 'mp2', '-c:a', 'mp2', '-b:a', '192k')
    broken, r = bytearray((aud/'stereo.mp3').read_bytes()), random.Random(4)
    for _ in range(60): broken[r.randrange(4000, len(broken))] ^= 1 << r.randrange(8)
    del broken[60000:60700]
    (aud/'broken.mp3').write_bytes(broken)


def play(msa, *steps, spoil=False):
    """What reached the output over the steps, whether ours was in use, and how many frames libmad's filter did."""
    e = Emu(build/'peq'/'hciplayer', root, work, log=work/'player.log', fsmap={'/mnt/mmc': str(aud)}, msa=msa)
    e.hook_fn(0x430884, lambda e: 0)  # the licence check
    (e.tmp/'mnt_data_peq-active').unlink(missing_ok=True)
    (e.tmp/'tmp_q2xfade').write_bytes(struct.pack('<i', 0))
    if msa: e.split_ours(build/'peq'/'peq.elf', 'dct_slots')
    if spoil: e.w32(syms['window'] + 4 * (16 * 9 + 5), e.r32(syms['window'] + 4 * (16 * 9 + 5)) + 1)
    pcm, stock = bytearray(), [0]
    e.on_write = lambda e, data, n, p: pcm.extend(data)
    e.alsa_active = True
    e.watch_fn(0xadce00, lambda e: stock.__setitem__(0, stock[0] + 1))  # mad_synth_frame's stub in hciplayer
    e.watch_fn(syms['peq_lib_mad_synth_frame'], lambda e: stock.__setitem__(0, stock[0] + 1))
    def run(s): e.run(until=(e.clock - 10**12) / 1e9 + s)
    run(.3)
    for step in steps:
        if isinstance(step, float): run(step)
        elif isinstance(step, int): (e.tmp/'tmp_q2xfade').write_bytes(struct.pack('<i', step))
        else: e.send_cmd(step)
    return bytes(pcm), e.r32(syms['state']), stock[0]


def spills():
    """The payload's functions that keep vectors on the stack without putting it on a vector's edge."""
    off, name, moved, some = set(), '', False, 0
    for line in subprocess.check_output(['llvm-objdump', '-d', '--no-show-raw-insn', '--mattr=+msa', build/'peq'/'peq.elf'], text=True).splitlines():
        if m := re.match(r'[0-9a-f]+ <(.*)>:', line): name, moved = m[1], False
        elif re.search(r'\sand\s+\$sp, \$sp', line): moved = True
        elif re.search(r'\s(ld|st)\.[bhwd]\s.*\(\$sp\)', line):
            some += 1
            if not moved: off.add(name)
    return some, sorted(off)


def song(name): return '{set-songurl\\/mnt/mmc/%s|ss=0|0|0|1|0|90}' % name
def then(name): return '{set-gapless\\/mnt/mmc/%s|ss=0|0|0|1|90}' % name


def same(what, *steps):
    (theirs, off, frames), (ours, on, few) = play(False, *steps), play(True, *steps)
    check(off == 2 and frames > 50, f'{what}: without the unit libmad does it ({frames} frames)')
    check(on == 1 and few == 3, f"{what}: with it ours does, but for the self-test's three ({few})")
    check(ours == theirs and any(ours), f'{what}: {len(ours)} bytes out, the same ({len(theirs)})')


setup()
for name in ('stereo.mp3', 'loud.mp3', 'mono.mp3', 'low.mp3', 'two.mp3', 'broken.mp3'): same(name, song(name), 4.0)
same('a preloaded change, then a seek', song('stereo.mp3'), 1.0, then('broken.mp3'), 3.2, '{mcl-seek\\1}', 3.0)
same('a crossfade', 1000, song('stereo.mp3'), 1.0, then('two.mp3'), 5.0)
theirs, ours = play(False, song('stereo.mp3'), 2.0), play(True, song('stereo.mp3'), 2.0, spoil=True)
check(ours[1] == 2 and ours[0] == theirs[0] and ours[2] > 50, 'a filter off by one bit fails the self-test, and libmad plays')
some, off = spills()
check(some > 50 and not off, f"vectors on the stack sit on a vector's edge ({some} places; not in {off})")
if failures: sys.exit(f'{len(failures)} failed')
print('mp3_synth: all passed')
