// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "EventMarkerView.h"
#include "StemSet.h"
#include "TempoAnalysis.h"
#include "Theme.h"

#include <algorithm>
#include <array>
#include <optional>

// A marker without a grid has no time: no grid, no markers.
const std::vector<double>& EventMarkerView::seconds (const BeatGrid& grid) const
{
	const auto count = events == nullptr ? size_t (0) : events->events().size();
	const auto unchanged = secondsValid && cachedBpm == grid.bpm && cachedFirstBeat == grid.firstBeat && cachedCount == count;
	if (unchanged)
		return secondsCache;

	secondsCache.clear();
	if (events != nullptr && grid.isValid())
		for (const auto& event : events->events())
			secondsCache.push_back (eventmarkers::eventSeconds (event, grid.firstBeat, grid.bpm));

	cachedBpm = grid.bpm;
	cachedFirstBeat = grid.firstBeat;
	cachedCount = count;
	secondsValid = true;
	return secondsCache;
}

int EventMarkerView::hit (const BeatGrid& grid, juce::Point<float> where, const eventmarkers::Window& window) const
{
	if (events == nullptr)
		return -1;

	return eventmarkers::hitTest (events->events(), seconds (grid), where.x, where.y, window);
}

namespace
{
// A run's band: translucent enough that the waveform reads through it; a path's part twice over.
constexpr float runAlpha = 0.3f;

const juce::String& glyphString (eventmarkers::Kind kind)
{
	static const std::array<juce::String, eventmarkers::glyphCount> glyphs = [] {
		std::array<juce::String, eventmarkers::glyphCount> texts;
		for (int i = 0; i < eventmarkers::glyphCount; ++i)
			texts[(size_t) i] = juce::String::fromUTF8 (eventmarkers::glyphText (i));
		return texts;
	}();
	return glyphs[(size_t) eventmarkers::glyphIndex (kind)];
}

juce::Rectangle<float> toJuce (const eventmarkers::Rect& r) { return { r.x, r.y, r.w, r.h }; }

juce::Colour stemColour (int stem) { return Theme::stem (juce::jlimit (0, StemSet::numStems - 1, stem)); }

void fillRun (juce::Graphics& g, int stem, const eventmarkers::Rect& band)
{
	g.setColour (stemColour (stem).withAlpha (runAlpha));
	g.fillRect (toJuce (band));
}

// Bands of one place (a lane's middle, top or bottom edge) that overlap or touch are filled as
// one: the cost of a fill a run of them, not an event, and an even alpha where they meet. The
// bands of a place must come in order of their start (the lists are sorted by beat).
template <size_t places>
class MergedRuns
{
public:
	explicit MergedRuns (juce::Graphics& graphics) : g (graphics) {}

	// Fills the bands still open; call it once all are added.
	void finish()
	{
		for (size_t place = 0; place < places; ++place)
			flush (place);
	}

	void add (size_t place, int stem, const eventmarkers::Rect& band)
	{
		auto& run = open[place];
		if (run && band.x <= run->x + run->w)
		{
			run->w = std::max (run->x + run->w, band.x + band.w) - run->x;
			return;
		}
		flush (place);
		run = band;
		stems[place] = stem;
	}

private:
	void flush (size_t place)
	{
		if (open[place])
			fillRun (g, stems[place], *open[place]);
		open[place].reset();
	}

	juce::Graphics& g;
	std::array<std::optional<eventmarkers::Rect>, places> open;
	std::array<int, places> stems {};
};

constexpr size_t lanes = (size_t) StemSet::numStems;

// A pos run's place is its lane's top edge, a width run's the bottom one.
size_t edgePlace (const eventmarkers::Marker& m)
{
	const auto lane = (size_t) juce::jlimit (0, StemSet::numStems - 1, m.stem);
	const auto isWidth = m.kind == eventmarkers::Kind::widthSet || m.kind == eventmarkers::Kind::widthReset;
	return lane * 2 + (isWidth ? 1 : 0);
}
}

void EventMarkerView::drawShotRuns (juce::Graphics& g, const std::vector<double>& times, const BeatGrid& grid,
									const eventmarkers::Window& window, eventmarkers::Style style, double trackSeconds) const
{
	MergedRuns<lanes> runs (g);
	const auto& list = events->events();
	for (size_t i = 0; i < list.size() && i < times.size(); ++i)
	{
		if (! list[i].active)
			continue;
		const auto marker = eventmarkers::markerOf (list[i]);
		const auto end = eventmarkers::lengthEndSeconds (marker, grid.firstBeat, grid.bpm, trackSeconds);
		if (const auto band = eventmarkers::lengthRect (marker, times[i], end, window, style))
			runs.add ((size_t) juce::jlimit (0, StemSet::numStems - 1, marker.stem), marker.stem, *band);
	}
	runs.finish();
}

size_t EventMarkerView::pathMarkersInView (const BeatGrid& grid, const eventmarkers::Window& window, eventmarkers::Style style) const
{
	if (pathMarkers == nullptr || ! grid.isValid())
		return 0;
	size_t inView = 0;
	for (const auto& m : *pathMarkers)
		if (eventmarkers::markerRect (m, eventmarkers::eventSeconds (m, grid.firstBeat, grid.bpm), window, style))
			++inView;
	return inView;
}

