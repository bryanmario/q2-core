/* The queue menu: Play/Pause held on a song, album, artist, composer or genre, folder or playlist
 * row, a Cover Flow cover or Now Playing opens stock's sortselect dialog rebuilt as that row's menu
 * (docs/internals.md#queue-menu): Play Next, Add to Queue, Shuffle, Favourites, Rate, Add to
 * Playlist, Go to, Now Playing's play modes and More…. */
#include "navigation.h"

/* The menu's row (qm_record): its kind (QM_*), the class its list holds, its record's and the
 * browsing state's hashes, Now Playing's queue and its hash; the action picked, the play mode
 * being chosen (qm_choice, 0 none), a playlist cover's name (the covers' own: the live list may be
 * older), the deferred open or run, and g_local_classinfo_save before a Go to. navigation.h's st
 * has the hold's press, the row's place, the dialog and Play Next's forced pick. */
static struct {
    unsigned qm_timer, qm_cls, qm_hash, qm_browse;
    int qm_kind, qm_action, qm_choice;
    char qm_name[96];
    void *qm_queue;
    unsigned qm_queue_hash;
    unsigned char qm_classinfo[912];
    int qm_folder_menu; /* Centre held on a Files folder: Play Folder, Add to Queue, Rename, Delete */
} qm __attribute__((section(".scratch")));

/* Play/Pause hold queue menu (docs/internals.md). Stock long press fires once per press, so a hold
 * on a local song, album, artist/composer/genre, folder or playlist row opens the stock sortselect
 * dialog rebuilt as that row's menu. */
enum {
    QM_SONG = 1,
    QM_ALBUM,
    QM_GROUP,
    QM_FOLDER,
    QM_COVERFLOW,
    QM_COVERALBUM,
    QM_PLAYING,
    QM_PLAYLIST,
    QM_FILE, /* Files' picture, video or other file: no song */
    QM_QUEUE, /* an Up Next row: its track at st.qm_idx in the queue (qm_hold_queue) */
    QM_SEARCH /* a Search result's song: its place among the results' songs (qm_hold_search) */
};
enum {
    QA_NEXT = 1,
    QA_ADD,
    QA_SHUFFLE,
    QA_FAV,
    QA_UNFAV,
    QA_PLAYLIST,
    QA_ALBUM,
    QA_ARTIST,
    QA_ADV_SHUFFLE,
    QA_REPEAT,
    QA_GROUP,
    QA_NEXT_GROUP,
    QA_PREV_GROUP,
    QA_RATE,
    QA_RESUME,
    QA_QUEUE,
    QA_FOLDER,
    QA_CHAPTERS,
    QA_MORE,
    QA_NEW_PLAYLIST,
    QA_EDIT_PLAYLISTS,
    QA_LOCKPIC, /* Files: Use as Wallpaper */
    QA_DELETE,  /* Files: Delete, asked first */
    QA_MOVE,    /* Up Next: Move (upnext.c up_next_move) */
    QA_REMOVE,  /* Up Next: Remove from Up Next, asked first */
    QA_PLAY_FOLDER, /* Files, Centre held on a folder: its songs in order, now */
    QA_RENAME,      /* the folder renamed (rn_open) */
    QA_RMDIR,       /* the folder and everything in it deleted, asked first */
    QA_MIX,         /* Start Mix (mix.c): songs that belong with this one, queued after it */
    QA_SAVE_QUEUE,  /* Now Playing's hold: the queue (a mix too) as a new playlist (Q2 Core 1.4.3) */
    QA_LIKE_ARTIST, /* an album's or artist's hold: its artist into Favorites' Liked Artists (1.4.5) */
    QA_UNLIKE_ARTIST,
    QA_FORGET,          /* a liked song not on the card: off the list (Q2 Core 1.9.0) */
    QA_REPAIR_PLAYLIST  /* playlist_repair.c */
};
int artist_liked(const char *artist); /* foryou.c */
void artist_like(const char *artist);
static const char *qm_fav_artist(void *r);
int ringnav_playlist_create(void *list, const char *name); /* playlists.c */
#define SAVE_MAX 500 /* songs a saved queue keeps */
/* The playing queue's songs, up to SAVE_MAX, as a new playlist named after its first song's
 * artist ("Mix: Artist"), a number added when the name is taken. */
static void qm_save_queue(void) {
    void *q = P(mcl_pdeqplaylist, 0), *songs = song_list();
    unsigned n = q ? deque_size(q) : 0;
    for (unsigned i = 0; songs && i < n && deque_size(songs) < SAVE_MAX; ++i)
        if (I(deque_at(q, i), REC_TYPE) == 8) _deque_push_back(songs, deque_at(q, i));
    unsigned k = songs ? deque_size(songs) : 0;
    if (!k) {
        toast("Queue Is Empty");
        if (songs) deque_destroy(songs);
        return;
    }
    unsigned at, rows;
    void *now = queue_now(&at, &rows);
    const char *artist = now ? P(now, REC_ARTIST) : (const char *)0;
    char name[64];
    int id = -2;
    for (int tries = 1; id == -2 && tries < 50; ++tries) {
        if (tries == 1)
            tk_snprintf(name, sizeof name, "Mix: %s", artist && *artist ? artist : "Saved Queue");
        else
            tk_snprintf(name, sizeof name, "Mix: %s %d", artist && *artist ? artist : "Saved Queue", tries);
        id = ringnav_playlist_create(P(p_deque_playlist, 0) ? P(p_deque_playlist, 0) : songs, name);
    }
    if (id < 0) {
        toast(id == -1 ? "Couldn't Save the Queue" : "Too Many Saved Queues");
    } else {
        batch_init_selectrecord((int)k);
        for (unsigned i = 0; i < k; i++) batch_set_selectitem((int)i);
        batch_add_file(0xf001, 0xf00b, songs, P(p_vector_select_record, 0), id);
        char said[96];
        tk_snprintf(said, sizeof said, "Saved as \xe2\x80\x9c%s\xe2\x80\x9d", name);
        toast(said);
    }
    deque_destroy(songs);
}
extern void *edit_create(void *item, const char *input_type, int y, int h); /* peq_ui.c */
/* remove_file: stock's, a folder by rm -rf (folder_delete.c quotes it); tools/build.py FUNCTIONS */
int up_next_move(unsigned at);  /* upnext.c */
void un_refresh(int sel);
int un_play_next(unsigned at), un_now(void);
int un_at(void *top, unsigned *row);
void queue_remove_ask(unsigned at); /* navigation.c */
#define MCL_AT (*(volatile int *)MCL_POS)
void lockscreen_use(const char *path); /* lockscreen.c */
extern int photo_ext(const char *ext); /* navigation.c */

/* Everything a row's tracks are resolved from; a change while the menu is open cancels it. */
static unsigned browse_hash(void) { return local_hash(hash_bytes(FNV_SEED, g_folder_path, 1024)); }

/* Coverflow's or Most Played's tracks, when page is theirs. */
static void *page_tracks(void *page) {
    return !page                ? (void *)0
           : page == st.mp_page ? st.mp_list
           : page == st.rt_page ? st.rt_list
                                : coverflow_tracks(page);
}

static void *qm_list(void) {
    if (qm.qm_kind == QM_PLAYING || qm.qm_kind == QM_QUEUE) return P(mcl_pdeqplaylist, 0);
    if (qm.qm_kind == QM_PLAYLIST) return P(p_deque_playlist, 0);
    if (qm.qm_kind == QM_SEARCH) return search_songs();
    return qm.qm_kind == QM_COVERFLOW ? page_tracks(window_manager_get_top_window(window_manager()))
                                      : P(p_deque_showlist, 0);
}

void *qm_record(void) {
    if (qm.qm_kind == QM_PLAYING) {
        unsigned at, n;
        void *r = queue_now(&at, &n), *q = P(mcl_pdeqplaylist, 0);
        unsigned type = (unsigned)MCL(MCL_TYPE);
        return r && q == qm.qm_queue && at == st.qm_idx && n == st.qm_rows &&
                       (type == 1 || (type & 0xf000) == 0xf000) && airplayGetFlag() != 2 &&
                       rec_hash(r) == qm.qm_hash && queue_hash(q) == qm.qm_queue_hash
                   ? r
                   : 0;
    }
    if (qm.qm_kind == QM_QUEUE) { /* the same queue, unchanged since the hold */
        void *q = P(mcl_pdeqplaylist, 0);
        return q && q == qm.qm_queue && st.qm_idx < deque_size(q) &&
                       queue_hash(q) == qm.qm_queue_hash
                   ? deque_at(q, st.qm_idx)
                   : 0;
    }
    if (qm.qm_kind == QM_COVERALBUM) {
        void *r = coverflow_album(window_manager_get_top_window(window_manager()));
        return r && rec_hash(r) == qm.qm_hash ? r : 0;
    }
    void *list = qm_list();
    if (!list || deque_size(list) != st.qm_rows || st.qm_idx >= st.qm_rows ||
        (qm.qm_kind < QM_COVERFLOW && browse_hash() != qm.qm_browse))
        return (void *)0;
    void *r = deque_at(list, st.qm_idx);
    return r && rec_hash(r) == qm.qm_hash ? r : (void *)0;
}

