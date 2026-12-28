/* Headset I/O stays on one bounded worker; only the UI loop controls players. */
#include "offsets.inc"
#include "peq.h"
#include "playback.h"
#include "stock.h"

extern int stock_pause_trampoline(void);
/* Stock drops an unlisted device's Connected (3) while a link thread waits; adopt it when the wait
 * is for BTLINKMAC (0xa51d18), its Connect running (5); checkBluetoothStatus then judges it last.
 * ponytail: the target's Connect still runs; powered on within its page timeout, both may link. */
static void bt_seen(int event, const char *address);
static void headset_bt_status(int event, char *address, char *name, void *data) {
    char target[32] = { 0 };
    int status = 0;
    bt_seen(event, address);
    if (event == 3 && *(const volatile int *)bt_connectstatus == 1 && !getBtLinkStatus(address) &&
        checkPairDev(address)) {
        getBtLinkItem(getBtLinkSize() - 1, &status, target);
        if (status == 5 && !strcmp(target, (const char *)0xa51d18)) {
            addBtLinkItem(address, 3);
            updateBtLinkStatus(4, target);
            btmeta_refresh();
            return;
        }
    }
    ((void (*)(int, char *, char *, void *))0x4ffb80)(event, address, name, data);
    btmeta_refresh(); /* a car that has just linked gets the song at once */
}
void headset_status_register(void) { btctl_device_status_callback(headset_bt_status, 0); }
/* The connected (3) link, its MAC in mac[32]. */
static int bt_connected(char *mac) {
    int status = 0;
    for (int i = getBtLinkSize(); status != 3 && i-- > 0;) getBtLinkItem(i, &status, mac);
    return status == 3;
}
/* Auto-link would append its target after a connected incoming link; its failure clears both. */
int headset_bt_autolink(char *address) {
    char item[32];
    return !bt_connected(item) && checkPairDev(address);
}
/* Q2 Core 1.2.2: stock's A2DP callback with its receiver event
 * dropped. btrecvA2dpFunc posts event 0x103's states 0x11 and 0x12 to the UI, which opens Shanling's
 * Bluetooth receiver screen (bluetoothrecv_page, bt__recv_pageflag): the Q2 as a phone's speaker,
 * holding local playback while it waits for the other side's sound. A car that links to the Q2 as
 * to a phone set it off now and then: the song loaded and never played, and the screen came back.
 * Q2 Core plays music and receives none, so 0x103 goes nowhere; every other event is stock's. */
/* Q2 Core 1.2.7: the Bluetooth report (a car still found the Q2 a receiver): the A2DP
 * callback's events kept in a ring, and on each change of Bluetooth's state, and BT_REPORT_MS after
 * a link comes up, a record on the card's Reports/bluetooth-log.txt: the flags, the links, the
 * events and demo's stderr's end (S90play's /tmp/q2-demo.err: bluealsa's and hciplayer's words).
 * Q2 Core 1.5.6: a device's every change of state too (event 0x200 and stock's number, its status the
 * address's last two bytes), so a pairing that fails leaves a record, at most one each BT_SEEN_MS; and
 * what the radio, the kernel and Wi-Fi say then. A full log starts over, the old one kept beside it. */
#define BT_LOG_DIR "/mnt/mmc/Reports"
#define BT_LOG BT_LOG_DIR "/bluetooth-log.txt"
#define BT_LOG_MAX 262144
#define BT_REPORT_MS 20000
#define BT_SEEN_MS 5000
#define BT_RADIO                                                                                    \
    "( echo '-- radio:'; hciconfig hci0; echo '-- kernel:'; dmesg | grep -iE "                       \
    "'bluetooth|hci|rtk|rtl|8733|ttyS0' | tail -n 15; echo '-- wifi, load, programs:'; "             \
    "tail -n 1 /proc/net/wireless; cat /proc/loadavg; ps | grep -E "                                 \
    "'bluetoothd|bluealsa|hciattach|q2mpris' | grep -v grep ) >> " BT_LOG " 2>&1 &"
