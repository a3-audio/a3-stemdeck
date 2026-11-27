// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "CachedGrid.h"
#include "StemEvents.h"

#include <a3t/Events.h>
#include <a3t/Model.h>

#include <optional>
#include <vector>

// The one place where a3t data (what an .a3mkv carries) and StemDeck's own
// types meet. Pure: reads and builds values, touches no file.
namespace a3tadapter
{
	// A home-pose change of one stem, as the file plans it (setpos / resetpos).
	struct PositionEvent
	{
		int stem = 0;
		double beat = 0.0;
		bool reset = false;   // resetpos: back to the stem's default; carries no pose
		float azimuth = 0.0f, elevation = 0.0f;
	};

	// The shots among the events, as StemDeck's own; sorted by (beat, stem), at most
	// stemevents::maxEvents. Bad values read as the stemevents file loader reads them.
	std::vector<stemevents::Event> shotsFrom (const std::vector<a3t::Event>&);

	// The active setpos/resetpos events, sorted by (stem, beat); of two on one slot
	// the later in the input wins. Hostile values dropped or clamped.
	std::vector<PositionEvent> positionsFrom (const std::vector<a3t::Event>&);

	// `shots` as a3t shots, plus every non-shot event of `keepOthersFrom` unchanged.
	std::vector<a3t::Event> toA3t (const stemevents::EventList& shots, const std::vector<a3t::Event>& keepOthersFrom);

	// None without a grid, or with one outside what a track can be: a bpm outside
	// 20..400, or a first beat not within a day of the start (NaN included).
	std::optional<CachedGrid::Entry> gridFrom (const a3t::Analysis&);

	// The earliest memory cue (hot and load cues are not it), in seconds.
	std::optional<double> memoryCueSeconds (const std::vector<a3t::Cue>&);

	// The analysis with its grid replaced by the entry; the old grid's `extra` stays.
	a3t::Analysis analysisWithGrid (a3t::Analysis, const CachedGrid::Entry&);
}
