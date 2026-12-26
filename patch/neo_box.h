#ifndef Q2_NEO_BOX_H
#define Q2_NEO_BOX_H
/* Neo's boxes, marks and inks (neo.c), for every file that draws. After peq.h (rect_t). A colour is 0xAARRGGBB. */
/* A label's colours that are not the page's inks (neo_text), beside NEO_RED_INK and NEO_AT_INK */
#define NEO_CF_INK 0xfff30ff3u    /* cf_ground_ink: Cover Flow's words */
#define NEO_WHITE_INK 0xfff40ff4u /* white in either half */

#define WORDS_CENTRE 1
#define WORDS_LEFT 2
#define WORDS_RIGHT 3
unsigned neo_ink(void), neo_ink2(void); /* a page's words and its quieter ones, 0xAARRGGBB */
void neo_lit(void *canvas, const rect_t *r, int R, int white), neo_lit_row(void *canvas, const rect_t *r, int R, int white, int red);
enum { /* neo_box's kinds, below 32 */
    NB_LIT,
    NB_LIFT,  /* a row picked up to move */
    NB_ACC,   /* a bar's filled part */
    NB_WHITE, /* the lit block on a blurred page */
    NB_BTN,
    NB_KEY2, /* a keyboard's side keys */
    NB_WELL,
    NB_FIELD,
    NB_FIELD_ON,
    NB_PANEL, /* a pop-up */
    NB_FRAME,
    NB_KNOB,
    NB_KNOB_DARK,
    NB_KNOB_ON,
    NB_RED,
    NB_QUIET,
    NB_SW_ON,
    NB_SW_LIT,
    NB_TOAST,
    NB_GLASS,
    NB_SLIDE,
    NB_POP, /* the hold menu over a blur */
    NB_TRACK,
    NB_PLAYED,
    NB_COVER,
    NB_PANE_LIGHT, /* a pop-up's glass with nothing behind it to blur */
    NB_PANE_DARK
};
void neo_box(void *canvas, int x, int y, int w, int h, int R, int kind);
void neo_switch(void *canvas, int x, int y, int on, int lit);
void neo_level(void *canvas, int x, int y, int w, int h, int on, int knob);
void neo_icon(void *w, void *canvas, const char *name, int x, int y, unsigned argb);
int neo_dark_word(void);                          /* the accent takes dark words */
void neo_lit_red(int red);
unsigned neo_on(void), neo_at(void), neo_red(void); /* on the lit block; the accent, and red, as words */
unsigned neo_tone(int k);                         /* the accent's top, body, foot */
#endif
