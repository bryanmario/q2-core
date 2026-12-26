/* The landing: a song picked on Cover Flow's flip panel. The panel goes on round the way it opened, its front the
 * song's cover, and lands as Now Playing's, the page behind it turning into Now Playing's meanwhile. Its frames, the
 * whole screen's (coverflow_land_render), then its life from the click (coverflow.c play) to the hand-over to Now
 * Playing's own drawing. */
#include "coverflow.h"
#include "neo.h"

#define LAND_MS 420       /* Settings > Cover Flow > Flip: Standard */
#define LAND_SLOW_MS 1600 /* and Cinematic */
#define LAND_HOLD_MS 2000 /* the landed frame waits this long at most for the player's own cover */
#define LAND_HOLD_TICK_MS 50
#define LAND_FIRST_PAINT_MS 2000 /* open to Now Playing's first paint; about 700 ms on the Q2 */

/* From land_start to land_end: the picked row, then Now Playing's window and its cover's place on the screen; the
 * frame, the page behind the panel (from) and Now Playing's with no cover on it (to), whole screens; the panel's back
 * and the cover (NEO_NP_SIDE square, red low); top the window under the press, at the time Now Playing opened, t0 the
 * first paint's (slid on by a late tick); ms the frame's (-1 before the first paint); path the song's (song_key). */
static struct {
    void *win, *top, *frame;
    unsigned *from, *to, *back, *front;
    unsigned timer, at, t0, path;
    int row, ms, len, x, y, has;
} land __attribute__((section(".scratch")));

int coverflow_landing(void) { return land.front != 0; }

/* A song's key: its path's FNV and its CUE start, as a CUE image's tracks share one path. */
static unsigned song_key(void *r) {
    return hash_bytes(fnv(FNV_SEED, P(r, REC_PATH)), (const unsigned char *)r + REC_CUE_START, 4);
}

/* From the click until the motion ends (coverflow_turning). */
int land_turning(void) {
    return land.front && (land.ms < 0 || (unsigned)time_now_ms() - land.t0 < (unsigned)land.len);
}

/* The click lights the row and keeps the panel standing, its back captured; the song's page opens under it
 * (coverflow_play), is painted aside once, and from its first paint on the screen the frames run for len ms. The last
 * one stays until the player has this song's cover (np_art_ready), LAND_HOLD_MS at most. Anything else ends it at
 * once, Now Playing then shown as it is: no first paint within LAND_FIRST_PAINT_MS of the open, another window on top,
 * another song, a touch, the wheel or Return (ringnav, land_key). */
extern int np_art_ready(void);
extern void ringnav_light(void *list, int index), drop_held(void);

static void land_end(void) {
    stop_timer(&land.timer);
    if (land.frame) bitmap_destroy(land.frame);
    free(land.from);
    free(land.to);
    free(land.back);
    free(land.front);
    memset(&land, 0, sizeof land);
}

/* How far Now Playing's page has come in at the turn p (16.16), of 256: from the quarter turn on, all there before
 * the cover lies still. */
static int land_page(int p) {
    int k = (p - CF_ONE / 5) / 184;
    return k < 0 ? 0 : k > 256 ? 256 : k;
}

/* The frame at ms into land.frame. */
static void land_render(int ms) {
    unsigned *d = (unsigned *)bitmap_lock_buffer_for_write(land.frame);
    int p = coverflow_flip_eased(ms, land.len), k = land_page(p);
    if (d) {
        int pitch = (int)(bitmap_get_line_length(land.frame) / 4);
        for (int y = 0; y < FLIP_H; ++y) {
            unsigned *o = d + y * pitch;
            const unsigned *a = land.from + y * CF_VIEW_W, *b = land.to + y * CF_VIEW_W;
            if (!k || k == 256)
                memcpy(o, k ? b : a, CF_VIEW_W * 4);
            else
                for (int x = 0; x < CF_VIEW_W; ++x) o[x] = tilt_mix(a[x], b[x], (unsigned)k) | 0xff000000u;
        }
        coverflow_land_render(d, pitch, p, land.back, land.front, NEO_NP_SIDE, land.x, land.y);
        bitmap_unlock_buffer(land.frame);
    }
    land.ms = ms;
}

