#include "SystemState.hpp"
#include "CairoTex.hpp"

CSystemState g_sysState;
#include <hyprland/src/plugins/PluginAPI.hpp>
#include "MainLoopDispatch.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <sstream>
#include <sys/utsname.h>
#include <sys/wait.h>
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

std::string trimWs(std::string s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string shellSingleQuoteEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    return out;
}

int readBrightnessSysfs() {
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/sys/class/backlight", ec)) {
        std::ifstream fb(entry.path() / "brightness");
        std::ifstream fm(entry.path() / "max_brightness");
        long cur = 0, mx = 0;
        if ((fb >> cur) && (fm >> mx) && mx > 0) {
            return std::clamp(static_cast<int>((cur * 100L + mx / 2) / mx), 1, 100);
        }
    }
    return -1;
}
} // namespace

std::string CSystemState::homeDir() {
    const char* h = std::getenv("HOME");
    return h ? std::string(h) : "";
}

std::string CSystemState::iconPath(const std::string& rel) {
    return homeDir() + "/.local/share/goldengate/assets/icones/" + rel;
}

#include <condition_variable>
#include <deque>
#include <sys/wait.h>
#include <unistd.h>

namespace {
void closeInheritedFds() {
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
        dup2(devnull, STDIN_FILENO);
        dup2(devnull, STDOUT_FILENO);
        dup2(devnull, STDERR_FILENO);
        if (devnull > STDERR_FILENO) close(devnull);
    }
    if (close_range(3, ~0U, 0) != 0) {
        for (int fd = 3; fd < 1024; ++fd) close(fd);
    }
}

void runDetachedNow(const std::string& cmd) {
    if (cmd.empty()) return;

    std::vector<std::string> args;
    std::vector<char*> argv;
    const bool hasMeta = (cmd.find_first_of("|&;<>()$`\\\"'*?~") != std::string::npos);
    bool direct = false;
    if (!hasMeta) {
        std::istringstream iss(cmd);
        std::string tok;
        while (iss >> tok) args.push_back(std::move(tok));
        if (!args.empty() && args[0].find('=') == std::string::npos) {
            argv.reserve(args.size() + 1);
            for (auto& a : args) argv.push_back(a.data());
            argv.push_back(nullptr);
            direct = true;
        }
    }

    const char* shArgv[] = {"sh", "-c", cmd.c_str(), nullptr};
    char* const* execArgv = direct ? argv.data() : const_cast<char* const*>(shArgv);
    const char* execFile = direct ? argv[0] : "sh";

    pid_t p1 = fork();
    if (p1 == 0) {
        pid_t p2 = fork();
        if (p2 == 0) {
            setsid();
            closeInheritedFds();
            execvp(execFile, execArgv);
            _exit(127);
        }
        _exit(0);
    } else if (p1 > 0) {
        waitpid(p1, nullptr, 0);
    }
}

std::mutex g_spawnMtx;
std::condition_variable g_spawnCv;
std::deque<std::string> g_spawnQueue;
bool g_spawnRunning = false;
std::thread g_spawnThread;

void startSpawnWorker() {
    std::lock_guard<std::mutex> lk(g_spawnMtx);
    if (g_spawnRunning) return;
    g_spawnRunning = true;
    g_spawnThread = std::thread([]() {
        for (;;) {
            std::string cmd;
            {
                std::unique_lock<std::mutex> lk(g_spawnMtx);
                g_spawnCv.wait(lk, []() { return !g_spawnQueue.empty() || !g_spawnRunning; });
                if (g_spawnQueue.empty() && !g_spawnRunning) break;
                cmd = std::move(g_spawnQueue.front());
                g_spawnQueue.pop_front();
            }
            runDetachedNow(cmd);
        }
    });
}

void stopSpawnWorker() {
    std::thread toJoin;
    {
        std::lock_guard<std::mutex> lk(g_spawnMtx);
        if (!g_spawnRunning) return;
        g_spawnRunning = false;
        toJoin = std::move(g_spawnThread);
    }
    g_spawnCv.notify_all();
    if (toJoin.joinable()) toJoin.join();
}
} // namespace

void CSystemState::spawnDetached(const std::string& cmd) {
    if (cmd.empty()) return;
    {
        std::lock_guard<std::mutex> lk(g_spawnMtx);
        if (g_spawnRunning) {
            g_spawnQueue.push_back(cmd);
            g_spawnCv.notify_one();
            return;
        }
    }
    runDetachedNow(cmd);
}

void CSystemState::hyprDispatch(const std::string& dispatcher, const std::string& arg) {
    HyprlandAPI::invokeHyprctlCommand("dispatch", arg.empty() ? dispatcher : (dispatcher + " " + arg));
}

