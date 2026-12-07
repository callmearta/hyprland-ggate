#include "NotifDaemon.hpp"
#include "SystemState.hpp"

#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <systemd/sd-bus.h>
#include <algorithm>
#include <ctime>

namespace {
int methodGetCapabilities(sd_bus_message* m, void*, sd_bus_error*) {
    sd_bus_message* reply = nullptr;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r < 0) return r;
    r = sd_bus_message_open_container(reply, 'a', "s");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "body");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "persistence");
    if (r >= 0) r = sd_bus_message_append(reply, "s", "sound");
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(nullptr, reply, nullptr);
    sd_bus_message_unref(reply);
    return r < 0 ? r : 1;
}

int methodGetServerInfo(sd_bus_message* m, void*, sd_bus_error*) {
    return sd_bus_reply_method_return(m, "ssss", "GoldenGate", "arta", "2.6.0", "1.2");
}

int methodNotify(sd_bus_message* m, void* userdata, sd_bus_error*) {
    auto* self = static_cast<CNotifDaemon*>(userdata);
    const char* appName = nullptr;
    uint32_t replacesId = 0;
    const char* appIcon = nullptr;
    const char* summary = nullptr;
    const char* body = nullptr;
    int32_t expireTimeout = -1;

    int r = sd_bus_message_read(m, "susss", &appName, &replacesId, &appIcon, &summary, &body);
    if (r < 0) return r;
    r = sd_bus_message_skip(m, "as");
    if (r < 0) return r;

    uint8_t urgency = 1;
    if (sd_bus_message_enter_container(m, 'a', "{sv}") >= 0) {
        while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
            const char* key = nullptr;
            if (sd_bus_message_read(m, "s", &key) >= 0 && key && std::string(key) == "urgency") {
                if (sd_bus_message_enter_container(m, 'v', "y") >= 0) {
                    sd_bus_message_read(m, "y", &urgency);
                    sd_bus_message_exit_container(m);
                } else {
                    sd_bus_message_skip(m, "v");
                }
            } else {
                sd_bus_message_skip(m, "v");
            }
            sd_bus_message_exit_container(m);
        }
        sd_bus_message_exit_container(m);
    }

    r = sd_bus_message_read(m, "i", &expireTimeout);
    if (r < 0) return r;

    uint32_t id = self->onNotify(
        appName ? appName : "Notification",
        replacesId,
        appIcon ? appIcon : "",
        summary ? summary : "",
        body ? body : "",
        expireTimeout,
        urgency
    );
    return sd_bus_reply_method_return(m, "u", id);
}

int methodCloseNotification(sd_bus_message* m, void* userdata, sd_bus_error*) {
    auto* self = static_cast<CNotifDaemon*>(userdata);
    uint32_t id = 0;
    int r = sd_bus_message_read(m, "u", &id);
    if (r < 0) return r;
    self->onCloseNotification(id);
    return sd_bus_reply_method_return(m, "");
}

const sd_bus_vtable kNotifVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("GetCapabilities", "", "as", methodGetCapabilities, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetServerInformation", "", "ssss", methodGetServerInfo, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Notify", "susssasa{sv}i", "u", methodNotify, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("CloseNotification", "u", "", methodCloseNotification, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("NotificationClosed", "uu", 0),
    SD_BUS_SIGNAL("ActionInvoked", "us", 0),
    SD_BUS_VTABLE_END
};
} // namespace

void CNotifDaemon::start() {
    if (m_running.exchange(true)) return;
    m_thread = std::thread(&CNotifDaemon::busLoop, this);
}

void CNotifDaemon::stop() {
    if (!m_running.exchange(false)) return;
    if (m_thread.joinable()) m_thread.join();
}

void CNotifDaemon::busLoop() {
    sd_bus* bus = nullptr;
    if (sd_bus_open_user(&bus) < 0 || !bus) return;

    sd_bus_slot* slot = nullptr;
    if (sd_bus_add_object_vtable(bus, &slot, "/org/freedesktop/Notifications",
                                 "org.freedesktop.Notifications", kNotifVtable, this) < 0) {
        sd_bus_unref(bus);
        return;
    }

    sd_bus_request_name(bus, "org.freedesktop.Notifications",
                        SD_BUS_NAME_REPLACE_EXISTING | SD_BUS_NAME_ALLOW_REPLACEMENT);

    while (m_running.load()) {
        int r = sd_bus_process(bus, nullptr);
        if (r > 0) continue;
        if (r < 0) break;
        sd_bus_wait(bus, 50000); // 50ms
    }

    sd_bus_release_name(bus, "org.freedesktop.Notifications");
    sd_bus_slot_unref(slot);
    sd_bus_unref(bus);
}

