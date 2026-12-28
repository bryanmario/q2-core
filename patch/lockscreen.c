/* Lock screen (docs/internals.md#lock-screen): its pictures, its page in Settings and the lock window. */
#include "peq.h"
void neo_empty(void *win, const char *picture, const char *what, const char *how); /* neo_pages.c */
#include "offsets.inc"
#include "playback.h"
#include "stock.h"
#include "theme.h"
#include "neo.h"

extern int stock_saver_trampoline(void *, void *), stock_saverrows_trampoline(void *),
    stock_saverlist_trampoline(void), stock_savercover_trampoline(void *);
extern int stock_input_trampoline(void *, void *);
int hide_sys(void); /* navigation.c: Hide System Files */
extern int ringnav_wm_paint(void *wm); /* navigation.c: window_manager_paint's leaf */
extern const char *now_tag(void *r, int field);
extern const int *clock_now(int *buf); /* theme_engine.c: the local time, a struct tm */
void *dither_lcd(void); /* dither.c */

/* SYSSET SCREENSAVERPATH with Wallpaper off. It is no file: nothing is drawn but the clock. Until 1.9.2 there were
 * drawn pictures too, named as it is. */
#define LOCK_BLACK "q2pod:black"
#define LOCK_DRAWN(name) tk_str_start_with(name, "q2pod:")
#define PICTURE ((char *)g_screensaver_picture) /* 256 bytes */
#define PICTURES P(p_deque_screensaverlist, 0)

/* Q2 Core's lock screen, over stock's lock window: the time top left and the date top right; with a queue, the playing
 * cover blurred behind everything, the cover, the song and its place; without one, the chosen picture, or on black the
 * time large in the middle; and the slide to unlock bar, the only thing a finger moves. One left edge (LS_X), one right
 * (LS_R). Stock's own card stays off the screen: it is where stock writes the song's words and its cover's name. */
#define LS_X 36
#define LS_R 339
#define LS_TRACK_Y 232
#define LS_TRACK_W (LS_R - LS_X)
#define LS_TRACK_H 50
#define LS_KNOB_W 72
#define LS_KNOB_H 42
#define LS_KNOB_IN 4
#define LS_TRAVEL (LS_TRACK_W - LS_KNOB_W - 2 * LS_KNOB_IN)
#define LS_DONE (LS_TRAVEL * 5 / 8) /* a knob let go past 62.5% unlocks: a finger is no ruler */
#define LS_GRAB 26     /* px round the knob a finger may land */
enum { LS_SONG, LS_CLOCK, LS_PICTURE };

static struct {
    void *img; /* the lock window's picture */
    void *win, *card, *cover, *title, *artist, *slider;
    unsigned cover_key, words; /* the cover shown (neo_cover_key), 0 none; the song's words, hashed */
    int glass; /* the slider's glass is of what is behind it now (neo_lens) */
    unsigned tint; /* the shades' colour, B, G, R: black, or a wallpaper's own */
    int dim; /* of 255: the black a bright picture needs under the clock (wall_light) */
    int picture, mode, minute, knob, drag, drag_dx, step, boot, unread;
    char time[16], day[16], date[48], album[256], at[16], place[32]; /* what the paint writes */
    /* Q2 Core 1.1's flip: with a queue, the clock held a second turns the song's view to the
     * wallpaper's (nothing of the song over it) and back */
    int flip, queue, hold, hold_x, hold_y;
    unsigned timer, hold_timer, shine_timer;
    /* the flip's fade: veil, a view over everything: dark, the view changes, light again */
    void *veil;
    unsigned fade_timer, fade_at;
    int fade, turned;
    /* the shine as the screen holds it (ls_shine_at), the slider's words' width, and 1: draw the whole slider next */
    int shine, words_w, whole;
    void *held; /* the picture, while stock paints it for nothing (lockscreen_under), and the clip it gets back */
    int clip[4];
} lk __attribute__((section(".scratch")));

/* Only stock's two wallpaper validation calls use this; ordinary missing files still fail. */
int lockscreen_access(const char *path, int mode) {
    return path && LOCK_DRAWN(path) ? 0 : access(path, mode);
}

/* A picture widget (ctx) goes: its pointer must never match a later widget at the same address. A
 * widget already replaced by a newer one matches nothing here. */
static int forget(void *ctx, void *event) {
    if (ctx == lk.img) {
        lk.img = lk.win = lk.card = lk.cover = lk.title = lk.artist = lk.slider = 0;
        lk.veil = 0, lk.fade = 0;
        stop_timer(&lk.fade_timer);
        stop_timer(&lk.hold_timer);
        lk.knob = lk.drag = 0;
        stop_timer(&lk.timer);
        stop_timer(&lk.shine_timer);
    }
    return 0;
}

/* Q2 Core's own lock pictures: the last LOCK_KEEP the user chose, each a 375 x 320 JPEG kept on the
 * player (LOCK_DIR), so the picker works with the card out and the original is never read again. A
 * picture comes from Files (Use as Wallpaper) or from the card's lockscreen folder, any size up to
 * LOCK_MAX_W x LOCK_MAX_H, scaled and cropped by stock's ffmpeg (coverflow.c ff_fill). */
#define LOCK_DIR "/mnt/data/q2-lock"
#define LOCK_CARD "/mnt/mmc/lockscreen"
#define LOCK_KEEP 5
#define LOCK_MAX_W 720 /* 720 x 540 at most: the screen is 375 x 320, 1920 was overkill */
#define LOCK_MAX_H 540
#define LOCK_FITS(w, h) ((w) <= LOCK_MAX_W && (h) <= LOCK_MAX_H)
int ff_fill(const char *src, const char *dst, int w, int h); /* coverflow.c */
extern int photo_ext(const char *ext);                       /* navigation.c */
typedef struct {
    char path[80];
    unsigned mtime;
} lock_file;
/* LOCK_DIR's pictures, the newest first; at most LOCK_KEEP + 3. */
static int lock_files(lock_file *f) {
    int n = 0;
    void *dir = opendir(LOCK_DIR);
    for (struct dirent *e; dir && (e = readdir(dir));) {
        unsigned info[36];
        lock_file x;
        const char *ext = strrchr(e->d_name, '.');
        if (!ext || strcmp(ext, ".jpg") || strlen(e->d_name) > 40) continue;
        tk_snprintf(x.path, sizeof x.path, LOCK_DIR "/%s", e->d_name);
        if (__xstat(3, x.path, info)) continue;
        x.mtime = info[14] ? info[14] : info[12]; /* st_mtime on MIPS o32 */
        int at = n < LOCK_KEEP + 3 ? n++ : n - 1;
        while (at > 0 && f[at - 1].mtime < x.mtime) f[at] = f[at - 1], --at;
        f[at] = x;
    }
    if (dir) closedir(dir);
    return n;
}
/* src made one of the player's lock pictures, into out (256 bytes); 0 with *why set when it isn't. */
static int lock_take(const char *src, char *out, const char **why) {
    int w = 0, h = 0;
    lock_file f[LOCK_KEEP + 3];
    *why = "Photo Not Supported";
    if (!picture_size(src, &w, &h) || w <= 0 || h <= 0) return 0;
    if (!LOCK_FITS(w, h)) {
        *why = "Photo Limit: 720 x 540 Pixels";
        return 0;
    }
    mkdir(LOCK_DIR, 0755);
    tk_snprintf(out, 256, LOCK_DIR "/%08x.jpg",
                fnv(FNV_SEED, (const unsigned char *)src) ^ (unsigned)w << 16 ^ (unsigned)h);
    if (access(out, 0) && !ff_fill(src, out, 375, 320)) return 0;
    for (int n = lock_files(f); n > LOCK_KEEP; --n) /* the oldest make room */
        if (strcmp(f[n - 1].path, out)) unlink(f[n - 1].path);
    return 1;
}
/* Files' Use as Wallpaper: path is the lock screen's picture from now, and the lock screen on. */
void lockscreen_use(const char *path) {
    char out[256];
    const char *why;
    if (!lock_take(path, out, &why)) {
        toast(why);
        return;
    }
    memcpy(PICTURE, out, strlen(out) + 1);
    toolsWriteConfig("/mnt/data/config.ini", "SYSSET", "SCREENSAVERPATH", out);
    if (!g_screensaver_mode) {
        g_screensaver_mode = 1;
        write_int_config(1, "SYSSET", "SCREENSAVER");
    }
    image_manager_unload_bitmap_by_name(image_manager(), out);
    toast("Wallpaper Set");
}
/* The card's lockscreen folder: its pictures not taken yet are, a few each time the picker opens. */
static void lock_import(void) {
    void *dir = opendir(LOCK_CARD);
    int made = 0;
    for (struct dirent *e; dir && made < LOCK_KEEP && (e = readdir(dir));) {
        char src[512], out[256];
        const char *why;
        if (e->d_name[0] == '.' || !photo_ext(strrchr(e->d_name, '.'))) continue;
        if ((unsigned)tk_snprintf(src, sizeof src, LOCK_CARD "/%s", e->d_name) >= sizeof src) continue;
        made += lock_take(src, out, &why);
    }
    if (dir) closedir(dir);
}

