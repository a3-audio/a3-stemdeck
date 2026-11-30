// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "EditorActions.h"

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
//   events        the strip's selection (its shots), nudged as its 1 BEAT keys do
//   selectStem    the sheet's stem keys while it is open; remembered for when it opens
//   toggleSheet   the owner's (MainComponent::toggleSheet: one sheet at a time)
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

private:
	bool sheetOpen() const;

	DeckHost& host;
	EventStrip& strip;
	EventSheet* sheet;
	std::function<void (int)> sheetToggle;
	int editedStem = 0;
};
