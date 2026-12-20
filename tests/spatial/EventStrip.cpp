// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "A3mkvFixture.h"
#include "DeckEditor.h"
#include "EditorActions.h"
#include "EventMarkers.h"
#include "EventStrip.h"
#include "KeyboardBinding.h"
#include "OneDeckAudio.h"
#include "OneDeckView.h"
#include "StemThumbnails.h"
#include "SurfaceJuce.h"
#include "SurfaceLayout.h"
#include "Theme.h"
#include "TwoDeckFixture.h"
#include "ValueFocus.h"
#include "Waveforms.h"

#include <a3t/Sidecar.h>

#include <set>
#include <string>
#include <utility>
#include <vector>

// The event strip on a real deck: a set loaded with a cached grid (120 BPM,
// a beat is 0.5 s, the noise is 3 s long), its rolling waveform, a clock the
// test turns.
namespace
{
constexpr double bpm = 120.0;
constexpr int waveWidth = 756, waveHeight = 113;   // the rig's rolling waveform

class EventStripTest : public ::testing::Test
{
protected:
	void SetUp() override
	{
		ASSERT_TRUE (folder.createDirectory().wasOk());
		formats.registerBasicFormats();
		set.name = "noise";
		for (int s = 0; s < StemDeckPlayer::numStems; ++s)
		{
			set.files[(size_t) s] = folder.getChildFile ("stem" + juce::String (s) + ".wav");
			set.stemNames[(size_t) s] = "stem" + juce::String (s);
			twodeck::writeNoiseStem (set.files[(size_t) s], 41 + s);
		}
		cache.store (set, { bpm, 0.0 });
		audio.prepareToPlay (twodeck::block, twodeck::rate);
		ASSERT_EQ (host().load (set), juce::String());
		ASSERT_TRUE (host().hasGrid());

		wave.setLookAndFeel (&look);
		wave.setSize (waveWidth, waveHeight);
		strip.secondsNow = [this] { return clock; };
		strip.showOn (wave, overview);
		strip.refresh();
	}

	void TearDown() override
	{
		wave.setLookAndFeel (nullptr);
		pool.removeAllJobs (true, 5000);
		audio.releaseResources();
	}

	~EventStripTest() override { folder.deleteRecursively(); }

	DeckHost& host() { return audio.host(); }
	const std::vector<stemevents::Event>& events() { return host().trackEvents().list().events(); }

	void addEvent (int stem, double beat)
	{
		stemevents::Event e;
		e.stem = stem;
		e.beat = beat;
		ASSERT_TRUE (host().changeEvents ([e] (stemevents::EventList& list) { return list.add (e) == stemevents::EventList::Add::added; }));
		strip.refresh();
	}

	juce::Rectangle<int> markerArea (const stemevents::Event& e)
	{
		const auto r = eventmarkers::markerRect (e, e.beat * 60.0 / bpm, wave.markerWindow());
		EXPECT_TRUE (r.has_value()) << "the marker is in view";
		const auto rect = r.value_or (eventmarkers::Rect { 0.0f, 0.0f, 0.0f, 0.0f });
		return juce::Rectangle<float> (rect.x, rect.y, rect.w, rect.h).getSmallestIntegerContainer();
	}

	juce::Image waveShot() { return wave.createComponentSnapshot (wave.getLocalBounds()); }

	juce::ScopedJuceInitialiser_GUI juceInitialiser;
	juce::File folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("stemdeck-strip", "");
	juce::AudioFormatManager formats;
	StemSet set;
	juce::ThreadPool pool;
	AnalysisCache cache { folder.getChildFile ("analysis.xml") };
	OneDeckAudio audio { formats, pool, cache };
	DJLookAndFeel look;
	juce::AudioThumbnailCache thumbCache { 4 };
	StemThumbnails thumbnails { formats, thumbCache };
	ScrollingWaveform wave { audio.host().player(), thumbnails, 0 };
	OverviewWaveform overview { audio.host().player(), thumbnails };
	EventStrip strip { audio.host(), 0, 1 };
	double clock = 100.0;
};

// Where two pictures differ, as the bounding box of the differing pixels.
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

double lumaVariance (const juce::Image& image)
{
	const juce::Image::BitmapData pixels (image, juce::Image::BitmapData::readOnly);
	double sum = 0.0, squares = 0.0;
	const auto count = (double) image.getWidth() * image.getHeight();
	for (int y = 0; y < image.getHeight(); ++y)
		for (int x = 0; x < image.getWidth(); ++x)
		{
			const auto colour = pixels.getPixelColour (x, y);
			const double luma = (colour.getRed() + colour.getGreen() + colour.getBlue()) / 3.0;
			sum += luma;
			squares += luma * luma;
		}
	const auto mean = sum / count;
	return squares / count - mean * mean;
}
}

// A beat on, then a bar back: the event moves by whole beats, stays selected
// through the new sort order, and the rolling waveform paints it where it went.
TEST_F (EventStripTest, NudgeMovesTheSelectedEvent)
{
	addEvent (2, 1.0);
	addEvent (1, 1.5);   // sorts after the moved one once it is at 2.0
	strip.select (0);
	const auto before = waveShot();
	const auto from = markerArea (events()[0]);

	strip.nudgeKey (EventStrip::Nudge::beatForward).onClick();
	ASSERT_EQ (events().size(), 2u);
	EXPECT_DOUBLE_EQ (events()[1].beat, 2.0);
	EXPECT_EQ (events()[1].stem, 2);
	EXPECT_EQ (strip.selected(), 1) << "the selection follows the event, not its old index";

	const auto changed = differenceBounds (before, waveShot());
	EXPECT_TRUE (changed.intersects (from)) << "the marker left its place";
	EXPECT_TRUE (changed.intersects (markerArea (events()[1]))) << "and stands where it went";

	strip.nudgeKey (EventStrip::Nudge::barBack).onClick();
	EXPECT_EQ (strip.selected(), 0);
	EXPECT_DOUBLE_EQ (events()[0].beat, -2.0) << "a bar is four beats; before the one is allowed";
	strip.nudgeKey (EventStrip::Nudge::barForward).onClick();
	strip.nudgeKey (EventStrip::Nudge::beatBack).onClick();
	ASSERT_GE (strip.selected(), 0);
	EXPECT_DOUBLE_EQ (events()[(size_t) strip.selected()].beat, 1.0);
	EXPECT_EQ (strip.note(), juce::String());
}

// The strip's edits are the DJ's: a prepared event nudged or switched is a hand one.
TEST_F (EventStripTest, AnEditOnTheStripMakesAPreparedEventAHandOne)
{
	stemevents::Event e;
	e.stem = 1;
	e.beat = 2.0;
	e.origin = stemevents::Origin::prepared;
	ASSERT_TRUE (host().changeEvents ([e] (stemevents::EventList& list) { return list.add (e) == stemevents::EventList::Add::added; }));
	e.stem = 2;
	ASSERT_TRUE (host().changeEvents ([e] (stemevents::EventList& list) { return list.add (e) == stemevents::EventList::Add::added; }));
	strip.refresh();

	strip.select (0);
	strip.nudgeKey (EventStrip::Nudge::beatForward).onClick();
	ASSERT_GE (strip.selected(), 0);
	EXPECT_EQ (events()[(size_t) strip.selected()].origin, stemevents::Origin::hand);

	const auto second = host().trackEvents().list().indexAt (2, 2.0);
	ASSERT_GE (second, 0);
	EXPECT_EQ (events()[(size_t) second].origin, stemevents::Origin::prepared);
	strip.select (second);
	strip.activeKey().onClick();
	EXPECT_EQ (events()[(size_t) strip.selected()].origin, stemevents::Origin::hand);
}

TEST_F (EventStripTest, ANudgeOntoATakenSlotIsRefusedAndSaysSo)
{
	addEvent (2, 1.0);
	addEvent (2, 2.0);
	strip.select (0);
	strip.nudgeKey (EventStrip::Nudge::beatForward).onClick();
	EXPECT_DOUBLE_EQ (events()[0].beat, 1.0) << "the slot is protected";
	EXPECT_DOUBLE_EQ (events()[1].beat, 2.0);
	EXPECT_EQ (strip.selected(), 0);
	EXPECT_EQ (strip.note(), juce::String ("SLOT TAKEN"));
	clock += EventStrip::refusedNoteSeconds + 0.1;
	EXPECT_EQ (strip.note(), juce::String());
}

