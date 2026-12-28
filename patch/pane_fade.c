/* Home's right side changing between the playing song's dark blur and the other rows' plain ground: it fades, the time
 * and the battery over it too (Q2 Core 1.9.9; it changed in one frame). np_fade.c's way, for those columns alone: the
 * picture before is what the screen's buffer holds as the wheel moves, a fade still on its way included, so a fast spin
 * goes on from what is seen; the one after is the first frame both the pane and the top line painted. Each frame is a
 * mix of the two in that buffer, whatever else it draws, so the list beside it moves as it did. */
#include "coverflow.h"
#include "dither.h"
#include "neo.h"

#define PF_MS 220
#define PF_PAINT_MS 200 /* for a first paint that never comes */
#define PF_X HOME_SPLIT_W
#define PF_W (CF_VIEW_W - HOME_SPLIT_W)
#define PF_BYTES (PF_W * FLIP_H * 4)
void *dither_lcd(void); /* dither.c */
void rowpics_quiet(int on); /* rowpics.c: the list beside it is what it was, its rows' pictures stay */

static struct {
    void *win;           /* Home's window; 0: nothing runs */
    unsigned *from, *to; /* before and after, PF_W x FLIP_H of the screen's pixels */
    unsigned timer, at, t0;
    int ms;              /* the frame's; 0: `to` isn't there yet, so `from` stands */
    int need, painted;   /* `to` is to be taken: painted has 1 the pane, 2 the top line */
    int row;             /* the screen's, where the list last painted */
} pf __attribute__((section(".scratch")));

int pane_fading(void) { return pf.win != 0; }
/* Home is what the screen shows: a page or a pop-up that opens before the next tick has its first frame to itself. */
static int pf_seen(void) {
    void *wm = window_manager();
    return pf.win && window_manager_get_top_window(wm) == pf.win && !window_manager_is_animating(wm);
}

/* The columns, painted again: in the pane's window and in the top line. */
static void pf_show(void *win) {
    void *line = *(void *const *)system_bar;
    rect_t pane = { PF_X, 0, PF_W, FLIP_H - TOP }, top = { PF_X, 0, PF_W, TOP };
    rowpics_quiet(1);
    if (win) widget_invalidate_force(win, &pane);
    if (line) widget_invalidate_force(line, &top);
    rowpics_quiet(0);
}
/* Over, or given up: the pane painted by itself again. */
void pane_fade_end(void) {
    void *win = pf.win;
    stop_timer(&pf.timer);
    free(pf.from);
    free(pf.to);
    memset(&pf, 0, sizeof pf);
    if (win) pf_show(win);
}
static int pf_tick(const void *unused) {
    void *wm = window_manager();
    unsigned now = (unsigned)time_now_ms();
    /* another page or a pop-up in front, a touch, the screen off: it ends at once */
    if (!pf_seen() || window_manager_get_pointer_pressed(wm) || !g_backlight_status || g_lockscreen_pageflag ||
        (pf.need && now - pf.at > PF_PAINT_MS) || pf.ms >= PF_MS) {
        pf.timer = 0;
        pane_fade_end();
        return 0;
    }
    if (pf.ms) {
        int ms = (int)(now - pf.t0);
        /* a slow frame slows it, it never skips (np_fade.c) */
        if (ms - pf.ms > 4 * FLIP_TICK_MS) ms = pf.ms + 2 * FLIP_TICK_MS, pf.t0 = now - (unsigned)ms;
        pf.ms = ms < PF_MS ? ms : PF_MS;
        /* one pixel asks for the frame, on the row the list paints: there its own frame grows by nothing */
        rect_t ask = { PF_X, pf.row < TOP || pf.row >= FLIP_H ? 0 : pf.row - TOP, 1, 1 };
        rowpics_quiet(1);
        widget_invalidate_force(pf.win, &ask);
        rowpics_quiet(0);
    }
    return 8; /* RET_REPEAT */
}
/* The pane on win, Home's window, has just changed. turns: from one ground to the other, from what is on the screen now;
 * else only what lies on it, and a fade on its way goes on, to that. Both are painted in the next frame either way:
 * without the memory, or with a finger down, that is all. */
void pane_fade(void *win, int turns) {
    void *wm = window_manager(), *lcd = dither_lcd();
    if (!turns && !pf.win) return;
    if (turns) {
        const unsigned *fb = lcd ? P(lcd, LCD_OFFLINE_FB) : 0;
        int can = fb && win && g_backlight_status && !g_lockscreen_pageflag && !np_fading() &&
                  window_manager_get_top_window(wm) == win && !window_manager_is_animating(wm) &&
                  !window_manager_get_pointer_pressed(wm) && I(lcd, LCD_W) == CF_VIEW_W && I(lcd, LCD_H) == FLIP_H &&
                  I(lcd, LCD_LINE_LENGTH) == CF_VIEW_W * 4;
        if (can && !pf.win && mem_available_kb() >= 2 * PF_BYTES / 1024 + MP4_SPARE_KB) {
            pf.from = calloc(PF_BYTES, 1), pf.to = calloc(PF_BYTES, 1);
            pf.timer = pf.from && pf.to ? timer_add(pf_tick, 0, FLIP_TICK_MS) : 0;
        }
        if (!can || !pf.timer) {
            pane_fade_end();
            pf_show(win);
            return;
        }
        for (int y = 0; y < FLIP_H; ++y) memcpy(pf.from + y * PF_W, fb + y * CF_VIEW_W + PF_X, PF_W * 4);
        pf.win = win, pf.ms = 0;
    }
    pf.need = 1, pf.painted = 0, pf.at = (unsigned)time_now_ms();
    pf_show(win);
}

