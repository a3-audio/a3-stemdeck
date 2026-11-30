// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "EditorActions.h"

#include <functional>

// The joystick on the SETUP layer's keys (Plan 12, task 12.9): Settings, then the workspace switch's
// MOTION and the arrow to its list, in reading order. Down or right walks on, up or left back, and a
// step stops at the first and the last, so a stick that only moves up and down reaches every key.
// The push presses the focused key. Pure: no JUCE; the screen hands in what a press does.
namespace setup
{
	enum class Key { settings, motion, workspaces };
	constexpr int keyCount = 3;

	class KeyFocus : public EditorActions::Navigation
	{
	public:
		explicit KeyFocus (std::function<void (Key)> pressKey);

		Key focused() const { return (Key) index; }
		// Back on Settings: each time SETUP is shown.
		void reset();

		bool navigate (int dx, int dy) override;
		bool select() override;

		// After the focus moved (a step, a reset): the screen draws the ring.
		std::function<void()> onFocusChanged;

	private:
		void focus (int next);

		std::function<void (Key)> press;
		int index = 0;
	};
}
