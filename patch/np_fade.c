/* Now Playing opening: the page before it fades into it. Every opener ends in playing_page_init (ringnav_playing), and
 * its first paint used to replace the list in one frame. Cover Flow's pick keeps its own turn (coverflow_land.c).
 * No page is painted twice for it: the old one is what the screen's buffer holds as the song is picked, the new one
 * what the first real paint leaves there, both in the screen's final colours (after Night Shift and the 16-bit
 * levels, dither.c). In between the window and the top line are not painted at all (np_fade_skip), and each frame is a
 * mix written straight into that buffer. The player starts inside stock's init, before any of it.
 * Up Next and Cover Flow over an open Now Playing come and go the same way (np_fade_keep, np_fade_show): there no page
 * is built, so the caller takes the picture, changes the page and says so. */
#include "coverflow.h"
#include "dither.h"
#include "neo.h"

#define FADE_MS 240
#define FADE_COVER_MS 150 /* the wait for this song's cover: without it the last song's would fade in, then change */
#define FADE_PAINT_MS 600 /* and for a first paint that never comes */
#define FADE_W CF_VIEW_W
#define FADE_H FLIP_H
#define FADE_BYTES (FADE_W * FADE_H * 4)
int np_art_ready(void);  /* navigation.c */
void np_art_forget(void);
void *np_window(void);   /* the open Now Playing */
void neo_np_cover(const char *file); /* neo.c */
int np_veiled(void *w);
void *dither_lcd(void);  /* dither.c */

enum { FADE_NONE, FADE_COVER, FADE_PAINT, FADE_RUN };
static struct {
    void *win;
    unsigned *from, *to; /* the two pages, FADE_W x FADE_H of the screen's pixels */
    unsigned timer, at, t0;
    int state, ms, bar;  /* ms: the frame's; bar: the top line's rows were painted */
    int fresh;           /* a song just picked: the last one's cover may still be up */
    void *was;           /* the window in front as np_fade_keep took its picture */
    void *held;          /* the widget whose children are kept from painting, and its clip */
    int clip[4];
} nf __attribute__((section(".scratch")));

/* From the pick until the last frame (the idle loop's sleep); painting: the cover's load would stop a frame. */
int np_fading(void) { return nf.state != FADE_NONE; }
int np_fade_moving(void) { return nf.state >= FADE_PAINT; }

static void fade_show(void) {
    void *line = *(void *const *)system_bar;
    if (nf.win) widget_invalidate_force(nf.win, 0);
    if (line) widget_invalidate_force(line, 0);
}
/* Over, or given up: the pages painted by themselves again. */
static void fade_end(void) {
    int live = nf.state != FADE_NONE;
    stop_timer(&nf.timer);
    nf.state = FADE_NONE;
    if (live) fade_show();
    free(nf.from);
    free(nf.to);
    nf.from = nf.to = 0, nf.win = nf.was = 0, nf.fresh = 0;
}
/* A press while it runs acts on the page itself (ringnav_input). */
void np_fade_stop(void) {
    if (np_fading()) fade_end();
}
static int fade_gone(void *ctx, void *event) {
    if (ctx != nf.win) return 0;
    nf.win = 0; /* going: nothing of it to paint */
    fade_end();
    widget_invalidate_force(window_manager(), 0);
    return 0;
}

/* The screen as it is, kept. Not without the memory: the page then changes at once, as it did. */
static void fade_take(void) {
    void *lcd = dither_lcd();
    if (!g_backlight_status || g_lockscreen_pageflag || coverflow_landing() || !lcd || I(lcd, LCD_W) != FADE_W ||
        I(lcd, LCD_H) != FADE_H || I(lcd, LCD_LINE_LENGTH) != FADE_W * 4 || !P(lcd, LCD_OFFLINE_FB) ||
        mem_available_kb() < 2 * FADE_BYTES / 1024 + MP4_SPARE_KB)
        return;
    if ((nf.from = calloc(FADE_BYTES, 1))) memcpy(nf.from, P(lcd, LCD_OFFLINE_FB), FADE_BYTES);
    pane_fade_end(); /* Home's own, as far as it came: this one goes on from there */
}
/* The song is picked, Now Playing (win) not built yet. Not over another Now Playing, whose song changes in place. */
void np_fade_from(void *win) {
    void *wm = window_manager(), *top = window_manager_get_top_window(wm);
    fade_end();
    if (top == win) { /* it may be in front already, still empty: the page under it */
        top = 0;
        for (unsigned i = widget_count_children(wm); i-- && !top;)
            if (widget_get_child(wm, i) != win) top = widget_get_child(wm, i);
    }
    if (top && tk_strcmp(widget_get_prop_str(top, "name", ""), "playing_page")) fade_take();
}

