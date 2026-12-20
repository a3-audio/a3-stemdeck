// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include <gtest/gtest.h>

#include "DeckMotion.h"
#include "StemSpatialPopup.h"

#include <cstdint>
#include <utility>
#include <vector>

// A popup is a component: it needs JUCE's GUI initialised, no X window.
TEST (StemSpatialPopup, SlidersWriteTheControls)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls;
	StemSpatialPopup popup (controls, 2);
	popup.setSize (400, 200);

	popup.azimuth().setValue (-90.0, juce::sendNotificationSync);
	popup.elevation().setValue (30.0, juce::sendNotificationSync);
	popup.width().setValue (200.0, juce::sendNotificationSync);

	EXPECT_FLOAT_EQ (controls.azimuth[2].load(), -90.0f);
	EXPECT_FLOAT_EQ (controls.elevation[2].load(), 30.0f);
	EXPECT_FLOAT_EQ (controls.width[2].load(), 200.0f);

	for (int other : { 0, 1, 3 })   // only that stem's
	{
		EXPECT_FLOAT_EQ (controls.azimuth[(size_t) other].load(), 0.0f);
		EXPECT_FLOAT_EQ (controls.width[(size_t) other].load(), 60.0f);
	}
}

// The stem's own 3D is gone (2026-10-29): direction and width only.
TEST (StemSpatialPopup, HasNo3DRow)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls;
	StemSpatialPopup popup (controls, 0);
	juce::StringArray rows;
	for (auto* child : popup.getChildren())
		if (auto* label = dynamic_cast<juce::Label*> (child))
			rows.add (label->getText());
	EXPECT_EQ (rows, juce::StringArray ({ "AZ", "EL", "WIDTH" }));
}

TEST (StemSpatialPopup, StartsFromTheControlsAndKeepsIEMsRanges)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls;
	controls.azimuth[1] = 45.0f;
	controls.width[1] = 120.0f;
	StemSpatialPopup popup (controls, 1);

	EXPECT_DOUBLE_EQ (popup.azimuth().getValue(), 45.0);
	EXPECT_DOUBLE_EQ (popup.width().getValue(), 120.0);
	EXPECT_DOUBLE_EQ (popup.azimuth().getMinimum(), -180.0);
	EXPECT_DOUBLE_EQ (popup.elevation().getMaximum(), 90.0);
	EXPECT_DOUBLE_EQ (popup.width().getMaximum(), 360.0);

	// Opening it writes nothing back.
	EXPECT_FLOAT_EQ (controls.azimuth[1].load(), 45.0f);
}

TEST (StemSpatialPopup, PaintsEveryState)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls;
	for (const auto width : { 0.0f, 360.0f })
	{
		controls.width[0] = width;
		StemSpatialPopup popup (controls, 0);
		popup.setSize (400, 200);
		const auto image = popup.createComponentSnapshot (popup.getLocalBounds());
		EXPECT_EQ (image.getWidth(), 400);
	}
}

// Stage S3: the pads, the length keys and SHIFT go through the deck's motion
// queue; the audio thread's next block takes them.
TEST (DeckMotion, SetLengthReachesTheStemAndReadsBackBeforeAnyBlock)
{
	juce::ScopedJuceInitialiser_GUI init;   // the queue's producer is the message thread
	DeckSpatial::Controls controls, played;
	DeckMotion motion;
	const motionlite::Clock clock { 5.0, 120.0, 1.0, true };

	EXPECT_TRUE (motion.setLength (2, 0.5));
	EXPECT_DOUBLE_EQ (motion.lengthBars (2), 0.5) << "readable at once, as a restore is gathered before the first block";
	EXPECT_DOUBLE_EQ (motion.lengthBars (1), 4.0);
	motion.advance (clock, 0.0, controls, played);
	EXPECT_DOUBLE_EQ (motion.lengthBars (2), 0.5);

	motion.lengthUp (2);
	EXPECT_DOUBLE_EQ (motion.lengthBars (2), 1.0);
	motion.advance (clock, 0.0, controls, played);
	EXPECT_DOUBLE_EQ (motion.lengthBars (2), 1.0) << "the audio thread agrees with the mirror";

	motion.setLength (2, 3.0);
	motion.advance (clock, 0.0, controls, played);
	EXPECT_DOUBLE_EQ (motion.lengthBars (2), 4.0);
	EXPECT_FALSE (motion.setLength (9, 2.0));
}

