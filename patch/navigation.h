#ifndef Q2_NAVIGATION_H
#define Q2_NAVIGATION_H
/* navigation.c's shared state, types and macros, and the functions each file of tools/build.py's
 * NAVIGATION calls in another. */
#include "chapters.h"
#include "offsets.inc"
#include "peq.h" /* libc/libcstl imports (deque_*, send) and the shared helpers */
#include "neo_box.h"
#include "playback.h"
#include "stock.h"
#include "themes.h" /* tools/theme.py: the themes' enums and macros; theme_engine.c has the tables */
#include "xiph.h"
#undef select /* navigation.c's UI selection helper; headset.c uses libc select */

#define STOP 11
#define MAX_ENTRIES 512
#define POS_MEM 64
#define B(p, o) (*(unsigned char *)((char *)(p) + (o)))

typedef struct {
    int ctx, id; /* logical row + 1; 0 = unused */
    unsigned scope, hash, hash2;
} position_t;

/* Writable state lives in the zero-filled page the builder maps past the payload text.
 * center_timer defers confirmation; wheel_* scale repeated fast detents; pos_* remember
 * the selected row per audited context across page recreation; reveal_* pin the recall glide so
 * an interruption cannot silently rewrite that memory. */
typedef struct {
    unsigned last_center; /* release time of the pending selection press */
    unsigned center_timer, center_token, center_scope, center_hash, center_hash2;
    unsigned edit_press, edit_at; /* a slider or time editor's pending Centre (edit_key) */
    int center_id, center_ctx, center_rows;
    unsigned cf_letter, cf_letter_at, cf_letter_timer;
    int cf_letter_held; /* the thumb's letters: shown until it lifts */
    void *cf_letter_surface;
    unsigned last_home;
    int home_dir;
    void *home_surface;   /* non-null also marks a step accepted at time zero */
    void *center_top;     /* top window of that press */
    void *center_surface; /* navigation surface of that press */
    unsigned last_wheel;  /* time of the previous wheel detent */
    int wheel_dir;        /* direction of that detent */
    unsigned wheel_run;   /* continuous same-direction spin ms + 1; capped at full speed */
    int touch_mode;       /* session-wide drawing preference, independent of selection */
    void *wheel_top, *wheel_surface;
    unsigned wheel_scope;
    int wheel_ctx;
    /* iPod: a Return by button ends touch mode once stock has handled it */
    unsigned untouch_timer;
    /* iPod: the row pressed_pill last drew grey, and the repaint once it is released */
    void *press_row;
    unsigned press_timer;
    /* wheel ticks held while a page slides or loads (hold_wheel), replayed into it */
    int held;
    unsigned held_at, held_timer;
    void *held_ctx;
    unsigned held_event[12];
    position_t pos[POS_MEM]; /* most recently selected first; keyed by context and scope */
    void *reveal_surface;    /* surface of the interrupted recall glide, 0 when none */
    int reveal_id;           /* logical row that glide was bringing into view */
    /* Bump repaint and wrap arm; the widget token rejects recycled surfaces. */
    void *fx_surface;
    int fx_token, bump_dir, edge_dir, edge_id;
    unsigned fx_timer, edge_time;
    /* Resume: the saved places, file seconds by path hash, most recent first; the track polled
     * (rs_key, listen_key's, 0 none) and whether it is long, its last seconds, the seconds last
     * saved and how many polls they stood still; rs_pending is the place to restore once it plays,
     * rs_settle a track change one poll old. rs_file is its path's hash, rs_cue and rs_end its CUE
     * start and end, rs_total its seconds; rs_go is the seconds into rs_go_key's chapter a Resume
     * row asked for at rs_go_at. */
    struct {
        unsigned key;
        int sec;
    } spots[RESUME_SLOTS];
    unsigned spots_read, spots_fails, rs_at, rs_key, rs_file, rs_go_key, rs_go_at;
    int rs_long, rs_settle, rs_sec, rs_saved, rs_still, rs_pending, rs_cue, rs_end, rs_total, rs_go,
        rs_stopped;
    int rs_spoken; /* under Podcasts or Audiobooks: resumed at any length, never counted */
    /* Play counts by path hash (plays_read once loaded); the playing track's last second, the
     * seconds of it heard, whether this play has counted and been scrobbled, and .scrobble.ini's
     * PERCENT (1-100, else 0) as it read when the play began. */
    struct {
        unsigned key, n;
    } plays[PLAYS_SLOTS];
    unsigned plays_read, plays_fails, ls_key;
    int ls_sec, ls_heard, ls_done, ls_sent, ls_pct;
    /* Most Played's page and its tracks: the last ranking plus the songs counted since, kept across
     * opens while the library is at library_lists.c's mp_gen; the hold menu reads them too
     * (page_tracks). */
    void *mp_page, *mp_list;
    void *ch_page;
    chapters *ch;
    unsigned ch_timer, ch_track, ch_key;
    int ch_cue, ch_end;        /* the Chapters track's CUE start and end, file seconds */
    void *sc_page, *sc_row[3]; /* Streaming's Configuration page, its cache rows and Erase's */
    int sc_armed;              /* Erase Spotify Data pressed once: the next press erases */
/* Streaming's services (svc): five fixed, and at most APPS_MAX card apps. */
#define SVC_FIXED 5
#define SVC_MAX (SVC_FIXED + APPS_MAX)
#define SVC_HIDE 260 /* STREAMHIDE, "key,key" */
#define SVC_PROP "ringnav_svc"
    void *sc_check[SVC_MAX]; /* the Configuration page's switch labels, by service */
    int svc_n;               /* the card apps Streaming listed at its last build */
    /* Ratings (ratings.c keeps the rest): Now Playing's window and the window the picker is up on
     * (0 when down); the page a Ratings list or Long Songs opened, with its tracks (page_tracks).
     */
    void *rate_win, *rate_on;
    int empty_kind; /* the empty Library list empty_toast names and closes */
    void *rt_page, *rt_list;
    int dark; /* 1: the backlight was off at the last UI loop pass; 2: a centre press woke it */
    /* Power's Charge limit (read once from config.ini's Q2POD), the value labels of that row
     * and Artists, and the poll: charging is held off at the limit;
     * last_input times the screen-on idle. year_old: Year order, oldest first. resume:
     * Bluetooth's Resume on connect on. hold_home: Hold Return goes Home. standby_limit: Standby
     * limit's choice.
     * smart_wifi: Power's Smart Wi-Fi on (smart_poll). big_library: Display's Fast Navigation
     * on. playlist_cf: Playlists open as Cover Flow. */
    int pod_read, charge_limit, wake_double, wake_pass, wake_eat,
        wake_down, /* 1: the held Centre press passes; 2: it is dropped */
        charge_held, artist_cf, year_old, resume, lock_clock, artist_az, hold_home, standby_limit,
        eq_output, smart_wifi, big_library, playlist_cf, scan_durations, cf_position, hide_stream,
        hide_folder, remind_daily, cf_back, cf_flip;
    void *pod_label[POD_COUNT];
    void *art_cf_win, *art_cf_list; /* the artist page given its Coverflow, the albums pending */
    void *art_cf_veil;              /* the artist page unseen until they show, and its anim_hint */
    char art_cf_hint[64];
    unsigned art_cf_timer;
    unsigned wake_at; /* Wake: Double press, the screen-off centre press a second one must follow */
    unsigned woke_at; /* the centre press that woke the screen, then its first lit loop pass */
    unsigned return_at;          /* chord_gate: Return's press while held, else 0 */
    int chord_eat;               /* 1: the held Centre press is dropped; -1: it passes */
    unsigned chord_at;           /* the last Centre event chord_gate saw */
    unsigned return_up;          /* chord_gate: a hold's release, else 0 */
    unsigned edge_held, edge_at; /* chord_gate: edge buttons held (bits), the last one's press */
    unsigned edge_seen;          /* chord_gate: an edge button's last press or repeat */
    unsigned centre_at, centre_hold; /* a passing Centre press, and its hold timer */
    int return_eat;                  /* 1: a ghost Return press is dropped */
    unsigned return_eat_at;
    void *np_origin; /* the page Hold Return opened Now Playing over */
    void *dc_top;    /* the page of the last centre press no list click took, and its time */
    unsigned dc_at;
    unsigned charge_at, last_input;
    unsigned touch_at; /* the last pointer event's time, type and place (stale_heal, stale_note) */
    int touch_type, touch_x, touch_y, stale_notes;
    int toasts; /* toast()'s dialogs open, nested ones too, for the stall record (stall_write) */
    void *pull_page, *pull_surface;
    int pull_x, pull_y, pull_claimed;
    unsigned pull_scope;
    void *sel_w; /* the surface whose selection was last drawn */
    int sel_row, sel_y;
    void *paint_w, *sel_widget; /* paint-local color mapping, never stored on recycled widgets */
    int sel_home;
    unsigned clock_key;   /* minute + 1 and format bits; 0 before the first, ~0 for --:-- */
    unsigned clock_timer; /* clock_due, at the next minute; 0 until the bar first paints */
    int clock_full;       /* g_time24h_flag as clock_show last read it */
    /* The status bar's Bluetooth, Wi-Fi and battery widgets, looked up once (the bar is never
     * destroyed); the codec badge shown (index + 1 in BT_CODECS, 0 none), its fade step (0 showing,
     * CODEC_STEPS the glyph fading in, 2 * CODEC_STEPS done) and timer; the battery slot's last
     * level, charge and low state. Classic's bar also has a title (bar_title_sync), from the
     * top window title_win and, when a label holds it, title_lbl (both found once per window). */
    void *bar_bt, *bar_wifi, *bar_pct, *bar_slot, *bar_icon, *bar_idle, *bar_state, *bar_eq,
        *bar_title, *title_win, *title_lbl,
        *action_view; /* Songs' action bar on title_win, under a set with action_row */
    int codec, codec_step, batt_mode;
    unsigned codec_timer, batt_key, bar_timer;
    int pct_digit, pct_sign; /* BATT_PX advances of '0' and '%', measured on the first paint */
    unsigned letter_timer;   /* the fast-scroll letter shows while this runs */
    /* Now Playing's window and payload-filled widgets, and the sources they last showed. */
    void *np_win, *np_pos, *np_album, *np_slider, *np_remain, *np_elapsed, *np_cover, *np_title;
    int np_bold;             /* the title's font: theme_font's face | px << 2, -1 not set yet */
    void *np_slide, *np_lrc; /* the art/lyrics/info pages and the lyric lines' scroll_view */
    int np_full; /* Now Playing's full-screen lyrics (np_lyrics.c np_full): 2 the iPod page's */
    /* The full-screen art's song name, its shade and its window, the fade's step and timer
     * (ringnav_bigcover) */
    void *bc[3];
    int bc_step;
    unsigned bc_timer, bc_track, bc_repaint;
    unsigned bc_key, bc_box, bc_shape,
        bc_url; /* the track, cover and image bc_fit sized for, the box
                 * it left, the image's w << 16 | h and its track */
    /* Classic (classic_pages): the rating panel, the slider page and its slider; the volume in the
     * time row's place. */
    void *rate_box, *slider_win, *slider_w, *slider_sw;
    const __WCHAR_TYPE__ *slider_hint; /* its caption */
    void *t9_page, *t9_back;           /* t9_box's page and chevron, while its box lives */
    /* Classic's message screens (msg_open; classic_pages.c keeps the rest): USB's page and the
     * scan's dialog. */
    void *usb_win, *msg_win;
    /* Classic's T9 keyboard window, and Search with its tab group (search_open). */
    void *kb_win, *search_win, *search_tabs, *pl_box;
    unsigned char slider_kind;
    unsigned np_hash; /* of the album text, position and queue length shown, 0 to refresh */
    unsigned np_art;  /* the track and player cover img_cover last took (np_art_poll) */
    unsigned np_seen; /* the track and tags the page's update last drew (np_update_poll) */
    unsigned char np_stale; /* the page's 250 ms update rested while dark (ringnav_np_tick) */
    int np_left;
    /* Minimal's album marquee: np_off px scrolled of the np_over px the album overflows its label.
     */
    int np_off, np_over;
    unsigned np_marquee;
    /* Classic's Spotify or Internet Radio Now Playing (stream_ipod): its slanted art's widget, and
     * the radio's bar, always full */
    void *stream_art, *stream_bar;
    /* The info page's Genre line: its label, np_info's copy (genre_fill), and px scrolled. */
    void *genre_label;
    int genre_off;
    unsigned genre_timer;
    /* The selected row's marquee (marq_moved); Time in Title off (bar_title). */
    void *marq_row, *marq_label;
    unsigned marq_timer;
    int marq_id, marq_passes;
    int time_title, bar_titled;
    /* Scrub: a centre press at np_press_at waits DOUBLE_CLICK_MS in np_press for a second one;
     * scrub_to is the target second, scrub_moved set once the wheel changed it. */
    unsigned np_press, np_press_at, scrub_timer, scrub_track, settle_timer;
    int scrub, scrub_to, scrub_moved, settle_played;
    int held_sec; /* a paused seek to scrub_to on scrub_track: the player's second then, +1; 0 none
                   */
    /* The lyrics (np_lyrics.c keeps the rest), of the song lyric_song, their rows built for
     * lyric_rows_song: lyric_held once the wheel or a drag moved them; lyric_glide while the glide
     * moves them. */
    int lyric_held, lyric_glide;
    unsigned lyric_song, lyric_rows_song;
    /* The Display settings, read from config.ini on first use, and the display page's value labels.
     */
    int settings_read, accent, minimal_accent, home, battery, home_rockbox, home_groovebox, theme,
        shortcut, rounded, light, light_day, /* light_day: Auto's answer for now (LIGHT=2) */
        keep_lit,                            /* Smart Awake (#57, keep_lit_poll) */
        np_centred,                          /* Centred Now Playing (ringnav_ui_load) */
        keytone_hp,                          /* Click With Headphones (ringnav_buzzer) */
        scrub_single,                        /* Single Press Scrub (np_key) */
        theme_booted,                        /* theme_boot ran (ringnav_ui_load) */
        raw_ink,                             /* a final colour's draw: ui_ink leaves it alone */
        geom;            /* the geometry set theme_boot wrote; 0, SET0, until then */
    int own[THEME_KEYS]; /* the themes' own keys' values (theme_keys[], tools/theme.py), read after
                            the thirteen */
    unsigned keep_lit_at;
    void *sel_accent; /* the row on a coloured selection, for Light Mode's ink */
    int style_depth;  /* nested style hooks (a mutable style's fallback) map nothing */
    void *setting_label[12 + THEME_KEYS]; /* SETTING_OWN + THEME_KEYS */
    unsigned tone_key;  /* the wheel key whose press ringnav_keydown silenced, 0 when none */
    unsigned tick_drop; /* tick_gate: the wheel keys whose press it dropped, bits */
    unsigned tick_at;   /* tick_gate: the last tick it passed (ringnav_sleep's dark turn) */
    int greeted;        /* the first reachable list got its boot repaint */
    /* Queue menu (queue_menu.c keeps the rest): the hold's AWTK press time marks its release; the
     * target row's place in its list, checked by count; qm_forced is a shuffle Play next; the
     * dialog, and the playlist page Add to Playlist opened. */
    unsigned long long qm_press;
    unsigned qs_hold; /* Return's hold closed Quick Settings then, 0 once acted on (quick_poll) */
    unsigned qm_idx, qm_rows, qm_forced, qm_forced_hash;
    void *qm_dialog, *qm_playlist;
    /* Podcasts/Audiobooks: folder_page opens at media_root once media_open is set (else at the
     * card, /mnt/mmc, with a card and no drive; otherwise the storage selector stays); while the
     * page is there, Back at that root leaves it. */
    int media_open;
    char media_root[32];
    /* Go to Folder: once set, folder_page opens at go_folder at g_folder_layer go_layer. */
    int go_layer;
    char go_folder[1024]; /* g_folder_path's size */
    void *root_label;     /* Playback settings' Folder Root row */
    void *album;     /* what an Albums row or Go to album opened (album_open), a one-record deque */
    char **art_keys; /* an artist's albums tab's art keys by row, 0 for a name's own
                        (ringnav_artist_list) */
    unsigned *art_ids; /* and its rows' album_id, 0 for an album not found */
    unsigned art_n;
} scratch_t;

