// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "EventMarkers.h"
#include "OverviewGesture.h"
#include "StemThumbnails.h"
#include "Theme.h"
#include "TwoDeckFixture.h"
#include "Waveforms.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <vector>

// What a finger does on the two waveforms. The rolling waveform shows a
// marker per planned event in its stem's lane; a tap on one selects it and
// leaves the playhead where it is, a drag scrubs. The overview has no
// markers: a tap jumps, only a deliberate drag sets a loop.
namespace
{
constexpr int waveWidth = 756, waveHeight = 113;          // the rig's rolling waveform
constexpr int overviewWidth = 756, overviewHeight = 44;   // the rig's overview: 6 % of the view
constexpr double bpm = 120.0;                             // a beat is 0.5 s; the noise is 3 s long
constexpr int markedStem = 2;
constexpr double markedBeat = 3.0;                        // 1.5 s

juce::MouseEvent mouseAt (juce::Component& component, juce::Point<float> where, juce::Point<float> downAt)
{
	const auto now = juce::Time::getCurrentTime();
	return { juce::Desktop::getInstance().getMainMouseSource(), where, juce::ModifierKeys::leftButtonModifier,
			 juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, &component, &component, now, downAt, now, 1,
			 where != downAt };
}

// Where the two pictures differ, as the bounding box of the differing pixels.
juce::Rectangle<int> differenceBounds (const juce::Image& a, const juce::Image& b)
{
	const juce::Image::BitmapData first (a, juce::Image::BitmapData::readOnly), second (b, juce::Image::BitmapData::readOnly);
	juce::Rectangle<int> bounds;
	for (int y = 0; y < a.getHeight(); ++y)
		for (int x = 0; x < a.getWidth(); ++x)
			if (first.getPixelColour (x, y) != second.getPixelColour (x, y))
				bounds = bounds.getUnion ({ x, y, 1, 1 });
	return bounds;
}

class RollingMarkers : public twodeck::TwoDeckSpatial
{
protected:
	void SetUp() override
	{
		TwoDeckSpatial::SetUp();
		player.setBeatGrid ({ bpm, 0.0 });
		wave.setLookAndFeel (&look);
		wave.setSize (waveWidth, waveHeight);
		stemevents::Event event;
		event.stem = markedStem;
		event.beat = markedBeat;
		ASSERT_EQ (list.add (event), stemevents::EventList::Add::added);
		player.jumpTo (1.0);   // on a beat: the marker half a second right of the playhead
	}

	void TearDown() override
	{
		wave.setLookAndFeel (nullptr);
		TwoDeckSpatial::TearDown();
	}

	void press (juce::Point<float> at) { wave.mouseDown (mouseAt (wave, at, at)); }
	void dragTo (juce::Point<float> from, juce::Point<float> to) { wave.mouseDrag (mouseAt (wave, to, from)); }
	void release (juce::Point<float> from, juce::Point<float> to) { wave.mouseUp (mouseAt (wave, to, from)); }

	void tap (juce::Point<float> where)
	{
		press (where);
		release (where, where);
	}

	eventmarkers::Rect rectOf (const stemevents::Event& event) const
	{
		const auto rect = eventmarkers::markerRect (event, event.beat * 60.0 / bpm, wave.markerWindow());
		EXPECT_TRUE (rect.has_value()) << "the marker is in view";
		return rect.value_or (eventmarkers::Rect { 0.0f, 0.0f, 0.0f, 0.0f });
	}

	eventmarkers::Rect markerRect() const { return rectOf (list.events().front()); }

	// The translucent band of the event's run (from its time, its bars long, cut at the track's end).
	juce::Rectangle<int> runPlace (const stemevents::Event& event) const
	{
		const auto marker = eventmarkers::markerOf (event);
		const auto start = eventmarkers::eventSeconds (marker, 0.0, player.getBeatGrid().bpm);
		const auto end = eventmarkers::lengthEndSeconds (marker, 0.0, player.getBeatGrid().bpm, player.getLength());
		const auto band = eventmarkers::lengthRect (marker, start, end, wave.markerWindow());
		if (! band)
			return {};
		return juce::Rectangle<float> (band->x, band->y, band->w, band->h).getSmallestIntegerContainer();
	}

