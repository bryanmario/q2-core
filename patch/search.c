/* Q2 Core 1.1's Search: one results list over Search, as the design draws it,
 * from a word index of the library, built to cost the Q2 (128 MB, two small cores) almost nothing.
 *
 * The index (IDX): every word of each song's title, artist, album artist, album and genre, folded
 * (lowercase, accents dropped, '&' read as "and", apostrophes kept inside a word), once each in a
 * sorted list, each with the songs it is in and in which field. Made on a thread of its own after
 * a library scan (search_index_stale) or, missing or older than the library, at the first search;
 * kept on the card's data partition, so a boot doesn't make it again; read whole while a search's
 * results are made and freed when Search closes. About 2 MB for 20,000 songs.
 *
 * A search (on Done: stock's search runs and search_words has its words): each word looked up as
 * the start of indexed words (binary search, then a run of the sorted list), every word must
 * match, in any order; a word that starts none, 4 letters or more, may be one or two letters off
 * (a bounded edit distance against the list's words alone). Ranked: a whole word over its start
 * over a near miss, the artist and the title over the album over the genre. The results: the
 * artists and albums the best songs are by and on, when their names hold every word; the songs,
 * best first; Settings' pages whose words hold them (navigation.c's table). */
#include "navigation.h"
#include "neo.h"

#define IDX "/mnt/data/q2-search.idx"
#define IDX_TMP "/mnt/data/q2-search.tmp"
#define IDX_MAGIC 0x33585351u /* "QSX3" */
#define WORD_MAX 32
#define WORDS 6
/* Q2 Core 1.3.7 (the songs first, then the albums; results that are in the
 * library must show): the best HEAD_SONGS songs, then the albums and artists found, then the rest
 * of the songs, TOP_SONGS in all (40 before, which cut a common word's songs off). A word now
 * matches inside a word too, a name punctuation splits ("AC/DC", "P!nk") also as one word, the
 * file's name is indexed, and letters past Latin-1 fold to plain ones.
 * 1.4.6 (what sounds like the typed words shows too): near misses and
 * sound-alikes for every word, always, under the true matches; rare words count more; hearts and
 * plays lift a song up to a fifth; an artist or album whose whole name was typed leads; under 5
 * songs with every word, the songs with all but one follow. */
#define TOP_SONGS 150
#define HEAD_SONGS 10
#define TOP_ALBUMS 6
#define TOP_ARTISTS 3
#define TOP_SETTINGS 3
#define FIELD_WORDS 32 /* of one tag */
#define FEW_SONGS 5    /* under this many, near misses and sound-alikes are let in for every word */
#define ROWS (TOP_ALBUMS + TOP_ARTISTS + TOP_SONGS + TOP_SETTINGS)
#define STAMP_SQL                                                                                  \
    "select count(*)*7919+ifnull(max(id),0)+ifnull(sum(time_create)%100003,0) from songtable "    \
    "where " MUSIC_WHERE
enum { F_TITLE, F_ARTIST, F_ALBUM, F_GENRE };
enum { R_ARTIST, R_ALBUM, R_SONG, R_SETTING };
static const unsigned char weight[4] = { 3, 3, 2, 1 };

typedef struct {
    unsigned magic, songs, terms, posts, blob, stamp;
} head_t;
typedef struct {
    unsigned str, first, n; /* the word's offset in the blob; its postings, song << 2 | field */
} term_t;

int era_sql(const char *sql, int (*row)(void *, int, char **, char **), void *ctx); /* library_lists.c */
int library_count(const char *sql);
void play_folder(void *dq, int idx, int cls);
int coverflow_goto_album(void *r), coverflow_goto_cover(void *r);
int coverflow_artist(void *albums), coverflow_split(void *list);
void *songs_of_artist(const char *artist); /* library_lists.c */
const char *track_name(char *buf, unsigned size, void *t);
void toast_ms(const char *text, int ms); /* navigation.c */
void ringnav_light(void *list, int index);
int row_selected(void *w);
#define RES_STRIP 50 /* the field's part of the page, over the rows */
#define SEARCH_BACK_MS 1500 /* after Return from the results: Search's refocus undone this long */
#define SEARCH_BACK_REST 400 /* ... and the search its field's blur runs, ignored this long after */
int search_key(unsigned key); /* navigation.c: the keyboard closed, its field kept */
void search_field_click(void); /* navigation.c: stock's click on Search's field row */

static struct {
    volatile int building; /* the thread runs */
    volatile int built;    /* it has finished since the last look (1 made, -1 failed) */
    int again;             /* the library changed while it ran */
    volatile int dirty;    /* tags were refreshed in place: made again when Search next opens */
    int failed;            /* the last make failed: searches use what there is, without waiting */
    char *file;            /* the index, read whole */
    head_t *h;
    unsigned *ids, *posts;
    term_t *terms;
    char *blob;
    void *win, *page, *view, *songs;
    void *strip;        /* the results' field strip (search_res_paint) */
    void *item[ROWS];   /* the rows, for the selected song's play mark */
    void *rec[ROWS];    /* each row's song (in songs), for its picture (search_thumb_poll); 0 none */
    unsigned seen_gen, waiting, n;
    unsigned back_at; /* the results left by Return: Search's refocus and its search ignored a while */
    int to_field;     /* left by the strip's tap instead: the keyboard is wanted */
    int back_done;    /* back_at's second part: the field let go, its last search ignored */
    unsigned told;    /* Searching is up since then; painted: it has been drawn */
    int painted;
    unsigned char kind[ROWS];
    short ref[ROWS];
    char name[TOP_ARTISTS][96];
    char query[96];     /* the words, in the strip's field */
} sx __attribute__((section(".scratch")));

/* ---- words ---- */

/* Latin-1's letters from U+00C0, as plain ones (0: not a letter) */
static const char latin1[64] = "aaaaaaaceeeeiiiidnooooo\0ouuuuyts"
                               "aaaaaaaceeeeiiiidnooooo\0ouuuuyty";
/* Latin Extended-A's, U+0100 to U+017F, the same way */
static const char latin_a[129] = "aaaaaa" "cccccccc" "dddd" "eeeeeeeeee" "gggggggg" "hhhh"
                                 "iiiiiiiiii" "ii" "jj" "kkk" "llllllllll" "nnnnnnnnn" "oooooo" "oo"
                                 "rrrrrr" "ssssssss" "tttttt" "uuuuuuuuuuuu" "ww" "yyy" "zzzzzz" "s";
/* The character at *pp (not the end), *pp stepped past it: 1 a letter, folded into *out; 0 one that
 * parts words; 2 one that is nothing (an apostrophe, straight or curly: "don't" is one word; an
 * accent on its own). Signs past ASCII (a no-break space, inverted marks, curly quotes, long
 * dashes) part words as ASCII's do; other scripts' bytes are letters as they are. */