#define BT_ERR "/tmp/q2-demo.err"
#define BT_ERR_TAIL 3072
static struct {
    volatile unsigned head;
    struct {
        unsigned at;
        int event, status;
    } e[32];
    unsigned state, report_at, seen_at;
    volatile int seen; /* a device changed since the last look */
    /* the last device to link, the one gone since, the one the open question is about: an address's
     * last two bytes | 1 << 16, 0 none */
    volatile int came, gone, asking;
} bl __attribute__((section(".scratch")));
static void bt_note(int event, const void *data) { /* the Bluetooth thread's */
    int status = -1;
    if (data) memcpy(&status, (const char *)data + 8, 4); /* as btrecvA2dpFunc reads it */
    unsigned k = bl.head % 32;
    bl.e[k].at = (unsigned)time_now_ms(), bl.e[k].event = event, bl.e[k].status = status;
    __sync_synchronize();
    ++bl.head;
}
static void bt_seen(int event, const char *address) { /* the same thread's */
    int last = 0;
    const char *p = address ? address + strlen(address) : 0;
    for (p = p && p - address >= 5 ? p - 5 : ""; *p; ++p)
        if (*p != ':') last = last << 4 | (*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10);
    unsigned k = bl.head % 32;
    bl.e[k].at = (unsigned)time_now_ms(), bl.e[k].event = 0x200 | event, bl.e[k].status = last;
    __sync_synchronize();
    ++bl.head;
    bl.seen = 1;
    if (event == 3) bl.came = last | 1 << 16, bl.gone = 0;
    if (event == 4) bl.gone = last | 1 << 16;
}
/* Stock's Bluetooth Code question (on_wm_timer_dialog's modal confirminfo_dialog; tools/build.py
 * BT_ASK). Nothing closed it when the car gave up, and the next pairing waited behind it unseen, so
 * one question missed failed the one after too. It closes, as Cancel,
 * once the device that asked is gone (headset_poll, which runs in the dialog's own loop). */
