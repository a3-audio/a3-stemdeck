// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "SetupFocus.h"

#include <algorithm>

namespace setup
{
	KeyFocus::KeyFocus (std::function<void (Key)> pressKey)
		: press (std::move (pressKey))
	{
	}

	void KeyFocus::reset()
	{
		focus (0);
	}

	// One axis at a time (the navigator never gives both): down and right are on, up and left back.
	bool KeyFocus::navigate (int dx, int dy)
	{
		const auto step = dx != 0 ? dx : -dy;
		if (step == 0)
			return false;
		const auto next = std::clamp (index + (step > 0 ? 1 : -1), 0, keyCount - 1);
		if (next == index)
			return false;
		focus (next);
		return true;
	}

	bool KeyFocus::select()
	{
		if (press == nullptr)
			return false;
		press (focused());
		return true;
	}

	void KeyFocus::focus (int next)
	{
		if (next == index)
			return;
		index = next;
		if (onFocusChanged != nullptr)
			onFocusChanged();
	}
}
