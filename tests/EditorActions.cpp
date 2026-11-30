// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "EditorActions.h"
#include "KeyboardBinding.h"

#include <optional>
#include <set>
#include <utility>
#include <vector>

using editor::Action;
using keyboard::Command;
using keyboard::KeyboardBinding;
using motionlite::Shape;

namespace
{
	// A deck's editor as EditorActions sees it, writing down what it was asked.
	struct FakeEditor : EditorActions::Editor
	{
		int editedStem = 0;
		bool rec = false;
		int undos = 0, redos = 0;
		std::vector<int> sheetToggles;
		struct Fired { int stem; Shape shape; bool immediate; };
		std::vector<Fired> fired;
		std::vector<int> stems;   // the events' stems, in track order
		int selected = -1;
		std::vector<int> nudges;

		int stem() const override { return editedStem; }
		void selectStem (int s) override { editedStem = s; }
		void fire (int s, Shape shape, bool immediate) override { fired.push_back ({ s, shape, immediate }); }
		void toggleRec() override { rec = ! rec; }
		void undo() override { ++undos; }
		void redo() override { ++redos; }
		void toggleSheet (int s) override { sheetToggles.push_back (s); }
		int eventCount() const override { return (int) stems.size(); }
		int eventStem (int index) const override { return stems[(size_t) index]; }
		int selectedEvent() const override { return selected; }
		void selectEvent (int index) override { selected = index; }
		bool nudgeSelected (int beats) override
		{
			if (selected < 0)
				return false;
			nudges.push_back (beats);
			return true;
		}
		struct Turn { int steps; bool fine; };
		std::vector<Turn> turns;
		int valuePushes = 0;
		bool turnValue (int steps, bool fine) override
		{
			turns.push_back ({ steps, fine });
			return true;
		}
		bool nextValue() override
		{
			++valuePushes;
			return true;
		}
		bool jogs = true;                    // the sheet open, the deck standing
		std::optional<double> snap;          // the sheet's SNAP
		struct Move { int steps; double stepBeats; };
		std::vector<Move> moves;
		bool jogMovesPlayhead() const override { return jogs; }
		std::optional<double> snapBeats() const override { return snap; }
		bool movePlayheadByBeats (int steps, double stepBeats) override
		{
			moves.push_back ({ steps, stepBeats });
			return true;
		}
	};

	struct FakeLists : EditorActions::Navigation
	{
		std::vector<std::pair<int, int>> steps;
		int selects = 0;
		bool navigate (int dx, int dy) override
		{
			steps.emplace_back (dx, dy);
			return true;
		}
		bool select() override
		{
			++selects;
			return true;
		}
	};

	// The keys held down, for KeyboardBinding::update.
	struct Keys
	{
		std::set<int> down;
		std::function<bool (int)> isDown() const
		{
			return [this] (int key) { return down.count (key) > 0; };
		}
	};

	// The command a key gave; a test failure, not a crash, when it gave none.
	Command bound (std::optional<Command> command)
	{
		if (! command)
		{
			ADD_FAILURE() << "the key is not bound";
			return {};
		}
		return *command;
	}

	std::optional<Action> editorAction (std::optional<Command> command)
	{
		if (! command || command->kind != Command::Kind::editor)
			return std::nullopt;
		return command->action;
	}
}

//==============================================================================
TEST (EditorActions, StemSelectChangesTheEditedStem)
{
	FakeEditor deck;
	EditorActions actions (deck);
	EXPECT_TRUE (actions.apply (Action::stemSelect (2)));
	EXPECT_EQ (deck.editedStem, 2);
	EXPECT_FALSE (actions.apply (Action::stemSelect (4))) << "there are four stems";
	EXPECT_FALSE (actions.apply (Action::stemSelect (-1)));
	EXPECT_EQ (deck.editedStem, 2);

	// The edited stem is the one a shot key fires.
	actions.apply (Action::fire (Shape::rise, false));
	ASSERT_EQ (deck.fired.size(), 1u);
	EXPECT_EQ (deck.fired[0].stem, 2);

	// The keyboard's stem keys are F1-F4.
	for (int n = 0; n < EditorActions::stemCount; ++n)
		EXPECT_EQ (editorAction (KeyboardBinding::pressed (keyboard::functionKey (n + 1), false)), Action::stemSelect (n));
}

