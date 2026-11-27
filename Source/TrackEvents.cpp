// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "TrackEvents.h"

#include <a3t/Reader.h>
#include <a3t/Sidecar.h>

namespace
{
bool isA3mkv (const juce::File& file)
{
	return file.hasFileExtension ("a3mkv");
}

stemevents::Status statusOf (a3t::Status status)
{
	switch (status)
	{
		case a3t::Status::ok:      return stemevents::Status::ok;
		case a3t::Status::damaged: return stemevents::Status::damaged;
		case a3t::Status::newer:   return stemevents::Status::newer;
		case a3t::Status::none:    return stemevents::Status::none;
	}
	return stemevents::Status::none;
}

// A v1 events file has no uuid, so only its name ties it to a set. An NI Stems
// file "<base>.stem.mp4" or a loose stem "<base>.flac" beside "<base>.a3mkv"
// maps to the same "<base>.a3events.json" (stemevents::fileFor): then the file
// is that set's, and the .a3mkv neither applies nor writes it. Only the
// extensions StemDeck plays count, so a cover "<base>.jpg" claims nothing.
juce::File siblingOwning (const juce::File& track, const juce::File& sidecarFile)
{
	const auto base = sidecarFile.getFileName().dropLastCharacters (juce::String (".a3events.json").length());
	for (const auto& candidate : track.getParentDirectory().findChildFiles (juce::File::findFiles, false, base + ".*"))
		if (candidate != track && candidate.hasFileExtension ("wav;flac;aif;aiff;mp3;ogg;m4a;mp4")
			&& stemevents::fileFor (candidate) == sidecarFile)
			return candidate;
	return {};
}

// A v1 file is on disk under the sidecar's name: nothing in it names this track.
// Without one there is no collision: the .a3mkv starts its v2 sidecar even
// beside its source track (an NI set of that name then reads it as newer).
bool v1OnDisk (const a3t::LoadedSidecar& sidecar)
{
	return sidecar.status == a3t::Status::ok && sidecar.sidecar.basedOnUuid.isEmpty();
}

// A v1 file knows only shots: its shots, and every other event from the file itself.
std::vector<a3t::Event> v1ShotsOverFile (const std::vector<a3t::Event>& overlaid, const std::vector<a3t::Event>& own)
{
	std::vector<a3t::Event> merged;
	for (const auto& e : overlaid)
		if (e.type == a3t::EventType::shot)
			merged.push_back (e);
	for (const auto& e : own)
		if (e.type != a3t::EventType::shot)
			merged.push_back (e);
	a3t::sortEvents (merged);
	return merged;
}

bool emptyAnalysis (const a3t::Analysis& analysis)
{
	return ! analysis.bpm && ! analysis.key && ! analysis.grid && ! analysis.loudness
		&& analysis.extra.getDynamicObject() == nullptr;
}
}

TrackEvents::TrackEvents (Motion m) : motion (std::move (m)) {}

TrackEvents::~TrackEvents()
{
	flush();
}

void TrackEvents::load (const juce::File& firstStemFile)
{
	flush();
	a3mkv.reset();
	positionList.clear();
	events = {};
	saveFailed = false;
	if (isA3mkv (firstStemFile))
	{
		loadA3mkv (firstStemFile);
	}
	else
	{
		eventsFile = stemevents::fileFor (firstStemFile);
		auto loaded = stemevents::load (eventsFile);
		events = std::move (loaded.list);
		loadedStatus = loaded.status;
	}
	motion.newTrack();
	publish();
	motion.setPositions (positionList);
}

void TrackEvents::unload()
{
	flush();
	eventsFile = juce::File();
	events = {};
	a3mkv.reset();
	positionList.clear();
	loadedStatus = stemevents::Status::none;
	saveFailed = false;
	motion.newTrack();
}

TrackEvents::Record TrackEvents::record (const std::optional<stemevents::Event>& event, double nowSeconds)
{
	if (! recording)
		return Record::notRecording;
	if (! event)
		return Record::noGrid;

	switch (events.add (*event))
	{
		case stemevents::EventList::Add::occupied: return Record::occupied;
		case stemevents::EventList::Add::full: return Record::full;
		case stemevents::EventList::Add::added: break;
	}
	changed (nowSeconds);
	return Record::added;
}

bool TrackEvents::change (const std::function<bool (stemevents::EventList&)>& edit, double nowSeconds)
{
	if (! edit (events))
		return false;
	changed (nowSeconds);
	return true;
}

