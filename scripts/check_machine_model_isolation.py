#!/usr/bin/env python3
"""Fail on code outside the machine layer that knows which Decent machine it is talking to.

What differs between machines belongs in src/machine/models/ (docs/CLAUDE_MD/MACHINE_MODELS.md).
Before that layer existed, firmware build thresholds sat in three files, model names in two and
USB ids in five, and nothing failed when one copy changed alone. Comments and string literals
are ignored. Testing a build or model number against 0 is allowed: it asks whether the machine
has reported one, not which machine it is.
"""

from __future__ import annotations

import pathlib
import re
import subprocess
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from source_lexer import code_only  # noqa: E402

REPO = pathlib.Path(__file__).resolve().parent.parent

LAYER = "src/machine/models/"
# The simulator stands in for a machine, so it has to know which one.
EXEMPT = (LAYER, "src/simulator/")
SCANNED = ("src", "qml", "android")
JS = (".qml", ".js")
SUFFIXES = (".cpp", ".h", ".mm", ".java") + JS

_NUMBER = r"\b\w*(?:[Bb]uild(?:Number)?|[Mm]achineModel)\b(?:\(\))?"
_CONSTANT = r"\b(?:[1-9]\d*|k[A-Z]\w*)\b"
# Not <<, >> or ->.
_COMPARE = r"(?:[<>=!]=|(?<!<)<(?!<)|(?<![->])>(?!>))"

RULES: list[tuple[re.Pattern[str], str]] = [
    (re.compile(rf"{_NUMBER}\s*{_COMPARE}\s*{_CONSTANT}|{_CONSTANT}\s*{_COMPARE}\s*{_NUMBER}"),
     "compares a firmware build or model number: add a named rule to MachineModel and ask that"),
    (re.compile(r"\b\w*[Bb]engle\w*"),
     "names a machine: ask MachineModel for the feature instead"),
]


def violations(path: str, text: str) -> list[str]:
    if path.startswith(EXEMPT):
        return []
    code = code_only(text, js=path.endswith(JS))
    return [f"{path}:{code.count(chr(10), 0, m.start()) + 1}: `{m.group(0)}` {why}"
            for rule, why in RULES for m in rule.finditer(code)]


def tracked_sources() -> list[str]:
    listed = subprocess.run(["git", "ls-files", *SCANNED], cwd=REPO, capture_output=True,
                            text=True, check=True).stdout.splitlines()
    files = [f for f in listed if f.endswith(SUFFIXES)]
    if not any(f.startswith(LAYER) for f in files):
        sys.exit(f"no source found under {LAYER}; the scan is broken, not the tree.")
    return files


def self_test() -> int:
    cases = [
        ("build threshold", "src/a.cpp", "x;\nif (d->firmwareBuildNumber() >= 1337) {}", 1),
        ("named threshold", "src/a.cpp", "return build < kMinFirmwareBuild;", 1),
        ("constant first", "src/a.cpp", "return 1337 <= m_firmwareBuildNumber;", 1),
        ("model number", "src/a.cpp", "if (machineModel() == 4) {}", 1),
        ("model number in QML", "qml/A.qml", "Item { visible: DE1Device.machineModel >= 128 }", 1),
        ("machine by name", "src/a.cpp", "if (isBengle()) {}", 1),
        ("machine class", "src/a.h", "class BengleModel;", 1),
        ("machine by name in Java", "android/A.java", "boolean isBengle;", 1),
        ("known or not", "src/a.cpp", "if (firmwareBuildNumber() > 0 && machineModel == 0) {}", 0),
        ("two reported numbers", "src/a.cpp", "return d.model == machineModel;", 0),
        ("logged", "src/a.cpp", "log << fwBuild << 1337;", 0),
        ("comment", "src/a.cpp", "// Bengle: build >= 1337\nint x;", 0),
        ("string", "qml/A.qml", 'Item { property string s: "Bengle" }', 0),
        ("the layer", LAYER + "b/b.cpp", "bool BengleModel::x(int build) { return build > 9; }", 0),
        ("the simulator", "src/simulator/s.cpp", "bool simulateBengle;", 0),
    ]
    failed = 0
    for label, path, text, expect in cases:
        got = violations(path, text)
        if len(got) != expect:
            failed += 1
            print(f"FAIL {label}: expected {expect} finding(s), got {got}")
    print(f"check_machine_model_isolation self-test: {len(cases) - failed}/{len(cases)} passed")
    return 1 if failed else 0


def main() -> int:
    if "--self-test" in sys.argv[1:]:
        return self_test()
    files = tracked_sources()
    found = []
    for path in files:
        found += violations(path, (REPO / path).read_text(encoding="utf-8", errors="replace"))
    for v in found:
        print(v)
    if found:
        print(f"\n{len(found)} place(s) outside {LAYER} know which machine this is.")
        return 1
    print(f"Machine differences stay in {LAYER}: {len(files)} file(s) checked.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
