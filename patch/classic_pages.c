/* Classic's own pages: the T9 keyboard, Search, the playlist name box, the slider pages and the
 * message screens. */
#include "navigation.h"
#include "neo.h"

/* Classic's message screens (msg_open; st has their windows): stock's label_msg in the scan's
 * dialog, our line, btn_no, the songs before the scan, the bar's part in px, stock's text as last
 * read and the poll following it. msg_counting: 1 msg_count runs, 3 + n it has answered n (-1
 * failed): one word, so the UI thread can't see the flag before the value. search_px:
 * search_edit's size in its disabled state, 0 until set. */
static struct {
    void *msg_src, *msg_line, *msg_btn;
    int msg_total;
    volatile int msg_counting;
    short msg_part;
    unsigned msg_timer;
    char msg_seen[128];
    int search_px;
    void *search_edit; /* its words white on the lit field (neo_search_ink) */
} cp __attribute__((section(".scratch")));

/* The T9 keyboard (stock's kb_default_t9) from screen row KB_TOP: its keys are painted in the background hook in
 * place of stock's fill, and stock's text clears (the style hook). */
#define KB_TOP 72
/* A button of the keyboard's: its panel's page's row's. */
int kb_key(void *w) {
    if (!st.kb_win || !w) return 0;
    for (int i = 0; i < 4 && w; ++i) w = P(w, W_PARENT);
    return w == st.kb_win;
}
void kb_paint_key(void *w, void *canvas) {
    static const unsigned done[] = { 'D', 'o', 'n', 'e', 0 }, space_text[] = { 's', 'p', 'a', 'c', 'e', 0 };
    if (!P(canvas, CANVAS_LCD)) return;
    const char *name = widget_get_prop_str(w, "name", "");
    char c = name ? *name : 0; /* opt:, page:, key:, action, space, or the character itself */
    int action = c == 'a', space = c == 's', fn = c == 'p' || c == 'k', kw = I(w, W_W), kh = I(w, W_H);
    neo_box(canvas, 0, 0, kw, kh, 9, action ? NB_LIT : fn ? NB_KEY2 : NB_BTN);
    const unsigned *s = action ? done : space ? space_text : widget_get_text(w);
    if (s && *s)
        neo_wide_line(canvas, s, 0, 0, kw, kh, action || fn ? 17 : 19, SEMI, action ? neo_on() : neo_ink(),
                      WORDS_CENTRE);
    else if (c == 'k')
        neo_icon(w, canvas, "i_del_34", (kw - 34) / 2, (kh - 25) / 2, neo_ink());
    else
        neo_icon(w, canvas, "i_up_25", (kw - 25) / 2, (kh - 25) / 2, neo_ink());
}
/* Search's field in the screen's rows: with the keyboard down, and over it. Its page's first row under the field. */
#define FIELD_X 32
#define FIELD_Y 40
#define FIELD_W 311
#define FIELD_H 38
#define FIELD_TEXT 44 /* the words' place in it */
#define KB_FIELD_X 62
#define KB_FIELD_Y 36
#define KB_FIELD_W 289
#define KB_FIELD_H 32
#define KB_FIELD_TEXT 38
#define SEARCH_HISTORY_Y 82
/* A search field and its glass; lit: the wheel is on it. */
void neo_field(void *w, void *canvas, int x, int y, int fw, int fh, int lit) {
    int big = fh > KB_FIELD_H;
    if (lit)
        neo_lit(canvas, &(rect_t){ x, y, fw, fh }, fh / 2, 0);
    else
        neo_box(canvas, x, y, fw, fh, fh / 2, NB_FIELD);
    neo_icon(w, canvas, big ? "i_search_20" : "i_search_18", x + (big ? 14 : 12), y + (fh - (big ? 20 : 18)) / 2,
             lit ? neo_on() : neo_ink2());
}
/* The keyboard's page over its keys: the way back and the field. */
static void kb_head(void *w, void *canvas, int top, const char *icon) {
    neo_icon(w, canvas, "i_back_28", 22, 37 - top, neo_ink());
    neo_box(canvas, KB_FIELD_X, KB_FIELD_Y - top, KB_FIELD_W, KB_FIELD_H, KB_FIELD_H / 2, NB_FIELD);
    if (icon) neo_icon(w, canvas, icon, KB_FIELD_X + 12, KB_FIELD_Y + 7 - top, neo_ink2());
}
/* The page over which the keyboard opened (t9_box), under neo_page. */
static int t9_search;
void t9_paint(void *w, void *canvas) { kb_head(w, canvas, TOP, t9_search ? "i_search_18" : 0); }
/* Stock's search_edit is disabled, so it paints in that state, hint and query alike: the hint's
 * size (search_layout's) only while it's empty. Written once per change: this is on the paint. */
static void search_hint(void *win) {
    void *edit = widget_lookup(win, "search_edit", 1);
    const unsigned *text = edit ? widget_get_text(edit) : (void *)0;
    int px = text && *text ? 19 : 17;
    char key[STYLE_KEY];
    if (!edit || px == cp.search_px) return;
    cp.search_px = px;
    widget_set_prop_int(edit, style_key(key, "disable", "font_size"), px);
}
/* The search field's box and its children's: over the keyboard with the keyboard up, in the strip
 * with it down, where stock's toolbar hides and only the Return key goes back. The toolbar's return
 * is the chevron's tap. */
static void search_layout(void *win, int keyboard) {
    cp.search_px = 0; /* search_hint's size follows the field */
    void *nav = widget_lookup(win, "view_navbar", 1), *item = widget_lookup(win, "list_item_search", 1),
         *edit = widget_lookup(win, "search_edit", 1), *glass = widget_lookup(win, "img_search", 1),
         *back = widget_lookup(win, "img_return", 1); /* the way back's tap, beside the field */
    neo_tone_set(win, keyboard ? TONE_KEYS : TONE_PAGE);
    if (nav) {
        widget_set_visible(nav, keyboard, 0);
        widget_set_enable(nav, keyboard);
    }
    if (back && keyboard) {
        int py = 0;
        for (void *p = P(back, W_PARENT); p && p != win; p = P(p, W_PARENT)) py += I(p, W_Y);
        widget_move_resize(back, 8, TOP - py, 50, KB_TOP - TOP);
    }
    /* 1.6.0: with the keyboard down the field's row is the page's whole width, so a tap anywhere in it opens typing */
    if (item && keyboard) widget_move_resize(item, KB_FIELD_X, KB_FIELD_Y, KB_FIELD_W, KB_FIELD_H);
    if (item && !keyboard) widget_move_resize(item, 0, TOP, 375, SEARCH_HISTORY_Y - TOP);
    if (edit) {
        if (keyboard)
            widget_move_resize(edit, 0, 0, KB_FIELD_W, KB_FIELD_H);
        else
            widget_move_resize(edit, FIELD_X, FIELD_Y - TOP, FIELD_W, FIELD_H);
        neo_edit(edit, keyboard ? KB_FIELD_TEXT : FIELD_TEXT, 19, 17);
    }
    if (glass) widget_move_resize(glass, keyboard ? 0 : FIELD_X, 0, 40, KB_FIELD_H);
    widget_invalidate_force(win, (void *)0);
}
static void wifi_add_layout(void);
static int kb_gone(void *win, void *event) {
    if (win != st.kb_win) return 0;
    st.kb_win = (void *)0;
    if (st.search_win) search_layout(st.search_win, 0);
    wifi_add_layout();
    return 0;
}
/* The keyboard's place is its asset's (tools/build.py KB_T9_LAYOUT: from KB_TOP, the keys at its
 * top); stock's candidates row (Chinese input's words, never used in English) is hidden under them. */
