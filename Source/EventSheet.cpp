// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "EventSheet.h"

#include "EventStrip.h"
#include "KnobSetup.h"
#include "MotionLite.h"
#include "SurfaceLayout.h"
#include "Theme.h"

#include <PathRecorder.h>
#include <StemDirections.h>

#include <cmath>
#include <limits>

namespace
{
	constexpr int viewGroup = 31;
	const char* const viewNames[] = { "TOP", "SIDE", "3D" };   // SphereView::View top, side, tilt

	// Shares: the rows of the right column, the sphere of the sheet's width, the middle column of a row.
	constexpr int rowCount = 5;
	constexpr float sphereWidthShare = 0.47f;
	constexpr float middleInRows = 1.45f;
	constexpr float closeInRows = 1.4f;
	constexpr float historyKeyInRows = 1.05f;
	constexpr float widthCaptionShare = 0.32f;
	constexpr float textShare = 0.3f;      // of a row: captions, values
	constexpr float headerShare = 0.32f;   // of a row: the header's line
	constexpr float noticeShare = 0.3f;    // of the sphere: the reason drawn over its foot
	constexpr float noticeBacking = 0.88f;
	constexpr float dimAlpha = 0.35f;      // a control that cannot act now, as a disabled key draws
	constexpr float viewLift = 0.28f;      // the shown view's face: a lighter step, not a hue

	// The editor's marks on the 7" panel, seen from arm's length: a third larger than on a desktop.
	constexpr float touchScale = 1.3f;

	EditorStyle styleFromTheme()
	{
		EditorStyle s;
		s.background = Theme::background;
		s.panel = Theme::panel;
		s.outline = Theme::outline;
		s.text = Theme::text;
		s.textDim = Theme::textDim;
		s.rec = Theme::mute;   // the strip's 3D REC
		for (int i = 0; i < (int) s.stems.size(); ++i)
			s.stems[(size_t) i] = Theme::stem (i);
		s.scale = touchScale;
		return s;
	}

	void setUpKey (juce::TextButton& key, juce::Colour lit)
	{
		key.setColour (juce::TextButton::buttonOnColourId, lit);
		key.setColour (juce::TextButton::textColourOnId, lit.contrasting());
		knobsetup::untabbableKey (key);
	}

	// Signed whole degrees, as a DJ reads them off: "-42°", "+18°".
	juce::String degrees (double value, bool signedValue)
	{
		const auto whole = (int) std::lround (value);
		return (signedValue && whole > 0 ? "+" : "") + juce::String (whole) + juce::String::fromUTF8 ("\xc2\xb0");
	}

	// Bars and beats as the deck counts them: bar 57, its first beat, is "57.1".
	juce::String barText (double beat)
	{
		const auto perBar = (long long) motionlite::beatsPerBar;
		const auto whole = (long long) std::floor (beat + 1e-9);
		const auto bar = (long long) std::floor ((double) whole / (double) perBar);
		return juce::String (bar + 1) + "." + juce::String (whole - bar * perBar + 1);
	}

	std::vector<SphereView::Direction> viewDirections (const std::vector<StemDirection>& from)
	{
		std::vector<SphereView::Direction> to;
		to.reserve (from.size());
		for (const auto& d : from)
			to.push_back ({ d.azimuth, d.elevation });
		return to;
	}
}

