/* For You (Q2 Core 1.4.3): a streaming service's personal mixes and lists, made offline.
 *
 * The listening history: every counted play (navigation.c play_count: half a song or 4 minutes
 * heard) adds 8 bytes to HIST_FILE, the wall time and the song's listen_key. At HIST_MAX plays the
 * oldest HIST_DROP go (one rewrite, through a temp file). A short or damaged file is read as far as
 * it is whole; a missing one is an empty history. A clock never set (before CLOCK_SET) still
 * counts plays; only Recap and the date windows need the date.
 *
 * The page, the Library's For You row: Daily Mix 1 to 3 (a mix from your most played song of
 * each of your top three artists of the last 30 days, mix.c), On Repeat (most played, last 30
 * days), Forgotten Favourites (4 or 5 hearts, not played in 90 days), Discover (never played, by
 * the artists you play most), Favourite Artists (your hearted artists, then those you play most;
 * each opens its page: Start Mix, Play All, Top Songs, Similar Artists, the heart), Recap (this
 * year's top songs and artists). Everything is worked out as the page opens, on the UI thread,
 * from one read of the library (as Long Songs does), the history and the hearts; nothing is kept
 * after it closes. */
#include "navigation.h"
#include "neo.h"
#include "playback.h"
#include "playlist_art.h"

void *songs_of_artist(const char *artist); /* library_lists.c */
void play_folder(void *dq, int idx, int cls);

#define HIST_FILE "/mnt/data/q2-history"
#define HIST_MAX 20000u  /* 160 KB */
#define HIST_DROP 5000u
#define DAY 86400u
#define LIST_MAX 50u
#define TOP_ARTISTS 3
#define FAV_FILE "/mnt/data/q2-fav-artists"
#define FAV_MAX 128 /* 1.4.5: was 64; a 64-name file still reads (fav_load) */
#define FAV_NAME 64

typedef struct {
    unsigned when, key;
} play_t;

/* ---- the history ---- */

void history_add(unsigned key) {
    play_t p = { 0, key };
    long long now = wall_time();
    p.when = now > 0 ? (unsigned)now : 0;
    void *f = fopen(HIST_FILE, "ab");
    if (!f) return;
    fwrite(&p, sizeof p, 1, f);
    long size = ftell(f);
    fclose(f);
    if (size < (long)(HIST_MAX * sizeof p)) return;
    unsigned got = 0;
    play_t *all = read_all(HIST_FILE, (HIST_MAX + 64) * sizeof p, &got);
    unsigned n = got / sizeof p;
    if (all && n > HIST_DROP) blob_io(HIST_FILE, HIST_FILE ".tmp", all + HIST_DROP, (n - HIST_DROP) * sizeof p, 1);
    free(all);
}
/* The history, oldest first, its count in *n; 0 when there is none. */
static play_t *history_read(unsigned *n) {
    unsigned got = 0;
    play_t *all = read_all(HIST_FILE, (HIST_MAX + 64) * sizeof(play_t), &got);
    *n = all ? got / sizeof(play_t) : 0;
    if (!*n) free(all), all = 0;
    return all;
}

/* ---- favourite artists: their names, FAV_NAME bytes each ---- */

static struct {
    char name[FAV_MAX][FAV_NAME];
    int read;
    unsigned fails; /* a like's failed reads (blob_load) */
} fav __attribute__((section(".scratch")));
/* The names read in (blob_load: as long as the file is, as 1.4.4's held 64), 0 while they can't be:
 * none is shown then, none saved over them, and the next use reads again. */
static int fav_load(unsigned *fails) {
    if (fav.read) return 1;
    fav.read = blob_load(FAV_FILE, fav.name, sizeof fav.name, fails);
    for (int i = 0; i < FAV_MAX; ++i) fav.name[i][FAV_NAME - 1] = 0; /* a damaged file: still ends */
    return fav.read;
}
static int fav_find(const char *artist) {
    fav_load(0);
    for (int i = 0; i < FAV_MAX; ++i)
        if (fav.name[i][0] && !strcasecmp(fav.name[i], artist)) return i;
    return -1;
}
static int fav_toggle(const char *artist) {
    if (!fav_load(&fav.fails)) { /* never written over names not read */
        toast("Couldn't Save");
        return 0;
    }
    int i = fav_find(artist);
    if (i >= 0) {
        memset(fav.name[i], 0, FAV_NAME);
    } else {
        for (i = 0; i < FAV_MAX && fav.name[i][0]; ++i) {}
        if (i == FAV_MAX) {
            toast("Liked Artists Limit Reached");
            return 0;
        }
        tk_snprintf(fav.name[i], FAV_NAME, "%s", artist);
    }
    if (!blob_io(FAV_FILE, FAV_FILE ".tmp", fav.name, sizeof fav.name, 1)) toast("Couldn't Save");
    return 1;
}
/* Q2 Core 1.4.5: liking an artist lives where an artist is, an album's or an
 * artist's hold menu (queue_menu.c) and the artist's page, and the list in Favorites. */
