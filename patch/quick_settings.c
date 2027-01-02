/* Quick Settings, stock's pull-down: its holds (Wi-Fi's, Bluetooth's and the EQ's settings), the
 * key lock's button, the wheel's choice of brightness or volume, a stuck pull-down's release, and
 * Classic's page, buttons and brightness slider. */
#include "navigation.h"
#include "neo.h"
extern int stock_quicksettings_trampoline(void *, void *);

static void quick_lock_text(void *win) {
    widget_set_text_utf8(widget_lookup(win, "label_lock", 1), "Lock"); /* the tile lights instead */
    image_base_set_image(widget_lookup(win, "img_lock", 1),
                         g_keylock_flag ? "drop_keylockopen" : "drop_keylock");
}
int ringnav_quick_lock(void *win, void *event) {
    lock_set(!lock_choice());
    quick_lock_text(win);
    return 0;
}
#define QUICK_HOLD "_quick_hold"
#define SLIDE_PX 10 /* the brightness slider's sideways move before it takes the touch */
static struct {
    void *win, *icon, *slider, *pressed; /* pressed: Classic's button under the finger */
    unsigned timer;
    int x, y, sx, sy, slide; /* slide: the slider's touch, 0 undecided, 1 its own, -1 the swipe's */
    int wheel;               /* the wheel: 1 + Q2POD QSVOLUME once read (quick_volume) */
} quick __attribute__((section(".scratch")));

static int quick_cancel(void *ctx, void *event) {
    stop_timer(&quick.timer);
    quick.win = quick.icon = quick.slider = 0;
    if (ctx) quick.pressed = 0; /* the window's going */
    return 0;
}
static int quick_long(const void *unused) {
    quick.timer = 0;
    void *win = quick.win, *icon = quick.icon;
    if (!win || window_manager_get_top_window(window_manager()) != win || !pointer_down()) return 0;
    int page = widget_get_prop_int(icon, QUICK_HOLD, 0);
    /* Abort the image's press before closing, so its release cannot click the icon. */
    prop(icon, QUICK_HOLD, -page);
    unsigned abort_event[12];
    pointer_event_init(abort_event, EVT_POINTER_ABORT, win, 0, 0);
    widget_dispatch_event_to_target_recursive(win, abort_event);
    quick_cancel(0, 0);
    dialog_quit(win, 0);
    /* The EQ page as the top window, under the dialog, is already the goal. One further down
     * (Return's hold opened Now Playing over it, #397) closes and the new one opens over the page
     * on top, as from any other page: a second would share peq_ui.c's one state. Dialogs and the
     * status bar are no windows. */
    if (page == 3) {
        void *wm = window_manager(), *eq = 0;
        int top = 1;
        for (unsigned i = widget_count_children(wm); !eq && i-- > 0;) {
            void *w = widget_get_child(wm, i);
            if (tk_strcmp(widget_get_type(w), "window")) continue;
            if (!tk_strcmp(widget_get_prop_str(w, "name", ""), "equalizer_page"))
                eq = w;
            else
                top = 0;
        }
        if (eq && top) return 0;
        if (eq) peq_page_replace(eq);
    }
    if (page < 3) { /* the same for these two, stock's: one further down closes first */
        const char *name = page == 1 ? "wifi_page" : "bluetooth_page";
        void *top = window_manager_get_top_window(window_manager());
        if (top && !tk_strcmp(widget_get_prop_str(top, "name", ""), name)) return 0;
        if (navigator_window_is_exist(name)) navigator_close(name);
    }
    navigator_to(page == 1   ? "systemset/wifi_page"
                 : page == 2 ? "systemset/bluetooth_page"
                             : "playset/equalizer_page"); /* as Playback's EQ row (0x4bd284) */
    return 0;
}
static void quick_press(void *icon) {
    if (quick.pressed) widget_invalidate_force(quick.pressed, (void *)0);
    if (icon) widget_invalidate_force(icon, (void *)0);
    quick.pressed = icon;
}
static int quick_down(void *icon, void *event) {
    int page = widget_get_prop_int(icon, QUICK_HOLD, 0);
    if (classic_pages()) quick_press(icon);
    if (!page) return 0; /* a button with no hold */
    prop(icon, QUICK_HOLD, page < 0 ? -page : page);
    quick.win = window_manager_get_top_window(window_manager());
    quick.icon = icon;
    quick.x = I(event, EVENT_X), quick.y = I(event, EVENT_Y);
    rearm(&quick.timer, quick_long, RATE_HOLD_MS);
    return 0;
}
/* Classic's page (quick_page, quick_scrub), in the window's
 * coordinates: each icon at opacity 0 keeps stock's image name, tap and hold, and paints nothing.
 */