typedef struct {
    void *w, *at[MAX_ENTRIES];
    int id[MAX_ENTRIES], n, kind, rows, row, height, ctx;
    int cols; /* a table row's entries: ALBUM_GRID in the album grid, else 1 */
    unsigned scope;
} menu_t;

extern scratch_t st;
extern menu_t g_menu; /* the one row list load() fills */

/* Outside NAVIGATION: stock's trampolines (tools/build.py) and the other payload files'. */
extern const char *track_name(char *buf, unsigned size, void *t);
extern void *staged(int (*query)(void *), void *arg, int *count);
extern int stock_keyup_trampoline(void *, void *), stock_touch_trampoline(void *, void *),
    stock_output_trampoline(int), stock_write_config_trampoline(int, const char *, const char *),
    stock_paint_trampoline(void *, void *), stock_dispatch_trampoline(void *, void *),
    stock_keylong_trampoline(void *, void *), stock_paint_bg_trampoline(void *, void *),
    stock_showface_trampoline(void *), stock_playing_trampoline(void *, void *),
    stock_display_trampoline(void *, void *), stock_bigcover_trampoline(void *, void *),
    stock_localmusic_trampoline(void *, void *), stock_keydown_trampoline(void *, void *),
    stock_btvol_trampoline(int, int), stock_sleep_trampoline(void *),
    stock_color_trampoline(void *, void *, const char *, unsigned),
    stock_image_trampoline(void *, const char *, void *), stock_about_trampoline(void *, void *),
    stock_folder_trampoline(void *, void *), stock_folder_back_trampoline(void *, void *),
    stock_folder_top_trampoline(void), stock_folder_click_trampoline(void *, void *),
    stock_input_trampoline(void *, void *), stock_buzzer_trampoline(int),
    stock_localclass_trampoline(int), stock_detail_trampoline(int, void *),
    stock_artist_trampoline(int), stock_power_trampoline(void *, void *),
    stock_systemset_trampoline(void *, void *), stock_audioset_trampoline(void *, void *),
    stock_btrows_trampoline(void *, void *), stock_wifirows_trampoline(void *), stock_playlist_trampoline(void *),
    stock_stream_trampoline(void *, void *), stock_start_player_trampoline(void),
    stock_standby_trampoline(void), stock_cardmount_trampoline(void),
    stock_config_write_trampoline(const char *, const char *, const char *, const char *),
    stock_usbmode_trampoline(void *, void *, void *, void *),
    stock_hscroll_start_trampoline(void *), stock_detach_parent_trampoline(void *, void *),
    stock_wifi_page_trampoline(void *, void *), stock_reset_page_trampoline(void *, void *),
    stock_stream_row_trampoline(void *, void *), stock_netservice_row_trampoline(void *, void *),
    stock_online_match_trampoline(void *);
