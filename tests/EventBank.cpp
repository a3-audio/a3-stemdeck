// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "EventBank.h"

#include <atomic>
#include <memory>
#include <thread>

using stemevents::Event;
using stemevents::maxEvents;

namespace
{
	std::vector<Event> eventsAtStem (int stem, int count)
	{
		std::vector<Event> list;
		for (int i = 0; i < count; ++i)
		{
			Event e;
			e.stem = stem;
			e.beat = (double) i;
			list.push_back (e);
		}
		return list;
	}

	// The stress test's lists are a function of their generation, so the reader
	// can tell a whole list from a torn one without being told what was sent.
	int stressCount (std::uint32_t generation)
	{
		return 1 + (int) (generation % (std::uint32_t) maxEvents);
	}

	std::uint64_t stressSeed (std::uint32_t generation, int index)
	{
		return (std::uint64_t) generation * 2654435761u + (std::uint64_t) index;
	}

	std::vector<Event> stressList (std::uint32_t generation)
	{
		std::vector<Event> list;
		for (int i = 0; i < stressCount (generation); ++i)
		{
			Event e;
			e.stem = (int) generation;
			e.beat = (double) i;
			e.seed = stressSeed (generation, i);
			list.push_back (e);
		}
		return list;
	}

	std::uint64_t checksum (const EventBank::View& view)
	{
		std::uint64_t sum = 0;
		for (int i = 0; i < view.count; ++i)
			sum += view.events[i].seed ^ ((std::uint64_t) view.events[i].stem << 32) ^ (std::uint64_t) view.events[i].beat;
		return sum;
	}

	std::uint64_t expectedChecksum (std::uint32_t generation)
	{
		std::uint64_t sum = 0;
		for (int i = 0; i < stressCount (generation); ++i)
			sum += stressSeed (generation, i) ^ ((std::uint64_t) generation << 32) ^ (std::uint64_t) i;
		return sum;
	}
}

TEST (EventBank, AcquireBeforePublishIsEmpty)
{
	auto bank = std::make_unique<EventBank>();
	const auto view = bank->acquire();
	EXPECT_EQ (view.count, 0);
	EXPECT_EQ (view.generation, 0u);
}

TEST (EventBank, AcquireSeesTheLastPublish)
{
	auto bank = std::make_unique<EventBank>();
	bank->publish (eventsAtStem (1, 3));
	bank->publish (eventsAtStem (2, 5));
	const auto view = bank->acquire();
	ASSERT_EQ (view.count, 5);
	for (int i = 0; i < view.count; ++i)
	{
		EXPECT_EQ (view.events[i].stem, 2);
		EXPECT_EQ (view.events[i].beat, (double) i);
	}
}

TEST (EventBank, AcquireWithoutNewPublishKeepsTheList)
{
	auto bank = std::make_unique<EventBank>();
	bank->publish (eventsAtStem (3, 4));
	const auto first = bank->acquire();
	const auto second = bank->acquire();
	EXPECT_EQ (second.events, first.events);
	EXPECT_EQ (second.count, 4);
	EXPECT_EQ (second.generation, first.generation);
}

TEST (EventBank, GenerationRisesOnPublish)
{
	auto bank = std::make_unique<EventBank>();
	bank->publish (eventsAtStem (0, 1));
	const auto first = bank->acquire().generation;
	bank->publish (eventsAtStem (0, 1));
	const auto second = bank->acquire().generation;
	EXPECT_GT (first, 0u);
	EXPECT_GT (second, first);
}

TEST (EventBank, PublishKeepsAtMostMaxEvents)
{
	auto bank = std::make_unique<EventBank>();
	auto list = eventsAtStem (1, maxEvents + 10);
	bank->publish (list);
	const auto view = bank->acquire();
	ASSERT_EQ (view.count, maxEvents);
	EXPECT_EQ (view.events[0].beat, 0.0);
	EXPECT_EQ (view.events[maxEvents - 1].beat, (double) (maxEvents - 1));
}

