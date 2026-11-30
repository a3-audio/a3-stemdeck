// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <JuceHeader.h>
#include "DeckLayout.h"

#include <array>

// A label strip on the deck's display, over one row of its eight hardware keys
// (Plan 12): each key's name in its column (DeckLayout's), the active one
// marked. Display only: a touch passes through, the key under it is what acts.
class LabelStrip : public juce::Component
{
public:
	LabelStrip();

	void setLabels (const decklayout::ColumnNames&);
	// One colour per column; columns without one are drawn in the dim text colour.
	void setColours (const std::array<juce::Colour, decklayout::keyColumns>&);
	// -1: none.
	void setActive (int column);

	int active() const { return activeColumn; }
	juce::String label (int column) const { return labels[(size_t) column]; }
	// In the strip's own coordinates.
	juce::Rectangle<int> columnBounds (int column) const;

	void paint (juce::Graphics&) override;

private:
	std::array<juce::String, decklayout::keyColumns> labels;
	std::array<juce::Colour, decklayout::keyColumns> colours;
	int activeColumn = -1;

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LabelStrip)
};
