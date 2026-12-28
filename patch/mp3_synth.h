/* Between mp3_synth.c, which any MIPS runs, and mp3_msa.c, which is built for the SIMD unit. */
#ifndef Q2_MP3_SYNTH_H
#define Q2_MP3_SYNTH_H
#include "peq.h"

/* mad.h 0.15.1b's, as the player lays them out (ad_libmad's context: synth, stream, frame) */
typedef struct {
    int layer, mode, mode_extension, emphasis;
    unsigned bitrate, samplerate;
    unsigned short crc_check, crc_target;
    int flags, private_bits;
    unsigned duration[2];
    int options;
    unsigned sbsample[2][36][32];
    void *overlap;
} mad_frame;
typedef struct {
    unsigned filter[2][2][2][16][8]; /* channel, even or odd, the slot's parity, row, age */
    unsigned phase, samplerate;
    unsigned short channels, length;
    unsigned samples[2][1152];
} mad_synth;
_Static_assert(__builtin_offsetof(mad_frame, sbsample) == 0x30 && __builtin_offsetof(mad_frame, overlap) == 0x2430, "libmad ABI");
_Static_assert(__builtin_offsetof(mad_synth, samples) == 0x100c && sizeof(mad_synth) == 0x340c, "libmad ABI");
#define CONTEXT 0x5890u /* ad_libmad's */

int mp3_msa_start(void); /* its tables, then 1 if it gives what libmad gives */
void mp3_msa_synth(mad_synth *s, const mad_frame *f, unsigned channels, unsigned slots);
unsigned mp3_msa_stereo(const mad_synth *s, short *out); /* to 16 bits; how many it did */
/* A sample as ad_libmad's loops make it 16 bits: rounded, cut off at full scale */
static inline short mp3_to16(unsigned x) {
    int v = (int)(x + 0x1000);
    return (short)((v < -0x10000000 ? -0x10000000 : v > 0xfffffff ? 0xfffffff : v) >> 13);
}
#endif
