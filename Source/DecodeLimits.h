// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>

// Every length a file offers (container Duration, FLAC frame headers,
// a3t.json) is its author's claim, not a measurement: a 44 KB file can claim
// six hours. The deck therefore sizes nothing from a claim alone. A stem is
// refused when its claim is beyond a cap that fits a DJ set, and what is
// held is grown from what the reader actually delivered.
namespace decodelimits
{
	// The longest stem the deck decodes into RAM, in seconds at the file's rate.
	// Stereo float at 44.1 kHz: 1.27 GB per stem at 60 minutes.
	constexpr double maxStemSeconds = 60.0 * 60.0;

	// What one set may hold decoded: four stems of the longest stem, stereo,
	// at 44.1 kHz, with some room (4 x 1.27 GB = 5.1 GB).
	constexpr std::int64_t maxSetBytes = std::int64_t { 6 } << 30;

	constexpr std::int64_t bytesPerFrame (int channels) { return (std::int64_t) channels * (std::int64_t) sizeof (float); }

	inline std::int64_t maxStemFrames (double sampleRate)
	{
		return sampleRate > 0.0 ? (std::int64_t) (maxStemSeconds * sampleRate) : 0;
	}

	// The frames to iterate for a claimed length: never past the cap.
	inline std::int64_t cappedFrames (std::int64_t claimedFrames, double sampleRate)
	{
		return std::clamp<std::int64_t> (claimedFrames, 0, maxStemFrames (sampleRate));
	}

	// Empty if a stem claiming `claimedFrames` may be decoded; else why not. Nothing
	// is allocated to find out. `bytesClaimedBefore`: the set's other stems so far.
	inline std::string refusal (std::int64_t claimedFrames, double sampleRate, int channels,
	                            std::int64_t bytesClaimedBefore, std::int64_t setByteBudget = maxSetBytes)
	{
		if (claimedFrames > maxStemFrames (sampleRate))
			return "claims " + std::to_string ((std::int64_t) ((double) claimedFrames / sampleRate / 60.0))
			     + " minutes; the deck decodes at most " + std::to_string ((std::int64_t) (maxStemSeconds / 60.0)) + " minutes a stem";
		// Compared as a division: a claim near INT64_MAX must not overflow the product.
		const auto room = setByteBudget - bytesClaimedBefore;
		if (room < 0 || claimedFrames > room / bytesPerFrame (channels))
			return "the set would need more than " + std::to_string (setByteBudget >> 20) + " MiB of memory";
		return {};
	}
}
