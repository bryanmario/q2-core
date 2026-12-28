"""What the visualizer and the lit lock screen draw again each frame, and the Halo's turned cover: the same pixels as
1.9.8 drew, from less work (docs/internals.md#visualizer, #lock-screen)."""
import ctypes as C
import math
import random

import pytest

from conftest import O

SPECTRUM, SCOPE, METERS, HALO = range(4)
WIDE = (0, 0, 375, 226)
MOVING = {SPECTRUM: (26, 3, 323, 196), SCOPE: WIDE, METERS: (50, 54, 276, 112), HALO: (86, 0, 203, 202)}


# The turned cover (coverflow.c), against 1.9.8's own sums.

def lerp(a, b, k):
    out = 0
    for s in (0, 8, 16):
        out |= ((a >> s & 255) * (256 - k) + (b >> s & 255) * k + 128 >> 8) << s
    return out


def disc_198(side, tex, angle):
    t, f = 2 * side, C.c_float
    cs, sn = (int(f(f(g(f(angle).value)).value * 512).value) for g in (math.cos, math.sin))
    inner, outer, most = (side - 2) ** 2, (side + 2) ** 2, (t - 1) * 256 - 1
    out = []
    for y in range(side + 2):
        for x in range(side + 3):
            dx, dy = 2 * x - side - 2, 2 * y - side - 1
            r = dx * dx + dy * dy
            if r >= outer:
                out.append(0)
                continue
            u = min(max((dx * cs + dy * sn >> 1) + (t - 1) * 128, 0), most)
            v = min(max((dy * cs - dx * sn >> 1) + (t - 1) * 128, 0), most)
            p, a = (v >> 8) * t + (u >> 8), 255
            if r > inner:
                c = f(f((side * side - r) / (4 * side)).value + .5).value
                a = 0 if c <= 0 else 255 if c >= 1 else int(f(f(c * 255).value + .5).value)
            u, v = u & 255, v & 255
            out.append(a << 24 | lerp(lerp(tex[p], tex[p + 1], u), lerp(tex[p + t], tex[p + t + 1], u), v))
    return out


def picture(side, seed):
    r = random.Random(seed)
    return (C.c_uint * (4 * side * side))(*(0xff000000 | r.getrandbits(24) for _ in range(4 * side * side)))


ANGLES = [0, 0.3, math.pi / 2, 2.0, 3.1, 4.4, 5.9]


@pytest.mark.parametrize('side, angle', [(128, a) for a in ANGLES] + [(s, a) for s in (8, 45, 88) for a in (0, 1.1, 5.0)])
def test_the_turned_cover_is_1_9_8_s_px_for_px(fw, side, angle):
    tex, pitch = picture(side, side), side + 9
    out = (C.c_uint * (pitch * (side + 2)))(*([0x12345678] * (pitch * (side + 2))))
    fw.fn('spin_render', None, C.c_void_p, C.c_int, C.c_int, C.c_void_p, C.c_float)(out, pitch, side, tex, angle)
    rows = [list(out[y * pitch:y * pitch + side + 3]) for y in range(side + 2)]
    assert sum(rows, []) == disc_198(side, tex, angle)
    assert all(out[y * pitch + x] == 0x12345678 for y in range(side + 2) for x in range(side + 3, pitch))


