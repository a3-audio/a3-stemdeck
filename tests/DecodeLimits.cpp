// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "DecodeLimits.h"

#include <cstdint>
#include <limits>

// A file's length is its author's claim. The deck refuses a claim beyond the
// cap before allocating anything.
namespace
{
using namespace decodelimits;
constexpr double rate = 44100.0;
constexpr std::int64_t sixHours = (std::int64_t) (6.0 * 3600.0 * rate);
}

TEST (DecodeLimits, TheCapIsSixtyMinutesAtTheFilesRate)
{
	EXPECT_EQ (maxStemFrames (44100.0), 158760000);
	EXPECT_EQ (maxStemFrames (96000.0), 345600000);
	EXPECT_EQ (maxStemFrames (0.0), 0);
}

TEST (DecodeLimits, ASixHourClaimIsRefusedWithAMessage)
{
	const auto why = refusal (sixHours, rate, 2, 0);
	EXPECT_FALSE (why.empty());
	EXPECT_NE (why.find ("360 minutes"), std::string::npos) << why;
}

TEST (DecodeLimits, TheCapItselfPassesAndOneFramePastItDoesNot)
{
	EXPECT_TRUE (refusal (maxStemFrames (rate), rate, 2, 0).empty());
	EXPECT_FALSE (refusal (maxStemFrames (rate) + 1, rate, 2, 0).empty());
}

TEST (DecodeLimits, ARefusalNeedsNoAllocationNorAReader)
{
	// A claim near the top of int64 must not overflow the byte arithmetic.
	EXPECT_FALSE (refusal (std::numeric_limits<std::int64_t>::max(), rate, 2, 0).empty());
	EXPECT_FALSE (refusal (1, rate, 2, std::numeric_limits<std::int64_t>::max()).empty());
}

TEST (DecodeLimits, TheSetBudgetIsCheckedBeforeTheStemIsDecoded)
{
	const auto budget = 100 * bytesPerFrame (2);
	EXPECT_TRUE (refusal (100, rate, 2, 0, budget).empty());
	EXPECT_FALSE (refusal (101, rate, 2, 0, budget).empty());
	EXPECT_FALSE (refusal (60, rate, 2, 50 * bytesPerFrame (2), budget).empty());   // the first stem's share is spent
	EXPECT_TRUE (refusal (50, rate, 2, 50 * bytesPerFrame (2), budget).empty());
}

TEST (DecodeLimits, FourStemsAtTheCapFitTheSetBudget)
{
	std::int64_t before = 0;
	for (int s = 0; s < 4; ++s)
	{
		EXPECT_TRUE (refusal (maxStemFrames (rate), rate, 2, before).empty()) << s;
		before += maxStemFrames (rate) * bytesPerFrame (2);
	}
}

TEST (DecodeLimits, TheLevelsLoopIsCappedLikeTheDecode)
{
	EXPECT_EQ (cappedFrames (sixHours, rate), maxStemFrames (rate));
	EXPECT_EQ (cappedFrames (1000, rate), 1000);
	EXPECT_EQ (cappedFrames (-5, rate), 0);
}