static int fold(const unsigned char **pp, char *out) {
    const unsigned char *p = *pp;
    unsigned c = *p;
    int kind = 0, used = 1;
    if (c >= 'A' && c <= 'Z')
        *out = (char)(c + 32), kind = 1;
    else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
        *out = (char)c, kind = 1;
    else if (c == '\'' || c == '`')
        kind = 2;
    else if (c < 0x80)
        kind = 0;
    else if (c == 0xc2 && p[1] >= 0x80)
        used = 2;
    else if (c == 0xc3 && p[1] >= 0x80 && p[1] <= 0xbf)
        used = 2, *out = latin1[p[1] - 0x80], kind = *out ? 1 : 0;
    else if ((c == 0xc4 || c == 0xc5) && p[1] >= 0x80 && p[1] <= 0xbf)
        used = 2, *out = latin_a[(c & 1) << 6 | (p[1] & 0x3f)], kind = 1;
    else if ((c == 0xcc && p[1] >= 0x80) || (c == 0xcd && p[1] >= 0x80 && p[1] <= 0xaf))
        used = 2, kind = 2; /* U+0300 to U+036F */
    else if (c == 0xe2 && p[1] == 0x80 && p[2] >= 0x80)
        used = 3, kind = p[2] == 0x98 || p[2] == 0x99 ? 2 : 0; /* U+2000 to U+203F */
    else
        *out = (char)c, kind = 1;
    *pp = p + used;
    return kind;
}
/* s's words, folded, into w (at most max, each under WORD_MAX); their count. */
static int words(const char *s, char w[][WORD_MAX], int max) {
    int n = 0, len = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (n < max) {
        unsigned c = *p;
        char out = 0;
        int kind = c ? fold(&p, &out) : 0;
        if (kind == 2) continue;
        if (kind == 1) {
            if (len < WORD_MAX - 1) w[n][len++] = out;
            continue;
        }
        if (len) w[n][len] = 0, ++n;
        len = 0;
        if (c == '&' && n < max) tk_snprintf(w[n++], WORD_MAX, "and");
        if (!c) break;
    }
    return n;
}
/* s's names that punctuation splits inside ("AC/DC", "Jay-Z", "B.o.B", "24/7"), each as one word,
 * the way they are typed without it; ! $ @ between letters read as i, s, a ("P!nk", "Ke$ha"). */
static int joins(const char *s, char w[][WORD_MAX], int max) {
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p && n < max) {
        int len = 0, inner = 0, pend = 0;
        char sign = 0;
        while (*p && *p != ' ') {
            unsigned c = *p;
            char out = 0;
            int kind = fold(&p, &out);
            if (kind == 1) {
                if (pend && len) {
                    ++inner;
                    if (sign && len < WORD_MAX - 1) w[n][len++] = sign;
                }
                pend = 0, sign = 0;
                if (len < WORD_MAX - 1) w[n][len++] = out;
            } else if (kind == 0 && len) {
                sign = pend ? 0 : c == '!' ? 'i' : c == '$' ? 's' : c == '@' ? 'a' : 0;
                pend = 1;
            }
        }
        while (*p == ' ') ++p;
        if (inner && len > 1) w[n][len] = 0, ++n;
    }
    return n;
}

/* ---- the index, made ---- */

typedef struct {
    char *blob;
    unsigned blob_n, blob_cap;
    unsigned *slot, slot_cap; /* term id + 1 by hash */
    unsigned *str, terms, str_cap;
    unsigned *pair, pairs, pair_cap; /* term id, then song << 2 | field */
    unsigned *ids, songs, id_cap;
    unsigned char *tlen; /* each song's title's words */
    unsigned tlen_cap;
    int fail;
} make_t;

