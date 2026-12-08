#!/usr/bin/env bash
# One-command safe installer for hyprland-ggate (Golden Gate 27 Liquid Glass shell)
# Supports both local checkout (./install.sh) and remote pipe (curl ... | bash).
set -euo pipefail

REPO_URL="${GGATE_REPO_URL:-https://github.com/callmearta/hyprland-ggate.git}"
LIB_DIR="$HOME/.local/lib/hyprland-ggate"
SHARE_DIR="$HOME/.local/share/hyprland-ggate"
BIN_DIR="$HOME/.local/bin"
STATE_DIR="$HOME/.local/state/hyprland-ggate"
HYPR_DIR="$HOME/.config/hypr"

info() { printf '  \033[36m•\033[0m %s\n' "$*"; }
ok()   { printf '  \033[32m✓\033[0m %s\n' "$*"; }
warn() { printf '  \033[33m!\033[0m %s\n' "$*"; }
die()  { printf '  \033[31m✗ %s\033[0m\n' "$*" >&2; exit 1; }

printf '\n\033[1m  Golden Gate 27 — Hyprland Liquid Glass Shell Installer\033[0m\n\n'

# 1. Resolve source tree (local checkout or remote clone)
SCRIPT_DIR=""
if [ -n "${BASH_SOURCE[0]:-}" ] && [ -f "${BASH_SOURCE[0]}" ]; then
    SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
fi

if [ -n "$SCRIPT_DIR" ] && [ -f "$SCRIPT_DIR/CMakeLists.txt" ] && [ -d "$SCRIPT_DIR/src" ]; then
    SRC_DIR="$SCRIPT_DIR"
else
    command -v git >/dev/null 2>&1 || die "git is required for remote install"
    SRC_DIR="$SHARE_DIR/src"
    mkdir -p "$SHARE_DIR"
    if [ -d "$SRC_DIR/.git" ]; then
        info "Updating existing source in $SRC_DIR..."
        git -C "$SRC_DIR" pull --ff-only
    else
        info "Cloning hyprland-ggate into $SRC_DIR..."
        git clone --depth 1 "$REPO_URL" "$SRC_DIR"
    fi
fi

# 2. Preflight dependency checks (no changes made if anything is missing)
missing=()
for cmd in cmake pkg-config hyprctl c++ python3; do
    command -v "$cmd" >/dev/null 2>&1 || missing+=("$cmd")
done
if [ "${#missing[@]}" -gt 0 ]; then
    die "Missing required tools: ${missing[*]}. Install them first and re-run."
fi

for pkg in hyprland libdrm libinput libudev pixman-1 wayland-server xkbcommon pangocairo cairo librsvg-2.0 libpng libjpeg pam glesv2 egl libsystemd; do
    if ! pkg-config --exists "$pkg" 2>/dev/null; then
        missing+=("$pkg")
    fi
done
if [ "${#missing[@]}" -gt 0 ]; then
    warn "Missing pkg-config development libraries: ${missing[*]}"
    echo "  Arch/CachyOS : sudo pacman -S --needed hyprland cmake ninja pkgconf cairo pango librsvg gdk-pixbuf2 libdrm libinput systemd-libs"
    echo "  Fedora       : sudo dnf install hyprland-devel cmake ninja-build pkgconf-pkg-config cairo-devel pango-devel librsvg2-devel gdk-pixbuf2-devel libdrm-devel libinput-devel systemd-devel"
    echo "  Ubuntu/Debian: sudo apt install cmake ninja-build pkg-config libcairo2-dev libpango1.0-dev librsvg2-dev libgdk-pixbuf-2.0-dev libdrm-dev libinput-dev libsystemd-dev"
    exit 1
fi

# 3. Build plugin
BUILD_DIR="$SRC_DIR/build"
info "Building libgoldengate.so..."
gen_args=()
command -v ninja >/dev/null 2>&1 && gen_args=(-G Ninja)
cmake --fresh "${gen_args[@]}" -B "$BUILD_DIR" -S "$SRC_DIR" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$BUILD_DIR" -j"$(nproc)"
[ -f "$BUILD_DIR/libgoldengate.so" ] || die "Build failed: libgoldengate.so not produced"
ok "Built libgoldengate.so"

# 4. Safe backup of user's Hyprland config before touching anything
TS="$(date +%Y%m%d-%H%M%S)"
BACKUP_DIR="$STATE_DIR/backups/$TS"
mkdir -p "$BACKUP_DIR" "$LIB_DIR" "$SHARE_DIR"/{wallpapers,icons} "$BIN_DIR" "$HYPR_DIR/config"

