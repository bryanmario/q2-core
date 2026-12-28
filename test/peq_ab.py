#!/usr/bin/env python3
"""A/B: two builds of patch/peq.c's DSP give the same bits, output and filter memory, block after block.

Both builds get the same presets (3EQ, ten bands, one band, odd and even counts, 30 bands, left- and right-only bands,
a one-channel band past Nyquist, a band draining at 0 dB), at 1, 2, 6 and 8 channels, the same random audio with
NaN, infinities, denormals and huge values mixed in, in blocks of 1 to 4,096 frames (not only multiples of 64), with
memory carried across blocks, and the same edits between blocks (a band's gain, to 0 dB too, bypass on and off, a new
preset), so blocks go from steady to ramping to steady again. After every call the output floats and the whole
peq_dsp must be byte-for-byte equal.

  test/peq_ab.py host OLD_PEQ_C NEW_PEQ_C [CC_FLAG...]   two host (x86) builds, by default at -O0 and at -O2
  test/peq_ab.py mips OLD_BUILD NEW_BUILD                 two built players (BUILD/peq/hciplayer) under Unicorn,
                                                          and the instructions a settled block takes in each
  test/peq_ab.py msa OLD_BUILD NEW_BUILD                  the same with NEW_BUILD's EQ on the SIMD unit (patch/peq_msa.c);
                                                          one build twice sets it against its own plain C
"""
import ctypes as C
import math
import pathlib
import random
import struct
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
BANDS, PRESET, DSP = 30, 992, 15720  # PEQ_BANDS, sizeof(peq_preset), sizeof(peq_dsp) (no pointers: same on both)
PK, LS, HS = 0, 1, 2
SPECIAL = (math.nan, -math.nan, math.inf, -math.inf, -0.0, 1e-45, -1e-40, 1.2e-38, 3.4e38, -3.4e38, 1e30)
TEN = [(PK, f, g, 1.41) for f, g in zip((31, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000),
                                        (3, 2.5, -1, -2, 1.5, -3, 2, 4, -2.5, 3.5))]
EQ3 = [(LS, 155, 4, .707), (PK, 900, -3, .707), (HS, 5000, 5, .707)]
FRAMES = (1, 2, 63, 64, 65, 127, 128, 129, 191, 300, 77, 1000, 1023, 1024, 1025, 4096)


def preset(bands, preamp=-4.0, balance=0.0, automatic=2, bypass=0):
    """A peq_preset's bytes; bands: (type, frequency, gain, q[, enabled 1 both, 2 left, 3 right])."""
    data = bytearray(PRESET)
    struct.pack_into('<iid', data, 0, len(bands), bypass, preamp)
    for i, b in enumerate(bands):
        struct.pack_into('<iiddd', data, 16 + 32 * i, b[4] if len(b) > 4 else 1, b[0], b[1], b[2], b[3])
    struct.pack_into('<dii', data, 16 + 32 * BANDS, balance, automatic, 0)
    return bytes(data)


def scenarios(seed=547):
    """(preset bytes, rate, channels, steps): a step is ('block', frames, level) or ('edit', new preset bytes)."""
    rng = random.Random(seed)
    sides = [(PK, 10 ** rng.uniform(1.4, 4.3), rng.uniform(-12, 12), 1, on) for on in [2] * 3 + [3] * 3 + [1] * 4]
    thirty = [(PK, 31 * 1.26 ** i, rng.uniform(-12, 12), rng.uniform(.3, 4)) for i in range(BANDS)]
    fixed = [
        (EQ3, 44100, 2), (TEN, 48000, 2), (TEN, 44100, 1), (TEN, 44100, 6), (TEN[:1], 44100, 2), (TEN[:5], 44100, 2),
        (TEN[:2], 96000, 2), (thirty, 48000, 2), (sides, 44100, 2), (sides, 96000, 8),
        ([(PK, 1000, 6, 1, 2)], 44100, 2), ([(PK, 1000, 6, 1, 3)] + TEN[:4], 48000, 2),
        ([(PK, 18000, 6, 1, 3), (PK, 1000, 3, 1)], 32000, 2),  # a one-channel band past Nyquist: identity, listed
        ([(PK, 1000, 6, 1), (PK, 3000, 0, 1), (HS, 8000, -4, .7)], 44100, 2),  # the 0 dB band
        (EQ3, 22050, 2), (TEN, 8000, 2)]
    out = []
    for bands, rate, channels in fixed + [
            ([(rng.randrange(3), 10 ** rng.uniform(1.31, 4.3), rng.choice((0, rng.uniform(-24, 24))),
               rng.uniform(.1, 10), rng.choice((1, 1, 1, 2, 3))) for _ in range(rng.randrange(1, BANDS + 1))],
             rng.choice((8000, 22050, 44100, 48000, 96000)), rng.choice((1, 2, 2, 2, 6, 8))) for _ in range(24)]:
        bands = [list(b) for b in bands]
        start, steps = preset(bands), []
        for _ in range(28):
            x = rng.random()
            if x < .1:  # a band's gain, now and then to 0 dB: it drains, then leaves the list
                i = rng.randrange(len(bands))
                bands[i][2] = rng.choice((0, 0, rng.uniform(-24, 24)))
                steps.append(('edit', preset(bands, balance=rng.choice((0, 1.5, -2)))))
            elif x < .14:
                steps.append(('edit', preset(bands, bypass=1)))
            elif x < .18:
                steps.append(('edit', preset(bands)))  # back on, or the same preset again
            elif x < .2:  # a new preset with fewer bands: the dropped ones still drain
                bands = bands[:rng.randrange(1, len(bands) + 1)]
                steps.append(('edit', preset(bands)))
            else:
                steps.append(('block', rng.choice(FRAMES), rng.choice((.8, .5, 1e-3, 1e-6, 1e-9, 1e-30, 4.0))))
        out.append((start, rate, channels, steps))
    return out


