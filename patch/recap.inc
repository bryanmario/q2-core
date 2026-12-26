/* Recap (Q2 Core 1.6.0): a time's listening told in screens.
 * Part of foryou.c: it reads the library and the history as For You does.
 *
 * Recap's page lists the times to recap: the last 7 days, 30 days, 3 months, this year, and the
 * saved screens. A pick works the numbers out once, from the history's plays in that time, and
 * opens ten screens and an end, drawn by hand over the top song's cover blurred and dimmed as the
 * lock screen's: Centre starts them, the wheel or Centre moves through them, Return leaves. While they show, each is
 * drawn again off screen and saved as a picture in the card's Recap folder (a JPEG through
 * ffmpeg; the BMP stays if ffmpeg can't). Every time is local (clock.c). Minutes are the counted
 * plays' songs' lengths, 3.5 minutes for a song never measured. */

int duration_seconds(void *song);                                       /* durations.c */
long clock_back(long long wall);                                        /* clock.c */
int era_sql(const char *sql, int (*row)(void *, int, char **, char **), void *ctx);
int song_thumb(const char *path, char *url, int ask);                   /* song_thumb.c */
char *art_path(char *out, unsigned key, const char *suffix);
unsigned album_key(void *r);
long file_size(const char *path);
void photos_open(const char *root);
int card_mounted(void);
int card_room(const char *dir, unsigned mb, unsigned pct);
void child_oom_first(void);
int center_press(unsigned *timer, unsigned *at, int (*single)(const void *), int scrubbing);
void fill_box(void *canvas, rect_t *r, unsigned color, unsigned radius);
int ringnav_playlist_create(void *list, const char *name);              /* playlists.c */
int fork(void), execl(const char *, const char *, ...), waitpid(int, int *, int);

#define WR_SCREENS 11 /* ten and the end */
#define WR_END (WR_SCREENS - 1)
#define WR_GENRES 6
#define WR_ALBUMS 7
#define WR_RANKS 5 /* a ranked screen's entries */
#define WR_TOP 25
#define WR_GW 47
#define WR_GH 40
#define WR_COVER_PX 495
#define WR_DIM 132 /* of 256 */
#define WR_PASSES 5 /* the cover's own shapes gone, its colours left */
#define WR_BMP "/tmp/q2-recap.bmp"
#define WR_SOFT 0xffe1e6eeu
#define WR_WHITE 0xffffffffu
#define WR_X0 28
#define WR_X1 347

typedef struct {
    unsigned hash, count, row, first;
} wtally_t;

static struct {
    void *page, *view, *menu;
    int kind; /* 0 week, 1 month, 2 three months, 3 the year */
    unsigned from, to;
    char top_label[20], title[28], under[28], end[32], mine[20], before[28], dir[96];
    unsigned plays, minutes, prev_minutes;
    int have_prev;
    unsigned bars[31], nbars, best;
    char bar_letters[31], best_text[48];
    unsigned top[WR_TOP], top_plays[WR_TOP], ntop;
    char song_day[12];
    struct {
        char name[FAV_NAME];
        unsigned plays, row;
    } artist[5];
    unsigned nartist;
    unsigned part[4];
    int persona; /* 0 to 3 the part, 4 none ahead */
    char genre[WR_RANKS][32];
    unsigned genre_plays[WR_RANKS], ngenre;
    unsigned album[WR_RANKS], album_plays[WR_RANKS], nalbum;
    int knows_new; /* the history starts before the time recapped */
    unsigned new_artists, new_songs, songs, artists, streak;
    char streak_month[12];
    unsigned new_row; /* the most played song first heard in this time */
    int has_new_row;
    int screen, sel;
    float lit; /* the end's lit block: px under the first button's place, on its way to sel's */
    unsigned glide, glide_at; /* its timer, that one's last run */
    void *blur;
    /* each screen's own cover behind it: its grid, made the first time the
     * screen is drawn; the blur is painted from the grid of the screen last drawn */
    void *grid[WR_SCREENS], *blur_grid;
    unsigned grid_row[WR_SCREENS];
    char grid_tried[WR_SCREENS];
    unsigned press, press_at;
    /* saving */
    int save_at, save_pid, saved, save_failed;
    unsigned save_timer;
} wr __attribute__((section(".scratch")));

static const char *const wr_months[] = { "January", "February", "March",     "April",   "May",      "June",
                                         "July",    "August",   "September", "October", "November", "December" };
static const char *const wr_days[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };

static const int *wr_tm(unsigned when, int *buf) {
    long t = clock_back(when);
    return localtime_r(&t, buf);
}
static void wr_count(char *out, unsigned size, unsigned n) {
    if (n >= 1000000)
        tk_snprintf(out, size, "%u,%03u,%03u", n / 1000000, n / 1000 % 1000, n % 1000);
    else if (n >= 1000)
        tk_snprintf(out, size, "%u,%03u", n / 1000, n % 1000);
    else
        tk_snprintf(out, size, "%u", n);
}
static unsigned wr_seconds(unsigned row) {
    int s = duration_seconds(deque_at(fy.all, row));
    return s > 0 && s < 7200 ? (unsigned)s : 210;
}
static int by_tally(const void *a, const void *b) {
    unsigned x = ((const wtally_t *)a)->count, y = ((const wtally_t *)b)->count;
    return (x < y) - (x > y);
}
/* count more for the hash, its row the most played; first is its earliest play ever */
static void wr_tally(wtally_t *t, unsigned *m, unsigned cap, unsigned hash, unsigned count, unsigned row,
                     unsigned best, unsigned first) {
    unsigned k = 0;
    while (k < *m && t[k].hash != hash) ++k;
    if (k == *m) {
        if (*m >= cap) return;
        t[k].hash = hash, t[k].count = 0, t[k].row = row, t[k].first = first;
        ++*m;
    }
    t[k].count += count;
    if (best) t[k].row = row;
    if (first < t[k].first) t[k].first = first;
}

/* ---- genres: the library's style column, by the song's path ---- */
static struct {
    const unsigned *v;
    unsigned hash[48], count[48], n;
    char name[48][32];
} *wr_g;
static int wr_genre_row(void *ctx, int n, char **v, char **c) {
    (void)ctx, (void)c;
    if (n < 2 || !v[0] || !v[1] || !*v[1] || !wr_g) return 0;
    int i = find_key(fnv(FNV_SEED, (const unsigned char *)v[0]));
    if (i < 0 || !wr_g->v[i]) return 0;
    unsigned h = fnv(FNV_SEED, (const unsigned char *)v[1]), k = 0;
    while (k < wr_g->n && wr_g->hash[k] != h) ++k;
    if (k == wr_g->n) {
        if (k == 48) return 0;
        wr_g->hash[k] = h, wr_g->count[k] = 0;
        tk_snprintf(wr_g->name[k], sizeof wr_g->name[k], "%s", v[1]);
        ++wr_g->n;
    }
    wr_g->count[k] += wr_g->v[i];
    return 0;
}