int artist_liked(const char *artist) { return artist && *artist && fav_find(artist) >= 0; }
int liked_artist_count(void) {
    fav_load(0);
    int n = 0;
    for (int i = 0; i < FAV_MAX; ++i) n += fav.name[i][0] != 0;
    return n;
}
static void liked_fill(void);
/* Like or unlike; says which. */
void artist_like(const char *artist) {
    if (!artist || !*artist) return;
    int was = artist_liked(artist);
    if (!fav_toggle(artist)) return;
    toast(was ? "Removed From Liked Artists" : "Added to Liked Artists");
}

/* ---- the library, as the page opens ---- */

typedef struct {
    unsigned key, plays, recent, last; /* plays all told, in the window, the last play's time */
    unsigned char hearts;
} song_t;
static struct {
    void *all;       /* the library's rows (songs_unsorted) */
    song_t *s;
    unsigned n;
    unsigned *by_key; /* indices sorted by key */
    play_t *hist;
    unsigned hn, now;
    int dated;
    void *page, *list_page, *artists_page, *artist_page;
    char artist[FAV_NAME]; /* the artist page's */
    char top[16][FAV_NAME]; /* artists by plays: Daily Mixes, Discover, Favourite Artists */
    unsigned top_n;
    unsigned daily[TOP_ARTISTS]; /* each Daily Mix's seed row */
    char similar[8][FAV_NAME];
    unsigned similar_n;
} fy __attribute__((section(".scratch")));

static int by_key_cmp(const void *a, const void *b) {
    unsigned x = fy.s[*(const unsigned *)a].key, y = fy.s[*(const unsigned *)b].key;
    return (x > y) - (x < y);
}
static int find_key(unsigned key) {
    unsigned lo = 0, hi = fy.n;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (fy.s[fy.by_key[mid]].key < key)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < fy.n && fy.s[fy.by_key[lo]].key == key ? (int)fy.by_key[lo] : -1;
}
static const char *artist_of(unsigned i) {
    const char *a = P(deque_at(fy.all, i), REC_ARTIST);
    return a ? a : "";
}
static void daily_forget(void); /* the mixes' rows are the library read's */
static void fy_free(void) {
    daily_forget();
    if (fy.all) deque_destroy(fy.all);
    free(fy.s), free(fy.by_key), free(fy.hist);
    fy.all = 0, fy.s = 0, fy.by_key = 0, fy.hist = 0, fy.n = fy.hn = 0;
}
/* The library's read is kept while any of these pages is open (For You's, or an artist's page
 * opened from Favorites' Liked Artists). */
static void fy_release(void) {
    if (!fy.page && !fy.list_page && !fy.artists_page && !fy.artist_page) fy_free();
}

/* Artists by plays in the window (all time when it has none), into fy.top. */
typedef struct {
    unsigned hash, count, row;
} tally_t;
static int by_count(const void *a, const void *b) {
    unsigned x = ((const tally_t *)a)->count, y = ((const tally_t *)b)->count;
    return (x < y) - (x > y);
}
static void top_artists(void) {
    tally_t *t = calloc(fy.n + 1, sizeof *t);
    unsigned m = 0, window = 0;
    for (unsigned i = 0; i < fy.n; ++i) window += fy.s[i].recent;
    fy.top_n = 0;
    for (unsigned i = 0; t && i < fy.n; ++i) {
        unsigned c = window ? fy.s[i].recent : fy.s[i].plays;
        const char *a = artist_of(i);
        if (!c || !*a) continue;
        unsigned h = fnv(FNV_SEED, (const unsigned char *)a), k = 0;
        while (k < m && t[k].hash != h) ++k;
        if (k == m) t[m].hash = h, t[m].row = i, t[m++].count = 0;
        t[k].count += c;
        if (c > fy.s[t[k].row].recent + fy.s[t[k].row].plays * !window) t[k].row = i; /* its most played */
        if (m > 2000) break;
    }
    if (t) qsort(t, m, sizeof *t, by_count);
    for (unsigned k = 0; t && k < m && fy.top_n < 16; ++k) {
        tk_snprintf(fy.top[fy.top_n], FAV_NAME, "%s", artist_of(t[k].row));
        if (fy.top_n < TOP_ARTISTS) fy.daily[fy.top_n] = t[k].row;
        ++fy.top_n;
    }
    free(t);
}

