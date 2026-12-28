/* Neo, Q2 Core's look: the page's soft gradient, the top line (title, time, battery), the lit block, the
 * playing cover with the blur made from it, and Now Playing's words, bar and dots.
 *
 * Its numbers are the design's (375 x 320); a drawing's y here is the screen's less the window's
 * 36 rows. Every colour is final: nothing here is flipped for the light half. Shaded pieces are finished pictures
 * (assets/neo); boxes with a light and a shadow are drawn once and kept, as nothing on a page may cost a frame. */
#include "navigation.h"
#include "dither.h"
#include "neo.h"

#define COVER_NP NEO_NP_SIDE
#define COVER_HOME 128
#define GW 47 /* the blur's grid: 8 px cells over 375 x 320 */
#define GH 40
#define PASSES 14
/* each accent as a word on the page, dark half then light, in theme.xml's order */
#define NEO_ACCENT_WORDS                                                                                       \
    { { 0x6aabff, 0x0b5fd0 }, { 0x7c96e7, 0x14307a }, { 0x9ad9ff, 0x0073b9 }, { 0x00b8a0, 0x007b6b }, \
      { 0x12b255, 0x0b6b32 }, { 0x9bd62f, 0x567818 }, { 0xffcb2e, 0x8a6800 }, { 0xff8b2b, 0xb55200 }, \
      { 0xf36d89, 0xda113b }, { 0xe874a9, 0xce2371 }, { 0xb385f0, 0x8b45e8 }, { 0xe4e7ec, 0x484c54 } }
#define NEO_SKYLINE 2 /* its own edges in the light half */

extern void *opaque_frame(int w, int h, int format); /* coverflow.c */
extern void box_filter(const unsigned char *data, unsigned stride, const unsigned char *o, unsigned w,
                       unsigned h, unsigned *out, int ostride, int aw, int ah, unsigned paper);
extern unsigned now_cover_written(const char *file);

/***************************************************************************************************
 * Colours
 **************************************************************************************************/

unsigned neo_ink(void) { return ipod_light() ? 0xff111214u : 0xfff4f5f7u; }
unsigned neo_ink2(void) { return ipod_light() ? 0xff5f6368u : 0xffa6a9aeu; }

/* CSS's gradient: row j of h is sampled at its middle. */
static unsigned css_row(const stops_t *s, int j, int h) {
    int p = (2 * j + 1) * 12800 / h, k = 0; /* 1/256 % */
    while (k + 2 < s->n && p > s->pos[k + 1] * 256) ++k;
    int lo = s->pos[k] * 256, hi = s->pos[k + 1] * 256;
    p = p < lo ? 0 : p > hi ? hi - lo : p - lo;
    return mix(s->rgb[k], s->rgb[k + 1], p, hi - lo);
}
/* Rows y0 to y1 of a gradient h rows high, over x, w; dy moves them on the canvas. Equal rows go down as one box. */
static void css_rows(void *canvas, const stops_t *s, int h, int x, int w, int y0, int y1, int dy) {
    for (int j = y0; j < y1;) {
        unsigned c = css_row(s, j, h);
        int n = 1;
        while (j + n < y1 && css_row(s, j + n, h) == c) ++n;
        stock_canvas_set_fill_color(canvas, RGBA(c));
        canvas_fill_rect(canvas, x, j + dy, w, n);
        j += n;
    }
}
static const stops_t page_stops[2] = { { 3, { 0, 40, 100 }, { 0x17181c, 0x121316, 0x0d0e10 } },
                                       { 3, { 0, 60, 100 }, { 0xffffff, 0xffffff, 0xf6f7f9 } } },
                     state_stops[2] = { { 2, { 0, 100 }, { 0x30343d, 0x121317 } },
                                        { 2, { 0, 100 }, { 0xf4f6f9, 0xcdd3dd } } },
                     keys_stops[2] = { { 2, { 0, 100 }, { 0x2b2e36, 0x14161a } },
                                       { 2, { 0, 100 }, { 0xedf0f4, 0xcbd1db } } },
                     bare_stops = { 3, { 0, 60, 100 }, { 0x5a667c, 0x2b3240, 0x161a22 } },
                     charge_stops = { 2, { 0, 100 }, { 0x7be08a, 0x1e9e4a } },
                     white_stops = { 2, { 0, 100 }, { 0xffffff, 0xe4e8ee } },
                     played_stops = { 2, { 0, 100 }, { 0xffffff, 0xe6e9ee } };

/***************************************************************************************************
 * Words
 **************************************************************************************************/

static const char *const faces[] = { "neo",       "neo-text",  "neo-num",  "neo-text-num",
                                     "neo-tight", "neo-clock", "neo-huge", "neo-note" };
#define LINE 160 /* the longest line drawn, code points */

static void face_set(void *canvas, const unsigned *s, int n, int px, int face) {
    int have = script_face(face & 1 ? FONT_TEXT : FONT_SEMIBOLD, s, n, &px);
    canvas_set_font(canvas, have ? faces[face] : (const char *)0, (unsigned)px);
}
static int wide(unsigned *to, const char *s) {
    const unsigned char *u = (const unsigned char *)s;
    int n = 0;
    while (u && *u && n < LINE) { /* UTF-8 to code points; a broken byte is itself */
        unsigned c = *u++;
        int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
        if (more) c &= 0x3fu >> more;
        for (; more && (*u & 0xc0) == 0x80; --more) c = c << 6 | (*u++ & 0x3fu);
        to[n++] = c;
    }
    return n;
}
/* n letters of s in x, y, w, h, a line cut with dots where it is too long; the width drawn. */
static int line_n(void *canvas, const unsigned *s, int n, int x, int y, int w, int h, int px, int face,
                  unsigned color, int align) {
    if (n <= 0 || w <= 0) return 0;
    if (n > LINE) n = LINE;
    face_set(canvas, s, n, px, face);
    unsigned cut[LINE + 1];
    float full = canvas_measure_text(canvas, s, (unsigned)n);
    if (full > (float)w + 0.5f) {
        static const unsigned dots = 0x2026;
        float room = (float)w - canvas_measure_text(canvas, &dots, 1);
        while (n > 0 && (full = canvas_measure_text(canvas, s, (unsigned)n)) > room) --n;
        for (int i = 0; i < n; ++i) cut[i] = s[i];
        cut[n++] = dots;
        s = cut;
        full = (float)w;
    }
    unsigned text = (unsigned)I(P(canvas, CANVAS_LCD), LCD_TEXT_COLOR), raw = st.raw_ink;
    int av = I(canvas, CANVAS_ALIGN_V), ah = I(canvas, CANVAS_ALIGN_H);
    /* a line AWTK measures a hair over its box would be cut by it: the box has room past the words */
    rect_t r = { align == WORDS_LEFT ? x : x - 8, y, w + (align == WORDS_CENTRE ? 16 : 8), h };
    st.raw_ink = 1;
    canvas_set_text_color(canvas, (color & 0xff00ff00u) | (color >> 16 & 255) | (color & 255) << 16);
    I(canvas, CANVAS_ALIGN_V) = 1;
    I(canvas, CANVAS_ALIGN_H) = align;
    canvas_draw_text_in_rect(canvas, s, (unsigned)n, &r);
    I(canvas, CANVAS_ALIGN_V) = av;
    I(canvas, CANVAS_ALIGN_H) = ah;
    stock_canvas_set_text_color(canvas, text);
    st.raw_ink = raw;
    return (int)(full + 0.5f);
}
static int line(void *canvas, const char *s, int x, int y, int w, int h, int px, int face, unsigned color,
                int align) {
    unsigned to[LINE];
    return line_n(canvas, to, wide(to, s), x, y, w, h, px, face, color, align);
}
static int label_line(void *canvas, void *label, int x, int y, int w, int h, int px, int face, unsigned color,
                      int align) {
    const unsigned *s = label ? widget_get_text(label) : (const unsigned *)0;
    return s ? line_n(canvas, s, (int)wide_len(s), x, y, w, h, px, face, color, align) : 0;
}
static int label_width(void *canvas, void *label, int px, int face) {
    const unsigned *s = label ? widget_get_text(label) : (const unsigned *)0;
    int n = s ? (int)wide_len(s) : 0;
    if (!n) return 0;
    face_set(canvas, s, n, px, face);
    return (int)(canvas_measure_text(canvas, s, (unsigned)n) + 0.5f);
}

int neo_line(void *canvas, const char *s, int x, int y, int w, int h, int px, int face, unsigned color, int align) {
    return line(canvas, s ? s : "", x, y, w, h, px, face, color, align);
}
int neo_wide_line(void *canvas, const unsigned *s, int x, int y, int w, int h, int px, int face, unsigned color,
                  int align) {
    return s ? line_n(canvas, s, (int)wide_len(s), x, y, w, h, px, face, color, align) : 0;
}
/* Where s's first line of at most w ends, and where its next starts, broken at a space. */
static int broken(void *canvas, const unsigned *s, int n, int w, int px, int face, int *next) {
    int cut = 0;
    face_set(canvas, s, n, px, face);
    *next = n;
    if (canvas_measure_text(canvas, s, (unsigned)n) <= (float)w + 0.5f) return n;
    for (int i = 1; i < n && canvas_measure_text(canvas, s, (unsigned)i) <= (float)w + 0.5f; ++i)
        if (s[i] == ' ') cut = i;
    if (!cut) return n; /* one long word: its line ends in dots */
    *next = cut + 1;
    return cut;
}
int neo_lines(void *canvas, const char *s, int x, int y, int w, int h, int px, int face, unsigned color) {
    unsigned to[LINE];
    int n = wide(to, s ? s : ""), next = 0, first = n ? broken(canvas, to, n, w, px, face, &next) : 0;
    if (!n) return 0;
    line_n(canvas, to, first, x, y, w, h, px, face, color, WORDS_CENTRE);
    if (next >= n) return 1;
    line_n(canvas, to + next, n - next, x, y + h, w, h, px, face, color, WORDS_CENTRE);
    return 2;
}

/* s in lines of at most w, each its own width down to where they are most even, h apart from y, centred on x; a new
 * line starts at a '\n' too. Draws nothing without a colour. The lines, and in *widest their widest. */
static int wrapped(void *canvas, const unsigned *s, int n, int w, int h, int px, int face, int x, int y, unsigned color,
                   int *widest) {
    int lines = 0, most = 0;
    for (int i = 0; i < n && lines < 6; ++lines) {
        int len = 0, next = 0;
        while (i + len < n && s[i + len] != '\n') ++len;
        int cut = broken(canvas, s + i, len, w, px, face, &next);
        int wide_px = cut ? (int)(canvas_measure_text(canvas, s + i, (unsigned)cut) + .99f) : 0;
        if (wide_px > most) most = wide_px;
        if (color && cut) line_n(canvas, s + i, cut, x - w / 2 - 8, y + lines * h, w + 16, h, px, face, color, WORDS_CENTRE);
        i += next >= len ? len + 1 : next;
    }
    if (widest) *widest = most;
    return lines;
}
int neo_block(void *canvas, const char *s, int x, int y, int w, int h, int px, int face, unsigned color, int *widest) {
    unsigned to[LINE];
    int n = wide(to, s ? s : ""), most = 0, lines = wrapped(canvas, to, n, w, h, px, face, x, y, 0, &most);
    if (lines > 1)
        for (int lo = w / 3, hi = w; hi - lo > 1;) { /* the narrowest that takes no line more */
            int mid = (lo + hi) / 2, got = 0;
            if (wrapped(canvas, to, n, mid, h, px, face, x, y, 0, &got) > lines || got > mid)
                lo = mid;
            else
                hi = w = mid;
        }
    if (color || widest) wrapped(canvas, to, n, w, h, px, face, x, y, color, widest);
    return lines;
}

/***************************************************************************************************
 * Rounded boxes
 **************************************************************************************************/

/* How much of the pixel at x, y a box w x h with corners of R covers. */
static float covered_at(float x, float y, float w, float h, float R) {
    int in = 0;
    if (x + 1 <= 0 || y + 1 <= 0 || x >= w || y >= h) return 0;
    if (x >= 0 && y >= 0 && x + 1 <= w && y + 1 <= h && ((x >= R && x + 1 <= w - R) || (y >= R && y + 1 <= h - R)))
        return 1;
    for (int j = 0; j < 8; ++j)
        for (int i = 0; i < 8; ++i) {
            float px = x + ((float)i + .5f) / 8, py = y + ((float)j + .5f) / 8;
            if (px < 0 || py < 0 || px > w || py > h) continue;
            float dx = px < R ? R - px : px > w - R ? px - (w - R) : 0,
                  dy = py < R ? R - py : py > h - R ? py - (h - R) : 0;
            in += dx * dx + dy * dy <= R * R;
        }
    return (float)in / 64;
}
static float covered(int x, int y, float w, float h, float R) {
    return covered_at((float)x, (float)y, w, h, R);
}
float neo_covered(int x, int y, int w, int h, int R) { return covered(x, y, (float)w, (float)h, (float)R); }
/* A bar w x h, its ends round, in the gradient s (or white at a when s is 0). */
static void pill(void *canvas, int x, int y, int w, int h, const stops_t *s, unsigned a) {
    float R = (float)(w < h ? w : h) / 2;
    int cap = w < 2 * h ? w / 2 : h / 2 + 1;
    for (int j = 0; j < h; ++j) {
        unsigned c = s ? css_row(s, j, h) : 0xffffff;
        for (int i = 0; i < cap; ++i) {
            unsigned k = (unsigned)(covered(i, j, (float)w, (float)h, R) * (float)a + .5f);
            if (!k) continue;
            scrub_row(canvas, k << 24 | c, x + i, y + j, 1);
            scrub_row(canvas, k << 24 | c, x + w - 1 - i, y + j, 1);
        }
        if (w > 2 * cap) scrub_row(canvas, a << 24 | c, x + cap, y + j, w - 2 * cap);
    }
}

