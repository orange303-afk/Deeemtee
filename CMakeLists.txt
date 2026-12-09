cmake_minimum_required(VERSION 3.22)

option(DEEEMTEE_UNIVERSAL "Build macOS Universal Binary (arm64 + x86_64)" OFF)
if (APPLE AND DEEEMTEE_UNIVERSAL)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Build architectures for macOS" FORCE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS deployment version" FORCE)
endif()

project(Deeemtee VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(external/JUCE)

# ---------------------------------------------------------------------------
# WORLD vocoder (Modified BSD) — vocal analysis & pitch/formant synthesis
# ---------------------------------------------------------------------------
add_library(world_dsp STATIC
    external/World/src/cheaptrick.cpp
    external/World/src/common.cpp
    external/World/src/d4c.cpp
    external/World/src/dio.cpp
    external/World/src/fft.cpp
    external/World/src/harvest.cpp
    external/World/src/matlabfunctions.cpp
    external/World/src/stonemask.cpp
    external/World/src/synthesis.cpp)

target_include_directories(world_dsp PUBLIC external/World/src)

if (MSVC)
    target_compile_options(world_dsp PRIVATE /W0 /O2)
else()
    target_compile_options(world_dsp PRIVATE -w -O2)
endif()

set(DMT_PLUGIN_SOURCES
    src/dmt/PluginProcessor.cpp
    src/dmt/PluginProcessor.h
    src/dmt/PluginEditor.cpp
    src/dmt/PluginEditor.h
    src/dmt/HardwareLookAndFeel.cpp
    src/dmt/HardwareLookAndFeel.h
    src/dmt/PianoRoll.cpp
    src/dmt/PianoRoll.h
    src/dmt/MidiTextEditor.cpp
    src/dmt/MidiTextEditor.h
    src/dmt/PartModel.cpp
    src/dmt/PartModel.h
    src/dmt/RenderManager.cpp
    src/dmt/RenderManager.h
    src/dmt/VocalSynth.cpp
    src/dmt/VocalSynth.h
    src/dmt/EffectsRack.cpp
    src/dmt/EffectsRack.h
    src/dmt/AudioTools.cpp
    src/dmt/AudioTools.h
    src/dmt/PitchTracker.cpp
    src/dmt/PitchTracker.h
    src/dmt/Psola.cpp
    src/dmt/Psola.h
    src/dmt/SpeechEngine.h
    src/dmt/MacSpeechEngine.cpp
    src/dmt/MacSpeechEngine.h
    src/dmt/SapiEngine.cpp
    src/dmt/SapiEngine.h
    src/dmt/ToneEngine.cpp
    src/dmt/ToneEngine.h
    src/dmt/Model.h)

juce_add_binary_data(DeeemteeAssets
    NAMESPACE dmt_assets
    SOURCES
        assets/chassis_top.png
        assets/bezel_left.png
        assets/bezel_right.png
        assets/bezel_bottom.png
        assets/screen_glass.png
        assets/lcd_font.ttf
        assets/knob_black_strip.png
        assets/btn_amber_off.png
        assets/btn_amber_on.png
        assets/btn_cream_off.png
        assets/btn_metal_off.png
        assets/btn_metal_on.png
        assets/default_schpongled.dmtpreset)

if (APPLE)
    set(DMT_PLUGIN_FORMATS Standalone VST3 AU)
else()
    set(DMT_PLUGIN_FORMATS Standalone VST3)
endif()

juce_add_plugin(Deeemtee
    COMPANY_NAME "Deeemtee"
    BUNDLE_ID "com.deeemtee.plugin"
    PLUGIN_MANUFACTURER_CODE Dmte
    PLUGIN_CODE Dmt1
    FORMATS ${DMT_PLUGIN_FORMATS}
    PRODUCT_NAME "Deeemtee"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD TRUE
    VST3_CATEGORIES "Instrument Synth"
    AU_MAIN_TYPE "kAudioUnitType_MusicDevice")

target_sources(Deeemtee PRIVATE ${DMT_PLUGIN_SOURCES})

target_include_directories(Deeemtee SYSTEM PRIVATE
    external
    external/signalsmith-stretch)

target_compile_definitions(Deeemtee PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(Deeemtee PRIVATE
    DeeemteeAssets
    world_dsp
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_gui_basics
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------------------
# Headless verification harness (timing, fit mode, WORLD/Stretch, demo render)
# ---------------------------------------------------------------------------
juce_add_console_app(dmt_render_test PRODUCT_NAME "dmt_render_test")

target_sources(dmt_render_test PRIVATE tests/render_test/main.cpp ${DMT_PLUGIN_SOURCES})

target_include_directories(dmt_render_test PRIVATE src)
target_include_directories(dmt_render_test SYSTEM PRIVATE
    external
    external/signalsmith-stretch)

target_compile_definitions(dmt_render_test PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1)

target_link_libraries(dmt_render_test PRIVATE
    DeeemteeAssets
    world_dsp
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_gui_basics
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

if (WIN32)
    add_subdirectory(tools/tts_probe)
endif()
