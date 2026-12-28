#!/usr/bin/env python3
"""The format filter's sample loops (patch/convert.c) against stock's own, bit for bit, under Unicorn.

Each of the five runs in the whole filter (af_format's play functions) on the stock player with the stock libm's lrintf,
then on the built one, over the same samples: every S16, edges and random bits of S32, and floats: random bit
patterns (infinities, NaNs and denormals among them), exact halves round every step, and the values round each clip.
Block lengths 1 to 9 too, for the loops' tails, and the frame after the last sample stays as it was.
Usage: test/convert.py BUILD_DIR"""
import pathlib, random, struct, subprocess, sys, tempfile
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]/'tools'))
from build import jal, symbols
from peq import CONVERT, PLAYER_BASE
from mips import STUBS, call, player, read, word
from unicorn.mips_const import UC_MIPS_REG_25

build = pathlib.Path(sys.argv[1])/'peq'
S16_FLOAT, FLOAT_S16, GENERIC, LRINTF, LIBM = 0x451b54, 0x452104, 0x452274, 0xadca70, 0x5000000
S16, S24, S32, FLOAT = (0x9, 2), (0x11, 3), (0x19, 4), (0x1d, 4)  # MPlayer's af_format codes, little-endian; bytes
AF, SETUP, DATA, IN, OUT, SPAN = 0x3000000, 0x3000100, 0x3000200, 0x3100000, 0x3600000, 1 << 18

with tempfile.TemporaryDirectory() as t:
    subprocess.run(['unsquashfs', '-no-progress', '-d', t + '/root', '-f', pathlib.Path(sys.argv[1])/'stock.squashfs', 'lib/libm-2.28.so'],
                   check=True, stdout=subprocess.DEVNULL)
    libm = (pathlib.Path(t)/'root/lib/libm-2.28.so').read_bytes()
    lrintf = next(int(w[1], 16) for w in (l.split() for l in subprocess.run(
        ['readelf', '-W', '--dyn-syms', t + '/root/lib/libm-2.28.so'], capture_output=True, text=True, check=True).stdout.splitlines())
        if len(w) == 8 and w[7].startswith('lrintf@'))


def machine(name):
    from mips import load_elf
    from build import segments
    raw = (build/name).read_bytes()
    u = player(raw)
    load_elf(u, libm, load=LIBM)
    # lrintf reads its table through one local GOT word, relocated here as ld.so would
    dyn = next((o, s) for _, (k, o, _, _, s, *_) in segments(libm) if k == 2)
    tags = dict(struct.iter_unpack('<II', libm[dyn[0]:dyn[0] + dyn[1] // 8 * 8]))
    for i in range(2, tags[0x7000000a]):  # DT_MIPS_LOCAL_GOTNO, DT_PLTGOT
        word(u, LIBM + tags[3] + 4 * i, read(u, LIBM + tags[3] + 4 * i) + LIBM)
    address = LIBM + lrintf
    for i, w in enumerate((0x3c190000 | address >> 16, 0x37390000 | address & 0xffff, 0x03200008, 0)):  # lui, ori $t9; jr $t9
        word(u, STUBS + 4 * i, w)
    word(u, LRINTF, 0x08000000 | STUBS >> 2 & 0x3ffffff), word(u, LRINTF + 4, 0)  # j: its import stub
    return u


def convert(u, play, src, dst, data):
    """One block of data through the filter's play function: what it wrote, with the guard after it."""
    samples = len(data) // src[1]
    word(u, SETUP, OUT), word(u, SETUP + 4, OUT_BYTES), word(u, SETUP + 16, dst[0]), word(u, SETUP + 20, dst[1])
    word(u, AF + 0x14, SETUP), u.mem_write(AF + 0x28, struct.pack('<d', dst[1] / src[1]))
    for i, v in enumerate((IN, len(data), 44100, 2, src[0], src[1])): word(u, DATA + 4 * i, v)
    u.mem_write(IN, data), u.mem_write(OUT, b'\xa5' * (samples * dst[1] + 16))
    assert call(u, play, AF, DATA) == DATA
    assert (read(u, DATA), read(u, DATA + 4), read(u, DATA + 16), read(u, DATA + 20)) == (OUT, samples * dst[1], *dst)
    return bytes(u.mem_read(OUT, samples * dst[1] + 16))
OUT_BYTES = 1 << 21


r = random.Random(199)
bits = lambda n: r.randbytes(4 * n)
floats = lambda values: struct.pack(f'<{len(values)}f', *values)
def near(scale, top):
    """Exact halves, the values either side of each, and both clips."""
    out = []
    for v in [*range(-40, 41), *(r.randrange(-top, top) for _ in range(20000)), top - 2, top - 1, top, top + 1, -top - 2, -top - 1, -top, 1 - top]:
        for x in (v, v + .5):
            b = struct.unpack('<I', struct.pack('<f', x / scale))[0]
            out += [b, b - 1 & 0xffffffff, b + 1 & 0xffffffff]
    return struct.pack(f'<{len(out)}I', *out)
SPECIAL = struct.pack('<16I', 0, 0x80000000, 1, 0x80000001, 0x7f800000, 0xff800000, 0x7fc00000, 0xffc00000, 0x7fffffff, 0x7f800001,
                      0x3f800000, 0xbf800000, 0x3f7fffff, 0xbf7fffff, 0x7f7fffff, 0xff7fffff)
music = floats([max(-1.2, min(1.2, r.gauss(0, .3))) for _ in range(SPAN)])
every16 = struct.pack('<65536h', *range(-32768, 32768))
CASES = {
    's16_float': (S16_FLOAT, S16, FLOAT, [every16]),
    'float_s16': (FLOAT_S16, FLOAT, S16, [SPECIAL, near(32768, 32768), music, *(bits(SPAN) for _ in range(4))]),
    's32_float': (GENERIC, S32, FLOAT, [SPECIAL, *(bits(SPAN) for _ in range(4))]),
    'float_s32': (GENERIC, FLOAT, S32, [SPECIAL, near(1, 1), near(2**31, 2**31 - 1), music, *(bits(SPAN) for _ in range(4))]),
    'float_s24': (GENERIC, FLOAT, S24, [SPECIAL, near(8388608, 8388608), music, *(bits(SPAN) for _ in range(4))]),
}
assert [name for name, *_ in CONVERT] and {name for name, *_ in CONVERT} == set(CASES)
ps = symbols(build/'peq.elf')
stock, ours = machine('stock-hciplayer'), machine('hciplayer')
for name, address, old, new in CONVERT:
    at = address + 4 * new.index(None)
    assert read(ours, at) == jal(ps[name]) and ps[name] >= PLAYER_BASE and read(stock, address) == old[0], name
    play, src, dst, blocks = CASES[name]
    total = 0
    for data in [*blocks, *(blocks[-1][i * 64:i * 64 + n * src[1]] for i, n in enumerate(range(1, 10)))]:
        a, b = convert(stock, play, src, dst, data), convert(ours, play, src, dst, data)
        if a != b:
            i = next(i for i in range(len(a)) if a[i] != b[i]) // dst[1]
            raise AssertionError((name, i, data[i * src[1]:][:src[1]].hex(), a[i * dst[1]:][:dst[1]].hex(), b[i * dst[1]:][:dst[1]].hex()))
        total += len(data) // src[1]
    print(f'{name}: {total} samples the same as stock')
print('PASS')