static int fy_load(void) {
    int n;
    fy_free();
    fy.all = staged(songs_unsorted, (void *)1, &n);
    fy.n = fy.all ? deque_size(fy.all) : 0;
    fy.s = calloc(fy.n + 1, sizeof *fy.s);
    fy.by_key = calloc(fy.n + 1, sizeof *fy.by_key);
    unsigned *keys = calloc(fy.n + 1, sizeof *keys);
    unsigned char *h = calloc(fy.n + 1, 1);
    if (!fy.n || !fy.s || !fy.by_key || !keys || !h) {
        free(keys), free(h);
        fy_free();
        return 0;
    }
    for (unsigned i = 0; i < fy.n; ++i) keys[i] = fy.s[i].key = listen_key(deque_at(fy.all, i)), fy.by_key[i] = i;
    qsort(fy.by_key, fy.n, sizeof *fy.by_key, by_key_cmp);
    rate_keys(keys, fy.n, h);
    for (unsigned i = 0; i < fy.n; ++i) fy.s[i].hearts = h[i];
    free(keys), free(h);
    long long now = wall_time();
    fy.now = now > 0 ? (unsigned)now : 0;
    fy.dated = fy.now >= CLOCK_SET;
    fy.hist = history_read(&fy.hn);
    /* the window: the last 30 days, or with no clock the last 300 plays */
    for (unsigned j = 0; j < fy.hn; ++j) {
        int i = find_key(fy.hist[j].key);
        if (i < 0) continue;
        song_t *s = fy.s + i;
        ++s->plays;
        if (fy.hist[j].when > s->last) s->last = fy.hist[j].when;
        int in = fy.dated ? fy.hist[j].when + 30 * DAY >= fy.now : j + 300 >= fy.hn;
        s->recent += (unsigned)in;
    }
    plays_load(0); /* plays counted before the history began */
    for (int k = 0; k < PLAYS_SLOTS; ++k) {
        int i = st.plays[k].key ? find_key(st.plays[k].key) : -1;
        if (i >= 0 && st.plays[k].n > fy.s[i].plays) fy.s[i].plays = st.plays[k].n;
    }
    top_artists();
    return 1;
}

/* ---- the song lists: rows play the list from themselves (ratings.c's rt_play) ---- */

void *row_cover(void *item, void *t, int h, const char *image); /* upnext.c */
void row_cover_quiet(int on);
void *text(void *parent, int x, int y, int w, int h); /* coverflow.c */
void empty_page(const char *title, const char *what, const char *how); /* core_more.c */

/* Q2 Core 1.6.2: a row's tile, 38 px at its left, glossy and in
 * a colour of its own (assets/icons/make_foryou.py); the lit row shows the same one. */
static void *row_tile(void *item, const char *image) {
    return row_cover(item, (void *)0, page_h(64), image);
}
/* An empty page (every page's message goes in the middle): the row's tile, what is
 * missing, and how it comes. One at a time. */
static void *fy_empty_win;
static int fy_empty_closed(void *ctx, void *event) {
    fy_empty_win = 0;
    return 0;
}
static void *fy_empty(const char *title, const char *icon, const char *what, const char *how) {
    if (fy_empty_win || !(fy_empty_win = page_open("core_page", fy_empty_closed, page_keyup))) return 0;
    void *view = page_list(fy_empty_win, fy_empty_win, 0, title, 1, 64);
    neo_empty(fy_empty_win, icon + sizeof "classic_light_neo_" - 1, what, how);
    return view;
}

/* The list's rows and their songs, for their pictures (foryou_thumb_poll, as Search's). */
static struct {
    void *view, *item[LIST_MAX + 1], *rec[LIST_MAX + 1];
    unsigned n;
} fl __attribute__((section(".scratch")));
static int list_closed(void *ctx, void *event) {
    fy.list_page = 0;
    fl.view = 0, fl.n = 0;
    int r = rt_closed(ctx, event);
    fy_release();
    return r;
}
void foryou_thumb_poll(void) {
    static unsigned made, seen;
    if (!fy.list_page || !fl.view || !fl.n || !g_backlight_status ||
        window_manager_get_top_window(window_manager()) != fy.list_page)
        return;
    rows_thumbs(fl.view, fl.item, fl.rec, fl.n, &seen, &made);
}
/* A list of songs, each with its picture as Local Songs' rows; none: the empty page, with the
 * row's tile. */
/* Q2 Core 1.6.1: a mix's first row is Play All, over
 * its songs. The songs' rows then stand one lower than their songs in the list: a row's click
 * carries its row, and the hold menu asks foryou_list_skip for the rows before the songs. */
