/* Neo's list pages with a look of their own: the wheel (Genres, Era), the centred rows (Shuffle, Favorites), an
 * empty page's picture and words, an album's songs under its cover, and Files' rows. The numbers are the design's,
 * a window's y the screen's less TOP. The lists themselves stay stock's or page_list's, under these
 * drawings: what is lit, opened and held is theirs. */
#include "navigation.h"
#include "neo.h"

unsigned album_key(void *r); /* coverflow.c */
char *art_path(char *out, unsigned key, const char *suffix);
int video_ext(const char *ext); /* videos.c */
int photo_ext(const char *ext); /* navigation.c */
int coverflow_turning(void);
void *nth_label(void *w, int *k); /* navigation.c */
int xfade_page(void *top);          /* crossfade.c */
#define REC_GENRE 0x1c

static int named(void *win, const char *name) {
    return win && !tk_strcmp(widget_get_prop_str(win, "name", ""), name);
}
static void *top_window(void) { return window_manager_get_top_window(window_manager()); }

/***************************************************************************************************
 * The centred rows
 **************************************************************************************************/

/* A page_list's rows, each a name over a line, made the centred ones: a few choices, in the middle of the page. */
void neo_mid(void *view) {
    int n = (int)widget_count_children(view), pitch = n > 3 ? 64 : 78, h = n * pitch;
    void *box = P(view, W_PARENT);
    widget_set_prop_int(box, "item_height", pitch);
    widget_set_prop_int(view, "_mid", 1);
    widget_set_prop_int(view, "virtual_h", h);
    widget_move_resize(box, 0, (278 - h + 1) / 2, 375, h);
    widget_move_resize(view, 0, 0, 375, h);
    for (int i = 0; i < n; ++i) {
        void *item = widget_get_child(view, (unsigned)i);
        widget_move_resize(item, 0, i * pitch, 375, pitch);
        for (unsigned k = 0, m = 0; k < widget_count_children(item); ++k) {
            void *c = widget_get_child(item, k);
            if (tk_strcmp(widget_get_type(c), "hscroll_label") || m > 1) continue;
            widget_move_resize(c, 42, (pitch - 6) / 2 + (m ? 1 : -24), 291, m ? 22 : 26);
            widget_set_prop_str(c, "style:normal:text_align_h", "center");
            widget_set_prop_int(c, "style:normal:font_size", m ? 17 : 20);
            ++m;
        }
    }
}
/* The lit block's box on such a list, from its row's, and its corner; 0 on any other. A list whose _mid is 2 is one
 * button: a pill. */
int neo_mid_box(void *view, rect_t *r) {
    int mid = widget_get_prop_int(view, "_mid", 0);
    if (!mid) return 0;
    r->h -= 6;
    r->x = mid == 2 ? 94 : 38, r->w = mid == 2 ? 187 : 299;
    return mid == 2 ? r->h / 2 : 16;
}

/***************************************************************************************************
 * Settings
 **************************************************************************************************/

/* A page_list's rows `pitch` apart from the window's row y, `gap` of it left free under the lit block. */
void neo_pitch(void *view, int pitch, int y, int gap) {
    int n = (int)widget_count_children(view), h = n * pitch, room = client_h() - y;
    void *box = P(view, W_PARENT);
    widget_set_prop_int(box, "item_height", pitch);
    widget_set_prop_int(view, "_gap", gap);
    widget_set_prop_int(view, "virtual_h", h);
    if (n && h < room) room = h;
    widget_move_resize(box, 0, y, 375, room);
    widget_move_resize(view, 0, 0, 375, room);
    for (int i = 0; i < n; ++i) widget_move_resize(widget_get_child(view, (unsigned)i), 0, i * pitch, 375, pitch);
}
/* A row that takes something away. */
void neo_red_row(void *label) {
    widget_set_prop_int(label, "style:normal:text_color", (int)NEO_RED_INK);
    widget_set_prop_int(P(label, W_PARENT), "_red", 1);
}
/* row, the wheel's, is one of those: the mark is on it, or on the button or the item round it. */
int neo_red_at(void *row) {
    return widget_get_prop_int(row, "_red", 0) || widget_get_prop_int(P(row, W_PARENT), "_red", 0) ||
           (widget_count_children(row) && widget_get_prop_int(widget_get_child(row, 0), "_red", 0));
}

void neo_state(void *w, void *canvas, const char *orb, const char *title, const char *line, int part, int top) {
    int job = part != NEO_STATE, y = job ? 164 : 203;
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    paint_art(w, canvas, orb, job ? 134 : 129, (job ? 52 : 76) - top); /* 8 px of shadow round it */
    neo_line(canvas, title, 30, y - top, 315, 28, 21, SEMI, neo_ink(), WORDS_CENTRE);
    neo_line(canvas, line, 30, y + 28 - top, 315, 22, 17, PLAIN_NUM, neo_ink2(), WORDS_CENTRE);
    if (part >= 0) neo_level(canvas, 52, 229 - top, 271, 10, part ? 271 * (part > 1000 ? 1000 : part) / 1000 : 0, 0);
    if (job && part != NEO_JOB_OVER)
        neo_line(canvas, "Continues in the background", 30, 254 - top, 315, 22, 17, PLAIN, neo_ink2(), WORDS_CENTRE);
    stock_canvas_set_fill_color(canvas, fill);
}

/* The slider pages (Brightness, the volumes, Balance, Crossfade, Wheel Sensitivity, Resume Songs, Night Shift): a
 * picture or the page's switch with the number under it, or the number alone, big; the bar, its knob, what Center
 * does. In the window's coordinates, under its widgets. */
