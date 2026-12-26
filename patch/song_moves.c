/* Songs that moved keep what the Q2 knows of them (Q2 Core 1.9.0). Play counts, 1 to 4 ratings and the listening history
 * (Recap, On Repeat, Daily Mixes) are kept by listen_key, a hash of the song's path, so a song put in another folder
 * started over. MOVES_FILE holds every library song's key with a hash of its tags and of its file name, as the last scan
 * left them. Once a scan ends, the keys that went are matched with those that came: one song gone and one come with the
 * same title, artist, album and track, or several that their file names tell apart, and what was kept under the old key
 * goes to the new. Two that fit alike are not guessed between. The songs still gone stay in the file, so one that comes
 * back at the next scan, or after Reset Library, finds its own.
 *
 * moves_read runs on playlist_repair.c's worker, with its connection; moves_apply on the UI thread, whose tables they
 * are. ponytail: a song both moved and tagged anew is a new one; the durations cache reads a moved song again. */
#include "navigation.h"

#define MOVES_FILE "/mnt/data/q2-songs"
#define MOVES_MAGIC 0x31564d51u
#define HISTORY_FILE "/mnt/data/q2-history" /* foryou.c's: when, listen_key */
#define GONE_MAX 16384
#define PAGE 512
typedef struct {
    unsigned key, tag, leaf;
} song_t;
static struct {
    song_t *now;
    unsigned n, cap, last, rows;
    unsigned *from, *to, pairs; /* from sorted; the worker's until it is done */
} mv __attribute__((section(".scratch")));
int rp_cancelled(void); /* playlist_repair.c */
unsigned key_of(const char *path, int cue);

int moves_known(void) { return !access(MOVES_FILE, 0); }

static unsigned low(unsigned h, const char *s) {
    for (; s && *s; ++s) {
        unsigned char c = (unsigned char)(*s >= 'A' && *s <= 'Z' ? *s + 32 : *s);
        h = hash_bytes(h, &c, 1);
    }
    return hash_bytes(h, (const unsigned char *)"\x1f", 1);
}
/* id, fileurl, time, name, songer, album, track */
static int row(void *ctx, int n, char **v, char **c) {
    (void)ctx, (void)c;
    if (rp_cancelled()) return 1;
    ++mv.rows;
    if (n < 7 || !v[0]) return 0;
    mv.last = (unsigned)atoi(v[0]);
    if (!v[1] || !*v[1]) return 0;
    if (mv.n == mv.cap) {
        unsigned cap = mv.cap ? mv.cap * 2 : 2048;
        song_t *more = realloc(mv.now, cap * sizeof *more);
        if (!more) return 1;
        mv.now = more, mv.cap = cap;
    }
    const char *leaf = strrchr(v[1], '/');
    song_t *s = mv.now + mv.n++;
    s->key = key_of(v[1], v[2] ? atoi(v[2]) : 0);
    s->leaf = low(FNV_SEED, leaf ? leaf + 1 : v[1]);
    /* a song with neither artist nor album is known by its file name */
    int bare = !(v[4] && *v[4]) && !(v[5] && *v[5]);
    s->tag = bare ? s->leaf : low(low(low(low(low(FNV_SEED, v[3]), v[4]), v[5]), v[6]), v[2]);
    return 0;
}
static int by_key(const void *a, const void *b) {
    unsigned x = ((const song_t *)a)->key, y = ((const song_t *)b)->key;
    return x < y ? -1 : x > y;
}
static int by_tag(const void *a, const void *b) {
    const song_t *x = a, *y = b;
    return x->tag != y->tag ? (x->tag < y->tag ? -1 : 1) : x->leaf != y->leaf ? (x->leaf < y->leaf ? -1 : 1) : by_key(a, b);
}
/* Of a that b lacks, both by key, to the front of a: how many. */
static unsigned only(song_t *out, const song_t *a, unsigned na, const song_t *b, unsigned nb) {
    unsigned n = 0, j = 0;
    for (unsigned i = 0; i < na; ++i) {
        while (j < nb && b[j].key < a[i].key) ++j;
        if (j == nb || b[j].key != a[i].key) out[n++] = a[i];
    }
    return n;
}
static int pair_cmp(const void *a, const void *b) {
    unsigned x = *(const unsigned *)a, y = *(const unsigned *)b;
    return x < y ? -1 : x > y;
}
/* gone and come by tag, then file name: their pairs, [2] each, into p; a paired gone's key is made 0. */
static unsigned match(song_t *gone, unsigned ng, const song_t *come, unsigned nc, unsigned *p) {
    unsigned n = 0, c = 0;
    for (unsigned g = 0; g < ng;) {
        unsigned ge = g + 1, ce;
        while (ge < ng && gone[ge].tag == gone[g].tag) ++ge;
        while (c < nc && come[c].tag < gone[g].tag) ++c;
        for (ce = c; ce < nc && come[ce].tag == gone[g].tag;) ++ce;
        if (ge - g == 1 && ce - c == 1) {
            p[2 * n] = gone[g].key, p[2 * n + 1] = come[c].key, ++n, gone[g].key = 0;
        } else
            for (unsigned i = g; i < ge && ce > c; ++i) { /* by a file name only one of each has */
                unsigned of_gone = 0, of_come = 0, at = 0;
                for (unsigned k = g; k < ge; ++k) of_gone += gone[k].leaf == gone[i].leaf;
                for (unsigned k = c; k < ce; ++k)
                    if (come[k].leaf == gone[i].leaf) ++of_come, at = k;
                if (of_gone == 1 && of_come == 1) p[2 * n] = gone[i].key, p[2 * n + 1] = come[at].key, ++n, gone[i].key = 0;
            }
        g = ge, c = ce;
    }
    return n;
}

