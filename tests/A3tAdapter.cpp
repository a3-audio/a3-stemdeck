// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "A3tAdapter.h"

#include <algorithm>
#include <cmath>
#include <limits>

using namespace a3tadapter;

namespace
{
	const double notANumber = std::numeric_limits<double>::quiet_NaN();
	const double infinity = std::numeric_limits<double>::infinity();

	a3t::Event shot (int stem, double beat)
	{
		a3t::Event e;
		e.type = a3t::EventType::shot;
		e.stem = stem;
		e.beat = beat;
		return e;
	}

	a3t::Event position (int stem, double beat, double azimuth, double elevation)
	{
		a3t::Event e;
		e.type = a3t::EventType::setpos;
		e.stem = stem;
		e.beat = beat;
		e.azimuth = azimuth;
		e.elevation = elevation;
		return e;
	}

	a3t::Event unknownEvent (int stem, double beat)
	{
		a3t::Event e;
		e.type = a3t::EventType::unknown;
		e.stem = stem;
		e.beat = beat;
		e.raw = juce::JSON::parse (R"({"type":"future","stem":1,"beat":8,"colour":"red"})");
		return e;
	}

	stemevents::EventList listOf (const std::vector<stemevents::Event>& events)
	{
		stemevents::EventList list;
		for (const auto& e : events)
			list.add (e);
		return list;
	}
}

TEST (A3tAdapter, ShotsMapEveryField)
{
	auto e = shot (2, 8.5);
	e.shape = a3t::Shape::scat;
	e.bars = 2.0;
	e.reversed = true;
	e.speed = 0.5;
	e.seed = 18446744073709551615ull;
	e.active = false;
	e.origin = a3t::Origin::prepared;

	const auto shots = shotsFrom ({ e });
	ASSERT_EQ (shots.size(), 1u);
	EXPECT_EQ (shots[0].stem, 2);
	EXPECT_DOUBLE_EQ (shots[0].beat, 8.5);
	EXPECT_EQ (shots[0].shape, motionlite::Shape::scat);
	EXPECT_DOUBLE_EQ (shots[0].lengthBars, 2.0);
	EXPECT_TRUE (shots[0].reversed);
	EXPECT_DOUBLE_EQ (shots[0].speed, 0.5);
	EXPECT_EQ (shots[0].seed, 18446744073709551615ull);
	EXPECT_FALSE (shots[0].active);
	EXPECT_EQ (shots[0].origin, stemevents::Origin::prepared);
}

TEST (A3tAdapter, AllFourShapesMapByName)
{
	const a3t::Shape from[] = { a3t::Shape::orbit, a3t::Shape::ping, a3t::Shape::rise, a3t::Shape::scat };
	const motionlite::Shape to[] = { motionlite::Shape::orbit, motionlite::Shape::ping, motionlite::Shape::rise, motionlite::Shape::scat };
	for (int i = 0; i < 4; ++i)
	{
		auto e = shot (0, 1.0);
		e.shape = from[i];
		EXPECT_EQ (shotsFrom ({ e }).at (0).shape, to[i]);
	}
}

TEST (A3tAdapter, ShotsSkipOtherTypesBadStemsAndNonFiniteBeats)
{
	const auto shots = shotsFrom ({ position (0, 1.0, 10, 5), unknownEvent (1, 2.0), shot (4, 3.0), shot (-1, 3.0),
									shot (0, notANumber), shot (0, infinity), shot (3, 4.0) });
	ASSERT_EQ (shots.size(), 1u);
	EXPECT_EQ (shots[0].stem, 3);
	EXPECT_DOUBLE_EQ (shots[0].beat, 4.0);
}

TEST (A3tAdapter, InvalidBarsAndSpeedFallBack)
{
	auto a = shot (0, 1.0);
	a.bars = -3.0;
	a.speed = 3.0;
	auto b = shot (1, 1.0);
	b.bars = notANumber;
	b.speed = notANumber;
	const auto shots = shotsFrom ({ a, b });
	ASSERT_EQ (shots.size(), 2u);
	EXPECT_DOUBLE_EQ (shots[0].lengthBars, 4.0);
	EXPECT_DOUBLE_EQ (shots[0].speed, 1.0);
	EXPECT_DOUBLE_EQ (shots[1].lengthBars, 4.0);
	EXPECT_DOUBLE_EQ (shots[1].speed, 1.0);
}

