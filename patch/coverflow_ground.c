/* What lies behind Cover Flow, the whole screen, top line and all (Settings > Cover Flow > Background). Modern: the
 * album at the centre, its cover smoothed until no shape is left, a little less colour, dimmed until white reads 13 to
 * 1 on its brightest place, and sinking into black at the sides and the foot; between two albums it goes from one's to
 * the other's with the covers. White: white, a little gray at the foot, the same for every album. A grid of 24 x 20
 * cells, 16 px each, drawn a row at a time under what coverflow_render and the flip drew. */
#include "coverflow.h"
#include "neo.h"

#define GW 24
#define GH 20
#define KEPT 8
#define PASSES 12
#define BRIGHTEST 2016 /* of 65535, the light white reads 13 to 1 on: 1.05 / 13 - .05 */
#define NO_ALBUM 1u    /* the no-cover picture's key */

typedef unsigned short grid_t[GH][GW][3]; /* red, green, blue, 1/256ths of a level */
typedef struct {
    struct {
        unsigned key, used;
        grid_t g;
    } kept[KEPT];
    grid_t side[2], now;
    unsigned keys[2][2]; /* what each side is made of: an album, or a card's two neighbours */
    unsigned uses;
    int at, white, ready;
    int ahead_of, ahead; /* the centre + 1 whose neighbours' grids are made ahead, and how many are (grid_ahead) */
} ground_t;
static ground_t *gr;
static void *bar;               /* bitmap_t *, the top line's rows */
static unsigned gen = 1, drawn; /* each change of now; what the top line shows (token) */

/* An album's texture smoothed, dimmed and shaded into g. */
static void grid_make(const unsigned *tex, grid_t g) {
    static const unsigned char order[4] = { 0, 1, 2, 3 };
    static const unsigned short sides[GW / 2] = { 2662, 2901, 3118, 3313, 3486, 3638,
                                                  3768, 3876, 3963, 4028, 4072, 4093 },
                                downs[GH] = { 4096, 4096, 4096, 4096, 4096, 4096, 3961, 3787, 3593, 3385,
                                              3167, 2940, 2705, 2464, 2216, 1962, 1704, 1441, 1173, 901 };
    unsigned cells[GW * GW];
    grid_t t;
    box_filter((const unsigned char *)tex, ART_SIZE * 4, order, ART_SIZE, ART_SIZE, cells, GW, GW, GW, 0);
    for (int j = 0; j < GH; ++j)
        for (int i = 0; i < GW; ++i)
            for (int c = 0; c < 3; ++c)
                g[j][i][c] = (unsigned short)((cells[(j + 2) * GW + i] >> (8 * c) & 255) << 8);
    for (int pass = 0; pass < PASSES; ++pass) { /* a 3 x 3 mean, a row's then a column's, its edge cells held */
        for (int j = 0; j < GH; ++j)
            for (int i = 0; i < GW; ++i)
                for (int c = 0; c < 3; ++c)
                    t[j][i][c] = (unsigned short)((g[j][i ? i - 1 : 0][c] + g[j][i][c] +
                                                   g[j][i + 1 < GW ? i + 1 : i][c] + 1u) / 3u);
        for (int j = 0; j < GH; ++j)
            for (int i = 0; i < GW; ++i)
                for (int c = 0; c < 3; ++c)
                    g[j][i][c] = (unsigned short)((t[j ? j - 1 : 0][i][c] + t[j][i][c] +
                                                   t[j + 1 < GH ? j + 1 : j][i][c] + 1u) / 3u);
    }
    for (int j = 0; j < GH; ++j)
        for (int i = 0; i < GW; ++i) {
            int grey = (g[j][i][0] * 299 + g[j][i][1] * 587 + g[j][i][2] * 114) / 1000;
            for (int c = 0; c < 3; ++c) g[j][i][c] = (unsigned short)(grey + (g[j][i][c] - grey) * 88 / 100);
        }
    int lo = 1, hi = 100; /* the most hundredths of it that leave white 13 to 1 */
    while (lo < hi) {
        int k = (lo + hi + 1) / 2, fits = 1;
        for (int j = 0; j < GH && fits; ++j)
            for (int i = 0; i < GW && fits; ++i) {
                unsigned v[3];
                for (int c = 0; c < 3; ++c) v[c] = (unsigned)(g[j][i][c] * k) / 100;
                fits = neo_light_of(v) <= BRIGHTEST;
            }
        if (fits)
            lo = k;
        else
            hi = k - 1;
    }
    for (int j = 0; j < GH; ++j)
        for (int i = 0; i < GW; ++i)
            for (int c = 0; c < 3; ++c)
                g[j][i][c] = (unsigned short)(((unsigned)(g[j][i][c] * lo) / 100 *
                                               sides[i < GW / 2 ? i : GW - 1 - i] >> 12) * downs[j] >> 12);
}

