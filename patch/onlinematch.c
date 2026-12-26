/* What is left of Q2 Pod's online match in Q2 Core, which has no online lyrics or cover search: the
 * .lrc helpers the local lyrics use, stock's three shell commands for lyrics and covers saved by an
 * earlier firmware made safe (no system()), and Now Playing's More page without its Download row. */
#include "peq.h"

/* t past its opening credit lines ("[00:01.00] Mix Engineer : Name", NetEase's style, which LRCLIB
 * keeps): each line, up to the first sung one, whose text holds " : ", and any blank line before
 * one. A tag line such as [offset:...] ends the search, so it stays; lyrics with no sung line at
 * all come back empty. */
const char *lrc_body(const char *t) {
    const char *line = t;
    while (*line) {
        const char *text = line, *end = line;
        while (*end && *end != '\n') ++end;
        while (*text == '[' && text[1] >= '0' && text[1] <= '9') { /* the line's [mm:ss.xx] times */
            const char *c = text;
            while (c < end && *c != ']') ++c;
            if (c == end) break;
            text = c + 1;
        }
        int credit = 0, blank = 1;
        for (const char *c = text; c < end; ++c) {
            if (*c != ' ' && *c != '\r') blank = 0;
            if (c[0] == ' ' && c + 2 < end && c[1] == ':' && c[2] == ' ') credit = 1;
        }
        if (!credit && !blank) return t; /* the first sung line, or a tag */
        line = *end ? end + 1 : end;
        if (credit) t = line;
    }
    return line;
}

/* path with its file name's extension (or none) replaced by ext: stock's .lrc beside a song; 0 if
 * it does not fit in n. */
int lrc_path(char *out, unsigned n, const char *path, const char *ext) {
    const char *name = strrchr(path, '/'), *dot;
    name = name ? name + 1 : path;
    dot = strrchr(name, '.');
    unsigned keep = (unsigned)(dot && dot > name ? dot - path : (long)strlen(path)),
             e = strlen(ext);
    if (keep + e >= n) return 0;
    /* NOLINTNEXTLINE(bugprone-not-null-terminated-result): the ext memcpy copies its NUL */
    memcpy(out, path, keep);
    memcpy(out + keep, ext, e + 1);
    return 1;
}

/* s without accents, to out: each Latin letter of U+00C0-U+017F and U+1E00-U+1EFF (Vietnamese's
 * among them) and Vietnamese's ơ and ư as its plain letter, a stroke or ligature too (ł l, ø o, đ
 * d, æ ae, ß ss, þ th), and combining marks dropped; other text as it is. LRCLIB's search folds é
 * but not ł or ø, so "Hataałii" misses its "Hataalii" entries. Never longer than s; 0 if it does
 * not fit in n. */
int lrc_fold(char *out, unsigned n, const char *s) {
    /* A letter for each code point; '.' kept, a digit a wide[] pair (tools: Python's NFD bases). */
    /* clang-format off */
    static const char latin[] = "AAAAAA0CEEEEIIIIDNOOOOO.OUUUUY24aaaaaa1ceeeeiiiidnooooo.ouuuuy3y"
                                "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIi56JjKkkLlLlLlLlLlNnNnNnnNnOoOoOo78"
                                "RrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs"; /* U+00C0-U+017F */
    static const char ext[] = "AaBbBbBbCcDdDdDdDdDdEeEeEeEeEeFfGgHhHhHhHhHhIiIiKkKkKkLlLlLlLlMmMmMmNnNnNnNnOoOoOoOo"
                              "PpPpRrRrRrRrSsSsSsSsSsTtTtTtTtUuUuUuUuUuVvVvWwWwWwWwWwXxXxYyZzZzZzhtwy......AaAaAaAa"
                              "AaAaAaAaAaAaAaAaEeEeEeEeEeEeEeEeIiIiOoOoOoOoOoOoOoOoOoOoOoOoUuUuUuUuUuUuUuYyYyYyYy......"; /* U+1E00-U+1EFF */
    /* clang-format on */
    static const char wide[][3] = { "AE", "ae", "TH", "th", "ss", "IJ", "ij", "OE", "oe" };
    unsigned at = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        unsigned c = *p, len = 1;
        if (c >= 0xc0 && c < 0xe0 && (p[1] & 0xc0) == 0x80)
            c = (c & 0x1f) << 6 | (p[1] & 0x3f), len = 2;
        else if (c >= 0xe0 && c < 0xf0 && (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80)
            c = (c & 0x0f) << 12 | (p[1] & 0x3f) << 6 | (p[2] & 0x3f), len = 3;
        char k = len == 1                    ? '.' /* ASCII, or a byte not decoded here */
                 : c >= 0xc0 && c < 0x180    ? latin[c - 0xc0]
                 : c >= 0x1e00 && c < 0x1f00 ? ext[c - 0x1e00]
                 : c == 0x1a0 || c == 0x1af  ? (c == 0x1a0 ? 'O' : 'U')
                 : c == 0x1a1 || c == 0x1b0  ? (c == 0x1a1 ? 'o' : 'u')
                 : c >= 0x300 && c < 0x370   ? 0 /* combining marks */
                                             : '.';
        const char *to = k >= '0' && k <= '8' ? wide[k - '0'] : 0;
        unsigned w = k == '.' ? len : to ? 2 : k != 0;
        if (at + w >= n) return 0;
        if (k == '.')
            memcpy(out + at, p, len);
        else if (to)
            memcpy(out + at, to, 2);
        else if (k)
            out[at] = k;
        at += w, p += len;
    }
    out[at] = 0;
    return 1;
}

