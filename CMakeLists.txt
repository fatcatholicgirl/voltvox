cmake_minimum_required(VERSION 3.22)

project(VoltVox VERSION 0.1.0 LANGUAGES C CXX OBJC OBJCXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
set(CMAKE_OSX_ARCHITECTURES "x86_64" CACHE STRING "Build architecture")

add_subdirectory(third_party/juce)

juce_add_gui_app(VoltVox
    PRODUCT_NAME "VoltVox"
    COMPANY_NAME "VoltVox Audio"
    BUNDLE_ID "com.voltvox.app"
    ICON_BIG "Source/AppIcon.png"
    VERSION "0.1.0"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "VoltVox needs microphone access to record vocals."
    HARDENED_RUNTIME_ENABLED FALSE
    DOCUMENT_EXTENSIONS "fst"
)

juce_generate_juce_header(VoltVox)

target_sources(VoltVox PRIVATE
    Source/Main.cpp
    Source/SelfTest.cpp
    Source/Shots.cpp
    Source/EngineTests.cpp
    Source/Dsp/VocalChain.cpp
    Source/Dsp/StutterEngine.cpp
    Source/Dsp/Slicer.cpp
    Source/Engine/AudioEngine.cpp
    Source/Plugins/PluginHost.cpp
    Source/Plugins/PluginPreset.cpp
    Source/Presets/FstPreset.cpp
    Source/Presets/FstTranslator.cpp
    Source/UI/UIParts.cpp
    Source/UI/MainComponent.cpp
)

target_include_directories(VoltVox PRIVATE
    Source
)

target_compile_definitions(VoltVox PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_VST=0
    JUCE_PLUGINHOST_AU=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0
    JUCE_STRICT_REFCOUNTEDPOINTER=1
)

target_link_libraries(VoltVox PRIVATE
    juce::juce_audio_utils
    juce::juce_audio_devices
    juce::juce_audio_processors
    juce::juce_audio_formats
    juce::juce_gui_extra
    juce::juce_gui_basics
    juce::juce_core
    juce::juce_events
    juce::juce_graphics
    juce::juce_data_structures
    juce::juce_recommended_warning_flags
)

# ---- headless DSP / preset test targets -------------------------------------------------------
enable_testing()

function(voltvox_test name)
    add_executable(${name} EXCLUDE_FROM_ALL ${ARGN})
    target_include_directories(${name} PRIVATE Source)
    target_compile_options(${name} PRIVATE -std=c++17 -O2)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

voltvox_test(test_vocalchain    tests/test_vocalchain.cpp Source/Dsp/VocalChain.cpp)
voltvox_test(test_chop          tests/test_chop.cpp       Source/Dsp/StutterEngine.cpp Source/Dsp/Slicer.cpp)
voltvox_test(test_pluginpreset  tests/test_pluginpreset.cpp Source/Plugins/PluginPreset.cpp)

add_executable(test_fst EXCLUDE_FROM_ALL tests/test_fst.cpp Source/Presets/FstPreset.cpp)
target_include_directories(test_fst PRIVATE Source)
target_compile_options(test_fst PRIVATE -std=c++17 -O2)
add_test(NAME test_fst COMMAND test_fst ${CMAKE_SOURCE_DIR}/tests/fixtures)

# Engine regression tests run inside the app binary (need JUCE + a fake Core Audio device)
add_test(NAME test_engine COMMAND $<TARGET_FILE:VoltVox> --enginetest)
