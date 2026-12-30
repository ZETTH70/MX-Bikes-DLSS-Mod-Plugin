#include "dlss_bridge.h"
#include "logger.h"

#include <dxgi.h>
#include <algorithm>
#include <vector>

namespace mxb_dlss {

namespace {

const char* kFullscreenVertSrc = R"GLSL(
#version 330 core
out vec2 vUv;
void main() {
    vec2 pos = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    vUv = pos;
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

// Pure OpenGL Contrast Adaptive Sharpening (CAS) pass (used both for post-DLSS sharpening and GL fallback)
const char* kCasUpscaleFragSrc = R"GLSL(
#version 330 core
in vec2 vUv;
out vec4 fragColor;

uniform sampler2D uColorTex;
uniform vec2 uRenderTexelSize;
uniform float uSharpness;
uniform int uFlipY;

void main() {
    vec2 uv = (uFlipY != 0) ? vec2(vUv.x, 1.0 - vUv.y) : vUv;
    vec3 c = texture(uColorTex, uv).rgb;
    if (uSharpness <= 0.001) {
        fragColor = vec4(c, 1.0);
        return;
    }

    vec3 n = texture(uColorTex, uv + vec2(0.0, -uRenderTexelSize.y)).rgb;
    vec3 s = texture(uColorTex, uv + vec2(0.0,  uRenderTexelSize.y)).rgb;
    vec3 w = texture(uColorTex, uv + vec2(-uRenderTexelSize.x, 0.0)).rgb;
    vec3 e = texture(uColorTex, uv + vec2( uRenderTexelSize.x, 0.0)).rgb;

    vec3 minRgb = min(c, min(min(n, s), min(w, e)));
    vec3 maxRgb = max(c, max(max(n, s), max(w, e)));
    vec3 invMax = 1.0 / max(maxRgb, vec3(1e-4));

    vec3 amp = clamp(min(minRgb, 2.0 - maxRgb) * invMax, 0.0, 1.0);
    amp = sqrt(amp);

    float peak = -1.0 / mix(8.0, 5.0, clamp(uSharpness, 0.0, 1.0));
    vec3 weight = amp * peak;
    vec3 outRgb = (c + (n + s + w + e) * weight) / (1.0 + 4.0 * weight);

    fragColor = vec4(clamp(outRgb, 0.0, 1.0), 1.0);
}
)GLSL";

#if MXB_HAS_NGX_SDK
NVSDK_NGX_PerfQuality_Value ToNgxQuality(DlssQualityPreset preset) {
    switch (preset) {
        case DlssQualityPreset::UltraPerformance: return NVSDK_NGX_PerfQuality_Value_UltraPerformance;
        case DlssQualityPreset::Performance:      return NVSDK_NGX_PerfQuality_Value_MaxPerf;
        case DlssQualityPreset::Balanced:         return NVSDK_NGX_PerfQuality_Value_Balanced;
        case DlssQualityPreset::Quality:          return NVSDK_NGX_PerfQuality_Value_MaxQuality;
        case DlssQualityPreset::UltraQuality:     return NVSDK_NGX_PerfQuality_Value_MaxQuality; // DLSS 4 rejects UltraQuality enum (0xBAD00010); use MaxQuality with 77% InWidth/InHeight
        case DlssQualityPreset::DLAA:             return NVSDK_NGX_PerfQuality_Value_DLAA;
        case DlssQualityPreset::Custom:
        default:                                  return NVSDK_NGX_PerfQuality_Value_MaxQuality;
    }
}

unsigned int ToNgxRenderPreset(DlssRenderProfile profile) {
    // Use stable NGX ABI preset IDs directly so this compiles across all DLSS 3.x and 4.x SDK headers
    // (older Preset A-D enum identifiers were removed in newer NVIDIA DLSS SDK releases).
    switch (profile) {
        case DlssRenderProfile::PresetA: return 1u;  // Classic A (legacy)
        case DlssRenderProfile::PresetB: return 2u;  // Classic B (legacy)
        case DlssRenderProfile::PresetC: return 3u;  // Classic C (legacy)
        case DlssRenderProfile::PresetD: return 4u;  // Classic D (legacy)
        case DlssRenderProfile::PresetE: return 5u;  // CNN E
        case DlssRenderProfile::PresetF: return 6u;  // CNN F (DLAA / UltraPerf)
        case DlssRenderProfile::PresetJ: return 10u; // Transformer J (DLSS 3.10+/4.0)
        case DlssRenderProfile::PresetK: return 11u; // Transformer K (DLSS 3.10+/4.0+)
        case DlssRenderProfile::Default:
        default:                         return 0u;  // NVSDK_NGX_DLSS_Hint_Render_Preset_Default
    }
}
#endif

#if MXB_HAS_NGX_SDK
void NVSDK_CONV NgxLogCallback(const char* message, NVSDK_NGX_Logging_Level loggingLevel, NVSDK_NGX_Feature sourceComponent) {
    (void)loggingLevel;
    (void)sourceComponent;
    if (message && message[0] != '\0') {
        Logger::Info("[NGX] %s", message);
    }
}
#endif

std::wstring GetExecutableDirectory() {
    wchar_t buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return L".";
    std::wstring s(buf, len);
    const size_t pos = s.find_last_of(L"\\/");
    return (pos != std::wstring::npos) ? s.substr(0, pos) : L".";
}

std::wstring GetCurrentDllDirectory() {
    HMODULE hMod = nullptr;
    if (GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&GetCurrentDllDirectory),
            &hMod) && hMod) {
        wchar_t buf[MAX_PATH]{};
        DWORD len = GetModuleFileNameW(hMod, buf, MAX_PATH);
        if (len > 0 && len < MAX_PATH) {
            std::wstring s(buf, len);
            const size_t pos = s.find_last_of(L"\\/");
            if (pos != std::wstring::npos) return s.substr(0, pos);
        }
    }
    return L".";
}

