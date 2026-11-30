// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "StickNavigator.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace stick
{
	double repeatSeconds (float amount)
	{
		const auto t = std::pow ((double) std::clamp (amount, 0.0f, 1.0f), rateCurve);
		return slowestRepeatSeconds + (fastestRepeatSeconds - slowestRepeatSeconds) * t;
	}

	namespace
	{
		// The dominant axis' direction, and how far past the deadzone it is (0..1); none at rest.
		std::pair<Step, float> directionOf (float x, float y)
		{
			const auto horizontal = std::abs (x) > std::abs (y);
			const auto reach = horizontal ? std::abs (x) : std::abs (y);
			if (reach <= deadzone)
				return { {}, 0.0f };
			Step step;
			if (horizontal)
				step.dx = x > 0.0f ? 1 : -1;
			else
				step.dy = y > 0.0f ? 1 : -1;
			return { step, std::min (1.0f, (reach - deadzone) / (1.0f - deadzone)) };
		}
	}

	// From the step's own time, not the last reading's: a late tick does not stretch the next
	// interval, and one missed by a long stall gives one step, not a burst.
	std::optional<Step> Navigator::update (float x, float y, double nowSeconds)
	{
		const auto [step, amount] = directionOf (x, y);
		const auto atRest = step == Step {};
		const auto fresh = ! (step == held);
		held = step;
		if (atRest)
			return std::nullopt;
		if (! fresh && nowSeconds < nextAt)
			return std::nullopt;
		nextAt = (fresh ? nowSeconds : std::max (nextAt, nowSeconds - repeatSeconds (amount))) + repeatSeconds (amount);
		return step;
	}
}
