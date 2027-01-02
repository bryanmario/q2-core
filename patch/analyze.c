/* Analyze Songs: every library song with no record in MIX_FILE yet is heard, for Start Mix (mix.c). Only ever started by the
 * person, from Settings, Library, or from Quick Settings' card, which offers it while a cable is in; stopped from either.
 *
 * The hearing is q2ear's (ear.c), a program of its own, LANES of them at once, one a core, each given BATCH songs a start.
 * They run at the lowest priority for the cores and the card, so the player and its pages go first, and are the first to go
 * when memory runs out. A song that ends the program or that it hangs on is marked as nothing to describe and not tried
 * again; one it was killed on (memory) is left for the next start. What is heard is written to the card every SAVE_EVERY
 * songs and at every end, so a stop, by the person or by the card or the power going, loses at most the last few. */
#include "navigation.h"
#include "ear.h"

int chapter_kill(int pid, int sig); /* chapters.c: demo imports no kill */

enum { LANES = 2, BATCH = 8, SAVE_EVERY = 200, FILE_MOVED = 40 /* seconds, for a length nobody knows */ };
#define HANG_MS 60000u    /* no song done for this long: it hangs on that one */
#define GUESS_MS 600u     /* a song's time until a run has measured it */
#define LOW_BATTERY 10    /* percent, with no cable: it stops */
#define LANE_ROOM 32768u  /* KB of memory a second lane needs free */

enum { ASK_ALL, ASK_STOPPED, ASK_KILLED, ASK_BROKE, ASK_UNABLE }; /* why a program ended */
enum { END_NONE, END_DONE, END_STOPPED, END_FAILED };              /* how a run did */

static struct {
    volatile int running, cancel, quick, exited, end;
    volatile int pid[LANES];
    volatile unsigned done, total;
    unsigned began, song_ms; /* song_ms: the file's, 0 never measured */
    int cable;               /* started with one in: out again, it stops */
    /* the count of songs with no record, worked out when something shows it */
    volatile int counting, counted, none; /* none: the last count found no library, or an empty one */
    volatile unsigned left;
    unsigned counted_gen, asked, tried; /* library_gen + 1 it was of; when it was last asked for, and begun */
    void *row; /* Settings, Library's label */
    int shown; /* what it shows, as row_state gives it */
    unsigned looked;
} an __attribute__((section(".scratch")));

/* ---- the table and the program ---- */

char *ear_table(unsigned *n) {
    unsigned size = 0;
    char *blob = read_all(MIX_FILE, sizeof(prof_head_t) + MIX_SONGS * (unsigned)sizeof(prof_t), &size);
    *n = 0;
    if (!blob || size < sizeof(prof_head_t) || memcmp(blob, MIX_MAGIC, 8)) {
        free(blob);
        return 0;
    }
    prof_t *p = (prof_t *)(void *)(blob + sizeof(prof_head_t));
    *n = (size - (unsigned)sizeof(prof_head_t)) / (unsigned)sizeof *p;
    for (unsigned i = 0; i < *n; ++i) /* heard in a run that ended in a hurry */
        if (!p[i].ear.near[0]) p[i].ear.near[0] = EAR_NEAR_0, p[i].ear.near[1] = EAR_NEAR_1;
    return blob;
}
static int by_key(const void *a, const void *b) {
    unsigned long long x = ((const prof_t *)a)->key, y = ((const prof_t *)b)->key;
    return (x > y) - (x < y);
}
static int stopping(void) { return __atomic_load_n(&an.cancel, __ATOMIC_ACQUIRE); }

/* q2ear a b, until it ends: why it did. slot holds its pid for a stop (0: nothing stops it). file, when given, grows by an
 * answer a song: no growth for limit_ms ends it. */
