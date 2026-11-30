// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "EditorAction.h"
#include "KeyboardBinding.h"
#include "StickNavigator.h"

#include <set>
#include <vector>

using stick::Navigator;
using stick::Step;

namespace
{
	constexpr double tick = 0.01;   // a screen's timer, 100 Hz

	// The steps a stick held at (x, y) gives over `seconds`, read every tick from `start`.
	std::vector<Step> held (Navigator& navigator, float x, float y, double seconds, double start = 1.0)
	{
		std::vector<Step> steps;
		for (double t = start; t < start + seconds; t += tick)
			if (const auto step = navigator.update (x, y, t))
				steps.push_back (*step);
		return steps;
	}
}

TEST (StickNavigator, DeadzoneIsQuiet)
{
	Navigator navigator;
	const auto inside = stick::deadzone * 0.9f;
	EXPECT_TRUE (held (navigator, 0.0f, 0.0f, 1.0).empty());
	EXPECT_TRUE (held (navigator, inside, 0.0f, 1.0).empty());
	EXPECT_TRUE (held (navigator, 0.0f, -inside, 1.0).empty());
	EXPECT_TRUE (held (navigator, inside * 0.7f, inside * 0.7f, 1.0).empty());
	EXPECT_FALSE (held (navigator, stick::deadzone * 1.2f, 0.0f, 1.0).empty()) << "just past it, it steps";
}

TEST (StickNavigator, FirstStepIsImmediate)
{
	Navigator navigator;
	EXPECT_FALSE (navigator.update (0.0f, 0.0f, 5.0));
	EXPECT_EQ (navigator.update (0.0f, 1.0f, 5.001), (Step { 0, 1 })) << "the moment it leaves the deadzone";
	EXPECT_FALSE (navigator.update (0.0f, 1.0f, 5.002)) << "then it waits for the repeat";
	EXPECT_EQ (navigator.update (0.0f, -0.5f, 5.003), (Step { 0, -1 })) << "another direction: a first step again";
	EXPECT_EQ (navigator.update (-0.6f, 0.0f, 5.004), (Step { -1, 0 }));
	EXPECT_EQ (navigator.update (0.7f, 0.0f, 5.005), (Step { 1, 0 }));
	EXPECT_FALSE (navigator.update (0.0f, 0.0f, 5.006));
	EXPECT_EQ (navigator.update (0.7f, 0.0f, 5.007), (Step { 1, 0 })) << "back from rest: at once";
}

TEST (StickNavigator, HoldRepeatsFasterWithMoreDeflection)
{
	EXPECT_DOUBLE_EQ (stick::repeatSeconds (0.0f), stick::slowestRepeatSeconds);
	EXPECT_DOUBLE_EQ (stick::repeatSeconds (1.0f), stick::fastestRepeatSeconds);
	for (int i = 1; i <= 100; ++i)
		EXPECT_LE (stick::repeatSeconds ((float) i / 100.0f), stick::repeatSeconds ((float) (i - 1) / 100.0f)) << i;

	Navigator gentle, full;
	const auto slow = held (gentle, 0.0f, 0.35f, 2.0);
	const auto fast = held (full, 0.0f, -1.0f, 2.0);
	EXPECT_GE (slow.size(), 3u) << "held, it repeats";
	EXPECT_GT (fast.size(), slow.size() * 2) << "pushed fully, much faster";
	for (const auto& step : fast)
		EXPECT_EQ (step, (Step { 0, -1 }));
	// Full deflection repeats at its interval, give or take a tick.
	EXPECT_NEAR ((double) fast.size(), 1.0 + 2.0 / stick::fastestRepeatSeconds, 2.0);
}

TEST (StickNavigator, DominantAxisWins)
{
	Navigator navigator;
	EXPECT_EQ (navigator.update (0.9f, 0.5f, 1.0), (Step { 1, 0 }));
	EXPECT_EQ (navigator.update (-0.3f, -0.8f, 1.01), (Step { 0, -1 }));
	Navigator diagonal;
	for (const auto& step : held (diagonal, -0.6f, 0.9f, 1.0))
		EXPECT_EQ (step, (Step { 0, 1 })) << "one axis at a time, never both";
}

