cmake_minimum_required(VERSION 3.25)

project(SessionDAW VERSION 0.1.0 LANGUAGES CXX)

add_executable(session_daw src/main.cpp)
set_target_properties(session_daw PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS OFF
)
target_compile_definitions(session_daw PRIVATE
    SESSION_DAW_VERSION="${PROJECT_VERSION}"
)

include(CTest)
if(BUILD_TESTING)
    add_test(NAME session_daw.smoke COMMAND session_daw)
endif()

option(SESSION_DAW_BUILD_VST3_PROTOTYPE "Build the Milestone 0 VST3 host and fixtures" OFF)
if(SESSION_DAW_BUILD_VST3_PROTOTYPE)
    add_subdirectory(prototypes/vst3)
endif()