/* The queue menu's album's album_id, 0 when not an album it rates: a Coverflow cover's, a Library
 * Albums row's (split as Coverflow's), an artist's albums tab row's (ringnav_artist_list). */
unsigned qm_album_id(void *r) {
    if (qm.qm_kind == QM_COVERALBUM || (qm.qm_kind == QM_ALBUM && qm.qm_cls == CLASS_ALBUMS))
        return album_id(r);
    return qm.qm_kind == QM_ALBUM && qm.qm_cls == CLASS_ARTIST_ALBUMS && st.art_ids &&
                   st.art_n == st.qm_rows && st.qm_idx < st.art_n
               ? st.art_ids[st.qm_idx]
               : 0;
}

static void qm_close(void) {
    void *dialog = st.qm_dialog;
    st.qm_dialog = (void *)0;
    if (dialog) window_close(dialog);
}

/* Return and the title bar arrow dismiss without the stock sort-change flag. */
static int qm_back(void *dialog, void *event) {
    if (I(event, EVENT_TYPE) == EVT_KEY_UP && I(event, EVENT_KEY) != KEY_RETURN) return 0;
    qm_close();
    return STOP;
}

static int qm_gone(void *dialog, void *event) {
    if (st.qm_dialog == dialog) st.qm_dialog = (void *)0;
    return 0;
}

/* A playlist's songs, as its row opens them (cd_num, as ple_open). */
static int qm_query(void *r) {
    return qm.qm_kind == QM_PLAYLIST ? getMusicByPlayList(I(r, REC_DISC))
                                     : class_query(qm.qm_cls, r);
}

static int dir_query(void *path) { return toolsLoadDirectory((const char *)path); }
/* A folder's songs and, in stock's listing order, its subfolders' (dot folders such as .tidal
 * left out), so a folder of albums queues them all.
 * ponytail: one toolsLoadDirectory per folder on the UI thread; a big tree takes a while. */
static void folder_tracks(const char *path, void *add, int depth) {
    int n;
    void *rows = staged(dir_query, (void *)path, &n);
    for (unsigned i = 0; i < deque_size(rows); ++i) {
        void *t = deque_at(rows, i);
        const char *name = P(t, REC_NAME);
        if (I(t, REC_TYPE) == 8 && !playback_video(t))
            _deque_push_back(add, t);
        else if (I(t, REC_TYPE) == 4 && depth < 8 && name && *name != '.') {
            char sub[1024];
            if ((unsigned)tk_snprintf(sub, sizeof sub, "%s/%s", path, name) < sizeof sub)
                folder_tracks(sub, add, depth + 1);
        }
    }
    deque_destroy(rows);
}

/* The tracks stock would play for that row, in its order; a folder's take in its subfolders. */
static void qm_tracks(void *r, void *add) {
    int n;
    if (qm.qm_kind == QM_FOLDER) {
        char path[1024];
        if ((unsigned)tk_snprintf(path, sizeof path, "%s/%s", (const char *)g_folder_path,
                                  (const char *)P(r, REC_NAME)) >= sizeof path)
            return; /* cut: a prefix is another folder's path, so nothing, as folder_tracks does */
        ringnav_wdt_long();
        folder_tracks(path, add, 0);
        return;
    }
    void *rows = staged_music(qm_query, r, &n);
    if (qm.qm_kind == QM_PLAYLIST) music_records(rows, 0); /* as its opened list (0xff20) */
    for (unsigned i = 0; i < deque_size(rows); ++i) {
        void *t = deque_at(rows, i);
        if (I(t, REC_TYPE) == 8) _deque_push_back(add, t);
    }
    deque_destroy(rows);
}

/* The row's tracks: the song itself, or what stock would play for the row; an Albums row's own
 * album alone (getMusicByAlbum finds every album of the name), in album order, as Coverflow's. */
void *qm_collect(void *r) {
    if (qm.qm_kind == QM_COVERALBUM || (qm.qm_kind == QM_ALBUM && qm.qm_cls == CLASS_ALBUMS))
        return coverflow_album_tracks(r);
    void *add = song_list();
    if (qm.qm_kind == QM_SONG || qm.qm_kind == QM_COVERFLOW || qm.qm_kind == QM_PLAYING ||
        qm.qm_kind == QM_SEARCH) {
        if (!playback_video(r)) _deque_push_back(add, r);
    } else
        qm_tracks(r, add);
    return add;
}

/* Insert at pos+1 or append; playback_queue_insert keeps every queue index right. Shuffle picks at
 * random, so the first inserted track is forced once (ringnav_shuffle). */
static void qm_insert(void *queue, void *add, int next) {
    unsigned at = playback_queue_insert(queue, add, next);
    if (next) {
        /* stock Shuffle's only: advanced Shuffle Songs (also MCL_MODE 2) plays its own order */
        st.qm_forced = MCL(MCL_MODE) == 2 && !playback_option(0) ? at + 1 : 0;
        st.qm_forced_hash = rec_hash(deque_at(queue, at));
    }
}

static int qm_apply(void *add, int next) {
    void *queue = P(mcl_pdeqplaylist, 0);
    if (!queue || airplayGetFlag() == 2) return 0;
    unsigned size = deque_size(queue), type = (unsigned)MCL(MCL_TYPE), n = deque_size(add);
    /* Only a local (folder or library) queue grows; streams keep theirs. */
    if (size && type != 1 && (type & 0xf000) != 0xf000) return 0;
    int album = qm.qm_kind == QM_COVERFLOW || qm.qm_kind == QM_COVERALBUM;
    if (n && !size) { /* loads without starting playback; only a real folder is class 1 */
        if (album) album_memory(deque_at(add, 0));
        mclLoadPlayList(add, 0, qm.qm_kind == QM_FOLDER ? 1 : album ? 0xff10 : (int)qm.qm_cls);
    } else if (n)
        qm_insert(queue, add, next);
    return n != 0;
}

/* Go to album/artist reuse g_local_classinfo_save, which the pages underneath reload from when
 * they come back, so it is put back as the page opened here closes. */
static int qm_restore(void *page, void *event) {
    memcpy((void *)g_local_classinfo_save, qm.qm_classinfo, sizeof qm.qm_classinfo);
    return 0;
}

/* Now Playing's More rows, for this record: Album info (0x53d2ec) fills the album query and opens
 * playerjumpinfo_page; Artist info opens artistinfo_page with {class, record}. A song played in
 * Coverflow, or with Artist albums: Coverflow, goes to the album's tracks in Coverflow instead, as
 * Go to Artist reaches its covers. A card app's song goes to the app's page when it offers one
 * (addon.c addon_goto). */
extern unsigned coverflow_scope_land; /* coverflow.c */
unsigned album_key(void *r);
/* Go to Album's album, lit on its artist's page once that page has its albums (ga_poll). */
static struct {
    unsigned timer, tries;
    char album[256];
} ga __attribute__((section(".scratch")));
static int ga_poll(const void *unused) {
    void *wm = window_manager(), *top = window_manager_get_top_window(wm);
    void *list = P(p_deque_showlist, 0);
    if (++ga.tries > 40) { /* 4 s: the page never came, or has no such album */
        ga.timer = 0;
        coverflow_scope_land = 0;
        return 0;
    }
    if (!top || tk_strcmp(widget_get_prop_str(top, "name", ""), "artistinfo_page") ||
        window_manager_is_animating(wm) || !st.art_keys || !list || deque_size(list) != st.art_n)
        return 8; /* RET_REPEAT */
    ga.timer = 0;
    for (unsigned i = 0; i < st.art_n; ++i) {
        const char *a = P(deque_at(list, i), REC_ALBUM);
        if (a && !strcmp(a, ga.album)) {
            void *w = surface_under(top, (void *)0, (void *)0, 1);
            if (w) ringnav_select(w, (int)i, (int)st.art_n);
            break;
        }
    }
    return 0;
}
static void qm_goto(void *r, int album) {
    unsigned char *info = (unsigned char *)g_local_classinfo_save;
    void *wm = window_manager(), *page = window_manager_get_top_window(wm);
    /* Go to Album opens the artist's page, which opens on Albums,
     * with this album lit, so the artist's other albums are around it; Cover Flow only for a song
     * with no artist. */
    const char *by = P(r, REC_ARTIST), *name = P(r, REC_ALBUM);
    if (album && by && *by && name && *name && !navigator_window_is_exist("artistinfo_page")) {
        tk_snprintf(ga.album, sizeof ga.album, "%s", name);
        coverflow_scope_land = album_key(r); /* Artist View: Cover Flow opens on it (coverflow.c) */
        ga.tries = 0;
        if (!ga.timer) ga.timer = timer_add(ga_poll, (void *)0, 100);
        album = 0;
    } else if (album && coverflow_goto_cover(r))
        return;
    /* A song played from an artist's page has it still open under Now Playing. One at a time, as stock's More does
     * (MORE_ARTIST_CLOSE): closed after the next one's init, it frees that one's strings, which then frees them again. */
    if (!album && navigator_window_is_exist("artistinfo_page")) navigator_close("artistinfo_page");
    memcpy(qm.qm_classinfo, info, sizeof qm.qm_classinfo);
    if (album) {
        info[9] = 0;
        tk_snprintf((char *)info + 0xd, 0x100, "%s", (const char *)P(r, REC_ALBUM));
        tk_snprintf((char *)info + 0x10d, 0x100, "%s", (const char *)P(r, REC_ARTIST));
        *(int *)info = 0xff10;
        album_open(r);
        navigator_to("playerjumpinfo_page");
    } else {
        struct {
            int cls;
            void *r;
        } context = { (int)qm.qm_cls, r };
        navigator_to_with_context("localmusic/artistinfo_page", &context);
    }
    void *top = window_manager_get_top_window(wm);
    if (top != page) widget_on(top, EVT_WINDOW_CLOSE, qm_restore, top);
}