/* ---- the numbers ---- */
#define WR_LAST_YEAR_DAYS 14
static void wr_window(int kind) {
    int b[11];
    const int *tm = wr_tm(fy.now, b);
    static const unsigned days[] = { 7, 30, 91 };
    wr.kind = kind;
    wr.to = fy.now;
    int year = tm ? tm[5] + 1900 : 0, f[11], grace = WR_LAST_YEAR_DAYS;
#ifdef BT_FAKE /* the emulator-only build: a marker on the card shows the year just ended */
    if (!access(PEQ_ROOT "/mnt/mmc/.q2-newyear", 0)) grace = 366;
#endif
    if (kind == 3 && tm) {
        wr.from = fy.now - ((unsigned)tm[7] * DAY + (unsigned)tm[2] * 3600 + (unsigned)tm[1] * 60 + (unsigned)tm[0]);
        /* Q2 Core 1.6.3: the year is the calendar's, January 1 to today; the
         * year just ended stays its first WR_LAST_YEAR_DAYS days of the new one, whole, so its
         * Recap is not gone on January 1. */
        if (tm[7] < grace) {
            --year;
            wr.to = wr.from - 1;
            wr.from -= (year % 4 == 0 && (year % 100 || year % 400 == 0) ? 366u : 365u) * DAY;
        }
    } else
        wr.from = fy.now - days[kind < 3 ? kind : 0] * DAY;
    const int *ft = wr_tm(wr.from, f);
    char a[16] = "", z[16] = "";
    if (ft) tk_snprintf(a, sizeof a, "%.3s %d", wr_months[ft[4]], ft[3]);
    if (tm) tk_snprintf(z, sizeof z, "%.3s %d", wr_months[tm[4]], tm[3]);
    static const char *const label[] = { "Last 7 Days", "Last 30 Days", "Last 3 Months", "Recap" },
                             *const under[] = { "Your Week in Music", "Your Month in Music", "Your 3 Months in Music",
                                                "Your Year in Music" },
                             *const what[] = { "Week", "Month", "3 Months" },
                             *const before[] = { "the week before", "the month before", "the 3 months before" };
    tk_snprintf(wr.top_label, sizeof wr.top_label, "%s", label[kind]);
    tk_snprintf(wr.under, sizeof wr.under, "%s", under[kind]);
    if (kind == 3) {
        tk_snprintf(wr.title, sizeof wr.title, "%d", year);
        tk_snprintf(wr.end, sizeof wr.end, "That Was Your %d", year);
        tk_snprintf(wr.mine, sizeof wr.mine, "Your %d", year);
        tk_snprintf(wr.before, sizeof wr.before, "%d", year - 1);
        tk_snprintf(wr.dir, sizeof wr.dir, PEQ_ROOT "/mnt/mmc/Recap/%d", year);
    } else {
        if (ft && tm && ft[4] == tm[4])
            tk_snprintf(wr.title, sizeof wr.title, "%s\xe2\x80\x93%d", a, tm[3]);
        else
            tk_snprintf(wr.title, sizeof wr.title, "%s \xe2\x80\x93 %s", a, z);
        tk_snprintf(wr.end, sizeof wr.end, "That Was Your %s", what[kind]);
        tk_snprintf(wr.mine, sizeof wr.mine, "Your %s", what[kind]);
        tk_snprintf(wr.before, sizeof wr.before, "%s", before[kind]);
        tk_snprintf(wr.dir, sizeof wr.dir, PEQ_ROOT "/mnt/mmc/Recap/%s to %s", what[kind], z);
    }
}
static void wr_compute(void) {
    unsigned n = fy.n, span = wr.to - wr.from;
    unsigned *v = calloc(n + 1, sizeof *v), *first = calloc(n + 1, sizeof *first);
    unsigned *idx = calloc(n + 1, sizeof *idx), m = 0;
    wtally_t *t = calloc(2 * 2048, sizeof *t), *ta = t ? t + 2048 : 0;
    unsigned secs = 0, prev = 0, day_tally[7] = { 0 }, run = 0, last_day = 0, best_run_month = 0;
    int b[11];
    wr.plays = wr.minutes = wr.prev_minutes = wr.ntop = wr.nartist = wr.ngenre = wr.nalbum = 0;
    wr.have_prev = 0, wr.streak = 0, wr.new_artists = wr.new_songs = wr.songs = wr.artists = 0;
    wr.has_new_row = 0;
    wr.song_day[0] = wr.streak_month[0] = wr.best_text[0] = 0;
    memset(wr.bars, 0, sizeof wr.bars), memset(wr.part, 0, sizeof wr.part);
    wr.nbars = wr.kind == 3 ? 12 : wr.kind == 2 ? 13 : wr.kind == 1 ? 30 : 7;
    wr.knows_new = fy.hn && fy.hist[0].when >= CLOCK_SET && fy.hist[0].when < wr.from;
    if (!v || !first || !idx || !t) goto done;
    for (unsigned j = 0; j < fy.hn; ++j) {
        unsigned when = fy.hist[j].when;
        int i = find_key(fy.hist[j].key);
        if (i < 0 || when < CLOCK_SET) continue;
        if (!first[i]) first[i] = when;
        unsigned s = wr_seconds((unsigned)i);
        if (when < wr.from) {
            if (when + span >= wr.from) prev += s, wr.have_prev = 1;
            continue;
        }
        if (when > wr.to) continue;
        ++v[i], ++wr.plays, secs += s;
        const int *tm = wr_tm(when, b);
        if (!tm) continue;
        int hour = tm[2];
        wr.part[hour >= 5 && hour < 12 ? 0 : hour >= 12 && hour < 17 ? 1 : hour >= 17 && hour < 21 ? 2 : 3] += 1;
        unsigned bar = wr.kind == 3 ? (unsigned)tm[4] : (when - wr.from) / (wr.kind == 2 ? 7 * DAY : DAY);
        if (bar >= wr.nbars) bar = wr.nbars - 1;
        wr.bars[bar] += s;
        unsigned day = (unsigned)((long)clock_back(when) + tm[9]) / DAY; /* the local day's number */
        run = day == last_day ? run : day == last_day + 1 ? run + 1 : 1;
        last_day = day;
        if (run > wr.streak) wr.streak = run, best_run_month = (unsigned)tm[4];
    }
    wr.minutes = secs / 60, wr.prev_minutes = prev / 60;
    tk_snprintf(wr.streak_month, sizeof wr.streak_month, "%s", wr_months[best_run_month % 12]);
    /* the bars' names and the biggest */
    wr.best = 0;
    for (unsigned k = 1; k < wr.nbars; ++k)
        if (wr.bars[k] > wr.bars[wr.best]) wr.best = k;
    memset(wr.bar_letters, 0, sizeof wr.bar_letters);
    if (wr.kind == 3) {
        memcpy(wr.bar_letters, "JFMAMJJASOND", 12);
        tk_snprintf(wr.best_text, sizeof wr.best_text, "Your biggest month was %s", wr_months[wr.best]);
    } else {
        unsigned at = wr.from + wr.best * (wr.kind == 2 ? 7 * DAY : DAY);
        const int *tm = wr_tm(at, b);
        for (unsigned k = 0; wr.kind == 0 && k < 7; ++k) {
            int d[11];
            const int *dt = wr_tm(wr.from + k * DAY, d);
            wr.bar_letters[k] = dt ? wr_days[dt[6]][0] : ' ';
        }
        if (tm && wr.kind == 0)
            tk_snprintf(wr.best_text, sizeof wr.best_text, "Your biggest day was %s", wr_days[tm[6]]);
        else if (tm)
            tk_snprintf(wr.best_text, sizeof wr.best_text, wr.kind == 1 ? "Your biggest day was %.3s %d"
                                                                        : "Your biggest week began %.3s %d",
                        wr_months[tm[4]], tm[3]);
    }
    /* songs by plays */
    for (unsigned i = 0; i < n; ++i)
        if (v[i]) idx[m++] = i;
    wr.songs = m;
    sort_counts = v;
    if (m) qsort(idx, m, sizeof *idx, by_value);
    for (unsigned k = 0; k < m && wr.ntop < WR_TOP; ++k) wr.top[wr.ntop] = idx[k], wr.top_plays[wr.ntop++] = v[idx[k]];
    /* the top song's day of the week */
    for (unsigned j = 0; wr.ntop && j < fy.hn; ++j) {
        if (fy.hist[j].when < wr.from || fy.hist[j].when > wr.to || fy.hist[j].key != fy.s[wr.top[0]].key) continue;
        const int *tm = wr_tm(fy.hist[j].when, b);
        if (tm) ++day_tally[tm[6]];
    }
    unsigned top_day = 0;
    for (unsigned k = 1; k < 7; ++k)
        if (day_tally[k] > day_tally[top_day]) top_day = k;
    if (wr.ntop && day_tally[top_day]) tk_snprintf(wr.song_day, sizeof wr.song_day, "%ss", wr_days[top_day]);
    /* artists and albums; a song's first play ever is its artist's when it is the earliest */
    unsigned na = 0, nb = 0;
    for (unsigned k = 0; k < m; ++k) { /* most played first: a tally's row is its top song */
        unsigned i = idx[k];
        void *r = deque_at(fy.all, i);
        const char *a = artist_of(i), *al = P(r, REC_ALBUM);
        if (*a) wr_tally(t, &na, 2048, fnv(FNV_SEED, (const unsigned char *)a), v[i], i, 0, first[i]);
        if (al && *al) wr_tally(ta, &nb, 2048, album_key(r), v[i], i, 0, first[i]);
        wr.new_songs += first[i] >= wr.from;
        if (first[i] >= wr.from && !wr.has_new_row) wr.new_row = i, wr.has_new_row = 1;
    }
    /* an artist played before the time recapped is no new find: its other songs' first plays */
    for (unsigned i = 0; i < n; ++i) {
        const char *a = artist_of(i);
        if (v[i] || !first[i] || !*a) continue;
        unsigned h = fnv(FNV_SEED, (const unsigned char *)a);
        for (unsigned k = 0; k < na; ++k)
            if (t[k].hash == h && first[i] < t[k].first) t[k].first = first[i];
    }
    wr.artists = na;
    for (unsigned k = 0; k < na; ++k) wr.new_artists += t[k].first >= wr.from;
    qsort(t, na, sizeof *t, by_tally);
    qsort(ta, nb, sizeof *ta, by_tally);
    for (unsigned k = 0; k < na && k < 5; ++k) {
        tk_snprintf(wr.artist[k].name, FAV_NAME, "%s", artist_of(t[k].row));
        wr.artist[k].plays = t[k].count, wr.artist[k].row = t[k].row;
    }
    wr.nartist = na < 5 ? na : 5;
    for (unsigned k = 0; k < nb && k < WR_RANKS; ++k) wr.album[k] = ta[k].row, wr.album_plays[k] = ta[k].count;
    wr.nalbum = nb < WR_RANKS ? nb : WR_RANKS;
    /* when: a part of the day is ahead by 5 points of the plays, or none is */
    unsigned lead = 0, second = 0;
    for (unsigned k = 1; k < 4; ++k)
        if (wr.part[k] > wr.part[lead]) lead = k;
    for (unsigned k = 0; k < 4; ++k)
        if (k != lead && wr.part[k] > second) second = wr.part[k];
    wr.persona = wr.plays && (wr.part[lead] - second) * 100 >= 5 * wr.plays ? (int)lead : 4;
    /* genres */
    if ((wr_g = calloc(1, sizeof *wr_g))) {
        wr_g->v = v;
        era_sql("select fileurl,style from songtable where ifnull(style,'')<>'' and " MUSIC_WHERE, wr_genre_row, 0);
        for (unsigned g = 0; g < WR_RANKS; ++g) {
            unsigned bestk = 48;
            for (unsigned k = 0; k < wr_g->n; ++k)
                if (wr_g->count[k] && (bestk == 48 || wr_g->count[k] > wr_g->count[bestk])) bestk = k;
            if (bestk == 48) break;
            wr.genre_plays[wr.ngenre] = wr_g->count[bestk];
            tk_snprintf(wr.genre[wr.ngenre++], 32, "%s", wr_g->name[bestk]);
            wr_g->count[bestk] = 0;
        }
        free(wr_g), wr_g = 0;
    }
done:
    free(v), free(first), free(idx), free(t);
}

