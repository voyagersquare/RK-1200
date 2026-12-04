# Panel images are produced by assets/blender/build_panel.py and committed, so building
# the application does not need Blender.
set(RK1200_PANEL_DIR ${PROJECT_SOURCE_DIR}/assets/panel)
set(RK1200_MIXER_DIR ${PROJECT_SOURCE_DIR}/assets/mixer)

juce_add_binary_data(RK1200Assets
    HEADER_NAME RK1200Assets.h
    NAMESPACE RK1200Assets
    SOURCES
        ${RK1200_PANEL_DIR}/layout.json
        ${RK1200_PANEL_DIR}/render/manifest.json
        ${RK1200_PANEL_DIR}/render/panel_base.jpg
        ${RK1200_PANEL_DIR}/render/panel_pressed.jpg
        ${RK1200_PANEL_DIR}/render/panel_leds.jpg
        ${RK1200_PANEL_DIR}/render/fader_cap.png
        ${RK1200_PANEL_DIR}/render/knob_gain.png
        ${RK1200_PANEL_DIR}/render/knob_mixVolume.png
        ${RK1200_PANEL_DIR}/render/knob_metronomeVolume.png
        ${RK1200_MIXER_DIR}/mixer_layout.json
        ${RK1200_MIXER_DIR}/render/mixer_console.jpg
        ${RK1200_MIXER_DIR}/render/mixer_fader_cap.png
        ${RK1200_MIXER_DIR}/render/mixer_button_grey_up.png
        ${RK1200_MIXER_DIR}/render/mixer_button_grey_down.png
        ${RK1200_MIXER_DIR}/render/mixer_button_red_up.png
        ${RK1200_MIXER_DIR}/render/mixer_button_red_down.png
        ${RK1200_MIXER_DIR}/render/mixer_knob_grey.png
        ${RK1200_MIXER_DIR}/render/mixer_knob_white.png
        ${RK1200_MIXER_DIR}/render/mixer_knob_red.png
        ${RK1200_MIXER_DIR}/render/mixer_knob_green.png
        ${RK1200_MIXER_DIR}/render/mixer_knob_blue.png
        ${RK1200_MIXER_DIR}/render/mixer_knob_brown.png
        ${RK1200_MIXER_DIR}/render/mixer_knob_black.png)

juce_add_gui_app(RK1200
    PRODUCT_NAME "RK-1200"
    COMPANY_NAME "voyagersquare"
    BUNDLE_ID "com.voyagersquare.rk1200"
    VERSION ${PROJECT_VERSION}
    ICON_BIG "${PROJECT_SOURCE_DIR}/assets/icon/icon.png"
    DOCUMENT_EXTENSIONS rk12)

target_sources(RK1200 PRIVATE
    Main.cpp
    AppFolders.h     AppFolders.cpp
    AudioHost.h      AudioHost.cpp
    LoopbackCapture.h LoopbackCapture.cpp
    Mp3Encoder.h     Mp3Encoder.cpp
    AudioExport.h    AudioExport.cpp
    Controller.h     Controller.cpp
    Project.h        Project.cpp
    ui/PanelLayout.h     ui/PanelLayout.cpp
    ui/LcdFont.h
    ui/RkLookAndFeel.h
    ui/PanelComponent.h  ui/PanelComponent.cpp
    ui/StepEditor.h      ui/StepEditor.cpp
    ui/MixerComponent.h  ui/MixerComponent.cpp
    ui/SampleBrowser.h   ui/SampleBrowser.cpp)

