"""Publish a signed Android build from release.yml without regressing release metadata."""

import base64
import json
import os
from pathlib import Path
import re
import subprocess
import sys


COUNTER = "repos/{owner}/{repo}/contents/versioncode.txt"
BUILD_LINE = re.compile(r"^Build[: \t]+(\d+)", re.MULTILINE | re.IGNORECASE)


def run(*args, stdin=None):
    return subprocess.run(args, input=stdin, text=True, stdout=subprocess.PIPE, check=True).stdout


def check_ref(ref, sha):
    lines = run("git", "ls-remote", "--exit-code", "origin", ref, ref + "^{}")
    refs = {name: oid for oid, name in (line.split() for line in lines.splitlines())}
    if refs.get(ref + "^{}", refs.get(ref)) != sha:
        raise RuntimeError(f"{ref} moved since this build started")


def read_notes(tag, build):
    notes = json.loads(run("gh", "release", "view", tag, "--json", "body"))["body"]
    if any(int(m[1]) > build for m in BUILD_LINE.finditer(notes)):
        raise RuntimeError(f"{tag} already advertises a newer build")
    return notes


def with_build(notes, build):
    line = f"Build: {build}"
    if BUILD_LINE.search(notes):
        return BUILD_LINE.sub(line, notes)
    heading = re.search(r"^## [^\r\n]*", notes, re.MULTILINE)
    if heading:
        return notes[:heading.end()] + "\n\n" + line + notes[heading.end():]
    return line + ("\n\n" + notes if notes else "")


def main_counter(build):
    file = json.loads(run("gh", "api", COUNTER + "?ref=main"))
    current = int(base64.b64decode(file["content"]))
    if current > build:
        raise RuntimeError(f"main already has build {current}, refusing build {build}")
    return current, file["sha"]


def reserve_build(build, ref, sha):
    # Compare the file SHA, so unrelated commits on main survive a concurrent update.
    for attempt in range(3):
        current, blob = main_counter(build)
        if current == build:
            return
        check_ref(ref, sha)
        try:
            run("gh", "api", "--method", "PUT", COUNTER, "--input", "-", stdin=json.dumps({
                "branch": "main", "sha": blob,
                "message": f"ci: bump version code to {build} [skip ci]",
                "content": base64.b64encode(f"{build}\n".encode()).decode(),
            }))
            return
        except subprocess.CalledProcessError:
            if attempt == 2:
                raise


def publish(apk, version, ref, sha, build):
    tagged = ref.startswith("refs/tags/v")
    tag = ref.removeprefix("refs/tags/") if tagged else "v" + version
    if not apk.is_file() or not apk.stat().st_size:
        raise RuntimeError("Missing or empty signed APK")
    if tagged:
        read_notes(tag, build)
        reserve_build(build, ref, sha)
    main_counter(build)
    read_notes(tag, build)
    check_ref(ref, sha)
    run("gh", "release", "upload", tag, str(apk), "--clobber")
    if tagged:
        main_counter(build)
        check_ref(ref, sha)
        # Include any edits made while the APK was uploading.
        notes = read_notes(tag, build)
        updated = with_build(notes, build)
        if updated != notes:
            run("gh", "release", "edit", tag, "--notes-file", "-", stdin=updated)


if __name__ == "__main__":
    publish(Path(sys.argv[1]), sys.argv[2], os.environ["GITHUB_REF"],
            os.environ["GITHUB_SHA"], int(Path("versioncode.txt").read_text()))
