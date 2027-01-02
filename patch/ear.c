/* q2ear: describes songs for Start Mix. A program of its own, started by analyze.c, one a core: a broken file ends it, never
 * the player, and the kernel gives the player the cores first (it runs at the lowest priority).
 *
 *   q2ear LIST OUT    LIST: for each song its length in seconds (0 not known), a NUL, its path, a NUL.
 *                     OUT: an ear_answer_t a song, in order, each written whole as it is known.
 *   q2ear -n FILE     FILE (MIX_FILE) again with each song's own neighbourhood (ear_t's near) worked out.
 *
 * Ten spots of 3 s, from 8% to 92% of the song. An MP3's are found by its own table and decoded by stock's libmad with
 * Q2 Core's synthesis (mp3_msa.c), nothing else of the file read: no cover, no start of ffmpeg, which cost more than the
 * listening. Any other file's ten come from stock's ffmpeg in one run, at the file's own rate. Then 16 kHz, one channel,
 * and ear_net.c. Measures and how it was taught: docs/internals.md, Start Mix. */
#include "mp3_synth.h"
#include "ear.h"
#include <msa.h>

/* mad.h's stream, and libmad */
typedef struct {
    const unsigned char *buffer, *bufend;
    unsigned skiplen;
    int sync;
    unsigned freerate;
    const unsigned char *this_frame, *next_frame;
    unsigned char ptr[8];
    unsigned anc[2], anc_bitlen;
    void *main_data;
    unsigned md_len;
    int options, error;
    unsigned char slack[64];
} mad_stream;
void mad_stream_init(mad_stream *), mad_stream_buffer(mad_stream *, const unsigned char *, unsigned), mad_stream_finish(mad_stream *);
void mad_frame_init(mad_frame *), mad_frame_finish(mad_frame *);
int mad_frame_decode(mad_frame *, mad_stream *);
#define MAD_LSF 0x1000 /* a frame's flag: half the samples */

/* libc's (no headers for the Q2 here) */
int open(const char *, int, ...), close(int), rename(const char *, const char *), fsync(int);
long lseek(int, long, int);
int fork(void), pipe(int *), dup2(int, int), waitpid(int, int *, int), prctl(int, ...), strcasecmp(const char *, const char *);
int execl(const char *, const char *, ...), snprintf(char *, unsigned, const char *, ...), atoi(const char *);
void _exit(int) __attribute__((noreturn));
double sin(double), cos(double), log2(double), exp(double);
int main(int argc, char **argv);

enum { SPOTS = 10, N = 48128, TAPS = 48, HEAR_RATE = 16000, BAD_MAX = 200, QUIET = 33 /* -60 dB */ };
#define SPOT_S 3.008 /* N at HEAR_RATE */
#define EDGE __attribute__((aligned(16)))

/* ear_net.c: N samples into 200 numbers and the 608 behind them; the onsets' repeats added into ear_beat */
void ear_net(const short *x, const char *data, float *out, float *behind);
extern float ear_beat[96];

static float heard[SPOTS][808] EDGE;
static unsigned spots;
static const char *data;
static ear_answer_t answer;

/* ---- to 16 kHz ---- */

static short coef[640][TAPS + 8] EDGE;
static int steps_up, steps_down; /* 16000 / rate in lowest terms */
static int divisor(int a, int b) { return b ? divisor(b, a % b) : a; }
static void filter_for(int rate) {
    int g = divisor(HEAR_RATE, rate);
    if (steps_up == HEAR_RATE / g && steps_down == rate / g) return;
    steps_up = HEAR_RATE / g, steps_down = rate / g;
    double cut = rate > HEAR_RATE ? 15850.0 / rate : 0.97, pi = 3.14159265358979;
    for (int p = 0; p < steps_up; ++p) {
        double sum = 0, v[TAPS];
        for (int i = 0; i < TAPS; ++i) {
            double x = i - (TAPS / 2 - 1) - (double)p / steps_up;
            double w = x > -TAPS / 2 && x < TAPS / 2 ? 0.5 + 0.5 * cos(pi * x / (TAPS / 2)) : 0;
            v[i] = (x != 0 ? sin(pi * cut * x) / (pi * x) : cut) * w, sum += v[i];
        }
        for (int i = 0; i < TAPS; ++i) {
            double q = v[i] / sum * 16384;
            coef[p][i] = (short)(q < 0 ? q - 0.5 : q + 0.5);
        }
    }
}
/* What filter_for can take, from a file of any rate: 192,000 is halved twice. Music holds next to nothing where a plain
 * halving folds back onto what the ear hears. Its rate after. */
