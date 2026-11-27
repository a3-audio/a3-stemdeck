// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "A3mkvFixture.h"
#include "TrackEvents.h"

#include <a3t/Reader.h>
#include <a3t/Sidecar.h>

#include <algorithm>
#include <vector>

// The events, grid and memory cue of an .a3mkv come from the file and its
// sidecar; whatever the rig changes goes to the sidecar, never into the file.
namespace
{
a3t::Event shot (int stem, double beat)
{
	a3t::Event e;
	e.type = a3t::EventType::shot;
	e.stem = stem;
	e.beat = beat;
	return e;
}

a3t::Event setpos (int stem, double beat, double azimuth, double elevation)
{
	a3t::Event e;
	e.type = a3t::EventType::setpos;
	e.stem = stem;
	e.beat = beat;
	e.azimuth = azimuth;
	e.elevation = elevation;
	return e;
}

// An event of a type this StemDeck does not know (a later a3-tunes wrote it).
a3t::Event unknownEvent()
{
	const auto parsed = a3t::eventFromVar (juce::JSON::parse (R"({"type":"glide","stem":2,"beat":4.0,"to":30.0})"));
	if (! parsed || parsed->type != a3t::EventType::unknown)
		throw std::runtime_error ("the library no longer reads an unknown event as unknown");
	return *parsed;
}

stemevents::Event press (int stem, double beat)
{
	stemevents::Event e;
	e.stem = stem;
	e.beat = beat;
	return e;
}

juce::MemoryBlock bytesOf (const juce::File& file)
{
	juce::MemoryBlock bytes;
	file.loadFileAsData (bytes);
	return bytes;
}

struct NoMotion
{
	std::vector<stemevents::Event> published;
	std::vector<a3tadapter::PositionEvent> positions;
	int positionPublishes = 0;
	TrackEvents::Motion sink()
	{
		return { [this] { published.clear(); positions.clear(); },
				 [this] (const std::vector<stemevents::Event>& e) { published = e; },
				 [this] (const std::vector<a3tadapter::PositionEvent>& p) { positions = p; ++positionPublishes; } };
	}
};

class TrackEventsA3mkv : public ::testing::Test
{
protected:
	juce::File track (std::vector<a3t::Event> planned, const juce::String& name = "Song.a3mkv")
	{
		a3t::A3tData data;
		data.revision = 7;
		data.events = std::move (planned);
		return withData (data, name);
	}

	juce::File withData (a3t::A3tData data, const juce::String& name = "Song.a3mkv")
	{
		const auto file = makeA3mkv (temp, name, std::move (data), 0.2);
		written = a3t::openTrack (file).data;
		return file;
	}

	// A sidecar the rig (or a3-tunes) put beside the file earlier.
	void sidecarFor (const juce::File& file, a3t::Sidecar sidecar)
	{
		ASSERT_TRUE (a3t::saveSidecar (a3t::sidecarFileFor (file), sidecar));
	}

	a3t::Sidecar sidecarOf (const juce::File& file)
	{
		const auto loaded = a3t::loadSidecar (a3t::sidecarFileFor (file));
		EXPECT_EQ (loaded.status, a3t::Status::ok);
		return loaded.sidecar;
	}

	void recordAndFlush (const stemevents::Event& e)
	{
		events.setRecording (true);
		ASSERT_EQ (events.record (e, 0.0), TrackEvents::Record::added);
		events.flush();
	}

	TempDir temp;
	a3t::A3tData written;   // the file's own data as the writer stored it
	NoMotion motion;
	TrackEvents events { motion.sink() };
};
}

TEST_F (TrackEventsA3mkv, LoadsShotsAndPositionsFromTheFile)
{
	const auto file = track ({ shot (0, 8.0), setpos (1, 16.0, -45.0, 20.0) });
	events.load (file);

	EXPECT_EQ (events.status(), stemevents::Status::ok);
	ASSERT_EQ (events.list().events().size(), 1u);
	EXPECT_EQ (events.list().events()[0].stem, 0);
	EXPECT_DOUBLE_EQ (events.list().events()[0].beat, 8.0);
	ASSERT_EQ (motion.published.size(), 1u) << "the shots reach the deck's motion";

	ASSERT_EQ (events.positions().size(), 1u);
	EXPECT_EQ (events.positions()[0].stem, 1);
	EXPECT_FLOAT_EQ (events.positions()[0].azimuth, -45.0f);
	EXPECT_FLOAT_EQ (events.positions()[0].elevation, 20.0f);

	EXPECT_EQ (events.file(), a3t::sidecarFileFor (file)) << "its events file is the sidecar";
	EXPECT_FALSE (events.note (true).has_value());
}