void neo_slider_page(void *w, void *canvas) {
    int kind = st.slider_kind, own = xfade_page(w), y = TOP;
    if (!st.slider_sw && kind == SLIDER_BOOT) st.slider_sw = widget_lookup(w, "img_bootswitch", 1);
    void *sw = st.slider_sw, *label = widget_lookup(w, kind == SLIDER_BALANCE ? "label_balance" : "label_vol", 1);
    int has = sw && widget_get_visible(sw), on = has && !tk_strcmp(widget_get_prop_str(sw, "image", ""), "switch_on");
    const char *icon = kind == SLIDER_LIGHT ? "i_sun_74" : kind == SLIDER_MAX ? "i_spk_74" : own == 4 ? "i_moon_74" : 0;
    if (icon)
        neo_icon(w, canvas, icon, 151, 72 - y, !has || on ? neo_at() : neo_ink2());
    else if (has)
        neo_switch(canvas, 164, 96 - y, on, 0);
    if (widget_get_visible(P(st.slider_w, W_PARENT))) { /* stock hides it while Starting Volume's switch is off */
        char number[32] = "";
        if (kind == SLIDER_LIGHT)
            tk_snprintf(number, sizeof number, "%d%%", slider_part(st.slider_w, 100));
        else if (label)
            widget_get_text_utf8(label, number, sizeof number);
        const char *n = number[0] == 'V' && number[3] == ':' ? number + 5 : number; /* the picture says it */
        if (icon || has)
            neo_line(canvas, n, 30, 164 - y, 315, 30, 24, SEMI, neo_ink(), WORDS_CENTRE);
        else
            neo_line(canvas, n, 30, 112 - y, 315, 56, 44, SEMI, neo_ink(), WORDS_CENTRE);
        if (kind == SLIDER_BALANCE) {
            neo_line(canvas, "L", 16, 208 - y, 20, 22, 17, PLAIN, neo_ink2(), WORDS_CENTRE);
            neo_line(canvas, "R", 339, 208 - y, 20, 22, 17, PLAIN, neo_ink2(), WORDS_CENTRE);
        }
    }
    else if (kind == SLIDER_BOOT && !own) { /* Starting Volume off: the volume is the last one's */
        neo_line(canvas, "Off", 30, 164 - y, 315, 30, 24, SEMI, neo_ink(), WORDS_CENTRE);
        neo_line(canvas, "Starts at the last volume used.", 30, 204 - y, 315, 22, 17, PLAIN, neo_ink2(), WORDS_CENTRE);
    }
    const void *hint = kind == SLIDER_BOOT && !own ? (const void *)L"Press Center to Turn On or Off" : st.slider_hint;
    neo_wide_line(canvas, (const unsigned *)hint, 20, 254 - y, 335, 22, 17, PLAIN, neo_ink2(), WORDS_CENTRE);
}
/* The bar over stock's own. */
void neo_slider_bar(void *w, void *canvas) {
    if (!w || w != st.slider_w || !P(canvas, CANVAS_LCD)) return;
    int ww = I(w, W_W), at = slider_part(w, ww);
    if (st.slider_kind != SLIDER_BALANCE) {
        neo_level(canvas, 0, 30, ww, 10, at, 30);
        return;
    }
    int mid = ww / 2, from = at < mid ? at : mid, to = at < mid ? mid : at;
    neo_box(canvas, 0, 30, ww, 10, 5, NB_WELL);
    if (to > from) neo_box(canvas, from, 30, to - from < 10 ? 10 : to - from, 10, 5, NB_ACC);
    neo_box(canvas, at - 15, 20, 30, 30, 15, NB_KNOB);
}

/***************************************************************************************************
 * Questions and messages
 **************************************************************************************************/

/* Stock's prompt (confirminfo_dialog), one block in the middle of a plain page: the question, a line under it, Cancel
 * and the button that does it, red where that can't be undone. Stock's labels give the words and its buttons take the
 * keys and the touch; all of it is drawn here. A second prompt can open over one (a held power key). */
#define ASK_Y(h) ((320 - (h)) / 2)
static struct {
    void *win;
    char title[256], line[160];
    int y, check;
} asked[2] __attribute__((section(".scratch")));
const char *confirm_ok; /* the next prompt's button, 0: by its own words */
int confirm_danger;     /* the next prompt deletes */
int neo_ask(void *win) {
    return win && P(win, W_PARENT) == window_manager() && named(win, "confirminfo_dialog");
}
static void ask_add(char *to, unsigned size, const char *s) {
    unsigned n = (unsigned)strlen(to);
    if (n && n + 1 < size) to[n++] = ' ';
    while (*s && n + 1 < size) to[n++] = *s++;
    to[n] = 0;
}
/* Whether a word names what can't be undone. */
static const char *danger(const char *s) {
    static const char *const words[] = { "Delete", "Remove", "Shut Down", "Reset",  "Erase",
                                         "Clear",  "Format", "Dismiss",   "Forget", "Full Factory Reset" };
    for (unsigned i = 0; i < sizeof words / sizeof *words; ++i) {
        unsigned n = (unsigned)strlen(words[i]);
        if (!strncmp(s, words[i], n) && (!s[n] || s[n] == ' ' || s[n] == '?')) return words[i];
    }
    return 0;
}
/* Before the prompt's first paint, once: its words taken, its labels hidden, the buttons on their places. */
void neo_ask_dress(void *w, void *canvas) {
    static const char *const clear[] = { "style:normal:text_color", "style:pressed:text_color", "style:over:text_color",
                                         "style:focused:text_color", "style:pressed:bg_color" };
    void *cell[2] = { widget_lookup(w, "img_cancel", 0), widget_lookup(w, "img_enter", 0) },
         *check = widget_lookup(w, "msg_delcheckbutton", 0);
    if (!cell[0] || !cell[1] || !P(canvas, CANVAS_LCD) || (I(cell[0], W_W) == 134 && I(cell[0], W_H) == 44)) return;
    static int turn;
    int k = asked[0].win == w ? 0 : asked[1].win == w ? 1 : (turn ^= 1);
    asked[k].win = w, *asked[k].title = *asked[k].line = 0;
    widget_set_prop_int(w, "style:normal:bg_color", 0);
    char last[160] = "";
    for (unsigned i = 0, n = widget_count_children(w); i < n; ++i) {
        void *c = widget_get_child(w, i);
        if (c == check || tk_strcmp(widget_get_type(c), "hscroll_label")) continue;
        char all[512] = "", *s = all;
        widget_get_text_utf8(c, all, sizeof all);
        widget_set_visible(c, 0, 0);
        while (*s) { /* a part a line: the last goes under the question */
            char *end = s;
            while (*end && *end != '\n') ++end;
            char more = *end;
            *end = 0;
            if (*last) ask_add(asked[k].title, sizeof asked[k].title, last);
            *last = 0;
            ask_add(last, sizeof last, s);
            s = more ? end + 1 : end;
        }
    }
    if (*asked[k].title && !check)
        ask_add(asked[k].line, sizeof asked[k].line, last);
    else
        ask_add(asked[k].title, sizeof asked[k].title, last);
    unsigned n = (unsigned)strlen(asked[k].title); /* stock's Full Factory Reset has no question mark */
    if (n && !*asked[k].line && danger(asked[k].title) && !strrchr(asked[k].title, '?') && n + 1 < sizeof asked[k].title)
        asked[k].title[n] = '?', asked[k].title[n + 1] = 0;
    char ok[32] = "";
    widget_get_text_utf8(cell[1], ok, sizeof ok);
    const char *word = confirm_ok ?: g_poweroff_state ? "Shut Down" : confirm_danger ? "Delete" : 0;
    if (!word && !tk_strcmp(ok, "OK")) word = tk_str_start_with(asked[k].title, "Import") ? "Import" : danger(asked[k].title);
    if (word) widget_set_text_utf8(cell[1], *word == 'F' && word[1] == 'u' ? "Reset" : word); /* Full Factory Reset */
    int t = neo_block(canvas, asked[k].title, 0, 0, 285, 28, 21, SEMI, 0, 0),
        l = *asked[k].line ? neo_block(canvas, asked[k].line, 0, 0, 270, 22, 17, PLAIN, 0, 0) : 0,
        h = 28 * t + (l ? 6 + 22 * l : 0) + (check ? 42 : 0) + 28 + 44;
    asked[k].y = ASK_Y(h);
    if (check) widget_move_resize(check, 24, asked[k].y + 28 * t + 12, 327, 30);
    for (int i = 0; i < 2; ++i) {
        for (unsigned j = 0; j < sizeof clear / sizeof *clear; ++j) widget_set_prop_int(cell[i], clear[j], 0);
        widget_move_resize(cell[i], 48 + 146 * i, asked[k].y + h - 44, 134, 44);
    }
}
/* The page and its words, under the prompt's widgets; lit: the button the wheel is on. */
void neo_ask_paint(void *w, void *canvas, int lit) {
    void *cell[2] = { widget_lookup(w, "img_cancel", 0), widget_lookup(w, "img_enter", 0) },
         *check = widget_lookup(w, "msg_delcheckbutton", 0);
    int k = asked[1].win == w, y = asked[k].y;
    if (!cell[0] || !cell[1] || !P(canvas, CANVAS_LCD)) return;
    neo_ground(w, canvas, 0, 375, 0, 320);
    y += 28 * neo_block(canvas, asked[k].title, 188, y, 285, 28, 21, SEMI, neo_ink(), 0);
    if (*asked[k].line) neo_block(canvas, asked[k].line, 188, y + 6, 270, 22, 17, PLAIN, neo_ink2(), 0);
    if (check) { /* stock centres its 26 px icon, 10 of space and its words: the box is drawn where the icon goes */
        const unsigned *s = widget_get_text(check);
        canvas_set_font(canvas, (void *)0, 20);
        int x = I(check, W_X) + (I(check, W_W) - 36 - (int)(canvas_measure_text(canvas, s, wide_len(s)) + .5f)) / 2 + 2,
            cy = I(check, W_Y) + (I(check, W_H) - 22) / 2, on = widget_get_prop_int(check, "value", 0) != 0;
        neo_box(canvas, x, cy, 22, 22, 6, on ? NB_ACC : NB_WELL);
        if (on) neo_icon(w, canvas, "i_check_20", x + 1, cy + 1, neo_on());
    }
    for (int i = 0; i < 2; ++i) {
        char s[32] = "";
        int x = I(cell[i], W_X), at = I(cell[i], W_Y), on = i == lit;
        widget_get_text_utf8(cell[i], s, sizeof s);
        int red = on && i && danger(s);
        neo_box(canvas, x, at, 134, 44, 22, red ? NB_RED : on ? NB_LIT : NB_QUIET);
        neo_line(canvas, s, x, at, 134, 44, 17, SEMI,
                 red ? WHITE : on ? neo_on() : ipod_light() ? 0xff4a4e56u : neo_ink2(), WORDS_CENTRE);
    }
}
/***************************************************************************************************
 * The hold menu
 **************************************************************************************************/

