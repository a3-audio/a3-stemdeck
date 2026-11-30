// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "CueStripModel.h"
#include "EditorActions.h"
#include "KeyboardBinding.h"
#include "LayerModel.h"

#include <set>
#include <string>
#include <vector>

// The deck's menu layers and its cue strip (Plan 12, task 12.7).
using editor::Action;
using keyboard::KeyboardBinding;
using layers::Effect;
using layers::LayerModel;

namespace
{
	// A deck's editor that only notes its sheet's toggles; everything else is refused. Any other call
	// that would change the deck is counted in `otherChanges`.
	struct SheetOnlyEditor : EditorActions::Editor
	{
		int editedStem = 0;
		std::vector<int> sheetToggles;
		int otherChanges = 0;

		int stem() const override { return editedStem; }
		void selectStem (int s) override { editedStem = s; ++otherChanges; }
		void fire (int, motionlite::Shape, bool) override { ++otherChanges; }
		void toggleRec() override { ++otherChanges; }
		void undo() override { ++otherChanges; }
		void redo() override { ++otherChanges; }
		void toggleSheet (int s) override { sheetToggles.push_back (s); }
		int eventCount() const override { return 0; }
		int eventStem (int) const override { return -1; }
		int selectedEvent() const override { return -1; }
		void selectEvent (int) override { ++otherChanges; }
		bool nudgeSelected (int) override { ++otherChanges; return false; }
		bool turnValue (int, bool) override { ++otherChanges; return false; }
		bool nextValue() override { ++otherChanges; return false; }
		bool jogMovesPlayhead() const override { return false; }
		std::optional<double> snapBeats() const override { return std::nullopt; }
		bool movePlayheadByBeats (int, double) override { ++otherChanges; return false; }
	};

	// The deck: an editor whose sheet tells the model when it opens and closes, and a SETUP panel that
	// does the same, as OneDeckView and OneDeckLandscape wire them.
	struct Deck : EditorActions::Setup
	{
		LayerModel model;
		SheetOnlyEditor editor;
		EditorActions actions { editor };
		bool sheetOpen = false;
		bool setupOpen = false;
		std::vector<bool> setupCalls;

		Deck()
		{
			actions.setLayers (&model);
			actions.setSetup (this);
		}

		void showSetup (bool shown) override
		{
			setupCalls.push_back (shown);
			setupOpen = shown;
			model.setupChanged (shown);
		}

		bool press (int layer)
		{
			const auto before = editor.sheetToggles.size();
			const auto acted = actions.apply (Action::layerSelect (layer));
			if (editor.sheetToggles.size() != before)
			{
				sheetOpen = ! sheetOpen;
				model.sheetChanged (sheetOpen);
			}
			return acted;
		}
	};
}

TEST (LayerModel, LayerModelHasEightLayersAndOneActive)
{
	EXPECT_EQ (layers::count, 8);
	const std::vector<std::string> names { "DECK", "LIBRARY", "STEMS", "3D", "FX", "CLIPS", "SYNC", "SETUP" };
	for (int i = 0; i < layers::count; ++i)
		EXPECT_EQ (LayerModel::name (i), names[(size_t) i]) << i;
	EXPECT_STREQ (LayerModel::name (-1), "");
	EXPECT_STREQ (LayerModel::name (layers::count), "");
	EXPECT_EQ (layers::threeDIndex, 3) << "the 3D editor is the fourth key (Plan 12)";

	LayerModel model;
	EXPECT_EQ (model.active(), layers::libraryIndex) << "at start the body shows the library";
	model.sheetChanged (true);
	EXPECT_EQ (model.active(), layers::threeDIndex);
}

TEST (LayerModel, SelectingLibraryClosesTheSheet)
{
	LayerModel model;
	EXPECT_EQ (model.select (layers::libraryIndex), Effect::nothing) << "already shown";
	model.sheetChanged (true);
	EXPECT_EQ (model.select (layers::libraryIndex), Effect::closeSheet);

	Deck deck;
	deck.editor.editedStem = 2;
	ASSERT_TRUE (deck.press (layers::threeDIndex));
	EXPECT_TRUE (deck.press (layers::libraryIndex));
	EXPECT_FALSE (deck.sheetOpen);
	EXPECT_EQ (deck.model.active(), layers::libraryIndex);
	EXPECT_FALSE (deck.press (layers::libraryIndex)) << "pressed again: nothing to do";
	EXPECT_EQ (deck.editor.sheetToggles.size(), 2u);
}

