// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_core/juce_core.h>

#include <map>
#include <optional>
#include <utility>

// The grid the library's BPM column shows. An .a3mkv's own grid (with the
// sidecar's correction) is what a deck would play (spec 4), so it comes first;
// everything else uses the analysis cache's. Nothing is analysed or cached here.
// Reading a file's grid opens its a3t.json, which a list that is painted often
// must not repeat, so each result is kept until the file or its sidecar
// changes. Normally no audio is decoded; a damaged or newer .a3mkv (or one whose
// a3t.json length disagrees with the container) is decoded in full once, on the
// message thread, per path and modification time. Message thread only.
class LibraryGrids
{
public:
	// `Grid` is any {bpm, firstBeat} aggregate (BeatGrid). `cacheGrid` is what
	// the analysis cache says for the set: used when the file has no grid of its
	// own, or is no .a3mkv.
	template <typename Grid>
	std::optional<Grid> find (const juce::File& firstStemFile, const std::optional<Grid>& cacheGrid)
	{
		if (const auto own = ownGrid (firstStemFile))
			return Grid { own->first, own->second };
		return cacheGrid;
	}

private:
	using BpmAndFirstBeat = std::pair<double, double>;

	struct Entry
	{
		juce::Time fileTime, sidecarTime;
		std::optional<BpmAndFirstBeat> grid;
	};

	std::optional<BpmAndFirstBeat> ownGrid (const juce::File& firstStemFile);

	std::map<juce::String, Entry> memo;
};
