cmake_minimum_required(VERSION 3.22)

# Werkt op macOS 11 (Big Sur) en nieuwer, Intel en Apple Silicon
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimale macOS-versie")

project(OGVPitch VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# JUCE zoeken: standaard je eigen map ~/JUCE (dezelfde als Vocal Rack).
# Andere plek? Bouw dan met: ./build.sh /pad/naar/JUCE
# Niet gevonden? Dan wordt JUCE 8 automatisch van GitHub gehaald.
# ---------------------------------------------------------------------------
set(JUCE_DIR "$ENV{HOME}/JUCE" CACHE PATH "Pad naar je JUCE-map")

if(EXISTS "${JUCE_DIR}/CMakeLists.txt")
    message(STATUS "JUCE gevonden in ${JUCE_DIR}")
    add_subdirectory("${JUCE_DIR}" "${CMAKE_BINARY_DIR}/JUCE")
else()
    message(STATUS "Geen JUCE in ${JUCE_DIR} - JUCE 8 wordt gedownload")
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.13
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable(JUCE)
endif()

juce_add_plugin(OGVPitch
    COMPANY_NAME "OGV"
    BUNDLE_ID "com.ogv.ogvpitch"
    PLUGIN_MANUFACTURER_CODE Vrka
    PLUGIN_CODE Tvm1
    FORMATS VST3 AU Standalone
    PRODUCT_NAME "OGV Pitch"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "OGV Pitch gebruikt je microfoon om je stem te meten."
    VST3_CATEGORIES Fx Pitch Shift
    COPY_PLUGIN_AFTER_BUILD TRUE
    # zodat de app audiobestanden kan openen (bijv. vanuit FL Studio > Tools)
    PLIST_TO_MERGE [[<plist><dict>
        <key>CFBundleDocumentTypes</key>
        <array><dict>
            <key>CFBundleTypeName</key><string>Audio</string>
            <key>CFBundleTypeRole</key><string>Editor</string>
            <key>LSHandlerRank</key><string>Alternate</string>
            <key>LSItemContentTypes</key><array><string>public.audio</string></array>
        </dict></array>
    </dict></plist>]])

target_sources(OGVPitch
    PRIVATE
        Source/PitchCore.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/NoteCanvas.cpp
        Source/StandaloneApp.cpp)

target_include_directories(OGVPitch PRIVATE Source)

target_compile_definitions(OGVPitch
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_USE_FLAC=1
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1)   # eigen app: opent een meegegeven audiobestand

target_link_libraries(OGVPitch
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_formats
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

option(OGVPITCH_LTO "Link Time Optimization (trager bouwen)" OFF)
if(OGVPITCH_LTO)
    target_link_libraries(OGVPitch PUBLIC juce::juce_recommended_lto_flags)
endif()

# Test van de rekenkern (optioneel): cmake --build build --target ogvpitch_test
add_executable(ogvpitch_test EXCLUDE_FROM_ALL tests/core_test.cpp Source/PitchCore.cpp)

# Test van de polyfone detectie (optioneel): cmake --build build --target ogvpitch_poly_test
add_executable(ogvpitch_poly_test EXCLUDE_FROM_ALL tests/poly_test.cpp Source/PolyCore.cpp)
