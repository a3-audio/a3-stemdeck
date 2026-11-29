// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "PositionEvents.h"
#include "StemEvents.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

// The swap at the heart of every bank: a triple buffer of whole values. One
// slot the producer writes, one the consumer reads, one in the middle that the
// two swap with. No locks, no allocation after construction. Exactly one
// producer thread and one consumer thread.
template <typename T>
class TripleBuffer
{
public:
	// Producer. The slot to fill; the consumer never reads it until commit().
	T& writeSlot() { return slots[(size_t) producerSlot]; }

	// Producer. Hands the filled slot over and takes a free one back.
	void commit()
	{
		// release: the consumer that takes this slot sees the writes into it.
		// acquire: the slot handed back may be one the consumer just let go of;
		// its reads of it must be finished before the next fill writes into it.
		const auto previous = middle.exchange ((std::uint8_t) (producerSlot | freshFlag), std::memory_order_acq_rel);
		producerSlot = previous & indexMask;
	}

	// Consumer. The newest committed value; it stays unchanged until the next acquire().
	const T& acquire()
	{
		// relaxed is enough here: it only decides whether to swap, and the swap itself acquires.
		if ((middle.load (std::memory_order_relaxed) & freshFlag) == 0)
			return slots[(size_t) consumerSlot];

		// acquire: see the producer's writes into the slot taken. release: the reads of
		// the slot given back happen before the producer writes into it again.
		const auto previous = middle.exchange ((std::uint8_t) consumerSlot, std::memory_order_acq_rel);
		consumerSlot = previous & indexMask;
		return slots[(size_t) consumerSlot];
	}

private:
	static constexpr std::uint8_t indexMask = 0x3;
	static constexpr std::uint8_t freshFlag = 0x4;

	std::array<T, 3> slots {};
	// Index of the middle slot, plus freshFlag while it holds a value the consumer has not taken.
	std::atomic<std::uint8_t> middle { 1 };
	static_assert (std::atomic<std::uint8_t>::is_always_lock_free);
	int producerSlot = 2;          // producer thread only
	int consumerSlot = 0;          // consumer thread only
};

// A deck's events as the audio thread sees them: the message thread publishes
// a copy, the audio thread picks up the newest one once per block, through a
// TripleBuffer. Exactly one producer thread and one consumer thread. Holds the
// shots (EventBank).
template <typename Item, int capacity>
class TripleBank
{
public:
	struct View
	{
		const Item* events;
		int count;
		std::uint32_t generation;
	};

	TripleBank();

	// Message thread. Keeps the first `capacity` items, in the given order.
	void publish (const std::vector<Item>&);

	// Audio thread. The newest published list; stays unchanged until the next acquire().
	View acquire();

private:
	struct Slot
	{
		std::array<Item, (size_t) capacity> events;
		int count = 0;
		std::uint32_t generation = 0;
	};

	TripleBuffer<Slot> buffer;
	std::uint32_t nextGeneration = 0;   // producer thread only
};

// A whole table as one value (a3tadapter::PathTable: events and their path
// points), so the two always change together. publish copies the table into
// the free slot (message thread, once per load); acquire hands out a reference,
// no copy and no allocation (audio thread). The setpos / resetpos of an .a3mkv
// (PositionBank) and its setwidth / resetwidth (WidthBank).
template <typename Table>
class TripleTable
{
public:
	TripleTable();

	// Message thread.
	void publish (const Table&);

	// Audio thread. The newest published table; stays unchanged until the next acquire().
	const Table& acquire();

private:
	TripleBuffer<Table> buffer;
};

using EventBank = TripleBank<stemevents::Event, stemevents::maxEvents>;
using PositionBank = TripleTable<a3tadapter::PositionTable>;
using WidthBank = TripleTable<a3tadapter::WidthTable>;
extern template class TripleBank<stemevents::Event, stemevents::maxEvents>;
extern template class TripleTable<a3tadapter::PositionTable>;
extern template class TripleTable<a3tadapter::WidthTable>;