std::string WideToUtf8(const wchar_t* wstr) {
    if (!wstr) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

} // namespace

DlssBridge::~DlssBridge() {
    Shutdown();
}

bool DlssBridge::Init(const std::wstring& pluginDataDir) {
    if (m_status.initialized) {
        return true;
    }

    m_dataDir = pluginDataDir;
    InitGlCasFallback();

    if (Gl().hasDxInterop) {
        if (InitD3D11AndInterop()) {
            m_status.dxInteropAvailable = true;
            InitNgx(pluginDataDir);
        }
    } else {
        m_status.statusMessage = "WGL_NV_DX_interop2 unavailable (using OpenGL CAS)";
        Logger::Warn("%s", m_status.statusMessage.c_str());
    }

    m_status.initialized = true;
    return true;
}

void DlssBridge::Shutdown() {
    ReleaseNgxDlssFeature();
    ReleaseInteropResources();

#if MXB_HAS_NGX_SDK
    if (m_ngxParams) {
        NVSDK_NGX_D3D11_DestroyParameters(m_ngxParams);
        m_ngxParams = nullptr;
    }
    if (m_ngxInitialized) {
        NVSDK_NGX_D3D11_Shutdown1(m_d3dDevice.Get());
        m_ngxInitialized = false;
    }
#endif

    if (m_wglDxDevice && Gl().wglDXCloseDeviceNV) {
        Gl().wglDXCloseDeviceNV(m_wglDxDevice);
        m_wglDxDevice = nullptr;
    }

    m_d3dContext.Reset();
    m_d3dDevice.Reset();

    if (m_copyReadFbo) {
        Gl().DeleteFramebuffers(1, &m_copyReadFbo);
        m_copyReadFbo = 0;
    }
    if (m_copyDrawFbo) {
        Gl().DeleteFramebuffers(1, &m_copyDrawFbo);
        m_copyDrawFbo = 0;
    }
    if (m_casProgram) {
        Gl().DeleteProgram(m_casProgram);
        m_casProgram = 0;
    }
    if (m_dummyVao) {
        Gl().DeleteVertexArrays(1, &m_dummyVao);
        m_dummyVao = 0;
    }

    m_status = BridgeStatus{};
}

