cmake_minimum_required(VERSION 3.22)

project(GRIM_AMP VERSION 0.1.0 LANGUAGES C CXX)

# ------------------------------------------------------------------------------
#  Options
# ------------------------------------------------------------------------------
# Point this at a local JUCE checkout to skip the download, e.g.
#   cmake -B build -DGRIMAMP_JUCE_PATH=C:/dev/JUCE
set(GRIMAMP_JUCE_PATH "" CACHE PATH "Optional path to a local JUCE checkout")
set(GRIMAMP_JUCE_TAG "9.0.7" CACHE STRING "JUCE git tag fetched when GRIMAMP_JUCE_PATH is empty")
option(GRIMAMP_BUILD_TESTS "Build the headless engine test runner" ON)
option(GRIMAMP_COPY_PLUGIN "Copy the VST3 into the system plug-in folder after building" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
endif()

if(MSVC)
    # Static runtime: the VST3 bundle does not depend on the user's VC++ redistributable.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# ------------------------------------------------------------------------------
#  JUCE
# ------------------------------------------------------------------------------
if(GRIMAMP_JUCE_PATH)
    add_subdirectory(${GRIMAMP_JUCE_PATH} ${CMAKE_BINARY_DIR}/JUCE EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        ${GRIMAMP_JUCE_TAG}
        GIT_SHALLOW    TRUE
        GIT_PROGRESS   TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# ------------------------------------------------------------------------------
#  Shared engine code
#  An INTERFACE library, so the plug-in and the test runner each compile the
#  sources and JUCE modules with their own settings (the pattern JUCE's own
#  CMake API is designed around: modules are INTERFACE targets too).
# ------------------------------------------------------------------------------
add_library(GrimAmpShared INTERFACE)

target_sources(GrimAmpShared INTERFACE
    Source/Core/StateLayout.cpp
    Source/Core/ModuleRegistry.cpp
    Source/Core/ResourceLibrary.cpp
    Source/Engine/GraphCompiler.cpp
    Source/Engine/SynthEngine.cpp
    Source/Engine/VoiceManager.cpp
    Source/Engine/FxRack.cpp
    Source/Engine/StateController.cpp
    Source/Modulation/BreakpointShape.cpp
    Source/Modulation/LfoModule.cpp
    Source/Modulation/ModulationEngine.cpp
    Source/Generators/PrimitiveOscillator.cpp
    Source/Generators/WavetableOscillator.cpp
    Source/Generators/Granulator.cpp
    Source/Generators/NoiseFoley.cpp
    Source/Fx/CoreFx.cpp
    Source/Fx/Filters.cpp
    Source/Fx/Distortion.cpp
    Source/Fx/Multiband.cpp
    Source/Fx/Convolver.cpp
    Source/Fx/StandardFx.cpp
    Source/PluginProcessor.cpp
    Source/UI/PixelFont.cpp
    Source/UI/WinampLookAndFeel.cpp
    Source/UI/Visualisers.cpp
    Source/UI/ModuleUi.cpp
    Source/UI/ModuleVisuals.cpp
    Source/UI/ModulationUi.cpp
    Source/PluginEditor.cpp)

target_include_directories(GrimAmpShared INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/Source)

target_compile_definitions(GrimAmpShared INTERFACE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_SILENCE_XCODE_15_LINKER_WARNING=1
    GRIMAMP_VERSION_STRING="${PROJECT_VERSION}")

target_link_libraries(GrimAmpShared INTERFACE
    juce::juce_audio_processors
    juce::juce_dsp
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)

# ------------------------------------------------------------------------------
#  Plug-in
# ------------------------------------------------------------------------------
juce_add_plugin(GrimAmp
    PRODUCT_NAME                "GRIM AMP"
    COMPANY_NAME                "GRIM AUDIO"
    BUNDLE_ID                   "audio.grim.grimamp"
    PLUGIN_MANUFACTURER_CODE    Grim
    PLUGIN_CODE                 GrAm
    FORMATS                     VST3
    IS_SYNTH                    TRUE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    VST3_CATEGORIES             Instrument Synth
    COPY_PLUGIN_AFTER_BUILD     ${GRIMAMP_COPY_PLUGIN})

target_sources(GrimAmp PRIVATE Source/PluginEntry.cpp)
target_link_libraries(GrimAmp PRIVATE GrimAmpShared)

# ------------------------------------------------------------------------------
#  Headless tests: state round-trip, snapshot hand-over, modulation, rendering
# ------------------------------------------------------------------------------
if(GRIMAMP_BUILD_TESTS)
    juce_add_console_app(GrimAmpTests PRODUCT_NAME "GrimAmpTests")
    target_sources(GrimAmpTests PRIVATE Tests/EngineTests.cpp)
    target_compile_definitions(GrimAmpTests PRIVATE JUCE_UNIT_TESTS=1)
    target_link_libraries(GrimAmpTests PRIVATE GrimAmpShared)

    juce_add_gui_app(GrimAmpSnapshot PRODUCT_NAME "GrimAmpSnapshot")
    target_sources(GrimAmpSnapshot PRIVATE Tests/EditorSnapshot.cpp)
    target_compile_definitions(GrimAmpSnapshot PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(GrimAmpSnapshot PRIVATE GrimAmpShared)

    enable_testing()
    add_test(NAME GrimAmpEngine COMMAND GrimAmpTests)
endif()