TEST (EditorActions, FireIsQuantisedUnlessShift)
{
	const std::vector<std::pair<int, Shape>> shotKeys { { 'o', Shape::orbit }, { 'c', Shape::ping },
														{ 'r', Shape::rise }, { 't', Shape::scat } };
	for (const auto& [key, shape] : shotKeys)
	{
		EXPECT_EQ (editorAction (KeyboardBinding::pressed (key, false)), Action::fire (shape, false)) << (char) key;
		EXPECT_EQ (editorAction (KeyboardBinding::pressed (key, true)), Action::fire (shape, true)) << (char) key;
		EXPECT_EQ (bound (KeyboardBinding::pressed (key, false)).deck, keyboard::editorDeck);
	}

	FakeEditor deck;
	deck.editedStem = 1;
	EditorActions actions (deck);
	EXPECT_TRUE (actions.apply (Action::fire (Shape::scat, false)));
	EXPECT_TRUE (actions.apply (Action::fire (Shape::orbit, true)));
	ASSERT_EQ (deck.fired.size(), 2u);
	EXPECT_EQ (deck.fired[0].shape, Shape::scat);
	EXPECT_FALSE (deck.fired[0].immediate) << "at the next bar";
	EXPECT_EQ (deck.fired[1].shape, Shape::orbit);
	EXPECT_TRUE (deck.fired[1].immediate) << "SHIFT: now";
}

TEST (EditorActions, RecToggleArmsAndDisarms)
{
	EXPECT_EQ (editorAction (KeyboardBinding::pressed ('a', false)), Action::recToggle());

	FakeEditor deck;
	EditorActions actions (deck);
	EXPECT_TRUE (actions.apply (Action::recToggle()));
	EXPECT_TRUE (deck.rec);
	EXPECT_TRUE (actions.apply (Action::recToggle()));
	EXPECT_FALSE (deck.rec);
}

TEST (EditorActions, UndoAndShiftUndoAreRedo)
{
	// Each deck's undo key, the same place under each hand; SHIFT turns it into redo. The redo keys stay.
	const auto undoA = KeyboardBinding::pressed ('z', false), redoA = KeyboardBinding::pressed ('z', true);
	const auto undoB = KeyboardBinding::pressed ('m', false), redoB = KeyboardBinding::pressed ('m', true);
	ASSERT_TRUE (undoA && redoA && undoB && redoB);
	EXPECT_EQ (undoA->action, Action::undo());
	EXPECT_EQ (redoA->action, Action::redo());
	EXPECT_EQ (undoA->deck, 0);
	EXPECT_EQ (redoA->deck, 0);
	EXPECT_EQ (undoB->action, Action::undo());
	EXPECT_EQ (redoB->action, Action::redo());
	EXPECT_EQ (undoB->deck, 1);
	EXPECT_EQ (bound (KeyboardBinding::pressed ('x', false)).action, Action::redo());
	EXPECT_EQ (bound (KeyboardBinding::pressed ('x', false)).deck, 0);
	EXPECT_EQ (bound (KeyboardBinding::pressed (',', false)).action, Action::redo());
	EXPECT_EQ (bound (KeyboardBinding::pressed (',', false)).deck, 1);

	FakeEditor deck;
	EditorActions actions (deck);
	EXPECT_TRUE (actions.apply (Action::undo()));
	EXPECT_TRUE (actions.apply (Action::redo()));
	EXPECT_TRUE (actions.apply (Action::redo()));
	EXPECT_EQ (deck.undos, 1);
	EXPECT_EQ (deck.redos, 2);
}

