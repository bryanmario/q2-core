"""Cuts assets/fonts/Inter-Regular.ttf and Inter-SemiBold.ttf, the build's font sources, from Inter's variable font
(Google Fonts, OFL). Run by hand when Inter is updated: python tools/inter_cut.py <Inter[opsz,wght].ttf>

Neo's text is Inter at its text size (opsz 14) in two weights, 400 and 600. Each cut keeps the scripts the build's
faces hold (build.py FACE_RANGES), the tabular digits (tnum) and nothing else."""
import sys
from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer
from build import FACE_RANGES, ROOT, check

for name, weight in (('Regular', 400), ('SemiBold', 600)):
    font = instancer.instantiateVariableFont(TTFont(sys.argv[1], recalcTimestamp=False), {'opsz': 14, 'wght': weight})
    cmap = font.getBestCmap()
    options = subset.Options()
    options.layout_features = ['tnum']
    options.name_IDs = [0, 1, 2, 3, 4, 5, 6, 13, 14]
    options.glyph_names = True
    options.hinting = False
    options.notdef_outline = True
    cut = subset.Subsetter(options)
    # the raised colon stands between digits (Inter's own calt): kept by name for the digit faces
    cut.populate(unicodes=[u for u in cmap if any(a <= u <= b for a, b in FACE_RANGES)],
                 glyphs=['colon.case', 'colon.case.tf', 'colon.tf'])
    cut.subset(font)
    check(len(font.getBestCmap()) > 800, f'Inter {name}: too few characters')
    out = ROOT/f'assets/fonts/Inter-{name}.ttf'
    font.save(out)
    print(out, out.stat().st_size, 'bytes,', len(font.getBestCmap()), 'characters')
