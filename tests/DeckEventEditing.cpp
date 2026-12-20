// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "EventListGolden.h"
#include "EventRecorder.h"
#include "StemEvents.h"

#include <algorithm>

#include <array>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <vector>

// Characterization of the deck's event editing as it is (plan 11, stage 1):
// what EventRecorder.cpp, a3-analysis's StemEvents and its tests do not pin
// yet. A later shared editor core must keep every line of this green.
namespace
{
using motionlite::Shape;
using stemevents::Event;
using stemevents::EventList;
using stemevents::Origin;
using stemevents::Shot;
using stemevents::ShotKey;
using stemevents::eventAtPlayhead;
using stemevents::eventForPress;

constexpr double infinity = std::numeric_limits<double>::infinity();
constexpr std::array<double, 6> validLengths { 0.25, 0.5, 1.0, 2.0, 4.0, 8.0 };
constexpr std::array<Shape, 4> shapes { Shape::orbit, Shape::ping, Shape::rise, Shape::scat };

Event at (int stem, double beat, Origin origin = Origin::hand)
{
	Event e;
	e.stem = stem;
	e.beat = beat;
	e.origin = origin;
	return e;
}

double plainPress (double beatNow, bool quantize = false)
{
	return eventForPress (0, Shape::orbit, false, beatNow, 4.0, false, 0, quantize)->beat;
}

double shiftPress (double beatNow, bool quantize)
{
	return eventForPress (0, Shape::orbit, true, beatNow, 4.0, false, 0, quantize)->beat;
}

double pausedPress (double beatPlayhead, bool quantize)
{
	return eventAtPlayhead (0, Shape::orbit, beatPlayhead, 4.0, false, 0, quantize)->beat;
}
}

//==============================================================================
// eventForPress / eventAtPlayhead

TEST (DeckEventEditing, APlainPressWaitsForTheNextBarLineAroundEveryBarLine)
{
	for (const double bar : { -8.0, -4.0, 0.0, 4.0, 8.0, 64.0 })
		for (const bool quantize : { false, true })
		{
			EXPECT_DOUBLE_EQ (plainPress (bar - 1e-9, quantize), bar) << "a hair before bar " << bar;
			EXPECT_DOUBLE_EQ (plainPress (bar, quantize), bar + 4.0) << "exactly on bar " << bar << ": the next one";
			EXPECT_DOUBLE_EQ (plainPress (bar + 1e-9, quantize), bar + 4.0) << "a hair after bar " << bar;
			EXPECT_DOUBLE_EQ (plainPress (bar + 3.999, quantize), bar + 4.0);
			EXPECT_DOUBLE_EQ (plainPress (bar + 2.5, quantize), bar + 4.0) << "quantize never snaps a plain press";
		}
}

TEST (DeckEventEditing, AShiftPressOnABarLineStaysOnIt)
{
	EXPECT_DOUBLE_EQ (shiftPress (8.0, false), 8.0);
	EXPECT_DOUBLE_EQ (shiftPress (8.0, true), 8.0);
	EXPECT_DOUBLE_EQ (shiftPress (-4.0, true), -4.0);
}

TEST (DeckEventEditing, QuantizeRoundsAHalfBeatAwayFromZero)
{
	EXPECT_DOUBLE_EQ (shiftPress (9.5, true), 10.0);
	EXPECT_DOUBLE_EQ (shiftPress (10.5, true), 11.0) << "not to even";
	EXPECT_DOUBLE_EQ (shiftPress (-0.5, true), -1.0);
	EXPECT_DOUBLE_EQ (shiftPress (-1.5, true), -2.0);
	EXPECT_DOUBLE_EQ (shiftPress (9.5, false), 9.5) << "off: the beat as it is";
	EXPECT_DOUBLE_EQ (pausedPress (2.5, true), 3.0);
	EXPECT_DOUBLE_EQ (pausedPress (-2.5, true), -3.0);
	EXPECT_DOUBLE_EQ (pausedPress (2.5, false), 2.5);
}

TEST (DeckEventEditing, AnInfiniteBeatIsNoGridToo)
{
	for (const double beat : { infinity, -infinity })
	{
		for (const bool shift : { false, true })
			for (const bool quantize : { false, true })
				EXPECT_FALSE (eventForPress (0, Shape::orbit, shift, beat, 4.0, false, 0, quantize).has_value());
		EXPECT_FALSE (eventAtPlayhead (0, Shape::orbit, beat, 4.0, false, 0, true).has_value());
		EXPECT_FALSE (eventAtPlayhead (0, Shape::orbit, beat, 4.0, false, 0, false).has_value());
	}
}

