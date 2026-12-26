/* Startup Screen (docs/boot.md#startup-screen): Display > Appearance's row opens a page of three
 * choices. Default is the firmware's own splash (or the card's boot logo). Image and Animation list
 * the card's pictures or small videos; the one picked is checked from its own header first.
 * An animation is any short video: at most CLIP_MS, CLIP_FPS and 720p, the only limits the user hears of. The Q2 makes
 * it fit (Q2 Core 1.9.2): a small H.264 one is packed again as it is, without its sound; any other is made again at the
 * screen's size by stock ffmpeg, ever more tightly until it is within ANIM_MAX. video.c's boot mode fills the screen
 * with it as it plays, the middle kept, as an image does. An image is made once in the same way into IMAGE_DST: filling
 * the screen, cut to it, turned as the framebuffer is (tools/build.py LOGO_HOOK). Only one of the
 * two is ever kept: a new one removes the other, and Default removes both. Then the page offers a
 * restart. (Until 1.6.7 the animation was a GIF, made again on the Q2 in two ffmpeg passes.) */
#include "navigation.h"
#include "neo.h"

#define ANIM_DST "/mnt/data/startup.mp4"  /* tools/build.py ANIM */
#define IMAGE_DST "/mnt/data/startup.jpg" /* tools/build.py STARTUP_IMAGE */
/* the animation's first frame, which the splash makes once and shows before it plays (ANIM_FIRST):
 * it goes whenever the animation changes, so the next power-on makes it again */
#define FIRST_DST "/mnt/data/startup-first.jpg"
#define SU_MAX (5 * 1024 * 1024 / 2)  /* 2.5 MB, the picked image */
#define SU_MADE_MAX (2 * 1024 * 1024) /* the made image, read back to be checked */
/* The saved clip: /mnt/data is 17.7 MB (docs/hardware.md) and holds the library's database, the playlists, the settings
 * and the EQ presets too. */
#define ANIM_MAX (1024 * 1024)
/* A side of a clip that is kept as it is: it decodes at power-on while the player loads, and 512 x 512 is about twice the
 * screen's own size. */
#define CLIP_MIN 96
#define CLIP_MAX 512
/* the most a video may be, either way up: 720p. Past it decoding is a computer's work */
#define CLIP_LONG 1280
#define CLIP_SHORT 720
#define CLIP_MS 5000 /* tools/build.py ANIM_MAX_S, video.c BOOT_SECS */
#define CLIP_FPS 30  /* the most taken; video.c shows FPS of them, and a clip made here has that many */
#define MOOV_MAX (1024 * 1024) /* a file's own index: a clip's is a few KB, one past this is a film's */
#define IMAGE_W 720
#define IMAGE_H 540
/* an image fills the 375 x 320 screen, the middle kept, then is turned as the framebuffer is */
#define SU_FILL "scale=375:320:force_original_aspect_ratio=increase,crop=375:320,transpose=clock"
#define CLIP_FILL "scale=376:320:force_original_aspect_ratio=increase,crop=376:320,setsar=1" /* video sides are even */
/* left free on /mnt/data once it is saved: settings and the library */
#define SU_SPARE_MB 4
#define SU_FILES 256 /* the most the list shows */
#define SU_DEPTH 2   /* the card's root and two levels of folders under it */

#ifdef PEQ_HOST
#define su_nice(n) ((void)(n))
#else
/* demo has no nice import; Linux o32's, as chapters.c's calls */
int su_nice(int n);
__asm__(".set push\n.set noreorder\n"
        ".globl su_nice\nsu_nice:\nli $v0,4034\nsyscall\njr $ra\nnop\n"
        ".set pop\n");
#endif

enum { SU_DEFAULT, SU_IMAGE, SU_ANIM };
extern int ringnav_reboot(void); /* playback.c: the queue saved, then stock's reboot */

static struct {
    void *page, *row, *status;
    char **files, src[600]; /* src: the job's own copy of the picked path */
    int n, kind, want, remake; /* remake: the picked video is made again, not only packed */
    unsigned timer;
    char line[48]; /* the progress screen's gray line (startup_paint) */
    unsigned long thread;
    volatile int busy, step, frame;
    unsigned held_at;       /* startup_held: the first pass */
    int held, shown, late;  /* there was one; the clip over; it was not when the limit came */
    const char *volatile err;
} su __attribute__((section(".scratch")));

