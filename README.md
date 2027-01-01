<p align="center">
  <img src="icons/tormpv.svg" width="96" height="96" alt="">
</p>

# tormpv

Stream videos from magnets and local `.torrent` files with [libtorrent](https://www.libtorrent.org/) and [libmpv](https://mpv.io/). No separate torrent client, HTTP server or changes to mpv required.

## First playback

Extract the **entire** [release archive](https://github.com/V9EQ/tormpv/releases) or [build from source](#build-from-source).

| Platform | Try a local video first |
| --- | --- |
| Linux x86-64 | `./bin/tormpv movie.mp4` — needs `libmpv.so.2` (`libmpv2` on Ubuntu, `mpv-libs` on Fedora). |
| Windows x64 | `.\bin\tormpv.exe movie.mp4` in PowerShell. Keep the DLLs beside the executable. |
| macOS Apple silicon | `./bin/tormpv --headless movie.mp4` — experimental; the GUI can crash. Homebrew libraries are not bundled. |

Use the executable path above if `tormpv` isn't on `PATH`. No source opens an idle window. Local media and direct media URLs bypass BitTorrent.

```sh
tormpv --list series.torrent     # List video indexes offline
tormpv --file 3 series.torrent   # Play only index 3, not the third row
tormpv series.torrent            # Play all videos in natural path order
tormpv 'magnet:?xt=urn:btih:...' # Replace with the complete quoted link
```

**Privacy:** peers see your IP address and may download pieces from you. Use trusted sources you can legally share. Magnets need peers even for `--list`. Missing pieces can stall playback indefinitely.

- `Space` pauses, `←` / `→` seek and reprioritize downloads, `t` shows peers and buffer, `f` toggles fullscreen.
- `F8` shows the playlist, `g` then `p` selects an episode, `<` / `>` switch episodes. Only the active video gets priority.
- `q` quits. Reopen to resume via mpv's `watch_later`. `--no-resume` ignores saved positions without updating them.

**Disk use:** pieces accumulate until normal exit. Even `--headless` (no window, sound or resume) can download the whole playlist. After a crash, remove only `session-*` folders of stopped sessions. DHT bootstrap addresses and shader caches may persist.

| Platform | Cache | Playback state |
| --- | --- | --- |
| Linux | `~/.cache/tormpv` | `~/.local/state/tormpv` (both respect XDG overrides) |
| Windows | `%LOCALAPPDATA%\tormpv\Cache` | `%LOCALAPPDATA%\tormpv\State` |
| macOS | `~/Library/Caches/tormpv` | `~/Library/Application Support/tormpv/state` |

## Build from source

Use C++20 with `std::format`, CMake 3.21+, Ninja, Boost headers, libtorrent-rasterbar 2.0.10+ and libmpv client API 2.2+. Tests use GoogleTest and FFmpeg. Run **only the line for your platform**:

```sh
# Ubuntu 24.04
sudo apt install g++ cmake ninja-build pkg-config libboost-dev libtorrent-rasterbar-dev libmpv-dev libgtest-dev ffmpeg desktop-file-utils libglib2.0-bin librsvg2-bin
# Fedora
sudo dnf install gcc-c++ cmake ninja-build pkgconf-pkg-config boost-devel rb_libtorrent-devel mpv-devel gtest-devel ffmpeg-free desktop-file-utils glib2 diffutils librsvg2-tools
# Arch Linux
sudo pacman -S --needed base-devel cmake ninja pkgconf boost libtorrent-rasterbar mpv gtest ffmpeg desktop-file-utils librsvg
# macOS (Homebrew)
brew install cmake ninja pkgconf boost libtorrent-rasterbar mpv googletest ffmpeg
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