bool TrackEvents::saveIfDue (double nowSeconds)
{
	if (! dirty || nowSeconds < changedAt + saveDelaySeconds)
		return false;
	save();
	return true;
}

void TrackEvents::flush()
{
	if (dirty)
		save();
}

std::optional<juce::String> TrackEvents::note (bool hasGrid) const
{
	// The file's state first: a set without a grid must not hide a file it cannot read.
	if (a3mkv)
		if (auto said = a3mkvNote())
			return said;
	if (loadedStatus == stemevents::Status::newer)
		return juce::String ("events file from a newer StemDeck: not loaded, not saved");
	if (loadedStatus == stemevents::Status::damaged)
		return juce::String ("events file damaged: not loaded, not saved");

	if (! hasGrid)
		return juce::String ("no grid");
	if (saveFailed)
		return juce::String ("events not saved");
	return std::nullopt;
}

void TrackEvents::publish()
{
	motion.setEvents (events.events());
}

void TrackEvents::changed (double nowSeconds)
{
	publish();
	if (a3mkv)
		a3mkv->eventsChanged = true;
	markDirty (nowSeconds);
}

void TrackEvents::markDirty (double nowSeconds)
{
	dirty = true;
	changedAt = nowSeconds;
}

// A file loaded damaged or newer is never written: it may be a hand-edited or
// prepared file with one typo, or one a later StemDeck still understands. The
// events stay in memory for this track only.
void TrackEvents::save()
{
	dirty = false;
	if (eventsFile == juce::File())
		return;
	if (loadedStatus == stemevents::Status::damaged || loadedStatus == stemevents::Status::newer)
	{
		saveFailed = true;
		return;
	}
	if (a3mkv)
	{
		saveFailed = ! a3mkv->writable || ! saveSidecar();
		return;
	}
	saveFailed = ! stemevents::save (eventsFile, events);
}

//==============================================================================
// .a3mkv: the file and its sidecar.

void TrackEvents::loadA3mkv (const juce::File& track)
{
	const auto opened = a3t::openTrackWithSidecar (track);
	const bool applied = opened.appliedSidecar != juce::File();
	A3mkv loaded;
	loaded.file = track;
	loadedStatus = statusOf (opened.status);
	eventsFile = applied ? opened.appliedSidecar : a3t::sidecarFileFor (track);

	// D1: a damaged or newer file plays plain: no events, grid or cue from it.
	if (opened.status == a3t::Status::ok)
	{
		// The file's own, apart from the sidecar: what a list equal to them, or RESET, goes back to.
		const auto own = applied ? a3t::openTrack (track).data : opened.data;
		loaded.fileEvents = own.events;
		a3t::sortEvents (loaded.fileEvents);
		loaded.fileAnalysis = own.analysis;

		const auto sidecar = a3t::loadSidecar (eventsFile);
		loaded.sidecarStatus = sidecar.status;
		if (v1OnDisk (sidecar))
			loaded.sibling = siblingOwning (track, eventsFile);

		loaded.data = loaded.sibling != juce::File() ? own : opened.data;
		if (applied && loaded.sibling == juce::File() && sidecar.sidecar.basedOnUuid.isEmpty())
			loaded.data.events = v1ShotsOverFile (opened.data.events, own.events);

		if (sidecar.status == a3t::Status::damaged || sidecar.status == a3t::Status::newer)
			loadedStatus = statusOf (sidecar.status);
		loaded.foreign = sidecar.status == a3t::Status::ok && ! a3t::belongsTo (sidecar.sidecar, opened.data);
		loaded.writable = sidecar.status != a3t::Status::damaged && sidecar.status != a3t::Status::newer
			&& ! loaded.foreign && loaded.sibling == juce::File();
		loaded.ownGrid = a3tadapter::gridFrom (loaded.data.analysis).has_value()
			|| a3tadapter::gridFrom (loaded.fileAnalysis).has_value();
	}

	for (const auto& shot : a3tadapter::shotsFrom (loaded.data.events))
		events.add (shot);
	positionList = a3tadapter::positionsFrom (loaded.data.events);
	a3mkv = std::move (loaded);
}

// A correction (here or in the sidecar) that fails the plausible-range guard
// is no grid: the file's own then, never a re-analysis.
std::optional<CachedGrid::Entry> TrackEvents::grid() const
{
	if (! a3mkv)
		return std::nullopt;
	if (a3mkv->gridChanged && a3mkv->correction)
		return a3mkv->correction;
	if (! a3mkv->gridChanged)
		if (auto loaded = a3tadapter::gridFrom (a3mkv->data.analysis))
			return loaded;
	return a3tadapter::gridFrom (a3mkv->fileAnalysis);
}

