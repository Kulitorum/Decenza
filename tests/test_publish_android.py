"""Exercise the release step without contacting GitHub or touching a checkout."""

import base64
import json
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import publish_android as release


class AndroidPublication(unittest.TestCase):
    def setUp(self):
        self.ref = "refs/tags/v2.0.0"
        self.commit = "build-sha"
        self.notes = "## Changes\nA fix\n"
        self.counter = 42
        self.rejects = 0
        self.on_reject = None
        self.on_upload = None
        self.actions = []
        runner = patch.object(release, "run", side_effect=self.run_command)
        runner.start()
        self.addCleanup(runner.stop)

    def run_command(self, *args, stdin=None):
        if args[:2] == ("git", "ls-remote"):
            if self.ref.startswith("refs/heads/"):
                return f"{self.commit}\t{self.ref}\n"
            refs = {self.ref: "tag-object", self.ref + "^{}": self.commit}
            return "".join(f"{refs[ref]}\t{ref}\n" for ref in args[4:] if ref in refs)
        if args[:3] == ("gh", "release", "view"):
            if self.notes is None:
                raise subprocess.CalledProcessError(1, args)
            return json.dumps({"body": self.notes})
        if args[:2] == ("gh", "api"):
            if "--method" not in args:
                encoded = base64.b64encode(str(self.counter).encode()).decode()
                return json.dumps({"content": encoded, "sha": f"blob-{self.counter}"})
            data = json.loads(stdin)
            self.assertEqual(data["sha"], f"blob-{self.counter}")
            self.assertEqual(data["branch"], "main")
            if self.rejects:
                self.rejects -= 1
                if self.on_reject:
                    self.on_reject()
                raise subprocess.CalledProcessError(1, args)
            self.counter = int(base64.b64decode(data["content"]))
            self.actions.append("reserve")
        elif args[:3] == ("gh", "release", "upload"):
            self.assertEqual(args[3], "v2.0.0")
            self.actions.append("upload")
            if self.on_upload:
                self.on_upload()
        elif args[:3] == ("gh", "release", "edit"):
            self.actions.append("edit")
            self.notes = stdin
        else:
            self.fail(args)

    def publish(self):
        release.publish(Path(__file__), "2.0.0", self.ref, "build-sha", 43)

    def test_preserves_notes_and_allows_retry(self):
        self.rejects = 1
        self.publish()
        self.assertEqual(self.counter, 43)
        self.assertEqual(self.notes, "## Changes\n\nBuild: 43\nA fix\n")
        self.publish()
        self.assertEqual(self.actions, ["reserve", "upload", "edit", "upload"])

    def test_empty_and_existing_build_line(self):
        self.notes = ""
        self.publish()
        self.assertEqual(self.notes, "Build: 43")
        self.assertEqual(release.with_build("Build 41\nNotes\n", 43), "Build: 43\nNotes\n")

    def test_refuse_unsafe_publication(self):
        for field, value in (("commit", "moved"), ("counter", 44), ("notes", "Build: 44"),
                             ("notes", None), ("rejects", 3)):
            with self.subTest(field=field, value=value), patch.object(self, field, value):
                with self.assertRaises((RuntimeError, subprocess.CalledProcessError)):
                    self.publish()
                self.assertEqual(self.actions, [])

    def test_branch_does_not_update_release_metadata(self):
        self.ref = "refs/heads/test"
        self.publish()
        self.assertEqual(self.actions, ["upload"])

    def test_concurrent_newer_counter_stops_retry(self):
        self.rejects = 1
        self.on_reject = lambda: setattr(self, "counter", 44)
        with self.assertRaises(RuntimeError):
            self.publish()
        self.assertEqual(self.actions, [])

    def test_preserve_changes_during_upload(self):
        self.on_upload = lambda: setattr(self, "notes", "Edited")
        self.publish()
        self.assertEqual(self.notes, "Build: 43\n\nEdited")

    def test_failed_reread_or_superseded_upload_does_not_replace_notes(self):
        self.counter = 43
        for field, value in (("notes", None), ("notes", "Build: 44"), ("commit", "moved"), ("counter", 44)):
            with self.subTest(field=field, value=value), patch.object(self, field, getattr(self, field)):
                self.actions.clear()
                self.on_upload = lambda: setattr(self, field, value)
                with self.assertRaises((subprocess.CalledProcessError, RuntimeError)):
                    self.publish()
                self.assertEqual(self.actions, ["upload"])


if __name__ == "__main__":
    unittest.main()
