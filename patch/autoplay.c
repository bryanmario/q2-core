/* Autoplay (Q2 Core 1.4.3, changed in 1.4.4 and 1.4.5): with
 * Playback's Autoplay on (off by default), a queue that would end keeps playing. Off, nothing is
 * ever added: what ends, ends, and Repeat All repeats as stock's does.
 *  - A mix that ran out, or a shuffle: similar songs (a mix from the last song, mix.c).
 *  - One album, or one artist's albums: the artist's next album by year not yet queued. After the
 *    artist's last, it ends, unless Continue Into Library is on too (off by default): then the
 *    next album in the library (the Albums list's order) by another artist, wrapping to the first.
 *  - Anything else (a playlist, a list, Search's results, a folder): it ends, as before.
 * When the last song has played AP_SETTLE_MS (past a song change's Bluetooth gap), its next songs
 * are put after it, as Play Next does (playback_queue_insert), so the player never reaches its end.
 * Light: a look every half second while playing; the database is read once a queue's end.
 * Next at such an end (Q2 Core 2.0.1) goes on at once, and always to an album: after the artist's last one to the
 * library's next, whatever Continue Into Library says, which is about what follows by itself. It stopped, or played an
 * album of one song again and again. */
#include "navigation.h"
#include "playback.h"

#define AP_SETTLE_MS 1500u
#define AP_SCAN 3000u    /* the queue's rows looked at to tell an album or an artist */
#define AP_ALBUMS 300u   /* an artist's albums read */
#define SQL_MAX 2048u
#define AP_TRIES 24u     /* albums already queued passed over, then one again */

int mix_owns_queue(void); /* mix.c: the queue is a mix's (none loaded since) */
void mix_start(void *r, int playing);
int mix_active(void);
int mix_planning(void);

static struct {
    unsigned checked, key, at, done_key, done_loads, done_set;
    unsigned grown; /* 1 + playback_loads of the queue it added an album to */
    int want, going; /* Next at the end waits for the poll; the poll's own Next */
} ap __attribute__((section(".scratch")));

static const char *tag_of(void *r, int off) {
    const char *s = r ? P(r, off) : (const char *)0;
    return s ? s : "";
}
/* the row's artist: its album artist when it has one */
static const char *artist_of(void *r) {
    const char *a = tag_of(r, REC_ALBUM_ARTIST);
    return *a ? a : tag_of(r, REC_ARTIST);
}

typedef struct {
    unsigned id[AP_ALBUMS];
    char *label[AP_ALBUMS];
    unsigned n;
} albums_t;
static int ap_album_row(void *ctx, int n, char **v, char **c) {
    albums_t *a = ctx;
    (void)c;
    if (n < 2 || !v[0] || a->n == AP_ALBUMS) return 0;
    a->id[a->n] = (unsigned)atoi(v[0]);
    a->label[a->n] = strdup(v[1] ? v[1] : "");
    if (a->label[a->n]) ++a->n;
    return 0;
}
/* sql's parts with each %s a quoted string, into buf; 0 when it doesn't fit */
static int build(char *buf, const char *const *part, const char *const *quoted, unsigned n) {
    unsigned at = 0;
    for (unsigned i = 0; i < n; ++i) {
        unsigned len = (unsigned)strlen(part[i]);
        if (at + len + 1 >= SQL_MAX) return 0;
        memcpy(buf + at, part[i], len), at += len;
        if (quoted[i] && !scan_quote(buf, SQL_MAX - 8, &at, quoted[i])) return 0;
    }
    buf[at] = 0;
    return 1;
}

/* 1 when one of the queue's first AP_SCAN rows is of album */
static int queued(void *qu, unsigned n, const char *album) {
    for (unsigned i = 0; i < n && i < AP_SCAN; ++i)
        if (!strcasecmp(tag_of(deque_at(qu, i), REC_ALBUM), album)) return 1;
    return 0;
}
/* The artist's first album after album, by year, that the queue (n rows) doesn't hold: the first
 * song id of it, else 0. So album 1, then 2 (both queued now), then 3. */
