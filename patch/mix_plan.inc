/* Start Mix's choosing (Q2 Core 1.4.1), with no Q2 calls of its own, so a PC harness runs the
 * same code on a real library's tags and sounds. mix.c includes it, having defined PLAN and MIX_SONGS
 * and included ear.h; fnv() is coverflow.c's.
 *
 * Two stages, as streaming services do it.
 * The worker chooses POOL songs that belong with the seed, by tags (its genre, the genres its
 * genre's artists also play, its artist and the artists sharing his folders, its year) and by sound
 * (ear.h's gap, each song's measured against its own neighbourhood, so a song near everything, a
 * "hub", doesn't turn up in every mix). Then, a few at a time as the mix plays (mixer_pick, on the UI
 * thread: a few milliseconds), the next songs come from that pool, scored against the seed and the
 * last songs let play, steered by skips and hearts, an artist never three times in a row unless
 * the pool has nothing else (repeats are fine, back to back to back is not; a
 * library of two artists still plays). */

#define POOL 500    /* the songs a mix is picked from, the seed first: about 50 KB */
#define WIDE 2000   /* the best of the library, sorted; the rest are dropped first */
#define GENRES 1024
#define GWORDS 6
#define CONTEXT 5   /* the songs let play that a pick is scored against, with the seed */
#define SKIPS 8
#define ROWS (CONTEXT + SKIPS + 1) /* the songs whose sound against all the pool is kept */
/* Q2 Core 1.4.6: a mix keeps to songs that belong with its seed, and spaces out the artists */
#define FOLDER_ARTISTS 8 /* a folder of more artists says nothing about who is like whom */
#define FLOOR 0.40f      /* a genre this close to the seed's, or nearer, belongs in its pool */
#define POOL_MIN 60      /* fewer that belong: the pool widens a step, then to the rest */
#define SEED_EVERY 4     /* the seed's artist about one song in five */
#define OTHER_EVERY 8    /* another artist about once in eight (softly) */
#define GMAT 64          /* a pool's genres whose closeness is worked out once */

/* ---- skips remembered between mixes (mix.c keeps the file; read here as a table) ---- */
typedef struct {
    unsigned fam, artist;          /* the seed's genre, lower case; the skipped artist (hashes) */
    unsigned short skips, plays;   /* skipped in a mix of that genre; played through */
    unsigned day;                  /* the wall clock's day of the last change, 0 never set */
} skip_t;

/* ---- genre families: the file tools/genres.py makes from MusicBrainz's 2,230 genres and their
 * "subgenre of" links, Wikidata's and beets' (CC0, CC0, MIT): ~2,400 genres, ~6,000 names. Read by
 * the mix's worker for its plan (gt_set) and let go after; without it, genres match as before. ---- */
#define GT_PAR 3
static const unsigned *gt_key;
static const unsigned short *gt_key_node, (*gt_parent)[GT_PAR], *gt_kids;
static unsigned GT_KEYS, GT_NODES;
/* blob (the file, read whole) as the table; 0 when it isn't one (the table stays empty) */
static int gt_set(const void *blob, unsigned size) {
    const unsigned *h = blob;
    GT_KEYS = GT_NODES = 0;
    if (!blob || size < 16 || memcmp(blob, "Q2GT", 4) || h[3] != GT_PAR) return 0;
    unsigned nodes = h[1], keys = h[2], at = 16 + keys * 4 + ((keys * 2 + 3) & ~3u);
    if (nodes >= 0xffff || at + nodes * (GT_PAR + 1) * 2 > size) return 0;
    gt_key = h + 4;
    gt_key_node = (const unsigned short *)(const void *)(gt_key + keys);
    gt_parent = (const unsigned short (*)[GT_PAR])(const void *)((const char *)blob + at);
    gt_kids = (const unsigned short *)(const void *)((const char *)blob + at + nodes * GT_PAR * 2);
    GT_KEYS = keys, GT_NODES = nodes;
    return 1;
}

/* a genre name's letters and digits, ASCII in lower case, & as "and", into a hash (0: none) */
static unsigned gt_hash(const char *s, const char *e) {
    unsigned h = FNV_SEED;
    int any = 0;
    for (; s < e && *s; ++s) {
        unsigned c = (unsigned char)*s;
        if (c - 'A' < 26) c += 32;
        if (c == '&') {
            h = (h ^ 'a') * 16777619u, h = (h ^ 'n') * 16777619u, h = (h ^ 'd') * 16777619u, any = 1;
        } else if (c - 'a' < 26 || c - '0' < 10 || c >= 0x80) {
            h = (h ^ c) * 16777619u, any = 1;
        }
    }
    return any ? h : 0;
}
static unsigned short gt_lookup(unsigned h) {
    unsigned lo = 0, hi = GT_KEYS;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        if (gt_key[mid] < h)
            lo = mid + 1;
        else
            hi = mid;
    }
    return h && lo < GT_KEYS && gt_key[lo] == h ? gt_key_node[lo] : 0xffff;
}
/* A tag that names a format, not a sound ("Mashup", "Slowed and Reverb", "DJ Mix"): the seed's
 * artist's own genre stands for it. */
