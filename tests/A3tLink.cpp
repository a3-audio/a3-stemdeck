// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include <a3t/Reader.h>

TEST (A3tLink, AppLinksTheReaderAndSeesTheLibrary)
{
	EXPECT_EQ (a3t::openTrack (juce::File ("/nonexistent.a3mkv")).status, a3t::Status::none);
}
