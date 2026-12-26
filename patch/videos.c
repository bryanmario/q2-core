/* Videos' session in the player (Q2 Core: what is left of Q2 Pod's books.c once the book reader
 * was cut), and book_char, which the lyrics still read text with. */
#include "offsets.inc"
#include "peq.h"
#ifndef PEQ_HOST
#include "playback.h"
#include "stock.h"
#endif

/* The character at t[*i] (of n), *i stepped past it: UTF-8, or else the one byte as Latin-1. */
unsigned book_char(const unsigned char *t, unsigned n, unsigned *i) {
    unsigned c = t[*i], k = c >= 0xf8 ? 0 : c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
    unsigned v = c & (0x3f >> k);
    for (unsigned j = 1; j <= k; ++j) {
        if (*i + j >= n || (t[*i + j] & 0xc0) != 0x80) {
            k = 0;
            break;
        }
        v = v << 6 | (t[*i + j] & 63);
    }
    *i += 1 + k;
    return k ? v : c;
}

#ifndef PEQ_HOST
/* Folder view's listing (playback.c ringnav_audio_extension): ext, from its dot, is a video's. */
int video_ext(const char *ext) {
    if (!ext) return 0;
    for (const char *v = "mp4\0m4v\0mkv\0avi\0mov\0mpg\0"; *v; v += 4)
        if (!strcasecmp(ext + 1, v)) return 1;
    return 0;
}

/* The videos' places, the most recently played first: the file /mnt/data/ringnav-books, which Q2 Pod
 * shared with its book reader (the name stays, so places kept under Q2 Pod are found). */
#define BOOK_MARKS "/mnt/data/ringnav-books"
#define MARKS_N 64
static struct {
    struct {
        unsigned key, pos;
    } marks[MARKS_N];
} bk __attribute__((section(".scratch")));
/* key's place first in BOOK_MARKS: a video's second. */
static void mark(unsigned key, unsigned pos) {
    int k = 0;
    while (k < MARKS_N - 1 && bk.marks[k].key != key) ++k;
    for (; k; --k) bk.marks[k] = bk.marks[k - 1];
    bk.marks[0].key = key, bk.marks[0].pos = pos;
    BLOB_IO(BOOK_MARKS, bk.marks, 1);
}

/* Videos (docs/internals.md#videos): patch/video.c draws on /dev/fb0 and plays the sound while
 * demo runs on without painting (ringnav_wm_paint) or input (ringnav_input); a key's release
 * reaches it as a datagram on its socket. */
#define VIDEO_BIN "/usr/bin/q2video"
#define VIDEO_SOCK "/tmp/q2video.sock" /* video.c Q2VIDEO_SOCK */
#define VIDEO_PLACE                                                                                \
    "/tmp/q2video.place"          /* video.c Q2VIDEO_PLACE: the second to start at, then left */
#define VIDEO_PAUSE_QUIT_MS 30000 /* paused this long, no key: quit as Return, so it sleeps */
#define VIDEO_TOO_LARGE                                                                            \
    3 /* video.c TOO_LARGE, its exit status: the picture's decode would not fit the RAM */
static struct {
    int paused, volume, gain, pid, sock,
        seek; /* seek: the wheel seeks, since seek_at (time_now_ms) */
    unsigned polled, control_at, seek_at, key,
        at;             /* key: the video's in BOOK_MARKS, at its second there */
    unsigned paused_at; /* time_now_ms when the pause began, 0 playing */
} vid __attribute__((section(".scratch")));

int video_on(void) { return vid.pid; }

/* A USB DAC's volume is in software, hciplayer's as Bluetooth's, only when the USB volume is
 * variable (g_usbvol_mode) and the DAC has no volume control of its own: mclUsbAudioSetVol then
 * finds none (USB_MIXER -2) and tells hciplayer {mcl-softvolflag\1}. Otherwise the DAC applies it.
 */
static int usb_soft(void) { return g_usbvol_mode && I(USB_MIXER, 0) == -2; }

/* The output in use for q2video (here, radio.c) and librespot's sink (spotify.c): 0 for the
 * headphone DAC, which keeps the volume set. Bluetooth's is hciplayer's soft volume, so the helper
 * gets g_volume in vol (5 bytes) to apply it the same way, on hciplayer's own plug:bluealsa (the
 * device demo writes to /mnt/data/asound.conf). A USB DAC is "usb", which the helper finds in
 * /proc/asound/cards (plughw, for its rate): with g_volume when its volume is soft, else "h" and
 * the volume, which the helper only shows. */
