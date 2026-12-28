/* The background polls that keep the Q2 itself well: charge limit, Wi-Fi signal, watchdog and
 * the stall and state records, the standby limit and the boot logo. */
#include "navigation.h"

/* What the polls keep between passes. */
static struct {
    int standby_off; /* Standby limit's alarm ended a Standby, so the next pass powers off */
    int wdt;         /* the hardware watchdog's fd: 0 untried, -1 none or refused (wdt_poll) */
    int wdt_long;    /* counting WDT_LONG_MS for a long pass (ringnav_wdt_long) */
    int ended; /* a clean end began: no feed and no state record from here (ringnav_clean_end) */
    int suspended;  /* inside Standby's suspend (ringnav_standby), for the state record */
    int card_quiet; /* a Standby resumed at card_at: its card toasts are dropped (ringnav_cardmount)
                     */
    unsigned card_at;
    int card_read;  /* stock's free space is current for this mount */
    int usb_retry;  /* USB storage detached a busy card read-only */
    unsigned state; /* what the state record last written says, 0 none (state_poll) */
    unsigned apo_at; /* apo_poll's last look */
    int apo_ten; /* apo_first has run */
    /* the boot logo's poll: last check, card seen mounted, its sync thread, its failure to toast */
    unsigned logo_at;
    int logo_mounted;
    volatile int logo_busy;
    const char *volatile logo_err;
    unsigned heard;      /* power_record: when a song last played */
    int config_mutex[6]; /* one settings save at a time: MIPS glibc's zero-initialized mutex */
} pw __attribute__((section(".scratch")));

/* Standby unloads the card's driver and waits at most 1.55 s for the mount after reloading it, so
 * a slower mount reads as the card pulled and put back. Mounting goes on; only the toasts stop.
 * ponytail: a real swap inside CARD_QUIET_MS shows no toast either. */
int ringnav_cardmount(void) {
    int result = stock_cardmount_trampoline();
    if (pw.card_quiet && (unsigned)time_now_ms() - pw.card_at < CARD_QUIET_MS)
        *(volatile char *)CARD_TOAST = 0;
    else
        pw.card_quiet = 0;
    /* Stock reads the space only on its first poll. A late mount can leave About at zero
     * and the cover worker skipping every row. The card marker can precede the mount. */
    if (g_usblink_status == 2 || access("/tmp/mmc_add", 4))
        pw.card_read = 0;
    else if (!pw.card_read && card_mounted()) {
        get_tfcard_memory();
        pw.card_read = 1;
    }
    return result;
}

/* Stock's dialog_modal queues its dialog's close (0x65618c) on an idle holding the bare pointer
 * (build.py DIALOG_CLOSE), and a dialog freed before that idle ran was read from freed memory
 * (docs/internals.md#modal-dialog-close). The close goes ahead only while the dialog is still one
 * of the window manager's windows: widget_destroy takes a window out of there before freeing it.
 * ponytail: a window opened at a freed dialog's address before the idle runs is closed in its
 * place; also ask that it is a quit dialog if that shows. */
static int dialog_close(const void *idle) {
    void *wm = window_manager(), *dialog = P(idle, IDLE_CTX);
    for (unsigned i = widget_count_children(wm); i--;)
        if (widget_get_child(wm, i) == dialog) return window_close(dialog);
    return 0;
}
int ringnav_dialog_close(void *close, void *dialog) { return (int)idle_add(dialog_close, dialog); }
/* Every other way to close a window ends in window_manager_default_close_window, whose first act is
 * widget_is_window(window). Given a window already freed, that read is of freed memory: a
 * q2-crash.log of a 1.5 build shows it, SIGSEGV at 0x672d6c with ra 0x6a11c0, moments after the
 * volume was turned. So that one call (build.py WINDOW_CLOSE) asks here instead: a window the
 * manager no longer holds is none, and the close returns as it does for any other bad argument. */
int ringnav_window_held(void *window) {
    void *wm = window_manager();
    if (!window || !wm) return 0;
    for (unsigned i = widget_count_children(wm); i--;)
        if (widget_get_child(wm, i) == window) return widget_is_window(window);
    return 0;
}

/* Charge limit (docs/internals.md#charge-limit): get_battery_capacity keeps g_power_capacity and
 * g_power_chargestate (1 Charging, 2 Full, the AXP2101's battery status); switch_charge_enable
 * drives the charge enable. At the limit (80, 85 or 90) charging stops and stays off while the cable
 * is in, until the level has fallen CHARGE_BACK under it: the gauge reads the battery's voltage,
 * which sags a few percent once charging stops, so less than that went round and round. The cable
 * out ends the hold, so the next cable in tops up to the limit once.
 * Q2 Core 1.9.0 (the limit did not hold), three things:
 * - The hand-back while a computer had the card asked for USB DAC Charging's answer, Off unless
 *   turned on, though that is only the DAC's: charging stayed off, and nothing turned it on again
 *   until the page closed (usb_charge_wanted).
 * - The hold was asserted again only while the battery read as charging, so charging that had been
 *   turned on elsewhere (USB's page closing) went on until the next reading; now whenever the enable
 *   isn't off (usb_charge_held).
 * - One poll that read the cable as out ended the hold; now it must be out CHARGE_OUT_POLLS polls.
 * What it did, and when, is kept in CHARGE_LOG for Battery History's Export Log. */
#define CHARGE_LOG "/mnt/data/q2-charge"
#define CHARGE_LOG_MAX 6000
#define CHARGE_OUT_POLLS 3
static struct {
    int cable, seen, state, out; /* the last line's cable and battery status; polls the cable was out */
} chg __attribute__((section(".scratch")));
int charge_stop(void) { /* the limit's level, 0 off */
    pod_settings();
    return st.charge_limit ? CHARGE_STOP_FIRST + 5 * (st.charge_limit - 1) : 0;
}
static void charge_note(int level, const char *what) {
    int buf[11];
    const int *tm = clock_now(buf);
    void *f = fopen(CHARGE_LOG, "a");
    if (!f) return;
    char line[96];
    int n = tm ? tk_snprintf(line, sizeof line, "%d/%d %02d:%02d  %d%%  %s\n", tm[4] + 1, tm[3], tm[2],
                             tm[1], level, what)
               : tk_snprintf(line, sizeof line, "--:--  %d%%  %s\n", level, what);
    if (n > 0) fwrite(line, 1, (unsigned)n < sizeof line ? (unsigned)n : sizeof line - 1, f);
    fclose(f);
}
/* The log's text into out (its last CHARGE_LOG_MAX bytes); its length. The file starts again once
 * it is twice that. */
