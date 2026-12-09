#define WLR_USE_UNSTABLE

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/devices/IKeyboard.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/keybinds/Manager.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
extern "C" {
#include <lua.h>
}
#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon.h>

#include "LiquidGlassEngine.hpp"
#include "CairoTex.hpp"
#include "SystemState.hpp"
#include "ShellOverlay.hpp"
#include "WindowDeco.hpp"
#include "CursorShm.hpp"
#include "MainLoopDispatch.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <sys/mman.h>
#include <thread>
#include <time.h>
#include <unistd.h>
#include <unordered_set>

static HANDLE PHANDLE = nullptr;
static CHyprSignalListener g_renderPreListener;
static CHyprSignalListener g_renderStageListener;
static CHyprSignalListener g_mouseMoveListener;
static CHyprSignalListener g_mouseBtnListener;
static CHyprSignalListener g_mouseAxisListener;
static CHyprSignalListener g_kbLayoutListener;
static CHyprSignalListener g_keyListener;
static CHyprSignalListener g_windowOpenListener;

static GGCursorShm* g_cursorShm = nullptr;
static int g_cursorShmFd = -1;
static std::unordered_set<uint32_t> g_swallowedKeys;
static std::chrono::steady_clock::time_point g_pluginStartTime{};
static std::string g_lastKbLayoutName;
static int g_lastCaps = -1;
static int g_lastNum = -1;

static double cursorShmScale() {
    if (auto m = Desktop::focusState()->monitor()) {
        return m->m_scale > 0.0 ? m->m_scale : 1.0;
    }
    return 1.0;
}

static uint64_t cursorShmNowMs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
}

