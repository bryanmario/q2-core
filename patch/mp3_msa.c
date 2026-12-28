/* libmad's synthesis filter (mad_synth_frame) four values at a time on the SIMD unit: the same integers, bit for bit.
 * libmad cuts every product down to its scale by itself and then adds in 32 bits, and so does this: mul_q is
 * floor(a * b / 2^31), so with the constant shifted up it is libmad's own (a * b) >> 28 or >> 16. The state is libmad's,
 * in libmad's layout, so a frame can go to either. mp3_synth.c decides which; docs/internals.md#mp3-decoding.
 * The window is libmad's (GPL-2.0-or-later, Underbit Technologies; THIRD_PARTY_NOTICES.md). */
#include "mp3_synth.h"
#include <msa.h>

typedef unsigned v4 __attribute__((vector_size(16))); /* unsigned: sums wrap as libmad's do */
#define INLINE static inline __attribute__((always_inline))
INLINE v4 mulq(v4 a, v4 b) { return (v4)__msa_mul_q_w((v4i32)a, (v4i32)b); }
/* words n.. of low, then high's first */
#define SLIDE(high, low, n) ((v4)__msa_sldi_b((v16i8)(high), (v16i8)(low), 4 * (n)))

/* cos((2i + 1) pi / 2n) in 4.28, times 8 for mul_q: n = 32, 16, 8, 4, 2 */
#define C(x) ((x) * 8)
static const int cosines[] = {
    C(0xffb10f2), C(0xfd3aac0), C(0xf853f7e), C(0xf109082), C(0xe76bd7a), C(0xdb941a3), C(0xcd9f024), C(0xbdaef91),
    C(0xabeb49a), C(0x987fbfe), C(0x839c3cd), C(0x6d74402), C(0x563e69d), C(0x3e33f2f), C(0x259020e), C(0x0c8fb30),
    C(0xfec46d2), C(0xf4fa0ab), C(0xe1c5979), C(0xc5e4036), C(0xa267993), C(0x78ad74e), C(0x4a5018c), C(0x1917a6c),
    C(0xfb14be8), C(0xd4db315), C(0x8e39d9d), C(0x31f1708),
    C(0xec835e8), C(0x61f78aa), C(0xb504f33),
};
/* The window's first 17 rows; the rest mirror them */
static const int window[17][16] = {
#include "mp3_window.inc"
};
/* The window as the loop reads it, for each of the four ways an age can sit in a vector (the other four swap the
 * halves): against the slot's own rows the samples 0-15 and 32-17, against the other parity's the same */
typedef struct {
    v4 up[2], down[2];
} taps;
static taps rows[2][4][17];

/* n values in, their n-point DCT-II out, every step apart: libmad's dct32, whose products are all by a cosine under 1 */
#define DCT(n, half, table)                                                        \
    INLINE void dct##n(const v4 *x, v4 *out, int step) {                           \
        v4 a[half], b[half], odd[half];                                            \
        for (int i = 0; i < half; ++i) {                                           \
            a[i] = x[i] + x[n - 1 - i];                                            \
            b[i] = mulq(x[i] - x[n - 1 - i], (v4)__msa_fill_w(cosines[table + i])); \
        }                                                                          \
        dct##half(a, out, 2 * step);                                               \
        dct##half(b, odd, 1);                                                      \
        v4 last = out[step] = odd[0];                                              \
        for (int i = 1; i < half; ++i) out[(2 * i + 1) * step] = last = (odd[i] << 1) - last; \
    }
INLINE void dct1(const v4 *x, v4 *out, int step) { (void)step, *out = *x; }
DCT(2, 1, 30)
DCT(4, 2, 28)
DCT(8, 4, 24)
DCT(16, 8, 16)
DCT(32, 16, 0)

