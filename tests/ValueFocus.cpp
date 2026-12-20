// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "ValueFocus.h"

#include <MotionLite.h>

using a3t::EventType;
using valuefocus::EditGesture;
using valuefocus::Key;
using valuefocus::Value;
using valuefocus::ValueFocus;

namespace
{
	Key key (EventType type, int stem, double beat)
	{
		Key k;
		k.type = type;
		k.stem = stem;
		k.beat = beat;
		return k;
	}
}

TEST (ValueFocus, PushCyclesOnlyTheValuesOfThisKind)
{
	EXPECT_EQ (valuefocus::valuesOf (EventType::shot), (std::vector<Value> { Value::length, Value::speed }));
	EXPECT_EQ (valuefocus::valuesOf (EventType::setwidth), (std::vector<Value> { Value::width }));

	ValueFocus focus;
	const auto shot = key (EventType::shot, 0, 4.0);
	focus.follow (shot);
	EXPECT_EQ (focus.focused (shot), Value::length) << "a shot starts at its length";
	EXPECT_TRUE (focus.next (shot));
	EXPECT_EQ (focus.focused (shot), Value::speed);
	EXPECT_TRUE (focus.next (shot));
	EXPECT_EQ (focus.focused (shot), Value::length) << "and around: two values, no width";

	const auto width = key (EventType::setwidth, 0, 8.0);
	focus.follow (width);
	EXPECT_EQ (focus.focused (width), Value::width);
	EXPECT_TRUE (focus.next (width));
	EXPECT_EQ (focus.focused (width), Value::width) << "a width set has the one";

	EXPECT_STREQ (valuefocus::nameOf (Value::length), "LENGTH");
	EXPECT_STREQ (valuefocus::nameOf (Value::speed), "SPEED");
	EXPECT_STREQ (valuefocus::nameOf (Value::width), "WIDTH");
}

TEST (ValueFocus, PosEventHasNoEncoderValue)
{
	for (const auto type : { EventType::setpos, EventType::resetpos, EventType::resetwidth, EventType::unknown })
	{
		EXPECT_TRUE (valuefocus::valuesOf (type).empty()) << (int) type;
		ValueFocus focus;
		const auto pos = key (type, 1, 4.0);
		focus.follow (pos);
		EXPECT_EQ (focus.focused (pos), Value::none);
		EXPECT_FALSE (focus.next (pos)) << "a push does nothing";
		EXPECT_EQ (focus.focused (pos), Value::none);
	}
	ValueFocus focus;
	EXPECT_EQ (focus.focused (std::nullopt), Value::none) << "nothing selected";
	EXPECT_FALSE (focus.next (std::nullopt));
}

// One detent is one step: the length and the speed as the deck's length keys and swipes step them,
// a width by widthStepDegrees.
TEST (ValueFocus, TurnChangesTheFocusedValueByOneStep)
{
	EXPECT_DOUBLE_EQ (valuefocus::turnedLength (2.0, 1), motionlite::longerLength (2.0));
	EXPECT_DOUBLE_EQ (valuefocus::turnedLength (2.0, -1), motionlite::shorterLength (2.0));
	EXPECT_DOUBLE_EQ (valuefocus::turnedLength (0.25, 3), 2.0);
	EXPECT_EQ (valuefocus::turnedSpeed (a3t::NoteValue::quarter, 1), a3t::NoteValue::eighth) << "up: faster";
	EXPECT_EQ (valuefocus::turnedSpeed (a3t::NoteValue::quarter, -1), a3t::NoteValue::half);
	EXPECT_EQ (valuefocus::turnedSpeed (a3t::NoteValue::eighthTriplet, 1), a3t::NoteValue::sixteenthTriplet) << "the feel kept";
	EXPECT_DOUBLE_EQ (valuefocus::turnedWidth (90.0, 1, false), 90.0 + valuefocus::widthStepDegrees);
	EXPECT_DOUBLE_EQ (valuefocus::turnedWidth (90.0, -2, false), 90.0 - 2 * valuefocus::widthStepDegrees);
	EXPECT_DOUBLE_EQ (valuefocus::turnedLength (2.0, 0), 2.0);
}