//==============================================================================
// Without a joystick (a PC): the arrow keys deflect it fully while held, Enter is its push.
TEST (SimulatedStick, ArrowKeysDriveTheSimulatedStick)
{
	using keyboard::KeyboardBinding;
	for (const auto key : KeyboardBinding::arrowKeys())
	{
		EXPECT_TRUE (KeyboardBinding::binds (key)) << key;
		EXPECT_FALSE (KeyboardBinding::pressed (key, false)) << "an arrow gives no command, it deflects";
	}
	ASSERT_TRUE (KeyboardBinding::pressed (keyboard::enterKey, false));
	EXPECT_EQ (KeyboardBinding::pressed (keyboard::enterKey, false)->action, editor::Action::select());
	EXPECT_EQ (KeyboardBinding::pressed (keyboard::enterKey, false)->deck, keyboard::editorDeck);
	// No clash: the stick's keys are none of the table's characters or function keys.
	for (const auto key : { keyboard::arrowLeft, keyboard::arrowRight, keyboard::arrowUp, keyboard::arrowDown, keyboard::enterKey })
	{
		EXPECT_FALSE (keyboard::isFunctionKey (key));
		for (const auto other : KeyboardBinding::keys())
			if (other != keyboard::enterKey)
				EXPECT_NE (key, other);
	}

	KeyboardBinding binding;
	std::set<int> down;
	const auto isDown = [&down] (int key) { return down.count (key) > 0; };
	const auto deflection = [&] { const auto d = binding.stick(); return std::pair { d.x, d.y }; };

	down = { keyboard::arrowUp };
	EXPECT_TRUE (binding.update (isDown, false, false).empty());
	EXPECT_EQ (deflection(), std::pair (0.0f, 1.0f));
	down.insert (keyboard::arrowRight);
	binding.update (isDown, false, false);
	EXPECT_EQ (deflection(), std::pair (1.0f, 1.0f));
	down = { keyboard::arrowLeft, keyboard::arrowRight, keyboard::arrowDown };
	binding.update (isDown, true, false);
	EXPECT_EQ (deflection(), std::pair (0.0f, -1.0f)) << "opposite arrows cancel; SHIFT changes nothing";
	down.clear();
	binding.update (isDown, false, false);
	EXPECT_EQ (deflection(), std::pair (0.0f, 0.0f)) << "released: back at rest";

	down = { keyboard::enterKey };
	const auto push = binding.update (isDown, false, false);
	ASSERT_EQ (push.size(), 1u);
	EXPECT_EQ (push[0].action, editor::Action::select());
	EXPECT_TRUE (binding.update (isDown, false, false).empty()) << "held: one push";

	// Held Down through the navigator: a first step, then repeats; released, none.
	down = { keyboard::arrowDown };
	binding.update (isDown, false, false);
	Navigator navigator;
	const auto steps = held (navigator, binding.stick().x, binding.stick().y, 1.0);
	EXPECT_GT (steps.size(), 3u);
	EXPECT_EQ (steps.front(), (Step { 0, -1 }));
}

TEST (SimulatedStick, KeysIgnoredWhileTyping)
{
	keyboard::KeyboardBinding binding;
	std::set<int> down { keyboard::arrowDown, keyboard::enterKey };
	const auto isDown = [&down] (int key) { return down.count (key) > 0; };
	EXPECT_TRUE (binding.update (isDown, false, true).empty()) << "Enter in the search is the search's";
	EXPECT_EQ (binding.stick().y, 0.0f) << "an arrow in the search moves its cursor, not the list";

	// An arrow held when the typing starts lets the stick go.
	keyboard::KeyboardBinding other;
	down = { keyboard::arrowUp };
	other.update (isDown, false, false);
	ASSERT_EQ (other.stick().y, 1.0f);
	other.update (isDown, false, true);
	EXPECT_EQ (other.stick().y, 0.0f);
}
