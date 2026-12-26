/* Files' folder rows: how many entries a folder's own page would list ("20 Items"). A row asks as it is painted and
 * shows nothing until the number is known; one worker reads one directory at a time, the row asked for last first, so
 * neither the list nor a paint ever waits for the card. The numbers are kept while the page lives.
 * What counts is what toolsLoadDirectory (0x5d8734) lists, with ringnav_audio_extension's additions (playback.c):
 * folders but the hidden and the system's own; songs, videos, pictures and playlists, or any file with Hide System
 * Files off; a file with a CUE sheet as the sheet's tracks.
 * ponytail: an SACD .iso counts as one, where stock may list its tracks: that means parsing the disc image. */
#include "coverflow.h"
#include "neo.h"

#define FC_WANTS 8 /* a page shows six rows */
#define FC_KEPT 256
#define FC_PATH 1024
#define FC_CUES 32
int hide_sys(void);                                         /* navigation.c */
int photo_ext(const char *ext), video_ext(const char *ext); /* navigation.c, videos.c */

typedef struct {
    int lock[6]; /* MIPS glibc's zeroed mutex */
    struct {
        unsigned key, stamp; /* stamp 0: free */
        int hide;            /* Hide System Files, read by the UI thread */
        char path[FC_PATH];
    } want[FC_WANTS];
    struct {
        unsigned key; /* 0: free */
        int n;        /* FC_UNREAD: the folder can't be opened */
        int old, fresh;
    } kept[FC_KEPT];
    unsigned stamp, next;
    volatile unsigned visit; /* the page's: a count begun for one that is gone stops */
    volatile unsigned made;
    int running;
} fc_t;
static fc_t *fc __attribute__((section(".scratch")));

static unsigned fc_key(const char *path) { return fnv(FNV_SEED, (const unsigned char *)path) | 1; }

static int mode_is(const char *path, unsigned mode) { /* scan_folders.c's */
    unsigned s[36];
    return !__xstat(3, path, s) && (s[5] & 0170000) == mode;
}
/* The sheet's tracks, 1 when it names none (stock then lists the file itself). */
static int fc_tracks(const char *sheet) {
    static const char word[] = "TRACK ";
    char buf[1024];
    int fd = open(sheet, 0), n = 0, at = 0, got; /* at: how much of the word this line has shown, -1 for another line */
    if (fd < 0) return 1;
    while ((got = read(fd, buf, sizeof buf)) > 0)
        for (int i = 0; i < got; ++i) {
            char c = buf[i];
            if (c == '\n' || c == '\r')
                at = 0;
            else if (at >= 0 && !(!at && (c == ' ' || c == '\t'))) {
                at = c == word[at] ? at + 1 : -1;
                if (at == (int)sizeof word - 1) ++n, at = -1;
            }
        }
    close(fd);
    return n ? n : 1;
}
/* A file's row: 1 a listed file, 2 a song, which a CUE sheet may stand for. */
static int fc_file(const char *name, int hide) {
    if (name[0] == '.' && name[1] == '_') return 0;
    unsigned len = (unsigned)strlen(name);
    const char *ext = strrchr(name, '.');
    unsigned tail = ext ? (unsigned)strlen(ext) : 0;
    char rec[REC_SIZE] = { 0 };
    I(rec, REC_TYPE) = 8, P(rec, REC_PATH) = (void *)(long)name;
    if (tail == 4 || tail == 5) { /* stock reads four or five characters, never fewer */
        if (!playback_video(rec)) return 2;
        if (video_ext(ext) || photo_ext(ext)) return 1;
        if (!strcasecmp(ext, ".m3u") || !strcasecmp(ext, ".m3u8")) return 1;
    }
    return !hide && len >= 4;
}
static int fc_folder(const char *name) {
    static const char skip[] = "lost+found\0System Volume Information\0RECYCLER\0$RECYCLE.BIN\0lockscreenimage\0";
    if (name[0] == '.') return 0;
    for (const char *s = skip; *s; s += strlen(s) + 1)
        if (!strcmp(name, s)) return 0;
    return 1;
}
/* name's hash without its last suffix */
static unsigned fc_stem(const char *name) {
    const char *dot = strrchr(name, '.');
    unsigned h = FNV_SEED;
    for (const char *s = name; *s && s != dot; ++s) h = (h ^ (unsigned char)*s) * 16777619u;
    return h;
}
/* The folder read once, twice when it holds CUE sheets: they may come after the songs they are of. */
static int fc_read(const char *path, int hide, unsigned visit) {
    unsigned cue[FC_CUES], cues = 0, seen = 0;
    char file[FC_PATH + 260];
    int n = 0;
    if (!strcmp(path, "/mnt/mmc/Android/data") || !strcmp(path, "/mnt/usb/Android/data")) return 0;
    for (int sheets = 0; sheets < 2; ++sheets) {
        void *dir = opendir(path);
        if (!dir) return FC_UNREAD;
        n = 0;
        for (struct dirent *e; n < FC_MOST && (e = readdir(dir));) {
            const char *name = e->d_name;
            int kind = e->d_type;
            if (!(++seen & 31) && fc->visit != visit) break;
            if (!kind) {
                tk_snprintf(file, sizeof file, "%s/%s", path, name);
                kind = mode_is(file, 0040000) ? 4 : mode_is(file, 0100000) ? 8 : 0;
            }
            if (kind == 4) {
                n += fc_folder(name);
                continue;
            }
            if (kind != 8) continue;
            const char *ext = strrchr(name, '.');
            if (!sheets && ext && !strcasecmp(ext, ".cue") && cues < FC_CUES) cue[cues++] = fc_stem(name);
            int is = fc_file(name, hide);
            if (is == 2 && sheets) {
                unsigned stem = fc_stem(name);
                for (unsigned i = 0; i < cues; ++i) {
                    if (cue[i] != stem) continue;
                    tk_snprintf(file, sizeof file, "%s/%s", path, name);
                    char *dot = strrchr(file, '.');
                    for (const char *s = ".cue\0.CUE\0.Cue\0"; dot && *s; s += 5) {
                        memcpy(dot, s, 5);
                        if (access(file, 0)) continue;
                        n += fc_tracks(file) - 1;
                        break;
                    }
                    cue[i] = 0; /* one file a sheet */
                    break;
                }
            }
            n += is != 0;
        }
        closedir(dir);
        if (!cues) break;
    }
    return n < FC_MOST ? n : FC_MOST;
}