static int grow(void **v, unsigned *cap, unsigned need, unsigned size) {
    if (need <= *cap) return 1;
    unsigned c = *cap ? *cap * 2 : 1024;
    while (c < need) c *= 2;
    void *m = realloc(*v, (unsigned long)c * size);
    if (!m) return 0;
    *v = m, *cap = c;
    return 1;
}
static unsigned hash_word(const char *s) {
    unsigned h = 2166136261u;
    while (*s) h = (h ^ (unsigned char)*s++) * 16777619u;
    return h;
}
static unsigned term_of(make_t *m, const char *word) {
    if (m->terms * 2 >= m->slot_cap) { /* rehash at half full */
        unsigned cap = m->slot_cap ? m->slot_cap * 2 : 4096, *slot = calloc(cap, sizeof *slot);
        if (!slot) return m->fail = 1, 0;
        for (unsigned t = 0; t < m->terms; ++t) {
            unsigned k = hash_word(m->blob + m->str[t]) & (cap - 1);
            while (slot[k]) k = (k + 1) & (cap - 1);
            slot[k] = t + 1;
        }
        free(m->slot);
        m->slot = slot, m->slot_cap = cap;
    }
    unsigned k = hash_word(word) & (m->slot_cap - 1);
    for (; m->slot[k]; k = (k + 1) & (m->slot_cap - 1))
        if (!strcmp(m->blob + m->str[m->slot[k] - 1], word)) return m->slot[k] - 1;
    unsigned len = (unsigned)strlen(word) + 1;
    if (!grow((void **)&m->blob, &m->blob_cap, m->blob_n + len, 1) ||
        !grow((void **)&m->str, &m->str_cap, m->terms + 1, sizeof *m->str))
        return m->fail = 1, 0;
    memcpy(m->blob + m->blob_n, word, len);
    m->str[m->terms] = m->blob_n, m->blob_n += len;
    m->slot[k] = m->terms + 1;
    return m->terms++;
}
/* s's words, and its joined names after them, under field; its words' count. */
static int add_field(make_t *m, const char *s, unsigned song, unsigned field) {
    char w[FIELD_WORDS + 4][WORD_MAX];
    int n = s ? words(s, w, FIELD_WORDS) : 0, all = n + (s ? joins(s, w + n, 4) : 0);
    for (int i = 0; i < all && !m->fail; ++i) {
        unsigned t = term_of(m, w[i]);
        if (m->fail || !grow((void **)&m->pair, &m->pair_cap, m->pairs * 2 + 2, sizeof *m->pair)) {
            m->fail = 1;
            return n;
        }
        m->pair[m->pairs * 2] = t, m->pair[m->pairs * 2 + 1] = song << 2 | field, ++m->pairs;
    }
    return n;
}
/* select id, name, songer, albumsonger, album, style, filename */
static int make_row(void *ctx, int n, char **v, char **c) {
    make_t *m = ctx;
    (void)c;
    if (n != 7 || !v[0] || m->fail) return m->fail;
    if (!grow((void **)&m->ids, &m->id_cap, m->songs + 1, sizeof *m->ids) ||
        !grow((void **)&m->tlen, &m->tlen_cap, m->songs + 1, 1))
        return m->fail = 1;
    unsigned song = m->songs++;
    m->ids[song] = (unsigned)atoi(v[0]);
    int title = add_field(m, v[1], song, F_TITLE);
    m->tlen[song] = (unsigned char)title;
    add_field(m, v[2], song, F_ARTIST);
    if (v[3] && (!v[2] || strcasecmp(v[2], v[3]))) add_field(m, v[3], song, F_ARTIST);
    add_field(m, v[4], song, F_ALBUM);
    add_field(m, v[5], song, F_GENRE);
    if (v[6]) { /* the file's name without its extension, at the genre's low weight: a guest or a
                 * word that only the name has still finds the song */
        char name[512];
        tk_snprintf(name, sizeof name, "%s", v[6]);
        char *dot = strrchr(name, '.');
        if (dot && dot != name) *dot = 0;
        add_field(m, name, song, F_GENRE);
    }
    return m->fail;
}
static const char *sort_blob;
static const unsigned *sort_str;
static int by_word(const void *a, const void *b) {
    return strcmp(sort_blob + sort_str[*(const unsigned *)a], sort_blob + sort_str[*(const unsigned *)b]);
}
static int make_index(void) {
    make_t m;
    memset(&m, 0, sizeof m);
    int stamp = library_count(STAMP_SQL), ok = 0;
    unsigned *order = 0, *rank = 0, *posts = 0;
    term_t *terms = 0;
    if (stamp >= 0 &&
        era_sql("select id,name,songer,albumsonger,album,style,filename from songtable where " MUSIC_WHERE,
                make_row, &m) &&
        !m.fail && grow((void **)&m.tlen, &m.tlen_cap, m.songs + 4, 1) &&
        (order = calloc(m.terms + 1, sizeof *order)) &&
        (rank = calloc(m.terms + 1, sizeof *rank)) &&
        (terms = calloc(m.terms + 1, sizeof *terms)) && (posts = calloc(m.pairs + 1, sizeof *posts))) {
        for (unsigned t = 0; t < m.terms; ++t) order[t] = t;
        sort_blob = m.blob, sort_str = m.str;
        qsort(order, m.terms, sizeof *order, by_word);
        for (unsigned r = 0; r < m.terms; ++r) rank[order[r]] = r, terms[r].str = m.str[order[r]];
        for (unsigned i = 0; i < m.pairs; ++i) ++terms[rank[m.pair[i * 2]]].n;
        for (unsigned r = 0, at = 0; r < m.terms; ++r) terms[r].first = at, at += terms[r].n, terms[r].n = 0;
        for (unsigned i = 0; i < m.pairs; ++i) {
            term_t *t = &terms[rank[m.pair[i * 2]]];
            posts[t->first + t->n++] = m.pair[i * 2 + 1];
        }
        head_t h = { IDX_MAGIC, m.songs, m.terms, m.pairs, m.blob_n, (unsigned)stamp };
        void *f = fopen(IDX_TMP, "wb");
        ok = f && fwrite(&h, sizeof h, 1, f) == 1 &&
             fwrite(m.ids, sizeof *m.ids, m.songs, f) == m.songs &&
             fwrite(m.tlen, 1, (m.songs + 3) & ~3u, f) == ((m.songs + 3) & ~3u) &&
             fwrite(terms, sizeof *terms, m.terms, f) == m.terms &&
             fwrite(posts, sizeof *posts, m.pairs, f) == m.pairs &&
             fwrite(m.blob, 1, m.blob_n, f) == m.blob_n;
        if (f) ok &= !fclose(f);
        ok = ok && !rename(IDX_TMP, IDX);
    }
    free(order), free(rank), free(terms), free(posts);
    free(m.blob), free(m.slot), free(m.str), free(m.pair), free(m.ids), free(m.tlen);
    return ok;
}
static void *make_thread(void *unused) {
    (void)unused;
    int ok = make_index();
    sx.built = ok ? 1 : -1;
    __atomic_store_n(&sx.building, 0, __ATOMIC_RELEASE);
    return 0;
}
static void make_start(void) {
    unsigned long thread;
    sx.dirty = 0; /* this make reads the tags as they are now */
    if (sx.building) {
        sx.again = 1;
        return;
    }
    sx.building = 1, sx.built = 0, sx.again = 0;
    if (pthread_create(&thread, 0, make_thread, 0)) {
        sx.building = 0, sx.built = -1;
        return;
    }
    pthread_detach(thread);
}
void search_index_stale(void) { make_start(); }
/* Refresh Tags rewrote a song's tags in place (tags.c), once for each song: made again once, when
 * Search next opens. */
void search_index_dirty(void) { sx.dirty = 1; }

/* ---- the index, read ---- */

/* Only the word list (its terms and their letters) is held while Search is open; the songs each
 * word is in, and the songs' ids, are read from the file as a search needs them. */
static void *idx_fp;
static void index_free(void) {
    free(sx.file);
    if (idx_fp) fclose(idx_fp);
    idx_fp = 0, sx.file = 0, sx.h = 0, sx.ids = sx.posts = 0, sx.terms = 0, sx.blob = 0;
}
static long off_ids(void) { return (long)sizeof(head_t); }
static long off_tlen(void) { return off_ids() + (long)sx.h->songs * 4; }
static long off_terms(void) { return off_tlen() + (long)((sx.h->songs + 3) & ~3u); }
static long off_posts(void) { return off_terms() + (long)sx.h->terms * (long)sizeof(term_t); }
static long off_blob(void) { return off_posts() + (long)sx.h->posts * 4; }
/* The index's word list read, if there is an index; 1 when it is. */
static int index_load(void) {
    if (sx.file) return 1;
    void *f = fopen(IDX, "rb");
    head_t h;
    if (!f) return 0;
    /* older than the library: used as it is while a new one is made on its own thread */
    int ok = fread(&h, sizeof h, 1, f) == 1 && h.magic == IDX_MAGIC;
    if (ok && !sx.failed && (int)h.stamp != library_count(STAMP_SQL)) make_start();
    unsigned long size = sizeof h + (unsigned long)h.terms * sizeof(term_t) + h.blob;
    char *file = ok && size < 16ul << 20 ? calloc(size + 1, 1) : 0;
    if (file) {
        memcpy(file, &h, sizeof h);
        sx.h = (head_t *)file;
        sx.terms = (term_t *)(file + sizeof h);
        sx.blob = (char *)(sx.terms + h.terms);
        ok = !fseek(f, off_terms(), 0) && fread(sx.terms, sizeof(term_t), h.terms, f) == h.terms &&
             !fseek(f, off_blob(), 0) && fread(sx.blob, 1, h.blob, f) == h.blob;
    }
    if (!file || !ok) {
        free(file);
        fclose(f);
        sx.h = 0, sx.terms = 0, sx.blob = 0;
        return 0;
    }
    sx.file = file, idx_fp = f;
    return 1;
}
/* song s's library id */
static unsigned song_id(unsigned s) {
    unsigned id = 0;
    if (fseek(idx_fp, off_ids() + (long)s * 4, 0) || fread(&id, 4, 1, idx_fp) != 1) return 0;
    return id;
}