static void cursorShmInit() {
    char path[128];
    gg_cursor_shm_path(path, sizeof(path));
    int fd = open(path, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0) return;
    if (ftruncate(fd, sizeof(GGCursorShm)) != 0) {
        close(fd);
        return;
    }
    void* ptr = mmap(nullptr, sizeof(GGCursorShm), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (ptr == MAP_FAILED) {
        close(fd);
        return;
    }
    g_cursorShmFd = fd;
    g_cursorShm = static_cast<GGCursorShm*>(ptr);
    std::memset(g_cursorShm, 0, sizeof(GGCursorShm));
    Vector2D pos = g_pInputManager ? g_pInputManager->getMouseCoordsInternal() : Vector2D{0, 0};
    double scale = cursorShmScale();
    int32_t sx = static_cast<int32_t>(std::llround(pos.x * scale));
    int32_t sy = static_cast<int32_t>(std::llround(pos.y * scale));
    __atomic_store_n(&g_cursorShm->cur_x, sx, __ATOMIC_RELAXED);
    __atomic_store_n(&g_cursorShm->cur_y, sy, __ATOMIC_RELAXED);
    __atomic_store_n(&g_cursorShm->write_seq, 0ull, __ATOMIC_RELAXED);
    __atomic_store_n(&g_cursorShm->version, GG_CURSOR_SHM_VERSION, __ATOMIC_RELAXED);
    __atomic_store_n(&g_cursorShm->magic, GG_CURSOR_SHM_MAGIC, __ATOMIC_RELEASE);
}

static void cursorShmPush(uint8_t type, uint8_t button, double lx, double ly) {
    if (!g_cursorShm) return;
    double scale = cursorShmScale();
    long long rx = std::llround(lx * scale);
    long long ry = std::llround(ly * scale);
    int16_t sx = static_cast<int16_t>(std::clamp(rx, -32768LL, 32767LL));
    int16_t sy = static_cast<int16_t>(std::clamp(ry, -32768LL, 32767LL));
    __atomic_store_n(&g_cursorShm->cur_x, static_cast<int32_t>(sx), __ATOMIC_RELAXED);
    __atomic_store_n(&g_cursorShm->cur_y, static_cast<int32_t>(sy), __ATOMIC_RELAXED);
    uint64_t seq = __atomic_load_n(&g_cursorShm->write_seq, __ATOMIC_RELAXED);
    GGCursorEvent& ev = g_cursorShm->ring[seq & GG_CURSOR_RING_MASK];
    ev.type = type;
    ev.button = button;
    ev.x = sx;
    ev.y = sy;
    ev.pad = 0;
    ev.time_ms = cursorShmNowMs();
    __atomic_store_n(&g_cursorShm->write_seq, seq + 1ull, __ATOMIC_RELEASE);
}

static void cursorShmDestroy() {
    if (g_cursorShm) {
        munmap(g_cursorShm, sizeof(GGCursorShm));
        g_cursorShm = nullptr;
    }
    if (g_cursorShmFd >= 0) {
        close(g_cursorShmFd);
        g_cursorShmFd = -1;
    }
}

static bool isPureModifierKey(uint32_t kc) {
    return kc == KEY_LEFTSHIFT || kc == KEY_RIGHTSHIFT ||
           kc == KEY_LEFTCTRL || kc == KEY_RIGHTCTRL ||
           kc == KEY_LEFTALT || kc == KEY_RIGHTALT ||
           kc == KEY_LEFTMETA || kc == KEY_RIGHTMETA ||
           kc == KEY_CAPSLOCK || kc == KEY_NUMLOCK || kc == KEY_SCROLLLOCK;
}

static int luaSettings(lua_State*) {
    g_shellOverlay.toggleSettings();
    if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
    return 0;
}
static int luaControlCenter(lua_State*) {
    g_shellOverlay.toggleControlCenter();
    if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
    return 0;
}
static int luaNotifications(lua_State*) {
    g_shellOverlay.toggleNotifPanel();
    if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
    return 0;
}
static int luaAppleMenu(lua_State*) {
    g_shellOverlay.toggleAppleMenu();
    if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
    return 0;
}
static int luaWidgets(lua_State*) {
    g_shellOverlay.toggleWidgets();
    if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
    return 0;
}
static int luaReloadConfig(lua_State*) {
    g_shellOverlay.reloadConfig();
    if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
    return 0;
}
static int luaLock(lua_State*) {
    g_shellOverlay.lockScreen();
    return 0;
}
static int luaPowerMenu(lua_State*) {
    g_shellOverlay.togglePowerMenu();
    if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
    return 0;
}
static int luaScreenshot(lua_State* L) {
    ECaptureStartMode mode = ECaptureStartMode::Default;
    if (L && lua_gettop(L) >= 1 && lua_isstring(L, 1)) {
        const char* s = lua_tostring(L, 1);
        std::string arg = s ? s : "";
        if (arg == "edit") mode = ECaptureStartMode::PhotoEdit;
        else if (arg == "video") mode = ECaptureStartMode::Video;
        else if (arg == "colorpicker") mode = ECaptureStartMode::ColorPicker;
    }
    g_shellOverlay.openCapture(mode);
    if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
    return 0;
}
static int luaRecordly(lua_State*) {
    CSystemState::spawnDetached(CSystemState::homeDir() + "/.local/bin/goldengate-capture --recordly");
    return 0;
}
static int luaRecord(lua_State*) {
    g_shellOverlay.toggleRecord();
    if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
    return 0;
}
static int luaColorPicker(lua_State*) {
    g_shellOverlay.openCapture(ECaptureStartMode::ColorPicker);
    if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
    return 0;
}

static void resetInputState() {
    std::ofstream f("/tmp/ggate-kb-state.txt", std::ios::trunc);
    if (Keybinds::mgr()) {
        const auto& st = Keybinds::mgr()->inputState();
        f << "BEFORE inputState.pressed (" << st.pressed().size() << "):\n";
        for (const auto& p : st.pressed()) {
            f << "  code=" << p.key.code << " sym=" << p.key.sym
              << " fwd=" << p.forwarded << " mods=" << static_cast<uint32_t>(p.modifiersAtPress) << "\n";
        }
        f << "BEFORE inputState.heldKeys (" << st.heldKeys().size() << "):\n";
        for (const auto& h : st.heldKeys()) {
            f << "  code=" << h.code << " sym=" << h.sym << "\n";
        }
    }
    if (g_pInputManager) {
        f << "BEFORE keyboards (" << g_pInputManager->m_keyboards.size() << "):\n";
        for (const auto& k : g_pInputManager->m_keyboards) {
            if (!k) continue;
            f << "  kb=" << k->m_deviceName << " active=" << k->m_active
              << " mods(dep=" << k->m_modifiersState.depressed
              << ",lat=" << k->m_modifiersState.latched
              << ",lck=" << k->m_modifiersState.locked
              << ",grp=" << k->m_modifiersState.group << ")"
              << " getMods=" << static_cast<uint32_t>(k->getModifiers()) << " pressed=";
            for (uint32_t kc = 1; kc < 256; ++kc) {
                if (k->getPressed(kc)) f << kc << ",";
            }
            f << "\n";
        }
    }

    g_swallowedKeys.clear();
    if (Keybinds::mgr()) Keybinds::mgr()->inputState().clear();
    if (g_pInputManager) {
        for (const auto& k : g_pInputManager->m_keyboards) {
            if (!k) continue;
            std::vector<uint32_t> down;
            for (uint32_t kc = 1; kc < 256; ++kc) {
                if (k->getPressed(kc)) down.push_back(kc);
            }
            for (uint32_t kc : down) {
                IKeyboard::SKeyEvent ev{0, kc, true, WL_KEYBOARD_KEY_STATE_RELEASED};
                g_pInputManager->onKeyboardKey(ev, k);
            }
            if (k->m_modifiersState.depressed != 0 || k->m_modifiersState.latched != 0) {
                k->updateModifiers(0, 0, k->m_modifiersState.locked, k->m_activeLayout);
                k->updateModifiersState();
            }
        }
    }
    if (Keybinds::mgr()) Keybinds::mgr()->inputState().clear();

    if (Keybinds::mgr()) {
        f << "AFTER inputState.pressed=" << Keybinds::mgr()->inputState().pressed().size() << "\n";
    }
    if (g_pInputManager) {
        for (const auto& k : g_pInputManager->m_keyboards) {
            if (!k) continue;
            std::vector<uint32_t> still;
            for (uint32_t kc = 1; kc < 256; ++kc) {
                if (k->getPressed(kc)) still.push_back(kc);
            }
            if (!still.empty() || k->m_modifiersState.depressed != 0 || k->m_modifiersState.latched != 0) {
                f << "AFTER STILL: kb=" << k->m_deviceName << " dep=" << k->m_modifiersState.depressed
                  << " lat=" << k->m_modifiersState.latched << " pressed_cnt=" << still.size() << "\n";
            }
        }
    }
}

static int luaResetInput(lua_State*) {
    resetInputState();
    return 0;
}

static void handleVolumeAction(const std::string& arg) {
    if (arg == "up" || arg == "+5%") {
        CSystemState::spawnDetached("wpctl set-volume -l 1.0 @DEFAULT_AUDIO_SINK@ 5%+");
    } else if (arg == "down" || arg == "-5%") {
        CSystemState::spawnDetached("wpctl set-volume @DEFAULT_AUDIO_SINK@ 5%-");
    } else if (arg == "mute") {
        CSystemState::spawnDetached("wpctl set-mute @DEFAULT_AUDIO_SINK@ toggle");
    } else if (arg == "mic-mute" || arg == "mic") {
        CSystemState::spawnDetached("wpctl set-mute @DEFAULT_AUDIO_SOURCE@ toggle");
    } else if (!arg.empty()) {
        CSystemState::spawnDetached("wpctl set-volume -l 1.0 @DEFAULT_AUDIO_SINK@ " + arg);
    }
}

static void handleBrightnessAction(const std::string& arg) {
    if (arg == "up" || arg == "+5%") {
        CSystemState::spawnDetached("brightnessctl set +5%");
    } else if (arg == "down" || arg == "-5%") {
        CSystemState::spawnDetached("brightnessctl set 5%-");
    } else if (!arg.empty()) {
        CSystemState::spawnDetached("brightnessctl set " + arg);
    }
    std::thread([]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        g_sysState.checkBrightnessNow(true);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        g_sysState.checkBrightnessNow(true);
    }).detach();
}