static unsigned artist_next(const char *artist, const char *album, void *qu, unsigned n) {
    char sql[SQL_MAX];
    const char *part[] = { "select min(id),album from songtable where (songer=", " or albumsonger=",
                           ") and album<>'' and " MUSIC_WHERE
                           " group by album order by min(year),album collate nocase" };
    const char *q[] = { artist, artist, 0 };
    albums_t *a = calloc(1, sizeof *a);
    unsigned next = 0;
    if (a && build(sql, part, q, 3) && era_sql(sql, ap_album_row, a))
        for (unsigned i = 0; i + 1 < a->n && !next; ++i)
            if (!strcasecmp(a->label[i], album))
                for (unsigned j = i + 1; j < a->n && !next; ++j)
                    if (!queued(qu, n, a->label[j])) next = a->id[j];
    for (unsigned i = 0; a && i < a->n; ++i) free(a->label[i]);
    free(a);
    return next;
}
/* The library's album after album (the Albums list's order), not by artist (when given) and not queued yet; the first
 * album when none follows. */
typedef struct {
    unsigned id;
    char album[256];
} found_t;
static int ap_found(void *ctx, int n, char **v, char **c) {
    found_t *f = ctx;
    (void)c;
    if (n < 2 || !v[0] || f->id) return 0;
    f->id = (unsigned)atoi(v[0]);
    tk_snprintf(f->album, sizeof f->album, "%s", v[1] ? v[1] : "");
    return 0;
}
static unsigned library_next(const char *album, const char *artist, void *qu, unsigned n) {
    char sql[SQL_MAX];
    found_t f = { 0, "" };
    const char *part[] = { "select id,album from songtable where album collate nocase>", " and album<>''",
                           artist ? " and songer<>" : "", artist ? " and ifnull(albumsonger,'')<>" : "",
                           " and " MUSIC_WHERE " order by album collate nocase,cd_num,track limit 1" };
    for (unsigned tries = 0; tries < AP_TRIES; ++tries) {
        const char *q[] = { tries ? f.album : album, 0, artist, artist, 0 };
        int built = build(sql, part, q, 5);
        f.id = 0;
        if (built) era_sql(sql, ap_found, &f);
        if (!f.id) /* past the last: from the top */
            era_sql("select id,album from songtable where album<>'' and " MUSIC_WHERE
                    " order by album collate nocase,cd_num,track limit 1",
                    ap_found, &f);
        if (!f.id || !queued(qu, n, f.album)) break;
    }
    return f.id;
}

/* What follows the queue q (n rows, r the playing last one) when it is one album or one artist's:
 * a song id of the album to add, else 0. */
static unsigned next_album(void *q, unsigned n, void *r, int library) {
    const char *album = tag_of(r, REC_ALBUM), *artist = artist_of(r);
    int one_album = *album != 0, one_artist = *artist != 0;
    for (unsigned i = 0; i < n && i < AP_SCAN && (one_album || one_artist); ++i) {
        void *t = deque_at(q, i);
        if (one_album && strcasecmp(tag_of(t, REC_ALBUM), album)) one_album = 0;
        if (one_artist && strcasecmp(artist_of(t), artist) && strcasecmp(tag_of(t, REC_ARTIST), artist))
            one_artist = 0;
    }
    if (n > AP_SCAN) one_album = one_artist = 0; /* too long to be one album: a list */
    /* one it added to is judged by its last album: another artist's in it had made it a list, and the next one was
     * never added (Q2 Core 2.0.1) */
    if (!one_album && !one_artist && ap.grown != playback_loads + 1) return 0;
    /* the artist's next album, oldest to newest; after their last, other artists only with
     * Continue Into Library on (1.4.5) */
    unsigned id = *artist ? artist_next(artist, album, q, n) : 0;
    return id ? id : library ? library_next(album, *artist ? artist : 0, q, n) : 0;
}

