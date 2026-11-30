// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "EditorAction.h"

#include <functional>
#include <optional>
#include <set>
#include <vector>

// StemDeck's one key table (plan 12, Task 12.1): what every key of the computer's keyboard does.
// Pure: no JUCE; the screens poll the keys it names and carry out what it returns.
//
//   Deck A          Deck B
//   D               L                PLAY
//   S (held)        K (held)         CUE, previewing while held
//   1 2 3 4         7 8 9 0          stem MUTE
//   Z               M                undo the deck's event edits; with SHIFT: redo
//   X               ,                redo
//
//   The editor's deck (the screen decides which: the one with the sheet open):
//   O C R T         ORBIT CROSS RISE SCAT for the edited stem; SHIFT: now, not at the next bar
//   F1 F2 F3 F4     the edited stem
//   A               3D REC on, off
//   G H             the edited stem's previous, next event; with SHIFT: nudge it a beat back, on
//   E               the 3D event sheet open, closed
//   - +             turn the selected event's focused value down, up; with SHIFT: finely
//   V               the next value to turn (the value encoder's push)
//
// The shot keys are A3 Tunes' (ShotKeys) where the deck has nothing on the letter already: S is
// deck A's CUE, so SCAT is T, and 1-4 are deck A's mutes, so the stems are F1-F4.
namespace keyboard
{
	// A key: its character in lower case, or a function key, which is not a character.
	constexpr int functionKeyBase = 0x110000;   // above Unicode
	constexpr int functionKey (int number) { return functionKeyBase + number; }   // F1: functionKey (1)
	constexpr bool isFunctionKey (int key) { return key > functionKeyBase; }
	constexpr int functionKeyNumber (int key) { return key - functionKeyBase; }

	// Deck -1: the deck the editor works on, which the screen knows.
	constexpr int editorDeck = -1;

	struct Command
	{
		enum class Kind { play, cue, mute, editor };
		Kind kind = Kind::editor;
		int deck = editorDeck;
		int stem = -1;      // mute
		bool down = true;   // cue: false at the release
		editor::Action action;

		bool operator== (const Command& o) const
		{
			return kind == o.kind && deck == o.deck && stem == o.stem && down == o.down && action == o.action;
		}
	};

	class KeyboardBinding
	{
	public:
		// Every key in the table, to poll.
		static const std::vector<int>& keys();
		static bool binds (int key);

		// What a key going down does, with SHIFT held or not; nothing for a key not in the table.
		static std::optional<Command> pressed (int key, bool shift);
		// What its release does: only CUE's.
		static std::optional<Command> released (int key);

		// The screen's keyStateChanged: every bound key's state now (`isDown`), SHIFT, and whether a
		// text field has the keyboard. Returns what the keys that went down or up since the last call
		// do. A key held down does it once (the keyboard's repeat is not a press); while typing
		// nothing is done and nothing remembered, so a key still held when the typing ends counts then.
		std::vector<Command> update (const std::function<bool (int key)>& isDown, bool shift, bool typing);

	private:
		std::set<int> held;
	};
}
