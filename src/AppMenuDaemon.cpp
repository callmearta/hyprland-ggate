#include "AppMenuDaemon.hpp"

#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <systemd/sd-bus.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace {

constexpr uint64_t kBusTimeoutUsec = 300000; // 300ms
constexpr size_t kMaxItemsPerLevel = 48;

std::string cleanLabel(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        char c = raw[i];
        if ((c == '_' || c == '&') && i + 1 < raw.size()) {
            if (raw[i + 1] == c) {
                out.push_back(c);
                ++i;
            }
            continue;
        }
        out.push_back(c);
    }
    return out;
}

pid_t readParentPid(pid_t pid) {
    if (pid <= 1) return 0;
    std::ifstream f("/proc/" + std::to_string(pid) + "/stat");
    if (!f.is_open()) return 0;
    std::string line;
    std::getline(f, line);
    auto rp = line.rfind(')');
    if (rp == std::string::npos || rp + 2 >= line.size()) return 0;
    std::istringstream iss(line.substr(rp + 2));
    char state = 0;
    pid_t ppid = 0;
    if (iss >> state >> ppid) return ppid;
    return 0;
}

bool pidsRelated(pid_t a, pid_t b) {
    if (a <= 1 || b <= 1) return false;
    if (a == b) return true;
    return readParentPid(a) == b || readParentPid(b) == a;
}

std::string formatShortcut(const std::vector<std::string>& parts) {
    if (parts.empty()) return {};
    std::string out;
    for (const auto& p : parts) {
        if (p == "Control" || p == "Ctrl") out += "⌃";
        else if (p == "Shift") out += "⇧";
        else if (p == "Alt") out += "⌥";
        else if (p == "Super" || p == "Meta") out += "⌘";
        else {
            if (!out.empty() && out.back() != ' ') {}
            if (p.size() == 1) out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(p[0]))));
            else out += p;
        }
    }
    return out;
}

void trimSeparators(std::vector<SAppMenuEntry>& items) {
    while (!items.empty() && items.front().isSep) items.erase(items.begin());
    while (!items.empty() && items.back().isSep) items.pop_back();
    std::vector<SAppMenuEntry> clean;
    clean.reserve(items.size());
    bool prevSep = false;
    for (auto& it : items) {
        if (it.isSep) {
            if (!prevSep) clean.push_back(std::move(it));
            prevSep = true;
        } else {
            prevSep = false;
            trimSeparators(it.children);
            clean.push_back(std::move(it));
        }
    }
    items = std::move(clean);
}