/* A box as the design's CSS states it: a gradient (its top's and foot's own alpha), up to two shadows inside it and
 * two round it, the first of each on top. Drawn once into a picture and kept: a whole one, or its two ends with a
 * colour a row for the flat middle. */
typedef struct {
    signed char y;               /* px down */
    unsigned char blur, spread;  /* tenths of a px */
    unsigned c;                  /* 0xAARRGGBB, 0: none */
} shade_t;
typedef struct {
    stops_t fill;
    unsigned char a0, a1;
    shade_t in[2], out[2];
} look_t;
typedef struct {
    unsigned key, used;
    int wide;  /* the box's width where the picture is all of it, 0: any */
    int side;  /* an end's columns, the room round the box (pad) among them */
    int pad, h;
    void *img;
    unsigned *mid; /* 0xAARRGGBB, a row */
} kept_t;

#define A(a) ((unsigned)((a) * 255 + .5) << 24)
static const stops_t btn_stops[2] = { { 2, { 0, 100 }, { 0x484c55, 0x393c44 } },
                                      { 3, { 0, 45, 100 }, { 0xffffff, 0xf1f3f6, 0xdde1e8 } } },
                     key2_stops[2] = { { 2, { 0, 100 }, { 0x2c2f36, 0x24262c } },
                                       { 2, { 0, 100 }, { 0xc9ced7, 0xabb2be } } },
                     well_stops[2] = { { 2, { 0, 100 }, { 0x30333b, 0x3a3e47 } },
                                       { 2, { 0, 100 }, { 0xd3d7de, 0xe6e9ee } } },
                     field_stops[2] = { { 2, { 0, 100 }, { 0x26292f, 0x2c2f36 } },
                                        { 2, { 0, 100 }, { 0xe4e7ec, 0xf0f2f5 } } },
                     panel_stops[2] = { { 2, { 0, 100 }, { 0x383b43, 0x23252a } },
                                        { 2, { 0, 100 }, { 0xffffff, 0xeff1f5 } } },
                     knob_stops = { 3, { 0, 40, 100 }, { 0xffffff, 0xf4f6f8, 0xcdd2da } },
                     knob_dark = { 2, { 0, 100 }, { 0x4a4e57, 0x2b2e34 } },
                     red_stops = { 3, { 0, 25, 100 }, { 0xe5484d, 0xcc3238, 0xa51d24 } },
                     one_stop = { 2, { 0, 100 }, { 0xffffff, 0xffffff } },
                     quiet_stop = { 2, { 0, 100 }, { 0x7a8290, 0x7a8290 } },
                     lit_track = { 2, { 0, 100 }, { 0x000000, 0xffffff } },
                     pop_stop = { 2, { 0, 100 }, { 0x5b5b5b, 0x5b5b5b } };

int neo_dark_word(void) { return !(scheme()->sel_text >> 23 & 1); } /* the accent takes dark words */
static int lit_red; /* the lit row takes something away: its block is red, its words white on any accent */
void neo_lit_red(int red) { lit_red = red; } /* rowpics.c, for a row's own picture */
unsigned neo_on(void) { return lit_red && painting_in(st.sel_accent) ? 0xffffffffu : 0xff000000u | scheme()->sel_text; }
/* The accent as a word on the page. */
unsigned neo_at(void) {
    static const unsigned at[][2] = NEO_ACCENT_WORDS; /* dark, light */
    unsigned v = (unsigned)accent() - ACCENT_N;
    return at[v < sizeof at / sizeof *at ? v : 0][ipod_light()] | 0xff000000u;
}
unsigned neo_red(void) { return ipod_light() ? 0xffb4232au : 0xffff8a84u; }
/* The accent's three tones: its top, its body (a fifth down), its foot. */
unsigned neo_tone(int k) {
    const stops_t *s = &scheme()->sel;
    return s->rgb[k < s->n ? k : s->n - 1];
}

static void look_of(int kind, look_t *L) {
    int light = ipod_light();
    memset(L, 0, sizeof *L);
    L->a0 = L->a1 = 255;
    const shade_t well[2][2] = { { { 0, 20, 0, A(.3) }, { 0, 0, 0, 0 } },
                                 { { 1, 25, 0, A(.34) | 0x141e32 }, { 1, 0, 0, 0xffffffffu } } };
    switch (kind) {
    case NB_LIT:
    case NB_LIFT: {
        int v = accent() - ACCENT_N;
        L->fill = scheme()->sel;
        if (v <= 0) { /* Classic Blue's own edges */
            L->in[0] = (shade_t){ 1, 0, 0, light ? A(.42) | 0xffffff : A(.36) | 0xffffff };
            L->in[1] = (shade_t){ -1, 0, 0, light ? A(.28) | 0x001446 : A(.35) };
            L->out[0] = light ? (shade_t){ 1, 30, 0, A(.38) | 0x083278 } : (shade_t){ 1, 40, 0, A(.6) };
        } else if (v == NEO_SKYLINE && light) {
            L->in[0] = (shade_t){ -1, 0, 0, A(.12) };
            L->out[0] = (shade_t){ 1, 30, 0, A(.28) };
        } else {
            L->in[0] = (shade_t){ 1, 0, 0, A(.34) | 0xffffff };
            L->in[1] = (shade_t){ -1, 0, 0, A(.2) };
            L->out[0] = (shade_t){ 1, 30, 0, A(.28) };
        }
        if (kind == NB_LIFT) {
            L->in[0] = (shade_t){ 1, 0, 0, A(.42) | 0xffffff }, L->in[1].c = 0;
            L->out[0] = (shade_t){ 6, 160, 0, A(.38) | 0x051946 };
        }
        break;
    }
    case NB_ACC: /* a bar's filled part */
        L->fill = scheme()->sel;
        break;
    case NB_WHITE: /* the lit block on a blurred page */
        L->fill = white_stops;
        L->out[0] = (shade_t){ 1, 40, 0, A(.25) };
        break;
    case NB_BTN:
    case NB_KEY2:
        L->fill = kind == NB_BTN ? btn_stops[light] : key2_stops[light];
        L->in[0] = (shade_t){ 1, 0, 0, light ? 0xffffffffu : A(.13) | 0xffffff };
        L->out[0] = light ? (shade_t){ 0, 0, 10, A(.13) | 0x3c465a } : (shade_t){ 1, 20, 0, A(.32) };
        if (light) L->out[1] = (shade_t){ 1, 20, 0, A(.15) | 0x141e32 };
        break;
    case NB_WELL:
    case NB_FIELD:
    case NB_SW_LIT:
        L->fill = kind == NB_FIELD ? field_stops[light] : kind == NB_WELL ? well_stops[light] : lit_track;
        if (kind == NB_SW_LIT) L->a0 = 87, L->a1 = 77;
        L->in[0] = well[light][0];
        L->out[0] = well[light][1];
        break;
    case NB_FIELD_ON:
        L->fill = field_stops[light];
        L->out[0] = (shade_t){ 0, 0, 25, 0xff000000u | neo_tone(1) };
        break;
    case NB_PANEL:
        L->fill = panel_stops[light];
        L->in[0] = (shade_t){ 1, 0, 0, light ? 0xffffffffu : A(.14) | 0xffffff };
        L->out[0] = (shade_t){ 6, 180, 0, A(.3) };
        break;
    case NB_COVER: /* a big cover's shadow, the cover drawn over it */
        L->fill = one_stop;
        L->out[0] = (shade_t){ 2, 60, 0, A(.24) };
        break;
    case NB_FRAME: /* the panel an EQ band stands on */
        L->fill = panel_stops[light];
        L->out[0] = (shade_t){ 0, 0, 25, 0xff000000u | neo_tone(1) };
        L->out[1] = (shade_t){ 3, 90, 0, A(.28) };
        break;
    case NB_KNOB:
    case NB_KNOB_DARK:
        L->fill = kind == NB_KNOB ? knob_stops : knob_dark;
        L->in[0] = (shade_t){ 1, 0, 0, 0xffffffffu };
        L->out[0] = (shade_t){ 0, 0, 5, A(.3) | 0x141e32 };
        L->out[1] = (shade_t){ 1, 30, 0, A(.28) };
        break;
    case NB_KNOB_ON: /* ringed in the accent */
        L->fill = knob_stops;
        L->out[0] = (shade_t){ 0, 0, 30, 0xff000000u | neo_tone(1) };
        L->out[1] = (shade_t){ 2, 50, 0, A(.4) };
        break;
    case NB_RED:
        L->fill = red_stops;
        L->in[0] = (shade_t){ 1, 0, 0, A(.36) | 0xffffff };
        L->out[0] = (shade_t){ 1, 20, 0, A(.28) | 0x5a0000 };
        break;
    case NB_QUIET:
        L->fill = quiet_stop;
        L->a0 = L->a1 = 33;
        break;
    case NB_SW_ON:
        L->fill = (stops_t){ 2, { 0, 100 }, { neo_tone(2), neo_tone(1) } };
        L->in[0] = (shade_t){ 1, 30, 0, A(.5) | 0x00143c };
        L->out[0] = (shade_t){ 1, 0, 0, A(.25) | 0xffffff };
        break;
    case NB_TOAST: /* a pop-up's edge and shadow; neo_glass.c has what is in it */
        L->fill = one_stop;
        L->a0 = L->a1 = 0;
        L->in[0] = (shade_t){ 0, 0, 10, A(.12) | 0xffffff };
        L->out[0] = (shade_t){ 3, 100, 0, A(.28) };
        break;
    case NB_PANE_LIGHT:
    case NB_PANE_DARK:
        L->fill = kind == NB_PANE_LIGHT ? (stops_t){ 2, { 0, 100 }, { 0xf2f3f5, 0xf2f3f5 } }
                                        : (stops_t){ 2, { 0, 100 }, { 0x3b3d42, 0x3b3d42 } };
        break;
    case NB_GLASS:
        L->fill = one_stop;
        L->a0 = L->a1 = 43;
        L->in[0] = (shade_t){ 1, 0, 0, A(.24) | 0xffffff };
        L->in[1] = (shade_t){ 0, 0, 10, A(.1) | 0xffffff };
        break;
    case NB_SLIDE: /* the lock screen's: a pane with a fine line round it */
        L->fill = one_stop;
        L->a0 = L->a1 = 41;
        L->in[0] = (shade_t){ 0, 0, 10, A(.22) | 0xffffff };
        break;
    case NB_POP: /* the hold menu over the blur: 20% darker, then 10% of white */
        L->fill = pop_stop;
        L->a0 = L->a1 = 71;
        L->in[0] = (shade_t){ 1, 0, 0, A(.26) | 0xffffff };
        L->in[1] = (shade_t){ 0, 0, 10, A(.12) | 0xffffff };
        L->out[0] = (shade_t){ 6, 180, 0, A(.3) };
        break;
    case NB_TRACK: /* a bar's empty part over a blur */
        L->fill = one_stop;
        L->a0 = L->a1 = 66;
        break;
    case NB_PLAYED:
        L->fill = played_stops;
        break;
    default:
        L->fill = one_stop;
    }
}
/* m, W x H, blurred by a gaussian of sigma, through tmp. */
static void soften(float *m, float *tmp, int W, int H, float sigma) {
    float k[32], sum = 0;
    int n = (int)(3 * sigma + .999f);
    if (n > 31) n = 31;
    for (int i = 0; i <= n; ++i) {
        float t = (float)(i * i) / (2 * sigma * sigma), e = 1, term = 1;
        for (int j = 1; j < 24; ++j) term *= t / (float)j, e += term; /* exp(t) */
        k[i] = 1 / e;
        sum += i ? 2 * k[i] : k[i];
    }
    for (int i = 0; i <= n; ++i) k[i] /= sum;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float v = m[y * W + x] * k[0];
            for (int i = 1; i <= n; ++i) {
                if (x >= i) v += m[y * W + x - i] * k[i];
                if (x + i < W) v += m[y * W + x + i] * k[i];
            }
            tmp[y * W + x] = v;
        }
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            float v = tmp[y * W + x] * k[0];
            for (int i = 1; i <= n; ++i) {
                if (y >= i) v += tmp[(y - i) * W + x] * k[i];
                if (y + i < H) v += tmp[(y + i) * W + x] * k[i];
            }
            m[y * W + x] = v;
        }
}
static int reach_of(const shade_t *s) {
    int y = s->y < 0 ? -s->y : s->y;
    return s->c ? y + (3 * s->blur / 2 + s->spread + 9) / 10 : 0;
}
static void box_make(kept_t *b, int w, int h, float R, const look_t *L) {
    int pad = 0, in = 0;
    for (int i = 0; i < 2; ++i) {
        if (reach_of(&L->out[i]) > pad) pad = reach_of(&L->out[i]);
        if (reach_of(&L->in[i]) > in) in = reach_of(&L->in[i]);
    }
    int side = (int)(R + .999f) + (pad > in ? pad : in) + 1, whole = w <= 2 * side + 1,
        bw = whole ? w : 2 * side + 1, W = bw + 2 * pad, H = h + 2 * pad;
    unsigned n = (unsigned)(W * H);
    float *cov = calloc(4 * n, sizeof *cov), *tmp = cov ? cov + n : 0, *m = tmp + n, *acc = m + n;
    float *rgb = cov ? calloc(3 * n, sizeof *rgb) : 0; /* premultiplied */
    if (b->img) bitmap_destroy(b->img);
    free(b->mid);
    b->mid = whole ? (unsigned *)0 : calloc((unsigned)H, 4);
    int columns = whole ? W : W - 1;
    b->img = bitmap_create_ex((unsigned)columns, (unsigned)H, (unsigned)columns * 4, 1 /* RGBA8888 */);
    unsigned *px = rgb && b->img && (whole || b->mid) ? (unsigned *)bitmap_lock_buffer_for_write(b->img) : 0;
    if (!px) {
        free(cov);
        free(rgb);
        b->key = 0;
        return;
    }
    b->wide = whole ? w : 0, b->pad = pad, b->h = h, b->side = pad + side;
    unsigned stride = bitmap_get_line_length(b->img) / 4;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < bw; ++x) cov[(y + pad) * W + x + pad] = covered(x, y, (float)bw, (float)h, R);
    int solid = L->a0 == 255 && L->a1 == 255;
    for (int k = 3; k >= 0; --k) { /* the outer ones, the box, the inner ones */
        const shade_t *s = k > 1 ? &L->out[k - 2] : &L->in[k];
        int inner = k < 2;
        if (k == 1)
            for (int y = pad; y < H - pad; ++y) {
                float t = ((float)(y - pad) + .5f) / (float)h, fa = ((float)L->a0 + (float)(L->a1 - L->a0) * t) / 255;
                unsigned c = css_row(&L->fill, y - pad, h);
                for (int ch = 0; ch < 3; ++ch) {
                    int sh = 16 - 8 * ch;
                    float v = (float)(c >> sh & 255) * fa;
                    if (L->a0 != L->a1) /* CSS mixes such a gradient's ends with their alpha */
                        v = ((float)(L->fill.rgb[0] >> sh & 255) * (float)L->a0 * (1 - t) +
                             (float)(L->fill.rgb[1] >> sh & 255) * (float)L->a1 * t) / 255;
                    for (int x = pad; x < W - pad; ++x) {
                        float *d = &rgb[(y * W + x) * 3 + ch], a = cov[y * W + x];
                        *d = *d * (1 - fa * a) + v * a;
                    }
                }
                for (int x = pad; x < W - pad; ++x) {
                    float a = cov[y * W + x] * fa;
                    acc[y * W + x] = acc[y * W + x] * (1 - a) + a;
                }
            }
        if (!s->c) continue;
        float grow = (float)s->spread / 10 * (inner ? -1.f : 1.f), Rs = R + grow > 0 ? R + grow : 0,
              sw = (float)bw + 2 * grow, sh = (float)h + 2 * grow, fa = (float)(s->c >> 24) / 255;
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x)
                m[y * W + x] = grow == 0 ? (y >= s->y && y - s->y < H ? cov[(y - s->y) * W + x] : 0)
                                         : covered_at((float)(x - pad) + grow, (float)(y - pad - s->y) + grow, sw, sh, Rs);
        if (s->blur) soften(m, tmp, W, H, (float)s->blur / 20);
        for (int i = 0; i < W * H; ++i) {
            float a = inner ? fa * (1 - m[i]) * cov[i] : fa * m[i] * (solid ? 1 : 1 - cov[i]);
            if (a <= 0) continue;
            for (int ch = 0; ch < 3; ++ch)
                rgb[i * 3 + ch] = rgb[i * 3 + ch] * (1 - a) + (float)(s->c >> (16 - 8 * ch) & 255) * a;
            acc[i] = acc[i] * (1 - a) + a;
        }
    }
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            int i = y * W + x;
            unsigned out = 0;
            for (int ch = 0; ch < 3 && acc[i] > 0; ++ch) {
                float v = rgb[i * 3 + ch] / acc[i] + .5f;
                out |= (unsigned)(v > 255 ? 255 : v) << (16 - 8 * ch);
            }
            out |= (unsigned)(acc[i] * 255 + .5f) << 24;
            if (!whole && x == pad + side)
                b->mid[y] = out;
            else /* a picture's pixels are R, G, B, A */
                px[(unsigned)y * stride + (unsigned)(whole || x < pad + side ? x : x - 1)] =
                    (out & 0xff00ff00u) | (out >> 16 & 255) | (out & 255) << 16;
        }
    bitmap_unlock_buffer(b->img);
    free(rgb);
    free(cov);
}
/* The box's solid pixels as the screen's own levels. Its colour changes from row to row, and the screen's 4 x 4 steps
 * (dither.h) light more of a row's pixels on some rows than on others: on such a box those rows were lines across it
 * (the lit row, Q2 Core 2.0.0). These steps (still_px's) are as many on every row, by the pixel's place on the screen, so
 * a box that glides or is painted in parts matches. x, y: the picture's corner on the canvas, w x H all of it. */