/* ---- pictures ---- */
/* A song's picture as a row's (upnext.c rc_image): its own, its album's, stock's, the vinyl. */
static void wr_cover_url(unsigned row, char *file, unsigned size) {
    void *t = deque_at(fy.all, row);
    char md5[48];
    const char *album = P(t, REC_ALBUM);
    tk_snprintf(file, size, "file://");
    if (song_thumb(P(t, REC_PATH), file, 1) > 0) return;
    tk_snprintf(file, size, "file://");
    if (album && *album && (art_path(file + 7, album_key(t), ""), file_size(file + 7) > 0)) return;
    if (album && *album) {
        toolsMd5String(album, md5, 16);
        md5[16] = 0;
        tk_snprintf(file, size, "file:///mnt/mmc/.sldp/%s0.jpg", md5);
        if (file_size(file + 7) > 0) return;
    }
    tk_snprintf(file, size, "default_album_small");
}
/* The cover behind a screen, as the lock screen's (lockscreen.c blur_cover): onto a grid of 8 px
 * cells, smoothed (wr_grid), then drawn back bilinearly and dimmed (wr_grid_paint). Each
 * screen has its own cover (wr_bg_row); none: that screen is dark gray. */
static void *wr_grid(const char *url) {
    static const unsigned char at[4][4] = BITMAP_RGBA_AT;
    unsigned bitmap[64];
    memset(bitmap, 0, sizeof bitmap);
    if (!wr.view || widget_load_image(wr.view, url, bitmap)) return 0;
    unsigned w = bitmap[0], h = bitmap[1], format = ((unsigned short *)bitmap)[7] - 1u;
    if (format >= 4 || w < 8 || h < 8) return 0;
    unsigned short (*g)[WR_GW][3] = calloc(2 * WR_GH, sizeof *g), (*t)[WR_GW][3] = g ? g + WR_GH : 0;
    const unsigned char *data = g ? bitmap_lock_buffer_for_read(bitmap) : 0;
    if (!data) {
        free(g);
        return 0;
    }
    const unsigned char *o = at[format];
    unsigned stride = bitmap_get_line_length(bitmap);
    for (int j = 0; j < WR_GH; ++j)
        for (int i = 0; i < WR_GW; ++i) {
            unsigned sum[3] = { 0, 0, 0 };
            for (int k = 0; k < 4; ++k) {
                int sx = i * 8 + 2 + (k & 1) * 4 + (WR_COVER_PX - 375) / 2,
                    sy = j * 8 + 2 + (k >> 1) * 4 + (WR_COVER_PX - 320) / 2;
                unsigned u = (unsigned)sx * w / WR_COVER_PX, q = (unsigned)sy * h / WR_COVER_PX;
                const unsigned char *p = data + (q < h ? q : h - 1) * stride + (u < w ? u : w - 1) * 4;
                sum[0] += p[o[0]], sum[1] += p[o[1]], sum[2] += p[o[2]];
            }
            for (int c = 0; c < 3; ++c) g[j][i][c] = (unsigned short)(sum[c] / 4);
        }
    bitmap_unlock_buffer(bitmap);
    for (int pass = 0; pass < WR_PASSES; ++pass) {
        for (int j = 0; j < WR_GH; ++j)
            for (int i = 0; i < WR_GW; ++i)
                for (int c = 0; c < 3; ++c) {
                    unsigned sum = 0, k = 0;
                    for (int y = j - 1; y <= j + 1; ++y)
                        for (int x = i - 1; x <= i + 1; ++x)
                            if (y >= 0 && y < WR_GH && x >= 0 && x < WR_GW) sum += g[y][x][c], ++k;
                    t[j][i][c] = (unsigned short)(sum / k);
                }
        memcpy(g, t, WR_GH * sizeof *g);
    }
    /* a light cover darker still, until white words read 10 to 1 on its brightest cell, as Now Playing's (neo.c) */
    unsigned dim = 256;
    for (int j = 0; j < WR_GH; ++j)
        for (int i = 0; i < WR_GW; ++i)
            for (; dim > 64; dim -= 4) {
                unsigned v[3];
                for (int c = 0; c < 3; ++c) v[c] = g[j][i][c] * dim * WR_DIM >> 8;
                if (neo_light_of(v) <= 3604) break;
            }
    for (int j = 0; dim < 256 && j < WR_GH; ++j)
        for (int i = 0; i < WR_GW; ++i)
            for (int c = 0; c < 3; ++c) g[j][i][c] = (unsigned short)(g[j][i][c] * dim >> 8);
    return g;
}
static void wr_grid_paint(void *grid) {
    unsigned short (*g)[WR_GW][3] = grid;
    if (wr.blur) bitmap_destroy(wr.blur), wr.blur = 0;
    void *blur = bitmap_create_ex(375, 320, 375 * 4, 1 /* RGBA8888 */);
    if (!blur) return;
    unsigned *d = (unsigned *)bitmap_lock_buffer_for_write(blur);
    unsigned line = d ? bitmap_get_line_length(blur) / 4 : 0;
    for (int y = 0; d && y < 320; ++y) {
        int gy = y * 256 / 8 - 128, j = gy < 0 ? 0 : gy >> 8, fry = gy < 0 ? 0 : gy & 255;
        int j1 = j + 1 < WR_GH ? j + 1 : WR_GH - 1;
        if (j >= WR_GH) j = WR_GH - 1;
        for (int x = 0; x < 375; ++x) {
            int gx = x * 256 / 8 - 128, i = gx < 0 ? 0 : gx >> 8, frx = gx < 0 ? 0 : gx & 255;
            int i1 = i + 1 < WR_GW ? i + 1 : WR_GW - 1;
            if (i >= WR_GW) i = WR_GW - 1;
            unsigned px = 0xff000000u;
            for (int c = 0; c < 3; ++c) {
                int top = g[j][i][c] * (256 - frx) + g[j][i1][c] * frx,
                    bottom = g[j1][i][c] * (256 - frx) + g[j1][i1][c] * frx;
                unsigned q = (unsigned)(((top * (256 - fry) + bottom * fry) >> 16) * WR_DIM) >> 8;
                px |= (q > 255 ? 255 : q) << (8 * c);
            }
            d[(unsigned)y * line + (unsigned)x] = px;
        }
    }
    if (!d) {
        bitmap_destroy(blur);
        return;
    }
    bitmap_unlock_buffer(blur);
    *(unsigned short *)((char *)blur + 0xc) |= 1; /* BITMAP_FLAG_OPAQUE */
    wr.blur = blur;
}
/* Whose cover is behind each screen (a different one for each, as far as the songs
 * allow). A screen that shows a cover has that one behind it: Top Song, the summary and the end
 * the #1 song; Top Artists the #1 artist's top song; Top Albums the #1 album; New Finds the most
 * played new find. The others (the start, Minutes, Top Songs, When You Listen, Top Genres) take the next
 * most played songs whose albums no other screen has yet, so the backgrounds change as you go. */