TEST (A3tAdapter, ShotsAreSortedByBeatThenStem)
{
	const auto shots = shotsFrom ({ shot (2, 8.0), shot (1, 4.0), shot (0, 8.0), shot (3, 0.0) });
	ASSERT_EQ (shots.size(), 4u);
	EXPECT_EQ (shots[0].stem, 3);
	EXPECT_EQ (shots[1].stem, 1);
	EXPECT_EQ (shots[2].stem, 0);
	EXPECT_EQ (shots[3].stem, 2);
}

TEST (A3tAdapter, ShotsAreCappedAtTheListLimit)
{
	std::vector<a3t::Event> events;
	for (int i = 0; i < stemevents::maxEvents + 10; ++i)
		events.push_back (shot (i % 4, (double) i));
	EXPECT_EQ ((int) shotsFrom (events).size(), stemevents::maxEvents);
}

TEST (A3tAdapter, PositionsMapAndSortByStemThenBeat)
{
	auto reset = position (1, 2.0, 0, 0);
	reset.type = a3t::EventType::resetpos;
	const auto positions = positionsFrom ({ position (2, 4.0, 30.0, 10.0), reset, position (1, 1.0, -45.5, 20.0), shot (0, 0.0) });
	ASSERT_EQ (positions.size(), 3u);
	EXPECT_EQ (positions[0].stem, 1);
	EXPECT_DOUBLE_EQ (positions[0].beat, 1.0);
	EXPECT_FALSE (positions[0].reset);
	EXPECT_FLOAT_EQ (positions[0].azimuth, -45.5f);
	EXPECT_FLOAT_EQ (positions[0].elevation, 20.0f);
	EXPECT_EQ (positions[1].stem, 1);
	EXPECT_TRUE (positions[1].reset);
	EXPECT_FLOAT_EQ (positions[1].azimuth, 0.0f);
	EXPECT_FLOAT_EQ (positions[1].elevation, 0.0f);
	EXPECT_EQ (positions[2].stem, 2);
}

TEST (A3tAdapter, HostileValuesAreDropped)
{
	auto resetWithJunk = position (3, 1.0, 1e300, 1e300);
	resetWithJunk.type = a3t::EventType::resetpos;
	const auto positions = positionsFrom ({ position (0, 1.0, 1e300, -1e300), position (0, notANumber, 1, 1), position (1, 1.0, 1, infinity),
											position (1, 2.0, notANumber, 1), position (2, infinity, 1, 1), resetWithJunk });
	ASSERT_EQ (positions.size(), 2u);
	EXPECT_EQ (positions[0].stem, 0);
	EXPECT_FLOAT_EQ (positions[0].azimuth, 180.0f);
	EXPECT_FLOAT_EQ (positions[0].elevation, -90.0f);
	EXPECT_EQ (positions[1].stem, 3);
	EXPECT_TRUE (positions[1].reset);
	EXPECT_FLOAT_EQ (positions[1].azimuth, 0.0f);
}

TEST (A3tAdapter, OutOfRangeStemIsDropped)
{
	const auto positions = positionsFrom ({ position (4, 1.0, 1, 1), position (-1, 1.0, 1, 1), position (3, 1.0, 1, 1) });
	ASSERT_EQ (positions.size(), 1u);
	EXPECT_EQ (positions[0].stem, 3);
}

TEST (A3tAdapter, InactivePositionIsSkipped)
{
	auto off = position (0, 1.0, 10, 10);
	off.active = false;
	const auto positions = positionsFrom ({ off, position (0, 2.0, 20, 20) });
	ASSERT_EQ (positions.size(), 1u);
	EXPECT_DOUBLE_EQ (positions[0].beat, 2.0);
}

