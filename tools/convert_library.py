# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
"""The library's conversion from loose stem sets to .a3mkv files: the plan.

`plan` reads the library and a copy of StemDeck's analysis.xml and says, per
set, whether it would become `<folder>/<name>.a3mkv` (WOULD-BUILD) or why not
(FAILED). It writes nothing and touches nothing.

A set is found the way StemDeck finds it (prepare_events.find_sets; folders
called `originals` hold no sets). Its original is `<folder>/originals/<name>.wav`
or `.flac`, the name exact, the extension in any case; an original no set claims is
reported (UNMATCHED-ORIGINAL), never guessed. Without an original the file
gets a silent track 0. Stems are slots 1..k without a gap, each FLAC at
44100 Hz or WAV PCM integer 16 or 24 bit (plain or EXTENSIBLE) at 44100 Hz,
mixed freely; the original is such a WAV, or (`.flac`) FLAC at 44100 Hz, the
content matching the extension. The build converts every track to 44100/24,
so nothing is resampled: WAV stems become 24-bit FLAC (16-bit padded,
lossless), and the plan says `stems K (wav→flac N)` and `original yes (flac)`. Anything else
fails with the format named. The grid comes from analysis.xml by the
stems' cache key (a corrected grid first, marked); events go into the file
verbatim and need a grid. The set's `.a3analysis.json` stays out of the file.

Output lines are one per set, then the unmatched originals (absolute paths),
then a count; control characters and line separators in names are escaped so
a line stays one line. A name may hold ": ", so a line cannot be split back
into path and detail: the build step calls plan_library, it never parses this
output. Files that share a prefix StemDeck does not group (five stems, or four
and an extra file) fail rather than becoming loose one-stem sets.

`build` turns each planned set into `<OUT>/<folder>/<name>.a3mkv` with the
a3t CLI and only reads the library. Per set: meta to `.<name>.meta.json`,
`a3t build` to `<name>.a3mkv.partial` (a stale one is removed first), `a3t
verify`, the uuid from `a3t info`, a check that no input changed meanwhile,
then a rename to the final name and one fsynced ledger line. A rerun skips a
set only when its final file is the one the ledger's last OK record names,
built from inputs and meta with the recorded sha256, and verifies now. The
ledger (`convert-ledger.jsonl`) is the contract with convert_place: per OK
set `set`, `folder`, `name`, `status`, `uuid`, `a3mkv` {path relative to OUT,
size, sha256}, `move` [{path relative to the library, size, sha256}: stems,
events, analysis, original], `meta_sha256`; ASCII JSON, one object a line.
Each set is planned again right before its build; a set that changed since
the plan (files, formats, events, grid) fails. Paths are resolved through
links once; nothing is written through a link. A hung a3t is not timed out:
supervise the run (SIGTERM or Ctrl-C ends it and removes the set's own
temporary files).

Caveats: the grid's cache key is the stems' names, sizes and mtimes, so a
copy of the library made without keeping mtimes fails every set with events
("no grid"), which is safe. Names differing only in case give .a3mkv files
that would collide on a FAT or exFAT stick; the plan does not flag that."""

import argparse
import hashlib
import json
import math
import os
import re
import signal
import stat
import struct
import subprocess
import sys
import xml.etree.ElementTree as ElementTree
from collections import Counter, namedtuple
from pathlib import Path

from prepare_events import (AUDIO_EXTENSIONS, EVENTS_SUFFIX, AnalysisCache, analysis_file_for, cache_key,
                            events_file_for, find_sets, is_ni_stem_file, natural_key, numbered_slot,
                            read_events, split_stem_name)

ConvertSet = namedtuple("ConvertSet", "folder name stems labels original events_file analysis_file events grid problem")

TARGET_RATE = 44100
ORIGINAL_DEPTHS = (16, 24)
ORIGINALS = "originals"
A3MKV_SUFFIX = ".a3mkv"
BEATS_PER_BAR = 4

WAVE_FORMAT_PCM = 1
WAVE_FORMAT_IEEE_FLOAT = 3
WAVE_FORMAT_EXTENSIBLE = 0xFFFE
UNKNOWN_SIZE = 0xFFFFFFFF            # RF64's data size, or a recorder that never filled it in
FLAC_HEADER_BYTES = 4 + 4 + 34       # "fLaC", a block header, STREAMINFO


# --- audio formats, from the headers ----------------------------------------

def _flac_format(handle):
    data = handle.read(FLAC_HEADER_BYTES)
    if len(data) < FLAC_HEADER_BYTES or data[:4] != b"fLaC" or data[4] & 0x7F != 0:
        return None
    packed = int.from_bytes(data[18:26], "big")   # rate:20 channels-1:3 bits-1:5 samples:36
    rate = packed >> 44
    if rate == 0:
        return None
    return {"codec": "flac", "encoding": "pcm", "sampleRate": rate, "bitDepth": ((packed >> 36) & 0x1F) + 1,
            "channels": ((packed >> 41) & 0x7) + 1, "frames": packed & ((1 << 36) - 1)}


def _wav_encoding(tag):
    return {WAVE_FORMAT_PCM: "pcm", WAVE_FORMAT_IEEE_FLOAT: "float"}.get(tag, f"format 0x{tag:04x}")


