// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "CueStripModel.h"

CueStripModel::CueStripModel()
{
	static constexpr std::array<const char*, count> letters { "A", "B", "C", "D", "E", "F", "G", "H" };
	for (std::size_t i = 0; i < entries.size(); ++i)
		entries[i].label = letters[i];
}

void CueStripModel::setColour (int index, std::optional<std::uint32_t> argb)
{
	if (index < 0 || index >= count)
		return;
	entries[(std::size_t) index].argb = argb;
}
