"""The pages' fades (np_fade.c, pane_fade.c), Up Next's pick landing on Now Playing's first page, and Screen Off Time's Never."""
import ctypes as C

import pytest

from conftest import O

W, H, X = 375, 320, 206
PW = W - X


class Screen:
    """The screen's own lcd (dither.c dither_lcd), its buffer, the clock and one timer."""

    def __init__(self, fw):
        self.fw, self.now, self.top, self.pressed, self.timers = fw, 5000, 0x7000, 0, {}
        self.fb = (C.c_uint * (W * H))()
        self.lcd = C.create_string_buffer(0x200)
        for at, v in ((O['LCD_W'], W), (O['LCD_H'], H), (O['LCD_LINE_LENGTH'], W * 4)):
            C.c_int.from_buffer(self.lcd, at).value = v
        C.c_void_p.from_buffer(self.lcd, O['LCD_OFFLINE_FB']).value = C.addressof(self.fb)
        self.canvas = C.create_string_buffer(0x100)
        C.c_void_p.from_buffer(self.canvas, O['CANVAS_LCD']).value = C.addressof(self.lcd)
        dt = fw.var('dither__dt', C.c_void_p * 2)
        dt[1] = C.addressof(self.lcd)
        fw.var('g_backlight_status', C.c_ubyte).value = 1
        fw.mock('time_now_ms', lambda *_: self.now)
        fw.mock('window_manager', lambda *_: 0x100)
        fw.mock('window_manager_get_top_window', lambda *_: self.top)
        fw.mock('window_manager_get_pointer_pressed', lambda *_: self.pressed)
        fw.mock('timer_add', self.add)
        fw.mock('timer_remove', lambda i, *_: self.timers.pop(i, None) and 0)
        self.fade = fw.fn('pane_fade', None, C.c_void_p, C.c_int)
        self.on = fw.fn('pane_fading', C.c_int)
        self.painted = fw.fn('pane_fade_painted', None, C.c_int, C.c_void_p)
        self.holds = fw.fn('pane_fade_holds', C.c_int, C.c_void_p)
        self.dirty = (C.c_int * 9)()
        frame = fw.fn('pane_fade_frame', C.c_int, C.c_void_p, *[C.c_int] * 4, C.c_void_p)
        self.frame = lambda x, y, w, h: frame(C.addressof(self.fb), x, y, w, h, C.addressof(self.dirty))

    def add(self, fn, ctx, ms, *_):
        i = len(self.timers) + 1
        self.timers[i] = C.CFUNCTYPE(C.c_int, C.c_void_p)(fn if isinstance(fn, int) else C.cast(fn, C.c_void_p).value)
        return i

    def tick(self, ms=16):
        self.now += ms
        for i, fn in list(self.timers.items()):
            if fn(None) != 8:
                self.timers.pop(i, None)

    def fill(self, v, x=X):
        for y in range(H):
            for i in range(x, W):
                self.fb[y * W + i] = v

    def paint(self, v, x=X, what=3):
        """A frame: the columns painted in v, then handed to the fade as dither_end does. The middle pixel."""
        if not self.holds(C.addressof(self.canvas)):
            self.fill(v, x)
        self.painted(what, C.addressof(self.canvas))
        self.done = self.frame(x, 0, W - x, H)
        return self.fb[160 * W + 300]


BEFORE, AFTER = 0xff181818, 0xffe0e0e0  # levels the 16-bit screen has: the pattern leaves them as they are


@pytest.fixture
def screen(fw):
    s = Screen(fw)
    s.fill(BEFORE, 0)
    return s


def test_home_s_side_goes_from_what_was_seen_to_the_new_pane_in_even_steps(screen):
    s = screen
    s.fade(s.top, 1)
    assert s.on()
    seen = [s.paint(AFTER) & 255]
    assert s.done == 1 and 0x18 < seen[0] < 0x60  # its first frame moves, and doesn't show the end
    while s.on():
        s.tick()
        if s.on():
            seen.append(s.paint(AFTER) & 255)
    assert seen == sorted(seen) and 12 <= len(seen) <= 15 and max(b - a for a, b in zip(seen, seen[1:])) < 0x30
    assert s.frame(X, 0, PW, H) == 0  # over: the frame is dither.c's again


def test_until_the_pane_and_the_top_line_are_both_painted_the_old_picture_stands(screen):
    s = screen
    s.fade(s.top, 1)
    assert s.paint(AFTER, what=1) == BEFORE and s.paint(AFTER, what=2) != BEFORE


def test_the_list_beside_it_is_shown_as_painted(screen):
    s = screen
    s.fade(s.top, 1)
    s.paint(AFTER, x=0, what=1)
    assert s.fb[160 * W + 100] == AFTER and s.fb[160 * W + 300] == BEFORE and s.done == 1