static int gt_format(const char *g) {
    static const char *const fmt[] = { "mashup", "mash-up", "mash up", "slowed", "sped up", "nightcore", "dj mix", "megamix",
                                       "remix", "bootleg", "medley", "karaoke", 0 };
    char low[64];
    unsigned n = 0;
    for (; g && *g && n < sizeof low - 1; ++g) low[n++] = (char)((unsigned)(*g - 'A') < 26u ? *g + 32 : *g);
    low[n] = 0;
    for (int i = 0; fmt[i]; ++i)
        if (strstr(low, fmt[i])) return 1;
    return 0;
}
/* The family node of a library's genre tag, 0xffff none: each part of "Hip-Hop; Rap" or
 * "Pop/Rock" whole, then without its first words ("Melodic Deep House" as Deep House, then
 * House), the first found. */
static unsigned short gt_find(const char *g) {
    if (!g || gt_format(g)) return 0xffff;
    while (*g) {
        const char *e = g;
        while (*e && *e != ';' && *e != '/' && *e != ',' && *e != '|') ++e;
        for (const char *s = g; s < e;) {
            unsigned short node = gt_lookup(gt_hash(s, e));
            if (node != 0xffff) return node;
            while (s < e && *s != ' ' && *s != '-') ++s;
            while (s < e && (*s == ' ' || *s == '-')) ++s;
        }
        g = *e ? e + 1 : e;
    }
    return 0xffff;
}
/* node's family up to GT_DEPTH steps up (itself at 0): nodes and steps; how many */
#define GT_DEPTH 3
#define GT_UP 40
static unsigned gt_up(unsigned short node, unsigned short *n, unsigned char *d) {
    unsigned k = 0;
    n[k] = node, d[k++] = 0;
    for (unsigned i = 0; i < k; ++i) {
        if (d[i] >= GT_DEPTH) continue;
        for (unsigned j = 0; j < GT_PAR; ++j) {
            unsigned short p = gt_parent[n[i]][j];
            if (p == 0xffff) break;
            unsigned seen = 0;
            while (seen < k && n[seen] != p) ++seen;
            if (seen == k && k < GT_UP) n[k] = p, d[k++] = (unsigned char)(d[i] + 1);
        }
    }
    return k;
}
/* How close two families are, 0 to 1: the same 1; a parent and its subgenre 0.8; two of one
 * parent, or a grandparent, 0.65; one step further 0.45; two 0.3; else 0. A parent of very many
 * subgenres ("pop", "rock") counts a step further: its children are not all alike. */
static float gt_close(unsigned short a, unsigned short b) {
    static const float by[] = { 1.0f, 0.8f, 0.65f, 0.45f, 0.3f };
    if (a == 0xffff || b == 0xffff) return -1;
    if (a == b) return 1;
    unsigned short na[GT_UP], nb[GT_UP];
    unsigned char da[GT_UP], db[GT_UP];
    unsigned ka = gt_up(a, na, da), kb = gt_up(b, nb, db), best = 99;
    for (unsigned i = 0; i < ka; ++i)
        for (unsigned j = 0; j < kb; ++j)
            if (na[i] == nb[j]) {
                unsigned s = da[i] + db[j] + (da[i] && db[j] && gt_kids[na[i]] > 40);
                if (s < best) best = s;
            }
    return best < sizeof by / sizeof *by ? by[best] : 0.0f;
}

/* ---- the library's songs ---- */

typedef struct {
    unsigned id, artist, album, title; /* the row's id; hashes of its names, lower case, 0 none */
    unsigned key;                      /* listen_key's for a song that is not a CUE track */
    unsigned short genre, year;        /* genre: its place in plan_t's names, 0xffff none */
    int prof;                          /* its record in the table, -1 none */
} song_t;
typedef struct {
    song_t *s;
    unsigned n, cap, genres, tabn;
    char *genre[GENRES];
    unsigned gword[GENRES][GWORDS]; /* a genre's words' hashes, 0 past the last */
    unsigned short gnode[GENRES];   /* its family (gt_find), 0xffff none */
    unsigned ghash[GENRES], glast;  /* its name's hash; the row before's genre */
    const prof_t *tab;
    float usual; /* prof_head_t's: the gap at which two songs are half alike */
    const char *seed_path;
    int seed, fail, seed_heard;
    ear_t seed_ear; /* the seed's sound, heard for this mix when the table has none */
    const skip_t *skips;     /* the remembered skips (mix.c reads them), nskips of them */
    unsigned nskips, today;  /* today: the wall clock's day, 0 when never set */
    unsigned fam;            /* the seed's genre's hash, for the skips (pool_make sets it) */
    int widened;             /* pool_make: too few songs belonged, so others came in */
} plan_t;

