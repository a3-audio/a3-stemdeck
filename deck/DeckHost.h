// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>
#include "GridAction.h"
#include "DeckSpatialPorts.h"
#include "DeckSession.h"
#include "StemDeckPlayer.h"
#include "TempoAnalysis.h"
#include "EventMarkers.h"
#include "TrackEvents.h"

#include <functional>
#include <optional>
#include <vector>

// One deck as every screen needs it: its player, its spatial ports, the set
// it holds, the beat grid found for it in the background (and corrected by
// hand), its sections, and its part of the session. Two of them make the
// two-deck screen; the one-deck screen (-bformat) has one. What spans decks
// -- the buses, sync, Auto DJ, the master -- is not here.
//
// The analysis pool and the cache are shared by the decks of a screen. The
// analysis reports on the message thread; a result for a set no longer
// loaded is dropped.
class DeckHost
{
public:
	// The cache lives beside the app's settings and outlives the deck. The
	// layout: where the deck's spatial ports lie in what render() writes.
	DeckHost (juce::AudioFormatManager&, juce::ThreadPool& analysisPool, AnalysisCache&,
	          outputs::SpatialLayout = outputs::twoDeckSpatialLayout());
	~DeckHost();

	// The deck panel's "analysing" light; and a grid stored in the cache,
	// which the library shows.
	std::function<void (bool analysing)> onAnalysing;
	std::function<void()> onAnalysisStored;

	StemDeckPlayer& player() { return deckPlayer; }
	const StemDeckPlayer& player() const { return deckPlayer; }
	DeckSpatialPorts& spatialPorts() { return ports; }
	const DeckSpatialPorts& spatialPorts() const { return ports; }

	// Builds the spatial engine; an error, and silent spatial ports, if IEM refuses.
	juce::String createSpatial() { return ports.create(); }

	//==============================================================================
	// Audio: allocates the deck's stem pairs, then fills them each block and
	// writes the layout's channels from `firstChannel` on in `spatialOutputs`.
	bool prepare (double sampleRate, int samplesPerBlockExpected);   // false, nothing done, for a block of 0
	const juce::AudioBuffer<float>& render (juce::AudioBuffer<float>& spatialOutputs, int firstChannel, int numSamples);
	// Only the stems (after the stem knob and the mute), no spatial ports: Output: Stereo.
	const juce::AudioBuffer<float>& renderStems (int numSamples);
	void releaseResources() { deckPlayer.releaseResources(); }

	//==============================================================================
	// Loads the set and starts on its grid: an .a3mkv's own (with its memory
	// cue), else from the cache, else analysed.
	// An error, and nothing changed, if the player refuses it.
	juce::String load (const StemSet& set);
	const std::optional<StemSet>& loadedSet() const { return set; }
	const juce::String& loadedSetId() const { return setId; }   // StemLibrary's id: the first stem's path
	int loadGeneration() const { return generation; }            // counts loads: results for an older one are dropped
	const std::vector<sections::Bar>& sectionBars() const { return bars; }

	// CONTINUE (PlayMode.h): the set the player goes on with at its end,
	// staged with its cached grid; and, once the player has handed over,
	// that set taken on as loaded (true once per change), the old one freed.
	juce::String stageNext (const StemSet& next);
	void clearStaged();
	juce::String stagedSetId() const;   // empty: none
	bool followHandover();

	// Grid Adjust (GridAction): the edit kept in the cache as a
	// correction (an .a3mkv's in its sidecar), RESET back to the analysed
	// grid (an .a3mkv's own). SHIFT GRID needs the
	// leader's beat phase now (the other deck, or the Pioneer master);
	// without it nothing happens. True if the grid was changed.
	bool editGrid (GridAction action, double seconds, std::optional<double> leaderBeatPhase);

	//==============================================================================
	// The deck's part of the session: where it was, its loop and cue, each
	// stem's spatial values. The set itself, the panel and the mixer strip
	// are the screen's.
	void gather (DeckSession&) const;
	void restoreSpatial (const DeckSession&);     // before the set is loaded; also EVENTS and QUANTIZE, set or not
	void restoreTransport (const DeckSession&);   // after it is

