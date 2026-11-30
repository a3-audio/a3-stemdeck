// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "OneDeckLandscape.h"

#include "OneDeckView.h"
#include "SurfaceJuce.h"
#include "Theme.h"

static_assert (layers::count == decklayout::keyColumns, "a layer per key above the display");
static_assert (CueStripModel::count == decklayout::keyColumns, "a cue per key below the display");

OneDeckLandscape::OneDeckLandscape()
{
	showLayers (layers::LayerModel {});
	showCues();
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
	view.onLayerChanged = [this, &view] { showLayers (view.layers()); };
	layerStrip.setOnColumnPressed ([&view] (int layer) { view.actions().apply (editor::Action::layerSelect (layer)); });
	showLayers (view.layers());
}

void OneDeckLandscape::showLayers (const layers::LayerModel& model)
{
	decklayout::ColumnNames names {};
	for (int i = 0; i < layers::count; ++i)
	{
		names[(size_t) i] = layers::LayerModel::name (i);
		layerStrip.setDimmed (i, ! layers::LayerModel::implemented (i));
	}
	layerStrip.setLabels (names);
	layerStrip.setActive (model.active());
}

// No hot cues yet (CueStripModel.h): plain letters until something sets a colour.
void OneDeckLandscape::showCues()
{
	decklayout::ColumnNames names {};
	std::array<juce::Colour, decklayout::keyColumns> colours;
	for (int i = 0; i < CueStripModel::count; ++i)
	{
		const auto& entry = cueModel.entry (i);
		names[(size_t) i] = entry.label;
		colours[(size_t) i] = entry.argb ? juce::Colour (*entry.argb) : Theme::textDim;
	}
	cueStrip.setLabels (names);
	cueStrip.setColours (colours);
}

void OneDeckLandscape::hide()
{
	layerStrip.setVisible (false);
	cueStrip.setVisible (false);
}