void CSystemState::hyprKeyword(const std::string& key, const std::string& val) {
    HyprlandAPI::invokeHyprctlCommand("keyword", key + " " + val);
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

void CSystemState::initFastSnapshot() {
    SSystemSnapshot next;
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

    struct utsname uts{};
    if (uname(&uts) == 0) next.kernelVer = uts.release;

    {
        std::ifstream f("/etc/os-release");
        std::string line;
        while (std::getline(f, line)) {
            if (line.rfind("PRETTY_NAME=", 0) == 0) {
                std::string v = line.substr(12);
                if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
                if (!v.empty()) next.osName = v;
                break;
            }
        }
    }
    {
        std::ifstream f("/proc/cpuinfo");
        std::string line;
        while (std::getline(f, line)) {
            if (line.rfind("model name", 0) == 0) {
                auto p = line.find(':');
                if (p != std::string::npos) {
                    std::string v = line.substr(p + 1);
                    size_t s = v.find_first_not_of(" \t");
                    next.cpuModel = (s == std::string::npos) ? "" : v.substr(s);
                }
                break;
            }
        }
    }
    {
        std::ifstream fw(homeDir() + "/.cache/goldengate/weather.cache");
        if (fw.is_open()) {
            std::getline(fw, next.weatherTemp);
            std::getline(fw, next.weatherCity);
            std::getline(fw, next.weatherDesc);
            std::getline(fw, next.weatherFeels);
        }
    }

    std::lock_guard<std::mutex> lk(m_mtx);
    m_snap = std::move(next);
}

void CSystemState::start() {
    if (m_running.exchange(true)) return;
    startSpawnWorker();
    initFastSnapshot();
    m_worker = std::thread(&CSystemState::pollLoop, this);
    m_audioMonThread = std::thread(&CSystemState::audioMonitorLoop, this);
}

void CSystemState::stop() {
    if (!m_running.exchange(false)) return;
    if (m_keepAwakePid > 0) {
        kill(m_keepAwakePid, SIGTERM);
        waitpid(m_keepAwakePid, nullptr, WNOHANG);
        m_keepAwakePid = -1;
    }
    if (m_nightShiftPid > 0) {
        kill(m_nightShiftPid, SIGTERM);
        waitpid(m_nightShiftPid, nullptr, WNOHANG);
        m_nightShiftPid = -1;
    }
    if (m_audioMonPid > 0) {
        kill(m_audioMonPid, SIGTERM);
        waitpid(m_audioMonPid, nullptr, WNOHANG);
        m_audioMonPid = -1;
    }
    if (m_worker.joinable()) m_worker.join();
    if (m_audioMonThread.joinable()) m_audioMonThread.join();
    stopSpawnWorker();
}

SSystemSnapshot CSystemState::snapshot() {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_snap;
}

void CSystemState::setKbLayout(const std::string& layout) {
    std::string l = toLower(trimWs(layout));
    std::string code = "US";
    if (l.find("persian") != std::string::npos || l.find("iran") != std::string::npos || l.find("fa") != std::string::npos) {
        code = "FA";
    } else if (l.find("english") != std::string::npos || l == "us" || l.rfind("us ", 0) == 0) {
        code = "US";
    } else if (!l.empty()) {
        std::string letters;
        for (char c : l) {
            if (std::isalpha(static_cast<unsigned char>(c))) {
                letters += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                if (letters.size() == 2) break;
            }
        }
        if (!letters.empty()) code = letters;
    }
    std::lock_guard<std::mutex> lk(m_mtx);
    m_snap.kbLayout = code;
}

void CSystemState::triggerPoll() {
    m_wakePoll.store(true);
}

void CSystemState::setDetailedPoll(bool active) {
    bool prev = m_detailedPoll.exchange(active);
    if (active && !prev) triggerPoll();
}

void CSystemState::setMediaVisible(bool visible) {
    m_mediaVisible.store(visible);
}

void CSystemState::setKeepAwake(bool on) {
    if (on && m_keepAwakePid > 0 && kill(m_keepAwakePid, 0) == 0) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_snap.keepAwakeActive = true;
        return;
    }
    if (m_keepAwakePid > 0) {
        kill(m_keepAwakePid, SIGTERM);
        waitpid(m_keepAwakePid, nullptr, WNOHANG);
        m_keepAwakePid = -1;
    }
    if (on) {
        pid_t pid = fork();
        if (pid == 0) {
            setsid();
            closeInheritedFds();
            execlp("systemd-inhibit", "systemd-inhibit", "--what=idle:sleep", "--who=GoldenGate", "--why=Keep Awake", "sleep", "infinity", nullptr);
            _exit(127);
        } else if (pid > 0) {
            m_keepAwakePid = pid;
        }
    }
    std::lock_guard<std::mutex> lk(m_mtx);
    m_snap.keepAwakeActive = on;
}

void CSystemState::setNightShift(bool on, int tempK) {
    if (m_nightShiftPid > 0) {
        kill(m_nightShiftPid, SIGTERM);
        waitpid(m_nightShiftPid, nullptr, WNOHANG);
        m_nightShiftPid = -1;
    }
    if (on) {
        std::string tStr = std::to_string(std::clamp(tempK, 2500, 6500));
        pid_t pid = fork();
        if (pid == 0) {
            setsid();
            closeInheritedFds();
            execlp("hyprsunset", "hyprsunset", "-t", tStr.c_str(), nullptr);
            _exit(127);
        } else if (pid > 0) {
            m_nightShiftPid = pid;
        }
    }
    std::lock_guard<std::mutex> lk(m_mtx);
    m_snap.nightShiftActive = on;
}

void CSystemState::setGameMode(bool on) {
    hyprKeyword("animations:enabled", on ? "0" : "1");
    hyprKeyword("decoration:shadow:enabled", on ? "0" : "1");
    spawnDetached(on ? "powerprofilesctl set performance" : "powerprofilesctl set balanced");
    std::lock_guard<std::mutex> lk(m_mtx);
    m_snap.gameModeActive = on;
}

void CSystemState::setAirplaneMode(bool on) {
    spawnDetached(on ? "nmcli radio all off; bluetoothctl power off" : "nmcli radio all on; bluetoothctl power on");
    triggerPoll();
}

void CSystemState::setWeatherCity(const std::string& city) {
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_customWeatherCity = city;
    }
    m_forceWeather.store(true);
    triggerPoll();
}

void CSystemState::refreshWeather() {
    m_forceWeather.store(true);
    triggerPoll();
}

void CSystemState::setOsdCallback(OsdCallback cb) {
    std::lock_guard<std::mutex> lk(m_osdCbMtx);
    m_osdCb = std::move(cb);
}

void CSystemState::setDefaultSink(const std::string& name) {
    if (name.empty()) return;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        for (auto& d : m_snap.audioSinks) {
            d.isDefault = (d.name == name);
            if (d.isDefault) m_snap.defaultSinkDesc = d.desc;
        }
    }
    std::string esc = shellSingleQuoteEscape(name);
    std::thread([this, esc]() {
        runCmd(("pactl set-default-sink '" + esc + "' 2>/dev/null; for i in $(pactl list short sink-inputs 2>/dev/null | awk '{print $1}'); do pactl move-sink-input \"$i\" '" + esc + "' 2>/dev/null; done").c_str());
        triggerPoll();
        if (m_running.load()) postDamageMonitor();
    }).detach();
}