#include "clip.inc" /* mp4_clip: the clip's size, length and rate from its own boxes */

/* The facts of the video at path from its own index (its moov box, read alone: a film is not read whole): 1 with c
 * filled, 2 when only a film has so long an index, 0 when it is no video this can read or is cut short. */
static int su_facts(const char *path, mp4_clip_t *c) {
    unsigned char h[16];
    void *f = fopen(path, "rb");
    if (!f) return access(path, 0) ? 0 : 2; /* past 2 GB it doesn't open */
    long at = 0, end = fseek(f, 0, 2) ? 0 : ftell(f);
    int ok = 0;
    for (int boxes = 0; boxes < 4096 && end - at >= 8; ++boxes) {
        if (fseek(f, at, 0) || fread(h, 1, 16, f) < 8) break;
        unsigned size = mp4_be32(h), head = 8;
        if (size == 1) { /* a 64-bit size: only one that fits the file */
            if (end - at < 16 || mp4_be32(h + 8)) break;
            size = mp4_be32(h + 12), head = 16;
        }
        if (!size) size = (unsigned)(end - at);
        if (size < head || size > (unsigned)(end - at)) break;
        if (!ok && !memcmp(h + 4, "moov", 4)) {
            unsigned n = size - head;
            if (size > MOOV_MAX) {
                ok = 2;
                break;
            }
            unsigned char *b = calloc(1, n + 1);
            ok = b && !fseek(f, at + (long)head, 0) && fread(b, 1, n, f) == n && mp4_moov(b, n, c);
            free(b);
            if (!ok) break;
        }
        at += (long)size;
    }
    fclose(f);
    return ok == 2 || end - at < 8 ? ok : 0;
}

/* What is wrong with path for kind, or 0. */
static const char *su_check(const char *path, int kind) {
    int w = 0, h = 0;
    if (kind == SU_IMAGE) {
        long size = file_size(path);
        /* Q2 Core (Classic): Title Case, as the player's other notices */
        if (size < 0) return "Couldn't Read File";
        if (size > SU_MAX) return "File Limit: 2.5 MB";
        if (!picture_size(path, &w, &h)) return "Choose a JPEG or PNG";
        return w > IMAGE_W || h > IMAGE_H ? "Picture Limit: 720 x 540 Pixels" : 0;
    }
    mp4_clip_t c;
    int ok = su_facts(path, &c);
    if (!ok) return "Video Not Supported";
    if (ok == 2 || c.too_long) return "Video Limit: 5 Seconds";
    if ((c.w > c.h ? c.w : c.h) > CLIP_LONG || (c.w > c.h ? c.h : c.w) > CLIP_SHORT) return "Video Limit: 720p";
    if (c.too_fast) return "Video Limit: 30 Frames per Second";
    su.remake = !c.h264 || c.w > CLIP_MAX || c.h > CLIP_MAX || c.w < CLIP_MIN || c.h < CLIP_MIN;
    return 0;
}

/* Stock ffmpeg on the picked file at the lowest priority, waited for, killed first if memory runs out; 1 when it
 * succeeded. q: 0 the image; -1 the video's picture packed again as it is; else the video made again at that
 * coarseness (MPEG-4: stock's ffmpeg writes no H.264), stopped once it is past ANIM_MAX. */
static int su_ffmpeg(const char *src, int q) {
    int status, pid = fork();
    if (!pid) {
        char coarse[8];
        child_oom_first();
        su_nice(19); /* the player always first */
        tk_snprintf(coarse, sizeof coarse, "%d", q);
        if (!q)
            execl("/usr/bin/ffmpeg", "/usr/bin/ffmpeg", "-nostdin", "-v", "quiet", "-y", "-i", src, "-vf", SU_FILL,
                  "-frames:v", "1", "-pix_fmt", "yuvj444p", "-q:v", "2", "-f", "mjpeg", IMAGE_DST ".tmp", (char *)0);
        else if (q < 0)
            execl("/usr/bin/ffmpeg", "/usr/bin/ffmpeg", "-nostdin", "-v", "quiet", "-y", "-i", src, "-map", "0:v:0",
                  "-c", "copy", "-map_metadata", "-1", "-fs", "1100000", "-f", "mp4", ANIM_DST ".tmp", (char *)0);
        else
            execl("/usr/bin/ffmpeg", "/usr/bin/ffmpeg", "-nostdin", "-v", "quiet", "-y", "-i", src, "-map", "0:v:0",
                  "-t", "5", "-vf", CLIP_FILL, "-r", "25", "-c:v", "mpeg4", "-q:v", coarse, "-pix_fmt", "yuv420p",
                  "-map_metadata", "-1", "-fs", "1100000", "-f", "mp4", ANIM_DST ".tmp", (char *)0);
        child_exit(127);
    }
    return pid > 0 && waitpid(pid, &status, 0) == pid && !status;
}
/* The picked video into ANIM_DST's .tmp, whole and within ANIM_MAX. */
static int su_clip(const char *src) {
    static const signed char tries[] = { -1, 3, 8, 16, 31 };
    mp4_clip_t c;
    for (unsigned i = su.remake != 0; i < sizeof tries; ++i) {
        long size;
        if (su_ffmpeg(src, tries[i]) && (size = file_size(ANIM_DST ".tmp")) > 0 && size <= ANIM_MAX &&
            su_facts(ANIM_DST ".tmp", &c) == 1)
            return 1;
    }
    return 0;
}

