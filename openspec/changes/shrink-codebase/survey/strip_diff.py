#!/usr/bin/env python3
"""Check that a change touched comments only. Read-only.

    strip_diff.py [BASE]        BASE defaults to main; compared with the working tree

For each changed .cpp/.h/.mm/.qml/.js file, strips comments and whitespace from
both versions and compares what is left. Exit 0 when no code differs.

Limit: a `//` inside a JavaScript regex literal is read as a comment. That can
report a difference that is not one; it cannot hide one in a comment-only change.
"""
import subprocess
import sys

EXT = (".cpp", ".h", ".mm", ".qml", ".js")


def strip(text):
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        two = text[i:i + 2]
        if two == "//":
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif two == "/*":
            j = text.find("*/", i + 2)
            i = n if j < 0 else j + 2
            out.append(" ")
        elif c == "R" and text[i + 1:i + 2] == '"' and (i == 0 or not (text[i - 1].isalnum() or text[i - 1] == "_")):
            paren = text.find("(", i)
            end = text.find(")" + text[i + 2:paren] + '"', paren)
            end = n if end < 0 else end + len(text[i + 2:paren]) + 2
            out.append(text[i:end])
            i = end
        elif c in "\"'`":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
                if c != "`" and j < n and text[j] == "\n":
                    break
            out.append(text[i:j + 1])
            i = j + 1
        else:
            out.append(c)
            i += 1
    return ["".join(l.split()) for l in "".join(out).split("\n") if l.strip()]


def git(*a):
    return subprocess.run(["git", *a], capture_output=True, text=True, errors="replace")


if __name__ == "__main__":
    base = sys.argv[1] if len(sys.argv) > 1 else "main"
    names = set(git("diff", "--name-only", base).stdout.split()) | set(
        git("ls-files", "--others", "--exclude-standard").stdout.split())
    changed = sorted(f for f in names if f.endswith(EXT))
    bad = 0
    for f in changed:
        old = git("show", f"{base}:{f}")
        try:
            new = open(f, encoding="utf-8", errors="replace").read()
        except OSError:
            new = None
        a = strip(old.stdout) if old.returncode == 0 else None
        b = strip(new) if new is not None else None
        if a == b:
            continue
        bad += 1
        if a is None or b is None:
            print(f"CODE DIFFERS  {f}  (file {'added' if a is None else 'removed'})")
            continue
        k = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
        print(f"CODE DIFFERS  {f}  first at stripped line {k + 1}")
        print(f"    was: {a[k][:120] if k < len(a) else '<end>'}")
        print(f"    now: {b[k][:120] if k < len(b) else '<end>'}")
    print(f"{len(changed)} source files changed, {bad} with code differences")
    sys.exit(1 if bad else 0)