void CSystemState::setDefaultSource(const std::string& name) {
    if (name.empty()) return;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        for (auto& d : m_snap.audioSources) {
            d.isDefault = (d.name == name);
        }
    }
    std::string esc = shellSingleQuoteEscape(name);
    std::thread([this, esc]() {
        runCmd(("pactl set-default-source '" + esc + "' 2>/dev/null").c_str());
        triggerPoll();
        if (m_running.load()) postDamageMonitor();
    }).detach();
}

void CSystemState::checkBrightnessNow(bool emitOsd) {
    int pct = readBrightnessSysfs();
    if (pct < 0) {
        std::string bri = runCmd("brightnessctl -m 2>/dev/null | cut -d, -f4 | tr -d '%'");
        if (!bri.empty()) {
            try { pct = std::clamp(std::stoi(bri), 1, 100); } catch (...) {}
        }
    }
    if (pct < 0) return;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_snap.brightnessPct != pct) {
            m_snap.brightnessPct = pct;
            changed = true;
        }
    }
    if (emitOsd && changed && m_baselineReady.load()) {
        OsdCallback cb;
        { std::lock_guard<std::mutex> lk(m_osdCbMtx); cb = m_osdCb; }
        if (cb && m_running.load()) {
            postToMainLoop([cb, pct]() {
                cb(EOsdEvent::Brightness, pct, false);
            });
        }
    }
}