extern const char *now_tag(void *r, int field);
extern void *queue_now(unsigned *pos, unsigned *n);
extern void *coverflow_tracks(void *page), *coverflow_album(void *page);
extern int coverflow_goto_album(void *r), coverflow_shows_album(void *r), coverflow_goto_cover(void *r);
extern void up_next(int (*keyup)(void *, void *));

/* navigation.c */
void pod_settings(void);
#define COUNT "_ringnav_count"
#define SEL "_ringnav_index"
enum { SLIDER_LIGHT, SLIDER_MAX, SLIDER_BALANCE, SLIDER_BOOT }; /* st.slider_kind */
#define ROUND_RIGHT 2
#define ROUND_LEFT 1
#define STYLE_KEY 48
#define CONFIRM_CELL_PX 23
#define MCL(a) (*(volatile int *)(a))
int clamp_step(int offset, int maximum, int delta);
unsigned put_num(unsigned *s, unsigned v);
unsigned stops_row(const stops_t *s, int j, int h) __attribute__((pure));
int bar_repaint(const void *info);
void clock_text(void *label, int negative, int t);
void label_font(void *w, int bold);
void *list_row(void *view, const char *icon, int (*click)(void *, void *), void *ctx);
void *list_row_core(void *view, const char *icon, int (*click)(void *, void *), void *ctx, int w,
                    int into);