static int ear_run(const char *a, const char *b, volatile int *slot, const char *file, unsigned limit_ms) {
    int pid = fork(), status = 0, hung = 0;
    if (!pid) {
        child_oom_first();
        execl(EAR_PROGRAM, EAR_PROGRAM, a, b, (char *)0);
        child_exit(127);
    }
    if (pid < 0) return ASK_UNABLE;
    if (slot) __atomic_store_n(slot, pid, __ATOMIC_RELEASE);
    unsigned moved = (unsigned)time_now_ms();
    long size = 0;
    for (;;) { /* WNOHANG, so its time can be watched */
        int got = waitpid(pid, &status, 1);
        if (got == pid) break;
        if (got < 0 && *__errno_location() != 4) { /* not EINTR: nothing to wait for */
            status = 0x100;
            break;
        }
        long now = file ? file_size(file) : 0;
        if (now > size) size = now, moved = (unsigned)time_now_ms();
        if (!hung && (unsigned)time_now_ms() - moved > limit_ms) hung = 1, chapter_kill(pid, 9);
        if (slot && stopping()) chapter_kill(pid, 9); /* one started as the stop came */
        usleep(30000);
    }
    if (slot) __atomic_store_n(slot, 0, __ATOMIC_RELEASE);
    if (hung) return ASK_BROKE;
    if (slot && stopping()) return ASK_STOPPED;
    if (status & 0x7f) return (status & 0x7f) == 9 ? ASK_KILLED : ASK_BROKE;
    return status ? ASK_UNABLE : ASK_ALL;
}
/* n songs heard by one program: their answers into a, how many it gave; why: how it ended. id names its files. */
static unsigned ear_ask(int id, volatile int *slot, char *const *path, const int *sec, unsigned n, ear_answer_t *a,
                        unsigned limit_ms, int *why) {
    char in[32], out[32], number[16];
    unsigned room = 1, at = 0, size = 0;
    *why = ASK_UNABLE;
    tk_snprintf(in, sizeof in, "/tmp/q2-ear-%d.in", id);
    tk_snprintf(out, sizeof out, "/tmp/q2-ear-%d.out", id);
    for (unsigned i = 0; i < n; ++i) room += strlen(path[i]) + 1 + (unsigned)sizeof number;
    char *list = calloc(room, 1);
    if (!list) return 0;
    for (unsigned i = 0; i < n; ++i) {
        unsigned k = strlen(path[i]) + 1;
        at += (unsigned)tk_snprintf(list + at, sizeof number, "%d", sec[i]) + 1;
        memcpy(list + at, path[i], k);
        at += k;
    }
    void *f = fopen(in, "wb");
    int ok = f && fwrite(list, at, 1, f) == 1;
    if (f && fclose(f)) ok = 0;
    free(list);
    f = ok ? fopen(out, "wb") : (void *)0; /* the last one's answers go */
    if (!f) return 0;
    fclose(f);
    *why = ear_run(in, out, slot, out, limit_ms);
    void *got = read_all(out, n * (unsigned)sizeof *a, &size);
    size = got ? size / (unsigned)sizeof *a : 0;
    memset(a, 0, n * sizeof *a);
    if (size) memcpy(a, got, size * sizeof *a);
    free(got);
    if (*why == ASK_ALL && size < n) *why = ASK_BROKE;
    return size;
}
/* An MP3 needs no length (its own table and libmad's read it); any other file's is TagLib's, and one TagLib can't tell
 * is heard near its start. */
static int is_mp3(const char *path) {
    unsigned n = strlen(path);
    return n > 4 && !strcasecmp(path + n - 4, ".mp3");
}
static int song_seconds(const char *path) {
    void *file = ogg_tags(path, 0) ? 0 : taglib_file_new(path, 1);
    void *props = file ? taglib_file_audioproperties(file) : (void *)0;
    int sec = props ? ((int (*)(void *))(*(void ***)props)[3])(props) : 0; /* AudioProperties::length() */
    if (file) taglib_file_free(file);
    return sec > 0 ? sec : FILE_MOVED;
}
int ear_song(const char *path, ear_t *out, unsigned limit_ms) {
    ear_answer_t a;
    char *one[1] = { (char *)path };
    int sec = is_mp3(path) ? 0 : song_seconds(path), why;
    unsigned got = ear_ask(LANES, 0, one, &sec, 1, &a, limit_ms, &why);
    if (got && a.state == EAR_LENGTH && !sec) {
        sec = song_seconds(path);
        got = ear_ask(LANES, 0, one, &sec, 1, &a, limit_ms, &why);
    }
    if (!got || a.state != EAR_HEARD) return 0;
    *out = a.ear;
    out->near[0] = EAR_NEAR_0, out->near[1] = EAR_NEAR_1;
    return 1;
}

/* ---- what is left to hear ---- */

