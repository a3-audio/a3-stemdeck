# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
"""The library's conversion from loose stem sets to .a3mkv files: the plan.

`plan` reads the library and a copy of StemDeck's analysis.xml and says, per
set, whether it would become `<folder>/<name>.a3mkv` (WOULD-BUILD) or why not
(FAILED). It writes nothing and touches nothing.

A set is found the way StemDeck finds it (prepare_events.find_sets; folders
called `originals` hold no sets). Its original is `<folder>/originals/<name>.wav`,
the name exact, the extension in any case; an original no set claims is
reported (UNMATCHED-ORIGINAL), never guessed. Without an original the file
gets a silent track 0. Stems are slots 1..k without a gap, FLAC at 44100 Hz;
the original is WAV, PCM integer 16 or 24 bit (plain or EXTENSIBLE) at
44100 Hz: the build converts to 44100/24, so nothing is resampled. Anything
else fails with the format named. The grid comes from analysis.xml by the
stems' cache key (a corrected grid first, marked); events go into the file
verbatim and need a grid. The set's `.a3analysis.json` stays out of the file.

Output lines are one per set, then the unmatched originals (absolute paths),
then a count; control characters and line separators in names are escaped so
a line stays one line. A name may hold ": ", so a line cannot be split back
into path and detail: the build step calls plan_library, it never parses this
output. Files that share a prefix StemDeck does not group (five stems, or four
and an extra file) fail rather than becoming loose one-stem sets.

Caveats: the grid's cache key is the stems' names, sizes and mtimes, so a
copy of the library made without keeping mtimes fails every set with events
("no grid"), which is safe. Names differing only in case give .a3mkv files
that would collide on a FAT or exFAT stick; the plan does not flag that."""

import argparse
import math
import os
import re
import stat
import struct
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
ORIGINAL_SUFFIX = ".wav"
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
            problems.append(f"stem {slot} unreadable or not audio ({file.name})")
        elif fmt["codec"] != "flac":
            problems.append(f"stem {slot} is {describe(fmt)}, not FLAC")
        elif fmt["sampleRate"] != TARGET_RATE:
            problems.append(f"stem {slot} is {describe(fmt)}, needs {TARGET_RATE} Hz")
    return problems


def _original_problem(original):
    if original.is_symlink():
        return f"the original is a symbolic link ({original.name})"
    try:
        regular = stat.S_ISREG(original.lstat().st_mode)
    except OSError:
        regular = False
    if not regular:
        return f"the original is not a regular file ({original.name})"
    if original.suffix.lower() != ORIGINAL_SUFFIX:
        return f"the original is {original.name}, must be WAV PCM 16 or 24-bit {TARGET_RATE} Hz"
    fmt = audio_format(original)
    if fmt is None:
        return f"the original is unreadable or not audio ({original.name})"
    if fmt["codec"] != "wav" or fmt["encoding"] != "pcm" or fmt["bitDepth"] not in ORIGINAL_DEPTHS \
            or fmt["sampleRate"] != TARGET_RATE:
        return f"the original is {describe(fmt)}, needs WAV PCM 16 or 24-bit {TARGET_RATE} Hz"
    return None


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
                      original=original, events_file=events_file, analysis_file=analysis_file_for(first),
                      events=events, grid=grid, problem="; ".join(problems) or None)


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
    return (f"original {'yes' if convert_set.original is not None else 'no'}, stems {len(convert_set.stems)}, "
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
    args = parser.parse_args(argv)
    return _plan(args)