TEST (LayerModel, SelectingThreeDOpensTheSheetOnTheEditedStem)
{
	LayerModel model;
	EXPECT_EQ (model.select (layers::threeDIndex), Effect::openSheet);
	model.sheetChanged (true);
	EXPECT_EQ (model.select (layers::threeDIndex), Effect::nothing) << "already open: a second press keeps it";

	Deck deck;
	deck.editor.editedStem = 2;
	EXPECT_TRUE (deck.press (layers::threeDIndex));
	EXPECT_EQ (deck.editor.sheetToggles, std::vector<int> { 2 });
	EXPECT_TRUE (deck.sheetOpen);
	EXPECT_EQ (deck.model.active(), layers::threeDIndex);
	EXPECT_FALSE (deck.press (layers::threeDIndex)) << "twice (a touch the rig delivers twice) is one change";
	EXPECT_EQ (deck.editor.sheetToggles.size(), 1u);
	EXPECT_TRUE (deck.sheetOpen);
}

TEST (LayerModel, UnimplementedLayersAreDimmedAndDoNothing)
{
	const std::set<int> shown { layers::libraryIndex, layers::threeDIndex, layers::setupIndex };
	for (int i = 0; i < layers::count; ++i)
		EXPECT_EQ (LayerModel::implemented (i), shown.count (i) > 0) << LayerModel::name (i);
	EXPECT_FALSE (LayerModel::implemented (-1));
	EXPECT_FALSE (LayerModel::implemented (layers::count));

	for (const bool open : { false, true })
	{
		Deck deck;
		if (open)
			deck.press (layers::threeDIndex);
		const auto active = deck.model.active();
		const auto toggles = deck.editor.sheetToggles.size();
		for (int i = 0; i < layers::count; ++i)
		{
			if (shown.count (i) > 0)
				continue;
			EXPECT_EQ (deck.model.select (i), Effect::nothing) << LayerModel::name (i);
			EXPECT_FALSE (deck.press (i)) << LayerModel::name (i) << ": the key says it did nothing";
		}
		EXPECT_FALSE (deck.press (-1));
		EXPECT_FALSE (deck.press (layers::count));
		EXPECT_EQ (deck.model.active(), active) << "the mark stays";
		EXPECT_EQ (deck.editor.sheetToggles.size(), toggles) << "the sheet stays";
	}
}

TEST (LayerModel, SheetOpenByAnyMeansMarks3D)
{
	LayerModel model;
	model.sheetChanged (true);   // the marker's second tap, E, the EVENT push: all open the one sheet
	EXPECT_EQ (model.active(), layers::threeDIndex);
	model.sheetChanged (true);
	EXPECT_EQ (model.active(), layers::threeDIndex);
}

TEST (LayerModel, SheetCloseMarksLibrary)
{
	LayerModel model;
	model.sheetChanged (true);
	model.sheetChanged (false);   // CLOSE, E, the EVENT push, the LIBRARY key
	EXPECT_EQ (model.active(), layers::libraryIndex);
}

TEST (LayerModel, LayerActionWithoutLayersDoesNothing)
{
	SheetOnlyEditor editor;
	EditorActions twoDeckScreen (editor);
	for (int i = 0; i < layers::count; ++i)
		EXPECT_FALSE (twoDeckScreen.apply (Action::layerSelect (i))) << i;
	EXPECT_TRUE (editor.sheetToggles.empty());
}

//==============================================================================
// SETUP (Plan 12, task 12.9): the eighth key, F12. It lays Settings and the workspace switch over the
// body; the layer under it (LIBRARY, or 3D with its sheet) stays as it was and comes back when LIBRARY
// or 3D is pressed again.
TEST (LayerModel, SetupIsTheEighthLayerOnF12)
{
	EXPECT_EQ (layers::setupIndex, 7);
	EXPECT_STREQ (LayerModel::name (layers::setupIndex), "SETUP");
	EXPECT_TRUE (LayerModel::implemented (layers::setupIndex));
	EXPECT_EQ (keyboard::layerKey (layers::setupIndex), keyboard::functionKey (12));
}