bool DlssBridge::InitGlCasFallback() {
    m_casProgram = CompileGlProgram(kFullscreenVertSrc, kCasUpscaleFragSrc, "GL_CAS_Upscale");
    Gl().GenVertexArrays(1, &m_dummyVao);
    Gl().GenFramebuffers(1, &m_copyReadFbo);
    Gl().GenFramebuffers(1, &m_copyDrawFbo);
    return m_casProgram != 0;
}

bool DlssBridge::InitD3D11AndInterop() {
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        m_status.statusMessage = "Failed to create DXGIFactory1";
        Logger::Error("%s", m_status.statusMessage.c_str());
        return false;
    }

    Microsoft::WRL::ComPtr<IDXGIAdapter1> chosenAdapter;
    for (UINT i = 0;; ++i) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
            continue;
        }
        if (!chosenAdapter || desc.VendorId == 0x10DE) { // Prefer NVIDIA adapter
            chosenAdapter = adapter;
            m_status.gpuAdapterName = WideToUtf8(desc.Description);
            if (desc.VendorId == 0x10DE) {
                break;
            }
        }
    }

    D3D_FEATURE_LEVEL featureLevels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    D3D_FEATURE_LEVEL obtainedLevel = D3D_FEATURE_LEVEL_11_0;

    HRESULT hr = D3D11CreateDevice(
        chosenAdapter.Get(),
        chosenAdapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        0,
        featureLevels,
        _countof(featureLevels),
        D3D11_SDK_VERSION,
        &m_d3dDevice,
        &obtainedLevel,
        &m_d3dContext);

    if (FAILED(hr)) {
        m_status.statusMessage = "Failed to create ID3D11Device for interop";
        Logger::Error("D3D11CreateDevice failed: 0x%08X", static_cast<unsigned>(hr));
        return false;
    }

    m_wglDxDevice = Gl().wglDXOpenDeviceNV(m_d3dDevice.Get());
    if (!m_wglDxDevice) {
        m_status.statusMessage = "wglDXOpenDeviceNV failed (non-NVIDIA GPU or incompatible driver)";
        Logger::Warn("%s", m_status.statusMessage.c_str());
        return false;
    }

    Logger::Info("D3D11 + WGL_NV_DX_interop2 initialized on adapter: %s", m_status.gpuAdapterName.c_str());
    return true;
}

