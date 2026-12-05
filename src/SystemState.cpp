#include "SystemState.hpp"

CSystemState g_sysState;
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {
std::string runCmd(const char* cmd) {
    FILE* p = popen(cmd, "r");
    if (!p) return "";
    char buf[256];
    std::string out;
    while (fgets(buf, sizeof(buf), p)) out += buf;
    pclose(p);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) out.pop_back();
    return out;
}

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
} // namespace

std::string CSystemState::homeDir() {
    const char* h = std::getenv("HOME");
    return h ? std::string(h) : "";
}

std::string CSystemState::iconPath(const std::string& rel) {
    return homeDir() + "/.local/share/goldengate/assets/icones/" + rel;
}

#include <spawn.h>
extern char** environ;

void CSystemState::spawnDetached(const std::string& cmd) {
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID);
    const char* argv[] = {"sh", "-c", cmd.c_str(), nullptr};
    pid_t pid = 0;
    posix_spawnp(&pid, "sh", nullptr, &attr, const_cast<char* const*>(argv), environ);
    posix_spawnattr_destroy(&attr);
}

std::string CSystemState::cleanAppName(const std::string& appClass) {
    if (appClass.empty()) return "Finder";
    std::string id = toLower(appClass);
    if (id.find("chrome") != std::string::npos) return "Chrome";
    if (id.find("firefox") != std::string::npos) return "Firefox";
    if (id.find("nautilus") != std::string::npos || id.find("dolphin") != std::string::npos || id.find("thunar") != std::string::npos) return "Finder";
    if (id.find("kitty") != std::string::npos || id.find("ghostty") != std::string::npos || id.find("alacritty") != std::string::npos) return "Terminal";
    if (id.find("antigravity") != std::string::npos) return "Antigravity";
    if (id.find("code") != std::string::npos) return "VS Code";
    if (id.find("discord") != std::string::npos) return "Discord";
    if (id.find("telegram") != std::string::npos) return "Telegram";
    if (id.find("spotify") != std::string::npos) return "Spotify";
    if (id.find("steam") != std::string::npos) return "Steam";
    if (id.find("calculator") != std::string::npos) return "Calculator";
    if (id.find("calendar") != std::string::npos) return "Calendar";
    if (id.find("weather") != std::string::npos) return "Weather";
    if (id.find("clocks") != std::string::npos) return "Clock";
    if (id.find("loupe") != std::string::npos) return "Photos";
    if (id.find("text-editor") != std::string::npos || id.find("texteditor") != std::string::npos) return "TextEdit";
    if (id.find("systemmonitor") != std::string::npos || id.find("system-monitor") != std::string::npos) return "Activity Monitor";
    auto pos = appClass.rfind('.');
    std::string base = (pos != std::string::npos) ? appClass.substr(pos + 1) : appClass;
    if (!base.empty()) base[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(base[0])));
    return base;
}

std::string CSystemState::resolveAppIconPath(const std::string& appClass) {
    std::string id = toLower(appClass);
    auto tahoe = [](const char* name) { return iconPath(std::string("tahoe/") + name + ".png"); };
    if (id.find("chrome") != std::string::npos) return tahoe("Google Chrome");
    if (id.find("firefox") != std::string::npos) return tahoe("Firefox");
    if (id.find("nautilus") != std::string::npos || id.find("finder") != std::string::npos) return tahoe("Finder");
    if (id.find("kitty") != std::string::npos || id.find("ghostty") != std::string::npos || id.find("alacritty") != std::string::npos) return tahoe("Terminal");
    if (id.find("discord") != std::string::npos) return tahoe("Discord");
    if (id.find("telegram") != std::string::npos) return tahoe("Telegram");
    if (id.find("spotify") != std::string::npos) return tahoe("Spotify");
    if (id.find("steam") != std::string::npos) return tahoe("Steam");
    if (id.find("code") != std::string::npos) return tahoe("Visual Studio Code");
    if (id.find("calculator") != std::string::npos) return tahoe("Calculator");
    if (id.find("calendar") != std::string::npos) return tahoe("Calendar");
    if (id.find("clocks") != std::string::npos) return tahoe("Clock");
    if (id.find("weather") != std::string::npos) return tahoe("Weather");
    if (id.find("loupe") != std::string::npos) return tahoe("Photos");
    if (id.find("text-editor") != std::string::npos || id.find("texteditor") != std::string::npos) return tahoe("TextEdit");
    if (id.find("systemmonitor") != std::string::npos || id.find("system-monitor") != std::string::npos) return tahoe("Activity Monitor");
    if (id.find("obs") != std::string::npos) return tahoe("OBS Studio");
    if (id.find("vlc") != std::string::npos) return tahoe("VLC");
    return tahoe("App Store");
}

