// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "A3mkvStemReader.h"

#include <algorithm>

std::unique_ptr<A3mkvStemReader> A3mkvStemReader::open (const juce::File& file, int slot)
{
	if (slot < 0 || slot >= 4)
		return nullptr;
	auto decoder = a3t::TrackDecoder::open (file, slot + 1);
	if (decoder == nullptr || decoder->sampleRate() <= 0 || decoder->channels() <= 0)
		return nullptr;

	std::unique_ptr<A3mkvStemReader> reader (new A3mkvStemReader (std::move (decoder)));
	reader->sampleRate = reader->decoder->sampleRate();
	reader->numChannels = (unsigned int) reader->decoder->channels();
	reader->lengthInSamples = reader->decoder->lengthFrames();
	reader->bitsPerSample = 32;
	reader->usesFloatingPointData = true;
	return reader;
}

A3mkvStemReader::A3mkvStemReader (std::unique_ptr<a3t::TrackDecoder> decoderToUse)
	: juce::AudioFormatReader (nullptr, "a3mkv"), decoder (std::move (decoderToUse))
{
}

bool A3mkvStemReader::positionAt (juce::int64 frame)
{
	if (frame == nextFrame)
		return true;
	nextFrame = -1;
	if (! decoder->seek (frame))
		return false;
	nextFrame = frame;
	return true;
}

bool A3mkvStemReader::readSamples (int* const* destChannels, int numDestChannels, int startOffsetInDestBuffer,
								   juce::int64 startSampleInFile, int numSamples)
{
	if (numSamples <= 0)
		return true;   // nothing asked, nothing written

	const auto fileChannels = (int) numChannels;
	scratch.resize ((size_t) fileChannels);
	for (auto& channel : scratch)
		channel.assign ((size_t) numSamples, 0.0f);

	// What lies inside the file; before its start and past its end stays zero.
	// Compared, not negated: -INT64_MIN overflows.
	const juce::int64 lead = startSampleInFile >= 0 ? 0
		: startSampleInFile <= -(juce::int64) numSamples ? (juce::int64) numSamples
		: -startSampleInFile;
	const juce::int64 from = startSampleInFile + lead;
	const juce::int64 inside = lead >= numSamples ? 0 : std::min<juce::int64> (numSamples - lead, lengthInSamples - from);
	const auto wanted = (int) std::max<juce::int64> (0, inside);
	bool ok = true;

	if (wanted > 0 && positionAt (from))
	{
		std::vector<float*> planes ((size_t) fileChannels);
		for (int done = 0; done < wanted;)
		{
			for (int c = 0; c < fileChannels; ++c)
				planes[(size_t) c] = scratch[(size_t) c].data() + lead + done;
			const auto got = decoder->read (planes.data(), wanted - done);
			if (got <= 0)
				break;
			done += got;
			nextFrame += got;
		}
	}
	else if (wanted > 0)
		ok = false;

	for (int channel = 0; channel < numDestChannels; ++channel)
	{
		if (destChannels[channel] == nullptr)
			continue;
		auto* dest = reinterpret_cast<float*> (destChannels[channel]) + startOffsetInDestBuffer;
		if (channel < fileChannels)
			std::copy_n (scratch[(size_t) channel].data(), numSamples, dest);
		else
			std::fill_n (dest, numSamples, 0.0f);
	}
	return ok && ! decoder->failed();
}
