/* q2video, Videos' player (docs/internals.md#videos): /usr/bin/q2video DEVICE FILE [VOLUME],
 * started by demo (books.c play_video). Stock ffmpeg decodes FILE, fits it into the screen, turns
 * it onto the portrait panel as the boot logo is stored and converts it to the framebuffer's BGRA,
 * frames on one pipe and 48 kHz stereo on another; this plays the sound on ALSA DEVICE ("-"
 * for none; VOLUME, Bluetooth's or a soft USB volume's 0-100, scales it as hciplayer does there,
 * and "h" before it marks a USB DAC that applies the volume itself) and puts each frame on
 * /dev/fb0 when the sound reaches it, dropping late ones. demo sends keys as datagrams to
 * Q2VIDEO_SOCK: p pause, f and b seek SEEK_S, s seek mode, v and a byte the volume set, q quit;
 * the last four show a bar along the bottom for OVERLAY_MS, the position or the volume. It starts
 * at Q2VIDEO_PLACE's second, demo's, and leaves there resume_at's for a quit (0 for an end). A
 * picture whose decode would not fit the RAM (too_large) is not started: it ends with TOO_LARGE.
 * No MIPS sysroot: the declarations
 * below are glibc 2.28's and alsa-lib's, with MIPS o32 constants. */
#define W                                                                                          \
    320 /* /dev/fb0: 320 x 375, 32 bpp, red at bit 16, two pages (docs/internals.md#videos)        \
         */
#define H 375
#define FPS 25
#define RATE 48000
#define CHUNK 512      /* frames per ALSA write; the audio clock's step is ALSA's period, about 20 ms on the jack */
#define LATENCY 200000 /* ALSA buffer, us */
#define SEEK_S 10
/* clang-format off */
#define SEEK_WAIT_MS 400 /* a run of wheel ticks restarts ffmpeg once */
#define STALL_MS 3000    /* one ALSA write this long: the output takes no sound, the video goes on silent */
#define PROBE_MS 3000    /* ffmpeg -i's report is waited for this long before the decode starts */
#define PROBE_MAX 16384  /* of that report: a long chapter list comes before its streams */
#define FRAMES_HELD 10   /* frames a decode holds at once, at most (too_large) */
#define TOO_LARGE 3      /* main's status for a picture too_large: books.c VIDEO_TOO_LARGE */
#define LATE_MS 200      /* a picture this long on the screen gives way to the next one, late or not */
#define SLIP_MS 400      /* further behind than this with no sound to keep up with, the clock waits */
#define HOLD_MS 1500     /* the first picture, once decoded, waits this long at most for the sound to be heard */
#define DEAD_BLOCKS 20   /* this many of the writer's blocks refused one after another: no sound to be had */
/* clang-format on */
#define OVERLAY_MS 1500
#define EDGE_S 30 /* a stop this near either end restarts at 0, as navigation.c's RESUME_EDGE_S */
#define BAR_X 28 /* the bar's ends from the picture's sides, as Now Playing's */
#define BAR_Y 24 /* its bottom from the picture's */
#define BAR_H 10
#define Q2VIDEO_SOCK "/tmp/q2video.sock"
#define Q2VIDEO_PLACE "/tmp/q2video.place" /* an int, the second: books.c VIDEO_PLACE */
#define SWAP_FILE "/tmp/q2swap"
#define MONO_FILE "/tmp/q2mono" /* peq.h's: an int, 1 for Mono Audio */
#define FFMPEG "/usr/bin/ffmpeg"
#define DAC "/dev/shanling_dac"
#define DAC_PCM 0xc0044d1bu  /* hciplayer sets it to 0 for each PCM track: undoes a DSD one */
#define DAC_MUTE 0xc0044d1fu /* hciplayer sets it on pause and close, clears it on start */

#ifdef PEQ_HOST /* test/peq.py */
#include <stdio.h>
#include <string.h>
#else
int snprintf(char *, unsigned, const char *, ...), sscanf(const char *, const char *, ...);
void *memcpy(void *, const void *, unsigned), *memset(void *, int, unsigned);
char *strstr(const char *, const char *);
unsigned strlen(const char *);
#endif

/* q2video -b FILE (Q2 Core 1.2.3): the Startup Screen's animation at power-on (tools/build.py
 * LOGO_HOOK), silent, on the clock. It is a clip bootanim.c made to fit, 96 to 512 a side: ffmpeg
 * fills the screen with it, cuts what is over, the middle kept, and turns it; one made for the screen,
 * 376 x 320, is not scaled. It reads no more than BOOT_SECS of it whatever the file says. There is no
 * probe run first: nothing here needs its size or length. Stock ffmpeg's own fbdev output, used
 * before, gave up on the Q2's panel (the emulator's took it), so the logo showed instead. */
#define BOOT_SECS "5" /* bootanim.c CLIP_MS */
/* The player loads while the clip plays and shows nothing until this file goes (bootanim.c
 * startup_held, tools/build.py ANIM_FLAG). The clip runs ahead of it (BOOT_NICE), and its last frame
 * stays up, the framebuffer open, for BOOT_REST_MS: a short clip can end before the player has a
 * picture. */
