<p align="center">
  <img src="icons/tormpv.svg" width="96" height="96" alt="">
</p>

# tormpv

Stream video from magnet links and local `.torrent` files on Linux and Windows. macOS support is experimental. tormpv connects [libtorrent](https://www.libtorrent.org/) directly to [libmpv](https://mpv.io/), so you can start watching without waiting for a full download. No separate torrent client, HTTP server, or changes to your mpv configuration are needed.

- **Seek on demand.** Jump ahead and tormpv prioritizes the pieces at the new position.
- **Play a series.** Videos open in one mpv playlist, with episode 2 before episode 10. Only the active video gets download priority.
- **Resume playback.** Reopen a torrent or local video to continue where you stopped, without saving a list of links.
- **Monitor playback.** Press `t` to see transfer rates, peers, seeds, and buffered seconds.

## Setup

Check [Releases](https://github.com/V9EQ/tormpv/releases) for available platforms or build from source below. Extract the entire archive before running the player. Run `bin/tormpv` or `bin\tormpv.exe` from a terminal.

- **Linux x86-64:** install the system `libmpv.so.2` runtime (e.g. `libmpv2` on Ubuntu or `mpv-libs` on Fedora). See the release notes for other runtime requirements.
- **Windows x64:** keep the included DLLs beside `tormpv.exe`. No MSYS2 installation is needed to run the ZIP build.
- **macOS Apple silicon:** headless playback has been tested, but graphical playback is not yet reliable.

### Build from source

Use a C++20 compiler with `std::format`, CMake 3.21+, Ninja, Boost headers, libtorrent-rasterbar 2.0.10+ and libmpv (client API 2.2+). Tests also use GoogleTest and FFmpeg. Pick the matching command for your package manager:

```sh
sudo apt install g++ cmake ninja-build pkg-config libboost-dev libtorrent-rasterbar-dev libmpv-dev libgtest-dev ffmpeg desktop-file-utils libglib2.0-bin librsvg2-bin
sudo dnf install gcc-c++ cmake ninja-build pkgconf-pkg-config boost-devel rb_libtorrent-devel mpv-devel gtest-devel ffmpeg-free desktop-file-utils glib2 diffutils librsvg2-tools
sudo pacman -S --needed base-devel cmake ninja pkgconf boost libtorrent-rasterbar mpv gtest ffmpeg desktop-file-utils librsvg
brew install cmake ninja pkgconf boost libtorrent-rasterbar mpv googletest ffmpeg
```

On Windows, use the MSYS2 **CLANG64** shell for the entire build. Do not mix libraries from different MSYS2 environments:

```sh
pacman -S --needed mingw-w64-clang-x86_64-{clang,cmake,ninja,boost,libtorrent-rasterbar,mpv,gtest,ffmpeg}
```

Then run from the repository root:

```sh
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --parallel 3
ctest --test-dir build-release --output-on-failure
```

Try the player offline with `./build-release/tormpv build-release/fixture.mp4`. The test build generates this short clip locally. To build only the player, add `-DBUILD_TESTING=OFF` to the first command and skip the tests and fixture.

To create a Windows ZIP with its runtime DLLs, run `cpack --config build-release/CPackConfig.cmake -B dist` in CLANG64. After extraction, try `.\bin\tormpv.exe --version` in PowerShell, then `.\bin\tormpv.exe 'C:\Videos\series.torrent'`.

### Linux desktop installation

```sh
cmake --install build-release --prefix "$HOME/.local"
update-desktop-database "$HOME/.local/share/applications"
```

Make sure `~/.local/bin` is on your desktop session's `PATH`. Launch **tormpv** from the app menu to open an idle player window, or open magnet links and `.torrent` files directly. You can [set the two defaults independently](docs/desktop.md#optional-change-the-default).

## Usage

```sh
tormpv                         # Open an empty window
tormpv movie.torrent
tormpv 'magnet:?xt=urn:btih:...'
tormpv --list series.torrent
tormpv --file 3 series.torrent
```

Quote the full magnet link so the shell preserves `&`. Use `--no-resume` to play from the beginning without changing saved positions. To play just one video, pass the index from the first column of `--list` to `--file`. Without installation, replace `tormpv` with `./build-release/tormpv`.

| Key | Action |
| --- | --- |
| `Space` / `←` / `→` | Pause or resume / seek backward / seek forward |
| `g` then `p` | Pick an episode from the playlist |
| `<` / `>` | Previous / next video |
| `t` | Toggle torrent statistics |
| `q` | Quit and clear the session cache |

**Storage and privacy:** Downloaded pieces stay on disk until exit. Watching a full video can require space for the entire file. BitTorrent exposes your IP address to peers and may upload pieces during playback.

## Documentation

- [Linux desktop integration and uninstall](docs/desktop.md)
- [Playback, controls, and caching](docs/playback.md)
- [Development and testing](AGENTS.md)

## License

The tormpv source code is [MIT-licensed](LICENSE). If you redistribute binaries, check the licenses of the linked libraries, including any GPL obligations of your libmpv and FFmpeg builds.