/* Four slots of 32 subbands, a slot in each lane. They sit 12 bytes past a vector's edge in the context. */
INLINE void turn(const unsigned (*in)[32], v4 *x) {
    const v4 *p[4];
    v4 last[4];
    for (int t = 0; t < 4; ++t) p[t] = (const v4 *)(const void *)(in[t] - 3), last[t] = *p[t];
    for (int j = 0; j < 8; ++j) {
        v4 r[4];
        for (int t = 0; t < 4; ++t) {
            v4 next = *++p[t];
            r[t] = SLIDE(next, last[t], 3), last[t] = next;
        }
        v4 a = (v4)__msa_ilvr_w((v4i32)r[1], (v4i32)r[0]), b = (v4)__msa_ilvr_w((v4i32)r[3], (v4i32)r[2]),
           c = (v4)__msa_ilvl_w((v4i32)r[1], (v4i32)r[0]), d = (v4)__msa_ilvl_w((v4i32)r[3], (v4i32)r[2]);
        x[4 * j] = (v4)__msa_ilvr_d((v2i64)b, (v2i64)a), x[4 * j + 1] = (v4)__msa_ilvl_d((v2i64)b, (v2i64)a);
        x[4 * j + 2] = (v4)__msa_ilvr_d((v2i64)d, (v2i64)c), x[4 * j + 3] = (v4)__msa_ilvl_d((v2i64)d, (v2i64)c);
    }
}
static __attribute__((noinline)) void dct_slots(const unsigned (*in)[32], v4 *out) {
    v4 x[32];
    turn(in, x);
    dct32(x, out, 1);
}
/* the sum of each */
INLINE v4 sums(v4 a, v4 b, v4 c, v4 d) {
    v4 ab = (v4)__msa_pckev_w((v4i32)b, (v4i32)a) + (v4)__msa_pckod_w((v4i32)b, (v4i32)a),
       cd = (v4)__msa_pckev_w((v4i32)d, (v4i32)c) + (v4)__msa_pckod_w((v4i32)d, (v4i32)c);
    return (v4)__msa_pckev_w((v4i32)cd, (v4i32)ab) + (v4)__msa_pckod_w((v4i32)cd, (v4i32)ab);
}
static const v4 lane[4] = { { ~0u, 0, 0, 0 }, { 0, ~0u, 0, 0 }, { 0, 0, ~0u, 0 }, { 0, 0, 0, ~0u } };
/* One slot's 32 samples. filter: a channel's; out sits 12 bytes past a vector's edge. */
static __attribute__((noinline)) void window_slot(unsigned (*filter)[2][16][8], unsigned phase, unsigned *out) {
    unsigned odd = phase & 1, e = phase >> 1, o = (e + odd) & 7, ea = e & 4, eb = ea ^ 4, oa = o & 4, ob = oa ^ 4;
    const unsigned *fe = filter[0][odd][0], *fo = filter[0][!odd][0]; /* the first row's other half is an even one */
    const taps *te = rows[0][e & 3], *to = rows[1][o & 3];
    v4 even = lane[e & 3], other = lane[o & 3], first = { 0 }, up[4], down[4], *end = (v4 *)(void *)(out + 29);
    for (int j = 0; j < 4; ++j) {
        for (int i = 0; i < 4; ++i, fe += 8, fo += 8, ++te, ++to) {
            v4 a = *(const v4 *)(const void *)(fe + ea), b = *(const v4 *)(const void *)(fe + eb),
               c = *(const v4 *)(const void *)(fo + oa), d = *(const v4 *)(const void *)(fo + ob);
            /* The middle tap is the one over 1: its table entry is 1 less, and the value is added */
            up[i] = mulq(a, te->up[0]) + mulq(b, te->up[1]) + (b & even) - mulq(c, to->up[0]) - mulq(d, to->up[1]);
            down[i] = mulq(a, te->down[0]) + mulq(b, te->down[1]) + mulq(c, to->down[0]) + mulq(d, to->down[1]) + (d & other);
            if (!i && !j) fo = filter[1][!odd][0] - 8;
        }
        v4 s = sums(up[0], up[1], up[2], up[3]);
        if (j)
            *(v4 *)(void *)(out + 4 * j - 3) = SLIDE(s, first, 1);
        else
            out[0] = s[0];
        first = s;
        *end-- = sums(down[3], down[2], down[1], down[0]); /* out[32] too: the next slot's first, or put back */
    }
    v4 c = mulq(*(const v4 *)(const void *)(fo + oa), to->up[0]) + mulq(*(const v4 *)(const void *)(fo + ob), to->up[1]);
    c += SLIDE(c, c, 2), c += SLIDE(c, c, 1);
    *(v4 *)(void *)(out + 13) = SLIDE(-c, first, 1);
}
void mp3_msa_synth(mad_synth *s, const mad_frame *f, unsigned channels, unsigned slots) {
    unsigned phase = s->phase;
    for (unsigned ch = 0; ch < channels; ++ch) {
        unsigned *out = s->samples[ch], after = out[32 * slots];
        phase = s->phase;
        for (unsigned i = 0; i < slots; i += 4) {
            v4 d[32];
            dct_slots(f->sbsample[ch] + i, d);
            for (unsigned t = 0; t < 4 && i + t < slots; ++t, phase = (phase + 1) & 15, out += 32) {
                /* a slot goes over the oldest, so each is windowed before the next comes in */
                unsigned *low = s->filter[ch][0][phase & 1][0] + (phase >> 1), *high = s->filter[ch][1][phase & 1][15] + (phase >> 1);
                const unsigned *v = (const unsigned *)(const void *)d + t;
                for (int k = 0; k < 16; ++k, v += 4, low += 8, high -= 8) *low = v[64], *high = v[0];
                window_slot(s->filter[ch], phase, out);
            }
        }
        *out = after;
    }
    s->phase = phase;
}