/* The window and the top line, which both show the frame. */
static void land_show(void) {
    void *line = *(void *const *)system_bar;
    if (land.win) widget_invalidate_force(land.win, 0);
    if (line) widget_invalidate_force(line, 0);
}

/* Over Now Playing's window (ringnav_paint, after its children): the first paint starts the clock. */
void land_paint(void *w, void *canvas) {
    if (!w || w != land.win) return;
    if (land.ms < 0) land.ms = 0, land.t0 = (unsigned)time_now_ms();
    int y = I(w, W_Y), h = FLIP_H - y, from[4] = { 0, y, CF_VIEW_W, h }, to[4] = { 0, 0, CF_VIEW_W, h };
    canvas_draw_image(canvas, land.frame, from, to);
}

/* The top line's rows of it over Now Playing (neo_bar); its words' ink into *ink. 0: none runs. */
int land_bar(void *canvas, void *page, unsigned *ink) {
    if (!page || page != land.win) return 0;
    int r[4] = { 0, 0, CF_VIEW_W, TOP };
    canvas_draw_image(canvas, land.frame, r, r);
    *ink = land.ms >= 0 && land_page(coverflow_flip_eased(land.ms, land.len)) >= 128 ? WHITE : cf_ground_ink();
    return 1;
}

/* Now Playing's window going: the landing with it, the covers drawn again under it. */
static int land_gone(void *ctx, void *event) {
    if (ctx != land.win) return 0;
    land_end();
    widget_invalidate_force(cf.covers, 0);
    return 0;
}

/* Each FLIP_TICK_MS of the motion: the frame at the clock's ms (after a slow frame two ticks on from the last one, the
 * clock slid with it, so it slows and never skips). Then every LAND_HOLD_TICK_MS of the hold. */
static int land_tick(const void *unused) {
    void *wm = window_manager(), *r, *top = window_manager_get_top_window(wm);
    unsigned now = (unsigned)time_now_ms(), pos, n;
    /* ponytail: the touch is polled per tick, so a tap shorter than one goes to Now Playing; ending it on the
     * pointer's own down event would catch every one */
    if (top != land.win || !(r = queue_now(&pos, &n)) || song_key(r) != land.path ||
        window_manager_get_pointer_pressed(wm)) {
        /* a dialog on top keeps the bar's title: Now Playing's; a page names its own */
        if (top && top != land.win && tk_strcmp(widget_get_type(top), "window")) bar_title_name(land.win);
        land_show();
        land.timer = 0;
        land_end();
        return 0;
    }
    int ms = (int)(now - land.t0);
    if (land.ms < 0) {
        /* ponytail: Centre is dropped for up to LAND_FIRST_PAINT_MS + ms if Now Playing never paints */
        if (now - land.at < LAND_FIRST_PAINT_MS) return 8; /* RET_REPEAT: no first paint yet */
    } else if (land.ms < land.len) {
        if (ms - land.ms > 4 * FLIP_TICK_MS) ms = land.ms + 2 * FLIP_TICK_MS, land.t0 = now - (unsigned)ms;
        if (ms > land.len) ms = land.len;
        land_render(ms);
        land_show();
        if (ms < land.len) return 8;
        if (!(land.timer = timer_add(land_tick, 0, LAND_HOLD_TICK_MS))) land_end();
        return 0;
    } else if (!np_art_ready() && ms - land.len < LAND_HOLD_MS)
        return 8;
    land_show(); /* handed over: Now Playing's own drawing */
    land.timer = 0;
    land_end();
    return 0;
}

/* The song plays. Its window must be a Now Playing other than the one on top at the press (land.top), on its first
 * page, the cover's, all of it on the screen; else Now Playing stays as it opened. */
