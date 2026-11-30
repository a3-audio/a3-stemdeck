// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "OneDeckLandscape.h"

#include "OneDeckView.h"
#include "SurfaceJuce.h"

// The cue keys carry plain letters: the deck has one cue point, no hot cues to colour them by.
OneDeckLandscape::OneDeckLandscape()
{
	layerStrip.setLabels (decklayout::layerNames());
	layerStrip.setActive (decklayout::libraryLayer);
	cueStrip.setLabels (decklayout::cueNames());
}

void OneDeckLandscape::addTo (juce::Component& parent)
{
	parent.addChildComponent (layerStrip);
	parent.addChildComponent (cueStrip);
}

void OneDeckLandscape::place (const decklayout::Layout& layout, OneDeckView& view, juce::Component& library)
{
	layerStrip.setBounds (surface::toJuce (layout.top.area));
	cueStrip.setBounds (surface::toJuce (layout.bottom.area));
	layerStrip.setVisible (true);
	cueStrip.setVisible (true);
	view.setLandscape (true);
	view.setBounds (surface::toJuce (layout.waves));
	library.setBounds (surface::toJuce (layout.library));

	auto& sheet = view.eventSheet();
	sheet.setLibrary (&library);
	sheet.setLandscape (layout.editor);
	sheet.onOpenChanged = [this] (bool open) { markLayer (open); };
	markLayer (sheet.isOpen());
}

void OneDeckLandscape::markLayer (bool sheetOpen)
{
	layerStrip.setActive (sheetOpen ? decklayout::editorLayer : decklayout::libraryLayer);
}

void OneDeckLandscape::hide()
{
	layerStrip.setVisible (false);
	cueStrip.setVisible (false);
}
