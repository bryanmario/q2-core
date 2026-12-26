/* Now Playing's bar: Classic's times and bar fitted to the track, the bar's title, the theme's
 * progress bar and its fill. */
#include "navigation.h"

static int bar_bold __attribute__((section(".scratch"))); /* the bar's title set bold (bar_title) */

/* Now Playing's "3 of 12", album and remaining time (slider max less value, stock's seconds, so a
 * drag or scrub previews it). Labels are written only when their source changes. */
void np_sync(void *top) {
    if (!top || top != st.np_win) return;
    st.np_bold = theme_font(st.np_title, ROLE_NP, st.np_bold); /* the title, as it changes */
    unsigned at, n;
    void *r = queue_now(&at, &n);
    const char *album = now_tag(r, REC_ALBUM);
    char s[24] = "";
    unsigned pos[2] = { at, n };
    unsigned h = hash_bytes(fnv(FNV_SEED, (const unsigned char *)album), (const unsigned char *)pos,
                            sizeof pos);
    if (h != st.np_hash) {
        st.np_hash = h;
        if (r) tk_snprintf(s, sizeof s, "%d of %d", (int)at + 1, (int)n);
        widget_set_text_utf8(st.np_pos, s);
        widget_set_text_utf8(st.np_album, album ? album : "");
        st.np_off = 0;
        stop_timer(&st.np_marquee); /* the next paint restarts it if the album overflows */
    }
    int max = widget_get_prop_int(st.np_slider, "max", 0),
        left = max - widget_get_prop_int(st.np_slider, "value", 0);
    static int unknown; /* the bar's length is not a song's */
    if (max != 100 || left != 100) unknown = 0;
    if ((left <= 0 || unknown) && r && !st.scrub && !st.held_sec) {
        /* Q2 Core 1.9.0: a song not playing yet showed the bar full, 0:00 and -0:00: the bar still had the song
         * before's end, or no length at all. Its length from the player, else as the library measured it. */
        int sec = 0, total = 0;
        player_playtime_and_length(&sec, &total);
        if (total <= 0) sec = 0, total = duration_seconds(r);
        if (sec < 0) sec = 0;
        if (total > 0 && sec < total) {
            widget_set_prop_int(st.np_slider, "max", total);
            widget_set_prop_int(st.np_slider, "value", sec);
            left = total - sec, unknown = 0;
        } else if (total <= 0) {
            widget_set_prop_int(st.np_slider, "max", 100);
            widget_set_prop_int(st.np_slider, "value", 0);
            left = -1, unknown = 1; /* not known: no time at all rather than -0:00 */
        }
    }
    if (left < -1) left = 0;
    if (left == st.np_left) return;
    st.np_left = left;
    if (left < 0)
        widget_set_text_utf8(st.np_remain, "");
    else
        clock_text(st.np_remain, 1, left);
}

/* The page in front: top, or under a pop-up the window it is over, read from the window manager's
 * stack, so a page that went from under a pop-up (the lock screen, opened over Search and closed)
 * is not still the one in front. The scan's dialog counts: it names the bar it covers. */
static void *page_past(void *top, void *lock) {
    void *wm = window_manager();
    unsigned i = widget_count_children(wm);
    while (top && top != st.msg_win && (top == lock || tk_strcmp(widget_get_type(top), "window")))
        top = i ? widget_get_child(wm, --i) : (void *)0;
    return top;
}
void *page_of(void *top) { return page_past(top, (void *)0); }

/* The window the top line belongs to. The lock screen covers the line and paints none, so the line under it is seen only
 * as it slides off: with the page it lies over, whose line this then is (Q2 Core 1.9.8). As the lock screen's own it had
 * no title, no clock and the page tone, a white bar over Now Playing in Light Mode. */
void *bar_top(void) {
    void *wm = window_manager(), *top = window_manager_get_top_window(wm), *lock = lockscreen_win();
    if (!lock || top != lock) return top;
    for (unsigned i = widget_count_children(wm); i--;) {
        void *w = widget_get_child(wm, i);
        if (w != lock && w != *(void *const *)system_bar) return w;
    }
    return top;
}
void *bar_page(void *top) { return page_past(top, lockscreen_win()); }