static unsigned wr_album_of(unsigned row) {
    void *r = deque_at(fy.all, row);
    const char *al = P(r, REC_ALBUM);
    return al && *al ? album_key(r) : 0x80000000u ^ row;
}
static void wr_bg_plan(unsigned rows[WR_SCREENS]) {
    static const int free_screens[] = { 0, 1, 3, 5, WR_GENRES, 8 };
    unsigned used[WR_SCREENS], nused = 0, next = 1;
    int set[WR_SCREENS] = { 0 };
    rows[2] = rows[9] = rows[WR_END] = wr.top[0], set[2] = set[9] = set[WR_END] = 1;
    rows[4] = wr.nartist ? wr.artist[0].row : wr.top[0], set[4] = 1;
    rows[WR_ALBUMS] = wr.nalbum ? wr.album[0] : wr.top[0], set[WR_ALBUMS] = 1;
    if (wr.has_new_row) rows[8] = wr.new_row, set[8] = 1;
    for (int k = 0; k < WR_SCREENS; ++k)
        if (set[k]) used[nused++] = wr_album_of(rows[k]);
    for (unsigned f = 0; f < sizeof free_screens / sizeof *free_screens; ++f) {
        int k = free_screens[f];
        if (set[k]) continue;
        rows[k] = wr.top[0];
        for (; next < wr.ntop; ++next) {
            unsigned key = wr_album_of(wr.top[next]), seen = 0;
            for (unsigned u = 0; u < nused; ++u) seen |= used[u] == key;
            if (!seen) {
                rows[k] = wr.top[next++], used[nused++] = key;
                break;
            }
        }
    }
}
static unsigned wr_bg_row(int k) {
    unsigned rows[WR_SCREENS];
    wr_bg_plan(rows);
    return rows[k];
}
/* Screen k's grid, made the first time it is asked for; screens with the same song share one. */
static void *wr_bg(int k) {
    if (k < 0 || k >= WR_SCREENS || !wr.ntop) return 0;
    if (!wr.grid_tried[k]) {
        unsigned row = wr_bg_row(k);
        wr.grid_tried[k] = 1, wr.grid_row[k] = row, wr.grid[k] = 0;
        for (int j = 0; j < WR_SCREENS; ++j)
            if (j != k && wr.grid_tried[j] && wr.grid_row[j] == row) {
                wr.grid[k] = wr.grid[j];
                return wr.grid[k];
            }
        char url[600];
        wr_cover_url(row, url, sizeof url);
        wr.grid[k] = wr_grid(url);
    }
    return wr.grid[k];
}
static void wr_bg_free(void) {
    for (int k = 0; k < WR_SCREENS; ++k) {
        if (wr.grid[k]) {
            void *g = wr.grid[k];
            for (int j = k; j < WR_SCREENS; ++j)
                if (wr.grid[j] == g) wr.grid[j] = 0;
            free(g);
        }
        wr.grid_tried[k] = 0;
    }
    wr.blur_grid = 0;
    if (wr.blur) bitmap_destroy(wr.blur), wr.blur = 0;
}

/* ---- drawing: y is the screen's, its bar counted (WR_Y takes the bar off) ---- */
static int wr_top; /* the view's top on the screen */
#define WR_Y(y) ((y) - wr_top)
/* s about the middle row y, in w from x (or centred, x 0 and w 375 less a margin); its width */
static int wr_text(void *c, const char *s, int x, int y, int w, int px, unsigned color, int align, int plain) {
    int h = px * 5 / 4 + 4;
    return neo_line(c, s, x, WR_Y(y) - h / 2, w, h, px, plain ? PLAIN : SEMI, color, align);
}
static void wr_mid(void *c, const char *s, int y, int px, unsigned color, int plain) {
    wr_text(c, s, 14, y, 347, px, color, WORDS_CENTRE, plain);
}
static int wr_wide(void *c, const char *s, int px, int plain) { return neo_line(c, s, 0, 0, 2000, 40, px, plain, 0, WORDS_LEFT); }
static void wr_box(void *c, int x, int y, int w, int h, unsigned color, unsigned radius) {
    rect_t r = { x, WR_Y(y), w, h };
    fill_box(c, &r, color, radius);
}
static void wr_glass(void *c, int x0, int y0, int x1, int y1, int radius) {
    neo_box(c, x0, WR_Y(y0), x1 - x0, y1 - y0, radius, NB_GLASS);
}
static void wr_line(void *c, int x, int y, int w) { wr_box(c, x, y, w, 1, 0x3cffffffu, 0); }
static void wr_label(void *c, const char *s, int y) { wr_mid(c, s, y, 17, WR_SOFT, 0); }
static void wr_sub(void *c, const char *s, int y) { wr_mid(c, s, y, 17, WR_SOFT, 1); }
static void wr_pill(void *c, const char *s, int y) {
    int half = wr_wide(c, s, 17, SEMI) / 2 + 24; /* as wide as its words need, 220 at least */
    if (half < 110) half = 110;
    if (half > 170) half = 170;
    wr_glass(c, 187 - half, y, 187 + half, y + 40, 20);
    wr_mid(c, s, y + 20, 17, WR_WHITE, 0);
}
static void wr_cover(void *c, unsigned row, int x, int y, int side) {
    char url[600];
    unsigned bitmap[64];
    memset(bitmap, 0, sizeof bitmap);
    wr_cover_url(row, url, sizeof url);
    wr_box(c, x - 1, y - 1, side + 2, side + 2, 0x50000000u, 0);
    if (widget_load_image(wr.view, url, bitmap)) return;
    rect_t from = { 0, 0, (int)bitmap[0], (int)bitmap[1] }, to = { x, WR_Y(y), side, side };
    canvas_draw_image(c, bitmap, &from, &to);
}
static void wr_plays(char *out, unsigned size, unsigned n) {
    char num[16];
    wr_count(num, sizeof num, n);
    tk_snprintf(out, size, n == 1 ? "1 play" : "%s plays", num);
}
/* Row i of a panel of ranks from y0, rows h high, number n: the line over it, its number and its plays; the width its
 * name has from x. */