void kb_open(void *win) {
    static const char *const state[] = { "normal", "disable", "focused" };
    char key[STYLE_KEY];
    void *cand = widget_lookup(win, "candidates", 1);
    for (unsigned i = 0; cand && i < sizeof state / sizeof *state; ++i)
        widget_set_prop_int(cand, style_key(key, state[i], "bg_color"), 0);
    if (cand) widget_set_visible(cand, 0, 0);
    st.kb_win = win;
    widget_on(win, EVT_DESTROY, kb_gone, win);
    neo_tone_set(win, TONE_KEYS);
    if (st.search_win) search_layout(st.search_win, 1);
    wifi_add_layout();
}
static int search_gone(void *win, void *event) {
    if (win == st.search_win) st.search_win = st.search_tabs = cp.search_edit = (void *)0;
    return 0;
}
/* An edit over a drawn field: clear, its words from `margin` at px, its hint at hint, in the page's inks. */
void neo_edit(void *edit, int margin, int px, int hint) {
    static const char *const state[] = { "normal",      "focused", "disable",    "error",  "empty",
                                         "empty_focus", "over",    "empty_over", "changed" };
    static const char *const none[] = { "bg_color", "border_color", "round_radius", "margin_top", "margin_bottom" };
    char key[STYLE_KEY];
    const unsigned *s = widget_get_text(edit);
    int size = px, ours = script_face(FONT_TEXT, s, s ? (int)wide_len(s) : 0, &size) != FONT_DEFAULT;
    for (unsigned k = 0; k < sizeof state / sizeof *state; ++k) {
        for (unsigned i = 0; i < sizeof none / sizeof *none; ++i)
            widget_set_prop_int(edit, style_key(key, state[k], none[i]), 0);
        widget_set_prop_int(edit, style_key(key, state[k], "margin_left"), margin);
        widget_set_prop_int(edit, style_key(key, state[k], "font_size"), tk_str_start_with(state[k], "empty") ? hint : px);
        widget_set_prop_str(edit, style_key(key, state[k], "font_name"), ours ? "neo-text" : "default");
        widget_set_prop_int(edit, style_key(key, state[k], "text_color"), -1);           /* neo_text: the ink */
        widget_set_prop_int(edit, style_key(key, state[k], "tips_text_color"), (int)0xffaaaaaau); /* the second */
    }
}
/* A hint cut with dots where it is wider than room at 17 px. */
static void field_tips(void *edit, const char *tips, int room) {
    char cut[96];
    unsigned n = (unsigned)strlen(tips), most = (unsigned)room / 9;
    tk_snprintf(cut, sizeof cut, "%s", tips);
    if (n > most && most > 4 && most < sizeof cut - 4) tk_snprintf(cut + most - 2, 4, "\xe2\x80\xa6");
    widget_set_prop_str(edit, "tips", cut);
}
static int t9_gone(void *ctx, void *event) {
    st.t9_page = st.t9_back = (void *)0;
    return 0;
}
/* A field alone on a page (peq.h edit_create), its keyboard about to open: Search's, with its hint, or a name's. The
 * page stays under the top line, unlike Search's full-screen dialog. */
static void t9_field(void *page, void *edit, const char *words, int margin) {
    void *title = text(page, 0, 0, 375, 28);
    widget_set_text_utf8(title, words);
    widget_set_name(title, PAGE_TITLE);
    widget_set_visible(title, 0, 0);
    st.t9_back = image_create(page, 8, 0, 50, 34); /* ringnav_touch takes its press */
    widget_move_resize(edit, KB_FIELD_X, KB_FIELD_Y - TOP, KB_FIELD_W, KB_FIELD_H);
    neo_edit(edit, margin, 19, 17);
    neo_tone_set(page, TONE_KEYS);
    widget_on(edit, EVT_DESTROY, t9_gone, 0);
    st.t9_page = page;
}
void t9_box(void *page, void *edit, const char *tips) {
    t9_search = 1;
    t9_field(page, edit, "Search", KB_FIELD_TEXT);
    field_tips(edit, tips, 240);
}
void t9_name(void *page, void *edit, const char *title) {
    t9_search = 0;
    t9_field(page, edit, title, 18);
}
/* New Playlist and Rename, stock's dialogs as they load under Classic: the keyboard's page under
 * the status bar, which says what's asked, the white chevron over stock's Return, a field with no
 * glass, its hint a page's muted. Every name stock looks up stays. */
static int pl_box_gone(void *win, void *event) {
    if (win == st.pl_box) st.pl_box = (void *)0;
    return 0;
}
/* Next pass: stock's init, which writes its own hint, has returned; the bar title stays until the
 * dialog goes, as bar_title_sync doesn't name a dialog. */
/* Q2 Core 1.4.4: the Wi-Fi name and password dialogs use the same box; their words */
static const char *pl_wifi_title, *pl_wifi_tips;
static int pl_box_due(const void *info) {
    (void)info;
    void *win = st.pl_box, *lists = P(p_deque_playlist, 0);
    if (!win) return 0;
    void *edit = widget_lookup(win, "ssedit", 1), *r = (void *)0;
    const char *title = "New Playlist", *tips = "Playlist Name";
    if (pl_wifi_title) {
        edit = widget_lookup(win, "edit", 1) ?: widget_lookup(win, "edit_passwd", 1);
        title = pl_wifi_title, tips = pl_wifi_tips;
    } else if (!edit) {
        edit = widget_lookup(win, "edit", 1);
        title = "Rename";
        if (lists && (unsigned)I(PL_RENAME_ROW, 0) < deque_size(lists))
            r = deque_at(lists, (unsigned)I(PL_RENAME_ROW, 0));
        tips = r ? P(r, REC_TITLE) ?: title : title;
    }
    if (edit) field_tips(edit, tips, 240);
    if (st.bar_title) {
        widget_set_text_utf8(st.bar_title, title);
        theme_font(st.bar_title, ROLE_BAR, FONT_ROW);
        widget_invalidate_force(st.bar_title, (void *)0);
    }
    return 0;
}
void pl_box_open(void *win) {
    static const char *const state[] = { "normal", "pressed", "over", "disable", "focused" };
    static const char *const prop_name[] = { "bg_color", "border_color", "round_radius" };
    char key[STYLE_KEY];
    const char *name = widget_get_prop_str(win, "name", "");
    int wifi_ssid = !tk_strcmp(name, "editwifi_dialog"), wifi_pass = !tk_strcmp(name, "kbwifipass_dialog");
    pl_wifi_title = wifi_ssid ? "Network Name" : wifi_pass ? "Password" : (const char *)0;
    pl_wifi_tips = wifi_ssid ? "Network Name" : "Password";
    void *item = widget_lookup(win, "list_item_ssedit", 1) ?: widget_lookup(win, "list_item_edit", 1)
                                                         ?: widget_lookup(win, "list_item_passwd", 1),
         *edit = widget_lookup(win, "ssedit", 1) ?: widget_lookup(win, "edit", 1)
                                                ?: widget_lookup(win, "edit_passwd", 1),
         *back = widget_lookup(win, "img_return", 1), *eye = widget_lookup(win, "img_visible", 1);
    if (!item || !edit || !back) return;
    for (unsigned s = 0; s < sizeof state / sizeof *state; ++s)
        for (unsigned k = 0; k < sizeof prop_name / sizeof *prop_name; ++k)
            widget_set_prop_int(item, style_key(key, state[s], prop_name[k]), 0);
    widget_set_prop_int(win, "style:normal:border_color", 0); /* stock's password page has a black edge */
    widget_move_resize(item, KB_FIELD_X, KB_FIELD_Y, KB_FIELD_W, KB_FIELD_H);
    widget_move_resize(edit, 0, 0, KB_FIELD_W, KB_FIELD_H);
    if (eye) widget_set_visible(eye, 0, 0);
    neo_edit(edit, wifi_pass ? KB_FIELD_TEXT : 18, wifi_pass ? 18 : 19, 17);
    widget_use_style(back, "default");
    widget_move_resize(back, 8, TOP, 50, KB_TOP - TOP);
    neo_tone_set(win, TONE_KEYS);
    st.pl_box = win;
    widget_on(win, EVT_DESTROY, pl_box_gone, win);
    timer_add(pl_box_due, (void *)0, 0);
}
/* Add Network (Wi-Fi's kbwifiadd_dialog; Q2 Core 1.4.4: no screen in Shanling's look): its
 * stock header hidden, the name and password as two Classic fields on the keyboard's page, the
 * password shown as typed, OK a silver Join button. Every name stock looks up stays. */