#define LCD_ALPHA 0xe4 /* a byte: the global alpha */
void *dither_lcd(void); /* dither.c */
static void box_still(void *canvas, const kept_t *b, int x, int y, int w, int H) {
    void *lcd = P(canvas, CANVAS_LCD);
    if (lcd != dither_lcd() || ((const unsigned char *)canvas)[0xe] != 255 || ((const unsigned char *)lcd)[LCD_ALPHA] != 255 ||
        I(lcd, LCD_DRAW_MODE) != LCD_DRAW_NORMAL || I(lcd, LCD_FORMAT) != LCD_BGRA8888 ||
        I(lcd, LCD_LINE_LENGTH) != 4 * I(lcd, LCD_W) || !P(lcd, LCD_OFFLINE_FB))
        return;
    int sw = I(lcd, LCD_W), sh = I(lcd, LCD_H), clip[4];
    x += I(canvas, CANVAS_X), y += I(canvas, CANVAS_Y);
    canvas_get_clip_rect(canvas, clip);
    int x0 = clip[0] > 0 ? clip[0] : 0, y0 = clip[1] > 0 ? clip[1] : 0, x1 = clip[0] + clip[2] < sw ? clip[0] + clip[2] : sw,
        y1 = clip[1] + clip[3] < sh ? clip[1] + clip[3] : sh;
    const unsigned *px = (const unsigned *)(const void *)bitmap_lock_buffer_for_read(b->img);
    if (!px) return;
    unsigned stride = bitmap_get_line_length(b->img) / 4;
    int left = b->wide ? w : b->side, right = b->wide ? w : w - b->side; /* the plain middle */
    for (int j = y < y0 ? y0 - y : 0; j < H && y + j < y1; ++j) {
        unsigned *to = (unsigned *)P(lcd, LCD_OFFLINE_FB) + (y + j) * sw + x, mid = left < right ? b->mid[j] : 0;
        const unsigned *from = px + (unsigned)j * stride;
        for (int i = x < x0 ? x0 - x : 0; i < w && x + i < x1; ++i) {
            unsigned c = mid;
            if (i < left || i >= right) { /* a picture's pixels are R, G, B, A */
                c = from[i < left ? i : i - right + left];
                c = (c & 0xff00ff00u) | (c >> 16 & 255) | (c & 255) << 16;
            }
            if (c >> 24 != 255) continue;
            unsigned f = ((unsigned)(x + i) * 4398 + (unsigned)(y + j) * 383 & 0xffff) * 13564 >> 8 & 0xffff;
            to[i] = (to[i] & 0xff000000u) | (dither_px(c, (f >> 13) * 0x10001u, (65535 - f) >> 14 << 8) & 0xffffffu);
        }
    }
    bitmap_unlock_buffer(b->img);
}
/* The box kind (NB_*) over x, y, w, h, its corners R at most half its sides. Restores the fill. */
void neo_box(void *canvas, int x, int y, int w, int h, int R, int kind) {
    static kept_t kept[32];
    static unsigned uses;
    if (w <= 0 || h <= 0 || h > 511 || !P(canvas, CANVAS_LCD)) return;
    int small = w < h ? w : h, r2 = 2 * R > small ? small : 2 * R; /* twice the corner: a half is told apart */
    unsigned key = 1u << 31 | (unsigned)kind << 26 | (unsigned)(accent() & 31) << 21 | (unsigned)ipod_light() << 20 |
                   (unsigned)h << 9 | (unsigned)r2;
    kept_t *b = &kept[0];
    for (unsigned i = 0; i < sizeof kept / sizeof *kept; ++i) {
        if (kept[i].key == key && (!kept[i].wide || kept[i].wide == w) &&
            (kept[i].wide || w > 2 * (kept[i].side - kept[i].pad) + 1)) {
            b = &kept[i];
            break;
        }
        if (kept[i].used < b->used) b = &kept[i];
    }
    if (b->key != key || (b->wide && b->wide != w) || (!b->wide && w <= 2 * (b->side - b->pad) + 1)) {
        look_t L;
        look_of(kind, &L);
        b->key = key;
        box_make(b, w, h, (float)r2 / 2, &L);
        if (!b->key) return;
    }
    b->used = ++uses;
    int H = h + 2 * b->pad;
    x -= b->pad, y -= b->pad, w += 2 * b->pad;
    if (b->wide) {
        rect_t from = { 0, 0, w, H }, to = { x, y, w, H };
        canvas_draw_image(canvas, b->img, &from, &to);
        box_still(canvas, b, x, y, w, H);
        return;
    }
    unsigned saved = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    for (int j = 0; j < H;) { /* equal rows go down as one box */
        unsigned c = b->mid[j];
        int n = 1;
        while (j + n < H && b->mid[j + n] == c) ++n;
        if (c >> 24) {
            stock_canvas_set_fill_color(canvas, (RGBA(c & 0xffffffu) & 0xffffffu) | (c & 0xff000000u));
            canvas_fill_rect(canvas, x + b->side, y + j, w - 2 * b->side, n);
        }
        j += n;
    }
    stock_canvas_set_fill_color(canvas, saved);
    rect_t from = { 0, 0, b->side, H }, to = { x, y, b->side, H };
    canvas_draw_image(canvas, b->img, &from, &to);
    from.x = b->side, to.x = x + w - b->side;
    canvas_draw_image(canvas, b->img, &from, &to);
    box_still(canvas, b, x, y, w, H);
}
/* The lit block over r, R its corners; white: on a blurred page. */
void neo_lit(void *canvas, const rect_t *r, int R, int white) {
    neo_box(canvas, r->x, r->y, r->w, r->h, R, white ? NB_WHITE : NB_LIT);
}
/* ... the wheel's row in a list; red: one that takes something away (neo_red_row). */
void neo_lit_row(void *canvas, const rect_t *r, int R, int white, int red) {
    lit_red = red && !white;
    if (lit_red)
        neo_box(canvas, r->x, r->y, r->w, r->h, R, NB_RED);
    else
        neo_lit(canvas, r, R, white);
}
/* A switch, 48 x 27, its corner at x, y; lit: on the lit block. */
void neo_switch(void *canvas, int x, int y, int on, int lit) {
    int dark = on && !lit && !ipod_light() && neo_dark_word() && neutral(neo_tone(1)); /* white Graphite's knob */
    neo_box(canvas, x, y, 48, 27, 14, !on ? NB_WELL : lit ? NB_SW_LIT : NB_SW_ON);
    neo_box(canvas, x + (on ? 23 : 2), y + 2, 24, 24, 12, dark ? NB_KNOB_DARK : NB_KNOB);
}
/* The accent v's colours in a round 24 px, its corner at x, y, a thin ring round it. */
void neo_swatch(void *canvas, int x, int y, int v, int lit) {
    static unsigned char in[784], ring[2][784];
    const theme_t *T = theme();
    const stops_t *s = &(ipod_light() ? T->light : T->schemes)[ACCENT_N + v].sel,
                  tone = { 3, { 0, 40, 100 }, { s->rgb[0], s->rgb[1], s->rgb[s->n - 1] } };
    unsigned edge = !lit ? 0x6e7684 : neo_dark_word() ? 0x111214 : 0xffffff, fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    int a = !lit ? 89 : neo_dark_word() ? 191 : 230;
    for (int i = 0, made = in[406]; !made && i < 784; ++i) {
        float px = (float)(i % 28 - 2), py = (float)(i / 28 - 2), c = covered_at(px, py, 24, 24, 12);
        in[i] = (unsigned char)(c * 255 + .5f);
        for (int k = 0; k < 2; ++k)
            ring[k][i] = (unsigned char)((covered_at(px + (float)(k + 1), py + (float)(k + 1), (float)(26 + 2 * k), (float)(26 + 2 * k), (float)(13 + k)) - c) * 255 + .5f);
    }
    for (int j = 0; j < 28; ++j) {
        unsigned c = j > 1 && j < 26 ? css_row(&tone, j - 2, 24) : 0;
        for (int i = 0; i < 28; ++i) {
            int k = j * 28 + i, n = 1;
            unsigned r = (unsigned)(ring[lit != 0][k] * a / 255);
            if (r) scrub_row(canvas, r << 24 | edge, x + i - 2, y + j - 2, 1);
            while (in[k] == 255 && i + n < 28 && in[k + n] == 255) ++n;
            if (in[k]) scrub_row(canvas, (unsigned)in[k] << 24 | c, x + i - 2, y + j - 2, n);
            i += n - 1;
        }
    }
    stock_canvas_set_fill_color(canvas, fill);
}
/* A bar w x h of which on columns are filled, a knob of `knob` px at the fill's end, 0 none. */
void neo_level(void *canvas, int x, int y, int w, int h, int on, int knob) {
    neo_box(canvas, x, y, w, h, h / 2, NB_WELL);
    if (on > 0) neo_box(canvas, x, y, on < h ? h : on > w ? w : on, h, h / 2, NB_ACC);
    if (knob) neo_box(canvas, x + on - knob / 2, y + (h - knob) / 2, knob, knob, knob / 2, NB_KNOB);
}