int media_find(int kind, char *path);
void prop(void *w, const char *name, int value);
int media_click(void *ctx, void *event);
void bar_place(void *w, int x, int y, int ww, int h);
void bar_rect(void *canvas, unsigned color, int x, int y, int w, int h);
void dark_bar_rows(void *canvas, int y, int w, int h);
void inset_top(void *canvas, const rect_t *r, int R, unsigned a);
void lit_rows(void *canvas, const rect_t *c, int ends);
int painting_in(void *row);
int push_slid(void *w), row_x(void *w, void *canvas); /* coverflow.c: a list on its way in */
void recap_paint(void *w, void *canvas);       /* foryou.c (recap.inc): Recap's screens */
int recap_key(void *top, unsigned key);
void foryou_poll(void);                          /* foryou.c: its rows' pictures, each UI pass */
int foryou_list_skip(void *page);                /* foryou.c: a mix's rows before its songs (Play All) */
int search_bar_lit(void);                        /* navigation.c: the wheel is on Search's bar */
int neo_search_ink(void *w, unsigned *color);    /* classic_pages.c */
void *nth_label(void *w, int *k);
void paint_round_rows(void *canvas, const rect_t *r, const stops_t *s, int R);
int round_inset(int R, int i, int h);
void round_ring(void *canvas, const rect_t *r, int R, unsigned c);
void round_row(void *canvas, const rect_t *r, int R, int i, unsigned c);
void row_below(void *canvas, const rect_t *r, int R, unsigned c);
int slider_part(void *s, int w);
const char *style_key(char *key, const char *state, const char *name);
unsigned wide_len(const unsigned *s);
void *window_of(void *w);
void cf_veil(void *win, int on);              /* win unseen (1) or seen again under Coverflow */
int music_records(void *list, int discovery); /* list's songs less spoken (0) or hidden (1) ones */
extern const stops_t confirm_dark;
int search_key(unsigned key);
int geom(int group);
int load_rows(menu_t *m, void *w);
void *rec_find(void *songs, const unsigned *slot, unsigned mask, void *r);
unsigned *rec_index(void *songs, unsigned *mask);
void reveal(menu_t *m, int id, int immediate);
void row_meta(void *w);
void *staged_music(int (*query)(void *), void *arg, int *count);
int usable(void);
int all_songs(void *music);
void text_inks(void *w);
void go_song(const char *path); /* navigation.c: the song Go to Folder lands on */
unsigned listen_key(void *r) __attribute__((pure));
int plays_load(unsigned *fails);
int songs_unsorted(void *music);
void drop_input(void);
int pointer_down(void);
void toast_ms(const char *text, int ms);
/* playlist_repair.c: Repair Playlist (the playlist hold's row), and Liked Songs' songs that moved, are missing or were
 * lost; song_moves.c: what else is kept of a song that moved */
