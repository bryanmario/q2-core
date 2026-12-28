/* Now Playing's fourth page (docs/ipod.md#visualizer): the music as heard, read from hciplayer's tap
 * (peq.h), in one of four styles, white on the song's blur (neo.c paints that under it): the Halo, the Spectrum, the
 * Oscilloscope and the VU Meters, in that order; a tap moves to the next. Its numbers are the design's, in screen
 * coordinates. */
#include "peq.h"
#include "offsets.inc"
#ifndef PEQ_HOST
#include "neo.h"
#endif

/* clang-format off */
#define VIS_N 1024           /* frames each frame analyses */
#define VIS_HALO 64          /* log-spaced bands, 40 Hz to 16 kHz: the Halo's bars, pairs the spectrum's */
#define VIS_SPAN 3072        /* frames the scope starts its wave in: one crossing, then VIS_W points 4 frames apart */
#define VIS_X 28
#define VIS_W 320            /* the scope's points, a px apart */
/* clang-format on */
#define TAU 6.2831853f
enum { SPECTRUM, SCOPE, METERS, HALO, STYLES }; /* as saved; the Halo is the first a new Q2 shows */

static struct {
    float re[VIS_N], im[VIS_N], pcm[VIS_SPAN][2], hann[VIS_N]; /* hann[VIS_N / 2] is 0 until filled */
    float level[VIS_HALO], peak[VIS_BARS], fall[VIS_BARS], wave[2][VIS_W], vu[2], gain, spin, bass,
        turn, speed; /* the Halo's cover: its angle, and its speed, 0 at rest to 1 */
    unsigned held[VIS_BARS], bin_rate;
    int bin[VIS_HALO + 1]; /* each band's first FFT bin at bin_rate */
#ifndef PEQ_HOST
    void *win, *slide, *page;
    vis_tap *tap;
    unsigned timer, last, named, heard; /* heard: the last tick with audio */
    unsigned retry;                     /* a paint missed while not settled looks again (look) */
    int ox, page_x; /* the slide area's x in the window; the page's canvas x there as last painted */
    int seen;       /* the page was painted in this frame: some of it is on the screen */
    int style;
    int quiet; /* at rest (not playing, nothing heard), the style's name gone, as last ticked: its
                * change repaints */
    unsigned drawn; /* what stood round the moving part as the last tick drew it (around), 0: draw it again */
#endif
} vz __attribute__((section(".scratch")));

/* In-place radix-2 FFT of n complex values, n a power of two. */
static void fft(float *re, float *im, int n) {
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i];
            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        float wr = cosf(TAU / len), wi = -sinf(TAU / len);
        for (int i = 0; i < n; i += len) {
            float cr = 1, ci = 0;
            for (int k = i; k < i + len / 2; ++k) {
                float tr = re[k + len / 2] * cr - im[k + len / 2] * ci,
                      ti = re[k + len / 2] * ci + im[k + len / 2] * cr;
                re[k + len / 2] = re[k] - tr;
                im[k + len / 2] = im[k] - ti;
                re[k] += tr;
                im[k] += ti;
                float t = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = t;
            }
        }
    }
}

static int band_bin(int b, unsigned rate) {
    return (int)(40 * pow(400, (double)b / VIS_HALO) * VIS_N / rate + 0.5);
}

/* level[VIS_HALO]: each band's loudest bin of the Hann-windowed mono mix of VIS_N frames at rate, 0
 * at VIS_FLOOR_DB below a full-scale sine to 1 at it. */
