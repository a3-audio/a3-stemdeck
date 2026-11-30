// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "A3mkvFixture.h"
#include "EditorActions.h"
#include "LibraryNavigation.h"
#include "StemLibrary.h"

#include <vector>

// The joystick on the library (plan 12, Task 12.5): its steps through the editor's actions move the
// library's selected row and stop at the ends; its push loads the row as a double tap does.
namespace
{
// The editor is not what the stick drives: it only has to exist.
struct NoEditor : EditorActions::Editor
{
	int stem() const override { return 0; }
	void selectStem (int) override {}
	void fire (int, motionlite::Shape, bool) override {}
	void toggleRec() override {}
	void undo() override {}
	void redo() override {}
	void toggleSheet (int) override {}
	int eventCount() const override { return 0; }
	int eventStem (int) const override { return -1; }
	int selectedEvent() const override { return -1; }
	void selectEvent (int) override {}
	bool nudgeSelected (int) override { return false; }
	bool turnValue (int, bool) override { return false; }
	bool nextValue() override { return false; }
	bool jogMovesPlayhead() const override { return false; }
	std::optional<double> snapBeats() const override { return std::nullopt; }
	bool movePlayheadByBeats (int, double) override { return false; }
};

class LibraryNavigationTest : public ::testing::Test
{
protected:
	void SetUp() override
	{
		formats.registerBasicFormats();
		for (const auto* name : { "Alpha.a3mkv", "Bravo.a3mkv", "Charlie.a3mkv" })
			makeA3mkv (dir, name, {}, 0.5);
		library.setFolder (dir.dir);
		library.onLoadSet = [this] (const StemSet& set, int deck) { loads.push_back ({ set.name, deck }); };
	}

	juce::String selectedName() const
	{
		const auto* set = library.selectedSet();
		return set == nullptr ? juce::String() : set->name;
	}

	bool down() { return actions.apply (editor::Action::navigate (0, -1)); }
	bool up() { return actions.apply (editor::Action::navigate (0, 1)); }

	juce::ScopedJuceInitialiser_GUI juceInitialiser;
	TempDir dir;
	juce::AudioFormatManager formats;
	StemLibrary library { formats };
	LibraryNavigation lists { library };
	NoEditor editor;
	EditorActions actions { editor, &lists };
	std::vector<std::pair<juce::String, int>> loads;
};
}

TEST_F (LibraryNavigationTest, ScrollMovesTheLibrarySelectionAndStopsAtTheEnds)
{
	ASSERT_EQ (selectedName(), "Alpha") << "the first row is selected after a scan";
	EXPECT_TRUE (down());
	EXPECT_EQ (selectedName(), "Bravo");
	EXPECT_TRUE (down());
	EXPECT_EQ (selectedName(), "Charlie");
	EXPECT_FALSE (down()) << "the last row";
	EXPECT_EQ (selectedName(), "Charlie");
	EXPECT_TRUE (up());
	EXPECT_TRUE (up());
	EXPECT_EQ (selectedName(), "Alpha");
	EXPECT_FALSE (up()) << "the first row";
	EXPECT_EQ (selectedName(), "Alpha");
	EXPECT_FALSE (actions.apply (editor::Action::navigate (1, 0))) << "no focus walks left or right today";
	EXPECT_EQ (selectedName(), "Alpha");
	EXPECT_TRUE (loads.empty()) << "scrolling loads nothing";
}

TEST_F (LibraryNavigationTest, PushActivatesTheFocusedRow)
{
	ASSERT_TRUE (down());
	EXPECT_TRUE (actions.apply (editor::Action::select()));
	ASSERT_EQ (loads.size(), 1u);
	EXPECT_EQ (loads[0].first, "Bravo");
	EXPECT_EQ (loads[0].second, -1) << "the first deck not playing, as a double tap loads";

	StemLibrary empty { formats };
	LibraryNavigation none { empty };
	EditorActions onEmpty { editor, &none };
	EXPECT_FALSE (onEmpty.apply (editor::Action::select())) << "no row, nothing to load";
	EXPECT_FALSE (onEmpty.apply (editor::Action::navigate (0, -1)));
}