static int wr_rank(void *c, int i, int n, int y0, int h, unsigned plays, int x) {
    char s[24];
    int y = y0 + h * i + h / 2;
    if (i) wr_line(c, WR_X0 + 14, y0 + h * i, WR_X1 - WR_X0 - 28);
    tk_snprintf(s, sizeof s, "%d", n);
    wr_text(c, s, WR_X0 + 14, y, 14, 17, WR_SOFT, WORDS_LEFT, 0);
    wr_plays(s, sizeof s, plays);
    return WR_X1 - 24 - wr_text(c, s, WR_X1 - 124, y, 110, 17, WR_SOFT, WORDS_RIGHT, 1) - x;
}
/* Top Songs' and Top Albums' rows: a cover, two lines. */
static void wr_cover_rank(void *c, int i, unsigned row, const char *name, unsigned plays) {
    int y = 72 + 44 * i + 22, x = WR_X0 + 78, room = wr_rank(c, i, i + 1, 72, 44, plays, x);
    wr_cover(c, row, WR_X0 + 34, y - 17, 34);
    wr_text(c, name, x, y - 9, room, 17, WR_WHITE, WORDS_LEFT, 0);
    wr_text(c, artist_of(row), x, y + 10, room, 17, WR_SOFT, WORDS_LEFT, 1);
}
/* Top Artists' and Top Genres' from the second on, under the first's own place; n of them in all. */
static void wr_name_panel(void *c, int n) {
    if (n > 1) wr_glass(c, WR_X0, 148, WR_X1, 148 + 36 * (n - 1), 22);
}
static void wr_name_rank(void *c, int i, const char *name, unsigned plays) {
    int x = WR_X0 + 36, room = wr_rank(c, i - 1, i + 1, 148, 36, plays, x);
    wr_text(c, name, x, 148 + 36 * i - 18, room, 17, WR_WHITE, WORDS_LEFT, 0);
}
#define WR_START_Y 230 /* the start's line, 40 high */
static void wr_open_screen(void *c) {
    int px = 58;
    while (px > 24 && wr_wide(c, wr.title, px, SEMI) > 340) px -= 2;
    wr_label(c, wr.top_label, 84);
    wr_mid(c, wr.title, 132, px, WR_WHITE, 0);
    wr_mid(c, wr.under, 180, 21, WR_WHITE, 0);
    wr_pill(c, "Press Center to Start", WR_START_Y);
}
static void wr_time_screen(void *c) {
    char n[24], line[72];
    wr_label(c, "You Listened For", 58);
    wr_count(n, sizeof n, wr.minutes);
    wr_mid(c, n, 92, 48, WR_WHITE, 0);
    const char *unit = wr.minutes == 1 ? "minute" : "minutes";
    if (!wr.have_prev || !wr.prev_minutes)
        tk_snprintf(line, sizeof line, "%s \xc2\xb7 your first Recap", unit);
    else {
        unsigned a = wr.minutes, p = wr.prev_minutes, pct = (a > p ? a - p : p - a) * 100 / p;
        if (pct >= 1000) /* next to nothing before: no number worth saying */
            tk_snprintf(line, sizeof line, "%s \xc2\xb7 far more than %s", unit, wr.before);
        else if (pct <= 2)
            tk_snprintf(line, sizeof line, "%s \xc2\xb7 about the same as %s", unit, wr.before);
        else
            tk_snprintf(line, sizeof line, "%s \xc2\xb7 %s %u%% from %s", unit, a > p ? "up" : "down", pct, wr.before);
    }
    wr_sub(c, line, 128);
    unsigned most = wr.bars[wr.best] ? wr.bars[wr.best] : 1;
    int bw = wr.nbars <= 13 ? 16 : 6, base = 246;
    for (unsigned k = 0; k < wr.nbars; ++k) {
        int x = WR_X0 + (int)k * (WR_X1 - WR_X0 - bw) / (int)(wr.nbars - 1), h = (int)(wr.bars[k] * 94 / most);
        if (h < 3) h = 3;
        wr_box(c, x, base - h, bw, h, k == wr.best ? WR_WHITE : 0x6effffffu, bw >= 8 ? 3 : 0);
        if (wr.bar_letters[k]) {
            char one[2] = { wr.bar_letters[k], 0 };
            wr_text(c, one, x - 6, base + 13, bw + 12, 17, k == wr.best ? WR_WHITE : WR_SOFT, WORDS_CENTRE, 0);
        }
    }
    wr_mid(c, wr.best_text, 280, 17, WR_WHITE, 0);
}
static void wr_song_screen(void *c) {
    char name[512], line[64];
    wr_label(c, "Your Top Song", 58);
    if (!wr.ntop) return;
    void *r = deque_at(fy.all, wr.top[0]);
    wr_cover(c, wr.top[0], 187 - 54, 74, 108);
    wr_mid(c, track_name(name, sizeof name, r), 201, 21, WR_WHITE, 0);
    wr_sub(c, artist_of(wr.top[0]), 225);
    if (wr.song_day[0] && wr.top_plays[0] > 1)
        tk_snprintf(line, sizeof line, "%u plays \xc2\xb7 most on %s", wr.top_plays[0], wr.song_day);
    else
        tk_snprintf(line, sizeof line, wr.top_plays[0] == 1 ? "1 play" : "%u plays", wr.top_plays[0]);
    wr_pill(c, line, 246);
}
static void wr_songs_screen(void *c) {
    char name[512];
    int rows = (int)(wr.ntop < WR_RANKS ? wr.ntop : WR_RANKS);
    wr_label(c, "Your Top Songs", 58);
    if (rows) wr_glass(c, WR_X0, 72, WR_X1, 72 + 44 * rows, 22);
    for (int i = 0; i < rows; ++i)
        wr_cover_rank(c, i, wr.top[i], track_name(name, sizeof name, deque_at(fy.all, wr.top[i])), wr.top_plays[i]);
}
static void wr_artists_screen(void *c) {
    char n[40];
    wr_label(c, "Your Top Artists", 58);
    if (!wr.nartist) return;
    wr_cover(c, wr.artist[0].row, WR_X0, 76, 60);
    wr_text(c, wr.artist[0].name, WR_X0 + 74, 95, WR_X1 - WR_X0 - 74, 21, WR_WHITE, WORDS_LEFT, 0);
    wr_plays(n, sizeof n, wr.artist[0].plays);
    tk_snprintf(n + strlen(n), sizeof n - strlen(n), " \xc2\xb7 your #1");
    wr_text(c, n, WR_X0 + 74, 119, WR_X1 - WR_X0 - 74, 17, WR_SOFT, WORDS_LEFT, 1);
    wr_name_panel(c, (int)wr.nartist);
    for (int i = 1; i < (int)wr.nartist; ++i) wr_name_rank(c, i, wr.artist[i].name, wr.artist[i].plays);
}
static void wr_clock_screen(void *c) {
    static const char *const an[] = { "You\xe2\x80\x99re an", "You\xe2\x80\x99re a", "You\xe2\x80\x99re a",
                                      "You\xe2\x80\x99re a", "You\xe2\x80\x99re a" },
                             *const who[] = { "Early Bird", "Midday Hawk", "Sunset Dove", "Night Owl", "Free Bird" },
                             *const line[] = { "You listen most before noon.", "You listen most from noon to 5 PM.",
                                               "You listen most from 5 PM to 9 PM.", "You listen most after 9 PM.",
                                               "You listen about the same all day." },
                             *const part[] = { "Morning", "Afternoon", "Evening", "Night" };
    char n[8];
    unsigned all = wr.plays ? wr.plays : 1, most = 1;
    for (int k = 0; k < 4; ++k)
        if (wr.part[k] * 100 / all > most) most = wr.part[k] * 100 / all;
    wr_label(c, an[wr.persona], 58);
    wr_mid(c, who[wr.persona], 91, 36, WR_WHITE, 0);
    wr_sub(c, line[wr.persona], 124);
    for (int k = 0; k < 4; ++k) {
        int y = 168 + 34 * k, pct = (int)(wr.part[k] * 100 / all), on = k == wr.persona;
        int len = 156 * pct / (int)(most > 40 ? most : 40);
        wr_text(c, part[k], WR_X0 + 4, y, 100, 17, WR_WHITE, WORDS_LEFT, 0);
        wr_box(c, 134, y - 5, 156, 10, 0x2dffffffu, 5);
        if (len >= 10) wr_box(c, 134, y - 5, len, 10, on ? WR_WHITE : 0x78ffffffu, 5);
        tk_snprintf(n, sizeof n, "%d%%", pct);
        wr_text(c, n, WR_X1 - 54, y, 50, 17, on ? WR_WHITE : WR_SOFT, WORDS_RIGHT, !on);
    }
}
static void wr_genres_screen(void *c) {
    char n[40];
    int px = 36;
    wr_label(c, "Your Top Genres", 58);
    if (!wr.ngenre) return;
    while (px > 22 && wr_wide(c, wr.genre[0], px, SEMI) > 340) px -= 2;
    wr_mid(c, wr.genre[0], 91, px, WR_WHITE, 0);
    wr_plays(n, sizeof n, wr.genre_plays[0]);
    tk_snprintf(n + strlen(n), sizeof n - strlen(n), " \xc2\xb7 your #1");
    wr_sub(c, n, 124);
    wr_name_panel(c, (int)wr.ngenre);
    for (int i = 1; i < (int)wr.ngenre; ++i) wr_name_rank(c, i, wr.genre[i], wr.genre_plays[i]);
}
static void wr_albums_screen(void *c) {
    int rows = (int)wr.nalbum;
    wr_label(c, "Your Top Albums", 58);
    if (rows) wr_glass(c, WR_X0, 72, WR_X1, 72 + 44 * rows, 22);
    for (int i = 0; i < rows; ++i)
        wr_cover_rank(c, i, wr.album[i], P(deque_at(fy.all, wr.album[i]), REC_ALBUM), wr.album_plays[i]);
}
static void wr_new_screen(void *c) {
    char n[24], hero[48], line[72];
    if (wr.knows_new) {
        wr_label(c, "You Found", 58);
        tk_snprintf(hero, sizeof hero, wr.new_artists == 1 ? "1 New Artist" : "%u New Artists", wr.new_artists);
        wr_count(n, sizeof n, wr.new_songs);
        tk_snprintf(line, sizeof line, wr.new_songs == 1 ? "and 1 song you\xe2\x80\x99""d never played"
                                                           : "and %s songs you\xe2\x80\x99""d never played", n);
    } else {
        wr_label(c, "You Played", 58);
        wr_count(n, sizeof n, wr.songs);
        tk_snprintf(hero, sizeof hero, wr.songs == 1 ? "1 Song" : "%s Songs", n);
        tk_snprintf(line, sizeof line, wr.artists == 1 ? "by 1 artist" : "by %u artists", wr.artists);
    }
    wr_mid(c, hero, 91, 36, WR_WHITE, 0);
    wr_sub(c, line, 124);
    wr_line(c, 88, 159, 199);
    wr_label(c, "Your Longest Streak", 194);
    tk_snprintf(hero, sizeof hero, wr.streak == 1 ? "1 Day" : "%u Days", wr.streak);
    /* the bolt (19 x 28) and the days, centred as one */
    int w = wr_wide(c, hero, 36, SEMI), x = 187 - (19 + 8 + w) / 2;
    neo_icon(wr.view, c, "i_bolt_28", x, WR_Y(227) - 14, WR_WHITE);
    wr_text(c, hero, x + 19 + 8, 227, w + 4, 36, WR_WHITE, WORDS_LEFT, 0);
    if (wr.streak < 2)
        tk_snprintf(line, sizeof line, "Play music two days in a row to start.");
    else if (wr.kind == 0)
        tk_snprintf(line, sizeof line, "of music in a row");
    else
        tk_snprintf(line, sizeof line, "of music in a row, in %s", wr.streak_month);
    wr_sub(c, line, 260);
}
static void wr_summary_screen(void *c) {
    char n[24], name[512], line[64];
    int tx = WR_X0 + 94, tw = WR_X1 - tx;
    if (wr.ntop) wr_cover(c, wr.top[0], WR_X0, 48, 80);
    wr_text(c, wr.mine, tx, 56, tw, 17, WR_SOFT, WORDS_LEFT, 0);
    wr_count(n, sizeof n, wr.minutes);
    int w = wr_text(c, n, tx, 84, tw, 30, WR_WHITE, WORDS_LEFT, 0);
    wr_text(c, wr.minutes == 1 ? "minute" : "minutes", tx + w + 7, 88, tw - w - 7, 17, WR_SOFT, WORDS_LEFT, 1);
    if (wr.ngenre) {
        tk_snprintf(line, sizeof line, "Mostly %s", wr.genre[0]);
        wr_text(c, line, tx, 114, tw, 17, WR_SOFT, WORDS_LEFT, 1);
    }
    wr_glass(c, WR_X0, 138, WR_X1, 292, 22);
    int c1 = WR_X0 + 14, c2 = 194;
    wr_text(c, "Top Artists", c1, 156, 140, 17, WR_SOFT, WORDS_LEFT, 0);
    wr_text(c, "Top Songs", c2, 156, 140, 17, WR_SOFT, WORDS_LEFT, 0);
    for (int i = 0; i < 5; ++i) {
        int y = 180 + 23 * i;
        tk_snprintf(n, sizeof n, "%d", i + 1);
        if (i < (int)wr.nartist) {
            wr_text(c, n, c1, y, 12, 15, WR_SOFT, WORDS_LEFT, 1);
            wr_text(c, wr.artist[i].name, c1 + 17, y, c2 - 10 - (c1 + 17), 15, WR_WHITE, WORDS_LEFT, 0);
        }
        if (i < (int)wr.ntop) {
            wr_text(c, n, c2, y, 12, 15, WR_SOFT, WORDS_LEFT, 1);
            wr_text(c, track_name(name, sizeof name, deque_at(fy.all, wr.top[i])), c2 + 17, y, WR_X1 - 14 - (c2 + 17), 15,
                    WR_WHITE, WORDS_LEFT, 0);
        }
    }
}
#define WR_BTN_Y 117
#define WR_BTN_H 40
#define WR_BTN_STEP 45
/* The end's words: the songs it plays and saves are counted, fewer than 25 played are that many. */
static const char *wr_button(int i, char *out, unsigned size) {
    if (i > 1) return i == 2 ? "Watch Again" : "View Saved Stats";
    if (wr.ntop == 1) return i ? "Save Top Song as Playlist" : "Play Your Top Song";
    tk_snprintf(out, size, i ? "Save Top %u as Playlist" : "Play Your Top %u", wr.ntop);
    return out;
}
static void wr_end_screen(void *c) {
    char word[40];
    int lit = (int)(wr.lit + .5f);
    wr_mid(c, wr.end, 54, 21, WR_WHITE, 0);
    if (wr.saved && !wr.save_failed) { /* broken here, as every step of the block draws it */
        wr_sub(c, "All of your stats have been", 79);
        wr_sub(c, "saved to your SD card.", 100);
    } else
        wr_sub(c, wr.save_failed ? "Couldn't save your stats." : "Saving your stats to your SD card\xe2\x80\xa6", 89);
    for (int i = 0; i < 4; ++i)
        if (lit != WR_BTN_STEP * i) neo_box(c, WR_X0, WR_Y(WR_BTN_Y + WR_BTN_STEP * i), WR_X1 - WR_X0, WR_BTN_H, 12, NB_GLASS);
    neo_box(c, WR_X0, WR_Y(WR_BTN_Y + lit), WR_X1 - WR_X0, WR_BTN_H, 12, NB_WHITE);
    for (int i = 0; i < 4; ++i) { /* the words turn dark as far as the block is over them */
        int off = lit - WR_BTN_STEP * i, on = WR_BTN_STEP - (off < 0 ? -off : off);
        wr_text(c, wr_button(i, word, sizeof word), WR_X0 + 18, WR_BTN_Y + WR_BTN_STEP * i + WR_BTN_H / 2, WR_X1 - WR_X0 - 36, 19,
                0xff000000u | mix(0xffffff, 0x111214, on > 0 ? on : 0, WR_BTN_STEP), WORDS_LEFT, 0);
    }
}
/* The end's lit block goes from button to button as a list's (glide.c): 63% of the way in 60 ms, what it passes drawn
 * again, never more than a button behind. sel is the button at once, so Centre never waits for it. */
