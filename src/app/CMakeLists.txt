# Panel images are produced by assets/blender/build_panel.py and committed, so building
# the application does not need Blender.
set(RK1200_PANEL_DIR ${PROJECT_SOURCE_DIR}/assets/panel)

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
        ${RK1200_PANEL_DIR}/render/knob_metronomeVolume.png)

juce_add_gui_app(RK1200
    PRODUCT_NAME "RK-1200"
    COMPANY_NAME "voyagersquare"
    BUNDLE_ID "com.voyagersquare.rk1200"
    VERSION ${PROJECT_VERSION}
    DOCUMENT_EXTENSIONS rk12)

target_sources(RK1200 PRIVATE
    Main.cpp
    AudioHost.h      AudioHost.cpp
    Controller.h     Controller.cpp
    Project.h        Project.cpp
    ui/PanelLayout.h     ui/PanelLayout.cpp
    ui/LcdFont.h
    ui/RkLookAndFeel.h
    ui/PanelComponent.h  ui/PanelComponent.cpp
    ui/StepEditor.h      ui/StepEditor.cpp)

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
