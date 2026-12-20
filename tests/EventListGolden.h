// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "StemEvents.h"

#include <array>
#include <cstdint>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

// Golden: a fixed-seed sequence of operations on an event list, each step's
// result and the lists before and after, against tests/golden/event-list-ops.txt.
// It was written by the first run on main (34eb140) on the deck's EventList; the
// shared document (plan 11, stage 3) must give the same file. Shared by both
// tests, so the sequence is drawn exactly once in the code.
//
// `List` answers as stemevents::EventList does: add (an EventList::Add), remove,
// nudge, setActive, setShot, and events() (stemevents::Event values).
namespace eventlistgolden
{
using stemevents::Event;
using stemevents::EventList;
using stemevents::Origin;
using stemevents::Shot;

// std::mt19937_64's sequence is fixed by the standard; its distributions are
// not, so the draws are plain modulo of the raw numbers.
class Draw
{
public:
	explicit Draw (std::uint64_t seed) : engine (seed) {}
	std::uint64_t raw() { return engine(); }
	int below (int n) { return (int) (engine() % (std::uint64_t) n); }
	template <typename T, std::size_t N> T of (const std::array<T, N>& from) { return from[(size_t) below ((int) N)]; }

private:
	std::mt19937_64 engine;
};

constexpr std::array<motionlite::Shape, 4> drawnShapes { motionlite::Shape::orbit, motionlite::Shape::ping,
														 motionlite::Shape::rise, motionlite::Shape::scat };
constexpr std::array<double, 7> drawnLengths { 0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 3.0 };   // 3: invalid
constexpr std::array<a3t::NoteValue, 6> drawnSpeeds { a3t::NoteValue::sixteenth, a3t::NoteValue::eighth,
													 a3t::NoteValue::quarter, a3t::NoteValue::oneBar,
													 a3t::NoteValue::fourBars, a3t::NoteValue::eighthTriplet };
constexpr std::array<double, 6> drawnNudges { -4.0, -1.0, 1.0, 4.0, 0.0, 0.5 };

// Near the 512 limit, so "full" and "occupied" both come up.
constexpr int prefillAdds = 700;
constexpr int operations = 300;
constexpr std::uint64_t goldenSeed = 0xa3d3c7e11ULL;

inline std::string number (double value)
{
	std::ostringstream out;
	out.precision (17);
	out << value;
	return out.str();
}

inline double drawBeat (Draw& draw)
{
	const double whole = (double) (draw.below (272) - 8);   // before the one, and well past it
	switch (draw.below (16))
	{
		case 0: return whole + 0.5;
		case 1: return whole + 0.25;
		case 2: return whole + 0.5e-6;   // inside another event's slot tolerance
		default: return whole;
	}
}

inline Event drawEvent (Draw& draw)
{
	Event e;
	e.stem = draw.below (4);
	e.beat = drawBeat (draw);
	e.shape = draw.of (drawnShapes);
	e.lengthBars = draw.of (drawnLengths);
	e.reversed = draw.below (2) == 1;
	e.speed = draw.of (drawnSpeeds);
	e.seed = draw.raw();
	e.active = draw.below (5) != 0;
	e.origin = draw.below (3) == 0 ? Origin::prepared : Origin::hand;
	return e;
}

inline Shot drawShot (Draw& draw)
{
	Shot s;
	s.shape = draw.of (drawnShapes);
	s.lengthBars = draw.of (drawnLengths);
	s.reversed = draw.below (2) == 1;
	s.speed = draw.of (drawnSpeeds);
	return s;
}

// Mostly a valid index; one in ten is -1 or one past the end.
inline int drawIndex (Draw& draw, int size)
{
	if (draw.below (10) == 0 || size == 0)
		return draw.below (2) == 0 ? -1 : size;
	return draw.below (size);
}

inline std::string describe (const Event& e)
{
	return "s=" + std::to_string (e.stem) + " b=" + number (e.beat) + " shape=" + std::to_string ((int) e.shape)
		+ " len=" + number (e.lengthBars) + " rev=" + std::to_string ((int) e.reversed) + " spd=" + a3t::noteValueToken (e.speed)
		+ " seed=" + std::to_string (e.seed) + " act=" + std::to_string ((int) e.active)
		+ " org=" + (e.origin == Origin::hand ? "hand" : "prepared");
}

inline std::string describe (const Shot& s)
{
	return "shape=" + std::to_string ((int) s.shape) + " len=" + number (s.lengthBars) + " rev=" + std::to_string ((int) s.reversed)
		+ " spd=" + a3t::noteValueToken (s.speed);
}

inline const char* addResult (EventList::Add result)
{
	switch (result)
	{
		case EventList::Add::added:    return "added";
		case EventList::Add::occupied: return "occupied";
		case EventList::Add::full:     return "full";
	}
	return "?";
}

template <typename List>
void writeList (std::ostringstream& out, const char* name, const List& list)
{
	const std::vector<Event> events = list.events();
	out << name << " " << events.size() << "\n";
	for (const auto& e : events)
		out << "  " << describe (e) << "\n";
}

template <typename List>
std::string step (Draw& draw, List& list)
{
	const auto kind = draw.below (20);
	if (kind < 7)
	{
		const auto e = drawEvent (draw);
		return "add " + describe (e) + " -> " + addResult (list.add (e));
	}
	const auto index = drawIndex (draw, (int) list.events().size());
	const auto tf = [] (bool ok) { return ok ? std::string ("true") : std::string ("false"); };
	if (kind < 11)
	{
		const auto beats = draw.of (drawnNudges);
		return "nudge i=" + std::to_string (index) + " by=" + number (beats) + " -> " + tf (list.nudge (index, beats));
	}
	if (kind < 14)
	{
		const auto active = draw.below (2) == 1;
		return "setActive i=" + std::to_string (index) + " to=" + tf (active) + " -> " + tf (list.setActive (index, active));
	}
	if (kind < 17)
	{
		const auto shot = drawShot (draw);
		return "setShot i=" + std::to_string (index) + " " + describe (shot) + " -> " + tf (list.setShot (index, shot));
	}
	return "remove i=" + std::to_string (index) + " -> " + tf (list.remove (index));
}

template <typename List>
std::string runGoldenSequence (List& list)
{
	Draw draw (goldenSeed);
	for (int i = 0; i < prefillAdds; ++i)
		list.add (drawEvent (draw));

	std::ostringstream out;
	out << "# EventList golden: seed " << goldenSeed << ", " << prefillAdds << " prefill adds, " << operations << " operations\n";
	writeList (out, "in", list);
	for (int i = 0; i < operations; ++i)
	{
		const auto line = step (draw, list);
		out << i << " " << line << " n=" << list.events().size() << "\n";
	}
	writeList (out, "out", list);
	return out.str();
}

inline std::vector<std::string> linesOf (const std::string& text)
{
	std::vector<std::string> lines;
	std::istringstream in (text);
	for (std::string line; std::getline (in, line);)
		lines.push_back (line);
	return lines;
}

inline std::string goldenPath (const std::string& testsDir)
{
	return testsDir + "/golden/event-list-ops.txt";
}

// The stored file's lines; empty when there is none.
inline std::vector<std::string> storedLines (const std::string& path)
{
	std::ifstream in (path, std::ios::binary);
	if (! in.good())
		return {};
	std::ostringstream stored;
	stored << in.rdbuf();
	return linesOf (stored.str());
}
}
