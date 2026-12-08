cmake_minimum_required(VERSION 3.22)
# CI passes -DSMPLCLIP_VERSION=0.1.<build number>; the update checker compares it with the latest release
# Major.minor lives in plugin/VERSION; the patch number is added by CI (commits since VERSION changed).
file(READ "${CMAKE_CURRENT_LIST_DIR}/VERSION" SMPLCLIP_BASE_VERSION)
string(STRIP "${SMPLCLIP_BASE_VERSION}" SMPLCLIP_BASE_VERSION)
set(SMPLCLIP_VERSION "${SMPLCLIP_BASE_VERSION}.0" CACHE STRING "Plugin version")
project(SMPLCLIP VERSION ${SMPLCLIP_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(JUCE)

juce_add_plugin(SMPLCLIP
    COMPANY_NAME "SMPL"
    PRODUCT_NAME "SMPL-CLIP"
    VERSION ${SMPLCLIP_VERSION}
    PLUGIN_MANUFACTURER_CODE Smpl
    PLUGIN_CODE Sclp
    FORMATS VST3
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Dynamics)

target_sources(SMPLCLIP PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Engine.cpp
    Source/Views.cpp)

target_compile_definitions(SMPLCLIP PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(SMPLCLIP
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
        juce::juce_opengl
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Offline DSP tests (run: plugin/build/SMPLCLIP_Tests_artefacts/Release/SMPLCLIP_Tests)
juce_add_console_app(SMPLCLIP_Tests PRODUCT_NAME "SMPLCLIP_Tests")
target_sources(SMPLCLIP_Tests PRIVATE Source/Engine.cpp Tests/EngineTests.cpp)
target_include_directories(SMPLCLIP_Tests PRIVATE Source)
target_compile_definitions(SMPLCLIP_Tests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(SMPLCLIP_Tests PRIVATE juce::juce_dsp juce::juce_audio_basics juce::juce_gui_basics PUBLIC juce::juce_recommended_config_flags)

# Minimal VST3 host used to smoke-test the built plugin (load, process, state, editor screenshot)
juce_add_console_app(SMPLCLIP_HostCheck PRODUCT_NAME "SMPLCLIP_HostCheck")
target_sources(SMPLCLIP_HostCheck PRIVATE Tests/HostCheck.cpp)
target_compile_definitions(SMPLCLIP_HostCheck PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(SMPLCLIP_HostCheck PRIVATE juce::juce_audio_processors juce::juce_gui_basics PUBLIC juce::juce_recommended_config_flags)
