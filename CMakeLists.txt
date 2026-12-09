cmake_minimum_required(VERSION 3.22)

project(RiSync VERSION 1.2.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if (JUCE_DIR_LOCAL)
    add_subdirectory("${JUCE_DIR_LOCAL}" juce)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.8
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

juce_add_plugin(RiSync
    COMPANY_NAME "HeavenChord Team"
    PRODUCT_NAME "Aetheris"
    BUNDLE_ID "com.heavencode.risync"
    PLUGIN_MANUFACTURER_CODE Hcsl
    PLUGIN_CODE Rsyn
    FORMATS VST3 Standalone
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    VST3_CATEGORIES Fx Reverb)

juce_add_binary_data(RiSyncAssets
    NAMESPACE RiSyncAssets
    HEADER_NAME RiSyncAssets.h
    SOURCES
        Source/init.dll
        Source/load.dll
        Source/emb.png)

juce_generate_juce_header(RiSync)

target_sources(RiSync PRIVATE
    Source/Plugin.cpp
    Source/RiserEngine.h
    Source/RiSyncProcessor.h
    Source/RiSyncProcessor.cpp
    Source/RiSyncEditor.h
    Source/RiSyncEditor.cpp)

target_include_directories(RiSync PRIVATE Source)
target_compile_definitions(RiSync PUBLIC
    AETHERIS_ACTIVATION_VERSION=\"${PROJECT_VERSION}\"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(RiSync PRIVATE
    RiSyncAssets
    juce::juce_audio_utils
    juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags
           juce::juce_recommended_warning_flags)

if (WIN32)
    target_compile_definitions(RiSync PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(RiSync PRIVATE bcrypt crypt32 advapi32)
elseif (APPLE)
    target_link_libraries(RiSync PRIVATE
        "-framework Security"
        "-framework IOKit"
        "-framework CoreFoundation")
endif()

enable_testing()
add_executable(RiSyncEngineTests Tests/RiserEngineTests.cpp)
target_compile_definitions(RiSyncEngineTests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(RiSyncEngineTests PRIVATE
    juce::juce_audio_utils
    juce::juce_audio_formats
    juce::juce_dsp
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
add_test(NAME RiSyncEngineTests COMMAND RiSyncEngineTests)

add_executable(RiSyncActivationTests Tests/ActivationTests.cpp)
target_include_directories(RiSyncActivationTests PRIVATE Source)
target_compile_definitions(RiSyncActivationTests PRIVATE
    AETHERIS_ACTIVATION_VERSION=\"${PROJECT_VERSION}\")
if (WIN32)
    target_link_libraries(RiSyncActivationTests PRIVATE bcrypt crypt32 advapi32)
elseif (APPLE)
    target_link_libraries(RiSyncActivationTests PRIVATE
        "-framework Security"
        "-framework IOKit"
        "-framework CoreFoundation")
endif()
add_test(NAME RiSyncActivationTests COMMAND RiSyncActivationTests)
