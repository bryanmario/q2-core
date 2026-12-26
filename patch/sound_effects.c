/* Real Surround Sound and Non-Oversampling (Q2 Core 1.9.0), two Playback settings that are on from the start.
 *
 * Real Surround Sound (surround.c, in hciplayer's filter): headphones sound like speakers in a room. Its page has the
 * switch, then one each for wired headphones and for Bluetooth's. It is for headphones alone: never Line Out, USB, a
 * car or a Bluetooth speaker, whose own room it would double. SURROUND_FILE tells the filter, as MONO_FILE does.
 *
 * Non-Oversampling: the DAC's fifth filter, which is none. Off is the one the Q2 comes with. The jacks' only: with
 * Bluetooth the DAC is not used. */
#include "navigation.h"

#define BT_DEVICES PEQ_ROOT "/mnt/data/bluetooth" /* bluetoothd's: <the Q2's address>/<a device's>/info */
#define FILTER_STOCK 3
#define FILTER_NONE 4
int headset_headphones(char *mac); /* headset.c */
enum { SR_ALL, SR_WIRED, SR_BT, SR_N };
static const char *const sr_keys[SR_N] = { "SURROUND", "SURROUNDWIRED", "SURROUNDBT" };
static const char *const sr_names[SR_N] = { "Real Surround Sound", "Wired Headphones", "Bluetooth Headphones" };
static struct {
    int read, on[SR_N];
    int nos; /* 0 unread, else 1 + the value */
    unsigned at;
    volatile int *flag;
    char mac[20]; /* the Bluetooth device speaker is about */
    int speaker;
} fx1 __attribute__((section(".scratch")));

static int sr_on(int i) {
    if (!fx1.read) {
        for (int k = 0; k < SR_N; ++k) fx1.on[k] = config_value("Q2POD", sr_keys[k], 2, 1);
        fx1.read = 1;
    }
    return fx1.on[i];
}

/* A paired device's class of device, or -1. */
static int bt_class(const char *mac) {
    int cls = -1;
    void *dir = opendir(BT_DEVICES);
    for (struct dirent *e; dir && cls < 0 && (e = readdir(dir));) {
        char path[320], text[1024];
        if (strlen(e->d_name) != 17) continue;
        tk_snprintf(path, sizeof path, BT_DEVICES "/%s/%s/info", e->d_name, mac);
        void *f = fopen(path, "r");
        if (!f) continue;
        text[fread(text, 1, sizeof text - 1, f)] = 0;
        fclose(f);
        const char *at = strstr(text, "\nClass=0x");
        if (!at) continue;
        cls = 0;
        for (at += 9;; ++at) {
            int c = *at | 32, d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) break;
            cls = cls << 4 | d;
        }
    }
    if (dir) closedir(dir);
    return cls;
}
/* A car or a speaker by its class: audio's hands-free, loudspeaker, portable, car and hi-fi kinds. Unknown is
 * headphones, and is asked again. */
static int bt_speaker(const char *mac) {
    if (!strcmp(mac, fx1.mac)) return fx1.speaker;
    int cls = bt_class(mac), kind = cls >> 2 & 63;
    if (cls < 0) return 0;
    tk_snprintf(fx1.mac, sizeof fx1.mac, "%s", mac);
    return fx1.speaker = (cls >> 8 & 31) == 4 && (kind == 2 || kind == 5 || kind == 7 || kind == 8 || kind == 10);
}

/* Each UI pass (playback_poll), looked at twice a second: what plays, and whether it gets the room. */
void surround_poll(void) {
    unsigned now = time_now_ms();
    if (fx1.at && now - fx1.at < 500) return;
    fx1.at = now | 1;
    char mac[32] = "";
    int way = sr_on(SR_ALL) ? headset_headphones(mac) : 0;
    int on = way == 1 ? sr_on(SR_WIRED) : way == 2 ? sr_on(SR_BT) && !bt_speaker(mac) : 0;
    if (on) peq_chain();
    if (!fx1.flag && (!on || !(fx1.flag = shared_int(SURROUND_FILE ".tmp", SURROUND_FILE)))) return;
    *fx1.flag = on;
}

