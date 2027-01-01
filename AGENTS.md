# Working on tormpv

Scope: the entire repository. See [README.md](README.md) for user-facing behavior and dependencies. Use English only for all documentation, identifiers, code comments, CLI messages, and commits. Keep the README self-contained for setup and first playback. Put detailed guides in `docs/`.

## Boundaries

- tormpv is a standalone application targeting Linux, Windows and macOS. Do not patch or replace mpv, install scripts in its directories, import user settings, or change default applications. The desktop entry offers a magnet and torrent file handler; selecting a default is a separate user action.
- Do not install packages globally, run a privileged install, publish changes or interact with public torrents as part of routine development. Use the loopback fixtures below.
- Never commit downloaded media, real magnet links, tracker credentials, session state, IDE files, local headers or build outputs. Keep temporary work in an ignored `build-*` directory.

## Build and verify

Run from the repository root. Use a separate directory for each generator, toolchain and build type.

```sh
cmake -S . -B build-dev -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build-dev --parallel 3
ctest --test-dir build-dev --parallel 3 --output-on-failure
clang-format --dry-run --Werror src/*.cpp src/*.hpp tests/*.cpp
git diff --check
```

For a nonstandard Boost installation, configure with `-DBOOST_INCLUDE_DIR=/path/to/include`.

For changes to callback ownership, buffer arithmetic or cancellation, repeat the tests with sanitizers:

```sh
cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer'
cmake --build build-asan --parallel 2
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  ctest --test-dir build-asan --parallel 2 --output-on-failure
```

For display tests configure with `-DTORMPV_TEST_GUI=ON` and run CTest on a test display. The Windows build uses the MSYS2 CLANG64 toolchain and matching libraries. Verify the unpacked ZIP with only Windows directories on `PATH`. `--headless` tests decoding, not window creation or hardware acceleration. Never claim public swarm performance based on loopback timings.

## Code map and invariants

- `packaging/tormpv.desktop`: start `tormpv` directly, passing a magnet URI or local torrent file as one argument after `--`. With no source, open an idle window without a file picker or torrent session. `tests/desktop_handler.sh` exercises GIO with a stub executable, not a real swarm.
- `src/main.cpp`: parse CLI arguments and own the cache and session. `--list` on a local `.torrent` must not open a network session. Ordinary media must bypass libtorrent.
- `src/torrent.*`: source parsing, natural playlist order, file selection, storage and DHT endpoints. Keep original torrent indexes for `--file`. Treat metadata as untrusted. Never construct disk reads from torrent paths. Store only bootstrap endpoints across sessions, not torrent history or session settings.
- `src/stream.*`: map file-relative reads into torrent pieces. Keep file and byte offsets 64-bit. Never read outside the video, even when a boundary piece includes adjacent files. Only return verified buffers; a missing piece is not EOF. Keep the active window bounded and remove stale priorities after seeks.
- `src/player.*`: own libmpv, handle events and implement the C callback bridge. Use mpv's `watch_later` and playlist selection for resume, with stable torrent URIs and isolated state. Do not implement a second position store. Never call mpv from stream callbacks or let exceptions cross the C ABI. Exactly one reader consumes session alerts. Release the active priority window when a track closes, before opening the next one. Cancellation must not wait on I/O. Destroy mpv before the bridge, the bridge before libtorrent, and libtorrent before deleting its private session directory.
- `tests/torrent_test.cpp`: GoogleTest integration tests. Keep both peers on loopback, disable DHT, LSD, UPnP and NAT-PMP, and do not add external trackers or web seeds. Use bounded waits and generated data. A new seek test must distinguish a cold piece from the already-prefetched tail.

## Change discipline

Use the built-in capabilities of libmpv, libtorrent and the platform first. Check the documented API and test it against the requirement before proposing custom code. Do not duplicate existing features, add workarounds or introduce parallel state formats. If a native solution falls short, explain the specific gap and trade-offs to the user and agree on the smallest necessary extension before implementing it.

Use C++20, RAII, explicit ownership and the repository `.clang-format`. Prefer small focused changes. Avoid additional services, synchronous network operations on the player event loop and unbounded queues. Add a regression test for each behavioral fix. Update `--help` and README examples in the same change as CLI behavior.

Use [Conventional Commits](https://www.conventionalcommits.org/en/v1.0.0/): `type(scope): imperative summary`, lowercase English, no trailing period. Examples: `fix(stream): clamp reads at the selected file boundary`, `test(player): cover cancellation before playback`, `docs(readme): explain cache lifetime`. Keep each commit buildable. Stage only relevant files and inspect `git diff --cached --check` and `git status --short` before committing.
