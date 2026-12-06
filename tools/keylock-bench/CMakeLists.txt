# KEY quality offline: both key lock engines timed on one deck's four stems,
# optionally written out to compare by ear. No JUCE, JACK or audio device.
add_executable(stemdeck-keylock-bench
    main.cpp
    ${STEMDECK_A3_DECK_DIR}/KeyLockStretcher.cpp
    ${STEMDECK_A3_DECK_DIR}/KeyLock.cpp)
target_include_directories(stemdeck-keylock-bench PRIVATE ${STEMDECK_A3_DECK_DIR})
target_compile_features(stemdeck-keylock-bench PRIVATE cxx_std_17)
target_link_libraries(stemdeck-keylock-bench PRIVATE PkgConfig::RUBBERBAND)
