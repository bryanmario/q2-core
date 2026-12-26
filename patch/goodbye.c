/* Shutting down: a few words that fit the hour, then the screen dims and is out, about a second in all.
 * Stock's poweroff_page_init saves, stops everything and powers off before it returns, so its page never got a paint.
 * With the screen lit and no charger, the words come first and stock's init, whole and unchanged, runs at their end.
 * Every other way in (screen off, charging, an empty battery, a video) goes straight to stock, and so does anything
 * that fails here: the words never decide whether the Q2 turns off. A Restart never comes this way (device_reboot). */
#include "navigation.h"
#include "neo.h"

#define BYE_TICK_MS 16
#define BYE_IN_MS 250   /* the words fade in, and a song on the headphone jacks fades out */
#define BYE_DIM_MS 700  /* they have stood; the screen dims */
#define BYE_BLACK_MS 950 /* the page is black: a frame or two before the light goes */
#define BYE_OFF_MS 1000 /* it is out */
#define BYE_FRAME_MS 48 /* the most one late frame of a fade counts for, so none is skipped */
#define BYE_SONG_STEPS 16 /* crossfade.c's soft stop */
#define BYE_LAST_PERCENT 2 /* a battery with less has no second to spare */

extern int stock_goodbye_trampoline(void *, void *), video_on(void);
static struct {
    void *win, *ctx;
    unsigned timer, at;
    int ms, song, light;
    const char *words;
} bye __attribute__((section(".scratch")));

/* tm: seconds, minutes, hour, day, month from 0, year from 1900, weekday, day of the year; 0 or an early year is a clock
 * nobody set. The first moment that fits has its words; roll picks one of them. */
#define SAY(...) { __VA_ARGS__, 0 }
static const char *const say_unset[] = SAY("See You Later", "Goodbye", "God Be with You"),
                         *const say_christmas[] = SAY("Merry Christmas"), *const say_new_year[] = SAY("Happy New Year"),
                         *const say_friday[] = SAY("Have a Nice Weekend", "Goodbye", "Have a Nice Weekend",
                                                   "God Be with You"),
                         *const say_small_hours[] = SAY("Good Night", "Sleep Well", "Goodbye", "God Be with You"),
                         *const say_night[] = SAY("Good Night", "See You Tomorrow", "Goodbye", "God Be with You"),
                         *const say_weekend[] = SAY("Enjoy Your Weekend", "Goodbye", "Have a Nice Weekend",
                                                    "God Be with You"),
                         *const say_morning[] = SAY("Have a Nice Day", "Goodbye", "See You Later", "God Be with You"),
                         *const say_afternoon[] = SAY("See You Later", "Have a Nice Day", "Goodbye", "See You Soon",
                                                      "God Be with You"),
                         *const say_evening[] = SAY("Have a Nice Evening", "Goodbye", "See You Later",
                                                    "God Be with You");
const char *goodbye_words(const int *tm, unsigned roll) {
    const char *const *s = say_unset;
    if (tm && tm[5] >= 125) {
        int hour = tm[2], day = tm[3], month = tm[4], week = tm[6];
        s = month == 11 && (day == 24 || day == 25)                         ? say_christmas
            : (month == 11 && day == 31) || (month == 0 && day == 1)        ? say_new_year
            : week == 5 && hour >= 17                                       ? say_friday
            : hour < 5                                                      ? say_small_hours
            : hour >= 22                                                    ? say_night
            : (week == 6 && hour < 17) || (week == 0 && hour < 12)          ? say_weekend
            : hour < 12                                                     ? say_morning
            : hour < 17                                                     ? say_afternoon
                                                                            : say_evening;
        roll = (unsigned)(tm[7] + hour); /* another one each hour, and at the same hour each day */
    }
    unsigned n = 0;
    while (s[n]) ++n;
    return s[roll % n];
}

/* While the words are up: no key or touch does anything, and the loop doesn't idle. */
int goodbye_on(void) { return bye.timer != 0; }

static void bye_show(void) {
    void *line = *(void *const *)system_bar;
    if (bye.win) widget_invalidate_force(bye.win, 0);
    if (line) widget_invalidate_force(line, 0);
}
static int bye_gone(void *ctx, void *event) {
    if (ctx == bye.win) bye.win = 0;
    return 0;
}
/* What plays on the headphone jacks, AirPlay too, eases out as a pause does (crossfade.c soft_cut), a step a frame; the
 * line closes once the words stand still, as that takes the driver about 180 ms. The volume under it stays 0: another
 * song starting in this second opens the line again. Bluetooth and USB play on until stock stops them: their volume
 * isn't the DAC's. */
