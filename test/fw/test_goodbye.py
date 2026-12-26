"""goodbye.c's words: every hour of two years, natively compiled from the source."""
import datetime
import pathlib
import re
import subprocess

import pytest

SRC = pathlib.Path(__file__).resolve().parents[2]/'patch/goodbye.c'
ALWAYS = {'Goodbye', 'God Be with You'}


@pytest.fixture(scope='module')
def said(tmp_path_factory):
    """{(datetime, roll): words} for a set clock, and the unset clock's by roll."""
    d = tmp_path_factory.mktemp('goodbye')
    body = re.search(r'^#define SAY.*?^}', SRC.read_text(), re.S | re.M).group()
    (d/'w.c').write_text('#include <stdio.h>\n' + body + '''
int main(void) {
    int t[11] = { 0 };
    while (scanf("%d %d %d %d %d %d", &t[2], &t[3], &t[4], &t[5], &t[6], &t[7]) == 6) puts(goodbye_words(t, 0));
    t[5] = 70;
    for (unsigned r = 0; r < 6; ++r) puts(goodbye_words(r & 1 ? t : 0, r));
}''')
    subprocess.run(['cc', '-Wall', '-Werror', '-o', d/'w', d/'w.c'], check=True)
    start = datetime.datetime(2026, 1, 1)
    hours = [start + datetime.timedelta(hours=i) for i in range(730*24)]
    text = '\n'.join(f'{h.hour} {h.day} {h.month - 1} {h.year - 1900} {(h.weekday() + 1) % 7} '
                     f'{h.timetuple().tm_yday - 1}' for h in hours)
    out = subprocess.run([d/'w'], input=text, capture_output=True, text=True, check=True).stdout.splitlines()
    return dict(zip(hours, out)), out[len(hours):]


def test_the_days_words(said):
    for h, w in said[0].items():
        if (h.month, h.day) in ((12, 24), (12, 25)):
            assert w == 'Merry Christmas'
        elif (h.month, h.day) in ((12, 31), (1, 1)):
            assert w == 'Happy New Year'
        elif w not in ALWAYS:
            assert w not in ('Merry Christmas', 'Happy New Year')
            night = h.hour < 5 or h.hour >= 22
            friday, weekday = h.weekday() == 4 and h.hour >= 17, h.weekday() < 5
            assert (w == 'Good Night') <= night
            assert (w == 'Sleep Well') <= (h.hour < 5)
            assert (w == 'See You Tomorrow') <= (h.hour >= 22)
            assert (w == 'Have a Nice Evening') <= (17 <= h.hour < 22)
            assert (w == 'Have a Nice Day') <= (5 <= h.hour < 17)
            assert ('Weekend' in w) <= (friday or not weekday)


def test_never_the_same_all_day(said):
    for day in (datetime.date(2026, 3, 4), datetime.date(2026, 3, 7)):
        words = [said[0][datetime.datetime.combine(day, datetime.time(h))] for h in range(24)]
        assert ALWAYS < set(words)
        assert sum(w in ALWAYS for w in words) <= 14


def test_a_clock_nobody_set(said):
    assert said[1] == ['See You Later', 'Goodbye', 'God Be with You']*2
