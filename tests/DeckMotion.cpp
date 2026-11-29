// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "DeckMotion.h"

#include <juce_events/juce_events.h>

#include <cmath>
#include <initializer_list>
#include <memory>
#include <vector>

// A deck's prepared events fire in its audio path: DeckMotion::advance runs the
// scheduler on the clock it is given and starts each due event on its stem.
namespace
{
using motionlite::PadState;
using motionlite::Shape;

constexpr double oneBeatAt120 = 0.5;   // seconds

motionlite::Clock at (double beat)
{
	motionlite::Clock clock;
	clock.beat = beat;
	return clock;
}

motionlite::Clock looped (double beat, std::uint32_t wraps, double loopIn, double loopOut)
{
	auto clock = at (beat);
	clock.wraps = wraps;
	clock.loopBeats = std::make_pair (loopIn, loopOut);
	return clock;
}

stemevents::Event event (int stem, double beat, Shape shape, double lengthBars = 4.0)
{
	stemevents::Event e;
	e.stem = stem;
	e.beat = beat;
	e.shape = shape;
	e.lengthBars = lengthBars;
	return e;
}

// The queue's and the bank's producer is the message thread: this one. No GUI.
struct MessageThreadHere
{
	MessageThreadHere() { juce::MessageManager::getInstance(); }
	~MessageThreadHere() { juce::MessageManager::deleteInstance(); }
};

class DeckMotionEvents : public ::testing::Test
{
protected:
	void advance (const motionlite::Clock& clock, double blockSeconds = 0.0)
	{
		motion.advance (clock, blockSeconds, settings, played);
	}

	MessageThreadHere messageThread;
	DeckSpatial::Controls settings, played;
	DeckMotion motion;
};
}

TEST_F (DeckMotionEvents, AnEventStartsItsStemsMotion)
{
	motion.setEvents ({ event (2, 8.0, Shape::rise) });
	advance (at (7.9));
	EXPECT_EQ (motion.stemState (2), PadState::idle);
	advance (at (8.1));
	EXPECT_EQ (motion.padState (2, Shape::rise), PadState::running) << "at its own beat, not the next bar";
}

// RISE narrows the stem on its way up: the played width follows, and is the
// home width again when the shot ends or another takes over.
TEST_F (DeckMotionEvents, ARisePlaysItsNarrowedWidthAndGivesTheHomeBack)
{
	settings.width[2] = 180.0f;
	motion.setEvents ({ event (2, 8.0, Shape::rise), event (2, 40.0, Shape::rise), event (2, 52.5, Shape::orbit) });
	advance (at (7.9));
	advance (at (8.1), 6.0 * oneBeatAt120 * 2.0);   // 12 beats on: the top
	advance (at (20.1), 4.0 * oneBeatAt120 * 2.0);
	const float top = motionlite::riseWidthFraction * 180.0f;
	EXPECT_NEAR (motion.posePlayed (2).width, top, 1e-2f);
	advance (at (24.1));
	EXPECT_FLOAT_EQ (played.width[2].load(), 180.0f) << "the shot is over";
	EXPECT_FLOAT_EQ (motion.posePlayed (2).width, 180.0f);

	advance (at (39.9));
	advance (at (40.1), 6.0 * oneBeatAt120 * 2.0);
	advance (at (52.1));
	EXPECT_NEAR (played.width[2].load(), top, 1e-2f);
	advance (at (52.6));
	EXPECT_EQ (motion.padState (2, Shape::orbit), PadState::running);
	EXPECT_FLOAT_EQ (played.width[2].load(), 180.0f) << "taken over, the width is home at once";
}

TEST_F (DeckMotionEvents, AnEventTakesOverALivePress)
{
	motion.press (0, Shape::orbit, true, 1);   // SHIFT: running at once
	advance (at (0.5));
	ASSERT_EQ (motion.padState (0, Shape::orbit), PadState::running);

	motion.setEvents ({ event (0, 1.0, Shape::ping) });
	advance (at (1.5));
	EXPECT_EQ (motion.padState (0, Shape::ping), PadState::running);
	EXPECT_EQ (motion.padState (0, Shape::orbit), PadState::idle);
}

