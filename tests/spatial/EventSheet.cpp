// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "A3mkvFixture.h"
#include "DeckEditor.h"
#include "ValueFocus.h"
#include "EditorActions.h"
#include "EventSheet.h"
#include "EventStrip.h"
#include "JogStepper.h"
#include "JogWheel.h"
#include "KeyboardBinding.h"
#include "OneDeckAudio.h"
#include "OneShotKeys.h"
#include "StemThumbnails.h"
#include "SurfaceJuce.h"
#include "SurfaceLayout.h"
#include "Theme.h"
#include "TwoDeckFixture.h"
#include "Waveforms.h"

#include <PathRecorder.h>

#include <cmath>
#include <iostream>
#include <vector>

// The deck's 3D event sheet (plan 11, Task 6.4) on a real deck at the rig's 768 x 1024: an .a3mkv
// with a grid of 120 BPM (a beat is 0.5 s), its event strip and rolling waveform, and the sheet
// over the band and the library of the two-deck screen. Every section of that screen stands in
// the window as a block of its own colour, so a picture shows what the sheet covers.
namespace
{
constexpr double bpm = 120.0;
constexpr int screenWidth = 768, screenHeight = 1024;
constexpr int fingertip = 63;   // 9 mm on the rig's 7" panel (about 7 px a millimetre)

a3t::Event setpos (int stem, double beat, double azimuth = 0.0, std::vector<a3t::PathPoint> path = {})
{
	a3t::Event e;
	e.type = a3t::EventType::setpos;
	e.stem = stem;
	e.beat = beat;
	e.azimuth = azimuth;
	e.path = std::move (path);
	return e;
}

a3t::Event shot (int stem, double beat)
{
	a3t::Event e;
	e.type = a3t::EventType::shot;
	e.stem = stem;
	e.beat = beat;
	return e;
}

a3t::Event setwidth (int stem, double beat, double width)
{
	a3t::Event e;
	e.type = a3t::EventType::setwidth;
	e.stem = stem;
	e.beat = beat;
	e.width = width;
	return e;
}

a3t::Event resetpos (int stem, double beat)
{
	a3t::Event e;
	e.type = a3t::EventType::resetpos;
	e.stem = stem;
	e.beat = beat;
	return e;
}

a3t::Event shotOf (int stem, double beat, double bars, a3t::NoteValue speed = a3t::defaultLapRate)
{
	auto e = shot (stem, beat);
	e.bars = bars;
	e.speed = speed;
	return e;
}

struct Block : juce::Component
{
	explicit Block (juce::Colour c) : colour (c) { setOpaque (true); }
	void paint (juce::Graphics& g) override { g.fillAll (colour); }
	juce::Colour colour;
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

int pixelsChanged (const juce::Image& a, const juce::Image& b, juce::Rectangle<int> area)
{
	int changed = 0;
	for (int y = area.getY(); y < area.getBottom(); ++y)
		for (int x = area.getX(); x < area.getRight(); ++x)
			changed += a.getPixelAt (x, y) != b.getPixelAt (x, y) ? 1 : 0;
	return changed;
}

class EventSheetTest : public ::testing::Test
{
protected:
	void SetUp() override
	{
		formats.registerBasicFormats();
		audio.prepareToPlay (twodeck::block, twodeck::rate);

		window.setLookAndFeel (&look);
		window.setSize (screenWidth, screenHeight);
		layout = surface::sections (screenWidth, screenHeight);
		const auto place = [this] (juce::Colour colour, const surface::Rect& r) {
			blocks.push_back (std::make_unique<Block> (colour));
			blocks.back()->setBounds (surface::toJuce (r));
			window.addAndMakeVisible (*blocks.back());
			return blocks.back().get();
		};
		place (juce::Colours::darkred, layout.waveA);
		place (juce::Colours::darkblue, layout.waveB);
		place (juce::Colours::darkgreen, layout.events[0]);
		place (juce::Colours::darkgreen, layout.events[1]);
		place (juce::Colours::purple, layout.deck[0]);
		place (juce::Colours::purple, layout.deck[1]);
		place (juce::Colours::olive, layout.mixer);
		place (juce::Colours::teal, layout.band);
		library = place (juce::Colours::orange, layout.library);

		sheet.setLibrary (library);
		window.addChildComponent (sheet);
		sheet.setBounds (surface::toJuce (surface::eventSheet (layout)));

		wave.setSize (layout.waveA.w, layout.waveA.h);
		strip.secondsNow = [this] { return clock; };
		strip.showOn (wave, overview);
		strip.onOpenSheet = [this] (int stem) { sheet.openOrClose (stem); };
	}

	void TearDown() override
	{
		sheet.close();
		window.removeAllChildren();
		window.setLookAndFeel (nullptr);
		pool.removeAllJobs (true, 5000);
		audio.releaseResources();
	}

	DeckHost& host() { return audio.host(); }
	const std::vector<a3t::Event>& documentEvents() { return host().trackEvents().document().events(); }

	// An .a3mkv with a grid and these events, loaded on the deck.
	void loadA3mkv (std::vector<a3t::Event> events)
	{
		a3t::A3tData data;
		data.revision = 3;
		data.analysis.grid = a3t::Grid {};
		data.analysis.grid->bpm = bpm;
		data.events = std::move (events);
		makeA3mkv (dir, "Song.a3mkv", data, 6.0);
		const auto sets = StemSet::scanFolder (dir.dir, formats);
		ASSERT_EQ (sets.size(), 1u);
		ASSERT_EQ (host().load (sets[0]), juce::String());
		ASSERT_TRUE (host().hasGrid());
		strip.refresh();
	}

	// A set of loose WAV stems with a cached grid: its events file keeps shots only.
	void loadLooseStems()
	{
		StemSet set;
		set.name = "noise";
		for (int s = 0; s < StemDeckPlayer::numStems; ++s)
		{
			set.files[(size_t) s] = dir.dir.getChildFile ("stem" + juce::String (s) + ".wav");
			set.stemNames[(size_t) s] = "stem" + juce::String (s);
			twodeck::writeNoiseStem (set.files[(size_t) s], 41 + s);
		}
		cache.store (set, { bpm, 0.0 });
		ASSERT_EQ (host().load (set), juce::String());
		ASSERT_TRUE (host().hasGrid());
		strip.refresh();
	}

	void playheadAt (double beat) { host().player().setPosition (beat * 60.0 / bpm); }

	juce::Image screen() { return window.createComponentSnapshot (window.getLocalBounds(), false, 1.0f); }

	// A press, moves and a release of the blob in the sphere, at the directions given.
	void dragBlob (const std::vector<std::pair<double, double>>& directions, const std::function<void (size_t)>& between = {})
	{
		auto& sphere = sheet.sphereView();
		for (size_t i = 0; i < directions.size(); ++i)
		{
			if (between)
				between (i);
			const auto at = sphere.pointOf (directions[i].first, directions[i].second);
			sphere.dragBlob (i == 0 ? SphereView::Blob::down : SphereView::Blob::move, at);
		}
		const auto last = directions.back();
		sphere.dragBlob (SphereView::Blob::up, sphere.pointOf (last.first, last.second));
	}

