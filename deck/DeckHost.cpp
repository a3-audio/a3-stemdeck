// SPDX-FileCopyrightText: 2026 Raphael Eismann
// SPDX-License-Identifier: GPL-3.0-or-later
#include "DeckHost.h"

#include "EventRecorder.h"
#include "FollowLeader.h"
#include "GridEdit.h"
#include "SectionAnalysis.h"

#include <cstdint>
#include <tuple>
#include <utility>

namespace
{
// A restore pushes each stem's length and direction before any block drains
// the motion's queue; and the one-deck screen and the two-deck one restore once.
constexpr int restorePushes = 2 * (int) std::tuple_size<decltype (DeckSession::stems)>::value;
static_assert (restorePushes <= DeckMotion::queueCapacity / 2, "a restore must leave the queue room for presses");
constexpr int saveCheckMs = 250;

double nowSeconds() { return juce::Time::getMillisecondCounterHiRes() / 1000.0; }

std::function<bool()> abortWithJob()
{
	auto* job = juce::ThreadPoolJob::getCurrentThreadPoolJob();
	return [job] { return job != nullptr && job->shouldExit(); };
}
}

DeckHost::DeckHost (juce::AudioFormatManager& formatManager, juce::ThreadPool& analysisPool, AnalysisCache& cache,
                    outputs::SpatialLayout layout)
	: formats (formatManager), pool (analysisPool), analysisCache (cache), ports (layout),
	  events ({ [this] { ports.motion().newTrack(); pathMarkerList.clear(); },
				[this] (const std::vector<stemevents::Event>& list) { ports.motion().setEvents (list); },
				[this] (const a3tadapter::PositionTable& table) { ports.motion().setPositions (table); },
				// The widths come last of a load (TrackEvents::publishHomes): both tables are in.
				[this] (const a3tadapter::WidthTable& table)
				{
					ports.motion().setWidths (table);
					pathMarkerList = eventmarkers::markersFrom ({}, events.positions(), table);
				} })
{
	ports.motion().setEventsEnabled (true);   // the session's switch comes later and may turn it off
	eventsSaver.save = [this] { return events.saveIfDue (nowSeconds()) || ! events.hasUnsaved(); };
	recDrainer.tick = [this]
	{
		if (! events.recPressed())
			return false;
		if (deckPlayer.isPlaying())
			events.recTick (playheadBeat(), nowSeconds());
		events.drain();
		return true;
	};
}

DeckHost::~DeckHost() = default;

//==============================================================================
bool DeckHost::prepare (double sampleRate, int samplesPerBlockExpected)
{
	if (samplesPerBlockExpected <= 0)
		return false;
	stemPairs.setSize (StemDeckPlayer::numOutputChannels, juce::jmax (samplesPerBlockExpected, 4096));
	deckPlayer.prepareToPlay (samplesPerBlockExpected, sampleRate);
	return ports.prepare (sampleRate, samplesPerBlockExpected);
}

const juce::AudioBuffer<float>& DeckHost::renderStems (int numSamples)
{
	if (numSamples > stemPairs.getNumSamples())
		stemPairs.setSize (StemDeckPlayer::numOutputChannels, numSamples, false, false, true);

	deckPlayer.getNextAudioBlock (juce::AudioSourceChannelInfo (&stemPairs, 0, numSamples));
	return stemPairs;
}

const juce::AudioBuffer<float>& DeckHost::render (juce::AudioBuffer<float>& spatialOutputs, int firstChannel, int numSamples)
{
	renderStems (numSamples);
	ports.render (deckPlayer, spatialOutputs, firstChannel, numSamples);
	return stemPairs;
}

//==============================================================================
juce::String DeckHost::load (const StemSet& newSet)
{
	if (const auto error = deckPlayer.load (newSet); error.isNotEmpty())
		return error;

	stagedSet.reset();
	seenHandovers = deckPlayer.handovers();
	takeOn (newSet);
	ports.motion().trackReady ((std::uint32_t) seenHandovers);
	return {};
}

juce::String DeckHost::stageNext (const StemSet& next)
{
	const auto grid = gridFor (next);
	if (auto error = deckPlayer.stageNext (next, grid ? *grid : BeatGrid {}); error.isNotEmpty())
		return error;
	stagedSet = next;
	return {};
}

