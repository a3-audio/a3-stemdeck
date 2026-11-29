# One deck's spatial DSP timed without a test runner (S1.4): a plain
# executable for machines that have no gtest, JACK or audio device.
add_executable(stemdeck-spatial-timing
    main.cpp)
# The engine and its timing harness are a3-library's since 2026-11-29.
target_include_directories(stemdeck-spatial-timing PRIVATE ${STEMDECK_A3_LIBRARY_DIR}/tests/spatial)
target_compile_features(stemdeck-spatial-timing PRIVATE cxx_std_17)
target_link_libraries(stemdeck-spatial-timing PRIVATE a3-spatial a3-analysis)