	juce::ScopedJuceInitialiser_GUI juceInitialiser;
	TempDir dir;
	juce::AudioFormatManager formats;
	juce::ThreadPool pool;
	AnalysisCache cache { dir.dir.getChildFile ("analysis.xml") };
	OneDeckAudio audio { formats, pool, cache };
	DJLookAndFeel look;
	juce::AudioThumbnailCache thumbCache { 4 };
	StemThumbnails thumbnails { formats, thumbCache };
	ScrollingWaveform wave { audio.host().player(), thumbnails, 0 };
	OverviewWaveform overview { audio.host().player(), thumbnails };
	EventStrip strip { audio.host(), 0, 2 };
	EventSheet sheet { audio.host(), strip, 0 };
	juce::Component window;
	surface::Sections layout;
	std::vector<std::unique_ptr<Block>> blocks;
	juce::Component* library = nullptr;
	double clock = 100.0;
};
}

// The rig's real two-deck layout leaves the library 149 px: no 300 px sphere and no fingertip key
// fit there. The sheet takes the band and the library; the waveforms, the event strips, the decks
// (their transport) and the mixer stay where they are.
TEST_F (EventSheetTest, SheetOpensOverTheLibraryAndTheBandOnly)
{
	const auto area = surface::eventSheet (layout);
	EXPECT_TRUE (area.contains (layout.library));
	EXPECT_TRUE (area.contains (layout.band));
	EXPECT_EQ (area.y, layout.band.y);
	EXPECT_EQ (area.bottom(), layout.library.bottom());
	for (const auto& kept : { layout.topBar, layout.waveA, layout.waveB, layout.events[0], layout.events[1], layout.deck[0],
							  layout.deck[1], layout.mixer })
		EXPECT_FALSE (area.intersects (kept)) << kept.x << "," << kept.y << " " << kept.w << "x" << kept.h;
	std::cout << "[ sheet    ] " << area.x << "," << area.y << " " << area.w << "x" << area.h << " of " << screenWidth << "x"
			  << screenHeight << " (library " << layout.library.h << " px, band " << layout.band.h << " px)\n";

	loadA3mkv ({});
	sheet.open (1);
	EXPECT_TRUE (sheet.isVisible());
	EXPECT_EQ (sheet.getBounds(), surface::toJuce (area));
}

TEST_F (EventSheetTest, WaveformsAndDecksStayVisibleWhileOpen)
{
	loadA3mkv ({});
	const auto before = screen();
	sheet.open (0);
	const auto after = screen();
	const auto changed = differenceBounds (before, after);
	EXPECT_FALSE (changed.isEmpty());
	EXPECT_TRUE (sheet.getBounds().contains (changed)) << changed.toString();
	for (const auto& kept : { layout.waveA, layout.waveB, layout.events[0], layout.deck[0], layout.deck[1], layout.mixer })
		EXPECT_EQ (pixelsChanged (before, after, surface::toJuce (kept)), 0);
	EXPECT_TRUE (blocks[0]->isVisible()) << "waveform A";
	EXPECT_TRUE (blocks[1]->isVisible()) << "waveform B";
}

TEST_F (EventSheetTest, LibraryComesBackAfterClose)
{
	loadA3mkv ({});
	const auto before = screen();
	sheet.open (2);
	EXPECT_FALSE (library->isVisible()) << "the sheet stands in its place";
	sheet.closeKey().onClick();
	EXPECT_FALSE (sheet.isVisible());
	EXPECT_TRUE (library->isVisible());
	EXPECT_TRUE (differenceBounds (before, screen()).isEmpty()) << "the screen is as it was";
}

TEST_F (EventSheetTest, EveryKeyIsAFingertip)
{
	loadA3mkv ({ setpos (0, 0.0, 10.0, { { 4.0, 40.0, 0.0 } }) });
	sheet.open (0);
	std::vector<juce::Component*> controls;
	std::function<void (juce::Component&)> collect = [&] (juce::Component& c) {
		for (auto* child : c.getChildren())
		{
			if (! child->isVisible())
				continue;
			if (dynamic_cast<juce::Button*> (child) != nullptr || dynamic_cast<juce::Slider*> (child) != nullptr)
				controls.push_back (child);
			else if (dynamic_cast<SphereView*> (child) == nullptr)
				collect (*child);
		}
	};
	collect (sheet);
	EXPECT_EQ (controls.size(), 14u) << "CLOSE, 3 views, 4 stems, WIDTH, REC, SNAP, DELETE PATH, UNDO, REDO";
	int smallestHeight = 1 << 30, smallestWidth = 1 << 30;
	for (auto* control : controls)
	{
		const auto bounds = sheet.getLocalArea (control, control->getLocalBounds());
		EXPECT_GE (bounds.getHeight(), fingertip) << control->getName() << " " << bounds.toString();
		EXPECT_GE (bounds.getWidth(), fingertip) << control->getName() << " " << bounds.toString();
		EXPECT_TRUE (sheet.getLocalBounds().contains (bounds)) << bounds.toString();
		smallestHeight = std::min (smallestHeight, bounds.getHeight());
		smallestWidth = std::min (smallestWidth, bounds.getWidth());
		if (auto* key = dynamic_cast<juce::TextButton*> (control))
			std::cout << "[ key      ] " << key->getButtonText() << " " << bounds.getWidth() << "x" << bounds.getHeight() << "\n";
		else
			std::cout << "[ slider   ] " << bounds.getWidth() << "x" << bounds.getHeight() << "\n";
	}
	const auto sphere = sheet.sphereView().sphereArea();
	const auto disc = 2.0f * sheet.sphereView().pointOf (0.0, 0.0).getDistanceFrom (sphere.getCentre());
	std::cout << "[ smallest ] " << smallestWidth << " wide, " << smallestHeight << " high; sphere view "
			  << sheet.sphereView().getWidth() << " px, its square " << sphere.getWidth() << " px, the disc " << disc << " px\n";
	EXPECT_GE (sphere.getWidth(), 300.0f);
	EXPECT_GE (sphere.getHeight(), 300.0f);
}

TEST_F (EventSheetTest, RecWhilePlayingAddsPathPointsInOneUndoGroup)
{
	loadA3mkv ({ setpos (0, 0.0) });
	playheadAt (1.0);
	sheet.open (0);
	ASSERT_EQ (host().trackEvents().document().selected(), 0) << "the Pos set in effect";
	sheet.recKey().onClick();
	ASSERT_TRUE (sheet.recOn());
	host().player().play();
	sheet.refresh();
	ASSERT_TRUE (sheet.sphereView().recArmed());

	dragBlob ({ { 30.0, 10.0 }, { 60.0, 20.0 }, { 90.0, 30.0 } }, [this] (size_t i) { playheadAt (1.0 + 0.5 * (double) i); });
	host().player().pause();

	ASSERT_EQ (documentEvents().size(), 1u);
	const auto& path = documentEvents()[0].path;
	ASSERT_EQ (path.size(), 3u);
	EXPECT_NEAR (path[0].beatOffset, 1.0, 1e-3);
	EXPECT_NEAR (path[2].azimuth, 90.0, 1.5);
	EXPECT_EQ (documentEvents()[0].azimuth, 0.0) << "the start stays while playing";
	EXPECT_TRUE (host().canUndoEvents());
	sheet.undoKey().onClick();
	EXPECT_TRUE (documentEvents()[0].path.empty()) << "one press of UNDO takes the whole gesture";
	EXPECT_FALSE (host().canUndoEvents());
}

TEST_F (EventSheetTest, PlayingWithoutRecTheSphereOnlyShows)
{
	loadA3mkv ({ setpos (0, 0.0) });
	sheet.open (0);
	host().player().play();
	sheet.refresh();
	EXPECT_FALSE (sheet.sphereView().recArmed());
	dragBlob ({ { 30.0, 10.0 }, { 60.0, 20.0 } });
	host().player().pause();
	EXPECT_TRUE (documentEvents()[0].path.empty());
	EXPECT_EQ (documentEvents()[0].azimuth, 0.0);
	EXPECT_FALSE (host().canUndoEvents());
}

TEST_F (EventSheetTest, RecWhileStandingSetsStart)
{
	loadA3mkv ({ setpos (1, 4.0, 0.0, { { 2.0, 10.0, 0.0 } }) });
	playheadAt (5.0);
	sheet.open (1);
	ASSERT_TRUE (sheet.sphereView().recArmed()) << "standing, a touch sets the start, REC or not";
	dragBlob ({ { -40.0, 20.0 }, { -50.0, 30.0 } });
	const auto& event = documentEvents()[0];
	EXPECT_NEAR (event.azimuth, -50.0, 1.5);
	EXPECT_NEAR (event.elevation, 30.0, 1.5);
	EXPECT_EQ (event.beat, 4.0) << "it stays on its beat";
	EXPECT_EQ (event.path.size(), 1u) << "the path stays";
	EXPECT_TRUE (sheet.startText().contains ("-50")) << sheet.startText();
	EXPECT_TRUE (sheet.headerText().contains ("POS SET")) << sheet.headerText();
	EXPECT_TRUE (sheet.headerText().contains ("BAR 2.1")) << sheet.headerText();
}

TEST_F (EventSheetTest, NoSelectionCreatesSetposForTheSelectedStem)
{
	loadA3mkv ({ shot (2, 0.0) });
	playheadAt (6.2);
	sheet.open (0);
	sheet.pressStem (2);
	EXPECT_EQ (sheet.selectedStem(), 2);
	EXPECT_TRUE (sheet.stemKeys().key (2).getToggleState());
	EXPECT_TRUE (sheet.headerText().contains ("NO POS SET")) << sheet.headerText();
	dragBlob ({ { 45.0, 0.0 } });
	ASSERT_EQ (documentEvents().size(), 2u);
	const auto index = host().trackEvents().document().selected();
	ASSERT_GE (index, 0);
	const auto& made = documentEvents()[(size_t) index];
	EXPECT_EQ (made.type, a3t::EventType::setpos);
	EXPECT_EQ (made.stem, 2);
	EXPECT_EQ (made.beat, 6.0) << "on the playhead's nearest beat, as Tunes places it";
	EXPECT_NEAR (made.azimuth, 45.0, 1.5);
}

// What the deck's audio side holds -- the motion's values per stem, the switches, the player, the
// document and the publishes that reach the motion -- is the same after the sheet opened and closed.
TEST_F (EventSheetTest, ClosingLeavesAudioUntouched)
{
	loadA3mkv ({ setpos (0, 0.0, 20.0, { { 2.0, 30.0, 0.0 } }), shot (1, 4.0) });
	playheadAt (3.0);
	struct State
	{
		std::vector<double> values;
		std::vector<a3t::Event> events;
		long long publishes;
		bool unsaved;
		bool operator== (const State& o) const
		{
			return values == o.values && events == o.events && publishes == o.publishes && unsaved == o.unsaved;
		}
	};
	const auto state = [this] {
		State s;
		auto& motion = host().spatialPorts().motion();
		for (int stem = 0; stem < StemDeckPlayer::numStems; ++stem)
		{
			s.values.push_back (motion.lengthBars (stem));
			const auto speed = motion.speed (stem);
			s.values.push_back (speed ? (double) a3t::indexOf (*speed) : -1.0);
			s.values.push_back (motion.reversed (stem) ? 1.0 : 0.0);
			s.values.push_back ((double) motion.stemState (stem));
			s.values.push_back (host().player().getStemGain (stem));
		}
		s.values.push_back (motion.eventsEnabled() ? 1.0 : 0.0);
		s.values.push_back (host().player().getDeckGain());
		s.values.push_back (host().player().getPosition());
		s.values.push_back (host().player().isPlaying() ? 1.0 : 0.0);
		s.values.push_back (host().player().quantizeRequested() ? 1.0 : 0.0);
		s.values.push_back (host().isRecording() ? 1.0 : 0.0);
		s.events = documentEvents();
		s.publishes = host().trackEvents().publishCount();
		s.unsaved = host().trackEvents().hasUnsaved();
		return s;
	};
	const auto before = state();
	sheet.open (0);
	sheet.pressView (SphereView::View::side);
	sheet.pressStem (1);
	sheet.pressStem (0);
	sheet.pressSnap();
	sheet.refresh();
	sheet.close();
	EXPECT_TRUE (state() == before);
	sheet.open (0);
	sheet.closeKey().onClick();
	EXPECT_TRUE (state() == before);
}

TEST_F (EventSheetTest, NonA3mkvSetDisablesPosAndWidthWithTheReason)
{
	loadLooseStems();
	sheet.open (0);
	const auto why = juce::String (host().trackEvents().cannotKeep (a3t::EventType::setpos)).toUpperCase();
	ASSERT_TRUE (why.isNotEmpty());
	EXPECT_EQ (sheet.reason(), why);
	for (auto* key : { &sheet.recKey(), &sheet.snapKey(), &sheet.deletePathKey() })
		EXPECT_FALSE (key->isEnabled()) << key->getButtonText();
	EXPECT_FALSE (sheet.widthSlider().isEnabled());
	EXPECT_FALSE (sheet.sphereView().recArmed());
	dragBlob ({ { 45.0, 0.0 } });
	sheet.dragWidth (EventSheet::Drag::begin, 120.0);
	sheet.dragWidth (EventSheet::Drag::end, 120.0);
	EXPECT_TRUE (documentEvents().empty()) << "nothing was edited";
	// The reason is drawn over the sphere's foot, backed, in the note colour.
	const auto picture = sheet.createComponentSnapshot (sheet.getLocalBounds(), false, 1.0f);
	const auto sphere = sheet.sphereView().getBounds();
	int noteInk = 0;
	for (int y = sphere.getCentreY(); y < sphere.getBottom(); ++y)
		for (int x = sphere.getX(); x < sphere.getRight(); ++x)
		{
			const auto c = picture.getPixelAt (x, y);
			noteInk += std::abs (c.getRed() - Theme::cue.getRed()) + std::abs (c.getGreen() - Theme::cue.getGreen())
								   + std::abs (c.getBlue() - Theme::cue.getBlue())
							   < 60
						   ? 1
						   : 0;
		}
	EXPECT_GT (noteInk, 50) << "the reason is shown";
}

TEST_F (EventSheetTest, UndoRedoKeysWork)
{
	loadA3mkv ({ setpos (0, 0.0) });
	sheet.open (0);
	EXPECT_FALSE (sheet.undoKey().isEnabled());
	EXPECT_FALSE (sheet.redoKey().isEnabled());
	dragBlob ({ { 70.0, 10.0 } });
	EXPECT_NEAR (documentEvents()[0].azimuth, 70.0, 1.5);
	EXPECT_TRUE (sheet.undoKey().isEnabled());
	sheet.undoKey().onClick();
	EXPECT_EQ (documentEvents()[0].azimuth, 0.0);
	EXPECT_TRUE (sheet.redoKey().isEnabled());
	EXPECT_FALSE (sheet.undoKey().isEnabled());
	sheet.redoKey().onClick();
	EXPECT_NEAR (documentEvents()[0].azimuth, 70.0, 1.5);
	EXPECT_EQ (sheet.selectedStem(), 0);
}

// The editor's keys (EditorActions through DeckEditor) reach the open sheet: the stem keys pick its
// stem, UNDO and REDO are its own, the sheet key closes it, and its stem stays the edited one.
TEST_F (EventSheetTest, EditorKeysDriveTheOpenSheet)
{
	loadA3mkv ({ setpos (0, 0.0) });
	auto toggles = 0;
	DeckEditor deck (audio.host(), strip, &sheet, [this, &toggles] (int stem) { ++toggles; sheet.openOrClose (stem); });
	EditorActions actions (deck);

	EXPECT_TRUE (actions.apply (editor::Action::stemSelect (2)));
	EXPECT_FALSE (sheet.isOpen());
	EXPECT_TRUE (actions.apply (editor::Action::sheetToggle()));
	ASSERT_TRUE (sheet.isOpen());
	EXPECT_EQ (sheet.selectedStem(), 2) << "opened on the edited stem";
	EXPECT_TRUE (actions.apply (editor::Action::stemSelect (0)));
	EXPECT_EQ (sheet.selectedStem(), 0) << "the sheet's stem key";

	dragBlob ({ { 70.0, 10.0 } });
	ASSERT_NEAR (documentEvents()[0].azimuth, 70.0, 1.5);
	EXPECT_TRUE (actions.apply (editor::Action::undo()));
	EXPECT_EQ (documentEvents()[0].azimuth, 0.0);
	EXPECT_FALSE (sheet.undoKey().isEnabled()) << "the sheet saw it at once";
	EXPECT_TRUE (actions.apply (editor::Action::redo()));
	EXPECT_NEAR (documentEvents()[0].azimuth, 70.0, 1.5);

	EXPECT_TRUE (actions.apply (editor::Action::sheetToggle()));
	EXPECT_FALSE (sheet.isOpen());
	EXPECT_EQ (deck.stem(), 0) << "the stem it was on stays the edited one";
	EXPECT_EQ (toggles, 2);
}

TEST_F (EventSheetTest, DeletePathClearsThePathInOneStep)
{
	loadA3mkv ({ setpos (0, 0.0, 0.0, { { 1.0, 10.0, 0.0 }, { 2.0, 20.0, 0.0 } }) });
	sheet.open (0);
	ASSERT_TRUE (sheet.deletePathKey().isEnabled());
	EXPECT_TRUE (sheet.pathText().contains ("2 PTS")) << sheet.pathText();
	sheet.deletePathKey().onClick();
	EXPECT_TRUE (documentEvents()[0].path.empty());
	EXPECT_FALSE (sheet.deletePathKey().isEnabled()) << "nothing left to delete";
	sheet.undoKey().onClick();
	EXPECT_EQ (documentEvents()[0].path.size(), 2u);
}

TEST_F (EventSheetTest, SnapKeyCycles)
{
	loadA3mkv ({});
	sheet.open (0);
	EXPECT_EQ (sheet.snapKey().getButtonText(), "SNAP OFF");
	EXPECT_FALSE (sheet.snapKey().getToggleState());
	const std::vector<juce::String> names { "SNAP 1/4", "SNAP 1/8", "SNAP 1/16", "SNAP OFF" };
	const std::vector<std::optional<double>> steps { 1.0, 0.5, 0.25, std::nullopt };
	for (size_t i = 0; i < names.size(); ++i)
	{
		sheet.snapKey().onClick();
		EXPECT_EQ (sheet.snapKey().getButtonText(), names[i]);
		EXPECT_EQ (sheet.snap(), steps[i]);
		EXPECT_EQ (host().trackEvents().recSnap(), steps[i]) << "the recorder snaps to it";
		EXPECT_EQ (sheet.snapKey().getToggleState(), steps[i].has_value());
	}
}

TEST_F (EventSheetTest, SnapGridDrawnInTheSphere)
{
	loadA3mkv ({ setpos (0, 0.0, 0.0, { { 4.0, 90.0, 0.0 } }) });
	sheet.open (0);
	const auto off = sheet.sphereView().createComponentSnapshot (sheet.sphereView().getLocalBounds(), false, 1.0f);
	EXPECT_EQ (sheet.sphereView().snapMarksShown(), 0u);
	sheet.pressSnap();   // 1/4: a mark a beat, beats 0 to 4
	EXPECT_EQ (sheet.sphereView().snapMarksShown(), 5u);
	const auto on = sheet.sphereView().createComponentSnapshot (sheet.sphereView().getLocalBounds(), false, 1.0f);
	const auto between = sheet.sphereView().pointOf (45.0, 0.0).toInt();
	EXPECT_GT (pixelsChanged (off, on, juce::Rectangle<int> (16, 16).withCentre (between)), 6) << "the mark at beat 2";
	sheet.pressSnap();
	sheet.pressSnap();   // 1/16: four a beat
	EXPECT_EQ (sheet.sphereView().snapMarksShown(), 17u);
	sheet.pressSnap();   // off
	EXPECT_EQ (sheet.sphereView().snapMarksShown(), 0u);
}

TEST_F (EventSheetTest, OpeningByTheSecondTapDoesNotMoveTheEvent)
{
	loadA3mkv ({ shot (3, 2.0) });
	playheadAt (1.0);
	const auto position = host().player().getPosition();
	ASSERT_NE (wave.onMarkerTapped, nullptr);
	wave.onMarkerTapped (0);
	EXPECT_EQ (strip.selected(), 0);
	EXPECT_FALSE (sheet.isOpen()) << "the first tap only selects";
	wave.onMarkerTapped (0);
	EXPECT_TRUE (sheet.isOpen()) << "the second tap on the selected marker opens the sheet";
	EXPECT_EQ (sheet.selectedStem(), 3) << "on the marker's stem";
	EXPECT_EQ (strip.selected(), 0) << "the marker stays selected";
	ASSERT_EQ (documentEvents().size(), 1u);
	EXPECT_EQ (documentEvents()[0].beat, 2.0) << "the event did not move";
	EXPECT_EQ (host().player().getPosition(), position) << "nor did the playhead";
	EXPECT_FALSE (host().trackEvents().hasUnsaved());
	wave.onMarkerTapped (0);
	EXPECT_FALSE (sheet.isOpen()) << "a third tap closes it";
	EXPECT_EQ (documentEvents()[0].beat, 2.0);
}

// While a REC gesture is held the document's group holds every publish back; the deck's own timer
// drains it, so the motion follows the path as it grows, and stops once the gesture ends.
TEST_F (EventSheetTest, PublisherDrainsWhileRecording)
{
	loadA3mkv ({ setpos (0, 0.0) });
	host().selectInDocument (0);
	playheadAt (1.0);
	host().player().play();
	const auto published = host().trackEvents().publishCount();
	SphereRec::Value value;
	value.azimuth = 20.0;
	ASSERT_TRUE (host().recPress (SphereRec::Target::position, value, 0));
	EXPECT_TRUE (host().recDrainRunning());
	playheadAt (1.5);
	value.azimuth = 40.0;
	host().recMove (value);
	EXPECT_EQ (host().trackEvents().publishCount(), published) << "held back while the gesture is open";
	const auto until = juce::Time::getMillisecondCounter() + 2000;
	while (host().trackEvents().publishCount() == published && juce::Time::getMillisecondCounter() < until)
		juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
	EXPECT_GT (host().trackEvents().publishCount(), published) << "the deck's timer drained it";
	EXPECT_TRUE (host().recPressed()) << "while the gesture is still held";
	host().recRelease();
	host().player().pause();
	EXPECT_FALSE (host().recDrainRunning());
	EXPECT_FALSE (documentEvents()[0].path.empty());
}

//==============================================================================
// The value encoder and the EVENT encoder (plan 12, Task 12.4) on a real deck: EVENT walks every kind
// of the edited stem's events, the value encoder turns the selected one's focused value, and a
// gesture (turns, or nudges, without a pause) is one undo step. The clock is the test's.
class ValueEncoderTest : public EventSheetTest
{
protected:
	void SetUp() override
	{
		EventSheetTest::SetUp();
		deck.secondsNow = [this] { return clock; };
	}

