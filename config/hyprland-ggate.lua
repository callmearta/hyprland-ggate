-- hyprland-ggate — Golden Gate 27 Liquid Glass shell integration
-- Safe to remove anytime with: ggate off  (or: ggate uninstall)

hl.env("ELECTRON_OZONE_PLATFORM_HINT", "auto")
hl.env("QT_QPA_PLATFORM", "wayland;xcb")
hl.env("GDK_BACKEND", "wayland,x11")
hl.env("NO_AT_BRIDGE", "1")
hl.env("GTK_A11Y", "none")

hl.bind("SUPER + G", hl.dsp.exec_cmd("ggate settings"))
hl.bind("SUPER + N", hl.dsp.exec_cmd("ggate notifications"))
hl.bind("SUPER + W", hl.dsp.exec_cmd("ggate widgets"))
hl.bind("SUPER + SHIFT + G", hl.dsp.exec_cmd("ggate reload"))

hl.on("hyprland.start", function()
    local home = os.getenv("HOME") or ""
    local f = io.open(home .. "/.config/goldengate/autostart", "r")
    if f then
        f:close()
        hl.exec_cmd(home .. "/.local/bin/ggate boot")
    end
end)
