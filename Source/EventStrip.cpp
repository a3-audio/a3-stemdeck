// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "EventStrip.h"

#include "KnobSetup.h"
#include "SurfaceJuce.h"
#include "SurfaceLayout.h"
#include "Theme.h"
#include "Waveforms.h"

namespace
{
	// U+25C4 / U+25BA, in the block of the length keys' triangles (DejaVu Sans).
	const juce::String back = juce::String::fromUTF8 ("\xe2\x97\x84 ");
	const juce::String forward = juce::String::fromUTF8 (" \xe2\x96\xba");

	constexpr double beatsPerBar = motionlite::beatsPerBar;
	constexpr float noteFontShare = 0.32f;   // of the note's slot height: two short lines fit

	double nudgeBeats (EventStrip::Nudge which)
	{
		switch (which)
		{
			case EventStrip::Nudge::barBack:     return -beatsPerBar;
			case EventStrip::Nudge::beatBack:    return -1.0;
			case EventStrip::Nudge::beatForward: return 1.0;
			case EventStrip::Nudge::barForward:  return beatsPerBar;
		}
		return 0.0;
	}

	void setUpKey (juce::TextButton& key, const juce::String& name, juce::Colour lit)
	{
		key.setButtonText (name);
		key.setColour (juce::TextButton::buttonOnColourId, lit);
		key.setColour (juce::TextButton::textColourOnId, lit.contrasting());
		knobsetup::untabbableKey (key);
	}
}

EventStrip::EventStrip (DeckHost& deckHost, int index, int rowCount)
	: host (deckHost), deckIndex (index), rows (rowCount)
{
	setUpKey (rec, "3D REC", Theme::mute);   // not the top bar's REC, the recorder
	setUpKey (events, "EVENTS", Theme::deck (deckIndex));
	setUpKey (quantize, "QUANTIZE", Theme::deck (deckIndex));
	setUpKey (active, "ACTIVE", Theme::play);
	setUpKey (remove, "DELETE", Theme::mute);
	setUpKey (nudges[(size_t) Nudge::barBack], back + "1 BAR", Theme::loop);
	setUpKey (nudges[(size_t) Nudge::beatBack], back + "1 BEAT", Theme::loop);
	setUpKey (nudges[(size_t) Nudge::beatForward], "1 BEAT" + forward, Theme::loop);
	setUpKey (nudges[(size_t) Nudge::barForward], "1 BAR" + forward, Theme::loop);

	rec.onClick = [this] { toggleRecording(); };
	events.onClick = [this] { toggleEvents(); };
	quantize.onClick = [this] { toggleQuantize(); };
	active.onClick = [this] { toggleActive(); };
	remove.onClick = [this] { pressDelete(); };
	for (size_t n = 0; n < nudges.size(); ++n)
		nudges[n].onClick = [this, n] { nudge ((Nudge) n); };

	for (auto* key : { &rec, &events, &quantize, &active, &remove })
		addAndMakeVisible (key);
	for (auto& key : nudges)
		addAndMakeVisible (key);
	refresh();
}

EventStrip::~EventStrip()
{
	if (waveform == nullptr)
		return;
	waveform->onMarkerTapped = nullptr;
	waveform->setEvents (nullptr, -1);
	overview->setEvents (nullptr, -1);
	waveform->setPathMarkers (nullptr);
	overview->setPathMarkers (nullptr);
}

void EventStrip::showOn (ScrollingWaveform& shownOn, OverviewWaveform& alsoShownOn)
{
	waveform = &shownOn;
	overview = &alsoShownOn;
	waveform->onMarkerTapped = [this] (int index) { tapMarker (index); };
	showEvents();
}

//==============================================================================
void EventStrip::pressRecorded (int stem, motionlite::Shape shape, bool shift, std::uint64_t seed)
{
	const auto placed = host.placesPresses();
	switch (host.recordPress (stem, shape, shift, seed))
	{
		case TrackEvents::Record::added:        return placed ? selectRecorded() : showEvents();
		case TrackEvents::Record::occupied:     refused (slotTakenUntil); return;
		case TrackEvents::Record::full:         refused (listFullUntil); return;
		case TrackEvents::Record::notRecording:
		case TrackEvents::Record::noGrid:       return;
	}
}

