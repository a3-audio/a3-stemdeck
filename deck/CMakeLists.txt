# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
# a3-deck: the deck engine -- one deck's player, key lock, spatial ports and
# host -- as a library of its own, so StemDeck and A3 Tunes play through one
# engine (S2, 2026-12-06). No UI and no audio device: a program brings its own
# window and its own output, and calls DeckHost::render.
#
# The consumer adds a3-library, a3-mkv-format and a3-analysis first (their
# targets a3-spatial and a3-analysis) and names its JUCE module library in
# A3_DECK_JUCE_TARGET: one JUCE in the program, as for a3-analysis.
if(NOT A3_DECK_JUCE_TARGET OR NOT TARGET ${A3_DECK_JUCE_TARGET})
    message(FATAL_ERROR "a3-deck: set A3_DECK_JUCE_TARGET to the program's JUCE module library before add_subdirectory(deck)")
endif()
foreach(needed a3-analysis a3-spatial)
    if(NOT TARGET ${needed})
        message(FATAL_ERROR "a3-deck needs the target ${needed}: add a3-library and a3-analysis before add_subdirectory(deck)")
    endif()
endforeach()
if(NOT TARGET PkgConfig::RUBBERBAND)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(RUBBERBAND REQUIRED IMPORTED_TARGET rubberband)
endif()

add_library(a3-deck STATIC
    DeckHost.cpp
    DeckInstance.cpp
    DeckSpatialPorts.cpp
    EventRecorder.cpp
    FollowLeader.cpp
    KeyLock.cpp
    KeyLockStretcher.cpp
    Remote.cpp
    Session.cpp
    StemDeckPlayer.cpp)
# The headers are included by their bare names (#include "StemDeckPlayer.h"), as
# when they were the app's own.
target_include_directories(a3-deck PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(a3-deck PUBLIC cxx_std_17)
target_link_libraries(a3-deck
    PUBLIC
        ${A3_DECK_JUCE_TARGET}
        a3-analysis
        a3-spatial
        PkgConfig::RUBBERBAND)
# The same optimisation and warnings as when these files were the app's sources.
if(TARGET juce::juce_recommended_config_flags)
    target_link_libraries(a3-deck PRIVATE juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
endif()