def _wav_fmt(body):
    if len(body) < 16:
        return None
    tag, channels, rate, _, block_align, bits = struct.unpack("<HHIIHH", body[:16])
    if tag == WAVE_FORMAT_EXTENSIBLE:
        if len(body) < 26:
            return None
        tag = struct.unpack("<H", body[24:26])[0]   # the SubFormat GUID's first two bytes
    if block_align == 0 or rate == 0:
        return None
    return {"encoding": _wav_encoding(tag), "sampleRate": rate, "bitDepth": bits, "channels": channels,
            "block_align": block_align}


def _wav_format(handle, file_size):
    head = handle.read(12)
    if len(head) < 12 or head[:4] not in (b"RIFF", b"RF64") or head[8:12] != b"WAVE":
        return None
    fmt = ds64_data_size = None
    at = 12
    while at + 8 <= file_size:
        handle.seek(at)
        header = handle.read(8)
        if len(header) < 8:
            return None
        chunk, size = header[:4], struct.unpack("<I", header[4:8])[0]
        if chunk == b"ds64":
            body = handle.read(min(size, 28))
            ds64_data_size = struct.unpack("<Q", body[8:16])[0] if len(body) >= 16 else None
        elif chunk == b"fmt ":
            fmt = _wav_fmt(handle.read(min(size, 40)))
        elif chunk == b"data":
            if fmt is None:
                return None
            available = file_size - (at + 8)
            if size == UNKNOWN_SIZE:
                size = ds64_data_size if ds64_data_size is not None else available
            frames = min(size, available) // fmt.pop("block_align")
            return dict(codec="wav", **fmt, frames=frames)
        at += 8 + size + (size & 1)
    return None


def audio_format(path):
    """{codec, encoding, sampleRate, bitDepth, channels, frames} from the
    file's header, or None for a file that is unreadable or neither FLAC nor
    WAV/RF64."""
    try:
        if not stat.S_ISREG(os.stat(path).st_mode):
            return None   # a FIFO or a device would block or never end
        with open(path, "rb") as handle:
            result = _flac_format(handle)
            if result is None:
                handle.seek(0)
                result = _wav_format(handle, os.fstat(handle.fileno()).st_size)
            return result
    except OSError:
        return None


def describe(fmt):
    encoding = "PCM" if fmt["encoding"] == "pcm" else fmt["encoding"]
    return f"{fmt['codec'].upper()} {encoding} {fmt['bitDepth']}-bit {fmt['sampleRate']} Hz"


# --- one set ----------------------------------------------------------------

def _folder_of(library, path):
    relative = path.parent.relative_to(library).as_posix()
    return "" if relative == "." else relative


def _numbered(name, file):
    """(N, label) when the file is named `<name> - N - <label>`, else None."""
    match = re.fullmatch(re.escape(name) + r" - (\d+) - (.+)", file.stem, re.DOTALL)
    return (int(match.group(1)), match.group(2)) if match else None


def _label(name, slot, file):
    """`<name> - N - <label>` gives slot N its label; anything else none."""
    numbered = _numbered(name, file)
    return numbered[1] if numbered and numbered[0] == slot else ""


def _numbering_problems(name, slotted):
    """A file numbered N in slot S != N: StemDeck groups four files by
    position, so its slot and its name disagree."""
    problems = []
    for slot, file in slotted:
        numbered = _numbered(name, file)
        if numbered and numbered[0] != slot:
            problems.append(f"{file.name} is numbered {numbered[0]} but sits in slot {slot}")
    return problems


def _stem_problems(slotted):
    problems = []
    for slot, file in slotted:
        if file.is_symlink():
            problems.append(f"stem {slot} is a symbolic link ({file.name})")
            continue
        fmt = audio_format(file)
        if fmt is None:
            problems.append(f"stem {slot} is not FLAC or WAV, or unreadable ({file.name})")
        elif fmt["codec"] == "flac" and not _convertible_flac(fmt):
            problems.append(f"stem {slot} is {describe(fmt)}, needs {TARGET_RATE} Hz")
        elif fmt["codec"] == "wav" and not _convertible_wav(fmt):
            problems.append(f"stem {slot} is {describe(fmt)}, needs FLAC {TARGET_RATE} Hz or {WAV_RULE}")
    return problems


WAV_RULE = f"WAV PCM 16 or 24-bit {TARGET_RATE} Hz"


FLAC_RULE = f"FLAC {TARGET_RATE} Hz"
ORIGINAL_RULE = f"{WAV_RULE} or {FLAC_RULE}"


def _convertible_flac(fmt):
    """FLAC at 44100 Hz, any depth the header holds: the build re-encodes it
    as 24-bit FLAC without resampling."""
    return fmt["codec"] == "flac" and fmt["sampleRate"] == TARGET_RATE


def _convertible_wav(fmt):
    """WAV that `--convert 44100/24` turns into 24-bit FLAC without
    resampling or losing bits: PCM integer 16 or 24 bit at 44100 Hz."""
    return fmt["codec"] == "wav" and fmt["encoding"] == "pcm" and fmt["bitDepth"] in ORIGINAL_DEPTHS \
        and fmt["sampleRate"] == TARGET_RATE