/* s's first n bytes (to its NUL at most) into h, ASCII in lower case. */
static unsigned low_hash(unsigned h, const char *s, unsigned n) {
    for (; n && *s; ++s, --n) {
        unsigned c = (unsigned char)*s;
        if (c - 'A' < 26) c += 32;
        h = (h ^ c) * 16777619u;
    }
    return h;
}
/* A song by another name is the same song: the artist, and the title up to its first bracket
 * ("(Remastered)", "[Live]"). The mix plays no title twice. */
static unsigned title_key(const char *artist, const char *title) {
    unsigned h = low_hash(FNV_SEED, artist ? artist : "", ~0u);
    const char *t = title ? title : "", *e = t;
    while (*e && *e != '(' && *e != '[') ++e;
    while (e > t && e[-1] == ' ') --e;
    if (e == t) e = t + strlen(t);
    return low_hash((h ^ 0xff) * 16777619u, t, (unsigned)(e - t));
}
/* Genre i's words: runs of letters and digits, & read as n inside one ("R&B" is rnb). One-letter
 * words and "and", "the" say nothing ("Rock & Roll" and "Drum & Bass" share no word). */
static void genre_words(plan_t *p, unsigned i) {
    const char *g = p->genre[i];
    unsigned k = 0;
    while (*g && k < GWORDS) {
        char word[32];
        unsigned n = 0;
        for (;; ++g) {
            unsigned c = (unsigned char)*g;
            if (c - 'A' < 26) c += 32;
            if (c == '&' && n && g[1] && g[1] != ' ') c = 'n';
            if (!(c - 'a' < 26 || c - '0' < 10 || c >= 0x80)) break;
            if (n < sizeof word - 1) word[n++] = (char)c;
        }
        word[n] = 0;
        if (n > 1 && strcmp(word, "and") && strcmp(word, "the"))
            p->gword[i][k++] = low_hash(FNV_SEED, word, n) | 1;
        if (*g) ++g;
    }
}
static unsigned short genre_id(plan_t *p, const char *g) {
    if (!g || !*g) return 0xffff;
    if (p->genres && !strcmp(p->genre[p->glast], g)) return (unsigned short)p->glast;
    unsigned h = low_hash(FNV_SEED, g, ~0u);
    for (unsigned i = 0; i < p->genres; ++i)
        if (p->ghash[i] == h && !strcasecmp(p->genre[i], g)) return (unsigned short)(p->glast = i);
    if (p->genres == GENRES || !(p->genre[p->genres] = strdup(g))) return 0xffff;
    genre_words(p, p->genres);
    p->ghash[p->genres] = h;
    p->gnode[p->genres] = gt_find(g);
    return (unsigned short)p->genres++;
}
/* Words in common, of two genres' lists: "Deep House", "Melodic House". */
static int words_shared(const unsigned *a, const unsigned *b) {
    for (unsigned i = 0; i < GWORDS && a[i]; ++i)
        for (unsigned j = 0; j < GWORDS && b[j]; ++j)
            if (a[i] == b[j]) return 1;
    return 0;
}
/* One library row into p: the song's id, tags and file (path, its listen_key's hash). */
static int plan_add(plan_t *p, unsigned id, const char *artist, const char *album, const char *genre,
                    const char *year_text, const char *title, const char *path) {
    if (p->fail || p->n >= MIX_SONGS) return p->fail;
    if (p->n == p->cap) {
        unsigned cap = p->cap ? p->cap * 2 : 4096;
        song_t *grown = realloc(p->s, cap * sizeof *grown);
        if (!grown) return p->fail = 1;
        p->s = grown, p->cap = cap;
    }
    song_t *s = p->s + p->n;
    int year = year_text ? atoi(year_text) : 0;
    unsigned key = fnv(FNV_SEED, (const unsigned char *)path);
    s->id = id;
    s->key = key | !key;
    s->artist = artist && *artist ? low_hash(FNV_SEED, artist, ~0u) | 1 : 0;
    s->album = album && *album ? low_hash(FNV_SEED, album, ~0u) | 1 : 0;
    s->genre = genre_id(p, genre);
    s->year = year >= 1900 && year <= 2100 ? (unsigned short)year : 0;
    s->title = title_key(artist, title);
    const prof_t *f = prof_find(p->tab, p->tabn, prof_key(path));
    s->prof = f && f->ear.v[0] != EAR_NONE ? (int)(f - p->tab) : -1;
    if (p->seed < 0 && !strcmp(path, p->seed_path)) p->seed = (int)p->n;
    ++p->n;
    return 0;
}