TEST (DeckEventEditing, EveryShapeLengthAndSpeedIsKeptAsThePressPlaysIt)
{
	for (const auto shape : shapes)
		for (const auto length : validLengths)
			for (const auto speed : a3t::allNoteValues())
			{
				const auto live = eventForPress (2, shape, false, 5.0, length, true, 99, true, speed);
				const auto paused = eventAtPlayhead (2, shape, 5.0, length, true, 99, true, speed);
				for (const auto& e : { live, paused })
				{
					ASSERT_TRUE (e.has_value());
					EXPECT_EQ (e->shape, shape);
					EXPECT_DOUBLE_EQ (e->lengthBars, length);
					EXPECT_EQ (e->speed, speed);
					EXPECT_TRUE (e->reversed);
					EXPECT_EQ (e->seed, 99u);
					EXPECT_EQ (e->stem, 2);
					EXPECT_TRUE (e->active);
					EXPECT_EQ (e->origin, Origin::hand);
				}
			}
	for (const double badLength : { 0.0, -1.0, 16.0, 0.125 })
		EXPECT_DOUBLE_EQ (eventForPress (0, Shape::orbit, true, 1.0, badLength, false, 0, false)->lengthBars, 4.0) << badLength;
	// No speed given: the shape's own, a lap a bar, a hop a beat.
	EXPECT_EQ (eventAtPlayhead (0, Shape::orbit, 1.0, 4.0, false, 0, false)->speed, a3t::NoteValue::oneBar);
	EXPECT_EQ (eventAtPlayhead (0, Shape::scat, 1.0, 4.0, false, 0, false)->speed, a3t::NoteValue::quarter);
	EXPECT_EQ (eventForPress (0, Shape::ping, true, 1.0, 4.0, false, 0, false)->speed, a3t::NoteValue::quarter);
}

//==============================================================================
// EventList::add

TEST (DeckEventEditing, AnOccupiedSlotIsReportedBeforeAFullList)
{
	EventList list;
	for (int i = 0; i < stemevents::maxEvents; ++i)
		ASSERT_EQ (list.add (at (i % 4, (double) (i / 4))), EventList::Add::added);
	EXPECT_EQ (list.add (at (1, 0.0)), EventList::Add::occupied) << "taken, though also full";
	EXPECT_EQ (list.add (at (1, 500.0)), EventList::Add::full);
	EXPECT_EQ ((int) list.events().size(), stemevents::maxEvents);
}

TEST (DeckEventEditing, ASlotIsAMillionthOfABeatWide)
{
	EventList list;
	ASSERT_EQ (list.add (at (0, 4.0)), EventList::Add::added);
	EXPECT_EQ (list.add (at (0, 4.0 + 0.5e-6)), EventList::Add::occupied);
	EXPECT_EQ (list.add (at (0, 4.0 - 0.5e-6)), EventList::Add::occupied);
	EXPECT_EQ (list.indexAt (0, 4.0 + 0.5e-6), 0);
	EXPECT_EQ (list.indexAt (0, 4.0 + 2e-6), -1);
	EXPECT_EQ (list.add (at (0, 4.0 + 2e-6)), EventList::Add::added) << "beyond the tolerance: another slot";
	EXPECT_EQ (list.events().size(), 2u);
}

TEST (DeckEventEditing, AddTakesTheEventAsGivenWithoutCheckingItsShot)
{
	EventList list;
	Event e = at (3, 2.0, Origin::prepared);
	e.lengthBars = 3.0;   // no such length
	e.speed = a3t::NoteValue::halfDotted;
	e.active = false;
	e.seed = 1234;
	e.reversed = true;
	e.shape = Shape::rise;
	ASSERT_EQ (list.add (e), EventList::Add::added);
	const auto& kept = list.events()[0];
	EXPECT_DOUBLE_EQ (kept.lengthBars, 3.0);
	EXPECT_EQ (kept.speed, a3t::NoteValue::halfDotted);
	EXPECT_FALSE (kept.active);
	EXPECT_EQ (kept.origin, Origin::prepared) << "an add keeps the origin it is given";
	EXPECT_EQ (kept.seed, 1234u);
	EXPECT_TRUE (kept.reversed);
	EXPECT_EQ (kept.shape, Shape::rise);
}