std::optional<double> TrackEvents::memoryCue() const
{
	if (! a3mkv)
		return std::nullopt;
	return a3tadapter::memoryCueSeconds (a3mkv->data.cues);
}

bool TrackEvents::keepsGrid() const
{
	return a3mkv && (a3mkv->writable || a3mkv->ownGrid);
}

bool TrackEvents::correctGrid (const CachedGrid::Entry& entry, double nowSeconds)
{
	if (! keepsGrid())
		return false;
	auto corrected = entry;
	corrected.corrected = true;
	a3mkv->correction = corrected;
	a3mkv->gridChanged = true;
	markDirty (nowSeconds);
	return true;
}

bool TrackEvents::resetGrid (double nowSeconds)
{
	if (! keepsGrid())
		return false;
	a3mkv->correction.reset();
	a3mkv->gridChanged = true;
	markDirty (nowSeconds);
	return true;
}

std::optional<CachedGrid::Entry> TrackEvents::gridOf (const juce::File& firstStemFile)
{
	if (! isA3mkv (firstStemFile))
		return std::nullopt;
	const auto opened = a3t::openTrackWithSidecar (firstStemFile);
	if (opened.status != a3t::Status::ok)
		return std::nullopt;
	if (auto grid = a3tadapter::gridFrom (opened.data.analysis))
		return grid;
	// As grid(): an implausible correction gives way to the file's own grid.
	if (opened.appliedSidecar == juce::File())
		return std::nullopt;
	return a3tadapter::gridFrom (a3t::openTrack (firstStemFile).data.analysis);
}

bool TrackEvents::sidecarAtFault() const
{
	return a3mkv && (a3mkv->sidecarStatus == a3t::Status::damaged || a3mkv->sidecarStatus == a3t::Status::newer);
}

// The sidecar as it is on disk now, with only what changed here replaced: the
// rig's other changes (rating, cues, ...) and keys of a newer version stay.
bool TrackEvents::saveSidecar()
{
	auto& track = *a3mkv;
	const auto existing = a3t::loadSidecar (eventsFile);
	if (existing.status == a3t::Status::damaged || existing.status == a3t::Status::newer)
		return false;
	if (existing.status == a3t::Status::ok && ! a3t::belongsTo (existing.sidecar, track.data))
		return false;
	// A sibling set may have written its v1 file since the load.
	if (v1OnDisk (existing) && siblingOwning (track.file, eventsFile) != juce::File())
		return false;

	auto sidecar = existing.status == a3t::Status::ok ? existing.sidecar : a3t::Sidecar {};
	sidecar.version = a3t::sidecarVersion;
	// A sidecar begun on an older revision keeps it: the merge then sees that the file changed too.
	if (sidecar.basedOnUuid.isEmpty())
	{
		sidecar.basedOnUuid = track.data.uuid;
		sidecar.basedOnRevision = track.data.revision;
	}

	// Over a v1 file the events are always written: its shots-only list would
	// otherwise hide the file's positions on the next load.
	if (track.eventsChanged || v1OnDisk (existing))
	{
		const auto list = a3tadapter::toA3t (events, track.data.events);
		if (list == track.fileEvents)
			sidecar.events.reset();
		else
			sidecar.events = list;
	}

	if (track.gridChanged)
	{
		auto analysis = sidecar.analysis.value_or (a3t::Analysis {});
		if (track.correction)
			analysis.grid = a3tadapter::analysisWithGrid (track.data.analysis, *track.correction).grid;
		else
			analysis.grid.reset();
		if (emptyAnalysis (analysis))
			sidecar.analysis.reset();
		else
			sidecar.analysis = analysis;
	}

	return a3t::saveSidecar (eventsFile, sidecar);
}

// An .a3mkv's sidecar that is not this track's to write. The file's own events
// play in every one of these cases (a damaged or newer file says so through the
// status, as for any set).
std::optional<juce::String> TrackEvents::a3mkvNote() const
{
	if (a3mkv->sibling != juce::File())
		return "events file belongs to " + a3mkv->sibling.getFileName() + ": not loaded, not saved";
	if (a3mkv->sidecarStatus == a3t::Status::newer)
		return juce::String ("sidecar from a newer version: the file's own events play, changes not saved");
	if (a3mkv->sidecarStatus == a3t::Status::damaged)
		return juce::String ("sidecar damaged: the file's own events play, changes not saved");
	if (a3mkv->foreign)
		return juce::String ("sidecar of another track: not loaded, not saved");
	return std::nullopt;
}
