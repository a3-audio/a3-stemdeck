// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "DeckMotion.h"
#include "DeckSpatialFixture.h"
#include "EditorActions.h"
#include "JogStepper.h"
#include "StickNavigator.h"
#include "TwoDeckFixture.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <memory>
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

using namespace sdtest;

// The counter itself: it must see an allocation, or a zero below proves nothing.
TEST (DeckSpatialAllocation, TheCounterSeesAnAllocation)
{
	const auto count = countDuring ([]
	{
		int* volatile single = new int (1);   // volatile: the optimiser may elide a new/delete pair
		delete single;
	});
	EXPECT_EQ (count.allocated, 1);
	EXPECT_EQ (count.released, 1);
}

TEST (DeckSpatialAllocation, ProcessDoesNotAllocate)
{
	juce::ScopedJuceInitialiser_GUI juceInitialiser;
	constexpr int blocks = 200;
	StemInputs in (blocks * block);
	for (int stem = 0; stem < DeckSpatial::stems; ++stem)
		in.playNoise (stem, stem + 1);
	Rendered out;
	for (auto* bus : { &out.bformat, &out.aux })
		for (auto& channel : *bus)
			channel = silence (blocks * block);
	for (auto& channel : out.cue)
		channel = silence (blocks * block);
	for (auto* pair : { &out.binauralCue, &out.phones })
		for (auto& channel : *pair)
			channel = silence (blocks * block);
	auto deck = preparedDeck (block);
	auto& c = deck->controls();

	const auto count = countDuring ([&]
	{
		for (int b = 0; b < blocks; ++b)
		{
			if (b % 10 == 0)
			{
				const int phase = b / 10;
				for (int s = 0; s < DeckSpatial::stems; ++s)
				{
					c.azimuth[(size_t) s] = -170.0f + 37.0f * (float) (phase + s);   // wraps past 180
					c.elevation[(size_t) s] = (float) ((phase * 7 + s * 11) % 60);
					c.width[(size_t) s] = 20.0f + 5.0f * (float) phase;
					c.envelope[(size_t) s] = (float) ((phase + s) % 3) * 0.5f;
					c.envelope[(size_t) s] = (phase % 4 == s) ? 1.0f : 0.0f;
					c.muted[(size_t) s] = (phase + s) % 2 == 0;
					c.cued[(size_t) s] = (phase + s) % 3 == 0;
				}
				c.deckThreeD = phase % 5 == 0 ? 0.0f : 1.0f;
				c.phonesDecoderOn = phase % 2 == 1;
				c.phonesMix = (float) (phase % 3) * 0.5f;
			}
			const int offset = b * block;
			std::array<const float*, 8> stems {};
			for (size_t ch = 0; ch < stems.size(); ++ch)
				stems[ch] = in.channels[ch].data() + offset;
			DeckSpatial::Outputs outputs;
			for (size_t ch = 0; ch < outputs.bformat.size(); ++ch)
			{
				outputs.bformat[ch] = out.bformat[ch].data() + offset;
				outputs.aux[ch] = out.aux[ch].data() + offset;
			}
			for (size_t ch = 0; ch < outputs.cue.size(); ++ch)
				outputs.cue[ch] = out.cue[ch].data() + offset;
			for (size_t side = 0; side < 2; ++side)
			{
				if (b >= blocks / 2)   // the second half in two-deck mode (R2)
					outputs.binauralCue[side] = out.binauralCue[side].data() + offset;
				outputs.phones[side] = out.phones[side].data() + offset;
			}
			// calls shorter and longer than the prepared block, too
			const int callSizes[] = { block, block, 1, 7, 300, 4096 };
			const int calls = juce::jmin (callSizes[b % 6], blocks * block - offset);
			deck->process (stems.data(), outputs, calls);
		}
	});
	EXPECT_EQ (count.allocated, 0);
	EXPECT_EQ (count.released, 0);
	EXPECT_GT (deck->decoderRuns().phones, 0) << "the phones decoder ran in the counted blocks";
}