#define WR_TAU 60.0f
static void wr_lit_put(float y) {
    int a = (int)(y < wr.lit ? y : wr.lit), b = (int)(y < wr.lit ? wr.lit : y) + 1; /* a button's words either side fade too */
    rect_t r = { 0, WR_Y(WR_BTN_Y) + a - WR_BTN_STEP, 375, b - a + WR_BTN_H + 2 * WR_BTN_STEP };
    wr.lit = y;
    if (r.y < 0) r.h += r.y, r.y = 0;
    widget_invalidate_force(wr.view, &r);
}
static int wr_glide(const void *unused) {
    (void)unused;
    if (!wr.page || !wr.view) return (int)(wr.glide = 0);
    unsigned now = (unsigned)time_now_ms();
    float dt = (float)(now - wr.glide_at), to = (float)(WR_BTN_STEP * wr.sel), left = to - wr.lit;
    int there = wr.screen != WR_END || !g_backlight_status || dt > 200 || (left < .5f && left > -.5f);
    wr.glide_at = now;
    wr_lit_put(there ? to : wr.lit + left * dt / (dt + WR_TAU));
    if (!there) return 8; /* RET_REPEAT */
    return (int)(wr.glide = 0);
}
static void wr_glide_start(void) {
    float to = (float)(WR_BTN_STEP * wr.sel);
    if (wr.lit < to - WR_BTN_STEP) wr_lit_put(to - WR_BTN_STEP);
    if (wr.lit > to + WR_BTN_STEP) wr_lit_put(to + WR_BTN_STEP);
    if (wr.glide) return;
    wr.glide_at = (unsigned)time_now_ms();
    wr.glide = timer_add(wr_glide, (void *)0, 16);
    if (!wr.glide) wr_lit_put(to);
}
/* The blurred cover behind a screen, painted when it isn't the one painted last. */
static void wr_ground(int screen) {
    void *grid = wr_bg(screen);
    if (grid == wr.blur_grid) return;
    if (grid) wr_grid_paint(grid);
    else if (wr.blur) bitmap_destroy(wr.blur), wr.blur = 0;
    wr.blur_grid = grid;
}
/* The screen's rows from top (the top line's, or the view's) at the canvas's first. */
static void wr_ground_rows(void *c, int top, int h) {
    if (wr.blur) {
        rect_t from = { 0, top, 375, h }, to = { 0, 0, 375, h };
        canvas_draw_image(c, wr.blur, &from, &to);
    } else {
        rect_t all = { 0, 0, 375, h };
        fill_box(c, &all, 0xff26282cu, 0);
    }
}
/* neo_bar: the top line over the screens lies on the same picture, its words white. */
int recap_page(void *win) { return wr.page && win == wr.page; }
int recap_bar(void *canvas, void *page) {
    if (!wr.page || page != wr.page) return 0;
    unsigned raw = ui_ink_raw(1);
    wr_ground(wr.screen);
    wr_ground_rows(canvas, 0, TOP);
    ui_ink_raw(raw);
    return 1;
}
static void wr_show(void) {
    widget_invalidate_force(wr.view, (void *)0);
    if (!st.bar_timer) st.bar_timer = timer_add(bar_repaint, (void *)0, 0);
}
/* A screen with nothing to say is passed by: no genres in the songs' tags, or no albums. */
static int wr_shown(int k) { return k == WR_GENRES ? wr.ngenre > 0 : k == WR_ALBUMS ? wr.nalbum > 0 : 1; }
static void wr_draw(void *c, int screen) {
    static void (*const draw[WR_SCREENS])(void *) = { wr_open_screen,    wr_time_screen,  wr_song_screen,   wr_songs_screen,
                                                      wr_artists_screen, wr_clock_screen, wr_genres_screen, wr_albums_screen,
                                                      wr_new_screen,     wr_summary_screen, wr_end_screen };
    unsigned raw = ui_ink_raw(1); /* its own colours in either half */
    unsigned fill = (unsigned)I(P(c, CANVAS_LCD), LCD_FILL_COLOR);
    int h = I(wr.view, W_H);
    wr_ground(screen);
    wr_ground_rows(c, wr_top, h);
    draw[screen](c);
    /* where you are; the start and the end, which the wheel doesn't leave, have none */
    int dots = 0, x = 184;
    for (int k = 1; k < WR_END; ++k) dots += wr_shown(k);
    for (int k = 1; screen && screen != WR_END && k < WR_END; ++k) {
        if (!wr_shown(k)) continue;
        wr_box(c, x - (dots - 1) * 6, 304, 6, 6, k == screen ? WR_WHITE : 0x78ffffffu, 3);
        x += 12;
    }
    stock_canvas_set_fill_color(c, fill);
    ui_ink_raw(raw);
}
void recap_paint(void *w, void *canvas) {
    if (!w || w != wr.view || !P(canvas, CANVAS_LCD)) return;
    wr_draw(canvas, wr.screen);
}

