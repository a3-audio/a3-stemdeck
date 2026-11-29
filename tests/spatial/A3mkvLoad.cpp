// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "A3mkvFixture.h"
#include "DeckHost.h"

#include <a3t/Sidecar.h>

#include <cmath>

// An .a3mkv on a deck: its grid and memory cue come from the file (spec 4,
// decisions D2 and D4); StemDeck's own analysis neither runs for it nor is
// cached; a grid corrected by hand goes to the sidecar.
namespace
{
template <typename Done>
bool dispatchUntil (Done done, int timeoutMs = 60000)
{
	const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
	while (! done())
	{
		if (juce::Time::getMillisecondCounter() > end)
			return false;
		juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
	}
	return true;
}

class A3mkvLoad : public ::testing::Test
{
protected:
	A3mkvLoad() { formats.registerBasicFormats(); }

	static a3t::A3tData withGrid (double bpm, double firstBeat)
	{
		a3t::A3tData data;
		data.analysis.grid = a3t::Grid {};
		data.analysis.grid->bpm = bpm;
		data.analysis.grid->firstBeat = firstBeat;
		return data;
	}

	StemSet setOf (const juce::File& file)
	{
		const auto sets = StemSet::scanFolder (file.getParentDirectory(), formats);
		if (sets.size() != 1 || ! sets[0].a3mkv)
			throw std::runtime_error ("the fixture is not listed as one .a3mkv set");
		return sets[0];
	}

	// Lets the analysis pool's jobs report, then stops them.
	void settle()
	{
		dispatchUntil ([] { return false; }, 300);
		pool.removeAllJobs (true, 5000);
	}

	juce::ScopedJuceInitialiser_GUI juceInitialiser;
	TempDir temp;
	TempDir cacheDir;
	juce::AudioFormatManager formats;
	AnalysisCache cache { cacheDir.dir.getChildFile ("analysis.xml") };
	juce::ThreadPool pool;
};
}

TEST_F (A3mkvLoad, GridComesFromTheFileAndNoAnalysisIsRun)
{
	const auto set = setOf (makeA3mkv (temp, "Graded.a3mkv", withGrid (126.0, 0.25), 1.0));
	{
		DeckHost host (formats, pool, cache);
		std::vector<bool> analysing;
		host.onAnalysing = [&] (bool now) { analysing.push_back (now); };

		ASSERT_EQ (host.load (set), juce::String());
		EXPECT_EQ (analysing, std::vector<bool> { false }) << "the file's grid: nothing to analyse";
		const auto grid = host.player().getBeatGrid();
		EXPECT_DOUBLE_EQ (grid.bpm, 126.0);
		EXPECT_DOUBLE_EQ (grid.firstBeat, 0.25);
		EXPECT_TRUE (host.hasGrid());
		settle();
		EXPECT_EQ (analysing, std::vector<bool> { false });
	}
}

TEST_F (A3mkvLoad, NoAnalysisCacheEntryIsWrittenForAnA3mkv)
{
	const auto set = setOf (makeA3mkv (temp, "Graded.a3mkv", withGrid (126.0, 0.25), 1.0));
	{
		DeckHost host (formats, pool, cache);
		ASSERT_EQ (host.load (set), juce::String());
		settle();
		ASSERT_TRUE (host.editGrid (GridAction::oneForward, 0.0, std::nullopt));
	}
	cache.flush();
	EXPECT_FALSE (cache.find (set).has_value()) << "neither the grid nor a correction";
	EXPECT_FALSE (AnalysisCache (cacheDir.dir.getChildFile ("analysis.xml")).find (set).has_value());
}

TEST_F (A3mkvLoad, FileWithoutGridFallsBackToAnalysis)
{
	const auto set = setOf (makeA3mkv (temp, "Plain.a3mkv", {}, 1.0));
	{
		DeckHost host (formats, pool, cache);
		std::vector<bool> analysing;
		host.onAnalysing = [&] (bool now) { analysing.push_back (now); };
		ASSERT_EQ (host.load (set), juce::String());
		EXPECT_EQ (analysing, std::vector<bool> { true }) << "no grid in the file: analysed as any set";
		EXPECT_TRUE (dispatchUntil ([&] { return analysing.size() == 2; })) << "and it reports back";
		pool.removeAllJobs (true, 5000);
	}
}

