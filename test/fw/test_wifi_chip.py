"""wifi_chip.c: the Wi-Fi chip goes off 30 s after Wi-Fi and Bluetooth are both off, and never while stock would refuse its
own switch."""
import ctypes as C

import pytest

from conftest import O

OFF = b'/usr/bin/q2wlan off &'


class Q2:
    def __init__(self, fw):
        self.fw, self.now, self.ran, self.gone, self.there = fw, 1 << 20, [], [], True
        fw.mock('time_now_ms', lambda *_: self.now & 0xffffffff)
        fw.mock('fw_system', lambda s, *_: self.ran.append(C.string_at(s)) or 0)
        fw.mock('fw_unlink', lambda s, *_: self.gone.append(C.string_at(s)) or 0)
        fw.mock('fw_access', lambda *_: 0 if self.there else -1)
        self.poll = fw.fn('wifi_chip_poll', None)
        C.c_int.from_address(O['NET_TYPE']).value = 2

    def set(self, name, value):
        (C.c_int.from_address(O[name]) if name in O else self.fw.var(name, C.c_ubyte)).value = value

    def wait(self, ms):
        for _ in range(ms // 250):
            self.now += 250
            self.poll()


@pytest.fixture
def q2(fw):
    return Q2(fw)


def test_the_chip_goes_off_half_a_minute_after_both_radios(q2):
    q2.poll()
    q2.wait(29000)
    assert q2.ran == []
    q2.wait(2500)
    assert q2.ran == [OFF]
    q2.there = False  # off: nothing more to do
    q2.wait(120000)
    assert q2.ran == [OFF]
    q2.there = True  # back after a Standby
    q2.wait(31500)
    assert q2.ran == [OFF, OFF]


@pytest.mark.parametrize('radio', ['g_wififlag', 'g_bluetoothflag'])
def test_a_radio_in_use_keeps_it_on_and_starts_the_wait_again(q2, radio):
    q2.set(radio, 1)
    q2.wait(120000)
    assert q2.ran == []
    q2.set(radio, 0)
    q2.wait(28000)
    assert q2.ran == []
    q2.wait(4000)
    assert q2.ran == [OFF]


@pytest.mark.parametrize('name,refused,ready', [('NET_TYPE', 1, 2), ('wifi_initstatus', 2, 0), ('wifi_connectstatus', 1, 2),
                                                ('g_testmode_flag', 1, 0), ('g_poweroff_state', 2, 0), ('g_guideflag', 1, 0)])
def test_it_waits_while_stock_would_refuse_its_own_switch(q2, name, refused, ready):
    q2.set(name, refused)
    q2.wait(90000)
    assert q2.ran == []
    q2.set(name, ready)
    q2.wait(32000)
    assert q2.ran == [OFF]


def test_wifi_off_again_calls_off_a_start_still_waiting(q2):
    q2.set('g_wififlag', 1)
    q2.wait(1000)
    assert q2.gone == []
    q2.set('g_wififlag', 0)
    q2.poll()
    q2.poll()
    assert q2.gone == [b'/tmp/q2-wlan.want']


def test_the_clocks_wrap_is_no_wait_over(q2):
    q2.now = (1 << 32) - 10000
    q2.wait(28000)
    assert q2.ran == []
    q2.wait(4000)
    assert q2.ran == [OFF]
