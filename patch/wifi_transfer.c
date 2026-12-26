/* Wi-Fi Transfer as a background task (Q2 Core 1.9.0). Stock switched it off as its page closed, a file half sent, and
 * kept Quick Settings shut while it was on (on_wm_tsmove_fun, g_wifitransport_flag). Now leaving the page leaves it on:
 * Quick Settings' card shows what comes in and switches it off, and with nothing sent for WT_IDLE_MS it goes off by itself.
 * g_wifitransport_flag stays 0: Standby, which stock held off by it, is held off here, and its other readers are DLNA's. */
#include "navigation.h"

#define PAGE "wifitransport_page"
#define WT_IDLE_MS 300000u
#define WT_DONE_MS 4000u /* the browser's next file starts sooner */
static struct {
    unsigned timer, moved_at; /* when a file last grew or was done, or the page closed */
    int on, wifi, files, part, told;
} wt __attribute__((section(".scratch")));
extern int stock_wifi_transfer_trampoline(int on);

int wifi_transfer_on(void) { return wt.on; }
void wifi_transfer_stop(void) {
    if (!wt.on) return;
    stop_timer(&wt.timer);
    wt.on = 0;
    stock_wifi_transfer_trampoline(0);
    unlink("/tmp/q2up"), unlink("/tmp/q2up.n");
    if (navigator_window_is_exist(PAGE)) navigator_close(PAGE);
}
static int wt_over(void) {
    wt.timer = 0; /* the timer this runs in */
    wifi_transfer_stop();
    toast("Wi-Fi Transfer Off");
    return 0;
}
static int wt_poll(const void *info) {
    unsigned now = (unsigned)time_now_ms();
    int part, files = wifi_files(&part);
    if (wt.wifi && !g_wififlag) return wt_over();
    reset_poweroptions_timer(1, 1, 0); /* Standby and Auto Power Off, not the screen's */
    if (files != wt.files || part != wt.part) wt.files = files, wt.part = part, wt.moved_at = now;
    if (navigator_window_is_exist(PAGE)) { /* it says so itself */
        wt.told = files, wt.moved_at = now;
        return 8; /* RET_REPEAT */
    }
    if (files > wt.told && part < 0 && now - wt.moved_at >= WT_DONE_MS) {
        char words[48];
        wt.told = files;
        if (wifi_words(words, sizeof words, files, part)) toast(words);
    }
    return now - wt.moved_at >= WT_IDLE_MS ? wt_over() : 8;
}
static int wt_left(const void *info) {
    if (wt.on) toast_ms("Wi-Fi Transfer Is Still On", 1800);
    return 0;
}
/* switch_wifitransport: its page opens (1) or closes (0). */
int ringnav_wifi_transfer(int on) {
    if (!on) {
        if (!wt.on) return 0;
        wt.moved_at = (unsigned)time_now_ms();
        timer_add(wt_left, (void *)0, 150);
        return 1;
    }
    if (wt.on) return 1;
    unlink("/tmp/q2up"), unlink("/tmp/q2up.n"); /* counts from 0 */
    int result = stock_wifi_transfer_trampoline(1);
    g_wifitransport_flag = 0;
    wt.on = 1, wt.wifi = g_wififlag != 0, wt.files = wt.told = 0, wt.part = -1;
    wt.moved_at = (unsigned)time_now_ms();
    wt.timer = timer_add(wt_poll, (void *)0, 1000);
    return result;
}