static const char *const quick_icons[] = { "img_wifiswitch", "img_btswitch", "img_lock",
                                           "img_gain",       "img_usbmode",  "img_po",
                                           "img_playset",    "img_sysset" },
                         *const quick_labels[] = { "label_wifi",    "label_bt",
                                                   "label_lock",    "label_gain",
                                                   "label_usbmode", "label_outputway",
                                                   "label_playset", "label_sysset" };
/* The knob reaches past the slider, whose own repaint would leave it behind. */
static int quick_moved(void *view, void *event) {
    widget_invalidate_force(view, (void *)0);
    return 0;
}
/* The panel: a power button, four tiles (Wi-Fi, Bluetooth, Lock, Settings), the brightness slider, a search field,
 * and under it a card for what runs (a library update, Cover Flow's artwork, Wi-Fi transfer, Analyze Songs or the Sleep
 * Timer) or, on a cable, for songs not analyzed yet, with Start; the
 * rest moving up to make room. Stock's other four buttons (gain, USB mode, output, Playback) are Settings' Playback's
 * rows. Their tops, the window's rows, with no card and with one: */
static const short qs_top[2][4] = { { 18, 74, 177, 235 }, { 10, 56, 148, 196 } };
enum { QS_AT_POWER, QS_AT_TILES, QS_AT_SLIDER, QS_AT_SEARCH };
#define QS_X 30
#define QS_W 315
#define QS_TILE_X(i) (QS_X + 84 * (i))
#define QS_TILE_W 63
#define QS_TILE_H 58
/* each tile's touch reaches past its glass, and down over its label: a tap a little off still
 * takes (some needed two or three taps) */
#define QS_HIT_SIDE 10
#define QS_HIT_BELOW 24
#define QS_BAR_X 60
#define QS_BAR_W 248
#define QS_SEARCH_H 40
#define QS_CARD_Y 248
#define QS_CARD_H 46
#define QS_BTN_X 246
#define QS_BTN_W 94
#define QS_POWER "qs_power"
#define QS_SEARCH "qs_search"
#define QS_CARD "qs_card"
enum { CARD_NONE, CARD_SCAN, CARD_ART, CARD_WIFI, CARD_HEAR, CARD_SLEEP, CARD_OFFER };
static struct {
    unsigned timer;
    int kind, minutes, found;
} qc __attribute__((section(".scratch")));
int library_scanning(void);         /* coverflow.c */
int scan_progress(int *found);      /* classic_pages.c: the bar's part of 1000, -1 none */
void scan_cancel(void);             /* classic_pages.c */
/* Wi-Fi Transfer's files and the one on its way (classic_pages.c), in one number: qc.found's changes repaint. */
static int wifi_state(void) {
    int part, files = wifi_files(&part);
    return files * 1024 + part + 1;
}
/* Analyze Songs' run or offer, in one number likewise */
static int hear_state(int kind) {
    unsigned done;
    int all = analyze_progress(&done);
    return kind == CARD_OFFER ? analyze_left() : all ? (int)(1000ull * done / (unsigned)all) : -1;
}
#define QS_AT(k) (qs_top[qc.kind > CARD_NONE][k])
/* What the card shows: a library update first, then Cover Flow's artwork, Wi-Fi transfer, Analyze Songs, the
 * Sleep Timer; with none of them and a cable in, the songs not analyzed yet, offered: nothing starts them but a press.
 * ponytail: one card at a time (two would push the tiles). */
