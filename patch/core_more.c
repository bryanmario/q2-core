/* Q2 Core 1.1: liked playlists (Favorites' third page). A playlist is liked from its hold menu; the
 * names are kept in LIKED_PL, comma separated (a name with a comma can't be liked). The page lists
 * the liked ones that still exist; a row plays its playlist from the top. */
#include "navigation.h"

#define LIKED_PL "/mnt/data/q2-liked-playlists"
#define LP_ROWS 48
static struct {
    char names[1024];
    int loaded;
    void *page, *lists;
    unsigned idx[LP_ROWS], n;
} lp __attribute__((section(".scratch")));
char *csv_find(char *list, const char *item); /* navigation.c */
int csv_toggle(char *list, unsigned size, const char *item);
int music_records(void *list, int discovery);

static void lp_load(void) {
    if (lp.loaded) return;
    lp.loaded = 1;
    void *f = fopen(LIKED_PL, "rb");
    if (!f) return;
    unsigned n = (unsigned)fread(lp.names, 1, sizeof lp.names - 1, f);
    lp.names[n] = 0;
    fclose(f);
}
int playlist_liked(const char *name) {
    lp_load();
    return name && *name && csv_find(lp.names, name) != 0;
}
/* 1 liked, 0 no longer, -1 when it can't be kept. */
int playlist_like(const char *name) {
    lp_load();
    if (!name || !*name) return -1;
    for (const char *c = name; *c; ++c)
        if (*c == ',') return -1;
    int on = csv_toggle(lp.names, sizeof lp.names, name);
    void *f = on >= 0 ? fopen(LIKED_PL, "wb") : (void *)0;
    if (f) fputs(lp.names, f), fclose(f);
    return on;
}
static int lp_all(void *unused) { return getAllPlayList(); }
static int lp_songs(void *r) { return getMusicByPlayList(I(r, REC_DISC)); }
static int lp_play(void *ctx, void *event) {
    unsigned i = lp.idx[(long)ctx];
    void *r = lp.lists && i < deque_size(lp.lists) ? deque_at(lp.lists, i) : (void *)0;
    int n;
    void *rows = r ? staged_music(lp_songs, r, &n) : (void *)0, *songs = rows ? song_list() : 0;
    for (unsigned k = 0; rows && k < deque_size(rows); ++k)
        if (I(deque_at(rows, k), REC_TYPE) == 8) _deque_push_back(songs, deque_at(rows, k));
    if (songs && deque_size(songs))
        play_folder(songs, 0, 0xf001);
    else
        toast("Empty Playlist");
    if (songs) deque_destroy(songs);
    if (rows) deque_destroy(rows);
    return 0;
}
static int lp_closed(void *ctx, void *event) {
    if (lp.lists) deque_destroy(lp.lists);
    lp.page = lp.lists = 0;
    return 0;
}
static void *empty_win __attribute__((section(".scratch")));
static int empty_closed(void *ctx, void *event) {
    empty_win = 0;
    return 0;
}
void empty_page(const char *title, const char *what, const char *how) {
    if (empty_win || !(empty_win = page_open("core_page", empty_closed, page_keyup))) return;
    page_list(empty_win, empty_win, 0, title, 1, 64);
    neo_empty(empty_win, "card_forgot", what, how);
}
/* Favorites' count: the liked playlists that still exist. */
int liked_playlist_count(void) {
    int count, n = 0;
    void *lists = staged(lp_all, (void *)0, &count);
    for (unsigned i = 0; lists && i < deque_size(lists); ++i)
        n += playlist_liked(P(deque_at(lists, i), REC_NAME));
    if (lists) deque_destroy(lists);
    return n;
}
int liked_playlists(void *ctx, void *event) {
    if (lp.page || !(lp.page = page_open("core_page", lp_closed, page_keyup))) return 0;
    int count;
    lp.lists = staged(lp_all, (void *)0, &count);
    lp.n = 0;
    for (unsigned i = 0; lp.lists && i < deque_size(lp.lists) && lp.n < LP_ROWS; ++i)
        if (playlist_liked(P(deque_at(lp.lists, i), REC_NAME))) lp.idx[lp.n++] = i;
    /* never 0 rows: page_list then shows its caption as a first line, and the bar holds it */
    void *view = page_list(lp.page, lp.page, 0, "Liked Playlists", lp.n ? (int)lp.n : 1, 64);
    if (!lp.n)
        neo_empty(lp.page, "card_forgot", "No Liked Playlists Yet", "Hold a playlist, then select Like.");
    for (unsigned k = 0; k < lp.n; ++k)
        page_row_detail(view, (int)k, P(deque_at(lp.lists, lp.idx[k]), REC_NAME),
                        "Play from the beginning", lp_play);
    return 0;
}
