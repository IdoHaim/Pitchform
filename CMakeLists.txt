cmake_minimum_required(VERSION 3.22)

project(Pitchform VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")  # no VC++ redist needed

# JUCE is downloaded automatically the first time you build.
include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        9.0.6
    GIT_SHALLOW    ON)
FetchContent_MakeAvailable(JUCE)

if(APPLE)
    set(PITCHFORM_FORMATS VST3 AU)
else()
    set(PITCHFORM_FORMATS VST3)
endif()

juce_add_plugin(Pitchform
    COMPANY_NAME                "Pitchpan"
    BUNDLE_ID                   com.pitchpan.pitchform
    PLUGIN_MANUFACTURER_CODE    Ppan
    PLUGIN_CODE                 Ptfm
    FORMATS                     ${PITCHFORM_FORMATS}
    PRODUCT_NAME                "Pitchform"
    DESCRIPTION                 "Vocal pitch editor"
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            FALSE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD     FALSE
    VST3_CATEGORIES             Fx Pitch Shift
    AU_MAIN_TYPE                kAudioUnitType_Effect)

target_sources(Pitchform PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/PianoRoll.cpp
    Source/PitchformUI.cpp
    Source/Session.cpp)

target_compile_definitions(Pitchform PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(Pitchform
    PRIVATE
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)
