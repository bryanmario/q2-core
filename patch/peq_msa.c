/* The EQ's settled stereo block on the X2000's SIMD unit: a band's left and right in one register, and three bands in
 * flight. The same multiplies and adds in the same order as peq.c's biquad(), so the same bits; built with
 * -ffp-contract=off, as a fused multiply-add would round once where biquad() rounds twice. peq_player.c turns it on
 * where the kernel reports the unit; peq.c keeps the plain C.
 * Only the bands run on the SIMD unit. Its operands there are 0 or far above a double's denormals, so it never needs
 * help from the kernel, which has none for it (it stops the program). Going to and from float, where denormals do
 * occur, stays on the FPU as in peq.c. */
#include "peq.h"

typedef double vec __attribute__((vector_size(16)));
typedef long long ints __attribute__((vector_size(16)));
/* Without these two clang takes a vector from memory a lane at a time. */
#define LOAD(p) ((vec)__builtin_msa_ld_d((p), 0))
#define STORE(p, v) __builtin_msa_st_d((ints)(v), (p), 0)
#define INLINE static inline __attribute__((always_inline))
enum { RUN = 64 }; /* frames */

/* A left band and a right band, most often the same one. */
typedef struct {
    double b0[2], b1[2], b2[2], a1[2], a2[2], z0[2], z1[2];
} __attribute__((aligned(16))) slot;
typedef struct {
    vec b0, b1, b2, a1, a2, z0, z1;
} band;

INLINE band take(slot *s) {
    return (band){ LOAD(s->b0), LOAD(s->b1), LOAD(s->b2), LOAD(s->a1),
                   LOAD(s->a2), LOAD(s->z0), LOAD(s->z1) };
}
INLINE void keep(slot *s, const band *b) {
    STORE(s->z0, b->z0);
    STORE(s->z1, b->z1);
}
/* biquad() */
INLINE vec step(band *b, vec x, vec tiny) {
    vec y = b->b0 * x + b->z0 + tiny - tiny;
    b->z0 = b->b1 * x - b->a1 * y + b->z1;
    b->z1 = b->b2 * x - b->a2 * y;
    return y;
}

/* n bands (1 to 3) over a run of at least n frames, each a frame behind the one before: they don't wait on each other,
 * and each still gets its samples in order. */
INLINE void pass(slot *s, int n, double *t, int run) {
    const vec tiny = { 1e-18, 1e-18 };
    band a = take(s), b = a, c = a;
    vec p = tiny, q = tiny; /* what a and b gave last */
    double *end = t + run * 2;
    if (n > 1) b = take(s + 1), p = step(&a, LOAD(t), tiny), t += 2;
    if (n > 2) c = take(s + 2), q = step(&b, p, tiny), p = step(&a, LOAD(t), tiny), t += 2;
    for (; t < end; t += 2) {
        vec y = LOAD(t);
        if (n > 2) {
            vec w = step(&c, q, tiny);
            q = step(&b, p, tiny), p = step(&a, y, tiny);
            STORE(t - 4, w);
        } else if (n > 1) {
            vec w = step(&b, p, tiny);
            p = step(&a, y, tiny);
            STORE(t - 2, w);
        } else
            STORE(t, step(&a, y, tiny));
    }
    if (n > 2) {
        vec w = step(&c, q, tiny);
        STORE(t - 4, w);
        q = step(&b, p, tiny);
        w = step(&c, q, tiny);
        STORE(t - 2, w);
        keep(s + 2, &c);
    } else if (n > 1)
        STORE(t - 2, step(&b, p, tiny));
    if (n > 1) keep(s + 1, &b);
    keep(s, &a);
}

