// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <JuceHeader.h>
#include <a3t/Audio.h>
#include <memory>
#include <vector>

// One stem of an .a3mkv set -- audio track slot + 1; track 0 is the Original
// and is never played -- decoded by a3t's decoder (FLAC, sample-exact seeks).
//
// One decoder per reader and nothing shared between readers of one file. A
// read that starts where the last one ended continues; any other start seeks.
// The player decodes whole stems into RAM at load (sequential reads); an
// analysis may read at random.
class A3mkvStemReader : public juce::AudioFormatReader
{
public:
	// `slot` 0..3. None if the file cannot be opened or has no such track.
	static std::unique_ptr<A3mkvStemReader> open (const juce::File& file, int slot);

	bool readSamples (int* const* destChannels, int numDestChannels, int startOffsetInDestBuffer,
					  juce::int64 startSampleInFile, int numSamples) override;

private:
	explicit A3mkvStemReader (std::unique_ptr<a3t::TrackDecoder> decoderToUse);
	bool positionAt (juce::int64 frame);

	std::unique_ptr<a3t::TrackDecoder> decoder;
	juce::int64 nextFrame = 0;   // where the decoder stands; -1 if unknown
	std::vector<std::vector<float>> scratch;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (A3mkvStemReader)
};
