// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ValueFocus.h"

#include <EventDocument.h>
#include <MotionLite.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace valuefocus
{
	bool isEditorKind (a3t::EventType type)
	{
		return type != a3t::EventType::unknown;
	}

	const std::vector<Value>& valuesOf (a3t::EventType type)
	{
		static const std::vector<Value> shot { Value::length, Value::speed };
		static const std::vector<Value> width { Value::width };
		static const std::vector<Value> none;
		switch (type)
		{
			case a3t::EventType::shot:     return shot;
			case a3t::EventType::setwidth: return width;
			case a3t::EventType::setpos:
			case a3t::EventType::resetpos:
			case a3t::EventType::resetwidth:
			case a3t::EventType::unknown:  return none;
		}
		return none;
	}

	const char* nameOf (Value value)
	{
		switch (value)
		{
			case Value::length: return "LENGTH";
			case Value::speed:  return "SPEED";
			case Value::width:  return "WIDTH";
			case Value::none:   return "";
		}
		return "";
	}

	namespace
	{
		// A step at a time, so a burst stops at the limit instead of overshooting.
		template <typename Step>
		double stepped (double value, int steps, Step up, Step down)
		{
			for (auto left = std::abs (steps); left > 0; --left)
				value = steps > 0 ? up (value) : down (value);
			return value;
		}
	}

	double turnedLength (double bars, int steps)
	{
		return stepped (motionlite::validLength (bars), steps, motionlite::longerLength, motionlite::shorterLength);
	}

	double turnedSpeed (double speed, int steps)
	{
		return stepped (motionlite::validSpeed (speed), steps, motionlite::fasterSpeed, motionlite::slowerSpeed);
	}

	double turnedWidth (double degrees, int steps, bool fine)
	{
		const auto step = fine ? widthFineStepDegrees : widthStepDegrees;
		return std::clamp (std::round (degrees) + steps * step, a3t::minWidthDegrees, a3t::maxWidthDegrees);
	}

	bool Key::operator== (const Key& o) const
	{
		return type == o.type && stem == o.stem && std::abs (beat - o.beat) <= EventDocument::slotTolerance;
	}

	void ValueFocus::follow (const std::optional<Key>& selected)
	{
		if (selected == key)
			return;
		key = selected;
		index = 0;
	}

	void ValueFocus::moved (const Key& from, const Key& to)
	{
		if (key == from)
			key = to;
	}

	bool ValueFocus::next (const std::optional<Key>& selected)
	{
		follow (selected);
		if (! key)
			return false;
		const auto count = (int) valuesOf (key->type).size();
		if (count == 0)
			return false;
		index = (index + 1) % count;
		return true;
	}

	// Another event than the one followed reads as followed already: its first value.
	Value ValueFocus::focused (const std::optional<Key>& selected) const
	{
		if (! selected)
			return Value::none;
		const auto& values = valuesOf (selected->type);
		if (values.empty())
			return Value::none;
		return selected == key ? values[(size_t) index] : values.front();
	}

	long long& EditGesture::markAt (double nowSeconds, int track)
	{
		if (! started || track != lastTrack || nowSeconds - lastAt > pauseSeconds)
			mark = 0;
		started = true;
		lastAt = nowSeconds;
		lastTrack = track;
		return mark;
	}

	void EditGesture::end()
	{
		started = false;
		mark = 0;
	}
}