void vis_bands(const float (*pcm)[2], unsigned rate, float *level) {
    if (!vz.hann[VIS_N / 2]) /* the window, once */
        for (int i = 0; i < VIS_N; ++i)
            vz.hann[i] = 0.25f - 0.25f * cosf(TAU * i / (VIS_N - 1)); /* with the mono mix's 1/2 */
    for (int i = 0; i < VIS_N; ++i) {
        vz.re[i] = (pcm[i][0] + pcm[i][1]) * vz.hann[i];
        vz.im[i] = 0;
    }
    fft(vz.re, vz.im, VIS_N);
    if (vz.bin_rate != rate) {
        for (int b = 0; b <= VIS_HALO; ++b) vz.bin[b] = band_bin(b, rate);
        vz.bin_rate = rate;
    }
    for (int b = 0; b < VIS_HALO; ++b) {
        int lo = vz.bin[b], hi = vz.bin[b + 1];
        float m = 0;
        for (int k = lo; k < (hi > lo ? hi : lo + 1) && k < VIS_N / 2; ++k) {
            float p = vz.re[k] * vz.re[k] + vz.im[k] * vz.im[k];
            if (p > m) m = p;
        }
        /* A full-scale sine peaks at N / 4 under the Hann window. */
        float v = m > 0 ? 1 + (float)decibels(m * 16 / ((float)VIS_N * VIS_N)) / VIS_FLOOR_DB : 0;
        level[b] = v < 0 ? 0 : v > 1 ? 1 : v;
    }
}

static float bar(int i) { return (vz.level[2 * i] + vz.level[2 * i + 1]) / 2; }

/* VU position 0 to 1 of a level in VU (dB): proportional to voltage, +3 at the end, as the meter's
 * scale. */
static float vu_at(float vu) { return (float)pow(10, (vu - 3) / 20); }

void vis_reset(void) {
    /* An inactive style has no fresh history; start it at rest, including while paused. */
    memset(vz.level, 0, sizeof vz.level);
    memset(vz.peak, 0, sizeof vz.peak);
    memset(vz.wave, 0, sizeof vz.wave);
    memset(vz.vu, 0, sizeof vz.vu);
    vz.bass = 0;
}

/* Only the visible style consumes analysis work; scope and meters do not need an FFT. */
void vis_analyze(int style, unsigned rate, float dt, unsigned now) {
    float target[VIS_HALO] = { 0 };
    if (style == SPECTRUM || style == HALO) {
        if (rate) vis_bands(vz.pcm, rate, target);
        for (int b = 0; b < VIS_HALO; ++b) {
            float fall = vz.level[b] - VIS_DECAY * dt;
            vz.level[b] = target[b] > vz.level[b] ? vz.level[b] + (target[b] - vz.level[b]) * 0.6f
                          : target[b] > fall      ? target[b]
                                                  : fall;
        }
    }
    if (style == SPECTRUM)
        for (int i = 0; i < VIS_BARS; ++i) {
            if (bar(i) >= vz.peak[i]) {
                vz.peak[i] = bar(i);
                vz.fall[i] = 0;
                vz.held[i] = now + VIS_HOLD_MS;
            } else if ((int)(now - vz.held[i]) > 0) {
                vz.fall[i] += VIS_GRAVITY * dt;
                vz.peak[i] -= vz.fall[i] * dt;
                if (vz.peak[i] < bar(i)) vz.peak[i] = bar(i);
            }
        }
    if (style == SCOPE) {
        int at = 0;
        float loud = 0.15f;
        for (int i = 1; rate && i < VIS_SPAN - 4 * VIS_W - 8 && !at; ++i)
            if (vz.pcm[i - 1][0] < 0 && vz.pcm[i][0] >= 0) at = i;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < VIS_W; ++i) {
                float sum = 0;
                for (int k = 0; rate && k < 6; ++k) sum += vz.pcm[at + 4 * i + k][ch];
                vz.wave[ch][i] = rate ? sum / 6 : vz.wave[ch][i] * 0.8f;
                if (__builtin_fabsf(vz.wave[ch][i]) > loud) loud = __builtin_fabsf(vz.wave[ch][i]);
            }
        /* quiet music fills the page too, slowly: a tenth of the way a frame */
        if (rate) vz.gain = vz.gain > 0 ? 0.9f * vz.gain + 0.1f * loud : loud;
    }
    if (style == METERS)
        for (int ch = 0; ch < 2; ++ch) {
            float sum = 0;
            for (int i = 0; rate && i < VIS_N; ++i) sum += vz.pcm[i][ch] * vz.pcm[i][ch];
            float to = sum > 0 ? vu_at((float)decibels(sum / VIS_N) - VIS_VU_REF_DB) : 0;
            vz.vu[ch] += ((to > 1 ? 1 : to) - vz.vu[ch]) * dt / (dt + 0.065f);
        }
    if (style == HALO) {
        float bass = (vz.level[0] + vz.level[2] + vz.level[4] + vz.level[6]) / 4;
        vz.bass += (bass - vz.bass) * 0.5f;
    }
}