	juce::Point<float> markerCentre() const
	{
		const auto r = markerRect();
		return { r.x + r.w * 0.5f, r.y + r.h * 0.5f };
	}

	juce::Image snapshot() { return wave.createComponentSnapshot (wave.getLocalBounds()); }

	juce::ScopedJuceInitialiser_GUI juceInitialiser;
	DJLookAndFeel look;
	juce::AudioThumbnailCache thumbCache { 4 };
	StemThumbnails thumbnails { formats, thumbCache };
	ScrollingWaveform wave { player, thumbnails, 0 };
	stemevents::EventList list;
	std::vector<int> tapped;
};
}

TEST_F (RollingMarkers, TheMarkerStandsAtItsTimeInItsLane)
{
	const auto centre = markerCentre();
	const auto pixelsPerSecond = 1.0f / (float) wave.markerWindow().secondsPerPixel;
	EXPECT_NEAR (centre.x, (float) waveWidth * 0.5f + 0.5f * pixelsPerSecond, 1.0f) << "half a second after the playhead";
	const auto lane = (float) waveHeight / (float) StemSet::numStems;
	EXPECT_GT (centre.y, lane * (float) markedStem);
	EXPECT_LT (centre.y, lane * (float) (markedStem + 1));
}

TEST_F (RollingMarkers, AMarkerTapSelectsAndDoesNotScrub)
{
	wave.setEvents (&list, -1);
	wave.onMarkerTapped = [&] (int index) { tapped.push_back (index); };
	const auto before = player.getPosition();

	tap (markerCentre());

	EXPECT_EQ (tapped, std::vector<int> { 0 });
	EXPECT_DOUBLE_EQ (player.getPosition(), before);
	EXPECT_FALSE (player.hasLoop());
}

// A finger wobbles: within a fingertip it is still a tap, and the view holds still.
TEST_F (RollingMarkers, AWobbleOnAMarkerIsStillATap)
{
	wave.setEvents (&list, -1);
	wave.onMarkerTapped = [&] (int index) { tapped.push_back (index); };
	const auto before = player.getPosition();
	const auto from = markerCentre();
	const auto wobble = from + juce::Point<float> (3.0f, -2.0f);

	press (from);
	dragTo (from, wobble);
	EXPECT_DOUBLE_EQ (player.getPosition(), before) << "no scrub while it is a tap";
	release (from, wobble);

	EXPECT_EQ (tapped, std::vector<int> { 0 });
	EXPECT_DOUBLE_EQ (player.getPosition(), before);
}

// A drag that began on a marker scrubs like any other and selects nothing.
TEST_F (RollingMarkers, ADragThatBeganOnAMarkerScrubs)
{
	wave.setEvents (&list, -1);
	wave.onMarkerTapped = [&] (int index) { tapped.push_back (index); };
	const auto before = player.getPosition();
	const auto from = markerCentre();
	const auto to = from + juce::Point<float> (60.0f, 0.0f);

	press (from);
	dragTo (from, to);
	release (from, to);

	EXPECT_TRUE (tapped.empty());
	EXPECT_NEAR (player.getPosition(), before - 60.0 * wave.markerWindow().secondsPerPixel, 0.02)
		<< "the track follows the finger";
}

// The rolling waveform has no tap action of its own: a tap beside the markers does nothing.
TEST_F (RollingMarkers, ATapElsewhereDoesNothing)
{
	wave.setEvents (&list, -1);
	wave.onMarkerTapped = [&] (int index) { tapped.push_back (index); };
	const auto before = player.getPosition();

	tap ({ (float) waveWidth * 0.1f, 5.0f });

	EXPECT_TRUE (tapped.empty());
	EXPECT_DOUBLE_EQ (player.getPosition(), before);
	EXPECT_FALSE (player.hasLoop());
}

TEST_F (RollingMarkers, WithoutAListNothingIsHit)
{
	wave.setEvents (nullptr, -1);
	wave.onMarkerTapped = [&] (int index) { tapped.push_back (index); };
	tap (markerCentre());
	EXPECT_TRUE (tapped.empty());
}

