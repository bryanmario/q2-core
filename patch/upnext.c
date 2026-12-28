/* Up Next (docs/internals.md#queue-menu): View Queue's list. queue_menu.c's qm_run opens it
 * (up_next), and ringnav_keylong hands a Play/Pause hold on a row to un_hold. Q2 Core 1.1:
 * every mode, not only a shuffle's, and each row the album's square cover,
 * the title over the artist. Q2 Core 1.2.8: one play order top to bottom, what already
 * played above the playing track (playback_rows), so the list scrolls back to the first song,
 * shuffle too; the playing row a light gray band and its play mark (upnext_paint); Move takes any
 * row anywhere, the playing one and what played too, indented while it moves. */
#include "navigation.h"
#include "neo.h"
#include "peq.h"
#include "playback.h"
#include "stock.h"

/* Up Next's snapshot cap, what played at most half of it. ponytail: ringnav navigates at most
 * MAX_ENTRIES (512) rows; a table_client page for more */
#define UP_NEXT_ROWS 500
#define UN_GAP 10                                          /* the cover to the text */
#define UN_SLIDES 12                                       /* rows on their way at once */
#define UN_INDENT 18                                       /* a moving row's step right */
#define UN_TEXT_END 312                                    /* text stops before the marks */
#define SEL "_ringnav_index"                               /* navigation.c's */
unsigned queue_hash(void *q);                              /* navigation.c */
const char *track_name(char *buf, unsigned size, void *t); /* coverflow.c */
unsigned album_key(void *r);                               /* coverflow.c */
char *art_path(char *out, unsigned key, const char *suffix);
int row_selected(void *w); /* navigation.c */
void *nth_label(void *w, int *k);
int mix_planning(void); /* mix.c */
void ringnav_light(void *list, int index);
static struct {
    void *page;                 /* Up Next's page, one at a time */
    unsigned idx[UP_NEXT_ROWS]; /* its rows' queue indices (playback_rows) */
    void *view, *now;           /* its list; the playing track's row */
    unsigned n, cur, hash, row; /* its rows, the playing one's, the queue_hash, a hold's */
    void *item[UP_NEXT_ROWS];   /* the rows' widgets */
    /* Move (un_move_key): on, the row the track is at now, the one it was picked up from, the track itself (un_key) */
    int mv;
    unsigned mv_row, mv_at, mv_key;
    struct {
        void *item;
        float off;
        unsigned at;
    } slide[UN_SLIDES]; /* rows that made room, on their way: px still to go, as of when */
    unsigned loads, edits; /* playback_loads and playback_edits when the rows were taken */
} un __attribute__((section(".scratch")));

/* A row's square cover: Cover Flow's art for the album, else stock's small cover (the Albums
 * list's, /mnt/mmc/.sldp), else the placeholder; t 0: the image named in its place (Search's
 * Settings rows). Shared with search.c. */
/* Q2 Core 1.3.2: a song's row shows the song's own picture first (song_thumb.c): the
 * placeholder while it is made (ask: have it made), its album's cover only when the song has none.
 * What song_thumb answered. */
