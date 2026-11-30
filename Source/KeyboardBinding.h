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
//   F5 ... F12      the menu layers' eight keys above the display: DECK LIBRARY STEMS 3D FX CLIPS SYNC SETUP
//                   (LayerModel.h; only LIBRARY and 3D do something yet)
//
//   The joystick, simulated on a PC (StickNavigator.h):
//   arrow keys      the stick deflected fully while held: up and down step through the library
//   Enter           its push: the library's selected row, as a double tap loads it
//
//   The jog in the editor, simulated on a PC (JogStepper.h): while the sheet is open and the deck stands
//   Page Up         the playhead a step back (a beat, or the snap's step); with SHIFT: a bar
//   Page Down       a step on; with SHIFT: a bar
//
// The shot keys are A3 Tunes' (ShotKeys) where the deck has nothing on the letter already: S is
// deck A's CUE, so SCAT is T, and 1-4 are deck A's mutes, so the stems are F1-F4.
namespace keyboard
{
	// A key: its character in lower case, or a function key, which is not a character.
	constexpr int functionKeyBase = 0x110000;   // above Unicode
	constexpr int functionKey (int number) { return functionKeyBase + number; }   // F1: functionKey (1)
	constexpr int functionKeyCount = 0x100;
	constexpr bool isFunctionKey (int key) { return key > functionKeyBase && key < functionKeyBase + functionKeyCount; }
	constexpr int functionKeyNumber (int key) { return key - functionKeyBase; }

	// The simulated joystick's keys, past the function keys: none of them has a character.
	constexpr int arrowLeft = functionKeyBase + functionKeyCount + 1;
	constexpr int arrowRight = arrowLeft + 1;
	constexpr int arrowUp = arrowLeft + 2;
	constexpr int arrowDown = arrowLeft + 3;
	constexpr int enterKey = arrowLeft + 4;
	constexpr bool isArrowKey (int key) { return key >= arrowLeft && key <= arrowDown; }
	// The jog in the editor, simulated on a PC (Task 12.6): Page Up a detent back, Page Down on.
	constexpr int pageUpKey = arrowLeft + 5;
	constexpr int pageDownKey = arrowLeft + 6;

	// The menu layers' eight keys above the deck's display (Task 12.7), simulated on a PC by F5 to F12:
	// F1 to F4 are the stems, the page keys the jog, the arrows and Enter the joystick.
	constexpr int firstLayerFunctionKey = 5, layerKeyCount = 8;
	constexpr int layerKey (int layer) { return functionKey (firstLayerFunctionKey + layer); }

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

		// The arrow keys, polled with the table's keys by update but giving no command: the
		// simulated joystick's deflection, each axis -1, 0 or 1 (x right, y up), which the screen
		// hands to its StickNavigator as often as it ticks. At rest while typing.
		static const std::vector<int>& arrowKeys();
		struct Deflection
		{
			float x = 0.0f, y = 0.0f;
		};
		Deflection stick() const;

	private:
		std::set<int> held;
		bool typingNow = false;   // at the last update
	};
}
