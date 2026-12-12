cmake_minimum_required(VERSION 3.22)

# Single source of truth for the version. The Windows version resource is
# generated from Source/Resources/GlassKeyVersion.rc.in at configure time (see
# below) and the installer reads VERSION too, so bumping VERSION is the only
# edit a release needs.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" GLASSKEY_VERSION LIMIT_COUNT 1)
string(STRIP "${GLASSKEY_VERSION}" GLASSKEY_VERSION)
if(NOT GLASSKEY_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "VERSION must be MAJOR.MINOR.PATCH (got '${GLASSKEY_VERSION}')")
endif()

project(GlassKey VERSION ${GLASSKEY_VERSION} LANGUAGES C CXX)

# Windows VERSIONINFO resource, generated so FILEVERSION/PRODUCTVERSION and the
# FileVersion/ProductVersion strings can never drift from VERSION. The file is
# written unconditionally (it is cheap and keeps the Windows build path simple).
string(REPLACE "." "," GLASSKEY_VERSION_COMMA "${GLASSKEY_VERSION}")
set(GLASSKEY_RC_TEMPLATE "${CMAKE_CURRENT_SOURCE_DIR}/Source/Resources/GlassKeyVersion.rc.in")
set(GLASSKEY_RC_FILE "${CMAKE_CURRENT_BINARY_DIR}/generated/GlassKeyVersion.rc")
configure_file("${GLASSKEY_RC_TEMPLATE}" "${GLASSKEY_RC_FILE}" @ONLY)
message(STATUS "GlassKey version ${GLASSKEY_VERSION} (resource: ${GLASSKEY_RC_FILE})")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Build options. Defaults keep the historical behaviour (everything is built);
# CI and DSP-only contributors can turn off the targets they don't have the
# Windows toolchain for.
option(GLASSKEY_BUILD_PLUGIN  "Build the VST3 and Standalone plugin targets" ON)
option(GLASSKEY_BUILD_TESTS   "Build the DSP accuracy test console app"      ON)
option(GLASSKEY_BUILD_PREVIEW "Build the UI screenshot/preview tool"         ON)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/JUCE/CMakeLists.txt")
    add_subdirectory(third_party/JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(
        JUCE
        URL https://github.com/juce-framework/JUCE/archive/refs/tags/8.0.6.tar.gz
        # Pinned so a fresh clone cannot silently build a different JUCE than the
        # one this project was tuned against (or whatever the network serves).
        URL_HASH SHA256=95752f8e8b37d802b4c10182bc757de7d88f0c8899e879afa8798589be306a11
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(JUCE)
endif()

set(GLASSKEY_DSP_SOURCES
    Source/DSP/MusicalTheory.h
    Source/DSP/KeyDetector.h
    Source/DSP/KeyDetector.cpp
    Source/DSP/BpmDetector.h
    Source/DSP/BpmDetector.cpp
    Source/DSP/AudioAnalyzer.h
    Source/DSP/AudioAnalyzer.cpp
)

set(GLASSKEY_AUDIO_SOURCES
    Source/Audio/RingBuffer.h
    Source/Audio/ProcessAudioEnumerator.h
    Source/Audio/ProcessAudioEnumerator.cpp
    Source/Audio/WindowsLoopbackCapture.h
    Source/Audio/WindowsLoopbackCapture.cpp
)

set(GLASSKEY_UI_SOURCES
    Source/UI/GlassStyle.h
    Source/UI/GlassComponents.h
    Source/UI/GlassComponents.cpp
)

set(GLASSKEY_PLUGIN_SOURCES
    Source/PluginProcessor.h
    Source/PluginProcessor.cpp
    Source/PluginEditor.h
    Source/PluginEditor.cpp
)

if(GLASSKEY_BUILD_PLUGIN)
juce_add_plugin(GlassKey
    VERSION ${GLASSKEY_VERSION}
    COMPANY_NAME "Rudra Balpande"
    BUNDLE_ID "com.rudrabalpande.glasskey"
    PLUGIN_MANUFACTURER_CODE Glky
    PLUGIN_CODE Gkey
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Analyzer
    FORMATS VST3 Standalone
    PRODUCT_NAME "GlassKey"
)

target_sources(GlassKey
    PRIVATE
        ${GLASSKEY_DSP_SOURCES}
        ${GLASSKEY_AUDIO_SOURCES}
        ${GLASSKEY_UI_SOURCES}
        ${GLASSKEY_PLUGIN_SOURCES}
)

target_include_directories(GlassKey
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_compile_definitions(GlassKey
    PUBLIC
        GLASSKEY_VERSION_STRING="${GLASSKEY_VERSION}"
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
    PRIVATE
        $<$<PLATFORM_ID:Windows>:NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A00000B JUCE_USER_DEFINED_RC_FILE="${GLASSKEY_RC_FILE}">
)

target_link_libraries(GlassKey
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
        $<$<PLATFORM_ID:Windows>:mmdevapi ole32 propsys avrt>
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

endif() # GLASSKEY_BUILD_PLUGIN

if(GLASSKEY_BUILD_TESTS)
juce_add_console_app(GlassKeyTests
    PRODUCT_NAME "GlassKeyTests"
)

target_sources(GlassKeyTests
    PRIVATE
        ${GLASSKEY_DSP_SOURCES}
        ${GLASSKEY_AUDIO_SOURCES}
        Tests/DspAccuracyTests.cpp
)

target_include_directories(GlassKeyTests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_compile_definitions(GlassKeyTests
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
    PRIVATE
        $<$<PLATFORM_ID:Windows>:NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A00000B>
)

target_link_libraries(GlassKeyTests
    PRIVATE
        juce::juce_core
        juce::juce_audio_basics
        juce::juce_dsp
        $<$<PLATFORM_ID:Windows>:mmdevapi ole32 propsys avrt>
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

endif() # GLASSKEY_BUILD_TESTS

if(GLASSKEY_BUILD_PREVIEW)
juce_add_console_app(GlassKeyPreview
    PRODUCT_NAME "GlassKeyPreview"
)

target_sources(GlassKeyPreview
    PRIVATE
        ${GLASSKEY_DSP_SOURCES}
        ${GLASSKEY_AUDIO_SOURCES}
        ${GLASSKEY_UI_SOURCES}
        ${GLASSKEY_PLUGIN_SOURCES}
        Tests/RenderPreview.cpp
)

target_include_directories(GlassKeyPreview
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/Source
)

target_compile_definitions(GlassKeyPreview
    PUBLIC
        GLASSKEY_VERSION_STRING="${GLASSKEY_VERSION}"
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
    PRIVATE
        $<$<PLATFORM_ID:Windows>:NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A00000B>
)

target_link_libraries(GlassKeyPreview
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
        $<$<PLATFORM_ID:Windows>:mmdevapi ole32 propsys avrt>
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

endif() # GLASSKEY_BUILD_PREVIEW
