# a3-deck: the deck engine

One deck of StemDeck as a library: the player that plays a stem set's four stems from one playhead,
key lock, the loop, CONTINUE's hand-over to the next set, the deck's spatial ports and the host that
ties them to a set, its grid, its sections and its events. StemDeck links it, and A³ Tunes is meant
to link the same code for its two decks, so there is one player and not two that drift apart
(decision of 2026-12-06: "1 gemeinsame engine").

## What is in it

| File | What it is |
|---|---|
| `DeckHost` | One deck as a screen needs it: player, spatial ports, the loaded set, its grid (cached or analysed in the background), sections, events, and the deck's part of the session. `render()` is the audio thread's call. |
| `StemDeckPlayer` | The four stems from one playhead: mapped or decoded into memory, tempo, scratch, loop, cue, CONTINUE, the stem knobs, mutes, bus masks and cue sends. |
| `KeyLock`, `KeyLockStretcher` | Key lock on Rubber Band's real-time stretcher. |
| `DeckSpatialPorts` | The deck's spatial engine (a3-library's `DeckSpatial`) fed from the player's stems. |
| `Outputs.h` | Where a deck's spatial ports lie among the output channels. |
| `DeckSession.h` | A deck's part of the session: the data `DeckHost::gather` and `restore*` use. |
| `DeckLevels` | The stem meters measured on the audio thread (namespace `remote`, as before). |
| `EventRecorder`, `FollowLeader`, `DecodeGrowing.h`, `DecodeLimits.h` | A recorded press's place, sync's follower, a growing decode's limits. |

## What is not in it

- **No UI.** No component, no window, no `JuceHeader.h` (the app's generated header, which brings
  all of JUCE's GUI). The engine includes the JUCE modules it uses: `juce_audio_formats`,
  `juce_events` and `juce_core`.
- **No audio device.** JACK, PipeWire and ALSA output (`AudioOutput`, `AudioPanel`) and the app's
  settings (`AppSettings`) stay in StemDeck. A program calls `DeckHost::render()` from its own
  audio callback.
- **No session file and no OSC.** `Session` (the app's `session.xml`), `Remote` (the OSC words to
  Core) and `DeckInstance` (a one-deck instance's name, port and session folder) are StemDeck's.
  The engine keeps only what it needs of them: `DeckSession.h` and `DeckLevels.h`.

`tools/tests/test_deck_library.py` holds these rules: no file of `Source/` and no JUCE GUI header
is included here, and no engine file is compiled from `Source/`.

## The include rule

Headers are included by their bare names, `#include "StemDeckPlayer.h"`; the target's include
directory is public, so a program that links `a3-deck` reads them as StemDeck always has. A file
here may include its neighbours, a3-analysis, a3-library's `a3-spatial`, JUCE's non-GUI modules,
Rubber Band and the standard library. Nothing else.

## How a second program links it

The library builds on the program's own JUCE (one JUCE in a binary, as for a3-analysis):

```cmake
# after a3-library, a3-mkv-format and a3-analysis (their targets a3-spatial and a3-analysis)
set(A3_DECK_JUCE_TARGET my-juce)   # the program's JUCE module library
add_subdirectory(path/to/deck a3-deck)
target_link_libraries(MyProgram PRIVATE a3-deck)
```

Two `DeckHost` in one process, without a window, are what `tests/TwoDecks.cpp` checks: both play
their own sets on one thread, neither allocates while it renders, and a jump on one leaves the other
where it was. Each `StemDeckPlayer` starts its own threads (a prefetch thread and pools for decoding,
staging and the key lock standby), so two decks start two sets of them. The analysis pool and the
`AnalysisCache` are passed in and are meant to be shared by the decks of one program.

The JUCE target named must carry `juce_audio_processors`: the IEM nodes behind the spatial ports
are JUCE audio processors.

## Tests

`tests/` builds `a3-deck-tests` from `a3-deck` and GoogleTest alone, among them `DeckGolden`: one
deck rendered for a fixed script (play, tempo, key lock, a loop, two seeks, a hand-over), every
block hashed and held bit for bit against `tests/golden/deck-render.txt`. Delete that file only for
a change that is meant to change the sound; the next run writes it again and fails once.

StemDeck's `./test.sh` builds and runs the runner after its own.

## Next: a repository of its own (the maintainer's step)

For now the library lives in StemDeck's tree. A³ Tunes cannot take it from here without taking all
of StemDeck. The next step is a repository `a3-deck`, added as a submodule to StemDeck and to Tunes,
with this folder's history carried over:

```sh
git subtree split --prefix=deck -b a3-deck-history
```

`subtree split` carries only what happened under `deck/`: the files' history from before the move
(in `Source/`) stays in StemDeck, where `git log --follow` finds it. Carrying that too takes a
rewrite over both paths (`git filter-repo` with `--path Source/<file> --path deck/`), which is a
choice for the maintainer.

Creating the repository is the maintainer's action. Before the split, the engine's tests need
their own CMake entry point (today `tests/CMakeLists.txt` adds `deck/tests` and its googletest
stamp), and the a3-analysis pin both programs share has to be one.