/* The mark classic_light_neo_<name> (white on nothing) at x, y in the colour argb, or the image named after a "/"; w any widget (it lends its image
 * manager). A coloured copy is kept. */
void neo_icon(void *w, void *canvas, const char *name, int x, int y, unsigned argb) {
    static const unsigned char at[4][4] = BITMAP_RGBA_AT;
    static struct {
        unsigned key, used;
        void *img;
        int w, h;
    } kept[40];
    static unsigned uses;
    unsigned key = fnv(FNV_SEED ^ argb, (const unsigned char *)name) | 1, i = 0;
    if (!P(canvas, CANVAS_LCD)) return;
    for (unsigned k = 0; k < sizeof kept / sizeof *kept; ++k) {
        if (kept[k].key == key) {
            i = k;
            break;
        }
        if (kept[k].used < kept[i].used) i = k;
    }
    if (kept[i].key != key) {
        unsigned bitmap[64]; /* bitmap_t */
        char full[64];
        kept[i].key = 0;
        memset(bitmap, 0, sizeof bitmap);
        tk_snprintf(full, sizeof full, *name == '/' ? "%s" : ART("%s"), *name == '/' ? name + 1 : name);
        if (widget_load_image(w, full, bitmap)) return;
        unsigned bw = bitmap[0], bh = bitmap[1], format = ((unsigned short *)bitmap)[7] - 1u;
        const unsigned char *from = format < 4 ? bitmap_lock_buffer_for_read(bitmap) : 0;
        if (!from) return;
        if (kept[i].img) bitmap_destroy(kept[i].img);
        kept[i].img = bitmap_create_ex(bw, bh, bw * 4, 1 /* RGBA8888 */);
        unsigned *to = kept[i].img ? (unsigned *)bitmap_lock_buffer_for_write(kept[i].img) : 0;
        if (to) {
            unsigned stride = bitmap_get_line_length(bitmap), step = bitmap_get_line_length(kept[i].img) / 4;
            for (unsigned v = 0; v < bh; ++v)
                for (unsigned u = 0; u < bw; ++u)
                    to[v * step + u] = (from[v * stride + u * 4 + at[format][3]] * (argb >> 24) + 127) / 255 << 24 |
                                       (argb & 0xff00u) | (argb >> 16 & 255) | (argb & 255) << 16;
            bitmap_unlock_buffer(kept[i].img);
            kept[i].key = key, kept[i].w = (int)bw, kept[i].h = (int)bh;
        }
        bitmap_unlock_buffer(bitmap);
        if (!to) return;
    }
    kept[i].used = ++uses;
    rect_t box = { 0, 0, kept[i].w, kept[i].h }, to = { x, y, kept[i].w, kept[i].h };
    canvas_draw_image(canvas, kept[i].img, &box, &to);
}
#undef A

/***************************************************************************************************
 * The playing cover and its blur
 **************************************************************************************************/

/* One cover's pictures, made once and shared by Home and Now Playing: the blur the size of the screen, and the
 * cover at the two sizes it is drawn. In the screen's own format, so each goes down a row at a time. */
static struct {
    unsigned key;
    void *blur, *np, *home;
} cover;
static int np_has; /* the playing song has a cover (Now Playing's page) */

/* A square of side px made of the bitmap's middle; its rows from top to top + rows (of side) only. */
static int square(void *to, const unsigned char *data, unsigned stride, const unsigned char *o, unsigned w,
                  unsigned h, int side) {
    unsigned *px = to ? (unsigned *)bitmap_lock_buffer_for_write(to) : 0;
    if (!px) return 0;
    unsigned line_px = bitmap_get_line_length(to) / 4, s = w < h ? w : h;
    data += (h - s) / 2 * stride + (w - s) / 2 * 4;
    box_filter(data, stride, o, s, s, px, (int)line_px, side, side, 0);
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) { /* R, G, B to the screen's B, G, R */
            unsigned *p = px + (unsigned)y * line_px + (unsigned)x, c = *p;
            *p = (c & 0xff00ff00u) | (c >> 16 & 255) | (c & 255) << 16;
        }
    bitmap_unlock_buffer(to);
    return 1;
}
/* A colour's light, 0 to 65535 for a white one; v is 1/256ths of a level. */
unsigned neo_light_of(const unsigned *v) {
    static const unsigned short linear[256] = NEO_LINEAR;
    static const unsigned part[3] = { 13933, 46871, 4732 }; /* .2126 .7152 .0722 of 65536 */
    unsigned long long sum = 0;
    for (int c = 0; c < 3; ++c) {
        unsigned i = v[c] >> 8, f = v[c] & 255;
        if (i > 254) i = 254, f = 256;
        sum += (unsigned long long)(linear[i] * (256 - f) + linear[i + 1] * f) * part[c];
    }
    return (unsigned)(sum >> 24);
}
/* A picture's 8 bits cut a wide soft colour into steps of one level, and the screen's own dither (dither.h), which knows
 * no more than the picture holds, draws each step's edge: in the head of Cover Flow's song panel, where all three
 * colours step on the same rows, those were its bands (Q2 Core 1.9.4). So the part of a level a picture would drop goes
 * into it as one level more on some of its pixels, in the pattern the screen's 4 x 4 steps leave open: the two together
 * are one 8 x 8 step of the exact colour, whose parts are 1/2^SOFT of a level. For the screen's row y, by x & 7: red's
 * and blue's step, then green's, which is turned round there. */
#define SOFT 18
static void soft_steps(unsigned (*to)[2], unsigned y) {
    for (unsigned x = 0; x < 8; ++x) {
        unsigned a = ((x ^ y) >> 1 & 1) << 1 | (y >> 1 & 1), b = ((x ^ y) >> 2 & 1) << 1 | (y >> 2 & 1);
        to[x][0] = (((a & 1) << 2 | b) * 2 + 1) << (SOFT - 4), to[x][1] = ((15 - (a << 2 | b)) * 2 + 1) << (SOFT - 5);
    }
}
static unsigned soft_px(const unsigned *v, const unsigned *step) { /* 0xRRGGBB */
    return (v[0] + step[0]) >> SOFT << 16 | (v[1] + step[1]) >> SOFT << 8 | (v[2] + step[0]) >> SOFT;
}
/* The same colour as one of the screen's own 565 levels, for a picture that lies still at x, y of the screen: the screen's
 * dither leaves such a pixel as it is. Its step is a slanted one with no rows or squares of its own (interleaved gradient
 * noise in whole numbers), so a colour going dark within a few rows shows no stripes of dots across, as 4 x 4 steps do;
 * but moved or narrowed it would show some, so what turns takes soft_px. */
static unsigned still_px(const unsigned *v, unsigned x, unsigned y) { /* 0xRRGGBB */
    unsigned f = (x * 4398 + y * 383 & 0xffff) * 13564 >> 8 & 0xffff, px = 0; /* of 65536 */
    for (int c = 0; c < 3; ++c) {
        unsigned n = (v[c] + (c == 1 ? (65535 - f) << (SOFT - 14) : f << (SOFT - 13))) >> SOFT;
        px = px << 8 | ((n > 255 ? 255 : n) & (c == 1 ? 0xfcu : 0xf8u));
    }
    return px;
}
/* The blur's row y of the screen, a cell's red, green and blue in 1/2^(SOFT - 3) of a level; its pixel x of that, exact. */
static void blur_row(unsigned (*g)[GW][3], int y, unsigned (*row)[3]) {
    int gy = y - 4 < 0 ? 0 : y - 4 > 8 * (GH - 1) ? 8 * (GH - 1) : y - 4, j = gy >> 3, fy = gy & 7,
        j1 = j + 1 < GH ? j + 1 : j;
    for (int i = 0; i < GW; ++i)
        for (int c = 0; c < 3; ++c) row[i][c] = g[j][i][c] * (unsigned)(8 - fy) + g[j1][i][c] * (unsigned)fy;
}
static void blur_px(unsigned (*row)[3], int x, unsigned *v) {
    int gx = x - 4 < 0 ? 0 : x - 4 > 8 * (GW - 1) ? 8 * (GW - 1) : x - 4, i = gx >> 3, i1 = i + 1 < GW ? i + 1 : i;
    unsigned fx = (unsigned)gx & 7;
    for (int c = 0; c < 3; ++c) v[c] = row[i][c] * (8 - fx) + row[i1][c] * fx;
}
/* The blur: the part of the cover behind the screen in 8 px cells, smoothed over and over with its neighbours,
 * a little less colour, darker towards the foot, then dimmed until white reads 10 to 1 on its brightest cell. The cells
 * (blur_row's, the caller's to free), or 0. */
static unsigned (*blur_grid(const unsigned char *data, unsigned stride, const unsigned char *o, unsigned w,
                            unsigned h))[GW][3] {
    unsigned (*g)[GW][3] = calloc(2 * GH, sizeof *g), (*t)[GW][3] = g ? g + GH : 0;
    unsigned *cells = calloc(GH * GW, 4), s = w < h ? w : h;
    if (!g || !cells) {
        free(g);
        free(cells);
        return 0;
    }
    data += ((h - s) / 2 + s * 55 / 750) * stride + (w - s) / 2 * 4;
    box_filter(data, stride, o, s, s * 320 / 375, cells, GW, GW, GH, 0);
    for (int j = 0; j < GH; ++j)
        for (int i = 0; i < GW; ++i)
            for (int c = 0; c < 3; ++c) g[j][i][c] = (cells[j * GW + i] >> (8 * c) & 255) << 8; /* R, G, B */
    free(cells);
    for (int pass = 0; pass < PASSES; ++pass) { /* a 3 x 3 mean, a row's then a column's; at an edge fewer */
        for (int j = 0; j < GH; ++j)
            for (int i = 0; i < GW; ++i)
                for (int c = 0; c < 3; ++c) {
                    unsigned v = g[j][i][c], n = 1;
                    if (i) v += g[j][i - 1][c], ++n;
                    if (i + 1 < GW) v += g[j][i + 1][c], ++n;
                    t[j][i][c] = (v + n / 2) / n;
                }
        for (int j = 0; j < GH; ++j)
            for (int i = 0; i < GW; ++i)
                for (int c = 0; c < 3; ++c) {
                    unsigned v = t[j][i][c], n = 1;
                    if (j) v += t[j - 1][i][c], ++n;
                    if (j + 1 < GH) v += t[j + 1][i][c], ++n;
                    g[j][i][c] = (v + n / 2) / n;
                }
    }
    for (int j = 0; j < GH; ++j)
        for (int i = 0; i < GW; ++i) {
            int grey = (int)(g[j][i][0] * 299 + g[j][i][1] * 587 + g[j][i][2] * 114) / 1000;
            for (int c = 0; c < 3; ++c) {
                int v = grey + ((int)g[j][i][c] - grey) * 86 / 100;
                v = (v < 0 ? 0 : v) * (3900 - 28 * j) / 3900; /* 1 at the top, .72 at the foot */
                g[j][i][c] = (unsigned)v;
            }
        }
    unsigned lo = 0, hi = 178 * 256; /* of 65536 */
    for (int step = 0; step < 17; ++step) {
        unsigned k = step ? (lo + hi) / 2 : hi, bright = 0;
        for (int j = 0; j < GH; ++j)
            for (int i = 0; i < GW; ++i) {
                unsigned v[3];
                for (int c = 0; c < 3; ++c) v[c] = g[j][i][c] * k >> 16;
                unsigned l = neo_light_of(v);
                if (l > bright) bright = l;
            }
        if (bright <= 3604) { /* (1 + .05) / (.055 + .05) = 10 */
            lo = k;
            if (!step) break;
        } else
            hi = k;
    }
    for (int j = 0; j < GH; ++j)
        for (int i = 0; i < GW; ++i)
            for (int c = 0; c < 3; ++c) g[j][i][c] = (unsigned)((unsigned long long)g[j][i][c] * lo >> 12); /* 1/4096 */
    return g;
}
/* ... as a picture the size of the screen. */
static int blur_make(void *to, const unsigned char *data, unsigned stride, const unsigned char *o, unsigned w,
                     unsigned h) {
    unsigned (*g)[GW][3] = to ? blur_grid(data, stride, o, w, h) : 0, row[GW][3], step[8][2], v[3];
    unsigned *px = g ? (unsigned *)bitmap_lock_buffer_for_write(to) : 0;
    if (px) {
        unsigned line_px = bitmap_get_line_length(to) / 4;
        for (int y = 0; y < 320; ++y, px += line_px) {
            blur_row(g, y, row);
            soft_steps(step, (unsigned)y);
            for (int x = 0; x < 375; ++x) blur_px(row, x, v), px[x] = 0xff000000u | soft_px(v, step[x & 7]);
        }
        bitmap_unlock_buffer(to);
    }
    free(g);
    return px != 0;
}
/* The head of Cover Flow's song panel, w x h from x, y of the screen, its two top corners r round: the blur of the
 * cover tex (side px square, red low), or with no cover steel blue; a little lighter to its top, and a fine light line there.
 * Every colour is worked out exact and becomes a level once, at the end. Two of them into head (bitmap_t *, or 0): for the
 * panel lying still, from the screen's row TOP on, and for its turns. */
