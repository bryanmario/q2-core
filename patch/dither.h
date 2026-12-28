/* The screen's 16-bit colours, for dither.c and the video player (video.c). */
#ifndef DITHER_H
#define DITHER_H
/* 4 x 4 thresholds, 0xRRGGBB: 0 to 7 of the 8 that red's and blue's lost bits hold, 0 to 3 of green's 4,
 * green's turned round so the three don't brighten the same pixel. */
#define T(v) ((unsigned)((v) >> 1) << 16 | (unsigned)((15 - (v)) >> 2) << 8 | (unsigned)((v) >> 1))
static const unsigned dither_steps[4][4] = { { T(0), T(8), T(2), T(10) },
                                      { T(12), T(4), T(14), T(6) },
                                      { T(3), T(11), T(1), T(9) },
                                      { T(15), T(7), T(13), T(5) } };
#undef T
/* Each channel plus its threshold, held at white, then its lost bits dropped (red and blue in one word, green in
 * another). A level of the screen's own stays where it is, so a pixel done twice is the same as done once: a part
 * of the screen sent again without being painted again showed as a tinted strip when the channels were scaled.
 * Always in line (Q2 Core 1.9.9): -Oz made it a call for each pixel. add2 and add1 are the threshold's two words
 * (dither_steps' & 0x070007 and & 0x0300), taken apart once a line. */
static inline __attribute__((always_inline)) unsigned dither_px(unsigned p, unsigned add2, unsigned add1) {
    unsigned rb = (p & 0xff00ffu) + add2, g = (p & 0xff00u) + add1, o = rb & 0x1000100u, q = g & 0x10000u;
    rb |= o - (o >> 8), g |= q - (q >> 8);
    return (p & 0xff000000u) | (rb & 0xf800f8u) | (g & 0xfc00u);
}
static inline void dither_rows(unsigned *px, unsigned pitch, int x, int y, int w, int h) {
    for (int j = 0; j < h; ++j, px += pitch) {
        const unsigned *s = dither_steps[(y + j) & 3];
        unsigned a = s[x & 3], b = s[(x + 1) & 3], c = s[(x + 2) & 3], d = s[(x + 3) & 3], *p = px, *end = px + (w & ~3);
        unsigned a2 = a & 0x070007u, b2 = b & 0x070007u, c2 = c & 0x070007u, d2 = d & 0x070007u, a1 = a & 0x0300u,
                 b1 = b & 0x0300u, c1 = c & 0x0300u, d1 = d & 0x0300u;
        unsigned e = 0, f = 0, g = 0, i4 = 0, A = 0, B = 0, C = 0, D = 0; /* nothing stays nothing */
        for (; p < end; p += 4) { /* most of a page is one colour along a line: the same four give the same four */
            unsigned q = p[0], r = p[1], t = p[2], u = p[3];
            if (q != e || r != f || t != g || u != i4)
                e = q, f = r, g = t, i4 = u, A = dither_px(q, a2, a1), B = dither_px(r, b2, b1), C = dither_px(t, c2, c1), D = dither_px(u, d2, d1);
            p[0] = A, p[1] = B, p[2] = C, p[3] = D;
        }
        for (int i = w & ~3; i < w; ++i) px[i] = dither_px(px[i], s[(x + i) & 3] & 0x070007u, s[(x + i) & 3] & 0x0300u);
    }
}
#endif