// The length keys step a quarter, a half, 1, 2, 4, 8 bars through the queue,
// and stop at both ends; a quarter bar plays one beat.
TEST (DeckMotion, TheLengthKeysStepFromAQuarterToEightBars)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls, played;
	DeckMotion motion;
	const motionlite::Clock clock { 5.0, 120.0, 1.0, true };
	std::vector<double> seen;
	for (int i = 0; i < 5; ++i)
	{
		motion.lengthDown (1);
		motion.advance (clock, 0.0, controls, played);
		seen.push_back (motion.lengthBars (1));
	}
	EXPECT_EQ (seen, (std::vector<double> { 2.0, 1.0, 0.5, 0.25, 0.25 }));
	motion.press (1, motionlite::Shape::ping, true, 1);
	motion.advance (clock, 0.0, controls, played);
	EXPECT_EQ (motion.progress (1), (std::pair<int, int> { 1, 1 })) << "one beat";

	seen.clear();
	for (int i = 0; i < 6; ++i)
	{
		motion.lengthUp (1);
		motion.advance (clock, 0.0, controls, played);
		seen.push_back (motion.lengthBars (1));
	}
	EXPECT_EQ (seen, (std::vector<double> { 0.5, 1.0, 2.0, 4.0, 8.0, 8.0 }));
}

TEST (OneShotKeys, TheLengthReadsAsAFractionBelowABar)
{
	EXPECT_EQ (OneShotKeys::lengthName (0.25), juce::String::fromUTF8 ("\xc2\xbc BAR"));   // 1/4
	EXPECT_EQ (OneShotKeys::lengthName (0.5), juce::String::fromUTF8 ("\xc2\xbd BAR"));    // 1/2
	EXPECT_EQ (OneShotKeys::lengthName (1.0), juce::String ("1 BAR"));
	EXPECT_EQ (OneShotKeys::lengthName (8.0), juce::String ("8 BARS"));
}

// The popup is a third of the window wide (StemSpatialPopup::show): 256 px on
// the rig's 768, 200 on a 600 px one. On 768 every length is drawn whole (at
// most squeezed as far as JUCE squeezes a label before it cuts it); on 600 none
// is, already before the quarter bar (2026-11-10: "1 BAR" 27 px squeezed into
// 26), so there the quarter bar only must be no wider than the widest length before it.
TEST (StemSpatialPopup, EveryLengthFitsBetweenItsKeysOnBothScreens)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls;
	DeckMotion motion;
	for (const int window : { 768, 600 })
	{
		StemSpatialPopup popup (controls, 0, &motion);
		popup.setSize (window / 3, window / 3 * 2);
		juce::Label* found = nullptr;
		for (auto* child : popup.getChildren())
			if (auto* l = dynamic_cast<juce::Label*> (child); l != nullptr && l->getText() == "4 BARS")
				found = l;
		ASSERT_NE (found, nullptr) << "the length label";
		auto& label = *found;
		const auto font = label.getLookAndFeel().getLabelFont (label);
		const auto room = (float) label.getBorderSize().subtractedFrom (label.getLocalBounds()).getWidth();
		const auto squeezedWidth = [&font] (double bars)
		{
			juce::GlyphArrangement glyphs;
			glyphs.addLineOfText (font, OneShotKeys::lengthName (bars), 0.0f, 0.0f);
			return glyphs.getBoundingBox (0, -1, false).getWidth() * juce::Font::getDefaultMinimumHorizontalScaleFactor();
		};
		float widestBefore = 0.0f;
		for (const double bars : { 0.5, 1.0, 2.0, 4.0, 8.0 })
			widestBefore = juce::jmax (widestBefore, squeezedWidth (bars));
		EXPECT_LE (squeezedWidth (0.25), widestBefore) << "at " << window;
		if (window == 768)
			for (const double bars : { 0.25, 0.5, 1.0, 2.0, 4.0, 8.0 })
				EXPECT_LE (squeezedWidth (bars), room) << OneShotKeys::lengthName (bars);
	}
}

TEST (DeckMotion, ARestoredLengthIsTheOneTheNextShotUses)
{
	juce::ScopedJuceInitialiser_GUI init;   // the queue's producer is the message thread
	DeckSpatial::Controls controls, played;
	DeckMotion motion;
	motion.setLength (0, 1.0);
	motion.press (0, motionlite::Shape::orbit, true, 1);
	motion.advance ({ 5.0, 120.0, 1.0, true }, 0.0, controls, played);
	EXPECT_EQ (motion.progress (0), (std::pair<int, int> { 1, 4 }));   // 1 bar = 4 beats
}