TEST_F (DeckMotionEvents, EventsOffFiresNothing)
{
	motion.setEvents ({ event (1, 4.0, Shape::orbit), event (1, 6.0, Shape::scat) });
	motion.setEventsEnabled (false);
	EXPECT_FALSE (motion.eventsEnabled());
	advance (at (3.0));
	advance (at (5.0));
	EXPECT_EQ (motion.stemState (1), PadState::idle);

	motion.setEventsEnabled (true);
	advance (at (5.5));
	EXPECT_EQ (motion.stemState (1), PadState::idle) << "the one passed while off does not follow";
	advance (at (6.5));
	EXPECT_EQ (motion.padState (1, Shape::scat), PadState::running);
}

TEST_F (DeckMotionEvents, EventsAreForTheirOwnStemOnly)
{
	motion.setEvents ({ event (3, 2.0, Shape::orbit), event (7, 2.0, Shape::ping), event (-1, 2.0, Shape::rise) });
	advance (at (1.0));
	advance (at (3.0));
	EXPECT_EQ (motion.padState (3, Shape::orbit), PadState::running);
	for (int stem = 0; stem < 3; ++stem)
		EXPECT_EQ (motion.stemState (stem), PadState::idle) << stem;
}

TEST_F (DeckMotionEvents, TheLastDueEventOfAStemInABlockWins)
{
	motion.setEvents ({ event (0, 2.0, Shape::orbit), event (0, 2.5, Shape::rise) });
	advance (at (1.0));
	advance (at (3.0));
	EXPECT_EQ (motion.padState (0, Shape::rise), PadState::running);
}

TEST_F (DeckMotionEvents, NewTrackClearsThePreviousTracksEvents)
{
	motion.setEvents ({ event (0, 4.0, Shape::orbit) });
	advance (at (3.0));
	motion.newTrack();
	advance (at (3.5));
	advance (at (4.5));
	EXPECT_EQ (motion.stemState (0), PadState::idle);

	// The next track's first block only sets where it starts: no window from the old track's beat.
	motion.setEvents ({ event (0, 10.0, Shape::ping) });
	advance (at (9.0));
	motion.newTrack();
	motion.setEvents ({ event (0, 10.0, Shape::ping), event (0, 13.0, Shape::orbit) });
	advance (at (12.0));
	EXPECT_EQ (motion.stemState (0), PadState::idle) << "9 -> 12 spans two tracks";
	advance (at (12.5));
	EXPECT_EQ (motion.stemState (0), PadState::idle);
	advance (at (13.5));
	EXPECT_EQ (motion.padState (0, Shape::orbit), PadState::running) << "the new track's own events fire";
}

TEST_F (DeckMotionEvents, ALoopPassFiresAgain)
{
	// An event on the loop-in of a 4-beat loop: every wrap starts it afresh.
	motion.setEvents ({ event (0, 0.0, Shape::orbit) });
	advance (looped (3.0, 0, 0.0, 4.0));
	advance (looped (0.25, 1, 0.0, 4.0), oneBeatAt120);
	ASSERT_EQ (motion.padState (0, Shape::orbit), PadState::running);
	advance (looped (3.5, 1, 0.0, 4.0), 3 * oneBeatAt120);
	EXPECT_EQ (motion.progress (0), (std::pair<int, int> { 5, 16 }));

	advance (looped (0.25, 2, 0.0, 4.0));
	EXPECT_EQ (motion.progress (0), (std::pair<int, int> { 1, 16 })) << "restarted, not carried on";
}

