"""What Shanling's image carries that nothing on the Q2 uses, left out of ours (Q2 Core 1.9.2). A path goes with every link
to it; one ending in / with all it holds. Each was checked twice: in no program's list of libraries, and named by no
program, script or page that ships. test/left_out.py checks a built image. What stays though it looks unused: libhardware2,
libasound_module_pcm_bluealsa, libnss_*, hciconfig, hcitool, rtwpriv, ntpdate, iconv, aplay, zoneinfo/posix (every zone's
name is a link into it), libncurses 6.0 and libreadline (demo and the Bluetooth programs list them)."""
import posixpath, re, struct

LEFT_OUT = (
    # the interface toolkit as two libraries: demo has its own copy inside
    'release/bin/libawtk.so', 'release/bin/libtkc.so',
    # libraries no program asks for, and old versions beside the ones in use
    *(f'usr/lib/{n}' for n in (
        'libell.so.0.0.2', 'libnl-route-3.so.200.26.0', 'libnl-nf-3.so.200.26.0', 'libnl-xfrm-3.so.200.26.0',
        'libnl-idiag-3.so.200.26.0', 'libncurses.so.6.1', 'libform.so.6.0', 'libform.so.6.1', 'libmenu.so.6.0',
        'libmenu.so.6.1', 'libpanel.so.6.0', 'libpanel.so.6.1', 'libhistory.so.6.3', 'libexpat.so.1.6.2',
        'libbluetooth.so.3.18.16', 'libffi.so.6.0.4', 'libSegFault.so', 'libwpa_client.so', 'libpcre2-posix.so.3.0.4',
        'libcharset.so.1.0.0')),
    *(f'lib/{n}' for n in ('libnsl-2.28.so', 'libanl-2.28.so', 'libutil-2.28.so', 'libatomic.so.1.2.0')),
    # other devices' touch screens (etc/ts.conf names input, pthres, dejitter and linear); OpenSSL's hardware engines
    *(f'usr/lib/ts/{n}.so' for n in ('collie', 'variance', 'linear_h2200', 'tatung', 'h3600', 'corgi', 'mk712', 'arctic2', 'ucb1x00')),
    *(f'usr/lib/engines-1.1/{n}.so' for n in ('afalg', 'capi', 'padlock')),
    # tools for an engineer at a console, with the libraries only they use
    'usr/bin/sg_raw', 'usr/lib/libsgutils2-1.48.so.2.0.0', 'usr/sbin/rfkill', 'lib/libsmartcols.so.1.1.0',
    *(f'usr/bin/{n}' for n in ('bluetoothctl', 'sdptool', 'hciattach', 'rfcomm', 'memtester', 'usbdacbtplay', 'alsaplay',
                               'dbus-send', 'dbus-uuidgen', 'wait_file.sh', 'tree', 'show_boot_time')),
    'usr/lib/libutils2.so',
    *(f'usr/bin/cmd_{n}' for n in ('rector_play', 'i2c', 'spi', 'fb', 'fb_scale', 'pwm_audio', 'wifi', 'rtc', 'keyboard_test',
                                   'keyboard', 'gpio_counter', 'efuse', 'rotator', 'adc', 'watchdog', 'dtrng', 'pwm_battery',
                                   'uevent', 'usb_device_state')),  # cmd_gpio, cmd_pwm and cmd_mcu are used
    *(f'usr/sbin/{n}' for n in ('ubiformat', 'mtdinfo', 'nanddump', 'ubinize', 'ubinfo', 'ubirsvol', 'ubiupdatevol', 'ubirmvol',
                                'ubirename', 'ubiblock', 'ubicrc32', 'flashcp', 'nandtest', 'flash_unlock', 'flash_lock')),
    *(f'sbin/{n}' for n in ('mkexfatfs', 'dumpexfat', 'exfatfsck', 'exfatlabel')),  # exFAT cards are the kernel's
    # leap-second time zones; what only Internet Explorer 8 asks the Wi-Fi Transfer page for; OpenSSL's spare files
    'usr/share/zoneinfo/right/',
    *(f'usr/share/web/fonts/glyphicons-halflings-regular.{n}' for n in ('svg', 'ttf', 'eot')),
    *(f'usr/share/web/js/{n}.min.js' for n in ('html5shiv', 'respond')),
    'etc/ssl/openssl.cnf.dist', 'etc/ssl/misc/tsget.pl',
    # Chinese typing's dictionary and next words (the keyboard is English), the font tool's lists of characters
    *(f'release/assets/default/raw/data/{n}.dat' for n in ('gpinyin', 'suggest_words_zh_cn')),
    'release/assets/default/raw/fonts/config/',
    # the same pictures at two and three times the size, for sharper screens
    'release/assets/default/raw/images/x2/', 'release/assets/default/raw/images/x3/',
    # pictures no page shows: Shanling's lock screen painting (its name still means no picture), shutdown picture and
    # animations, whose places our own screens hide, and what no page or program names
    *(f'release/assets/default/raw/images/xx/{n}.png' for n in (
        'screensaver_default', 'shutdown', *(f'{a}{i}' for a in ('update', 'scan', 'big_charge') for i in range(1, 13)),
        'home_scanmusic', 'home_scanmusicdown', 'play_play', 'play_next', 'play_nextdown', 'play_prevdown', 'play_planback',
        'play_plandot', 'list_genre', 'list_music', 'img_opus', 'vol_left', 'vol_right', 'balance_left', 'balance_right',
        'bar_abrepeat', 'btrecv_set', 'baidu_rightrow', 'tidal_fav50_add', 'tidal_fav50_del', *(f'num{i}' for i in range(10)))),
)
MARK = b'# START OF DATA'


