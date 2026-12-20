// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "A3tAdapter.h"
#include "EventDocument.h"
#include "EventListGolden.h"
#include "EventRecorder.h"
#include "ShotRecorder.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

// Plan 11, stage 3: the shared EventDocument under the deck's rules replays the
// deck's golden operation sequence (Stage 1) and must write the same file, line
// for line. Never writes the golden file: the deck's EventList owns it.
namespace
{
using stemevents::EventList;

// The document behind the deck list's calls: what the deck's code will call
// once it holds a document (stage 6).
class DocumentAsList
{
public:
	EventList::Add add (const stemevents::Event& e)
	{
		switch (doc.add (a3tadapter::toA3tShot (e)).result)
		{
			case EventDocument::Add::added:    return EventList::Add::added;
			case EventDocument::Add::occupied: return EventList::Add::occupied;
			case EventDocument::Add::full:     return EventList::Add::full;
			case EventDocument::Add::invalid:  break;
		}
		throw std::logic_error ("the deck's rules never refuse an event on its values");
	}

	bool remove (int index) { return doc.eraseEvent (index).ok(); }
	bool nudge (int index, double beats) { return doc.nudge (index, beats).ok(); }
	bool setActive (int index, bool active) { return doc.setActive (index, active).ok(); }
	bool setShot (int index, const stemevents::Shot& shot) { return doc.setShot (index, shot).ok(); }

	std::vector<stemevents::Event> events() const
	{
		std::vector<stemevents::Event> shots;
		for (const auto& e : doc.events())
			shots.push_back (a3tadapter::shotAsIs (e));
		return shots;
	}

	EventDocument doc { {} };
};
}

TEST (DeckGoldenOnDocument, TheDocumentWritesTheDecksGoldenFile)
{
	const auto expected = eventlistgolden::storedLines (eventlistgolden::goldenPath (STEMDECK_TESTS_DIR));
	ASSERT_FALSE (expected.empty()) << "no golden file";

	DocumentAsList list;
	const auto actual = eventlistgolden::linesOf (eventlistgolden::runGoldenSequence (list));
	for (size_t i = 0; i < std::min (expected.size(), actual.size()); ++i)
		ASSERT_EQ (actual[i], expected[i]) << "first difference at line " << i + 1;
	EXPECT_EQ (actual.size(), expected.size());
	for (const auto& e : list.doc.events())
		EXPECT_EQ (e.type, a3t::EventType::shot);
}

// The shared recorder gives what the deck's own gives, press for press.
TEST (DeckGoldenOnDocument, TheSharedRecorderAnswersAsTheDecks)
{
	const std::array<double, 12> beats { -9.5, -2.5, -0.4, 0.0, 2.5, 7.999999999, 8.0, 8.0 + 1e-9, 9.3, 9.6, 123.456,
										 stemevents::noBeat };
	const std::array<double, 4> lengths { 0.25, 2.0, 3.0, 8.0 };
	const std::array<std::optional<a3t::NoteValue>, 3> speeds { a3t::NoteValue::eighthTriplet, a3t::NoteValue::oneBar,
																 std::nullopt };
	int compared = 0;
	for (const auto beat : beats)
		for (const auto length : lengths)
			for (const auto speed : speeds)
				for (const bool shift : { false, true })
					for (const bool quantize : { false, true })
					{
						const auto shape = motionlite::Shape::rise;
						const std::uint64_t seed = 0xabcdefULL + (std::uint64_t) compared;
						const auto deckLive = stemevents::eventForPress (2, shape, shift, beat, length, shift, seed, quantize, speed);
						const auto sharedLive = shotrecorder::eventForPress (2, shape, shift, beat, length, shift, seed, quantize, speed);
						const auto deckPaused = stemevents::eventAtPlayhead (2, shape, beat, length, shift, seed, quantize, speed);
						const auto sharedPaused = shotrecorder::eventAtPlayhead (2, shape, beat, length, shift, seed, quantize, speed);
						for (const auto& [deck, shared] : { std::pair { deckLive, sharedLive }, std::pair { deckPaused, sharedPaused } })
						{
							ASSERT_EQ (deck.has_value(), shared.has_value());
							if (deck)
								EXPECT_EQ (eventlistgolden::describe (*deck), eventlistgolden::describe (*shared));
						}
						++compared;
					}
	EXPECT_EQ (compared, 12 * 4 * 3 * 2 * 2);
}