// Out of view, a marker is neither drawn nor hit; nothing is pushed to the edge.
TEST_F (RollingMarkers, AMarkerOutOfViewIsNotDrawnNorHit)
{
	stemevents::EventList far;
	stemevents::Event event;
	event.stem = markedStem;
	event.beat = 40.0;   // 20 s: far beyond the view
	ASSERT_EQ (far.add (event), stemevents::EventList::Add::added);
	ASSERT_FALSE (eventmarkers::markerRect (event, 20.0, wave.markerWindow()).has_value());

	wave.setEvents (nullptr, -1);
	const auto none = snapshot();
	wave.setEvents (&far, -1);
	EXPECT_TRUE (differenceBounds (none, snapshot()).isEmpty());

	wave.onMarkerTapped = [&] (int index) { tapped.push_back (index); };
	const auto lane = (float) waveHeight / (float) StemSet::numStems;
	tap ({ (float) waveWidth - 2.0f, lane * ((float) markedStem + 0.5f) });
	EXPECT_TRUE (tapped.empty());
}

// A page test must paint: each state is a picture, and each differs from the
// last in the marker's place only.
TEST_F (RollingMarkers, PaintsEveryState)
{
	wave.setEvents (nullptr, -1);
	const auto none = snapshot();

	wave.setEvents (&list, -1);
	const auto normal = snapshot();

	wave.setEvents (&list, 0);
	const auto selected = snapshot();

	ASSERT_TRUE (list.setActive (0, false));
	wave.setEvents (&list, -1);
	const auto inactive = snapshot();

	const auto r = markerRect();
	// The marker's place, and for an active event the translucent band of its run (2026-11-29);
	// an inactive event runs nothing.
	const auto place = juce::Rectangle<float> (r.x, r.y, r.w, r.h).expanded (6.0f).getSmallestIntegerContainer();
	const auto withRun = place.getUnion (runPlace (list.events().front()));

	for (const auto* shot : { &normal, &selected, &inactive })
	{
		const auto changed = differenceBounds (none, *shot);
		const auto allowed = shot == &inactive ? place : withRun;
		EXPECT_FALSE (changed.isEmpty());
		EXPECT_TRUE (allowed.contains (changed)) << changed.toString() << " outside " << allowed.toString();
	}

	EXPECT_FALSE (differenceBounds (normal, selected).isEmpty());
	EXPECT_FALSE (differenceBounds (normal, inactive).isEmpty());
	EXPECT_FALSE (differenceBounds (selected, inactive).isEmpty());

	// In the stem's colour, and the inactive one dimmer than the active.
	const auto stemColour = Theme::stem (markedStem);
	const auto centre = markerCentre();
	const auto activePixel = normal.getPixelAt ((int) r.x + 2, (int) centre.y);
	const auto dimPixel = inactive.getPixelAt ((int) r.x + 2, (int) centre.y);
	EXPECT_NEAR (activePixel.getRed(), stemColour.getRed(), 24);
	EXPECT_LT (dimPixel.getBrightness(), activePixel.getBrightness());
}

namespace
{
constexpr int denseCount = stemevents::maxEvents;

// 512 events in the track's first 6 beats: one lane, or round the four.
void fillDense (stemevents::EventList& list, bool oneLane)
{
	for (int i = 0; i < denseCount; ++i)
	{
		stemevents::Event event;
		event.stem = oneLane ? 1 : i % StemSet::numStems;
		event.beat = 0.01 * i + (oneLane ? 0.0 : 0.002 * (i % StemSet::numStems));
		ASSERT_EQ (list.add (event), stemevents::EventList::Add::added);
	}
}
}

// A long list is no reason to drop the letters of the few markers in view: the limit counts
// what is on screen, not the track's whole list (a prepared set has 40 to 120 events).
TEST_F (RollingMarkers, LettersStayWhenOnlyAFewMarkersAreInView)
{
	wave.setEvents (&list, -1);
	const auto alone = snapshot();   // the one marker of SetUp, in view, with its letter

	stemevents::Event far;
	far.stem = 1;
	for (int i = 0; i < 100; ++i)
	{
		far.beat = 400.0 + 4.0 * i;   // far beyond the 3 s noise, out of view
		list.add (far);
	}
	ASSERT_GT (list.events().size(), eventmarkers::maxLetteredMarkers);
	wave.setEvents (&list, -1);
	EXPECT_TRUE (differenceBounds (alone, snapshot()).isEmpty()) << "the marker in view is drawn as it is with a short list";
}