/* The pictures that come with the player: 375 x 320 JPEGs in the image (tools/build.py, from
 * assets/wallpapers), listed first, by name. Read as the player's own are. WALL_FIRST is the one shown until another is
 * picked. */
#define WALL_DIR "/usr/share/q2walls"
#define WALL_FIRST WALL_DIR "/0-q2.jpg"
#define WALL_FILES 16
/* The sunflower's shades are brown: black turns its yellow olive. */
#define WALL_SUN WALL_DIR "/8-sunflower.jpg"
#define WALL_SUN_TINT 0x062652u /* #522606, B, G, R */
static void wall_files(void *list) {
    char *f[WALL_FILES];
    int n = 0;
    void *dir = opendir(WALL_DIR);
    for (struct dirent *e; dir && n < WALL_FILES && (e = readdir(dir));) {
        const char *ext = strrchr(e->d_name, '.');
        char path[80];
        if (!ext || strcmp(ext, ".jpg") || strlen(e->d_name) > 40) continue;
        tk_snprintf(path, sizeof path, WALL_DIR "/%s", e->d_name);
        if ((f[n] = strdup(path))) ++n;
    }
    if (dir) closedir(dir);
    qsort(f, (unsigned)n, sizeof *f, by_string);
    for (int i = 0; i < n; ++i) _deque_push_back(list, f[i]), free(f[i]);
}
/* A picture small enough to know it again by: the player's own copy of one that now comes with it (the Q2 logo, set
 * by hand before 1.9.2) is not shown twice. */
enum { SMALL_W = 25, SMALL_H = 21, SMALL_KEPT = WALL_FILES + LOCK_KEEP + 3 };
typedef struct {
    unsigned key;
    unsigned char ok, px[SMALL_W * SMALL_H][3];
} small_t;
static const small_t *wall_small(const char *path) {
    static small_t *kept;
    static int next;
    unsigned key = fnv(FNV_SEED, (const unsigned char *)path) | 1, bitmap[64]; /* bitmap_t */
    if (!kept && !(kept = calloc(SMALL_KEPT, sizeof *kept))) return 0;
    for (int i = 0; i < SMALL_KEPT; ++i)
        if (kept[i].key == key) return kept[i].ok ? &kept[i] : 0;
    small_t *s = &kept[next];
    next = (next + 1) % SMALL_KEPT;
    s->key = key, s->ok = 0;
    char url[280];
    void *w = window_manager_get_top_window(window_manager());
    memset(bitmap, 0, sizeof bitmap);
    tk_snprintf(url, sizeof url, "file://%s", path);
    if (!w || widget_load_image(w, url, bitmap)) return 0;
    void *bm = neo_fitted(bitmap, SMALL_W, SMALL_H);
    widget_unload_image(w, bitmap);
    const unsigned *px = bm ? (const unsigned *)bitmap_lock_buffer_for_read(bm) : 0;
    if (px) {
        unsigned line = bitmap_get_line_length(bm) / 4;
        for (int i = 0; i < SMALL_W * SMALL_H; ++i) {
            unsigned c = px[(unsigned)(i / SMALL_W) * line + (unsigned)(i % SMALL_W)];
            for (int k = 0; k < 3; ++k) s->px[i][k] = (unsigned char)(c >> 8 * k);
        }
        bitmap_unlock_buffer(bm);
        s->ok = 1;
    }
    if (bm) bitmap_destroy(bm);
    return s->ok ? s : 0;
}
/* The picture in list, one of the player's, that path is a copy of; 0 none. */
static const char *wall_copy_of(void *list, unsigned walls, const char *path) {
    const small_t *a = wall_small(path);
    for (unsigned i = 0; a && i < walls; ++i) {
        const char *name = deque_at(list, i);
        const small_t *b = wall_small(name);
        int sum = 0, most = 0;
        for (int k = 0; b && k < SMALL_W * SMALL_H * 3; ++k) {
            int d = (int)a->px[k / 3][k % 3] - b->px[k / 3][k % 3];
            d = d < 0 ? -d : d;
            sum += d;
            if (d > most) most = d;
        }
        if (b && most <= 72 && sum <= SMALL_W * SMALL_H * 3 * 5) return name;
    }
    return 0;
}
/* A saved picture that is gone from the list, stock's default or one drawn until 1.9.2, becomes WALL_FIRST. */
static void wall_settle(void) {
    if (((LOCK_DRAWN(PICTURE) && strcmp(PICTURE, LOCK_BLACK)) || !strcmp(PICTURE, "screensaver_default")) &&
        !access(WALL_FIRST, 0))
        tk_snprintf(PICTURE, 256, "%s", WALL_FIRST);
}
static int own_picture(const char *name) {
    return (tk_str_start_with(name, LOCK_DIR "/") || tk_str_start_with(name, WALL_DIR "/")) && !access(name, 0);
}

/* get_screensaver_image: stock lists screensaver_default and up to five images of the card's
 * lockscreenimage folder, and resets a picture that is neither the default nor a file. Q2 Core's
 * list is the pictures that come with it and the player's own LOCK_KEEP; one of these that was picked is kept. Stock's
 * default and the drawn ones, which 1.9.2 took off the list, become WALL_FIRST; Black stays: it is Wallpaper off. */
int lockscreen_images(void) {
    char saved[256];
    lock_file f[LOCK_KEEP + 3];
    memcpy(saved, PICTURE, sizeof saved);
    saved[255] = 0;
    int result = stock_saverlist_trampoline();
    void *list = PICTURES;
    unsigned n = list ? deque_size(list) : 0;
    int had = n > 0;
    for (; n > 0; --n) deque_pop_back(list);
    if (had) {
        lock_import();
        int own = lock_files(f);
        wall_files(list);
        unsigned walls = deque_size(list);
        for (int i = 0; i < own && i < LOCK_KEEP; ++i) {
            const char *same = wall_copy_of(list, walls, f[i].path);
            if (!same)
                _deque_push_back(list, f[i].path);
            else if (!strcmp(saved, f[i].path)) { /* picked: the one that comes with the player is, from now */
                tk_snprintf(saved, sizeof saved, "%s", same);
                toolsWriteConfig("/mnt/data/config.ini", "SYSSET", "SCREENSAVERPATH", saved);
            }
        }
    }
    if ((LOCK_DRAWN(saved) || own_picture(saved)) && strcmp(PICTURE, saved)) memcpy(PICTURE, saved, sizeof saved);
    wall_settle();
    return result;
}