TEST (ValueFocus, ShiftTurnIsFine)
{
	EXPECT_DOUBLE_EQ (valuefocus::turnedWidth (90.0, 1, true), 91.0);
	EXPECT_DOUBLE_EQ (valuefocus::turnedWidth (90.0, -3, true), 87.0);
	EXPECT_LT (valuefocus::widthFineStepDegrees, valuefocus::widthStepDegrees);
	// Whole degrees: a width recorded between two is turned from the nearest.
	EXPECT_DOUBLE_EQ (valuefocus::turnedWidth (87.4, 1, true), 88.0);
	EXPECT_DOUBLE_EQ (valuefocus::turnedWidth (87.6, -1, true), 87.0);
}

TEST (ValueFocus, TurnClampsAtTheFormatLimits)
{
	EXPECT_DOUBLE_EQ (valuefocus::turnedLength (8.0, 1), 8.0);
	EXPECT_DOUBLE_EQ (valuefocus::turnedLength (0.5, -5), 0.25);
	EXPECT_EQ (valuefocus::turnedSpeed (a3t::NoteValue::sixteenth, 2), a3t::NoteValue::thirtySecond);
	EXPECT_EQ (valuefocus::turnedSpeed (a3t::NoteValue::twoBars, -4), a3t::NoteValue::eightBars);
	EXPECT_DOUBLE_EQ (valuefocus::turnedWidth (358.0, 1, false), a3t::maxWidthDegrees);
	EXPECT_DOUBLE_EQ (valuefocus::turnedWidth (2.0, -1, false), a3t::minWidthDegrees);
	EXPECT_DOUBLE_EQ (valuefocus::turnedWidth (a3t::maxWidthDegrees, 1, true), a3t::maxWidthDegrees);
}

TEST (ValueFocus, FocusResetsWhenTheSelectedEventChanges)
{
	ValueFocus focus;
	const auto first = key (EventType::shot, 0, 4.0), second = key (EventType::shot, 0, 8.0);
	focus.follow (first);
	ASSERT_TRUE (focus.next (first));
	ASSERT_EQ (focus.focused (first), Value::speed);

	focus.follow (second);
	EXPECT_EQ (focus.focused (second), Value::length) << "another event starts at its first value";
	focus.follow (first);
	EXPECT_EQ (focus.focused (first), Value::length) << "and so does the first one, selected again";

	ASSERT_TRUE (focus.next (first));
	focus.follow (std::nullopt);
	focus.follow (first);
	EXPECT_EQ (focus.focused (first), Value::length) << "nothing selected in between is a change too";

	// A push on an event the focus has not seen yet starts from that event's first value.
	ValueFocus fresh;
	fresh.follow (first);
	EXPECT_TRUE (fresh.next (second));
	EXPECT_EQ (fresh.focused (second), Value::speed);

	// A nudge moves the event, not the selection: the focus stays.
	focus.follow (first);
	ASSERT_TRUE (focus.next (first));
	const auto nudged = key (EventType::shot, 0, 5.0);
	focus.moved (first, nudged);
	focus.follow (nudged);
	EXPECT_EQ (focus.focused (nudged), Value::speed);
}

// Turns without a pause are one gesture (one mark, one undo step); a pause, or another track, starts
// a new one. The clock is the caller's.
TEST (ValueFocus, APauseStartsANewGesture)
{
	EditGesture gesture;
	auto& first = gesture.markAt (10.0, 1);
	EXPECT_EQ (first, 0) << "a new gesture: a new step";
	first = 42;
	EXPECT_EQ (gesture.markAt (10.1, 1), 42);
	EXPECT_EQ (gesture.markAt (10.1 + EditGesture::pauseSeconds * 0.9, 1), 42) << "the pause runs from the last turn";
	EXPECT_EQ (gesture.markAt (10.1 + EditGesture::pauseSeconds * 2.0, 1), 0) << "a pause";

	gesture.markAt (20.0, 1) = 7;
	EXPECT_EQ (gesture.markAt (20.1, 2), 0) << "another track";

	gesture.markAt (30.0, 1) = 9;
	gesture.end();
	EXPECT_EQ (gesture.markAt (30.1, 1), 0) << "ended by the caller (a push of the encoder)";
}

TEST (ValueFocus, EventStepsOverEveryKindTheEditorKnows)
{
	for (const auto type : { EventType::shot, EventType::setpos, EventType::resetpos, EventType::setwidth, EventType::resetwidth })
		EXPECT_TRUE (valuefocus::isEditorKind (type)) << (int) type;
	EXPECT_FALSE (valuefocus::isEditorKind (EventType::unknown));
}
