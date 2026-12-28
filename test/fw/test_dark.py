"""Work the Q2 leaves out with its screen off or a feature off (docs/internals.md#battery): the UI loop's long turn on a
song well under way and what ends or refuses it, Now Playing's 250 ms update, the state record's text, Crossfade's rows,
and Auto Power Off's idle time."""
import ctypes as C
import struct

import pytest

import host
from conftest import O, claim, libc
from test_crossfade import XFADE, Fade, low  # noqa: F401 (low is a fixture)
from test_nav_loop import Loop, Wm, stock_bytes  # noqa: F401 (a fixture)
from test_nav_painters import Ui as PageUi, follow, g, lyrics

LONG, SHORT = O['DARK_PLAY_SLEEP_MS'], O['SCREEN_OFF_SLEEP_MS']
EVT_KEY_DOWN, EVT_KEY_UP = O['EVT_KEY_DOWN'], O['EVT_KEY_UP']


class Song:
    """A dark UI loop with a song at sec of total; the wall clock is ms into its second."""
    def __init__(self, fw, stock_bytes, sec=10, total=200, into=0):  # noqa: F811
        stock_bytes(0xa527c4, 8)  # SLEEP_SECS, SLEEP_ON
        self.fw, self.loop = fw, Loop(fw, stock_bytes, lit=False)
        self.status, self.sec, self.total, self.into = 2, sec, total, into
        fw.mock('mclGetPlayStatus', lambda *_: self.status)
        fw.mock('player_playtime_and_length', self.times)
        fw.mock('fw_clock_gettime', lambda kind, ts, *_: C.memmove(ts, struct.pack('<qq', 5, self.into * 1000000), 16) and 0)

    def times(self, sec, total, *_):
        C.c_int.from_address(sec).value, C.c_int.from_address(total).value = self.sec, self.total
        return 0

    def __call__(self, after=0):
        self.fw.var('fw_log_n', C.c_int).value = 0  # thousands of passes: the log holds 8192 calls
        return self.loop(after)


@pytest.mark.parametrize('sec, total, idle', [
    (1, 200, SHORT), (2, 200, LONG), (10, 200, LONG), (1800, 3600, LONG),
    (184, 200, LONG), (185, 200, SHORT), (199, 200, SHORT),  # DARK_PLAY_NEAR_S from the end
    (10, 0, SHORT), (-1, 200, SHORT), (3, 17, SHORT)])  # no length, no position, a short track
def test_dark_and_playing_a_turn_is_long_only_mid_track(fw, stock_bytes, sec, total, idle):  # noqa: F811
    song = Song(fw, stock_bytes, sec, total)
    assert song() == [idle] and song.loop.dark_quiet() == 0  # stock's status sync keeps its pace


@pytest.mark.parametrize('stream', [0xf1, 0xf2])
def test_a_dark_stream_keeps_the_short_turn(fw, stock_bytes, stream):  # noqa: F811
    song = Song(fw, stock_bytes)
    fw.mock('mclGetPlayType', lambda *_: stream)
    assert song() == [SHORT]


def test_an_hour_of_dark_song_passes_once_a_second(fw, stock_bytes):  # noqa: F811
    song, idles = Song(fw, stock_bytes, 0, 3600), []
    ms = 0
    while ms < 3600000:
        song.sec, song.into = ms // 1000, ms % 1000
        idles += song(idles[-1] + 8 if idles else 0)
        ms += idles[-1] + 8
    assert len(idles) < 3600 + 20 + 150 + 40 and idles.count(SHORT) <= 170