void CSystemState::start() {
    if (m_running.exchange(true)) return;
    m_worker = std::thread(&CSystemState::pollLoop, this);
}

void CSystemState::stop() {
    if (!m_running.exchange(false)) return;
    if (m_worker.joinable()) m_worker.join();
}

SSystemSnapshot CSystemState::snapshot() {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_snap;
}

void CSystemState::setKbLayout(const std::string& layout) {
    std::string l = toLower(layout);
    std::lock_guard<std::mutex> lk(m_mtx);
    m_snap.kbLayout = (l.find("persian") != std::string::npos || l.find("iran") != std::string::npos || l.find("fa") != std::string::npos) ? "FA" : "US";
}

void CSystemState::triggerPoll() {
    m_wakePoll.store(true);
}

void CSystemState::pollOnce() {
    SSystemSnapshot next;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        next.kbLayout = m_snap.kbLayout;
    }

    // Clock
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    char clk[64], bigT[16], fullD[64];
    std::strftime(clk, sizeof(clk), "%a %b %-d  %H:%M", &tm);
    std::strftime(bigT, sizeof(bigT), "%H:%M", &tm);
    std::strftime(fullD, sizeof(fullD), "%A, %b %-d", &tm);
    next.clockStr = clk;
    next.timeBigStr = bigT;
    next.dateFullStr = fullD;

    // CPU usage from /proc/stat
    static uint64_t prevTotal = 0, prevIdle = 0;
    {
        std::ifstream fs("/proc/stat");
        std::string cpu;
        uint64_t user = 0, nice = 0, sys = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
        if (fs >> cpu >> user >> nice >> sys >> idle >> iowait >> irq >> softirq >> steal) {
            uint64_t tot = user + nice + sys + idle + iowait + irq + softirq + steal;
            uint64_t idl = idle + iowait;
            if (prevTotal > 0 && tot > prevTotal) {
                uint64_t dTot = tot - prevTotal;
                uint64_t dIdl = idl - prevIdle;
                next.cpuPct = std::clamp(static_cast<int>(((dTot - dIdl) * 100) / dTot), 0, 100);
            }
            prevTotal = tot;
            prevIdle = idl;
        }
    }

    // RAM usage from /proc/meminfo
    {
        std::ifstream fm("/proc/meminfo");
        std::string key;
        uint64_t val = 0;
        std::string unit;
        uint64_t memTotal = 0, memAvail = 0;
        while (fm >> key >> val >> unit) {
            if (key == "MemTotal:") memTotal = val;
            else if (key == "MemAvailable:") memAvail = val;
            if (memTotal && memAvail) break;
        }
        if (memTotal > 0) {
            uint64_t used = memTotal - memAvail;
            next.ramPct = std::clamp(static_cast<int>((used * 100) / memTotal), 0, 100);
            next.ramUsedGb = static_cast<float>(used) / (1024.0f * 1024.0f);
            next.ramTotalGb = static_cast<float>(memTotal) / (1024.0f * 1024.0f);
        }
    }

    // Uptime from /proc/uptime
    {
        std::ifstream fu("/proc/uptime");
        double up = 0.0;
        if (fu >> up) {
            int mins = static_cast<int>(up / 60.0);
            int hrs = mins / 60;
            mins %= 60;
            next.uptimeStr = hrs > 0 ? (std::to_string(hrs) + "h " + std::to_string(mins) + "m") : (std::to_string(mins) + "m");
        }
    }

    // Weather (auto-detected via IP or GGATE_LAT/GGATE_LON/GGATE_CITY, cached 15 min)
    static auto lastWeather = std::chrono::steady_clock::time_point{};
    static std::string cachedTemp = "--°", cachedCity = "Weather", cachedDesc = "", cachedFeels = "";
    static std::string cachedLat, cachedLon;
    auto nowW = std::chrono::steady_clock::now();
    if (lastWeather == std::chrono::steady_clock::time_point{} ||
        std::chrono::duration_cast<std::chrono::minutes>(nowW - lastWeather).count() >= 15) {
        lastWeather = nowW;
        if (cachedLat.empty()) {
            const char* eLat = std::getenv("GGATE_LAT");
            const char* eLon = std::getenv("GGATE_LON");
            const char* eCity = std::getenv("GGATE_CITY");
            if (eLat && eLon) {
                cachedLat = eLat;
                cachedLon = eLon;
                if (eCity) cachedCity = eCity;
            } else {
                std::string loc = runCmd("curl -s --max-time 3 'http://ip-api.com/json/?fields=city,lat,lon' 2>/dev/null");
                auto extractStr = [&](const char* k) -> std::string {
                    auto p = loc.find(k);
                    if (p == std::string::npos) return "";
                    p = loc.find(':', p);
                    auto q1 = loc.find('"', p);
                    auto q2 = (q1 == std::string::npos) ? std::string::npos : loc.find('"', q1 + 1);
                    return (q1 != std::string::npos && q2 != std::string::npos) ? loc.substr(q1 + 1, q2 - q1 - 1) : "";
                };
                auto extractNum = [&](const char* k) -> std::string {
                    auto p = loc.find(k);
                    if (p == std::string::npos) return "";
                    p = loc.find(':', p);
                    if (p == std::string::npos) return "";
                    try { return std::to_string(std::stof(loc.substr(p + 1))); } catch (...) { return ""; }
                };
                std::string c = extractStr("\"city\"");
                std::string la = extractNum("\"lat\"");
                std::string lo = extractNum("\"lon\"");
                if (!c.empty()) cachedCity = c;
                if (!la.empty() && !lo.empty()) { cachedLat = la; cachedLon = lo; }
            }
        }
        std::string wjson = cachedLat.empty() ? "" : runCmd(("curl -s --max-time 3 'https://api.open-meteo.com/v1/forecast?latitude=" + cachedLat + "&longitude=" + cachedLon + "&current=temperature_2m,apparent_temperature,weather_code' 2>/dev/null").c_str());
        auto findNum = [&](const char* k, float& out) -> bool {
            auto p = wjson.find(k);
            if (p == std::string::npos) return false;
            p = wjson.find(':', p);
            if (p == std::string::npos) return false;
            try { out = std::stof(wjson.substr(p + 1)); return true; } catch (...) { return false; }
        };
        float temp = 0.f, feels = 0.f, codeF = 0.f;
        if (findNum("\"temperature_2m\"", temp)) {
            char tb[16];
            std::snprintf(tb, sizeof(tb), "%.0f°", temp);
            cachedTemp = tb;
        }
        if (findNum("\"apparent_temperature\"", feels)) {
            char fb[32];
            std::snprintf(fb, sizeof(fb), "Feels %.0f°", feels);
            cachedFeels = fb;
        }
        if (findNum("\"weather_code\"", codeF)) {
            int c = static_cast<int>(codeF);
            if (c == 0) cachedDesc = "Clear";
            else if (c <= 3) cachedDesc = "Partly Cloudy";
            else if (c <= 48) cachedDesc = "Foggy";
            else if (c <= 67) cachedDesc = "Rain";
            else if (c <= 77) cachedDesc = "Snow";
            else if (c <= 82) cachedDesc = "Showers";
            else cachedDesc = "Storm";
        }
    }
    next.weatherTemp = cachedTemp;
    next.weatherCity = cachedCity;
    next.weatherDesc = cachedDesc;
    next.weatherFeels = cachedFeels;

    // Wi-Fi
    std::string wifi = runCmd("nmcli -t -f ACTIVE,SSID dev wifi 2>/dev/null | grep '^yes:' | head -n1 | cut -d: -f2-");
    if (!wifi.empty()) {
        next.wifiEnabled = true;
        next.wifiSsid = wifi;
    } else {
        std::string radio = runCmd("nmcli radio wifi 2>/dev/null");
        next.wifiEnabled = (radio != "disabled");
        next.wifiSsid = next.wifiEnabled ? "Not Connected" : "Off";
    }

    // Bluetooth
    std::string bt = runCmd("bluetoothctl show 2>/dev/null | awk '/Powered:/ {print $2; exit}'");
    next.btEnabled = (bt == "yes");

    // Volume
    std::string vol = runCmd("wpctl get-volume @DEFAULT_AUDIO_SINK@ 2>/dev/null");
    if (!vol.empty()) {
        float v = 0.5f;
        if (sscanf(vol.c_str(), "Volume: %f", &v) == 1) {
            next.volumePct = std::clamp(static_cast<int>(v * 100.0f + 0.5f), 0, 100);
        }
        next.muted = (vol.find("[MUTED]") != std::string::npos);
    }
    std::string mvol = runCmd("wpctl get-volume @DEFAULT_AUDIO_SOURCE@ 2>/dev/null");
    next.micMuted = (mvol.find("[MUTED]") != std::string::npos);

    // Audio Sinks & Sources
    {
        std::string defSink = runCmd("pactl get-default-sink 2>/dev/null");
        std::string sinksRaw = runCmd("pactl list sinks 2>/dev/null | grep -E '^\\s*(Name:|Description:)'");
        std::istringstream ss(sinksRaw);
        std::string line, curName;
        while (std::getline(ss, line)) {
            auto pN = line.find("Name: ");
            if (pN != std::string::npos) {
                curName = line.substr(pN + 6);
                continue;
            }
            auto pD = line.find("Description: ");
            if (pD != std::string::npos && !curName.empty()) {
                std::string desc = line.substr(pD + 13);
                bool isDef = (curName == defSink);
                if (isDef) next.defaultSinkDesc = desc;
                next.audioSinks.push_back({curName, desc, isDef});
                curName.clear();
            }
        }
    }
    {
        std::string defSrc = runCmd("pactl get-default-source 2>/dev/null");
        std::string srcsRaw = runCmd("pactl list sources 2>/dev/null | grep -E '^\\s*(Name:|Description:)'");
        std::istringstream ss(srcsRaw);
        std::string line, curName;
        while (std::getline(ss, line)) {
            auto pN = line.find("Name: ");
            if (pN != std::string::npos) {
                curName = line.substr(pN + 6);
                continue;
            }
            auto pD = line.find("Description: ");
            if (pD != std::string::npos && !curName.empty()) {
                if (curName.find(".monitor") == std::string::npos) {
                    next.audioSources.push_back({curName, line.substr(pD + 13), curName == defSrc});
                }
                curName.clear();
            }
        }
    }

    // Ethernet, VPN & IP
    {
        std::string devs = runCmd("nmcli -t -f DEVICE,TYPE,STATE,CONNECTION dev status 2>/dev/null");
        std::istringstream ss(devs);
        std::string line;
        while (std::getline(ss, line)) {
            std::vector<std::string> f;
            std::istringstream ls(line);
            std::string tok;
            while (std::getline(ls, tok, ':')) f.push_back(tok);
            if (f.size() >= 4 && f[2].rfind("connected", 0) == 0) {
                if (f[1] == "ethernet" && !next.ethConnected) {
                    next.ethConnected = true;
                    next.ethName = f[3];
                } else if ((f[1] == "tun" || f[1] == "wireguard") && !next.vpnActive) {
                    next.vpnActive = true;
                    next.vpnName = f[3];
                }
            }
        }
        next.ipAddr = runCmd("ip -4 -o addr show scope global 2>/dev/null | awk '{print $4}' | head -n1");
    }

    // Wi-Fi Networks
    if (next.wifiEnabled) {
        std::string wlist = runCmd("nmcli -t -f ACTIVE,SSID,SIGNAL,SECURITY dev wifi list --rescan no 2>/dev/null");
        std::istringstream ss(wlist);
        std::string line;
        while (std::getline(ss, line) && next.wifiNets.size() < 6) {
            std::vector<std::string> f;
            std::istringstream ls(line);
            std::string tok;
            while (std::getline(ls, tok, ':')) f.push_back(tok);
            if (f.size() >= 3 && !f[1].empty()) {
                bool dup = false;
                for (const auto& w : next.wifiNets) if (w.ssid == f[1]) { dup = true; break; }
                if (!dup) {
                    int sig = 0;
                    try { sig = std::stoi(f[2]); } catch (...) {}
                    bool sec = (f.size() >= 4 && !f[3].empty() && f[3] != "--");
                    next.wifiNets.push_back({f[1], sig, f[0] == "yes", sec});
                }
            }
        }
    }

    // Bluetooth Devices
    {
        std::string connRaw = runCmd("bluetoothctl devices Connected 2>/dev/null");
        std::string allRaw = runCmd("bluetoothctl devices 2>/dev/null");
        std::istringstream ss(allRaw);
        std::string line;
        while (std::getline(ss, line) && next.btDevices.size() < 6) {
            if (line.rfind("Device ", 0) == 0 && line.size() > 25) {
                std::string mac = line.substr(7, 17);
                std::string name = line.substr(25);
                bool conn = (connRaw.find(mac) != std::string::npos);
                next.btDevices.push_back({mac, name, conn});
            }
        }
    }

    // Power Profile
    {
        std::string pp = runCmd("powerprofilesctl get 2>/dev/null");
        if (!pp.empty()) next.powerProfile = pp;
    }

    // Static System Info (cached once)
    static bool sysInfoCached = false;
    static std::string sOs = "CachyOS", sKern, sCpu, sGpu;
    if (!sysInfoCached) {
        sysInfoCached = true;
        std::string os = runCmd("grep '^PRETTY_NAME=' /etc/os-release 2>/dev/null | cut -d= -f2- | tr -d '\"'");
        if (!os.empty()) sOs = os;
        sKern = runCmd("uname -r");
        sCpu = runCmd("grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2- | sed 's/^ *//'");
        sGpu = runCmd("lspci 2>/dev/null | grep -iE 'vga|3d' | head -n1 | sed 's/.*: //'");
    }
    next.osName = sOs;
    next.kernelVer = sKern;
    next.cpuModel = sCpu;
    next.gpuModel = sGpu;

    // Brightness
    std::string bri = runCmd("brightnessctl -m 2>/dev/null | cut -d, -f4 | tr -d '%'");
    if (!bri.empty()) {
        try { next.brightnessPct = std::clamp(std::stoi(bri), 5, 100); } catch (...) {}
    }

    // Trash
    std::error_code ec;
    fs::path trashDir = fs::path(homeDir()) / ".local/share/Trash/files";
    next.trashFull = fs::exists(trashDir, ec) && !fs::is_empty(trashDir, ec);

    // Media
    std::string mStatus = runCmd("playerctl status 2>/dev/null");
    next.mediaPlaying = (mStatus == "Playing");
    if (mStatus == "Playing" || mStatus == "Paused") {
        std::string title = runCmd("playerctl metadata title 2>/dev/null");
        std::string artist = runCmd("playerctl metadata artist 2>/dev/null");
        next.mediaTitle = title.empty() ? "Playing" : title;
        next.mediaArtist = artist;
    } else {
        next.mediaTitle = "Not Playing";
        next.mediaArtist = "";
    }

    std::lock_guard<std::mutex> lk(m_mtx);
    m_snap = std::move(next);
}

void CSystemState::pollLoop() {
    while (m_running.load()) {
        m_wakePoll.store(false);
        pollOnce();
        for (int i = 0; i < 20 && m_running.load() && !m_wakePoll.load(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
}
