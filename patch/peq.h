#ifndef Q2_PEQ_H
#define Q2_PEQ_H

#define STR_(x) #x
#define STR(x) STR_(x) /* a macro's value as a string literal */

#ifdef PEQ_HOST
#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* mmap64 */
#endif
#include <fcntl.h>
#include <sys/mman.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include <signal.h>
#define child_exit _exit
#define chapter_kill kill
static inline void child_oom_first(void) {
    int fd = open("/proc/self/oom_score_adj", O_WRONLY);
    if (fd >= 0) write(fd, "1000", 4), close(fd);
}
static inline void crash_note(const char *path, const char *file, const char *log, unsigned every,
                              unsigned *n) {
    (void)path, (void)file, (void)log, (void)every, (void)n; /* the device's crash log only */
}
#else
#include "peq_platform.h"
#define PEQ_ROOT "" /* host tests pass a scratch directory */
void child_exit(int status) __attribute__((noreturn));
int chapter_kill(int pid, int sig); /* chapters.c: kill(2), which demo does not import */
void child_oom_first(
    void); /* between fork and exec: the OOM killer takes this child, not demo (#169) */
void ringnav_clean_end(
    void); /* a clean end begins: the watchdog stops, the state record goes (system.c) */
void reboot_record(void *caller); /* a Bluetooth abnormal reboot's q2-crash.log (system.c) */
int card_mounted(void);           /* /proc/mounts has the card (system.c) */
void favourites_scanned(void); /* playlist_repair.c: a library scan ended */
int card_none(void);              /* no SD card and no USB drive: no songs to reach (system.c) */
/* The crash log's record of a long job's current file and demo's memory (tags.c) */
void crash_note(const char *path, const char *file, const char *log, unsigned every, unsigned *n);
#ifdef canvas_set_fill_color
/* Light Mode: every colour the payload draws passes ui_ink (theme_engine.c) on its way to these
 * stock setters, as stock's own colours pass the style and image hooks. stock_* sets a colour read
 * back from the LCD, which has passed already. */
unsigned ui_ink(unsigned rgba);
unsigned ui_ink_raw(unsigned raw);
static inline int stock_canvas_set_fill_color(void *c, unsigned x) {
    return canvas_set_fill_color(c, x);
}
static inline int stock_canvas_set_text_color(void *c, unsigned x) {
    return canvas_set_text_color(c, x);
}
static inline int stock_canvas_set_stroke_color(void *c, unsigned x) {
    return canvas_set_stroke_color(c, x);
}
static inline int ink_canvas_fill_rounded_rect(void *c, const void *r, const void *g,
                                               const void *color, unsigned radius) {
    unsigned v = ui_ink(*(const unsigned *)color);
    return canvas_fill_rounded_rect(c, r, g, &v, radius);
}
static inline int ink_canvas_stroke_rounded_rect(void *c, const void *r, const void *g,
                                                 const void *color, unsigned radius, unsigned w) {
    unsigned v = ui_ink(*(const unsigned *)color);
    return canvas_stroke_rounded_rect(c, r, g, &v, radius, w);
}
static inline int stock_vgcanvas_set_fill_color(void *vg, unsigned x) {
    return vgcanvas_set_fill_color(vg, x);
}
static inline int ink_vgcanvas_set_fill_color(void *vg, unsigned x) {
    return vgcanvas_set_fill_color(vg, ui_ink(x));
}
static inline int ink_vgcanvas_set_stroke_color(void *vg, unsigned x) {
    return vgcanvas_set_stroke_color(vg, ui_ink(x));
}
static inline int ink_vgcanvas_set_fill_linear_gradient(void *vg, float sx, float sy, float ex,
                                                        float ey, unsigned from, unsigned to) {
    return vgcanvas_set_fill_linear_gradient(vg, sx, sy, ex, ey, ui_ink(from), ui_ink(to));
}
#undef canvas_set_fill_color
#undef canvas_set_text_color
#undef canvas_set_stroke_color
#undef canvas_fill_rounded_rect
#undef canvas_stroke_rounded_rect
#undef vgcanvas_set_fill_color
#undef vgcanvas_set_stroke_color
#undef vgcanvas_set_fill_linear_gradient
#define canvas_set_fill_color(c, x) stock_canvas_set_fill_color(c, ui_ink(x))
#define canvas_set_text_color(c, x) stock_canvas_set_text_color(c, ui_ink(x))
#define canvas_set_stroke_color(c, x) stock_canvas_set_stroke_color(c, ui_ink(x))
#define canvas_fill_rounded_rect ink_canvas_fill_rounded_rect
#define canvas_stroke_rounded_rect ink_canvas_stroke_rounded_rect
#define vgcanvas_set_fill_color ink_vgcanvas_set_fill_color
#define vgcanvas_set_stroke_color ink_vgcanvas_set_stroke_color
#define vgcanvas_set_fill_linear_gradient ink_vgcanvas_set_fill_linear_gradient
#endif
#endif
#include "theme.h"

#define PEQ_BANDS 30 /* 10 per side plus 10 shared, as L/R APO files use */
#define PEQ_CHANNELS 8
#define PEQ_FILE_LIMIT 16384
#define PEQ_LINE_LIMIT 512
#define PEQ_ACTIVE PEQ_ROOT "/mnt/data/peq-active"
#define PEQ_SAVED PEQ_ROOT "/mnt/data/peq-presets"
#define PEQ_IMPORT PEQ_ROOT "/mnt/mmc/EQ"
#define EQ_OUTPUTS                                                                                 \
    PEQ_ROOT "/mnt/data/peq-outputs" /* EQ per Output: an eq_state per output, and owner */
#define EQ_DEVICES 32                /* Bluetooth devices remembered at once */

/* Versioned disk representation: fixed-width fields, no pointers or implicit padding.
 * enabled: 0 off, 1 both channels, 2 left only, 3 right only (v1 files hold 0 or 1).
 * balance: dB, above 0 turns the left channel down, below 0 the right (v2 only).
 * automatic: the preamp is 1 Auto (the player cuts each rate's own peak; preamp holds the 48 kHz
 * cut), 2 picked (an import's own preamp too), 0 never picked (saved before 1.3.6: PEQ_PRESET_V2
 * bytes, or imported before 1.4.4), which the UI and PEQ playback also take as Auto. */
