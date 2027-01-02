cmake_minimum_required(VERSION 3.25)

project(SessionDAW VERSION 0.5.0 LANGUAGES C CXX)

include(FetchContent)
FetchContent_Declare(juce
    URL https://codeload.github.com/juce-framework/JUCE/tar.gz/refs/tags/8.0.12
    URL_HASH SHA256=dec1a8baee5aaec4502b717a421b850e257ab7e9c2efd03766185ec1957cf102
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(juce)

add_library(session_model STATIC src/Session.cpp src/PictureTime.cpp src/Sync.cpp src/MidiRouting.cpp)
target_include_directories(session_model PUBLIC src)
target_compile_features(session_model PUBLIC cxx_std_20)

juce_add_gui_app(session_daw
    PRODUCT_NAME "Session DAW"
    COMPANY_NAME "Session DAW"
    BUNDLE_ID org.sessiondaw.desktop
)
juce_add_binary_data(session_score_font SOURCES assets/score/Bravura.otf assets/score/OFL.txt)
target_sources(session_daw PRIVATE src/main.cpp src/Project.cpp src/Workspace.cpp src/Timeline.cpp
    src/NoteEditor.cpp src/Playback.cpp src/Instruments.cpp src/SlotEditor.cpp
    src/PictureMedia.cpp src/SyncEditor.cpp src/WorkspacePicture.cpp src/WorkspaceViews.cpp
    src/MidiInput.cpp src/WorkspaceMidi.cpp src/ScoreEngraving.cpp src/ScoreView.cpp
    src/ScorePrint.cpp src/WorkspaceScore.cpp src/MixAudio.cpp src/WorkspaceMix.cpp)
target_compile_definitions(session_daw PRIVATE
    SESSION_DAW_VERSION="${PROJECT_VERSION}"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=1
    JUCE_WASAPI=1
    JUCE_DIRECTSOUND=0
    JUCE_ASIO=0
)
target_link_libraries(session_daw PRIVATE session_model session_score_font juce::juce_audio_devices
    juce::juce_audio_processors juce::juce_audio_formats)

if(APPLE)
    enable_language(OBJCXX)
    set_target_properties(session_daw PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)
    target_sources(session_daw PRIVATE src/PictureMac.mm)
    target_sources(session_daw PRIVATE src/ScorePrintMac.mm)
    set_source_files_properties(src/PictureMac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    find_library(session_daw_avfoundation AVFoundation REQUIRED)
    find_library(session_daw_coremedia CoreMedia REQUIRED)
    find_library(session_daw_pdfkit PDFKit REQUIRED)
    set_source_files_properties(src/ScorePrintMac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(session_daw PRIVATE ${session_daw_avfoundation} ${session_daw_coremedia} ${session_daw_pdfkit})
endif()

if(WIN32)
    target_sources(session_daw PRIVATE src/ScorePrintWindows.cpp)
    target_link_libraries(session_daw PRIVATE comdlg32 gdi32)
endif()

if(MSVC)
    target_compile_options(session_model PRIVATE /utf-8)
    target_compile_options(session_daw PRIVATE /utf-8)
endif()

include(CTest)
if(BUILD_TESTING)
    target_sources(session_daw PRIVATE src/MilestoneTests.cpp src/Milestone2Tests.cpp
        src/Milestone3Tests.cpp src/Milestone4Tests.cpp src/Milestone5Tests.cpp src/ScoreProofTests.cpp
        src/ScoringCueProof.cpp src/Milestone6Tests.cpp)
    target_compile_definitions(session_daw PRIVATE SESSION_DAW_TESTS=1 JUCE_MODAL_LOOPS_PERMITTED=1)
    if(WIN32)
        target_link_libraries(session_daw PRIVATE psapi)
    endif()
    add_test(NAME session_daw.milestone_1 COMMAND session_daw --verify-milestone-1)
    set_tests_properties(session_daw.milestone_1 PROPERTIES TIMEOUT 45)
    add_test(NAME session_daw.milestone_3_model COMMAND session_daw --verify-milestone-3)
    set_tests_properties(session_daw.milestone_3_model PROPERTIES TIMEOUT 45)
    add_test(NAME session_daw.milestone_5 COMMAND session_daw --verify-milestone-5)
    set_tests_properties(session_daw.milestone_5 PROPERTIES TIMEOUT 60)
endif()

option(SESSION_DAW_BUILD_VST3_PROTOTYPE "Build the Milestone 0 VST3 host and fixtures" OFF)
option(SESSION_DAW_PACKAGE_DESKTOP "Build a Session DAW installer with the picture runtime" OFF)
if(SESSION_DAW_PACKAGE_DESKTOP AND SESSION_DAW_BUILD_VST3_PROTOTYPE)
    message(FATAL_ERROR "Configure the desktop and feasibility installers in separate build directories.")
endif()
if(BUILD_TESTING OR SESSION_DAW_BUILD_VST3_PROTOTYPE)
    add_subdirectory(prototypes/vst3)
endif()

if(SESSION_DAW_PACKAGE_DESKTOP)
    include(cmake/PackageDesktop.cmake)
endif()