/* The Files folder row r's whole path into out (size 1024); 0 when it can't be a folder on the card
 * that may go: no name, "." or "..", a slash in it, or not under /mnt/mmc/. */
static int has_char(const char *s, int c) { /* strchr, which the payload's libc doesn't declare */
    for (; *s; ++s)
        if (*s == c) return 1;
    return 0;
}
static int folder_path(void *r, char *out) {
    const char *name = r ? P(r, REC_NAME) : 0, *dir = (const char *)g_folder_path;
    if (!name || !*name || !strcmp(name, ".") || !strcmp(name, "..") || has_char(name, '/') ||
        strncmp(dir, "/mnt/mmc", 8) || (dir[8] && dir[8] != '/'))
        return 0;
    return (unsigned)tk_snprintf(out, 1024, "%s/%s", dir, name) < 1024;
}

/* Rename: a page with the folder's name in a field and T9 up, as Search's; Done
 * renames it (FAT's rules: no / \ : * ? " < > |, no leading dot, trailing spaces and dots dropped),
 * an empty field or Return leaves it as it was. */
static struct {
    void *page, *edit;
    char from[1024];
} rn __attribute__((section(".scratch")));
static int rn_closed(void *ctx, void *event) {
    if (rn.edit) {
        rn.edit = 0;
        input_method_request(input_method(), 0);
    }
    rn.page = 0;
    return 0;
}
/* Files' list read again once the rename's page is gone (folder_refresh acts on the top page). */
static int rn_refresh(const void *unused) {
    void *top = window_manager_get_top_window(window_manager());
    if (top && !tk_strcmp(widget_get_prop_str(top, "name", ""), "folder_page") &&
        !window_manager_is_animating(window_manager())) {
        folder_reload_data();
        folder_refresh(top);
        return 0;
    }
    return rn.page ? 8 : 0; /* RET_REPEAT while it closes */
}
static void rn_leave(void) {
    if (rn.edit) {
        rn.edit = 0;
        input_method_request(input_method(), 0);
    }
    navigator_back();
}
static int rn_done(void *ctx, void *event) {
    char text[256], to[1024];
    const char *old = strrchr(rn.from, '/');
    if (!rn.edit || !old || widget_get_text_utf8(rn.edit, text, sizeof text)) text[0] = 0;
    ++old;
    unsigned n = strlen(text);
    while (n && (text[n - 1] == ' ' || text[n - 1] == '.')) text[--n] = 0;
    const char *t = text, *c;
    while (*t == ' ') ++t;
    for (c = t; *c && !has_char("/\\:*?\"<>|", *c); ++c) {}
    if (!*t || !strcmp(t, old)) {
        rn_leave();
        return 0;
    }
    if (*t == '.' || *c) {
        toast("Name Not Allowed");
        return 0;
    }
    if ((unsigned)tk_snprintf(to, sizeof to, "%.*s/%s", (int)(old - 1 - rn.from), rn.from, t) >=
        sizeof to) {
        toast("Name Too Long");
        return 0;
    }
    if (strcasecmp(t, old) && !access(to, 0)) {
        toast("Name Already Used");
        return 0;
    }
    if (rename(rn.from, to)) {
        toast("Couldn't Rename");
        return 0;
    }
    rn_leave();
    timer_add(rn_refresh, (void *)0, 100);
    toast("Renamed");
    return 0;
}
static int rn_title(const void *unused) {
    if (rn.page && st.bar_title) {
        widget_set_text_utf8(st.bar_title, "Rename Folder");
        theme_font(st.bar_title, ROLE_BAR, FONT_ROW);
        widget_invalidate_force(st.bar_title, (void *)0);
    }
    return 0;
}
static void rn_open(const char *path) {
    if (rn.page) return;
    tk_snprintf(rn.from, sizeof rn.from, "%s", path);
    if (!(rn.page = page_open("folderrename_page", rn_closed, page_keyup))) return;
    rn.edit = edit_create(rn.page, "text", 2, 26);
    if (!rn.edit) return;
    t9_name(rn.page, rn.edit, "Rename Folder");
    widget_set_text_utf8(rn.edit, strrchr(rn.from, '/') + 1);
    /* the cursor at the name's end, as a preset's rename (peq_ui.c): a key doesn't replace it */
    widget_set_prop_int(rn.edit, "select_none_when_focused", 1);
    widget_on(rn.edit, EVT_IM_ACTION, rn_done, 0);
    widget_set_focused(rn.edit, 1);
    timer_add(rn_title, (void *)0, 0);
}

/* Deferred so the dialog is never closed under its own click dispatch. */
static int qm_open(const void *unused);

/* New Playlist (edit 0) and Select Playlists… run once the dialog is destroyed, so the Playlists
 * page is on top however its close animates (playlists.c's click acts on the top page only), and
 * from the pass after, so the covers never close inside the dialog's destroy. */
static int qm_edit_run(const void *info) {
    playlists_edit((int)(long)P(info, TIMER_CTX));
    return 0;
}
static int qm_edit_due(void *edit, void *event) {
    timer_add(qm_edit_run, edit, 0);
    return 0;
}

/* The artist an album cover, an album row or an Artists row names (Like Artist); 0 for any other
 * menu, or a record without one. */
static const char *qm_fav_artist(void *r) {
    int an_album = qm.qm_kind == QM_ALBUM || qm.qm_kind == QM_COVERALBUM;
    int an_artist = qm.qm_kind == QM_GROUP && qm.qm_cls < 0xff00 && (qm.qm_cls & 0xf) == 4;
    const char *a = r && (an_album || an_artist) ? P(r, REC_ARTIST) : (const char *)0;
    return a && *a ? a : (const char *)0;
}

static int qm_do(void);
static int qm_run(const void *unused) {
    qm.qm_timer = 0;
    if (!st.qm_dialog) return 0;
    if (qm.qm_action == QA_NEW_PLAYLIST || qm.qm_action == QA_EDIT_PLAYLISTS)
        widget_on(st.qm_dialog, EVT_DESTROY, qm_edit_due,
                  (void *)(long)(qm.qm_action == QA_EDIT_PLAYLISTS));
    qm_close();
    return qm_do();
}
/* The action picked, for the menu's row: the dialog's (qm_run), or Now Playing's More page's with
 * no dialog (qm_playing). */
