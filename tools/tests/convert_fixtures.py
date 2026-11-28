# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
"""A fake stem library for the converter's tests: tiny FLAC files that are
only a valid STREAMINFO header (no audio frames), WAV files (plain PCM via
`wave`, float and EXTENSIBLE by hand), event files and analysis.xml."""

import json
import struct
import wave
from pathlib import Path
from xml.sax.saxutils import quoteattr

RATE = 44100
FRAMES = 4410          # 0.1 s: lengths are real, files stay small
STEM_LABELS = ("Drums", "Bass", "Other", "Vocals")

WAVE_FORMAT_PCM = 1
WAVE_FORMAT_IEEE_FLOAT = 3
WAVE_FORMAT_EXTENSIBLE = 0xFFFE
GUID_TAIL = b"\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71"


def flac_bytes(rate=RATE, channels=2, bits=16, frames=FRAMES):
    """'fLaC' and one STREAMINFO block (the last), nothing after it."""
    packed = (rate << 44) | ((channels - 1) << 41) | ((bits - 1) << 36) | frames
    info = (struct.pack(">HH", 4096, 4096) + b"\x00" * 6 + packed.to_bytes(8, "big") + b"\x00" * 16)
    return b"fLaC" + bytes([0x80 | 0]) + len(info).to_bytes(3, "big") + info


def write_flac(path, **kwargs):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(flac_bytes(**kwargs))
    return path


def write_pcm_wav(path, rate=RATE, bits=16, channels=2, frames=FRAMES):
    """A plain WAVE_FORMAT_PCM file through the stdlib's writer."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as handle:
        handle.setnchannels(channels)
        handle.setsampwidth(bits // 8)
        handle.setframerate(rate)
        handle.writeframes(b"\x00" * (frames * channels * bits // 8))
    return path


def write_raw_wav(path, tag, rate=RATE, bits=24, channels=2, frames=FRAMES, sub_tag=WAVE_FORMAT_PCM):
    """A WAV `wave` cannot write: float, or WAVE_FORMAT_EXTENSIBLE with
    `sub_tag` as its SubFormat."""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    block = channels * bits // 8
    fmt = struct.pack("<HHIIHH", tag, channels, rate, rate * block, block, bits)
    if tag == WAVE_FORMAT_EXTENSIBLE:
        fmt += struct.pack("<HHI", 22, bits, 3) + struct.pack("<H", sub_tag) + GUID_TAIL
    data = b"\x00" * (frames * block)
    body = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(data)) + data
    path.write_bytes(b"RIFF" + struct.pack("<I", len(body)) + body)
    return path


def shot(stem=1, beat=16.0, origin="hand"):
    return {"stem": stem, "beat": beat, "shape": "orbit", "bars": 4, "reversed": False,
            "seed": "123", "active": True, "origin": origin}


def write_events(path, events, version=1):
    path = Path(path)
    path.write_text(json.dumps({"version": version, "events": events}, indent=1) + "\n", encoding="utf-8")
    return path


def make_set(library, folder, name, slots=(1, 2, 3, 4), labels=True, **flac):
    """FLAC stems `<name> - N - <label>.flac` for each slot N; returns
    {slot: path}."""
    directory = Path(library) / folder
    directory.mkdir(parents=True, exist_ok=True)
    files = {}
    for slot in slots:
        suffix = f"{slot} - {STEM_LABELS[slot - 1]}" if labels else f"{slot}"
        files[slot] = write_flac(directory / f"{name} - {suffix}.flac", **flac)
    return files


def write_analysis(path, entries):
    """entries: [{"key": ..., "bpm": ..., "firstBeat": ..., optional
    "version", "correctedBpm", "correctedFirstBeat"}]."""
    sets = "".join("<SET " + " ".join(f"{name}={quoteattr(str(value))}" for name, value in entry.items()) + "/>"
                   for entry in entries)
    Path(path).write_text(f'<?xml version="1.0" encoding="UTF-8"?>\n<ANALYSIS>{sets}</ANALYSIS>\n',
                          encoding="utf-8")
    return path


def tree_state(root):
    """Every entry under `root` (not following links): relative path, kind,
    size and mtime in ns, sorted."""
    root = Path(root)
    state = []
    for path in sorted(root.rglob("*")):
        info = path.lstat()
        state.append((path.relative_to(root).as_posix(), info.st_mode, info.st_size, info.st_mtime_ns))
    return state