typedef struct {
    unsigned long long key;
    char *path; /* 0 when only counting */
} song_t;
typedef struct {
    song_t *s;
    unsigned n, cap, tabn;
    const prof_t *tab;
    int count, fail, seen; /* seen: the library has songs */
} todo_t;
static int todo_row(void *ctx, int n, char **v, char **c) {
    todo_t *t = ctx;
    (void)c;
    if (n != 1 || !v[0] || v[0][0] != '/' || t->fail || t->n >= MIX_SONGS) return t->fail;
    t->seen = 1;
    unsigned long long key = prof_key(v[0]);
    if (prof_find(t->tab, t->tabn, key)) return 0;
    if (t->n == t->cap) {
        unsigned cap = t->cap ? t->cap * 2 : 1024;
        song_t *grown = realloc(t->s, cap * sizeof *grown);
        if (!grown) return t->fail = 1;
        t->s = grown, t->cap = cap;
    }
    song_t *s = t->s + t->n;
    s->key = key, s->path = 0;
    if (!t->count && !(s->path = strdup(v[0]))) return t->fail = 1;
    ++t->n;
    return 0;
}
static int by_song(const void *a, const void *b) {
    unsigned long long x = ((const song_t *)a)->key, y = ((const song_t *)b)->key;
    return (x > y) - (x < y);
}
static void todo_free(todo_t *t) {
    for (unsigned i = 0; i < t->n; ++i) free(t->s[i].path);
    free(t->s);
    t->s = 0, t->n = 0;
}
/* The songs with no record, each file once (a CUE's tracks are one), in the keys' order, which is none a person would know:
 * a part heard is a fair part of the library. 0 when they couldn't be read. */
static int todo_read(todo_t *t, const char *blob, unsigned n, int count) {
    memset(t, 0, sizeof *t);
    t->count = count;
    if (blob) t->tab = (const prof_t *)(const void *)(blob + sizeof(prof_head_t)), t->tabn = n;
    if (!era_sql("select fileurl from songtable where " MUSIC_WHERE, todo_row, t) || t->fail) {
        todo_free(t);
        return 0;
    }
    qsort(t->s, t->n, sizeof *t->s, by_song);
    unsigned k = 0;
    for (unsigned i = 0; i < t->n; ++i) {
        if (k && t->s[k - 1].key == t->s[i].key)
            free(t->s[i].path);
        else
            t->s[k++] = t->s[i];
    }
    t->n = k;
    return 1;
}
static void *count_thread(void *unused) {
    (void)unused;
    thread_lower(1);
    unsigned gen = library_gen + 1, n = 0;
    char *blob = ear_table(&n);
    todo_t t;
    int ok = todo_read(&t, blob, n, 1);
    an.none = !ok || !t.seen;
    if (ok) {
        an.left = t.n;
        if (blob) an.song_ms = ((prof_head_t *)(void *)blob)->song_ms;
        an.counted_gen = gen;
        __atomic_store_n(&an.counted, 1, __ATOMIC_RELEASE);
        todo_free(&t);
    }
    free(blob);
    __atomic_store_n(&an.counting, 0, __ATOMIC_RELEASE);
    return 0;
}

/* ---- a run ---- */