TEST_F (TrackEventsA3mkv, SidecarOverlaysTheFile)
{
	const auto file = track ({ shot (0, 8.0), setpos (1, 16.0, 10.0, 0.0) });
	a3t::Sidecar sidecar;
	sidecar.basedOnUuid = written.uuid;
	sidecar.basedOnRevision = written.revision;
	sidecar.events = std::vector<a3t::Event> { shot (2, 32.0), setpos (1, 16.0, 10.0, 0.0) };
	sidecarFor (file, sidecar);

	events.load (file);
	ASSERT_EQ (events.list().events().size(), 1u) << "the rig's list replaces the file's";
	EXPECT_EQ (events.list().events()[0].stem, 2);
	EXPECT_DOUBLE_EQ (events.list().events()[0].beat, 32.0);
}

// Plan 2 Task 7: the positions of the file, with its sidecar over it, reach the
// deck's motion on load, beside the shots; a recorded shot leaves them as they are.
TEST_F (TrackEventsA3mkv, PositionsReachTheDecksMotion)
{
	const auto file = track ({ shot (0, 8.0), setpos (1, 16.0, 10.0, 0.0), setpos (3, 4.0, 90.0, 30.0) });
	a3t::Sidecar sidecar;
	sidecar.basedOnUuid = written.uuid;
	sidecar.basedOnRevision = written.revision;
	sidecar.events = std::vector<a3t::Event> { shot (2, 32.0), setpos (1, 16.0, -45.0, 20.0) };
	sidecarFor (file, sidecar);

	events.load (file);
	ASSERT_EQ (motion.positions.size(), 1u) << "the sidecar's list replaces the file's";
	EXPECT_EQ (motion.positions[0].stem, 1);
	EXPECT_DOUBLE_EQ (motion.positions[0].beat, 16.0);
	EXPECT_FLOAT_EQ (motion.positions[0].azimuth, -45.0f);
	EXPECT_FLOAT_EQ (motion.positions[0].elevation, 20.0f);
	EXPECT_EQ (motion.positionPublishes, 1);

	recordAndFlush (press (0, 4.0));
	EXPECT_EQ (motion.positions.size(), 1u) << "a shot edit keeps them";

	events.unload();
	EXPECT_TRUE (motion.positions.empty()) << "newTrack takes them with the track";
}

TEST_F (TrackEventsA3mkv, RecordedShotGoesToTheSidecarNotTheFile)
{
	const auto file = track ({ shot (0, 8.0) });
	const auto before = bytesOf (file);
	events.load (file);
	recordAndFlush (press (1, 16.0));

	EXPECT_EQ (bytesOf (file), before) << "the .a3mkv is never written";
	ASSERT_TRUE (a3t::sidecarFileFor (file).existsAsFile());
	const auto sidecar = sidecarOf (file);
	EXPECT_EQ (sidecar.basedOnUuid, written.uuid);
	EXPECT_EQ (sidecar.basedOnRevision, written.revision);
	ASSERT_TRUE (sidecar.events.has_value());
	EXPECT_EQ (sidecar.events->size(), 2u);
	EXPECT_FALSE (sidecar.analysis.has_value()) << "only the section that changed";
	EXPECT_FALSE (events.note (true).has_value());
}

TEST_F (TrackEventsA3mkv, NonShotEventsInTheFileSurviveASidecarSave)
{
	const auto glide = unknownEvent();
	const auto position = setpos (1, 16.0, -30.0, 15.0);
	const auto file = track ({ shot (0, 8.0), position, glide });
	events.load (file);
	recordAndFlush (press (3, 24.0));

	const auto sidecar = sidecarOf (file);
	ASSERT_TRUE (sidecar.events.has_value());
	int positions = 0, unknowns = 0, shots = 0;
	for (const auto& e : *sidecar.events)
	{
		if (e.type == a3t::EventType::setpos)
		{
			++positions;
			EXPECT_DOUBLE_EQ (e.azimuth, -30.0);
		}
		if (e.type == a3t::EventType::unknown)
		{
			++unknowns;
			EXPECT_EQ (juce::JSON::toString (e.raw, true), juce::JSON::toString (glide.raw, true));
		}
		if (e.type == a3t::EventType::shot)
			++shots;
	}
	EXPECT_EQ (positions, 1);
	EXPECT_EQ (unknowns, 1);
	EXPECT_EQ (shots, 2);
}

