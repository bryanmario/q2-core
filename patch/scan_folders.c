/* Scan Folders (stock's specfolder_page; docs/internals.md, "Scan Folders' rows"). */
#include "navigation.h"

extern int stock_specfolder_click_trampoline(void *, void *);
extern int stock_specfolder_enter_trampoline(int, int);
extern int stock_specfolder_back_trampoline(int *);
extern int stock_specfolder_scan_trampoline(void *, void *);
extern int stock_cancelchoice_trampoline(void *, void *);

#define TICK_COLUMN 81 /* the row click's slti: a tap left of it ticks, past it opens */

/* The list shows folders only, so specfolder_enter refuses a folder with none inside and stock
 * says "Folder Not Found". An album's folder is what's picked here: that tap goes to the column.
 * ponytail: a folder that does open is listed twice on the tap, here and by specfolder_enter. */
int ringnav_specfolder_click(void *ctx, void *event) {
    void *row = table_row_of(P(event, EVENT_TARGET));
    if (row && I(event, EVENT_X) >= TICK_COLUMN) {
        char url[1024] = "";
        get_specfolderurl(I(row, ROW_INDEX), url, sizeof url);
        if (toolsLoadDirectory(url) <= 0 || !toolsCheckTypeDeque(P(tools_pdeq_directory, 0), 4))
            I(event, EVENT_X) = 0;
    }
    return stock_specfolder_click_trampoline(ctx, event);
}

/* Ticks across folders. Stock's ticks are the listed folder's alone: specfolder_enter and
 * specfolder_back start the record again (batch_init_selectrecord), so albums ticked under two
 * artists never reached one scan, and Scan in a folder with none ticked said "Folder not
 * specified". picks holds every ticked folder's path while the page is open: the listed folder's
 * ticks are taken before stock leaves it and put back on the one it lists next, and Scan takes
 * them all. ponytail: each level change compares its rows with every pick; sort the picks if
 * thousands are ever ticked and browsed past. */
static struct {
    char **url;
    unsigned n;
} picks;

static void picks_clear(void) {
    while (picks.n) free(picks.url[--picks.n]);
}

static int picked(const char *url) {
    for (unsigned i = 0; i < picks.n; i++)
        if (!strcmp(picks.url[i], url)) return (int)i;
    return -1;
}

/* The listed folder's ticks into picks: a ticked row's path joins, an unticked one's leaves.
 * ponytail: a path that can't be kept (no memory) is a tick lost at the next level change. */
static void picks_keep(void) {
    for (int i = 0, n = get_specfoldersize(); i < n; i++) {
        char url[1024] = "";
        get_specfolderurl(i, url, sizeof url);
        int at = picked(url), on = batch_get_selectitem(i) == 1;
        if (on && at < 0) {
            char **more =
                picks.n & 15 ? picks.url : realloc(picks.url, (picks.n + 16) * sizeof *more);
            char *copy = more ? strdup(url) : 0;
            if (more) picks.url = more;
            if (copy) picks.url[picks.n++] = copy;
        } else if (!on && at >= 0) {
            free(picks.url[at]);
            picks.url[at] = picks.url[--picks.n];
        }
    }
}

/* ... and back onto the folder stock has just listed, whose record it cleared. The last tick's
 * answer is batch_set_selectitem's "every row is ticked", which stock's select-all picture
 * reads from g_allselect_flag once this returns. */
static void picks_show(void) {
    for (int i = 0, n = picks.n ? get_specfoldersize() : 0; i < n; i++) {
        char url[1024] = "";
        get_specfolderurl(i, url, sizeof url);
        if (picked(url) >= 0) g_allselect_flag = (unsigned char)batch_set_selectitem(i);
    }
}

/* The page's init lists the card with index -1: nothing is ticked yet. */
int ringnav_specfolder_enter(int index, int yoffset) {
    if (index < 0)
        picks_clear();
    else
        picks_keep();
    int entered = stock_specfolder_enter_trampoline(index, yoffset);
    if (entered == 1) picks_show();
    return entered;
}

