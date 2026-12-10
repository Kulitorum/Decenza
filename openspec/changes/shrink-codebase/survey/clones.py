#!/usr/bin/env python3
"""Repeated windows of code lines across tracked files. Read-only.

    clones.py REPO WINDOW [--rename] SUFFIX...

    clones.py . 8 .cpp .h .mm            exact repeats, 8-line windows
    clones.py . 12 --rename .cpp .h .mm  identifiers, numbers and strings abstracted

Blank lines, comments, includes, imports and brace-only lines are dropped first.
"""
import collections
import hashlib
import os
import re
import subprocess
import sys

repo, W = sys.argv[1], int(sys.argv[2])
rename = "--rename" in sys.argv
sfx = tuple(a for a in sys.argv[3:] if a != "--rename")
MIN_CHARS = (14 if rename else 30) * W      # skip windows made of very short lines
TRIV = re.compile(r"^[\s{}();,\[\]]*$")
KW = set("if else for while return switch case break continue const auto void int bool double float class struct enum "
         "static virtual override emit connect new delete nullptr true false this function property signal readonly "
         "required var let".split())


def abstract(s):
    s = re.sub(r'"(\\.|[^"\\])*"', "S", s)
    s = re.sub(r"\b\d[\w.]*\b", "N", s)
    s = re.sub(r"[A-Za-z_]\w*", lambda m: m.group(0) if m.group(0) in KW else "I", s)
    return re.sub(r"\s+", "", s)


def norm(path):
    out, in_block = [], False
    try:
        lines = open(os.path.join(repo, path), encoding="utf-8", errors="replace").read().split("\n")
    except OSError:
        return out
    for raw in lines:
        s = raw.strip()
        if in_block:
            in_block = "*/" not in s
            continue
        if s.startswith("/*"):
            in_block = "*/" not in s
            continue
        if not s or s.startswith(("//", "#", "import ")) or TRIV.match(s):
            continue
        out.append(abstract(s) if rename else re.sub(r"\s+", " ", s))
    return out


files = [f for f in subprocess.check_output(["git", "-C", repo, "ls-files"], text=True).splitlines() if f.endswith(sfx)]
code = {f: norm(f) for f in files}
total = sum(len(n) for n in code.values())

idx = collections.defaultdict(list)
for f, n in code.items():
    for i in range(len(n) - W + 1):
        win = "\n".join(n[i:i + W])
        if len(win) >= MIN_CHARS:
            idx[hashlib.md5(win.encode()).digest()].append((f, i))

dup, cross, pair = collections.defaultdict(set), collections.defaultdict(set), collections.Counter()
for occ in idx.values():
    if len(occ) < 2:
        continue
    fs = sorted({f for f, _ in occ})
    for f, i in occ:
        dup[f].update(range(i, i + W))
        if len(fs) > 1:
            cross[f].update(range(i, i + W))
    for a in range(len(fs)):
        for b in range(a + 1, len(fs)):
            pair[(fs[a], fs[b])] += 1

d, c = sum(map(len, dup.values())), sum(map(len, cross.values()))
print(f"files={len(files)} code_lines={total} window={W} rename={rename}")
print(f"lines inside a repeated window: {d} ({100 * d / max(total, 1):.1f}%), cross-file: {c} ({100 * c / max(total, 1):.1f}%)")

area = lambda p: "/".join(p.split("/")[:2])
by, byc, byt = collections.Counter(), collections.Counter(), collections.Counter()
for f, n in code.items():
    byt[area(f)] += len(n)
    by[area(f)] += len(dup.get(f, ()))
    byc[area(f)] += len(cross.get(f, ()))
print("\nby area:    dup  cross    code   dup%")
for k, v in by.most_common(25):
    print(f"  {v:8d} {byc[k]:6d} {byt[k]:7d} {100 * v / max(byt[k], 1):5.1f}%  {k}")
print("\ntop files (dup / cross / code):")
for f, v in sorted(dup.items(), key=lambda kv: -len(kv[1]))[:35]:
    print(f"  {len(v):5d} {len(cross.get(f, ())):5d} {len(code[f]):6d}  {f}")
print("\ntop cross-file pairs (shared windows):")
for (a, b), v in pair.most_common(40):
    print(f"  {v:5d}  {a}  <->  {b}")
