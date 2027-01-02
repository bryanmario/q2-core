/* The Q2's ear, whole numbers of 16 bits, eight at a time: 48,128 samples of 16 kHz sound -> 200 numbers, and the 608 behind them.
 * Its first 64 detectors are MusiCNN's (ISC licence, Universitat Pompeu Fabra, 2019; THIRD_PARTY_NOTICES.md). Every vector sits on a 16-byte edge: an access off
 * one may cost the chip a trap. blob is assets/ear.bin: a table of places, then the arrays. */
#include <msa.h>
enum { T = 187, B = 96, NT = 47, NW = 43, NC = 96, NH = 512, NI = 608, RS = 112 };
typedef v4f32 v4; typedef v4i32 i4; typedef v8i16 h8;
#define AL __attribute__((aligned(16)))
#define INL static inline __attribute__((always_inline))
#define LDF(p) (*(const v4 *)(const void *)(p))
#define STF(p, v) (*(v4 *)(void *)(p) = (v))
#define LDH(p) (*(const h8 *)(const void *)(p))
#define ALL(x) ((v4){ x, x, x, x })
#define MA(s, a, b) __builtin_msa_fmadd_w(s, a, b)
#define MS(s, a, b) __builtin_msa_fmsub_w(s, a, b)
#define MX(a, b) __builtin_msa_fmax_w(a, b)
#define MN(a, b) __builtin_msa_fmin_w(a, b)
INL float rt(float x) { __asm__("sqrt.s %0, %1" : "=f"(x) : "f"(x)); return x; }
INL v4 sums(i4 a, i4 b, i4 c, i4 d) { /* each one's sum, as floats */
    i4 ab = __msa_pckev_w(b, a) + __msa_pckod_w(b, a), cd = __msa_pckev_w(d, c) + __msa_pckod_w(d, c);
    return __builtin_msa_ffint_s_w(__msa_pckev_w(cd, ab) + __msa_pckod_w(cd, ab));
}
INL h8 pack(v4 a, v4 b) { /* to 16 bits, cut off at full scale */
    i4 x = __msa_sat_s_w(__builtin_msa_ftint_s_w(a), 15), y = __msa_sat_s_w(__builtin_msa_ftint_s_w(b), 15); return __msa_pckev_h((h8)y, (h8)x);
}
INL v4 vlg(v4 x) { /* natural log of four */
    i4 u = (i4)x, e = (u - 0x3f3504f3) >> 23; u -= e << 23; v4 m = (v4)u, z = __builtin_msa_fdiv_w(m - ALL(1), m + ALL(1)), y = z * z;
    v4 p = MA(ALL(.142857f), y, ALL(.1111f)); p = MA(ALL(.2f), y, p); p = MA(ALL(.33333333f), y, p); p = MA(ALL(1), y, p);
    return MA(z * p * ALL(2), __builtin_msa_ffint_s_w(e), ALL(.69314718f));
}
static float dotf(const float *a, const float *b, int n) { /* both on edges, n a multiple of four */
    v4 p = { 0 }, q = { 0 }; int i = 0;
    for (; i + 8 <= n; i += 8) p = MA(p, LDF(a + i), LDF(b + i)), q = MA(q, LDF(a + i + 4), LDF(b + i + 4));
    if (i < n) p = MA(p, LDF(a + i), LDF(b + i));
    p += q; return p[0] + p[1] + p[2] + p[3];
}
/* x (n of eight) against four rows woven together */
INL v4 four(const short *x, const short *k, int n) {
    i4 a = { 0 }, b = { 0 }, c = { 0 }, d = { 0 };
    for (int i = 0; i < n; ++i, x += 8, k += 32) { h8 v = LDH(x); a = __msa_dpadd_s_w(a, v, LDH(k)), b = __msa_dpadd_s_w(b, v, LDH(k + 8)), c = __msa_dpadd_s_w(c, v, LDH(k + 16)), d = __msa_dpadd_s_w(d, v, LDH(k + 24)); }
    return sums(a, b, c, d);
}
static float re[512] AL, im[512] AL, M[T + 1][B] AL;
static short S16[2][T + 7][RS] AL, ZI[(T + 129) / 2 + 1][48] AL, Zr[T + 129][24] AL, F16[NT][64] AL, in16[NI] AL, hid16[NH] AL;
static float inf[NI] AL, F[NT][72] AL, G[NT][64] AL;
static void fft(const float *tw) { /* 512, the input in reversed order */
    for (int i = 0; i < 512; i += 4) {
        v4 r = LDF(re + i), m = LDF(im + i), r1 = (v4)__msa_shf_w((i4)r, 0xb1), m1 = (v4)__msa_shf_w((i4)m, 0xb1);
        const v4 sg = { 1, -1, 1, -1 }; r = MA(r1, r, sg), m = MA(m1, m, sg); /* a b c d ; e f g h */
        v4 x = (v4)__msa_shf_w((i4)r, 0x44), y = (v4){ r[2], m[3], r[2], m[3] }, p = (v4)__msa_shf_w((i4)m, 0x44), q = (v4){ m[2], r[3], m[2], r[3] };
        const v4 s1 = { 1, 1, -1, -1 }, s2 = { 1, -1, -1, 1 }; STF(re + i, MA(x, y, s1)), STF(im + i, MA(p, q, s2));
    }
    for (int l = 4; l < 512; tw += 2 * l, l <<= 1) for (int i = 0; i < 512; i += 2 * l) {
        float *r = re + i, *m = im + i;
        for (int k = 0; k < l; k += 4, r += 4, m += 4) {
            v4 c = LDF(tw + k), s = LDF(tw + l + k), x = LDF(r + l), y = LDF(m + l), a = MA(x * c, y, s), b = MS(y * c, x, s), p = LDF(r), q = LDF(m);
            STF(r + l, p - a), STF(m + l, q - b), STF(r, p + a), STF(m, q + b);
        }
    }
}
INL v4 back(v4 x) { return (v4)__msa_shf_w((i4)x, 0x1b); }
INL v4 slide1(v4 hi, v4 lo) { return (v4)__msa_sldi_b((v16i8)hi, (v16i8)lo, 4); }
static float pa[264] AL, pb[264] AL;
static void bands(const short *x, const float *win, const float *tw, const short *rev, const float *mel) {
    for (int t = 0; t < T; t += 2, x += 512) {
        int two = t + 1 < T; const short *x2 = x + (two ? 256 : 0);
        for (int i = 0; i < 512; i += 4) {
            int a = rev[i], b = rev[i + 1], c = rev[i + 2], d = rev[i + 3]; i4 p = { x[a], x[b], x[c], x[d] }, q = { x2[a], x2[b], x2[c], x2[d] }; v4 w = LDF(win + i); /* the window in the same order */
            STF(re + i, __builtin_msa_ffint_s_w(p) * w), STF(im + i, two ? __builtin_msa_ffint_s_w(q) * w : ALL(0));
        }
        fft(tw);
        for (int k = 0; k <= 256; k += 4) { /* k.. against 512 - k..: from words 512-k-3 to 512-k, over the edge by one */
            int h = 508 - k; v4 r = LDF(re + k), m = LDF(im + k), r0 = k ? LDF(re + h + 4) : LDF(re), m0 = k ? LDF(im + h + 4) : LDF(im), rn = back(slide1(r0, LDF(re + h))), mn = back(slide1(m0, LDF(im + h)));
            v4 a = r + rn, b = m - mn, c = m + mn, d = rn - r; STF(pa + k, MA(a * a, b, b)), STF(pb + k, MA(c * c, d, d));
        }
        const float *e = mel;
        for (int f = 0; f < B; ++f) { int a = (int)e[0], n = (int)e[1]; e += 4; M[t][f] = dotf(pa + a, e, n) + 1, M[t + 1][f] = dotf(pb + a, e, n) + 1; e += n; }
        for (int f = 0; f < 2 * B; f += 4) STF(&M[t][0] + f, vlg(LDF(&M[t][0] + f)) * ALL(.43429448f));
    }
}
static void counts(float *o, const float *cs) {
    static float g[12][T + 1] AL;
    for (int f = 0; f < B; f += 4) {
        v4 s = { 0 }, q = { 0 }; for (int t = 0; t < T; ++t) { v4 v = LDF(&M[t][f]); s += v; q = MA(q, v, v); }
        s *= ALL(1.0f / T), q = q * ALL(1.0f / T) - s * s; STF(o + f, s); for (int i = 0; i < 4; ++i) o[B + f + i] = rt(q[i] > 0 ? q[i] : 0);
    }
    for (int j = 0; j < 12; ++j) {
        v4 m = { 0 }; int t = 0;
        for (; t < T; t += 1) { v4 v = LDF(&M[t][j * 8]) + LDF(&M[t][j * 8 + 4]); g[j][t] = (v[0] + v[1] + v[2] + v[3]) * .125f; }
        g[j][T] = 0; for (t = 0; t <= T; t += 4) m += LDF(g[j] + t);
        float a = (m[0] + m[1] + m[2] + m[3]) / T; for (t = 0; t <= T; t += 4) STF(g[j] + t, LDF(g[j] + t) - ALL(a)); g[j][T] = 0;
    }
    static const signed char R[9] = { 1, 2, 3, 4, 6, 9, 14, 22, 36 };
    for (int r = 0; r < 8; ++r) for (int j = 0; j < 12; ++j) {
        float e = 0; for (int k = R[r] + 1; k <= R[r + 1]; ++k) { float a = dotf(g[j], cs + (k * 2) * (T + 1), T + 1), b = dotf(g[j], cs + (k * 2 + 1) * (T + 1), T + 1); e += a * a + b * b; }
        o[2 * B + r * 12 + j] = e + 1;
    }
    for (int i = 2 * B; i < 288; i += 4) STF(o + i, vlg(LDF(o + i)));
}
/* ---- tempo: how the onsets repeat, added up over the spots ---- */
float ear_beat[96] AL;
static void pulse(void) {
    static float fl[T + 5] AL; float m = 0; fl[0] = 0;
    for (int t = 1; t < T; ++t) { v4 s = { 0 }; for (int f = 0; f < B; f += 4) s += MX(LDF(&M[t][f]) - LDF(&M[t - 1][f]), ALL(0)); m += fl[t] = s[0] + s[1] + s[2] + s[3]; }
    m /= T - 1; for (int t = 1; t < T; ++t) fl[t] -= m;
    for (int lag = 0; lag < 84; ++lag) { float a = 0; for (int t = 1; t + lag < T; ++t) a += fl[t] * fl[t + lag]; ear_beat[lag] += a / (float)(T - 1 - lag); }
}
enum { PWIN, PTW, PREV, PMEL, PCS, PNORM, PA, PAS, PB, PBS, PT, PTS, PFN, PIN, PK, PKS, PH, PHS, PO, POS };
void ear_net(const short *x, const char *blob, float *out, float *h) {
    const int *at = (const int *)(const void *)blob;
#define W(i) ((const float *)(const void *)(blob + at[i]))
#define H(i) ((const short *)(const void *)(blob + at[i]))
    bands(x, W(PWIN), W(PTW), H(PREV), W(PMEL)); pulse();
    v4 g0 = ALL(W(PNORM)[0]), b0 = ALL(W(PNORM)[1]); /* to the detectors' scale, 16 bits */
    for (int t = 0; t < T; ++t) {
        for (int f = 0; f < B; f += 8) __builtin_msa_st_h(pack(MA(b0, LDF(&M[t][f]), g0), MA(b0, LDF(&M[t][f + 4]), g0)), &S16[0][t + 3][f], 0);
        h8 p = LDH(&S16[0][t + 3][0]); for (int f = 0; f < RS; f += 8) { h8 n = f + 8 < RS ? LDH(&S16[0][t + 3][f + 8]) : (h8){ 0 }; *(h8 *)(void *)&S16[1][t + 3][f] = (h8)__msa_sldi_b((v16i8)n, (v16i8)p, 8); p = n; }
        for (int f = 0; f < 24; ++f) Zr[t + 63][f] = S16[0][t + 3][f * 4 + 2];
    }
    for (int t = 0; t < T + 127; t += 2) for (int f = 0; f < 24; f += 8) { h8 a = LDH(&Zr[t][f]), b = LDH(&Zr[t + 1][f]); *(h8 *)(void *)&ZI[t / 2][2 * f] = __msa_ilvr_h(b, a); *(h8 *)(void *)&ZI[t / 2][2 * f + 8] = __msa_ilvl_h(b, a); }
    /* the detectors over bands: 24 of 7 x 40, 16 of 7 x 72, in fours; each group's sizes: scale, offset, then how its best goes on */
    for (int s = 0; s < 2; ++s) {
        int wd = s ? 9 : 5, np = s ? 8 : 15, ng = s ? 4 : 6, col = s ? 24 : 0; const float *q = W(s ? PBS : PAS);
        for (int t = 0; t < NT; ++t) for (int p = 0; p < 1; ++p) {
            const short *k = H(s ? PB : PA);
            for (int g = 0; g < ng; ++g, k += 7 * wd * 32) {
                v4 hi = ALL(0), lo = ALL(1e30f), sc = LDF(q + g * 20), c = LDF(q + g * 20 + 4);
                for (int j = 0; j < np; ++j) {
                    const short *r = &S16[j & 1][4 * t][(j & ~1) * 4], *kk = k; i4 a = { 0 }, b = { 0 }, cc = { 0 }, d = { 0 };
                    for (int y = 0; y < 7; ++y, r += RS) for (int z = 0; z < wd; ++z, kk += 32) { h8 v = LDH(r + 8 * z); a = __msa_dpadd_s_w(a, v, LDH(kk)), b = __msa_dpadd_s_w(b, v, LDH(kk + 8)), cc = __msa_dpadd_s_w(cc, v, LDH(kk + 16)), d = __msa_dpadd_s_w(d, v, LDH(kk + 24)); }
                    v4 v = MX(MA(c, sums(a, b, cc, d), sc), ALL(0)); hi = MX(hi, v), lo = MN(lo, v);
                }
                /* a detector counted backwards goes by its least: w1 * most + w2 * least + offset */
                STF(&F[t][col + 4 * g], MA(MA(LDF(q + g * 20 + 16), hi, LDF(q + g * 20 + 8)), lo, LDF(q + g * 20 + 12)));
            }
        }
    }
    /* the detectors over time: 4 of 128, 8 of 64, 20 of 32 moments, over 24 bands; two moments a step */
    {
        const short *k0 = H(PT); const float *q = W(PTS); int col = 40;
        for (int s = 0; s < 3; ++s) {
            int len = 64 >> s, ng = s == 2 ? 5 : s + 1, first = s == 0 ? 0 : s == 1 ? 16 : 24;
            for (int g = 0; g < ng; ++g, k0 += len * 8, q += 20, col += 4) for (int t = 0; t < NT; ++t) {
                v4 hi = ALL(0), lo = ALL(1e30f), sc = LDF(q), c = LDF(q + 4);
                for (int f = 0; f < 48; f += 16) { /* eight bands at a time: all stays in registers */
                    i4 a = { 0 }, b = a, cc = a, d = a, a2 = a, b2 = a, c2 = a, d2 = a; const short *z = &ZI[first + 2 * t][f], *k = k0;
                    for (int r = 0; r < len; ++r, z += 48, k += 8) {
                        i4 w = *(const i4 *)(const void *)k; h8 x1 = LDH(z), x2 = LDH(z + 8), w0 = (h8)__msa_splati_w(w, 0), w1 = (h8)__msa_splati_w(w, 1), w2 = (h8)__msa_splati_w(w, 2), w3 = (h8)__msa_splati_w(w, 3);
                        a = __msa_dpadd_s_w(a, x1, w0), b = __msa_dpadd_s_w(b, x1, w1), cc = __msa_dpadd_s_w(cc, x1, w2), d = __msa_dpadd_s_w(d, x1, w3);
                        a2 = __msa_dpadd_s_w(a2, x2, w0), b2 = __msa_dpadd_s_w(b2, x2, w1), c2 = __msa_dpadd_s_w(c2, x2, w2), d2 = __msa_dpadd_s_w(d2, x2, w3);
                    }
#define TURN(a, b, c, d) { i4 p = __msa_ilvr_w(b, a), q_ = __msa_ilvr_w(d, c), r_ = __msa_ilvl_w(b, a), s_ = __msa_ilvl_w(d, c); v4 v[4] = { __builtin_msa_ffint_s_w((i4)__msa_ilvr_d((v2i64)q_, (v2i64)p)), __builtin_msa_ffint_s_w((i4)__msa_ilvl_d((v2i64)q_, (v2i64)p)), __builtin_msa_ffint_s_w((i4)__msa_ilvr_d((v2i64)s_, (v2i64)r_)), __builtin_msa_ffint_s_w((i4)__msa_ilvl_d((v2i64)s_, (v2i64)r_)) }; \
                        for (int i = 0; i < 4; ++i) { v4 u = MX(MA(c_, v[i], sc), ALL(0)); hi = MX(hi, u), lo = MN(lo, u); } }
                    v4 c_ = c; TURN(a, b, cc, d) TURN(a2, b2, c2, d2)
                }
                STF(&F[t][col], MA(MA(LDF(q + 16), hi, LDF(q + 8)), lo, LDF(q + 12)));
            }
        }
    }
    for (int t = 0; t < NT; ++t) { const float *a = F[t]; float *b = G[t]; for (int j = 0; j < 23; ++j) *b++ = a[j]; for (int j = 24; j < 38; ++j) *b++ = a[j]; for (int j = 40; j < 43; ++j) *b++ = a[j]; for (int j = 44; j < 51; ++j) *b++ = a[j]; for (int j = 52; j < 69; ++j) *b++ = a[j]; }
    counts(inf, W(PCS));
    for (int j = 0; j < 64; j += 4) {
        v4 a = { 0 }, m = ALL(-1e30f); for (int t = 0; t < NT; ++t) { v4 v = LDF(&G[t][j]); a += v; m = MX(m, v); }
        STF(inf + 288 + j, a * ALL(1.0f / NT)); STF(inf + 352 + j, m);
    }
    for (int i = 0; i < 416; i += 4) STF(inf + i, (LDF(inf + i) - LDF(W(PIN) + i)) * LDF(W(PIN) + 416 + i));
    for (int t = 0; t < NT; ++t) for (int j = 0; j < 64; j += 8) *(h8 *)(void *)&F16[t][j] = pack(LDF(&G[t][j]) * ALL(2048), LDF(&G[t][j + 4]) * ALL(2048));
    for (int g = 0; g < NC / 4; ++g) { v4 a = { 0 }, m = { 0 }, sc = LDF(W(PKS) + 8 * g), c = LDF(W(PKS) + 8 * g + 4); for (int t = 0; t < NW; ++t) { v4 v = MX(MA(c, four(F16[t], H(PK) + g * 40 * 32, 40), sc), ALL(0)); a += v, m = MX(m, v); } STF(inf + 416 + 4 * g, a * ALL(1.5f / NW)); STF(inf + 416 + NC + 4 * g, m * ALL(.5f)); }
    for (int i = 0; i < NI; i += 8) *(h8 *)(void *)&in16[i] = pack(LDF(inf + i) * ALL(1024), LDF(inf + i + 4) * ALL(1024));
    for (int g = 0; g < NH / 4; g += 2) { const float *q = W(PHS) + 8 * g; v4 a = MA(LDF(q + 4), four(in16, H(PH) + g * 76 * 32, 76), LDF(q)), b = MA(LDF(q + 12), four(in16, H(PH) + (g + 1) * 76 * 32, 76), LDF(q + 8)); *(h8 *)(void *)&hid16[4 * g] = pack(MX(a, ALL(0)) * ALL(1024), MX(b, ALL(0)) * ALL(1024)); }
    for (int g = 0; g < 50; ++g) { const float *q = W(POS) + 12 * g; const short *k = H(PO) + g * 140 * 32; STF(out + 4 * g, MA(MA(LDF(q + 8), four(hid16, k, 64), LDF(q)), four(in16, k + 64 * 32, 76), LDF(q + 4))); }
    for (int i = 0; i < NI; i += 4) STF(h + i, LDF(inf + i));
}