	bool step (int n) { return actions.apply (editor::Action::eventStep (n)); }
	bool turn (int n, bool fine = false) { return actions.apply (editor::Action::valueTurn (n, fine)); }
	bool push() { return actions.apply (editor::Action::valueFocusNext()); }
	bool nudge (int n) { return actions.apply (editor::Action::nudge (n)); }
	// A moment later, inside a gesture, or after a pause.
	void soon() { clock += valuefocus::EditGesture::pauseSeconds * 0.2; }
	void pause() { clock += valuefocus::EditGesture::pauseSeconds * 1.5; }

	// The editor's selected event as (type, beat); (unknown, -1) for none.
	std::pair<a3t::EventType, double> edited()
	{
		const auto index = strip.editedIndex();
		if (index < 0)
			return { a3t::EventType::unknown, -1.0 };
		const auto& e = documentEvents()[(size_t) index];
		return { e.type, e.beat };
	}

	bool has (a3t::EventType type, double beat)
	{
		for (const auto& e : documentEvents())
			if (e.type == type && std::abs (e.beat - beat) < 1e-6)
				return true;
		return false;
	}

	const a3t::Event& eventAt (a3t::EventType type, double beat)
	{
		for (const auto& e : documentEvents())
			if (e.type == type && std::abs (e.beat - beat) < 1e-6)
				return e;
		static const a3t::Event none;
		ADD_FAILURE() << "no event of type " << (int) type << " at " << beat;
		return none;
	}