static int halve(short *x, unsigned n, int rate) {
    for (; rate > 48000; rate /= 2, n /= 2)
        for (unsigned i = 0; i < n / 2; ++i) x[i] = (short)((x[2 * i] + x[2 * i + 1]) >> 1);
    return rate;
}
static void to_hear_rate(const short *x, short *out) { /* x on a vector's edge */
    int at = 0, phase = 0, step = steps_down / steps_up, rest = steps_down % steps_up;
    for (int i = 0; i < N; ++i) {
        const v8i16 *p = (const v8i16 *)(const void *)(x + (at & ~7)), *c = (const v8i16 *)(const void *)coef[phase];
        v4i32 s = { 0 };
        v8i16 a = p[0];
        int k = (at & 7) * 2;
        for (int j = 0; j < TAPS / 8; ++j) {
            v8i16 b = p[j + 1];
            s = __msa_dpadd_s_w(s, (v8i16)__msa_sld_b((v16i8)b, (v16i8)a, k), c[j]);
            a = b;
        }
        v2i64 d = __msa_hadd_s_d(s, s);
        int v = ((int)(__msa_copy_s_d(d, 0) + __msa_copy_s_d(d, 1)) + 8192) >> 14;
        out[i] = (short)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
        at += step, phase += rest;
        if (phase >= steps_up) phase -= steps_up, ++at;
    }
}
/* One spot, one channel, at a rate filter_for was given; silence says nothing. */
static void hear_spot(const short *x) {
    static short at16[N + 16] EDGE;
    int loud = 0;
    to_hear_rate(x, at16);
    for (int i = 0; i < N && !loud; ++i) loud = at16[i] > QUIET || at16[i] < -QUIET;
    if (loud && spots < SPOTS) ear_net(at16, data, heard[spots], heard[spots] + 200), ++spots;
}
static unsigned spot_needs(int rate) { return (unsigned)((double)N * rate / HEAR_RATE) + TAPS + 16; }
static double spot_at(double sec, int i) { return sec * 0.08 + (sec * 0.84 - SPOT_S) * i / (SPOTS - 1); }

/* ---- an MP3 ---- */

static short own[160000 + 2304] EDGE; /* a spot at 48,000 and a frame over */
static unsigned char file[1 << 18];
static int read_at(int fd, long at, unsigned char *b, int n) {
    int got = 0;
    lseek(fd, at, 0);
    for (int r; got < n && (r = (int)read(fd, b + got, (unsigned)(n - got))) > 0;) got += r;
    return got;
}
static unsigned big(const unsigned char *p) { return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3]; }
/* A frame's two channels made one in the first (the synthesis then runs once); one channel alone brought to the level the
 * ear was taught one at. */
