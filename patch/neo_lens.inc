/* The lock screen slider's glass (neo_glass.c neo_lens): a pill of clear glass, for the wallpaper is to be seen through
 * it. What is behind it is softened a little and made a touch richer, its rim bends in what lies just outside it, and light catches the edge, most
 * at the top. Plain C over plain pixels (B, G, R, A in, R, G, B, A out), so the host can draw it too. */
#define LENS_PAD 16   /* what is taken from round the pill */
#define LENS_SOFT 2   /* three passes of 5 px: a gaussian of 2.4 px (picked from the drawn ones) */
#define LENS_BEND 11  /* px the picture is pulled in at the very rim */
#define LENS_RIM 13   /* px the bend dies out over */
#define LENS_KEEP 200 /* of 256, what is left at least of the light behind it, however bright: it stays clear */
#define LENS_MILK 33  /* of 256, the white in it: over black a gray the 16-bit panel has (32), so it takes no colour */
#define LENS_READS 12015 /* of 65535, the light white reads 4.5 to 1 on: 1.05 / 4.5 - .05 */

static void lens_soft(unsigned short *v, int n, int step, unsigned short *old) {
    for (int c = 0; c < 3; ++c, ++v) {
        unsigned sum = 0;
        for (int i = 0; i < n; ++i) old[i] = v[i * step];
        for (int i = -LENS_SOFT; i <= LENS_SOFT; ++i) sum += old[i < 0 ? 0 : i];
        for (int i = 0; i < n; ++i) {
            v[i * step] = (unsigned short)((sum + LENS_SOFT) / (2 * LENS_SOFT + 1));
            sum += old[i + LENS_SOFT + 1 < n ? i + LENS_SOFT + 1 : n - 1];
            sum -= old[i - LENS_SOFT < 0 ? 0 : i - LENS_SOFT];
        }
    }
}
/* A square root: the player has no sqrtf to lend. Off by less than a thousandth. */
static float lens_root(float v) {
    union {
        float f;
        unsigned u;
    } r = { v };
    if (v < .0001f) return 0;
    r.u = (r.u >> 1) + 0x1fbd1df5u;
    r.f = (r.f + v / r.f) / 2;
    return (r.f + v / r.f) / 2;
}
/* src: the picture from LENS_PAD left of and above the pill, w + 2 LENS_PAD by h + 2 LENS_PAD; to: the pill's own, w x h. */
static int lens_draw(const unsigned *src, int src_line, unsigned *to, int to_line, int w, int h) {
    int W = w + 2 * LENS_PAD, H = h + 2 * LENS_PAD;
    unsigned short (*g)[3] = calloc((unsigned)(W * H), sizeof *g), *old = calloc((unsigned)(W > H ? W : H), sizeof *old);
    if (!g || !old) {
        free(g);
        free(old);
        return 0;
    }
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            unsigned c = src[y * src_line + x];
            unsigned short *p = g[y * W + x]; /* red, green, blue, 1/256ths of a level */
            p[0] = (unsigned short)((c >> 16 & 255) << 8), p[1] = (unsigned short)(c & 0xff00u), p[2] = (unsigned short)((c & 255) << 8);
        }
    for (int pass = 0; pass < 3; ++pass) {
        for (int y = 0; y < H; ++y) lens_soft(g[y * W], W, 3, old);
        for (int x = 0; x < W; ++x) lens_soft(g[x], H, 3 * W, old);
    }
    /* richer, and the light of its brightest places, less one part in sixteen */
    unsigned count[64], n = 0, top = 63, keep = 256;
    for (int i = 0; i < 64; ++i) count[i] = 0;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            unsigned short *p = g[y * W + x];
            int l = (54 * p[0] + 183 * p[1] + 19 * p[2]) >> 8;
            for (int c = 0; c < 3; ++c) {
                int v = l + ((int)p[c] - l) * 5 / 4;
                p[c] = (unsigned short)(v < 0 ? 0 : v > 65280 ? 65280 : v);
            }
            if (x >= LENS_PAD && x < W - LENS_PAD && y >= LENS_PAD && y < H - LENS_PAD) ++count[l >> 10], ++n;
        }
    for (unsigned past = 0; top && (past += count[top]) <= n / 16;) --top;
    for (; keep > LENS_KEEP; keep -= 4) {
        unsigned level = (((top << 10) + 512) * keep >> 8) * (256 - LENS_MILK) / 256 + LENS_MILK * 255, v[3] = { level, level, level };
        if (neo_light_of(v) <= LENS_READS) break;
    }
    unsigned part = keep * (256 - LENS_MILK) >> 8; /* of 256 */
    float R = (float)h / 2;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float px = (float)x + .5f, py = (float)y + .5f, cx = px < R ? R : px > (float)w - R ? (float)w - R : px, dx = px - cx,
                  dy = py - R, r = lens_root(dx * dx + dy * dy), in = R - r, bend = 0, lit = 0;
            unsigned *out = &to[y * to_line + x];
            if (in <= -.5f) {
                *out = 0;
                continue;
            }
            if (r > .01f) dx /= r, dy /= r;
            if (in < LENS_RIM) {
                float t = 1 - (in < 0 ? 0 : in) / LENS_RIM;
                bend = LENS_BEND * t * t;
                lit = .10f * t * t * t; /* the glow inside the edge */
                float edge = in < 1 ? 1 : in < 2.2f ? (2.2f - in) / 1.2f : 0, up = -(dy * .94f + dx * .34f);
                lit += edge * (.16f + (up > 0 ? .36f * up : -.12f * up));
            }
            /* between four pixels, 1/16ths; the bend stays within LENS_PAD */
            int fx = (int)((px - .5f + dx * bend + LENS_PAD) * 16), fy = (int)((py - .5f + dy * bend + LENS_PAD) * 16);
            const unsigned short (*q)[3] = (const unsigned short (*)[3])&g[(fy >> 4) * W + (fx >> 4)];
            unsigned mx = (unsigned)fx & 15, my = (unsigned)fy & 15;
            unsigned a = in >= .5f ? 255 : (unsigned)((in + .5f) * 255), c = a << 24, k = (unsigned)(lit * 256);
            for (int i = 0; i < 3; ++i) {
                unsigned v = ((q[0][i] * (16 - mx) + q[1][i] * mx) * (16 - my) + (q[W][i] * (16 - mx) + q[W + 1][i] * mx) * my) >> 8;
                v = (v * part >> 8) + LENS_MILK * 255;
                v = (v * (256 - k) + 65280 * k) >> 16;
                c |= (v > 255 ? 255 : v) << 8 * i;
            }
            *out = c;
        }
    free(g);
    free(old);
    return 1;
}
