/* Start Mix (Q2 Core 1.3.9): what a streaming service's song radio does, worked out on the device
 * itself. A song's hold menu starts a mix from it: that song plays (or plays on), and
 * songs that belong with it are put next in the queue, FIRST of them at once and MORE each time the
 * last one put there starts, up to PLAN songs. Worked out on a library of about
 * 15,000 songs: the genre, the folder a song is filed in (its album tag) and
 * the artist say who belongs; the sound says which of those come first and in what order. Each
 * next song is chosen near the seed and near the song before it, so the mix drifts instead of
 * jumping. An artist may repeat; one is only damped once it starts to take the mix over.
 *
 * The sound is ear.h's numbers, kept on the card in MIX_FILE by the last two parts of the path and
 * worked out by a program of its own (ear.c) when Analyze Songs is started (analyze.c): nothing is
 * analyzed by itself but the one song a mix starts from. A song with none yet is judged on its tags
 * alone, so a mix works the day it is installed. */
#include "navigation.h"
#include "ear.h"

#define PLAN 200  /* a mix's songs, about 12 hours */
#define FIRST 15  /* put next as it starts */
#define MORE 10   /* and as the last of those starts: picked then, so skips so far steer them */
#define MIX_SETTLE_MS 1500u /* a song plays this long before the queue grows after it: past the
                             * skip's Bluetooth gap (docs/internals.md, Bluetooth AAC: under 0.5 s) */
#define SEED_MS 15000u /* the longest wait for the seed's sound as a mix starts; past it the tags alone */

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
} mx __attribute__((section(".scratch")));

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

/* The mix's worker: the library's tags, the songs' sounds, the seed heard now if the table has none,
 * then the pool. The UI's next pass takes it (mix_poll). */
static void *plan_thread(void *unused) {
    (void)unused;
    plan_t *p = calloc(1, sizeof *p);
    mixer_t *m = calloc(1, sizeof *m);
    unsigned size = 0;
    int found = 0;
    char *blob = ear_table(&size);
    unsigned sksize = 0, gtsize = 0;
    skip_t *skips = read_all(SKIP_FILE, SK_SLOTS * sizeof *skips, &sksize); /* written whole, renamed */
    void *gt = read_all(GENRE_FILE, 1u << 20, &gtsize); /* the genre families, this plan's alone */
    gt_set(gt, gtsize);
    if (p && m) {
        p->usual = EAR_USUAL;
        if (blob) {
            const prof_head_t *head = (const prof_head_t *)(void *)blob;
            p->tab = (const prof_t *)(const void *)(head + 1), p->tabn = size;
            if (head->usual > 0) p->usual = head->usual;
        }
        p->seed = -1, p->seed_path = mx.seed;
        p->skips = skips, p->nskips = skips ? sksize / (unsigned)sizeof *skips : 0, p->today = today();
        if (era_sql("select id,songer,album,style,year,name,fileurl from songtable where " MUSIC_WHERE,
                    plan_row, p) &&
            !p->fail && p->seed >= 0) {
            found = 1;
            if (p->s[p->seed].prof < 0) p->seed_heard = ear_song(mx.seed, &p->seed_ear, SEED_MS);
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
    analyze_poll(now);
}
