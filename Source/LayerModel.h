// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The menu layers of the CDJ-like deck (Plan 12, task 12.7): eight keys above the display, one layer
// each, and the one source of what the strip over those keys says and marks. Pure: no JUCE.
//
// Three layers have something to show today: LIBRARY (the library in the body), 3D (the event
// sheet in the body) and SETUP (task 12.9: Settings and the workspace switch laid over the body). The
// others are names only (placeholders, Plan 12): DECK too, because the landscape screen hides the deck
// panel, the stem columns and the transport and has no plain deck view to go back to. Their keys do
// nothing, and the strip dims their names.
//
// The active layer follows the screen, whichever way it changed (the marker's second tap, E, the
// EVENT push, CLOSE, a layer key): SETUP while its panel is shown, else 3D while the sheet is open,
// else LIBRARY. select() only says what a layer key asks of the screen; the mark moves when the
// screen reports (sheetChanged, setupChanged), so the strip can never show a layer the screen is not
// showing. Selecting the layer already shown does nothing, so a key pressed twice, or a touch the rig
// delivers twice, is one change.
//
// SETUP lies over the layer under it and leaves it as it was: LIBRARY or 3D from SETUP first close
// SETUP (closeSetup), and then, asked again, do what they do from the layer under it. The sheet
// opening by another way while SETUP is shown comes to the front, so SETUP is gone; the sheet closing
// under SETUP leaves SETUP shown.
namespace layers
{
	enum class Id { deck, library, stems, threeD, fx, clips, sync, setup };
	constexpr int count = 8;
	constexpr int libraryIndex = (int) Id::library, threeDIndex = (int) Id::threeD, setupIndex = (int) Id::setup;

	// What a layer key asks the screen to do.
	enum class Effect { nothing, openSheet, closeSheet, openSetup, closeSetup };

	class LayerModel
	{
	public:
		// "" for an index out of range.
		static const char* name (int index);
		static bool implemented (int index);

		int active() const;
		Effect select (int index) const;
		// The sheet opened (true) or closed. Opening leaves SETUP: the sheet is in front.
		void sheetChanged (bool open);
		// The SETUP panel shown (true) or gone.
		void setupChanged (bool shown);
		bool setupShown() const { return setupOpen; }

	private:
		bool sheetOpen = false, setupOpen = false;
	};
}