static void *wifi_add, *wifi_add_btn;
static int wifi_add_gone(void *win, void *event) {
    (void)event;
    if (win == wifi_add) wifi_add = wifi_add_btn = (void *)0;
    return 0;
}
static int wifi_add_due(const void *info) {
    (void)info;
    void *e;
    /* stock's init writes its own hints ("Please enter ..."): ours, after it */
    if (wifi_add && (e = widget_lookup(wifi_add, "edit_wifiname", 1))) field_tips(e, "Network Name", 275);
    if (wifi_add && (e = widget_lookup(wifi_add, "edit_passwd", 1))) field_tips(e, "Password", 275);
    if (wifi_add && st.bar_title) {
        widget_set_text_utf8(st.bar_title, "Add Network");
        theme_font(st.bar_title, ROLE_BAR, FONT_ROW);
        widget_invalidate_force(st.bar_title, (void *)0);
    }
    return 0;
}
/* The two fields and Join; over the keyboard only the field typed in, in the keyboard page's place. */
static int wifi_add_typing(void) { /* which field, -1 neither */
    void *im = input_method(), *edit = im ? P(im, IM_WIDGET) : (void *)0;
    if (!st.kb_win || !wifi_add || !edit || window_of(edit) != wifi_add) return -1;
    return edit == widget_lookup(wifi_add, "edit_passwd", 1);
}
static void wifi_add_layout(void) {
    static const char *const items[2] = { "list_item_wifiname", "list_item_passwd" },
                             *const edits[2] = { "edit_wifiname", "edit_passwd" };
    int at = wifi_add_typing();
    for (int i = 0; wifi_add && i < 2; ++i) {
        void *item = widget_lookup(wifi_add, items[i], 1), *edit = widget_lookup(wifi_add, edits[i], 1);
        if (!item || !edit) continue;
        widget_set_visible(item, at < 0 || at == i, 0);
        if (at == i) {
            widget_move_resize(item, KB_FIELD_X, KB_FIELD_Y, KB_FIELD_W, KB_FIELD_H);
            widget_move_resize(edit, 0, 0, KB_FIELD_W, KB_FIELD_H);
        } else {
            widget_move_resize(item, 32, 56 + 54 * i, 311, 42);
            widget_move_resize(edit, 0, 0, 311, 42);
        }
    }
    if (wifi_add) widget_invalidate_force(wifi_add, (void *)0);
}
void wifi_add_open(void *win) {
    static const char *const state[] = { "normal", "pressed", "over", "disable", "focused" };
    static const char *const prop_name[] = { "bg_color", "border_color", "round_radius" };
    static const char *const items[2] = { "list_item_wifiname", "list_item_passwd" },
                             *const edits[2] = { "edit_wifiname", "edit_passwd" },
                             *const tips[2] = { "Network Name", "Password" };
    char key[STYLE_KEY];
    void *nav = widget_lookup(win, "view_navbar", 1), *eye = widget_lookup(win, "img_visible", 1),
         *btn = widget_lookup(win, "btn_enter", 1);
    if (nav) widget_set_visible(nav, 0, 0);
    if (eye) widget_set_visible(eye, 0, 0);
    for (int i = 0; i < 2; ++i) {
        void *item = widget_lookup(win, items[i], 1), *edit = widget_lookup(win, edits[i], 1);
        if (!item || !edit) continue;
        for (unsigned s = 0; s < sizeof state / sizeof *state; ++s)
            for (unsigned k = 0; k < sizeof prop_name / sizeof *prop_name; ++k)
                widget_set_prop_int(item, style_key(key, state[s], prop_name[k]), 0);
        neo_edit(edit, 18, 18, 18);
        field_tips(edit, tips[i], 275);
    }
    if (btn) {
        widget_move_resize(btn, 107, 178, 161, 44);
        for (unsigned s = 0; s < sizeof state / sizeof *state; ++s) {
            widget_set_prop_int(btn, style_key(key, state[s], "bg_color"), 0);
            widget_set_prop_str(btn, style_key(key, state[s], "bg_image"), "");
            widget_set_prop_str(btn, style_key(key, state[s], "font_name"), "neo");
            widget_set_prop_int(btn, style_key(key, state[s], "font_size"), 17);
            widget_set_prop_int(btn, style_key(key, state[s], "text_color"), 0); /* wifi_add_paint writes it */
        }
        widget_set_text_utf8(btn, "Join");
    }
    wifi_add = win, wifi_add_btn = btn;
    neo_tone_set(win, TONE_KEYS);
    wifi_add_layout();
    widget_on(win, EVT_DESTROY, wifi_add_gone, win);
    timer_add(wifi_add_due, (void *)0, 0);
}
void wifi_add_paint(void *w, void *canvas) {
    if (w != wifi_add || !P(canvas, CANVAS_LCD)) return;
    static const char *const edits[2] = { "edit_wifiname", "edit_passwd" };
    int at = wifi_add_typing();
    neo_ground(w, canvas, 0, 375, TOP, 320);
    if (at >= 0)
        kb_head(w, canvas, 0, (const char *)0);
    else {
        void *second = widget_lookup(w, edits[1], 1);
        int on = second && widget_get_prop_int(second, "focused", 0);
        for (int i = 0; i < 2; ++i) neo_box(canvas, 32, 56 + 54 * i, 311, 42, 21, i == on ? NB_FIELD_ON : NB_FIELD);
        neo_box(canvas, 107, 178, 161, 44, 22, NB_QUIET);
        neo_line(canvas, "Join", 107, 178, 161, 44, 17, SEMI, ipod_light() ? 0xff4a4e56u : neo_ink2(), WORDS_CENTRE);
    }
    paint_bar(w, canvas);
}
/* The status bar itself, in the paint of a window w that covers it: a dialog at 0, 0, which the
 * window manager paints over the bar, or a full-screen window, which gets none. It is the real
 * bar, so it has the theme's and Status Bar's look, battery and icons in either half. */