/* The time and the date as words. */
static void ls_clock(void) {
    static const char *const days[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
    static const char *const months[] = { "January", "February", "March", "April", "May", "June", "July",
                                          "August", "September", "October", "November", "December" };
    int buf[11];
    const int *tm = clock_now(buf);
    int hour = tm ? tm[2] : 0, min = tm ? tm[1] : 0;
    tk_snprintf(lk.time, sizeof lk.time, tm ? "%d:%02d" : "--:--", g_time24h_flag ? hour : (hour + 11) % 12 + 1, min);
    tk_snprintf(lk.day, sizeof lk.day, "%s", tm ? days[tm[6] % 7] : "");
    lk.date[0] = 0;
    if (tm) tk_snprintf(lk.date, sizeof lk.date, "%s %d", months[tm[4] % 12], tm[3]);
    lk.minute = tm ? hour * 60 + min : -1;
}

/* The song's own words: the title and the artist as stock wrote them, the album, how far in and its place in the
 * queue. LS_NEW when the first three are not those shown, LS_MOVED when the time or the place is not. */
enum { LS_NEW = 1, LS_MOVED };
static int ls_song(void) {
    char had[300], at[sizeof lk.at], place[sizeof lk.place];
    int moved;
    void *q = P(mcl_pdeqplaylist, 0);
    unsigned n = q ? deque_size(q) : 0, pos = (unsigned)I(MCL_POS, 0), words = FNV_SEED;
    void *r = pos < n ? deque_at(q, pos) : 0;
    const char *album = r ? now_tag(r, REC_ALBUM) : 0;
    tk_snprintf(lk.album, sizeof lk.album, "%s", album && strcmp(album, "(null)") ? album : "");
    /* after a USB disconnect stock leaves its card's own filler in the title and the artist while it has no song
     * loaded, though the queue is there: the queue's song then */
    if (r && lk.title && !widget_get_text_utf8(lk.title, had, sizeof had) &&
        !strncmp(had, "Shaped by time", 14)) {
        const char *title = P(r, REC_TITLE), *artist = P(r, REC_ARTIST);
        if (!title || !*title) title = P(r, REC_NAME);
        widget_set_text_utf8(lk.title, title ? title : "");
        if (lk.artist)
            widget_set_text_utf8(lk.artist, artist && strcmp(artist, "(null)") ? artist : "");
    }
    int sec = 0, total = 0;
    mclGetPlayTime(&sec, &total);
    if (sec < 0) sec = 0;
#ifdef NP_FAKE /* the emulator's only: it plays nothing, so the picture's own time */
    sec = 84;
#endif
    tk_snprintf(at, sizeof at, "%d:%02d", sec / 60, sec % 60);
    place[0] = 0;
    if (n) tk_snprintf(place, sizeof place, "%u of %u", pos + 1, n);
    moved = strcmp(at, lk.at) || strcmp(place, lk.place) ? LS_MOVED : 0;
    memcpy(lk.at, at, sizeof at), memcpy(lk.place, place, sizeof place);
    void *label[] = { lk.title, lk.artist };
    for (int i = 0; i < 2; ++i)
        if (label[i] && !widget_get_text_utf8(label[i], had, sizeof had)) words = fnv(words, (const unsigned char *)had) * 31;
    words = fnv(words, (const unsigned char *)lk.album);
    if (words == lk.words) return moved;
    lk.words = words;
    return LS_NEW;
}

/* What the screen shows now: the song with a queue, else the chosen picture, else the clock on black. A change
 * repaints; with none, the song's time alone, and that only when it moved: paused, nothing. */
#define LS_TIMES { 172, 188, 170, 22 }
#define LS_UNREAD 3
static void ls_sync(int force) {
    if (!lk.img) return;
    void *q = P(mcl_pdeqplaylist, 0);
    unsigned qn = q ? deque_size(q) : 0;
    int queue = lk.card && qn > 0, song = queue && !lk.flip;
    if (!queue) lk.flip = 0; /* nothing to flip from */
    if (lk.card && widget_get_visible(lk.card)) widget_set_visible(lk.card, 0, 0);
    if (queue != lk.queue) lk.queue = queue, force = 1;
    int mode = song ? LS_SONG : lk.picture ? LS_PICTURE : LS_CLOCK;
    int buf[11];
    const int *tm = clock_now(buf);
    int minute = tm ? tm[2] * 60 + tm[1] : -1, changed = force || mode != lk.mode || minute != lk.minute;
    lk.mode = mode;
    if (changed) ls_clock();
    if (song) {
        /* the player writes each song's cover into the same file, maybe after the song's name changed: neo_cover
         * reads the file's stamp each time, so the cover and its blur always follow it */
        const char *url = lk.cover ? widget_get_prop_str(lk.cover, "image", "") : "";
        int file = tk_str_start_with(url, "file://");
        unsigned key = file && neo_cover(lk.img, url) ? neo_cover_key() : 0;
        /* Q2 Core 1.9.5: a cover file read while the player writes it is no cover, for a moment: the one on show stays
         * for LS_UNREAD looks, or the page would go bare and come back */
        lk.unread = file && !key ? lk.unread + 1 : 0;
        if (lk.unread && lk.unread <= LS_UNREAD && lk.cover_key && neo_cover_key() == lk.cover_key) key = lk.cover_key;
        if (key != lk.cover_key) lk.cover_key = key, changed = 1;
        rect_t times = LS_TIMES;
        int is = ls_song();
        if (is == LS_NEW) changed = 1;
        if (!changed && is == LS_MOVED) widget_invalidate_force(lk.img, &times);
    }
    if (changed) lk.glass = 0, widget_invalidate_force(lk.win, 0);
}

/* The shine that crosses "slide to unlock", left to right, then rests: the part of the words it leaves and the part it
 * comes to are drawn again while the screen is lit; it stops with the screen, and info_poll starts it again. */
#define LS_SHINE_MS 40
#define LS_SHINE_RUN 3000 /* ms from one to the next */
#define LS_SHINE_PASS 1800 /* ... of which it is on its way */
#define LS_WORDS 188      /* the slider's words: their middle, in the slider */
#define LS_SHINE_FROM (-140) /* its own middle from theirs, at the start; as far past them at the end */
#define LS_SHINE_HALF 56
static int ls_shine_at(void) { /* its middle from the words', LS_SHINE_FROM while it rests */
    int t = (int)((unsigned)time_now_ms() % LS_SHINE_RUN);
    return t >= LS_SHINE_PASS ? LS_SHINE_FROM : LS_SHINE_FROM - 2 * LS_SHINE_FROM * t / LS_SHINE_PASS;
}
/* The shine moves to at. lk.shine changes only with its two places drawn again, or a paint of the whole slider
 * (lockscreen_paint), so no place it left stays lit. The whole slider while a finger has the knob, its glass is not made
 * yet or something else is in front or on its way, and once after. */
#define LS_WORDS_Y 10 /* the words' rows in the slider, and room round them */
#define LS_WORDS_H 30
static void ls_shine_to(int at) {
    void *wm = window_manager();
    int from = lk.shine, all = !lk.glass || !lk.words_w || lk.knob || lk.drag || lk.step || window_manager_is_animating(wm) ||
                               window_manager_get_top_window(wm) != lk.win || neo_message_up();
    if (at == from && (all || !lk.whole)) {
        lk.whole |= all;
        return;
    }
    lk.shine = at;
    if (all || lk.whole) {
        lk.whole = all;
        widget_invalidate_force(lk.slider, 0);
        return;
    }
    int half = lk.words_w / 2 + 4, l = LS_TRACK_W, r = 0;
    for (int i = 0; i < 2; ++i) {
        int m = LS_WORDS + (i ? at : from), a = m - LS_SHINE_HALF, b = m + LS_SHINE_HALF;
        if (a < LS_WORDS - half) a = LS_WORDS - half;
        if (b > LS_WORDS + half) b = LS_WORDS + half;
        if (a >= b) continue; /* off the words */
        if (a < l) l = a;
        if (b > r) r = b;
    }
    rect_t part = { l, LS_WORDS_Y, r - l, LS_WORDS_H };
    if (r > l) widget_invalidate_force(lk.slider, &part);
}
static int ls_shine(const void *info) {
    (void)info;
    if (!g_backlight_status || !lk.slider) {
        lk.shine_timer = 0;
        return 0; /* RET_OK: a timer's end */
    }
    ls_shine_to(ls_shine_at());
    return 8; /* RET_REPEAT */
}

void *lockscreen_win(void) { return lk.win; }

/* A look each second with the screen on. With it off the timer stops, for the battery, and
 * info_poll starts it again at the first loop pass with it lit. */
static int ls_tick(const void *info) {
    (void)info;
    if (!g_backlight_status || !lk.img) {
        lk.timer = 0;
        return 0; /* RET_OK: a timer's end */
    }
    ls_sync(0);
    return 8; /* RET_REPEAT */
}
/* Start-up ends on the lock screen when it is on: once, before the first lit paint with a window up
 * and the first boot's language page done, over Home or the song start-up resumed. It runs ahead of
 * the paint (ringnav_wm_paint), so Home is never drawn under it. */
int lock_choice(void);      /* navigation.c */
void lock_set(int choice);
void lockscreen_boot(void) {
    if (lk.boot || !g_backlight_status || g_guideflag) return;
    void *top = window_manager_get_top_window(window_manager());
    const char *name = top ? widget_get_prop_str(top, "name", "") : "";
    if (!*name || !tk_strcmp(name, "system_bar")) return;
    lk.boot = 1;
    /* Q2 Core 1.2.1: a lock already on with stock's unpicked 1 locks everything (lock_set) */
    if (lock_choice()) lock_set(1);
    if (g_screensaver_mode && !g_lockscreen_pageflag && !g_poweroff_state &&
        (!tk_strcmp(name, "home_page") || !tk_strcmp(name, "playing_page")))
        navigator_to("saverscreen_page");
}

/* screen_action(0)'s disable_fb. With the lock screen on and no lock window up, the framebuffer is
 * cleared first: stock's wake unblanks the panel on whatever the framebuffer holds (enable_fb pans
 * to its first page) and opens the lock window after, which showed the page left at screen-off
 * until the lock window was painted. Both pages go black, so that moment is black. The wake's
 * repaint of every window (st.dark) redraws what a wake without a lock window needs. */
int lockscreen_dark(void) {
    int fd = g_screensaver_mode && !g_lockscreen_pageflag ? open("/dev/fb0", 2) : -1; /* O_RDWR */
    if (fd >= 0) {
        unsigned v[40] = {0}; /* fb_var_screeninfo: 160 bytes */
        if (!ioctl(fd, 0x4600, v) && v[2] && v[3] && v[6] >= 8) { /* FBIOGET_VSCREENINFO */
            unsigned len = v[2] * v[3] * (v[6] / 8); /* xres_virtual, yres_virtual, bits_per_pixel */
            void *p = mmap(0, len, 3, 1, fd, 0); /* PROT_READ | PROT_WRITE, MAP_SHARED */
            if (p != (void *)-1) memset(p, 0, len), munmap(p, len);
        }
        close(fd);
    }
    return disable_fb();
}

void info_poll(void) {
    if (!lk.img || !g_backlight_status) return;
    if (!lk.shine_timer) lk.whole = 1, rearm(&lk.shine_timer, ls_shine, LS_SHINE_MS);
    if (lk.timer) return;
    ls_sync(0);
    rearm(&lk.timer, ls_tick, 1000);
}

/* The black, of 255, that would take the picture's light under the time and the date to where white reads 4.5 to 1 on
 * nine tenths of it; 0 for a dark one. The shade starts from it at the top and eases out. img's own name is read, so its paint finds the picture already decoded. */
static int wall_light(void *img) {
    enum { SW = 75, SH = 64, X0 = 8, X1 = 66, Y0 = 5, Y1 = 16 }; /* a fifth of the screen: x 40 to 330, y 25 to 80 */
    unsigned bitmap[64]; /* bitmap_t */
    unsigned short count[256];
    memset(bitmap, 0, sizeof bitmap), memset(count, 0, sizeof count);
    if (widget_load_image(img, widget_get_prop_str(img, "image", ""), bitmap)) return 0;
    void *small = neo_fitted(bitmap, SW, SH);
    const unsigned *px = small ? (const unsigned *)bitmap_lock_buffer_for_read(small) : 0;
    int light = 0;
    if (px) {
        unsigned step = bitmap_get_line_length(small) / 4;
        for (int y = Y0; y < Y1; ++y)
            for (int x = X0; x < X1; ++x) {
                unsigned c = px[(unsigned)y * step + (unsigned)x], v[3] = { (c >> 16 & 255) << 8, c & 0xff00u, (c & 255) << 8 };
                unsigned l = neo_light_of(v) >> 8;
                ++count[l > 255 ? 255 : l];
            }
        for (int left = (X1 - X0) * (Y1 - Y0) / 10, i = 255; i > 0; --i)
            if ((left -= count[i]) < 0) {
                light = i;
                break;
            }
        bitmap_unlock_buffer(small);
    }
    if (small) bitmap_destroy(small);
    if (light <= 46) return 0; /* .183 of 255: 1.05 / 4.5 - .05 */
    double v = pow(light / 255.0, 1 / 2.2), s = lk.tint ? .209 : 0; /* the brown's own light, as .462 is the light meant */
    int dim = (int)(255 * (v - .462) / (v - s));
    return dim < 0 ? 0 : dim > 160 ? 160 : dim;
}

/* saverscreen_page_init: stock builds the lock window; its clock, battery, slide hint and song card are hidden, all of
 * it is painted (lockscreen_paint), and the slider is added. */
int lockscreen_init(void *win, void *ctx) {
    wall_settle(); /* before stock names the picture to its window */
    int result = stock_saver_trampoline(win, ctx);
    void *img = widget_lookup(win, "img_screensaver", 1);
    if (!img) return result;
    /* a picture; stock's default counts as none */
    lk.picture = *PICTURE && !LOCK_DRAWN(PICTURE) && tk_strcmp(PICTURE, "screensaver_default");
    if (!lk.picture) image_base_set_image(img, ""); /* nothing to look up on a paint */
    if (lk.picture) image_set_draw_type(img, 3); /* scale: one kept a column short by an older build */
    lk.tint = strcmp(PICTURE, WALL_SUN) ? 0 : WALL_SUN_TINT;
    lk.dim = lk.picture ? wall_light(img) : 0;
    lk.img = img, lk.win = win;
    widget_on(img, EVT_DESTROY, forget, img);
    static const char *const hidden[] = { "view_timeinfo", "view_shade", "img_slide" };
    for (unsigned i = 0; i < sizeof hidden / sizeof *hidden; ++i) {
        void *w = widget_lookup(win, hidden[i], 1);
        if (w) widget_set_visible(w, 0, 0);
    }
    void *top = P(img, W_PARENT), *card = widget_lookup(win, "view_playinfo", 1);
    lk.card = card;
    lk.cover = widget_lookup(win, "img_playcover", 1);
    lk.title = widget_lookup(win, "scrlabel_title", 1);
    lk.artist = widget_lookup(win, "scrlabel_artist", 1);
    if (card) {
        widget_move_resize(card, 0, -400, 375, 150);
        widget_set_visible(card, 0, 0);
    }
    lk.hold = 0;
    lk.slider = widget_factory_create_widget(widget_factory(), "view", top, LS_X, LS_TRACK_Y,
                                             LS_TRACK_W, LS_TRACK_H);
    /* the flip's veil, over everything, last: it takes no touch */
    lk.veil = widget_factory_create_widget(widget_factory(), "view", top, 0, 0, 375, 320);
    if (lk.veil) widget_set_sensitive(lk.veil, 0);
    lk.fade = 0;
    lk.knob = lk.drag = lk.step = 0;
    lk.shine = ls_shine_at(), lk.whole = 1;
    lk.mode = -1;
    ls_sync(1);
    rearm(&lk.timer, ls_tick, 1000);
    rearm(&lk.shine_timer, ls_shine, LS_SHINE_MS);
    return result;
}

/* The lock window's cover (stock 0x542c2c, from the window's timer once a new track's cover is
 * parsed, and from its init): looked at again at once. */
int lockscreen_cover(void *win) {
    int result = stock_savercover_trampoline(win);
    void *img = widget_lookup(win, "img_playcover", 1);
    if (lk.img && img == lk.cover) ls_sync(1);
    return result;
}

/* The Lock screen page's list (stock 0x4d05a0), rebuilt whole when its switch turns: Time show and
 * About, then the picture grid with the switch on. Clock (navigation.c's POD_LOCKCLOCK) follows
 * Time show, 78 high as stock's rows, and the built-ins' thumbnails are found for lockscreen_paint.
 */
/* Q2 Core 1.1's Lock Screen page: the Lock Screen switch and its gray line, a
 * Wallpaper switch, and with it on the pictures, three to a row as wide tiles, the player's
 * own after the built-ins, and a gray camera tile last that opens the SD card (lock_pick). Off, the
 * lock screen is black with the large clock (SCREENSAVERPATH Black); on again brings back the last
 * picture (LOCK_LAST). Stock's Show Time row and its About row go. */
#define LOCK_LAST "/mnt/data/q2-lock-last"
/* A tile is its picture, 111 x 60 with a tile's corners, and LOCK_RING px all round it for the lit block, whose corners
 * follow the picture's. The pictures stand over the rows' lit block: x 14 to 361. */
#define LOCK_RING 3
#define LOCK_R 16
#define LOCK_TILE_W (111 + 2 * LOCK_RING)
#define LOCK_TILE_H (60 + 2 * LOCK_RING)
#define LOCK_TILE_GAP 1
#define LOCK_TILE_X (14 - LOCK_RING)
#define LOCK_TILE_Y 1
#define LOCK_TILE_ROW 68
#define LOCK_TILES 32
static struct {
    unsigned key; /* its picture's name, hashed */
    void *bm;
} lock_small[LOCK_TILES] __attribute__((section(".scratch"))); /* the page's tiles, by place */
static void lock_small_drop(void) {
    for (int i = 0; i < LOCK_TILES; ++i) {
        if (lock_small[i].bm) bitmap_destroy(lock_small[i].bm);
        lock_small[i].bm = 0, lock_small[i].key = 0;
    }
}
/* The tile at place i's picture, name, made on first sight; 0 when it can't be read. */
static void *lock_tile(void *w, unsigned i, const char *name) {
    int tw = LOCK_TILE_W - 2 * LOCK_RING, th = LOCK_TILE_H - 2 * LOCK_RING;
    if (i >= LOCK_TILES) return 0;
    unsigned key = fnv(FNV_SEED, (const unsigned char *)name) | 1;
    if (lock_small[i].key == key) return lock_small[i].bm;
    if (lock_small[i].bm) bitmap_destroy(lock_small[i].bm);
    lock_small[i].key = key;
    lock_small[i].bm = 0;
    char url[280];
    unsigned bitmap[64]; /* bitmap_t */
    memset(bitmap, 0, sizeof bitmap);
    tk_snprintf(url, sizeof url, "file://%s", name);
    if (!widget_load_image(w, url, bitmap)) {
        lock_small[i].bm = neo_fitted(bitmap, tw, th);
        widget_unload_image(w, bitmap);
    }
    neo_round_off(lock_small[i].bm, tw, th, LOCK_R);
    return lock_small[i].bm;
}
#define LOCK_CAMERA "lock_camera"
void *list_row(void *view, const char *icon, int (*click)(void *, void *), void *ctx);
unsigned accent_rgb(void); /* navigation.c */
static void lock_pick(void);
int lockscreen_rows(void *win);
static void *lock_win __attribute__((section(".scratch")));
static void *lock_hint __attribute__((section(".scratch"))); /* the camera's gray line */
static int lock_background(void) { return strcmp(PICTURE, LOCK_BLACK) != 0; }
void ringnav_keep_row(void *row); /* navigation.c */
int ringnav_reveal(void *w, int end); /* navigation.c */
static void *lock_bg_row __attribute__((section(".scratch"))); /* Wallpaper's list item */
static int lock_rows_again(const void *info) { /* its context: 1 after Choose a Photo */
    if (lock_win) {
        lockscreen_images();
        lock_bg_row = 0; /* lockscreen_rows names it again */
        lockscreen_rows(lock_win);
        /* the switch stays lit, not the top row; after Choose a Photo the add tile it opened from */
        ringnav_keep_row(P(info, TIMER_CTX) ? widget_lookup(lock_win, LOCK_CAMERA, 1) : lock_bg_row);
    }
    return 0;
}
static int lock_bg_click(void *ctx, void *event) {
    char last[256] = "";
    if (lock_background()) { /* off: the picture kept for later, Black */
        void *f = fopen(LOCK_LAST, "wb");
        if (f) fputs(PICTURE, f), fclose(f);
        tk_snprintf(PICTURE, 256, "%s", LOCK_BLACK);
    } else { /* on: the last picture, or the first */
        void *f = fopen(LOCK_LAST, "rb");
        unsigned n = f ? (unsigned)fread(last, 1, sizeof last - 1, f) : 0;
        if (f) fclose(f);
        last[n] = 0;
        if (!*last || access(last, 0)) tk_snprintf(last, sizeof last, "%s", WALL_FIRST);
        tk_snprintf(PICTURE, 256, "%s", last);
    }
    toolsWriteConfig("/mnt/data/config.ini", "SYSSET", "SCREENSAVERPATH", PICTURE);
    timer_add(lock_rows_again, (void *)0, 0); /* not inside the row's own click */
    return 0;
}
static int lock_camera_click(void *ctx, void *event) {
    lock_pick();
    return 0;
}
/* Choose a Photo: the SD card as Files lists it, from its top, folders first. A picture up to
 * LOCK_MAX_W x LOCK_MAX_H is picked (lockscreen_use: kept on the player, set, the lock screen on); any
 * other file, a song or a picture too large, is gray and does nothing. Return goes up a folder,
 * and from the top back to the grid, which is laid out again with the new picture in it. */
#define PICK_ROOT "/mnt/mmc"
#define PICK_MAX 200
enum { PICK_DIR, PICK_OK, PICK_GRAY };
static struct {
    void *page;
    char dir[512];
    char name[PICK_MAX][64];
    unsigned char kind[PICK_MAX];
    int n;
} pk __attribute__((section(".scratch")));
static void pick_fill(void);
static int pick_closed(void *ctx, void *event) {
    pk.page = 0;
    timer_add(lock_rows_again, (void *)1, 0);
    return 0;
}
static int pick_click(void *ctx, void *event) {
    int i = (int)(long)ctx;
    if (i < 0 || i >= pk.n || pk.kind[i] == PICK_GRAY) return 0;
    char path[600];
    tk_snprintf(path, sizeof path, "%s/%s", pk.dir, pk.name[i]);
    if (pk.kind[i] == PICK_DIR) {
        if (strlen(path) < sizeof pk.dir) {
            tk_snprintf(pk.dir, sizeof pk.dir, "%s", path);
            pick_fill();
        }
        return 0;
    }
    lockscreen_use(path);
    navigator_back();
    return 0;
}
static int pick_key(void *ctx, void *event) {
    if (I(event, EVENT_KEY) == KEY_RETURN && strcmp(pk.dir, PICK_ROOT)) {
        char *slash = strrchr(pk.dir, '/');
        if (slash) *slash = 0;
        pick_fill();
        return 11; /* STOP */
    }
    return page_keyup(ctx, event);
}
static void pick_fill(void) {
    void *dir = opendir(pk.dir);
    pk.n = 0;
    for (struct dirent *e; dir && pk.n < PICK_MAX && (e = readdir(dir));) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof pk.name[0]) continue;
        /* as Files: the card's boot folder hides with Hide System Files on */
        if (hide_sys() && !strcmp(pk.dir, PICK_ROOT) && !strcasecmp(e->d_name, "boot")) continue;
        char path[600];
        unsigned info[36];
        tk_snprintf(path, sizeof path, "%s/%s", pk.dir, e->d_name);
        if (__xstat(3, path, info)) continue;
        int folder = (info[5] & 0170000) == 0040000; /* st_mode */
        int kind = PICK_GRAY, w = 0, h = 0;
        if (folder)
            kind = PICK_DIR;
        else if (photo_ext(strrchr(e->d_name, '.')) && picture_size(path, &w, &h) && w > 0 &&
                 h > 0 && LOCK_FITS(w, h))
            kind = PICK_OK;
        /* folders first, then by name */
        int at = pk.n++;
        while (at > 0 && (pk.kind[at - 1] != PICK_DIR) >= (kind != PICK_DIR) &&
               ((pk.kind[at - 1] != PICK_DIR) > (kind != PICK_DIR) ||
                strcasecmp(pk.name[at - 1], e->d_name) > 0)) {
            memcpy(pk.name[at], pk.name[at - 1], sizeof pk.name[0]);
            pk.kind[at] = pk.kind[at - 1];
            --at;
        }
        tk_snprintf(pk.name[at], sizeof pk.name[0], "%s", e->d_name);
        pk.kind[at] = (unsigned char)kind;
    }
    if (dir) closedir(dir);
    const char *title = strcmp(pk.dir, PICK_ROOT) ? strrchr(pk.dir, '/') + 1 : "Choose a Photo";
    void *view = page_list(pk.page, pk.page, 0, title, pk.n ? pk.n : 1, 48);
    for (int i = 0; i < pk.n; ++i) {
        if (pk.kind[i] == PICK_DIR) {
            page_row_into(view, i, pk.name[i], pick_click);
            continue;
        }
        void *item = page_row_detail(view, i, pk.name[i], 0, pick_click);
        void *label = item ? widget_get_child(item, 0) : (void *)0;
        if (label && pk.kind[i] == PICK_GRAY)
            widget_set_prop_int(label, "style:normal:text_color", (int)0xff9a9da3u);
    }
    if (!pk.n) {
        int none = access(PICK_ROOT, 0) != 0;
        neo_empty(pk.page, "pane_folder", none ? "No SD Card" : "No Photos",
                  none ? "Insert an SD card to choose a photo." : "Add photos to the SD card.");
    }
}
static void lock_pick(void) {
    if (pk.page || !(pk.page = page_open("core_page", pick_closed, pick_key))) return;
    tk_snprintf(pk.dir, sizeof pk.dir, "%s", PICK_ROOT);
    pick_fill();
}
static int lock_win_gone(void *ctx, void *event) {
    if (ctx == lock_win) lock_win = 0, lock_hint = 0, lock_small_drop();
    return 0;
}
extern void *sel_tile; /* navigation.c paint_selection: the grid tile the wheel is on */
void paint_round_rows(void *canvas, const rect_t *r, const stops_t *s, int R); /* navigation.c */
void *window_of(void *w);
/* The picked picture's check, top left: a disc in the accent with its mark. */
static void tile_check(void *w, void *canvas) {
    neo_box(canvas, 9, 9, 26, 26, 13, NB_KNOB);
    neo_box(canvas, 10, 10, 24, 24, 12, NB_ACC);
    neo_icon(w, canvas, "i_check_20", 12, 12, neo_on());
}
/* The camera tile's line, under the pictures, shows only while the tile is the one focused:
 * seen at its paint, changed on the pass after (a paint lays nothing out). */