static int qs_card_kind(void) {
    return library_scanning()                ? CARD_SCAN
           : coverflow_preparing(0, 0)       ? CARD_ART
           : wifi_transfer_on()              ? CARD_WIFI
           : analyze_running()               ? CARD_HEAR
           : SLEEP_ON && SLEEP_SECS > 0      ? CARD_SLEEP
           : CABLE_IN && analyze_left() > 0 ? CARD_OFFER
                                             : CARD_NONE;
}
static const signed char qs_slot[] = { 0, 1, 2, -1, -1, -1, -1, 3 }; /* quick_icons' places */
static void qs_place(void *win) {
    void *search = widget_lookup(win, QS_SEARCH, 1), *card = widget_lookup(win, QS_CARD, 1),
         *power = widget_lookup(win, QS_POWER, 1), *slider = widget_lookup(win, "slider_backlight", 1);
    for (unsigned i = 0; i < sizeof quick_icons / sizeof *quick_icons; ++i) {
        void *c = qs_slot[i] < 0 ? 0 : widget_lookup(win, quick_icons[i], 1);
        if (c)
            widget_move_resize(c, QS_TILE_X(qs_slot[i]) - QS_HIT_SIDE, QS_AT(QS_AT_TILES), QS_TILE_W + 2 * QS_HIT_SIDE,
                               QS_TILE_H + QS_HIT_BELOW);
    }
    if (slider) { /* its travel's ends are the bar's: half a knob further out */
        void *row = P(slider, W_PARENT);
        widget_move_resize(row, 0, QS_AT(QS_AT_SLIDER) - 6, 375, 44);
        widget_set_self_layout_params(slider, "46", "0", "276", "44");
        widget_move_resize(slider, QS_BAR_X - 14, 0, QS_BAR_W + 28, 44);
    }
    if (power) widget_move_resize(power, (375 - 64) / 2, QS_AT(QS_AT_POWER) - 6, 64, 50);
    if (search) widget_move_resize(search, QS_X, QS_AT(QS_AT_SEARCH), QS_W, QS_SEARCH_H);
    if (card) {
        widget_set_visible(card, qc.kind != CARD_NONE, 0);
        widget_set_sensitive(card, qc.kind != CARD_NONE);
    }
}
/* Every half second while the panel is up: the card's kind and its numbers. */
static int qs_card_poll(const void *info) {
    void *win = P(info, TIMER_CTX);
    int kind = qs_card_kind(), minutes = (SLEEP_SECS + 59) / 60, found = 0;
    if (kind == CARD_SCAN) scan_progress(&found);
    if (kind == CARD_ART) coverflow_preparing(&found, 0);
    if (kind == CARD_WIFI) found = wifi_state();
    if (kind == CARD_HEAR || kind == CARD_OFFER) found = hear_state(kind);
    if (kind != qc.kind || minutes != qc.minutes || found != qc.found) {
        int moved = kind != qc.kind;
        qc.kind = kind, qc.minutes = minutes, qc.found = found;
        if (moved) qs_place(win);
        widget_invalidate_force(win, (void *)0);
    }
    return 8; /* RET_REPEAT */
}
static int qs_card_gone(void *ctx, void *event) {
    stop_timer(&qc.timer);
    return 0;
}
static int qs_card_click(void *win, void *event) {
    if (qc.kind == CARD_SLEEP) {
        SLEEP_ON = 0, SLEEP_SECS = 0;
        toast("Sleep Timer Off");
    } else if (qc.kind == CARD_WIFI) {
        wifi_transfer_stop();
    } else if (qc.kind == CARD_ART) {
        coverflow_prepare_stop();
    } else if (qc.kind == CARD_SCAN) {
        scan_cancel();
    } else if (qc.kind == CARD_HEAR) {
        analyze_stop();
    } else if (qc.kind == CARD_OFFER) {
        analyze_start();
    }
    qc.kind = -1; /* the poll places and paints again */
    return 0;
}
extern int stock_keylong_trampoline(void *ctx, void *event);
/* Q2 Core 1.4.4 (Shut Down took 2 or 3 presses): stock's hold sets
 * g_power_longkey so the held Centre's release does nothing; from this button no key is held, so
 * the prompt's first press was taken as that release. Cleared once the prompt is up (its modal loop
 * runs timers). */