// R14: standing, moving a pose while standing (one silent encoder run), and resuming.
TEST (DeckSpatialAllocation, StandingAndResumingDoNotAllocate)
{
	juce::ScopedJuceInitialiser_GUI juceInitialiser;
	constexpr int blocks = 120, longestCall = 4096;
	const Signal quiet = silence (longestCall);
	std::array<Signal, 2 * spatial::bformatChannels + DeckSpatial::cueChannels + 2> ports;
	for (auto& port : ports)
		port = silence (longestCall);
	std::array<const float*, 8> stems {};
	stems.fill (quiet.data());
	DeckSpatial::Outputs outputs;
	for (size_t ch = 0; ch < outputs.bformat.size(); ++ch)
	{
		outputs.bformat[ch] = ports[ch].data();
		outputs.aux[ch] = ports[16 + ch].data();
	}
	for (size_t ch = 0; ch < outputs.cue.size(); ++ch)
		outputs.cue[ch] = ports[32 + ch].data();
	for (size_t side = 0; side < 2; ++side)
		outputs.phones[side] = ports[32 + outputs.cue.size() + side].data();
	auto deck = preparedDeck (block, [] (DeckSpatial::Controls& c) { c.playing = false; c.cued[0] = true; });
	auto& c = deck->controls();

	const auto count = countDuring ([&]
	{
		for (int b = 0; b < blocks; ++b)
		{
			c.playing = b >= 100;
			if (b % 10 == 5)
				c.azimuth[(size_t) (b / 10 % DeckSpatial::stems)] = (float) (7 * b % 360) - 180.0f;
			const int callSizes[] = { block, 1, 7, 300, longestCall };
			deck->process (stems.data(), outputs, callSizes[b % 5]);
		}
	});
	EXPECT_EQ (count.allocated, 0);
	EXPECT_EQ (count.released, 0);
	EXPECT_GT (deck->timing().encoders, 0.0) << "the pose moves and the resume ran the encoders";
}

// Stage S3: the deck's real audio path (the ports fed by a playing player)
// while presses of every shape, SHIFT and not, stops and length keys go in:
// neither the press nor the block that takes it allocates. The player itself
// renders outside the count.
using twodeck::DeckSpatialMotion;

TEST_F (DeckSpatialMotion, APressDoesNotAllocateOnTheAudioThread)
{
	const motionlite::Shape shapes[] = { motionlite::Shape::orbit, motionlite::Shape::ping, motionlite::Shape::rise,
	                                     motionlite::Shape::scat };
	setAllStems (false, true, 1.0f);
	player.setBeatGrid ({ 120.0, 0.0 });
	player.play();
	auto& motion = ports.motion();
	AllocationCount total;
	bool moved = false;

	for (int b = 0; b < twodeck::blocksFor (2.0); ++b)
	{
		player.getNextAudioBlock (juce::AudioSourceChannelInfo (&deck, 0, block));
		const auto count = countDuring ([&]
		{
			if (b % 25 == 3)
			{
				const int n = b / 25;
				motion.press (n % DeckSpatial::stems, shapes[n % 4], n % 2 == 0, (std::uint64_t) n);
				(n % 3 == 0 ? motion.lengthDown (n % DeckSpatial::stems) : motion.lengthUp (n % DeckSpatial::stems));
			}
			if (b % 25 == 15)
				motion.press ((b / 25) % DeckSpatial::stems, shapes[(b / 25) % 4], false, 9);   // a stop
			ports.render (player, bus, outputs::spatialFirstChannel (0), block);
			for (int s = 0; s < DeckSpatial::stems; ++s)
				moved = moved || motion.stemState (s) == motionlite::PadState::running;
		});
		total.allocated += count.allocated;
		total.released += count.released;
	}
	EXPECT_EQ (total.allocated, 0);
	EXPECT_EQ (total.released, 0);
	EXPECT_TRUE (moved) << "the counted blocks ran shots";
}