TEST_F (TrackEventsA3mkv, OtherSidecarSectionsSurviveASave)
{
	const auto file = track ({ shot (0, 8.0) });
	a3t::Sidecar sidecar;
	sidecar.basedOnUuid = written.uuid;
	sidecar.basedOnRevision = written.revision;
	sidecar.trackFields.set ("rating", 4);
	auto* future = new juce::DynamicObject();
	future->setProperty ("futureKey", 42);
	sidecar.extra = juce::var (future);
	sidecarFor (file, sidecar);

	events.load (file);
	recordAndFlush (press (1, 16.0));

	const auto after = sidecarOf (file);
	EXPECT_EQ ((int) after.trackFields["rating"], 4) << "the rig's rating stays";
	EXPECT_EQ ((int) after.extra["futureKey"], 42) << "and a key this StemDeck does not know";
	ASSERT_TRUE (after.events.has_value());
	EXPECT_EQ (after.events->size(), 2u);
}

// The laptop raised the file's revision after the rig started its sidecar: the
// sidecar keeps the revision it was based on, so the merge can say both changed.
TEST_F (TrackEventsA3mkv, AnOlderSidecarKeepsTheRevisionItWasBasedOn)
{
	const auto file = track ({ shot (0, 8.0) });
	a3t::Sidecar older;
	older.basedOnUuid = written.uuid;
	older.basedOnRevision = written.revision - 2;
	older.events = std::vector<a3t::Event> { shot (2, 32.0) };
	sidecarFor (file, older);

	events.load (file);
	recordAndFlush (press (1, 16.0));
	const auto after = sidecarOf (file);
	EXPECT_EQ (after.basedOnUuid, written.uuid);
	EXPECT_EQ (after.basedOnRevision, written.revision - 2);
	ASSERT_TRUE (after.events.has_value());
	EXPECT_EQ (after.events->size(), 2u);
}

TEST_F (TrackEventsA3mkv, EmptyChangeRemovesTheSidecar)
{
	const auto file = track ({ shot (0, 8.0), setpos (1, 16.0, 5.0, 5.0) });
	events.load (file);
	recordAndFlush (press (2, 12.0));
	ASSERT_TRUE (a3t::sidecarFileFor (file).existsAsFile());

	ASSERT_TRUE (events.change ([] (stemevents::EventList& list) { return list.remove (list.indexAt (2, 12.0)); }, 1.0));
	events.flush();
	EXPECT_FALSE (a3t::sidecarFileFor (file).existsAsFile()) << "back to the file's own: nothing left to keep";
}

TEST_F (TrackEventsA3mkv, DamagedFilePlaysPlainAndIsNeverWritten)
{
	const auto file = track ({ shot (0, 8.0), setpos (1, 16.0, 5.0, 5.0) });
	patchBytes (file, "\"version\": 1", "\"version\": x");
	const auto before = bytesOf (file);
	events.load (file);

	EXPECT_EQ (events.status(), stemevents::Status::damaged);
	EXPECT_TRUE (events.list().events().empty());
	EXPECT_TRUE (events.positions().empty());
	EXPECT_FALSE (events.grid().has_value());
	recordAndFlush (press (1, 4.0));
	EXPECT_FALSE (a3t::sidecarFileFor (file).existsAsFile());
	EXPECT_EQ (bytesOf (file), before);
	ASSERT_TRUE (events.note (true).has_value());
	EXPECT_TRUE (events.note (true)->contains ("damaged"));
}

TEST_F (TrackEventsA3mkv, NewerFileLikewise)
{
	const auto file = track ({ shot (0, 8.0) });
	patchBytes (file, "\"version\": 1", "\"version\": 2");
	const auto before = bytesOf (file);
	events.load (file);

	EXPECT_EQ (events.status(), stemevents::Status::newer);
	EXPECT_TRUE (events.list().events().empty());
	recordAndFlush (press (1, 4.0));
	EXPECT_FALSE (a3t::sidecarFileFor (file).existsAsFile());
	EXPECT_EQ (bytesOf (file), before);
	ASSERT_TRUE (events.note (true).has_value());
	EXPECT_TRUE (events.note (true)->contains ("newer"));
}