/* ---- saving the screens ---- */
static const char *const wr_files[] = { "01 Recap",           "02 Minutes",    "03 Top Song",   "04 Top Songs", "05 Top Artists",
                                        "06 When You Listen", "07 Top Genres", "08 Top Albums", "09 New Finds", "10 Summary" };
_Static_assert(sizeof wr_files / sizeof *wr_files == WR_END, "a name for each saved screen");
/* A folder saved before genres and albums had a screen each (Q2 Core 1.9.4; the year's is written again all year): its
 * last three pictures take their new names, to be written over, or it would show both. */
static void wr_files_moved(void) {
    static const char *const old[][2] = { { "09 Summary", "10 Summary" }, { "08 New Finds", "09 New Finds" }, { "07 Top Genre", "07 Top Genres" } },
                             *const kind[] = { "png", "bmp" };
    char from[200], to[200];
    for (int i = 0; i < 6; ++i) {
        tk_snprintf(from, sizeof from, "%s/%s.%s", wr.dir, old[i / 2][0], kind[i & 1]);
        tk_snprintf(to, sizeof to, "%s/%s.%s", wr.dir, old[i / 2][1], kind[i & 1]);
        if (!access(from, 0) && access(to, 0)) rename(from, to);
    }
}
/* Screen k drawn off the screen: its pixels, B G R A, 375 wide and *hp high, the caller's to free. */
static unsigned char *wr_pixels(int k, int *hp) {
    int h = I(wr.view, W_H);
    void *c = canvas_offline_create(375, 320, LCD_BGRA8888);
    if (!c) return 0;
    canvas_offline_begin_draw(c);
    wr_draw(c, k);
    canvas_offline_end_draw(c);
    void *lcd = P(c, CANVAS_LCD);
    const unsigned char *fb = I(lcd, LCD_W) == 375 && I(lcd, LCD_LINE_LENGTH) == 375 * 4 && I(lcd, LCD_FORMAT) == LCD_BGRA8888
                                  ? (const unsigned char *)P(lcd, LCD_OFFLINE_FB)
                                  : 0;
    unsigned char *px = fb && h > 0 && h <= 320 ? calloc(375u * 4, (unsigned)h) : 0;
    if (px) memcpy(px, fb, 375u * 4 * (unsigned)h);
    canvas_offline_destroy(c);
    *hp = h;
    return px;
}
/* Q2 Core 1.6.1: the card's picture is a PNG, twice the size,
 * written by stock's own write_png_file (8-bit RGB from row pointers; its libpng errors return 0).
 * Called in a child, so the screens keep moving while it packs. 1 when written. */
static int wr_png(const unsigned char *px, int h, const char *path) {
    unsigned char *rgb = calloc(750u * 3, (unsigned)h), **rows = calloc(2 * (unsigned)h, sizeof *rows);
    if (!rgb || !rows) return 0;
    for (int y = 0; y < h; ++y) {
        unsigned char *d = rgb + (unsigned)y * 2250;
        const unsigned char *s = px + (unsigned)y * 375 * 4;
        for (int x = 0; x < 375; ++x, d += 6, s += 4) d[0] = d[3] = s[2], d[1] = d[4] = s[1], d[2] = d[5] = s[0];
        rows[2 * y] = rows[2 * y + 1] = rgb + (unsigned)y * 2250;
    }
    return write_png_file(path, rows, 750, 2 * h) == 1;
}
/* Screen k written as a 24-bit BMP, its own size (when the PNG didn't come); 1 when written. */
static int wr_bmp(int k, const char *path) {
    int h = 0, done = 0;
    unsigned char *fb = wr_pixels(k, &h);
    unsigned row = (375 * 3 + 3) & ~3u, size = 54 + row * (unsigned)h;
    unsigned char *out = fb ? calloc(1, size) : 0;
    if (out) {
        unsigned head[] = { size, 0, 54, 40, 375, (unsigned)h, 1 | 24 << 16, 0, row * (unsigned)h, 2835, 2835, 0, 0 };
        out[0] = 'B', out[1] = 'M';
        memcpy(out + 2, head, sizeof head);
        for (int y = 0; y < h; ++y) { /* bottom row first; the buffer's bytes are B, G, R, A */
            unsigned char *d = out + 54 + (unsigned)(h - 1 - y) * row;
            const unsigned char *s = fb + (unsigned)y * 375 * 4;
            for (int x = 0; x < 375; ++x) d[3 * x] = s[4 * x], d[3 * x + 1] = s[4 * x + 1], d[3 * x + 2] = s[4 * x + 2];
        }
        void *f = fopen(path, "wb");
        if (f) {
            done = fwrite(out, 1, size, f) == size;
            fclose(f);
        }
        free(out);
    }
    free(fb);
    return done;
}
/* One screen a pass: drawn here, then a child writes the card's PNG from it; the next when the
 * child has ended. A PNG that didn't come (the child failed, or ran a minute): the BMP instead. */
static int wr_save_tick(const void *unused) {
    (void)unused;
    static unsigned waits;
    char path[200];
    if (!wr.page || !wr.view) return wr.save_timer = 0;
    if (wr.glide) return 8; /* a screen drawn now would hold the block up */
    if (wr.save_pid > 0) {
        int status = 0, ended = waitpid(wr.save_pid, &status, 1 /* WNOHANG */) != 0;
        if (!ended && ++waits < 150) return 8; /* again */
        wr.save_pid = 0;
        tk_snprintf(path, sizeof path, "%s/%s.png", wr.dir, wr_files[wr.save_at]);
        if (!ended || status || file_size(path) <= 0) {
            tk_snprintf(path, sizeof path, "%s/%s.bmp", wr.dir, wr_files[wr.save_at]);
            if (!wr_bmp(wr.save_at, path)) wr.save_failed = 1;
        }
        ++wr.save_at;
    }
    while (wr.save_at < WR_END && !wr_shown(wr.save_at)) ++wr.save_at;
    if (wr.save_failed || wr.save_at >= WR_END) {
        wr.saved = !wr.save_failed;
        if (wr.screen == WR_END) widget_invalidate_force(wr.view, (void *)0);
        return wr.save_timer = 0;
    }
    int h = 0;
    unsigned char *px = wr_pixels(wr.save_at, &h);
    if (!px) {
        wr.save_failed = 1;
        return 8;
    }
    tk_snprintf(path, sizeof path, "%s/%s.png", wr.dir, wr_files[wr.save_at]);
    waits = 0;
    wr.save_pid = fork();
    if (!wr.save_pid) {
        child_oom_first();
        child_exit(wr_png(px, h, path) ? 0 : 1);
    }
    free(px);
    if (wr.save_pid < 0) wr.save_pid = 0, wr.save_failed = 1;
    return 8;
}
static void wr_save_start(void) {
    wr.save_at = 0, wr.saved = wr.save_failed = 0, wr.save_pid = 0;
    if (navigator_window_is_exist("usbmode_page") || !card_mounted() || !card_room(PEQ_ROOT "/mnt/mmc", 4, 0)) {
        wr.save_failed = 1;
        return;
    }
    mkdir(PEQ_ROOT "/mnt/mmc/Recap", 0755);
    mkdir(wr.dir, 0755);
    wr_files_moved();
    wr.save_timer = timer_add(wr_save_tick, (void *)0, 400);
}

/* ---- the end's buttons ---- */
static void *wr_top_songs(void) {
    void *list = _create_deque("stSongInfo");
    if (!list) return 0;
    deque_init(list);
    for (unsigned i = 0; i < wr.ntop; ++i) _deque_push_back(list, deque_at(fy.all, wr.top[i]));
    return list;
}
static int wr_act(const void *unused) {
    (void)unused;
    if (!wr.page) return 0;
    void *list = wr.sel < 2 ? wr_top_songs() : 0;
    if (wr.sel == 0) {
        if (list && deque_size(list) && !check_forbid_play_no_headset(0)) play_folder(list, 0, 0xf001);
    } else if (wr.sel == 1) {
        char name[40];
        tk_snprintf(name, sizeof name, "Recap %s", wr.kind == 3 ? wr.title : wr.dir + sizeof PEQ_ROOT "/mnt/mmc/Recap/" - 1);
        int id = list && deque_size(list) ? ringnav_playlist_create(P(p_deque_playlist, 0), name) : -1;
        void *pick = id >= 0 ? _create_vector("int") : 0;
        if (pick) {
            vector_init(pick);
            for (unsigned i = 0; i < deque_size(list); ++i) _vector_push_back(pick, 1);
            batch_add_file(0xf001, 0xf00b, list, pick, id); /* pick, 25 ints, is left: no destroy to call */
            toast("Saved as a Playlist");
        } else
            toast(id == -2 ? "This Playlist Is Already Saved" : "Couldn't Save the Playlist");
    } else if (wr.sel == 2) {
        wr.screen = 0;
        wr_show();
    } else {
        if (wr.saved)
            photos_open(wr.dir);
        else
            toast(wr.save_failed ? "Couldn't Save Your Stats" : "Saving in Progress");
    }
    if (list) deque_destroy(list);
    return 0;
}
/* The next screen that has something to say, or the one before; nothing goes back to the start. */
static void wr_go(int d) {
    int k = wr.screen + d;
    while (k > 0 && k < WR_END && !wr_shown(k)) k += d;
    if (k < 1 || k > WR_END) return;
    wr.screen = k, wr.sel = 0, wr.lit = 0;
    wr_show();
}
static int wr_single(const void *unused) {
    (void)unused;
    wr.press = 0;
    if (!wr.page) return 0;
    if (wr.screen < WR_END)
        wr_go(1);
    else
        timer_add(wr_act, (void *)0, 0);
    return 0;
}
/* ringnav(), the page on top: the wheel moves through the screens, and through the end's buttons;
 * Centre is the next screen, or the button; a double press turns the screen off as on every page.
 * The start holds as the end does: only Centre, or a tap on its line, goes on. */