static int quick_power_unhold(const void *info) {
    (void)info;
    g_power_longkey = 0;
    return 0;
}
static int quick_power_run(const void *info) {
    unsigned ev[16];
    (void)info;
    timer_add(quick_power_unhold, (void *)0, 0);
    memset(ev, 0, sizeof ev);
    I(ev, EVENT_TYPE) = EVT_KEY_LONG;
    I(ev, EVENT_KEY) = KEY_CENTER;
    stock_keylong_trampoline(window_manager(), ev); /* stock's Shut Down? as Centre's hold opened it */
    return 0;
}
static int quick_search_run(const void *info) {
    (void)info;
    stock_search((void *)0, (void *)0);
    return 0;
}
static int quick_action(void *run, void *event) {
    void *win = window_manager_get_top_window(window_manager());
    quick_cancel(0, 0);
    if (win && !tk_strcmp(widget_get_prop_str(win, "name", ""), "statusbar_dialog"))
        dialog_quit(win, 0);
    timer_add((int (*)(const void *))run, (void *)0, 250);
    return 0;
}
static void quick_open(void *win) {
    void *c = widget_lookup(win, "view_menu", 1);
    if (c) widget_move_resize(c, 0, 0, I(c, W_W), I(c, W_Y) + I(c, W_H));
    for (unsigned i = 0; i < sizeof quick_icons / sizeof *quick_icons; ++i) {
        void *label = widget_lookup(win, quick_labels[i], 1);
        if (label) widget_set_visible(label, 0, 0); /* quick_page draws its name */
        if (!(c = widget_lookup(win, quick_icons[i], 1))) continue;
        if (qs_slot[i] < 0) {
            widget_set_visible(c, 0, 0);
            widget_set_sensitive(c, 0);
            continue;
        }
        /* its place and touch box: qs_place */
        widget_set_opacity(c, 0);
        if (!widget_get_prop_int(c, QUICK_HOLD, 0)) widget_on(c, EVT_POINTER_DOWN, quick_down, c);
    }
    if ((c = widget_lookup(win, "image0", 1))) widget_set_visible(c, 0, 0);
    if ((c = widget_lookup(win, "image1", 1))) widget_set_visible(c, 0, 0);
    if ((c = widget_lookup(win, "slider_backlight", 1))) {
        widget_set_prop_int(c, "dragger_size", 28);
        widget_on(c, EVT_VALUE_CHANGING, quick_moved, P(c, W_PARENT));
        widget_on(c, EVT_VALUE_CHANGED, quick_moved, P(c, W_PARENT));
    }
    if (!widget_lookup(win, QS_POWER, 1)) {
        /* in the middle of its row; the Q2's round corner cut it off at the right */
        void *b = button_create(win, (375 - 64) / 2, 0, 64, 50);
        widget_set_name(b, QS_POWER);
        widget_set_opacity(b, 0);
        widget_on(b, EVT_CLICK, quick_action, (void *)quick_power_run);
        b = button_create(win, QS_X, 0, QS_W, QS_SEARCH_H); /* qs_place */
        widget_set_name(b, QS_SEARCH);
        widget_set_opacity(b, 0);
        widget_on(b, EVT_CLICK, quick_action, (void *)quick_search_run);
        /* the card's button: the whole right end of the card */
        b = button_create(win, QS_BTN_X - 14, QS_CARD_Y, QS_BTN_W + 26, QS_CARD_H);
        widget_set_name(b, QS_CARD);
        widget_set_opacity(b, 0);
        widget_on(b, EVT_CLICK, qs_card_click, win);
    }
    stop_timer(&qc.timer);
    qc.kind = qs_card_kind(), qc.minutes = (SLEEP_SECS + 59) / 60, qc.found = 0;
    if (qc.kind == CARD_SCAN) scan_progress(&qc.found);
    if (qc.kind == CARD_ART) coverflow_preparing(&qc.found, 0);
    if (qc.kind == CARD_WIFI) qc.found = wifi_state();
    if (qc.kind == CARD_HEAR || qc.kind == CARD_OFFER) qc.found = hear_state(qc.kind);
    neo_tone_set(win, TONE_KEYS);
    qs_place(win);
    qc.timer = timer_add(qs_card_poll, win, 500);
    widget_on(win, EVT_DESTROY, qs_card_gone, win);
}
int ringnav_quick_settings(void *win, void *ctx) {
    int result = stock_quicksettings_trampoline(win, ctx);
    if (win) {
        quick_lock_text(win);
        /* held: 1 Wi-Fi's settings, 2 Bluetooth's, 3 the EQ page (Playback's) */
        static const char *const names[] = { "img_wifiswitch", "img_btswitch", "img_playset" };
        for (int i = 0; i < 3; ++i) {
            void *icon = widget_lookup(win, names[i], 1);
            if (!icon) continue;
            prop(icon, QUICK_HOLD, i + 1);
            widget_on(icon, EVT_POINTER_DOWN, quick_down, icon);
        }
        if (classic_pages()) quick_open(win);
        widget_on(win, EVT_DESTROY, quick_cancel, win);
        widget_on(win, EVT_WINDOW_CLOSE, quick_cancel, win);
        widget_on(win, EVT_WINDOW_BACKGROUND, quick_cancel, win);
    }
    return result;
}

