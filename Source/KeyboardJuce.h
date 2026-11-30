// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <JuceHeader.h>
#include "KeyboardBinding.h"

#include <array>

// KeyboardBinding's keys as JUCE knows them: the screens poll them in keyStateChanged and swallow
// them (with their repeats) in keyPressed.
namespace keyboard
{
	inline int juceFunctionKey (int number)
	{
		static const std::array<int, 4> codes { juce::KeyPress::F1Key, juce::KeyPress::F2Key,
												juce::KeyPress::F3Key, juce::KeyPress::F4Key };
		return number >= 1 && number <= (int) codes.size() ? codes[(size_t) number - 1] : -1;
	}

	// A letter counts with or without SHIFT (or caps lock), as the keys always did.
	inline bool isDownNow (int key)
	{
		if (isFunctionKey (key))
		{
			const auto code = juceFunctionKey (functionKeyNumber (key));
			return code >= 0 && juce::KeyPress::isKeyCurrentlyDown (code);
		}
		return juce::KeyPress::isKeyCurrentlyDown (key)
			|| juce::KeyPress::isKeyCurrentlyDown (juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) key));
	}

	// The table's key a press is, or -1.
	inline int keyOf (const juce::KeyPress& press)
	{
		for (int n = 1; n <= 4; ++n)
			if (press.getKeyCode() == juceFunctionKey (n))
				return functionKey (n);
		const auto c = (int) juce::CharacterFunctions::toLowerCase (press.getTextCharacter());
		if (KeyboardBinding::binds (c))
			return c;
		// SHIFT + a key whose character changes with it (SHIFT + G is "G", fine; SHIFT + , is not ","):
		// the key code is the unshifted key's.
		const auto code = (int) juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) press.getKeyCode());
		return KeyboardBinding::binds (code) ? code : -1;
	}

	inline bool shiftNow()
	{
		return juce::ModifierKeys::getCurrentModifiersRealtime().isShiftDown();
	}
}