static int qm_do(void) {
    void *r = qm_record();
    int a = qm.qm_action, cls = qm.qm_kind == QM_COVERFLOW ? 0xf001 : (int)qm.qm_cls;
    unsigned aid = r ? qm_album_id(r) : 0; /* an album's own Favourites and Rate */
    if (r && qm.qm_kind == QM_PLAYLIST && (a == QA_FAV || a == QA_UNFAV)) {
        int on = playlist_like(*qm.qm_name ? qm.qm_name : P(r, REC_NAME));
        toast(on > 0 ? "Added to Liked Playlists" : on ? "Couldn't Like This Playlist" : "Removed From Liked Playlists");
    } else if (a == QA_SAVE_QUEUE) {
        qm_save_queue();
    } else if (r && (a == QA_LIKE_ARTIST || a == QA_UNLIKE_ARTIST)) {
        artist_like(qm_fav_artist(r));
    } else if (r && a == QA_MIX && I(r, REC_TYPE) != 8 && qm.qm_kind != QM_PLAYING && qm.qm_kind != QM_QUEUE) {
        /* an album, artist or genre row: a mix from one of its songs, picked at random */
        void *tracks = qm_collect(r);
        unsigned k = tracks ? deque_size(tracks) : 0;
        if (k)
            mix_start(deque_at(tracks, rand_below(k)), 0);
        else
            toast("Mix Not Available");
        if (tracks) deque_destroy(tracks);
    } else if (r && a == QA_MIX) {
        /* the playing song plays on; any other row's song starts now */
        mix_start(r, qm.qm_kind == QM_PLAYING ||
                         (qm.qm_kind == QM_QUEUE && st.qm_idx == (unsigned)MCL_AT));
    } else if (r && a == QA_LOCKPIC) {
        lockscreen_use(P(r, REC_PATH));
    } else if (r && a == QA_DELETE) {
        struct {
            int kind, ms;
            char text[0x400];
        } prompt = { 1, 0, "Delete File?\nThis cannot be undone." };
        char path[1024];
        tk_snprintf(path, sizeof path, "%s", (const char *)P(r, REC_PATH));
        confirm_danger = 1;
        int yes = navigator_to_with_context("dialog/confirminfo_dialog", &prompt) == 10;
        confirm_danger = 0;
        if (yes) {
            if (unlink(path))
                toast("Couldn't Delete");
            else {
                folder_reload_data();
                folder_refresh(window_manager_get_top_window(window_manager()));
                toast("Deleted");
            }
        }
    } else if (r && a >= 100) {
        if (!playback_set(qm.qm_choice - 1, a - 100)) toast("Couldn't Change Queue");
        qm.qm_choice = 0;
    } else if (r && a == QA_PLAY_FOLDER) {
        /* its songs, subfolders' too, in Files' order, from the first, in place of the queue */
        void *add = qm_collect(r);
        if (add && deque_size(add) && !check_forbid_play_no_headset(0)) {
            play_folder(add, 0, 0xf001);
            playback_set(0, 0); /* Shuffle: Off, so they play in order */
        } else if (add && !deque_size(add))
            toast("No Songs in This Folder");
        if (add) deque_destroy(add);
    } else if (r && a == QA_RENAME) {
        char path[1024];
        if (folder_path(r, path)) rn_open(path);
    } else if (r && a == QA_RMDIR) {
        char path[1024];
        struct {
            int kind, ms;
            char text[0x400];
        } prompt = { 1, 0, "Delete Folder?\nAll files in this folder will be deleted. This cannot be undone." };
        if (!folder_path(r, path)) {
            toast("Couldn't Delete");
            return 0;
        }
        confirm_danger = 1;
        int yes = navigator_to_with_context("dialog/confirminfo_dialog", &prompt) == 10;
        confirm_danger = 0;
        if (yes) {
            ringnav_wdt_long();
            remove_file(path);
            folder_reload_data();
            folder_refresh(window_manager_get_top_window(window_manager()));
            toast(access(path, 0) ? "Deleted" : "Couldn't Delete");
        }
    } else if (r && qm.qm_kind == QM_QUEUE && a == QA_MOVE) {
        if (!up_next_move(st.qm_idx)) toast("Queue Changed");
    } else if (r && qm.qm_kind == QM_QUEUE && a == QA_REMOVE) {
        queue_remove_ask(st.qm_idx);
    } else if (r && qm.qm_kind == QM_QUEUE && a == QA_NEXT) {
        /* plays next: a shuffle's Play Next list, an ordered queue's row after the playing one */
        int done = playback_advanced() ? playback_move(st.qm_idx) >= 0 : un_play_next(st.qm_idx);
        un_refresh(un_now() + 1);
        if (!done) toast("Couldn't Change Queue");
    } else if (r && a == QA_CHAPTERS) {
        chapters_open(r);
    } else if (r && a == QA_QUEUE) {
        /* A shuffle's play order is not the list's: ours (Up Next). A Play Next stock's Shuffle was
         * holding (ringnav_shuffle) goes first in it, as advanced play has no forced pick. */
        /* Q2 Core 1.1: Up Next in every mode (upnext.c), not stock's playerqueue_page */
        if (playback_listable()) {
            void *queue = P(mcl_pdeqplaylist, 0);
            unsigned at = st.qm_forced - 1;
            st.qm_forced = 0;
            if (queue && at < deque_size(queue) &&
                rec_hash(deque_at(queue, at)) == st.qm_forced_hash)
                playback_move(at);
        }
        up_next(page_keyup);
    } else if (a == QA_MORE && qm.qm_kind == QM_PLAYLIST) {
        if (r) navigator_to_with_context("localmusic/playlistsmore_page", (void *)(long)st.qm_idx);
    } else if (a == QA_NEW_PLAYLIST || a == QA_EDIT_PLAYLISTS) {
        /* the page's own, not the playlist's: qm_edit_due */
    } else if (a == QA_MORE) {
        void *more = np_more(); /* clicked as a tap would, so stock's own handler opens it */
        char click[0x30];
        if (more)
            stock_dispatch_trampoline(more, pointer_event_init(click, EVT_CLICK, more, 0, 0));
    } else if (r && (a == QA_NEXT_GROUP || a == QA_PREV_GROUP)) {
        if (!playback_group_skip(a == QA_NEXT_GROUP)) toast("Not Available");
    } else if (aid && a == QA_RATE) {
        rate_show(window_manager_get_top_window(window_manager()), rate_kept(1, aid), aid);
    } else if (aid && (a == QA_FAV || a == QA_UNFAV)) {
        if (rate_saved(rate_keep(1, aid, a == QA_FAV ? 5 : 0))) rate_album_favs(r, a == QA_FAV);
    } else if (r && a == QA_RATE) {
        rate_open();
    } else if (r && a >= QA_ADV_SHUFFLE && a <= QA_GROUP) {
        qm.qm_choice = a - QA_ADV_SHUFFLE + 1;
        qm_open(0);
    } else if (r && a == QA_FAV) { /* tags a folder file as batch-select's Add to My Fav does */
        qm_select();
        batch_add_file(cls, 0xf00a, qm_list(), P(p_vector_select_record, 0), 0);
        ratings_copy_due();
        fav_told(r, 1);
    } else if (a == QA_REPAIR_PLAYLIST && r) {
        repair_playlist(window_manager_get_top_window(window_manager()), I(r, REC_DISC));
    } else if (r && (a == QA_UNFAV || a == QA_FORGET)) {
        deleteMusicFromFav(r);
        likes_changed();
        ratings_copy_due();
        fav_told(r, 0);
        if (cls == 0xf00a) {
            void *top = window_manager_get_top_window(window_manager());
            g_delete_flag = 1; /* Liked Songs loads its list again, as Now Playing's heart (0x54061c) */
            /* Q2 Core 1.9.0: now, for the menu's page is already back in front */
            if (top && !tk_strcmp(widget_get_prop_str(top, "name", ""), "allmusic_page")) {
                void *w = surface_under(top, (void *)0, (void *)0, 1);
                int at = w ? widget_get_prop_int(w, SEL, -1) : -1, n = w ? widget_get_prop_int(w, COUNT, 0) - 1 : 0;
                ((int (*)(void *, void *))ALLMUSIC_FRONT)(top, (void *)0);
                /* the highlight stays where it was, on the song that moved up */
                w = surface_under(top, (void *)0, (void *)0, 1);
                if (w && at >= 0 && n > 0) ringnav_select(w, at < n ? at : n - 1, n);
            }
        }
    } else if (r && a == QA_PLAYLIST) { /* the playlist page's add mode adds the selected row */
        qm_select();
        navigator_to_with_context(
            "localmusic/playlist_page",
            (void *)(long)((qm.qm_kind == QM_PLAYING || qm.qm_kind == QM_QUEUE ? 0x20000
                                                                                : 0x10000) |
                           cls));
        if (qm.qm_kind == QM_PLAYING || qm.qm_kind == QM_QUEUE) {
            void *top = window_manager_get_top_window(window_manager());
            if (!tk_strcmp(widget_get_prop_str(top, "name", ""), "playlist_page")) {
                st.qm_playlist = top;
                qm_playlist_bind(top, 0, qm_playlist_pick);
                widget_on(top, EVT_DESTROY, qm_playlist_gone, top);
            }
        }
    } else if (r && a == QA_RESUME) { /* the list's songs from the chapter; the poll seeks */
        int at = 0, off = 0;
        void *list = qm_list(), *t = book_place(list, r, &at, &off), *songs;
        if (t && (songs = _create_deque("stSongInfo"))) {
            deque_init(songs);
            for (unsigned i = 0; i < deque_size(list); i++)
                if (I(deque_at(list, i), REC_TYPE) == 8) _deque_push_back(songs, deque_at(list, i));
            st.rs_go_key = listen_key(t);
            st.rs_go = off;
            st.rs_go_at = (unsigned)time_now_ms();
            play_folder(songs, at, 0xf001);
            deque_destroy(songs);
        } else
            toast("Couldn't Change Queue");
    } else if (r && a == QA_FOLDER) {
        st.go_layer = song_folder(r, st.go_folder);
        go_song(P(r, REC_PATH)); /* Q2 Core 1.3.0: the folder opens on the song's own row */
        if (st.go_layer)
            navigator_to("folder_page"); /* its init, ringnav_folder, opens there */
        else
            toast("Folder Not Found");
        st.go_layer = 0; /* never left for a later Folder visit */
    } else if (r && a >= QA_ALBUM)
        qm_goto(r, a == QA_ALBUM);
    else {
        void *add = r ? qm_collect(r) : (void *)0;
        if (!add || !(a == QA_SHUFFLE ? shuffle_play(add) : qm_apply(add, a == QA_NEXT)))
            toast("Couldn't Change Queue");
        if (add) deque_destroy(add);
    }
    return 0;
}