typedef struct {
    int enabled, type;
    double frequency, gain, q;
} peq_band;
typedef struct {
    int count, bypass;
    double preamp;
    peq_band bands[PEQ_BANDS];
    double balance;
    int automatic, spare;
} peq_preset;
#define PEQ_PRESET_V2 __builtin_offsetof(peq_preset, automatic)
typedef struct {
    unsigned line;
    const char *reason;
} peq_error;
typedef struct {
    double b0, b1, b2, a1, a2;
} peq_coeff;
typedef struct {
    peq_coeff c[PEQ_BANDS];
    double z[PEQ_CHANNELS][PEQ_BANDS][2], gain[PEQ_CHANNELS];
    int bypass, used, only[PEQ_BANDS]; /* used: bands past it are identity with zero memory; only: 0
                                          every channel, else channel only-1 */
} peq_engine;
/* The EQ state (docs/internals.md#3eq), PEQ_ACTIVE's Q2PEQ03 record, replaced whole: which EQ plays
 * (mode, EQ_*), the last applied PEQ and the 3EQ, its three fixed bands (eq3_bands) and their
 * headroom preamp. hold: Off, but the 3EQ's preamp kept while its page compares against bypass. */
enum { EQ_OFF, EQ_3, EQ_PEQ };
typedef struct {
    int mode, hold;
    peq_preset peq, eq3;
} eq_state;
typedef struct {
    peq_engine current, next, pending;
    int rate, channels, ramp, ramp_length, waiting;
} peq_dsp;

void peq_default(peq_preset *p);
int peq_valid(const peq_preset *p);
int peq_parse(const char *text, unsigned size, peq_preset *out, peq_error *error);
int peq_number(const char *s, double *out);
int peq_import_file(const char *path, peq_preset *out, peq_error *error);
int peq_load(const char *path, peq_preset *out);
int peq_load_active(peq_preset *p); /* the effective preset (eq_effective); 0 if none was read */
int peq_save(const char *path, const peq_preset *p, int replace);
void eq3_bands(peq_preset *p, const double gain[3]);
int eq_load(eq_state *s); /* 0: no readable state, s holds the defaults */
int eq_save(const eq_state *s);
int eq_load_from(const char *path, eq_state *s), eq_save_to(const char *path, const eq_state *s);
int peq_save_file(const char *path, const char *magic, const void *data, unsigned size);
void eq_effective(const eq_state *s, peq_preset *out);
int peq_compile(const peq_preset *p, int rate, peq_engine *out); /* the saved preamp, Auto or not */
void peq_response(const peq_engine *e, int rate, double f, double *l, double *r);
/* Auto's preamp at rate, dB: what the player plays */
double peq_auto(const peq_preset *p, int rate);
void peq_reset(peq_dsp *d, int rate, int channels, const peq_preset *p);
int peq_update(peq_dsp *d, const peq_preset *p);
void peq_process(peq_dsp *d, float *audio, unsigned frames);
/* A settled stereo block on the SIMD unit (peq_msa.c), the same bits as the plain C's; 0: not run. peq_simd is it where
 * peq_player.c found it to work, else null. */
typedef int peq_block(peq_engine *e, const int *list, int n, float *audio, unsigned frames);
extern peq_block *peq_simd;
int peq_msa(peq_engine *e, const int *list, int n, float *audio, unsigned frames);

/* The visualizer's PCM tap (docs/internals.md#visualizer-ipod): hciplayer's filter writes what
 * plays, its first two channels and above 48 kHz every rate / 44100th frame, to ring[seq %
 * VIS_RING], then sets rate (of the ring), stamp (CLOCK_MONOTONIC ns of that write) and seq, the
 * frames written. demo creates the file, sized, under another name and renames it, so it never maps
 * a short one, and bumps want each frame it shows: a second of audio without a bump and the writer
 * stops copying. */
#define VIS_FILE PEQ_ROOT "/tmp/q2vis"
#define VIS_RING 65536 /* a power of two: 1.5 s at 44.1 kHz, room for VIS_LATENCY_MS */
typedef struct {
    unsigned seq, rate;
    long long stamp;
    unsigned want, pad;
    float ring[VIS_RING][2];
} vis_tap;
long long now_ns(void);
unsigned long long now_ms(void);
int have_msa(void); /* peq_player.c: the SIMD unit is there */
/* Crossfade (docs/internals.md#crossfade): demo writes the next track change's fade, an int in ms,
 * 0 for none; hciplayer's filter maps the file read-only and holds the outgoing track's tail for
 * it. */
#define XFADE_FILE                                                                                 \
    PEQ_ROOT "/tmp/q2xfade" /* the next fade's ms (XF_MS), under demo's count of stops (XF_STOPS)  \
                             */
#define XF_MS 0xffff
#define XF_STOPS 16
/* Mono Audio: demo writes an int, 1 to mix both channels into each; hciplayer's filter and q2video
 * map it read-only (video.c keeps its own copy of the path). */
#define MONO_FILE PEQ_ROOT "/tmp/q2mono"
#define SWAP_FILE PEQ_ROOT "/tmp/q2swap"
/* Real Surround Sound: 1 while it is on for the headphones that play (sound_effects.c). */
#define SURROUND_FILE PEQ_ROOT "/tmp/q2surround"
/* 1 while the screen is off in the middle of a track (sound_effects.c player_dark): hciplayer fills its buffer less
 * often then (hci_fill_wait, docs/internals.md#battery). */
#define DARK_FILE PEQ_ROOT "/tmp/q2dark"
/* The filter counts the blocks it plays here, an int demo makes: how demo knows it is in the chain (peq_chain). */
#define CHAIN_FILE PEQ_ROOT "/tmp/q2chain"
/* AirPlay (docs/internals.md#airplay-sender): the q2-airplay card app makes CAST_FILE, a cast_tap,
 * whole under another name and renames it, and keeps it. While the app reads (want, its CAST_CLOCK,
 * less than CAST_STALE old) hciplayer's filter puts what plays into ring[seq % CAST_RING] at
 * CAST_RATE, 16-bit, then sets id, pts_ms and stamp, then seq; mute set, it also skips the EQ and
 * silences the Q2's own output. A seek or a skip (not a song running into the next) sets jump_seq,
 * then bumps jumps. demo writes its part each pass and the playing song's tags to CAST_TRACK; it
 * reads the app's state and the speaker's place in the song, for the lyrics. The app (q2-airplay's
 * tap.go) mirrors this layout. */