	DeckEditor deck { audio.host(), strip, &sheet, [this] (int stem) { sheet.openOrClose (stem); } };
	EditorActions actions { deck };
};

TEST_F (ValueEncoderTest, EventStepWalksAllKindsInBeatOrder)
{
	using T = a3t::EventType;
	loadA3mkv ({ shot (0, 2.0), setpos (0, 4.0), shot (1, 5.0), setwidth (0, 6.0, 90.0), resetpos (0, 8.0), shot (0, 10.0) });
	const std::vector<std::pair<T, double>> walk { { T::shot, 2.0 }, { T::setpos, 4.0 }, { T::setwidth, 6.0 },
												   { T::resetpos, 8.0 }, { T::shot, 10.0 } };
	for (const auto& expected : walk)
	{
		ASSERT_TRUE (step (1));
		EXPECT_EQ (edited(), expected) << "stem 1's shot is passed";
		EXPECT_EQ (strip.selected() >= 0, expected.first == T::shot) << "the strip shows a shot, nothing else";
	}
	EXPECT_FALSE (step (1)) << "the last";

	// The same with the sheet open; it follows where it can edit: positions and widths.
	ASSERT_TRUE (actions.apply (editor::Action::sheetToggle()));
	ASSERT_TRUE (sheet.isOpen());
	EXPECT_EQ (edited(), walk.back()) << "opening the sheet leaves the selection";
	ASSERT_TRUE (step (-1));
	EXPECT_EQ (edited(), walk[3]);
	ASSERT_TRUE (step (-1));
	EXPECT_EQ (edited(), walk[2]);
	EXPECT_TRUE (sheet.headerText().contains ("WIDTH SET")) << sheet.headerText();
	ASSERT_TRUE (step (-1));
	EXPECT_EQ (edited(), walk[1]);
	EXPECT_TRUE (sheet.headerText().contains ("POS SET")) << sheet.headerText();
	ASSERT_TRUE (step (-1));
	EXPECT_EQ (edited(), walk[0]);
	EXPECT_EQ (strip.selected(), 0);
	EXPECT_FALSE (step (-1)) << "the first";
	EXPECT_EQ (edited(), walk[0]);
}

TEST_F (ValueEncoderTest, EventStepStopsAtTheEnds)
{
	loadA3mkv ({ shot (0, 2.0), setwidth (0, 6.0, 90.0), shot (0, 10.0) });
	EXPECT_TRUE (step (10)) << "a burst lands on the last";
	EXPECT_EQ (edited(), std::make_pair (a3t::EventType::shot, 10.0));
	EXPECT_FALSE (step (1)) << "and never wraps to the first";
	EXPECT_TRUE (step (-10));
	EXPECT_EQ (edited(), std::make_pair (a3t::EventType::shot, 2.0));
	EXPECT_FALSE (step (-1));
}

TEST_F (ValueEncoderTest, TurnChangesTheFocusedValueByOneStep)
{
	loadA3mkv ({ shotOf (0, 4.0, 2.0) });
	ASSERT_TRUE (step (1));
	EXPECT_EQ (strip.focusedValue(), valuefocus::Value::length);
	EXPECT_TRUE (turn (1));
	EXPECT_DOUBLE_EQ (eventAt (a3t::EventType::shot, 4.0).bars, 4.0);
	EXPECT_DOUBLE_EQ (host().trackEvents().list().events()[0].lengthBars, 4.0) << "the deck's list follows";
	EXPECT_TRUE (turn (-2));
	EXPECT_DOUBLE_EQ (eventAt (a3t::EventType::shot, 4.0).bars, 1.0);

	EXPECT_TRUE (push());
	EXPECT_EQ (strip.focusedValue(), valuefocus::Value::speed);
	EXPECT_TRUE (turn (1));
	EXPECT_EQ (eventAt (a3t::EventType::shot, 4.0).speed, a3t::NoteValue::half) << "up: faster";
	EXPECT_DOUBLE_EQ (eventAt (a3t::EventType::shot, 4.0).bars, 1.0) << "the length stays";
	EXPECT_EQ (eventAt (a3t::EventType::shot, 4.0).origin, a3t::Origin::hand);
	EXPECT_TRUE (strip.selected() >= 0) << "the turned shot stays selected";
}

TEST_F (ValueEncoderTest, ShiftTurnIsFine)
{
	loadA3mkv ({ setwidth (0, 6.0, 90.0) });
	ASSERT_TRUE (step (1));
	EXPECT_EQ (strip.focusedValue(), valuefocus::Value::width);
	EXPECT_TRUE (turn (1));
	EXPECT_DOUBLE_EQ (eventAt (a3t::EventType::setwidth, 6.0).width, 90.0 + valuefocus::widthStepDegrees);
	EXPECT_TRUE (turn (1, true));
	EXPECT_DOUBLE_EQ (eventAt (a3t::EventType::setwidth, 6.0).width, 91.0 + valuefocus::widthStepDegrees);
	EXPECT_FLOAT_EQ (host().trackEvents().widths()[0].width, (float) (91.0 + valuefocus::widthStepDegrees))
		<< "the motion has it";
}

TEST_F (ValueEncoderTest, TurnClampsAtTheFormatLimits)
{
	loadA3mkv ({ shotOf (0, 2.0, 8.0, a3t::NoteValue::thirtySecond), setwidth (0, 6.0, a3t::maxWidthDegrees) });
	ASSERT_TRUE (step (1));
	EXPECT_FALSE (turn (1)) << "8 bars is the longest";
	ASSERT_TRUE (push());
	EXPECT_FALSE (turn (3)) << "1/32 the fastest";
	ASSERT_TRUE (step (1));
	EXPECT_FALSE (turn (1)) << "360 degrees the widest";
	EXPECT_FALSE (host().canUndoEvents()) << "nothing changed, nothing to undo";
	EXPECT_TRUE (turn (-1));
	EXPECT_DOUBLE_EQ (eventAt (a3t::EventType::setwidth, 6.0).width, a3t::maxWidthDegrees - valuefocus::widthStepDegrees);
}

TEST_F (ValueEncoderTest, OneGestureIsOneUndoStep)
{
	loadA3mkv ({ shotOf (0, 4.0, 0.25), setwidth (0, 6.0, 90.0) });
	ASSERT_TRUE (step (1));
	for (int detent = 0; detent < 3; ++detent)
	{
		EXPECT_TRUE (turn (1));
		soon();
	}
	ASSERT_DOUBLE_EQ (eventAt (a3t::EventType::shot, 4.0).bars, 2.0);
	ASSERT_TRUE (host().undoEvents());
	EXPECT_DOUBLE_EQ (eventAt (a3t::EventType::shot, 4.0).bars, 0.25) << "three detents, one step";
	EXPECT_FALSE (host().canUndoEvents());

	ASSERT_TRUE (step (1));
	for (int detent = 0; detent < 4; ++detent)
	{
		EXPECT_TRUE (turn (-1, true));
		soon();
	}
	ASSERT_DOUBLE_EQ (eventAt (a3t::EventType::setwidth, 6.0).width, 86.0);
	ASSERT_TRUE (host().undoEvents());
	EXPECT_DOUBLE_EQ (eventAt (a3t::EventType::setwidth, 6.0).width, 90.0);
	EXPECT_FALSE (host().canUndoEvents());
}

TEST_F (ValueEncoderTest, APauseStartsANewUndoStep)
{
	loadA3mkv ({ shotOf (0, 4.0, 0.25) });
	ASSERT_TRUE (step (1));
	EXPECT_TRUE (turn (1));
	pause();
	EXPECT_TRUE (turn (1));
	ASSERT_DOUBLE_EQ (eventAt (a3t::EventType::shot, 4.0).bars, 1.0);
	ASSERT_TRUE (host().undoEvents());
	EXPECT_DOUBLE_EQ (eventAt (a3t::EventType::shot, 4.0).bars, 0.5) << "the second gesture only";
	ASSERT_TRUE (host().undoEvents());
	EXPECT_DOUBLE_EQ (eventAt (a3t::EventType::shot, 4.0).bars, 0.25);

	// A push ends the gesture, pause or not: the next value's turns are a step of their own.
	EXPECT_TRUE (turn (1));
	soon();
	ASSERT_TRUE (push());
	EXPECT_TRUE (turn (1));
	ASSERT_TRUE (host().undoEvents());
	EXPECT_EQ (eventAt (a3t::EventType::shot, 4.0).speed, a3t::defaultLapRate);
	EXPECT_DOUBLE_EQ (eventAt (a3t::EventType::shot, 4.0).bars, 0.5) << "the length's turn is a step before it";
}

TEST_F (ValueEncoderTest, NudgeGestureIsOneUndoStep)
{
	loadA3mkv ({ shot (0, 4.0), setpos (0, 20.0) });
	ASSERT_TRUE (step (1));
	for (int detent = 0; detent < 3; ++detent)
	{
		EXPECT_TRUE (nudge (1));
		soon();
	}
	ASSERT_EQ (edited(), std::make_pair (a3t::EventType::shot, 7.0)) << "the nudged shot stays selected";
	EXPECT_TRUE (nudge (2)) << "a burst in one call";
	ASSERT_TRUE (host().undoEvents());
	EXPECT_TRUE (has (a3t::EventType::shot, 4.0)) << "five beats, one step";
	EXPECT_FALSE (host().canUndoEvents());

	// A position set is nudged too, and stays the selection.
	pause();
	ASSERT_TRUE (step (1));
	ASSERT_TRUE (step (1));
	ASSERT_EQ (edited(), std::make_pair (a3t::EventType::setpos, 20.0));
	EXPECT_TRUE (nudge (-1));
	soon();
	EXPECT_TRUE (nudge (-1));
	EXPECT_EQ (edited(), std::make_pair (a3t::EventType::setpos, 18.0));
	ASSERT_TRUE (host().undoEvents());
	EXPECT_TRUE (has (a3t::EventType::setpos, 20.0)) << "two nudges, one step";
}

TEST_F (ValueEncoderTest, PosEventHasNoEncoderValue)
{
	loadA3mkv ({ setpos (0, 4.0, 30.0), resetpos (0, 8.0) });
	for (int n = 0; n < 2; ++n)
	{
		ASSERT_TRUE (step (1));
		EXPECT_EQ (strip.focusedValue(), valuefocus::Value::none);
		EXPECT_FALSE (turn (1));
		EXPECT_FALSE (push());
	}
	EXPECT_DOUBLE_EQ (eventAt (a3t::EventType::setpos, 4.0).azimuth, 30.0);
	EXPECT_FALSE (host().canUndoEvents());
}

TEST_F (ValueEncoderTest, FocusResetsWhenTheSelectedEventChanges)
{
	loadA3mkv ({ shot (0, 4.0), shot (0, 8.0) });
	ASSERT_TRUE (step (1));
	ASSERT_TRUE (push());
	ASSERT_EQ (strip.focusedValue(), valuefocus::Value::speed);
	ASSERT_TRUE (step (1));
	EXPECT_EQ (strip.focusedValue(), valuefocus::Value::length);
	ASSERT_TRUE (step (-1));
	EXPECT_EQ (strip.focusedValue(), valuefocus::Value::length) << "back on the first: its first value again";

	ASSERT_TRUE (push());
	strip.select (1);   // a tap on the other marker
	strip.select (0);
	EXPECT_EQ (strip.focusedValue(), valuefocus::Value::length) << "a tap is a change of the selection too";

	ASSERT_TRUE (push());
	ASSERT_TRUE (nudge (1));
	EXPECT_EQ (strip.focusedValue(), valuefocus::Value::speed) << "a nudge moves the event, the focus stays";
}

TEST_F (ValueEncoderTest, DisplayNamesTheFocusedValue)
{
	loadA3mkv ({ shotOf (0, 4.0, 2.0, a3t::NoteValue::eighthTriplet), setwidth (0, 6.0, 90.0), setpos (0, 8.0) });
	EXPECT_TRUE (strip.readout().empty()) << "nothing selected, nothing to read";
	window.addAndMakeVisible (strip);
	strip.setBounds (0, 0, 756, 94);   // the two-deck screen's two rows
	const auto noReadout = strip.createComponentSnapshot (strip.getLocalBounds());

	ASSERT_TRUE (step (1));
	auto items = strip.readout();
	ASSERT_EQ (items.size(), 2u);
	EXPECT_EQ (items[0].name, "LENGTH");
	EXPECT_EQ (items[0].value, OneShotKeys::lengthName (2.0)) << "as the clip settings write it";
	EXPECT_TRUE (items[0].focused);
	EXPECT_EQ (items[1].name, "SPEED");
	EXPECT_EQ (items[1].value, OneShotKeys::speedName (a3t::NoteValue::eighthTriplet));
	EXPECT_FALSE (items[1].focused);
	const auto lengthFocused = strip.createComponentSnapshot (strip.getLocalBounds());
	EXPECT_GT (pixelsChanged (noReadout, lengthFocused, strip.getLocalBounds()), 0) << "the strip draws it";

	ASSERT_TRUE (push());
	items = strip.readout();
	ASSERT_EQ (items.size(), 2u);
	EXPECT_FALSE (items[0].focused);
	EXPECT_TRUE (items[1].focused);
	const auto speedFocused = strip.createComponentSnapshot (strip.getLocalBounds());
	EXPECT_GT (pixelsChanged (lengthFocused, speedFocused, strip.getLocalBounds()), 0) << "and draws the change";

	ASSERT_TRUE (actions.apply (editor::Action::sheetToggle()));
	EXPECT_EQ (sheet.startCaptionText(), "START") << "a shot is not the sheet's";
	ASSERT_TRUE (step (1));
	EXPECT_TRUE (strip.readout().empty()) << "the strip reads shots";
	EXPECT_EQ (sheet.startCaptionText(), juce::String::fromUTF8 ("\xe2\x96\xba WIDTH")) << "the sheet names the width";
	ASSERT_TRUE (step (1));
	EXPECT_EQ (sheet.startCaptionText(), "START") << "a position has no value to turn";
}

//==============================================================================
// One REC for the deck (plan 12, Task 12.5): the strip's 3D REC, the sheet's REC and the REC key are
// one switch. Armed, a shot press records a shot and a finger on the sphere records a path.
class OneRecTest : public ValueEncoderTest
{
protected:
	bool rec() { return actions.apply (editor::Action::recToggle()); }

