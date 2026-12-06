# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
"""stemdeck-convert-library plan: which loose stem sets become .a3mkv files,
and why the others do not. Read-only by contract (PlanTouchesNothing)."""

import builtins
import contextlib
import hashlib
import io
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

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
    def test_NonFlacOrWavStemHasAProblem(self):
        files = fx.make_set(self.library, FOLDER, "Song", slots=(1, 2))
        files[2].unlink()
        (self.library / FOLDER / "Song - 2 - Bass.mp3").write_bytes(b"ID3\x04\x00" + b"\x00" * 64)
        problem = self.one().problem
        self.assertIn("stem 2", problem)
        self.assertIn("not FLAC or WAV", problem)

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


class WavStems(LibraryCase):
    """Ruling 2026-11-28: WAV PCM 16/24-bit 44100 Hz stems convert; a3t
    writes them as 24-bit FLAC (--convert 44100/24)."""

    def wav_stems(self, name="Song", slots=(1, 2, 3, 4), writer=None, **kwargs):
        writer = writer or (lambda path: fx.write_raw_wav(path, fx.WAVE_FORMAT_PCM, **kwargs))
        return {slot: writer(self.library / FOLDER / f"{name} - {slot} - {fx.STEM_LABELS[slot - 1]}.wav")
                for slot in slots}

    def test_Wav24StemsPlanWithTheNote(self):
        files = self.wav_stems(bits=24)
        s = self.one()
        self.assertIsNone(s.problem)
        self.assertEqual(s.stems, [files[n] for n in (1, 2, 3, 4)])
        self.assertEqual(s.labels, ["Drums", "Bass", "Other", "Vocals"])
        code, out, _ = self.run_cli()
        self.assertEqual(code, 0)
        self.assertIn("WOULD-BUILD Artist/Album/Song: original no, stems 4 (wav→flac 4), events 0, grid no", out)

    def test_Wav16StemsPlan(self):
        self.wav_stems(writer=lambda path: fx.write_pcm_wav(path, bits=16), slots=(1, 2))
        self.assertIsNone(self.one().problem)

    def test_ExtensibleWav24StemPlans(self):
        self.wav_stems(writer=lambda path: fx.write_raw_wav(path, fx.WAVE_FORMAT_EXTENSIBLE, bits=24), slots=(1, 2))
        self.assertIsNone(self.one().problem)

    def test_WavFloat32BitOr48kStemFailsNamingTheFormat(self):
        cases = (("WAV float 32-bit 44100 Hz", lambda p: fx.write_raw_wav(p, fx.WAVE_FORMAT_IEEE_FLOAT, bits=32)),
                 ("WAV PCM 32-bit 44100 Hz", lambda p: fx.write_raw_wav(p, fx.WAVE_FORMAT_PCM, bits=32)),
                 ("WAV PCM 24-bit 48000 Hz", lambda p: fx.write_raw_wav(p, fx.WAVE_FORMAT_PCM, bits=24, rate=48000)),
                 ("WAV float 32-bit 44100 Hz", lambda p: fx.write_raw_wav(p, fx.WAVE_FORMAT_EXTENSIBLE, bits=32,
                                                                          sub_tag=fx.WAVE_FORMAT_IEEE_FLOAT)))
        for described, writer in cases:
            with self.subTest(described):
                self.wav_stems(slots=(1,), bits=24)
                writer(self.library / FOLDER / "Song - 2 - Bass.wav")
                problem = self.one().problem
                self.assertIn(f"stem 2 is {described}", problem)
                shutil.rmtree(self.library / FOLDER)

    def test_MixedFlacAndWavSetPlans(self):
        fx.make_set(self.library, FOLDER, "Song", slots=(1, 2))
        self.wav_stems(slots=(3, 4), bits=24)
        s = self.one()
        self.assertIsNone(s.problem)
        self.assertEqual(len(s.stems), 4)
        code, out, _ = self.run_cli()
        self.assertIn("stems 4 (wav→flac 2)", out)

    def test_WavStemLengthMustMatch(self):
        self.wav_stems(slots=(1,), bits=24)
        fx.write_raw_wav(self.library / FOLDER / "Song - 2 - Bass.wav", fx.WAVE_FORMAT_PCM, bits=24,
                         frames=fx.FRAMES - 1)
        self.assertIn("track lengths differ", self.one().problem)

    def test_WavStemsAndAWavOriginalLengthMustMatch(self):
        self.wav_stems(slots=(1, 2), bits=24)
        self.original("Song", frames=fx.FRAMES + 10)
        self.assertIn("track lengths differ", self.one().problem)

    def test_WavStemSetBuildsWithTheSameCommand(self):
        files = self.wav_stems(slots=(1, 2), bits=24)
        s = self.one()
        command = cl.build_command("/x/a3t", s, Path("/o/m.json"), Path("/o/S.a3mkv.partial"))
        self.assertEqual(command, ["/x/a3t", "build", "--no-original", "--stem1", str(files[1]),
                                   "--stem2", str(files[2]), "--convert", "44100/24",
                                   "--meta", "/o/m.json", "--out", "/o/S.a3mkv.partial"])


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

    def test_AStemMp4IsNoSet(self):
        (self.library / FOLDER).mkdir(parents=True)
        (self.library / FOLDER / "Song.stem.mp4").write_bytes(b"\x00\x00\x00\x08ftyp")
        sets, _ = self.plan()
        self.assertEqual([], sets)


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

    def test_NonWavOrFlacOriginalClaimsTheSetAndFailsIt(self):
        for extension in (".aiff", ".mp3"):
            with self.subTest(extension):
                shutil.rmtree(self.library)
                fx.make_set(self.library, FOLDER, "Song")
                original = self.library / FOLDER / "originals" / f"Song{extension}"
                fx.write_flac(original)
                sets, unmatched = self.plan()
                self.assertEqual(unmatched, [])
                self.assertEqual(sets[0].original, original)
                self.assertIn(f"the original is Song{extension}, must be WAV", sets[0].problem)
                self.assertIn("or FLAC", sets[0].problem)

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


