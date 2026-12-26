"""song_moves.c: a song put in another folder keeps what is kept under its path's key: matched by its tags, then its file
name; two that fit alike are not guessed between; one gone for a while finds its own when it comes back."""
import ctypes as C

import pytest

from conftest import Card
from test_playlist_art import real_sqlite
from test_playlist_repair import build


class Moves:
    def __init__(self, fw, path):
        self.fw, self.path, self.card = fw, path, Card(fw)
        self.lib, _ = real_sqlite(fw, path)

    def scan(self, *songs):
        """The library as a scan left it: (path, title[, artist]) each."""
        self.path.unlink(missing_ok=True)
        build(self.path, [(i + 1, s[0], s[1], 'Album', s[2] if len(s) > 2 else 'Band', 0, 0) for i, s in enumerate(songs)])
        db = C.c_void_p()
        assert self.lib.sqlite3_open(str(self.path).encode(), C.byref(db)) == 0
        self.fw.fn('moves_read', None, C.c_void_p)(db)
        self.lib.sqlite3_close(db)

    def key(self, path):
        return self.fw.fn('key_of', C.c_uint, C.c_char_p, C.c_int)(path.encode(), 0)

    def moved(self, a, b):
        """Whether what was kept for a is b's now."""
        now = self.fw.fn('song_moves__moved', C.c_uint, C.c_uint, C.c_uint)(self.key(a), 0)
        assert now in (self.key(a), self.key(b))
        return now == self.key(b)


@pytest.fixture
def moves(fw, tmp_path):
    return Moves(fw, tmp_path/'database.db')


def test_a_song_in_another_folder_keeps_its_own(moves):
    moves.scan(('/mnt/mmc/a.flac', 'Alpha'), ('/mnt/mmc/b.flac', 'Beta'))
    moves.scan(('/mnt/mmc/New/a.flac', 'Alpha'), ('/mnt/mmc/b.flac', 'Beta'))
    assert moves.moved('/mnt/mmc/a.flac', '/mnt/mmc/New/a.flac') and not moves.moved('/mnt/mmc/b.flac', '/mnt/mmc/New/a.flac')


def test_a_song_renamed_too_is_known_by_its_tags(moves):
    moves.scan(('/mnt/mmc/a.flac', 'Alpha'))
    moves.scan(('/mnt/mmc/New/01 Alpha.flac', 'ALPHA'))
    assert moves.moved('/mnt/mmc/a.flac', '/mnt/mmc/New/01 Alpha.flac')


def test_twins_are_told_apart_by_file_name_or_not_at_all(moves):
    moves.scan(('/mnt/mmc/x.flac', 'Twin'), ('/mnt/mmc/y.flac', 'Twin'))
    moves.scan(('/mnt/mmc/New/x.flac', 'Twin'), ('/mnt/mmc/New/y.flac', 'Twin'))
    assert moves.moved('/mnt/mmc/x.flac', '/mnt/mmc/New/x.flac') and moves.moved('/mnt/mmc/y.flac', '/mnt/mmc/New/y.flac')
    moves.scan(('/mnt/mmc/Q/1.flac', 'Twin'), ('/mnt/mmc/Q/2.flac', 'Twin'))
    assert not moves.moved('/mnt/mmc/New/x.flac', '/mnt/mmc/Q/1.flac') and not moves.moved('/mnt/mmc/New/y.flac', '/mnt/mmc/Q/2.flac')


def test_another_song_is_no_match(moves):
    moves.scan(('/mnt/mmc/a.flac', 'Alpha'))
    moves.scan(('/mnt/mmc/New/a.flac', 'Alpha', 'Another Band'))
    assert not moves.moved('/mnt/mmc/a.flac', '/mnt/mmc/New/a.flac')


def test_a_song_gone_for_a_scan_finds_its_own_when_it_is_back(moves):
    moves.scan(('/mnt/mmc/a.flac', 'Alpha'), ('/mnt/mmc/b.flac', 'Beta'))
    moves.scan(('/mnt/mmc/b.flac', 'Beta'))
    moves.scan()  # Reset Library: an empty one changes nothing
    moves.scan(('/mnt/mmc/b.flac', 'Beta'), ('/mnt/mmc/Back/a.flac', 'Alpha'))
    assert moves.moved('/mnt/mmc/a.flac', '/mnt/mmc/Back/a.flac')