TEST_F (A3mkvLoad, CorrectedGridGoesToTheSidecar)
{
	const auto file = makeA3mkv (temp, "Graded.a3mkv", withGrid (126.0, 0.25), 1.0);
	const auto set = setOf (file);
	{
		DeckHost host (formats, pool, cache);
		ASSERT_EQ (host.load (set), juce::String());
		ASSERT_TRUE (host.editGrid (GridAction::doubleTempo, 0.0, std::nullopt));
		EXPECT_DOUBLE_EQ (host.player().getBeatGrid().bpm, 252.0);
		settle();
	}   // the deck going away writes what waits

	const auto sidecar = a3t::loadSidecar (a3t::sidecarFileFor (file));
	ASSERT_EQ (sidecar.status, a3t::Status::ok);
	ASSERT_TRUE (sidecar.sidecar.analysis.has_value() && sidecar.sidecar.analysis->grid.has_value());
	EXPECT_DOUBLE_EQ (sidecar.sidecar.analysis->grid->bpm, 252.0);
	EXPECT_TRUE (sidecar.sidecar.analysis->grid->corrected);

	DeckHost again (formats, pool, cache);
	ASSERT_EQ (again.load (set), juce::String());
	EXPECT_DOUBLE_EQ (again.player().getBeatGrid().bpm, 252.0) << "the correction is the grid next time";

	ASSERT_TRUE (again.editGrid (GridAction::reset, 0.0, std::nullopt));
	EXPECT_DOUBLE_EQ (again.player().getBeatGrid().bpm, 126.0) << "RESET: the file's own grid";
	settle();
}

TEST_F (A3mkvLoad, MemoryCueBecomesTheCuePoint)
{
	auto data = withGrid (120.0, 0.0);
	a3t::Cue hot, memory;
	hot.kind = a3t::Cue::Kind::hot;
	hot.slot = 0;
	hot.time = 0.1;
	memory.kind = a3t::Cue::Kind::memory;
	memory.time = 0.75;
	data.cues = { hot, memory };
	const auto set = setOf (makeA3mkv (temp, "Cued.a3mkv", data, 1.0));

	DeckHost host (formats, pool, cache);
	ASSERT_EQ (host.load (set), juce::String());
	EXPECT_DOUBLE_EQ (host.player().getCuePoint(), 0.75);

	// A session restored afterwards puts the DJ's own cue back over it.
	DeckSession saved;
	saved.cuePoint = 0.5;
	host.restoreTransport (saved);
	EXPECT_DOUBLE_EQ (host.player().getCuePoint(), 0.5);
	settle();
}

// D2 also when the sidecar may not be written: the correction stays in memory,
// never in StemDeck's analysis cache.
TEST_F (A3mkvLoad, CorrectionOnAnUnwritableA3mkvNeverReachesTheCache)
{
	const auto file = makeA3mkv (temp, "Graded.a3mkv", withGrid (126.0, 0.25), 1.0);
	a3t::Sidecar foreign;
	foreign.basedOnUuid = a3t::newUuid();
	foreign.trackFields.set ("rating", 2);
	ASSERT_TRUE (a3t::saveSidecar (a3t::sidecarFileFor (file), foreign));
	juce::MemoryBlock before;
	a3t::sidecarFileFor (file).loadFileAsData (before);
	const auto set = setOf (file);
	cache.store (set, { 100.0, 0.0 });   // analysed once, before the file carried a grid
	{
		DeckHost host (formats, pool, cache);
		ASSERT_EQ (host.load (set), juce::String());
		EXPECT_DOUBLE_EQ (host.player().getBeatGrid().bpm, 126.0) << "the file's grid, not the cache's";
		ASSERT_TRUE (host.editGrid (GridAction::doubleTempo, 0.0, std::nullopt));
		EXPECT_DOUBLE_EQ (host.player().getBeatGrid().bpm, 252.0);
		EXPECT_TRUE (host.eventsNote().has_value());
		settle();
	}
	cache.flush();
	ASSERT_TRUE (cache.find (set).has_value());
	EXPECT_DOUBLE_EQ (cache.find (set)->bpm, 100.0) << "the correction never reached the cache";
	juce::MemoryBlock after;
	a3t::sidecarFileFor (file).loadFileAsData (after);
	EXPECT_EQ (after, before);
}

// CONTINUE: the next .a3mkv is staged on its file grid, which comes with it at the change.
TEST_F (A3mkvLoad, ContinueStagesTheNextA3mkvOnItsFileGrid)
{
	constexpr int block = 512;
	const auto first = setOf (makeA3mkv (temp, "one/First.a3mkv", withGrid (120.0, 0.0), 0.5));
	const auto second = setOf (makeA3mkv (temp, "two/Second.a3mkv", withGrid (126.0, 0.1), 1.0));

	DeckHost host (formats, pool, cache);
	auto& deck = host.player();
	deck.prepareToPlay (block, 44100.0);
	ASSERT_EQ (host.load (first), juce::String());
	ASSERT_TRUE (dispatchUntil ([&deck] { return deck.isReady(); }));
	deck.setContinue (true);
	ASSERT_EQ (host.stageNext (second), juce::String());
	ASSERT_TRUE (dispatchUntil ([&deck] { return deck.isStagedReady(); }));

	deck.play();
	juce::AudioBuffer<float> out (StemDeckPlayer::numOutputChannels, block);
	for (int i = 0; i < (int) (0.7 * 44100.0 / block); ++i)
		deck.getNextAudioBlock (juce::AudioSourceChannelInfo (&out, 0, block));
	ASSERT_EQ (deck.handovers(), 1);
	EXPECT_DOUBLE_EQ (deck.getBeatGrid().bpm, 126.0) << "the file's grid came with the set, at the change";
	EXPECT_TRUE (host.followHandover());
	EXPECT_DOUBLE_EQ (deck.getBeatGrid().bpm, 126.0);
	settle();
}

