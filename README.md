# hyprland-ggate

**Golden Gate 27** — a native C++ / OpenGL ES 3.0 Liquid Glass desktop shell plugin for **Hyprland**.

Includes a macOS-inspired top bar, physics-animated Liquid Glass dock, expandable Control Center, Notification Center & Calendar, desktop widgets, and a full native Settings UI — with zero Quickshell/Electron overhead.

## One-Command Install

```bash
curl -fsSL https://raw.githubusercontent.com/arta/hyprland-ggate/main/install.sh | bash
```

Or from a local clone:

```bash
git clone https://github.com/arta/hyprland-ggate.git
cd hyprland-ggate
./install.sh
```

### Safe by Design & Easy Rollback

- **Automatic backup**: `install.sh` backs up your existing `hyprland.conf` / `hyprland.lua` to `~/.local/state/hyprland-ggate/backups/` before adding a single marked include line.
- **Pause anytime** without uninstalling:
  ```bash
  ggate off
  ```
- **Uninstall completely** (leaves your original Hyprland setup untouched):
  ```bash
  ggate uninstall
  ```
  Pass `--restore-backup` to restore your exact pre-install `hyprland.conf` / `hyprland.lua`, or `--purge` to also remove `~/.config/goldengate`.

## Shortcuts & CLI

| Action | Shortcut | CLI |
|---|---|---|
| Open Settings | `SUPER + G` | `ggate settings` |
| Notification Center | `SUPER + N` | `ggate notifications` |
| Toggle Desktop Widgets | `SUPER + W` | `ggate widgets` |
| Reload Plugin | `SUPER + SHIFT + G` | `ggate reload` |
| Enable / Disable | — | `ggate on` / `ggate off` |

## Customizing Dock Apps

By default `hyprland-ggate` auto-detects installed apps on your system. To customize pinned apps, create `~/.config/goldengate/dock.conf` with one app per line:

```text
Name|IconPath|MatchClass|LaunchCommand
Firefox|/usr/share/icons/hicolor/scalable/apps/firefox.svg|firefox|firefox
Files|/home/user/.local/share/hyprland-ggate/icons/org.gnome.Nautilus.svg|nautilus|nautilus
```