void CSystemState::pollOnce(bool includeSlow) {
    SSystemSnapshot next;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        next = m_snap;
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

    // Weather (async background fetch every 15 min, cached on disk)
    static auto lastWeather = std::chrono::steady_clock::time_point{};
    static std::atomic<bool> weatherFetching{false};
    auto nowW = std::chrono::steady_clock::now();
    bool forceW = m_forceWeather.exchange(false);
    if (!weatherFetching.load() &&
        (forceW || lastWeather == std::chrono::steady_clock::time_point{} ||
         std::chrono::duration_cast<std::chrono::minutes>(nowW - lastWeather).count() >= 15)) {
        lastWeather = nowW;
        weatherFetching.store(true);
        std::string customCity;
        {
            std::lock_guard<std::mutex> lk(m_mtx);
            customCity = m_customWeatherCity;
        }
        std::thread([this, customCity]() {
            auto urlEnc = [](const std::string& s) -> std::string {
                std::string o;
                char buf[4];
                for (unsigned char c : s) {
                    if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += static_cast<char>(c);
                    else if (c == ' ') o += "%20";
                    else { std::snprintf(buf, sizeof(buf), "%%%02X", c); o += buf; }
                }
                return o;
            };
            auto extractStr = [](const std::string& src, const char* k) -> std::string {
                auto p = src.find(k);
                if (p == std::string::npos) return "";
                p = src.find(':', p);
                auto q1 = src.find('"', p);
                auto q2 = (q1 == std::string::npos) ? std::string::npos : src.find('"', q1 + 1);
                return (q1 != std::string::npos && q2 != std::string::npos) ? src.substr(q1 + 1, q2 - q1 - 1) : "";
            };
            auto extractNum = [](const std::string& src, const char* k) -> std::string {
                auto p = src.find(k);
                if (p == std::string::npos) return "";
                p = src.find(':', p);
                if (p == std::string::npos) return "";
                try { return std::to_string(std::stof(src.substr(p + 1))); } catch (...) { return ""; }
            };
            std::string lat, lon, city = "Weather", temp = "--°", desc, feels;
            if (!customCity.empty()) {
                std::string geo = runCmd(("curl -s --max-time 3 'https://geocoding-api.open-meteo.com/v1/search?name=" + urlEnc(customCity) + "&count=1' 2>/dev/null").c_str());
                std::string c = extractStr(geo, "\"name\"");
                std::string la = extractNum(geo, "\"latitude\"");
                std::string lo = extractNum(geo, "\"longitude\"");
                if (!la.empty() && !lo.empty()) {
                    lat = la; lon = lo;
                    city = c.empty() ? customCity : c;
                }
            }
            if (lat.empty()) {
                const char* eLat = std::getenv("GGATE_LAT");
                const char* eLon = std::getenv("GGATE_LON");
                const char* eCity = std::getenv("GGATE_CITY");
                if (eLat && eLon) {
                    lat = eLat; lon = eLon;
                    if (eCity) city = eCity;
                } else {
                    std::string loc = runCmd("curl -s --max-time 3 'http://ip-api.com/json/?fields=city,lat,lon' 2>/dev/null");
                    std::string c = extractStr(loc, "\"city\"");
                    std::string la = extractNum(loc, "\"lat\"");
                    std::string lo = extractNum(loc, "\"lon\"");
                    if (!c.empty()) city = c;
                    if (!la.empty() && !lo.empty()) { lat = la; lon = lo; }
                }
            }
            std::string wjson = lat.empty() ? "" : runCmd(("curl -s --max-time 4 'https://api.open-meteo.com/v1/forecast?latitude=" + lat + "&longitude=" + lon + "&current=temperature_2m,apparent_temperature,weather_code,is_day&hourly=temperature_2m,weather_code,is_day&daily=temperature_2m_max,temperature_2m_min,weather_code&forecast_days=5&timezone=auto' 2>/dev/null").c_str());
            auto findSection = [&](const char* sec) -> size_t {
                auto p = wjson.find(sec);
                return p == std::string::npos ? 0 : p;
            };
            auto findNumFrom = [&](size_t start, const char* k, float& out) -> bool {
                auto p = wjson.find(k, start);
                if (p == std::string::npos) return false;
                p = wjson.find(':', p);
                if (p == std::string::npos) return false;
                try { out = std::stof(wjson.substr(p + 1)); return true; } catch (...) { return false; }
            };
            auto parseFloatArr = [&](size_t start, const char* k) -> std::vector<float> {
                std::vector<float> out;
                auto p = wjson.find(k, start);
                if (p == std::string::npos) return out;
                p = wjson.find('[', p);
                auto e = (p == std::string::npos) ? std::string::npos : wjson.find(']', p);
                if (p == std::string::npos || e == std::string::npos) return out;
                std::istringstream ss(wjson.substr(p + 1, e - p - 1));
                std::string tok;
                while (std::getline(ss, tok, ',')) {
                    try { out.push_back(std::stof(tok)); } catch (...) { out.push_back(0.f); }
                }
                return out;
            };
            auto parseStrArr = [&](size_t start, const char* k) -> std::vector<std::string> {
                std::vector<std::string> out;
                auto p = wjson.find(k, start);
                if (p == std::string::npos) return out;
                p = wjson.find('[', p);
                auto e = (p == std::string::npos) ? std::string::npos : wjson.find(']', p);
                if (p == std::string::npos || e == std::string::npos) return out;
                std::string sub = wjson.substr(p + 1, e - p - 1);
                size_t cur = 0;
                while (cur < sub.size()) {
                    auto q1 = sub.find('"', cur);
                    auto q2 = (q1 == std::string::npos) ? std::string::npos : sub.find('"', q1 + 1);
                    if (q1 == std::string::npos || q2 == std::string::npos) break;
                    out.push_back(sub.substr(q1 + 1, q2 - q1 - 1));
                    cur = q2 + 1;
                }
                return out;
            };

            size_t curSec = findSection("\"current\"");
            float tf = 0.f, ff = 0.f, cf = 0.f, df = 1.f;
            if (findNumFrom(curSec, "\"temperature_2m\"", tf)) {
                char tb[16]; std::snprintf(tb, sizeof(tb), "%.0f°", tf); temp = tb;
            }
            if (findNumFrom(curSec, "\"apparent_temperature\"", ff)) {
                char fb[32]; std::snprintf(fb, sizeof(fb), "Feels %.0f°", ff); feels = fb;
            }
            int wCode = 0;
            if (findNumFrom(curSec, "\"weather_code\"", cf)) {
                wCode = static_cast<int>(cf);
                if (wCode == 0) desc = "Clear";
                else if (wCode <= 3) desc = "Partly Cloudy";
                else if (wCode <= 48) desc = "Foggy";
                else if (wCode <= 67) desc = "Rain";
                else if (wCode <= 77) desc = "Snow";
                else if (wCode <= 82) desc = "Showers";
                else desc = "Storm";
            }
            findNumFrom(curSec, "\"is_day\"", df);

            size_t hrSec = findSection("\"hourly\"");
            auto hTimes = parseStrArr(hrSec, "\"time\"");
            auto hTemps = parseFloatArr(hrSec, "\"temperature_2m\"");
            auto hCodes = parseFloatArr(hrSec, "\"weather_code\"");
            auto hDay = parseFloatArr(hrSec, "\"is_day\"");
            std::time_t nowT = std::time(nullptr);
            std::tm nowTm{};
            localtime_r(&nowT, &nowTm);
            char nowPrefix[32];
            std::snprintf(nowPrefix, sizeof(nowPrefix), "%04d-%02d-%02dT%02d", nowTm.tm_year + 1900, nowTm.tm_mon + 1, nowTm.tm_mday, nowTm.tm_hour);
            size_t startHr = 0;
            for (size_t i = 0; i < hTimes.size(); ++i) {
                if (hTimes[i].rfind(nowPrefix, 0) == 0) { startHr = i; break; }
            }
            std::vector<SWeatherHour> hourly;
            for (size_t i = startHr; i < hTimes.size() && hourly.size() < 6; ++i) {
                SWeatherHour wh;
                if (i == startHr) wh.label = "Now";
                else if (hTimes[i].size() >= 13) {
                    int hr = std::atoi(hTimes[i].substr(11, 2).c_str());
                    int h12 = hr % 12; if (h12 == 0) h12 = 12;
                    wh.label = std::to_string(h12) + (hr >= 12 ? "PM" : "AM");
                }
                wh.tempC = (i < hTemps.size()) ? hTemps[i] : tf;
                wh.code = (i < hCodes.size()) ? static_cast<int>(hCodes[i]) : wCode;
                wh.isDay = (i < hDay.size()) ? (hDay[i] > 0.5f) : true;
                hourly.push_back(std::move(wh));
            }

            size_t dySec = findSection("\"daily\"");
            auto dTimes = parseStrArr(dySec, "\"time\"");
            auto dHigh = parseFloatArr(dySec, "\"temperature_2m_max\"");
            auto dLow = parseFloatArr(dySec, "\"temperature_2m_min\"");
            auto dCodes = parseFloatArr(dySec, "\"weather_code\"");
            std::vector<SWeatherDay> daily;
            static const char* kDays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
            for (size_t i = 0; i < dTimes.size() && i < 5; ++i) {
                SWeatherDay wd;
                if (i == 0) wd.dayName = "Today";
                else if (dTimes[i].size() >= 10) {
                    std::tm dtm{};
                    dtm.tm_year = std::atoi(dTimes[i].substr(0, 4).c_str()) - 1900;
                    dtm.tm_mon = std::atoi(dTimes[i].substr(5, 2).c_str()) - 1;
                    dtm.tm_mday = std::atoi(dTimes[i].substr(8, 2).c_str());
                    std::mktime(&dtm);
                    wd.dayName = kDays[std::clamp(dtm.tm_wday, 0, 6)];
                }
                wd.highC = (i < dHigh.size()) ? dHigh[i] : tf;
                wd.lowC = (i < dLow.size()) ? dLow[i] : tf;
                wd.code = (i < dCodes.size()) ? static_cast<int>(dCodes[i]) : wCode;
                daily.push_back(std::move(wd));
            }

            {
                std::error_code ec;
                fs::create_directories(homeDir() + "/.cache/goldengate", ec);
                std::ofstream fw(homeDir() + "/.cache/goldengate/weather.cache");
                if (fw.is_open()) fw << temp << "\n" << city << "\n" << desc << "\n" << feels << "\n";
            }
            {
                std::lock_guard<std::mutex> lk(m_mtx);
                m_snap.weatherTemp = temp;
                m_snap.weatherCity = city;
                m_snap.weatherDesc = desc;
                m_snap.weatherFeels = feels;
                m_snap.weatherCode = wCode;
                m_snap.weatherIsDay = (df > 0.5f);
                m_snap.weatherTempC = tf;
                m_snap.weatherHighC = !daily.empty() ? daily[0].highC : tf;
                m_snap.weatherLowC = !daily.empty() ? daily[0].lowC : tf;
                m_snap.weatherHourly = std::move(hourly);
                m_snap.weatherDaily = std::move(daily);
            }
            weatherFetching.store(false);
        }).detach();
    }

    // Recording status (zero-fork PID check)
    {
        next.isRecording = false;
        next.recSeconds = 0;
        std::string recDir = homeDir() + "/.cache/goldengate/recording";
        std::ifstream fp(recDir + "/rec_pid");
        pid_t rpid = 0;
        if (fp >> rpid && rpid > 0 && kill(rpid, 0) == 0) {
            next.isRecording = true;
            std::ifstream fe(recDir + "/rec_start_epoch");
            long long epoch = 0;
            if (fe >> epoch && epoch > 0) {
                next.recSeconds = std::max(0, static_cast<int>(std::time(nullptr) - epoch));
            }
            std::ifstream fb(recDir + "/rec_backend");
            std::getline(fb, next.recBackend);
        }
    }

    if (includeSlow) {
        static int slowTick = 0;
        const bool needDetails = !m_baselineReady.load() || m_detailedPoll.load() || m_forceTopologyPoll.exchange(false);
        const bool checkStatusIcons = needDetails || (slowTick % 2 == 0);
        slowTick++;

        if (checkStatusIcons) {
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
        }

        if (!m_baselineReady.load() || needDetails) {
            // Volume (steady-state is live via pactl subscribe)
            std::string vol = runCmd("wpctl get-volume @DEFAULT_AUDIO_SINK@ 2>/dev/null");
            if (!vol.empty()) {
                float v = 0.5f;
                if (sscanf(vol.c_str(), "Volume: %f", &v) == 1) {
                    next.volumePct = std::clamp(static_cast<int>(v * 100.0f + 0.5f), 0, 150);
                }
                next.muted = (vol.find("[MUTED]") != std::string::npos);
            }
            std::string mvol = runCmd("wpctl get-volume @DEFAULT_AUDIO_SOURCE@ 2>/dev/null");
            next.micMuted = (mvol.find("[MUTED]") != std::string::npos);
        }

    if (needDetails) {

    // Audio Sinks & Sources
    next.audioSinks.clear();
    {
        std::string defSink = trimWs(runCmd("pactl get-default-sink 2>/dev/null"));
        if (defSink.empty() || defSink.front() == '@') {
            defSink = trimWs(runCmd("pactl info 2>/dev/null | sed -n 's/^Default Sink: //p'"));
        }
        std::string sinksRaw = runCmd("pactl list sinks 2>/dev/null | grep -E '^\\s*(Name:|Description:)'");
        std::istringstream ss(sinksRaw);
        std::string line, curName;
        while (std::getline(ss, line)) {
            auto pN = line.find("Name: ");
            if (pN != std::string::npos) {
                curName = trimWs(line.substr(pN + 6));
                continue;
            }
            auto pD = line.find("Description: ");
            if (pD != std::string::npos && !curName.empty()) {
                std::string desc = trimWs(line.substr(pD + 13));
                bool isDef = (!defSink.empty() && curName == defSink);
                if (isDef) next.defaultSinkDesc = desc;
                next.audioSinks.push_back({curName, desc, isDef});
                curName.clear();
            }
        }
    }
    next.audioSources.clear();
    {
        std::string defSrc = trimWs(runCmd("pactl get-default-source 2>/dev/null"));
        if (defSrc.empty() || defSrc.front() == '@') {
            defSrc = trimWs(runCmd("pactl info 2>/dev/null | sed -n 's/^Default Source: //p'"));
        }
        std::string srcsRaw = runCmd("pactl list sources 2>/dev/null | grep -E '^\\s*(Name:|Description:)'");
        std::istringstream ss(srcsRaw);
        std::string line, curName;
        while (std::getline(ss, line)) {
            auto pN = line.find("Name: ");
            if (pN != std::string::npos) {
                curName = trimWs(line.substr(pN + 6));
                continue;
            }
            auto pD = line.find("Description: ");
            if (pD != std::string::npos && !curName.empty()) {
                if (curName.find(".monitor") == std::string::npos) {
                    std::string desc = trimWs(line.substr(pD + 13));
                    next.audioSources.push_back({curName, desc, !defSrc.empty() && curName == defSrc});
                }
                curName.clear();
            }
        }
    }

    // Ethernet, VPN & IP
    next.ethConnected = false;
    next.ethName.clear();
    next.vpnActive = false;
    next.vpnName.clear();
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
    next.wifiNets.clear();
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
    next.btDevices.clear();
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

    // Monitors (hyprctl monitors -j)
    {
        std::string mjson = runCmd("hyprctl monitors -j 2>/dev/null");
        next.monitors.clear();
        size_t pos = 0;
        while ((pos = mjson.find("\"name\":", pos)) != std::string::npos) {
            SMonitorInfo mi;
            auto q1 = mjson.find('"', pos + 7);
            auto q2 = (q1 == std::string::npos) ? std::string::npos : mjson.find('"', q1 + 1);
            if (q1 != std::string::npos && q2 != std::string::npos) mi.name = mjson.substr(q1 + 1, q2 - q1 - 1);
            auto findInt = [&](const char* k, int& out) {
                auto p = mjson.find(k, pos);
                if (p != std::string::npos && p < pos + 450) {
                    p = mjson.find(':', p);
                    if (p != std::string::npos) try { out = std::stoi(mjson.substr(p + 1)); } catch (...) {}
                }
            };
            auto findFlt = [&](const char* k, float& out) {
                auto p = mjson.find(k, pos);
                if (p != std::string::npos && p < pos + 450) {
                    p = mjson.find(':', p);
                    if (p != std::string::npos) try { out = std::stof(mjson.substr(p + 1)); } catch (...) {}
                }
            };
            findInt("\"width\":", mi.width);
            findInt("\"height\":", mi.height);
            findFlt("\"refreshRate\":", mi.refreshHz);
            findFlt("\"scale\":", mi.scale);
            if (!mi.name.empty()) next.monitors.push_back(std::move(mi));
            pos += 8;
        }
    }
    } // end needDetails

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
    {
        int prevBri = next.brightnessPct;
        int briPct = readBrightnessSysfs();
        if (briPct < 0) {
            std::string bri = runCmd("brightnessctl -m 2>/dev/null | cut -d, -f4 | tr -d '%'");
            if (!bri.empty()) {
                try { briPct = std::clamp(std::stoi(bri), 1, 100); } catch (...) {}
            }
        }
        if (briPct >= 0) {
            next.brightnessPct = briPct;
            if (m_baselineReady.load() && briPct != prevBri) {
                OsdCallback cb;
                { std::lock_guard<std::mutex> lk(m_osdCbMtx); cb = m_osdCb; }
                if (cb && m_running.load()) {
                    postToMainLoop([cb, briPct]() {
                        cb(EOsdEvent::Brightness, briPct, false);
                    });
                }
            }
        }
    }

    // Battery (/sys/class/power_supply/BAT*)
    next.hasBattery = false;
    {
        std::error_code bec;
        for (const auto& entry : fs::directory_iterator("/sys/class/power_supply", bec)) {
            std::string name = entry.path().filename().string();
            if (name.rfind("BAT", 0) == 0) {
                std::ifstream fc(entry.path() / "capacity");
                std::ifstream fsSt(entry.path() / "status");
                int cap = 100;
                std::string st;
                if (fc >> cap) {
                    std::getline(fsSt, st);
                    next.hasBattery = true;
                    next.batteryPct = std::clamp(cap, 0, 100);
                    next.batteryStatus = st;
                    next.batteryCharging = (st == "Charging" || st == "Full");
                    break;
                }
            }
        }
    }

    // User Info (cached once)
    static bool userCached = false;
    static std::string sUser, sFull, sAvatar;
    if (!userCached) {
        userCached = true;
        if (struct passwd* pw = getpwuid(getuid())) {
            sUser = pw->pw_name ? pw->pw_name : "";
            std::string gecos = pw->pw_gecos ? pw->pw_gecos : "";
            auto comma = gecos.find(',');
            sFull = (comma == std::string::npos) ? gecos : gecos.substr(0, comma);
            if (sFull.empty()) sFull = sUser;
        }
        std::error_code aec;
        std::string f1 = homeDir() + "/.face";
        std::string f2 = "/var/lib/AccountsService/icons/" + sUser;
        if (fs::exists(f1, aec)) sAvatar = f1;
        else if (!sUser.empty() && fs::exists(f2, aec)) sAvatar = f2;
    }
    next.userName = sUser;
    next.userFullName = sFull;
    next.userAvatarPath = sAvatar;

    m_baselineReady.store(true);
    } // end includeSlow

    // Trash
    std::error_code ec;
    fs::path trashDir = fs::path(homeDir()) / ".local/share/Trash/files";
    next.trashFull = fs::exists(trashDir, ec) && !fs::is_empty(trashDir, ec);

    // Media (MPRIS via playerctl)
    static int mediaSkip = 0;
    static bool hadPlayer = false;
    bool runMediaPoll = hadPlayer || m_detailedPoll.load() || m_mediaVisible.load() || (++mediaSkip % 3 == 0);
    std::string meta = runMediaPoll ? runCmd("playerctl metadata --format '{{status}}\t{{title}}\t{{artist}}\t{{album}}\t{{mpris:artUrl}}\t{{mpris:length}}' 2>/dev/null") : "";
    if (!runMediaPoll) {
        // Keep previous media state untouched when skipped
    } else if (!meta.empty()) {
        std::vector<std::string> parts;
        size_t start = 0;
        for (int k = 0; k < 5; ++k) {
            auto tab = meta.find('\t', start);
            if (tab == std::string::npos) break;
            parts.push_back(meta.substr(start, tab - start));
            start = tab + 1;
        }
        parts.push_back(start <= meta.size() ? meta.substr(start) : "");
        if (parts.size() >= 6 && (parts[0] == "Playing" || parts[0] == "Paused")) {
            hadPlayer = true;
            next.mediaHasPlayer = true;
            next.mediaPlaying = (parts[0] == "Playing");
            next.mediaTitle = parts[1].empty() ? "Playing" : parts[1];
            next.mediaArtist = parts[2];
            next.mediaAlbum = parts[3];
            next.mediaArtUrl = parts[4];
            try { next.mediaLengthSec = static_cast<float>(std::stoll(parts[5])) / 1000000.0f; } catch (...) { next.mediaLengthSec = 0.f; }
            if (m_mediaVisible.load() || m_detailedPoll.load()) {
                std::string psl = runCmd("printf '%s\\t%s\\t%s' \"$(playerctl position 2>/dev/null)\" \"$(playerctl shuffle 2>/dev/null)\" \"$(playerctl loop 2>/dev/null)\"");
                size_t t1 = psl.find('\t');
                size_t t2 = (t1 == std::string::npos) ? std::string::npos : psl.find('\t', t1 + 1);
                std::string posS = (t1 == std::string::npos) ? psl : psl.substr(0, t1);
                std::string shufS = (t1 != std::string::npos && t2 != std::string::npos) ? psl.substr(t1 + 1, t2 - t1 - 1) : "";
                std::string loopS = (t2 != std::string::npos) ? psl.substr(t2 + 1) : "";
                try { next.mediaPositionSec = std::max(0.f, std::stof(posS)); } catch (...) { next.mediaPositionSec = 0.f; }
                next.mediaPosSyncedAt = std::chrono::steady_clock::now();
                next.mediaShuffle = (shufS == "On");
                next.mediaLoop = (loopS == "Track") ? 1 : (loopS == "Playlist" ? 2 : 0);
            }

            // Album art resolve & dominant color
            if (next.mediaArtUrl != m_lastArtUrl) {
                m_lastArtUrl = next.mediaArtUrl;
                next.mediaArtPath.clear();
                next.mediaArtHasTint = false;
                if (next.mediaArtUrl.rfind("file://", 0) == 0) {
                    next.mediaArtPath = next.mediaArtUrl.substr(7);
                    next.mediaArtHasTint = CCairoTexCache::extractImageDominantColor(next.mediaArtPath, next.mediaArtTintR, next.mediaArtTintG, next.mediaArtTintB);
                } else if (next.mediaArtUrl.rfind("http", 0) == 0) {
                    std::string url = next.mediaArtUrl;
                    std::thread([this, url]() {
                        uint64_t h = 14695981039346656037ULL;
                        for (unsigned char c : url) { h ^= c; h *= 1099511628211ULL; }
                        char hex[32]; std::snprintf(hex, sizeof(hex), "%016llx", (unsigned long long)h);
                        std::string dir = homeDir() + "/.cache/goldengate/art";
                        std::error_code aec;
                        fs::create_directories(dir, aec);
                        std::string dst = dir + "/" + hex + ".img";
                        if (!fs::exists(dst, aec) || fs::file_size(dst, aec) == 0) {
                            runCmd(("curl -sL --max-time 4 -o '" + dst + "' '" + url + "' 2>/dev/null").c_str());
                        }
                        float tr = 0.22f, tg = 0.16f, tb = 0.24f;
                        bool hasT = CCairoTexCache::extractImageDominantColor(dst, tr, tg, tb);
                        std::lock_guard<std::mutex> lk(m_mtx);
                        if (m_snap.mediaArtUrl == url) {
                            m_snap.mediaArtPath = dst;
                            m_snap.mediaArtHasTint = hasT;
                            if (hasT) { m_snap.mediaArtTintR = tr; m_snap.mediaArtTintG = tg; m_snap.mediaArtTintB = tb; }
                        }
                    }).detach();
                }
            }

            // Async lyrics fetch (lrclib.net)
            std::string lKey = next.mediaArtist + "|" + next.mediaTitle;
            bool lyricsChanged = false;
            {
                std::lock_guard<std::mutex> lk(m_mtx);
                if (lKey != m_lastLyricsKey) {
                    m_lastLyricsKey = lKey;
                    lyricsChanged = true;
                }
            }
            if (lyricsChanged) {
                next.mediaLyrics.clear();
                next.mediaLyricsSynced = false;
                if (!next.mediaTitle.empty() && !next.mediaArtist.empty()) {
                    next.mediaLyricsState = "loading";
                    std::string artist = next.mediaArtist, title = next.mediaTitle;
                    std::thread([this, lKey, artist, title]() {
                        auto urlEnc = [](const std::string& s) -> std::string {
                            std::string o;
                            char buf[4];
                            for (unsigned char c : s) {
                                if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += static_cast<char>(c);
                                else if (c == ' ') o += "%20";
                                else { std::snprintf(buf, sizeof(buf), "%%%02X", c); o += buf; }
                            }
                            return o;
                        };
                        std::string res = runCmd(("curl -s --max-time 4 'https://lrclib.net/api/get?artist_name=" + urlEnc(artist) + "&track_name=" + urlEnc(title) + "' 2>/dev/null").c_str());
                        auto extractJsonStr = [&](const char* k) -> std::string {
                            auto p = res.find(k);
                            if (p == std::string::npos) return "";
                            p = res.find(':', p);
                            if (p == std::string::npos) return "";
                            while (p < res.size() && res[p] != '"' && res[p] != 'n') p++;
                            if (p >= res.size() || res[p] != '"') return "";
                            std::string out;
                            for (size_t i = p + 1; i < res.size(); ++i) {
                                if (res[i] == '\\' && i + 1 < res.size()) {
                                    char nx = res[++i];
                                    if (nx == 'n') out += '\n';
                                    else if (nx == 'r') {}
                                    else out += nx;
                                } else if (res[i] == '"') break;
                                else out += res[i];
                            }
                            return out;
                        };
                        std::string synced = extractJsonStr("\"syncedLyrics\"");
                        std::string plain = synced.empty() ? extractJsonStr("\"plainLyrics\"") : "";
                        std::vector<SLyricLine> lines;
                        bool isSynced = !synced.empty();
                        std::istringstream ss(isSynced ? synced : plain);
                        std::string line;
                        while (std::getline(ss, line)) {
                            if (isSynced && line.size() >= 10 && line[0] == '[') {
                                auto rb = line.find(']');
                                if (rb != std::string::npos) {
                                    std::string ts = line.substr(1, rb - 1);
                                    auto col = ts.find(':');
                                    if (col != std::string::npos) {
                                        try {
                                            float mm = std::stof(ts.substr(0, col));
                                            float sec = std::stof(ts.substr(col + 1));
                                            std::string txt = line.substr(rb + 1);
                                            while (!txt.empty() && txt.front() == ' ') txt.erase(txt.begin());
                                            if (!txt.empty()) lines.push_back({mm * 60.0f + sec, txt});
                                        } catch (...) {}
                                    }
                                }
                            } else if (!isSynced && !line.empty()) {
                                lines.push_back({-1.0f, line});
                            }
                        }
                        std::lock_guard<std::mutex> lk(m_mtx);
                        if (m_lastLyricsKey == lKey) {
                            m_snap.mediaLyrics = std::move(lines);
                            m_snap.mediaLyricsSynced = isSynced;
                            m_snap.mediaLyricsState = m_snap.mediaLyrics.empty() ? "none" : "ok";
                        }
                    }).detach();
                } else {
                    next.mediaLyricsState = "none";
                }
            }
        } else {
            hadPlayer = false;
            next.mediaHasPlayer = false;
            next.mediaPlaying = false;
            next.mediaTitle = "Not Playing";
            next.mediaArtist = "";
            next.mediaAlbum = "";
            next.mediaArtPath.clear();
            next.mediaArtHasTint = false;
            next.mediaLyrics.clear();
            next.mediaLyricsState = "idle";
            m_lastArtUrl.clear();
            m_lastLyricsKey.clear();
        }
    } else {
        hadPlayer = false;
        next.mediaHasPlayer = false;
        next.mediaPlaying = false;
        next.mediaTitle = "Not Playing";
        next.mediaArtist = "";
        next.mediaAlbum = "";
        next.mediaArtPath.clear();
        next.mediaArtHasTint = false;
        next.mediaLyrics.clear();
        next.mediaLyricsState = "idle";
        m_lastArtUrl.clear();
        m_lastLyricsKey.clear();
    }

    std::lock_guard<std::mutex> lk(m_mtx);
    m_snap = std::move(next);
}

