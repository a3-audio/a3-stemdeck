// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <optional>

// What the strip over the deck's eight cue keys shows (Plan 12, task 12.7): a letter per key, A to H as
// on a CDJ, and the cue's colour where it has one. Pure: no JUCE. Display only: the keys below act.
//
// The deck has no hot cues today, only its one CUE point, so nothing sets a colour yet and the strip
// shows plain letters. setColour is the hook for the hot cues' data when they exist.
class CueStripModel
{
public:
	static constexpr int count = 8;

	struct Entry
	{
		const char* label = "";
		std::optional<std::uint32_t> argb;   // none: the strip's plain text colour
	};

	CueStripModel();

	const Entry& entry (int index) const { return entries[(std::size_t) index]; }
	// Out of range: nothing.
	void setColour (int index, std::optional<std::uint32_t> argb);

private:
	std::array<Entry, count> entries;
};