const char *output_device(char *vol) {
    int way = mclGetOutputWay();
    tk_snprintf(vol, 5, way == 2 && !usb_soft() ? "h%u" : "%u",
                way == 1 ? headset_gain() : g_volume);
    return way == 1 ? "plug:bluealsa" : way == 2 ? "usb" : 0;
}

/* The headphone output readied as stock's player_start readies it before each track (headset mode,
 * DAC powered, PCM mode, unmuted, the volume); Bluetooth's way left alone. Shared with spotify.c.
 */
void dac_take(void) {
    if (g_headset_output < 2)
        config_outputchannel(g_headset_output, 2);
    else if (I(g_dacoff_time, 0) < 0)
        mclSetDacPwr(1);
    mclSetPcmMode();
    mclSetMute(0);
    device_set_volume(g_volume, 1);
}

/* q2video on output_device, else the headphone DAC's plughw:0,0 (the only card), readied first, for
 * file: its pid, 0 when it did not start. */
int video_start(const char *file) {
    char vol[5];
    const char *out = output_device(vol);
    playback_hold();      /* the song comes back paused at its place once vid.pid is 0 */
    player_stop();        /* hciplayer holds the PCM even paused */
    if (!out) dac_take(); /* without it the PCM takes the sound and the jack stays silent */
    int pid = fork();
    if (!pid) {
        child_oom_first();
        const char *dev = out ? out : "plughw:0,0", *v = out ? vol : (char *)0;
        execl(VIDEO_BIN, VIDEO_BIN, dev, file, v, (char *)0);
        child_exit(127);
    }
    return pid > 0 ? pid : 0;
}

/* path played from its saved place, from the Videos list or Folder view (books_video). */
static void video_play(const char *path) {
    if (vid.pid) return;
    headset_manual();
    BLOB_IO(BOOK_MARKS, bk.marks, 0);
    vid.key = fnv(FNV_SEED, (const unsigned char *)path);
    vid.key |= !vid.key;
    vid.at = 0;
    for (int k = 0; k < MARKS_N; ++k)
        if (bk.marks[k].key == vid.key) vid.at = bk.marks[k].pos;
    BLOB_IO(VIDEO_PLACE, vid.at, 1);
    vid.pid = video_start(path);
    vid.seek = vid.paused = 0;
    vid.paused_at = 0;
    vid.volume = g_volume; /* the helper starts at output_device's level: nothing to send, no bar */
    vid.gain = headset_gain();
    unlink("/tmp/q2video.state");
    if (vid.pid) vid.sock = socket(1, 1, 0); /* AF_UNIX, SOCK_DGRAM (MIPS numbering) */
}
/* Folder view's file (navigation.c ringnav_folder_click): a video plays as from the Videos list;
 * 0 for anything else, left to stock. */
int books_video(const char *path) {
    const char *name = path ? strrchr(path, '/') : 0, *ext = name ? strrchr(name + 1, '.') : 0;
    /* Q2 Core 1.2.8: a GIF animates, looping until Return (q2video loops a .gif) */
    if (!name || name[1] == '.' || !(video_ext(ext) || (ext && !strcasecmp(ext, ".gif"))))
        return 0;
    video_play(path);
    return 1;
}

/* the helper's soft volume and gain (its bar), and what it was last sent */
static void video_sync(void) {
    char v[4] = { 'v', (char)g_volume, 'g', (char)headset_gain() };
    dgram_send(&vid.sock, VIDEO_SOCK, v, 2);
    dgram_send(&vid.sock, VIDEO_SOCK, v + 2, 2);
    vid.volume = g_volume;
    vid.gain = headset_gain();
}

/* ringnav_sleep, every UI loop pass: the helper's end, and meanwhile no screen, standby or DAC
 * power-off timeout (on_wm_idle_status, check_dacoff_state). A pause of VIDEO_PAUSE_QUIT_MS quits
 * as Return does (the place kept), so a pause from a dropped headset can't hold them forever.
 * ponytail: input goes to the helper, so the pause can't just let the screen time out under it;
 * a hold that lets a paused video go dark needs the wake path to reach stock while q2video runs. */
