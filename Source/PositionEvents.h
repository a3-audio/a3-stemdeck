// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "EventScheduler.h"
#include "SpatialLaw.h"

#include <optional>
#include <vector>

// An .a3mkv's home-pose changes (setpos / resetpos, spec 6) as StemDeck plays
// them. Free of JUCE and of a3t, so the audio thread's DeckMotion can hold them.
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

	// A playhead this close below a position's beat is at it: the scheduler's start
	// tolerance, so a shot and a setpos on one beat apply in the same block.
	constexpr double positionTolerance = stemevents::EventScheduler::startTolerance;

	// The stem's home at `beat` (spec 6, plan D3): the last of its positions at or
	// before the beat (positionTolerance); of two on one beat the later in the list.
	// A setpos is its azimuth and elevation with the settings' width; a resetpos, no
	// position yet, or no beat (no grid) is the settings home. A function of the beat
	// alone, so a jump needs no replay. No allocation: it runs on the audio thread.
	inline spatial::Pose homeAt (const PositionEvent* positions, int count, int stem, std::optional<double> beat,
								 spatial::Pose settingsHome)
	{
		if (! beat)
			return settingsHome;
		const PositionEvent* inForce = nullptr;
		for (int i = 0; i < count; ++i)
		{
			const auto& p = positions[i];
			if (p.stem == stem && p.beat <= *beat + positionTolerance && (inForce == nullptr || p.beat >= inForce->beat))
				inForce = &p;
		}
		if (inForce == nullptr || inForce->reset)
			return settingsHome;
		return { inForce->azimuth, inForce->elevation, settingsHome.width };
	}

	inline spatial::Pose homeAt (const std::vector<PositionEvent>& positions, int stem, std::optional<double> beat,
								 spatial::Pose settingsHome)
	{
		return homeAt (positions.data(), (int) positions.size(), stem, beat, settingsHome);
	}
}