#ifndef PEQ_HOST
/* The slide_view is on this page. */
static int on_page(void) {
    return vz.page &&
           widget_get_prop_int(vz.slide, "value", 0) == (int)widget_count_children(vz.slide) - 1;
}

/* Now Playing is on top, on this page, with the screen on. */
static int showing(void) {
    return on_page() && g_backlight_status &&
           window_manager_get_top_window(window_manager()) == vz.win;
}

/* Showing and still: no window sliding, and the page last painted at the slide area's left edge, so
 * not dragged or mid-slide (value only changes once a slide ends); a tap leaves it there. */
static int settled(void) {
    return showing() && !window_manager_is_animating(window_manager()) && !vz.page_x;
}

/* The tap, mapped read-only; demo makes the file whole under another name first (peq.h). */
static vis_tap *tap(void) {
    static unsigned tried;
    if (vz.tap) return vz.tap;
    unsigned now = time_now_ms();
    if (tried && now - tried < 1000) return 0; /* it failed just now: not at every frame */
    tried = now | 1;
    int fd = open(VIS_FILE, 2); /* O_RDWR */
    if (fd < 0) {
        fd = open(VIS_FILE ".tmp", 0x302, 0644); /* O_RDWR | O_CREAT | O_TRUNC (MIPS) */
        if (fd < 0) return 0;
        /* written, not only made long: a hole in a full /tmp is a crash at its first write */
        static const char zero[512];
        unsigned left = sizeof(vis_tap);
        while (left) {
            int n = (int)write(fd, zero, left < sizeof zero ? left : sizeof zero);
            if (n <= 0) break;
            left -= (unsigned)n;
        }
        if (left || rename(VIS_FILE ".tmp", VIS_FILE)) {
            close(fd);
            return 0;
        }
    }
    void *p = mmap(0, sizeof(vis_tap), 3, 1, fd, 0); /* PROT_READ | PROT_WRITE (want), MAP_SHARED */
    close(fd);
    return vz.tap = p == (void *)-1 ? 0 : p;
}

/* The frames heard now, into vz.pcm (VIS_N, the scope's VIS_SPAN): VIS_LATENCY_MS behind the tap's last write,
 * moved on by the time since it. Their rate, or 0 when nothing plays. */
static unsigned capture(void) {
#ifdef NP_FAKE /* the emulator's only: it plays nothing, so a made-up sound */
    static float t0;
    unsigned r = 7;
    float beat = 0.35f + 0.65f * __builtin_fabsf(sinf(t0 * 3));
    for (int i = 0; i < VIS_SPAN; ++i) {
        float t = t0 + (float)i / 44100, v = 0;
        for (int k = 0; k < 24; ++k) v += sinf(TAU * t * (55.0f * (float)(1 << (k / 3)) * (1 + 0.31f * (float)(k % 3))) + (float)k) * (k < 3 ? beat : 0.9f) / (float)(2 + k);
        r = r * 1103515245u + 12345u;
        vz.pcm[i][0] = 0.22f * v + 0.01f * (float)(int)(r >> 16 & 255) / 128 - 0.01f, vz.pcm[i][1] = vz.pcm[i][0] * 0.8f;
    }
    t0 += 0.04f;
    return 44100;
#endif
    vis_tap *t = tap();
    if (!t || mclGetPlayStatus() != 2) return 0;
    ++t->want; /* keep the writer copying */
    unsigned seq = t->seq, rate = t->rate;
    long long age = now_ns() - t->stamp;
    /* nothing written lately (DSD, or the filter is off), or a stamp read torn mid-write: one frame
     * at rest */
    if (!rate || age < 0 || age > 1000000000LL) return 0;
    int lag = (int)(rate * (VIS_LATENCY_MS / 1000.0f - (int)age * 1e-9f));
    lag = lag < 0 ? 0 : lag > VIS_RING / 2 ? VIS_RING / 2 : lag; /* well clear of the next write */
    unsigned n = vz.style == SCOPE ? VIS_SPAN : VIS_N;
    for (unsigned i = 0, at = seq - (unsigned)lag - n; i < n; ++i) {
        vz.pcm[i][0] = t->ring[(at + i) % VIS_RING][0];
        vz.pcm[i][1] = t->ring[(at + i) % VIS_RING][1];
    }
    return rate;
}

