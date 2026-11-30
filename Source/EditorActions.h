// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "EditorAction.h"
#include "LayerModel.h"

#include <optional>

// Carries out an editor::Action on one deck's editor (plan 12, Task 12.1): the one place where the
// keyboard, the deck's panel and the touch keys meet, so the same action runs the same code from
// any of them. Pure: it holds no UI and knows the deck only through `Editor`, which the app
// implements over its event strip, sheet and shot engine (DeckEditor) and a test with a fake.
//
// The edited stem is the editor's: it fires the shots, and its events are the ones EVENT steps
// through. Stepping walks the deck's events of that stem, every kind the editor knows (shots,
// positions, widths and their resets), in track order from the selected event, and stops at the
// first and the last: it never wraps, so a fast turn cannot jump from the end of the track to its
// start. With nothing selected, a step forward takes the stem's first event, back its last.
//
// The jog (Task 12.6) is the editor's only while its sheet is open and the deck stands: then a
// detent moves the playhead a step (JogStepper.h) and never an event; otherwise apply() refuses the
// turn, so the caller lets the jog nudge and search as it always did.
//
// The value encoder turns and cycles the selected event's values (ValueFocus.h). The joystick
// (Task 12.5) does not edit: it navigates the screen's lists (`Navigation`, StickNavigator.h), the
// sphere stays touch only (decided 2026-11-30).
//
// A layer key (Task 12.7) opens or closes the sheet as the screen's LayerModel says: its select()
// compares with the layer shown, which follows the sheet, so a toggle is the right way round. SETUP
// (Task 12.9) is shown or hidden through `Setup`; a key that leaves SETUP is asked of the model once
// more, so LIBRARY or 3D then does what it does from the layer under SETUP.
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

		// The deck's events in track order: how many, each one's stem (-1 for one EVENT does not
		// stop at), the selected one (-1: none).
		virtual int eventCount() const = 0;
		virtual int eventStem (int index) const = 0;
		virtual int selectedEvent() const = 0;
		virtual void selectEvent (int index) = 0;
		// Moves the selected event; false when nothing is selected or the slot is taken.
		virtual bool nudgeSelected (int beats) = 0;

		// The selected event's focused value `steps` detents on (finely with SHIFT); false when
		// nothing changed (no value, at its limit).
		virtual bool turnValue (int steps, bool fine) = 0;
		// The next value of the selected event to turn; false when it has none.
		virtual bool nextValue() = 0;

		// The jog is the editor's (Task 12.6) while its sheet is open and the deck stands; otherwise
		// it nudges and searches as it always did, and a jogTurn does nothing.
		virtual bool jogMovesPlayhead() const = 0;
		// The snap's step in beats (the sheet's SNAP); none while it is off.
		virtual std::optional<double> snapBeats() const = 0;
		// The playhead `steps` steps of `stepBeats` on, landing on the step's lines of the beat grid,
		// clamped to the track; false when it did not move (an end).
		virtual bool movePlayheadByBeats (int steps, double stepBeats) = 0;
	};

	// What the joystick navigates: the screen's library list (LibraryNavigation.h). A step is
	// `dx` +1 right, `dy` +1 up; false when it moved nothing (an end of the list, no left or right).
	struct Navigation
	{
		virtual ~Navigation() = default;
		virtual bool navigate (int dx, int dy) = 0;
		// The push: what a tap on the focused row does; false when there is none.
		virtual bool select() = 0;
	};

	// The SETUP layer's panel (task 12.9), on the landscape deck screen only: shown or hidden; it
	// tells the screen's LayerModel (setupChanged) before it returns.
	struct Setup
	{
		virtual ~Setup() = default;
		virtual void showSetup (bool shown) = 0;
	};

	static constexpr int stemCount = 4;

	explicit EditorActions (Editor&, Navigation* navigation = nullptr);
	// The screen's lists, when they come after the editor (the one-deck screen's library).
	void setNavigation (Navigation* lists) { navigation = lists; }
	// The screen's menu layers (Task 12.7): a layer key opens or closes the sheet as the model says.
	// Without them (the two-deck screen) a layer key does nothing.
	void setLayers (const layers::LayerModel* model) { layerModel = model; }
	// Without a panel (portrait, the two-deck screen) the SETUP key does nothing.
	void setSetup (Setup* panel) { setup = panel; }

	// True when the action reached the deck: a stem out of range, a step past the end, a nudge
	// without a selection, are nothing.
	bool apply (const editor::Action&);

private:
	bool step (int steps);
	bool selectLayer (int layer);
	bool carryOut (layers::Effect);

	Editor& editor;
	Navigation* navigation;
	const layers::LayerModel* layerModel = nullptr;
	Setup* setup = nullptr;
};