class Host:
    def __init__(self, source, tmp, name, flags):
        so = tmp/f'{name}.so'
        subprocess.run(['cc', '-DPEQ_HOST', f'-DPEQ_ROOT="{tmp}/root"', *flags, '-Wall', '-Wextra', '-Werror',
                        '-Wno-unused-parameter', '-Wno-unused-result', '-shared', '-fPIC', '-I', str(ROOT/'patch'),
                        str(source), '-lm', '-o', str(so)], check=True)
        self.g = C.CDLL(str(so))
        self.d, self.p = C.create_string_buffer(DSP), C.create_string_buffer(PRESET)
        self.g.peq_update.restype = C.c_int

    def reset(self, p, rate, channels):
        C.memmove(self.p, p, PRESET)
        self.g.peq_reset(self.d, rate, channels, self.p)

    def update(self, p):
        C.memmove(self.p, p, PRESET)
        return self.g.peq_update(self.d, self.p)

    def process(self, audio, frames):
        buf = C.create_string_buffer(audio, len(audio))
        self.g.peq_process(self.d, buf, frames)
        return buf.raw

    def state(self): return self.d.raw


class Mips:
    def __init__(self, build, simd=False, spoil=False):
        sys.path.insert(0, str(ROOT/'tools'))  # tools/build.py, not test/build.py; test/mips.py is beside this file
        from build import symbols
        from mips import DONE, STUBS, HEAP, peq_lib, player, call
        from peq import PLAYER_BASE
        from unicorn import UC_HOOK_CODE
        from unicorn import mips_const as M
        out = pathlib.Path(build)/'peq'
        self.u, self.ps = player((out/'hciplayer').read_bytes(), simd), symbols(out/'peq.elf')
        self.run, self.UC_HOOK_CODE = call, UC_HOOK_CODE
        u, imports = self.u, {}
        for name, slot in peq_lib((out/'peq_imports.S').read_text()).items():
            imports[STUBS + 4 * len(imports)] = name
            u.mem_write(slot, struct.pack('<I', STUBS + 4 * (len(imports) - 1)))
        a = lambda n: u.reg_read((M.UC_MIPS_REG_A0, M.UC_MIPS_REG_A1, M.UC_MIPS_REG_A2)[n])
        d = lambda reg: struct.unpack('<d', struct.pack('<Q', u.reg_read(reg)))[0]
        ret = lambda x: u.reg_write(M.UC_MIPS_REG_F0, struct.unpack('<Q', struct.pack('<d', x))[0])

        def libc(u, address, size, _):
            n, result = imports[address], 0
            if n in ('memcpy', 'memmove'): u.mem_write(a(0), bytes(u.mem_read(a(1), a(2)))); result = a(0)
            elif n == 'memset': u.mem_write(a(0), bytes([a(1) & 255]) * a(2)); result = a(0)
            elif n in ('sin', 'cos', 'exp', 'log', 'sqrt', 'tan'): ret(getattr(math, n)(d(M.UC_MIPS_REG_F12)))
            elif n in ('open', 'close', 'free'): result = 3
            elif n == 'read': result = 16; u.mem_write(a(1), struct.pack('<4I', 16, 2, 0, 0))  # AT_HWCAP: MSA
            elif n == 'calloc': result, self.heap = self.heap, self.heap + (a(0) * a(1) + 15 & ~15)
            elif n == 'memcmp': result = int(u.mem_read(a(0), a(2)) != u.mem_read(a(1), a(2)))
            elif n == 'pow': ret(d(M.UC_MIPS_REG_F12) ** d(M.UC_MIPS_REG_F14))
            else: raise AssertionError(n)
            u.reg_write(M.UC_MIPS_REG_V0, result & 0xffffffff)
            u.reg_write(M.UC_MIPS_REG_PC, u.reg_read(M.UC_MIPS_REG_RA))
        u.hook_add(UC_HOOK_CODE, libc, begin=STUBS, end=STUBS + 0xfff)
        self.dsp, self.pre, self.buf, self.base = HEAP, HEAP + 0x10000, HEAP + 0x20000, PLAYER_BASE
        self.done, self.PC, self.heap = DONE, M.UC_MIPS_REG_PC, HEAP + 0x100000
        if simd:  # as at an EQ's first block: it asks the kernel, then takes the unit only if it gives the plain C's bits
            if spoil:  # one that rounds elsewhere, near silence alone
                at = bytes(u.mem_read(PLAYER_BASE, self.ps['__end'] - PLAYER_BASE)).index(struct.pack('<2d', 1e-18, 1e-18))
                u.mem_write(PLAYER_BASE + at, struct.pack('<2d', 4e-18, 4e-18))
            self.call('simd_start')
            assert struct.unpack('<I', u.mem_read(self.ps['peq_simd'], 4))[0] == (0 if spoil else self.ps['peq_msa'])

    def call(self, fn, *args):
        result = self.run(self.u, self.ps[fn], *args)
        assert self.u.reg_read(self.PC) == self.done, (fn, 'stopped before returning')  # not cut off by the count
        return result

    def reset(self, p, rate, channels):
        self.u.mem_write(self.pre, p)
        self.call('peq_reset', self.dsp, rate, channels, self.pre)

    def update(self, p):
        self.u.mem_write(self.pre, p)
        return self.call('peq_update', self.dsp, self.pre)

    def process(self, audio, frames, count=False):
        self.u.mem_write(self.buf, audio)
        steps = [0]
        if count:
            hook = self.u.hook_add(self.UC_HOOK_CODE, lambda *_: steps.__setitem__(0, steps[0] + 1),
                                   begin=self.base, end=self.ps['__end'] - 1)
        self.call('peq_process', self.dsp, self.buf, frames)
        if count:
            self.u.hook_del(hook)
            self.steps = steps[0]
        return bytes(self.u.mem_read(self.buf, len(audio)))

    def state(self): return bytes(self.u.mem_read(self.dsp, DSP))


