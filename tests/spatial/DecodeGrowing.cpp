// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "DecodeGrowing.h"

#include <algorithm>
#include <cmath>

// What the deck holds of a stem grows from what the reader delivered, not from
// the length the file claims.
namespace
{
using namespace decodelimits;

constexpr double rate = 44100.0;
constexpr juce::int64 sixHours = (juce::int64) (6.0 * 3600.0 * rate);

// A reader that claims `claimed` frames and holds `real` of them: a ramp. Past
// its real end it either reports failure (`knowsItsEnd`) or fills zeros and
// says all is well, as a FLAC or .a3mkv reader does.
class FakeReader : public juce::AudioFormatReader
{
public:
	FakeReader (juce::int64 claimed, juce::int64 real, bool knowsItsEnd, int channels = 2)
		: juce::AudioFormatReader (nullptr, "fake"), realFrames (real), failsAtEnd (knowsItsEnd)
	{
		sampleRate = rate;
		numChannels = (unsigned int) channels;
		bitsPerSample = 32;
		usesFloatingPointData = true;
		lengthInSamples = claimed;
	}

	bool readSamples (int* const* dest, int numDestChannels, int offset, juce::int64 start, int num) override
	{
		bool pastEnd = false;
		for (int ch = 0; ch < numDestChannels; ++ch)
		{
			if (dest[ch] == nullptr)
				continue;
			auto* out = reinterpret_cast<float*> (dest[ch]) + offset;
			for (int i = 0; i < num; ++i)
			{
				const auto at = start + i;
				pastEnd = pastEnd || at >= realFrames;
				out[i] = at < realFrames ? value (at, ch) : 0.0f;
			}
		}
		++reads;
		return ! (pastEnd && failsAtEnd);
	}

	static float value (juce::int64 at, int ch) { return (float) ((at % 1000) + ch) / 1000.0f; }

	juce::int64 realFrames;
	bool failsAtEnd;
	int reads = 0;
};

struct Run
{
	std::optional<juce::AudioBuffer<float>> frames;
	juce::int64 peakBytes = 0, endBytes = 0;
};

Run decode (FakeReader& reader, juce::int64 limit, int channels = 2, bool cancelled = false)
{
	Run run;
	run.frames = decodeGrowing (reader, channels, limit, [cancelled] { return cancelled; },
	                            [&run] (juce::int64 delta) { run.endBytes += delta; run.peakBytes = std::max (run.peakBytes, run.endBytes); });
	return run;
}
}

TEST (DecodeGrowing, ALyingLengthCostsOnlyTheRealAudio)
{
	FakeReader reader (sixHours, (juce::int64) rate, true);   // 1 s of audio, claims 6 h
	auto run = decode (reader, maxStemFrames (rate));

	ASSERT_TRUE (run.frames.has_value());
	// The real second plus at most the piece the reader failed in.
	EXPECT_GE (run.frames->getNumSamples(), (int) rate);
	EXPECT_LE (run.frames->getNumSamples(), (int) rate + piece);
	// Peak: the buffer as it grew, a few times the audio -- not the claimed 7.6 GB.
	EXPECT_LT (run.peakBytes, 4 * (juce::int64) (rate + piece) * bytesPerFrame (2));
	EXPECT_EQ (run.endBytes, (juce::int64) run.frames->getNumSamples() * bytesPerFrame (2));
}

TEST (DecodeGrowing, AReaderThatFillsZerosPastItsEndCostsAtMostTheCap)
{
	FakeReader reader (sixHours, (juce::int64) rate, false);
	const juce::int64 smallCap = 10 * piece;
	auto run = decode (reader, smallCap);

	ASSERT_TRUE (run.frames.has_value());
	EXPECT_EQ (run.frames->getNumSamples(), smallCap);
	EXPECT_LE (run.peakBytes, smallCap * bytesPerFrame (2));
}

TEST (DecodeGrowing, ANormalFileLoadsIdentically)
{
	const int length = 3 * piece + 1234;   // not a multiple of the piece
	FakeReader reader (length, length, true);
	auto run = decode (reader, length);

	ASSERT_TRUE (run.frames.has_value());
	ASSERT_EQ (run.frames->getNumSamples(), length);
	ASSERT_EQ (run.frames->getNumChannels(), 2);
	for (int ch = 0; ch < 2; ++ch)
		for (int i = 0; i < length; i += 997)
			ASSERT_EQ (run.frames->getSample (ch, i), FakeReader::value (i, ch)) << ch << " " << i;
	EXPECT_EQ (run.frames->getSample (1, length - 1), FakeReader::value (length - 1, 1));
}

TEST (DecodeGrowing, AMonoStemStaysMono)
{
	const int length = piece + 10;
	FakeReader reader (length, length, true, 1);
	auto run = decode (reader, length, 1);

	ASSERT_TRUE (run.frames.has_value());
	EXPECT_EQ (run.frames->getNumChannels(), 1);
	EXPECT_EQ (run.frames->getNumSamples(), length);
	EXPECT_EQ (run.frames->getSample (0, length - 1), FakeReader::value (length - 1, 0));
}

TEST (DecodeGrowing, ACancelledDecodeHoldsNothing)
{
	FakeReader reader (10 * piece, 10 * piece, true);
	auto run = decode (reader, 10 * piece, 2, true);

	EXPECT_FALSE (run.frames.has_value());
	EXPECT_EQ (reader.reads, 0);
	EXPECT_EQ (run.peakBytes, 0);
}

TEST (DecodeGrowing, AnEmptyLimitReadsAndHoldsNothing)
{
	FakeReader reader (sixHours, sixHours, true);
	auto run = decode (reader, 0);

	ASSERT_TRUE (run.frames.has_value());
	EXPECT_EQ (run.frames->getNumSamples(), 0);
	EXPECT_EQ (reader.reads, 0);
}