void repair_playlist(void *page, int cd_num);
void favourites_poll(void), favourites_due(void);
int song_missing(void *r);
void plays_moved(void), ratings_moved(unsigned (*moved)(unsigned key, unsigned mask));
void likes_clear_ask(void); /* ratings.c: Settings' Reset's Clear Liked Songs */
void likes_changed(void);   /* the user took a like away */
char *scrobble_tag(char *o, char *end, const char *s);
unsigned np_track(void);
void scrub_end(void);
void view_still(void *w);
extern const char *const lock_names[3];
void photos_show(const char *folder, const char *path); /* photos.c: one picture, in the viewer */
int liked_playlists(void *ctx, void *event), playlist_liked(const char *name), playlist_like(const char *name); /* core_more.c */
int playback_queue_remove(unsigned at); /* playback.c */
int playback_queue_cut(void);           /* playback.c: every row after the playing one goes */
int playback_none(void);                 /* playback.c */
/* navigation.c: Q2 Core 1.1's painted words, the accent's band and colour */
void draw_words(void *canvas, const char *s, const rect_t *r, unsigned px, unsigned color,
                int align, int plain);
int words_width(void *canvas, const char *s, unsigned px, int plain);
void accent_fill(void *canvas, const rect_t *r, int R);
void scan_hide(void *dialog); /* classic_pages.c: the background library update */
int scan_show(void);
int scan_hidden(void);
int library_scanning(void); /* coverflow.c */
unsigned accent_rgb(void);
void round_ring(void *canvas, const rect_t *r, int R, unsigned c);
int un_index(void *top); /* upnext.c */
void library_paint(void *w, void *canvas); /* home.c: the Library's Search and Shuffle buttons */
int lock_choice(void);
void lock_set(int choice);
int named_in(const char *names, const char *name);
int bright_tone(unsigned tone);
int ringnav_dispatch(void *target, void *event);
int compact_now_playing(void);
int fields(void *top);
void *field_widget(void *top, int f);
void field_set(void *top, int f);
/* A swipe between the date and time pages moves the field to that page's first. */
static inline int field_on_page(int f, int time) { return time != (f >= 3) ? (time ? 3 : 0) : f; }
int slider_gone(void *win, void *event);
const char *bar_title_of(void *win, void **label);
/* Audited top windows (contexts.inc): each its content-identity class and its flags. */
enum { CTX_DYNAMIC, CTX_FIXED, CTX_FOLDER, CTX_LOCAL };
typedef struct {
    const char *name;
    unsigned char kind, flags;
} context_t;
extern const context_t contexts[];
int context_id(const char *name);
int allowed_top(void *top);
void *surface_under(void *top, void *target, void **other, int wheel);
unsigned local_hash(unsigned h);
int load(menu_t *m, void *w, int recall);
int moving(menu_t *m);
int reconcile(menu_t *m, int settle);
void *more_image(void *w);
#define BAR_ROWS geom_val(V_BAR)
static inline int dialogs_painted(void) { return theme()->painter[PAINT_CONFIRM] != CONFIRM_STOCK; }
char *play_key(void);
unsigned rec_hash(void *r);
unsigned queue_hash(void *q);
extern const unsigned char qm_by[3];
int class_query(unsigned cls, void *r);
void *np_more(void);
int np_more_built(void), np_more_on(void), np_more_key(unsigned key); /* np_more.c */
void np_more_build(void *win), np_more_gone(void),
    np_more_check(void);
void np_more_paint(void *w, void *canvas);
extern int confirm_danger; /* navigation.c: the next confirm's OK is a red Delete */
extern const char *confirm_ok; /* navigation.c: the next confirm's OK reads this (Remove), 0 OK */
void paint_art_px(void *w, void *canvas, const char *name, int x, int y, int px);
void coverflow_prep_paint(void *w, void *canvas); /* coverflow.c: Preparing Artwork's screen */
int coverflow_preparing(int *done, int *all);
void coverflow_prepare_stop(void);
void library_update_ask(void); /* library_lists.c */
void songs_empty_open(void *page), songs_empty_show(void *page, int on);
int songs_empty_key(void *top, unsigned key);
void album_open(void *r);
int chapter_file(void *r);
void chapters_open(void *r);
void *book_place(void *list, void *r, int *at, int *off);
int song_folder(void *r, char *path);

/* np_lyrics.c */
void lyric_init(void);
void lyric_poll(void);
void np_full(int on);
int np_lyrics(unsigned key);
int np_lyric_touch(void *ctx, void *event);

/* quick_settings.c */
int quick_dispatch(void *target, void *event);
void quick_fill(void *w);
void quick_page(void *win, void *canvas);
void quick_scrub(void *w, void *canvas);
void quick_poll(void);
int quick_volume(void);
const char *quick_wheel_toggle(void *top);

/* queue_menu.c */
int qm_hold(void);
void *qm_record(void);
void *qm_collect(void *r);
unsigned qm_album_id(void *r);

/* clock.c */
long clock_back(long long wall);
int clock_due(const void *info);
void clock_show(void);
int time_click(void *target, void *event);
int time_form(void *top);
void time_open(void *win);
void time_paint(void *w, void *canvas);
void time_wheel(void *top, int f, int dir);

/* coverflow_position.c */
void coverflow_position_reset(void);
void coverflow_tail(void); /* coverflow.c: the covers follow the queue's album */