// Plan 2 Task 7: a full list of setpos / resetpos (the cap, all four stems) is
// looked up in every block, forward and jumping back (a seek every 500
// blocks), and no block allocates. Format v1.5: every setpos carries a path and
// a full list of setwidth / resetwidth with paths rides along, both pools full.
// The tables are published before the counted loop; newTrack, setPositions and
// setWidths are message-thread calls and not counted here.
TEST (DeckMotionAllocation, AdvanceDoesNotAllocateWithPositionsSet)
{
	juce::ScopedJuceInitialiser_GUI juceInitialiser;
	auto motion = std::make_unique<DeckMotion>();
	DeckSpatial::Controls settings, played;
	constexpr int pointsPerEvent = a3tadapter::maxPathPointsPerTable / stemevents::maxEvents;
	auto positions = std::make_unique<a3tadapter::PositionTable>();
	auto widths = std::make_unique<a3tadapter::WidthTable>();
	std::array<a3tadapter::PathPoint, pointsPerEvent> path {};
	std::array<a3tadapter::WidthPoint, pointsPerEvent> widthPath {};
	for (int i = 0; i < stemevents::maxEvents; ++i)
	{
		a3tadapter::PositionEvent p;
		p.stem = i % DeckMotion::stems;
		p.beat = (double) (i / DeckMotion::stems);
		p.reset = i % 7 == 3;
		p.azimuth = (float) (i % 360) - 180.0f;
		p.elevation = (float) (i % 90);
		a3tadapter::WidthEvent w;
		w.stem = p.stem;
		w.beat = p.beat;
		w.reset = p.reset;
		w.width = (float) (i % 300);
		for (int k = 0; k < pointsPerEvent; ++k)
		{
			path[(size_t) k] = { 0.01 * (k + 1), p.azimuth, (float) (k % 90) };   // the azimuth holds, the elevation moves
			widthPath[(size_t) k] = { 0.01 * (k + 1), w.width + (float) k };
		}
		ASSERT_TRUE (positions->add (p, path.data(), pointsPerEvent));
		ASSERT_TRUE (widths->add (w, widthPath.data(), pointsPerEvent));
	}
	ASSERT_EQ (positions->poolCount, a3tadapter::maxPathPointsPerTable);
	ASSERT_EQ (widths->poolCount, a3tadapter::maxPathPointsPerTable);
	std::vector<stemevents::Event> events;
	for (int bar = 0; bar < 32; ++bar)
	{
		stemevents::Event e;
		e.stem = (bar % 2) * 2;   // shots on stems 0 and 2, so stem 1 plays its home
		e.beat = 4.0 * bar;
		events.push_back (e);
	}
	motion->setPositions (*positions);
	motion->setWidths (*widths);
	motion->setEvents (events);

	bool moved = false;
	const auto count = countDuring ([&]
	{
		motionlite::Clock clock;
		for (int b = 0; b < 2000; ++b)
		{
			clock.beat = (b % 500) * 0.25;   // jumps back to 0 every 500 blocks
			clock.seeks = (std::uint32_t) (b / 500);
			motion->advance (clock, 0.125, settings, played);
			moved = moved || motion->posePlayed (1).azimuth != 0.0f;
		}
	});
	EXPECT_EQ (count.allocated, 0);
	EXPECT_EQ (count.released, 0);
	EXPECT_TRUE (moved) << "the counted blocks played the positions";
	// Beat 124.75: the last of stem 1 at or before it is index 497 (beat 124), a setpos.
	EXPECT_FLOAT_EQ (motion->posePlayed (1).azimuth, (float) (497 % 360) - 180.0f);
	EXPECT_FLOAT_EQ (motion->posePlayed (1).width, (float) (497 % 300 + pointsPerEvent - 1)) << "held at its path's end";
}

// B1: the aux send moves, mutes and stops under the counter, the aux bed with it.
TEST (DeckSpatialAllocation, AuxDoesNotAllocate)
{
	juce::ScopedJuceInitialiser_GUI juceInitialiser;
	constexpr int blocks = 200;
	StemInputs in (blocks * block);
	for (int stem = 0; stem < DeckSpatial::stems; ++stem)
		in.playNoise (stem, stem + 1);
	Rendered out;
	for (auto* bus : { &out.bformat, &out.aux })
		for (auto& channel : *bus)
			channel = silence (blocks * block);
	auto deck = preparedDeck (block);
	auto& c = deck->controls();

	const auto count = countDuring ([&]
	{
		for (int b = 0; b < blocks; ++b)
		{
			if (b % 10 == 0)
				for (int s = 0; s < DeckSpatial::stems; ++s)
				{
					c.aux[(size_t) s] = (float) ((b / 10 + s) % 4) * 0.4f;   // 0, 0.4, 0.8, 1.0 (clamped)
					c.muted[(size_t) s] = (b / 10 + s) % 5 == 0;
					c.envelope[(size_t) s] = (float) ((b / 10 + s) % 3) * 0.5f;
				}
			const int offset = b * block;
			std::array<const float*, 8> stems {};
			for (size_t ch = 0; ch < stems.size(); ++ch)
				stems[ch] = in.channels[ch].data() + offset;
			DeckSpatial::Outputs outputs;
			for (size_t ch = 0; ch < outputs.bformat.size(); ++ch)
			{
				outputs.bformat[ch] = out.bformat[ch].data() + offset;
				outputs.aux[ch] = out.aux[ch].data() + offset;
			}
			const int callSizes[] = { block, 1, 7, 300, 4096, block };
			deck->process (stems.data(), outputs, juce::jmin (callSizes[b % 6], blocks * block - offset));
		}
	});
	EXPECT_EQ (count.allocated, 0);
	EXPECT_EQ (count.released, 0);
	EXPECT_GT (deck->decoderRuns().auxBed, 0) << "the aux bed ran in the counted blocks";
}

