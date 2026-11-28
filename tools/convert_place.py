#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
"""Put converted .a3mkv files into the live library; move the old files aside.

Runs on the rig, as one copied file (Python 3.9+, standard library only):

    python3 convert_place.py --library ~/Music/stems --alt ~/Music/stems-alt \\
        --incoming DIR --ledger convert-ledger.jsonl [--only FOLDER] [--dry-run]

`--incoming` is the build's OUT folder copied to the rig; `--ledger` is the
build's convert-ledger.jsonl. Per set (the last OK record per folder and name)
it puts `<folder>/<name>.a3mkv` into the library and moves every file the
record lists under `move` (stems, events, analysis, the matched original) to
`<alt>/<the same path relative to the library>`, so the original
`<folder>/originals/<name>.wav` lands in `<alt>/<folder>/originals/`. One line
per set, `OK|SKIPPED|WOULD-PLACE|FAILED|PARTIAL <set>: <reason>`, then a count.
Exit 0 only when no set is FAILED or PARTIAL. `--only` takes one folder
exactly (not its subfolders; `.` or an empty string is the top level).
`--dry-run` checks everything and writes nothing, not even alt's folders.

Never deleted, never overwritten: the only file this script removes is its own
`.<name>.a3mkv.a3tmp`. Moves are `os.rename` only, never a copy; a rename that
fails (EXDEV or anything else) stops the set as PARTIAL naming the file. The
ledger is untrusted: absolute paths, `..`, empty or `.` components, a move
path outside `<folder>` or `<folder>/originals`, an a3mkv path other than
`<folder>/<name>.a3mkv`, a move file named `*.a3mkv` or `*.a3tmp`, a name
that cannot be a file name (a lone surrogate), and symbolic links anywhere
below the three roots fail the set. Records with fields of the wrong type are
ignored with a note. `--only` naming a folder no record has exits 2.

States of a set, read from the disk on every run (no state file):

    target  = <library>/<folder>/<name>.a3mkv: absent | same sha256 | different
    each move file: in the library only | in alt only | in both | in neither

    target different                      -> FAILED (never overwritten)
    a move file in both or in neither     -> FAILED
    target same, every file in alt only   -> SKIPPED (alt files checked by size)
    target absent, some file in alt       -> FAILED (someone removed the .a3mkv)
    otherwise, before anything is touched, verify: the incoming file's size and
    sha256 (only if the target is absent), every file's size and sha256 where
    it is (library or alt), alt on the library's file system; any mismatch
    -> FAILED with nothing changed. Then:
      1. target absent: copy incoming to `.<name>.a3mkv.a3tmp` beside it
         (a stale one from a killed run is replaced), fsync, check the copy's
         sha256, hard-link it to `<name>.a3mkv` (fails if that name exists,
         so nothing is overwritten) and remove the temporary; where hard
         links are not supported, rename after checking the name is free.
         On failure only the temporary goes -> FAILED. Then fsync the
         folder; if that fails -> PARTIAL before any move
      2. each file still in the library: create alt's folders, rename;
         a failure -> PARTIAL. (Between the "alt target is free" check and
         the rename a file created by someone else would be replaced.)
      3. fsync the folders -> OK
    A rerun after a stop anywhere resumes: after 1 the target is "same" and
    the files are in the library; after part of 2 some are in alt with the
    recorded sha256; after 2 the set is SKIPPED. A playable file exists at
    every instant, because the .a3mkv is in place before the first move.

Two runs at the same time are not supported (each step is idempotent, but
the checks and the renames are not one atomic step). Run it supervised; it
calls os.nice(19)."""

import argparse
import errno
import hashlib
import json
import os
import stat
import sys
from collections import namedtuple
from pathlib import PurePosixPath

Result = namedtuple("Result", "status set detail")

A3MKV_SUFFIX = ".a3mkv"
TMP_SUFFIX = ".a3tmp"
ORIGINALS = "originals"
LEDGER_OK = "OK"
LEDGER_VERSION = 1
CHUNK = 1 << 20
NO_HARD_LINKS = frozenset((errno.EPERM, errno.ENOTSUP, errno.EOPNOTSUPP, errno.EXDEV, errno.EMLINK))
HEX = frozenset("0123456789abcdef")