static int fl_skip;
int foryou_list_skip(void *page) { return page && page == fy.list_page ? fl_skip : 0; }
static int mix_play(void *ctx, void *event) {
    long row = (long)ctx;
    return rt_play((void *)(row > 0 ? row - 1 : 0), event);
}
static void list_show_rows(const char *title, const unsigned *rows, unsigned n, const char *icon, const char *none,
                           const char *how, int with_plays, int play_all);
static void list_show(const char *title, const unsigned *rows, unsigned n, const char *icon, const char *none,
                      const char *how, int with_plays) {
    list_show_rows(title, rows, n, icon, none, how, with_plays, 0);
}
static void list_show_rows(const char *title, const unsigned *rows, unsigned n, const char *icon, const char *none,
                           const char *how, int with_plays, int play_all) {
    if (!n) {
        fy_empty(title, icon, none, how);
        return;
    }
    if (st.rt_page || !(st.rt_page = fy.list_page = page_open("foryou_list_page", list_closed, page_keyup))) return;
    widget_set_prop_int(st.rt_page, PAGE_PART,
                        (int)(hash_bytes(FNV_SEED, (const unsigned char *)title, (unsigned)strlen(title)) >> 1));
    void *list = _create_deque("stSongInfo");
    deque_init(list);
    for (unsigned i = 0; i < n; ++i) _deque_push_back(list, deque_at(fy.all, rows[i]));
    st.rt_list = list;
    fl_skip = play_all ? 1 : 0;
    void *view = page_list(st.rt_page, st.rt_page, 0, title, (int)n + fl_skip, 64);
    char name[512], detail[300];
    fl.view = view, fl.n = 0;
    if (play_all) {
        tk_snprintf(detail, sizeof detail, n == 1 ? "1 Song" : "%u Songs", n);
        row_tile(page_row_detail(view, 0, "Play All", detail, mix_play), icon);
    }
    row_cover_quiet(1); /* the worker makes the pictures of the rows on show, not all fifty */
    for (unsigned i = 0; i < n && i < LIST_MAX; ++i) {
        void *r = deque_at(list, i);
        const char *artist = P(r, REC_ARTIST);
        unsigned c = fy.s[rows[i]].plays;
        if (with_plays && c)
            tk_snprintf(detail, sizeof detail, c == 1 ? "%s \xc2\xb7 1 play" : "%s \xc2\xb7 %u plays",
                        artist ? artist : "", c);
        else
            tk_snprintf(detail, sizeof detail, "%s", artist ? artist : "");
        void *item = page_row_detail(view, (int)i + fl_skip, track_name(name, sizeof name, r), detail,
                                     play_all ? mix_play : rt_play);
        row_cover(item, r, page_h(64), 0);
        /* a name longer than its room beside the picture ends in an ellipsis (it was drawn from
         * its middle, its first letters cut) */
        for (unsigned k = 0, m = widget_count_children(item); k < m; ++k) {
            void *lab = widget_get_child(item, k);
            if (!tk_strcmp(widget_get_type(lab), "hscroll_label")) hscroll_label_set_ellipses(lab, 1);
        }
        fl.item[fl.n] = item, fl.rec[fl.n++] = r;
    }
    row_cover_quiet(0);
}

static unsigned *sort_counts;
static int by_value(const void *a, const void *b) {
    unsigned x = sort_counts[*(const unsigned *)a], y = sort_counts[*(const unsigned *)b];
    return (x < y) - (x > y);
}
static void shuffle_rows(unsigned *r, unsigned n) {
    for (unsigned i = n; i > 1; --i) {
        unsigned j = rand_below(i), t = r[i - 1];
        r[i - 1] = r[j], r[j] = t;
    }
}

