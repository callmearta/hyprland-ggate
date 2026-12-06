# hyprland-ggate

**Golden Gate 27** — a native C++ / OpenGL ES 3.0 Liquid Glass desktop shell plugin for **Hyprland**, with zero Quickshell or Electron overhead.

## Features

- **Top Bar & Global App Menu** — live D-Bus/GTK app menus, workspaces, clock, weather, and a theme-aware blurred black/white backdrop on workspaces with fullscreen/tiled apps.
- **Liquid Glass Dock** — physics hover magnification, drag-to-reorder persistence, running dots, Downloads, and Trash.
- **Window Pill Traffic Lights** — expandable Liquid Glass close/minimize/zoom pill with drag-to-move and native pointer cursor.
- **Control Center** — quick toggles and expandable Wi-Fi, Bluetooth, Sound, Display, Power Profile, Appearance, and Media controls.
- **Notification Center & Widgets** — native D-Bus notification daemon, live toasts, calendar, and desktop widgets.
- **Screenshot, Recording & Color Picker** — region/full capture, annotation editor, OCR, QR scanner, screen recording (`gpu-screen-recorder` / `wf-recorder` / Recordly), and HEX/RGB/HSL color picker.
- **Lock Screen & Power Menu** — native PAM lock screen with wallpaper, avatar, and power actions, plus a Liquid Glass power overlay.
- **Native Settings & Adaptive Ink** — live tuning for glass optics, dock, top bar, wallpapers, and automatic dark/light text contrast.

## Screenshots

![Desktop](docs/screenshots/desktop.png)

| Control Center | Notification Center |
|---|---|
| ![Control Center](docs/screenshots/control-center.png) | ![Notification Center](docs/screenshots/notifications.png) |

![Settings](docs/screenshots/settings.png)

## One-Command Install

```bash
curl -fsSL https://raw.githubusercontent.com/callmearta/hyprland-ggate/main/install.sh | bash
```

Or from a local clone:

```bash
git clone https://github.com/callmearta/hyprland-ggate.git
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
| Control Center | `SUPER + SHIFT + C` | `hyprctl dispatch goldengate:controlcenter` |
| Notification Center | `SUPER + N` | `ggate notifications` |
| Toggle Desktop Widgets | `SUPER + W` | `ggate widgets` |
| Lock Screen | `SUPER + L` | `ggate lock` |
| Power Menu | `SUPER + SHIFT + P` | `ggate power` |
| Screenshot / Edit | `Print` / `SHIFT + Print` | `ggate screenshot` |
| Record Screen | `SUPER + SHIFT + R` | `ggate record` |
| Color Picker | `SUPER + SHIFT + K` | `ggate colorpicker` |
| Reload Plugin | `SUPER + SHIFT + G` | `ggate reload` |
| Enable / Disable | — | `ggate on` / `ggate off` |

## Customizing Dock Apps

By default `hyprland-ggate` auto-detects installed apps on your system and persists any drag-to-reorder changes to `~/.config/goldengate/dock.conf`:

```text
Name|IconPath|MatchClass|LaunchCommand
Firefox|/usr/share/icons/hicolor/scalable/apps/firefox.svg|firefox|firefox
Files|/home/user/.local/share/hyprland-ggate/icons/org.gnome.Nautilus.svg|nautilus|nautilus
```

## Credits

- **WacOS / Serpantinum**: Liquid Glass refraction fragment shader foundation (`shaders/liquid_glass.frag`), adapted and tuned for Golden Gate 27 in `gen_shader.py`.
