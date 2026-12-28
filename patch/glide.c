/* The wheel's lit block and its list on their way from one row to the next (Q2 Core 1.9.3), as Era's and Genres' names
 * go (neo_pages.c wheel_glide): most of the distance at once, then slower. The row the wheel is on changes at the tick
 * itself, so Center, the click and a fast turn never wait for the drawing.
 *
 * Q2 Core 1.9.4: the block and the list set off in the same frame and at the same pace, so in a long turn the block stands
 * still on the screen while the rows pass under it (the list was a frame ahead, and the block jumped with every tick). A
 * fast turn runs on behind the wheel by up to GLIDE_FAR, instead of leaping to within a row of it. The rows themselves are
 * laid down as pictures (rowpics.c). */
#include "navigation.h"
#include "neo.h"

void rowpics_quiet(int on), rowpics_list(void *w); /* rowpics.c */
int rowpics_apart(void *w);
int un_sliding(void);                              /* upnext.c: rows still make room */

#define GLIDE_TAU 60.0f /* ms: 63% of the way */
#define GLIDE_THERE .5f /* px */
#define GLIDE_STEP 48.0f /* ms a frame counts for at most: after a slow one it goes on from there, it does not leap */
#define GLIDE_FAR 200   /* px behind at most, or a row where that is more */
#define GLIDE_REST 400  /* ms after the last step the page counts as at rest */
#define GLIDE_SHADE 8   /* px the block's shadow is soft at most, in every colour (neo.c look_of) */
#define GLIDE_HOME 202  /* Split Home: the list's side, short of the pane by more than a paint's 4 px of slack; the block
                           and its shadow end at 199 */
static struct {
    void *w, *win;    /* the wheel's surface and its window */
    int kind, id;     /* menu_t's; the row the last tick chose */
    int scrolls, goal, put; /* the list is on its way to goal; put: the offset it was last given */
    float top;        /* ... and is here */
    int row;          /* px a row takes */
    int drawn, wheel, due; /* the block was drawn; a tick moved it since it last stood still; not painted since */
    float x, y, wide, high, to_x, to_y, to_w, to_h; /* its left edge on the surface, its middle in the list, its size */
    float mid;        /* the middle, in the list, of the row to_y belongs to */
    unsigned timer, last, ticked, rest, asked;
    rect_t seen, next; /* the block as last painted and as the last step has it, in whole px on the surface */
    int whole;         /* it was painted where no step had put it: the next one draws the list whole */
} gl __attribute__((section(".scratch")));

static float off_by(float d) { return d < 0 ? -d : d; }
/* The list's repaint for a step: its rows are what they were, only elsewhere. */
void neo_glide_show(void *w) {
    rowpics_quiet(1);
    widget_invalidate_force(w, (void *)0);
    rowpics_quiet(0);
}
static int glide_gone(void *ctx, void *event) {
    (void)event;
    if (ctx == gl.w) {
        stop_timer(&gl.timer);
        stop_timer(&gl.rest);
        gl.w = gl.win = (void *)0, gl.scrolls = gl.drawn = gl.wheel = 0;
    }
    return 0;
}
static void glide_on(void *w, int kind) {
    if (gl.w == w) return;
    neo_glide_end();
    stop_timer(&gl.rest);
    gl.w = w, gl.win = window_of(w), gl.kind = kind;
    gl.scrolls = gl.drawn = gl.wheel = 0, gl.ticked = 0;
    rowpics_list(w);
    if (widget_get_prop_int(w, "_glides", 0)) return;
    widget_set_prop_int(w, "_glides", 1);
    widget_on(w, EVT_DESTROY, glide_gone, w);
}
/* The last step was GLIDE_REST ago: once more, painted by stock. */
static int glide_rest(const void *info) {
    (void)info;
    gl.rest = 0;
    if (gl.w && gl.win == window_manager_get_top_window(window_manager())) neo_glide_show(gl.w);
    return 0;
}
/* A table to offset top, as stock's table_client_set_yoffset (0x5e0e90) but for the rows: that one fills its whole pool
 * again at every pixel, 15 rows with a JPEG each, most of what a step of a long list cost. Here a row that holds its
 * entry keeps it: the pool's order turns with the list, and only what comes in is filled, as stock does it (0x5e0b5c).
 * 0: not a pool this knows, stock's own way. */
