# Setup and desktop integration

## Requirements

- Linux, a C++20 compiler and standard library with `std::format` (e.g. GCC 13+), CMake 3.20+, pkg-config, and Boost headers.
- libtorrent-rasterbar 2.1+ and libmpv (pkg-config version 2.3+). Tested with libtorrent 2.1.3 and mpv 0.42.0 (libmpv 2.6.0).
- Tests use GoogleTest and FFmpeg. The desktop tests run when `desktop-file-validate` and `gio` are available. Use `-DBUILD_TESTING=OFF` to build just the player.

See the [quick start](../README.md#quick-start) for build commands. For a nonstandard Boost installation, configure with `-DBOOST_INCLUDE_DIR=/path/to/include`.

## Verify the build

```sh
ctest --test-dir build-release --output-on-failure
./build-release/tormpv build-release/fixture.mp4
```

The test build generates the clip locally. No public torrent is required. You can run `./build-release/tormpv` without installing it, but desktop integration requires installation.

## Browser and file manager

A per-user installation places the executable in `~/.local/bin`, `tormpv.desktop` in `~/.local/share/applications`, and the [SVG icon](../icons/tormpv.svg) in the `hicolor` theme. The desktop entry handles one source at a time. It does not add an empty launcher to the app menu. Check that your **desktop session** can find `tormpv` on its `PATH`.

```sh
update-desktop-database "$HOME/.local/share/applications"
gio mime x-scheme-handler/magnet
gio mime application/x-bittorrent
```

Choose **tormpv** in the browser's external application prompt or the file manager's **Open With** menu. If the browser asks for an executable, select `~/.local/bin/tormpv`. Some browsers remember a separate protocol preference. Reset it if the old client still opens.

### Optional: change the default

The two associations are independent. The installer does not write defaults, but a desktop may prefer a newly registered handler if no default was explicitly set. Record the current desktop IDs before installation:

```sh
xdg-mime query default x-scheme-handler/magnet
xdg-mime query default application/x-bittorrent
```

Run only the commands for the defaults you want to change:

```sh
xdg-mime default tormpv.desktop x-scheme-handler/magnet
xdg-mime default tormpv.desktop application/x-bittorrent
```

To restore a previous default, repeat its command with the desktop ID you recorded instead of `tormpv.desktop`.

## Uninstall

Restore any previous defaults first. For a per-user installation under `~/.local`:

```sh
rm -f "$HOME/.local/bin/tormpv" "$HOME/.local/share/applications/tormpv.desktop" \
  "$HOME/.local/share/icons/hicolor/scalable/apps/tormpv.svg"
update-desktop-database "$HOME/.local/share/applications"
```

The source is [MIT-licensed](../LICENSE). When distributing binaries, check the licenses of your specific libmpv, FFmpeg, and other dependency builds, including any applicable GPL obligations.