bool DlssBridge::InitNgx(const std::wstring& pluginDataDir) {
#if MXB_HAS_NGX_SDK
    const std::wstring exeDir = GetExecutableDirectory();
    const std::wstring dllDir = GetCurrentDllDirectory();
    const wchar_t* searchPaths[2] = { exeDir.c_str(), dllDir.c_str() };

    NVSDK_NGX_FeatureCommonInfo commonInfo{};
    commonInfo.PathListInfo.Path = searchPaths;
    commonInfo.PathListInfo.Length = 2;
    commonInfo.LoggingInfo.LoggingCallback = &NgxLogCallback;
    commonInfo.LoggingInfo.MinimumLoggingLevel = NVSDK_NGX_LOGGING_LEVEL_ON;
    commonInfo.LoggingInfo.DisableOtherLoggingSinks = false;

    Logger::Info("NGX search paths: [0]=%s | [1]=%s",
                 WideToUtf8(exeDir.c_str()).c_str(), WideToUtf8(dllDir.c_str()).c_str());

    // Use standard NVIDIA DLSS SDK public AppId (231313132) with explicit PathListInfo so nvngx_dlss.dll is found
    constexpr unsigned long long kPublicSdkAppId = 231313132ULL;
    NVSDK_NGX_Result res = NVSDK_NGX_D3D11_Init(
        kPublicSdkAppId,
        pluginDataDir.c_str(),
        m_d3dDevice.Get(),
        &commonInfo);

    if (NVSDK_NGX_FAILED(res)) {
        Logger::Warn("NVSDK_NGX_D3D11_Init(AppId) failed: 0x%08X, retrying with ProjectID...", static_cast<unsigned>(res));
        constexpr const char* kProjectId = "A4F1C840-6B92-4E2F-9F1A-0D584D584201";
        res = NVSDK_NGX_D3D11_Init_with_ProjectID(
            kProjectId,
            NVSDK_NGX_ENGINE_TYPE_CUSTOM,
            "1.0",
            pluginDataDir.c_str(),
            m_d3dDevice.Get(),
            &commonInfo);
    }

    if (NVSDK_NGX_FAILED(res)) {
        m_status.ngxAvailable = false;
        m_status.statusMessage = "NGX Init failed (check RTX GPU, driver, and nvngx_dlss.dll)";
        Logger::Warn("NVSDK_NGX_D3D11_Init failed: 0x%08X", static_cast<unsigned>(res));
        return false;
    }

    m_ngxInitialized = true;
    res = NVSDK_NGX_D3D11_GetCapabilityParameters(&m_ngxParams);
    if (NVSDK_NGX_FAILED(res) || !m_ngxParams) {
        m_status.ngxAvailable = false;
        m_status.statusMessage = "Failed to query NGX capability parameters";
        Logger::Warn("NVSDK_NGX_D3D11_GetCapabilityParameters failed: 0x%08X", static_cast<unsigned>(res));
        return false;
    }

    int dlssAvailable = 0;
    int needsUpdatedDriver = 0;
    int featureInitResult = 0;
    m_ngxParams->Get(NVSDK_NGX_Parameter_SuperSampling_Available, &dlssAvailable);
    m_ngxParams->Get(NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver, &needsUpdatedDriver);
    m_ngxParams->Get(NVSDK_NGX_Parameter_SuperSampling_FeatureInitResult, &featureInitResult);

    Logger::Info("NGX Capabilities: SuperSampling_Available=%d, NeedsUpdatedDriver=%d, FeatureInitResult=0x%08X",
                 dlssAvailable, needsUpdatedDriver, static_cast<unsigned>(featureInitResult));

    if (!dlssAvailable) {
        m_status.ngxAvailable = false;
        m_status.statusMessage = "DLSS unavailable (see MXB_DLSS.log for FeatureInitResult)";
        Logger::Warn("%s", m_status.statusMessage.c_str());
        return false;
    }

    m_status.ngxAvailable = true;
    m_status.statusMessage = "NVIDIA NGX DLSS ready";
    Logger::Info("NVIDIA NGX DLSS initialized successfully.");
    return true;
#else
    (void)pluginDataDir;
    m_status.ngxAvailable = false;
    m_status.statusMessage = "Built without NVIDIA DLSS SDK (using OpenGL CAS fallback)";
    Logger::Info("%s", m_status.statusMessage.c_str());
    return false;
#endif
}

void DlssBridge::ReleaseInteropResources() {
    auto releaseTex = [&](SharedTexture& st) {
        if (st.interopHandle && m_wglDxDevice && Gl().wglDXUnregisterObjectNV) {
            Gl().wglDXUnregisterObjectNV(m_wglDxDevice, st.interopHandle);
            st.interopHandle = nullptr;
        }
        if (st.glTex) {
            glDeleteTextures(1, &st.glTex);
            st.glTex = 0;
        }
        st.d3dTex.Reset();
    };

    releaseTex(m_sharedColorIn);
    releaseTex(m_sharedDepthIn);
    releaseTex(m_sharedMvIn);
    releaseTex(m_sharedColorOut);
    m_dlssOutputUavTex.Reset();
}

