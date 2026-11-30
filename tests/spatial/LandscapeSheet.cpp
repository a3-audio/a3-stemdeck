// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "A3mkvFixture.h"
#include "DeckLayout.h"
#include "EditorAction.h"
#include "EventSheet.h"
#include "KeyboardBinding.h"
#include "LabelStrip.h"
#include "OneDeckAudio.h"
#include "OneDeckLandscape.h"
#include "OneDeckView.h"
#include "StemLibrary.h"
#include "SurfaceJuce.h"
#include "SurfaceLayout.h"
#include "Theme.h"
#include "TwoDeckFixture.h"

#include <cmath>
#include <functional>
#include <set>
#include <vector>

// The 3D event sheet on the CDJ-like deck's one-deck screen (Plan 12, task 12.3): 1024 x 600,
// the sheet in DeckLayout's editor area (sphere left, readouts middle, touch keys right) over the
// library, the label strips and the waveform stack around it as they were.
namespace
{
constexpr double bpm = 120.0;
constexpr int deckWidth = 1024, deckHeight = 600;

decklayout::Layout deckLayout()
{
	return decklayout::compute ({ 0, 0, deckWidth, deckHeight }, decklayout::fingertipPixels()).value();
}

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

a3t::Event shot (int stem, double beat, double bars = 1.0)
{
	a3t::Event e;
	e.type = a3t::EventType::shot;
	e.stem = stem;
	e.beat = beat;
	e.bars = bars;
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

int pixelsChanged (const juce::Image& a, const juce::Image& b, juce::Rectangle<int> area)
{
	int changed = 0;
	for (int y = area.getY(); y < area.getBottom(); ++y)
		for (int x = area.getX(); x < area.getRight(); ++x)
			changed += a.getPixelAt (x, y) != b.getPixelAt (x, y) ? 1 : 0;
	return changed;
}

double lumaVariance (const juce::Image& image, juce::Rectangle<int> area)
{
	double sum = 0.0, squares = 0.0;
	int n = 0;
	for (int y = area.getY(); y < area.getBottom(); ++y)
		for (int x = area.getX(); x < area.getRight(); ++x)
		{
			const auto luma = (double) image.getPixelAt (x, y).getPerceivedBrightness() * 255.0;
			sum += luma;
			squares += luma * luma;
			++n;
		}
	const auto mean = sum / n;
	return squares / n - mean * mean;
}

// The sheet's visible touch controls: keys and sliders, not inside the sphere.
std::vector<juce::Component*> touchControlsOf (juce::Component& sheet)
{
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
	return controls;
}

class LandscapeSheetTest : public ::testing::Test
{
protected:
	void SetUp() override
	{
		formats.registerBasicFormats();
		audio.prepareToPlay (twodeck::block, twodeck::rate);
		screen.setLookAndFeel (&look);
		screen.setSize (deckWidth, deckHeight);
		screen.setVisible (true);   // getComponentAt finds nothing in an invisible parent
		landscape.addTo (screen);
		screen.addAndMakeVisible (view);
		screen.addAndMakeVisible (library);
		view.addSheetTo (screen);
		landscape.place (layout, view, library);
	}

	void TearDown() override
	{
		sheet().close();
		screen.removeAllChildren();
		screen.setLookAndFeel (nullptr);
		pool.removeAllJobs (true, 5000);
		audio.releaseResources();
	}

	DeckHost& host() { return audio.host(); }
	EventSheet& sheet() { return view.eventSheet(); }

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
		view.setSet (sets[0]);
		view.eventStrip().refresh();
		waitForTheWaveform();
	}

	// The thumbnails fill in on their own thread after setSet: wait until the waveform stack paints
	// the same twice, so a picture before and after an action differs only by the action.
	void waitForTheWaveform()
	{
		const auto waves = surface::toJuce (layout.waves);
		auto previous = snapshot().getClippedImage (waves).createCopy();
		for (int tries = 0; tries < 100; ++tries)
		{
			juce::Thread::sleep (50);
			auto now = snapshot().getClippedImage (waves).createCopy();
			if (pixelsChanged (previous, now, now.getBounds()) == 0)
				return;
			previous = now;
		}
		FAIL() << "the waveform never settled";
	}

	void playheadAt (double beat) { host().player().setPosition (beat * 60.0 / bpm); }

	// The E key going down and up again, as the screen's key handler hands it on.
	bool pressKey (int key)
	{
		std::set<int> down { key };
		const auto acted = view.editorKeys (binding.update ([&down] (int k) { return down.count (k) > 0; }, false, false));
		view.editorKeys (binding.update ([] (int) { return false; }, false, false));
		return acted;
	}

	juce::Image snapshot() { return screen.createComponentSnapshot (screen.getLocalBounds(), false, 1.0f); }

	juce::ScopedJuceInitialiser_GUI juceInitialiser;
	TempDir dir;
	juce::AudioFormatManager formats;
	juce::ThreadPool pool;
	AnalysisCache cache { dir.dir.getChildFile ("analysis.xml") };
	OneDeckAudio audio { formats, pool, cache };
	DJLookAndFeel look;
	juce::Component screen;
	OneDeckView view { audio, formats, 0 };
	StemLibrary library { formats };
	OneDeckLandscape landscape;
	keyboard::KeyboardBinding binding;
	const decklayout::Layout layout = deckLayout();
};
}

