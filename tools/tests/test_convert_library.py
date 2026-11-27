# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
"""stemdeck-convert-library plan: which loose stem sets become .a3mkv files,
and why the others do not. Read-only by contract (PlanTouchesNothing)."""

import contextlib
import io
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import convert_fixtures as fx  # noqa: E402
import convert_library as cl  # noqa: E402
import prepare_events as pe  # noqa: E402

FOLDER = "Artist/Album"


class LibraryCase(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / "a root with spaces"
        self.library = self.root / "my stems"
        self.library.mkdir(parents=True)
        self.xml = self.root / "analysis copy.xml"
        self.entries = []

    def set_files(self, files):
        return [files.get(slot) for slot in (1, 2, 3, 4)]

    def add_grid(self, files, bpm=126.0, first_beat=0.25, **extra):
        self.entries.append(dict(key=pe.cache_key(self.set_files(files)), bpm=bpm, firstBeat=first_beat, **extra))

    def original(self, name, folder=FOLDER, extension=".wav", **kwargs):
        return fx.write_pcm_wav(self.library / folder / "originals" / f"{name}{extension}", **kwargs)

    def plan(self, only=None):
        fx.write_analysis(self.xml, self.entries)
        return cl.plan_library(self.library, self.xml, only)

    def one(self, only=None):
        sets, _ = self.plan(only)
        self.assertEqual(len(sets), 1, sets)
        return sets[0]

    def run_cli(self, *args):
        fx.write_analysis(self.xml, self.entries)
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            try:
                code = cl.main(["plan", "--library", str(self.library), "--analysis-xml", str(self.xml), *args])
            except SystemExit as exit_:
                code = exit_.code
        return code, out.getvalue(), err.getvalue()


class FindingSets(LibraryCase):
    def test_FindsACompleteSetWithLabels(self):
        files = fx.make_set(self.library, FOLDER, "Song")
        s = self.one()
        self.assertEqual(s.folder, FOLDER)
        self.assertEqual(s.name, "Song")
        self.assertEqual(s.stems, [files[n] for n in (1, 2, 3, 4)])
        self.assertEqual(s.labels, ["Drums", "Bass", "Other", "Vocals"])
        self.assertIsNone(s.problem)

    def test_LabelsAreEmptyWhenTheNameHasNone(self):
        fx.make_set(self.library, FOLDER, "Song", labels=False)
        self.assertEqual(self.one().labels, ["", "", "", ""])

    def test_TopLevelSetHasAnEmptyFolder(self):
        fx.make_set(self.library, "", "Song")
        self.assertEqual(self.one().folder, "")

    def test_TwoStemSetIsPlanned(self):
        files = fx.make_set(self.library, FOLDER, "Song", slots=(1, 2))
        s = self.one()
        self.assertEqual(s.stems, [files[1], files[2]])
        self.assertEqual(s.labels, ["Drums", "Bass"])
        self.assertIsNone(s.problem)

    def test_StemGapIsAProblem(self):
        fx.make_set(self.library, FOLDER, "Song", slots=(1, 2, 4))
        self.assertIn("stem 3 missing", self.one().problem)

    def test_OddNamesAreFound(self):
        names = [".lead", "--dash", "a, b (c)", "it's", "Ünï", "A - 1 - B"]
        for name in names:
            fx.make_set(self.library, FOLDER, name)
        sets, _ = self.plan()
        self.assertEqual(sorted(s.name for s in sets), sorted(names))
        for s in sets:
            self.assertEqual(len(s.stems), 4, s.name)
            self.assertEqual(s.labels, ["Drums", "Bass", "Other", "Vocals"], s.name)
            self.assertIsNone(s.problem, s.name)

    def test_NamesWithNewlineAndQuotesStayOneLine(self):
        fx.make_set(self.library, FOLDER, 'a\nb "q" --x')
        code, out, _ = self.run_cli()
        self.assertEqual(code, 0)
        lines = out.splitlines()
        self.assertEqual(len(lines), 2, out)
        self.assertTrue(lines[0].startswith("WOULD-BUILD "), lines[0])
        self.assertIn('a\\nb "q" --x', lines[0])

    def test_TwoSetsDifferingOnlyInCaseStayApart(self):
        fx.make_set(self.library, FOLDER, "Song")
        fx.make_set(self.library, FOLDER, "song")
        wav = self.original("Song")
        sets, unmatched = self.plan()
        by_name = {s.name: s for s in sets}
        self.assertEqual(set(by_name), {"Song", "song"})
        self.assertEqual(by_name["Song"].original, wav)
        self.assertIsNone(by_name["song"].original)
        self.assertEqual(unmatched, [])

    def test_OutputIsInNaturalOrder(self):
        for name in ("Track 10", "Track 2", "track 1"):
            fx.make_set(self.library, FOLDER, name)
        fx.make_set(self.library, "B 10", "X")
        fx.make_set(self.library, "B 9", "X")
        code, out, _ = self.run_cli()
        lines = [line.split(":")[0] for line in out.splitlines() if line.startswith("WOULD-BUILD")]
        self.assertEqual(lines, ["WOULD-BUILD Artist/Album/track 1", "WOULD-BUILD Artist/Album/Track 2",
                                 "WOULD-BUILD Artist/Album/Track 10", "WOULD-BUILD B 9/X", "WOULD-BUILD B 10/X"])

    def test_SetsInOriginalsAreNotSets(self):
        fx.make_set(self.library, FOLDER + "/originals", "Song")
        sets, _ = self.plan()
        self.assertEqual(sets, [])


class Originals(LibraryCase):
    def test_MatchesTheOriginalByExactName(self):
        fx.make_set(self.library, FOLDER, "Song")
        wav = self.original("Song")
        self.original("Song extended")
        sets, unmatched = self.plan()
        self.assertEqual(sets[0].original, wav)
        self.assertEqual(unmatched, [self.library / FOLDER / "originals" / "Song extended.wav"])

    def test_OriginalExtensionCaseInsensitive(self):
        fx.make_set(self.library, FOLDER, "Song")
        wav = self.original("Song", extension=".WaV")
        s = self.one()
        self.assertEqual(s.original, wav)
        self.assertIsNone(s.problem)

    def test_TwoOriginalsForOneSetIsAProblem(self):
        fx.make_set(self.library, FOLDER, "Song")
        self.original("Song", extension=".wav")
        self.original("Song", extension=".WAV")
        self.assertIn("two originals", self.one().problem)

    def test_UnmatchedOriginalIsReportedNotGuessed(self):
        fx.make_set(self.library, FOLDER, "Song")
        lone = self.original("song")              # case differs: not guessed
        other = self.original("Song", folder="Other")   # another folder: not guessed
        sets, unmatched = self.plan()
        self.assertIsNone(sets[0].original)
        self.assertEqual(unmatched, [lone, other])
        code, out, _ = self.run_cli()
        self.assertIn(f"UNMATCHED-ORIGINAL {lone}", out.splitlines())

    def test_SetWithoutOriginalPlansSilence(self):
        fx.make_set(self.library, FOLDER, "Song")
        s = self.one()
        self.assertIsNone(s.original)
        self.assertIsNone(s.problem)

    def test_OriginalFloatOr32BitOr48kHasAProblem(self):
        cases = {
            "float": lambda p: fx.write_raw_wav(p, fx.WAVE_FORMAT_IEEE_FLOAT, bits=32),
            "32-bit": lambda p: fx.write_pcm_wav(p, bits=32),
            "48000 Hz": lambda p: fx.write_pcm_wav(p, rate=48000),
        }
        for named, write in cases.items():
            with self.subTest(named):
                shutil.rmtree(self.library)
                fx.make_set(self.library, FOLDER, "Song")
                write(self.library / FOLDER / "originals" / "Song.wav")
                problem = self.one().problem
                self.assertIsNotNone(problem)
                self.assertIn("original", problem)
                self.assertIn(named, problem)

    def test_ExtensibleWavPcm24IsAccepted(self):
        fx.make_set(self.library, FOLDER, "Song")
        wav = fx.write_raw_wav(self.library / FOLDER / "originals" / "Song.wav", fx.WAVE_FORMAT_EXTENSIBLE, bits=24)
        s = self.one()
        self.assertEqual(s.original, wav)
        self.assertIsNone(s.problem)

    def test_ExtensibleFloatIsAProblem(self):
        fx.make_set(self.library, FOLDER, "Song")
        fx.write_raw_wav(self.library / FOLDER / "originals" / "Song.wav", fx.WAVE_FORMAT_EXTENSIBLE, bits=32,
                         sub_tag=fx.WAVE_FORMAT_IEEE_FLOAT)
        self.assertIn("float", self.one().problem)

    def test_OriginalLengthMustMatchTheStems(self):
        fx.make_set(self.library, FOLDER, "Song")
        self.original("Song", frames=fx.FRAMES + 1)
        self.assertIn("length", self.one().problem)


class Formats(LibraryCase):
    def test_NonFlacStemHasAProblem(self):
        files = fx.make_set(self.library, FOLDER, "Song", slots=(1, 2))
        files[2].unlink()
        fx.write_pcm_wav(self.library / FOLDER / "Song - 2 - Bass.wav")
        problem = self.one().problem
        self.assertIn("stem 2", problem)
        self.assertIn("not FLAC", problem)

    def test_StemAt48kHasAProblem(self):
        files = fx.make_set(self.library, FOLDER, "Song")
        fx.write_flac(files[3], rate=48000)
        problem = self.one().problem
        self.assertIn("stem 3", problem)
        self.assertIn("48000 Hz", problem)

    def test_ZeroByteStemHasAProblem(self):
        files = fx.make_set(self.library, FOLDER, "Song")
        files[2].write_bytes(b"")
        self.assertIn("stem 2", self.one().problem)

    @unittest.skipIf(hasattr(os, "geteuid") and os.geteuid() == 0, "root reads everything")
    def test_UnreadableStemHasAProblem(self):
        files = fx.make_set(self.library, FOLDER, "Song")
        files[4].chmod(0)
        self.addCleanup(files[4].chmod, 0o644)
        self.assertIn("stem 4", self.one().problem)

    def test_AudioFormatOfFlacAndWav(self):
        flac = fx.write_flac(self.root / "a.flac", rate=44100, channels=2, bits=24, frames=1234)
        self.assertEqual(cl.audio_format(flac), {"codec": "flac", "encoding": "pcm", "sampleRate": 44100,
                                                 "bitDepth": 24, "channels": 2, "frames": 1234})
        wav = fx.write_pcm_wav(self.root / "a.wav", rate=44100, bits=16, channels=1, frames=99)
        self.assertEqual(cl.audio_format(wav), {"codec": "wav", "encoding": "pcm", "sampleRate": 44100,
                                                "bitDepth": 16, "channels": 1, "frames": 99})
        junk = self.root / "junk.flac"
        junk.write_bytes(b"not audio at all")
        self.assertIsNone(cl.audio_format(junk))
        self.assertIsNone(cl.audio_format(self.root / "missing.flac"))


class Grids(LibraryCase):
    def test_GridFromTheCacheByKey(self):
        files = fx.make_set(self.library, FOLDER, "Song")
        self.add_grid(files, bpm=126.0, first_beat=0.25, version=2)
        # same names in another folder; the key is names, sizes and mtimes, so one mtime differs
        other = fx.make_set(self.library, "Other", "Song")
        os.utime(other[1], (1_000_000_000, 1_000_000_000))
        self.entries.append(dict(key="deadbeef", bpm=99.0, firstBeat=0.1))
        sets, _ = self.plan()
        by_folder = {s.folder: s for s in sets}
        self.assertEqual(by_folder[FOLDER].grid, {"firstBeat": 0.25, "bpm": 126.0, "beatsPerBar": 4,
                                                  "gridVersion": 2, "corrected": False})
        self.assertIsNone(by_folder["Other"].grid)
        self.assertTrue(other)

    def test_GridVersionDefaultsToOne(self):
        files = fx.make_set(self.library, FOLDER, "Song")
        self.add_grid(files)
        self.assertEqual(self.one().grid["gridVersion"], 1)

    def test_CorrectedGridWinsAndIsMarked(self):
        files = fx.make_set(self.library, FOLDER, "Song")
        self.add_grid(files, bpm=126.0, first_beat=0.25, version=3, correctedBpm=125.5, correctedFirstBeat=0.5)
        self.assertEqual(self.one().grid, {"firstBeat": 0.5, "bpm": 125.5, "beatsPerBar": 4,
                                           "gridVersion": 3, "corrected": True})

    def test_GridOfATwoStemSetIsKeyedWithEmptySlots(self):
        files = fx.make_set(self.library, FOLDER, "Song", slots=(1, 2))
        self.add_grid(files)
        self.assertIsNotNone(self.one().grid)


class Events(LibraryCase):
    def events_path(self, name="Song"):
        return self.library / FOLDER / f"{name} - 1 - Drums.a3events.json"

    def test_EventsWithoutGridIsAProblem(self):
        fx.make_set(self.library, FOLDER, "Song")
        fx.write_events(self.events_path(), [fx.shot()])
        s = self.one()
        self.assertIn("grid", s.problem)
        code, out, _ = self.run_cli()
        self.assertTrue(out.startswith("FAILED Artist/Album/Song: "), out)

    def test_NoEventsNoGridConvertsWithoutAnalysis(self):
        fx.make_set(self.library, FOLDER, "Song")
        s = self.one()
        self.assertIsNone(s.problem)
        self.assertIsNone(s.grid)
        self.assertEqual(s.events, [])
        self.assertNotIn("analysis", cl.meta_document(s))

    def test_EmptyEventsFileWithoutGridConverts(self):
        fx.make_set(self.library, FOLDER, "Song")
        fx.write_events(self.events_path(), [])
        self.assertIsNone(self.one().problem)

    def test_DamagedOrNewerEventsIsAProblem(self):
        files = fx.make_set(self.library, FOLDER, "Song")
        self.add_grid(files)
        for status, write in (("damaged", lambda p: p.write_text("{ nope", encoding="utf-8")),
                              ("newer", lambda p: fx.write_events(p, [fx.shot()], version=2))):
            with self.subTest(status):
                write(self.events_path())
                self.assertIn(status, self.one().problem)

    def test_EventsGoVerbatimIntoTheMeta(self):
        files = fx.make_set(self.library, FOLDER, "Song")
        self.add_grid(files, bpm=126.0, first_beat=0.25, version=2)
        events = [fx.shot(1, 16.0), dict(fx.shot(2, 32.0, "prepared"), speed=2)]
        fx.write_events(self.events_path(), events)
        s = self.one()
        self.assertEqual(s.events_file, self.events_path())
        self.assertEqual(cl.meta_document(s), {
            "track": {"title": "Song"},
            "stems": [{"label": "Drums"}, {"label": "Bass"}, {"label": "Other"}, {"label": "Vocals"}],
            "analysis": {"bpm": 126.0, "grid": {"firstBeat": 0.25, "bpm": 126.0, "beatsPerBar": 4,
                                                "gridVersion": 2, "corrected": False}},
            "events": events,
        })

    def test_AnalysisFileIsIgnoredForThePlan(self):
        files = fx.make_set(self.library, FOLDER, "Song")
        before = self.one()
        analysis = self.library / FOLDER / "Song - 1 - Drums.a3analysis.json"
        analysis.write_text('{"key": "x", "windows": []}', encoding="utf-8")
        after = self.one()
        self.assertEqual(after.analysis_file, analysis)
        self.assertEqual(before._replace(analysis_file=None), after._replace(analysis_file=None))
        self.assertNotIn("a3analysis", repr(cl.meta_document(after)))
        self.assertTrue(files)


class NamesAndFolders(LibraryCase):
    def test_NameTakenIsAProblem(self):
        for taken in ("Song.a3mkv", "Song.a3events.json"):
            with self.subTest(taken):
                shutil.rmtree(self.library)
                fx.make_set(self.library, FOLDER, "Song")
                (self.library / FOLDER / taken).write_bytes(b"x")
                problem = self.one().problem
                self.assertIn("taken", problem)
                self.assertIn(taken, problem)

    def test_ASingleStemSetsOwnEventsFileIsNotTaken(self):
        fx.write_flac(self.library / FOLDER / "Song.flac")
        fx.write_events(self.library / FOLDER / "Song.a3events.json", [])
        s = self.one()
        self.assertEqual(len(s.stems), 1)
        self.assertIsNone(s.problem)

    def test_TwoSetsWithOneNameInAFolderIsAProblem(self):
        fx.write_flac(self.library / FOLDER / "Song.flac")
        fx.write_pcm_wav(self.library / FOLDER / "Song.wav")
        sets, _ = self.plan()
        self.assertEqual(len(sets), 2)
        for s in sets:
            self.assertIn("two sets named", s.problem)

    def test_OnlyLimitsToOneFolder(self):
        fx.make_set(self.library, FOLDER, "Song")
        fx.make_set(self.library, "Other", "Song")
        self.original("Lone", folder="Other")
        self.original("Lone", folder=FOLDER)
        sets, unmatched = self.plan(only=FOLDER)
        self.assertEqual([s.folder for s in sets], [FOLDER])
        self.assertEqual(unmatched, [self.library / FOLDER / "originals" / "Lone.wav"])

    def test_OnlyNotAFolderIsAnError(self):
        fx.make_set(self.library, FOLDER, "Song")
        for only in ("Nope", "../outside", str(self.library)):
            with self.subTest(only):
                code, out, err = self.run_cli("--only", only)
                self.assertEqual(code, 2)
                self.assertEqual(out, "")
                self.assertIn(only, err)

    def test_SymlinkedFolderOutsideIsNotFollowed(self):
        outside = self.root / "outside"
        fx.make_set(outside, "", "Foreign")
        fx.make_set(self.library, FOLDER, "Song")
        (self.library / "linked").symlink_to(outside, target_is_directory=True)
        sets, _ = self.plan()
        self.assertEqual([s.name for s in sets], ["Song"])

    def test_SymlinkedStemIsAProblem(self):
        outside = self.root / "outside"
        foreign = fx.make_set(outside, "", "Song")
        directory = self.library / FOLDER
        directory.mkdir(parents=True)
        for slot, path in foreign.items():
            (directory / path.name).symlink_to(path)
        self.assertIn("symbolic link", self.one().problem)

    def test_NiStemFileIsAProblem(self):
        (self.library / FOLDER).mkdir(parents=True)
        (self.library / FOLDER / "Song.stem.mp4").write_bytes(b"\x00\x00\x00\x08ftyp")
        self.assertIn("NI", self.one().problem)


class Cli(LibraryCase):
    def test_WouldBuildLineNamesTheFacts(self):
        files = fx.make_set(self.library, FOLDER, "Song")
        self.add_grid(files, correctedBpm=125.0, correctedFirstBeat=0.5)
        self.original("Song")
        fx.write_events(self.library / FOLDER / "Song - 1 - Drums.a3events.json", [fx.shot(), fx.shot(2)])
        code, out, _ = self.run_cli()
        self.assertEqual(code, 0)
        self.assertEqual(out.splitlines(), [
            "WOULD-BUILD Artist/Album/Song: original yes, stems 4, events 2, grid yes (corrected)",
            "sets 1: would build 1, failed 0; unmatched originals 0",
        ])

    def test_EmptyLibraryPrintsTheCountAndSucceeds(self):
        code, out, err = self.run_cli()
        self.assertEqual(code, 0)
        self.assertEqual(out.splitlines(), ["sets 0: would build 0, failed 0; unmatched originals 0"])

    def test_LibraryNotAFolderIsAnError(self):
        shutil.rmtree(self.library)
        code, out, err = self.run_cli()
        self.assertEqual(code, 2)
        self.assertIn("not a folder", err)

    def test_AnalysisXmlMissingIsAnError(self):
        fx.make_set(self.library, FOLDER, "Song")
        err = io.StringIO()
        with contextlib.redirect_stderr(err), contextlib.redirect_stdout(io.StringIO()):
            code = cl.main(["plan", "--library", str(self.library), "--analysis-xml", str(self.root / "nope.xml")])
        self.assertEqual(code, 2)
        self.assertIn("nope.xml", err.getvalue())

    def test_PlanTouchesNothing(self):
        files = fx.make_set(self.library, FOLDER, "Song")
        self.add_grid(files)
        self.original("Song")
        self.original("Lone")
        fx.write_events(self.library / FOLDER / "Song - 1 - Drums.a3events.json", [fx.shot()])
        fx.make_set(self.library, FOLDER, "Gap", slots=(1, 3))
        (self.library / FOLDER / "Song - 1 - Drums.a3analysis.json").write_text("{}", encoding="utf-8")
        fx.write_analysis(self.xml, self.entries)
        before_lib, before_xml = fx.tree_state(self.library), self.xml.stat()
        with contextlib.redirect_stdout(io.StringIO()) as out:
            code = cl.main(["plan", "--library", str(self.library), "--analysis-xml", str(self.xml), "--probe"])
        self.assertEqual(code, 0)
        self.assertIn("WOULD-BUILD Artist/Album/Song", out.getvalue())
        self.assertEqual(fx.tree_state(self.library), before_lib)
        self.assertEqual((self.xml.stat().st_size, self.xml.stat().st_mtime_ns),
                         (before_xml.st_size, before_xml.st_mtime_ns))

    def test_WrapperIsExecutable(self):
        wrapper = REPO / "tools" / "stemdeck-convert-library"
        self.assertTrue(os.access(wrapper, os.X_OK))


class Probe(LibraryCase):
    def qualifying(self, name, folder=FOLDER):
        files = fx.make_set(self.library, folder, name)
        self.add_grid(files)
        self.original(name, folder=folder)
        fx.write_events(self.library / folder / f"{name} - 1 - Drums.a3events.json", [fx.shot()])

    def test_ProbeChoicePrefersAnOddNameWithOriginalEventsAndGrid(self):
        self.qualifying("Alpha")
        self.qualifying("Beta - Remix")
        self.qualifying("Gamma (Live)")
        self.qualifying("Zeta, it's")
        fx.make_set(self.library, FOLDER, "Aaa (no original)")   # odd, but nothing else
        sets, _ = self.plan()
        self.assertEqual(cl.probe_choice(sets).name, "Gamma (Live)")
        code, out, _ = self.run_cli("--probe")
        self.assertIn("PROBE Artist/Album/Gamma (Live)", out.splitlines())

    def test_ProbeChoiceFallsBackToTheFirstQualifying(self):
        self.qualifying("Beta")
        self.qualifying("Alpha")
        sets, _ = self.plan()
        self.assertEqual(cl.probe_choice(sets).name, "Alpha")

    def test_ProbeChoiceNoneWhenNothingQualifies(self):
        fx.make_set(self.library, FOLDER, "Odd (no grid)")
        files = fx.make_set(self.library, FOLDER, "No events")
        self.add_grid(files)
        self.original("No events")
        sets, _ = self.plan()
        self.assertIsNone(cl.probe_choice(sets))
        code, out, _ = self.run_cli("--probe")
        self.assertIn("PROBE none", out.splitlines())


class AmbiguousSets(LibraryCase):
    """Fix round 1: what StemDeck does not group is not planned as loose sets."""

    def test_FiveStemSetFailsEveryFileAndClaimsNoOriginal(self):
        directory = self.library / FOLDER
        for n in range(1, 6):
            fx.write_flac(directory / f"Song - {n} - Part{n}.flac")
        self.original("Song")
        sets, _ = self.plan()
        self.assertEqual(len(sets), 5)
        for s in sets:
            self.assertIsNotNone(s.problem, s.name)
            self.assertIn("one of 5 files named 'Song - ...'", s.problem)
            self.assertIn("StemDeck does not group them", s.problem)

    def test_FourStemsAndAnExtraFileAllFail(self):
        fx.make_set(self.library, FOLDER, "Track")
        fx.write_flac(self.library / FOLDER / "Track - preview.flac")
        sets, _ = self.plan()
        self.assertEqual(len(sets), 5)
        for s in sets:
            self.assertIn("one of 5 files named 'Track - ...'", s.problem)

    def test_UnrelatedOneFileSetsStillPlan(self):
        for name in ("Alpha Song", "Beta Song", "Gamma"):
            fx.write_flac(self.library / FOLDER / f"{name}.flac")
        fx.make_set(self.library, FOLDER, "Delta")
        sets, _ = self.plan()
        self.assertEqual(len(sets), 4)
        for s in sets:
            self.assertIsNone(s.problem, s.name)

    def assert_all_plan(self, names):
        for name in names:
            fx.write_flac(self.library / FOLDER / f"{name}.flac")
        sets, _ = self.plan()
        self.assertEqual(sorted(s.name for s in sets), sorted(names))
        for s in sets:
            self.assertIsNone(s.problem, s.name)

    def test_LooseLiveAndStudioPairPlans(self):
        self.assert_all_plan(["Song - Live", "Song - Studio"])
        code, out, _ = self.run_cli()
        self.assertEqual(sum(line.startswith("WOULD-BUILD") for line in out.splitlines()), 2)

    def test_LooseTripleOfNonNumericNamesPlans(self):
        self.assert_all_plan(["Song - Live", "Song - Studio", "Song - Demo"])

    def test_ArtistTitlePairWithDigitsInTheTitlePlans(self):
        # numbered_slot("Title1") is None: a digit only counts as a stem number first, before a separator
        self.assert_all_plan(["Artist - Title1", "Artist - Title2"])

    def test_TwoNumberedStemsAndALiveFileFail(self):
        fx.make_set(self.library, FOLDER, "Song", slots=(1, 2))
        fx.write_flac(self.library / FOLDER / "Song - Live.flac")
        sets, _ = self.plan()
        self.assertEqual(len(sets), 3)
        for s in sets:
            self.assertIn("one of 3 files named 'Song - ...'", s.problem)

    def test_NonWavOriginalClaimsTheSetAndFailsIt(self):
        for extension in (".flac", ".aiff"):
            with self.subTest(extension):
                shutil.rmtree(self.library)
                fx.make_set(self.library, FOLDER, "Song")
                original = self.library / FOLDER / "originals" / f"Song{extension}"
                fx.write_flac(original)
                sets, unmatched = self.plan()
                self.assertEqual(unmatched, [])
                self.assertEqual(sets[0].original, original)
                self.assertIn(f"the original is Song{extension}, must be WAV", sets[0].problem)

    def test_NumberNotItsSlotFails(self):
        for numbers in ((1, 2, 3, 5), (0, 1, 2, 3)):
            with self.subTest(numbers):
                shutil.rmtree(self.library, ignore_errors=True)
                for n in numbers:
                    fx.write_flac(self.library / FOLDER / f"Song - {n} - Part.flac")
                problem = self.one().problem
                self.assertIsNotNone(problem)
                wrong = numbers[3] if numbers[0] == 1 else numbers[0]
                slot = 4 if numbers[0] == 1 else 1
                self.assertIn(f"Song - {wrong} - Part.flac", problem)
                self.assertIn(f"numbered {wrong}", problem)
                self.assertIn(f"slot {slot}", problem)

    def test_UnicodeLineBreaksInANameStayOneLine(self):
        fx.make_set(self.library, FOLDER, "a\u0085b c d")
        code, out, _ = self.run_cli()
        self.assertEqual(code, 0)
        self.assertEqual(len(out.splitlines()), 2, repr(out))
        self.assertIn("a\\x85b\\u2028c\\u2029d", out)

    def test_FifoOriginalFailsTheSetWithoutBlocking(self):
        fx.make_set(self.library, FOLDER, "Song")
        (self.library / FOLDER / "originals").mkdir()
        os.mkfifo(self.library / FOLDER / "originals" / "Song.wav")
        os.mkfifo(self.library / FOLDER / "originals" / "Lone.wav")
        sets, unmatched = self.plan()
        self.assertIn("not a regular file", sets[0].problem)
        self.assertEqual([p.name for p in unmatched], ["Lone.wav"])

    def test_FifoEventsFileFailsTheSetWithoutBlocking(self):
        fx.make_set(self.library, FOLDER, "Song")
        os.mkfifo(self.library / FOLDER / "Song - 1 - Drums.a3events.json")
        self.assertIn("events file", self.one().problem)
        self.assertIsNone(cl.audio_format(self.library / FOLDER / "Song - 1 - Drums.a3events.json"))


if __name__ == "__main__":
    unittest.main()
