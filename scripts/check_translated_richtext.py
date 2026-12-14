#!/usr/bin/env python3
"""Fail if a translated string reaches a rich-text renderer unescaped.

Community translations are downloaded from the backend and merged automatically at launch, and
uploading one is unauthenticated -- so a translated string is attacker-influenceable in a way
an ordinary literal is not. `Text.StyledText` parses its input as markup and renders <img>
(which is exactly how Theme.replaceEmojiWithImg draws emoji), so an unescaped remote <img> in a
translation would be fetched by every user of that language when the element renders.

Safe patterns, all already used in the tree:
  * plain Text (no textFormat) -- the default, and what Tr.qml uses, so the ~3,200 ordinary
    call sites are not affected
  * Theme.escapeHtml(TranslationManager.translate(...))  -- BeanBaseDetailsRow.qml:68
  * Theme.joinWithBullet(parts)                          -- escapes each part
  * Theme.replaceEmojiWithImg(text, size)                -- escapes non-emoji chunks unless
    the third argument allowMarkup is true, which callers pass only for HTML they built
    themselves out of already-escaped pieces
"""
import glob, io, re, sys

RICH = re.compile(r'textFormat\s*:\s*Text\.(StyledText|RichText)')
TEXT_BINDING = re.compile(r'\btext\s*:\s*(.+?)(?:\n\s*[a-zA-Z_.]+\s*:|\n\s*\})', re.S)

def blank_comments_and_strings(src: str) -> str:
    """Same length, with comments and literal string text spaced out, so braces in them do not
    count. A template literal's ${...} is code and stays."""
    out, i, n = list(src), 0, len(src)
    blank = lambda a, b: [out.__setitem__(k, " ") for k in range(a, b) if out[k] != "\n"]
    while i < n:
        if src.startswith("//", i):
            j = src.find("\n", i)
            j = n if j < 0 else j
            blank(i, j)
        elif src.startswith("/*", i):
            j = src.find("*/", i + 2)
            j = n if j < 0 else j + 2
            blank(i, j)
        elif src[i] in "\"'":
            # Ends at a newline at the latest: a quote inside a regex literal must not
            # swallow the rest of the file.
            j = i + 1
            while j < n and src[j] != src[i] and src[j] != "\n":
                j += 2 if src[j] == "\\" else 1
            j = min(n, j + 1)
            blank(i, j)
        elif src[i] == "`":
            j = i + 1
            while j < n and src[j] != "`":
                if src.startswith("${", j):
                    depth, j = 1, j + 2
                    while j < n and depth:
                        depth += {"{": 1, "}": -1}.get(src[j], 0)
                        j += 1
                    continue
                out[j] = " " if src[j] != "\n" else "\n"
                j += 2 if src[j] == "\\" else 1
            j = min(n, j + 1)
        else:
            j = i + 1
        i = j
    return "".join(out)

def element_text_binding(src: str, code: str, pos: int):
    """The `text:` binding of the element enclosing pos, ignoring child elements."""
    depth, open_at = 0, -1
    for k in range(pos - 1, -1, -1):
        if code[k] == "}":
            depth += 1
        elif code[k] == "{":
            if depth == 0:
                open_at = k
                break
            depth -= 1
    if open_at < 0:
        return None
    depth = 0
    for k in range(open_at + 1, len(code)):
        c = code[k]
        if c == "{":
            depth += 1
        elif c == "}":
            if depth == 0:
                return None
            depth -= 1
        elif depth == 0 and code.startswith("text", k) and (k == 0 or not (code[k - 1].isalnum() or code[k - 1] in "_.")):
            m = TEXT_BINDING.match(src, k)
            if m:
                return m
    return None

def main() -> int:
    findings = []
    for path in sorted(glob.glob("qml/**/*.qml", recursive=True)):
        src = io.open(path, encoding="utf-8").read()
        code = blank_comments_and_strings(src)
        for rich in RICH.finditer(code):
            i = src.count("\n", 0, rich.start())
            # The element's own binding: a sibling's text can sit a line away.
            m = element_text_binding(src, code, rich.start())
            if not m:
                continue
            expr = " ".join(code[m.start(1):m.end(1)].split())
            shown = " ".join(m.group(1).split())
            if "TranslationManager.translate" not in expr:
                continue
            # Escaped, or routed through a helper that escapes.
            if ("escapeHtml" in expr or "joinWithBullet" in expr
                    or ("replaceEmojiWithImg(" in expr and not re.search(r',\s*true\s*\)', expr))):
                continue
            findings.append((path, i + 1, shown[:160]))

    print(f"Checked QML for translated strings bound to StyledText/RichText.")
    if not findings:
        print("None reach a rich-text renderer unescaped.")
        return 0
    print(f"\n{len(findings)} unescaped:\n")
    for path, lineno, expr in findings:
        print(f"  {path}:{lineno}\n      text: {expr}\n")
    print("Wrap the translated value in Theme.escapeHtml(), or drop textFormat if the element")
    print("does not actually need markup.")
    return 1

if __name__ == "__main__":
    sys.exit(main())