static int on_repeat(void *ctx, void *event) {
    unsigned rows[LIST_MAX], n = 0, *v = calloc(fy.n + 1, sizeof *v);
    for (unsigned i = 0; v && i < fy.n; ++i) v[i] = fy.s[i].recent;
    unsigned *idx = calloc(fy.n + 1, sizeof *idx), m = 0;
    for (unsigned i = 0; idx && v && i < fy.n; ++i)
        if (v[i] >= 2) idx[m++] = i;
    sort_counts = v;
    if (idx && m) qsort(idx, m, sizeof *idx, by_value);
    for (unsigned k = 0; k < m && n < 25; ++k) rows[n++] = idx[k];
    list_show("On Repeat", rows, n, "classic_light_neo_card_repeat", "Nothing on Repeat Yet",
              "Songs you play often appear here.", 1);
    free(v), free(idx);
    return 0;
}
static int forgotten(void *ctx, void *event) {
    unsigned rows[LIST_MAX], n = 0;
    unsigned *idx = calloc(fy.n + 1, sizeof *idx), m = 0;
    for (unsigned i = 0; idx && i < fy.n; ++i) {
        const song_t *s = fy.s + i;
        /* 1.6.0: not only hearted songs. Also songs played a lot before (3 or
         * more plays). Not played in the last 60 days; with no clock, not in the last 300 plays. */
        int loved = s->hearts >= 4 || s->plays >= 3;
        int old = fy.dated ? !s->last || s->last + 60 * DAY < fy.now : !s->recent;
        if (loved && old) idx[m++] = i;
    }
    if (idx) shuffle_rows(idx, m);
    for (unsigned k = 0; k < m && n < LIST_MAX; ++k) rows[n++] = idx[k];
    list_show("Forgotten Favorites", rows, n, "classic_light_neo_card_forgot", "No Forgotten Favorites Yet",
              "Favorites you haven't played lately.", 0);
    free(idx);
    return 0;
}
static int discover(void *ctx, void *event) {
    unsigned rows[LIST_MAX], n = 0;
    unsigned *idx = calloc(fy.n + 1, sizeof *idx), m = 0;
    for (unsigned i = 0; idx && i < fy.n; ++i) {
        if (fy.s[i].plays || fy.s[i].hearts == 1) continue;
        const char *a = artist_of(i);
        int near = !fy.top_n;
        for (unsigned t = 0; t < fy.top_n && !near; ++t) near = !strcasecmp(a, fy.top[t]);
        if (near) idx[m++] = i;
    }
    if (idx) shuffle_rows(idx, m);
    for (unsigned k = 0; k < m && n < LIST_MAX; ++k) rows[n++] = idx[k];
    list_show("Discover", rows, n, "classic_light_neo_card_discover", "No New Songs",
              "Songs you haven't played appear here.", 0);
    free(idx);
    return 0;
}

/* ---- Recap ---- */
#include "recap.inc"

/* ---- artists ---- */

static int artist_open(const char *artist);
static int similar_row(void *ctx, int n, char **v, char **c) {
    (void)c;
    if (n >= 1 && v[0] && *v[0] && fy.similar_n < 8) tk_snprintf(fy.similar[fy.similar_n++], FAV_NAME, "%s", v[0]);
    return 0;
}
/* Artists who share the most songs' genres with artist, in the library. */
static void similar_find(const char *artist) {
    char sql[1024];
    unsigned at = 0;
    static const char a[] = "select songer from songtable where style in (select style from songtable where songer=";
    static const char b[] = " and ifnull(style,'')<>'') and songer<>";
    static const char c[] = " and ifnull(songer,'')<>'' and " MUSIC_WHERE " group by songer order by count(*) desc limit 8";
    fy.similar_n = 0;
    memcpy(sql, a, sizeof a - 1), at = sizeof a - 1;
    if (!scan_quote(sql, sizeof sql - 256, &at, artist)) return;
    memcpy(sql + at, b, sizeof b - 1), at += sizeof b - 1;
    if (!scan_quote(sql, sizeof sql - 200, &at, artist)) return;
    if (at + sizeof c >= sizeof sql) return;
    memcpy(sql + at, c, sizeof c);
    era_sql(sql, similar_row, 0);
}
static int artist_mix(void *ctx, void *event) {
    int best = -1;
    for (unsigned i = 0; i < fy.n; ++i)
        if (!strcasecmp(artist_of(i), fy.artist) && (best < 0 || fy.s[i].plays > fy.s[best].plays)) best = (int)i;
    if (best >= 0) mix_start(deque_at(fy.all, (unsigned)best), 0);
    return 0;
}
static int artist_all(void *ctx, void *event) {
    void *songs = songs_of_artist(fy.artist);
    if (songs && deque_size(songs) && !check_forbid_play_no_headset(0)) play_folder(songs, 0, 0xf001);
    if (songs) deque_destroy(songs);
    return 0;
}
static int artist_top(void *ctx, void *event) {
    unsigned rows[LIST_MAX], n = 0, *v = calloc(fy.n + 1, sizeof *v), *idx = calloc(fy.n + 1, sizeof *idx), m = 0;
    for (unsigned i = 0; v && idx && i < fy.n; ++i)
        if (!strcasecmp(artist_of(i), fy.artist)) v[i] = fy.s[i].plays * 8 + fy.s[i].hearts + 1, idx[m++] = i;
    sort_counts = v;
    if (idx && m) qsort(idx, m, sizeof *idx, by_value);
    for (unsigned k = 0; k < m && n < 25; ++k) rows[n++] = idx[k];
    list_show("Top Songs", rows, n, "classic_light_neo_card_mixes", "No Songs", "No songs by this artist in the library.", 1);
    free(v), free(idx);
    return 0;
}
static int artist_heart(void *ctx, void *event) {
    artist_like(fy.artist);
    artist_open(fy.artist);
    if (fy.artists_page) liked_fill(); /* Liked Artists under it, as it is now */
    return 0;
}
static int artist_similar(void *ctx, void *event) {
    unsigned k = (unsigned)(long)ctx - 4; /* the row's place */
    char name[FAV_NAME];
    if (k < fy.similar_n) tk_snprintf(name, sizeof name, "%s", fy.similar[k]), artist_open(name);
    return 0;
}
static int artist_closed(void *ctx, void *event) {
    fy.artist_page = 0;
    fy_release();
    return 0;
}
/* The artist's page (made again in place for another artist or a heart). From Favorites the
 * library is read first, as For You reads it. */
