# tormpv

Play video from a BitTorrent swarm on Linux without waiting for the entire file to download. tormpv connects [libmpv](https://mpv.io/) directly to [libtorrent-rasterbar](https://www.libtorrent.org/). It does not require a separate torrent client, an HTTP server, or an mpv plugin.

**Version 0.1.0.** Choose a source on the command line. Playback opens in a window with mpv's on-screen controls and keyboard shortcuts. tormpv does not modify your mpv installation, configuration, scripts, or file associations.

## Build and run

Requirements: a C++20 compiler and standard library with `std::format` (e.g. GCC 13+), CMake 3.20+, pkg-config, Boost headers, libtorrent-rasterbar 2.1+, and libmpv (pkg-config version 2.3+). Tests also require GoogleTest and FFmpeg. Tested with mpv 0.42.0 (libmpv 2.6.0) and libtorrent 2.1.3.

On Arch Linux or CachyOS:

```sh
sudo pacman -S --needed base-devel cmake ninja pkgconf boost libtorrent-rasterbar mpv gtest ffmpeg
```

From the repository root:

```sh
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --parallel 3
ctest --test-dir build-release --output-on-failure
./build-release/tormpv --help
```

For an offline smoke test, run `./build-release/tormpv build-release/fixture.mp4`. The test build uses FFmpeg to generate this short clip. To skip the tests and fixture, add `-DBUILD_TESTING=OFF` at configure time.

Optionally install the executable in `~/.local/bin`:

```sh
cmake --install build-release --prefix "$HOME/.local"
```

The examples below assume `tormpv` is on your `PATH`. Otherwise, use `./build-release/tormpv`.

## Usage

```sh
tormpv '/path/to/movie.torrent'
tormpv 'magnet:?xt=urn:btih:...'
tormpv --list '/path/to/series.torrent'
tormpv --file 3 '/path/to/series.torrent'
tormpv '/path/to/video.mkv'
```

- Replace the magnet example with a **complete** URI. Keep the single quotes so the shell does not interpret `&`.
- By default, tormpv plays the largest recognized video. `--list` prints each video's file index, size, and path. Use the first column with `--file`, not the row number. Indexes start at zero and may have gaps.
- Listing a local `.torrent` works offline. Listing a magnet requires peers to supply metadata but does not request video payloads.
- Other inputs include local media and direct media URLs. Download remote `.torrent` metadata before opening it. There is no yt-dlp integration.
- `--headless` decodes without a display or audio output. Unlike `--list`, it can download the entire selected video as playback progresses.

### Controls

| Key | Action |
| --- | --- |
| `Space` | Pause or resume |
| `Left` / `Right` | Seek backward / forward |
| `f` | Toggle fullscreen |
| `j` / `#` | Cycle subtitles / audio tracks |
| `t` | Toggle transfer rates, peer and seed counts, and buffered seconds for torrents |
| `q` | Quit and close the session |

## How streaming works

1. All files start at zero priority. tormpv selects one video and accounts for its byte offset within the torrent.
2. The first piece gets an immediate deadline. The final piece gets a separate deadline because some containers store their index at the end.
3. libmpv requests bytes through its [stream callback API](https://github.com/mpv-player/mpv/blob/master/include/mpv/stream_cb.h). tormpv only serves verified pieces, trimming any bytes shared with adjacent files.
4. A sliding priority window targets about eight seconds of data at the reported bitrate. The byte target is clamped to 4–64 MiB and rounded to 2–128 pieces. This is in addition to mpv's own read-ahead target of 20 seconds, with a 128 MiB forward buffer budget. A seek moves the priority window without restarting the torrent session.

An 80 Mbit/s video requires about 10 MB/s of sustained payload throughput, before accounting for fluctuations. A high peer count does not guarantee that a particular piece is available. The terminal reports the time until mpv first signals playback, not a network speed benchmark.

## Storage and privacy

- Each torrent session uses a private directory under `${XDG_CACHE_HOME:-$HOME/.cache}/tormpv/session-*`. Normal shutdown, including handled `SIGINT` and `SIGTERM`, closes the session before removing its directory. Crashes and `SIGKILL` can leave data behind. Only remove directories belonging to stopped sessions.
- **The read-ahead window is not a disk quota.** Downloaded pieces stay on disk until exit. Watching an entire video can require space for the whole file. Boundary pieces can include bytes from neighboring files.
- `dht.dat` stores bootstrap node addresses for subsequent launches, not torrent history. `shaders/` can contain video output caches. Configuration and state paths use separate `tormpv` directories under the XDG base directories.
- BitTorrent is not anonymous. Peers can see your IP address, and downloaded pieces may be uploaded during playback. Use trusted sources and media you are authorized to download and share.

## Troubleshooting

| Symptom | What to check |
| --- | --- |
| `Waiting for metadata` | Check peer, tracker, and DHT availability. Try a local `.torrent` if available. |
| Playback stalls | Press `t` to check the buffer. Pause to let it refill. Metadata and each requested piece have separate 90-second timeouts. |
| Wrong episode | Use `--list` and `--file INDEX`. There is no in-window episode picker or automatic episode advance yet. |
| No picture | Try `tormpv --headless /path/to/video.mkv` to isolate display issues. Windowed playback uses `hwdec=auto-safe`. |
| CMake cannot find Boost | Install the development headers, not just `boost-libs`, or set `-DBOOST_INCLUDE_DIR=/path/to/include`. |

## Development and license

See [AGENTS.md](AGENTS.md) for verification commands, code organization, and contribution rules. Tests use generated media and loopback-only BitTorrent sessions, not public swarms.

The tormpv source code is [MIT-licensed](LICENSE). Dependencies have their own licenses. Before redistributing binaries, check the terms of the specific libmpv, FFmpeg, and other dependency builds you link against, including any applicable GPL obligations.