/* The timer repaints: audio in the last 1.5 s or a style name still fading. ringnav_sleep keeps
 * stock's pace while it does. */
int visualizer_live(void) {
    unsigned now = time_now_ms();
    return vz.timer && (now - vz.heard <= 1500 || now - vz.named <= 1500);
}

/* What a frame repaints, the window's rows: the drawing and the line under it, never the dots. */
#define VIS_ROWS { 0, 0, 375, 226 }
/* ... and all that moves in each style, in the window: a frame repaints this alone while nothing round it has changed.
 * The bars and their caps; the oscilloscope as ever, for its glow's joins spike far past the wave; both needles and arcs;
 * the ring and its bars, 99 px and a round end from the middle. A stroke that starts in one of these ends in it. */
static const rect_t moving[STYLES] = { { 26, 3, 323, 196 }, VIS_ROWS, { 50, 54, 276, 112 }, { 86, 0, 203, 202 } };
/* What stands round it, hashed: the song's words, its cover and so its blur, the style. 0: it changes by itself (the
 * style's name on its way out, a message). */
static unsigned around(unsigned now) {
    static const char *const words[] = { "scrlabel_title", "scrlabel_artist" };
    unsigned key = (FNV_SEED ^ neo_cover_key()) * 16777619u;
    if ((vz.named && now - vz.named <= 1500) || neo_message_up()) return 0;
    for (int i = 0; i < 2; ++i) {
        void *l = widget_lookup(vz.win, words[i], 1);
        const unsigned *s = l ? widget_get_text(l) : 0;
        for (int n = 0; s && s[n] && n < 160; ++n) key = (key ^ s[n]) * 16777619u;
        key = (key ^ 0xb7u) * 16777619u;
    }
    return (key * 31 + (unsigned)vz.style) | 1;
}
/* Each 1000 / VIS_FPS ms while showing: the levels rise fast and fall at VIS_DECAY a second, a cap
 * holds VIS_HOLD_MS over each spectrum bar's peak, then falls under VIS_GRAVITY; the scope starts
 * on a rising zero crossing so the wave stands still; the VU needles integrate over 300 ms. With
 * nothing playing every one comes to rest. */
static int tick(const void *unused) {
    if (!showing()) {
        vz.timer = 0;
        return 7; /* RET_REMOVE */
    }
    /* The tap lives in hciplayer's PEQ filter, which boot leaves out of the chain when PEQ is off:
     * the first tick (outside the paint) while playing puts it in, in bypass, as the editor's
     * switch does. */
    peq_chain();
    unsigned now = time_now_ms(), rate = capture();
    float dt = (now - vz.last) / 1000.0f;
    vz.last = now;
    if (dt > 0.1f) dt = 0.1f;
    if (rate || now - vz.heard <= 1500) vis_analyze(vz.style, rate, dt, now);
    /* 1.5 s after the audio stops everything has come to rest (a cap's hold and fall, the wave's
     * fade) and the style's name has faded: one repaint puts the track's name under it, then none
     * until it plays again. */
    if (rate) vz.heard = now;
    /* A finger resting on the page pauses nothing: under it the page drew only when something else
     * repainted, a frame a second (#303). A drag is the page off its place, which settled() sees.
     */
    int still = settled();
    rect_t rows = VIS_ROWS;
    if (still &&
        vz.quiet != (now - vz.heard > 1500 && now - vz.named > 1500 && mclGetPlayStatus() != 2)) {
        vz.quiet = !vz.quiet; /* at rest, the style's name gone: the track's name, or back */
        widget_invalidate_force(vz.win, &rows);
    }
    if (!visualizer_live() || !still) return 8; /* RET_REPEAT */
    vz.spin += dt * 0.15f;                      /* radians a second */
    /* The record: up to speed as the music starts, down to rest once it stops, before the last
     * repaint (visualizer_live). */
    float ease = dt * VIS_TURN_EASE;
    vz.speed += ((rate ? 1.0f : 0.0f) - vz.speed) * (ease < 1 ? ease : 1);
    vz.turn += dt * vz.speed * (TAU / VIS_TURN_S);
    if (vz.turn >= TAU) vz.turn -= TAU;
    unsigned stands = around(now);
    if (stands && stands == vz.drawn) rows = moving[vz.style];
    vz.drawn = stands;
    widget_invalidate_force(vz.win, &rows);
    return 8; /* RET_REPEAT */
}

