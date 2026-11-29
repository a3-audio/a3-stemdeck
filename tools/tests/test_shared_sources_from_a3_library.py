# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
"""StemDeck takes the code it shares with the Core (gain laws, link planning, IEM
nodes, the deck's spatial engine and its sphere view) from a3-library, the
submodule at third_party/a3-library; it no longer carries a3-core. The forge
builder finds a submodule's repo by its URL's last element, so that element has
to be the library's name."""

import subprocess
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
BUILD_FILES = [REPO / "CMakeLists.txt", *REPO.glob("tests/**/CMakeLists.txt"),
               *REPO.glob("tools/**/CMakeLists.txt")]
# The spatial engine and the sphere view, moved to a3-library's src/a3-spatial on
# 2026-11-29 (with their tests): a copy left here would be compiled beside the
# library's or drift from it. Checked even when the submodule is not initialised.
MOVED_SPATIAL = """DeckSpatial.cpp DeckSpatial.h DecoderGate.h SteadyBed.cpp SteadyBed.h
StemViewer.cpp StemViewer.h""".split()
MOVED_SPATIAL_TESTS = """DeckSpatial.cpp DeckSpatialFixture.h DeckSpatialTiming.cpp SpatialTiming.h
SteadyBed.cpp""".split()


def gitmodules(pattern):
    # --file reads .gitmodules from the tree, so no initialised submodule is needed.
    return subprocess.run(["git", "-C", REPO, "config", "--file", ".gitmodules", "--get-regexp", pattern],
                          capture_output=True, text=True).stdout


class SharedSourcesFromALibrary(unittest.TestCase):
    def test_submodule_is_a3_library(self):
        out = gitmodules(r"^submodule\.third_party/a3-library\.(path|url)$")
        self.assertIn("submodule.third_party/a3-library.path third_party/a3-library", out)
        self.assertIn("submodule.third_party/a3-library.url https://github.com/a3-audio/a3-library.git", out)

    def test_a3_core_is_no_submodule(self):
        self.assertEqual("", gitmodules(r"^submodule\..*a3-core.*$"))

    def test_no_build_file_names_an_old_submodule(self):
        for path in BUILD_FILES:
            text = path.read_text()
            with self.subTest(file=str(path.relative_to(REPO))):
                self.assertNotIn("third_party/a3-engine", text)
                self.assertNotIn("STEMDECK_A3_ENGINE_DIR", text)
                self.assertNotIn("third_party/a3-core", text)

    def test_no_moved_spatial_file_is_left(self):
        left = [name for name in MOVED_SPATIAL if (REPO / "Source" / name).exists()]
        left += ["tests/spatial/" + name for name in MOVED_SPATIAL_TESTS
                 if (REPO / "tests/spatial" / name).exists()]
        left += ["tests/StemViewer.cpp"] if (REPO / "tests/StemViewer.cpp").exists() else []
        self.assertEqual([], left)

    def test_no_build_file_compiles_a_moved_spatial_source(self):
        for path in BUILD_FILES:
            text = path.read_text()
            with self.subTest(file=str(path.relative_to(REPO))):
                for name in MOVED_SPATIAL:
                    self.assertNotIn("Source/" + name, text)


if __name__ == "__main__":
    unittest.main()