TEST_F (DeckMotionEvents, DirectionReachesTheAudioThreadThroughTheFifo)
{
	DeckMotion forward;
	EXPECT_TRUE (motion.setReversed (1, true));
	EXPECT_TRUE (motion.reversed (1)) << "readable at once, as setLength";
	EXPECT_FALSE (motion.reversed (0));
	EXPECT_FALSE (motion.setReversed (4, true));

	for (auto* deck : { &motion, &forward })
	{
		deck->press (1, Shape::orbit, true, 1);
		deck->advance (at (0.0), oneBeatAt120, settings, played);
		deck->advance (at (1.0), oneBeatAt120, settings, played);
	}
	const auto turned = motion.posePlayed (1).azimuth, plain = forward.posePlayed (1).azimuth;
	EXPECT_NEAR (plain, 22.5f, 1.0e-3f);
	EXPECT_NEAR (turned, -22.5f, 1.0e-3f) << "the audio thread's stem turns the other way";
}

TEST_F (DeckMotionEvents, AnEventCarriesItsOwnDirection)
{
	auto reversedEvent = event (2, 1.0, Shape::orbit);
	reversedEvent.reversed = true;
	motion.setEvents ({ reversedEvent });
	advance (at (0.9));
	advance (at (1.1), oneBeatAt120);
	advance (at (2.1), oneBeatAt120);
	EXPECT_NEAR (motion.posePlayed (2).azimuth, -22.5f, 1.0e-3f);
	EXPECT_FALSE (motion.reversed (2)) << "the stem's own setting stays";
}

// The stem's tempo step goes the way of its direction (2026-11-10): readable at
// once, played by the audio thread's next press.
TEST_F (DeckMotionEvents, SpeedReachesTheAudioThreadThroughTheFifo)
{
	DeckMotion plain;
	EXPECT_TRUE (motion.setSpeed (1, 2.0));
	EXPECT_DOUBLE_EQ (motion.speed (1), 2.0);
	EXPECT_DOUBLE_EQ (motion.speed (0), 1.0);
	EXPECT_TRUE (motion.setSpeed (2, 3.0));
	EXPECT_DOUBLE_EQ (motion.speed (2), 1.0) << "only the five steps";
	EXPECT_FALSE (motion.setSpeed (4, 2.0));

	for (auto* deck : { &motion, &plain })
	{
		deck->press (1, Shape::orbit, true, 1);
		deck->advance (at (0.0), oneBeatAt120, settings, played);
		deck->advance (at (1.0), oneBeatAt120, settings, played);
	}
	EXPECT_NEAR (plain.posePlayed (1).azimuth, 22.5f, 1.0e-3f);
	EXPECT_NEAR (motion.posePlayed (1).azimuth, 45.0f, 1.0e-3f) << "two laps in the length: twice as far after a beat";
}

TEST_F (DeckMotionEvents, AnEventCarriesItsOwnSpeed)
{
	auto fastEvent = event (2, 1.0, Shape::orbit);
	fastEvent.speed = 4.0;
	motion.setEvents ({ fastEvent });
	advance (at (0.9));
	advance (at (1.1), oneBeatAt120);
	advance (at (2.1), oneBeatAt120);
	EXPECT_NEAR (motion.posePlayed (2).azimuth, 90.0f, 1.0e-3f);
	EXPECT_DOUBLE_EQ (motion.speed (2), 1.0) << "the stem's own step stays";
}

// The player's position and its seek counter are two atomics: a block may read
// the counter before the jump lands. The seek covers the next block too, so the
// jump is never read as a crossing.
TEST_F (DeckMotionEvents, ASeekStillCoversTheBlockAfterIt)
{
	motion.setEvents ({ event (0, 6.0, Shape::orbit) });
	advance (at (2.0));
	auto counted = at (2.1);   // the counter moved, the position not yet
	counted.seeks = 1;
	advance (counted);
	auto landed = at (8.0);
	landed.seeks = 1;
	advance (landed);
	EXPECT_EQ (motion.stemState (0), PadState::idle) << "2.1 -> 8 is a jump";

	motion.setEvents ({ event (0, 6.0, Shape::orbit), event (0, 8.2, Shape::ping) });
	landed.beat = 8.5;
	advance (landed);
	EXPECT_EQ (motion.padState (0, Shape::ping), PadState::running) << "from the landing on, it plays as ever";
}