void DeckHost::clearStaged()
{
	deckPlayer.clearStaged();
	stagedSet.reset();
}

juce::String DeckHost::stagedSetId() const
{
	return stagedSet ? stagedSet->firstFile().getFullPathName() : juce::String();
}

// The player swapped the staged set in on the audio thread: it is the
// loaded one now, and the played-out one is freed here.
bool DeckHost::followHandover()
{
	const auto handovers = deckPlayer.handovers();
	if (handovers == seenHandovers)
		return false;
	seenHandovers = handovers;
	deckPlayer.releaseRetired();
	if (stagedSet)
		takeOn (*std::exchange (stagedSet, std::nullopt));
	else
		events.unload();
	ports.motion().trackReady ((std::uint32_t) handovers);
	return true;
}

// The set the player holds now, and its grid: an .a3mkv's own, else from the
// cache, else analysed (the tempo analysis; the sections are measured for every set).
void DeckHost::takeOn (const StemSet& newSet)
{
	setId = newSet.firstFile().getFullPathName();
	set = newSet;
	++generation;
	features.reset();
	bars.clear();
	events.load (newSet.firstFile());

	// D4: an .a3mkv's memory cue, if it lies within the set (a cue past the end,
	// 1e300 included, is no cue). A session restored after this puts the DJ's own back.
	if (const auto cue = events.memoryCue(); cue && *cue <= deckPlayer.getLength())
		deckPlayer.restoreCuePoint (*cue);

	// D2: an .a3mkv's own grid is the grid; the tempo analysis neither runs nor
	// is cached for it. The section analysis still runs and its features are
	// cached as for any set: they are no grid, and a3t.json has no place for them.
	if (const auto fileGrid = events.grid())
	{
		const BeatGrid grid { fileGrid->bpm, fileGrid->firstBeat };
		deckPlayer.setBeatGrid (grid);
		setAnalysing (false);
		features = analysisCache.findFeatures (newSet);
		if (features)
			rebuildSections();
		else
			startSectionAnalysis (grid);
		return;
	}

	if (const auto cached = analysisCache.find (newSet))
	{
		deckPlayer.setBeatGrid (*cached);
		setAnalysing (false);

		// A set analysed before the sections existed gets them now.
		features = analysisCache.findFeatures (newSet);
		if (features)
			rebuildSections();
		else
			startSectionAnalysis (*cached);
		if (analysisCache.needsNewDownbeat (newSet))
			startDownbeatAnalysis();
	}
	else
	{
		startAnalysis();
	}
}

// The grid a set starts on: an .a3mkv's own, else the cache's.
std::optional<BeatGrid> DeckHost::gridFor (const StemSet& next) const
{
	if (next.a3mkv)
		if (const auto fileGrid = TrackEvents::gridOf (next.firstFile()))
			return BeatGrid { fileGrid->bpm, fileGrid->firstBeat };
	return analysisCache.find (next);
}

void DeckHost::startAnalysis()
{
	setAnalysing (true);
	juce::WeakReference<DeckHost> safeThis (this);

	pool.addJob ([safeThis, &formats = formats, analysed = *set, loaded = generation]
	{
		const auto grid = TempoAnalysis::analyse (analysed, formats, abortWithJob());

		juce::MessageManager::callAsync ([safeThis, analysed, loaded, grid]
		{
			if (safeThis == nullptr)
				return;

			if (grid.isValid())
			{
				safeThis->analysisCache.store (analysed, grid);
				safeThis->analysisStored();
			}

			// Only apply it if the deck still has that set.
			if (safeThis->generation != loaded)
				return;
			safeThis->deckPlayer.setBeatGrid (grid);
			safeThis->setAnalysing (false);

			if (grid.isValid())
				safeThis->startSectionAnalysis (grid);
		});
	});
}

void DeckHost::startSectionAnalysis (const BeatGrid& grid)
{
	juce::WeakReference<DeckHost> safeThis (this);

	pool.addJob ([safeThis, &formats = formats, analysed = *set, loaded = generation, grid]
	{
		const auto found = SectionAnalysis::analyse (analysed, formats, grid, abortWithJob());

		juce::MessageManager::callAsync ([safeThis, analysed, loaded, found]
		{
			if (safeThis == nullptr || ! found)
				return;

			safeThis->analysisCache.storeFeatures (analysed, *found);

			// Only apply them if the deck still has that set.
			if (safeThis->generation != loaded)
				return;

			safeThis->features = found;
			safeThis->rebuildSections();
		});
	});
}