static void one_channel(mad_frame *f, unsigned slots) {
    int *l = (int *)&f->sbsample[0][0][0];
    const int *r = (const int *)&f->sbsample[1][0][0];
    for (unsigned i = 0; i < slots * 32; ++i) l[i] = f->mode ? (l[i] >> 1) + (r[i] >> 1) : (l[i] >> 8) * 181;
}
static int hear_mp3(int fd) {
    static mad_stream st;
    static char context[CONTEXT] EDGE;
    mad_synth *synth = (mad_synth *)(void *)context;
    mad_frame *f = (mad_frame *)(void *)(context + 0x344c); /* as the player lays them out */
    long end = lseek(fd, 0, 2), start = 0;
    while (read_at(fd, start, file, 10) == 10 && file[0] == 'I' && file[1] == 'D' && file[2] == '3')
        start += 10 + ((file[6] & 127) << 21 | (file[7] & 127) << 14 | (file[8] & 127) << 7 | (file[9] & 127)) + (file[5] & 16 ? 10 : 0);

    /* the first frame: the rate, and Xing's count of frames, bytes and table of places */
    int n = read_at(fd, start, file, 65536), tries = 0, good = 0;
    if (n < 400) return EAR_LENGTH;
    memset(context, 0, sizeof context);
    mad_stream_init(&st), mad_frame_init(f);
    mad_stream_buffer(&st, file, (unsigned)n);
    while (!(good = !mad_frame_decode(f, &st)) && (st.error & 0xff00) && ++tries < 50) {}
    int rate = (int)f->samplerate, lsf = f->flags & MAD_LSF, has_table = 0;
    unsigned bitrate = f->bitrate;
    double sec = 0, bytes = (double)(end - start);
    unsigned char table[100];
    memset(table, 0, sizeof table);
    if (rate && st.this_frame && st.this_frame + 256 < file + n) {
        const unsigned char *head = st.this_frame, *x = head + 4 + (lsf ? (f->mode ? 17 : 9) : f->mode ? 32 : 17);
        if (!memcmp(x, "Xing", 4) || !memcmp(x, "Info", 4)) {
            unsigned has = big(x + 4);
            x += 8;
            if (has & 1) sec = (double)big(x) * (lsf ? 576 : 1152) / rate, x += 4;
            if (has & 2) {
                if (big(x) > 1000 && big(x) < bytes) bytes = big(x);
                x += 4;
            }
            if (has & 4) memcpy(table, x, sizeof table), has_table = 1;
        }
        start += (long)(head - file);
    }
    mad_frame_finish(f), mad_stream_finish(&st);
    if (!rate || rate > 48000 || !bitrate || (!good && tries >= 50)) return EAR_LENGTH;
    if (sec <= 0) sec = bytes * 8 / bitrate;
    if (sec < 4) return EAR_NOTHING;
    filter_for(rate);

    unsigned need = spot_needs(rate);
    int some = 0;
    for (int s = 0; s < SPOTS; ++s) {
        double part = spot_at(sec, s) / sec;
        if (has_table) {
            double q = part * 100;
            int i = q > 99 ? 99 : (int)q;
            double lo = table[i], hi = i < 99 ? table[i + 1] : 256;
            part = (lo + (hi - lo) * (q - i)) / 256;
        }
        int want = (int)(bytes / sec * 6) + 6000, bad = 0, settle = 2; /* a seek's first frames lean on what it skipped */
        unsigned got = 0;
        want = want < 64000 ? 64000 : want > (int)sizeof file - 8 ? (int)sizeof file - 8 : want;
        n = read_at(fd, start + (long)(bytes * part), file, want);
        memset(file + n, 0, 8);
        memset(context, 0, sizeof context);
        mad_stream_init(&st), mad_frame_init(f);
        mad_stream_buffer(&st, file, (unsigned)n + 8);
        while (got < need) {
            if (mad_frame_decode(f, &st)) {
                if (!(st.error & 0xff00) || ++bad > BAD_MAX) break;
                continue;
            }
            unsigned slots = f->layer == 1 ? 12 : f->layer == 3 && (f->flags & MAD_LSF) ? 18 : 36;
            if ((int)f->samplerate != rate) continue; /* not a frame of this song */
            one_channel(f, slots);
            mp3_msa_synth(synth, f, 1, slots);
            if (settle) {
                --settle;
                continue;
            }
            for (unsigned i = 0; i < slots * 32; ++i) own[got + i] = mp3_to16(synth->samples[0][i]);
            got += slots * 32;
        }
        mad_frame_finish(f), mad_stream_finish(&st);
        if (got + 64 < need) continue;
        some = 1;
        hear_spot(own);
    }
    return some ? EAR_HEARD : EAR_LENGTH;
}

/* ---- any other file, through stock's ffmpeg ---- */