void paint_bar(void *w, void *canvas) {
    void *bar = *(void *const *)system_bar;
    neo_bar_over = w;
    if (bar) widget_paint(bar, canvas);
    neo_bar_over = (void *)0;
    st.paint_w = w; /* the bar's last child otherwise */
}
/* The dialog's own paint, under its children; the bar goes after the page, as Search's. */
void pl_box_paint(void *w, void *canvas) {
    if (!P(canvas, CANVAS_LCD)) return;
    neo_ground(w, canvas, 0, 375, TOP, 320);
    kb_head(w, canvas, 0, widget_lookup(w, "edit_passwd", 1) ? "i_lock_18" : (const char *)0);
    paint_bar(w, canvas);
}
#define SEARCH_HEAD_H 32 /* Recent Searches over its rows, a row's pitch of 40 with its block 38 high */
#define SEARCH_PITCH 40
/* The dialog as it loads, before its init: every name stock looks up stays. It covers the bar, so
 * it paints the bar (search_paint); it's at 0, 0, so these boxes are the screen's. */
void search_open(void *win) {
    static const char *const tab_state[] = { "normal",
                                             "pressed",
                                             "over",
                                             "disable",
                                             "focused",
                                             "normal_of_active",
                                             "pressed_of_active",
                                             "over_of_active",
                                             "disable_of_active",
                                             "focused_of_active" },
                             *const tabs[] = { "btn_track", "btn_artist", "btn_album",
                                               "btn_genre" },
                             *const lists[] = { "scroll_view_track", "scroll_view_artist",
                                                "scroll_view_album", "scroll_view_genre" },
                             *const messages[] = { "label_track_msg", "label_artist_msg",
                                                   "label_album_msg", "label_genre_msg",
                                                   "label_tip" },
                             *const label_state[] = { "normal", "disable", "focused" },
                             *const full[] = { "view_album", "view_genre" };
    char key[STYLE_KEY];
    void *c, *control = widget_lookup(win, "tab_control", 1),
             *group = widget_lookup(win, "tab_button_group", 1),
             *pages = widget_lookup(win, "pages", 1);
    if (!control || !group || !pages) return;
    /* tab_control stays under the field, whose taps stock binds */
    /* off the screen: its lists stay empty (stock_dbquery) and search.c's page has the results, so all it ever showed
     * was its No Results, before them */
    widget_move_resize(control, 0, 1000, 375, 320 - SEARCH_HISTORY_Y);
    widget_move_resize(group, 24, 4, 327, 34);
    widget_set_self_layout_params(pages, "0", "44", "375", "194");
    widget_move_resize(pages, 0, 44, 375, 194);
    for (unsigned i = 0; i < sizeof full / sizeof *full; ++i)
        if ((c = widget_lookup(win, full[i], 1))) widget_move_resize(c, 0, 0, 375, 194);
    for (unsigned i = 0; i < sizeof tabs / sizeof *tabs; ++i) {
        if (!(c = widget_lookup(win, tabs[i], 1))) continue;
        widget_move_resize(c, (int)i * 327 / 4, 0, (int)(i + 1) * 327 / 4 - (int)i * 327 / 4, 34);
        for (unsigned k = 0; k < sizeof tab_state / sizeof *tab_state; ++k) {
            widget_set_prop_int(c, style_key(key, tab_state[k], "bg_color"), 0);
            widget_set_prop_int(c, style_key(key, tab_state[k], "text_color"), 0); /* search_tabs_paint writes them */
        }
    }
    cp.search_edit = widget_lookup(win, "search_edit", 1);
    if ((c = widget_lookup(win, "img_search", 1))) image_base_set_image(c, "");
    if ((c = widget_lookup(win, "img_return", 1))) { /* the chevron's tap: the ramp draws it */
        widget_use_style(c, "default");
        widget_move_resize(c, 8, 10, 50, 36);
    }
    for (unsigned i = 0; i < sizeof lists / sizeof *lists; ++i)
        if ((c = widget_lookup(win, lists[i], 1)))
            widget_set_prop_int(P(c, W_PARENT), "default_item_height", 52);
    for (unsigned i = 0; i < sizeof messages / sizeof *messages; ++i)
        if ((c = widget_lookup(win, messages[i], 1)))
            for (unsigned k = 0; k < sizeof label_state / sizeof *label_state; ++k)
                widget_set_prop_int(c, style_key(key, label_state[k], "font_size"), 15);
    /* The history (its header, then the list where the rows go) and its tip show only while the
     * tabs don't (search_results), so they sit in the tabs' place, right under the field's strip.
     * Stock never moves them, and neither has a self_layout to put them back. */
    if ((c = widget_lookup(win, "view", 1))) {
        void *list = widget_lookup(c, "list_view", 1);
        widget_move_resize(c, 0, SEARCH_HISTORY_Y, 375, 320 - SEARCH_HISTORY_Y);
        if (list) {
            widget_resize(list, 375, 320 - SEARCH_HISTORY_Y - SEARCH_HEAD_H);
            widget_set_prop_int(list, NEO_OWN_ROWS, SEARCH_PITCH);
            for (unsigned i = 0, n = widget_count_children(list); i < n; ++i)
                if (!tk_strcmp(widget_get_type(widget_get_child(list, i)), "scroll_view"))
                    widget_set_prop_int(widget_get_child(list, i), "_gap", 2);
        }
    }
    if ((c = widget_lookup(win, "view_tip", 1)))
        widget_move_resize(c, 0, SEARCH_HISTORY_Y, 375, 320 - SEARCH_HISTORY_Y);
    st.search_win = win;
    st.search_tabs = group;
    widget_on(win, EVT_DESTROY, search_gone, win);
    search_layout(win, 0);
}
/* The dialog's own paint, under its children: the page, the field, the top line. */
int search_busy(void); /* search.c */
void search_paint(void *w, void *canvas) {
    if (!P(canvas, CANVAS_LCD)) return;
    search_hint(w);
    neo_ground(w, canvas, 0, 375, TOP, 320);
    if (st.kb_win)
        kb_head(w, canvas, 0, "i_search_18");
    else
        neo_field(w, canvas, FIELD_X, FIELD_Y, FIELD_W, FIELD_H, search_bar_lit());
    int busy = search_busy();
    if (busy)
        neo_empty_paint(w, canvas, "pane_search", "Searching\xe2\x80\xa6",
                        busy == 2 ? "Loading the library." : "", 0, 0);
    paint_bar(w, canvas);
}
/* The words in the field the wheel is on, over neo_text. */
int neo_search_ink(void *w, unsigned *color) {
    if (!w || w != cp.search_edit || st.kb_win || !search_bar_lit()) return 0;
    *color = 0xff000000u | (RGBA(neo_on() & 0xffffffu) & 0xffffffu);
    return 1;
}
/* Stock's init names the tabs from its translations (its widget_foreach's visitor, 0x49c3dc:
 * search_track, songer, album, genre), which other pages' words share; the bin's words go back on
 * under the theme's dialog. */
extern int stock_search_init_trampoline(void *win, void *ctx);
void *nth_label(void *w, int *k); /* navigation.c */
int search_bar_lit(void);
/* Q2 Core 1.6.0. The history's header is a small gray title, Recent Searches,
 * its trash out of sight (kept: its click is stock's clear). Clear Recent Searches is a
 * full row of ours after the last search, red, under a line: its click is the trash's. Stock fills the list again after every delete, so the row is looked for
 * on each paint of the dialog and made again when it is gone. */