// A grid from before the one was found from the stems is played with at
// once; its first beat, onto the kick and the one, follows a few seconds later.
void DeckHost::startDownbeatAnalysis()
{
	const auto analysedGrid = analysisCache.findAnalysed (*set);
	if (! analysedGrid)
		return;

	juce::WeakReference<DeckHost> safeThis (this);

	pool.addJob ([safeThis, &formats = formats, analysed = *set, loaded = generation, grid = *analysedGrid]
	{
		const auto found = TempoAnalysis::redetectDownbeat (analysed, formats, grid, abortWithJob());

		juce::MessageManager::callAsync ([safeThis, analysed, loaded, found]
		{
			if (safeThis == nullptr || ! found.isValid())
				return;

			safeThis->analysisCache.storeNewDownbeat (analysed, found.firstBeat);
			safeThis->analysisStored();

			// A correction made meanwhile is what find() returns, and stays.
			if (safeThis->generation == loaded)
				if (const auto current = safeThis->analysisCache.find (analysed))
				{
					safeThis->deckPlayer.setBeatGrid (*current);
					// The sections are counted in bars from the one.
					safeThis->rebuildSections();
				}
		});
	});
}

void DeckHost::rebuildSections()
{
	const auto grid = deckPlayer.getBeatGrid();

	if (! features || ! set || ! grid.isValid())
	{
		bars.clear();
		return;
	}

	const auto& names = set->stemNames;
	const auto roles = set->isComplete() ? sections::rolesFor ({ names[0].toStdString(), names[1].toStdString(),
																   names[2].toStdString(), names[3].toStdString() })
										 : sections::oneMixRoles;   // what SectionAnalysis measured
	bars = sections::classify (sections::barLevels (*features, grid.bpm, grid.firstBeat, roles));
}

void DeckHost::setAnalysing (bool analysing)
{
	if (onAnalysing)
		onAnalysing (analysing);
}

void DeckHost::analysisStored()
{
	if (onAnalysisStored)
		onAnalysisStored();
}

//==============================================================================
bool DeckHost::editGrid (GridAction action, double seconds, std::optional<double> leaderBeatPhase)
{
	const auto current = deckPlayer.getBeatGrid();
	if (! set || ! current.isValid())
		return false;

	using Action = GridAction;
	if (action == Action::reset)
	{
		// An .a3mkv's correction lives in its sidecar: RESET takes it out, and
		// the file's own grid comes back -- or, for a file without one, the analysed.
		if (events.resetGrid (nowSeconds()))
		{
			eventsSaver.startTimer (saveCheckMs);
			const auto fileGrid = events.grid();
			const auto back = fileGrid ? std::optional<BeatGrid> (BeatGrid { fileGrid->bpm, fileGrid->firstBeat })
									   : analysisCache.findAnalysed (*set);
			if (back)
			{
				deckPlayer.setBeatGrid (*back);
				rebuildSections();
			}
			return back.has_value();
		}
		analysisCache.clearCorrected (*set);
		const auto analysed = analysisCache.findAnalysed (*set);
		if (analysed)
		{
			deckPlayer.setBeatGrid (*analysed);
			rebuildSections();
		}
		return analysed.has_value();
	}

	const auto playhead = [this] { return playheadNow(); };

	GridEdit::Grid grid { current.bpm, current.firstBeat };
	switch (action)
	{
		case Action::shift:              grid = GridEdit::shift (grid, seconds); break;
		case Action::halfBack:           grid = GridEdit::shiftHalfBeat (grid, false); break;
		case Action::halfForward:        grid = GridEdit::shiftHalfBeat (grid, true); break;
		case Action::oneBack:            grid = GridEdit::moveOne (grid, false); break;
		case Action::oneForward:         grid = GridEdit::moveOne (grid, true); break;
		case Action::doubleTempo:        grid = GridEdit::doubleTempo (grid); break;
		case Action::halveTempo:         grid = GridEdit::halveTempo (grid); break;
		case Action::snapToCue:          grid = GridEdit::snapToCue (grid, deckPlayer.getCuePoint()); break;
		case Action::downbeatAtPlayhead: grid = GridEdit::snapToCue (grid, playhead()); break;
		case Action::shiftToLeader:
			if (! leaderBeatPhase)
				return false;
			grid = GridEdit::shiftToPhase (grid, playhead(), *leaderBeatPhase);
			break;
		case Action::reset: break;
	}

	const BeatGrid edited { grid.bpm, grid.firstBeat };
	deckPlayer.setBeatGrid (edited);
	if (events.correctGrid ({ edited.bpm, edited.firstBeat, CachedGrid::currentVersion, true }, nowSeconds()))
		eventsSaver.startTimer (saveCheckMs);
	else
		analysisCache.storeCorrected (*set, edited);

	// The bars follow the downbeat at once: the next preview says so (Preview.h).
	rebuildSections();
	return true;
}

