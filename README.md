# tormpv

Stream video from magnet links and local `.torrent` files on Linux. tormpv connects libtorrent directly to libmpv, so you can start watching and seek without waiting for the full download. No separate torrent client, HTTP server, or mpv configuration changes are needed.

## Quick start

On Arch Linux or CachyOS:

```sh
sudo pacman -S --needed base-devel cmake ninja pkgconf boost libtorrent-rasterbar mpv gtest ffmpeg desktop-file-utils
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --parallel 3
cmake --install build-release --prefix "$HOME/.local"
update-desktop-database "$HOME/.local/share/applications"
```

Ensure `~/.local/bin` is on your `PATH`. Select **tormpv** when opening a magnet link in your browser or use **Open With** on a downloaded `.torrent`. See [desktop setup](docs/setup.md) to choose a default handler.

```sh
tormpv movie.torrent
tormpv 'magnet:?xt=urn:btih:...'
tormpv --list series.torrent
tormpv --file 3 series.torrent
```

Multi-video torrents open as an mpv playlist. Press `g` then `p` to pick an episode, `<` / `>` to switch episodes, `t` for torrent statistics, or `q` to quit.

BitTorrent exposes your IP to peers and may upload pieces. Downloaded pieces stay on disk until exit; watching an entire video may require space for the whole file.

[Setup and desktop integration](docs/setup.md) · [Playback and caching](docs/playback.md) · [Contributing](AGENTS.md) · [MIT license](LICENSE)