// A placed event is set by hand, to be moved by hand: it is selected at once,
// so the nudge keys, ACTIVE and DELETE work on it without a tap on the marker.
void EventStrip::selectRecorded()
{
	const auto& event = host.lastRecorded();
	if (! event)
		return showEvents();
	selectSlot (std::make_pair (event->stem, event->beat));
}

int EventStrip::selected() const
{
	if (! selection)
		return -1;
	return host.trackEvents().list().indexAt (selection->first, selection->second);
}

// The first tap selects; a tap on the selected marker opens the sheet on its stem.
void EventStrip::tapMarker (int index)
{
	const auto& list = host.trackEvents().list().events();
	if (index >= 0 && index < (int) list.size() && index == selected() && onOpenSheet)
		return onOpenSheet (list[(size_t) index].stem);
	select (index);
}

void EventStrip::select (int index)
{
	const auto& list = host.trackEvents().list().events();
	if (index < 0 || index >= (int) list.size())
		return selectSlot (std::nullopt);
	selectSlot (std::make_pair (list[(size_t) index].stem, list[(size_t) index].beat));
}

void EventStrip::selectSlot (std::optional<std::pair<int, double>> slot)
{
	if (slot != selection)
		deleteArm.drop();
	selection = slot;
	focus.follow (editedKey());
	showLights();
	showEvents();
}

//==============================================================================
int EventStrip::shownIndex (int stem) const
{
	if (! host.loadedSet())
		return -1;
	return stemevents::shownInSettings (host.trackEvents().list(), stem, ! host.player().isPlaying(), host.playheadBeat());
}

std::optional<stemevents::Shot> EventStrip::shownShot (int stem) const
{
	const auto index = shownIndex (stem);
	if (index < 0)
		return std::nullopt;
	return stemevents::shotOf (host.trackEvents().list().events()[(size_t) index]);
}

// The slot stays, so no edit here can take another's: a refusal is only an
// out-of-range value, or nothing to change.
bool EventStrip::editShown (int stem, const stemevents::Shot& shot)
{
	const auto index = shownIndex (stem);
	if (index < 0)
		return false;
	if (! host.changeEvents ([index, shot] (stemevents::EventList& list) { return list.setShot (index, shot); }))
		return false;
	showEvents();
	return true;
}

//==============================================================================
// The document's own selection counts for the kinds the strip does not show: a shot is the
// strip's, so an undo that selects a shot in the document does not select it behind the strip.
int EventStrip::editedIndex() const
{
	const auto& doc = host.trackEvents().document();
	if (selection)
		return doc.indexAt (selection->first, selection->second, a3t::EventType::shot);
	const auto index = doc.selected();
	if (index < 0 || index >= (int) doc.events().size())
		return -1;
	const auto type = doc.events()[(size_t) index].type;
	return type != a3t::EventType::shot && valuefocus::isEditorKind (type) ? index : -1;
}

std::optional<valuefocus::Key> EventStrip::editedKey() const
{
	const auto index = editedIndex();
	if (index < 0)
		return std::nullopt;
	const auto& event = host.trackEvents().document().events()[(size_t) index];
	valuefocus::Key key;
	key.type = event.type;
	key.stem = event.stem;
	key.beat = event.beat;
	return key;
}

valuefocus::Value EventStrip::focusedValue() const
{
	return focus.focused (editedKey());
}

std::vector<EventStrip::ReadoutItem> EventStrip::readout() const
{
	const auto index = selected();
	if (index < 0)
		return {};
	const auto& event = host.trackEvents().list().events()[(size_t) index];
	const auto focused = focusedValue();
	const auto item = [focused] (valuefocus::Value which, const juce::String& value)
	{ return ReadoutItem { valuefocus::nameOf (which), value, focused == which, which }; };
	return { item (valuefocus::Value::length, OneShotKeys::lengthName (event.lengthBars)),
			 item (valuefocus::Value::speed, OneShotKeys::speedName (event.speed)) };
}

