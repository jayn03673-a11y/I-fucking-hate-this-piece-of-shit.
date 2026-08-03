cmake_minimum_required(VERSION 3.22)

project(DOME VERSION 1.0.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# --- Fetch JUCE -------------------------------------------------------
# Pulls JUCE straight from GitHub at configure time, so nothing needs to
# be installed by hand. If you already have a local JUCE checkout, you
# can swap this block for: add_subdirectory(path/to/JUCE JUCE)
include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.4
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(JUCE)

# --- Embed the background artwork as BinaryData -----------------------
# Generates BinaryData::dome_background_jpg / dome_background_jpgSize,
# matching what PluginEditor.cpp expects.
juce_add_binary_data(DomeAssets
    SOURCES
        Resources/dome_background.jpg
)

# --- The plugin itself --------------------------------------------------
juce_add_plugin(DOME
    COMPANY_NAME                "YourCompanyName"          # <- change me
    PLUGIN_MANUFACTURER_CODE    Dome                        # <- 4 chars, change me
    PLUGIN_CODE                 Dm01                        # <- 4 chars, must be unique per plugin
    FORMATS                     VST3 Standalone
    PRODUCT_NAME                "DOME"
    COMPANY_WEBSITE              ""
    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT             FALSE
    NEEDS_MIDI_OUTPUT            FALSE
    IS_MIDI_EFFECT               FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS  FALSE
    VST3_CATEGORIES              Fx Distortion
    COPY_PLUGIN_AFTER_BUILD      TRUE   # drops the built VST3 into your system's VST3 folder automatically
)

target_sources(DOME
    PRIVATE
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/DomeDSP.cpp
)

target_compile_definitions(DOME
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(DOME
    PRIVATE
        DomeAssets
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)