class Stop(Exception):
    """Ends a set with a status and a reason."""

    def __init__(self, status, detail):
        super().__init__(detail)
        self.status = status
        self.detail = detail


def refused(detail):
    return Stop("FAILED", detail)


# --- output -----------------------------------------------------------------

ESCAPES = {"\n": "\\n", "\r": "\\r", "\t": "\\t", "\\": "\\\\"}


def shown(text):
    """`text` on one line: backslash, control characters, line separators and
    undecodable bytes escaped (the same rule as convert_library.shown; this
    file must stand alone, so it is repeated here)."""
    out = []
    for character in str(text):
        code = ord(character)
        if character in ESCAPES:
            out.append(ESCAPES[character])
        elif code < 0x20 or 0x7F <= code <= 0x9F:
            out.append(f"\\x{code:02x}")
        elif code in (0x2028, 0x2029):
            out.append(f"\\u{code:04x}")
        elif 0xDC80 <= code <= 0xDCFF:
            out.append(f"\\x{code - 0xDC00:02x}")
        elif 0xD800 <= code <= 0xDFFF:            # a lone surrogate no file name can hold
            out.append(f"\\u{code:04x}")
        else:
            out.append(character)
    return "".join(out)


def result_line(result):
    return f"{result.status} {shown(result.set)}: {shown(result.detail)}"


def note(text):
    print("note: " + shown(text), file=sys.stderr)


# --- the ledger -------------------------------------------------------------

def _is_size(value):
    return isinstance(value, int) and not isinstance(value, bool) and value >= 0


def _is_sha256(value):
    return isinstance(value, str) and len(value) == 64 and set(value) <= HEX


def _file_entry_problem(entry, what):
    if not isinstance(entry, dict):
        return f"{what} is not an object"
    if not isinstance(entry.get("path"), str):
        return f"{what}.path is not a string"
    if not _is_size(entry.get("size")):
        return f"{what}.size is not a size"
    if not _is_sha256(entry.get("sha256")):
        return f"{what}.sha256 is not a sha256"
    return None


def record_problem(record):
    """Why an OK record cannot be used as one (wrong types, other version), or None."""
    if not isinstance(record, dict):
        return "not an object"
    if record.get("status") != LEDGER_OK:
        return "not an OK record"
    if record.get("version", LEDGER_VERSION) != LEDGER_VERSION:
        return "a record of another version"
    for field in ("set", "folder", "name"):
        if not isinstance(record.get(field), str):
            return f"{field} is not a string"
    problem = _file_entry_problem(record.get("a3mkv"), "a3mkv")
    if problem:
        return problem
    moves = record.get("move")
    if not isinstance(moves, list) or not moves:
        return "move is not a non-empty list"
    for index, entry in enumerate(moves):
        problem = _file_entry_problem(entry, f"move[{index}]")
        if problem:
            return problem
    return None


def read_ledger(path):
    """The last usable OK record per (folder, name), in the order the sets
    first appear. Lines that are not JSON objects (a torn last line), other
    statuses and unusable records are skipped; the unusable ones with a note."""
    records = {}
    with open(path, "rb") as stream:
        raw = stream.read()
    for number, line in enumerate(raw.split(b"\n"), start=1):
        if not line.strip():
            continue
        try:
            record = json.loads(line.decode("utf-8"))
        except ValueError:
            note(f"ledger line {number} is not a JSON record, ignored")
            continue
        if not isinstance(record, dict):
            note(f"ledger line {number} is not a JSON record, ignored")
            continue
        if record.get("status") != LEDGER_OK:
            continue
        problem = record_problem(record)
        if problem:
            note(f"ledger line {number}: {problem}, ignored")
            continue
        records[(record["folder"], record["name"])] = record
    return list(records.values())


# --- paths from the ledger --------------------------------------------------