static int artist_open(const char *artist) {
    if (!fy.all && !fy_load()) {
        toast("Update Library First");
        return 0;
    }
    if (!fy.artist_page && !(fy.artist_page = page_open("foryou_artist_page", artist_closed, page_keyup))) {
        fy_release();
        return 0;
    }
    if (artist != fy.artist) tk_snprintf(fy.artist, sizeof fy.artist, "%s", artist);
    similar_find(fy.artist);
    int loved = fav_find(fy.artist) >= 0;
    void *view = page_list(fy.artist_page, fy.artist_page, 0, fy.artist, 4 + (int)fy.similar_n, 64);
    page_row_detail(view, 0, "Start Mix", "A mix based on this artist", artist_mix);
    page_row_detail(view, 1, "Play All", "All songs by this artist", artist_all);
    page_row_detail_into(view, 2, "Top Songs", "Your most played songs", artist_top);
    page_row_detail(view, 3, loved ? "Unlike Artist" : "Like Artist", loved ? "In Favorites" : "Add to Favorites", artist_heart);
    for (unsigned k = 0; k < fy.similar_n; ++k) /* a row's click gets its place: 4 + k */
        page_row_detail_into(view, 4 + (int)k, fy.similar[k], "Similar artist", artist_similar);
    return 0;
}
/* ---- Favorites' Liked Artists (library_lists.c favorites_menu), A to Z ---- */

static unsigned liked_order[FAV_MAX], liked_n;
static int by_fav_name(const void *a, const void *b) {
    return strcasecmp(fav.name[*(const unsigned char *)a], fav.name[*(const unsigned char *)b]);
}
static int artists_pick(void *ctx, void *event) {
    unsigned k = (unsigned)(long)ctx;
    char name[FAV_NAME];
    if (k < liked_n && fav.name[liked_order[k]][0]) {
        tk_snprintf(name, sizeof name, "%s", fav.name[liked_order[k]]);
        artist_open(name);
    }
    return 0;
}
static int artists_closed(void *ctx, void *event) {
    fy.artists_page = 0;
    fy_release();
    return 0;
}
static void liked_fill(void) {
    fav_load(0);
    unsigned char idx[FAV_MAX];
    liked_n = 0;
    for (int i = 0; i < FAV_MAX; ++i)
        if (fav.name[i][0]) idx[liked_n++] = (unsigned char)i;
    qsort(idx, liked_n, 1, by_fav_name);
    for (unsigned k = 0; k < liked_n; ++k) liked_order[k] = idx[k];
    void *view = page_list(fy.artists_page, fy.artists_page, 0, "Liked Artists", liked_n ? (int)liked_n : 1, 64);
    for (unsigned k = 0; k < liked_n; ++k)
        page_row_detail_into(view, (int)k, fav.name[liked_order[k]], "Mix, Play All, Top Songs", artists_pick);
    if (!liked_n) neo_empty(fy.artists_page, "card_forgot", "No Liked Artists Yet", "Hold an album, then select Like Artist.");
}
void empty_page(const char *title, const char *what, const char *how); /* core_more.c */
int liked_artists(void *ctx, void *event) {
    if (!liked_artist_count()) { /* Liked Albums' empty look */
        empty_page("Liked Artists", "No Liked Artists Yet", "Hold an album, then select Like Artist.");
        return 0;
    }
    if (fy.artists_page || !(fy.artists_page = page_open("foryou_artists_page", artists_closed, page_keyup)))
        return 0;
    liked_fill();
    return 0;
}

/* ---- the page ---- */