#define CLEAR_ROW "_clear_row"
static void *history_rows(void) {
    void *win = st.search_win, *view = win ? widget_lookup(win, "view", 1) : (void *)0;
    void *list = view ? widget_lookup(view, "list_view", 1) : (void *)0;
    for (unsigned i = 0, n = list ? widget_count_children(list) : 0; i < n; ++i) {
        void *c = widget_get_child(list, i);
        if (!tk_strcmp(widget_get_type(c), "scroll_view")) return c;
    }
    return (void *)0;
}
static void *search_trash_any(void *w, int depth) { /* trash_in, hidden or not */
    if (!w || depth > 6) return (void *)0;
    if (search_del(w) == 2) return w;
    for (unsigned i = 0, n = widget_count_children(w); i < n; ++i) {
        void *t = search_trash_any(widget_get_child(w, i), depth + 1);
        if (t) return t;
    }
    return (void *)0;
}
static int clear_click(void *ctx, void *event) {
    void *win = st.search_win, *view = win ? widget_lookup(win, "view", 1) : (void *)0;
    void *t = view ? search_trash_any(view, 0) : (void *)0;
    char click[0x30];
    if (t) stock_dispatch_trampoline(t, pointer_event_init(click, EVT_CLICK, t, 0, 0));
    return 0;
}
static void search_head(void *win) {
    void *view = widget_lookup(win, "view", 1), *t = view ? search_trash_any(view, 0) : (void *)0;
    void *head = t ? P(t, W_PARENT) : (void *)0, *list = view ? widget_lookup(view, "list_view", 1) : (void *)0;
    if (!head || !list || head == view) return;
    widget_set_visible(t, 0, 0);
    widget_move_resize(head, 0, 0, 375, SEARCH_HEAD_H);
    for (unsigned i = 0, n = widget_count_children(head); i < n; ++i) {
        void *c = widget_get_child(head, i);
        const char *type = widget_get_type(c);
        if (c == t || (tk_strcmp(type, "label") && tk_strcmp(type, "hscroll_label"))) continue;
        widget_move_resize(c, tk_strcmp(type, "label") ? 30 : 32, 6, 300, 22);
        widget_set_text_utf8(c, "Recent Searches");
        widget_set_prop_str(c, "style:normal:font_name", "neo-text");
        widget_set_prop_int(c, "style:normal:font_size", 17);
        widget_set_prop_int(c, "style:normal:text_color", (int)0xffaaaaaau);
    }
    widget_move_resize(list, 0, SEARCH_HEAD_H, 375, 320 - SEARCH_HISTORY_Y - SEARCH_HEAD_H);
}
static int clear_due; /* clear_row_add is on its way: one timer, not one a paint */
static int clear_row_add(const void *info) {
    (void)info;
    clear_due = 0;
    void *rows = history_rows();
    unsigned n = rows ? widget_count_children(rows) : 0;
    if (!n || widget_lookup(rows, CLEAR_ROW, 0)) return 0;
    void *last = widget_get_child(rows, n - 1);
    int y = I(last, W_Y) + SEARCH_PITCH;
    for (unsigned i = 0; i < n; ++i) { /* the searches in the rows' own face and place */
        int first = 0, x = 30;
        void *item = widget_get_child(rows, i), *l = nth_label(item, &first);
        if (!l) continue;
        for (void *p = P(l, W_PARENT); p && p != item; p = P(p, W_PARENT)) x -= I(p, W_X);
        widget_move_resize(l, x, 0, 270, SEARCH_PITCH - 2);
        theme_font(l, ROLE_TITLE, FONT_ROW);
    }
    void *item = list_item_create(rows, 0, y, 375, SEARCH_PITCH + 12);
    widget_set_name(item, CLEAR_ROW);
    widget_set_prop_int(item, NEO_HEAD, 12); /* its line is in it, over the row */
    widget_use_style(item, widget_get_prop_str(last, "style", "s_listitem_black"));
    void *label = hscroll_label_create(item, 30, 12, 280, SEARCH_PITCH - 2);
    widget_use_style(label, "s_scrlabel_white24l");
    widget_set_text_utf8(label, "Clear Recent Searches");
    theme_font(label, ROLE_TITLE, FONT_ROW);
    neo_red_row(label);
    widget_on(item, EVT_CLICK, clear_click, 0);
    if (I(rows, VIEW_CONTENT_H) < y + SEARCH_PITCH + 12) widget_set_prop_int(rows, "virtual_h", y + SEARCH_PITCH + 12);
    search_head(st.search_win);
    widget_invalidate_force(st.search_win, (void *)0);
    return 0; /* once */
}
int ringnav_search_init(void *win, void *ctx) {
    static const __WCHAR_TYPE__ names[4][8] = { L"Songs", L"Artists", L"Albums", L"Genres" };
    int result = stock_search_init_trampoline(win, ctx);
    if (win == st.search_win) {
        search_head(win);
        for (unsigned i = 0, n = widget_count_children(st.search_tabs); i < n && i < 4; ++i)
            widget_set_text(widget_get_child(st.search_tabs, i), (const unsigned *)names[i]);
        /* Q2 Core 1.1: the field says Search Anything; the tip under the glass lists
         * what it finds (search_tips1), the glass itself a large gray one */
        void *edit = widget_lookup(win, "search_edit", 1), *tip = widget_lookup(win, "view_tip", 1);
        if (edit) widget_set_prop_str(edit, "tips", "Search Anything");
        /* a page with nothing on it yet: the glass and what it finds, as every empty page */
        if (tip) neo_empty_in(tip, "pane_search", "Search Anything", "Songs, artists, albums and settings", SEARCH_HISTORY_Y);
    }
    return result;
}
/* The history's delete buttons, stock's: each row's X (s_btn_cancel_navbar) and the header's trash
 * (s_btn_delete_navbar). Their styles' opaque black border, unseen on stock's black, turns white in
 * Light Mode, a frame broken at its round corners over the selection: neither paints its border
 * (ringnav_paint). 1 the X, 2 the trash, else 0. */
int search_del(void *w) {
    if (!w || !st.search_win || window_of(w) != st.search_win) return 0;
    const char *s = widget_get_prop_str(w, "style", "");
    return !tk_strcmp(s, "s_btn_cancel_navbar") ? 1 : !tk_strcmp(s, "s_btn_delete_navbar") ? 2 : 0;
}
/* The history's trash, when list is the history's own rows' surface and the trash can be clicked;
 * else 0. Found by its style under the history's view, each time: nothing is kept. */
static void *trash_in(void *w, int depth) {
    if (!w || depth > 6 || !widget_get_visible(w)) return (void *)0;
    if (search_del(w) == 2) return w;
    for (unsigned i = 0, n = widget_count_children(w); i < n; ++i) {
        void *t = trash_in(widget_get_child(w, i), depth + 1);
        if (t) return t;
    }
    return (void *)0;
}
void *search_trash(void *list) {
    void *win = st.search_win, *view = win ? widget_lookup(win, "view", 1) : (void *)0, *p = list;
    if (!view || !widget_get_visible(view) || st.kb_win) return (void *)0;
    while (p && p != view) p = P(p, W_PARENT);
    return p ? trash_in(view, 0) : (void *)0;
}
/* The trash's touch area: the header's whole height and 80 wide at its right (it was the icon's
 * own small box). Called as Search lays out. */
void search_trash_size(void *win) {
    void *view = widget_lookup(win, "view", 1), *t = view ? trash_in(view, 0) : (void *)0;
    void *head = t ? P(t, W_PARENT) : (void *)0;
    if (!head || I(head, W_H) < 30 || I(head, W_W) < 200) return;
    widget_move_resize(t, I(head, W_W) - 80, 0, 80, I(head, W_H));
}
/* The X in stock's image's place, the theme's own mark as paint_tick's: 3 px runs, 15 x 13, about a
 * row label's cap height, in the selection's text on the selected row, else the ink. */
