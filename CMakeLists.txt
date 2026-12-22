cmake_minimum_required(VERSION 3.22)
project(grana VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    add_compile_definitions(_USE_MATH_DEFINES NOMINMAX)   # M_PI on Windows
    add_compile_options(/utf-8 /bigobj)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # no VC++ redistributable needed
endif()
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
if(APPLE)
    # one plugin for Apple Silicon and Intel Macs
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Mac architectures")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS")
endif()

option(GRANA_BUILD_PLUGIN "Build the JUCE plugin (AU, VST3, Standalone)" ON)
option(GRANA_COPY_PLUGIN "Copy the built plugins into the system plug-in folders" ON)
option(GRANA_BUILD_TESTS "Build the offline engine test" ON)

# ---- DSP engine: plain C++17, no JUCE ----------------------------------------
add_library(grana STATIC
    src/grana_util.cpp
    src/spectrum.cpp
    src/fx.cpp
    src/granular.cpp
    src/fft.cpp
    src/artifacts.cpp
    src/engine.cpp)
target_include_directories(grana PUBLIC src)
set_target_properties(grana PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(NOT MSVC)
    target_compile_options(grana PRIVATE $<$<CONFIG:Release>:-O3>)
endif()

if(GRANA_BUILD_TESTS)
    add_executable(render_demo test/render_demo.cpp)
    target_link_libraries(render_demo PRIVATE grana)
    add_executable(sound_check test/sound_check.cpp)
    target_link_libraries(sound_check PRIVATE grana)
endif()

# ---- JUCE plugin ---------------------------------------------------------------
if(GRANA_BUILD_PLUGIN)
    # Use a local JUCE checkout with -DJUCE_DIR=/path/to/JUCE, otherwise it is downloaded once.
    if(JUCE_DIR)
        add_subdirectory(${JUCE_DIR} JUCE)
    else()
        include(FetchContent)
        FetchContent_Declare(JUCE
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 8.0.4
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(JUCE)
    endif()

    juce_add_plugin(SqrtMachine
        PRODUCT_NAME "SQRT machine"
        COMPANY_NAME "stepoli"
        BUNDLE_ID com.stepoli.sqrtmachine
        PLUGIN_MANUFACTURER_CODE Stpl
        PLUGIN_CODE Sqrt
        FORMATS AU VST3 Standalone
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        VST3_CATEGORIES Instrument Synth
        AU_MAIN_TYPE kAudioUnitType_MusicDevice
        COPY_PLUGIN_AFTER_BUILD ${GRANA_COPY_PLUGIN})

    juce_add_binary_data(SqrtMachineData SOURCES resources/ChicagoFLF.ttf)

    target_sources(SqrtMachine PRIVATE
        plugin/Params.cpp
        plugin/Presets.cpp
        plugin/PluginProcessor.cpp
        plugin/PluginEditor.cpp
        plugin/Widgets.cpp)

    target_compile_definitions(SqrtMachine PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

    target_link_libraries(SqrtMachine
        PRIVATE
            grana
            SqrtMachineData
            juce::juce_audio_utils
            juce::juce_audio_processors
            juce::juce_gui_basics
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)

    # developer check: renders every preset headless and writes a PNG of the editor
    option(GRANA_BUILD_PLUGIN_CHECK "Build the headless plugin check" OFF)
    if(GRANA_BUILD_PLUGIN_CHECK)
        juce_add_console_app(PluginCheck PRODUCT_NAME "plugin_check")
        target_sources(PluginCheck PRIVATE test/plugin_check.cpp
            plugin/Params.cpp plugin/Presets.cpp plugin/PluginProcessor.cpp plugin/PluginEditor.cpp plugin/Widgets.cpp)
        target_compile_definitions(PluginCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
            JucePlugin_Name="SQRT machine")
        target_link_libraries(PluginCheck PRIVATE grana SqrtMachineData juce::juce_audio_utils
            juce::juce_audio_processors juce::juce_gui_basics juce::juce_recommended_config_flags)
    endif()
endif()