// Paint cost: the rolling waveform repaints on every deck tick. 512 markers
// must not cost a text layout or an allocation each; the mean of 20 paints
// stays far under what that would take (~1 ms per 100 text layouts and more).
TEST_F (RollingMarkers, PaintsADenseLaneInTime)
{
	constexpr double generousBoundMs = 4.0;   // on top of a paint without markers
	const auto meanPaintMs = [&]
	{
		snapshot();
		const auto start = juce::Time::getMillisecondCounterHiRes();
		for (int i = 0; i < 20; ++i)
			snapshot();
		return (juce::Time::getMillisecondCounterHiRes() - start) / 20.0;
	};
	wave.setEvents (nullptr, -1);
	const auto baselineMs = meanPaintMs();
	std::cout << "[ INFO     ] no markers: mean paint " << baselineMs << " ms\n";
	for (const bool oneLane : { true, false })
	{
		list = {};
		fillDense (list, oneLane);
		ASSERT_EQ ((int) list.events().size(), denseCount);
		const int selected = 7;
		wave.setEvents (&list, selected);
		const auto meanMs = meanPaintMs() - baselineMs;
		std::cout << "[ INFO     ] " << (oneLane ? "one lane" : "four lanes") << ": extra paint " << meanMs << " ms\n";
		EXPECT_LT (meanMs, generousBoundMs) << (oneLane ? "one lane" : "four lanes");

		// Letter-less markers still render in their stem's colour; the selected one is outlined.
		const auto image = snapshot();
		const auto other = rectOf (list.events()[300]);
		const auto stemColour = Theme::stem (list.events()[300].stem);
		const auto fill = image.getPixelAt ((int) (other.x + other.w * 0.5f), (int) (other.y + other.h * 0.5f));
		EXPECT_NEAR (fill.getRed(), stemColour.getRed(), 24);
		EXPECT_NEAR (fill.getBlue(), stemColour.getBlue(), 24);

		const auto picked = rectOf (list.events()[(size_t) selected]);
		const auto outline = image.getPixelAt ((int) (picked.x - 1.0f), (int) (picked.y + picked.h * 0.5f));
		EXPECT_GT (outline.getRed(), 200);
		EXPECT_GT (outline.getGreen(), 200);
		EXPECT_GT (outline.getBlue(), 200);
	}
}

// The same rule for an .a3mkv's markers: 512 of them on screen (256 pos, 256 width, with paths).
// Both tables full beside 512 shots (1536 markers) measured 5.5 ms here: the cost is a fill per
// marker, as for the shots, not a text layout or an allocation.
TEST_F (RollingMarkers, PaintsDensePathMarkersInTime)
{
	constexpr double generousBoundMs = 4.0;
	const auto meanPaintMs = [&]
	{
		snapshot();
		const auto start = juce::Time::getMillisecondCounterHiRes();
		for (int i = 0; i < 20; ++i)
			snapshot();
		return (juce::Time::getMillisecondCounterHiRes() - start) / 20.0;
	};
	wave.setEvents (nullptr, -1);
	const auto baselineMs = meanPaintMs();

	auto positions = std::make_unique<a3tadapter::PositionTable>();
	auto widths = std::make_unique<a3tadapter::WidthTable>();
	const a3tadapter::PathPoint posPath[] = { { 1.0, 90.0f, 0.0f } };
	const a3tadapter::WidthPoint widthPath[] = { { 1.0, 20.0f } };
	for (int i = 0; i < denseCount / 2; ++i)
	{
		a3tadapter::PositionEvent pos;
		pos.stem = i % StemSet::numStems;
		pos.beat = 0.01 * i;
		pos.reset = i % 3 == 0;
		positions->add (pos, posPath, pos.reset ? 0 : 1);
		a3tadapter::WidthEvent width;
		width.stem = pos.stem;
		width.beat = pos.beat + 0.005;
		width.reset = i % 3 == 1;
		widths->add (width, widthPath, width.reset ? 0 : 1);
	}
	const auto markers = eventmarkers::markersFrom ({}, *positions, *widths);
	ASSERT_EQ ((int) markers.size(), denseCount);
	wave.setPathMarkers (&markers);
	const auto meanMs = meanPaintMs() - baselineMs;
	std::cout << "[ INFO     ] 512 pos/width: extra paint " << meanMs << " ms\n";
	EXPECT_LT (meanMs, generousBoundMs);
}