#define BOOT_FLAG "/tmp/q2-bootanim"
#define BOOT_NICE (-10)
#define BOOT_REST_MS 4000
/* Q2 Core 1.9.4: the clip's clock ran from ffmpeg's launch, and at power-on ffmpeg comes up late, beside the drivers and
 * the player: the first pictures were all late, and only one in LATE_MS was shown until the decode had caught up. The
 * clock starts with the first picture, once BOOT_AHEAD more wait in the pipe (BOOT_FILL_MS at most), and a later wait
 * moves the clock instead of dropping pictures, BOOT_SLIP_MS in all; past that they are dropped, so startup stays short. */
#define BOOT_AHEAD 7
#define BOOT_FILL_MS 600
#define BOOT_SLIP_MS 1000
static int boot_anim;
/* Q2 Core 1.2.8: a GIF from Files loops until q; it has no place to keep and no seek */
static int loop;

/* ffmpeg's argv into a (31 slots) for frames from second at; ss holds the start. The picture is
 * fitted into the landscape H x W view, then turned clockwise onto the portrait framebuffer.
 * Without audio there is no sound output. With it the file is opened a second time for its sound (Q2 Core 1.9.3):
 * read once, in the file's own order, 5 to 12 pictures were decoded before the first 200 ms of sound, and a file with a
 * second of picture before its sound filled the picture's pipe and never got to the sound. */
void ffmpeg_argv(const char **a, char *ss, int at, const char *file, int audio) {
    snprintf(ss, 16, "%d", at);
    /* clang-format off */
    const char *v[27] = { FFMPEG, "-nostdin", "-loglevel", "quiet", "-ss", ss, "-i", file,
                          "-map", "0:v:0", "-vf",
                          "scale=375:320:force_original_aspect_ratio=decrease:flags=fast_bilinear,"
                          "format=bgra,pad=375:320:(ow-iw)/2:(oh-ih)/2,transpose=clock",
                          "-r", "25", "-f", "rawvideo", "pipe:3",
                          "-map", "0:a:0", "-ac", "2", "-ar", "48000", "-f", "s16le", "pipe:4", 0 };
    /* clang-format on */
    memcpy(a, v, sizeof v);
    if (boot_anim) /* -ss 0 gives way to the length read; the screen filled, then turned */
        a[4] = "-t", a[5] = BOOT_SECS,
        a[11] = "scale=375:320:force_original_aspect_ratio=increase:flags=fast_bilinear,"
                "format=bgra,crop=375:320,transpose=clock";
    if (loop) a[4] = "-stream_loop", a[5] = "-1"; /* from its start, again and again */
    if (!audio)
        a[17] = 0;
    else {
        for (int i = 26; i >= 8; --i) a[i + 4] = a[i];
        a[8] = "-ss", a[9] = ss, a[10] = "-i", a[11] = file, a[22] = "1:a:0";
    }
}

/* hciplayer's Bluetooth soft volume (its mixer_setvolume, 0x4287a4) for demo's volume v, 0-100,
 * in 1/65536: 0.002 v under 50, then 0.1 + 0.018 (v - 50), 1 at 100. */
int bt_gain(int v) {
    v = v < 0 ? 0 : v > 100 ? 100 : v;
    return 65536 * (v < 50 ? 2 * v : 18 * v - 800) / 1000;
}

int video_pause(int paused, int command) {
    return command == 'p' ? !paused : command == 'a' ? 1 : command == 'r' ? 0 : paused;
}

/* n samples times gain g (at most 65536, so no sample overflows). */
void scale(short *s, unsigned n, int g) {
    for (unsigned i = 0; i < n; ++i) s[i] = (short)(s[i] * g >> 16);
}

/* Mono Audio: each of n stereo frames' channels their mean. */
void mono(short *s, unsigned n) {
    for (unsigned i = 0; i < 2 * n; i += 2) s[i] = s[i + 1] = (short)((s[i] + s[i + 1]) >> 1);
}

void swap(short *s, unsigned n) {
    for (unsigned i = 0; i < 2 * n; i += 2) {
        short left = s[i];
        s[i] = s[i + 1];
        s[i + 1] = left;
    }
}

/* The seconds in ffmpeg's "Duration: HH:MM:SS.ss" line; 0 without one. */
int duration(const char *s) {
    int h, m, sec;
    s = strstr(s, "Duration: ");
    return s && sscanf(s + 10, "%d:%d:%d", &h, &m, &sec) == 3 ? h * 3600 + m * 60 + sec : 0;
}

/* The picture's width and height from that report's first video stream ("Stream #0:0(und): Video:
 * h264 (High) (avc1 / 0x31637661), yuv420p(tv, bt709), 1280x720 [SAR 1:1 DAR 16:9], ..."): the
 * first ", WxH" on its line; 0 without one. */