static void bye_song(int still) {
    if (bye.song < 0) return;
    int step = bye.ms * BYE_SONG_STEPS / BYE_IN_MS;
    if (step < BYE_SONG_STEPS) {
        if (step > bye.song && g_volume >= step) device_set_volume(g_volume - step, 0);
        bye.song = step;
        return;
    }
    if (!still) return;
    mclSetMute(2);
    device_set_volume(0, 0);
    bye.song = -1;
}
static int bye_tick(const void *unused) {
    unsigned now = (unsigned)time_now_ms();
    int past = (int)(now - bye.at), still = bye.ms >= BYE_IN_MS && bye.ms < BYE_DIM_MS;
    bye.at = now;
    if (past < 0) past = 0;
    if (past > BYE_FRAME_MS) past = still && past < BYE_DIM_MS - BYE_IN_MS ? past : BYE_FRAME_MS;
    bye.ms += past;
    if (still && bye.ms > BYE_DIM_MS) bye.ms = BYE_DIM_MS;
    int charging = g_charge_state == 1;
    if (!charging && g_backlight_status && bye.ms < BYE_OFF_MS) {
        bye_song(still);
        if (bye.ms > BYE_DIM_MS) {
            int light = g_lightness + 1, to = light * (BYE_OFF_MS - bye.ms) / (BYE_OFF_MS - BYE_DIM_MS);
            if (to < 1) to = 1;
            if (to < bye.light) toolSetBackLight(bye.light = to);
        }
        if (!still) bye_show();
        return 8; /* RET_REPEAT */
    }
    void *win = bye.win;
    bye.win = 0;
    if (charging) { /* plugged in meanwhile: stock's charging page */
        toolSetBackLight(g_lightness + 1);
        if (win) neo_tone_set(win, TONE_STATE);
    } else if (g_backlight_status) {         /* out now, as device_poweroff does it once all is saved and stopped */
        g_backlight_status = 0;
        screen_action(0);
    }
    if (win)
        stock_goodbye_trampoline(win, bye.ctx); /* returns only while charging */
    else {
        into_poweroff();
        device_poweroff();
    }
    if (g_headset_output < 2) device_set_volume(g_volume, 0);
    bye.timer = 0;
    bye_show();
    return 0;
}

int ringnav_goodbye(void *win, void *ctx) {
    if (bye.timer && win) { /* asked again meanwhile: the same second */
        bye.win = win, bye.ctx = ctx;
        neo_tone_set(win, TONE_PAGE);
        widget_on(win, EVT_DESTROY, bye_gone, win);
        return 0;
    }
    if (!win || !g_backlight_status || g_charge_state == 1 || g_testmode_flag || (signed char)g_guideflag > 0 ||
        I(g_power_capacity, 0) < BYE_LAST_PERCENT || video_on() ||
        !(bye.timer = timer_add(bye_tick, 0, BYE_TICK_MS)))
        return stock_goodbye_trampoline(win, ctx);
    int buf[11];
    const int *tm = clock_now(buf);
    g_poweroff_state = 2; /* as stock's init sets it first */
    /* The sleep timer's own pass (check_to_poweroption, 0x4f44b0) goes on once this returns, as stock's init never
     * did: Standby must not end in it, nor the screen's time in this second. */
    reset_poweroptions_timer(1, 1, 1);
    bye.win = win, bye.ctx = ctx, bye.at = (unsigned)time_now_ms(), bye.ms = 0, bye.light = g_lightness + 1;
    bye.song = g_headset_output < 2 && (mclGetPlayStatus() == 2 || airplayGetFlag() == 2) ? 0 : -1;
    bye.words = goodbye_words(tm, bye.at);
#if Q2POD_DEV /* the hour as the emulator's shots need it: hour, day, month from 0, weekday, a letter each from 'A' */
    char s[8] = "";
    void *f = fopen("/mnt/data/q2bye.txt", "rb");
    if (f) {
        if (fread(s, 1, 5, f) == 5) {
            int t[11] = { 0, 0, s[0] - 'A', s[1] - 'A', s[2] - 'A', 126, s[3] - 'A', s[4] - 'A' };
            bye.words = goodbye_words(t, 0);
        }
        fclose(f);
    }
#endif
    neo_tone_set(win, TONE_PAGE); /* stat_open gave it a status page's */
    widget_on(win, EVT_DESTROY, bye_gone, win);
    bye_show();
    return 0;
}

/* Screen rows from to 320 of the page, the canvas's first row being the screen's row top. */
static void bye_page(void *canvas, int from, int to, int top) {
    unsigned fill = (unsigned)I(P(canvas, CANVAS_LCD), LCD_FILL_COLOR);
    int in = bye.ms < BYE_IN_MS ? bye.ms * 255 / BYE_IN_MS : 255,
        dim = bye.ms > BYE_DIM_MS ? (bye.ms - BYE_DIM_MS) * 255 / (BYE_BLACK_MS - BYE_DIM_MS) : 0;
    if (top)
        neo_ground(bye.win, canvas, 0, 375, from, to);
    else
        neo_ground_in(bye.win, canvas, 0, 375, from, to);
    if (to == 320)
        neo_line(canvas, bye.words, 10, 140 - top, 355, 40, 28, SEMI, (neo_ink() & 0xffffffu) | (unsigned)in << 24,
                 WORDS_CENTRE);
    if (dim) {
        stock_canvas_set_fill_color(canvas, (unsigned)(dim > 255 ? 255 : dim) << 24);
        canvas_fill_rect(canvas, 0, from - top, 375, to - from);
    }
    stock_canvas_set_fill_color(canvas, fill);
}
/* The window's paint (stat_paint) and the top line's (neo_bar): the page alone, no time and no battery. */
int goodbye_paint(void *w, void *canvas) {
    if (!bye.timer || !w || w != bye.win) return 0;
    int top = I(w, W_Y);
    bye_page(canvas, top, 320, top);
    return 1;
}
int goodbye_bar(void *canvas) {
    if (!bye.timer || !bye.win) return 0;
    bye_page(canvas, 0, TOP, 0);
    return 1;
}
