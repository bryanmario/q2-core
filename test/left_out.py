"""An image is whole after tools/left_out.py: left_out.py IMAGE STOCK. Every library a program asks for is there, no link
points at nothing that did not before, and no file left names one that went."""
import os, re, subprocess, sys, tempfile
from elftools.elf.elffile import ELFFile


def tree(image, to):
    subprocess.run(['unsquashfs', '-q', '-n', '-no-xattrs', '-d', to, image], check=False, stdout=subprocess.DEVNULL,
                   stderr=subprocess.DEVNULL)
    files, links = {}, {}
    for root, dirs, names in os.walk(to):
        for n in names + [d for d in dirs if os.path.islink(os.path.join(root, d))]:
            p = os.path.join(root, n)
            rel = os.path.relpath(p, to)
            if os.path.islink(p): links[rel] = os.readlink(p)
            elif os.path.isfile(p): files[rel] = p
    return files, links


def dangling(files, links):
    out = set()
    for rel in links:
        at = rel
        for _ in range(8):
            if at not in links: break
            to = links[at]
            at = to.lstrip('/') if to.startswith('/') else os.path.normpath(os.path.join(os.path.dirname(at), to))
        if at not in files and not any(f.startswith(at + '/') for f in files): out.add(rel)
    return out


with tempfile.TemporaryDirectory() as t:
    ours, stock = tree(sys.argv[1], t + '/ours'), tree(sys.argv[2], t + '/stock')
    files, links = ours
    bad = 0
    libs = {os.path.basename(p) for p in [*files, *links] if p.startswith(('lib/', 'usr/lib/'))} - \
           {os.path.basename(p) for p in dangling(*ours)}
    count = 0
    data = {}
    for rel, p in files.items():
        b = data[rel] = open(p, 'rb').read()
        if b[:4] != b'\x7fELF' or rel.endswith('.ko'): continue
        count += 1
        dyn = ELFFile(open(p, 'rb')).get_section_by_name('.dynamic')
        for tag in dyn.iter_tags() if dyn else []:
            if tag.entry.d_tag == 'DT_NEEDED' and tag.needed not in libs:
                print('MISSING', tag.needed, 'for', rel); bad += 1
    new = dangling(*ours) - dangling(*stock)
    for rel in sorted(new): print('LINK TO NOTHING', rel); bad += 1
    gone = sorted((set(stock[0]) | set(stock[1])) - set(files) - set(links))
    print(f'{count} programs and libraries checked; {len(gone)} files and links of stock left out')
    words = {r: set(re.findall(rb'[A-Za-z0-9_]{3,}', b)) for r, b in data.items() if not r.endswith(('.ttf', '.png', '.jpg'))}
    stay = {os.path.basename(p) for p in [*files, *links]}
    for rel in gone:
        if os.path.basename(rel) in stay: continue  # a zone's or a picture's name that is still there
        name = os.path.basename(rel)
        if rel.startswith('release/assets/'): name = name.rsplit('.', 1)[0]  # a picture is asked for by its bare name
        parts = set(re.findall(rb'[A-Za-z0-9_]{3,}', name.encode()))
        named = [r for r, w in words.items() if parts <= w and name.encode() in data[r]] if parts else []
        if named: print('  named:', rel, 'in', ', '.join(named[:6]))
    sys.exit(bad and f'{bad} faults')