int picture(const char *s, int *w, int *h) {
    for (s = strstr(s, "Video: "); s && *s && *s != '\n'; ++s)
        if (s[0] == ',' && s[1] == ' ' && sscanf(s + 2, "%dx%d", w, h) == 2 && *w > 0 && *h > 0)
            return 1;
    return 0;
}

/* 1 when decoding a w x h picture would hold more than avail kB (MemAvailable) in frames alone,
 * FRAMES_HELD of them at 12 bits a pixel. The Q2 has 128 MB and no swap, and ffmpeg keeps its
 * frames while it runs: past what is free the Q2 stalls, every key with it, until the kernel kills
 * ffmpeg. An unknown size or avail (0) is never too large.
 * ponytail: FRAMES_HELD is counted on a PC, not on the Q2: there ffmpeg held 4 frames' worth (one
 * reference, no B-frames) to 10 (three references and B-frames, or HEVC) above a small clip's. A
 * video that starts and then stalls the Q2 means raising it; one refused that would play, lowering
 * it. */
int too_large(int w, int h, unsigned avail) {
    /* Q2 Core 1.3.6: a picture past 1080p, either way up, is never started,
     * whatever is free: the Q2 can't decode it in time (1088: 1080p's coded rows). */
    if (w > 0 && h > 0 && ((w > h ? w : h) > 1920 || (w > h ? h : w) > 1088)) return 1;
    return w > 0 && h > 0 && avail &&
           (long long)w * h / 1024 * 3 * FRAMES_HELD / 2 >
               avail; /* /1024 first: no size overflows */
}

/* The second to start at after a quit at pos of len (0 unknown): 0 within EDGE_S of either end. */
int resume_at(int pos, int len) { return pos < EDGE_S || (len && pos > len - EDGE_S) ? 0 : pos; }

/* How much of a capsule's pixel is inside it, of 256: k from its nearer end, i of its BAR_H rows. */
static int capsule(int k, int i) {
    static const short in[BAR_H / 2] = { 722, 366, 172, 59, 6 }; /* where the round end starts, 1/256 px */
    int c = (k + 1) * 256 - in[i < BAR_H / 2 ? i : BAR_H - 1 - i];
    return c < 0 ? 0 : c > 256 ? 256 : c;
}
/* The overlay on framebuffer page f, line bytes a row: Now Playing's bar along the picture's bottom, white for n of
 * total on a track the picture shows through. The picture is turned clockwise (picture x is panel y), so the bar runs
 * down the panel's columns BAR_Y to BAR_Y + BAR_H. */
void overlay(unsigned char *f, unsigned line, int n, int total) {
    int w = H - 2 * BAR_X;
    if (total <= 0) return;
    n = n < 0 ? 0 : n > total ? total : n;
    int on = w * n / total; /* total: seconds, far below overflow */
    if (on && on < BAR_H) on = BAR_H;
    for (int x = 0; x < w; ++x)
        for (int i = 0; i < BAR_H; ++i) {
            unsigned char *p = f + (BAR_X + x) * line + (BAR_Y + i) * 4;
            int track = capsule(x < w - 1 - x ? x : w - 1 - x, i),
                fill = x < on ? capsule(x < on - 1 - x ? x : on - 1 - x, i) : 0;
            for (int c = 0; c < 4; ++c) {
                int v = p[c] + ((p[c] * 2 / 5 + 62 - p[c]) * track >> 8); /* darker, then a little white */
                p[c] = (unsigned char)(v + ((255 - v) * fill >> 8));
            }
        }
}

/* Frame n's fate at clock ms: 0 wait, 1 show, 2 drop (a whole frame late). */
int frame_due(int n, long long clock) {
    long long due = (long long)n * 1000 / FPS;
    return clock < due ? 0 : clock < due + 1000 / FPS ? 1 : 2;
}

#ifndef PEQ_HOST
#include "dither.h"
struct timespec {
    long sec, nsec;
};
struct pollfd {
    int fd;
    short events, revents;
};
struct sockaddr_un {
    unsigned short family;
    char path[108];
};
int open(const char *, int, ...), close(int), read(int, void *, unsigned),
    ioctl(int, unsigned, ...);
int fork(void), execv(const char *, const char *const *), waitpid(int, int *, int), kill(int, int);
int dup2(int, int), pipe2(int *, int), fcntl(int, int, ...), poll(struct pollfd *, unsigned, int);
int socket(int, int, int), bind(int, const void *, unsigned), recv(int, void *, unsigned, int);
void *fopen(const char *, const char *);
unsigned fwrite(const void *, unsigned, unsigned, void *);
int fclose(void *);
int atoi(const char *), unlink(const char *), access(const char *, int), rename(const char *, const char *),
    write(int, const void *, unsigned), usleep(unsigned), clock_gettime(int, struct timespec *),
    strcmp(const char *, const char *);
int setenv(const char *, const char *, int), nice(int);
void *mmap(void *, unsigned, int, int, int, long), *malloc(unsigned),
    (*signal(int, void (*)(int)))(int);