static int rc_quiet; /* 1 while Up Next fills its rows: un_poll asks for the ones on show */
static int rc_image(void *img, void *t, const char *image, int ask) {
    char file[600] = "file://", md5[48];
    const char *album = t ? P(t, REC_ALBUM) : (const char *)0;
    int own = t ? song_thumb(P(t, REC_PATH), file, ask) : 0;
    /* Cover Flow's cache keeps an empty file for an album with no art: only one with bytes is art.
     * No art anywhere: the vinyl, as the song lists show it. */
    if (!t) {
        tk_snprintf(file, sizeof file, "%s", image ? image : "classic_light_neo_tile_44");
    } else if (own > 0) {
    } else if (own < 0) {
        tk_snprintf(file, sizeof file, "classic_light_neo_tile_44");
    } else if (album && *album && (art_path(file + 7, album_key(t), ""), file_size(file + 7) > 0)) {
    } else if (album && *album) {
        toolsMd5String(album, md5, 16);
        md5[16] = 0;
        tk_snprintf(file, sizeof file, "file:///mnt/mmc/.sldp/%s0.jpg", md5);
        if (file_size(file + 7) <= 0) tk_snprintf(file, sizeof file, "classic_light_neo_tile_44");
    } else
        tk_snprintf(file, sizeof file, "classic_light_neo_tile_44");
    const char *has = widget_get_prop_str(img, "image", ""); /* 0 on a new image */
    if (!has || strcmp(has, file)) image_base_set_image(img, file);
    widget_set_prop_int(img, "_own", own >= 0); /* settled: un_poll asks no more */
    return own;
}
void row_cover_quiet(int on) { rc_quiet = on; }
void *row_cover(void *item, void *t, int h, const char *image) {
    int tile = tk_str_start_with(image ? image : "", "classic_light_neo_c"), side = tile ? 52 : 44, x = tile ? 20 : 24;
    (void)h;
    void *img = image_create(item, x, tile ? 2 : 6, side, side);
    image_set_draw_type(img, 4); /* scale_auto */
    widget_set_prop_int(img, "_rc", 1); /* rows_thumbs finds it */
    if (t && I(t, REC_TYPE) == 8 && P(t, REC_PATH)) /* neo_now_cover's */
        widget_set_prop_int(img, "_song", (int)(fnv(FNV_SEED, P(t, REC_PATH)) | 1));
    rc_image(img, t, image, !rc_quiet);
    /* the labels move right of it */
    for (unsigned i = 0, n = widget_count_children(item); i < n; ++i) {
        void *label = widget_get_child(item, i);
        if (label == img) continue;
        int lx = 78, right = I(label, W_X) + I(label, W_W);
        widget_move_resize(label, lx, I(label, W_Y), right > lx ? right - lx : 0, I(label, W_H));
        /* Q2 Core 1.6.2: a long name rests on its start until its row is lit (the marquee then
         * runs it, marq_moved). Without the flag every long name on the page ran at once, each
         * caught mid-way: the "cut" first letters of Search's and a mix's rows. */
        if (!tk_strcmp(widget_get_type(label), "hscroll_label")) hscroll_label_set_only_focus(label, 1);
    }
    return img;
}

/* The row lit and brought into view. */
static void un_show(unsigned row) {
    if (!un.n) return;
    if (row >= un.n) row = un.n - 1;
    ringnav_light(un.view, (int)row);
    ringnav_select(un.view, (int)row, (int)un.n);
}

/* A row plays its track as stock's queue does (player_start_queue, unless Headphones required
 * forbids it); the playing track's row goes to Now Playing. One of what played, under advanced
 * play, is taken out of the history's place first (playback_pick), so the order carries on after
 * it. The page closes either way, as its snapshot is then stale. ponytail: a snapshot taken on open
 * (and again on a hold's move), capped at UP_NEXT_ROWS; the page does not follow the playing
 * track, and a queue replaced while it is open (a folder play's next folder) leaves a row's tap
 * naming another track; a hold checks. */
/* Q2 Core 1.4.0 (in 1.3.9, spinning a mix's long Up Next fast up and down, a song started as
 * if picked). 1.3.3 dropped a Centre within 400 ms of a spin, in the key path only; a press a
 * little later, or a palm or thumb on the screen (a row's tap comes here, past the key path), still
 * played a row. Now any pick, key or touch, within UN_SPIN_QUIET_MS of a spin is dropped: a real
 * pick after spinning comes once the list has stood still a moment. One tick and a press still
 * plays at once. */
#define UN_SPIN_QUIET_MS 1200
int wheel_spun_within(unsigned ms); /* navigation.c */
/* Q2 Core 1.9.9: the picked song is seen playing: Now Playing in front, on its first page (it came back on the menu Up
 * Next was opened from), and opened where Up Next lay over another page. */
