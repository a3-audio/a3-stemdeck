# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
"""The deck engine is the library a3-deck (S2, 2026-12-06): one deck's player,
key lock, spatial ports and host, which StemDeck and A3 Tunes link. Since
2026-12-06 it is a repository of its own, the submodule third_party/a3-deck; the
in-tree deck/ is gone, and a copy of it must not come back. It carries no UI and
no audio device, so it may include nothing of the app's Source/, and no copy of
an engine file may stay behind in Source/."""

import re
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
DECK = REPO / "third_party/a3-deck"
DECK_URL = "https://github.com/a3-audio/a3-deck.git"
SOURCE = REPO / "Source"

ENGINE = """DeckHost.cpp DeckHost.h DeckSpatialPorts.cpp DeckSpatialPorts.h DecodeGrowing.h
DecodeLimits.h EventRecorder.cpp EventRecorder.h FollowLeader.cpp FollowLeader.h KeyLock.cpp
KeyLock.h KeyLockStretcher.cpp KeyLockStretcher.h Outputs.h StemDeckPlayer.cpp
StemDeckPlayer.h DeckSession.h DeckLevels.h DeckLevels.cpp MasterChoice.cpp MasterChoice.h
AutoDj.cpp AutoDj.h StemHandover.cpp StemHandover.h DeckSet.h DeckPair.cpp DeckPair.h
AutoDjRunner.cpp AutoDjRunner.h CuePlay.cpp CuePlay.h CueLight.cpp CueLight.h TransportDeck.h
PlayerTransport.h BeatBlink.cpp BeatBlink.h""".split()

# The app's, though the engine's closure reached them at first: the session file
# (the engine keeps only DeckSession.h), the OSC words to Core (the engine keeps
# only the level meters, DeckLevels.h) and a one-deck instance's identity.
APP = """Session.cpp Session.h Remote.cpp Remote.h DeckInstance.cpp DeckInstance.h""".split()

INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]([^">]+)[">]', re.M)


def deck_files():
    return [path for path in DECK.rglob("*") if path.suffix in (".h", ".cpp")]


class TheDeckEngineIsALibrary(unittest.TestCase):
    def test_the_engine_is_the_submodule(self):
        gitmodules = (REPO / ".gitmodules").read_text()
        self.assertRegex(gitmodules, r'\[submodule "third_party/a3-deck"\]\s*'
                                     r"path = third_party/a3-deck\s*url = " + re.escape(DECK_URL) + r"\s")

    def test_no_in_tree_copy_of_the_engine(self):
        """Two copies drift apart: the engine is changed in a3-deck and pinned here."""
        self.assertFalse((REPO / "deck").exists())

    def test_no_build_file_names_the_old_folder(self):
        build_files = [REPO / "CMakeLists.txt", *REPO.glob("tests/**/CMakeLists.txt"),
                       *REPO.glob("tools/**/CMakeLists.txt")]
        for path in build_files:
            with self.subTest(file=str(path.relative_to(REPO))):
                self.assertNotRegex(path.read_text(), r"\$\{CMAKE_(CURRENT_)?SOURCE_DIR\}/deck\b|add_subdirectory\(deck\b")

    def test_the_engine_files_are_in_deck(self):
        missing = [name for name in ENGINE if not (DECK / name).is_file()]
        self.assertEqual([], missing)

    def test_none_is_left_in_source(self):
        left = [name for name in ENGINE if (SOURCE / name).exists()]
        self.assertEqual([], left)

    def test_the_app_parts_stay_in_source(self):
        self.assertEqual([], [name for name in APP if not (SOURCE / name).is_file()])
        self.assertEqual([], [name for name in APP if (DECK / name).exists()])

    def test_no_deck_file_includes_an_app_header(self):
        """An app header in the engine would pull the app into every program that
        links the engine; JuceHeader.h is the app's generated one, with JUCE's GUI."""
        app = {path.name for path in SOURCE.iterdir()} | {"JuceHeader.h"}
        for path in deck_files():
            with self.subTest(file=str(path.relative_to(REPO))):
                included = {Path(name).name for name in INCLUDE.findall(path.read_text())}
                self.assertEqual(set(), included & app)

    def test_no_deck_file_includes_juce_gui(self):
        for path in deck_files():
            with self.subTest(file=str(path.relative_to(REPO))):
                gui = [name for name in INCLUDE.findall(path.read_text())
                       if re.match(r"juce_(gui_basics|gui_extra|graphics|opengl|audio_utils|audio_devices)/", name)]
                self.assertEqual([], gui)

    def test_no_build_file_compiles_an_engine_file_from_source(self):
        build_files = [REPO / "CMakeLists.txt", *REPO.glob("tests/**/CMakeLists.txt"),
                       *REPO.glob("tools/**/CMakeLists.txt")]
        for path in build_files:
            text = path.read_text()
            with self.subTest(file=str(path.relative_to(REPO))):
                for name in ENGINE:
                    self.assertNotIn("Source/" + name, text)

    def test_the_app_links_the_library(self):
        text = (REPO / "CMakeLists.txt").read_text()
        self.assertRegex(text, r"set\(STEMDECK_A3_DECK_DIR \$\{CMAKE_CURRENT_SOURCE_DIR\}/third_party/a3-deck\b")
        self.assertRegex(text, r"add_subdirectory\(\$\{STEMDECK_A3_DECK_DIR\} a3-deck\)")
        self.assertRegex(text, r"target_link_libraries\(StemDeck\b[^)]*\ba3-deck\b")


if __name__ == "__main__":
    unittest.main()