/* Time in Title off: the bar's centre names the page in front, as an iPod's, in Modern's bold:
 * Now Playing or Cover Flow, Home by coverflow_home_title (Q2 Pod; nothing with Show Wordmark off,
 * and no clock either way), else stock's title in the page's hidden navbar (scrlabel_title, or a
 * settings page's unnamed first child). A page showing its navbar and an untitled page keep the
 * clock; a pop-up or keyboard leaves the bar as it is. USB mode's page has neither title nor
 * clock, with Time in Title on or off, in every theme and Status Bar look; nor has Classic's lock
 * screen, whose date and clock are its own. Classic's Set Time and Update Library have no clock
 * either, so their titles show whole in its room: beside the clock the title's box has 91 px, the
 * scan's title is 104 px and the widest date being set 90. This runs in a paint, which drops the
 * label's invalidate, so bar_repaint follows; the clock waits for its timer. */
void bar_title(void *bar, void *top) {
    static const unsigned
        now_playing[] = { 'N', 'o', 'w', ' ', 'P', 'l', 'a', 'y', 'i', 'n', 'g', 0 },
        cover_flow[] = { 'C', 'o', 'v', 'e', 'r', ' ', 'F', 'l', 'o', 'w', 0 }, none = 0;
    void *page = bar_page(top);
    static int bare; /* a page with no clock in front (above); the last one's with none found */
    if (page) {
        const char *name = widget_get_prop_str(page, "name", "");
        bare = time_form(page) || !tk_strcmp(name, "saverscreen_page");
    }
    if (st.bar_title) { /* this bar names the page in its own label, the time beside it (neo_bar) */
        void *clock = bare != st.bar_titled ? widget_lookup(bar, "label_clock", 1) : (void *)0;
        if (!clock) return;
        st.bar_titled = bare;
        st.clock_key = 0;
        if (bare)
            widget_set_text(clock, &none);
        else
            rearm(&st.clock_timer, clock_due, 0); /* clock_show writes it again */
        if (!st.bar_timer) st.bar_timer = timer_add(bar_repaint, (void *)0, 0);
        return;
    }
    if (st.time_title && !st.bar_titled && !bare) return; /* the clock, every paint */
    if (!top || tk_strcmp(widget_get_type(top), "window")) return;
    void *label = widget_lookup(bar, "label_clock", 1);
    if (!label) return;
    const unsigned *title = bare ? &none : (void *)0; /* USB's: an empty title, so no clock */
    if (!st.time_title && !bare) {
        void *nav = widget_lookup(top, "view_navbar", 0), *t = (void *)0;
        if (nav && !widget_get_visible(nav)) {
            t = widget_lookup(nav, "scrlabel_title", 0);
            if (!t && widget_count_children(nav)) t = widget_get_child(nav, 0);
            if (t && tk_strcmp(widget_get_type(t), "hscroll_label")) t = (void *)0;
        }
        title = top == st.np_win                                                     ? now_playing
                : !tk_strcmp(widget_get_prop_str(top, "name", ""), "coverflow_page") ? cover_flow
                : t ? widget_get_text(t)
                    : (void *)0;
        if (title && !*title) title = (void *)0;
        static const unsigned null_name[] = { '(', 'n', 'u', 'l', 'l', ')', 0 };
        const unsigned *a = title, *b = null_name; /* stock's "%s" of a NULL name: no title */
        while (a && *a && *a == *b) ++a, ++b;
        if (a && !*a && !*b) title = (void *)0;
        if (home_menu(top)) {
            static unsigned name[16];
            const char *h = coverflow_home_title();
            unsigned i = 0;
            for (; h[i] && i < sizeof name / sizeof *name - 1; ++i) name[i] = (unsigned char)h[i];
            name[i] = 0;
            title = name;
        }
    }
    if (!title) {
        if (!st.bar_titled) return;
        st.bar_titled = 0;
        st.clock_key = 0; /* clock_show writes it again */
        if (bar_bold) label_font(label, 0);
        font_weight_mark(label, 0); /* a CJK title's mark, under bar_bold 0 too */
        bar_bold = 0;
        rearm(&st.clock_timer, clock_due, 0);
        return;
    }
    const unsigned *had = widget_get_text(label), *want = title;
    while (had && *had && *had == *want) ++had, ++want;
    int changed = !st.bar_titled || (had ? *had : 0u) != *want; /* Home's may be empty */
    if (changed) widget_set_text(label, title);
    st.bar_titled = 1;
    int bold =
        theme_font(label, ROLE_NP, bar_bold); /* a new Theme can change it under the same title */
    if ((changed || bold != bar_bold) && !st.bar_timer)
        st.bar_timer = timer_add(bar_repaint, (void *)0, 0);
    bar_bold = bold;
}