/* Quick Settings' brightness slider fills as Now Playing's bar does (np_fill), set before its
 * paint; QFILL holds the fill it last got, so a new accent or Light Mode reaches it. */
#define QFILL "_ringnav_fill"
static int quick_slider(void *w) {
    void *win = w && !tk_strcmp(widget_get_prop_str(w, "name", ""), "slider_backlight")
                    ? window_of(w)
                    : (void *)0;
    return win && !tk_strcmp(widget_get_prop_str(win, "name", ""), "statusbar_dialog");
}
void quick_fill(void *w) {
    if (!quick_slider(w)) return;
    /* Classic's bar is quick_scrub's: stock's goes clear, and 1 says it went */
    int clear = classic_pages();
    int color = clear ? 1 : (int)RGBA(accent_tone(TONE_LIGHT));
    if (widget_get_prop_int(w, QFILL, 0) == color) return;
    widget_set_prop_int(w, QFILL, color);
    slider_fill(w, clear ? 0 : (unsigned)color);
    if (clear) {
        static const char *const track[] = { "style:normal:bg_color", "style:pressed:bg_color",
                                             "style:over:bg_color", "style:focused:bg_color" };
        for (unsigned i = 0; i < sizeof track / sizeof *track; ++i)
            widget_set_prop_int(w, track[i], 0);
    }
}
/* The page, in its window's coordinates: a tile is lit by the image stock last gave its icon. */
void quick_page(void *win, void *canvas) {
    static const char *const icon[] = { "i_wifi_29", "i_bt_29", "i_lock_29", "i_gear_29" },
                             *const name[] = { "Wi-Fi", "Bluetooth", "Lock", "Settings" },
                             *const mark[] = { "", "i_upd_22", "i_upd_22", "i_sig3_22", "i_upd_22", "i_moon_22", "i_upd_22" },
                             *const button[] = { "", "Cancel", "Cancel", "Stop", "Cancel", "Turn Off", "Start" };
    neo_ground_in(win, canvas, 0, 375, 0, 320);
    for (unsigned i = 0; i < sizeof quick_icons / sizeof *quick_icons; ++i) {
        void *tile = qs_slot[i] < 0 ? (void *)0 : widget_lookup(win, quick_icons[i], 1);
        if (!tile) continue;
        int k = qs_slot[i], x = QS_TILE_X(k), y = QS_AT(QS_AT_TILES),
            on = named_in(QS_LIT, widget_get_prop_str(tile, "image", ""));
        neo_box(canvas, x, y, QS_TILE_W, QS_TILE_H, 16, on ? NB_LIT : tile == quick.pressed ? NB_KEY2 : NB_BTN);
        neo_icon(win, canvas, icon[k], x + 17, y + (QS_TILE_H - 29) / 2, on ? neo_on() : neo_ink());
        neo_line(canvas, name[k], x - 14, y + 62, 91, 22, 17, PLAIN, neo_ink(), WORDS_CENTRE);
    }
    int y = QS_AT(QS_AT_POWER);
    neo_box(canvas, 168, y, 39, 38, 19, NB_BTN);
    neo_icon(win, canvas, "i_power_21", 177, y + 8, neo_ink());
    y = QS_AT(QS_AT_SEARCH);
    neo_box(canvas, QS_X, y, QS_W, QS_SEARCH_H, 20, NB_FIELD);
    neo_icon(win, canvas, "i_search_20", QS_X + 16, y + 10, neo_ink2());
    neo_line(canvas, "Search", QS_X + 46, y, 200, QS_SEARCH_H, 17, PLAIN, neo_ink2(), WORDS_LEFT);
    if (qc.kind <= CARD_NONE) return;
    char words[48];
    int part = -1, all = 0, done = 0, bar = qc.kind == CARD_SCAN || qc.kind == CARD_ART, n = qc.found,
        two = qc.kind == CARD_OFFER;
    unsigned heard;
    char time[24], under[48] = "";
    if (qc.kind == CARD_SCAN) part = scan_progress((int *)0);
    if (qc.kind == CARD_ART && coverflow_preparing(&done, &all) && all > 0) part = (int)(1000 * done / all);
    if (qc.kind == CARD_WIFI) {
        part = (n & 1023) - 1, bar = part >= 0;
        if (!wifi_words(words, sizeof words, n >> 10, part)) tk_snprintf(words, sizeof words, "Wi-Fi Transfer");
    } else if (qc.kind == CARD_HEAR) {
        all = analyze_progress(&heard), part = n, bar = 1;
        analyze_time(time, sizeof time, (unsigned)all - heard, 1);
        tk_snprintf(words, sizeof words, all ? "Analyzing, %s left" : "Analyzing Songs", time);
    } else if (two) {
        char number[16];
        analyze_number(number, sizeof number, (unsigned)n), analyze_time(time, sizeof time, (unsigned)n, 1);
        tk_snprintf(words, sizeof words, "Analyze Songs");
        tk_snprintf(under, sizeof under, "%s song%s, about %s", number, n == 1 ? "" : "s", time);
    } else if (bar) {
        char number[16];
        if (n >= 1000)
            tk_snprintf(number, sizeof number, "%d,%03d", n / 1000, n % 1000);
        else
            tk_snprintf(number, sizeof number, "%d", n);
        tk_snprintf(words, sizeof words, "%s %s%s", number, qc.kind == CARD_SCAN ? "Song" : "Album", n == 1 ? "" : "s");
    } else
        tk_snprintf(words, sizeof words, "%d min left", qc.minutes);
    neo_box(canvas, QS_X, QS_CARD_Y, QS_W, QS_CARD_H, 23, NB_BTN);
    neo_icon(win, canvas, mark[qc.kind], QS_X + 14, QS_CARD_Y + 12, neo_at());
    neo_line(canvas, words, QS_X + 46, QS_CARD_Y + 2 * two, 166, bar || two ? 27 : QS_CARD_H, qc.kind == CARD_HEAR ? 15 : 17, PLAIN_NUM, neo_ink(), WORDS_LEFT);
    if (two) neo_line(canvas, under, QS_X + 46, QS_CARD_Y + 23, 166, 18, 13, PLAIN_NUM, neo_ink2(), WORDS_LEFT);
    if (bar) neo_level(canvas, QS_X + 46, QS_CARD_Y + 30, 150, 6, part <= 0 ? 0 : 150 * (part > 1000 ? 1000 : part) / 1000, 0);
    neo_box(canvas, QS_BTN_X, QS_CARD_Y + 5, QS_BTN_W, 36, 18, two ? NB_LIT : NB_RED);
    neo_line(canvas, button[qc.kind], QS_BTN_X, QS_CARD_Y + 5, QS_BTN_W, 36, 17, SEMI, two ? neo_on() : WHITE, WORDS_CENTRE);
}
/* ringnav_paint, after stock's slider, whose bar quick_fill cleared: the suns, the bar and the knob, in
 * the window's coordinates less the slider's. */
