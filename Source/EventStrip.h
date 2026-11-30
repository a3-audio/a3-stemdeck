// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <JuceHeader.h>
#include "DeckHost.h"
#include "DeleteArm.h"
#include "MotionLite.h"
#include "OneShotKeys.h"
#include "ValueFocus.h"

#include <cstdint>
#include <functional>
#include <optional>

class ScrollingWaveform;
class OverviewWaveform;

// A deck's events, as keys (spec Goals 4-7): 3D REC, EVENTS and QUANTIZE, the
// deck's switches; the four nudge keys, ACTIVE and DELETE for the event
// selected on the rolling waveform (a tap on its marker); and a short note when
// something is off (no grid, a file the app will not touch, a slot taken, a
// full list), one note at a time.
// State is light, never text: a switch is lit when on, ACTIVE when the
// selected event plays, DELETE while it is armed. Without a grid 3D REC, EVENTS
// and QUANTIZE are dark and not pressable; without a selection the event
// keys are. DELETE takes two presses (DeleteArm). The track's edits since its
// load are undone and redone from the keyboard (undo, redo); the strip has no
// keys for them (decided 2026-11-29: the editor sheet, plan 11 task 6.4, gets
// them). Both screens show one per
// deck: the one-deck screen in one row under the overview, the two-deck
// screen in two under the deck's tile in the band (surface::eventStrip).
class EventStrip : public juce::Component
{
public:
	enum class Nudge { barBack, beatBack, beatForward, barForward };

	EventStrip (DeckHost&, int deckIndex, int rows);
	~EventStrip() override;

	// The rolling waveform the markers stand on: it shows the deck's events
	// and the selection, and a tap on a marker there selects it. The overview
	// shows the same events, to look at only.
	void showOn (ScrollingWaveform&, OverviewWaveform&);

	// A pad press that went into the deck's motion (OneShotKeys::onPressed):
	// an event while 3D REC is on; a taken slot or a full list is refused and the note says so.
	// While the deck stands the press only places the event, at the playhead,
	// and the new event is selected.
	void pressRecorded (int stem, motionlite::Shape, bool shift, std::uint64_t seed);

	// A tap on the marker already selected (its second tap): the deck's 3D event sheet for the
	// marker's stem (EventSheet::openOrClose). The tap moves nothing and selects nothing new; the
	// strip's keys and layout stay as they are.
	std::function<void (int stem)> onOpenSheet;

	// The selected event's index in the deck's list; -1 for none.
	void select (int index);
	int selected() const;

	// The clip settings' event for `stem` (stemevents::shownInSettings): while
	// the deck stands, the one at the playhead; none while it plays. Its shot,
	// and the edit of it from the settings: saved like a nudge, the markers
	// redrawn at once, the motion given the list for its next pass. False:
	// none shown, or the list refused.
	std::optional<stemevents::Shot> shownShot (int stem) const;
	bool editShown (int stem, const stemevents::Shot&);
	// Both, for a stem's one-shot keys (OneShotKeys::event).
	OneShotKeys::EventLink eventLink (int stem);

	// The track's edits back and forth (DeckHost::undoEvents), from the
	// keyboard (KeyboardBinding) and the editor sheet: the markers are redrawn at once, a
	// selected slot an undo emptied is dropped (a selection whose event is still
	// there stays) and an armed DELETE lets go. Nothing to undo: nothing
	// happens and nothing is said.
	void undo();
	void redo();

	// The editor's selected event (plan 12, Task 12.4), any kind: the strip's selected shot, else the
	// document's selected position, width or reset (EVENT steps onto those; the strip shows shots
	// only). Its index in the document; -1 for none.
	int editedIndex() const;
	std::optional<valuefocus::Key> editedKey() const;

	// Which value of the edited event the value encoder turns (ValueFocus.h): it follows the
	// selection, so another event starts at its first value.
	valuefocus::ValueFocus& valueFocus() { return focus; }
	valuefocus::Value focusedValue() const;
	// The selected shot's values, as the strip draws them over its note area when there is no note:
	// LENGTH and SPEED, the focused one lit. Empty without a selected shot.
	struct ReadoutItem
	{
		juce::String name, value;
		bool focused = false;
		valuefocus::Value which = valuefocus::Value::none;
	};
	std::vector<ReadoutItem> readout() const;
	// A focused value's name as the readouts draw it, marked with the forward key's triangle.
	static juce::String focusedName (valuefocus::Value);
	// An edit made past the strip (DeckEditor's value turns): the markers redrawn, the focus kept.
	void showChanges();

	// What the 3D REC and nudge keys do, also from the editor's other controls (DeckEditor).
	// A nudge is false without a selection or onto a taken slot (the note says SLOT TAKEN).
	void toggleRecording();
	bool nudge (Nudge);

	// Reads the deck into the keys' lights and the note: the owner's timer.
	void refresh();

	// Empty when all is well; short and in capitals, to be seen, not read. One
	// at a time, the most pressing first: SLOT TAKEN, LIST FULL, NEWER FILE,
	// FILE DAMAGED (an .a3mkv's sidecar: NEWER SIDECAR, SIDECAR DAMAGED), NO GRID,
	// NOT SAVED.
	juce::String note() const;

	juce::TextButton& recKey() { return rec; }
	juce::TextButton& eventsKey() { return events; }
	juce::TextButton& quantizeKey() { return quantize; }
	juce::TextButton& nudgeKey (Nudge which) { return nudges[(size_t) which]; }
	juce::TextButton& activeKey() { return active; }
	juce::TextButton& deleteKey() { return remove; }

	std::function<double()> secondsNow = [] { return juce::Time::getMillisecondCounterHiRes() / 1000.0; };

	void paint (juce::Graphics&) override;
	void resized() override;

	static constexpr double refusedNoteSeconds = 3.0;   // how long "SLOT TAKEN" or "LIST FULL" stays

private:
	void tapMarker (int index);
	void toggleEvents();
	void toggleQuantize();
	void toggleActive();
	void pressDelete();
	void selectSlot (std::optional<std::pair<int, double>> slot);
	void selectRecorded();
	int shownIndex (int stem) const;
	void refused (double& noteUntil);
	void steppedThroughHistory();
	void showLights();
	void showEvents();
	void paintReadout (juce::Graphics&);

	DeckHost& host;
	const int deckIndex;
	const int rows;
	ScrollingWaveform* waveform = nullptr;
	OverviewWaveform* overview = nullptr;

	// The selection is the event's slot (stem, beat), not its index: the
	// list is sorted, and a recording or a nudge moves the indices.
	std::optional<std::pair<int, double>> selection;
	int seenGeneration = -1;
	// What the waveform was last given (showEvents).
	int shownGeneration = -2, shownSelected = -1;
	size_t shownCount = 0;
	size_t shownPathCount = 0;   // an unload empties the markers without a new load
	DeleteArm deleteArm;
	valuefocus::ValueFocus focus;
	double slotTakenUntil = -1.0, listFullUntil = -1.0;

	juce::TextButton rec, events, quantize, active, remove;
	std::array<juce::TextButton, 4> nudges;
	juce::Rectangle<int> noteArea;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EventStrip)
};