/* The picked song's cover isn't the player's yet: its album's from Cover Flow, or none. The song's own follows. */
static void fade_cover(void) {
    unsigned at, n;
    void *r = queue_now(&at, &n);
    char url[600] = "file://";
    if (r) art_path(url + 7, album_key(r), "");
    neo_np_cover(r && file_size(url + 7) > 0 ? url : "play_defaultcover");
    np_art_forget();
}
static int fade_tick(const void *unused) {
    void *wm = window_manager();
    unsigned now = (unsigned)time_now_ms();
    /* anything else ends it at once: a pop-up or another page in front, a touch, the screen off */
    if (window_manager_get_top_window(wm) != nf.win || window_manager_get_pointer_pressed(wm) || !g_backlight_status ||
        window_manager_is_animating(wm) || (nf.state == FADE_PAINT && now - nf.at > FADE_PAINT_MS) ||
        (nf.state == FADE_RUN && nf.ms >= FADE_MS)) {
        nf.timer = 0;
        fade_end();
        return 0;
    }
    if (nf.state == FADE_COVER && (np_art_ready() || now - nf.at >= FADE_COVER_MS)) {
        if (nf.fresh && !np_art_ready()) fade_cover();
        nf.state = FADE_PAINT, nf.at = now;
        fade_show();
    } else if (nf.state == FADE_RUN) {
        int ms = (int)(now - nf.t0);
        /* a slow frame slows the fade, it never skips (coverflow_land.c's rule) */
        if (ms - nf.ms > 4 * FLIP_TICK_MS) ms = nf.ms + 2 * FLIP_TICK_MS, nf.t0 = now - (unsigned)ms;
        nf.ms = ms < FADE_MS ? ms : FADE_MS;
        fade_show();
    }
    return 8; /* RET_REPEAT */
}
/* Now Playing is built (win), or was refused (0). */
void np_fade_to(void *win) {
    if (!nf.from || nf.state != FADE_NONE) return;
    if (!win || !(nf.to = calloc(FADE_BYTES, 1)) || !(nf.timer = timer_add(fade_tick, 0, FLIP_TICK_MS))) {
        fade_end();
        return;
    }
    nf.win = win, nf.bar = 0, nf.ms = 0, nf.at = (unsigned)time_now_ms();
    nf.state = win != np_window() || np_art_ready() ? FADE_PAINT : FADE_COVER;
    if (!widget_get_prop_int(win, "_fades", 0)) { /* Now Playing's may come and go many times */
        widget_set_prop_int(win, "_fades", 1);
        widget_on(win, EVT_DESTROY, fade_gone, win);
    }
    bar_title_name(win); /* now: bar_title_sync's comes after the top line is drawn, a frame late */
    fade_show();
}

/* Now Playing, and the two pages over it that fade. */
static int fade_page(void *w) {
    const char *name = widget_get_prop_str(w, "name", "");
    return w == np_window() || !tk_strcmp(name, "upnext_page") || !tk_strcmp(name, "coverflow_page");
}
/* One of them is about to change into another: the screen as it is. */
void np_fade_keep(void) {
    void *top = window_manager_get_top_window(window_manager());
    fade_end();
    if (!np_window() || !top || !fade_page(top)) return;
    fade_take();
    nf.was = top;
}
/* It has: the page now in front fades in. fresh: Now Playing, with a song just picked. An artist's page on its way to
 * Cover Flow is unseen (navigation.c cf_veil), and artist_cf_open calls this again; anything else opens as it does. */
void np_fade_show(int fresh) {
    void *wm = window_manager(), *top = window_manager_get_top_window(wm);
    if (!nf.from) return;
    nf.fresh |= fresh;
    if (nf.state != FADE_NONE || np_veiled(top)) return; /* Now Playing was built, with a fade of its own */
    if (!top || top == nf.was || !fade_page(top) || window_manager_is_animating(wm)) {
        fade_end();
        return;
    }
    bar_title_sync(top);
    np_fade_to(top);
}

/* The window's paint and the top line's (ringnav_paint_bg, ringnav_paint) while the screen is the fade's: nothing of
 * them is drawn, and a clip off the screen makes stock pass over their children. A paint aside (stock's window
 * snapshots) is drawn in full. */
int np_fade_skip(void *w, void *canvas) {
    if ((nf.state != FADE_COVER && nf.state != FADE_RUN) || !w || (w != nf.win && w != *(void *const *)system_bar) ||
        P(canvas, CANVAS_LCD) != dither_lcd())
        return 0;
    static const int off[4] = { 2 * FADE_W, 2 * FADE_H, 1, 1 };
    canvas_get_clip_rect(canvas, nf.clip);
    canvas_set_clip_rect(canvas, off);
    nf.held = w;
    return 1;
}
int np_fade_skipped(void *w, void *canvas) {
    if (!w || w != nf.held) return 0;
    canvas_set_clip_rect(canvas, nf.clip);
    nf.held = 0;
    return 1;
}

/* A frame is about to be shown (dither_end), x, y, w, h of the buffer drawn: 1 when its pixels are the fade's, final. */
int np_fade_frame(unsigned *fb, int x, int y, int w, int h) {
    if (nf.state < FADE_PAINT) return 0;
    unsigned at = (unsigned)(y * FADE_W + x), n = (unsigned)w * 4;
    if (nf.state == FADE_PAINT) { /* the new page, kept; the old one stays up until all of it is there */
        dither_rows(fb + at, FADE_W, x, y, w, h);
        for (int j = 0; j < h; ++j, at += FADE_W) memcpy(nf.to + at, fb + at, n), memcpy(fb + at, nf.from + at, n);
        if (w == FADE_W && !y && h >= TOP) nf.bar = 1;
        if (w == FADE_W && y <= TOP && y + h == FADE_H) {
            if (!nf.bar) memcpy(nf.to, nf.from, FADE_W * TOP * 4); /* it changes as the fade ends */
            nf.state = FADE_RUN, nf.ms = 0, nf.t0 = (unsigned)time_now_ms();
        }
        return 1;
    }
    unsigned k = (unsigned)coverflow_flip_eased(nf.ms, FADE_MS) >> 8;
    for (int j = 0; j < h; ++j, at += FADE_W) {
        const unsigned *a = nf.from + at, *b = nf.to + at;
        unsigned *o = fb + at;
        if (k >= 256)
            memcpy(o, b, n);
        else /* b's alpha: Night Shift's mark of a pixel it has done */
            for (int i = 0; i < w; ++i) o[i] = a[i] == b[i] ? b[i] : tilt_mix(a[i], b[i], k) | (b[i] & 0xff000000u);
    }
    if (k < 256) dither_rows(fb + (unsigned)(y * FADE_W + x), FADE_W, x, y, w, h);
    return 1;
}
