#include "config.h"
#include "logger.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace mxb_dlss {

const char* GetPresetName(DlssQualityPreset preset) {
    switch (preset) {
        case DlssQualityPreset::Off:              return "Off (Nativo)";
        case DlssQualityPreset::UltraPerformance: return "Ultra Performance (33%)";
        case DlssQualityPreset::Performance:      return "Performance (50%)";
        case DlssQualityPreset::Balanced:         return "Balanced (58%)";
        case DlssQualityPreset::Quality:          return "Quality (67%)";
        case DlssQualityPreset::UltraQuality:     return "Ultra Quality (77%)";
        case DlssQualityPreset::DLAA:             return "DLAA (100% Nativo)";
        case DlssQualityPreset::Custom:           return "Custom (Personalizado)";
        default:                                  return "Desconocido";
    }
}

const char* GetPresetDescription(DlssQualityPreset preset) {
    switch (preset) {
        case DlssQualityPreset::Off:
            return "Sin escalado. Renderizado nativo directo de MX Bikes.";
        case DlssQualityPreset::UltraPerformance:
            return "Escala 33.3% (3x). Recomendado para 4K/8K buscando maximos FPS.";
        case DlssQualityPreset::Performance:
            return "Escala 50.0% (2x). Gran ganancia de FPS con buena nitidez.";
        case DlssQualityPreset::Balanced:
            return "Escala 58.0% (1.72x). Equilibrio entre rendimiento y detalle.";
        case DlssQualityPreset::Quality:
            return "Escala 66.7% (1.5x). Mejor relacion calidad/rendimiento.";
        case DlssQualityPreset::UltraQuality:
            return "Escala 77.0% (1.3x). Muy cercano a nativo con impulso extra.";
        case DlssQualityPreset::DLAA:
            return "Escala 100%. Anti-aliasing por IA a resolucion nativa.";
        case DlssQualityPreset::Custom:
            return "Factor de resolucion interna ajustable manualmente (33% - 100%).";
        default:
            return "";
    }
}

float GetPresetScaleFactor(DlssQualityPreset preset, float customScale) {
    switch (preset) {
        case DlssQualityPreset::Off:              return 1.0f;
        case DlssQualityPreset::UltraPerformance: return 1.0f / 3.0f;
        case DlssQualityPreset::Performance:      return 0.50f;
        case DlssQualityPreset::Balanced:         return 0.58f;
        case DlssQualityPreset::Quality:          return 1.0f / 1.5f;
        case DlssQualityPreset::UltraQuality:     return 0.77f;
        case DlssQualityPreset::DLAA:             return 1.0f;
        case DlssQualityPreset::Custom:           return std::clamp(customScale, 0.33f, 1.0f);
        default:                                  return 1.0f;
    }
}

const char* GetRenderProfileName(DlssRenderProfile profile) {
    switch (profile) {
        case DlssRenderProfile::Default: return "Default (Auto)";
        case DlssRenderProfile::PresetA: return "Preset A (Classic)";
        case DlssRenderProfile::PresetB: return "Preset B (Ultra Perf)";
        case DlssRenderProfile::PresetC: return "Preset C (Fast Motion)";
        case DlssRenderProfile::PresetD: return "Preset D (Stable)";
        case DlssRenderProfile::PresetE: return "Preset E (CNN Balanced)";
        case DlssRenderProfile::PresetF: return "Preset F (DLAA / UltraPerf)";
        case DlssRenderProfile::PresetJ: return "Preset J (Transformer)";
        case DlssRenderProfile::PresetK: return "Preset K (Transformer Latest)";
        default:                         return "Default";
    }
}

const char* GetBackendModeName(UpscalerBackendMode mode) {
    switch (mode) {
        case UpscalerBackendMode::Auto:              return "Auto (NGX DLSS -> GL CAS)";
        case UpscalerBackendMode::ForceNgxDlss:      return "NVIDIA NGX DLSS (D3D11 Interop)";
        case UpscalerBackendMode::OpenGlCasFallback: return "OpenGL CAS Upscaler (Sin RTX)";
        default:                                     return "Auto";
    }
}