static int lock_hint_on __attribute__((section(".scratch")));
/* The page follows the line, once "Wallpaper Set" is off the top. */
static int lock_hint_show(const void *info) {
    (void)info;
    return !lock_hint || ringnav_reveal(P(lock_hint, W_PARENT), widget_get_visible(lock_hint)) ? 0 : 8; /* RET_REPEAT */
}
static int lock_hint_apply(const void *info) {
    (void)info;
    if (lock_hint && widget_get_visible(lock_hint) != lock_hint_on) {
        widget_set_visible(lock_hint, lock_hint_on, 0);
        widget_layout(P(lock_hint, W_PARENT));
        widget_invalidate_force(P(lock_hint, W_PARENT), 0);
        if (lock_hint_show(0)) timer_add(lock_hint_show, (void *)0, 200);
    }
    return 0;
}
static void lock_hint_sync(void *camera) {
    if (!lock_hint || !camera) return;
    int on = camera == sel_tile;
    if (on != widget_get_visible(lock_hint)) {
        lock_hint_on = on;
        timer_add(lock_hint_apply, (void *)0, 0);
    }
}
int lockscreen_rows(void *win) {
    int result = stock_saverrows_trampoline(win);
    void *view = widget_lookup(win, "scroll_view", 1);
    if (!view || widget_count_children(view) < 2) return result;
    if (lock_win != win) {
        lock_win = win;
        widget_on(win, EVT_DESTROY, lock_win_gone, win);
    }
    lock_hint = 0;
    void *list = PICTURES, *last_item = 0;
    /* Lock Screen off: Wallpaper and its pictures go with it, Press to Wake stays */
    void *sw = widget_lookup(win, "img_switch", 1);
    int on = !sw || !tk_strcmp(widget_get_prop_str(sw, "image", ""), "switch_on");
    int bg = on && lock_background();
    /* stock's Show Time and About rows: their list items hide */
    void *show = widget_lookup(view, "imgtime_switch", 1);
    if (show) widget_set_visible(P(P(show, W_PARENT), W_PARENT), 0, 0);
    for (unsigned i = 0, n = widget_count_children(view); i < n; ++i) {
        void *item = widget_get_child(view, i);
        int has_tile = 0;
        for (unsigned c = 0, m = widget_count_children(item); c < m && !has_tile; ++c)
            has_tile = tk_str_start_with(widget_get_prop_str(widget_get_child(item, c), "name", ""),
                                         "image_");
        if (!has_tile) continue;
        /* a row of tiles: wide ones, three across, and only with the picture on */
        unsigned row_n = 0;
        for (unsigned c = 0, m = widget_count_children(item); c < m; ++c) {
            void *img = widget_get_child(item, c);
            const char *nm = widget_get_prop_str(img, "name", "");
            if (!tk_str_start_with(nm, "image_")) continue;
            widget_move_resize(img, LOCK_TILE_X + (int)row_n * (LOCK_TILE_W + LOCK_TILE_GAP), LOCK_TILE_Y, LOCK_TILE_W,
                               LOCK_TILE_H);
            widget_set_prop_int(img, "_corner", LOCK_R + LOCK_RING); /* the lit block's (navigation.c) */
            /* stock's badges (its check, its default's star): lockscreen_paint draws the check */
            for (unsigned b = 0, bn = widget_count_children(img); b < bn; ++b)
                widget_set_visible(widget_get_child(img, b), 0, 0);
            ++row_n;
        }
        widget_move_resize(item, I(item, W_X), I(item, W_Y), I(item, W_W), LOCK_TILE_ROW);
        if (!bg) widget_set_visible(item, 0, 0);
        last_item = item;
    }
    for (unsigned i = 0, n = list ? deque_size(list) : 0; i < n; ++i) {
        char name[16];
        tk_snprintf(name, sizeof name, "image_%u", i);
        void *img = widget_lookup(view, name, 1);
        if (img) image_base_set_image(img, ""); /* lockscreen_paint draws it */
    }
    /* the camera tile, last: in the last row's next place, or a row of its own */
    if (bg) {
        void *item = last_item;
        unsigned in_row = 0;
        for (unsigned c = 0, m = item ? widget_count_children(item) : 0; c < m; ++c)
            in_row += tk_str_start_with(widget_get_prop_str(widget_get_child(item, c), "name", ""),
                                        "image_");
        if (!item || in_row >= 3) {
            item = list_item_create(view, 0, 0, 375, LOCK_TILE_ROW);
            widget_use_style(item, "s_listitem_black");
            in_row = 0;
        }
        void *cam = image_create(item, LOCK_TILE_X + (int)in_row * (LOCK_TILE_W + LOCK_TILE_GAP), LOCK_TILE_Y,
                                 LOCK_TILE_W, LOCK_TILE_H);
        widget_set_prop_int(cam, "_corner", LOCK_R + LOCK_RING);
        widget_set_name(cam, LOCK_CAMERA);
        image_base_set_clickable(cam, 1);
        widget_set_focusable(cam, 1);
        widget_use_style(cam, "s_img_focuse");
        widget_on(cam, EVT_CLICK, lock_camera_click, 0);
    }
    switch_row(win, view);
    widget_restack(list_caption(view, "Shows when you wake your Q2."), 1);
    /* stock's About row (its title is the same words now): gone, Wallpaper is a switch */
    for (unsigned i = 0, n = widget_count_children(view); i < n; ++i) {
        void *item = widget_get_child(view, i);
        void *t = widget_lookup(item, "hscroll_label", 1);
        char s[40] = "";
        for (unsigned c = 0, m = widget_count_children(item); !t && c < m; ++c) {
            void *b = widget_get_child(item, c);
            for (unsigned k = 0, bn = widget_count_children(b); k < bn; ++k)
                if (!tk_strcmp(widget_get_type(widget_get_child(b, k)), "hscroll_label"))
                    t = widget_get_child(b, k);
        }
        if (t && !widget_get_text_utf8(t, s, sizeof s) && !tk_strcmp(s, "Wallpaper"))
            widget_set_visible(item, 0, 0);
    }
    /* Wallpaper, a switch row of its own, and the camera's line at the end */
    lock_bg_row = 0;
    if (on) {
        void *label = list_row(view, (const char *)0, lock_bg_click, (void *)0);
        list_toggle(label, "Wallpaper", bg);
        lock_bg_row = P(P(label, W_PARENT), W_PARENT);
        widget_restack(lock_bg_row, 2);
    }
    lock_hint = bg ? list_caption(view, "Add a photo up to 720 x 540 pixels.") : (void *)0;
    if (lock_hint) widget_set_visible(lock_hint, 0, 0); /* list_caption's item, the view's last: under the pictures */
    /* Q2 Core 1.4.4: Press to Wake, how Center wakes the screen, here rather than Controls */
    {
        extern void pod_rows(void *win, const char *view_name, int first, int n,
                             const char *const *icons);
        static const char *const wake_icon[] = { "system_keylock" };
        unsigned before = widget_count_children(view);
        pod_rows(win, "scroll_view", POD_WAKE, 1, wake_icon);
        if (widget_count_children(view) > before) {
            widget_restack(widget_get_child(view, before), 2);
            widget_restack(list_caption(view, "Press Center to wake the screen."), 3);
        }
    }
    widget_layout(view);
    return result;
}