TEST_F (EventStripTest, ActiveToggleDimsTheMarker)
{
	addEvent (1, 2.0);
	strip.select (0);
	strip.refresh();
	EXPECT_TRUE (strip.activeKey().getToggleState()) << "lit: the event plays";
	const auto lit = waveShot();

	strip.activeKey().onClick();
	EXPECT_FALSE (events()[0].active);
	EXPECT_FALSE (strip.activeKey().getToggleState());
	const auto dim = waveShot();

	const auto r = markerArea (events()[0]);
	const auto at = juce::Point<int> (r.getX() + 1, r.getCentreY());
	EXPECT_LT (dim.getPixelAt (at.x, at.y).getBrightness(), lit.getPixelAt (at.x, at.y).getBrightness());

	strip.activeKey().onClick();
	EXPECT_TRUE (events()[0].active) << "one tap back";
}

TEST_F (EventStripTest, RecKeyIsOffWithoutAGrid)
{
	host().player().setBeatGrid ({});
	strip.refresh();
	for (auto* key : { &strip.recKey(), &strip.eventsKey(), &strip.quantizeKey() })
	{
		EXPECT_FALSE (key->isEnabled()) << key->getButtonText();
		EXPECT_FALSE (key->getToggleState()) << key->getButtonText();
	}
	EXPECT_EQ (strip.note(), juce::String ("NO GRID"));
	strip.recKey().onClick();
	EXPECT_FALSE (host().isRecording());

	host().player().setBeatGrid ({ bpm, 0.0 });
	strip.refresh();
	EXPECT_TRUE (strip.recKey().isEnabled());
	EXPECT_TRUE (strip.quantizeKey().getToggleState()) << "QUANTIZE on by default, lit with a grid";
	EXPECT_TRUE (strip.eventsKey().getToggleState());
	strip.recKey().onClick();
	EXPECT_TRUE (host().isRecording());
	EXPECT_TRUE (strip.recKey().getToggleState());
	EXPECT_EQ (strip.note(), juce::String());

	host().player().setBeatGrid ({});
	strip.refresh();
	EXPECT_FALSE (host().isRecording()) << "a lost grid ends the recording";
}

TEST_F (EventStripTest, EventsAndQuantizeKeysSwitchTheDeck)
{
	strip.eventsKey().onClick();
	EXPECT_FALSE (host().spatialPorts().motion().eventsEnabled());
	EXPECT_FALSE (strip.eventsKey().getToggleState());
	strip.quantizeKey().onClick();
	EXPECT_FALSE (host().player().quantizeRequested());
	EXPECT_FALSE (strip.quantizeKey().getToggleState());

	DeckSession saved;
	host().gather (saved);
	EXPECT_FALSE (saved.eventsEnabled) << "kept in the session";
	EXPECT_FALSE (saved.quantize);
}

TEST_F (EventStripTest, NothingSelectedDisablesTheEventKeys)
{
	addEvent (0, 1.0);
	const auto eventKeys = [this]
	{
		return std::vector<juce::TextButton*> { &strip.nudgeKey (EventStrip::Nudge::barBack), &strip.nudgeKey (EventStrip::Nudge::beatBack),
												&strip.nudgeKey (EventStrip::Nudge::beatForward), &strip.nudgeKey (EventStrip::Nudge::barForward),
												&strip.activeKey(), &strip.deleteKey() };
	};
	for (auto* key : eventKeys())
		EXPECT_FALSE (key->isEnabled()) << key->getButtonText();
	strip.select (0);
	for (auto* key : eventKeys())
		EXPECT_TRUE (key->isEnabled()) << key->getButtonText();
}

// DELETE arms (lit), a second press within two seconds deletes.
TEST_F (EventStripTest, DeleteTakesTwoDeliberatePresses)
{
	addEvent (3, 1.0);
	addEvent (3, 3.0);
	strip.select (0);

	strip.deleteKey().onClick();
	EXPECT_EQ (events().size(), 2u) << "one press deletes nothing";
	EXPECT_TRUE (strip.deleteKey().getToggleState()) << "armed is lit";

	clock += 2.5;
	strip.refresh();
	EXPECT_FALSE (strip.deleteKey().getToggleState()) << "the arm lets go";
	strip.deleteKey().onClick();
	EXPECT_EQ (events().size(), 2u) << "a slow second press arms again";

	clock += 1.0;
	strip.deleteKey().onClick();
	ASSERT_EQ (events().size(), 1u);
	EXPECT_DOUBLE_EQ (events()[0].beat, 3.0) << "the selected one went";
	EXPECT_EQ (strip.selected(), -1);
	EXPECT_FALSE (strip.deleteKey().isEnabled());
}

// A tap on a marker selects it; another selection drops an armed DELETE.
TEST_F (EventStripTest, AMarkerTapSelectsAndDropsTheArm)
{
	addEvent (0, 1.0);
	addEvent (1, 4.0);
	ASSERT_NE (wave.onMarkerTapped, nullptr);
	wave.onMarkerTapped (0);
	EXPECT_EQ (strip.selected(), 0);
	strip.deleteKey().onClick();
	ASSERT_TRUE (strip.deleteKey().getToggleState());

	wave.onMarkerTapped (1);
	EXPECT_EQ (strip.selected(), 1);
	EXPECT_FALSE (strip.deleteKey().getToggleState());
	strip.deleteKey().onClick();
	EXPECT_EQ (events().size(), 2u) << "the first press on the new selection only arms";
}

// A press recorded on a taken slot keeps the old event and says so; the
// waveform is given the new list after a recording.
TEST_F (EventStripTest, ARecordedPressOnATakenSlotSaysSo)
{
	strip.recKey().onClick();
	ASSERT_TRUE (host().isRecording());
	const auto before = waveShot();

	strip.pressRecorded (1, motionlite::Shape::ping, false, 7);
	ASSERT_EQ (events().size(), 1u);
	EXPECT_EQ (strip.note(), juce::String());
	EXPECT_FALSE (differenceBounds (before, waveShot()).isEmpty()) << "the new marker is painted";

	strip.pressRecorded (1, motionlite::Shape::scat, false, 8);
	EXPECT_EQ (events().size(), 1u);
	EXPECT_EQ (events()[0].shape, motionlite::Shape::ping);
	EXPECT_EQ (strip.note(), juce::String ("SLOT TAKEN"));
}

// A press recorded into a full list (512 events) is refused and says so.
TEST_F (EventStripTest, ARecordedPressIntoAFullListSaysSo)
{
	ASSERT_TRUE (host().changeEvents ([] (stemevents::EventList& list)
	{
		for (int i = 0; i < stemevents::maxEvents; ++i)
		{
			stemevents::Event e;
			e.stem = i % StemSet::numStems;
			e.beat = 100.0 + (double) (i / StemSet::numStems);
			list.add (e);
		}
		return true;
	}));
	strip.recKey().onClick();
	strip.pressRecorded (2, motionlite::Shape::ping, false, 7);
	EXPECT_EQ ((int) events().size(), stemevents::maxEvents);
	EXPECT_EQ (strip.note(), juce::String ("LIST FULL"));
	clock += EventStrip::refusedNoteSeconds + 0.1;
	EXPECT_EQ (strip.note(), juce::String());
}