static const ear_t *sound(const plan_t *p, unsigned i) {
    if ((int)i == p->seed && p->seed_heard) return &p->seed_ear;
    return p->s[i].prof >= 0 ? &p->tab[p->s[i].prof].ear : (const ear_t *)0;
}
/* a gap as likeness, 0 to 1: half at the library's usual one */
static float alike(float usual, const ear_t *a, const ear_t *b) { return usual / (usual + (float)ear_gap(a, b)); }
static float era_near(unsigned a, unsigned b) {
    if (!a || !b) return 0.5f;
    int apart = (int)a - (int)b;
    if (apart < 0) apart = -apart;
    return 12.0f / (12.0f + (float)apart); /* levels off: an older and a newer song may still go together */
}

/* ---- the pool ---- */

enum { MP_FREE, MP_PICKED, MP_SKIPPED };
typedef struct {
    unsigned id, key, artist, album, title, ghash; /* ghash: the genre's name, lower case, 0 none */
    unsigned gw[GWORDS];
    float tag; /* how well it belongs with the seed, 0 to 1 */
    unsigned short year, gnode;
    unsigned char hearts, plays, state, recent, gi, heard; /* recent: played in the last 2 days (mix.c) */
    ear_t ear; /* when heard */
} pool_t;
typedef struct mixer {
    pool_t *p; /* p[0] the seed */
    unsigned n, picks, known, rng, ng;
    unsigned short pick[PLAN]; /* the pool's songs in the mix's order */
    unsigned short gn[GMAT];   /* the pool's genre families, ng of them; gi indexes them */
    float gmat[GMAT * GMAT];   /* their closeness, each pair */
    int widened;
    unsigned fam;              /* the seed's genre's hash (plan_t's), for the skips mix.c keeps */
    float usual, row[ROWS][POOL]; /* plan_t's; the sound of song of[r] less 1 against each, by last use */
    unsigned of[ROWS], used[ROWS], uses;
} mixer_t;
static void mixer_free(mixer_t *m) {
    if (m) free(m->p), free(m);
}