# --- build ------------------------------------------------------------------

FAKE_A3T = Path(__file__).resolve().parent / "fake_a3t.py"
FAKE_FIXED = b"fake a3mkv\n"
FAKE_UUID = "11111111-2222-4333-8444-555555555555"
FAIL_VARIABLES = ("FAKE_A3T_BUILD_FAIL", "FAKE_A3T_BUILD_KILL", "FAKE_A3T_VERIFY_FAIL")


def sha256_of(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


class BuildCase(LibraryCase):
    def setUp(self):
        super().setUp()
        self.out = self.root / "out dir"
        self.ledger_path = self.root / "convert ledger.jsonl"
        self.log = self.root / "a3t calls.jsonl"
        environment = {"FAKE_A3T_LOG": str(self.log), "FAKE_A3T_UUID": FAKE_UUID}
        patcher = mock.patch.dict(os.environ, environment)
        patcher.start()
        self.addCleanup(patcher.stop)
        for variable in FAIL_VARIABLES:
            os.environ.pop(variable, None)

    def song(self, name="Song", folder=FOLDER, original=True, events=True, slots=(1, 2, 3, 4)):
        files = fx.make_set(self.library, folder, name, slots=slots)
        if events:
            self.add_grid(files)
            fx.write_events(files[1].with_name(files[1].stem + ".a3events.json"), [fx.shot()])
        if original:
            self.original(name, folder=folder)
        return files

    def calls(self, command=None):
        if not self.log.exists():
            return []
        entries = [json.loads(line) for line in self.log.read_text(encoding="utf-8").splitlines()]
        return [e for e in entries if command is None or e["argv"][0] == command]

    def build(self, s, dry_run=False):
        fx.write_analysis(self.xml, self.entries)
        return cl.build_set(s, self.library, self.out, str(FAKE_A3T), cl.Ledger(self.ledger_path), dry_run,
                            self.xml)

    def records(self):
        if not self.ledger_path.exists():
            return []
        return [json.loads(line) for line in self.ledger_path.read_text(encoding="utf-8").splitlines()]

    def run_build(self, *args, a3t=None, out=None, ledger=None):
        fx.write_analysis(self.xml, self.entries)
        argv = ["build", "--library", str(self.library), "--out", str(out or self.out),
                "--analysis-xml", str(self.xml), "--a3t", str(a3t or FAKE_A3T),
                "--ledger", str(ledger or self.ledger_path), *args]
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr), mock.patch.object(os, "nice"):
            try:
                code = cl.main(argv)
            except SystemExit as exit_:
                code = exit_.code
        return code, stdout.getvalue(), stderr.getvalue()

    def final(self, name="Song", folder=FOLDER):
        return self.out / folder / f"{name}.a3mkv"

    def leftovers(self):
        return sorted(p.name for p in self.out.rglob("*") if p.name.endswith((".partial", ".meta.json")))


class BuildCommand(BuildCase):
    def test_BuildsWithTheOriginalWhenMatched(self):
        files = self.song()
        s = self.one()
        result = self.build(s)
        self.assertEqual(result.status, "OK", result)
        folder = self.out / FOLDER
        expected = ["build", "--original", str(self.library / FOLDER / "originals" / "Song.wav"),
                    "--stem1", str(files[1]), "--stem2", str(files[2]), "--stem3", str(files[3]),
                    "--stem4", str(files[4]), "--convert", "44100/24",
                    "--meta", str(folder / ".Song.meta.json"), "--out", str(folder / "Song.a3mkv.partial")]
        builds = self.calls("build")
        self.assertEqual([b["argv"] for b in builds], [expected])
        self.assertEqual(builds[0]["meta"], cl.meta_document(s))
        self.assertEqual(cl.build_command("/x/a3t", s, folder / ".Song.meta.json", folder / "Song.a3mkv.partial"),
                         ["/x/a3t", *expected])
        self.assertEqual(self.final().read_bytes(), FAKE_FIXED)
        self.assertEqual(self.leftovers(), [])

    def test_BuildsWithNoOriginalOtherwise(self):
        self.song(original=False)
        self.assertEqual(self.build(self.one()).status, "OK")
        argv = self.calls("build")[0]["argv"]
        self.assertEqual(argv[1], "--no-original")
        self.assertNotIn("--original", argv)

    def test_BuildsATwoStemSet(self):
        self.song(original=False, events=False, slots=(1, 2))
        self.assertEqual(self.build(self.one()).status, "OK")
        argv = self.calls("build")[0]["argv"]
        self.assertEqual([a for a in argv if a.startswith("--stem")], ["--stem1", "--stem2"])

    def test_PathsAreAbsoluteEvenForDashNames(self):
        self.song(name="--dash")
        cwd = os.getcwd()
        self.addCleanup(os.chdir, cwd)
        os.chdir(self.root)
        fx.write_analysis(self.xml, self.entries)
        sets, _ = cl.plan_library(Path("my stems"), self.xml)
        ledger = cl.Ledger(Path("convert ledger.jsonl"))
        result = cl.build_set(sets[0], Path("my stems"), Path("out dir"), str(FAKE_A3T), ledger, False,
                              Path("analysis copy.xml"))
        self.assertEqual(result.status, "OK", result)
        argv = self.calls("build")[0]["argv"]
        paths = [argv[i + 1] for i, a in enumerate(argv) if a in ("--original", "--stem1", "--stem2", "--stem3",
                                                                   "--stem4", "--meta", "--out")]
        self.assertEqual(len(paths), 7)
        for path in paths:
            self.assertTrue(os.path.isabs(path), path)
        self.assertTrue(self.final("--dash").exists())

    def test_OutputMirrorsTheFolder(self):
        self.song(name="Top", folder="", events=False)
        self.song(name="Deep", folder="a/b c/d", events=False)
        code, out, err = self.run_build()
        self.assertEqual(code, 0, out + err)
        self.assertEqual(self.final("Top", "").read_bytes(), FAKE_FIXED)
        self.assertEqual(self.final("Deep", "a/b c/d").read_bytes(), FAKE_FIXED)


