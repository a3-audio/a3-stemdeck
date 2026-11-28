// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "A3mkvFixture.h"
#include "StemSet.h"
#include "TwoDeckFixture.h"

// The scan's other tests live in a3-analysis (tests/StemSetA3mkv.cpp); this one
// writes its loose stem with the player's fixture, so it stays here.
namespace
{
class ScanA3mkv : public ::testing::Test
{
protected:
	ScanA3mkv() { formats.registerBasicFormats(); }

	std::vector<StemSet> scan() { return StemSet::scanFolder (temp.dir, formats); }

	TempDir temp;
	juce::AudioFormatManager formats;
};
}

TEST_F (ScanA3mkv, ScanKeepsLooseStemsAndTheA3mkvApart)
{
	makeA3mkv (temp, "Song.a3mkv", {}, 0.5);
	twodeck::writeNoiseStem (temp.dir.getChildFile ("Song.wav"), 1);

	const auto sets = scan();
	ASSERT_EQ (sets.size(), 2u);
	EXPECT_NE (sets[0].a3mkv, sets[1].a3mkv);
}