static int read_whole(int fd, void *b, unsigned n) {
    unsigned got = 0;
    for (int r; got < n && (r = (int)read(fd, (char *)b + got, n - got)) > 0;) got += (unsigned)r;
    return got == n;
}
#define PART(i) "-threads", "1", "-ss", at[i], "-t", "3.05", "-i", path
static int hear_other(const char *path, int sec) {
    char at[SPOTS][16];
    int ends[2], status = 0;
    if (sec < 4) return EAR_NOTHING;
    for (int i = 0; i < SPOTS; ++i) {
        int ms = (int)(spot_at(sec, i) * 1000);
        snprintf(at[i], sizeof at[i], "%d.%03d", ms / 1000, ms % 1000);
    }
    if (pipe(ends)) return EAR_NOTHING;
    int pid = fork();
    if (!pid) {
        prctl(1, 9); /* PR_SET_PDEATHSIG, SIGKILL: a stopped analysis leaves no ffmpeg */
        dup2(ends[1], 1), close(ends[0]), close(ends[1]);
        execl("/usr/bin/ffmpeg", "ffmpeg", "-nostdin", "-v", "quiet", PART(0), PART(1), PART(2), PART(3), PART(4), PART(5), PART(6),
              PART(7), PART(8), PART(9), "-filter_complex_threads", "1", "-filter_complex",
              "[0:a:0][1:a:0][2:a:0][3:a:0][4:a:0][5:a:0][6:a:0][7:a:0][8:a:0][9:a:0]concat=n=10:v=0:a=1[o]", "-map", "[o]",
              "-c:a", "pcm_s16le", "-f", "wav", "-", (char *)0);
        _exit(127);
    }
    close(ends[1]);
    /* WAV's header: the chunks up to "data" */
    unsigned char h[40];
    int rate = 0, channels = 0, ok = pid > 0 && read_whole(ends[0], h, 12) && !memcmp(h, "RIFF", 4);
    while (ok && (ok = read_whole(ends[0], h, 8)) && memcmp(h, "data", 4)) {
        unsigned n = h[4] | (unsigned)h[5] << 8 | (unsigned)h[6] << 16 | (unsigned)h[7] << 24;
        if (!memcmp(h, "fmt ", 4) && n >= 16 && n <= sizeof h) {
            if (!(ok = read_whole(ends[0], h, n))) break;
            channels = h[2], rate = (int)(h[4] | (unsigned)h[5] << 8 | (unsigned)h[6] << 16);
        } else
            for (; ok && n; --n) ok = read_whole(ends[0], h, 1);
    }
    ok = ok && rate >= 8000 && rate <= 768000 && channels >= 1 && channels <= 16;
    if (ok) {
        unsigned each = (unsigned)(3.05 * rate + 0.5);
        short *x = memalign(16, (each + 2 * TAPS) * sizeof *x), *in = calloc(4096, (unsigned)channels * sizeof *in);
        for (int s = 0; x && in && s < SPOTS; ++s) {
            unsigned got = 0;
            while (got < each) {
                unsigned k = each - got < 4096 ? each - got : 4096;
                if (!read_whole(ends[0], in, k * (unsigned)channels * 2)) break;
                for (unsigned i = 0; i < k; ++i) {
                    int sum = 0;
                    for (int c = 0; c < channels; ++c) sum += in[i * (unsigned)channels + (unsigned)c];
                    x[got + i] = (short)(channels == 1 ? sum * 181 / 256 : sum / channels);
                }
                got += k;
            }
            if (got < each) break;
            memset(x + got, 0, 2 * TAPS * sizeof *x);
            filter_for(halve(x, got, rate));
            hear_spot(x);
        }
        free(x), free(in);
    }
    close(ends[0]); /* an ffmpeg with more to say ends here */
    if (pid > 0) waitpid(pid, &status, 0);
    return spots ? EAR_HEARD : EAR_NOTHING;
}

/* ---- the description ---- */

/* The song's tempo, from how its onsets repeat (ear_beat, steps of 16 ms, every spot added up): 50 to 210 beats a minute,
 * leaning to 120, as log2(bpm / 120) * 64. */