TEST_F (TrackEventsA3mkv, DamagedOrNewerSidecarIsNeverOverwritten)
{
	const auto file = track ({ shot (0, 8.0) });
	const auto sidecarFile = a3t::sidecarFileFor (file);

	for (const auto& [text, status] : { std::pair<juce::String, stemevents::Status> { "{ not json", stemevents::Status::damaged },
										std::pair<juce::String, stemevents::Status> { "{\"version\": 99, \"events\": []}", stemevents::Status::newer } })
	{
		sidecarFile.replaceWithText (text);
		events.load (file);
		EXPECT_EQ (events.status(), status);
		EXPECT_EQ (events.list().events().size(), 1u) << "the file's own events still play";
		recordAndFlush (press (1, 4.0));
		EXPECT_EQ (sidecarFile.loadFileAsString(), text);
		EXPECT_TRUE (events.note (true).has_value());
		events.unload();
		EXPECT_EQ (sidecarFile.loadFileAsString(), text);
	}
}

TEST_F (TrackEventsA3mkv, ForeignSidecarIsNotAppliedNorOverwritten)
{
	const auto file = track ({ shot (0, 8.0) });
	a3t::Sidecar foreign;
	foreign.basedOnUuid = a3t::newUuid();
	foreign.basedOnRevision = 3;
	foreign.events = std::vector<a3t::Event> { shot (3, 64.0) };
	sidecarFor (file, foreign);
	const auto before = bytesOf (a3t::sidecarFileFor (file));

	events.load (file);
	ASSERT_EQ (events.list().events().size(), 1u);
	EXPECT_EQ (events.list().events()[0].stem, 0) << "another track's sidecar is not applied";
	ASSERT_TRUE (events.note (true).has_value()) << "and the strip says the edits are not kept";

	recordAndFlush (press (1, 4.0));
	EXPECT_EQ (bytesOf (a3t::sidecarFileFor (file)), before);
}

TEST_F (TrackEventsA3mkv, LooseStemSetsKeepTheV1EventsFile)
{
	const auto first = temp.dir.getChildFile ("Song_drums.flac");
	first.replaceWithText ("audio");
	events.load (first);
	EXPECT_EQ (events.file(), stemevents::fileFor (first));
	EXPECT_TRUE (events.positions().empty());
	EXPECT_FALSE (events.grid().has_value());
	EXPECT_FALSE (events.memoryCue().has_value());

	recordAndFlush (press (1, 16.0));

	// Byte for byte what the v1 writer makes of the same list.
	stemevents::EventList expected;
	expected.add (press (1, 16.0));
	const auto reference = temp.dir.getChildFile ("reference.a3events.json");
	ASSERT_TRUE (stemevents::save (reference, expected));
	EXPECT_EQ (bytesOf (stemevents::fileFor (first)), bytesOf (reference));
	EXPECT_EQ (stemevents::load (stemevents::fileFor (first)).status, stemevents::Status::ok);
}

TEST_F (TrackEventsA3mkv, GridComesFromTheFile)
{
	a3t::A3tData data;
	a3t::Grid grid;
	grid.bpm = 126.0;
	grid.firstBeat = 0.25;
	data.analysis.grid = grid;
	events.load (withData (data));

	const auto loaded = events.grid();
	ASSERT_TRUE (loaded.has_value());
	EXPECT_DOUBLE_EQ (loaded->bpm, 126.0);
	EXPECT_DOUBLE_EQ (loaded->firstBeat, 0.25);
	EXPECT_TRUE (events.keepsGrid()) << "a correction goes to the sidecar";
}