/* 0 is Return at the card's own list: stock has left the page. */
int ringnav_specfolder_back(int *yoffset) {
    picks_keep();
    int listed = stock_specfolder_back_trampoline(yoffset);
    if (listed)
        picks_show();
    else
        picks_clear();
    return listed;
}

/* Cancel unticks every folder, the ones not listed too. */
int ringnav_cancelchoice(void *ctx, void *event) {
    picks_clear();
    return stock_cancelchoice_trampoline(ctx, event);
}

/* Scan (stock's unnamed 0x544158) scans the listed folder's ticks; this is its body over every
 * pick. With none it is stock's, for its "Folder not specified". A folder ticked along with one
 * inside it is scanned twice, which the scan's existing-song check (ringnav_scan_refresh) makes
 * a second reading, not a second copy. */
int ringnav_specfolder_scan(void *ctx, void *event) {
    picks_keep();
    void *list = picks.n ? _create_deque("char*") : 0;
    if (!list) return stock_specfolder_scan_trampoline(ctx, event);
    player_stop();
    deque_init(list);
    for (unsigned i = 0; i < picks.n; i++) _deque_push_back(list, picks.url[i]);
    navigator_back();
    int scan[4] = { (int)list, 0, 1, 0 }; /* the folders, and 1: a folder scan */
    navigator_to_with_context("dialog/updatemusic_dialog", scan);
    deque_destroy(list);
    clear_specfoldervariate();
    picks_clear();
    return 0;
}

/* Scan Folders, Q2 Core's own page (1.4.4: stock's page, even in Classic's colours,
 * was hard to use). A Classic list, all wheel and Centre, no buttons:
 *  - first, "Scan N Folders": scans every ticked folder (grey words until one is);
 *  - inside a folder, "All of <folder>": ticks the whole folder;
 *  - then the folder's folders. One with folders inside opens (the selection's chevron); an
 *    album's folder, with none inside, ticks and unticks, its tick at the right.
 * Return goes up a level, and from the card's top leaves. Ticks are picks, kept across levels until
 * the page closes. Stock's page (specfolder_page) is no longer opened. */
#define SF_ROOT PEQ_ROOT "/mnt/mmc"
#define SF_MAX 1000u  /* a level's folders listed */
#define SF_PROBE 400u /* folders looked into for folders of their own; past it, Centre finds out */
static struct {
    void *page;
    char dir[1024];
    char **name;
    unsigned char *sub; /* 1 folders inside, 0 none, 2 not looked */
    unsigned n;
    int first; /* the first folder row: 1 at the top, 2 inside a folder */
} sf;