juce::String EventStrip::focusedName (valuefocus::Value value)
{
	return juce::String::fromUTF8 ("\xe2\x96\xba ") + valuefocus::nameOf (value);   // U+25BA, as the forward keys
}

void EventStrip::showChanges()
{
	showLights();
	showEvents();
	repaint (noteArea);
}

OneShotKeys::EventLink EventStrip::eventLink (int stem)
{
	return { [this, stem] { return shownShot (stem); },
			 [this, stem] (const stemevents::Shot& shot) { return editShown (stem, shot); } };
}

//==============================================================================
void EventStrip::toggleRecording()
{
	host.setRecording (! host.isRecording());
	showLights();
}

void EventStrip::toggleEvents()
{
	auto& motion = host.spatialPorts().motion();
	motion.setEventsEnabled (! motion.eventsEnabled());
	showLights();
}

void EventStrip::toggleQuantize()
{
	auto& player = host.player();
	player.setQuantize (! player.quantizeRequested());
	showLights();
}

// Whole beats from where the event stands; a taken slot keeps it where it is.
bool EventStrip::nudge (Nudge which)
{
	const auto index = selected();
	if (index < 0)
		return false;
	const auto beats = nudgeBeats (which);
	if (! host.changeEvents ([index, beats] (stemevents::EventList& list) { return list.nudge (index, beats); }))
	{
		refused (slotTakenUntil);
		return false;
	}
	selection->second += beats;
	showLights();
	showEvents();
	return true;
}

void EventStrip::toggleActive()
{
	const auto index = selected();
	if (index < 0)
		return;
	const auto nowActive = host.trackEvents().list().events()[(size_t) index].active;
	host.changeEvents ([index, nowActive] (stemevents::EventList& list) { return list.setActive (index, ! nowActive); });
	showLights();
	showEvents();
}

void EventStrip::pressDelete()
{
	const auto index = selected();
	if (index < 0)
		return;
	deleteArm.press (secondsNow());
	if (deleteArm.confirmed())
	{
		host.changeEvents ([index] (stemevents::EventList& list) { return list.remove (index); });
		return selectSlot (std::nullopt);
	}
	showLights();
}

void EventStrip::undo()
{
	if (host.undoEvents())
		steppedThroughHistory();
}

void EventStrip::redo()
{
	if (host.redoEvents())
		steppedThroughHistory();
}

// The list is another one now: a selected slot an undo emptied goes, and an
// armed DELETE lets go, so its second press never hits what the DJ did not arm.
void EventStrip::steppedThroughHistory()
{
	deleteArm.drop();
	if (selection && selected() < 0)
		selection.reset();
	focus.follow (editedKey());
	showLights();
	showEvents();
}

void EventStrip::refused (double& noteUntil)
{
	noteUntil = secondsNow() + refusedNoteSeconds;
	repaint();
}

//==============================================================================
juce::String EventStrip::note() const
{
	if (! host.loadedSet())
		return {};
	if (secondsNow() < slotTakenUntil)
		return "SLOT TAKEN";
	if (secondsNow() < listFullUntil)
		return "LIST FULL";
	const auto status = host.trackEvents().status();
	const auto sidecar = host.trackEvents().sidecarAtFault();   // an .a3mkv's own events still play
	if (status == stemevents::Status::newer)
		return sidecar ? "NEWER SIDECAR" : "NEWER FILE";
	if (status == stemevents::Status::damaged)
		return sidecar ? "SIDECAR DAMAGED" : "FILE DAMAGED";
	if (! host.hasGrid())
		return "NO GRID";
	if (host.eventsNote())
		return "NOT SAVED";
	return {};
}

