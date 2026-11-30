// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "MotionLite.h"

#include <optional>

// The jog in the 3D editor (plan 12, Task 12.6): while the sheet is open and the deck stands, the jog
// moves the playhead in steps of the beat grid, a step a detent, as a CDJ's beat jump. Pure: no JUCE,
// no allocation, so a panel's poll, a screen's wheel and a test call it alike.
//
// A jog reports turns (the screen's wheel: a share of a turn; a panel's encoder: counts). The
// stepper makes whole detents of them: what is left over waits for the next turn in the same
// direction, a turn the other way starts afresh, so a hand that reverses is not held back by a
// fraction of the way it came.
namespace jog
{
	// Detents in one turn of the jog in the editor: a step every 22.5 degrees.
	constexpr int editorStepsPerTurn = 16;
	// The step with SHIFT: a bar, so a hand crosses the track quickly. Without SHIFT the step is the
	// finest the editor places on: a beat, or the snap's step when one is set (SNAP 1/8, 1/16).
	constexpr double shiftStepBeats = motionlite::beatsPerBar;
	constexpr double plainStepBeats = 1.0;
	// Without a beat grid there are no beats: a step is the time of a beat at 120 BPM.
	constexpr double noGridSecondsPerBeat = 0.5;
	// A mouse wheel's notch as JUCE reports it on X11 (50 / 256 of a unit): one detent.
	constexpr double wheelDeltaPerNotch = 50.0 / 256.0;
	// A playhead this close to a step's line (in steps) is on it: a seek lands on a whole sample, a
	// hair before or after the beat it was sent to.
	constexpr double onLineTolerance = 1.0e-3;

	class JogStepper
	{
	public:
		explicit JogStepper (int stepsPerTurn = editorStepsPerTurn);

		// The whole detents in `turns` and what was left over before; + forward.
		int turn (double turns);
		// A new touch: nothing left over.
		void reset() { remainder = 0.0; }

	private:
		double stepsPerTurn;
		double remainder = 0.0;   // in detents
	};

	// The turns a mouse wheel's `deltaY` stands for: a notch is a detent.
	double turnsOfWheel (double deltaY);

	// A step in beats: a bar with SHIFT, else the snap's step, else a beat.
	double stepBeats (std::optional<double> snapBeats, bool shift);

	// The beat `steps` steps of `stepBeats` from `fromBeat`, on the step's lines (whole multiples of it,
	// counted from beat 0). Off a line, the first step lands on the next line in its direction.
	double landedBeat (double fromBeat, double stepBeats, int steps);
}