def test_a_frame_of_the_list_alone_carries_the_fade_on(screen):
    """The glide paints its band and no more; the columns are mixed into it and shown with it."""
    s = screen
    s.fade(s.top, 1)
    a = s.paint(AFTER) & 255
    s.tick()
    assert s.frame(10, 90, 190, 40) == 1
    assert (s.fb[160 * W + 300] & 255) > a and list(s.dirty) == [1] + 2 * [10, 0, W - 10, H] and s.fb[160 * W + 100] == BEFORE


def test_a_fast_spin_goes_on_from_the_picture_on_the_screen(screen):
    s = screen
    s.fade(s.top, 1)
    s.paint(AFTER)
    for _ in range(3):
        s.tick()
        mid = s.paint(AFTER) & 255
    s.fade(s.top, 1)  # back before it was over
    back = s.paint(BEFORE) & 255
    assert 0x18 < back < mid


def test_another_row_with_the_same_ground_only_changes_where_the_fade_goes(screen):
    s = screen
    s.fade(s.top, 0)
    assert not s.on()  # none runs, none starts
    s.fade(s.top, 1)
    a = s.paint(AFTER) & 255
    s.tick()
    s.fade(s.top, 0)
    assert s.on() and (s.paint(0xffd0d0d0) & 255) > a


@pytest.mark.parametrize('how', ('touch', 'dark', 'page', 'nothing painted'))
def test_it_ends_at_once_with_one_clean_repaint(fw, screen, how):
    s = screen
    s.fade(s.top, 1)
    if how != 'nothing painted':
        s.paint(AFTER)
    win = s.top
    if how == 'touch':
        s.pressed = 1
    elif how == 'dark':
        fw.var('g_backlight_status', C.c_ubyte).value = 0
    elif how == 'page':
        s.top = 0x7100
    n = len(fw.calls('widget_invalidate_force'))
    s.tick(16 if how != 'nothing painted' else 201)
    assert not s.on() and not s.timers and win in [c[1][0] for c in fw.calls('widget_invalidate_force')[n:]]


@pytest.mark.parametrize('how', ('page', 'animation'))
def test_a_page_that_opens_before_the_next_tick_has_its_first_frame_to_itself(fw, screen, how):
    s = screen
    s.fade(s.top, 1)
    s.paint(AFTER)
    assert s.holds(C.addressof(s.canvas))
    if how == 'page':
        s.top = 0x7100
    else:
        fw.mock('window_manager_is_animating', lambda *_: 1)
    s.fill(AFTER, 0)
    assert not s.holds(C.addressof(s.canvas)) and s.frame(0, 0, W, H) == 0 and set(s.fb) == {AFTER}
    s.tick()
    assert not s.on() and not s.timers


@pytest.mark.parametrize('why', ('touch', 'timer'))
def test_with_a_finger_down_or_no_room_the_pane_changes_in_one_frame(fw, screen, why):
    s = screen
    if why == 'touch':
        s.pressed = 1
    else:
        fw.mock('timer_add', lambda *_: 0)
    s.fade(s.top, 1)
    assert not s.on() and s.paint(AFTER) == AFTER and s.done == 0
    assert fw.calls('widget_invalidate_force')


class RowPic(C.Structure):  # rowpics.c's pic_t
    _fields_ = [('row', C.c_void_p), ('lit', C.c_void_p), ('id', C.c_int), ('h', C.c_int), ('room', C.c_int), ('look', C.c_uint),
                ('used', C.c_uint), ('px', C.c_void_p)]


class RowPics(C.Structure):  # rowpics.c's rp
    _fields_ = [('list', C.c_void_p), ('win', C.c_void_p), ('pen', C.c_void_p), ('pic', RowPic * 18), ('uses', C.c_uint),
                ('timer', C.c_uint), ('making', C.c_int), ('quiet', C.c_int), ('hidden', C.c_int), ('out', C.c_void_p * 14),
                ('stop', C.c_void_p), ('kind', C.c_int), ('box', C.c_int * 4), ('flags', C.c_int * 7)]


def test_the_list_s_kept_row_pictures_stay_through_the_fade(fw, screen):
    """Its repaints are of Home's window: said aloud they would drop every picture, at each step."""
    s, rp, seen = screen, fw.var('rowpics__rp', RowPics), []
    fw.mock('widget_invalidate_force', lambda *_: seen.append(rp.quiet) or 0)
    s.fade(s.top, 1)
    s.paint(AFTER)
    while s.on():
        s.tick()
        if s.on():
            s.paint(AFTER)
    assert len(seen) > 12 and set(seen) == {1} and rp.quiet == 0


