// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "DeckLevels.h"

#include "Buses.h"

#include <algorithm>
#include <cmath>

// Moved from Remote.cpp unchanged (S2, 2026-12-06).
namespace remote
{
	float rmsOf (double sumOfSquares, long long samples)
	{
		return samples > 0 ? (float) std::sqrt (sumOfSquares / samples) : 0.0f;
	}

	Block measure (const float* samples, int count)
	{
		Block block;
		block.samples = count;
		for (int i = 0; i < count; ++i)
		{
			block.peak = std::max (block.peak, std::abs (samples[i]));
			block.squares += (double) samples[i] * samples[i];
		}
		return block;
	}

	// Both are linear gains, so scaling the measurement is exact for the stem
	// alone: peak by the gain, the squares by its square.
	Block sentToBus (const Block& afterKnob, float fader)
	{
		const auto gain = buses::sendGain (fader);
		return { afterKnob.peak * gain, afterKnob.squares * gain * gain, afterKnob.samples };
	}

	Block beforeFader (const Block& afterKnob)
	{
		return sentToBus (afterKnob, 1.0f);
	}

	void LevelTap::add (const Block& block)
	{
		if (block.peak > peak.load())
			peak = block.peak;
		squares = squares.load() + block.squares;
		samples = samples.load() + block.samples;
	}

	Level LevelTap::pop()
	{
		const auto p = peak.exchange (0.0f);
		const auto s = squares.exchange (0.0);
		const auto n = samples.exchange (0LL);
		return { p, rmsOf (s, n) };
	}
}