/* Where stock's Download Cover & Lyrics saved lyrics: .downpic/<name>, which its loader tries
 * before the .lrc beside the song, so a copy there hides ours (docs/internals.md#lyrics-search). */
#define DOWNPIC "/mnt/mmc/.downpic/"

/* stock's name there for a song's file name (modifystringtolrcsuffix @0x520558): its last '.' on
 * made ".lrc", as it is without one; 0 if it does not fit in n. */
int lrc_name(char *out, unsigned n, const char *name) {
    const char *dot = strrchr(name, '.');
    unsigned keep = dot ? (unsigned)(dot - name) : strlen(name), e = dot ? 4 : 0;
    if (keep + e >= n) return 0;
    memcpy(out, name, keep);
    memcpy(out + keep, ".lrc", e);
    out[keep + e] = 0;
    return 1;
}

#ifndef PEQ_HOST
#include "offsets.inc"
#include "stock.h"

/* The queue's local song stock names name in .downpic (lrc_name of its REC_NAME), the playing one
 * first; not a CUE track, which shares its file's .lrc. 0 if none. */
static void *lrc_song(const char *name) {
    char own[0x200];
    void *q = P(mcl_pdeqplaylist, 0);
    unsigned n = q && (unsigned)(I(MCL_TYPE, 0) - 0xf1) >= 2 ? deque_size(q) : 0,
             pos = (unsigned)I(MCL_POS, 0);
    for (unsigned k = 0; k <= n; ++k) {
        unsigned i = k ? k - 1 : pos; /* 0xf1/0xf2 above: an online queue */
        void *r = i < n ? deque_at(q, i) : 0;
        const char *path = r && I(r, REC_TYPE) == 8 ? P(r, REC_PATH) : 0,
                   *file = r ? P(r, REC_NAME) : 0;
        if (path && *path == '/' && file && !I(r, REC_CUE_START) && !I(r, REC_CUE_END) &&
            lrc_name(own, sizeof own, file) && !strcmp(own, name))
            return r;
    }
    return 0;
}

/* tmp copied to lrc through lrc.part, renamed once whole; 1 if it was. */
static int lrc_copy(const char *tmp, const char *lrc) {
    char part[0x200 + 16], buf[4096];
    unsigned got;
    snprintf(part, sizeof part, "%s.part", lrc);
    void *in = fopen(tmp, "rb"), *out = in ? fopen(part, "wb") : 0;
    int ok = out != 0;
    while (ok && (got = fread(buf, 1, sizeof buf, in))) ok = fwrite(buf, 1, got, out) == got;
    if (in) fclose(in);
    if (out && fclose(out)) ok = 0; /* a failed write shows at close */
    if (ok && !rename(part, lrc)) return 1;
    unlink(part);
    return 0;
}

