// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "A3mkvFixture.h"
#include "LibraryGrids.h"

#include <a3t/Reader.h>
#include <a3t/Sidecar.h>

// The library's BPM column for an .a3mkv: the file's grid, with no analysis
// and no cache write; other sets keep asking the cache.
namespace
{
a3t::A3tData withGrid (double bpm, double firstBeat)
{
	a3t::A3tData data;
	data.analysis.grid = a3t::Grid {};
	data.analysis.grid->bpm = bpm;
	data.analysis.grid->firstBeat = firstBeat;
	return data;
}

struct BeatGrid { double bpm, firstBeat; };
const std::optional<BeatGrid> cached = BeatGrid { 99.0, 0.5 };
const std::optional<BeatGrid> none;
}

TEST (LibraryGrids, AnA3mkvShowsItsOwnGridWithNothingCached)
{
	TempDir temp;
	LibraryGrids grids;
	const auto grid = grids.find (makeA3mkv (temp, "Graded.a3mkv", withGrid (126.0, 0.25), 0.5), none);
	ASSERT_TRUE (grid.has_value());
	EXPECT_DOUBLE_EQ (grid->bpm, 126.0);
	EXPECT_DOUBLE_EQ (grid->firstBeat, 0.25);
}

TEST (LibraryGrids, TheFilesGridBeatsTheCache)
{
	TempDir temp;
	LibraryGrids grids;
	const auto grid = grids.find (makeA3mkv (temp, "Graded.a3mkv", withGrid (126.0, 0.25), 0.5), cached);
	ASSERT_TRUE (grid.has_value());
	EXPECT_DOUBLE_EQ (grid->bpm, 126.0);
}

TEST (LibraryGrids, AnA3mkvWithoutAGridFallsBackToTheCache)
{
	TempDir temp;
	LibraryGrids grids;
	const auto file = makeA3mkv (temp, "Bare.a3mkv", {}, 0.5);
	EXPECT_FALSE (grids.find (file, none).has_value());
	const auto grid = grids.find (file, cached);
	ASSERT_TRUE (grid.has_value());
	EXPECT_DOUBLE_EQ (grid->bpm, 99.0);
}

TEST (LibraryGrids, ADamagedFileShowsTheCacheAndIsNotAnError)
{
	TempDir temp;
	LibraryGrids grids;
	const auto file = makeA3mkv (temp, "Broken.a3mkv", withGrid (126.0, 0.25), 0.5);
	patchBytes (file, "\"bpm\"", "\"bpX\"");
	const auto grid = grids.find (file, cached);
	ASSERT_TRUE (grid.has_value());
	EXPECT_DOUBLE_EQ (grid->bpm, 99.0);
}

TEST (LibraryGrids, ALooseSetOnlyAsksTheCache)
{
	TempDir temp;
	LibraryGrids grids;
	const auto grid = grids.find (temp.dir.getChildFile ("Song.flac"), cached);
	ASSERT_TRUE (grid.has_value());
	EXPECT_DOUBLE_EQ (grid->bpm, 99.0);
	EXPECT_FALSE (grids.find (temp.dir.getChildFile ("Song.flac"), none).has_value());
}

// A grid corrected on the rig sits in the sidecar; the column follows it.
TEST (LibraryGrids, TheSidecarsCorrectionIsPickedUp)
{
	TempDir temp;
	LibraryGrids grids;
	const auto file = makeA3mkv (temp, "Graded.a3mkv", withGrid (126.0, 0.25), 0.5);
	ASSERT_DOUBLE_EQ (grids.find (file, none)->bpm, 126.0);

	const auto opened = a3t::openTrack (file);
	ASSERT_EQ (opened.status, a3t::Status::ok);
	a3t::Sidecar sidecar;
	sidecar.basedOnUuid = opened.data.uuid;
	sidecar.basedOnRevision = opened.data.revision;
	sidecar.analysis = withGrid (130.0, 0.0).analysis;
	ASSERT_TRUE (a3t::saveSidecar (a3t::sidecarFileFor (file), sidecar));
	a3t::sidecarFileFor (file).setLastModificationTime (juce::Time::getCurrentTime() + juce::RelativeTime::seconds (5));

	const auto corrected = grids.find (file, none);
	ASSERT_TRUE (corrected.has_value());
	EXPECT_DOUBLE_EQ (corrected->bpm, 130.0);
}