/* The slide position i's album, its cover loaded: its grid, made once, with its key; 0 while there is none. */
static grid_t *grid_of(int i, unsigned *key) {
    void *r = cf_rec(i);
    if (!r) return 0;
    const unsigned *tex = 0;
    for (int k = 0; k < FX_POOL; ++k)
        if (fx.album[k] == i + 1) tex = fx.art[k];
    *key = tex == FX_PLACEHOLDER ? NO_ALBUM : (cf.scoped == PLAYLISTS ? (unsigned)I(r, REC_DISC) * 31u : album_key(r)) | 2u;
    int old = 0;
    for (int k = 0; k < KEPT; ++k) {
        if (gr->kept[k].key == *key) {
            gr->kept[k].used = ++gr->uses;
            return &gr->kept[k].g;
        }
        if (gr->kept[k].used < gr->kept[old].used) old = k;
    }
    if (!tex) return 0;
    grid_make(tex, gr->kept[old].g);
    gr->kept[old].key = *key, gr->kept[old].used = ++gr->uses;
    return &gr->kept[old].g;
}
static void grid_mix(grid_t to, grid_t a, grid_t b, int k) { /* k of 4096 of the way from a to b */
    unsigned short *o = to[0][0], *p = a[0][0], *q = b[0][0];
    for (int i = GW * GH * 3; i; --i, ++o, ++p, ++q) *o = (unsigned short)(*p + ((*q - *p) * k >> 12));
}
/* The slide's position i in what a list with ends or the ring has there. */
static int place(int i, int n) {
    if (coverflow_bounded(cf.slide)) return i < 0 ? 0 : i >= n ? n - 1 : i;
    return (i % n + n) % n;
}
/* Side s made of position i: an album's own grid, or a card's, half of either neighbour's. 0: not loaded yet. */
static int side_set(int s, int i, int n) {
    unsigned key[2] = { 0, 0 };
    grid_t *a, *b = 0;
    i = place(i, n);
    if (cf_rec(i))
        a = grid_of(i, &key[0]);
    else {
        a = grid_of(place(i - 1, n), &key[0]), b = grid_of(place(i + 1, n), &key[1]);
        if (!a) a = b, key[0] = key[1], b = 0;
        if (!b) key[1] = 0;
    }
    if (!a) return 0;
    if (gr->keys[s][0] == key[0] && gr->keys[s][1] == key[1]) return 1;
    if (b)
        grid_mix(gr->side[s], *a, *b, 2048);
    else
        memcpy(gr->side[s], a, sizeof(grid_t));
    gr->keys[s][0] = key[0], gr->keys[s][1] = key[1], gr->at = -1;
    return 1;
}

int cf_ground_white(void) { return pod_value(POD_CF_BACK); }
/* The ground at frac (16.16) past the cover c of n; 1 when it changed. A cover not loaded yet takes the one beside it,
 * and with neither the ground stays as it was. */
int cf_ground_at(int c, int frac, int n) {
    int white = cf_ground_white();
    if (n <= 0 || (!gr && !(gr = calloc(1, sizeof *gr)))) return 0;
    if (gr->ready && gr->white != white) gr->ready = 0, gr->at = -1;
    gr->white = white;
    if (white) {
        if (gr->ready) return 0;
        for (int j = 0; j < GH; ++j) {
            int k = j < 11 ? 0 : j > 19 ? 8 : j - 11;
            for (int i = 0; i < GW * 3; ++i) gr->now[j][0][i] = (unsigned short)((255 * 8 - 14 * k) * 32);
        }
        memset(gr->keys, 0, sizeof gr->keys);
        gr->ready = 1, ++gen;
        return 1;
    }
    int f = (frac < 0 ? frac + CF_ONE : frac) >> 4, a = frac < 0 ? c - 1 : c; /* of 4096 */
    int at = (f * f >> 12) * (12288 - 2 * f) >> 12;
    int one = side_set(0, a, n), two = side_set(1, a + 1, n);
    if (!one && !two) {
        if (gr->ready) return 0;
        grid_make(FX_PLACEHOLDER, gr->now); /* nothing loaded at all: the no-cover picture's */
        gr->ready = 1, gr->at = -1, ++gen;
        return 1;
    }
    if (!one) at = 4096;
    if (!two) at = 0;
    if (gr->ready && at == gr->at) return 0;
    grid_mix(gr->now, gr->side[0], gr->side[1], at);
    gr->at = at, gr->ready = 1, ++gen;
    return 1;
}
/* The covers' art changed: every grid is made again. */
void cf_ground_drop(void) {
    if (!gr) return;
    memset(gr->kept, 0, sizeof gr->kept);
    memset(gr->keys, 0, sizeof gr->keys);
    gr->at = -1, gr->ahead_of = 0;
}
/* The covers at rest, all loaded: the grids a swipe either way comes to next (the centre's and the next one's are the
 * ground's own), one a pass, so none is made in a frame that moves: each is a million instructions and more. */
