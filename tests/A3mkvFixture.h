// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <a3t/Writer.h>
#include <TestAudio.h>   // a3-mkv-format's: TempDir and writeTestWav

// A small .a3mkv (original + four stems, synthetic sines) for the library scan
// tests; `name` may sit in a sub-folder of the temp dir, which is created.
inline juce::File makeA3mkv (TempDir& temp, const juce::String& name, a3t::A3tData data = {}, double seconds = 2.0)
{
	constexpr int rate = 44100;
	const auto frames = (juce::int64) (seconds * rate);
	const auto output = temp.dir.getChildFile (name);
	output.getParentDirectory().createDirectory();

	// The WAVs sit in a folder of their own: the library scan must not see them.
	const auto sources = temp.dir.getChildFile ("fixture-sources-" + juce::Uuid().toString());
	sources.createDirectory();

	a3t::WriteRequest request;
	request.original = writeTestWav (sources, "original.wav", rate, 2, 16, frames, 440.0);
	request.stems.resize ((size_t) a3t::numStems);
	for (int s = 0; s < a3t::numStems; ++s)
		request.stems[(size_t) s] = writeTestWav (sources, "stem" + juce::String (s) + ".wav", rate, 2, 16, frames, 220.0 + 110.0 * s);
	if (data.uuid.isEmpty())
		data.uuid = juce::Uuid().toString();
	request.data = std::move (data);
	request.output = output;

	const auto result = a3t::writeTrack (request);
	sources.deleteRecursively();
	if (! result.ok)
		throw std::runtime_error ("cannot write " + output.getFullPathName().toStdString() + ": " + result.error.toStdString());
	return output;
}

// Replaces `from` with `to` (same length) inside a file: how a damaged or newer a3t.json is made.
inline void patchBytes (const juce::File& file, const juce::String& from, const juce::String& to)
{
	juce::MemoryBlock bytes;
	file.loadFileAsData (bytes);
	const auto text = from.toStdString();
	const std::string content (static_cast<const char*> (bytes.getData()), bytes.getSize());
	const auto at = content.find (text);
	if (at == std::string::npos || from.length() != to.length())
		throw std::runtime_error ("cannot patch " + file.getFileName().toStdString());
	bytes.copyFrom (to.toRawUTF8(), (size_t) at, (size_t) to.length());
	file.replaceWithData (bytes.getData(), bytes.getSize());
}
