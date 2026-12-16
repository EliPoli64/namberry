cmake_minimum_required(VERSION 3.22)
project(NAMBerry VERSION 0.1.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# --- JUCE Integration ---
set(JUCE_DIR "${CMAKE_SOURCE_DIR}/JUCE")
if(EXISTS "${JUCE_DIR}/CMakeLists.txt")
    add_subdirectory(JUCE)
else()
    find_package(JUCE REQUIRED CONFIG)
endif()

# --- NAM inference (NeuralAudio, as used by neural-amp-modeler-lv2) ---
set(NA_DIR "${CMAKE_SOURCE_DIR}/deps/NeuralAudio")
if(EXISTS "${NA_DIR}/CMakeLists.txt")
    # Trim optional heavy pieces we do not need.
    set(BUILD_UTILS OFF CACHE BOOL "" FORCE)

    # NeuralAudio still uses the pre-1.8 form
    #   source_group(<name> <dir> FILES <src>...)
    # Older CMake ignored the stray <dir> argument, CMake 4.5 rejects it with
    # "source_group given unknown argument". Source groups only affect IDE
    # folder layout, so a no-op command is enough. The macro shadows the
    # built-in for the rest of the configure run, so NAMBerry's own CMake code
    # must not call source_group() while it is in place. Remove the shim once
    # NeuralAudio fixes its CMakeLists.
    macro(source_group)
    endmacro()

    add_subdirectory(${NA_DIR} NeuralAudioBuild)
    set(NAM_LINK_TARGET NeuralAudio)
    set(NAM_AVAILABLE TRUE)
else()
    message(WARNING "NeuralAudio not found at ${NA_DIR}; building without NAM inference.")
    add_library(NAMStub INTERFACE)
    set(NAM_LINK_TARGET NAMStub)
    set(NAM_AVAILABLE FALSE)
endif()

# --- Plugin Target ---
juce_add_plugin(NAMBerry
    COMPANY_NAME "NAMberry"
    PLUGIN_NAME "NAMberry"
    VERSION "0.1.0"
    BUNDLE_ID "com.elipoli.namberry"
    IS_SYNTH FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    PLUGIN_MANUFACTURER_CODE NmBr
    PLUGIN_CODE NmBy
    FORMATS VST3 Standalone
    PRODUCT_NAME "NAMberry"
    ICON_BIG "src/icon.svg"
)

juce_generate_juce_header(NAMBerry)

# --- Embedded UI assets (header wordmark and app icon) ---
juce_add_binary_data(NAMBerryBinaryData
    SOURCES
        src/logoNameWhite.svg
        src/logoNameColored.svg
        src/icon.svg
        src/fonts/Baumans-Regular.ttf
        src/fonts/Seven-Segment.ttf
)

# --- Source Files ---
target_sources(NAMBerry PRIVATE
    src/main.cpp
    src/PluginProcessor.cpp
    src/PluginEditor.cpp
    src/directory_browser.cpp
    src/nam_model_loader.cpp
    src/impersonator.cpp
    src/acoustic_sim.cpp
    src/ir_loader.cpp
    src/reverb_ir_loader.cpp
    src/multi_band_eq.cpp
    src/post_amp_eq.cpp
    src/signal_spectrum.cpp
    src/drop_tuner.cpp
    src/digital_capo.cpp
    src/pitch_shifter.cpp
    src/modulation_effects.cpp
    src/chorus_ensemble.cpp
    src/compressor.cpp
    src/noise_gate.cpp
    src/post_effects.cpp
    src/room_sim.cpp
    src/midi_control_map.cpp
    src/wah_effects.cpp
    src/clean_boost.cpp
    src/feedbacker.cpp
)

target_include_directories(NAMBerry
    PRIVATE
        src
        include
    PUBLIC
        "${CMAKE_SOURCE_DIR}/deps/signalsmith-stretch"
        "${CMAKE_SOURCE_DIR}/deps/signalsmith-linear/include"
)

# --- Link Libraries ---
target_link_libraries(NAMBerry
    PRIVATE
        NAMBerryBinaryData
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_audio_basics
        juce::juce_gui_basics
        juce::juce_gui_extra
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

if(NAM_AVAILABLE)
    target_link_libraries(NAMBerry PRIVATE ${NAM_LINK_TARGET})
    target_include_directories(NAMBerry PRIVATE "${NA_DIR}")
endif()

# --- Compile Definitions & Eigen Flags ---
target_compile_definitions(NAMBerry PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    EIGEN_MAX_ALIGN_BYTES=0
    EIGEN_DONT_VECTORIZE
)

# Use the project's standalone app (src/main.cpp) so it can open with a
# low-latency default buffer size. This only affects the Standalone format.
target_compile_definitions(NAMBerry PUBLIC
    JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1
)

if(NAM_AVAILABLE)
    target_compile_definitions(${NAM_LINK_TARGET} PRIVATE
        EIGEN_MAX_ALIGN_BYTES=0
        EIGEN_DONT_VECTORIZE
    )
endif()

# --- Offline render smoke test ---
juce_add_console_app(NAMBerryOfflineTest
    PRODUCT_NAME "NAMBerryOfflineTest"
)

target_sources(NAMBerryOfflineTest PRIVATE tests/offline_render.cpp)
target_include_directories(NAMBerryOfflineTest PRIVATE src include)

target_link_libraries(NAMBerryOfflineTest
    PRIVATE
        NAMBerry
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_audio_basics
        juce::juce_gui_basics
        juce::juce_gui_extra
        juce::juce_dsp
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

target_compile_definitions(NAMBerryOfflineTest PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    # Lets the test pump the message loop (runDispatchLoopUntil) so the
    # acoustic-sim auto-off's AsyncUpdater callback can be delivered.
    JUCE_MODAL_LOOPS_PERMITTED=1
)

if(NAM_AVAILABLE)
    target_link_libraries(NAMBerryOfflineTest PRIVATE ${NAM_LINK_TARGET})
    target_include_directories(NAMBerryOfflineTest PRIVATE "${NA_DIR}")
endif()

# --- UI snapshot tool (renders each tab to PNG headlessly) ---
juce_add_console_app(NAMBerryUiSnapshot
    PRODUCT_NAME "NAMBerryUiSnapshot"
)

target_sources(NAMBerryUiSnapshot PRIVATE tests/ui_snapshot.cpp)
target_include_directories(NAMBerryUiSnapshot PRIVATE src include)

target_link_libraries(NAMBerryUiSnapshot
    PRIVATE
        NAMBerry
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_audio_basics
        juce::juce_gui_basics
        juce::juce_gui_extra
        juce::juce_dsp
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

target_compile_definitions(NAMBerryUiSnapshot PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
)

if(NAM_AVAILABLE)
    target_link_libraries(NAMBerryUiSnapshot PRIVATE ${NAM_LINK_TARGET})
    target_include_directories(NAMBerryUiSnapshot PRIVATE "${NA_DIR}")
endif()