/* The made image (IMAGE_DST's .tmp) read back: the JPEG stock display_logo draws. */
static int su_made_ok(void) {
    unsigned n = 0;
    unsigned char *b = read_all(IMAGE_DST ".tmp", SU_MADE_MAX, &n);
    int ok = b && jpeg_size(b, n) == (320u << 16 | 375);
    free(b); /* (/mnt/data is mounted sync: ffmpeg's file is on flash when it ends) */
    return ok;
}

/* The thread: the picked file into its kind's file; the other kind's goes once it is there. It is made beside the old
 * one, which stays until the new one is on flash. */
static void *su_job(void *unused) {
    const char *src = su.src, *err = 0;
    int kind = su.kind, ok;
    if (!card_room("/mnt/data", (SU_MADE_MAX >> 20) + SU_SPARE_MB, 0))
        err = "Not Enough Storage";
    else {
        if (kind == SU_ANIM)
            ok = su_clip(src) && !rename(ANIM_DST ".tmp", ANIM_DST);
        else
            ok = su_ffmpeg(src, 0) && su_made_ok() && !rename(IMAGE_DST ".tmp", IMAGE_DST);
        if (ok)
            unlink(kind == SU_ANIM ? IMAGE_DST : ANIM_DST), unlink(FIRST_DST); /* only one is kept */
        else
            err = "Couldn't Create Startup Screen";
    }
    unlink(ANIM_DST ".tmp"), unlink(IMAGE_DST ".tmp");
    su.err = err;
    su.busy = 0;
    return 0;
}

static int su_current(void) {
    return !access(ANIM_DST, 0) ? SU_ANIM : !access(IMAGE_DST, 0) ? SU_IMAGE : SU_DEFAULT;
}
static const char *const su_names[] = { "Default", "Image", "Animation" };

static void su_text(void) {
    char text[48];
    if (!su.row) return;
    tk_snprintf(text, sizeof text, "Startup Screen: %s", su_names[su_current()]);
    row_label(su.row, text);
}

static void su_drop_files(void) {
    for (int i = 0; i < su.n; ++i) free(su.files[i]);
    free(su.files);
    su.files = 0;
    su.n = 0;
}

/* A .mp4, .m4v or .mov (kind SU_ANIM) or a .jpg, .jpeg or .png that is not hidden. */
static int su_file(const char *name, int kind) {
    const char *dot = strrchr(name, '.');
    return kind == SU_ANIM ? name[0] != '.' && dot &&
                                 (!strcasecmp(dot, ".mp4") || !strcasecmp(dot, ".m4v") || !strcasecmp(dot, ".mov"))
                           : photo_file(name);
}
/* dir's files of kind, and its folders' to depth more levels, into su.files. */
static void su_scan(const char *dir, int depth) {
    void *d = opendir(dir);
    char path[600];
    for (struct dirent *e; d && su.n < SU_FILES && (e = readdir(d));) {
        if (e->d_name[0] == '.') continue;
        tk_snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if ((e->d_type == 8 || !e->d_type) && su_file(e->d_name, su.kind)) {
            if ((su.files[su.n] = strdup(path))) ++su.n;
        } else if ((e->d_type == 4 || !e->d_type) && depth)
            su_scan(path, depth - 1);
    }
    if (d) closedir(d);
}