unsigned charge_log(char *out, unsigned size) {
    unsigned n = 0;
    char *s = (char *)read_all(CHARGE_LOG, 4 * CHARGE_LOG_MAX, &n);
    *out = 0;
    if (!s) return 0;
    unsigned from = n > CHARGE_LOG_MAX ? n - CHARGE_LOG_MAX : 0;
    while (from && from < n && s[from - 1] != '\n') ++from;
    unsigned len = n - from < size - 1 ? n - from : size - 1;
    memcpy(out, s + from, len);
    out[len] = 0;
    free(s);
    if (n > 2 * CHARGE_LOG_MAX) blob_io(CHARGE_LOG, CHARGE_LOG ".tmp", out, len, 1);
    return len;
}
static void charge_poll(void) {
    unsigned now = time_now_ms();
    if (st.charge_at && now - st.charge_at < CHARGE_POLL_MS) return;
    st.charge_at =
        now | !now; /* never 0, no poll yet; |1 would eat a millisecond when now is even */
    int level = I(g_power_capacity, 0), state = I(g_power_chargestate, 0), cable = g_usbdet_value != 0;
    int charging = (unsigned)state - 1 < 2, stop = charge_stop();
    chg.out = cable ? 0 : chg.out < CHARGE_OUT_POLLS ? chg.out + 1 : chg.out;
    int in = cable || (st.charge_held && chg.out < CHARGE_OUT_POLLS);
    int hold = stop && in && level > stop - CHARGE_BACK && (st.charge_held || level >= stop);
    if (chg.seen && cable != chg.cable) charge_note(level, cable ? "cable in" : "cable out");
    if (hold && (!st.charge_held || charging || !usb_charge_held())) {
        charge_note(level, !st.charge_held ? "limit reached, charging off"
                           : charging      ? "still charging, off again"
                                           : "turned on elsewhere, off again");
        switch_charge_enable(0);
    } else if (!hold && st.charge_held) {
        int want = usb_charge_wanted();
        charge_note(level, !in ? "limit's hold over" : want ? "charging on again" : "charging left off (USB DAC)");
        switch_charge_enable(want);
    }
    if (chg.seen && state != chg.state && cable)
        charge_note(level, state == 1 ? "battery: charging" : state == 2 ? "battery: full" : "battery: not charging");
    chg.seen = 1, chg.cable = cable, chg.state = state;
    st.charge_held = hold;
    battery_tick(level, cable); /* Battery History's rows (battery.c) */
}

/* The Wi-Fi signal (docs/internals.md#battery), for networkGetWifiSignal's two pollers: the status
 * bar's bars (get_wifisignal) and the network monitor thread's connect status, each about once a
 * second. Stock asks with SIOCGIWSTATS, which the driver answers through get_station, whose TX
 * report takes the radio out of power save (LPS) every time. The driver keeps the same signal in
 * rx_signal, a percentage that get_station reports less 100 as dBm, and reading it touches no
 * hardware. Unreadable, it is 0, as stock's failed ioctl. Stock's unsigned level wraps the one
 * value 0 dBm (100%) to -256, one bar; here it is 0, four. */
#define WIFI_SIGNAL "/proc/net/rtl8733bs/wlan0/rx_signal"
static struct {
    unsigned at;
    int dbm;
} wifi __attribute__((section(".scratch")));

int ringnav_wifi_signal(void) {
    unsigned now = time_now_ms();
    if (wifi.at && now - wifi.at < WIFI_SIGNAL_MS) return wifi.dbm;
    char text[512];
    int fd = open(WIFI_SIGNAL, 0x80000); /* O_RDONLY | O_CLOEXEC, MIPS */
    int n = fd < 0 ? 0 : read(fd, text, sizeof text - 1);
    if (fd >= 0) close(fd);
    text[n > 0 ? n : 0] = 0;
    const char *s = strstr(text, "signal_strength:");
    int pct = 0;
    if (s)
        for (s += 16; *s >= '0' && *s <= '9'; ++s) pct = pct * 10 + *s - '0';
    wifi.dbm = s ? pct - 100 : 0;
    wifi.at = now | !now; /* never 0, not read yet */
    return wifi.dbm;
}

/* Hardware watchdog (docs/internals.md#watchdog). Stock loads soc_watchdog.ko and never starts it,
 * so a Q2 whose UI loop or kernel stalls stays dark, every button dead, until a 15 s Centre hold
 * cuts the power. The first UI loop pass starts it counting WDT_MS and every pass feeds it, so a
 * stall that long reboots instead. It counts on the RTC clock, through a suspend, so Standby stops
 * it before and starts it again after (ringnav_standby). Its close is a no-op, so a clean end
 * (ringnav_clean_end: power-off, Restart, a firmware update, Rockbox) stops it. libhardware2's
 * watchdog_start/stop/feed ioctls; no device, or a refused start, leaves stock's behaviour.
 * ponytail: the UI loop is the only feeder, so a stalled worker thread is not caught. */
#define WDT_DEV "/dev/jz_watchdog"
#define WDT_START 0x8004570d /* an int of milliseconds, by pointer */
#define WDT_STOP 0x2000570e
#define WDT_FEED 0x2000570f
/* Stall record (docs/internals.md#watchdog): after the watchdog's reset q2-crash.log says only that
 * demo did not end. A thread started with the watchdog wakes every STALL_POLL_MS; once the UI loop
 * has not passed for STALL_MS, and again at STALL_AGAIN_MS, it writes /mnt/data/q2-stall and syncs
 * it: the time since the pass, toast()'s dialogs open, the UI thread's state, wchan and syscall
 * line (sp and pc), MemAvailable, pgmajfault and workingset_refault_file, then the stack words from
 * that sp as a q2remote --prof line (ra 0). The time counts from the thread's first wake after the
 * pass, so up to STALL_POLL_MS short. The UI loop is demo's main thread, whose stat, wchan and
 * syscall /proc/self has. A pass removes the record: a stall that recovered is not what it is for.
 * Standby, a clean end and a long pass (ringnav_wdt_long) write nothing. Only open, read, write,
 * fsync, close and unlink on its own buffers, and the stack read in place: no stock call, no
 * allocation, no lock the UI thread takes. S90play puts it in q2-crash.log as "== stall". */