TEST (EditorActions, NudgeNeedsShift)
{
	EXPECT_EQ (editorAction (KeyboardBinding::pressed ('g', false)), Action::eventStep (-1));
	EXPECT_EQ (editorAction (KeyboardBinding::pressed ('h', false)), Action::eventStep (1));
	EXPECT_EQ (editorAction (KeyboardBinding::pressed ('g', true)), Action::nudge (-1));
	EXPECT_EQ (editorAction (KeyboardBinding::pressed ('h', true)), Action::nudge (1));

	FakeEditor deck;
	deck.stems = { 0, 0 };
	deck.selected = 0;
	EditorActions actions (deck);
	EXPECT_TRUE (actions.apply (Action::eventStep (1)));
	EXPECT_TRUE (deck.nudges.empty()) << "a step only selects";
	EXPECT_TRUE (actions.apply (Action::nudge (-1)));
	EXPECT_EQ (deck.nudges, std::vector<int> { -1 });
	EXPECT_EQ (deck.selected, 1) << "a nudge moves the event, not the selection";

	deck.selected = -1;
	EXPECT_FALSE (actions.apply (Action::nudge (1))) << "nothing selected";
}

TEST (EditorActions, EventStepWalksTheStemsEventsAndStopsAtTheEnds)
{
	FakeEditor deck;
	deck.editedStem = 0;
	deck.stems = { 1, 0, 1, 0, 0, 2 };   // stem 0's events: 1, 3, 4
	EditorActions actions (deck);

	EXPECT_TRUE (actions.apply (Action::eventStep (1)));
	EXPECT_EQ (deck.selected, 1) << "nothing selected: the stem's first";
	EXPECT_TRUE (actions.apply (Action::eventStep (1)));
	EXPECT_EQ (deck.selected, 3);
	EXPECT_TRUE (actions.apply (Action::eventStep (1)));
	EXPECT_EQ (deck.selected, 4);
	EXPECT_FALSE (actions.apply (Action::eventStep (1))) << "the last: it stays";
	EXPECT_EQ (deck.selected, 4);
	EXPECT_TRUE (actions.apply (Action::eventStep (-2)));
	EXPECT_EQ (deck.selected, 1) << "a burst of two";
	EXPECT_FALSE (actions.apply (Action::eventStep (-1))) << "the first: it stays";
	EXPECT_EQ (deck.selected, 1);
	EXPECT_TRUE (actions.apply (Action::eventStep (5)));
	EXPECT_EQ (deck.selected, 4) << "a burst past the end stops at the last";

	deck.selected = 2;   // another stem's event: the walk starts where it stands
	EXPECT_TRUE (actions.apply (Action::eventStep (-1)));
	EXPECT_EQ (deck.selected, 1);

	deck.selected = -1;
	EXPECT_TRUE (actions.apply (Action::eventStep (-1)));
	EXPECT_EQ (deck.selected, 4) << "nothing selected, back: the stem's last";

	deck.editedStem = 3;   // no events
	deck.selected = -1;
	EXPECT_FALSE (actions.apply (Action::eventStep (1)));
	EXPECT_EQ (deck.selected, -1);
}

TEST (EditorActions, SheetToggleOpensOnTheEditedStem)
{
	EXPECT_EQ (editorAction (KeyboardBinding::pressed ('e', false)), Action::sheetToggle());
	FakeEditor deck;
	deck.editedStem = 3;
	EditorActions actions (deck);
	EXPECT_TRUE (actions.apply (Action::sheetToggle()));
	EXPECT_EQ (deck.sheetToggles, std::vector<int> { 3 });
}