/* ---- matching ---- */

/* the first word not before w */
static unsigned lower(const char *w) {
    unsigned lo = 0, hi = sx.h->terms;
    while (lo < hi) {
        unsigned mid = (lo + hi) / 2;
        if (strcmp(sx.blob + sx.terms[mid].str, w) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}
/* a and b at most k edits apart (insert, delete, change, swap of neighbours) */
static int near(const char *a, const char *b, int k) {
    int la = (int)strlen(a), lb = (int)strlen(b);
    if (la - lb > k || lb - la > k || la >= WORD_MAX || lb >= WORD_MAX) return 0;
    unsigned char d[3][WORD_MAX + 1]; /* rows i-2, i-1, i, mod 3 */
    for (int j = 0; j <= lb; ++j) d[0][j] = (unsigned char)j;
    for (int i = 1; i <= la; ++i) {
        unsigned char *r = d[i % 3], *p = d[(i + 2) % 3], *q = d[(i + 1) % 3];
        int best = r[0] = (unsigned char)i;
        for (int j = 1; j <= lb; ++j) {
            int v = p[j - 1] + (a[i - 1] != b[j - 1]);
            if (p[j] + 1 < v) v = p[j] + 1;
            if (r[j - 1] + 1 < v) v = r[j - 1] + 1;
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1] && q[j - 2] + 1 < v)
                v = q[j - 2] + 1;
            r[j] = (unsigned char)(v > 255 ? 255 : v);
            if (v < best) best = v;
        }
        if (best > k) return 0;
    }
    return d[la % 3][lb] <= k;
}
/* How an English word sounds, roughly, into k: "ght" as t, "gh" silent, "ph" as f, c, q and ck as
 * k, z as s, x as ks; then its first letter and its consonants after it, w and h dropped, a run of
 * one letter once ("midnight" and "midnite" are both mdnt, "journey" and "jurney" jrn). k empty for
 * a word with digits or other letters, or under 3 sounds. */
static void sound(const char *w, char *k) {
    char t[WORD_MAX * 2];
    unsigned n = 0, m = 0;
    for (const char *p = w; *p && n < sizeof t - 2; ++p) {
        char c = *p;
        if (c < 'a' || c > 'z') {
            *k = 0;
            return;
        }
        if (c == 'g' && p[1] == 'h' && p[2] == 't') { t[n++] = 't', p += 2; continue; }
        if (c == 'g' && p[1] == 'h') { if (p == w) t[n++] = 'g'; ++p; continue; }
        if (c == 'p' && p[1] == 'h') { t[n++] = 'f', ++p; continue; }
        if (c == 'c' && p[1] == 'k') { t[n++] = 'k', ++p; continue; }
        if (c == 'x') { t[n++] = 'k', t[n++] = 's'; continue; }
        t[n++] = c == 'c' || c == 'q' ? 'k' : c == 'z' ? 's' : c;
    }
    for (unsigned i = 0; i < n; ++i) {
        char c = t[i];
        int vowel = c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y' || c == 'w' || c == 'h';
        if (i && vowel) continue;
        if (m && k[m - 1] == c) continue;
        k[m++] = c;
    }
    k[m] = 0;
    if (m < 3) *k = 0;
}
/* The songs of word t take base for the typed word of bit: each song keeps the best it gets for
 * that word (best), and tmask notes a whole word of its title. */
static unsigned char *amask; /* match's: a whole word of the song's artist, as tmask the title's */
static void credit(unsigned char *mask, unsigned char *tmask, unsigned short *best, const term_t *t,
                   unsigned bit, int base) {
    unsigned chunk[512];
    if (fseek(idx_fp, off_posts() + (long)t->first * 4, 0)) return;
    for (unsigned done = 0; done < t->n;) {
        unsigned k = t->n - done > 512 ? 512 : t->n - done;
        if (fread(chunk, 4, k, idx_fp) != k) return;
        for (unsigned i = 0; i < k; ++i) {
            unsigned song = chunk[i] >> 2, field = chunk[i] & 3, add = (unsigned)base * weight[field];
            if (song >= sx.h->songs) continue;
            if (add > best[song]) best[song] = (unsigned short)add;
            mask[song] |= (unsigned char)bit;
            if (base == 10 && field == F_TITLE) tmask[song] |= (unsigned char)bit;
            if (base == 10 && field == F_ARTIST) amask[song] |= (unsigned char)bit;
        }
        done += k;
    }
}
typedef struct {
    unsigned short score;
    unsigned song;
} hit_t;
static int by_score(const void *a, const void *b) {
    const hit_t *x = a, *y = b;
    return x->score != y->score ? (int)y->score - (int)x->score : (int)x->song - (int)y->song;
}
/* q's best songs' ids, at most max, into out; their count, -1 without memory. A typed word is a
 * whole indexed word (10), starts one (6) or, 3 letters or more, is inside one (5); and always
 * (1.4.6: what sounds like the typed words is found too, for artists and song
 * names alike) it may also be a near miss (4 letters or more: one letter off, two from 7, 4) or
 * sound the same (3), against every word of the list, ranked under the true matches. A word in
 * few songs counts up to three times one in many ("weeknd" over "the"). need of the typed words
 * must find the song (all of them; one fewer for res_show's last resort). The songs whose titles
 * hold every word whole come first, the shortest titles before the longer. */