static void un_playing(void) {
    static const int context[4] = { 0, 0, 0xff, 2 }; /* as playback_np */
    if (!st.np_win || window_manager_get_top_window(window_manager()) != st.np_win)
        navigator_switch_to_with_context("playing_page", context, 0);
    if (st.np_slide && widget_get_prop_int(st.np_slide, "value", 0)) slide_view_set_active_ex(st.np_slide, 0, 0);
}
static int un_play(void *ctx, void *event) {
    if (wheel_spun_within(UN_SPIN_QUIET_MS)) return 0;
    void *q = P(mcl_pdeqplaylist, 0);
    unsigned row = (unsigned)(long)ctx, at = row < un.n ? un.idx[row] : ~0u;
    int keeps = row == un.cur || (q && playback_keeps(q, (int)at));
    int plays = !keeps && q && at < deque_size(q) && !check_forbid_play_no_headset(0);
    np_fade_keep(); /* the list fades into it (np_fade.c) */
    if (plays) {
        if (row < un.cur) playback_pick(at);
        press_stamp(), player_start_queue((int)at);
    }
    navigator_back();
    if (keeps) playback_np();
    if (keeps || plays) un_playing();
    np_fade_show(plays);
    return 0;
}
/* Its text box ends at end, starting dx further right (a moving row's indent). */
static void un_text(void *item, int dx, int end) {
    for (unsigned k = 0, m = widget_count_children(item); k < m; ++k) {
        void *c = widget_get_child(item, k);
        int x = I(c, W_X) + dx, right = I(c, W_X) + I(c, W_W) + dx;
        if (tk_strcmp(widget_get_type(c), "image") && right > end) right = end;
        widget_move_resize(c, x, I(c, W_Y), right > x ? right - x : 0, I(c, W_H));
    }
}
/* The rows, taken again; sel, if not -1, the row selected. */
static void un_fill(int sel) {
    void *q = P(mcl_pdeqplaylist, 0);
    unsigned cur = 0, n = q ? playback_rows(un.idx, UP_NEXT_ROWS, &cur) : 0;
    un.n = n;
    un.cur = cur;
    un.hash = q ? queue_hash(q) : 0;
    un.loads = playback_loads, un.edits = playback_edits;
    int top = un.view ? I(un.view, SCROLL_Y) : 0;
    memset(un.slide, 0, sizeof un.slide);
    void *view = un.view =
        page_list_or(un.page, un.page, un.mv ? "Move" : "Up Next", "No Songs in Queue", n, 64);
    char name[512];
    un.now = 0;
    for (unsigned i = 0; i < n; i++) { /* the title over the artist, if tagged */
        void *t = deque_at(q, un.idx[i]);
        const char *artist = P(t, REC_ARTIST);
        void *item = page_row_detail(view, i, track_name(name, sizeof name, t), artist ? artist : "",
                                     un_play);
        un.item[i] = item;
        rc_quiet = 1; /* up to 500 rows: un_poll has the ones on show made */
        row_cover(item, t, page_h(64), 0);
        rc_quiet = 0;
        int moving = un.mv && i == un.mv_row;
        /* its text ends before the play mark or the move arrows; a moving row steps right */
        if (moving || i == cur) un_text(item, moving ? UN_INDENT : 0, UN_TEXT_END);
        if (i == cur) {
            int first = 0;
            void *title = nth_label(item, &first);
            un.now = item;
            if (title) widget_set_prop_int(title, "style:normal:text_color", (int)NEO_AT_INK);
        }
    }
    int most = I(view, VIEW_CONTENT_H) - I(view, W_H);
    if (top > most) top = most;
    if (n && top > 0) scroll_view_set_offset(view, 0, top); /* where it was: a row put down stays under the eye */
    if (sel >= 0 && n) ringnav_select(view, sel, (int)n);
}
/* The page gone: the next View Queue opens a new one. */
static int un_closed(void *ctx, void *event) {
    un.page = un.now = un.view = 0;
    un.mv = 0;
    return 0;
}
/* The playing row lit, near the top: what plays next below it, and what played a scroll up. */
static void un_lead(void) {
    if (!un.n) return;
    ringnav_select(un.view, (int)un.cur, (int)un.n);
    int top = (int)un.cur * page_h(64), most = I(un.view, VIEW_CONTENT_H) - I(un.view, W_H);
    scroll_view_set_offset(un.view, 0, top > most ? most < 0 ? 0 : most : top);
}
void up_next(int (*keyup)(void *, void *)) {
    if (!page_free(un.page, un_closed) || !(un.page = page_open("upnext_page", un_closed, keyup))) return;
    un_fill(-1);
    un_lead();
}
/* ringnav_paint, after the row's own paint: the playing row's three bars at its right, a moving row's arrows. */
void upnext_paint(void *w, void *canvas) {
    if (!w || !un.page || !P(canvas, CANVAS_LCD)) return;
    int lit = row_selected(w);
    if (un.mv && un.mv_at < un.n && w == un.item[un.mv_at])
        neo_icon(w, canvas, "i_move_24", 330 - row_x(w, canvas), 16, neo_on());
    else if (w == un.now)
        neo_bars_in(canvas, 322 - row_x(w, canvas), 38, lit ? neo_on() : neo_at());
}
int un_moving(void *view) { return un.mv && view && view == un.view; }
/* A row is picked up on the page top: a hold of Center or Play/Pause does nothing. */
int un_carries(void *top) { return un.mv && top && top == un.page; }
/* A Play/Pause hold on a row (un_hold, deferred out of its dispatch): the row's track plays next
 * (playback_move) and the rows are taken again, the selection on it after the playing one. A queue
 * changed under the page takes the rows again and says "Queue Changed"; a page gone or a row out of
 * range does nothing. Only under advanced play, which has the Play Next list; and never the
 * playing track's row. */