#define CAST_FILE PEQ_ROOT "/tmp/q2cast"
#define CAST_TRACK PEQ_ROOT "/tmp/q2cast.track"
#define CAST_MAGIC 0x31544351u /* "QCT1" */
#define CAST_RATE 44100
#define CAST_RING 262144 /* a power of two: 5.9 s at CAST_RATE */
#define CAST_CLOCK(ns)                                                                             \
    ((unsigned)((unsigned long long)(ns) >> 20)) /* 1.048576 ms ticks: no division */
#define CAST_STALE 1430                          /* 1.5 s of ticks: demo lets go first */
#define CAST_STALE_PLAYER                                                                          \
    1900 /* 2 s: then the filter, its output 500 ms behind in ALSA's buffer                        \
          */
enum { CAST_OFF, CAST_CONNECTING, CAST_ON };
typedef struct {
    unsigned magic, size;
    /* the app's */
    /* clang-format off */
    unsigned want;   /* CAST_CLOCK while it reads */
    int mute;        /* the Q2's own output silent, its EQ skipped */
    int state;       /* CAST_*, for demo */
    int pos_ms;      /* the speaker's place in the song of filter instance pos_id, at pos_at (CAST_CLOCK) */
    unsigned pos_id, pos_at;
    int pos_run;     /* 1 while it plays on from there */
    char speaker[64];
    /* the filter's */
    unsigned seq;    /* frames written */
    unsigned id;     /* the filter instance (one a song) of the frame before seq */
    int pts_ms;      /* that frame's place in its song */
    unsigned jumps, jump_seq;
    int dsd;         /* the song plays through untouched (DSD, DoP): nothing to send */
    int spk;         /* the app's: the speaker's volume (0-100), as it said or the Q2 last set it */
    long long stamp; /* CLOCK_MONOTONIC ns of the last write */
    /* demo's */
    unsigned beat;   /* bumped each pass */
    int status;      /* mclGetPlayStatus: 1 stopped, 2 playing, 3 paused */
    int volume, maxvol; /* volume: the speaker's (0-100) while one plays, else -1 (also the filter's
                         * mute until demo has the earphones' level back) */
    unsigned track;  /* CAST_TRACK's writes */
    unsigned spk_seq; /* the app's: bumped with each spk (0: an app that never says) */
    /* clang-format on */
    short ring[CAST_RING][2];
} cast_tap;
_Static_assert(__builtin_offsetof(cast_tap, stamp) == 128 &&
                   __builtin_offsetof(cast_tap, ring) == 160,
               "q2-airplay's cast_tap layout");
/* The wired outputs' wait (docs/internals.md#wired-start): demo writes now_ms, never 0, at a press
 * that starts a track or seeks, and 0 at a natural change; hciplayer reads it at init's end and
 * seek's unmute. */
#define PRESS_FILE PEQ_ROOT "/tmp/q2press"
extern int
    press_natural; /* crossfade.c: inside a track change nobody pressed for, nothing stamps */
void press_stamp(void), press_forget(void);
/* An unpause goes back to where the fade began (docs/internals.md#unpause): demo writes now_ms,
 * never 0, just before a pause's mute; hciplayer reads it at the resume. */
#define MUTE_FILE PEQ_ROOT "/tmp/q2mute"
void mute_stamp(void);
/* Soft stop (crossfade.c): the ramp before a pause, the level back under the closed line, the fade
 * before a manual change of track, and the poll that opens the line if no start followed. */
void soft_ramp(void), soft_restore(void), soft_cut(void), soft_poll(void);
int soft_waiting(void); /* soft_poll has a line to open again */
/* librespot (spotify.c) and its restart loop, whose pid its launcher left, stopped: Spotify's idle
 * stop and Home's Rockbox row, which lets ALSA go too. A q2video sink ends with librespot's pipe.
 */
#define SPOT_OUT "/tmp/q2-librespot.out" /* the output for the card's aplay.sh, none on the DAC */
#define SPOT_DOWNLOAD                                                                              \
    "/tmp/q2-librespot.download" /* backend download progress, independent of playback */
#define SPOT_KILL                                                                                  \
    "kill -9 $(cat /tmp/q2-librespot); killall -9 librespot aplay; "                               \
    "rm -f /tmp/q2-librespot /tmp/q2-librespot.state " SPOT_OUT " " SPOT_DOWNLOAD
double decibels(double power); /* 10 log10 */

/* Audited against hciplayer 9c3f8c6d… and MPlayer 1.3.0 libaf/af.h: the filter peq_player.c opens.
 */
typedef struct {
    void *audio;
    int len, rate, nch, format, bps;
} af_data;
typedef struct af_instance {
    const void *info;
    int (*control)(struct af_instance *, int, void *);
    void (*uninit)(struct af_instance *);
    af_data *(*play)(struct af_instance *, af_data *);
    void *setup;
    af_data *data;
    struct af_instance *next, *prev;
    double delay, mul;
} af_instance;
/* One gain for all channels. top: the frame's peak as the output gets it. Over full scale it comes
 * down at once, and held, what is left of the cut, goes back over 100 ms; within left frames, the
 * end of a mix, if given. */
static inline float peak_gain(float *held, float top, float release, unsigned left) {
    float over = top > 1 ? top - 1 : 0;
    if (!over && !*held) return 1;
    float next = over >= *held ? over : over + (*held - over) * release;
    if (next > over && left) {
        float end = *held - *held / left;
        if (end < next) next = end > over ? end : over;
    }
    *held = next > 1e-7f ? next : 0;
    return *held ? (1.0f - 0x1p-23f) / (1 + *held) : 1;
}
typedef struct {
    struct surround *room; /* 0 while it is off */
    int rate, started, unavailable;
    float cut; /* 0 to 1: how far down a song the room can't take is (peq_player.c sur_level) */
} surround_dsp;
void surround_run(surround_dsp *d, float *a, unsigned frames, int on); /* surround.c */
/* id: one per filter instance, for crossfade and the carried filter memory; fresh: negotiated, not
 * yet played; ending: its last block was filtered near the track's end */
