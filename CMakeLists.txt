cmake_minimum_required(VERSION 3.21)
project(tormpv VERSION 0.3.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(WIN32)
    if(POLICY CMP0167)
        cmake_policy(SET CMP0167 NEW)
    endif()
    # MSYS2 .pc files may contain POSIX paths instead of native drive letters.
    find_package(LibtorrentRasterbar CONFIG REQUIRED)
    # Use the public client library without pulling in private codec dependencies.
    find_library(MPV_LIBRARY NAMES mpv REQUIRED)
    find_path(MPV_INCLUDE_DIR mpv/client.h REQUIRED)
    add_library(Mpv::Client UNKNOWN IMPORTED)
    set_target_properties(Mpv::Client PROPERTIES IMPORTED_LOCATION "${MPV_LIBRARY}"
                          INTERFACE_INCLUDE_DIRECTORIES "${MPV_INCLUDE_DIR}")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(Libtorrent REQUIRED IMPORTED_TARGET libtorrent-rasterbar>=2.0.10)
    add_library(LibtorrentRasterbar::torrent-rasterbar ALIAS PkgConfig::Libtorrent)
    pkg_check_modules(Mpv REQUIRED IMPORTED_TARGET mpv>=2.2)
    add_library(Mpv::Client ALIAS PkgConfig::Mpv)
else()
    message(FATAL_ERROR "tormpv supports Linux and Windows only")
endif()
find_path(BOOST_INCLUDE_DIR boost/config.hpp REQUIRED)

if(MSVC)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/W4;/utf-8>")
else()
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wpedantic>")
endif()
if(WIN32)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

add_library(tormpv_core STATIC
    src/paths.cpp src/cache.cpp src/network.cpp src/torrent.cpp src/stream.cpp
    src/bridge.cpp src/player.cpp src/playback.cpp src/status.cpp)
target_include_directories(tormpv_core PUBLIC src)
target_include_directories(tormpv_core SYSTEM PUBLIC "${BOOST_INCLUDE_DIR}")
target_link_libraries(tormpv_core PUBLIC LibtorrentRasterbar::torrent-rasterbar Mpv::Client)

if(WIN32)
    # Keep the entry point independent of the MinGW and media DLLs it loads.
    enable_language(C RC)
    add_executable(tormpv WIN32 packaging/launcher.c)
    add_library(tormpv-player SHARED src/main.cpp)
    set_target_properties(tormpv-player PROPERTIES PREFIX "")
    add_dependencies(tormpv tormpv-player)
    set(player_target tormpv-player)
    configure_file(packaging/tormpv.rc.in tormpv.rc @ONLY)
    target_sources(tormpv PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/tormpv.rc")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/tormpv.rc" PROPERTIES
        OBJECT_DEPENDS "${PROJECT_SOURCE_DIR}/icons/tormpv.ico")
    if(MINGW)
        target_link_options(tormpv PRIVATE -municode)
    endif()
else()
    add_executable(tormpv src/main.cpp)
    set(player_target tormpv)
endif()
target_link_libraries(${player_target} PRIVATE tormpv_core)
target_compile_definitions(${player_target} PRIVATE TORMPV_VERSION="${PROJECT_VERSION}")

include(cmake/Install.cmake)

include(CTest)
if(BUILD_TESTING)
    find_package(GTest CONFIG REQUIRED)
    find_program(FFMPEG ffmpeg REQUIRED)
    option(TORMPV_TEST_GUI "Exercise the native video output on a test display" OFF)
    set(FIXTURE "${CMAKE_CURRENT_BINARY_DIR}/fixture.mp4")
    set(duration 2)
    if(TORMPV_TEST_GUI)
        set(duration 8)
    endif()
    add_custom_command(OUTPUT "${FIXTURE}"
        COMMAND "${FFMPEG}" -v error -nostdin -y -f lavfi
                -i testsrc2=size=320x180:rate=24:duration=${duration} -c:v mpeg4 -q:v 4 -threads 1 "${FIXTURE}"
        VERBATIM)
    set(SEEK_CLIP "${CMAKE_CURRENT_BINARY_DIR}/seek.mp4")
    set(MKV_CLIP "${CMAKE_CURRENT_BINARY_DIR}/fixture.mkv")
    set(TS_CLIP "${CMAKE_CURRENT_BINARY_DIR}/fixture.ts")
    add_custom_command(OUTPUT "${SEEK_CLIP}"
        COMMAND "${FFMPEG}" -v error -nostdin -y -f lavfi
            -i testsrc2=size=640x360:rate=24:duration=24 -f lavfi -i anullsrc=r=44100:d=24
            -map 0:v -map 1:a -map 1:a -c:a alac -c:v mpeg4 -g 24 -q:v 4 -threads 1
            -movflags +faststart "${SEEK_CLIP}"
        VERBATIM)
    add_custom_command(OUTPUT "${MKV_CLIP}" "${TS_CLIP}"
        COMMAND "${FFMPEG}" -v error -nostdin -y -i "${FIXTURE}"
            -c copy "${MKV_CLIP}" -c:v mpeg2video -threads 1 -q:v 4 "${TS_CLIP}"
        DEPENDS "${FIXTURE}" VERBATIM)
    add_executable(tormpv_tests
        tests/cache_test.cpp tests/network_test.cpp tests/torrent_test.cpp
        tests/stream_test.cpp tests/player_test.cpp tests/swarm.cpp
        "${FIXTURE}" "${SEEK_CLIP}" "${MKV_CLIP}" "${TS_CLIP}")
    target_compile_definitions(tormpv_tests PRIVATE FIXTURE_PATH="${FIXTURE}"
        SEEK_PATH="${SEEK_CLIP}" MKV_PATH="${MKV_CLIP}" TS_PATH="${TS_CLIP}")
    target_link_libraries(tormpv_tests PRIVATE tormpv_core GTest::gtest_main)
    include(GoogleTest)
    if(TORMPV_TEST_GUI)
        target_compile_definitions(tormpv_tests PRIVATE TORMPV_TEST_GUI)
        if(WIN32)
            set(state_variable LOCALAPPDATA)
        else()
            set(state_variable XDG_STATE_HOME)
        endif()
        set(test_state ENVIRONMENT "${state_variable}=${CMAKE_CURRENT_BINARY_DIR}/test-state")
    endif()
    option(TORMPV_TEST_LONG_STALL "Wait 92 seconds before connecting each late seed" OFF)
    set(test_timeout 45)
    if(TORMPV_TEST_LONG_STALL)
        target_compile_definitions(tormpv_tests PRIVATE TORMPV_TEST_LONG_STALL)
        set(test_timeout 120)
    endif()
    gtest_discover_tests(tormpv_tests DISCOVERY_TIMEOUT 60 PROPERTIES TIMEOUT ${test_timeout} ${test_state})
    if(TORMPV_TEST_GUI)
        add_test(NAME Gui.LocalVideo COMMAND tormpv --no-resume "${FIXTURE}")
        set_tests_properties(Gui.LocalVideo PROPERTIES TIMEOUT 30)
    endif()
    add_test(NAME Cli.LocalVideo COMMAND tormpv --headless "${FIXTURE}")
    set(UNICODE_FIXTURE "${CMAKE_CURRENT_BINARY_DIR}/Série 02 - 日本語.mp4")
    add_test(NAME Cli.CopyUnicodeFixture COMMAND "${CMAKE_COMMAND}" -E copy "${FIXTURE}" "${UNICODE_FIXTURE}")
    set_tests_properties(Cli.CopyUnicodeFixture PROPERTIES FIXTURES_SETUP UnicodeVideo)
    add_test(NAME Cli.UnicodeVideo COMMAND tormpv --headless "${UNICODE_FIXTURE}")
    set_tests_properties(Cli.UnicodeVideo PROPERTIES FIXTURES_REQUIRED UnicodeVideo)
    set_tests_properties(Cli.LocalVideo Cli.UnicodeVideo PROPERTIES TIMEOUT 20)
    add_test(NAME Cli.HeadlessRequiresSource COMMAND tormpv --headless)
    set_tests_properties(Cli.HeadlessRequiresSource PROPERTIES WILL_FAIL TRUE TIMEOUT 5)
    add_test(NAME Cli.MissingCacheDir COMMAND tormpv --cache-dir)
    set_tests_properties(Cli.MissingCacheDir PROPERTIES
        PASS_REGULAR_EXPRESSION "expected one --cache-dir PATH" TIMEOUT 5)
    add_test(NAME Cli.CacheDirRequiresTorrent COMMAND tormpv --cache-dir cache "${FIXTURE}")
    set_tests_properties(Cli.CacheDirRequiresTorrent PROPERTIES
        PASS_REGULAR_EXPRESSION "--cache-dir requires torrent playback" TIMEOUT 5)
    add_test(NAME Cli.InvalidUploadLimit COMMAND tormpv --upload-limit 999999M bad.torrent)
    set_tests_properties(Cli.InvalidUploadLimit PROPERTIES
        PASS_REGULAR_EXPRESSION "expected --upload-limit" TIMEOUT 5)
    add_test(NAME Cli.InvalidIndex COMMAND tormpv --file 1x bad.torrent)
    set_tests_properties(Cli.InvalidIndex PROPERTIES
        PASS_REGULAR_EXPRESSION "expected a nonnegative file index" TIMEOUT 5)

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # Namespace changes must never outlive an individual test process.
        add_executable(tormpv_isolated_tests tests/isolated_test.cpp tests/swarm.cpp)
        target_link_libraries(tormpv_isolated_tests PRIVATE tormpv_core GTest::gtest_main)
        gtest_discover_tests(tormpv_isolated_tests PROPERTIES TIMEOUT 30)

        option(TORMPV_TEST_EXTENDED "Run Linux loopback stress tests and benchmarks" OFF)
        if(TORMPV_TEST_EXTENDED)
            set(CLIP "${CMAKE_CURRENT_BINARY_DIR}/extended.mp4")
            add_custom_command(OUTPUT "${CLIP}"
                COMMAND "${FFMPEG}" -v error -nostdin -y -f lavfi
                        -i testsrc2=size=640x360:rate=24:duration=24 -c:v mpeg4 -g 24 -q:v 4
                        -movflags +faststart -threads 1 "${CLIP}"
                VERBATIM)
            add_executable(tormpv_extended_tests tests/extended_test.cpp tests/swarm.cpp "${CLIP}")
            target_compile_definitions(tormpv_extended_tests PRIVATE FIXTURE_PATH="${CLIP}")
            target_link_libraries(tormpv_extended_tests PRIVATE tormpv_core GTest::gtest_main)
            gtest_discover_tests(tormpv_extended_tests PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
        endif()

        set(DESKTOP_ENTRY "${PROJECT_SOURCE_DIR}/packaging/tormpv.desktop")
        find_program(DESKTOP_FILE_VALIDATE desktop-file-validate)
        if(DESKTOP_FILE_VALIDATE)
            add_test(NAME Desktop.Validate COMMAND "${DESKTOP_FILE_VALIDATE}" "${DESKTOP_ENTRY}")
        endif()
        find_program(GIO gio)
        if(GIO)
            add_test(NAME Desktop.OpenSources COMMAND sh "${PROJECT_SOURCE_DIR}/tests/desktop_handler.sh"
                     "${GIO}" "${DESKTOP_ENTRY}")
            set_tests_properties(Desktop.OpenSources PROPERTIES TIMEOUT 10)
        endif()
    endif()
endif()