// The joystick's navigate path (plan 12, Task 12.5): readings through the navigator, its steps and
// push through the editor's actions to the screen's lists. A panel polls the stick far more often
// than it moves, so none of this may allocate. (What a list then does with a step is the list's.)
TEST (StickAllocation, NoAllocationOnTheNavigatePath)
{
	struct NoEditor : EditorActions::Editor
	{
		int stem() const override { return 0; }
		void selectStem (int) override {}
		void fire (int, motionlite::Shape, bool) override {}
		void toggleRec() override {}
		void undo() override {}
		void redo() override {}
		void toggleSheet (int) override {}
		int eventCount() const override { return 0; }
		int eventStem (int) const override { return -1; }
		int selectedEvent() const override { return -1; }
		void selectEvent (int) override {}
		bool nudgeSelected (int) override { return false; }
		bool turnValue (int, bool) override { return false; }
		bool nextValue() override { return false; }
		bool jogMovesPlayhead() const override { return false; }
		std::optional<double> snapBeats() const override { return std::nullopt; }
		bool movePlayheadByBeats (int, double) override { return false; }
	};
	struct Counting : EditorActions::Navigation
	{
		int steps = 0, selects = 0;
		bool navigate (int dx, int dy) override
		{
			steps += std::abs (dx) + std::abs (dy);
			return true;
		}
		bool select() override
		{
			++selects;
			return true;
		}
	};
	NoEditor editor;
	Counting lists;
	EditorActions actions (editor, &lists);
	stick::Navigator navigator;
	const auto count = countDuring ([&]
	{
		for (int i = 0; i < 4000; ++i)
		{
			const auto phase = (float) i * 0.003f;
			const auto reach = (float) (i % 400) / 300.0f;   // rest, the deadzone, full, past the range
			if (const auto step = navigator.update (reach * std::cos (phase), reach * std::sin (phase), (double) i * 0.005))
				actions.apply (editor::Action::navigate (step->dx, step->dy));
			if (i % 500 == 0)
				actions.apply (editor::Action::select());
		}
	});
	EXPECT_EQ (count.allocated, 0);
	EXPECT_GT (lists.steps, 10) << "the readings stepped";
	EXPECT_EQ (lists.selects, 8);
}

// The jog in the editor (plan 12, Task 12.6): turns through the stepper, the detents through the
// editor's actions, the step and the landing on the grid. A panel polls the jog every few
// milliseconds, so none of it may allocate. (The seek itself is the player's atomics, as a search.)
TEST (JogAllocation, NoAllocationOnTheJogPath)
{
	struct Landing : EditorActions::Editor
	{
		int stem() const override { return 0; }
		void selectStem (int) override {}
		void fire (int, motionlite::Shape, bool) override {}
		void toggleRec() override {}
		void undo() override {}
		void redo() override {}
		void toggleSheet (int) override {}
		int eventCount() const override { return 0; }
		int eventStem (int) const override { return -1; }
		int selectedEvent() const override { return -1; }
		void selectEvent (int) override {}
		bool nudgeSelected (int) override { return false; }
		bool turnValue (int, bool) override { return false; }
		bool nextValue() override { return false; }
		bool jogMovesPlayhead() const override { return true; }
		std::optional<double> snapBeats() const override { return snap; }
		bool movePlayheadByBeats (int steps, double stepBeats) override
		{
			beat = jog::landedBeat (beat, stepBeats, steps);
			++moves;
			return true;
		}
		std::optional<double> snap;
		double beat = 0.3;
		int moves = 0;
	};
	Landing editor;
	EditorActions actions (editor);
	jog::JogStepper stepper;
	const auto count = countDuring ([&]
	{
		for (int i = 0; i < 4000; ++i)
		{
			editor.snap = i % 3 == 0 ? std::optional<double> (0.25) : std::nullopt;
			const auto turns = std::sin ((double) i * 0.01) * 0.05;   // a hand going back and forth
			if (const auto detents = stepper.turn (turns))
				actions.apply (editor::Action::jogTurn (detents, i % 7 == 0));
		}
	});
	EXPECT_EQ (count.allocated, 0);
	EXPECT_GT (editor.moves, 10) << "the turns stepped";
}