/* Stock's sort window made a panel in the middle of the dimmed page (queue_menu.c hold_open): a name, who it is by, and
 * its rows, five at most in sight. Over Now Playing it is glass, and its lit row white. */
#define HOLD_GLASS "_glass"
int neo_hold_ink(void *w, unsigned *color) {
    if (!st.qm_dialog || !w) return 0;
    void *top = w;
    while (top && top != st.qm_dialog) top = P(top, W_PARENT);
    if (!top) return 0;
    int glass = widget_get_prop_int(st.qm_dialog, HOLD_GLASS, 0), lit = painting_in(st.sel_accent), red = *color == NEO_RED_INK;
    unsigned c = lit ? glass ? 0xff111214u : red ? WHITE : neo_on()
                 : red ? glass ? 0xffff9c96u : neo_red() : glass ? WHITE : neo_ink();
    *color = (RGBA(c & 0xffffffu) & 0xffffffu) | 0xff000000u;
    return 1;
}
/* The lit row's block, r the row in the list. */
void neo_hold_lit(void *canvas, const rect_t *r, int red) {
    int glass = widget_get_prop_int(st.qm_dialog, HOLD_GLASS, 0);
    neo_box(canvas, 10, r->y, 239, r->h, 11, glass ? NB_WHITE : 
            red ? NB_RED : NB_LIT);
}
void neo_hold_tick(void *w, void *canvas, int y) {
    int glass = widget_get_prop_int(st.qm_dialog, HOLD_GLASS, 0), lit = painting_in(st.sel_accent);
    neo_icon(w, canvas, "i_check_22", 277 - I(canvas, CANVAS_X), y,
             lit ? glass ? 0xff111214u : neo_on() : glass ? WHITE : neo_at());
}
/* The dimmed page and the panel, under the menu's own rows. */
void neo_hold_paint(void *w, void *canvas) {
    void *nav = w && w == st.qm_dialog ? widget_lookup(w, "view_navbar", 1) : (void *)0,
         *list = nav ? widget_lookup(w, "list_view", 1) : (void *)0, *view = list ? widget_lookup(list, "scroll_view", 1) : (void *)0,
         *title = nav ? widget_lookup(nav, "scrlabel_title", 1) : (void *)0;
    if (!view || I(nav, W_X) != 58 || !P(canvas, CANVAS_LCD)) return;
    int glass = widget_get_prop_int(w, HOLD_GLASS, 0), y = I(nav, W_Y), head = I(nav, W_H), rows = I(list, W_H), h = head + rows + 10,
        n = I(view, VIEW_CONTENT_H);
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    const char *by = widget_get_prop_str(w, "_by", "");
    stock_canvas_set_fill_color(canvas, 0x80000000u);
    canvas_fill_rect(canvas, 0, 0, 375, 320);
    stock_canvas_set_fill_color(canvas, fill);
    if (glass) neo_glass_ground(canvas, 58, y, 259, h);
    neo_box(canvas, 58, y, 259, h, 22, glass ? NB_POP : NB_PANEL);
    if (title) neo_wide_line(canvas, widget_get_text(title), 76, y + 10, 223, 24, 19, SEMI, glass ? WHITE : neo_ink(), WORDS_CENTRE);
    if (*by) neo_line(canvas, by, 76, y + 33, 223, 22, 17, PLAIN, glass ? 0xd9ffffffu : neo_ink2(), WORDS_CENTRE);
    if (n > rows) {
        int track = rows - 12, len = track * rows / n, at = I(view, SCROLL_Y), most = n - rows;
        at = at < 0 ? 0 : at > most ? most : at;
        neo_scroll_in(canvas, 309, y + head + 6 + (track - len) * at / most, len, glass ? 0xffffff : neo_ink2() & 0xffffffu, 128);
    }
}

/***************************************************************************************************
 * The wheel
 **************************************************************************************************/

#define WHEEL_KEPT 9
/* The lit name big in the middle, two before and two after stepping back. The list under it holds the place. */
static struct {
    void *win, *list;
    wheel_text_t text;
    int two;                    /* each has a line under its name */
    int from_x, from_y, from, down, claimed;
    int first, read, n;   /* the names below are first's on; read: they have been */
    float pos;            /* the place in the middle, on its way to the lit row's */
    unsigned timer, last;
    char name[WHEEL_KEPT][96], line[WHEEL_KEPT][32]; /* as last read: another page takes the list's records */
} wh __attribute__((section(".scratch")));

