cmake_minimum_required(VERSION 3.22)

project(Deeemtee VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(external/JUCE)

set(DMT_PLUGIN_SOURCES
    src/dmt/PluginProcessor.cpp
    src/dmt/PluginProcessor.h
    src/dmt/PluginEditor.cpp
    src/dmt/PluginEditor.h
    src/dmt/PianoRoll.cpp
    src/dmt/PianoRoll.h
    src/dmt/PartModel.cpp
    src/dmt/PartModel.h
    src/dmt/RenderManager.cpp
    src/dmt/RenderManager.h
    src/dmt/AudioTools.cpp
    src/dmt/PitchTracker.cpp
    src/dmt/PitchTracker.h
    src/dmt/PitchShift.cpp
    src/dmt/PitchShift.h
    src/dmt/AudioTools.h
    src/dmt/SpeechEngine.h
    src/dmt/SapiEngine.cpp
    src/dmt/SapiEngine.h
    src/dmt/ToneEngine.cpp
    src/dmt/ToneEngine.h
    src/dmt/Model.h)

juce_add_plugin(Deeemtee
    COMPANY_NAME "Deeemtee"
    BUNDLE_ID "com.deeemtee.plugin"
    PLUGIN_MANUFACTURER_CODE Dmte
    PLUGIN_CODE Dmt1
    FORMATS Standalone VST3
    PRODUCT_NAME "Deeemtee"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD TRUE
    VST3_CATEGORIES "Instrument Synth"
    AU_MAIN_TYPE "kAudioUnitType_MusicDevice")

target_sources(Deeemtee PRIVATE ${DMT_PLUGIN_SOURCES})

target_compile_definitions(Deeemtee PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(Deeemtee PRIVATE
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_gui_basics
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------------------
# Headless verification harness (timing, fit mode, demo render)
# ---------------------------------------------------------------------------
juce_add_console_app(dmt_render_test PRODUCT_NAME "dmt_render_test")

target_sources(dmt_render_test PRIVATE tests/render_test/main.cpp ${DMT_PLUGIN_SOURCES})

target_include_directories(dmt_render_test PRIVATE src)

target_compile_definitions(dmt_render_test PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1)

target_link_libraries(dmt_render_test PRIVATE
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_gui_basics
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

add_subdirectory(tools/tts_probe)