TEST (A3tAdapter, LaterPositionOnTheSameSlotWins)
{
	auto reset = position (0, 4.0, 0, 0);
	reset.type = a3t::EventType::resetpos;
	auto positions = positionsFrom ({ position (0, 4.0, 10, 10), position (0, 4.0, 99, 50) });
	ASSERT_EQ (positions.size(), 1u);
	EXPECT_FLOAT_EQ (positions[0].azimuth, 99.0f);

	positions = positionsFrom ({ position (0, 4.0, 10, 10), reset });
	ASSERT_EQ (positions.size(), 1u);
	EXPECT_TRUE (positions[0].reset);
}

TEST (A3tAdapter, PositionsAreCappedAtTheListLimit)
{
	std::vector<a3t::Event> events;
	for (int i = 0; i < stemevents::maxEvents + 10; ++i)
		events.push_back (position (i % 4, (double) i, 1, 1));
	EXPECT_EQ ((int) positionsFrom (events).size(), stemevents::maxEvents);
}

TEST (A3tAdapter, ToA3tWritesShotsBack)
{
	stemevents::Event e;
	e.stem = 1;
	e.beat = 16.0;
	e.shape = motionlite::Shape::rise;
	e.lengthBars = 8.0;
	e.reversed = true;
	e.speed = 2.0;
	e.seed = 77;
	e.active = false;
	e.origin = stemevents::Origin::prepared;

	const auto out = toA3t (listOf ({ e }), {});
	ASSERT_EQ (out.size(), 1u);
	EXPECT_EQ (out[0].type, a3t::EventType::shot);
	EXPECT_EQ (out[0].stem, 1);
	EXPECT_DOUBLE_EQ (out[0].beat, 16.0);
	EXPECT_EQ (out[0].shape, a3t::Shape::rise);
	EXPECT_DOUBLE_EQ (out[0].bars, 8.0);
	EXPECT_TRUE (out[0].reversed);
	EXPECT_DOUBLE_EQ (out[0].speed, 2.0);
	EXPECT_EQ (out[0].seed, 77u);
	EXPECT_FALSE (out[0].active);
	EXPECT_EQ (out[0].origin, a3t::Origin::prepared);
}

TEST (A3tAdapter, NonShotEventsSurviveTheRoundTrip)
{
	auto reset = position (2, 12.0, 0, 0);
	reset.type = a3t::EventType::resetpos;
	reset.origin = a3t::Origin::prepared;
	const std::vector<a3t::Event> original { shot (0, 4.0), position (1, 4.0, 33.0, 12.0), unknownEvent (1, 8.0), reset, shot (2, 8.0) };

	stemevents::EventList list;
	for (const auto& e : shotsFrom (original))
		list.add (e);
	const auto back = toA3t (list, original);

	ASSERT_EQ (back.size (), original.size());
	auto expected = original;
	a3t::sortEvents (expected);
	for (size_t i = 0; i < back.size(); ++i)
		EXPECT_TRUE (back[i] == expected[i]) << "event " << i;
	const auto unknownIt = std::find_if (back.begin(), back.end(), [] (const a3t::Event& e) { return e.type == a3t::EventType::unknown; });
	ASSERT_NE (unknownIt, back.end());
	EXPECT_EQ (juce::JSON::toString (unknownIt->raw, true), juce::JSON::toString (unknownEvent (1, 8.0).raw, true));
}

TEST (A3tAdapter, ToA3tDropsTheShotsTheListNoLongerHas)
{
	const std::vector<a3t::Event> original { shot (0, 4.0), shot (1, 5.0), position (0, 4.0, 1, 1) };
	const auto back = toA3t (listOf ({ shotsFrom (original)[0] }), original);
	ASSERT_EQ (back.size(), 2u);
	EXPECT_EQ (back[0].type, a3t::EventType::setpos);
	EXPECT_EQ (back[1].type, a3t::EventType::shot);
	EXPECT_EQ (back[1].stem, 0);
}

