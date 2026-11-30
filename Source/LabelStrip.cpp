// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "LabelStrip.h"

#include "SurfaceJuce.h"
#include "Theme.h"

namespace
{
	// Shares of the strip's height: the name's font, the active column's bar under it (the mockup's 4 of 30 px).
	constexpr float fontShare = 0.5f, activeBarShare = 0.13f;
}

LabelStrip::LabelStrip()
{
	colours.fill (Theme::textDim);
	setInterceptsMouseClicks (false, false);
	setOpaque (true);
}

void LabelStrip::setLabels (const decklayout::ColumnNames& names)
{
	for (size_t i = 0; i < names.size(); ++i)
		labels[i] = names[i];
	repaint();
}

void LabelStrip::setColours (const std::array<juce::Colour, decklayout::keyColumns>& newColours)
{
	colours = newColours;
	repaint();
}

void LabelStrip::setActive (int column)
{
	activeColumn = column;
	repaint();
}

juce::Rectangle<int> LabelStrip::columnBounds (int column) const
{
	return surface::toJuce (decklayout::Strip { surface::fromJuce (getLocalBounds()) }.column (column));
}

void LabelStrip::paint (juce::Graphics& g)
{
	g.fillAll (Theme::panel);
	const auto height = (float) getHeight();
	for (int i = 0; i < decklayout::keyColumns; ++i)
	{
		const auto column = columnBounds (i);
		const auto active = i == activeColumn;
		if (active)
		{
			g.setColour (Theme::aux);
			g.fillRect (column.withTop (column.getBottom() - juce::jmax (1, juce::roundToInt (height * activeBarShare))));
		}
		g.setColour (active ? Theme::text : colours[(size_t) i]);
		g.setFont (juce::FontOptions (height * fontShare, active ? juce::Font::bold : juce::Font::plain));
		g.drawFittedText (labels[(size_t) i], column, juce::Justification::centred, 1, 0.7f);
	}
}
