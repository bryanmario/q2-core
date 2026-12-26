/* The Wi-Fi chip's power (Q2 Core 1.9.1; Q2 Pod's wlan_poll, GPL-3). Stock's Wi-Fi off only takes wlan0 down: the chip's
 * Wi-Fi side stays powered. Once Wi-Fi and Bluetooth have both been off for WLAN_OFF_MS, q2wlan (tools/build.py) switches
 * it off in the background; wifi_connect.sh, which starts Wi-Fi on every path, brings it back before the supplicant.
 * wlan0 is there again after a Standby, which reloads the drivers, so this looks each time. */
#include "navigation.h"

#define WLAN_WANT "/tmp/q2-wlan.want" /* tools/build.py WLAN_WANT */
#define WLAN_OFF_MS 30000u
static struct {
    unsigned at, off_at; /* the last look; the last with a radio in use, or q2wlan's last run */
    int was;             /* g_wififlag then */
} wc __attribute__((section(".scratch")));

/* Stock's own conditions for its Wi-Fi switch: the network module up for Wi-Fi, its first scan taken and no connect half
 * done; never in test mode, while powering off or in the first-boot guide. */
static int ready(void) {
    return *(volatile int *)NET_TYPE == 2 && !wifi_initstatus && wifi_connectstatus != 1 && !g_testmode_flag &&
           g_poweroff_state != 2 && (signed char)g_guideflag <= 0;
}
/* power_poll, every UI pass. */
void wifi_chip_poll(void) {
    int on = g_wififlag != 0;
    if (wc.was && !on) unlink(WLAN_WANT); /* a wifi_connect.sh still waiting for the chip gives up */
    wc.was = on;
    unsigned now = (unsigned)time_now_ms();
    if (wc.at && now - wc.at < 1000) return;
    wc.at = now | 1;
    if (on || g_bluetoothflag || !wc.off_at || !ready())
        wc.off_at = now | 1;
    else if (now - wc.off_at >= WLAN_OFF_MS) {
        wc.off_at = now | 1;
        if (!access("/sys/class/net/wlan0", 0)) system("/usr/bin/q2wlan off &");
    }
}
