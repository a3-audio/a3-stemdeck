// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "JogStepper.h"

#include <vector>

using jog::JogStepper;

namespace
{
	constexpr double detent = 1.0 / jog::editorStepsPerTurn;   // in turns
}

TEST (JogStepper, StepperAccumulatesFractionsIntoWholeSteps)
{
	JogStepper stepper;
	EXPECT_EQ (stepper.turn (detent * 0.4), 0);
	EXPECT_EQ (stepper.turn (detent * 0.4), 0);
	EXPECT_EQ (stepper.turn (detent * 0.4), 1) << "1.2 detents make one";
	EXPECT_EQ (stepper.turn (detent * 3.0), 3);
	EXPECT_EQ (stepper.turn (-detent * 2.0), -2) << "backwards is negative";
	EXPECT_EQ (stepper.turn (1.0), jog::editorStepsPerTurn) << "a whole turn is the named count";
	EXPECT_EQ (stepper.turn (0.0), 0);
}

TEST (JogStepper, StepperKeepsRemainderAcrossCalls)
{
	JogStepper stepper;
	EXPECT_EQ (stepper.turn (detent * 1.7), 1);
	EXPECT_EQ (stepper.turn (detent * 0.4), 1) << "0.7 left over and 0.4 make the next one";
	EXPECT_EQ (stepper.turn (detent * 0.8), 0) << "0.1 + 0.8 is not yet a detent";
	EXPECT_EQ (stepper.turn (detent * 0.2), 1);

	// A burst of tiny turns (a slow hand, a trackpad) loses nothing.
	JogStepper slow;
	auto total = 0;
	for (int i = 0; i < 100; ++i)
		total += slow.turn (detent * 0.05);
	EXPECT_EQ (total, 5);

	// Another stepper's count per turn.
	JogStepper coarse (4);
	EXPECT_EQ (coarse.turn (0.5), 2);
}

TEST (JogStepper, ReversalStartsAfreshAndResetForgets)
{
	JogStepper stepper;
	EXPECT_EQ (stepper.turn (detent * 0.9), 0);
	EXPECT_EQ (stepper.turn (-detent * 1.0), -1) << "the way back is not eaten by the 0.9 forward";
	EXPECT_EQ (stepper.turn (detent * 0.5), 0);
	stepper.reset();
	EXPECT_EQ (stepper.turn (detent * 0.6), 0) << "after a reset the 0.5 is gone";
	EXPECT_EQ (stepper.turn (detent * 0.4), 1);
}

TEST (JogStepper, AWheelNotchIsOneDetent)
{
	JogStepper stepper;
	EXPECT_EQ (stepper.turn (jog::turnsOfWheel (jog::wheelDeltaPerNotch)), 1);
	EXPECT_EQ (stepper.turn (jog::turnsOfWheel (-jog::wheelDeltaPerNotch)), -1);
	EXPECT_EQ (stepper.turn (jog::turnsOfWheel (jog::wheelDeltaPerNotch * 3.0)), 3);
	EXPECT_EQ (stepper.turn (jog::turnsOfWheel (jog::wheelDeltaPerNotch * 0.5)), 0) << "half a notch (a trackpad)";
	EXPECT_EQ (stepper.turn (jog::turnsOfWheel (jog::wheelDeltaPerNotch * 0.5)), 1);
}

TEST (JogStepper, StepIsABeatTheSnapOrABarWithShift)
{
	EXPECT_EQ (jog::stepBeats (std::nullopt, false), 1.0) << "no snap: a beat";
	EXPECT_EQ (jog::stepBeats (0.5, false), 0.5) << "SNAP 1/8";
	EXPECT_EQ (jog::stepBeats (0.25, false), 0.25) << "SNAP 1/16";
	EXPECT_EQ (jog::stepBeats (1.0, false), 1.0) << "SNAP 1/4";
	EXPECT_EQ (jog::stepBeats (std::nullopt, true), jog::shiftStepBeats) << "SHIFT: a bar";
	EXPECT_EQ (jog::stepBeats (0.25, true), jog::shiftStepBeats) << "SHIFT wins over the snap";
	EXPECT_EQ (jog::shiftStepBeats, 4.0);
}

TEST (JogStepper, LandedBeatStaysOnTheStepsLines)
{
	EXPECT_EQ (jog::landedBeat (3.0, 1.0, 1), 4.0);
	EXPECT_EQ (jog::landedBeat (3.0, 1.0, -2), 1.0);
	EXPECT_EQ (jog::landedBeat (3.0, 1.0, 0), 3.0);
	EXPECT_EQ (jog::landedBeat (3.3, 1.0, 1), 4.0) << "off a line: the next line forward";
	EXPECT_EQ (jog::landedBeat (3.3, 1.0, -1), 3.0) << "off a line: the next line back";
	EXPECT_EQ (jog::landedBeat (3.3, 1.0, 2), 5.0);
	EXPECT_EQ (jog::landedBeat (3.3, 0.25, 1), 3.5);
	EXPECT_EQ (jog::landedBeat (3.3, 0.25, -1), 3.25);
	EXPECT_EQ (jog::landedBeat (5.0, 4.0, 1), 8.0) << "a bar step lands on the bar's one";
	EXPECT_EQ (jog::landedBeat (5.0, 4.0, -1), 4.0);
	EXPECT_EQ (jog::landedBeat (-0.4, 1.0, -1), -1.0) << "before the first beat";
	EXPECT_EQ (jog::landedBeat (-0.4, 1.0, 1), 0.0);
	// A seek a sample off the line counts as on it.
	EXPECT_EQ (jog::landedBeat (3.0 - 1.0e-5, 1.0, 1), 4.0);
	EXPECT_EQ (jog::landedBeat (3.0 + 1.0e-5, 1.0, -1), 2.0);
}