void search_x(void *w, void *canvas) {
    if (!P(canvas, CANVAS_LCD)) return;
    neo_icon(w, canvas, "i_x_20", 320 - I(canvas, CANVAS_X), (SEARCH_PITCH - 2 - 20) / 2,
             painting_in(st.sel_accent) ? neo_on() : neo_ink2());
}
/* Stock fills the history anew after each delete: the Clear row again after it. */
void search_over(void *w, void *canvas) {
    if (!w || w != st.search_win || st.kb_win || !P(canvas, CANVAS_LCD)) return;
    void *rows = history_rows();
    if (rows && widget_count_children(rows) && !widget_lookup(rows, CLEAR_ROW, 0) && !clear_due)
        clear_due = 1, timer_add(clear_row_add, (void *)0, 0);
}
/* The tabs of stock's own results, in the group's coordinates. */
void search_tabs_paint(void *group, void *canvas) {
    if (!P(canvas, CANVAS_LCD)) return;
    neo_box(canvas, 0, 0, 327, 34, 17, NB_WELL);
    for (unsigned i = 0, n = widget_count_children(group); i < n && i < 4; ++i) {
        void *tab = widget_get_child(group, i);
        int x = (int)i * 327 / 4, w = (int)(i + 1) * 327 / 4 - x, on = widget_get_prop_int(tab, "value", 0);
        if (on) neo_lit(canvas, &(rect_t){ x + 2, 2, w - 4, 30 }, 15, 0);
        neo_wide_line(canvas, widget_get_text(tab), x + 4, 0, w - 8, 34, 17, on ? SEMI : PLAIN, on ? neo_on() : neo_ink(),
                      WORDS_CENTRE);
    }
}

/* The status pages over stock's windows: Update Library's dialog (full-screen, so it paints the top line itself,
 * paint_bar) and USB mode's page. */
int library_count(const char *sql);
void toast_ms(const char *text, int ms); /* navigation.c */
/* 1 once Cancel stopped the scan (the dialog's or Quick Settings' card), till its end's toast. */
static int scan_stopped __attribute__((section(".scratch")));
/* "12,480" into buf. */
static const char *count_text(char *buf, unsigned size, int n) {
    if (n >= 1000)
        tk_snprintf(buf, size, "%d,%03d", n / 1000, n % 1000);
    else
        tk_snprintf(buf, size, "%d", n);
    return buf;
}
/* A scan's end says what the library holds now, and whether Cancel stopped it. */
static int msg_done(const void *info) {
    char line[48], num[16];
    int n = library_count("select count(*) from songtable"), stopped = scan_stopped;
    (void)info;
    scan_stopped = 0;
    search_index_stale(); /* Search's word index made again, on its own thread */
    if (n >= 0) {
        tk_snprintf(line, sizeof line, "%s \xc2\xb7 %s %s", stopped ? "Update Canceled" : "Library Updated",
                    count_text(num, sizeof num, n), n == 1 ? "Song" : "Songs");
        toast_ms(line, 3500); /* long enough to be the scan's visible end */
    }
    return 0;
}
/* Q2 Core 1.1: Update Library runs in the background. Return on the scan's dialog no
 * longer stops the scan: the dialog closes as at its own end, its close's stop (stock's handler,
 * 0x4a26c0, toolsStopUpdateMusic) let pass (scan_detach, ringnav_stop_update), and the scan's
 * thread goes on alone. scan_watch then waits for its end and toasts the count (msg_done). A
 * dialog kept open under the pages was no way: it stops its own timer once it is not the top window
 * (0x4a274c), and one closed from under them left the window manager waiting. Only Cancel (Quick
 * Settings' card, or a dialog's) stops a scan. Scan Music Now or Scan Specified Folders while one
 * runs says so instead of starting another over it. */
static int scan_bg __attribute__((section(".scratch")));     /* 1 while one runs with no dialog */
static int scan_detach __attribute__((section(".scratch"))); /* its dialog is closing */
static unsigned scan_watch __attribute__((section(".scratch")));
int library_scanning(void); /* coverflow.c */
extern int stock_stop_update_trampoline(void);
int ringnav_stop_update(void) { return scan_detach ? 0 : stock_stop_update_trampoline(); }
int scan_hidden(void) { return scan_bg; }
static int msg_done(const void *info);
static int scan_watch_poll(const void *info) {
    (void)info;
    if (library_scanning()) return 8; /* RET_REPEAT */
    scan_watch = 0;
    scan_bg = 0;
    msg_done((void *)0);
    return 0;
}
static int scan_bg_toast(const void *info) {
    (void)info;
    if (scan_bg) toast_ms("Updating in Background", 1800);
    return 0;
}
void scan_hide(void *dialog) {
    scan_detach = 1; /* until the dialog is gone (msg_gone) */
    scan_bg = 1;
    dialog_quit(dialog, 0);
}
int scan_show(void) {
    if (!scan_bg) return 0;
    toast_ms("Library Update in Progress", 1800);
    return 1;
}
/* Quick Settings' card: the songs found so far (*found, unless 0) and the bar's part of 1000, -1
 * with no total to measure against. */
int scan_progress(int *found) {
    int n = toolsGetMusicNum();
    if (found) *found = n;
    int total = cp.msg_total;
    return total > 0 && *(volatile char *)SCAN_WHOLE == 1 ? (n >= total ? 990 : n * 1000 / total) : -1;
}
void scan_cancel(void) {
    if (library_scanning()) {
        scan_stopped = 1;
        toolsStopUpdateMusic(); /* as the dialog's Cancel: it closes itself */
    }
}
static int msg_gone(void *win, void *event) {
    if (win == st.usb_win) st.usb_win = (void *)0, usb_page_gone();
    if (win == st.msg_win) {
        stop_timer(&cp.msg_timer);
        st.msg_win = (void *)0;
        if (scan_detach) { /* to the background: the count once the scan is over */
            scan_detach = 0;
            if (!scan_watch) scan_watch = timer_add(scan_watch_poll, (void *)0, 500);
            timer_add(scan_bg_toast, (void *)0, 150);
        } else
            timer_add(msg_done, (void *)0, 600);
    }
    return 0;
}
/* Follows stock's label_msg, which it writes from the running count in the language's format, one
 * number, and which is hidden here: "312 of 704 Songs" and the bar's part, held under its end until
 * the dialog closes. With no total to measure against (the first scan, a scan past it, a folder's
 * scan, or until msg_count answers) the line is stock's text and cp.msg_part -1 hides the bar.
 * Whether anything changed. */
static int msg_sync(void) {
    char now[sizeof cp.msg_seen], line[48];
    *now = 0;
    int answer = cp.msg_counting;
    if (answer > 1) { /* the total: read stock's text against it */
        cp.msg_total = answer - 3, cp.msg_counting = 0, cp.msg_seen[0] = 0;
    }
    widget_get_text_utf8(cp.msg_src, now, sizeof now);
    if (!tk_strcmp(now, cp.msg_seen)) return 0;
    tk_snprintf(cp.msg_seen, sizeof cp.msg_seen, "%s", now);
    const char *p = now;
    while (*p && (*p < '0' || *p > '9')) ++p;
    int count = atoi(p), total = cp.msg_total;
    cp.msg_part = -1;
    if (*p && total && count <= total && *(volatile char *)SCAN_WHOLE == 1) {
        cp.msg_part = (short)(1000 * count / total);
        if (cp.msg_part > 990) cp.msg_part = 990;
        char a[16], b[16];
        tk_snprintf(line, sizeof line, "%s of %s Songs", count_text(a, sizeof a, count),
                    count_text(b, sizeof b, total));
        widget_set_text_utf8(cp.msg_line, line);
    } else if (*p) { /* the count so far, as Quick Settings' card says it */
        char a[16];
        tk_snprintf(line, sizeof line, "%s %s", count_text(a, sizeof a, count),
                    count == 1 ? "Song" : "Songs");
        widget_set_text_utf8(cp.msg_line, line);
    } else {
        /* the end: the big words say it, or "Updating Library" stood over "Library Updated" (Q2 Core 1.9.0) */
        void *heading = tk_strcmp(now, "Library Updated") ? 0 : widget_lookup(st.msg_win, "msg_heading", 1);
        if (heading) widget_set_text_utf8(heading, now), cp.msg_part = NEO_JOB_OVER;
        widget_set_text_utf8(cp.msg_line, heading ? "" : now);
    }
    return 1;
}
/* Stock's hidden label repaints nothing, so this does, at the rate stock writes it. */
static int msg_poll(const void *info) {
    (void)info;
    if (msg_sync()) widget_invalidate_force(st.msg_win, &(rect_t){ 0, 120, 375, 164 });
    return 8; /* RET_REPEAT */
}
int library_count(const char *sql);
/* The songs before the scan, off the UI thread as coverflow.c's count_worker: a count, as a
 * 47,000-song library's rows are too many to hold beside the scan. Detached, as nothing may wait
 * for it when the dialog closes; msg_sync takes the answer. */