typedef struct {
    peq_dsp dsp;
    peq_preset preset;
    int id, fresh, ending;
    surround_dsp sur;
    double position; /* the last block's end in its song, s; -1 before the first */
} player_state;

/* The payload's shared helpers: coverflow.c's pages, hashes and worker, photos.c's, navigation.c's.
 */
void *text(void *parent, int x, int y, int w, int h);
/* coverflow.c's flip panel, which navigation.c's hold menu wears under Classic */
#define PANEL_X 39 /* the panel's first column: Cover Flow's axis less half of it */
#define BACK_W 297 /* its width */
int coverflow_in_panel(void *w);                                  /* w is in the panel, its songs' list */
int cf_ground_on(void *page);                                     /* coverflow_ground.c */
int cf_ground_bar(void *canvas, void *page, unsigned *ink);
void cf_ground_poll(void);
int cf_ground_white(void);
unsigned cf_ground_ink(void);
void panel_font(void *label, int px, int bold);
void *page_open(const char *name, int (*closed)(void *, void *), int (*keyup)(void *, void *));
/* navigation.c: an older page of ours closes, unless it is in front (0); the row of that name, the front page's first */
int page_free(void *page, int (*closed)(void *, void *));
void *named_row(const char *name);
void motion_open(void *page,
                 const char *name); /* navigation.c: page_open's page takes the theme's hint */
void *page_title(void *body, const char *caption, int n);
void page_empty(void *body, const char *name);
#define PAGE_TITLE "_page_title" /* the caption the bar reads (navigation.c page_caption) */
#define PAGE_TALL "_page_tall"   /* a two-line row, its separators' (paint_separators) */
int page_h(int h);
int page_x(void);
void page_retitle(void *page, void *title, const char *caption);
void *page_list(void *page, void *body, void **title, const char *caption, int n, int item_h);
void *page_list_or(void *page, void *body, const char *name, const char *none, int n, int item_h);
int page_push(void *view, int dir);
void *page_row_detail(void *view, int index, const char *caption, const char *detail,
                      int (*click)(void *, void *));
void *page_row_detail_into(void *view, int index, const char *caption, const char *detail,
                           int (*click)(void *, void *));
void page_row_into(void *view, int index, const char *caption, int (*click)(void *, void *));
void row_into(void *item, int h);
void list_toggle(void *label, const char *title, int on); /* navigation.c: a row's switch */
/* navigation.c: Classic's value */
void list_value(void *label, const char *title, const char *value);
volatile int *shared_int(const char *tmp, const char *path); /* crossfade.c */
void surround_poll(void), nos_boot(void), player_dark(int on); /* sound_effects.c */
void row_split(void *label, const char *text); /* navigation.c: "Title: value" split, or the title */
void *list_caption(void *view, const char *text); /* navigation.c: a gray line under a settings row */
void *row_item(void *label); /* navigation.c: the row a label is in */
void *list_caption_after(void *view, void *row, const char *text);
char *csv_find(char *list, const char *item); /* navigation.c: comma lists */
int csv_toggle(char *list, unsigned size, const char *item);
int text_differs(void *w, const char *s);
void *song_list(void);                              /* coverflow.c: an empty stSongInfo deque */
long file_size(const char *path);                   /* coverflow.c: -1 when it can't be opened */
int ff_reap(int pid, unsigned *left);               /* coverflow.c: a child reaped within *left */
int picture_size(const char *path, int *w, int *h); /* coverflow.c */
void *read_all(const char *path, unsigned max, unsigned *size); /* scrobble.c */
int visual(void *s, int n, int *c, int *frac);
int thumb(const char *src, const char *dst, int w, int h);
int thumb_within(const char *src, const char *dst, int w, int h, unsigned *left);
extern volatile unsigned ff_kills; /* coverflow.c: ffmpeg runs killed or never started */
int song_thumb(const char *path, char *url, int ask); /* song_thumb.c */
unsigned song_thumb_made(void);
void song_thumb_clear(void);
void neo_thumbs_drop(void); /* neo.c: the rows' covers, averaged, forgotten */
/* The Library's first row, LIB_ROW_H high over LIB_PITCH ones: its Search field and round Shuffle button */
#define LIB_PITCH 36
#define LIB_ROW_H 42
#define LIB_TOP_Y 2
#define LIB_TOP_H 34
#define LIB_FIELD_X 22
#define LIB_FIELD_W 132
#define LIB_ROUND_X 160
void un_poll(void); /* upnext.c */
int card_space(const char *dir);
int card_room(const char *dir, unsigned mb, unsigned pct);
int by_string(const void *a, const void *b);
unsigned hash_bytes(unsigned h, const unsigned char *s, unsigned n);
unsigned fnv(unsigned h, const unsigned char *s);
void stop_timer(unsigned *timer), rearm(unsigned *timer, int (*fn)(const void *), unsigned ms);
int return_key(void *event, unsigned *timer,
               int (*leave)(const void *)); /* a page's keyup: Return */
int center_press(unsigned *timer, unsigned *at, int (*single)(const void *), int scrubbing);
int config_value(const char *section, const char *key, int n,
                 int def); /* theme_engine.c: a config.ini decimal */
int image_show(void *img, const char *url, unsigned *size);
int album_cmp(void *a, void *b);
int spoken(const char *path);     /* navigation.c: under Podcasts or Audiobooks, or an M4B */
void peq_attach(void);            /* peq_ui.c */
int peq_stock_eq(int mode);       /* peq_ui.c: stock's EQ message, which puts the filter in */
void peq_page_replace(void *old); /* peq_ui.c: the open EQ page closed for a new one */
/* navigation.c: the settings rows pod_rows builds (pod_values and its Q2POD keys); pod_value(i) is
 * one's value (only rows with a pod_values entry), read once from config.ini. */