// The value encoder turns the editor's focused value (Task 12.4); the joystick's steps and push go to
// the screen's lists (Task 12.5), never to the editor.
TEST (EditorActions, ValueGoesToTheEditorAndTheStickToTheLists)
{
	EXPECT_EQ (editorAction (KeyboardBinding::pressed ('-', false)), Action::valueTurn (-1, false));
	EXPECT_EQ (editorAction (KeyboardBinding::pressed ('+', false)), Action::valueTurn (1, false));
	EXPECT_EQ (editorAction (KeyboardBinding::pressed ('-', true)), Action::valueTurn (-1, true)) << "SHIFT: fine";
	EXPECT_EQ (editorAction (KeyboardBinding::pressed ('+', true)), Action::valueTurn (1, true));
	EXPECT_EQ (editorAction (KeyboardBinding::pressed ('v', false)), Action::valueFocusNext());
	EXPECT_NE (Action::valueTurn (1, true), Action::valueTurn (1, false));

	FakeEditor deck;
	EditorActions withoutSink (deck);
	EXPECT_TRUE (withoutSink.apply (Action::valueTurn (-2, true)));
	EXPECT_TRUE (withoutSink.apply (Action::valueFocusNext()));
	ASSERT_EQ (deck.turns.size(), 1u);
	EXPECT_EQ (deck.turns[0].steps, -2);
	EXPECT_TRUE (deck.turns[0].fine);
	EXPECT_EQ (deck.valuePushes, 1);
	EXPECT_FALSE (withoutSink.apply (Action::valueTurn (0, false))) << "no detent, no turn";
	EXPECT_EQ (deck.turns.size(), 1u);
	EXPECT_FALSE (withoutSink.apply (Action::navigate (0, 1))) << "no lists, nothing to navigate";
	EXPECT_FALSE (withoutSink.apply (Action::select()));

	FakeLists lists;
	EditorActions actions (deck, &lists);
	EXPECT_TRUE (actions.apply (Action::navigate (0, -1)));
	EXPECT_TRUE (actions.apply (Action::navigate (1, 0)));
	EXPECT_TRUE (actions.apply (Action::select()));
	EXPECT_EQ (lists.steps, (std::vector<std::pair<int, int>> { { 0, -1 }, { 1, 0 } }));
	EXPECT_EQ (lists.selects, 1);
	EXPECT_FALSE (actions.apply (Action::navigate (0, 0))) << "no step";
	EXPECT_NE (Action::navigate (0, 1), Action::navigate (0, -1));
	EXPECT_TRUE (deck.fired.empty() && deck.undos == 0 && deck.redos == 0) << "the deck is not touched";
}

//==============================================================================
// The jog in the editor (Task 12.6): while the editor takes it (sheet open, deck standing) a turn
// moves the playhead by steps of the grid: a beat, the snap's step, a bar with SHIFT.
TEST (EditorJog, PausedJogMovesBeatByBeatInEditorMode)
{
	FakeEditor deck;
	EditorActions actions (deck);
	EXPECT_TRUE (actions.apply (Action::jogTurn (1, false)));
	EXPECT_TRUE (actions.apply (Action::jogTurn (-3, false)));
	ASSERT_EQ (deck.moves.size(), 2u);
	EXPECT_EQ (deck.moves[0].steps, 1);
	EXPECT_EQ (deck.moves[0].stepBeats, 1.0) << "no snap: a beat";
	EXPECT_EQ (deck.moves[1].steps, -3);
	EXPECT_FALSE (actions.apply (Action::jogTurn (0, false))) << "no detent, no move";
	EXPECT_EQ (deck.moves.size(), 2u);
}

TEST (EditorJog, SnapSetMovesBySnapSteps)
{
	FakeEditor deck;
	EditorActions actions (deck);
	for (const double snap : { 1.0, 0.5, 0.25 })
	{
		deck.snap = snap;
		EXPECT_TRUE (actions.apply (Action::jogTurn (2, false)));
		ASSERT_FALSE (deck.moves.empty());
		EXPECT_EQ (deck.moves.back().steps, 2);
		EXPECT_EQ (deck.moves.back().stepBeats, snap);
	}
}