static unsigned short match_score[TOP_SONGS]; /* match's last: each result's score */
static int match(char w[][WORD_MAX], int nw, unsigned *out, int max, int need) {
    unsigned songs = sx.h->songs, all = (1u << nw) - 1, k = 0;
    unsigned char *mask = calloc(songs + 1, 1), *tmask = calloc(songs + 1, 1);
    unsigned char *tlen = calloc(songs + 4, 1);
    unsigned short *score = calloc(songs + 1, sizeof *score), *best = calloc(songs + 1, sizeof *best);
    hit_t *hit = 0;
    int n = -1;
    amask = calloc(songs + 1, 1);
    if (!mask || !tmask || !amask || !tlen || !score || !best) goto done;
    if (fseek(idx_fp, off_tlen(), 0) || fread(tlen, 1, songs, idx_fp) != songs) memset(tlen, 0, songs);
    for (int i = 0; i < nw; ++i) {
        unsigned bit = 1u << i, len = (unsigned)strlen(w[i]), found = 0;
        memset(best, 0, (songs + 1) * sizeof *best);
        for (unsigned t = lower(w[i]); t < sx.h->terms; ++t) {
            const char *s = sx.blob + sx.terms[t].str;
            if (strncmp(s, w[i], len)) break;
            credit(mask, tmask, best, &sx.terms[t], bit, s[len] ? 6 : 10);
            found = 1;
        }
        char key[WORD_MAX * 2], other[WORD_MAX * 2];
        sound(w[i], key);
        int fuzzy = len >= 4 || *key;
        (void)found;
        if (len >= 3 || fuzzy)
            for (unsigned t = 0; t < sx.h->terms; ++t) {
                const char *s = sx.blob + sx.terms[t].str, *in = len >= 3 ? strstr(s, w[i]) : 0;
                if (in == s) continue; /* a start: credited above */
                if (in) {
                    credit(mask, tmask, best, &sx.terms[t], bit, 5);
                } else if (!fuzzy) {
                    continue;
                } else if (len >= 4 && near(w[i], s, len >= 7 ? 2 : 1)) {
                    credit(mask, tmask, best, &sx.terms[t], bit, 4);
                } else if (*key) {
                    sound(s, other);
                    if (!strcmp(key, other)) credit(mask, tmask, best, &sx.terms[t], bit, 3);
                }
            }
        /* a rare word tells more: in 1 song of 50 or fewer, three times; of 10, twice */
        unsigned in = 0, times;
        for (unsigned s = 0; s < songs; ++s) in += best[s] != 0;
        times = in * 50 <= songs ? 3 : in * 10 <= songs ? 2 : 1;
        for (unsigned s = 0; s < songs; ++s) score[s] = (unsigned short)(score[s] + best[s] * times);
    }
    if (need < 1) need = 1;
    for (unsigned s = 0; s < songs; ++s) k += __builtin_popcount(mask[s]) >= need;
    if (!(hit = calloc(k + 1, sizeof *hit))) goto done;
    k = 0;
    for (unsigned s = 0; s < songs; ++s)
        if (__builtin_popcount(mask[s]) >= need) {
            unsigned v = score[s];
            /* an artist's name typed: the artist's own songs, over the songs that only name the
             * artist in a longer title ("feat."); a title of just the words still leads */
            unsigned title = tmask[s] == all ? 300 - (tlen[s] > 100 ? 100u : tlen[s]) : 0;
            unsigned artist = amask[s] == all ? 298 : 0;
            v += title > artist ? title : artist;
            if (v > 60000) v = 60000;
            hit[k].score = (unsigned short)v, hit[k++].song = s;
        }
    qsort(hit, k, sizeof *hit, by_score);
    for (n = 0; n < max && (unsigned)n < k; ++n)
        out[n] = song_id(hit[n].song), match_score[n < TOP_SONGS ? n : TOP_SONGS - 1] = hit[n].score;
done:
    free(mask), free(tmask), free(amask), free(tlen), free(score), free(best), free(hit);
    amask = 0;
    return n;
}
/* every word of w starts a word of s, is inside one, is near one or sounds like one (as match
 * takes them) */
static int holds(const char *s, char w[][WORD_MAX], int nw) {
    char in[FIELD_WORDS + 4][WORD_MAX], key[WORD_MAX * 2], other[WORD_MAX * 2];
    int n = s ? words(s, in, FIELD_WORDS) : 0;
    if (s) n += joins(s, in + n, 4);
    for (int i = 0; i < nw; ++i) {
        int hit = 0, len = (int)strlen(w[i]);
        sound(w[i], key);
        for (int j = 0; j < n && !hit; ++j) {
            hit = !strncmp(in[j], w[i], (unsigned)len) || (len >= 3 && strstr(in[j], w[i])) ||
                  (len >= 4 && near(w[i], in[j], len >= 7 ? 2 : 1));
            if (!hit && *key) sound(in[j], other), hit = !strcmp(key, other);
        }
        if (!hit) return 0;
    }
    return nw > 0;
}
/* 1.4.6: s's whole name is what was typed (each word of it, past "the", "a" and "and", is a typed
 * word, near one or sounds like one; "weekend" is The Weeknd), and it holds every typed word:
 * res_show puts its row first. */
static int whole_name(const char *s, char w[][WORD_MAX], int nw) {
    char in[FIELD_WORDS][WORD_MAX], key[WORD_MAX * 2], other[WORD_MAX * 2];
    int n = s ? words(s, in, FIELD_WORDS) : 0, real = 0;
    if (!n || !holds(s, w, nw)) return 0;
    for (int j = 0; j < n; ++j) {
        if (!strcmp(in[j], "the") || !strcmp(in[j], "a") || !strcmp(in[j], "and")) continue;
        int hit = 0;
        ++real;
        sound(in[j], other);
        for (int i = 0; i < nw && !hit; ++i) {
            int len = (int)strlen(w[i]);
            sound(w[i], key);
            hit = !strcmp(in[j], w[i]) || (len >= 4 && !strncmp(in[j], w[i], (unsigned)len)) ||
                  (len >= 4 && near(w[i], in[j], len >= 7 ? 2 : 1)) || (*key && !strcmp(key, other));
        }
        if (!hit) return 0;
    }
    return real > 0;
}
/* q's words for a search: a name typed with its punctuation ("p!nk", "ac/dc") as the one word the
 * index keeps for it, when it keeps one; else its pieces, as words gives them. */
static int query_words(const char *q, char w[][WORD_MAX], int max) {
    int n = 0;
    char tok[96], piece[WORDS][WORD_MAX], one[1][WORD_MAX];
    while (*q && n < max) {
        unsigned len = 0;
        while (*q == ' ') ++q;
        while (*q && *q != ' ' && len < sizeof tok - 1) tok[len++] = *q++;
        while (*q && *q != ' ') ++q;
        tok[len] = 0;
        if (!len) break;
        int sign = 0;
        for (unsigned i = 0; i < len; ++i) sign |= tok[i] == '!' || tok[i] == '$' || tok[i] == '@';
        if (sx.h && sign && joins(tok, one, 1)) {
            unsigned t = lower(one[0]);
            if (t < sx.h->terms && !strncmp(sx.blob + sx.terms[t].str, one[0], strlen(one[0]))) {
                memcpy(w[n++], one[0], WORD_MAX);
                continue;
            }
        }
        int k = words(tok, piece, WORDS);
        for (int i = 0; i < k && n < max; ++i) memcpy(w[n++], piece[i], WORD_MAX);
    }
    return n;
}

/* ---- the results page ---- */

/* Q2 Core 1.6.7 (out of a search fast, the Q2 crawled): Search, in front again
 * after the results, focuses its field, and the field's focus raised the keyboard; it was closed
 * at the next pass, but it slid up and down, and each Return pressed meanwhile only closed it.
 * While the results are open the field's focus raises no keyboard; search_results_poll lets the
 * field go and gives the keyboard back once Search is in front. The strip's tap wants it at once. */