// The whole way, headless: the file's setpos reaches the motion at load and the
// played pose of the stem changes at its beat, through the real audio path.
// (Named after the suite this file's filter picks up; DeckInstance has no player.)
TEST_F (A3mkvLoad, SetLoadsPlaysAndPublishesPositions)
{
	constexpr int block = 128;
	constexpr double rate = 44100.0;
	a3t::Event position;
	position.type = a3t::EventType::setpos;
	position.stem = 1;
	position.beat = 4.0;   // 2 s at 120 BPM
	position.azimuth = 60.0;
	position.elevation = 25.0;
	auto data = withGrid (120.0, 0.0);
	data.events = std::vector<a3t::Event> { position };
	const auto set = setOf (makeA3mkv (temp, "Placed.a3mkv", data, 4.0));

	DeckHost host (formats, pool, cache);
	ASSERT_EQ (host.createSpatial(), juce::String());
	host.prepare (rate, block);
	host.spatialPorts().settings().azimuth[1] = -10.0f;
	host.spatialPorts().settings().elevation[1] = 5.0f;
	ASSERT_EQ (host.load (set), juce::String());
	ASSERT_TRUE (dispatchUntil ([&host] { return host.player().isReady(); }));
	host.player().play();

	juce::AudioBuffer<float> spatial (outputs::channelCount(), block);
	const auto& played = host.spatialPorts().deckSpatial()->controls();
	const auto renderSeconds = [&] (double seconds)
	{
		for (int i = 0; i < (int) (seconds * rate / block); ++i)
			host.render (spatial, outputs::spatialFirstChannel (0), block);
	};

	renderSeconds (1.0);
	EXPECT_FLOAT_EQ (played.azimuth[1].load(), -10.0f) << "before beat 4: the settings' home";
	renderSeconds (1.5);   // 2.5 s: past beat 4
	EXPECT_FLOAT_EQ (played.azimuth[1].load(), 60.0f);
	EXPECT_FLOAT_EQ (played.elevation[1].load(), 25.0f);
	EXPECT_FLOAT_EQ (played.azimuth[0].load(), host.spatialPorts().settings().azimuth[0].load()) << "other stems stay home";
	settle();
}

// Format v1.5, the whole way: a setpos's path and a setwidth's path reach the
// motion at load (DeckHost wires both tables) and the played pose follows them.
namespace
{
a3t::A3tData pathAndWidth()
{
	a3t::Event position;
	position.type = a3t::EventType::setpos;
	position.stem = 1;
	position.beat = 4.0;   // 2 s at 120 BPM
	position.azimuth = 0.0;
	position.elevation = 10.0;
	position.path = { { 2.0, 90.0, 10.0 } };
	a3t::Event width;
	width.type = a3t::EventType::setwidth;
	width.stem = 2;
	width.beat = 4.0;
	width.width = 300.0;
	width.widthPath = { { 2.0, 100.0 } };
	a3t::A3tData data;
	data.analysis.grid = a3t::Grid {};
	data.analysis.grid->bpm = 120.0;
	data.analysis.grid->firstBeat = 0.0;
	data.events = std::vector<a3t::Event> { position, width };
	return data;
}

struct PlayedDeck
{
	static constexpr int block = 128;
	static constexpr double rate = 44100.0;

	PlayedDeck (juce::AudioFormatManager& formats, juce::ThreadPool& pool, AnalysisCache& cache)
		: host (formats, pool, cache)
	{
		if (host.createSpatial().isNotEmpty())
			throw std::runtime_error ("no spatial");
		host.prepare (rate, block);
		auto& settings = host.spatialPorts().settings();
		settings.azimuth[1] = -10.0f;
		settings.elevation[1] = 5.0f;
		settings.width[2] = 120.0f;
	}

	void renderSeconds (double seconds)
	{
		for (int i = 0; i < (int) (seconds * rate / block); ++i)
			host.render (spatial, outputs::spatialFirstChannel (0), block);
	}

	const DeckSpatial::Controls& played() { return host.spatialPorts().deckSpatial()->controls(); }

