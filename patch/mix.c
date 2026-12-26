/* Start Mix (Q2 Core 1.3.9): what a streaming service's song radio does, worked out on the device
 * itself. A song's hold menu starts a mix from it: that song plays (or plays on), and
 * songs that belong with it are put next in the queue, FIRST of them at once and MORE each time the
 * last one put there starts, up to PLAN songs. Worked out on a library of about
 * 15,000 songs: the genre, the folder a song is filed in (its album tag) and
 * the artist say who belongs; the sound says which of those come first and in what order. Each
 * next song is chosen near the seed and near the song before it, so the mix drifts instead of
 * jumping. An artist may repeat; one is only damped once it starts to take the mix over.
 *
 * The sound is a profile of DIMS numbers a song (Q2 Mixtape's 13 MFCC means and 13 spreads over 30
 * seconds from its middle, heard here by the same method, and six more: dynamics, how busy and how
 * punchy its onsets are, tempo, how clear the pulse is, the bass's share), kept on the card in
 * MIX_FILE by the last two parts of the path, so a PC can make the file for a whole library
 * (tools/mixprof.py) and the Q2 hears only what is new: on a worker at the lowest priority, while
 * a cable powers it. A song with no profile yet is judged on its tags alone, so a mix works the
 * day it is installed. */
#include "navigation.h"

#define MIX_DIR "/mnt/mmc/.mix"
#define MIX_FILE MIX_DIR "/profiles"
#define MIX_MAGIC "Q2MIX1\0" /* and its NUL: 8 bytes, then the records, ascending by key */
#define MIX_FFMPEG "/usr/bin/ffmpeg"
#define PCM_SEED "/tmp/q2-mix-seed.pcm" /* the planner's own, the pass's another: both may run */
#define PCM_PASS "/tmp/q2-mix.pcm"
#define DIMS 32
#define TEMPO 29   /* log2(bpm / 120) * 64, 0 unknown: a half or double tempo counts as the same */
#define NONE (-128) /* v[0] of a song heard with nothing to profile (silence, too short, unreadable) */
#define MIX_SONGS 100000u
#define MIX_MAX (8u + MIX_SONGS * (unsigned)sizeof(prof_t))
#define PLAN 200  /* a mix's songs, about 12 hours */
#define FIRST 15  /* put next as it starts */
#define MORE 10   /* and as the last of those starts: picked then, so skips so far steer them */
#define MIX_SETTLE_MS 1500u /* a song plays this long before the queue grows after it: past the
                             * skip's Bluetooth gap (docs/internals.md, Bluetooth AAC: under 0.5 s) */
#define SIGMA 30000.0f /* the sound gap a tenth of the measured library is within, for a typical seed */
#define SEED_MS 15000u /* ffmpeg's longest on the seed as a mix starts; past it the tags alone */
#define PASS_MS 90000u /* ... and on a song of the pass over new ones */

typedef struct {
    unsigned long long key; /* FNV-1a 64 of "folder/file name" */
    signed char v[DIMS];    /* each number's distance from MEAN in 1/32 of SPREAD */
} prof_t;

/* The scales, measured on a library of about 15,000 songs (mixprof.py stats);
 * fixed, so a profile means the same whichever machine made it and however the library grows. */
static const float MEAN[DIMS] = { 24.101f, 1.8627f, 2.2509f, 0.41834f, 1.2966f, 1.382f, 1.2931f, 1.1873f, 0.96584f, 0.21123f, 0.28599f, -0.24938f, 0.054445f, 13.336f, 8.8337f, 6.2862f, 5.1702f, 4.5081f, 4.1614f, 3.8342f, 3.5978f, 3.4749f, 3.2865f, 3.1904f, 3.1036f, 2.981f, 1.0123f, 10.355f, 15.006f, 115.98f, 0.51053f, 0.63114f };
static const float SPREAD[DIMS] = { 13.884f, 7.3041f, 4.1117f, 3.0938f, 2.4779f, 2.1378f, 1.8333f, 1.6804f, 1.5003f, 1.3842f, 1.4188f, 1.2788f, 1.2026f, 4.9076f, 2.7472f, 1.6751f, 1.2866f, 1.0191f, 0.9095f, 0.78515f, 0.71965f, 0.70574f, 0.66434f, 0.66242f, 0.6384f, 0.62658f, 0.3584f, 3.2145f, 7.1012f, 25.571f, 0.19786f, 0.23035f };

