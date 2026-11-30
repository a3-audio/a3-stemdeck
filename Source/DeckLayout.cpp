// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "DeckLayout.h"

#include <algorithm>
#include <cmath>

namespace decklayout
{
	namespace
	{
		// Shares of the display's height, from the approved mockup (deck-landscape-panel.html):
		// each label strip 30 of 600 px, the waveform stack 196.
		constexpr double stripShare = 0.05, waveShare = 0.33;
		// The space around and between the editor's parts: a fifth of the fingertip, truncated,
		// so a fingertip twice as wide gives exactly twice the gap (rounding 12.4 and 24.8 does not).
		constexpr int gapsPerFingertip = 5;
		// The editor across the key columns: the sphere over the first three, the readouts
		// over the next two, the touch keys over the last three.
		constexpr int sphereColumns = 3, readoutColumns = 2, touchKeyColumns = 3;
		static_assert (sphereColumns + readoutColumns + touchKeyColumns == keyColumns);

		// SETUP's keys over the last two key columns, under the SETUP key: Settings across both, the
		// workspace switch's MOTION and arrow one column each.
		constexpr int setupColumns = 2;
		static_assert (setupColumns <= keyColumns);

		constexpr int stems = (int) std::tuple_size_v<decltype (Layout::waveRows)>;

		int share (int whole, double part) { return (int) std::lround (whole * part); }

		// Columns [first, first + count) of `strip`, as tall as `band`.
		surface::Rect columnsOf (const Strip& strip, int first, int count, const surface::Rect& band)
		{
			const auto left = strip.column (first).x, right = strip.column (first + count - 1).right();
			return { left, band.y, right - left, band.h };
		}

		Editor editorIn (const surface::Rect& body, const Strip& columns, int gap, int fingertip)
		{
			Editor editor;
			editor.area = body;
			editor.keyGap = gap;
			editor.fingertip = fingertip;
			const auto sphereRoom = columnsOf (columns, 0, sphereColumns, body).reduced (gap);
			const auto side = std::min (sphereRoom.w, sphereRoom.h);
			editor.sphere = sphereRoom.withSizeKeepingCentre (side, side);
			editor.readouts = columnsOf (columns, sphereColumns, readoutColumns, body).reduced (gap);
			editor.keyBlock = columnsOf (columns, sphereColumns + readoutColumns, touchKeyColumns, body).reduced (gap);
			auto readouts = editor.readouts;
			editor.recRow = readouts.removeFromBottom (fingertip);
			readouts.removeFromBottom (gap);
			editor.valueRow = readouts.removeFromBottom (fingertip);
			readouts.removeFromBottom (gap);
			editor.texts = readouts;
			return editor;
		}
	}

	namespace
	{
		Setup setupIn (const surface::Rect& body, const Strip& columns, int gap, int fingertip)
		{
			Setup setup;
			setup.area = body;
			const auto first = keyColumns - setupColumns;
			auto keys = columnsOf (columns, first, setupColumns, body).reduced (gap);
			setup.settings = keys.removeFromTop (fingertip);
			keys.removeFromTop (gap);
			auto switchRow = keys.removeFromTop (fingertip);
			const auto motionColumn = columnsOf (columns, first, 1, body).reduced (gap, 0);
			setup.motion = switchRow.removeFromLeft (motionColumn.right() - switchRow.x);
			switchRow.removeFromLeft (2 * gap);
			setup.workspaces = switchRow;
			return setup;
		}
	}

	bool isLandscape (int width, int height)
	{
		return height > 0 && width * landscapeHeightParts >= height * landscapeWidthParts;
	}

	int fingertipPixels (double pixelsPerMillimetre)
	{
		return (int) std::lround (fingertipMillimetres * pixelsPerMillimetre);
	}

	// Edges at i/8 of the width, so the columns tile the strip whatever its width.
	surface::Rect Strip::column (int index) const
	{
		const auto left = area.x + area.w * index / keyColumns, right = area.x + area.w * (index + 1) / keyColumns;
		return { left, area.y, right - left, area.h };
	}

	surface::Rect Editor::key (int row, int column) const
	{
		const auto w = (keyBlock.w - (keyColumns - 1) * keyGap) / keyColumns;
		const auto h = (keyBlock.h - (keyRows - 1) * keyGap) / keyRows;
		return { keyBlock.x + column * (w + keyGap), keyBlock.y + row * (h + keyGap), w, h };
	}

	std::optional<Layout> compute (surface::Rect display, int fingertipPx)
	{
		if (! isLandscape (display.w, display.h))
			return std::nullopt;

		Layout layout;
		auto rest = display;
		const auto stripHeight = share (display.h, stripShare);
		layout.top.area = rest.removeFromTop (stripHeight);
		layout.bottom.area = rest.removeFromBottom (stripHeight);

		// Equal rows: the stack is a whole number of them, what is left goes to the body.
		const auto rowHeight = share (display.h, waveShare) / stems;
		layout.waves = rest.removeFromTop (rowHeight * stems);
		auto rows = layout.waves;
		for (auto& row : layout.waveRows)
			row = rows.removeFromTop (rowHeight);

		layout.body = rest;
		layout.library = rest;
		layout.editor = editorIn (rest, layout.top, fingertipPx / gapsPerFingertip, fingertipPx);
		layout.setup = setupIn (rest, layout.top, fingertipPx / gapsPerFingertip, fingertipPx);
		return layout;
	}
}
