// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <a3t/Json.h>
#include <array>

// What an .a3mkv file says about itself (a3t.json, via a3t::openTrack): the
// library's listing of it. Never throws; a file that is no readable Matroska
// has status none.
struct A3mkvInfo
{
	juce::String title;   // a3t.json's, else the file name without ".a3mkv"
	juce::String artist;
	std::array<juce::String, 4> stemNames;   // the labels, else "1" .. "4"
	double lengthSeconds = 0.0;
	a3t::Status status = a3t::Status::none;
	bool fiveTrack = false;   // original + four stems: what a deck plays
};

A3mkvInfo readA3mkvInfo (const juce::File& file);