#define STALL_FILE "/mnt/data/q2-stall"
#define STALL_WORDS 160 /* q2remote --prof's STACK_WORDS */
#define STALL_IN 4096   /* a /proc file's start, read; the record's buffers are the thread's own */
static struct {
    volatile unsigned passes; /* the UI loop's, counted by wdt_poll */
    unsigned seen, at;        /* the thread's: passes at its last wake, and since when (now_ms) */
    int level;                /* records written since that pass */
    int froze;                /* this freeze already went to the card's freeze log */
} stall __attribute__((section(".scratch")));
static void stall_read(char *in, const char *path) { /* the file's start, NUL-terminated */
    int fd = open(path, 0x80000), n = 0, got;        /* O_RDONLY | O_CLOEXEC */
    while (fd >= 0 && n < STALL_IN - 1 && (got = read(fd, in + n, STALL_IN - 1 - n)) > 0) n += got;
    if (fd >= 0) close(fd);
    in[n] = 0;
}
/* in's line that starts with key */
static const char *stall_find(const char *in, const char *key) {
    unsigned n = strlen(key);
    for (const char *s = in; *s; ++s) {
        if (!strncmp(s, key, n)) return s;
        while (*s && *s != '\n') ++s;
        if (!*s) break;
    }
    return 0;
}
static char *stall_add(char *p, char *end, const char *label, const char *s) { /* s's first line */
    if (!s || p >= end) return p;
    while (*label && p < end) *p++ = *label++;
    while (*s && *s != '\n' && p < end) *p++ = *s++;
    *p++ = '\n';
    return p;
}
/* Q2 Core 1.2.7 (the Q2 froze 2 to 3 s after a USB unplug, every tap and tick lost): a UI
 * pass FREEZE_MS late while the screen is on puts the same record, once per freeze, on the card's
 * Reports/freeze-log.txt, to go with a report. The watch wakes every FREEZE_POLL_MS while lit. */
#define FREEZE_MS 1500
#define FREEZE_POLL_MS 500
#define FREEZE_DIR "/mnt/mmc/Reports"
#define FREEZE_LOG FREEZE_DIR "/freeze-log.txt"
#define FREEZE_MAX 65536
static void stall_write_as(unsigned age, int freeze);
static void stall_write(unsigned age) { stall_write_as(age, 0); }
static void stall_write_as(unsigned age, int freeze) {
    char in[STALL_IN], out[2560], *p = out, *last = out + sizeof out - 1, *end = last - 11;
    char state = '?';
    unsigned long tid = 0, top = 0, sp = 0, pc = 0, d;
    p += snprintf(p, 64, "age %u ms\ntoasts %d\n", age, st.toasts);
    stall_read(in, "/proc/self/stat"); /* "pid (comm) S ...": the comm may hold ") " */
    const char *s = strrchr(in, ')');
    if (s && s[1] == ' ' && s[2]) state = s[2];
    for (int field = 2; s && *s; ++s) /* 28, startstack: the main stack's top */
        if (*s == ' ' && ++field == 28) {
            for (++s; *s >= '0' && *s <= '9'; ++s) top = top * 10 + *s - '0';
            break;
        }
    for (s = in; *s >= '0' && *s <= '9'; ++s) tid = tid * 10 + *s - '0';
    p += snprintf(p, 16, "state %c\n", state);
    stall_read(in, "/proc/self/wchan");
    p = stall_add(p, last, "wchan ", in);
    stall_read(in, "/proc/self/syscall"); /* "nr args sp pc", "-1 sp pc" or "running" */
    p = stall_add(p, last, "syscall ", in);
    for (s = in; (s = strstr(s, "0x"));) {
        unsigned long v = 0;
        for (s += 2; (d = *s >= '0' && *s <= '9' ? *s - '0' : (*s | 32) - 'a' + 10) < 16; ++s)
            v = v << 4 | d;
        sp = pc, pc = v; /* the last two */
    }
    stall_read(in, "/proc/meminfo");
    p = stall_add(p, last, "", stall_find(in, "MemAvailable:"));
    stall_read(in, "/proc/vmstat");
    p = stall_add(p, last, "", stall_find(in, "pgmajfault "));
    p = stall_add(p, last, "", stall_find(in, "workingset_refault_file "));
    /* The stack's words that could be code, as --prof's, read in place: from a blocked thread's sp
     * up to the main stack's top is its own stack, mapped; no other is within 8 MB of that top. */
    if (sp && !(sp & 3) && sp < top && top - sp < 0x800000 && p + 40 < end) {
        p += snprintf(p, 40, "%lu %c %lx 0", tid, state, pc);
        for (unsigned long a = sp; a < sp + 4 * STALL_WORDS && a + 4 <= top && p < end; a += 4) {
            unsigned w = *(const volatile unsigned *)a;
            if (w >= 0x400000 && w < 0x80000000 && !(w & 3)) p += snprintf(p, 10, " %x", w);
        }
        *p++ = '\n';
    }
    if (freeze) { /* a short one, kept on the card: appended while the log is under FREEZE_MAX */
        stall_read(in, "/proc/mounts");
        if (!strstr(in, " /mnt/mmc ")) return;
        mkdir(FREEZE_DIR, 0755);
        if (file_size(FREEZE_LOG) >= FREEZE_MAX) return;
        int fd = open(FREEZE_LOG, 0x80109, 0644); /* O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC */
        if (fd < 0) return;
        char head[64];
        int k = snprintf(head, sizeof head, "== Q2 Core %s, uptime %u s\n", Q2POD_VERSION,
                         (unsigned)(now_ms() / 1000));
        write(fd, head, (unsigned)k), write(fd, out, p - out);
        close(fd);
        return;
    }
    /* O_WRONLY | O_CREAT | O_CLOEXEC, and O_APPEND, or O_TRUNC for the first */
    int fd = open(STALL_FILE, stall.level ? 0x80109 : 0x80301, 0644);
    if (fd < 0) return;
    write(fd, out, p - out);
    fsync(fd);
    close(fd);
    ++stall.level;
}
static void stall_step(void) {
    unsigned now = (unsigned)now_ms(), passes = stall.passes;
    if (passes != stall.seen || pw.ended || pw.suspended || pw.wdt_long) {
        if (passes != stall.seen && stall.level) unlink(STALL_FILE), stall.level = 0;
        stall.seen = passes, stall.at = now, stall.froze = 0;
        return;
    }
    unsigned age = now - stall.at;
    if (Q2CORE_LOGS && !stall.froze && age >= FREEZE_MS && g_backlight_status) stall.froze = 1, stall_write_as(age, 1);
    if (stall.level < 2 && age >= (stall.level ? STALL_AGAIN_MS : STALL_MS)) stall_write(age);
}
static void *stall_watch(void *arg) {
    for (;;) usleep((Q2CORE_LOGS && g_backlight_status ? FREEZE_POLL_MS : STALL_POLL_MS) * 1000), stall_step();
    return arg;
}
static void wdt_set(int on) { /* Standby's suspend and the resume after it; a clean end */
    int ms = WDT_MS;
    if (pw.wdt > 0) ioctl(pw.wdt, on ? WDT_START : WDT_STOP, &ms);
}
static void wdt_span(int ms) {
    ioctl(pw.wdt, WDT_STOP, 0);
    ioctl(pw.wdt, WDT_START, &ms);
}
/* A known long pass is starting (an import's tag reads, a folder add's loads): WDT_LONG_MS for it,
 * and the next pass, once it has returned, WDT_MS again */