enum { MIX_OFF, MIX_PLANNING, MIX_ON };
static struct {
    unsigned plan[PLAN]; /* the mix's songs' ids, in order; next: the first not yet queued */
    unsigned plan_n, next;
    struct mixer *mixer, *fresh; /* the playing mix's pool; the worker's new one, for mix_poll */
    unsigned cur_key, cur_pool; /* the playing song: listen_key's, its place in the pool (0 none) */
    int cur_sec, cur_total, cur_settle;
    unsigned cur_at; /* when the playing song changed: the queue grows only once it has settled */
    int spent; /* the pool has no more songs */
    unsigned at_hash; /* the queue's song the next ones go after: the seed, then the last put */
    unsigned loads;   /* playback_loads when it began: another queue's load ends the mix */
    unsigned checked;
    int state, found;
    volatile int planned;
    char seed[1024];
    char cur_name[160]; /* the playing song's artist and title, for the log's skips */
    int cut;            /* started on the playing song: the queue after it goes as the mix begins */
    /* the pass that hears new songs */
    volatile int l_running, l_cancel, l_exited, l_pid;
    unsigned l_gen, l_at; /* library_gen + 1 of the last whole pass; the last look */
    int l_failed;         /* the file couldn't be written: no more passes until a restart */
} mx __attribute__((section(".scratch")));

int chapter_kill(int pid, int sig); /* chapters.c: demo imports no kill */

/* ---- hearing a song ---- */

#define RATE 22050
#define FRAME 1024
#define MELS 26
#define CEPS 13
#define HOPS 2048
#define STAGES 10
#define PI 3.14159265358979323846
#define EULER 2.718281828459045
#define LN2 0.6931471805599453
typedef struct {
    float win[FRAME], re[FRAME], im[FRAME], frac[FRAME / 2 + 1], dct[CEPS][MELS], flux[HOPS];
    float wr[STAGES], wi[STAGES];
    double ac[256];
    signed char seg[FRAME / 2 + 1];
} hear_t;
static double root(double v) { return v > 0 ? pow(v, 0.5) : 0; } /* demo imports no sqrt */

static void fft(hear_t *w) {
    float *re = w->re, *im = w->im;
    for (int i = 1, j = 0; i < FRAME; ++i) {
        int bit = FRAME >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i];
            re[i] = re[j], re[j] = t;
            t = im[i], im[i] = im[j], im[j] = t;
        }
    }
    for (int len = 2, s = 0; len <= FRAME; len <<= 1, ++s) {
        float wr = w->wr[s], wi = w->wi[s];
        for (int i = 0; i < FRAME; i += len) {
            float cr = 1, ci = 0;
            for (int k = 0, h = len / 2; k < h; ++k) {
                float ur = re[i + k], ui = im[i + k];
                float vr = re[i + k + h] * cr - im[i + k + h] * ci;
                float vi = re[i + k + h] * ci + im[i + k + h] * cr;
                re[i + k] = ur + vr, im[i + k] = ui + vi;
                re[i + k + h] = ur - vr, im[i + k + h] = ui - vi;
                float t = cr * wr - ci * wi;
                ci = cr * wi + ci * wr, cr = t;
            }
        }
    }
}
/* n samples of 22,050 Hz mono into the DIMS numbers f; 0 when there is too little sound to tell.
 * The research's prof.c (frames of 1024 half overlapping, Hann, 26 mel bands from 100 Hz to 8 kHz,
 * log, DCT-II c1..c13, frames under -60 dBFS skipped), number for number. */