TEST_F (DeckMotionEvents, PlayStartingOnAnEventsBeatFiresIt)
{
	motion.setEvents ({ event (0, 4.0, Shape::rise) });
	auto standing = at (4.0);
	standing.playing = false;
	advance (standing);
	advance (at (4.1));
	EXPECT_EQ (motion.padState (0, Shape::rise), PadState::running);
}

// CONTINUE changes the track on the audio thread; the message thread hears of
// it a timer tick later. In between, an old-track event whose beat the new
// track crosses must not fire: nothing fires until that track's events are in.
TEST_F (DeckMotionEvents, AnOldTracksEventDoesNotFireOnTheNextTrackBeforeItsEventsArrive)
{
	motion.setEvents ({ event (1, 2.0, Shape::ping) });   // the old track's
	advance (at (300.0));

	const auto nextTrack = [] (double beat)
	{
		auto clock = at (beat);
		clock.track = 1;   // handed over
		clock.seeks = 1;   // the change counts as a jump
		return clock;
	};
	advance (nextTrack (-0.5));
	advance (nextTrack (0.5), oneBeatAt120);
	advance (nextTrack (1.5), oneBeatAt120);
	advance (nextTrack (2.5), oneBeatAt120);
	EXPECT_EQ (motion.stemState (1), PadState::idle) << "the old track's beat 2 is not the new track's";

	motion.newTrack();
	motion.setEvents ({ event (3, 4.0, Shape::rise) });
	motion.trackReady (1);
	advance (nextTrack (3.5), oneBeatAt120);
	advance (nextTrack (4.5), oneBeatAt120);
	EXPECT_EQ (motion.padState (3, Shape::rise), PadState::running) << "the new track's own events fire";
	EXPECT_EQ (motion.stemState (1), PadState::idle);
}

// The gate opens only for the track it was told: events ready for an older
// track do not play on a newer one.
TEST_F (DeckMotionEvents, EventsReadyForAnOlderTrackDoNotPlayOnANewerOne)
{
	motion.setEvents ({ event (0, 4.0, Shape::orbit) });
	motion.trackReady (0);
	auto clock = at (3.5);
	clock.track = 2;
	advance (clock);
	clock.beat = 4.5;
	advance (clock);
	EXPECT_EQ (motion.stemState (0), PadState::idle);
}

// CONTINUE: the new track plays from its first frame while its events are still
// on their way (a timer tick, the file read). An event at its very start fires
// once they are in, late, instead of being lost.
TEST_F (DeckMotionEvents, ANewTracksEventAtItsStartFiresWhenItsEventsArriveLate)
{
	motion.setEvents ({ event (1, 2.0, Shape::ping) });   // the old track's
	advance (at (300.0));

	const auto nextTrack = [] (double beat)
	{
		auto clock = at (beat);
		clock.track = 1;
		clock.seeks = 1;
		return clock;
	};
	constexpr double quarterBeat = oneBeatAt120 / 4.0;
	for (double beat = -0.5; beat < 0.6; beat += 0.25)
		advance (nextTrack (beat), quarterBeat);
	EXPECT_EQ (motion.stemState (2), PadState::idle);

	motion.newTrack();
	motion.setEvents ({ event (2, 0.0, Shape::rise) });
	motion.trackReady (1);
	advance (nextTrack (0.75), quarterBeat);
	EXPECT_EQ (motion.padState (2, Shape::rise), PadState::running) << "crossed before its list was in";
	EXPECT_EQ (motion.stemState (1), PadState::idle);
}