/* Touch and centre both arrive as the row's click; the first one wins. */
static int qm_pick(void *action, void *event) {
    if (st.qm_dialog && !qm.qm_timer) {
        qm.qm_action = (int)(long)action;
        qm.qm_timer = timer_add(qm_run, (void *)0, 0);
    }
    return 0;
}

/* Deferred out of the long-press dispatch. The sortselect init is synchronous and non-modal
 * (it clears to_modal), so the dialog is the top window once navigator_to returns. */
/* Hold menu rows: stock sortselect's list is 210, so three whole rows and the reading margin
 * (SCROLL_MARGIN) show at every scroll, never a half row under the title. */
#define QM_ROW 66
/* The menu's panel (neo_pages.c neo_hold_paint): 259 wide in the middle of the screen, a head of the name (stock's
 * title label gives it) and who it is by, then five rows at most, past them it scrolls. */
#define HOLD_X 58
#define HOLD_W 259
#define HOLD_ROWS 5
static void hold_by(void *dialog, const char *s) { widget_set_prop_str(dialog, "_by", s ? s : ""); }
static void hold_open(void *dialog, int n) {
    void *nav = widget_lookup(dialog, "view_navbar", 1), *list = widget_lookup(dialog, "list_view", 1);
    if (!nav || !list) return;
    int row = theme()->page_row, rows = n < HOLD_ROWS ? n : HOLD_ROWS,
        head = *widget_get_prop_str(dialog, "_by", "") ? 64 : 46, y = (321 - head - rows * row - 10) / 2;
    widget_set_prop_str(dialog, "highlight", "");
    widget_set_prop_int(dialog, "style:normal:bg_color", 0);
    widget_set_prop_int(nav, "style:normal:bg_color", 0);
    widget_move_resize(nav, HOLD_X, y, HOLD_W, head);
    widget_set_visible(widget_lookup(nav, "img_return", 1), 0, 0);
    widget_set_visible(widget_lookup(nav, "scrlabel_title", 1), 0, 0);
    widget_set_prop_int(list, "style:normal:bg_color", 0);
    widget_move_resize(list, HOLD_X, y + head, HOLD_W, rows * row);
    widget_set_prop_str(widget_lookup(list, "scroll_view", 1), "self_layout",
                        "default(x=0,y=0,w=100%,h=100%)");
}
/* Songs' sort bars open stock's own sort window (localmusic_songs_sort_on_click): dressed as the
 * hold menu's panel once stock has built its rows (Q2 Core 1.4.4: no screen in
 * Shanling's look). Its rows, ticks and clicks stay stock's, so the sort works as before; the words
 * go to Title Case. */
static void qm_title(void *dialog, const char *s);
static int sort_gone(void *dialog, void *event) {
    (void)event;
    if (st.qm_dialog == dialog) st.qm_dialog = (void *)0;
    return 0;
}
static void sort_title_case(void *label) {
    char s[64];
    *s = 0;
    widget_get_text_utf8(label, s, sizeof s);
    /* "Time added (descending)" is wider than the panel, and no plain words */
    if (strstr(s, "(desc")) tk_snprintf(s, sizeof s, "Newest First");
    if (strstr(s, "(asc")) tk_snprintf(s, sizeof s, "Oldest First");
    for (int i = 0, start = 1; s[i]; ++i) {
        if (start && s[i] >= 'a' && s[i] <= 'z') s[i] = (char)(s[i] - 32);
        start = s[i] == ' ' || s[i] == '(';
    }
    widget_set_text_utf8(label, s);
}
static int sort_dress_run(const void *info) {
    static const char *const states[] = { "normal", "pressed", "over", "focused", "selected" };
    (void)info;
    void *dialog = window_manager_get_top_window(window_manager());
    if (!dialog || st.qm_dialog || !dialogs_painted() ||
        tk_strcmp(widget_get_prop_str(dialog, "name", ""), "sortselect_dialog"))
        return 0;
    void *view = widget_lookup(dialog, "scroll_view", 1);
    if (!view) return 0;
    int row = theme()->page_row;
    unsigned n = widget_count_children(view);
    char key[48];
    for (unsigned i = 0; i < n; ++i) {
        void *item = widget_get_child(view, i),
             *btn = widget_count_children(item) ? widget_get_child(item, 0) : (void *)0;
        widget_set_prop_int(item, "style:normal:bg_color", 0);
        widget_move_resize(item, 0, (int)i * row, HOLD_W, row);
        if (!btn) continue;
        widget_move_resize(btn, 0, 0, HOLD_W, row);
        for (unsigned k = 0; k < sizeof states / sizeof *states; ++k) {
            tk_snprintf(key, sizeof key, "style:%s:bg_color", states[k]);
            widget_set_prop_int(btn, key, 0);
            tk_snprintf(key, sizeof key, "style:%s:bg_image", states[k]);
            widget_set_prop_str(btn, key, "");
        }
        for (unsigned c = 0, m = widget_count_children(btn); c < m; ++c) {
            void *w = widget_get_child(btn, c);
            if (!tk_strcmp(widget_get_type(w), "hscroll_label")) {
                widget_move_resize(w, 24, 0, 187, row);
                theme_font(w, ROLE_TITLE, FONT_ROW);
                sort_title_case(w);
            } else
                widget_move_resize(w, HOLD_W - 35, 0, 24, row);
        }
    }
    widget_set_prop_int(view, "virtual_h", (int)n * row);
    qm_title(dialog, "Sort By");
    hold_open(dialog, (int)n);
    st.qm_dialog = dialog;
    widget_on(dialog, EVT_DESTROY, sort_gone, dialog);
    widget_invalidate_force(dialog, (void *)0);
    return 0;
}
/* From navigation.c's ui load, as stock's sort window loads: after its init, at the next pass. */
void sort_dress(void) { timer_add(sort_dress_run, (void *)0, 0); }
/* A row's label, in the lists' face. */
static void hold_label(void *item, void *label) {
    widget_set_prop_int(item, "style:normal:bg_color", 0);
    char s[128] = "";
    widget_move_resize(label, 24, 0, 209, theme()->page_row);
    theme_font(label, ROLE_TITLE, FONT_ROW);
    widget_get_text_utf8(label, s, sizeof s);
    if (!strncmp(s, "Delete", 6) || !strncmp(s, "Remove", 6)) { /* it takes something away */
        neo_red_row(label);
        widget_set_prop_int(item, "_red", 1);
    }
}
/* The title loops, as Now Playing's; stock's sortselect title doesn't. Its holds at its start and
 * end are every label's (ringnav_hscroll_start, ringnav_hscroll_lull). */
