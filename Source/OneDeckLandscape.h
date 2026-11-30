// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <JuceHeader.h>
#include "EditorActions.h"
#include "DeckLayout.h"
#include "CueStripModel.h"
#include "LabelStrip.h"
#include "LayerModel.h"
#include "SetupFocus.h"

class OneDeckView;

// The one-deck screen on the CDJ-like deck (Plan 12, task 12.2), a window at
// least half again as wide as high: the layer names over the upper keys, the
// waveform stack, the library in the layer's body, the cue letters over the
// lower keys, where DeckLayout puts them. The top strip draws the view's
// LayerModel (task 12.7): the active layer marked (LIBRARY, or 3D while the event
// sheet is open), the layers with nothing behind them dimmed, and a press on a
// column is that layer's key. The bottom strip draws a CueStripModel and takes no
// touch. OneDeckComponent owns the pieces; this places them.
//
// SETUP (task 12.9) is a panel laid over the body, over whatever layer is under it, with
// the screen's own keys on it: its Settings key and its workspace switch's two (the top
// bar's, which the landscape screen hides otherwise), at DeckLayout's places, so a touch
// on them does what it does on the portrait screen. While SETUP is shown the joystick walks
// those keys (SetupFocus.h), otherwise the list it was given. Whether the panel shows is
// read from the view's LayerModel after every change, so it cannot disagree with the mark.
class OneDeckLandscape : private EditorActions::Setup
{
public:
	OneDeckLandscape();

	void addTo (juce::Component& parent);
	// The strips shown at the layout's places, `view` as the waveform stack only, `library` in the body;
	// the view's event sheet in the editor area over it (task 12.3); the top strip follows the view's layers.
	void place (const decklayout::Layout&, OneDeckView& view, juce::Component& library);
	// The portrait screen: the strips hidden.
	void hide();

	LabelStrip& layers() { return layerStrip; }
	LabelStrip& cues() { return cueStrip; }

	// SETUP's keys, the screen's own (they keep their parent and their onClick); before place().
	void setSetupKeys (juce::Button& settings, juce::Button& motion, juce::Button& workspaces);
	// What the joystick walks outside SETUP (the library); before place().
	void setListNavigation (EditorActions::Navigation* list) { listNavigation = list; }

	const juce::Component& setupPanel() const { return panel; }
	const setup::KeyFocus& setupFocus() const { return focus; }

private:
	// The body's cover while SETUP is shown, and the joystick's ring round the focused key.
	class SetupPanel : public juce::Component
	{
	public:
		SetupPanel();
		void setRing (juce::Rectangle<int> ring, float thickness);
		void paint (juce::Graphics&) override;

	private:
		juce::Rectangle<int> ringArea;
		float ringThickness = 1.0f;
	};

	void showSetup (bool shown) override;
	// After every change of the view's layers: the strip, and SETUP's panel, keys and joystick.
	void followLayers();
	void showSetupPanel (bool shown);
	juce::Button* setupKey (setup::Key) const;
	void showFocus();

	SetupPanel panel;
	setup::KeyFocus focus { [this] (setup::Key key) { if (auto* button = setupKey (key); button != nullptr && button->onClick) button->onClick(); } };
	std::array<juce::Button*, setup::keyCount> setupKeys {};
	EditorActions::Navigation* listNavigation = nullptr;
	OneDeckView* placedView = nullptr;   // set while the landscape screen is shown
	decklayout::Layout placedLayout;

	void showLayers (const layers::LayerModel&);
	void showCues();

	LabelStrip layerStrip, cueStrip;
	CueStripModel cueModel;
};