// One note at a time, the most pressing first:
// SLOT TAKEN > LIST FULL > NEWER FILE > FILE DAMAGED > NO GRID > NOT SAVED.
TEST_F (EventStripTest, NotesShowOneAtATimeInTheirOrder)
{
	const auto eventsFile = stemevents::fileFor (set.files[0]);
	const auto reload = [this]
	{
		ASSERT_EQ (host().load (set), juce::String());
		ASSERT_TRUE (host().hasGrid());
		strip.refresh();
	};

	// A newer file: the slot taken and the full list come before it.
	ASSERT_TRUE (eventsFile.replaceWithText ("{\"version\":3,\"events\":[]}"));
	reload();
	EXPECT_EQ (strip.note(), juce::String ("NEWER FILE"));
	strip.recKey().onClick();
	strip.pressRecorded (1, motionlite::Shape::ping, false, 7);
	ASSERT_EQ (events().size(), 1u) << "kept in memory";
	ASSERT_TRUE (host().changeEvents ([] (stemevents::EventList& list)
	{
		for (int i = 1; i < stemevents::maxEvents; ++i)
		{
			stemevents::Event e;
			e.stem = i % StemSet::numStems;
			e.beat = 100.0 + (double) (i / StemSet::numStems);
			list.add (e);
		}
		return true;
	}));
	ASSERT_EQ ((int) events().size(), stemevents::maxEvents);
	strip.pressRecorded (1, motionlite::Shape::scat, false, 8);   // the slot of the first press
	clock += 1.0;
	strip.pressRecorded (2, motionlite::Shape::scat, false, 9);   // a free slot, no room
	EXPECT_EQ (strip.note(), juce::String ("SLOT TAKEN"));
	clock += EventStrip::refusedNoteSeconds - 0.5;
	EXPECT_EQ (strip.note(), juce::String ("LIST FULL"));
	clock += 1.0;
	EXPECT_EQ (strip.note(), juce::String ("NEWER FILE"));
	host().player().setBeatGrid ({});
	strip.refresh();
	EXPECT_EQ (strip.note(), juce::String ("NEWER FILE")) << "before NO GRID";

	// A damaged file comes before a missing grid.
	ASSERT_TRUE (eventsFile.replaceWithText ("not json"));
	reload();
	host().player().setBeatGrid ({});
	strip.refresh();
	EXPECT_EQ (strip.note(), juce::String ("FILE DAMAGED"));

	// A file that cannot be written (a folder with something in it stands in
	// its place): NOT SAVED, after NO GRID.
	ASSERT_TRUE (eventsFile.deleteFile());
	ASSERT_TRUE (eventsFile.getChildFile ("keep").create().wasOk());
	reload();
	addEvent (0, 1.0);
	const auto until = juce::Time::getMillisecondCounter() + 10000;
	while (strip.note().isEmpty() && juce::Time::getMillisecondCounter() < until)
		juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
	EXPECT_EQ (strip.note(), juce::String ("NOT SAVED"));
	host().player().setBeatGrid ({});
	strip.refresh();
	EXPECT_EQ (strip.note(), juce::String ("NO GRID"));
}

// A page test must paint: each state a picture, each different from the last.
TEST_F (EventStripTest, StripPaintsInEveryState)
{
	juce::Component window;
	window.setSize (768, 1024);
	window.addAndMakeVisible (strip);
	strip.setLookAndFeel (&look);
	addEvent (0, 1.0);
	addEvent (0, 2.0);

	strip.setSize (756, 47);   // the rig's one-deck row
	std::vector<std::pair<std::string, juce::Image>> shots;
	const auto shoot = [&] (const char* state)
	{
		strip.refresh();
		shots.emplace_back (state, strip.createComponentSnapshot (strip.getLocalBounds()));
	};

	shoot ("plain");
	strip.select (0);
	shoot ("selected");
	strip.deleteKey().onClick();
	shoot ("delete armed");
	strip.recKey().onClick();
	shoot ("recording");
	strip.activeKey().onClick();
	shoot ("inactive");
	strip.nudgeKey (EventStrip::Nudge::beatForward).onClick();
	shoot ("slot taken");
	host().player().setBeatGrid ({});
	shoot ("no grid");

	for (size_t i = 0; i < shots.size(); ++i)
	{
		EXPECT_GT (lumaVariance (shots[i].second), 50.0) << shots[i].first;
		if (i > 0)
			EXPECT_FALSE (differenceBounds (shots[i - 1].second, shots[i].second).isEmpty())
				<< shots[i].first << " looks like " << shots[i - 1].first;
	}
	strip.setLookAndFeel (nullptr);
	window.removeChildComponent (&strip);
}

//==============================================================================
// The one-deck screen: the strip right under the rolling waveform and the
// overview under the strip (2026-11-09), in one row, on both screens (768 x
// 1024 on a3nuc1/2, 600 x 1024 on a3motionV02), touching none of the other
// parts; and a pad press while 3D REC is on is an event.
TEST_F (EventStripTest, OneDeckStripFitsBetweenTheWaveAndTheOverviewOnBothScreens)
{
	// What OneDeckComponent gives its view at 768 x 1024 and at 600 x 1024.
	for (const auto& [width, height] : { std::pair { 756, 718 }, std::pair { 592, 726 } })
	{
		OneDeckView view (audio, formats, 0);
		view.setSize (width, height);
		const auto size = std::to_string (width) + "x" + std::to_string (height);
		auto& events = view.eventStrip();
		const auto stripBounds = events.getBounds();

		EXPECT_TRUE (view.getLocalBounds().contains (stripBounds)) << size;
		const auto wave = view.waveform().getBounds();
		const auto overview = view.deckPanel().overviewWaveform().getBounds();
		EXPECT_GE (stripBounds.getY(), wave.getBottom()) << "under the rolling waveform, " << size;
		EXPECT_GE (overview.getY(), stripBounds.getBottom()) << "the overview under the strip, " << size;
		EXPECT_LT (overview.getY() - wave.getBottom(), stripBounds.getHeight() * 2) << "the strip right between them, " << size;
		EXPECT_TRUE (view.getLocalBounds().contains (overview)) << size;
		for (auto* child : view.getChildren())
		{
			if (! child->isVisible())
				continue;
			if (child != &events)
				EXPECT_FALSE (child->getBounds().intersects (stripBounds)) << size << ": " << child->getName()
																			 << " " << child->getBounds().toString();
			if (child != &view.deckPanel().overviewWaveform())
				EXPECT_FALSE (child->getBounds().intersects (overview)) << size << ": " << child->getName()
																		<< " " << child->getBounds().toString();
		}

		for (auto* key : { &events.recKey(), &events.eventsKey(), &events.quantizeKey(), &events.activeKey(), &events.deleteKey(),
						   &events.nudgeKey (EventStrip::Nudge::barBack), &events.nudgeKey (EventStrip::Nudge::barForward) })
		{
			EXPECT_GE (key->getHeight(), 40) << "a fingertip, " << size;
			EXPECT_GE (key->getWidth(), 50) << size;
			EXPECT_TRUE (events.getLocalBounds().contains (key->getBounds())) << size;
		}

		// "3D REC", not the top bar's REC (the recorder): the look narrows a
		// label to its key, and this one is never narrower than QUANTIZE's.
		view.setLookAndFeel (&look);
		auto& rec = events.recKey();
		auto& quantize = events.quantizeKey();
		EXPECT_EQ (rec.getButtonText(), juce::String ("3D REC"));
		EXPECT_GE (rec.getLookAndFeel().getTextButtonFont (rec, rec.getHeight()).getHeight(),
				   quantize.getLookAndFeel().getTextButtonFont (quantize, quantize.getHeight()).getHeight())
			<< size;
		view.setLookAndFeel (nullptr);
	}
}

TEST_F (EventStripTest, OneDeckPadPressWhileRecIsOnIsAnEvent)
{
	OneDeckView view (audio, formats, 0);
	view.setSize (756, 718);
	view.eventStrip().recKey().onClick();
	ASSERT_TRUE (host().isRecording());

	view.column (2).oneShots().press (motionlite::Shape::rise);
	ASSERT_EQ (events().size(), 1u);
	EXPECT_EQ (events()[0].stem, 2);
	EXPECT_EQ (events()[0].shape, motionlite::Shape::rise);
}