/* neo.c */
#define NEO_NOTE_X 32
#define NEO_NOTE_W 323 /* a setting's gray line */
void neo_row_paint(void *w, void *canvas);
void wifi_paint(void *w, void *canvas); /* wifi_rows.c */
#define NEO_RED_INK 0xfff10ff1u /* a label's colour, the same either way round: neo_red as drawn, the lit words lit */
void neo_red_row(void *label);
int neo_red_at(void *row);
#define NEO_AT_INK 0xfff20ff2u /* ... neo_at: the playing song's name in Up Next */
void neo_bars_in(void *canvas, int x, int y, unsigned argb);
void neo_np_poll(void), neo_volume(void *top, void *canvas, int level, int over);
void neo_big_open(void *win), neo_big_poll(void);
int neo_big_page(void *win), un_moving(void *view);
void np_more_down(void *event);
void *pick_mark(void *item, int on); /* navigation.c: a choice's tick at its row's end */
void neo_swatch(void *canvas, int x, int y, int v, int lit);
void neo_pitch(void *view, int pitch, int y, int gap);
void neo_slider_page(void *w, void *canvas), neo_slider_bar(void *w, void *canvas);
void neo_scroll(void *canvas, int x, int y, int len);
void neo_scroll_in(void *canvas, int x, int y, int len, unsigned c, int a0);
int neo_ask(void *win);
void neo_ask_dress(void *w, void *canvas), neo_ask_paint(void *w, void *canvas, int lit);
void neo_message(void *canvas, const char *s, int x, int y); /* neo_glass.c */
int neo_page_covers(void *win, void *canvas); /* neo.c: no fill of stock's under the page's own ground */
int coverflow_covers(void *win);              /* coverflow.c: Cover Flow's frame is all of its window */
int note_up(void); /* navigation.c: the player's own message is on the screen */
int recap_page(void *win), photo_shown(void *win); /* a page of Recap's; one photo on the screen */
void dither_paint(void *canvas);
int neo_hold_ink(void *w, unsigned *color);
void neo_hold_lit(void *canvas, const rect_t *r, int red);
void neo_hold_tick(void *w, void *canvas, int y), neo_hold_paint(void *w, void *canvas);
int neo_cover(void *w, const char *url);
void neo_page(void *win, void *canvas);
void neo_pane(void *w, void *canvas, int x, int y, int covers, const char *icon, const char *name,
              const char *detail);
void neo_bar(void *bar, void *canvas, void *page, unsigned battery);
void neo_thumb(void *w, void *canvas), neo_thumb_paint(void *w, void *canvas);
int library_row_kind(void *row); /* home.c */
void neo_library(void *w, void *canvas, int on, int words), neo_library_under(void *w, void *canvas, int y);
void neo_sort(void *image), neo_sort_paint(void *w, void *canvas);
void neo_np_open(void *win), neo_np_cover(const char *file), neo_np_paint(void *w, void *canvas);
void neo_np_bar(void *canvas, int y, int w, int on, int held);
void neo_greet(void);
const char *neo_greeting(void);

/* glide.c: the lit block and its list on their way from row to row */
void neo_glide_end(void), neo_glide_drop(void *w), neo_glide_lost(void *w);
int neo_glide_live(void *w), neo_gliding(void), neo_glide_top(void *w, int top);
int neo_glide_to(menu_t *m, int id, int mid, int h, int want), neo_glide_box(menu_t *m, int id, int mid, rect_t *box);
void neo_glide_show(void *w);
void ringnav_carry(void *w, int id); /* Up Next's Move */
/* rowpics.c: a moving list's rows as pictures */
int rowpics_will(void *w, void *canvas), rowpics_paint(void *w, void *canvas), rowpics_making(void);
void *rowpics_lit(void);
void rowpics_block(void *w, const rect_t *box, int white, int red, int home, int ok, int lift), rowpics_done(void *w);
extern int stock_invalidate_trampoline(void *, void *);
extern int stock_rotate_trampoline(void *, void *, const rect_t *, int, int, int);

/* neo_pages.c: the pages with a look of their own */
typedef void (*wheel_text_t)(int i, char *name, unsigned size, char *under); /* row i's name and the line under it */
void neo_mid(void *view);
int neo_mid_box(void *view, rect_t *r);
void neo_wheel(void *win, void *list, int two, wheel_text_t text);
void neo_wheel_down(void *event);
int neo_wheel_tap(void *target, void *event), neo_is_wheel(void *win);
void neo_empty(void *win, const char *picture, const char *what, const char *how);
void neo_empty_paint(void *w, void *canvas, const char *picture, const char *what, const char *how, int x0, int y0);
int neo_album_page(void *win);
int neo_now(const char *path), neo_now_cover(void *w), un_page_on(void *win);
void neo_pages_poll(void), era_poll(void);
void *neo_album_lead(void *w); /* an album's Play All: the wheel's first stop, outside the songs' surface */
void neo_album_bar(void *view);
void neo_files_open(void *win), neo_files_row(void *button), neo_files_leave(void);
const char *neo_files_tag(void *r, const char **artist);
void neo_pages_ground(void *w, void *canvas), neo_pages_paint(void *w, void *canvas);
int lead_lit(void *w);        /* navigation.c: the wheel is on w, a stop outside its list */
void *files_table(void *w);   /* the table_client under w */

/* np_bar.c */
void np_sync(void *top);
void *page_of(void *top); /* the page in front, or under the pop-up that is */
void *bar_top(void), *bar_page(void *top); /* ... whose top line shows: never the lock screen */
void *lockscreen_win(void); /* lockscreen.c: 0 while there is none */
void bar_title(void *bar, void *top);
int home_menu(void *top);               /* Home's page in front (navigation.c) */
const char *coverflow_home_title(void); /* Home's title (coverflow.c) */
void slider_fill(void *slider, unsigned color);
void slider_knobless(void *slider);
void np_theme(void);
void paint_scrubber(void *w, void *canvas);
/* One row of final colour, its alpha the row's. Inline: the round boxes' edges call it a pixel at a
 * time, and an exported call passes w on the stack. */
static inline void scrub_row(void *canvas, unsigned c, int x, int y, int w) {
    stock_canvas_set_fill_color(canvas, (RGBA(c & 0xffffffu) & 0xffffffu) | (c & 0xff000000u));
    canvas_fill_rect(canvas, x, y, w, 1);
}
void np_fill(int scrub);

