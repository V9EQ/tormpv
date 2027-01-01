# Desktop integration

Follow the [setup instructions](../README.md#setup) to build and install tormpv. If you want to preserve the current defaults, [record their desktop IDs](#optional-change-the-default) before installing.

## Browser and file manager

A per-user installation puts `tormpv` and its `tormpv-open` launcher in `~/.local/bin`, `tormpv.desktop` in `~/.local/share/applications`, and the [SVG icon](../icons/tormpv.svg) in the `hicolor` theme. Check that your **desktop session** includes `~/.local/bin` on its `PATH`.

Launching from the app menu opens a file picker using KDialog or, if unavailable, Zenity. Opening a magnet link or a downloaded torrent bypasses the picker and does not require either utility.

Check the registered handlers for each source type:

```sh
gio mime x-scheme-handler/magnet
gio mime application/x-bittorrent
```

Choose **tormpv** in the browser's external application prompt or the file manager's **Open With** menu. If the browser asks for an executable, select `~/.local/bin/tormpv`. Some browsers remember a separate protocol preference. Reset it if the old client still opens.

### Missing icon or menu entry

If `rsvg-convert` is available at configure time, the build also generates PNG icons for desktops without SVG support. To refresh a stale icon cache after a per-user installation, run the commands available on your system:

```sh
gtk-update-icon-cache -f -t "$HOME/.local/share/icons/hicolor"
kbuildsycoca6 --noincremental  # KDE Plasma 6
```

Reopen the player. If a pinned shortcut still shows an old icon, unpin it and pin the installed menu entry instead.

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
rm -f "$HOME/.local/bin/tormpv" "$HOME/.local/bin/tormpv-open" \
  "$HOME/.local/share/applications/tormpv.desktop" \
  "$HOME/.local/share/icons/hicolor/scalable/apps/tormpv.svg"
for size in 32 48 128 256; do
  rm -f "$HOME/.local/share/icons/hicolor/${size}x${size}/apps/tormpv.png"
done
update-desktop-database "$HOME/.local/share/applications"
```