TEST (A3tAdapter, CapKeepsPositionsOverShots)
{
	std::vector<a3t::Event> others;
	for (int i = 0; i < a3t::maxEvents - 2; ++i)
		others.push_back (position (i % 4, (double) i, 1, 1));
	others.push_back (unknownEvent (0, 1000.0));

	stemevents::EventList list;
	for (int i = 0; i < 5; ++i)
	{
		stemevents::Event e;
		e.stem = i % 4;
		e.beat = 2000.0 + i;
		list.add (e);
	}
	const auto out = toA3t (list, others);
	EXPECT_EQ ((int) out.size(), a3t::maxEvents);
	int positions = 0, unknowns = 0, shots = 0;
	for (const auto& e : out)
	{
		positions += e.type == a3t::EventType::setpos;
		unknowns += e.type == a3t::EventType::unknown;
		shots += e.type == a3t::EventType::shot;
	}
	EXPECT_EQ (positions, a3t::maxEvents - 2);
	EXPECT_EQ (unknowns, 1);
	EXPECT_EQ (shots, 1);
	// the shots dropped are the last ones
	for (const auto& e : out)
		if (e.type == a3t::EventType::shot)
			EXPECT_DOUBLE_EQ (e.beat, 2000.0);
}

TEST (A3tAdapter, GridNeedsBpmAndFirstBeat)
{
	a3t::Analysis analysis;
	analysis.bpm = 128.0;
	EXPECT_FALSE (gridFrom (analysis).has_value());   // a bpm alone is no grid

	a3t::Grid grid;
	grid.bpm = 126.0;
	grid.firstBeat = 0.25;
	grid.gridVersion = 2;
	analysis.grid = grid;
	const auto entry = gridFrom (analysis);
	ASSERT_TRUE (entry.has_value());
	EXPECT_DOUBLE_EQ (entry->bpm, 126.0);
	EXPECT_DOUBLE_EQ (entry->firstBeat, 0.25);
	EXPECT_EQ (entry->version, 2);

	analysis.grid->bpm = 0.0;
	EXPECT_FALSE (gridFrom (analysis).has_value());
	analysis.grid->bpm = notANumber;
	EXPECT_FALSE (gridFrom (analysis).has_value());
	analysis.grid->bpm = 126.0;
	analysis.grid->firstBeat = infinity;
	EXPECT_FALSE (gridFrom (analysis).has_value());
}

// The analysis finds 70..180 bpm; a hand double or halve reaches 35..360. A file
// may carry what any tool measured, so the guard is wider: 20..400 bpm, and a
// first beat within a day of the start. Anything else is no grid, and the deck
// analyses the set as if the file had none.
TEST (A3tAdapter, GridPlausibleRangeGuard)
{
	a3t::Analysis analysis;
	analysis.grid = a3t::Grid {};
	auto bpm = [&] (double value) { analysis.grid->bpm = value; analysis.grid->firstBeat = 0.0; return gridFrom (analysis).has_value(); };
	EXPECT_FALSE (bpm (19.99));
	EXPECT_TRUE (bpm (20.0));
	EXPECT_TRUE (bpm (35.0));
	EXPECT_TRUE (bpm (360.0));
	EXPECT_TRUE (bpm (400.0));
	EXPECT_FALSE (bpm (400.01));
	EXPECT_FALSE (bpm (1.0e300));

	auto firstBeat = [&] (double value) { analysis.grid->bpm = 120.0; analysis.grid->firstBeat = value; return gridFrom (analysis).has_value(); };
	EXPECT_TRUE (firstBeat (-0.4));
	EXPECT_TRUE (firstBeat (86400.0));
	EXPECT_FALSE (firstBeat (86400.5));
	EXPECT_FALSE (firstBeat (-86400.5));
	EXPECT_FALSE (firstBeat (1.0e300));
}

TEST (A3tAdapter, CorrectedFlagTravels)
{
	a3t::Analysis analysis;
	analysis.grid = a3t::Grid {};
	analysis.grid->bpm = 100.0;
	analysis.grid->gridVersion = 1;
	analysis.grid->corrected = true;
	auto entry = gridFrom (analysis);
	ASSERT_TRUE (entry.has_value());
	EXPECT_TRUE (entry->corrected);
	EXPECT_EQ (entry->version, 1);

	analysis.grid->corrected = false;
	EXPECT_FALSE (gridFrom (analysis)->corrected);
}