static void field_keyboard(int on) {
    void *edit = st.search_win ? widget_lookup(st.search_win, "search_edit", 1) : (void *)0;
    if (edit) widget_set_prop_int(edit, "open_im_when_focused", on);
}

static int res_closed(void *ctx, void *event) {
    (void)ctx, (void)event;
    if (sx.songs) deque_destroy(sx.songs);
    sx.songs = 0, sx.page = sx.view = sx.strip = 0, sx.n = 0;
    sx.back_at = sx.to_field ? 0 : (unsigned)time_now_ms() | 1;
    sx.to_field = 0, sx.back_done = 0;
    return 0;
}
/* The strip's tap: back to Search, its field and keyboard (the keyboard Return's way keeps down). */
static int res_field(void *ctx, void *event) {
    (void)ctx, (void)event;
    sx.to_field = 1;
    field_keyboard(1);
    navigator_back();
    return 0;
}
static int res_click(void *ctx, void *event) {
    unsigned row = (unsigned)(long)ctx;
    (void)event;
    if (row >= sx.n) return 0;
    int ref = sx.ref[row];
    if (sx.kind[row] == R_SONG && sx.songs && (unsigned)ref < deque_size(sx.songs)) {
        void *copy = _create_deque("stSongInfo");
        if (copy) {
            deque_init_copy(copy, sx.songs);
            play_folder(copy, ref, 0xf001);
            deque_destroy(copy);
        }
    } else if (sx.kind[row] == R_ALBUM && sx.songs && (unsigned)ref < deque_size(sx.songs)) {
        coverflow_goto_cover(deque_at(sx.songs, (unsigned)ref)); /* the covers, on its album */
    } else if (sx.kind[row] == R_ARTIST) {
        void *list = songs_of_artist(sx.name[ref]);
        if (list && coverflow_split(list) > 0 && coverflow_artist(list))
            return 0; /* the covers own it */
        if (list) deque_destroy(list);
        toast("Not Available");
    } else if (sx.kind[row] == R_SETTING) {
        setting_open(ref);
    }
    return 0;
}
/* The rows lie under their groups' names, a name in the top of its first row (res_group, once); res_y, the next row's
 * top. A song's and an album's is a cover, the name and the artist; an artist's and a setting's the name alone. */
static const char *res_group;
static int res_y;
static void res_row(void *view, const char *caption, const char *detail, void *rec, int kind, int ref) {
    if (sx.n >= ROWS) return;
    void *item = page_row_detail(view, (int)sx.n, caption, detail, res_click);
    int head = !res_group ? 0 : res_y ? 30 : 24, h = detail ? 56 : 38;
    /* 1.4.5 (pictures in Search lingered): no row asks as it is made, or the 150th row's ask
     * would push out the first's; search_thumb_poll asks for the rows on show */
    if (detail) {
        row_cover_quiet(1);
        row_cover(item, rec, page_h(64), 0);
        row_cover_quiet(0);
    } else
        widget_move_resize(widget_get_child(item, 0), 22, 0, 320, h);
    sx.rec[sx.n] = rec;
    if (head) {
        widget_set_prop_str(item, "_group", res_group);
        widget_set_prop_int(item, NEO_HEAD, head);
        for (unsigned k = 0, m = widget_count_children(item); k < m; ++k) {
            void *c = widget_get_child(item, k);
            widget_move_resize(c, I(c, W_X), I(c, W_Y) + head, I(c, W_W), I(c, W_H));
        }
    }
    widget_move_resize(item, 0, res_y, 375, h + head);
    res_y += h + head, res_group = 0;
    sx.item[sx.n] = item;
    sx.kind[sx.n] = (unsigned char)kind, sx.ref[sx.n] = (short)ref, ++sx.n;
}
/* Q2 Core 1.4.3, a real part of the ranking since 1.4.6: the more loved songs
 * move up, hearts then plays (navigation.c's counts), up to a fifth more score; a 1-heart song a
 * tenth down. ids and scores (match's, n of each, ranked) are ranked again from a, the songs
 * before a kept where they are; got holds their rows (songs_by_id's). */
static int liked_cmp(const void *a, const void *b) {
    const unsigned *x = a, *y = b; /* score << 16 | place */
    return (x[0] >> 16) != (y[0] >> 16) ? (int)(y[0] >> 16) - (int)(x[0] >> 16) : (int)(x[0] & 0xffff) - (int)(y[0] & 0xffff);
}
static void liked_first(void *got, unsigned *ids, unsigned short *scores, unsigned a, unsigned n) {
    unsigned keys[TOP_SONGS], order[TOP_SONGS], copy[TOP_SONGS];
    unsigned short was[TOP_SONGS];
    unsigned char hearts[TOP_SONGS];
    if (!got || n < a + 2 || n > TOP_SONGS) return;
    for (unsigned i = 0; i < n; ++i) {
        keys[i] = 0;
        for (unsigned j = 0; j < deque_size(got); ++j)
            if ((unsigned)I(deque_at(got, j), REC_ID) == ids[i]) {
                keys[i] = listen_key(deque_at(got, j));
                break;
            }
    }
    memset(hearts, 0, sizeof hearts);
    rate_keys(keys, n, hearts);
    plays_load(0);
    for (unsigned i = 0; i < n; ++i) {
        unsigned plays = 0;
        for (int k = 0; keys[i] && k < PLAYS_SLOTS; ++k)
            if (st.plays[k].key == keys[i]) plays = st.plays[k].n;
        unsigned love = (hearts[i] == 1 ? 0 : hearts[i] * 64u) + (plays > 63 ? 63 : plays) + (hearts[i] != 1);
        unsigned v = hearts[i] == 1 ? scores[i] - scores[i] / 10u : scores[i] + scores[i] * love / 1915u;
        order[i] = (v > 0xffff ? 0xffffu : v) << 16 | i;
    }
    qsort(order + a, n - a, sizeof *order, liked_cmp);
    memcpy(copy, ids, n * sizeof *ids);
    memcpy(was, scores, n * sizeof *scores);
    for (unsigned i = a; i < n; ++i) ids[i] = copy[order[i] & 0xffff], scores[i] = was[order[i] & 0xffff];
}
/* The results of w over Search: the best songs, the albums and artists found, the rest of the
 * songs, Settings. */