// The editor area and nothing else: the strips and the waveform stack stay, the library goes.
TEST_F (LandscapeSheetTest, LandscapeSheetFillsTheEditorAreaOnly)
{
	loadA3mkv ({ setpos (0, 0.0) });
	const auto before = snapshot();
	sheet().open (0);
	ASSERT_TRUE (sheet().isOpen());
	EXPECT_TRUE (sheet().isLandscape());
	EXPECT_EQ (sheet().getBounds(), surface::toJuce (layout.editor.area));
	EXPECT_TRUE (layout.body.contains (layout.editor.area));
	EXPECT_FALSE (library.isVisible()) << "the sheet stands in the library's place";
	EXPECT_TRUE (view.isVisible());
	EXPECT_TRUE (landscape.layers().isVisible());
	EXPECT_TRUE (landscape.cues().isVisible());

	const auto after = snapshot();
	EXPECT_EQ (pixelsChanged (before, after, surface::toJuce (layout.waves)), 0) << "the waveform stack";
	EXPECT_EQ (pixelsChanged (before, after, surface::toJuce (layout.bottom.area)), 0) << "the cue strip";
	EXPECT_GT (pixelsChanged (before, after, surface::toJuce (layout.editor.area)), 0);
}

TEST_F (LandscapeSheetTest, LandscapeKeysAreAtLeastTheFingertip)
{
	loadA3mkv ({ setpos (0, 0.0, 10.0, { { 4.0, 40.0, 0.0 } }) });
	sheet().open (0);
	const auto fingertip = decklayout::fingertipPixels();
	const auto controls = touchControlsOf (sheet());
	EXPECT_EQ (controls.size(), 14u) << "CLOSE, 3 views, 4 stems, WIDTH, REC, SNAP, DELETE PATH, UNDO, REDO";
	for (auto* control : controls)
	{
		const auto bounds = sheet().getLocalArea (control, control->getLocalBounds());
		EXPECT_GE (bounds.getWidth(), fingertip) << bounds.toString();
		EXPECT_GE (bounds.getHeight(), fingertip) << bounds.toString();
		EXPECT_TRUE (sheet().getLocalBounds().contains (bounds)) << bounds.toString();
	}
	EXPECT_GE (sheet().sphereView().sphereArea().getWidth(), 3.0f * (float) fingertip);
}