def _original_problem(original):
    if original.is_symlink():
        return f"the original is a symbolic link ({original.name})"
    try:
        regular = stat.S_ISREG(original.lstat().st_mode)
    except OSError:
        regular = False
    if not regular:
        return f"the original is not a regular file ({original.name})"
    rule = ORIGINAL_RULES.get(original.suffix.lower())
    if rule is None:
        return f"the original is {original.name}, must be {ORIGINAL_RULE}"
    fmt = audio_format(original)
    if fmt is None:
        return f"the original is unreadable or not audio ({original.name})"
    if not rule(fmt):
        return f"the original is {describe(fmt)}, needs {ORIGINAL_RULE} (by its extension)"
    return None


# The extension decides which format the content must have, so a name never lies about it.
ORIGINAL_RULES = {".wav": _convertible_wav, ".flac": _convertible_flac}


def _length_problem(slotted, original):
    """Every track must be as long as the others; a header that does not
    know its length (FLAC's 0) is left to the build."""
    lengths = [(f"stem {slot}", audio_format(file)) for slot, file in slotted]
    if original is not None:
        lengths.append(("original", audio_format(original)))
    known = [(what, fmt["frames"]) for what, fmt in lengths if fmt is not None and fmt["frames"] > 0]
    if len({frames for _, frames in known}) <= 1:
        return None
    return "track lengths differ: " + ", ".join(f"{what} {frames}" for what, frames in known) + " frames"


def grid_for(cache, files):
    """The set's grid from analysis.xml by the stems' cache key: the
    corrected one if it is valid, else the analysed one (as StemDeck's
    AnalysisCache::find); None without an entry or a valid tempo."""
    try:
        element = cache.by_key.get(cache_key(files))
    except OSError:
        return None
    if element is None:
        return None
    try:
        version = int(element.get("version", "1"))
    except ValueError:
        version = 1
    for corrected, (bpm_name, beat_name) in ((True, ("correctedBpm", "correctedFirstBeat")),
                                             (False, ("bpm", "firstBeat"))):
        try:
            bpm, first_beat = float(element.get(bpm_name)), float(element.get(beat_name))
        except (TypeError, ValueError):
            continue
        if bpm > 0 and math.isfinite(bpm) and math.isfinite(first_beat):
            return {"firstBeat": first_beat, "bpm": bpm, "beatsPerBar": BEATS_PER_BAR,
                    "gridVersion": version, "corrected": corrected}
    return None


def _taken_problems(directory, name, own_events_file):
    taken = []
    for candidate in (directory / (name + A3MKV_SUFFIX), directory / (name + EVENTS_SUFFIX)):
        if os.path.lexists(candidate) and candidate != own_events_file:
            taken.append(f"{candidate.name} is taken")
    return taken


def _slots(stem_set):
    """[(slot number from 1, file)] and the gap problems."""
    if is_ni_stem_file(stem_set.first_file.name):
        return [(1, stem_set.first_file)], ["NI stem file (.stem.mp4), not converted"]
    last = max(index for index, file in enumerate(stem_set.files) if file is not None)
    problems = [f"stem {index + 1} missing" for index in range(last) if stem_set.files[index] is None]
    slotted = [(index + 1, file) for index, file in enumerate(stem_set.files) if file is not None]
    return slotted, problems


def _events_of(events_file):
    """(status, events) without opening anything but a regular file."""
    if os.path.lexists(events_file) and not stat.S_ISREG(events_file.lstat().st_mode):
        return "not a regular file", []
    return read_events(events_file)


def _convert_set(library, stem_set, cache, original_candidates, duplicate, ungrouped):
    first = stem_set.first_file
    folder = _folder_of(library, first)
    slotted, problems = _slots(stem_set)
    if ungrouped:
        problems.append(ungrouped)
    problems += _numbering_problems(stem_set.name, slotted)
    problems += _stem_problems(slotted)

    original = None
    if len(original_candidates) > 1:
        problems.append("two originals match: " + ", ".join(sorted(p.name for p in original_candidates)))
    elif original_candidates:
        original = original_candidates[0]
        original_problem = _original_problem(original)
        if original_problem:
            problems.append(original_problem)

    events_file = events_file_for(first)
    status, events = _events_of(events_file)
    if status not in ("ok", "missing"):
        problems.append(f"{status} events file ({events_file.name})")
    grid = grid_for(cache, stem_set.files)
    if events and grid is None:
        problems.append("events but no grid (not analysed in StemDeck, or the stems changed since)")
    problems += _taken_problems(first.parent, stem_set.name, events_file)
    if duplicate:
        problems.append(f"two sets named {stem_set.name} in this folder")
    if not problems:
        length_problem = _length_problem(slotted, original)
        if length_problem:
            problems.append(length_problem)

    return ConvertSet(folder=folder, name=stem_set.name, stems=[file for _, file in slotted],
                      labels=[_label(stem_set.name, slot, file) for slot, file in slotted],
                      original=original, events_file=_present(events_file),
                      analysis_file=_present(analysis_file_for(first)),
                      events=events, grid=grid, problem="; ".join(problems) or None)


def _present(path):
    """The path when something is there (a link or a FIFO too), else None."""
    return path if os.path.lexists(path) else None


# --- the library ------------------------------------------------------------

def _order(convert_set):
    return natural_key(convert_set.folder), convert_set.folder, natural_key(convert_set.name), convert_set.name


