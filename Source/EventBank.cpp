// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "EventBank.h"

#include <algorithm>

template <typename Item, int capacity>
TripleBank<Item, capacity>::TripleBank() = default;

template <typename Item, int capacity>
void TripleBank<Item, capacity>::publish (const std::vector<Item>& events)
{
	Slot& slot = buffer.writeSlot();
	const int count = std::min ((int) events.size(), capacity);
	std::copy_n (events.begin(), count, slot.events.begin());
	slot.count = count;
	slot.generation = ++nextGeneration;
	buffer.commit();
}

template <typename Item, int capacity>
typename TripleBank<Item, capacity>::View TripleBank<Item, capacity>::acquire()
{
	const Slot& slot = buffer.acquire();
	return { slot.events.data(), slot.count, slot.generation };
}

template <typename Table>
TripleTable<Table>::TripleTable() = default;

template <typename Table>
void TripleTable<Table>::publish (const Table& table)
{
	buffer.writeSlot() = table;
	buffer.commit();
}

template <typename Table>
const Table& TripleTable<Table>::acquire()
{
	return buffer.acquire();
}

template class TripleBank<stemevents::Event, stemevents::maxEvents>;
template class TripleTable<a3tadapter::PositionTable>;
template class TripleTable<a3tadapter::WidthTable>;
