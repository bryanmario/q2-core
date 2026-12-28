#!/usr/bin/env python3
"""Real Surround Sound's room, made from the recording (Q2 Core, 2026-12-27).

  python3 tools/surround_room.py          # writes assets/surround/surround-44100.wav and surround-48000.wav
  python3 tools/surround_room.py --check  # measures the files that are there, writes nothing

Needs numpy; nothing else in the build does, so the two files it writes are kept in the repository.

The recording (assets/surround/recorded-*.wav, Joe0Bloggs' four speaker-to-ear responses as JamesDSP plays them, see
surround-notice.txt) is a real room: 683 ms long, and its left and right halves are not mirror images. Measured on it:
  - a centred sound's bass reaches the right ear about 0.1 ms after the left (100-500 Hz), so bass leans left;
  - the left speaker's first sound into the far ear is 2 dB louder than the right speaker's (9 dB in one band);
  - 99.9% of its energy is in the first 171 ms, and the tail is a third of the convolver's work.
The ear places a sound by its first few milliseconds and, in the bass, by timing; it hears the room in the reflections
that follow, which must stay different at the two ears or a centred voice moves inside the head. So only this changes:

  1. Direct sound (to 2.5 ms, faded out by 3.5 ms), above 700 Hz: the two same-ear paths become one shared response, and
     so do the two cross paths: the mean of the pair, brought back to the pair's mean power at every frequency.
  2. Length: 171 ms (8192 frames at 48 kHz; the 44.1 kHz file is the same room, so 7526 frames and zeros to 8192), the
     last 43 ms faded out.
  3. Under 100 Hz, the whole length: each mirrored pair shares its mean, so a centred bass is the same at both ears.
  4. Each ear as a whole, from what a centred sound gives it: half of the timing difference from 100 to 700 Hz, taken
     over half an octave, is taken from each ear, and half of the level difference above 500 Hz, over a sixth of an
     octave (1.5 dB at most). Both paths into an ear get the same correction, so the reflections keep their differences.

Nothing here adds level, so the room's loudness, its 4 dB of headroom (patch/surround.c load) and its tone stay as
they were: `--check` prints how far each moved and fails if a number is past the finish line below."""
import pathlib
import struct
import sys

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[1]/'assets/surround'
RATES = (44100, 48000)
FRAMES, FADE, END = 8192, 2048, 256  # what patch/surround.c load() expects
DIRECT_MS = (2.5, 3.5)               # the direct sound: whole until the first, gone by the second
SPLIT_HZ, LEVEL_HZ = 700.0, 500.0    # timing rules below the first; level is evened above the second
LEVEL_CAP_DB, SMOOTH = 1.5, 6        # the level is evened over a sixth of an octave
TIMING_SMOOTH = 2                    # the timing is taken over half an octave: see make()
BASS_HZ = 100.0                      # under this the two ears get one sound: see make()
NF = 1 << 17
LL, LR, RL, RR = range(4)            # left speaker to left ear, to right ear; right speaker to left ear, to right ear


def read(path):
    """A four-channel float32 WAVE as surround.c reads it: (rate, frames x 4 float64)."""
    b = path.read_bytes()
    assert b[:4] == b'RIFF' and b[8:16] == b'WAVEfmt ' and struct.unpack_from('<IHH', b, 16) == (16, 3, 4), path
    rate = struct.unpack_from('<I', b, 24)[0]
    assert b[36:40] == b'fact' and b[48:52] == b'data', path
    n = struct.unpack_from('<I', b, 52)[0]
    return rate, np.frombuffer(b, '<f4', n // 4, 56).reshape(-1, 4).astype(np.float64)


def write(path, rate, h):
    """The same 56-byte header surround.c load() checks word for word."""
    data = h.astype('<f4').tobytes()
    head = (b'RIFF' + struct.pack('<I', 48 + len(data)) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 3, 4, rate, rate * 16, 16, 32)
            + b'fact' + struct.pack('<II', 4, len(h)) + b'data' + struct.pack('<I', len(data)))
    assert len(head) == 56
    path.write_bytes(head + data)


def smooth(x, f, fraction):
    """The mean of x over a 1/fraction-octave window round each frequency (x may be complex)."""
    c = np.concatenate([[0], np.cumsum(x)])
    lo = np.clip(np.floor(f * 2 ** (-0.5 / fraction) / f[1]).astype(int), 0, len(f) - 1)
    hi = np.clip(np.ceil(f * 2 ** (0.5 / fraction) / f[1]).astype(int) + 1, 1, len(f))
    return (c[hi] - c[lo]) / (hi - lo)