static int wheel_gone(void *ctx, void *event) {
    if (wh.win == ctx) wh.win = wh.list = (void *)0, stop_timer(&wh.timer);
    return 0;
}
static int wheel_n(void) {
    return !tk_strcmp(widget_get_type(wh.list), "table_client") ? I(wh.list, TABLE_ROWS)
                                                                : (int)widget_count_children(wh.list);
}
static int wheel_at(void) { return clamp_step(widget_get_prop_int(wh.list, SEL, 0), wheel_n() - 1, 0); }
static void wheel_to(int i) {
    int n = wheel_n();
    i = i < 0 ? 0 : i >= n ? n - 1 : i;
    if (n <= 0 || i == wheel_at()) return;
    ringnav_select(wh.list, i, n);
    widget_invalidate_force(wh.win, (void *)0);
}
/* A drag turns it, a name every 44 px. */
static int wheel_drag(void *ctx, void *event) {
    if (ctx != wh.win || !wh.down) return 0;
    int dx = I(event, EVENT_X) - wh.from_x, dy = I(event, EVENT_Y) - wh.from_y, up = I(event, EVENT_TYPE) == EVT_POINTER_UP_BEFORE;
    if (up) wh.down = 0;
    if (!wh.claimed) {
        if (up || (dy < 14 && dy > -14)) return 0;
        if (dx > dy ? dx > -dy : dx < -(dy < 0 ? -dy : dy)) {
            wh.down = 0;
            return 0;
        }
        unsigned stop[12];
        wh.claimed = 1;
        pointer_event_init(stop, EVT_POINTER_ABORT, wh.win, wh.from_x, wh.from_y);
        widget_dispatch_event_to_target_recursive(wh.win, stop);
    }
    wheel_to(wh.from - (dy + (dy < 0 ? -22 : 22)) / 44);
    return STOP;
}
void neo_wheel(void *win, void *list, int two, wheel_text_t text) {
    if (wh.win == win && wh.list == list) return;
    int bound = widget_get_prop_int(win, "_wheel", 0);
    wh.win = win, wh.list = list, wh.two = two, wh.text = text, wh.down = 0, wh.n = 0, wh.read = 0;
    wh.pos = (float)wheel_at();
    stop_timer(&wh.timer);
    if (bound) return;
    widget_set_prop_int(win, "_wheel", 1);
    widget_on(win, EVT_DESTROY, wheel_gone, win);
    widget_on(win, EVT_POINTER_MOVE_BEFORE, wheel_drag, win);
    widget_on(win, EVT_POINTER_UP_BEFORE, wheel_drag, win);
}
/* A finger down on the page. */
void neo_wheel_down(void *event) {
    wh.down = wh.claimed = 0;
    if (!event || !wh.win || top_window() != wh.win || I(event, EVENT_Y) < TOP) return;
    wh.down = 1, wh.from = wheel_at(), wh.from_x = I(event, EVENT_X), wh.from_y = I(event, EVENT_Y);
}
/* A tap: the middle opens what is lit, another name comes to the middle. 1: it was the wheel's. */
int neo_wheel_tap(void *target, void *event) {
    if (!wh.win || top_window() != wh.win || window_of(target) != wh.win) return 0;
    int y = I(event, EVENT_Y), d = y < 80 ? -2 : y < 132 ? -1 : y < 206 ? 0 : y < 256 ? 1 : 2, at = wheel_at();
    if (d) {
        wheel_to(at + d);
        return 1;
    }
    ringnav_select(wh.list, at, wheel_n());
    if (!load_rows(&g_menu, wh.list)) return 1;
    for (int i = 0; i < g_menu.n; ++i)
        if (g_menu.id[i] == at) {
            char click[0x30];
            void *row = g_menu.at[i];
            stock_dispatch_trampoline(row, pointer_event_init(click, EVT_CLICK, row, 0, 0));
            break;
        }
    return 1;
}
static void genre_text(int i, char *name, unsigned size, char *under) {
    void *list = P(p_deque_showlist, 0);
    void *r = list && (unsigned)i < deque_size(list) ? deque_at(list, (unsigned)i) : (void *)0;
    const char *s = r ? P(r, REC_GENRE) : (const char *)0;
    tk_snprintf(name, size, "%s", s && *s ? s : "Unknown Genre");
    *under = 0;
}
/* The names on their way: most of the distance at once, then slower, a turn of the ring never waiting for it. */
#define WHEEL_TAU 70.0f /* ms */
static int wheel_glide(const void *unused) {
    unsigned now = (unsigned)time_now_ms();
    float to = (float)wheel_at(), dt = (float)(now - wh.last), off = to - wh.pos;
    wh.last = now;
    if (!wh.win) return wh.timer = 0, 0;
    if (off > 3) wh.pos = to - 3, off = 3; /* round the end, or a hard spin: the last few alone */
    if (off < -3) wh.pos = to + 3, off = -3;
    wh.pos += off * (dt > 200 ? 1 : dt / (dt + WHEEL_TAU));
    off = to - wh.pos;
    int there = off < .012f && off > -.012f;
    if (there) wh.pos = to;
    widget_invalidate_force(wh.win, (void *)0);
    if (!there) return 8; /* RET_REPEAT */
    wh.timer = 0;
    return 0;
}
/* A value on its way through five places, d from the middle one. */
static float along(const short *v, float d) {
    float at = d + 2;
    int k = at < 1 ? 0 : at < 2 ? 1 : at < 3 ? 2 : 3;
    return (float)v[k] + (float)(v[k + 1] - v[k]) * (at - (float)k);
}
static unsigned faded(unsigned c, float a) {
    a = a < 0 ? 0 : a > 1 ? 1 : a;
    return (c & 0xffffffu) | (unsigned)((float)(c >> 24) * a + .5f) << 24;
}
/* Name i, d from the middle: in the page's ink, or as on the lit block. */
static void wheel_name(void *canvas, int i, float d, int on) {
    static const short mid[2][5] = { { 61, 104, 165, 226, 269 }, { 54, 90, 162, 236, 293 } },
                       size[2][5] = { { 18, 23, 30, 23, 18 }, { 17, 22, 32, 22, 17 } };
    /* its full size comes while it still moves, a pixel at a time: grown as it settles, the last step shows */
    float off = d < 0 ? -d : d, px = along(size[wh.two], off < .2f ? 0 : off < 1 ? (off - .2f) / .8f : off);
    int c = (int)(along(mid[wh.two], d) + .5f) - TOP;
    unsigned ink = on ? neo_on() : off < 1.5f ? neo_ink() : neo_ink2();
    neo_line(canvas, wh.name[i], off < .5f ? 64 : 30, c - 22, off < .5f ? 247 : 315, 44, px < 17 ? 17 : (int)(px + .5f), SEMI,
             faded(ink, (2.6f - off) / .6f), WORDS_CENTRE);
    if (wh.two && off < 1.7f) {
        unsigned quiet = on ? (neo_on() & 0xffffffu) | 0xeb000000u : neo_ink2();
        neo_line(canvas, wh.line[i], 30, c + (int)(px / 2 + .5f) + 1, 315, 21, 17, PLAIN,
                 faded(quiet, (1.7f - off) / .6f), WORDS_CENTRE);
    }
}
static void wheel_paint(void *win, void *canvas) {
    int n = wheel_n(), to = wheel_at();
    if (win == top_window()) {
        float off = (float)to - wh.pos;
        if (off != 0 && !wh.timer) {
            wh.last = (unsigned)time_now_ms();
            wh.timer = timer_add(wheel_glide, (void *)0, 16);
            if (!wh.timer) wh.pos = (float)to;
        }
        int first = (int)(wh.pos + .5f) - WHEEL_KEPT / 2;
        if (!wh.read || first != wh.first || n != wh.n) {
            wh.first = first, wh.n = n, wh.read = 1;
            for (int i = 0; i < WHEEL_KEPT; ++i) {
                wh.name[i][0] = wh.line[i][0] = 0;
                if (first + i >= 0 && first + i < n) wh.text(first + i, wh.name[i], sizeof wh.name[i], wh.line[i]);
            }
        }
    }
    rect_t was, lit = { 56, (wh.two ? 136 : 134) - TOP, 263, wh.two ? 76 : 62 };
    int cy = I(canvas, CANVAS_Y);
    neo_ground(win, canvas, 0, 375, TOP, 320);
    neo_box(canvas, lit.x, lit.y, lit.w, lit.h, 18, NB_LIT);
    canvas_get_clip_rect(canvas, &was);
    /* above the block, on it, below it: a name on its edge is half one, half the other */
    for (int part = 0; part < 3; ++part) {
        int y0 = cy + (part == 0 ? 0 : part == 1 ? lit.y : lit.y + lit.h), y1 = cy + (part == 0 ? lit.y : part == 1 ? lit.y + lit.h : 320 - TOP);
        rect_t r = { was.x, y0 > was.y ? y0 : was.y, was.w, 0 };
        r.h = (y1 < was.y + was.h ? y1 : was.y + was.h) - r.y;
        if (r.h <= 0) continue;
        canvas_set_clip_rect(canvas, &r);
        for (int i = 0; i < WHEEL_KEPT; ++i) {
            float d = (float)(wh.first + i) - wh.pos;
            if (!wh.name[i][0] || d < -2.6f || d > 2.6f) continue;
            if (part == 1 ? d < -1.2f || d > 1.2f : part ? d < 0 : d > 0) continue;
            wheel_name(canvas, i, d, part == 1);
        }
    }
    canvas_set_clip_rect(canvas, &was);
}
int neo_is_wheel(void *win) { return win && win == wh.win; }
/* The names are gliding: the glide's 16 ms steps would run late on an idle pass. */
int neo_wheel_turning(void) { return wh.timer != 0; }