TEST (LayerModel, SelectingSetupOpensItOverEitherLayer)
{
	for (const bool sheetOpen : { false, true })
	{
		LayerModel model;
		model.sheetChanged (sheetOpen);
		EXPECT_EQ (model.select (layers::setupIndex), Effect::openSetup) << sheetOpen;
		model.setupChanged (true);
		EXPECT_EQ (model.active(), layers::setupIndex) << "the mark follows what the screen shows";
		EXPECT_TRUE (model.setupShown());
		EXPECT_EQ (model.select (layers::setupIndex), Effect::nothing) << "already shown: a double touch is one change";
		model.setupChanged (false);
		EXPECT_EQ (model.active(), sheetOpen ? layers::threeDIndex : layers::libraryIndex) << "the layer under it";
	}
}

TEST (LayerModel, SetupMarkMovesOnlyWhenTheScreenSaysSo)
{
	LayerModel model;
	EXPECT_EQ (model.select (layers::setupIndex), Effect::openSetup);
	EXPECT_EQ (model.active(), layers::libraryIndex) << "select only asks; the screen reports";
	EXPECT_FALSE (model.setupShown());
}

TEST (LayerModel, LeavingSetupRestoresTheLayerUnderIt)
{
	// Over the library: LIBRARY closes SETUP and nothing else.
	{
		Deck deck;
		ASSERT_TRUE (deck.press (layers::setupIndex));
		EXPECT_EQ (deck.model.active(), layers::setupIndex);
		EXPECT_TRUE (deck.press (layers::libraryIndex));
		EXPECT_EQ (deck.model.active(), layers::libraryIndex);
		EXPECT_EQ (deck.setupCalls, (std::vector<bool> { true, false }));
		EXPECT_TRUE (deck.editor.sheetToggles.empty()) << "the sheet was closed and stays so";
	}
	// Over the open sheet: 3D closes SETUP, the sheet is still open on its stem, never toggled.
	{
		Deck deck;
		deck.editor.editedStem = 1;
		ASSERT_TRUE (deck.press (layers::threeDIndex));
		ASSERT_TRUE (deck.press (layers::setupIndex));
		EXPECT_TRUE (deck.sheetOpen) << "SETUP lies over the sheet, it does not close it";
		EXPECT_TRUE (deck.press (layers::threeDIndex));
		EXPECT_EQ (deck.model.active(), layers::threeDIndex);
		EXPECT_TRUE (deck.sheetOpen);
		EXPECT_EQ (deck.editor.sheetToggles, std::vector<int> { 1 }) << "only the first opening";
		EXPECT_FALSE (deck.setupOpen);
	}
}

TEST (LayerModel, TheOtherLayerFromSetupLeavesItAndSwitches)
{
	// Over the library, 3D: SETUP closes, then the sheet opens on the edited stem.
	{
		Deck deck;
		deck.editor.editedStem = 3;
		ASSERT_TRUE (deck.press (layers::setupIndex));
		EXPECT_TRUE (deck.press (layers::threeDIndex));
		EXPECT_FALSE (deck.setupOpen);
		EXPECT_TRUE (deck.sheetOpen);
		EXPECT_EQ (deck.editor.sheetToggles, std::vector<int> { 3 });
		EXPECT_EQ (deck.model.active(), layers::threeDIndex);
	}
	// Over the sheet, LIBRARY: SETUP closes, then the sheet.
	{
		Deck deck;
		ASSERT_TRUE (deck.press (layers::threeDIndex));
		ASSERT_TRUE (deck.press (layers::setupIndex));
		EXPECT_TRUE (deck.press (layers::libraryIndex));
		EXPECT_FALSE (deck.setupOpen);
		EXPECT_FALSE (deck.sheetOpen);
		EXPECT_EQ (deck.model.active(), layers::libraryIndex);
		EXPECT_EQ (deck.editor.sheetToggles.size(), 2u);
	}
}

// The sheet opened by another way while SETUP is shown (E, the EVENT push, the marker) comes to the
// front: the screen shows 3D, so the mark says 3D and SETUP is gone. Closed under SETUP, SETUP stays.
TEST (LayerModel, TheSheetOpeningLeavesSetupClosingUnderItKeepsIt)
{
	LayerModel model;
	model.setupChanged (true);
	model.sheetChanged (true);
	EXPECT_EQ (model.active(), layers::threeDIndex);
	EXPECT_FALSE (model.setupShown());

	model.setupChanged (true);
	model.sheetChanged (false);
	EXPECT_EQ (model.active(), layers::setupIndex);
	EXPECT_TRUE (model.setupShown());
	model.setupChanged (false);
	EXPECT_EQ (model.active(), layers::libraryIndex);
}

