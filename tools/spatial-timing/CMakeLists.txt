# One deck's spatial DSP timed without a test runner (S1.4): a plain
# executable for machines that have no gtest, JACK or audio device.
add_executable(stemdeck-spatial-timing
    main.cpp
    ${CMAKE_SOURCE_DIR}/Source/SteadyBed.cpp
    ${CMAKE_SOURCE_DIR}/Source/DeckSpatial.cpp
    ${CMAKE_SOURCE_DIR}/Source/SpatialLaw.cpp)
target_include_directories(stemdeck-spatial-timing PRIVATE ${CMAKE_SOURCE_DIR}/Source)
target_compile_features(stemdeck-spatial-timing PRIVATE cxx_std_17)
target_link_libraries(stemdeck-spatial-timing PRIVATE a3-engine-core a3-iem)