	// Stem 0's Pos set at beat 0, the playhead on beat 1, the sheet open on it.
	void openOnAPosSet()
	{
		loadA3mkv ({ setpos (0, 0.0) });
		playheadAt (1.0);
		ASSERT_TRUE (actions.apply (editor::Action::sheetToggle()));
		ASSERT_TRUE (sheet.isOpen());
		ASSERT_EQ (host().trackEvents().document().selected(), 0);
	}

	void touch (SphereView::Blob phase, double azimuth, double elevation)
	{
		sheet.sphereView().dragBlob (phase, sheet.sphereView().pointOf (azimuth, elevation));
	}

	int undoSteps()
	{
		auto steps = 0;
		while (host().canUndoEvents() && steps < 100)
		{
			host().undoEvents();
			++steps;
		}
		return steps;
	}
};

TEST_F (OneRecTest, OneRecStateIsSharedByStripSheetAndKey)
{
	openOnAPosSet();
	const auto lit = [this] {
		strip.refresh();
		sheet.refresh();
		return std::pair { strip.recKey().getToggleState(), sheet.recKey().getToggleState() };
	};
	ASSERT_EQ (lit(), std::pair (false, false));

	strip.recKey().onClick();
	EXPECT_TRUE (host().isRecording());
	EXPECT_TRUE (sheet.recOn()) << "the strip's REC is the sheet's";
	EXPECT_EQ (lit(), std::pair (true, true));

	sheet.recKey().onClick();
	EXPECT_FALSE (host().isRecording()) << "the sheet's REC is the strip's";
	EXPECT_FALSE (sheet.recOn());
	EXPECT_EQ (lit(), std::pair (false, false));

	const auto key = keyboard::KeyboardBinding::pressed ('a', false);
	ASSERT_TRUE (key.has_value());
	EXPECT_TRUE (actions.apply (key->action));
	EXPECT_TRUE (host().isRecording());
	EXPECT_EQ (lit(), std::pair (true, true)) << "the REC key flips the same switch";
	EXPECT_TRUE (actions.apply (key->action));
	EXPECT_EQ (lit(), std::pair (false, false));
}

TEST_F (OneRecTest, RecArmedShotAndPathBothRecord)
{
	openOnAPosSet();
	sheet.recKey().onClick();   // the sheet's REC: the one switch
	host().player().play();
	sheet.refresh();
	ASSERT_TRUE (sheet.sphereView().recArmed());
	strip.pressRecorded (2, motionlite::Shape::ping, false, 7);
	dragBlob ({ { 30.0, 10.0 }, { 60.0, 20.0 } }, [this] (size_t i) { playheadAt (1.0 + 0.5 * (double) i); });
	host().player().pause();

	auto shots = 0;
	for (const auto& e : documentEvents())
		shots += e.type == a3t::EventType::shot && e.stem == 2 ? 1 : 0;
	EXPECT_EQ (shots, 1) << "the shot press recorded a shot";
	const auto& pos = eventAt (a3t::EventType::setpos, 0.0);
	EXPECT_EQ (pos.path.size(), 2u) << "the finger recorded a path";
}

// Leaving the sheet while REC is armed: a held gesture ends (its undo step closes), REC stays armed:
// it is the deck's, shown on the strip, and shot presses keep recording.
TEST_F (OneRecTest, ClosingTheSheetEndsTheGestureAndKeepsRec)
{
	openOnAPosSet();
	ASSERT_TRUE (rec());
	host().player().play();
	sheet.refresh();
	touch (SphereView::Blob::down, 30.0, 10.0);
	ASSERT_TRUE (host().recPressed());
	ASSERT_TRUE (actions.apply (editor::Action::sheetToggle()));
	EXPECT_FALSE (sheet.isOpen());
	EXPECT_FALSE (host().recPressed()) << "the gesture ended";
	EXPECT_TRUE (host().isRecording()) << "REC stays armed";
	strip.refresh();
	EXPECT_TRUE (strip.recKey().getToggleState());
	host().player().pause();
	EXPECT_EQ (undoSteps(), 1);
}

// Turning REC off mid-gesture ends the gesture, whichever control turned it off (here the strip's,
// with the finger still on the sheet's sphere).
TEST_F (OneRecTest, RecOffEndsAHeldGesture)
{
	openOnAPosSet();
	ASSERT_TRUE (rec());
	host().player().play();
	sheet.refresh();
	touch (SphereView::Blob::down, 30.0, 10.0);
	ASSERT_TRUE (host().recPressed());
	strip.recKey().onClick();
	EXPECT_FALSE (host().isRecording());
	EXPECT_FALSE (host().recPressed()) << "REC off lets the gesture go";
	playheadAt (1.5);
	touch (SphereView::Blob::move, 60.0, 20.0);
	touch (SphereView::Blob::up, 60.0, 20.0);
	host().player().pause();
	EXPECT_EQ (documentEvents()[0].path.size(), 1u) << "nothing after REC went off";
	EXPECT_EQ (undoSteps(), 1);
}

//==============================================================================
// The jog in the editor (plan 12, Task 12.6): while the sheet is open and the deck stands, a jog
// detent moves the playhead a step of the grid (a beat, the snap's step, a bar with SHIFT), landing
// on the step's lines; it never touches an event. Playing or with the sheet closed, the jog is
// what it was. The set is 6 s at 120 BPM: beats 0 to 12.
class EditorJogTest : public OneRecTest
{
protected:
	// A seek lands on a whole sample: within a sample of the beat it was sent to (44.1 kHz, 120 BPM).
	static constexpr double onSample = 1.0e-4;

