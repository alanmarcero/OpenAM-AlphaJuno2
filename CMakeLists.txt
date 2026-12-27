# OpenAM-AlphaJuno2: Hardware-Level 1985 Alpha Juno-2 (JU-2) & PG-300 Emulator
cmake_minimum_required(VERSION 3.22)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "macOS Universal architectures")
    endif()
endif()
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" PLUGIN_VERSION LIMIT_COUNT 1)
string(STRIP "${PLUGIN_VERSION}" PLUGIN_VERSION)
project(OpenAlphaJuno2 VERSION ${PLUGIN_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(
        $<$<COMPILE_LANGUAGE:CXX>:/clang:-fdelayed-template-parsing>
        $<$<COMPILE_LANGUAGE:CXX>:/clang:-Wno-delayed-template-parsing-in-cxx20>)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(OpenAMSuite)
include(CTest)

option(OPENAM_AJ2_TRADEMARK_FREE "Use debranded OpenAM faceplate wordmarks" ON)
option(OPENAM_AJ2_BUILD_PLUGIN "Build JUCE VST3 / AU / LV2 / CLAP / Standalone plugin" ON)
option(OPENAM_AJ2_BUILD_TESTS "Build pure C++20 hardware, DSP, SysEx, and standalone tests" ON)
set(OPENAM_AJ2_EMBED_ROM_PATH "" CACHE FILEPATH "Optional private path to embed a 16 KB Alpha Juno-2 EPROM at build time (empty by default)")

# Pure C++20 8032 CPU, HD44780 LCD, MB87123/IR3R05/MN3009 analog engine, board, ROM id, SysEx, and standalone core
set(AJ2_CORE_SOURCES
    src/hw/Cpu8051.cpp
    src/hw/HD44780.cpp
    src/hw/Aj2Rom.cpp
    src/hw/Aj2Sysex.cpp
    src/hw/Aj2Analog.cpp
    src/hw/Aj2Board.cpp
    src/hw/Aj2StandaloneEngine.cpp
)
add_library(alphajuno2_core STATIC ${AJ2_CORE_SOURCES})
set_target_properties(alphajuno2_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(alphajuno2_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(MSVC)
    target_compile_options(alphajuno2_core PRIVATE /O2 /fp:precise /W3)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(alphajuno2_core PRIVATE /clang:-O3)
    endif()
else()
    target_compile_options(alphajuno2_core PRIVATE
        -iquote "${CMAKE_CURRENT_SOURCE_DIR}"
        -ffp-contract=off -Wall -Wextra)
    set_source_files_properties(
        src/hw/Aj2Rom.cpp
        src/hw/Aj2Sysex.cpp
        src/hw/Aj2Analog.cpp
        src/hw/Aj2Board.cpp
        src/hw/Aj2StandaloneEngine.cpp
        PROPERTIES COMPILE_OPTIONS "-Wshadow;-Wunreachable-code"
    )
endif()

if(OPENAM_AJ2_BUILD_TESTS)
    foreach(t IN ITEMS test_8032 test_aj2_dsp test_aj2_sysex test_aj2_standalone)
        add_executable(${t} "tests/${t}.cpp")
        target_link_libraries(${t} PRIVATE alphajuno2_core)
        target_compile_definitions(${t} PRIVATE AJ2_PRESETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/presets")
        if(NOT MSVC)
            target_compile_options(${t} PRIVATE
                -iquote "${CMAKE_CURRENT_SOURCE_DIR}"
                -ffp-contract=off -Wall -Wextra)
            if(NOT t STREQUAL "test_8032")
                target_compile_options(${t} PRIVATE -Wshadow -Wunreachable-code)
            endif()
        endif()
        add_test(NAME ${t} COMMAND ${t})
    endforeach()

    add_executable(test_aj2_hw tests/test_aj2_hw.cpp)
    target_link_libraries(test_aj2_hw PRIVATE alphajuno2_core)
    target_compile_definitions(test_aj2_hw PRIVATE AJ2_PRESETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/presets")
    if(NOT MSVC)
        target_compile_options(test_aj2_hw PRIVATE
            -iquote "${CMAKE_CURRENT_SOURCE_DIR}"
            -ffp-contract=off -Wall -Wextra -Wshadow -Wunreachable-code)
    endif()
endif()

if(OPENAM_AJ2_BUILD_PLUGIN)
    set(OPENAM_AJ2_JUCE_DIR "" CACHE PATH "Path to local JUCE 8 checkout (empty: FetchContent 8.0.9)")
    if(OPENAM_AJ2_JUCE_DIR)
        add_subdirectory(${OPENAM_AJ2_JUCE_DIR} juce)
    else()
        include(FetchContent)
        FetchContent_Declare(juce
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 8.0.9
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(juce)
    endif()

    # Embedded SIL OFL 1.1 static fonts (zero system-font reliance)
    juce_add_binary_data(Aj2FontData
        HEADER_NAME "Aj2FontData.h"
        NAMESPACE Aj2FontData
        SOURCES
            fonts/ArchivoCondensed-Bold.ttf
            fonts/ArchivoSemiCondensed-Bold.ttf
            fonts/Jost-Bold.ttf
            fonts/Jost-SemiBold.ttf
            fonts/Jost-Medium.ttf
            fonts/JetBrainsMono-Medium.ttf
    )
    set_target_properties(Aj2FontData PROPERTIES POSITION_INDEPENDENT_CODE ON)

    # Embedded Alpha Juno / MKS-50 SysEx preset banks (zero EPROM binaries)
    juce_add_binary_data(Aj2PresetData
        HEADER_NAME "Aj2PresetData.h"
        NAMESPACE Aj2PresetData
        SOURCES
            presets/Alan_M_AlphaJuno2_Bank_A.syx
            presets/aj2_factory_preset.syx
            presets/aj2_factory_memory.syx
            presets/aj2_factory_alt.syx
            presets/aj2_mythical.syx
            presets/aj2_llamamusic_collection.syx
    )
    set_target_properties(Aj2PresetData PROPERTIES POSITION_INDEPENDENT_CODE ON)

    set(AJ2_EMBED_ROM_TARGET "")
    if(OPENAM_AJ2_EMBED_ROM_PATH AND EXISTS "${OPENAM_AJ2_EMBED_ROM_PATH}")
        juce_add_binary_data(Aj2EmbeddedRomData
            HEADER_NAME "Aj2EmbeddedRomData.h"
            NAMESPACE Aj2EmbeddedRomData
            SOURCES "${OPENAM_AJ2_EMBED_ROM_PATH}"
        )
        set_target_properties(Aj2EmbeddedRomData PROPERTIES POSITION_INDEPENDENT_CODE ON)
        set(AJ2_EMBED_ROM_TARGET Aj2EmbeddedRomData)
        message(STATUS "[OpenAM-AlphaJuno2] Private embedded ROM enabled: ${OPENAM_AJ2_EMBED_ROM_PATH}")
    endif()

    set(AJ2_FORMATS VST3 Standalone)
    if(APPLE)
        list(APPEND AJ2_FORMATS AU)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        list(APPEND AJ2_FORMATS LV2)
    endif()

    juce_add_plugin(OpenAlphaJuno2
        PRODUCT_NAME "OpenAM-AlphaJuno2"
        COMPANY_NAME "Alan Marcero"
        BUNDLE_ID "com.alanmarcero.openamalphajuno2"
        LV2URI "https://github.com/alanmarcero/OpenAM-AlphaJuno2"
        PLUGIN_MANUFACTURER_CODE Amrc
        PLUGIN_CODE Aju2
        FORMATS ${AJ2_FORMATS}
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT TRUE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        COPY_PLUGIN_AFTER_BUILD FALSE
        VST3_CATEGORIES Instrument Synth
        AU_MAIN_TYPE kAudioUnitType_MusicDevice
        ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.png"
        MICROPHONE_PERMISSION_ENABLED FALSE)

    set(AJ2_PLUGIN_SOURCES
        src/PluginProcessor.cpp
        src/PluginEditor.cpp
        src/ui/Aj2Look.cpp
        src/ui/Aj2Bloom.cpp
        src/ui/Aj2LcdDisplay.cpp
        src/ui/Aj2AlphaDial.cpp
        src/ui/BenderPaddle.cpp
        src/ui/KeyboardView.cpp
        src/ui/Pg300Panel.cpp
    )

    target_sources(OpenAlphaJuno2 PRIVATE ${AJ2_PLUGIN_SOURCES})
    target_include_directories(OpenAlphaJuno2 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_compile_definitions(OpenAlphaJuno2 PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_REPORT_APP_USAGE=0
        $<$<BOOL:${OPENAM_AJ2_TRADEMARK_FREE}>:OPENAM_AJ2_TRADEMARK_FREE=1>
        $<$<BOOL:${AJ2_EMBED_ROM_TARGET}>:OPENAM_AJ2_HAS_EMBEDDED_ROM=1>)
    if(MSVC)
        target_compile_options(OpenAlphaJuno2 PRIVATE /O2 /fp:precise)
        if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            target_compile_options(OpenAlphaJuno2 PRIVATE /clang:-O3)
        endif()
    endif()
    if(NOT MSVC)
        target_compile_options(OpenAlphaJuno2 PRIVATE
            -iquote "${CMAKE_CURRENT_SOURCE_DIR}"
            -ffp-contract=off -Wall -Wextra -Wshadow -Wunreachable-code)
    endif()
    target_link_libraries(OpenAlphaJuno2
        PRIVATE
            alphajuno2_core
            Aj2FontData
            Aj2PresetData
            ${AJ2_EMBED_ROM_TARGET}
            juce::juce_audio_utils
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Linux>:atomic>
        PUBLIC
            juce::juce_recommended_config_flags)

    openam_configure_audio_drivers(OpenAlphaJuno2)
    openam_attach_low_latency_standalone(OpenAlphaJuno2 "${CMAKE_CURRENT_SOURCE_DIR}/src/suite/LowLatencyStandaloneApp.cpp")
    openam_add_clap_target(OpenAlphaJuno2 "com.alanmarcero.openamalphajuno2" instrument synthesizer polyphonic stereo)
    openam_sign_macos_bundles(OpenAlphaJuno2)

    option(OPENAM_AJ2_SNAPSHOT "Build OpenAlphaJuno2Shot headless screenshot and UI verification tool" ON)
    if(OPENAM_AJ2_SNAPSHOT)
        juce_add_console_app(OpenAlphaJuno2Shot PRODUCT_NAME "OpenAlphaJuno2Shot")
        target_sources(OpenAlphaJuno2Shot PRIVATE tools/snapshot.cpp ${AJ2_PLUGIN_SOURCES})
        target_include_directories(OpenAlphaJuno2Shot PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_compile_definitions(OpenAlphaJuno2Shot PRIVATE
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0
            JUCE_REPORT_APP_USAGE=0
            JUCE_STANDALONE_APPLICATION=1
            JucePlugin_Build_Standalone=0
            JucePlugin_VersionString="${PLUGIN_VERSION}"
            JUCE_MODAL_LOOPS_PERMITTED=1
            $<$<BOOL:${OPENAM_AJ2_TRADEMARK_FREE}>:OPENAM_AJ2_TRADEMARK_FREE=1>
            $<$<BOOL:${AJ2_EMBED_ROM_TARGET}>:OPENAM_AJ2_HAS_EMBEDDED_ROM=1>)
        if(NOT MSVC)
            target_compile_options(OpenAlphaJuno2Shot PRIVATE
                -iquote "${CMAKE_CURRENT_SOURCE_DIR}"
                -ffp-contract=off -Wall -Wextra -Wshadow -Wunreachable-code)
        endif()
        target_link_libraries(OpenAlphaJuno2Shot PRIVATE
            alphajuno2_core
            Aj2FontData
            Aj2PresetData
            ${AJ2_EMBED_ROM_TARGET}
            juce::juce_audio_utils
            juce::juce_gui_extra
            $<$<PLATFORM_ID:Linux>:atomic>
            juce::juce_recommended_config_flags)
        add_test(NAME aj2_ui_suite_checks COMMAND OpenAlphaJuno2Shot --demo --norom --test-ui)
    endif()
endif()