void neo_panel_head(void **head, const unsigned *tex, int side, int x, int y, int w, int h, int r) {
    static const unsigned char order[4] = { 0, 1, 2, 3 };
    static const stops_t steel = { 3, { 0, 45, 100 }, { 0x86aad3, 0x5f86b4, 0x416896 } };
    unsigned (*g)[GW][3] =
        tex ? blur_grid((const unsigned char *)tex, (unsigned)side * 4, order, (unsigned)side, (unsigned)side) : 0;
    for (int turns = 0; turns < 2; ++turns) {
        head[turns] = bitmap_create_ex((unsigned)w, (unsigned)h, (unsigned)w * 4, 1 /* RGBA8888 */);
        unsigned *to = head[turns] ? (unsigned *)bitmap_lock_buffer_for_write(head[turns]) : (void *)0;
        unsigned line = to ? bitmap_get_line_length(head[turns]) / 4 : 0, row[GW][3], step[8][2], flat[3] = { 0, 0, 0 };
        const unsigned white = 255u << SOFT;
        for (int j = 0; to && j < h; ++j, to += line) {
            unsigned light = (unsigned)(12 * (2 * h - 2 * j - 1)) * 65536u / (unsigned)(200 * h); /* of 65536 */
            if (g)
                blur_row(g, y + j, row);
            else { /* css_row's colour, exact */
                int p = (2 * j + 1) * 12800 / h, k = p > steel.pos[1] * 256, lo = steel.pos[k] * 256, hi = steel.pos[k + 1] * 256;
                for (int c = 0; c < 3; ++c) {
                    int a = (int)(steel.rgb[k] >> (16 - 8 * c) & 255), b = (int)(steel.rgb[k + 1] >> (16 - 8 * c) & 255);
                    flat[c] = (unsigned)((a << SOFT) + (b - a) * ((p - lo) * 4096 / (hi - lo)) * (1 << (SOFT - 12)));
                }
            }
            soft_steps(step, (unsigned)(TOP + j));
            for (int i = 0; i < w; ++i) {
                unsigned v[3] = { flat[0], flat[1], flat[2] }, a = 255;
                if (g) blur_px(row, x + i, v);
                for (int c = 0; c < 3; ++c) {
                    if (g) v[c] += ((white - v[c]) >> 8) * light >> 8;
                    if (!j) v[c] += (white - v[c]) / 100 * (g ? 22 : 40);
                }
                if (j < r && (i < r || i >= w - r))
                    a = (unsigned)(covered_at((float)i, (float)j, (float)w, (float)(h + r), (float)r) * 255 + .5f);
                unsigned c = turns ? soft_px(v, step[(x + i) & 7]) : still_px(v, (unsigned)(x + i), (unsigned)(TOP + j));
                to[i] = a << 24 | (RGBA(c) & 0xffffff);
            }
        }
        if (to) bitmap_unlock_buffer(head[turns]);
    }
    free(g);
}
/* The cover at url made ready, w any widget (it lends its image manager); 1 when its pictures are up. The player
 * writes every song's cover to one file, so what the file holds is part of its name here. */
int neo_cover(void *w, const char *url) {
    static const unsigned char at[4][4] = BITMAP_RGBA_AT;
    unsigned bitmap[64]; /* bitmap_t */
    if (!url || !*url) return 0;
    unsigned key = (fnv(FNV_SEED, (const unsigned char *)url) ^
                    (tk_str_start_with(url, "file://") ? now_cover_written(url) : 0)) | 1;
    if (key == cover.key) return 1;
    image_manager_unload_bitmap_by_name(image_manager(), url);
    memset(bitmap, 0, sizeof bitmap);
    if (widget_load_image(w, url, bitmap)) return 0;
    unsigned bw = bitmap[0], bh = bitmap[1], format = ((unsigned short *)bitmap)[7] - 1u;
    if (!cover.blur) cover.blur = opaque_frame(375, 320, LCD_BGRA8888);
    if (!cover.np) cover.np = opaque_frame(COVER_NP, COVER_NP, LCD_BGRA8888);
    if (!cover.home) cover.home = opaque_frame(COVER_HOME, COVER_HOME, LCD_BGRA8888);
    const unsigned char *data =
        format < 4 && bw >= 8 && bh >= 8 && bw <= 8192 && bh <= 8192 ? bitmap_lock_buffer_for_read(bitmap) : 0;
    int ok = 0;
    if (data) {
        unsigned stride = bitmap_get_line_length(bitmap);
        cover.key = 0;
        ok = blur_make(cover.blur, data, stride, at[format], bw, bh) &&
             square(cover.np, data, stride, at[format], bw, bh, COVER_NP) &&
             square(cover.home, data, stride, at[format], bw, bh, COVER_HOME);
        bitmap_unlock_buffer(bitmap);
    }
    widget_unload_image(w, bitmap);
    if (ok) cover.key = key;
    return ok;
}
/* The blur's x, y, w, h (the screen's) at dx, dy. */
static void blur_at(void *canvas, int x, int y, int w, int h, int dx, int dy) {
    rect_t from = { x, y, w, h }, to = { dx, dy, w, h };
    canvas_draw_image(canvas, cover.blur, &from, &to);
}

/* The blur behind a panel over Now Playing, whose page is dimmed, in x, y, w, h (the screen's) with corners of 22: the
 * page's own colours again, for the glass to lie on. */
void neo_glass_ground(void *canvas, int x, int y, int w, int h) {
    static unsigned char part[22][22];
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    for (int j = 0, made = part[21][21]; !made && j < 22; ++j)
        for (int i = 0; i < 22; ++i) part[j][i] = (unsigned char)(covered(i, j, 60, 60, 22) * 255 + .5f);
    int blur = np_has && cover.key;
    const unsigned char *px = blur ? bitmap_lock_buffer_for_read(cover.blur) : 0;
    unsigned stride = px ? bitmap_get_line_length(cover.blur) : 0;
    for (int j = 0; j < h; ++j) {
        int k = j < 22 ? j : h - 1 - j < 22 ? h - 1 - j : 22, in = 0;
        while (k < 22 && in < 22 && part[k][in] < 255) ++in;
        const unsigned *row = px ? (const unsigned *)(px + (unsigned)(y + j) * stride) : 0;
        unsigned flat = css_row(&bare_stops, y + j, 320);
        for (int i = 0; i < in; ++i) {
            if (!part[k][i]) continue;
            int l = x + i, r = x + w - 1 - i;
            scrub_row(canvas, (unsigned)part[k][i] << 24 | ((row ? row[l] : flat) & 0xffffffu), l, y + j, 1);
            scrub_row(canvas, (unsigned)part[k][i] << 24 | ((row ? row[r] : flat) & 0xffffffu), r, y + j, 1);
        }
        if (!row) scrub_row(canvas, 0xff000000u | flat, x + in, y + j, w - 2 * in);
    }
    if (px) bitmap_unlock_buffer(cover.blur);
    if (px)
        for (int j = 0; j < h;) { /* equal rows as one piece */
            int k = j < 22 ? j : h - 1 - j < 22 ? h - 1 - j : 22, in = 0, n = 1;
            while (k < 22 && in < 22 && part[k][in] < 255) ++in;
            if (k == 22) n = h - 44;
            blur_at(canvas, x + in, y + j, w - 2 * in, n, x + in, y + j);
            j += n;
        }
    stock_canvas_set_fill_color(canvas, fill);
}

/***************************************************************************************************
 * Pages
 **************************************************************************************************/

static int np_blur(void) { return np_has && cover.key; }
/* While neo_np_aside paints Now Playing off the screen: over this blur (0: a song with no cover), its cover left out. */
static int np_aside;
static void *np_aside_blur;
/* Now Playing's pages of words, its menu and the song's details, are 12% darker. */
static int np_words(void) {
    int at = st.np_slide ? widget_get_prop_int(st.np_slide, "value", 0) : 0;
    return at == 1 || at == 2;
}
/* The visualizers have the whole page: no bar, no times. */
static int np_music(void) { return st.np_slide && widget_get_prop_int(st.np_slide, "value", 0) == 3; }
static void np_veil(void *canvas, int x, int y, int w, int h) {
    if (!np_words()) return;
    stock_canvas_set_fill_color(canvas, 0x1f000000u);
    canvas_fill_rect(canvas, x, y, w, h);
}
#define TONE "_tone"
void neo_tone_set(void *win, int tone) { widget_set_prop_int(win, TONE, tone); }
static const stops_t *ground(void *win) {
    int tone = win ? widget_get_prop_int(win, TONE, TONE_PAGE) : TONE_PAGE;
    return &(tone == TONE_STATE ? state_stops : tone == TONE_KEYS ? keys_stops : page_stops)[ipod_light()];
}
void neo_ground_in(void *win, void *canvas, int x, int w, int y0, int y1) {
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    css_rows(canvas, ground(win), 320, x, w, y0, y1, 0);
    stock_canvas_set_fill_color(canvas, fill);
}
void neo_ground(void *win, void *canvas, int x, int w, int y0, int y1) {
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    css_rows(canvas, ground(win), 320, x, w, y0, y1, -I(win, W_Y));
    stock_canvas_set_fill_color(canvas, fill);
}
static void big_paint(void *canvas);
/* neo_page is about to lay a ground that takes every pixel of win, on the screen itself: the flat fill stock puts there first
 * would never be seen (Q2 Core 1.9.9). Pop-ups, the top line and a page on its way in or out keep it. */
int neo_page_covers(void *win, void *canvas) {
    void *wm = window_manager(), *lcd;
    if (!win || P(win, W_PARENT) != wm) return 0;
    lcd = P(canvas, CANVAS_LCD);
    return lcd && lcd == dither_lcd() && ((unsigned char *)canvas)[0xe] == 255 && !I(win, W_X) && I(win, W_Y) >= 0 &&
           I(win, W_W) == 375 && I(win, W_Y) + I(win, W_H) <= 320 && !tk_strcmp(widget_get_type(win), "window") &&
           !window_manager_is_animating(wm) && (!cf_ground_on(win) || coverflow_covers(win));
}
/* What lies behind a page's words, on the window win, under everything else it draws. */
void neo_page(void *win, void *canvas) {
    void *lcd = P(canvas, CANVAS_LCD);
    if (!lcd || tk_strcmp(widget_get_type(win), "window")) return;
    unsigned fill = (unsigned)I(lcd, LCD_FILL_COLOR);
    int h = I(win, W_H);
    if (cf_ground_on(win)) return; /* Cover Flow's frame is all of it */
    if (neo_big_page(win)) {
        big_paint(canvas);
        stock_canvas_set_fill_color(canvas, fill);
        return;
    }
    void *blur = win != st.np_win ? (void *)0 : np_aside ? np_aside_blur : np_blur() ? cover.blur : (void *)0;
    if (blur) {
        rect_t from = { 0, I(win, W_Y), 375, h }, to = { 0, 0, 375, h };
        canvas_draw_image(canvas, blur, &from, &to);
    } else
        css_rows(canvas, win == st.np_win ? &bare_stops : ground(win), 320, 0, I(win, W_W),
                 I(win, W_Y), I(win, W_Y) + h, -I(win, W_Y));
    if (win == st.np_win) np_veil(canvas, 0, 0, 375, h);
    stock_canvas_set_fill_color(canvas, fill);
    neo_pages_ground(win, canvas);
}