# Up Next (upnext.c un_play): the song picked is seen playing

@pytest.mark.parametrize('page', (0, 1, 3))
def test_a_song_picked_in_up_next_shows_now_playing_s_first_page(fw, st, page):
    st('np_win', C.c_void_p).value, st('np_slide', C.c_void_p).value = 0x7000, 0x7001
    un = fw.var('upnext__un', C.c_uint * 508)  # its start: page, idx[500], view, now, n, cur
    un[2 + 3], un[506], un[507] = 7, 8, 1
    fw.var('fw_ctx_mcl_pdeqplaylist', C.c_uint).value = 0x5000
    fw.mock('fw_deque_size', lambda *_: 8)
    fw.mock('window_manager_get_top_window', lambda *_: 0x7000)
    fw.mock('widget_get_prop_int', lambda w, name, default, *_: page if w == 0x7001 else default)
    fw.fn('upnext__un_play', C.c_int, C.c_void_p, C.c_void_p)(3, None)
    assert [c[1][:3] for c in fw.calls('slide_view_set_active_ex')] == ([(0x7001, 0, 0)] if page else [])
    assert not fw.calls('navigator_switch_to_with_context')  # open already


def test_back_from_up_next_leaves_the_page_it_came_from(fw, st):
    st('np_win', C.c_void_p).value, st('np_slide', C.c_void_p).value = 0x7000, 0x7001
    event = C.create_string_buffer(0x40)
    C.c_uint.from_buffer(event, O['EVENT_KEY']).value = O['KEY_RETURN']
    fw.fn('page_keyup', C.c_int, C.c_void_p, C.c_void_p)(None, event)
    assert fw.calls('navigator_back') and not fw.calls('slide_view_set_active_ex')


# Screen Off Time's Never (navigation.c)

def off_time(fw, mode=1):
    wrote = []
    fw.mock('write_int_config', lambda v, sec, key, *_: wrote.append((v, C.string_at(sec), C.string_at(key))) or 0)
    fw.var('g_backlighttime_mode', C.c_ubyte).value = mode
    return wrote, fw.fn('navigation__screen_off_get', C.c_int), fw.fn('navigation__screen_off_set', None, C.c_int)


def test_never_is_a_key_of_its_own_and_the_time_stays_for_older_firmware(fw):
    wrote, get, put = off_time(fw)
    assert get() == 1
    put(6)
    assert get() == 6 and wrote == [(1, b'Q2POD', b'SCREENNEVER')] and not fw.calls('config_lighttime')
    put(1)  # the time it had
    assert get() == 1 and wrote[1:] == [(0, b'Q2POD', b'SCREENNEVER')] and not fw.calls('config_lighttime')
    put(4)
    assert [c[1][0] for c in fw.calls('config_lighttime')] == [4] and len(wrote) == 2


@pytest.mark.parametrize('never, lit, locked, held', ((1, 1, 0, 1), (0, 1, 0, 0), (1, 0, 0, 0), (1, 1, 1, 0)))
def test_never_starts_the_screen_s_countdown_over_and_no_other(fw, never, lit, locked, held):
    _, _, put = off_time(fw)
    put(6 if never else 1)
    fw.var('g_backlight_status', C.c_ubyte).value = lit
    fw.var('g_lockscreen_pageflag', C.c_ubyte).value = locked
    n, now = len(fw.calls('reset_poweroptions_timer')), [90000]
    fw.mock('time_now_ms', lambda *_: now[0])
    poll = fw.fn('navigation__screen_never_poll', None)
    poll()
    now[0] += 500
    poll()  # once a second
    assert [c[1][:3] for c in fw.calls('reset_poweroptions_timer')[n:]] == [(0, 0, 1)] * held


@pytest.mark.parametrize('words, label', (('never', b'Screen Off Time'), ('timeout', b'Screen Off Time'), ('off', b'Screen Off Time'),
                                          ('visualizer', b'Always-On Visualizers'), ('always', b'Always-On Visualizers')))
def test_search_finds_both(fw, words, label):
    i = fw.fn('setting_find', C.c_int, C.c_char_p, C.c_int)(words.encode(), 0)
    assert fw.fn('setting_label', C.c_char_p, C.c_int)(i) == label


