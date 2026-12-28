/* The format filter's sample loops (af_format; CONVERT in tools/peq.py). Our filter takes and gives float, so every sample
 * is converted twice, by a call into libm's lrintf on the way back. Here inline, the same operations in the same order,
 * so the same bits: one multiply by stock's own constant, then cvt.w.s, which is what lrintf's sum with 2^23 gives below
 * 2^23, its shifts give up to 2^31 and its trunc.w.s gives past it, NaN included (test/convert.py). n is at least 1. */
#include "peq.h"

#define K(at) (*(const volatile float *)(at)) /* stock's constants, in the player */
static inline __attribute__((always_inline)) int nearest(float x) {
    int v;
    __asm__("cvt.w.s %0, %0\nmfc1 %1, %0" : "+f"(x), "=r"(v));
    return v;
}
static inline __attribute__((always_inline)) short clip16(int v) {
    return (unsigned)v + 0x8000 > 0xffff ? (short)(v >> 31 ^ 0x7fff) : (short)v;
}
static inline __attribute__((always_inline)) int clip24(int v) {
    return v >= 0x800000 ? 0x7fffff : v < -0x800000 ? -0x800000 : v;
}

void s16_float(const short *in, float *out, int n) {
    const float k = K(0x897ee0u);
    for (; n >= 4; n -= 4, in += 4, out += 4) {
        float a = (float)in[0], b = (float)in[1], c = (float)in[2], d = (float)in[3];
        out[0] = a * k, out[1] = b * k, out[2] = c * k, out[3] = d * k;
    }
    for (; n > 0; --n) *out++ = (float)*in++ * k;
}
void s32_float(const int *in, float *out, int n) {
    const float k = K(0x897ef8u);
    for (; n >= 4; n -= 4, in += 4, out += 4) {
        float a = (float)in[0], b = (float)in[1], c = (float)in[2], d = (float)in[3];
        out[0] = a * k, out[1] = b * k, out[2] = c * k, out[3] = d * k;
    }
    for (; n > 0; --n) *out++ = (float)*in++ * k;
}
void float_s16(const float *in, short *out, int n) {
    const float k = K(0x897ee4u);
    for (; n >= 4; n -= 4, in += 4, out += 4) {
        int a = nearest(in[0] * k), b = nearest(in[1] * k), c = nearest(in[2] * k), d = nearest(in[3] * k);
        if (__builtin_expect((((unsigned)a + 0x8000) | ((unsigned)b + 0x8000) | ((unsigned)c + 0x8000) | ((unsigned)d + 0x8000)) >> 16, 0))
            a = clip16(a), b = clip16(b), c = clip16(c), d = clip16(d);
        out[0] = (short)a, out[1] = (short)b, out[2] = (short)c, out[3] = (short)d;
    }
    for (; n > 0; --n) *out++ = clip16(nearest(*in++ * k));
}
void float_s24(const float *in, unsigned char *out, int n) {
    const float k = K(0x897ef0u);
    for (; n > 0; --n, out += 3) {
        int v = clip24(nearest(*in++ * k));
        out[0] = (unsigned char)v, out[1] = (unsigned char)(v >> 8), out[2] = (unsigned char)(v >> 16);
    }
}
void float_s32(const float *in, int *out, int n) {
    const float low = K(0x8874c4u), high = K(0x8874c8u), k = K(0x8874d0u);
    for (; n > 0; --n) {
        float x = *in++;
        *out++ = x <= low ? (int)0x80000000u : high <= x ? 0x7fffffff : nearest(x * k);
    }
}
