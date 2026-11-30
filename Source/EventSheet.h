// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <JuceHeader.h>
#include "DeckHost.h"
#include "DeckLayout.h"

#include <EditorStyle.h>
#include <SphereView.h>
#include <StemKeys.h>

#include <array>
#include <optional>

class EventStrip;

// A deck's 3D event sheet (plan 11, Task 6.4): the position and width of one stem's events, edited
// on the touch screen with the editor pieces A³ Tunes uses -- a3-library's SphereView and StemKeys,
// a3-analysis' document, SphereRec (through TrackEvents) and directionsAt. It opens over the band
// and the library (surface::eventSheet); the waveforms, the event strips, the decks and the mixer
// stay visible and live, and the library comes back on close. Opening and closing never touch the
// audio or the playback.
//
// What it holds, and nothing else (the approved real-size sheet, deck-editor-ui.md): a header
// (stem, event type, beat; CLOSE), the sphere with its view keys (TOP, SIDE, 3D), the four stem
// keys, the start and the path as read-outs, the WIDTH slider, REC, SNAP (OFF, 1/4, 1/8, 1/16),
// DELETE PATH, UNDO and REDO. The type, the beat and the stem of an event are not edited here: the
// event strip and the clip settings do that.
//
// The sphere and the width slider follow the deck: while it stands, a touch sets the edited event's
// start value; while it plays, they record a path only with REC on (one undo step per gesture),
// otherwise they only show. REC is the deck's one REC (DeckHost::isRecording, plan 12 Task 12.5):
// the sheet's key, the strip's 3D REC and the REC key show and flip the same switch, so with it
// armed pad presses record shots too. Closing the sheet ends a held gesture and leaves REC armed. With no Pos set (Width set) of the stem selected, the first touch puts
// one on the stem at the playhead (SphereRec's rule, as in Tunes). A set that is not an .a3mkv
// cannot keep positions or widths: the sheet says why and those controls stay dark.
//
// Every size is a share of the sheet; the one absolute is the fingertip, which the rig's
// 768 x 1024 screen gives every key (EventSheet tests). On the CDJ-like deck's landscape screen
// (Plan 12, task 12.3) the same controls take DeckLayout's editor rectangles instead, and the
// readouts add what the value encoder turns now, since that screen shows no event strip.
class EventSheet : public juce::Component,
				   private juce::Timer
{
public:
	// `deckIndex` gives SNAP the deck's QUANTIZE colour.
	EventSheet (DeckHost&, EventStrip&, int deckIndex);
	~EventSheet() override;

	// Opens on `stem` (the stem of the marker tapped a second time), over `library`, which is hidden
	// while the sheet is open and shown again when it closes. The sheet's event is the stem's Pos set
	// in effect at the playhead, if there is one.
	void open (int stem);
	void close();
	bool isOpen() const { return isVisible(); }
	// The marker's second tap: opens on its stem, or closes an open sheet.
	void openOrClose (int stem);
	void setLibrary (juce::Component* library) { coveredLibrary = library; }
	// Called with the new state whenever the sheet opens or closes (the deck screen marks its layer).
	std::function<void (bool open)> onOpenChanged;

	// The landscape deck screen (Plan 12, task 12.3): the sheet takes DeckLayout's editor area (its
	// rectangles are the parent's coordinates) -- the sphere left, the readouts in the middle, the
	// touch keys right. Without one, the portrait arrangement of 6.4 in whatever bounds it is given.
	void setLandscape (std::optional<decklayout::Editor>);
	bool isLandscape() const { return landscapeEditor.has_value(); }

	// What the keys do, callable from a test.
	void pressStem (int stem);
	void pressView (SphereView::View);
	void pressRec();
	void pressSnap();
	void pressDeletePath();
	void pressUndo();
	void pressRedo();
	// The width slider's drag (a gesture of widths), callable from a test.
	enum class Drag { begin, move, end };
	void dragWidth (Drag, double width);

	int selectedStem() const { return stem; }
	bool recOn() const { return host.isRecording(); }
	std::optional<double> snap() const;
	// Why positions and widths cannot be edited here (no set, no grid, a set that is not an .a3mkv);
	// empty when they can.
	juce::String reason() const;
	juce::String headerText() const { return header.getText(); }
	juce::String startText() const { return startValue.getText(); }
	// "START", or the value the value encoder turns on the sheet's event (a triangle, U+25BA, and "WIDTH").
	juce::String startCaptionText() const { return startCaption.getText(); }
	juce::String pathText() const { return pathValue.getText(); }
	// The landscape readout of what the value encoder turns now (the strip's readout is not on that
	// screen): the focused value marked, the others beside it; and whether one is focused (outlined).
	juce::String valueText() const { return valueReadout.getText(); }
	bool valueFocused() const { return focusedValueShown; }

	SphereView& sphereView() { return sphere; }
	const StemKeys& stemKeys() const { return stems; }
	juce::TextButton& closeKey() { return closeButton; }
	juce::TextButton& viewKey (SphereView::View view) { return viewKeys[(size_t) view]; }
	juce::TextButton& recKey() { return recButton; }
	juce::TextButton& snapKey() { return snapButton; }
	juce::TextButton& deletePathKey() { return deletePathButton; }
	juce::TextButton& undoKey() { return undoButton; }
	juce::TextButton& redoKey() { return redoButton; }
	juce::Slider& widthSlider() { return width; }

	// Reads the deck into the sheet: the poses at the playhead, the read-outs, the keys' lights.
	// The sheet's own timer while it is open; callable from a test.
	void refresh();

	void paint (juce::Graphics&) override;
	void resized() override;

	static constexpr int refreshHz = 15;

private:
	void timerCallback() override { refresh(); }
	void selectInEffect();
	int selectedIndex() const;
	const a3t::Event* selectedEvent() const;
	bool editable() const;
	bool sphereTakesTouches() const;
	void blob (SphereView::Blob, SphereView::Direction);
	void showSphere();
	void showTexts();
	void showValueFocus();
	void showKeys();
	void showValueReadout();
	void placePortrait();
	void placeLandscape (const decklayout::Editor&);
	void notifyOpen (bool);
	void lookOfKeys (juce::LookAndFeel*);

	DeckHost& host;
	EventStrip& strip;
	const EditorStyle style;
	juce::Component* coveredLibrary = nullptr;
	int stem = 0;
	int snapStep = 0;   // 0: off, else 1 + an index into PathRecorder::snapChoices()
	bool draggingWidth = false;
	std::optional<decklayout::Editor> landscapeEditor;
	bool focusedValueShown = false;
	// The landscape keys' one text size (wrapped at a space); the portrait keys keep the window's look.
	std::unique_ptr<juce::LookAndFeel> landscapeKeyLook;

	juce::Label header, startCaption, startValue, pathCaption, pathValue, notice, valueReadout;
	juce::TextButton closeButton { "CLOSE" };
	SphereView sphere { style };
	std::array<juce::TextButton, 3> viewKeys;
	StemKeys stems { style };
	juce::Slider width { juce::Slider::LinearHorizontal, juce::Slider::NoTextBox };
	juce::Label widthCaption;
	juce::TextButton recButton, snapButton, deletePathButton { "DELETE PATH" }, undoButton { "UNDO" }, redoButton { "REDO" };

	JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EventSheet)
};
