/* What the song analyzer (ear.c, a program of its own) and Start Mix (mix.c, analyze.c) share. */
#ifndef Q2_EAR_H
#define Q2_EAR_H

#define EAR_PROGRAM "/usr/bin/q2ear"
#define EAR_DATA "/usr/share/q2-ear.bin"
#define MIX_DIR "/mnt/mmc/.mix"
#define MIX_FILE MIX_DIR "/analysis" /* on the card; "profiles" beside it is 2.0.1's, left alone */
#define MIX_MAGIC "Q2MIX2\0"         /* and its NUL: 8 bytes */
#define MIX_SONGS 100000u
#define EAR_SIDE 64   /* a song is two sets of this many numbers, each of length EAR_FULL */
#define EAR_FULL 200
#define EAR_HEARD 1   /* an answer's state: described */
#define EAR_NOTHING 2 /* silent, too short or not music ffmpeg reads: not tried again */
#define EAR_LENGTH 3  /* not an MP3 libmad reads: asked again with its length in seconds, ffmpeg decodes it */
#define EAR_NONE (-128)

typedef struct {
    signed char v[2 * EAR_SIDE]; /* v[0] EAR_NONE: heard, with nothing to describe */
    short near[2]; /* 256 / the root of its usual distance to the 12 songs nearest it, each set; 0 not known yet */
    signed char tempo, pad[3]; /* log2(bpm / 120) * 64, 0 unknown */
} ear_t;
typedef struct {
    int state;
    ear_t ear;
} ear_answer_t;
typedef struct {
    ear_t ear;
    unsigned long long key; /* prof_key of its path */
} prof_t;
/* The file: this, then the records, ascending by key */
typedef struct {
    char magic[8];
    float usual;      /* the gap a tenth of this library is within, for a typical song; 0 not known yet */
    unsigned song_ms; /* how long a song took in the last run, all lanes together; 0 not known yet */
    unsigned spare[4];
} prof_head_t;
_Static_assert(sizeof(ear_t) == 136 && sizeof(prof_t) == 144 && sizeof(prof_head_t) == 32, "the card's file");

/* For songs and libraries whose own are not known yet: the middle ones of a library of many kinds */
#define EAR_NEAR_0 366
#define EAR_NEAR_1 283
#define EAR_USUAL 17400.0f

/* Distance between two songs, 10,000 a unit: each set's own, over how far each of the two is from its neighbours, so a
 * song near everything counts as near none in particular; the first set 60%, the second 40%. */
static inline unsigned ear_gap(const ear_t *a, const ear_t *b) {
    int x = EAR_FULL * EAR_FULL, y = x;
    for (int k = 0; k < EAR_SIDE; ++k) x -= a->v[k] * b->v[k], y -= a->v[EAR_SIDE + k] * b->v[EAR_SIDE + k];
    return (unsigned)(2e4f / (EAR_FULL * EAR_FULL * 65536.0f) *
                      (0.6f * (float)(x > 0 ? x : 0) * (float)(a->near[0] * b->near[0]) +
                       0.4f * (float)(y > 0 ? y : 0) * (float)(a->near[1] * b->near[1])));
}

/* ---- the table ---- */

/* FNV-1a 64 of "folder/file name": a library moved to another card keeps its analysis */
static inline unsigned long long prof_key(const char *path) {
    const char *a = path;
    while (*a) ++a;
    for (int slashes = 0; a > path; --a)
        if (a[-1] == '/' && ++slashes == 2) break;
    unsigned long long h = 0xcbf29ce484222325ull;
    for (; *a; ++a) h = (h ^ (unsigned char)*a) * 0x100000001b3ull;
    return h;
}
static inline const prof_t *prof_find(const prof_t *tab, unsigned n, unsigned long long key) {
    unsigned lo = 0, hi = n;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        if (tab[mid].key < key)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < n && tab[lo].key == key ? tab + lo : 0;
}

/* analyze.c */
char *ear_table(unsigned *n);                                  /* MIX_FILE read whole, its n records; 0 none */
int ear_song(const char *path, ear_t *out, unsigned limit_ms); /* one song heard now; 1 when it was */
#endif