TEST (StemSpatialPopup, PadsPressThroughTheMotionQueue)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls, played;
	DeckMotion motion;
	StemSpatialPopup popup (controls, 1, &motion);
	popup.setSize (400, 400);
	const motionlite::Clock clock { 5.0, 120.0, 1.0, true };

	popup.lengthUp().onClick();
	popup.pad (motionlite::Shape::ping).onClick();
	motion.advance (clock, 0.0, controls, played);
	EXPECT_EQ (motion.padState (1, motionlite::Shape::ping), motionlite::PadState::armed);
	EXPECT_DOUBLE_EQ (motion.lengthBars (1), 8.0);
	EXPECT_EQ (motion.stemState (0), motionlite::PadState::idle) << "only that stem's";

	popup.shift().setToggleState (true, juce::dontSendNotification);
	popup.pad (motionlite::Shape::orbit).onClick();
	motion.advance (clock, 0.0, controls, played);
	EXPECT_EQ (motion.padState (1, motionlite::Shape::orbit), motionlite::PadState::running);

	popup.refresh();
	EXPECT_EQ (popup.lengthText(), juce::String ("8 BARS"));
	const auto image = popup.createComponentSnapshot (popup.getLocalBounds());
	EXPECT_EQ (image.getWidth(), 400);
}

namespace
{
	// A finger on a pad at (x, y) in pad coordinates, as the pad sees it.
	juce::MouseEvent fingerAt (juce::Component& pad, float x, float y, juce::ModifierKeys mods)
	{
		const auto source = juce::Desktop::getInstance().getMainMouseSource();
		const juce::Point<float> where { x, y };
		return juce::MouseEvent (source, where, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &pad, &pad,
								 juce::Time::getCurrentTime(), where, juce::Time::getCurrentTime(), 1, false);
	}

	const auto held = juce::ModifierKeys::leftButtonModifier;

	juce::Point<float> middleOf (juce::Component& pad) { return pad.getLocalBounds().toFloat().getCentre(); }

	// Down at the pad's middle, then moved by (dx, dy) in shares of its width and height.
	void downAndMove (SwipePad& pad, float dx, float dy)
	{
		const auto mid = middleOf (pad);
		pad.mouseDown (fingerAt (pad, mid.x, mid.y, held));
		pad.mouseDrag (fingerAt (pad, mid.x + dx * (float) pad.getWidth(), mid.y + dy * (float) pad.getHeight(), held));
	}

	void release (SwipePad& pad, float dx, float dy)
	{
		const auto mid = middleOf (pad);
		pad.mouseUp (fingerAt (pad, mid.x + dx * (float) pad.getWidth(), mid.y + dy * (float) pad.getHeight(), {}));
	}

	void swipe (SwipePad& pad, float dx, float dy)
	{
		downAndMove (pad, dx, dy);
		release (pad, dx, dy);
	}

	void tap (SwipePad& pad)
	{
		const auto mid = middleOf (pad);
		pad.mouseDown (fingerAt (pad, mid.x, mid.y, held));
		pad.mouseUp (fingerAt (pad, mid.x, mid.y, {}));
	}

	// Far enough on one axis: a quarter of the pad, past OrbitSwipe::travelShare.
	constexpr float far = 0.25f;
}

TEST (StemSpatialPopup, OrbitFaceShowsTheDirection)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls;
	DeckMotion motion;
	StemSpatialPopup popup (controls, 1, &motion);
	popup.setSize (400, 400);

	EXPECT_EQ (popup.pad (motionlite::Shape::orbit).getButtonText(), juce::String ("O >"));
	const auto forward = popup.createComponentSnapshot (popup.getLocalBounds());

	motion.setReversed (1, true);
	popup.refresh();
	EXPECT_EQ (popup.pad (motionlite::Shape::orbit).getButtonText(), juce::String ("< O"));
	const auto reversed = popup.createComponentSnapshot (popup.getLocalBounds());

	EXPECT_EQ (forward.getWidth(), 400);
	EXPECT_EQ (reversed.getWidth(), 400);
	EXPECT_EQ (popup.pad (motionlite::Shape::ping).getButtonText(), "CROSS") << "only ORBIT shows a direction";
}