void CSystemState::pollLoop() {
    int tick = 0;
    while (m_running.load()) {
        bool forced = m_wakePoll.exchange(false);
        pollOnce(forced || (tick % 4 == 0));
        tick++;
        for (int i = 0; i < 20 && m_running.load() && !m_wakePoll.load(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
}

void CSystemState::audioMonitorLoop() {
    auto startTime = std::chrono::steady_clock::now();
    int pfd[2] = {-1, -1};
    if (pipe2(pfd, O_CLOEXEC) != 0) return;

    pid_t pid = fork();
    if (pid == 0) {
        dup2(pfd[1], STDOUT_FILENO);
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) close(devnull);
        }
        close(pfd[0]);
        close(pfd[1]);
        execlp("pactl", "pactl", "subscribe", nullptr);
        _exit(127);
    }
    close(pfd[1]);
    if (pid < 0) {
        close(pfd[0]);
        return;
    }
    m_audioMonPid = pid;

    std::string buf;
    char tmp[512];
    struct pollfd fds{pfd[0], POLLIN, 0};
    while (m_running.load()) {
        int r = ::poll(&fds, 1, 100);
        if (r <= 0) continue;
        ssize_t n = read(pfd[0], tmp, sizeof(tmp));
        if (n <= 0) break;
        buf.append(tmp, static_cast<size_t>(n));
        size_t nl = 0;
        bool sinkChanged = false, sourceChanged = false, topologyChanged = false;
        while ((nl = buf.find('\n')) != std::string::npos) {
            std::string line = buf.substr(0, nl);
            buf.erase(0, nl + 1);
            if (line.find("on sink") != std::string::npos) {
                if (line.find("'change'") != std::string::npos) sinkChanged = true;
                else topologyChanged = true;
            } else if (line.find("on source") != std::string::npos) {
                if (line.find("'change'") != std::string::npos) sourceChanged = true;
                else topologyChanged = true;
            } else if (line.find("on server") != std::string::npos) {
                topologyChanged = true;
            }
        }
        if (topologyChanged) {
            m_forceTopologyPoll.store(true);
            triggerPoll();
        }

        bool ready = m_baselineReady.load() &&
                     std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - startTime).count() > 1000;
        if (!ready) continue;

        if (sinkChanged) {
            std::string vol = runCmd("wpctl get-volume @DEFAULT_AUDIO_SINK@ 2>/dev/null");
            float v = 0.5f;
            if (!vol.empty() && sscanf(vol.c_str(), "Volume: %f", &v) == 1) {
                int pct = std::clamp(static_cast<int>(v * 100.0f + 0.5f), 0, 150);
                bool muted = (vol.find("[MUTED]") != std::string::npos);
                bool diff = false;
                {
                    std::lock_guard<std::mutex> lk(m_mtx);
                    if (m_snap.volumePct != pct || m_snap.muted != muted) {
                        m_snap.volumePct = pct;
                        m_snap.muted = muted;
                        diff = true;
                    }
                }
                if (diff) {
                    OsdCallback cb;
                    { std::lock_guard<std::mutex> lk(m_osdCbMtx); cb = m_osdCb; }
                    if (cb && m_running.load()) {
                        postToMainLoop([cb, pct, muted]() {
                            cb(EOsdEvent::Volume, pct, muted);
                        });
                    }
                }
            }
        }
        if (sourceChanged) {
            std::string mvol = runCmd("wpctl get-volume @DEFAULT_AUDIO_SOURCE@ 2>/dev/null");
            if (!mvol.empty()) {
                bool muted = (mvol.find("[MUTED]") != std::string::npos);
                bool diff = false;
                {
                    std::lock_guard<std::mutex> lk(m_mtx);
                    if (m_snap.micMuted != muted) {
                        m_snap.micMuted = muted;
                        diff = true;
                    }
                }
                if (diff) {
                    OsdCallback cb;
                    { std::lock_guard<std::mutex> lk(m_osdCbMtx); cb = m_osdCb; }
                    if (cb && m_running.load()) {
                        postToMainLoop([cb, muted]() {
                            cb(EOsdEvent::Mic, 0, muted);
                        });
                    }
                }
            }
        }
    }

    close(pfd[0]);
    if (m_audioMonPid > 0) {
        kill(m_audioMonPid, SIGTERM);
        waitpid(m_audioMonPid, nullptr, WNOHANG);
        m_audioMonPid = -1;
    }
}
