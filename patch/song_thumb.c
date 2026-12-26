/* Q2 Core 1.3.2: a song row's own picture. A row took its album's cover, one for
 * the album's name, but an album can be a folder of singles (hundreds of songs under one
 * name, each with its own picture): a row showed the placeholder, or another song's
 * picture, until its song played. Here a song has a thumbnail of its own embedded picture, made
 * once by one worker as its row comes on show and kept on the card (ST_DIR/<the path's key>.jpg; an
 * empty file is "no picture", as Cover Flow's cache marks an album). Refresh Cover Flow empties it.
 * The UI thread asks (song_thumb) and the worker makes; the slots between them are under one lock.
 * ponytail: keyed by the path alone, so a file replaced under the same name keeps its old picture
 * until Refresh Cover Flow; the newest ST_SLOTS asked-for rows are made, the rest when shown again. */
#include "coverflow.h"

#define ST_DIR ART_DIR "/songs"
#define ST_SIDE 96
#define ST_SLOTS 24
#define ST_PATH 600
int photo_ext(const char *ext), video_ext(const char *ext); /* navigation.c, videos.c */

typedef struct {
    int lock[6]; /* MIPS glibc's zeroed mutex */
    struct {
        unsigned key, stamp; /* stamp 0: free */
        char path[ST_PATH];
    } slot[ST_SLOTS];
    unsigned stamp;
    volatile unsigned made; /* thumbnails and markers written so far */
    volatile int running, ready, space;
} st_t;
static st_t *st __attribute__((section(".scratch")));

static char *st_file(char *out, unsigned key, const char *suffix) {
    tk_snprintf(out, 512, ST_DIR "/%08x.jpg%s", key, suffix);
    return out;
}

/* One song's thumbnail, written to .tmp and renamed; an empty file when it has no picture. Stock's
 * reader takes MP3, FLAC, M4A and the rest; an Ogg's picture is ffmpeg's, as is one too large for
 * stock (art_refused), which would restart the Q2 (grid_cover's rules). */
static void st_make(const char *track, unsigned key) {
    char dst[512], tmp[512];
    if (access(track, 0)) return; /* storage gone: no marker */
    st_file(dst, key, ""), st_file(tmp, key, ".tmp");
    unsigned refused = art_refused;
    const char *dot = strrchr(track, '.');
    int ok = 0, still = dot && (photo_ext(dot) || video_ext(dot)); /* Files' picture, or a video's first frame */
    if (!still) {
        pthread_mutex_lock((void *)parse_cover_mutex);
        pthread_mutex_lock((void *)g_playcover_mutex);
        ok = toolsGetAlbumCover(track, tmp, ST_SIDE, ST_SIDE) == 1;
        pthread_mutex_unlock((void *)g_playcover_mutex);
        pthread_mutex_unlock((void *)parse_cover_mutex);
    }
    unsigned kills = ff_kills, left = FF_WAIT_MS;
    if (!ok && (still || refused != art_refused ||
                (dot && (!strcasecmp(dot, ".opus") || !strcasecmp(dot, ".ogg")))))
        ok = ff_thumb(track, tmp, ST_SIDE, ST_SIDE, &left);
    if (ok && !rename(tmp, dst)) return;
    unlink(tmp);
    if (kills != ff_kills || access(track, 0)) return;
    void *f = fopen(dst, "w");
    if (f) fclose(f);
}

static void *st_worker(void *unused) {
    char path[ST_PATH];
    for (;;) {
        int pick = -1;
        unsigned key = 0;
        pthread_mutex_lock(st->lock);
        for (int i = 0; i < ST_SLOTS; ++i) /* the newest asked for: the rows on show now */
            if (st->slot[i].stamp && (pick < 0 || st->slot[i].stamp > st->slot[pick].stamp)) pick = i;
        if (pick < 0) {
            st->running = 0;
            pthread_mutex_unlock(st->lock);
            return 0;
        }
        memcpy(path, st->slot[pick].path, sizeof path);
        key = st->slot[pick].key;
        pthread_mutex_unlock(st->lock);
        st_make(path, key);
        pthread_mutex_lock(st->lock);
        if (st->slot[pick].key == key) st->slot[pick].stamp = 0; /* not taken for another meanwhile */
        pthread_mutex_unlock(st->lock);
        ++st->made;
    }
}

/* The song at path: 1 with its thumbnail's url ("file://...") in url, of at least 600 bytes; 0 when
 * it has no picture of its own; -1 when it is not made yet, and ask is whether to have it made. */
int song_thumb(const char *path, char *url, int ask) {
    char file[512];
    if (!path || !*path) return 0;
    unsigned key = fnv(FNV_SEED, (const unsigned char *)path);
    st_file(file, key, "");
    if (!access(file, 0)) {
        if (file_size(file) <= 0) return 0;
        tk_snprintf(url, ST_PATH, "file://%s", file);
        return 1;
    }
    if (!ask || strlen(path) >= ST_PATH) return -1;
    if (!st && !(st = calloc(1, sizeof *st))) return -1;
    if (!st->ready) {
        mkdir(ART_DIR, 0755), mkdir(ST_DIR, 0755);
        st->space = card_space(ST_DIR);
        st->ready = 1;
    }
    if (!st->space) return -1; /* a full card: the placeholder */
    pthread_mutex_lock(st->lock);
    int at = -1, old = 0;
    for (int i = 0; i < ST_SLOTS; ++i) {
        if (st->slot[i].stamp && st->slot[i].key == key) { /* asked already: now the newest */
            at = i;
            break;
        }
        if (!st->slot[i].stamp) {
            if (at < 0) at = i;
        } else if (st->slot[i].stamp < st->slot[old].stamp || !st->slot[old].stamp)
            old = i;
    }
    if (at < 0) at = old; /* full: the one asked for longest ago gives way */
    st->slot[at].key = key;
    st->slot[at].stamp = ++st->stamp ? st->stamp : ++st->stamp;
    memcpy(st->slot[at].path, path, strlen(path) + 1);
    int start = !st->running;
    if (start) st->running = 1;
    pthread_mutex_unlock(st->lock);
    if (start) {
        unsigned long tid;
        if (pthread_create(&tid, 0, st_worker, 0)) {
            pthread_mutex_lock(st->lock);
            st->running = 0;
            pthread_mutex_unlock(st->lock);
        } else
            pthread_detach(tid);
    }
    return -1;
}

/* How many the worker has finished: a change says the rows on show may have theirs now. */
unsigned song_thumb_made(void) { return st ? st->made : 0; }

/* Refresh Cover Flow: every thumbnail and marker goes (a file the worker is writing fails its
 * rename and is made again when next shown). */
void song_thumb_clear(void) {
    void *dir = opendir(ST_DIR);
    for (struct dirent *e; dir && (e = readdir(dir));) {
        char path[600];
        snprintf(path, sizeof(path), ST_DIR "/%s", e->d_name);
        unlink(path); /* "." and ".." fail harmlessly */
    }
    if (dir) closedir(dir);
    neo_thumbs_drop();
}
