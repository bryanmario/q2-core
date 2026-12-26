/* Now Playing's More page (Q2 Core 1.1): the slide's second page, where the lyrics were, is the
 * playing song's menu, in the lyrics' own box: the progress bar and the page dots stay where they
 * are on every page. Its rows take a touch; on the page the wheel moves their selection and Centre
 * picks. The rows are painted here (np_more_paint, final colours), over buttons that only take the
 * touch: a style's states never decide what shows.
 * Save to Playlist, Go to Album, Go to Artist, Up Next and Start Mix are the hold menu's actions
 * (queue_menu.c qm_playing); Dismiss Queue stops and empties the queue (playback.c); Sleep Timer
 * opens stock's page; Playback Settings, last, is Settings' Playback, its speeds with it (Q2 Core 1.9.0).
 * Q2 Core 1.9.5: the lit block and the rows glide as every other list's do (glide.c), and the rows follow a finger. */
#include "navigation.h"
#include "neo.h"

#define NM_ROWS 8
#define NM_SHOWN 4 /* the rest scroll in */
#define NM_ROW 42
#define NM_TOP 6
enum { NM_PLAYLIST, NM_ALBUM, NM_ARTIST, NM_QUEUE, NM_MIX, NM_DISMISS, NM_SLEEP, NM_PLAYBACK };
static const char *const nm_names[NM_ROWS] = { "Save to Playlist", "Go to Album",   "Go to Artist",
                                               "Up Next",          "Start Mix",     "Dismiss Queue",
                                               "Sleep Timer",      "Playback Settings" };
static struct {
    void *box;
    int sel, top;
    unsigned timer;
    int down, claimed, from, from_x, from_y; /* a finger's drag; from: where the rows were, px */
    float y, off;                            /* the block's top and the rows' offset, px of the list, on their way */
    unsigned glide, last;                    /* the glide's timer and its last step */
} nm __attribute__((section(".scratch")));
int qm_playing(int what); /* queue_menu.c */
void playback_dismiss(void); /* playback.c */

int np_more_built(void) { return nm.box != 0; }
int np_more_on(void) {
    return nm.box && st.np_slide && widget_get_prop_int(st.np_slide, "value", 0) == 1;
}
/* The rows are to be painted again. */
static void nm_dirty(void) { widget_invalidate_force(nm.box, 0); }
#define NM_FAR ((NM_ROWS - NM_SHOWN) * NM_ROW) /* the offset at the last row */
/* ringnav_paint, for every widget: the box's rows, white on the blur, those under the white block near-black, Dismiss
 * Queue red. On the block's way a row's words turn as its edge passes over them. The box is all inside its page: it
 * slides and repaints with it. */