// Auto DJ starts the incoming deck with a jump to its first beat and PLAY at
// once: the block that sees the jump has already played from there.
TEST_F (DeckMotionEvents, AJumpAndPlayOntoAnEventFiresIt)
{
	motion.setEvents ({ event (0, 0.0, Shape::orbit) });
	auto standing = at (50.0);
	standing.playing = false;
	advance (standing);

	constexpr double quarterBeat = oneBeatAt120 / 4.0;
	auto started = at (0.25);
	started.seeks = 1;
	advance (started, quarterBeat);
	started.beat = 0.5;
	advance (started, quarterBeat);
	started.beat = 0.75;
	advance (started, quarterBeat);
	EXPECT_EQ (motion.padState (0, Shape::orbit), PadState::running);
}

//==============================================================================
// An .a3mkv's setpos / resetpos (spec 6, plan D3): the stem's home is the last of
// them at or before the playhead, worked out afresh in every block.
namespace
{
a3tadapter::PositionEvent setpos (int stem, double beat, float azimuth, float elevation)
{
	a3tadapter::PositionEvent p;
	p.stem = stem;
	p.beat = beat;
	p.azimuth = azimuth;
	p.elevation = elevation;
	return p;
}

a3tadapter::PositionEvent resetpos (int stem, double beat)
{
	a3tadapter::PositionEvent p;
	p.stem = stem;
	p.beat = beat;
	p.reset = true;
	return p;
}

// A table as DeckMotion takes it; on the heap, as it is about 0.27 MiB.
std::unique_ptr<a3tadapter::PositionTable> positionsOf (std::initializer_list<a3tadapter::PositionEvent> events)
{
	auto table = std::make_unique<a3tadapter::PositionTable>();
	for (const auto& e : events)
		table->add (e, nullptr, 0);
	return table;
}

::testing::AssertionResult playsAt (const DeckMotion& motion, int stem, float azimuth, float elevation, float width)
{
	const auto pose = motion.posePlayed (stem);
	if (std::abs (pose.azimuth - azimuth) < 1.0e-3f && std::abs (pose.elevation - elevation) < 1.0e-3f
		&& std::abs (pose.width - width) < 1.0e-3f)
		return ::testing::AssertionSuccess();
	return ::testing::AssertionFailure() << "plays (" << pose.azimuth << ", " << pose.elevation << ", " << pose.width << ")";
}

class DeckMotionPositions : public DeckMotionEvents
{
protected:
	DeckMotionPositions()
	{
		for (size_t s = 0; s < (size_t) DeckMotion::stems; ++s)
		{
			settings.azimuth[s] = 10.0f * (float) s;
			settings.elevation[s] = 5.0f;
			settings.width[s] = 120.0f;
		}
	}
};
}

TEST_F (DeckMotionPositions, SetposMovesTheHomeAndResetposGivesTheSettingsBack)
{
	motion.setPositions (*positionsOf ({ setpos (1, 8.0, -45.0f, 20.0f), resetpos (1, 16.0) }));
	advance (at (7.5));
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 120.0f));
	advance (at (8.0));
	EXPECT_TRUE (playsAt (motion, 1, -45.0f, 20.0f, 120.0f)) << "on its beat, with the settings' width";
	EXPECT_FLOAT_EQ (played.azimuth[1].load(), -45.0f);
	EXPECT_FLOAT_EQ (played.elevation[1].load(), 20.0f);
	advance (at (16.0));
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 120.0f));
}

TEST_F (DeckMotionPositions, HomeAtJumpBackwardRederives)
{
	motion.setPositions (*positionsOf ({ setpos (1, 8.0, -45.0f, 20.0f), setpos (1, 16.0, 90.0f, 0.0f) }));
	advance (at (17.0));
	ASSERT_TRUE (playsAt (motion, 1, 90.0f, 0.0f, 120.0f));

	auto back = at (10.0);
	back.seeks = 1;
	advance (back);
	EXPECT_TRUE (playsAt (motion, 1, -45.0f, 20.0f, 120.0f)) << "the setpos in force at 10, not the last one played";
	back.beat = 4.0;
	back.seeks = 2;
	advance (back);
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 120.0f)) << "before any setpos: the settings home";
	back.beat = 20.0;
	back.seeks = 3;
	advance (back);
	EXPECT_TRUE (playsAt (motion, 1, 90.0f, 0.0f, 120.0f)) << "a jump forward past both";
}