static const float *sort_base;
static int by_base(const void *a, const void *b) {
    float x = sort_base[*(const unsigned *)a], y = sort_base[*(const unsigned *)b];
    return x < y ? 1 : x > y ? -1 : 0;
}
static int by_gap(const void *a, const void *b) {
    unsigned x = *(const unsigned *)a, y = *(const unsigned *)b;
    return (x > y) - (x < y);
}
static int by_pair(const void *a, const void *b) {
    unsigned long long x = *(const unsigned long long *)a, y = *(const unsigned long long *)b;
    return (x > y) - (x < y);
}
/* a's n values sorted and each kept once; how many there are */
static unsigned once_each(unsigned *a, unsigned n) {
    unsigned m = 0;
    qsort(a, n, sizeof *a, by_gap);
    for (unsigned i = 0; i < n; ++i)
        if (!m || a[m - 1] != a[i]) a[m++] = a[i];
    return m;
}
static int in_set(const unsigned *a, unsigned n, unsigned v) {
    unsigned lo = 0, hi = n;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        if (a[mid] < v)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < n && a[lo] == v;
}
/* The worker's: the seed's pool into m, the seed first; 0 when there was no memory. */
static int pool_make(plan_t *p, mixer_t *m) {
    unsigned n = p->n, sd = (unsigned)p->seed, i, k, na = 0, nb = 0, nr = 0, np = 0, nw = 0;
    const song_t *S = p->s, *seed = S + sd;
    const ear_t *sv = sound(p, sd);
    int ok = 0;
    float *grel = calloc(GENRES, sizeof *grel), *w = calloc(n, sizeof *w);
    unsigned *order = calloc(n, sizeof *order), *arts = calloc(n + 1, sizeof *arts),
             *albs = calloc(n + 1, sizeof *albs), *rel = calloc(n + 1, sizeof *rel),
             *gcount = calloc(2 * GENRES, sizeof *gcount);
    unsigned long long *pairs = calloc(n + 1, sizeof *pairs);
    m->p = calloc(POOL, sizeof *m->p);
    if (!grel || !w || !order || !arts || !albs || !rel || !gcount || !pairs || !m->p) goto done;

    /* How near each genre is the seed's: its own 1; one sharing a word 0.6; else by the artists
     * they share, the part of the genre's artists who also play the seed's (fewer than 0.8).
     * A seed with no genre: the genres its artist plays. */
    unsigned gs = seed->genre;
    /* 1.4.6: a seed tagged with a format ("Mashup", "Slowed and Reverb") stands for its artist's
     * own genre, the one most of his other songs carry */
    if (gs != 0xffff && gt_format(p->genre[gs]) && seed->artist) {
        unsigned best = 0;
        for (i = 0; i < n; ++i)
            if (S[i].artist == seed->artist && S[i].genre != 0xffff && !gt_format(p->genre[S[i].genre])) ++gcount[S[i].genre];
        for (unsigned g = 0; g < p->genres; ++g)
            if (gcount[g] > best) best = gcount[g], gs = g;
        memset(gcount, 0, 2 * GENRES * sizeof *gcount);
    }
    p->fam = gs != 0xffff ? low_hash(FNV_SEED, p->genre[gs], ~0u) | 1 : 0;
    for (i = 0; i < n; ++i)
        if (S[i].artist && (gs != 0xffff ? S[i].genre == gs : S[i].artist == seed->artist))
            arts[na++] = S[i].artist;
    na = once_each(arts, na);
    for (i = 0; i < n; ++i)
        if (S[i].artist && S[i].genre != 0xffff) pairs[np++] = (unsigned long long)S[i].genre << 32 | S[i].artist;
    qsort(pairs, np, sizeof *pairs, by_pair);
    for (k = 0; k < np; ++k)
        if (!k || pairs[k] != pairs[k - 1]) {
            unsigned g = (unsigned)(pairs[k] >> 32);
            ++gcount[g];
            gcount[GENRES + g] += (unsigned)in_set(arts, na, (unsigned)pairs[k]);
        }
    /* 1.4.6: two genres the family tree knows are as close as it says (Deep House and Afro House
     * are; Hip-Hop and Trip-Hop, which only share a word, are not); else, as before, a shared word
     * 0.6; and either way at least the part of the genre's artists who also play the seed's */
    for (unsigned g = 0; g < p->genres; ++g) {
        float r = gs == 0xffff ? (gcount[GENRES + g] ? 0.6f : 0.0f)
                               : 0.8f * (float)gcount[GENRES + g] / ((float)gcount[g] + 1.0f);
        float t = gs != 0xffff ? gt_close(p->gnode[gs], p->gnode[g]) : -1;
        if (g == gs)
            r = 1.0f;
        else if (t >= 0)
            r = t > r ? t : r;
        else if (gs != 0xffff && words_shared(p->gword[gs], p->gword[g]))
            r = r > 0.6f ? r : 0.6f;
        grel[g] = r;
    }
    /* The artists sharing a folder (album) with the seed's artist: features, duets, his
     * compilations; 1.4.6, only a folder of FOLDER_ARTISTS artists or fewer (one mashups folder of
     * 125 artists made 455 artists "related" to one artist) */
    for (i = 0; seed->artist && i < n; ++i)
        if (S[i].album && S[i].artist == seed->artist) albs[nb++] = S[i].album;
    nb = once_each(albs, nb);
    np = 0;
    for (i = 0; nb && i < n; ++i)
        if (S[i].artist && in_set(albs, nb, S[i].album)) pairs[np++] = (unsigned long long)S[i].album << 32 | S[i].artist;
    qsort(pairs, np, sizeof *pairs, by_pair);
    for (k = 0; k < np;) { /* one folder's run: its artists counted, kept when few */
        unsigned e = k, arts_in = 0;
        while (e < np && pairs[e] >> 32 == pairs[k] >> 32) arts_in += e == k || pairs[e] != pairs[e - 1], ++e;
        if (arts_in <= FOLDER_ARTISTS)
            for (unsigned j = k; j < e; ++j)
                if ((unsigned)pairs[j] != seed->artist) rel[nr++] = (unsigned)pairs[j];
        k = e;
    }
    nr = once_each(rel, nr);

    /* How well each song belongs: tags 76% (genre 46, artist 15, year 10, folder 5), sound 24%; one
     * with no sound yet counts as a little unlike. */
    /* 1.4.6: the artists skipped in mixes of the seed's genre, each damped by its skips less half
     * its plays through, both fading by half every two weeks */
    unsigned nsk = 0;
    for (k = 0; p->fam && k < p->nskips; ++k)
        if (p->skips[k].fam == p->fam && p->skips[k].artist) pairs[nsk++] = (unsigned long long)p->skips[k].artist << 32 | k;
    qsort(pairs, nsk, sizeof *pairs, by_pair);
    for (i = 0; i < n; ++i) {
        if (i == sd || S[i].title == seed->title) continue;
        const song_t *x = S + i;
        const ear_t *u = sound(p, i);
        float art = x->artist && x->artist == seed->artist ? 1.0f : in_set(rel, nr, x->artist) ? 0.6f : 0.0f;
        w[i] = (x->genre != 0xffff ? 0.4643f * grel[x->genre] : 0.0f) + 0.15f * art +
               (x->album && x->album == seed->album ? 0.05f : 0.0f) + 0.10f * era_near(x->year, seed->year);
        if (nsk && x->artist) {
            unsigned lo = 0, hi = nsk;
            while (lo < hi) {
                unsigned mid = (lo + hi) / 2;
                if ((unsigned)(pairs[mid] >> 32) < x->artist) lo = mid + 1; else hi = mid;
            }
            if (lo < nsk && (unsigned)(pairs[lo] >> 32) == x->artist) {
                const skip_t *e = p->skips + (unsigned)pairs[lo];
                double fade = p->today && e->day && p->today > e->day ? pow(0.5, (p->today - e->day) / 14.0) : 1.0,
                       net = (e->skips - 0.5 * e->plays) * fade;
                /* one skip is "not now": damped from the second on */
                if (net > 1.5) w[i] *= (float)(pow(0.9, net - 1) > 0.3 ? pow(0.9, net - 1) : 0.3);
            }
        }
        w[i] += 0.2357f * (sv && u ? alike(p->usual, sv, u) : 0.35f);
        order[nw++] = i;
    }
    /* only the best WIDE need an order: a count by score finds about where they end */
    if (nw > WIDE) {
        unsigned bin[256], at = 256, sum = 0, kept = 0;
        memset(bin, 0, sizeof bin);
        for (k = 0; k < nw; ++k) ++bin[(unsigned)(w[order[k]] * 200.0f) & 255];
        while (at && sum < WIDE) sum += bin[--at];
        for (k = 0; k < nw; ++k)
            if (((unsigned)(w[order[k]] * 200.0f) & 255) >= at) order[kept++] = order[k];
        nw = kept;
    }
    sort_base = w;
    qsort(order, nw, sizeof *order, by_base);
    if (nw > WIDE) nw = WIDE;

    /* The pool: the seed, then the best, a title once. 1.4.6: in tiers, never filled with whatever
     * is next: first the songs that belong (a genre at FLOOR or nearer, the seed's artist or a
     * related one); under POOL_MIN of them, a step wider (any nearness); then the rest. */
    pool_t *q = m->p;
    m->n = 0;
    for (int tier = 0; tier < 3 && m->n < POOL; ++tier) {
        if (tier && m->n >= POOL_MIN) break;
        if (tier) p->widened = 1;
        for (k = 0; m->n < POOL && (m->n == 0 || k < nw);) {
            unsigned j = m->n == 0 ? sd : order[k++], t, dup = 0;
            const song_t *x = S + j;
            if (m->n) {
                float g = x->genre != 0xffff ? grel[x->genre] : 0.0f;
                int kin = x->artist && (x->artist == seed->artist || in_set(rel, nr, x->artist));
                int at = g >= FLOOR || kin ? 0 : g > 0 || (x->genre == 0xffff && gs == 0xffff) ? 1 : 2;
                if (at != tier) continue;
            }
            for (t = 1; m->n && t < m->n && !dup; ++t) dup = q[t].title == x->title;
            if (dup) continue;
            pool_t *e = q + m->n++;
            const ear_t *u = sound(p, j);
            e->id = x->id, e->key = x->key, e->artist = x->artist, e->album = x->album, e->title = x->title;
            e->year = x->year;
            e->tag = j == sd ? 1.0f : w[j] < 1 ? w[j] : 1;
            e->gnode = 0xffff;
            if (x->genre != 0xffff) {
                e->ghash = low_hash(FNV_SEED, p->genre[x->genre], ~0u) | 1;
                memcpy(e->gw, p->gword[x->genre], sizeof e->gw);
                e->gnode = p->gnode[x->genre];
            }
            if (j == sd && gs != 0xffff && gs != seed->genre) e->gnode = p->gnode[gs]; /* a format's seed */
            if (u) e->ear = *u, e->heard = 1;
        }
    }
    m->widened = p->widened, m->fam = p->fam, m->usual = p->usual;
    /* the pool's families, their closeness worked out once for the picks */
    m->ng = 0;
    for (k = 0; k < m->n; ++k) {
        unsigned short g = q[k].gnode;
        unsigned c = 0;
        while (c < m->ng && m->gn[c] != g) ++c;
        if (c == m->ng && m->ng < GMAT) m->gn[m->ng++] = g;
        q[k].gi = (unsigned char)(c < m->ng ? c : 0xff);
    }
    for (unsigned a = 0; a < m->ng; ++a)
        for (unsigned b = 0; b < m->ng; ++b) m->gmat[a * GMAT + b] = gt_close(m->gn[a], m->gn[b]);
    ok = 1;
done:
    free(grel), free(w), free(order), free(arts), free(albs), free(rel), free(gcount), free(pairs);
    if (!ok) free(m->p), m->p = 0, m->n = 0;
    return ok;
}

