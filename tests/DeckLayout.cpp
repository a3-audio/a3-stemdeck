// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "CueStripModel.h"
#include "DeckLayout.h"
#include "LayerModel.h"

#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

// The CDJ-like deck's screen (Plan 12, task 12.2): 1024 x 600 landscape, eight
// key columns above and below it.
namespace
{
	using surface::Rect;

	constexpr int deviceWidth = 1024, deviceHeight = 600;
	const Rect device { 0, 0, deviceWidth, deviceHeight };

	decklayout::Layout deviceLayout()
	{
		const auto layout = decklayout::compute (device, decklayout::fingertipPixels());
		EXPECT_TRUE (layout.has_value());
		return layout.value_or (decklayout::Layout {});
	}

	// What the screen shows at once with one layer's content in the body.
	std::vector<std::pair<std::string, Rect>> shownWith (const decklayout::Layout& layout, const std::vector<std::pair<std::string, Rect>>& body)
	{
		std::vector<std::pair<std::string, Rect>> shown { { "top strip", layout.top.area }, { "bottom strip", layout.bottom.area } };
		for (size_t row = 0; row < layout.waveRows.size(); ++row)
			shown.emplace_back ("wave row " + std::to_string (row), layout.waveRows[row]);
		shown.insert (shown.end(), body.begin(), body.end());
		return shown;
	}

	std::vector<std::pair<std::string, Rect>> editorParts (const decklayout::Layout& layout)
	{
		std::vector<std::pair<std::string, Rect>> parts { { "sphere", layout.editor.sphere }, { "texts", layout.editor.texts },
														  { "value row", layout.editor.valueRow }, { "rec row", layout.editor.recRow } };
		for (int row = 0; row < decklayout::Editor::keyRows; ++row)
			for (int column = 0; column < decklayout::Editor::keyColumns; ++column)
				parts.emplace_back ("key " + std::to_string (row) + "/" + std::to_string (column), layout.editor.key (row, column));
		return parts;
	}

	std::vector<std::pair<std::string, Rect>> setupParts (const decklayout::Layout& layout)
	{
		return { { "settings", layout.setup.settings }, { "motion", layout.setup.motion }, { "workspaces", layout.setup.workspaces } };
	}

	void expectNoOverlap (const std::vector<std::pair<std::string, Rect>>& shown)
	{
		for (size_t i = 0; i < shown.size(); ++i)
			for (size_t j = i + 1; j < shown.size(); ++j)
				EXPECT_FALSE (shown[i].second.intersects (shown[j].second)) << shown[i].first << " overlaps " << shown[j].first;
	}
}

TEST (DeckLayout, LandscapeStartsAtAnAspectOfOneAndAHalf)
{
	EXPECT_TRUE (decklayout::isLandscape (deviceWidth, deviceHeight));
	EXPECT_TRUE (decklayout::isLandscape (900, 600));
	EXPECT_FALSE (decklayout::isLandscape (899, 600));
	EXPECT_FALSE (decklayout::isLandscape (768, 1024));
	EXPECT_FALSE (decklayout::isLandscape (100, 0));
}

// The deck's display: 600 px down over 87 mm; a 9 mm fingertip.
TEST (DeckLayout, TheDevicesFingertipIsNineMillimetres)
{
	EXPECT_EQ (decklayout::fingertipPixels(), 62);
	EXPECT_EQ (decklayout::fingertipPixels (10.0), 90);
}

// Portrait screens keep their own code (OneDeckView, SurfaceLayout): no mapping here.
TEST (DeckLayout, PortraitIsNotLaidOutHere)
{
	EXPECT_FALSE (decklayout::compute ({ 0, 0, 768, 1024 }, decklayout::fingertipPixels()).has_value());
}

TEST (DeckLayout, ColumnsAreEighthsOfTheWidthAndTile)
{
	const auto layout = deviceLayout();
	for (const auto* strip : { &layout.top, &layout.bottom })
	{
		auto x = strip->area.x;
		for (int i = 0; i < decklayout::keyColumns; ++i)
		{
			const auto column = strip->column (i);
			EXPECT_EQ (column.x, x) << "column " << i;
			EXPECT_EQ (column.w, deviceWidth / decklayout::keyColumns) << "column " << i;
			EXPECT_EQ (column.y, strip->area.y);
			EXPECT_EQ (column.h, strip->area.h);
			x = column.right();
		}
		EXPECT_EQ (x, strip->area.right());
	}
}

