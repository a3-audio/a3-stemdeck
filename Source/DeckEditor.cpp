// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "DeckEditor.h"

#include "DeckHost.h"
#include "EventSheet.h"
#include "EventStrip.h"
#include "OneShotKeys.h"

#include <cstdlib>

DeckEditor::DeckEditor (DeckHost& deckHost, EventStrip& eventStrip, EventSheet* eventSheet, std::function<void (int)> toggle)
	: host (deckHost), strip (eventStrip), sheet (eventSheet), sheetToggle (std::move (toggle))
{
}

bool DeckEditor::sheetOpen() const
{
	return sheet != nullptr && sheet->isOpen();
}

// The open sheet's stem is the edited one: a marker's second tap may have opened it on another.
int DeckEditor::stem() const
{
	return sheetOpen() ? sheet->selectedStem() : editedStem;
}

void DeckEditor::selectStem (int newStem)
{
	editedStem = newStem;
	if (sheetOpen())
		sheet->pressStem (newStem);
}

// The pad's press as the two-deck popup and the one-deck column wire it (MainComponent, OneDeckView).
void DeckEditor::fire (int shotStem, motionlite::Shape shape, bool immediate)
{
	OneShotKeys::pressShot (host.spatialPorts().motion(), shotStem, shape, [immediate] { return immediate; },
							host.placesPresses(), strip.eventLink (shotStem),
							[this, shotStem] (motionlite::Shape pressed, bool shift, std::uint64_t seed)
							{ strip.pressRecorded (shotStem, pressed, shift, seed); });
}

void DeckEditor::toggleRec()
{
	strip.toggleRecording();
}

void DeckEditor::undo()
{
	if (sheetOpen())
		sheet->pressUndo();
	else
		strip.undo();
}

void DeckEditor::redo()
{
	if (sheetOpen())
		sheet->pressRedo();
	else
		strip.redo();
}

void DeckEditor::toggleSheet (int sheetStem)
{
	if (sheetOpen())
		editedStem = sheet->selectedStem();   // the stem it was on stays the edited one after closing
	if (sheetToggle != nullptr)
		sheetToggle (sheetStem);
}

int DeckEditor::eventCount() const
{
	return (int) host.trackEvents().list().events().size();
}

int DeckEditor::eventStem (int index) const
{
	return host.trackEvents().list().events()[(size_t) index].stem;
}

int DeckEditor::selectedEvent() const
{
	return strip.selected();
}

void DeckEditor::selectEvent (int index)
{
	strip.select (index);
}

// Beat by beat, as the strip's 1 BEAT keys: each beat is its own undo step, and a taken slot stops it.
bool DeckEditor::nudgeSelected (int beats)
{
	const auto which = beats > 0 ? EventStrip::Nudge::beatForward : EventStrip::Nudge::beatBack;
	auto moved = false;
	for (auto left = std::abs (beats); left > 0; --left)
	{
		if (! strip.nudge (which))
			break;
		moved = true;
	}
	return moved;
}