def test_no_wall_clock_second_goes_without_a_pass(fw, stock_bytes):  # noqa: F811
    """Stock counts the sleep timer down once for each second a pass sees: 23 ms of work a pass never steps over one."""
    song, ms, seconds = Song(fw, stock_bytes, 100, 100000), 0, []
    for _ in range(2000):
        seconds.append(ms // 1000)
        song.into = ms % 1000
        idle, = song()
        assert 20 < idle <= LONG
        ms += idle + 23
    assert set(range(seconds[-1])) <= set(seconds)


def poke(fw, state, at, value):
    """An int of a file's own state, at its offset in the 64-bit build."""
    C.c_int.from_address(C.addressof(fw.var(state, C.c_char)) + at).value = value


@pytest.mark.parametrize('why', ['video', 'airplay', 'receiver', 'wake', 'input', 'dlna', 'synclink', 'transfer', 'sleep', 'paused',
                                 'scan', 'soft', 'goodbye', 'wheel'])
def test_what_needs_ten_passes_a_second_keeps_them(fw, stock_bytes, st, why):  # noqa: F811
    song = Song(fw, stock_bytes)
    now = song.loop.clock.now
    want = [SHORT]
    if why == 'video':
        poke(fw, 'videos__vid', 12, 1)  # vid.pid
    elif why == 'airplay':
        fw.mock('airplayGetFlag', lambda *_: 2)
    elif why == 'receiver':
        fw.var('bt__recv_pageflag', C.c_ubyte).value = 2
    elif why == 'wake':
        st('wake_at', C.c_uint).value = now - O['WAKE_MS'] + 1
    elif why == 'input':
        st('last_input', C.c_uint).value = now - O['DARK_STILL_MS'] + 1
    elif why in ('dlna', 'synclink'):
        fw.var(f'g_{why}flag', C.c_ubyte).value = 1
    elif why == 'transfer':
        poke(fw, 'wifi_transfer__wt', 8, 1)  # wt.on
    elif why == 'sleep':
        C.c_ubyte.from_address(0xa527c8).value = 1
        C.c_int.from_address(0xa527c4).value = O['DARK_SLEEP_END_S'] + 1
        assert song() == [LONG]
        C.c_int.from_address(0xa527c4).value -= 1
    elif why == 'paused':
        song.status = 3
        fw.var('fw_ctx_g_dacoff_time', C.c_int).value = 30  # the DAC still counting down
    elif why == 'scan':
        stock_bytes(O['SCAN_THREAD']), stock_bytes(O['SCAN_DONE'])
        C.c_int.from_address(O['SCAN_THREAD']).value = 1
    elif why == 'soft':
        fw.var('crossfade__soft_rescue', C.c_ulonglong).value = 1 << 40
    elif why == 'goodbye':
        poke(fw, 'goodbye__bye', 16, 7)  # bye.timer
        assert fw.fn('goodbye_on', C.c_int)()
    elif why == 'wheel':
        st('tick_at', C.c_uint).value = now
        want = []
    assert song() == want


def queue(fw, kind, key=0xd, held=None):
    """An event into the loop's queue; held: its r, w, full and capacity once the event is in it."""
    posted = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_void_p)(lambda *_: 0)
    loop, event = C.create_string_buffer(0x100), C.create_string_buffer(0x40)
    struct.pack_into('<Q', loop, O['LOOP_POST'], C.cast(posted, C.c_void_p).value)
    if held:
        q = (C.c_ushort * 4)(*held)
        struct.pack_into('<Q', loop, O['LOOP_QUEUE'], C.addressof(q))
    struct.pack_into('<I', event, 0, kind)
    struct.pack_into('<I', event, O['EVENT_KEY'], key)
    fw.fn('ringnav_queue_event', C.c_int, C.c_void_p, C.c_void_p)(loop, event)


def test_a_key_ends_the_long_turn_and_a_held_one_keeps_the_short(fw, stock_bytes):  # noqa: F811
    song = Song(fw, stock_bytes)
    assert song() == [LONG]
    queue(fw, EVT_KEY_DOWN)
    assert song(10) == []       # the wait it ended, or the next
    assert song(10) == [SHORT]
    assert song(O['DARK_STILL_MS'] * 5) == [SHORT]  # still down
    queue(fw, EVT_KEY_UP)
    assert song(10) == []
    assert song(O['DARK_STILL_MS'] - 11) == [SHORT] and song(1) == [LONG]


@pytest.mark.parametrize('held, ends', [
    ((0, 1, 0, 20), 0), ((0, 9, 0, 20), 0), ((0, 10, 0, 20), 1), ((15, 4, 0, 20), 0), ((15, 5, 0, 20), 1), ((3, 3, 1, 20), 1)])
