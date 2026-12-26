/* The Wi-Fi page's rows: the switch, Networks with the connected one first, Add Network. The list is stock's
 * (wifimenu_rows_build), rebuilt whole on every scan and link change; this restyles it after each build. A press on a
 * network is still stock's own row click (wifi_net_click) with the x stock reads: from 276 on it is stock's trash,
 * which asks before it forgets; under that it connects, asks for the password, or asks before it disconnects. */
#include "navigation.h"
#include "neo.h"

#define WIFI_NAME ((char *)wifi_name) /* stock char[256]: the network linked, or being linked */
#define NET_DBM 0x14 /* stock's record of a network: its name @0, its signal */
#define WIFI_NET "_wifi_net"
#define WIFI_NOTE "_wifi_note"
#define NET_MARKS_X 200 /* the marks' view in a row: up to the signal's end */
static struct {
    void *win, *menu;
    int idx, act; /* the menu's network, a row of stock's list; the pick: 1 connect or disconnect, 2 forget */
    char name[64];
} wf __attribute__((section(".scratch")));

static void *wf_net(int idx) {
    void *list = P(wifi_showlist, 0);
    return list && idx >= 0 && (unsigned)idx < deque_size(list) ? deque_at(list, (unsigned)idx) : (void *)0;
}
static const char *wf_name(int idx) {
    void *r = wf_net(idx);
    const char *s = r ? P(r, 0) : (const char *)0;
    return s ? s : "";
}
/* 2 connected, 1 connecting, else 0 */
static int wf_link(const char *name) {
    return *name && !tk_strcmp(name, WIFI_NAME) && (wifi_connectstatus == 1 || wifi_connectstatus == 2) ? wifi_connectstatus : 0;
}
static int wf_row_of(void *button) {
    const char *s = widget_get_prop_str(button, "name", "");
    return *s >= '0' && *s <= '9' ? atoi(s) : -1;
}
static void wf_press(void *button, int x) {
    char click[0x30];
    wifi_net_click(button, pointer_event_init(click, EVT_CLICK, button, x, 0));
}
/* The menu's pick, once the Wi-Fi page is on top again, if its list still holds that network there. */
static int wf_do(const void *info) {
    static int tries;
    int act = wf.act;
    void *top = window_manager_get_top_window(window_manager());
    void *view = top ? widget_lookup(top, "scroll_view_wifi", 1) : (void *)0;
    if (act && !view && ++tries < 12) return 8; /* RET_REPEAT: the menu is still closing */
    tries = 0, wf.act = 0;
    if (!act || !view || tk_strcmp(wf_name(wf.idx), wf.name)) return 0;
    for (unsigned i = 0, n = widget_count_children(view); i < n; ++i) {
        void *item = widget_get_child(view, i), *b = widget_count_children(item) ? widget_get_child(item, 0) : (void *)0;
        if (b && widget_get_prop_int(b, WIFI_NET, 0) == wf.idx + 1) {
            wf_press(b, act == 2 ? 300 : 0);
            break;
        }
    }
    return 0;
}
static int wf_closed(void *ctx, void *event) {
    wf.menu = 0;
    if (wf.act) timer_add(wf_do, (void *)0, 80);
    return 0;
}
static int wf_pick(void *ctx, void *event) {
    wf.act = (int)(long)ctx + 1;
    navigator_back();
    return 0;
}
static int wf_click(void *ctx, void *event) {
    int idx = widget_get_prop_int(ctx, WIFI_NET, 0) - 1;
    const char *name = wf_name(idx);
    if (!*name || wifi_initstatus || wifi_connectstatus == 1) return 0; /* as stock's own */
    int saved = networkCheckConnectedSsid((char *)name);
#ifdef BT_FAKE
    saved |= !tk_strcmp(name, "Home Network"); /* the emulator's only */
#endif
    if (!saved) {
        wf_press(ctx, 0);
        return 0;
    }
    if (wf.menu || !(wf.menu = page_open("core_page", wf_closed, page_keyup))) return 0;
    wf.idx = idx, wf.act = 0;
    tk_snprintf(wf.name, sizeof wf.name, "%s", name);
    void *view = page_list(wf.menu, wf.menu, 0, name, 2, 48);
    page_row_detail(view, 0, wf_link(name) == 2 ? "Disconnect" : "Connect", 0, wf_pick);
    neo_red_row(widget_get_child(page_row_detail(view, 1, "Forget This Network", 0, wf_pick), 0));
    ringnav_select(view, 0, 2);
    return 0;
}
/* Stock's button over its row's whole width, its pictures out of sight; its first label, the row's words. */
static void *wf_plain(void *button, int y, int w) {
    void *name = (void *)0;
    widget_move_resize(button, 0, y, 375, 38);
    for (unsigned i = 0, n = widget_count_children(button); i < n; ++i) {
        void *c = widget_get_child(button, i);
        int words = tk_strcmp(widget_get_type(c), "image") != 0;
        if (words && !name)
            name = c;
        else
            widget_set_visible(c, 0, 0);
    }
    if (!name) return name;
    widget_move_resize(name, 30, 0, w, 38);
    theme_font(name, ROLE_TITLE, FONT_ROW);
    return name;
}
static void *wf_first(void *item) {
    void *b = widget_count_children(item) ? widget_get_child(item, 0) : (void *)0;
    return b && !tk_strcmp(widget_get_type(b), "button") ? b : (void *)0;
}
#ifdef BT_FAKE /* the emulator's only: made-up networks, the first one joined */
static void wf_fake(void) {
    static char rec[3][0x200];
    static const char *const name[3] = { "Upstairs", "Coffee Shop Guest", "Home Network" };
    static const int dbm[3] = { -70, -85, -40 };
    void *list = P(wifi_showlist, 0);
    if (!list || deque_size(list)) return;
    for (int i = 0; i < 3; ++i) {
        char *s = calloc(1, 64);
        tk_snprintf(s, 64, "%s", name[i]);
        for (int k = 4; k < 0x14; k += 4) P(rec[i], k) = "[WPA2-PSK-CCMP][ESS]"; /* stock's click reads them */
        P(rec[i], 0) = s;
        I(rec[i], NET_DBM) = dbm[i];
        _deque_push_back(list, rec[i]);
    }
    tk_snprintf(WIFI_NAME, 64, "%s", name[2]);
    wifi_connectstatus = 2;
}
#endif
int ringnav_wifirows(void *win) {
#ifdef BT_FAKE
    if (g_wififlag) wf_fake();
#endif
    int result = stock_wifirows_trampoline(win);
    void *view = win ? widget_lookup(win, "scroll_view_wifi", 1) : (void *)0, *list = P(wifi_showlist, 0);
    unsigned n = view ? widget_count_children(view) : 0, nets = list ? deque_size(list) : 0;
    if (!n) return result;
    wf.win = win;
    widget_resize(widget_get_child(view, 0), 375, 36);
    if (!g_wififlag || n != nets + 4) return result; /* the switch, Scanning, stock's title, the networks, Add Network */
    widget_set_visible(widget_get_child(view, 1), 0, 0);
    widget_set_visible(widget_get_child(view, 2), 0, 0);
    int joined = -1;
    for (unsigned i = 3; i < n - 1; ++i) {
        void *item = widget_get_child(view, i), *b = wf_first(item);
        int idx = b ? wf_row_of(b) : -1;
        void *r = wf_net(idx);
        if (!r) continue;
        int dbm = I(r, NET_DBM), link = wf_link(wf_name(idx));
        widget_resize(item, 375, 38);
        wf_plain(b, 0, link == 1 ? 190 : 244);
        widget_set_prop_int(b, WIFI_NET, idx + 1);
        void *marks = view_create(b, NET_MARKS_X, 0, 343 - NET_MARKS_X, 38);
        widget_set_name(marks, WIFI_NET);
        widget_set_sensitive(marks, 0);
        widget_set_prop_int(marks, "_sig", dbm >= -65 ? 3 : dbm >= -75 ? 2 : 1);
        widget_set_prop_int(marks, "_link", link);
        widget_off_by_func(b, EVT_CLICK, (void *)wifi_net_click, b);
        widget_on(b, EVT_CLICK, wf_click, b);
        if (link) joined = (int)i;
    }
    void *add = widget_get_child(view, n - 1), *b = wf_first(add);
    if (b) {
        widget_resize(add, 375, 50);
        widget_set_name(add, nets ? WIFI_NOTE "_add" : "");
        wf_plain(b, 12, 311);
    }
    if (joined > 3) widget_restack(widget_get_child(view, (unsigned)joined), 3);
    void *title = list_item_create(view, 0, 0, 375, 34); /* wifi_paint draws it */
    widget_use_style(title, "s_listitem_black");
    widget_set_name(title, WIFI_NOTE);
    widget_restack(title, 1);
    return result;
}
/* The page's lines and gray words, the networks' marks. Called for every widget. */
void wifi_paint(void *w, void *canvas) {
    if (!w || !wf.win || !P(canvas, CANVAS_LCD) || window_of(w) != wf.win) return;
    const char *name = widget_get_prop_str(w, "name", "");
    if (!name || name[0] != '_' || name[1] != 'w') return;
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    if (!tk_strcmp(name, WIFI_NOTE)) {
        neo_rule(canvas, 5);
        neo_line(canvas, "Networks", 32, 10, 200, 22, 17, PLAIN, neo_ink2(), WORDS_LEFT);
        if (wifi_searchtime)
            neo_line(canvas, "Scanning\xe2\x80\xa6", 200, 10, 143, 22, 17, PLAIN, neo_ink2(), WORDS_RIGHT);
    } else if (!tk_strcmp(name, WIFI_NOTE "_add")) {
        neo_rule(canvas, 6);
    } else if (!tk_strcmp(name, WIFI_NET)) {
        static const char *const sig[] = { "i_sig1_22", "i_sig2_22", "i_sig3_22" };
        int lit = painting_in(st.sel_accent), s = widget_get_prop_int(w, "_sig", 1), link = widget_get_prop_int(w, "_link", 0);
        neo_icon(w, canvas, sig[s - 1], 320 - NET_MARKS_X, 8, lit ? neo_on() : neo_ink2());
        if (link == 2) neo_icon(w, canvas, "i_check_20", 290 - NET_MARKS_X, 9, lit ? neo_on() : neo_ink());
        if (link == 1)
            neo_line(canvas, "Connecting\xe2\x80\xa6", 0, 0, 312 - NET_MARKS_X, 38, 17, PLAIN, lit ? neo_on() : neo_ink2(),
                     WORDS_RIGHT);
    } else
        return;
    stock_canvas_set_fill_color(canvas, fill);
}