bool DlssBridge::RecreateInteropResources(uint32_t renderW, uint32_t renderH, uint32_t displayW, uint32_t displayH) {
    ReleaseInteropResources();
    if (!m_d3dDevice || !m_wglDxDevice) {
        return false;
    }

    auto createShared = [&](SharedTexture& dst, uint32_t w, uint32_t h, DXGI_FORMAT fmt, UINT bindFlags, GLenum access) -> bool {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = w;
        td.Height = h;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = fmt;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = bindFlags;

        HRESULT hr = m_d3dDevice->CreateTexture2D(&td, nullptr, &dst.d3dTex);
        if (FAILED(hr)) {
            Logger::Error("CreateTexture2D (%ux%u fmt=%d) failed: 0x%08X", w, h, static_cast<int>(fmt), static_cast<unsigned>(hr));
            return false;
        }

        glGenTextures(1, &dst.glTex);
        dst.interopHandle = Gl().wglDXRegisterObjectNV(
            m_wglDxDevice, dst.d3dTex.Get(), dst.glTex, GL_TEXTURE_2D, access);
        if (!dst.interopHandle) {
            Logger::Error("wglDXRegisterObjectNV failed for %ux%u fmt=%d", w, h, static_cast<int>(fmt));
            return false;
        }
        return true;
    };

    bool ok = true;
    ok &= createShared(m_sharedColorIn,  renderW,  renderH,  DXGI_FORMAT_R8G8B8A8_UNORM,
                       D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, WGL_ACCESS_WRITE_DISCARD_NV);
    ok &= createShared(m_sharedDepthIn,  renderW,  renderH,  DXGI_FORMAT_R32_FLOAT,
                       D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, WGL_ACCESS_WRITE_DISCARD_NV);
    ok &= createShared(m_sharedMvIn,     renderW,  renderH,  DXGI_FORMAT_R16G16_FLOAT,
                       D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, WGL_ACCESS_WRITE_DISCARD_NV);
    ok &= createShared(m_sharedColorOut, displayW, displayH, DXGI_FORMAT_R8G8B8A8_UNORM,
                       D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
                       WGL_ACCESS_READ_ONLY_NV);

    // Separate pure D3D11 UAV texture for DLSS output (wglDXRegisterObjectNV can reject UAV-bound textures)
    D3D11_TEXTURE2D_DESC uavDesc{};
    uavDesc.Width = displayW;
    uavDesc.Height = displayH;
    uavDesc.MipLevels = 1;
    uavDesc.ArraySize = 1;
    uavDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    uavDesc.SampleDesc.Count = 1;
    uavDesc.Usage = D3D11_USAGE_DEFAULT;
    uavDesc.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(m_d3dDevice->CreateTexture2D(&uavDesc, nullptr, &m_dlssOutputUavTex))) {
        Logger::Error("CreateTexture2D for DLSS UAV output (%ux%u) failed", displayW, displayH);
        ok = false;
    }

    if (!ok) {
        ReleaseInteropResources();
    }
    return ok;
}

void DlssBridge::ReleaseNgxDlssFeature() {
#if MXB_HAS_NGX_SDK
    if (m_dlssFeature) {
        NVSDK_NGX_D3D11_ReleaseFeature(m_dlssFeature);
        m_dlssFeature = nullptr;
    }
#endif
}

bool DlssBridge::RecreateNgxDlssFeature(
    uint32_t renderW,
    uint32_t renderH,
    uint32_t displayW,
    uint32_t displayH,
    const PluginConfig& cfg) {
#if MXB_HAS_NGX_SDK
    ReleaseNgxDlssFeature();
    if (!m_status.ngxAvailable || !m_ngxParams || !m_d3dContext) {
        return false;
    }

    const unsigned int presetHint = ToNgxRenderPreset(cfg.renderProfile);
#ifdef NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_DLAA
    m_ngxParams->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_DLAA, presetHint);
    m_ngxParams->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Quality, presetHint);
    m_ngxParams->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Balanced, presetHint);
    m_ngxParams->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Performance, presetHint);
    m_ngxParams->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_UltraPerformance, presetHint);
#endif

    NVSDK_NGX_DLSS_Create_Params createParams{};
    createParams.Feature.InWidth = renderW;
    createParams.Feature.InHeight = renderH;
    createParams.Feature.InTargetWidth = displayW;
    createParams.Feature.InTargetHeight = displayH;
    createParams.Feature.InPerfQualityValue = ToNgxQuality(cfg.qualityPreset);
    createParams.InFeatureCreateFlags =
        NVSDK_NGX_DLSS_Feature_Flags_MVLowRes |
        NVSDK_NGX_DLSS_Feature_Flags_AutoExposure;

    NVSDK_NGX_Result res = NGX_D3D11_CREATE_DLSS_EXT(
        m_d3dContext.Get(),
        &m_dlssFeature,
        m_ngxParams,
        &createParams);

    if (NVSDK_NGX_FAILED(res)) {
        Logger::Error("NGX_D3D11_CREATE_DLSS_EXT failed: 0x%08X (%ux%u -> %ux%u)",
                      static_cast<unsigned>(res), renderW, renderH, displayW, displayH);
        m_status.statusMessage = "Failed to create DLSS feature instance";
        return false;
    }

    Logger::Info("DLSS feature created: %ux%u -> %ux%u (%s, %s)",
                 renderW, renderH, displayW, displayH,
                 GetPresetName(cfg.qualityPreset), GetRenderProfileName(cfg.renderProfile));
    return true;
