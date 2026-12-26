"""Up Next's rows (playback_rows) and its Move (playback_move_row): each song of the queue once, whatever repeats, and a
move that never adds a row."""
import ctypes as C
import random

import pytest

from test_playback import ONE_PASS, REPEAT_ALL, REPEAT_GROUP, Player

MAX = 500


@pytest.fixture
def player(fw, mcl):
    return Player(fw, mcl)


def rows(player, limit=MAX):
    out, cur = (C.c_uint * limit)(), C.c_uint()
    n = player.fw.fn('playback_rows', C.c_uint, C.POINTER(C.c_uint), C.c_uint, C.POINTER(C.c_uint))(out, limit, cur)
    return list(out[:n]), cur.value


def move(player, a, b, limit=MAX):
    return player.fw.fn('playback_move_row', C.c_int, C.c_uint, C.c_uint, C.c_uint)(a, b, limit)


def album(player, n=10, pos=0):
    """One album of n songs in its order, playing from pos."""
    player.load([player.song(b'/m/A/%02d.flac' % t, b'A', track=t + 1) for t in range(n)], pos)


def advanced(player, shuffle, repeat):
    assert player.set(0, shuffle) == 1 and player.set(1, repeat) == 1


def once(listed, n):
    assert sorted(listed) == list(range(n))


@pytest.mark.parametrize('shuffle', range(5))
def test_an_album_on_repeat_all_is_listed_once_at_every_song_of_every_pass(player, shuffle):
    album(player, pos=3)
    advanced(player, shuffle, REPEAT_ALL)
    for _ in range(35):
        listed, cur = rows(player)
        once(listed, 10)
        assert listed[cur] == player.mcl.pos
        assert player.next(1) >= 0
        if cur + 1 < 10:
            assert player.mcl.pos == listed[cur + 1]  # the row under the playing one is what then plays


@pytest.mark.parametrize('shuffle', range(5))
def test_a_song_taken_down_row_by_row_stops_at_the_last_and_up_at_the_first(player, shuffle):
    album(player)
    advanced(player, shuffle, REPEAT_ALL)
    player.run(4)
    listed, cur = rows(player)
    for held in (listed[6], listed[1], listed[cur]):  # to come, played, playing
        for step in (1, -1):
            while True:
                before, _ = rows(player)
                at = before.index(held)
                if not 0 <= at + step < len(before):
                    break
                assert move(player, at, at + step) == 1
                after, now = rows(player)
                want = before[:]
                want[at], want[at + step] = want[at + step], want[at]
                assert after == want and after[now] == player.mcl.pos
            assert move(player, at, at + step) == 0 or at + step < 0  # no row there
    once(rows(player)[0], 10)


def test_moves_at_random_never_add_or_lose_a_row(player):
    rng = random.Random(8)
    album(player)
    for shuffle in range(5):
        advanced(player, shuffle, REPEAT_ALL)
        for _ in range(120):
            what = rng.random()
            if what < .2:
                assert player.next(rng.random() < .5) >= 0
            elif what < .3:
                assert player.prev() == 1 or True
            elif what < .35:
                player.fw.fn('playback_move', C.c_int, C.c_uint)(rng.randrange(10))  # Play Next
            else:
                before, _ = rows(player)
                a, b = rng.randrange(10), rng.randrange(10)
                assert move(player, a, b) == 1
                before.insert(b, before.pop(a))
                assert rows(player)[0] == before
            listed, cur = rows(player)
            once(listed, 10)
            assert listed[cur] == player.mcl.pos


@pytest.mark.parametrize('repeat', [ONE_PASS, REPEAT_ALL])
def test_what_is_moved_plays_where_it_was_put(player, repeat):
    album(player)
    advanced(player, 1, repeat)
    listed, cur = rows(player)
    assert cur == 0 and move(player, 2, 9) == 1
    listed.append(listed.pop(2))
    assert player.run(9) == listed[1:]


def test_a_repeated_group_is_listed_once(player):
    player.load(player.albums(4, 3))
    advanced(player, 0, REPEAT_GROUP)
    for _ in range(9):
        listed, _ = rows(player)
        assert len(listed) == len(set(listed)) and {player.album(i) for i in listed} == {player.album(player.mcl.pos)}
        player.next(1)


@pytest.mark.parametrize('mode', [0, 3])  # List Play, Repeat All
def test_stocks_own_order_is_the_queue_and_stops_at_its_ends(player, mode):
    album(player, pos=2)
    player.mcl.mode = mode
    assert rows(player) == (list(range(10)), 2)
    assert move(player, 9, 10) == 0 and move(player, 4, 20) == 0
    assert rows(player) == (list(range(10)), 2) and len(player.deques[player.handle]) == 10


@pytest.mark.parametrize('following', [0, 1])  # added at the end, as Start Mix's next songs are; Play Next
def test_songs_going_in_leave_what_was_moved_where_it_is(fw, player, following):
    album(player, pos=2)
    advanced(player, 0, ONE_PASS)
    player.run(2)
    assert rows(player) == ([2, 3, 4, 5, 6, 7, 8, 9], 2)
    assert move(player, 3, 7) == 1 and move(player, 6, 1) == 1
    assert rows(player) == ([2, 9, 3, 4, 6, 7, 8, 5], 3)
    at = 5 if following else 10
    player.deques[player.handle][at:at] = [player.song(b'/n/%d' % k) for k in range(2)]
    fw.fn('playback_insert', None, C.c_uint, C.c_uint, C.c_int)(at, 2, following)
    want = [2, 11, 3, 4, 5, 6, 8, 9, 10, 7] if following else [2, 9, 3, 4, 6, 7, 8, 5, 10, 11]
    assert rows(player) == (want, 3)
    assert player.run(20) == want[4:]


def test_what_played_past_the_rows_stays_in_the_history(player):
    """More played than the rows show: a move keeps it for Previous, and Repeat All lists none of it as still to come."""
    album(player, 40)
    advanced(player, 1, REPEAT_ALL)
    player.run(29)
    listed, cur = rows(player, 20)
    assert cur == 10 and len(listed) == 20 and listed == player.history()[19:30] + [
        i for i in player.order()[30:39]]
    history = player.history()
    assert move(player, 0, 1, 20) == 1
    want = history[:]
    want[19], want[20] = want[20], want[19]
    assert player.history() == want
    listed, cur = rows(player, 60)
    assert len(listed) == 40 and cur == 29