/* ---- picking ---- */

/* The sound of the pool's song a against each of the pool's, 0 to 1, -1 when either has none. Kept for
 * the ROWS songs last asked for: a pick asks for the same few again, and one new one. */
static const float *pool_sound(mixer_t *m, const pool_t *a) {
    unsigned id = (unsigned)(a - m->p) + 1, r = 0;
    for (unsigned i = 0; i < ROWS; ++i) {
        if (m->of[i] == id) {
            m->used[i] = ++m->uses;
            return m->row[i];
        }
        if (m->used[i] < m->used[r]) r = i;
    }
    for (unsigned c = 0; c < m->n; ++c)
        m->row[r][c] = a->heard && m->p[c].heard ? alike(m->usual, &a->ear, &m->p[c].ear) : -1;
    m->of[r] = id, m->used[r] = ++m->uses;
    return m->row[r];
}
/* How well b follows a, s their sound, 0 to 1: sound 57%, genre 33% (the family tree's closeness, else the same
 * name 1 and a shared word 0.6), years apart 10%. 1.4.6: no reward for the same artist or folder
 * as the song before: that reward made two artists take turns. */
static float pool_near(const mixer_t *m, const pool_t *a, const pool_t *b, float s) {
    float g = -1;
    if (a->gi < m->ng && b->gi < m->ng) g = m->gmat[a->gi * GMAT + b->gi];
    if (g < 0)
        g = !a->ghash || !b->ghash ? 0.0f : a->ghash == b->ghash ? 1.0f : words_shared(a->gw, b->gw) ? 0.6f : 0.0f;
    return 0.5684f * (s < 0 ? 0.35f : s) + 0.3316f * g + 0.10f * era_near(a->year, b->year);
}
/* A big jump in tempo (more than about 15%, a half or double tempo the same) */
static int tempo_jump(const pool_t *a, const pool_t *b) {
    if (!a->heard || !b->heard || !a->ear.tempo || !b->ear.tempo) return 0;
    int x = a->ear.tempo - b->ear.tempo;
    if (x < 0) x = -x;
    while (x > 32) x = x > 64 ? x - 64 : 64 - x;
    return x > 13;
}
static int pool_known(const pool_t *x) { return x->hearts >= 4 || x->plays >= 3; }
/* The song k before the next: the last pick for 0, the seed before the first pick, then none. */
static const pool_t *pool_before(const mixer_t *m, unsigned k) {
    return k < m->picks ? m->p + m->pick[m->picks - 1 - k] : k == m->picks ? m->p : (const pool_t *)0;
}

