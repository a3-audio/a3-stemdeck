# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
"""convert_place: puts converted .a3mkv files into the live library and moves
the old files aside. Never deletes, never overwrites, resumes after a stop."""

import ast
import contextlib
import errno
import hashlib
import io
import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
SCRIPT = REPO / "tools" / "convert_place.py"
sys.path.insert(0, str(REPO / "tools"))
import convert_place as cp  # noqa: E402

FOLDER = "Artist/Album"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def tree(root):
    """Every path under root with its kind and content, links not followed."""
    root = Path(root)
    if not os.path.lexists(root):
        return None
    found = {}
    for directory, folders, files in os.walk(root):
        for name in folders + files:
            path = Path(directory) / name
            relative = str(path.relative_to(root))
            if path.is_symlink():
                found[relative] = ("link", os.readlink(path))
            elif path.is_dir():
                found[relative] = ("dir",)
            else:
                found[relative] = ("file", path.read_bytes())
    return found


class PlaceCase(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(os.path.realpath(tmp.name)) / "a root with spaces"
        self.library = self.root / "stems"
        self.alt = self.root / "stems-alt"
        self.incoming = self.root / "incoming"
        self.ledger = self.root / "convert-ledger.jsonl"
        self.library.mkdir(parents=True)
        self.incoming.mkdir()
        self.records = []

    def make_set(self, name, folder=FOLDER, stems=4, events=True, analysis=True, original=True, a3mkv=None,
                 sidecar=None):
        """Old files in the library, the built file in incoming, the record."""
        base = self.library / folder
        moves = []
        for slot in range(1, stems + 1):
            moves.append(f"{name} - {slot} - Stem{slot}.flac")
        sidecar = name if sidecar is None else sidecar
        if events:
            moves.append(f"{sidecar}.a3events.json")
        if analysis:
            moves.append(f"{sidecar}.a3analysis.json")
        if original:
            moves.append(f"originals/{name}.wav")
        move = []
        for index, relative in enumerate(moves):
            path = base / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            data = f"{name}|{relative}|{index}".encode("utf-8", "surrogateescape") * 3
            path.write_bytes(data)
            library_relative = os.path.join(folder, relative) if folder else relative
            move.append({"path": library_relative, "size": len(data), "sha256": digest(data)})
        built = a3mkv if a3mkv is not None else f"A3MKV {name}".encode("utf-8", "surrogateescape") * 7
        built_relative = os.path.join(folder, name + ".a3mkv") if folder else name + ".a3mkv"
        target = self.incoming / built_relative
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(built)
        record = {"set": os.path.join(folder, name) if folder else name, "folder": folder, "name": name,
                  "status": "OK", "uuid": "00000000-0000-4000-8000-000000000000",
                  "a3mkv": {"path": built_relative, "size": len(built), "sha256": digest(built)},
                  "move": move, "meta_sha256": "0" * 64}
        self.records.append(record)
        return record

    def write_ledger(self, lines=None):
        if lines is None:
            lines = [json.dumps(record, ensure_ascii=True) for record in self.records]
        self.ledger.write_text("\n".join(lines) + "\n", encoding="ascii")

    def place(self, record, dry_run=False):
        return cp.place_set(record, self.library, self.alt, self.incoming, dry_run)

    def run_cli(self, *extra, ledger=True):
        if ledger:
            self.write_ledger()
        argv = ["--library", str(self.library), "--alt", str(self.alt), "--incoming", str(self.incoming),
                "--ledger", str(self.ledger)] + list(extra)
        out, err = io.StringIO(), io.StringIO()
        with mock.patch.object(cp.os, "nice"), contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = cp.main(argv)
        return code, out.getvalue(), err.getvalue()

    def target(self, record):
        return self.library / record["folder"] / (record["name"] + ".a3mkv")

    def incoming_bytes(self, record):
        return (self.incoming / record["a3mkv"]["path"]).read_bytes()

    def assert_placed(self, record):
        self.assertEqual(self.target(record).read_bytes(), self.incoming_bytes(record))
        for entry in record["move"]:
            self.assertFalse(os.path.lexists(self.library / entry["path"]), entry["path"])
            moved = self.alt / entry["path"]
            self.assertEqual(digest(moved.read_bytes()), entry["sha256"], entry["path"])
        self.assertEqual(self.leftover_tmps(), [])

    def assert_untouched(self, record):
        self.assertFalse(os.path.lexists(self.target(record)))
        for entry in record["move"]:
            self.assertEqual(digest((self.library / entry["path"]).read_bytes()), entry["sha256"])
        self.assertEqual(self.leftover_tmps(), [])

    def leftover_tmps(self):
        return [path for path in self.root.rglob("*") if path.name.endswith(".a3tmp")]

    def interrupt_after(self, record, moved):
        """The state a stop leaves: the .a3mkv placed and the first `moved` files in alt."""
        self.target(record).write_bytes(self.incoming_bytes(record))
        for entry in record["move"][:moved]:
            destination = self.alt / entry["path"]
            destination.parent.mkdir(parents=True, exist_ok=True)
            os.rename(self.library / entry["path"], destination)


class Placing(PlaceCase):
    def test_PlacesTheFileAndMovesEveryOldFile(self):
        record = self.make_set("Plain")
        result = self.place(record)
        self.assertEqual(result.status, "OK", result)
        self.assert_placed(record)
        self.assertTrue((self.alt / FOLDER / "originals" / "Plain.wav").is_file())
        self.assertFalse((self.library / FOLDER / "Plain.a3events.json").exists())
        self.assertFalse((self.library / FOLDER / "Plain.a3analysis.json").exists())
        self.assertEqual(sorted(p.name for p in (self.library / FOLDER).iterdir()), ["Plain.a3mkv", "originals"])

    def test_PlacesASetWithoutOriginal(self):
        record = self.make_set("Silent", original=False, analysis=False)
        result = self.place(record)
        self.assertEqual(result.status, "OK", result)
        self.assert_placed(record)
        self.assertFalse((self.alt / FOLDER / "originals").exists())

    def test_OneFileSetMovesItsOwnEventsFile(self):
        record = self.make_set("Solo", stems=1, analysis=False, original=False)
        self.assertEqual(self.place(record).status, "OK")
        self.assertFalse(os.path.lexists(self.library / FOLDER / "Solo.a3events.json"))
        self.assertTrue((self.alt / FOLDER / "Solo.a3events.json").is_file())

    def test_TopLevelSetIsPlaced(self):
        record = self.make_set("Top", folder="")
        self.assertEqual(self.place(record).status, "OK")
        self.assert_placed(record)
        self.assertTrue((self.alt / "originals" / "Top.wav").is_file())

    def test_OddNamesArePlacedExactly(self):
        names = ["it's \"q\"", "-dash", "--two", "Ünï ☃", "a\nb", ".lead", "A - 1 - B", "a, b (c)"]
        records = [self.make_set(name, folder="Odd \"f\"/-x ü") for name in names]
        code, out, _ = self.run_cli()
        self.assertEqual(code, 0, out)
        for record in records:
            self.assert_placed(record)
        lines = out.splitlines()
        self.assertEqual(len(lines), len(names) + 1, out)
        self.assertIn('OK Odd "f"/-x ü/a\\nb: ', out)

    def test_UndecodableNameIsPlacedExactly(self):
        name = os.fsdecode(b"bad \xff name")
        try:
            (self.root / name).touch()
        except (OSError, UnicodeError):
            self.skipTest("file system refuses undecodable names")
        record = self.make_set(name)
        self.assertEqual(self.place(record).status, "OK")
        self.assert_placed(record)

    def test_ExistingIdenticalA3mkvIsAccepted(self):
        record = self.make_set("Same")
        self.target(record).write_bytes(self.incoming_bytes(record))
        self.assertEqual(self.place(record).status, "OK")
        self.assert_placed(record)

    def test_PlacedFileNeedsNoIncomingAnyMore(self):
        record = self.make_set("Gone")
        self.interrupt_after(record, 1)
        os.rename(self.incoming / record["a3mkv"]["path"], self.root / "elsewhere")
        self.assertEqual(self.place(record).status, "OK")
        self.assertEqual(self.target(record).read_bytes(), self.root.joinpath("elsewhere").read_bytes())


class Refusing(PlaceCase):
    def test_ChangedInputIsRefusedAndNothingMoves(self):
        record = self.make_set("Changed")
        stem = self.library / record["move"][2]["path"]
        data = bytearray(stem.read_bytes())
        data[0] ^= 1
        stem.write_bytes(bytes(data))
        before = tree(self.root)
        result = self.place(record)
        self.assertEqual(result.status, "FAILED")
        self.assertIn("changed since build: " + record["move"][2]["path"], result.detail)
        self.assertEqual(tree(self.root), before)

    def test_ChangedSizeIsRefused(self):
        record = self.make_set("Grown")
        with open(self.library / record["move"][-1]["path"], "ab") as stream:
            stream.write(b"x")
        before = tree(self.root)
        result = self.place(record)
        self.assertEqual(result.status, "FAILED")
        self.assertIn("changed since build", result.detail)
        self.assertEqual(tree(self.root), before)

    def test_WrongIncomingHashIsRefused(self):
        record = self.make_set("Wrong")
        incoming = self.incoming / record["a3mkv"]["path"]
        data = bytearray(incoming.read_bytes())
        data[-1] ^= 1
        incoming.write_bytes(bytes(data))
        before = tree(self.root)
        result = self.place(record)
        self.assertEqual(result.status, "FAILED")
        self.assertIn("incoming", result.detail)
        self.assertEqual(tree(self.root), before)

    def test_MissingIncomingIsRefused(self):
        record = self.make_set("Absent")
        (self.incoming / record["a3mkv"]["path"]).rename(self.root / "aside")
        before = tree(self.library)
        result = self.place(record)
        self.assertEqual(result.status, "FAILED")
        self.assertIn("incoming", result.detail)
        self.assertEqual(tree(self.library), before)
        self.assertIsNone(tree(self.alt))

    def test_ExistingTargetInAltIsRefused(self):
        record = self.make_set("Taken")
        blocker = self.alt / record["move"][1]["path"]
        blocker.parent.mkdir(parents=True)
        blocker.write_bytes(b"someone else's file")
        before = tree(self.root)
        result = self.place(record)
        self.assertEqual(result.status, "FAILED")
        self.assertIn(record["move"][1]["path"], result.detail)
        self.assertEqual(tree(self.root), before)

    def test_IdenticalFileInAltWhileStillInTheLibraryIsRefused(self):
        record = self.make_set("Twice")
        entry = record["move"][0]
        copy = self.alt / entry["path"]
        copy.parent.mkdir(parents=True)
        copy.write_bytes((self.library / entry["path"]).read_bytes())
        before = tree(self.root)
        self.assertEqual(self.place(record).status, "FAILED")
        self.assertEqual(tree(self.root), before)

    def test_ExistingDifferentA3mkvIsRefused(self):
        record = self.make_set("Other")
        self.target(record).write_bytes(b"a different a3mkv")
        before = tree(self.root)
        result = self.place(record)
        self.assertEqual(result.status, "FAILED")
        self.assertIn("Other.a3mkv", result.detail)
        self.assertEqual(tree(self.root), before)

    def test_FileMissingEverywhereIsRefused(self):
        record = self.make_set("Lost")
        (self.library / record["move"][3]["path"]).rename(self.root / "lost")
        before = tree(self.root)
        result = self.place(record)
        self.assertEqual(result.status, "FAILED")
        self.assertIn(record["move"][3]["path"], result.detail)
        self.assertEqual(tree(self.root), before)

    def test_FilesInAltWithoutTheA3mkvAreRefused(self):
        record = self.make_set("Orphan")
        self.interrupt_after(record, 2)
        self.target(record).rename(self.root / "removed by hand")
        before = tree(self.root)
        self.assertEqual(self.place(record).status, "FAILED")
        self.assertEqual(tree(self.root), before)

    def test_AlreadyMovedFileThatDiffersIsRefused(self):
        record = self.make_set("Drift")
        self.interrupt_after(record, 2)
        (self.alt / record["move"][1]["path"]).write_bytes(b"changed in alt")
        before = tree(self.root)
        result = self.place(record)
        self.assertEqual(result.status, "FAILED")
        self.assertIn(record["move"][1]["path"], result.detail)
        self.assertEqual(tree(self.root), before)

    def test_AltOnAnotherFileSystemIsRefusedBeforeAnything(self):
        record = self.make_set("Far")
        before = tree(self.root)
        with mock.patch.object(cp, "same_file_system", return_value=False):
            result = self.place(record)
        self.assertEqual(result.status, "FAILED")
        self.assertIn("file system", result.detail)
        self.assertEqual(tree(self.root), before)


class UntrustedLedger(PlaceCase):
    def outside(self):
        victim = self.root / "outside" / "victim.flac"
        victim.parent.mkdir(exist_ok=True)
        victim.write_bytes(b"victim")
        return victim

    def assert_refused(self, record):
        before = tree(self.root)
        result = self.place(record)
        self.assertEqual(result.status, "FAILED", result)
        self.assertEqual(tree(self.root), before)
        return result

    def test_DotDotInAMovePathIsRefused(self):
        victim = self.outside()
        record = self.make_set("Escape")
        record["move"].append({"path": FOLDER + "/../../../outside/victim.flac", "size": 6,
                               "sha256": digest(b"victim")})
        self.assert_refused(record)
        self.assertTrue(victim.exists())

    def test_AbsoluteMovePathIsRefused(self):
        victim = self.outside()
        record = self.make_set("Absolute")
        record["move"].append({"path": str(victim), "size": 6, "sha256": digest(b"victim")})
        self.assert_refused(record)

    def test_MovePathOutsideTheSetsFolderIsRefused(self):
        record = self.make_set("Wide")
        other = self.library / "Other" / "x.flac"
        other.parent.mkdir()
        other.write_bytes(b"x")
        record["move"].append({"path": "Other/x.flac", "size": 1, "sha256": digest(b"x")})
        self.assert_refused(record)

    def test_BadFolderOrNameIsRefused(self):
        for folder, name in (("../up", "N"), ("/abs", "N"), (FOLDER, "a/b"), (FOLDER, ".."), ("a//b", "N"),
                             ("./a", "N")):
            with self.subTest(folder=folder, name=name):
                record = self.make_set("Fine")
                record["folder"], record["name"] = folder, name
                self.assertEqual(self.place(record).status, "FAILED")

    def test_A3mkvPathMustBeTheSetsOwn(self):
        record = self.make_set("Mine")
        self.make_set("Theirs")
        record["a3mkv"] = dict(self.records[1]["a3mkv"])
        self.assert_refused(record)

    def test_SymlinkMoveSourceIsRefused(self):
        victim = self.outside()
        record = self.make_set("Linked")
        entry = record["move"][0]
        source = self.library / entry["path"]
        data = source.read_bytes()
        source.unlink()
        victim.write_bytes(data)
        source.symlink_to(victim)
        result = self.assert_refused(record)
        self.assertIn("link", result.detail)

    def test_SymlinkFolderInTheLibraryIsRefused(self):
        record = self.make_set("Deep", folder="Real")
        (self.library / "Via").symlink_to(self.library / "Real")
        record = json.loads(json.dumps(record).replace('"Real', '"Via'))
        record["folder"] = "Via"
        (self.incoming / "Via").mkdir()
        os.rename(self.incoming / "Real" / "Deep.a3mkv", self.incoming / "Via" / "Deep.a3mkv")
        result = self.assert_refused(record)
        self.assertIn("link", result.detail)

    def test_SymlinkInAltIsRefused(self):
        record = self.make_set("AltLink")
        elsewhere = self.root / "elsewhere"
        elsewhere.mkdir()
        (self.alt / "Artist").mkdir(parents=True)
        (self.alt / FOLDER).symlink_to(elsewhere)
        result = self.assert_refused(record)
        self.assertIn("link", result.detail)
        self.assertEqual(list(elsewhere.iterdir()), [])

    def test_SymlinkIncomingIsRefused(self):
        record = self.make_set("InLink")
        incoming = self.incoming / record["a3mkv"]["path"]
        real = self.root / "real.a3mkv"
        os.rename(incoming, real)
        incoming.symlink_to(real)
        self.assert_refused(record)


class Resuming(PlaceCase):
    def test_CrossDeviceRenameIsPartialAndResumable(self):
        record = self.make_set("Cross")
        real_rename = os.rename
        second = str(self.library / record["move"][1]["path"])

        def rename(source, destination):
            if os.fspath(source) == second:
                raise OSError(errno.EXDEV, os.strerror(errno.EXDEV))
            return real_rename(source, destination)

        with mock.patch.object(cp.os, "rename", side_effect=rename):
            result = self.place(record)
        self.assertEqual(result.status, "PARTIAL")
        self.assertIn(record["move"][1]["path"], result.detail)
        self.assertEqual(self.target(record).read_bytes(), self.incoming_bytes(record))
        self.assertTrue((self.alt / record["move"][0]["path"]).exists())
        self.assertTrue((self.library / record["move"][1]["path"]).exists())
        result = self.place(record)
        self.assertEqual(result.status, "OK", result)
        self.assert_placed(record)
        self.assertEqual(self.place(record).status, "SKIPPED")

    def test_StopAfterTheCopyResumes(self):
        record = self.make_set("Copied")
        tmp = self.library / FOLDER / ".Copied.a3mkv.a3tmp"
        tmp.write_bytes(self.incoming_bytes(record)[:5])
        self.assertEqual(self.place(record).status, "OK")
        self.assert_placed(record)

    def test_StopAfterThePlacementResumes(self):
        record = self.make_set("Placed")
        self.interrupt_after(record, 0)
        self.assertEqual(self.place(record).status, "OK")
        self.assert_placed(record)

    def test_StopAfterTheFirstMoveResumes(self):
        record = self.make_set("First")
        self.interrupt_after(record, 1)
        self.assertEqual(self.place(record).status, "OK")
        self.assert_placed(record)

    def test_StopAfterTheLastMoveIsSkipped(self):
        record = self.make_set("Last")
        self.interrupt_after(record, len(record["move"]))
        before = tree(self.root)
        self.assertEqual(self.place(record).status, "SKIPPED")
        self.assertEqual(tree(self.root), before)

    def test_RerunIsSkipped(self):
        record = self.make_set("Again")
        self.assertEqual(self.run_cli()[0], 0)
        before = tree(self.root)
        code, out, _ = self.run_cli()
        self.assertEqual(code, 0)
        self.assertTrue(out.startswith("SKIPPED Artist/Album/Again: "), out)
        self.assertEqual(tree(self.root), before)

    def test_FailedRenameOfTheA3mkvRemovesOnlyItsTmp(self):
        record = self.make_set("NoRoom")
        real_rename = os.rename

        def rename(source, destination):
            if os.fspath(source).endswith(".a3tmp"):
                raise OSError(errno.ENOSPC, os.strerror(errno.ENOSPC))
            return real_rename(source, destination)

        no_space = OSError(errno.ENOSPC, os.strerror(errno.ENOSPC))
        no_links = OSError(errno.EPERM, os.strerror(errno.EPERM))
        for link_error in (no_space, no_links):
            with self.subTest(link=link_error.errno), mock.patch.object(cp.os, "link", side_effect=link_error), \
                    mock.patch.object(cp.os, "rename", side_effect=rename):
                result = self.place(record)
            self.assertEqual(result.status, "FAILED")
            self.assert_untouched(record)

    def test_IncomingChangedDuringTheCopyIsFailed(self):
        record = self.make_set("Racing")
        real_copy = cp.copy_hashed

        def copy(source, descriptor):
            incoming = self.incoming / record["a3mkv"]["path"]
            incoming.write_bytes(b"changed meanwhile" * 9)
            return real_copy(source, descriptor)

        with mock.patch.object(cp, "copy_hashed", side_effect=copy):
            result = self.place(record)
        self.assertEqual(result.status, "FAILED")
        self.assert_untouched(record)


class NoDeletion(PlaceCase):
    def test_NoDeletion(self):
        real = {"remove": os.remove, "unlink": os.unlink, "rmdir": os.rmdir, "rename": os.rename}

        def only_tmp(name):
            def guarded(path, *args, **kwargs):
                if not os.fspath(path).endswith(".a3tmp"):
                    raise AssertionError(f"{name} {path}")
                return real[name](path, *args, **kwargs)
            return guarded

        def no_overwrite(source, destination, *args, **kwargs):
            if os.path.lexists(destination):
                raise AssertionError(f"rename over {destination}")
            return real["rename"](source, destination, *args, **kwargs)

        plain = self.make_set("Plain")
        stale = self.make_set("Stale")
        (self.library / FOLDER / ".Stale.a3mkv.a3tmp").write_bytes(b"half")
        failing = self.make_set("Failing")
        (self.incoming / failing["a3mkv"]["path"]).write_bytes(b"not it")
        resumed = self.make_set("Resumed")
        self.interrupt_after(resumed, 2)
        with mock.patch.object(os, "remove", only_tmp("remove")), \
                mock.patch.object(os, "unlink", only_tmp("unlink")), \
                mock.patch.object(os, "rmdir", only_tmp("rmdir")), \
                mock.patch.object(os, "rename", no_overwrite), \
                mock.patch.object(os, "replace", side_effect=AssertionError("replace")), \
                mock.patch.object(shutil, "rmtree", side_effect=AssertionError("rmtree")), \
                mock.patch.object(shutil, "move", side_effect=AssertionError("move")):
            code, out, _ = self.run_cli()
        self.assertEqual(code, 2, out)
        for record in (plain, stale, resumed):
            self.assert_placed(record)
        self.assertIn("FAILED Artist/Album/Failing", out)


class CommandLine(PlaceCase):
    def test_DryRunTouchesNothing(self):
        self.make_set("Plain")
        self.make_set("Bad")
        (self.incoming / self.records[1]["a3mkv"]["path"]).write_bytes(b"bad")
        self.write_ledger()
        before = tree(self.root)
        code, out, _ = self.run_cli("--dry-run", ledger=False)
        self.assertEqual(tree(self.root), before)
        self.assertFalse(os.path.lexists(self.alt))
        self.assertIn("WOULD-PLACE Artist/Album/Plain: ", out)
        self.assertIn("FAILED Artist/Album/Bad: ", out)
        self.assertEqual(code, 2)

    def test_DryRunOfACleanLedgerExitsZero(self):
        self.make_set("Plain")
        code, out, _ = self.run_cli("--dry-run")
        self.assertEqual(code, 0, out)

    def test_FailedSetsDoNotStopOthers(self):
        first = self.make_set("One")
        bad = self.make_set("Two")
        third = self.make_set("Three")
        (self.library / bad["move"][0]["path"]).write_bytes(b"edited")
        code, out, _ = self.run_cli()
        self.assertEqual(code, 2)
        self.assert_placed(first)
        self.assert_placed(third)
        self.assertEqual([line.split(" ")[0] for line in out.splitlines()[:3]], ["OK", "FAILED", "OK"])

    def test_PartialExitsNonZero(self):
        self.make_set("Part")
        with mock.patch.object(cp.os, "rename", side_effect=self._fail_moves()):
            code, out, _ = self.run_cli()
        self.assertEqual(code, 2)
        self.assertTrue(out.startswith("PARTIAL "), out)

    def _fail_moves(self):
        real_rename = os.rename

        def rename(source, destination):
            if not os.fspath(source).endswith(".a3tmp"):
                raise OSError(errno.EACCES, os.strerror(errno.EACCES))
            return real_rename(source, destination)
        return rename

    def test_OnlyLimitsToOneFolder(self):
        top = self.make_set("Top", folder="")
        album = self.make_set("In", folder="Artist")
        deeper = self.make_set("Deeper", folder="Artist/Album")
        code, out, _ = self.run_cli("--only", "Artist/")
        self.assertEqual(code, 0, out)
        self.assert_placed(album)
        self.assert_untouched(top)
        self.assert_untouched(deeper)
        for dot in (".", ""):
            with self.subTest(only=dot):
                code, out, _ = self.run_cli("--only", dot)
                self.assertEqual(code, 0, out)
                self.assert_placed(top)
                self.assert_untouched(deeper)

    def test_UnknownLedgerLinesAreIgnored(self):
        good = self.make_set("Good")
        hidden = self.make_set("Hidden")
        failed = dict(hidden, status="FAILED")
        newer = dict(hidden, version=2)
        wrong_size = json.loads(json.dumps(hidden))
        wrong_size["a3mkv"]["size"] = "12"
        wrong_move = dict(hidden, move={"path": "x"})
        bool_size = json.loads(json.dumps(hidden))
        bool_size["move"][0]["size"] = True
        bad_hash = json.loads(json.dumps(hidden))
        bad_hash["move"][0]["sha256"] = "XYZ"
        lines = ["not json", "[1, 2]", "", json.dumps(failed), json.dumps(newer), json.dumps(wrong_size),
                 json.dumps(wrong_move), json.dumps(bool_size), json.dumps(bad_hash), json.dumps(good),
                 '{"set": "torn", "fol']
        self.ledger.write_text("\n".join(lines), encoding="ascii")
        code, out, err = self.run_cli(ledger=False)
        self.assertEqual(code, 0, out + err)
        self.assert_placed(good)
        self.assert_untouched(hidden)
        self.assertEqual(len(out.splitlines()), 2, out)
        self.assertIn("ignored", err)
        self.assertIn("line 6", err)

    def test_InvalidLaterRecordDoesNotHideAnEarlierOne(self):
        record = self.make_set("Kept")
        broken = json.loads(json.dumps(record))
        broken["move"] = "nope"
        self.write_ledger([json.dumps(record), json.dumps(broken)])
        code, out, _ = self.run_cli(ledger=False)
        self.assertEqual(code, 0, out)
        self.assert_placed(record)

    def test_LastOkRecordWins(self):
        old = self.make_set("Rebuilt", a3mkv=b"first build")
        new = json.loads(json.dumps(old))
        data = b"second build"
        (self.incoming / new["a3mkv"]["path"]).write_bytes(data)
        new["a3mkv"].update(size=len(data), sha256=digest(data))
        self.write_ledger([json.dumps(old), json.dumps(new)])
        code, out, _ = self.run_cli(ledger=False)
        self.assertEqual(code, 0, out)
        self.assertEqual(self.target(new).read_bytes(), data)

    def test_OverlappingRootsAreRefused(self):
        self.make_set("Plain")
        self.write_ledger()
        before = tree(self.root)
        for alt in (self.library / "alt", self.root):
            with self.subTest(alt=alt):
                self.alt = alt
                code, _, err = self.run_cli(ledger=False)
                self.assertEqual(code, 2)
                self.assertIn("inside", err)
        self.assertEqual(tree(self.root), before)

    def test_MissingLedgerIsRefused(self):
        code, _, err = self.run_cli(ledger=False)
        self.assertEqual(code, 2)
        self.assertIn("ledger", err)

    def test_NiceIsCalled(self):
        self.make_set("Plain")
        self.write_ledger()
        with mock.patch.object(cp.os, "nice") as nice, contextlib.redirect_stdout(io.StringIO()):
            cp.main(["--library", str(self.library), "--alt", str(self.alt), "--incoming", str(self.incoming),
                     "--ledger", str(self.ledger)])
        nice.assert_called_once_with(19)

    def test_ShownKeepsALineOneLine(self):
        self.assertEqual(cp.shown("a\nb\r\x1b \\"), "a\\nb\\r\\x1b\\u2028\\\\")


class FixRound1(PlaceCase):
    def test_UnencodableNameFailsThatSetOnly(self):
        good = self.make_set("Good")
        bad = json.loads(json.dumps(self.make_set("Bad")))
        bad["name"] = "x\ud800y"
        bad["set"] = FOLDER + "/x\ud800y"
        self.write_ledger([json.dumps(bad), json.dumps(good)])
        code, out, _ = self.run_cli(ledger=False)
        self.assertEqual(code, 2, out)
        self.assert_placed(good)
        self.assertIn("FAILED Artist/Album/x\\ud800y: ", out)
        out.encode("utf-8")

    def test_UnencodableMovePathFails(self):
        record = self.make_set("Path")
        broken = json.loads(json.dumps(record))
        broken["move"][0]["path"] = FOLDER + "/a\udfffb.flac"
        result = self.place(broken)
        self.assertEqual(result.status, "FAILED")
        self.assert_untouched(record)

    def test_PlaceSetCatchesValueError(self):
        record = self.make_set("Value")
        with mock.patch.object(cp, "_place", side_effect=ValueError("boom")):
            result = self.place(record)
        self.assertEqual(result.status, "FAILED")
        self.assertIn("boom", result.detail)

    def test_ShownEscapesEverySurrogate(self):
        self.assertEqual(cp.shown("a\ud800b\udcffc"), "a\\ud800b\\xffc")

    def test_OnlyIsNormalised(self):
        record = self.make_set("C1", folder="C")
        code, out, _ = self.run_cli("--only", "./C")
        self.assertEqual(code, 0, out)
        self.assert_placed(record)
        record = self.make_set("AB", folder="a/b")
        code, out, _ = self.run_cli("--only", "a//b")
        self.assertEqual(code, 0, out)
        self.assert_placed(record)

    def test_OnlyRefusesAbsoluteAndDotDot(self):
        self.make_set("C1", folder="C")
        before_alt = tree(self.alt)
        for only in ("/", "/C", "../C", "C/../C"):
            with self.subTest(only=only):
                code, out, err = self.run_cli("--only", only)
                self.assertEqual(code, 2)
                self.assertEqual(out, "")
                self.assertIn("--only", err)
        self.assertEqual(tree(self.alt), before_alt)

    def test_OnlyWithoutAMatchingRecordExitsTwo(self):
        record = self.make_set("C1", folder="Artist/Album")
        code, out, err = self.run_cli("--only", "Artist/Albun")
        self.assertEqual(code, 2)
        self.assertIn("no ledger record in folder Artist/Albun", err)
        self.assert_untouched(record)

    def test_TargetCreatedBeforeTheLinkIsNotOverwritten(self):
        record = self.make_set("Intruder")
        real_link = os.link

        def link(source, destination, *args, **kwargs):
            Path(destination).write_bytes(b"someone else")
            return real_link(source, destination, *args, **kwargs)

        with mock.patch.object(cp.os, "link", side_effect=link):
            result = self.place(record)
        self.assertEqual(result.status, "FAILED")
        self.assertIn("meanwhile", result.detail)
        self.assertEqual(self.target(record).read_bytes(), b"someone else")
        self.assertEqual(self.leftover_tmps(), [])
        for entry in record["move"]:
            self.assertTrue((self.library / entry["path"]).exists())

    def test_LinkNotSupportedFallsBackToRename(self):
        record = self.make_set("NoLinks")
        with mock.patch.object(cp.os, "link", side_effect=OSError(errno.EPERM, os.strerror(errno.EPERM))):
            result = self.place(record)
        self.assertEqual(result.status, "OK", result)
        self.assert_placed(record)

    def test_MoveEntryNamedLikeAnA3mkvOrTmpIsRefused(self):
        for bad in ("Other.a3mkv", ".x.a3mkv.a3tmp", "originals/y.a3mkv"):
            with self.subTest(bad=bad):
                record = self.make_set("Guard")
                path = self.library / FOLDER / bad
                path.write_bytes(b"z")
                record["move"].append({"path": f"{FOLDER}/{bad}", "size": 1, "sha256": digest(b"z")})
                before = tree(self.root)
                self.assertEqual(self.place(record).status, "FAILED")
                self.assertEqual(tree(self.root), before)
                path.unlink()

    def test_RealSidecarNamesAreMovedAway(self):
        record = self.make_set("Real", sidecar="Real - 1 - Stem1")
        self.assertEqual(self.place(record).status, "OK")
        self.assert_placed(record)
        for suffix in (".a3events.json", ".a3analysis.json"):
            self.assertFalse(os.path.lexists(self.library / FOLDER / f"Real - 1 - Stem1{suffix}"))
            self.assertTrue((self.alt / FOLDER / f"Real - 1 - Stem1{suffix}").is_file())

    def test_FolderSyncFailureAfterPlacingIsPartialBeforeAnyMove(self):
        record = self.make_set("Sync")
        real_fsync = os.fsync

        def fsync(descriptor):
            if stat.S_ISDIR(os.fstat(descriptor).st_mode):
                raise OSError(errno.EIO, os.strerror(errno.EIO))
            return real_fsync(descriptor)

        with mock.patch.object(cp.os, "fsync", side_effect=fsync):
            result = self.place(record)
        self.assertEqual(result.status, "PARTIAL", result)
        self.assertEqual(self.target(record).read_bytes(), self.incoming_bytes(record))
        for entry in record["move"]:
            self.assertTrue((self.library / entry["path"]).exists())
        self.assertEqual(self.place(record).status, "OK")
        self.assert_placed(record)


class Standalone(unittest.TestCase):
    def test_ImportsOnlyTheStandardLibrary(self):
        source = ast.parse(SCRIPT.read_text(encoding="utf-8"))
        modules = set()
        for node in ast.walk(source):
            if isinstance(node, ast.Import):
                modules.update(alias.name.split(".")[0] for alias in node.names)
            elif isinstance(node, ast.ImportFrom):
                self.assertEqual(node.level, 0)
                modules.add(node.module.split(".")[0])
        self.assertEqual(modules - set(sys.stdlib_module_names), set())

    def test_ParsesAsPython39(self):
        ast.parse(SCRIPT.read_text(encoding="utf-8"), feature_version=(3, 9))

    def test_RunsAsASingleCopiedFile(self):
        with tempfile.TemporaryDirectory() as folder:
            copy = Path(folder) / "convert_place.py"
            shutil.copyfile(SCRIPT, copy)
            done = subprocess.run([sys.executable, "-I", str(copy), "--help"], capture_output=True, text=True,
                                  cwd=folder, check=False)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("--incoming", done.stdout)


if __name__ == "__main__":
    unittest.main()