TEST_F (RollingMarkers, TheSecondsFollowTheGrid)
{
	wave.setEvents (&list, -1);
	const auto before = markerRect();
	snapshot();
	player.setBeatGrid ({ 60.0, 0.0 });   // a beat is 1 s: the event at beat 3 moves from 1.5 s to 3 s
	const auto none = [&] { wave.setEvents (nullptr, -1); return snapshot(); }();
	wave.setEvents (&list, -1);
	const auto moved = snapshot();
	const auto r = eventmarkers::markerRect (list.events().front(), 3.0, wave.markerWindow());
	ASSERT_TRUE (r.has_value());
	EXPECT_GT (r->x, before.x);
	EXPECT_FALSE (differenceBounds (none, moved).isEmpty());
	const auto place = juce::Rectangle<float> (r->x, r->y, r->w, r->h).expanded (6.0f).getSmallestIntegerContainer();
	EXPECT_TRUE (place.getUnion (runPlace (list.events().front())).contains (differenceBounds (none, moved)));
}

//==============================================================================
// An .a3mkv's position and width changes (2026-11-29): half-height markers on the lane's top
// edge (P, P-) and bottom edge (W, W-), each with the translucent band of how long it runs.
// Only to look at: the deck selects shots alone.
namespace
{
constexpr int pathStem = 1;
constexpr double pathBeat = 2.5;   // 1.25 s
constexpr double pathResetBeat = 5.0;   // 2.5 s

std::vector<eventmarkers::Marker> pathMarkers (int stem = pathStem)
{
	auto positions = std::make_unique<a3tadapter::PositionTable>();
	auto widths = std::make_unique<a3tadapter::WidthTable>();
	a3tadapter::PositionEvent pos;
	pos.stem = stem;
	pos.beat = pathBeat;
	positions->add (pos, nullptr, 0);
	pos.beat = pathResetBeat;
	pos.reset = true;
	positions->add (pos, nullptr, 0);
	a3tadapter::WidthEvent width;
	width.stem = stem;
	width.beat = pathBeat;
	widths->add (width, nullptr, 0);
	return eventmarkers::markersFrom ({}, *positions, *widths);
}

const eventmarkers::Marker& firstOf (const std::vector<eventmarkers::Marker>& markers, eventmarkers::Kind kind)
{
	return *std::find_if (markers.begin(), markers.end(), [kind] (const eventmarkers::Marker& m) { return m.kind == kind; });
}

// How far a pixel went from `base` towards `full`: 0 untouched, 1 covered.
float coverage (juce::Colour pixel, juce::Colour base, juce::Colour full)
{
	const int channels[3][3] = { { pixel.getRed(), base.getRed(), full.getRed() },
								 { pixel.getGreen(), base.getGreen(), full.getGreen() },
								 { pixel.getBlue(), base.getBlue(), full.getBlue() } };
	int best = 0;
	for (int c = 1; c < 3; ++c)
		if (std::abs (channels[c][2] - channels[c][1]) > std::abs (channels[best][2] - channels[best][1]))
			best = c;
	const auto& [p, b, f] = channels[best];
	return f == b ? 0.0f : (float) (p - b) / (float) (f - b);
}
}