// The keys sit under and over the display's eight columns: the strips span the
// whole width, at its top and bottom edge.
TEST (DeckLayout, LabelStripsSitOverTheKeyColumns)
{
	const auto layout = deviceLayout();
	EXPECT_EQ (layout.top.area.x, 0);
	EXPECT_EQ (layout.top.area.y, 0);
	EXPECT_EQ (layout.top.area.w, deviceWidth);
	EXPECT_EQ (layout.bottom.area.x, 0);
	EXPECT_EQ (layout.bottom.area.bottom(), deviceHeight);
	EXPECT_EQ (layout.bottom.area.w, deviceWidth);
	for (int i = 0; i < decklayout::keyColumns; ++i)
	{
		EXPECT_EQ (layout.top.column (i).x, layout.bottom.column (i).x) << "column " << i;
		EXPECT_EQ (layout.top.column (i).w, layout.bottom.column (i).w) << "column " << i;
	}
	EXPECT_GT (layout.top.area.h, 0);
	EXPECT_EQ (layout.top.area.h, layout.bottom.area.h);
}

TEST (DeckLayout, NoRectanglesOverlap)
{
	const auto layout = deviceLayout();
	expectNoOverlap (shownWith (layout, { { "library", layout.library } }));
	expectNoOverlap (shownWith (layout, editorParts (layout)));
	expectNoOverlap (shownWith (layout, setupParts (layout)));
	for (const auto& [name, part] : setupParts (layout))
		EXPECT_TRUE (layout.setup.area.contains (part)) << name;
	EXPECT_EQ (layout.setup.area, layout.body) << "SETUP lies over the whole body";
	for (const auto& [name, part] : editorParts (layout))
		EXPECT_TRUE (layout.editor.area.contains (part)) << name;
	EXPECT_TRUE (layout.body.contains (layout.editor.area));
	EXPECT_TRUE (layout.body.contains (layout.library));
}

// From the top: label strip, the waveform stack, the layer's body, the cue strip -- no gaps between them.
TEST (DeckLayout, TheBandsTileTheDisplay)
{
	const auto layout = deviceLayout();
	EXPECT_EQ (layout.waves.y, layout.top.area.bottom());
	EXPECT_EQ (layout.body.y, layout.waves.bottom());
	EXPECT_EQ (layout.bottom.area.y, layout.body.bottom());
	for (const auto& band : { layout.waves, layout.body })
	{
		EXPECT_EQ (band.x, 0);
		EXPECT_EQ (band.w, deviceWidth);
	}
}

TEST (DeckLayout, EveryTouchTargetIsAtLeastTheFingertip)
{
	const auto layout = deviceLayout();
	const auto fingertip = decklayout::fingertipPixels();
	for (int row = 0; row < decklayout::Editor::keyRows; ++row)
		for (int column = 0; column < decklayout::Editor::keyColumns; ++column)
		{
			const auto key = layout.editor.key (row, column);
			EXPECT_GE (key.w, fingertip) << row << "/" << column;
			EXPECT_GE (key.h, fingertip) << row << "/" << column;
		}
	for (const auto& row : { layout.editor.valueRow, layout.editor.recRow })
	{
		EXPECT_GE (row.w, fingertip);
		EXPECT_GE (row.h, fingertip);
	}
	EXPECT_EQ (layout.editor.fingertip, fingertip);
	EXPECT_GE (layout.library.h, fingertip);
	for (const auto& [name, key] : setupParts (layout))
	{
		EXPECT_GE (key.w, fingertip) << name;
		EXPECT_GE (key.h, fingertip) << name;
	}
}

TEST (DeckLayout, SphereIsAtLeastThreeFingertipsAndSquare)
{
	const auto layout = deviceLayout();
	EXPECT_EQ (layout.editor.sphere.w, layout.editor.sphere.h);
	EXPECT_GE (layout.editor.sphere.w, 3 * decklayout::fingertipPixels());
}

TEST (DeckLayout, WaveformRowsAreEqualAndInsideTheDisplay)
{
	const auto layout = deviceLayout();
	auto y = layout.waves.y;
	for (const auto& row : layout.waveRows)
	{
		EXPECT_EQ (row.y, y);
		EXPECT_EQ (row.h, layout.waveRows[0].h);
		EXPECT_EQ (row.x, layout.waves.x);
		EXPECT_EQ (row.w, layout.waves.w);
		EXPECT_TRUE (device.contains (row));
		y = row.bottom();
	}
	EXPECT_EQ (y, layout.waves.bottom());
	EXPECT_GT (layout.waveRows[0].h, 0);
}