static void grid_ahead(void) {
    static const signed char next[3] = { -1, 2, -2 };
    if (!gr || !gr->ready || gr->white || !covers_live() || fl.panel || th.on || !fx.drawn || fx.todo ||
        I(cf.slide, SLIDE_OFFSET) || P(cf.slide, SLIDE_ANIMATOR))
        return;
    if (gr->ahead_of != fx.c + 1) gr->ahead_of = fx.c + 1, gr->ahead = 0;
    if (gr->ahead == 3) return;
    unsigned key;
    grid_of(place(fx.c + next[gr->ahead++], (int)widget_count_children(cf.slide)), &key);
}
void cf_ground_free(void) {
    free(gr);
    gr = 0;
    if (bar) bitmap_destroy(bar);
    bar = 0, drawn = 0;
}

/* The covers' pixel s (put's: its coverage in the alpha) over the ground's o, both ways of cf_over at full light. */
HOT unsigned ground_over(unsigned s, unsigned o) {
    unsigned a = s >> 24;
    return a ? bgra(s) + shade(o, 256 - (a + (a >> 7))) : o;
}
/* The screen's row y of it, dim of 256 of its light, into to, in the screen's own format; a quarter step's dither
 * against bands. Red and blue go in one word, 16 bits each, their sum's borrows and all. under: to holds the covers'
 * row, which stays on top. */
HOT void ground_row(unsigned *to, int y, int dim, int under) {
    if (!gr || !gr->ready) {
        for (int x = 0; x < CF_VIEW_W; ++x) to[x] = under ? ground_over(to[x], 0xff000000u) : 0xff000000u;
        return;
    }
    int gy = y < 8 ? 0 : y - 8 > 16 * (GH - 1) ? 16 * (GH - 1) : y - 8, j = gy >> 4, fy = gy & 15;
    const unsigned short(*a)[3] = gr->now[j], (*b)[3] = gr->now[j + 1 < GH ? j + 1 : j];
    unsigned noise[4]; /* the same in both halves, for red and blue at once; green takes the low one */
    for (int x = 0; x < 4; ++x) noise[x] = (unsigned)((3 * x + y) & 3) * 0x400040u;
    unsigned rb0 = 0, g0 = 0;
    for (int i = 0, x = 0; i <= GW; ++i) {
        unsigned c[3], rb, g;
        for (int k = 0; k < 3; ++k) {
            const unsigned short *p = a[i < GW ? i : GW - 1], *q = b[i < GW ? i : GW - 1];
            int v = (int)((p[k] * (unsigned)(16 - fy) + q[k] * (unsigned)fy) >> 4) * dim >> 8;
            c[k] = (unsigned)(v < 102 ? 0 : v - 102);
        }
        rb = c[0] << 16 | c[2], g = c[1];
        /* from the last cell's middle to this one's: 16 px, the first and the last 8 and 7 flat */
        if (!i) rb0 = rb, g0 = g;
        int end = i ? 16 * i + 8 : 8;
        unsigned drb = (unsigned)((int)(c[0] - (rb0 >> 16)) / 16 * 65536 + (int)(c[2] - (rb0 & 0xffff)) / 16),
                 dg = (unsigned)((int)(c[1] - g0) / 16), r1 = rb0, g1 = g0;
        for (; x < end && x < CF_VIEW_W; ++x, r1 += drb, g1 += dg) {
            if (under && to[x] >> 24 == 255) { /* a cover hides the ground here: none is worked out */
                to[x] = bgra(to[x]);
                continue;
            }
            unsigned d = noise[x & 3], o = 0xff000000u | ((r1 + d) >> 8 & 0xff00ffu) | ((g1 + d) & 0xff00u);
            to[x] = under ? ground_over(to[x], o) : o;
        }
        rb0 = rb, g0 = g;
    }
}
void cf_ground_row(unsigned *to, int y, int dim) { ground_row(to, y, dim, 0); }
/* The covers' row d, the screen's row y, made the screen's where it stands, in one pass: the ground under what they
 * leave of it. */