def _only_folder(library, only):
    """`only` as the relative folder sets carry; ValueError when it names no
    folder inside the library (absolute, `..`, missing, or through a link)."""
    relative = Path(only)
    if relative.is_absolute() or ".." in relative.parts:
        raise ValueError(f"--only takes a folder relative to the library: {only}")
    for depth in range(1, len(relative.parts) + 1):
        if (library / Path(*relative.parts[:depth])).is_symlink():
            raise ValueError(f"--only reaches through a symbolic link: {only}")
    if not (library / relative).is_dir():
        raise ValueError(f"no such folder in the library: {only}")
    posix = relative.as_posix()
    return "" if posix == "." else posix


def _originals(library):
    """{owning folder: [original files]}, every audio file under a folder
    called `originals` (links to folders not followed)."""
    found = {}
    for directory, _, names in os.walk(library):
        parts = Path(directory).relative_to(library).parts
        if ORIGINALS not in parts:
            continue
        owner = Path(*parts[:parts.index(ORIGINALS)]).as_posix() if parts.index(ORIGINALS) else ""
        for name in names:
            if Path(name).suffix.lower() in AUDIO_EXTENSIONS:
                found.setdefault(owner, []).append(Path(directory) / name)
    return found


def _matching_originals(library, folder, name, originals):
    """Every audio file `<folder>/originals/<name>.<ext>`: a non-WAV one
    claims the set too, and fails it, rather than being reported unmatched."""
    directory = library / folder / ORIGINALS
    return [path for path in originals.get(folder, []) if path.parent == directory and path.stem == name]


UNGROUPED_MIN_FILES = 4   # StemDeck groups exactly four by position; four or more left loose are stems


def _prefixes(library, found):
    """{(folder, prefix): [suffix, ...]} over every file of every set, by
    StemNames' split."""
    suffixes = {}
    for stem_set in found:
        for file in {f for f in stem_set.files if f is not None}:
            split = split_stem_name(file.stem)
            if split is not None:
                suffixes.setdefault((_folder_of(library, file), split[0]), []).append(split[1])
    return suffixes


def _ungrouped_problem(library, stem_set, prefixes):
    """A one-file set whose name splits into a prefix other files in its
    folder share, when that looks like stems StemDeck left loose: four or more
    files (five stems, or four and an extra), or any of them with a stem
    number (`1 - Drums`, numbered_slot). A pair or triple of plain names
    (`Song - Live`, `Song - Studio`) are loose tracks and plan."""
    first = stem_set.first_file
    if is_ni_stem_file(first.name) or sum(1 for f in stem_set.files if f is not None) != 1:
        return None
    split = split_stem_name(first.stem)
    if split is None:
        return None
    suffixes = prefixes.get((_folder_of(library, first), split[0]), [])
    count = len(suffixes)
    looks_like_stems = count >= UNGROUPED_MIN_FILES or any(numbered_slot(s) is not None for s in suffixes)
    if count < 2 or not looks_like_stems:
        return None
    return f"one of {count} files named '{split[0]} - ...'; StemDeck does not group them"


def plan_library(library, analysis_xml, only=None):
    """(sets in natural order, unmatched originals in natural order); `only`
    limits both to one folder (relative to the library). Reads only."""
    library = Path(library)
    folder = None if only is None else _only_folder(library, only)
    cache = AnalysisCache(analysis_xml)
    found = [s for s in find_sets(library) if folder is None or _folder_of(library, s.first_file) == folder]
    names = Counter((_folder_of(library, s.first_file), s.name) for s in found)
    originals = _originals(library)
    prefixes = _prefixes(library, found)

    sets, matched = [], set()
    for stem_set in found:
        set_folder = _folder_of(library, stem_set.first_file)
        candidates = _matching_originals(library, set_folder, stem_set.name, originals)
        matched.update(candidates)
        sets.append(_convert_set(library, stem_set, cache, candidates, names[(set_folder, stem_set.name)] > 1,
                                 _ungrouped_problem(library, stem_set, prefixes)))

    unmatched = [path for owner, paths in originals.items() if folder is None or owner == folder
                 for path in paths if path not in matched]
    unmatched.sort(key=lambda p: (natural_key(p.relative_to(library).as_posix()), p.as_posix()))
    return sorted(sets, key=_order), unmatched


def meta_document(convert_set):
    """The `--meta` for `a3t build`: the set's name as the title, the stem
    labels, the grid when there is one, the events verbatim."""
    document = {"track": {"title": convert_set.name},
                "stems": [{"label": label} for label in convert_set.labels]}
    if convert_set.grid is not None:
        document["analysis"] = {"bpm": convert_set.grid["bpm"], "grid": dict(convert_set.grid)}
    document["events"] = convert_set.events
    return document


def _qualifies_for_probe(convert_set):
    return (convert_set.problem is None and convert_set.original is not None
            and len(convert_set.events) > 0 and convert_set.grid is not None)


def _odd_name(name):
    return any(not (character.isalnum() or character in " -") for character in name)


def probe_choice(sets):
    """The first set (natural order) that would build with an original, an
    event and a grid, preferring one whose name has a character other than
    letters, digits, space and `-`; None when no set qualifies."""
    qualifying = sorted((s for s in sets if _qualifies_for_probe(s)), key=_order)
    return next((s for s in qualifying if _odd_name(s.name)), qualifying[0] if qualifying else None)


# --- build ------------------------------------------------------------------

Result = namedtuple("Result", "status set detail")

