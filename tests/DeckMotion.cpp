// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "DeckMotion.h"

#include <juce_events/juce_events.h>

#include <a3t/NoteValue.h>

#include <cmath>
#include <initializer_list>
#include <memory>
#include <vector>
// DeckMotion and its tests live in a3-analysis (tests/DeckMotion.cpp) since
// 2026-11-30. These four stayed with the deck. A forward ORBIT turns clockwise,
// azimuth falling (+90 is left), since 2026-11-18; reversed it rises.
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
	EXPECT_NEAR (plain, -90.0f, 1.0e-3f) << "forward: clockwise, a lap a bar";
	EXPECT_NEAR (turned, 90.0f, 1.0e-3f) << "the audio thread's stem turns the other way";
}

TEST_F (DeckMotionEvents, AnEventCarriesItsOwnDirection)
{
	auto reversedEvent = event (2, 1.0, Shape::orbit);
	reversedEvent.reversed = true;
	motion.setEvents ({ reversedEvent });
	advance (at (0.9));
	advance (at (1.1), oneBeatAt120);
	advance (at (2.1), oneBeatAt120);
	EXPECT_NEAR (motion.posePlayed (2).azimuth, 90.0f, 1.0e-3f) << "reversed: counter-clockwise, a lap a bar";
	EXPECT_FALSE (motion.reversed (2)) << "the stem's own setting stays";
}

// The stem's note value goes the way of its direction (2026-11-10, a note value since 2026-12-20): readable at
// once, played by the audio thread's next press.
TEST_F (DeckMotionEvents, SpeedReachesTheAudioThreadThroughTheFifo)
{
	DeckMotion plain;
	EXPECT_TRUE (motion.setSpeed (1, a3t::NoteValue::twoBars));
	EXPECT_EQ (motion.speed (1), a3t::NoteValue::twoBars);
	EXPECT_FALSE (motion.speed (0).has_value()) << "unset: each shape's own";
	EXPECT_FALSE (motion.setSpeed (4, a3t::NoteValue::half));

	for (auto* deck : { &motion, &plain })
	{
		deck->press (1, Shape::orbit, true, 1);
		deck->advance (at (0.0), oneBeatAt120, settings, played);
		deck->advance (at (1.0), oneBeatAt120, settings, played);
	}
	EXPECT_NEAR (plain.posePlayed (1).azimuth, -90.0f, 1.0e-3f) << "a lap a bar: a quarter turn a beat";
	EXPECT_NEAR (motion.posePlayed (1).azimuth, -45.0f, 1.0e-3f) << "a lap in two bars: half as far after a beat";
}

TEST_F (DeckMotionEvents, AnEventCarriesItsOwnSpeed)
{
	auto fastEvent = event (2, 1.0, Shape::orbit);
	fastEvent.speed = a3t::NoteValue::half;
	motion.setEvents ({ fastEvent });
	advance (at (0.9));
	advance (at (1.1), oneBeatAt120);
	advance (at (2.1), oneBeatAt120);
	EXPECT_NEAR (motion.posePlayed (2).azimuth, -180.0f, 1.0e-3f) << "a lap in two beats: half a turn after one";
	EXPECT_FALSE (motion.speed (2).has_value()) << "the stem's own value stays";
}

// A stem whose speed nobody set plays each shape at its own: CROSS hops once a beat (as x1 always did), ORBIT laps
// once a bar.
TEST_F (DeckMotionEvents, AStemWithoutASpeedHopsACrossEveryBeat)
{
	const auto azimuthAfter = [] (Shape shape, double beats)
	{
		DeckSpatial::Controls controls, out;
		DeckMotion deck;
		deck.press (1, shape, true, 5);
		deck.advance (at (0.0), beats * oneBeatAt120, controls, out);
		deck.advance (at (beats), 0.0, controls, out);
		return deck.posePlayed (1).azimuth;
	};
	EXPECT_EQ (azimuthAfter (Shape::ping, 1.25), azimuthAfter (Shape::ping, 1.75)) << "one place within the beat";
	EXPECT_NE (azimuthAfter (Shape::ping, 1.75), azimuthAfter (Shape::ping, 2.25)) << "the next beat, the next place";
	EXPECT_NEAR (azimuthAfter (Shape::orbit, 1.0), -90.0f, 1.0e-3f) << "a lap a bar";
}

// The point of note values (2026-12-20): a lap of the same value takes the same time whatever the shot's length.
// Before, the speed counted laps per shot and a long shot turned slower. 8 bars is the longest shot (motionlite).
TEST_F (DeckMotionEvents, AQuarterNoteOrbitLapsAsFastOnAShortAndALongShot)
{
	// The pose a block publishes is the one at its start: the third block shows the shot `beats` after it fired.
	const auto azimuthAfter = [] (double lengthBars, double beats)
	{
		DeckSpatial::Controls controls, out;
		DeckMotion deck;
		auto e = event (0, 1.0, Shape::orbit, lengthBars);
		e.speed = a3t::NoteValue::quarter;
		deck.setEvents ({ e });
		deck.advance (at (0.9), 0.0, controls, out);
		deck.advance (at (1.1), beats * oneBeatAt120, controls, out);
		deck.advance (at (1.1 + beats), 0.0, controls, out);
		return deck.posePlayed (0).azimuth;
	};
	for (const double beats : { 0.25, 0.5, 0.75 })
	{
		const auto shortShot = azimuthAfter (2.0, beats), longShot = azimuthAfter (8.0, beats);
		EXPECT_NEAR (shortShot, longShot, 1.0e-3f) << beats << " beats in";
		// A whole lap a beat at 120 bpm: a lap every half second.
		EXPECT_NEAR (std::remainder (shortShot + 360.0f * (float) beats, 360.0f), 0.0f, 1.0e-3f) << beats << " beats in";
	}
	EXPECT_DOUBLE_EQ (a3t::cycleSeconds (a3t::NoteValue::quarter, 4 * oneBeatAt120), oneBeatAt120);
}
