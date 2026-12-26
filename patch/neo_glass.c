/* What pops up over a page for a moment (a message, the fast turn's letter, the volume): frosted glass in the
 * tone of the page really behind it, never of the Light Mode setting (Q2 Core 1.9.0; picked from the drawn
 * ones). Light glass over a light page, its words dark; dark glass over a dark one, its words white,
 * darkened just enough that they read 5 to 1 over the brightest place behind them. */
#include "navigation.h"
#include "neo.h"

#define CELL 4   /* the blur works on squares of 4 px */
#define REACH 40 /* ... and takes in what is this far round the glass */
#define SPREAD 3 /* three passes of 7 squares: a gaussian of 14 px */
#define MOST_W 94
#define MOST_H 64
#define RIM 26
#define WHITE_READS 10485 /* of 65535, the light white reads 5 to 1 on: 1.05 / 5 - .05 */

typedef struct {
    void *img;
    int x, y, w, h, R, light;
    unsigned used;
} pane_t;
static pane_t panes[4] __attribute__((section(".scratch")));
static unsigned (*cells)[3]; /* blue, green, red, 1/256ths of a level, a row MOST_W */

static void smooth(unsigned *v, int n, int step) { /* a mean of 2 SPREAD + 1, the ends' own held past them */
    unsigned old[MOST_W > MOST_H ? MOST_W : MOST_H];
    for (int c = 0; c < 3; ++c, ++v) {
        unsigned sum = 0;
        for (int i = 0; i < n; ++i) old[i] = v[i * step];
        for (int i = -SPREAD; i <= SPREAD; ++i) sum += old[i < 0 ? 0 : i < n ? i : n - 1];
        for (int i = 0; i < n; ++i) {
            v[i * step] = (sum + SPREAD) / (2 * SPREAD + 1);
            sum += old[i + SPREAD + 1 < n ? i + SPREAD + 1 : n - 1] - old[i - SPREAD < 0 ? 0 : i - SPREAD];
        }
    }
}
/* The glass's picture made from the screen as it is now; sx, sy its corner there. */
static int pane_make(pane_t *p, void *lcd, int sx, int sy) {
    int W = I(lcd, LCD_W), H = I(lcd, LCD_H), w = p->w, h = p->h;
    const unsigned *fb = P(lcd, LCD_OFFLINE_FB);
    int dx = I(lcd, LCD_DIRTY), dy = I(lcd, LCD_DIRTY + 4), dx1 = dx + I(lcd, LCD_DIRTY + 8), dy1 = dy + I(lcd, LCD_DIRTY + 12);
    dx = dx < 0 ? 0 : dx, dy = dy < 0 ? 0 : dy, dx1 = dx1 > W ? W : dx1, dy1 = dy1 > H ? H : dy1;
    if (!fb || I(lcd, LCD_FORMAT) != LCD_BGRA8888 || I(lcd, LCD_LINE_LENGTH) != 4 * W) return 0;
    /* only what this frame draws again: elsewhere the screen still holds the last glass */
    if (sx < dx || sy < dy || sx + w > dx1 || sy + h > dy1) return 0;
    int x0 = sx - REACH < dx ? dx : sx - REACH, y0 = sy - REACH < dy ? dy : sy - REACH,
        x1 = sx + w + REACH > dx1 ? dx1 : sx + w + REACH, y1 = sy + h + REACH > dy1 ? dy1 : sy + h + REACH,
        cw = (x1 - x0) / CELL, ch = (y1 - y0) / CELL;
    if (cw > MOST_W) cw = MOST_W;
    if (ch > MOST_H) ch = MOST_H;
    if (cw < 2 || ch < 2) return 0;
    if (!cells && !(cells = calloc(MOST_W * MOST_H, sizeof *cells))) return 0;
    for (int j = 0; j < ch; ++j)
        for (int i = 0; i < cw; ++i) {
            const unsigned *s = fb + (y0 + j * CELL) * W + x0 + i * CELL;
            unsigned rb = 0, g = 0, *c = cells[j * MOST_W + i];
            for (int k = 0; k < CELL; ++k, s += W)
                for (int m = 0; m < CELL; ++m) rb += s[m] & 0xff00ffu, g += s[m] >> 8 & 255;
            c[0] = (rb & 0xffff) * 16, c[1] = g * 16, c[2] = (rb >> 16) * 16; /* 16 px, 256ths */
        }
    for (int pass = 0; pass < 3; ++pass) {
        for (int j = 0; j < ch; ++j) smooth(cells[j * MOST_W], cw, 3);
        for (int i = 0; i < cw; ++i) smooth(cells[i], ch, 3 * MOST_W);
    }
    /* the brightest square under it, and what of its light has to go before the white goes on */
    unsigned keep = 256, most = 0, top[3] = { 0, 0, 0 }, white = p->light ? 184 : 43; /* .72, .17 of 256 */
    if (!p->light) {
        for (int j = (sy - y0) / CELL; j < ch && j * CELL + y0 < sy + h; ++j)
            for (int i = (sx - x0) / CELL; i < cw && i * CELL + x0 < sx + w; ++i) {
                const unsigned *c = cells[j * MOST_W + i];
                unsigned v[3] = { c[2], c[1], c[0] }, l = neo_light_of(v);
                if (l > most) most = l, top[0] = v[0], top[1] = v[1], top[2] = v[2];
            }
        for (; keep > 12; keep -= 4) {
            unsigned v[3];
            for (int c = 0; c < 3; ++c) v[c] = ((top[c] * keep >> 8) * (256 - white) >> 8) + white * 255;
            if (neo_light_of(v) <= WHITE_READS) break;
        }
    }
    unsigned part = keep * (256 - white) >> 8; /* of 256 */
    for (int j = 0; j < ch; ++j)
        for (int i = 0; i < cw; ++i)
            for (int c = 0; c < 3; ++c) {
                unsigned *v = &cells[j * MOST_W + i][c];
                *v = (*v * part >> 8) + white * 255;
            }
    unsigned *px = (unsigned *)bitmap_lock_buffer_for_write(p->img);
    if (!px) return 0;
    unsigned line = bitmap_get_line_length(p->img) / 4;
    int R = p->R > RIM ? RIM : p->R;
    for (int y = 0; y < h; ++y, px += line) {
        int gy = 2 * (sy + y - y0) + 1 - CELL, j; /* in 1/8 squares from the first one's middle */
        gy = gy < 0 ? 0 : gy > 2 * CELL * (ch - 1) ? 2 * CELL * (ch - 1) : gy;
        j = gy / (2 * CELL);
        unsigned fy = (unsigned)(gy % (2 * CELL)), row[MOST_W][3];
        for (int i = 0; i < cw; ++i)
            for (int c = 0; c < 3; ++c)
                row[i][c] = cells[j * MOST_W + i][c] * (2 * CELL - fy) + cells[(j + 1 < ch ? j + 1 : j) * MOST_W + i][c] * fy;
        for (int x = 0; x < w; ++x) {
            int gx = 2 * (sx + x - x0) + 1 - CELL, i;
            gx = gx < 0 ? 0 : gx > 2 * CELL * (cw - 1) ? 2 * CELL * (cw - 1) : gx;
            i = gx / (2 * CELL);
            unsigned fx = (unsigned)(gx % (2 * CELL)), out = 255u << 24;
            const unsigned *a = row[i], *b = row[i + 1 < cw ? i + 1 : i];
            for (int c = 0; c < 3; ++c) { /* the picture's pixels are R, G, B, A */
                unsigned v = (a[c] * (2 * CELL - fx) + b[c] * fx) >> 14;
                out |= (v > 255 ? 255 : v) << (16 - 8 * c);
            }
            int ex = x < R ? x : w - 1 - x < R ? w - 1 - x : R, ey = y < R ? y : h - 1 - y < R ? h - 1 - y : R;
            if (ex < R && ey < R)
                out = (out & 0xffffffu) | (unsigned)(neo_covered(ex, ey, w, h, p->R) * 255 + .5f) << 24;
            px[x] = out;
        }
    }
    bitmap_unlock_buffer(p->img);
    p->x = sx, p->y = sy;
    return 1;
}
/* The glass at x, y, w, h of the canvas; what its words are written in. */
unsigned neo_glass(void *canvas, int x, int y, int w, int h, int R, int light) {
    static unsigned uses;
    void *lcd = P(canvas, CANVAS_LCD);
    int sx = I(canvas, CANVAS_X) + x, sy = I(canvas, CANVAS_Y) + y;
    unsigned fill = (unsigned)I(lcd, LCD_FILL_COLOR);
    pane_t *p = &panes[0];
    for (unsigned i = 0; i < sizeof panes / sizeof *panes; ++i) {
        if (panes[i].img && panes[i].w == w && panes[i].h == h && panes[i].R == R && panes[i].light == light) {
            p = &panes[i];
            break;
        }
        if (panes[i].used < p->used) p = &panes[i];
    }
    int same = p->img && p->w == w && p->h == h && p->R == R && p->light == light;
    if (!same) {
        if (p->img) bitmap_destroy(p->img);
        p->img = bitmap_create_ex((unsigned)w, (unsigned)h, (unsigned)w * 4, 1 /* RGBA8888 */);
        p->w = w, p->h = h, p->R = R, p->light = light, p->x = p->y = -1;
    }
    p->used = ++uses;
    if (p->img && (pane_make(p, lcd, sx, sy) || (p->x == sx && p->y == sy))) {
        rect_t from = { 0, 0, w, h }, to = { x, y, w, h };
        canvas_draw_image(canvas, p->img, &from, &to);
    } else /* a part of it alone is drawn, and there is none yet: a flat pane */
        neo_box(canvas, x, y, w, h, R, light ? NB_PANE_LIGHT : NB_PANE_DARK);
    neo_box(canvas, x, y, w, h, R, NB_TOAST); /* its fine edge and its shadow */
    stock_canvas_set_fill_color(canvas, fill);
    return light ? 0xff111214u : WHITE;
}