// Twice the display and twice the fingertip: every rectangle twice as large, within rounding.
TEST (DeckLayout, ScalesWithTheDisplayRectangle)
{
	const auto small = deviceLayout();
	const auto large = decklayout::compute ({ 0, 0, 2 * deviceWidth, 2 * deviceHeight }, 2 * decklayout::fingertipPixels());
	ASSERT_TRUE (large.has_value());
	constexpr int rounding = 4;
	const auto expectDouble = [] (const Rect& a, const Rect& b, const std::string& name)
	{
		EXPECT_NEAR (b.x, 2 * a.x, rounding) << name;
		EXPECT_NEAR (b.y, 2 * a.y, rounding) << name;
		EXPECT_NEAR (b.w, 2 * a.w, rounding) << name;
		EXPECT_NEAR (b.h, 2 * a.h, rounding) << name;
	};
	const auto smallParts = shownWith (small, editorParts (small)), largeParts = shownWith (*large, editorParts (*large));
	ASSERT_EQ (smallParts.size(), largeParts.size());
	for (size_t i = 0; i < smallParts.size(); ++i)
		expectDouble (smallParts[i].second, largeParts[i].second, smallParts[i].first);
	expectDouble (small.library, large->library, "library");
	const auto smallSetup = setupParts (small), largeSetup = setupParts (*large);
	for (size_t i = 0; i < smallSetup.size(); ++i)
		expectDouble (smallSetup[i].second, largeSetup[i].second, smallSetup[i].first);
}

// The display need not start at the window's corner.
TEST (DeckLayout, FollowsTheDisplaysOrigin)
{
	const auto atOrigin = deviceLayout();
	const auto moved = decklayout::compute ({ 170, 100, deviceWidth, deviceHeight }, decklayout::fingertipPixels());
	ASSERT_TRUE (moved.has_value());
	EXPECT_EQ (moved->top.column (3), atOrigin.top.column (3).translated (170, 100));
	EXPECT_EQ (moved->editor.sphere, atOrigin.editor.sphere.translated (170, 100));
	EXPECT_EQ (moved->library, atOrigin.library.translated (170, 100));
}

// The event sheet's twelve touch keys (Plan 12, task 12.3): four stems; TOP, SIDE, 3D and CLOSE;
// SNAP, DELETE PATH, UNDO, REDO. Its REC key and width slider are rows of the readouts.
TEST (DeckLayout, TheKeyBlockHoldsTheSheetsTwelveKeys)
{
	EXPECT_EQ (decklayout::Editor::keyRows * decklayout::Editor::keyColumns, 12);
	EXPECT_EQ (decklayout::Editor::keyColumns, 4) << "a row of stem keys, as the block's STEM 1-4";
}

// The readouts column: the texts on top, then the value row (the width slider) and the REC key,
// each a fingertip high, inside the column and in that order.
TEST (DeckLayout, TheReadoutsEndInTwoTouchRows)
{
	const auto layout = deviceLayout();
	const auto& e = layout.editor;
	for (const auto& part : { e.texts, e.valueRow, e.recRow })
	{
		EXPECT_TRUE (e.readouts.contains (part));
		EXPECT_EQ (part.x, e.readouts.x);
		EXPECT_EQ (part.w, e.readouts.w);
	}
	EXPECT_EQ (e.texts.y, e.readouts.y);
	EXPECT_EQ (e.valueRow.h, e.fingertip);
	EXPECT_EQ (e.recRow.h, e.fingertip);
	EXPECT_EQ (e.recRow.bottom(), e.readouts.bottom());
	EXPECT_EQ (e.valueRow.bottom() + e.keyGap, e.recRow.y);
	EXPECT_EQ (e.texts.bottom() + e.keyGap, e.valueRow.y);
	EXPECT_GE (e.texts.h, e.fingertip) << "room for four lines of text";
}

// SETUP (task 12.9): Settings on top, the workspace switch (MOTION and the list's arrow) under it, at
// the right end under the SETUP key, where the portrait screen's top bar has them.
TEST (DeckLayout, TheSetupKeysStandUnderTheSetupKey)
{
	const auto layout = deviceLayout();
	const auto& setup = layout.setup;
	const auto column = layout.top.column (layers::setupIndex);
	const auto centreX = column.x + column.w / 2;
	EXPECT_TRUE (setup.workspaces.x <= centreX && centreX < setup.workspaces.right());
	EXPECT_TRUE (setup.settings.x <= centreX && centreX < setup.settings.right());
	EXPECT_LT (setup.motion.x, setup.workspaces.x) << "MOTION left of the arrow, as on the top bar";
	EXPECT_EQ (setup.motion.y, setup.workspaces.y);
	EXPECT_LT (setup.settings.bottom(), setup.motion.y) << "Settings above the switch";
	EXPECT_EQ (setup.settings.y - layout.body.y, setup.motion.y - setup.settings.bottom()) << "one gap all round";
	EXPECT_EQ (setup.settings.right(), setup.workspaces.right());
	EXPECT_EQ (setup.settings.x, setup.motion.x);
}

// A column per key: the layer names (LayerModel, the editor the fourth) over the upper keys, the cue
// letters (CueStripModel) over the lower ones. The names themselves are those models' tests.
TEST (DeckLayout, TheEditorIsTheFourthLayerAndTheCuesAreLettered)
{
	EXPECT_EQ (layers::count, decklayout::keyColumns);
	EXPECT_EQ (CueStripModel::count, decklayout::keyColumns);
	EXPECT_EQ (layers::threeDIndex, 3);
}