class BuildFailures(BuildCase):
    def test_VerifyFailureIsFailedAndNoFinalFile(self):
        self.song()
        os.environ["FAKE_A3T_VERIFY_FAIL"] = "Song"
        result = self.build(self.one())
        self.assertEqual(result.status, "FAILED")
        self.assertIn("10 frames short", result.detail)
        self.assertFalse(self.final().exists())
        self.assertEqual(self.leftovers(), [])
        self.assertEqual(self.records(), [])

    def test_BuildFailureCarriesTheReason(self):
        self.song()
        os.environ["FAKE_A3T_BUILD_FAIL"] = "Song"
        result = self.build(self.one())
        self.assertEqual(result.status, "FAILED")
        self.assertIn("No space left on device", result.detail)
        self.assertNotIn("writing the stems", result.detail)
        self.assertFalse(self.final().exists())
        self.assertEqual(self.leftovers(), [])
        self.assertEqual(self.calls("verify"), [])
        self.assertEqual(self.records(), [])

    def test_KilledBuildLeavesNoFinalFile(self):
        self.song()
        os.environ["FAKE_A3T_BUILD_KILL"] = "Song"
        result = self.build(self.one())
        self.assertEqual(result.status, "FAILED")
        self.assertIn("signal", result.detail)
        self.assertFalse(self.final().exists())
        self.assertEqual(self.leftovers(), [])
        self.assertEqual(self.records(), [])

    def test_StalePartialIsReplacedNotTrusted(self):
        self.song()
        partial = self.out / FOLDER / "Song.a3mkv.partial"
        partial.parent.mkdir(parents=True)
        partial.write_bytes(FAKE_FIXED)
        result = self.build(self.one())
        self.assertEqual(result.status, "OK")
        self.assertEqual(len(self.calls("build")), 1)
        self.assertFalse(partial.exists())

    def test_StalePartialIsRemovedWhenTheRebuildFails(self):
        self.song()
        partial = self.out / FOLDER / "Song.a3mkv.partial"
        partial.parent.mkdir(parents=True)
        partial.write_bytes(FAKE_FIXED)
        os.environ["FAKE_A3T_BUILD_FAIL"] = "Song"
        self.assertEqual(self.build(self.one()).status, "FAILED")
        self.assertFalse(partial.exists())
        self.assertFalse(self.final().exists())

    def test_ProblemSetIsFailedAndUntouched(self):
        fx.make_set(self.library, FOLDER, "Gap", slots=(1, 2, 4))
        s = self.one()
        result = self.build(s)
        self.assertEqual(result, cl.Result("FAILED", "Artist/Album/Gap", s.problem))
        self.assertEqual(self.calls(), [])
        self.assertFalse(self.out.exists())

    def test_InputChangedDuringTheBuildIsFailed(self):
        files = self.song(events=False)
        real = cl.run_a3t

        def build_then_touch(argv):
            answer = real(argv)
            if argv[1] == "build":
                os.utime(files[3], ns=(1, 1))
            return answer

        with mock.patch.object(cl, "run_a3t", build_then_touch):
            result = self.build(self.one())
        self.assertEqual(result.status, "FAILED")
        self.assertIn("changed during the build", result.detail)
        self.assertFalse(self.final().exists())
        self.assertEqual(self.records(), [])

    def test_OneFailedSetDoesNotStopTheRest(self):
        for name in ("Alpha", "Bad", "Zulu"):
            self.song(name=name, events=False)
        fx.make_set(self.library, FOLDER, "Gap", slots=(1, 3))
        os.environ["FAKE_A3T_BUILD_FAIL"] = "Bad"
        code, out, _ = self.run_build()
        self.assertEqual(code, 2)
        lines = out.splitlines()
        self.assertEqual([line.split(":")[0] for line in lines[:4]],
                         ["OK Artist/Album/Alpha", "FAILED Artist/Album/Bad", "FAILED Artist/Album/Gap",
                          "OK Artist/Album/Zulu"])
        self.assertIn("No space left on device", lines[1])
        self.assertIn("sets 4: ok 2, skipped 0, would build 0, failed 2", lines[4])
        self.assertTrue(self.final("Alpha").exists())
        self.assertTrue(self.final("Zulu").exists())
        self.assertFalse(self.final("Bad").exists())
        self.assertEqual([r["name"] for r in self.records()], ["Alpha", "Zulu"])