/* .downpic/<name> in out, 1 if it fits n; 0 too for a name with a '/', which no file name has, as
 * it could reach out of .downpic. */
static int downpic(char *out, unsigned n, const char *name) {
    return !strrchr(name, '/') && snprintf(out, n, DOWNPIC "%s", name) < (int)n;
}

/* Download Cover & Lyrics' accept (0x539a44) builds cp -rf /tmp/oslyric_N
 * "/mnt/mmc/.downpic/<name>" for system() with snprintf, whose call (LYRIC_SAVE_CALL) jumps here:
 * the lyrics (tmp) go beside the song instead, as <path less extension>.lrc, as Download Album
 * Lyrics saves them, and a .downpic copy that would hide them goes; cmd becomes ":", which system()
 * runs as nothing, and stock reloads the lyrics as before. When the song isn't in the queue (or is
 * a CUE track) or the card can't be written there, the lyrics go to stock's .downpic/<name>
 * instead, copied here too: stock's command would hand the song's name, a file name or a card app's
 * title, to the shell as root (GHSA-qp92-mq7c-6r64), so fmt is never used. A name with a '/', which
 * no file name has, saves nothing, as it could reach out of .downpic. */
int ringnav_lyric_save(char *cmd, unsigned n, const char *fmt, const char *tmp, const char *name) {
    char lrc[0x200 + 8], shadow[sizeof lrc]; /* as long as lrc_copy's .part takes */
    void *r = lrc_song(name);
    int named = downpic(shadow, sizeof shadow, name);
    (void)fmt;
    if (r && lrc_path(lrc, sizeof lrc, P(r, REC_PATH), ".lrc") && lrc_copy(tmp, lrc)) {
        if (named) unlink(shadow);
    } else if (named)
        lrc_copy(tmp, shadow);
    return snprintf(cmd, n, ":");
}

/* The same page's choice of no lyrics builds rm -rf "/mnt/mmc/.downpic/<name>" for the same
 * system(), whose snprintf (LYRIC_DROP_CALL) jumps here: .downpic's copy is unlinked here and cmd
 * is ":" again, so the name never reaches the shell (GHSA-qp92-mq7c-6r64). A name with a '/'
 * removes nothing, as in ringnav_lyric_save. */
int ringnav_lyric_drop(char *cmd, unsigned n, const char *fmt, const char *name) {
    char shadow[sizeof DOWNPIC + 0x200];
    (void)fmt;
    if (downpic(shadow, sizeof shadow, name)) unlink(shadow);
    return snprintf(cmd, n, ":");
}

/* Now Playing's cover thread shows the cover picked here, .downpic/<file name>.jpg, by snprintfing
 * cp -f "<it>" '/tmp/externpic.jpg' for system(): the shell expanded a $ or backtick in the file
 * name, as root, and a name with a $ never showed its pick. That snprintf (COVER_PICK_CALL) jumps
 * here: the file is copied here and cmd is ":". */
int ringnav_cover_copy(char *cmd, unsigned n, const char *fmt, const char *from, const char *to) {
    (void)fmt;
    lrc_copy(from, to);
    return snprintf(cmd, n, ":");
}

extern int stock_playermore_trampoline(void *win, void *ctx);
int ringnav_playermore(void *win, void *ctx) {
    int result = stock_playermore_trampoline(win, ctx);
    if (win) stock_more_speed(win), stock_more_into(win);
    void *view = win ? widget_lookup(win, "scroll_view_more", 1) : (void *)0;
    if (!view || widget_count_children(view) != PLAYMORE_COUNT) return result;
    for (unsigned i = 0; i < PLAYMORE_COUNT && coverflow_playlist_queue(); ++i)
        if (((const int *)PLAYMORE_ROWS)[i] == PLAYMORE_DELETE)
            widget_set_visible(widget_get_child(view, i), 0, 0);
    /* Q2 Core has no online search: stock's Download Cover & Lyrics row is hidden. */
    for (unsigned i = 0; i < PLAYMORE_COUNT; ++i)
        if (((const int *)PLAYMORE_ROWS)[i] == PLAYMORE_SEARCH)
            widget_set_visible(widget_get_child(view, i), 0, 0);
    return result;
}
#endif
