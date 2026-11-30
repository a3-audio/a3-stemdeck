// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "KeyboardBinding.h"

#include <algorithm>

namespace keyboard
{
	namespace
	{
		using editor::Action;
		using motionlite::Shape;

		struct Entry
		{
			int key;
			Command plain;
			std::optional<Command> shifted;   // none: SHIFT changes nothing
		};

		Command deckKey (Command::Kind kind, int deck, int stem = -1)
		{
			Command c;
			c.kind = kind;
			c.deck = deck;
			c.stem = stem;
			return c;
		}

		Command editorKey (Action action, int deck = editorDeck)
		{
			Command c;
			c.kind = Command::Kind::editor;
			c.deck = deck;
			c.action = action;
			return c;
		}

		std::vector<Entry> makeTable()
		{
			std::vector<Entry> table {
				{ 'd', deckKey (Command::Kind::play, 0), {} },
				{ 'l', deckKey (Command::Kind::play, 1), {} },
				{ 's', deckKey (Command::Kind::cue, 0), {} },
				{ 'k', deckKey (Command::Kind::cue, 1), {} },

				{ 'z', editorKey (Action::undo(), 0), editorKey (Action::redo(), 0) },
				{ 'x', editorKey (Action::redo(), 0), {} },
				{ 'm', editorKey (Action::undo(), 1), editorKey (Action::redo(), 1) },
				{ ',', editorKey (Action::redo(), 1), {} },

				{ 'o', editorKey (Action::fire (Shape::orbit, false)), editorKey (Action::fire (Shape::orbit, true)) },
				{ 'c', editorKey (Action::fire (Shape::ping, false)), editorKey (Action::fire (Shape::ping, true)) },
				{ 'r', editorKey (Action::fire (Shape::rise, false)), editorKey (Action::fire (Shape::rise, true)) },
				{ 't', editorKey (Action::fire (Shape::scat, false)), editorKey (Action::fire (Shape::scat, true)) },
				{ 'a', editorKey (Action::recToggle()), {} },
				{ 'g', editorKey (Action::eventStep (-1)), editorKey (Action::nudge (-1)) },
				{ 'h', editorKey (Action::eventStep (1)), editorKey (Action::nudge (1)) },
				{ 'e', editorKey (Action::sheetToggle()), {} },
				{ '-', editorKey (Action::valueTurn (-1, false)), editorKey (Action::valueTurn (-1, true)) },
				{ '+', editorKey (Action::valueTurn (1, false)), editorKey (Action::valueTurn (1, true)) },
				{ 'v', editorKey (Action::valueFocusNext()), {} },
				{ enterKey, editorKey (Action::select()), {} },
				{ pageUpKey, editorKey (Action::jogTurn (-1, false)), editorKey (Action::jogTurn (-1, true)) },
				{ pageDownKey, editorKey (Action::jogTurn (1, false)), editorKey (Action::jogTurn (1, true)) },
			};
			for (int s = 0; s < 4; ++s)
			{
				table.push_back ({ '1' + s, deckKey (Command::Kind::mute, 0, s), {} });
				table.push_back ({ "7890"[s], deckKey (Command::Kind::mute, 1, s), {} });
				table.push_back ({ functionKey (s + 1), editorKey (Action::stemSelect (s)), {} });
			}
			for (int layer = 0; layer < layerKeyCount; ++layer)
				table.push_back ({ layerKey (layer), editorKey (Action::layerSelect (layer)), {} });
			return table;
		}

		const std::vector<Entry>& table()
		{
			static const auto entries = makeTable();
			return entries;
		}

		const Entry* entryOf (int key)
		{
			const auto& entries = table();
			const auto found = std::find_if (entries.begin(), entries.end(), [key] (const Entry& e) { return e.key == key; });
			return found == entries.end() ? nullptr : &*found;
		}
	}

	const std::vector<int>& KeyboardBinding::keys()
	{
		static const auto all = []
		{
			std::vector<int> keys;
			for (const auto& entry : table())
				keys.push_back (entry.key);
			return keys;
		}();
		return all;
	}

	bool KeyboardBinding::binds (int key)
	{
		return entryOf (key) != nullptr || isArrowKey (key);
	}

	std::optional<Command> KeyboardBinding::pressed (int key, bool shift)
	{
		const auto* entry = entryOf (key);
		if (entry == nullptr)
			return std::nullopt;
		return shift && entry->shifted ? *entry->shifted : entry->plain;
	}

	std::optional<Command> KeyboardBinding::released (int key)
	{
		const auto* entry = entryOf (key);
		if (entry == nullptr || entry->plain.kind != Command::Kind::cue)
			return std::nullopt;
		auto release = entry->plain;
		release.down = false;
		return release;
	}

	const std::vector<int>& KeyboardBinding::arrowKeys()
	{
		static const std::vector<int> arrows { arrowLeft, arrowRight, arrowUp, arrowDown };
		return arrows;
	}

	KeyboardBinding::Deflection KeyboardBinding::stick() const
	{
		if (typingNow)
			return {};
		const auto axis = [this] (int negative, int positive)
		{
			return (held.count (positive) > 0 ? 1.0f : 0.0f) - (held.count (negative) > 0 ? 1.0f : 0.0f);
		};
		return { axis (arrowLeft, arrowRight), axis (arrowDown, arrowUp) };
	}

	std::vector<Command> KeyboardBinding::update (const std::function<bool (int)>& isDown, bool shift, bool typing)
	{
		std::vector<Command> commands;
		typingNow = typing;
		if (typing)
			return commands;
		const auto poll = [&] (int key)
		{
			const auto down = isDown (key);
			const auto wasDown = held.count (key) > 0;
			if (down == wasDown)
				return;
			if (down)
				held.insert (key);
			else
				held.erase (key);
			if (const auto command = down ? pressed (key, shift) : released (key))
				commands.push_back (*command);
		};
		for (const auto key : keys())
			poll (key);
		for (const auto key : arrowKeys())
			poll (key);   // no command: they are the stick's deflection (stick())
		return commands;
	}
}