// SETUP shows two keys; going there and back touches nothing of the deck: no REC, no stem, no event.
TEST (LayerModel, SetupLeavesTheEditorAlone)
{
	for (const bool sheetOpen : { false, true })
	{
		Deck deck;
		if (sheetOpen)
			deck.press (layers::threeDIndex);
		const auto toggles = deck.editor.sheetToggles;
		deck.press (layers::setupIndex);
		deck.press (layers::setupIndex);
		deck.press (sheetOpen ? layers::threeDIndex : layers::libraryIndex);
		EXPECT_EQ (deck.editor.otherChanges, 0) << sheetOpen;
		EXPECT_EQ (deck.editor.sheetToggles, toggles) << sheetOpen;
		EXPECT_EQ (deck.sheetOpen, sheetOpen);
	}
}

// The portrait and two-deck screens have no SETUP panel: the key does nothing there.
TEST (LayerModel, SetupWithoutAPanelDoesNothing)
{
	LayerModel model;
	SheetOnlyEditor editor;
	EditorActions actions (editor);
	actions.setLayers (&model);
	EXPECT_FALSE (actions.apply (Action::layerSelect (layers::setupIndex)));
	EXPECT_EQ (model.active(), layers::libraryIndex);
	EXPECT_TRUE (editor.sheetToggles.empty());
}

// F5 to F12 are the eight keys above the display; no other key's command, and no other key gives a
// layer. SHIFT changes nothing.
TEST (LayerModel, LayerKeysAreBoundAndDoNotClash)
{
	std::set<int> layerKeys;
	for (int i = 0; i < layers::count; ++i)
	{
		const auto key = keyboard::layerKey (i);
		EXPECT_EQ (key, keyboard::functionKey (5 + i));
		layerKeys.insert (key);
		for (const bool shift : { false, true })
		{
			const auto command = KeyboardBinding::pressed (key, shift);
			ASSERT_TRUE (command.has_value()) << "F" << 5 + i;
			EXPECT_EQ (command->kind, keyboard::Command::Kind::editor);
			EXPECT_EQ (command->deck, keyboard::editorDeck);
			EXPECT_EQ (command->action, Action::layerSelect (i));
		}
	}
	EXPECT_EQ (layerKeys.size(), 8u);
	for (int stem = 1; stem <= 4; ++stem)
		EXPECT_EQ (layerKeys.count (keyboard::functionKey (stem)), 0u) << "F1-F4 stay the stems";
	for (const auto key : { keyboard::pageUpKey, keyboard::pageDownKey, keyboard::enterKey, keyboard::arrowLeft,
							keyboard::arrowRight, keyboard::arrowUp, keyboard::arrowDown })
		EXPECT_EQ (layerKeys.count (key), 0u) << key;
	for (const auto key : KeyboardBinding::keys())
		if (layerKeys.count (key) == 0)
			for (const bool shift : { false, true })
				if (const auto command = KeyboardBinding::pressed (key, shift))
					EXPECT_NE (command->action.kind, Action::Kind::layerSelect) << key;
}

TEST (CueStripModel, CueStripHasEightEntries)
{
	CueStripModel cues;
	EXPECT_EQ (CueStripModel::count, 8);
	const char* letters[] { "A", "B", "C", "D", "E", "F", "G", "H" };
	for (int i = 0; i < CueStripModel::count; ++i)
	{
		EXPECT_STREQ (cues.entry (i).label, letters[i]) << i;
		EXPECT_FALSE (cues.entry (i).argb.has_value()) << "no hot cues yet: plain letters";
	}
	cues.setColour (2, 0xffe8a33du);
	EXPECT_EQ (cues.entry (2).argb, std::optional<std::uint32_t> (0xffe8a33du)) << "the hook for hot cue colours";
	cues.setColour (2, std::nullopt);
	EXPECT_FALSE (cues.entry (2).argb.has_value());
	cues.setColour (8, 0xffffffffu);
	cues.setColour (-1, 0xffffffffu);
	for (int i = 0; i < CueStripModel::count; ++i)
		EXPECT_FALSE (cues.entry (i).argb.has_value()) << "out of range touches nothing";
}