	bool jogBy (int detents, bool shift = false) { return actions.apply (editor::Action::jogTurn (detents, shift)); }
	double beat() { return host().player().getBeatGrid().beatsAt (host().player().getPosition()); }

	void openAt (double startBeat, std::vector<a3t::Event> events = { setpos (0, 0.0) })
	{
		loadA3mkv (std::move (events));
		playheadAt (startBeat);
		ASSERT_TRUE (actions.apply (editor::Action::sheetToggle()));
		ASSERT_TRUE (sheet.isOpen());
	}

	// The JogWheel of the two-deck screen's panel, wired to this deck's editor as the screen wires it.
	void wire (JogWheel& wheel)
	{
		wheel.setSize (200, 200);
		wheel.editorTakesJog = [this] { return deck.jogMovesPlayhead(); };
		wheel.onEditorJog = [this] (int detents, bool shift) { actions.apply (editor::Action::jogTurn (detents, shift)); };
	}

	static juce::MouseEvent pointerAt (juce::Component& c, juce::Point<float> where, juce::ModifierKeys mods = {})
	{
		const auto source = juce::Desktop::getInstance().getMainMouseSource();
		return juce::MouseEvent (source, where, mods.withFlags (juce::ModifierKeys::leftButtonModifier), 0.0f, 0.0f, 0.0f,
								 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), where, juce::Time::getCurrentTime(), 1, false);
	}

