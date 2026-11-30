// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "DeckEditor.h"

#include "DeckHost.h"
#include "EventSheet.h"
#include "EventStrip.h"
#include "JogStepper.h"
#include "OneShotKeys.h"

#include <cmath>
#include <cstdlib>

DeckEditor::DeckEditor (DeckHost& deckHost, EventStrip& eventStrip, EventSheet* eventSheet, std::function<void (int)> toggle)
	: secondsNow ([] { return juce::Time::getMillisecondCounterHiRes() / 1000.0; }),
	  host (deckHost), strip (eventStrip), sheet (eventSheet), sheetToggle (std::move (toggle))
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
	return (int) host.trackEvents().document().events().size();
}

int DeckEditor::eventStem (int index) const
{
	const auto& event = host.trackEvents().document().events()[(size_t) index];
	return valuefocus::isEditorKind (event.type) ? event.stem : -1;
}

int DeckEditor::selectedEvent() const
{
	return strip.editedIndex();
}

// A shot goes to the strip, so its keys act on it; any other kind to the document, which the sheet
// shows, and the strip lets its shot go so the two never disagree on what is selected.
void DeckEditor::selectEvent (int index)
{
	const auto& event = host.trackEvents().document().events()[(size_t) index];
	if (event.type == a3t::EventType::shot)
		strip.select (host.trackEvents().list().indexAt (event.stem, event.beat));
	else
	{
		host.selectInDocument (index);
		strip.select (-1);
	}
	showSheet();
}

// Beat by beat, so a taken slot stops it where the last free beat was; the whole burst, and the
// nudges that follow it without a pause, are one undo step.
bool DeckEditor::nudgeSelected (int beats)
{
	const auto from = strip.editedKey();
	if (! from || beats == 0)
		return false;
	auto moved = false;
	host.joinGesture (nudgeGesture.markAt (secondsNow(), host.loadGeneration()), [&]
	{
		for (auto left = std::abs (beats); left > 0; --left)
		{
			if (! nudgeOnce (beats > 0 ? 1 : -1))
				break;
			moved = true;
		}
	});
	if (! moved)
		return false;
	if (const auto to = strip.editedKey())
		strip.valueFocus().moved (*from, *to);
	showSheet();
	return true;
}

// A shot through the strip's 1 BEAT key (its note says SLOT TAKEN); any other kind in the document,
// which then selects it where it landed.
bool DeckEditor::nudgeOnce (int direction)
{
	if (strip.selected() >= 0)
		return strip.nudge (direction > 0 ? EventStrip::Nudge::beatForward : EventStrip::Nudge::beatBack);
	const auto index = strip.editedIndex();
	if (index < 0)
		return false;
	return host.changeDocument ([index, direction] (EventDocument& doc)
	{
		const auto edit = doc.nudge (index, (double) direction);
		if (edit.ok())
			doc.select (edit.index);
		return edit.ok();
	});
}

namespace
{
	double secondsPerBeat (const BeatGrid& grid)
	{
		return grid.isValid() ? grid.beatLength() : jog::noGridSecondsPerBeat;
	}

	// The edited event's focused value `steps` on; false when it is already there (a limit).
	bool turnedIn (EventDocument& doc, int index, valuefocus::Value value, int steps, bool fine)
	{
		using valuefocus::Value;
		if (value == Value::length || value == Value::speed)
		{
			auto shot = doc.shotAt (index);
			if (! shot)
				return false;
			if (value == Value::length)
				shot->lengthBars = valuefocus::turnedLength (shot->lengthBars, steps);
			else
				shot->speed = valuefocus::turnedSpeed (shot->speed, steps);
			return doc.setShot (index, *shot).ok();   // refused when nothing changed
		}
		if (value != Value::width)
			return false;
		auto event = doc.events()[(size_t) index];
		const auto width = valuefocus::turnedWidth (event.width, steps, fine);
		if (width == event.width)
			return false;
		event.width = width;
		event.origin = a3t::Origin::hand;
		return doc.replaceEvent (index, std::move (event)).ok();
	}
}

bool DeckEditor::turnValue (int steps, bool fine)
{
	const auto key = strip.editedKey();
	const auto value = strip.focusedValue();
	if (! key || value == valuefocus::Value::none || steps == 0)
		return false;
	strip.valueFocus().follow (key);
	const auto index = strip.editedIndex();
	auto changed = false;
	host.joinGesture (valueGesture.markAt (secondsNow(), host.loadGeneration()), [&]
	{
		changed = host.changeDocument ([&] (EventDocument& doc) { return turnedIn (doc, index, value, steps, fine); });
	});
	if (! changed)
		return false;
	strip.showChanges();
	showSheet();
	return true;
}

// The next value is another gesture: its turns are an undo step of their own.
bool DeckEditor::nextValue()
{
	valueGesture.end();
	if (! strip.valueFocus().next (strip.editedKey()))
		return false;
	strip.repaint();
	showSheet();
	return true;
}

// The smallest honest sign that the editor is in use: its sheet is open on this deck.
bool DeckEditor::jogMovesPlayhead() const
{
	return sheetOpen() && host.loadedSet() && ! host.player().isPlaying();
}

std::optional<double> DeckEditor::snapBeats() const
{
	return sheetOpen() ? sheet->snap() : std::nullopt;
}

// Through the player's seek, as the jog's search does (atomics only, the audio thread picks it up).
// Without a grid a beat is a fixed time, and the strip and the sheet already say NO GRID.
bool DeckEditor::movePlayheadByBeats (int steps, double stepBeats)
{
	if (steps == 0 || ! host.loadedSet())
		return false;
	auto& player = host.player();
	const auto from = player.getPosition();
	const auto grid = player.getBeatGrid();
	const auto to = juce::jlimit (0.0, player.getLength(), grid.isValid()
		? grid.firstBeat + jog::landedBeat (grid.beatsAt (from), stepBeats, steps) * grid.beatLength()
		: from + (double) steps * stepBeats * jog::noGridSecondsPerBeat);
	if (std::abs (to - from) < jog::onLineTolerance * stepBeats * secondsPerBeat (grid))
		return false;
	player.setPosition (to);
	showSheet();
	return true;
}

void DeckEditor::showSheet()
{
	if (sheetOpen())
		sheet->refresh();
}
