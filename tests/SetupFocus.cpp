// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "EditorActions.h"
#include "SetupFocus.h"

#include <vector>

// The joystick on SETUP's keys (Plan 12, task 12.9): Settings, MOTION, the workspace list's arrow.
using setup::Key;
using setup::KeyFocus;

namespace
{
	struct Pressed
	{
		std::vector<Key> keys;
		KeyFocus focus { [this] (Key key) { keys.push_back (key); } };
	};

	// A step as the joystick gives it: `dx` +1 right, `dy` +1 up.
	constexpr int up = 1, down = -1, right = 1, left = -1;
}

TEST (SetupFocus, StartsOnSettings)
{
	Pressed p;
	EXPECT_EQ (p.focus.focused(), Key::settings);
	EXPECT_EQ (setup::keyCount, 3);
}

// Down (or right) walks Settings, MOTION, the arrow and stops at the arrow: up and down alone reach
// every key, so a stick that only moves up and down is enough.
TEST (SetupFocus, DownAndRightWalkOnAndStopAtTheLast)
{
	Pressed p;
	EXPECT_TRUE (p.focus.navigate (0, down));
	EXPECT_EQ (p.focus.focused(), Key::motion);
	EXPECT_TRUE (p.focus.navigate (right, 0));
	EXPECT_EQ (p.focus.focused(), Key::workspaces);
	EXPECT_FALSE (p.focus.navigate (0, down)) << "the last key: a step past it moves nothing";
	EXPECT_FALSE (p.focus.navigate (right, 0));
	EXPECT_EQ (p.focus.focused(), Key::workspaces);
}

TEST (SetupFocus, UpAndLeftWalkBackAndStopAtTheFirst)
{
	Pressed p;
	p.focus.navigate (0, down);
	p.focus.navigate (0, down);
	EXPECT_TRUE (p.focus.navigate (0, up));
	EXPECT_EQ (p.focus.focused(), Key::motion);
	EXPECT_TRUE (p.focus.navigate (left, 0));
	EXPECT_EQ (p.focus.focused(), Key::settings);
	EXPECT_FALSE (p.focus.navigate (0, up));
	EXPECT_FALSE (p.focus.navigate (left, 0));
	EXPECT_FALSE (p.focus.navigate (0, 0));
	EXPECT_EQ (p.focus.focused(), Key::settings);
}

TEST (SetupFocus, PushPressesTheFocusedKey)
{
	Pressed p;
	EXPECT_TRUE (p.focus.select());
	p.focus.navigate (0, down);
	EXPECT_TRUE (p.focus.select());
	p.focus.navigate (0, down);
	EXPECT_TRUE (p.focus.select());
	EXPECT_EQ (p.keys, (std::vector<Key> { Key::settings, Key::motion, Key::workspaces }));
}

TEST (SetupFocus, ResetGoesBackToSettingsAndSaysSo)
{
	Pressed p;
	int changes = 0;
	p.focus.onFocusChanged = [&changes] { ++changes; };
	p.focus.navigate (0, down);
	EXPECT_EQ (changes, 1);
	p.focus.navigate (0, up);
	p.focus.navigate (0, up);
	EXPECT_EQ (changes, 2) << "a step that moved nothing is no change";
	p.focus.navigate (0, down);
	p.focus.reset();
	EXPECT_EQ (p.focus.focused(), Key::settings);
	EXPECT_EQ (changes, 4);
}

// The joystick's actions reach the focus when it is the screen's navigation.
TEST (SetupFocus, TheEditorsJoystickActionsReachIt)
{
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
	} editor;
	Pressed p;
	EditorActions actions (editor, &p.focus);
	EXPECT_TRUE (actions.apply (editor::Action::navigate (0, down)));
	EXPECT_TRUE (actions.apply (editor::Action::select()));
	EXPECT_EQ (p.keys, std::vector<Key> { Key::motion });
}