// ORBIT's face is its letter and its direction (2026-11-10): "O >" forward,
// "< O" reversed, as its markers on the waveform show > and <.
TEST (OneShotKeys, OrbitsNameIsItsLetterAndItsDirection)
{
	EXPECT_EQ (OneShotKeys::shapeName (motionlite::Shape::orbit), juce::String ("O >"));
	EXPECT_EQ (OneShotKeys::shapeName (motionlite::Shape::orbit, true), juce::String ("< O"));
	for (const bool reversed : { false, true })
	{
		EXPECT_EQ (OneShotKeys::shapeName (motionlite::Shape::ping, reversed), juce::String ("CROSS"));
		EXPECT_EQ (OneShotKeys::shapeName (motionlite::Shape::rise, reversed), juce::String ("RISE"));
		EXPECT_EQ (OneShotKeys::shapeName (motionlite::Shape::scat, reversed), juce::String ("SCAT"));
	}
}

TEST (OneShotKeys, SpeedNamesAreTheNoteValues)
{
	EXPECT_EQ (OneShotKeys::speedName (a3t::NoteValue::quarter), juce::String ("1/4"));
	EXPECT_EQ (OneShotKeys::speedName (a3t::NoteValue::eighthTriplet), juce::String ("1/8T"));
	EXPECT_EQ (OneShotKeys::speedName (a3t::NoteValue::halfDotted), juce::String ("1/2."));
	EXPECT_EQ (OneShotKeys::speedName (a3t::NoteValue::oneBar), juce::String ("1 bar"));
	EXPECT_EQ (OneShotKeys::speedName (a3t::NoteValue::twoBars), juce::String ("2 bars"));
}

// The stem's note value under its pads: AUTO (unset, each shape's own) dimmed, any value plain.
TEST (OneShotKeys, TheTempoShowsTheStemsNoteValueDimmedAtTheDefault)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckMotion motion;
	juce::Component parent;
	OneShotKeys keys (motion, 2, nullptr);
	keys.addTo (parent);
	keys.refresh();
	EXPECT_EQ (keys.tempo().getText(), juce::String ("AUTO"));
	const auto dim = keys.tempo().findColour (juce::Label::textColourId).getFloatAlpha();

	motion.setSpeed (2, a3t::NoteValue::twoBars);
	keys.refresh();
	EXPECT_EQ (keys.tempo().getText(), juce::String ("2 bars"));
	EXPECT_GT (keys.tempo().findColour (juce::Label::textColourId).getFloatAlpha(), dim);
	EXPECT_EQ (keys.tempo().getParentComponent(), &parent);
}

// Sideways on a pad sets the stem's direction the moment the finger passes
// the share, before any release, and that press starts nothing (2026-11-10).
TEST (StemSpatialPopup, ASidewaysSwipeSetsTheDirectionAtOnceAndPressesNothing)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls, played;
	DeckMotion motion;
	StemSpatialPopup popup (controls, 1, &motion);
	popup.setSize (400, 400);
	auto& orbit = popup.orbitPad();

	downAndMove (orbit, -far, 0.0f);
	EXPECT_TRUE (motion.reversed (1)) << "at the move, not at the release";
	EXPECT_EQ (orbit.getButtonText(), juce::String ("< O")) << "shown at once";
	EXPECT_TRUE (orbit.isSwipeClick());
	orbit.onClick();   // what Button::mouseUp would call at the release
	release (orbit, -far, 0.0f);
	EXPECT_FALSE (orbit.isSwipeClick()) << "the next press is its own";

	swipe (orbit, far, 0.0f);
	EXPECT_FALSE (motion.reversed (1));
	EXPECT_EQ (orbit.getButtonText(), juce::String ("O >"));

	motion.advance ({ 5.0, 120.0, 1.0, true }, 0.0, controls, played);
	EXPECT_EQ (motion.padState (1, motionlite::Shape::orbit), motionlite::PadState::idle) << "a swipe presses nothing";
}

// Any of the stem's shape pads swipes, and each press swipes once.
TEST (StemSpatialPopup, EveryShapePadSwipesTheStemsDirection)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls, played;
	DeckMotion motion;
	StemSpatialPopup popup (controls, 1, &motion);
	popup.setSize (400, 400);

	swipe (popup.pad (motionlite::Shape::ping), -far, 0.0f);
	EXPECT_TRUE (motion.reversed (1));
	EXPECT_EQ (popup.orbitPad().getButtonText(), juce::String ("< O")) << "ORBIT's face shows the stem's direction";
	swipe (popup.pad (motionlite::Shape::scat), far, 0.0f);
	EXPECT_FALSE (motion.reversed (1));
	swipe (popup.pad (motionlite::Shape::rise), far, 0.0f);
	EXPECT_FALSE (motion.reversed (1)) << "the same direction again changes nothing";

	auto& cross = popup.pad (motionlite::Shape::ping);
	downAndMove (cross, -far, 0.0f);
	cross.mouseDrag (fingerAt (cross, 0.0f, (float) cross.getHeight() * 0.5f, held));
	cross.mouseDrag (fingerAt (cross, (float) cross.getWidth(), (float) cross.getHeight() * 0.5f, held));
	EXPECT_TRUE (motion.reversed (1)) << "back the other way in the same press: still the first swipe";
	release (cross, 1.0f, 0.0f);

	motion.advance ({ 5.0, 120.0, 1.0, true }, 0.0, controls, played);
	EXPECT_EQ (motion.stemState (1), motionlite::PadState::idle);
}