// Every control of the portrait sheet is on the landscape one, visible and first under the finger
// at its middle; its key does what it did.
TEST_F (LandscapeSheetTest, EveryPortraitFunctionIsReachableInLandscape)
{
	loadA3mkv ({ setpos (0, 0.0, 10.0, { { 4.0, 40.0, 0.0 } }) });
	sheet().open (0);
	std::vector<juce::Component*> functions { &sheet().closeKey(), &sheet().recKey(), &sheet().snapKey(), &sheet().deletePathKey(),
											  &sheet().undoKey(), &sheet().redoKey(), &sheet().widthSlider() };
	for (const auto view : { SphereView::View::top, SphereView::View::side, SphereView::View::tilt })
		functions.push_back (&sheet().viewKey (view));
	for (int s = 0; s < StemKeys::count; ++s)
		functions.push_back (const_cast<juce::TextButton*> (&sheet().stemKeys().key (s)));
	functions.push_back (&sheet().sphereView());
	const auto shown = [this] (const juce::Component* c)
	{
		for (; c != nullptr && c != &screen; c = c->getParentComponent())
			if (! c->isVisible())
				return false;
		return c == &screen;
	};
	for (auto* control : functions)
	{
		ASSERT_TRUE (shown (control)) << control->getName();
		const auto centre = screen.getLocalArea (control, control->getLocalBounds()).getCentre();
		auto* hit = screen.getComponentAt (centre);
		EXPECT_TRUE (hit == control || control->isParentOf (hit)) << "covered at " << centre.toString() << " by " << (hit == nullptr ? "nothing" : typeid (*hit).name()) << (hit == nullptr ? juce::String() : hit->getBounds().toString());
	}

	sheet().snapKey().onClick();
	EXPECT_TRUE (sheet().snap().has_value()) << "SNAP";
	sheet().viewKey (SphereView::View::side).onClick();
	EXPECT_EQ (sheet().sphereView().view(), SphereView::View::side) << "SIDE";
	sheet().deletePathKey().onClick();
	EXPECT_TRUE (host().trackEvents().document().events()[0].path.empty()) << "DELETE PATH";
	sheet().undoKey().onClick();
	EXPECT_FALSE (host().trackEvents().document().events()[0].path.empty()) << "UNDO";
	sheet().redoKey().onClick();
	EXPECT_TRUE (host().trackEvents().document().events()[0].path.empty()) << "REDO";
	sheet().pressStem (2);
	EXPECT_EQ (sheet().selectedStem(), 2) << "a stem key";
	sheet().closeKey().onClick();
	EXPECT_FALSE (sheet().isOpen()) << "CLOSE";
}

// No two parts of the landscape sheet lie over each other (the reason drawn over the sphere's
// foot aside, as on the portrait sheet).
TEST_F (LandscapeSheetTest, NoOverlapInLandscape)
{
	loadA3mkv ({ setpos (0, 0.0) });
	sheet().open (0);
	std::vector<juce::Component*> parts;
	for (auto* child : sheet().getChildren())
		if (child->isVisible() && ! child->getBounds().isEmpty())
			parts.push_back (child);
	ASSERT_GE (parts.size(), 14u);
	for (size_t i = 0; i < parts.size(); ++i)
		for (size_t j = i + 1; j < parts.size(); ++j)
			EXPECT_FALSE (parts[i]->getBounds().intersects (parts[j]->getBounds()))
				<< parts[i]->getBounds().toString() << " and " << parts[j]->getBounds().toString();
	for (auto* part : parts)
		EXPECT_TRUE (sheet().getLocalBounds().contains (part->getBounds())) << part->getBounds().toString();
}

// The portrait sheet (the two-deck screen's, 6.4) is placed as before, also after a landscape spell.
TEST_F (LandscapeSheetTest, PortraitSheetUnchanged)
{
	loadA3mkv ({ setpos (0, 0.0) });
	const auto portraitArea = juce::Rectangle<int> (6, 658, 756, 360);   // surface::eventSheet at 768 x 1024
	juce::Component portraitScreen;
	portraitScreen.setSize (768, 1024);
	EventSheet fresh (host(), view.eventStrip(), 0);
	portraitScreen.addChildComponent (fresh);
	fresh.setBounds (portraitArea);

	auto& sheet = view.eventSheet();
	screen.removeChildComponent (&sheet);
	portraitScreen.addChildComponent (sheet);
	sheet.setLandscape (std::nullopt);
	sheet.setBounds (portraitArea);
	EXPECT_FALSE (sheet.isLandscape());
	ASSERT_EQ (sheet.getNumChildComponents(), fresh.getNumChildComponents());
	for (int i = 0; i < sheet.getNumChildComponents(); ++i)
	{
		EXPECT_EQ (sheet.getChildComponent (i)->getBounds(), fresh.getChildComponent (i)->getBounds()) << "child " << i;
		EXPECT_EQ (sheet.getChildComponent (i)->isVisible(), fresh.getChildComponent (i)->isVisible()) << "child " << i;
	}
	EXPECT_EQ (sheet.recKey().getButtonText(), fresh.recKey().getButtonText());
	portraitScreen.removeAllChildren();
	screen.addChildComponent (sheet);
}

