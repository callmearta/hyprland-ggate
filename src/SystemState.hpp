#pragma once

#include <atomic>
#include <mutex>
#include <string>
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
    bool mediaPlaying = false;
    int cpuPct = 0;
    int ramPct = 0;
    float ramUsedGb = 0.0f;
    float ramTotalGb = 0.0f;
    std::string uptimeStr = "0m";
    std::string weatherTemp = "--°";
    std::string weatherCity = "Weather";
    std::string weatherDesc = "";
    std::string weatherFeels = "";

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

    std::mutex m_mtx;
    SSystemSnapshot m_snap;
    std::thread m_worker;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_wakePoll{false};
};

__attribute__((visibility("hidden"))) extern CSystemState g_sysState;