// Up and down on a pad steps the stem's tempo, shown at once over the pads.
TEST (StemSpatialPopup, AnUpOrDownSwipeStepsTheTempoAtOnce)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls, played;
	DeckMotion motion;
	StemSpatialPopup popup (controls, 1, &motion);
	popup.setSize (400, 400);
	auto& scat = popup.pad (motionlite::Shape::scat);

	downAndMove (scat, 0.0f, -far);
	EXPECT_EQ (motion.speed (1), a3t::NoteValue::eighth) << "up: faster than SCAT's own beat, at the move";
	EXPECT_EQ (popup.tempoText(), juce::String ("1/8"));
	release (scat, 0.0f, -far);
	swipe (scat, 0.0f, far);
	EXPECT_FALSE (motion.speed (1).has_value()) << "back on SCAT's own: each shape's own again";
	EXPECT_EQ (popup.tempoText(), juce::String ("AUTO"));
	for (int i = 0; i < 5; ++i)
		swipe (scat, 0.0f, -far);
	EXPECT_EQ (motion.speed (1), a3t::NoteValue::thirtySecond) << "clamped at 1/32";
	for (int i = 0; i < 10; ++i)
		swipe (popup.orbitPad(), 0.0f, far);
	EXPECT_EQ (motion.speed (1), a3t::NoteValue::eightBars) << "down: slower, clamped at 8 bars";
	EXPECT_EQ (popup.tempoText(), juce::String ("8 bars"));
	EXPECT_FALSE (motion.reversed (1)) << "the tempo leaves the direction alone";

	motion.advance ({ 5.0, 120.0, 1.0, true }, 0.0, controls, played);
	EXPECT_EQ (motion.stemState (1), motionlite::PadState::idle) << "a swipe presses nothing";
}

TEST (StemSpatialPopup, APlainTapStillPressesOrbit)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls, played;
	DeckMotion motion;
	StemSpatialPopup popup (controls, 1, &motion);
	popup.setSize (400, 400);
	const motionlite::Clock clock { 5.0, 120.0, 1.0, true };

	popup.shift().setToggleState (true, juce::dontSendNotification);
	popup.orbitPad().onClick();   // what Button::mouseUp calls on a tap
	motion.advance (clock, 0.0, controls, played);
	EXPECT_EQ (motion.padState (1, motionlite::Shape::orbit), motionlite::PadState::running);
	EXPECT_FALSE (motion.reversed (1));
}

// A tap is a press at its release, as before; a swipe in between leaves SHIFT
// for the next press.
TEST (StemSpatialPopup, ATapPressesAtItsReleaseAndASwipeKeepsShift)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls, played;
	DeckMotion motion;
	StemSpatialPopup popup (controls, 1, &motion);
	popup.setSize (400, 400);
	const motionlite::Clock clock { 5.0, 120.0, 1.0, true };
	auto& cross = popup.pad (motionlite::Shape::ping);

	tap (cross);
	motion.advance (clock, 0.0, controls, played);
	EXPECT_EQ (motion.padState (1, motionlite::Shape::ping), motionlite::PadState::armed) << "armed for the next bar";
	tap (cross);   // takes it back
	motion.advance (clock, 0.0, controls, played);
	ASSERT_EQ (motion.padState (1, motionlite::Shape::ping), motionlite::PadState::idle);

	const auto mid = middleOf (cross);
	cross.mouseDown (fingerAt (cross, mid.x, mid.y, held));
	motion.advance (clock, 0.0, controls, played);
	EXPECT_EQ (motion.padState (1, motionlite::Shape::ping), motionlite::PadState::idle) << "nothing at the touch";
	cross.mouseUp (fingerAt (cross, mid.x, mid.y, {}));
	motion.advance (clock, 0.0, controls, played);
	EXPECT_EQ (motion.padState (1, motionlite::Shape::ping), motionlite::PadState::armed) << "at the release";
	tap (cross);
	motion.advance (clock, 0.0, controls, played);

	popup.shift().setToggleState (true, juce::dontSendNotification);
	swipe (cross, 0.0f, -far);
	EXPECT_TRUE (popup.shift().getToggleState()) << "the swipe took no SHIFT";
	tap (cross);
	motion.advance (clock, 0.0, controls, played);
	EXPECT_EQ (motion.padState (1, motionlite::Shape::ping), motionlite::PadState::running) << "SHIFT: at once";
	EXPECT_FALSE (popup.shift().getToggleState()) << "and let go";
}

