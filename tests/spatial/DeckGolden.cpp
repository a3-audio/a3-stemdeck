// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "DeckHost.h"
#include "Outputs.h"
#include "StemDeckPlayer.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

// One deck rendered through DeckHost::render for a fixed script -- play, tempo
// 1.03, key lock on, a four-beat loop, two seeks, a staged next set and the
// hand-over at the end -- at 44.1 kHz in blocks of 64. Every block, the stem
// pairs and the spatial ports, goes bit for bit into one running hash; the hash
// is kept every 64 blocks and at the end, and held against the golden file.
// It guards the deck engine's move into a library of its own: the move must not
// change one bit of what the deck plays. A missing golden file is written and
// the test fails, so the first run is never mistaken for a pass; delete the
// file only for a change that is meant to change the sound.
namespace
{
constexpr double rate = 44100.0;
constexpr int block = 64;
constexpr double pi = 3.14159265358979323846;
constexpr int checkpointEvery = 64;   // blocks

// Four stems a set: a tone each, and a click on every beat of 120 BPM, so a
// loop and a seek land on music that is not the same everywhere.
void writeStem (const juce::File& file, int stem, double seconds, double baseHz)
{
	const auto length = (int) std::lround (seconds * rate);
	const auto hz = baseHz * (stem + 1);
	juce::AudioBuffer<float> audio (2, length);
	for (int i = 0; i < length; ++i)
	{
		const auto t = (double) i / rate;
		const auto sinceBeat = std::fmod (t, 0.5);
		const auto click = 0.4 * std::exp (-sinceBeat / 0.01) * std::sin (2.0 * pi * 2000.0 * sinceBeat);
		const auto tone = 0.2 * std::sin (2.0 * pi * hz * t) * (1.0 + 0.5 * std::sin (2.0 * pi * 0.7 * t));
		audio.setSample (0, i, (float) (tone + click));
		audio.setSample (1, i, (float) (0.8 * tone - click));
	}

	juce::FlacAudioFormat flac;
	std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
	auto writer = stream == nullptr ? nullptr
	                                : flac.createWriterFor (stream, juce::AudioFormatWriterOptions{}
	                                                                    .withSampleRate (rate)
	                                                                    .withNumChannels (2)
	                                                                    .withBitsPerSample (24));
	if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (audio, 0, length))
		throw std::runtime_error ("cannot write " + file.getFullPathName().toStdString());
}

StemSet makeSet (const juce::File& folder, const juce::String& name, double seconds, double baseHz)
{
	StemSet set;
	set.name = name;
	const std::array<const char*, StemSet::numStems> names { "drums", "bass", "other", "vocals" };
	for (int s = 0; s < StemSet::numStems; ++s)
	{
		set.files[(size_t) s] = folder.getChildFile (name + "-0" + juce::String (s + 1) + ".flac");
		set.stemNames[(size_t) s] = names[(size_t) s];
		writeStem (set.files[(size_t) s], s, seconds, baseHz);
	}
	set.lengthSeconds = seconds;
	return set;
}

bool waitFor (const std::function<bool()>& condition, double seconds = 20.0)
{
	const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double> (seconds);
	while (! condition())
	{
		if (std::chrono::steady_clock::now() > until)
			return false;
		std::this_thread::sleep_for (std::chrono::milliseconds (2));
	}
	return true;
}

// FNV-1a over the bytes of the samples: bit-exact, -0.0 and 0.0 differ.
struct RunningHash
{
	std::uint64_t value = 14695981039346656037ull;

	void add (const juce::AudioBuffer<float>& buffer, int numSamples)
	{
		for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
		{
			const auto* bytes = reinterpret_cast<const unsigned char*> (buffer.getReadPointer (ch));
			for (size_t i = 0; i < (size_t) numSamples * sizeof (float); ++i)
			{
				value ^= bytes[i];
				value *= 1099511628211ull;
			}
		}
	}
};

std::string hex (std::uint64_t value)
{
	std::ostringstream out;
	out << std::hex;
	out.width (16);
	out.fill ('0');
	out << value;
	return out.str();
}

juce::File goldenFile() { return juce::File (STEMDECK_GOLDEN_DIR).getChildFile ("deck-render.txt"); }