TEST (EventBank, ViewStaysStableWhilePublishing)
{
	auto bank = std::make_unique<EventBank>();
	bank->publish (eventsAtStem (1, 6));
	const auto view = bank->acquire();
	bank->publish (eventsAtStem (2, 7));
	bank->publish (eventsAtStem (3, 8));
	ASSERT_EQ (view.count, 6);
	for (int i = 0; i < view.count; ++i)
	{
		EXPECT_EQ (view.events[i].stem, 1);
		EXPECT_EQ (view.events[i].beat, (double) i);
	}
	const auto next = bank->acquire();
	ASSERT_EQ (next.count, 8);
	EXPECT_EQ (next.events[0].stem, 3);
}

TEST (EventBank, ReaderNeverSeesATornListUnderAWriter)
{
	constexpr std::uint32_t listCount = 20000;
	auto bank = std::make_unique<EventBank>();
	std::atomic<bool> writerDone { false };

	std::thread writer ([&]
	{
		for (std::uint32_t generation = 1; generation <= listCount; ++generation)
			bank->publish (stressList (generation));
		writerDone.store (true, std::memory_order_release);
	});

	int tornLists = 0;
	int backwardSteps = 0;
	int viewsChecked = 0;
	std::uint32_t lastGeneration = 0;
	auto checkView = [&] (const EventBank::View& view)
	{
		if (view.generation < lastGeneration)
			++backwardSteps;
		lastGeneration = view.generation;
		if (view.generation == 0)
			return;
		++viewsChecked;
		// Read twice: a producer writing into the held slot would change it in between.
		const bool whole = view.count == stressCount (view.generation)
			&& checksum (view) == expectedChecksum (view.generation);
		std::this_thread::yield();
		const bool stillWhole = checksum (view) == expectedChecksum (view.generation);
		if (! whole || ! stillWhole)
			++tornLists;
	};

	while (! writerDone.load (std::memory_order_acquire))
		checkView (bank->acquire());
	writer.join();
	checkView (bank->acquire());

	EXPECT_EQ (tornLists, 0);
	EXPECT_EQ (backwardSteps, 0);
	EXPECT_EQ (lastGeneration, listCount);
	EXPECT_GT (viewsChecked, 0);
}

//==============================================================================
// A whole table (events and their path points) swaps as one value.
namespace
{
	// Full: every event slot and every pool point, values a function of the index.
	template <typename Table, typename Event, typename Point, typename Fill>
	std::unique_ptr<Table> fullTable (Fill fill)
	{
		auto table = std::make_unique<Table>();
		const int perEvent = a3tadapter::maxPathPointsPerTable / maxEvents;
		std::vector<Point> points ((size_t) perEvent);
		for (int i = 0; i < maxEvents; ++i)
		{
			Event e;
			fill (e, points, i);
			EXPECT_TRUE (table->add (e, points.data(), perEvent));
		}
		return table;
	}

	std::unique_ptr<a3tadapter::PositionTable> fullPositionTable()
	{
		return fullTable<a3tadapter::PositionTable, a3tadapter::PositionEvent, a3tadapter::PathPoint> (
			[] (a3tadapter::PositionEvent& e, std::vector<a3tadapter::PathPoint>& points, int i)
		{
			e.stem = i % 4;
			e.beat = (double) i;
			e.azimuth = (float) (i % 180);
			for (size_t k = 0; k < points.size(); ++k)
				points[k] = { 0.25 * (double) (k + 1), (float) i, (float) k };
		});
	}

	std::unique_ptr<a3tadapter::WidthTable> fullWidthTable()
	{
		return fullTable<a3tadapter::WidthTable, a3tadapter::WidthEvent, a3tadapter::WidthPoint> (
			[] (a3tadapter::WidthEvent& e, std::vector<a3tadapter::WidthPoint>& points, int i)
		{
			e.stem = i % 4;
			e.beat = (double) i;
			e.width = (float) (i % 360);
			for (size_t k = 0; k < points.size(); ++k)
				points[k] = { 0.25 * (double) (k + 1), (float) (k % 360) };
		});
	}
}

TEST (TripleTable, AcquireBeforePublishIsEmpty)
{
	auto bank = std::make_unique<PositionBank>();
	EXPECT_TRUE (bank->acquire().empty());
	EXPECT_EQ (bank->acquire().poolCount, 0);
}

