// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The menu layers of the CDJ-like deck (Plan 12, task 12.7): eight keys above the display, one layer
// each, and the one source of what the strip over those keys says and marks. Pure: no JUCE.
//
// Two layers have something to show today: LIBRARY (the library in the body) and 3D (the event
// sheet in the body). The others are names only (placeholders, Plan 12): DECK too, because the
// landscape screen hides the deck panel, the stem columns and the transport and has no plain deck
// view to go back to. Their keys do nothing, and the strip dims their names.
//
// The active layer follows the sheet, whichever way it opened or closed (the marker's second tap, E,
// the EVENT push, CLOSE, a layer key): open is 3D, closed is LIBRARY. select() only says what a
// layer key asks of the sheet; the mark moves when the sheet does (sheetChanged), so the strip can
// never show a layer the screen is not showing. Selecting the layer already shown does nothing, so a
// key pressed twice, or a touch the rig delivers twice, is one change.
namespace layers
{
	enum class Id { deck, library, stems, threeD, fx, clips, sync, setup };
	constexpr int count = 8;
	constexpr int libraryIndex = (int) Id::library, threeDIndex = (int) Id::threeD;

	// What a layer key asks the screen to do.
	enum class Effect { nothing, openSheet, closeSheet };

	class LayerModel
	{
	public:
		// "" for an index out of range.
		static const char* name (int index);
		static bool implemented (int index);

		int active() const { return activeIndex; }
		Effect select (int index) const;
		// The sheet opened (true) or closed: the active layer is 3D or LIBRARY.
		void sheetChanged (bool open);

	private:
		int activeIndex = libraryIndex;
	};
}