bool parseDbusMenuNode(sd_bus_message* m, SAppMenuEntry& out, int depth) {
    int32_t id = 0;
    if (sd_bus_message_enter_container(m, 'r', "ia{sv}av") < 0) return false;
    if (sd_bus_message_read(m, "i", &id) < 0) {
        sd_bus_message_exit_container(m);
        return false;
    }
    out.id = id;
    out.enabled = true;
    bool visible = true;
    std::string typeStr;
    std::string childDisp;

    if (sd_bus_message_enter_container(m, 'a', "{sv}") >= 0) {
        while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
            const char* key = nullptr;
            if (sd_bus_message_read(m, "s", &key) < 0 || !key) {
                sd_bus_message_skip(m, "v");
                sd_bus_message_exit_container(m);
                continue;
            }
            std::string k(key);
            if (k == "label") {
                const char* v = nullptr;
                if (sd_bus_message_enter_container(m, 'v', "s") >= 0) {
                    if (sd_bus_message_read(m, "s", &v) >= 0 && v) out.label = cleanLabel(v);
                    sd_bus_message_exit_container(m);
                } else {
                    sd_bus_message_skip(m, "v");
                }
            } else if (k == "type") {
                const char* v = nullptr;
                if (sd_bus_message_enter_container(m, 'v', "s") >= 0) {
                    if (sd_bus_message_read(m, "s", &v) >= 0 && v) typeStr = v;
                    sd_bus_message_exit_container(m);
                } else {
                    sd_bus_message_skip(m, "v");
                }
            } else if (k == "children-display") {
                const char* v = nullptr;
                if (sd_bus_message_enter_container(m, 'v', "s") >= 0) {
                    if (sd_bus_message_read(m, "s", &v) >= 0 && v) childDisp = v;
                    sd_bus_message_exit_container(m);
                } else {
                    sd_bus_message_skip(m, "v");
                }
            } else if (k == "enabled") {
                int b = 1;
                if (sd_bus_message_enter_container(m, 'v', "b") >= 0) {
                    if (sd_bus_message_read(m, "b", &b) >= 0) out.enabled = (b != 0);
                    sd_bus_message_exit_container(m);
                } else {
                    sd_bus_message_skip(m, "v");
                }
            } else if (k == "visible") {
                int b = 1;
                if (sd_bus_message_enter_container(m, 'v', "b") >= 0) {
                    if (sd_bus_message_read(m, "b", &b) >= 0) visible = (b != 0);
                    sd_bus_message_exit_container(m);
                } else {
                    sd_bus_message_skip(m, "v");
                }
            } else if (k == "shortcut") {
                if (sd_bus_message_enter_container(m, 'v', "aas") >= 0) {
                    if (sd_bus_message_enter_container(m, 'a', "as") >= 0) {
                        bool first = true;
                        while (sd_bus_message_enter_container(m, 'a', "s") > 0) {
                            std::vector<std::string> parts;
                            const char* s = nullptr;
                            while (sd_bus_message_read(m, "s", &s) > 0) {
                                if (s) parts.emplace_back(s);
                            }
                            if (first && !parts.empty()) {
                                out.shortcut = formatShortcut(parts);
                                first = false;
                            }
                            sd_bus_message_exit_container(m);
                        }
                        sd_bus_message_exit_container(m);
                    }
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

    out.isSep = (typeStr == "separator");
    out.hasSubmenu = (childDisp == "submenu");

    if (sd_bus_message_enter_container(m, 'a', "v") >= 0) {
        while (sd_bus_message_enter_container(m, 'v', "(ia{sv}av)") > 0) {
            SAppMenuEntry child;
            if (parseDbusMenuNode(m, child, depth + 1)) {
                if (out.children.size() < kMaxItemsPerLevel) {
                    out.children.push_back(std::move(child));
                }
            }
            sd_bus_message_exit_container(m);
        }
        sd_bus_message_exit_container(m);
    }

    sd_bus_message_exit_container(m);
    if (!out.children.empty()) out.hasSubmenu = true;
    if (!visible) return false;
    if (!out.isSep && out.label.empty() && depth > 0) return false;
    return true;
}

bool fetchDbusMenuLayout(sd_bus* bus, const std::string& service, const std::string& path,
                         std::vector<SAppTopMenu>& outMenus) {
    outMenus.clear();
    if (!bus || service.empty() || path.empty()) return false;

    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message* reply = nullptr;
    sd_bus_message* req = nullptr;

    int r = sd_bus_message_new_method_call(bus, &req, service.c_str(), path.c_str(),
                                           "com.canonical.dbusmenu", "GetLayout");
    if (r < 0) return false;
    r = sd_bus_message_append(req, "ii", 0, 3);
    if (r >= 0) r = sd_bus_message_open_container(req, 'a', "s");
    if (r >= 0) r = sd_bus_message_close_container(req);
    if (r < 0) {
        sd_bus_message_unref(req);
        return false;
    }

    r = sd_bus_call(bus, req, kBusTimeoutUsec, &err, &reply);
    sd_bus_message_unref(req);
    if (r < 0 || !reply) {
        sd_bus_error_free(&err);
        if (reply) sd_bus_message_unref(reply);
        return false;
    }

    uint32_t rev = 0;
    SAppMenuEntry root;
    if (sd_bus_message_read(reply, "u", &rev) >= 0 && parseDbusMenuNode(reply, root, 0)) {
        for (auto& top : root.children) {
            if (top.isSep || top.label.empty()) continue;
            trimSeparators(top.children);
            SAppTopMenu tm;
            tm.id = top.id;
            tm.label = std::move(top.label);
            tm.items = std::move(top.children);
            outMenus.push_back(std::move(tm));
            if (outMenus.size() >= 12) break;
        }
    }

    sd_bus_error_free(&err);
    sd_bus_message_unref(reply);
    return !outMenus.empty();
}

bool fetchGtkMenus(sd_bus* bus, const std::string& appId, std::string& outService,
                   std::string& outMenuPath, std::string& outActionPath,
                   std::vector<SAppTopMenu>& outMenus) {
    outMenus.clear();
    if (!bus || appId.empty() || appId.find('.') == std::string::npos) return false;

    std::string slashPath = "/" + appId;
    for (char& c : slashPath) {
        if (c == '.') c = '/';
    }

    const std::string candidates[2] = {slashPath + "/menus/menubar", slashPath};
    for (const auto& cand : candidates) {
        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_message* req = nullptr;
        sd_bus_message* reply = nullptr;
        if (sd_bus_message_new_method_call(bus, &req, appId.c_str(), cand.c_str(),
                                           "org.gtk.Menus", "Start") < 0) {
            continue;
        }
        uint32_t zero = 0;
        if (sd_bus_message_append_array(req, 'u', &zero, sizeof(zero)) < 0) {
            sd_bus_message_unref(req);
            continue;
        }
        int r = sd_bus_call(bus, req, kBusTimeoutUsec, &err, &reply);
        sd_bus_message_unref(req);
        if (r < 0 || !reply) {
            sd_bus_error_free(&err);
            if (reply) sd_bus_message_unref(reply);
            continue;
        }

        struct SGroupItem {
            std::string label;
            std::string action;
            std::string target;
            uint32_t submenuGroup = 0;
            uint32_t sectionGroup = 0;
            bool hasSubmenu = false;
            bool hasSection = false;
        };
        std::unordered_map<uint32_t, std::vector<SGroupItem>> groups;

        if (sd_bus_message_enter_container(reply, 'a', "(uuaa{sv})") >= 0) {
            while (sd_bus_message_enter_container(reply, 'r', "uuaa{sv}") > 0) {
                uint32_t subId = 0, menuId = 0;
                if (sd_bus_message_read(reply, "uu", &subId, &menuId) >= 0 &&
                    sd_bus_message_enter_container(reply, 'a', "a{sv}") >= 0) {
                    while (sd_bus_message_enter_container(reply, 'a', "{sv}") > 0) {
                        SGroupItem gi;
                        while (sd_bus_message_enter_container(reply, 'e', "sv") > 0) {
                            const char* k = nullptr;
                            if (sd_bus_message_read(reply, "s", &k) < 0 || !k) {
                                sd_bus_message_skip(reply, "v");
                                sd_bus_message_exit_container(reply);
                                continue;
                            }
                            std::string ks(k);
                            if (ks == "label") {
                                const char* v = nullptr;
                                if (sd_bus_message_enter_container(reply, 'v', "s") >= 0) {
                                    if (sd_bus_message_read(reply, "s", &v) >= 0 && v) gi.label = cleanLabel(v);
                                    sd_bus_message_exit_container(reply);
                                } else sd_bus_message_skip(reply, "v");
                            } else if (ks == "action") {
                                const char* v = nullptr;
                                if (sd_bus_message_enter_container(reply, 'v', "s") >= 0) {
                                    if (sd_bus_message_read(reply, "s", &v) >= 0 && v) gi.action = v;
                                    sd_bus_message_exit_container(reply);
                                } else sd_bus_message_skip(reply, "v");
                            } else if (ks == ":submenu") {
                                uint32_t s1 = 0, s2 = 0;
                                if (sd_bus_message_enter_container(reply, 'v', "(uu)") >= 0) {
                                    if (sd_bus_message_read(reply, "(uu)", &s1, &s2) >= 0) {
                                        gi.hasSubmenu = true;
                                        gi.submenuGroup = s2;
                                    }
                                    sd_bus_message_exit_container(reply);
                                } else sd_bus_message_skip(reply, "v");
                            } else if (ks == ":section") {
                                uint32_t s1 = 0, s2 = 0;
                                if (sd_bus_message_enter_container(reply, 'v', "(uu)") >= 0) {
                                    if (sd_bus_message_read(reply, "(uu)", &s1, &s2) >= 0) {
                                        gi.hasSection = true;
                                        gi.sectionGroup = s2;
                                    }
                                    sd_bus_message_exit_container(reply);
                                } else sd_bus_message_skip(reply, "v");
                            } else {
                                sd_bus_message_skip(reply, "v");
                            }
                            sd_bus_message_exit_container(reply);
                        }
                        groups[menuId].push_back(std::move(gi));
                        sd_bus_message_exit_container(reply);
                    }
                    sd_bus_message_exit_container(reply);
                }
                sd_bus_message_exit_container(reply);
            }
            sd_bus_message_exit_container(reply);
        }
        sd_bus_error_free(&err);
        sd_bus_message_unref(reply);

        auto it0 = groups.find(0);
        if (it0 == groups.end() || it0->second.empty()) continue;

        int32_t nextId = 1;
        for (const auto& top : it0->second) {
            if (top.label.empty() || !top.hasSubmenu) continue;
            SAppTopMenu tm;
            tm.id = nextId++;
            tm.label = top.label;
            auto git = groups.find(top.submenuGroup);
            if (git != groups.end()) {
                for (const auto& item : git->second) {
                    if (item.hasSection) {
                        if (!tm.items.empty() && !tm.items.back().isSep) {
                            SAppMenuEntry sep;
                            sep.isSep = true;
                            tm.items.push_back(std::move(sep));
                        }
                        auto sit = groups.find(item.sectionGroup);
                        if (sit != groups.end()) {
                            for (const auto& si : sit->second) {
                                if (si.label.empty()) continue;
                                SAppMenuEntry e;
                                e.id = nextId++;
                                e.label = si.label;
                                e.gtkAction = si.action;
                                e.enabled = !si.action.empty();
                                tm.items.push_back(std::move(e));
                            }
                        }
                    } else if (!item.label.empty()) {
                        SAppMenuEntry e;
                        e.id = nextId++;
                        e.label = item.label;
                        e.gtkAction = item.action;
                        e.enabled = !item.action.empty();
                        tm.items.push_back(std::move(e));
                    }
                }
            }
            trimSeparators(tm.items);
            outMenus.push_back(std::move(tm));
            if (outMenus.size() >= 10) break;
        }

        if (!outMenus.empty()) {
            outService = appId;
            outMenuPath = cand;
            outActionPath = slashPath;
            return true;
        }
    }
    return false;
}

pid_t queryServicePid(sd_bus* bus, const std::string& service) {
    if (!bus || service.empty()) return 0;
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message* reply = nullptr;
    uint32_t pid = 0;
    int r = sd_bus_call_method(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                               "org.freedesktop.DBus", "GetConnectionUnixProcessID",
                               &err, &reply, "s", service.c_str());
    if (r >= 0 && reply) {
        sd_bus_message_read(reply, "u", &pid);
    }
    sd_bus_error_free(&err);
    if (reply) sd_bus_message_unref(reply);
    return static_cast<pid_t>(pid);
}

int onSignalCallback(sd_bus_message* m, void* userdata, sd_bus_error*) {
    auto* fn = static_cast<std::function<void(sd_bus_message*)>*>(userdata);
    if (fn) (*fn)(m);
    return 0;
}

std::string regKey(const std::string& svc, const std::string& path, uint32_t winId) {
    return svc + "|" + path + "|" + std::to_string(winId);
}

} // namespace

int CAppMenuDaemon::onRegistrarRegister(void* mPtr, void* userdata, void*) {
    auto* m = static_cast<sd_bus_message*>(mPtr);
    auto* self = static_cast<CAppMenuDaemon*>(userdata);
    uint32_t winId = 0;
    const char* path = nullptr;
    if (sd_bus_message_read(m, "uo", &winId, &path) < 0 || !path) return -1;
    const char* sender = sd_bus_message_get_sender(m);
    if (!sender) return -1;

    {
        std::lock_guard<std::mutex> lk(self->m_mtx);
        self->m_registry[regKey(sender, path, winId)] = SRegEntry{winId, sender, path, 0};
        self->m_registryDirty = true;
    }
    return sd_bus_reply_method_return(m, "");
}

int CAppMenuDaemon::onRegistrarUnregister(void* mPtr, void* userdata, void*) {
    auto* m = static_cast<sd_bus_message*>(mPtr);
    auto* self = static_cast<CAppMenuDaemon*>(userdata);
    uint32_t winId = 0;
    if (sd_bus_message_read(m, "u", &winId) < 0) return -1;
    const char* sender = sd_bus_message_get_sender(m);
    {
        std::lock_guard<std::mutex> lk(self->m_mtx);
        for (auto it = self->m_registry.begin(); it != self->m_registry.end();) {
            if (it->second.winId == winId && (!sender || it->second.service == sender)) {
                it = self->m_registry.erase(it);
                self->m_registryDirty = true;
            } else {
                ++it;
            }
        }
    }
    return sd_bus_reply_method_return(m, "");
}

int CAppMenuDaemon::onRegistrarGetMenu(void* mPtr, void* userdata, void*) {
    auto* m = static_cast<sd_bus_message*>(mPtr);
    auto* self = static_cast<CAppMenuDaemon*>(userdata);
    uint32_t winId = 0;
    if (sd_bus_message_read(m, "u", &winId) < 0) return -1;
    std::string svc, path = "/";
    {
        std::lock_guard<std::mutex> lk(self->m_mtx);
        for (const auto& [k, ent] : self->m_registry) {
            if (ent.winId == winId) {
                svc = ent.service;
                path = ent.path;
                break;
            }
        }
    }
    return sd_bus_reply_method_return(m, "so", svc.c_str(), path.c_str());
}

int CAppMenuDaemon::onRegistrarGetMenus(void* mPtr, void* userdata, void*) {
    auto* m = static_cast<sd_bus_message*>(mPtr);
    auto* self = static_cast<CAppMenuDaemon*>(userdata);
    sd_bus_message* reply = nullptr;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r < 0) return r;
    r = sd_bus_message_open_container(reply, 'a', "(uso)");
    if (r >= 0) {
        std::lock_guard<std::mutex> lk(self->m_mtx);
        for (const auto& [k, ent] : self->m_registry) {
            r = sd_bus_message_append(reply, "(uso)", ent.winId, ent.service.c_str(), ent.path.c_str());
            if (r < 0) break;
        }
        if (r >= 0) r = sd_bus_message_close_container(reply);
    }
    if (r >= 0) r = sd_bus_send(nullptr, reply, nullptr);
    sd_bus_message_unref(reply);
    return r < 0 ? r : 1;
}

void CAppMenuDaemon::start() {
    if (m_running.exchange(true)) return;
    m_thread = std::thread(&CAppMenuDaemon::busLoop, this);
}

void CAppMenuDaemon::stop() {
    if (!m_running.exchange(false)) return;
    if (m_thread.joinable()) m_thread.join();
}

void CAppMenuDaemon::setFocusedWindow(pid_t pid, uint32_t x11WinId, const std::string& appID) {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (m_focusPid == pid && m_focusX11 == x11WinId && m_focusAppId == appID) return;
    m_focusPid = pid;
    m_focusX11 = x11WinId;
    m_focusAppId = appID;
    m_focusDirty = true;
}

SAppMenuSnapshot CAppMenuDaemon::snapshot() {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_snapshot;
}

void CAppMenuDaemon::requestAboutToShow(int32_t menuId) {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_snapshot.isLive || m_snapshot.isGtk) return;
    m_actions.push_back(SPendingAction{SPendingAction::AboutToShow, m_snapshot.service, m_snapshot.objectPath, menuId, "", ""});
}