EventSheet::EventSheet (DeckHost& deckHost, EventStrip& eventStrip, int deckIndex)
	: host (deckHost), strip (eventStrip), style (styleFromTheme())
{
	setOpaque (true);
	setVisible (false);

	header.setColour (juce::Label::textColourId, Theme::text);
	for (auto* caption : { &startCaption, &pathCaption, &widthCaption })
		caption->setColour (juce::Label::textColourId, Theme::textDim);
	for (auto* value : { &startValue, &pathValue })
		value->setColour (juce::Label::textColourId, Theme::text);
	pathCaption.setText ("PATH", juce::dontSendNotification);
	notice.setColour (juce::Label::textColourId, Theme::cue);
	notice.setColour (juce::Label::backgroundColourId, Theme::panel.withAlpha (noticeBacking));
	notice.setJustificationType (juce::Justification::centred);
	for (auto* label : { &header, &startCaption, &startValue, &pathCaption, &pathValue, &notice, &widthCaption })
	{
		label->setInterceptsMouseClicks (false, false);
		label->setBorderSize ({});
		addAndMakeVisible (label);
	}

	setUpKey (closeButton, Theme::text);
	closeButton.onClick = [this] { close(); };

	sphere.setTabsShown (false);
	sphere.onBlob = [this] (SphereView::Blob phase, SphereView::Direction direction) { blob (phase, direction); };
	addAndMakeVisible (sphere);
	notice.toFront (false);

	for (size_t v = 0; v < viewKeys.size(); ++v)
	{
		auto& key = viewKeys[v];
		key.setButtonText (viewNames[v]);
		key.setRadioGroupId (viewGroup);
		key.setClickingTogglesState (true);
		setUpKey (key, Theme::background.overlaidWith (Theme::text.withAlpha (viewLift)));
		key.setColour (juce::TextButton::textColourOnId, Theme::text);
		key.onClick = [this, v] { pressView ((SphereView::View) v); };
		addAndMakeVisible (key);
	}

	stems.onPressed = [this] (int pressed) { pressStem (pressed); };
	addAndMakeVisible (stems);

	width.setRange (a3t::minWidthDegrees, a3t::maxWidthDegrees, 1.0);
	width.setColour (juce::Slider::trackColourId, Theme::text.withAlpha (viewLift));
	width.setColour (juce::Slider::thumbColourId, Theme::text);
	width.onDragStart = [this] { dragWidth (Drag::begin, width.getValue()); };
	width.onValueChange = [this] { if (draggingWidth) dragWidth (Drag::move, width.getValue()); };
	width.onDragEnd = [this] { dragWidth (Drag::end, width.getValue()); };
	width.setMouseClickGrabsKeyboardFocus (false);
	addAndMakeVisible (width);

	recButton.setButtonText (juce::String::fromUTF8 ("\xe2\x97\x8f REC"));
	setUpKey (recButton, Theme::mute);
	setUpKey (snapButton, Theme::deck (deckIndex));   // the deck's QUANTIZE colour: snapping in time
	for (auto* key : { &deletePathButton, &undoButton, &redoButton })
		setUpKey (*key, Theme::text);
	recButton.onClick = [this] { pressRec(); };
	snapButton.onClick = [this] { pressSnap(); };
	deletePathButton.onClick = [this] { pressDeletePath(); };
	undoButton.onClick = [this] { pressUndo(); };
	redoButton.onClick = [this] { pressRedo(); };
	for (auto* key : { &closeButton, &recButton, &snapButton, &deletePathButton, &undoButton, &redoButton })
		addAndMakeVisible (key);

	notice.toFront (false);
	showKeys();
}

EventSheet::~EventSheet()
{
	stopTimer();
}

//==============================================================================
void EventSheet::open (int newStem)
{
	stem = juce::jlimit (0, StemKeys::count - 1, newStem);
	stems.setSelected (stem);
	selectInEffect();
	setVisible (true);
	toFront (false);
	if (coveredLibrary != nullptr)
		coveredLibrary->setVisible (false);
	refresh();
	startTimerHz (refreshHz);
}

// A gesture still held ends, so its undo step closes; nothing else of the deck is touched.
void EventSheet::close()
{
	if (! isVisible())
		return;
	stopTimer();
	if (host.recPressed())
		host.recRelease();
	draggingWidth = false;
	setVisible (false);
	if (coveredLibrary != nullptr)
		coveredLibrary->setVisible (true);
}

void EventSheet::openOrClose (int newStem)
{
	if (isOpen())
		close();
	else
		open (newStem);
}

//==============================================================================
// The stem's Pos set in effect at the playhead: the one the DJ hears it from now. The deck's strip
// selects shots only, so the sheet chooses its event itself.
void EventSheet::selectInEffect()
{
	const auto& events = host.trackEvents().document().events();
	const auto beat = host.playheadBeat();
	auto found = -1;
	if (std::isfinite (beat))
		for (int i = 0; i < (int) events.size(); ++i)
			if (events[(size_t) i].type == a3t::EventType::setpos && events[(size_t) i].stem == stem
				&& events[(size_t) i].beat <= beat + EventDocument::slotTolerance)
				found = i;
	host.selectInDocument (found);
}