void np_more_paint(void *w, void *canvas) {
    if (!w || w != nm.box || !P(canvas, CANVAS_LCD)) return;
    int off = (int)(nm.off + .5f), by = (int)(nm.y - nm.off + 1000.5f) - 1000, end = NM_SHOWN * NM_ROW;
    int lit = ((int)nm.y + NM_ROW / 2) / NM_ROW == NM_DISMISS, was[4], clip[4];
    int x0 = I(canvas, CANVAS_X), y0 = I(canvas, CANVAS_Y) + NM_TOP;
    if (clip_within(canvas, was, clip, x0, y0 - NM_TOP, 375, NM_TOP + end)) {
        canvas_set_clip_rect(canvas, clip);
        neo_box(canvas, 18, NM_TOP + by, 339, NM_ROW, 12, lit ? NB_RED : NB_WHITE);
        canvas_set_clip_rect(canvas, was);
    }
    for (int i = off / NM_ROW; i < NM_ROWS && i * NM_ROW < off + end; ++i) {
        int y = i * NM_ROW - off, red = i == NM_DISMISS;
        for (int part = 0; part < 3; ++part) { /* above the block, on it, below it */
            int a = part == 0 ? y : part == 1 ? by : by + NM_ROW, b = part == 0 ? by : part == 1 ? by + NM_ROW : y + NM_ROW;
            a = a < y ? y : a, b = b > y + NM_ROW ? y + NM_ROW : b;
            a = a < 0 ? 0 : a, b = b > end ? end : b;
            if (b <= a || !clip_within(canvas, was, clip, x0, y0 + a, 375, b - a)) continue;
            unsigned ink = part == 1 ? lit ? WHITE : 0xff111214u : red ? 0xffff9c96u : WHITE;
            canvas_set_clip_rect(canvas, clip);
            neo_line(canvas, nm_names[i], 36, NM_TOP + y, 280, NM_ROW, 19, SEMI, ink, WORDS_LEFT);
            if (part == 1 && !lit && !red) neo_icon(w, canvas, "chevron", 330, NM_TOP + y + 14, ink);
            canvas_set_clip_rect(canvas, was);
        }
    }
    int track = end - 12, len = track * NM_SHOWN / NM_ROWS;
    neo_scroll_in(canvas, 364, NM_TOP + 6 + (track - len) * off / NM_FAR, len, 0xffffff, 128);
}
/* There at once: a touch, or another page in front. */
static void nm_there(void) {
    stop_timer(&nm.glide);
    nm.y = (float)(nm.sel * NM_ROW), nm.off = (float)(nm.top * NM_ROW);
}
/* glide.c's pace: 63% of the way in 60 ms, and a slow frame is gone on from, not leapt over. */
static int nm_glide(const void *unused) {
    unsigned now = (unsigned)time_now_ms();
    float dt = (float)(now - nm.last), y = nm.y, off = nm.off, to = (float)(nm.sel * NM_ROW), top = (float)(nm.top * NM_ROW);
    (void)unused;
    nm.last = now;
    if (!nm.box) return nm.glide = 0, 0;
    if (!g_backlight_status || !np_more_on() || window_manager_get_top_window(window_manager()) != st.np_win) {
        nm.glide = 0;
        nm.y = to, nm.off = top;
        nm_dirty();
        return 0;
    }
    dt = dt > 48 ? 48 : dt;
    nm.y += (to - y) * dt / (dt + 60), nm.off += (top - off) * dt / (dt + 60);
    float left = to - nm.y, more = top - nm.off;
    int there = left < .5f && left > -.5f && more < .5f && more > -.5f;
    if (there) nm.y = to, nm.off = top;
    if (off == top) { /* the rows stand: only what the block passes over */
        int a = (int)((y < nm.y ? y : nm.y) - top) - 8, b = (int)((y > nm.y ? y : nm.y) - top) + NM_ROW + 8;
        rect_t r = { 0, NM_TOP + a, 375, b - a };
        widget_invalidate_force(nm.box, &r);
    } else
        nm_dirty();
    if (!there) return 8; /* RET_REPEAT */
    nm.glide = 0;
    return 0;
}
static void nm_go(void) {
    if (nm.glide) return;
    nm.last = (unsigned)time_now_ms();
    nm.glide = timer_add(nm_glide, (void *)0, 16);
    if (!nm.glide) nm_there(), nm_dirty();
}
int np_more_gliding(void) { return nm.glide != 0; }
static int nm_run(const void *info) {
    int i = (int)(long)P(info, TIMER_CTX);
    nm.timer = 0;
    if (!nm.box || !st.np_win || window_manager_get_top_window(window_manager()) != st.np_win)
        return 0;
    if (i <= NM_MIX) {
        if (!qm_playing(i)) toast("Not Available for This Song");
    } else if (i == NM_DISMISS) {
        /* asked first (a stray Centre would clear the queue); Cancel starts lit,
         * Dismiss lights red (navigation.c danger_word) */
        struct {
            int kind, ms;
            char text[0x400];
        } prompt = { 1, 0, "Dismiss Queue?\nPlayback will stop and Up Next will be cleared." };
        if (navigator_to_with_context("dialog/confirminfo_dialog", &prompt) != 10 || !nm.box ||
            !st.np_win || window_manager_get_top_window(window_manager()) != st.np_win)
            return 0;
        playback_dismiss();
        navigator_back();
        toast("Queue Dismissed");
    } else if (i == NM_PLAYBACK)
        navigator_to("playset/playset_page");
    else
        navigator_to("systemset/sleepshutdown_page");
    return 0;
}
static int nm_click(void *ctx, void *event) {
    nm.sel = (int)(long)ctx + nm.top;
    nm_there();
    nm_dirty();
    if (!nm.timer) nm.timer = timer_add(nm_run, (void *)(long)nm.sel, 0); /* out of the row's own dispatch */
    return 0;
}
/* A finger's drag up or down the rows scrolls them; across, the pages slide as ever. */
void np_more_down(void *event) {
    nm.down = nm.claimed = 0;
    if (!event || !np_more_on() || window_manager_get_top_window(window_manager()) != st.np_win) return;
    int y = I(event, EVENT_Y);
    if (y < TOP + NM_TOP || y >= TOP + NM_TOP + NM_SHOWN * NM_ROW) return;
    nm.down = 1, nm.from = (int)(nm.off + .5f), nm.from_x = I(event, EVENT_X), nm.from_y = y;
}
static int nm_drag(void *ctx, void *event) {
    if (ctx != st.np_win || !nm.down) return 0;
    int dx = I(event, EVENT_X) - nm.from_x, dy = I(event, EVENT_Y) - nm.from_y, up = I(event, EVENT_TYPE) == EVT_POINTER_UP_BEFORE;
    if (up) nm.down = 0;
    if (!nm.claimed) {
        int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
        if (up || (ax < 14 && ay < 14)) return 0;
        if (ax > ay) {
            nm.down = 0;
            return 0;
        }
        unsigned stop[12];
        nm.claimed = 1;
        pointer_event_init(stop, EVT_POINTER_ABORT, ctx, nm.from_x, nm.from_y);
        widget_dispatch_event_to_target_recursive(ctx, stop);
        nm.from = (int)(nm.off + .5f), nm.from_y += dy, dy = 0; /* from here: the rows don't jump to the finger */
        nm.y = (float)(nm.sel * NM_ROW);
    }
    /* the rows are where the finger has them; let go, they glide to the nearest row's place */
    int off = nm.from - dy;
    off = off < 0 ? 0 : off > NM_FAR ? NM_FAR : off;
    stop_timer(&nm.glide);
    nm.off = (float)off, nm.top = (off + NM_ROW / 2) / NM_ROW;
    nm_dirty();
    if (up) nm_go();
    return STOP;
}
/* The wheel and Centre on the page; 0 off it, or during a scrub. */
int np_more_key(unsigned key) {
    if (!np_more_on() || st.scrub) return 0;
    if (key == KEY_CENTER) {
        nm_click((void *)(long)(nm.sel - nm.top), (void *)0);
        return 1;
    }
    if (key != KEY_NEXT && key != KEY_PREV) return 0;
    int to = nm.sel + (key == KEY_NEXT ? 1 : -1);
    if (to < 0 || to >= NM_ROWS) return 1;
    nm.sel = to;
    nm.top = to < nm.top ? to : to >= nm.top + NM_SHOWN ? to - NM_SHOWN + 1 : nm.top;
    nm_go();
    return 1;
}
void np_more_gone(void) {
    stop_timer(&nm.timer);
    stop_timer(&nm.glide);
    memset(&nm, 0, sizeof nm);
}
/* The box destroyed with whatever held it (stock rebuilding the page's lyrics area): forgotten, so
 * np_more_check builds it again rather than the lyrics showing (Q2 Core 1.3.9). */