/***************************************************************************************************
 * An empty page
 **************************************************************************************************/

/* what's missing and how it comes, under a picture (a tile, or a status page's round one); its strings are kept as
 * they are given: literals. Nothing on it takes a touch. */
#define EMPTY_W 375
#define EMPTY_H 283
#define EMPTY_SEARCH 46 /* lower: the middle of what Search's field (to 78) leaves of the screen */
void neo_empty(void *win, const char *picture, const char *what, const char *how) {
    void *v = view_create(win, 0, 0, EMPTY_W, EMPTY_H);
    widget_set_sensitive(v, 0);
    widget_set_prop_str(v, "_picture", picture);
    widget_set_prop_str(v, "_what", what);
    widget_set_prop_str(v, "_how", how);
    widget_set_prop_int(v, "_empty", 1);
}
void neo_empty_in(void *w, const char *picture, const char *what, const char *how, int top) {
    for (unsigned i = 0, n = widget_count_children(w); i < n; ++i) widget_set_visible(widget_get_child(w, i), 0, 0);
    neo_empty(w, picture, what, how);
    widget_set_prop_int(widget_get_child(w, widget_count_children(w) - 1), "_y0", top);
}
void neo_empty_paint(void *w, void *canvas, const char *picture, const char *what, const char *how, int x0, int y0) {
    /* a "pane" picture is Library's side panel's: here in its small size (empty_*), as large as a tile */
    int pane = tk_str_start_with(picture, "pane"), orb = tk_str_start_with(picture, "orb");
    char name[48];
    if (!tk_strcmp(picture, "pane_search")) y0 -= EMPTY_SEARCH; /* under Search's field */
    tk_snprintf(name, sizeof name, ART("%s%s%s"), pane ? "empty" : "", pane ? picture + 4 : picture,
                !pane ? "" : ipod_light() ? "_l" : "_d");
    paint_art(w, canvas, name, (pane ? 160 : orb ? 129 : 159) - x0, (pane ? 96 : orb ? 76 : 98) - y0);
    neo_line(canvas, what, 30 - x0, (orb ? 203 : 158) - y0, 315, 28, 21, SEMI, neo_ink(), WORDS_CENTRE);
    neo_lines(canvas, how, 30 - x0, (orb ? 231 : 186) - y0, 315, 22, 17, PLAIN, neo_ink2());
}

/***************************************************************************************************
 * An album's songs
 **************************************************************************************************/

static struct {
    void *win, *list, *bar; /* the page, its songs' surface, Play All's bar */
    unsigned key;            /* whose words these are */
    char title[160], artist[160], line[48], art[600];
} al __attribute__((section(".scratch")));

