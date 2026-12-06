// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>

// A stem's level as the deck measures it on the audio thread: what the desk's
// meters and the screen's stem meters show. Taken out of Remote.h (S2,
// 2026-12-06), whose OSC words are the app's; the names and the namespace stay,
// so Remote.h and its callers read them as before. Pure: no JUCE.
namespace remote
{
	struct Level
	{
		float peak = 0.0f, rms = 0.0f;
	};

	// One channel's block: its peak magnitude and the sum of its squares.
	struct Block
	{
		float peak = 0.0f;
		double squares = 0.0;
		int samples = 0;
	};

	Block measure (const float* samples, int count);

	// A stem's block, measured after knob and mute, as it reaches a bus: the
	// deck fader and the bus trim on it (Buses.h). The meters /vu 41-48.
	Block sentToBus (const Block& afterKnob, float fader);

	// The same block before the deck fader, with the bus trim: the screen's
	// stem meters behind the volume fader (a DJ mixer's channel meter reads
	// pre-fader); at the top of the fader it equals sentToBus.
	Block beforeFader (const Block& afterKnob);

	// The rms of `samples` values whose squares sum to `sumOfSquares`; 0 for none.
	float rmsOf (double sumOfSquares, long long samples);

	// A meter gathered block by block on the audio thread and emptied by the
	// sender. Lock-free and allocation-free; only one thread adds, so a pop in
	// between loses at most one block -- the same terms as the stem meters.
	class LevelTap
	{
	public:
		void add (const Block& block);
		Level pop();

	private:
		std::atomic<float> peak { 0.0f };
		std::atomic<double> squares { 0.0 };
		std::atomic<long long> samples { 0 };
	};
}