TEST_F (TrackEventsA3mkv, CorrectedGridGoesToTheSidecar)
{
	a3t::A3tData data;
	a3t::Grid grid;
	grid.bpm = 126.0;
	grid.firstBeat = 0.25;
	grid.beatsPerBar = 3;
	data.analysis.grid = grid;
	data.analysis.bpm = 126.0;
	const auto file = withData (data);
	const auto before = bytesOf (file);
	a3t::Sidecar sidecar;
	sidecar.basedOnUuid = written.uuid;
	sidecar.trackFields.set ("rating", 5);
	sidecarFor (file, sidecar);

	events.load (file);
	ASSERT_TRUE (events.correctGrid ({ 252.0, 0.1, 2, false }, 10.0));
	EXPECT_DOUBLE_EQ (events.grid()->bpm, 252.0);
	EXPECT_TRUE (events.grid()->corrected);
	EXPECT_FALSE (events.saveIfDue (10.5)) << "the same delayed save as the events";
	EXPECT_TRUE (events.saveIfDue (11.0));

	EXPECT_EQ (bytesOf (file), before);
	const auto after = sidecarOf (file);
	ASSERT_TRUE (after.analysis.has_value() && after.analysis->grid.has_value());
	EXPECT_DOUBLE_EQ (after.analysis->grid->bpm, 252.0);
	EXPECT_DOUBLE_EQ (after.analysis->grid->firstBeat, 0.1);
	EXPECT_TRUE (after.analysis->grid->corrected);
	EXPECT_EQ (after.analysis->grid->beatsPerBar, 3) << "the rest of the file's grid stays";
	EXPECT_FALSE (after.analysis->bpm.has_value()) << "only the grid changed";
	EXPECT_FALSE (after.events.has_value()) << "the events did not change";
	EXPECT_EQ ((int) after.trackFields["rating"], 5);

	// Loaded again, the correction is the grid.
	events.load (file);
	ASSERT_TRUE (events.grid().has_value());
	EXPECT_DOUBLE_EQ (events.grid()->bpm, 252.0);
	EXPECT_TRUE (events.grid()->corrected);

	// RESET: the file's own grid again, and the correction leaves the sidecar.
	ASSERT_TRUE (events.resetGrid (20.0));
	EXPECT_DOUBLE_EQ (events.grid()->bpm, 126.0);
	events.flush();
	const auto reset = sidecarOf (file);
	EXPECT_FALSE (reset.analysis.has_value());
	EXPECT_EQ ((int) reset.trackFields["rating"], 5);
}

TEST_F (TrackEventsA3mkv, ResettingTheOnlyChangeRemovesTheSidecar)
{
	a3t::A3tData data;
	data.analysis.grid = a3t::Grid {};
	data.analysis.grid->bpm = 120.0;
	const auto file = withData (data);
	events.load (file);
	ASSERT_TRUE (events.correctGrid ({ 121.0, 0.0, 2, true }, 0.0));
	events.flush();
	ASSERT_TRUE (a3t::sidecarFileFor (file).existsAsFile());
	ASSERT_TRUE (events.resetGrid (1.0));
	events.flush();
	EXPECT_FALSE (a3t::sidecarFileFor (file).existsAsFile());
}

TEST_F (TrackEventsA3mkv, ADamagedFileKeepsNoGrid)
{
	a3t::A3tData data;
	data.analysis.grid = a3t::Grid {};
	data.analysis.grid->bpm = 120.0;
	const auto file = withData (data);
	patchBytes (file, "\"version\": 1", "\"version\": x");
	events.load (file);
	EXPECT_FALSE (events.keepsGrid()) << "the analysis cache keeps its corrections, as for any set";
	EXPECT_FALSE (events.correctGrid ({ 121.0, 0.0, 2, true }, 0.0));
	events.flush();
	EXPECT_FALSE (a3t::sidecarFileFor (file).existsAsFile());
}

TEST_F (TrackEventsA3mkv, MemoryCueBecomesTheCuePoint)
{
	a3t::A3tData data;
	a3t::Cue hot, memory, later;
	hot.kind = a3t::Cue::Kind::hot;
	hot.slot = 0;
	hot.time = 0.05;
	memory.kind = a3t::Cue::Kind::memory;
	memory.time = 0.125;
	later = memory;
	later.time = 0.15;
	data.cues = { hot, later, memory };
	events.load (withData (data));
	ASSERT_TRUE (events.memoryCue().has_value());
	EXPECT_DOUBLE_EQ (*events.memoryCue(), 0.125);
}

//==============================================================================
// A v1 events file (no uuid) under the sidecar's name: the old StemDeck events
// of the same stems, adopted by the .a3mkv built from them -- unless another
// set in the folder (an NI Stems file, a loose stem) maps to the same name.

namespace
{
stemevents::EventList v1List (std::initializer_list<stemevents::Event> list)
{
	stemevents::EventList out;
	for (const auto& e : list)
		out.add (e);
	return out;
}

int countOf (const std::vector<a3t::Event>& list, a3t::EventType type)
{
	return (int) std::count_if (list.begin(), list.end(), [type] (const a3t::Event& e) { return e.type == type; });
}
}