static int hear_numbers(hear_t *w, const short *x, unsigned n, float *f) {
    if (n < FRAME) return 0;
    double edge[MELS + 2], lo = log(1 + 100 / 700.0), hi = log(1 + 8000 / 700.0);
    for (int i = 0; i < MELS + 2; ++i)
        edge[i] = 700 * (pow(EULER, lo + (hi - lo) * i / (MELS + 1)) - 1);
    for (int i = 0; i < FRAME; ++i) w->win[i] = (float)(0.5 - 0.5 * cos(2 * PI * i / (FRAME - 1)));
    for (int k = 0; k <= FRAME / 2; ++k) {
        double hz = (double)k * RATE / FRAME;
        w->seg[k] = -1;
        for (int s = 0; s <= MELS; ++s)
            if (hz >= edge[s] && hz < edge[s + 1]) {
                w->seg[k] = (signed char)s;
                w->frac[k] = (float)((hz - edge[s]) / (edge[s + 1] - edge[s]));
            }
    }
    for (int c = 0; c < CEPS; ++c)
        for (int m = 0; m < MELS; ++m) w->dct[c][m] = (float)cos(PI * (c + 1) * (m + 0.5) / MELS);
    for (int s = 0; s < STAGES; ++s) {
        double a = -2 * PI / (double)(2 << s);
        w->wr[s] = (float)cos(a), w->wi[s] = (float)sin(a);
    }
    double sum[CEPS], sq[CEPS], lev = 0, lev2 = 0, bass = 0, all = 0;
    float prev[MELS];
    memset(sum, 0, sizeof sum), memset(sq, 0, sizeof sq), memset(prev, 0, sizeof prev);
    int have = 0;
    unsigned frames = 0, voiced = 0;
    for (unsigned at = 0; at + FRAME <= n && frames < HOPS; at += FRAME / 2, ++frames) {
        float mel[MELS], total = 0;
        double power = 0;
        memset(mel, 0, sizeof mel);
        w->flux[frames] = 0;
        for (int i = 0; i < FRAME; ++i) power += (double)x[at + i] * x[at + i];
        if (power / FRAME < 1074) continue; /* under -60 dBFS */
        for (int i = 0; i < FRAME; ++i) w->re[i] = (float)x[at + i] * w->win[i] / 32768.0f, w->im[i] = 0;
        fft(w);
        for (int k = 0; k <= FRAME / 2; ++k) {
            float p = w->re[k] * w->re[k] + w->im[k] * w->im[k];
            int s = w->seg[k];
            all += p;
            if (k && k * (double)RATE / FRAME < 150) bass += p;
            if (s < 0) continue;
            if (s < MELS) mel[s] += w->frac[k] * p;           /* rising side of filter s */
            if (s > 0) mel[s - 1] += (1 - w->frac[k]) * p;    /* falling side of the one before */
        }
        for (int m = 0; m < MELS; ++m) total += mel[m];
        double level = log(total + 1e-12);
        lev += level, lev2 += level * level;
        float floor_ = 1e-30f + total * 1e-6f;
        for (int m = 0; m < MELS; ++m) mel[m] = (float)log(mel[m] + floor_);
        if (have)
            for (int m = 0; m < MELS; ++m)
                if (mel[m] > prev[m]) w->flux[frames] += mel[m] - prev[m];
        memcpy(prev, mel, sizeof prev), have = 1;
        for (int c = 0; c < CEPS; ++c) {
            float v = 0;
            for (int m = 0; m < MELS; ++m) v += w->dct[c][m] * mel[m];
            sum[c] += v, sq[c] += (double)v * v;
        }
        ++voiced;
    }
    if (voiced < 10 || voiced * 5 < frames) return 0;
    for (int c = 0; c < CEPS; ++c) {
        double mean = sum[c] / voiced;
        f[c] = (float)mean, f[CEPS + c] = (float)root(sq[c] / voiced - mean * mean);
    }
    double fm = 0, fv = 0;
    for (unsigned i = 0; i < frames; ++i) fm += w->flux[i];
    fm /= frames;
    for (unsigned i = 0; i < frames; ++i) fv += (w->flux[i] - fm) * (w->flux[i] - fm);
    /* the tempo: the onsets' autocorrelation, 50 to 210 beats a minute, leaning to 120 */
    double fps = (double)RATE / (FRAME / 2), r0 = fv > 0 ? fv : 1, bestv = -1e9, bpm = 0, clear = 0;
    int lo_lag = (int)(fps * 60 / 210), hi_lag = (int)(fps * 60 / 50);
    memset(w->ac, 0, sizeof w->ac);
    for (int lag = lo_lag - 1; lag <= hi_lag + 1 && lag < 256 && lag < (int)frames; ++lag) {
        double a = 0;
        for (unsigned i = 0; i + (unsigned)lag < frames; ++i)
            a += (w->flux[i] - fm) * (w->flux[i + (unsigned)lag] - fm);
        w->ac[lag] = a / r0;
    }
    for (int lag = lo_lag; lag <= hi_lag && lag + 1 < 256 && lag + 1 < (int)frames; ++lag) {
        double b = 60 * fps / lag, lean = log(b / 120) / LN2,
               v = w->ac[lag] * pow(EULER, -0.5 * lean * lean / (0.9 * 0.9));
        if (v > bestv && w->ac[lag] >= w->ac[lag - 1] && w->ac[lag] >= w->ac[lag + 1]) {
            double den = w->ac[lag - 1] - 2 * w->ac[lag] + w->ac[lag + 1],
                   off = den != 0 ? 0.5 * (w->ac[lag - 1] - w->ac[lag + 1]) / den : 0;
            bestv = v, bpm = 60 * fps / (lag + off), clear = w->ac[lag];
        }
    }
    double loud = lev / voiced;
    f[26] = (float)root(lev2 / voiced - loud * loud);
    f[27] = (float)fm, f[28] = (float)root(fv / frames);
    f[29] = (float)bpm, f[30] = (float)clear, f[31] = (float)(all > 0 ? bass / all : 0);
    return 1;
}
/* path's profile into v: 1 heard; 0 nothing to profile (v marked NONE, so it isn't tried again); -1
 * ffmpeg never ran to its own end (killed by a stop, no memory, no fork), so nothing is known.
 * Stock ffmpeg decodes 30 seconds from the middle (the length is TagLib's, as durations.c) to pcm,
 * in RAM; slot, when given, holds its pid for the stop's kill. An ffmpeg still running after
 * limit_ms is killed and the song marked NONE: a file it hangs on must not hold a pass, or a mix's
 * start, for ever. */