static __attribute__((minsize, noinline)) void tables(void) {
    for (int r = 0; r < 4; ++r)
        for (int n = 0; n < 17; ++n)
            for (int k = 0; k < 8; ++k) {
                const int *w = window[n];
                int one = k == 4 + r ? 65536 : 0; /* where the middle tap comes */
                ((unsigned *)&rows[0][r][n].up)[k] = (unsigned)(w[2 * ((r - k) & 7)] - one) << 15;
                ((unsigned *)&rows[0][r][n].down)[k] = (unsigned)w[2 * ((7 - r + k) & 7) + 1] << 15;
                ((unsigned *)&rows[1][r][n].up)[k] = (unsigned)w[2 * ((r - 1 - k) & 7) + 1] << 15;
                ((unsigned *)&rows[1][r][n].down)[k] = (unsigned)(w[2 * ((k - r) & 7)] - one) << 15;
            }
}
INLINE v4 to16(v4 x) { return (v4)(__msa_sat_s_w((v4i32)(x + 0x1000), 28) >> 13); }
unsigned mp3_msa_stereo(const mad_synth *s, short *out) {
    const unsigned *l = s->samples[0], *r = s->samples[1];
    unsigned i = 1, n = s->length;
    if (n < 8 || (unsigned)out & 3) return 0;
    *out++ = mp3_to16(l[0]), *out++ = mp3_to16(r[0]);
    for (; i + 4 <= n; i += 4, out += 8) {
        v4 x = to16(*(const v4 *)(const void *)(l + i)), y = to16(*(const v4 *)(const void *)(r + i));
        v4 both = (v4)__msa_ilvev_h((v8i16)y, (v8i16)x);
        if ((unsigned)out & 15)
            for (int k = 0; k < 4; ++k) ((unsigned *)(void *)out)[k] = both[k];
        else
            *(v4 *)(void *)out = both;
    }
    return i;
}

/* This very unit against the player's own libmad: three frames of noise from silent to far over full scale, through
 * every phase and every age. libmad's from then on if one bit differs. */
static __attribute__((minsize, noinline)) int same_as_stock(void) {
    char *mem = memalign(16, 2 * CONTEXT);
    if (!mem) return 0;
    memset(mem, 0, 2 * CONTEXT);
    mad_synth *a = (mad_synth *)(void *)mem, *b = (mad_synth *)(void *)(mem + CONTEXT);
    mad_frame *f = (mad_frame *)(void *)(mem + 0x344c);
    short *out = (short *)(void *)(b + 1);
    int same = 1;
    unsigned seed = 1;
    f->layer = 3, f->mode = 2, f->samplerate = 44100;
    for (int n = 0; n < 3 && same; ++n) {
        for (int i = 0; i < 2 * 36 * 32; ++i) {
            seed = seed * 1664525 + 1013904223;
            f->sbsample[0][0][i] = (unsigned)((int)seed >> (n == 2 ? 0 : (seed >> 3 & 15) + 2));
        }
        mad_synth_frame(b, f);
        mp3_msa_synth(a, f, 2, 36);
        a->length = 1152;
        same = !memcmp(a->filter, b->filter, sizeof a->filter) && !memcmp(a->samples, b->samples, sizeof a->samples) &&
               mp3_msa_stereo(a, out + 2 * n) == 1149; /* on a vector's edge, then off it, as the player's buffer is */
        for (int i = 0; i < 2 * 1149; ++i) same &= out[2 * n + i] == mp3_to16(a->samples[i & 1][i / 2]);
    }
    free(mem);
    return same;
}
int mp3_msa_start(void) {
    tables();
    return same_as_stock();
}