void CAppMenuDaemon::activateEntry(const SAppMenuEntry& entry) {
    if (!entry.enabled || entry.isSep) return;
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!m_snapshot.isLive) return;
    if (m_snapshot.isGtk) {
        if (entry.gtkAction.empty()) return;
        m_actions.push_back(SPendingAction{SPendingAction::ActivateGtk, m_snapshot.service, m_snapshot.gtkActionPath, 0, entry.gtkAction, entry.gtkTarget});
    } else {
        m_actions.push_back(SPendingAction{SPendingAction::ActivateDbus, m_snapshot.service, m_snapshot.objectPath, entry.id, "", ""});
    }
}

void CAppMenuDaemon::notifyUI() {
    if (g_pEventLoopManager) {
        g_pEventLoopManager->doLater([]() {
            if (Desktop::focusState() && g_pHyprRenderer) {
                if (auto m = Desktop::focusState()->monitor()) {
                    g_pHyprRenderer->damageMonitor(m);
                }
            }
        });
    }
}

void CAppMenuDaemon::refreshFocusedLocked(void* busPtr) {
    auto* bus = static_cast<sd_bus*>(busPtr);
    pid_t fPid = 0;
    uint32_t fX11 = 0;
    std::string fApp;
    std::vector<SRegEntry> entries;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        fPid = m_focusPid;
        fX11 = m_focusX11;
        fApp = m_focusAppId;
        m_focusDirty = false;
        m_registryDirty = false;
        for (const auto& [k, v] : m_registry) entries.push_back(v);
    }

    // Resolve missing service PIDs
    for (auto& ent : entries) {
        pid_t cached = 0;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            if (auto it = m_servicePids.find(ent.service); it != m_servicePids.end()) cached = it->second;
        }
        if (cached <= 0) {
            cached = queryServicePid(bus, ent.service);
            if (cached > 0) {
                std::lock_guard<std::mutex> lk(m_mtx);
                m_servicePids[ent.service] = cached;
                if (auto it = m_registry.find(regKey(ent.service, ent.path, ent.winId)); it != m_registry.end()) {
                    it->second.pid = cached;
                }
            }
        }
        ent.pid = cached;
    }

    const SRegEntry* matched = nullptr;
    if (fX11 != 0) {
        for (const auto& ent : entries) {
            if (ent.winId == fX11) { matched = &ent; break; }
        }
    }
    if (!matched && fPid > 1) {
        for (const auto& ent : entries) {
            if (pidsRelated(ent.pid, fPid)) { matched = &ent; break; }
        }
    }

    SAppMenuSnapshot next;
    if (matched) {
        if (fetchDbusMenuLayout(bus, matched->service, matched->path, next.menus)) {
            next.isLive = true;
            next.isGtk = false;
            next.service = matched->service;
            next.objectPath = matched->path;
        }
    } else if (!fApp.empty()) {
        if (fetchGtkMenus(bus, fApp, next.service, next.objectPath, next.gtkActionPath, next.menus)) {
            next.isLive = true;
            next.isGtk = true;
        }
    }

    {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_snapshot = std::move(next);
    }
    notifyUI();
}