def make(h, rate):
    n = len(h)
    h = h.copy()
    f = np.fft.rfftfreq(NF, 1 / rate)
    lost = after = 0.0
    # 1. the direct sound above SPLIT_HZ: one response a pair
    t = np.arange(n) * 1000 / rate
    window = 0.5 - 0.5 * np.cos(np.pi * np.clip((DIRECT_MS[1] - t) / (DIRECT_MS[1] - DIRECT_MS[0]), 0, 1))
    high = 1 - 1 / (1 + (f / SPLIT_HZ) ** 8)
    early = np.fft.rfft(h * window[:, None], NF, axis=0) * high[:, None]
    for a, b in ((LL, RR), (LR, RL)):
        mean = 0.5 * (early[:, a] + early[:, b])
        power = np.sqrt(0.5 * (abs(early[:, a]) ** 2 + abs(early[:, b]) ** 2)) / np.maximum(abs(mean), 1e-12)
        mean = mean * np.minimum(power, 10 ** (3 / 20))  # a pair out of phase somewhere gets 3 dB back at most
        for i in (a, b):
            change = np.fft.irfft(mean - early[:, i], NF)
            lost += (change[NF // 2:] ** 2).sum()  # what a zero-phase step would put before the first sample: left out
            h[:, i] += change[:n]
    # 2. the length: the same room at either rate, so the 48 kHz file's time; the 44.1 kHz file ends in zeros
    def fade(h, frames):
        last, k = FRAMES * rate // 48000, frames * rate // 48000
        h[last - k:last] *= (0.5 + 0.5 * np.cos(np.pi * (np.arange(k) + 0.5) / k))[:, None]
        h[last:] = 0
    h = h[:FRAMES].copy()
    fade(h, FADE)
    # 3. the lowest bass, all of it: one response a pair. The recording's room rings on near 42 Hz, and to one ear
    # more than the other: cut to 171 ms that left a steady centred note at 43-44 Hz 11 dB down in the left ear, and
    # songs with their bass there half a dB to the right as a whole (found on the test card's songs, 2026-12-27).
    # Under 100 Hz a head makes no difference between the ears anyway. The plain mean, not step 1's with its power
    # put back: that keeps a centred sound's tone, where the bass is, as it was (a sound hard to one side under
    # 100 Hz moves by up to 4 dB in a third octave instead).
    H = np.fft.rfft(h, NF, axis=0)
    low = 1 / (1 + (f / BASS_HZ) ** 8)
    for a, b in ((LL, RR), (LR, RL)):
        mean = 0.5 * (H[:, a] + H[:, b])
        for i in (a, b):
            change = np.fft.irfft(low * (mean - H[:, i]), NF)
            lost += (change[NF // 2:] ** 2).sum()
            after += (change[FRAMES:NF // 2] ** 2).sum()
            h[:, i] += change[:FRAMES]
    # 4. each ear as a whole
    H = np.fft.rfft(h, NF, axis=0)
    left, right = H[:, LL] + H[:, RL], H[:, LR] + H[:, RR]  # a centred sound at each ear
    level = 0.25 * np.log(smooth(abs(left) ** 2, f, SMOOTH) / smooth(abs(right) ** 2, f, SMOOTH))
    cap = LEVEL_CAP_DB / (20 / np.log(10))
    level = np.clip(level, -cap, cap) / (1 + (LEVEL_HZ / np.maximum(f, 1e-9)) ** 8)
    # Broad, and once, on purpose. Near 290 Hz the recording's right ear has a narrow dip where the phase between the
    # ears turns right round within a few Hz. Followed closely (a sixth of an octave, three passes: the first try), the
    # correction rang for hundreds of ms, did not fit in the room, and dug a 6 dB hole in that ear there, which third
    # octaves do not show. The width is a trade round that dip, measured (48 kHz; worst third octave's timing from
    # 100 Hz, then each ear's level against the recording in a 24th of an octave):
    #   an octave 201 us, 0.3 dB; half an octave 144 us, 0.7 dB; a third 97 us, 1.6 dB; a sixth 35 us, 5.5 dB.
    # The recording's own worst is 272 us. Half an octave: no third octave is more than 40 us worse than the
    # recording's, and no ear moves by what a narrow band can be heard to. Not under step 3's bass, which is alike.
    phase = np.angle(smooth(left * np.conj(right), f, TIMING_SMOOTH)) / (1 + (f / SPLIT_HZ) ** 8)
    phase = phase / (1 + (BASS_HZ / np.maximum(f, 1e-9)) ** 8)
    c = np.exp(-level - 0.5j * phase)
    out = np.fft.irfft(H * np.stack([c, 1 / c, c, 1 / c], 1), NF, axis=0)
    lost += (out[NF // 2:] ** 2).sum()
    after += (out[FRAMES:NF // 2] ** 2).sum()  # and what it would put past the faded end
    h = out[:FRAMES]
    fade(h, END)  # steps 3 and 4's own spill past the end: to rest
    return h, lost / (h ** 2).sum(), after / (h ** 2).sum()


# ---- the finish line: what the room must measure

THIRDS = 1000 * 2.0 ** (np.arange(-15, 13) / 3)  # 31.5 Hz to 16 kHz


def bands(x, rate, lo, hi):
    """Power by third octave from lo to hi, dB."""
    X = abs(np.fft.rfft(x, NF)) ** 2
    f = np.fft.rfftfreq(NF, 1 / rate)
    return np.array([10 * np.log10(X[(f >= c * 2 ** (-1 / 6)) & (f < c * 2 ** (1 / 6))].sum() + 1e-30)
                     for c in THIRDS if lo * 0.97 < c < hi * 1.03])


def lag_us(a, b, rate, lo, hi):
    """How long b comes after a, by the phase between them, weighted by their level."""
    f = np.fft.rfftfreq(NF, 1 / rate)
    m = (f >= lo) & (f <= hi)
    c = (np.fft.rfft(b, NF) * np.conj(np.fft.rfft(a, NF)))[m]
    return float((-np.angle(c) / (2 * np.pi * f[m]) * abs(c)).sum() / abs(c).sum() * 1e6)


def narrow(x, rate, lo=100, hi=700, fraction=12):
    """Mean power in 1/fraction-octave bands from lo to hi, dB."""
    X = abs(np.fft.rfft(x, NF)) ** 2
    f = np.fft.rfftfreq(NF, 1 / rate)
    centres = lo * 2 ** (np.arange(int(np.log2(hi / lo) * fraction) + 1) / fraction)
    return np.array([10 * np.log10(X[(f >= c * 2 ** (-0.5 / fraction)) & (f < c * 2 ** (0.5 / fraction))].mean() + 1e-30) for c in centres])


def notes(left, right, rate, lo=30, hi=100):
    """The worst difference between the ears for one steady note, at each whole Hz from lo to hi, dB. Not the notes
    the room itself all but swallows (more than 10 dB under the middle one, at both ears: 71 Hz is one), where a
    difference is between two near-silences."""
    n = 1 << 19
    f = np.fft.rfftfreq(n, 1 / rate)
    L, R = abs(np.fft.rfft(left, n)), abs(np.fft.rfft(right, n))
    at = np.array([int(abs(f - x).argmin()) for x in range(lo, hi + 1)])
    level = 10 * np.log10((L[at] ** 2 + R[at] ** 2) / 2)
    heard = level > np.median(level) - 10
    return float(abs(20 * np.log10(L[at] / R[at]))[heard].max())


def alike(a, b, rate, octave=None):
    """How alike two ears' sounds are within a millisecond either way: 1 the same, 0 unrelated. octave: in the octave
    round that many Hz only."""
    A, B = np.fft.rfft(a, NF), np.fft.rfft(b, NF)
    if octave:
        f = np.fft.rfftfreq(NF, 1 / rate)
        keep = (f >= octave / 2 ** 0.5) & (f < octave * 2 ** 0.5)
        A, B = A * keep, B * keep
    c = np.fft.irfft(A * np.conj(B), NF)
    k = rate // 1000
    return float(abs(np.concatenate([c[-k:], c[:k + 1]])).max() / (np.sqrt((abs(A) ** 2).sum() * (abs(B) ** 2).sum()) * 2 / NF))


def energy(*parts):
    return sum(float((p ** 2).sum()) for p in parts)


def measure(h, rate, was=None):
    """{name: (value, limit or None)}; was: the recording, for what must not have moved."""
    c = [h[:, i] for i in range(4)]
    left, right = c[LL] + c[RL], c[LR] + c[RR]
    db = lambda x: 10 * np.log10(x)
    d = bands(left, rate, 100, 16000) - bands(right, rate, 100, 16000)
    k3, k10, k35 = (int(rate * ms / 1000) for ms in (3, 10, 3.5))
    out = {
        'centre, ear to ear by third octave, worst dB': (float(abs(d).max()), 0.5),
        'centre, bass timing 100-500 Hz, us': (abs(lag_us(left, right, rate, 100, 500)), 20),
        'centre, timing 500-1500 Hz, us': (abs(lag_us(left, right, rate, 500, 1500)), 20),
        'centre, first 3 ms ear to ear, dB': (abs(db(energy(left[:k3]) / energy(right[:k3]))), 0.25),
        'opposite sides, near ear first 3 ms, dB': (abs(db(energy(c[LL][:k3]) / energy(c[RR][:k3]))), 0.25),
        'opposite sides, far ear first 3 ms, dB': (abs(db(energy(c[LR][:k3]) / energy(c[RL][:k3]))), 1.0),
        'opposite sides, far ear first 10 ms, dB': (abs(db(energy(c[LR][:k10]) / energy(c[RL][:k10]))), 1.0),
        'whole room ear to ear, dB': (abs(db(energy(left) / energy(right))), 0.1),
        'its last 64 frames, dB under the whole': (-db(energy(h[len(h) * rate // 48000 - 64:]) / energy(h) + 1e-30)
                                                   if len(h) == FRAMES else 0.0, None),
        'direct peak, frame': (int(abs(c[LL]).argmax()), None),
        'ears alike, centred sound': (alike(left, right, rate), None),
        'ears alike, its reflections (after 3.5 ms)': (alike(left[k35:], right[k35:], rate), None),
    }
    if was is not None:
        w = [was[:, i] for i in range(4)]
        both = lambda x, y, lo: 10 * np.log10(10 ** (bands(x, rate, lo, 16000) / 10) + 10 ** (bands(y, rate, lo, 16000) / 10))
        # a sound to one side is held from 125 Hz: under 100 Hz the pairs share a response (make's step 3 says why)
        for name, lo, new, old in (('centre', 63, (left, right), (w[LL] + w[RL], w[LR] + w[RR])), ('left side', 125, (c[LL], c[LR]), (w[LL], w[LR])),
                                   ('right side', 125, (c[RR], c[RL]), (w[RR], w[RL])),
                                   ('side only', 125, (c[LL] - c[RL], c[LR] - c[RR]), (w[LL] - w[RL], w[LR] - w[RR]))):
            out[f'tone against the recording, {name}, {lo} Hz-16 kHz, worst dB'] = (float(abs(both(*new, lo) - both(*old, lo)).max()), 1.0)
        for name, new, old in (('left side', (c[LL], c[LR]), (w[LL], w[LR])), ('right side', (c[RR], c[RL]), (w[RR], w[RL]))):
            d = (10 * np.log10(10 ** (bands(new[0], rate, 40, 100) / 10) + 10 ** (bands(new[1], rate, 40, 100) / 10))
                 - 10 * np.log10(10 ** (bands(old[0], rate, 40, 100) / 10) + 10 ** (bands(old[1], rate, 40, 100) / 10)))
            out[f'tone against the recording, {name}, 40-100 Hz, worst dB (the price of step 3)'] = (float(abs(d).max()), 5.0)
        out['centre, ear to ear, a steady note at each Hz from 30 to 100, worst dB'] = (notes(left, right, rate), 0.5)
        out['loudness against the recording, centred sound, dB'] = (abs(db(energy(left, right) / energy(w[LL] + w[RL], w[LR] + w[RR]))), 0.1)
        k = int(0.0035 * rate)
        old_alike = alike((w[LL] + w[RL])[k:], (w[LR] + w[RR])[k:], rate)
        out['reflections no more alike than the recording\'s, by'] = (out['ears alike, its reflections (after 3.5 ms)'][0] - old_alike, 0.03)
        # Third octaves hid a hole a few Hz wide: each ear against the recording cut to the same length, in twelfths
        # of an octave where the timing is touched, and the reflections octave by octave.
        short = was[:FRAMES].copy()
        last, n = FRAMES * rate // 48000, FADE * rate // 48000
        short[last - n:last] *= (0.5 + 0.5 * np.cos(np.pi * (np.arange(n) + 0.5) / n))[:, None]
        short[last:] = 0
        s_left, s_right = short[:, LL] + short[:, RL], short[:, LR] + short[:, RR]
        out['each ear against the recording, twelfths of an octave 125-700 Hz, worst dB'] = (
            float(max(abs(narrow(left, rate, 125) - narrow(s_left, rate, 125)).max(), abs(narrow(right, rate, 125) - narrow(s_right, rate, 125)).max())), 0.75)
        out['centre, ear to ear in twelfths of an octave 100-700 Hz, worst dB'] = (float(abs(narrow(left, rate) - narrow(right, rate)).max()), 1.25)
        # timing by third octave, 100 to 630 Hz: its worst, and how much worse than the recording's own in any one
        thirds = [c for c in THIRDS if 97 < c < 650]
        new_lag = np.array([lag_us(left, right, rate, c * 2 ** (-1 / 6), c * 2 ** (1 / 6)) for c in thirds])
        old_lag = np.array([lag_us(w[LL] + w[RL], w[LR] + w[RR], rate, c * 2 ** (-1 / 6), c * 2 ** (1 / 6)) for c in thirds])
        out['centre, timing by third octave 100-630 Hz, worst us (the recording: %.0f)' % abs(old_lag).max()] = (float(abs(new_lag).max()), 160)
        out['centre, timing in any third octave, worse than the recording by at most us'] = (float((abs(new_lag) - abs(old_lag)).max()), 50)
        out['reflections by octave 250 Hz-8 kHz, more alike than the recording\'s by at most'] = (
            float(max(alike(left[k:], right[k:], rate, c) - alike(s_left[k:], s_right[k:], rate, c) for c in (250, 500, 1000, 2000, 4000, 8000))), 0.05)
        out['direct peak where the recording has it'] = (abs(int(abs(c[LL]).argmax()) - int(abs(w[LL]).argmax())), 0)
    return out


def report(title, rows, judged=True):
    print(title)
    ok = True
    for name, (value, limit) in rows.items():
        if not judged: limit = None
        bad = limit is not None and value > limit
        ok &= not bad
        print(f'  {name:68s} {value:8.3f}' + (f'   (at most {limit})' if limit is not None else '') + ('   FAIL' if bad else ''))
    return ok


def same_room(rooms):
    """The two rates' rooms against each other: a centred sound's level by third octave, 63 Hz to 16 kHz, as played
    (surround.c load plays the 48 kHz file 44100/48000 as loud). Worst band, dB."""
    def level(rate):
        h = rooms[rate] * (44100 / rate)
        return 10 * np.log10(10 ** (bands(h[:, LL] + h[:, RL], rate, 63, 16000) / 10) + 10 ** (bands(h[:, LR] + h[:, RR], rate, 63, 16000) / 10))
    return float(abs(level(44100) - level(48000) - 10 * np.log10(48000 / 44100)).max())


def main():
    check = '--check' in sys.argv[1:]
    ok = True
    rooms, recordings = {}, {}
    for rate in RATES:
        r, recording = read(ROOT/f'recorded-{rate}.wav')
        assert r == rate
        target = ROOT/f'surround-{rate}.wav'
        if check:
            r, room = read(target)
            assert r == rate and len(room) == FRAMES, target
        else:
            room, lost, after = make(recording, rate)
            assert lost < 1e-3 and after < 1e-3, (lost, after)  # the zero-phase steps put next to nothing outside the room
            write(target, rate, room)
            room = read(target)[1]  # as the player gets it: float32
            print(f'{target.name}: {len(room)} frames; left out before the first sample {10 * np.log10(lost + 1e-30):.1f} dB of the room, '
                  f'past the end {10 * np.log10(after + 1e-30):.1f} dB')
        report(f'the recording, {rate} Hz', measure(recording, rate), judged=False)
        ok &= report(f'the room, {rate} Hz', measure(room, rate, recording))
        rooms[rate], recordings[rate] = room, recording
    ok &= report('the two rates', {'the recording, 44.1 against 48 kHz, worst third octave dB': (same_room(recordings), None),
                                   'the room, 44.1 against 48 kHz, worst third octave dB': (same_room(rooms), 0.1)})
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