void cf_ground_under(unsigned *d, int y) { ground_row(d, y, 256, 1); }

/* The song panel's soft shadow on the screen's row y, k of 256 of it: black at .3, 3 px down, its edge 12 px soft. under:
 * only what the panel covers at rest, for the landing, which turns it away. */
void cf_ground_shadow(unsigned *row, int y, int k, int under) {
    static const unsigned char soft[31] = { 254, 253, 251, 249, 246, 241, 236, 229, 220, 210, 198,
                                            184, 169, 153, 137, 119, 103, 87,  72,  58,  46,  36,
                                            27,  20,  15,  10,  7,   5,   3,   2,   1 };
    int dy = TOP + 3 - y; /* rows above its top edge */
    if (dy > 16) return;
    unsigned down = soft[(dy < -14 ? -14 : dy) + 14] * (unsigned)k >> 8;
    if (under && y < TOP + 14) return; /* those rows have it already */
    int in = PANEL_X + 14, out = PANEL_X + BACK_W - 14;
    for (int x = under ? in : PANEL_X - 16; x < (under ? out : PANEL_X + BACK_W + 16); ++x) {
        if (!under && x == in && y >= TOP + 14) x = out; /* the panel covers the rest */
        int dx = x < CF_VIEW_W / 2 ? PANEL_X - x : x - (PANEL_X + BACK_W - 1);
        unsigned a = 77u * soft[(dx < -14 ? -14 : dx) + 14] * down >> 16;
        if (x >= 0 && x < CF_VIEW_W) row[x] = shade(row[x], 256 - a) | 0xff000000u;
    }
}

/* The page is Cover Flow with its covers up (or the panel on them), so the ground is its top line's too. */
int cf_ground_on(void *page) {
    return page && page == cf.page && gr && gr->ready && fx.frame && cf.slide && !cf.text_albums &&
           (cf.screen == COVERS || fl.panel);
}
static unsigned token(void) {
    return !cf_ground_on(cf.page) ? 0 : gen << 2 | (fl.panel && !fl.dir ? 3u : 1u);
}
/* Each UI pass: the top line painted again when what lies under it changed. */
void cf_ground_poll(void) {
    static unsigned asked;
    grid_ahead();
    unsigned now = token();
    void *line = *(void *const *)system_bar;
    if (now == asked || !line) return;
    asked = now;
    widget_invalidate_force(line, 0);
}
/* The top line's own rows over the page; its words' ink into *ink. 0: not Cover Flow. */
int cf_ground_bar(void *canvas, void *page, unsigned *ink) {
    if (!cf_ground_on(page)) return 0;
    int r[4] = { 0, 0, CF_VIEW_W, TOP };
    void *turning = flip_frame();
    *ink = gr->white ? 0xff111214u : WHITE;
    if (turning) {
        canvas_draw_image(canvas, turning, r, r);
        return 1;
    }
    if (!bar) bar = opaque_frame(CF_VIEW_W, TOP, LCD_BGRA8888), drawn = 0;
    unsigned *d = bar && drawn != token() ? (unsigned *)bitmap_lock_buffer_for_write(bar) : 0;
    if (d) {
        int pitch = (int)(bitmap_get_line_length(bar) / 4), open = fl.panel != 0;
        for (int y = 0; y < TOP; ++y) {
            cf_ground_row(d + y * pitch, y, open ? 256 - FLIP_DIM : 256);
            if (open) cf_ground_shadow(d + y * pitch, y, 256, 0);
        }
        bitmap_unlock_buffer(bar);
        drawn = token();
    }
    if (bar) canvas_draw_image(canvas, bar, r, r);
    return 1;
}
/* Cover Flow's words on it: white, or dark on White; on the flat covers' page the page's own ink. */
unsigned cf_ground_ink(void) {
    return !fx.frame ? neo_ink() : cf_ground_white() ? 0xff111214u : WHITE;
}