TEST_F (RollingMarkers, RollingWaveformDrawsPosAndWidthMarkers)
{
	const auto markers = pathMarkers();
	wave.setPathMarkers (nullptr);
	const auto none = snapshot();
	wave.setPathMarkers (&markers);
	const auto shown = snapshot();

	const auto lane = (float) waveHeight / (float) StemSet::numStems;
	const auto colour = Theme::stem (pathStem);
	const auto window = wave.markerWindow();
	const auto seconds = pathBeat * 60.0 / bpm;
	const auto pos = eventmarkers::markerRect (firstOf (markers, eventmarkers::Kind::posSet), seconds, window);
	const auto wide = eventmarkers::markerRect (firstOf (markers, eventmarkers::Kind::widthSet), seconds, window);
	ASSERT_TRUE (pos && wide);

	// The stem's lane, and half a marker beyond each of its edges (they straddle them); the
	// outline's half stroke and its smoothing reach up to two pixels further.
	const auto changed = differenceBounds (none, shown);
	ASSERT_FALSE (changed.isEmpty());
	EXPECT_GE ((float) changed.getY(), pos->y - 2.0f);
	EXPECT_LE ((float) changed.getBottom(), wide->y + wide->h + 2.0f) << "only at the stem's lane";
	EXPECT_LT (pos->y, lane * (float) pathStem);
	EXPECT_GT (pos->y + pos->h, lane * (float) pathStem) << "the pos marker across the lane's top edge";
	EXPECT_LT (wide->y, lane * (float) (pathStem + 1));
	EXPECT_GT (wide->y + wide->h, lane * (float) (pathStem + 1)) << "the width marker across its bottom edge";
	for (const auto& r : { *pos, *wide })
	{
		const auto fill = shown.getPixelAt ((int) r.x + 2, (int) (r.y + r.h * 0.5f));
		EXPECT_NEAR (fill.getRed(), colour.getRed(), 24);
		EXPECT_NEAR (fill.getGreen(), colour.getGreen(), 24);
		EXPECT_NEAR (fill.getBlue(), colour.getBlue(), 24);
	}
	// The lane's middle at their time stays free for a shot.
	const auto middle = juce::Point<int> ((int) (pos->x + pos->w * 0.5f), (int) (lane * ((float) pathStem + 0.5f)));
	EXPECT_EQ (shown.getPixelAt (middle.x, middle.y), none.getPixelAt (middle.x, middle.y));
}

// A pos or width marker is not selectable: a tap on it does nothing, a shot is selected as before.
TEST_F (RollingMarkers, ShotSelectionUnchanged)
{
	const auto onShotsLane = pathMarkers (markedStem);
	auto markers = pathMarkers();
	markers.insert (markers.end(), onShotsLane.begin(), onShotsLane.end());
	wave.setEvents (&list, -1);
	wave.setPathMarkers (&markers);
	wave.onMarkerTapped = [&] (int index) { tapped.push_back (index); };
	const auto before = player.getPosition();

	const auto pos = eventmarkers::markerRect (firstOf (markers, eventmarkers::Kind::posSet), pathBeat * 60.0 / bpm, wave.markerWindow());
	ASSERT_TRUE (pos);
	tap ({ pos->x + pos->w * 0.5f, pos->y + pos->h * 0.5f });
	EXPECT_TRUE (tapped.empty()) << "a pos marker is not hit";
	EXPECT_DOUBLE_EQ (player.getPosition(), before);

	tap (markerCentre());
	EXPECT_EQ (tapped, std::vector<int> { 0 }) << "the shot, as without them";
}

// A shot on the same beat is drawn over a pos or width marker, and the half of it outside the
// lane stays visible (2026-11-29, the maintainer: they straddle the lane edge).
TEST_F (RollingMarkers, APosMarkerStaysVisibleBesideAShot)
{
	auto positions = std::make_unique<a3tadapter::PositionTable>();
	auto widths = std::make_unique<a3tadapter::WidthTable>();
	a3tadapter::PositionEvent pos;
	pos.stem = markedStem;
	pos.beat = markedBeat;
	positions->add (pos, nullptr, 0);
	a3tadapter::WidthEvent width;
	width.stem = markedStem;
	width.beat = markedBeat;
	widths->add (width, nullptr, 0);
	const auto markers = eventmarkers::markersFrom ({}, *positions, *widths);
	wave.setEvents (&list, -1);
	wave.setPathMarkers (&markers);
	const auto shown = snapshot();

	const auto colour = Theme::stem (markedStem);
	const auto seconds = markedBeat * 60.0 / bpm;
	const auto shotRect = markerRect();
	for (const auto kind : { eventmarkers::Kind::posSet, eventmarkers::Kind::widthSet })
	{
		const auto r = eventmarkers::markerRect (firstOf (markers, kind), seconds, wave.markerWindow());
		ASSERT_TRUE (r);
		// Halfway between the marker's outer edge and the shot's.
		const auto y = kind == eventmarkers::Kind::posSet ? (r->y + shotRect.y) * 0.5f
														  : (r->y + r->h + shotRect.y + shotRect.h) * 0.5f;
		const auto pixel = shown.getPixelAt ((int) r->x + 2, (int) y);   // beside the letter
		EXPECT_NEAR (pixel.getRed(), colour.getRed(), 24) << (int) kind;
		EXPECT_NEAR (pixel.getGreen(), colour.getGreen(), 24) << (int) kind;
		EXPECT_NEAR (pixel.getBlue(), colour.getBlue(), 24) << (int) kind;
	}
}