def leave_out(p, paths=LEFT_OUT):
    """The image's listing p (unsquashfs -pf) without paths and the links to them: (p, the lines gone)."""
    cut = p.index(MARK)
    lines, data = p[:cut].splitlines(keepends=True), p[cut:]
    folders = tuple(x.encode() for x in paths if x.endswith('/'))
    gone = {x.encode() for x in paths if not x.endswith('/')}
    have = {l.split(b' ', 1)[0] for l in lines if not l.startswith(b'#')}
    assert gone <= have, f'Missing stock files {sorted(gone - have)}'
    entries = [l.split() for l in lines if not l.startswith(b'#')]
    assert all(any(e[0].startswith(f) for e in entries) for f in folders), 'Missing stock folder'
    while True:  # a link to a link to one that goes
        more = set()
        for e in entries:
            if e[1] != b'S' or e[0] in gone: continue
            to = e[-1]
            to = to[1:] if to.startswith(b'/') else posixpath.normpath(e[0].rsplit(b'/', 1)[0] + b'/' + to)
            if to in gone: more.add(e[0])
        if not more: break
        gone |= more
    kept, out = [], []
    for l in lines:
        name = l.split(b' ', 1)[0]
        dropped = name in gone or any(name.startswith(f) or name + b'/' == f for f in folders)
        (out if dropped and not l.startswith(b'#') else kept).append(l)
    lost = {l.split(b' ', 1)[0] for l in out}
    for l in kept:
        e = l.split()
        assert len(e) < 3 or e[1] != b'L' or e[-1].lstrip(b'/') not in lost, f'{e[0]} would lose its file'
    return b''.join(kept) + data, out


def blank_pdr(p):
    """p with every untouched stock program's and library's .pdr zeroed: a table for a debugger that is in no segment, so
    nothing loads it; as zeros it packs to nothing. Lengths and places stay. (p, how many bytes)"""
    cut = p.index(MARK)
    start = p.index(b'\n#\n', cut) + 3
    data, total = bytearray(p[start:]), 0
    for m in re.finditer(rb'^(\S+) R \d+ \d+ \d+ \d+ (\d+) (\d+) \d+$', p[:cut], re.M):
        size, at = int(m[2]), int(m[3])
        if data[at:at + 7] != b'\x7fELF\x01\x01\x01' or m[1].endswith(b'.ko'): continue
        phoff, shoff = struct.unpack_from('<II', data, at + 28)
        phsize, phnum, shsize, shnum, names = struct.unpack_from('<5H', data, at + 42)
        if not shoff or shoff + shnum * shsize > size: continue
        load = [struct.unpack_from('<8I', data, at + phoff + i * phsize) for i in range(phnum)]
        sections = [struct.unpack_from('<10I', data, at + shoff + i * shsize) for i in range(shnum)]
        table = sections[names][4]
        for name, kind, flags, _, off, n, *_ in sections:
            text = data[at + table + name:at + table + name + 5]
            if text != b'.pdr\0' or kind != 1 or flags & 2 or off + n > size: continue
            if any(off < s[1] + s[4] and s[1] < off + n for s in load): continue  # in a segment after all
            data[at + off:at + off + n] = bytes(n)
            total += n
    return p[:start] + bytes(data), total