/* 1 when path is a folder (library_scope.c's mode_is, on the device's stat) */
static int mode_is(const char *path, unsigned mode) {
    unsigned s[36];
    return !__xstat(3, path, s) && (s[5] & 0170000) == mode;
}
static int sf_hidden(const char *n) {
    return n[0] == '.' || !strcasecmp(n, "System Volume Information") ||
           !strcasecmp(n, "$RECYCLE.BIN") || !strcasecmp(n, "LOST.DIR");
}
/* 1 when path holds a folder of its own */
static int sf_has_sub(const char *path) {
    void *d = opendir(path);
    int found = 0;
    for (struct dirent *e; d && !found && (e = readdir(d));) {
        if (sf_hidden(e->d_name)) continue;
        if (e->d_type == 4)
            found = 1;
        else if (!e->d_type) {
            char p[1024];
            if (tk_snprintf(p, sizeof p, "%s/%s", path, e->d_name) < (int)sizeof p &&
                mode_is(p, 0040000))
                found = 1;
        }
    }
    if (d) closedir(d);
    return found;
}
static int sf_cmp(const void *a, const void *b) {
    return strcasecmp(*(char *const *)a, *(char *const *)b);
}
static void sf_free(void) {
    for (unsigned i = 0; i < sf.n; ++i) free(sf.name[i]);
    free(sf.name), free(sf.sub);
    sf.name = 0, sf.sub = 0, sf.n = 0;
}
/* the listed folder's folders, sorted, and whether each has folders inside */
static void sf_read(void) {
    sf_free();
    sf.name = calloc(SF_MAX, sizeof *sf.name);
    sf.sub = calloc(SF_MAX, 1);
    void *d = sf.name && sf.sub ? opendir(sf.dir) : (void *)0;
    for (struct dirent *e; d && sf.n < SF_MAX && (e = readdir(d));) {
        if (sf_hidden(e->d_name)) continue;
        if (e->d_type != 4) {
            char p[1024];
            if (e->d_type || tk_snprintf(p, sizeof p, "%s/%s", sf.dir, e->d_name) >= (int)sizeof p ||
                !mode_is(p, 0040000))
                continue;
        }
        if ((sf.name[sf.n] = strdup(e->d_name))) ++sf.n;
    }
    if (d) closedir(d);
    if (sf.n) qsort(sf.name, sf.n, sizeof *sf.name, sf_cmp);
    for (unsigned i = 0; i < sf.n; ++i) {
        char p[1024];
        sf.sub[i] = i >= SF_PROBE ? 2
                    : tk_snprintf(p, sizeof p, "%s/%s", sf.dir, sf.name[i]) < (int)sizeof p
                        ? (unsigned char)sf_has_sub(p)
                        : 0;
    }
}
static int sf_top(void) { return !strcmp(sf.dir, SF_ROOT); }
static const char *sf_leaf(void) {
    const char *s = strrchr(sf.dir, '/');
    return s ? s + 1 : sf.dir;
}
/* toggles path's tick */
static void sf_toggle(const char *path) {
    int at = picked(path);
    if (at >= 0) {
        free(picks.url[at]);
        picks.url[at] = picks.url[--picks.n];
        return;
    }
    char **more = picks.n & 15 ? picks.url : realloc(picks.url, (picks.n + 16) * sizeof *more);
    char *copy = more ? strdup(path) : 0;
    if (more) picks.url = more;
    if (copy) picks.url[picks.n++] = copy;
}
static int sf_click(void *ctx, void *event);
/* the level's rows again, row sel lit */
static void sf_fill(int sel) {
    char scan[48], all[300];
    int rows = sf.first + (int)sf.n;
    void *view = page_list(sf.page, sf.page, 0, sf_top() ? "Scan Folders" : sf_leaf(), rows, 48);
    if (picks.n)
        tk_snprintf(scan, sizeof scan, picks.n == 1 ? "Scan 1 Folder" : "Scan %u Folders", picks.n);
    void *item = page_row_detail(view, 0, picks.n ? scan : "Choose Folders to Scan", 0, sf_click);
    if (!picks.n) /* grey, as a row that can't act yet */
        widget_set_prop_int(widget_get_child(item, 0), "style:normal:text_color", (int)0xffaaaaaau);
    if (!sf_top()) {
        tk_snprintf(all, sizeof all, "All Folders in %s", sf_leaf());
        item = page_row_detail(view, 1, all, 0, sf_click);
        void *mark = image_create(item, 302, 0, 50, page_h(48));
        image_base_set_image(mark, picked(sf.dir) >= 0 ? "select" : "unselect");
        image_set_draw_type(mark, IMAGE_DRAW_CENTER);
    }
    for (unsigned i = 0; i < sf.n; ++i) {
        char p[1024];
        int row = sf.first + (int)i;
        if (sf.sub[i] == 1) {
            page_row_detail_into(view, row, sf.name[i], 0, sf_click);
            continue;
        }
        item = page_row_detail(view, row, sf.name[i], 0, sf_click);
        tk_snprintf(p, sizeof p, "%s/%s", sf.dir, sf.name[i]);
        void *mark = image_create(item, 302, 0, 50, page_h(48));
        image_base_set_image(mark, picked(p) >= 0 ? "select" : "unselect");
        image_set_draw_type(mark, IMAGE_DRAW_CENTER);
    }
    ringnav_select(view, sel < 0 ? 0 : sel >= rows ? rows - 1 : sel, rows);
}
/* the folder at dir, its row from (or 0) lit */
static void sf_enter(const char *dir, const char *from) {
    tk_snprintf(sf.dir, sizeof sf.dir, "%s", dir);
    sf_read();
    sf.first = sf_top() ? 1 : 2;
    int sel = 0;
    for (unsigned i = 0; from && i < sf.n; ++i)
        if (!strcmp(sf.name[i], from)) sel = sf.first + (int)i;
    sf_fill(sel);
}
/* The scan's dialog, once this page has gone (a timer: not inside the row's click), over Update
 * Library. sf_paths holds the picks the page's close would otherwise drop. */