#include "neo_lens.inc"
/* The lock screen slider's glass at 0, 0 of its canvas, w x h, its ends round. again: what is behind it has changed; the
 * picture is kept between, for a slide draws the slider alone. 1 when it is up to date (a frame that draws only a part
 * of what is round it cannot make it, and shows the last). */
int neo_lens(void *canvas, int w, int h, int again) {
    static void *img;
    static int made;
    void *lcd = P(canvas, CANVAS_LCD);
    int W = I(lcd, LCD_W), H = I(lcd, LCD_H), x0 = I(canvas, CANVAS_X) - LENS_PAD, y0 = I(canvas, CANVAS_Y) - LENS_PAD,
        x1 = x0 + w + 2 * LENS_PAD, y1 = y0 + h + 2 * LENS_PAD, dx = I(lcd, LCD_DIRTY), dy = I(lcd, LCD_DIRTY + 4);
    const unsigned *fb = P(lcd, LCD_OFFLINE_FB);
    if ((again || !made) && fb && I(lcd, LCD_FORMAT) == LCD_BGRA8888 && I(lcd, LCD_LINE_LENGTH) == 4 * W && x0 >= 0 && y0 >= 0 &&
        x1 <= W && y1 <= H && x0 >= dx && y0 >= dy && x1 <= dx + I(lcd, LCD_DIRTY + 8) && y1 <= dy + I(lcd, LCD_DIRTY + 12)) {
        if (!img) img = bitmap_create_ex((unsigned)w, (unsigned)h, (unsigned)w * 4, 1 /* RGBA8888 */);
        unsigned *to = img ? (unsigned *)bitmap_lock_buffer_for_write(img) : 0;
        if (to) {
            made = lens_draw(fb + y0 * W + x0, W, to, (int)(bitmap_get_line_length(img) / 4), w, h);
            bitmap_unlock_buffer(img);
            again = !made;
        }
    }
    if (made) {
        rect_t box = { 0, 0, w, h };
        canvas_draw_image(canvas, img, &box, &box);
    } else
        neo_box(canvas, 0, 0, w, h, h / 2, NB_SLIDE);
    return made && !again;
}

