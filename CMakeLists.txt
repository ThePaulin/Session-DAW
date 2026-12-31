cmake_minimum_required(VERSION 3.25)

project(SessionDAW VERSION 0.2.0 LANGUAGES C CXX)

include(FetchContent)
FetchContent_Declare(juce
    URL https://codeload.github.com/juce-framework/JUCE/tar.gz/refs/tags/8.0.12
    URL_HASH SHA256=dec1a8baee5aaec4502b717a421b850e257ab7e9c2efd03766185ec1957cf102
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(juce)

add_library(session_model STATIC src/Session.cpp)
target_include_directories(session_model PUBLIC src)
target_compile_features(session_model PUBLIC cxx_std_20)

juce_add_gui_app(session_daw
    PRODUCT_NAME "Session DAW"
    COMPANY_NAME "Session DAW"
    BUNDLE_ID org.sessiondaw.desktop
)
target_sources(session_daw PRIVATE src/main.cpp src/Project.cpp src/Workspace.cpp src/Timeline.cpp)
target_compile_definitions(session_daw PRIVATE
    SESSION_DAW_VERSION="${PROJECT_VERSION}"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_WASAPI=1
    JUCE_DIRECTSOUND=0
    JUCE_ASIO=0
)
target_link_libraries(session_daw PRIVATE session_model juce::juce_gui_basics juce::juce_audio_devices)

if(MSVC)
    target_compile_options(session_model PRIVATE /utf-8)
    target_compile_options(session_daw PRIVATE /utf-8)
endif()

include(CTest)
if(BUILD_TESTING)
    target_sources(session_daw PRIVATE src/MilestoneTests.cpp)
    target_compile_definitions(session_daw PRIVATE SESSION_DAW_TESTS=1)
    add_test(NAME session_daw.milestone_1 COMMAND session_daw --verify-milestone-1)
    set_tests_properties(session_daw.milestone_1 PROPERTIES TIMEOUT 45)
endif()

option(SESSION_DAW_BUILD_VST3_PROTOTYPE "Build the Milestone 0 VST3 host and fixtures" OFF)
if(SESSION_DAW_BUILD_VST3_PROTOTYPE)
    add_subdirectory(prototypes/vst3)
endif()
