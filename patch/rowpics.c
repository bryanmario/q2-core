/* A list's rows as pictures while the list or its lit block is on the way (Q2 Core 1.9.4). Stock paints every row in sight
 * from nothing each frame: its words measured and set, its cover drawn, a style looked up for each piece. That is most of
 * a frame's time, so a long list went in steps. Here each row is painted once, over nothing, and kept; a frame then lays
 * the kept ones down where they are by now.
 *
 * A row has two pictures, one in the page's ink and one as it is on the lit block. Between rows the block covers part of
 * each: the row shows that much of its lit picture, so its words change colour with it instead of at once.
 *
 * A picture is dropped as soon as anything in its row asks for a repaint (ringnav_invalidate), or the whole list does. At
 * rest stock paints, and the next pictures are made then, one a pass. */
#include "navigation.h"
#include "neo.h"

#define PICS 18       /* the rows in sight, the lit ones, a few that just left */
#define PIC_W 375
#define PIC_H 120     /* the highest row kept */
#define UNITS 14      /* a list's rows in sight, at most */
#define STOPS 3       /* the wheel's stops in one row (the Library's first has two) */
#define PEN_Y 100     /* where on the pen a row is painted */
#define WARM_MS 24    /* between two pictures made at rest */

const unsigned *offline_pixels(void *c); /* coverflow.c */
int neo_glide_warm(void *w);             /* glide.c */
int un_slide(void *row);                 /* upnext.c: px a row still has to go to its new place */

typedef struct {
    void *row, *lit;     /* the list's child; the stop lit in it, 0 none */
    int id, h, room;     /* a table's row number; its height; what px has room for */
    unsigned look, used; /* the page's colours; when it was last wanted */
    unsigned *px;        /* PIC_W a row, its colour by its own cover, and above that what the page behind keeps, 255 all;
                            then a word a row: the first and the last column with something in it */
} pic_t;
typedef struct {
    void *row, *stop[STOPS];
    int id, y, h, n, x0[STOPS], cover[STOPS]; /* on the surface; each stop's left edge; of 256 under the block */
    int across;                               /* the Library's first: the block goes along it, cover is of its height */
} unit_t;
static struct {
    void *list, *win, *pen; /* the list the pictures are of; its window; the canvas they are painted on */
    pic_t pic[PICS];
    unsigned uses, timer;
    int making, quiet;      /* a row is being painted to a picture; the list moves, its rows do not change */
    int hidden;             /* rows stock is to leave out in this paint */
    void *out[UNITS];
    void *stop;             /* ... the stop lit in it */
    int kind;               /* the list's, menu_t's */
    rect_t box;             /* the lit block on list, w 0: none */
    int white, red, home, ok, lift, painted; /* lift: Up Next's Move, the lit row is out of the list */
    int unfit;              /* a list this cannot do: stock paints it moving too */
} rp __attribute__((section(".scratch")));

int rowpics_making(void) { return rp.making; }
/* ... with this stop lit in it, 0 none. */
void *rowpics_lit(void) { return rp.stop; }
void rowpics_quiet(int on) { rp.quiet += on ? 1 : -1; }

static void forget(void) {
    for (int i = 0; i < PICS; ++i) rp.pic[i].row = (void *)0;
}
/* win shows its rows afresh (Home comes back, the next song): none of its pictures is trusted. */
void rowpics_drop(void *win) {
    if (rp.list && rp.win == win) forget();
}
static void let_go(void) {
    stop_timer(&rp.timer);
    for (int i = 0; i < PICS; ++i) free(rp.pic[i].px);
    if (rp.pen) canvas_offline_destroy(rp.pen);
    memset(&rp, 0, sizeof rp);
}
static int list_gone(void *ctx, void *event) {
    (void)event;
    if (ctx == rp.list) let_go();
    return 0;
}

/* Before stock's own widget_invalidate: whose picture is out of date? */
int ringnav_invalidate(void *w, void *r) {
    static int in; /* it goes on to each parent */
    if (!in && rp.list && !rp.making && w) {
        void *p = w, *row = (void *)0;
        int k = 0;
        for (; p && p != rp.list && k < 8; ++k) row = p, p = P(p, W_PARENT);
        if (p == rp.list && row) {
            if (row != w || !rp.quiet) /* a row only moved keeps its picture */
                for (int i = 0; i < PICS; ++i)
                    if (rp.pic[i].row == row) rp.pic[i].row = (void *)0;
        } else if ((p == rp.list || w == rp.win) && !rp.quiet)
            forget();
    }
    ++in;
    int result = stock_invalidate_trampoline(w, r);
    --in;
    return result;
}

