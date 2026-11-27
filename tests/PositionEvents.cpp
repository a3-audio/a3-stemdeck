// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "EventScheduler.h"
#include "PositionEvents.h"

#include <optional>
#include <vector>

// A stem's home at a beat (spec 6, plan D3): the last setpos or resetpos of the
// stem at or before the beat; a resetpos, or none at all, is the settings home.
using a3tadapter::homeAt;
using a3tadapter::PositionEvent;

namespace
{
	const spatial::Pose settingsHome { 30.0f, 10.0f, 90.0f };

	PositionEvent setpos (int stem, double beat, float azimuth, float elevation)
	{
		PositionEvent p;
		p.stem = stem;
		p.beat = beat;
		p.azimuth = azimuth;
		p.elevation = elevation;
		return p;
	}

	PositionEvent resetpos (int stem, double beat)
	{
		PositionEvent p;
		p.stem = stem;
		p.beat = beat;
		p.reset = true;
		return p;
	}

	::testing::AssertionResult isPose (const spatial::Pose& pose, float azimuth, float elevation, float width)
	{
		if (pose.azimuth == azimuth && pose.elevation == elevation && pose.width == width)
			return ::testing::AssertionSuccess();
		return ::testing::AssertionFailure() << "pose (" << pose.azimuth << ", " << pose.elevation << ", " << pose.width << ")";
	}
}

TEST (PositionHome, HomeAtBeforeAnyPositionIsTheSettingsHome)
{
	const std::vector<PositionEvent> positions { setpos (1, 8.0, -45.0f, 20.0f) };
	EXPECT_TRUE (isPose (homeAt (positions, 1, 7.5, settingsHome), 30.0f, 10.0f, 90.0f));
	EXPECT_TRUE (isPose (homeAt ({}, 1, 100.0, settingsHome), 30.0f, 10.0f, 90.0f)) << "no positions at all";
}

TEST (PositionHome, HomeAtTakesTheLastSetposAtOrBelowTheBeat)
{
	const std::vector<PositionEvent> positions { setpos (1, 8.0, -45.0f, 20.0f), setpos (1, 16.0, 120.0f, -5.0f) };
	EXPECT_TRUE (isPose (homeAt (positions, 1, 8.0, settingsHome), -45.0f, 20.0f, 90.0f)) << "exactly on its beat; the width stays the settings'";
	EXPECT_TRUE (isPose (homeAt (positions, 1, 15.9, settingsHome), -45.0f, 20.0f, 90.0f));
	EXPECT_TRUE (isPose (homeAt (positions, 1, 16.0 - stemevents::EventScheduler::startTolerance, settingsHome), 120.0f, -5.0f, 90.0f))
		<< "a playhead read a hair below the beat is at it";
	EXPECT_TRUE (isPose (homeAt (positions, 1, 16.0 - 1e-3, settingsHome), -45.0f, 20.0f, 90.0f)) << "further below is not";
	EXPECT_TRUE (isPose (homeAt (positions, 1, 400.0, settingsHome), 120.0f, -5.0f, 90.0f)) << "held until the track ends";
}

TEST (PositionHome, ResetposReturnsToTheSettingsHome)
{
	const std::vector<PositionEvent> positions { setpos (2, 8.0, -45.0f, 20.0f), resetpos (2, 12.0), setpos (2, 20.0, 60.0f, 0.0f) };
	EXPECT_TRUE (isPose (homeAt (positions, 2, 11.0, settingsHome), -45.0f, 20.0f, 90.0f));
	EXPECT_TRUE (isPose (homeAt (positions, 2, 12.0, settingsHome), 30.0f, 10.0f, 90.0f));
	EXPECT_TRUE (isPose (homeAt (positions, 2, 19.0, settingsHome), 30.0f, 10.0f, 90.0f));
	EXPECT_TRUE (isPose (homeAt (positions, 2, 20.0, settingsHome), 60.0f, 0.0f, 90.0f));
}

TEST (PositionHome, PositionsAreIndependentPerStem)
{
	const std::vector<PositionEvent> positions { setpos (0, 4.0, -90.0f, 0.0f), setpos (3, 8.0, 90.0f, 45.0f), resetpos (0, 16.0) };
	EXPECT_TRUE (isPose (homeAt (positions, 0, 10.0, settingsHome), -90.0f, 0.0f, 90.0f));
	EXPECT_TRUE (isPose (homeAt (positions, 3, 10.0, settingsHome), 90.0f, 45.0f, 90.0f));
	EXPECT_TRUE (isPose (homeAt (positions, 1, 10.0, settingsHome), 30.0f, 10.0f, 90.0f));
	EXPECT_TRUE (isPose (homeAt (positions, 3, 20.0, settingsHome), 90.0f, 45.0f, 90.0f)) << "stem 0's resetpos is its own";
	EXPECT_TRUE (isPose (homeAt (positions, 0, 20.0, settingsHome), 30.0f, 10.0f, 90.0f));
}

// Two on one slot cannot come out of positionsFrom; given them anyway, the later
// wins, as a3t::homePoseAt reads its list.
TEST (PositionHome, OfTwoOnOneBeatTheLaterWins)
{
	const std::vector<PositionEvent> positions { setpos (1, 8.0, -45.0f, 20.0f), setpos (1, 8.0, 15.0f, 5.0f) };
	EXPECT_TRUE (isPose (homeAt (positions, 1, 8.0, settingsHome), 15.0f, 5.0f, 90.0f));
}

TEST (PositionHome, NoGridMeansSettingsHome)
{
	const std::vector<PositionEvent> positions { setpos (1, 0.0, -45.0f, 20.0f) };
	EXPECT_TRUE (isPose (homeAt (positions, 1, std::nullopt, settingsHome), 30.0f, 10.0f, 90.0f));
}