static int nm_destroyed(void *box, void *event) {
    if (nm.box == box) nm.box = 0;
    return 0;
}
/* ringnav_playing: the box over stock's lyrics, in their view, a clear button a row for the touch. */
void np_more_build(void *win) {
    np_more_gone();
    if (!st.np_lrc) return;
    void *view = P(st.np_lrc, W_PARENT), *page = view ? P(view, W_PARENT) : (void *)0;
    if (!page) return;
    /* rows from right under the bar: up by the page's place in the window (0 since 1.2.9's lift).
     * Q2 Core 1.3.0 (white bars flickered at the top of the menu): the box is the page's own
     * child, its last, over the lyrics' view. As the view's child it hung 40 px above the view, and
     * a repaint of only that part (the bar's title or play icon changing, the top row's count)
     * skipped the view and the rows with it, leaving the window's white there. */
    int up = 0;
    for (void *p = page; p && p != win; p = P(p, W_PARENT)) up += I(p, W_Y);
    void *none = widget_lookup(page, "label_lyricmsg", 1); /* stock's "No Lyrics", shown and hidden as it likes */
    if (none) widget_move_resize(none, 0, -60, 10, 10);
    void *box = view_create(page, 0, -up, 375, NM_TOP + NM_SHOWN * NM_ROW);
    if (!box) return;
    widget_set_visible(view, 0, 0); /* the box is clear: nothing of the lyrics under it */
    /* what the page held above the lyrics (their heading's strips) would paint over the rows */
    for (unsigned i = 0, n = widget_count_children(page); i < n; ++i) {
        void *s = widget_get_child(page, i);
        if (s != view && s != box && I(s, W_Y) + I(s, W_H) <= I(view, W_Y) + 2)
            widget_set_visible(s, 0, 0);
    }
    for (int i = 0; i < NM_SHOWN; i++) {
        void *b = button_create(box, 0, NM_TOP + i * NM_ROW, 375, NM_ROW);
        widget_set_opacity(b, 0);
        widget_on(b, EVT_CLICK, nm_click, (void *)(long)i);
    }
    nm.box = box;
    widget_on(box, EVT_DESTROY, nm_destroyed, box);
    if (!widget_get_prop_int(win, "_nm", 0)) {
        widget_set_prop_int(win, "_nm", 1);
        widget_on(win, EVT_POINTER_MOVE_BEFORE, nm_drag, win);
        widget_on(win, EVT_POINTER_UP_BEFORE, nm_drag, win);
    }
    void *more = widget_lookup(win, "img_more", 1); /* the three dots: the page is the menu now */
    if (more) widget_set_visible(more, 0, 0), widget_set_sensitive(more, 0);
}
/* Q2 Core 1.4.0 (in 1.3.9, after a song started from a mix's Up Next, Now Playing's second
 * page was stock's lyrics again, not this menu). Whatever took the box away (destroyed, hidden, or
 * left on a page that is no longer the open Now Playing's), the menu is built again over the
 * lyrics as they are now. Each UI pass (lyric_poll), before it looks at the lyrics. */
void np_more_check(void) {
    void *win = st.np_win;
    if (!win) return;
    int ok = nm.box && widget_get_prop_int(nm.box, "visible", 1);
    if (ok) {
        void *p = nm.box;
        while (p && p != win) p = P(p, W_PARENT);
        ok = p == win;
    }
    if (ok) return;
    st.np_lrc = widget_lookup(win, "scroll_lrc", 1); /* the lyrics as they are now */
    np_more_build(win);
}
