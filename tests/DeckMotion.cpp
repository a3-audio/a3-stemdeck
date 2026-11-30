// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "DeckMotion.h"

#include <juce_events/juce_events.h>

#include <cmath>
#include <initializer_list>
#include <memory>
#include <vector>
// DeckMotion and its tests live in a3-analysis (tests/DeckMotion.cpp) since
// 2026-11-30. These four stayed with the deck: they fail on the deck's runner
// and are kept as they were, same names, same failure, until they are looked at.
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
