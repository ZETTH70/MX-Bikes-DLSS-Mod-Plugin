#pragma once

#include <Windows.h>
#include <cstdint>
#include <string>

namespace mxb_dlss {

enum class DlssQualityPreset : int {
    Off = 0,
    UltraPerformance, // 33.3% (3.0x)
    Performance,      // 50.0% (2.0x)
    Balanced,         // 58.0% (1.72x)
    Quality,          // 66.7% (1.5x)
    UltraQuality,     // 77.0% (1.3x)
    DLAA,             // 100.0% (1.0x native AI AA)
    Custom,           // User-defined percentage (33% - 100%)
    Count
};

enum class DlssRenderProfile : int {
    Default = 0,
    PresetA,
    PresetB,
    PresetC,
    PresetD,
    PresetE,
    PresetF,
    PresetJ,
    PresetK,
    Count
};

enum class UpscalerBackendMode : int {
    Auto = 0,          // Prefer NVIDIA NGX DLSS, fall back to OpenGL CAS
    ForceNgxDlss,      // Require NVIDIA NGX DLSS (disabled if unavailable)
    OpenGlCasFallback, // Pure OpenGL Contrast Adaptive Sharpening upscaler
    Count
};

struct PluginConfig {
    bool enabled = true;
    DlssQualityPreset qualityPreset = DlssQualityPreset::Off; // Start safe (Native) until chosen in F6 menu
    DlssRenderProfile renderProfile = DlssRenderProfile::Default;
    UpscalerBackendMode backendMode = UpscalerBackendMode::Auto;

    float customRenderScale = 0.67f; // 0.33 .. 1.00 when qualityPreset == Custom
    float sharpness = 0.45f;         // 0.0 .. 1.0
    float mvScale = 1.0f;            // 0.0 .. 1.5 multiplier for camera motion vectors
    float cockpitDepthCutoff = 0.955f; // Suppress camera MV on close first-person hands/bars (d < cutoff)
    bool enableJitter = true;
    bool invertJitterX = false;
    bool invertJitterY = false;
    bool enableCameraMotionVectors = true;
    bool invertMvX = false;
    bool invertMvY = false;
    bool detectHudOrthoPass = true;  // Keep 2D HUD at native resolution
    bool onlyActiveOnTrack = true;   // Bypass upscaling in main menu / garage so UI & cursor stay native
    bool scaleInternal3dFbos = true; // Resize fullscreen 3D/post FBOs to renderW x renderH for real GPU FPS gain
    bool showMiniFpsHud = false;

    int toggleKeyVk = VK_F6;         // Default F6 to toggle overlay menu
    int modDataVersion = 8;          // MX Bikes SDK GetModDataVersion()
    int interfaceVersion = 9;        // MX Bikes SDK GetInterfaceVersion()
};

struct RenderResolution {
    uint32_t width = 1920;
    uint32_t height = 1080;
    float scaleFactor = 1.0f;
};

const char* GetPresetName(DlssQualityPreset preset);
const char* GetPresetDescription(DlssQualityPreset preset);
float GetPresetScaleFactor(DlssQualityPreset preset, float customScale);
const char* GetRenderProfileName(DlssRenderProfile profile);
const char* GetBackendModeName(UpscalerBackendMode mode);

RenderResolution ComputeRenderResolution(
    uint32_t displayWidth,
    uint32_t displayHeight,
    DlssQualityPreset preset,
    float customScale);

// Halton low-discrepancy sub-pixel jitter in [-0.5, +0.5] pixel range.
void ComputeHaltonJitter(uint32_t frameIndex, uint32_t phaseCount, float& outJitterX, float& outJitterY);
uint32_t ComputeJitterPhaseCount(float scaleFactor);

class ConfigManager {
public:
    static ConfigManager& Get();

    void SetIniPath(const std::wstring& path);
    bool Load();
    bool Save() const;

    PluginConfig& MutableConfig() { return m_config; }
    const PluginConfig& Config() const { return m_config; }

    void MarkDirty() { m_dirty = true; }
    bool ConsumeDirty() {
        bool wasDirty = m_dirty;
        m_dirty = false;
        return wasDirty;
    }

private:
    ConfigManager() = default;

    std::wstring m_iniPath;
    PluginConfig m_config;
    bool m_dirty = true;
};

} // namespace mxb_dlss