static signed char tempo(void) {
    const double fps = 62.5;
    const float *b = ear_beat;
    double best = -1e9, bpm = 0, first = b[0] > 0 ? (double)b[0] : 1;
    for (int lag = 17; lag < 76; ++lag) {
        double lean = log2(60 * fps / lag / 120), v = (double)b[lag] / first * exp(-0.5 * lean * lean / 0.81);
        if (v <= best || b[lag] < b[lag - 1] || b[lag] < b[lag + 1]) continue;
        double d = (double)(b[lag - 1] - 2 * b[lag] + b[lag + 1]);
        best = v, bpm = 60 * fps / (lag + (d != 0 ? 0.5 * (double)(b[lag - 1] - b[lag + 1]) / d : 0));
    }
    double q = bpm > 0 ? log2(bpm / 120) * 64 : 0;
    return (signed char)(q < -127 ? -127 : q > 127 ? 127 : q < 0 ? q - 0.5 : q + 0.5);
}
/* The spots' mean and spread through the two taught tables (data's last four arrays) into the song's two sets. */
static void describe(ear_t *e) {
    static float all[1008];
    const int *at = (const int *)(const void *)data;
    for (int k = 0; k < 808; ++k) {
        float m = 0, q = 0;
        for (unsigned s = 0; s < spots; ++s) m += heard[s][k];
        m /= (float)spots;
        for (unsigned s = 0; s < spots; ++s) q += (heard[s][k] - m) * (heard[s][k] - m);
        all[k] = m;
        if (k < 200) all[808 + k] = __builtin_sqrtf(q / (float)spots);
    }
    for (int t = 0; t < 2; ++t) {
        const short *w = (const short *)(const void *)(data + at[20 + 2 * t]);
        const float *scale = (const float *)(const void *)(data + at[21 + 2 * t]), *less = scale + EAR_SIDE;
        float z[EAR_SIDE] = { 0 }, n = 1e-12f;
        for (int i = 0; i < (t ? 1008 : 200); ++i, w += EAR_SIDE)
            for (int k = 0; k < EAR_SIDE; ++k) z[k] += all[i] * (float)w[k];
        for (int k = 0; k < EAR_SIDE; ++k) z[k] = z[k] * scale[k] - less[k], n += z[k] * z[k];
        for (int k = 0; k < EAR_SIDE; ++k) {
            float q = z[k] * EAR_FULL / __builtin_sqrtf(n);
            e->v[t * EAR_SIDE + k] = (signed char)(q < -127 ? -127 : q > 127 ? 127 : q < 0 ? q - 0.5f : q + 0.5f);
        }
    }
    e->tempo = tempo();
}
static void hear_song(const char *path, int sec) {
    memset(&answer, 0, sizeof answer), memset(ear_beat, 0, sizeof ear_beat);
    spots = 0;
    if (sec > 0) {
        answer.state = hear_other(path, sec);
    } else {
        const char *dot = path;
        for (const char *p = path; *p; ++p)
            if (*p == '.') dot = p;
        int fd = strcasecmp(dot, ".mp3") ? -1 : open(path, 0);
        answer.state = fd < 0 ? EAR_LENGTH : hear_mp3(fd);
        if (fd >= 0) close(fd);
    }
    if (answer.state == EAR_HEARD && !spots) answer.state = EAR_NOTHING;
    if (answer.state == EAR_HEARD)
        describe(&answer.ear);
    else
        answer.ear.v[0] = EAR_NONE;
}

/* ---- each song's own neighbourhood ---- */