int peq_msa(peq_engine *e, const int *list, int n, float *audio, unsigned frames) {
    /* Each unit has its own rounding mode and traps: only as they are at rest, to nearest and none. */
    int fcsr;
    __asm__("cfc1 %0, $31" : "=r"(fcsr));
    if ((fcsr | __builtin_msa_cfcmsa(1)) & 0xf83) return 0;
    slot s[PEQ_BANDS];
    double t[RUN * 2] __attribute__((aligned(16)));
    const double left = e->gain[0], right = e->gain[1];
    int own[2][PEQ_BANDS], m[2] = { 0, 0 };
    for (int k = 0; k < n; ++k)
        for (int ch = 0; ch < 2; ++ch) {
            int i = list[k];
            if (e->only[i] && e->only[i] != ch + 1)
                e->z[ch][i][0] = e->z[ch][i][1] = 0; /* as sample() does */
            else
                own[ch][m[ch]++] = i;
        }
    int both = m[0] < m[1] ? m[0] : m[1], more = m[0] < m[1];
    for (int k = 0; k < both; ++k)
        for (int ch = 0; ch < 2; ++ch) {
            const peq_coeff *c = &e->c[own[ch][k]];
            const double *z = e->z[ch][own[ch][k]];
            s[k].b0[ch] = c->b0, s[k].b1[ch] = c->b1, s[k].b2[ch] = c->b2;
            s[k].a1[ch] = c->a1, s[k].a2[ch] = c->a2, s[k].z0[ch] = z[0], s[k].z1[ch] = z[1];
        }
    for (int run; frames; frames -= (unsigned)run, audio += run * 2) {
        run = frames < RUN ? (int)frames : RUN;
        int i = 0, end = run * 2; /* two frames at a time: conversions overlap as the bands do */
        for (; i + 2 < end; i += 4) {
            float a = audio[i], b = audio[i + 1], c = audio[i + 2], d = audio[i + 3];
            double w = a, x = b, y = c, z = d;
            t[i] = w, t[i + 1] = x, t[i + 2] = y, t[i + 3] = z;
        }
        if (i < end) t[i] = audio[i], t[i + 1] = audio[i + 1];
        ints top = { 0, 0 };
#pragma clang loop unroll(disable)
        for (i = 0; i < end; i += 2)
            top = __builtin_msa_max_u_d(top, __builtin_msa_slli_d((ints)LOAD(t + i), 1));
        if ((unsigned long long)top[0] >> 53 == 2047 || (unsigned long long)top[1] >> 53 == 2047)
            for (i = 0; i < end; ++i)
                if (!__builtin_isfinite(t[i])) t[i] = 0;
        for (int k = 0; k < both;) {
            int go = both - k;
            if (go > 2) go = go == 4 ? 2 : 3;
            if (go > run) go = 1;
            if (go == 3)
                pass(s + k, 3, t, run);
            else if (go == 2)
                pass(s + k, 2, t, run);
            else
                pass(s + k, 1, t, run);
            k += go;
        }
        for (int k = both; k < m[more]; ++k) { /* the side with more bands runs the rest alone */
            const peq_coeff *c = &e->c[own[more][k]];
            double *z = e->z[more][own[more][k]], z0 = z[0], z1 = z[1];
            for (i = more; i < end; i += 2) {
                double x = t[i], y = c->b0 * x + z0 + 1e-18 - 1e-18;
                z0 = c->b1 * x - c->a1 * y + z1;
                z1 = c->b2 * x - c->a2 * y;
                t[i] = y;
            }
            z[0] = z0, z[1] = z1;
        }
        for (i = 0; i + 2 < end; i += 4) {
            double w = t[i], x = t[i + 1], y = t[i + 2], z = t[i + 3];
            w *= left, x *= right, y *= left, z *= right;
            float a = (float)w, b = (float)x, c = (float)y, d = (float)z;
            audio[i] = a, audio[i + 1] = b, audio[i + 2] = c, audio[i + 3] = d;
        }
        if (i < end)
            audio[i] = (float)(t[i] * left), audio[i + 1] = (float)(t[i + 1] * right);
    }
    for (int k = 0; k < both; ++k)
        for (int ch = 0; ch < 2; ++ch) {
            double *z = e->z[ch][own[ch][k]];
            z[0] = s[k].z0[ch], z[1] = s[k].z1[ch];
        }
    return 1;
}