static void qm_title(void *dialog, const char *s) {
    void *title = widget_lookup(dialog, "scrlabel_title", 1);
    widget_set_prop_int(title, "loop", 1);
    widget_set_text_utf8(title, s);
}
static int qm_open(const void *unused) {
    qm.qm_timer = 0;
    void *wm = window_manager(), *page = window_manager_get_top_window(wm);
    void *r = usable() && !window_manager_is_animating(wm) ? qm_record() : (void *)0;
    if (!r) return 0;
    navigator_to("dialog/sortselect_dialog");
    void *dialog = window_manager_get_top_window(wm);
    if (dialog == page) return 0;
    if (tk_strcmp(widget_get_prop_str(dialog, "name", ""), "sortselect_dialog")) {
        window_close(dialog);
        return 0;
    }
    /* The Play hold is a button, as Centre and Return: it ends a click's touch hiding
     * (hide_outline). A choice opens from a row's click, which may be a tap. */
    if (!qm.qm_choice) st.touch_mode = 0;
    void *back = widget_lookup(dialog, "img_return", 1),
         *view = widget_lookup(dialog, "scroll_view", 1);
    widget_off_by_func(dialog, EVT_KEY_UP, (void *)SORTSELECT_KEYUP, dialog);
    widget_off_by_func(back, EVT_CLICK, (void *)SORTSELECT_CLOSE, dialog);
    widget_on(dialog, EVT_KEY_UP, qm_back, dialog);
    widget_on(back, EVT_CLICK, qm_back, dialog);
    widget_on(dialog, EVT_DESTROY, qm_gone, dialog);
    widget_set_prop_int(dialog, "_glass", page == st.np_win);
    if (qm.qm_choice) {
        /* stock's play modes, its category named as Group by sets it (album or folder) */
        static const char *const shuffle[2][5] = {
            { "Off", "All Songs", "Songs in Album", "Albums", "Albums and Songs" },
            { "Off", "All Songs", "Songs in Folder", "Folders", "Folders and Songs" }
        };
        static const char *const repeat[2][6] = { { "Play One Song", "Play One Album", "Play All",
                                                    "Repeat Song", "Repeat Album", "Repeat All" },
                                                  { "Play One Song", "Play One Folder", "Play All",
                                                    "Repeat Song", "Repeat Folder",
                                                    "Repeat All" } };
        static const char *const groups[] = { "Album", "Folder" };
        int kind = qm.qm_choice - 1,
            count = kind == 0   ? 5
                    : kind == 1 ? 6
                                : 2,
            folder = playback_option(2);
        const char *const *names = kind == 0   ? shuffle[folder]
                                   : kind == 1 ? repeat[folder]
                                               : groups;
        qm_title(dialog, kind == 0 ? "Shuffle" : kind == 1 ? "Repeat" : "Group by");
        widget_destroy_children(view);
        int painted = dialogs_painted(), row = painted ? theme()->page_row : QM_ROW,
            w = painted ? HOLD_W : 375;
        for (int i = 0; i < count; ++i) {
            void *item = list_item_create(view, 0, i * row, w, row);
            widget_use_style(item, "s_listitem_black");
            void *label = hscroll_label_create(item, 30, 0, 310, row);
            widget_use_style(label, "s_scrlabel_white24l");
            widget_set_text_utf8(label, names[i]);
            if (painted) hold_label(item, label), widget_resize(label, 187, row);
            if (i == playback_option(kind))
                image_base_set_image(image_create(item, w - 35, 0, 24, row), "select");
            widget_on(item, EVT_CLICK, qm_pick, (void *)(long)(100 + i));
        }
        widget_set_prop_int(view, "virtual_h", count * row);
        if (painted) hold_open(dialog, count);
        st.qm_dialog = dialog;
        ringnav_select(view, playback_option(kind), count);
        return 0;
    }
    unsigned cls = qm.qm_cls;
    int song = qm.qm_kind == QM_SONG || qm.qm_kind == QM_COVERFLOW || qm.qm_kind == QM_PLAYING ||
               qm.qm_kind == QM_QUEUE || qm.qm_kind == QM_SEARCH;
    const char *album = P(r, REC_ALBUM), *artist = P(r, REC_ARTIST);
    /* a song by its title: the player's parse names a folder play's untagged record */
    char name[512];
    const char *tag = song ? now_tag(r, REC_TITLE) : (void *)0;
    const char *title = (qm.qm_kind == QM_ALBUM || qm.qm_kind == QM_COVERALBUM) ? album
                        : qm.qm_kind == QM_GROUP ? P(r, qm_by[(cls & 0xf) - 4])
                        : tag && *tag            ? tag
                        : song                   ? track_name(name, sizeof name, r)
                                                 : P(r, REC_NAME);
    if (qm.qm_kind == QM_PLAYLIST && *qm.qm_name) title = qm.qm_name;
    const char *file_by = 0, *file = qm.qm_kind == QM_SONG ? neo_files_tag(r, &file_by) : 0; /* Files' song */
    if (file) title = file;
    qm_title(dialog, title ? title : "");
    const char *by = song ? now_tag(r, REC_ARTIST) : qm.qm_kind == QM_ALBUM || qm.qm_kind == QM_COVERALBUM ? artist : 0;
    hold_by(dialog, file ? file_by : by && *by ? by : song ? artist : 0);
    widget_destroy_children(view);
    /* Songs favourite, as stock's heart, and go to their album and artist; collections shuffle.
     * Go to is left out where its single-instance page is already open, or the album is the page.
     */
    unsigned char acts[20], n = 0;
    int in_files = !tk_strcmp(widget_get_prop_str(page, "name", ""), "folder_page");
    /* Shuffle Albums/Folders only: skipping the group comes first */
    int group_first = qm.qm_kind == QM_PLAYING && playback_option(0) >= 3;
    /* Rate (the heart's hold) follows Next/Previous album */
    if (group_first) acts[n++] = QA_NEXT_GROUP, acts[n++] = QA_PREV_GROUP;
    int at, off; /* a spoken CUE book's saved place, from any of its tracks */
    if (qm.qm_kind == QM_SONG && book_place(qm_list(), r, &at, &off)) acts[n++] = QA_RESUME;
    unsigned aid = 0;
    int album_hearts = 0;
    if (qm.qm_kind == QM_SONG && cls == 0xf00a && song_missing(r)) {
        acts[n++] = QA_FORGET;
        goto rows;
    }
    if (qm.qm_kind == QM_FILE) { /* no song: its own two */
        const char *path = P(r, REC_PATH);
        if (path && photo_ext(strrchr(path, '.'))) acts[n++] = QA_LOCKPIC;
        acts[n++] = QA_DELETE;
        goto rows;
    }
    if (qm.qm_kind == QM_FOLDER && qm.qm_folder_menu) { /* Centre's, in Files */
        acts[n++] = QA_PLAY_FOLDER;
        acts[n++] = QA_ADD;
        acts[n++] = QA_RENAME;
        acts[n++] = QA_RMDIR;
        goto rows;
    }
    if (qm.qm_kind == QM_QUEUE) { /* a song's own options, and the queue's */
        int now = st.qm_idx == (unsigned)MCL_AT; /* never Play Next or Remove: it plays */
        if (!now) acts[n++] = QA_NEXT;
        acts[n++] = QA_MIX;
        acts[n++] = QA_MOVE; /* 1.2.8: the playing track moves too */
        acts[n++] = checkFavExist(r) ? QA_UNFAV : QA_FAV;
        acts[n++] = QA_PLAYLIST;
        if (album && *album && !navigator_window_is_exist("artistinfo_page")) acts[n++] = QA_ALBUM;
        if (artist && *artist && !navigator_window_is_exist("artistinfo_page"))
            acts[n++] = QA_ARTIST;
        if (!now) acts[n++] = QA_REMOVE;
        goto rows;
    }
    if (qm.qm_kind == QM_SEARCH) { /* Q2 Core 1.3.9: a found song's own five */
        acts[n++] = QA_NEXT;
        acts[n++] = QA_ADD;
        acts[n++] = QA_MIX;
        if (album && *album && !navigator_window_is_exist("artistinfo_page")) acts[n++] = QA_ALBUM;
        if (artist && *artist && !navigator_window_is_exist("artistinfo_page"))
            acts[n++] = QA_ARTIST;
        goto rows;
    }
    acts[n++] = QA_NEXT;
    acts[n++] = QA_ADD;
    if (song) acts[n++] = QA_MIX; /* Q2 Core 1.3.9: any song starts a mix */
    if (qm.qm_kind == QM_PLAYING) {
        if (chapter_file(r)) acts[n++] = QA_CHAPTERS;
        acts[n++] = QA_QUEUE;
        acts[n++] = QA_SAVE_QUEUE;
    }
    int an_album = qm.qm_kind == QM_ALBUM || qm.qm_kind == QM_COVERALBUM;
    if (!song && !an_album) acts[n++] = QA_SHUFFLE;
    /* Q2 Core 1.4.3: an album's, artist's or genre's Start Mix, from one of its songs (qm_do) */
    if (!song && qm.qm_kind != QM_PLAYLIST && qm.qm_kind != QM_FILE) acts[n++] = QA_MIX;
    if (song) acts[n++] = checkFavExist(r) ? QA_UNFAV : QA_FAV;
    /* an album's own hearts, 5 its favourite */
    aid = song ? 0 : qm_album_id(r);
    album_hearts = aid ? rate_kept(1, aid) : 0;
    if (aid) acts[n++] = album_hearts == 5 ? QA_UNFAV : QA_FAV;
    /* Q2 Core 1.4.5: an album's artist, or an artist row's, is liked here (a
     * song's menu has enough already) */
    const char *fa = qm_fav_artist(r);
    if (fa) acts[n++] = artist_liked(fa) ? QA_UNLIKE_ARTIST : QA_LIKE_ARTIST;
    if (qm.qm_kind < QM_COVERFLOW || qm.qm_kind == QM_PLAYING) acts[n++] = QA_PLAYLIST;
    int hidden = 0; /* Q2 Pod hid Go to for a card app's song; Q2 Core has none */
    if ((qm.qm_kind == QM_SONG || qm.qm_kind == QM_PLAYING) && album && *album && !hidden &&
        (cls & 0xfff0) != 0xff10 && !navigator_window_is_exist("playerjumpinfo_page") &&
        !coverflow_shows_album(r))
        acts[n++] = QA_ALBUM;
    if (song && artist && *artist && !hidden &&
        !navigator_window_is_exist("artistinfo_page"))
        acts[n++] = QA_ARTIST;
    /* ponytail: hidden while a folder_page is open (as Go to's single-instance pages), so a folder
     * play's Now Playing has none; Back reaches that folder_page instead. */
    /* Q2 Core 1.3.0 (from a song in the Library there was no way to its file, to delete
     * it): Go to Folder is back, as before 1.1.0; Files' own hold menu has Delete. */
    if (song && !navigator_window_is_exist("folder_page") && song_folder(r, st.go_folder))
        acts[n++] = QA_FOLDER;
    if (qm.qm_kind == QM_PLAYING) {
        acts[n++] = QA_ADV_SHUFFLE;
        acts[n++] = QA_REPEAT;
        acts[n++] = QA_GROUP;
    }
    if (qm.qm_kind == QM_PLAYLIST) {
        acts[n++] = playlist_liked(*qm.qm_name ? qm.qm_name : P(r, REC_NAME)) ? QA_UNFAV : QA_FAV;
        if (I(r, REC_DISC) >= 0 && I(r, REC_DISC) <= 100) acts[n++] = QA_REPAIR_PLAYLIST;
        acts[n++] = QA_MORE; /* its dots' page */
    }
    if (qm.qm_kind == QM_SONG && in_files) acts[n++] = QA_DELETE;
    /* the list's own rows, which its covers hide: Select Playlists… is Classic's select mode; a
     * toolbar's page edits from its toolbar */
    if (qm.qm_kind == QM_PLAYLIST && coverflow_playlist(page)) {
        acts[n++] = QA_NEW_PLAYLIST;
        if (!geom_val(V_TOOLBAR)) acts[n++] = QA_EDIT_PLAYLISTS;
    }
rows:;
    static const char *const rows[] = { "Play Next",
                                        "Add to Queue",
                                        "Shuffle",
                                        "Like",
                                        "Unlike",
                                        "Save to Playlist",
                                        "Go to Album",
                                        "Go to Artist",
                                        "Shuffle",
                                        "Repeat",
                                        "Group by",
                                        "Next Album",
                                        "Previous Album",
                                        "Rate",
                                        "Resume",
                                        "Up Next",
                                        "Go to Folder",
                                        "Chapters",
                                        "More…",
                                        "New Playlist",
                                        "Select Playlists…",
                                        "Use as Wallpaper",
                                        "Delete",
                                        "Move",
                                        "Remove from Up Next",
                                        "Play Folder",
                                        "Rename",
                                        "Delete",
                                        "Start Mix",
                                        "Save Queue as Playlist",
                                        "Like Artist",
                                        "Unlike Artist",
                                        "Unlike",
                                        "Repair Playlist" };
    char rated[32];
    /* stock sortselect row styles */
    int painted = dialogs_painted(), pitch = painted ? theme()->page_row : QM_ROW;
    for (int i = 0; i < n; ++i) {
        void *item = list_item_create(view, 0, i * pitch, painted ? HOLD_W : 375, pitch);
        widget_use_style(item, "s_listitem_black");
        void *label = hscroll_label_create(item, 30, 0, 266, pitch);
        widget_use_style(label, "s_scrlabel_white24l");
        if (acts[i] == QA_RATE) {
            int h = aid ? album_hearts : checkFavExist(r) ? 5 : rate_kept(0, listen_key(r));
            const char *row = aid ? "Rate Album" : "Rate";
            char hs[16];
            tk_snprintf(rated, sizeof rated, h ? "%s  %s" : "%s", row, hearts_text(hs, h));
        }
        widget_set_text_utf8(label,
                             acts[i] == QA_RATE ? rated
                             : acts[i] == QA_GROUP
                                 ? (playback_option(2) ? "Group by: Folder" : "Group by: Album")
                             : acts[i] == QA_NEXT_GROUP && playback_option(2) ? "Next Folder"
                             : acts[i] == QA_PREV_GROUP && playback_option(2) ? "Previous Folder"
                                                                              : rows[acts[i] - 1]);
        if (painted) hold_label(item, label);
        widget_on(item, EVT_CLICK, qm_pick, (void *)(long)acts[i]);
    }
    widget_set_prop_int(view, "virtual_h", n * pitch);
    if (painted) hold_open(dialog, n);
    st.qm_dialog = dialog;
    return 0;
}