// An .a3mkv's setpos / resetpos with their paths: the whole table, events and pool, arrives.
TEST (TripleTable, PositionsTravelWithTheirPaths)
{
	auto bank = std::make_unique<PositionBank>();
	const auto table = fullPositionTable();
	ASSERT_EQ (table->poolCount, a3tadapter::maxPathPointsPerTable);
	bank->publish (*table);
	const auto& seen = bank->acquire();
	ASSERT_EQ (seen.size(), maxEvents);
	ASSERT_EQ (seen.poolCount, a3tadapter::maxPathPointsPerTable);
	EXPECT_EQ (seen[1].stem, 1);
	EXPECT_FLOAT_EQ (seen[100].azimuth, 100.0f);
	const auto& last = seen[maxEvents - 1];
	EXPECT_FLOAT_EQ (seen.pool[(size_t) (last.pathStart + last.pathCount - 1)].azimuth, (float) (maxEvents - 1));

	auto empty = std::make_unique<a3tadapter::PositionTable>();
	bank->publish (*empty);
	EXPECT_TRUE (bank->acquire().empty()) << "a new track empties it";
}

TEST (TripleTable, WidthsTravelWithTheirPaths)
{
	auto bank = std::make_unique<WidthBank>();
	const auto table = fullWidthTable();
	bank->publish (*table);
	const auto& seen = bank->acquire();
	ASSERT_EQ (seen.size(), maxEvents);
	ASSERT_EQ (seen.poolCount, a3tadapter::maxPathPointsPerTable);
	EXPECT_FLOAT_EQ (seen[300].width, 300.0f);
	EXPECT_EQ (seen[300].pathCount, a3tadapter::maxPathPointsPerTable / maxEvents);
}

TEST (TripleTable, TableStaysStableWhilePublishing)
{
	auto bank = std::make_unique<WidthBank>();
	auto table = std::make_unique<a3tadapter::WidthTable>();
	a3tadapter::WidthEvent e;
	e.width = 10.0f;
	table->add (e, nullptr, 0);
	bank->publish (*table);
	const auto& held = bank->acquire();
	table->clear();
	e.width = 20.0f;
	table->add (e, nullptr, 0);
	table->add (e, nullptr, 0);
	bank->publish (*table);
	bank->publish (*table);
	ASSERT_EQ (held.size(), 1);
	EXPECT_FLOAT_EQ (held[0].width, 10.0f);
	const auto& next = bank->acquire();
	ASSERT_EQ (next.size(), 2);
	EXPECT_FLOAT_EQ (next[0].width, 20.0f);
}

TEST (TripleTable, AcquireWithoutNewPublishKeepsTheTable)
{
	auto bank = std::make_unique<WidthBank>();
	bank->publish (*fullWidthTable());
	const auto* first = &bank->acquire();
	EXPECT_EQ (&bank->acquire(), first);
}

// The table is a function of its count, so a torn one shows: count events, each
// stem == count, one path point each whose width == count.
TEST (TripleTable, ReaderNeverSeesATornTableUnderAWriter)
{
	constexpr int tableCount = 3000;
	auto bank = std::make_unique<WidthBank>();
	std::atomic<bool> writerDone { false };

	std::thread writer ([&]
	{
		auto table = std::make_unique<a3tadapter::WidthTable>();
		for (int n = 1; n <= tableCount; ++n)
		{
			table->clear();
			const int count = 1 + n % maxEvents;
			for (int i = 0; i < count; ++i)
			{
				a3tadapter::WidthEvent e;
				e.stem = n;
				const a3tadapter::WidthPoint point { 1.0, (float) n };
				table->add (e, &point, 1);
			}
			bank->publish (*table);
		}
		writerDone.store (true, std::memory_order_release);
	});

	int torn = 0, checked = 0, backward = 0, lastN = 0;
	auto check = [&] (const a3tadapter::WidthTable& t)
	{
		if (t.empty())
			return;
		const int n = t[0].stem;
		backward += n < lastN ? 1 : 0;
		lastN = n;
		++checked;
		bool whole = t.size() == 1 + n % maxEvents && t.poolCount == t.size();
		for (int i = 0; i < t.size(); ++i)
			whole = whole && t[i].stem == n && t.pool[(size_t) i].width == (float) n;
		torn += whole ? 0 : 1;
	};
	while (! writerDone.load (std::memory_order_acquire))
		check (bank->acquire());
	writer.join();
	check (bank->acquire());

	EXPECT_EQ (torn, 0);
	EXPECT_EQ (backward, 0);
	EXPECT_EQ (lastN, tableCount);
	EXPECT_GT (checked, 0);
}