/* Q2 Core 1.6.0: one Daily Mixes row; inside, the mixes with a cover each; a
 * mix opens as its songs, and a song's Centre plays the mix from it. A mix is one of your top
 * three artists' most played songs (eight at most) and songs by the artists nearest to them in
 * genre, thirty in all, the same all day (shuffled by the day, with no clock by the plays). */
static unsigned mix_seed;
static unsigned mix_rand(unsigned n) {
    mix_seed ^= mix_seed << 13, mix_seed ^= mix_seed >> 17, mix_seed ^= mix_seed << 5;
    return n ? mix_seed % n : 0;
}
#define MIX_SONGS 30
static struct {
    void *page, *view, *item[TOP_ARTISTS], *rec[TOP_ARTISTS], *img[TOP_ARTISTS];
    unsigned n;
    unsigned rows[TOP_ARTISTS][MIX_SONGS], count[TOP_ARTISTS]; /* each mix's songs, worked out once a library read (fy_free) */
    unsigned asked, made;  /* the mixes whose 2x2 was asked for, a bit each, and mix_art_made then */
    unsigned art_of[TOP_ARTISTS]; /* the mix (daily_seed, its artist) art was last shown for: kept after the page */
    char art[TOP_ARTISTS][96];
} dm __attribute__((section(".scratch")));
static void daily_forget(void) { memset(dm.count, 0, sizeof dm.count); }
/* Mix k's shuffle: another each day. Never 0. */
static unsigned daily_seed(unsigned k) {
    unsigned s = ((fy.dated ? fy.now / DAY : fy.hn / 50) + 1) * 2654435761u + k * 977u;
    return s ? s : 1;
}
/* Mix k's songs, in the order they play, in dm.rows; how many. */
static unsigned daily_rows(unsigned k) {
    unsigned *rows = dm.rows[k], n = 0, m = 0;
    if (dm.count[k]) return dm.count[k];
    char seed[FAV_NAME];
    tk_snprintf(seed, sizeof seed, "%s", fy.top[k]);
    unsigned *v = calloc(fy.n + 1, sizeof *v), *idx = calloc(fy.n + 1, sizeof *idx);
    if (!v || !idx) {
        free(v), free(idx);
        return 0;
    }
    mix_seed = daily_seed(k);
    for (unsigned i = 0; i < fy.n; ++i)
        if (fy.s[i].hearts != 1 && !strcasecmp(artist_of(i), seed)) v[i] = fy.s[i].plays * 8 + fy.s[i].hearts + 1, idx[m++] = i;
    sort_counts = v;
    if (m) qsort(idx, m, sizeof *idx, by_value);
    for (unsigned j = 0; j < m && n < 8; ++j) rows[n++] = idx[j];
    similar_find(seed);
    m = 0;
    for (unsigned i = 0; i < fy.n; ++i) { /* the near artists' songs */
        if (fy.s[i].hearts == 1) continue;
        const char *a = artist_of(i);
        for (unsigned s = 0; s < fy.similar_n; ++s)
            if (!strcasecmp(a, fy.similar[s])) {
                idx[m++] = i;
                break;
            }
    }
    for (unsigned i = m; i > 1; --i) {
        unsigned j = mix_rand(i), t = idx[i - 1];
        idx[i - 1] = idx[j], idx[j] = t;
    }
    for (unsigned j = 0; j < m && n < MIX_SONGS; ++j) rows[n++] = idx[j];
    for (unsigned i = n; i > 2; --i) { /* mixed, the artist's most played song still first */
        unsigned j = 1 + mix_rand(i - 1), t = rows[i - 1];
        rows[i - 1] = rows[j], rows[j] = t;
    }
    free(v), free(idx);
    return dm.count[k] = n;
}
static int daily(void *ctx, void *event) {
    unsigned k = (unsigned)(long)ctx;
    char title[24];
    if (k >= fy.top_n || k >= TOP_ARTISTS) return 0;
    unsigned n = daily_rows(k);
    tk_snprintf(title, sizeof title, "Daily Mix %u", k + 1);
    list_show_rows(title, dm.rows[k], n, "classic_light_neo_card_mixes", "This Mix Is Empty", "Play more songs by this artist.", 0, 1);
    return 0;
}
/* A mix's row shows four of its albums' covers, as a playlist's does (playlist_art.c mix_art makes them on its worker):
 * its artist's cover until then, and where nothing can be made. */