// 3D REC hears each press with what the motion was given: shape, SHIFT, seed.
TEST (OneShotKeys, APressTellsTheRecorderWhatItPressed)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckMotion motion;
	bool shiftNext = true;
	OneShotKeys keys (motion, 2, [&shiftNext] { return std::exchange (shiftNext, false); });
	struct Heard { motionlite::Shape shape; bool shift; std::uint64_t seed; };
	std::vector<Heard> heard;
	keys.onPressed = [&heard] (motionlite::Shape shape, bool shift, std::uint64_t seed) { heard.push_back ({ shape, shift, seed }); };

	keys.press (motionlite::Shape::scat);
	keys.press (motionlite::Shape::ping);
	ASSERT_EQ (heard.size(), 2u);
	EXPECT_EQ (heard[0].shape, motionlite::Shape::scat);
	EXPECT_TRUE (heard[0].shift);
	EXPECT_EQ (heard[1].shape, motionlite::Shape::ping);
	EXPECT_FALSE (heard[1].shift) << "SHIFT lets go after one press";
	EXPECT_NE (heard[0].seed, heard[1].seed) << "each press its own seed";

	DeckSpatial::Controls controls, played;
	motion.advance ({ 5.0, 120.0, 1.0, true }, 0.0, controls, played);
	EXPECT_EQ (motion.padState (2, motionlite::Shape::scat), motionlite::PadState::running) << "and the press still played live";
}

// A press the full motion queue refused never plays: 3D REC must not keep it.
TEST (OneShotKeys, APressTheFullQueueRefusedIsNotRecorded)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckMotion motion;
	OneShotKeys keys (motion, 0, [] { return false; });
	int heard = 0;
	keys.onPressed = [&heard] (motionlite::Shape, bool, std::uint64_t) { ++heard; };

	for (int i = 0; i < DeckMotion::queueCapacity; ++i)
		ASSERT_TRUE (motion.lengthUp (1)) << "filling the queue, " << i;
	ASSERT_FALSE (motion.press (1, motionlite::Shape::ping, false, 1)) << "the queue is full";

	keys.press (motionlite::Shape::orbit);
	EXPECT_EQ (heard, 0);
}

// The two-deck popup hands each press on, so its deck can record it.
TEST (StemSpatialPopup, HandsEachPressOnForTheRecorder)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls;
	DeckMotion motion;
	StemSpatialPopup popup (controls, 3, &motion);
	popup.setSize (400, 400);
	std::vector<motionlite::Shape> heard;
	popup.setOnPressed ([&heard] (motionlite::Shape shape, bool, std::uint64_t) { heard.push_back (shape); });

	popup.pad (motionlite::Shape::rise).onClick();
	EXPECT_EQ (heard, std::vector<motionlite::Shape> { motionlite::Shape::rise });
}

// 3D REC keeps only the presses that start or arm a shot: one that stops the
// running shape, or takes back an armed press, is no new event (it would
// restart the stem the DJ just stopped, or hit the taken slot).
TEST (OneShotKeys, OnlyAPressOnAnIdlePadIsRecorded)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckMotion motion;
	DeckSpatial::Controls controls, played;
	bool shiftNext = false;
	OneShotKeys keys (motion, 0, [&shiftNext] { return std::exchange (shiftNext, false); });
	std::vector<motionlite::Shape> heard;
	keys.onPressed = [&heard] (motionlite::Shape shape, bool, std::uint64_t) { heard.push_back (shape); };
	const auto blockAt = [&] (double beat) { motion.advance ({ beat, 120.0, 1.0, true }, 0.0, controls, played); };

	blockAt (5.0);
	keys.press (motionlite::Shape::orbit);
	blockAt (5.0);
	ASSERT_EQ (motion.padState (0, motionlite::Shape::orbit), motionlite::PadState::armed);
	EXPECT_EQ (heard.size(), 1u) << "the first press arms: recorded";

	keys.press (motionlite::Shape::orbit);
	blockAt (5.0);
	ASSERT_EQ (motion.padState (0, motionlite::Shape::orbit), motionlite::PadState::idle);
	EXPECT_EQ (heard.size(), 1u) << "taking the armed press back: not recorded";

	keys.press (motionlite::Shape::orbit);
	blockAt (7.9);
	blockAt (8.0);
	ASSERT_EQ (motion.padState (0, motionlite::Shape::orbit), motionlite::PadState::running);
	EXPECT_EQ (heard.size(), 2u);

	keys.press (motionlite::Shape::orbit);
	blockAt (8.0);
	EXPECT_EQ (heard.size(), 2u) << "stopping the running ORBIT: not recorded";

	shiftNext = true;
	keys.press (motionlite::Shape::ping);
	EXPECT_EQ (heard.size(), 3u) << "SHIFT on an idle pad: recorded";
	EXPECT_EQ (heard.back(), motionlite::Shape::ping);
}

