/* Home's Library and Streaming: their pages and the lists Home's Split shows. */
#include "navigation.h"
#define LIB_ACTIONS "lib_actions" /* the Library's first row: its Search and Shuffle buttons */

/* A Library row titled text; into: one that opens another list, with stock's own list_into
 * trailing image as the stock Local Music categories place it. Returns the row's list_item. */
static void *library_row(void *view, const char *icon, int (*click)(void *, void *), void *ctx,
                         const char *text, int into) {
    void *label = list_row_core(view, icon, click, ctx, into ? 210 : 260, into);
    widget_set_text_utf8(label, text);
    return P(P(label, W_PARENT), W_PARENT);
}

/* localmusic_page_init: stock's 11 category rows (0x539028), by index (get_localmusic_showinfo
 * 0x50f9e0): Update Library, All Songs, Album, Artist, Genre, Hi-Res, My Fav, Frequent,
 * Recent, Recently Added, Playlist. */
enum {
    L_UPDATE,
    L_SONGS,
    L_ALBUMS,
    L_ARTISTS,
    L_GENRES,
    L_HIRES,
    L_FAV,
    L_FREQUENT,
    L_RECENT,
    L_ADDED,
    L_PLAYLISTS,
    L_STOCK
};

/* Every Library row, stock's and the added ones: its label takes the list titles' role. In a set
 * without Library icons (Classic) it also drops its icon and starts its label at the set's
 * text inset on screen, its right edge kept. */
static void library_look(void *view) {
    const theme_t *T = theme();
    int bare = !geom_val(V_LIB_ART);
    if (!bare && !T->font[ROLE_TITLE] && !T->font_px[ROLE_TITLE]) return;
    for (unsigned i = 0, n = widget_count_children(view); i < n; ++i) {
        void *row = widget_get_child(view, i);
        void *button = widget_count_children(row) ? widget_get_child(row, 0) : (void *)0;
        if (!tk_strcmp(widget_get_prop_str(row, "name", ""), LIB_ACTIONS)) continue;
        for (unsigned j = 0, k = button ? widget_count_children(button) : 0; j < k; ++j) {
            void *c = widget_get_child(button, j);
            if (tk_strcmp(widget_get_type(c), "hscroll_label")) {
                if (bare) widget_set_visible(c, 0, 0);
                continue;
            }
            theme_font(c, ROLE_TITLE, FONT_ROW);
            if (bare) {
                int x = geom_val(V_TEXT_X) - I(button, W_X);
                widget_move_resize(c, x, I(c, W_Y), I(c, W_W) + I(c, W_X) - x, I(c, W_H));
            }
            break;
        }
    }
}

static int lib_search_click(void *ctx, void *event) {
    stock_search(ctx, event);
    return 0;
}
/* The Library's first row (ringnav_paint, for every widget): Search and Shuffle, neo.c's; the wheel's
 * selection, which is the list's, shows as the one it is on, lit. */
void library_paint(void *w, void *canvas) {
    if (!w || !P(canvas, CANVAS_LCD) || tk_strcmp(widget_get_prop_str(w, "name", ""), LIB_ACTIONS))
        return;
    int on = st.touch_mode ? -1 : widget_get_prop_int(P(w, W_PARENT), "_ringnav_index", -1), making = rowpics_making();
    if (making) /* its picture: plain, or with the one that is lit */
        on = rowpics_lit() && P(rowpics_lit(), W_PARENT) == w ? library_row_kind(rowpics_lit()) - 1 : -1;
    neo_library(w, canvas, on, making);
}

/* 1 when the Library leads with Search, in a set without Library icons (Classic): the pull-down's
 * own stock search (0x538bf4, which ignores its arguments) shown, as Home's Split list hides the
 * pull. Home's pane counts Shuffle's row from it (coverflow.c coverflow_home_row). */
int library_search(void) { return !geom_val(V_LIB_ART); }

/* The Library: Search (library_search), one Shuffle row opening its menu, browsing, the user's own
 * lists, listening history, the card's Photos and Videos, then upkeep. The added rows' buttons
 * have no name, so stock's row click
 * (atoi of the name, 0x538c2c) never sees them. */