// The document's selection, while it is one of this stem's positions or widths.
int EventSheet::selectedIndex() const
{
	const auto& doc = host.trackEvents().document();
	const auto index = doc.selected();
	if (index < 0 || index >= (int) doc.events().size())
		return -1;
	const auto& event = doc.events()[(size_t) index];
	const auto kind = event.type == a3t::EventType::setpos || event.type == a3t::EventType::setwidth;
	return kind && event.stem == stem ? index : -1;
}

const a3t::Event* EventSheet::selectedEvent() const
{
	const auto index = selectedIndex();
	return index < 0 ? nullptr : &host.trackEvents().document().events()[(size_t) index];
}

juce::String EventSheet::reason() const
{
	if (! host.loadedSet())
		return "NO TRACK";
	if (! host.hasGrid())
		return "NO GRID: events are placed in beats";
	const auto why = host.trackEvents().cannotKeep (a3t::EventType::setpos);
	return why.empty() ? juce::String() : juce::String (why).toUpperCase();
}

bool EventSheet::editable() const
{
	return reason().isEmpty();
}

// Standing, a touch sets the start; playing, it records only with REC on, else the sphere only shows.
bool EventSheet::sphereTakesTouches() const
{
	return editable() && (! host.player().isPlaying() || host.isRecording());
}

std::optional<double> EventSheet::snap() const
{
	if (snapStep <= 0)
		return std::nullopt;
	return PathRecorder::snapChoices()[(size_t) (snapStep - 1)];
}

//==============================================================================
void EventSheet::pressStem (int pressed)
{
	if (pressed < 0 || pressed >= StemKeys::count || pressed == stem)
		return stems.setSelected (stem);
	if (host.recPressed())
		host.recRelease();
	stem = pressed;
	stems.setSelected (stem);
	selectInEffect();
	refresh();
}

void EventSheet::pressView (SphereView::View view)
{
	sphere.setView (view);
	showKeys();
}

void EventSheet::blob (SphereView::Blob phase, SphereView::Direction direction)
{
	if (phase == SphereView::Blob::down && ! sphereTakesTouches())
		return;
	SphereRec::Value value;
	value.azimuth = direction.azimuth;
	value.elevation = direction.elevation;
	switch (phase)
	{
		case SphereView::Blob::down: host.recPress (SphereRec::Target::position, value, stem); break;
		case SphereView::Blob::move: host.recMove (value); break;
		case SphereView::Blob::up:   host.recRelease(); break;
	}
	refresh();
}

void EventSheet::dragWidth (Drag drag, double newWidth)
{
	SphereRec::Value value;
	value.width = newWidth;
	switch (drag)
	{
		case Drag::begin:
			if (! sphereTakesTouches())
				return;
			draggingWidth = true;
			host.recPress (SphereRec::Target::width, value, stem);
			break;
		case Drag::move:
			if (draggingWidth)
				host.recMove (value);
			break;
		case Drag::end:
			if (! draggingWidth)
				return;
			draggingWidth = false;
			host.recRelease();
			break;
	}
	refresh();
}

// The strip's own toggle (DeckHost::setRecording lets a held gesture go when it turns off), so its
// key lights at once too.
void EventSheet::pressRec()
{
	if (! editable())
		return;
	strip.toggleRecording();
	refresh();
}

void EventSheet::pressSnap()
{
	snapStep = (snapStep + 1) % ((int) PathRecorder::snapChoices().size() + 1);
	host.setRecSnap (snap());
	refresh();
}

void EventSheet::pressDeletePath()
{
	const auto index = selectedIndex();
	if (index < 0 || ! editable())
		return;
	host.changeDocument ([index] (EventDocument& doc)
	{
		auto changed = doc.events()[(size_t) index];
		changed.path.clear();
		changed.widthPath.clear();
		if (changed == doc.events()[(size_t) index])
			return false;
		changed.origin = a3t::Origin::hand;
		return doc.replaceEvent (index, std::move (changed)).ok();
	});
	refresh();
}

// Through the strip, so its selection never dangles and an armed DELETE lets go (EventStrip::undo).
void EventSheet::pressUndo()
{
	strip.undo();
	refresh();
}

void EventSheet::pressRedo()
{
	strip.redo();
	refresh();
}