static struct {
    todo_t todo;
    char *buf; /* the file as it will be: its header, then n records, the last fresh of them in no order */
    unsigned n, unsaved;
    volatile unsigned next;
    unsigned lock[8]; /* pthread_mutex_t, for buf, n, unsaved and the writing */
    int dropped;      /* the second lane gave up, with songs in hand */
} job __attribute__((section(".scratch")));
static int save_all(void) {
    qsort(job.buf + sizeof(prof_head_t), job.n, sizeof(prof_t), by_key);
    mkdir(MIX_DIR, 0755);
    job.unsaved = 0;
    return card_space(MIX_DIR) &&
           blob_io(MIX_FILE, MIX_FILE ".tmp", job.buf, (unsigned)sizeof(prof_head_t) + job.n * (unsigned)sizeof(prof_t), 1);
}
static void run_ends(int how) {
    an.end = how;
    __atomic_store_n(&an.cancel, 1, __ATOMIC_RELEASE);
}
static void keep(const song_t *s, const ear_t *e) {
    prof_t rec;
    memset(&rec, 0, sizeof rec);
    if (e)
        rec.ear = *e;
    else
        rec.ear.v[0] = EAR_NONE;
    rec.key = s->key;
    pthread_mutex_lock(job.lock);
    memcpy(job.buf + sizeof(prof_head_t) + job.n++ * sizeof rec, &rec, sizeof rec);
    if (++job.unsaved >= SAVE_EVERY && !save_all()) run_ends(END_FAILED);
    pthread_mutex_unlock(job.lock);
    __atomic_add_fetch(&an.done, 1, __ATOMIC_RELEASE);
}
/* A song nothing came of: marked, unless its file or the card is gone */
static void keep_none(const song_t *s) {
    if (!access(s->path, 0) && card_mounted())
        keep(s, 0);
    else
        __atomic_add_fetch(&an.done, 1, __ATOMIC_RELEASE);
}
static unsigned memory_free(void) { /* KB, ~0 not known */
    unsigned size = 0;
    char *text = calloc(1, 1024), *at;
    void *f = text ? fopen("/proc/meminfo", "rb") : (void *)0;
    if (f) fread(text, 1, 1023, f), fclose(f);
    at = text ? strstr(text, "MemAvailable:") : (char *)0;
    size = at ? (unsigned)atoi(at + 13) : ~0u;
    free(text);
    return size;
}
static void lane(int id) {
    ear_answer_t a[BATCH];
    int killed = 0;
    while (!stopping()) {
        if (id && memory_free() < LANE_ROOM) { /* one lane goes on alone until there is room */
            if (job.next >= job.todo.n) return;
            usleep(1000000);
            continue;
        }
        unsigned at = __atomic_fetch_add(&job.next, BATCH, __ATOMIC_ACQ_REL), n = 0;
        if (at >= job.todo.n) return;
        const song_t *ask[BATCH];
        int sec[BATCH];
        for (unsigned i = at; i < job.todo.n && i < at + BATCH; ++i, ++n) {
            ask[n] = job.todo.s + i;
            sec[n] = is_mp3(ask[n]->path) ? 0 : song_seconds(ask[n]->path);
        }
        while (n && !stopping()) { /* again with what it did not get to */
            char *path[BATCH];
            int why;
            unsigned more = 0;
            for (unsigned i = 0; i < n; ++i) path[i] = ask[i]->path;
            unsigned got = ear_ask(id, an.pid + id, path, sec, n, a, HANG_MS, &why);
            for (unsigned i = 0; i < n; ++i) {
                if (i < got && a[i].state == EAR_LENGTH && !sec[i] && !access(path[i], 0)) {
                    ask[more] = ask[i], sec[more++] = song_seconds(path[i]);
                } else if (i < got) {
                    a[i].state == EAR_HEARD ? keep(ask[i], &a[i].ear) : keep_none(ask[i]);
                } else if (i == got && why == ASK_BROKE) {
                    keep_none(ask[i]);
                } else if (i == got && why == ASK_KILLED) {
                    __atomic_add_fetch(&an.done, 1, __ATOMIC_RELEASE); /* no record: the next start's */
                    if (++killed >= 3) n = 0;
                } else {
                    ask[more] = ask[i], sec[more++] = sec[i];
                }
            }
            if (why == ASK_UNABLE) run_ends(END_FAILED);
            if (!n) { /* no memory for it, again and again */
                job.dropped = 1;
                if (!id) run_ends(END_FAILED);
                return;
            }
            n = more;
        }
    }
}
static void *lane_thread(void *unused) {
    (void)unused;
    thread_lower(1);
    lane(1);
    return 0;
}
static void *run_thread(void *unused) {
    (void)unused;
    thread_lower(1);
    unsigned n = 0, gen = library_gen + 1;
    char *blob = ear_table(&n);
    memset(&job, 0, sizeof job);
    an.end = END_NONE;
    if (todo_read(&job.todo, blob, n, 0) &&
        (job.buf = calloc((unsigned)sizeof(prof_head_t) + (n + job.todo.n + 1) * (unsigned)sizeof(prof_t), 1))) {
        prof_head_t *head = (prof_head_t *)(void *)job.buf;
        if (blob) memcpy(job.buf, blob, sizeof *head + n * sizeof(prof_t));
        free(blob), blob = 0;
        memcpy(head->magic, MIX_MAGIC, 8);
        job.n = n;
        unsigned began = (unsigned)time_now_ms();
        unsigned long tid = 0;
        an.began = began;
        __atomic_store_n(&an.total, job.todo.n, __ATOMIC_RELEASE);
        int second = job.todo.n > BATCH && !pthread_create(&tid, 0, lane_thread, 0);
        lane(0);
        if (second) pthread_join(tid, 0);
        if (an.done >= 20) head->song_ms = an.song_ms = ((unsigned)time_now_ms() - began) / an.done;
        int whole = !stopping();
        if ((job.unsaved || (whole && an.done)) && !save_all()) run_ends(END_FAILED), whole = 0;
        an.left = an.total - an.done;
        if (whole && !job.dropped) an.left = 0; /* what it couldn't read this time waits for a restart or a library update */
        an.counted_gen = gen;
        __atomic_store_n(&an.counted, 1, __ATOMIC_RELEASE);
        /* each song's own neighbourhood, a second or so; not when the card is about to go */
        if (an.done && an.end != END_FAILED && !an.quick) ear_run("-n", MIX_FILE, 0, 0, HANG_MS);
        if (an.end == END_NONE) an.end = whole ? END_DONE : END_STOPPED;
    } else
        an.end = END_FAILED;
    todo_free(&job.todo);
    free(job.buf), free(blob);
    job.buf = 0;
    __atomic_store_n(&an.exited, 1, __ATOMIC_RELEASE);
    return 0;
}