	//==============================================================================
	// The held set's events (TrackEvents.h). 3D REC needs a grid: without one it
	// stays off and the note says "no grid". It is the deck's one REC (plan 12,
	// Task 12.5): the strip's 3D REC, the sheet's REC and the REC key all show and
	// flip it; armed, pad presses record shots and the sheet's sphere records paths. A recorded press lands where the
	// live press starts (EventRecorder.h); while the deck stands it is placed at
	// the playhead instead (eventAtPlayhead) and plays nothing. An occupied
	// slot is refused.
	void setRecording (bool on);
	bool isRecording() const { return events.isRecording(); }
	bool hasGrid() const;   // a set is loaded and has a beat grid
	TrackEvents::Record recordPress (int stem, motionlite::Shape, bool shift, std::uint64_t seed);
	// True while a pad press only places an event and plays nothing
	// (OneShotKeys::placesOnly): 3D REC on, the deck standing.
	bool placesPresses() const;
	// The event the last recordPress added; none if it added nothing.
	const std::optional<stemevents::Event>& lastRecorded() const { return recorded; }
	// The event strip's edits (nudge, active, delete); saved like a recording.
	bool changeEvents (const std::function<bool (stemevents::EventList&)>& edit);
	const TrackEvents& trackEvents() const { return events; }
	// The track's edits back and forth (TrackEvents::undo/redo): every record and
	// change since the load, one step each; saved like a change. False, and nothing
	// done, when there is nothing to undo or redo (a new load clears the history).
	bool undoEvents();
	bool redoEvents();
	bool canUndoEvents() const { return events.canUndo(); }
	bool canRedoEvents() const { return events.canRedo(); }
	// The held set's position and width changes as markers for the waveforms: a copy of the
	// tables the motion plays, made once per load on the message thread (empty for a set
	// that is not an .a3mkv); the waveforms never read the audio thread's tables.
	const std::vector<eventmarkers::Marker>& pathMarkers() const { return pathMarkerList; }
	std::optional<juce::String> eventsNote() const;

	// The editor sheet's 3D REC (TrackEvents::recPress: SphereRec's rules, one undo step per
	// gesture) at the playhead, playing or standing as the deck is at the press; saved like a
	// change. While a gesture is held a timer of the deck's own ticks it (a held blob keeps
	// recording) and drains the publisher recDrainHz times a second, so the motion follows the
	// path as it grows; it stops with the release. False, with recNotice() saying why, when the
	// press edited nothing.
	bool recPress (SphereRec::Target, SphereRec::Value, int stem);
	void recMove (SphereRec::Value);
	void recRelease();
	bool recPressed() const { return events.recPressed(); }
	juce::String recNotice() const { return events.recNotice(); }
	bool recDrainRunning() const { return recDrainer.isTimerRunning(); }
	void setRecSnap (std::optional<double> divisionBeats) { events.setRecSnap (divisionBeats); }
	static constexpr int recDrainHz = 30;
	// The sheet's edits of positions and widths (TrackEvents::changeDocument); saved like a change.
	bool changeDocument (const std::function<bool (EventDocument&)>& edit);
	// A gesture's edits (changeEvents, changeDocument) as one undo step (TrackEvents::joinGesture).
	void joinGesture (long long& gestureMark, const std::function<void()>& edits) { events.joinGesture (gestureMark, edits); }
	// The sheet's event: the document's selection (no edit, nothing saved).
	void selectInDocument (int index) { events.selectInDocument (index); }
	// The playhead's beat on the grid now; not finite without one (stemevents::noBeat).
	double playheadBeat() const;

private:
	// Checks a few times a second while events wait to be saved; stops when written.
	struct EventsSaver : juce::Timer
	{
		std::function<bool()> save;   // true when nothing is left to save
		void timerCallback() override;
	};

	void takeOn (const StemSet& newSet);
	bool stepEvents (bool stepped);
	std::optional<BeatGrid> gridFor (const StemSet& next) const;
	double playheadNow() const;
	void startAnalysis();
	void startDownbeatAnalysis();
	void startSectionAnalysis (const BeatGrid& grid);
	void rebuildSections();
	void setAnalysing (bool analysing);
	void analysisStored();

	juce::AudioFormatManager& formats;
	juce::ThreadPool& pool;
	AnalysisCache& analysisCache;

	StemDeckPlayer deckPlayer { formats };
	DeckSpatialPorts ports;
	std::vector<eventmarkers::Marker> pathMarkerList;   // before events: its callbacks fill it
	TrackEvents events;   // after ports: it feeds ports.motion()
	std::optional<stemevents::Event> recorded;
	juce::AudioBuffer<float> stemPairs;   // StemDeckPlayer::numOutputChannels

	std::optional<StemSet> set;
	juce::String setId;
	int generation = 0;
	std::optional<StemSet> stagedSet;
	int seenHandovers = 0;
	std::optional<sections::Features> features;
	std::vector<sections::Bar> bars;

	// What the session held for each stem's spatial values, kept for a deck
	// without a spatial engine, which would otherwise save the defaults.
	decltype (DeckSession::stems) restoredSpatial {};

	// While a sheet's REC gesture is held: ticks it and drains the publisher.
	struct RecDrainer : juce::Timer
	{
		std::function<bool()> tick;   // false when the gesture is over
		void timerCallback() override;
	};

	EventsSaver eventsSaver;   // destroyed before `events`, whose destructor flushes
	RecDrainer recDrainer;     // likewise

	JUCE_DECLARE_WEAK_REFERENCEABLE (DeckHost)
	JUCE_DECLARE_NON_COPYABLE (DeckHost)
};