@pytest.mark.parametrize('open_already', (0, 1))
def test_go_to_artist_closes_the_artist_page_a_song_was_played_from_first(fw, open_already):
    """The page's record is one global its close frees: a second page opened over the first left both freeing one record."""
    fw.mock('navigator_window_is_exist', lambda name, *_: open_already and C.string_at(name) == b'artistinfo_page')
    r = C.create_string_buffer(0x58)
    names = [C.create_string_buffer(s) for s in (b'Artist', b'Album')]
    for at, s in zip(('REC_ARTIST', 'REC_ALBUM'), names):
        C.c_void_p.from_buffer(r, O[at]).value = C.addressof(s)
    fw.fn('queue_menu__qm_goto', None, C.c_void_p, C.c_int)(C.addressof(r), 0)
    order = [c[0] for c in fw.calls() if c[0] in ('navigator_close', 'navigator_to_with_context')]
    assert order == ['navigator_close'] * open_already + ['navigator_to_with_context']


# The lit box's own pixels (neo.c box_still).
class Kept(C.Structure):
    _fields_ = [('key', C.c_uint), ('used', C.c_uint), ('wide', C.c_int), ('side', C.c_int), ('pad', C.c_int), ('h', C.c_int),
                ('img', C.c_void_p), ('mid', C.c_void_p)]


BW, BH, SIDE = 300, 48, 8


class Box:
    """A box BW x BH from one blue to a deeper one, drawn as neo_box leaves it, before its own pixels."""
    def __init__(self, fw, screen, alpha=255):
        self.screen, self.clip = screen, [0, 0, W, H]
        self.rows = [alpha << 24 | (0x3a - j // 4) << 16 | (0x90 - j) << 8 | 0xf0 - j // 2 for j in range(BH)]
        self.mid = (C.c_uint * BH)(*self.rows)
        swap = lambda c: c & 0xff00ff00 | c >> 16 & 255 | (c & 255) << 16
        self.px = (C.c_uint * (2 * SIDE * BH))(*[0 if i in (0, 2 * SIDE - 1) else swap(c) for c in self.rows for i in range(2 * SIDE)])
        self.kept = Kept(1, 1, 0, SIDE, 0, BH, 0x500, C.addressof(self.mid))
        fw.mock('bitmap_lock_buffer_for_read', lambda *_: C.addressof(self.px))
        fw.mock('bitmap_get_line_length', lambda *_: 8 * SIDE)
        fw.mock('canvas_get_clip_rect', lambda c, r, *_: C.memmove(r, (C.c_int * 4)(*self.clip), 16) and 0)
        screen.canvas[0xe] = b'\xff'
        screen.lcd[0xe4] = b'\xff'
        C.c_int.from_buffer(screen.lcd, O['LCD_FORMAT']).value = 3  # LCD_BGRA8888
        self.draw = fw.fn('neo__box_still', None, C.c_void_p, C.c_void_p, *[C.c_int] * 4)

    def paint(self, x=20, y=30):
        self.draw(C.addressof(self.screen.canvas), C.addressof(self.kept), x, y, BW, BH)
        return [self.screen.fb[(y + j) * W + x:(y + j) * W + x + BW] for j in range(BH)]


def test_the_lit_box_has_no_line_across_it(fw, screen):
    """Each row's mean is its own colour's, in the levels the screen has: no row is brighter than its colour."""
    box = Box(fw, screen)
    for c, row in zip(box.rows, box.paint()):
        assert row[0] == row[-1] == BEFORE  # clear corners stay
        for s, low in ((16, 7), (8, 3), (0, 7)):
            v = [p >> s & 255 for p in row[1:-1]]
            assert not any(k & low for k in v) and abs(sum(v) / len(v) - (c >> s & 255)) < 0.5


def test_a_box_painted_in_parts_is_the_box_painted_whole(fw, screen):
    box = Box(fw, screen)
    whole = box.paint()
    screen.fill(BEFORE, 0)
    for box.clip in ([0, 0, 150, 50], [150, 0, W - 150, 50], [0, 50, W, H - 50]):
        parts = box.paint()
    assert parts == whole


def test_a_box_over_the_screen_s_edge_stays_on_it(fw, screen):
    box = Box(fw, screen)
    box.clip = [0, 0, W + 50, H + 50]
    box.draw(C.addressof(screen.canvas), C.addressof(box.kept), -20, H - 10, BW, BH)
    assert screen.fb[(H - 11) * W] == BEFORE != screen.fb[(H - 10) * W] and screen.fb[(H - 10) * W + BW - 20] == BEFORE


@pytest.mark.parametrize('how', ['another lcd', 'translucent', 'canvas alpha', 'lcd alpha'])
def test_what_is_blended_is_left_as_it_was_drawn(fw, screen, how):
    box = Box(fw, screen, 200 if how == 'translucent' else 255)
    if how == 'another lcd':
        fw.var('dither__dt', C.c_void_p * 2)[1] = 0
    if how == 'canvas alpha':
        screen.canvas[0xe] = b'\x80'
    if how == 'lcd alpha':
        screen.lcd[0xe4] = b'\x80'
    assert all(p == BEFORE for row in box.paint() for p in row)