enum {
    POD_CHARGE,
    POD_WAKE,
    POD_ARTIST_CF,
    POD_YEAR_OLD,
    POD_ARTISTS,
    POD_RESUME,
    POD_LOCKCLOCK, /* 1 Large, else Standard */
    POD_ARTIST_AZ,
    POD_VOL_GUARD,
    POD_HOLD_HOME,
    POD_STANDBY,
    POD_BT_LINK,
    POD_CF_SORT,    /* Cover Flow's Sort: coverflow.c's SORT_FILE, not config.ini */
    POD_CF_REFRESH, /* and Refresh Cover Flow, an action */
    POD_EQ_OUTPUT,  /* EQ per Output: the value and key; its row is Advanced EQ's (peq_ui.c) */
    POD_KEYTONE, /* Key Tone and In-Vehicle Mode: stock's bytes and SYSSET keys, as its rows did */
    POD_CARMODE,
    POD_SMART_WIFI,
    POD_COVERMODE, /* Enlarged Album Art and Folder Album Cover: stock's bytes and PLAYSET keys, as
                      its rows do */
    POD_FOLDERCOVER,
    POD_BIG_LIB, /* Display's Fast Navigation: Cover Flow's letters and their half copies
                    (coverflow_thumb.c, lettered, coverflow_halves); off unless the key is 1 */
    POD_PL_CF,   /* Display's Playlist View: List or Cover Flow, as Artist View */
    POD_SCAN_DURATIONS,
    POD_CF_POSITION,
    POD_HIDE_STREAM, /* Appearance's Hide Streaming / Hide Folder (coverflow_home_layout) */
    POD_HIDE_FOLDER,
    POD_REMIND_DAILY, /* System Update's Update Notifications (netupdate_poll); netupdate.c passes
                         pod_rows 26 */
    POD_ALBUM_GRID,   /* Library & Folders' Album View: stock's value and PLAYSET key
                         (album_view_toggle) */
    POD_CF_BACK,      /* Cover Flow's Background: 0 Modern, 1 White (coverflow_ground.c) */
    POD_CF_FLIP,      /* and its Flip: 0 Standard, 1 Cinematic, in slow motion */
    POD_COUNT
};
int pod_value(int i);

/* EQ per Output (docs/internals.md#eq-per-output): peq_ui.c swaps the EQ when the output named key
 * ("3.5mm", "4.4mm", "usb", a Bluetooth MAC) takes over; forgetting whose it is ends the following.
 */
void eq_output(const char *key), eq_output_forget(void);
void ringnav_eq_output_toggle(void); /* and its row's click */
void peq_boot(void); /* clear a previous session's Simple EQ comparison before restoring playback */
extern int peq_chained; /* peq_ui.c: peq_stock_eq ran this boot */
void peq_chain(void), chain_start(void); /* crossfade.c: the filter in the chain, sent again until it is */
int swap_on(void);
int mono_on(void);   /* crossfade.c: Mono Audio's setting */
#define NS_WARM 2000 /* nightshift.c: Night Shift's temperatures, K */
#define NS_COOL 5000
#define NS_STEP 100
#define NS_DEFAULT 3400
int night_on(void), night_kelvin(void); /* night_on: 0 Off, 1 On, 2 Auto */
void night_set(int on, int kelvin), night_save(void), night_paint(void *canvas),
    night_clock(int dark);
int clock_night(void); /* theme_engine.c: Night Shift's Auto hours now */
int worker_stop(unsigned long thread, int *running, volatile int *cancel, unsigned *timer);
void ringnav_select(void *w, int id, int rows);
int library_scanning(void); /* coverflow.c: a library scan's thread runs */
int library_update(void *path, void *drop); /* library_scan.c: scanAllMusicFile's body */
int library_counting(void); /* coverflow.c: a song count reads songtable */
/* coverflow.c: the library's generation, one up each rewrite (Most Played's too); an album row's
 * tracks, its id and the length of a path's album folder */
extern volatile unsigned library_gen;
/* durations.c: cache-only reads for Cover Flow; no file probes on the UI thread. */
int duration_seconds(void *song);
const char *duration_text(char *text, unsigned size, void *song);
void durations_scanned(void); /* a library scan's end, on its thread */
int thread_lower(int idle);   /* coverflow_loader.c: a worker's nice 19 and its I/O class */
/* coverflow.c: the o32 statx syscall, as demo imports none */
int ringnav_statx(int dirfd, const char *path, int flags, unsigned mask, void *buf);
void *coverflow_album_tracks(void *r);
/* coverflow.c: qsort's order of unsigned keys; whether key is in keys[0..n), sorted so, and the
 * first there not below it (n for none) */
int key_cmp(const void *a, const void *b);
int has_key(const unsigned *keys, unsigned n, unsigned key);
unsigned key_at(const unsigned *keys, unsigned n, unsigned key);
unsigned album_id(void *r), album_dir(const char *p, int disc);
/* navigation.c: Cover Flow's glide and its letter */
int carousel_glide(void *w, int goal, unsigned ms, int easing);
void coverflow_letter(void *w, unsigned letter, unsigned now);
void coverflow_letter_hold(void *w, unsigned letter);
/* A letter with this bit is the Year sort's year instead, in its low bits, 0 undated. */
#define CF_YEAR 0x80000000u
int blob_io(const char *path, const char *tmp, void *buf, unsigned size, int write);
/* coverflow.c: the Halo's turning cover (visualizer.c); closed with its page */
int coverflow_spin(void *w, void *canvas, const char *url, unsigned key, int x, int y, int side, float angle);
void coverflow_spin_close(void);
/* btmeta.c, song info for a car: each UI pass; a seek's target; a track start or a link's change */
void btmeta_poll(void), btmeta_seek(int target), btmeta_refresh(void);
int blob_load(const char *path, void *buf, unsigned size, unsigned *fails);
#define BLOB_IO(file, buf, write) blob_io(file, file ".tmp", &(buf), sizeof(buf), write)
int clip_within(void *canvas, int *old, int *clip, int x, int y, int w, int h);
void play_folder(void *dq, int idx, int cls);
int app_fav(void);         /* tidal.c: Now Playing's heart on an app's streamed song, -1 not one */
int directory(void *path); /* playback.c: toolsLoadDirectory, for staged */
void loop_wait(unsigned ms); /* playback.c: the UI loop's idle, ended early by an input */
void loop_wake(
    void); /* playback.c: ends that idle; any thread's, once its input is where a pass finds it */