#else
    (void)renderW; (void)renderH; (void)displayW; (void)displayH; (void)cfg;
    return false;
#endif
}

bool DlssBridge::EnsureConfigured(
    uint32_t renderWidth,
    uint32_t renderHeight,
    uint32_t displayWidth,
    uint32_t displayHeight,
    const PluginConfig& cfg) {
    m_status.renderWidth = renderWidth;
    m_status.renderHeight = renderHeight;
    m_status.displayWidth = displayWidth;
    m_status.displayHeight = displayHeight;

    const bool dimsChanged =
        (renderWidth != m_curRenderW) || (renderHeight != m_curRenderH) ||
        (displayWidth != m_curDisplayW) || (displayHeight != m_curDisplayH);
    const bool modeChanged =
        (cfg.qualityPreset != m_curPreset) ||
        (cfg.renderProfile != m_curProfile) ||
        (cfg.backendMode != m_curBackend);

    if (!dimsChanged && !modeChanged) {
        return true;
    }

    m_curRenderW = renderWidth;
    m_curRenderH = renderHeight;
    m_curDisplayW = displayWidth;
    m_curDisplayH = displayHeight;
    m_curPreset = cfg.qualityPreset;
    m_curProfile = cfg.renderProfile;
    m_curBackend = cfg.backendMode;

    const bool wantNgx =
        (cfg.backendMode != UpscalerBackendMode::OpenGlCasFallback) &&
        m_status.dxInteropAvailable &&
        m_status.ngxAvailable;

    if (wantNgx) {
        if (RecreateInteropResources(renderWidth, renderHeight, displayWidth, displayHeight) &&
            RecreateNgxDlssFeature(renderWidth, renderHeight, displayWidth, displayHeight, cfg)) {
            m_status.usingNgxDlss = true;
            m_status.statusMessage = "Active: NVIDIA NGX DLSS";
            return true;
        }
    }

    m_status.usingNgxDlss = false;
    if (cfg.backendMode == UpscalerBackendMode::ForceNgxDlss) {
        m_status.statusMessage = "Forced NGX DLSS unavailable";
        return false;
    }

    m_status.statusMessage = m_status.ngxCompiledIn
        ? "Active: OpenGL CAS Fallback"
        : "Active: OpenGL CAS (Build with DLSS SDK for RTX DLSS)";
    return true;
}

bool DlssBridge::UpscaleAndPresentToBackbuffer(const UpscaleFrameInputs& in, const PluginConfig& cfg) {
    if (m_status.usingNgxDlss && cfg.backendMode != UpscalerBackendMode::OpenGlCasFallback) {
        if (EvaluateNgxDlss(in)) {
            return true;
        }
    }

    if (cfg.backendMode == UpscalerBackendMode::ForceNgxDlss) {
        return false;
    }
    return EvaluateGlCasFallback(in);
}