static unsigned look_now(void) {
    return (unsigned)accent() | (unsigned)ipod_light() << 8 | (unsigned)rp.white << 9 | (unsigned)rp.home << 10 | 1u << 11;
}
static pic_t *kept(void *row, void *lit, int id, int h) {
    unsigned look = look_now();
    for (int i = 0; i < PICS; ++i) {
        pic_t *p = &rp.pic[i];
        if (p->row == row && p->lit == lit && p->id == id && p->h == h && p->look == look) {
            p->used = ++rp.uses;
            return p;
        }
    }
    return (void *)0;
}
static int screen_x(void *w) {
    int x = 0;
    for (void *wm = window_manager(); w && w != wm; w = P(w, W_PARENT)) x += I(w, W_X);
    return x;
}
/* row of w painted over nothing, stop lit in it if any. Stock's painting keeps count of how much covers a pixel, so one
 * pass is enough. */
static pic_t *made(void *w, void *row, void *lit, int id, int h) {
    pic_t *p = kept(row, lit, id, h);
    if (p) return p;
    if (h <= 0 || h > PIC_H) return (void *)0;
    if (!rp.pen && !(rp.pen = canvas_offline_create(PIC_W, 320, LCD_BGRA8888))) return (void *)0;
    unsigned *fb = (unsigned *)(unsigned long)offline_pixels(rp.pen);
    if (!fb) return (void *)0;
    p = &rp.pic[0];
    for (int i = 0; i < PICS; ++i) {
        pic_t *q = &rp.pic[i];
        if (!q->row != !p->row ? !q->row : q->used < p->used) p = q;
    }
    if (p->room < h) {
        free(p->px);
        p->row = (void *)0;
        p->room = 0;
        if (!(p->px = calloc((unsigned)h * (PIC_W + 1), 4))) return (void *)0;
        p->room = h;
    }
    unsigned *band = fb + PEN_Y * PIC_W, *span = p->px + h * PIC_W;
    void *was_w = st.paint_w, *was_lit = st.sel_accent, *was_sel = st.sel_w;
    rect_t clip = { 0, PEN_Y, PIC_W, h };
    int x = screen_x(w) - (rp.kind == 1 ? I(w, SCROLL_X) : 0), y = PEN_Y - I(row, W_Y);
    rp.making = 1, rp.stop = lit;
    canvas_offline_begin_draw(rp.pen);
    memset(band, 0, (unsigned)h * PIC_W * 4);
    canvas_set_clip_rect(rp.pen, &clip);
    canvas_translate(rp.pen, x, y);
    st.paint_w = w, st.sel_w = w;
    st.sel_accent = lit && rp.home ? P(lit, W_PARENT) : lit;
    neo_lit_red(lit && !rp.white && neo_red_at(lit));
    widget_paint(row, rp.pen);
    rp.painted = 1;
    neo_lit_red(rp.red && !rp.white);
    st.paint_w = was_w, st.sel_w = was_sel, st.sel_accent = was_lit;
    canvas_translate(rp.pen, -x, -y);
    canvas_offline_end_draw(rp.pen);
    rp.making = 0, rp.stop = (void *)0;
    for (int j = 0; j < h; ++j) {
        const unsigned *from = band + j * PIC_W;
        unsigned *to = p->px + j * PIC_W;
        int first = PIC_W, last = -1;
        for (int i = 0; i < PIC_W; ++i) {
            unsigned c = from[i], a = c >> 24;
            if (!a) {
                to[i] = 0xff000000u;
                continue;
            }
            if (first == PIC_W) first = i;
            last = i;
            if (a < 255) {
                unsigned rb = (c & 0xff00ffu) * a, g = (c >> 8 & 255) * a;
                rb = ((rb + 0x800080u + (rb >> 8 & 0xff00ffu)) >> 8) & 0xff00ffu;
                g = (g + 128 + (g >> 8)) >> 8;
                c = rb | g << 8;
            }
            to[i] = (255 - a) << 24 | (c & 0xffffffu);
        }
        span[j] = (unsigned)first << 16 | (unsigned)(last + 1);
    }
    p->row = row, p->lit = lit, p->id = id, p->h = h, p->look = look_now(), p->used = ++rp.uses;
    return p;
}

