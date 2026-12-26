"""The song a video interrupts (playback.c playback_hold, videos.c video_start): back paused at its place."""
import ctypes as C

import pytest

from conftest import O
from test_playback import FOLDER, LIBRARY, Player

STOPPED, PLAYING, PAUSED = 1, 2, 3
TOTAL, SEC = 2, 3


class Stock(Player):
    """Stock's stop and Play as V1.39's code does them, on the player's own globals."""
    def __init__(self, fw, mcl):
        super().__init__(fw, mcl)
        self.starts, self.refuse, self.pid = [], False, 0
        self.info = (C.c_int * 13).from_address(O['MCL_INFO'])
        self.active = C.c_ubyte.from_address(O['MCL_ACTIVE'])
        fw.mock('mclGetPlayStatus', lambda *_: mcl.status)
        fw.mock('player_stop', self.stop)
        fw.mock('mclSetStartSeekTime', lambda s, *_: setattr(mcl, 'start_seek', C.c_int(s).value))
        fw.mock('mclGetPlayTime', self.times)
        fw.mock('player_play_pause', lambda *_: self.play())
        fw.mock('stock_pause_trampoline', self.pause)
        fw.mock('stock_auto_change_trampoline', lambda *_: 7)
        fw.mock('fw_fork', lambda *_: self.pid)
        fw.mock('fw_waitpid', lambda *_: 0 if self.running else self.pid)
        self.play = fw.fn('ringnav_play_pause', C.c_int)
        self.held_poll = fw.fn('playback__held_poll', None)
        self.auto = fw.fn('ringnav_auto_change', C.c_int)
        self.seek = fw.fn('playback_paused_seek', C.c_int, C.c_int)
        self.running = False
        mcl.start_seek, mcl.type = -1, LIBRARY

    def times(self, sec, total, *_):
        C.c_int.from_address(sec).value, C.c_int.from_address(total).value = self.info[SEC], self.info[TOTAL]
        return 1

    def stop(self, *_):
        if self.active.value:  # mclStop zeroes the times only then
            C.memset(O['MCL_INFO'], 0, 0x34)
        self.active.value, self.mcl.status, self.mcl.start_seek = 0, STOPPED, -1
        return 0

    def start(self, sec, total=200, status=PLAYING):
        self.info[SEC], self.info[TOTAL], self.active.value, self.mcl.status = sec, total, 1, status

    def pause(self, *_):
        if self.mcl.status == STOPPED:
            if not self.refuse and self.fw.fn('playback_start_fits', C.c_int)():
                self.starts.append(self.mcl.start_seek)
                self.start(max(self.mcl.start_seek, 0))
                self.mcl.start_seek = -1
        else:
            self.mcl.status = 5 - self.mcl.status
        return 1

    def video(self, pid=4321):
        self.pid, self.running = pid, True
        self.fw.fn('books_video', C.c_int, C.c_char_p)(b'/mnt/mmc/Videos/a.mp4')

    def over(self):
        self.running = False
        self.fw.fn('video_poll', None)()
        self.held_poll()


@pytest.fixture
def stock(fw, mcl):
    s = Stock(fw, mcl)
    s.load([s.song(b'/m/%d.flac' % i) for i in range(3)], 1)
    return s


@pytest.mark.parametrize('was', (PLAYING, PAUSED))
@pytest.mark.parametrize('queue', (FOLDER, LIBRARY))
def test_the_song_is_paused_at_its_place_and_play_goes_on_from_it(stock, was, queue):
    stock.mcl.type = queue
    stock.start(83, status=was)
    stock.video()
    stock.held_poll()
    assert stock.mcl.status == STOPPED and stock.info[SEC] == 0  # nothing of it while the video plays
    stock.over()
    assert stock.mcl.status == PAUSED and (stock.info[SEC], stock.info[TOTAL]) == (83, 200)
    assert stock.auto() == 1 and stock.mcl.start_seek == -1  # no next song, and no place left for another to start at
    stock.play()
    assert stock.starts == [83] and stock.mcl.status == PLAYING and stock.auto() == 7


def test_a_video_that_does_not_start_gives_it_back_too(stock):
    stock.start(83)
    stock.video(pid=-1)
    stock.held_poll()
    assert stock.mcl.status == PAUSED and stock.info[SEC] == 83


def test_a_second_video_keeps_the_place(stock):
    stock.start(83)
    for _ in range(2):
        stock.video()
        stock.held_poll()
        stock.over()
    stock.play()
    assert stock.starts == [83]


def test_nothing_playing_stays_stopped(stock):
    stock.mcl.status = STOPPED
    stock.video()
    stock.over()
    assert stock.mcl.status == STOPPED


def test_another_song_starts_at_its_own_beginning(stock):
    stock.start(83)
    stock.video()
    stock.over()
    stock.mcl.pos = 2
    assert stock.fw.fn('playback_start_fits', C.c_int)() == 1  # mclStartPlayer's hook, a song picked
    assert stock.mcl.status == STOPPED and stock.mcl.start_seek == -1 and stock.info[SEC] == 0


def test_a_stop_while_put_aside_drops_it(stock):
    stock.start(83)
    stock.video()
    stock.over()
    stock.stop()  # Update Library, Dismiss Queue
    stock.held_poll()
    assert stock.mcl.status == STOPPED and (stock.info[SEC], stock.info[TOTAL]) == (0, 0)


def test_a_seek_moves_the_place(stock):
    stock.start(83)
    stock.video()
    stock.over()
    assert stock.seek(120) == 1 and stock.info[SEC] == 120 and stock.mcl.status == PAUSED
    stock.play()
    assert stock.starts == [120]


def test_a_seek_waiting_for_play_is_the_place(stock):
    stock.start(83, status=PAUSED)
    assert stock.seek(150) == 0  # hciplayer's own: it plays from there, still telling 83
    stock.video()
    stock.over()
    assert stock.info[SEC] == 150


def test_play_refused_leaves_it_paused(stock):
    stock.start(83)
    stock.video()
    stock.over()
    stock.refuse = True  # no card, say
    stock.play()
    assert stock.mcl.status == PAUSED and stock.info[SEC] == 83 and stock.mcl.start_seek == -1
    stock.refuse = False
    stock.play()
    assert stock.starts == [83]
