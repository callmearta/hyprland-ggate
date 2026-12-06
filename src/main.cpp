#define WLR_USE_UNSTABLE

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/devices/IKeyboard.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/render/Renderer.hpp>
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

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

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
    int fd = open(path, O_CREAT | O_RDWR, 0600);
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
    });
    g_keyListener = Event::bus()->m_events.input.keyboard.key.listen([](IKeyboard::SKeyEvent ev, Event::SCallbackInfo& info) {
        const bool locked = g_shellOverlay.m_lockScreen.isLocked();
        const bool pwrOpen = g_shellOverlay.m_powerMenu.isOpen();
        const bool capOpen = g_shellOverlay.m_capture.isOpen();
        if (!locked && !pwrOpen && !capOpen) return;

        SP<IKeyboard> kb;
        if (g_pInputManager && !g_pInputManager->m_keyboards.empty()) {
            for (const auto& k : g_pInputManager->m_keyboards) {
                if (k && k->m_active) { kb = k; break; }
            }
            if (!kb) kb = g_pInputManager->m_keyboards.front();
        }
        if (isPureModifierKey(ev.keycode)) {
            if (kb) kb->updateXkbStateWithKey(ev.keycode + 8, ev.state == WL_KEYBOARD_KEY_STATE_PRESSED);
            return;
        }
        info.cancelled = true;
        if (ev.state != WL_KEYBOARD_KEY_STATE_PRESSED) return;

        uint32_t sym = XKB_KEY_NoSymbol;
        std::string utf8;
        bool ctrl = false, super = false, caps = false;
        if (kb && kb->m_xkbState) {
            sym = xkb_state_key_get_one_sym(kb->m_xkbState, ev.keycode + 8);
            char buf[32] = {};
            int n = xkb_state_key_get_utf8(kb->m_xkbState, ev.keycode + 8, buf, sizeof(buf));
            if (n > 0) utf8.assign(buf, static_cast<size_t>(n));
            ctrl = xkb_state_mod_name_is_active(kb->m_xkbState, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0;
            super = xkb_state_mod_name_is_active(kb->m_xkbState, XKB_MOD_NAME_LOGO, XKB_STATE_MODS_EFFECTIVE) > 0;
            caps = xkb_state_mod_name_is_active(kb->m_xkbState, XKB_MOD_NAME_CAPS, XKB_STATE_MODS_EFFECTIVE) > 0;
        }

        if (locked) {
            g_shellOverlay.m_lockScreen.onKeyUtf8(sym, utf8, ctrl, super, caps);
        } else if (pwrOpen) {
            g_shellOverlay.m_powerMenu.onKey(sym);
        } else if (capOpen) {
            g_shellOverlay.m_capture.onKey(sym);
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

    cursorShmDestroy();
    g_shellOverlay.destroy();
    g_texCache.clear();
    g_glassEngine.destroy();
    g_sysState.stop();
}