/* n pixels of a picture over the page at d. */
static void lay(unsigned *d, const unsigned *s, int n) {
    for (; n > 0; --n, ++d, ++s) {
        unsigned c = *s, k = c >> 24, b;
        if (k == 255) continue;
        if (k) {
            b = *d, k += k >> 7;
            c += (((b & 0xff00ffu) * k >> 8) & 0xff00ffu) + (((b & 0xff00u) * k >> 8) & 0xff00u);
        }
        *d = c | 0xff000000u;
    }
}
/* ... of two, m of 256 of the second. */
static void lay_two(unsigned *d, const unsigned *s, const unsigned *t, unsigned m, int n) {
    unsigned l = 256 - m;
    for (; n > 0; --n, ++d, ++s, ++t) {
        unsigned u = *s, v = *t, c, k, b;
        if (u >= 0xff000000u && v >= 0xff000000u) continue;
        c = (((u & 0xff00ffu) * l + (v & 0xff00ffu) * m) >> 8 & 0xff00ffu) |
            (((u >> 8 & 0xff00ffu) * l + (v >> 8 & 0xff00ffu) * m) & 0xff00ff00u);
        k = c >> 24, k += k >> 7, b = *d;
        *d = 0xff000000u | ((c & 0xffffffu) + (((b & 0xff00ffu) * k >> 8) & 0xff00ffu) + (((b & 0xff00u) * k >> 8) & 0xff00u));
    }
}

/* Line `row` of a row's picture from a to b, c of 256 as on the block. */
static void strip(unsigned *d, const pic_t *plain, const pic_t *lit, int c, int row, int a, int b) {
    const pic_t *s = c >= 256 ? lit : plain, *t = c > 0 && c < 256 ? lit : (void *)0;
    if (!s) return;
    unsigned at = s->px[s->h * PIC_W + row], also = t ? t->px[t->h * PIC_W + row] : at;
    int from = (int)(at >> 16 < also >> 16 ? at >> 16 : also >> 16),
        to = (int)((at & 0xffff) > (also & 0xffff) ? at & 0xffff : also & 0xffff);
    if (from < a) from = a;
    if (to > b) to = b;
    if (t)
        lay_two(d + from, s->px + row * PIC_W + from, t->px + row * PIC_W + from, (unsigned)c, to - from);
    else
        lay(d + from, s->px + row * PIC_W + from, to - from);
}

/* The rows in sight, with their stops and how far the block is over each. 0: not a list for this. */
static int units(menu_t *m, unit_t *u) {
    void *w = m->w;
    rp.kind = m->kind;
    int top = m->kind == 2 ? I(w, TABLE_TOP) : I(w, SCROLL_Y), n = 0, count = (int)widget_count_children(w);
    void *up = (void *)0; /* the lifted row: where the block is */
    if (rp.lift && rp.box.w > 0) {
        int sel = widget_get_prop_int(w, SEL, -1);
        for (int i = 0; i < m->n && !up; ++i)
            if (m->id[i] == sel) up = m->at[i];
        while (up && P(up, W_PARENT) != w) up = P(up, W_PARENT);
    }
    for (int i = 0; i < count; ++i) {
        void *row = widget_get_child(w, (unsigned)i);
        int y = row == up ? rp.box.y : I(row, W_Y) - top + (rp.lift ? un_slide(row) : 0), h = I(row, W_H);
        if (!(*(unsigned short *)((char *)row + 0x24) & 4) || h <= 0 || y >= m->height || y + h <= 0) continue;
        if (n == UNITS || h > PIC_H) return -1;
        u[n].row = row, u[n].y = y, u[n].h = h, u[n].n = 0, u[n].across = 0;
        u[n++].id = m->kind == 2 ? I(row, ROW_INDEX) : 0;
    }
    for (int i = 0; i < m->n; ++i) {
        void *e = m->at[i], *a = e;
        int x = 0, y = 0;
        while (a && P(a, W_PARENT) != w) x += I(a, W_X), y += I(a, W_Y), a = P(a, W_PARENT);
        for (int j = 0; a && j < n; ++j) {
            unit_t *v = &u[j];
            if (v->row != a) continue;
            if (v->n == STOPS) return -1;
            if (rp.lift) { /* the block has one row, wherever it is */
                v->x0[v->n] = 0, v->cover[v->n] = a == up ? 256 : 0, v->stop[v->n++] = e;
                continue;
            }
            int ew = I(e, W_W), eh = I(e, W_H), part = 2 * ew < I(w, W_W), head = widget_get_prop_int(e, NEO_HEAD, 0), c = 0;
            int top_row = i < 2 ? library_row_kind(e) : 0;
            if (top_row == 1 || top_row == 2) /* the Library's field and button, as neo_library draws them */
                v->across = part = 1, x = top_row == 1 ? LIB_FIELD_X : LIB_ROUND_X, ew = top_row == 1 ? LIB_FIELD_W : LIB_TOP_H;
            if (!part && !y) eh = v->h;
            y += v->y + head, eh -= head;
            if (rp.box.w > 0) {
                int a0 = y > rp.box.y ? y : rp.box.y, a1 = y + eh < rp.box.y + rp.box.h ? y + eh : rp.box.y + rp.box.h,
                    least = eh < rp.box.h ? eh : rp.box.h;
                c = a1 > a0 && least > 0 ? (a1 - a0) * 256 / least : 0;
                if (part && c) {
                    x += I(a, W_X);
                    a0 = x > rp.box.x ? x : rp.box.x, a1 = x + ew < rp.box.x + rp.box.w ? x + ew : rp.box.x + rp.box.w;
                    c = a1 <= a0 ? 0 : v->across ? c : c * (a1 - a0) / (ew < rp.box.w ? ew : rp.box.w);
                    if (c > 256) c = 256;
                    x -= I(a, W_X);
                }
            }
            v->x0[v->n] = part ? x + I(a, W_X) : 0, v->cover[v->n] = c, v->stop[v->n++] = e;
        }
    }
    return n;
}