class Ledger(BuildCase):
    def test_LedgerRecordListsEveryFileToMove(self):
        files = self.song()
        analysis = files[1].with_name(files[1].stem + ".a3analysis.json")
        analysis.write_text("{}", encoding="utf-8")
        self.assertEqual(self.build(self.one()).status, "OK")
        raw = self.ledger_path.read_bytes()
        self.assertTrue(raw.endswith(b"\n"))
        self.assertEqual(raw.count(b"\n"), 1)
        record = self.records()[0]
        library_files = [files[1], files[2], files[3], files[4],
                         files[1].with_name(files[1].stem + ".a3events.json"), analysis,
                         self.library / FOLDER / "originals" / "Song.wav"]
        self.assertEqual(record["set"], "Artist/Album/Song")
        self.assertEqual((record["folder"], record["name"], record["status"], record["uuid"]),
                         (FOLDER, "Song", "OK", FAKE_UUID))
        self.assertEqual(record["a3mkv"], {"path": "Artist/Album/Song.a3mkv", "size": len(FAKE_FIXED),
                                           "sha256": hashlib.sha256(FAKE_FIXED).hexdigest()})
        self.assertEqual(record["move"], [{"path": p.relative_to(self.library).as_posix(), "size": p.stat().st_size,
                                           "sha256": sha256_of(p)} for p in library_files])

    def test_RerunSkipsAVerifiedSet(self):
        self.song()
        self.assertEqual(self.build(self.one()).status, "OK")
        result = self.build(self.one())
        self.assertEqual(result.status, "SKIPPED", result)
        self.assertEqual(len(self.calls("build")), 1)
        self.assertEqual(len(self.records()), 1)
        self.assertEqual(len(self.calls("verify")), 2)

    def test_RerunRebuildsWhenAnInputChanged(self):
        files = self.song(events=False)
        self.assertEqual(self.build(self.one()).status, "OK")
        fx.write_flac(files[2], channels=1)
        self.assertEqual(self.build(self.one()).status, "OK")
        self.assertEqual(len(self.calls("build")), 2)
        records = self.records()
        self.assertEqual(len(records), 2)
        self.assertEqual(records[1]["move"][1]["sha256"], sha256_of(files[2]))

    def test_RerunRebuildsWhenTheGridChanged(self):
        files = self.song()
        self.assertEqual(self.build(self.one()).status, "OK")
        self.entries = []
        self.add_grid(files, bpm=127.0)
        self.assertEqual(self.build(self.one()).status, "OK")
        self.assertEqual(len(self.calls("build")), 2)

    def test_RerunRebuildsWhenTheFinalFailsVerify(self):
        self.song()
        self.assertEqual(self.build(self.one()).status, "OK")
        os.environ["FAKE_A3T_VERIFY_FAIL"] = "Song.a3mkv"
        result = self.build(self.one())
        self.assertEqual(result.status, "FAILED")
        self.assertEqual(len(self.calls("build")), 2)
        self.assertEqual(self.final().read_bytes(), FAKE_FIXED)

    def test_RerunRebuildsWhenTheFinalWasReplaced(self):
        self.song()
        self.assertEqual(self.build(self.one()).status, "OK")
        self.final().write_bytes(FAKE_FIXED + b"x")
        self.assertEqual(self.build(self.one()).status, "OK")
        self.assertEqual(self.final().read_bytes(), FAKE_FIXED)

    def test_FinalWithoutARecordIsRebuilt(self):
        self.song()
        self.final().parent.mkdir(parents=True)
        self.final().write_bytes(FAKE_FIXED)
        self.assertEqual(self.build(self.one()).status, "OK")
        self.assertEqual(len(self.calls("build")), 1)

    def test_TruncatedLastLedgerLineIsTolerated(self):
        self.song(events=False)
        self.assertEqual(self.run_build()[0], 0)
        with open(self.ledger_path, "ab") as handle:
            handle.write(b'{"set": "Artist/Album/So')
        self.song(name="Next", events=False)
        code, out, err = self.run_build()
        self.assertEqual(code, 0, out + err)
        self.assertIn("SKIPPED Artist/Album/Song", out)
        self.assertIn("OK Artist/Album/Next", out)
        self.assertIn("ignored", err)
        lines = self.ledger_path.read_bytes().split(b"\n")
        self.assertEqual(json.loads(lines[2])["name"], "Next")
        self.assertEqual(lines[3], b"")

    def test_LedgerIgnoresRecordsThatAreNotOk(self):
        self.song(events=False)
        self.assertEqual(self.build(self.one()).status, "OK")
        record = dict(self.records()[0], status="FAILED")
        with open(self.ledger_path, "a", encoding="utf-8") as handle:
            handle.write(json.dumps(record) + "\n[1, 2]\n\"text\"\n")
        self.assertEqual(self.build(self.one()).status, "SKIPPED")


