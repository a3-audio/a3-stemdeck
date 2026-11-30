// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "MotionLite.h"

// What a hand asks of the deck's 3D editor (plan 12, Task 12.1), whichever control it used: a key
// of the computer's keyboard (KeyboardBinding), a key or encoder of the deck's panel (later), or a
// touch. Pure: no JUCE. EditorActions carries one out.
namespace editor
{
	struct Action
	{
		enum class Kind
		{
			stemSelect,     // `amount`: the stem, 0..3
			fire,           // `shape`; `immediate`: now, not at the next bar
			recToggle,      // 3D REC on or off
			undo,
			redo,
			eventStep,      // `amount`: events to walk, + later in the track
			sheetToggle,    // the 3D event sheet open or closed on the edited stem
			nudge,          // `amount`: beats to move the selected event, + later
			valueTurn,      // `amount`: detents of the focused value; `fine`: SHIFT held
			valueFocusNext, // the next value to turn (the value encoder's push)
			navigate,       // the joystick's step (Task 12.5): `dx` +1 right, `dy` +1 up (forward)
			select,         // the joystick's push: the focused row's tap
			jogTurn,        // `amount`: jog detents, + forward; `shift`: SHIFT held (Task 12.6)
			layerSelect     // `amount`: the menu layer's key above the display, 0..7 (Task 12.7, LayerModel.h)
		};

		Kind kind = Kind::undo;
		int amount = 0;
		motionlite::Shape shape = motionlite::Shape::orbit;
		bool immediate = false;
		int dx = 0, dy = 0;
		bool fine = false;
		bool shift = false;

		static Action stemSelect (int stem) { return withAmount (Kind::stemSelect, stem); }
		static Action fire (motionlite::Shape shape, bool immediate)
		{
			Action a;
			a.kind = Kind::fire;
			a.shape = shape;
			a.immediate = immediate;
			return a;
		}
		static Action recToggle() { return of (Kind::recToggle); }
		static Action undo() { return of (Kind::undo); }
		static Action redo() { return of (Kind::redo); }
		static Action eventStep (int steps) { return withAmount (Kind::eventStep, steps); }
		static Action sheetToggle() { return of (Kind::sheetToggle); }
		static Action nudge (int beats) { return withAmount (Kind::nudge, beats); }
		static Action valueTurn (int steps, bool fine)
		{
			auto a = withAmount (Kind::valueTurn, steps);
			a.fine = fine;
			return a;
		}
		static Action valueFocusNext() { return of (Kind::valueFocusNext); }
		static Action navigate (int dx, int dy)
		{
			auto a = of (Kind::navigate);
			a.dx = dx;
			a.dy = dy;
			return a;
		}
		static Action select() { return of (Kind::select); }
		static Action jogTurn (int detents, bool shift)
		{
			auto a = withAmount (Kind::jogTurn, detents);
			a.shift = shift;
			return a;
		}

		static Action layerSelect (int layer) { return withAmount (Kind::layerSelect, layer); }

		bool operator== (const Action& o) const
		{
			return kind == o.kind && amount == o.amount && shape == o.shape && immediate == o.immediate
				&& dx == o.dx && dy == o.dy && fine == o.fine && shift == o.shift;
		}
		bool operator!= (const Action& o) const { return ! (*this == o); }

	private:
		static Action of (Kind kind)
		{
			Action a;
			a.kind = kind;
			return a;
		}
		static Action withAmount (Kind kind, int amount)
		{
			auto a = of (kind);
			a.amount = amount;
			return a;
		}
	};
}
