// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "EditorActions.h"
#include "KeyboardBinding.h"
#include "StickNavigator.h"

// The joystick on a PC (plan 12, Task 12.5): the key table's arrow keys as its deflection, read on
// every key change and every tick of the screen's timer, so a held arrow repeats as a held stick
// does. Both screens use it the same way.
//
// While the library's own list has the keyboard (a click into it), it moves its selection on the
// arrows and loads on Enter itself: the simulated stick then stays at rest and Enter's push is
// dropped, so one key press never steps or loads twice.
class SimulatedStick
{
public:
	// A due step goes to `actions` (their Navigation). True when one moved something.
	bool tick (const keyboard::KeyboardBinding& keys, EditorActions& actions, double nowSeconds, bool listHasKeyboard)
	{
		const auto deflection = listHasKeyboard ? keyboard::KeyboardBinding::Deflection {} : keys.stick();
		const auto step = navigator.update (deflection.x, deflection.y, nowSeconds);
		return step && actions.apply (editor::Action::navigate (step->dx, step->dy));
	}

	// Whether a command from the key table is the screen's to carry out: not the push while the list
	// has the keyboard.
	static bool passes (const keyboard::Command& command, bool listHasKeyboard)
	{
		return ! (listHasKeyboard && command.kind == keyboard::Command::Kind::editor
				  && command.action.kind == editor::Action::Kind::select);
	}

private:
	stick::Navigator navigator;
};