void ringnav_wdt_long(void) {
    if (pw.ended || pw.wdt <= 0 || pw.wdt_long) return;
    pw.wdt_long = 1;
    wdt_span(WDT_LONG_MS);
}
static void wdt_poll(void) {
    if (pw.ended || pw.wdt < 0) return;
    ++stall.passes;
    if (pw.wdt && pw.wdt_long) {
        pw.wdt_long = 0;
        wdt_span(WDT_MS);
    } else if (pw.wdt)
        ioctl(pw.wdt, WDT_FEED, 0);
    if (pw.wdt) return;
    int fd = open(WDT_DEV, 0x80002), ms = WDT_MS; /* O_RDWR, as libhardware2, | O_CLOEXEC (MIPS) */
    pw.wdt = fd > 0 && !ioctl(fd, WDT_START, &ms) ? fd : -1;
    if (fd > 0 && pw.wdt < 0) close(fd);
    unsigned long tid;
    if (pw.wdt > 0 && !pthread_create(&tid, 0, stall_watch, 0)) pthread_detach(tid);
}
/* The state record (docs/internals.md#watchdog): /mnt/data/q2-state says what the Q2 is doing, one
 * line rewritten whole (blob_io) whenever it changes: the screen, Standby's suspend, the cable, the
 * battery, playback and its output. A clean end removes it; one still there at boot means a
 * forced restart (or the battery), and S90play puts it in q2-crash.log (docs/boot.md). */
#define STATE_FILE "/mnt/data/q2-state"
static void state_poll(void) {
    static const char *const play[] = { "?", "stopped", "playing", "paused" };
    static const char *const out[] = { "jack", "bluetooth", "usb" };
    if (pw.ended) return;
    unsigned ps = (unsigned)mclGetPlayStatus(), ow = (unsigned)mclGetOutputWay();
    unsigned pct = (unsigned)I(g_power_capacity, 0);
    if (pct > 100) pct = 100;
    if (ps > 3) ps = 0;
    if (ow > 2) ow = 0;
    /* the line's own values in one number, so a pass with none changed writes no text */
    unsigned key = 1u << 31 | (g_backlight_status != 0) | (pw.suspended != 0) << 1 |
                   (g_usbdet_value != 0) << 2 | pct << 3 | ps << 10 | ow << 12;
    if (key == pw.state) return;
    pw.state = key;
    char s[96];
    int n = snprintf(s, sizeof s, "screen:%s power:%s cable:%s battery:%u play:%s out:%s\n",
                     g_backlight_status ? "on" : "off", pw.suspended ? "suspending" : "running",
                     g_usbdet_value ? "in" : "out", pct, play[ps], out[ow]);
    blob_io(STATE_FILE, STATE_FILE ".tmp", s, (unsigned)n, 1); /* once a change: not each pass */
}
/* Test builds: Reports/power-log.txt, a line a clean end. An Auto Power Off, a Sleep Timer's and a pressed one all left
 * nothing behind, so a Q2 that "just turned off" could not say which it was (Q2 Core 2.0.1). */
static void power_record(void) {
    if (!Q2CORE_LOGS || !card_mounted()) return;
    static const char *const play[] = { "?", "stopped", "playing", "paused" };
    unsigned ps = (unsigned)mclGetPlayStatus(), now = (unsigned)time_now_ms();
    long t = time(0);
    int tm[16];
    char s[256];
    localtime_r(&t, tm);
    int n = snprintf(s, sizeof s,
                     "%04d-%02d-%02d %02d:%02d:%02d Q2 Core %s: up %u s, %s, last played %u s ago, screen %s, battery %u%%, "
                     "auto off %d, standby %d, sleep timer %d (%d s)\n",
                     tm[5] + 1900, tm[4] + 1, tm[3], tm[2], tm[1], tm[0], Q2POD_VERSION, (unsigned)(now_ms() / 1000),
                     play[ps < 4 ? ps : 0], pw.heard ? (now - pw.heard) / 1000 : 0, g_backlight_status ? "on" : "off",
                     (unsigned)I(g_power_capacity, 0), g_savepower_mode, g_standbyflag, SLEEP_ON, SLEEP_SECS);
    mkdir(FREEZE_DIR, 0755);
    int fd = open(FREEZE_DIR "/power-log.txt", 0x80109, 0644); /* O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC */
    if (fd < 0) return;
    write(fd, s, (unsigned)n);
    fsync(fd);
    close(fd);
}
/* A clean end: power-off, Restart, a firmware update, Rockbox. Nothing to report at the next boot.
 */