bool DlssBridge::EvaluateNgxDlss(const UpscaleFrameInputs& in) {
#if MXB_HAS_NGX_SDK
    if (!m_dlssFeature || !m_wglDxDevice || !m_sharedColorIn.interopHandle) {
        return false;
    }

    HANDLE inputHandles[3] = {
        m_sharedColorIn.interopHandle,
        m_sharedDepthIn.interopHandle,
        m_sharedMvIn.interopHandle
    };

    if (!Gl().wglDXLockObjectsNV(m_wglDxDevice, 3, inputHandles)) {
        Logger::Warn("wglDXLockObjectsNV(inputs) failed");
        return false;
    }

    const GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST);
    if (prevScissor) glDisable(GL_SCISSOR_TEST);

    auto blitTex = [&](GLuint srcTex, GLuint dstTex, uint32_t w, uint32_t h) {
        Gl().BindFramebuffer(GL_READ_FRAMEBUFFER, m_copyReadFbo);
        Gl().FramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, srcTex, 0);
        Gl().BindFramebuffer(GL_DRAW_FRAMEBUFFER, m_copyDrawFbo);
        Gl().FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dstTex, 0);
        // Flip Y between OpenGL bottom-left origin and D3D11 top-left origin
        Gl().BlitFramebuffer(0, 0, w, h, 0, h, w, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    };

    blitTex(in.glColorTexture,       m_sharedColorIn.glTex, in.renderWidth, in.renderHeight);
    blitTex(in.glLinearDepthTexture, m_sharedDepthIn.glTex, in.renderWidth, in.renderHeight);
    blitTex(in.glMotionVecTexture,   m_sharedMvIn.glTex,    in.renderWidth, in.renderHeight);

    Gl().BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    Gl().BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    Gl().wglDXUnlockObjectsNV(m_wglDxDevice, 3, inputHandles);

    NVSDK_NGX_D3D11_DLSS_Eval_Params evalParams{};
    evalParams.Feature.pInColor = m_sharedColorIn.d3dTex.Get();
    evalParams.Feature.pInOutput = m_dlssOutputUavTex.Get();
    evalParams.Feature.InSharpness = std::clamp(in.sharpness, 0.0f, 1.0f);
    evalParams.pInDepth = m_sharedDepthIn.d3dTex.Get();
    evalParams.pInMotionVectors = m_sharedMvIn.d3dTex.Get();
    evalParams.InJitterOffsetX = in.jitterX;
    evalParams.InJitterOffsetY = in.jitterY;
    evalParams.InRenderSubrectDimensions.Width = in.renderWidth;
    evalParams.InRenderSubrectDimensions.Height = in.renderHeight;
    evalParams.InMVScaleX = static_cast<float>(in.renderWidth);
    evalParams.InMVScaleY = static_cast<float>(in.renderHeight);
    evalParams.InReset = in.resetHistory ? 1 : 0;

    NVSDK_NGX_Result res = NGX_D3D11_EVALUATE_DLSS_EXT(
        m_d3dContext.Get(),
        m_dlssFeature,
        m_ngxParams,
        &evalParams);

    if (!NVSDK_NGX_FAILED(res)) {
        m_d3dContext->CopyResource(m_sharedColorOut.d3dTex.Get(), m_dlssOutputUavTex.Get());
    }
    m_d3dContext->Flush();

    if (NVSDK_NGX_FAILED(res)) {
        static bool loggedEvalFail = false;
        if (!loggedEvalFail) {
            Logger::Error("NGX_D3D11_EVALUATE_DLSS_EXT failed: 0x%08X", static_cast<unsigned>(res));
            loggedEvalFail = true;
        }
        if (prevScissor) glEnable(GL_SCISSOR_TEST);
        return false;
    }

    HANDLE outHandle = m_sharedColorOut.interopHandle;
    if (!Gl().wglDXLockObjectsNV(m_wglDxDevice, 1, &outHandle)) {
        if (prevScissor) glEnable(GL_SCISSOR_TEST);
        return false;
    }

    if (in.sharpness > 0.01f && m_casProgram) {
        // DLSS 4 ignores legacy InSharpness; apply crisp post-DLSS CAS sharpening directly onto FBO 0
        GLint prevProgram = 0, prevVao = 0, prevActiveTex = 0, prevTex2D = 0;
        GLint prevViewport[4]{};
        GLboolean prevDepthTest = glIsEnabled(GL_DEPTH_TEST);
        GLboolean prevBlend = glIsEnabled(GL_BLEND);
        GLboolean prevCull = glIsEnabled(GL_CULL_FACE);

        glGetIntegerv(GL_CURRENT_PROGRAM, &prevProgram);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActiveTex);
        glGetIntegerv(GL_VIEWPORT, prevViewport);

        Gl().BindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, static_cast<GLsizei>(in.displayWidth), static_cast<GLsizei>(in.displayHeight));
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);

        Gl().UseProgram(m_casProgram);
        Gl().ActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex2D);
        glBindTexture(GL_TEXTURE_2D, m_sharedColorOut.glTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

        Gl().Uniform1i(Gl().GetUniformLocation(m_casProgram, "uColorTex"), 0);
        Gl().Uniform2f(Gl().GetUniformLocation(m_casProgram, "uRenderTexelSize"),
                       1.0f / static_cast<float>(std::max<uint32_t>(in.displayWidth, 1u)),
                       1.0f / static_cast<float>(std::max<uint32_t>(in.displayHeight, 1u)));
        Gl().Uniform1f(Gl().GetUniformLocation(m_casProgram, "uSharpness"), in.sharpness);
        Gl().Uniform1i(Gl().GetUniformLocation(m_casProgram, "uFlipY"), 1);

        Gl().BindVertexArray(m_dummyVao);
        glDrawArrays(GL_TRIANGLES, 0, 3);

        Gl().BindVertexArray(static_cast<GLuint>(prevVao));
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex2D));
        Gl().ActiveTexture(static_cast<GLenum>(prevActiveTex));
        Gl().UseProgram(static_cast<GLuint>(prevProgram));
        glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
        if (prevDepthTest) glEnable(GL_DEPTH_TEST);
        if (prevBlend) glEnable(GL_BLEND);
        if (prevCull) glEnable(GL_CULL_FACE);
    } else {
        Gl().BindFramebuffer(GL_READ_FRAMEBUFFER, m_copyReadFbo);
        Gl().FramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_sharedColorOut.glTex, 0);
        Gl().BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        // Flip Y back from D3D11 top-left to OpenGL bottom-left backbuffer
        Gl().BlitFramebuffer(
            0, 0, in.displayWidth, in.displayHeight,
            0, in.displayHeight, in.displayWidth, 0,
            GL_COLOR_BUFFER_BIT, GL_NEAREST);
        Gl().BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    }

    Gl().wglDXUnlockObjectsNV(m_wglDxDevice, 1, &outHandle);
    if (prevScissor) glEnable(GL_SCISSOR_TEST);
    return true;