/* ---- starting, stopping, telling (the UI thread's) ---- */

int analyze_running(void) { return an.running && !stopping(); }
static int count_known(void) {
    return __atomic_load_n(&an.counted, __ATOMIC_ACQUIRE) && an.counted_gen == library_gen + 1;
}
/* Songs with no record, -1 not known yet: asked for here, counted by analyze_poll's next pass */
int analyze_left(void) {
    an.asked = (unsigned)time_now_ms() | 1;
    return count_known() ? (int)an.left : -1;
}
/* A run's songs done and all of them, 0 while it is still reading the library */
int analyze_progress(unsigned *done) {
    *done = an.done;
    return (int)__atomic_load_n(&an.total, __ATOMIC_ACQUIRE);
}
/* The time n songs take, by this run's own pace once it has one; "14 min", "2 h 10 min", "3 h" */
void analyze_time(char *out, unsigned size, unsigned n, int brief) {
    unsigned ms = an.song_ms ? an.song_ms : GUESS_MS;
    if (analyze_running() && an.done >= 40) ms = ((unsigned)time_now_ms() - an.began) / an.done;
    unsigned min = (unsigned)((unsigned long long)n * ms / 60000u) + 1;
    if (min >= 10) min = (min + 2) / 5 * 5;
    if (min < 90)
        tk_snprintf(out, size, "%u min", min);
    else if (brief || min % 60 == 0 || min >= 600)
        tk_snprintf(out, size, "%u h", (min + 30) / 60);
    else
        tk_snprintf(out, size, "%u h %u min", min / 60, min % 60);
}
void analyze_number(char *out, unsigned size, unsigned n) {
    if (n >= 1000)
        tk_snprintf(out, size, "%u,%03u", n / 1000, n % 1000);
    else
        tk_snprintf(out, size, "%u", n);
}
static int analyze_can(void) {
    return card_mounted() && !library_scanning() && !navigator_window_is_exist("usbmode_page") && !g_poweroff_state &&
           (CABLE_IN || I(g_power_capacity, 0) > LOW_BATTERY);
}
int analyze_start(void) {
    if (an.running) return 0;
    if (!analyze_can()) {
        toast(library_scanning() ? "Library Update in Progress" : !card_mounted() ? "No SD Card" : "Battery Too Low");
        return 0;
    }
    unsigned long tid;
    an.cancel = an.quick = an.exited = 0;
    an.done = an.total = 0;
    an.cable = CABLE_IN;
    if (pthread_create(&tid, 0, run_thread, 0)) {
        toast("Couldn't Analyze Songs");
        return 0;
    }
    pthread_detach(tid);
    an.running = 1;
    return 1;
}
void analyze_stop(void) {
    if (!an.running) return;
    __atomic_store_n(&an.cancel, 1, __ATOMIC_RELEASE);
    for (int i = 0; i < LANES; ++i) {
        int pid = __atomic_load_n(an.pid + i, __ATOMIC_ACQUIRE);
        if (pid > 0) chapter_kill(pid, 9);
    }
}
/* USB storage taking the card, Standby and a clean end: the run ends first, its programs killed and what it heard written.
 * bounded: 3 seconds at most. */
void mix_stop(int bounded) {
    if (!an.running) return;
    an.quick = 1;
    for (int i = 0; i < (bounded ? 300 : 1000) && !__atomic_load_n(&an.exited, __ATOMIC_ACQUIRE); ++i) {
        analyze_stop();
        usleep(10000);
    }
    if (__atomic_load_n(&an.exited, __ATOMIC_ACQUIRE)) an.running = 0;
}