/* A picture made at rest: the rows in sight, then the lit row's and its neighbours' lit ones. */
static int warm(const void *info) {
    static menu_t m; /* not g_menu: between a tick and its paint */
    unit_t u[UNITS];
    (void)info;
    void *w = rp.list;
    if (!w || !rp.ok || rp.unfit || !g_backlight_status || rp.win != window_manager_get_top_window(window_manager()) ||
        window_manager_is_animating(window_manager()) || neo_glide_live(w) || !load_rows(&m, w)) {
        rp.timer = 0;
        return 0;
    }
    if (push_slid(w)) return 8; /* on its way in: a picture would keep how far it still had to go */
    int n = units(&m, u), sel = widget_get_prop_int(w, SEL, -1);
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < (k ? u[i].n : 1); ++j) {
                void *lit = k ? u[i].stop[j] : (void *)0;
                int near = !k;
                for (int e = 0; k && e < m.n && !near; ++e) near = m.at[e] == lit && m.id[e] >= sel - 1 && m.id[e] <= sel + 1;
                if (!near || kept(u[i].row, lit, u[i].id, u[i].h)) continue;
                if (made(w, u[i].row, lit, u[i].id, u[i].h)) return 8; /* RET_REPEAT: the next one after a pass */
                rp.timer = 0;
                return 0;
            }
    rp.timer = 0;
    return 0;
}

/* The lit block as paint_selection has it on w: box, or 0 where w shows none. ok: a plain list, whose rows are only words
 * and pictures. */
void rowpics_block(void *w, const rect_t *box, int white, int red, int home, int ok, int lift) {
    if (w != rp.list) return;
    rp.ok = ok, rp.lift = lift, rp.white = white, rp.red = red, rp.home = home;
    if (box)
        rp.box = *box;
    else
        rp.box.w = 0;
}
/* Whether w's rows will be laid down as pictures in this paint. */
int rowpics_will(void *w, void *canvas) {
    void *lcd = P(canvas, CANVAS_LCD);
    return w && w == rp.list && !rp.making && !rp.unfit && lcd && !push_slid(w) && rp.win == window_manager_get_top_window(window_manager()) &&
           I(lcd, LCD_FORMAT) == LCD_BGRA8888 && I(lcd, LCD_W) == PIC_W && ((unsigned char *)canvas)[0xe] == 255 &&
           neo_glide_warm(w);
}
/* w's rows are laid down as pictures while it moves, each in its own place: a step of the block changes the rows it was
 * and is on, and no more (glide.c). */
int rowpics_apart(void *w) {
    return w && w == rp.list && rp.ok && !rp.unfit && !rp.lift && !push_slid(w);
}
/* After the block, before stock comes to the rows: they are laid down and stock is kept from them; else, at rest, stock
 * paints them and their pictures are made after. 1: done. */