/* x, y, w, h of the canvas lie outside what this paint draws again, with room for a tall letter and a shadow. */
static int ls_out(void *canvas, int x, int y, int w, int h) {
    int old[4], clip[4];
    return !clip_within(canvas, old, clip, I(canvas, CANVAS_X) + x - 10, I(canvas, CANVAS_Y) + y - 10, w + 20, h + 20);
}
/* neo_line and neo_wide_line, for words that may lie there: they are not measured and set for nothing. */
static void ls_line(void *canvas, const char *s, int x, int y, int w, int h, int px, int face, unsigned color, int align) {
    if (!ls_out(canvas, x, y, w, h)) neo_line(canvas, s, x, y, w, h, px, face, color, align);
}
static void ls_label(void *canvas, void *label, int x, int y, int w, int h, int px, int face, unsigned color) {
    if (label && !ls_out(canvas, x, y, w, h))
        neo_wide_line(canvas, widget_get_text(label), x, y, w, h, px, face, color, WORDS_LEFT);
}
/* h rows of black (lk.tint) over the whole width from y, its alpha from a (of 255) to none at the far end; up: at the foot. */
static void ls_shade(void *canvas, int y, int h, int a, int up) {
    for (int j = 0; j < h; ++j) {
        unsigned v = (unsigned)(a * (2 * (up ? j : h - 1 - j) + 1) / (2 * h));
        if (!v) continue;
        stock_canvas_set_fill_color(canvas, v << 24 | lk.tint);
        canvas_fill_rect(canvas, 0, y + j, 375, 1);
    }
}
/* The whole screen but the slider. */
static void ls_page(void *w, void *canvas) {
    if (lk.mode == LS_SONG && lk.picture)
        neo_blur(canvas, lk.cover_key != 0, 0, 0, 375, 320);
    else if (lk.mode == LS_SONG) { /* Wallpaper off: the song on black; the big clock is the other view, or no song */
        stock_canvas_set_fill_color(canvas, 0xff000000u);
        canvas_fill_rect(canvas, 0, 0, 375, 320);
    } else if (lk.mode == LS_PICTURE) {
        /* the shade under the clock: one long eased curve, with no flat part and no end to be seen */
        for (int y = 0, most = lk.dim * 9 / 8 > 90 ? lk.dim * 9 / 8 : 90; y < 160; ++y) {
            int a = (int)((float)most * (1 - (float)(y * y) * (float)(480 - 2 * y) / (160.f * 160 * 160)) + .5f);
            if (!a) continue;
            stock_canvas_set_fill_color(canvas, (unsigned)a << 24 | lk.tint);
            canvas_fill_rect(canvas, 0, y, 375, 1);
        }
        ls_shade(canvas, 200, 120, 107, 1);
    } else {
        char s[80];
        stock_canvas_set_fill_color(canvas, 0xff000000u);
        canvas_fill_rect(canvas, 0, 0, 375, 320);
        neo_big_time(canvas, lk.time, 58, 104);
        tk_snprintf(s, sizeof s, "%s, %s", lk.day, lk.date);
        if (lk.date[0]) neo_line(canvas, s, 0, 166, 375, 24, 19, PLAIN, 0xe0ffffffu, WORDS_CENTRE);
        return;
    }
    unsigned ink = lk.mode == LS_SONG ? 0xebffffffu : WHITE;
    if (lk.mode == LS_PICTURE) { /* a soft shadow, for a bright wallpaper */
        ls_line(canvas, lk.time, 44, 27, 160, 52, 46, HUGE, 0x40000000u, WORDS_LEFT);
        ls_line(canvas, lk.day, 159, 31, 170, 23, 17, PLAIN, 0x6e000000u, WORDS_RIGHT);
        ls_line(canvas, lk.date, 159, 54, 170, 23, 17, PLAIN, 0x6e000000u, WORDS_RIGHT);
    }
    ls_line(canvas, lk.time, 44, 26, 160, 52, 46, HUGE, WHITE, WORDS_LEFT);
    ls_line(canvas, lk.day, 159, 30, 170, 23, 17, PLAIN, ink, WORDS_RIGHT);
    ls_line(canvas, lk.date, 159, 53, 170, 23, 17, PLAIN, ink, WORDS_RIGHT);
    if (lk.mode != LS_SONG) return;
    rect_t times = LS_TIMES;
    if (!ls_out(canvas, LS_X - 8, 84, 136, 138)) /* its shadow's box */
        neo_song_cover(w, canvas, lk.cover ? widget_get_prop_str(lk.cover, "image", "") : "", lk.cover_key != 0, LS_X, 92);
    ls_label(canvas, lk.title, 172, 96, 170, 25, 19, SEMI, WHITE);
    ls_label(canvas, lk.artist, 172, 123, 170, 23, 17, PLAIN, 0xe6ffffffu);
    ls_line(canvas, lk.album, 172, 146, 170, 23, 17, PLAIN, 0xccffffffu, WORDS_LEFT);
    ls_line(canvas, lk.at, times.x, times.y, times.w, times.h, 17, PLAIN_NUM, 0xe6ffffffu, WORDS_LEFT);
    ls_line(canvas, lk.place, times.x + 60, times.y, times.w - 60, times.h, 17, PLAIN_NUM, 0xe6ffffffu, WORDS_RIGHT);
}