for f in "$HYPR_DIR/hyprland.conf" "$HYPR_DIR/hyprland.lua"; do
    if [ -f "$f" ]; then
        cp -a "$f" "$BACKUP_DIR/"
        ok "Backed up $(basename "$f") -> $BACKUP_DIR/"
    fi
done

# 5. Install binaries, assets, configs, and uninstaller
install -m 755 "$BUILD_DIR/libgoldengate.so" "$LIB_DIR/libgoldengate.so.tmp" && mv -f "$LIB_DIR/libgoldengate.so.tmp" "$LIB_DIR/libgoldengate.so"
if [ -f "$BUILD_DIR/libgoldengate-xrecord.so" ]; then
    install -m 755 "$BUILD_DIR/libgoldengate-xrecord.so" "$LIB_DIR/libgoldengate-xrecord.so.tmp" && mv -f "$LIB_DIR/libgoldengate-xrecord.so.tmp" "$LIB_DIR/libgoldengate-xrecord.so"
fi
install -m 755 "$SRC_DIR/bin/ggate" "$BIN_DIR/ggate"
ln -sf "$BIN_DIR/ggate" "$BIN_DIR/goldengate"
install -m 755 "$SRC_DIR/bin/goldengate-set-bg" "$BIN_DIR/goldengate-set-bg"
install -m 755 "$SRC_DIR/bin/goldengate-capture" "$BIN_DIR/goldengate-capture"
if [ -x "/opt/recordly/Recordly.AppImage" ] || [ -x "/usr/bin/recordly" ]; then
    install -m 755 "$SRC_DIR/bin/goldengate-recordly" "$BIN_DIR/recordly"
    mkdir -p "$HOME/.local/share/applications"
    cat > "$HOME/.local/share/applications/dev.recordly.app.desktop" << EOF
[Desktop Entry]
Name=Recordly
Comment=Screen recorder and editor with auto-zoom and cursor effects
Exec=$BIN_DIR/recordly %U
Icon=dev.recordly.app
Terminal=false
Type=Application
Categories=AudioVideo;Video;
StartupWMClass=Recordly
EOF
    if [ -f "$HOME/.local/share/applications/recordly.desktop" ] && grep -q "appimages/recordly" "$HOME/.local/share/applications/recordly.desktop"; then
        sed -i "s|^Exec=.*|Exec=$BIN_DIR/recordly %U|" "$HOME/.local/share/applications/recordly.desktop"
    fi
fi
install -m 755 "$SRC_DIR/uninstall.sh" "$SHARE_DIR/uninstall.sh"

cp -f "$SRC_DIR/assets/wallpapers/"* "$SHARE_DIR/wallpapers/"
cp -f "$SRC_DIR/assets/icons/"* "$SHARE_DIR/icons/"
cp -f "$SRC_DIR/config/hyprland-ggate.conf" "$HYPR_DIR/hyprland-ggate.conf"
cp -f "$SRC_DIR/config/hyprland-ggate.lua" "$HYPR_DIR/config/hyprland-ggate.lua"

mkdir -p "$HOME/.config/environment.d"
cat > "$HOME/.config/environment.d/zz-goldengate-perf.conf" << 'EOF'
GSK_RENDERER=gl
__EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/10_nvidia.json
VK_DRIVER_FILES=/usr/share/vulkan/icd.d/nvidia_icd.json
ELECTRON_OZONE_PLATFORM_HINT=auto
QT_QPA_PLATFORM=wayland;xcb
QT_QPA_PLATFORMTHEME=kde
QT_WAYLAND_DISABLE_WINDOWDECORATION=1
SDL_VIDEODRIVER=wayland
MOZ_ENABLE_WAYLAND=1
GTK_USE_PORTAL=0
NO_AT_BRIDGE=1
GTK_A11Y=none
GTK_MODULES=
UBUNTU_MENUPROXY=0
__GL_SYNC_DISPLAY_DEVICE=DP-1
__GL_SHADER_DISK_CACHE=1
__GL_SHADER_DISK_CACHE_SKIP_CLEANUP=1
__GL_SHADER_DISK_CACHE_SIZE=2147483648
__GL_THREADED_OPTIMIZATIONS=1
EOF

ok "Installed files to ~/.local/{lib,share,bin} and ~/.config/hypr/"

# 6. Activate if inside a live Hyprland session
if [ -n "${HYPRLAND_INSTANCE_SIGNATURE:-}" ]; then
    info "Live Hyprland session detected — activating Golden Gate 27..."
    "$BIN_DIR/ggate" on
else
    info "Not inside a live Hyprland session. Run 'ggate on' once Hyprland starts."
fi

printf '\n\033[32m  Done!\033[0m\n'
echo "  • Pause / disable anytime : ggate off"
echo "  • Complete rollback       : ggate uninstall"
echo "  • Open Settings           : SUPER + G  (or: ggate settings)"
echo