void moves_read(void *db) {
    char sql[160];
    free(mv.from), mv.from = mv.to = 0, mv.pairs = 0; /* a pass's not taken: the file still has them */
    mv.n = mv.cap = mv.last = 0, mv.now = 0;
    do {
        mv.rows = 0;
        tk_snprintf(sql, sizeof sql, "select id,fileurl,time,name,songer,album,track from songtable where id>%u order by id limit %d",
                    mv.last, PAGE);
        if (rp_cancelled() || sqlite3_exec(db, sql, row, 0, 0)) goto out;
    } while (mv.rows == PAGE);
    if (!mv.n) goto out; /* no library: what was known waits for one */
    qsort(mv.now, mv.n, sizeof *mv.now, by_key);
    unsigned size = 0, *old = read_all(MOVES_FILE, 16 << 20, &size), was = 0;
    if (old && size >= 8 && old[0] == MOVES_MAGIC && size == 8 + old[1] * sizeof(song_t)) was = old[1];
    song_t *had = was ? (song_t *)(old + 2) : (song_t *)0, *gone = calloc(was + 1, sizeof *gone), *come = calloc(mv.n + 1, sizeof *come);
    unsigned *pairs = calloc(2 * was + 2, sizeof *pairs), ng = 0, nc, np = 0;
    if (gone && come && pairs && was) {
        qsort(had, was, sizeof *had, by_key);
        ng = only(gone, had, was, mv.now, mv.n), nc = only(come, mv.now, mv.n, had, was);
        qsort(gone, ng, sizeof *gone, by_tag), qsort(come, nc, sizeof *come, by_tag);
        np = match(gone, ng, come, nc, pairs);
        qsort(pairs, np, 2 * sizeof *pairs, pair_cmp);
    }
    /* the library, then the songs still gone */
    unsigned keep = 0;
    for (unsigned i = 0; gone && i < ng; ++i)
        if (gone[i].key && keep < GONE_MAX) gone[keep++] = gone[i];
    unsigned *out = calloc(1, 8 + (mv.n + keep) * sizeof(song_t));
    if (gone && come && pairs && out && !rp_cancelled()) {
        out[0] = MOVES_MAGIC, out[1] = mv.n + keep;
        memcpy(out + 2, mv.now, mv.n * sizeof(song_t));
        if (keep) memcpy(out + 2 + 3 * mv.n, gone, keep * sizeof(song_t));
        size = 8 + out[1] * sizeof(song_t);
        /* ponytail: a power cut between this and moves_apply (250 ms) leaves the moved songs' counts under the old key */
        if (blob_io(MOVES_FILE, MOVES_FILE ".tmp", out, size, 1) && np) {
            mv.from = calloc(2 * np, sizeof *mv.from);
            if (mv.from) {
                mv.to = mv.from + np;
                for (unsigned i = 0; i < np; ++i) mv.from[i] = pairs[2 * i], mv.to[i] = pairs[2 * i + 1];
                mv.pairs = np;
            }
        }
    }
    free(old), free(gone), free(come), free(pairs), free(out);
out:
    free(mv.now), mv.now = 0;
}

/* The key a song has now, key itself when it did not move; bits below mask are not compared, and kept. */
static unsigned moved(unsigned key, unsigned mask) {
    unsigned lo = 0, hi = mv.pairs;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if ((mv.from[mid] | mask) < (key | mask)) lo = mid + 1; else hi = mid;
    }
    return lo < mv.pairs && (mv.from[lo] | mask) == (key | mask) ? (mv.to[lo] & ~mask) | (key & mask) : key;
}
void moves_apply(void) {
    if (!mv.pairs) return;
    int some = 0;
    if (plays_load(0)) {
        for (int i = 0; i < PLAYS_SLOTS; ++i) {
            unsigned key = st.plays[i].key ? moved(st.plays[i].key, 0) : 0;
            if (key == st.plays[i].key) continue;
            some = 1;
            for (int j = 0; j < PLAYS_SLOTS; ++j)
                if (st.plays[j].key == key) { /* played at its new place already */
                    st.plays[i].n += st.plays[j].n;
                    st.plays[j].key = 0, st.plays[j].n = 0;
                }
            st.plays[i].key = key;
        }
        if (some) plays_moved();
    }
    ratings_moved(moved);
    unsigned size = 0, *all = read_all(HISTORY_FILE, 256 << 10, &size);
    some = 0;
    for (unsigned i = 0; all && i < size / 8; ++i) {
        unsigned key = moved(all[2 * i + 1], 0);
        some |= key != all[2 * i + 1];
        all[2 * i + 1] = key;
    }
    if (some) blob_io(HISTORY_FILE, HISTORY_FILE ".tmp", all, size / 8 * 8, 1);
    free(all);
    free(mv.from), mv.from = mv.to = 0, mv.pairs = 0;
}
