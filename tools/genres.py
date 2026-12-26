#!/usr/bin/env python3
"""Makes patch/genre_tree.inc, Start Mix's genre families (Q2 Core 1.4.6): every genre
the sources below have, so the file seldom has to be made again.

Sources, all free to use, read once on a PC (nothing on the Q2 goes online):
  - MusicBrainz's genre list, every genre it has (ws/2/genre/all; CC0), and, where fetched, each
    genre's "subgenre of" links from its page (CC0)                 -> DATA/mb_list.json, mb.jsonl
  - Wikidata's "subclass of" (P279) links between genres that carry a MusicBrainz genre ID (P8052),
    and their English names and aliases (CC0)                      -> DATA/wd_parents.json, wd_aliases.json
  - beets' genre tree (lastgenre/genres-tree.yaml, MIT, (c) Adrian Sampson): more names, and a
    parent for a genre the two above leave without one             -> DATA/beets-genres-tree.yaml
  - a short list of the names players and stores use that none of those spell (ALIASES below)

A genre's parents: MusicBrainz's own "subgenre of" when its page was read; else Wikidata's; else
beets'. Names are matched as mix_plan.inc's gt_hash reads a tag: letters and digits only, ASCII
in lower case, & as "and" ("Hip-Hop", "hip hop" and "HipHop" are one).

  python3 tools/genres.py DATA assets/genres.bin [families.tsv]
The build puts assets/genres.bin on the Q2 as /usr/share/q2-genres.bin (55 KB of the payload's
832 KB would have gone to it otherwise); a Start Mix reads it and lets it go (mix.c gt_load).
"""
import json, os, sys, re

DATA, OUT = sys.argv[1], sys.argv[2]
PAR = 3

def norm(s):
    out = bytearray()
    for c in s.encode('utf-8'):
        if 65 <= c <= 90: c += 32
        if c == ord('&'): out += b'and'
        elif 97 <= c <= 122 or 48 <= c <= 57 or c >= 0x80: out.append(c)
    return bytes(out)

def fnv(b):
    h = 2166136261
    for c in b: h = ((h ^ c) * 16777619) & 0xffffffff
    return h

# names the stores and players use (Apple's, Windows Media's, ID3v1's), on the family they mean
ALIASES = {
    'rap': 'hip hop', 'hip-hop/rap': 'hip hop', 'hiphop': 'hip hop', 'hip hop/rap': 'hip hop', 'rap & hip-hop': 'hip hop',
    'r&b/soul': 'r&b', 'rnb': 'r&b', 'rhythm and blues': 'r&b', 'r and b': 'r&b', 'contemporary rnb': 'contemporary r&b',
    'electronica': 'electronic', 'electronic/dance': 'electronic dance music', 'dance': 'dance-pop', 'edm': 'electronic dance music',
    'alternative': 'alternative rock', 'alt rock': 'alternative rock', 'alt-rock': 'alternative rock', 'indie': 'indie rock',
    'singer/songwriter': 'singer-songwriter', 'soundtrack': 'film score', 'soundtracks': 'film score',
    'original score': 'film score', 'score': 'film score', 'cinematic': 'film score', 'epic': 'epic music', 'christian & gospel': 'gospel', 'christian': 'christian music',
    'children\'s music': 'children\'s music', 'world': 'world music', 'easy listening': 'easy listening',
    'vocal': 'vocal jazz', 'oldies': 'pop', 'new age': 'new age', 'latin': 'latin', 'urbano latino': 'reggaeton',
    'latin urban': 'reggaeton', 'musica mexicana': 'regional mexican', 'k-pop': 'k-pop', 'j-pop': 'j-pop',
    'drum & bass': 'drum and bass', 'dnb': 'drum and bass', 'd&b': 'drum and bass', 'trip-hop': 'trip hop',
    'synthpop': 'synth-pop', 'synth pop': 'synth-pop', 'electropop': 'electropop', 'nu disco': 'nu-disco',
    'lofi': 'lo-fi', 'lo fi': 'lo-fi', 'lofi hip hop': 'lo-fi hip hop', 'chill': 'chillout', 'chill out': 'chillout',
    'downtempo': 'downtempo', 'rock & roll': 'rock and roll', 'rock n roll': 'rock and roll', "rock 'n' roll": 'rock and roll',
    'country & folk': 'country', 'americana': 'americana', 'metal': 'heavy metal', 'punk': 'punk rock',
    'classical crossover': 'classical crossover', 'instrumental': 'instrumental', 'spoken word': 'spoken word',
    'comedy': 'comedy', 'audiobook': 'spoken word', 'podcast': 'spoken word', 'holiday': 'christmas music',
    'christmas': 'christmas music', 'afrobeats': 'afrobeats', 'afro house': 'afro house', 'amapiano': 'amapiano',
}

def load_json(name, default):
    p = os.path.join(DATA, name)
    return json.load(open(p, encoding='utf-8')) if os.path.exists(p) else default

