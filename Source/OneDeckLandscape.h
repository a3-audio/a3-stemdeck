// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <JuceHeader.h>
#include "DeckLayout.h"
#include "LabelStrip.h"

class OneDeckView;

// The one-deck screen on the CDJ-like deck (Plan 12, task 12.2), a window at
// least half again as wide as high: the layer names over the upper keys, the
// waveform stack, the library in the layer's body, the cue letters over the
// lower keys, where DeckLayout puts them. The layers do nothing yet: the body
// shows the library, so LIBRARY is the one marked. OneDeckComponent owns the
// pieces; this places them.
class OneDeckLandscape
{
public:
	OneDeckLandscape();

	void addTo (juce::Component& parent);
	// The strips shown at the layout's places, `view` as the waveform stack only, `library` in the body.
	void place (const decklayout::Layout&, OneDeckView& view, juce::Component& library);
	// The portrait screen: the strips hidden.
	void hide();

	LabelStrip& layers() { return layerStrip; }
	LabelStrip& cues() { return cueStrip; }

private:
	LabelStrip layerStrip, cueStrip;
};