static int un_move(const void *unused) {
    unsigned row = un.row;
    void *q = P(mcl_pdeqplaylist, 0);
    if (!un.page || row == un.cur || row >= un.n || !q) return 0;
    int stale = queue_hash(q) != un.hash || playback_move(un.idx[row]) < 0;
    un_fill(-1);
    un_show(un.cur + 1);
    if (stale) toast("Queue Changed");
    return 0;
}
/* The queue index of Up Next's selected row, -1 when top isn't its page or it's the playing
 * track's. */
int un_index(void *top) {
    int row = top && top == un.page && !un.mv ? widget_get_prop_int(un.view, SEL, -1) : -1;
    return row >= 0 && (unsigned)row < un.n && (unsigned)row != un.cur ? (int)un.idx[row] : -1;
}
/* Any row's queue index, the playing track's too, and its row; -1 when top isn't Up Next. */
int un_at(void *top, unsigned *row) {
    int r = top && top == un.page && !un.mv ? widget_get_prop_int(un.view, SEL, -1) : -1;
    if (r < 0 || (unsigned)r >= un.n) return -1;
    *row = (unsigned)r;
    return (int)un.idx[r];
}
int un_page_on(void *win) { return win && win == un.page; }
/* The playing track's row. */
int un_now(void) { return (int)un.cur; }
/* The rows taken again, the one at sel lit (Remove, Play Next from its menu). */
void un_refresh(int sel) {
    if (!un.page) return;
    un_fill(-1);
    un_show(sel < 0 ? un.cur : (unsigned)sel);
}
/* The row showing queue index at, the selected one if it does; un.n when none. */
static unsigned un_row_of(unsigned at) {
    int sel = un.view ? widget_get_prop_int(un.view, SEL, -1) : -1;
    if (sel >= 0 && (unsigned)sel < un.n && un.idx[sel] == at) return (unsigned)sel;
    for (unsigned r = 0; r < un.n; ++r)
        if (un.idx[r] == at) return r;
    return un.n;
}
/* Each UI pass (navigation.c cover_poll). Q2 Core 1.3.2 (back from the lock screen the list
 * still marked the song before): the page follows the playing track. When the queue's position is
 * no longer the marked row's, the rows are taken again; the selection stays on its track, or on
 * the playing row if it was there. Not while a row is being moved. Then the pictures: the rows near
 * the selection or in view ask song_thumb.c for theirs, and take them as the worker finishes. */
