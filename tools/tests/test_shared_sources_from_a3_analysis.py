# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
"""StemDeck takes its analysis (stem sets, tempo, bar phase, sections, waveform
columns, the events file) from a3-analysis, the submodule at
third_party/a3-analysis, which A³ Tunes links too. A copy left in Source/ would
be compiled beside the library's or drift from it, so none may stay."""

import re
import subprocess
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
ANALYSIS_SRC = REPO / "third_party/a3-analysis/src"
BUILD_FILES = [REPO / "CMakeLists.txt", *REPO.glob("tests/**/CMakeLists.txt"),
               *REPO.glob("tools/**/CMakeLists.txt")]
# What moved on 2026-11-28 (a3-analysis imported them from a3-stemdeck 865896c):
# checked even when the submodule is not initialised. SpatialLaw and Buses.h moved
# on to a3-library on 2026-11-29; they stay listed, as none may come back to Source/.
MOVED = """A3mkvInfo.cpp A3mkvInfo.h A3mkvStemReader.cpp A3mkvStemReader.h A3tAdapter.cpp
A3tAdapter.h AnalysisSteps.h BarPhase.cpp BarPhase.h Buses.h CachedGrid.cpp CachedGrid.h
EventScheduler.cpp EventScheduler.h FileLock.cpp FileLock.h GridAction.h GridEdit.cpp GridEdit.h
LibraryGrids.cpp LibraryGrids.h LibraryPath.cpp LibraryPath.h MotionLite.cpp MotionLite.h
NiStemInfo.cpp NiStemInfo.h NiStemReader.cpp NiStemReader.h NiStems.cpp NiStems.h
PositionEvents.h SectionAnalysis.cpp SectionAnalysis.h Sections.cpp Sections.h SpatialLaw.cpp
SpatialLaw.h StemEvents.cpp StemEvents.h StemEventsFile.cpp StemEventsFile.h StemNames.cpp
StemNames.h StemReader.cpp StemReader.h StemSet.cpp StemSet.h TempoAnalysis.cpp TempoAnalysis.h
TrackEvents.cpp TrackEvents.h WaveformColumns.h WaveformScale.h""".split()


def gitmodules(pattern):
    # --file reads .gitmodules from the tree, so no initialised submodule is needed.
    return subprocess.run(["git", "-C", REPO, "config", "--file", ".gitmodules", "--get-regexp", pattern],
                          capture_output=True, text=True).stdout


class SharedSourcesFromA3Analysis(unittest.TestCase):
    def test_submodule_is_a3_analysis(self):
        out = gitmodules(r"^submodule\.third_party/a3-analysis\.(path|url)$")
        self.assertIn("submodule.third_party/a3-analysis.path third_party/a3-analysis", out)
        self.assertIn("submodule.third_party/a3-analysis.url https://github.com/a3-audio/a3-analysis.git", out)

    def test_no_moved_file_is_left_in_source(self):
        self.assertEqual(54, len(MOVED))
        left = [name for name in MOVED if (REPO / "Source" / name).exists()]
        self.assertEqual([], left)

    @unittest.skipUnless(ANALYSIS_SRC.is_dir(), "third_party/a3-analysis is not initialised")
    def test_source_carries_no_file_of_the_library(self):
        library = {path.name for path in ANALYSIS_SRC.iterdir() if path.is_file()}
        ours = {path.name for path in (REPO / "Source").iterdir()}
        self.assertEqual(set(), library & ours)

    def test_no_build_file_compiles_a_moved_source(self):
        for path in BUILD_FILES:
            text = path.read_text()
            with self.subTest(file=str(path.relative_to(REPO))):
                for name in MOVED:
                    self.assertNotIn("Source/" + name, text)

    def test_the_library_is_added_after_the_targets_it_shares(self):
        """a3-analysis links a3-engine-core and a3t-read when they exist, and
        builds its own copies otherwise: it has to come after both."""
        text = (REPO / "CMakeLists.txt").read_text()
        order = [m.group(1) for m in re.finditer(r"add_subdirectory\(\S+ (a3-library|a3-mkv-format|a3-analysis) ", text)]
        self.assertEqual(["a3-library", "a3-mkv-format", "a3-analysis"], order)


if __name__ == "__main__":
    unittest.main()