def relative_parts(text, what):
    """`text` as path components below a root; anything that could leave it fails."""
    if not text or "\0" in text or text.startswith("/"):
        raise refused(f"unsafe path in the ledger ({what}): {text}")
    parts = text.split("/")
    if any(part in ("", ".", "..") for part in parts):
        raise refused(f"unsafe path in the ledger ({what}): {text}")
    return parts


def folder_parts(folder):
    return [] if folder == "" else relative_parts(folder, "folder")


def checked_name(name):
    if name in ("", ".", "..") or "/" in name or "\0" in name:
        raise refused("unsafe name in the ledger")
    return name


def unencodable(record):
    """The first ledger string that is no file name (os.fsencode refuses it), or None."""
    texts = [record["folder"], record["name"], record["a3mkv"]["path"]] + [entry["path"] for entry in record["move"]]
    for text in texts:
        try:
            os.fsencode(text)
        except UnicodeError:
            return text
    return None


def set_key(record):
    folder, name = record.get("folder"), record.get("name")
    if not isinstance(folder, str) or not isinstance(name, str):
        return "?"
    return f"{folder}/{name}" if folder else name


def joined(root, parts):
    return os.path.join(root, *parts) if parts else root


def inside(root, path):
    """Belt and braces after the component checks: the resolved path stays below root."""
    if not os.path.realpath(path).startswith(root + os.sep):
        raise refused(f"a symbolic link leads out of {root}: {os.path.relpath(path, root)}")


def walk_folders(root, parts, where):
    """True if every folder below root exists; a symbolic link or a non-folder
    on the way fails the set. Missing folders give False."""
    path = root
    for index, part in enumerate(parts):
        path = os.path.join(path, part)
        try:
            info = os.lstat(path)
        except FileNotFoundError:
            return False
        if stat.S_ISLNK(info.st_mode):
            raise refused(f"symbolic link in {where}: {'/'.join(parts[:index + 1])}")
        if not stat.S_ISDIR(info.st_mode):
            raise refused(f"not a folder in {where}: {'/'.join(parts[:index + 1])}")
    return True


def file_info(path, relative, where):
    """lstat of a regular file, or None if nothing is there; a link or anything
    else fails the set."""
    try:
        info = os.lstat(path)
    except FileNotFoundError:
        return None
    if stat.S_ISLNK(info.st_mode):
        raise refused(f"symbolic link in {where}: {relative}")
    if not stat.S_ISREG(info.st_mode):
        raise refused(f"not a regular file in {where}: {relative}")
    return info


def present(root, parts, where):
    """lstat of root/parts if the file is there, else None."""
    if not walk_folders(root, parts[:-1], where):
        return None
    return file_info(joined(root, parts), "/".join(parts), where)


# --- files ------------------------------------------------------------------

def hash_file(path):
    """(size, sha256) of a regular file, read without following a link."""
    descriptor = os.open(path, os.O_RDONLY | os.O_NOFOLLOW)
    with os.fdopen(descriptor, "rb") as stream:
        if not stat.S_ISREG(os.fstat(stream.fileno()).st_mode):
            raise OSError(f"not a regular file: {path}")
        digest = hashlib.sha256()
        size = 0
        while True:
            chunk = stream.read(CHUNK)
            if not chunk:
                return size, digest.hexdigest()
            digest.update(chunk)
            size += len(chunk)


def matches(path, entry):
    return hash_file(path) == (entry["size"], entry["sha256"])


def copy_hashed(source, descriptor):
    """Copy source into the open descriptor; (size, sha256) of what was written."""
    reader = os.open(source, os.O_RDONLY | os.O_NOFOLLOW)
    with os.fdopen(reader, "rb") as stream:
        digest = hashlib.sha256()
        size = 0
        while True:
            chunk = stream.read(CHUNK)
            if not chunk:
                return size, digest.hexdigest()
            digest.update(chunk)
            size += len(chunk)
            view = memoryview(chunk)
            while view:
                view = view[os.write(descriptor, view):]


def fsync_folder(path, strict=False):
    """Make a rename in the folder durable; errors raise only when strict."""
    try:
        descriptor = os.open(path, os.O_RDONLY)
        try:
            os.fsync(descriptor)
        finally:
            os.close(descriptor)
    except OSError:
        if strict:
            raise