static char **sf_paths;
static unsigned sf_npaths;
static int sf_scan_run(const void *info) {
    (void)info;
    void *list = sf_npaths ? _create_deque("char*") : (void *)0;
    if (list) {
        player_stop();
        deque_init(list);
        for (unsigned i = 0; i < sf_npaths; i++) _deque_push_back(list, sf_paths[i]);
        int scan[4] = { (int)list, 0, 1, 0 }; /* the folders, and 1: a folder scan */
        navigator_to_with_context("dialog/updatemusic_dialog", scan);
        deque_destroy(list);
    }
    for (unsigned i = 0; i < sf_npaths; i++) free(sf_paths[i]);
    free(sf_paths);
    sf_paths = 0, sf_npaths = 0;
    return 0;
}
static void sf_scan(void) {
    if (sf_paths) return;
    sf_paths = picks.url, sf_npaths = picks.n; /* handed over, so the close frees none */
    picks.url = 0, picks.n = 0;
    navigator_back();
    timer_add(sf_scan_run, (void *)0, 0);
}
static int sf_click(void *ctx, void *event) {
    int row = (int)(long)ctx;
    (void)event;
    if (row == 0) {
        if (picks.n)
            sf_scan();
        else
            toast("Choose a Folder First");
        return 0;
    }
    if (row == 1 && !sf_top()) {
        sf_toggle(sf.dir);
        sf_fill(row);
        return 0;
    }
    unsigned i = (unsigned)(row - sf.first);
    if (i >= sf.n) return 0;
    char p[1024];
    if (tk_snprintf(p, sizeof p, "%s/%s", sf.dir, sf.name[i]) >= (int)sizeof p) return 0;
    if (sf.sub[i] == 2) sf.sub[i] = (unsigned char)sf_has_sub(p);
    if (sf.sub[i] == 1) {
        sf_enter(p, 0);
        return 0;
    }
    sf_toggle(p);
    sf_fill(row);
    return 0;
}
static int sf_keyup(void *ctx, void *event) {
    if (I(event, EVENT_KEY) != KEY_RETURN || sf_top()) return page_keyup(ctx, event);
    char up[1024], from[300];
    tk_snprintf(up, sizeof up, "%s", sf.dir);
    tk_snprintf(from, sizeof from, "%s", sf_leaf());
    char *slash = strrchr(up, '/');
    if (slash) *slash = 0;
    sf_enter(up, from);
    return STOP;
}
static int sf_closed(void *ctx, void *event) {
    (void)ctx, (void)event;
    sf.page = 0;
    sf_free();
    picks_clear();
    return 0;
}
/* Update Library's Scan Folders row (bound in navigation.c ringnav_ui_load, before stock's) */
int scan_folders_row(void *ctx, void *event) {
    (void)ctx, (void)event;
    if (scan_hidden()) return 0; /* the click dispatch brings the running scan's dialog back */
    return scan_folders_open() ? STOP : 0;
}
/* Q2 Core 1.4.7: Update Library's Scan Music Now row with no card (and no USB
 * drive) says so and scans nothing; a scan then found 0 songs and emptied the library, with no word
 * why. Bound as Scan Folders' row is; a background scan's dialog still comes back first. */
int scan_now_row(void *ctx, void *event) {
    (void)ctx, (void)event;
    if (scan_hidden() || !card_none()) return 0;
    toast("No SD Card");
    return STOP;
}
int scan_folders_open(void) {
    /* stock's page, which Centre's key-up on the row can open under this one, never stays */
    if (navigator_window_is_exist("specfolder_page")) navigator_close("specfolder_page");
    if (sf.page) return 1;
    if (!card_mounted()) {
        toast("No SD Card");
        return 1;
    }
    if (!(sf.page = page_open("scanfolders_page", sf_closed, sf_keyup))) return 0;
    picks_clear();
    sf_enter(SF_ROOT, 0);
    return 1;
}