CONVERT = f"{TARGET_RATE}/24"
PARTIAL_SUFFIX = ".partial"
HASH_CHUNK = 1 << 20
LEDGER_OK = "OK"


def set_key(convert_set):
    """The set's relative path, unescaped: the ledger's `set` and Result.set."""
    return f"{convert_set.folder}/{convert_set.name}" if convert_set.folder else convert_set.name


def build_command(a3t, convert_set, meta, out):
    """`a3t build` for the set, every path absolute: `--original O` or
    `--no-original`, `--stem1..k`, then `--convert --meta --out`."""
    command = [str(a3t), "build"]
    if convert_set.original is not None:
        command += ["--original", os.path.abspath(convert_set.original)]
    else:
        command.append("--no-original")
    for slot, stem in enumerate(convert_set.stems, start=1):
        command += [f"--stem{slot}", os.path.abspath(stem)]
    return command + ["--convert", CONVERT, "--meta", os.path.abspath(meta), "--out", os.path.abspath(out)]


def run_a3t(argv):
    """(exit code, stdout, the last non-empty stderr line); argv as a list,
    never through a shell."""
    done = subprocess.run(argv, stdin=subprocess.DEVNULL, capture_output=True)
    stderr = [line for line in done.stderr.decode("utf-8", "replace").splitlines() if line.strip()]
    return done.returncode, done.stdout.decode("utf-8", "replace"), stderr[-1] if stderr else ""


def _a3t_failure(what, code, last_line):
    if code < 0:
        return f"a3t {what} killed by signal {-code}" + (f": {last_line}" if last_line else "")
    return last_line or f"a3t {what} exited {code}"


def uuid_from_info(stdout):
    """The `uuid` of the document `a3t info` prints before its `status:` line;
    None when there is none."""
    lines = stdout.splitlines()
    status = next((i for i, line in enumerate(lines) if line.startswith("status: ")), None)
    if status is None:
        return None
    try:
        document = json.loads("\n".join(lines[:status]))
    except ValueError:
        return None
    uuid = document.get("uuid") if isinstance(document, dict) else None
    return uuid if isinstance(uuid, str) and uuid else None


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        while chunk := handle.read(HASH_CHUNK):
            digest.update(chunk)
    return digest.hexdigest()


def _move_paths(convert_set):
    """The library files the set replaces, in the ledger's order: stems,
    events, analysis (each if present), the original."""
    paths = list(convert_set.stems)
    paths += [p for p in (convert_set.events_file, convert_set.analysis_file) if p is not None]
    if convert_set.original is not None:
        paths.append(convert_set.original)
    return paths


def _snapshot(paths):
    """{path: (size, mtime_ns)}; ValueError for anything not a regular file."""
    snapshot = {}
    for path in paths:
        info = os.lstat(path)
        if not stat.S_ISREG(info.st_mode):
            raise ValueError(f"not a regular file: {Path(path).name}")
        snapshot[path] = (info.st_size, info.st_mtime_ns)
    return snapshot


def _entries(library, paths, snapshot, known):
    """The ledger's `move` list; `known` holds hashes taken earlier."""
    return [{"path": Path(p).relative_to(library).as_posix(), "size": snapshot[p][0],
             "sha256": known[p] if p in known else sha256_file(p)} for p in paths]


def _small_hashes(convert_set):
    """sha256 of the events and analysis files, taken before the set is
    planned again, so a change after that read shows in the re-hash."""
    return {p: sha256_file(p) for p in (convert_set.events_file, convert_set.analysis_file) if p is not None}


PLAN_FIELDS = ("stems", "labels", "original", "events_file", "analysis_file", "events", "grid")


def change_since_plan(convert_set, library, analysis_xml):
    """What differs when the set's folder is planned again now, else None:
    the build must use exactly what the plan saw (its meta comes from it)."""
    try:
        sets, _ = plan_library(library, analysis_xml, convert_set.folder)
    except ValueError:
        return "the folder is gone"
    now = [s for s in sets if s.name == convert_set.name]
    if len(now) != 1:
        return "the set is gone" if not now else "the set is not unique"
    if now[0].problem is not None:
        return now[0].problem
    differing = [field for field in PLAN_FIELDS if getattr(now[0], field) != getattr(convert_set, field)]
    return ", ".join(field.replace("_", " ") for field in differing) or None


def _changed(snapshot, small):
    for path, before in snapshot.items():
        try:
            info = os.lstat(path)
        except OSError:
            return path
        if (info.st_size, info.st_mtime_ns) != before:
            return path
    return next((path for path, digest in small.items() if sha256_file(path) != digest), None)


def _file_entry(path, relative):
    return {"path": relative, "size": os.stat(path).st_size, "sha256": sha256_file(path)}


