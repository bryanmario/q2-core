/* USB Storage's page, with a button to disconnect and connect again from the Q2 (Q2 Core 1.9.0).
 * A computer often refuses to eject, and the cable then comes out anyway, sometimes with a file still on
 * its way to the card. Disconnect waits until nothing more is written, takes the card back from the
 * computer, and only then says it is safe. */
#include "navigation.h"
#include "neo.h"

/* The states the page goes through. Stock's own page is under all of them (its window, its 500 ms timer
 * that leaves for Home once the cable is out, and its exit, which stops the gadget if it still runs,
 * mounts the card and offers the scan). */
enum {
    UP_NONE,    /* no page */
    UP_ON,      /* the computer has the card */
    UP_WAIT,    /* Disconnect was pressed: what it writes is let through */
    UP_SAFE,    /* the card is the Q2's again */
    UP_JOIN     /* Connect was pressed */
};
static struct {
    volatile int state, stop; /* stop: the worker leaves off (Cancel, or the page has gone) */
    volatile int busy;        /* the worker runs */
    int shown;                /* the state whose words the page has */
    int open;                 /* the computer's end of the card has read open */
    unsigned timer;
} up __attribute__((section(".scratch")));

#define GADGET "/sys/kernel/config/usb_gadget/storage_demo/functions/mass_storage.msg/lun.0/"
#define QUIET_US 700000
#define QUIET_LOOKS 3 /* looks in a row with nothing written: about 2 s */

/* What the card has taken so far: sectors written, over every mmc device in /proc/diskstats. */
static unsigned card_written(void) {
    char s[4096];
    void *f = fopen("/proc/diskstats", "rb");
    if (!f) return 0;
    unsigned n = fread(s, 1, sizeof s - 1, f), sum = 0;
    fclose(f);
    s[n] = 0;
    for (const char *p = strstr(s, "mmcblk"); p; p = strstr(p, "mmcblk")) {
        /* name reads merged sectors ms writes merged SECTORS */
        for (int field = 0; field < 7 && *p && *p != '\n'; ++field) {
            while (*p && *p != ' ' && *p != '\n') ++p;
            while (*p == ' ') ++p;
        }
        if (*p >= '0' && *p <= '9') sum += (unsigned)atoi(p);
        while (*p && *p != '\n') ++p;
    }
    return sum;
}
/* The computer writes into the Q2's memory first (stock turns the drive's write-through off), so each
 * look starts with a sync, and counts what reached the card since the last one. */
