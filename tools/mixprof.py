"""Start Mix's sound profiles as Q2 Core 1.3.9 to 2.0.1 had them, made on a PC; 2.1.0 (patch/analyze.c) reads none.

  mixprof.py stats <library.jsonl>             the C tables (MEAN, SPREAD) mix.c's scales come from
  mixprof.py write <library.jsonl> <out file>  the card's .mix/profiles from the PC's measurements

library.jsonl is one JSON line a song: "path" and "f", the 32 numbers mix.c's hear_numbers gives (13 MFCC
means, 13 spreads, dynamics, the onsets' mean and spread, tempo, pulse clarity, bass share).
The file: "Q2MIX1\\0\\0", then one 40-byte record a song, ascending by key: the FNV-1a 64 of "folder/file
name" (the path's last two parts), then 32 signed bytes: each number's distance from the library mean in
1/32 of its spread, the tempo as log2(bpm / 120) * 64 (0 unknown). The scales are mix.c's own, read from
it, so the bytes mean the same on the Q2 whatever library they were measured on."""
import json, math, pathlib, re, struct, sys
DIMS, TEMPO = 32, 29
def load(p):
    return [r for r in (json.loads(l) for l in open(p, encoding='utf-8')) if len(r.get('f', [])) >= DIMS]
def scales(recs):
    n = len(recs)
    mean = [sum(r['f'][k] for r in recs) / n for k in range(DIMS)]
    return mean, [math.sqrt(sum((r['f'][k] - mean[k]) ** 2 for r in recs) / n) or 1 for k in range(DIMS)]
def firmware_scales():
    src = (pathlib.Path(__file__).resolve().parent.parent / 'patch' / 'mix.c').read_text(encoding='utf-8')
    def table(name):
        body = re.search(r'%s\[DIMS\] = \{([^}]*)\}' % name, src).group(1)
        return [float(v.strip().rstrip('f')) for v in body.split(',') if v.strip()]
    return table('MEAN'), table('SPREAD')
def key(path):
    h = 0xcbf29ce484222325
    for b in '/'.join(path.replace('\\', '/').split('/')[-2:]).encode('utf-8'):
        h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
    return h
def quant(f, mean, sd):
    out = []
    for k in range(DIMS):
        v = (math.log2(f[k] / 120) * 64 if f[k] > 0 else 0) if k == TEMPO else (f[k] - mean[k]) / sd[k] * 32
        out.append(max(-127, min(127, int(v - 0.5 if v < 0 else v + 0.5))))   # rounds as mix.c does
    return out
if __name__ == '__main__':
    recs = load(sys.argv[2])
    if sys.argv[1] == 'stats':
        mean, sd = scales(recs)
        print(len(recs), 'songs')
        print('static const float MEAN[DIMS] = { ' + ', '.join(f'{v:.5g}f' for v in mean) + ' };')
        print('static const float SPREAD[DIMS] = { ' + ', '.join(f'{v:.5g}f' for v in sd) + ' };')
    else:
        mean, sd = firmware_scales()
        rows = {key(r['path']): quant(r['f'], mean, sd) for r in recs}
        with open(sys.argv[3], 'wb') as f:
            f.write(b'Q2MIX1\0\0')
            for k in sorted(rows):
                f.write(struct.pack('<Q32b', k, *rows[k]))
        print(len(rows), 'profiles,', 8 + 40 * len(rows), 'bytes ->', sys.argv[3])
