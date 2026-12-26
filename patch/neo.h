#ifndef Q2_NEO_H
#define Q2_NEO_H
/* What Neo's pages draw with: neo.c's words, gradients and pictures, for the files that draw a page of their own.
 * A colour is 0xAARRGGBB and final; x, y are the canvas's. After offsets.inc and peq.h, or navigation.h. */
#include "neo_box.h"

#define TOP 36 /* the top line's rows, the window's first row on the screen */
#define WHITE 0xffffffffu
#define ART(name) "classic_light_neo_" name

enum { /* faces */
    SEMI,
    PLAIN, /* odd: the plain weight */
    SEMI_NUM,
    PLAIN_NUM,
    TIGHT, /* Now Playing's title */
    CLOCK,
    HUGE,  /* the lock screen's time */
    NOTE   /* a setting's gray line */
};
/* s in x, y, w, h at px, cut with dots where it is too long; its width. */
int neo_line(void *canvas, const char *s, int x, int y, int w, int h, int px, int face, unsigned color, int align);
int neo_wide_line(void *canvas, const unsigned *s, int x, int y, int w, int h, int px, int face, unsigned color,
                  int align);
/* s over at most two lines of h, centred, its first the longer; how many. */
int neo_lines(void *canvas, const char *s, int x, int y, int w, int h, int px, int face, unsigned color);
int neo_block(void *canvas, const char *s, int x, int y, int w, int h, int px, int face, unsigned color, int *widest);
void neo_glass_ground(void *canvas, int x, int y, int w, int h);
float neo_covered(int x, int y, int w, int h, int R); /* how much of the pixel a box with corners of R covers */
void neo_round_off(void *bm, int w, int h, int R); /* a picture's corners, in its own bitmap */
void *neo_fitted(void *bitmap, int w, int h);      /* a loaded picture averaged down to fill w x h; a new bitmap */
/* neo_glass.c: a pop-up's glass, light or dark as the page behind it is (neo_page_light); its words' colour */
unsigned neo_glass(void *canvas, int x, int y, int w, int h, int R, int light);
int neo_lens(void *canvas, int w, int h, int again); /* the lock screen slider's clear glass, bent at its rim */
int neo_page_light(void *win), neo_message_up(void);
void *neo_page_under(void);

enum { TONE_PAGE, TONE_STATE, TONE_KEYS }; /* a page's gradient: a list's, a status page's, the keyboard's */
void neo_tone_set(void *win, int tone);
/* The page win's gradient over x, w, screen rows y0 to y1. */
void neo_ground(void *win, void *canvas, int x, int w, int y0, int y1);
void neo_ground_in(void *win, void *canvas, int x, int w, int y0, int y1); /* ... whose rows are the canvas's: a window that slides */
/* The middle of the picture at url, side px square; w any widget. 0 when there is none to draw. */
int neo_picture(void *w, void *canvas, const char *url, int x, int y, int side);
int neo_cover(void *w, const char *url); /* the playing cover's pictures made ready; 0: there is none */
const char *neo_np_picture(void);         /* Now Playing's, or the no-cover tile */
unsigned neo_cover_key(void);            /* ... which one they are */
void neo_blur(void *canvas, int has, int x, int y, int w, int h);
void neo_song_cover(void *w, void *canvas, const char *url, int has, int x, int y);
#define NEO_NP_SIDE 154 /* Now Playing's cover */
int neo_np_aside(void *win, int ready, int has, int x, int y, unsigned *to, unsigned *front);
int land_bar(void *canvas, void *page, unsigned *ink); /* coverflow_land.c */
const unsigned *offline_pixels(void *canvas);          /* coverflow.c */
void neo_big_time(void *canvas, const char *s, int y, int h);
void neo_bars(void *canvas, int x, int y); /* the playing song's, on its 44 px cover at x, y */
void neo_rule(void *canvas, int y);       /* the line between a page's groups */
void neo_dot(void *canvas, int x, int y); /* a connected device's */

/* A status page's picture (an orb), its words and, for a job, its bar: part of 1000, or NEO_NO_TOTAL while there is
 * nothing to measure against. The canvas's first row is the screen's row top. */
#define NEO_STATE (-1)    /* no job: the bigger orb over two lines */
#define NEO_NO_TOTAL (-2)
#define NEO_JOB_OVER (-3) /* a job's page once it is done: nothing goes on in the background */
void neo_state(void *w, void *canvas, const char *orb, const char *title, const char *line, int part, int top);

unsigned neo_light_of(const unsigned *v); /* a colour's light, 65535 for white; v in 1/256ths of a level */
void neo_panel_head(void **head, const unsigned *tex, int side, int x, int y, int w, int h, int r); /* 2: still, turning */

/* folder_count.c: how many entries a folder in Files would list; any more than FC_MOST aren't counted */
#define FC_MOST 5000
#define FC_UNREAD (-1)
int folder_count(const char *path), folder_count_fresh(const char *path);
void folder_count_again(const char *path), folder_counts_drop(void);
unsigned folder_counts_made(void);

#define NEO_OWN_ROWS "_own_rows" /* on a list_view: its rows keep their own heights, this many px where they have none */
#define NEO_HEAD "_head"         /* on a row: what of its top (a line, a group's name) stays out of the lit block */
extern void *neo_bar_over;       /* the window over the top line that paints it itself */
extern int neo_bar_bare;         /* ... with no title */
void neo_edit(void *edit, int margin, int px, int hint); /* classic_pages.c */
void neo_field(void *w, void *canvas, int x, int y, int fw, int fh, int lit);
/* An empty page's picture and words in the view w, whose top is the screen's row top. */
void neo_empty(void *win, const char *picture, const char *what, const char *how);
void neo_empty_in(void *w, const char *picture, const char *what, const char *how, int top);

#endif