void ringnav_clean_end(void) {
    /* every call's: an update's dialog is a clean end as it opens, and its reboot one more */
    volume_save_flush();
    playback_flush(); /* a skip's place still held: a stopped Restart saves no queue of its own */
    if (pw.ended) return;
    pw.ended = 1;
    wdt_set(0);
    power_record();
    durations_shutdown(1);
    mix_stop(1);
    unlink(STATE_FILE);
    unlink(STALL_FILE); /* one the thread hadn't removed yet: S90play's next demo never would */
    coverflow_clean_end();
}
/* Reboot record (docs/internals.md#bluetooth-boot-reconnect): when its Bluetooth controller never
 * answers rtk_hciattach, stock's openBluetooth sets bt_rtk_error, checkBluetoothStatus makes that
 * bt_initstatus BT_ABNORMAL, and on_wm_idle_status, on its next pass, shows "Bluetooth abnormal"
 * and calls device_reboot (0x4f4aa8 and 0x4f4cbc, its only direct callers). A Q2 whose radio
 * module is dead reboots at every boot, and each was a clean end: nothing on the card said why.
 * So ringnav_reboot has this leave S90play's q2-crash.log first, as a crash would, whole then
 * renamed: the date, the reason with the status, the uptime and the caller, dmesg's tail and, when
 * S90play keeps demo's stderr (/tmp/q2-demo.err), its tail, where rtk_hciattach says what failed.
 * The next boot moves it to the card. Restart, a factory reset, the power-off page's long press and
 * a firmware update's countdown reboot through device_reboot on purpose: nothing for them. Through
 * system(), as S90play's shell writes the log; device_reboot follows with the reboot itself. */
#define BT_ABNORMAL (-102)
void reboot_record(void *caller) {
    int status = I(bt_initstatus, 0);
    if (status != BT_ABNORMAL) return;
    char cmd[512];
    int n = snprintf(
        cmd, sizeof cmd,
        "{ echo \"== date\"; date; echo \"== reboot\"; "
        "echo \"bluetooth abnormal: bt_initstatus %d, "
        "$(cut -d' ' -f1 /proc/uptime) s after boot, from %p\"; "
        "echo \"== dmesg\"; dmesg | tail -n 200; "
        "[ -f /tmp/q2-demo.err ] && { echo \"== stderr\"; tail -n 60 /tmp/q2-demo.err; }; } "
        "> /mnt/data/q2-crash.log.tmp 2>&1; "
        "mv /mnt/data/q2-crash.log.tmp /mnt/data/q2-crash.log; sync",
        status, caller);
    if (n > 0 && n < (int)sizeof cmd) system(cmd);
}
/* Settings writer (docs/internals.md#settings-writer): every save, stock's and the payload's, is
 * stock's toolsWriteConfig. It rebuilds the file in /tmp/tmp.cfg, then toolsCopyFile reopens the
 * settings file with "w" and copies that over it, checking no write. A crash, a forced restart or
 * an empty battery between that truncate and the last write (the flash is mounted sync), or a
 * full /tmp, left config.ini empty or cut short, and config_init copies the default file in only
 * when there is none: every setting read as its default from then on.
 * Hooked, stock rewrites a copy beside the file, <path>.new, which takes the file's place by
 * rename once it is on the flash and holds every line the file did. Anything else leaves the file
 * as it was and fails the save. A file not there yet has nothing to lose and is stock's to
 * create. A value the file already reads as is not written again: stock saves the play mode at
 * every boot, and ringnav_output the volume at each Bluetooth connect and disconnect. An empty one
 * always is, as it reads like a missing key.
 * One save runs at a time: /tmp/tmp.cfg and the copy are one name each. Every save is the UI
 * thread's today, so the mutex is for the first one a worker makes.
 *
 * ponytail: the check counts lines, it doesn't compare them: a copy cut inside its last line
 * passes, and so does one a line or two short when the save added a key or a section. Compare the
 * copy with the file line by line if one is ever seen. */
/* A file's lines that toolsWriteConfig keeps: one with a character in it and no NUL (it drops a
 * blank line, and a NUL ends what it reads of one). With `sync`, once the file is on the flash;
 * a folder has none and is synced alone. -1 when it can't be opened or synced. */
static int kept_lines(const char *path, int sync) {
    char buf[256];
    int n, count = 0, held = 0; /* held, this line: 1 a character seen, -1 a NUL */
    void *f = fopen(path, "rb");
    if (!f) return -1;
    if (sync && fsync(fileno(f)))
        count = -1;
    else {
        while ((n = fread(buf, 1, sizeof buf, f)) > 0)
            for (int i = 0; i < n; i++)
                if (buf[i] == '\n')
                    count += held > 0, held = 0;
                else if (!buf[i])
                    held = -1;
                else if (!held && (unsigned char)buf[i] > ' ')
                    held = 1;
        count += held > 0; /* stock's default config.ini ended without a newline up to V1.36 */
    }
    fclose(f);
    return count;
}
int ringnav_config_write(const char *path, const char *section, const char *key,
                         const char *value) {
    char fresh[300], held[256] = ""; /* toolsReadConfig's line: 255 bytes at most */
    int result = -1;
    pthread_mutex_lock(pw.config_mutex);
    if (*value) toolsReadConfig(path, section, key, held, "");
    if (*value && !strcmp(held, value))
        result = 0; /* what every reader reads already */
    else if (access(path, 0) || snprintf(fresh, sizeof fresh, "%s.new", path) >= (int)sizeof fresh)
        result = stock_config_write_trampoline(path, section, key, value);
    else {
        int had = kept_lines(path, 0);
        int now = had < 0 || toolsCopyFile(path, fresh) < 0 ||
                          stock_config_write_trampoline(fresh, section, key, value)
                      ? -1
                      : kept_lines(fresh, 1);
        if (now > 0 && now >= had && !rename(fresh, path)) {
            char *slash = strrchr(fresh, '/');
            result = 0;
            if (slash) *slash = 0, kept_lines(fresh, 1); /* the folder: the rename, on the flash */
        } else
            unlink(fresh);
    }
    pthread_mutex_unlock(pw.config_mutex);
    return result;
}
/* Standby limit (docs/internals.md#standby-limit): device_standby puts the radios, the card and the
 * DAC down, then toolsIntoStandby suspends to RAM ("mem" to /sys/power/state) and returns once
 * something resumes it. With a limit, the RTC's wake alarm is set that far ahead first and cleared
 * after. A resume at or past the alarm is the alarm's, and the next UI loop pass powers off as
 * stock's Auto power-off does (poweroff_page), unless a cable is in or the music plays. A key or
 * anything else that resumes it sooner leaves it on, and the next Standby counts from zero.
 * Without the RTC's time, or with an alarm it refuses, Standby is stock's. */
