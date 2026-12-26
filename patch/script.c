/* Per-script display: which face draws which characters, what happens where a face lacks them,
 * and the per-character rules other files ask about (peq.h's script.c heading: script_cjk,
 * script_upper). The build's half is tools/build.py's font block: the faces' ranges, and the
 * letters stock's font gains. Not here: sorting, letter groups, lyric search folding and the UI's
 * own language (docs/internals.md#themes, Scripts). */
#include "navigation.h"

#define WEIGHT_PROP "_q2_bold_fallback"

/* Retain a theme's bold intent when its selected face falls back to stock's full Unicode font.
 * Shared by Cover Flow captions, its track panel, themed rows and Now Playing titles. */
void font_weight_mark(void *w, int bold) {
    bold = bold != 0;
    if (w && widget_get_prop_int(w, WEIGHT_PROP, 0) != bold)
        widget_set_prop_int(w, WEIGHT_PROP, bold);
}

/* The existing border hook runs after native self painting. Repeat only marked labels' own
 * foreground one pixel right, keeping their native shaping, marquee, clip and style. Calling
 * the vtable self painter does not dispatch paint events or re-enter border painting. */
void font_weight_paint(void *w, void *canvas) {
    if (!w || !canvas || !widget_get_prop_int(w, WEIGHT_PROP, 0)) return;
    const unsigned *text = widget_get_text(w);
    if (!text || !*text) return;
    canvas_translate(canvas, 1, 0);
    widget_vtable_on_paint_self(w, canvas);
    canvas_translate(canvas, -1, 0); /* restore even when the native painter returns an error */
}

static const unsigned short neo_ranges[] = NEO_RANGES; /* both weights' cmap */

/* 1 iff every character of c (n < 0: up to the NUL; NULL has none) is in face's cmap. */
static int face_has(int face, const unsigned *c, int n) {
    unsigned k = sizeof neo_ranges / sizeof *neo_ranges;
    if (face == FONT_DEFAULT) return 1;
    if (!c) return 0;
    for (; n < 0 ? *c : n; ++c, --n) {
        unsigned i = 0;
        while (i < k && (*c < neo_ranges[i] || *c > neo_ranges[i + 1])) i += 2;
        if (i >= k) return 0;
    }
    return 1;
}

/* Stock's default.ttf standing in for Inter: that much of the px gives the same capitals, their cap
 * heights' ratio (test_ipod; stock's cap 183 of 299, Inter's 1490 of 2048), so a CJK name sits
 * level with the names beside it. */
#define FACE_FALLBACK_PCT 119
static int fallback_px(int px) { return (px * FACE_FALLBACK_PCT + 50) / 100; }

/* The FONT_* to draw s (n as face_has) in for a theme's face: face where it has every character,
 * else stock's, which has CJK, at fallback_px of *px unless px is 0. */
int script_face(int face, const unsigned *s, int n, int *px) {
    if (face_has(face, s, n)) return face;
    if (px) *px = fallback_px(*px);
    return FONT_DEFAULT;
}

/* Canvas text in Inter Semibold (theme_face) or Regular (text_face) where they have the characters,
 * else the system font at the fallback's px (draw_centred). */
const char *theme_face(const unsigned *s, int n, int *px) {
    return script_face(FONT_SEMIBOLD, s, n, px) ? "neo" : (const char *)0;
}
const char *text_face(const unsigned *s, int n, int *px) {
    return script_face(FONT_TEXT, s, n, px) ? "neo-text" : (const char *)0;
}
