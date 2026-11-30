// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "SurfaceLayout.h"

#include <array>
#include <optional>

// The CDJ-like deck's screen (Plan 12, task 12.2): one deck on a 1024 x 600
// landscape display with eight keys above it (menu layers) and eight below it
// (cues). Pure: no JUCE, so the geometry is tested without a window
// (SurfaceJuce.h converts).
//
// From the top: a label strip over the upper keys, the waveform stack (one
// equal row per stem), the layer's body, a label strip over the cue keys. The
// body holds one layer's content at a time: the library (LIBRARY) or the 3D
// editor (sphere, readouts, touch keys; filled by task 12.3).
//
// Every size is a share of the display rectangle or of the fingertip, never a
// pixel count. Portrait screens keep their own layout (OneDeckView,
// SurfaceLayout): mapping their proportions in here would copy that code, not
// share it, so `compute` lays out landscape only.
namespace decklayout
{
	// The keys above and below the display, and the columns the strips draw over them.
	constexpr int keyColumns = 8;

	// Width over height from which the deck screen is the landscape one.
	constexpr int landscapeWidthParts = 3, landscapeHeightParts = 2;
	bool isLandscape (int width, int height);

	// The deck's display, measured 2026-11-30: 600 px down over 87 mm. Down, not across,
	// because the strips and rows are stacked down and the across figure (6.5) is the
	// smaller, unconfirmed one. No settings override: no other display exists yet.
	constexpr double displayPixelsPerMillimetre = 6.9;
	constexpr double fingertipMillimetres = 9.0;
	int fingertipPixels (double pixelsPerMillimetre = displayPixelsPerMillimetre);

	// A label strip over one row of keys: eight equal columns that tile it.
	struct Strip
	{
		surface::Rect area;
		surface::Rect column (int index) const;
	};

	// The 3D editor in the body: the sphere (square) on the left, the readouts in
	// the middle, a block of touch keys on the right.
	struct Editor
	{
		static constexpr int keyRows = 3, keyColumns = 3;

		surface::Rect area, sphere, readouts, keyBlock;
		int keyGap = 0;
		surface::Rect key (int row, int column) const;
	};

	struct Layout
	{
		Strip top, bottom;
		surface::Rect waves;
		std::array<surface::Rect, 4> waveRows;   // one per stem, StemSet's order
		surface::Rect body;
		surface::Rect library;   // the LIBRARY layer's content
		Editor editor;           // the 3D layer's content
	};

	// `fingertipPx`: the smallest touch target on this display (fingertipPixels() on the deck).
	std::optional<Layout> compute (surface::Rect display, int fingertipPx);
}