//==============================================================================
void EventSheet::refresh()
{
	showSphere();
	showTexts();
	showKeys();
}

void EventSheet::showSphere()
{
	const auto& events = host.trackEvents().document().events();
	const auto playhead = host.playheadBeat();
	const auto beat = std::isfinite (playhead) ? playhead : std::numeric_limits<double>::lowest();
	sphere.setDirections (directionsAt (events, StemKeys::count, beat));
	sphere.setSelectedStem (stem);

	std::vector<std::vector<SphereView::Direction>> trails ((size_t) StemKeys::count);
	std::vector<SphereView::Direction> marks;
	if (const auto* event = selectedEvent())
	{
		trails[(size_t) stem] = viewDirections (trailOf (*event));
		if (const auto step = snap())
			marks = viewDirections (snapMarksAt (events, selectedIndex(), *step));
	}
	sphere.setTrails (std::move (trails));
	sphere.setSnapMarks (std::move (marks));
	// A held blob keeps the sphere armed: disarming it would drop the gesture's cursor.
	if (! host.recPressed())
		sphere.setRecArmed (sphereTakesTouches());
	if (! draggingWidth)
		width.setValue (a3t::poseAt (events, stem, beat, {}).width, juce::dontSendNotification);
}

void EventSheet::showTexts()
{
	const auto* event = selectedEvent();
	const auto playhead = host.playheadBeat();
	const auto dot = juce::String::fromUTF8 ("  \xc2\xb7  ");
	auto line = "STEM " + juce::String (stem + 1);
	if (event != nullptr)
		line += dot + (event->type == a3t::EventType::setwidth ? "WIDTH SET" : "POS SET") + dot + "BAR " + barText (event->beat);
	else
		line += dot + "NO POS SET" + (std::isfinite (playhead) ? dot + "BAR " + barText (playhead) : juce::String());
	header.setText (line, juce::dontSendNotification);
	widthCaption.setText ("WIDTH " + degrees (width.getValue(), false), juce::dontSendNotification);

	juce::String start = juce::String::fromUTF8 ("\xe2\x80\x93"), path = "NONE";
	if (event != nullptr)
	{
		const auto isWidth = event->type == a3t::EventType::setwidth;
		start = isWidth ? degrees (event->width, false)
						: degrees (event->azimuth, true) + "  " + degrees (event->elevation, true);
		const auto points = isWidth ? event->widthPath.size() : event->path.size();
		const auto last = isWidth ? (event->widthPath.empty() ? 0.0 : event->widthPath.back().beatOffset)
								  : (event->path.empty() ? 0.0 : event->path.back().beatOffset);
		if (host.recPressed() && host.player().isPlaying())
			path = "REC  " + juce::String ((int) points) + " PTS";
		else if (points > 0)
			path = juce::String ((int) points) + " PTS TO " + barText (event->beat + last);
	}
	startValue.setText (start, juce::dontSendNotification);
	pathValue.setText (path, juce::dontSendNotification);
	showValueFocus();

	const auto why = reason().isNotEmpty() ? reason() : host.recNotice().toUpperCase();
	notice.setText (why, juce::dontSendNotification);
	notice.setVisible (why.isNotEmpty());
}

// The start value is what the value encoder turns on a width set: the caption names it while it is
// the editor's selection and focused, lit and marked as the strip marks its own.
void EventSheet::showValueFocus()
{
	const auto index = selectedIndex();
	const auto focused = index >= 0 && strip.editedIndex() == index && strip.focusedValue() != valuefocus::Value::none;
	startCaption.setText (focused ? EventStrip::focusedName (strip.focusedValue()) : juce::String ("START"),
						  juce::dontSendNotification);
	startCaption.setColour (juce::Label::textColourId, focused ? Theme::text : Theme::textDim);
}