extern volatile int loop_key;            /* playback.c: a key of the Q2's is down */
extern volatile unsigned loop_woke_at;   /* playback.c: when loop_wake last ran */
#define TIDAL_DIR "/mnt/mmc/.tidal" /* tidal.c's cache, Tidal Downloads' list */
/* Download All (tidal.c): Tidal Downloads' first row's caption, a press starting or ending it; its
 * once-a-second step (ringnav_sleep); its end (Stop Streaming Services); the row written again
 * (library_lists.c); every transfer ended for USB Storage (ringnav_usbmode) */
void tidal_all(int press, char *out, unsigned size), tidal_poll(void), tidal_all_stop(void),
    tidal_all_show(void), tidal_card_away(void);
#define SPOT_DIR "/mnt/mmc/.spotify" /* librespot and its launcher, spotify.c's */
/* addon.c: card apps, each a card folder .<id> holding its manifest q2app, its
 * launcher run, its binary q2-<id> and its icons. addon_scan finds them again (how many slots: a
 * slot's index stays its app's), addon_name, addon_id and addon_icon (an image name: file://… or
 * the shared stream_app) are one's while it is on the card (else 0), addon_open its Streaming row's
 * click (ctx: the slot). An app whose q2app says row=library is a Library row instead: addon_libs
 * (how many, a scan), addon_lib_name, addon_lib_icon and addon_lib_open, its click (ctx: its place
 * by name). addon_forget and addon_quit: the Apps page replaces or removes the files
 * of the app in folder dir (".<id>"): asked to end and waited for on the Apps page's worker, then,
 * once replaced or removed, forgotten on the UI thread. */
/* Card apps on the card at once: twice what the App Store lists (netupdate.c SH_MAX), for those put
 * there by hand. ponytail: a fixed table in .scratch, 520 bytes a slot over addon.c,
 * addon_library.c and navigation.h, its pages untouched until a slot is used; an app past the last
 * slot gets no row and nothing says so. A heap table that grows, if a card ever holds more. */
#define APPS_MAX 64
#define GAMES_BUILTIN 4     /* games.c's Sudoku, Vortex, Solitaire and Snake */
/* addon.c's card games (q2app game=1, or any app whose row=games), Games' rows after its own: how
 * many (a scan), one's name, its press (a game's start over the screen, another app's page: 1 when
 * it runs or opened), whether a game runs, and ringnav_input's events for it */
/* games.c: the theme's pop-up for a card game (Q2_POPUP's value), 7 + 6 * 7 + 64 * 7 + 1 bytes at
 * most */
#define POPUP_ENV 512
/* where app id's row is, as the screen names it: "Streaming", "Library's Games" or "Library" */
void ringnav_wdt_long(void);   /* system.c: the watchdog's long count for a long pass */
int ringnav_smart_awake(void); /* navigation.c: Smart Awake (IPOD KEEPLIT) is on */
/* spotify.c's Q2SPOT/1 framing (docs/librespot.md), which the card apps speak too */
enum { SPOT_OK, SPOT_NOSOCK, SPOT_FAIL }; /* spot_exchange's results */
unsigned curl_save(const void *data, unsigned size, unsigned n, void *file); /* netupdate.c */
/* scrobble.c: a libcurl handle for url, verified with the firmware's CA file */
void *tls_easy(const char *url, long connect_s, long timeout_s);
/* library_lists.c: a card folder's songs played from the card (a card app's local row): a
 * folder opens its list, a file plays its folder from it; album, in track order (by name), else
 * newest first. */
/* airplay.c: the q2-airplay app's side (docs/internals.md#airplay-sender) */
/* addon.c: a heart's press, appended to the app's fav.log for it to send (docs/librespot.md);
 * addon_fav_path's for a song in a card folder an app's q2app names as favdir, else nothing to do.
 * 0 when the card didn't take it. */
extern unsigned auto_nexts;    /* playback.c ringnav_next: tracks that ended by themselves */
void album_memory(void *r);
void draw_centred(void *canvas, const unsigned *s, unsigned n, const void *r, unsigned px,
                  unsigned color);
unsigned book_char(const unsigned char *t, unsigned n,
                   unsigned *i); /* books.c: UTF-8, else Latin-1 */
int utf8_text(const char *s);    /* xiph.c: valid UTF-8, a 4-byte character too */
void utf8_mend(char *s);         /* xiph.c: s valid UTF-8, the bytes of no whole character gone */
/* Lyrics as lyrics.c's loader reads them: each line's start (ms, LRC_FAR unsynced), the order it
 * came in, its UTF-8 text and its word stamps (A2's <mm:ss.xx>), each the ms a word starts and its
 * byte offset in the text. */
#define LRC_FAR 0x7fffffff
typedef struct {
    int ms;
    unsigned at;
} lrc_mark;
typedef struct {
    int time, at;
    const char *text;
    unsigned mark, marks;
} lrc_line;
/* lyrics.c, iPod: Now Playing's lyrics page, three large lines lit word by word (docs/internals.md#
 * word-timed-lyrics). lyrics_publish takes each load's lines; lyrics_rows turns stock's rows of lrc
 * into the page's (whether it is on, as lyrics_on asks), and lyrics_fit lays them out again at
 * lrc's new width; lyrics_now is the playing position in ms,
 * lyrics_sec its whole second (off the page), lyrics_line the playing line there (-1 before the
 * first), repainting it while page shows; lyrics_paint draws a row's line. */
void lyrics_publish(const lrc_line *l, unsigned n, const lrc_mark *m);
int lyrics_rows(void *lrc), lyrics_fit(void *lrc), lyrics_on(void *lrc), lyrics_now(void),
    lyrics_sec(void), lyrics_line(void *lrc, int ms, int page);