/* ---- Settings, Library, Analyze Songs ---- */

static int row_state(void) { /* what the row shows, in a number: a change draws it again */
    unsigned done;
    int all = analyze_progress(&done);
    return analyze_running() ? -2 - (int)(all ? 100ull * done / (unsigned)all : 0) : an.running ? -1 : analyze_left();
}
static void row_text(void) {
    char value[32], number[16];
    int s = an.shown = row_state();
    if (!an.row) return;
    analyze_number(number, sizeof number, s > 0 ? (unsigned)s : 0);
    if (s <= -2)
        tk_snprintf(value, sizeof value, "%d%%", -2 - s);
    else
        tk_snprintf(value, sizeof value, "%s%s", s > 0 ? number : s || an.none ? "" : "Up to Date", s > 0 ? " Left" : "");
    list_value(an.row, "Analyze Songs", value);
}
static int row_gone(void *ctx, void *event) {
    an.row = 0;
    return 0;
}
static int row_click(void *ctx, void *event) {
    struct {
        int kind, ms;
        char text[0x400];
    } ask = { 1, 0, "" };
    char number[16], all[16], time[24];
    int left = analyze_left();
    if (analyze_running()) {
        unsigned done;
        int total = analyze_progress(&done);
        analyze_number(number, sizeof number, done), analyze_number(all, sizeof all, (unsigned)total);
        analyze_time(time, sizeof time, (unsigned)total - done, 0);
        if (total)
            tk_snprintf(ask.text, sizeof ask.text, "Stop Analyzing?\n%s of %s songs done, about %s left.", number, all, time);
        else
            tk_snprintf(ask.text, sizeof ask.text, "Stop Analyzing?\nSongs already analyzed are kept.");
        confirm_ok = "Stop";
        if (navigator_to_with_context("dialog/confirminfo_dialog", &ask) == 10) analyze_stop();
        confirm_ok = 0;
    } else if (an.running || left < 0) {
        toast(library_scanning() ? "Library Update in Progress" : an.none ? "No Songs" : "Counting Songs\xe2\x80\xa6");
    } else if (!left) {
        toast(an.none ? "No Songs" : "All Songs Are Analyzed");
    } else {
        analyze_number(number, sizeof number, (unsigned)left), analyze_time(time, sizeof time, (unsigned)left, 0);
        tk_snprintf(ask.text, sizeof ask.text, CABLE_IN ? "Analyze %s Song%s?\nTakes about %s. You can keep using your Q2."
                                                              : "Analyze %s Song%s?\nTakes about %s and uses the battery.",
                    number, left == 1 ? "" : "s", time);
        confirm_ok = "Start";
        if (navigator_to_with_context("dialog/confirminfo_dialog", &ask) == 10) analyze_start();
        confirm_ok = 0;
    }
    row_text();
    return 0;
}
void *analyze_row(void *view) {
    an.row = list_row(view, "playset_folderjump", row_click, 0);
    widget_on(an.row, EVT_DESTROY, row_gone, 0);
    row_text();
    return an.row;
}

/* Every UI pass (mix_poll's): a run that ended, one that has to, and a count something asked for */
void analyze_poll(unsigned now) {
    if (now - an.looked < 500) return;
    an.looked = now;
    if (an.running && __atomic_load_n(&an.exited, __ATOMIC_ACQUIRE)) {
        an.running = 0;
        if (usable() && !g_poweroff_state)
            toast(an.end == END_DONE ? "Songs Analyzed" : an.end == END_FAILED ? "Couldn't Analyze Songs" : "Analyzing Stopped");
    } else if (an.running) {
        if (!stopping() && (!analyze_can() || (an.cable && !CABLE_IN)))
            analyze_stop();
        else
            reset_poweroptions_timer(1, 1, 0); /* Standby would unmount the card */
    } else if (an.asked && now - an.asked < 5000 && !an.counting && !count_known() && card_mounted() &&
               !library_scanning() && (!an.tried || now - an.tried > 10000)) {
        unsigned long tid;
        an.counting = 1, an.tried = now | 1;
        if (pthread_create(&tid, 0, count_thread, 0))
            an.counting = 0;
        else
            pthread_detach(tid);
    }
    if (an.row && an.shown != row_state()) row_text();
}