def existing_ancestor(path):
    while not os.path.lexists(path):
        parent = os.path.dirname(path)
        if parent == path:
            break
        path = parent
    return path


def same_file_system(first, second):
    """os.rename works between them (alt's nearest existing folder counts)."""
    return os.stat(first).st_dev == os.stat(existing_ancestor(second)).st_dev


def make_folders(root, parts):
    """Create alt's folders one at a time; a link that appeared meanwhile stops."""
    os.makedirs(root, exist_ok=True)
    path = root
    for part in parts:
        path = os.path.join(path, part)
        try:
            os.mkdir(path)
        except FileExistsError:
            pass
        info = os.lstat(path)
        if stat.S_ISLNK(info.st_mode) or not stat.S_ISDIR(info.st_mode):
            raise OSError(f"{path} is not a plain folder")


# --- one set ----------------------------------------------------------------

class SetPlan:
    """A record turned into checked paths."""

    def __init__(self, record, library, alt, incoming):
        self.record = record
        self.name = checked_name(record["name"])
        self.folder = folder_parts(record["folder"])
        self.library, self.alt, self.incoming = library, alt, incoming
        own = self.folder + [self.name + A3MKV_SUFFIX]
        if relative_parts(record["a3mkv"]["path"], "a3mkv.path") != own:
            raise refused(f"a3mkv.path is not {'/'.join(own)}: {record['a3mkv']['path']}")
        self.a3mkv_parts = own
        self.target = joined(library, own)
        self.tmp = joined(library, self.folder + ["." + self.name + A3MKV_SUFFIX + TMP_SUFFIX])
        self.incoming_file = joined(incoming, own)
        self.moves = [self._move(entry) for entry in record["move"]]
        if len({tuple(parts) for _, parts in self.moves}) != len(self.moves):
            raise refused("a file is listed twice under move")
        for root, path in [(library, self.target), (library, self.tmp), (incoming, self.incoming_file)] + \
                [(library, joined(library, parts)) for _, parts in self.moves] + \
                [(alt, joined(alt, parts)) for _, parts in self.moves]:
            inside(root, path)

    def _move(self, entry):
        parts = relative_parts(entry["path"], "move")
        if parts[:-1] not in (self.folder, self.folder + [ORIGINALS]):
            raise refused(f"move path outside the set's folder: {entry['path']}")
        if parts[-1].endswith((A3MKV_SUFFIX, TMP_SUFFIX)):
            raise refused(f"move path names an .a3mkv or a temporary: {entry['path']}")
        return entry, parts


def _target_state(plan):
    info = file_info(plan.target, plan.name + A3MKV_SUFFIX, "the library") \
        if walk_folders(plan.library, plan.folder, "the library") else None
    if info is None:
        return "absent"
    if matches(plan.target, plan.record["a3mkv"]):
        return "same"
    raise refused(f"a different {plan.name}{A3MKV_SUFFIX} is in the library")


def _where(plan, entry, parts):
    in_library = present(plan.library, parts, "the library") is not None
    in_alt = present(plan.alt, parts, "alt") is not None
    if in_library and in_alt:
        raise refused(f"already in alt: {entry['path']}")
    if not in_library and not in_alt:
        raise refused(f"missing in the library and in alt: {entry['path']}")
    return "library" if in_library else "alt"


def _verify(plan, target, in_library, in_alt):
    """Everything a placement relies on, before the first change."""
    if target == "absent":
        if present(plan.incoming, plan.a3mkv_parts, "incoming") is None:
            raise refused(f"incoming file missing: {plan.record['a3mkv']['path']}")
        if not matches(plan.incoming_file, plan.record["a3mkv"]):
            raise refused(f"incoming file differs from the ledger: {plan.record['a3mkv']['path']}")
    for entry, parts in in_library:
        if not matches(joined(plan.library, parts), entry):
            raise refused(f"changed since build: {entry['path']}")
    for entry, parts in in_alt:
        if not matches(joined(plan.alt, parts), entry):
            raise refused(f"in alt but not the recorded file: {entry['path']}")
    if in_library and not same_file_system(joined(plan.library, plan.folder), plan.alt):
        raise refused("alt is on another file system than the library (a rename cannot move there)")