RenderResolution ComputeRenderResolution(
    uint32_t displayWidth,
    uint32_t displayHeight,
    DlssQualityPreset preset,
    float customScale) {
    RenderResolution res{};
    displayWidth = std::max<uint32_t>(displayWidth, 64);
    displayHeight = std::max<uint32_t>(displayHeight, 64);

    if (preset == DlssQualityPreset::Off || preset == DlssQualityPreset::DLAA) {
        res.width = displayWidth;
        res.height = displayHeight;
        res.scaleFactor = 1.0f;
        return res;
    }

    const float scale = GetPresetScaleFactor(preset, customScale);
    // Align to even pixel dimensions for cleaner texture interop and DLSS evaluation.
    uint32_t rw = static_cast<uint32_t>(std::lround(static_cast<double>(displayWidth) * scale));
    uint32_t rh = static_cast<uint32_t>(std::lround(static_cast<double>(displayHeight) * scale));
    rw = std::clamp<uint32_t>(rw & ~1u, 64u, displayWidth);
    rh = std::clamp<uint32_t>(rh & ~1u, 64u, displayHeight);

    res.width = rw;
    res.height = rh;
    res.scaleFactor = scale;
    return res;
}

namespace {
float Halton(uint32_t index, uint32_t base) {
    float result = 0.0f;
    float f = 1.0f / static_cast<float>(base);
    uint32_t i = index;
    while (i > 0) {
        result += f * static_cast<float>(i % base);
        i /= base;
        f /= static_cast<float>(base);
    }
    return result;
}
} // namespace

uint32_t ComputeJitterPhaseCount(float scaleFactor) {
    const float invScale = 1.0f / std::clamp(scaleFactor, 0.33f, 1.0f);
    // NVIDIA DLSS Programming Guide formula: ceil(8 * (outputWidth / renderWidth)^2)
    return std::max<uint32_t>(8u, static_cast<uint32_t>(std::ceil(8.0f * invScale * invScale)));
}

void ComputeHaltonJitter(uint32_t frameIndex, uint32_t phaseCount, float& outJitterX, float& outJitterY) {
    const uint32_t idx = (frameIndex % std::max<uint32_t>(phaseCount, 1u)) + 1u;
    outJitterX = Halton(idx, 2) - 0.5f;
    outJitterY = Halton(idx, 3) - 0.5f;
}

ConfigManager& ConfigManager::Get() {
    static ConfigManager instance;
    return instance;
}

void ConfigManager::SetIniPath(const std::wstring& path) {
    m_iniPath = path;
}

bool ConfigManager::Load() {
    if (m_iniPath.empty()) {
        return false;
    }

    auto readInt = [&](const wchar_t* key, int defVal) -> int {
        return static_cast<int>(GetPrivateProfileIntW(L"DLSS", key, defVal, m_iniPath.c_str()));
    };
    auto readFloat = [&](const wchar_t* key, float defVal) -> float {
        wchar_t buf[64]{};
        wchar_t defStr[64]{};
        swprintf_s(defStr, L"%.4f", defVal);
        GetPrivateProfileStringW(L"DLSS", key, defStr, buf, 64, m_iniPath.c_str());
        return static_cast<float>(_wtof(buf));
    };

    m_config.enabled = readInt(L"Enabled", 1) != 0;
    const int presetVal = std::clamp(readInt(L"QualityPreset", static_cast<int>(DlssQualityPreset::Off)),
                                     0, static_cast<int>(DlssQualityPreset::Count) - 1);
    m_config.qualityPreset = static_cast<DlssQualityPreset>(presetVal);

    const int profileVal = std::clamp(readInt(L"RenderProfile", static_cast<int>(DlssRenderProfile::Default)),
                                      0, static_cast<int>(DlssRenderProfile::Count) - 1);
    m_config.renderProfile = static_cast<DlssRenderProfile>(profileVal);

    const int backendVal = std::clamp(readInt(L"BackendMode", static_cast<int>(UpscalerBackendMode::Auto)),
                                      0, static_cast<int>(UpscalerBackendMode::Count) - 1);
    m_config.backendMode = static_cast<UpscalerBackendMode>(backendVal);

    m_config.customRenderScale = std::clamp(readFloat(L"CustomRenderScale", 0.67f), 0.33f, 1.0f);
    m_config.sharpness = std::clamp(readFloat(L"Sharpness", 0.45f), 0.0f, 1.0f);
    m_config.mvScale = std::clamp(readFloat(L"MvScale", 1.0f), 0.0f, 1.5f);
    m_config.cockpitDepthCutoff = std::clamp(readFloat(L"CockpitDepthCutoff", 0.955f), 0.0f, 0.995f);
    m_config.enableJitter = readInt(L"EnableJitter", 1) != 0;
    m_config.invertJitterX = readInt(L"InvertJitterX", 0) != 0;
    m_config.invertJitterY = readInt(L"InvertJitterY", 0) != 0;
    m_config.enableCameraMotionVectors = readInt(L"EnableCameraMotionVectors", 1) != 0;
    m_config.invertMvX = readInt(L"InvertMvX", 0) != 0;
    m_config.invertMvY = readInt(L"InvertMvY", 0) != 0;
    m_config.detectHudOrthoPass = readInt(L"DetectHudOrthoPass", 1) != 0;
    m_config.onlyActiveOnTrack = readInt(L"OnlyActiveOnTrack", 1) != 0;
    m_config.scaleInternal3dFbos = readInt(L"ScaleInternal3dFbos", 1) != 0;
    m_config.showMiniFpsHud = readInt(L"ShowMiniFpsHud", 0) != 0;
    m_config.toggleKeyVk = readInt(L"ToggleKeyVK", VK_F6);
    m_config.modDataVersion = readInt(L"ModDataVersion", 8);
    m_config.interfaceVersion = readInt(L"InterfaceVersion", 9);

    m_dirty = true;
    Logger::Info("Config loaded: preset=%s, scale=%.2f, sharpness=%.2f, toggleVK=0x%X",
                 GetPresetName(m_config.qualityPreset), m_config.customRenderScale,
                 m_config.sharpness, m_config.toggleKeyVk);
    return true;
}

