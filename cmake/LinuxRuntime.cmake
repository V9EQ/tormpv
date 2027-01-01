# Release builds use a fixed Ubuntu 24.04 baseline. Keep libmpv, graphics,
# audio and the C/C++ runtime native to the host. Do not change system RPATHs.
find_program(PATCHELF patchelf REQUIRED)
set(runtime_dir "${CMAKE_CURRENT_BINARY_DIR}/runtime")
set(library_dir "/usr/lib/${CMAKE_LIBRARY_ARCHITECTURE}")
set(torrent_soname libtorrent-rasterbar.so.2.0)
set_target_properties(tormpv PROPERTIES INSTALL_RPATH "$ORIGIN/../lib/tormpv")
add_custom_command(OUTPUT "${runtime_dir}/${torrent_soname}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${runtime_dir}"
    COMMAND "${CMAKE_COMMAND}" -E copy "${library_dir}/${torrent_soname}" "${runtime_dir}"
    COMMAND "${PATCHELF}" --set-rpath "$ORIGIN" "${runtime_dir}/${torrent_soname}"
    DEPENDS "${library_dir}/${torrent_soname}" VERBATIM)
add_custom_target(linux_runtime ALL DEPENDS "${runtime_dir}/${torrent_soname}")
install(FILES "${runtime_dir}/${torrent_soname}" "${library_dir}/libssl.so.3"
              "${library_dir}/libcrypto.so.3" DESTINATION lib/tormpv)
install(FILES /usr/share/doc/libtorrent-rasterbar2.0t64/copyright
        DESTINATION share/doc/tormpv/licenses/libtorrent)
install(FILES /usr/share/doc/libssl3t64/copyright /usr/share/common-licenses/Apache-2.0
        DESTINATION share/doc/tormpv/licenses/openssl)