static int un_mv_old(void), un_mv_apply(int drop);
void un_poll(void) {
    static unsigned made, seen; /* seen 0: nothing asked yet */
    void *q = P(mcl_pdeqplaylist, 0), *top;
    if (un.page && un.mv && un_mv_old()) un_mv_apply(0); /* the next song began under a held row */
    if (!un.page || un.mv || !q || !g_backlight_status) return;
    top = window_manager_get_top_window(window_manager());
    if (top != un.page && !(neo_message_up() && page_of(top) == un.page)) return;
    /* Q2 Core 1.9.0: Start Mix from this page left the queue before it on show until the page was opened again. A
     * queue changed under the page is taken again: a new one, or one whose end was cut off, from the playing song on;
     * one with songs put in keeps its place. While a mix is being made, that is said. */
    if (un.loads != playback_loads || un.edits != playback_edits) {
        int was = un.n ? widget_get_prop_int(un.view, SEL, -1) : -1, fresh;
        unsigned at = was >= 0 && (unsigned)was < un.n ? un.idx[was] : ~0u;
        fresh = !un.n || at == ~0u || un.loads != playback_loads || (un.edits ^ playback_edits) >> 16;
        un_fill(-1);
        seen = 0;
        if (fresh)
            un_lead();
        else {
            unsigned row = un_row_of(at);
            un_show(row < un.n ? row : un.cur);
        }
    } else if (mix_planning() && !neo_message_up())
        toast("Refreshing\xe2\x80\xa6");
    if (!un.n) return;
    int sel = widget_get_prop_int(un.view, SEL, -1);
    if (un.cur < un.n && un.idx[un.cur] != (unsigned)*(volatile int *)MCL_POS) {
        unsigned at = sel >= 0 && (unsigned)sel < un.n ? un.idx[sel] : ~0u;
        int on_now = sel < 0 || sel == (int)un.cur;
        un_fill(-1);
        if (!un.n) return;
        unsigned row = on_now ? un.cur : un_row_of(at);
        un_show(row < un.n ? row : un.cur);
        sel = widget_get_prop_int(un.view, SEL, -1);
        seen = 0;
    }
    int y = widget_get_prop_int(un.view, "yoffset", 0);
    unsigned now = song_thumb_made(), where = (unsigned)(y * 31 + sel + 2) | 0x80000000u;
    if (where == seen && now == made) return;
    seen = where, made = now;
    for (unsigned i = 0; i < un.n; ++i) {
        void *item = un.item[i], *img = (void *)0;
        int iy = I(item, W_Y), near = sel >= 0 && (int)i >= sel - 7 && (int)i <= sel + 7;
        if (!near && (iy + 64 < y || iy > y + 320)) continue;
        for (unsigned k = 0, m = widget_count_children(item); k < m && !img; ++k)
            if (!tk_strcmp(widget_get_type(widget_get_child(item, k)), "image"))
                img = widget_get_child(item, k);
        if (!img || widget_get_prop_int(img, "_own", 0) || un.idx[i] >= deque_size(q)) continue;
        rc_image(img, deque_at(q, un.idx[i]), 0, 1);
    }
}
/* Q2 Core 1.4.5 (Search's pictures came late): another list's rows (Search's), made with
 * row_cover_quiet on, ask for their pictures only while on show or within 7 of the selection, as
 * Up Next's do, and take them as the worker finishes. recs[i] a row's song, 0 none; seen and made
 * the caller's. The rows on show are asked for last, so the worker makes them first. */
void rows_thumbs(void *view, void *const *items, void *const *recs, unsigned n, unsigned *seen,
                 unsigned *made) {
    int sel = widget_get_prop_int(view, SEL, -1), y = widget_get_prop_int(view, "yoffset", 0);
    unsigned now = song_thumb_made(),
             where = ((unsigned)(y * 31 + sel + 2) ^ (unsigned)(unsigned long)items[0] ^ n) | 1u;
    if (where == *seen && now == *made) return;
    *seen = where, *made = now;
    for (int pass = 0; pass < 2; ++pass) /* near the selection, then on show (asked newest) */
        for (unsigned i = 0; i < n; ++i) {
            void *item = items[i], *img = (void *)0;
            if (!item || !recs[i]) continue;
            int iy = I(item, W_Y), shown = iy + 64 >= y && iy <= y + 320,
                near = sel >= 0 && (int)i >= sel - 7 && (int)i <= sel + 7;
            if (pass ? !shown : !near || shown) continue;
            for (unsigned k = 0, m = widget_count_children(item); k < m && !img; ++k) {
                void *c = widget_get_child(item, k);
                if (widget_get_prop_int(c, "_rc", 0)) img = c;
            }
            if (!img || widget_get_prop_int(img, "_own", 0)) continue;
            rc_image(img, recs[i], 0, 1);
        }
}