#define RTC_NOW "/sys/class/rtc/rtc0/since_epoch"
#define RTC_ALARM "/sys/class/rtc/rtc0/wakealarm"
static unsigned rtc_now(void) { /* the RTC's seconds since 1970 (UTC, RTC_WRITE); 0 unreadable */
    char s[16];
    void *f = fopen(RTC_NOW, "rb");
    if (!f) return 0;
    unsigned n = fread(s, 1, sizeof s, f), t = 0;
    fclose(f);
    for (unsigned i = 0; i < n && s[i] >= '0' && s[i] <= '9'; ++i) t = t * 10 + s[i] - '0';
    return t;
}
static int rtc_alarm(unsigned at) { /* 0 clears it; one already set refuses another (EBUSY) */
    char s[16];
    void *f = fopen(RTC_ALARM, "w");
    if (!f) return 0;
    unsigned n = (unsigned)tk_snprintf(s, sizeof s, "%u", at);
    int ok = fwrite(s, 1, n, f) == n;
    return !fclose(f) && ok;
}
int ringnav_standby(void) {
    static const unsigned hours[] = { 0, STANDBY_LIMIT_1, STANDBY_LIMIT_2, STANDBY_LIMIT_3 };
    pod_settings();
    /* Q2 Core 1.2.5: charging under the limit wakes every CHARGE_WAKE_S, so charge_poll can stop
     * it (the limit's own alarm, if sooner, still wins and still powers off) */
    int charge_wake = st.charge_limit && g_usbdet_value;
    unsigned start = st.standby_limit || charge_wake ? rtc_now() : 0;
    unsigned limit_at = st.standby_limit ? start + hours[st.standby_limit] * 3600 : 0;
    unsigned wake_at = charge_wake ? start + CHARGE_WAKE_S : 0;
    unsigned alarm = limit_at && (!wake_at || limit_at < wake_at) ? limit_at : wake_at;
    int armed = start && rtc_alarm(0) && rtc_alarm(alarm);
    mix_stop(1); /* Standby unmounts the card: Start Mix's pass over new songs ends first */
    volume_save_flush(); /* the battery may not last the suspend */
    playback_flush();
    pw.suspended = 1;
    state_poll(); /* the record a resume that never comes leaves behind */
    wdt_set(0);   /* it would count through the suspend */
    int result = stock_standby_trampoline();
    wdt_set(1);
    pw.suspended = 0; /* the next pass records the resume */
    pw.card_quiet = 1, pw.card_at = (unsigned)time_now_ms();
    if (armed) {
        unsigned now = rtc_now();
        rtc_alarm(0);
        pw.standby_off = limit_at && now >= limit_at;
    }
    return result;
}
static void standby_poll(void) {
    if (!pw.standby_off) return;
    pw.standby_off = 0;
    if (!g_usbdet_value && mclGetPlayStatus() != 2) navigator_to("poweroff_page");
}
/* The card's unmount (docs/internals.md#standby-limit): device_standby runs
 * system("umount /mnt/mmc") 100 ms after it stops the player, ignores the result and removes the
 * card's driver (rmmod soc_msc) next. A file still open on the card (the player letting go of its
 * track, a cover read, an app's download) fails that umount, and the driver's removal leaves the
 * volume marked dirty: the resume's "Volume was not properly unmounted", and whatever was still to
 * be written lost. USB storage's page (usbmode_page_init) runs and ignores the same command with
 * the card exported already, so there the Q2 and the computer would both write to the volume.
 * CARD_UMOUNTS (tools/build.py) has both calls come here, with stock's command:
 * a sync, then the command again every UMOUNT_WAIT_US while /proc/mounts still has the card
 * (card_mounted: one that worked takes off only the last of two partitions mounted there), up to
 * UMOUNT_TRIES. Still mounted, what holds it goes to UMOUNT_LOG (/mnt/data:
 * the card is going), the volume is remounted read-only, which writes it out and marks a FAT volume
 * clean only when no file on it is open for writing (readers don't matter; with a writer the kernel
 * refuses, EBUSY, and the refusal is in UMOUNT_LOG), and detached (umount -l). */
#define UMOUNT_TRIES 20 /* tries, UMOUNT_WAIT_US apart: 2 s at most */
#define UMOUNT_WAIT_US 100000
#define UMOUNT_LOG "/mnt/data/q2-card-busy"
int ringnav_card_umount(const char *cmd) {
    system("sync");
    for (int i = 0; i < UMOUNT_TRIES; ++i) {
        if (i) usleep(UMOUNT_WAIT_US);
        system(cmd);
        if (!card_mounted()) return 0;
        if (g_usblink_status == 2) system("killall -q head"); /* a Wi-Fi Transfer that began since (q2cgi) */
    }
    /* each process with a file or its directory on the card: pid, name, the links */
    system("for p in /proc/[0-9]*; do l=$(ls -l $p/fd $p/cwd 2>/dev/null | grep /mnt/mmc) && "
           "echo \"${p#/proc/} $(cat $p/comm) $l\"; done > " UMOUNT_LOG " 2>&1");
    int readonly = !system("mount -o remount,ro /mnt/mmc 2>>" UMOUNT_LOG);
    /* ponytail: a file still open for writing after 2 s leaves the volume dirty, as stock did; stop
     * that writer before the unmount if reports show it. */
    system("sync"); /* the first sync is up to 2 s old; the remount may have been refused */
    int result = system("umount -l /mnt/mmc");
    pw.usb_retry = g_usblink_status == 2 && readonly && !result;
    return result;
}
/* A reader can keep the detached volume read-only past USB storage's end, and stock's one mount then
 * fails. Its two mounts again, from the card's poll, until one works or the card goes. */