void video_poll(void) {
    int status = 0;
    if (!vid.pid) return;
    if (!waitpid(vid.pid, &status, 1)) { /* WNOHANG: still playing */
        int paused;
        if (time_now_ms() - vid.polled >= 400) {
            vid.polled = time_now_ms();
            if (time_now_ms() - vid.control_at >= 1000 &&
                BLOB_IO("/tmp/q2video.state", paused, 0) && (paused == 0 || paused == 1))
                vid.paused = paused;
            if (vid.volume != g_volume || vid.gain != headset_gain()) video_sync();
            if (!vid.paused)
                vid.paused_at = 0;
            else if (!vid.paused_at)
                vid.paused_at = vid.polled ?: 1;
            else if (vid.polled - vid.paused_at >= VIDEO_PAUSE_QUIT_MS)
                dgram_send(&vid.sock, VIDEO_SOCK, "q", 1); /* again each poll until it ends */
        }
        reset_poweroptions_timer(1, 1, 1);
        if (I(g_dacoff_time, 0) > 0) I(g_dacoff_time, 0) = 0;
        if (vid.seek && time_now_ms() - vid.seek_at >= SCRUB_MS) vid.seek = 0; /* back on volume */
        return;
    }
    close(vid.sock);
    vid.pid = 0;
    unsigned at;
    /* where it stopped; a video never resumed takes no slot from the books. From Folder view no
     * page holds the marks, so they are read again first: mark writes them whole. */
    if (BLOB_IO(VIDEO_PLACE, at, 0) && (at || vid.at)) {
        BLOB_IO(BOOK_MARKS, bk.marks, 0);
        mark(vid.key, at);
    }
    widget_invalidate_force(window_manager(), 0);
    /* last: the toast's loop polls here again */
    if (!(status & 0x7f) && (status >> 8 & 0xff) == VIDEO_TOO_LARGE)
        toast("Video Too Large to Play\nConvert it to a smaller size.");
}

/* Return quits, Play/Pause pauses, the side buttons seek. The wheel is the volume, as on Now
 * Playing; Centre toggles it to seeking, which ends SCRUB_MS after the last tick (video_poll). The
 * volume steps as stock's volume_dialog keys (0x4a3814): 1 a tick, up to 100 and g_maxvolume,
 * through device_set_volume (the DAC's, or hciplayer's for Bluetooth and a soft USB volume) and
 * saved; the helper gets it for that soft gain and its bar. */
void video_key(unsigned key) {
    vid.paused_at = 0; /* a key restarts a pause's VIDEO_PAUSE_QUIT_MS */
    if (key == KEY_PLAY || key == KEY_FWD_BTN || key == KEY_BACK_BTN || key == KEY_RETURN)
        headset_manual();
    int wheel = key == KEY_NEXT || key == KEY_PREV, v = g_volume + (key == KEY_NEXT ? 1 : -1);
    if (key == KEY_CENTER) vid.seek = !vid.seek;
    if (key == KEY_CENTER || (wheel && vid.seek)) vid.seek_at = time_now_ms();
    if (wheel && !vid.seek && v >= 0 && (key == KEY_PREV || (v <= 100 && v <= g_maxvolume))) {
        g_volume = (unsigned char)v;
        device_set_volume(v, 1);
        write_int_config(v, "PLAYSET", "VOLUME");
    }
    char c = key == KEY_RETURN                                      ? 'q'
             : key == KEY_PLAY                                      ? 'p'
             : key == KEY_FWD_BTN || (key == KEY_NEXT && vid.seek)  ? 'f'
             : key == KEY_BACK_BTN || (key == KEY_PREV && vid.seek) ? 'b'
             : key == KEY_CENTER && vid.seek                        ? 's'
             : wheel || key == KEY_CENTER                           ? 'v'
                                                                    : 0;
    if (c == 'v')
        video_sync();
    else if (c)
        dgram_send(&vid.sock, VIDEO_SOCK, &c, 1);
    if (c == 'p') {
        vid.paused = !vid.paused;
        vid.control_at = time_now_ms();
    }
}

int video_status(void) { return vid.pid ? (vid.paused ? 3 : 2) : 0; }
unsigned video_session(void) { return (unsigned)vid.pid; }
void video_set_playing(int playing) {
    if (vid.pid) {
        dgram_send(&vid.sock, VIDEO_SOCK, playing ? "r" : "a", 1);
        vid.paused = !playing;
        vid.control_at = time_now_ms();
    }
}

#endif
