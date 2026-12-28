/* The last step of MP3 decoding, libmad's synthesis filter and ad_libmad's 16-bit output, which was more than half of
 * what an MP3 costs to decode: on the SIMD unit (mp3_msa.c), the same bit for bit. Where the unit is missing, where its
 * self-test finds one bit of difference from the player's own libmad, or for anything this doesn't expect, libmad does
 * it. Nothing here needs the unit. docs/internals.md#mp3-decoding */
#include "mp3_synth.h"

#define HALF_RATE 2 /* MAD_OPTION_HALFSAMPLERATE */
#define LSF 0x1000  /* MAD_FLAG_LSF_EXT */
static int state;   /* 0: not looked at, 1: ours, 2: libmad's */

/* ad_libmad's calloc for its context: zeroed as well, on a vector's edge. free takes it. */
void *mp3_context(unsigned n, unsigned size);
void *mp3_context(unsigned n, unsigned size) {
    if (!__atomic_load_n(&state, __ATOMIC_ACQUIRE)) {
        int ours = have_msa();
        /* Two songs' decoders can get here together: they write the same table */
        if (ours) ours = mp3_msa_start();
        __atomic_store_n(&state, ours ? 1 : 2, __ATOMIC_RELEASE);
    }
    void *p = memalign(16, n * size);
    return p ? memset(p, 0, n * size) : calloc(n, size);
}
void mp3_synth_frame(mad_synth *s, const mad_frame *f);
void mp3_synth_frame(mad_synth *s, const mad_frame *f) {
    if (__atomic_load_n(&state, __ATOMIC_ACQUIRE) != 1 || (unsigned)s & 15 || ((unsigned)f->sbsample & 15) != 12 ||
        s->phase > 15 || f->options & HALF_RATE || f->layer < 1 || f->layer > 3) {
        mad_synth_frame(s, f);
        return;
    }
    unsigned channels = f->mode ? 2 : 1, slots = f->layer == 1 ? 12 : f->layer == 3 && f->flags & LSF ? 18 : 36;
    s->samplerate = f->samplerate;
    s->channels = (unsigned short)channels, s->length = (unsigned short)(32 * slots);
    mp3_msa_synth(s, f, channels, slots);
}

/* The frame to 16 bits, as ad_libmad's two loops do it. Returns out's end. */
void *mp3_output(const mad_synth *s, short *out);
void *mp3_output(const mad_synth *s, short *out) {
    unsigned n = s->length, stereo = s->channels == 2, i = 0;
    if (stereo && __atomic_load_n(&state, __ATOMIC_ACQUIRE) == 1 && !((unsigned)s & 15))
        i = mp3_msa_stereo(s, out), out += 2 * i;
    for (; i < n; ++i) {
        *out++ = mp3_to16(s->samples[0][i]);
        if (stereo) *out++ = mp3_to16(s->samples[1][i]);
    }
    return out;
}