class Ledger:
    """`convert-ledger.jsonl`: one JSON object per line, appended with an
    fsync per set. Read once; the last OK record per (folder, name) counts.
    A line that is not a JSON object (a truncated last line after a crash)
    is ignored with a note on stderr."""

    def __init__(self, path):
        self.path = Path(os.path.abspath(path))
        self._last_ok = {}
        self._read()

    def _read(self):
        try:
            raw = self.path.read_bytes()
        except FileNotFoundError:
            return
        for number, line in enumerate(raw.split(b"\n"), start=1):
            if not line.strip():
                continue
            try:
                record = json.loads(line.decode("utf-8"))
            except ValueError:
                print(f"note: ledger line {number} is not a JSON record, ignored", file=sys.stderr)
                continue
            if isinstance(record, dict) and record.get("status") == LEDGER_OK \
                    and isinstance(record.get("folder"), str) and isinstance(record.get("name"), str):
                self._last_ok[(record["folder"], record["name"])] = record

    def last_ok(self, convert_set):
        return self._last_ok.get((convert_set.folder, convert_set.name))

    def append(self, record):
        line = json.dumps(record, ensure_ascii=True).encode("ascii") + b"\n"
        self.path.parent.mkdir(parents=True, exist_ok=True)
        created = not os.path.lexists(self.path)
        descriptor = os.open(self.path, os.O_RDWR | os.O_APPEND | os.O_CREAT, 0o644)
        try:
            size = os.fstat(descriptor).st_size
            if size and os.pread(descriptor, 1, size - 1) != b"\n":
                line = b"\n" + line          # never glue a record onto a torn line
            os.write(descriptor, line)
            os.fsync(descriptor)
        finally:
            os.close(descriptor)
        if created:
            _fsync_path(self.path.parent)
        self._last_ok[(record["folder"], record["name"])] = record


def _verified(a3t, path):
    code, _, last_line = run_a3t([str(a3t), "verify", os.path.abspath(path)])
    return code == 0, _a3t_failure("verify", code, last_line)


def _skippable(convert_set, record, final, inputs, meta_sha256, a3t):
    """The final file is the one the record describes, built from these
    inputs and this meta, and still verifies."""
    if record is None or not os.path.isfile(final) or os.path.islink(final):
        return False
    if record.get("meta_sha256") != meta_sha256 or record.get("move") != inputs:
        return False
    a3mkv = record.get("a3mkv") or {}
    if a3mkv.get("size") != os.stat(final).st_size or a3mkv.get("sha256") != sha256_file(final):
        return False
    return _verified(a3t, final)[0]


def _cheaply_stale(record, library, paths, snapshot):
    """True when names or sizes already differ from the record, so no hashing
    is needed to know the set is not skippable."""
    if record is None:
        return True
    moved = record.get("move") or []
    current = [(Path(p).relative_to(library).as_posix(), snapshot[p][0]) for p in paths]
    return [(m.get("path"), m.get("size")) for m in moved] != current


def _meta_bytes(convert_set):
    return (json.dumps(meta_document(convert_set), ensure_ascii=False, indent=1) + "\n").encode("utf-8")


def _remove_own(path):
    """Removes one of the build's own temporary files in the output folder."""
    if os.path.lexists(path):
        os.unlink(path)


def _fsync_path(path):
    descriptor = os.open(path, os.O_RDONLY)
    try:
        os.fsync(descriptor)
    finally:
        os.close(descriptor)


def _write_new(path, data):
    """Creates `path` with `data`; never through a link, never over a file."""
    descriptor = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o644)
    try:
        view = memoryview(data)
        while view:
            view = view[os.write(descriptor, view):]
    finally:
        os.close(descriptor)


def _output_folder(out_root, folder, library):
    """OUT/<folder>, made one folder at a time; refuses a symbolic link on the
    way and anything that really lies in the library or outside OUT."""
    real_library = os.path.realpath(library)
    if _inside(out_root, real_library) or _inside(real_library, out_root):
        raise ValueError("the output folder and the library contain each other")
    os.makedirs(out_root, exist_ok=True)
    out_dir = out_root
    for part in Path(folder).parts:
        out_dir = out_dir / part
        if os.path.islink(out_dir):
            raise ValueError(f"symbolic link in the output folder: {out_dir}")
        if not os.path.isdir(out_dir):
            os.mkdir(out_dir)
    real = os.path.realpath(out_dir)
    if not _inside(real, out_root) or _inside(real, real_library):
        raise ValueError(f"the output folder leads out of OUT or into the library: {out_dir}")
    return out_dir


def _build_and_record(convert_set, library, out_root, a3t, ledger, inputs, snapshot, small, meta):
    """meta, `a3t build` to the .partial, verify, uuid, rename, ledger.
    Returns None on success, else the reason."""
    out_dir = _output_folder(out_root, convert_set.folder, library)
    final = out_dir / (convert_set.name + A3MKV_SUFFIX)
    partial = out_dir / (convert_set.name + A3MKV_SUFFIX + PARTIAL_SUFFIX)
    meta_path = out_dir / f".{convert_set.name}.meta.json"
    _remove_own(partial)                       # a crashed run's .partial is never trusted
    _remove_own(meta_path)
    try:
        _write_new(meta_path, meta)
        code, _, last_line = run_a3t(build_command(a3t, convert_set, meta_path, partial))
        if code != 0:
            return _a3t_failure("build", code, last_line)
        if os.path.islink(partial) or not os.path.isfile(partial):
            return "a3t build wrote no file"
        ok, why = _verified(a3t, partial)
        if not ok:
            return why
        code, stdout, last_line = run_a3t([str(a3t), "info", str(partial)])
        uuid = uuid_from_info(stdout) if code == 0 else None
        if uuid is None:
            return _a3t_failure("info", code, last_line) if code != 0 else "a3t info printed no uuid"
        changed = _changed(snapshot, small)
        if changed is not None:
            return f"{Path(changed).name} changed during the build"
        _fsync_path(partial)
        a3mkv = _file_entry(partial, (Path(convert_set.folder) / final.name).as_posix())
        os.replace(partial, final)
        _fsync_path(out_dir)
        ledger.append({"set": set_key(convert_set), "folder": convert_set.folder, "name": convert_set.name,
                       "status": LEDGER_OK, "uuid": uuid, "a3mkv": a3mkv, "move": inputs,
                       "meta_sha256": hashlib.sha256(meta).hexdigest()})
        return None
    finally:
        _remove_own(meta_path)
        _remove_own(partial)