static void *fc_worker(void *unused) {
    static char path[FC_PATH] __attribute__((section(".scratch"))); /* one worker at a time */
    for (;;) {
        int pick = -1;
        pthread_mutex_lock(fc->lock);
        for (int i = 0; i < FC_WANTS; ++i)
            if (fc->want[i].stamp && (pick < 0 || fc->want[i].stamp > fc->want[pick].stamp)) pick = i;
        if (pick < 0) {
            fc->running = 0;
            pthread_mutex_unlock(fc->lock);
            return 0;
        }
        unsigned key = fc->want[pick].key, visit = fc->visit;
        int hide = fc->want[pick].hide;
        memcpy(path, fc->want[pick].path, sizeof path);
        pthread_mutex_unlock(fc->lock);
        int n = fc_read(path, hide, visit);
        pthread_mutex_lock(fc->lock);
        if (visit == fc->visit) {
            unsigned at = fc->next;
            for (unsigned i = 0; i < FC_KEPT; ++i)
                if (fc->kept[i].key == key) at = i;
            if (at == fc->next) fc->next = (at + 1) % FC_KEPT;
            if (fc->kept[at].key != key || fc->kept[at].n != n) fc->kept[at].fresh = 1;
            fc->kept[at].key = key, fc->kept[at].n = n, fc->kept[at].old = 0;
            if (fc->want[pick].key == key) fc->want[pick].stamp = 0; /* not taken for another meanwhile */
            ++fc->made;
        }
        pthread_mutex_unlock(fc->lock);
    }
}

/* The number of entries in the folder at path, FC_MOST for that many or more; FC_UNREAD while it isn't known, and then
 * it is counted. */
int folder_count(const char *path) {
    unsigned len = path ? (unsigned)strlen(path) : 0;
    if (!len || len >= FC_PATH || (!fc && !(fc = calloc(1, sizeof *fc)))) return FC_UNREAD;
    unsigned key = fc_key(path);
    int n = FC_UNREAD, hide = hide_sys(), start = 0;
    pthread_mutex_lock(fc->lock);
    int known = 0;
    for (int i = 0; i < FC_KEPT && !known; ++i)
        if (fc->kept[i].key == key) n = fc->kept[i].n, known = 1 + fc->kept[i].old;
    if (known != 1) { /* not counted, or its page was open since */
        int at = 0;
        for (int i = 0; i < FC_WANTS; ++i) {
            if (fc->want[i].stamp && fc->want[i].key == key) {
                at = i;
                break;
            }
            if (fc->want[i].stamp < fc->want[at].stamp) at = i; /* a free one, else the one asked for longest ago */
        }
        fc->want[at].key = key, fc->want[at].hide = hide, fc->want[at].stamp = ++fc->stamp;
        memcpy(fc->want[at].path, path, len + 1);
        if ((start = !fc->running)) fc->running = 1;
    }
    pthread_mutex_unlock(fc->lock);
    unsigned long tid;
    if (start) {
        if (pthread_create(&tid, 0, fc_worker, 0)) {
            pthread_mutex_lock(fc->lock);
            fc->running = 0;
            pthread_mutex_unlock(fc->lock);
        } else
            pthread_detach(tid);
    }
    return n;
}
/* How many folders were counted so far: a change says a row on show may have its number now. */
unsigned folder_counts_made(void) { return fc ? fc->made : 0; }
/* The folder's number came, or moved, since this was last asked. */
int folder_count_fresh(const char *path) {
    unsigned key = path && fc ? fc_key(path) : 0;
    int fresh = 0;
    if (!key) return 0;
    pthread_mutex_lock(fc->lock);
    for (int i = 0; i < FC_KEPT; ++i)
        if (fc->kept[i].key == key) fresh = fc->kept[i].fresh, fc->kept[i].fresh = 0;
    pthread_mutex_unlock(fc->lock);
    return fresh;
}
/* The folder's page is open, where files are deleted and renamed: its number shows on, and is counted again when its
 * row is next painted. */
void folder_count_again(const char *path) {
    unsigned key = path && fc ? fc_key(path) : 0;
    if (!key) return;
    pthread_mutex_lock(fc->lock);
    for (int i = 0; i < FC_KEPT; ++i)
        if (fc->kept[i].key == key) fc->kept[i].old = 1;
    pthread_mutex_unlock(fc->lock);
}
/* Files closed. */
void folder_counts_drop(void) {
    if (!fc) return;
    pthread_mutex_lock(fc->lock);
    ++fc->visit;
    for (int i = 0; i < FC_WANTS; ++i) fc->want[i].stamp = 0;
    memset(fc->kept, 0, sizeof fc->kept);
    pthread_mutex_unlock(fc->lock);
}