@pytest.mark.parametrize('kind', ['EVT_POINTER_FIRST', 'EVT_POINTER_ABORT'])
def test_a_touch_in_the_dark_ends_a_long_turn_only_as_the_queue_fills(fw, stock_bytes, held, ends, kind):  # noqa: F811
    """Stock's queue holds 20 and a finger in a pocket sends a move a frame: a second of them pushed out its press."""
    song = Song(fw, stock_bytes)
    assert song() == [LONG]
    queue(fw, O[kind], held=held)
    assert song(10) == ([] if ends else [LONG])  # the one it ended
    assert song(10) == [LONG]                    # and none after it


class Watch:
    """Stock's status sync asleep through ringnav_dark_usleep while the loop waits its long turn."""
    def __init__(self, fw, song):
        self.fw, self.song, self.woken = fw, song, fw.var('playback__loop_woken', C.c_int)
        self.sync = fw.fn('ringnav_dark_usleep', C.c_int, C.c_uint)

    def during(self, change):
        """One pass, change made and the sync's sleep begun in its wait: whether that ended it."""
        seen = []
        def wait(ms, *_):
            change()
            self.sync(200000)
            seen.append((ms, self.woken.value))
        self.fw.mock('sleep_ms', wait)
        self.song()
        (ms, woken), = seen
        return ms, woken


@pytest.mark.parametrize('what', ['nothing', 'stopped', 'cast', 'receiver', 'link', 'linked back', 'connecting', 'started', 'headset'])
def test_the_status_sync_ends_the_long_turn_on_a_change(fw, stock_bytes, what):  # noqa: F811
    song = Song(fw, stock_bytes)
    song()  # its word taken
    def change():
        if what == 'stopped':
            song.status = 1
        elif what == 'cast':
            fw.mock('airplayGetFlag', lambda *_: 2)
        elif what == 'receiver':
            fw.var('bt__recv_pageflag', C.c_ubyte).value = 2
        elif what == 'link':
            fw.var('bt_linkstatus', C.c_ubyte).value = 1
        elif what == 'linked back':
            fw.var('bt_backlinkstatus', C.c_ubyte).value = 1
        elif what == 'started':
            fw.var('fw_ctx_bt_initstatus', C.c_int).value = 101
        elif what == 'connecting':
            fw.var('fw_ctx_bt_connectstatus', C.c_int).value = 1
        elif what == 'headset':
            fw.var('fw_ctx_a2dp_eventstate', C.c_int).value = 3
    assert Watch(fw, song).during(change) == (LONG, what != 'nothing')


def test_the_status_sync_leaves_a_short_turn_alone(fw, stock_bytes):  # noqa: F811
    song = Song(fw, stock_bytes, sec=190)
    song()
    assert Watch(fw, song).during(lambda: setattr(song, 'status', 1)) == (SHORT, 0)


# Now Playing's 250 ms timer calls its update through ringnav_np_tick (NP_TICK in tools/build.py).
UPDATE = 0x540a28
FLAGS = ('g_autochange_flag', 'g_forcerefresh_flag', 'g_playcover_finishflag')  # what the update consumes
PAINTED = 'painted'


class NowPlaying:
    """The page in front, stock's update and the window manager's paint in one log."""
    def __init__(self, fw, st):
        self.fw, self.log, self.top = fw, [], 0x5100
        self.lit = fw.var('g_backlight_status', C.c_ubyte)
        self.lit.value = 1
        self.update = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_int)(lambda win, force: self.log.append((win, force)) or 0)
        self.saved = C.string_at(UPDATE, 12)
        claim(UPDATE)
        C.memmove(UPDATE, b'\x48\xb8' + struct.pack('<Q', C.cast(self.update, C.c_void_p).value) + b'\xff\xe0', 12)
        self.wm = Wm(fw)
        self.wm.paint = Wm.PAINT(lambda wm: self.log.append(PAINTED) or 0)
        struct.pack_into('<Q', self.wm.vtable, 0xc, C.cast(self.wm.paint, C.c_void_p).value)
        fw.mock('window_manager_get_top_window', lambda *_: self.top)
        fw.mock('widget_get_prop_str', lambda w, key, default, *_: default)
        st('np_win', C.c_void_p).value = 0x5100
        self.st = st
        self.song(b'A')
        self.frame()
        self.log.clear()

    def song(self, title):
        id3 = self.fw.var('fw_ctx_g_play_id3_info', C.c_char * 2716)
        C.memmove(C.addressof(id3) + O['ID3_TITLE'], title + b'\0', len(title) + 1)

    def tick(self, force=0):
        return self.fw.fn('ringnav_np_tick', C.c_int, C.c_void_p, C.c_int)(0x5100, force)

    def frame(self):
        self.log.clear()
        self.wm.call(self.wm.p)
        return list(self.log)

    def close(self):
        C.memmove(UPDATE, self.saved, 12)
        assert not libc.mprotect(UPDATE & ~0xfff, 0x2000, 3)