def _remove_own_tmp(path):
    if os.path.lexists(path):
        os.unlink(path)


def _publish(plan):
    """The temporary under the final name, never over an existing file."""
    appeared = refused(f"{plan.name}{A3MKV_SUFFIX} appeared in the library meanwhile")
    try:
        os.link(plan.tmp, plan.target)
        return
    except FileExistsError:
        raise appeared
    except OSError as error:
        if error.errno not in NO_HARD_LINKS:
            raise
    if os.path.lexists(plan.target):
        raise appeared
    os.rename(plan.tmp, plan.target)


def _place_a3mkv(plan):
    """Step 1: copy beside the target, check, rename. Only the temporary is ever removed."""
    try:
        _remove_own_tmp(plan.tmp)
        descriptor = os.open(plan.tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o644)
        try:
            try:
                written = copy_hashed(plan.incoming_file, descriptor)
                os.fsync(descriptor)
            finally:
                os.close(descriptor)
            if written != (plan.record["a3mkv"]["size"], plan.record["a3mkv"]["sha256"]):
                raise refused("incoming file changed during the copy")
            _publish(plan)
        except BaseException:
            try:
                _remove_own_tmp(plan.tmp)
            except OSError:
                pass
            raise
    except OSError as error:
        raise refused(f"could not place {plan.name}{A3MKV_SUFFIX}: {error.strerror or error}")
    try:
        _remove_own_tmp(plan.tmp)
    except OSError:
        pass                                   # a stale temporary; the next run replaces it
    try:
        fsync_folder(joined(plan.library, plan.folder), strict=True)
    except OSError as error:
        raise Stop("PARTIAL", f"{plan.name}{A3MKV_SUFFIX} is in place but its folder could not be synced "
                              f"({error.strerror or error}); nothing moved, rerun to resume")


def _move_old_files(plan, in_library):
    """Step 2: rename only; the first failure stops the set as PARTIAL."""
    folders = set()
    for done, (entry, parts) in enumerate(in_library):
        destination = joined(plan.alt, parts)
        try:
            make_folders(plan.alt, parts[:-1])
            if os.path.lexists(destination):
                raise OSError(f"{entry['path']} appeared in alt meanwhile")
            os.rename(joined(plan.library, parts), destination)
        except OSError as error:
            raise Stop("PARTIAL", f"not moved: {entry['path']}: {error.strerror or error} "
                                  f"({plan.name}{A3MKV_SUFFIX} is in place, {done} of {len(in_library)} "
                                  f"moved; rerun to resume)")
        folders.add(os.path.dirname(destination))
        folders.add(os.path.dirname(joined(plan.library, parts)))
    for folder in sorted(folders):
        fsync_folder(folder)


def _place(record, library, alt, incoming, dry_run):
    plan = SetPlan(record, library, alt, incoming)
    target = _target_state(plan)
    where = [(entry, parts, _where(plan, entry, parts)) for entry, parts in plan.moves]
    in_library = [(entry, parts) for entry, parts, place in where if place == "library"]
    in_alt = [(entry, parts) for entry, parts, place in where if place == "alt"]
    if target == "same" and not in_library:
        for entry, parts in in_alt:
            if os.lstat(joined(alt, parts)).st_size != entry["size"]:
                raise refused(f"in alt but not the recorded file: {entry['path']}")
        return "SKIPPED", "in place, old files in alt"
    if target == "absent" and in_alt:
        raise refused(f"files are in alt but {plan.name}{A3MKV_SUFFIX} is not in the library: "
                      f"{in_alt[0][0]['path']}")
    _verify(plan, target, in_library, in_alt)
    placing = target == "absent"
    if dry_run:
        first = f"would place {plan.name}{A3MKV_SUFFIX} and move" if placing else "would move the remaining"
        return "WOULD-PLACE", f"{first} {len(in_library)} files to alt"
    if placing:
        _place_a3mkv(plan)
    _move_old_files(plan, in_library)
    first = f"placed {plan.name}{A3MKV_SUFFIX}" if placing else f"{plan.name}{A3MKV_SUFFIX} was in place"
    return "OK", f"{first}, moved {len(in_library)} files to alt"


