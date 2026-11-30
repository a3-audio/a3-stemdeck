// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <JuceHeader.h>
#include "DeckLayout.h"

#include <array>
#include <functional>

// A label strip on the deck's display, over one row of its eight hardware keys
// (Plan 12): each key's name in its column (DeckLayout's), the active one
// marked, names with nothing behind them dimmed. Display only unless given a press handler: then a
// touch on a column is that key's (the layer strip); otherwise it passes through (the cue strip).
class LabelStrip : public juce::Component
{
public:
	LabelStrip();

	void setLabels (const decklayout::ColumnNames&);
	// One colour per column; columns without one are drawn in the dim text colour.
	void setColours (const std::array<juce::Colour, decklayout::keyColumns>&);
	// -1: none.
	void setActive (int column);
	// A name with nothing behind it yet (LayerModel::implemented): drawn fainter than the others.
	void setDimmed (int column, bool dimmed);
	bool dimmed (int column) const;

	// The strip as the on-screen stand-in of the keys under it: a press on a column is that key's.
	// Unset (the cue strip), a touch passes through.
	void setOnColumnPressed (std::function<void (int column)>);

	int active() const { return activeColumn; }
	juce::String label (int column) const { return labels[(size_t) column]; }
	// In the strip's own coordinates.
	juce::Rectangle<int> columnBounds (int column) const;

	void paint (juce::Graphics&) override;
	void mouseDown (const juce::MouseEvent&) override;

private:
	std::array<juce::String, decklayout::keyColumns> labels;
	std::array<juce::Colour, decklayout::keyColumns> colours;
	std::array<bool, decklayout::keyColumns> dimmedColumns {};
	std::function<void (int)> onColumnPressed;
	int activeColumn = -1;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LabelStrip)
};