void EventStrip::refresh()
{
	// A new track: its events are others, so nothing stays selected or armed.
	if (host.loadGeneration() != seenGeneration)
	{
		seenGeneration = host.loadGeneration();
		selection.reset();
		deleteArm.drop();
	}
	if (selection && selected() < 0)
		selection.reset();
	focus.follow (editedKey());
	// A grid lost (a set without one) ends the recording.
	if (host.isRecording() && ! host.hasGrid())
		host.setRecording (false);
	showLights();
	// Every edit here shows itself; a track change, or a list that grew or
	// shrank, is shown on the tick (the waveform keeps its marker times
	// until told).
	if (shownGeneration != seenGeneration || shownCount != host.trackEvents().list().events().size()
		|| shownSelected != selected() || shownPathCount != host.pathMarkers().size())
		showEvents();
	repaint (noteArea);
}

void EventStrip::showLights()
{
	const auto grid = host.hasGrid();
	const auto index = selected();
	const auto hasSelection = index >= 0;

	for (auto* key : { &rec, &events, &quantize })
		key->setEnabled (grid);
	rec.setToggleState (grid && host.isRecording(), juce::dontSendNotification);
	events.setToggleState (grid && host.spatialPorts().motion().eventsEnabled(), juce::dontSendNotification);
	quantize.setToggleState (host.player().quantize(), juce::dontSendNotification);

	for (auto* key : { &active, &remove })
		key->setEnabled (hasSelection);
	for (auto& key : nudges)
		key.setEnabled (hasSelection);
	active.setToggleState (hasSelection && host.trackEvents().list().events()[(size_t) index].active, juce::dontSendNotification);
	remove.setToggleState (hasSelection && deleteArm.armed (secondsNow()), juce::dontSendNotification);
}

void EventStrip::showEvents()
{
	shownGeneration = seenGeneration;
	shownCount = host.trackEvents().list().events().size();
	shownSelected = selected();
	shownPathCount = host.pathMarkers().size();
	if (waveform != nullptr)
	{
		waveform->setEvents (&host.trackEvents().list(), shownSelected);
		overview->setEvents (&host.trackEvents().list(), shownSelected);
		waveform->setPathMarkers (&host.pathMarkers());
		overview->setPathMarkers (&host.pathMarkers());
	}
}

//==============================================================================
void EventStrip::paint (juce::Graphics& g)
{
	// A card in the panel's grey, as the stem columns and the deck card stand on.
	const auto tile = getLocalBounds().toFloat();
	g.setColour (Theme::panel);
	g.fillRoundedRectangle (tile, Theme::corner (tile));

	if (noteArea.isEmpty())
		return;
	const auto text = note();
	if (text.isNotEmpty())
	{
		g.setColour (Theme::cue);
		g.setFont (juce::FontOptions ((float) noteArea.getHeight() * noteFontShare, juce::Font::bold));
		g.drawFittedText (text, noteArea, juce::Justification::centred, 2, 0.7f);
		return;
	}
	paintReadout (g);
}

// One line a value, as the note's two lines: the focused one lit and marked, the other dim.
void EventStrip::paintReadout (juce::Graphics& g)
{
	const auto items = readout();
	if (items.empty())
		return;
	auto area = noteArea;
	const auto line = area.getHeight() / (int) items.size();
	g.setFont (juce::FontOptions ((float) noteArea.getHeight() * noteFontShare, juce::Font::bold));
	for (const auto& item : items)
	{
		g.setColour (item.focused ? Theme::text : Theme::textDim);
		const auto text = (item.focused ? focusedName (item.which) : item.name) + " " + item.value;
		g.drawFittedText (text, area.removeFromTop (line), juce::Justification::centred, 1, 0.7f);
	}
}

void EventStrip::resized()
{
	const auto keys = surface::eventStrip (surface::fromJuce (getLocalBounds()), surface::metrics (getParentWidth()), rows);
	const auto place = [] (juce::Component& c, const surface::Rect& r) { c.setBounds (surface::toJuce (r)); };
	place (rec, keys.rec);
	place (events, keys.events);
	place (quantize, keys.quantize);
	place (active, keys.active);
	place (remove, keys.remove);
	for (size_t n = 0; n < nudges.size(); ++n)
		place (nudges[n], keys.nudge[n]);
	noteArea = surface::toJuce (keys.note);
}