TEST_F (RollingMarkers, NoGridDrawsNothing)
{
	const auto markers = pathMarkers();
	player.setBeatGrid ({});
	wave.setPathMarkers (nullptr);
	const auto none = snapshot();
	wave.setPathMarkers (&markers);
	EXPECT_TRUE (differenceBounds (none, snapshot()).isEmpty());
}

// A run shows as a translucent band in the stem's colour from the marker on, under the marker:
// no brackets or handles at its ends, not the loop's colour, the waveform still seen through it.
TEST_F (RollingMarkers, BarIsTransparentAndNotALoop)
{
	wave.setEvents (nullptr, -1);
	const auto none = snapshot();
	wave.setEvents (&list, -1);
	const auto shown = snapshot();

	const auto band = runPlace (list.events().front());
	ASSERT_FALSE (band.isEmpty()) << "an active shot shows its run";
	const auto r = markerRect();
	EXPECT_NEAR ((float) band.getX(), r.x + r.w * 0.5f, 1.5f) << "it starts at the marker";
	const auto y = band.getCentreY();
	const auto x = (int) (r.x + r.w) + 10;   // right of the marker block
	ASSERT_LT (x, band.getRight() - 2);
	const auto pixel = shown.getPixelAt (x, y);
	const auto base = none.getPixelAt (x, y);
	const auto alpha = coverage (pixel, base, Theme::stem (markedStem));
	EXPECT_GT (alpha, 0.1f) << "visible";
	EXPECT_LT (alpha, 0.6f) << "translucent";
	EXPECT_LT (coverage (pixel, base, Theme::loop), 0.6f) << "not the loop's colour";

	// Nothing at its end but the band: no handle reaching above or below it.
	const auto endX = band.getRight() - 1;
	for (const auto row : { band.getY() - 2, band.getBottom() + 1 })
		EXPECT_EQ (shown.getPixelAt (endX, row), none.getPixelAt (endX, row)) << row;

	// The marker block itself covers the band: drawn on top.
	const auto underMarker = shown.getPixelAt ((int) r.x + 2, y);
	EXPECT_NEAR (underMarker.getRed(), Theme::stem (markedStem).getRed(), 24);
}

//==============================================================================
namespace
{
class OverviewTaps : public twodeck::TwoDeckSpatial
{
protected:
	void SetUp() override
	{
		TwoDeckSpatial::SetUp();
		player.setBeatGrid ({ bpm, 0.0 });
		overview.setLookAndFeel (&look);
		overview.setSize (overviewWidth, overviewHeight);
	}

	void TearDown() override
	{
		overview.setLookAndFeel (nullptr);
		TwoDeckSpatial::TearDown();
	}

	void gesture (float fromX, float toX)
	{
		const juce::Point<float> from { fromX, 5.0f }, to { toX, 5.0f };
		overview.mouseDown (mouseAt (overview, from, from));
		overview.mouseDrag (mouseAt (overview, to, from));
		overview.mouseUp (mouseAt (overview, to, from));
	}

	juce::ScopedJuceInitialiser_GUI juceInitialiser;
	DJLookAndFeel look;
	juce::AudioThumbnailCache thumbCache { 4 };
	StemThumbnails thumbnails { formats, thumbCache };
	OverviewWaveform overview { player, thumbnails };
	stemevents::EventList list;
};
}

TEST_F (OverviewTaps, ATapJumps)
{
	gesture ((float) overviewWidth * 0.5f, (float) overviewWidth * 0.5f);   // 1.5 s, on a beat
	EXPECT_NEAR (player.getPosition(), 1.5, 0.01);
	EXPECT_FALSE (player.hasLoop());
}

