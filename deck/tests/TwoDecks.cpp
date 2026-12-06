// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "AllocationCount.h"   // replaces the global operator new/delete for this binary
#include "DeckHost.h"
#include "Outputs.h"
#include "StemDeckPlayer.h"

#include <chrono>
#include <cmath>
#include <functional>
#include <stdexcept>
#include <thread>

// What A3 Tunes needs of the engine (S2): two decks in one process, without a
// window or an audio device, rendered on one thread block by block -- as one
// audio callback would drive both. Each deck plays its own set into its own
// spatial ports, neither allocates while it renders, and a jump on one leaves
// the other where it was.
namespace
{
constexpr double rate = 44100.0;
constexpr int block = 64;
constexpr double pi = 3.14159265358979323846;

void writeToneStem (const juce::File& file, double hz, double seconds)
{
	const auto length = (int) std::lround (seconds * rate);
	juce::AudioBuffer<float> audio (2, length);
	for (int ch = 0; ch < 2; ++ch)
		for (int i = 0; i < length; ++i)
			audio.setSample (ch, i, 0.25f * (float) std::sin (2.0 * pi * hz * i / rate));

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

StemSet makeSet (const juce::File& folder, const juce::String& name, double hz)
{
	StemSet set;
	set.name = name;
	for (int s = 0; s < StemSet::numStems; ++s)
	{
		set.files[(size_t) s] = folder.getChildFile (name + "-0" + juce::String (s + 1) + ".flac");
		set.stemNames[(size_t) s] = "stem" + juce::String (s + 1);
		writeToneStem (set.files[(size_t) s], hz * (s + 1), 6.0);
	}
	set.lengthSeconds = 6.0;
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

// The largest difference between two channels of a block.
float difference (const juce::AudioBuffer<float>& a, int channelA, const juce::AudioBuffer<float>& b, int channelB, int count)
{
	float most = 0.0f;
	for (int i = 0; i < count; ++i)
		most = juce::jmax (most, std::abs (a.getSample (channelA, i) - b.getSample (channelB, i)));
	return most;
}
}

TEST (TwoDecks, PlayInOneProcessWithoutAWindow)
{
	juce::ScopedJuceInitialiser_GUI juceInitialiser;   // the message thread only: no window opens
	const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("a3-deck-two", "");
	ASSERT_TRUE (folder.createDirectory().wasOk());
	juce::AudioFormatManager formats;
	formats.registerBasicFormats();
	juce::ThreadPool pool;
	AnalysisCache cache (folder.getChildFile ("analysis.xml"));
	const auto setA = makeSet (folder, "a", 220.0);
	const auto setB = makeSet (folder, "b", 330.0);
	cache.store (setA, { 120.0, 0.0 });
	cache.store (setB, { 126.0, 0.0 });
	{
		// One analysis pool and one cache for both, as a screen shares them.
		DeckHost a (formats, pool, cache), b (formats, pool, cache);
		for (auto* host : { &a, &b })
		{
			ASSERT_EQ (host->createSpatial(), juce::String());
			ASSERT_TRUE (host->prepare (rate, block));
		}
		ASSERT_EQ (a.load (setA), juce::String());
		ASSERT_EQ (b.load (setB), juce::String());
		ASSERT_TRUE (waitFor ([&] { return a.player().isReady() && b.player().isReady(); }));
		a.player().play();
		b.player().play();
		b.player().setSpeed (1.05);

		juce::AudioBuffer<float> spatial (outputs::channelCount(), block);
		float differs = 0.0f, peakA = 0.0f, peakB = 0.0f, spatialA = 0.0f, spatialB = 0.0f;
		const auto renderBoth = [&]
		{
			const auto& stemsA = a.render (spatial, outputs::spatialFirstChannel (0), block);
			const auto& stemsB = b.render (spatial, outputs::spatialFirstChannel (1), block);
			peakA = juce::jmax (peakA, stemsA.getMagnitude (0, block));
			peakB = juce::jmax (peakB, stemsB.getMagnitude (0, block));
			differs = juce::jmax (differs, difference (stemsA, 0, stemsB, 0, block));
			spatialA = juce::jmax (spatialA, spatial.getMagnitude (outputs::spatialFirstChannel (0), 0, block));
			spatialB = juce::jmax (spatialB, spatial.getMagnitude (outputs::spatialFirstChannel (1), 0, block));
		};

		for (int i = 0; i < 16; ++i)   // the first blocks: the resamplers and the engine settle
			renderBoth();

		const auto blocksIn2s = (int) (2.0 * rate) / block;
		const auto count = countDuring ([&]
		{
			for (int i = 0; i < blocksIn2s; ++i)
				renderBoth();
		});
		EXPECT_EQ (count.allocated, 0) << "render allocated on the audio thread";
		EXPECT_EQ (count.released, 0) << "render freed on the audio thread";

		EXPECT_GT (peakA, 0.0f) << "deck A plays";
		EXPECT_GT (peakB, 0.0f) << "deck B plays";
		EXPECT_GT (differs, 0.01f) << "each deck plays its own set";
		EXPECT_GT (spatialA, 0.0f) << "into its own spatial ports";
		EXPECT_GT (spatialB, 0.0f);

		const auto positionA = a.player().getPosition();
		const auto positionB = b.player().getPosition();
		EXPECT_NEAR (positionA, (16 + blocksIn2s) * block / rate, 0.05) << "A advances at its tempo";
		EXPECT_NEAR (positionB, 1.05 * (16 + blocksIn2s) * block / rate, 0.05) << "B at its own";

		// A jump on A moves A only.
		const auto seeksB = b.player().seeks();
		a.player().setPosition (0.5);
		renderBoth();
		EXPECT_NEAR (a.player().getPosition(), 0.5 + block / rate, 0.01);
		EXPECT_EQ (b.player().seeks(), seeksB) << "B saw no jump";
		EXPECT_NEAR (b.player().getPosition(), positionB + 1.05 * block / rate, 0.01) << "B played on from where it was";

		pool.removeAllJobs (true, 5000);
	}
	folder.deleteRecursively();
}

// The counter itself, in this binary: it must see an allocation, or the zero above proves nothing.
TEST (TwoDecks, TheCounterSeesAnAllocation)
{
	const auto count = countDuring ([]
	{
		int* volatile single = new int (1);   // volatile: the optimiser may elide a new/delete pair
		delete single;
	});
	EXPECT_EQ (count.allocated, 1);
	EXPECT_EQ (count.released, 1);
}