void EventSheet::showKeys()
{
	const auto canEdit = editable();
	const auto takesTouches = sphereTakesTouches();
	const auto* event = selectedEvent();
	const auto hasPath = event != nullptr && ! (event->path.empty() && event->widthPath.empty());

	recButton.setEnabled (canEdit);
	recButton.setToggleState (host.isRecording(), juce::dontSendNotification);
	snapButton.setEnabled (canEdit);
	snapButton.setToggleState (snapStep > 0, juce::dontSendNotification);
	snapButton.setButtonText (snap() ? "SNAP " + juce::String (PathRecorder::snapName (*snap())) : juce::String ("SNAP OFF"));
	deletePathButton.setEnabled (canEdit && hasPath);
	undoButton.setEnabled (host.canUndoEvents());
	redoButton.setEnabled (host.canRedoEvents());
	stems.setKeysEnabled (host.loadedSet().has_value());
	// A slider draws the same enabled or not: dimmed, it does not look like it would act.
	width.setEnabled (takesTouches || draggingWidth);
	width.setAlpha (takesTouches || draggingWidth ? 1.0f : dimAlpha);
	for (size_t v = 0; v < viewKeys.size(); ++v)
		viewKeys[v].setToggleState ((int) sphere.view() == (int) v, juce::dontSendNotification);
}

//==============================================================================
void EventSheet::paint (juce::Graphics& g)
{
	g.fillAll (Theme::panel);
	g.setColour (Theme::outline);
	g.fillRect (getLocalBounds().removeFromTop (surface::hairline (getHeight())));
}

void EventSheet::resized()
{
	const auto gap = surface::metrics (getParentWidth() > 0 ? getParentWidth() : getWidth()).gap;
	auto inner = getLocalBounds().reduced (gap);
	const auto row = (inner.getHeight() - (rowCount - 1) * gap) / rowCount;
	const auto rowAt = [&] (juce::Rectangle<int> column, int index) { return column.withY (inner.getY() + index * (row + gap)).withHeight (row); };

	// The sphere takes the sheet's whole height below its edge: it paints the sheet's own ground.
	const auto edge = surface::hairline (getHeight());
	const auto side = juce::jmin (getHeight() - edge, juce::roundToInt ((float) inner.getWidth() * sphereWidthShare));
	const auto sphereArea = juce::Rectangle<int> (inner.getX(), edge + (getHeight() - edge - side) / 2, side, side);
	inner.removeFromLeft (side);
	sphere.setBounds (sphereArea);
	notice.setBounds (sphereArea.withTrimmedTop (juce::roundToInt ((float) side * (1.0f - noticeShare))));
	inner.removeFromLeft (gap);

	const auto middle = inner.removeFromLeft (juce::roundToInt ((float) row * middleInRows));
	inner.removeFromLeft (gap);
	for (int v = 0; v < (int) viewKeys.size(); ++v)
		viewKeys[(size_t) v].setBounds (rowAt (middle, v));
	auto readouts = middle.withY (inner.getY() + 3 * (row + gap)).withBottom (inner.getBottom());
	const auto line = readouts.getHeight() / 4;
	for (auto* label : { &startCaption, &startValue, &pathCaption, &pathValue })
		label->setBounds (readouts.removeFromTop (line));

	auto top = rowAt (inner, 0);
	closeButton.setBounds (top.removeFromRight (juce::roundToInt ((float) row * closeInRows)));
	top.removeFromRight (gap);
	header.setBounds (top);
	stems.setBounds (rowAt (inner, 1));
	auto widthRow = rowAt (inner, 2);
	widthCaption.setBounds (widthRow.removeFromLeft (juce::roundToInt ((float) widthRow.getWidth() * widthCaptionShare)));
	width.setBounds (widthRow);
	auto recRow = rowAt (inner, 3);
	recButton.setBounds (recRow.removeFromLeft ((recRow.getWidth() - gap) / 2));
	recRow.removeFromLeft (gap);
	snapButton.setBounds (recRow);
	auto lastRow = rowAt (inner, 4);
	const auto historyKey = juce::roundToInt ((float) row * historyKeyInRows);
	redoButton.setBounds (lastRow.removeFromRight (historyKey));
	lastRow.removeFromRight (gap);
	undoButton.setBounds (lastRow.removeFromRight (historyKey));
	lastRow.removeFromRight (gap);
	deletePathButton.setBounds (lastRow);

	const auto text = juce::FontOptions ((float) row * textShare);
	for (auto* label : { &startCaption, &startValue, &pathCaption, &pathValue, &widthCaption, &notice })
		label->setFont (text);
	header.setFont (juce::FontOptions ((float) row * headerShare, juce::Font::bold));
	header.setMinimumHorizontalScale (0.6f);
}