target_compile_definitions(RK1200 PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:RK1200,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:RK1200,JUCE_VERSION>"
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(RK1200
    PRIVATE
        rk1200_core
        RK1200Assets
        juce::juce_audio_utils
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

target_include_directories(RK1200 PRIVATE ${PROJECT_SOURCE_DIR}/src)

# ---------------------------------------------------------------------------
# ASIO (Windows). Steinberg's ASIO SDK is available under GPLv3 (since 2025), which is
# compatible with this project's AGPLv3. It is downloaded at configure time unless a local
# copy is given; if neither works the app is built without ASIO.
# ---------------------------------------------------------------------------
option(RK1200_ASIO "Enable ASIO driver support on Windows" ON)
set(RK1200_ASIO_SDK_DIR "" CACHE PATH "Path to an extracted Steinberg ASIO SDK (optional)")
set(RK1200_ASIO_SDK_URL "https://download.steinberg.net/sdk_downloads/ASIO-SDK_2.3.4_2025-10-15.zip"
    CACHE STRING "Where to download the ASIO SDK from")

if(WIN32 AND RK1200_ASIO)
    set(_asio_dir "${RK1200_ASIO_SDK_DIR}")
    if(NOT _asio_dir)
        set(_asio_dir "${CMAKE_BINARY_DIR}/asiosdk")
        if(NOT EXISTS "${_asio_dir}")
            set(_asio_zip "${CMAKE_BINARY_DIR}/asiosdk.zip")
            file(DOWNLOAD "${RK1200_ASIO_SDK_URL}" "${_asio_zip}" STATUS _asio_status TLS_VERIFY ON)
            list(GET _asio_status 0 _asio_code)
            if(_asio_code EQUAL 0)
                file(ARCHIVE_EXTRACT INPUT "${_asio_zip}" DESTINATION "${_asio_dir}")
            else()
                message(WARNING "ASIO SDK download failed (${_asio_status}); building without ASIO")
            endif()
        endif()
    endif()

    file(GLOB_RECURSE _asio_headers "${_asio_dir}/iasiodrv.h")
    if(_asio_headers)
        list(GET _asio_headers 0 _asio_header)
        get_filename_component(_asio_common "${_asio_header}" DIRECTORY)
        target_include_directories(RK1200 PRIVATE "${_asio_common}")
        target_compile_definitions(RK1200 PRIVATE JUCE_ASIO=1 RK1200_HAS_ASIO=1)
        message(STATUS "ASIO support enabled (${_asio_common})")
    else()
        message(WARNING "iasiodrv.h not found in ${_asio_dir}; building without ASIO")
    endif()
endif()

# ---------------------------------------------------------------------------
# MP3 export with shine (LGPL-2, compatible with this project's AGPLv3).
# ---------------------------------------------------------------------------
option(RK1200_MP3 "Build the MP3 exporter (shine encoder)" ON)
set(RK1200_SHINE_DIR "" CACHE PATH "Optional path to a local shine checkout (tag 3.1.1)")

if(RK1200_MP3)
    set(_shine_dir "${RK1200_SHINE_DIR}")
    if(NOT _shine_dir)
        include(FetchContent)
        FetchContent_Declare(shine
            GIT_REPOSITORY https://github.com/savonet/shine.git
            GIT_TAG        3.1.1
            GIT_SHALLOW    ON)
        FetchContent_MakeAvailable(shine) # shine has no CMakeLists: this only downloads it
        set(_shine_dir "${shine_SOURCE_DIR}")
    endif()

    file(GLOB _shine_sources "${_shine_dir}/src/lib/*.c")
    if(_shine_sources)
        add_library(rk_shine STATIC ${_shine_sources})
        target_include_directories(rk_shine PUBLIC "${_shine_dir}/src/lib")
        set_target_properties(rk_shine PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
        if(MSVC)
            # shine marks a few variables with a GCC attribute that MSVC does not know. MSVC
            # cannot define function-like macros with /D, so force-include a tiny header.
            set(_shine_compat "${CMAKE_CURRENT_BINARY_DIR}/shine_msvc_compat.h")
            file(WRITE "${_shine_compat}" "#pragma once\n#define __attribute__(x)\n")
            target_compile_definitions(rk_shine PRIVATE _CRT_SECURE_NO_WARNINGS)
            target_compile_options(rk_shine PRIVATE /W0 "/FI${_shine_compat}")
        else()
            target_compile_options(rk_shine PRIVATE -w)
        endif()
        target_link_libraries(RK1200 PRIVATE rk_shine)
        target_compile_definitions(RK1200 PRIVATE RK1200_HAS_MP3=1)
        message(STATUS "MP3 export enabled (shine)")
    else()
        message(WARNING "shine sources not found; building without MP3 export")
    endif()
endif()