static void *msg_count(void *unused) {
    cp.msg_counting = 3 + library_count("select count(*) from songtable");
    return 0;
}
int msg_counting(void) { return cp.msg_counting == 1; } /* coverflow.c's library_counting */
/* A line's words on a window whose widgets don't show them: a hidden label. */
static void *said(void *win, const char *name, const char *words) {
    void *c = text(win, 0, 0, 375, 22);
    if (name) widget_set_name(c, name);
    widget_set_text_utf8(c, words);
    widget_set_visible(c, 0, 0);
    return c;
}
/* Stock's window as it loads, before its init. Every look-up stock makes by name still finds its widget. A cable can
 * open USB's page over the scan's dialog, so each has its own st. */
void msg_open(void *win) {
    static const char *const hide[] = { "img_animation", "label_msg", "label_scanfolder",
                                        "img_usbmode",   "scrlabel_info", "img_return",
                                        "img_daccharge", "img_dacset", "btn_no" };
    const char *name = widget_get_prop_str(win, "name", "");
    int scan = !tk_strcmp(name, "updatemusic_dialog");
    void *c, *src = widget_lookup(win, "label_msg", 1), *btn = widget_lookup(win, "btn_no", 1);
    if (scan ? !src || !btn : tk_strcmp(name, "usbmode_page") != 0) return;
    for (unsigned i = 0; i < sizeof hide / sizeof *hide; ++i)
        if ((c = widget_lookup(win, hide[i], 1))) widget_set_visible(c, 0, 0);
    widget_set_sensitive(btn, 0);
    widget_on(win, EVT_DESTROY, msg_gone, win);
    neo_tone_set(win, TONE_STATE);
    said(win, "msg_heading", scan ? "Updating Library" : "Connected");
    c = said(win, "msg_line", "");
    if (!scan) {
        st.usb_win = win;
        if (g_usbmode != 1) usb_page_open(win);
        /* no title, before the first frame: stock hands the card over right after it, and the page before kept its
         * name in the bar for as long as that takes */
        bar_title_name(win);
        return;
    }
    st.msg_win = win, cp.msg_src = src, cp.msg_line = c;
    scan_stopped = 0;
    cp.msg_seen[0] = 0, cp.msg_part = -1, cp.msg_total = 0;
    if (cp.msg_counting != 1) { /* one running answers this dialog too */
        unsigned long thread;
        cp.msg_counting = 1; /* before it starts: it may answer before create returns */
        if (pthread_create(&thread, 0, msg_count, 0))
            cp.msg_counting = 0;
        else
            pthread_detach(thread);
    }
    cp.msg_timer = timer_add(msg_poll, (void *)0, 200);
}
/* The page's ground, and the top line where the window covers it, with no title when bare. */
static void state_ground(void *w, void *canvas, int bare) {
    int y = I(w, W_Y);
    if (y >= 26) return; /* neo_page's */
    neo_ground(w, canvas, 0, 375, TOP, 320);
    neo_bar_bare = bare;
    paint_bar(w, canvas);
    neo_bar_bare = 0;
}
/* A status page's one button, always lit: there is nothing else to press. */
#define STAT_BTN_X 120
#define STAT_BTN_Y 246
#define STAT_BTN_W 134
#define STAT_BTN_H 44
static void state_button(void *canvas, const char *word, int top) {
    neo_lit(canvas, &(rect_t){ STAT_BTN_X, STAT_BTN_Y - top, STAT_BTN_W, STAT_BTN_H }, STAT_BTN_H / 2, 0);
    neo_line(canvas, word, STAT_BTN_X, STAT_BTN_Y - top, STAT_BTN_W, STAT_BTN_H, 17, SEMI, neo_on(), WORDS_CENTRE);
}
/* btn, where that is drawn, itself drawing nothing. */
void state_button_dress(void *btn, int top) {
    static const char *const state[] = { "normal", "pressed", "over", "disable", "focused" };
    char key[STYLE_KEY];
    widget_move_resize(btn, STAT_BTN_X, STAT_BTN_Y - top, STAT_BTN_W, STAT_BTN_H);
    for (unsigned i = 0; i < sizeof state / sizeof *state; ++i) {
        widget_set_prop_int(btn, style_key(key, state[i], "bg_color"), 0);
        widget_set_prop_int(btn, style_key(key, state[i], "border_color"), 0);
        widget_set_prop_str(btn, style_key(key, state[i], "bg_image"), "");
    }
}
/* Under the window's children. */
void msg_paint(void *w, void *canvas) {
    if (!P(canvas, CANVAS_LCD)) return;
    int scan = w == st.msg_win;
    char heading[64] = "", below[64] = "";
    if (scan) msg_sync();
    widget_get_text_utf8(widget_lookup(w, "msg_heading", 1), heading, sizeof heading);
    widget_get_text_utf8(widget_lookup(w, "msg_line", 1), below, sizeof below);
    state_ground(w, canvas, !scan);
    const char *button = scan ? (const char *)0 : usb_page_button();
    neo_state(w, canvas, scan ? ART("orb_note_91") : ART("orb_usb_102"), heading, below,
              !scan ? NEO_STATE : cp.msg_part == -1 ? NEO_NO_TOTAL : cp.msg_part, I(w, W_Y) + (button ? 30 : 0));
    if (button) state_button(canvas, button, I(w, W_Y));
}
/* Wi-Fi Transfer's files (assets/web/q2cgi): how many are safely on the card since it was switched on; *part, the one
 * on its way's part of 1000, or -1 with none. */
int wifi_files(int *part) {
    char b[200];
    unsigned n;
    void *f = fopen("/tmp/q2up", "rb");
    *part = -1;
    if (f) {
        n = fread(b, 1, sizeof b - 1, f), fclose(f), b[n] = 0;
        unsigned all = 0, i = 0, got;
        while (b[i] >= '0' && b[i] <= '9' && all < 400000000u) all = all * 10 + (unsigned)(b[i++] - '0');
        char *path = b + i + 1, *end = b[i] == ' ' ? strrchr(path, '\n') : 0;
        if (end && all) {
            *end = 0;
            long size = file_size(path);
            got = size > 0 ? (unsigned)size : 0;
            got >>= 10, all = (all >> 10) + 1;
            *part = (int)(got >= all ? 1000 : got * 1000 / all);
        }
    }
    if (!(f = fopen("/tmp/q2up.n", "rb"))) return 0;
    n = fread(b, 1, 9, f), fclose(f), b[n] = 0;
    return atoi(b);
}
/* That in words; 0 with nothing moved yet. */
int wifi_words(char *out, unsigned size, int files, int part) {
    if (part >= 0)
        tk_snprintf(out, size, "Receiving a File");
    else if (files > 0)
        tk_snprintf(out, size, "%d File%s Saved", files, files == 1 ? "" : "s");
    else
        return 0;
    return 1;
}
/* Stock's other full-screen status pages, as the scan's dialog and USB's page above. Stock's own widgets are hidden
 * but kept, so stock still writes their words (read each half second, stat_poll) and its keys still work. */