/* Now Playing's More page's rows (np_more.c): 0 Save to Playlist, 1 Go to Album, 2 Go to Artist, 3 Up
 * Next, 4 Start Mix, for the playing song, as the hold menu's. 0 when the queue is not a local one or a menu is
 * up. */
int qm_playing(int what) {
    static const unsigned char acts[] = { QA_PLAYLIST, QA_ALBUM, QA_ARTIST, QA_QUEUE, QA_MIX };
    unsigned at, n, type = (unsigned)MCL(MCL_TYPE);
    void *r = queue_now(&at, &n), *q = P(mcl_pdeqplaylist, 0);
    if (!r || st.qm_dialog || qm.qm_timer || st.qm_playlist || what < 0 || what > 4 ||
        (type != 1 && (type & 0xf000) != 0xf000) || airplayGetFlag() == 2)
        return 0;
    const char *tag = what == 1 ? P(r, REC_ALBUM) : what == 2 ? P(r, REC_ARTIST) : "x";
    if (!tag || !*tag) return 0;
    qm.qm_choice = 0;
    qm.qm_kind = QM_PLAYING;
    qm.qm_cls = 0xf001;
    qm.qm_queue = q;
    st.qm_idx = at;
    st.qm_rows = n;
    qm.qm_hash = rec_hash(r);
    qm.qm_queue_hash = queue_hash(q);
    qm.qm_action = acts[what];
    int fades = what >= 1 && what <= 3; /* Cover Flow and Up Next: into them and back (np_fade.c) */
    if (fades) np_fade_keep();
    qm_do();
    if (fades) np_fade_show(0);
    return 1;
}

/* A playlist's hold, from its row or its cover: the list's own menu, at its index in the live list
 * (p_deque_playlist), which its More page takes. A cover's title is the name the covers show: the
 * live list keeps a renamed one's old name until its page is on top again. */
static int qm_list_hold(unsigned at, char *key, void *cover) {
    void *lists = P(p_deque_playlist, 0);
    void *r = lists && at < deque_size(lists) ? deque_at(lists, at) : 0;
    if (!key || !r || !(qm.qm_timer = timer_add(qm_open, (void *)0, 0))) return 0;
    qm.qm_kind = QM_PLAYLIST;
    const char *name = cover ? P(cover, REC_TITLE) : 0;
    tk_snprintf(qm.qm_name, sizeof qm.qm_name, "%s", name ? name : "");
    qm.qm_cls = 0xf001; /* its songs load as a song list, as Shuffle's (play_folder) */
    st.qm_idx = at;
    st.qm_rows = deque_size(lists);
    qm.qm_hash = rec_hash(r);
    st.qm_press = *(unsigned long long *)(key + INPUT_KEY_TIME);
    drop_input();
    return 1;
}

/* The hold: the same gates and row as a centre press, over the stock showlist or Coverflow's
 * own tracks (row count checked), or the album at the centre of Coverflow's covers. Everything
 * else stays stock. */