void quick_scrub(void *w, void *canvas) {
    if (!classic_pages() || !quick_slider(w) || !P(canvas, CANVAS_LCD)) return;
    void *view = P(w, W_PARENT);
    int ox = -I(view, W_X) - I(w, W_X), y = QS_AT(QS_AT_SLIDER) - I(view, W_Y) - I(w, W_Y);
    neo_icon(w, canvas, "i_sun_18", QS_X + ox, y + 7, neo_ink());
    neo_icon(w, canvas, "i_sun_26", QS_X + QS_W - 26 + ox, y + 3, neo_ink());
    neo_level(canvas, QS_BAR_X + ox, y + 11, QS_BAR_W, 10, slider_part(w, QS_BAR_W), 28);
}

/* Quick Settings' swipe up under Classic: a touch from QS_SWIPE_Y that has gone SLIDE_PX up,
 * and isn't the slider's by then, counts for stock's handler as one from its line. */
static void quick_swipe(void *target, void *event) {
    int from = I(g_pressdown_y, 0);
    if (from < QS_SWIPE_Y || from >= QS_SWIPE_STOCK || from - I(event, EVENT_Y) < SLIDE_PX ||
        I(g_dropdown_menu_state, 0) != 3 || (quick.slider && quick.slide > 0) || !classic_pages() ||
        tk_strcmp(widget_get_prop_str(target, "name", ""), "statusbar_dialog"))
        return;
    I(g_pressdown_y, 0) = QS_SWIPE_STOCK;
}