int headset_bt_ask(const char *name, void *prompt) {
    bl.asking = bl.came;
    int answer = navigator_to_with_context(name, prompt);
    bl.asking = 0;
    return answer;
}
static void bt_ask_poll(void) {
    if (!bl.asking || bl.gone != bl.asking) return;
    void *top = window_manager_get_top_window(window_manager());
    if (top && !tk_strcmp(widget_get_prop_str(top, "name", ""), "confirminfo_dialog"))
        dialog_quit(top, 4); /* as the prompt's own Return */
}
static void bt_report(const char *why) {
    if (!Q2CORE_LOGS) return; /* build.py --logs: test builds only */
    static char buf[8192];
    char mac[32];
    int n = 0, fd;
    if (file_size(BT_LOG) >= BT_LOG_MAX) rename(BT_LOG, BT_LOG_DIR "/bluetooth-log-old.txt");
    unsigned now = (unsigned)time_now_ms();
    n += snprintf(buf + n, sizeof buf - n,
                  "== Q2 Core %s, uptime %u s: %s\nbluetooth %d link %d receiver %d output %d play %d\n",
                  Q2POD_VERSION, now / 1000, why, (int)g_bluetoothflag, (int)bt_linkstatus,
                  (int)(signed char)bt__recv_pageflag, mclGetOutputWay(), mclGetPlayStatus());
    /* Q2 Core 1.3.8: the choice itself (1 the Q2 plays, 2 the receiver's), the last A2DP state, the
     * link thread, the output and the page on top */
    void *top = window_manager_get_top_window(window_manager());
    n += snprintf(buf + n, sizeof buf - n, "direction %d a2dp %d connect %d headset %d top %.40s\n",
                  *(const volatile int *)bt_a2dp_direction, *(const volatile int *)a2dp_eventstate,
                  *(const volatile int *)bt_connectstatus, (int)g_headset_output,
                  top ? widget_get_prop_str(top, "name", "") : "");
    for (int i = 0, k = getBtLinkSize(); i < k && i < 8 && n < (int)sizeof buf - 200; ++i) {
        int status = 0;
        memset(mac, 0, sizeof mac);
        getBtLinkItem(i, &status, mac);
        n += snprintf(buf + n, sizeof buf - n, "link %d status %d %.20s\n", i, status, mac);
    }
    unsigned head = bl.head;
    for (unsigned j = head > 32 ? head - 32 : 0; j < head && n < (int)sizeof buf - 200; ++j)
        n += snprintf(buf + n, sizeof buf - n, "event %u s before: 0x%x status 0x%x\n",
                      (now - bl.e[j % 32].at) / 1000, bl.e[j % 32].event, bl.e[j % 32].status);
    /* demo's stderr's last BT_ERR_TAIL bytes: read through, two halves kept turn about */
    static char tail[2][BT_ERR_TAIL / 2];
    int got[2] = { 0, 0 }, t = 0, r;
    if ((fd = open(BT_ERR, 0x80000)) >= 0) { /* O_RDONLY | O_CLOEXEC */
        while ((r = read(fd, tail[t], sizeof tail[t])) > 0) {
            got[t] = r;
            if (r == (int)sizeof tail[t]) t ^= 1, got[t] = 0;
        }
        close(fd);
    }
    n += snprintf(buf + n, sizeof buf - n, "-- demo's stderr, its end:\n");
    for (int h = 0; h < 2; ++h) { /* the older half first */
        int k = (t + 1 + h) % 2, m = got[k];
        if (m > (int)sizeof buf - n - 2) m = (int)sizeof buf - n - 2;
        if (m > 0) memcpy(buf + n, tail[k], (unsigned)m), n += m;
    }
    buf[n++] = '\n';
    mkdir(BT_LOG_DIR, 0755);
    if ((fd = open(BT_LOG, 0x80109, 0644)) < 0) return; /* O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC */
    write(fd, buf, (unsigned)n);
    close(fd);
    if (g_bluetoothflag) system(BT_RADIO);
}
static int bt_a2dp(int event, void *data, void *ctx) {
    bt_note(event, event == 0x103 ? data : 0);
    if (event == 0x103) return 0;
    return btrecvA2dpFunc(event, data, ctx);
}
/* The control thread can discover a boot reconnect before openBluetooth powers the radio. */
int headset_bt_init(void *thread) {
    initBluetoothParam(); /* Lists must exist before callbacks; the later reset would erase links.
                           */
    btctl_set_prompt_callback((void *)0x4fd720, 0);
    headset_status_register();
    btctl_set_a2dp_callback((void *)bt_a2dp, (void *)0x01020304);
    return btctl_create_daemon_thread(thread);
}
static struct {
    volatile unsigned generation, running, head, tail, report;
    volatile int keys[16];
    unsigned worker_generation, checked, epoch, paused_epoch, paused_at, recent_at, recent_owner,
        recent_session;
    unsigned last_at, session, linked_at, eq_checked;
    int linked, known, ears, want, paused, owner, automatic, last_key;
    unsigned char address[14];
    int airpods;
    int heard; /* the music played on the link at the last linked poll, not on a jack or a USB DAC */
} hs __attribute__((section(".scratch")));

void headset_manual(void) {
    if (!hs.automatic) {
        ++hs.epoch;
        hs.recent_owner = 0;
    }
}
/* player_play_pause. Headphones required with none to play to: nothing starts, as stock's own
 * Play key (playpause_quick_click, 0x4f3658), which toasts so; a pause always goes through.
 * ponytail: a card app's own player and a card app's song through player_start aren't asked
 * (docs/internals.md, Headphones Required); gate addon.c's starts if that matters. */
