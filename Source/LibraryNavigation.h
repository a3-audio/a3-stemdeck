// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "EditorActions.h"
#include "StemLibrary.h"

// The joystick on the library (plan 12, Task 12.5): up and down move the selected row (stopping at
// the list's ends), the push does what a double tap on that row does (StemLibrary::activateSelected:
// the set onto the first deck not playing). Left and right do nothing: the screens have no focus
// that walks between keys today, and the menu layers come with the landscape tasks.
class LibraryNavigation : public EditorActions::Navigation
{
public:
	explicit LibraryNavigation (StemLibrary& stemLibrary) : library (stemLibrary) {}

	bool navigate (int, int dy) override
	{
		return dy != 0 && library.selectRelative (-dy);   // up the screen is back in the list
	}

	bool select() override { return library.activateSelected(); }

private:
	StemLibrary& library;
};