typedef struct {
    const char *win, *orb;
    const char *head_src, *line_src; /* stock labels the words come from, or 0 */
    const char *head, *line;         /* the words when there's no label */
    const char *const *hide;
    int cancel; /* btn_cancel kept, as the scan's Cancel */
} stat_t;
static const char *const stat_hide_wt[] = { "view_navbar", "img_wifitransport", "wifits_info1",
                                            "label_ip", 0 },
                         *const stat_hide_ap[] = { "img_return",   "img_playcover",
                                                   "label_title",  "label_artist",
                                                   "img_airplayicon", "img_setup", 0 },
                         *const stat_hide_as[] = { "scrlabel_msg1", "scrlabel_msg2", 0 },
                         *const stat_hide_po[] = { "img_shutdown", "image_animation", "label_battery", 0 };
static const stat_t stats[] = {
    { "wifitransport_page", ART("orb_wifi_102"), 0, "label_ip", "Wi-Fi Transfer", 0,
      stat_hide_wt, 0 },
    { "airplay_page", ART("orb_airplay_102"), "label_title", "label_artist", "AirPlay", 0,
      stat_hide_ap, 0 },
    { "autoshutdown_dialog", ART("orb_power_102"), "scrlabel_msg1", "scrlabel_msg2", 0, 0,
      stat_hide_as, 1 },
    { "poweroff_page", ART("orb_power_102"), 0, "label_battery", "Shutting Down", 0,
      stat_hide_po, 0 },
};
#define STAT_OPEN 3
static struct {
    void *win, *head, *line;
    const stat_t *s;
    unsigned timer;
} stat_on[STAT_OPEN];
static int stat_words(int k) {
    const stat_t *s = stat_on[k].s;
    void *win = stat_on[k].win;
    char now[128], was[128];
    int changed = 0;
    const char *src[2] = { s->head_src, s->line_src }, *fixed[2] = { s->head, s->line };
    void *dst[2] = { stat_on[k].head, stat_on[k].line };
    for (int i = 0; i < 2; ++i) {
        void *from = src[i] ? widget_lookup(win, src[i], 1) : (void *)0;
        *now = 0;
        if (from) widget_get_text_utf8(from, now, sizeof now);
        if (!*now && fixed[i]) tk_snprintf(now, sizeof now, "%s", fixed[i]);
        /* the countdown's stock line, "(10s)Shutdown", in plain words (1.4.4, seen with the dev
         * build's q2open.txt) */
        if (i == 1 && !tk_strcmp(s->win, "autoshutdown_dialog") && *now == '(') {
            int secs = 0;
            const char *p = now + 1;
            while (*p >= '0' && *p <= '9') secs = secs * 10 + (*p++ - '0');
            if (p > now + 1 && *p == 's' && p[1] == ')')
                tk_snprintf(now, sizeof now, "Turning off in %d second%s", secs, secs == 1 ? "" : "s");
        }
        if (i == 0 && !tk_strcmp(s->win, "wifitransport_page")) {
            int part, files = wifi_files(&part);
            wifi_words(now, sizeof now, files, part);
        }
        /* the power-off page charging: its battery view shows */
        if (i == 0 && !tk_strcmp(s->win, "poweroff_page")) {
            void *charge = widget_lookup(win, "view_charge", 1);
            if (charge && widget_get_visible(charge)) tk_snprintf(now, sizeof now, "Charging");
        }
        *was = 0;
        widget_get_text_utf8(dst[i], was, sizeof was);
        if (tk_strcmp(now, was)) widget_set_text_utf8(dst[i], now), changed = 1;
    }
    return changed;
}
static int stat_poll(const void *info) {
    int k = (int)(long)P(info, TIMER_CTX);
    if (!stat_on[k].win) return 0;
    if (stat_words(k)) widget_invalidate_force(stat_on[k].win, (void *)0);
    return 8; /* RET_REPEAT */
}
static int stat_gone(void *win, void *event) {
    (void)event;
    for (int k = 0; k < STAT_OPEN; ++k)
        if (stat_on[k].win == win) {
            stop_timer(&stat_on[k].timer);
            memset(&stat_on[k], 0, sizeof stat_on[k]);
        }
    return 0;
}
void stat_open(void *win) {
    const char *name = widget_get_prop_str(win, "name", "");
    const stat_t *s = 0;
    for (unsigned i = 0; i < sizeof stats / sizeof *stats; ++i)
        if (!tk_strcmp(name, stats[i].win)) s = &stats[i];
    int k = 0;
    while (k < STAT_OPEN && stat_on[k].win) ++k;
    if (!s || k == STAT_OPEN) return;
    void *c;
    for (const char *const *h = s->hide; *h; ++h)
        if ((c = widget_lookup(win, *h, 1))) widget_set_visible(c, 0, 0);
    widget_on(win, EVT_DESTROY, stat_gone, win);
    stat_on[k].win = win, stat_on[k].s = s;
    if (!tk_strcmp(name, "poweroff_page")) widget_set_prop_str(win, "anim_hint", ""); /* goodbye.c's words fade in place */
    neo_tone_set(win, TONE_STATE);
    stat_on[k].head = said(win, 0, "");
    stat_on[k].line = said(win, 0, "");
    void *btn = s->cancel ? widget_lookup(win, "btn_cancel", 1) : (void *)0;
    if (btn) { /* stat_paint draws it */
        state_button_dress(btn, 0);
        text_ink(btn, 0, INK_BUTTON);
    }
    stat_words(k);
    stat_on[k].timer = timer_add(stat_poll, (void *)(long)k, 500);
}
/* Under the window's children. */
void stat_paint(void *w, void *canvas) {
    if (P(canvas, CANVAS_LCD) && goodbye_paint(w, canvas)) return;
    int k = 0;
    while (k < STAT_OPEN && stat_on[k].win != w) ++k;
    if (k == STAT_OPEN || !P(canvas, CANVAS_LCD)) return;
    const stat_t *s = stat_on[k].s;
    int top = I(w, W_Y);
    char head[128] = "", line[128] = "";
    widget_get_text_utf8(stat_on[k].head, head, sizeof head);
    widget_get_text_utf8(stat_on[k].line, line, sizeof line);
    state_ground(w, canvas, 1);
    neo_state(w, canvas, s->orb, head, line, NEO_STATE, top + (s->cancel ? 30 : 0));
    if (!s->cancel) return;
    state_button(canvas, "Cancel", top);
}

/* Stock's Scan Folders opened by any way (Centre's key-up on Update Library's row): replaced by
 * Q2 Core's own page (scan_folders.c) once it has loaded. */
static int spec_replace(const void *info) {
    (void)info;
    scan_folders_open();
    return 0;
}
void spec_open(void *win) {
    if (!tk_strcmp(widget_get_prop_str(win, "name", ""), "specfolder_page")) timer_add(spec_replace, (void *)0, 0);
}