//==============================================================================
// nudge

TEST (DeckEventEditing, ANudgeMakesTheEventAHandOneAndKeepsTheRest)
{
	EventList list;
	Event e = at (1, 4.0, Origin::prepared);
	e.active = false;
	e.seed = 55;
	e.shape = Shape::scat;
	e.lengthBars = 0.5;
	list.add (e);
	ASSERT_TRUE (list.nudge (0, -1.0));
	const auto& moved = list.events()[0];
	EXPECT_DOUBLE_EQ (moved.beat, 3.0);
	EXPECT_EQ (moved.origin, Origin::hand);
	EXPECT_FALSE (moved.active);
	EXPECT_EQ (moved.seed, 55u);
	EXPECT_EQ (moved.shape, Shape::scat);
	EXPECT_DOUBLE_EQ (moved.lengthBars, 0.5);
}

TEST (DeckEventEditing, ARefusedNudgeLeavesThePreparedEventPrepared)
{
	EventList list;
	list.add (at (1, 4.0, Origin::prepared));
	list.add (at (1, 8.0, Origin::prepared));
	EXPECT_FALSE (list.nudge (0, 4.0));
	EXPECT_EQ (list.events()[0].origin, Origin::prepared);
	EXPECT_FALSE (list.nudge (5, 1.0));
}

TEST (DeckEventEditing, ANudgeOntoItsOwnSlotSucceedsAndMakesItAHandOne)
{
	EventList list;
	list.add (at (2, 4.0, Origin::prepared));
	EXPECT_TRUE (list.nudge (0, 0.0)) << "its own slot is not taken";
	EXPECT_EQ (list.events()[0].origin, Origin::hand);
	EXPECT_TRUE (list.nudge (0, 0.5e-6)) << "within the tolerance: still its own";
	EXPECT_NEAR (list.events()[0].beat, 4.0, 1e-6);
}

TEST (DeckEventEditing, ANudgeOntoAnotherStemsBeatSortsByStem)
{
	EventList list;
	list.add (at (1, 8.0));
	list.add (at (3, 4.0));
	list.add (at (0, 4.0));
	ASSERT_EQ (list.events()[1].stem, 3);
	ASSERT_TRUE (list.nudge (1, 4.0));   // stem 3 at 4 -> 8, beside stem 1
	ASSERT_EQ (list.events().size(), 3u);
	EXPECT_EQ (list.events()[0].stem, 0);
	EXPECT_EQ (list.events()[1].stem, 1);
	EXPECT_EQ (list.events()[2].stem, 3);
	ASSERT_TRUE (list.nudge (0, 4.0));   // stem 0 at 4 -> 8: before the others on that beat
	EXPECT_EQ (list.events()[0].stem, 0);
	EXPECT_DOUBLE_EQ (list.events()[0].beat, 8.0);
}

//==============================================================================
// setActive, setShot

TEST (DeckEventEditing, SetActiveMakesAHandOneEvenWithoutAChange)
{
	EventList list;
	list.add (at (0, 4.0, Origin::prepared));
	EXPECT_TRUE (list.setActive (0, true)) << "already active: still true";
	EXPECT_TRUE (list.events()[0].active);
	EXPECT_EQ (list.events()[0].origin, Origin::hand);
	EXPECT_TRUE (list.setActive (0, false));
	EXPECT_FALSE (list.events()[0].active);
	EXPECT_DOUBLE_EQ (list.events()[0].beat, 4.0) << "the slot stays";
}

TEST (DeckEventEditing, SetShotTakesAChangeOfAnyOneField)
{
	const Shot base;   // ORBIT, 4 bars, forward, a lap a bar
	std::vector<Shot> changes;
	for (int n = 0; n < 4; ++n)
		changes.push_back (base);
	changes[0].shape = Shape::ping;
	changes[1].lengthBars = 0.25;
	changes[2].reversed = true;
	changes[3].speed = a3t::NoteValue::sixteenthTriplet;
	for (const auto& shot : changes)
	{
		EventList list;
		list.add (at (0, 4.0, Origin::prepared));
		EXPECT_TRUE (list.setShot (0, shot));
		EXPECT_TRUE (stemevents::shotOf (list.events()[0]) == shot);
		EXPECT_EQ (list.events()[0].origin, Origin::hand);
		EXPECT_FALSE (list.setShot (0, shot)) << "the same shot again changes nothing";
	}
}

