cmake_minimum_required(VERSION 3.22)

project(StemDeck VERSION 1.0.0)

# ccache, when it is installed (2026-10-03): a fresh worktree rebuilt all of
# JUCE and every source -- some twenty minutes on the rig. The base directory
# makes the paths of different worktrees compare equal, so one worktree's
# compile is another's cache hit.
find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
    # The checkout is the base: seen from its build/ every source path is the
    # same in every worktree, and JUCE, outside it, stays absolute and equal.
    set(CCACHE_LAUNCHER "${CMAKE_COMMAND}" -E env "CCACHE_BASEDIR=${CMAKE_SOURCE_DIR}"
        "CCACHE_NOHASHDIR=true"
        # What ccache needs to cache a compile that reads a precompiled header.
        "CCACHE_SLOPPINESS=pch_defines,time_macros,include_file_mtime,include_file_ctime"
        "${CCACHE_PROGRAM}")
    set(CMAKE_C_COMPILER_LAUNCHER ${CCACHE_LAUNCHER})
    set(CMAKE_CXX_COMPILER_LAUNCHER ${CCACHE_LAUNCHER})
endif()

# Round as x86-64 does on every machine: GCC on aarch64 (a Raspberry Pi 5)
# fuses a*b+c by default, and IEM's StereoEncoder then lands a rounding step
# off its stored quaternion, so its listeners run -- and allocate -- on the
# audio thread (tools/tests/test_float_contraction.py).
add_compile_options(-ffp-contract=off)

find_package(JUCE CONFIG REQUIRED)

# Distro JUCE packages (e.g. Debian's "+ds" build) strip the bundled FLAC/Ogg
# codecs and expect the system libraries to be linked instead.
find_package(PkgConfig REQUIRED)
pkg_check_modules(AUDIO_CODECS REQUIRED IMPORTED_TARGET flac vorbisenc vorbisfile vorbis ogg)
pkg_check_modules(JACK REQUIRED IMPORTED_TARGET jack)
# Key lock: Rubber Band's real-time stretcher (librubberband-dev; at run time librubberband3 on
# forky, librubberband2 on trixie -- the package names it through shlibs).
pkg_check_modules(RUBBERBAND REQUIRED IMPORTED_TARGET rubberband)

# The code StemDeck shares with the Core (a3-library submodule): the gain laws,
# the link planning, the IEM nodes and the deck's spatial engine with its sphere
# view (spatial audio), built on StemDeck's own
# JUCE. IEM is a3-library's own submodule; neither is recursive.
set(STEMDECK_A3_LIBRARY_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/a3-library
    CACHE PATH "a3-library checkout (submodule): gain laws, link planning, IEM nodes")
set(STEMDECK_A3_LIBRARY_INIT "git submodule update --init third_party/a3-library && git -C third_party/a3-library submodule update --init third_party/IEMPluginSuite (not --recursive)")
if(NOT EXISTS ${STEMDECK_A3_LIBRARY_DIR}/CMakeLists.txt)
    message(FATAL_ERROR "third_party/a3-library is not initialised: ${STEMDECK_A3_LIBRARY_INIT}")
endif()
if(NOT EXISTS ${STEMDECK_A3_LIBRARY_DIR}/third_party/IEMPluginSuite/MultiEncoder/Source/PluginProcessor.cpp)
    message(FATAL_ERROR "third_party/a3-library/third_party/IEMPluginSuite is not initialised: ${STEMDECK_A3_LIBRARY_INIT}")
endif()

# The a3t library (a3-mkv-format submodule): the app links only the reader, the
# tests also the writer for their fixtures. It builds on StemDeck's own JUCE.
set(STEMDECK_A3_MKV_FORMAT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/a3-mkv-format
    CACHE PATH "a3-mkv-format checkout (submodule) that reads and writes a3t files")
if(NOT EXISTS ${STEMDECK_A3_MKV_FORMAT_DIR}/CMakeLists.txt)
    message(FATAL_ERROR "third_party/a3-mkv-format is not initialised: git submodule update --init third_party/a3-mkv-format")
endif()
set(A3T_LIBRARY_ONLY ON)
set(A3T_JUCE_TARGET stemdeck-juce)

# JUCE's way for module code outside an app: a library of its own that carries
# the modules and their definitions -- the one JUCE of the app, the IEM nodes
# and the spatial tests. The modules are PRIVATE: a juce:: target hands its
# module .cpp files to every target that links it publicly, so each consumer
# would compile its own copy of JUCE.
add_library(stemdeck-juce STATIC)
target_link_libraries(stemdeck-juce
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_formats
        juce::juce_audio_processors
        juce::juce_cryptography
        juce::juce_osc
        juce::juce_dsp
        juce::juce_opengl
        juce::juce_recommended_config_flags
        PkgConfig::AUDIO_CODECS)