void lyrics_paint(void *row, void *canvas), lyrics_gone(void);
unsigned
accent_tone(int tone); /* iPod: the Accent's ACCENTS column (Minimal's own: MINIMAL_FILL) */
unsigned rgba(unsigned rgb, unsigned alpha);
typedef struct {
    int x, y, w, h;
} rect_t;
/* navigation.c: a rounded box in color, or a square one when the canvas declines to round it */
void fill_box(void *canvas, rect_t *r, unsigned color, unsigned radius);
/* const and pure below: each one's result rests on its arguments (and pure's, memory) alone, so
 * clang can keep one call for several (theme_engine.c and navigation.c define these). */
unsigned mix(unsigned from, unsigned to, int j, int n) __attribute__((const));
void caption(void *canvas, const char *s, int x, int y, int w, int h, unsigned px, unsigned color);
void peq_paint(void *w, void *canvas);
/* spotify.c's, shared with radio.c */
unsigned long long now_ms(void); /* CLOCK_MONOTONIC */
void field(const char *raw, const char *key, char *out, unsigned n);
unsigned long long number(const char *raw, const char *key);
unsigned state_read(const char *path, char *raw, unsigned size);
struct unix_addr { /* sockaddr_un */
    unsigned short family;
    char path[108];
};
void dgram_send(int *sock, const char *path, const char *c, unsigned n);
int hex(char c); /* a hex digit's value, -1 for any other character; headset.c's too */
void *label(void *parent, int x, int y, int w, int h, const char *style, int px, unsigned color);
void headset_volume_reset(void);
void volume_save_flush(void); /* navigation.c: a held volume save, written now */
void headset_poll(void), headset_eq_poll(void), headset_manual(void);
int media_owner(void), media_playing(void), media_focused(void);
void media_set_playing(int playing), media_key(unsigned key);
void video_key(unsigned key);
int headset_gain(void);
int video_status(void);
unsigned video_session(void);
void video_set_playing(int playing);
int video_start(const char *file); /* videos.c */
/* peq_ui.c's T9 edit, named EDIT_NAME: navigation.c's search_key cancels it on Return while its
 * keyboard is up. */
#define EDIT_NAME "q2_edit"
void *edit_create(void *item, const char *input_type, int y, int h);
void t9_box(void *page, void *edit,
            const char *tips);        /* classic_pages.c: a search box and its hint */
void t9_name(void *page, void *edit, const char *title); /* ... a name to type */
void field_box_paint(void *w, void *canvas);
const char *output_device(char *vol); /* books.c */
void dac_take(void);                  /* books.c */
/* navigation.c: the theme's font for role on w, or stock's */
int theme_font(void *w, int role, int was);
#define FONT_ROW (-2)           /* was: cache the answer in w's own "_font" prop */
void marq_restart(void *row);   /* navigation.c: its title changed, its marquee re-armed */
void list_stop_scroll(void *w); /* navigation.c: its scroll animation stopped */
/* script.c: per-script display (docs/internals.md#themes, Scripts) */
/* w keeps the theme's bold intent where its text fell back to stock's face */
void font_weight_mark(void *w, int bold);
void font_weight_paint(void *w, void *canvas); /* a marked label's foreground again 1 px right */
int script_face(int face, const unsigned *s, int n, int *px); /* the FONT_* that draws s */
/* canvas text's face, 0: the system font; *px, unless 0: the px to draw it at */
const char *theme_face(const unsigned *s, int n, int *px);
const char *text_face(const unsigned *s, int n, int *px);
/* 1 for a character lyrics break a line beside and time as three: CJK ideographs, kana, Hangul
 * and full-width forms. */
static inline int script_cjk(unsigned c) {
    return (c >= 0x2e80 && c < 0xa000) || (c >= 0xac00 && c < 0xd7b0) ||
           (c >= 0xff00 && c < 0xfff0);
}
/* c's capital for Minimal's small capitals: Unicode's simple capital of each letter of ASCII,
 * Latin-1 and Latin Extended-A but µ and ſ, of ơ ư, Cyrillic and Vietnamese's letters with tone
 * marks; anything else (Greek too) is c. ponytail: checked on stock V1.39's font after font_letters
 * (tools/build.py): where it has the small letter it has the capital (of Cyrillic from U+0492 it
 * has neither case); a new base font, or a new range here, needs the same check: a capital the font
 * lacks draws nothing. */
static inline unsigned script_upper(unsigned c) {
    if ((c >= 'a' && c <= 'z') || (c >= 0xe0 && c <= 0xfe && c != 0xf7) ||
        (c >= 0x430 && c <= 0x44f))
        return c - 32;
    if (c >= 0x450 && c <= 0x45f) return c - 80; /* ѐ to џ */
    if (c == 0xff) return 0x178;                 /* ÿ */
    if (c == 0x131) return 'I';                  /* dotless ı */
    if ((c >= 0x100 && c <= 0x137) || (c >= 0x14a && c <= 0x177) || c == 0x1a1 ||
        (c >= 0x460 && c <= 0x481) || (c >= 0x48a && c <= 0x4bf) || (c >= 0x4d0 && c <= 0x52f) ||
        (c >= 0x1ea0 && c <= 0x1ef9))
        return c & ~1u; /* pairs, the capital even */
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17e) || c == 0x1b0 ||
        (c >= 0x4c1 && c <= 0x4ce))
        return (c - 1) | 1; /* pairs, the capital odd */
    return c == 0x4cf ? 0x4c0 : c;
}
void bar_title_sync(void *win); /* navigation.c: Classic's bar title names win */
void bar_title_name(void *win); /* navigation.c: names win by its name, on top or not */
/* navigation.c: Classic's bar on a canvas (its scrub cue with mark), 0 where none. */
/* navigation.c: Classic's times and bar fitted to a track sec long; 1 when
 * they moved. Not in a paint. */
int ipod_bar(void *canvas, int x, int y, int bw, int on, int mark);
/* navigation.c's and clock.c's painters for Classic's info screen (lockscreen.c); colours are
 * final. */
typedef struct {
    unsigned rgb;       /* 0xRRGGBB */
    short r;            /* a disc's radius in tenths of the -50..50 box; 0: pts */
    unsigned char n;    /* pts */
    unsigned char hand; /* 1 the hour's angle, 2 the minute's */
    short pts[5][2];    /* tenths, pointing at 12 */
} clock_part_t;
void paint_clock(void *w, void *canvas, int x, int y, int size, const char *art, int h, int m,
                 const clock_part_t *parts, int n);