#define SR_ROW "_surround_row" /* Playback's */
static const char *const sr_rows[SR_N] = { "_sr0", "_sr1", "_sr2" }, *const sr_caps[SR_N] = { "_sc0", "_sc1", "_sc2" };
static void *named(const char *name) { return widget_lookup(window_manager(), name, 1); }
static void sr_show(void) {
    void *row = named(SR_ROW);
    if (row) list_value(row, sr_names[0], sr_on(SR_ALL) ? "On" : "Off");
    for (int i = 0; i < SR_N; ++i) {
        void *label = named(sr_rows[i]), *cap = named(sr_caps[i]);
        if (label) list_toggle(label, sr_names[i], sr_on(i));
        if (!i) continue; /* the two are dim while it is off */
        if (label) widget_set_opacity(row_item(label), sr_on(SR_ALL) ? 255 : 107);
        if (cap) widget_set_opacity(cap, sr_on(SR_ALL) ? 255 : 107);
    }
}
static int sr_click(void *ctx, void *event) {
    int i = (int)(long)ctx;
    if (i && !sr_on(SR_ALL)) {
        toast("Turn On Real Surround Sound First");
        return 0;
    }
    write_int_config(fx1.on[i] = !sr_on(i), "Q2POD", sr_keys[i]);
    fx1.at = 0; /* heard at once */
    surround_poll();
    sr_show();
    return 0;
}
/* Playback's row, which opens the page. */
void *surround_row(void *view, int (*open)(void *, void *), void *ctx) {
    void *label = list_row(view, "playset_balance", open, ctx);
    widget_set_name(label, SR_ROW);
    list_value(label, sr_names[0], sr_on(SR_ALL) ? "On" : "Off");
    return label;
}
/* The page's rows, into rows (their labels). */
void surround_page(void *view, void *rows[3]) {
    for (int i = 0; i < SR_N; ++i) {
        rows[i] = list_row(view, "playset_balance", sr_click, (void *)(long)i);
        widget_set_name(rows[i], sr_rows[i]);
    }
}
void surround_lines(void *view, void *rows[3]) {
    static const char *const lines[SR_N] = { "Makes headphones sound like speakers\nin a room.",
                                             "Headphones connected with a cable.", "Not used for cars or speakers." };
    for (int i = 0; i < SR_N; ++i) widget_set_name(list_caption_after(view, row_item(rows[i]), lines[i]), sr_caps[i]);
    sr_show();
}

int nos_on(void) {
    if (!fx1.nos) fx1.nos = 1 + config_value("Q2POD", "NONOVERSAMPLING", 2, 1);
    return fx1.nos - 1;
}
/* Before stock puts the saved filter back at boot (playback.c ringnav_bootmode): ours by the switch. */
void nos_boot(void) {
    int v = nos_on() ? FILTER_NONE : FILTER_STOCK;
    if (config_value("PLAYSET", "FILTER", FILTER_NONE + 1, -1) != v) write_int_config(v, "PLAYSET", "FILTER");
}
#define NOS_ROW "_nos_row"
static int nos_click(void *ctx, void *event) {
    int v = !nos_on();
    fx1.nos = 1 + v;
    write_int_config(v, "Q2POD", "NONOVERSAMPLING");
    config_filtermode(v ? FILTER_NONE : FILTER_STOCK);
    void *label = named(NOS_ROW);
    if (label) list_toggle(label, "Non-Oversampling", v);
    return 0;
}
void *nos_row(void *view) {
    void *label = list_row(view, "playset_balance", nos_click, 0);
    widget_set_name(label, NOS_ROW);
    list_toggle(label, "Non-Oversampling", nos_on());
    return label;
}