TEST_F (DeckMotionPositions, PositionsAreIndependentPerStem)
{
	motion.setPositions (*positionsOf ({ setpos (0, 2.0, -90.0f, 0.0f), setpos (3, 2.0, 90.0f, 45.0f) }));
	advance (at (4.0));
	EXPECT_TRUE (playsAt (motion, 0, -90.0f, 0.0f, 120.0f));
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 120.0f));
	EXPECT_TRUE (playsAt (motion, 2, 20.0f, 5.0f, 120.0f));
	EXPECT_TRUE (playsAt (motion, 3, 90.0f, 45.0f, 120.0f));
}

// Spec 6: a setpos and a shot on one beat both apply: the shot starts and
// orbits the setpos home. (That the setpos comes first is not observable here.)
TEST_F (DeckMotionPositions, SetposAndAShotOnTheSameBeatBothApply)
{
	motion.setEvents ({ event (2, 8.0, Shape::orbit) });
	motion.setPositions (*positionsOf ({ setpos (2, 8.0, -90.0f, 20.0f) }));
	advance (at (7.9));
	advance (at (8.1), oneBeatAt120);
	EXPECT_EQ (motion.padState (2, Shape::orbit), PadState::running) << "the shot starts";
	advance (at (9.1), oneBeatAt120);
	EXPECT_NEAR (motion.posePlayed (2).azimuth, -90.0f - 22.5f, 1.0e-3f) << "orbiting the setpos home (clockwise), a beat in";
}

// The orbit's centre moves with a setpos mid-shot, as it does when the settings change.
TEST_F (DeckMotionPositions, RunningShotFollowsTheNewHome)
{
	motion.setEvents ({ event (0, 1.0, Shape::orbit) });
	motion.setPositions (*positionsOf ({ setpos (0, 1.5, 90.0f, 0.0f) }));
	advance (at (0.9));
	advance (at (1.1), oneBeatAt120);
	ASSERT_EQ (motion.padState (0, Shape::orbit), PadState::running);
	EXPECT_NEAR (motion.posePlayed (0).azimuth, 0.0f, 1.0e-3f) << "started round the settings home";
	advance (at (2.1), oneBeatAt120);
	EXPECT_EQ (motion.padState (0, Shape::orbit), PadState::running) << "the setpos does not end the shot";
	EXPECT_NEAR (motion.posePlayed (0).azimuth, 90.0f - 22.5f, 1.0e-3f) << "a beat in, clockwise round the new home";
}

TEST_F (DeckMotionPositions, NewTrackDropsTheOldTracksPositions)
{
	motion.setPositions (*positionsOf ({ setpos (0, 0.0, -45.0f, 20.0f) }));
	advance (at (1.0));
	ASSERT_TRUE (playsAt (motion, 0, -45.0f, 20.0f, 120.0f));
	motion.newTrack();
	advance (at (1.5));
	EXPECT_TRUE (playsAt (motion, 0, 0.0f, 5.0f, 120.0f));

	motion.setPositions (*positionsOf ({ setpos (0, 0.0, 30.0f, 0.0f) }));
	advance (at (2.0));
	EXPECT_TRUE (playsAt (motion, 0, 30.0f, 0.0f, 120.0f)) << "the new track's own";
}

// CONTINUE: the player holds the next track before its positions are in. The old
// track's never apply to it, and the new track's only once it is ready.
TEST_F (DeckMotionPositions, PositionsDoNotApplyBeforeTrackReady)
{
	motion.setPositions (*positionsOf ({ setpos (1, 2.0, -45.0f, 20.0f) }));   // the old track's
	advance (at (300.0));
	ASSERT_TRUE (playsAt (motion, 1, -45.0f, 20.0f, 120.0f));

	const auto nextTrack = [] (double beat)
	{
		auto clock = at (beat);
		clock.track = 1;
		clock.seeks = 1;
		return clock;
	};
	advance (nextTrack (2.5));
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 120.0f)) << "the old track's setpos at 2 is not the new track's";

	motion.newTrack();
	motion.setPositions (*positionsOf ({ setpos (1, 2.0, 60.0f, 10.0f) }));
	advance (nextTrack (3.0));
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 120.0f)) << "published, but not said ready";
	motion.trackReady (1);
	advance (nextTrack (3.5));
	EXPECT_TRUE (playsAt (motion, 1, 60.0f, 10.0f, 120.0f));
}