TEST (DeckEventEditing, SetShotMendsAnEventWithAnInvalidLength)
{
	EventList list;
	Event e = at (0, 4.0, Origin::prepared);
	e.lengthBars = 3.0;
	list.add (e);
	Shot shot = stemevents::shotOf (e);
	EXPECT_FALSE (list.setShot (0, shot)) << "its own invalid length is refused";
	shot.lengthBars = 4.0;
	EXPECT_TRUE (list.setShot (0, shot));
	EXPECT_DOUBLE_EQ (list.events()[0].lengthBars, 4.0);
	for (const double bad : { 0.0, 16.0, 0.125 })
	{
		shot.lengthBars = bad;
		EXPECT_FALSE (list.setShot (0, shot)) << bad;
	}
}

//==============================================================================
// indexAt, indexCovering, shownInSettings

TEST (DeckEventEditing, CoveringCountsAnInactiveEventAndTheRawLength)
{
	EventList list;
	Event off = at (1, 4.0);
	off.active = false;
	off.lengthBars = 1.0;
	list.add (off);
	EXPECT_EQ (list.indexCovering (1, 5.0), 0) << "active or not";

	Event odd = at (2, 0.0);
	odd.lengthBars = 3.0;   // as a file may carry it: twelve beats, not the default's sixteen
	list.add (odd);
	const auto oddIndex = list.indexAt (2, 0.0);
	EXPECT_EQ (list.indexCovering (2, 11.9), oddIndex);
	EXPECT_EQ (list.indexCovering (2, 12.0), -1);
}

TEST (DeckEventEditing, CoveringStartsAMillionthOfABeatEarly)
{
	EventList list;
	Event e = at (0, 8.0);
	e.lengthBars = 1.0;
	list.add (e);
	EXPECT_EQ (list.indexCovering (0, 8.0 - 0.5e-6), 0);
	EXPECT_EQ (list.indexCovering (0, 8.0 - 2e-6), -1);
}

TEST (DeckEventEditing, CoveringOnOneBeatOnlyLooksAtItsStem)
{
	EventList list;
	for (int stem = 0; stem < 4; ++stem)
	{
		Event e = at (stem, 4.0);
		e.lengthBars = 1.0;
		list.add (e);
	}
	for (int stem = 0; stem < 4; ++stem)
	{
		EXPECT_EQ (list.indexCovering (stem, 5.0), stem);
		EXPECT_EQ (list.indexAt (stem, 4.0), stem);
	}
}

TEST (DeckEventEditing, TheSettingsShowNothingForAnInfiniteBeat)
{
	EventList list;
	Event e = at (0, 4.0);
	e.active = false;
	list.add (e);
	EXPECT_EQ (stemevents::shownInSettings (list, 0, true, 6.0), 0) << "an inactive one too";
	EXPECT_EQ (stemevents::shownInSettings (list, 0, true, infinity), -1);
	EXPECT_EQ (stemevents::shownInSettings (list, 0, true, -infinity), -1);
	EXPECT_EQ (stemevents::shownInSettings (EventList {}, 0, true, 6.0), -1);
}

//==============================================================================
// afterKey: the six keys over their whole sets, and their clamps.

TEST (DeckEventEditing, TheLengthKeysWalkTheWholeLadderAndStopAtItsEnds)
{
	Shot shot;
	shot.lengthBars = 8.0;
	for (const double expected : { 4.0, 2.0, 1.0, 0.5, 0.25, 0.25, 0.25 })
	{
		shot = stemevents::afterKey (shot, ShotKey::shorter);
		EXPECT_DOUBLE_EQ (shot.lengthBars, expected);
	}
	for (const double expected : { 0.5, 1.0, 2.0, 4.0, 8.0, 8.0 })
	{
		shot = stemevents::afterKey (shot, ShotKey::longer);
		EXPECT_DOUBLE_EQ (shot.lengthBars, expected);
	}
}