class BuildCli(BuildCase):
    def test_DryRunTouchesNothing(self):
        self.song()
        fx.make_set(self.library, FOLDER, "Gap", slots=(1, 3))
        before = fx.tree_state(self.root)
        code, out, _ = self.run_build("--dry-run")
        self.assertEqual(code, 2)
        self.assertIn("WOULD-BUILD Artist/Album/Song: original yes, stems 4, events 1, grid yes", out)
        self.assertIn("FAILED Artist/Album/Gap", out)
        self.assertFalse(self.out.exists())
        self.assertFalse(self.ledger_path.exists())
        self.assertEqual(self.calls("build"), [])
        after = [entry for entry in fx.tree_state(self.root) if entry[0] != self.xml.name]
        self.assertEqual(after, [entry for entry in before if entry[0] != self.xml.name])

    def test_DryRunAfterABuildSaysSkipped(self):
        self.song()
        self.assertEqual(self.run_build()[0], 0)
        before = fx.tree_state(self.out), self.ledger_path.read_bytes()
        code, out, _ = self.run_build("--dry-run")
        self.assertEqual(code, 0)
        self.assertIn("SKIPPED Artist/Album/Song", out)
        self.assertEqual((fx.tree_state(self.out), self.ledger_path.read_bytes()), before)

    def test_SetNeedsOnly(self):
        self.song()
        self.song(name="Other", events=False)
        code, _, err = self.run_build("--set", "Song")
        self.assertEqual(code, 2)
        self.assertIn("--only", err)
        self.assertFalse(self.out.exists())
        code, _, err = self.run_build("--only", FOLDER, "--set", "Nope")
        self.assertEqual(code, 2)
        self.assertIn("Nope", err)
        self.assertFalse(self.out.exists())
        code, out, err = self.run_build("--only", FOLDER, "--set", "Song")
        self.assertEqual(code, 0, out + err)
        self.assertEqual(out.splitlines()[0].split(":")[0], "OK Artist/Album/Song")
        self.assertFalse(self.final("Other").exists())

    def test_A3tMissingOrNotExecutableIsRefused(self):
        self.song()
        plain = self.root / "a3t not executable"
        plain.write_text("#!/bin/sh\n", encoding="utf-8")
        for a3t in (self.root / "no a3t here", plain, self.root):
            with self.subTest(str(a3t)):
                code, _, err = self.run_build(a3t=a3t)
                self.assertEqual(code, 2)
                self.assertIn("a3t", err)
                self.assertFalse(self.out.exists())
                self.assertFalse(self.ledger_path.exists())

    def test_OutOrLedgerInsideTheLibraryIsRefused(self):
        self.song()
        before = fx.tree_state(self.library)
        for out, ledger in ((self.library / "out", None), (self.library / FOLDER, None), (self.root, None),
                            (None, self.library / "ledger.jsonl")):
            with self.subTest(out=out, ledger=ledger):
                code, _, err = self.run_build(out=out, ledger=ledger)
                self.assertEqual(code, 2)
                self.assertIn("library", err)
                self.assertEqual(fx.tree_state(self.library), before)
        self.assertEqual(self.calls(), [])

    def test_OddNamesBuildOnOneLineEach(self):
        names = ['a\nb "q" --x', "Ünï 'it'", "-lead", ".dot"]
        for name in names:
            self.song(name=name, events=False)
        code, out, err = self.run_build()
        self.assertEqual(code, 0, out + err)
        lines = out.splitlines()
        self.assertEqual(len(lines), len(names) + 1, out)
        self.assertIn('OK Artist/Album/a\\nb "q" --x: ', out)
        for name in names:
            self.assertEqual(self.final(name).read_bytes(), FAKE_FIXED, name)
        self.assertEqual(self.leftovers(), [])
        self.assertEqual(sorted(r["name"] for r in self.records()), sorted(names))

    def test_LibraryIsReadOnlyDuringBuild(self):
        self.song(name="Good")
        self.song(name="Bad", original=False)
        self.song(name="Unverified", events=False)
        fx.make_set(self.library, FOLDER, "Gap", slots=(1, 3))
        good = self.library / FOLDER / "Good - 1 - Drums.a3analysis.json"
        good.write_text("{}", encoding="utf-8")
        self.original("Lone")
        os.environ["FAKE_A3T_BUILD_FAIL"] = "Bad"
        os.environ["FAKE_A3T_VERIFY_FAIL"] = "Unverified"
        fx.write_analysis(self.xml, self.entries)
        before = fx.tree_state(self.library)
        library = str(self.library)
        writes = []

        def inside(path):
            path = os.path.abspath(os.fsdecode(path)) if isinstance(path, (str, bytes, os.PathLike)) else ""
            return path == library or path.startswith(library + os.sep)

        def guard(real, path_args, write_check):
            def wrapper(*args, **kwargs):
                if write_check(args, kwargs) and any(inside(args[i]) for i in path_args if i < len(args)):
                    writes.append((real.__name__, args[:2]))
                return real(*args, **kwargs)
            return wrapper

        def open_writes(args, kwargs):
            mode = args[1] if len(args) > 1 else kwargs.get("mode", "r")
            return any(c in mode for c in "wax+")

        def os_open_writes(args, kwargs):
            flags = args[1] if len(args) > 1 else kwargs.get("flags", 0)
            return bool(flags & (os.O_WRONLY | os.O_RDWR | os.O_CREAT | os.O_TRUNC | os.O_APPEND))

        always = lambda args, kwargs: True  # noqa: E731
        patches = [mock.patch.object(builtins, "open", guard(builtins.open, [0], open_writes)),
                   mock.patch.object(io, "open", guard(io.open, [0], open_writes)),
                   mock.patch.object(os, "open", guard(os.open, [0], os_open_writes))]
        for name in ("rename", "replace", "remove", "unlink", "rmdir", "mkdir", "makedirs", "utime", "chmod"):
            patches.append(mock.patch.object(os, name, guard(getattr(os, name), [0, 1], always)))
        with contextlib.ExitStack() as stack:
            for patch in patches:
                stack.enter_context(patch)
            code, out, err = self.run_build()
        self.assertEqual(code, 2, out + err)
        self.assertIn("OK Artist/Album/Good", out)
        self.assertIn("FAILED Artist/Album/Bad", out)
        self.assertIn("FAILED Artist/Album/Unverified", out)
        self.assertIn("FAILED Artist/Album/Gap", out)
        self.assertEqual(writes, [])
        self.assertEqual(fx.tree_state(self.library), before)

    def test_WritesNothingIntoTheLibraryEvenWhenOutIsBesideIt(self):
        self.song(events=False)
        sibling = self.root / "my stems out"
        code, out, err = self.run_build(out=sibling)
        self.assertEqual(code, 0, out + err)
        self.assertTrue((sibling / FOLDER / "Song.a3mkv").exists())