// 3D REC in pause: a press only places an event. Nothing goes into the motion
// queue, so nothing plays now and nothing stays armed for when play is pressed.
TEST (OneShotKeys, APlacingPressReachesTheRecorderAndNotTheMotion)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckMotion motion;
	DeckSpatial::Controls controls, played;
	bool shiftNext = true;
	OneShotKeys keys (motion, 1, [&shiftNext] { return std::exchange (shiftNext, false); });
	keys.placesOnly = [] { return true; };
	std::vector<motionlite::Shape> heard;
	keys.onPressed = [&heard] (motionlite::Shape shape, bool, std::uint64_t) { heard.push_back (shape); };

	keys.press (motionlite::Shape::orbit);
	keys.press (motionlite::Shape::scat);
	EXPECT_EQ (heard, (std::vector<motionlite::Shape> { motionlite::Shape::orbit, motionlite::Shape::scat }));
	EXPECT_FALSE (shiftNext) << "SHIFT lets go after one press, as always";

	motion.advance ({ 7.5, 120.0, 1.0, false }, 0.0, controls, played);   // standing
	motion.advance ({ 7.9, 120.0, 1.0, true }, 0.0, controls, played);    // play pressed
	motion.advance ({ 8.1, 120.0, 1.0, true }, 0.0, controls, played);    // over the bar line
	EXPECT_EQ (motion.stemState (1), motionlite::PadState::idle) << "nothing armed, nothing running";
}

// The two-deck popup hands the deck's "only place" on to its pads.
TEST (StemSpatialPopup, APlacingPopupPressPlaysNothing)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls, played;
	DeckMotion motion;
	StemSpatialPopup popup (controls, 2, &motion);
	popup.setSize (400, 400);
	int heard = 0;
	popup.setOnPressed ([&heard] (motionlite::Shape, bool, std::uint64_t) { ++heard; });
	popup.setPlacesOnly ([] { return true; });

	popup.pad (motionlite::Shape::ping).onClick();
	motion.advance ({ 3.9, 120.0, 1.0, true }, 0.0, controls, played);
	motion.advance ({ 4.1, 120.0, 1.0, true }, 0.0, controls, played);
	EXPECT_EQ (heard, 1);
	EXPECT_EQ (motion.stemState (2), motionlite::PadState::idle);
}

//==============================================================================
// While the deck stands the clip settings show the stem's event at the
// playhead and change it in place, WYSIWYG (2026-11-13). The link stands in
// for the deck's list: `edit` takes what the keys ask for, `shown` reads it back.

namespace
{
	struct FakeEvent
	{
		std::optional<stemevents::Shot> shot;
		int edits = 0;

		OneShotKeys::EventLink link()
		{
			return { [this] { return shot; },
					 [this] (const stemevents::Shot& changed)
					 {
						 ++edits;
						 shot = changed;
						 return true;
					 } };
		}
	};

	stemevents::Shot scatHalfBarReversedEighths()
	{
		stemevents::Shot s;
		s.shape = motionlite::Shape::scat;
		s.lengthBars = 0.5;
		s.reversed = true;
		s.speed = a3t::NoteValue::eighth;
		return s;
	}
}