/* Play Next on an ordered queue's row: it goes right after the playing track. */
int un_play_next(unsigned at) {
    unsigned from = un_row_of(at);
    if (!un.page || from >= un.n || from == un.cur) return 0;
    return playback_move_row(from, from < un.cur ? un.cur : un.cur + 1, UP_NEXT_ROWS);
}
/* Move (since 1.2.8 any row): the track at queue index at is picked up on its row,
 * indented; each wheel tick takes it a row up or down (un_move_key), the list following it, and
 * Centre or Return puts it down. Q2 Core 1.9.4: the rows are the queue's songs once (playback_rows), so
 * it stops at the first and at the last. While it is carried only the rows on show change places: it
 * glides with the block and the others slide out of its way (rowpics.c), and the queue is changed once,
 * as it is put down. Until then every row the page made was made anew after each step. */
#define UN_TAU 60.0f /* ms, glide.c's */
int un_slide(void *row) {
    unsigned now = (unsigned)time_now_ms();
    for (int i = 0; i < UN_SLIDES; ++i) {
        if (un.slide[i].item != row) continue;
        float dt = (float)(now - un.slide[i].at);
        un.slide[i].off *= UN_TAU / (UN_TAU + (dt < 48 ? dt : 48));
        un.slide[i].at = now;
        float off = un.slide[i].off;
        if (off > -.5f && off < .5f) un.slide[i].item = (void *)0;
        return (int)(off + (off < 0 ? -.5f : .5f));
    }
    return 0;
}
int un_sliding(void);
int un_sliding(void) { /* ... in sight: the others are not painted, and time out */
    unsigned now = (unsigned)time_now_ms();
    for (int i = 0; un.mv && i < UN_SLIDES; ++i)
        if (un.slide[i].item && now - un.slide[i].at < 100) return 1;
    return 0;
}
/* The row from the list's child at place p. */
static unsigned un_child(unsigned p) {
    return p == un.mv_row                       ? un.mv_at
           : p >= un.mv_at && p < un.mv_row ? p + 1
           : p > un.mv_row && p <= un.mv_at ? p - 1
                                            : p;
}
/* The two rows change places in their list too (Q2 Core 1.9.8). Stock paints a list's rows in the list's order and stops
 * at the first one below what it paints, so a row carried a screen up from where it was taken was never reached: its
 * plate stayed empty, and rows near it went missing. */
static void un_swap(void *a, void *b) {
    void *list = P(a, W_PARENT), *kids = list ? P(list, W_CHILDREN) : (void *)0;
    void **at = kids ? P(kids, DARRAY_ELMS) : (void *)0;
    int n = at ? (int)widget_count_children(list) : 0, i = 0, j = 0;
    while (i < n && at[i] != a) ++i;
    while (j < n && at[j] != b) ++j;
    if (i < n && j < n) at[i] = b, at[j] = a;
}
/* The carried row goes to place `to`, next to its own; the one there takes its place. */
static void un_step(unsigned to) {
    void *mine = un.item[un.mv_at], *other = un.item[un_child(to)];
    int from = I(other, W_Y), goal = I(mine, W_Y), k = 0;
    int off = from + un_slide(other) - goal;
    I(other, W_Y) = goal, I(mine, W_Y) = from; /* only their places: their pictures hold */
    un_swap(mine, other);
    un.mv_row = to;
    for (int i = 0; i < UN_SLIDES; ++i) {
        if (un.slide[i].item == other) {
            k = i;
            break;
        }
        if (!un.slide[i].item || (un.slide[k].item && un.slide[i].at < un.slide[k].at)) k = i;
    }
    un.slide[k].item = other, un.slide[k].off = (float)off, un.slide[k].at = (unsigned)time_now_ms();
}
static unsigned un_key(void *q, unsigned at) {
    const char *path = at < deque_size(q) ? P(deque_at(q, at), REC_PATH) : (const char *)0;
    return path ? fnv(FNV_SEED, (const unsigned char *)path) : 0;
}
int up_next_move(unsigned at) {
    void *q = P(mcl_pdeqplaylist, 0);
    unsigned r = un.page && q ? un_row_of(at) : un.n;
    if (!un.page || r >= un.n) return 0;
    un.mv = 1;
    un.mv_row = un.mv_at = r;
    un.mv_key = un_key(q, at);
    un_fill(-1);
    un_show(r);
    return 1;
}
/* The rows no longer the ones on show: another song plays (its row is the playing one, and a new pass
 * is another order), or songs went in (Start Mix's next ones). */