TEST (A3tAdapter, MemoryCueIsTheEarliestFiniteNonNegativeOne)
{
	auto memory = [] (double t) { a3t::Cue c; c.kind = a3t::Cue::Kind::memory; c.time = t; return c; };
	const auto cue = memoryCueSeconds ({ memory (30.0), memory (notANumber), memory (-2.0), memory (12.5), memory (infinity) });
	ASSERT_TRUE (cue.has_value());
	EXPECT_DOUBLE_EQ (*cue, 12.5);
	EXPECT_EQ (memoryCueSeconds ({ memory (0.0), memory (4.0) }), 0.0);
	EXPECT_FALSE (memoryCueSeconds ({}).has_value());
	EXPECT_FALSE (memoryCueSeconds ({ memory (-1.0), memory (notANumber) }).has_value());
}

TEST (A3tAdapter, MemoryCueIgnoresHotAndLoadCues)
{
	a3t::Cue hot, load, memory;
	hot.kind = a3t::Cue::Kind::hot;
	hot.time = 1.0;
	load.kind = a3t::Cue::Kind::load;
	load.time = 2.0;
	memory.kind = a3t::Cue::Kind::memory;
	memory.time = 9.0;
	EXPECT_EQ (memoryCueSeconds ({ hot, load, memory }), 9.0);
	EXPECT_FALSE (memoryCueSeconds ({ hot, load }).has_value());
}

TEST (A3tAdapter, AnalysisWithGridReplacesTheValuesAndKeepsExtra)
{
	a3t::Analysis analysis;
	analysis.bpm = 120.0;
	a3t::Grid old;
	old.bpm = 120.0;
	old.firstBeat = 0.1;
	old.beatsPerBar = 3;
	old.extra = juce::JSON::parse (R"({"segments":[1,2]})");
	analysis.grid = old;

	const auto result = analysisWithGrid (analysis, { 127.5, 0.75, 2, true });
	ASSERT_TRUE (result.grid.has_value());
	EXPECT_DOUBLE_EQ (result.grid->bpm, 127.5);
	EXPECT_DOUBLE_EQ (result.grid->firstBeat, 0.75);
	EXPECT_EQ (result.grid->gridVersion, 2);
	EXPECT_TRUE (result.grid->corrected);
	EXPECT_EQ (result.grid->beatsPerBar, 3);
	EXPECT_EQ (juce::JSON::toString (result.grid->extra, true), juce::JSON::toString (old.extra, true));
	EXPECT_EQ (result.bpm, 120.0);
}

TEST (A3tAdapter, AnalysisWithGridMakesAGridWhereThereWasNone)
{
	const auto result = analysisWithGrid ({}, { 90.0, 1.5, 1, false });
	ASSERT_TRUE (result.grid.has_value());
	EXPECT_DOUBLE_EQ (result.grid->bpm, 90.0);
	EXPECT_EQ (result.grid->gridVersion, 1);
	EXPECT_FALSE (result.grid->corrected);
}

TEST (A3tAdapter, TheSlotRuleForShotsMatchesA3t)
{
	stemevents::EventList own;
	a3t::EventList theirs;
	stemevents::Event e;
	e.stem = 1;
	e.beat = 8.0;
	EXPECT_EQ (own.add (e) == stemevents::EventList::Add::added, theirs.add (shot (1, 8.0)) == a3t::EventList::Add::added);
	EXPECT_EQ (own.add (e) == stemevents::EventList::Add::occupied, theirs.add (shot (1, 8.0)) == a3t::EventList::Add::occupied);
	e.stem = 2;
	EXPECT_EQ (own.add (e) == stemevents::EventList::Add::added, theirs.add (shot (2, 8.0)) == a3t::EventList::Add::added);
	EXPECT_EQ (a3t::EventList::slotKind (shot (0, 0.0)), 1);
}
