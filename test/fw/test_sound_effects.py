"""sound_effects.c: Real Surround Sound and Non-Oversampling start off and keep a saved choice, a Bluetooth device
with no class is asked about ever more seldom, and hciplayer's word that the screen is off mid-track (DARK_FILE)."""
import ctypes as C

import pytest

from conftest import O
from test_crossfade import Config, Shared
from test_nav_loop import Scheduling

MAC, OTHER = b'AA:BB:CC:DD:EE:FF', b'11:22:33:44:55:66'
SR_ALL, SR_WIRED, SR_BT = range(3)
DARK = '/tmp/q2dark'


def on(fw, i):
    return fw.fn('sound_effects__sr_on', C.c_int, C.c_int)(i)


def nos_boot(fw):
    fw.fn('nos_boot', None)()


def test_both_start_off_and_the_two_under_surround_on(fw):
    config = Config(fw)
    assert [on(fw, i) for i in (SR_ALL, SR_WIRED, SR_BT)] == [0, 1, 1]
    assert fw.fn('nos_on', C.c_int)() == 0
    assert not config.written


@pytest.mark.parametrize('saved', [0, 1])
def test_a_saved_choice_stays(fw, saved):
    Config(fw, {'SURROUND': saved, 'SURROUNDWIRED': 1 - saved, 'SURROUNDBT': saved, 'NONOVERSAMPLING': saved})
    assert [on(fw, i) for i in (SR_ALL, SR_WIRED, SR_BT)] == [saved, 1 - saved, saved]
    assert fw.fn('nos_on', C.c_int)() == saved


@pytest.mark.parametrize('values, written', [
    ({'FILTER': 4}, [('FILTER', 3)]),                        # an update from 1.9.8 with nothing chosen: the Q2's own filter again
    ({'FILTER': 3}, []), ({}, [('FILTER', 3)]),
    ({'FILTER': 4, 'NONOVERSAMPLING': 1}, []),               # chosen on: left alone
    ({'FILTER': 3, 'NONOVERSAMPLING': 1}, [('FILTER', 4)]),
])
def test_boot_leaves_the_filter_the_switch_says(fw, values, written):
    config = Config(fw, values)
    nos_boot(fw)
    assert config.written == written


class Info:
    """bluetoothd's folder with one adapter, and each device's info file; looks: when one was looked for."""
    def __init__(self, fw):
        self.now, self.files, self.looks, self.left = 100000, {}, [], []
        self.entry = C.create_string_buffer(b'\0' * 11 + b'00:11:22:33:44:55\0', 268)
        fw.mock('time_now_ms', lambda *_: self.now)
        fw.mock('fw_opendir', lambda *_: self.look())
        fw.mock('fw_readdir', lambda *_: C.addressof(self.left.pop()) if self.left else 0)
        fw.mock('fw_fopen', lambda path, *_: 0x77 if C.string_at(path).rsplit(b'/', 2)[1] in self.files else 0)
        fw.mock('fw_fread', self.read)
        self.speaker = fw.fn('sound_effects__bt_speaker', C.c_int, C.c_char_p)

    def look(self):
        self.looks.append(self.now - 100000)
        self.left = [self.entry]
        return 0x66

    def read(self, out, size, n, *_):
        text = next(iter(self.files.values()))[:n]
        C.memmove(out, text, len(text))
        return len(text)


@pytest.mark.parametrize('cls, speaker', [(b'0x240404', 0), (b'0x240414', 1), (b'0x240420', 1), (b'0x240418', 0), (b'0x5a020c', 0)])
def test_a_known_class_is_read_once(fw, cls, speaker):
    info = Info(fw)
    info.files[MAC] = b'[General]\nName=X\nClass=' + cls + b'\n'
    for _ in range(10):
        assert info.speaker(MAC) == speaker
        info.now += 500
    assert info.looks == [0]


def test_an_unknown_class_is_asked_ever_more_seldom_then_every_8_s(fw):
    info = Info(fw)
    info.files[MAC] = b'[General]\nName=X\n'
    for _ in range(80):  # 40 s of surround_poll's half seconds
        assert info.speaker(MAC) == 0
        info.now += 500
    assert info.looks == [0, 500, 1500, 3500, 7500, 15500, 23500, 31500, 39500]


def test_a_class_that_comes_later_is_noticed(fw):
    info = Info(fw)
    for _ in range(3):
        assert info.speaker(MAC) == 0
        info.now += 500
    info.files[MAC] = b'[General]\nClass=0x240414\n'  # a speaker, 1.5 s on
    assert info.speaker(MAC) == 1
    looks = len(info.looks)
    info.now += 60000
    assert info.speaker(MAC) == 1 and len(info.looks) == looks


def test_another_device_is_asked_about_at_once(fw):
    info = Info(fw)
    for _ in range(20):
        info.speaker(MAC)
        info.now += 500
    looks = len(info.looks)
    info.speaker(OTHER)
    assert len(info.looks) == looks + 1