// A finger's jitter on the touch screen is a tap: it jumps and sets no loop.
TEST_F (OverviewTaps, AJitteryTapSetsNoLoop)
{
	gesture ((float) overviewWidth * 0.5f, (float) overviewWidth * 0.5f + 8.0f);
	EXPECT_FALSE (player.hasLoop());
	EXPECT_NEAR (player.getPosition(), 1.5, 0.01) << "QUANTIZE: the release lands on the beat at 1.5 s";
}

TEST_F (OverviewTaps, ADeliberateDragSetsALoop)
{
	const auto from = (float) overviewWidth * 0.25f;
	gesture (from, from + (float) overviewWidth * overviewgesture::loopShare * 4.0f);
	EXPECT_TRUE (player.hasLoop());
}

// The events are on the overview too -- to look at, in their stems' lanes --
// but only the rolling waveform takes a finger: a tap on one jumps.
TEST_F (OverviewTaps, ShowsTheMarkersAndAFingerOnOneJumps)
{
	stemevents::Event event;
	event.stem = markedStem;
	event.beat = markedBeat;
	ASSERT_EQ (list.add (event), stemevents::EventList::Add::added);

	overview.setEvents (nullptr, -1);
	const auto none = overview.createComponentSnapshot (overview.getLocalBounds());
	overview.setEvents (&list, -1);
	const auto shown = overview.createComponentSnapshot (overview.getLocalBounds());

	const auto changed = differenceBounds (none, shown);
	ASSERT_FALSE (changed.isEmpty()) << "a marker is drawn";
	const auto laneHeight = overviewHeight / StemSet::numStems;
	EXPECT_GE (changed.getY(), laneHeight * markedStem);
	EXPECT_LE (changed.getBottom(), laneHeight * (markedStem + 1));
	const auto expectedX = (float) (markedBeat * 60.0 / bpm / player.getLength()) * (float) overviewWidth;
	// The bar is centred on its time; its run's thin line goes on to the right (2026-11-29).
	EXPECT_NEAR ((float) changed.getX(), expectedX, 8.0f);

	const juce::Point<float> where { expectedX, (float) laneHeight * ((float) markedStem + 0.5f) };
	overview.mouseDown (mouseAt (overview, where, where));
	overview.mouseUp (mouseAt (overview, where, where));
	EXPECT_NEAR (player.getPosition(), markedBeat * 60.0 / bpm, 0.3) << "a tap on a marker is a tap on the track";
}

TEST_F (OverviewTaps, OverviewDrawsThemAsBars)
{
	const auto markers = pathMarkers();
	overview.setPathMarkers (nullptr);
	const auto none = overview.createComponentSnapshot (overview.getLocalBounds());
	overview.setPathMarkers (&markers);
	const auto shown = overview.createComponentSnapshot (overview.getLocalBounds());

	const auto changed = differenceBounds (none, shown);
	ASSERT_FALSE (changed.isEmpty()) << "they are drawn";
	const auto laneHeight = overviewHeight / StemSet::numStems;
	const auto halfMarker = laneHeight / 2;   // a straddling marker reaches less than this past an edge
	EXPECT_GE (changed.getY(), laneHeight * pathStem - halfMarker);
	EXPECT_LE (changed.getBottom(), laneHeight * (pathStem + 1) + halfMarker);

	// A thin bar on each edge at the event's time; between them the lane is untouched.
	const auto x = (int) ((pathBeat * 60.0 / bpm / player.getLength()) * overviewWidth);
	const auto top = laneHeight * pathStem;
	EXPECT_NE (shown.getPixelAt (x, top), none.getPixelAt (x, top));
	EXPECT_NE (shown.getPixelAt (x, top + laneHeight - 1), none.getPixelAt (x, top + laneHeight - 1));
	EXPECT_EQ (shown.getPixelAt (x, top + laneHeight / 2), none.getPixelAt (x, top + laneHeight / 2));
	EXPECT_EQ (shown.getPixelAt (x + 8, top + 3), none.getPixelAt (x + 8, top + 3)) << "a bar, not a block";
}