	DeckHost host;
	juce::AudioBuffer<float> spatial { outputs::channelCount(), block };
};
}

TEST_F (A3mkvLoad, SetPlaysItsPathAndItsWidth)
{
	const auto set = setOf (makeA3mkv (temp, "Moving.a3mkv", pathAndWidth(), 5.0));
	PlayedDeck deck (formats, pool, cache);
	ASSERT_EQ (deck.host.load (set), juce::String());
	ASSERT_TRUE (dispatchUntil ([&deck] { return deck.host.player().isReady(); }));
	deck.host.player().play();

	deck.renderSeconds (1.0);
	EXPECT_FLOAT_EQ (deck.played().azimuth[1].load(), -10.0f) << "before beat 4: the settings' home";
	EXPECT_FLOAT_EQ (deck.played().width[2].load(), 120.0f) << "before beat 4: the settings' width";
	deck.renderSeconds (1.5);   // 2.5 s: beat 5, halfway along both paths
	EXPECT_NEAR (deck.played().azimuth[1].load(), 45.0f, 3.0f);
	EXPECT_FLOAT_EQ (deck.played().elevation[1].load(), 10.0f);
	EXPECT_NEAR (deck.played().width[2].load(), 200.0f, 5.0f);
	deck.renderSeconds (1.5);   // 4 s: beat 8, past both ends
	EXPECT_FLOAT_EQ (deck.played().azimuth[1].load(), 90.0f);
	EXPECT_FLOAT_EQ (deck.played().width[2].load(), 100.0f);
	EXPECT_FLOAT_EQ (deck.played().width[1].load(), 60.0f) << "the width is per stem";
	settle();
}

// The deck shows what the file places (2026-11-29): DeckHost keeps a copy of the position and
// width tables as markers for the waveforms, one per load, beside the tables for the motion.
TEST_F (A3mkvLoad, TheDeckKeepsItsPathMarkersPerLoad)
{
	const auto set = setOf (makeA3mkv (temp, "Moving.a3mkv", pathAndWidth(), 5.0));
	PlayedDeck deck (formats, pool, cache);
	EXPECT_TRUE (deck.host.pathMarkers().empty()) << "nothing loaded";
	ASSERT_EQ (deck.host.load (set), juce::String());

	const auto& markers = deck.host.pathMarkers();
	ASSERT_EQ (markers.size(), 2u);
	EXPECT_EQ (markers[0].kind, eventmarkers::Kind::posSet);
	EXPECT_EQ (markers[0].stem, 1);
	EXPECT_DOUBLE_EQ (markers[0].beat, 4.0);
	EXPECT_DOUBLE_EQ (markers[0].pathBeats, 2.0);
	EXPECT_EQ (markers[1].kind, eventmarkers::Kind::widthSet);
	EXPECT_EQ (markers[1].stem, 2);
	EXPECT_TRUE (std::isinf (markers[1].lengthBeats)) << "the last one runs to the track's end";
	settle();
}

// A damaged a3t.json plays plain, as before format v1.5: settings home and width.
TEST_F (A3mkvLoad, ADamagedSetPlaysTheSettings)
{
	const auto file = makeA3mkv (temp, "Broken.a3mkv", pathAndWidth(), 5.0);
	patchBytes (file, "\"version\": 1", "\"version\": x");
	const auto set = setOf (file);
	PlayedDeck deck (formats, pool, cache);
	ASSERT_EQ (deck.host.load (set), juce::String());
	ASSERT_TRUE (dispatchUntil ([&deck] { return deck.host.player().isReady(); }));
	deck.host.player().play();

	deck.renderSeconds (4.0);
	EXPECT_FLOAT_EQ (deck.played().azimuth[1].load(), -10.0f);
	EXPECT_FLOAT_EQ (deck.played().elevation[1].load(), 5.0f);
	EXPECT_FLOAT_EQ (deck.played().width[2].load(), 120.0f);
	settle();
}

// A memory cue past the set's end is no cue: never handed to the player (1e300 included).
TEST_F (A3mkvLoad, AMemoryCueBeyondTheSetIsIgnored)
{
	for (const double beyond : { 5.0, 1.0e300 })
	{
		TempDir dir;
		auto data = withGrid (120.0, 0.0);
		a3t::Cue memory;
		memory.kind = a3t::Cue::Kind::memory;
		memory.time = beyond;
		data.cues = { memory };
		const auto set = setOf (makeA3mkv (dir, "Far.a3mkv", data, 1.0));

		DeckHost host (formats, pool, cache);
		ASSERT_EQ (host.load (set), juce::String());
		EXPECT_DOUBLE_EQ (host.player().getCuePoint(), 0.0) << beyond;
		settle();
	}
}