// 3D REC in pause: the playhead is brought to the place first (scrub, jump,
// jog), then a pad press puts the event right there -- on the nearest beat with
// QUANTIZE on -- instead of the next bar. Nothing plays or stays armed; the new
// marker is shown and selected, so the nudge keys move it at once. The same
// slot again is refused.
TEST_F (EventStripTest, OneDeckPadPressInPauseIsPlacedAtThePlayhead)
{
	OneDeckView view (audio, formats, 0);
	view.setSize (756, 718);
	view.eventStrip().recKey().onClick();
	ASSERT_TRUE (host().isRecording());
	ASSERT_FALSE (host().player().isPlaying());
	ASSERT_TRUE (host().player().quantize());
	host().player().setPosition (2.2 * 60.0 / bpm);   // beat 2.2, as a drag-scrub leaves it
	EXPECT_TRUE (host().placesPresses());
	const auto before = view.waveform().createComponentSnapshot (view.waveform().getLocalBounds());

	view.column (1).oneShots().press (motionlite::Shape::orbit);
	ASSERT_EQ (events().size(), 1u);
	EXPECT_EQ (events()[0].stem, 1);
	EXPECT_EQ (events()[0].shape, motionlite::Shape::orbit);
	EXPECT_DOUBLE_EQ (events()[0].beat, 2.0) << "the playhead's nearest beat, not the next bar";
	EXPECT_EQ (view.eventStrip().selected(), 0) << "selected, for the nudge keys";
	EXPECT_FALSE (differenceBounds (before, view.waveform().createComponentSnapshot (view.waveform().getLocalBounds())).isEmpty())
		<< "the new marker is painted";

	// Nothing reached the motion: play pressed and a bar line crossed, the stem
	// stays home (EVENTS off, so only a live press could move it).
	auto& motion = host().spatialPorts().motion();
	motion.setEventsEnabled (false);
	DeckSpatial::Controls settings, played;
	motion.advance ({ 2.2, bpm, 1.0, false }, 0.0, settings, played);
	motion.advance ({ 3.9, bpm, 1.0, true }, 0.0, settings, played);
	motion.advance ({ 4.1, bpm, 1.0, true }, 0.0, settings, played);
	EXPECT_EQ (motion.stemState (1), motionlite::PadState::idle) << "nothing armed, nothing running";

	view.column (1).oneShots().press (motionlite::Shape::scat);
	EXPECT_EQ (events().size(), 1u);
	EXPECT_EQ (events()[0].shape, motionlite::Shape::orbit);
	EXPECT_EQ (view.eventStrip().note(), juce::String ("SLOT TAKEN"));

	view.eventStrip().nudgeKey (EventStrip::Nudge::beatForward).onClick();
	EXPECT_DOUBLE_EQ (events()[0].beat, 3.0) << "the nudge keys work on it at once";
}

// QUANTIZE off: the exact beat the playhead stands on.
TEST_F (EventStripTest, APressInPauseWithoutQuantizeKeepsThePlayheadsExactBeat)
{
	host().player().setQuantize (false);
	strip.recKey().onClick();
	host().player().setPosition (2.2 * 60.0 / bpm);
	strip.pressRecorded (0, motionlite::Shape::ping, false, 7);
	strip.pressRecorded (1, motionlite::Shape::ping, true, 8);
	ASSERT_EQ (events().size(), 2u);
	EXPECT_NEAR (events()[0].beat, 2.2, 1e-9);
	EXPECT_NEAR (events()[1].beat, 2.2, 1e-9) << "SHIFT means nothing in pause";
}

// The strip on its own tile, as the stem columns and the deck card stand on
// theirs (2026-11-10): the panel's grey between the keys, the window's
// background around it.
TEST_F (EventStripTest, TheStripStandsOnATile)
{
	OneDeckView view (audio, formats, 0);
	view.setSize (756, 718);
	const auto shot = view.createComponentSnapshot (view.getLocalBounds());
	auto& events = view.eventStrip();
	const auto strip = events.getBounds();
	const auto between = strip.getPosition() + juce::Point<int> (events.recKey().getRight(), strip.getHeight() / 2);
	ASSERT_FALSE (events.recKey().getBounds().contains (between - strip.getPosition()));
	ASSERT_FALSE (events.eventsKey().getBounds().contains (between - strip.getPosition()));
	EXPECT_EQ (shot.getPixelAt (between.x, between.y), Theme::panel) << "between two keys: the tile";
	const juce::Point<int> above { strip.getCentreX(), strip.getY() - 1 };
	ASSERT_FALSE (strip.contains (above));
	EXPECT_NE (shot.getPixelAt (above.x, above.y), Theme::panel) << "outside the strip: no tile";
}

//==============================================================================
// While the deck stands, the clip settings show each stem's event at the
// playhead and change it in place, WYSIWYG (2026-11-13): no marker tap.

namespace
{
	stemevents::Event shotAt (int stem, double beat, motionlite::Shape shape, double lengthBars)
	{
		stemevents::Event e;
		e.stem = stem;
		e.beat = beat;
		e.shape = shape;
		e.lengthBars = lengthBars;
		e.origin = stemevents::Origin::prepared;
		return e;
	}
}

TEST_F (EventStripTest, TheClipSettingsShowTheEventAtThePlayheadWhileTheDeckStands)
{
	OneDeckView view (audio, formats, 0);
	view.setSize (756, 718);
	const auto e = shotAt (2, 1.0, motionlite::Shape::scat, 0.25);   // beats 1 to 2
	ASSERT_TRUE (host().changeEvents ([e] (stemevents::EventList& list) { return list.add (e) == stemevents::EventList::Add::added; }));
	auto& keys = view.column (2).oneShots();
	const auto quarter = juce::String::fromUTF8 ("\xc2\xbc BAR");

	for (const auto beat : { 1.0, 1.5 })   // its start, its middle
	{
		host().player().setPosition (beat * 60.0 / bpm);
		keys.refresh();
		ASSERT_TRUE (view.eventStrip().shownShot (2).has_value()) << "at beat " << beat;
		EXPECT_EQ (view.eventStrip().shownShot (2)->shape, motionlite::Shape::scat);
		EXPECT_EQ (keys.length().getText(), quarter) << "at beat " << beat;
	}
	EXPECT_FALSE (view.eventStrip().shownShot (1).has_value()) << "another stem has none";

	host().player().setPosition (2.0 * 60.0 / bpm);   // its end: the stem's own again
	keys.refresh();
	EXPECT_FALSE (view.eventStrip().shownShot (2).has_value());
	EXPECT_EQ (keys.length().getText(), juce::String ("4 BARS"));

	host().player().setPosition (1.25 * 60.0 / bpm);
	host().player().play();
	EXPECT_FALSE (view.eventStrip().shownShot (2).has_value()) << "playing: the pad defaults";
	host().player().stop();
}

TEST_F (EventStripTest, AClipSettingInPauseChangesTheEventSavesItAndRedrawsTheMarker)
{
	OneDeckView view (audio, formats, 0);
	view.setSize (756, 718);
	const auto e = shotAt (1, 2.0, motionlite::Shape::orbit, 1.0);
	ASSERT_TRUE (host().changeEvents ([e] (stemevents::EventList& list) { return list.add (e) == stemevents::EventList::Add::added; }));
	host().player().setPosition (2.0 * 60.0 / bpm);
	view.eventStrip().refresh();
	auto& keys = view.column (1).oneShots();
	keys.refresh();
	auto& motion = host().spatialPorts().motion();
	const auto lengthBefore = motion.lengthBars (1);
	const auto before = view.waveform().createComponentSnapshot (view.waveform().getLocalBounds());

	keys.lengthDown().onClick();
	keys.press (motionlite::Shape::rise);
	ASSERT_EQ (events().size(), 1u);
	EXPECT_EQ (events()[0].lengthBars, 0.5);
	EXPECT_EQ (events()[0].shape, motionlite::Shape::rise);
	EXPECT_EQ (events()[0].origin, stemevents::Origin::hand) << "edited by hand, kept from the tools";
	EXPECT_EQ (keys.length().getText(), juce::String::fromUTF8 ("\xc2\xbd BAR")) << "shown at once";
	EXPECT_EQ (motion.lengthBars (1), lengthBefore) << "the stem's default stays";
	EXPECT_FALSE (differenceBounds (before, view.waveform().createComponentSnapshot (view.waveform().getLocalBounds())).isEmpty())
		<< "the marker shows its new shape at once";

	// The next pass plays the edited event: RISE, two beats.
	DeckSpatial::Controls settings, played;
	motion.advance ({ 1.9, bpm, 1.0, true }, 0.0, settings, played);
	motion.advance ({ 2.1, bpm, 1.0, true }, 0.0, settings, played);
	EXPECT_EQ (motion.padState (1, motionlite::Shape::rise), motionlite::PadState::running);
	ASSERT_TRUE (motion.progress (1).has_value());
	EXPECT_EQ (motion.progress (1)->second, 2);
}

