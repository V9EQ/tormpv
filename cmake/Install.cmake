if(WIN32)
    install(TARGETS tormpv RUNTIME DESTINATION .)
    install(FILES packaging/associations.bat DESTINATION .)
    install(TARGETS tormpv-player RUNTIME_DEPENDENCY_SET player_runtime
        RUNTIME DESTINATION runtime COMPONENT PlayerRuntime)
    install(FILES LICENSE packaging/associations.ps1 DESTINATION runtime)
    # Normalize mixed Win32/CMake separators before filtering system DLLs.
    if(POLICY CMP0207)
        cmake_policy(SET CMP0207 NEW)
    endif()
    # Resolve the entire MinGW DLL closure, never copying Windows system libraries.
    get_filename_component(toolchain_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    install(RUNTIME_DEPENDENCY_SET player_runtime
        PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-"
        POST_EXCLUDE_REGEXES "[Ww][Ii][Nn][Dd][Oo][Ww][Ss][\\\\/][Ss][Yy][Ss][Tt][Ee][Mm]32[\\\\/]"
        DIRECTORIES "${toolchain_bin}"
        RUNTIME DESTINATION runtime COMPONENT PlayerRuntime)
    # Exercise the same private DLL layout in the build tree and in the ZIP.
    add_custom_command(TARGET tormpv-player POST_BUILD
        COMMAND "${CMAKE_COMMAND}" --install "${CMAKE_CURRENT_BINARY_DIR}"
            --config "$<CONFIG>" --component PlayerRuntime --prefix "$<TARGET_FILE_DIR:tormpv>"
        VERBATIM)
    set(CPACK_GENERATOR ZIP)
    set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY OFF)
else()
    install(TARGETS tormpv RUNTIME DESTINATION bin)
    install(FILES LICENSE README.md DESTINATION share/doc/tormpv)
    install(FILES icons/tormpv.svg DESTINATION share/doc/tormpv/icons)
    set(CPACK_GENERATOR TGZ)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    option(TORMPV_BUNDLE_LINUX_RUNTIME "Package the Linux release runtime from the CI image" OFF)
    if(TORMPV_BUNDLE_LINUX_RUNTIME)
        include(cmake/LinuxRuntime.cmake)
    endif()
    install(FILES packaging/tormpv.desktop DESTINATION share/applications)
    install(FILES icons/tormpv.svg DESTINATION share/icons/hicolor/scalable/apps)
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
endif()

set(CPACK_PACKAGE_NAME "${PROJECT_NAME}")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" arch)
if(arch STREQUAL "amd64")
    set(arch x86_64)
endif()
set(CPACK_PACKAGE_FILE_NAME "${PROJECT_NAME}-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${arch}")
include(CPack)