static void res_show(const char *q, char w[][WORD_MAX], int nw) {
    unsigned ids[TOP_SONGS];
    unsigned short scores[TOP_SONGS];
    int n = sx.file ? match(w, nw, ids, TOP_SONGS, nw) : 0, full = n > 0 ? n : 0;
    if (n > 0) memcpy(scores, match_score, (unsigned)n * sizeof *scores);
    /* 1.4.6: few or none with every word (one wrong or extra word): the songs that hold all but
     * one, under them */
    if (sx.file && n >= 0 && n < FEW_SONGS && nw >= 2) {
        unsigned more[TOP_SONGS];
        int k = match(w, nw, more, TOP_SONGS, nw - 1);
        for (int i = 0; i < k && n < TOP_SONGS; ++i) {
            int had = 0;
            for (int j = 0; j < full && !had; ++j) had = ids[j] == more[i];
            if (!had) ids[n] = more[i], scores[n++] = match_score[i];
        }
    }
    void *got = n > 0 ? songs_by_id(ids, (unsigned)n) : 0, *songs = song_list();
    if (full > 1) liked_first(got, ids, scores, 0, (unsigned)full); /* the loved move up */
    if (n > full + 1) liked_first(got, ids, scores, (unsigned)full, (unsigned)n);
    /* songs_by_id's rows come in the library's order: back into the ranking's */
    for (int i = 0; got && songs && i < n; ++i)
        for (unsigned j = 0; j < deque_size(got); ++j)
            if ((unsigned)I(deque_at(got, j), REC_ID) == ids[i]) {
                _deque_push_back(songs, deque_at(got, j));
                break;
            }
    unsigned m = songs ? deque_size(songs) : 0, settings = 0;
    int set[TOP_SETTINGS];
    for (int i = 0; nw && i >= 0 && settings < TOP_SETTINGS;) {
        i = setting_find(w[0], i);
        if (i < 0) break;
        int all = 1;
        for (int k = 1; k < nw && all; ++k) all = setting_find(w[k], i) == i;
        if (all) set[settings++] = i;
        ++i;
    }
    if (!sx.page && !(sx.page = page_open("searchres_page", res_closed, page_keyup))) {
        if (got) deque_destroy(got);
        if (songs) deque_destroy(songs);
        return;
    }
    if (sx.songs) deque_destroy(sx.songs);
    sx.songs = songs, sx.n = 0;
    /* the rows first counted: page_list sizes its view by them */
    unsigned groups = 0, names = 0;
    int art[TOP_ARTISTS], alb[TOP_ALBUMS], na = 0, nb = 0;
    for (unsigned i = 0; i < m && (na < TOP_ARTISTS || nb < TOP_ALBUMS); ++i) {
        void *r = deque_at(songs, i);
        const char *a = P(r, REC_ARTIST), *b = P(r, REC_ALBUM), *aa = P(r, REC_ALBUM_ARTIST);
        int dup = 0, by = a && *a && holds(a, w, nw);
        for (int k = 0; k < na; ++k) dup |= a && !strcasecmp(sx.name[art[k]], a);
        if (na < TOP_ARTISTS && by && !dup && names < TOP_ARTISTS) {
            tk_snprintf(sx.name[names], sizeof sx.name[0], "%s", a);
            art[na++] = (int)names++;
        }
        dup = 0;
        for (int k = 0; k < nb; ++k) {
            const char *had = P(deque_at(songs, (unsigned)alb[k]), REC_ALBUM);
            dup |= b && had && !strcasecmp(had, b);
        }
        /* an album whose name holds the words, or one whose album artist's name does (not a
         * track's artist: a collection would list under every artist in it) */
        if (nb < TOP_ALBUMS && b && *b && !dup && (holds(b, w, nw) || (aa && *aa && holds(aa, w, nw))))
            alb[nb++] = (int)i;
    }
    groups = (unsigned)(na + nb);
    int rows = (int)(groups + m + settings);
    sx.view = page_list(sx.page, sx.page, 0, "Search", rows ? rows : 1, 64);
    char title[512];
    unsigned head = m < HEAD_SONGS || !groups ? m : HEAD_SONGS;
    res_y = 0;
    /* 1.4.6: an artist or album whose whole name was typed (or sounds like it) leads its group, and its group the
     * page; the others come after the first songs, and the rest of the songs after them */
    unsigned char lead_a[TOP_ARTISTS], lead_b[TOP_ALBUMS];
    int first_a = 0, first_b = 0;
    for (int k = 0; k < na; ++k) first_a |= lead_a[k] = (unsigned char)whole_name(sx.name[art[k]], w, nw);
    for (int k = 0; k < nb; ++k) first_b |= lead_b[k] = (unsigned char)whole_name(P(deque_at(songs, (unsigned)alb[k]), REC_ALBUM), w, nw);
    for (int pass = 0; pass < 2; ++pass) {
        res_group = "Artists";
        for (int lead = 1; first_a == !pass && lead >= 0; --lead)
            for (int k = 0; k < na; ++k)
                if (lead_a[k] == lead) res_row(sx.view, sx.name[art[k]], 0, 0, R_ARTIST, art[k]);
        res_group = "Albums";
        for (int lead = 1; first_b == !pass && lead >= 0; --lead)
            for (int k = 0; k < nb; ++k) {
                void *r = deque_at(songs, (unsigned)alb[k]);
                const char *by = P(r, REC_ARTIST);
                if (lead_b[k] == lead) res_row(sx.view, P(r, REC_ALBUM), by ? by : "", r, R_ALBUM, alb[k]);
            }
        res_group = pass ? "More Songs" : "Songs";
        for (unsigned i = pass ? head : 0; i < (pass ? m : head); ++i) {
            void *r = deque_at(songs, i);
            const char *by = P(r, REC_ARTIST);
            res_row(sx.view, track_name(title, sizeof title, r), by ? by : "", r, R_SONG, (int)i);
        }
    }
    res_group = "Settings";
    for (unsigned k = 0; k < settings; ++k) res_row(sx.view, setting_label(set[k]), 0, 0, R_SETTING, set[k]);
    res_group = 0;
    if (got) deque_destroy(got); /* songs holds its own copies: _deque_push_back copies a record */
    tk_snprintf(sx.query, sizeof sx.query, "%s", q);
    void *lv = sx.view ? P(sx.view, W_PARENT) : (void *)0;
    if (lv && sx.n) {
        int room = client_h() - RES_STRIP, lh = res_y < room ? res_y : room;
        widget_set_prop_int(lv, NEO_OWN_ROWS, 1);
        widget_set_prop_int(sx.view, "virtual_h", res_y);
        widget_move_resize(lv, 0, RES_STRIP, 375, lh);
        widget_move_resize(sx.view, 0, 0, 375, lh);
    }
    if (!sx.n) {
        char none[128];
        tk_snprintf(none, sizeof none, "Nothing matches \xe2\x80\x9c%s\xe2\x80\x9d.", q);
        neo_empty(sx.page, "pane_search", "No Results", none);
    }
    if ((sx.strip = view_create(sx.page, 0, 0, 375, RES_STRIP))) {
        void *tap = button_create(sx.strip, 0, 0, 375, RES_STRIP);
        widget_set_opacity(tap, 0);
        widget_on(tap, EVT_CLICK, res_field, 0);
    }
    if (sx.n) ringnav_light(sx.view, 0);
    field_keyboard(0);
    /* stock's own results under it, should Return come back to Search: its tabs hidden */
    if (st.search_tabs) widget_set_visible(P(st.search_tabs, W_PARENT), 0, 0);
}