int rowpics_paint(void *w, void *canvas) {
    unit_t u[UNITS];
    if (w != rp.list || rp.making || !rp.ok || I(w, W_H) <= 0) return 0;
    if (!rowpics_will(w, canvas)) {
        if (!rp.timer && !rp.unfit && rp.win == window_manager_get_top_window(window_manager())) rp.timer = timer_add(warm, (void *)0, WARM_MS);
        return 0;
    }
    if (g_menu.w != w && !load_rows(&g_menu, w)) return 0; /* paint_selection's, as a rule */
    rp.painted = 0;
    int n = units(&g_menu, u), clip[4], done = n > 0;
    void *lcd = P(canvas, CANVAS_LCD);
    int cx = I(canvas, CANVAS_X), cy = I(canvas, CANVAS_Y);
    struct {
        pic_t *plain, *lit[STOPS];
    } p[UNITS];
    canvas_get_clip_rect(canvas, clip);
    int x0 = clip[0] > cx ? clip[0] : cx, x1 = clip[0] + clip[2] < cx + I(w, W_W) ? clip[0] + clip[2] : cx + I(w, W_W),
        y0 = clip[1] > cy ? clip[1] : cy, y1 = clip[1] + clip[3] < cy + I(w, W_H) ? clip[1] + clip[3] : cy + I(w, W_H);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > PIC_W) x1 = PIC_W;
    if (y1 > 320) y1 = 320;
    memset(p, 0, sizeof p);
    for (int i = 0; i < n && done; ++i) {
        if (cy + u[i].y >= y1 || cy + u[i].y + u[i].h <= y0) continue;
        int whole = u[i].n == 1 && u[i].cover[0] >= 256;
        if (!whole && !(p[i].plain = made(w, u[i].row, (void *)0, u[i].id, u[i].h))) done = 0;
        for (int j = 0; j < u[i].n && done; ++j)
            if (u[i].cover[j] > 0 && !(p[i].lit[j] = made(w, u[i].row, u[i].stop[j], u[i].id, u[i].h))) done = 0;
    }
    st.paint_w = w;
    rp.unfit = !done;
    if (rp.painted) load_rows(&g_menu, w); /* a row's own paint may have loaded another list; before any is hidden */
    if (done) { /* the pictures of one frame are fewer than PICS, so none took another's place */
        unsigned char *fb = P(lcd, LCD_OFFLINE_FB);
        int line = I(lcd, LCD_LINE_LENGTH);
        int up = -1; /* the lifted row: last, on its own plate */
        for (int i = 0; rp.lift && i < n; ++i)
            if (u[i].n && u[i].cover[0]) up = i;
        for (int k = 0; k < n + (up >= 0); ++k) {
            int i = k == n ? up : k;
            if (k == up) continue;
            if (k == n) neo_box(canvas, 30, rp.box.y - 2, 337, rp.box.h + 4, 14, NB_LIFT);
            int top = cy + u[i].y;
            for (int y = top > y0 ? top : y0; y < top + u[i].h && y < y1; ++y) {
                unsigned *d = (unsigned *)(void *)(fb + y * line);
                int row = y - top, j = 0;
                do {
                    int a = u[i].n > 1 && j ? cx + u[i].x0[j] - 3 : x0, b = j + 1 < u[i].n ? cx + u[i].x0[j + 1] - 3 : x1;
                    int c = u[i].n ? u[i].cover[j] : 0;
                    if (a < x0) a = x0;
                    if (b > x1) b = x1;
                    if (u[i].across && c > 0) { /* what the block does not reach is as at rest */
                        int l = cx + rp.box.x, r = l + rp.box.w;
                        l = l < a ? a : l > b ? b : l, r = r < l ? l : r > b ? b : r;
                        strip(d, p[i].plain, p[i].lit[j], 0, row, a, l);
                        strip(d, p[i].plain, p[i].lit[j], 0, row, r, b);
                        a = l, b = r;
                    }
                    strip(d, p[i].plain, p[i].lit[j], c, row, a, b);
                } while (++j < u[i].n);
            }
            rp.out[rp.hidden++] = u[i].row;
            *(unsigned short *)((char *)u[i].row + 0x24) &= (unsigned short)~4;
        }
    }
    return done;
}
/* Stock is through with the rows of w. */
void rowpics_done(void *w) {
    if (!rp.hidden || w != rp.list) return;
    while (rp.hidden) *(unsigned short *)((char *)rp.out[--rp.hidden] + 0x24) |= 4;
}
/* The wheel is on list w. */
void rowpics_list(void *w) {
    if (rp.list == w) return;
    if (rp.list) widget_off_by_func(rp.list, EVT_DESTROY, list_gone, rp.list);
    let_go();
    rp.list = w, rp.win = window_of(w);
    widget_on(w, EVT_DESTROY, list_gone, w);
}