int ringnav_play_pause(void) {
    headset_manual();
    int status = mclGetPlayStatus();
    if (status != 2 && check_forbid_play_no_headset(0)) return 0;
    int held = status == 3 && playback_held_go(); /* paused for a video: a stop, to stock */
    if (status == 1 || held) press_stamp(); /* Play from a stop starts a track */
    if (status == 2) soft_ramp(), mute_stamp(); /* stock's next step is mclSetMute(2), then a pause */
    int result = stock_pause_trampoline();
    if (held) playback_held_done();
    if (status == 2) soft_restore();
    return result;
}
/* Who has the sound: 4 a video, 1 the local player (Q2 Pod's 3, a radio station, and 2, Spotify, are cut). */
int media_owner(void) { return video_status() ? 4 : 1; }
int media_playing(void) {
    return (video_status() ?: mclGetPlayStatus()) == 2;
}
static unsigned media_session(void) {
    int owner = media_owner();
    if (owner == 4) return video_session();
    /* Both local and stock Tidal queues: changing the queue or its position ends this session. */
    return *(volatile unsigned *)MCL_POS ^ *(volatile unsigned *)MCL_TYPE ^
           *(volatile unsigned *)mcl_pdeqplaylist;
}
void media_set_playing(int playing) {
    hs.automatic = 1;
    int owner = media_owner();
    if (owner == 4)
        video_set_playing(playing);
    else if (media_playing() != playing)
        player_play_pause();
    hs.automatic = 0;
}
/* A stock Tidal page on top (unreachable in Q2 Core, whose Home has no Streaming; kept as Q2 Pod
 * had it, so the keys there stay stock's): 3; else 0. */
static int focus(void) {
    void *top = window_manager_get_top_window(window_manager());
    const char *name = top ? widget_get_prop_str(top, "name", "") : "";
    return tk_str_start_with(name, "tidal_") ? 3 : 0;
}
int media_focused(void) { return focus() != 0; }
void media_key(unsigned key) {
    headset_manual();
    int f = focus();
    if (f != 3 && video_status())
        video_key(key);
    else if (key == KEY_PLAY)
        player_play_pause();
    else if (check_forbid_play_no_headset(0)) /* Headphones required: as stock's skip keys */
        ;
    else if (key == KEY_FWD_BTN)
        player_next_music();
    else if (key == KEY_BACK_BTN)
        player_prev_music();
}

/* The worker has a key or a new ear report for headset_poll: the UI loop's idle ends now
 * (loop_wake; up to a second, dark and quiet) and that pass takes it whatever the poll's own 100
 * ms pacing. Set after the key or the report is stored. */
static volatile int hs_woke;
static void headset_wake(void) {
    hs_woke = 1;
    loop_wake();
}