/* Home's pane, x, y its corner on the canvas: the blur with the cover and its words, or the row's picture with
 * its name, and what there is to say of it, under it. */
#define PANE_DROP 6 /* the picture and words under the approved pictures' places */
static int pane_blur;
/* The pane is about to turn: the top line's part of it takes the ground, and its words the ink, in the same frame. */
void neo_pane_turn(int covers) { pane_blur = covers && cover.key; }
void neo_pane(void *w, void *canvas, int x, int y, int covers, const char *icon, const char *name,
              const char *detail) {
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    int pw = 375 - HOME_SPLIT_W, light = ipod_light();
    covers = covers && cover.key;
    if (covers != pane_blur && !st.bar_timer) st.bar_timer = timer_add(bar_repaint, (void *)0, 0);
    pane_blur = covers;
    if (covers) {
        unsigned at, n;
        void *r = queue_now(&at, &n);
        blur_at(canvas, HOME_SPLIT_W, TOP, pw, 320 - TOP, x, y);
        paint_art(w, canvas, ART("shade_128"), x + 10, y + 22 + PANE_DROP);
        rect_t from = { 0, 0, COVER_HOME, COVER_HOME }, to = { x + 18, y + 30 + PANE_DROP, COVER_HOME, COVER_HOME };
        canvas_draw_image(canvas, cover.home, &from, &to);
        const char *title = now_tag(r, REC_TITLE), *artist = now_tag(r, REC_ARTIST);
        line(canvas, title, x + 18, y + 169 + PANE_DROP, 128, 24, 18, SEMI, WHITE, WORDS_LEFT);
        line(canvas, artist && *artist ? artist : "Unknown Artist", x + 18, y + 194 + PANE_DROP, 122, 22, 17, PLAIN,
             0xd9ffffffu, WORDS_LEFT);
    } else {
        char picture[48];
        css_rows(canvas, &state_stops[light], 320, x, pw, TOP, 320, y - TOP);
        tk_snprintf(picture, sizeof picture, ART("pane_%s_%c"), icon, light ? 'l' : 'd');
        paint_art(w, canvas, picture, x + 33, y + 40 + PANE_DROP);
        line(canvas, name, x, y + 148 + PANE_DROP, pw, 26, 20, SEMI, neo_ink(), WORDS_CENTRE);
        line(canvas, detail, x, y + 174 + PANE_DROP, pw, 22, 17, PLAIN, neo_ink2(), WORDS_CENTRE);
    }
    stock_canvas_set_fill_color(canvas, fill);
}

/***************************************************************************************************
 * The top line
 **************************************************************************************************/

/* The bar over the page in front (page), its title, the time and the battery: no fill of its own, only the
 * page's rows above the window. */
void *neo_bar_over;
int neo_bar_bare __attribute__((section(".scratch")));
void neo_bar(void *bar, void *canvas, void *page, unsigned battery) {
    static void *clock;
    if (goodbye_bar(canvas)) return;
    if (neo_bar_over) page = neo_bar_over;
    if (!clock) clock = widget_lookup(bar, "label_clock", 1);
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    int light = ipod_light(), np = page && page == st.np_win, home = page && home_menu(page) && !ipod_home(),
        dark = !light;
    unsigned ink = neo_ink(), ink_r = ink;
    if (np && land_bar(canvas, page, &ink)) /* a cover on its way here from Cover Flow */
        ink_r = ink, dark = ink == WHITE;
    else if (cf_ground_bar(canvas, page, &ink)) /* Cover Flow's own ground */
        ink_r = ink, dark = ink == WHITE;
    else if (recap_bar(canvas, page)) /* Recap's screens' */
        ink = ink_r = WHITE;
    else if (np && np_blur())
        blur_at(canvas, 0, 0, 375, TOP, 0, 0), ink = ink_r = WHITE;
    else if (np)
        css_rows(canvas, &bare_stops, 320, 0, 375, 0, TOP, 0), ink = ink_r = WHITE;
    else
        css_rows(canvas, ground(page), 320, 0, 375, 0, TOP, 0);
    if (np) np_veil(canvas, 0, 0, 375, TOP);
    if (home && pane_blur)
        blur_at(canvas, HOME_SPLIT_W, 0, 375 - HOME_SPLIT_W, TOP, HOME_SPLIT_W, 0), ink_r = WHITE;
    else if (home)
        css_rows(canvas, &state_stops[light], 320, HOME_SPLIT_W, 375 - HOME_SPLIT_W, 0, TOP, 0);
    int level = (int)(battery >> 3), right = 321;
    if (st.battery == 1) {
        char pct[8];
        tk_snprintf(pct, sizeof pct, "%d%%", level);
        right -= line(canvas, pct, right - 60, 9, 60, 22, 17, PLAIN_NUM, ink_r, WORDS_RIGHT);
    } else {
        int w = (18 * level + 50) / 100;
        paint_art(bar, canvas, ink_r == WHITE ? ART("batt_w") : dark ? ART("batt_d") : ART("batt_l"), 294, 13);
        rect_t r = { 297, 16, w < 2 ? 2 : w, 8 };
        for (int i = 0; i < 8; ++i)
            round_row(canvas, &r, r.w < 4 ? 0 : 2, i,
                      battery & 2 ? 0xff000000u | css_row(&charge_stops, i, 8) : ink_r);
        right = 294;
    }
    const unsigned *time = clock ? widget_get_text(clock) : (const unsigned *)0;
    int n = time ? (int)wide_len(time) : 0;
    if (home && st.battery == 1) /* over the panel there is no room for AM or PM beside a percentage */
        for (int i = 0; i < n; ++i)
            if (time[i] == ' ') n = i;
    int w = line_n(canvas, time, n, right - 9 - 100, 9, 100, 22, 17, CLOCK, ink_r, WORDS_RIGHT);
    if (st.bar_title && !neo_bar_bare) {
        int room = home ? HOME_SPLIT_W - 57 : right - 9 - w - (w ? 9 : 0) - 57;
        if (!home && w && label_width(canvas, st.bar_title, 17, SEMI) <= room + 5) room += 5; /* a hair too long: closer */
        label_line(canvas, st.bar_title, 57, 9, room, 22, 17, SEMI, ink, WORDS_LEFT);
    }
    if (home) pane_fade_painted(2, canvas);
    stock_canvas_set_fill_color(canvas, fill);
}

/***************************************************************************************************
 * Lists
 **************************************************************************************************/

#define THUMB 44
static int thumb_box(void *w) {
    return w && I(w, W_W) == THUMB && I(w, W_H) == THUMB && !tk_strcmp(widget_get_type(w), "image") &&
           window_of(w) != st.np_win; /* Now Playing's marks have the same box */
}
/* The soft edge under a row's small cover, or the tile's own where a song has none. */
void neo_thumb(void *w, void *canvas) {
    if (!P(canvas, CANVAS_LCD) || !thumb_box(w)) return;
    const char *image = widget_get_prop_str(w, "image", "");
    if (*image)
        paint_art(w, canvas,
                  tk_str_start_with(image, ART("tile")) || !tk_strcmp(image, "default_album_small") ? ART("shade_none")
                                                                                                  : ART("shade_44"),
                  -4, -4);
}
/* The covers of the rows on show and just past, each averaged down to its box once: stock's own draw picks
 * every other pixel. */
static struct {
    unsigned key, used;
    int side;
    void *frame;
} thumbs[24];
void neo_thumbs_drop(void) {
    for (unsigned i = 0; i < sizeof thumbs / sizeof *thumbs; ++i) thumbs[i].key = 0;
}
int neo_picture(void *w, void *canvas, const char *url, int x, int y, int side) {
    static const unsigned char at[4][4] = BITMAP_RGBA_AT;
    static unsigned uses;
    if (!tk_str_start_with(url, "file://")) return 0;
    unsigned key = (fnv(FNV_SEED, (const unsigned char *)url) + (unsigned)side) | 1, i = 0;
    for (unsigned k = 0; k < sizeof thumbs / sizeof *thumbs; ++k) {
        if (thumbs[k].key == key) {
            i = k;
            break;
        }
        if (thumbs[k].used < thumbs[i].used) i = k;
    }
    thumbs[i].used = ++uses;
    if (thumbs[i].key != key) {
        unsigned bitmap[64]; /* bitmap_t */
        memset(bitmap, 0, sizeof bitmap);
        thumbs[i].key = 0;
        if (widget_load_image(w, url, bitmap)) return 0; /* the copy stock just drew, if it did */
        unsigned bw = bitmap[0], bh = bitmap[1], format = ((unsigned short *)bitmap)[7] - 1u;
        if (thumbs[i].frame && thumbs[i].side != side) bitmap_destroy(thumbs[i].frame), thumbs[i].frame = (void *)0;
        if (!thumbs[i].frame) thumbs[i].frame = opaque_frame(side, side, LCD_BGRA8888);
        thumbs[i].side = side;
        const unsigned char *data = format < 4 && bw >= (unsigned)side && bh >= (unsigned)side && bw <= 8192 && bh <= 8192
                                        ? bitmap_lock_buffer_for_read(bitmap)
                                        : 0;
        if (!data) return 0;
        if (square(thumbs[i].frame, data, bitmap_get_line_length(bitmap), at[format], bw, bh, side)) thumbs[i].key = key;
        bitmap_unlock_buffer(bitmap);
        if (!thumbs[i].key) return 0;
    }
    rect_t from = { 0, 0, side, side }, to = { x, y, side, side };
    canvas_draw_image(canvas, thumbs[i].frame, &from, &to);
    return 1;
}
/* bm's w x h from its first pixel (RGBA8888) given corners of R: what is outside them shows the page. */
void neo_round_off(void *bm, int w, int h, int R) {
    unsigned *px = bm ? (unsigned *)bitmap_lock_buffer_for_write(bm) : 0;
    if (!px) return;
    unsigned line_px = bitmap_get_line_length(bm) / 4;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            if ((x >= R && x < w - R) || (y >= R && y < h - R)) continue;
            unsigned *p = px + (unsigned)y * line_px + (unsigned)x;
            *p = (*p & 0xffffffu) | (unsigned)(covered(x, y, (float)w, (float)h, (float)R) * 255 + .5f) << 24;
        }
    bitmap_unlock_buffer(bm);
    *(unsigned short *)((char *)bm + 0xc) &= 0xfffe; /* not BITMAP_FLAG_OPAQUE */
}
/* The picture in bitmap (a loaded bitmap_t) averaged down to fill w x h, the middle kept: a new bitmap, or 0. */
void *neo_fitted(void *bitmap, int w, int h) {
    static const unsigned char at[4][4] = BITMAP_RGBA_AT;
    unsigned bw = ((unsigned *)bitmap)[0], bh = ((unsigned *)bitmap)[1], format = ((unsigned short *)bitmap)[7] - 1u;
    if (format > 3 || !bw || !bh || bw > 8192 || bh > 8192) return 0;
    unsigned sw = bw, sh = bw * (unsigned)h / (unsigned)w;
    if (sh > bh) sh = bh, sw = bh * (unsigned)w / (unsigned)h;
    if (!sw || !sh) return 0;
    const unsigned char *data = bitmap_lock_buffer_for_read(bitmap);
    if (!data) return 0;
    unsigned stride = bitmap_get_line_length(bitmap);
    void *bm = bitmap_create_ex((unsigned)w, (unsigned)h, (unsigned)w * 4, 1 /* RGBA8888 */);
    unsigned *px = bm ? (unsigned *)bitmap_lock_buffer_for_write(bm) : 0;
    if (px) {
        box_filter(data + (bh - sh) / 2 * stride + (bw - sw) / 2 * 4, stride, at[format], sw, sh, px,
                   (int)(bitmap_get_line_length(bm) / 4), w, h, 0);
        bitmap_unlock_buffer(bm);
    }
    bitmap_unlock_buffer(bitmap);
    if (bm && !px) bitmap_destroy(bm), bm = (void *)0;
    return bm;
}
static const unsigned char bar_tall[3] = { 12, 21, 15 };
void neo_bars(void *canvas, int x, int y) {
    for (int j = 0; j < THUMB; ++j) scrub_row(canvas, 0x80000000u, x, y + j, THUMB);
    for (int i = 0; i < 3; ++i) pill(canvas, x + 11 + 8 * i, y + 33 - bar_tall[i], 5, bar_tall[i], 0, 255);
}
/* Up Next's, in the colour argb, standing on y. */
void neo_bars_in(void *canvas, int x, int y, unsigned argb) {
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < bar_tall[i]; ++j)
            for (int k = 0; k < 5; ++k) {
                unsigned a = (unsigned)(covered_at((float)k, (float)j, 5, bar_tall[i], 2) * 255 + .5f);
                if (a) scrub_row(canvas, a << 24 | (argb & 0xffffffu), x + 8 * i + k, y - bar_tall[i] + j, 1);
            }
    stock_canvas_set_fill_color(canvas, fill);
}
/* Over what stock drew in w: the averaged cover, and the three bars on the playing song's. */
void neo_thumb_paint(void *w, void *canvas) {
    if (!P(canvas, CANVAS_LCD) || !thumb_box(w)) return;
    neo_picture(w, canvas, widget_get_prop_str(w, "image", ""), 0, 0, THUMB);
    if (widget_get_prop_int(w, "_now", 0) != 1 && !neo_now_cover(w)) return;
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    neo_bars(canvas, 0, 0);
    stock_canvas_set_fill_color(canvas, fill);
}
/* The Library's first row: the Search field and the round Shuffle button; on: the one the wheel is on, 0 or 1, lit.
 * words: neither's shape nor its unlit sign, for the row's pictures (rowpics.c): a block on its way passes over the shapes, which stay where
 * they are (neo_library_under), and under the words. */