/* ringnav_dispatch's Quick Settings part, for each event: a hold's timer and Classic's pressed
 * button, and the brightness slider's touch. What ringnav_dispatch returns, or -1 to go on. */
int quick_dispatch(void *target, void *event) {
    int type = I(event, EVENT_TYPE);
    if (quick.timer &&
        (type == EVT_POINTER_UP_BEFORE || type == EVT_POINTER_UP_BEFORE - 1 ||
         type == EVT_POINTER_ABORT || type == EVT_CLICK || type == EVT_KEY_DOWN_BEFORE ||
         ((type == EVT_POINTER_MOVE_BEFORE || type == EVT_POINTER_MOVE_BEFORE - 1) &&
          ((unsigned)(I(event, EVENT_X) - quick.x + 10) > 20 ||
           (unsigned)(I(event, EVENT_Y) - quick.y + 10) > 20))))
        quick_cancel(0, 0);
    if (quick.pressed && (type == EVT_POINTER_UP_BEFORE || type == EVT_POINTER_UP_BEFORE - 1 ||
                          type == EVT_POINTER_ABORT))
        quick_press(0);
    if (target && type == EVT_CLICK && widget_get_prop_int(target, QUICK_HOLD, 0) < 0) return STOP;
    /* Quick Settings' swipe up to close may start on its brightness slider. The slider gets
     * its press only once the touch has moved SLIDE_PX more sideways than up or down, or on a
     * tap's release; a touch that moves up or down first, or while stock slides the pull-down
     * (g_dropdown_menu_state 1, 2), never reaches it, and one it already has is aborted. A
     * withheld event returns 0, not STOP, which would end its parents' handling too: the
     * window manager's pointer-down keeps the touch's start (g_pressdown_y) for the swipe. */
    void *qs = target;
    if (type == EVT_POINTER_DOWN - 1 && target &&
        !tk_strcmp(widget_get_prop_str(target, "name", ""), "slider_backlight"))
        while (qs && tk_strcmp(widget_get_prop_str(qs, "name", ""), "statusbar_dialog"))
            qs = P(qs, W_PARENT); /* Quick Settings', not Settings' Brightness page */
    else
        qs = 0;
    if (qs) {
        quick.slider = target, quick.slide = 0;
        quick.sx = I(event, EVENT_X), quick.sy = I(event, EVENT_Y);
        return 0;
    }
    int move = type == EVT_POINTER_MOVE_BEFORE - 1, up = type == EVT_POINTER_UP_BEFORE - 1;
    if (move && target) quick_swipe(target, event);
    if (target && target == quick.slider && (move || up)) {
        int dx = I(event, EVENT_X) - quick.sx, dy = I(event, EVENT_Y) - quick.sy;
        dx = dx < 0 ? -dx : dx, dy = dy < 0 ? -dy : dy;
        unsigned ev[12];
        if ((unsigned)(I(g_dropdown_menu_state, 0) - 1) < 2) {
            if (quick.slide > 0)
                stock_dispatch_trampoline(target,
                                          pointer_event_init(ev, EVT_POINTER_ABORT, target, 0, 0));
            quick.slide = -1;
        } else if (!quick.slide && (up || (dx >= SLIDE_PX && dx > dy))) {
            quick.slide = 1;
            stock_dispatch_trampoline(
                target, pointer_event_init(ev, EVT_POINTER_DOWN - 1, target, quick.sx, quick.sy));
        } else if (!quick.slide && dy >= SLIDE_PX)
            quick.slide = -1;
        if (up) quick.slider = 0;
        if (quick.slide <= 0) return 0;
    } else if (up) /* a release the slider doesn't see, its press never given */
        quick.slider = 0;
    return -1;
}