#define POOL 48
int ringnav_table_load(void *ctx, unsigned index, void *row); /* navigation.c */
static int pool_to(void *w, int top) {
    int high = I(w, ROW_HEIGHT), rows = I(w, TABLE_ROWS), n = (int)widget_count_children(w), was = I(w, TABLE_FIRST);
    void **at = P(w, W_CHILDREN) ? P(P(w, W_CHILDREN), DARRAY_ELMS) : (void *)0, *old[POOL];
    if (high <= 0 || rows <= 0 || n < 1 || !at || !P(w, TABLE_LOAD_DATA) || top < 0) return 0;
    int see = (I(w, W_H) + high - 1) / high, have = 3 * see < n ? 3 * see : n, first = top / high - see;
    if (first < 0) first = 0;
    if (have < 1 || have > POOL || I(at[0], ROW_INDEX) != was) return 0; /* not filled yet */
    int turn = first - was;
    if (turn && turn < have && -turn < have) {
        memcpy(old, at, (unsigned)have * sizeof *old);
        for (int k = 0; k < have; ++k) at[k] = old[(k + turn + have) % have];
    }
    I(w, TABLE_FIRST) = first;
    for (int k = 0; k < have; ++k) {
        void *row = at[k];
        int i = first + k;
        if (i < rows && I(row, ROW_INDEX) != i) {
            char e[0x40];
            I(row, W_Y) = i * high;
            table_row_set_index(row, i);
            widget_set_enable(row, 1);
            widget_set_visible(row, 1, 0);
            widget_dispatch_recursive(row, event_init(e, EVT_ROW_RESET, row));
            ringnav_table_load(P(w, TABLE_LOAD_DATA - 4), (unsigned)i, row);
        } else if (i >= rows && I(row, ROW_INDEX) != -100) {
            table_row_set_index(row, -100);
            widget_set_visible(row, 0, 0);
            widget_set_enable(row, 0);
        }
    }
    I(w, TABLE_TOP) = top;
    widget_dispatch_simple_event(w, EVT_SCROLL);
    return 1;
}
/* The list's own offset: stock's setters, as navigation.c's wheel_offset. The covers in sight are asked for (scroll
 * end) a few times a second on the way and where it stops: stock reads the free memory at each. */
#define ASK_MS 250
static void glide_put(int top, int end) {
    rowpics_quiet(1);
    if (gl.kind == 2) {
        if (!pool_to(gl.w, top)) table_client_set_yoffset(gl.w, top);
    } else {
        scroll_view_set_offset(gl.w, I(gl.w, SCROLL_X), top);
        int (*on_scroll)(void *, int, int) = P(gl.w, VIEW_ON_SCROLL);
        if (on_scroll) on_scroll(gl.w, I(gl.w, SCROLL_X), I(gl.w, SCROLL_Y));
        widget_dispatch_simple_event(gl.w, EVT_SCROLL);
    }
    unsigned now = (unsigned)time_now_ms();
    if (end || now - gl.asked > ASK_MS) gl.asked = now, widget_dispatch_simple_event(gl.w, EVT_SCROLL_END);
    gl.put = top;
    rowpics_quiet(0);
}
static int glide_at(void) { return gl.kind == 2 ? I(gl.w, TABLE_TOP) : gl.kind == 1 ? I(gl.w, SCROLL_Y) : 0; }
/* The block as it is painted now, in whole px: against the list's own place to the fraction, or it would tremble as the
 * rows pass under it. */