void neo_library(void *w, void *canvas, int on, int words) {
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    int light = ipod_light();
    rect_t field = { LIB_FIELD_X, LIB_TOP_Y, LIB_FIELD_W, LIB_TOP_H },
           round = { LIB_ROUND_X, LIB_TOP_Y, LIB_TOP_H, LIB_TOP_H };
    if (on == 0) {
        if (!words) neo_lit(canvas, &field, LIB_TOP_H / 2, 0);
        neo_icon(w, canvas, "i_search_18", field.x + 12, field.y + 8, neo_on());
    } else if (!words)
        paint_art(w, canvas, light ? ART("field_l") : ART("field_d"), field.x - 2, field.y - 2);
    line(canvas, "Search", field.x + 38, field.y, field.w - 48, field.h, 17, PLAIN, on == 0 ? neo_on() : neo_ink2(),
         WORDS_LEFT);
    if (on == 1) {
        if (!words) neo_lit(canvas, &round, LIB_TOP_H / 2, 0);
        neo_icon(w, canvas, "i_shuf_20", round.x + 7, round.y + 7, neo_on());
    } else if (!words)
        paint_art(w, canvas, light ? ART("round_l") : ART("round_d"), round.x - 3, round.y - 3);
    stock_canvas_set_fill_color(canvas, fill);
}
/* ... their shapes, each with its sign, the row's top at y: under the block that is on its way. */
void neo_library_under(void *w, void *canvas, int y) {
    int light = ipod_light();
    paint_art(w, canvas, light ? ART("field_l") : ART("field_d"), LIB_FIELD_X - 2, y + LIB_TOP_Y - 2);
    paint_art(w, canvas, light ? ART("round_l") : ART("round_d"), LIB_ROUND_X - 3, y + LIB_TOP_Y - 3);
}
/* Sort's mark at the right of Play All's row, white on the lit block. */
static void *sort_image;
static int sort_gone(void *image, void *event) {
    (void)event;
    if (image == sort_image) sort_image = (void *)0; /* its address may be another widget's next */
    return 0;
}
void neo_sort(void *image) {
    if (image && image != sort_image) widget_on(image, EVT_DESTROY, sort_gone, image);
    sort_image = image;
}
void neo_sort_paint(void *w, void *canvas) {
    if (!w || w != sort_image || !P(canvas, CANVAS_LCD)) return;
    neo_icon(w, canvas, "i_sort_24", (I(w, W_W) - 24) / 2, (I(w, W_H) - 24) / 2,
             painting_in(st.sel_accent) ? neo_on() : neo_ink());
}

void neo_rule(void *canvas, int y) {
    stock_canvas_set_fill_color(canvas, RGBA(ipod_light() ? 0xdfe1e6 : 0x2c2f36));
    canvas_fill_rect(canvas, 32, y, 311, 1);
}
void neo_dot(void *canvas, int x, int y) {
    static const stops_t green = { 2, { 0, 100 }, { 0x6fdd8b, 0x1e9e4a } };
    pill(canvas, x, y, 9, 9, &green, 255);
}
/* What stock's emptied images and the settings' gray lines are drawn as: a switch at its column, a gray line. */
void neo_row_paint(void *w, void *canvas) {
    if (!w || !P(canvas, CANVAS_LCD)) return;
    int ww = I(w, W_W), h = I(w, W_H);
    if (ww == 50) {
        const char *image = widget_get_prop_str(w, "image", "");
        int v = widget_get_prop_int(w, "_swatch", 0);
        if (v) neo_swatch(canvas, 32 - I(w, W_X), 7, v - 1, painting_in(st.sel_accent));
        if (!tk_strcmp(image, "bt_refresh")) /* Scan Now's, while there is no scan */
            neo_icon(w, canvas, "i_upd_22", 318 - row_x(w, canvas), (h - 22) / 2,
                     painting_in(st.sel_accent) ? neo_on() : neo_ink2());
        if (tk_str_start_with(image, "search") && image[6] >= '0' && image[6] <= '7' && !image[7]) { /* a scan: it turns */
            static const char *const turn[] = { "i_upd_22",   "i_upd_22_1", "i_upd_22_2", "i_upd_22_3",
                                                "i_upd_22_4", "i_upd_22_5", "i_upd_22_6", "i_upd_22_7" };
            neo_icon(w, canvas, turn[('8' - image[6]) & 7], 318 - row_x(w, canvas), (h - 22) / 2,
                     painting_in(st.sel_accent) ? neo_on() : neo_ink2());
        }
        int on = !tk_strcmp(image, "switch_on") || !tk_strcmp(image, "gain_high");
        if (!on && tk_strcmp(image, "switch_off") && tk_strcmp(image, "gain_low")) return;
        neo_switch(canvas, row_x(w, canvas) > 200 ? 295 - row_x(w, canvas) : 1, (h - 27) / 2, on,
                   painting_in(st.sel_accent));
    } else if (ww == 375 && h == 52 && !tk_strcmp(widget_get_prop_str(w, "name", ""), "_clear_row")) {
        unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
        neo_rule(canvas, 6); /* over Clear Recent Searches */
        stock_canvas_set_fill_color(canvas, fill);
    } else if (ww == NEO_NOTE_W && widget_get_prop_int(w, "_note", 0)) {
        unsigned text[2 * LINE];
        const unsigned *s = widget_get_text(w);
        int n = 0, y = 1;
        while (s && s[n] && n < 2 * LINE) text[n] = s[n], ++n;
        for (int i = 0, from = 0; i <= n; ++i)
            if (i == n || text[i] == '\n') {
                line_n(canvas, text + from, i - from, 0, y, ww, 21, 17, NOTE, neo_ink2(), WORDS_LEFT);
                from = i + 1, y += 21;
            }
    }
}
/* A list's thin bar: x 366, 3.5 wide, y0 to y0 + len on the canvas. */
void neo_scroll(void *canvas, int x, int y, int len) { neo_scroll_in(canvas, x, y, len, neo_ink2() & 0xffffff, 153); }
/* ... in the colour c at the alpha a0. */
void neo_scroll_in(void *canvas, int x, int y, int len, unsigned c, int a0) {
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    static float cap[2][4]; /* a round end's two rows, worked out once: the other end's are the same, turned over */
    if (len > 3 && !cap[1][0])
        for (int i = 0; i < 8; ++i) cap[i >> 2][i & 3] = covered_at((float)(i & 3), (float)(i >> 2), 3.5f, 16, 1.75f);
    for (int j = 0; j < len; ++j) {
        if (len > 4 && j == 2) { /* between them each row is the same: three whole columns and half a one */
            stock_canvas_set_fill_color(canvas, (RGBA(c) & 0xffffffu) | (unsigned)a0 << 24);
            canvas_fill_rect(canvas, x, y + 2, 3, len - 4);
            stock_canvas_set_fill_color(canvas, (RGBA(c) & 0xffffffu) | (unsigned)(.5f * (float)a0 + .5f) << 24);
            canvas_fill_rect(canvas, x + 3, y + 2, 1, len - 4);
            j = len - 2;
        }
        for (int i = 0; i < 4; ++i) {
            float in = len > 3 ? cap[j < 2 ? j : len - 1 - j][i] : covered_at((float)i, (float)j, 3.5f, (float)len, 1.75f);
            unsigned a = (unsigned)(in * (float)a0 + .5f);
            if (a) scrub_row(canvas, a << 24 | c, x + i, y + j, 1);
        }
    }
    stock_canvas_set_fill_color(canvas, fill);
}

/***************************************************************************************************
 * Now Playing
 **************************************************************************************************/

static void *np_artist, *np_dots;
static char np_file[512]; /* the playing cover, as stock names it */
/* The page is up: its own labels. */
void neo_np_open(void *win) {
    np_artist = widget_lookup(win, "scrlabel_artist", 1);
    np_dots = widget_lookup(win, "slide_indicator1", 1);
}
unsigned neo_cover_key(void) { return cover.key; }
/* The playing cover's blur over x, y, w, h of the screen, or with has 0 the page of a song with no cover. */
void neo_blur(void *canvas, int has, int x, int y, int w, int h) {
    if (has && cover.key)
        blur_at(canvas, x, y, w, h, x, y);
    else
        css_rows(canvas, &bare_stops, 320, x, w, y, y + h, 0);
}
/* The cover neo_cover last made ready, at url, side px square into *frame; 0 when it can't be read. */
static int cover_side(void *w, const char *url, void **frame, int side) {
    static const unsigned char at[4][4] = BITMAP_RGBA_AT;
    unsigned bitmap[64]; /* bitmap_t */
    int ok = 0;
    memset(bitmap, 0, sizeof bitmap);
    if (widget_load_image(w, url, bitmap)) return 0;
    unsigned bw = bitmap[0], bh = bitmap[1], format = ((unsigned short *)bitmap)[7] - 1u;
    if (!*frame) *frame = opaque_frame(side, side, LCD_BGRA8888);
    const unsigned char *data =
        format < 4 && bw >= 8 && bh >= 8 && bw <= 8192 && bh <= 8192 ? bitmap_lock_buffer_for_read(bitmap) : 0;
    if (data) {
        ok = *frame && square(*frame, data, bitmap_get_line_length(bitmap), at[format], bw, bh, side);
        bitmap_unlock_buffer(bitmap);
    }
    widget_unload_image(w, bitmap);
    return ok;
}
/* The lock screen's cover, 120 px and its shadow; has 0: the no-cover tile. */
void neo_song_cover(void *w, void *canvas, const char *url, int has, int x, int y) {
    static struct {
        void *img;
        unsigned key;
    } kept;
    rect_t from = { 0, 0, 120, 120 }, to = { x, y, 120, 120 };
    paint_art(w, canvas, ART("shade_120"), x - 8, y - 8);
    if (has && kept.key != cover.key) kept.key = cover_side(w, url, &kept.img, 120) ? cover.key : 0;
    if (has && kept.key)
        canvas_draw_image(canvas, kept.img, &from, &to);
    else
        paint_art(w, canvas, ART("tile_120"), x, y);
}
/* The lock screen's time on black: 96 px, in the middle, its letters .045 em closer (HUGE holds .03 of it). */
void neo_big_time(void *canvas, const char *s, int y, int h) {
    unsigned to[LINE];
    float at[8];
    int n = wide(to, s);
    if (n > 7) n = 7;
    face_set(canvas, to, n, 96, HUGE);
    for (int i = 0; i <= n; ++i) at[i] = (i ? canvas_measure_text(canvas, to, (unsigned)i) : 0) - 1.44f * (float)i;
    for (int i = 0; i < n; ++i)
        line_n(canvas, to + i, 1, (int)((375 - at[n]) / 2 + at[i] + .5f), y, 96, h, 96, HUGE, WHITE, WORDS_LEFT);
}
/* The playing song's cover, or the no-cover tile, for a page that draws it itself (visualizer.c); neo_cover_key tells
 * one cover from the next. */