/* The album with song id after the playing (last) song; 1 when songs went in. */
static int add_album(unsigned id) {
    void *q = P(mcl_pdeqplaylist, 0), *one = id ? songs_by_id(&id, 1) : (void *)0;
    void *tracks = one && deque_size(one) ? coverflow_album_tracks(deque_at(one, 0)) : (void *)0;
    int some = q && tracks && deque_size(tracks);
    if (some) playback_queue_insert(q, tracks, 1), ap.grown = playback_loads + 1;
    if (tracks) deque_destroy(tracks);
    if (one) deque_destroy(one);
    return some;
}

/* The playing row when it is a library queue's; q the queue, n its rows. */
static void *own_queue(void **q, unsigned *n) {
    unsigned at;
    void *r = queue_now(&at, n);
    *q = P(mcl_pdeqplaylist, 0);
    return *q && ((unsigned)MCL(MCL_TYPE) & 0xf000) == 0xf000 && airplayGetFlag() != 2 ? r : (void *)0;
}
/* A pressed Next would stop, wrap or play the same song again: nothing new follows in the queue's n rows. */
static int at_end(unsigned n) {
    unsigned at = (unsigned)MCL(MCL_POS);
    if (!playback_advanced()) return MCL(MCL_MODE) == 2 ? n < 2 : at + 1 >= n;
    int next = playback_successor(0);
    return next < 0 || next == (int)at;
}
/* Next, from playback.c, maybe off the UI thread: 1 when nothing follows and the poll takes it from here. */
int autoplay_ask(void) {
    void *q;
    unsigned n;
    if (ap.going || !autoplay_on() || !own_queue(&q, &n)) return 0;
    if (ap.want) return 1; /* pressed again meanwhile: once */
    return ap.want = at_end(n);
}
static void autoplay_next(void) {
    void *q, *r;
    unsigned n;
    if (mix_planning()) return; /* its songs come in a moment: then */
    ap.want = 0;
    if (!(r = own_queue(&q, &n))) return;
    if (at_end(n)) { /* still the end: no mix came */
        unsigned id = next_album(q, deque_size(q), r, 1);
        if (id) add_album(id);
    }
    ap.going = 1;
    player_next_music(); /* with nothing to add, as ever */
    ap.going = 0;
}

/* From system.c's poll, after mix_poll. */
void autoplay_poll(void) {
    if (ap.want) {
        autoplay_next();
        return;
    }
    unsigned now = (unsigned)time_now_ms(), at, n, ahead;
    if (now - ap.checked < 500) return;
    ap.checked = now;
    if (!autoplay_on()) return; /* 1.4.5: off is off */
    void *r = queue_now(&at, &n), *q = P(mcl_pdeqplaylist, 0);
    unsigned type = (unsigned)MCL(MCL_TYPE);
    if (!r || !q || (type & 0xf000) != 0xf000 || airplayGetFlag() == 2 || mclGetPlayStatus() != 2) return;
    unsigned key = listen_key(r);
    if (key != ap.key) ap.key = key, ap.at = now;
    /* once a queue and song: the same single played again is a new queue, and a switch turned since asks anew */
    unsigned set = 1 + (unsigned)autoplay_lib_on();
    if ((key == ap.done_key && playback_loads == ap.done_loads && set == ap.done_set) || now - ap.at < AP_SETTLE_MS)
        return;
    /* the queue's last song: List Play's, or Repeat All's (an album moves on rather than
     * loop), or an advanced order's end; Repeat One and stock's random Shuffle never end */
    int mode = MCL(MCL_MODE);
    if (playback_advanced() ? playback_ahead(&ahead, 1) != 0
                            : (mode != 0 && mode != 3) || playback_ahead(&ahead, 1) != 0)
        return;
    if (mix_active()) return; /* the mix puts its own next songs */
    ap.done_key = key, ap.done_loads = playback_loads, ap.done_set = set;
    if (mix_owns_queue() || playback_option(0)) { /* a mix that ran out, or a shuffle: similar songs */
        mix_start(r, 1);
        return;
    }
    unsigned id = next_album(q, deque_size(q), r, autoplay_lib_on());
    if (id) add_album(id);
}