int lockscreen_touch(void *wm, void *e, unsigned type); /* lockscreen.c: the lock screen's slider */
void paint_page(void *w, void *canvas, int y);
void paint_art(void *w, void *canvas, const char *name, int x, int y);
void paint_bar(void *w, void *canvas); /* classic_pages.c: the status bar, on a window over it */
int bar_title_x(void);
int bar_title_y(void);
void paint_tray(void *canvas, int x, int y, int w, int h);
void text_shadow(void *canvas, const char *face, const unsigned *s, const void *r, unsigned px,
                 unsigned alpha);
void final_text(void *canvas, const char *face, const unsigned *s, const void *r, unsigned px,
                unsigned color);
unsigned bar_battery_key(void);
int clock_minutes(void), bar_status(void);
void slider_label(void *w, int x, int y, int ww, int h, int px, const char *face);
void text_ink(void *w, unsigned color, int n); /* a label's final 0xAARRGGBB, in either half */
void slider_tray_dirty(void *page),
    slider_centre_hint(void *page, int night);
void switch_row(void *win, void *view); /* the toolbar's, as a row */
void stock_more_speed(void *win);
void stock_more_into(void *win);
unsigned np_art_key(void); /* navigation.c: the playing track and its cover file */
void lockscreen_boot(void); /* lockscreen.c: start-up ends on the lock screen, ahead of the paint */
void info_poll(void);      /* lockscreen.c: the info screen's timer, with the screen lit */
int xfade_page(void *top); /* crossfade.c */
int ipod_battery(void);    /* theme_engine.c: IPOD BATTERY, 0 Icon, else a percentage */
int title_gone(void *w, void *event); /* ... and looks for its source again at the next sync */
int bar_title_fits(void *label);      /* label's text fits the bar's title box */
int ipod_light(void);                 /* theme_engine.c: Light Mode */
unsigned unflip(unsigned v);          /* theme_engine.c: the grey Light Mode's flip turns into v */
int ipod_square_art(void);            /* navigation.c: Classic, and Modern under Square */
#define SPOT_GREY 0xffaaaaaau
void toast(const char *text); /* navigation.c */
/* smart_wifi.c: its radio woken, 1 while its link comes up; its radio off; an action
 * held for that link (fn(ctx, 0) once it is up, if page, or any page when 0, is still in use) */
int smart_hold(int (*fn)(void *, void *), void *ctx, const char *page);
int netupdate_busy(void);
void netupdate_poll(void);             /* power_poll: a newer release told on Home (netupdate.c) */
const char *coverflow_sort_name(void); /* coverflow.c */
void coverflow_sort_step(void), coverflow_refresh_art(void);
void coverflow_clean_end(void); /* coverflow.c: a clean end mid-build strikes no album */
/* Playlists as Cover Flow: coverflow.c's covers of lists (p_deque_playlist), 0 when it has none,
 * its centred playlist (a cover's hold) and its close of the covers; playlists.c's open of playlist
 * cd_num from its row on the Playlists page win under them, its index in the live list, and New
 * Playlist (edit 0) or Select Playlists… (1) on that page. */
int coverflow_playlists(void *lists);
int coverflow_playlist_queue(void); /* the queue a playlist's cover played, no load since */
void *coverflow_playlist(void *page), *coverflow_playlists_close(void);
void playlist_open(void *win, int cd_num);
unsigned playlist_index(int cd_num);
void playlists_edit(int edit);
#define SHORTCUT_GROOVEBOX 10  /* IPOD SHORTCUT's Groovebox, after the ten stock-era values */
#define SHORTCUT_NONE 11       /* IPOD SHORTCUT's None: Home has no Shortcut row */
int page_keyup(void *ctx, void *event); /* navigation.c: Return leaves a payload page */
/* np_fade.c: Now Playing, Up Next and Cover Flow over it fade into each other: before the change, after it, a press */
void np_fade_keep(void), np_fade_show(int fresh), np_fade_stop(void);
int np_fading(void);
/* pane_fade.c: Home's right side turning between the cover's ground and the rows' */
void pane_fade(void *win, int turns), pane_fade_end(void), pane_fade_painted(int what, void *canvas);
int pane_fading(void), pane_fade_holds(void *canvas);
int ringnav_localclass(int cls);        /* navigation.c: load_localclass_list's hook */
/* app_store.c: the App Store's tabs and rows, drawn in ringnav_paint (store_paint) */
/* games.c: s in the theme's face at px, h rows from y: align 0 from x, 1 centred on it, 2 ending at
 * it; Minimal's capitals spaced. Its width. */
enum { LEFT, MID, RIGHT };      /* text_at's align */

/* 2038 (docs/internals.md#2038). glibc 2.28's time() truncates the kernel's 64-bit seconds to 32
 * bits, so read unsigned it is right until 2106; -1 still means it failed. */
static inline long long wall_time(void) {
    long t = time((void *)0);
    return t == -1 ? -1 : (long long)(unsigned long)t;
}
/* A wall time before this (2020-09-13) is a clock never set: scrobbling's test, Battery History's.
 */
#define CLOCK_SET 1600000000u
/* CURLOPT_SSL_CTX_FUNCTION: sets X509_V_FLAG_NO_CHECK_TIME on the SSL_CTX's X509_VERIFY_PARAM, so
 * chains still verify against the pinned roots after they expire (2035 on) and after the 32-bit
 * clock wraps. The rootfs's OpenSSL 1.1.1f exports these but demo does not import them, so this
 * writes its fields: SSL_CTX->param at 0x100, ->flags at 0xc, which tools/build.py audits.
 * ponytail: an expired server certificate is accepted too; the firmware has no revocation anyway.
 */
static inline int tls_untimed(void *curl, void *ctx, void *unused) {
    (void)curl, (void)unused;
    (*(unsigned **)((char *)ctx + 0x100))[3] |= 0x200000;
    return 0; /* CURLE_OK */
}

#endif
