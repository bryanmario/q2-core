# For You's and Recap's row tiles, glossy and each in a colour of its own: 38 px, a rounded tile
# shaded top to bottom with a gloss, a rim and a soft shadow, the glyph white.
# Written beside this file as classic_light_fy_<name>.png: the firmware
# leaves a classic_light_ image's colours alone (navigation.c, the image loader), so the heart's
# red is not turned into the accent. The lit row shows the same tile.
#   python3 assets/icons/make_foryou.py        (needs Pillow)
import math
import os
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = os.path.join(HERE, '..', 'fonts', 'texgyreheros-bold.otf')  # the theme's face, for the calendars' numbers
S, SIDE = 8, 38  # drawn 8 times the size, then reduced
BIG = SIDE * S
COLOURS = {'mix': 0x5a67f2, 'repeat': 0x2fbe58, 'heart': 0xf4335f, 'compass': 0xff9408, 'gift': 0xb455e8,
           'cal': 0x16a6cc, 'saved': 0x7a8799}
NAMES = ('mix', 'repeat', 'heart', 'compass', 'gift', 'cal', 'cal7', 'cal30', 'cal90', 'saved')


def glyph(kind):
    """The glyph alone: an L mask, BIG square, on a 32 unit grid."""
    m = Image.new('L', (BIG, BIG), 0)
    g = ImageDraw.Draw(m)
    u = BIG / 32.0
    w = max(2, int(2.4 * u))
    c, bg = 255, 0
    P = lambda *a: [(p[0] * u, p[1] * u) for p in a]
    if kind == 'mix':
        g.rounded_rectangle([11 * u, 7 * u, 25 * u, 21 * u], 2 * u, outline=c, width=w)
        g.rounded_rectangle([6 * u, 10 * u, 22 * u, 26 * u], 2.6 * u, fill=bg)
        g.rounded_rectangle([7 * u, 11 * u, 21 * u, 25 * u], 2 * u, fill=c)
        g.ellipse([10 * u, 18.5 * u, 15 * u, 23 * u], fill=bg)
        g.line(P((14.4, 20.5), (14.4, 13.5), (18.5, 14.8)), fill=bg, width=max(2, int(1.8 * u)))
    elif kind == 'repeat':
        # two arcs going round clockwise, each head on its arc's end and pointing along it (the
        # heads had sat off the ends at the wrong angle). PIL draws an arc's width
        # inward from its box, so the heads sit on the stroke's middle line, not the box's edge.
        cx, cy, rx, ry, end = 16, 16.2, 9.5, 8.5, 328
        mx, my = rx - 1.2, ry - 1.2
        for a0 in (190, 10):
            a1 = a0 + end - 190
            g.arc([(cx - rx) * u, (cy - ry) * u, (cx + rx) * u, (cy + ry) * u], a0, a1, fill=c, width=w)
            t = math.radians(a1)
            ex, ey = cx + mx * math.cos(t), cy + my * math.sin(t)
            dx, dy = -mx * math.sin(t), my * math.cos(t)
            n = math.hypot(dx, dy)
            dx, dy = dx / n, dy / n
            L, hw, back = 4.2, 3.4, 0.6
            g.polygon(P((ex + dx * L, ey + dy * L), (ex - dx * back - dy * hw, ey - dy * back + dx * hw),
                        (ex - dx * back + dy * hw, ey - dy * back - dx * hw)), fill=c)
    elif kind == 'heart':
        g.ellipse([6 * u, 8 * u, 16.6 * u, 18.6 * u], fill=c)
        g.ellipse([15.4 * u, 8 * u, 26 * u, 18.6 * u], fill=c)
        g.polygon(P((7.3, 16.6), (16, 26), (24.7, 16.6), (20, 12), (12, 12)), fill=c)
    elif kind == 'compass':
        g.ellipse([6 * u, 6 * u, 26 * u, 26 * u], outline=c, width=w)
        g.polygon(P((21, 11), (17.6, 17.6), (14.4, 14.4)), fill=c)
        g.polygon(P((11, 21), (14.4, 14.4), (17.6, 17.6)), fill=c)
        g.ellipse([14.8 * u, 14.8 * u, 17.2 * u, 17.2 * u], fill=bg)
    elif kind == 'gift':
        g.rounded_rectangle([7 * u, 14 * u, 25 * u, 26 * u], 2 * u, outline=c, width=w)
        g.rectangle([6 * u, 10.5 * u, 26 * u, 15 * u], fill=c)
        g.line(P((16, 10.5), (16, 26)), fill=c, width=w)
        g.arc([10 * u, 5 * u, 16.5 * u, 11.5 * u], 120, 360, fill=c, width=max(1, int(1.8 * u)))
        g.arc([15.5 * u, 5 * u, 22 * u, 11.5 * u], 180, 60, fill=c, width=max(1, int(1.8 * u)))
    elif kind.startswith('cal'):  # a calendar's page: its days, or the number of them (7, 30, 90)
        g.rounded_rectangle([6 * u, 7 * u, 26 * u, 26 * u], 3 * u, outline=c, width=w)
        g.rounded_rectangle([6 * u, 7 * u, 26 * u, 13 * u], 3 * u, fill=c)
        g.rectangle([6 * u, 10 * u, 26 * u, 13 * u], fill=c)
        num = kind[3:]
        if num:
            f = ImageFont.truetype(FONT, int((11 if len(num) > 1 else 12.5) * u))
            box = g.textbbox((0, 0), num, font=f)
            g.text((16 * u - (box[0] + box[2]) / 2, 19.3 * u - (box[1] + box[3]) / 2), num, font=f, fill=c)
        else:
            for i in range(3):
                for j in range(2):
                    g.rectangle([(10 + 4.5 * i) * u, (15.5 + 4.5 * j) * u, (12.5 + 4.5 * i) * u, (18 + 4.5 * j) * u], fill=c)
    elif kind == 'saved':  # a bookmark
        g.polygon(P((9, 6), (23, 6), (23, 26.5), (16, 21), (9, 26.5)), fill=c)
        g.rounded_rectangle([9 * u, 5 * u, 23 * u, 12 * u], 2 * u, fill=c)
    return m


