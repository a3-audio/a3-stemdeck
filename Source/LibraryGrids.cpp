// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "LibraryGrids.h"

#include "TrackEvents.h"

#include <a3t/Sidecar.h>

std::optional<LibraryGrids::BpmAndFirstBeat> LibraryGrids::ownGrid (const juce::File& firstStemFile)
{
	if (! firstStemFile.hasFileExtension ("a3mkv"))
		return std::nullopt;

	const auto key = firstStemFile.getFullPathName();
	const auto fileTime = firstStemFile.getLastModificationTime();
	const auto sidecarTime = a3t::sidecarFileFor (firstStemFile).getLastModificationTime();
	auto found = memo.find (key);
	if (found == memo.end() || found->second.fileTime != fileTime || found->second.sidecarTime != sidecarTime)
	{
		std::optional<BpmAndFirstBeat> own;
		if (const auto entry = TrackEvents::gridOf (firstStemFile))
			own = BpmAndFirstBeat { entry->bpm, entry->firstBeat };
		found = memo.insert_or_assign (key, Entry { fileTime, sidecarTime, own }).first;
	}
	return found->second.grid;
}
