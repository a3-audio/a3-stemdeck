// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <a3t/Events.h>
#include <a3t/NoteValue.h>

#include <optional>
#include <vector>

// The value encoder (plan 12, Task 12.4): which value of the selected event a turn changes, and by
// how much. Pure: no JUCE, no deck.
//
//   shot        LENGTH, SPEED   (a push of the encoder cycles them)
//   width set   WIDTH
//   anything else (a position, a reset): none, a turn and a push do nothing
//
// A turn moves a value by steps: a shot's length and speed as the deck's length keys and swipes
// step them (halved or doubled, within the sets a shot may have); a width in whole degrees within
// the format's limits. SHIFT turns finely: a width by a degree; a length and a speed have no finer
// step, as nothing between the set's values is a valid shot, so SHIFT turns them as without.
namespace valuefocus
{
	enum class Value { none, length, speed, width };

	// The kinds the editor selects and EVENT stops at: shots, positions, widths and their resets;
	// not an event of a kind this app does not know.
	bool isEditorKind (a3t::EventType);

	// The values a turn can change on an event of `type`, in the order a push cycles them.
	const std::vector<Value>& valuesOf (a3t::EventType);
	// As the readouts name it: "LENGTH", "SPEED", "WIDTH"; empty for none.
	const char* nameOf (Value);

	constexpr double widthStepDegrees = 5.0;
	constexpr double widthFineStepDegrees = 1.0;

	// A value `steps` steps on, clamped at its limits.
	double turnedLength (double bars, int steps);
	a3t::NoteValue turnedSpeed (a3t::NoteValue speed, int steps);   // up: faster (half the value)
	double turnedWidth (double degrees, int steps, bool fine);

	// The selected event, as the focus tells one from another: its kind and slot.
	struct Key
	{
		a3t::EventType type = a3t::EventType::shot;
		int stem = 0;
		double beat = 0.0;
		bool operator== (const Key&) const;
		bool operator!= (const Key& o) const { return ! (*this == o); }
	};

	// Which value of the selected event the encoder turns. Another event selected starts at its
	// first value; the same one keeps what the pushes chose.
	class ValueFocus
	{
	public:
		// The selection now (none: nothing selected). Another event than before: its first value.
		void follow (const std::optional<Key>& selected);
		// The event moved (a nudge): the focus stays with it.
		void moved (const Key& from, const Key& to);
		// A push: the next value of the selected event's kind; false when it has none.
		bool next (const std::optional<Key>& selected);
		Value focused (const std::optional<Key>& selected) const;

	private:
		std::optional<Key> key;
		int index = 0;
	};

	// One gesture of an encoder: turns without a pause between them. Its mark is the undo step the
	// turns join (TrackEvents::joinGesture); a pause starts a new gesture with a new step.
	class EditGesture
	{
	public:
		// How long the hand may rest between two detents of one gesture.
		static constexpr double pauseSeconds = 0.5;

		// The mark for a turn at `nowSeconds`: the gesture's, or a fresh one (0) after a pause or
		// on another track (`track`, the deck's load generation).
		long long& markAt (double nowSeconds, int track);
		// The next turn starts a new gesture, pause or not.
		void end();

	private:
		long long mark = 0;
		double lastAt = 0.0;
		int lastTrack = -1;
		bool started = false;
	};
}
