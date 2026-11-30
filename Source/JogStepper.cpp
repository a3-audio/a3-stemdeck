// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "JogStepper.h"

#include <cmath>

namespace jog
{
	namespace
	{
		// Float sums of fractions (0.4 + 0.4 + 0.4) fall a hair short of the whole they make.
		constexpr double wholeTolerance = 1.0e-9;
	}

	JogStepper::JogStepper (int perTurn) : stepsPerTurn ((double) perTurn) {}

	int JogStepper::turn (double turns)
	{
		const auto detents = turns * stepsPerTurn;
		if (remainder * detents < 0.0)
			remainder = 0.0;
		remainder += detents;
		const auto whole = std::trunc (remainder + (remainder > 0.0 ? wholeTolerance : -wholeTolerance));
		remainder -= whole;
		return (int) whole;
	}

	double turnsOfWheel (double deltaY)
	{
		return deltaY / wheelDeltaPerNotch / (double) editorStepsPerTurn;
	}

	double stepBeats (std::optional<double> snapBeats, bool shift)
	{
		if (shift)
			return shiftStepBeats;
		return snapBeats && *snapBeats > 0.0 ? *snapBeats : plainStepBeats;
	}

	double landedBeat (double fromBeat, double step, int steps)
	{
		if (steps == 0 || step <= 0.0)
			return fromBeat;
		const auto lines = fromBeat / step;
		const auto from = steps > 0 ? std::floor (lines + onLineTolerance) : std::ceil (lines - onLineTolerance);
		return (from + (double) steps) * step;
	}
}