/* While the start-up clip plays (its flag, tools/build.py ANIM_FLAG) the player loads and shows
 * nothing: ringnav_wm_paint leaves the screen to q2video and ringnav_input drops the keys. The
 * first pass after it paints the whole screen. S90play takes the flag away should the clip hang;
 * HELD_MS is the player's own limit, whatever becomes of the file.
 * Q2 Core 1.9.5: the first pass was kept as its time | 1, a millisecond ahead when even, so the limit was over at once
 * on every other start. Then, or on a slow start, the player painted with the clip still playing, and the clip put its pictures, its last one
 * too, on the player's two pages of the screen: the lock screen, which redraws its slider alone, then flashed between the
 * two until something redrew all of it. Whoever removes the file has the screen: past the limit the player does, the
 * clip (video.c) draws nothing without it, and the player waits HELD_LAST_MS for a picture on its way. The whole screen
 * is painted again twice after, whatever was left on either page. */
#define CLIP_FLAG "/tmp/q2-bootanim"
#define HELD_MS 9000
#define HELD_LAST_MS 150
static int startup_again(const void *unused) {
    (void)unused;
    if (g_backlight_status) widget_invalidate_force(window_manager(), 0);
    return 0; /* once */
}
int startup_held(void) {
    if (su.shown) return 0;
    unsigned now = (unsigned)time_now_ms();
    int first = !su.held;
    if (first) su.held = 1, su.held_at = now;
    if (now - su.held_at < HELD_MS && !access(CLIP_FLAG, 0)) return 1;
    if (!access(CLIP_FLAG, 0)) su.held_at = now - HELD_MS, su.late = 1, unlink(CLIP_FLAG);
    if (su.late && now - su.held_at < HELD_MS + HELD_LAST_MS) return 1;
    su.shown = 1;
    if (!first) widget_invalidate_force(window_manager(), 0);
    timer_add(startup_again, (void *)0, 1000);
    timer_add(startup_again, (void *)0, 5000);
    return 0;
}

static int su_choice(void *ctx, void *event);
static int su_pick(void *ctx, void *event);
static int su_poll(const void *unused);

/* The three choices, Classic's picker: the one in use ticked, the wheel on it (navigation.c
 * pick_open's marks), a gray line under each. */
static void su_main(void) {
    static const char *const details[] = { "Q2 logo", "JPEG or PNG from the SD card",
                                           "Video up to 5 seconds, 720p" };
    int now = su_current();
    su_drop_files();
    su.status = 0;
    neo_tone_set(su.page, TONE_PAGE);
    void *view = page_list(su.page, su.page, 0, "Startup Screen", 3, 64);
    for (int i = 0; i < 3; ++i) {
        void *item = page_row_detail(view, i, su_names[i], details[i], su_choice);
        pick_mark(item, i == now);
    }
    neo_pitch(view, 58, 4, 2);
    ringnav_select(view, now, 3);
    su_text();
}

/* The card's files of su.kind, by path, each its name over its folder. */
static void su_list(void) {
    su_drop_files();
    su.files = calloc(SU_FILES, sizeof *su.files);
    if (su.files && card_mounted()) su_scan("/mnt/mmc", SU_DEPTH);
    qsort(su.files, (unsigned)su.n, sizeof *su.files, by_string);
    void *view = page_list_or(
        su.page, su.page, su.kind == SU_ANIM ? "Choose a Video" : "Choose an Image",
        su.kind == SU_ANIM ? "No Videos on the SD Card" : "No Pictures on the SD Card", su.n, 64);
    for (int i = 0; i < su.n; ++i) {
        const char *path = su.files[i] + sizeof "/mnt/mmc" - 1, *slash = strrchr(path, '/');
        char folder[300];
        /* its folder as Files names it: "SD Card", then the folders under it */
        tk_snprintf(folder, sizeof folder, "SD Card%.*s", slash > path ? (int)(slash - path) : 0, path);
        page_row_detail(view, i, slash + 1, folder, su_pick);
    }
    if (su.n) ringnav_select(view, 0, su.n);
}

/* Clicks only schedule (a click never destroys its own row); these run from the timer. */
static int su_choose(const void *unused) {
    su.timer = 0;
    if (su.want == SU_DEFAULT) {
        unlink(ANIM_DST), unlink(IMAGE_DST), unlink(FIRST_DST);
        toast("Startup Screen Reset");
        su_main();
    } else {
        su.kind = su.want;
        su_list();
    }
    return 0;
}
static int su_choice(void *ctx, void *event) {
    su.want = (int)(long)ctx;
    rearm(&su.timer, su_choose, 1);
    return 0;
}