/* theme_engine.c */
#define ACCENT_N SETTING_N_ACCENT /* the ACCENTS rows: theme_engine.c's accents[] has as many */
enum {
    SETTING_ACCENT,
    SETTING_HOME,
    SETTING_BATTERY,
    SETTING_THEME,
    SETTING_SHORTCUT,
    SETTING_ROUNDED,
    SETTING_LIGHT,
    SETTING_KEEPLIT,
    SETTING_NPCENTRED,
    SETTING_KEYTONEHP,
    SETTING_SCRUBSINGLE,
    SETTING_TIMETITLE,
    SETTING_OWN
};
#define INK_LABEL 1
#define INK_EDIT 15
#define INK_TAB 10
#define INK_BUTTON 5
enum { PODCASTS = 1, AUDIOBOOKS, PHOTOS, BOOKS, VIDEOS };
enum { TONE_LIGHT = 2, TONE_RED = 3 }; /* columns of ACCENTS */
int geom_val(int v) __attribute__((pure));
extern const char *const MEDIA[];
unsigned flip_if(int on, unsigned c) __attribute__((pure));
int accent(void);
unsigned accent_map(unsigned c, int preset, int tone);
const int *clock_now(int *buf);
unsigned flip(unsigned c) __attribute__((pure));
unsigned flip_v(unsigned v, unsigned paper, unsigned ink);
int ipod_home(void);
const char *ipod_home_shortcut(void);
void light_apply(const int *tm);
int light_day(const int *tm);
int neutral(unsigned c);
int np_layout(void);
const char *option_key(const theme_t *T, int setting);
const option_t *option_of(const theme_t *T, int setting);
int *option_slot(const theme_t *T, int setting);
unsigned red_map(unsigned c, unsigned tone, unsigned glyph, int light);
int setting(int i);
int shortcut(void);
unsigned tone_of(const unsigned *a, int tone);
extern const char *const accent_names[];
extern const char *const np_pages[];
extern const int setting_counts[];
extern int *const setting_values[];
static inline const unsigned *tones_of(int v) { return theme()->schemes[v].tones; }
static inline const unsigned *tones(void) { return tones_of(accent()); }

/* scrobble_ui.c */

/* volume.c */
void rate_panel_paint(void *w, void *canvas); /* ratings.c */
int recap_bar(void *canvas, void *page);      /* foryou.c (recap.inc) */
void vol_paint(void *top, void *canvas);

/* smart_wifi.c */
void smart_poll(void);

/* battery.c */
void battery_tick(int level, int cable);
unsigned battery_log(char *out, unsigned size);
int battery_history(void *ctx, void *event);
void battery_paint(void *w, void *canvas);

/* system.c */
void power_poll(void);
int charge_stop(void);                          /* Charge Limit's level, 0 off */
unsigned charge_log(char *out, unsigned size); /* what it did, for Battery History's Export Log */

/* usb_page.c: USB Storage's page with its button */
void usb_page_open(void *win), usb_page_gone(void);
/* classic_pages.c: Wi-Fi Transfer's files and the one on its way; wifi_transfer.c: whether it is on, and off */
int wifi_files(int *part), wifi_words(char *out, unsigned size, int files, int part);
int wifi_transfer_on(void);
void wifi_transfer_stop(void);
int usb_page_key(void *top, unsigned key);
const char *usb_page_button(void); /* the button's word, 0 without one */
int usb_page_safe(void);
int usb_connect(void *ctx, void *event);

/* bootanim.c */
int startup_held(void); /* the start-up clip is still on the screen */
void startup_row(void *win, void *view); /* Display > Appearance's Startup Screen */
void startup_paint(void *w, void *canvas); /* its progress screen (ringnav_paint) */
int photo_file(const char *name);        /* photos.c: a .jpg, .jpeg or .png, not hidden */
/* system.c: w << 16 | h of a JPEG stock display_logo draws, else 0 */
unsigned jpeg_size(const unsigned char *b, unsigned n);

/* usb_charge.c: wrappers for charging, configuration loading and USB gadget dispatch. */
int ringnav_usb_charge(int on), usb_charge_held(void), usb_charge_wanted(void);
void usb_charge_row(void *win, void *view);    /* USB's Charge From Computer */
int dac_charge(void); /* 0 off, 1 on, 2 never */
void dac_charge_set(int mode), dac_charge_pick(void);
void row_label(void *label, const char *text); /* navigation.c: a settings row's "Title: value" */
int ringnav_usb_config(void), ringnav_usb_detect(void), ringnav_usb_status(void);
int stock_usb_config_trampoline(void), stock_usb_detect_trampoline(void);
int stock_usb_status_trampoline(void);

/* library_lists.c */
void album_view_toggle(void);
int era_menu(void *ctx, void *event);
int era_sql(const char *sql, int (*row)(void *, int, char **, char **), void *ctx);
int long_songs(void *ctx, void *event);
void *songs_by_path(const char *const *paths, unsigned n);
/* durations.c: UI-thread API (duration_seconds and duration_text in peq.h); the worker alone
 * probes files, the UI publishes after join. */
int durations_start(void *songs), durations_busy(int *done, int *total);
void durations_cancel(void), durations_poll(void), durations_shutdown(int bounded);
/* mix.c, Start Mix: the hold menu's start on a song (playing: it is the playing one), every UI
 * pass, and the stop of its pass over new songs before the card or the power goes */
void mix_start(void *r, int playing), mix_poll(void), mix_stop(int bounded);
/* analyze.c, Analyze Songs: a run, the songs left to it (-1 not counted yet), how far it is, and its row in Settings */
int analyze_running(void), analyze_left(void), analyze_progress(unsigned *done), analyze_start(void);
void analyze_stop(void), analyze_poll(unsigned now), *analyze_row(void *view);
void analyze_time(char *out, unsigned size, unsigned n, int brief), analyze_number(char *out, unsigned size, unsigned n);
#ifdef CABLE_FAKE /* an emulator-only build: it has no cable (build.py Q2_CABLE_FAKE) */
#define CABLE_IN 1
#else
#define CABLE_IN (g_usbdet_value != 0)
#endif
void autoplay_poll(void); /* autoplay.c */
int autoplay_on(void);    /* navigation.c: Playback's Autoplay, off by default */
int autoplay_lib_on(void); /* and its Continue Into Library (only with Autoplay on), off by default */
void history_add(unsigned key); /* foryou.c */
int foryou_menu(void *ctx, void *event);
/* search.c: the lit result's song for its hold menu (queue_menu.c qm_hold_search) */
int search_song_at(void *top, unsigned *rows);
void *search_songs(void);
int qm_hold_search(void *top);
void mp_counted(void *r, unsigned key, unsigned evicted);
void mp_stale(void);
int most_played(void *ctx, void *event);
int shuffle_menu(void *ctx, void *event);
int shuffle_play(void *all);
int tidal_downloads(void *ctx, void *event);

