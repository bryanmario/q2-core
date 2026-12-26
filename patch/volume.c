/* The volume panel: stock's volume dialog, drawn over Now Playing's times or on its own. */
#include "navigation.h"

/* The dialog vol_paint last drew, its value and the redraw timer. */
static struct {
    void *vol_dialog;
    int vol_drawn;
    unsigned vol_timer;
} vd __attribute__((section(".scratch")));

/* Every VOL_POLL_MS while the dialog vol_paint drew is still on top: a changed volume repaints it
 * whole. Stock's own invalidation of the hidden slider does not reliably reach the screen, so the
 * bar would stop following the wheel after a tick or two. */
static int vol_poll(const void *info) {
    void *top = window_manager_get_top_window(window_manager());
    void *vol = top && top == vd.vol_dialog ? widget_lookup(top, "slider_vol", 1) : (void *)0;
    if (!vol) {
        vd.vol_timer = 0;
        vd.vol_dialog = (void *)0;
        return 0; /* RET_OK: removed */
    }
    if (widget_get_prop_int(vol, "value", 0) != vd.vol_drawn)
        widget_invalidate_force(top, (void *)0);
    return 8; /* RET_REPEAT */
}

/* The volume, drawn by stock's dialog/volume_dialog itself: transparent and full-screen (its dimming highlight removed at
 * build time, tools/ipod.py), it opens on the wheel's volume and sets its slider_vol, clear (tools/ipod.py) and laid over
 * what neo_volume draws, so stock's partial repaints land on it and a finger drags it (it takes none hidden: tools/build.py
 * HIDDEN_TOUCH); vol_poll catches the changes those miss. */
void vol_paint(void *top, void *canvas) {
    void *wm = window_manager();
    if (!P(canvas, CANVAS_LCD) || tk_strcmp(widget_get_prop_str(top, "name", ""), "volume_dialog")) return;
    unsigned n = widget_count_children(wm);
    void *vol = widget_lookup(top, "slider_vol", 1), *label = widget_lookup(top, "label_vol", 1);
    if (n < 2 || !vol) return;
    int over = widget_get_child(wm, n - 2) == st.np_win && st.np_slider, y = over ? 221 : 246;
    if (g_lockscreen_pageflag) over = 2, y = 229;
    if (I(vol, W_Y) != y) widget_move_resize(vol, 0, y, 375, 58);
    if (label) widget_set_visible(label, 0, 0);
    int max = widget_get_prop_int(vol, "max", 100), level = widget_get_prop_int(vol, "value", 0);
    vd.vol_dialog = top;
    vd.vol_drawn = level;
    if (!vd.vol_timer) vd.vol_timer = timer_add(vol_poll, (void *)0, VOL_POLL_MS);
    neo_volume(top, canvas, max > 0 ? 100 * clamp_step(0, max, level) / max : 0, over);
}