static void arm(void) {
    if (vz.timer || !showing()) return;
    vz.last = time_now_ms();
    vz.drawn = 0;
    if (vz.last - vz.heard > 1500) vis_reset();
    vz.timer = timer_add(tick, 0, 1000 / VIS_FPS);
}

static void line(void *vg, float x0, float y0, float x1, float y1) {
    vgcanvas_begin_path(vg);
    vgcanvas_move_to(vg, x0, y0);
    vgcanvas_line_to(vg, x1, y1);
    vgcanvas_stroke(vg);
}

/* A rounded rectangle as a sub-path of the current path. Stock vgcanvas_rounded_rect begins a new
 * path itself, so in one path of 32 bars only the last survived; its arcs and lines do not. */
static void capsule(void *vg, float x, float y, float w, float h, float r) {
    if (r > h / 2) r = h / 2;
    vgcanvas_move_to(vg, x, y + r);
    vgcanvas_arc(vg, x + r, y + r, r, TAU / 2, TAU * 3 / 4, 0);
    vgcanvas_arc(vg, x + w - r, y + r, r, TAU * 3 / 4, TAU, 0);
    vgcanvas_arc(vg, x + w - r, y + h - r, r, 0, TAU / 4, 0);
    vgcanvas_arc(vg, x + r, y + h - r, r, TAU / 4, TAU / 2, 0);
    vgcanvas_close_path(vg);
}

static void disc(void *vg, float x, float y, float r, unsigned color) {
    vgcanvas_begin_path(vg);
    vgcanvas_arc(vg, x, y, r, 0, TAU, 0);
    vgcanvas_set_fill_color(vg, color);
    vgcanvas_fill(vg);
}

#define TINT(a) rgba(0xffffff, (unsigned)(255 * (a) + .5f))
#define AMBER 0xffb53cu
/* 32 capsules, half clear at their foot, white at full height, a cap on each peak and a faint reflection. */
static void spectrum(void *vg) {
    const float base = 196, tall = 150, w = 6.6f;
    /* Three fills for all the bars: the bars (one gradient, in page coordinates, serves them all),
     * their reflections and their caps. A fill each costs a frame. */
    for (int k = 0; k < 3; ++k) {
        vgcanvas_begin_path(vg);
        for (int i = 0; i < VIS_BARS; ++i) {
            float x = VIS_X + (float)i * 10.06f, h = bar(i) * tall, p = vz.peak[i] * tall;
            if (h < 3) h = 3;
            if (!k)
                capsule(vg, x, base - h, w, h, 3);
            else if (k == 1)
                capsule(vg, x, base + 3, w, h * 0.22f, 3);
            else
                capsule(vg, x, base - (p > h ? p : h) - 5, w, 2.4f, 1.2f);
        }
        if (k == 2)
            vgcanvas_set_fill_color(vg, TINT(.92f));
        else if (k)
            vgcanvas_set_fill_linear_gradient(vg, 0, base, 0, base + 26, TINT(.2f), TINT(0));
        else
            vgcanvas_set_fill_linear_gradient(vg, 0, base, 0, base - tall, TINT(.5f), TINT(1));
        vgcanvas_fill(vg);
    }
}

/* The right channel a faint line, the left over it with a glow: two wide faint strokes under a full one; a point
 * every 2 px, which the anti-aliasing hides. */