static int hear_file(const char *path, const char *pcm, signed char *v, volatile int *slot,
                     unsigned limit_ms) {
    void *file = ogg_tags(path, 0) ? 0 : taglib_file_new(path, 1);
    void *props = file ? taglib_file_audioproperties(file) : (void *)0;
    int sec = props ? ((int (*)(void *))(*(void ***)props)[3])(props) : 0; /* AudioProperties::length() */
    if (file) taglib_file_free(file);
    char ss[16];
    tk_snprintf(ss, sizeof ss, "%d", sec > 30 ? (sec - 30) / 2 : 0);
    unlink(pcm);
    int pid = fork(), status = -1;
    if (!pid) {
        child_oom_first();
        execl(MIX_FFMPEG, MIX_FFMPEG, "-nostdin", "-v", "quiet", "-ss", ss, "-t", "30", "-i", path,
              "-map", "0:a:0", "-ac", "1", "-ar", "22050", "-f", "s16le", "-y", pcm, (char *)0);
        child_exit(127);
    }
    if (slot) __atomic_store_n(slot, pid, __ATOMIC_RELEASE);
    unsigned began = (unsigned)time_now_ms();
    int late = 0;
    while (pid > 0) { /* WNOHANG, so its time can be watched */
        int got = waitpid(pid, &status, 1);
        if (got == pid) break;
        if (got < 0 && *__errno_location() != 4) { /* not EINTR: nothing to wait for */
            status = -1;
            break;
        }
        if (!late && (unsigned)time_now_ms() - began > limit_ms) late = 1, chapter_kill(pid, 9);
        usleep(20000);
    }
    if (slot) __atomic_store_n(slot, 0, __ATOMIC_RELEASE);
    memset(v, 0, DIMS);
    v[0] = NONE;
    if (pid <= 0 || (status & 0x7f) || ((status >> 8) & 0xff) == 127) {
        unlink(pcm);
        return late ? 0 : -1;
    }
    unsigned size = 0;
    short *x = read_all(pcm, 31 * RATE * 2, &size);
    unlink(pcm);
    hear_t *w = x ? calloc(1, sizeof *w) : (hear_t *)0;
    float f[DIMS];
    int heard = w && hear_numbers(w, x, size / 2, f);
    free(w), free(x);
    if (!heard) return 0;
    for (int k = 0; k < DIMS; ++k) {
        double q = k == TEMPO ? (f[k] > 0 ? log(f[k] / 120) / LN2 * 64 : 0)
                              : ((double)f[k] - MEAN[k]) / SPREAD[k] * 32;
        int r = (int)(q < 0 ? q - 0.5 : q + 0.5);
        v[k] = (signed char)(r < -127 ? -127 : r > 127 ? 127 : r);
    }
    return 1;
}

/* ---- the plan ---- */

#include "mix_plan.inc"

/* ---- 1.4.6: skips remembered between mixes, the mix log ---- */

#define GENRE_FILE "/usr/share/q2-genres.bin" /* tools/genres.py's, put there by the build */
#define SKIP_FILE "/mnt/data/q2-mix-skips"
#define SK_SLOTS 2048 /* 32 KB */
#define HIST_FILE "/mnt/data/q2-history" /* foryou.c's: when, listen_key, 8 bytes a play */
#define MIX_LOG "/mnt/mmc/Reports/mix-log.txt"
#define MIX_LOG_MAX 262144
static skip_t *sk; /* the UI thread's copy, read at the first skip */
static unsigned sk_dirty;
static unsigned today(void) {
    long long t = wall_time();
    return t > (long long)CLOCK_SET ? (unsigned)(t / 86400) : 0;
}
static void sk_save(void) {
    if (sk && sk_dirty && blob_io(SKIP_FILE, SKIP_FILE ".tmp", sk, SK_SLOTS * sizeof *sk, 1)) sk_dirty = 0;
}
/* artist skipped (or played through: only an artist already noted is counted) in a mix of fam */
static void sk_note(unsigned fam, unsigned artist, int skipped) {
    if (!fam || !artist) return;
    if (!sk) {
        if (!(sk = calloc(SK_SLOTS, sizeof *sk))) return;
        unsigned size = 0;
        void *old = read_all(SKIP_FILE, SK_SLOTS * sizeof *sk, &size);
        if (old) memcpy(sk, old, size), free(old);
    }
    unsigned i = 0, free_at = SK_SLOTS, old_at = 0;
    for (; i < SK_SLOTS && !(sk[i].fam == fam && sk[i].artist == artist); ++i) {
        if (!sk[i].fam && free_at == SK_SLOTS) free_at = i;
        if (sk[i].day < sk[old_at].day) old_at = i;
    }
    if (i == SK_SLOTS) {
        if (!skipped) return;
        i = free_at < SK_SLOTS ? free_at : old_at;
        memset(sk + i, 0, sizeof *sk);
        sk[i].fam = fam, sk[i].artist = artist;
    }
    if (skipped && sk[i].skips < 60000) ++sk[i].skips;
    if (!skipped && sk[i].plays < 60000) ++sk[i].plays;
    sk[i].day = today();
    if (++sk_dirty >= 8) sk_save();
}
/* Reports/mix-log.txt: each mix's seed, each song it queues, each skip (to read why a mix went
 * where it went). Test builds only (build.py --logs). */
