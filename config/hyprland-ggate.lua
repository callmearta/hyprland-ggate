-- hyprland-ggate — Golden Gate 27 Liquid Glass shell integration
-- Safe to remove anytime with: ggate off  (or: ggate uninstall)

hl.config({
    general = {
        border_size = 0,
        gaps_in = 6,
        gaps_out = 10,
        float_gaps = 8,
        resize_on_border = true,
        snap = {
            enabled = true,
            window_gap = 6,
            monitor_gap = 8,
            respect_gaps = true,
        },
    },
    decoration = {
        rounding = 16,
        rounding_power = 2.0,
        active_opacity = 1.0,
        inactive_opacity = 1.0,
        dim_inactive = false,
        blur = {
            enabled = false,
        },
        shadow = {
            enabled = true,
            range = 44,
            render_power = 3,
            sharp = false,
            scale = 0.985,
            offset = { 0, 12 },
            color = "rgba(0000004a)",
            color_inactive = "rgba(00000022)",
        },
    },
})

hl.env("XCURSOR_THEME", "MacTahoe")
hl.env("XCURSOR_SIZE", "24")
hl.env("HYPRCURSOR_THEME", "MacTahoe")
hl.env("HYPRCURSOR_SIZE", "24")
hl.env("GSK_RENDERER", "ngl")
hl.env("__EGL_VENDOR_LIBRARY_FILENAMES", "/usr/share/glvnd/egl_vendor.d/10_nvidia.json")
hl.env("VK_DRIVER_FILES", "/usr/share/vulkan/icd.d/nvidia_icd.json")
hl.env("ELECTRON_OZONE_PLATFORM_HINT", "auto")
hl.env("QT_QPA_PLATFORM", "wayland;xcb")
hl.env("QT_QPA_PLATFORMTHEME", "kde")
hl.env("QT_WAYLAND_DISABLE_WINDOWDECORATION", "1")
hl.env("SDL_VIDEODRIVER", "wayland")
hl.env("MOZ_ENABLE_WAYLAND", "1")
hl.env("NO_AT_BRIDGE", "1")
hl.env("GTK_A11Y", "none")
hl.env("GTK_USE_PORTAL", "0")
hl.env("GTK_MODULES", "")
hl.env("UBUNTU_MENUPROXY", "0")
hl.env("__GL_SYNC_DISPLAY_DEVICE", "DP-1")
hl.env("__GL_SHADER_DISK_CACHE", "1")
hl.env("__GL_SHADER_DISK_CACHE_SKIP_CLEANUP", "1")
hl.env("__GL_SHADER_DISK_CACHE_SIZE", "2147483648")
hl.env("__GL_THREADED_OPTIMIZATIONS", "1")

-- Load GoldenGate plugin directly in-process before first frame
do
    local home = os.getenv("HOME") or ""
    local auto = io.open(home .. "/.config/goldengate/autostart", "r")
    if auto then
        auto:close()
        local so = home .. "/.local/lib/hyprland-ggate/libgoldengate.so"
        local f = io.open(so, "r")
        if f then
            f:close()
            pcall(hl.plugin.load, so)
        end
    end
end

-- Keybinds (direct in-process Lua callbacks — zero subprocess latency)
hl.bind("SUPER + G", function() if hl.plugin.goldengate then hl.plugin.goldengate.settings() end end)
hl.bind("SUPER + comma", function() if hl.plugin.goldengate then hl.plugin.goldengate.settings() end end)
hl.bind("SUPER + SHIFT + C", function() if hl.plugin.goldengate then hl.plugin.goldengate.controlcenter() end end)
hl.bind("SUPER + N", function() if hl.plugin.goldengate then hl.plugin.goldengate.notifications() end end)
hl.bind("SUPER + SHIFT + N", function() if hl.plugin.goldengate then hl.plugin.goldengate.notifications() end end)
hl.bind("SUPER + W", function() if hl.plugin.goldengate then hl.plugin.goldengate.widgets() end end)
hl.bind("SUPER + SHIFT + W", function() if hl.plugin.goldengate then hl.plugin.goldengate.widgets() end end)
hl.bind("SUPER + SHIFT + G", hl.dsp.exec_cmd("ggate reload"))
hl.bind("SUPER + L", function() if hl.plugin.goldengate then hl.plugin.goldengate.lock() end end, { locked = true })
hl.bind("XF86PowerOff", function() if hl.plugin.goldengate then hl.plugin.goldengate.lock() end end, { locked = true })
hl.bind("SUPER + SHIFT + P", function() if hl.plugin.goldengate then hl.plugin.goldengate.powermenu() end end)

hl.bind("Print", function() if hl.plugin.goldengate then hl.plugin.goldengate.screenshot() end end, { locked = true })
hl.bind("SHIFT + Print", function() if hl.plugin.goldengate then hl.plugin.goldengate.screenshot("edit") end end, { locked = true })
hl.bind("SUPER + Print", hl.dsp.exec_cmd("goldengate-capture --full"), { locked = true })
hl.bind("SUPER + SHIFT + Print", hl.dsp.exec_cmd("goldengate-capture --full --edit"), { locked = true })
hl.bind("SUPER + SHIFT + R", function() if hl.plugin.goldengate then hl.plugin.goldengate.record() end end, { locked = true })
hl.bind("SUPER + SHIFT + K", function() if hl.plugin.goldengate then hl.plugin.goldengate.colorpicker() end end, { locked = true })

hl.on("hyprland.start", function()
    local home = os.getenv("HOME") or ""
    hl.exec_cmd("sh -c 'systemctl --user unset-environment GTK_MODULES GDK_BACKEND; dbus-update-activation-environment --systemd WAYLAND_DISPLAY DISPLAY XDG_CURRENT_DESKTOP XDG_SESSION_TYPE XDG_SESSION_DESKTOP NO_AT_BRIDGE GTK_A11Y GTK_USE_PORTAL ELECTRON_OZONE_PLATFORM_HINT QT_QPA_PLATFORM QT_QPA_PLATFORMTHEME QT_WAYLAND_DISABLE_WINDOWDECORATION GSK_RENDERER __GL_SHADER_DISK_CACHE __GL_SHADER_DISK_CACHE_SKIP_CLEANUP __GL_SHADER_DISK_CACHE_SIZE __GL_THREADED_OPTIMIZATIONS'")
    hl.exec_cmd("hyprctl setcursor MacTahoe 24")
    local f = io.open(home .. "/.config/goldengate/autostart", "r")
    if f then
        f:close()
        hl.exec_cmd(home .. "/.local/bin/ggate boot-bg")
        hl.exec_cmd("sh -c '(sleep 2; nice -n 15 nautilus --gapplication-service >/dev/null 2>&1 &)'")
        hl.exec_cmd("sh -c 'command -v ghostty >/dev/null && ! pgrep -x ghostty >/dev/null && ghostty --gtk-single-instance=true --initial-window=false >/dev/null 2>&1 &'")
    end
end)
