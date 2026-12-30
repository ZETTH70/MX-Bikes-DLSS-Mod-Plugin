#include "overlay_ui.h"
#include "config.h"
#include "logger.h"

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_win32.h>

#include <algorithm>
#include <cstdio>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace mxb_dlss {

OverlayUI& OverlayUI::Get() {
    static OverlayUI instance;
    return instance;
}

bool OverlayUI::Init(HWND hwnd) {
    if (m_initialized || !hwnd) {
        return m_initialized;
    }

    m_hwnd = hwnd;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr; // Persist our own MXB_DLSS.ini instead
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    ApplyTheme();

    ImGui_ImplWin32_Init(m_hwnd);
    ImGui_ImplOpenGL3_Init("#version 130");

    m_origWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(m_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Hook_WndProc)));

    m_initialized = true;
    Logger::Info("ImGui overlay initialized (Press F6 to toggle menu).");
    return true;
}

void OverlayUI::Shutdown() {
    if (!m_initialized) {
        return;
    }

    if (m_hwnd && m_origWndProc) {
        SetWindowLongPtrW(m_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(m_origWndProc));
        m_origWndProc = nullptr;
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    m_hwnd = nullptr;
    m_initialized = false;
    m_menuOpen = false;
}

void OverlayUI::ToggleMenu() {
    m_menuOpen = !m_menuOpen;
    if (m_initialized) {
        ImGuiIO& io = ImGui::GetIO();
        io.MouseDrawCursor = m_menuOpen;
    }
    Logger::Info("DLSS menu %s", m_menuOpen ? "opened" : "closed");
}

void OverlayUI::ApplyTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 8.0f;
    style.FrameRounding = 5.0f;
    style.GrabRounding = 4.0f;
    style.PopupRounding = 6.0f;
    style.WindowPadding = ImVec2(14.0f, 12.0f);
    style.ItemSpacing = ImVec2(8.0f, 7.0f);
    style.WindowBorderSize = 1.0f;

    ImVec4* colors = style.Colors;
    const ImVec4 nvGreen      = ImVec4(0.46f, 0.73f, 0.00f, 1.00f); // #76B900
    const ImVec4 nvGreenHover = ImVec4(0.55f, 0.84f, 0.05f, 1.00f);
    const ImVec4 nvGreenAct   = ImVec4(0.36f, 0.60f, 0.00f, 1.00f);

    colors[ImGuiCol_WindowBg]        = ImVec4(0.08f, 0.09f, 0.10f, 0.94f);
    colors[ImGuiCol_TitleBg]         = ImVec4(0.11f, 0.12f, 0.14f, 1.00f);
    colors[ImGuiCol_TitleBgActive]   = ImVec4(0.15f, 0.21f, 0.08f, 1.00f);
    colors[ImGuiCol_Border]          = ImVec4(0.46f, 0.73f, 0.00f, 0.45f);
    colors[ImGuiCol_FrameBg]         = ImVec4(0.15f, 0.17f, 0.19f, 1.00f);
    colors[ImGuiCol_FrameBgHovered]  = ImVec4(0.22f, 0.25f, 0.28f, 1.00f);
    colors[ImGuiCol_FrameBgActive]   = ImVec4(0.27f, 0.31f, 0.34f, 1.00f);
    colors[ImGuiCol_CheckMark]       = nvGreen;
    colors[ImGuiCol_SliderGrab]      = nvGreen;
    colors[ImGuiCol_SliderGrabActive]= nvGreenHover;
    colors[ImGuiCol_Button]          = ImVec4(0.20f, 0.24f, 0.27f, 1.00f);
    colors[ImGuiCol_ButtonHovered]   = nvGreenHover;
    colors[ImGuiCol_ButtonActive]    = nvGreenAct;
    colors[ImGuiCol_Header]          = ImVec4(0.46f, 0.73f, 0.00f, 0.32f);
    colors[ImGuiCol_HeaderHovered]   = ImVec4(0.46f, 0.73f, 0.00f, 0.55f);
    colors[ImGuiCol_HeaderActive]    = nvGreen;
}