// The marker's second tap, the E key and the EVENT encoder's push (sheetToggle) open and close it.
TEST_F (LandscapeSheetTest, SheetOpensOnTheOneDeckScreenBySecondTapAndKey)
{
	loadA3mkv ({ shot (2, 2.0) });
	playheadAt (1.0);
	auto& wave = view.waveform();
	ASSERT_NE (wave.onMarkerTapped, nullptr);
	wave.onMarkerTapped (0);
	EXPECT_FALSE (sheet().isOpen()) << "the first tap only selects";
	wave.onMarkerTapped (0);
	ASSERT_TRUE (sheet().isOpen()) << "the second tap on the selected marker";
	EXPECT_EQ (sheet().selectedStem(), 2);
	wave.onMarkerTapped (0);
	EXPECT_FALSE (sheet().isOpen()) << "a third tap closes it";

	EXPECT_TRUE (pressKey ('e'));
	EXPECT_TRUE (sheet().isOpen()) << "E";
	EXPECT_TRUE (pressKey ('e'));
	EXPECT_FALSE (sheet().isOpen()) << "E again";

	EXPECT_TRUE (view.actions().apply (editor::Action::sheetToggle()));
	EXPECT_TRUE (sheet().isOpen()) << "the EVENT encoder's push";
	EXPECT_TRUE (view.actions().apply (editor::Action::sheetToggle()));
	EXPECT_FALSE (sheet().isOpen());
}

TEST_F (LandscapeSheetTest, LibraryReturnsOnClose)
{
	loadA3mkv ({ setpos (1, 0.0) });
	const auto before = snapshot();
	ASSERT_TRUE (library.isVisible());
	sheet().open (1);
	EXPECT_FALSE (library.isVisible());
	sheet().closeKey().onClick();
	EXPECT_FALSE (sheet().isVisible());
	EXPECT_TRUE (library.isVisible());
	EXPECT_EQ (library.getBounds(), surface::toJuce (layout.library));
	EXPECT_EQ (pixelsChanged (before, snapshot(), screen.getLocalBounds()), 0) << "the screen is as it was";
}

TEST_F (LandscapeSheetTest, TopStripMarks3DWhileOpen)
{
	loadA3mkv ({ setpos (0, 0.0) });
	EXPECT_EQ (landscape.layers().active(), decklayout::libraryLayer);
	EXPECT_TRUE (pressKey ('e'));
	EXPECT_EQ (landscape.layers().active(), decklayout::editorLayer) << "3D while the sheet is open";
	sheet().closeKey().onClick();
	EXPECT_EQ (landscape.layers().active(), decklayout::libraryLayer) << "LIBRARY again";

	sheet().open (0);
	landscape.place (layout, view, library);   // a resize while open keeps the mark
	EXPECT_EQ (landscape.layers().active(), decklayout::editorLayer);
}

// What the WERT encoder turns now is named in the readouts and outlined: the selected shot's
// LENGTH or SPEED (the strip that shows it on the portrait screen is not on this one), a width
// set's WIDTH; nothing for a position.
TEST_F (LandscapeSheetTest, FocusedValueIsNamedInTheLandscapeReadout)
{
	loadA3mkv ({ setpos (1, 0.0), shot (1, 2.0, 2.0), setwidth (1, 4.0, 60.0) });
	playheadAt (1.0);
	sheet().open (1);
	EXPECT_FALSE (sheet().valueFocused()) << "the Pos set has no encoder value";
	const auto plain = snapshot();

	view.eventStrip().select (0);
	sheet().refresh();
	EXPECT_TRUE (sheet().valueFocused());
	EXPECT_TRUE (sheet().valueText().contains (EventStrip::focusedName (valuefocus::Value::length))) << sheet().valueText();
	EXPECT_TRUE (sheet().valueText().contains ("SPEED")) << sheet().valueText();
	EXPECT_GT (pixelsChanged (plain, snapshot(), surface::toJuce (layout.editor.texts)), 0) << "drawn, outlined";

	EXPECT_TRUE (view.actions().apply (editor::Action::valueFocusNext()));
	sheet().refresh();
	EXPECT_TRUE (sheet().valueText().contains (EventStrip::focusedName (valuefocus::Value::speed))) << sheet().valueText();

	EXPECT_TRUE (view.actions().apply (editor::Action::eventStep (1)));   // onto the width set
	sheet().refresh();
	EXPECT_TRUE (sheet().valueText().contains (EventStrip::focusedName (valuefocus::Value::width))) << sheet().valueText();
	EXPECT_TRUE (sheet().valueText().contains ("60")) << sheet().valueText();
}

