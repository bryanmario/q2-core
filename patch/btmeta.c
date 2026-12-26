/* Song info for a car's screen (Q2 Core 1.5.1): the record q2mpris (patch/mpris.c)
 * hands to bluetoothd, which answers a car that asks what is playing. After Q2 Pod's btmeta.c as
 * polygonfuture's pull request 839 has it, without its Hide Track Info: Q2 Core always shows the song.
 *
 * Each UI pass with Bluetooth on, at most four times a second, and at once after a track starts or a
 * device links, it reads what is playing: the play status, the tags (the file's name with no title),
 * the place in the queue and the time. Only a change is written, or a time away from the one
 * expected (a seek); between records q2mpris runs the clock on from the record's own stamp, so a
 * song that just plays costs no write. One writer, the UI thread: the other threads only raise a flag. */
#include "navigation.h"

#define RECORD "/tmp/q2-bt/nowplaying" /* RAM; S90play makes the folder (tools/build.py BOOT_HOOK) */
#define ID3_GENRE 0x604
#define SEEK_S 3 /* a time this far from the one expected is a seek */
#define FIELD 200

static struct {
    unsigned key, at;    /* the last record's hash without its time, 0 none; when it went */
    int sec, playing;    /* the time it gave, and whether it was playing */
    unsigned seek_track; /* np_track() at a seek, 0 none */
    int seek_to, seek_pending, seek_paused;
} bm;

/* A track's start (tools/build.py BT_TRACK) and a link's change, on whichever thread: written on the
 * next UI pass, without the wait. */
static int refresh;
void btmeta_refresh(void) { __atomic_store_n(&refresh, 1, __ATOMIC_RELEASE); }

/* After a seek while paused stock gives the old time until Play: the target stands in until then, or
 * until another track. */
void btmeta_seek(int target) {
    bm.seek_track = np_track();
    bm.seek_paused = mclGetPlayStatus() == 3;
    bm.seek_to = target;
    bm.seek_pending = 1;
}

/* A tag as one line: control characters become spaces, and the bytes of no whole UTF-8 character, the
 * tag's own or a cut's, go: q2mpris refuses a record with any, and the car would keep the song before. */
static void bm_field(char *out, const char *in) {
    unsigned n = 0;
    for (; in[n] && n < FIELD - 1; n++) out[n] = (unsigned char)in[n] < 32 ? ' ' : in[n];
    out[n] = 0;
    utf8_mend(out);
}

void btmeta_poll(void) {
    static unsigned next;
    if (!(g_bluetoothflag || bt_linkstatus)) {
        bm.key = 0;
        bm.seek_pending = 0;
        return;
    }
    unsigned t = (unsigned)time_now_ms(), at = 0, n = 0;
    int refreshed = __atomic_exchange_n(&refresh, 0, __ATOMIC_ACQUIRE);
    if (!refreshed && (int)(t - next) < 0) return;
    next = t + 250;
    int status = mclGetPlayStatus(); /* 1 stopped, 2 playing, 3 paused */
    const char *id3 = (const char *)g_play_id3_info, *name = 0;
    void *r = queue_now(&at, &n);
    if (r) name = (const char *)P(r, REC_NAME);
    char title[FIELD], artist[FIELD], album[FIELD], genre[FIELD];
    bm_field(title, id3[ID3_TITLE] || !name ? id3 + ID3_TITLE : name);
    bm_field(artist, id3 + ID3_ARTIST);
    bm_field(album, id3 + ID3_ALBUM);
    bm_field(genre, id3 + ID3_GENRE);
    int sec = 0, total = 0;
    if (player_playtime_and_length(&sec, &total) < 0 || status == 1 || sec < 0 || total < 0)
        sec = total = 0;
    if (bm.seek_track && (status == 1 || np_track() != bm.seek_track)) {
        bm.seek_track = 0;
        bm.seek_pending = bm.seek_paused = 0;
    }
    if (status != 3) bm.seek_paused = 0;
    if (bm.seek_pending || bm.seek_paused) sec = bm.seek_to;
    char text[2048]; /* mpris.c RECORD_MAX: four fields and the numbers fit with room to spare */
    int k =
        tk_snprintf(text, sizeof text,
                    "status=%s\ntitle=%s\nartist=%s\nalbum=%s\ngenre=%s\nduration=%d\ntrack=%u\n",
                    status == 2   ? "Playing"
                    : status == 3 ? "Paused"
                                  : "Stopped",
                    title, artist, album, genre, total * 1000, r ? at + 1 : 0);
    unsigned key = fnv(FNV_SEED, (const unsigned char *)text);
    int expected = bm.sec + (bm.playing ? (int)((t - bm.at) / 1000) : 0);
    /* a quick skip between two songs whose tags read the same changes only the clock */
    if (refreshed && sec < expected) bm.key = 0;
    if (key == bm.key && sec <= expected + SEEK_S && sec + SEEK_S >= expected && !bm.seek_pending)
        return;
    tk_snprintf(text + k, sizeof text - (unsigned)k, "position=%d\nnow=%u\n", sec * 1000,
                (unsigned)now_ms());
    if (__atomic_load_n(&refresh, __ATOMIC_ACQUIRE)) return; /* changed during this pass */
    if (!blob_io(RECORD, RECORD ".tmp", text, (unsigned)strlen(text), 1)) return; /* again next pass */
    bm.key = key;
    bm.seek_pending = 0;
    bm.sec = sec;
    bm.at = t;
    bm.playing = status == 2;
}