enum { REFS = 512, NEAR = 12, USUAL = 64 };
static int dot(const signed char *a, const signed char *b) { /* both on a vector's edge */
    const v16i8 *x = (const v16i8 *)(const void *)a, *y = (const v16i8 *)(const void *)b;
    v4i32 s = { 0 };
    for (int i = 0; i < EAR_SIDE / 16; ++i) {
        v8i16 p = __msa_dotp_s_h(x[i], y[i]);
        s += __msa_hadd_s_w(p, p);
    }
    return s[0] + s[1] + s[2] + s[3];
}
static char *whole(const char *name, long *size) {
    int fd = open(name, 0);
    char *b = 0;
    *size = fd < 0 ? 0 : lseek(fd, 0, 2);
    if (*size > 0 && (b = memalign(16, (unsigned)*size + 1))) {
        lseek(fd, 0, 0);
        if (!read_whole(fd, b, (unsigned)*size)) {
            free(b);
            b = 0;
        } else
            b[*size] = 0;
    }
    if (fd >= 0) close(fd);
    return b;
}
static int neighbours(const char *name) {
    static signed char ref[2][REFS][EAR_SIDE] EDGE, me[EAR_SIDE] EDGE;
    static unsigned of[REFS], usual[USUAL], gap[REFS];
    long size;
    char *blob = whole(name, &size), tmp[256];
    if (!blob || size < (long)sizeof(prof_head_t) || memcmp(blob, MIX_MAGIC, 8)) return 1;
    prof_head_t *head = (prof_head_t *)(void *)blob;
    prof_t *p = (prof_t *)(void *)(head + 1);
    unsigned n = ((unsigned)size - sizeof *head) / sizeof *p, real = 0, refs = 0, seen = 0, k = 0;
    for (unsigned i = 0; i < n; ++i) real += p[i].ear.v[0] != EAR_NONE;
    if (real < 20) return 0;
    /* the reference songs: REFS of them spread over the file, which is in no order of its own (keys are hashes) */
    for (unsigned i = 0; i < n && refs < REFS; ++i)
        if (p[i].ear.v[0] != EAR_NONE && seen++ * REFS >= refs * real) {
            for (int t = 0; t < 2; ++t) memcpy(ref[t][refs], p[i].ear.v + t * EAR_SIDE, EAR_SIDE);
            of[refs++] = i;
        }
    int few = (int)(refs * NEAR / REFS < 3 ? 3 : refs * NEAR / REFS);
    for (unsigned i = 0; i < n; ++i) {
        if (p[i].ear.v[0] == EAR_NONE) continue;
        for (int t = 0; t < 2; ++t) {
            int top[NEAR], have = 0, sum = 0; /* the nearest: the greatest products, in order */
            memcpy(me, p[i].ear.v + t * EAR_SIDE, EAR_SIDE);
            for (unsigned r = 0; r < refs; ++r) {
                int d = dot(me, ref[t][r]), at;
                if ((have == few && d <= top[have - 1]) || of[r] == i) continue;
                for (at = have < few ? have++ : have - 1; at > 0 && top[at - 1] < d; --at) top[at] = top[at - 1];
                top[at] = d;
            }
            for (int j = 0; j < have; ++j) sum += EAR_FULL * EAR_FULL - top[j];
            float d = 2.0f * (float)sum / ((float)have * EAR_FULL * EAR_FULL); /* copies of one song are no neighbourhood */
            p[i].ear.near[t] = (short)(256 / __builtin_sqrtf(d < 0.07f ? 0.07f : d) + 0.5f);
        }
    }
    /* the library's usual gap: for USUAL of the reference songs the gap a tenth of them are within, their middle one */
    for (unsigned a = 0, step = refs > USUAL ? refs / USUAL : 1; a < refs && k < USUAL; a += step, ++k) {
        unsigned m = 0, g, at;
        for (unsigned b = 0; b < refs; ++b) {
            if (a == b) continue;
            g = ear_gap(&p[of[a]].ear, &p[of[b]].ear);
            for (at = m++; at && gap[at - 1] > g; --at) gap[at] = gap[at - 1];
            gap[at] = g;
        }
        g = gap[m / 10];
        for (at = k; at && usual[at - 1] > g; --at) usual[at] = usual[at - 1];
        usual[at] = g;
    }
    head->usual = (float)usual[k / 2];
    snprintf(tmp, sizeof tmp, "%s.tmp", name);
    int fd = open(tmp, 0x301, 0644); /* O_WRONLY | O_CREAT | O_TRUNC */
    int ok = fd >= 0 && (long)write(fd, blob, (unsigned)size) == size && !fsync(fd);
    if (fd >= 0) close(fd);
    return !ok || rename(tmp, name) != 0;
}

int main(int argc, char **argv) {
    long size, data_size;
    if (argc != 3) _exit(1);
    if (!strcmp(argv[1], "-n")) _exit(neighbours(argv[2]));
    char *list = whole(argv[1], &size), *p = list;
    int out = open(argv[2], 0x301, 0644);
    data = whole(EAR_DATA, &data_size);
    if (!list || !data || out < 0 || !mp3_msa_start()) _exit(2);
    while (p < list + size) {
        int sec = atoi(p);
        p += strlen(p) + 1;
        if (p >= list + size) break;
        hear_song(p, sec);
        p += strlen(p) + 1;
        if ((int)write(out, &answer, sizeof answer) != (int)sizeof answer) _exit(3);
    }
    _exit(0);
}