TEST (OneShotKeys, ShowTheEventAtThePlayheadNotTheStemsDefaults)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckMotion motion;
	juce::Component parent;
	OneShotKeys keys (motion, 1, nullptr);
	keys.addTo (parent);
	const auto stemColour = juce::Colours::orange;
	keys.setStemColour (stemColour);
	FakeEvent event { scatHalfBarReversedEighths() };
	keys.event = event.link();
	keys.refresh();

	EXPECT_EQ (keys.length().getText(), juce::String::fromUTF8 ("\xc2\xbd BAR"));
	EXPECT_EQ (keys.tempo().getText(), juce::String ("1/8"));
	EXPECT_EQ (keys.orbitPad().getButtonText(), juce::String ("< O")) << "the event's direction";
	EXPECT_EQ (keys.pad (motionlite::Shape::scat).findColour (juce::TextButton::buttonColourId), stemColour)
		<< "the event's shape is lit";
	EXPECT_NE (keys.pad (motionlite::Shape::rise).findColour (juce::TextButton::buttonColourId), stemColour);

	event.shot.reset();   // the playhead moved off it: the stem's own again
	keys.refresh();
	EXPECT_EQ (keys.length().getText(), juce::String ("4 BARS"));
	EXPECT_EQ (keys.tempo().getText(), juce::String ("AUTO"));
	EXPECT_EQ (keys.orbitPad().getButtonText(), juce::String ("O >"));
	EXPECT_NE (keys.pad (motionlite::Shape::scat).findColour (juce::TextButton::buttonColourId), stemColour);
}

TEST (StemSpatialPopup, EveryKeyEditsTheShownEventAndLeavesTheStemAlone)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckSpatial::Controls controls, played;
	DeckMotion motion;
	StemSpatialPopup popup (controls, 1, &motion);
	popup.setSize (400, 400);
	int pressed = 0;
	popup.setOnPressed ([&pressed] (motionlite::Shape, bool, std::uint64_t) { ++pressed; });
	FakeEvent event { stemevents::Shot{} };
	popup.setEvent (event.link());

	popup.lengthUp().onClick();
	EXPECT_EQ (event.shot->lengthBars, 8.0);
	EXPECT_EQ (popup.lengthText(), juce::String ("8 BARS")) << "shown at once";
	popup.lengthDown().onClick();
	popup.lengthDown().onClick();
	EXPECT_EQ (event.shot->lengthBars, 2.0);

	swipe (popup.orbitPad(), -far, 0.0f);
	EXPECT_TRUE (event.shot->reversed);
	EXPECT_EQ (popup.orbitPad().getButtonText(), juce::String ("< O"));
	swipe (popup.orbitPad(), 0.0f, -far);
	EXPECT_EQ (event.shot->speed, a3t::NoteValue::half) << "up: faster";
	EXPECT_EQ (popup.tempoText(), juce::String ("1/2"));

	popup.pad (motionlite::Shape::rise).onClick();
	EXPECT_EQ (event.shot->shape, motionlite::Shape::rise) << "a pad picks the event's shape";

	EXPECT_EQ (motion.lengthBars (1), 4.0) << "the stem's defaults stay";
	EXPECT_FALSE (motion.reversed (1));
	EXPECT_FALSE (motion.speed (1).has_value());
	motion.advance ({ 3.9, 120.0, 1.0, true }, 0.0, controls, played);
	motion.advance ({ 4.1, 120.0, 1.0, true }, 0.0, controls, played);
	EXPECT_EQ (motion.stemState (1), motionlite::PadState::idle) << "editing plays nothing";
	EXPECT_EQ (pressed, 0) << "and records nothing";
}

// 3D REC in pause: a pad places a new event, even over a shown one.
TEST (OneShotKeys, APlacingPressStillPlacesWhileAnEventIsShown)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckMotion motion;
	OneShotKeys keys (motion, 2, nullptr);
	FakeEvent event { stemevents::Shot{} };
	keys.event = event.link();
	keys.placesOnly = [] { return true; };
	int pressed = 0;
	keys.onPressed = [&pressed] (motionlite::Shape, bool, std::uint64_t) { ++pressed; };

	keys.press (motionlite::Shape::ping);
	EXPECT_EQ (pressed, 1);
	EXPECT_EQ (event.edits, 0);
}

TEST (OneShotKeys, WithoutAShownEventTheKeysSetTheStem)
{
	juce::ScopedJuceInitialiser_GUI init;
	DeckMotion motion;
	OneShotKeys keys (motion, 0, nullptr);
	FakeEvent event;   // none at the playhead
	keys.event = event.link();
	keys.lengthUp().onClick();
	keys.swiped (motionlite::Shape::orbit, OrbitSwipe::Result::left);
	EXPECT_EQ (motion.lengthBars (0), 8.0);
	EXPECT_TRUE (motion.reversed (0));
	EXPECT_EQ (event.edits, 0);
}