	// A quarter turn clockwise on the ring (outside the platter), from 3 o'clock to 6 o'clock.
	static void quarterTurnOnTheRing (JogWheel& wheel, juce::ModifierKeys mods = {})
	{
		const auto c = wheel.getLocalBounds().toFloat().getCentre();
		const auto r = (float) wheel.getWidth() * 0.5f * 0.92f;
		wheel.mouseDown (pointerAt (wheel, { c.x + r, c.y }, mods));
		wheel.mouseDrag (pointerAt (wheel, { c.x, c.y + r }, mods));
		wheel.mouseUp (pointerAt (wheel, { c.x, c.y + r }, mods));
	}

	static void notch (JogWheel& wheel, float notches, juce::ModifierKeys mods = {})
	{
		juce::MouseWheelDetails details {};
		details.deltaY = notches * (float) jog::wheelDeltaPerNotch;
		wheel.mouseWheelMove (pointerAt (wheel, wheel.getLocalBounds().toFloat().getCentre(), mods), details);
	}
};

TEST_F (EditorJogTest, PausedJogMovesBeatByBeatInEditorMode)
{
	openAt (2.0);
	EXPECT_TRUE (jogBy (1));
	EXPECT_NEAR (beat(), 3.0, onSample);
	EXPECT_TRUE (jogBy (2));
	EXPECT_NEAR (beat(), 5.0, onSample);
	EXPECT_TRUE (jogBy (-1));
	EXPECT_NEAR (beat(), 4.0, onSample);
	EXPECT_FALSE (host().player().isPlaying()) << "the jog does not start the deck";

	playheadAt (4.3);   // off the grid: the first detent lands on the next beat in its direction
	EXPECT_TRUE (jogBy (1));
	EXPECT_NEAR (beat(), 5.0, onSample);
	playheadAt (4.3);
	EXPECT_TRUE (jogBy (-1));
	EXPECT_NEAR (beat(), 4.0, onSample);
}

TEST_F (EditorJogTest, SnapSetMovesBySnapSteps)
{
	openAt (2.0);
	sheet.snapKey().onClick();
	sheet.snapKey().onClick();
	ASSERT_EQ (sheet.snap(), std::optional<double> (0.5)) << "SNAP 1/8";
	EXPECT_TRUE (jogBy (1));
	EXPECT_NEAR (beat(), 2.5, onSample);
	sheet.snapKey().onClick();
	ASSERT_EQ (sheet.snap(), std::optional<double> (0.25)) << "SNAP 1/16";
	EXPECT_TRUE (jogBy (1));
	EXPECT_NEAR (beat(), 2.75, onSample);
	EXPECT_TRUE (jogBy (-3));
	EXPECT_NEAR (beat(), 2.0, onSample);
	sheet.snapKey().onClick();
	ASSERT_FALSE (sheet.snap().has_value()) << "SNAP OFF";
	EXPECT_TRUE (jogBy (1));
	EXPECT_NEAR (beat(), 3.0, onSample) << "a beat again";
}

TEST_F (EditorJogTest, ShiftChangesTheStep)
{
	openAt (2.0);
	EXPECT_TRUE (jogBy (1, true));
	EXPECT_NEAR (beat(), 4.0, onSample) << "SHIFT: onto the next bar's one";
	EXPECT_TRUE (jogBy (1, true));
	EXPECT_NEAR (beat(), 8.0, onSample);
	EXPECT_TRUE (jogBy (-1, true));
	EXPECT_NEAR (beat(), 4.0, onSample);
	sheet.snapKey().onClick();   // SNAP 1/4 ... the bar still wins with SHIFT
	sheet.snapKey().onClick();
	EXPECT_TRUE (jogBy (1, true));
	EXPECT_NEAR (beat(), 8.0, onSample);
}

TEST_F (EditorJogTest, ClampsAtStartAndEnd)
{
	openAt (1.0);
	const auto length = host().player().getLength();
	ASSERT_NEAR (length, 6.0, 0.01);
	EXPECT_TRUE (jogBy (-1));
	EXPECT_EQ (host().player().getPosition(), 0.0);
	EXPECT_FALSE (jogBy (-1)) << "at the start: nothing moved";
	EXPECT_FALSE (jogBy (-4, true));
	EXPECT_EQ (host().player().getPosition(), 0.0);

	EXPECT_TRUE (jogBy (100)) << "a burst past the end stops at the end";
	EXPECT_NEAR (host().player().getPosition(), length, 1e-3);
	EXPECT_FALSE (jogBy (1)) << "at the end: nothing moved";
	EXPECT_NEAR (host().player().getPosition(), length, 1e-3);
	EXPECT_TRUE (jogBy (-1));
	const auto end = host().player().getBeatGrid().beatsAt (length);
	EXPECT_NEAR (beat(), jog::landedBeat (end, 1.0, -1), 1e-3) << "back onto the last beat line";
}

TEST_F (EditorJogTest, NoGridSaysNoGridAndStepsFixedTime)
{
	openAt (8.0);
	host().player().setBeatGrid ({});
	strip.refresh();
	ASSERT_FALSE (host().hasGrid());
	const auto from = host().player().getPosition();
	EXPECT_TRUE (jogBy (1));
	EXPECT_NEAR (host().player().getPosition(), from + jog::noGridSecondsPerBeat, 1e-4);
	EXPECT_TRUE (jogBy (-1, true));
	EXPECT_NEAR (host().player().getPosition(), from + jog::noGridSecondsPerBeat - jog::shiftStepBeats * jog::noGridSecondsPerBeat, 1e-4);
	EXPECT_EQ (strip.note(), juce::String ("NO GRID"));
	EXPECT_TRUE (sheet.reason().startsWith ("NO GRID")) << sheet.reason();
	EXPECT_TRUE (jogBy (-10));
	EXPECT_EQ (host().player().getPosition(), 0.0) << "clamped without a grid too";
}