static void mix_log(const char *fmt, const char *a, const char *b, const char *c) {
    if (!Q2CORE_LOGS || !card_mounted() || file_size(MIX_LOG) >= MIX_LOG_MAX) return;
    char line[512];
    int k = tk_snprintf(line, sizeof line, fmt, a ? a : "", b ? b : "", c ? c : "");
    if (k <= 0) return;
    mkdir("/mnt/mmc/Reports", 0755);
    int fd = open(MIX_LOG, 0x80109, 0644); /* O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC */
    if (fd < 0) return;
    write(fd, line, (unsigned)(k < (int)sizeof line ? k : (int)sizeof line - 1));
    close(fd);
}

/* select id, songer, album, style, year, name, fileurl */
static int plan_row(void *ctx, int n, char **v, char **c) {
    plan_t *p = ctx;
    (void)c;
    if (n != 7 || !v[0] || !v[6]) return ((plan_t *)ctx)->fail;
    return plan_add(p, (unsigned)atoi(v[0]), v[1], v[2], v[3], v[4], v[5], v[6]);
}

/* The mix's worker: the library's tags, the profiles, the seed heard now if the table has none,
 * then the pool. The UI's next pass takes it (mix_poll). */
static void *plan_thread(void *unused) {
    (void)unused;
    plan_t *p = calloc(1, sizeof *p);
    mixer_t *m = calloc(1, sizeof *m);
    unsigned size = 0;
    int found = 0;
    char *blob = read_all(MIX_FILE, MIX_MAX, &size);
    unsigned sksize = 0, gtsize = 0;
    skip_t *skips = read_all(SKIP_FILE, SK_SLOTS * sizeof *skips, &sksize); /* written whole, renamed */
    void *gt = read_all(GENRE_FILE, 1u << 20, &gtsize); /* the genre families, this plan's alone */
    gt_set(gt, gtsize);
    if (p && m) {
        if (blob && size >= 8 && !memcmp(blob, MIX_MAGIC, 8))
            p->tab = (const prof_t *)(void *)(blob + 8), p->tabn = (size - 8) / (unsigned)sizeof(prof_t);
        p->seed = -1, p->seed_path = mx.seed;
        p->skips = skips, p->nskips = skips ? sksize / (unsigned)sizeof *skips : 0, p->today = today();
        if (era_sql("select id,songer,album,style,year,name,fileurl from songtable where " MUSIC_WHERE,
                    plan_row, p) &&
            !p->fail && p->seed >= 0) {
            found = 1;
            if (p->s[p->seed].prof < 0)
                p->seed_heard = hear_file(mx.seed, PCM_SEED, p->seedv, 0, SEED_MS) > 0;
            pool_make(p, m);
        }
        for (unsigned i = 0; i < p->genres; ++i) free(p->genre[i]);
        free(p->s);
    }
    gt_set(0, 0);
    free(blob), free(p), free(skips), free(gt);
    if (m && !m->p) free(m), m = 0;
    if (m) m->rng = ((unsigned)time_now_ms() ^ m->p[0].id ^ 0x9e3779b9u) | 1;
    mx.fresh = m, mx.found = found;
    __atomic_store_n(&mx.planned, 1, __ATOMIC_RELEASE);
    return 0;
}

/* ---- the queue ---- */

/* A queue row's identity: its file and CUE start. Not rec_hash, which takes in the tags, and a
 * row's tags are filled in as its song starts (card_tags). */
static unsigned row_hash(void *r) {
    const char *path = P(r, REC_PATH);
    return low_hash(FNV_SEED, path ? path : "", ~0u) ^ (unsigned)I(r, REC_CUE_START);
}

/* The plan's next count songs put at the queue's end; 1 when some went. 1.4.6: whatever song
 * plays (before, the queue grew only while the last song put there played: one quick skip of it,
 * or a later row picked in Up Next, and the mix never grew again). */
static int mix_extend(unsigned count) {
    unsigned at, n, k;
    void *r = queue_now(&at, &n), *q = P(mcl_pdeqplaylist, 0);
    if (!r || !q || playback_loads != mx.loads || airplayGetFlag() == 2) return 0;
    /* picked now, not at the start: the skips so far steer them */
    if (mx.mixer && mx.plan_n - mx.next < count && mx.plan_n < PLAN) {
        unsigned want = count - (mx.plan_n - mx.next), room = PLAN - mx.plan_n;
        unsigned got = mixer_pick(mx.mixer, mx.plan + mx.plan_n, want < room ? want : room);
        mx.plan_n += got;
        if (got < want) mx.spent = 1;
    }
    if (mx.plan_n >= PLAN) mx.spent = 1;
    k = mx.plan_n - mx.next;
    if (k > count) k = count;
    const unsigned *ids = mx.plan + mx.next;
    void *got = k ? songs_by_id(ids, k) : (void *)0, *add = song_list();
    /* songs_by_id's rows come in the library's order: back into the plan's */
    for (unsigned i = 0; got && add && i < k; ++i)
        for (unsigned j = 0; j < deque_size(got); ++j)
            if ((unsigned)I(deque_at(got, j), REC_ID) == ids[i]) {
                _deque_push_back(add, deque_at(got, j));
                break;
            }
    mx.next += k;
    int some = add && deque_size(add);
    if (some) {
        mx.at_hash = row_hash(deque_at(add, deque_size(add) - 1));
        for (unsigned i = 0; i < deque_size(add); ++i) {
            void *a = deque_at(add, i);
            mix_log("  + %s - %s%s\n", P(a, REC_ARTIST), P(a, REC_TITLE), "");
        }
        playback_queue_insert(q, add, 0);
    }
    if (got) deque_destroy(got);
    if (add) deque_destroy(add);
    return some;
}
/* The hold menu's Start Mix on r: r plays now, alone (playing: it is the playing song and plays
 * on; 1.4.6: the queue after it goes, the mix is the queue, as a radio's), in order, and
 * the worker plans what follows. */