static unsigned daily_art_of(unsigned k) { return fnv(daily_seed(k), (const unsigned char *)fy.top[k]) | 1; }
static int daily_picture(unsigned k) {
    if (!dm.img[k] || dm.art_of[k] != daily_art_of(k) || file_size(dm.art[k] + 7) <= 0) return 0; /* 7: file:// */
    if (tk_strcmp(widget_get_prop_str(dm.img[k], "image", ""), dm.art[k])) image_base_set_image(dm.img[k], dm.art[k]);
    widget_set_prop_int(dm.img[k], "_own", 1); /* rows_thumbs leaves it */
    return 1;
}
/* One mix a pass, once the page has arrived and stands still: its songs take a query (similar_find). */
static void daily_art(void) {
    void *recs[MIX_SONGS], *wm = window_manager();
    char url[sizeof dm.art[0]];
    if (dm.made != mix_art_made) dm.made = mix_art_made, dm.asked = 0;
    if (dm.asked + 1 == 1u << dm.n || window_manager_is_animating(wm) || neo_gliding() || pointer_down()) return;
    unsigned k = 0;
    while (dm.asked >> k & 1) ++k;
    dm.asked |= 1u << k;
    unsigned n = daily_rows(k);
    for (unsigned i = 0; i < n; ++i) recs[i] = deque_at(fy.all, dm.rows[k][i]);
    if (!n || !mix_art((int)k, recs, n, url, sizeof url)) return;
    memcpy(dm.art[k], url, sizeof url);
    dm.art_of[k] = daily_art_of(k);
    daily_picture(k);
}
void foryou_poll(void) { /* each UI pass: the rows' pictures as the worker makes them */
    static unsigned made, seen;
    foryou_thumb_poll();
    if (!dm.page || !dm.view || !dm.n || !g_backlight_status || window_manager_get_top_window(window_manager()) != dm.page) return;
    rows_thumbs(dm.view, dm.item, dm.rec, dm.n, &seen, &made);
    daily_art();
}
static int daily_closed(void *ctx, void *event) {
    dm.page = dm.view = 0, dm.n = 0;
    memset(dm.img, 0, sizeof dm.img);
    return 0;
}
static int daily_menu(void *ctx, void *event) {
    unsigned mixes = fy.top_n < TOP_ARTISTS ? fy.top_n : TOP_ARTISTS;
    if (!mixes) {
        fy_empty("Daily Mixes", "classic_light_neo_card_mixes", "No Daily Mixes Yet", "Play music to create a mix.");
        return 0;
    }
    if (dm.page || !(dm.page = page_open("core_page", daily_closed, page_keyup))) return 0;
    void *view = dm.view = page_list(dm.page, dm.page, 0, "Daily Mixes", (int)mixes, 64);
    char name[24], detail[FAV_NAME + 16];
    dm.n = dm.asked = 0, dm.made = mix_art_made;
    for (unsigned k = 0; k < mixes; ++k) {
        void *r = deque_at(fy.all, fy.daily[k]);
        tk_snprintf(name, sizeof name, "Daily Mix %u", k + 1);
        tk_snprintf(detail, sizeof detail, "%s and more", fy.top[k]);
        void *item = page_row_detail_into(view, (int)k, name, detail, daily); /* its place is its mix */
        dm.img[k] = row_cover(item, r, page_h(64), 0);
        widget_set_prop_int(dm.img[k], "_song", 0); /* the mix's picture, not that song's: no bars as it plays */
        dm.item[dm.n] = item, dm.rec[dm.n++] = r;
        daily_picture(k); /* today's, seen before: there at once */
    }
    return 0;
}
static int page_closed_fy(void *ctx, void *event) {
    fy.page = 0;
    fy_release();
    return 0;
}
int foryou_menu(void *ctx, void *event) {
    if (fy.page) return 0;
    if (!fy_load()) {
        toast("Update Library First");
        return 0;
    }
    if (!(fy.page = page_open("foryou_page", page_closed_fy, page_keyup))) return 0;
    void *view = page_list(fy.page, fy.page, 0, "For You", 5, 64);
    int row = 0;
    row_tile(page_row_detail_into(view, row++, "Daily Mixes", "Based on your top artists", daily_menu),
             "classic_light_neo_card_mixes");
    row_tile(page_row_detail_into(view, row++, "On Repeat", "Most played in the last 30 days", on_repeat),
             "classic_light_neo_card_repeat");
    row_tile(page_row_detail_into(view, row++, "Forgotten Favorites", "Liked songs not played lately", forgotten),
             "classic_light_neo_card_forgot");
    row_tile(page_row_detail_into(view, row++, "Discover", "Songs you haven't played yet", discover),
             "classic_light_neo_card_discover");
    /* Liked Artists is Favorites' (1.4.5) */
    row_tile(page_row_detail_into(view, row++, "Recap", "Your listening summary", recap), "classic_light_neo_card_recap");
    return 0;
}
