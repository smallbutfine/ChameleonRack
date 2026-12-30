cmake_minimum_required(VERSION 3.22)
project(ChameleonConsoleRack VERSION 1.0.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

# Split-URI trick: the parts are joined so the full URLs survive intact
set(JUCE_REPO_URL "https://github.com/" "juce-framework/JUCE.git")
string(JOIN "" JUCE_REPO_FULL ${JUCE_REPO_URL})
set(CLAP_REPO_URL "https://github.com/" "free-audio/clap.git")
string(JOIN "" CLAP_REPO_FULL ${CLAP_REPO_URL})

FetchContent_Declare(
    JUCE
    GIT_REPOSITORY ${JUCE_REPO_FULL}
    GIT_TAG 8.0.4
)
FetchContent_Declare(
    clap
    GIT_REPOSITORY ${CLAP_REPO_FULL}
    GIT_TAG 1.2.2
)
FetchContent_MakeAvailable(JUCE clap)

# On macOS ClapStripHost.cpp must be compiled as Objective-C++
if(APPLE)
    set_source_files_properties(ClapStripHost.cpp PROPERTIES COMPILE_FLAGS "-x objective-c++")
endif()

juce_add_plugin(ChameleonConsoleRack
    COMPANY_NAME "smallbutfine"
    PLUGIN_MANUFACTURER_CODE SmBf
    PLUGIN_CODE ChRk
    FORMATS VST3 Standalone
    PRODUCT_NAME "Chameleon Console Rack"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES "Fx" "Tools"
)

target_include_directories(ChameleonConsoleRack PRIVATE
    ${clap_SOURCE_DIR}/include
)

target_sources(ChameleonConsoleRack PRIVATE
    ClapStripHost.cpp
    PluginProcessor.cpp
)

target_compile_definitions(ChameleonConsoleRack PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
)

target_link_libraries(ChameleonConsoleRack
PRIVATE
    juce::juce_audio_utils
    juce::juce_audio_processors
    juce::juce_gui_extra
PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags
)

# Linux needs X11 for the native CLAP GUI embedding
if(UNIX AND NOT APPLE)
    find_package(X11 REQUIRED)
    target_link_libraries(ChameleonConsoleRack PRIVATE ${X11_LIBRARIES})
    target_include_directories(ChameleonConsoleRack PRIVATE ${X11_INCLUDE_DIR})
endif()