@pytest.fixture
def page(fw, st):
    made = NowPlaying(fw, st)
    yield made
    made.close()


def test_a_minute_dark_runs_no_update(page):
    page.lit.value = 0
    assert [page.tick() for _ in range(240)] == [0] * 240 and page.log == []


@pytest.mark.parametrize('flag', FLAGS)
def test_a_dark_tick_with_a_flag_up_runs_the_update(fw, page, flag):
    page.lit.value = 0
    fw.var(flag, C.c_ubyte).value = 1
    page.tick()
    assert page.log == [(0x5100, 0)] and page.st('np_stale', C.c_ubyte).value == 0


@pytest.mark.parametrize('stream', [0xf1, 0xf2])
def test_a_dark_tick_on_a_stream_or_forced_runs_the_update(fw, page, stream):
    page.lit.value = 0
    page.tick(1)
    fw.mock('mclGetPlayType', lambda *_: stream)
    page.tick()
    assert page.log == [(0x5100, 1), (0x5100, 0)]


def test_a_lit_tick_runs_the_update_as_stock(page):
    page.tick(), page.tick(1)
    assert page.log == [(0x5100, 0), (0x5100, 1)]


def test_the_first_lit_frame_updates_before_it_paints_and_only_once(page):
    page.lit.value = 0
    for _ in range(3):
        page.tick()
    page.lit.value = 1
    assert [page.frame(), page.frame()] == [[(0x5100, 0), PAINTED], [PAINTED]]


def test_songs_changed_in_the_dark_are_drawn_by_one_forced_update(page):
    page.lit.value = 0
    for title in (b'B', b'C', b'D'):
        page.tick()
        page.song(title)
    page.tick()
    page.lit.value = 1
    assert [page.frame(), page.frame()] == [[(0x5100, 1), PAINTED], [PAINTED]]


def test_under_the_volume_bar_the_first_lit_frame_updates_too(page):
    """The page shows around the bar, and stock's timer ran whatever was in front of it."""
    page.lit.value = 0
    page.tick()
    page.lit.value, page.top = 1, 0x5200
    assert [page.frame(), page.frame()] == [[(0x5100, 0), PAINTED], [PAINTED]]


def test_a_page_never_dark_is_updated_by_nothing_but_its_timer(page):
    assert page.frame() == [PAINTED]
    page.lit.value = 0
    page.lit.value = 1
    assert page.frame() == [PAINTED]


def test_the_lyrics_are_at_their_line_on_waking(fw, st):
    """An update owed from the dark puts the line where it is, as a dark follow did, not gliding from the old one."""
    lrc = lyrics(fw, st, PageUi(fw), np=True)
    st('np_stale', C.c_ubyte).value = 1
    follow(fw, lrc, 60)
    assert fw.calls('scroll_view_scroll_to') and st('lyric_glide').value == 0


# The rest.
@pytest.mark.parametrize('on', [0, 1])
def test_crossfade_looks_up_each_row_once_when_on_and_neither_when_off(fw, mcl, low, on):  # noqa: F811
    fade = Fade(fw, mcl, low, {'XFADE': on, 'XFADESEC': 7})
    fade.load('A', 'B')
    poll = fw.fn('xfade_poll', None, C.c_int, C.c_int)
    poll(1, 0), poll(1, 0)
    assert [a[1] for _, a in fw.calls('fw_deque_at')] == [0, 1, 0, 1] * on
    assert fade.shared[XFADE] == 7000 * on
    if not on:
        assert not fw.calls('mclGetPlayStatus')