void OverlayUI::PollToggleHotkey() {
    if (!m_initialized || !m_hwnd) {
        return;
    }

    // Only react when MX Bikes window is in the foreground
    if (GetForegroundWindow() != m_hwnd) {
        m_prevToggleKeyDown = false;
        return;
    }

    const int toggleVk = ConfigManager::Get().Config().toggleKeyVk;
    const bool downNow = (GetAsyncKeyState(toggleVk) & 0x8000) != 0;
    if (downNow && !m_prevToggleKeyDown) {
        ToggleMenu();
    }
    m_prevToggleKeyDown = downNow;
}

void OverlayUI::RenderFrame(const FrameMetrics& metrics, const BridgeStatus& bridgeStatus) {
    if (!m_initialized) {
        return;
    }

    const PluginConfig& cfg = ConfigManager::Get().Config();
    if (!m_menuOpen && !cfg.showMiniFpsHud && m_startupToastTimer <= 0.0f) {
        return;
    }

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    const float dt = ImGui::GetIO().DeltaTime;
    if (m_savedToastTimer > 0.0f) {
        m_savedToastTimer = std::max(0.0f, m_savedToastTimer - dt);
    }
    if (m_startupToastTimer > 0.0f) {
        m_startupToastTimer = std::max(0.0f, m_startupToastTimer - dt);
        if (!m_menuOpen) {
            DrawStartupToast();
        }
    }

    if (cfg.showMiniFpsHud) {
        DrawMiniHud(metrics, bridgeStatus);
    }
    if (m_menuOpen) {
        DrawMainWindow(metrics, bridgeStatus);
    }

    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void OverlayUI::DrawStartupToast() {
    ImGui::SetNextWindowPos(ImVec2(16.0f, 16.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.82f);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoInputs;

    if (ImGui::Begin("##MXB_DLSS_StartupToast", nullptr, flags)) {
        ImGui::TextColored(ImVec4(0.55f, 0.85f, 0.10f, 1.0f), "MXB_DLSS loaded");
        ImGui::SameLine();
        ImGui::TextUnformatted("| Press F6 to open DLSS menu");
    }
    ImGui::End();
}

void OverlayUI::DrawMiniHud(const FrameMetrics& metrics, const BridgeStatus& bridgeStatus) {
    ImGui::SetNextWindowPos(ImVec2(14.0f, 14.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.70f);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav;

    if (ImGui::Begin("##MXB_DLSS_MiniHUD", nullptr, flags)) {
        const PluginConfig& cfg = ConfigManager::Get().Config();
        const char* tag = (!cfg.enabled || cfg.qualityPreset == DlssQualityPreset::Off)
            ? "NATIVE"
            : (bridgeStatus.usingNgxDlss ? "DLSS" : "GL-CAS");

        ImGui::TextColored(ImVec4(0.55f, 0.85f, 0.10f, 1.0f), "MXB %s", tag);
        ImGui::SameLine();
        ImGui::Text("| %.0f FPS (%.1f ms) | %ux%u -> %ux%u [F6]",
                    metrics.fps, metrics.frameTimeMs,
                    metrics.renderWidth, metrics.renderHeight,
                    metrics.displayWidth, metrics.displayHeight);
    }
    ImGui::End();
}

void OverlayUI::DrawMainWindow(const FrameMetrics& metrics, const BridgeStatus& bridgeStatus) {
    PluginConfig& cfg = ConfigManager::Get().MutableConfig();

    ImGui::SetNextWindowSize(ImVec2(470.0f, 0.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(40.0f, 40.0f), ImGuiCond_FirstUseEver);

    bool open = m_menuOpen;
    if (!ImGui::Begin("MX Bikes - DLSS Upscaler [F6]", &open, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::End();
        if (!open) ToggleMenu();
        return;
    }
    if (!open) {
        ToggleMenu();
    }

    // Status header
    const ImVec4 activeColor = bridgeStatus.usingNgxDlss
        ? ImVec4(0.50f, 0.85f, 0.10f, 1.0f)
        : ImVec4(0.95f, 0.72f, 0.20f, 1.0f);

    ImGui::Text("GPU: %s", bridgeStatus.gpuAdapterName.c_str());
    ImGui::TextColored(activeColor, "Status: %s", bridgeStatus.statusMessage.c_str());
    ImGui::Text("Internal resolution: %ux%u (%.0f%%)  ->  Output: %ux%u",
                metrics.renderWidth, metrics.renderHeight, metrics.scalePercent,
                metrics.displayWidth, metrics.displayHeight);
    ImGui::Text("Performance: %.1f FPS (%.2f ms)", metrics.fps, metrics.frameTimeMs);

    ImGui::Separator();

    // Master enable switch
    if (ImGui::Checkbox("Enable Upscaling / DLSS", &cfg.enabled)) {
        ConfigManager::Get().MarkDirty();
        GlHooks::Get().RequestHistoryReset();
    }

    // Resolution / Quality Presets
    ImGui::Spacing();
    ImGui::TextUnformatted("DLSS Preset (Internal Resolution):");

    const int presetCount = static_cast<int>(DlssQualityPreset::Count);
    const int columns = 2;
    if (ImGui::BeginTable("PresetGrid", columns, ImGuiTableFlags_SizingStretchSame)) {
        for (int i = 0; i < presetCount; ++i) {
            ImGui::TableNextColumn();
            const auto preset = static_cast<DlssQualityPreset>(i);
            const bool selected = (cfg.qualityPreset == preset);

            if (selected) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.46f, 0.73f, 0.00f, 0.90f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.55f, 0.84f, 0.05f, 1.00f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.05f, 0.05f, 0.05f, 1.00f));
            }

            if (ImGui::Button(GetPresetName(preset), ImVec2(-1.0f, 28.0f))) {
                cfg.qualityPreset = preset;
                if (preset != DlssQualityPreset::Off) {
                    cfg.enabled = true;
                }
                ConfigManager::Get().MarkDirty();
                GlHooks::Get().RequestHistoryReset();
            }

            if (selected) {
                ImGui::PopStyleColor(3);
            }
        }
        ImGui::EndTable();
    }

    ImGui::TextWrapped("%s", GetPresetDescription(cfg.qualityPreset));

    // Custom resolution slider
    if (cfg.qualityPreset == DlssQualityPreset::Custom) {
        int pct = static_cast<int>(cfg.customRenderScale * 100.0f + 0.5f);
        if (ImGui::SliderInt("Custom scale (%)", &pct, 33, 100, "%d%%")) {
            cfg.customRenderScale = static_cast<float>(pct) / 100.0f;
            ConfigManager::Get().MarkDirty();
            GlHooks::Get().RequestHistoryReset();
        }
        const RenderResolution preview = ComputeRenderResolution(
            metrics.displayWidth, metrics.displayHeight, DlssQualityPreset::Custom, cfg.customRenderScale);
        ImGui::TextDisabled("Preview resolution: %ux%u", preview.width, preview.height);
    }

    ImGui::Spacing();
    if (ImGui::SliderFloat("Sharpness (CAS)", &cfg.sharpness, 0.0f, 1.0f, "%.2f")) {
        ConfigManager::Get().MarkDirty();
    }

    // Advanced settings
    if (ImGui::CollapsingHeader("Advanced Settings")) {
        int profileIdx = static_cast<int>(cfg.renderProfile);
        if (ImGui::BeginCombo("DLSS Profile (CNN / Transformer)", GetRenderProfileName(cfg.renderProfile))) {
            for (int i = 0; i < static_cast<int>(DlssRenderProfile::Count); ++i) {
                const auto p = static_cast<DlssRenderProfile>(i);
                const bool isSel = (profileIdx == i);
                if (ImGui::Selectable(GetRenderProfileName(p), isSel)) {
                    cfg.renderProfile = p;
                    ConfigManager::Get().MarkDirty();
                    GlHooks::Get().RequestHistoryReset();
                }
                if (isSel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }

        int backendIdx = static_cast<int>(cfg.backendMode);
        if (ImGui::BeginCombo("Upscaler Backend", GetBackendModeName(cfg.backendMode))) {
            for (int i = 0; i < static_cast<int>(UpscalerBackendMode::Count); ++i) {
                const auto b = static_cast<UpscalerBackendMode>(i);
                const bool isSel = (backendIdx == i);
                if (ImGui::Selectable(GetBackendModeName(b), isSel)) {
                    cfg.backendMode = b;
                    ConfigManager::Get().MarkDirty();
                    GlHooks::Get().RequestHistoryReset();
                }
                if (isSel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }

        if (ImGui::Checkbox("Sub-pixel Halton Jitter", &cfg.enableJitter)) {
            ConfigManager::Get().MarkDirty();
        }
        if (cfg.enableJitter) {
            ImGui::SameLine();
            ImGui::Checkbox("Inv JX", &cfg.invertJitterX);
            ImGui::SameLine();
            ImGui::Checkbox("Inv JY", &cfg.invertJitterY);
        }
        if (ImGui::Checkbox("Camera Motion Vectors (Depth)", &cfg.enableCameraMotionVectors)) {
            ConfigManager::Get().MarkDirty();
        }
        if (cfg.enableCameraMotionVectors) {
            ImGui::SameLine();
            ImGui::Checkbox("Inv MV X", &cfg.invertMvX);
            ImGui::SameLine();
            ImGui::Checkbox("Inv MV Y", &cfg.invertMvY);
            ImGui::SliderFloat("MV Intensity", &cfg.mvScale, 0.0f, 1.5f, "%.2f");
            ImGui::SliderFloat("Cockpit/Hands Mask (Depth)", &cfg.cockpitDepthCutoff, 0.80f, 0.99f, "%.3f");
        }
        if (ImGui::Checkbox("Keep 2D HUD at native resolution (glOrtho)", &cfg.detectHudOrthoPass)) {
            ConfigManager::Get().MarkDirty();
        }
        if (ImGui::Checkbox("Only active on track (Native main menu)", &cfg.onlyActiveOnTrack)) {
            ConfigManager::Get().MarkDirty();
            GlHooks::Get().RequestHistoryReset();
        }
        if (ImGui::Checkbox("Scale internal 3D FBOs (Real GPU FPS gain)", &cfg.scaleInternal3dFbos)) {
            ConfigManager::Get().MarkDirty();
            GlHooks::Get().RequestHistoryReset();
        }
        ImGui::Checkbox("Show compact FPS / DLSS bar", &cfg.showMiniFpsHud);

        ImGui::TextDisabled("Diagnostics: Track=%s | FBOs=%u | Cam=%s | Depth=%s | Jitter=%s",
                            metrics.onTrack ? "Yes" : "Menu",
                            metrics.scaledInternalFboCount,
                            metrics.cameraMatrixCaptured ? "OK" : "No",
                            metrics.depthBufferPopulated ? "OK" : "Empty",
                            metrics.jitterApplied ? "OK" : "Off");

        if (ImGui::Button("Capture OpenGL trace (1 frame to log)")) {
            GlHooks::Get().RequestFrameTrace();
        }
    }

    ImGui::Separator();
    if (ImGui::Button("Save config (MXB_DLSS.ini)")) {
        if (ConfigManager::Get().Save()) {
            m_savedToastTimer = 2.5f;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset DLSS")) {
        GlHooks::Get().RequestHistoryReset();
    }
    ImGui::SameLine();
    if (ImGui::Button("Close (F6)")) {
        ToggleMenu();
    }

    if (m_savedToastTimer > 0.0f) {
        ImGui::TextColored(ImVec4(0.50f, 0.85f, 0.10f, 1.0f), "Configuration saved to MXB_DLSS.ini");
    }

    ImGui::End();
}

LRESULT CALLBACK OverlayUI::Hook_WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    OverlayUI& self = Get();

    if (self.m_menuOpen) {
        if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) {
            return TRUE;
        }

        // Prevent game camera/UI from receiving mouse or keyboard input while DLSS menu is open
        switch (msg) {
            case WM_LBUTTONDOWN:
            case WM_LBUTTONUP:
            case WM_RBUTTONDOWN:
            case WM_RBUTTONUP:
            case WM_MBUTTONDOWN:
            case WM_MBUTTONUP:
            case WM_MOUSEWHEEL:
            case WM_MOUSEMOVE:
            case WM_CHAR:
            case WM_KEYDOWN:
            case WM_KEYUP:
                return 0;
            default:
                break;
        }
    }

    return self.m_origWndProc
        ? CallWindowProcW(self.m_origWndProc, hwnd, msg, wParam, lParam)
        : DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace mxb_dlss
