# Playback and caching

## Sources

- Use a local `.torrent` file or quote the complete `magnet:` URI so the shell does not interpret `&`. Download remote `.torrent` metadata before opening it.
- All recognized videos in a torrent open in one mpv playlist. Paths are sorted naturally (episode 2 before episode 10). Playback advances automatically. Switching videos moves download priorities to the new file without restarting the BitTorrent session. Samples and trailers are included if they have a supported extension.
- `--list` prints video indexes, sizes, and paths. It works offline for local metadata. Magnets need peers to provide metadata but do not request video payloads in this mode.
- `--file INDEX` plays a single video. Use the index from the first column of `--list`, not the row number. Torrent indexes start at zero and may have gaps.
- Local media and direct media URLs bypass BitTorrent. There is no yt-dlp integration.
- `--headless` decodes without a display or sound. Unlike `--list`, this can download the entire playlist. Use `--file` to limit it to one video.

## Controls

| Key | Action |
| --- | --- |
| `Space` | Pause or resume |
| `Left` / `Right` | Seek backward / forward |
| `g` then `p` | Pick a video from the playlist |
| `F8` | Display the playlist |
| `<` / `>` | Previous / next video |
| `f` | Toggle fullscreen |
| `j` / `#` | Cycle subtitles / audio tracks |
| `t` | Toggle transfer rates, peer and seed counts, and buffered seconds |
| `q` | Close the session |

## Resuming playback

Quit with `q`, then reopen the same video or torrent. mpv's `watch_later` mechanism saves the start time on quit and selects the first unfinished playlist entry on reopen. `--file INDEX` limits playback to one entry. A magnet and the corresponding `.torrent` share the same video identity after metadata is available.

Only the position is requested from mpv, not a playback history. tormpv disables filename comments and keeps its watch-later files separate from the system player. `--no-resume` ignores existing positions and disables automatic saving on quit. `--headless` does neither automatic saving nor resuming. This does not restore downloaded pieces, recover a lost link or guarantee a checkpoint after a process crash.

| Platform | Watch-later directory |
| --- | --- |
| Linux | `${XDG_STATE_HOME:-$HOME/.local/state}/tormpv/watch_later` |
| Windows | `%LOCALAPPDATA%\tormpv\State\watch_later` |
| macOS | `~/Library/Application Support/tormpv/state/watch_later` |

## Buffering

Files start at zero priority. The active video's first piece gets an immediate deadline. The last piece gets a separate deadline because some containers store their index at the end. libmpv requests bytes through its [stream callback API](https://github.com/mpv-player/mpv/blob/master/include/mpv/stream_cb.h). Only verified pieces are served. Shared boundary pieces may contain bytes from adjacent files, which are trimmed before playback.

A sliding window targets about eight seconds of data at the reported bitrate. The byte target is clamped to 4–64 MiB and rounded to 2–128 pieces. This is in addition to mpv's own read-ahead target of 60 seconds, with a 128 MiB forward buffer budget. Seeking moves the priority window without restarting the torrent session.

Press `t` if playback stalls. A high peer count does not guarantee availability of the requested piece. If the buffer drains, pause to let it refill. There is no fixed deadline for finding metadata or receiving a missing piece. libtorrent can use new peers as they appear. Press `q` to stop waiting, or use `Ctrl+C` in a terminal.

## Storage and privacy

The read-ahead window is not a disk quota. Pieces stay in a private `${XDG_CACHE_HOME:-$HOME/.cache}/tormpv/session-*` directory until exit. Watching an entire video can require space for the whole file. Normal shutdown, including handled `SIGINT` and `SIGTERM`, closes the session and removes its directory. Crashes or `SIGKILL` may leave data behind. Remove only directories belonging to stopped sessions.

The cache may retain `dht.dat` (bootstrap node addresses, not torrent history) and `shaders/` (video output cache). On Windows the cache is under `%LOCALAPPDATA%\tormpv\Cache`; on macOS it is under `~/Library/Caches/tormpv`.

BitTorrent is not anonymous. Peers can see your IP address and downloaded pieces may be uploaded during playback. Use trusted sources and media you are authorized to download and share.