//==============================================================================
// The spatial state is the deck's DeckSpatial::Controls. With no spatial engine
// (IEM refused) nothing changes it, so the values read at restore are written
// back as they were: a session saved meanwhile must not reset them.
void DeckHost::gather (DeckSession& deck) const
{
	deck.position = deckPlayer.getPosition();
	deck.playing = deckPlayer.isPlaying();
	deck.cuePoint = deckPlayer.getCuePoint();
	deck.quantize = deckPlayer.quantizeRequested();
	deck.eventsEnabled = ports.motion().eventsEnabled();
	deck.loop = deckPlayer.hasLoop() ? deckPlayer.getLoop() : juce::Range<double>();

	const auto* spatial = ports.deckSpatial();
	for (size_t s = 0; s < deck.stems.size(); ++s)
	{
		// The motion object exists with or without an engine and remembers the
		// length it was given, so this needs no carried copy.
		deck.stems[s].lengthBars = ports.motion().lengthBars ((int) s);
		deck.stems[s].reversed = ports.motion().reversed ((int) s);
		deck.stems[s].speed = ports.motion().speed ((int) s);
		if (spatial == nullptr)
		{
			deck.stems[s].azimuth = restoredSpatial[s].azimuth;
			deck.stems[s].elevation = restoredSpatial[s].elevation;
			deck.stems[s].width = restoredSpatial[s].width;
			deck.stems[s].aux = restoredSpatial[s].aux;
			continue;
		}
		const auto& controls = ports.settings();
		deck.stems[s].azimuth = controls.azimuth[s].load();
		deck.stems[s].elevation = controls.elevation[s].load();
		deck.stems[s].width = controls.width[s].load();
		deck.stems[s].aux = controls.aux[s].load();
	}
}

void DeckHost::restoreSpatial (const DeckSession& deck)
{
	restoredSpatial = deck.stems;
	ports.motion().setEventsEnabled (deck.eventsEnabled);
	// Here, not with the cue and loop: an empty deck or a missing set skips
	// restoreTransport, and the switch must survive the restart anyway.
	deckPlayer.setQuantize (deck.quantize);
	for (size_t s = 0; s < deck.stems.size(); ++s)
	{
		ports.motion().setLength ((int) s, deck.stems[s].lengthBars);
		ports.motion().setReversed ((int) s, deck.stems[s].reversed);
		ports.motion().setSpeed ((int) s, deck.stems[s].speed);
	}

	if (ports.deckSpatial() == nullptr)
		return;

	auto& controls = ports.settings();
	for (size_t s = 0; s < deck.stems.size(); ++s)
	{
		controls.azimuth[s].store ((float) deck.stems[s].azimuth);
		controls.elevation[s].store ((float) deck.stems[s].elevation);
		controls.width[s].store ((float) deck.stems[s].width);
		controls.aux[s].store ((float) deck.stems[s].aux);
	}
}

void DeckHost::restoreTransport (const DeckSession& deck)
{
	deckPlayer.restoreCuePoint (deck.cuePoint);
	if (! deck.loop.isEmpty())
		deckPlayer.restoreLoop (deck.loop.getStart(), deck.loop.getEnd());
	deckPlayer.setPosition (deck.position);
}