/* The slider's words, a of 255: a quiet white, and the shine over them, the same words brighter the nearer its middle. */
static void ls_words(void *canvas, unsigned a) {
    static const char words[] = "slide to unlock";
    enum { X = LS_WORDS - 110, STEP = 8 };
    if (lk.mode == LS_PICTURE) /* a soft shadow, for a bright wallpaper */
        neo_line(canvas, words, X, 1, 220, LS_TRACK_H, 19, PLAIN, a * 90 / 255 << 24, WORDS_CENTRE);
    lk.words_w = neo_line(canvas, words, X, 0, 220, LS_TRACK_H, 19, PLAIN, a * 184 / 255 << 24 | 0xffffffu, WORDS_CENTRE);
    int at = lk.shine, old[4], clip[4];
    if (at == LS_SHINE_FROM) return;
    for (int d = -LS_SHINE_HALF; d < LS_SHINE_HALF; d += STEP) {
        int off = d + STEP / 2, x = LS_WORDS + at + d;
        off = off < 0 ? -off : off;
        if (x < X || x + STEP > X + 220) continue;
        float part = 1 - (float)off / LS_SHINE_HALF;
        unsigned light = (unsigned)((float)a * part * part * (3 - 2 * part));
        if (!light || !clip_within(canvas, old, clip, I(canvas, CANVAS_X) + x, I(canvas, CANVAS_Y), STEP, LS_TRACK_H)) continue;
        canvas_set_clip_rect(canvas, clip);
        neo_line(canvas, words, X, 0, 220, LS_TRACK_H, 19, PLAIN, light << 24 | 0xffffffu, WORDS_CENTRE);
        canvas_set_clip_rect(canvas, old);
    }
}