int recap_key(void *top, unsigned key) {
    static const unsigned release[EVENT_KEY / 4 + 1] = { [EVENT_KEY / 4] = KEY_CENTER };
    if (!wr.page || top != wr.page || !wr.view) return 0;
    if (key == KEY_CENTER) {
        int press = center_press(&wr.press, &wr.press_at, wr_single, 0);
        if (press == 2 && g_backlight_status) on_wm_keyup_fun((void *)0, (void *)release);
        return press;
    }
    if (key != KEY_NEXT && key != KEY_PREV) return 0;
    int d = key == KEY_NEXT ? 1 : -1;
    /* the end holds: the wheel stays on its buttons, and only Watch Again goes back
     * (a fast turn back to the first button had left the end for the screens before) */
    if (wr.screen == WR_END) {
        if (wr.sel + d >= 0 && wr.sel + d < 4) wr.sel += d, wr_glide_start();
    } else if (wr.screen)
        wr_go(d);
    return 1;
}
/* A sideways swipe over the screens: left is the next screen, right the one before; the start and the end hold. */
static int wr_touch_x, wr_touch_y, wr_touching;
static int wr_touch(void *ctx, void *event) {
    int type = I(event, EVENT_TYPE), x = I(event, EVENT_X), y = I(event, EVENT_Y);
    if (!wr.page || !wr.view) return 0;
    if (type == EVT_POINTER_DOWN) {
        wr_touch_x = x, wr_touch_y = y, wr_touching = 1;
        return 0;
    }
    if (type != EVT_POINTER_UP_BEFORE || !wr_touching) return 0;
    int dx = x - wr_touch_x, dy = y - wr_touch_y;
    wr_touching = 0;
    if (!wr.screen) { /* a tap on the start's line, a finger's width round it */
        if (dx * dx + dy * dy <= 20 * 20 && x > 60 && x < 315 && y > WR_START_Y - 12 && y < WR_START_Y + 52) wr_go(1);
        return 0;
    }
    if (dx * dx > 40 * 40 && dx * dx > dy * dy && wr.screen != WR_END) wr_go(dx < 0 ? 1 : -1);
    return 0;
}

/* ---- the pages ---- */
static int wr_closed(void *ctx, void *event) {
    stop_timer(&wr.glide);
    wr_bg_free();
    wr.page = wr.view = 0;
    fy_release();
    return 0;
}
static int wr_start(void *ctx, void *event) {
    int kind = (int)(long)ctx;
    if (wr.page) return 0;
    wr_window(kind);
    wr_compute();
    if (!wr.plays) {
        toast("No Plays in This Period");
        return 0;
    }
    if (!(wr.page = page_open("core_page", wr_closed, page_keyup))) return 0;
    void *rows = page_list(wr.page, wr.page, 0, "Recap", 1, 48), *list = P(rows, W_PARENT);
    wr_top = I(wr.page, W_Y); /* the view's top on the screen: under the bar */
    widget_set_visible(list, 0, 0);
    wr.view = widget_factory_create_widget(widget_factory(), "view", wr.page, 0, 0, 375, 320 - wr_top);
    wr_touching = 0;
    widget_on(wr.view, EVT_POINTER_DOWN, wr_touch, 0);
    widget_on(wr.page, EVT_POINTER_UP_BEFORE, wr_touch, 0);
    wr.screen = wr.sel = 0, wr.lit = 0;
    wr_bg_free(); /* each screen's cover is made when it is first drawn */
    wr_save_start();
    return 0;
}
static int wr_saved(void *ctx, void *event) {
    if (file_size(PEQ_ROOT "/mnt/mmc/Recap") < 0 && access(PEQ_ROOT "/mnt/mmc/Recap", 0))
        empty_page("Saved Stats", "No Saved Stats Yet", "Watch a Recap to save your stats.");
    else
        photos_open(PEQ_ROOT "/mnt/mmc/Recap");
    return 0;
}
static int wr_menu_closed(void *ctx, void *event) {
    wr.menu = 0;
    fy_release();
    return 0;
}
static int wr_set_date(void *ctx, void *event) {
    navigator_to("systemset/datetime_page");
    return 0;
}
static void wr_menu_fill(void);
static int wr_menu_front(void *ctx, void *event) { /* back from Date & Time: the date may be set now */
    long long now = wall_time();
    int dated = now > 0 && (unsigned)now >= CLOCK_SET;
    if (wr.menu && dated != fy.dated) {
        fy.now = now > 0 ? (unsigned)now : 0, fy.dated = dated;
        wr_menu_fill();
    }
    return 0;
}
/* Recap's rows, each with its dates and its hours; with no date set, the one page that says so
 * and opens Date & Time, the right place to set it. */
static void wr_menu_fill(void) {
#ifdef BT_FAKE /* the emulator-only build: a marker on the card shows the page for no date */
    int nodate = !access(PEQ_ROOT "/mnt/mmc/.q2-nodate", 0);
#else
    int nodate = 0;
#endif
    if (!fy.dated || nodate) { /* the message in the middle, Set Date under it */
        void *win = wr.menu, *view = page_list(win, win, 0, "Recap", 1, 48);
        neo_empty(win, "card_recap", "No Date Set", "Set the date to track your listening.");
        widget_restack(P(view, W_PARENT), (int)widget_count_children(win) - 1); /* over the words: it takes the tap */
        widget_move_resize(P(view, W_PARENT), 0, 208, 375, 50);
        widget_move_resize(view, 0, 0, 375, 50);
        widget_set_prop_int(P(view, W_PARENT), "item_height", 50);
        widget_set_prop_int(view, "_mid", 2);
        void *item = page_row_detail(view, 0, "Set Date", 0, wr_set_date), *label = widget_get_child(item, 0);
        widget_move_resize(item, 0, 0, 375, 50);
        widget_move_resize(label, 0, 0, 375, 44);
        widget_set_prop_str(label, "style:normal:text_align_h", "center");
        ringnav_select(view, 0, 1);
        return;
    }
    static const char *const names[] = { "Last 7 Days", "Last 30 Days", "Last 3 Months" };
    void *view = page_list(wr.menu, wr.menu, 0, "Recap", 5, 64);
    char detail[96], year[8], h[16];
    for (int kind = 0; kind < 4; ++kind) {
        unsigned secs = 0;
        wr_window(kind);
        for (unsigned j = 0; j < fy.hn; ++j) {
            int i = fy.hist[j].when >= wr.from && fy.hist[j].when <= wr.to ? find_key(fy.hist[j].key) : -1;
            if (i >= 0) secs += wr_seconds((unsigned)i);
        }
        unsigned hours = (secs + 1800) / 3600;
        wr_count(h, sizeof h, hours);
        if (secs < 3600)
            tk_snprintf(h, sizeof h, "%u", secs / 60);
        const char *unit = secs < 3600 ? (secs / 60 == 1 ? "minute" : "minutes") : hours == 1 ? "hour" : "hours";
        if (kind == 3)
            tk_snprintf(detail, sizeof detail, "Your whole year \xc2\xb7 %s %s", h, unit);
        else
            tk_snprintf(detail, sizeof detail, "%s \xc2\xb7 %s %s", wr.title, h, unit);
        tk_snprintf(year, sizeof year, "%s", wr.title);
        void *item = page_row_detail_into(view, kind, kind == 3 ? year : names[kind], detail, wr_start);
        /* each its own tile (no two rows' icons alike): the days it counts */
        static const char *const tiles[] = { "classic_light_neo_cal7", "classic_light_neo_cal30",
                                             "classic_light_neo_cal90", "classic_light_neo_card_recap" };
        row_tile(item, tiles[kind]);
    }
    row_tile(page_row_detail_into(view, 4, "Saved Stats", "From Recaps you watched", wr_saved),
             "classic_light_neo_card_saved");
}
static int recap(void *ctx, void *event) {
    if (wr.menu || !(wr.menu = page_open("core_page", wr_menu_closed, page_keyup))) return 0;
    widget_on(wr.menu, EVT_WINDOW_FOREGROUND, wr_menu_front, 0);
    wr_menu_fill();
    return 0;
}