def place_set(record, library, alt, incoming, dry_run):
    """One ledger record into the library. Never raises for a set's own fault."""
    key = set_key(record)
    problem = record_problem(record)
    if problem:
        return Result("FAILED", key, f"unusable ledger record: {problem}")
    bad = unencodable(record)
    if bad is not None:
        return Result("FAILED", key, f"unusable ledger record: not a file name: {bad}")
    roots = [os.path.realpath(os.fspath(root)) for root in (library, alt, incoming)]
    try:
        status, detail = _place(record, *roots, dry_run)
    except Stop as stop:
        return Result(stop.status, key, stop.detail)
    except OSError as error:
        return Result("FAILED", key, f"{error.strerror or error}: {error.filename or ''}")
    except ValueError as error:
        return Result("FAILED", key, f"unusable ledger record: {error}")
    return Result(status, key, detail)


# --- the command line -------------------------------------------------------

def _root_refusal(library, alt, incoming, ledger):
    if not os.path.isdir(library):
        return f"the library is not a folder: {library}"
    if not os.path.isdir(incoming):
        return f"incoming is not a folder: {incoming}"
    if os.path.lexists(alt) and not os.path.isdir(alt):
        return f"alt is not a folder: {alt}"
    if not os.path.isfile(ledger):
        return f"the ledger is not a file: {ledger}"
    named = {"the library": library, "alt": alt, "incoming": incoming}
    for first, first_path in named.items():
        for second, second_path in named.items():
            if first != second and (first_path == second_path or first_path.startswith(second_path + os.sep)):
                return f"{first} is inside {second}"
    return None


def _only(value):
    """`--only` as the folder records carry (as convert_library normalises it);
    ValueError for an absolute path or `..`."""
    if value is None:
        return None
    relative = PurePosixPath(value)
    if relative.is_absolute() or ".." in relative.parts:
        raise ValueError(f"--only takes a folder relative to the library: {value}")
    posix = relative.as_posix()
    return "" if posix == "." else posix


def main(argv):
    parser = argparse.ArgumentParser(prog="convert_place.py", description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--library", required=True, help="the live stem library")
    parser.add_argument("--alt", required=True, help="where the old files go (same file system)")
    parser.add_argument("--incoming", required=True, help="the build's OUT folder, copied here")
    parser.add_argument("--ledger", required=True, help="the build's convert-ledger.jsonl")
    parser.add_argument("--only", help="one folder, exactly; . for the top level")
    parser.add_argument("--dry-run", action="store_true", help="check everything, write nothing")
    args = parser.parse_args(argv)
    library, alt, incoming, ledger = (os.path.realpath(os.path.expanduser(path))
                                      for path in (args.library, args.alt, args.incoming, args.ledger))
    refusal = _root_refusal(library, alt, incoming, ledger)
    try:
        only = _only(args.only)
    except ValueError as error:
        refusal = refusal or str(error)
    if refusal:
        print("convert_place: " + shown(refusal), file=sys.stderr)
        return 2
    records = [record for record in read_ledger(ledger) if only is None or record["folder"] == only]
    if only is not None and not records:
        print("convert_place: " + shown(f"no ledger record in folder {only or '.'}"), file=sys.stderr)
        return 2
    os.nice(19)
    counts = dict.fromkeys(("OK", "SKIPPED", "WOULD-PLACE", "FAILED", "PARTIAL"), 0)
    for record in records:
        result = place_set(record, library, alt, incoming, args.dry_run)
        counts[result.status] += 1
        print(result_line(result), flush=True)
    print(f"sets {sum(counts.values())}: ok {counts['OK']}, skipped {counts['SKIPPED']}, "
          f"would place {counts['WOULD-PLACE']}, failed {counts['FAILED']}, partial {counts['PARTIAL']}")
    return 2 if counts["FAILED"] or counts["PARTIAL"] else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
