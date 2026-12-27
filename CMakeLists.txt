cmake_minimum_required(VERSION 3.22)
project(AutoTuneGM VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4)
FetchContent_MakeAvailable(JUCE)
juce_add_plugin(AutoTuneGM
  PRODUCT_NAME "AutoTune GM"
  PLUGIN_MANUFACTURER_CODE Mnfr
  PLUGIN_CODE Atgm
  FORMATS VST3)
target_sources(AutoTuneGM PRIVATE Plugin.cpp)
target_compile_definitions(AutoTuneGM PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(AutoTuneGM PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)