/* Only complete, valid ear packets are published, in one word. No battery state. */
int ringnav_aap_parse(const unsigned char *p, int n) {
    if (!p || n != 8 || p[0] != 4 || p[1] || p[2] != 4 || p[3] || p[4] != 6 || p[5] || p[6] > 2 ||
        p[7] > 2)
        return 0;
    hs.report = 4u | (p[6] == 0) | ((p[7] == 0) << 1);
    return 2;
}
static int wait_fd(int fd, int writing) {
    if (fd < 0 || fd >= 1024) return -1;
    unsigned set[32] = { 0 };
    long tv[2] = { 0, 200000 };
    set[fd / 32] = 1u << (fd % 32);
    return select(fd + 1, writing ? 0 : set, writing ? set : 0, 0, tv);
}
/* Up to 1 s for either fd (-1 for none) to read: bit 1 a, bit 2 b, -1 an error. */
static int wait_either(int a, int b) {
    if (a >= 1024 || b >= 1024) return -1;
    unsigned set[32] = { 0 };
    long tv[2] = { 1, 0 };
    if (a >= 0) set[a / 32] |= 1u << (a % 32);
    if (b >= 0) set[b / 32] |= 1u << (b % 32);
    int n = select((a > b ? a : b) + 1, set, 0, 0, tv);
    if (n <= 0) return n;
    return (a >= 0 && set[a / 32] >> (a % 32) & 1) | (b >= 0 && set[b / 32] >> (b % 32) & 1) << 1;
}
static int avrcp_open(void) {
    char path[32], name[80]; /* uinput's longest name, its NUL included (UINPUT_MAX_NAME_SIZE) */
    for (int i = 0; i < 32; ++i) {
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, 0x80080); /* O_RDONLY | O_NONBLOCK | O_CLOEXEC, MIPS */
        if (fd < 0) continue;
        memset(name, 0, sizeof name);
        /* EVIOCGNAME(sizeof name): BlueZ keeps " (AVRCP)" at the end of a long name, which a
         * 64-byte read cut off, so a headset named past 55 characters never had its keys read */
        int got = ioctl(fd, 0x40504506u, name);
        name[sizeof name - 1] = 0;
        if (got > 0 && strstr(name, "(AVRCP)")) return fd;
        close(fd);
    }
    return -1;
}
static const unsigned char hello[16] = { 0, 0, 4, 0, 1, 0, 2, 0 };
static const unsigned char flags[14] = { 4, 0, 4, 0, 0x4d, 0, 0xd7 };
static const unsigned char notify[10] = { 4, 0, 4, 0, 0xf, 0, 255, 255, 255, 255 };
static int aap_open(const unsigned char *address, unsigned generation) {
    int aap = -1;
    if (hs.airpods && generation == hs.generation) {
        aap = socket(31, 5, 0);
        if (aap >= 0) {
            if (fcntl(aap, 4, 0x80) < 0) {
                close(aap);
                return -1;
            } /* F_SETFL, O_NONBLOCK: connect and send never block */
            int ready = connect(aap, address, 14) == 0;
            for (int i = 0; !ready && i < 5 && generation == hs.generation; ++i)
                if (wait_fd(aap, 1) > 0) {
                    int error = -1;
                    unsigned len = sizeof error;
                    ready = !getsockopt(aap, 0xffff, 0x1007, &error, &len) &&
                            !error; /* SOL_SOCKET, SO_ERROR */
                    break;
                }
            if (!ready || send(aap, hello, sizeof hello, 0x40) != sizeof hello ||
                send(aap, flags, sizeof flags, 0x40) != sizeof flags ||
                send(aap, notify, sizeof notify, 0x40) != sizeof notify)
                close(aap), aap = -1;
        }
    }
    return aap;
}
static void *headset_worker(void *arg) {
    unsigned generation = (unsigned)(long)arg;
    int aap = -1, input = -1, tries = 0;
    unsigned char address[14];
    memcpy(address, hs.address, sizeof address);
    while (generation == hs.generation) {
        /* A pass is up to 1 s. Retry throughout the connection, including late-created and
         * replaced uinput devices: each second for the first 10, then every 2 s; AACP every 5. */
        if (aap < 0 && !(tries % 5)) aap = aap_open(address, generation);
        if (input < 0 && (tries < 10 || !(tries % 2))) input = avrcp_open();
        if (aap < 0 && input < 0) {
            usleep(1000000); /* a stale worker exits at the loop head; headset_poll ignores it */
            ++tries;
            continue;
        }
        int ready = wait_either(aap, input);
        if (ready < 0) { /* which one: a closed fd shows as readable, so take each alone */
            if (aap >= 0 && wait_fd(aap, 0) < 0) close(aap), aap = -1;
            if (input >= 0 && wait_fd(input, 0) < 0) close(input), input = -1;
            ++tries;
            continue;
        }
        if (ready & 1) {
            unsigned char packet[256];
            int n = recv(aap, packet, sizeof packet, 0x40);
            if (n <= 0) close(aap), aap = -1;
            /* Drain the queue: AirPods stream other reports too, and one packet a pass fell
             * behind, delaying ear reports. */
            unsigned report = hs.report;
            for (int i = 0; n > 0 && i < 64 && generation == hs.generation; ++i) {
                ringnav_aap_parse(packet, n);
                n = recv(aap, packet, sizeof packet, 0x40);
            }
            if (hs.report != report) headset_wake();
        }
        if (ready & 2) {
            struct {
                unsigned sec, usec;
                unsigned short type, code;
                int value;
            } ev[8];
            int n = read(input, ev, sizeof ev);
            if (n <= 0)
                close(input), input = -1;
            else
                for (int i = 0; i < n / (int)sizeof ev[0] && generation == hs.generation; ++i)
                    if (ev[i].type == 1 && ev[i].value == 1 && hs.head - hs.tail < 16) {
                        hs.keys[hs.head % 16] = ev[i].code;
                        __sync_synchronize();
                        ++hs.head;
                        headset_wake();
                    }
        }
        ++tries;
    }
    if (input >= 0) close(input);
    if (aap >= 0) close(aap);
    __sync_synchronize();
    hs.running = 0;
    return 0;
}
static void headset_start(void) {
    char mac[64] = { 0 };
    int n = getBtLinkSize(), status = 0;
    if (n > 0) getBtLinkItem(n - 1, &status, mac);
    hs.airpods = 0;
    void *pairs = *(void *volatile *)0xa51cc0; /* stock pdeq_btpairlist */
    for (unsigned i = 0; pairs && i < deque_size(pairs) && i < 64; ++i) {
        const char *p = deque_at(pairs, i);
        if (p && !strcmp(p + 4, mac) && strstr(p + 0x24, "AirPods")) hs.airpods = 1;
    }
    memset(hs.address, 0, sizeof hs.address);
    hs.address[0] = 31;
    hs.address[2] = 1;
    hs.address[3] = 16;
    if (strlen(mac) != 17)
        hs.airpods = 0;
    else
        for (int i = 0; i < 6; ++i) {
            int hi = hex(mac[3 * i]), lo = hex(mac[3 * i + 1]);
            if (hi < 0 || lo < 0 || (i < 5 && mac[3 * i + 2] != ':')) hs.airpods = 0;
            hs.address[9 - i] = (unsigned char)(hi * 16 + lo);
        }
    hs.report = hs.head = hs.tail = 0;
    hs.known = hs.paused = 0;
    unsigned long tid;
    hs.worker_generation = hs.generation;
    hs.running = 1;
    if (pthread_create(&tid, 0, headset_worker, (void *)(long)hs.generation))
        hs.running = 0;
    else
        pthread_detach(tid);
}