void _exit(int) __attribute__((noreturn));
int pthread_create(unsigned long *, const void *, void *(*)(void *), void *),
    pthread_join(unsigned long, void **);
int pthread_timedjoin_np(unsigned long, void **, const struct timespec *);
int snd_pcm_open(void **, const char *, int, int), snd_pcm_close(void *), snd_pcm_drop(void *);
int snd_pcm_set_params(void *, int, int, unsigned, unsigned, int, unsigned),
    snd_pcm_prepare(void *);
int snd_pcm_recover(void *, int, int), snd_pcm_delay(void *, long *), snd_pcm_drain(void *);
long snd_pcm_writei(void *, const void *, unsigned long), snd_pcm_avail(void *);
int snd_pcm_get_params(void *, unsigned long *, unsigned long *);

#define O_RDWR 2
#define O_WRONLY 1
#define O_CREAT 0x100
#define O_TRUNC 0x200
#define O_CLOEXEC 0x80000
#define SIGKILL 9
#define SIGCHLD 18
#define AF_UNIX 1
#define SOCK_DGRAM 1 /* MIPS swaps it with SOCK_STREAM */
#define F_SETPIPE_SZ 1031
#define F_SETFD 2
#define FIONREAD 0x467f
#define FBIOGET_VSCREENINFO 0x4600
#define FBIOGET_FSCREENINFO 0x4602
#define FBIOPAN_DISPLAY 0x4606

static struct {
    void *pcm;
    int fd;               /* ffmpeg's sound */
    int gain;             /* bt_gain's, 65536 on the DAC */
    volatile int paused;  /* the main loop's; the writer holds back */
    volatile int done;    /* the sound ended: the rest goes on the monotonic clock */
    volatile long played; /* frames heard since this ffmpeg started */
    unsigned long buffer;       /* ALSA's ring, frames (sound_open) */
    volatile unsigned write_at; /* now_ms when the writer went into snd_pcm_writei, 0 out of it */
    volatile int refused;       /* blocks the output has not taken, one after another */
} au;

static long long now_ms(void) {
    struct timespec t;
    clock_gettime(1, &t); /* CLOCK_MONOTONIC */
    return (long long)t.sec * 1000 + t.nsec / 1000000;
}

static void *writer(void *unused) {
    short buf[2 * CHUNK];
    long written = 0, delay;
    volatile int *mono_on =
        0; /* demo's MONO_FILE, looked for every hundredth chunk till it appears */
    volatile int *swap_on = 0;
    for (int end = 0, tries = 0; !end;) {
        if (!swap_on && !(tries % 100)) {
            int fd = open(SWAP_FILE, 0);
            if (fd >= 0) {
                void *p = mmap(0, sizeof *swap_on, 1, 1, fd, 0);
                close(fd);
                if (p != (void *)-1) swap_on = p;
            }
        }
        if (!mono_on && !(tries % 100)) {
            int fd = open(MONO_FILE, 0); /* O_RDONLY */
            if (fd >= 0) {
                void *p = mmap(0, sizeof *mono_on, 1, 1, fd, 0); /* PROT_READ, MAP_SHARED */
                close(fd);
                if (p != (void *)-1) mono_on = p;
            }
        }
        ++tries;
        unsigned got = 0;
        while (got < sizeof buf) {
            int r = read(au.fd, (char *)buf + got, sizeof buf - got);
            if (r <= 0) {
                end = 1;
                break;
            } /* the short last block still plays */
            got += (unsigned)r;
        }
        unsigned frames = got / 4;
        if (!frames) break;
        while (au.paused) usleep(100000);
        if (au.gain < 65536) scale(buf, 2 * frames, au.gain);
        if (mono_on && *mono_on > 0) mono(buf, frames);
        if (swap_on && *swap_on > 0) swap(buf, frames);
        int recovered = 0;
        for (unsigned sent = 0; sent < frames;) {
            au.write_at = (unsigned)now_ms() | 1;
            long r = snd_pcm_writei(au.pcm, buf + 2 * sent, frames - sent);
            au.write_at = 0;
            if (r < 0) {
                int err = recovered ? (int)r : snd_pcm_recover(au.pcm, (int)r, 1);
                if (!err) {
                    recovered = 1;
                    continue;
                }
                ++au.refused;
                break; /* dropped: the picture needs ffmpeg's sound read on */
            }
            if (!r) {
                usleep(1000);
                continue;
            }
            sent += (unsigned)r;
            written += r;
            recovered = 0;
            au.refused = 0;
        }
        long avail = snd_pcm_avail(au.pcm), ring = avail >= 0 ? (long)au.buffer - avail : 0;
        if (snd_pcm_delay(au.pcm, &delay) || delay < 0) delay = 0; /* no answer: it ran dry */
        /* nothing heard while ALSA still holds all that was written (its first fill; Bluetooth adds
         * the link's own delay), nor what its ring still holds: after a seek's drop bluealsa
         * answers the link's delay alone */
        if (delay < ring) delay = ring;
        au.played = delay < written ? written - delay : 0;
    }
    return au.done = 1,
           (void *)0; /* played stays behind the buffer, as the picture's clock wants */
}