int ringnav_localmusic(void *win, void *ctx) {
    int result = stock_localmusic_trampoline(win, ctx);
    void *view = win ? widget_lookup(win, "scroll_view_localmusic", 1) : (void *)0;
    if (!view || widget_count_children(view) != L_STOCK) return result;
    void *stock[L_STOCK];
    for (int i = 0; i < L_STOCK; i++) stock[i] = widget_get_child(view, i);
    unsigned n = 0; /* each row moves to n as it comes, so Update Library, left, ends last */
    /* Search and Shuffle: two buttons side by side in the first row (library_paint draws them) */
    void *actions = list_item_create(view, 0, 0, 0, LIB_ROW_H);
    widget_use_style(actions, "s_listitem_black");
    widget_set_name(actions, LIB_ACTIONS);
    static int (*const act[])(void *, void *) = { lib_search_click, shuffle_menu };
    for (int i = 0; i < 2; i++) {
        void *b = button_create(actions, i ? LIB_ROUND_X : LIB_FIELD_X, LIB_TOP_Y,
                                i ? LIB_TOP_H : LIB_FIELD_W, LIB_TOP_H);
        widget_set_name(b, i ? "lib_shuffle" : "lib_search");
        widget_set_opacity(b, 0);
        widget_set_focusable(b, 1); /* two stops of the wheel's, as a grid's tiles */
        widget_on(b, EVT_CLICK, act[i], (void *)0);
    }
    widget_restack(actions, n++);
    /* For You is Home's own row since 1.4.4 (after Library, before Cover Flow), not the
     * Library's */
    static const unsigned char middle[] = { L_ARTISTS,   L_ALBUMS, L_SONGS, L_GENRES,
                                            L_PLAYLISTS, L_FAV,    L_ADDED, L_RECENT };
    for (unsigned i = 0; i < sizeof middle; i++)
        if (middle[i] == L_GENRES) { /* browsing by a tag, as Genre */
            widget_restack(stock[L_GENRES], n++);
            widget_restack(library_row(view, "local_era", era_menu, 0, "Era", 1), n++);
        } else if (middle[i] == L_FAV) { /* Liked Songs lives in Home's Favorites: its row kept hidden */
            widget_set_visible(stock[L_FAV], 0, 0);
            widget_restack(stock[L_FAV], n++);
        } else
            widget_restack(stock[middle[i]], n++);
    widget_set_visible(stock[L_FREQUENT], 0, 0); /* Q2 Core 1.1: no Most Played row */
    widget_restack(stock[L_FREQUENT], n++);
    widget_set_visible(stock[L_HIRES], 0, 0); /* Q2 Core: no Hi-Res, Long Songs or Ratings rows */
    widget_restack(stock[L_HIRES], n++);
    /* Photos and Videos, each only with its folder */
    static const char *const icons[] = { "local_podcasts", "local_audiobooks", "local_photos",
                                         "local_books", "local_videos" };
    char path[sizeof st.media_root];
    for (int k = PHOTOS - 1; k < VIDEOS; k++) /* Q2 Core: Photos and Videos; no Podcasts, Audiobooks */
        if (k + 1 != BOOKS && media_find(k + 1, path))
            widget_restack(
                library_row(view, icons[k], media_click, (void *)(long)(k + 1), MEDIA[k], 1), n++);
    library_look(view);
    return result;
}

/* Home's Library list (coverflow.c home_library), filled each time it opens, as the page is: the
 * same rows in the same order, whatever card, user or app adds. Stock's constructor takes a window
 * and finds the rows' view by name, so list, which holds one of that name, stands in. What else it
 * sets on the window goes again, list being none: the play gif's timer and its handlers. */
void library_rows(void *list) {
    ringnav_localmusic(list, (void *)0);
    ((int (*)(void *, void *))LOCALMUSIC_BG)(list, (void *)0);
    widget_off_by_ctx(list, list);
}

/* What a row of the Library's is to Home's pane (coverflow.c coverflow_home_row): 1 Search, 2
 * Shuffle, 3 Update Library (stock's row, never moved, so the view's last), 0 any other. row is the
 * wheel's stop: a button of the first row's, or a row or something in it. */
int library_row_kind(void *row) {
    const char *name = widget_get_prop_str(row, "name", "");
    if (name && !tk_strcmp(name, "lib_shuffle")) return 2;
    if (name && (!tk_strcmp(name, "lib_search") || !tk_strcmp(name, LIB_ACTIONS))) return 1;
    for (void *w = row, *p; w && (p = P(w, W_PARENT)); w = p) {
        const char *pn = widget_get_prop_str(p, "name", "");
        if (pn && !tk_strcmp(pn, "scroll_view_localmusic")) {
            unsigned n = widget_count_children(p);
            return n && widget_get_child(p, n - 1) == w ? 3 : 0;
        }
    }
    return 0;
}

/* Home pane's Settings caption: the card's free space in tenths of a GB (0: no card mounted, whose
 * dir shares /mnt's device), read with home_counts, never on a wheel move. */
void home_pane_read(int *free_tenths) {
    unsigned card[36], mnt[36], fs[32];
    /* statfs on MIPS o32: f_bsize word 1, f_bavail word 7 (netupdate.c). In binary GB, as About's
     * Remaining: 209715 blocks of 512 B to a tenth, so 32 bits hold a 2 TB card's. */
    *free_tenths = !__xstat(3, "/mnt/mmc", card) && !__xstat(3, "/mnt", mnt) && card[0] != mnt[0] &&
                           !statfs("/mnt/mmc", fs)
                       ? (int)(fs[7] * (fs[1] >> 9) / 209715)
                       : 0;
}