TEST (DeckEventEditing, TheTempoKeysWalkTheWholeLadderAndStopAtItsEnds)
{
	using a3t::NoteValue;
	Shot shot;
	shot.speed = NoteValue::quarter;
	for (const auto expected : { NoteValue::eighth, NoteValue::sixteenth, NoteValue::thirtySecond, NoteValue::thirtySecond })
	{
		shot = stemevents::afterKey (shot, ShotKey::faster);
		EXPECT_EQ (shot.speed, expected);
	}
	for (const auto expected : { NoteValue::sixteenth, NoteValue::eighth, NoteValue::quarter, NoteValue::half, NoteValue::oneBar,
								 NoteValue::twoBars, NoteValue::fourBars, NoteValue::eightBars, NoteValue::eightBars })
	{
		shot = stemevents::afterKey (shot, ShotKey::slower);
		EXPECT_EQ (shot.speed, expected);
	}
}

TEST (DeckEventEditing, TheDirectionKeysSetRatherThanToggle)
{
	Shot shot;
	EXPECT_FALSE (stemevents::afterKey (shot, ShotKey::forward).reversed);
	shot = stemevents::afterKey (shot, ShotKey::reverse);
	EXPECT_TRUE (shot.reversed);
	EXPECT_TRUE (stemevents::afterKey (shot, ShotKey::reverse).reversed) << "a second REVERSE keeps it reversed";
}

TEST (DeckEventEditing, EachKeyChangesOnlyItsOwnField)
{
	Shot start;
	start.shape = Shape::scat;
	start.lengthBars = 1.0;
	start.reversed = false;
	start.speed = a3t::NoteValue::quarter;
	for (const auto key : { ShotKey::shorter, ShotKey::longer, ShotKey::reverse, ShotKey::forward, ShotKey::faster, ShotKey::slower })
	{
		const auto after = stemevents::afterKey (start, key);
		EXPECT_EQ (after.shape, Shape::scat);
		const bool length = key == ShotKey::shorter || key == ShotKey::longer;
		const bool direction = key == ShotKey::reverse || key == ShotKey::forward;
		const bool tempo = key == ShotKey::faster || key == ShotKey::slower;
		if (! length)
			EXPECT_DOUBLE_EQ (after.lengthBars, 1.0);
		if (! direction)
			EXPECT_FALSE (after.reversed);
		if (! tempo)
			EXPECT_EQ (after.speed, a3t::NoteValue::quarter);
	}
}

// What the keys do to a value outside their sets, as a file may bring it: the
// length is halved or doubled as it is. A triplet or dotted speed keeps its feel.
TEST (DeckEventEditing, KeysOnAnInvalidValue)
{
	Shot shot;
	shot.lengthBars = 3.0;
	EXPECT_DOUBLE_EQ (stemevents::afterKey (shot, ShotKey::shorter).lengthBars, 1.5);
	EXPECT_DOUBLE_EQ (stemevents::afterKey (shot, ShotKey::longer).lengthBars, 6.0);
	shot.speed = a3t::NoteValue::quarterDotted;
	EXPECT_EQ (stemevents::afterKey (shot, ShotKey::faster).speed, a3t::NoteValue::eighthDotted);
	EXPECT_EQ (stemevents::afterKey (shot, ShotKey::slower).speed, a3t::NoteValue::halfDotted);
}

//==============================================================================
// Golden: the fixed-seed sequence of EventListGolden.h on the deck's EventList,
// against tests/golden/event-list-ops.txt. STEMDECK_WRITE_GOLDEN=1 writes it anew.
TEST (DeckEventEditing, GoldenOperationSequence)
{
	const auto path = eventlistgolden::goldenPath (STEMDECK_TESTS_DIR);
	EventList list;
	const auto produced = eventlistgolden::runGoldenSequence (list);
	if (std::getenv ("STEMDECK_WRITE_GOLDEN") != nullptr)
	{
		std::ofstream (path, std::ios::binary) << produced;
		GTEST_SKIP() << "golden file written: " << path;
	}

	const auto expected = eventlistgolden::storedLines (path);
	ASSERT_FALSE (expected.empty()) << "no golden file at " << path << " (STEMDECK_WRITE_GOLDEN=1 writes it)";
	const auto actual = eventlistgolden::linesOf (produced);
	for (size_t i = 0; i < std::min (expected.size(), actual.size()); ++i)
		ASSERT_EQ (actual[i], expected[i]) << "first difference at line " << i + 1;
	EXPECT_EQ (actual.size(), expected.size());

	// The sequence is worth its lines only if every answer comes up.
	for (const char* answer : { "-> added", "-> occupied", "-> full", "-> true", "-> false" })
		EXPECT_NE (produced.find (answer), std::string::npos) << answer;
}