/* Quick Settings' wheel: 0 its brightness slider, 1 stock's volume (Q2POD QSVOLUME). A held
 * Play/Pause there switches it (ringnav_keylong) and says so in the theme's own toast, over the
 * pull-down as stock's own messages are.
 * ponytail: the toast is modal, so it takes the wheel and Centre for its 2 s; a floating band kept
 * them live (until 1.8.2) but had no theme's look. */
int quick_volume(void) {
    if (!quick.wheel) quick.wheel = 1 + config_value("Q2POD", "QSVOLUME", 2, 0);
    return quick.wheel - 1;
}
/* The words for ringnav_keylong's toast; 0 when the hold is not Quick Settings'. */
const char *quick_wheel_toggle(void *top) {
    if (!usable() || !top || tk_strcmp(widget_get_prop_str(top, "name", ""), "statusbar_dialog"))
        return 0;
    int volume = !quick_volume();
    quick.wheel = 1 + volume;
    write_int_config(volume, "Q2POD", "QSVOLUME");
    return volume ? "Wheel: Volume" : "Wheel: Brightness";
}

/* Stock's swipe down opens Quick Settings at g_dropdown_menu_state 1 and starts its slide only on
 * the touch's release reaching the dialog (its pointer-up handler adds the timer_idex timer). The
 * dialog is modal, opened inside the swipe's pointer move, and above the screen it catches a touch
 * only once opened (window_manager_find_target, stage 3), in an idle its nested loop runs after
 * draining the queue. So a release already queued, by a flick quicker than the dialog loads or a
 * swipe queued behind a track start, goes to the page under it: the dialog stays on top off screen
 * with that page sent to the background, Now Playing's timer stopped (#189). With no touch down
 * and no slide running, the next UI pass hands it the release through ringnav_dispatch: stock's
 * handler (0x4a1fec, bound at dialog_statusbar_dialog_init) ignores the event's place and at states
 * 1 and 2 with timer_idex -1 always adds its slide timer (0x4a20cc), which always ends, so one pass
 * does it. */
static int quick_stuck(void *top) {
    return usable() && top &&
           !tk_strcmp(widget_get_prop_str(top, "name", ""), "statusbar_dialog") &&
           (unsigned)(I(g_dropdown_menu_state, 0) - 1) < 2 && !pointer_down() &&
           widget_get_prop_int(top, "timer_idex", -1) == -1;
}
void quick_poll(void) {
    void *wm = window_manager(), *top = window_manager_get_top_window(wm);
    unsigned up[12];
    if (quick_stuck(top))
        ringnav_dispatch(top, pointer_event_init(up, EVT_POINTER_UP_BEFORE - 1, top, 0, 0));
    /* Return's hold over Quick Settings (compact_now_playing), once the dialog has gone: its own
     * idle closes it, a pass or two on. One still up QS_HOLD_MS later was no hold's to wait for. */
    if (st.qs_hold && (unsigned)time_now_ms() - st.qs_hold >= QS_HOLD_MS) st.qs_hold = 0;
    if (st.qs_hold && top && !window_manager_is_animating(wm) &&
        tk_strcmp(widget_get_prop_str(top, "name", ""), "statusbar_dialog")) {
        st.qs_hold = 0;
        compact_now_playing();
    }
}