mb_list = load_json('mb_list.json', [])
wd_par = load_json('wd_parents.json', [])
wd_ali = load_json('wd_aliases.json', [])
mb_rels = {}
if os.path.exists(os.path.join(DATA, 'mb.jsonl')):
    for line in open(os.path.join(DATA, 'mb.jsonl'), encoding='utf-8'):
        try: r = json.loads(line)
        except ValueError: continue
        if r.get('ok'): mb_rels[r['id']] = r

nodes, by_key, by_mbid = [], {}, {}   # node: dict(name, parents set)
def node_of(name, create=True):
    k = norm(name)
    if not k: return None
    if k in by_key: return by_key[k]
    if not create: return None
    by_key[k] = len(nodes)
    nodes.append({'name': name, 'par': [], 'src': None})
    return by_key[k]

for g in mb_list:
    by_mbid[g['id']] = node_of(g['name'])

def add_parents(n, plist, src):
    if nodes[n]['src'] is not None: return
    plist = [p for p in plist if p is not None and p != n]
    if plist:
        seen = []
        for p in plist:
            if p not in seen: seen.append(p)
        nodes[n]['par'], nodes[n]['src'] = seen[:PAR], src

# 1. MusicBrainz's own "subgenre of"
for mbid, r in mb_rels.items():
    n = by_mbid.get(mbid)
    if n is None: continue
    for a in r.get('aliases') or []:
        if a and norm(a) not in by_key: by_key[norm(a)] = n
    add_parents(n, [by_mbid.get(pid) for pid, _ in r['rels'].get('subgenre of', [])], 'mb')
# 2. Wikidata's
wd = {}
for row in wd_par:
    mb = row['mb']['value']
    if mb not in by_mbid: continue
    wd.setdefault(mb, [])
    if 'label' in row:
        k = norm(row['label']['value'])
        if k and k not in by_key: by_key[k] = by_mbid[mb]
    if 'pmb' in row and row['pmb']['value'] in by_mbid:
        wd[mb].append(by_mbid[row['pmb']['value']])
for mb, plist in wd.items():
    add_parents(by_mbid[mb], plist, 'wd')
for row in wd_ali:
    mb = row['mb']['value']
    if mb in by_mbid:
        k = norm(row['alias']['value'])
        if k and k not in by_key: by_key[k] = by_mbid[mb]
# 3. beets' tree: its names, and parents for whom none were found
stack = []
if os.path.exists(os.path.join(DATA, 'beets-genres-tree.yaml')):
    for line in open(os.path.join(DATA, 'beets-genres-tree.yaml'), encoding='utf-8'):
        m = re.match(r'^(\s*)- (.+?):?\s*$', line)
        if not m: continue
        depth = len(m.group(1)) // 4
        name = m.group(2).strip().strip("'\"")
        n = node_of(name)
        del stack[depth:]
        # only a genre under its own name: an alias ("electro music", one of Wikidata's names for
        # electronic) would hand beets' parent for one genre to another
        if stack and norm(nodes[n]['name']) == norm(name): add_parents(n, [stack[-1]], 'beets')
        stack.append(n)
# 4. the stores' names
for a, target in ALIASES.items():
    t = node_of(target)
    k = norm(a)
    if k and k not in by_key: by_key[k] = t

N = len(nodes)
kids = [0] * N
for n in nodes:
    for p in n['par']: kids[p] += 1
keys = sorted((fnv(k), v) for k, v in by_key.items())
# a hash shared by two names: both dropped rather than one read as the other
dup = {h for i, (h, _) in enumerate(keys) if i and keys[i - 1][0] == h}
keys = [kv for kv in keys if kv[0] not in dup]

src = {}
for n in nodes: src[n['src']] = src.get(n['src'], 0) + 1
# The Q2's file (mix.c gt_load): "Q2GT", nodes, names, parents a node (little-endian u32s); the names'
# hashes (u32, ascending); their nodes (u16, padded to 4 bytes); each node's parents (u16, 0xffff none);
# each node's count of subgenres (u16).
import struct
blob = b'Q2GT' + struct.pack('<III', N, len(keys), PAR)
blob += b''.join(struct.pack('<I', h) for h, _ in keys)
nk = b''.join(struct.pack('<H', v) for _, v in keys)
blob += nk + b'\0' * (-len(nk) % 4)
blob += b''.join(struct.pack('<H', x) for n in nodes for x in (n['par'] + [0xffff] * (PAR - len(n['par']))))
blob += b''.join(struct.pack('<H', min(k, 0xffff)) for k in kids)
open(OUT, 'wb').write(blob)
print('wrote', OUT, len(blob), 'bytes; genres', N, 'names', len(keys), 'parents', src)
if len(sys.argv) > 3:  # a readable list, to check the families by eye
    with open(sys.argv[3], 'w', encoding='utf-8') as f:
        for i, n in enumerate(nodes):
            f.write('%s\t%s\t%s\t%d\n' % (n['name'], n['src'], ' | '.join(nodes[p]['name'] for p in n['par']), kids[i]))