/* No knob in any state on a plain slider (tools/ipod.py plain_slider): Now Playing's, Quick
 * Settings' brightness and the settings slider pages'. The asset's style name has no theme entry,
 * and stock then reads what the inline style leaves out from its default slider style (0x6b887c),
 * whose icon is the knob: rounded_n, rounded_o focused or over, rounded_p pressed. With one, stock
 * draws it, sizes the dragger to it and fills and seeks short of the ends by half of it. An icon
 * that's no string reads as none (value_str). An empty one in the asset would too, as on stock's
 * own brightness bar, but stock then looks the image up at every paint. */
void slider_knobless(void *slider) {
    static const char *const knob[] = { "style:normal:icon", "style:pressed:icon",
                                        "style:over:icon", "style:focused:icon",
                                        "style:disable:icon" };
    for (unsigned i = 0; i < sizeof knob / sizeof *knob; ++i)
        widget_set_prop_int(slider, knob[i], 0);
}

/* Scrub (docs/internals.md#scrub-ipod) follows stock's own key seek (0x541b20): the page's 250 ms
 * timer stops, the slider and label_playtime preview the target, player_seek_time commits it once
 * on exit in track seconds (it adds a CUE track's start), and the timer restarts. */
/* The accent's light tone (Minimal's own accent: MINIMAL_FILL) fills the progress bar in every
 * state a touch passes through; a white fill (Minimal: a thicker line) marks the scrub. */
void slider_fill(void *slider, unsigned color) {
    static const char *const fill[] = { "style:normal:fg_color", "style:pressed:fg_color",
                                        "style:over:fg_color", "style:focused:fg_color" };
    for (unsigned i = 0; i < sizeof fill / sizeof *fill; ++i)
        widget_set_prop_int(slider, fill[i], (int)color);
    slider_knobless(slider);
}
/* Now Playing's own slider draws nothing: neo_np_bar is its bar. */
void np_fill(int scrub) {
    (void)scrub;
    if (!st.np_slider) return;
    static const char *const track[] = { "style:normal:bg_color", "style:pressed:bg_color", "style:over:bg_color",
                                         "style:focused:bg_color" };
    slider_fill(st.np_slider, 0);
    for (unsigned i = 0; i < sizeof track / sizeof *track; ++i) widget_set_prop_int(st.np_slider, track[i], 0);
    widget_invalidate_force(st.np_slider, (void *)0);
}

/* One part of Classic's bar, w wide at x, y: the stops' rows h high, then mirrored under them from
 * SCRUB_REFLECT_A/256 to the paper over SCRUB_REFLECT_ROWS. */
static void bar_part(void *canvas, const stops_t *s, int x, int y, int w, int h, unsigned paper) {
    paint_stops(canvas, x, y, w, h, s);
    for (int k = 0; k < SCRUB_REFLECT_ROWS; ++k) {
        int a = SCRUB_REFLECT_A * (SCRUB_REFLECT_ROWS - k) / SCRUB_REFLECT_ROWS;
        stock_canvas_set_fill_color(canvas, RGBA(mix(paper, stops_row(s, h - 1 - k, h), a, 256)));
        canvas_fill_rect(canvas, x, y + h + k, w, 1);
    }
}

/* Classic's bar (playing.scrubber.stops), an iPod classic's, bw wide and the theme's np_bar high at
 * x, y: the fill (the theme's own scheme's np_fill, another accent's band) over the first `on`
 * columns, the track's rows after them, a column at each end in the track's bottom line's colour
 * whatever the fill reaches, each mirrored under it. With mark, a scrub's cue on the gloss: a
 * diamond in the ink, NP_SCRUB_MARK each side of its middle row and column, at the fill's end, kept
 * inside the bar. 0 when the theme has none. The canvas's fill colour is left as it was. */