TEST (EditorJog, ShiftChangesTheStep)
{
	FakeEditor deck;
	EditorActions actions (deck);
	EXPECT_TRUE (actions.apply (Action::jogTurn (1, true)));
	ASSERT_EQ (deck.moves.size(), 1u);
	EXPECT_EQ (deck.moves.back().stepBeats, motionlite::beatsPerBar) << "SHIFT: a bar";
	deck.snap = 0.25;
	EXPECT_TRUE (actions.apply (Action::jogTurn (-1, true)));
	ASSERT_EQ (deck.moves.size(), 2u);
	EXPECT_EQ (deck.moves.back().stepBeats, motionlite::beatsPerBar) << "a bar, whatever the snap";
	EXPECT_EQ (deck.moves.back().steps, -1);
	EXPECT_NE (Action::jogTurn (1, true), Action::jogTurn (1, false));
}

TEST (EditorJog, OutsideEditorJogIsUntouched)
{
	FakeEditor deck;
	deck.jogs = false;   // the sheet closed, or the deck playing
	EditorActions actions (deck);
	EXPECT_FALSE (actions.apply (Action::jogTurn (1, false))) << "the jog nudges and searches as always";
	EXPECT_FALSE (actions.apply (Action::jogTurn (-1, true)));
	EXPECT_TRUE (deck.moves.empty());
}

TEST (EditorJog, JogDoesNothingToEvents)
{
	FakeEditor deck;
	deck.stems = { 0, 0, 1 };
	deck.selected = 1;
	EditorActions actions (deck);
	EXPECT_TRUE (actions.apply (Action::jogTurn (2, false)));
	EXPECT_TRUE (actions.apply (Action::jogTurn (-1, true)));
	EXPECT_TRUE (deck.nudges.empty()) << "EVENT + SHIFT nudges, the jog does not";
	EXPECT_EQ (deck.selected, 1) << "nor does it select";
	EXPECT_TRUE (deck.turns.empty() && deck.fired.empty() && deck.undos == 0 && deck.redos == 0 && ! deck.rec);
}

TEST (EditorJog, PageKeysAreTheJog)
{
	EXPECT_EQ (editorAction (KeyboardBinding::pressed (keyboard::pageUpKey, false)), Action::jogTurn (-1, false));
	EXPECT_EQ (editorAction (KeyboardBinding::pressed (keyboard::pageDownKey, false)), Action::jogTurn (1, false));
	EXPECT_EQ (editorAction (KeyboardBinding::pressed (keyboard::pageUpKey, true)), Action::jogTurn (-1, true));
	EXPECT_EQ (editorAction (KeyboardBinding::pressed (keyboard::pageDownKey, true)), Action::jogTurn (1, true));
	EXPECT_EQ (bound (KeyboardBinding::pressed (keyboard::pageDownKey, false)).deck, keyboard::editorDeck);
	// No other key gives a jog turn, and the page keys are no other key's codes.
	for (const auto key : KeyboardBinding::keys())
		if (key != keyboard::pageUpKey && key != keyboard::pageDownKey)
			for (const bool shift : { false, true })
			{
				const auto action = editorAction (KeyboardBinding::pressed (key, shift));
				EXPECT_FALSE (action && action->kind == Action::Kind::jogTurn) << key;
			}
	EXPECT_FALSE (keyboard::isFunctionKey (keyboard::pageUpKey));
	EXPECT_FALSE (keyboard::isArrowKey (keyboard::pageUpKey) || keyboard::isArrowKey (keyboard::pageDownKey));
	EXPECT_NE (keyboard::pageUpKey, keyboard::enterKey);
	EXPECT_NE (keyboard::pageDownKey, keyboard::enterKey);
}