/* Up to max more of the mix's songs' ids into out. Each is scored 40% by how it belongs with the
 * seed and 60% by how it follows the last songs let play (the latest weighing most); hearts lift
 * it or (one heart) all but drop it; about a third known songs (3 plays, or 4-5 hearts); an artist
 * twice in a row damped, three times all but never; an album likewise; a skipped artist damped and
 * after two skips all but dropped; a song nearer the skipped songs' sound than the kept ones'
 * damped; a big tempo jump damped. Picked among the ten best by its score's fourth power, so a mix
 * from the same song is not the same mix twice. */
static unsigned mixer_pick(mixer_t *m, unsigned *out, unsigned max) {
    static const float W[CONTEXT] = { 1.0f, 0.8f, 0.6f, 0.45f, 0.35f };
    static const float H[6] = { 1.0f, 0.05f, 0.7f, 1.0f, 1.1f, 1.15f };
    unsigned made = 0;
    while (made < max && m->picks < PLAN) {
        const pool_t *ctx[CONTEXT], *skip[SKIPS];
        unsigned skart[PLAN], nsa = 0;
        float cw[CONTEXT], cws = 0;
        int nc = 0, ns = 0;
        for (int j = (int)m->picks - 1; j >= 0; --j) {
            const pool_t *y = m->p + m->pick[j];
            if (y->state != MP_SKIPPED) {
                if (nc < CONTEXT) ctx[nc] = y, cw[nc] = W[nc], cws += W[nc], ++nc;
            } else {
                if (ns < SKIPS) skip[ns++] = y;
                if (y->artist) skart[nsa++] = y->artist;
            }
        }
        if (!nc) ctx[0] = m->p, cw[0] = cws = 1, nc = 1;
        const float *cs[CONTEXT], *ss[SKIPS]; /* their sound against the pool */
        for (int q = 0; q < nc; ++q) cs[q] = pool_sound(m, ctx[q]);
        for (int q = 0; q < ns; ++q) ss[q] = pool_sound(m, skip[q]);
        float share = m->picks ? (float)m->known / (float)m->picks : 0.33f;
        const pool_t *last = pool_before(m, 0);
        unsigned top[10];
        float score[10], sum = 0;
        int t = 0;
        for (unsigned c = 1; c < m->n; ++c) {
            const pool_t *x = m->p + c;
            if (x->state != MP_FREE) continue;
            float s = 0;
            for (int q = 0; q < nc; ++q) s += cw[q] * pool_near(m, ctx[q], x, cs[q][c]);
            s = 0.6f * x->tag + 0.4f * s / cws;
            s *= H[x->hearts <= 5 ? x->hearts : 0];
            if (m->picks >= 3 && pool_known(x)) s *= share > 0.5f ? 0.8f : share < 0.25f ? 1.2f : 1.0f;
            if (x->recent) s *= 0.5f; /* played in the last 2 days: later */
            int arun = 0, brun = 0, skips = 0, since = -1;
            for (unsigned k = 0; k < OTHER_EVERY; ++k) {
                const pool_t *y = pool_before(m, k);
                if (!y) break;
                int same = x->artist && y->artist == x->artist;
                if (same && since < 0) since = (int)k;
                if (same && arun == (int)k) ++arun;
                if (x->album && y->album == x->album && brun == (int)k) ++brun;
            }
            /* 1.4.6: artists spaced out, softly: the seed's about one song in five, another once in
             * eight; nearer, the more damped (a small pool still plays: never refused). Three in a
             * row all but never. */
            int seeds = x->artist && x->artist == m->p[0].artist;
            if (since >= 0) {
                float need = seeds ? (float)SEED_EVERY : (float)OTHER_EVERY, f = (float)since / need;
                if (f < 1) s *= 0.05f + 0.95f * f * f;
            }
            if (seeds && (since < 0 || since >= SEED_EVERY)) s *= 1.5f; /* the seed's artist comes back */
            if (arun >= 2) s *= 0.02f;
            s *= brun >= 2 ? 0.2f : brun ? 0.7f : 1.0f;
            for (unsigned k = 0; x->artist && k < nsa; ++k) skips += skart[k] == x->artist;
            s *= skips >= 2 ? 0.03f : skips ? 0.6f : 1.0f;
            if (ns && x->heard) {
                float near_skip = 0, near_kept = 0;
                for (int q = 0; q < ns; ++q) {
                    if (ss[q][c] > near_skip) near_skip = ss[q][c];
                }
                for (int q = 0; q < nc; ++q) {
                    if (cs[q][c] > near_kept) near_kept = cs[q][c];
                }
                if (near_skip > near_kept) s *= 0.6f;
            }
            if (tempo_jump(last, x)) s *= 0.8f;
            /* 1.4.6: an artist's best song only among the ten, so the choice is between artists
             * and a catalogue of 400 songs doesn't win by its size */
            int same = -1;
            for (int q = 0; x->artist && q < t && same < 0; ++q)
                if (m->p[top[q]].artist == x->artist) same = q;
            if (same >= 0) {
                if (s <= score[same]) continue;
                for (int q = same; q + 1 < t; ++q) top[q] = top[q + 1], score[q] = score[q + 1];
                --t;
            }
            int at = t < 10 ? t : 9;
            if (t == 10 && s <= score[9]) continue;
            for (; at > 0 && score[at - 1] < s; --at) top[at] = top[at - 1], score[at] = score[at - 1];
            top[at] = c, score[at] = s;
            if (t < 10) ++t;
        }
        if (!t) break;
        for (int q = 0; q < t; ++q) score[q] = score[q] * score[q] * score[q] * score[q], sum += score[q];
        m->rng ^= m->rng << 13, m->rng ^= m->rng >> 17, m->rng ^= m->rng << 5;
        float roll = (float)(m->rng >> 8) / 16777216.0f * sum;
        int pick = 0;
        for (; pick < t - 1 && roll >= score[pick]; ++pick) roll -= score[pick];
        pool_t *x = m->p + top[pick];
        x->state = MP_PICKED;
        m->pick[m->picks++] = (unsigned short)top[pick];
        m->known += (unsigned)pool_known(x);
        out[made++] = x->id;
    }
    return made;
}
/* The pool's song with listen_key key (not the seed), or 0. */
static unsigned mixer_find(const mixer_t *m, unsigned key) {
    for (unsigned c = 1; m && c < m->n; ++c)
        if (m->p[c].key == key) return c;
    return 0;
}
