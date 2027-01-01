cmake_minimum_required(VERSION 3.20)
project(tormpv VERSION 0.1.0 LANGUAGES CXX)

# Keep the language mode explicit in compile_commands.json, even when the
# build compiler defaults to C++20 but editor tooling defaults to C++17.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
find_package(PkgConfig REQUIRED)
find_path(BOOST_INCLUDE_DIR boost/config.hpp HINTS "${PROJECT_SOURCE_DIR}/build-deps/usr/include" REQUIRED)
pkg_check_modules(Libtorrent REQUIRED IMPORTED_TARGET libtorrent-rasterbar>=2.1)

pkg_check_modules(Mpv REQUIRED IMPORTED_TARGET mpv>=2.3)

add_library(tormpv_core STATIC src/torrent.cpp src/stream.cpp src/player.cpp)
target_compile_features(tormpv_core PUBLIC cxx_std_20)
target_compile_options(tormpv_core PRIVATE -Wall -Wextra -Wpedantic)
target_include_directories(tormpv_core PUBLIC src)
target_include_directories(tormpv_core SYSTEM PUBLIC "${BOOST_INCLUDE_DIR}")
target_link_libraries(tormpv_core PUBLIC PkgConfig::Libtorrent PRIVATE PkgConfig::Mpv)

add_executable(tormpv src/main.cpp)
target_link_libraries(tormpv PRIVATE tormpv_core)
target_compile_options(tormpv PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(tormpv PRIVATE TORMPV_VERSION="${PROJECT_VERSION}")
install(TARGETS tormpv RUNTIME DESTINATION bin)
install(FILES packaging/tormpv.desktop DESTINATION share/applications)
install(FILES icons/tormpv.svg DESTINATION share/icons/hicolor/scalable/apps)

# Some desktop icon loaders cannot render scalable icons. Generate raster
# fallbacks from the same artwork without committing generated assets.
find_program(RSVG_CONVERT rsvg-convert)
if(RSVG_CONVERT)
    foreach(size IN ITEMS 32 48 128 256)
        set(icon_dir "${CMAKE_CURRENT_BINARY_DIR}/icons/${size}x${size}")
        add_custom_command(OUTPUT "${icon_dir}/tormpv.png"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${icon_dir}"
            COMMAND "${RSVG_CONVERT}" -w ${size} -h ${size} -o "${icon_dir}/tormpv.png"
                    "${PROJECT_SOURCE_DIR}/icons/tormpv.svg"
            DEPENDS icons/tormpv.svg VERBATIM)
        list(APPEND raster_icons "${icon_dir}/tormpv.png")
        install(FILES "${icon_dir}/tormpv.png" DESTINATION share/icons/hicolor/${size}x${size}/apps)
    endforeach()
    add_custom_target(desktop_icons ALL DEPENDS ${raster_icons})
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(GTest CONFIG REQUIRED)
    find_program(FFMPEG ffmpeg REQUIRED)
    set(FIXTURE "${CMAKE_CURRENT_BINARY_DIR}/fixture.mp4")
    add_custom_command(OUTPUT "${FIXTURE}"
        COMMAND "${FFMPEG}" -v error -nostdin -y -f lavfi
                -i testsrc2=size=320x180:rate=24:duration=2 -c:v mpeg4 -q:v 4 -threads 1 "${FIXTURE}"
        VERBATIM)
    add_executable(tormpv_tests tests/torrent_test.cpp "${FIXTURE}")
    target_compile_definitions(tormpv_tests PRIVATE FIXTURE_PATH="${FIXTURE}")
    target_compile_options(tormpv_tests PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(tormpv_tests PRIVATE tormpv_core GTest::gtest_main)
    include(GoogleTest)
    gtest_discover_tests(tormpv_tests PROPERTIES TIMEOUT 30)
    add_test(NAME Cli.LocalVideo COMMAND tormpv --headless "${FIXTURE}")
    set_tests_properties(Cli.LocalVideo PROPERTIES PASS_REGULAR_EXPRESSION "Playback started" TIMEOUT 10)
    add_test(NAME Cli.HeadlessRequiresSource COMMAND tormpv --headless)
    set_tests_properties(Cli.HeadlessRequiresSource PROPERTIES WILL_FAIL TRUE TIMEOUT 5)
    add_test(NAME Cli.InvalidIndex COMMAND tormpv --file 1x bad.torrent)
    set_tests_properties(Cli.InvalidIndex PROPERTIES WILL_FAIL TRUE TIMEOUT 5)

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