void mix_start(void *r, int playing) {
    const char *path = r ? P(r, REC_PATH) : (const char *)0;
    if (!path || !*path || strlen(path) >= sizeof mx.seed) {
        toast("Mix Not Available");
        return;
    }
    if (mx.state == MIX_PLANNING) return; /* its own notice is still up */
    tk_snprintf(mx.seed, sizeof mx.seed, "%s", path);
    unsigned hash = row_hash(r), at, n;
    if (!playing) {
        if (check_forbid_play_no_headset(0)) return;
        void *one = song_list();
        if (!one) return;
        _deque_push_back(one, r);
        play_folder(one, 0, 0xf001); /* r may be the old queue's own row: not read past here */
        deque_destroy(one);
    }
    playback_set(0, 0); /* Shuffle: Off, so the mix plays in its order */
    mx.cut = playing; /* the queue after it goes once the mix has songs (mix_poll), not if it fails */
    void *now = queue_now(&at, &n);
    if (now) mix_log("== Start Mix: %s - %s%s\n", P(now, REC_ARTIST), P(now, REC_TITLE), "");
    mx.at_hash = now ? row_hash(now) : hash;
    mx.loads = playback_loads;
    mx.plan_n = mx.next = 0;
    mx.planned = 0;
    mixer_free(mx.mixer); /* the mix before, if one still played */
    mx.mixer = 0, mx.spent = 0, mx.cur_key = mx.cur_pool = 0;
    unsigned long tid;
    if (pthread_create(&tid, 0, plan_thread, 0)) {
        toast("Couldn't Start the Mix");
        return;
    }
    pthread_detach(tid);
    mx.state = MIX_PLANNING;
    toast("Starting Mix\xe2\x80\xa6");
}

/* Autoplay's questions (autoplay.c): a mix is planning or putting songs; the queue is a mix's,
 * no other loaded since it began. */
int mix_active(void) { return mx.state != MIX_OFF; }
int mix_planning(void) { return mx.state == MIX_PLANNING; }
int mix_owns_queue(void) { return mx.loads && playback_loads == mx.loads; }

/* ---- the pass that hears new songs ---- */

typedef struct {
    char **path;
    unsigned n, cap;
    const prof_t *tab;
    unsigned tabn;
    int fail;
} todo_t;
static int todo_row(void *ctx, int n, char **v, char **c) {
    todo_t *t = ctx;
    (void)c;
    if (n != 1 || !v[0] || v[0][0] != '/' || t->fail || t->n >= MIX_SONGS) return t->fail;
    if (prof_find(t->tab, t->tabn, prof_key(v[0]))) return 0;
    if (t->n == t->cap) {
        unsigned cap = t->cap ? t->cap * 2 : 1024;
        char **grown = realloc(t->path, cap * sizeof *grown);
        if (!grown) return t->fail = 1;
        t->path = grown, t->cap = cap;
    }
    if (!(t->path[t->n] = strdup(v[0]))) return t->fail = 1;
    ++t->n;
    return 0;
}
/* buf (the magic, then n records, the last fresh of them unsorted) sorted and written whole. */
static int listen_save(char *buf, unsigned n) {
    qsort(buf + 8, n, sizeof(prof_t), by_key);
    mkdir(MIX_DIR, 0755);
    return card_space(MIX_DIR) && blob_io(MIX_FILE, MIX_FILE ".tmp", buf, 8 + n * (unsigned)sizeof(prof_t), 1);
}
/* Every library song the file has no record for is heard, the file written again every 32 songs
 * and at the end. A stop (USB storage, a scan, the cable out, Standby, power off) kills the ffmpeg
 * running and keeps what was heard. */