void CAppMenuDaemon::busLoop() {
    sd_bus* bus = nullptr;
    if (sd_bus_open_user(&bus) < 0 || !bus) return;

    const sd_bus_vtable regVtable[] = {
        SD_BUS_VTABLE_START(0),
        SD_BUS_METHOD("RegisterWindow", "uo", "", reinterpret_cast<sd_bus_message_handler_t>(&CAppMenuDaemon::onRegistrarRegister), SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_METHOD("UnregisterWindow", "u", "", reinterpret_cast<sd_bus_message_handler_t>(&CAppMenuDaemon::onRegistrarUnregister), SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_METHOD("GetMenuForWindow", "u", "so", reinterpret_cast<sd_bus_message_handler_t>(&CAppMenuDaemon::onRegistrarGetMenu), SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_METHOD("GetMenus", "", "a(uso)", reinterpret_cast<sd_bus_message_handler_t>(&CAppMenuDaemon::onRegistrarGetMenus), SD_BUS_VTABLE_UNPRIVILEGED),
        SD_BUS_SIGNAL("WindowRegistered", "uso", 0),
        SD_BUS_SIGNAL("WindowUnregistered", "u", 0),
        SD_BUS_VTABLE_END
    };

    sd_bus_slot* regSlot = nullptr;
    bool ownsRegistrar = false;
    if (sd_bus_request_name(bus, "com.canonical.AppMenu.Registrar", 0) > 0) {
        if (sd_bus_add_object_vtable(bus, &regSlot, "/com/canonical/AppMenu/Registrar",
                                     "com.canonical.AppMenu.Registrar", regVtable, this) >= 0) {
            ownsRegistrar = true;
        }
    }

    std::function<void(sd_bus_message*)> onWinReg = [this](sd_bus_message* m) {
        uint32_t wid = 0;
        const char* svc = nullptr;
        const char* path = nullptr;
        if (sd_bus_message_read(m, "uso", &wid, &svc, &path) >= 0 && svc && path) {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_registry[regKey(svc, path, wid)] = SRegEntry{wid, svc, path, 0};
            m_registryDirty = true;
        }
    };
    std::function<void(sd_bus_message*)> onWinUnreg = [this](sd_bus_message* m) {
        uint32_t wid = 0;
        if (sd_bus_message_read(m, "u", &wid) >= 0) {
            std::lock_guard<std::mutex> lk(m_mtx);
            for (auto it = m_registry.begin(); it != m_registry.end();) {
                if (it->second.winId == wid) {
                    it = m_registry.erase(it);
                    m_registryDirty = true;
                } else {
                    ++it;
                }
            }
        }
    };
    std::function<void(sd_bus_message*)> onNameOwner = [this](sd_bus_message* m) {
        const char* name = nullptr;
        const char* oldO = nullptr;
        const char* newO = nullptr;
        if (sd_bus_message_read(m, "sss", &name, &oldO, &newO) >= 0 && name && (!newO || newO[0] == '\0')) {
            std::lock_guard<std::mutex> lk(m_mtx);
            m_servicePids.erase(name);
            for (auto it = m_registry.begin(); it != m_registry.end();) {
                if (it->second.service == name) {
                    it = m_registry.erase(it);
                    m_registryDirty = true;
                } else {
                    ++it;
                }
            }
        }
    };
    std::function<void(sd_bus_message*)> onLayoutUpd = [this](sd_bus_message* m) {
        const char* sender = sd_bus_message_get_sender(m);
        const char* path = sd_bus_message_get_path(m);
        if (!sender || !path) return;
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_snapshot.isLive && !m_snapshot.isGtk && m_snapshot.service == sender && m_snapshot.objectPath == path) {
            m_focusDirty = true;
        }
    };

    sd_bus_slot* s1 = nullptr;
    sd_bus_slot* s2 = nullptr;
    sd_bus_slot* s3 = nullptr;
    sd_bus_slot* s4 = nullptr;

    if (!ownsRegistrar) {
        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_message* reply = nullptr;
        if (sd_bus_call_method(bus, "com.canonical.AppMenu.Registrar", "/com/canonical/AppMenu/Registrar",
                               "com.canonical.AppMenu.Registrar", "GetMenus", &err, &reply, "") >= 0 && reply) {
            if (sd_bus_message_enter_container(reply, 'a', "(uso)") >= 0) {
                uint32_t wid = 0;
                const char* svc = nullptr;
                const char* path = nullptr;
                std::lock_guard<std::mutex> lk(m_mtx);
                while (sd_bus_message_read(reply, "(uso)", &wid, &svc, &path) > 0) {
                    if (svc && path) m_registry[regKey(svc, path, wid)] = SRegEntry{wid, svc, path, 0};
                }
                m_registryDirty = true;
                sd_bus_message_exit_container(reply);
            }
        }
        sd_bus_error_free(&err);
        if (reply) sd_bus_message_unref(reply);

        sd_bus_add_match(bus, &s1, "type='signal',interface='com.canonical.AppMenu.Registrar',member='WindowRegistered'", onSignalCallback, &onWinReg);
        sd_bus_add_match(bus, &s2, "type='signal',interface='com.canonical.AppMenu.Registrar',member='WindowUnregistered'", onSignalCallback, &onWinUnreg);
    }

    sd_bus_add_match(bus, &s3, "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',member='NameOwnerChanged'", onSignalCallback, &onNameOwner);
    sd_bus_add_match(bus, &s4, "type='signal',interface='com.canonical.dbusmenu',member='LayoutUpdated'", onSignalCallback, &onLayoutUpd);

    while (m_running.load()) {
        while (true) {
            int r = sd_bus_process(bus, nullptr);
            if (r <= 0) break;
        }

        std::vector<SPendingAction> actions;
        bool needRefresh = false;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            actions.swap(m_actions);
            needRefresh = m_focusDirty || m_registryDirty;
        }

        for (const auto& act : actions) {
            sd_bus_error err = SD_BUS_ERROR_NULL;
            sd_bus_message* req = nullptr;
            sd_bus_message* reply = nullptr;
            if (act.kind == SPendingAction::AboutToShow) {
                if (sd_bus_message_new_method_call(bus, &req, act.service.c_str(), act.path.c_str(),
                                                   "com.canonical.dbusmenu", "AboutToShow") >= 0) {
                    sd_bus_message_append(req, "i", act.id);
                    if (sd_bus_call(bus, req, kBusTimeoutUsec, &err, &reply) >= 0 && reply) {
                        int needUpd = 0;
                        if (sd_bus_message_read(reply, "b", &needUpd) >= 0 && needUpd) needRefresh = true;
                    }
                    sd_bus_message_unref(req);
                }
            } else if (act.kind == SPendingAction::ActivateDbus) {
                if (sd_bus_message_new_method_call(bus, &req, act.service.c_str(), act.path.c_str(),
                                                   "com.canonical.dbusmenu", "Event") >= 0) {
                    sd_bus_message_append(req, "is", act.id, "clicked");
                    sd_bus_message_open_container(req, 'v', "i");
                    sd_bus_message_append(req, "i", 0);
                    sd_bus_message_close_container(req);
                    sd_bus_message_append(req, "u", 0u);
                    sd_bus_call(bus, req, kBusTimeoutUsec, &err, &reply);
                    sd_bus_message_unref(req);
                }
            } else if (act.kind == SPendingAction::ActivateGtk) {
                std::string actName = act.gtkAction;
                if (actName.rfind("app.", 0) == 0) actName = actName.substr(4);
                if (sd_bus_message_new_method_call(bus, &req, act.service.c_str(), act.path.c_str(),
                                                   "org.gtk.Actions", "Activate") >= 0) {
                    sd_bus_message_append(req, "s", actName.c_str());
                    sd_bus_message_open_container(req, 'a', "v");
                    sd_bus_message_close_container(req);
                    sd_bus_message_open_container(req, 'a', "{sv}");
                    sd_bus_message_close_container(req);
                    sd_bus_call(bus, req, kBusTimeoutUsec, &err, &reply);
                    sd_bus_message_unref(req);
                }
            }
            sd_bus_error_free(&err);
            if (reply) sd_bus_message_unref(reply);
        }

        if (needRefresh) {
            refreshFocusedLocked(bus);
        }

        sd_bus_wait(bus, 40000); // 40ms
    }

    if (s1) sd_bus_slot_unref(s1);
    if (s2) sd_bus_slot_unref(s2);
    if (s3) sd_bus_slot_unref(s3);
    if (s4) sd_bus_slot_unref(s4);
    if (ownsRegistrar) sd_bus_release_name(bus, "com.canonical.AppMenu.Registrar");
    if (regSlot) sd_bus_slot_unref(regSlot);
    sd_bus_unref(bus);
}