int neo_album_page(void *win) { return named(win, "albuminfo_page"); }
/* Play All's image, the wheel's first stop; stock makes it again at will. */
static void *album_play(void) {
    return al.bar && widget_count_children(al.bar) > 1 ? widget_get_child(al.bar, 1) : (void *)0;
}
void *neo_album_lead(void *w) { return al.win && w == al.list ? album_play() : (void *)0; }
static int album_gone(void *ctx, void *event) {
    if (al.win == ctx) al.win = al.list = al.bar = (void *)0;
    return 0;
}
static int year_row(void *ctx, int n, char **v, char **c) {
    if (n && v[0]) *(int *)ctx = atoi(v[0]);
    return 0;
}
static void album_read(void) {
    void *list = P(p_deque_showlist, 0), *r = list && deque_size(list) ? deque_at(list, 0) : (void *)0;
    if (!r || I(r, REC_TYPE) != 8) return;
    const char *title = P(r, REC_ALBUM), *artist = P(r, REC_ALBUM_ARTIST), *path = P(r, REC_PATH);
    if (!artist || !*artist) artist = P(r, REC_ARTIST);
    unsigned n = deque_size(list), key = (fnv(FNV_SEED ^ n, (const unsigned char *)(path ? path : ""))) | 1;
    if (key == al.key) return;
    al.key = key;
    tk_snprintf(al.title, sizeof al.title, "%s", title && *title ? title : "Unknown Album");
    tk_snprintf(al.artist, sizeof al.artist, "%s", artist && *artist ? artist : "Unknown Artist");
    int year = 0;
    unsigned at = 0;
    char sql[1400];
    static const char ask[] = "select " ALBUM_YEAR " from songtable where album=";
    memcpy(sql, ask, sizeof ask - 1), at = sizeof ask - 1;
    if (title && *title && scan_quote(sql, sizeof sql - 700, &at, title)) {
        static const char with[] = " and fileurl=";
        memcpy(sql + at, with, sizeof with - 1), at += sizeof with - 1;
        if (path && scan_quote(sql, sizeof sql - 1, &at, path)) sql[at] = 0, era_sql(sql, year_row, &year);
    }
    int k = year > 0 ? tk_snprintf(al.line, sizeof al.line, "%d \xc2\xb7 ", year) : 0;
    tk_snprintf(al.line + k, sizeof al.line - (unsigned)k, n == 1 ? "1 Song" : "%u Songs", n);
    /* its cover from Cover Flow's cache, else its first song's own */
    tk_snprintf(al.art, sizeof al.art, "file://");
    if (file_size(art_path(al.art + 7, album_key(r), "")) <= 0 && song_thumb(path, al.art, 1) <= 0) al.art[0] = 0;
}
/* Play All's bar, which stock fills: its image is the row, its other pieces go. */
void neo_album_bar(void *view) {
    void *win = window_of(view);
    if (al.win != win) {
        void *list = widget_lookup(win, "list_view", 1);
        widget_on(win, EVT_DESTROY, album_gone, win);
        al.key = 0, al.win = win, al.list = (void *)0;
        for (unsigned i = 0; list && i < widget_count_children(list); ++i)
            if (!tk_strcmp(widget_get_type(widget_get_child(list, i)), "scroll_view")) al.list = widget_get_child(list, i);
    }
    al.bar = view;
    void *play = album_play();
    if (!play) return;
    if (I(play, W_W) != 375) {
        widget_use_style(play, "default");
        image_base_set_image(play, "");
        widget_move_resize(play, 0, 2, 375, 36);
    }
    for (unsigned i = 0; i < widget_count_children(view); ++i) {
        void *c = widget_get_child(view, i);
        if (c != play && widget_get_visible(c)) widget_set_visible(c, 0, 0);
    }
    if (win == top_window()) album_read();
}
static void album_paint(void *w, void *canvas) {
    char tile[48];
    tk_snprintf(tile, sizeof tile, "%s", ART("tile_72"));
    if (al.art[0]) paint_art(w, canvas, ART("shade_72"), 32 - 4, 42 - TOP - 4);
    if (!al.art[0] || !neo_picture(w, canvas, al.art, 32, 42 - TOP, 72)) paint_art(w, canvas, tile, 32, 42 - TOP);
    neo_line(canvas, al.title, 118, 46 - TOP, 220, 26, 20, SEMI, neo_ink(), WORDS_LEFT);
    neo_line(canvas, al.artist, 118, 71 - TOP, 220, 22, 17, PLAIN, neo_ink2(), WORDS_LEFT);
    neo_line(canvas, al.line, 118, 92 - TOP, 220, 22, 17, PLAIN_NUM, neo_ink2(), WORDS_LEFT);
}

/***************************************************************************************************
 * The playing song's bars
 **************************************************************************************************/

int neo_now(const char *path) {
    unsigned at, n;
    void *r = path ? queue_now(&at, &n) : (void *)0;
    const char *now = r ? P(r, REC_PATH) : (const char *)0;
    return now && !strcmp(now, path);
}
/* w, the cover of a song's row, is the playing song's: stock's lists by their record, the player's own by the
 * song row_cover gave it (_song). Up Next marks its row itself. */
int neo_now_cover(void *w) {
    unsigned song = (unsigned)widget_get_prop_int(w, "_song", 0), at, n;
    void *r = queue_now(&at, &n), *button = P(w, W_PARENT), *row = button ? P(button, W_PARENT) : (void *)0,
         *table = row ? P(row, W_PARENT) : (void *)0;
    const char *now = r ? P(r, REC_PATH) : (const char *)0;
    if (!now || un_page_on(window_of(w))) return 0;
    if (song) return song == (fnv(FNV_SEED, (const unsigned char *)now) | 1);
    if (!table || tk_strcmp(widget_get_type(table), "table_client") || named(window_of(w), "playerqueue_page")) return 0;
    void *list = P(p_deque_showlist, 0), *t;
    int i = I(row, ROW_INDEX);
    if (!list || i < 0 || (unsigned)i >= deque_size(list) || I(t = deque_at(list, (unsigned)i), REC_TYPE) != 8) return 0;
    return P(t, REC_PATH) && !strcmp(P(t, REC_PATH), now);
}
static void files_counted(void);
/* Each UI pass: another song plays, so the list on show is drawn again for its bars. */
void neo_pages_poll(void) {
    static unsigned was;
    unsigned at, n;
    files_counted();
    void *r = queue_now(&at, &n), *top;
    const char *now = r ? P(r, REC_PATH) : (const char *)0;
    unsigned key = now ? fnv(FNV_SEED, (const unsigned char *)now) | 1 : 0;
    if (key == was) return;
    was = key, top = top_window();
    if (g_backlight_status && top && top != st.np_win && !coverflow_turning()) widget_invalidate_force(top, (void *)0);
}

/***************************************************************************************************
 * Files
 **************************************************************************************************/

static struct {
    void *table;
    int left;        /* the page goes, from a folder: its layer is the storage list's by then */
    int mixed;       /* the folder holds more than songs: each file says what it is */
    unsigned key, n; /* the list these are of, and its rows */
    char **tag;      /* a folder of songs: each row's title, then its artist; 0 where the library has none */
} fl __attribute__((section(".scratch")));
static int files_gone(void *ctx, void *event) {
    if (fl.table == ctx) fl.table = (void *)0, fl.left = 0, folder_counts_drop();
    return 0;
}
static int files_root(void) { return g_folder_layer <= 1 && !fl.left; } /* the storage list: the card's and the drive's names alone */
void neo_files_leave(void) { fl.left = 1; }
static const char *file_name(const char *path) {
    const char *slash = path ? strrchr(path, '/') : (const char *)0;
    return slash ? slash + 1 : "";
}
static int tag_row(void *ctx, int n, char **v, char **c) {
    unsigned *hint = ctx;
    void *list = P(p_deque_showlist, 0);
    if (n < 3 || !v[0] || !v[1] || !v[2] || !*v[0] || !*v[1]) return 0;
    for (unsigned k = 0; k < fl.n; ++k) {
        unsigned i = (*hint + k) % fl.n;
        const char *path = P(deque_at(list, i), REC_PATH);
        if (!path || strcmp(path, v[2])) continue;
        if (!fl.tag[2 * i] && (fl.tag[2 * i] = strdup(v[0]))) fl.tag[2 * i + 1] = strdup(v[1]);
        *hint = i + 1;
        break;
    }
    return 0;
}
/* The list on show read once: what it holds, and in a folder of songs each one's title and artist, from the library by
 * the files' names (songtable_filename finds each without a walk of the table). */
