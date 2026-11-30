// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "EditorActions.h"
#include "ValueFocus.h"

#include <functional>

class DeckHost;
class EventSheet;
class EventStrip;

// One deck's editor as EditorActions drives it (plan 12, Task 12.1): the deck's event strip, its 3D
// event sheet (none on the one-deck screen) and its shot engine, through the same calls their
// touch keys make, so an action from the keyboard or the panel is the touch's own:
//   fire          OneShotKeys::pressShot, as a pad press: recorded with 3D REC (one undo step),
//                 only placed while the deck stands, an event shown at the playhead takes the shape
//   toggleRec     the strip's 3D REC key
//   undo, redo    the sheet's UNDO and REDO while it is open (it refreshes), else the strip's
//   events        every kind of the document (EventStrip::editedIndex): a shot is the strip's
//                 selection, nudged as its 1 BEAT keys do; a position, a width or a reset is the
//                 document's selection, which the open sheet follows
//   values        the value encoder (ValueFocus.h): the selected event's focused value, turned
//                 through the document; the strip and the sheet name the focus
//   gestures      turns, and nudges, without a pause (EditGesture) are one undo step each
//   selectStem    the sheet's stem keys while it is open; remembered for when it opens
//   toggleSheet   the owner's (MainComponent::toggleSheet: one sheet at a time)
//   jog           while the sheet is open and the deck stands: the player's seek, by steps of the
//                 beat grid (JogStepper.h), clamped to the track; the sheet's SNAP is the step
class DeckEditor : public EditorActions::Editor
{
public:
	DeckEditor (DeckHost&, EventStrip&, EventSheet* sheet = nullptr, std::function<void (int stem)> toggleSheet = nullptr);

	int stem() const override;
	void selectStem (int stem) override;
	void fire (int stem, motionlite::Shape, bool immediate) override;
	void toggleRec() override;
	void undo() override;
	void redo() override;
	void toggleSheet (int stem) override;
	int eventCount() const override;
	int eventStem (int index) const override;
	int selectedEvent() const override;
	void selectEvent (int index) override;
	bool nudgeSelected (int beats) override;
	bool turnValue (int steps, bool fine) override;
	bool nextValue() override;
	bool jogMovesPlayhead() const override;
	std::optional<double> snapBeats() const override;
	bool movePlayheadByBeats (int steps, double stepBeats) override;

	// The gestures' clock (ValueFocus.h's EditGesture), in seconds; a test turns its own.
	std::function<double()> secondsNow;

private:
	bool sheetOpen() const;
	void showSheet();
	bool nudgeOnce (int direction);

	valuefocus::EditGesture valueGesture, nudgeGesture;

	DeckHost& host;
	EventStrip& strip;
	EventSheet* sheet;
	std::function<void (int)> sheetToggle;
	int editedStem = 0;
};
