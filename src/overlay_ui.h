#pragma once

#include "dlss_bridge.h"
#include "gl_hooks.h"

#include <Windows.h>

namespace mxb_dlss {

class OverlayUI {
public:
    static OverlayUI& Get();

    bool Init(HWND hwnd);
    void Shutdown();

    void PollToggleHotkey();
    void RenderFrame(const FrameMetrics& metrics, const BridgeStatus& bridgeStatus);

    bool IsMenuOpen() const { return m_menuOpen; }
    void ToggleMenu();

private:
    OverlayUI() = default;

    static LRESULT CALLBACK Hook_WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void ApplyTheme();
    void DrawMainWindow(const FrameMetrics& metrics, const BridgeStatus& bridgeStatus);
    void DrawMiniHud(const FrameMetrics& metrics, const BridgeStatus& bridgeStatus);
    void DrawStartupToast();

    bool m_initialized = false;
    bool m_menuOpen = false;
    bool m_prevToggleKeyDown = false;
    HWND m_hwnd = nullptr;
    WNDPROC m_origWndProc = nullptr;
    float m_savedToastTimer = 0.0f;
    float m_startupToastTimer = 6.0f;
};

} // namespace mxb_dlss