static void files_read(void) {
    void *list = P(p_deque_showlist, 0);
    unsigned n = list ? deque_size(list) : 0, key = FNV_SEED ^ n, songs = 0, size = 128, at = 0, hint = 0;
    for (unsigned i = 0; i < n; ++i) {
        const char *path = P(deque_at(list, i), REC_PATH);
        if (path) key = fnv(key, (const unsigned char *)path);
    }
    if ((key |= 1) == fl.key) return;
    folder_count_again((const char *)g_folder_path); /* another folder, or a file here is gone or renamed */
    for (unsigned i = 0; fl.tag && i < 2 * fl.n; ++i) free(fl.tag[i]);
    free(fl.tag);
    fl.tag = 0, fl.key = key, fl.n = n, fl.mixed = 0;
    for (unsigned i = 0; i < n; ++i) {
        void *r = deque_at(list, i);
        fl.mixed |= playback_video(r) != 0;
        if (I(r, REC_TYPE) == 8) ++songs, size += 2 * (unsigned)strlen(file_name(P(r, REC_PATH))) + 4;
    }
    if (fl.mixed || !songs) return;
    static const char head[] = "select name,songer,fileurl from songtable where filename in (";
    char *sql = calloc(size, 1);
    if (sql && (fl.tag = calloc(2 * n, sizeof *fl.tag))) {
        memcpy(sql, head, sizeof head - 1), at = sizeof head - 1;
        for (unsigned i = 0, k = 0; i < n; ++i) {
            void *r = deque_at(list, i);
            if (I(r, REC_TYPE) != 8) continue;
            if (k++) sql[at++] = ',';
            scan_quote(sql, size, &at, file_name(P(r, REC_PATH)));
        }
        sql[at++] = ')', sql[at] = 0;
        era_sql(sql, tag_row, &hint);
    }
    free(sql);
}
/* The list's first row, 2 px lower on the storage list, whose rows are names alone. Moved, never resized: stock's
 * table makes its rows again then, and each answers a press twice. */
void neo_files_open(void *win) {
    void *table = win ? widget_lookup(win, "tableview_folder", 1) : (void *)0;
    if (!table) return;
    fl.left = 0;
    if (I(table, W_H) != 282) widget_move_resize(table, 0, 2, 375, 282);
    I(table, W_Y) = files_root() ? 4 : 2;
    files_read();
}
static void *files_record(void *button) {
    void *row = P(button, W_PARENT), *list = P(p_deque_showlist, 0);
    int i = row ? I(row, ROW_INDEX) : -1;
    return list && i >= 0 && (unsigned)i < deque_size(list) ? deque_at(list, (unsigned)i) : (void *)0;
}
/* A song's row in a folder of songs is its title and artist, as Songs': its title, and its artist in *artist; 0 for any
 * other file. */
const char *neo_files_tag(void *r, const char **artist) {
    void *list = P(p_deque_showlist, 0);
    for (unsigned i = 0; r && list && fl.tag && i < fl.n && i < deque_size(list); ++i)
        if (deque_at(list, i) == r) {
            *artist = fl.tag[2 * i + 1];
            return *artist ? fl.tag[2 * i] : (const char *)0;
        }
    return (const char *)0;
}
/* A row's pieces placed: its name alone stays a widget; the rest is files_paint's. */
void neo_files_row(void *button) {
    files_read();
    const char *tag, *by;
    void *text = (void *)0, *title = (void *)0, *r = files_record(button), *table = P(P(button, W_PARENT), W_PARENT);
    if (!r || I(button, W_H) <= geom(G_PITCH)) return;
    if (fl.table != table) {
        fl.table = table;
        widget_on(table, EVT_DESTROY, files_gone, table);
    }
    int x0 = I(button, W_X) + I(P(button, W_PARENT), W_X), h = I(button, W_H), one = files_root() && I(r, REC_TYPE) != 8;
    for (unsigned i = 0; i < widget_count_children(button); ++i) {
        void *c = widget_get_child(button, i);
        if (tk_str_start_with(widget_get_prop_str(c, "name", ""), "img_choice")) {
            if (widget_get_visible(c)) return; /* choosing files: stock's row */
            continue;
        }
        void *l = !tk_strcmp(widget_get_type(c), "hscroll_label") ? c : (void *)0;
        for (unsigned k = 0; !l && !title && k < widget_count_children(c); ++k)
            if (!tk_strcmp(widget_get_type(widget_get_child(c, k)), "hscroll_label")) l = widget_get_child(c, k);
        if (l && !title)
            text = c, title = l;
        else if (widget_get_visible(c))
            widget_set_visible(c, 0, 0);
    }
    if (!title) return;
    int x = (one ? 84 : 80) - 2 - x0, w = one ? 244 : I(r, REC_TYPE) != 8 ? 248 /* short of its `>` */ : 266, y = one ? 0 : 6, th = one ? h : 24;
    for (unsigned k = 0; text != title && k < widget_count_children(text); ++k)
        if (widget_get_child(text, k) != title) widget_set_visible(widget_get_child(text, k), 0, 0);
    if (I(text, W_X) != x || I(text, W_W) != w || I(text, W_Y) || I(text, W_H) != h) {
        if (text != title)
            widget_move_resize(text, x, 0, w, h);
        else
            widget_move_resize(text, x, y, w, th);
    }
    if (text != title && (I(title, W_X) || I(title, W_Y) != y || I(title, W_W) != w || I(title, W_H) != th))
        widget_move_resize(title, 0, y, w, th);
    if ((tag = neo_files_tag(r, &by))) widget_set_text_utf8(title, tag);
}
static void size_text(char *to, unsigned size, const char *kind, long bytes) {
    unsigned kb = bytes > 0 ? (unsigned)((bytes + 512) / 1024) : 0;
    if (kb < 1000)
        tk_snprintf(to, size, "%s \xc2\xb7 %u KB", kind, kb ? kb : 1);
    else if (kb < 10 * 1024)
        tk_snprintf(to, size, "%s \xc2\xb7 %u.%u MB", kind, kb / 1024, kb % 1024 * 10 / 1024);
    else if (kb < 1000 * 1024)
        tk_snprintf(to, size, "%s \xc2\xb7 %u MB", kind, (kb + 512) / 1024);
    else
        tk_snprintf(to, size, "%s \xc2\xb7 %u.%u GB", kind, kb / 1048576, kb % 1048576 / 1024 * 10 / 1024);
}
/* Each UI pass: a folder's number the worker finished reaches its row, and that row alone. */
static void files_counted(void) {
    static unsigned made;
    unsigned now = folder_counts_made();
    if (now == made || !g_backlight_status) return;
    made = now;
    for (unsigned i = 0, n = fl.table ? widget_count_children(fl.table) : 0; i < n; ++i) {
        void *row = widget_get_child(fl.table, i), *button = widget_count_children(row) ? widget_get_child(row, 0) : (void *)0,
             *r = button ? files_record(button) : (void *)0;
        if (r && I(r, REC_TYPE) == 4 && folder_count_fresh(P(r, REC_PATH))) widget_invalidate_force(button, (void *)0);
    }
}
static void files_paint(void *button, void *canvas) {
    void *r = files_record(button);
    if (!r || I(button, W_H) <= geom(G_PITCH)) return;
    for (unsigned i = 0; i < widget_count_children(button); ++i) {
        void *c = widget_get_child(button, i);
        if (widget_get_visible(c) && tk_str_start_with(widget_get_prop_str(c, "name", ""), "img_choice")) return;
    }
    int x0 = row_x(button, canvas), light = ipod_light(), song = I(r, REC_TYPE) == 8, lit = painting_in(st.sel_accent);
    const char *path = P(r, REC_PATH), *ext = path ? strrchr(path, '.') : (const char *)0;
    unsigned ink = lit ? (neo_on() & 0xffffffu) | 0xe6000000u : neo_ink2();
    char kind[80] = "", url[600];
    int picture = song && ext && photo_ext(ext), video = song && ext && video_ext(ext),
        dead = song && !picture && !video && playback_video(r), playlist = !song && ext && tk_str_start_with(ext, ".m3u");
    if (playlist) { /* stock opens it as a folder of its songs */
        tk_snprintf(kind, sizeof kind, "Playlist");
        paint_art(button, canvas, light ? ART("doc_l") : ART("doc_d"), 24 - x0, 6);
    } else if (!song) {
        paint_art(button, canvas, light ? ART("fold_l") : ART("fold_d"), 22 - x0, 5);
        int n = files_root() ? FC_UNREAD : folder_count(path); /* nothing until it is known (files_counted) */
        if (n >= 0) tk_snprintf(kind, sizeof kind, !n ? "No Items" : n == 1 ? "1 Item" : n < FC_MOST ? "%d Items" : "%d+ Items", n);
    } else if (dead) {
        char up[12] = "File";
        unsigned k = 0;
        for (const char *e = ext ? ext + 1 : ""; *e && k < sizeof up - 1; ++e) up[k++] = (char)(*e >= 'a' && *e <= 'z' ? *e - 32 : *e), up[k] = 0;
        tk_snprintf(kind, sizeof kind, "%s \xc2\xb7 Not supported", up);
        paint_art(button, canvas, light ? ART("doc_l") : ART("doc_d"), 24 - x0, 6);
    } else {
        int own = song_thumb(path, url, 1), drawn = 0;
        if (own <= 0 && !picture && !video && P(r, REC_ALBUM) && *(const char *)P(r, REC_ALBUM)) {
            tk_snprintf(url, sizeof url, "file://");
            own = file_size(art_path(url + 7, album_key(r), "")) > 0;
        }
        if (own > 0) {
            paint_art(button, canvas, ART("shade_44"), 20 - x0, 2);
            drawn = neo_picture(button, canvas, url, 24 - x0, 6, 44);
        }
        if (!drawn) paint_art(button, canvas, ART("tile_44"), 24 - x0, 6);
        if (video) {
            rect_t disc = { 35 - x0, 17, 22, 22 };
            for (int i = 0; i < 22; ++i) round_row(canvas, &disc, 11, i, 0x8c000000u);
            neo_icon(button, canvas, "i_play_10", 42 - x0, 23, WHITE);
        }
        const char *by;
        if (neo_files_tag(r, &by))
            tk_snprintf(kind, sizeof kind, "%s", by);
        else if (path)
            size_text(kind, sizeof kind, picture ? "Picture" : video ? "Video" : "Song", file_size(path));
        if (!picture && !video && neo_now(path)) neo_bars(canvas, 24 - x0, 6);
    }
    if (*kind && (!files_root() || song)) neo_line(canvas, kind, 80 - x0, 29, 262, 21, 17, PLAIN, ink, WORDS_LEFT);
}