TEST_F (DeckMotionPositions, NoGridMeansSettingsHome)
{
	motion.setPositions (*positionsOf ({ setpos (0, 0.0, -45.0f, 20.0f) }));
	advance (motionlite::Clock {});
	EXPECT_TRUE (playsAt (motion, 0, 0.0f, 5.0f, 120.0f));
}

//==============================================================================
// Format v1.5: a setpos's path. The pose is sampled from the beat in every
// block, so a jump lands mid-path.
namespace
{
// Stem 1 from beat 8: (0, 10), at +4 (90, 10), at +8 (170, 40), then held.
std::unique_ptr<a3tadapter::PositionTable> aPath()
{
	auto table = std::make_unique<a3tadapter::PositionTable>();
	const a3tadapter::PathPoint points[] = { { 4.0, 90.0f, 10.0f }, { 8.0, 170.0f, 40.0f } };
	table->add (setpos (1, 8.0, 0.0f, 10.0f), points, 2);
	return table;
}

motionlite::Clock jumpedTo (double beat)
{
	auto clock = at (beat);
	clock.seeks = 1;
	return clock;
}
}

TEST_F (DeckMotionPositions, APathIsPlayedAcrossBlocks)
{
	motion.setPositions (*aPath());
	advance (at (7.5));
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 120.0f)) << "before it: the settings home";
	advance (at (8.0));
	EXPECT_TRUE (playsAt (motion, 1, 0.0f, 10.0f, 120.0f)) << "its start value on its beat";
	advance (at (10.0));
	EXPECT_TRUE (playsAt (motion, 1, 45.0f, 10.0f, 120.0f));
	advance (at (12.0));
	EXPECT_TRUE (playsAt (motion, 1, 90.0f, 10.0f, 120.0f));
	advance (at (14.0));
	EXPECT_TRUE (playsAt (motion, 1, 130.0f, 25.0f, 120.0f));
	advance (at (20.0));
	EXPECT_TRUE (playsAt (motion, 1, 170.0f, 40.0f, 120.0f)) << "held after its last point";
	EXPECT_FLOAT_EQ (played.azimuth[1].load(), 170.0f);
	EXPECT_TRUE (playsAt (motion, 0, 0.0f, 5.0f, 120.0f)) << "the other stems keep their settings";
}

TEST_F (DeckMotionPositions, AJumpIntoThePathSamplesThere)
{
	motion.setPositions (*aPath());
	advance (jumpedTo (14.0));
	EXPECT_TRUE (playsAt (motion, 1, 130.0f, 25.0f, 120.0f)) << "the first block, mid-path: sampled, not the start";
}

//==============================================================================
// Format v1.5: setwidth / resetwidth and their paths give the stem's width, the
// settings' width when none is in force; RISE narrows from it.
namespace
{
a3tadapter::WidthEvent setwidth (int stem, double beat, float width)
{
	a3tadapter::WidthEvent w;
	w.stem = stem;
	w.beat = beat;
	w.width = width;
	return w;
}

a3tadapter::WidthEvent resetwidth (int stem, double beat)
{
	a3tadapter::WidthEvent w;
	w.stem = stem;
	w.beat = beat;
	w.reset = true;
	return w;
}

std::unique_ptr<a3tadapter::WidthTable> widthsOf (std::initializer_list<a3tadapter::WidthEvent> events)
{
	auto table = std::make_unique<a3tadapter::WidthTable>();
	for (const auto& e : events)
		table->add (e, nullptr, 0);
	return table;
}
}