static int qm_centre;
/* The held key's entry in the window manager's key states: Play/Pause's, or Centre's. */
static char *hold_key(void) {
    char *s = qm_centre ? window_manager_get_input_device_status(window_manager()) : (char *)0;
    for (int i = 0; s && i < INPUT_KEY_COUNT; ++i)
        if (I(s, INPUT_KEYS + i * INPUT_KEY_SIZE) == KEY_CENTER)
            return s + INPUT_KEYS + i * INPUT_KEY_SIZE;
    return play_key();
}
int qm_hold(void);
/* Centre held on an Up Next row (navigation.c centre_long): that track's menu (QM_QUEUE). */
int qm_hold_queue(void *top) {
    unsigned row = 0;
    int at = un_at(top, &row);
    void *q = P(mcl_pdeqplaylist, 0);
    qm_centre = 1;
    char *key = hold_key();
    qm_centre = 0;
    if (at < 0 || !q || (unsigned)at >= deque_size(q) || st.qm_dialog || qm.qm_timer ||
        st.qm_playlist || !key || !(qm.qm_timer = timer_add(qm_open, (void *)0, 0)))
        return 0;
    qm.qm_choice = 0;
    qm.qm_kind = QM_QUEUE;
    qm.qm_cls = 0xf001;
    qm.qm_queue = q;
    st.qm_idx = (unsigned)at;
    st.qm_rows = deque_size(q);
    qm.qm_hash = rec_hash(deque_at(q, (unsigned)at));
    qm.qm_queue_hash = queue_hash(q);
    st.qm_press = *(unsigned long long *)(key + INPUT_KEY_TIME);
    drop_input();
    return 1;
}
/* Centre held on a Search result's song (navigation.c centre_long; Q2 Core 1.3.9, so a found song
 * can start a mix): Play Next, Add to Queue, Start Mix, Go to Album, Go to Artist. */
int qm_hold_search(void *top) {
    unsigned rows = 0;
    int at = search_song_at(top, &rows);
    void *songs = search_songs();
    qm_centre = 1;
    char *key = hold_key();
    qm_centre = 0;
    if (at < 0 || !songs || st.qm_dialog || qm.qm_timer || st.qm_playlist || !key ||
        !(qm.qm_timer = timer_add(qm_open, (void *)0, 0)))
        return 0;
    qm.qm_choice = 0;
    qm.qm_folder_menu = 0;
    qm.qm_kind = QM_SEARCH;
    qm.qm_cls = 0xf001;
    st.qm_idx = (unsigned)at;
    st.qm_rows = rows;
    qm.qm_hash = rec_hash(deque_at(songs, (unsigned)at));
    st.qm_press = *(unsigned long long *)(key + INPUT_KEY_TIME);
    drop_input();
    return 1;
}
/* Centre held on a row (navigation.c centre_long): the same menu, for a song or an album only. */
int qm_hold_centre(void) {
    void *top = window_manager_get_top_window(window_manager());
    if (top && !tk_strcmp(widget_get_prop_str(top, "name", ""), "playing_page")) return 0;
    qm_centre = 1;
    int opened = qm_hold();
    qm_centre = 0;
    if (opened && qm.qm_kind == QM_FOLDER) qm.qm_folder_menu = 1; /* Files' folder: its own four */
    if (opened && qm.qm_kind != QM_SONG && qm.qm_kind != QM_ALBUM && qm.qm_kind != QM_COVERFLOW &&
        qm.qm_kind != QM_COVERALBUM && qm.qm_kind != QM_FILE &&
        qm.qm_kind != QM_FOLDER) { /* a playlist's, an artist's: Play/Pause's hold */
        timer_remove(qm.qm_timer);
        qm.qm_timer = 0;
        return 0;
    }
    return opened;
}
int qm_hold(void) {
    qm.qm_choice = 0;
    qm.qm_folder_menu = 0;
    void *wm = window_manager(), *top = window_manager_get_top_window(wm);
    const char *name = top ? widget_get_prop_str(top, "name", "") : "";
    int playing = !tk_strcmp(name, "playing_page");
    if (st.rate_on && top == st.rate_on) { /* the picker's: the hold and its release do nothing */
        char *key = hold_key();
        if (key) st.qm_press = *(unsigned long long *)(key + INPUT_KEY_TIME);
        drop_input();
        return 1;
    }
    if (st.qm_dialog || qm.qm_timer || st.qm_playlist || !usable() ||
        (!playing && !allowed_top(top)) || window_manager_is_animating(wm) || pointer_down() ||
        airplayGetFlag() == 2 || g_navbar_status)
        return 0;
    if (playing) {
        unsigned at, n, type = (unsigned)MCL(MCL_TYPE);
        void *r = queue_now(&at, &n), *q = P(mcl_pdeqplaylist, 0);
        char *key = hold_key();
        if (!r || !key || (type != 1 && (type & 0xf000) != 0xf000) ||
            !(qm.qm_timer = timer_add(qm_open, 0, 0)))
            return 0;
        qm.qm_kind = QM_PLAYING;
        qm.qm_cls = 0xf001;
        qm.qm_queue = q;
        st.qm_idx = at;
        st.qm_rows = n;
        qm.qm_hash = rec_hash(r);
        qm.qm_queue_hash = queue_hash(q);
        st.qm_press = *(unsigned long long *)(key + INPUT_KEY_TIME);
        drop_input();
        return 1;
    }
    int kind = contexts[context_id(name)].kind;
    void *album = coverflow_album(top), *cover = coverflow_playlist(top);
    char *key = hold_key();
    if (cover)
        return qm_list_hold(playlist_index(I(cover, REC_DISC)), key, cover); /* by its cd_num */
    if (album) {
        if (!key || !(qm.qm_timer = timer_add(qm_open, (void *)0, 0))) return 0;
        qm.qm_kind = QM_COVERALBUM;
        qm.qm_cls = CLASS_ALBUMS;
        qm.qm_hash = rec_hash(album);
        st.qm_press = *(unsigned long long *)((char *)key + INPUT_KEY_TIME);
        drop_input();
        return 1;
    }
    void *list = page_tracks(top);
    int coverflow = list != 0;
    void *w = surface_under(top, (void *)0, (void *)0, 0);
    if ((!coverflow && kind < CTX_FOLDER) || !w || !load(&g_menu, w, 1) || g_menu.ctx < 0 ||
        g_menu.kind == 3)
        return 0;
    int cur = reconcile(&g_menu, !moving(&g_menu));
    if (cur < 0) return 0;
    /* A playlist row's hold queues its songs; More… opens the page its trailing dots do. The Add
     * to Playlist picker shares playlist_page's name and keeps stock's hold: its add mode tells
     * the two apart, as the showlist under it is another page's. */
    if (!tk_strcmp(name, "playlist_page") && widget_get_prop_int(top, PL_MODE, 0)) return 0;
    if (!tk_strcmp(name, "playlist_page")) {
        /* The row's index counts Import and Export; its dots' name carries the playlist's. */
        void *more = more_image(g_menu.at[cur]);
        return qm_list_hold((unsigned)atoi(more ? widget_get_prop_str(more, "name", "") + 8 : "-1"),
                            key, 0);
    }
    if (!coverflow) list = P(p_deque_showlist, 0);
    /* a Daily Mix's Play All row stands before its songs (foryou.c): no menu on it, and a song's
     * place in the list is its row less that one */
    int skip = coverflow ? foryou_list_skip(top) : neo_album_lead(w) ? 1 : 0; /* an album's Play All too */
    if (!list || deque_size(list) + (unsigned)skip != (unsigned)g_menu.rows || g_menu.id[cur] < skip) return 0;
    void *r = deque_at(list, (unsigned)(g_menu.id[cur] - skip));
    /* An artist's tabs reload the showlist with load_localartist_list, which sets classinfo +0
     * (0xff07 songs, 0xff01 albums) but not g_class_type. */
    unsigned cls = (unsigned)(tk_strcmp(name, "artistinfo_page") ? I(g_class_type, 0)
                                                                 : I(g_local_classinfo_save, 0));
    if (!r || !key) return 0;
    int other = playback_video(r); /* Files' picture, video or unknown file */
    if (other && kind != CTX_FOLDER) return 0;
    qm.qm_kind = other ? QM_FILE : I(r, REC_TYPE) == 8 ? QM_SONG : 0;
    if (coverflow) {
        if (qm.qm_kind) qm.qm_kind = QM_COVERFLOW;
    } else if (kind == CTX_FOLDER) {
        if (I(r, REC_TYPE) == 4) qm.qm_kind = QM_FOLDER;
    } else if (cls == CLASS_ALBUMS || (cls >= CLASS_ARTIST_ALBUMS && cls <= 0xff03))
        qm.qm_kind = QM_ALBUM; /* all albums, and an artist's, composer's or genre's */
    else if (cls >= 0xf004 && cls <= 0xf006)
        qm.qm_kind = QM_GROUP; /* artist, composer and genre lists */
    if (!qm.qm_kind || !(qm.qm_timer = timer_add(qm_open, (void *)0, 0))) return 0;
    qm.qm_cls = cls;
    st.qm_idx = (unsigned)(g_menu.id[cur] - skip);
    st.qm_rows = (unsigned)(g_menu.rows - skip);
    qm.qm_hash = rec_hash(r);
    qm.qm_browse = browse_hash();
    st.qm_press = *(unsigned long long *)((char *)key + INPUT_KEY_TIME);
    drop_input();
    return 1;
}