/* fd onto at for ffmpeg: dup2 of an fd onto itself keeps O_CLOEXEC, so exec would close it (demo
 * may start us without stdio, which puts a pipe on 4 already). */
static void move_fd(int fd, int at) {
    dup2(fd, at);
    fcntl(at, F_SETFD, 0);
}

/* ffmpeg with args, a onto fd at_a and b (unless -1) onto at_b; its pid, -1 when fork failed. */
static int ffmpeg(const char **args, int a, int at_a, int b, int at_b) {
    int pid = fork();
    if (!pid) {
        move_fd(a, at_a);
        if (b >= 0) move_fd(b, at_b);
        execv(FFMPEG, args);
        _exit(127);
    }
    return pid;
}

/* A datagram socket bound at path, a stale one unlinked first. */
static int dgram_listen(const char *path) {
    int sock = socket(AF_UNIX, SOCK_DGRAM | O_CLOEXEC, 0);
    struct sockaddr_un addr = { AF_UNIX, { 0 } };
    memcpy(addr.path, path, strlen(path) + 1);
    unlink(path);
    bind(sock, &addr, sizeof addr);
    return sock;
}

/* /proc/meminfo's MemAvailable, kB; 0 unknown. */
static unsigned mem_available(void) {
    char b[1024], *m;
    int fd = open("/proc/meminfo", O_CLOEXEC), n = fd >= 0 ? read(fd, b, sizeof b - 1) : 0;
    if (fd >= 0) close(fd);
    b[n > 0 ? n : 0] = 0;
    return (m = strstr(b, "MemAvailable:")) ? (unsigned)atoi(m + 13) : 0;
}

/* "usb", the USB DAC, as plughw:N,0: its card is the one /proc/asound/cards lists as "N [id]:
 * USB-Audio - name", 1 behind the headphone DAC's 0 (stock sets its volume on "hw:1"). */
static const char *usb_device(char *out) {
    char b[1024], *u;
    int fd = open("/proc/asound/cards", O_CLOEXEC), n = fd >= 0 ? read(fd, b, sizeof b - 1) : 0;
    if (fd >= 0) close(fd);
    b[n > 0 ? n : 0] = 0;
    if (!(u = strstr(b, ": USB-Audio - "))) return "plughw:1,0";
    while (u > b && u[-1] != '\n') --u;
    snprintf(out, 16, "plughw:%d,0", atoi(u));
    return out;
}

/* ALSA dev ("-" for none, "usb" for usb_device) into au.pcm at rate; Bluetooth or a USB DAC (a
 * volume, vol) get hciplayer's soft volume unless "h". The headphone DAC, plughw:0,0, is readied:
 * returns it, else -1. */
static int sound_open(const char *dev, const char *vol, unsigned rate) {
    int dac = -1, off = 0, err = 0, jack;
    char usb[16];
    if (!strcmp(dev, "usb")) dev = usb_device(usb);
    jack = !strcmp(dev, "plughw:0,0");
    au.gain = vol && vol[0] != 'h' ? bt_gain(atoi(vol)) : 65536;
    if (strcmp(dev, "-")) {
        /* hciplayer lets go of the device, muting the DAC, a moment after demo's stop; bluealsa
         * (one client a PCM) can take longer, so Bluetooth and USB get 5 s */
        for (int i = 0; i < (jack ? 20 : 50) && (err = snd_pcm_open(&au.pcm, dev, 0, 0)); ++i)
            au.pcm = 0, usleep(100000);
        /* bluealsa claims its PCM here, not at open: busy (-EBUSY) while hciplayer holds it */
        for (int i = 0;
             au.pcm && (err = snd_pcm_set_params(au.pcm, 2, 3, 2, rate, 1, LATENCY)) == -16 &&
             !jack && i < 50;
             ++i) /* S16_LE, RW_INTERLEAVED */
            usleep(100000);
        if (au.pcm && err) snd_pcm_close(au.pcm), au.pcm = 0;
        unsigned long period;
        if (au.pcm) snd_pcm_get_params(au.pcm, &au.buffer, &period);
        if (au.pcm && jack && (dac = open(DAC, O_RDWR | O_CLOEXEC)) >= 0)
            ioctl(dac, DAC_PCM, &off), ioctl(dac, DAC_MUTE, &off);
    }
    return dac;
}

static void video_state(int paused) {
    void *f = fopen("/tmp/q2video.state.tmp", "wb");
    if (f) {
        int ok = fwrite(&paused, sizeof paused, 1, f) == 1;
        if (fclose(f)) ok = 0;
        if (ok) rename("/tmp/q2video.state.tmp", "/tmp/q2video.state");
    }
}

