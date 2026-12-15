#!/usr/bin/env python3
"""Line and comment weight of src/ and qml/. Read-only.

    weight.py [repo]                       print the tables
    weight.py [repo] --sample OUT.json     also write a seeded sample of short comments

Scope is tracked .cpp/.h/.mm/.qml/.js under src/ and qml/. Vendored and generated
files are counted in the area totals and left out of the comment tables.
"""
import collections
import json
import random
import re
import subprocess
import sys

argv = sys.argv[1:]
sample_out = None
if "--sample" in argv:
    k = argv.index("--sample")
    sample_out = argv[k + 1]
    del argv[k:k + 2]
repo = argv[0] if argv else "."

EXT = (".cpp", ".h", ".mm", ".qml", ".js")
NOT_OURS = ("qml/third_party/", "qml/components/SettingsSearchEntries.js")
SRC = re.compile(r"\b[\w/]+\.(cpp|h|mm|qml|py|md|tcl|java|swift|yml|json):\d+|QTBUG-\d+|#\d{3,5}\b|\bRFC ?\d+|https?://")
MEAS = re.compile(r"\b\d+(\.\d+)?\s?(ms|µs|us|s|sec|MB|KB|GB|bytes|%|x|Hz|ml|g|bar|°C)\b")
HIST = re.compile(
    r"(?i)\b(used to|previously|earlier (draft|version|revision)|an earlier|was wrong|were wrong|got this backwards|"
    r"originally|first written|this comment|the comment (here|above|below)|the commit that|a review|"
    r"review(er)? (found|caught|flagged)|found by|was shipped|shipped (wrong|with|as)|for (months|weeks|its whole life)|"
    r"no longer|has since|since (been )?(removed|deleted|fixed)|before this (change|fix|pr)|"
    r"this (change|pr|fix|commit) (adds|added|removes|removed|makes|made)|"
    r"was (added|introduced|removed|deleted) (in|by|when)|turned out|it was assumed|"
    r"do not (re-?add|reinstate|restore)|kept on the record)\b")


def subsystem(path):
    p = path.split("/")
    if p[0] == "src":
        return "src/" + p[1] if len(p) > 2 else "src/(root)"
    if len(p) == 2:
        return "qml/(root)"
    if p[1] == "pages":
        return "qml/pages/settings" if len(p) > 3 and p[2] == "settings" else "qml/pages"
    if p[1] == "components":
        return "qml/components/layout" if len(p) > 3 and p[2] == "layout" else "qml/components"
    return "qml/" + p[1]


tracked = [f for f in subprocess.check_output(["git", "-C", repo, "ls-files"], text=True).splitlines()
           if f.startswith(("src/", "qml/")) and f.endswith(EXT)]
area = collections.defaultdict(collections.Counter)
blocks = []          # (file, first_line, n_lines, text, next_code_lines)
sub = collections.defaultdict(collections.Counter)

for f in tracked:
    lines = open(f"{repo}/{f}", encoding="utf-8", errors="replace").read().split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    ours = not f.startswith(NOT_OURS)
    a, s = area[f.split("/")[0]], sub[subsystem(f)]
    cur, start, inb = [], 0, False

    def flush(next_i):
        global cur
        if cur and ours:
            nxt = [x.strip() for x in lines[next_i:next_i + 6] if x.strip()][:3]
            blocks.append((f, start, len(cur), "\n".join(cur), nxt))
        cur = []

    for i, raw in enumerate(lines):
        t = raw.strip()
        a["total"] += 1
        if ours:
            s["total"] += 1
        is_c = False
        if inb:
            is_c = True
            inb = "*/" not in t
        elif t.startswith("//"):
            is_c = True
        elif t.startswith("/*"):
            is_c = True
            inb = "*/" not in t
        if is_c:
            a["comment"] += 1
            if not cur:
                start = i + 1
            cur.append(t)
        else:
            flush(i)
            a["blank" if not t else "code"] += 1
    flush(len(lines))

print("AREA (all tracked files)      total  comment    blank     code")
for k in sorted(area):
    c = area[k]
    print(f"  {k:<24} {c['total']:9d} {c['comment']:8d} {c['blank']:8d} {c['code']:8d}")

tot = sum(b[2] for b in blocks)
print(f"\nCOMMENT BLOCKS (vendored and generated files left out): {len(blocks)} blocks, {tot} lines")
print("  length    blocks    lines  %lines  w/source  w/measure  w/history")
for lo, hi in [(1, 1), (2, 3), (4, 6), (7, 12), (13, 25), (26, 50), (51, 10**6)]:
    bs = [b for b in blocks if lo <= b[2] <= hi]
    n = sum(b[2] for b in bs)
    pct = lambda rx: 100 * sum(1 for b in bs if rx.search(b[3])) / max(len(bs), 1)
    lab = str(lo) if lo == hi else (f"{lo}+" if hi > 10**5 else f"{lo}-{hi}")
    print(f"  {lab:>6}  {len(bs):8d} {n:8d}  {100 * n / tot:5.1f}%  {pct(SRC):6.1f}%  {pct(MEAS):7.1f}%  {pct(HIST):7.1f}%")

for b in blocks:
    s = sub[subsystem(b[0])]
    s["comment"] += b[2]
    if b[2] == 1:
        s["one"] += 1
    elif b[2] <= 3:
        s["short_lines"] += b[2]
    elif b[2] <= 6:
        s["mid_lines"] += b[2]
    else:
        s["long_blocks"] += 1
        s["long_lines"] += b[2]
        if HIST.search(b[3]):
            s["hist_blocks"] += 1
            s["hist_lines"] += b[2]

print("\nPER SUBSYSTEM            total  comment   1-line  2-3 ln  4-6 ln | >=7: blocks  lines  w/history blocks  lines")
for k, s in sorted(sub.items(), key=lambda kv: -kv[1]["long_lines"]):
    print(f"  {k:<21} {s['total']:7d} {s['comment']:7d} {s['one']:8d} {s['short_lines']:7d} {s['mid_lines']:7d} |"
          f" {s['long_blocks']:11d} {s['long_lines']:6d} {s['hist_blocks']:17d} {s['hist_lines']:6d}")

if sample_out:
    random.seed(20261210)
    out = []
    for kind, lo, hi, per in [("one", 1, 1, 30), ("short", 2, 3, 20)]:
        by = collections.defaultdict(list)
        for b in blocks:
            if lo <= b[2] <= hi:
                by[subsystem(b[0])].append(b)
        for k in sorted(by):
            for b in random.sample(by[k], min(per, len(by[k]))):
                out.append({"id": len(out) + 1, "kind": kind, "subsystem": k, "file": b[0], "line": b[1],
                            "comment": b[3], "next_code": b[4]})
    json.dump(out, open(sample_out, "w"), indent=1)
    print(f"\nwrote {len(out)} sampled comments to {sample_out}")
