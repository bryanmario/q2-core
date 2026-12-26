"""The pictures check (Q2 Core 1.4.4): no picture of Shanling's shows inside a Classic screen unnoticed.

tools/screens.py checks whole screens at build time. A Shanling picture can still show inside a
Classic screen (1.4.4's empty Songs page, the High Gain switch's H). This finds those:
Classic's screens are walked in the emulator with the system-call trace on,
and this reads the traces for every picture file the firmware
opened. A picture whose bytes are still stock's is Shanling's own: it must be listed below with the
reason it's fine, or it gets fixed.

usage (root): python3 tools/pictures.py <stock.squashfs> <rootfs> <trace.log>...
"""
import pathlib, re, subprocess, sys

# Shanling's own pictures the firmware opens under Classic, each looked at on screen
REVIEWED = {
    'switch_on': 'the on/off pill, accent-coloured: part of the Classic design',
    'switch_off': 'the on/off pill, as switch_on',
    'list_into': 'emptied under Classic (navigation.c ringnav image hook); paint_into draws the white `>`',
    'list_intodown': 'emptied under Classic since 1.4.4 (Date & Time\'s dimmed Set Time Manually)',
    'list_song': "Files' grey song tile, sized for Classic (theme art_placeholder, navigation.c)",
    'rounded_n': "stock's slider knob, looked up but never drawn: slider_knobless (np_bar.c); Classic's knob is drawn",
    'vol_dot1': "the volume dialog's dots, loaded with it; Classic shows the volume in Now Playing's bar (volume.c)",
}


def opened(logs):
    names = set()
    for log in logs:
        text = pathlib.Path(log).read_text(errors='replace')
        for m in re.finditer(r'open(?:at)?\([^"]*"([^"]+\.(?:png|jpg|gif|bmp))"[^\n]*\) = (\d+)', text):
            names.add(m.group(1))
    return sorted(names)


def main(squashfs, rootfs, logs):
    rootfs = pathlib.Path(rootfs)
    unknown = []
    for path in opened(logs):
        rel = path.lstrip('/')
        shipped = rootfs / rel
        if not shipped.exists(): continue
        stock = subprocess.run(['unsquashfs', '-cat', squashfs, rel], capture_output=True).stdout
        if not stock or stock != shipped.read_bytes(): continue  # ours, or changed by the build
        name = rel.rsplit('/', 1)[-1].rsplit('.', 1)[0]
        if name in REVIEWED: print(f'ok      {name}: {REVIEWED[name]}')
        else: unknown.append(name)
    for name in unknown: print(f'LOOK AT {name}: Shanling\'s own picture, opened under Classic and not reviewed')
    return 1 if unknown else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1], sys.argv[2], sys.argv[3:]))