/* Counts, not a bud mask: the report's bytes are the primary and secondary bud, which swap when
 * the primary leaves an ear, so a mask can miss the returning bud (one worn AirPod) or see a swap
 * as a removal. A worn bud coming out pauses, as on iOS; as many buds back as were worn resume. */
void headset_ears(unsigned report) {
    unsigned now = time_now_ms();
    int owner = media_owner();
    unsigned session = media_session();
    if (hs.paused && (hs.epoch != hs.paused_epoch || owner != hs.owner || session != hs.session ||
                      (media_playing() && now - hs.paused_at > 1500)))
        hs.paused = 0;
    if (report & 4) {
        int ears = report & 3, in = (ears & 1) + (ears >> 1), was = (hs.ears & 1) + (hs.ears >> 1);
        if (hs.known && in < was &&
            (media_playing() || (hs.recent_owner == (unsigned)owner &&
                                 hs.recent_session == session && now - hs.recent_at < 1500))) {
            if (!hs.paused) hs.want = was;
            hs.owner = owner;
            hs.session = session;
            hs.paused = 1;
            hs.paused_epoch = hs.epoch;
            hs.paused_at = now;
            if (media_playing()) media_set_playing(0);
        } else if (hs.known && hs.paused && in >= hs.want) {
            media_set_playing(1);
            hs.paused = 0;
        }
        hs.known = 1;
        hs.ears = ears;
    }
    if (hs.known && !hs.ears && media_playing()) {
        media_set_playing(0);
        if (!hs.paused) hs.want = 0; /* first report never grants auto-resume */
    }
}
/* Resume on connect off (navigation.c, the default): AirPods send AVRCP PLAY as their link comes
 * up. The worker finds the AVRCP input within about a second of the link (retried every fifth
 * 200 ms pass), and the headset's PLAY follows A2DP setup by a second or two, so a start within
 * CONNECT_HOLD_MS of the link is dropped; a deliberate press after that plays. */
#define CONNECT_HOLD_MS 5000
static int connect_hold(unsigned now) {
    return hs.linked && now - hs.linked_at < CONNECT_HOLD_MS && !pod_value(POD_RESUME);
}
void headset_command(int code) {
    unsigned now = time_now_ms();
    if (hs.last_key == code && now - hs.last_at < 150) return;
    hs.last_key = code;
    hs.last_at = now;
    if (code == 163 || code == 165)
        media_key(code == 163 ? KEY_FWD_BTN : KEY_BACK_BTN);
    else if (code == 164) {
        if (hs.paused && now - hs.paused_at < 1500) return;
        if (connect_hold(now) && !media_playing()) return;
        media_key(KEY_PLAY);
    } else if (code == 119 || code == 201 || code == 166) {
        if (hs.paused && now - hs.paused_at < 1500) return;
        headset_manual();
        if (media_playing()) {
            hs.recent_at = now;
            hs.recent_owner = media_owner();
            hs.recent_session = media_session();
            media_set_playing(0);
        }
    } else if (code == 200 || code == 207) {
        if (hs.paused || connect_hold(now)) return; /* insertion is governed by the ear count */
        headset_manual();
        if (!hs.known || hs.ears) media_set_playing(1);
    }
}
/* EQ per Output's name for what plays (stock's config_bal_output and config_po_output: the jack
 * last plugged in; unplugging 4.4 mm leaves output 0, so a jack must be in to count). None, nothing
 * to hear: the EQ stays with its output until another takes over. */