// An .a3mkv whose sidecar is damaged or newer still plays the file's own
// events: the strip names the sidecar, not the file.
TEST_F (EventStripTest, ASidecarAtFaultIsNamedAsTheSidecar)
{
	TempDir dir;
	a3t::A3tData data;
	data.analysis.grid = a3t::Grid {};
	data.analysis.grid->bpm = bpm;
	const auto file = makeA3mkv (dir, "Song.a3mkv", data, 1.0);
	const auto sets = StemSet::scanFolder (dir.dir, formats);
	ASSERT_EQ (sets.size(), 1u);
	const auto sidecar = a3t::sidecarFileFor (file);
	const auto shown = [&] (const juce::String& sidecarText)
	{
		sidecar.replaceWithText (sidecarText);
		EXPECT_EQ (host().load (sets[0]), juce::String());
		strip.refresh();
		return strip.note();
	};

	EXPECT_EQ (shown ("not json"), juce::String ("SIDECAR DAMAGED"));
	EXPECT_EQ (shown ("{\"version\":99,\"events\":[]}"), juce::String ("NEWER SIDECAR"));

	sidecar.deleteFile();
	patchBytes (file, "\"version\": 2", "\"version\": x");
	ASSERT_EQ (host().load (sets[0]), juce::String());
	strip.refresh();
	EXPECT_EQ (strip.note(), juce::String ("FILE DAMAGED")) << "the file itself keeps the file's words";
}

//==============================================================================
// Characterization of the strip's editing as it is (plan 11, stage 1): what
// the tests above leave open. A later shared editor core must keep these green.

namespace
{
	// Runs the message loop until `done` or a few seconds pass: the deck saves
	// on its own timer, a second after the last change.
	template <typename Condition>
	bool waitFor (Condition done, int timeoutMs = 5000)
	{
		const auto until = juce::Time::getMillisecondCounter() + (juce::uint32) timeoutMs;
		while (! done() && juce::Time::getMillisecondCounter() < until)
			juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
		return done();
	}

	juce::MemoryBlock bytesOf (const juce::File& file)
	{
		juce::MemoryBlock bytes;
		file.loadFileAsData (bytes);
		return bytes;
	}
}

TEST_F (EventStripTest, TheRecKeyTurnsTheRecordingOffAgain)
{
	strip.recKey().onClick();
	ASSERT_TRUE (host().isRecording());
	strip.recKey().onClick();
	EXPECT_FALSE (host().isRecording());
	EXPECT_FALSE (strip.recKey().getToggleState());
	strip.pressRecorded (1, motionlite::Shape::ping, false, 7);
	EXPECT_TRUE (events().empty()) << "off: a press records nothing";
	EXPECT_EQ (strip.note(), juce::String()) << "and says nothing";
}

TEST_F (EventStripTest, TheEventsAndQuantizeKeysSwitchBackOn)
{
	strip.eventsKey().onClick();
	strip.quantizeKey().onClick();
	strip.eventsKey().onClick();
	strip.quantizeKey().onClick();
	EXPECT_TRUE (host().spatialPorts().motion().eventsEnabled());
	EXPECT_TRUE (strip.eventsKey().getToggleState());
	EXPECT_TRUE (host().player().quantizeRequested());
	EXPECT_TRUE (strip.quantizeKey().getToggleState());
}

// The keys are dark then; their handlers still check, should one fire.
TEST_F (EventStripTest, TheEventKeysWithoutASelectionChangeNothing)
{
	addEvent (0, 1.0);
	addEvent (1, 2.0);
	ASSERT_EQ (strip.selected(), -1);
	for (size_t n = 0; n < 4; ++n)
		strip.nudgeKey ((EventStrip::Nudge) n).onClick();
	strip.activeKey().onClick();
	strip.deleteKey().onClick();
	strip.deleteKey().onClick();
	ASSERT_EQ (events().size(), 2u);
	EXPECT_DOUBLE_EQ (events()[0].beat, 1.0);
	EXPECT_DOUBLE_EQ (events()[1].beat, 2.0);
	EXPECT_TRUE (events()[0].active);
	EXPECT_TRUE (events()[1].active);
	EXPECT_EQ (strip.note(), juce::String());
}

// Playing, a press is placed as the live press starts it: SHIFT on the beat
// now (snapped with QUANTIZE), otherwise on the next bar; nothing is selected.
TEST_F (EventStripTest, APressWhilePlayingIsPlacedAsTheLivePressStarts)
{
	strip.recKey().onClick();
	host().player().setPosition (2.3 * 60.0 / bpm);   // no block rendered: the playhead stays at 2.3
	host().player().play();
	ASSERT_FALSE (host().placesPresses());

	strip.pressRecorded (0, motionlite::Shape::ping, true, 1);    // SHIFT, quantize on
	strip.pressRecorded (1, motionlite::Shape::ping, false, 2);   // plain
	host().player().setQuantize (false);
	strip.pressRecorded (2, motionlite::Shape::ping, true, 3);    // SHIFT, quantize off
	strip.pressRecorded (3, motionlite::Shape::ping, false, 4);   // plain, quantize off
	host().player().pause();

	ASSERT_EQ (events().size(), 4u);
	const auto beatOf = [this] (int stem)
	{
		for (const auto& e : events())
			if (e.stem == stem)
				return e.beat;
		return -100.0;
	};
	EXPECT_DOUBLE_EQ (beatOf (0), 2.0);
	EXPECT_DOUBLE_EQ (beatOf (1), 4.0);
	EXPECT_NEAR (beatOf (2), 2.3, 1e-3) << "the playhead counts in samples once playing";
	EXPECT_DOUBLE_EQ (beatOf (3), 4.0);
	EXPECT_EQ (strip.selected(), -1) << "a live press is not selected";
}

// The selection is a slot: an earlier event recorded while playing moves the
// indices, not the selection.
TEST_F (EventStripTest, ASelectionSurvivesAnEarlierRecordingWhilePlaying)
{
	addEvent (0, 8.0);
	strip.select (0);
	strip.recKey().onClick();
	host().player().setPosition (0.5 * 60.0 / bpm);
	host().player().play();
	strip.pressRecorded (1, motionlite::Shape::rise, false, 5);   // the next bar: beat 4
	host().player().pause();
	ASSERT_EQ (events().size(), 2u);
	EXPECT_DOUBLE_EQ (events()[0].beat, 4.0);
	ASSERT_EQ (strip.selected(), 1);
	EXPECT_EQ (events()[1].stem, 0);
	EXPECT_DOUBLE_EQ (events()[1].beat, 8.0);
}

TEST_F (EventStripTest, ASelectionFollowsItsSlotThroughOutsideChangesAndGoesWithIt)
{
	addEvent (2, 8.0);
	strip.select (0);
	addEvent (3, 1.0);   // sorts before it; addEvent refreshes the strip
	ASSERT_EQ (strip.selected(), 1);
	EXPECT_EQ (events()[1].stem, 2);

	ASSERT_TRUE (host().changeEvents ([] (stemevents::EventList& list) { return list.remove (list.indexAt (2, 8.0)); }));
	strip.refresh();
	EXPECT_EQ (strip.selected(), -1) << "its event is gone";
	EXPECT_FALSE (strip.activeKey().isEnabled());
	EXPECT_FALSE (strip.deleteKey().isEnabled());

	addEvent (2, 8.0);
	EXPECT_EQ (strip.selected(), -1) << "a new event on the old slot is not selected again";
}

// DELETE deletes the selected slot, wherever the sort has moved it meanwhile.
TEST_F (EventStripTest, DeleteHitsTheSelectedSlotAfterTheIndicesMoved)
{
	addEvent (1, 6.0);
	addEvent (1, 9.0);
	strip.select (0);   // (1, 6)
	strip.deleteKey().onClick();
	addEvent (0, 2.0);   // (1, 6) is index 1 now
	EXPECT_TRUE (strip.deleteKey().getToggleState()) << "the arm holds: the selection did not change";
	clock += 0.5;
	strip.deleteKey().onClick();
	ASSERT_EQ (events().size(), 2u);
	EXPECT_EQ (host().trackEvents().list().indexAt (1, 6.0), -1);
	EXPECT_GE (host().trackEvents().list().indexAt (0, 2.0), 0);
	EXPECT_GE (host().trackEvents().list().indexAt (1, 9.0), 0);
}

TEST_F (EventStripTest, ANewTrackDropsTheSelectionAndTheArm)
{
	addEvent (0, 1.0);
	strip.select (0);
	strip.deleteKey().onClick();
	ASSERT_TRUE (strip.deleteKey().getToggleState());
	ASSERT_EQ (host().load (set), juce::String());   // the same set again is a new load
	strip.refresh();
	ASSERT_EQ (events().size(), 1u) << "saved on the way out, loaded again";
	EXPECT_EQ (strip.selected(), -1);
	EXPECT_FALSE (strip.deleteKey().getToggleState());
	strip.deleteKey().onClick();
	EXPECT_EQ (events().size(), 1u);
}

