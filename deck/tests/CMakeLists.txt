# SPDX-FileCopyrightText: 2026 Raphael Eismann
# SPDX-License-Identifier: GPL-3.0-or-later
# a3-deck-tests: the engine's tests on a3-deck and GoogleTest alone. No include
# directory of the app: a deck header that reached into Source/ fails here.
find_package(GTest REQUIRED)
add_executable(a3-deck-tests
    DeckGolden.cpp
    DeckHost.cpp
    DecodeGrowing.cpp
    PlayerKeyLockEngine.cpp
    PlayerLoop.cpp
    TwoDecks.cpp)
target_compile_features(a3-deck-tests PRIVATE cxx_std_17)
# DeckGolden.cpp: the deck's render, held bit for bit against golden/deck-render.txt.
target_compile_definitions(a3-deck-tests PRIVATE A3_DECK_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden")
target_link_libraries(a3-deck-tests PRIVATE GTest::gtest GTest::gtest_main a3-deck)
# The hosts start JUCE's message thread (ScopedJuceInitialiser_GUI). No window
# opens, but on the rig an X server is the live screen: under xvfb-run when it
# exists, as for StemDeck's runners.
find_program(XVFB_RUN xvfb-run)
if(XVFB_RUN)
    set_target_properties(a3-deck-tests PROPERTIES CROSSCOMPILING_EMULATOR "${XVFB_RUN};-a")
endif()
include(GoogleTest)
gtest_discover_tests(a3-deck-tests)