void EventMarkerView::drawPathMarkers (juce::Graphics& g, const BeatGrid& grid, const eventmarkers::Window& window,
									   eventmarkers::Style style, double trackSeconds, bool lettersFit) const
{
	if (pathMarkers == nullptr || ! grid.isValid())
		return;

	// The runs first, so no band covers a marker; a path's part goes over its run a second time.
	MergedRuns<lanes * 2> runs (g), paths (g);
	for (const auto& m : *pathMarkers)
	{
		const auto start = eventmarkers::eventSeconds (m, grid.firstBeat, grid.bpm);
		const auto end = eventmarkers::lengthEndSeconds (m, grid.firstBeat, grid.bpm, trackSeconds);
		if (const auto band = eventmarkers::lengthRect (m, start, end, window, style))
			runs.add (edgePlace (m), m.stem, *band);
		if (m.pathBeats <= 0.0 || m.pathBeats >= m.lengthBeats)
			continue;
		const auto pathEnd = eventmarkers::pathEndSeconds (m, grid.firstBeat, grid.bpm, trackSeconds);
		if (const auto path = eventmarkers::lengthRect (m, start, pathEnd, window, style))
			paths.add (edgePlace (m), m.stem, *path);
	}
	runs.finish();
	paths.finish();

	const auto lettered = style == eventmarkers::Style::block && lettersFit;
	const auto laneHeight = window.height / (float) StemSet::numStems;
	g.setFont (juce::Font (juce::FontOptions (laneHeight * eventmarkers::heightShare * 0.5f * 0.85f, juce::Font::bold)));
	for (const auto& m : *pathMarkers)
	{
		const auto r = eventmarkers::markerRect (m, eventmarkers::eventSeconds (m, grid.firstBeat, grid.bpm), window, style);
		if (! r)
			continue;
		const auto rect = toJuce (*r);
		g.setColour (stemColour (m.stem));
		if (! lettered)
		{
			g.fillRect (rect);
			continue;
		}
		// Half of it lies in the neighbouring stem's lane: a hairline in the background's colour
		// sets it off from what is drawn there, its colour and letter say whose it is.
		g.fillRoundedRectangle (rect, rect.getHeight() * 0.25f);
		g.setColour (Theme::background);
		g.drawRoundedRectangle (rect, rect.getHeight() * 0.25f, 1.0f);
		g.drawText (glyphString (m.kind), rect, juce::Justification::centred, false);
	}
}

void EventMarkerView::draw (juce::Graphics& g, const BeatGrid& grid, const eventmarkers::Window& window, eventmarkers::Style style,
							double trackSeconds) const
{
	const auto lettered = style == eventmarkers::Style::block;
	const auto& times = seconds (grid);
	const auto pathsInView = pathMarkersInView (grid, window, style);
	// A path marker before the window can still run into it: no early way out while there are any.
	const auto hasPaths = pathMarkers != nullptr && ! pathMarkers->empty() && grid.isValid();
	if (times.empty() && ! hasPaths)
		return;

	const auto laneHeight = window.height / (float) StemSet::numStems;
	static const std::vector<stemevents::Event> noEvents;
	const auto& list = events == nullptr ? noEvents : events->events();
	// The limit counts the markers in view, not the track's whole list: a prepared set has 40 to
	// 120 events but a screen shows a few. Letters pile up only where many markers overlap.
	size_t inView = pathsInView;
	for (size_t i = 0; i < list.size() && i < times.size(); ++i)
		if (eventmarkers::markerRect (list[i], times[i], window, style))
			++inView;
	const auto lettersFit = lettered && inView <= eventmarkers::maxLetteredMarkers;

	if (! times.empty())
		drawShotRuns (g, times, grid, window, style, trackSeconds);
	drawPathMarkers (g, grid, window, style, trackSeconds, lettersFit);
	if (times.empty())
		return;

	const juce::Font font (juce::FontOptions (laneHeight * eventmarkers::heightShare * 0.85f, juce::Font::bold));
	g.setFont (font);

	const auto drawOne = [&] (size_t i, bool selected)
	{
		const auto& event = list[i];
		const auto r = eventmarkers::markerRect (event, times[i], window, style);
		if (! r)
			return;

		const auto rect = toJuce (*r);
		const auto colour = stemColour (event.stem);

		g.setColour (event.active ? colour : colour.withAlpha (0.3f));
		const auto rounded = lettered && (lettersFit || selected);
		if (rounded)
			g.fillRoundedRectangle (rect, rect.getHeight() * 0.25f);
		else
			g.fillRect (rect);

		if (lettered && (lettersFit || selected))
		{
			g.setColour (event.active ? Theme::background : colour.withAlpha (0.7f));
			g.drawText (glyphString (eventmarkers::kindOf (event)), rect, juce::Justification::centred, false);
		}

		if (! selected)
			return;

		g.setColour (juce::Colours::white);
		const auto outline = juce::jmax (1.0f, rect.getHeight() * 0.15f);
		if (rounded)
			g.drawRoundedRectangle (rect.expanded (1.0f), rect.getHeight() * 0.25f, outline);
		else
			g.drawRect (rect.expanded (1.0f), juce::jmax (1.0f, outline * 0.5f));
	};

	for (size_t i = 0; i < list.size() && i < times.size(); ++i)
		if ((int) i != selectedEvent)
			drawOne (i, false);

	if (selectedEvent >= 0 && (size_t) selectedEvent < list.size() && (size_t) selectedEvent < times.size())
		drawOne ((size_t) selectedEvent, true);
}