bool ConfigManager::Save() const {
    if (m_iniPath.empty()) {
        return false;
    }

    auto writeInt = [&](const wchar_t* key, int val) {
        wchar_t buf[32]{};
        swprintf_s(buf, L"%d", val);
        WritePrivateProfileStringW(L"DLSS", key, buf, m_iniPath.c_str());
    };
    auto writeFloat = [&](const wchar_t* key, float val) {
        wchar_t buf[32]{};
        swprintf_s(buf, L"%.4f", val);
        WritePrivateProfileStringW(L"DLSS", key, buf, m_iniPath.c_str());
    };

    writeInt(L"Enabled", m_config.enabled ? 1 : 0);
    writeInt(L"QualityPreset", static_cast<int>(m_config.qualityPreset));
    writeInt(L"RenderProfile", static_cast<int>(m_config.renderProfile));
    writeInt(L"BackendMode", static_cast<int>(m_config.backendMode));
    writeFloat(L"CustomRenderScale", m_config.customRenderScale);
    writeFloat(L"Sharpness", m_config.sharpness);
    writeFloat(L"MvScale", m_config.mvScale);
    writeFloat(L"CockpitDepthCutoff", m_config.cockpitDepthCutoff);
    writeInt(L"EnableJitter", m_config.enableJitter ? 1 : 0);
    writeInt(L"InvertJitterX", m_config.invertJitterX ? 1 : 0);
    writeInt(L"InvertJitterY", m_config.invertJitterY ? 1 : 0);
    writeInt(L"EnableCameraMotionVectors", m_config.enableCameraMotionVectors ? 1 : 0);
    writeInt(L"InvertMvX", m_config.invertMvX ? 1 : 0);
    writeInt(L"InvertMvY", m_config.invertMvY ? 1 : 0);
    writeInt(L"DetectHudOrthoPass", m_config.detectHudOrthoPass ? 1 : 0);
    writeInt(L"OnlyActiveOnTrack", m_config.onlyActiveOnTrack ? 1 : 0);
    writeInt(L"ScaleInternal3dFbos", m_config.scaleInternal3dFbos ? 1 : 0);
    writeInt(L"ShowMiniFpsHud", m_config.showMiniFpsHud ? 1 : 0);
    writeInt(L"ToggleKeyVK", m_config.toggleKeyVk);
    writeInt(L"ModDataVersion", m_config.modDataVersion);
    writeInt(L"InterfaceVersion", m_config.interfaceVersion);

    Logger::Info("Config saved.");
    return true;
}

} // namespace mxb_dlss