static int usb_remount(int mounted) {
    if (!pw.usb_retry || (g_usblink_status != 0 && g_usblink_status != 3)) return mounted;
    char dev[64] = "", cmd[100];
    if (mounted || access("/tmp/mmc_add", 0)) {
        pw.usb_retry = 0;
        return mounted;
    }
    get_mountdev(dev);
    if (!dev[0]) return 0;
    tk_snprintf(cmd, sizeof cmd, "ntfs-3g %s /mnt/mmc", dev);
    if (system(cmd)) {
        tk_snprintf(cmd, sizeof cmd, "mount %s /mnt/mmc", dev);
        if (system(cmd)) return 0;
    }
    pw.usb_retry = 0;
    return card_mounted();
}
/* User boot logo (docs/boot.md): the card's LOGO_SRC is kept as LOGO_DST, which the splash shows at
 * power-on, each time the card is mounted (boot, the end of USB storage). A 375x320 one is turned
 * upright by stock ffmpeg; anything but a 320x375 baseline JPEG is refused and LOGO_DST kept. With
 * no JPEG, the card's LOGO_PNG, of any size, is fitted to the screen and saved as that JPEG. No
 * card file, no LOGO_DST: the stock logo again. The thread keeps ffmpeg and flash off the UI; the
 * poll toasts its failure. */
#define LOGO_SRC "/mnt/mmc/boot/boot-logo.jpg"
#define LOGO_PNG "/mnt/mmc/boot/boot-logo.png"
/* the screen as it is looked at, 375x320, then a quarter clockwise as the panel is */
#define LOGO_FIT \
    "scale=375:320:force_original_aspect_ratio=decrease,pad=375:320:(ow-iw)/2:(oh-ih)/2,transpose=1"
#define LOGO_DST "/mnt/data/boot-logo.jpg"
#define LOGO_ROT "/tmp/boot-logo.jpg"
#define LOGO_MAX (512 * 1024)
#define LOGO_SEEN "/mnt/data/boot-logo.bad" /* the refused card file: size, mtime */
static const char logo_refused[] = "Boot Logo Not Supported\nUse a PNG or a 320 x 375 JPEG.";
/* tools/build.py's jpeg_size: w << 16 | h of a baseline 8-bit three-component JPEG, the only kind
 * stock display_logo draws right; 0 for anything else. */
unsigned jpeg_size(const unsigned char *b, unsigned n) {
    unsigned i = 2, m, size;
    if (n < 2 || b[0] != 0xff || b[1] != 0xd8) return 0;
    while (i < n) {
        if (b[i] != 0xff) return 0;
        while (i < n && b[i] == 0xff) i++;
        if (i >= n) return 0;
        m = b[i++];
        if (m == 0xd9 || m == 0xda || m == 0 || m == 0xd8) return 0;
        if (m == 1 || (m >= 0xd0 && m <= 0xd7)) continue;
        if (i + 2 > n || (size = b[i] << 8 | b[i + 1]) < 2 || i + size > n) return 0;
        if (m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc) {
            if (size < 8 || size != 8 + 3u * b[i + 7] || m != 0xc0 || b[i + 2] != 8 ||
                b[i + 7] != 3)
                return 0;
            unsigned h = b[i + 3] << 8 | b[i + 4], w = b[i + 5] << 8 | b[i + 6];
            return w && h ? w << 16 | h : 0;
        }
        i += size;
    }
    return 0;
}
static void *logo_sync(void *unused) {
    unsigned n = 0, old_n;
    unsigned char *b = 0, *old = 0;
    const char *err = logo_refused, *src = LOGO_SRC;
    int png = 0, gone = 0;
    if (access(LOGO_SRC, 0)) {
        /* ENOENT on a mounted card only: another error, or a card gone since the mount, keeps it */
        gone = *__errno_location() == 2;
        png = !access(LOGO_PNG, 0), src = png ? LOGO_PNG : 0;
        if (!png) gone = gone && *__errno_location() == 2;
    }
    if (!src) {
        err = 0;
        if (gone && card_mounted()) unlink(LOGO_DST);
    } else if (png || ((b = read_all(src, LOGO_MAX, &n)) && jpeg_size(b, n) == (375u << 16 | 320))) {
        free(b),
            b = 0; /* landscape: ffmpeg turns it a quarter clockwise (coverflow.c's ff_thumb) */
        int pid = fork();
        if (!pid) {
            child_oom_first();
            execl("/usr/bin/ffmpeg", "/usr/bin/ffmpeg", "-nostdin", "-v", "quiet", "-i", src, "-vf",
                  png ? LOGO_FIT : "transpose=1", "-frames:v", "1", "-pix_fmt", "yuvj444p", "-q:v",
                  "2", "-f", "mjpeg", "-y", LOGO_ROT, (char *)0);
            child_exit(127);
        }
        unsigned left = FF_WAIT_MS;
        int status = ff_reap(pid, &left); /* -1: a refused fork */
        if (!status) b = read_all(LOGO_ROT, LOGO_MAX, &n);
        if (status == 9)
            err = 0; /* killed (hung, or memory short): the file's no fault, the old stays */
        unlink(LOGO_ROT);
    }
    if (b && jpeg_size(b, n) == (320u << 16 | 375)) {
        old = read_all(LOGO_DST, LOGO_MAX, &old_n);
        if ((old && old_n == n && !memcmp(old, b, n)) ||
            blob_io(LOGO_DST, LOGO_DST ".tmp", b, n, 1))
            err = 0; /* the same bytes are not written again each boot */
        else
            unlink(LOGO_DST ".tmp"), err = "Couldn't Save Boot Logo";
    }
    free(b), free(old);
    unsigned sb[36], seen[2], key[2];
    if (err == logo_refused &&
        !__xstat(3, src, sb)) { /* LOGO_SEEN names the file last refused */
        /* ponytail: the key is size + mtime (2 s on FAT), so another bad file of the same size and
         * time stays silent; the record is written before the toast shows, so a power cut or a
         * missed 2 s toast leaves the file recorded as told. A failed stat records nothing. */
        key[0] = sb[12], key[1] = sb[16]; /* size, mtime */
        if (BLOB_IO(LOGO_SEEN, seen, 0) && !memcmp(seen, key, sizeof key))
            err = 0; /* said at an earlier mount: once a file, not each power-on */
        else
            BLOB_IO(LOGO_SEEN, key, 1);
    } else if (err != logo_refused)
        unlink(LOGO_SEEN); /* a good logo, or none: the same bad file put back is told again */
    /* Startup Screen (bootanim.c): made once from Settings, never at a mount */
    pw.logo_err = err;
    pw.logo_busy = 0;
    return 0;
}
int card_mounted(void) {
    char m[4096]; /* ponytail: the Q2's few mounts fit (remote.c's card_mounted) */
    void *f = fopen("/proc/mounts", "rb");
    if (!f) return 0;
    unsigned n = fread(m, 1, sizeof m - 1, f);
    fclose(f);
    m[n] = 0;
    return strstr(m, " /mnt/mmc ") != 0;
}
int card_none(void) { return !g_otg_status && !card_mounted(); }
/* Q2 Core 1.4.7 (a Q2 started with its card out kept the old library, then
 * played nothing and scanned 0 songs, with no word why): NOCARD_MS after the first lit poll, a
 * start-up with no card says so once, over whatever is up (the lock screen, Home). Stock says only
 * when a card goes in or out while on. */
