// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <JuceHeader.h>
#include "DeckLayout.h"
#include "CueStripModel.h"
#include "LabelStrip.h"
#include "LayerModel.h"

class OneDeckView;

// The one-deck screen on the CDJ-like deck (Plan 12, task 12.2), a window at
// least half again as wide as high: the layer names over the upper keys, the
// waveform stack, the library in the layer's body, the cue letters over the
// lower keys, where DeckLayout puts them. The top strip draws the view's
// LayerModel (task 12.7): the active layer marked (LIBRARY, or 3D while the event
// sheet is open), the layers with nothing behind them dimmed, and a press on a
// column is that layer's key. The bottom strip draws a CueStripModel and takes no
// touch. OneDeckComponent owns the pieces; this places them.
class OneDeckLandscape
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

private:
	void showLayers (const layers::LayerModel&);
	void showCues();

	LabelStrip layerStrip, cueStrip;
	CueStripModel cueModel;
};