static void *listen_thread(void *unused) {
    (void)unused;
    thread_lower(1);
    unsigned gen = library_gen + 1, size = 0, n = 0, fresh = 0, i = 0;
    char *blob = read_all(MIX_FILE, MIX_MAX, &size), *buf = 0;
    todo_t t;
    memset(&t, 0, sizeof t);
    if (blob && size >= 8 && !memcmp(blob, MIX_MAGIC, 8)) n = (size - 8) / (unsigned)sizeof(prof_t);
    if (n) t.tab = (const prof_t *)(void *)(blob + 8), t.tabn = n;
    int stopped = 0, ok = era_sql("select fileurl from songtable where " MUSIC_WHERE, todo_row, &t) && !t.fail &&
             (buf = calloc(8 + (n + t.n + 1) * sizeof(prof_t), 1));
    if (ok) {
        prof_t *tab = (prof_t *)(void *)(buf + 8);
        memcpy(buf, MIX_MAGIC, 8);
        if (n) memcpy(tab, blob + 8, n * sizeof *tab);
        for (; i < t.n && !stopped; ++i) {
            prof_t rec;
            int twice = 0;
            memset(&rec, 0, sizeof rec);
            rec.key = prof_key(t.path[i]);
            for (unsigned j = n - fresh; j < n; ++j) twice |= tab[j].key == rec.key;
            if (!twice && !prof_find(tab, n - fresh, rec.key) && /* a CUE's tracks: one file */
                hear_file(t.path[i], PCM_PASS, rec.v, &mx.l_pid, PASS_MS) >= 0) {
                tab[n++] = rec;
                if (++fresh == 32) {
                    if (!listen_save(buf, n)) mx.l_failed = stopped = 1;
                    fresh = 0;
                }
                usleep(100000);
            }
            stopped |= __atomic_load_n(&mx.l_cancel, __ATOMIC_ACQUIRE);
        }
        if (fresh && !listen_save(buf, n)) mx.l_failed = stopped = 1;
        /* the whole library looked at: no pass until it changes (a song ffmpeg died on waits too) */
        if (!stopped) mx.l_gen = gen;
    }
    for (unsigned j = 0; j < t.n; ++j) free(t.path[j]);
    free(t.path), free(buf), free(blob);
    __atomic_store_n(&mx.l_exited, 1, __ATOMIC_RELEASE);
    return 0;
}
static void listen_cancel(void) {
    __atomic_store_n(&mx.l_cancel, 1, __ATOMIC_RELEASE);
    int pid = __atomic_load_n(&mx.l_pid, __ATOMIC_ACQUIRE);
    if (pid > 0) chapter_kill(pid, 9);
}
/* USB storage taking the card, Standby and a clean end: the pass ends first, its ffmpeg killed.
 * bounded: 3 seconds at most (the numbers of a song just decoded take one or two on a Q2). */
void mix_stop(int bounded) {
    if (!mx.l_running) return;
    for (int i = 0; i < (bounded ? 300 : 1000) && !__atomic_load_n(&mx.l_exited, __ATOMIC_ACQUIRE); ++i) {
        listen_cancel(); /* again: its next ffmpeg may have started since */
        usleep(10000);
    }
    if (__atomic_load_n(&mx.l_exited, __ATOMIC_ACQUIRE)) mx.l_running = 0;
}
/* A pass starts a minute after power-on, and after each library update, while a cable powers the
 * Q2: hearing 10,000 songs is hours of work the battery shouldn't pay for. Standby is held off
 * while one runs (it unmounts the card), as a song-lengths pass holds it. */
/* A cable is in, or the card has MIX_DIR/anytime (an empty file: hear on the battery too; also how
 * the emulator, which has no cable, runs a pass). */
static int listen_powered(void) { return g_usbdet_value || !access(MIX_DIR "/anytime", 0); }
static void listen_poll(unsigned now) {
    if (mx.l_running) {
        if (__atomic_load_n(&mx.l_exited, __ATOMIC_ACQUIRE))
            mx.l_running = 0;
        else if (library_scanning() || !listen_powered() || navigator_window_is_exist("usbmode_page"))
            listen_cancel();
        else
            reset_poweroptions_timer(1, 1, 0);
        return;
    }
    if (now < 60000 || now - mx.l_at < 15000) return;
    mx.l_at = now;
    if (mx.l_failed || mx.l_gen == library_gen + 1 || mx.state == MIX_PLANNING || library_scanning() ||
        navigator_window_is_exist("usbmode_page") || !card_mounted() || !listen_powered())
        return;
    unsigned long tid;
    mx.l_cancel = mx.l_exited = 0;
    if (pthread_create(&tid, 0, listen_thread, 0)) return;
    pthread_detach(tid);
    mx.l_running = 1;
}

/* The pool's hearts (ratings.c's, 5 for My Fav) and play counts (navigation.c's), read on the UI
 * thread, which owns both. */