static void scope(void *vg) {
    static const struct {
        float width, a;
    } pass[] = { { 2, .3f }, { 13, .1f }, { 8, .2f }, { 3, 1 } };
    float gain = 72 / (vz.gain > 0.15f ? vz.gain : 0.15f);
    vgcanvas_set_line_join(vg, "round");
    for (int k = 0; k < 4; ++k) {
        const float *w = vz.wave[!k];
        vgcanvas_begin_path(vg);
        for (int x = 0; x < VIS_W; x += 2) {
            float y = w[x] * gain;
            y = 132 - (y > 80 ? 80 : y < -80 ? -80 : y);
            if (x)
                vgcanvas_line_to(vg, (float)(VIS_X + x), y);
            else
                vgcanvas_move_to(vg, VIS_X, y);
        }
        vgcanvas_set_line_width(vg, pass[k].width);
        vgcanvas_set_stroke_color(vg, TINT(pass[k].a));
        vgcanvas_stroke(vg);
    }
    vgcanvas_set_line_join(vg, "miter");
}

/* Two glass faces, left and right: an arc from -20 to +3 VU, heavier and amber past 0, its ticks and the needle. */
#define METER_R 90.0f
#define METER_Y 192
#define METER_X(ch) (105 + 165 * (ch)) /* the pivot's */
#define METER_SPREAD 1.12f
#define METER_ZERO (-TAU / 4 - METER_SPREAD / 2)
static void meters(void *vg) {
    static const signed char marks[] = { -20, -10, -7, -5, -3, -1, 0, 1, 2, 3 };
    const float r = METER_R, py = METER_Y, spread = METER_SPREAD, zero = METER_ZERO;
    for (int ch = 0; ch < 2; ++ch) {
        float cx = (float)METER_X(ch);
        for (int over = 0; over < 2; ++over) { /* up to 0 VU, then past it */
            unsigned ink = over ? rgba(AMBER, 255) : TINT(.75f);
            float from = zero + (over ? spread * vu_at(0) : 0), to = over ? zero + spread : zero + spread * vu_at(0);
            vgcanvas_set_stroke_color(vg, ink);
            vgcanvas_set_line_width(vg, over ? 4 : 2);
            vgcanvas_begin_path(vg);
            vgcanvas_arc(vg, cx, py, over ? r - 2 : r - 1, from, to, 0); /* its band lies inside r, as drawn */
            vgcanvas_stroke(vg);
            vgcanvas_set_line_width(vg, 2);
            vgcanvas_begin_path(vg);
            for (unsigned i = 0; i < sizeof marks; ++i) {
                float a = zero + spread * vu_at(marks[i]), c = cosf(a), s = sinf(a),
                      out = marks[i] == -20 || marks[i] == -5 || marks[i] == 0 || marks[i] == 3 ? 9 : 5;
                if ((marks[i] > 0) != over) continue;
                vgcanvas_move_to(vg, cx + c * r, py + s * r);
                vgcanvas_line_to(vg, cx + c * (r + out), py + s * (r + out));
            }
            vgcanvas_stroke(vg);
        }
        float a = zero + spread * vz.vu[ch];
        vgcanvas_set_line_width(vg, 2.4f);
        vgcanvas_set_stroke_color(vg, TINT(1));
        line(vg, cx, py, cx + cosf(a) * (r + 3), py + sinf(a) * (r + 3));
        disc(vg, cx, py, 7, rgba(0xeceff4, 255));
        disc(vg, cx, py, 3, rgba(0x78808c, 255));
    }
}
/* ... its words, on the canvas, whose origin is the screen's. */
static void meter_words(void *canvas) {
    static const struct {
        signed char vu;
        const char *s;
    } words[] = { { -20, "-20" }, { -5, "-5" }, { 0, "0" }, { 3, "+3" } };
    for (int ch = 0; ch < 2; ++ch) {
        for (unsigned i = 0; i < 4; ++i) {
            float a = METER_ZERO + METER_SPREAD * vu_at(words[i].vu);
            neo_line(canvas, words[i].s, (int)((float)METER_X(ch) + cosf(a) * (METER_R + 21) + .5f) - 20,
                     (int)(METER_Y + sinf(a) * (METER_R + 21) - .5f) - 11, 40, 22, 17, PLAIN_NUM,
                     words[i].vu > 0 ? 0xff000000u | AMBER : 0xe6ffffffu, WORDS_CENTRE);
        }
        neo_line(canvas, ch ? "R" : "L", METER_X(ch) - 66, METER_Y - 14, 24, 24, 18, SEMI, WHITE, WORDS_CENTRE);
    }
}

