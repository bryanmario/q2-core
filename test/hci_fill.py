#!/usr/bin/env python3
"""The fill loop's longer wait (hci_fill_wait, patch/peq_player.c) in the real hciplayer (hci_emu.py).

The main thread sleeps once a period, 32 times a second, not stock's 63, each write when it was, and with demo's
DARK_FILE at 1 about 8 times.
It writes the same bytes as on the stock sleep, FLAC and MP3, on the jacks and Bluetooth, through a gapless change and
a track shorter than one wait. A pause, a next, a stop, a seek and ReplayGain sent at any point of the wait are acted on
no later than on the stock sleep, the longest and on average, a ring that stops draining is given up on as soon, the
ring never gets below 340 ms, and the flag going back to 0 (a screen turned on, a track's end) or a ring that isn't the
500 ms one (96 kHz) leaves the short sleep.
Usage: test/hci_fill.py BUILD_DIR"""
import pathlib, shutil, struct, subprocess, sys
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]/'tools'))
from build import symbols
from peq import FILL_WAIT
from hci_emu import Emu, PCM

build = pathlib.Path(sys.argv[1]).resolve()
work, root, aud = build/'hci_fill', build/'hci_fill'/'root', build/'hci_fill'/'aud'
AUTH, WAY, SEEK, USEC_SLEEP, STUCK = 0x430884, 0xb12294, 0xb12080, 0x4a5820, 0x42f61c
SET_GAIN = 0x4282c0  # the replaygain filter's setup, which the loop calls before its next write
ps = symbols(build/'peq'/'peq.elf')
FILES = {'a.flac': (44100, 4, ['-c:a', 'flac', '-sample_fmt', 's16']), 'b.flac': (44100, 2, ['-c:a', 'flac', '-sample_fmt', 's16']), 'a.mp3': (44100, 4, ['-c:a', 'libmp3lame', '-b:a', '320k']),
         'b.mp3': (44100, 2, ['-c:a', 'libmp3lame', '-b:a', '320k']), 't.flac': (44100, .06, ['-c:a', 'flac', '-sample_fmt', 's16']),
         'a24.flac': (44100, 3, ['-c:a', 'flac', '-sample_fmt', 's32', '-bits_per_raw_sample', '24']),
         'h.flac': (96000, 3, ['-c:a', 'flac', '-sample_fmt', 's32', '-bits_per_raw_sample', '24'])}

# the jacks' DMA caps the ring at 16384 frames from 96 kHz on
PCM.buffer_frames = property(lambda p: 16384 if p.rate >= 96000 else p.rate * p.buffer_us // 1000000)


def setup():
    aud.mkdir(parents=True, exist_ok=True)
    subprocess.run(['unsquashfs', '-no-progress', '-d', root, '-f', build/'stock.squashfs', 'lib', 'usr/lib'], check=True, stdout=subprocess.DEVNULL)
    for seed, (name, (rate, seconds, args)) in enumerate(FILES.items(), 1):
        subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'lavfi', '-i', f'anoisesrc=d={seconds}:c=pink:r={rate}:seed={seed}:a=0.4', '-ac', '2',
                        *args, aud/name], check=True)


class Player:
    def __init__(self, dark, way=0):
        """dark: demo's word, or None for stock's sleep in place of ours."""
        for name in 'mnt_data_peq-active', 'tmp_q2xfade', 'tmp_q2press', 'tmp_q2dark':
            (work/'tmp'/name).unlink(missing_ok=True)
        self.e = e = Emu(build/'peq'/'hciplayer', root, work, log=work/'player.log', fsmap={'/mnt/mmc': str(aud)})
        (e.tmp/'tmp_q2dark').write_bytes(struct.pack('<i', dark or 0))
        if dark is None: e.w32(FILL_WAIT[0], FILL_WAIT[1])
        e.hook_fn(AUTH, lambda e: 0)
        e.alsa_active = True
        self.out, self.low, self.wakes, self.writes = bytearray(), 1 << 30, 0, []
        e.on_write, self.gains = self.wrote, []
        e.watch_fn(SET_GAIN, lambda e: self.gains.append(e.clock))
        e.watch_fn(USEC_SLEEP if dark is None else ps['hci_fill_wait'], lambda e: setattr(self, 'wakes', self.wakes + 1))
        self.run(.3)
        e.w32(WAY, way)
    def wrote(self, e, data, frames, pcm):
        self.out += data
        self.writes.append(e.clock)
        self.low = min(self.low, pcm.fill)
    def run(self, s): self.e.run(until=(self.e.clock - 10**12) / 1e9 + s)
    def until(self, done, limit=1, step=.0005):
        end = self.e.clock + int(limit * 1e9)
        while not done():
            assert self.e.clock < end, 'timed out'
            self.run(step)
        return self.e.clock
    def loud(self):
        for command in '{mcl-setvol\\%d}' % (100 << 8 | 100), '{mcl-softvolflag\\1}':  # Bluetooth writes zeros without a volume
            self.e.send_cmd(command)
        self.run(.05)
    def song(self, name): self.e.send_cmd('{set-songurl\\/mnt/mmc/%s|ss=0|0|0|1|0|90}' % name)


