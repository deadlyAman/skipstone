cmake_minimum_required(VERSION 3.24)
if(APPLE)   # one download for Apple Silicon and Intel; has to be set before project()
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
endif()
project(Skipstone VERSION 1.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../MetaTune/third_party/JUCE" CACHE PATH "JUCE checkout")
add_subdirectory("${JUCE_DIR}" JUCE EXCLUDE_FROM_ALL)

juce_add_plugin(Skipstone
    COMPANY_NAME "deadlyAman"
    PLUGIN_MANUFACTURER_CODE Dlam
    PLUGIN_CODE Skps
    FORMATS VST3 AU
    PRODUCT_NAME "Skipstone"
    VST3_CATEGORIES Fx Delay
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

file(GLOB SKIP_ASSETS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/*.jpg")
juce_add_binary_data(SkipstoneAssets SOURCES ${SKIP_ASSETS})
set_target_properties(SkipstoneAssets PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

target_sources(Skipstone PRIVATE src/PluginProcessor.cpp src/PluginEditor.cpp)
target_compile_definitions(Skipstone PUBLIC
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(Skipstone
    PRIVATE SkipstoneAssets juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)

# offline checks: echo timing/levels, state, and editor snapshots
juce_add_console_app(SkipstoneTest)
target_sources(SkipstoneTest PRIVATE tests/test.cpp)
target_include_directories(SkipstoneTest PRIVATE src)
target_link_libraries(SkipstoneTest PRIVATE Skipstone SkipstoneAssets juce::juce_audio_utils)

juce_add_console_app(HostCheck)
target_sources(HostCheck PRIVATE tests/hostcheck.cpp)
target_compile_definitions(HostCheck PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
target_link_libraries(HostCheck PRIVATE juce::juce_audio_processors juce::juce_recommended_config_flags)
