// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "A3tAdapter.h"
#include "StemEventsFile.h"

#include <a3t/Json.h>   // a3t::Status
#include <a3t/Model.h>
#include <juce_core/juce_core.h>

#include <functional>
#include <optional>
#include <vector>

// The events of the track a deck holds: loaded from the file beside its first
// stem, handed to the deck's motion, changed by recording (and later by the
// event strip), saved back. Message thread only.
//
// A damaged file, or one from a newer StemDeck, plays plain: nothing is loaded
// and the app never writes that file, not even after a change; recording and
// edits still work in memory for this track, and the note says why nothing is
// kept. The DJ (or the preparation tool) mends the file and reloads. Saving waits a
// second after the last change and is forced on a track change and on quit
// (the destructor), so a burst of presses writes once.
//
// An .a3mkv (spec 4, 7) carries its events, grid and cues in the file; the
// rig's changes go to the sidecar beside it (a3t::sidecarFileFor), never into
// the file. Saving rewrites only the sections that changed and keeps every
// other one, and unknown keys, as the sidecar had them. A damaged or newer
// file or sidecar, or a sidecar of another track, is never written.
class TrackEvents
{
public:
	// Where the events go: the deck's motion. newTrack always comes before the
	// new track's setEvents and setPositions (DeckMotion.h says why). The
	// positions go once per load, an empty list for a set that is not an .a3mkv:
	// the rig never edits them (plan 2, D5).
	struct Motion
	{
		std::function<void()> newTrack;
		std::function<void (const std::vector<stemevents::Event>&)> setEvents;
		std::function<void (const std::vector<a3tadapter::PositionEvent>&)> setPositions;
	};

	enum class Record { added, occupied, full, notRecording, noGrid };

	static constexpr double saveDelaySeconds = 1.0;

	explicit TrackEvents (Motion);
	~TrackEvents();

	// A new track: the old one's unsaved events are written first.
	void load (const juce::File& firstStemFile);
	// No track any more (a hand-over without a staged set): saved, then empty.
	void unload();

	void setRecording (bool on) { recording = on; }
	bool isRecording() const { return recording; }

	// A recorded press (EventRecorder.h's event; none without a grid). An
	// occupied slot is refused and keeps its event.
	Record record (const std::optional<stemevents::Event>&, double nowSeconds);
	// Any other change; `edit` returns whether it changed the list.
	bool change (const std::function<bool (stemevents::EventList&)>& edit, double nowSeconds);

	// Writes when a change is a second old; true if it wrote.
	bool saveIfDue (double nowSeconds);
	void flush();
	bool hasUnsaved() const { return dirty; }

	const stemevents::EventList& list() const { return events; }
	stemevents::Status status() const { return loadedStatus; }
	// The events file: beside the first stem, or an .a3mkv's sidecar.
	const juce::File& file() const { return eventsFile; }

	// What only an .a3mkv carries; empty for any other set.
	// The home-pose changes (setpos / resetpos), played by the deck's motion.
	const std::vector<a3tadapter::PositionEvent>& positions() const { return positionList; }
	// The file's grid (the sidecar's correction over it); none without a usable one.
	std::optional<CachedGrid::Entry> grid() const;
	// An .a3mkv's damaged or newer sidecar is what status() reports, while the
	// file's own events play: the strip names the sidecar, not the file.
	bool sidecarAtFault() const;
	// The first memory cue, in seconds (D4).
	std::optional<double> memoryCue() const;
	// True when a hand correction of the grid is the .a3mkv's, never StemDeck's
	// analysis cache's: a readable .a3mkv whose sidecar may be written, or one
	// that brought its own grid (then, with an unwritable sidecar, the
	// correction holds in memory for this load and the note says it is not saved).
	bool keepsGrid() const;
	// A hand correction, saved with the events' delay; false (nothing kept) unless keepsGrid.
	bool correctGrid (const CachedGrid::Entry&, double nowSeconds);
	// RESET: the correction leaves the sidecar, grid() is the file's own again.
	bool resetGrid (double nowSeconds);
	// The grid of the .a3mkv `firstStemFile` with its sidecar, without loading it
	// (CONTINUE stages the next set); none for any other set.
	static std::optional<CachedGrid::Entry> gridOf (const juce::File& firstStemFile);

	// A short line for the event strip: why events are off or not kept; none if all is well.
	std::optional<juce::String> note (bool hasGrid) const;

private:
	// What an .a3mkv was loaded as, and what of it the rig changed.
	struct A3mkv
	{
		juce::File file;                       // the .a3mkv
		a3t::A3tData data;                     // the file with its sidecar, as loaded
		std::vector<a3t::Event> fileEvents;    // the file's own, sorted: a list equal to them needs no section
		a3t::Analysis fileAnalysis;            // the file's own: RESET goes back to its grid
		bool writable = false;                 // file ok, sidecar ours (or none), neither damaged nor newer
		bool foreign = false;                  // the sidecar beside it belongs to another track
		juce::File sibling;                    // a set in the folder whose v1 events file has the sidecar's name
		a3t::Status sidecarStatus = a3t::Status::none;
		bool ownGrid = false;                  // a usable grid came with the file (or its sidecar)
		bool eventsChanged = false;
		bool gridChanged = false;
		std::optional<CachedGrid::Entry> correction;   // the hand grid; none after RESET
	};

	void publish();
	void changed (double nowSeconds);
	void markDirty (double nowSeconds);
	void save();
	void loadA3mkv (const juce::File& track);
	bool saveSidecar();
	std::optional<juce::String> a3mkvNote() const;

	Motion motion;
	juce::File eventsFile;
	stemevents::EventList events;
	stemevents::Status loadedStatus = stemevents::Status::none;
	bool recording = false;
	bool dirty = false;
	bool saveFailed = false;
	double changedAt = 0.0;
	std::optional<A3mkv> a3mkv;
	std::vector<a3tadapter::PositionEvent> positionList;
};