static void *up_leave(void *unused) {
    unsigned was = 0;
    for (int look = 0, quiet = 0; !up.stop && quiet < QUIET_LOOKS; ++look) {
        system("sync");
        unsigned now = card_written();
        quiet = look && now == was ? quiet + 1 : 0;
        was = now;
        if (quiet < QUIET_LOOKS) usleep(QUIET_US);
    }
    if (up.stop) {
        up.state = UP_ON;
    } else {
        system("storage_config.sh stop");
        system("sync");
        up.state = UP_SAFE;
    }
    up.busy = 0;
    return 0;
}
static void *up_join(void *unused) {
    char dev[64] = "", cmd[120];
    get_mountdev(dev); /* as check_usb_status starts it */
    tk_snprintf(cmd, sizeof cmd, "storage_config.sh start %s", dev[0] ? dev : "/mnt/mmc");
    if (!up.stop && g_usbdet_value == 1) {
        system(cmd);
        system("echo 1 > " GADGET "nofua");
        usleep(QUIET_US);
    }
    up.state = UP_ON;
    up.busy = 0;
    return 0;
}
static void up_words(void);
static void up_run(int state, void *(*work)(void *)) {
    unsigned long thread;
    if (up.busy) return;
    up.stop = 0, up.busy = 1;
    up.state = state;
    if (pthread_create(&thread, 0, work, 0)) {
        up.busy = 0;
        up.state = state == UP_WAIT ? UP_ON : UP_SAFE;
        return;
    }
    pthread_detach(thread);
}
static void up_press(void) {
    reset_poweroptions_timer(1, 1, 1);
    if (up.state == UP_ON)
        up_run(UP_WAIT, up_leave);
    else if (up.state == UP_WAIT)
        up.stop = 1;
    else if (up.state == UP_SAFE)
        up.open = 0, up_run(UP_JOIN, up_join);
    up_words();
}
const char *usb_page_button(void) {
    return up.state == UP_ON     ? "Disconnect"
           : up.state == UP_WAIT ? "Cancel"
           : up.state == UP_SAFE ? "Connect"
                                 : (const char *)0;
}
int usb_page_safe(void) { return up.state == UP_SAFE; }
static void up_words(void) {
    static const char *const words[][2] = {
        [UP_NONE] = { "Connected", "" },
        [UP_ON] = { "Connected", "Disconnect before unplugging." },
        [UP_WAIT] = { "Disconnecting", "Completing file transfer\xe2\x80\xa6" },
        [UP_SAFE] = { "Safe to Unplug", "Unplug the cable or press Return." },
        [UP_JOIN] = { "Connecting", "" },
    };
    if (!st.usb_win || up.shown == up.state) return;
    up.shown = up.state;
    widget_set_text_utf8(widget_lookup(st.usb_win, "msg_heading", 1), words[up.shown][0]);
    widget_set_text_utf8(widget_lookup(st.usb_win, "msg_line", 1), words[up.shown][1]);
    widget_invalidate_force(st.usb_win, (void *)0);
}
/* The computer's own eject closes the card in the kernel's f_mass_storage, and its configfs file then
 * reads empty: the same as Disconnect. No file (the gadget not built yet, or torn down) is no eject.
 * ponytail: only a host that sends LoEj counts (macOS, Linux, Explorer's Eject); Windows' Safely Remove
 * Hardware may only stop the device, leaving the page on Connected. */
static int up_poll(const void *info) {
    char path[2];
    if (up.state == UP_ON && !up.busy) {
        void *f = fopen(GADGET "file", "rb");
        int n = f ? (int)fread(path, 1, sizeof path, f) : -1;
        if (f) fclose(f);
        if (n > 0) up.open = 1;
        if (!n && up.open) up.open = 0, up_run(UP_WAIT, up_leave);
    }
    up_words();
    return 8; /* RET_REPEAT */
}
static int up_click(void *ctx, void *event) {
    up_press();
    return STOP;
}
void state_button_dress(void *btn, int top); /* classic_pages.c */
void usb_page_open(void *win) {
    wifi_transfer_stop(); /* the card is the computer's now */
    void *btn = button_create(win, 0, 0, 10, 10);
    state_button_dress(btn, I(win, W_Y));
    widget_on(btn, EVT_CLICK, up_click, 0);
    up.state = UP_ON, up.shown = UP_NONE, up.open = 0;
    up_words();
    up.timer = timer_add(up_poll, (void *)0, 250);
}
/* Before stock's exit, which stops the gadget and mounts the card: the worker first, 3 s at most. */
void usb_page_gone(void) {
    stop_timer(&up.timer);
    up.stop = 1;
    for (int i = 0; up.busy && i < 60; ++i) usleep(50000);
    up.state = UP_NONE;
}
/* Centre presses the button. Return does too while a computer has the card (stock left at once, with a
 * file half copied); after that it is the way out. */
int usb_page_key(void *top, unsigned key) {
    if (!top || top != st.usb_win || !up.state || !g_backlight_status || g_poweroff_state) return 0;
    if (key == KEY_CENTER) {
        if (g_power_longkey || g_ingore_bootkey_flag || *(volatile unsigned char *)BOOT_KEY_GUARD) return 0;
        up_press();
        return 1;
    }
    if (key != KEY_RETURN || *(volatile unsigned char *)RETURN_RELEASE_LATCH) return 0;
    if (up.state == UP_SAFE) return 0;
    up_press();
    return 1;
}
/* USB's Connect to Computer: stock takes a cable up again only after it has been out (link 3). */
int usb_connect(void *ctx, void *event) {
    if (g_usbdet_value != 1)
        toast("Connect a USB Cable First");
    else if (g_usblink_status == 3) {
        g_usblink_status = 0;
        toast("Connecting");
    } else
        toast("No Computer Found");
    return 0;
}
