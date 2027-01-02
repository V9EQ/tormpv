# Working on tormpv

Applies to the entire repository. Use English for documentation, code, comments, CLI messages and commits. Keep [README.md](README.md) self-contained for setup and first playback. Update `--help` and README examples together when CLI behavior changes.

## Workspace and safety

- **Use one ignored `build/` tree.** Inspect and reuse the existing profile first. Never create top-level `build-*` directories or a new profile per task, branch or run. Use `build/dev` by default; separate incompatible toolchains or configurations only when necessary. Keep logs, fixtures, archives and staging inside `build/`. Remove temporary outputs you created after verification. Never delete someone else's build or cache without approval.
- Do not install packages globally, run privileged installs or use public torrents. Never commit media, real magnets, tracker credentials, session state, IDE files, local headers or build products.
- Keep the app standalone. Never modify mpv, load user settings, install scripts into mpv or change desktop defaults.

## Commits and branches

- At the start and end of a task, run `git status -sb`, `git fetch origin --tags` and `git rev-list --left-right --count main...origin/main`. The counts are local-only and remote-only commits. Fast-forward a clean, behind-only `main` with `git merge --ff-only origin/main` while on `main`. Inspect ahead or diverged history; never discard, rewrite or publish unrelated work. Report any remaining difference or inability to verify the remote.
- Commit each completed feature, fix or documentation change after the relevant checks pass. Include a regression test per fix. Keep commits focused and buildable. Use lowercase English Conventional Commits (`fix(stream): clamp reads at the file boundary`), no trailing period. Stage only relevant changes; review `git diff --cached`, run `git diff --cached --check` and check `git status --short` before committing.
- Integrate the original commits into `main` once. Do not duplicate them by cherry-picking between local and release branches. For a requested push or release, verify the intended commits reached `origin/main`; a local commit, tag or GitHub release alone does not update it. Never force-push `main`.
- After integration, clean up finished task branches locally and on `origin`. For release branches, wait until publication is verified. Check `git worktree list`, open PRs and `git merge-base --is-ancestor <tip> origin/main` for each local and remote tip. Delete only known temporary branches with no active work, using `git branch -d` and `git push origin --delete <branch>`. Never delete `main`, release tags, unmerged or unfamiliar branches. Verify cleanup with `git branch -a` and `git ls-remote --heads origin`.

## Release order

1. Update the CMake version, help, documentation and release notes as applicable. Commit and test the release candidate. A request to prepare a release means a draft, not publication.
2. Before publishing, integrate and push the release to `main`, fetch and verify `main` and `origin/main` point to the intended commit. Require passing native builds and quality checks for that exact commit. If integration changed the commit, refresh the artifacts and draft target.
3. Check both archives and `SHA256SUMS`. The Windows ZIP root must contain only `tormpv.exe`, `associations.bat` and `runtime/`. Verify GUI startup without a new console, CLI output, torrent drop handling and association registration/removal in an isolated test environment.
4. When publication is requested, publish `vX.Y.Z` from the verified commit. Confirm the remote tag resolves to that commit, the stable release is public and latest, and the uploaded assets match the checksums. Only then remove the release branch. Report the release URL, checks and local installation status.

## Keep the local installation current

At the start of a project task and after publishing, compare `gh release view --json tagName --jq .tagName` with `command -v tormpv` and `tormpv --version`. If a newer stable version exists, update the existing user installation as part of the task. Do not wait for a separate reminder. Never downgrade, install a draft or replace an unknown or system-managed binary. If the version, source or destination is uncertain, report the blocker.

On Linux, for the existing `$HOME/.local/bin/tormpv` installation, use a clean checkout of the verified release tag and the uninstrumented Release profile, not a development branch. Building alone does not update the installed player.

```sh
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/release --parallel 3
ctest --test-dir build/release --parallel 3 --no-tests=error --output-on-failure
cmake --install build/release --prefix "$HOME/.local"
update-desktop-database "$HOME/.local/share/applications"
command -v tormpv
tormpv --version
tormpv --headless build/release/fixture.mp4
```

Run the steps in order and stop on the first failure. Verify the executable on `PATH` is the updated copy and report the old and new versions. Preserve user settings and file associations.

## Verify from the repository root

```sh
cmake -S . -B build/dev -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build/dev --parallel 3
ctest --test-dir build/dev --parallel 3 --output-on-failure
clang-format --dry-run --Werror src/*.cpp src/*.hpp tests/*.cpp tests/*.hpp
git diff --check
```

Use `-DBOOST_INCLUDE_DIR=/path/to/include` for nonstandard Boost headers. For callback ownership, buffer arithmetic or cancellation changes, repeat on Linux with sanitizers:

```sh
cmake -S . -B build/asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON \
  -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined,float-cast-overflow -fno-omit-frame-pointer'
cmake --build build/asan --parallel 2
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  ctest --test-dir build/asan --parallel 2 --output-on-failure
```

- `tests/cache_test.cpp`: locked sessions, cleanup and disk safety. `tests/network_test.cpp`: loopback binding and upload limits. `tests/torrent_test.cpp`: offline selection, paths and DHT. `tests/stream_test.cpp`: boundaries, seeks and cancellation. `tests/player_test.cpp`: libmpv playback and resume. Keep the shared `tests/swarm.*` peers on loopback, DHT/LSD/UPnP/NAT-PMP off, no trackers or web seeds. Use generated data, bounded waits and cold pieces distinct from the prefetched tail. Keep `Swarm.*` discoverable by Windows CI.
- `tests/isolated_test.cpp`: run `ctest --test-dir build/dev -R '^Isolated\.' -V` on Linux with unprivileged user namespaces enabled. These tests use a private tmpfs and loopback interface. They skip when namespace creation is unavailable; never run the fault injections on the host network or disk. The interface test explicitly asks libtorrent to rescan after address removal, not to detect the change on its own.
- Use `-DTORMPV_TEST_LONG_STALL=ON` for 92-second late-seed checks or `-DTORMPV_TEST_GUI=ON` on a test display. Reset optional flags to `OFF` after use. Headless decoding does not test windows or hardware acceleration. Loopback timings do not predict public swarm performance.
- Build Windows in MSYS2 CLANG64 only. Test the unpacked ZIP with only Windows directories on `PATH`. Report which platforms and checks actually ran.

### Linux stress tests and measurements

Use a Release build with no sanitizers or coverage instrumentation for timings:

```sh
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=ON -DTORMPV_TEST_EXTENDED=ON
cmake --build build/release --parallel 3
ctest --test-dir build/release -R '^Stress\.' --no-tests=error -V
ctest --test-dir build/release -R '^Benchmark\.' --no-tests=error -V
cmake -S . -B build/release -DTORMPV_TEST_EXTENDED=OFF
```

`tests/extended_test.cpp` runs serially with a generated 24-second clip. It checks 500 byte seeks, 100 playlist changes, 25 player lifetimes, peer reconnections and two minutes of timed playback. The 64 MiB RSS growth check after warm-up catches large regressions, not all leaks.

`METRIC` lines report headless startup from player/bridge creation to mpv's first playback restart, 50 exact cached seeks (p50/p95), and a cold stream seek to verified bytes with a 1 MiB/s seed. Newly verified bytes behind the target can be reused, so do not call them wasted bandwidth. CPU and peak RSS include the loopback seed in the test process. CPU can exceed 100% across threads. Compare like-for-like builds; timings are not CI pass criteria.

`.github/workflows/quality.yml` checks formatting, static analysis, sanitizers and application coverage on code pushes and pull requests. Manual and weekly runs also collect Release benchmarks, stress results and the late-peer tests. Download the Coverage and Loopback-results artifacts from the run.

## Design constraints

Use C++20, RAII and explicit ownership. Prefer documented libmpv, libtorrent and platform features. Test native support first. If insufficient, explain the gap and trade-offs and agree on the smallest extension with the user before implementing it. No duplicate state formats, extra services, blocking network calls on the player event loop or unbounded queues.

- `src/main.cpp`: ordinary media bypasses libtorrent. Local `--list` stays offline. `packaging/tormpv.desktop` passes one source after `--`; without one, open an idle window without a picker or torrent session. Test GIO with the stub in `tests/desktop_handler.sh`.
- `src/torrent.*`: keep original file indexes and natural playlist order. Treat metadata as untrusted. Never read from disk using torrent paths. Persist only DHT bootstrap endpoints, not torrent history or session settings.
- `src/cache.*`: keep the lock outside the torrent payload until session shutdown. Never reclaim unmarked, linked or locked directories. Check free space before scheduling each track and during playback.
- `src/network.*`: bind incoming and outgoing torrent sockets together. Do not promise DNS or VPN leak protection. `src/status.*`: distinguish verified file bytes from mpv's seekable time ranges.
- `src/stream.*`: use libtorrent file mapping and verified buffers. Keep byte offsets 64-bit and reads inside the selected file. Missing pieces are not EOF. Bound urgent deadlines, not bandwidth. Allow background downloads only for the active video. Demote stale priorities on seek and clear all requests on track close.
- `src/player.*`: own libmpv, its event loop and isolated `watch_later`. Use native playlist selection for resume.
- `src/bridge.*`: build stable torrent URIs and register the read-only stream protocol. Only one reader consumes session alerts. Never call mpv from stream callbacks, block cancellation on I/O or let exceptions cross the C ABI. Destroy mpv, bridge, libtorrent session and private cache directory in that order.
