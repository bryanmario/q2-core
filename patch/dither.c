/* The screen takes 16-bit colour: 32 levels of red and blue, 64 of green. Stock hands it 24-bit pixels
 * and the last bits are dropped, so a soft gradient came out in bands (Q2 Core 1.9.0; photos of
 * Now Playing and Home show it). Here the frame's new pixels are brought to those levels before it is shown,
 * the part between two levels as a fine pattern of the two, too small to see: no band, no colour lost.
 * The low bits come out 0, so a pixel done twice stays as it is (dither_px), and what is dropped is nothing. */
#include "navigation.h"
#include "dither.h"

static struct {
    int (*end)(void *); /* the lcd's own end_frame */
    void *lcd;
} dt __attribute__((section(".scratch")));
int np_fade_frame(unsigned *fb, int x, int y, int w, int h); /* np_fade.c */
int pane_fade_frame(unsigned *fb, int x, int y, int w, int h, int *rects); /* pane_fade.c */
void *dither_lcd(void);
void *dither_lcd(void) { return dt.lcd; } /* the screen's own lcd, once it has painted */

static int dither_end(void *lcd) {
    unsigned *fb = P(lcd, LCD_OFFLINE_FB);
    int w = I(lcd, LCD_W), h = I(lcd, LCD_H), x = I(lcd, LCD_DIRTY), y = I(lcd, LCD_DIRTY + 4),
        x1 = x + I(lcd, LCD_DIRTY + 8), y1 = y + I(lcd, LCD_DIRTY + 12);
    x = x < 0 ? 0 : x, y = y < 0 ? 0 : y;
    x1 = x1 > w ? w : x1, y1 = y1 > h ? h : y1;
    if (fb && I(lcd, LCD_LINE_LENGTH) == 4 * w && x1 > x && y1 > y && !np_fade_frame(fb, x, y, x1 - x, y1 - y) &&
        !pane_fade_frame(fb, x, y, x1 - x, y1 - y, P(lcd, LCD_DIRTY_RECTS)))
        dither_rows(fb + y * w + x, (unsigned)w, x, y, x1 - x, y1 - y);
    return dt.end(lcd);
}
/* Stock's turn of the frame to the way the panel is mounted (0x6e4ee0) calls memcpy for every pixel, across the panel's
 * lines: as much time as painting a page. The same pixels, line by line of the panel. */
int ringnav_rotate(void *to, void *from, const rect_t *r, int dx, int dy, int turn);
int ringnav_rotate(void *to, void *from, const rect_t *r, int dx, int dy, int turn) {
    if ((turn != 90 && turn != 270) || r->w <= 0 || r->h <= 0 || bitmap_get_bpp(to) != 4 || bitmap_get_bpp(from) != 4)
        return stock_rotate_trampoline(to, from, r, dx, dy, turn);
    int tl = (int)bitmap_get_physical_line_length(to), fl = (int)bitmap_get_physical_line_length(from), h = r->h;
    char *t = (char *)bitmap_lock_buffer_for_write(to);
    const unsigned char *f = bitmap_lock_buffer_for_read(from);
    if (!t || !f) return 16; /* RET_FAIL's place here, as stock's */
    t += dy * tl + dx * 4;
    f += r->y * fl + (r->x + (turn == 90 ? r->w - 1 : 0)) * 4;
    int back = turn == 90 ? -4 : 4;
    if (turn == 270) t -= (h - 1) * 4, f += (h - 1) * fl, fl = -fl; /* the panel's line from its left end */
    for (int i = 0; i < r->w; ++i, t += tl, f += back) {
        unsigned *d = (unsigned *)(void *)t, *end = d + h;
        const unsigned char *s = f;
        for (; d + 4 <= end; d += 4) {
            unsigned a = *(const unsigned *)(const void *)s, b = *(const unsigned *)(const void *)(s + fl);
            s += 2 * fl;
            unsigned c = *(const unsigned *)(const void *)s, e = *(const unsigned *)(const void *)(s + fl);
            s += 2 * fl;
            d[0] = a, d[1] = b, d[2] = c, d[3] = e;
        }
        for (; d < end; ++d, s += fl) *d = *(const unsigned *)(const void *)s;
    }
    bitmap_unlock_buffer(to);
    bitmap_unlock_buffer(from);
    return 0;
}
/* ringnav_paint, before Night Shift's own: that one then wraps this, and its colours are the ones brought down. */
void dither_paint(void *canvas) {
    if (dt.lcd) return;
    void *lcd = canvas ? P(canvas, CANVAS_LCD) : 0;
    if (!lcd || I(lcd, LCD_DRAW_MODE) != LCD_DRAW_NORMAL || I(lcd, LCD_FORMAT) != LCD_BGRA8888 || !P(lcd, LCD_END_FRAME))
        return;
    dt.end = (int (*)(void *))P(lcd, LCD_END_FRAME);
    P(lcd, LCD_END_FRAME) = (void *)dither_end;
    dt.lcd = lcd;
}