/* Q2 Core 1.9.5: the flag gone, the player has the screen (bootanim.c startup_held, S90play): nothing is drawn any more. */
static int boot_over(void) { return boot_anim && access(BOOT_FLAG, 0); }
int main(int argc, char **argv) {
    if (argc < 3) return 2;
    long long began = now_ms(), probed, pictured = 0, sounded = 0, moving = 0; /* for the log */
    /* Stock ALSA's plug/prepare leaves a slave lock held; our PCM calls never overlap. */
    if (setenv("LIBASOUND_THREAD_SAFE", "0", 1)) return 1;
    for (int fd = 3; fd < 1024; ++fd) close(fd); /* demo's, inherited */
    signal(SIGCHLD, 0);                          /* SIG_DFL, so waitpid sees ffmpeg */
    if (!strcmp(argv[1], "-b")) boot_anim = 1, argv[1] = "-", nice(BOOT_NICE); /* no sound device */
    unsigned fl = strlen(argv[2]);
    const char *e = fl > 4 ? argv[2] + fl - 4 : "";
    loop = !boot_anim && e[0] == '.' && (e[1] | 32) == 'g' && (e[2] | 32) == 'i' && (e[3] | 32) == 'f';
    unsigned var[40], fix[17];
    int fb = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fb < 0 || ioctl(fb, FBIOGET_VSCREENINFO, var) || ioctl(fb, FBIOGET_FSCREENINFO, fix))
        return 1;
    unsigned line = fix[11], row = W * 4, y0 = var[5], back = y0 ? 0 : H; /* demo's other page */
    /* at power-on, before demo: one page may be all there is; then every frame goes on it, unpanned */
    int one = boot_anim && var[3] < 2 * H && var[3] >= H && H * line <= fix[5];
    if (one) back = 0;
    /* anything but the Q2's xres, yres, yres_virtual, bpp and red offset: no drawing */
    if (var[0] != W || var[1] != H || (var[3] < 2 * H && !one) || var[6] != 32 || var[8] != 16 ||
        row > line || (2 * H * line > fix[5] && !one))
        return 1;
    unsigned char *mem = mmap(0, fix[5], 3, 1, fb, 0), *frame = malloc(row * H);
    if (mem == (void *)-1 || !frame) return 1;
    int sock = boot_anim ? -1 : dgram_listen(Q2VIDEO_SOCK); /* at power-on, no keys */
    /* ffmpeg -i alone first, for the picture's size and the length the position bar needs: it runs
     * while the sound opens */
    char info[PROBE_MAX];
    int pp[2] = { -1, -1 }, got = 0, w = 0, h = 0;
    const char *pa[] = { FFMPEG, "-nostdin", "-hide_banner", "-i", argv[2], 0 };
    int probe = boot_anim || pipe2(pp, O_CLOEXEC) ? -1 : ffmpeg(pa, pp[1], 2, -1, 0);
    if (pp[1] >= 0) close(pp[1]);
    int soft = argc > 3 && argv[3][0] != 'h',
        dac = sound_open(argv[1], argc > 3 ? argv[3] : 0, RATE), on = 1;
    /* its report whole before the decode starts, or what PROBE_MS brought of it */
    for (long long by = now_ms() + PROBE_MS, left;
         pp[0] >= 0 && got < (int)sizeof info - 1 && (left = by - now_ms()) > 0;) {
        struct pollfd p = { pp[0], 1, 0 };
        int r = poll(&p, 1, (int)left) > 0
                    ? read(pp[0], info + got, sizeof info - 1 - (unsigned)got)
                    : 0;
        if (r <= 0) break;
        got += r;
    }
    info[got] = 0;
    if (pp[0] >= 0) close(pp[0]);
    if (probe > 0) kill(probe, SIGKILL), waitpid(probe, 0, 0);
    probed = now_ms();
    int at = 0, audio = au.pcm != 0, first = 1, quit = 0, held = 0, stuck = 0;
    int len = duration(info), vol = 0, pos_bar = 0, redraw = 0, total = 0, skipped = 0, muted = 0;
    int large = picture(info, &w, &h) && too_large(w, h, mem_available());
    long long until = 0;
    int fd = boot_anim ? -1 : open(Q2VIDEO_PLACE, O_CLOEXEC), place = 0;
    if (fd >= 0) read(fd, &at, sizeof at), close(fd);
    if (large) place = at; /* not played: its place stays */
    if (!boot_anim) video_state(0);
    if (!boot_anim && !large) { /* the press is answered: black while the first picture gets ready */
        for (unsigned i = 0; i < H * line / 4; ++i) ((unsigned *)(mem + back * line))[i] = 0xff000000u;
        var[5] = back;
        ioctl(fb, FBIOPAN_DISPLAY, var);
        back = back ? 0 : H;
    }
    while (!quit && !large) {
        int vp[2], ap[2] = { -1, -1 };
        if (pipe2(vp, O_CLOEXEC) || (audio && pipe2(ap, O_CLOEXEC))) break;
        int room = fcntl(vp[0], F_SETPIPE_SZ, 4 << 20); /* frames ahead, so the sound paces ffmpeg */
        const char *args[31];
        char ss[16];
        ffmpeg_argv(args, ss, at, argv[2], audio);
        int pid = ffmpeg(args, vp[1], 3, audio ? ap[1] : -1, 4);
        close(vp[1]);
        unsigned long thread = 0;
        au.paused = held; /* before the writer starts, so a paused seek plays nothing */
        if (audio) {
            close(ap[1]);
            au.fd = ap[0];
            au.played = au.done = au.refused = 0;
            if (pthread_create(&thread, 0, writer,
                               0)) /* no reader: ffmpeg's sound write fails and it ends */
                thread = 0, close(ap[0]), ap[0] = -1;
        }
        int n = 0, seek = 0, ended = pid < 0, paced = audio && thread, mute = 0;
        unsigned have = 0, size = row * H;
        int ahead = boot_anim && room >= (int)(BOOT_AHEAD * size) ? (int)(BOOT_AHEAD * size) : 0, slip = BOOT_SLIP_MS;
        long long wall = 0, last = now_ms(), seek_at = 0, shown = 0, heard = 0, moved = last, ready = 0;
        while (!ended && !quit) {
            long long t = now_ms(), clock;
            unsigned in = au.write_at;
            /* the picture's clock is the sound's: an output that takes none would hold the first
             * frame for ever, and the writer with it (stuck: never joined, the PCM never touched)
             */
            if (thread && in && (int)((unsigned)t - in) >= STALL_MS) { /* in may be after t */
                stuck = 1;
                break;
            }
            if (!au.paused) wall += t - last;
            last = t;
            if (paced && au.done) paced = 0, wall = (long long)au.played * 1000 / RATE;
            clock = paced ? (long long)au.played * 1000 / RATE : wall;
            if (!sounded && au.played) sounded = t;
            if (have == size && !n && !ready) ready = t;
            if (!pictured) pictured = ready;
            /* Q2 Core 1.9.0: a video stood on its first picture for ever. An output that refuses every block (the
             * headphone DAC's driver gone wrong) leaves the sound's clock at 0, and so the picture: on without sound. */
            if (clock != heard || !paced || au.paused || have < size) heard = clock, moved = t;
            if (paced && (au.refused >= DEAD_BLOCKS || t - moved >= STALL_MS)) {
                mute = muted = 1;
                break;
            }
            /* ... and one decoded slower than it plays was late with every picture, and each was dropped: what has no
             * sound to keep up with plays slower, and no picture stays longer than LATE_MS. */
            if (!paced && !boot_anim && have == size && clock - (long long)n * 1000 / FPS > SLIP_MS)
                clock = wall = (long long)n * 1000 / FPS;
            if (boot_anim && have == size) {
                long long due = (long long)n * 1000 / FPS, late = n ? clock - due : 0;
                if (!n) clock = wall = 0;
                if (late >= 1000 / FPS && late <= slip) slip -= (int)late, clock = wall = due;
            }
            if (until && t >= until) until = 0, redraw = au.paused;
            int cap =
                au.paused && !until && !seek ? 1000 : 100; /* paused and still: wait on a key */
            int wait = cap, fate = have == size ? frame_due(n, clock) : 0;
            if (fate == 2 && t - shown >= LATE_MS) fate = 1;
            /* Q2 Core 1.9.3: the first picture stood still until the sound was heard, about half a second: it shows with it */
            int hold = paced && ready && !n && !au.paused && !au.played && !au.refused && t - ready < HOLD_MS;
            int queued = 0;
            if (ahead && ready && !n && t - ready < BOOT_FILL_MS && !ioctl(vp[0], FIONREAD, &queued)) hold = queued < ahead;
            if (hold) fate = 0;
            if (fate && n == 1 && !moving) moving = t;
            if (boot_over()) break;
            if (fate == 1) shown = t, ++total;
            if (fate == 2) ++skipped;
            if (fate == 1 ||
                (redraw && have == size)) { /* paused, the next frame shows the change */
                for (unsigned y = 0; y < H; ++y)
                    memcpy(mem + (back + y) * line, frame + y * row, row);
                dither_rows((unsigned *)(mem + back * line), line / 4, 0, 0, W, H);
                if (until)
                    overlay(mem + back * line, line, pos_bar ? at + seek + n / FPS : vol,
                            pos_bar ? len : 100);
                if (!one) { /* draw the hidden page and pan, as demo does */
                    var[5] = back;
                    ioctl(fb, FBIOPAN_DISPLAY, var);
                    back = back ? 0 : H;
                }
                redraw = 0;
            }
            if (fate) {
                ++n, have = 0;
                continue;
            }
            if (have == size && !au.paused) wait = hold ? 5 : (int)((long long)n * 1000 / FPS - clock) + 1;
            if (seek && seek_at - t < wait) wait = (int)(seek_at - t);
            if (seek && wait <= 0) break;
            struct pollfd p[2] = { { sock, 1, 0 }, { vp[0], 1, 0 } }; /* POLLIN */
            poll(p, have < size ? 2 : 1, wait < cap ? wait : cap);
            char c[2] = { 0 };
            if (p[0].revents && recv(sock, c, 2, 0) > 0) {
                t = now_ms(); /* the wait may have been a second: the time to the key counts before
                                 the toggle, and a seek's 400 ms and a bar's 1.5 s run from the key
                               */
                if (!au.paused) wall += t - last;
                last = t;
                if (c[0] == 'p' || c[0] == 'a' || c[0] == 'r') {
                    au.paused = video_pause(au.paused, c[0]);
                    video_state(au.paused);
                }
                if ((c[0] == 'f' || c[0] == 'b') && !loop) /* a GIF has nowhere to seek */
                    seek += c[0] == 'f' ? SEEK_S : -SEEK_S, seek_at = t + SEEK_WAIT_MS;
                if (c[0] == 'g') au.gain = soft ? bt_gain((unsigned char)c[1]) : 65536;
                if (c[0] == 'v') vol = (unsigned char)c[1], au.gain = soft ? bt_gain(vol) : 65536;
                if (c[0] && c[0] != 'p' && c[0] != 'a' && c[0] != 'r' && c[0] != 'g' &&
                    c[0] != 'q' && (!loop || c[0] == 'v')) /* s, f, b, v: the bar */
                    pos_bar = c[0] != 'v', until = t + OVERLAY_MS, redraw = au.paused;
                quit = c[0] == 'q';
            }
            if (have < size && p[1].revents) {
                int r = read(vp[0], frame + have, size - have);
                ended = r <= 0;
                if (r > 0) have += (unsigned)r;
            }
        }
        if (pid > 0) kill(pid, SIGKILL), waitpid(pid, 0, 0);
        held = au.paused && !quit; /* a seek keeps the pause, showing its first frame */
        au.paused = 0;             /* so the writer reads to the end and stops */
        struct timespec by;        /* CLOCK_REALTIME, as pthread_timedjoin_np takes it */
        clock_gettime(0, &by), by.sec += 2;
        if (thread && !stuck && pthread_timedjoin_np(thread, 0, &by)) stuck = 1; /* still in ALSA */
        close(vp[0]);
        if (thread && !stuck && !quit && !seek && !held)
            snd_pcm_drain(au.pcm); /* an end: the buffer plays out */
        if (audio && !stuck) close(ap[0]), snd_pcm_drop(au.pcm), snd_pcm_prepare(au.pcm);
        place = quit && !loop ? resume_at(at + seek + n / FPS, len) : 0; /* a pending seek too */
        int lost = (stuck || mute) && audio; /* the sound stalled in this run: on from here, silent */
        if (stuck || mute) audio = 0;
        if (seek || lost) {
            at += n / FPS + seek;
            at = at < 0 ? 0 : at;
        } else if (!n && first && audio)
            audio = 0; /* no sound stream: once more, silent, on the clock */
        else
            break;
        first = 0;
    }
    if (boot_over()) return 0;
    if (boot_anim) { /* the frame on show onto the page the player finds, then the player's turn */
        if (var[5] != y0)
            for (unsigned y = 0; y < H; ++y)
                memcpy(mem + (y0 + y) * line, mem + (var[5] + y) * line, row);
        if (var[5] != y0) var[5] = y0, ioctl(fb, FBIOPAN_DISPLAY, var);
        unlink(BOOT_FLAG);
        usleep(BOOT_REST_MS * 1000);
        return 0;
    }
    /* Q2 Core 1.9.2: how the last video went, in test builds only (build.py --logs) */
    void *log = Q2CORE_LOGS ? fopen("/mnt/mmc/Reports/video.txt", "w") : 0;
    if (log) {
        char s[400];
        int k = snprintf(s, sizeof s, "Sound to: %s%s\nPicture: %d x %d, %d s long%s\nShown: %d pictures, %d skipped\n"
                         "After the press: file read %d ms, picture ready %d ms, sound heard %d ms, moving %d ms\n%s%s",
                         argv[1], au.pcm ? "" : " (did not open)", w, h, len, large ? ", too large" : "", total, skipped,
                         (int)(probed - began), pictured ? (int)(pictured - began) : 0,
                         sounded ? (int)(sounded - began) : 0, moving ? (int)(moving - began) : 0,
                         stuck ? "The sound output took nothing: went on without sound\n" : "",
                         muted ? "The sound output refused the sound: went on without sound\n" : "");
        fwrite(s, 1, k < (int)sizeof s ? (unsigned)k : sizeof s - 1, log);
        fclose(log);
    }
    if (au.pcm && !stuck) snd_pcm_close(au.pcm);
    if (dac >= 0) ioctl(dac, DAC_MUTE, &on); /* as hciplayer leaves it stopped */
    if (var[5] != y0) var[5] = y0, ioctl(fb, FBIOPAN_DISPLAY, var);
    fd = open(Q2VIDEO_PLACE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) write(fd, &place, sizeof place), close(fd);
    unlink(Q2VIDEO_SOCK);
    unlink("/tmp/q2video.state");
    if (stuck) _exit(0); /* the writer is still in ALSA: no library teardown under it */
    return large ? TOO_LARGE : 0;
}
#endif