def build_set(convert_set, library, out_root, a3t, ledger, dry_run, analysis_xml):
    """One set to `<out_root>/<folder>/<name>.a3mkv`. Reads the library,
    writes only under out_root and the ledger; the final file appears only by
    renaming a verified .partial. `library` and `analysis_xml` are the ones
    the set was planned with: the set is planned again first, and anything
    that differs fails it."""
    key = set_key(convert_set)
    if convert_set.problem is not None:
        return Result("FAILED", key, convert_set.problem)
    out_root = Path(os.path.realpath(out_root))
    final = out_root / convert_set.folder / (convert_set.name + A3MKV_SUFFIX)
    try:
        meta = _meta_bytes(convert_set)
    except UnicodeEncodeError:
        return Result("FAILED", key, "the name is not valid UTF-8")
    paths = _move_paths(convert_set)
    try:
        snapshot = _snapshot(paths)
        small = _small_hashes(convert_set)
    except (OSError, ValueError) as error:
        change = change_since_plan(convert_set, library, analysis_xml)
        return Result("FAILED", key, f"changed since the plan: {change}" if change else str(error))
    try:
        change = change_since_plan(convert_set, library, analysis_xml)
        if change is not None:
            return Result("FAILED", key, f"changed since the plan: {change}")
        record = ledger.last_ok(convert_set)
        inputs = None
        if os.path.isfile(final) and not _cheaply_stale(record, library, paths, snapshot):
            inputs = _entries(library, paths, snapshot, small)
            if _skippable(convert_set, record, final, inputs, hashlib.sha256(meta).hexdigest(), a3t):
                return Result("SKIPPED", key, "verified, inputs unchanged")
        if dry_run:
            return Result("WOULD-BUILD", key, _facts(convert_set))
        if inputs is None:
            inputs = _entries(library, paths, snapshot, small)
        failure = _build_and_record(convert_set, library, out_root, a3t, ledger, inputs, snapshot, small, meta)
    except (OSError, ValueError) as error:
        return Result("FAILED", key, str(error))
    if failure is not None:
        return Result("FAILED", key, failure)
    return Result("OK", key, f"{(Path(convert_set.folder) / final.name).as_posix()}, "
                             f"{final.stat().st_size} bytes, uuid {ledger.last_ok(convert_set)['uuid']}")


def result_line(result):
    return f"{result.status} {shown(result.set)}: {shown(result.detail)}"


# --- the command line -------------------------------------------------------

ESCAPES = {"\n": "\\n", "\r": "\\r", "\t": "\\t", "\\": "\\\\"}


def shown(text):
    """`text` on one line: backslash, control characters and undecodable
    bytes escaped, everything else as it is."""
    out = []
    for character in str(text):
        code = ord(character)
        if character in ESCAPES:
            out.append(ESCAPES[character])
        elif code < 0x20 or 0x7F <= code <= 0x9F:
            out.append(f"\\x{code:02x}")
        elif code in (0x2028, 0x2029):            # str.splitlines() breaks there too
            out.append(f"\\u{code:04x}")
        elif 0xDC80 <= code <= 0xDCFF:            # a byte the file system name could not decode
            out.append(f"\\x{code - 0xDC00:02x}")
        else:
            out.append(character)
    return "".join(out)


def set_path(convert_set):
    return shown(f"{convert_set.folder}/{convert_set.name}" if convert_set.folder else convert_set.name)


def _facts(convert_set):
    grid = "no" if convert_set.grid is None else "yes (corrected)" if convert_set.grid["corrected"] else "yes"
    wav = sum(1 for stem in convert_set.stems if (audio_format(stem) or {}).get("codec") == "wav")
    stems = f"{len(convert_set.stems)} (wav→flac {wav})" if wav else f"{len(convert_set.stems)}"
    original = "no" if convert_set.original is None else \
        "yes (flac)" if convert_set.original.suffix.lower() == ".flac" else "yes"
    return (f"original {original}, stems {stems}, "
            f"events {len(convert_set.events)}, grid {grid}")


def plan_line(convert_set):
    if convert_set.problem is None:
        return f"WOULD-BUILD {set_path(convert_set)}: {_facts(convert_set)}"
    return f"FAILED {set_path(convert_set)}: {shown(convert_set.problem)}; {_facts(convert_set)}"


def _readable_xml(path):
    try:
        ElementTree.parse(path)
    except (OSError, ElementTree.ParseError):
        return False
    return True