//==============================================================================
// Today's deck keys, unchanged: D/L play, S/K cue (held), 1-4 / 7-0 the stems' mutes.
TEST (KeyboardBinding, TodaysDeckKeysStay)
{
	const auto play = [] (int key) { return KeyboardBinding::pressed (key, false); };
	ASSERT_TRUE (play ('d') && play ('l'));
	EXPECT_EQ (bound (play ('d')).kind, Command::Kind::play);
	EXPECT_EQ (bound (play ('d')).deck, 0);
	EXPECT_EQ (bound (play ('l')).kind, Command::Kind::play);
	EXPECT_EQ (bound (play ('l')).deck, 1);
	EXPECT_EQ (bound (play ('s')).kind, Command::Kind::cue);
	EXPECT_EQ (bound (play ('s')).deck, 0);
	EXPECT_EQ (bound (play ('k')).deck, 1);
	ASSERT_TRUE (KeyboardBinding::released ('s'));
	EXPECT_FALSE (bound (KeyboardBinding::released ('s')).down);
	EXPECT_FALSE (KeyboardBinding::released ('d')) << "only CUE answers its release";
	for (int s = 0; s < 4; ++s)
	{
		const auto a = play ('1' + s), b = play ("7890"[s]);
		ASSERT_TRUE (a && b);
		EXPECT_EQ (a->kind, Command::Kind::mute);
		EXPECT_EQ (a->deck, 0);
		EXPECT_EQ (a->stem, s);
		EXPECT_EQ (b->deck, 1);
		EXPECT_EQ (b->stem, s);
	}
	// SHIFT changes none of them.
	for (const int key : { 'd', 'l', 's', 'k', '1', '0' })
		EXPECT_EQ (bound (KeyboardBinding::pressed (key, true)), bound (play (key))) << (char) key;
}

// Every key in the table answers, and no key answers twice.
TEST (KeyboardBinding, EveryKeyIsInTheTableOnce)
{
	const auto& keys = KeyboardBinding::keys();
	EXPECT_EQ (std::set<int> (keys.begin(), keys.end()).size(), keys.size());
	for (const auto key : keys)
	{
		EXPECT_TRUE (KeyboardBinding::binds (key));
		EXPECT_TRUE (KeyboardBinding::pressed (key, false).has_value());
	}
}

TEST (KeyboardBinding, UnboundKeyDoesNothing)
{
	for (const int key : std::vector<int> { 'q', 'b', 'y', '5', ' ', keyboard::functionKey (13) })
	{
		EXPECT_FALSE (KeyboardBinding::binds (key)) << key;
		EXPECT_FALSE (KeyboardBinding::pressed (key, false)) << key;
		EXPECT_FALSE (KeyboardBinding::pressed (key, true)) << key;
	}
	KeyboardBinding binding;
	Keys keys;
	keys.down = { 'q' };
	EXPECT_TRUE (binding.update (keys.isDown(), false, false).empty());
}

TEST (KeyboardBinding, KeysIgnoredWhileTyping)
{
	KeyboardBinding binding;
	Keys keys;
	keys.down = { 'o' };
	EXPECT_TRUE (binding.update (keys.isDown(), false, true).empty()) << "an o in the search is an o";
	keys.down.clear();
	EXPECT_TRUE (binding.update (keys.isDown(), false, true).empty());
	EXPECT_TRUE (binding.update (keys.isDown(), false, false).empty());
}

TEST (KeyboardBinding, AHeldKeyActsOnce)
{
	KeyboardBinding binding;
	Keys keys;
	keys.down = { 'o' };
	auto commands = binding.update (keys.isDown(), true, false);
	ASSERT_EQ (commands.size(), 1u);
	EXPECT_EQ (commands[0].action, Action::fire (Shape::orbit, true));
	EXPECT_TRUE (binding.update (keys.isDown(), true, false).empty()) << "held: the repeat is not a press";
	keys.down.clear();
	EXPECT_TRUE (binding.update (keys.isDown(), true, false).empty()) << "a shot key does nothing at its release";
	keys.down = { 'o' };
	EXPECT_EQ (binding.update (keys.isDown(), false, false).size(), 1u) << "pressed again";

	// CUE previews while held: its press and its release.
	keys.down = { 's' };
	commands = binding.update (keys.isDown(), false, false);
	ASSERT_EQ (commands.size(), 1u);
	EXPECT_TRUE (commands[0].down);
	keys.down.clear();
	commands = binding.update (keys.isDown(), false, false);
	ASSERT_EQ (commands.size(), 1u);
	EXPECT_EQ (commands[0].kind, Command::Kind::cue);
	EXPECT_FALSE (commands[0].down);
}