int ipod_bar(void *canvas, int x, int y, int bw, int on, int mark) {
    const theme_t *T = theme();
    const stops_t *track = &T->np_track[ipod_light()];
    if (track->n < 2) return 0;
    unsigned saved = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR), paper = scheme()->paper,
             line = track->rgb[track->n - 1];
    const stops_t side = { 2, { 0, 100 }, { line, line } };
    bar_part(canvas, T->np_fill.n && T->schemes[accent()].label ? &T->np_fill : &scheme()->sel, x,
             y, on, T->np_bar, paper);
    bar_part(canvas, track, x + on, y, bw - on, T->np_bar, paper);
    bar_part(canvas, &side, x, y, 1, T->np_bar, paper);
    bar_part(canvas, &side, x + bw - 1, y, 1, T->np_bar, paper);
    stock_canvas_set_fill_color(canvas, RGBA(scheme()->ink));
    int end = bw - 1 - NP_SCRUB_MARK, cx = on < NP_SCRUB_MARK ? NP_SCRUB_MARK : on,
        cy = y + (T->np_bar - 1) / 2;
    if (cx > end) cx = end;
    for (int j = -NP_SCRUB_MARK; mark && j <= NP_SCRUB_MARK; ++j) {
        int half = NP_SCRUB_MARK - (j < 0 ? -j : j);
        canvas_fill_rect(canvas, x + cx - half, cy + j, 2 * half + 1, 1);
    }
    stock_canvas_set_fill_color(canvas, saved);
    return 1;
}

/* Now Playing's bar over its slider, a mark on it while a scrub runs. */
void paint_scrubber(void *w, void *canvas) {
    if (!w || w != st.np_slider || !P(canvas, CANVAS_LCD)) return;
    int bw = I(w, W_W), lo = widget_get_prop_int(w, "min", 0),
        n = widget_get_prop_int(w, "max", 100) - lo,
        v = clamp_step(0, n, widget_get_prop_int(w, "value", 0) - lo);
    neo_np_bar(canvas, NP_IPOD_BAR_Y - I(w, W_Y), bw, n > 0 ? bw * v / n : 0, st.scrub);
}

/* The rows painter's bar (the volume panel, a card app's progress): the track's rows, then the
 * fill's, the theme's own scheme's (Classic Blue) or another accent's band, as Now Playing's bar
 * (ipod_bar). */
void paint_rows_bar(void *canvas, int x, int y, int w, int h, int fill_w) {
    const theme_t *T = theme();
    const unsigned (*rows)[NP_ROWS] = T->np_rows + 2 * ipod_light();
    const stops_t *band = T->schemes[accent()].label ? (const stops_t *)0 : &scheme()->sel;
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    for (int j = 0; j < h && j < NP_ROWS; ++j) {
        scrub_row(canvas, rows[0][j], x, y + j, w);
        if (fill_w > 0)
            scrub_row(canvas, band ? 0xff000000u | stops_row(band, j, h) : rows[1][j], x, y + j,
                      fill_w < w ? fill_w : w);
    }
    stock_canvas_set_fill_color(canvas, fill);
}
/* The Theme's progress bar over the asset's (Minimal's square 4px line): its np_bar, Modern's
 * NP_BAR_CLASSIC capsule or Classic's NP_BAR_IPOD (paint_scrubber draws it), and stock's play-state
 * glyph, which Minimal and Classic hide (playing.state.opacity). */
void np_theme(void) {
    static const char *const radius[] = { "style:normal:round_radius", "style:pressed:round_radius",
                                          "style:over:round_radius", "style:disable:round_radius",
                                          "style:focused:round_radius" };
    void *glyph = st.np_win ? widget_lookup(st.np_win, "img_playstate", 1) : (void *)0;
    const theme_t *T = theme();
    int h = T->np_bar;
    for (unsigned i = 0; st.np_slider && i < sizeof radius / sizeof *radius; ++i)
        widget_set_prop_int(st.np_slider, radius[i], h / 2);
    if (st.np_slider) widget_set_prop_int(st.np_slider, "bar_size", h);
    if (glyph) widget_set_opacity(glyph, 0 /* Classic */);
    /* Minimal: the album is paint_caps' capitals. */
    if (st.np_album) widget_set_opacity(st.np_album, 255 /* Classic */);
}