static const char *eq_output_key(char *mac) {
    int way = mclGetOutputWay();
    if (way == 2) return "usb";
    if (way == 1) return bt_connected(mac) && strlen(mac) == 17 ? mac : 0;
    return g_headset_output == 1 && g_bal_status  ? "4.4mm"
           : g_headset_output == 0 && g_po_status ? "3.5mm"
                                                  : 0;
}
/* What Real Surround Sound plays to (sound_effects.c): 1 headphones in a jack that is not Line Out, 2 Bluetooth, its
 * address in mac[32], 0 anything else. */
int headset_headphones(char *mac);
int headset_headphones(char *mac) {
    int way = mclGetOutputWay();
    if (way == 1) return bt_connected(mac) && strlen(mac) == 17 ? 2 : 0;
    if (way || (signed char)g_output_way == 1) return 0;
    return g_headset_output == 1 ? g_bal_status != 0 : !g_headset_output && g_po_status;
}
void headset_eq_poll(void) {
    unsigned now = time_now_ms();
    if (now - hs.eq_checked < 500) return;
    hs.eq_checked = now;
    if (!pod_value(POD_EQ_OUTPUT)) return;
    char mac[32] = { 0 };
    const char *key = eq_output_key(mac);
    if (key) eq_output(key);
}
void headset_poll(void) {
    unsigned now = time_now_ms();
    if (now - hs.checked < 100 && !hs_woke) return;
    hs.checked = now;
    hs_woke = 0;
    bt_ask_poll();
    /* the Bluetooth report (bt_report): a change of state, and a look BT_REPORT_MS after a link */
    unsigned state = 1u << 31 | (g_bluetoothflag != 0) | (bt_linkstatus != 0) << 1 |
                     ((unsigned)(unsigned char)bt__recv_pageflag & 0xff) << 2 |
                     ((unsigned)*(const volatile int *)bt_a2dp_direction & 3) << 10;
    if (state != bl.state) {
        int up = (state & 2) && !(bl.state & 2);
        if ((state | bl.state) & 1) bt_report("Bluetooth changed"); /* not Bluetooth off at boot */
        bl.state = state;
        bl.report_at = up ? (now + BT_REPORT_MS) | 1 : 0;
    } else if (bl.report_at && (int)(now - bl.report_at) >= 0) {
        bl.report_at = 0;
        bt_report("20 s after connecting");
    } else if (bl.seen && now - bl.seen_at >= BT_SEEN_MS) {
        bl.seen = 0;
        bl.seen_at = now;
        bt_report("a device's state changed");
    }
    int on = g_bluetoothflag && bt_linkstatus && !bt__recv_pageflag;
    if (on != hs.linked) {
        ++hs.generation;
        headset_volume_reset();
        hs.known = hs.paused = hs.recent_owner = 0;
        hs.linked = on;
        hs.linked_at = now;
        if (!on && hs.heard && media_playing()) media_set_playing(0);
    }
    if (!on) return;
    hs.heard = mclGetOutputWay() == 1;
    if (!hs.running) headset_start();
    if (hs.worker_generation != hs.generation) return;
    while (hs.tail != hs.head) {
        __sync_synchronize();
        int code = hs.keys[hs.tail % 16];
        ++hs.tail;
        headset_command(code);
    }
    /* Off Bluetooth, the ears say nothing, and the next report back on it is a first one: it never resumes. */
    if (hs.heard)
        headset_ears(hs.report);
    else
        hs.known = hs.paused = 0;
}
