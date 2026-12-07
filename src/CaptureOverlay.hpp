#pragma once

#include <GLES3/gl32.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>
#include "ShellConfig.hpp"
#include "SystemState.hpp"

class CLiquidGlassEngine;

enum class ECaptureStartMode {
    Default = 0,
    PhotoEdit,
    Video,
    ColorPicker,
};

class CCaptureOverlay {
  public:
    void open(ECaptureStartMode mode, int fbW, int fbH, float scale, const std::string& monName);
    void close();

    bool isOpen() const { return m_open; }
    bool isVisible() const { return m_open || m_animT > 0.005f; }
    bool isAnimating() const { return m_animating || m_pendingFreeze || m_pendingColorPixels || m_pendingCrop.active; }
    bool needsFreezeCapture() const { return m_pendingFreeze; }
    bool needsColorPixels() const { return m_pendingColorPixels; }
    bool hasPendingCrop() const { return m_pendingCrop.active; }

    void onFreezeCaptured(GLuint frozenTex, int fbW, int fbH);
    void onColorPixelsCaptured(std::vector<uint8_t>&& rgba);
    void processPendingCrop(CLiquidGlassEngine& engine);
    void clearFrozenTex() { m_frozenTex = 0; }
    void tick(float dt);
    void draw(const SShellConfig& cfg, const SSystemSnapshot& snap, int fbW, int fbH, float scale);

    bool onMouseMove(float mx, float my);
    bool onMouseButton(const SSystemSnapshot& snap, float mx, float my, int button, bool pressed, bool shiftHeld);
    bool onMouseAxis(float delta);
    bool onKey(uint32_t xkbSym);

  private:
    struct SHit {
        float x, y, w, h;
        int kind; // 0=mode_photo,1=mode_video,2=edit,3=qr,4=ocr,5=picker,6=max,7=close,8=shutter,9=backend_btn,10=desk_btn,11=mic_btn,12=mic_drop,13=backend_opt,14=mic_opt,15=desk_slider,16=mic_slider,17=qr_copy,18=qr_link,19=qr_close,20=cp_fmt
        int idx = 0;
    };

    struct SQrItem {
        float x, y, w, h;
        std::string text;
        bool success = false;
    };

    void loadPrefs();
    void savePrefs() const;
    void saveGeometry() const;
    int hitInteractionMode(float mx, float my, bool shiftHeld) const;
    void executeCapture(bool editMode, bool isRecord);
    void performQrScan();
    void performOcr();
    void pickColor(bool keepOpen);
    void pollQrResult();

    bool m_open = false;
    bool m_animating = false;
    bool m_pendingFreeze = false;
    bool m_pendingColorPixels = false;
    float m_animT = 0.0f;

    struct SPendingCrop {
        bool active = false;
        int x = 0, y = 0, w = 0, h = 0;
        int kind = 0; // 0=photo, 1=edit, 2=qr, 3=ocr
        std::string qrOutPath;
    };
    SPendingCrop m_pendingCrop;

    int m_fbW = 0, m_fbH = 0;
    float m_scale = 1.0f;
    std::string m_monName;

    GLuint m_frozenTex = 0;
    std::vector<uint8_t> m_frozenRgba;
    std::string m_freezePath;
    std::atomic<bool> m_freezeSaved{false};

    bool m_isVideoMode = false;
    bool m_isEditMode = false;
    bool m_isColorPicker = false;
    bool m_standalonePicker = false;
    bool m_isMaximized = false;
    std::string m_videoBackend = "gpu-screen-recorder"; // gpu-screen-recorder | wf-recorder | recordly

    float m_deskVol = 1.0f;
    bool m_deskMute = false;
    float m_micVol = 1.0f;
    bool m_micMute = false;
    std::string m_micDevice;
    int m_colorFormat = 0; // 0=HEX, 1=RGB, 2=HSL

    bool m_showBackendMenu = false;
    bool m_showMicMenu = false;
    bool m_showDeskSlider = false;
    bool m_showMicSlider = false;
    int m_dragAudioSlider = 0; // 0=none, 1=desk, 2=mic

    // Selection rectangle
    float m_startX = 0.f, m_startY = 0.f, m_endX = 0.f, m_endY = 0.f;
    float m_preStartX = 0.f, m_preStartY = 0.f, m_preEndX = 0.f, m_preEndY = 0.f;
    bool m_hasSelection = false;
    bool m_isSelecting = false;
    int m_interactionMode = 0;
    float m_anchorX = 0.f, m_anchorY = 0.f;
    float m_initX = 0.f, m_initY = 0.f, m_initW = 0.f, m_initH = 0.f;

    // Color picker state
    float m_curX = 0.f, m_curY = 0.f;
    float m_copiedFlashT = 0.0f;
    std::string m_copiedLabel;

    // QR state
    bool m_scanningQr = false;
    bool m_showQrPopup = false;
    float m_qrPollTimer = 0.0f;
    std::string m_qrResultPath;
    std::vector<SQrItem> m_qrItems;

    std::vector<SHit> m_hits;
};