const char *neo_np_picture(void) { return np_blur() ? np_file : ART("tile_154"); }
/* The playing song's cover file, stock's placeholder's name for none. */
void neo_np_cover(const char *file) {
    tk_snprintf(np_file, sizeof np_file, "%s", file);
    np_has = tk_str_start_with(file, "file://") && neo_cover(st.np_cover, file);
    if (*widget_get_prop_str(st.np_cover, "image", "")) image_base_set_image(st.np_cover, "");
    widget_invalidate_force(st.np_win, (void *)0);
    if (!st.bar_timer) st.bar_timer = timer_add(bar_repaint, (void *)0, 0);
}
/* w's own drawing on Now Playing, under what stock draws in it. */
void neo_np_paint(void *w, void *canvas) {
    if (!st.np_win || !w || !P(canvas, CANVAS_LCD)) return;
    if (w == st.np_cover) {
        rect_t from = { 0, 0, COVER_NP, COVER_NP };
        if (np_aside) {
            if (np_aside_blur) paint_art(w, canvas, ART("shade_154"), -8, -8);
            return;
        }
        if (!np_blur()) {
            paint_art(w, canvas, ART("tile_154"), 0, 0);
            return;
        }
        paint_art(w, canvas, ART("shade_154"), -8, -8);
        canvas_draw_image(canvas, cover.np, &from, &from);
    } else if (w == st.np_title) { /* the box the three share: title, artist, album */
        const unsigned *s = widget_get_text(w);
        int n = s ? (int)wide_len(s) : 0, y = 2, ww = I(w, W_W), next = n;
        if (n > LINE) n = LINE;
        int first = n ? broken(canvas, s, n, ww, 19, TIGHT, &next) : 0;
        if (n) line_n(canvas, s, first, 0, y, ww, 25, 19, TIGHT, WHITE, WORDS_LEFT), y += 25;
        if (n && next < n)
            line_n(canvas, s + next, n - next, 0, y, ww, 25, 19, TIGHT, WHITE, WORDS_LEFT), y += 25;
        label_line(canvas, np_artist, 0, y + 5, ww, 23, 17, PLAIN, 0xe6ffffffu, WORDS_LEFT);
        label_line(canvas, st.np_album, 0, y + 28, ww, 23, 17, PLAIN, 0xccffffffu, WORDS_LEFT);
    } else if (w == st.np_elapsed) {
        if (np_music() || neo_message_up()) return;
        /* the box the three share: elapsed, "2 of 185", left */
#ifdef NP_FAKE /* the emulator's only (build.py Q2_NP_FAKE): it plays nothing, so the picture's own times */
        int ww = I(w, W_W), a = line(canvas, "1:24", 0, 0, 90, 22, 17, SEMI_NUM, WHITE, WORDS_LEFT),
            b = line(canvas, "-2:16", ww - 90, 0, 90, 22, 17, SEMI_NUM, WHITE, WORDS_RIGHT),
#else
        int ww = I(w, W_W), a = label_line(canvas, w, 0, 0, 90, 22, 17, SEMI_NUM, WHITE, WORDS_LEFT),
            b = label_line(canvas, st.np_remain, ww - 90, 0, 90, 22, 17, SEMI_NUM, WHITE, WORDS_RIGHT),
#endif
            m = label_width(canvas, st.np_pos, 17, PLAIN_NUM);
        label_line(canvas, st.np_pos, a + (ww - a - b - m) / 2, 0, ww - a - b, 22, 17, PLAIN_NUM, 0xd9ffffffu,
                   WORDS_LEFT);
    } else if (w == np_dots && st.np_slide) {
        int n = (int)widget_count_children(st.np_slide), on = widget_get_prop_int(st.np_slide, "value", 0),
            x = (I(w, W_W) - (17 * n - 9) + 1) / 2;
        for (int i = 0; i < n; ++i)
            paint_art(w, canvas, i == on ? ART("dot1") : ART("dot0"), x + 17 * i, 1);
    }
}
/* Now Playing's page win as it will stand, its cover left out, into to (the screen's pixels, all of them); the cover
 * into front, COVER_NP square and packed, red low. ready: the player has the song's cover, so it is ours; else front
 * comes in with the album's from Cover Flow, 160 px square, if has. x, y the cover's place on the screen. 0: it can't
 * be painted. */
int neo_np_aside(void *win, int ready, int has, int x, int y, unsigned *to, unsigned *front) {
    static const unsigned char order[4] = { 0, 1, 2, 3 };
    int own = ready && np_blur(), none = ready ? !own : !has, wy = I(win, W_Y);
    void *made = !own && !none ? opaque_frame(375, 320, LCD_BGRA8888) : (void *)0;
    unsigned *small = made ? calloc(COVER_NP * COVER_NP, 4) : (unsigned *)0;
    if (made && !blur_make(made, (const unsigned char *)front, 160 * 4, order, 160, 160)) none = 1;
    void *c = none || own || small ? canvas_offline_create(375, 320, LCD_BGRA8888) : (void *)0;
    const unsigned *fb = (void *)0;
    if (c) {
        np_aside = 1, np_aside_blur = own ? cover.blur : none ? (void *)0 : made;
        canvas_offline_begin_draw(c);
        widget_layout(win);
        widget_paint(win, c);
        canvas_offline_end_draw(c);
        fb = offline_pixels(c);
        const unsigned *blur = np_aside_blur ? (const unsigned *)bitmap_lock_buffer_for_read(np_aside_blur) : (void *)0;
        unsigned line_px = blur ? bitmap_get_line_length(np_aside_blur) / 4 : 0;
        for (int j = 0; fb && j < 320; ++j) /* over the window, the top line's rows */
            for (int i = 0; i < 375; ++i)
                to[j * 375 + i] = 0xff000000u | (j >= wy ? fb[j * 375 + i]
                                                 : blur  ? blur[(unsigned)j * line_px + (unsigned)i]
                                                         : css_row(&bare_stops, j, 320));
        if (blur) bitmap_unlock_buffer(np_aside_blur);
        np_aside = 0, np_aside_blur = (void *)0;
    }
    const unsigned *from = (void *)0;
    unsigned step = 375;
    if (fb && none) { /* the no-cover tile, as it will lie on the page */
        canvas_offline_begin_draw(c);
        paint_art(win, c, ART("tile_154"), x, y);
        canvas_offline_end_draw(c);
        from = fb + y * 375 + x;
    } else if (fb && own)
        from = (const unsigned *)bitmap_lock_buffer_for_read(cover.np), step = bitmap_get_line_length(cover.np) / 4;
    else if (fb) {
        box_filter((const unsigned char *)front, 160 * 4, order, 160, 160, small, COVER_NP, COVER_NP, COVER_NP, 0);
        memcpy(front, small, COVER_NP * COVER_NP * 4);
    }
    for (unsigned j = 0; from && j < COVER_NP; ++j)
        for (unsigned i = 0; i < COVER_NP; ++i) {
            unsigned p = from[j * step + i];
            front[j * COVER_NP + i] = 0xff000000u | (p & 0xff00u) | (p >> 16 & 255) | (p & 255) << 16;
        }
    if (from && own) bitmap_unlock_buffer(cover.np);
    if (c) canvas_offline_destroy(c);
    if (made) bitmap_destroy(made);
    free(small);
    return fb != (void *)0;
}
/* Its bar at y: on of w columns played; held: a scrub has it, and a mark shows where. */
void neo_np_bar(void *canvas, int y, int w, int on, int held) {
    if (np_music() || neo_message_up()) return;
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
#ifdef NP_FAKE
    on = 121;
#endif
    pill(canvas, 0, y, w, NP_BAR_IPOD, 0, 66);
    if (on > 0) pill(canvas, 0, y, on < NP_BAR_IPOD ? NP_BAR_IPOD : on, NP_BAR_IPOD, &played_stops, 255);
    if (held) {
        int x = on - 9 < 0 ? 0 : on + 9 > w ? w - 18 : on - 9;
        pill(canvas, x, y - 4, 18, 18, &played_stops, 255);
    }
    stock_canvas_set_fill_color(canvas, fill);
}

/* Each UI pass: to and from the pages of words, all of it is drawn again. */
void neo_np_poll(void) {
    static int was;
    int now = !st.np_win ? 0 : np_music() ? 2 : np_words();
    if (now == was) return;
    was = now;
    if (!st.np_win) return;
    if (st.np_slider) widget_set_sensitive(st.np_slider, now != 2);
    widget_invalidate_force(st.np_win, (void *)0);
    if (!st.bar_timer) st.bar_timer = timer_add(bar_repaint, (void *)0, 0);
}

/* The volume, on glass: over Now Playing's bar and times (over 1), on the lock screen (2) over its slider, over any
 * other page where a message goes, light or dark as that page is. */
void neo_volume(void *top, void *canvas, int level, int over) {
    int y = over == 2 ? 233 : over ? 222 : 246, w = 206 * level / 100, light = !over && neo_page_light(neo_page_under());
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR), ink = light ? 0xff111214u : WHITE;
    char s[8];
    if (over == 1) { /* what the bar and the times lie on */
        if (np_blur())
            blur_at(canvas, 0, y - 1, 375, 50, 0, y - 1);
        else
            css_rows(canvas, &bare_stops, 320, 0, 375, y - 1, y + 49, 0);
        np_veil(canvas, 0, y - 1, 375, 50);
        neo_box(canvas, 24, y, 327, 48, 24, NB_GLASS);
    } else if (over == 2)
        neo_glass(canvas, 24, y - 2, 327, 52, 26, 0);
    else
        neo_glass(canvas, 24, y, 327, 48, 24, light);
    neo_icon(top, canvas, "i_spk_24", 40, y + 12, ink);
    if (light)
        neo_level(canvas, 76, y + 19, 206, 10, w && w < 10 ? 10 : w, 0);
    else {
        pill(canvas, 76, y + 19, 206, 10, 0, 66);
        if (w) pill(canvas, 76, y + 19, w < 10 ? 10 : w, 10, &played_stops, 255);
    }
    tk_snprintf(s, sizeof s, "%d%%", level);
    line(canvas, s, 290, y + 13, 50, 22, 17, SEMI_NUM, ink, WORDS_LEFT);
    stock_canvas_set_fill_color(canvas, fill);
}

/* Enlarged Album Art: the cover nearly as high as the screen, on its own blur, nothing else. Stock's page and its taps;
 * its picture and the song's name on it are hidden. */
#define COVER_BIG 292
static struct {
    void *win, *cover;
    unsigned key;
} big __attribute__((section(".scratch")));
static void big_make(void) { big.key = np_blur() && cover_side(big.win, np_file, &big.cover, COVER_BIG) ? cover.key : 0; }
static int big_gone(void *ctx, void *event) {
    if (big.win == ctx) big.win = (void *)0;
    return 0;
}
void neo_big_open(void *win) {
    static const char *const old[] = { "img_bigcover", "view_shade", "scrlabel_title" };
    for (int i = 0; i < 3; ++i) {
        void *w = widget_lookup(win, old[i], 1);
        if (w) widget_set_visible(w, 0, 0);
    }
    big.win = win;
    widget_on(win, EVT_DESTROY, big_gone, win);
    big_make();
}
int neo_big_page(void *win) { return win && win == big.win; }
/* Each UI pass: the next song's cover. */
void neo_big_poll(void) {
    static unsigned was;
    unsigned key = np_blur() ? cover.key : 0;
    if (!big.win || key == was) {
        was = key;
        return;
    }
    was = key;
    big_make();
    widget_invalidate_force(big.win, (void *)0);
}
static void big_paint(void *canvas) {
    rect_t from = { 0, 0, COVER_BIG, COVER_BIG }, to = { 42, 14, COVER_BIG, COVER_BIG };
    if (np_blur())
        blur_at(canvas, 0, 0, 375, 320, 0, 0);
    else
        css_rows(canvas, &bare_stops, 320, 0, 375, 0, 320, 0);
    neo_box(canvas, to.x, to.y, to.w, to.h, 0, NB_COVER);
    if (big.key && big.key == cover.key)
        canvas_draw_image(canvas, big.cover, &from, &to);
    else
        paint_art(big.win, canvas, ART("tile_292"), to.x, to.y);
}

/***************************************************************************************************
 * Home's greeting
 **************************************************************************************************/

/* Home's title, the first of these that fits the moment; chosen as Home opens, not while it is up. */
static const char *greeting = "Q2 Core";
void neo_greet(void) {
    int buf[11];
    const int *tm = clock_now(buf); /* seconds, minutes, hour, day, month from 0, year from 1900, weekday */
    if (!tm || tm[5] < 125) {
        greeting = "Q2 Core";
        return;
    }
    /* the day Home was last opened, written once a day; three days on, it welcomes back for its first minutes */
    static int last = -1;
    static unsigned back_at;
    int day = (int)(time((void *)0) / 86400);
    if (last < 0) last = config_value("IPOD", "LASTDAY", 1 << 20, 0);
    if (day != last) {
        char s[12];
        if (last && day - last >= 3) back_at = (unsigned)time_now_ms() | 1;
        last = day;
        tk_snprintf(s, sizeof s, "%d", day);
        toolsWriteConfig("/mnt/data/config.ini", "IPOD", "LASTDAY", s);
    }
    if (back_at && (unsigned)time_now_ms() + 1 - back_at > 300000) back_at = 0; /* + 1: | 1 may be ahead */
    int hour = tm[2];
    greeting = tm[4] == 11 && tm[3] == 25   ? "Merry Christmas"
               : tm[4] == 0 && tm[3] == 1   ? "Happy New Year"
               : back_at                    ? "Welcome Back"
               : tm[6] == 5 && hour >= 17   ? "Happy Friday"
               : hour < 5                   ? "Up Late?"
               : hour < 12                  ? "Good Morning"
               : hour < 17                  ? "Good Afternoon"
               : hour < 22                  ? "Good Evening"
                                            : "Good Night";
}
const char *neo_greeting(void) { return greeting; }
