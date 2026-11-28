// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "A3mkvFixture.h"
#include "StemSet.h"
#include "MkvMuxer.h"   // a3-mkv-format internals: a file the writer would never make
#include "TrackSource.h"
#include "TwoDeckFixture.h"

// The library lists .a3mkv tracks as sets: one set per five-track file, every
// slot the file, slot n its audio track n + 1.
namespace
{
// Two PCM tracks and no a3t.json: what any other tool's two-track .mkv looks like.
juce::File makeTwoTrackMkv (const TempDir& temp, const juce::String& name)
{
	const auto a = writeTestWav (temp.dir, "two-a.wav", 44100, 2, 16, 4410, 440.0);
	const auto b = writeTestWav (temp.dir, "two-b.wav", 44100, 2, 16, 4410, 550.0);
	const auto out = temp.dir.getChildFile (name);
	std::array<std::unique_ptr<a3t::TrackSource>, 2> sources { a3t::copyPackets (a), a3t::copyPackets (b) };
	a3t::MkvMuxer muxer;
	std::array<int, 2> streams {};
	bool ok = muxer.create (out);
	for (size_t i = 0; i < 2; ++i)
		streams[i] = muxer.addAudio (sources[i]->parameters(), sources[i]->timeBase(), "T" + juce::String ((int) i), i == 0);
	ok = ok && muxer.start();
	for (size_t i = 0; i < 2; ++i)
	{
		a3t::av::Packet packet (av_packet_alloc());
		while (sources[i]->next (*packet))
			ok = ok && muxer.write (*packet, streams[i], sources[i]->timeBase());
	}
	ok = ok && muxer.finish();
	a.deleteFile();
	b.deleteFile();
	if (! ok)
		throw std::runtime_error ("cannot write " + out.getFullPathName().toStdString());
	return out;
}

class ScanA3mkv : public ::testing::Test
{
protected:
	ScanA3mkv() { formats.registerBasicFormats(); }

	std::vector<StemSet> scan() { return StemSet::scanFolder (temp.dir, formats); }

	static a3t::A3tData titled (const juce::String& title, const juce::String& artist = {})
	{
		a3t::A3tData data;
		data.track.title = title;
		data.track.artist = artist;
		return data;
	}

	TempDir temp;
	juce::AudioFormatManager formats;
};
}

TEST_F (ScanA3mkv, ScanListsAnA3mkvWithItsMetadataName)
{
	const auto file = makeA3mkv (temp, "file name.a3mkv", titled ("Metadata Title", "Metadata Artist"), 2.0);

	const auto sets = scan();
	ASSERT_EQ (sets.size(), 1u);
	EXPECT_TRUE (sets[0].a3mkv);
	EXPECT_FALSE (sets[0].niStems);
	EXPECT_EQ (sets[0].name, "Metadata Title");
	EXPECT_NEAR (sets[0].lengthSeconds, 2.0, 0.01);
	EXPECT_TRUE (sets[0].isComplete());
	for (const auto& slot : sets[0].files)
		EXPECT_EQ (slot, file);
}

TEST_F (ScanA3mkv, ScanFallsBackToTheFileNameWithoutTitle)
{
	makeA3mkv (temp, "Only A Name.a3mkv", {}, 0.5);
	const auto sets = scan();
	ASSERT_EQ (sets.size(), 1u);
	EXPECT_EQ (sets[0].name, "Only A Name");
}

TEST_F (ScanA3mkv, ScanSkipsAFileThatIsNotFiveTrack)
{
	makeTwoTrackMkv (temp, "two.a3mkv");
	makeA3mkv (temp, "good.a3mkv", titled ("Good"), 0.5);
	const auto sets = scan();
	ASSERT_EQ (sets.size(), 1u);
	EXPECT_EQ (sets[0].name, "Good");
}

TEST_F (ScanA3mkv, ScanSkipsATextFileNamedA3mkv)
{
	temp.dir.getChildFile ("text.a3mkv").replaceWithText ("hello");
	temp.dir.getChildFile ("empty.a3mkv").replaceWithData ("", 0);
	EXPECT_TRUE (scan().empty());
}

TEST_F (ScanA3mkv, ScanSkipsATruncatedFile)
{
	const auto file = makeA3mkv (temp, "cut.a3mkv", titled ("Cut"), 1.0);
	juce::MemoryBlock bytes;
	file.loadFileAsData (bytes);
	file.replaceWithData (bytes.getData(), bytes.getSize() / 3);
	EXPECT_NO_THROW (scan());
}

TEST_F (ScanA3mkv, ScanListsADamagedA3mkv)
{
	const auto file = makeA3mkv (temp, "damaged.a3mkv", titled ("Hidden"), 0.5);
	patchBytes (file, "\"version\": 1", "\"version\": x");
	const auto sets = scan();
	ASSERT_EQ (sets.size(), 1u);
	EXPECT_TRUE (sets[0].a3mkv);
	EXPECT_EQ (sets[0].name, "damaged");   // damaged a3t.json: named by the file
}

TEST_F (ScanA3mkv, ScanListsANewerA3mkv)
{
	const auto file = makeA3mkv (temp, "newer.a3mkv", titled ("Hidden"), 0.5);
	patchBytes (file, "\"version\": 1", "\"version\": 2");
	const auto sets = scan();
	ASSERT_EQ (sets.size(), 1u);
	EXPECT_TRUE (sets[0].a3mkv);
}

TEST_F (ScanA3mkv, ScanKeepsLooseStemsAndTheA3mkvApart)
{
	makeA3mkv (temp, "Song.a3mkv", {}, 0.5);
	twodeck::writeNoiseStem (temp.dir.getChildFile ("Song.wav"), 1);

	const auto sets = scan();
	ASSERT_EQ (sets.size(), 2u);
	EXPECT_NE (sets[0].a3mkv, sets[1].a3mkv);
}

TEST_F (ScanA3mkv, ScanHonoursTheIgnoredFolders)
{
	makeA3mkv (temp, "originals/Hidden.a3mkv", {}, 0.5);
	makeA3mkv (temp, "Shown.a3mkv", {}, 0.5);
	const auto sets = scan();
	ASSERT_EQ (sets.size(), 1u);
	EXPECT_EQ (sets[0].name, "Shown");
}

TEST_F (ScanA3mkv, ScanTakesTheExtensionInAnyCaseAndPlacesItByFolder)
{
	makeA3mkv (temp, "Artist/Album/Upper.A3MKV", titled ("Upper"), 0.5);
	const auto sets = scan();
	ASSERT_EQ (sets.size(), 1u);
	EXPECT_EQ (sets[0].artist, "Artist");
	EXPECT_EQ (sets[0].album, "Album");
}

TEST_F (ScanA3mkv, AnyFileNameWorks)
{
	makeA3mkv (temp, juce::String (juce::CharPointer_UTF8 ("weird \xc3\xbcn\xc3\xaf name (final) v2.a3mkv")), {}, 0.5);
	const auto sets = scan();
	ASSERT_EQ (sets.size(), 1u);
	EXPECT_EQ (sets[0].name, juce::String (juce::CharPointer_UTF8 ("weird \xc3\xbcn\xc3\xaf name (final) v2")));
}
