// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "EventMarkers.h"
#include "StemEvents.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

struct BeatGrid;

// The deck's planned events as markers on a waveform: the list to show, which
// one is selected, their times on the track, and how they are drawn. The
// rolling waveform and the overview each hold one, so both look the same; only
// the rolling one is touched (it uses `hit`).
class EventMarkerView
{
public:
	// The list is not owned and may be null. Any edit to it (record, nudge,
	// ACTIVE, delete) needs another setEvents.
	void setEvents (const stemevents::EventList* newEvents, int selected)
	{
		events = newEvents;
		selectedEvent = selected;
		secondsValid = false;
	}

	// The set's position and width changes (DeckHost::pathMarkers), drawn beside the events
	// but never hit: the deck selects shots only. Not owned, may be null; read on every paint.
	void setPathMarkers (const std::vector<eventmarkers::Marker>* newMarkers) { pathMarkers = newMarkers; }

	// The marker nearest to a fingertip at (x, y); -1 if none.
	int hit (const BeatGrid& grid, juce::Point<float> where, const eventmarkers::Window& window) const;

	// The stem's colour; as a block (the rolling waveform) its shape's letter on
	// it, as a thin unlettered bar (the overview) not. An inactive
	// event is dim, the selected one outlined in white and drawn last, so
	// nothing covers it. With many events the letters are left out (they would
	// only pile up), except on the selected one, and the corners are square: a
	// path per marker is what 512 of them cannot afford. Markers outside the
	// window are skipped; a grid-less deck has none.
	//
	// A pos marker (P, P-) is centred on the lane's top edge, a width marker (W, W-) on its
	// bottom edge, half a shot's height and narrower than a shot; half of each lies outside the
	// lane, so a shot on the same beat, drawn over it, leaves it visible. Only the view's bounds
	// clip them. Lettered, they carry a hairline in the background's colour. Under all
	// markers, each event's run (eventmarkers::Marker::lengthBeats, cut at `trackSeconds`) is a
	// thin translucent band in its stem's colour from the marker on -- no handles, not the
	// loop's colour, so it never reads as a loop; a path that ends before its run does is a
	// brighter part of it. An inactive shot runs nothing. One lane's shot runs that overlap
	// are drawn as one band: one fill per run of them, not per event.
	void draw (juce::Graphics& g, const BeatGrid& grid, const eventmarkers::Window& window, eventmarkers::Style style,
			   double trackSeconds) const;

private:
	// The events' track times; rebuilt only when the events or the grid changed.
	const std::vector<double>& seconds (const BeatGrid& grid) const;

	void drawShotRuns (juce::Graphics&, const std::vector<double>& times, const BeatGrid&, const eventmarkers::Window&,
					   eventmarkers::Style, double trackSeconds) const;
	void drawPathMarkers (juce::Graphics&, const BeatGrid&, const eventmarkers::Window&, eventmarkers::Style,
						  double trackSeconds, bool lettersFit) const;
	size_t pathMarkersInView (const BeatGrid&, const eventmarkers::Window&, eventmarkers::Style) const;

	const stemevents::EventList* events = nullptr;
	const std::vector<eventmarkers::Marker>* pathMarkers = nullptr;
	int selectedEvent = -1;
	mutable std::vector<double> secondsCache;
	mutable double cachedBpm = 0.0, cachedFirstBeat = 0.0;
	mutable size_t cachedCount = 0;
	mutable bool secondsValid = false;
};