uint32_t CNotifDaemon::onNotify(const std::string& appName, uint32_t replacesId, const std::string& appIcon,
                                const std::string& summary, const std::string& body, int32_t expireTimeout, uint8_t urgency) {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    char tb[16];
    std::strftime(tb, sizeof(tb), "%H:%M", &tm);

    int timeoutMs = (expireTimeout > 0) ? std::clamp(expireTimeout, 1500, 15000) : (urgency == 2 ? 10000 : 6000);
    bool dnd = m_dnd.load();
    bool showToast = !dnd && m_showBanners.load();
    std::string resolvedIcon = appIcon.empty() ? CSystemState::resolveAppIconPath(appName) : appIcon;

    uint32_t outId = 0;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (replacesId > 0) {
            for (auto& n : m_items) {
                if (n.id == replacesId) {
                    n.appName = appName;
                    n.appIcon = resolvedIcon;
                    n.summary = summary;
                    n.body = body;
                    n.timeStr = tb;
                    n.urgency = urgency;
                    n.createdAt = std::chrono::steady_clock::now();
                    n.timeoutMs = timeoutMs;
                    n.toastActive = showToast;
                    outId = n.id;
                    break;
                }
            }
        }
        if (outId == 0) {
            outId = m_nextId++;
            SNotification n;
            n.id = outId;
            n.appName = appName;
            n.appIcon = resolvedIcon;
            n.summary = summary;
            n.body = body;
            n.timeStr = tb;
            n.urgency = urgency;
            n.createdAt = std::chrono::steady_clock::now();
            n.timeoutMs = timeoutMs;
            n.toastActive = showToast;
            n.toastAnimT = 0.0f;
            m_items.insert(m_items.begin(), std::move(n));
            if (m_items.size() > 30) m_items.resize(30);
        }
    }

    if (showToast && m_sound.load()) {
        CSystemState::spawnDetached("pw-play \"${HOME}/.local/share/hyprland-ggate/sounds/notify.wav\" 2>/dev/null || pw-play /usr/share/sounds/freedesktop/stereo/message.oga 2>/dev/null");
    }

    if (g_pEventLoopManager) {
        g_pEventLoopManager->doLater([]() {
            if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
        });
    }
    return outId;
}

void CNotifDaemon::sendTestNotification() {
    onNotify("GoldenGate", 0, "", "Test Notification", "Notifications are working in Liquid Glass.", 5000, 1);
}

void CNotifDaemon::onCloseNotification(uint32_t id) {
    dismissToast(id);
}

std::vector<SNotification> CNotifDaemon::snapshot() {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_items;
}

int CNotifDaemon::unreadCount() {
    std::lock_guard<std::mutex> lk(m_mtx);
    return static_cast<int>(m_items.size());
}

bool CNotifDaemon::tickToasts(float dt) {
    std::lock_guard<std::mutex> lk(m_mtx);
    auto now = std::chrono::steady_clock::now();
    bool anim = false;
    for (auto& n : m_items) {
        if (n.toastActive) {
            auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - n.createdAt).count();
            if (ms >= n.timeoutMs) {
                n.toastActive = false;
            }
        }
        float prev = n.toastAnimT;
        if (n.toastActive) n.toastAnimT = std::min(1.0f, n.toastAnimT + dt / 0.18f);
        else n.toastAnimT = std::max(0.0f, n.toastAnimT - dt / 0.14f);
        if (std::abs(n.toastAnimT - prev) > 0.0005f || n.toastActive) anim = true;
    }
    return anim;
}

void CNotifDaemon::dismissToast(uint32_t id) {
    std::lock_guard<std::mutex> lk(m_mtx);
    for (auto& n : m_items) {
        if (n.id == id) { n.toastActive = false; break; }
    }
}

void CNotifDaemon::removeNotification(uint32_t id) {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_items.erase(std::remove_if(m_items.begin(), m_items.end(), [id](const SNotification& n) { return n.id == id; }), m_items.end());
}

void CNotifDaemon::clearAll() {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_items.clear();
}