TEST_F (TrackEventsA3mkv, V1SidecarIsAdoptedAndKeepsTheFilePositions)
{
	const auto file = track ({ shot (0, 8.0), setpos (1, 16.0, -45.0, 20.0) });
	const auto before = bytesOf (file);
	ASSERT_TRUE (stemevents::save (a3t::sidecarFileFor (file), v1List ({ press (2, 32.0) })));

	events.load (file);
	ASSERT_EQ (events.list().events().size(), 1u) << "the old events of these stems are adopted";
	EXPECT_EQ (events.list().events()[0].stem, 2);
	ASSERT_EQ (events.positions().size(), 1u) << "a v1 file knows no positions: the file's stay";
	EXPECT_FLOAT_EQ (events.positions()[0].azimuth, -45.0f);
	EXPECT_FALSE (events.note (true).has_value());

	recordAndFlush (press (3, 40.0));
	EXPECT_EQ (bytesOf (file), before);
	const auto after = sidecarOf (file);
	EXPECT_EQ (after.version, a3t::sidecarVersion);
	EXPECT_EQ (after.basedOnUuid, written.uuid);
	ASSERT_TRUE (after.events.has_value());
	EXPECT_EQ (countOf (*after.events, a3t::EventType::setpos), 1) << "the written v2 keeps the file's positions";
	EXPECT_EQ (countOf (*after.events, a3t::EventType::shot), 2);
}

// Order A: the NI set's events file was there first.
TEST_F (TrackEventsA3mkv, V1FileOfANiSiblingIsNeitherAppliedNorWritten)
{
	const auto file = track ({ shot (0, 8.0), setpos (1, 16.0, -45.0, 20.0) });
	const auto ni = temp.dir.getChildFile ("Song.stem.mp4");
	ni.replaceWithText ("audio");
	ASSERT_EQ (stemevents::fileFor (ni), a3t::sidecarFileFor (file)) << "the collision this guards against";
	ASSERT_TRUE (stemevents::save (stemevents::fileFor (ni), v1List ({ press (2, 32.0) })));
	const auto niBefore = bytesOf (stemevents::fileFor (ni));

	events.load (file);
	ASSERT_EQ (events.list().events().size(), 1u);
	EXPECT_EQ (events.list().events()[0].stem, 0) << "the NI set's events are not this track's";
	EXPECT_EQ (events.positions().size(), 1u);
	ASSERT_TRUE (events.note (true).has_value());
	EXPECT_TRUE (events.note (true)->contains ("Song.stem.mp4")) << *events.note (true);

	recordAndFlush (press (3, 40.0));
	EXPECT_EQ (bytesOf (stemevents::fileFor (ni)), niBefore);

	NoMotion niMotion;
	TrackEvents niEvents { niMotion.sink() };
	niEvents.load (ni);
	EXPECT_EQ (niEvents.status(), stemevents::Status::ok) << "the NI set still owns and edits its file";
	niEvents.setRecording (true);
	ASSERT_EQ (niEvents.record (press (1, 4.0), 0.0), TrackEvents::Record::added);
	niEvents.flush();
	EXPECT_EQ (stemevents::load (stemevents::fileFor (ni)).list.events().size(), 2u);
}

// Order B: the .a3mkv wrote its sidecar before the NI set came into the folder.
TEST_F (TrackEventsA3mkv, AnA3mkvSidecarIsNeverOverwrittenByANiSibling)
{
	const auto file = track ({ shot (0, 8.0) });
	events.load (file);
	recordAndFlush (press (1, 16.0));
	const auto sidecarBefore = bytesOf (a3t::sidecarFileFor (file));

	const auto ni = temp.dir.getChildFile ("Song.stem.mp4");
	ni.replaceWithText ("audio");
	NoMotion niMotion;
	TrackEvents niEvents { niMotion.sink() };
	niEvents.load (ni);
	EXPECT_EQ (niEvents.status(), stemevents::Status::newer) << "the NI set plays plain";
	niEvents.setRecording (true);
	niEvents.record (press (2, 4.0), 0.0);
	niEvents.flush();
	EXPECT_EQ (bytesOf (a3t::sidecarFileFor (file)), sidecarBefore);

	events.load (file);
	EXPECT_EQ (events.status(), stemevents::Status::ok) << "the sidecar names this track's uuid: still its own";
	EXPECT_EQ (events.list().events().size(), 2u);
	EXPECT_FALSE (events.note (true).has_value());
}