// Where the playhead is now, carried from the last audio block.
double DeckHost::playheadNow() const
{
	return positionAt (deckPlayer.getPosition(), deckPlayer.getPositionStamp(), nowSeconds(),
					   deckPlayer.getEffectiveRate(), deckPlayer.isPlaying() && ! deckPlayer.isScratching());
}

//==============================================================================
bool DeckHost::hasGrid() const
{
	return set.has_value() && deckPlayer.getBeatGrid().isValid();
}

// One REC for the deck (plan 12, Task 12.5): off, it also lets a held sheet gesture go, whichever
// control turned it off, so a path never keeps recording past it.
void DeckHost::setRecording (bool on)
{
	events.setRecording (on && hasGrid());
	if (! events.isRecording() && events.recPressed())
		recRelease();
}

TrackEvents::Record DeckHost::recordPress (int stem, motionlite::Shape shape, bool shift, std::uint64_t seed)
{
	recorded.reset();
	if (! events.isRecording())
		return TrackEvents::Record::notRecording;

	const auto beatNow = playheadBeat();
	const auto& motion = ports.motion();
	const auto lengthBars = motion.lengthBars (stem);
	const auto reversed = motion.reversed (stem);
	const auto speed = motion.speed (stem);
	const auto quantize = deckPlayer.quantize();
	const auto event = deckPlayer.isPlaying()
		? stemevents::eventForPress (stem, shape, shift, beatNow, lengthBars, reversed, seed, quantize, speed)
		: stemevents::eventAtPlayhead (stem, shape, beatNow, lengthBars, reversed, seed, quantize, speed);
	const auto result = events.record (event, nowSeconds());
	if (result == TrackEvents::Record::added)
	{
		recorded = event;
		eventsSaver.startTimer (saveCheckMs);
	}
	return result;
}

double DeckHost::playheadBeat() const
{
	const auto grid = deckPlayer.getBeatGrid();
	return grid.isValid() ? grid.beatsAt (playheadNow()) : stemevents::noBeat;
}

bool DeckHost::placesPresses() const
{
	return events.isRecording() && ! deckPlayer.isPlaying();
}

bool DeckHost::changeEvents (const std::function<bool (stemevents::EventList&)>& edit)
{
	if (! events.change (edit, nowSeconds()))
		return false;
	eventsSaver.startTimer (saveCheckMs);
	return true;
}

bool DeckHost::undoEvents()
{
	return stepEvents (events.undo (nowSeconds()));
}

bool DeckHost::redoEvents()
{
	return stepEvents (events.redo (nowSeconds()));
}

// An undo or redo is a change: saved a second after it, like one. The last
// recorded press may be what it took back, so it is no longer "the last one".
bool DeckHost::stepEvents (bool stepped)
{
	if (! stepped)
		return false;
	recorded.reset();
	eventsSaver.startTimer (saveCheckMs);
	return true;
}

bool DeckHost::recPress (SphereRec::Target target, SphereRec::Value value, int stem)
{
	const auto pressed = events.recPress (target, value, playheadBeat(), deckPlayer.isPlaying(), stem, nowSeconds());
	if (events.recPressed())
		recDrainer.startTimerHz (recDrainHz);
	eventsSaver.startTimer (saveCheckMs);
	return pressed;
}

void DeckHost::recMove (SphereRec::Value value)
{
	events.recMove (value, playheadBeat(), nowSeconds());
}

void DeckHost::recRelease()
{
	events.recRelease (nowSeconds());
	recDrainer.stopTimer();
	eventsSaver.startTimer (saveCheckMs);
}

bool DeckHost::changeDocument (const std::function<bool (EventDocument&)>& edit)
{
	if (! events.changeDocument (edit, nowSeconds()))
		return false;
	eventsSaver.startTimer (saveCheckMs);
	return true;
}

void DeckHost::RecDrainer::timerCallback()
{
	if (tick == nullptr || ! tick())
		stopTimer();
}

std::optional<juce::String> DeckHost::eventsNote() const
{
	if (! set)
		return std::nullopt;
	return events.note (deckPlayer.getBeatGrid().isValid());
}

void DeckHost::EventsSaver::timerCallback()
{
	if (save == nullptr || save())
		stopTimer();
}