/* The pane (1) or the top line over it (2) was drawn on canvas. */
void pane_fade_painted(int what, void *canvas) {
    if (pf.need && P(canvas, CANVAS_LCD) == dither_lcd()) pf.painted |= what;
}
/* The pane need not be drawn on canvas: the frame's pixels there are the fade's. */
int pane_fade_holds(void *canvas) { return !pf.need && pf_seen() && P(canvas, CANVAS_LCD) == dither_lcd(); }

/* a to b, k of 256, brought to the screen's levels (dither.h); the last bits' threshold add2 and add1. Alpha is b's: Night
 * Shift's mark of a pixel it has done. */
__attribute__((flatten)) static inline unsigned pf_px(unsigned a, unsigned b, unsigned k, unsigned add2, unsigned add1) {
    unsigned j = 256 - k, rb = ((a & 0xff00ffu) * j + (b & 0xff00ffu) * k) >> 8 & 0xff00ffu,
             g = ((a >> 8 & 0xffu) * j + (b >> 8 & 0xffu) * k) & 0xff00u;
    return dither_px((b & 0xff000000u) | rb | g, add2, add1);
}
__attribute__((flatten)) /* as pf_px: -Oz would call them per pixel */
static void pf_mix(unsigned *fb, unsigned k) {
    for (int y = 0; y < FLIP_H; ++y) {
        const unsigned *s = dither_steps[y & 3], *a = pf.from + y * PF_W, *b = pf.to + y * PF_W;
        unsigned *o = fb + y * CF_VIEW_W + PF_X, t2[4], t1[4], last[8] = { ~a[0] };
        for (int i = 0; i < 4; ++i) t2[i] = s[(PF_X + i) & 3] & 0x070007u, t1[i] = s[(PF_X + i) & 3] & 0x0300u;
        int i = 0;
        for (; i + 4 <= PF_W; i += 4) { /* a ground is the same four pixels over and over: so is its mix */
            const unsigned *p = a + i, *q = b + i;
            if (p[0] == last[0] && p[1] == last[1] && p[2] == last[2] && p[3] == last[3] && q[0] == last[4] &&
                q[1] == last[5] && q[2] == last[6] && q[3] == last[7])
                o[i] = o[i - 4], o[i + 1] = o[i - 3], o[i + 2] = o[i - 2], o[i + 3] = o[i - 1];
            else
                for (int n = 0; n < 4; ++n) last[n] = p[n], last[n + 4] = q[n], o[i + n] = pf_px(p[n], q[n], k, t2[n], t1[n]);
        }
        for (; i < PF_W; ++i) o[i] = pf_px(a[i], b[i], k, t2[i & 3], t1[i & 3]);
    }
}
/* A frame is about to be shown (dither_end), x, y, w, h of the buffer drawn: 1 when all of it is final. Its columns are
 * mixed into every frame, whatever it painted, and shown with it (rects, the parts of the buffer the panel takes, 0 for
 * all of it; the window's own, cleared as the frame is over): so the list's glide paints the rows it passes over and no
 * more. */
int pane_fade_frame(unsigned *fb, int x, int y, int w, int h, int *rects) {
    if (!pf_seen()) return 0;
    if (x < PF_X) { /* the list's side, its own */
        int left = x + w < PF_X ? w : PF_X - x;
        dither_rows(fb + (unsigned)(y * CF_VIEW_W + x), CF_VIEW_W, x, y, left, h);
        pf.row = y + h / 2;
    }
    if (pf.need && pf.painted == 3 && x <= PF_X && x + w == CF_VIEW_W && !y && h == FLIP_H) {
        dither_rows(fb + PF_X, CF_VIEW_W, PF_X, 0, PF_W, FLIP_H);
        for (int j = 0; j < FLIP_H; ++j) memcpy(pf.to + j * PF_W, fb + j * CF_VIEW_W + PF_X, PF_W * 4);
        pf.need = 0;
        if (!pf.ms) pf.ms = FLIP_TICK_MS, pf.t0 = (unsigned)time_now_ms() - FLIP_TICK_MS; /* this frame moves already */
    }
    /* fast, then slow: 1 - (1 - t)^3, of 256 */
    unsigned u = 256 - 256 * (unsigned)pf.ms / PF_MS, k = 256 - (u * u * u >> 16);
    if (pf.ms && k < 256)
        pf_mix(fb, k);
    else
        for (int j = 0; j < FLIP_H; ++j)
            memcpy(fb + j * CF_VIEW_W + PF_X, (pf.ms ? pf.to : pf.from) + j * PF_W, PF_W * 4);
    x = x < PF_X ? x : PF_X;
    if (rects) { /* one, and the box round it */
        rects[0] = 1;
        rects[1] = rects[5] = x, rects[2] = rects[6] = 0;
        rects[3] = rects[7] = CF_VIEW_W - x, rects[4] = rects[8] = FLIP_H;
    }
    return 1;
}