static int su_start(const void *unused) {
    struct {
        int kind, ms;
        char text[0x400];
    } prompt = { 1, 0, "Set Startup Screen?\nMusic will pause during setup." }; /* Classic: title, gray line */
    su.timer = 0;
    const char *err = su_check(su.files[su.want], su.kind);
    if (err) {
        toast(err);
        return 0;
    }
    if (su.kind != SU_ANIM || su.remake) { /* a video only packed again takes a second: nothing to agree to */
        if (navigator_to_with_context("dialog/confirminfo_dialog", &prompt) != 10 || !su.page)
            return 0;
        media_set_playing(0);
    }
    tk_snprintf(su.src, sizeof su.src, "%s", su.files[su.want]);
    su.busy = 1, su.err = 0;
    if (pthread_create(&su.thread, 0, su_job, 0)) {
        su.busy = 0;
        toast("Couldn't Create Startup Screen");
        return 0;
    }
    pthread_detach(su.thread);
    /* Classic: a centred screen, as Cover Flow's Preparing Artwork (startup_paint) */
    void *title = 0;
    page_list(su.page, su.page, &title, "Startup Screen", 0, 48);
    if (title) widget_set_visible(title, 0, 0); /* the bar names the page; the screen has its words */
    su.status = view_create(su.page, 0, 0, 375, 294);
    widget_set_name(su.status, "startup_progress");
    widget_set_sensitive(su.status, 0);
    tk_snprintf(su.line, sizeof su.line, "Preparing");
    neo_tone_set(su.page, TONE_STATE);
    rearm(&su.timer, su_poll, 300);
    return 0;
}
/* ringnav_paint: the progress screen. */
void startup_paint(void *w, void *canvas) {
    if (!w || !su.status || w != su.status || !P(canvas, CANVAS_LCD)) return;
    neo_state(w, canvas, ART("orb_screen_102"), "Creating Startup Screen", su.line, NEO_STATE, 36);
}
static int su_pick(void *ctx, void *event) {
    if (su.busy || !su.files) return 0;
    su.want = (int)(long)ctx;
    rearm(&su.timer, su_start, 1);
    return 0;
}

/* The job's progress while it runs, then the restart offer. */
static int su_poll(const void *unused) {
    if (su.busy) {
        tk_snprintf(su.line, sizeof su.line,
                    su.kind == SU_ANIM ? "Resizing video" : "Resizing picture");
        if (su.status) widget_invalidate_force(su.status, 0);
        return 8; /* RET_REPEAT */
    }
    su.timer = 0;
    if (!su.page) return 0;
    if (su.err) {
        toast(su.err);
        su_main();
        return 0;
    }
    su_main();
    struct {
        int kind, ms;
        char text[0x400];
    } prompt = { 1, 0, "Startup Screen Ready\nRestart now to apply it." };
    if (navigator_to_with_context("dialog/confirminfo_dialog", &prompt) == 10) ringnav_reboot();
    return 0;
}

static int su_closed(void *ctx, void *event) {
    stop_timer(&su.timer); /* a running job finishes on its own; su_main reads the result */
    su.page = su.status = 0;
    su_drop_files();
    su_text();
    return 0;
}
/* Return goes back from a file list to the choices, else closes; not while the job runs. */
static int su_keyup(void *ctx, void *event) {
    if (I(event, EVENT_KEY) != KEY_RETURN) return 0;
    if (!su.busy && su.files)
        su_main();
    else if (!su.busy)
        navigator_back();
    return STOP;
}

static int su_open(void *ctx, void *event) {
    if (su.page || su.busy || !(su.page = page_open("startup_page", su_closed, su_keyup))) return 0;
    su_main();
    return 0;
}
static int su_shown(void *ctx, void *event) {
    su_text();
    return 0;
}
static int su_row_gone(void *ctx, void *event) {
    if (ctx == su.row) su.row = 0;
    return 0;
}
/* Display > Appearance's Startup Screen row. */
void startup_row(void *win, void *view) {
    if (!view) return;
    su.row = list_row(view, "system_display", su_open, 0);
    widget_on(su.row, EVT_DESTROY, su_row_gone, su.row);
    su_text();
    widget_on(win, EVT_WINDOW_FOREGROUND, su_shown, 0);
}