def _plan(args):
    if not args.library.is_dir():
        print(f"not a folder: {shown(args.library)}", file=sys.stderr)
        return 2
    if not _readable_xml(args.analysis_xml):
        print(f"not a readable analysis.xml: {shown(args.analysis_xml)}", file=sys.stderr)
        return 2
    try:
        sets, unmatched = plan_library(args.library, args.analysis_xml, args.only)
    except ValueError as error:
        print(shown(error), file=sys.stderr)
        return 2
    for convert_set in sets:
        print(plan_line(convert_set))
    for path in unmatched:
        print(f"UNMATCHED-ORIGINAL {shown(path)}")
    building = sum(1 for s in sets if s.problem is None)
    print(f"sets {len(sets)}: would build {building}, failed {len(sets) - building}; "
          f"unmatched originals {len(unmatched)}")
    if args.probe:
        probe = probe_choice(sets)
        print(f"PROBE {set_path(probe) if probe else 'none'}")
    return 0


def _inside(path, folder):
    path, folder = Path(os.path.realpath(path)), Path(os.path.realpath(folder))
    return path == folder or folder in path.parents


def _resolved(args):
    """library, out, ledger, a3t and analysis.xml through every link, once:
    the checks and the writes use exactly these paths."""
    for name in ("library", "out", "ledger", "a3t", "analysis_xml"):
        setattr(args, name, Path(os.path.realpath(getattr(args, name))))
    return args


def _build_refusal(args):
    """Why the build must not start, checked before anything is written."""
    if not os.path.isfile(args.a3t) or not os.access(args.a3t, os.X_OK):
        return f"the a3t CLI is not an executable file: {shown(args.a3t)}"
    if not args.library.is_dir():
        return f"not a folder: {shown(args.library)}"
    if not _readable_xml(args.analysis_xml):
        return f"not a readable analysis.xml: {shown(args.analysis_xml)}"
    if _inside(args.out, args.library) or _inside(args.library, args.out):
        return f"--out and the library must not contain each other: {shown(args.out)}"
    if _inside(args.ledger, args.library):
        return f"the ledger must not be inside the library: {shown(args.ledger)}"
    if args.set is not None and args.only is None:
        return "--set needs --only FOLDER"
    return None


def _chosen_sets(args):
    sets, _ = plan_library(args.library, args.analysis_xml, args.only)
    if args.set is None:
        return sets
    chosen = [s for s in sets if s.name == args.set]
    if len(chosen) != 1:
        raise ValueError(f"--set {args.set} matches {len(chosen)} sets in {args.only}, needs exactly one")
    return chosen


def _interrupt(signum, frame):
    raise KeyboardInterrupt


def _build_all(args, sets):
    ledger = Ledger(args.ledger)
    counts = Counter()
    for convert_set in sets:
        result = build_set(convert_set, args.library, args.out, args.a3t, ledger, args.dry_run, args.analysis_xml)
        counts[result.status] += 1
        print(result_line(result), flush=True)
    print(f"sets {len(sets)}: ok {counts['OK']}, skipped {counts['SKIPPED']}, "
          f"would build {counts['WOULD-BUILD']}, failed {counts['FAILED']}")
    return 2 if counts["FAILED"] else 0


def _build(args):
    args = _resolved(args)
    refusal = _build_refusal(args)
    if refusal is not None:
        print(refusal, file=sys.stderr)
        return 2
    try:
        sets = _chosen_sets(args)
    except ValueError as error:
        print(shown(error), file=sys.stderr)
        return 2
    os.nice(19)
    # SIGTERM unwinds like Ctrl-C, so a running a3t is killed and the set's own temporary files go.
    previous = signal.signal(signal.SIGTERM, _interrupt)
    try:
        return _build_all(args, sets)
    except KeyboardInterrupt:
        print("interrupted; the set in progress was not built", file=sys.stderr)
        return 2
    finally:
        signal.signal(signal.SIGTERM, previous)


def main(argv):
    parser = argparse.ArgumentParser(prog="stemdeck-convert-library",
                                     description="Convert a loose stem library to .a3mkv files.")
    commands = parser.add_subparsers(dest="command", required=True)
    plan = commands.add_parser("plan", help="say what would be built, and why not; reads only",
                               description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    plan.add_argument("--library", type=Path, required=True, help="the stem library (a copy or the real one)")
    plan.add_argument("--analysis-xml", type=Path, required=True, help="a copy of StemDeck's analysis.xml")
    plan.add_argument("--only", metavar="FOLDER", help="only this folder, relative to the library (not below it)")
    plan.add_argument("--probe", action="store_true", help="also name the set to convert first")
    build = commands.add_parser("build", help="build and verify each set's .a3mkv, keep a ledger; "
                                              "the library is only read")
    build.add_argument("--library", type=Path, required=True, help="the stem library (a mirror); never written")
    build.add_argument("--out", type=Path, required=True, help="where <folder>/<name>.a3mkv files go")
    build.add_argument("--analysis-xml", type=Path, required=True, help="a copy of StemDeck's analysis.xml")
    build.add_argument("--a3t", type=Path, required=True, help="the a3t CLI")
    build.add_argument("--ledger", type=Path, required=True, help="convert-ledger.jsonl, appended per set")
    build.add_argument("--only", metavar="FOLDER", help="only this folder, relative to the library (not below it)")
    build.add_argument("--set", metavar="NAME", help="only the set of this exact name (needs --only)")
    build.add_argument("--dry-run", action="store_true", help="say what would be built; write nothing")
    args = parser.parse_args(argv)
    return _plan(args) if args.command == "plan" else _build(args)
