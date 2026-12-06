// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Include in exactly one source file of a test binary: it defines the
// replacement operators. Moved out of tests/spatial/DeckSpatialAllocation.cpp
// unchanged (S2, 2026-12-06), so a3-deck-tests counts the same way.

#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <new>

// Every form of the global operator new/delete is replaced for the whole test
// binary (as in the engine's SpatialAllocation.cpp), but only counts while the
// calling thread has armed it: other tests and other threads see the plain allocator.
namespace
{
thread_local bool countingArmed = false;
std::atomic<int> allocations { 0 };
std::atomic<int> deallocations { 0 };

void* allocate (std::size_t size, std::size_t alignment = 0)
{
	if (countingArmed)
		allocations.fetch_add (1, std::memory_order_relaxed);
	if (size == 0)
		size = 1;
	if (alignment <= alignof (std::max_align_t))
		return std::malloc (size);
	void* memory = nullptr;
	return posix_memalign (&memory, alignment, size) == 0 ? memory : nullptr;
}

void* allocateOrThrow (std::size_t size, std::size_t alignment = 0)
{
	if (auto* memory = allocate (size, alignment))
		return memory;
	throw std::bad_alloc();
}

void release (void* memory) noexcept
{
	if (memory == nullptr)
		return;
	if (countingArmed)
		deallocations.fetch_add (1, std::memory_order_relaxed);
	std::free (memory);
}

struct AllocationCount
{
	int allocated = 0, released = 0;
};

// Disarmed before the caller's assertions, whose failure messages allocate themselves.
template <typename Work>
AllocationCount countDuring (Work&& work)
{
	allocations = 0;
	deallocations = 0;
	countingArmed = true;
	work();
	countingArmed = false;
	return { allocations.load(), deallocations.load() };
}
}

void* operator new (std::size_t size) { return allocateOrThrow (size); }
void* operator new[] (std::size_t size) { return allocateOrThrow (size); }
void* operator new (std::size_t size, const std::nothrow_t&) noexcept { return allocate (size); }
void* operator new[] (std::size_t size, const std::nothrow_t&) noexcept { return allocate (size); }
void* operator new (std::size_t size, std::align_val_t alignment) { return allocateOrThrow (size, (std::size_t) alignment); }
void* operator new[] (std::size_t size, std::align_val_t alignment) { return allocateOrThrow (size, (std::size_t) alignment); }
void* operator new (std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept { return allocate (size, (std::size_t) alignment); }
void* operator new[] (std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept { return allocate (size, (std::size_t) alignment); }

void operator delete (void* memory) noexcept { release (memory); }
void operator delete[] (void* memory) noexcept { release (memory); }
void operator delete (void* memory, std::size_t) noexcept { release (memory); }
void operator delete[] (void* memory, std::size_t) noexcept { release (memory); }
void operator delete (void* memory, const std::nothrow_t&) noexcept { release (memory); }
void operator delete[] (void* memory, const std::nothrow_t&) noexcept { release (memory); }
void operator delete (void* memory, std::align_val_t) noexcept { release (memory); }
void operator delete[] (void* memory, std::align_val_t) noexcept { release (memory); }
void operator delete (void* memory, std::size_t, std::align_val_t) noexcept { release (memory); }
void operator delete[] (void* memory, std::size_t, std::align_val_t) noexcept { release (memory); }
void operator delete (void* memory, std::align_val_t, const std::nothrow_t&) noexcept { release (memory); }
void operator delete[] (void* memory, std::align_val_t, const std::nothrow_t&) noexcept { release (memory); }