// The one REC (DeckHost::isRecording): the sheet's key shows it, lit and named, however it was set.
TEST_F (LandscapeSheetTest, OneRecStateShownInTheSheet)
{
	loadA3mkv ({ setpos (0, 0.0) });
	sheet().open (0);
	EXPECT_FALSE (sheet().recKey().getToggleState());
	view.eventStrip().toggleRecording();   // the REC key's path (DeckEditor::toggleRec)
	sheet().refresh();
	EXPECT_TRUE (host().isRecording());
	EXPECT_TRUE (sheet().recKey().getToggleState());
	EXPECT_TRUE (sheet().recKey().getButtonText().contains ("ARMED")) << sheet().recKey().getButtonText();
	sheet().recKey().onClick();
	EXPECT_FALSE (host().isRecording()) << "the sheet's key flips the same switch";
	EXPECT_FALSE (sheet().recKey().getToggleState());
	EXPECT_FALSE (sheet().recKey().getButtonText().contains ("ARMED"));
}

// The screen at the device's size with stem 2's Pos set open, REC armed. With STEMDECK_SNAPSHOT_DIR
// set, one-deck-landscape-sheet.png for the maintainer's eye, and the same with the width set's
// WIDTH on the value encoder (-width-focused).
TEST_F (LandscapeSheetTest, PaintsTheLandscapeSheet)
{
	loadA3mkv ({ setpos (1, 0.0, -42.0, { { 2.0, -10.0, 18.0 }, { 6.0, 30.0, 10.0 } }), setpos (0, 0.0, 70.0),
				 setpos (2, 0.0, -110.0), setpos (3, 0.0, 150.0), shot (0, 8.0), setwidth (1, 12.0, 60.0) });
	library.setOneDeck (Theme::deck (0));
	library.setFolder (dir.dir);
	playheadAt (1.0);
	sheet().open (1);
	view.eventStrip().toggleRecording();
	sheet().refresh();
	view.refresh();
	const auto image = snapshot();

	EXPECT_GT (lumaVariance (image, surface::toJuce (layout.editor.sphere)), 50.0) << "sphere";
	EXPECT_GT (lumaVariance (image, surface::toJuce (layout.editor.texts)), 50.0) << "readouts";
	EXPECT_GT (lumaVariance (image, surface::toJuce (layout.editor.keyBlock)), 50.0) << "keys";
	EXPECT_GT (lumaVariance (image, surface::toJuce (layout.top.area)), 50.0) << "layer names";

	// EVENT onto the stem's width set: its WIDTH is on the value encoder, named and framed.
	ASSERT_TRUE (view.actions().apply (editor::Action::eventStep (1)));
	sheet().refresh();
	ASSERT_TRUE (sheet().valueFocused());
	const auto focused = snapshot();

	const auto directory = juce::SystemStats::getEnvironmentVariable ("STEMDECK_SNAPSHOT_DIR", {});
	if (directory.isEmpty())
		return;
	for (const auto& [name, picture] : { std::pair { "one-deck-landscape-sheet.png", image },
										 std::pair { "one-deck-landscape-sheet-width-focused.png", focused } })
	{
		const auto file = juce::File (directory).getChildFile (name);
		ASSERT_TRUE (file.getParentDirectory().createDirectory().wasOk());
		file.deleteFile();
		juce::FileOutputStream stream (file);
		ASSERT_TRUE (stream.openedOk());
		EXPECT_TRUE (juce::PNGImageFormat().writeImageToStream (picture, stream));
	}
}
