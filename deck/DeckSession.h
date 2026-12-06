// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_core/juce_core.h>
#include "Buses.h"

#include <array>

// A deck's part of the session (Session.h): where it was, its loop and cue,
// its tempo, and each stem's mix and spatial values. DeckHost gathers and
// restores it; the app writes it into its session file. Moved out of
// Session.h unchanged (S2, 2026-12-06), so the engine does not carry the file.

struct StemMixState
{
	double gainDb = 0.0;
	bool muted = false;
	unsigned buses = 0;     // bit per bus (Buses.h)
	bool cue = false;       // the stem's cue send, apart from the buses

	// The stem's place in the deck's spatial engine (DeckSpatial::Controls).
	double azimuth = 0.0, elevation = 0.0;        // home direction, degrees; azimuth -180..180, elevation -90..90
	double width = 60.0;                          // degrees, 0..360 (IEM StereoEncoder)
	double lengthBars = 4.0;                      // one-shot length: 0.25, 0.5, 1, 2, 4 or 8 bars
	double aux = 0.0;                             // send to the deck's AUX bus, 0..1; one-deck sessions only
	bool reversed = false;                        // ORBIT turns the other way, CROSS jumps backwards (a sideways swipe on a shape pad)
	double speed = 1.0;                           // the shots' tempo step: 0.25, 0.5, 1, 2 or 4 (an up/down swipe on a shape pad)
};

struct DeckSession
{
	juce::String setId;     // the set's first stem file, relative to the library; empty: deck empty
	double position = 0.0;
	bool playing = false;
	double cuePoint = 0.0;
	bool quantize = true;       // QUANTIZE: jumps, cue and loop edges snap to the grid
	bool eventsEnabled = true;  // EVENTS: the track's prepared events fire
	juce::Range<double> loop;   // empty: no loop
	bool repeat = false;
	bool continuePlay = false;  // CONTINUE (PlayMode.h); one-deck sessions only

	double tempo = 1.0;         // the fader's ratio
	double tempoRange = 0.08;
	bool vinyl = true;
	bool sync = false;
	bool keyLock = false;       // tempo changes keep the pitch

	std::array<StemMixState, buses::stemsPerDeck> stems;
	double faderDb = 0.0;
};