static int un_mv_old(void) {
    return un.cur >= un.n || un.idx[un.cur] != (unsigned)*(volatile int *)MCL_POS ||
           un.edits != playback_edits || un.loads != playback_loads;
}
/* The picked up track found again in such rows, as many rows from its place as it was taken, and shown
 * there if none; 0 when the queue is another, or the track is not in it. */
static int un_mv_follow(void *q) {
    if (!q || un.mv_at >= un.n) return 0;
    unsigned at = un.idx[un.mv_at], hash = queue_hash(q), r = 0;
    int by = (int)un.mv_row - (int)un.mv_at,
        added = un.loads == playback_loads && un.edits != playback_edits && !((un.edits ^ playback_edits) >> 16);
    if (hash != un.hash && (!added || un_key(q, at) != un.mv_key)) return 0;
    if (!un_mv_old()) return 1;
    un.n = playback_rows(un.idx, UP_NEXT_ROWS, &un.cur);
    while (r < un.n && un.idx[r] != at) ++r;
    if (r >= un.n) return 0;
    int to = (int)r + by;
    un.mv_at = r;
    un.mv_row = to < 0 ? 0 : to >= (int)un.n ? un.n - 1 : (unsigned)to;
    if (un.mv_row == r) un_fill(-1), un_show(r);
    return 1;
}
/* drop: it is put down with it. 1: done, the rows new */
static int un_mv_apply(int drop) {
    void *q = P(mcl_pdeqplaylist, 0);
    if (!un.page || !un.mv) return 0;
    int found = un_mv_follow(q);
    if (found && un.mv_row == un.mv_at) return 0;
    /* where the track will be: an ordered queue's rows are its own, from the first row's index on;
     * advanced play keeps every index */
    unsigned at = !found ? 0 : playback_advanced() ? un.idx[un.mv_at] : un.idx[0] + un.mv_row;
    if (!found || !playback_move_row(un.mv_at, un.mv_row, UP_NEXT_ROWS)) {
        un.mv = 0;
        un_refresh((int)un.mv_at);
        toast("Queue Changed");
        return 0;
    }
    unsigned want = un.mv_row;
    un.mv = !drop;
    un_fill(-1);
    /* the rows after a move start elsewhere when what played is longer than shown: find it */
    unsigned best = un.n;
    for (unsigned r = 0; r < un.n; ++r)
        if (un.idx[r] == at &&
            (best == un.n || (r > want ? r - want : want - r) < (best > want ? best - want : want - best)))
            best = r;
    if (best < un.n && best != want) {
        un.mv_row = best;
        if (!drop) un_fill(-1);
    }
    un.mv_at = un.mv_row;
    un_show(un.mv_row);
    return 1;
}
/* ringnav's keys while a row is picked up; 1 when taken. */
int un_move_key(void *top, unsigned key) {
    if (!un.mv) return 0;
    if (!un.page || top != un.page) return 0;
    if (key == KEY_NEXT || key == KEY_PREV) {
        int to = (int)un.mv_row + (key == KEY_NEXT ? 1 : -1);
        if (to >= 0 && to < (int)un.n) {
            un_step((unsigned)to);
            ringnav_carry(un.view, (int)un.mv_row);
        }
        return 1;
    }
    if (key == KEY_CENTER || key == KEY_RETURN) {
        neo_glide_end();
        if (!un_mv_apply(1) && un.mv) un.mv = 0, un_refresh((int)un.mv_row); /* else "Queue Changed", the rows taken again there */
        return 1;
    }
    return 0;
}
int un_hold(void *top) {
    if (un_carries(top)) return 1;
    int row = top && top == un.page ? widget_get_prop_int(un.view, SEL, -1) : -1;
    if (row < 0 || (unsigned)row == un.cur || !playback_advanced() ||
        !timer_add(un_move, (void *)0, 0))
        return 0;
    un.row = (unsigned)row;
    return 1;
}
