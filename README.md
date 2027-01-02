<p align="center">
  <img src="icons/tormpv.svg" width="96" height="96" alt="">
</p>

# tormpv

Stream videos on Linux and Windows from magnets and local `.torrent` files with [libtorrent](https://www.libtorrent.org/) and [libmpv](https://mpv.io/). No separate torrent client, HTTP server or changes to mpv required.

## First playback

Extract the **entire** [release archive](https://github.com/V9EQ/tormpv/releases) or [build from source](#build-from-source).

| Platform | Try a local video first |
| --- | --- |
| Linux x86-64 | `./bin/tormpv movie.mp4` — built on Ubuntu 24.04. Requires compatible system libraries and `libmpv.so.2` (`libmpv2` on Ubuntu, `mpv-libs` on Fedora). |
| Windows x64 | Double-click `tormpv.exe` at the root of the extracted ZIP to open just the player window, or run `.\tormpv.exe movie.mp4` in PowerShell. Keep the `runtime` folder next to the EXE. |

Use the executable path above if `tormpv` isn't on `PATH`. Run without a source for an idle window. Drop a local `.torrent` onto the window to start playback. Dropping another torrent replaces the current session. Local media and direct media URLs bypass BitTorrent.

```sh
tormpv --list series.torrent     # List video indexes offline
tormpv --file 3 series.torrent   # Play only index 3, not the third row
tormpv series.torrent            # Play all videos in natural path order
tormpv 'magnet:?xt=urn:btih:...' # Replace with the complete quoted link
tormpv --cache-dir /mnt/storage/tormpv movie.torrent
tormpv --interface wg0 --upload-limit 2M movie.torrent
```

**Privacy:** peers see your IP address and may download pieces from you. Use trusted sources you can legally share. Magnets need peers even for `--list`. `--interface` binds libtorrent to a Linux device, Windows adapter GUID in braces or local IP. It is not a VPN kill switch: DNS and routing remain OS-controlled. `--upload-limit` takes bytes/s, `K` (KiB/s), `M` (MiB/s) or `0` (unlimited). Downloads are not rate-limited.

- `Space` pauses, `←` / `→` seek and reprioritize downloads, `f` toggles fullscreen. If a seek stays blocked on the same piece for two seconds, tormpv asks mpv to reopen the current episode once at the requested time. Verified pieces stay cached. Playback still needs peers if the new position or the container index is missing.
- `t` shows peers, rates, buffered seconds and verified file regions (`█` complete, `▒` partial, `·` missing). This map follows file bytes. The line on mpv's seekbar follows cached playback time. Background reads alone do not mean playback is buffering.
- During waits and in `t` statistics, diagnostics report DHT bootstrap and session counts for tracker, metadata, integrity, listening and performance problems when available. These counts are cumulative, not necessarily the cause of the current wait. Tracker URLs and replies are not shown.
- `F8` shows the playlist, `g` then `p` selects an episode, `<` / `>` switch episodes.
- `q` quits. Reopen to resume via mpv's `watch_later`. `--no-resume` ignores saved positions without updating them.

**Disk use:** the current video can download in full even while paused. `--headless` decodes without a window, sound or resume and can download the entire playlist. Before each video, tormpv checks that its missing pieces fit with 256 MiB to spare. It checks free space during playback and stops on low space or write failure. This is a safety margin, not a disk reservation.

`--cache-dir` moves temporary torrent data only. Sessions are removed on exit. After a crash, the next torrent launch in the same cache reclaims marked, unlocked sessions. Older unmarked folders are left alone. DHT and shader caches may persist.

| Platform | Cache | Playback state |
| --- | --- | --- |
| Linux | `~/.cache/tormpv` | `~/.local/state/tormpv` (both respect XDG overrides) |
| Windows | `%LOCALAPPDATA%\tormpv\Cache` | `%LOCALAPPDATA%\tormpv\State` |

**Optional Windows integration:** double-click `associations.bat` next to `tormpv.exe`, then choose tormpv for `.torrent` or `magnet` in **Settings → Apps → Default apps**. After upgrading or moving tormpv, run `associations.bat` in the new folder. It updates the registered paths even if the old folder is gone. No administrator rights are needed. Registration is per-user and does not change defaults. To remove it, run `.\associations.bat -Unregister` in PowerShell from the currently registered folder.

## Build from source

Use C++20 with `std::format`, CMake 3.21+, Ninja, Boost headers, libtorrent-rasterbar 2.0.10+ and libmpv client API 2.2+. Tests use GoogleTest and FFmpeg. Run **only the line for your platform**:

```sh
# Ubuntu 24.04
sudo apt install g++ cmake ninja-build pkg-config libboost-dev libtorrent-rasterbar-dev libmpv-dev libgtest-dev ffmpeg desktop-file-utils libglib2.0-bin librsvg2-bin
# Fedora
sudo dnf install gcc-c++ cmake ninja-build pkgconf-pkg-config boost-devel rb_libtorrent-devel mpv-devel gtest-devel ffmpeg-free desktop-file-utils glib2 diffutils librsvg2-tools
# Arch Linux
sudo pacman -S --needed base-devel cmake ninja pkgconf boost libtorrent-rasterbar mpv gtest ffmpeg desktop-file-utils librsvg
# Windows: stay in the MSYS2 CLANG64 shell for the entire build
pacman -S --needed mingw-w64-clang-x86_64-{clang,cmake,ninja,boost,libtorrent-rasterbar,mpv,gtest,ffmpeg}
```

From the repository root, build and decode a generated clip offline:

```sh
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/release --parallel 3
ctest --test-dir build/release --output-on-failure
./build/release/tormpv --headless build/release/fixture.mp4
```

For optional Linux buffering measurements, configure the Release build with `-DTORMPV_TEST_EXTENDED=ON`, rebuild and run `ctest --test-dir build/release -R '^Benchmark\.Cache' -V`. Each profile feeds generated pieces to libtorrent on the same schedule, including six seconds at 32 KiB/s. Compare time to first playback progress, buffering pauses, a seek and process peak RSS. This measures mpv cache behavior, not public swarm speed. Reconfigure with `-DTORMPV_TEST_EXTENDED=OFF` afterwards.

Omit `--headless` to test a window. For just the player use `-DBUILD_TESTING=OFF` and skip the tests and clip. To package the Windows ZIP, run `cpack --config build/release/CPackConfig.cmake -B build/dist`.

### Linux desktop integration

```sh
cmake --install build/release --prefix "$HOME/.local"
update-desktop-database "$HOME/.local/share/applications"
```

Put `~/.local/bin` on your desktop `PATH`, then choose **tormpv** in **Open With** or your browser. Defaults are optional: record `xdg-mime query default TYPE` before running `xdg-mime default tormpv.desktop TYPE` for `x-scheme-handler/magnet` or `application/x-bittorrent`. To uninstall, restore previous defaults, review and remove the files in `build/release/install_manifest.txt`, then refresh the desktop database.

## Help and license

Run `tormpv --help` or [report an issue](https://github.com/V9EQ/tormpv/issues) with OS, version and steps. Redact private links and credentials.

[MIT](LICENSE). Redistributors must also respect library licenses, including any GPL obligations of libmpv and FFmpeg.