def compare(a, b, seed=547):
    rng = random.Random(seed + 1)
    blocks = calls = 0
    for number, (p, rate, channels, steps) in enumerate(scenarios(seed)):
        a.reset(p, rate, channels), b.reset(p, rate, channels)
        assert a.state() == b.state(), (number, 'reset')
        for k, step in enumerate(steps):
            if step[0] == 'edit':
                assert a.update(step[1]) == b.update(step[1]), (number, k)
            else:
                _, frames, level = step
                audio = struct.pack(f'<{frames * channels}f', *(rng.choice(SPECIAL) if rng.random() < .01
                                                                 else level * rng.uniform(-1, 1)
                                                                 for _ in range(frames * channels)))
                assert a.process(audio, frames) == b.process(audio, frames), (number, k, 'output', frames, channels)
                blocks += 1
            calls += 1
            assert a.state() == b.state(), (number, k, 'peq_dsp')
    return blocks, calls


def bench(a, b):
    """Instructions a settled block of 1,024 frames takes in each build, a sample and channel."""
    rows = []
    for label, bands, channels in (('3EQ stereo', EQ3, 2), ('10-band stereo', TEN, 2), ('10-band mono', TEN, 1),
                                   ('10-band stereo, one left-only band', TEN[:9] + [(PK, 1000, 6, 1, 2)], 2)):
        audio = struct.pack(f'<{1024 * channels}f', *(0.5 * math.sin(0.031 * k) for k in range(1024 * channels)))
        got = []
        for m in (a, b):
            m.reset(preset(bands, preamp=-6.0), 44100, channels)
            for _ in range(3): m.process(audio, 1024)
            out = m.process(audio, 1024, count=True)
            got.append((m.steps, out, m.state()))
        assert got[0][1:] == got[1][1:], label
        rows.append((label, got[0][0], got[1][0], channels))
    return rows


if __name__ == '__main__':
    mode, old, new, *flags = sys.argv[1:]
    if mode == 'host':
        with tempfile.TemporaryDirectory(prefix='q2-peq-ab-') as tmp:
            tmp = pathlib.Path(tmp)
            for opt in ([flags] if flags else [['-O0'], ['-O2']]):
                blocks, calls = compare(Host(old, tmp, 'old', opt), Host(new, tmp, 'new', opt))
                print(f'host {" ".join(opt)}: {blocks} blocks, {calls} calls, output and peq_dsp bit for bit the same')
    else:
        a, b = Mips(old), Mips(new, mode == 'msa')
        blocks, calls = compare(a, b)
        print(f'MIPS (Unicorn): {blocks} blocks, {calls} calls, output and peq_dsp bit for bit the same')
        for label, x, y, channels in bench(a, b):
            n = 1024 * channels
            print(f'{label}: {x:,} -> {y:,} instructions a block ({x / n:.1f} -> {y / n:.1f} a sample and channel, '
                  f'{100 * (y - x) / x:+.1f}%)')
