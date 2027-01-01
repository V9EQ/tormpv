<p align="center">
  <img src="icons/tormpv.svg" width="96" height="96" alt="">
</p>

# tormpv

Stream video from magnet links and local `.torrent` files on Linux. tormpv connects [libtorrent](https://www.libtorrent.org/) directly to [libmpv](https://mpv.io/), so you can start watching without waiting for a full download. No separate torrent client, HTTP server, or changes to your mpv configuration are needed.

- **Seek on demand.** Jump ahead and tormpv prioritizes the pieces at the new position.
- **Play a series.** Videos open in one mpv playlist, with episode 2 before episode 10. Only the active video gets download priority.
- **Monitor playback.** Press `t` to see transfer rates, peers, seeds, and buffered seconds.

## Setup

### Dependencies

On Arch Linux or CachyOS:

```sh
sudo pacman -S --needed base-devel cmake ninja pkgconf boost libtorrent-rasterbar mpv gtest ffmpeg desktop-file-utils
```

On other Linux distributions, install a C++20 toolchain with `std::format` support (e.g. GCC 13+), CMake 3.20+, Ninja, pkg-config, Boost headers, and the development files for libtorrent-rasterbar 2.1+ and libmpv (pkg-config version 2.3+).

Tests require GoogleTest and FFmpeg. Desktop integration tests also use `desktop-file-validate` and `gio` when available.

### Build and verify

Run from the repository root:

```sh
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --parallel 3
ctest --test-dir build-release --output-on-failure
```

Try the player offline with `./build-release/tormpv build-release/fixture.mp4`. The test build generates this short clip locally. To build only the player, add `-DBUILD_TESTING=OFF` to the first command and skip the tests and fixture.

### Install for your user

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

Quote the full magnet link so the shell preserves `&`. To play just one video, pass the index from the first column of `--list` to `--file`. Without installation, replace `tormpv` with `./build-release/tormpv`.

| Key | Action |
| --- | --- |
| `Space` / `←` / `→` | Pause or resume / seek backward / seek forward |
| `g` then `p` | Pick an episode from the playlist |
| `<` / `>` | Previous / next video |
| `t` | Toggle torrent statistics |
| `q` | Quit and clear the session cache |

**Storage and privacy:** Downloaded pieces stay on disk until exit. Watching a full video can require space for the entire file. BitTorrent exposes your IP address to peers and may upload pieces during playback.

## Documentation

- [Desktop integration and uninstall](docs/desktop.md)
- [Playback, controls, and caching](docs/playback.md)
- [Development and testing](AGENTS.md)

## License

The tormpv source code is [MIT-licensed](LICENSE). If you redistribute binaries, check the licenses of the linked libraries, including any GPL obligations of your libmpv and FFmpeg builds.
