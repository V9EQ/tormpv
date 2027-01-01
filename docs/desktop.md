# Desktop integration

Follow the [setup instructions](../README.md#setup) to build and install tormpv. If you want to preserve the current defaults, [record their desktop IDs](#optional-change-the-default) before installing.

## Browser and file manager

A per-user installation places the executable in `~/.local/bin`, `tormpv.desktop` in `~/.local/share/applications`, and the [SVG icon](../icons/tormpv.svg) in the `hicolor` theme. The desktop entry handles one source at a time. It does not add an empty launcher to the app menu. Check that your **desktop session** can find `tormpv` on its `PATH`.

Check the registered handlers for each source type:

```sh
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