/* ringnav_paint_bg (on 1) and ringnav_paint (0), for every widget: in the song's view our page covers the lock window's
 * picture whole, so stock's own drawing of it, between the two, gets a clip off the screen. Its picture stays loaded and
 * named: the other view has it back with its first paint. */
void lockscreen_under(void *w, void *canvas, int on) {
    static const int off[4] = { 750, 640, 1, 1 };
    if (!w || w != (on ? lk.img : lk.held)) return;
    if (!on)
        canvas_set_clip_rect(canvas, lk.clip), lk.held = 0;
    else if (lk.mode == LS_SONG && lk.picture && P(canvas, CANVAS_LCD))
        canvas_get_clip_rect(canvas, lk.clip), canvas_set_clip_rect(canvas, off), lk.held = w;
}

/* ringnav_paint (the border hook, after stock painted the widget) calls this for every widget: the lock window's
 * picture (ls_page), the slider, and in the picker a thumbnail: its built-in, rendered on first sight. */
void lockscreen_paint(void *w, void *canvas) {
    if (!w) return;
    /* the page's tiles: a picture, whatever it comes from, fills its tile, with the check on the picked one; the lit
     * block round the one the wheel is on is the selection's (navigation.c), as stock's own badges are hidden */
    const char *wn = lock_win && P(canvas, CANVAS_LCD) && window_of(w) == lock_win ? widget_get_prop_str(w, "name", "") : "";
    if (tk_str_start_with(wn, "image_")) {
        unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR), at = (unsigned)atoi(wn + 6);
        void *list = PICTURES;
        const char *name = list && at < deque_size(list) ? deque_at(list, at) : (void *)0;
        void *bm = name ? lock_tile(w, at, name) : (void *)0;
        int tw = I(w, W_W) - 2 * LOCK_RING, th = I(w, W_H) - 2 * LOCK_RING;
        rect_t from = { 0, 0, tw, th }, to = { LOCK_RING, LOCK_RING, tw, th };
        if (bm)
            canvas_draw_image(canvas, bm, &from, &to);
        else
            neo_box(canvas, to.x, to.y, tw, th, LOCK_R, NB_QUIET);
        if (name && !strcmp(name, PICTURE)) tile_check(w, canvas);
        stock_canvas_set_fill_color(canvas, fill);
        return;
    }
    if (!tk_strcmp(wn, LOCK_CAMERA)) {
        /* the last tile: a plus, another picture's */
        unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
        int tw = I(w, W_W), th = I(w, W_H);
        if (w != sel_tile)
            neo_box(canvas, LOCK_RING, LOCK_RING, tw - 2 * LOCK_RING, th - 2 * LOCK_RING, LOCK_R, NB_BTN);
        unsigned ink = w == sel_tile ? neo_on() : neo_ink();
        stock_canvas_set_fill_color(canvas, 0xff000000u | (ink & 255) << 16 | (ink & 0xff00u) | (ink >> 16 & 255));
        canvas_fill_rect(canvas, tw / 2 - 1, th / 2 - 10, 3, 21);
        canvas_fill_rect(canvas, tw / 2 - 10, th / 2 - 1, 21, 3);
        stock_canvas_set_fill_color(canvas, fill);
        lock_hint_sync(w);
        return;
    }
    if (w && w == lk.veil && lk.fade > 0 && P(canvas, CANVAS_LCD)) { /* the flip's black */
        unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
        stock_canvas_set_fill_color(canvas, (unsigned)(lk.fade > 255 ? 255 : lk.fade) << 24);
        canvas_fill_rect(canvas, 0, 0, 375, 320);
        stock_canvas_set_fill_color(canvas, fill);
        return;
    }
    if ((w != lk.img && w != lk.slider) || !P(canvas, CANVAS_LCD)) return;
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    if (w == lk.img)
        ls_page(w, canvas);
    else {
        int x = LS_KNOB_IN + lk.knob, old[4], clip[4];
        if (P(canvas, CANVAS_LCD) == dither_lcd() &&
            clip_within(canvas, old, clip, I(canvas, CANVAS_X), I(canvas, CANVAS_Y), LS_TRACK_W, LS_TRACK_H) &&
            clip[2] == LS_TRACK_W && clip[3] == LS_TRACK_H)
            lk.shine = ls_shine_at(); /* all of it is drawn on the screen: as it stands now */
        unsigned a = lk.knob >= 90 ? 0 : (unsigned)(255 - lk.knob * 255 / 90); /* the words fade as the knob leaves */
        lk.glass = neo_lens(canvas, LS_TRACK_W, LS_TRACK_H, !lk.glass);
        if (a) ls_words(canvas, a);
        neo_box(canvas, x, LS_KNOB_IN, LS_KNOB_W, LS_KNOB_H, LS_KNOB_H / 2, NB_KNOB);
        neo_icon(w, canvas, "i_arrow_26", x + (LS_KNOB_W - 26) / 2, LS_KNOB_IN + (LS_KNOB_H - 26) / 2, 0xff3a3f49u);
    }
    stock_canvas_set_fill_color(canvas, fill);
}