TEST_F (DeckMotionPositions, ASetwidthChangesTheWidthPlayed)
{
	auto widths = std::make_unique<a3tadapter::WidthTable>();
	const a3tadapter::WidthPoint points[] = { { 8.0, 40.0f } };
	widths->add (setwidth (1, 8.0, 360.0f), points, 1);
	motion.setWidths (*widths);
	advance (at (7.5));
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 120.0f)) << "before it: the settings width";
	advance (at (8.0));
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 360.0f)) << "its start value; the position stays the settings'";
	EXPECT_FLOAT_EQ (played.width[1].load(), 360.0f);
	advance (at (12.0));
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 200.0f)) << "along its path";
	advance (at (30.0));
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 40.0f)) << "held after its last point";
	EXPECT_TRUE (playsAt (motion, 2, 20.0f, 5.0f, 120.0f));
}

TEST_F (DeckMotionPositions, AResetwidthGivesTheSettingsWidthBack)
{
	motion.setWidths (*widthsOf ({ setwidth (1, 4.0, 30.0f), resetwidth (1, 8.0) }));
	advance (at (5.0));
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 30.0f));
	advance (at (8.0));
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 120.0f));
}

TEST_F (DeckMotionPositions, PositionAndWidthOnOneBeatAreIndependent)
{
	motion.setPositions (*positionsOf ({ setpos (3, 4.0, -60.0f, 30.0f) }));
	motion.setWidths (*widthsOf ({ setwidth (3, 4.0, 15.0f) }));
	advance (at (4.0));
	EXPECT_TRUE (playsAt (motion, 3, -60.0f, 30.0f, 15.0f));
}

// RISE narrows to a fraction of the width in force, and gives that width back.
TEST_F (DeckMotionPositions, ARiseNarrowsFromTheWidthInForce)
{
	motion.setWidths (*widthsOf ({ setwidth (2, 0.0, 200.0f) }));
	motion.setEvents ({ event (2, 8.0, Shape::rise) });
	advance (at (7.9));
	advance (at (8.1), 6.0 * oneBeatAt120 * 2.0);   // 12 beats on: the top
	advance (at (20.1), 4.0 * oneBeatAt120 * 2.0);
	EXPECT_NEAR (motion.posePlayed (2).width, motionlite::riseWidthFraction * 200.0f, 1e-2f);
	advance (at (24.1));
	EXPECT_FLOAT_EQ (played.width[2].load(), 200.0f) << "the shot is over: the event's width, not the settings'";
}

TEST_F (DeckMotionPositions, NewTrackDropsTheOldTracksWidths)
{
	motion.setWidths (*widthsOf ({ setwidth (0, 0.0, 30.0f) }));
	advance (at (1.0));
	ASSERT_TRUE (playsAt (motion, 0, 0.0f, 5.0f, 30.0f));
	motion.newTrack();
	advance (at (1.5));
	EXPECT_TRUE (playsAt (motion, 0, 0.0f, 5.0f, 120.0f));
}

TEST_F (DeckMotionPositions, WidthsDoNotApplyBeforeTrackReady)
{
	motion.newTrack();
	motion.setWidths (*widthsOf ({ setwidth (1, 0.0, 30.0f) }));
	auto clock = at (1.0);
	clock.track = 1;
	advance (clock);
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 120.0f)) << "published, but not said ready";
	motion.trackReady (1);
	clock.beat = 1.5;
	advance (clock);
	EXPECT_TRUE (playsAt (motion, 1, 10.0f, 5.0f, 30.0f));
}

TEST_F (DeckMotionPositions, NoGridMeansSettingsWidth)
{
	motion.setWidths (*widthsOf ({ setwidth (0, 0.0, 30.0f) }));
	advance (motionlite::Clock {});
	EXPECT_TRUE (playsAt (motion, 0, 0.0f, 5.0f, 120.0f));
}
