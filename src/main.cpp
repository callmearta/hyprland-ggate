#define WLR_USE_UNSTABLE

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/render/Renderer.hpp>

#include "LiquidGlassEngine.hpp"
#include "CairoTex.hpp"
#include "SystemState.hpp"
#include "ShellOverlay.hpp"

static HANDLE PHANDLE = nullptr;
static CHyprSignalListener g_renderPreListener;
static CHyprSignalListener g_renderStageListener;
static CHyprSignalListener g_mouseMoveListener;
static CHyprSignalListener g_mouseBtnListener;
static CHyprSignalListener g_mouseAxisListener;
static CHyprSignalListener g_kbLayoutListener;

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

    g_renderPreListener = Event::bus()->m_events.render.pre.listen([](PHLMONITOR mon) {
        g_shellOverlay.tickAnimations(mon);
    });

    g_renderStageListener = Event::bus()->m_events.render.stage.listen([](Event::SRenderStageEvent e) {
        if (e.stage == RENDER_POST_WINDOWS && e.context.has_value()) {
            Render::IHyprRenderer::addPassElement(e.context->get(), makeUnique<CShellPassElement>());
        } else if (e.stage == RENDER_POST && g_shellOverlay.isAnimating()) {
            auto mon = e.monitor ? e.monitor : Desktop::focusState()->monitor();
            if (mon) g_pHyprRenderer->damageMonitor(mon);
        }
    });

    g_mouseMoveListener = Event::bus()->m_events.input.mouse.move.listen([](Vector2D pos, Event::SCallbackInfo&) {
        g_shellOverlay.onMouseMove(pos);
    });
    g_mouseBtnListener = Event::bus()->m_events.input.mouse.button.listen([](IPointer::SButtonEvent ev, Event::SCallbackInfo& info) {
        g_shellOverlay.onMouseButton(info, ev);
    });
    g_mouseAxisListener = Event::bus()->m_events.input.mouse.axis.listen([](IPointer::SAxisEvent ev, Event::SCallbackInfo& info) {
        g_shellOverlay.onMouseAxis(info, ev);
    });
    g_kbLayoutListener = Event::bus()->m_events.input.keyboard.layout.listen([](SP<IKeyboard>, const std::string& name) {
        g_sysState.setKbLayout(name);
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

    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "settings", luaSettings);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "controlcenter", luaControlCenter);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "notifications", luaNotifications);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "applemenu", luaAppleMenu);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "widgets", luaWidgets);
    HyprlandAPI::addLuaFunction(PHANDLE, "goldengate", "reload_config", luaReloadConfig);

    return {"goldengate", "macOS Golden Gate 27 native Liquid Glass shell", "arta", "3.3.1"};
}

APICALL EXPORT void PLUGIN_EXIT() {
    g_renderPreListener.reset();
    g_renderStageListener.reset();
    g_mouseMoveListener.reset();
    g_mouseBtnListener.reset();
    g_mouseAxisListener.reset();
    g_kbLayoutListener.reset();

    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "settings");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "controlcenter");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "notifications");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "applemenu");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "widgets");
    HyprlandAPI::removeLuaFunction(PHANDLE, "goldengate", "reload_config");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:controlcenter");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:applemenu");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:settings");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:notifications");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:widgets");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:reload_config");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:applemenu");
    HyprlandAPI::removeDispatcher(PHANDLE, "goldengate:settings");

    g_shellOverlay.destroy();
    g_texCache.clear();
    g_glassEngine.destroy();
    g_sysState.stop();
}