# JUCE_MODAL_LOOPS_PERMITTED is IEM's global definition; it changes module
# code, so it has to be on the library that compiles the modules.
target_compile_definitions(stemdeck-juce PUBLIC
    JUCE_STANDALONE_APPLICATION=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_JACK=0 # JACK output is handled by a3-library's JackOutput (named ports)
    JUCE_MODAL_LOOPS_PERMITTED=1)
target_compile_definitions(stemdeck-juce INTERFACE $<TARGET_PROPERTY:stemdeck-juce,COMPILE_DEFINITIONS>)
target_include_directories(stemdeck-juce INTERFACE $<TARGET_PROPERTY:stemdeck-juce,INCLUDE_DIRECTORIES>)

# a3-engine-core (Laws, PurestGain), a3-links (LinkMap, LinkPlan, JackLinker), a3-jack-output (JackOutput)
# and a3-iem, all on stemdeck-juce: one JUCE in the binary. EXCLUDE_FROM_ALL:
# only what is linked is built.
set(A3_LIBRARY_ONLY ON)
set(A3_LIBRARY_JUCE_TARGET stemdeck-juce)
add_subdirectory(${STEMDECK_A3_LIBRARY_DIR} a3-library EXCLUDE_FROM_ALL)
# These five files were StemDeck's own sources until 2026-11-28: the same
# optimisation as the app's in every build type (JUCE's -O3 unless Debug).
target_link_libraries(a3-engine-core PRIVATE juce::juce_recommended_config_flags)
target_link_libraries(a3-links PRIVATE juce::juce_recommended_config_flags)
# JackOutput was StemDeck's own source until 2026-12-01: the same optimisation, as above.
target_link_libraries(a3-jack-output PRIVATE juce::juce_recommended_config_flags)
# The spatial engine and the sphere view were StemDeck's own sources until 2026-11-29 (now
# a3-library's src/a3-spatial): the same optimisation as the app's, as above.
target_link_libraries(a3-spatial PRIVATE juce::juce_recommended_config_flags)
target_link_libraries(a3-spatial-view PRIVATE juce::juce_recommended_config_flags)

# EXCLUDE_FROM_ALL: only what StemDeck and its tests link (a3t-read, a3t) is built,
# never the library's own CLI or tools; it has no install() rules.
add_subdirectory(${STEMDECK_A3_MKV_FORMAT_DIR} a3-mkv-format EXCLUDE_FROM_ALL)

# The analysis StemDeck shares with A³ Tunes (a3-analysis submodule): finding and
# decoding a stem set, tempo, bar phase, sections, the waveform columns and the
# events file. Added after a3-library and a3-mkv-format, so it links their
# a3-engine-core and a3t-read instead of building its own; its own submodules
# stay uninitialised. On stemdeck-juce: one JUCE in the binary.
set(STEMDECK_A3_ANALYSIS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/a3-analysis
    CACHE PATH "a3-analysis checkout (submodule): stem sets, tempo, sections, events file")
if(NOT EXISTS ${STEMDECK_A3_ANALYSIS_DIR}/CMakeLists.txt)
    message(FATAL_ERROR "third_party/a3-analysis is not initialised: git submodule update --init third_party/a3-analysis (not --recursive)")
endif()
set(A3_ANALYSIS_ONLY ON)
set(A3_ANALYSIS_JUCE_TARGET stemdeck-juce)
add_subdirectory(${STEMDECK_A3_ANALYSIS_DIR} a3-analysis EXCLUDE_FROM_ALL)

# The deck engine (the library a3-deck, submodule): one deck's player, key lock,
# spatial ports and host, which A3 Tunes links too. On stemdeck-juce: one JUCE.
set(STEMDECK_A3_DECK_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/a3-deck
    CACHE PATH "a3-deck checkout (submodule): the deck engine")
if(NOT EXISTS ${STEMDECK_A3_DECK_DIR}/CMakeLists.txt)
    message(FATAL_ERROR "third_party/a3-deck is not initialised: git submodule update --init third_party/a3-deck")
endif()
set(A3_DECK_JUCE_TARGET stemdeck-juce)
add_subdirectory(${STEMDECK_A3_DECK_DIR} a3-deck)

juce_add_gui_app(StemDeck
    PRODUCT_NAME "StemDeck")

juce_generate_juce_header(StemDeck)

# A precompiled JuceHeader.h (2026-10-03): every source parsed all of JUCE's
# headers anew. JUCE's own module units are left out: they set JUCE's
# configuration before they include it, and a header put in front of them
# would come first.
get_target_property(juce_core_sources juce::juce_core INTERFACE_SOURCES)
list(GET juce_core_sources 0 juce_core_unit)
get_filename_component(juce_modules_dir "${juce_core_unit}" DIRECTORY)
get_filename_component(juce_modules_dir "${juce_modules_dir}" DIRECTORY)
file(GLOB juce_module_units
    "${juce_modules_dir}/*/*.cpp" "${juce_modules_dir}/*/*.c" "${juce_modules_dir}/*/*.mm")