def whole(dark, first, second=None, way=0, eq=False):
    p = Player(dark, way)
    if way: p.loud()
    p.song(first)
    if eq:
        p.run(.2)
        p.e.send_cmd('{mcl-seteq\\0|0|0|0|0|0|0|0|0|0|1}')
    if second:
        p.run(.3)
        p.e.send_cmd('{set-gapless\\/mnt/mmc/%s|ss=0|0|0|1|90}' % second)
    seconds = FILES[first][1] + (FILES[second][1] if second else 0)
    if seconds > 2:
        p.run(1)
        p.low, wakes = 1 << 30, p.wakes
        p.run(1)
        rate, low = p.wakes - wakes, p.low / p.e.pcm.rate
    else:
        rate = low = None
    p.run(max(seconds - 1, .5))
    return bytes(p.out), rate, low, [t / 1e6 for t in p.writes]


setup()
for first, second, way, eq in (('a.flac', 'b.flac', 0, 0), ('a.mp3', 'b.mp3', 0, 1), ('a.flac', None, 1, 1), ('a24.flac', None, 0, 1), ('t.flac', None, 0, 0),
                               ('a.flac', 't.flac', 0, 0)):
    stock, lit, dark = (whole(d, first, second, way, eq) for d in (None, 0, 1))
    seconds = FILES[first][1] + (FILES[second][1] if second else 0)
    assert len(lit[0]) >= seconds * 44100 * 4 * .97, (first, len(lit[0]))
    assert stock[0] == lit[0] == dark[0] and any(lit[0][-80000:]), (first, second, way, len(stock[0]), len(lit[0]), len(dark[0]))
    if lit[1]:
        assert dark[1] <= 9 and lit[1] <= 33 and stock[1] > 50, (first, stock[1], lit[1], dark[1])
        assert lit[2] >= stock[2] - .002, (first, stock[2], lit[2])
        # With the screen on each write is when it was, but for those stock's first sleep was just enough for (at
        # Bluetooth's 48 frames a ms this clock of whole ms meets more of them)
        apart = sorted(abs(a - b) for a, b in zip(stock[3], lit[3], strict=True))
        assert (way or apart[len(apart) * 95 // 100] <= 1) and apart[-1] <= 11, (first, apart[-10:])
        assert dark[2] >= .340, (first, dark[2])
    print(f'{first} {second or ""} way {way}: {len(lit[0])} bytes the same; wakes a second: stock {stock[1]}, lit {lit[1]}, dark {dark[1]}; least s in the ring {stock[2]}, {lit[2]}, {dark[2]}')
lit, dark = whole(0, 'h.flac'), whole(1, 'h.flac')
assert lit == dark, (lit[1:3], dark[1:3])
print(f'96 kHz: the same dark, {dark[1]} wakes a second')


def latency(dark, command, done):
    """The longest and the mean from a command, sent at 12 points 13 ms apart (2.6 ms of a period), to what it does."""
    took = []
    for i in range(12):
        p = Player(dark)
        p.song('a.flac')
        p.run(1 + i * .013)
        at = p.e.clock
        p.e.send_cmd(command)
        took.append((p.until(lambda: done(p, at)) - at) / 1e6)
    return max(took), sum(took) / len(took)
for name, command, done in (
        ('pause', '{mcl-pause\\null}', lambda p, at: p.e.pcm.state == 6),
        ('ReplayGain', '{mcl-replaygain\\1}', lambda p, at: p.gains and p.writes[-1] >= p.gains[-1] >= at),
        ('seek', '{mcl-seek\\2}', lambda p, at: p.e.r32(SEEK) == 0 and any(k in ('pcm_drop', 'pcm_prepare') for t, k, _ in p.e.events if t >= at)),
        ('another song', '{set-nexturl\\/mnt/mmc/b.flac|ss=0|0|0|0|0|90}', lambda p, at: any(k in ('pcm_drop', 'pcm_prepare', 'pcm_close') for t, k, _ in p.e.events if t >= at)),
        ('stop', '{mcl-stop\\null}', lambda p, at: any(k in ('pcm_drop', 'pcm_close') for t, k, _ in p.e.events if t >= at))):
    stock, lit, dark = (latency(d, command, done) for d in (None, 0, 1))
    print(f'{name}: at most {stock[0]:.1f} ms on the stock sleep, lit {lit[0]:.1f}, dark {dark[0]:.1f}; mean {stock[1]:.1f}, {lit[1]:.1f}, {dark[1]:.1f}')
    for ours in lit, dark: assert ours[0] <= stock[0] + 2.5 and ours[1] <= stock[1] + 1.5, (name, stock, lit, dark)  # as the points fall on a period


def stuck(dark):
    """When the loop gives up on a ring that stops draining (a Bluetooth link gone), three times, in ms."""
    p = Player(dark, 1)
    p.loud(), p.song('a.flac'), p.run(1.01)
    at, gave, pcm = p.e.clock, [], p.e.pcm
    pcm.sync()
    def still():
        pcm.t = p.e.clock
        return pcm.fill
    pcm.sync = still
    p.e.watch_fn(STUCK, lambda e: gave.append((e.clock - at) / 1e6))
    p.run(1.2)
    return gave[:3]
stock, lit, dark = (stuck(d) for d in (None, 0, 1))
print('a ring that stops: given up on after', *(' '.join(f'{t:.0f}' for t in x) + ' ms' for x in (stock, lit, dark)))
assert lit[2] <= stock[2] + 12 and dark[2] <= stock[2] + 130, (stock, lit, dark)

# The flag back to 0 mid-track: the wait under way ends by itself, and one period from there.
p = Player(1)
p.song('a.flac')
p.run(1)
address = p.e.r32(ps['hci_fill_wait.dark'])
assert p.e.r32(address) == 1
p.e.w32(address, 0)
p.run(.2)
wakes = p.wakes
p.run(1)
assert p.wakes - wakes > 28, p.wakes - wakes
print('PASS')