/* Each UI pass (navigation.c cover_poll): the results' rows on show take their pictures. */
void search_thumb_poll(void) {
    static unsigned made, seen;
    if (!sx.page || !sx.view || !sx.n || !g_backlight_status ||
        window_manager_get_top_window(window_manager()) != sx.page)
        return;
    rows_thumbs(sx.view, sx.item, sx.rec, sx.n, &seen, &made);
}

/* The lit result's song, for its hold menu (queue_menu.c qm_hold_search): its place among the
 * results' songs and how many they are; -1 when top is not the results or the lit row is no song. */
int search_song_at(void *top, unsigned *rows) {
    if (!top || top != sx.page || !sx.songs) return -1;
    for (unsigned i = 0; i < sx.n; ++i)
        if (sx.item[i] && row_selected(sx.item[i])) {
            *rows = deque_size(sx.songs);
            return sx.kind[i] == R_SONG && (unsigned)sx.ref[i] < *rows ? sx.ref[i] : -1;
        }
    return -1;
}
void *search_songs(void) { return sx.songs; }

/* ringnav_paint: the field with the words in it, and the groups' names. */
void search_res_paint(void *w, void *canvas) {
    if (!w || !sx.page || !P(canvas, CANVAS_LCD)) return;
    if (w == sx.strip) {
        neo_field(w, canvas, 32, 4, 311, 38, 0);
        neo_line(canvas, sx.query, 76, 4, 250, 38, 19, PLAIN, neo_ink(), WORDS_LEFT);
    } else if (sx.view && P(w, W_PARENT) == sx.view) {
        int head = widget_get_prop_int(w, NEO_HEAD, 0);
        if (head) neo_line(canvas, widget_get_prop_str(w, "_group", ""), 24, head - 22 - (head == 24 ? 2 : 0), 300, 22, 17, PLAIN, neo_ink2(), WORDS_LEFT);
    }
}

/* navigation.c search_key: Return closed Search's keyboard. A search its field's letting go runs,
 * now or in the next moment, shows no results. */
void search_cancelled(void) {
    if (sx.page) return;
    sx.back_at = (unsigned)time_now_ms() | 1, sx.back_done = 1;
    sx.seen_gen = search_generation(), sx.waiting = 0;
}
/* Q2 Core 1.9.0: from a search's start until its results open, Search's window says so (classic_pages.c search_paint):
 * stock's own page of results, always empty here, said No Results for a moment first. 1, or 2 while the index of the
 * library is made. */
int search_busy(void) {
    if (!sx.win || st.kb_win || sx.back_at || (!sx.told && search_generation() == sx.seen_gen && !sx.waiting)) return 0;
    sx.painted = 1;
    return sx.waiting ? 2 : 1;
}

/* settings_poll's pass: a search done (its words in search_words, the keyboard down) shows its
 * results; the index made first when it is missing or stale (its progress a toast). */
void search_results_poll(void) {
    if (sx.built) { /* the thread's end */
        int again = sx.again;
        sx.failed = sx.built < 0;
        sx.built = 0;
        index_free();
        if (again) make_start();
    }
    if (sx.told && (st.kb_win || sx.back_at)) sx.told = 0;
    if (st.search_win != sx.win) { /* Search opened or closed: nothing shown for older words */
        sx.told = 0;
        sx.win = st.search_win, sx.seen_gen = search_generation(), sx.waiting = 0, sx.back_at = 0;
        if (!sx.win && !sx.page) index_free();
        if (!sx.win) sx.failed = 0;
        if (sx.win && sx.dirty) sx.dirty = 0, make_start(); /* made while the words are typed */
        return;
    }
    /* Return from the results comes back to Search with its words, the keyboard
     * down, and the next Return leaves. Stock's dialog, in front again, focuses its field (the
     * keyboard up) and searches again as that keyboard goes: for a moment both are undone, so the
     * results don't come back on their own. */
    if (sx.back_at) {
        unsigned waited = (unsigned)time_now_ms() + 1 - sx.back_at; /* + 1: | 1 may be ahead */
        void *wm = window_manager();
        if (!sx.back_done) {
            /* 1.6.7: Search in front and still (its focus given): the field let go, the keyboard
             * its focus's again */
            if (waited > SEARCH_BACK_MS ||
                (waited > 150 && window_manager_get_top_window(wm) == sx.win &&
                 !window_manager_is_animating(wm))) {
                /* let go by stock's own click on the field's row: stock keeps its own note that the
                 * field is being typed in, which a plain blur left set, and the next Centre or tap
                 * there then only ended it. With no keyboard to raise, its click ends both. */
                void *edit = widget_lookup(sx.win, "search_edit", 1);
                if (st.kb_win) search_key(KEY_RETURN);
                if (edit && widget_get_prop_int(edit, "focused", 0)) search_field_click();
                field_keyboard(1);
                stock_search_history(sx.win); /* what was searched before, under the words */
                sx.back_done = 1, sx.back_at = (unsigned)time_now_ms() | 1;
            }
            sx.seen_gen = search_generation(), sx.waiting = 0;
            return;
        }
        sx.seen_gen = search_generation(), sx.waiting = 0;
        if (waited <= SEARCH_BACK_REST) return;
        sx.back_at = 0, sx.back_done = 0;
    }
    if (!sx.win || st.kb_win || sx.page || (search_generation() == sx.seen_gen && !sx.waiting)) return;
    char w[WORDS][WORD_MAX];
    const char *q = search_words();
    unsigned now = (unsigned)time_now_ms();
    if (!sx.told) {
        sx.told = now | 1, sx.painted = 0;
        widget_invalidate_force(sx.win, (void *)0);
        return;
    }
    if (!sx.painted && now - sx.told < 300) return; /* drawn before the search holds the screen */
    /* an index being made (missing, older than the library, or after Refresh Tags) is waited for:
     * the old one would miss what changed. One that failed to make is not tried again here. */
    int ready = !sx.building && index_load() && !sx.building;
    if (!ready) {
        if (!sx.building && !sx.file && !sx.failed) make_start();
        if (sx.building) {
            if (!sx.waiting) widget_invalidate_force(sx.win, (void *)0);
            sx.waiting = 1, sx.seen_gen = search_generation();
            return; /* the next passes look again */
        }
    }
    sx.waiting = 0, sx.seen_gen = search_generation();
    int nw = query_words(q, w, WORDS);
    if (nw) res_show(q, w, nw);
    if (!sx.page) { /* nothing to look for: what was searched before again */
        sx.told = 0;
        stock_search_history(sx.win);
        widget_invalidate_force(sx.win, (void *)0);
    }
}