// 3D REC on while the grid goes, before the next tick turns it off: the press
// finds no beat, records nothing, and the note is NO GRID.
TEST_F (EventStripTest, APressWithoutAGridRecordsNothing)
{
	strip.recKey().onClick();
	host().player().setBeatGrid ({});
	ASSERT_TRUE (host().isRecording());
	EXPECT_EQ (host().recordPress (0, motionlite::Shape::orbit, false, 1), TrackEvents::Record::noGrid);
	strip.pressRecorded (0, motionlite::Shape::orbit, true, 1);
	EXPECT_TRUE (events().empty());
	EXPECT_FALSE (host().lastRecorded().has_value());
	EXPECT_EQ (strip.note(), juce::String ("NO GRID"));
}

TEST_F (EventStripTest, TheClipSettingsEditNothingWhilePlayingNorTheSameShot)
{
	stemevents::Event e;
	e.stem = 1;
	e.beat = 2.0;
	e.lengthBars = 1.0;
	e.origin = stemevents::Origin::prepared;
	ASSERT_TRUE (host().changeEvents ([e] (stemevents::EventList& list) { return list.add (e) == stemevents::EventList::Add::added; }));
	host().player().setPosition (2.5 * 60.0 / bpm);
	auto link = strip.eventLink (1);
	ASSERT_TRUE (link.shown().has_value());
	const auto same = *link.shown();
	EXPECT_FALSE (link.edit (same)) << "nothing to change";
	EXPECT_EQ (events()[0].origin, stemevents::Origin::prepared);

	auto other = same;
	other.shape = motionlite::Shape::scat;
	host().player().play();
	EXPECT_FALSE (link.shown().has_value());
	EXPECT_FALSE (link.edit (other)) << "playing: no event is shown, none edited";
	host().player().pause();
	EXPECT_EQ (events()[0].shape, motionlite::Shape::orbit);

	EXPECT_TRUE (link.edit (other));
	EXPECT_EQ (events()[0].shape, motionlite::Shape::scat);
	EXPECT_EQ (events()[0].origin, stemevents::Origin::hand);
}

//==============================================================================
// Saving, as far as a test sees it without the rig.

// A strip edit reaches the events file beside the set on the deck's own
// timer, about a second later; not at once.
TEST_F (EventStripTest, AStripEditIsWrittenBesideTheSetOnTheDecksTimer)
{
	const auto file = stemevents::fileFor (set.files[0]);
	addEvent (2, 4.0);
	ASSERT_EQ (host().load (set), juce::String());   // a new load writes the old one's events first
	strip.refresh();
	ASSERT_EQ (stemevents::load (file).list.events().size(), 1u);

	strip.select (0);
	strip.nudgeKey (EventStrip::Nudge::barForward).onClick();
	EXPECT_EQ (stemevents::load (file).list.indexAt (2, 4.0), 0) << "not at once";
	ASSERT_TRUE (waitFor ([&] { return stemevents::load (file).list.indexAt (2, 8.0) == 0; }));
	const auto saved = stemevents::load (file);
	EXPECT_EQ (saved.status, stemevents::Status::ok);
	EXPECT_EQ (saved.list.events()[0].origin, stemevents::Origin::hand);
	EXPECT_FALSE (host().trackEvents().hasUnsaved());

	strip.activeKey().onClick();
	ASSERT_TRUE (waitFor ([&] { return ! stemevents::load (file).list.events()[0].active; }));

	strip.deleteKey().onClick();
	clock += 0.5;
	strip.deleteKey().onClick();
	EXPECT_TRUE (events().empty());
	EXPECT_TRUE (waitFor ([&] { return ! file.existsAsFile(); })) << "an emptied list deletes the file";
	EXPECT_EQ (strip.note(), juce::String());
}

// A newer or damaged events file is never written, not after any edit; the
// edits play in memory and the note says why nothing is kept.
TEST_F (EventStripTest, ANewerOrDamagedFileIsNeverWrittenAfterAStripEdit)
{
	const auto file = stemevents::fileFor (set.files[0]);
	for (const auto& [text, expectedNote] : { std::pair<juce::String, juce::String> { "{\"version\":3,\"events\":[]}", "NEWER FILE" },
											  std::pair<juce::String, juce::String> { "not json", "FILE DAMAGED" } })
	{
		ASSERT_TRUE (file.replaceWithText (text));
		ASSERT_EQ (host().load (set), juce::String());
		strip.refresh();
		ASSERT_EQ (strip.note(), expectedNote);

		addEvent (1, 2.0);
		strip.select (0);
		strip.nudgeKey (EventStrip::Nudge::beatForward).onClick();
		strip.activeKey().onClick();
		ASSERT_EQ (events().size(), 1u) << "kept in memory";
		EXPECT_DOUBLE_EQ (events()[0].beat, 3.0);
		ASSERT_EQ (host().load (set), juce::String());   // flushes, were anything to write
		EXPECT_EQ (file.loadFileAsString(), text) << expectedNote;
		strip.refresh();
		EXPECT_EQ (strip.note(), expectedNote);
	}
}

// An .a3mkv is never written: a strip edit goes to the sidecar beside it.
TEST_F (EventStripTest, AStripEditOnAnA3mkvGoesToTheSidecar)
{
	TempDir dir;
	a3t::A3tData data;
	data.analysis.grid = a3t::Grid {};
	data.analysis.grid->bpm = bpm;
	const auto file = makeA3mkv (dir, "Song.a3mkv", data, 3.0);
	const auto sets = StemSet::scanFolder (dir.dir, formats);
	ASSERT_EQ (sets.size(), 1u);
	ASSERT_EQ (host().load (sets[0]), juce::String());
	ASSERT_TRUE (host().hasGrid());
	strip.refresh();
	const auto before = bytesOf (file);
	const auto sidecar = a3t::sidecarFileFor (file);
	EXPECT_FALSE (sidecar.existsAsFile());

	addEvent (3, 4.0);
	strip.select (0);
	strip.nudgeKey (EventStrip::Nudge::beatBack).onClick();
	ASSERT_TRUE (waitFor ([&] { return sidecar.existsAsFile(); }));
	ASSERT_TRUE (waitFor ([&] { return ! host().trackEvents().hasUnsaved(); }));
	EXPECT_EQ (bytesOf (file), before) << "the .a3mkv is never written";
	const auto loaded = a3t::loadSidecar (sidecar);
	ASSERT_EQ (loaded.status, a3t::Status::ok);
	ASSERT_TRUE (loaded.sidecar.events.has_value());
	ASSERT_EQ (loaded.sidecar.events->size(), 1u);
	EXPECT_EQ ((*loaded.sidecar.events)[0].stem, 3);
	EXPECT_DOUBLE_EQ ((*loaded.sidecar.events)[0].beat, 3.0);
	EXPECT_EQ (strip.note(), juce::String());
}

//==============================================================================
// Undo and redo (plan 11, task 6.3): the track's edits since its load, one
// step each -- a recording, a nudge, ACTIVE, a delete -- back and forth, from
// the keyboard (and later the editor sheet). The strip has no keys for them
// (2026-11-29): its layout stays as it was.

TEST_F (EventStripTest, UndoRevertsARecordedEvent)
{
	strip.recKey().onClick();
	const auto before = waveShot();
	strip.pressRecorded (1, motionlite::Shape::ping, false, 7);
	ASSERT_EQ (events().size(), 1u);
	const auto recorded = waveShot();
	const auto marker = markerArea (events()[0]);
	EXPECT_TRUE (host().canUndoEvents());

	strip.undo();
	EXPECT_TRUE (events().empty()) << "the recording is gone";
	const auto undone = waveShot();
	EXPECT_TRUE (differenceBounds (recorded, undone).intersects (marker)) << "its marker is taken off at once";
	EXPECT_TRUE (differenceBounds (before, undone).isEmpty()) << "the waveform as before the press";
	EXPECT_FALSE (host().canUndoEvents()) << "nothing more to undo";
	EXPECT_TRUE (host().canRedoEvents());
	EXPECT_FALSE (host().lastRecorded().has_value()) << "the press it took back is not the last one any more";
	EXPECT_EQ (strip.note(), juce::String());
}

