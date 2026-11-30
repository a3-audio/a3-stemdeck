// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "OneDeckLandscape.h"

#include "OneDeckView.h"
#include "SurfaceJuce.h"
#include "Theme.h"

#include <utility>

static_assert (layers::count == decklayout::keyColumns, "a layer per key above the display");
static_assert (CueStripModel::count == decklayout::keyColumns, "a cue per key below the display");

OneDeckLandscape::OneDeckLandscape()
{
	showLayers (layers::LayerModel {});
	showCues();
}

namespace
{
	// The joystick's ring round the focused SETUP key: in the gap around it, half the gap thick.
	constexpr int ringsPerGap = 2;
}

void OneDeckLandscape::addTo (juce::Component& parent)
{
	parent.addChildComponent (layerStrip);
	parent.addChildComponent (cueStrip);
	parent.addChildComponent (panel);
	focus.onFocusChanged = [this] { showFocus(); };
}

void OneDeckLandscape::setSetupKeys (juce::Button& settings, juce::Button& motion, juce::Button& workspaces)
{
	setupKeys = { &settings, &motion, &workspaces };
}

juce::Button* OneDeckLandscape::setupKey (setup::Key key) const
{
	return setupKeys[(size_t) key];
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
	placedView = &view;
	placedLayout = layout;
	panel.setBounds (surface::toJuce (layout.setup.area));
	view.actions().setSetup (this);
	view.onLayerChanged = [this] { followLayers(); };
	layerStrip.setOnColumnPressed ([&view] (int layer) { view.actions().apply (editor::Action::layerSelect (layer)); });
	followLayers();
}

// The view's model hears it first; followLayers then shows what the model now says.
void OneDeckLandscape::showSetup (bool shown)
{
	if (placedView != nullptr)
		placedView->setupChanged (shown);
}

void OneDeckLandscape::followLayers()
{
	if (placedView == nullptr)
		return;
	const auto& model = placedView->layers();
	showLayers (model);
	showSetupPanel (model.setupShown());
}

void OneDeckLandscape::showSetupPanel (bool shown)
{
	const auto wasShown = panel.isVisible();
	panel.setVisible (shown);
	placedView->actions().setNavigation (shown ? &focus : listNavigation);
	const std::array<surface::Rect, setup::keyCount> places { placedLayout.setup.settings, placedLayout.setup.motion,
															  placedLayout.setup.workspaces };
	if (shown)
		panel.toFront (false);
	for (size_t i = 0; i < setupKeys.size(); ++i)
	{
		auto* key = setupKeys[i];
		if (key == nullptr)
			continue;
		key->setVisible (shown);
		if (! shown)
			continue;
		key->setBounds (surface::toJuce (places[i]));
		key->toFront (false);
	}
	if (shown && ! wasShown)
		focus.reset();
	showFocus();
}

void OneDeckLandscape::showFocus()
{
	auto* key = setupKey (focus.focused());
	if (key == nullptr || ! panel.isVisible())
		return panel.setRing ({}, 0.0f);
	const auto gap = placedLayout.editor.keyGap;
	const auto ring = key->getBounds().expanded (gap / ringsPerGap).translated (-panel.getX(), -panel.getY());
	panel.setRing (ring, (float) gap / ringsPerGap);
}

OneDeckLandscape::SetupPanel::SetupPanel()
{
	setOpaque (true);
}

void OneDeckLandscape::SetupPanel::setRing (juce::Rectangle<int> ring, float thickness)
{
	ringArea = ring;
	ringThickness = thickness;
	repaint();
}

void OneDeckLandscape::SetupPanel::paint (juce::Graphics& g)
{
	g.fillAll (Theme::background);
	if (ringArea.isEmpty())
		return;
	const auto ring = ringArea.toFloat().reduced (ringThickness / 2.0f);
	g.setColour (Theme::aux);
	g.drawRoundedRectangle (ring, Theme::corner (ring), ringThickness);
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

// SETUP goes with the landscape screen: the portrait screen shows its keys in the top bar.
void OneDeckLandscape::hide()
{
	layerStrip.setVisible (false);
	cueStrip.setVisible (false);
	panel.setVisible (false);
	auto* view = std::exchange (placedView, nullptr);   // first: the change below is the model's alone
	if (view == nullptr)
		return;
	if (view->layers().setupShown())
		view->setupChanged (false);
	view->actions().setSetup (nullptr);
	view->actions().setNavigation (listNavigation);
}
