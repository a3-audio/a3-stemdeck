// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "EditorAction.h"

// Carries out an editor::Action on one deck's editor (plan 12, Task 12.1): the one place where the
// keyboard, the deck's panel and the touch keys meet, so the same action runs the same code from
// any of them. Pure: it holds no UI and knows the deck only through `Editor`, which the app
// implements over its event strip, sheet and shot engine (DeckEditor) and a test with a fake.
//
// The edited stem is the editor's: it fires the shots, and its events are the ones EVENT steps
// through. Stepping walks the deck's events (shots) of that stem in track order, from the selected
// event, and stops at the first and the last: it never wraps, so a fast turn cannot jump from the
// end of the track to its start. With nothing selected, a step forward takes the stem's first
// event, back its last.
//
// The value encoder and the joystick (Tasks 12.4, 12.5) are declared and handed to `Later`, which
// does nothing until those tasks give it a body.
class EditorActions
{
public:
	struct Editor
	{
		virtual ~Editor() = default;

		virtual int stem() const = 0;
		virtual void selectStem (int stem) = 0;
		virtual void fire (int stem, motionlite::Shape, bool immediate) = 0;
		virtual void toggleRec() = 0;
		virtual void undo() = 0;
		virtual void redo() = 0;
		virtual void toggleSheet (int stem) = 0;

		// The deck's events in track order: how many, each one's stem, the selected one (-1: none).
		virtual int eventCount() const = 0;
		virtual int eventStem (int index) const = 0;
		virtual int selectedEvent() const = 0;
		virtual void selectEvent (int index) = 0;
		// Moves the selected event; false when nothing is selected or the slot is taken.
		virtual bool nudgeSelected (int beats) = 0;
	};

	// The value encoder and the joystick, until Tasks 12.4 and 12.5.
	struct Later
	{
		virtual ~Later() = default;
		virtual void valueTurn (int) {}
		virtual void valueFocusNext() {}
		virtual void stick (float, float, bool) {}
	};

	static constexpr int stemCount = 4;

	explicit EditorActions (Editor&, Later* later = nullptr);

	// True when the action reached the deck: a stem out of range, a step past the end, a nudge
	// without a selection, are nothing.
	bool apply (const editor::Action&);

private:
	bool step (int steps);

	Editor& editor;
	Later* later;
};
