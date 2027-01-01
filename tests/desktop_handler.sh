#!/bin/sh
# Verify desktop argument handling without running a real BitTorrent client.
set -eu
gio=$1
entry=$2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Only the stub is on the launcher's PATH. A URI must reach it as one argument.
printf '%s\n' '#!/bin/sh' 'printf "%s\n" "$@" > "$CAPTURE"' > "$work/tormpv"
chmod 700 "$work/tormpv"

check_launch() {
    rm -f "$work/actual"
    printf '%s\n' -- "$2" > "$work/expected"
    PATH="$work" CAPTURE="$work/actual" "$gio" launch "$entry" "$1"
    # GIO returns as soon as the application is spawned.
    for attempt in 1 2 3 4 5 6 7 8 9 10; do
        if cmp -s "$work/expected" "$work/actual"; then
            return 0
        fi
        sleep 0.1
    done
    diff -u "$work/expected" "$work/actual"
}

grep -q '^MimeType=.*x-scheme-handler/magnet;' "$entry"
grep -q '^MimeType=.*application/x-bittorrent;' "$entry"
uri='magnet:?xt=urn:btih:fixture&dn=one%20two%25&tr=https%3A%2F%2Ftracker.invalid%2Fa%3Fx%3D1%26y%3D2'
check_launch "$uri" "$uri"
check_launch 'file:///tmp/Season%201%20%26%202.torrent' '/tmp/Season 1 & 2.torrent'