TEST_F (EventStripTest, RedoReapplies)
{
	strip.recKey().onClick();
	strip.pressRecorded (2, motionlite::Shape::scat, false, 9);
	ASSERT_EQ (events().size(), 1u);
	const auto event = events()[0];
	const auto marker = markerArea (event);

	strip.undo();
	ASSERT_TRUE (events().empty());
	const auto undone = waveShot();
	strip.redo();
	ASSERT_EQ (events().size(), 1u);
	EXPECT_EQ (events()[0].stem, event.stem);
	EXPECT_DOUBLE_EQ (events()[0].beat, event.beat);
	EXPECT_EQ (events()[0].shape, event.shape);
	EXPECT_TRUE (differenceBounds (undone, waveShot()).intersects (marker)) << "its marker is back at once";
	EXPECT_FALSE (host().canRedoEvents()) << "nothing more to redo";
	EXPECT_TRUE (host().canUndoEvents());

	strip.redo();   // nothing to redo: nothing happens, nothing is said
	EXPECT_FALSE (host().redoEvents());
	EXPECT_EQ (events().size(), 1u);
	EXPECT_EQ (strip.note(), juce::String());
}

TEST_F (EventStripTest, HistoryClearedOnNewTrack)
{
	addEvent (0, 1.0);
	addEvent (1, 2.0);
	ASSERT_TRUE (host().canUndoEvents());
	ASSERT_EQ (host().load (set), juce::String());   // the same set again is a new load
	strip.refresh();
	ASSERT_EQ (events().size(), 2u) << "saved on the way out, loaded again";
	EXPECT_FALSE (host().canUndoEvents());
	EXPECT_FALSE (host().canRedoEvents());
	strip.undo();
	EXPECT_FALSE (host().undoEvents());
	EXPECT_EQ (events().size(), 2u) << "the old track's edits are not this one's";
	EXPECT_EQ (strip.note(), juce::String());
}

TEST_F (EventStripTest, UndoRestoresADeletedEvent)
{
	addEvent (3, 1.0);
	addEvent (3, 3.0);
	strip.select (0);
	strip.deleteKey().onClick();
	clock += 0.5;
	strip.deleteKey().onClick();
	ASSERT_EQ (events().size(), 1u);

	strip.undo();
	ASSERT_EQ (events().size(), 2u);
	EXPECT_GE (host().trackEvents().list().indexAt (3, 1.0), 0) << "the deleted one is back";
	EXPECT_GE (host().trackEvents().list().indexAt (3, 3.0), 0);
	EXPECT_EQ (strip.selected(), -1) << "nothing selected came back with it";

	// ACTIVE and a nudge are a step each, too.
	strip.select (host().trackEvents().list().indexAt (3, 1.0));
	strip.activeKey().onClick();
	strip.nudgeKey (EventStrip::Nudge::beatForward).onClick();
	ASSERT_GE (host().trackEvents().list().indexAt (3, 2.0), 0);
	strip.undo();
	EXPECT_GE (host().trackEvents().list().indexAt (3, 1.0), 0) << "the nudge went back";
	EXPECT_FALSE (events()[(size_t) host().trackEvents().list().indexAt (3, 1.0)].active);
	strip.undo();
	EXPECT_TRUE (events()[(size_t) host().trackEvents().list().indexAt (3, 1.0)].active) << "and ACTIVE";
}

// The selection is a slot: after an undo it is still an event of the list, or
// none -- never a slot that is empty now; an armed DELETE lets go.
TEST_F (EventStripTest, SelectionNeverDanglesAfterUndo)
{
	addEvent (2, 1.0);
	strip.select (0);
	strip.nudgeKey (EventStrip::Nudge::beatForward).onClick();
	ASSERT_EQ (strip.selected(), 0);
	strip.deleteKey().onClick();
	ASSERT_TRUE (strip.deleteKey().getToggleState());

	strip.undo();   // the nudge: the selected slot (2, 2.0) is empty now
	ASSERT_EQ (events().size(), 1u);
	EXPECT_DOUBLE_EQ (events()[0].beat, 1.0);
	EXPECT_EQ (strip.selected(), -1);
	EXPECT_FALSE (strip.deleteKey().isEnabled());
	EXPECT_FALSE (strip.deleteKey().getToggleState());
	EXPECT_FALSE (strip.activeKey().isEnabled());

	// A selection whose event an undo leaves alone stays, its arm does not.
	strip.select (0);
	addEvent (0, 4.0);
	strip.deleteKey().onClick();
	ASSERT_TRUE (strip.deleteKey().getToggleState());
	strip.undo();   // the event at (0, 4.0)
	ASSERT_EQ (events().size(), 1u);
	EXPECT_EQ (strip.selected(), 0) << "its event is still there";
	EXPECT_FALSE (strip.deleteKey().getToggleState()) << "an undo drops the arm";
	clock += 0.5;
	strip.deleteKey().onClick();
	EXPECT_EQ (events().size(), 1u) << "the next press only arms again";

	// A placed press is selected; its undo takes the selection with it.
	strip.recKey().onClick();
	host().player().setPosition (2.2 * 60.0 / bpm);
	strip.pressRecorded (1, motionlite::Shape::rise, false, 3);
	ASSERT_EQ (events().size(), 2u);
	ASSERT_GE (strip.selected(), 0);
	strip.undo();
	EXPECT_EQ (events().size(), 1u);
	EXPECT_EQ (strip.selected(), -1);
	for (size_t n = 0; n < 4; ++n)
		EXPECT_FALSE (strip.nudgeKey ((EventStrip::Nudge) n).isEnabled());
}

// The keyboard (KeyboardBinding): Z undoes on deck A (M on deck B), X redoes (, on deck B), and
// SHIFT turns an undo key into redo; on the key going down only, never while typing. The one-deck
// screen has one deck, which either hand's keys reach.
TEST_F (EventStripTest, KeyboardBindingTriggersUndo)
{
	OneDeckView view (audio, formats, 0);
	view.setSize (756, 718);
	ASSERT_TRUE (host().changeEvents ([] (stemevents::EventList& list)
	{
		stemevents::Event e;
		e.stem = 1;
		e.beat = 2.0;
		return list.add (e) == stemevents::EventList::Add::added;
	}));
	view.eventStrip().refresh();

	keyboard::KeyboardBinding binding;
	std::set<int> down;
	bool shift = false;
	const auto keys = [&] (bool typing)
	{
		return view.editorKeys (binding.update ([&down] (int key) { return down.count (key) > 0; }, shift, typing));
	};

	down = { 'z' };
	EXPECT_FALSE (keys (true)) << "typing: a z in the search is a z";
	EXPECT_EQ (events().size(), 1u);
	down.clear();
	EXPECT_FALSE (keys (false));
	down = { 'z' };
	EXPECT_TRUE (keys (false));
	EXPECT_TRUE (events().empty()) << "undone";
	EXPECT_FALSE (keys (false)) << "held: no second undo";
	down.clear();
	EXPECT_FALSE (keys (false));
	down = { ',' };
	EXPECT_TRUE (keys (false));
	EXPECT_EQ (events().size(), 1u) << "redone with deck B's redo key: the one deck";
	EXPECT_TRUE (host().canUndoEvents());

	down = { 'm' };
	EXPECT_TRUE (keys (false));
	EXPECT_TRUE (events().empty()) << "deck B's undo key: the one deck";
	down.clear();
	keys (false);
	shift = true;
	down = { 'z' };
	EXPECT_TRUE (keys (false));
	EXPECT_EQ (events().size(), 1u) << "SHIFT + Z redoes";
	shift = false;
	down.clear();
	keys (false);
	down = { 'd' };
	EXPECT_FALSE (keys (false)) << "deck A's PLAY key is the two-deck screen's; this screen plays on space";
}