def rgb(h): return ((h >> 16) & 255, (h >> 8) & 255, h & 255)
def mix(a, b, t): return tuple(round(a[i] + (b[i] - a[i]) * t) for i in range(3))
def light(c, t): return mix(c, (255, 255, 255), t)
def dark(c, t): return mix(c, (0, 0, 0), t)


def vgrad(stops, y0, y1):
    """An RGBA image, BIG square: stops (place 0..1, rgb) down from y0 to y1."""
    col = Image.new('RGBA', (1, BIG))
    for y in range(BIG):
        t = min(1, max(0, (y - y0) / max(1, y1 - y0)))
        for (p0, c0), (p1, c1) in zip(stops, stops[1:]):
            if t <= p1:
                col.putpixel((0, y), mix(c0, c1, (t - p0) / max(1e-6, p1 - p0)) + (255,))
                break
    return col.resize((BIG, BIG))


def inked(mask, fill, alpha=1.0):
    """fill (an RGBA image or a colour) shown through mask."""
    im = fill.copy() if isinstance(fill, Image.Image) else Image.new('RGBA', (BIG, BIG), fill + (255,))
    im.putalpha(mask.point(lambda v: round(v * alpha)))
    return im


def shifted(mask, dy, blur=0):
    m = ImageChops.offset(mask, 0, round(dy * S))
    ImageDraw.Draw(m).rectangle([0, 0, BIG, max(0, round(dy * S) - 1)], fill=0)
    return m.filter(ImageFilter.GaussianBlur(blur * S)) if blur else m


def body(inset):
    m = Image.new('L', (BIG, BIG), 0)
    ImageDraw.Draw(m).rounded_rectangle([inset * S, inset * S, BIG - inset * S - 1, BIG - inset * S - 1], (9.5 - inset) * S, fill=255)
    return m


def tile(kind):
    c = rgb(COLOURS['cal' if kind.startswith('cal') else kind])
    out = Image.new('RGBA', (BIG, BIG), (0, 0, 0, 0))
    out.alpha_composite(inked(shifted(body(1), 1.2, .9), (0, 0, 0), .38))                    # its shadow
    out.alpha_composite(inked(body(1), vgrad(((0, light(c, .42)), (.5, c), (1, dark(c, .22))), S, BIG - S)))
    out.alpha_composite(inked(ImageChops.subtract(body(1), body(1.9)), dark(c, .42), .55))   # its rim
    gloss = Image.new('L', (BIG, BIG), 0)
    ImageDraw.Draw(gloss).ellipse([-BIG * .35, -BIG * .75, BIG * 1.35, BIG * .47], fill=255)
    fade = vgrad(((0, (255, 255, 255)), (1, (60, 60, 60))), 0, BIG * .47).convert('L')
    out.alpha_composite(inked(ImageChops.multiply(ImageChops.multiply(gloss, body(2)), fade), (255, 255, 255), .42))
    g = glyph(kind)
    out.alpha_composite(inked(shifted(g, 1, .3), dark(c, .6), .55))
    out.alpha_composite(inked(g, vgrad(((0, (255, 255, 255)), (1, light(c, .82))), 6 * S, 27 * S)))
    return out.resize((SIDE, SIDE), Image.LANCZOS)


if __name__ == '__main__':
    for n in NAMES:
        tile(n).save(os.path.join(HERE, 'classic_light_fy_%s.png' % n))
    print('ok', len(NAMES))