class DeckGolden : public ::testing::Test
{
protected:
	void SetUp() override
	{
		ASSERT_TRUE (folder.createDirectory().wasOk());
		formats.registerBasicFormats();
		first = makeSet (folder, "first", 4.0, 110.0);
		second = makeSet (folder, "second", 2.0, 146.83);
		// Cached grids: nothing is analysed in the background, so nothing
		// changes the grid while the script runs.
		cache.store (first, { 120.0, 0.0 });
		cache.store (second, { 120.0, 0.0 });
	}

	void TearDown() override
	{
		pool.removeAllJobs (true, 5000);
		folder.deleteRecursively();
	}

	// Renders `seconds` of the deck, every block into the hash; a hand-over
	// is followed between blocks, as the message thread would.
	void render (DeckHost& host, double seconds)
	{
		for (int i = 0; i < (int) std::ceil (seconds * rate / block); ++i)
		{
			spatial.clear();
			const auto& stems = host.render (spatial, outputs::spatialFirstChannel (0), block);
			hash.add (stems, block);
			hash.add (spatial, block);
			if (++blocks % checkpointEvery == 0)
				lines.push_back (hex (hash.value));
			host.followHandover();
		}
	}

	juce::ScopedJuceInitialiser_GUI juceInitialiser;
	juce::File folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("stemdeck-golden", "");
	juce::AudioFormatManager formats;
	juce::ThreadPool pool;
	AnalysisCache cache { folder.getChildFile ("analysis.xml") };
	StemSet first, second;
	juce::AudioBuffer<float> spatial { outputs::channelCount(), block };
	RunningHash hash;
	int blocks = 0;
	std::vector<std::string> lines;
};
}

TEST_F (DeckGolden, OneDeckRendersBitForBitAsStored)
{
	{
		DeckHost host (formats, pool, cache);
		auto& deck = host.player();
		ASSERT_EQ (host.createSpatial(), juce::String());
		ASSERT_TRUE (host.prepare (rate, block));
		ASSERT_EQ (host.load (first), juce::String());
		ASSERT_TRUE (waitFor ([&deck] { return deck.isReady(); }));
		ASSERT_EQ (deck.getBeatGrid().bpm, 120.0) << "the cached grid, not an analysis";

		deck.setContinue (true);
		ASSERT_EQ (host.stageNext (second), juce::String());
		ASSERT_TRUE (waitFor ([&deck] { return deck.isStagedReady(); }));

		deck.play();
		render (host, 0.25);
		deck.setSpeed (1.03);
		render (host, 0.25);
		deck.setKeyLock (true);
		render (host, 0.5);
		deck.setLoop (1.0, 3.0);   // four beats at 120 BPM
		ASSERT_TRUE (deck.hasLoop());
		render (host, 2.5);        // past one wrap
		EXPECT_GE (deck.loopWraps(), 1u);
		deck.clearLoop();
		deck.jumpTo (0.75);        // seek one, onto the grid
		render (host, 0.3);
		deck.setPosition (3.3);    // seek two, raw, 0.7 s before the end
		render (host, 1.5);        // the end: the staged set takes over
		EXPECT_EQ (deck.handovers(), 1);
		EXPECT_EQ (host.loadedSetId(), second.files[0].getFullPathName());
		render (host, 0.5);
	}
	lines.push_back (hex (hash.value));

	std::string actual = "# DeckGolden: running FNV-1a 64 of every block, every "
	                     + std::to_string (checkpointEvery) + " blocks and at the end\nblocks "
	                     + std::to_string (blocks) + "\n";
	for (const auto& line : lines)
		actual += line + "\n";

	const auto golden = goldenFile();
	if (! golden.existsAsFile())
	{
		ASSERT_TRUE (golden.replaceWithText (actual, false, false, "\n"));
		FAIL() << "no golden file: written to " << golden.getFullPathName() << ", run again";
	}

	const auto expected = golden.loadFileAsString().toStdString();
	if (expected == actual)
		return;

	// Where it first went apart, for the report.
	std::istringstream a (actual), e (expected);
	std::string lineA, lineE;
	int number = 0;
	while (std::getline (e, lineE))
	{
		++number;
		if (! std::getline (a, lineA) || lineA != lineE)
			break;
	}
	FAIL() << "the render differs from " << golden.getFullPathName() << " from line " << number
	       << " on (checkpoints every " << checkpointEvery << " blocks): expected '" << lineE << "', got '" << lineA << "'";
}
