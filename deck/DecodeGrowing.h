// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include "DecodeLimits.h"

#include <algorithm>
#include <limits>
#include <new>
#include <optional>

namespace decodelimits
{
	// Growth step of a decode: what is read, and appended, at a time.
	constexpr int piece = 1 << 16;

	// A stem read into memory by what the reader delivers. The buffer grows by
	// doubling (from `piece`) but never past `frameLimit`, so a claim that is
	// false costs the real audio, not the claim. It stops at the first read the
	// reader reports as failed (the end, for a reader that knows its end), after
	// keeping that piece: what a reader wrote before failing is kept, as before.
	// `stop` is asked before each piece; `onBytes (delta)` hears every change of
	// the buffer's size (the grown and the trimmed). Nullopt if stopped.
	template <class Stop, class OnBytes>
	std::optional<juce::AudioBuffer<float>> decodeGrowing (juce::AudioFormatReader& reader, int channels, std::int64_t frameLimit,
	                                                      Stop&& stop, OnBytes&& onBytes)
	{
		juce::AudioBuffer<float> frames;
		const auto limit = (int) std::clamp<std::int64_t> (frameLimit, 0, std::numeric_limits<int>::max());
		int capacity = 0, filled = 0;

		const auto resize = [&] (int frameCount) -> bool
		{
			try
			{
				frames.setSize (channels, frameCount, true, true, false);
			}
			catch (const std::bad_alloc&)
			{
				return false;
			}
			onBytes ((std::int64_t) (frameCount - capacity) * bytesPerFrame (channels));
			capacity = frameCount;
			return true;
		};

		while (filled < limit)
		{
			if (stop())
				return std::nullopt;

			const auto count = std::min (piece, limit - filled);
			if (filled + count > capacity)
			{
				const auto doubled = capacity > (limit >> 1) ? limit : std::max (capacity * 2, piece);
				if (! resize (std::min (limit, std::max (filled + count, doubled))))
					break;   // cannot be held: what is held stays
			}

			const bool ok = reader.read (&frames, filled, count, filled, true, channels > 1);
			filled += count;
			if (! ok)
				break;
		}

		if (filled < capacity)
			resize (filled);
		return frames;
	}
}