class FlacOriginals(BuildCase):
    """Ruling 2026-11-28: a FLAC original at 44100 Hz converts like a WAV
    one; a3t writes it as 24-bit FLAC (--convert 44100/24)."""

    def flac_original(self, name="Song", extension=".flac", **kwargs):
        return fx.write_flac(self.library / FOLDER / "originals" / f"{name}{extension}", **kwargs)

    def test_FlacOriginal24And16BitPlanWithTheNote(self):
        for bits in (24, 16):
            with self.subTest(bits):
                shutil.rmtree(self.library)
                fx.make_set(self.library, FOLDER, "Song")
                original = self.flac_original(bits=bits)
                s = self.one()
                self.assertEqual(s.original, original)
                self.assertIsNone(s.problem)
                code, out, _ = self.run_cli()
                self.assertEqual(code, 0)
                self.assertIn("WOULD-BUILD Artist/Album/Song: original yes (flac), stems 4, events 0, grid no", out)

    def test_FlacOriginalExtensionCaseInsensitive(self):
        fx.make_set(self.library, FOLDER, "Song")
        original = self.flac_original(extension=".FLAC")
        s = self.one()
        self.assertEqual(s.original, original)
        self.assertIsNone(s.problem)

    def test_FlacOriginalAt48kFailsNamingTheFormat(self):
        fx.make_set(self.library, FOLDER, "Song")
        self.flac_original(rate=48000, bits=24)
        self.assertIn("the original is FLAC PCM 24-bit 48000 Hz", self.one().problem)

    def test_FlacNamedOriginalHoldingWavFails(self):
        fx.make_set(self.library, FOLDER, "Song")
        fx.write_pcm_wav(self.library / FOLDER / "originals" / "Song.flac")
        self.assertIn("the original is WAV PCM 16-bit 44100 Hz", self.one().problem)

    def test_FlacOriginalLengthMustMatchTheStems(self):
        fx.make_set(self.library, FOLDER, "Song")
        self.flac_original(frames=fx.FRAMES + 1)
        self.assertIn("track lengths differ", self.one().problem)

    def test_WavOriginalFactsUnchanged(self):
        fx.make_set(self.library, FOLDER, "Song")
        self.original("Song")
        code, out, _ = self.run_cli()
        self.assertIn("WOULD-BUILD Artist/Album/Song: original yes, stems 4, events 0, grid no", out)

    def test_FlacOriginalIsBuiltAndMoved(self):
        files = fx.make_set(self.library, FOLDER, "Song")
        original = self.flac_original(bits=24)
        self.assertEqual(self.build(self.one()).status, "OK")
        argv = self.calls("build")[0]["argv"]
        self.assertEqual(argv[1:3], ["--original", str(original)])
        moved = [entry["path"] for entry in self.records()[0]["move"]]
        self.assertEqual(moved, [f.relative_to(self.library).as_posix() for f in files.values()]
                         + ["Artist/Album/originals/Song.flac"])


class ChangedSincePlan(BuildCase):
    def assertChangedAndUnbuilt(self, result, what):
        self.assertEqual(result.status, "FAILED", result)
        self.assertIn("changed since the plan", result.detail)
        self.assertIn(what, result.detail)
        self.assertEqual(self.calls(), [])
        self.assertFalse(self.out.exists())
        self.assertEqual(self.records(), [])

    def test_UnchangedSinceThePlanBuilds(self):
        self.song()
        self.assertEqual(self.build(self.one()).status, "OK")

    def test_EventsFileCreatedAfterThePlanIsFailed(self):
        files = self.song(events=False)
        self.add_grid(files)
        s = self.one()
        fx.write_events(files[1].with_name(files[1].stem + ".a3events.json"), [fx.shot()])
        self.assertChangedAndUnbuilt(self.build(s), "events")

    def test_EventsChangedAfterThePlanIsFailed(self):
        files = self.song()
        s = self.one()
        fx.write_events(files[1].with_name(files[1].stem + ".a3events.json"), [fx.shot(2, 48.0)])
        self.assertChangedAndUnbuilt(self.build(s), "events")

    def test_AnalysisFileCreatedAfterThePlanIsFailed(self):
        files = self.song(events=False)
        s = self.one()
        files[1].with_name(files[1].stem + ".a3analysis.json").write_text("{}", encoding="utf-8")
        self.assertChangedAndUnbuilt(self.build(s), "analysis file")

    def test_StemReplacedBy48kAfterThePlanIsFailed(self):
        files = self.song(events=False)
        s = self.one()
        fx.write_flac(files[2], rate=48000)
        self.assertChangedAndUnbuilt(self.build(s), "48000 Hz")

    def test_OriginalRemovedAfterThePlanIsFailed(self):
        self.song(events=False)
        s = self.one()
        (self.library / FOLDER / "originals" / "Song.wav").rename(self.root / "Song.wav")
        self.assertChangedAndUnbuilt(self.build(s), "original")

    def test_EventsEditedDuringTheBuildIsFailed(self):
        files = self.song()
        events = files[1].with_name(files[1].stem + ".a3events.json")
        real = cl.run_a3t

        def build_then_edit(argv):
            answer = real(argv)
            if argv[1] == "build":
                before = events.stat()
                events.write_bytes(events.read_bytes().replace(b'"123"', b'"456"'))
                os.utime(events, ns=(before.st_atime_ns, before.st_mtime_ns))
            return answer

        with mock.patch.object(cl, "run_a3t", build_then_edit):
            result = self.build(self.one())
        self.assertEqual(result.status, "FAILED", result)
        self.assertIn("changed during the build", result.detail)
        self.assertFalse(self.final().exists())
        self.assertEqual(self.records(), [])