static rect_t glide_box(void) {
    float top = gl.scrolls ? gl.top : (float)glide_at();
    rect_t r = { (int)(gl.x + .5f), (int)(gl.y - gl.high / 2 - top + 1000.5f) - 1000, (int)(gl.wide + .5f), (int)(gl.high + .5f) };
    return r;
}
static int same_box(const rect_t *a, const rect_t *b) { return a->x == b->x && a->y == b->y && a->w == b->w && a->h == b->h; }
/* What the block's step changes of rows that are pictures: the rows it was on and is on, each whole (its picture is laid
 * down whole), and its shadow. Their lines on the surface; 0 where that is not known. */
static int glide_rows(int *y0, int *y1) {
    if (!gl.drawn || gl.whole || st.letter_timer || note_up() || un_sliding() || !rowpics_apart(gl.w)) return 0;
    int at = glide_at(), a = gl.seen.y < gl.next.y ? gl.seen.y : gl.next.y, b = gl.seen.y + gl.seen.h, c = gl.next.y + gl.next.h;
    if (c > b) b = c;
    *y0 = a - GLIDE_SHADE, *y1 = b + GLIDE_SHADE;
    for (int i = 0, n = (int)widget_count_children(gl.w); i < n; ++i) {
        void *row = widget_get_child(gl.w, (unsigned)i);
        int y = I(row, W_Y) - at, end = y + I(row, W_H);
        if (!(*(unsigned short *)((char *)row + 0x24) & 4) || y >= b || end <= a) continue;
        if (y < *y0) *y0 = y;
        if (end > *y1) *y1 = end;
    }
    if (*y0 < 0) *y0 = 0;
    if (*y1 > I(gl.w, W_H)) *y1 = I(gl.w, W_H);
    return *y1 > *y0;
}
/* What a step changes: everything when the list moves (moved), else the rows round the block. */
static void glide_draw(float was, float was_x, float was_w, int moved) {
    int top = 0, end = 0, rows = !moved && glide_rows(&top, &end);
    if (!rows && (moved || gl.scrolls || !gl.drawn || gl.whole)) {
        gl.whole = 0;
        neo_glide_show(gl.w);
        if (moved || gl.scrolls || !gl.drawn) return; /* else the strip too: Play All, over the list, may just have lost the light */
    }
    int x = 0, y = 0, at = glide_at();
    for (void *p = gl.w; p && p != gl.win; p = P(p, W_PARENT)) x += I(p, W_X), y += I(p, W_Y);
    float a = was < gl.y ? was : gl.y, b = was < gl.y ? gl.y : was, high = gl.high > gl.to_h ? gl.high : gl.to_h;
    int tile = 2 * gl.to_w < (float)I(gl.w, W_W); /* of a grid */
    if (!tile && (float)gl.row > high) high = (float)gl.row;
    int reach = tile ? (int)(high / 2) + 14 : (int)(high * 1.5f) + 8, y0 = y - at + (int)a - reach, y1 = y - at + (int)b + reach;
    rect_t r = { 0, y0, 375, y1 - y0 };
    if (tile) {
        a = was_x < gl.x ? was_x : gl.x, b = was_x + was_w > gl.x + gl.wide ? was_x + was_w : gl.x + gl.wide;
        r.x = x + (int)a - 14, r.w = (int)(b - a) + 28;
    }
    if (rows) r.y = y + top, r.h = end - top;
    if (!ipod_home() && home_menu(gl.win) && !push_slid(gl.w) && !note_up()) r.w = GLIDE_HOME; /* not the pane beside it */
    rowpics_quiet(1);
    widget_invalidate_force(gl.win, &r);
    rowpics_quiet(0);
}
static int glide_tick(const void *info) {
    (void)info;
    unsigned now = (unsigned)time_now_ms();
    float dt = (float)(now - gl.last), k = (dt < GLIDE_STEP ? dt : GLIDE_STEP) / ((dt < GLIDE_STEP ? dt : GLIDE_STEP) + GLIDE_TAU), was = gl.y, was_x = gl.x, was_w = gl.wide;
    gl.last = now;
    if (!gl.w || !g_backlight_status || pointer_down() || widget_get_prop_int(gl.w, SEL, -1) != gl.id) {
        /* a finger, or another choice: both stay where they are */
        gl.timer = 0, gl.scrolls = gl.wheel = 0;
        if (gl.w) neo_glide_show(gl.w);
        return 0;
    }
    if (gl.win != window_manager_get_top_window(window_manager()) || window_manager_is_animating(window_manager())) {
        gl.timer = 0; /* this one ends here: neo_glide_end would take it off itself */
        neo_glide_end();
        return 0;
    }
    int moved = 0;
    if (gl.scrolls) {
        gl.top += ((float)gl.goal - gl.top) * k;
        int there = off_by((float)gl.goal - gl.top) < GLIDE_THERE, at;
        if (there) gl.top = (float)gl.goal;
        at = (int)(gl.top + .5f);
        if (at != gl.put || there) glide_put(at, there), moved = 1;
        gl.scrolls = !there;
    }
    gl.x += (gl.to_x - gl.x) * k, gl.y += (gl.to_y - gl.y) * k;
    gl.wide += (gl.to_w - gl.wide) * k, gl.high += (gl.to_h - gl.high) * k;
    int there = off_by(gl.to_x - gl.x) < GLIDE_THERE && off_by(gl.to_y - gl.y) < GLIDE_THERE &&
                off_by(gl.to_w - gl.wide) < 1 && off_by(gl.to_h - gl.high) < 1;
    if (there) gl.x = gl.to_x, gl.y = gl.to_y, gl.wide = gl.to_w, gl.high = gl.to_h;
    gl.next = glide_box();
    /* the end of a long way goes slower than a px a step: no picture is made that is the last one again */
    if ((!there || gl.scrolls) && !moved && gl.drawn && !gl.whole && !gl.due && !un_sliding() && same_box(&gl.seen, &gl.next))
        return 8; /* RET_REPEAT */
    glide_draw(was, was_x, was_w, moved);
    if (!there || gl.scrolls || gl.due || un_sliding()) return 8; /* RET_REPEAT; due: a tick of this very pass has its paint to come */
    gl.wheel = 0;
    gl.timer = 0;
    return 0;
}
static int glide_start(void) {
    if (gl.timer) return 1;
    gl.last = (unsigned)time_now_ms();
    gl.timer = timer_add(glide_tick, (void *)0, 16);
    return gl.timer != 0;
}