// A shot fired from the keyboard is the pad's own press: 3D REC on and the deck standing, it places
// one event at the playhead, as a tap on the pad does, and one undo takes it back.
TEST_F (EventStripTest, SameActionFromKeyboardAndTouchGivesOneUndoStep)
{
	strip.recKey().onClick();
	ASSERT_TRUE (host().placesPresses());
	host().player().setPosition (2.0 * 60.0 / bpm);
	constexpr int stem = 1;

	// The touch: the stem's pad, wired as the two-deck screen's popup wires it.
	OneShotKeys pads (host().spatialPorts().motion(), stem, [] { return false; });
	pads.onPressed = [this] (motionlite::Shape shape, bool shift, std::uint64_t seed) { strip.pressRecorded (stem, shape, shift, seed); };
	pads.placesOnly = [this] { return host().placesPresses(); };
	pads.event = strip.eventLink (stem);
	pads.press (motionlite::Shape::rise);
	ASSERT_EQ (events().size(), 1u);
	const auto byTouch = events()[0];
	strip.undo();
	ASSERT_TRUE (events().empty());
	ASSERT_FALSE (host().canUndoEvents());

	// The keyboard: F2 picks the stem, R fires RISE.
	DeckEditor deck (host(), strip);
	EditorActions actions (deck);
	keyboard::KeyboardBinding binding;
	std::set<int> down;
	const auto press = [&] (int key)
	{
		down = { key };
		for (const auto& command : binding.update ([&down] (int k) { return down.count (k) > 0; }, false, false))
			actions.apply (command.action);
		down.clear();
		binding.update ([&down] (int k) { return down.count (k) > 0; }, false, false);
	};
	press (keyboard::functionKey (stem + 1));
	EXPECT_EQ (deck.stem(), stem);
	press ('r');
	ASSERT_EQ (events().size(), 1u);
	EXPECT_EQ (events()[0].stem, byTouch.stem);
	EXPECT_EQ (events()[0].beat, byTouch.beat);
	EXPECT_EQ (events()[0].shape, byTouch.shape);
	EXPECT_EQ (strip.selected(), 0) << "placed and selected, as the touch's";

	host().undoEvents();
	EXPECT_TRUE (events().empty()) << "one undo step";
	EXPECT_FALSE (host().canUndoEvents());
}

// The EVENT keys walk the strip's selection over the edited stem's events; with SHIFT they nudge
// the selected one a beat, as the strip's 1 BEAT keys do; 3D REC is the strip's key.
TEST_F (EventStripTest, KeyboardStepsNudgesAndArmsThroughTheStrip)
{
	addEvent (0, 2.0);
	addEvent (1, 3.0);
	addEvent (0, 5.0);
	DeckEditor deck (host(), strip);
	EditorActions actions (deck);

	EXPECT_TRUE (actions.apply (editor::Action::eventStep (1)));
	EXPECT_EQ (strip.selected(), 0);
	EXPECT_TRUE (actions.apply (editor::Action::eventStep (1)));
	EXPECT_EQ (strip.selected(), 2) << "stem 1's event is passed";
	EXPECT_FALSE (actions.apply (editor::Action::eventStep (1))) << "the stem's last";

	EXPECT_TRUE (actions.apply (editor::Action::nudge (-1)));
	ASSERT_EQ (events().size(), 3u);
	EXPECT_DOUBLE_EQ (events()[2].beat, 4.0);
	EXPECT_EQ (strip.selected(), 2) << "the nudged event stays selected";
	strip.undo();
	ASSERT_EQ (events().size(), 3u);
	EXPECT_DOUBLE_EQ (events()[2].beat, 5.0) << "one undo step";

	ASSERT_FALSE (host().isRecording());
	EXPECT_TRUE (actions.apply (editor::Action::recToggle()));
	EXPECT_TRUE (host().isRecording());
	EXPECT_TRUE (strip.recKey().getToggleState()) << "the strip's key shows it";
	EXPECT_TRUE (actions.apply (editor::Action::recToggle()));
	EXPECT_FALSE (host().isRecording());
}

// An undo is a change: the save second starts again, and the file follows the
// reverted list -- also when the save of the change before it had already run.
TEST_F (EventStripTest, UndoRestartsTheSaveTimer)
{
	const auto file = stemevents::fileFor (set.files[0]);
	addEvent (2, 4.0);
	ASSERT_TRUE (waitFor ([&] { return ! host().trackEvents().hasUnsaved(); }));
	ASSERT_EQ (stemevents::load (file).list.indexAt (2, 4.0), 0) << "the change is written";

	ASSERT_TRUE (host().undoEvents());
	EXPECT_TRUE (host().trackEvents().hasUnsaved()) << "the undo waits to be saved";
	EXPECT_EQ (stemevents::load (file).list.indexAt (2, 4.0), 0) << "not at once";
	ASSERT_TRUE (waitFor ([&] { return ! host().trackEvents().hasUnsaved(); })) << "the deck's timer saves it";
	EXPECT_FALSE (file.existsAsFile()) << "the reverted list is empty: no file";

	ASSERT_TRUE (host().redoEvents());
	EXPECT_TRUE (host().trackEvents().hasUnsaved());
	ASSERT_EQ (host().load (set), juce::String());   // a new load flushes
	EXPECT_EQ (stemevents::load (file).list.indexAt (2, 4.0), 0) << "the redo is written";
}

// No keys for undo and redo: the strip holds the nine keys it had, each where
// surface::eventStrip puts it, in one row and in two.
TEST_F (EventStripTest, TheStripKeepsItsNineKeysWhereTheyWere)
{
	juce::Component window;
	window.setSize (768, 1024);
	window.addAndMakeVisible (strip);
	strip.setSize (756, 47);   // the rig's one-deck row
	EXPECT_EQ (strip.getNumChildComponents(), 9);
	const auto k = surface::eventStrip (surface::fromJuce (strip.getLocalBounds()), surface::metrics (768), 1);
	EXPECT_EQ (strip.recKey().getBounds(), surface::toJuce (k.rec));
	EXPECT_EQ (strip.deleteKey().getBounds(), surface::toJuce (k.remove));
	EXPECT_EQ (strip.nudgeKey (EventStrip::Nudge::barForward).getBounds(), surface::toJuce (k.nudge[3]));
	window.removeChildComponent (&strip);
}

// The value keys on a real deck, through the one-deck screen's editor: - and + turn the selected
// shot's length, V moves the focus to its speed, which + then turns; the strip names the focus.
TEST_F (EventStripTest, KeyboardValueKeysTurnTheSelectedShot)
{
	OneDeckView view (audio, formats, 0);
	view.setSize (756, 718);
	ASSERT_TRUE (host().changeEvents ([] (stemevents::EventList& list)
	{
		stemevents::Event e;
		e.stem = 0;
		e.beat = 2.0;
		e.lengthBars = 2.0;
		return list.add (e) == stemevents::EventList::Add::added;
	}));
	view.eventStrip().refresh();

	keyboard::KeyboardBinding binding;
	std::set<int> down;
	bool shift = false;
	const auto press = [&] (int key)
	{
		down = { key };
		const auto acted = view.editorKeys (binding.update ([&down] (int k) { return down.count (k) > 0; }, shift, false));
		down.clear();
		view.editorKeys (binding.update ([] (int) { return false; }, shift, false));
		return acted;
	};

	EXPECT_FALSE (press ('+')) << "nothing selected: nothing to turn";
	ASSERT_TRUE (press ('h')) << "EVENT: the stem's first event";
	ASSERT_EQ (view.eventStrip().selected(), 0);
	EXPECT_EQ (view.eventStrip().focusedValue(), valuefocus::Value::length);
	EXPECT_TRUE (press ('+'));
	EXPECT_DOUBLE_EQ (events()[0].lengthBars, 4.0);
	EXPECT_TRUE (press ('-'));
	EXPECT_TRUE (press ('-'));
	EXPECT_DOUBLE_EQ (events()[0].lengthBars, 1.0);

	EXPECT_TRUE (press ('v'));
	EXPECT_EQ (view.eventStrip().focusedValue(), valuefocus::Value::speed);
	ASSERT_EQ (view.eventStrip().readout().size(), 2u);
	EXPECT_TRUE (view.eventStrip().readout()[1].focused) << "the strip names SPEED";
	EXPECT_TRUE (press ('+'));
	EXPECT_EQ (events()[0].speed, a3t::NoteValue::half) << "+ is faster: half the default bar";
	EXPECT_DOUBLE_EQ (events()[0].lengthBars, 1.0) << "the length stays";
	EXPECT_TRUE (press ('v'));
	EXPECT_EQ (view.eventStrip().focusedValue(), valuefocus::Value::length) << "around: two values";
}