/* Unlock: stock's own handler for its lock window's slide (0x542788: it ends the window's timer
 * and closes it, and the window's close clears g_lockscreen_pageflag), called a moment after the
 * touch, outside its dispatch. Q2 Core played stock a slide of its own until 1.0.0's first days; on
 * the Q2 stock did not always take it, and the knob sat at the end of a locked screen. */
#define LS_STEP_MS 16
#define LS_FLIP_MS 1000
/* The clock held LS_FLIP_MS with a queue: the other view. Q2 Core 1.1 (bug B): one view at a time,
 * through black. The veil over the whole window darkens the old view (LS_FADE_MS), the view
 * changes under it, and it lifts off the new one; never the window's own opacity, which let the
 * page under the lock window show through. */
#define LS_FADE_MS 160
static int ls_fade(const void *info) {
    (void)info;
    unsigned t = (unsigned)time_now_ms() - lk.fade_at;
    if (!lk.img || !lk.veil) {
        lk.fade_timer = 0, lk.fade = 0;
        return 0;
    }
    if (t < LS_FADE_MS) {
        lk.fade = (int)(t * 255 / LS_FADE_MS);
    } else if (t < 2 * LS_FADE_MS) {
        if (!lk.turned) { /* the turn, once, at the darkest */
            lk.turned = 1;
            lk.flip = !lk.flip;
            ls_sync(1);
        }
        lk.fade = 255 - (int)((t - LS_FADE_MS) * 255 / LS_FADE_MS);
    } else {
        lk.fade = 0;
        lk.fade_timer = 0;
        widget_invalidate_force(lk.win, 0);
        return 0;
    }
    widget_invalidate_force(lk.win, 0);
    return 8; /* RET_REPEAT */
}
static int ls_flip(const void *info) {
    (void)info;
    lk.hold_timer = 0;
    if (!lk.hold || !lk.img || !lk.queue) return 0;
    lk.hold = 0;
    reset_poweroptions_timer(1, 1, 1);
    if (!lk.veil) { /* no veil: the turn alone */
        lk.flip = !lk.flip;
        ls_sync(1);
        return 0;
    }
    lk.fade_at = (unsigned)time_now_ms();
    lk.turned = 0; /* ls_fade's turn not made yet */
    lk.fade = 1;
    stop_timer(&lk.fade_timer);
    lk.fade_timer = timer_add(ls_fade, (void *)0, 16);
    return 0;
}
static int ls_open(const void *info) {
    (void)info; /* a timer hands its own record, not the context */
    if (lk.win) saver_unlock(lk.win, (void *)0);
    return 0; /* RET_OK: this timer's end */
}


/* ringnav_input, for a pointer event while the lock window is open: 1, and stock never sees it.
 * Only the knob takes a finger: it follows it along the track, springs back when let go short of
 * the end, and at the end unlocks. Unlocking is stock's own: its lock window closes on a quick
 * slide to the right, so one is played to it from the real down, move and up just seen. */
int lockscreen_touch(void *wm, void *e, unsigned type) {
    if (!lk.img || !lk.slider || !e) return 0;
    /* an input event's place is the panel's, a quarter turn from the screen's: x up the screen from
     * its bottom edge, y across it */
    int x = I(e, EVENT_Y), y = 319 - I(e, EVENT_X), k = type == EVT_POINTER_FIRST ? 0 : type == 0x101 ? 1 : type == 0x103 ? 2 : -1;
    if (lk.step) return 1; /* opening */
    if (k == 0) {
        int kx = LS_X + LS_KNOB_IN + lk.knob, ky = LS_TRACK_Y + (LS_TRACK_H - LS_KNOB_H) / 2;
        lk.drag = x >= kx - LS_GRAB && x < kx + LS_KNOB_W + LS_GRAB && y >= ky - LS_GRAB &&
                  y < ky + LS_KNOB_H + LS_GRAB;
        lk.drag_dx = x - kx;
        if (lk.drag) reset_poweroptions_timer(1, 1, 1);
        /* the clock, top left (large in the middle with no picture): held, it flips the view */
        lk.hold = !lk.drag && lk.queue &&
                  (lk.mode == LS_CLOCK ? y >= 44 && y < 170 : x < 220 && y < 80);
        lk.hold_x = x, lk.hold_y = y;
        stop_timer(&lk.hold_timer);
        if (lk.hold) lk.hold_timer = timer_add(ls_flip, (void *)0, LS_FLIP_MS);
    } else if (k == 1 && lk.hold) {
        if ((unsigned)(x - lk.hold_x + 14) > 28 || (unsigned)(y - lk.hold_y + 14) > 28) lk.hold = 0;
    } else if (k == 1 && lk.drag) {
        int at = x - lk.drag_dx - LS_X - LS_KNOB_IN;
        lk.knob = at < 0 ? 0 : at > LS_TRAVEL ? LS_TRAVEL : at;
    } else if (k != 1) { /* up, or the touch was lost */
        /* let go, or the finger ran off the glass: either way past LS_DONE is a slide meant */
        int done = lk.drag && lk.knob >= LS_DONE;
        lk.hold = 0;
        stop_timer(&lk.hold_timer);
        lk.drag = 0;
        lk.knob = done ? LS_TRAVEL : 0;
        if (done) lk.step = 1, timer_add(ls_open, (void *)0, LS_STEP_MS);
    }
    if (lk.slider) widget_invalidate_force(lk.slider, 0);
    return 1;
}