class OutputSafety(BuildCase):
    def test_OutThroughALinkInTheLibraryBuildsAtTheRealPlace(self):
        self.song(events=False)
        elsewhere = self.root / "elsewhere" / "deep"
        elsewhere.mkdir(parents=True)
        (self.library / "link").symlink_to(elsewhere, target_is_directory=True)
        before = fx.tree_state(self.library)
        code, out, err = self.run_build(out=f"{self.library}/link/../x")
        self.assertEqual(code, 0, out + err)
        self.assertEqual(fx.tree_state(self.library), before)
        self.assertFalse((self.library / "x").exists())
        self.assertEqual((self.root / "elsewhere" / "x" / FOLDER / "Song.a3mkv").read_bytes(), FAKE_FIXED)

    def test_OutThroughALinkBackIntoTheLibraryIsRefused(self):
        self.song(events=False)
        (self.root / "door").symlink_to(self.library, target_is_directory=True)
        before = fx.tree_state(self.library)
        code, _, err = self.run_build(out=self.root / "door" / "out")
        self.assertEqual(code, 2)
        self.assertIn("library", err)
        self.assertEqual(fx.tree_state(self.library), before)

    def test_MetaLinkIsReplacedNotFollowed(self):
        files = self.song()
        s = self.one()
        (self.out / FOLDER).mkdir(parents=True)
        link = self.out / FOLDER / ".Song.meta.json"
        link.symlink_to(files[1])
        before = fx.tree_state(self.library)
        self.assertEqual(self.build(s).status, "OK")
        self.assertEqual(fx.tree_state(self.library), before)
        self.assertFalse(os.path.lexists(link))

    def test_OutFolderLinkIntoTheLibraryIsRefused(self):
        self.song()
        s = self.one()
        self.out.mkdir()
        (self.out / "Artist").symlink_to(self.library / "Artist", target_is_directory=True)
        before = fx.tree_state(self.library)
        result = self.build(s)
        self.assertEqual(result.status, "FAILED", result)
        self.assertIn("symbolic link", result.detail)
        self.assertEqual(self.calls("build"), [])
        self.assertEqual(fx.tree_state(self.library), before)

    def test_LedgerIgnoresRecordsWithoutStringNames(self):
        self.song(events=False)
        self.ledger_path.write_text('{"status": "OK", "folder": 1, "name": ["x"]}\n'
                                    '{"status": "OK", "folder": null, "name": "Song"}\n', encoding="utf-8")
        self.assertEqual(self.build(self.one()).status, "OK")

    def test_CreatingTheLedgerSyncsItsFolder(self):
        self.song(events=False)
        synced = []
        real = cl._fsync_path
        with mock.patch.object(cl, "_fsync_path", lambda p: (synced.append(Path(p)), real(p))):
            self.assertEqual(self.build(self.one()).status, "OK")
        self.assertIn(self.ledger_path.parent, synced)

    def test_SigtermRemovesTheBuildsOwnFiles(self):
        self.song(events=False)
        fx.write_analysis(self.xml, self.entries)
        environment = dict(os.environ, FAKE_A3T_BUILD_SLEEP="Song")
        process = subprocess.Popen([sys.executable, str(REPO / "tools" / "stemdeck-convert-library"), "build",
                                    "--library", str(self.library), "--out", str(self.out),
                                    "--analysis-xml", str(self.xml), "--a3t", str(FAKE_A3T),
                                    "--ledger", str(self.ledger_path)],
                                   env=environment, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.addCleanup(lambda: process.poll() is None and process.kill())
        partial = self.out / FOLDER / "Song.a3mkv.partial"
        for _ in range(400):
            if partial.exists() or process.poll() is not None:
                break
            try:
                process.wait(timeout=0.05)
            except subprocess.TimeoutExpired:
                pass
        self.assertTrue(partial.exists())
        process.send_signal(signal.SIGTERM)
        _, err = process.communicate(timeout=20)
        self.assertEqual(process.returncode, 2, err)
        self.assertIn(b"interrupted", err)
        self.assertEqual(self.leftovers(), [])
        self.assertFalse(self.final().exists())


# --- the real a3t -----------------------------------------------------------

A3T_CLI = os.environ.get("A3T_CLI")


def ffmpeg(*args):
    subprocess.run(["ffmpeg", "-nostdin", "-loglevel", "error", "-y", *args], check=True)


@unittest.skipUnless(A3T_CLI and shutil.which("ffmpeg"), "needs A3T_CLI and ffmpeg")
class RealA3t(BuildCase):
    def sine(self, path, frequency, codec):
        path.parent.mkdir(parents=True, exist_ok=True)
        ffmpeg("-f", "lavfi", "-i", f"sine=frequency={frequency}:duration=1:sample_rate=44100",
               "-ac", "2", *codec, str(path))
        return path

    def stems(self, name, slots):
        files = {}
        for slot in slots:
            path = self.library / FOLDER / f"{name} - {slot} - {fx.STEM_LABELS[slot - 1]}.flac"
            files[slot] = self.sine(path, 220 * slot, ["-c:a", "flac", "-sample_fmt", "s32",
                                                       "-bits_per_raw_sample", "24"])
        return files

    def info(self, path):
        done = subprocess.run([A3T_CLI, "info", str(path)], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        return done.stdout

    def test_BuildsFromWav24StemsBitExact(self):
        files = {}
        for slot in (1, 2):
            path = self.library / FOLDER / f"Wavy - {slot} - {fx.STEM_LABELS[slot - 1]}.wav"
            files[slot] = self.sine(path, 220 * slot, ["-c:a", "pcm_s24le"])
        code, out, err = self.run_build(a3t=A3T_CLI)
        print("\n--- wav build ---\n" + out + err, end="")
        self.assertEqual(code, 0, out + err)
        info = self.info(self.final("Wavy"))
        self.assertIn("tracks: 3\n", info)
        self.assertIn("stems: 2\n", info)
        self.assertIn("original: none\n", info)

        def samples(path, stream):
            done = subprocess.run(["ffmpeg", "-nostdin", "-loglevel", "error", "-i", str(path), "-map", stream,
                                   "-f", "s24le", "-c:a", "pcm_s24le", "-"], capture_output=True, check=True)
            return done.stdout

        source, built = samples(files[1], "0:a:0"), samples(self.final("Wavy"), "0:a:1")
        print(f"stem 1: {len(source)} bytes source, {len(built)} bytes decoded, "
              f"md5 {hashlib.md5(source).hexdigest()} / {hashlib.md5(built).hexdigest()}")
        self.assertGreater(len(source), 0)
        self.assertEqual(hashlib.md5(built).hexdigest(), hashlib.md5(source).hexdigest())

    def test_BuildsWithAFlacOriginalBitExact(self):
        files = self.stems("Flacky", (1, 2))
        original = self.sine(self.library / FOLDER / "originals" / "Flacky.flac", 330,
                             ["-c:a", "flac", "-sample_fmt", "s32", "-bits_per_raw_sample", "24"])
        code, out, err = self.run_build(a3t=A3T_CLI)
        print("\n--- flac original build ---\n" + out + err, end="")
        self.assertEqual(code, 0, out + err)
        info = self.info(self.final("Flacky"))
        self.assertIn("tracks: 3\n", info)
        self.assertIn("stems: 2\n", info)
        self.assertIn("original: yes\n", info)

        def samples(path, stream):
            done = subprocess.run(["ffmpeg", "-nostdin", "-loglevel", "error", "-i", str(path), "-map", stream,
                                   "-f", "s24le", "-c:a", "pcm_s24le", "-"], capture_output=True, check=True)
            return done.stdout

        source, built = samples(original, "0:a:0"), samples(self.final("Flacky"), "0:a:0")
        print(f"original: {len(source)} bytes source, {len(built)} bytes decoded, "
              f"md5 {hashlib.md5(source).hexdigest()} / {hashlib.md5(built).hexdigest()}")
        self.assertGreater(len(source), 0)
        self.assertEqual(hashlib.md5(built).hexdigest(), hashlib.md5(source).hexdigest())
        self.assertTrue(files)

    def test_BuildsRealFilesTheA3tReadsBack(self):
        name = "-Ünï 'q' set"
        files = self.stems(name, (1, 2, 3, 4))
        self.add_grid(files, bpm=126.0, first_beat=0.25)
        events = [fx.shot(1, 16.0), fx.shot(3, 32.0)]
        fx.write_events(files[1].with_name(files[1].stem + ".a3events.json"), events)
        self.sine(self.library / FOLDER / "originals" / f"{name}.wav", 330, ["-c:a", "pcm_s16le"])
        self.stems("Plain", (1, 2, 3, 4))
        self.stems("Duo", (1, 2))
        code, out, err = self.run_build(a3t=A3T_CLI)
        print("\n--- build ---\n" + out + err, end="")
        self.assertEqual(code, 0, out + err)

        full = self.info(self.final(name))
        self.assertIn("tracks: 5\n", full)
        self.assertIn("original: yes\n", full)
        document = json.loads(full[:full.index("status: ")])
        self.assertEqual(document["track"]["title"], name)
        self.assertEqual([e["beat"] for e in document["events"]], [16.0, 32.0])
        self.assertEqual(document["analysis"]["grid"]["bpm"], 126.0)
        self.assertEqual(document["analysis"]["grid"]["firstBeat"], 0.25)
        self.assertEqual(document["uuid"], next(r["uuid"] for r in self.records() if r["name"] == name))
        plain = self.info(self.final("Plain"))
        self.assertIn("tracks: 5\n", plain)
        self.assertIn("original: none\n", plain)
        self.assertIn("tracks: 3\n", self.info(self.final("Duo")))

        code, out, err = self.run_build(a3t=A3T_CLI)
        print("--- rerun ---\n" + out + err, end="")
        self.assertEqual(code, 0, out + err)
        self.assertEqual(out.count("SKIPPED "), 3, out)


if __name__ == "__main__":
    unittest.main()
