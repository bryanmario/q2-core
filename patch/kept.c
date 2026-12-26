/* Q2 Core: helpers the rest of the firmware uses, kept from files that were cut (Q2 Pod's
 * spotify.c and scrobble.c). */
#include "offsets.inc"
#include "peq.h"
#ifndef PEQ_HOST
#include "stock.h"
#endif

int hex(char c) {
    return c >= '0' && c <= '9'                 ? c - '0'
           : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10
                                                : -1;
}

/* c to the datagram socket at path, *sock opened on first use. Shared with radio.c. */
void dgram_send(int *sock, const char *path, const char *c, unsigned n) {
    if (*sock <= 0) *sock = socket(1, 1, 0); /* AF_UNIX, SOCK_DGRAM (MIPS numbering) */
    struct unix_addr to = { 1, { 0 } };
    memcpy(to.path, path, strlen(path) + 1);
    sendto(*sock, c, n, 0x40, &to, sizeof to); /* MSG_DONTWAIT */
}

/* The value of key in raw into out (n bytes), "" without one. Shared with radio.c. */
void field(const char *raw, const char *key, char *out, unsigned n) {
    char k[16];
    tk_snprintf(k, sizeof k, "\n%s=", key);
    const char *v = strstr(raw, k), *e;
    unsigned len = 0;
    if (v)
        for (v += strlen(k), e = v; *e && *e != '\n' && len + 1 < n; ++e) ++len;
    while (len && ((unsigned char)v[len] & 0xc0) == 0x80) --len;
    if (len) memcpy(out, v, len);
    out[len] = 0;
}

unsigned long long number(const char *raw, const char *key) {
    char v[24];
    unsigned long long x = 0;
    field(raw, key, v, sizeof v);
    for (const char *c = v; *c >= '0' && *c <= '9'; ++c) x = x * 10 + (unsigned)(*c - '0');
    return x;
}

/* path's bytes into raw behind a '\n', as field() reads; their count, 0 for no file. Shared
 * with radio.c. */
unsigned state_read(const char *path, char *raw, unsigned size) {
    void *f = fopen(path, "rb");
    unsigned n = f ? fread(raw + 1, 1, size - 2, f) : 0;
    if (f) fclose(f);
    raw[0] = '\n';
    raw[n + 1] = 0;
    return n;
}

void *label(void *parent, int x, int y, int w, int h, const char *style, int px, unsigned color) {
    void *l = text(parent, x, y, w, h);
    widget_use_style(l, style);
    widget_set_prop_int(l, "style:normal:font_size", px);
    widget_set_prop_int(l, "style:normal:text_color", (int)color);
    return l;
}

#define CA_FILE PEQ_ROOT "/etc/scrobble-ca.pem" /* the firmware's CA file, for Network Update */

/* path's bytes in a calloc'd buffer of *size + 1 (NUL-terminated), or 0 and *size 0 when it can't
 * be opened or read or holds over max bytes. Shared with navigation.c. */
void *read_all(const char *path, unsigned max, unsigned *size) {
    void *f = fopen(path, "rb");
    char *p = 0;
    long n = f && !fseek(f, 0, 2) ? ftell(f) : -1;
    if (n >= 0 && (unsigned long)n <= max && !fseek(f, 0, 0) && (p = calloc(1, (unsigned)n + 1)) &&
        fread(p, 1, (unsigned)n, f) != (unsigned)n) {
        free(p);
        p = 0;
    }
    if (f) fclose(f);
    *size = p ? (unsigned)n : 0;
    return p;
}

/* A libcurl handle for url, verified against CA_FILE without date checks (tls_untimed), with no
 * signals (off the UI thread) and these timeouts in seconds; timeout_s 0 sets none. 0 when curl
 * can't make one. */
void *tls_easy(const char *url, long connect_s, long timeout_s) {
    void *c = curl_easy_init();
    if (!c) return 0;
    curl_easy_setopt(c, 10002, url);                   /* CURLOPT_URL */
    curl_easy_setopt(c, 99, 1L);                       /* NOSIGNAL */
    curl_easy_setopt(c, 78, connect_s);                /* CONNECTTIMEOUT */
    if (timeout_s) curl_easy_setopt(c, 13, timeout_s); /* TIMEOUT */
    curl_easy_setopt(c, 10065, CA_FILE);               /* CAINFO */
    curl_easy_setopt(c, 64, 1L);                       /* SSL_VERIFYPEER */
    curl_easy_setopt(c, 81, 2L);                       /* SSL_VERIFYHOST */
    curl_easy_setopt(c, 20108, tls_untimed);           /* SSL_CTX_FUNCTION: no date checks */
    return c;
}

#ifndef PEQ_HOST
/* Two of stock's threads polled a start flag every 10 ms from power-on, Baidu Pan's and Tidal's
 * (docs/internals.md#tidal-cache). Q2 Core has neither service, so both park for good on a
 * semaphore nothing posts; a zeroed sem_t is a semaphore at 0. */
static unsigned stream_gate[8], baidu_gate[8];
int ringnav_tidal_poll(unsigned us) { return sem_wait(stream_gate); }
int ringnav_baidu_poll(unsigned us) { return sem_wait(baidu_gate); }
#endif
