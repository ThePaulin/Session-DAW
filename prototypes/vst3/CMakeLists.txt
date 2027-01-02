include(FetchContent)
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

FetchContent_Declare(juce
    URL https://codeload.github.com/juce-framework/JUCE/tar.gz/refs/tags/8.0.12
    URL_HASH SHA256=dec1a8baee5aaec4502b717a421b850e257ab7e9c2efd03766185ec1957cf102
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(juce)

function(add_fixture target name code is_instrument)
    juce_add_plugin(${target}
        COMPANY_NAME "Session DAW"
        BUNDLE_ID "org.sessiondaw.${target}"
        PLUGIN_MANUFACTURER_CODE SsDw
        PLUGIN_CODE ${code}
        FORMATS VST3
        PRODUCT_NAME "${name}"
        IS_SYNTH ${is_instrument}
        NEEDS_MIDI_INPUT ${is_instrument}
        VST3_AUTO_MANIFEST FALSE
    )
    target_sources(${target} PRIVATE Fixture.cpp)
    target_compile_features(${target} PRIVATE cxx_std_20)
    set_target_properties(${target} PROPERTIES OBJCXX_VISIBILITY_PRESET hidden)
    target_compile_definitions(${target} PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
    )
    target_link_libraries(${target} PRIVATE juce::juce_audio_processors)
endfunction()

add_fixture(session_daw_fixture_instrument "Session Test Instrument" SdIn TRUE)
add_fixture(session_daw_fixture_effect "Session Test Gain" SdGn FALSE)
if(BUILD_TESTING)
    set(instrument_bundle "$<GENEX_EVAL:$<TARGET_PROPERTY:session_daw_fixture_instrument_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")
    add_test(NAME session_daw.milestone_2 COMMAND session_daw --verify-milestone-2 "${instrument_bundle}"
        "$<$<CONFIG:Release>:--benchmark>")
    set_tests_properties(session_daw.milestone_2 PROPERTIES TIMEOUT 60)
    add_test(NAME session_daw.milestone_4 COMMAND session_daw --verify-milestone-4 "${instrument_bundle}")
    set_tests_properties(session_daw.milestone_4 PROPERTIES TIMEOUT 60)
    set(effect_bundle "$<GENEX_EVAL:$<TARGET_PROPERTY:session_daw_fixture_effect_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")
    add_test(NAME session_daw.milestone_6 COMMAND session_daw --verify-milestone-6
        "${instrument_bundle}" "${effect_bundle}")
    set_tests_properties(session_daw.milestone_6 PROPERTIES TIMEOUT 90)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME session_daw.milestone_3_picture COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/prototypes/picture_acceptance.py" "$<TARGET_FILE:session_daw>" "${instrument_bundle}"
            --configuration "$<CONFIG>")
        set_tests_properties(session_daw.milestone_3_picture PROPERTIES TIMEOUT 150 SKIP_RETURN_CODE 77)
    endif()
endif()
if(NOT SESSION_DAW_BUILD_VST3_PROTOTYPE)
    return()
endif()

function(configure_host target)
    target_sources(${target} PRIVATE Host.cpp)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_definitions(${target} PRIVATE
        JUCE_PLUGINHOST_VST3=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
    )
    target_link_libraries(${target} PRIVATE juce::juce_audio_processors)
endfunction()

juce_add_console_app(session_daw_vst3_probe PRODUCT_NAME "Session VST3 Probe")
configure_host(session_daw_vst3_probe)
if(WIN32)
    target_link_libraries(session_daw_vst3_probe PRIVATE psapi)
endif()

set(feasibility_version 0.1.1)
juce_add_gui_app(session_daw_feasibility
    PRODUCT_NAME "Session DAW Feasibility"
    BUNDLE_ID org.sessiondaw.feasibility
    VERSION ${feasibility_version}
)
configure_host(session_daw_feasibility)
target_compile_definitions(session_daw_feasibility PRIVATE
    SESSION_DAW_FEASIBILITY_APP=1
    SESSION_DAW_FEASIBILITY_VERSION="${feasibility_version}"
)
target_link_libraries(session_daw_feasibility PRIVATE juce::juce_audio_devices)

set(instrument_bundle "$<GENEX_EVAL:$<TARGET_PROPERTY:session_daw_fixture_instrument_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")
set(effect_bundle "$<GENEX_EVAL:$<TARGET_PROPERTY:session_daw_fixture_effect_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>")

if(APPLE OR WIN32)
    if(APPLE)
        set(plugin_destination "Session DAW Feasibility.app/Contents/PlugIns")
        set(notice_destination "Session DAW Feasibility.app/Contents/Resources")
        set(CPACK_GENERATOR DragNDrop)
    else()
        set(plugin_destination PlugIns)
        set(notice_destination .)
        set(CPACK_GENERATOR WIX)
        set(CPACK_WIX_UPGRADE_GUID "AD2E1302-8FCB-4B43-A285-F70CD12A92B2")
        set(CPACK_PACKAGE_EXECUTABLES "Session DAW Feasibility" "Session DAW Feasibility")
    endif()

    install(TARGETS session_daw_feasibility BUNDLE DESTINATION . RUNTIME DESTINATION .)
    install(DIRECTORY "${instrument_bundle}" "${effect_bundle}" DESTINATION "${plugin_destination}")
    install(FILES "${juce_SOURCE_DIR}/LICENSE.md" DESTINATION "${notice_destination}" RENAME JUCE-LICENSE.md)
    install(FILES "${juce_SOURCE_DIR}/modules/juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt"
        DESTINATION "${notice_destination}" RENAME VST3-LICENSE.txt)
    if(APPLE)
        install(CODE [[
            execute_process(COMMAND /usr/bin/codesign --force --sign -
                "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/Session DAW Feasibility.app"
                COMMAND_ERROR_IS_FATAL ANY)
        ]])
    endif()

    set(CPACK_PACKAGE_NAME "Session DAW Feasibility")
    set(CPACK_PACKAGE_VENDOR "Session DAW")
    set(CPACK_PACKAGE_INSTALL_DIRECTORY "Session DAW Feasibility")
    set(CPACK_PACKAGE_VERSION "${feasibility_version}")
    set(CPACK_PACKAGE_VERSION_MAJOR 0)
    set(CPACK_PACKAGE_VERSION_MINOR 1)
    set(CPACK_PACKAGE_VERSION_PATCH 1)
    set(CPACK_PACKAGE_FILE_NAME "Session-DAW-Feasibility-${feasibility_version}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
    include(CPack)
endif()

if(BUILD_TESTING)
    add_test(NAME session_daw.vst3 COMMAND session_daw_vst3_probe
        --fixtures
        "${instrument_bundle}"
        "${effect_bundle}"
    )
    set_tests_properties(session_daw.vst3 PROPERTIES TIMEOUT 30)
    add_test(NAME session_daw.vst3_benchmark COMMAND session_daw_vst3_probe
        --benchmark "${instrument_bundle}" "${effect_bundle}"
    )
    set_tests_properties(session_daw.vst3_benchmark PROPERTIES TIMEOUT 60)
endif()