// The source track beside the prepared file is the normal case: with no events
// file on disk there is nothing to collide with, and the .a3mkv starts its v2
// sidecar (an NI set of that name then reads it as newer and plays plain).
TEST_F (TrackEventsA3mkv, SourceTrackBesideTheA3mkvDoesNotBlockTheFirstSidecar)
{
	for (const auto* siblingName : { "Song.mp3", "Song.flac", "Song.stem.mp4" })
	{
		TempDir dir;
		const auto file = makeA3mkv (dir, "Song.a3mkv", {}, 0.2);
		dir.dir.getChildFile (siblingName).replaceWithText ("audio");
		const auto before = bytesOf (file);

		events.load (file);
		EXPECT_FALSE (events.note (true).has_value()) << siblingName;
		recordAndFlush (press (1, 16.0));
		EXPECT_EQ (bytesOf (file), before) << siblingName;
		const auto loaded = a3t::loadSidecar (a3t::sidecarFileFor (file));
		ASSERT_EQ (loaded.status, a3t::Status::ok) << siblingName;
		EXPECT_EQ (loaded.sidecar.version, a3t::sidecarVersion);
		EXPECT_EQ (loaded.sidecar.basedOnUuid, a3t::openTrack (file).data.uuid);
		EXPECT_FALSE (events.note (true).has_value()) << siblingName;
		events.unload();
	}
}

// A v1 file the sibling writes after the .a3mkv loaded is still the sibling's at save time.
TEST_F (TrackEventsA3mkv, AV1FileOfASiblingWrittenAfterTheLoadIsNotOverwritten)
{
	const auto file = track ({ shot (0, 8.0) });
	const auto ni = temp.dir.getChildFile ("Song.stem.mp4");
	ni.replaceWithText ("audio");
	events.load (file);

	ASSERT_TRUE (stemevents::save (stemevents::fileFor (ni), v1List ({ press (2, 32.0) })));
	const auto niBefore = bytesOf (stemevents::fileFor (ni));
	recordAndFlush (press (1, 16.0));
	EXPECT_EQ (bytesOf (stemevents::fileFor (ni)), niBefore);
	ASSERT_TRUE (events.note (true).has_value()) << "not saved";
}

TEST_F (TrackEventsA3mkv, CorrectionWithoutAWritableSidecarStaysInMemory)
{
	a3t::A3tData data;
	data.analysis.grid = a3t::Grid {};
	data.analysis.grid->bpm = 126.0;
	const auto file = withData (data);
	a3t::Sidecar foreign;
	foreign.basedOnUuid = a3t::newUuid();
	foreign.trackFields.set ("rating", 1);
	sidecarFor (file, foreign);
	const auto before = bytesOf (a3t::sidecarFileFor (file));

	events.load (file);
	EXPECT_TRUE (events.keepsGrid()) << "the file's grid: never the analysis cache's business";
	ASSERT_TRUE (events.correctGrid ({ 130.0, 0.0, 2, true }, 0.0));
	EXPECT_DOUBLE_EQ (events.grid()->bpm, 130.0) << "the correction holds for this load";
	events.flush();
	EXPECT_EQ (bytesOf (a3t::sidecarFileFor (file)), before);
	EXPECT_TRUE (events.note (true).has_value());

	ASSERT_TRUE (events.resetGrid (1.0));
	EXPECT_DOUBLE_EQ (events.grid()->bpm, 126.0);
}

TEST_F (TrackEventsA3mkv, ImplausibleSidecarGridFallsBackToTheFileGrid)
{
	a3t::A3tData data;
	data.analysis.grid = a3t::Grid {};
	data.analysis.grid->bpm = 126.0;
	const auto file = withData (data);
	a3t::Sidecar sidecar;
	sidecar.basedOnUuid = written.uuid;
	a3t::Analysis analysis;
	analysis.grid = a3t::Grid {};
	analysis.grid->bpm = 1000.0;
	analysis.grid->corrected = true;
	sidecar.analysis = analysis;
	sidecarFor (file, sidecar);

	events.load (file);
	ASSERT_TRUE (events.grid().has_value()) << "no grid would start an analysis";
	EXPECT_DOUBLE_EQ (events.grid()->bpm, 126.0);
}

