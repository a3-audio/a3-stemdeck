// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "A3mkvInfo.h"
#include <a3t/Reader.h>

A3mkvInfo readA3mkvInfo (const juce::File& file)
{
	// Not openTrackWithSidecar: a listing does not apply sidecars.
	const auto opened = a3t::openTrack (file);

	A3mkvInfo info;
	info.status = opened.status;
	info.fiveTrack = opened.layout.isFiveTrack;
	info.title = opened.data.track.title.isNotEmpty() ? opened.data.track.title : file.getFileNameWithoutExtension();
	info.artist = opened.data.track.artist;
	if (opened.layout.sampleRate > 0)
		info.lengthSeconds = (double) opened.layout.lengthFrames / opened.layout.sampleRate;
	for (size_t slot = 0; slot < info.stemNames.size(); ++slot)
	{
		const auto& label = opened.data.stems[slot].label;
		info.stemNames[slot] = label.isNotEmpty() ? label : juce::String ((int) slot + 1);
	}
	return info;
}