TEST_F (EditorJogTest, OutsideEditorJogIsUntouched)
{
	loadA3mkv ({ setpos (0, 0.0) });
	playheadAt (2.0);
	ASSERT_FALSE (sheet.isOpen());
	EXPECT_FALSE (deck.jogMovesPlayhead());
	EXPECT_FALSE (jogBy (1)) << "the sheet closed: not the editor's";
	EXPECT_NEAR (beat(), 2.0, onSample);

	ASSERT_TRUE (actions.apply (editor::Action::sheetToggle()));
	host().player().play();
	EXPECT_FALSE (deck.jogMovesPlayhead()) << "playing: not the editor's";
	const auto before = host().player().getPosition();
	EXPECT_FALSE (jogBy (1));
	EXPECT_NEAR (host().player().getPosition(), before, 0.05) << "no jump";
	host().player().pause();
	EXPECT_TRUE (deck.jogMovesPlayhead());
}

TEST_F (EditorJogTest, JogDoesNothingToEvents)
{
	openAt (2.0, { setpos (0, 0.0), shot (0, 4.0), setwidth (0, 6.0, 90.0) });
	ASSERT_TRUE (step (1));
	const auto events = documentEvents();
	const auto selected = std::pair { strip.editedIndex(), strip.selected() };
	const auto publishes = host().trackEvents().publishCount();
	const auto undo = host().canUndoEvents();
	const auto unsaved = host().trackEvents().hasUnsaved();
	for (const auto& [detents, shift] : std::vector<std::pair<int, bool>> { { 1, false }, { 3, false }, { -2, true }, { 1, true } })
		EXPECT_TRUE (jogBy (detents, shift));
	EXPECT_EQ (documentEvents(), events) << "no event moved";
	EXPECT_EQ (std::pair (strip.editedIndex(), strip.selected()), selected) << "nor the selection";
	EXPECT_EQ (host().trackEvents().publishCount(), publishes);
	EXPECT_EQ (host().canUndoEvents(), undo) << "nothing to undo";
	EXPECT_EQ (host().trackEvents().hasUnsaved(), unsaved);
}

TEST_F (EditorJogTest, JogThenShotPressRecordsAtTheNewBeat)
{
	openAt (1.0);
	ASSERT_TRUE (rec());
	ASSERT_TRUE (host().placesPresses()) << "REC armed, the deck standing: a press places at the playhead";
	EXPECT_TRUE (jogBy (3));
	ASSERT_TRUE (actions.apply (editor::Action::fire (motionlite::Shape::orbit, false)));
	ASSERT_TRUE (host().lastRecorded().has_value());
	EXPECT_NEAR (host().lastRecorded()->beat, 4.0, onSample) << "where the jog left the playhead";
	EXPECT_TRUE (has (a3t::EventType::shot, 4.0));

	EXPECT_TRUE (jogBy (1, true));
	ASSERT_TRUE (actions.apply (editor::Action::stemSelect (1)));
	ASSERT_TRUE (actions.apply (editor::Action::fire (motionlite::Shape::rise, false)));
	ASSERT_TRUE (host().lastRecorded().has_value());
	EXPECT_NEAR (host().lastRecorded()->beat, 8.0, onSample) << "a bar on with SHIFT";
	EXPECT_EQ (host().lastRecorded()->stem, 1);
}

TEST_F (EditorJogTest, PageKeysJogTheEditor)
{
	openAt (2.0);
	const auto forward = keyboard::KeyboardBinding::pressed (keyboard::pageDownKey, false);
	const auto back = keyboard::KeyboardBinding::pressed (keyboard::pageUpKey, true);
	ASSERT_TRUE (forward && back);
	EXPECT_TRUE (actions.apply (forward->action));
	EXPECT_NEAR (beat(), 3.0, onSample);
	EXPECT_TRUE (actions.apply (back->action));
	EXPECT_NEAR (beat(), 0.0, onSample) << "SHIFT + Page Up: back onto the bar's one";
}

// The JogWheel: in the editor a wheel notch is a detent and a ring turn a sixteenth of a turn a
// detent; the platter does not scratch there.
TEST_F (EditorJogTest, JogWheelStepsTheEditorWhilePaused)
{
	openAt (2.0);
	JogWheel wheel { host().player(), 0 };
	wire (wheel);
	notch (wheel, 1.0f);
	EXPECT_NEAR (beat(), 3.0, onSample) << "a notch is a beat";
	notch (wheel, -1.0f, juce::ModifierKeys::shiftModifier);
	EXPECT_NEAR (beat(), 0.0, onSample) << "SHIFT: a bar back, onto the one";
	notch (wheel, 0.5f);
	EXPECT_NEAR (beat(), 0.0, onSample) << "half a notch is no detent yet";
	notch (wheel, 0.5f);
	EXPECT_NEAR (beat(), 1.0, onSample);

	quarterTurnOnTheRing (wheel);
	EXPECT_NEAR (beat(), 1.0 + jog::editorStepsPerTurn / 4, onSample) << "a quarter turn of the ring";

	// The platter (vinyl mode, the default) steps too and does not scratch.
	playheadAt (2.0);
	const auto c = wheel.getLocalBounds().toFloat().getCentre();
	wheel.mouseDown (pointerAt (wheel, { c.x + 40.0f, c.y }));
	EXPECT_FALSE (host().player().isScratching());
	wheel.mouseDrag (pointerAt (wheel, { c.x, c.y + 40.0f }));
	wheel.mouseUp (pointerAt (wheel, { c.x, c.y + 40.0f }));
	EXPECT_NEAR (beat(), 2.0 + jog::editorStepsPerTurn / 4, onSample);
	EXPECT_EQ (documentEvents().size(), 1u);
}

TEST_F (EditorJogTest, PlayingJogIsUntouched)
{
	openAt (2.0);
	JogWheel wheel { host().player(), 0 };
	auto editorJogs = 0;
	wire (wheel);
	wheel.onEditorJog = [&editorJogs] (int, bool) { ++editorJogs; };
	host().player().play();
	ASSERT_EQ (host().player().getPitchBend(), 1.0);
	notch (wheel, 1.0f);
	EXPECT_NEAR (host().player().getPitchBend(), 1.0 + jog::wheelDeltaPerNotch * 0.1, 1e-9) << "a notch bends, as always";
	quarterTurnOnTheRing (wheel);
	EXPECT_GT (host().player().getPitchBend(), 1.0) << "the ring bends";
	EXPECT_EQ (editorJogs, 0);
	host().player().pause();
	host().player().setPitchBend (1.0);
}

TEST_F (EditorJogTest, OutsideEditorWheelSearchesAsToday)
{
	loadA3mkv ({ setpos (0, 0.0) });
	playheadAt (4.0);
	JogWheel wheel { host().player(), 0 };
	auto editorJogs = 0;
	wire (wheel);
	wheel.onEditorJog = [&editorJogs] (int, bool) { ++editorJogs; };
	ASSERT_FALSE (sheet.isOpen());
	notch (wheel, 1.0f);
	EXPECT_NEAR (host().player().getPosition(), 2.0 + jog::wheelDeltaPerNotch * 0.25, 1e-4) << "the fine search";
	playheadAt (4.0);
	quarterTurnOnTheRing (wheel);
	EXPECT_NEAR (host().player().getPosition(), 2.0 + 0.25 * 4.0, 1e-3) << "the ring searches 4 s a turn";
	EXPECT_EQ (editorJogs, 0);

	// Grid Adjust wins over the editor.
	ASSERT_TRUE (actions.apply (editor::Action::sheetToggle()));
	ASSERT_TRUE (deck.jogMovesPlayhead());
	auto shifted = 0.0;
	wheel.onGridShift = [&shifted] (double seconds) { shifted += seconds; };
	wheel.setGridMode (true);
	notch (wheel, 1.0f);
	EXPECT_NEAR (shifted, jog::wheelDeltaPerNotch * 0.02, 1e-9);
	EXPECT_EQ (editorJogs, 0);
}