TEST_F (TrackEventsA3mkv, ADamagedSidecarSaysTheFileEventsPlay)
{
	const auto file = track ({ shot (0, 8.0) });
	a3t::sidecarFileFor (file).replaceWithText ("{ not json");
	events.load (file);
	ASSERT_TRUE (events.note (true).has_value());
	EXPECT_TRUE (events.note (true)->contains ("sidecar damaged")) << *events.note (true);
	EXPECT_TRUE (events.note (true)->contains ("file's own events play")) << *events.note (true);
	EXPECT_FALSE (events.note (true)->contains ("not loaded")) << *events.note (true);

	a3t::sidecarFileFor (file).replaceWithText ("{\"version\": 99, \"events\": []}");
	events.load (file);
	ASSERT_TRUE (events.note (true).has_value());
	EXPECT_TRUE (events.note (true)->contains ("sidecar from a newer")) << *events.note (true);
	EXPECT_TRUE (events.note (true)->contains ("file's own events play")) << *events.note (true);
}

TEST_F (TrackEventsA3mkv, ASaveInAReadOnlyFolderFailsOnceWithANote)
{
	const auto file = makeA3mkv (temp, "locked/Song.a3mkv", {}, 0.2);
	const auto folder = file.getParentDirectory();
	ASSERT_TRUE (folder.setReadOnly (true, false));
	const auto probe = folder.getChildFile ("probe");
	if (probe.create().wasOk())
	{
		probe.deleteFile();
		folder.setReadOnly (false, false);
		GTEST_SKIP() << "a read-only folder is still writable here (running as root?)";
	}

	events.load (file);
	recordAndFlush (press (1, 16.0));
	EXPECT_FALSE (events.hasUnsaved()) << "no retry loop";
	EXPECT_FALSE (events.saveIfDue (1.0e9));
	ASSERT_TRUE (events.note (true).has_value());
	EXPECT_TRUE (events.note (true)->contains ("not saved"));
	EXPECT_FALSE (a3t::sidecarFileFor (file).existsAsFile());
	folder.setReadOnly (false, false);
}

// A grid-only save over an adopted v1 sidecar must not leave a v2 whose
// shots-only events would hide the file's positions on the next load.
TEST_F (TrackEventsA3mkv, CorrectingTheGridOverAV1SidecarKeepsTheFilePositions)
{
	a3t::A3tData data;
	data.events = { shot (0, 8.0), setpos (1, 16.0, -45.0, 20.0) };
	data.analysis.grid = a3t::Grid {};
	data.analysis.grid->bpm = 126.0;
	const auto file = withData (data);
	ASSERT_TRUE (stemevents::save (a3t::sidecarFileFor (file), v1List ({ press (2, 32.0) })));

	events.load (file);
	ASSERT_TRUE (events.correctGrid ({ 128.0, 0.0, 2, true }, 0.0));
	events.flush();

	NoMotion fresh;
	TrackEvents again { fresh.sink() };
	again.load (file);
	ASSERT_EQ (again.positions().size(), 1u) << "the file's setpos survives the grid-only save";
	EXPECT_FLOAT_EQ (again.positions()[0].azimuth, -45.0f);
	ASSERT_EQ (again.list().events().size(), 1u);
	EXPECT_EQ (again.list().events()[0].stem, 2) << "the v1 file's shots stay";
	EXPECT_DOUBLE_EQ (again.grid()->bpm, 128.0);
}

// CONTINUE staging and the library's BPM column take what the deck takes.
TEST_F (TrackEventsA3mkv, GridOfFallsBackToTheFileGridOverAnImplausibleSidecarGrid)
{
	a3t::A3tData data;
	data.analysis.grid = a3t::Grid {};
	data.analysis.grid->bpm = 126.0;
	const auto file = withData (data);
	a3t::Sidecar sidecar;
	sidecar.basedOnUuid = written.uuid;
	a3t::Analysis analysis;
	analysis.grid = a3t::Grid {};
	analysis.grid->bpm = 1000.0;
	analysis.grid->corrected = true;
	sidecar.analysis = analysis;
	sidecarFor (file, sidecar);

	const auto staged = TrackEvents::gridOf (file);
	ASSERT_TRUE (staged.has_value());
	EXPECT_DOUBLE_EQ (staged->bpm, 126.0);
	events.load (file);
	EXPECT_DOUBLE_EQ (events.grid()->bpm, staged->bpm);
}
