#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
"""A stand-in for the `a3t` CLI in the converter's tests.

Every call appends one JSON line to $FAKE_A3T_LOG: its argv and, for
`build`, the --meta file's document. `build` writes FIXED to --out;
`verify` passes when the file holds FIXED; `info` prints a document with
$FAKE_A3T_UUID and the status lines. The env makes a call fail when its
value occurs in the --out (build) or FILE (verify) path:
FAKE_A3T_BUILD_FAIL writes half a file and exits 2, FAKE_A3T_BUILD_KILL
writes half a file and dies of SIGKILL, FAKE_A3T_BUILD_SLEEP writes half a
file and sleeps a minute, FAKE_A3T_VERIFY_FAIL exits 2."""

import json
import os
import signal
import sys
import time

FIXED = b"fake a3mkv\n"
DEFAULT_UUID = "00000000-0000-4000-8000-00000000fake"


def _log(entry):
    log = os.environ.get("FAKE_A3T_LOG")
    if log:
        with open(log, "a", encoding="utf-8") as handle:
            handle.write(json.dumps(entry) + "\n")


def _value(argv, flag):
    return argv[argv.index(flag) + 1] if flag in argv else None


def _matches(variable, path):
    needle = os.environ.get(variable)
    return bool(needle) and needle in path


def _build(argv):
    out, meta = _value(argv, "--out"), _value(argv, "--meta")
    document = None
    if meta is not None:
        with open(meta, encoding="utf-8") as handle:
            document = json.load(handle)
    _log({"argv": argv, "meta": document})
    if _matches("FAKE_A3T_BUILD_FAIL", out) or _matches("FAKE_A3T_BUILD_KILL", out):
        with open(out, "wb") as handle:
            handle.write(FIXED[:4])
        if _matches("FAKE_A3T_BUILD_KILL", out):
            os.kill(os.getpid(), signal.SIGKILL)
        sys.stderr.write("a3t: writing the stems\na3t: No space left on device\n")
        return 2
    if _matches("FAKE_A3T_BUILD_SLEEP", out):
        with open(out, "wb") as handle:
            handle.write(FIXED[:4])
        time.sleep(60)
    with open(out, "wb") as handle:
        handle.write(FIXED)
    print(out)
    return 0


def _verify(argv):
    _log({"argv": argv})
    path = argv[1]
    if _matches("FAKE_A3T_VERIFY_FAIL", path):
        sys.stderr.write("a3t: stem 2 is 10 frames short\n")
        return 2
    try:
        with open(path, "rb") as handle:
            good = handle.read() == FIXED
    except OSError:
        good = False
    if not good:
        sys.stderr.write("a3t: not an a3mkv file\n")
        return 2
    return 0


def _info(argv):
    _log({"argv": argv})
    document = {"version": 1, "uuid": os.environ.get("FAKE_A3T_UUID", DEFAULT_UUID), "revision": 1}
    print(json.dumps(document, indent=4))
    print("status: ok\ntracks: 5\nstems: 4\noriginal: yes\nrate: 44100\nframes: 4410\nsidecar: none")
    return 0


def main(argv):
    commands = {"build": _build, "verify": _verify, "info": _info}
    if not argv or argv[0] not in commands:
        sys.stderr.write("a3t: unknown command\n")
        return 1
    return commands[argv[0]](argv)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
