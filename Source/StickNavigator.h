// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <optional>

// The deck's joystick as a navigator (plan 12, Task 12.5; decided 2026-11-30: it clicks through
// lists and menus, the sphere stays touch only). Pure: no JUCE, no allocation, the clock is the
// caller's, so a panel's poll or a screen's timer can call it at any rate.
//
// A deflection is a held arrow: the first step comes the moment the stick leaves the deadzone, then
// it repeats while held, slowly near the deadzone and faster the further the stick is pushed. One
// axis at a time: the one deflected most wins, so a diagonal never steps twice. A change of
// direction is a new first step; back in the deadzone, nothing.
namespace stick
{
	// A share of a full deflection read as rest: a spring-centred stick never rests at exactly 0.
	constexpr float deadzone = 0.2f;
	// The repeat interval just past the deadzone and at full deflection.
	constexpr double slowestRepeatSeconds = 0.4;
	constexpr double fastestRepeatSeconds = 0.08;
	// How the interval falls with the deflection: 1 straight, above 1 stays slow longer.
	constexpr double rateCurve = 2.0;

	// One step: `dx` +1 right, -1 left; `dy` +1 up (forward), -1 down. Only one of them is set.
	struct Step
	{
		int dx = 0, dy = 0;
		bool operator== (const Step& o) const { return dx == o.dx && dy == o.dy; }
	};

	// The interval between repeats at a deflection of `amount` (0..1, past the deadzone).
	double repeatSeconds (float amount);

	class Navigator
	{
	public:
		// One reading: the stick's `x` (right) and `y` (forward) in -1..1 at `nowSeconds`. A step
		// when one is due.
		std::optional<Step> update (float x, float y, double nowSeconds);

	private:
		Step held;
		double nextAt = 0.0;
	};
}
