"""Pack a directory into an uncompressed (stored) zip for klove's zip source: mkzip.py SRC OUT.zip [--exclude REL]...
Entries are sorted, so the same input gives the same bytes. Output goes to build/ only (it holds game data)."""
import os, sys, zipfile

src, out = sys.argv[1], sys.argv[2]
excl = [sys.argv[i + 1].rstrip('/') for i, a in enumerate(sys.argv) if a == '--exclude']
keep = [sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == '--keep']   # prefixes kept despite --exclude
# --overlay DIR: a file at DIR/REL is stored instead of SRC/REL (the Vita's DXT5 images, tools/mkdxt.c)
overlay = [sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == '--overlay']
files = []
for d, dirs, fs in os.walk(src):
    dirs.sort()
    for f in sorted(fs):
        p = os.path.join(d, f)
        rel = os.path.relpath(p, src).replace(os.sep, '/')
        if any(rel == e or rel.startswith(e + '/') for e in excl) and not any(rel.startswith(k) for k in keep):
            continue
        for o in overlay:
            if os.path.isfile(os.path.join(o, rel)):
                p = os.path.join(o, rel)
        files.append((rel, p))
total = 0
with zipfile.ZipFile(out, 'w', zipfile.ZIP_STORED, allowZip64=False) as z:
    for rel, p in files:
        zi = zipfile.ZipInfo(rel, date_time=(2020, 1, 1, 0, 0, 0))
        zi.compress_type = zipfile.ZIP_STORED
        with open(p, 'rb') as fh:
            data = fh.read()
        total += len(data)
        z.writestr(zi, data)
print(f"{out}: {len(files)} files, {total / 2**20:.1f} MiB")