def test_the_state_record_formats_only_a_change(fw):
    poll, wrote = fw.fn('system__state_poll', None), []
    fw.mock('mclGetPlayStatus', lambda *_: 2)
    fw.mock('fw_rename', lambda *_: wrote.append(1) or 0)
    cap = fw.var('fw_ctx_g_power_capacity', C.c_int)
    fw.mock('fw_fopen', lambda *_: 0x100)
    fw.mock('fw_fwrite', lambda data, size, n, *_: wrote.append(C.string_at(data, size * n)) or n)
    lines = []
    for lit, usb, pct, times in ((1, 0, 57, 5), (0, 0, 57, 5), (0, 1, 57, 3), (0, 1, 56, 3), (0, 1, 130, 2), (0, 1, 100, 4)):
        g(fw, 'g_backlight_status', lit), g(fw, 'g_usbdet_value', usb)
        cap.value = pct
        for _ in range(times):
            before = len([w for w in wrote if w != 1])
            poll()
            lines += [w for w in wrote if w != 1][before:]
    assert lines == [b'screen:%s power:running cable:%s battery:%d play:playing out:jack\n' % line for line in (
        (b'on', b'out', 57), (b'off', b'out', 57), (b'off', b'in', 57), (b'off', b'in', 56), (b'off', b'in', 100))]


@pytest.mark.parametrize('why, resets', [('idle', 0), ('off', 0), ('playing', 1), ('cable', 1), ('scan', 1)])
def test_auto_power_off_counts_idle_time_only(fw, stock_bytes, why, resets):  # noqa: F811
    now = [5000]
    fw.mock('time_now_ms', lambda *_: now[0])
    stock_bytes(O['SCAN_THREAD']), stock_bytes(O['SCAN_DONE'])
    g(fw, 'g_savepower_mode', 0 if why == 'off' else 4)
    if why in ('playing', 'off'):
        fw.mock('mclGetPlayStatus', lambda *_: 2)
    elif why == 'cable':
        g(fw, 'g_usbdet_value', 1)
    elif why == 'scan':
        C.c_int.from_address(O['SCAN_THREAD']).value = 1
    poll = fw.fn('system__apo_poll', None)
    for _ in range(30):
        poll()
        now[0] += 100
    calls = [c[1][:3] for c in fw.calls('reset_poweroptions_timer')]
    assert calls == [(0, 1, 0)] * 3 * resets  # Auto Power Off's count alone, once a second


@pytest.mark.parametrize('was, standby, marked, now, wrote', [
    (0, 0, 0, 4, [(4, b'SYSSET', b'SAVEPOWERMODE'), (1, b'Q2POD', b'APOTEN')]),  # from 1.9.8, never set
    (0, 1, 0, 0, [(1, b'Q2POD', b'APOTEN')]),  # Standby After 5 Minutes stays, and alone
    (2, 0, 0, 2, [(1, b'Q2POD', b'APOTEN')]),  # a time picked stays
    (4, 0, 0, 4, [(1, b'Q2POD', b'APOTEN')]),  # a new install: marked, so its Off stays too
    (0, 0, 1, 0, []), (3, 0, 1, 3, [])])  # Off picked after it stays
def test_auto_power_off_takes_ten_minutes_once(fw, was, standby, marked, now, wrote):
    got = []
    fw.mock('write_int_config', lambda v, sec, key, *_: got.append((v, C.string_at(sec), C.string_at(key))) or 0)
    def read(path, sec, key, out, default, *_):
        C.memmove(out, b'1\0' if marked and C.string_at(key) == b'APOTEN' else C.string_at(default) + b'\0', 2)
        return 0
    fw.mock('toolsReadConfig', read)
    g(fw, 'g_savepower_mode', was)
    g(fw, 'g_standbyflag', standby)
    first = fw.fn('system__apo_first', None)
    first(), first()
    assert fw.var('g_savepower_mode', C.c_ubyte).value == now and got == wrote
    assert len(fw.calls('reset_poweroptions_timer')) == (was != now)


def test_a_first_start_turns_off_after_ten_idle_minutes():
    stock = b'[PLAYSET]\nCOVERMODE=1\n[SYSSET]\nTIMEZONE=22\nSTANDBYMODE=1\nSAVEPOWERMODE=0\nWHEELMODE=1\nNAVHIDE=0'
    made = host.tools_build.default_config(stock)
    assert b'\nSTANDBYMODE=0\nSAVEPOWERMODE=4\n' in made and made.count(b'SAVEPOWERMODE') == 1
