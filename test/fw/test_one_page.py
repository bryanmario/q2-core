"""One copy of a page at a time (navigation.c page_only, page_free, named_row), and Next at the queue's end with Autoplay
on (autoplay.c autoplay_ask)."""
import ctypes as C

import pytest

HOME, SETTINGS, PLAY, SURROUND, NOW, PICK, ARTIST, NEW, TOAST = range(0x100, 0x109)


class Windows:
    """The window manager's children, oldest first: handle -> (name, part, type)."""
    def __init__(self, fw, *stack):
        self.kept, self.stack, self.closed = {}, list(stack), []
        self.of = {w: v for w, *v in stack}
        self.order = [w for w, *_ in stack]
        fw.mock('window_manager', lambda *_: 0x99)
        fw.mock('widget_count_children', lambda *_: len(self.order))
        fw.mock('widget_get_child', lambda _, i, *a: self.order[i])
        fw.mock('widget_get_type', lambda w, *_: self.text(self.of[w][2] if len(self.of[w]) > 2 else 'window'))
        fw.mock('widget_get_prop_str', lambda w, *_: self.text(self.of[w][0]))
        fw.mock('widget_get_prop_int', lambda w, *_: self.of[w][1])
        fw.mock('tk_strcmp', lambda a, b, *_: C.string_at(a) != C.string_at(b))
        fw.mock('window_manager_close_window_force', lambda _, w, *a: self.close(w))

    def text(self, s):
        return C.addressof(self.kept.setdefault(s, C.create_string_buffer(s.encode())))

    def close(self, w):
        self.order.remove(w)
        self.closed.append(w)
        return 0


def only(fw, win, part):
    fw.fn('page_only', None, C.c_void_p, C.c_int)(win, part)


def test_a_second_surround_page_takes_the_first_ones_place(fw):
    w = Windows(fw, (HOME, 'home_page', 0), (SETTINGS, 'sysset_page', 0), (PLAY, 'playset_page', 0),
                (SURROUND, 'playset_page', 5), (NOW, 'playing_page', 0), (0x120, 'playset_page', 0), (NEW, 'playset_page', 0))
    only(fw, NEW, 5)
    assert w.closed == [SURROUND]


def test_a_second_playback_closes_what_was_opened_from_the_first(fw):
    w = Windows(fw, (HOME, 'home_page', 0), (SETTINGS, 'sysset_page', 0), (PLAY, 'playset_page', 0),
                (SURROUND, 'playset_page', 5), (PICK, 'core_pick', 0), (NOW, 'playing_page', 0), (NEW, 'playset_page', 0))
    only(fw, NEW, 0)
    assert w.closed == [PICK, SURROUND, PLAY]                 # the newest first
    assert w.order == [HOME, SETTINGS, NOW, NEW]


def test_a_second_now_playing_leaves_the_lists_between(fw):
    w = Windows(fw, (HOME, 'home_page', 0), (NOW, 'playing_page', 0), (ARTIST, 'coverflow_page', 0),
                (TOAST, 'playing_page', 0, 'dialog'), (NEW, 'playing_page', 0))
    only(fw, NEW, 0)
    assert w.closed == [NOW] and w.order == [HOME, ARTIST, TOAST, NEW]


@pytest.mark.parametrize('front, closes', [(False, 1), (True, 0)])
def test_our_own_page_goes_unless_it_is_in_front(fw, front, closes):
    w = Windows(fw, (PICK, 'core_pick', 0), *(() if front else ((NOW, 'playing_page', 0),)), (TOAST, 'toast', 0, 'dialog'))
    told = []
    gone = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_void_p)(lambda page, _: told.append(page) or 0)
    assert fw.fn('page_free', C.c_int, C.c_void_p, C.c_void_p)(PICK, C.cast(gone, C.c_void_p).value) == closes
    assert w.closed == told == ([PICK] if closes else [])


def test_a_row_is_the_front_pages_first(fw):
    Windows(fw, (PLAY, 'playset_page', 0), (NEW, 'playset_page', 0))
    rows = {PLAY: 0x500, NEW: 0x600}
    fw.mock('widget_lookup', lambda w, *_: rows.get(w, 0))
    row = fw.fn('named_row', C.c_void_p, C.c_char_p)
    assert row(b'_sr0') == 0x600
    rows.pop(NEW)
    assert row(b'_sr0') == 0x500


@pytest.mark.parametrize('rows, at, mode, end', [
    (1, 0, 0, 1), (1, 0, 3, 1), (1, 0, 1, 1), (1, 0, 2, 1),    # one song: whatever Repeat or Shuffle say
    (5, 4, 0, 1), (5, 4, 3, 1), (5, 3, 0, 0), (5, 0, 3, 0),
    (5, 4, 2, 0),                                               # stock's Shuffle draws another
])
def test_where_a_pressed_next_finds_nothing_new(fw, mcl, rows, at, mode, end):
    mcl.pos, mcl.mode, mcl.type = at, mode, 0xf001
    assert fw.fn('autoplay__at_end', C.c_int, C.c_uint)(rows) == end