static int land_open(const void *unused) {
    land.timer = 0;
    coverflow_play(land.row);
    if (!land.front) return 0; /* ended while Now Playing opened */
    void *win = window_manager_get_top_window(window_manager()), *art = 0, *view = 0;
    if (win != land.top && !tk_strcmp(widget_get_prop_str(win, "name", ""), "playing_page"))
        art = widget_lookup(win, "img_cover", 1), view = widget_lookup(win, "slide_view", 1);
    int x = 0, y = 0;
    for (void *a = art; a && a != win; a = P(a, W_PARENT)) x += I(a, W_X), y += I(a, W_Y);
    y += art ? I(win, W_Y) : 0;
    if (!art || (view && widget_get_prop_int(view, "value", 0)) || I(art, W_W) != NEO_NP_SIDE ||
        I(art, W_H) != NEO_NP_SIDE || x < 0 || y < TOP || x + NEO_NP_SIDE > CF_VIEW_W || y + NEO_NP_SIDE > FLIP_H ||
        !(land.to = calloc(CF_VIEW_W * FLIP_H, 4)) ||
        !neo_np_aside(win, np_art_ready(), land.has, x, y, land.to, land.front) ||
        !(land.timer = timer_add(land_tick, 0, FLIP_TICK_MS))) {
        land_end();
        return 0;
    }
    land.x = x, land.y = y, land.at = (unsigned)time_now_ms();
    land_render(0);
    land.ms = -1, land.win = win;
    widget_on(win, EVT_DESTROY, land_gone, win);
    land_show();
    return 0;
}

/* Cover Flow closing or loading again under the landing, or its wheel or Return (land_key): a press not over yet plays
 * its song now, as with no landing; a frame drawn over Now Playing goes with it. */
void land_drop(void) {
    if (land.timer && !land.win) coverflow_play(land.row);
    if (land.win) land_show();
    land_end();
}

/* ringnav's key until the motion's last frame, which names the bar, is drawn (land_turning's clock runs out a tick, or
 * a stall, sooner): the wheel or Return ends the landing, the bar then naming Now Playing (a volume pop-up the tick
 * opens would keep it on Cover Flow's). 1 for a Return Now Playing doesn't take yet (its open event comes after the
 * pass's input): dropped, not replayed after the open event. A second one reaches Cover Flow's page, whose keyup drops
 * it. */
int land_key(unsigned key) {
    if (!land.front || land.ms >= (land.len ? land.len : LAND_MS) ||
        (key != KEY_PREV && key != KEY_NEXT && key != KEY_RETURN))
        return 0;
    land_drop();
    void *wm = window_manager(), *top = window_manager_get_top_window(wm);
    bar_title_sync(top);
    return key == KEY_RETURN && !*(volatile unsigned char *)RETURN_RELEASE_LATCH &&
           P(wm, W_KEY_TARGET) != top;
}

/* The click on row (t), or 0: Now Playing then opens at once. The panel standing, not turning back (a row's click can
 * come during it), the memory for the five pictures and what is made with them, and the panel's own picture. The cover
 * is the cache's of the album the panel shows, a playlist's song's own album's, until the player has the song's
 * (neo_np_aside); has 0: it has none. */
int land_start(void *t, int row) {
    unsigned kb = (CF_VIEW_W * FLIP_H * 6 + BACK_W * BACK_H + 2 * CF_TEXELS) / 256 + MP4_SPARE_KB;
    if (!classic_pages() || !fl.panel || fl.dir || mem_available_kb() < kb ||
        !(land.front = calloc(CF_TEXELS, 4)))
        return 0;
    /* ponytail: the album's cache, so a track with its own embedded picture swaps at the hand-over if the player is
     * slower than the page; the track's own would need its decode on the click */
    void *r = cf.scoped == PLAYLISTS ? t : cf_rec(cf.album);
    char url[600] = "file://";
    if (r) art_path(url + 7, album_key(r), "");
    land.has = r && cf_decode(url, land.front, 1, 0);
    if (!r || !(land.from = calloc(CF_VIEW_W * FLIP_H, 4)) || !flip_alloc()) {
        land_end();
        return 0;
    }
    coverflow_flip_page(land.from);
    ringnav_light(widget_get_child(widget_get_child(fl.panel, 1), 0), row); /* lit, tapped too */
    int painted = flip_capture();
    widget_set_visible(fl.panel, 1, 0);
    widget_invalidate_force(fl.panel, 0);
    land.frame = fl.frame, land.back = fl.back, fl.frame = 0, fl.back = 0;
    land.path = song_key(t), land.row = row, land.ms = -1;
    land.len = pod_value(POD_CF_FLIP) ? LAND_SLOW_MS : LAND_MS;
    land.top = window_manager_get_top_window(window_manager());
    if (!painted || !(land.timer = timer_add(land_open, 0, 1))) { /* its paper alone would turn a blank sheet */
        land_end();
        return 0;
    }
    drop_held(); /* wheel ticks held before a tap's pick */
    return 1;
}