/* VIS_HALO bars, mirrored left and right, round Now Playing's cover, turning slowly, with the bass pulsing the ring.
 * The cover is a record: it turns while a song plays (coverflow_spin). */
#define HALO_X 187.5f
#define HALO_Y 137.0f
#define HALO_R 64
static void halo(void *vg) {
    float r0 = HALO_R + 8 + 4 * vz.bass;
    vgcanvas_set_line_width(vg, 2);
    vgcanvas_begin_path(vg);
    vgcanvas_arc(vg, HALO_X, HALO_Y, HALO_R + 2 + 2 * vz.bass, 0, TAU, 0);
    vgcanvas_set_stroke_color(vg, TINT(.3f + .5f * vz.bass));
    vgcanvas_stroke(vg);
    vgcanvas_set_line_cap(vg, "round");
    vgcanvas_set_line_width(vg, 3);
    for (int level = 0; level < 6; ++level) { /* a stroke per shade, its bars all in one path */
        vgcanvas_begin_path(vg);
        for (int i = 0; i < VIS_HALO; ++i) {
            float v = bar(i < VIS_HALO / 2 ? i : VIS_HALO - 1 - i),
                  a = vz.spin - TAU / 4 + TAU * (float)i / VIS_HALO;
            if ((v >= 1 ? 5 : (int)(v * 6)) != level) continue;
            float c = cosf(a), s = sinf(a), len = 2 + (float)pow(v, 1.6) * (97 - r0);
            vgcanvas_move_to(vg, HALO_X + c * r0, HALO_Y + s * r0);
            vgcanvas_line_to(vg, HALO_X + c * (r0 + len), HALO_Y + s * (r0 + len));
        }
        vgcanvas_set_stroke_color(vg, TINT(.45f + .55f * (float)(2 * level + 1) / 12));
        vgcanvas_stroke(vg);
    }
    vgcanvas_set_line_cap(vg, "butt");
}

/* A paint missed under a window on its way: once still, the page paints again. */
static int look(const void *unused) {
    if (on_page() && !settled()) return 8; /* RET_REPEAT: an overlay can outlast one retry. */
    vz.retry = 0;
    if (settled()) widget_invalidate_force(vz.win, 0);
    return 0; /* a one-shot */
}

/* ringnav_paint, after stock, on Now Playing's window (after all its children): the current style, and for 1.5 s
 * after a change the style's name, fading over its last half second; the song's otherwise. Drawn on the window, not on
 * the page: the slide_view clips the page it was given at run time to a sliver. It goes with the page under a finger,
 * past the last one too (Q2 Core 1.9.0: it was gone until the finger let go). Painting starts the timer. */