@pytest.mark.parametrize('angle', ANGLES)
def test_onto_the_screen_it_goes_as_stock_s_blend_puts_it(fw, angle):
    """Stock's px (0x6cc4d0), BGRA under an RGBA picture: over 0xf8 it is copied, alpha and all; else mixed, opaque."""
    side, w, h, x0, y0 = 128, 200, 180, 40, 31
    r, tex = random.Random(7), picture(side, 3)
    was = [0xff000000 | r.getrandbits(24) for _ in range(w * h)]
    fb = (C.c_uint * (w * h))(*was)
    fw.fn('spin_screen', None, C.c_void_p, C.c_int, C.c_int, C.c_int, C.c_int, C.c_void_p, C.c_float)(fb, w, x0, y0, side, tex, angle)
    for i, p in enumerate(disc_198(side, tex, angle)):
        k, a = (y0 + i // (side + 3)) * w + x0 + i % (side + 3), p >> 24
        s = p & 0xff00 | p >> 16 & 255 | (p & 255) << 16
        if a > 0xf8:
            was[k] = a << 24 | s
        elif a:
            was[k] = 0xff000000 | sum(((s >> c & 255) * a + (was[k] >> c & 255) * (255 - a) >> 8) << c for c in (0, 8, 16))
    assert list(fb) == was


# What a tick draws again.

class Vz(C.Structure):
    _fields_ = [('re', C.c_float * 1024), ('im', C.c_float * 1024), ('pcm', (C.c_float * 2) * 3072), ('hann', C.c_float * 1024),
                ('level', C.c_float * 64), ('peak', C.c_float * 32), ('fall', C.c_float * 32), ('wave', (C.c_float * 320) * 2),
                ('vu', C.c_float * 2), *((k, C.c_float) for k in 'gain spin bass turn speed'.split()), ('held', C.c_uint * 32),
                ('bin_rate', C.c_uint), ('bin', C.c_int * 65), *((k, C.c_void_p) for k in 'win slide page tap'.split()),
                *((k, C.c_uint) for k in 'timer last named heard retry'.split()),
                *((k, C.c_int) for k in 'ox page_x seen style quiet'.split()), ('drawn', C.c_uint)]


class Lk(C.Structure):
    _fields_ = [*((k, C.c_void_p) for k in 'img win card cover title artist slider'.split()), ('cover_key', C.c_uint),
                ('words', C.c_uint), ('glass', C.c_int), ('tint', C.c_uint), ('dim', C.c_int),
                *((k, C.c_int) for k in 'picture mode minute knob drag drag_dx step boot unread'.split()), ('time', C.c_char * 16),
                ('day', C.c_char * 16), ('date', C.c_char * 48), ('album', C.c_char * 256), ('at', C.c_char * 16),
                ('place', C.c_char * 32), *((k, C.c_int) for k in 'flip queue hold hold_x hold_y'.split()),
                *((k, C.c_uint) for k in 'timer hold_timer shine_timer'.split()), ('veil', C.c_void_p),
                *((k, C.c_uint) for k in 'fade_timer fade_at'.split()),
                *((k, C.c_int) for k in 'fade turned shine words_w whole'.split()), ('held_w', C.c_void_p), ('clip', C.c_int * 4)]


def widget():
    return C.create_string_buffer(0x400)


def drawn(fw):
    """widget_invalidate_force's (widget, rect or None), from here on."""
    seen = []
    fw.mock('widget_invalidate_force', lambda w, r, *_: seen.append((w, tuple((C.c_int * 4).from_address(r)) if r else None)) or 0)
    return seen


class Page:
    """Now Playing on its fourth page, a song playing until a moment ago."""
    def __init__(self, fw, style):
        assert C.sizeof(Vz) == fw.sizes['visualizer__vz']
        self.fw, self.v, self.now, self.words = fw, fw.var('visualizer__vz', Vz), 100000, {1: 'Song', 2: 'Band'}
        self.win, self.slide, self.top, self.moves = widget(), widget(), None, 0
        self.v.win, self.v.slide, self.v.page = C.addressof(self.win), C.addressof(self.slide), C.addressof(self.slide)
        self.v.style, self.v.timer, self.v.last = style, 5, self.now
        fw.var('g_backlight_status', C.c_ubyte).value = 1
        fw.mock('time_now_ms', lambda *_: self.now)
        fw.mock('window_manager_get_top_window', lambda *_: self.top or self.v.win)
        fw.mock('window_manager_is_animating', lambda *_: self.moves)
        fw.mock('widget_count_children', lambda *_: 4)
        fw.mock('widget_get_prop_int', lambda *_: 3)
        fw.mock('mclGetPlayStatus', lambda *_: 2)
        fw.mock('widget_lookup', lambda w, name, *_: {b'scrlabel_title': 1, b'scrlabel_artist': 2}.get(C.string_at(name), 0))
        fw.mock('widget_get_text', lambda w, *_: self.text(w))
        self.seen = drawn(fw)

    def text(self, w):
        self.kept = (C.c_uint * (len(self.words[w]) + 1))(*map(ord, self.words[w]), 0)
        return C.addressof(self.kept)

    def tick(self, ms=40):
        self.now += ms
        self.v.heard = self.now - 100  # heard lately: the tick moves on without a tap
        self.seen.clear()
        assert self.fw.fn('visualizer__tick', C.c_int, C.c_void_p)(None) == 8
        return [r for w, r in self.seen if w == self.v.win]


@pytest.mark.parametrize('style', MOVING)
def test_a_frame_draws_what_moves_alone_once_what_is_round_it_stands(fw, style):
    page = Page(fw, style)
    assert [page.tick() for _ in range(3)] == [[WIDE], [MOVING[style]], [MOVING[style]]]


def test_another_song_a_name_and_a_drag_draw_all_of_it_again(fw):
    page = Page(fw, HALO)
    narrow = [MOVING[HALO]]
    page.tick()
    assert page.tick() == narrow
    page.words[1] = 'Another'
    assert [page.tick(), page.tick()] == [[WIDE], narrow]
    page.words[2] = ''
    assert [page.tick(), page.tick()] == [[WIDE], narrow]
    page.v.named = page.now  # the style's name: wide while it shows and fades, and once after, for the song's line
    assert {tuple(page.tick()) for _ in range(37)} == {(WIDE,)}
    assert [page.tick(), page.tick()] == [[WIDE], narrow]
    page.v.page_x = -30  # under a finger the tick draws nothing, as before
    assert page.tick() == []


def lock(fw):
    assert C.sizeof(Lk) == fw.sizes['lockscreen__lk']
    lk, keep = fw.var('lockscreen__lk', Lk), [widget(), widget(), widget()]
    fw.keep.append(keep)
    lk.img, lk.win, lk.slider = map(C.addressof, keep)
    lk.glass, lk.words_w, lk.shine, lk.whole = 1, 130, -140, 0
    fw.mock('window_manager_get_top_window', lambda *_: lk.win)
    fw.var('g_backlight_status', C.c_ubyte).value = 1
    return lk, drawn(fw), fw.fn('lockscreen__ls_shine_to', None, C.c_int)


def test_the_shine_draws_the_strip_it_leaves_and_the_one_it_comes_to(fw):
    lk, seen, to = lock(fw)
    lit = lambda at: set(range(188 + at - 56, 188 + at + 56)) & set(range(188 - 65, 188 + 65))
    was, steps = -140, [-133, -127, -110, -60, 0, 7, 40, 90, 121, 139, -140, -140]
    for at in steps:
        seen.clear()
        to(at)
        need = lit(was) | lit(at)
        assert lk.shine == at
        if at == was:
            assert not seen
        elif not need:  # off the words: nothing, or a px or two of the room beside them
            assert not seen or seen[0][1][2] < 5
        else:
            (w, (x, y, wide, h)), = seen
            assert w == lk.slider and need <= set(range(x, x + wide)) and (y, h) == (10, 30)
            assert 188 - 65 - 5 <= x and x + wide <= 188 + 65 + 5
        was = at


def test_the_whole_slider_is_drawn_while_anything_else_goes_on_and_once_after(fw):
    lk, seen, to = lock(fw)
    whole = [(lk.slider, None)]
    for field, busy, rest in (('knob', 12, 0), ('drag', 1, 0), ('glass', 0, 1), ('words_w', 0, 130)):
        setattr(lk, field, busy)
        seen.clear(), to(5)
        assert seen == whole
        setattr(lk, field, rest)
        seen.clear(), to(11)
        assert seen == whole
        seen.clear(), to(20)
        assert len(seen) == 1 and seen[0][1]


def test_at_rest_off_the_words_nothing_is_drawn_whatever_is_in_front(fw):
    lk, seen, to = lock(fw)
    lk.knob = 40
    for _ in range(3):
        to(-140)
    assert not seen and lk.whole
    lk.knob = 0
    to(-140), to(-140)
    assert seen == [(lk.slider, None)]


def test_the_song_s_time_is_drawn_when_it_or_the_place_in_the_queue_moved_and_never_paused(fw, mcl):
    lk, seen, _ = lock(fw)
    card, at = widget(), [83, 1]  # the seconds played, the songs in the queue
    lk.card, lk.picture = C.addressof(card), 1
    fw.var('fw_ctx_mcl_pdeqplaylist', C.c_uint).value = 0x5000
    fw.mock('fw_deque_size', lambda *_: at[1])
    fw.mock('mclGetPlayTime', lambda sec, total, *_: C.memmove(sec, C.byref(C.c_int(at[0])), 4) and 0)
    now = (C.c_int * 11)(0, 30, 9, 1, 0, 126, 1)
    fw.mock('fw_time', lambda *_: 1700000000)
    fw.mock('fw_localtime_r', lambda _, out, *__: C.memmove(out, now, C.sizeof(now)))
    sync = fw.fn('lockscreen__ls_sync', None, C.c_int)
    times = [(lk.img, (172, 188, 170, 22))]

    def look():
        seen.clear(), sync(0)
        return seen[:]
    assert (lk.win, None) in look()  # the song's view for the first time: all of it
    assert lk.at == b'1:23' and lk.place == b'1 of 1' and look() == []
    at[0] = 84
    assert look() == times and lk.at == b'1:24' and [look(), look()] == [[], []]
    at[1] = 12
    assert look() == times and lk.place == b'1 of 12' and look() == []
    now[1] = 31  # the clock's minute: all of it, the time with it
    at[0] = 85
    assert look() == [(lk.win, None)] and lk.at == b'1:25' and look() == []


def test_stock_paints_the_picture_off_the_screen_in_the_song_s_view_alone(fw):
    lk, _, _ = lock(fw)
    canvas, lcd, clip = widget(), widget(), [(3, 4, 50, 60)]
    C.c_void_p.from_address(C.addressof(canvas) + O['CANVAS_LCD']).value = C.addressof(lcd)
    fw.mock('canvas_get_clip_rect', lambda c, r, *_: C.memmove(r, (C.c_int * 4)(*clip[-1]), 16) and 0)
    fw.mock('canvas_set_clip_rect', lambda c, r, *_: clip.append(tuple((C.c_int * 4).from_address(r))) or 0)
    under = fw.fn('lockscreen_under', None, C.c_void_p, C.c_void_p, C.c_int)
    for mode, picture_on, skips in ((0, 1, 1), (0, 0, 0), (2, 1, 0), (1, 0, 0)):  # LS_SONG, LS_CLOCK, LS_PICTURE
        lk.mode, lk.picture = mode, picture_on
        del clip[1:]
        under(lk.win, canvas, 1), under(lk.win, canvas, 0)
        assert len(clip) == 1
        under(lk.img, canvas, 1)
        assert (len(clip) == 2 and clip[1][0] >= 375 and clip[1][1] >= 320) if skips else len(clip) == 1
        under(lk.slider, canvas, 0)
        under(lk.img, canvas, 0)
        assert clip[-1] == (3, 4, 50, 60) and not lk.held_w and len(clip) == (3 if skips else 1)