static void handleOsdAction(const std::string& arg) {
    auto snap = g_sysState.snapshot();
    if (arg == "volume") {
        g_shellOverlay.m_osd.showVolume(snap.volumePct, snap.muted);
    } else if (arg == "brightness") {
        g_sysState.checkBrightnessNow(false);
        g_shellOverlay.m_osd.showBrightness(g_sysState.snapshot().brightnessPct);
    } else if (arg == "mic") {
        g_shellOverlay.m_osd.showMic(snap.micMuted);
    } else if (arg == "layout") {
        g_shellOverlay.m_osd.showLayout(snap.kbLayout, g_lastKbLayoutName);
    } else if (arg.rfind("text ", 0) == 0) {
        g_shellOverlay.m_osd.showCustom(28, arg.substr(5), true);
    } else if (!arg.empty()) {
        g_shellOverlay.m_osd.showCustom(28, arg, true);
    }
    if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
}

static int luaVolume(lua_State* L) {
    std::string arg = (L && lua_gettop(L) >= 1 && lua_isstring(L, 1)) ? lua_tostring(L, 1) : "";
    handleVolumeAction(arg);
    return 0;
}

static int luaBrightness(lua_State* L) {
    std::string arg = (L && lua_gettop(L) >= 1 && lua_isstring(L, 1)) ? lua_tostring(L, 1) : "";
    handleBrightnessAction(arg);
    return 0;
}