/* tags.c */
int scan_quote(char *sql, unsigned cap, unsigned *n, const char *s);
/* library_scan.c: Update Library's walk, a song's answer and its row's UPDATE (tags.c tags_refresh) */
void scan_untagged(void);
int scan_known(void *row), scan_write(const char *sql), tags_refresh(void *row, unsigned id);
int stock_updatemusic_trampoline(void *win, void *ctx);
int duration_stat(const char *path, unsigned *stamp); /* size, mtime, its ns; any thread's */
#define FNV64_SEED 0xcbf29ce484222325ull /* FNV-1a 64's start */

/* ratings.c */
const char *hearts_text(char *s, int n);
void rate_keys(const unsigned *want, unsigned n, unsigned char *h); /* hearts by listen_key */
int rate_keep(int album, unsigned key, int n);
int rate_kept(int album, unsigned key);
int rate_key(void *top, unsigned key);
int rate_open(void);
int rate_saved(int k);
void rate_album_favs(void *album, int on);
int fav_told(void *r, int on); /* ratings: a My Fav change told to the song's card app */
int rate_show(void *win, int pick, unsigned album);
void rate_bind(void *win); /* ratings: Now Playing's heart */
int rated_albums(void *ctx, void *event);
int rt_closed(void *ctx, void *event);
int ratings_menu(void *ctx, void *event);
void ratings_copy_due(void);
int ratings_copying(void); /* its copy is under way, a page of rows a UI pass */
void ratings_copy_poll(void);
int rt_play(void *ctx, void *event);

/* classic_pages.c */
int kb_key(void *w);
void kb_open(void *win);
void kb_paint_key(void *w, void *canvas);
void msg_open(void *win);
void msg_paint(void *w, void *canvas);
void spec_open(void *win); /* Scan Specified Folders */
int scan_folders_open(void); /* scan_folders.c: Q2 Core's own Scan Folders page */
int scan_folders_row(void *ctx, void *event);
int scan_now_row(void *ctx, void *event);
void stat_open(void *win), stat_paint(void *w, void *canvas); /* classic_pages.c status pages */
int goodbye_on(void), goodbye_paint(void *w, void *canvas), goodbye_bar(void *canvas); /* goodbye.c */
void sort_dress(void); /* queue_menu.c: stock's sort window as the hold menu's panel */
void wifi_add_open(void *win), wifi_add_paint(void *w, void *canvas); /* classic_pages.c */
void t9_paint(void *w, void *canvas);
void pl_box_open(void *win);
void pl_box_paint(void *w, void *canvas);
void search_open(void *win);
void search_paint(void *w, void *canvas);
void search_tabs_paint(void *group, void *canvas);
void search_x(void *w, void *canvas);
int search_del(void *w);
void *search_trash(void *list);
void search_trash_size(void *win);
void search_over(void *w, void *canvas);
void upnext_paint(void *w, void *canvas); /* upnext.c: the playing row's play mark */
void np_info_line(void *w, void *canvas); /* navigation.c: a song details row's line */
void search_res_paint(void *w, void *canvas); /* search.c: the results' field strip, play mark */
/* search.c: Q2 Core's Search (a word index of the library, one results list) */
void search_results_poll(void);    /* each pass: a finished search's results, over Search */
void search_index_stale(void);     /* the library changed: the index is made again */
void search_index_dirty(void);     /* a song's tags changed in place: made again when Search opens */
int setting_find(const char *word, int from);
const char *setting_label(int i), *setting_page(int i);
void setting_open(int i); /* navigation.c: a Settings search hit's page */
unsigned search_generation(void);
const char *search_words(void);
void *row_cover(void *item, void *t, int h, const char *image); /* upnext.c */
void row_cover_quiet(int on); /* row_cover's rows ask for no picture until rows_thumbs */
void rows_thumbs(void *view, void *const *items, void *const *recs, unsigned n, unsigned *seen,
                 unsigned *made);
void search_thumb_poll(void); /* search.c: the results' pictures, each UI pass */
/* song_thumb.c: a song's own picture. 1: its url in url (600 bytes); 0: it has none; -1: not made
 * yet (ask: have it made) */
int song_thumb(const char *path, char *url, int ask);
unsigned song_thumb_made(void);
void song_thumb_clear(void);
void un_poll(void); /* upnext.c: Up Next follows the playing track, and its rows' pictures */
void *songs_by_id(const unsigned *ids, unsigned n);           /* library_lists.c */

/* playlists.c */
/* Classic's Playlists (pl_dress): a page's add mode (ringnav_playlist), the button of a row that
 * isn't a playlist, its list item's action + 1, a playlist row's item, whether the rows pl_rows
 * last showed were select mode's, and the empty list's label. */
#define PL_MODE "_pl_mode"
/* Which of the pages built under one name a window is, so each keeps its own row (context_now): display_page's and
 * playset_page's sub-pages, For You's song lists. */
#define PAGE_PART "_page_part"
void page_only(void *win, int part);                             /* navigation.c: its older copy goes */
#define PL_ACTION "_pl_action"
#define PL_ACT "_pl_act"
#define PL_ROW "_pl_row"
#define PL_MARKING "_pl_marks"
#define PL_NONE "_pl_none"
#define PL_ART "_pl_art"
void qm_playlist_bind(void *w, int depth, int (*pick)(void *, void *));
void qm_select(void);
int qm_playlist_gone(void *ctx, void *event);
int qm_playlist_pick(void *ctx, void *event);
int ple_key(unsigned key, int phase);
int ple_listing(void);
int pl_first(menu_t *m, int cur);
void pl_fit(void *button);

#endif
