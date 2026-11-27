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
	if (loadedStatus == stemevents::Status::newer)
		return juce::String ("events file from a newer StemDeck: not loaded, not saved");
	if (loadedStatus == stemevents::Status::damaged)
		return juce::String ("events file damaged: not loaded, not saved");
	if (a3mkv && a3mkv->foreign)
		return juce::String ("sidecar of another track: not loaded, not saved");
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
	A3mkv loaded;
	loadedStatus = statusOf (opened.status);
	eventsFile = opened.appliedSidecar != juce::File() ? opened.appliedSidecar : a3t::sidecarFileFor (track);

	// D1: a damaged or newer file plays plain: no events, grid or cue from it.
	if (opened.status == a3t::Status::ok)
	{
		loaded.data = opened.data;
		// The file's own, apart from the sidecar: what a list equal to them, or RESET, goes back to.
		const auto own = opened.appliedSidecar != juce::File() ? a3t::openTrack (track).data : opened.data;
		loaded.fileEvents = own.events;
		a3t::sortEvents (loaded.fileEvents);
		loaded.fileAnalysis = own.analysis;

		const auto sidecar = a3t::loadSidecar (eventsFile);
		if (sidecar.status == a3t::Status::damaged || sidecar.status == a3t::Status::newer)
			loadedStatus = statusOf (sidecar.status);
		loaded.foreign = sidecar.status == a3t::Status::ok && ! a3t::belongsTo (sidecar.sidecar, opened.data);
		loaded.writable = sidecar.status != a3t::Status::damaged && sidecar.status != a3t::Status::newer && ! loaded.foreign;
	}

	for (const auto& shot : a3tadapter::shotsFrom (loaded.data.events))
		events.add (shot);
	positionList = a3tadapter::positionsFrom (loaded.data.events);
	a3mkv = std::move (loaded);
}

std::optional<CachedGrid::Entry> TrackEvents::grid() const
{
	if (! a3mkv)
		return std::nullopt;
	if (! a3mkv->gridChanged)
		return a3tadapter::gridFrom (a3mkv->data.analysis);
	if (a3mkv->correction)
		return a3mkv->correction;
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
	return a3mkv && a3mkv->writable;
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
	return a3tadapter::gridFrom (opened.data.analysis);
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

	auto sidecar = existing.status == a3t::Status::ok ? existing.sidecar : a3t::Sidecar {};
	sidecar.version = a3t::sidecarVersion;
	// A sidecar begun on an older revision keeps it: the merge then sees that the file changed too.
	if (sidecar.basedOnUuid.isEmpty())
	{
		sidecar.basedOnUuid = track.data.uuid;
		sidecar.basedOnRevision = track.data.revision;
	}

	if (track.eventsChanged)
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
