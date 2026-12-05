#!/usr/bin/env bash
# Cleanly uninstall hyprland-ggate and restore the user's Hyprland setup.
set -uo pipefail

LIB_DIR="$HOME/.local/lib/hyprland-ggate"
SHARE_DIR="$HOME/.local/share/hyprland-ggate"
BIN_DIR="$HOME/.local/bin"
STATE_DIR="$HOME/.local/state/hyprland-ggate"
HYPR_DIR="$HOME/.config/hypr"

PURGE=false
RESTORE_BACKUP=false
for arg in "$@"; do
    case "$arg" in
        --purge) PURGE=true ;;
        --restore-backup) RESTORE_BACKUP=true ;;
    esac
done

info() { printf '  \033[36m•\033[0m %s\n' "$*"; }
ok()   { printf '  \033[32m✓\033[0m %s\n' "$*"; }

# 1. Unload plugin if running
if command -v hyprctl >/dev/null 2>&1 && hyprctl plugin list 2>/dev/null | grep -q "goldengate"; then
    if [ -f "$STATE_DIR/loaded-plugin" ]; then
        cur=$(cat "$STATE_DIR/loaded-plugin" 2>/dev/null || true)
        [ -n "$cur" ] && hyprctl plugin unload "$cur" >/dev/null 2>&1 || true
    fi
    for p in "$LIB_DIR"/goldengate-*.so; do
        [ -e "$p" ] && hyprctl plugin unload "$p" >/dev/null 2>&1 || true
    done
    ok "Unloaded goldengate plugin"
fi

# 2. Stop only ggate-managed wallpaper process
if [ -f "$STATE_DIR/bg.pid" ]; then
    pid=$(cat "$STATE_DIR/bg.pid" 2>/dev/null || true)
    [ -n "$pid" ] && kill "$pid" 2>/dev/null || true
    rm -f "$STATE_DIR/bg.pid"
fi

# 3. Clean Hyprland config (or restore exact pre-install backup)
if [ "$RESTORE_BACKUP" = true ] && [ -d "$STATE_DIR/backups" ]; then
    latest=$(ls -1t "$STATE_DIR/backups" 2>/dev/null | head -n1 || true)
    if [ -n "$latest" ]; then
        for f in hyprland.conf hyprland.lua; do
            if [ -f "$STATE_DIR/backups/$latest/$f" ]; then
                cp -a "$STATE_DIR/backups/$latest/$f" "$HYPR_DIR/$f"
                ok "Restored $f from backup ($latest)"
            fi
        done
    fi
else
    for f in "$HYPR_DIR/hyprland.conf" "$HYPR_DIR/hyprland.lua"; do
        if [ -f "$f" ]; then
            grep -vF -- "-- HYPRLAND-GGATE" "$f" | grep -vF -- "# HYPRLAND-GGATE" > "$f.tmp" && mv "$f.tmp" "$f"
        fi
    done
    ok "Removed hyprland-ggate lines from Hyprland config"
fi

# 4. Remove installed files
rm -f "$BIN_DIR/ggate" "$BIN_DIR/goldengate" "$BIN_DIR/goldengate-set-bg"
rm -f "$HYPR_DIR/hyprland-ggate.conf" "$HYPR_DIR/config/hyprland-ggate.lua"
rm -rf "$LIB_DIR" "$SHARE_DIR"
rm -f "$HOME/.config/goldengate/autostart"

if [ "$PURGE" = true ]; then
    rm -rf "$HOME/.config/goldengate" "$STATE_DIR"
    ok "Purged settings and backups"
fi

command -v hyprctl >/dev/null 2>&1 && hyprctl reload >/dev/null 2>&1 || true
ok "hyprland-ggate uninstalled cleanly."