#define NOCARD_MS 8000u
void toast_ms(const char *text, int ms); /* navigation.c */
static unsigned nocard_from __attribute__((section(".scratch")));
static int nocard_said __attribute__((section(".scratch")));
static void nocard_poll(unsigned now, int mounted) {
    if (nocard_said) return;
    if (!nocard_from) nocard_from = now | !now;
    if (now - nocard_from < NOCARD_MS) return;
    nocard_said = 1;
    if (!mounted && !g_otg_status) toast_ms("No SD Card", 3000);
}
static void logo_poll(void) {
    unsigned now = time_now_ms();
    const char *said = pw.logo_err;
    if (said) pw.logo_err = 0, toast(said); /* first: a toast's dialog polls here again */
    /* Mount edges (boot, USB storage's end) come lit; dark it keeps its edge for the first lit
     * poll. */
    if (!g_backlight_status || pw.logo_busy || (pw.logo_at && now - pw.logo_at < CHARGE_POLL_MS))
        return;
    pw.logo_at = now | !now;
    int mounted = usb_remount(g_usblink_status == 2 ? 0 : card_mounted());
    if (g_usblink_status != 2) nocard_poll(now, mounted);
    unsigned long tid;
    if (mounted && !pw.logo_mounted) {
        ratings_copy_due(); /* another card, or the copy gone over USB storage */
        pw.logo_busy = 1;
        if (pthread_create(&tid, 0, logo_sync, 0)) {
            pw.logo_busy = 0; /* the edge is tried again next poll */
            return;
        }
        pthread_detach(tid);
    }
    pw.logo_mounted = mounted;
}

#if Q2POD_DEV
/* --dev builds only, never a release: /mnt/data/q2open.txt names a screen, a navigator path such as poweroff_page or
 * dialog/autoshutdown_dialog. It is read each half second, removed and opened, so the emulator can photograph the
 * screens it can't reach (USB, AirPlay, power) */
#define DEV_OPEN_FILE "/mnt/data/q2open.txt"
static void dev_open_poll(void) {
    static unsigned last;
    unsigned now = time_now_ms();
    if (now - last < 500) return;
    last = now;
    char name[96];
    void *f = fopen(DEV_OPEN_FILE, "rb");
    if (!f) return;
    int n = (int)fread(name, 1, sizeof name - 1, f);
    fclose(f);
    unlink(DEV_OPEN_FILE);
    while (n > 0 && (unsigned char)name[n - 1] <= ' ') --n;
    if (n <= 0) return;
    name[n] = 0;
    if (*name == '@') {
        for (int i = 0; setting_label(i); ++i)
            if (!strcmp(setting_label(i), name + 1)) return setting_open(i);
        return;
    }
    navigator_to(name);
}
#else
static void dev_open_poll(void) {}
#endif

/* Auto Power Off counts idle time only. Stock's count (check_to_poweroption) stands still while
 * music plays and goes on from there at the pause, and it runs with a cable in and through a
 * library scan; Artwork's build held it off on its own page alone. Here each of them starts it
 * again, so the time is the whole time since the last of them. A video, Wi-Fi Transfer, song
 * lengths, Start Mix's listening, a playlist's pictures and an update's download do so themselves.
 * Standby's own count is left as it is. */
static void apo_poll(void) {
    if (!g_savepower_mode && !Q2CORE_LOGS) return;
    unsigned now = (unsigned)time_now_ms();
    if (pw.apo_at && now - pw.apo_at < 1000) return;
    pw.apo_at = now | 1;
    if (mclGetPlayStatus() == 2) pw.heard = now | 1;
    if (mclGetPlayStatus() == 2 || g_usbdet_value || library_scanning() || coverflow_preparing(0, 0))
        reset_poweroptions_timer(0, 1, 0);
}

/* Auto Power Off is 10 minutes out of the box from 1.9.9 on (tools/build.py's default config). A Q2
 * that comes from an older version has the old default, Off, in its config.ini: its first start of
 * 1.9.9 takes 10 minutes too, once (Q2POD APOTEN). Another time or Standby picked stays, and so does
 * an Off picked later: the mark is made whatever the setting was. The mark comes last, so a start
 * cut short asks again. */
static void apo_first(void) {
    if (pw.apo_ten) return;
    pw.apo_ten = 1;
    if (config_value("Q2POD", "APOTEN", 2, 0)) return;
    if (!g_savepower_mode && !g_standbyflag) {
        g_savepower_mode = 4;
        write_int_config(4, "SYSSET", "SAVEPOWERMODE");
        reset_poweroptions_timer(0, 1, 0);
    }
    write_int_config(1, "Q2POD", "APOTEN");
}

/* Every UI loop pass (navigation.c's main loop): Power's settings, then each poll. */
void wifi_chip_poll(void);
void light_poll(void); /* theme_engine.c: a Light Mode half change inks every label again */
void power_poll(void) {
    dev_open_poll();
    pod_settings();
    wifi_chip_poll(); /* wifi_chip.c */
    /* Q2 Core 1.4.5: In-Vehicle Mode is gone, its row too. A Q2 that had it on
     * gets it off once, saved, as stock's own row turned it off (pod_click's old branch). */
    if (g_carmode) {
        g_carmode = 0;
        g_carmode_state = 0;
        write_int_config(0, "SYSSET", "CARMODE");
    }
    apo_first();
    light_poll();
    durations_poll();
    mix_poll();
    autoplay_poll();
    coverflow_tail();
    charge_poll();
    standby_poll();
    apo_poll();
    logo_poll();
    ratings_copy_poll();
    favourites_poll();
    wdt_poll();
    state_poll();
    netupdate_poll();
}
