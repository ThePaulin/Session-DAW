set(SESSION_DAW_FFMPEG_STAGE "" CACHE PATH "Output directory from packaging/build-ffmpeg.sh")
if(NOT IS_DIRECTORY "${SESSION_DAW_FFMPEG_STAGE}")
    message(FATAL_ERROR "Set SESSION_DAW_FFMPEG_STAGE to the output of packaging/build-ffmpeg.sh.")
endif()

if(APPLE)
    set(runtime_name ffmpeg)
    set(bundle "$<TARGET_BUNDLE_DIR_NAME:session_daw>")
    set(runtime_destination "${bundle}/Contents/Helpers")
    set(notice_destination "${bundle}/Contents/Resources/ThirdParty")
    set(CPACK_GENERATOR DragNDrop)
    set(CPACK_DMG_VOLUME_NAME "Session DAW")
elseif(WIN32)
    set(runtime_name ffmpeg.exe)
    set(runtime_destination Tools)
    set(notice_destination ThirdParty)
    set(CPACK_GENERATOR WIX)
    set(CPACK_WIX_UPGRADE_GUID "D29A3AD7-0091-46BD-AFA6-B2B05D43E8DC")
    set(CPACK_PACKAGE_EXECUTABLES "Session DAW" "Session DAW")
else()
    message(FATAL_ERROR "Desktop installers are supported on macOS and Windows.")
endif()

file(STRINGS "${PROJECT_SOURCE_DIR}/packaging/ffmpeg-release.txt" ffmpeg_pin LIMIT_COUNT 1)
string(REPLACE " " ";" ffmpeg_pin "${ffmpeg_pin}")
list(GET ffmpeg_pin 0 ffmpeg_version)
list(GET ffmpeg_pin 1 ffmpeg_hash)
set(ffmpeg_archive "${SESSION_DAW_FFMPEG_STAGE}/ffmpeg-${ffmpeg_version}.tar.xz")
set(ffmpeg_runtime "${SESSION_DAW_FFMPEG_STAGE}/${runtime_name}")
set(ffmpeg_notices FFmpeg-build.txt COPYING.LGPLv2.1 LICENSE.md build-ffmpeg.sh ffmpeg-release.txt)
list(TRANSFORM ffmpeg_notices PREPEND "${SESSION_DAW_FFMPEG_STAGE}/")

foreach(path IN ITEMS "${ffmpeg_archive}" "${ffmpeg_runtime}" ${ffmpeg_notices})
    if(NOT EXISTS "${path}" OR IS_DIRECTORY "${path}")
        message(FATAL_ERROR "The FFmpeg staging directory is missing ${path}. Run packaging/build-ffmpeg.sh.")
    endif()
endforeach()
file(SHA256 "${ffmpeg_archive}" archive_hash)
if(NOT archive_hash STREQUAL ffmpeg_hash)
    message(FATAL_ERROR "The FFmpeg source archive does not match the project pin.")
endif()
execute_process(COMMAND "${ffmpeg_runtime}" -version OUTPUT_VARIABLE runtime_version
    ERROR_VARIABLE runtime_error RESULT_VARIABLE runtime_result TIMEOUT 10)
execute_process(COMMAND "${ffmpeg_runtime}" -L OUTPUT_VARIABLE runtime_license
    ERROR_VARIABLE license_error RESULT_VARIABLE license_result TIMEOUT 10)
string(FIND "${runtime_version}" "ffmpeg version ${ffmpeg_version}-session-daw " version_offset)
if(NOT runtime_result STREQUAL "0" OR NOT license_result STREQUAL "0"
        OR NOT version_offset EQUAL 0
        OR NOT runtime_license MATCHES "Lesser General Public License"
        OR runtime_version MATCHES "--enable-(gpl|version3|nonfree|libx264)")
    message(FATAL_ERROR "The staged FFmpeg executable must be the pinned LGPL build. ${runtime_error}${license_error}")
endif()

install(TARGETS session_daw BUNDLE DESTINATION . RUNTIME DESTINATION .)
install(PROGRAMS "${ffmpeg_runtime}" DESTINATION "${runtime_destination}")
install(FILES "${ffmpeg_archive}" ${ffmpeg_notices} DESTINATION "${notice_destination}/FFmpeg")
install(FILES "${juce_SOURCE_DIR}/LICENSE.md" DESTINATION "${notice_destination}" RENAME JUCE-LICENSE.md)
install(FILES "${juce_SOURCE_DIR}/modules/juce_audio_processors_headless/format_types/VST3_SDK/LICENSE.txt"
    DESTINATION "${notice_destination}" RENAME VST3-SDK-LICENSE.txt)
install(FILES "${PROJECT_SOURCE_DIR}/assets/score/OFL.txt"
    DESTINATION "${notice_destination}" RENAME Bravura-OFL.txt)
if(APPLE)
    install(CODE [[
        set(app "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/$<TARGET_BUNDLE_DIR_NAME:session_daw>")
        execute_process(COMMAND /usr/bin/codesign --force --sign - "${app}/Contents/Helpers/ffmpeg"
            COMMAND_ERROR_IS_FATAL ANY)
        execute_process(COMMAND /usr/bin/codesign --force --sign - "${app}"
            COMMAND_ERROR_IS_FATAL ANY)
    ]])
endif()

set(CPACK_PACKAGE_NAME "Session DAW")
set(CPACK_PACKAGE_VENDOR "Session DAW")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "Session DAW")
set(CPACK_PACKAGE_FILE_NAME "Session-DAW-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
include(CPack)
