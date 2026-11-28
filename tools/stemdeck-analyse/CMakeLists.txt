# Analyses a whole stem library the way StemDeck does when a set is loaded
# (tempo grid, the bar's one, section features) and keeps the results in an
# analysis cache. Built with the tests, like the other tools.
#   stemdeck-analyse [--cache FILE] [--dry-run] [--only NAME] <stems folder>
juce_add_console_app(stemdeck-analyse PRODUCT_NAME "stemdeck-analyse")
juce_generate_juce_header(stemdeck-analyse)
set_target_properties(stemdeck-analyse PROPERTIES EXCLUDE_FROM_ALL ON)

target_sources(stemdeck-analyse PRIVATE
    Main.cpp)

target_compile_definitions(stemdeck-analyse PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_link_libraries(stemdeck-analyse
    PRIVATE
        # The analysis comes from a3-analysis, built on stemdeck-juce: its
        # JUCE, not a second one compiled from the juce:: modules here.
        stemdeck-juce
        a3-analysis
        PkgConfig::AUDIO_CODECS
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)