/* The end at once: a key but the wheel, another page. */
void neo_glide_end(void) {
    if (gl.timer) stop_timer(&gl.timer);
    if (!gl.w || (!gl.scrolls && !gl.wheel)) return;
    if (gl.scrolls) gl.scrolls = 0, gl.top = (float)gl.goal, glide_put(gl.goal, 1);
    gl.x = gl.to_x, gl.y = gl.to_y, gl.wide = gl.to_w, gl.high = gl.to_h, gl.wheel = 0;
    neo_glide_show(gl.w);
}
/* The list w was put somewhere, not by a tick: what was on its way is off. */
void neo_glide_drop(void *w) {
    if (w == gl.w) gl.scrolls = gl.wheel = 0;
}
/* The block is not drawn on w now (a stop outside the list has the light): the next one comes from nowhere. This was the
 * tick's paint too: with due left on, an album's Play All or Search's bar, once lit, had its list painted again at every
 * step until the light went on (up to 1.9.8). */
void neo_glide_lost(void *w) {
    if (w == gl.w) gl.drawn = gl.due = 0, gl.whole = 1;
}
int neo_glide_live(void *w) { return w && w == gl.w && gl.timer != 0; }
int neo_gliding(void) { return gl.timer != 0; }
/* w moves, or did a moment ago and may again. */
int neo_glide_warm(void *w) {
    return w && w == gl.w && (gl.timer || (gl.ticked && (unsigned)time_now_ms() - gl.ticked < GLIDE_REST));
}
/* Where w's list goes; top, where it is, when it stands. */
int neo_glide_top(void *w, int top) { return w == gl.w && gl.scrolls ? gl.goal : top; }