/* The page win is light where a pop-up lies: Cover Flow's by its own Background, Now Playing's and the lock screen's
 * dark in either half, a list's by the half it is painted in. */
int neo_page_light(void *win) {
    if (g_lockscreen_pageflag || !win || win == st.np_win || neo_big_page(win) || recap_page(win) || photo_shown(win)) return 0;
    return cf_ground_on(win) ? cf_ground_white() : ipod_light();
}
/* The page a pop-up lies over: the first window that is one, under any dialog. */
void *neo_page_under(void) {
    void *wm = window_manager();
    for (int i = (int)widget_count_children(wm) - 1; i >= 0; --i) {
        void *w = widget_get_child(wm, (unsigned)i);
        if (!tk_strcmp(widget_get_type(w), "window")) return w;
    }
    return 0;
}

/* A message is up: what would show through its edges, cut in half, steps aside (Now Playing's bar and times, Cover
 * Flow's album name). */
int neo_message_up(void) {
    if (note_up()) return 1;
    void *top = window_manager_get_top_window(window_manager());
    const char *name = top ? widget_get_prop_str(top, "name", "") : "";
    return !tk_strcmp(name, "msginfo_dialog") || !tk_strcmp(name, "checkfw_dialog");
}
/* A message: words on glass near the foot, or where those were; x, y the canvas's place on the screen. */
void neo_message(void *canvas, const char *s, int x, int y) {
    int wide = 0, n = neo_block(canvas, s, 0, 0, 291, 22, 17, SEMI, 0, &wide), h = n > 1 ? 22 * n + 22 : 48;
    if (!n) return;
    void *page = neo_page_under();
    int w = wide + 72 > 335 ? 335 : wide + 72 < 150 ? 150 : wide + 72,
        foot = page && page == st.np_win ? 270 : cf_ground_on(page) ? 286 : 294, top = foot - h;
    unsigned ink = neo_glass(canvas, (375 - w) / 2 - x, top - y, w, h, 24, neo_page_light(page));
    neo_block(canvas, s, 188 - x, top + (h - 22 * n) / 2 - y, 291, 22, 17, SEMI, ink, 0);
}
