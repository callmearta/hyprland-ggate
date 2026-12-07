#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <sys/types.h>
#include <thread>
#include <vector>

struct SAudioDev {
    std::string name;
    std::string desc;
    bool isDefault = false;
};

struct SWifiNet {
    std::string ssid;
    int signal = 0;
    bool active = false;
    bool secured = true;
};

struct SBtDev {
    std::string mac;
    std::string name;
    bool connected = false;
};

struct SWeatherHour {
    std::string label;
    float tempC = 0.f;
    int code = 0;
    bool isDay = true;
};

struct SWeatherDay {
    std::string dayName;
    float highC = 0.f;
    float lowC = 0.f;
    int code = 0;
};

struct SLyricLine {
    float timeSec = -1.f;
    std::string text;
};

struct SMonitorInfo {
    std::string name;
    int width = 0;
    int height = 0;
    float refreshHz = 60.f;
    float scale = 1.f;
};

struct SSystemSnapshot {
    std::string clockStr = "Fri Dec 4  13:00";
    std::string timeBigStr = "13:00";
    std::string dateFullStr = "Friday, Dec 4";
    std::string kbLayout = "US";
    bool wifiEnabled = true;
    std::string wifiSsid = "Wi-Fi";
    bool btEnabled = false;
    int volumePct = 50;
    bool muted = false;
    int brightnessPct = 75;
    bool trashFull = false;
    std::string mediaTitle = "Not Playing";
    std::string mediaArtist = "";
    std::string mediaAlbum = "";
    std::string mediaArtUrl = "";
    std::string mediaArtPath = "";
    bool mediaArtHasTint = false;
    float mediaArtTintR = 0.22f;
    float mediaArtTintG = 0.16f;
    float mediaArtTintB = 0.24f;
    bool mediaHasPlayer = false;
    bool mediaPlaying = false;
    float mediaPositionSec = 0.f;
    float mediaLengthSec = 0.f;
    std::chrono::steady_clock::time_point mediaPosSyncedAt{};
    bool mediaShuffle = false;
    int mediaLoop = 0; // 0=None, 1=Track, 2=Playlist
    std::vector<SLyricLine> mediaLyrics;
    bool mediaLyricsSynced = false;
    std::string mediaLyricsState = "idle"; // idle | loading | ok | none
    int cpuPct = 0;
    int ramPct = 0;
    float ramUsedGb = 0.0f;
    float ramTotalGb = 0.0f;
    std::string uptimeStr = "0m";
    std::string weatherTemp = "--°";
    std::string weatherCity = "Weather";
    std::string weatherDesc = "";
    std::string weatherFeels = "";
    int weatherCode = 0;
    bool weatherIsDay = true;
    float weatherTempC = 0.f;
    float weatherHighC = 0.f;
    float weatherLowC = 0.f;
    std::vector<SWeatherHour> weatherHourly;
    std::vector<SWeatherDay> weatherDaily;

    bool hasBattery = false;
    int batteryPct = 100;
    bool batteryCharging = false;
    std::string batteryStatus;

    std::string userFullName;
    std::string userName;
    std::string userAvatarPath;
    std::vector<SMonitorInfo> monitors;

    bool keepAwakeActive = false;
    bool gameModeActive = false;
    bool nightShiftActive = false;

    std::vector<SAudioDev> audioSinks;
    std::vector<SAudioDev> audioSources;
    std::string defaultSinkDesc = "Speaker";
    bool micMuted = false;

    bool ethConnected = false;
    std::string ethName;
    std::string ipAddr;
    bool vpnActive = false;
    std::string vpnName;
    std::vector<SWifiNet> wifiNets;
    std::vector<SBtDev> btDevices;
    std::string powerProfile = "balanced";

    std::string osName = "CachyOS";
    std::string kernelVer;
    std::string cpuModel;
    std::string gpuModel;

    bool isRecording = false;
    int recSeconds = 0;
    std::string recBackend;
};

class CSystemState {
  public:
    void start();
    void stop();
    SSystemSnapshot snapshot();
    void setKbLayout(const std::string& layout);
    void triggerPoll();
    void setDetailedPoll(bool active);
    void setMediaVisible(bool visible);

    void setKeepAwake(bool on);
    void setNightShift(bool on, int tempK = 4200);
    void setGameMode(bool on);
    void setAirplaneMode(bool on);
    void setWeatherCity(const std::string& city);
    void refreshWeather();
    void setDefaultSink(const std::string& name);
    void setDefaultSource(const std::string& name);
    void checkBrightnessNow(bool emitOsd = true);

    enum class EOsdEvent { Volume, Mic, Brightness };
    using OsdCallback = std::function<void(EOsdEvent, int val, bool flag)>;
    void setOsdCallback(OsdCallback cb);

    static void spawnDetached(const std::string& cmd);
    static void hyprDispatch(const std::string& dispatcher, const std::string& arg = "");
    static void hyprKeyword(const std::string& key, const std::string& val);
    static std::string homeDir();
    static std::string iconPath(const std::string& rel);
    static std::string cleanAppName(const std::string& appClass);
    static std::string resolveAppIconPath(const std::string& appClass);

  private:
    void initFastSnapshot();
    void pollLoop();
    void pollOnce(bool includeSlow);
    void audioMonitorLoop();

    std::mutex m_mtx;
    SSystemSnapshot m_snap;
    std::thread m_worker;
    std::thread m_audioMonThread;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_wakePoll{false};
    std::atomic<bool> m_forceWeather{false};
    std::atomic<bool> m_baselineReady{false};
    std::atomic<bool> m_detailedPoll{false};
    std::atomic<bool> m_mediaVisible{true};
    std::atomic<bool> m_forceTopologyPoll{false};
    std::mutex m_osdCbMtx;
    OsdCallback m_osdCb;
    std::string m_customWeatherCity;
    pid_t m_keepAwakePid = -1;
    pid_t m_nightShiftPid = -1;
    pid_t m_audioMonPid = -1;
    std::string m_lastArtUrl;
    std::string m_lastLyricsKey;
};

__attribute__((visibility("hidden"))) extern CSystemState g_sysState;
