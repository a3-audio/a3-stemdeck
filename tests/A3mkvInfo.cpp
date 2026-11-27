// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "A3mkvFixture.h"
#include "A3mkvInfo.h"

TEST (A3mkvInfo, SaysTitleArtistLengthAndStemLabelsFromA3tJson)
{
	TempDir temp;
	a3t::A3tData data;
	data.track.title = "Metadata Title";
	data.track.artist = "Metadata Artist";
	const auto info = readA3mkvInfo (makeA3mkv (temp, "file name.a3mkv", data, 2.0));

	EXPECT_EQ (info.status, a3t::Status::ok);
	EXPECT_TRUE (info.fiveTrack);
	EXPECT_EQ (info.title, "Metadata Title");
	EXPECT_EQ (info.artist, "Metadata Artist");
	EXPECT_NEAR (info.lengthSeconds, 2.0, 0.01);
}

TEST (A3mkvInfo, StemNamesComeFromTheLabelsElseNumbers)
{
	TempDir temp;
	a3t::A3tData data;
	data.stems[0].label = "drums";
	data.stems[2].label = "synths";
	const auto info = readA3mkvInfo (makeA3mkv (temp, "t.a3mkv", data, 0.5));

	EXPECT_EQ (info.stemNames[0], "drums");
	EXPECT_EQ (info.stemNames[1], "2");
	EXPECT_EQ (info.stemNames[2], "synths");
	EXPECT_EQ (info.stemNames[3], "4");
}

TEST (A3mkvInfo, TitleFallsBackToTheFileNameWithoutExtension)
{
	TempDir temp;
	const auto info = readA3mkvInfo (makeA3mkv (temp, "No Title.v2.a3mkv", {}, 0.5));
	EXPECT_EQ (info.title, "No Title.v2");
}

TEST (A3mkvInfo, AnyFileNameWorks)
{
	TempDir temp;
	a3t::A3tData data;
	data.track.title = "T";
	const auto info = readA3mkvInfo (makeA3mkv (temp, juce::String (juce::CharPointer_UTF8 ("weird \xc3\xbcn\xc3\xaf name (final) v2.a3mkv")), data, 0.5));
	EXPECT_EQ (info.status, a3t::Status::ok);
	EXPECT_TRUE (info.fiveTrack);
}

TEST (A3mkvInfo, ATextFileIsNone)
{
	TempDir temp;
	const auto file = temp.dir.getChildFile ("notes.a3mkv");
	file.replaceWithText ("hello");
	const auto info = readA3mkvInfo (file);
	EXPECT_EQ (info.status, a3t::Status::none);
	EXPECT_FALSE (info.fiveTrack);
}

TEST (A3mkvInfo, ANewerFileKeepsItsStatusAndNameFromTheFile)
{
	TempDir temp;
	a3t::A3tData data;
	data.track.title = "Hidden";
	const auto file = makeA3mkv (temp, "newer.a3mkv", data, 0.5);
	patchBytes (file, "\"version\": 1", "\"version\": 2");
	const auto info = readA3mkvInfo (file);
	EXPECT_EQ (info.status, a3t::Status::newer);
	EXPECT_TRUE (info.fiveTrack);
	EXPECT_EQ (info.title, "newer");   // its a3t.json is not read
}