/***************************************************************************************************
 * The hooks
 **************************************************************************************************/

/* Under a window's own widgets. */
void neo_pages_ground(void *w, void *canvas) {
    if (named(w, "reset_page") && !widget_get_prop_int(w, "_red", 0)) { /* its last row takes everything */
        void *view = widget_lookup(w, "scroll_view_reset", 1);
        unsigned n = view ? widget_count_children(view) : 0;
        int first = 0;
        void *label = n ? nth_label(widget_get_child(view, n - 1), &first) : (void *)0;
        if (label) neo_red_row(label);
        widget_set_prop_int(w, "_red", 1);
    }
    if (w == al.win && al.key) album_paint(w, canvas);
}
/* Over w's children. */
void neo_pages_paint(void *w, void *canvas) {
    if (!w || !P(canvas, CANVAS_LCD)) return;
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    void *up = P(w, W_PARENT);
    if (up && fl.table && P(up, W_PARENT) == fl.table && !tk_strcmp(widget_get_type(w), "button")) {
        files_paint(w, canvas);
    } else if (up && up == al.list && al.win) { /* a song's place on the album */
        char n[12];
        int i = widget_index_of(w), lit = st.sel_accent && (w == st.sel_accent || w == P(st.sel_accent, W_PARENT));
        void *list = P(p_deque_showlist, 0);
        void *r = list && i >= 0 && (unsigned)i < deque_size(list) ? deque_at(list, (unsigned)i) : (void *)0;
        int track = r ? I(r, REC_TRACK) : 0;
        tk_snprintf(n, sizeof n, "%d", track > 0 && track < 1000 ? track : i + 1);
        if (r && I(r, REC_TYPE) == 8 && neo_now(P(r, REC_PATH))) /* the one playing: Up Next's bars for its number */
            neo_bars_in(canvas, 30, I(w, W_H) / 2 + 9, lit ? neo_on() : neo_at());
        else
            neo_line(canvas, n, 32, 0, 24, I(w, W_H), 17, PLAIN_NUM, lit ? neo_on() : neo_ink2(), WORDS_LEFT);
    } else if (up && up == al.bar && w == album_play()) {
        int lit = lead_lit(w);
        rect_t box = { 14, 0, 347, 36 };
        if (lit) neo_lit(canvas, &box, 11, 0);
        neo_line(canvas, "Play All", 32, 0, 290, 36, 19, SEMI, lit ? neo_on() : neo_ink(), WORDS_LEFT);
    } else if (I(w, W_W) == EMPTY_W && I(w, W_H) == EMPTY_H && widget_get_prop_int(w, "_empty", 0)) {
        neo_empty_paint(w, canvas, widget_get_prop_str(w, "_picture", ""), widget_get_prop_str(w, "_what", ""),
                        widget_get_prop_str(w, "_how", ""), 0, widget_get_prop_int(w, "_y0", TOP));
    } else if (up == window_manager()) {
        if (w != wh.win && w == top_window() && I(g_class_type, 0) == 0xf006 && named(w, "localclass_page")) {
            void *table = files_table(w);
            if (table && I(table, TABLE_ROWS) > 0) neo_wheel(w, table, 0, genre_text);
        }
        if (w == wh.win && wheel_n() > 0) wheel_paint(w, canvas);
    }
    stock_canvas_set_fill_color(canvas, fill);
}