#else
    (void)in;
    return false;
#endif
}

bool DlssBridge::EvaluateGlCasFallback(const UpscaleFrameInputs& in) {
    if (!m_casProgram || !in.glColorTexture) {
        return false;
    }

    // Save minimal GL pipeline state
    GLint prevProgram = 0;
    GLint prevVao = 0;
    GLint prevActiveTex = 0;
    GLint prevTex2D = 0;
    GLint prevViewport[4]{};
    GLboolean prevDepthTest = glIsEnabled(GL_DEPTH_TEST);
    GLboolean prevBlend = glIsEnabled(GL_BLEND);
    GLboolean prevCull = glIsEnabled(GL_CULL_FACE);
    GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST);

    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProgram);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActiveTex);
    glGetIntegerv(GL_VIEWPORT, prevViewport);

    Gl().BindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, static_cast<GLsizei>(in.displayWidth), static_cast<GLsizei>(in.displayHeight));
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);

    Gl().UseProgram(m_casProgram);
    Gl().ActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex2D);
    glBindTexture(GL_TEXTURE_2D, in.glColorTexture);

    Gl().Uniform1i(Gl().GetUniformLocation(m_casProgram, "uColorTex"), 0);
    Gl().Uniform2f(Gl().GetUniformLocation(m_casProgram, "uRenderTexelSize"),
                   1.0f / static_cast<float>(std::max<uint32_t>(in.renderWidth, 1u)),
                   1.0f / static_cast<float>(std::max<uint32_t>(in.renderHeight, 1u)));
    Gl().Uniform1f(Gl().GetUniformLocation(m_casProgram, "uSharpness"), in.sharpness);
    Gl().Uniform1i(Gl().GetUniformLocation(m_casProgram, "uFlipY"), 0);

    Gl().BindVertexArray(m_dummyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // Restore GL state
    Gl().BindVertexArray(static_cast<GLuint>(prevVao));
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex2D));
    Gl().ActiveTexture(static_cast<GLenum>(prevActiveTex));
    Gl().UseProgram(static_cast<GLuint>(prevProgram));
    glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);

    if (prevDepthTest) glEnable(GL_DEPTH_TEST);
    if (prevBlend) glEnable(GL_BLEND);
    if (prevCull) glEnable(GL_CULL_FACE);
    if (prevScissor) glEnable(GL_SCISSOR_TEST);

    return true;
}

} // namespace mxb_dlss