def test_a_new_connection_starts_the_asking_over(fw):
    info, way = Info(fw), [0]
    Config(fw, {'SURROUND': 1})
    for _ in range(20):
        info.speaker(MAC)
        info.now += 500
    looks = len(info.looks)
    info.speaker(MAC)
    assert len(info.looks) == looks  # 8 s apart by now
    fw.mock('mclGetOutputWay', lambda *_: way[0])
    fw.fn('surround_poll', None)()   # the headset gone: the jack's turn
    info.speaker(MAC)
    assert len(info.looks) == looks + 1


@pytest.mark.parametrize('sec, lit, status, repeat, want', [
    (60, 0, 2, 0, 1), (60, 1, 2, 0, 0),   # mid-track, dark and lit
    (1, 0, 2, 0, 0), (193, 0, 2, 0, 0),   # a track's first two seconds and last seven
    (60, 0, 3, 0, 0), (60, 0, 2, 1, 0),   # paused; A-B Repeat
])
def test_hciplayer_hears_of_a_dark_mid_track(fw, sec, lit, status, repeat, want):
    shared = Shared(fw)
    sched = Scheduling(fw, sec=60, lit=0)
    sched.run()
    assert shared[DARK] == 1
    sched.sec, sched.status = sec, status
    fw.var('g_backlight_status', C.c_ubyte).value = lit
    fw.var('fw_ctx_g_repeatinfo', C.c_ubyte).value = repeat
    sched.clock.now += 1  # the very next pass, whether stock's scheduling runs in it or not
    sched.run()
    assert shared[DARK] == want


def test_the_file_is_made_at_0_on_the_first_pass(fw):
    """Lit and with nothing playing: one an earlier demo left at 1 is not what hciplayer finds."""
    shared = Shared(fw)
    Scheduling(fw, sec=60, lit=1, status=1).run()
    assert DARK in shared.files and shared[DARK] == 0


class Chain:
    """hciplayer as demo sees it: whether it has a song (MCL_ACTIVE), and its filter, which is in once stock's message
    reaches it and then counts its blocks (peq_player.c play). Headphones in the 3.5 mm jack."""
    def __init__(self, fw, **config):
        self.fw, self.now, self.status, self.sent, self.filter = fw, 100000, 2, [], 0
        Config(fw, {'SURROUND': 1, **config})
        self.shared = Shared(fw)
        self.active = C.c_ubyte.from_address(O['MCL_ACTIVE'])
        self.active.value = 1
        fw.mock('time_now_ms', lambda *_: self.now)
        fw.mock('mclGetPlayStatus', lambda *_: self.status)
        fw.mock('mclGetOutputWay', lambda *_: 0)
        fw.mock('stock_eq_trampoline', self.message)
        fw.var('g_headset_output', C.c_byte).value = 0
        fw.var('g_po_status', C.c_byte).value = 1
        self.poll = fw.fn('surround_poll', None)

    def message(self, *_):
        self.sent.append(self.now - 100000)
        if self.active.value or self.status == 1:  # as mclSetEq
            self.filter = 1
        return 0

    def run(self, ms):
        for _ in range(ms // 500):
            self.poll()
            self.now += 500
            if self.filter and self.status == 2 and self.active.value and CHAIN in self.shared.files:
                self.shared.files[CHAIN].value += 16


CHAIN, SURROUND = '/tmp/q2chain', '/tmp/q2surround'


def test_surround_puts_the_filter_in_once(fw):
    c = Chain(fw)
    c.run(60000)
    assert c.sent == [0] and c.shared[SURROUND] == 1


def test_no_message_goes_out_while_hciplayer_has_no_song(fw):
    """A video's song set aside is paused with none there: a message then was dropped, and taken as done."""
    c = Chain(fw)
    c.status, c.active.value = 3, 0
    c.run(5000)
    assert not c.sent
    c.status, c.active.value = 2, 1
    c.run(1000)
    assert c.sent == [5000] and c.filter


@pytest.mark.parametrize('eq', [0, 1])
def test_a_lost_message_is_sent_again_until_the_filter_counts(fw, eq):
    c = Chain(fw)
    fw.var('peq_chained', C.c_int).value = 1  # sent before hciplayer had connected
    fw.var('g_equalizer_flag', C.c_ubyte).value = eq
    c.run(1000)
    assert c.sent == [0] and c.filter
    c.run(30000)
    assert c.sent == [0]


def test_a_switch_turned_on_finds_the_filter_that_is_in(fw):
    c = Chain(fw)
    c.run(3000)
    c.fw.var('sound_effects__fx1', C.c_int * 2)[1] = 0  # the switch, off
    c.run(20000)
    c.fw.var('sound_effects__fx1', C.c_int * 2)[1] = 1
    c.run(5000)
    assert c.sent == [0] and c.shared[SURROUND] == 1


def test_a_pause_is_no_lost_message(fw):
    c = Chain(fw)
    c.run(3000)
    c.status = 3
    c.run(120000)
    c.status = 2
    c.run(10000)
    assert c.sent == [0]


def test_a_format_with_no_filters_is_asked_ever_more_seldom(fw):
    c = Chain(fw)
    fw.mock('stock_eq_trampoline', lambda *_: c.sent.append(c.now - 100000))
    c.run(250000)
    assert c.sent == [0, 2000, 6000, 14000, 30000, 62000, 122000, 182000, 242000]