static int luaOsd(lua_State* L) {
    std::string arg = (L && lua_gettop(L) >= 1 && lua_isstring(L, 1)) ? lua_tostring(L, 1) : "";
    handleOsdAction(arg);
    return 0;
}

APICALL EXPORT std::string PLUGIN_API_VERSION() {
    return HYPRLAND_API_VERSION;
}

APICALL EXPORT PLUGIN_DESCRIPTION_INFO PLUGIN_INIT(HANDLE handle) {
    PHANDLE = handle;
    const std::string HASH = __hyprland_api_get_hash();
    const std::string CLIENT_HASH = __hyprland_api_get_client_hash();
    if (HASH != CLIENT_HASH) {
        HyprlandAPI::addNotification(PHANDLE, "[goldengate] Hyprland ABI mismatch", CHyprColor{1.0, 0.2, 0.2, 1.0}, 5000);
        throw std::runtime_error("[goldengate] Version mismatch");
    }

    g_pluginStartTime = std::chrono::steady_clock::now();
    initMainLoopDispatch();
    g_sysState.start();
    g_shellOverlay.init();
    cursorShmInit();
    CGoldenGateDeco::attachToAllWindows(PHANDLE);
    g_windowOpenListener = Event::bus()->m_events.window.open.listen([](PHLWINDOW w) {
        CGoldenGateDeco::attachToWindow(PHANDLE, w);
    });

    g_renderPreListener = Event::bus()->m_events.render.pre.listen([](PHLMONITOR mon) {
        g_shellOverlay.tickAnimations(mon);
        CGoldenGateDeco::tickAll(g_shellOverlay.lastDt());
    });

    g_renderStageListener = Event::bus()->m_events.render.stage.listen([](Event::SRenderStageEvent e) {
        if (e.stage == RENDER_POST_WINDOWS && e.context.has_value()) {
            Render::IHyprRenderer::addPassElement(e.context->get(), makeUnique<CShellPassElement>());
        } else if (e.stage == RENDER_POST && (g_shellOverlay.isAnimating() || CGoldenGateDeco::isAnyAnimating())) {
            auto mon = e.monitor ? e.monitor : Desktop::focusState()->monitor();
            if (mon) g_pHyprRenderer->damageMonitor(mon);
        }
    });

    g_mouseMoveListener = Event::bus()->m_events.input.mouse.move.listen([](Vector2D pos, Event::SCallbackInfo&) {
        cursorShmPush(GG_CUR_EV_MOVE, 0, pos.x, pos.y);
        g_shellOverlay.onMouseMove(pos);
        CGoldenGateDeco::onMouseMoveAll(pos, g_shellOverlay.isModalOpen());
    });
    g_mouseBtnListener = Event::bus()->m_events.input.mouse.button.listen([](IPointer::SButtonEvent ev, Event::SCallbackInfo& info) {
        uint8_t xbtn = 0;
        if (ev.button == BTN_LEFT) xbtn = 1;
        else if (ev.button == BTN_MIDDLE) xbtn = 2;
        else if (ev.button == BTN_RIGHT) xbtn = 3;
        if (xbtn != 0) {
            Vector2D pos = g_pInputManager ? g_pInputManager->getMouseCoordsInternal() : Vector2D{0, 0};
            cursorShmPush(ev.state == WL_POINTER_BUTTON_STATE_PRESSED ? GG_CUR_EV_BTN_DOWN : GG_CUR_EV_BTN_UP, xbtn, pos.x, pos.y);
        }
        g_shellOverlay.onMouseButton(info, ev);
        if (!info.cancelled && !g_shellOverlay.isModalOpen()) {
            CGoldenGateDeco::onMouseButtonAll(info, ev);
        }
    });
    g_mouseAxisListener = Event::bus()->m_events.input.mouse.axis.listen([](IPointer::SAxisEvent ev, Event::SCallbackInfo& info) {
        g_shellOverlay.onMouseAxis(info, ev);
    });
    g_kbLayoutListener = Event::bus()->m_events.input.keyboard.layout.listen([](SP<IKeyboard>, const std::string& name) {
        g_sysState.setKbLayout(name);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - g_pluginStartTime).count();
        if (ms > 1500 && name != g_lastKbLayoutName) {
            g_shellOverlay.m_osd.showLayout(g_sysState.snapshot().kbLayout, name);
            if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
        }
        g_lastKbLayoutName = name;
    });
    g_keyListener = Event::bus()->m_events.input.keyboard.key.listen([](IKeyboard::SKeyEvent ev, Event::SCallbackInfo& info) {
        if (ev.state == WL_KEYBOARD_KEY_STATE_RELEASED) {
            if (g_swallowedKeys.erase(ev.keycode) > 0) {
                info.cancelled = true;
            }
            return;
        }
        if (ev.state != WL_KEYBOARD_KEY_STATE_PRESSED) return;

        if (ev.keycode == KEY_BRIGHTNESSUP || ev.keycode == KEY_BRIGHTNESSDOWN) {
            std::thread([]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                g_sysState.checkBrightnessNow(true);
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                g_sysState.checkBrightnessNow(true);
            }).detach();
        } else if ((ev.keycode == KEY_CAPSLOCK || ev.keycode == KEY_NUMLOCK) && g_pEventLoopManager) {
            uint32_t kc = ev.keycode;
            g_pEventLoopManager->doLater([kc]() {
                SP<IKeyboard> kb;
                if (g_pInputManager && !g_pInputManager->m_keyboards.empty()) {
                    for (const auto& k : g_pInputManager->m_keyboards) {
                        if (k && k->m_active && !k->isVirtual()) { kb = k; break; }
                    }
                    if (!kb) kb = g_pInputManager->m_keyboards.front();
                }
                if (!kb || !kb->m_xkbState) return;
                if (kc == KEY_CAPSLOCK) {
                    int on = xkb_state_mod_name_is_active(kb->m_xkbState, XKB_MOD_NAME_CAPS, XKB_STATE_MODS_LOCKED) > 0 ? 1 : 0;
                    if (g_lastCaps != on) {
                        g_lastCaps = on;
                        g_shellOverlay.m_osd.showLockKey(true, on != 0);
                        if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
                    }
                } else {
                    int on = xkb_state_mod_name_is_active(kb->m_xkbState, XKB_MOD_NAME_NUM, XKB_STATE_MODS_LOCKED) > 0 ? 1 : 0;
                    if (g_lastNum != on) {
                        g_lastNum = on;
                        g_shellOverlay.m_osd.showLockKey(false, on != 0);
                        if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
                    }
                }
            });
        }

        const bool locked = g_shellOverlay.m_lockScreen.isLocked();
        const bool pwrOpen = g_shellOverlay.m_powerMenu.isOpen();
        const bool capOpen = g_shellOverlay.m_capture.isOpen();
        const bool setSearch = g_shellOverlay.m_settings.isSearchFocused();
        if (!locked && !pwrOpen && !capOpen && !setSearch) return;

        if (isPureModifierKey(ev.keycode)) return;

        SP<IKeyboard> kb;
        if (g_pInputManager && !g_pInputManager->m_keyboards.empty()) {
            for (const auto& k : g_pInputManager->m_keyboards) {
                if (k && k->m_active && !k->isVirtual()) { kb = k; break; }
            }
            if (!kb) {
                for (const auto& k : g_pInputManager->m_keyboards) {
                    if (k && k->m_active) { kb = k; break; }
                }
            }
            if (!kb) kb = g_pInputManager->m_keyboards.front();
        }

        uint32_t sym = XKB_KEY_NoSymbol;
        std::string utf8;
        bool ctrl = false, super = false, caps = false, alt = false;
        if (kb && kb->m_xkbState) {
            sym = xkb_state_key_get_one_sym(kb->m_xkbState, ev.keycode + 8);
            char buf[32] = {};
            int n = xkb_state_key_get_utf8(kb->m_xkbState, ev.keycode + 8, buf, sizeof(buf));
            if (n > 0) utf8.assign(buf, static_cast<size_t>(n));
            ctrl = xkb_state_mod_name_is_active(kb->m_xkbState, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0;
            super = xkb_state_mod_name_is_active(kb->m_xkbState, XKB_MOD_NAME_LOGO, XKB_STATE_MODS_EFFECTIVE) > 0;
            caps = xkb_state_mod_name_is_active(kb->m_xkbState, XKB_MOD_NAME_CAPS, XKB_STATE_MODS_EFFECTIVE) > 0;
            alt = xkb_state_mod_name_is_active(kb->m_xkbState, XKB_MOD_NAME_ALT, XKB_STATE_MODS_EFFECTIVE) > 0;
        }

        if (!locked && !pwrOpen && !capOpen && setSearch && (super || alt)) return;

        g_swallowedKeys.insert(ev.keycode);
        info.cancelled = true;

        if (locked) {
            g_shellOverlay.m_lockScreen.onKeyUtf8(sym, utf8, ctrl, super, caps);
        } else if (pwrOpen) {
            g_shellOverlay.m_powerMenu.onKey(sym);
        } else if (capOpen) {
            g_shellOverlay.m_capture.onKey(sym);
        } else if (setSearch) {
            g_shellOverlay.m_settings.onKeyUtf8(sym, utf8);
        }
        if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
    });

    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:controlcenter", [](std::string) -> SDispatchResult {
        g_shellOverlay.toggleControlCenter();
        if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:applemenu", [](std::string) -> SDispatchResult {
        g_shellOverlay.toggleAppleMenu();
        if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:settings", [](std::string) -> SDispatchResult {
        g_shellOverlay.toggleSettings();
        if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:notifications", [](std::string) -> SDispatchResult {
        g_shellOverlay.toggleNotifPanel();
        if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:widgets", [](std::string) -> SDispatchResult {
        g_shellOverlay.toggleWidgets();
        if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:reload_config", [](std::string) -> SDispatchResult {
        g_shellOverlay.reloadConfig();
        if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:lock", [](std::string) -> SDispatchResult {
        g_shellOverlay.lockScreen();
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:powermenu", [](std::string) -> SDispatchResult {
        g_shellOverlay.togglePowerMenu();
        if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:screenshot", [](std::string arg) -> SDispatchResult {
        ECaptureStartMode mode = ECaptureStartMode::Default;
        if (arg == "edit") mode = ECaptureStartMode::PhotoEdit;
        else if (arg == "video") mode = ECaptureStartMode::Video;
        else if (arg == "colorpicker") mode = ECaptureStartMode::ColorPicker;
        g_shellOverlay.openCapture(mode);
        if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:record", [](std::string) -> SDispatchResult {
        g_shellOverlay.toggleRecord();
        if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:colorpicker", [](std::string) -> SDispatchResult {
        g_shellOverlay.openCapture(ECaptureStartMode::ColorPicker);
        if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:recordly", [](std::string) -> SDispatchResult {
        CSystemState::spawnDetached(CSystemState::homeDir() + "/.local/bin/goldengate-capture --recordly");
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:reset_input", [](std::string) -> SDispatchResult {
        resetInputState();
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:volume", [](std::string arg) -> SDispatchResult {
        handleVolumeAction(arg);
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:brightness", [](std::string arg) -> SDispatchResult {
        handleBrightnessAction(arg);
        return {};
    });
    HyprlandAPI::addDispatcherV2(PHANDLE, "goldengate:osd", [](std::string arg) -> SDispatchResult {
        handleOsdAction(arg);
        return {};
    });

    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "settings", luaSettings);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "controlcenter", luaControlCenter);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "notifications", luaNotifications);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "applemenu", luaAppleMenu);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "widgets", luaWidgets);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "reload_config", luaReloadConfig);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "lock", luaLock);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "powermenu", luaPowerMenu);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "screenshot", luaScreenshot);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "record", luaRecord);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "colorpicker", luaColorPicker);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "recordly", luaRecordly);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "reset_input", luaResetInput);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "volume", luaVolume);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "brightness", luaBrightness);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "osd", luaOsd);

    return {"goldengate", "macOS Golden Gate 27 native Liquid Glass shell", "arta", "4.0.0"};
}

APICALL EXPORT void PLUGIN_EXIT() {
    g_renderPreListener.reset();
    g_renderStageListener.reset();
    g_mouseMoveListener.reset();
    g_mouseBtnListener.reset();
    g_mouseAxisListener.reset();
    g_kbLayoutListener.reset();
    g_keyListener.reset();
    g_swallowedKeys.clear();
    g_windowOpenListener.reset();
    CGoldenGateDeco::detachAll(PHANDLE);

    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "settings");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "controlcenter");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "notifications");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "applemenu");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "widgets");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "reload_config");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "lock");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "powermenu");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "screenshot");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "record");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "colorpicker");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "recordly");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "reset_input");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "volume");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "brightness");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "osd");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:controlcenter");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:applemenu");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:settings");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:notifications");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:widgets");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:reload_config");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:lock");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:powermenu");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:screenshot");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:record");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:colorpicker");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:recordly");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:reset_input");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:volume");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:brightness");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:osd");

    shutdownMainLoopDispatch();
    cursorShmDestroy();
    g_shellOverlay.destroy();
    g_texCache.clear();
    g_glassEngine.destroy();
    g_sysState.stop();
}