void visualizer_paint(void *w, void *canvas) {
    static const char *const names[] = { "Spectrum", "Oscilloscope", "VU Meters", "Halo" };
    if (!w) return;
    if (w == vz.page) { /* the page paints first, its canvas x 0 only when still */
        vz.page_x = I(canvas, CANVAS_X) - vz.ox;
        vz.seen = 1;
        return;
    }
    if (w != vz.win) return;
    int seen = vz.seen, x = vz.page_x;
    vz.seen = 0;
    if (!P(canvas, CANVAS_LCD) || !(on_page() || (seen && x > -375 && x < 375))) return;
    arm();
    if (x) vz.drawn = 0; /* a drag: all of it again once it is back in its place */
    if (window_manager_get_top_window(window_manager()) != vz.win || !g_backlight_status ||
        window_manager_is_animating(window_manager())) { /* under a closing window (the lock screen): paused,
                                                          * nothing else would paint it once that ends */
        vz.drawn = 0;
        if (!vz.retry && on_page()) vz.retry = timer_add(look, 0, VIS_RETRY_MS);
        return;
    }
    unsigned raw = ui_ink_raw(1), now = time_now_ms(), shown = now - vz.named;
    I(canvas, CANVAS_Y) -= TOP; /* the screen's rows */
    I(canvas, CANVAS_X) += x;
    if (vz.style == HALO)
        coverflow_spin(w, canvas, neo_np_picture(), neo_cover_key(), 122, 72, 2 * HALO_R, vz.turn);
    if (vz.style == METERS)
        for (int ch = 0; ch < 2; ++ch) neo_box(canvas, 26 + 165 * ch, 48, 158, 170, 20, NB_SLIDE);
    void *vg = canvas_get_vgcanvas(canvas);
    if (vg) {
        vgcanvas_save(vg);
        vgcanvas_translate(vg, (float)I(canvas, CANVAS_X), (float)I(canvas, CANVAS_Y));
        if (vz.style == SPECTRUM)
            spectrum(vg);
        else if (vz.style == SCOPE)
            scope(vg);
        else if (vz.style == METERS)
            meters(vg);
        else
            halo(vg);
        vgcanvas_restore(vg);
    }
    if (vz.style == METERS) meter_words(canvas);
    if (vz.named && shown < 1500) {
        unsigned a = shown < 1000 ? 235 : 235 * (1500 - shown) / 500;
        if (a) neo_line(canvas, names[vz.style], 40, 236, 295, 24, 17, PLAIN, a << 24 | 0xffffffu, WORDS_CENTRE);
    } else if (!neo_message_up()) { /* the track: title · artist; a message lies there */
        void *tl = widget_lookup(vz.win, "scrlabel_title", 1),
             *al = widget_lookup(vz.win, "scrlabel_artist", 1);
        const unsigned *t = tl ? widget_get_text(tl) : 0, *a = al ? widget_get_text(al) : 0;
        unsigned text[160], n = 0;
        while (t && *t && n < 100) text[n++] = *t++;
        if (n && a && *a) text[n++] = ' ', text[n++] = 0xb7, text[n++] = ' ';
        while (a && *a && n < sizeof text / sizeof *text - 1) text[n++] = *a++;
        text[n] = 0;
        neo_wide_line(canvas, text, 40, 236, 295, 24, 17, PLAIN, 0xebffffffu, WORDS_CENTRE);
    }
    I(canvas, CANVAS_X) -= x;
    I(canvas, CANVAS_Y) += TOP;
    ui_ink_raw(raw);
}

static int next_style(void *ctx, void *event) {
    vz.style = (vz.style + 1) % STYLES;
    vis_reset();
    vz.named = time_now_ms() | 1; /* never 0, which is none */
    write_int_config(vz.style, "IPOD", "VIS");
    widget_invalidate_force(vz.win, 0);
    return 0;
}

static int slid(void *ctx, void *event) {
    arm();
    return 0;
}

static int gone(void *win, void *event) {
    if (win == vz.win) {
        stop_timer(&vz.timer);
        stop_timer(&vz.retry);
        vz.win = vz.slide = vz.page = 0;
        coverflow_spin_close();
    }
    return 0;
}

/* ringnav_playing: the page joins the slide_view's art, lyrics and info pages, and its dots. */
void visualizer_attach(void *win) {
    void *slide = widget_lookup(win, "slide_view", 1),
         *dots = widget_lookup(win, "slide_indicator1", 1);
    if (!slide) return;
    vz.style = config_value("IPOD", "VIS", STYLES, HALO);
    vz.win = win;
    vz.slide = slide;
    void *lrc = widget_lookup(slide, "view_lrc", 1);
    int w = I(slide, W_W) > 0 && I(slide, W_W) <= 375 ? I(slide, W_W) : 375;
    vz.page = list_item_create(slide, 0, 0, w, (lrc ? I(lrc, W_Y) : 0) + 186); /* a tap anywhere on it */
    widget_use_style(vz.page, "s_listitem_black");
    widget_on(vz.page, EVT_CLICK, next_style, 0);
    vz.ox = 0; /* the slide area in the window */
    for (void *p = slide; p && p != win; p = P(p, W_PARENT)) vz.ox += I(p, W_X);
    if (dots) widget_set_prop_int(dots, "max", (int)widget_count_children(slide));
    widget_on(slide, EVT_VALUE_CHANGED, slid, 0);
    widget_on(win, EVT_DESTROY, gone, win);
}
#endif
