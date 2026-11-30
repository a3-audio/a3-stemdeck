// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <JuceHeader.h>
#include "DeckEditor.h"
#include "DeckPanel.h"
#include "EditorActions.h"
#include "EventSheet.h"
#include "EventStrip.h"
#include "KeyboardBinding.h"
#include "LayerModel.h"
#include "LevelMeter.h"
#include "OneDeckAudio.h"
#include "StemColumn.h"
#include "StemThumbnails.h"
#include "Waveforms.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

// The one-deck screen's meters (2026-10-28): MAIN, AUX and CUE, one bar each,
// each its bus's W (ACN 0, outputs::oneDeck::wChannel) -- the level, not the
// field. Only what StemDeck sends; cue and level of the phones are the desk's.
class OneDeckOutputs : public juce::Component
{
public:
	explicit OneDeckOutputs (OneDeckAudio&);

	void refresh();   // the owner's timer
	void setMeterParameters (MeterParameters);

	const LevelMeter& meter (outputs::oneDeck::MeteredBus bus) const { return meters[(size_t) bus]; }

	void paint (juce::Graphics&) override;
	void resized() override;

private:
	OneDeckAudio& audio;
	std::array<LevelMeter, outputs::oneDeck::meteredBuses.size()> meters;
	std::array<juce::Rectangle<int>, outputs::oneDeck::meteredBuses.size()> captions;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OneDeckOutputs)
};

//==============================================================================
// The deck part of the one-deck screen (v4 mockup, spec section 9): the
// rolling waveform with its four lanes and the overview; on the left the deck
// panel -- the two-deck DeckPanel (times, keys) with its band parts (title,
// stems, BPM, pitch fader, range, KEY) placed here -- and SHIFT, which makes
// the next pad press start now; the four stem columns; the foot row with the
// deck's transport (CUE | PLAY, the track search, the loop block) and the
// meters (surface::oneDeckFoot). Right under the rolling waveform the deck's
// event strip in one row (EventStrip.h), the overview under the strip; the
// markers stand on both waveforms.
// The top bar and the library are the window's.
class OneDeckView : public juce::Component
{
public:
	OneDeckView (OneDeckAudio&, juce::AudioFormatManager&, int deckIndex);
	~OneDeckView() override;

	// After the deck's host has loaded it.
	void setSet (const StemSet&);
	// The owner's timer.
	void refresh();

	// The deck panel's (tempo, range, key lock, vinyl, repeat) and each
	// stem's GAIN, MUTE and CUE; the rest is DeckHost's.
	void saveState (DeckSession&) const;
	void restoreState (const DeckSession&);

	void setMeterParameters (MeterParameters parameters) { outputRow.setMeterParameters (parameters); }

	DeckPanel& deckPanel() { return panel; }
	StemColumn& column (int stem) { return *columns[(size_t) stem]; }
	OneDeckOutputs& outputs() { return outputRow; }
	ScrollingWaveform& waveform() { return wave; }
	EventStrip& eventStrip() { return events; }
	juce::TextButton& shift() { return shiftKey; }

	// Space as PLAY (2026-11-10): the owner's keyStateChanged hands on whether
	// space is down now and whether a text field has the focus. PLAY is
	// pressed on the key going down only -- never on a repeat, never while
	// typing (a space in the library's search is a space). True when pressed.
	bool spaceKey (bool down, bool typing);
	// The editor's keys (KeyboardBinding), whichever deck they name: this screen has one. The deck
	// keys (play, cue, mute) are the two-deck screen's and are left alone. True when one acted.
	bool editorKeys (const std::vector<keyboard::Command>&);
	// The deck's 3D event sheet: a child of the owner's (it covers the owner's library), placed by
	// the owner; opened by the marker's second tap, the E key and the EVENT encoder's push.
	EventSheet& eventSheet() { return sheet; }
	void addSheetTo (juce::Component& parent) { parent.addChildComponent (sheet); }
	// The editor's actions, for the owner's joystick (its library is the owner's).
	EditorActions& actions() { return editorActions; }

	// The menu layers (Task 12.7): which one the body shows, following the sheet; the layer keys
	// reach them through actions(). `onLayerChanged` runs after the active layer moved.
	const layers::LayerModel& layers() const { return layerModel; }
	std::function<void()> onLayerChanged;
	// The SETUP panel (Task 12.9, the landscape screen's) shown or gone: the model hears it.
	void setupChanged (bool shown);

	// The landscape deck screen (OneDeckLandscape): the view is the waveform stack only; the
	// panel, the columns, the strip and the meters wait for their menu layers. Off: as before.
	void setLandscape (bool);

	void paint (juce::Graphics&) override;
	void resized() override;

private:
	bool takeShift();

	OneDeckAudio& audio;
	const int deckIndex;
	juce::AudioThumbnailCache thumbCache { 4 };
	StemThumbnails thumbnails;
	ScrollingWaveform wave;
	DeckPanel panel;
	juce::TextButton shiftKey { "SHIFT" };
	EventStrip events;   // after the waveform, which shows its markers
	EventSheet sheet;
	layers::LayerModel layerModel;
	DeckEditor editor { audio.host(), events, &sheet, [this] (int stem) { sheet.openOrClose (stem); } };
	EditorActions editorActions { editor };
	std::array<std::unique_ptr<StemColumn>, StemDeckPlayer::numStems> columns;
	OneDeckOutputs outputRow;
	juce::Rectangle<int> deckCard;   // the deck panel's card, under DeckPanel and its band parts
	juce::Rectangle<int> transportTile;   // under the transport keys in the foot row
	bool spaceWasDown = false;
	bool landscape = false;
	std::vector<juce::Component*> hiddenInLandscape;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OneDeckView)
};