static void mix_known(mixer_t *m) {
    unsigned *keys = calloc(m->n + 1, sizeof *keys);
    unsigned char *h = calloc(m->n + 1, 1);
    for (unsigned c = 0; keys && c < m->n; ++c) keys[c] = m->p[c].key;
    if (keys && h) {
        rate_keys(keys, m->n, h);
        for (unsigned c = 0; c < m->n; ++c) m->p[c].hearts = h[c];
    }
    free(keys), free(h);
    plays_load(0);
    for (int i = 0; i < PLAYS_SLOTS; ++i)
        if (st.plays[i].key)
            for (unsigned c = 0; c < m->n; ++c)
                if (m->p[c].key == st.plays[i].key) m->p[c].plays = st.plays[i].n < 255 ? (unsigned char)st.plays[i].n : 255;
    /* 1.4.6: the songs played in the last two days (the history's), later in the mix */
    long long now = wall_time();
    unsigned size = 0, *hist = now > (long long)CLOCK_SET ? read_all(HIST_FILE, 20064u * 8u, &size) : (unsigned *)0;
    unsigned nh = size / 8, nr = 0;
    for (unsigned i = 0; hist && i < nh; ++i)
        if (hist[2 * i] && (long long)hist[2 * i] + 2 * 86400 >= now) hist[nr++] = hist[2 * i + 1];
    if (nr) {
        qsort(hist, nr, sizeof *hist, by_gap);
        for (unsigned c = 1; c < m->n; ++c) m->p[c].recent = (unsigned char)in_set(hist, nr, m->p[c].key);
    }
    free(hist);
}
/* The mix's song that was playing, if it went by early: a skip. Not yet half heard, nor 2 minutes,
 * and more than 5 seconds from its end. The time is read only after a poll on the new song, so
 * the song before's time never counts for it. */
static void mix_heard(void) {
    unsigned at, n;
    int sec = 0, total = 0;
    void *r = queue_now(&at, &n);
    if (!r || !mx.mixer) return;
    unsigned key = listen_key(r);
    if (key != mx.cur_key) {
        if (mx.cur_pool && mx.cur_total > 0 && mx.cur_sec + 5 < mx.cur_total && mx.cur_sec * 2 < mx.cur_total &&
            mx.cur_sec < 120) {
            mx.mixer->p[mx.cur_pool].state = MP_SKIPPED;
            sk_note(mx.mixer->fam, mx.mixer->p[mx.cur_pool].artist, 1); /* 1.4.6: remembered */
            mix_log("  skipped: %s%s%s\n", mx.cur_name, "", "");
        } else if (mx.cur_pool && mx.cur_total > 0) {
            sk_note(mx.mixer->fam, mx.mixer->p[mx.cur_pool].artist, 0);
        }
        const char *a = P(r, REC_ARTIST), *t = P(r, REC_TITLE);
        tk_snprintf(mx.cur_name, sizeof mx.cur_name, "%s - %s", a ? a : "", t ? t : "");
        mx.cur_key = key, mx.cur_pool = mixer_find(mx.mixer, key);
        mx.cur_sec = mx.cur_total = 0, mx.cur_settle = 1;
        mx.cur_at = (unsigned)time_now_ms();
        return;
    }
    if (mx.cur_settle) {
        mx.cur_settle = 0;
        return;
    }
    if (player_playtime_and_length(&sec, &total) >= 0 && total > 0) mx.cur_sec = sec, mx.cur_total = total;
}
/* Every UI pass (system.c power_poll): a finished pool's first songs picked and queued; the next
 * ones as the last one queued starts; the mix over when another queue loads or the pool is spent. */
void mix_poll(void) {
    unsigned now = (unsigned)time_now_ms(), at, n;
    if (now - mx.checked < 300) return;
    mx.checked = now;
    if (mx.state == MIX_PLANNING && __atomic_load_n(&mx.planned, __ATOMIC_ACQUIRE)) {
        mx.state = MIX_OFF;
        mx.mixer = mx.fresh, mx.fresh = 0;
        int quiet = !usable() || g_poweroff_state;
        if (mx.mixer) mix_known(mx.mixer);
        if (!mx.found) {
            if (!quiet) toast("Song Not in Library");
        } else if (!mx.mixer || mx.mixer->n < 2) {
            if (!quiet) toast("No Similar Songs Found");
        } else {
            char line[64];
            tk_snprintf(line, sizeof line, "%u", mx.mixer->n);
            mix_log("  pool %s songs%s%s\n", line, mx.mixer->widened ? ", widened (few songs of its genre)" : "", "");
            if (mx.cut && playback_loads == mx.loads) playback_queue_cut();
            mx.cut = 0;
            if (mix_extend(FIRST)) {
                mx.state = MIX_ON;
                if (!quiet) toast("Mix Started");
            }
        }
    } else if (mx.state == MIX_ON) {
        void *r = queue_now(&at, &n);
        if (playback_loads != mx.loads || (mx.spent && mx.next >= mx.plan_n))
            mx.state = MIX_OFF;
        else {
            mix_heard();
            /* 1.4.6: more once 3 or fewer songs are left after the playing one, whichever it is.
             * Not while the song is starting: a database read and a queue change then could
             * stretch the gap a Bluetooth headset hears at a song change */
            if (r && n - 1 - at <= 3 && now - mx.cur_at >= MIX_SETTLE_MS) mix_extend(MORE);
        }
    }
    if (mx.state == MIX_OFF && mx.mixer) mixer_free(mx.mixer), mx.mixer = 0, sk_save();
    listen_poll(now);
}