set_source_files_properties(${juce_module_units} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
get_target_property(stemdeck_library_code StemDeck JUCE_GENERATED_SOURCES_DIRECTORY)
target_precompile_headers(StemDeck PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:${stemdeck_library_code}/JuceHeader.h>")

target_sources(StemDeck PRIVATE
    Source/Main.cpp
    Source/LaunchOptions.cpp
    Source/DeckInstance.cpp
    Source/MainComponent.cpp
    Source/OscTruth.cpp
    Source/OscTruthFile.cpp
    Source/Remote.cpp
    Source/RemoteLink.cpp
    Source/DeckLink.cpp
    Source/RemotePointer.cpp
    Source/PointerInjector.cpp
    Source/TruthKeeperLink.cpp
    Source/Theme.cpp
    Source/Waveforms.cpp
    Source/TitleLayout.cpp
    Source/EventMarkerView.cpp
    Source/EventStrip.cpp
    Source/EventSheet.cpp
    Source/DeckPanel.cpp
    Source/JogWheel.cpp
    Source/Preview.cpp
    Source/CueLight.cpp
    Source/CuePlay.cpp
    Source/DeckLoop.cpp
    Source/MixerPanel.cpp
    Source/StemLibrary.cpp
    Source/SettingsPanel.cpp
    Source/FolderChoice.cpp
    Source/FolderStep.cpp
    Source/AudioPanel.cpp
    Source/Workspaces.cpp
    Source/SpawnOutput.cpp
    Source/KeyboardPolicy.cpp
    Source/KeyboardBinding.cpp
    Source/EditorActions.cpp
    Source/LayerModel.cpp
    Source/CueStripModel.cpp
    Source/DeckEditor.cpp
    Source/ValueFocus.cpp
    Source/StickNavigator.cpp
    Source/SetupFocus.cpp
    Source/JogStepper.cpp
    Source/OnScreenKeyboard.cpp
    Source/OnScreenKeys.cpp
    Source/WorkspacePanel.cpp
    Source/WorkspaceSwitch.cpp
    Source/ProLinkPackets.cpp
    Source/PioneerClock.cpp
    Source/DeckFollow.cpp
    Source/OneDeckSync.cpp
    Source/ProLinkAnnouncer.cpp
    Source/ProLinkTempoMaster.cpp
    Source/ProLinkReceiver.cpp
    Source/LinkInterface.cpp
    Source/MasterDeck.cpp
    Source/SyncLabels.cpp
    Source/ProLinkSender.cpp
    Source/BeatScheduler.cpp
    Source/StemJob.cpp
    Source/StemCreator.cpp
    Source/StemCreatorLock.cpp
    Source/ProcessGroup.cpp
    Source/MeterBallistics.cpp
    Source/Session.cpp
    Source/AutoDj.cpp
    Source/StemHandover.cpp
    Source/StemEnvelopes.cpp
    Source/Recorder.cpp
    Source/RecordTarget.cpp
    Source/DataPaths.cpp
    Source/Scs3d.cpp
    Source/Scs3dDevice.cpp
    Source/SurfaceLayout.cpp
    Source/DeckLayout.cpp
    Source/LabelStrip.cpp
    Source/OneDeckLandscape.cpp
    Source/LibraryFolders.cpp
    Source/Tips.cpp
    Source/PanelProtocol.cpp
    Source/PanelMap.cpp
    Source/PanelMapOneDeck.cpp
    Source/PlayMode.cpp
    Source/AuxPots.cpp
    Source/PanelOwnership.cpp
    Source/PanelFollowsWorkspace.cpp
    Source/PanelWorkspacePoller.cpp
    Source/PanelLink.cpp
    Source/PanelDevice.cpp
    Source/OneDeckAudio.cpp
    Source/AppSettings.cpp
    Source/AudioOutput.cpp
    Source/RecorderControls.cpp
    Source/StemCreatorLink.cpp
    Source/CoreTruth.cpp
    Source/OneDeckComponent.cpp
    Source/StemSpatialPopup.cpp
    Source/OneShotKeys.cpp
    Source/OrbitSwipe.cpp
    Source/StemColumn.cpp
    Source/OneDeckView.cpp
    Source/LevelMeter.cpp
    Source/DeckLinks.cpp)

target_compile_definitions(StemDeck PRIVATE
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:StemDeck,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:StemDeck,JUCE_VERSION>")

target_link_libraries(StemDeck
    PRIVATE
        stemdeck-juce
        a3-engine-core
        a3-links
        a3-jack-output
        a3-iem
        a3-spatial
        a3-spatial-view
        a3-analysis
        a3-deck
        PkgConfig::AUDIO_CODECS
        PkgConfig::JACK
        PkgConfig::RUBBERBAND
        a3t-read
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

option(STEMDECK_TESTS "Build the unit tests" OFF)
if(STEMDECK_TESTS)
    enable_testing()
    add_subdirectory(tests)
    add_subdirectory(tools/downbeat-eval)
    add_subdirectory(tools/stemdeck-analyse)
    add_subdirectory(tools/spatial-timing)
    add_subdirectory(tools/keylock-bench)
endif()
