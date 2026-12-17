cmake_minimum_required(VERSION 3.25)

project(Swellform VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(SWELLFORM_BUILD_PLUGIN "Build the audio plugin (fetches JUCE)" ON)
option(SWELLFORM_BUILD_TESTS  "Build the DSP unit tests (fetches Catch2)" ON)

include(FetchContent)

# ---------------------------------------------------------------------------
# DSP core: plain C++, no JUCE dependency, so it can be unit-tested on its own.
# ---------------------------------------------------------------------------
add_library(swellform_dsp INTERFACE)
target_include_directories(swellform_dsp INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/source)
target_compile_features(swellform_dsp INTERFACE cxx_std_20)

# ---------------------------------------------------------------------------
# Plugin
# ---------------------------------------------------------------------------
if(SWELLFORM_BUILD_PLUGIN)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.18-security   # latest JUCE 8 release
        GIT_SHALLOW    TRUE
        GIT_PROGRESS   TRUE)
    FetchContent_MakeAvailable(JUCE)

    set(SWELLFORM_FORMATS VST3 Standalone)
    if(APPLE)
        list(APPEND SWELLFORM_FORMATS AU)
    endif()

    juce_add_plugin(Swellform
        COMPANY_NAME              "Swellform Audio"      # placeholder
        BUNDLE_ID                 "com.swellformaudio.swellform"
        PLUGIN_MANUFACTURER_CODE  Swfa                   # placeholder
        PLUGIN_CODE               Swf1                   # placeholder
        FORMATS                   ${SWELLFORM_FORMATS}
        PRODUCT_NAME              "Swellform"
        DESCRIPTION               "Pluck-triggered attack/decay envelope"
        IS_SYNTH                  FALSE
        NEEDS_MIDI_INPUT          TRUE                   # MIDI note-on fires the envelope
        NEEDS_MIDI_OUTPUT         FALSE
        IS_MIDI_EFFECT            FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        COPY_PLUGIN_AFTER_BUILD   FALSE
        VST3_CATEGORIES           Fx Dynamics
        AU_MAIN_TYPE              kAudioUnitType_MusicEffect)  # 'aumf' so AU hosts send it MIDI

    target_sources(Swellform PRIVATE
        source/PluginProcessor.cpp
        source/PluginProcessor.h
        source/PluginEditor.cpp
        source/PluginEditor.h
        source/ui/Theme.h
        source/ui/Widgets.h
        source/dsp/PolyEnvelopeBank.h)

    target_compile_definitions(Swellform PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

    target_link_libraries(Swellform
        PRIVATE
            swellform_dsp
            juce::juce_audio_utils
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(SWELLFORM_BUILD_TESTS)
    FetchContent_Declare(Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG        v3.16.1
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(Catch2)

    add_executable(swellform_tests
        tests/EnvelopeTests.cpp
        tests/OnsetDetectorTests.cpp
        tests/EngineTests.cpp
        tests/PolyTests.cpp
        tests/DetectionSpeedTests.cpp)
    target_link_libraries(swellform_tests PRIVATE swellform_dsp Catch2::Catch2WithMain)

    enable_testing()
    add_test(NAME swellform_tests COMMAND swellform_tests)
endif()