/* A tick chose row id of m, h high with its middle at mid in the list, and the list has to be at `want` for it. 0: no
 * glide, it goes there at once. */
int neo_glide_to(menu_t *m, int id, int mid, int h, int want) {
    if (m->kind != 1 && m->kind != 2) return 0;
    int now = m->kind == 2 ? I(m->w, TABLE_TOP) : I(m->w, SCROLL_Y), far = h > GLIDE_FAR ? h : GLIDE_FAR;
    glide_on(m->w, m->kind);
    if (!gl.scrolls) gl.top = (float)now, gl.put = now;
    gl.id = id, gl.wheel = gl.due = 1, gl.goal = want, gl.row = h;
    gl.ticked = (unsigned)time_now_ms() | 1;
    rearm(&gl.rest, glide_rest, GLIDE_REST + 20);
    gl.scrolls = want != now || gl.top != (float)want;
    /* the block's way too, from here: its paint has it to the pixel */
    if (gl.drawn) gl.to_y += (float)mid - gl.mid, gl.mid = (float)mid;
    float skip = gl.top < (float)(want - far) ? (float)(want - far) - gl.top
                 : gl.top > (float)(want + far) ? (float)(want + far) - gl.top
                                                : 0;
    if (gl.scrolls) gl.top += skip, gl.y += skip; /* both, so the block keeps its place on the screen */
    if (!glide_start()) {
        gl.scrolls = 0;
        return 0;
    }
    int at = (int)(gl.top + .5f);
    if (gl.scrolls && at != now) glide_put(at, 0);
    return 1;
}
/* The block of row id at its paint, box its place on m's surface, mid its row's middle in the list: moved to where it is by
 * now. 1 while on its way. */
static int glide_place(menu_t *m, int id, int mid, rect_t *box) {
    int at = m->kind == 2 ? I(m->w, TABLE_TOP) : m->kind == 1 ? I(m->w, SCROLL_Y) : 0;
    if (m->kind != 1 && m->kind != 2) return 0;
    glide_on(m->w, m->kind);
    float x = (float)box->x, y = (float)(box->y + at) + (float)box->h / 2;
    gl.due = 0;
    if (!gl.drawn || !gl.wheel || id != gl.id) /* a page as it opens, a touch: there at once */
        gl.x = x, gl.y = y, gl.wide = (float)box->w, gl.high = (float)box->h;
    gl.drawn = 1, gl.to_x = x, gl.to_y = y, gl.to_w = (float)box->w, gl.to_h = (float)box->h, gl.mid = (float)mid;
    if (off_by(x - gl.x) < GLIDE_THERE && off_by(y - gl.y) < GLIDE_THERE && off_by(gl.to_w - gl.wide) < 1 &&
        off_by(gl.to_h - gl.high) < 1) {
        if (!gl.scrolls) gl.wheel = 0;
        if (!gl.scrolls) return 0;
    } else if (!glide_start()) {
        gl.x = x, gl.y = y, gl.wide = gl.to_w, gl.high = gl.to_h, gl.wheel = 0;
        return 0;
    }
    *box = glide_box();
    return 1;
}
int neo_glide_box(menu_t *m, int id, int mid, rect_t *box) {
    int on = glide_place(m, id, mid, box);
    if (m->w != gl.w) return on;
    gl.seen = *box;
    if (!same_box(&gl.seen, &gl.next)) gl.whole = 1;
    return on;
}
