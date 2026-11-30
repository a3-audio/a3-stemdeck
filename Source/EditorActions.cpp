// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "EditorActions.h"

#include "JogStepper.h"

EditorActions::EditorActions (Editor& target, Navigation* lists)
	: editor (target), navigation (lists)
{
}

bool EditorActions::apply (const editor::Action& action)
{
	using Kind = editor::Action::Kind;
	switch (action.kind)
	{
		case Kind::stemSelect:
			if (action.amount < 0 || action.amount >= stemCount)
				return false;
			editor.selectStem (action.amount);
			return true;
		case Kind::fire:
			editor.fire (editor.stem(), action.shape, action.immediate);
			return true;
		case Kind::recToggle:
			editor.toggleRec();
			return true;
		case Kind::undo:
			editor.undo();
			return true;
		case Kind::redo:
			editor.redo();
			return true;
		case Kind::eventStep:
			return step (action.amount);
		case Kind::sheetToggle:
			editor.toggleSheet (editor.stem());
			return true;
		case Kind::nudge:
			return action.amount != 0 && editor.nudgeSelected (action.amount);
		case Kind::valueTurn:
			return action.amount != 0 && editor.turnValue (action.amount, action.fine);
		case Kind::valueFocusNext:
			return editor.nextValue();
		case Kind::navigate:
			return navigation != nullptr && (action.dx != 0 || action.dy != 0) && navigation->navigate (action.dx, action.dy);
		case Kind::select:
			return navigation != nullptr && navigation->select();
		case Kind::jogTurn:
			return action.amount != 0 && editor.jogMovesPlayhead()
				&& editor.movePlayheadByBeats (action.amount, jog::stepBeats (editor.snapBeats(), action.shift));
		case Kind::layerSelect:
			return selectLayer (action.amount);
	}
	return false;
}

// The model says what the key asks; the mark moves when the sheet or the SETUP panel tells the model
// it changed, so a key that did nothing leaves the strip as it was. Leaving SETUP is a first step: the
// model is asked again for what the key does from the layer under it.
bool EditorActions::selectLayer (int layer)
{
	if (layerModel == nullptr)
		return false;
	const auto first = layerModel->select (layer);
	if (! carryOut (first))
		return false;
	if (first == layers::Effect::closeSetup)
		carryOut (layerModel->select (layer));
	return true;
}

bool EditorActions::carryOut (layers::Effect effect)
{
	switch (effect)
	{
		case layers::Effect::openSheet:
		case layers::Effect::closeSheet:
			editor.toggleSheet (editor.stem());
			return true;
		case layers::Effect::openSetup:
		case layers::Effect::closeSetup:
			if (setup == nullptr)
				return false;
			setup->showSetup (effect == layers::Effect::openSetup);
			return true;
		case layers::Effect::nothing:
			return false;
	}
	return false;
}

// Event by event, so a burst of steps stops at the stem's last (or first) event instead of
// overshooting into nothing.
bool EditorActions::step (int steps)
{
	if (steps == 0)
		return false;
	const auto direction = steps > 0 ? 1 : -1;
	const auto stem = editor.stem();
	const auto count = editor.eventCount();
	auto at = editor.selectedEvent();
	if (at < 0 || at >= count)
		at = direction > 0 ? -1 : count;

	auto landed = -1;
	for (auto left = steps * direction; left > 0; --left)
	{
		auto next = at + direction;
		while (next >= 0 && next < count && editor.eventStem (next) != stem)
			next += direction;
		if (next < 0 || next >= count)
			break;
		at = landed = next;
	}
	if (landed < 0)
		return false;
	editor.selectEvent (landed);
	return true;
}
