#pragma once

#include "config.h"
#include "gl_loader.h"

#include <d3d11.h>
#include <wrl/client.h>
#include <cstdint>
#include <string>

#if MXB_HAS_NGX_SDK
#include <nvsdk_ngx.h>
#include <nvsdk_ngx_defs.h>
#include <nvsdk_ngx_helpers.h>
#endif

namespace mxb_dlss {

struct BridgeStatus {
    bool initialized = false;
    bool ngxCompiledIn = (MXB_HAS_NGX_SDK != 0);
    bool ngxAvailable = false;
    bool dxInteropAvailable = false;
    bool usingNgxDlss = false;
    std::string gpuAdapterName = "Desconocida";
    std::string statusMessage = "Sin inicializar";
    uint32_t renderWidth = 0;
    uint32_t renderHeight = 0;
    uint32_t displayWidth = 0;
    uint32_t displayHeight = 0;
};

struct UpscaleFrameInputs {
    GLuint glColorTexture = 0;        // renderW x renderH (GL_RGBA8)
    GLuint glLinearDepthTexture = 0;  // renderW x renderH (GL_R32F)
    GLuint glMotionVecTexture = 0;    // renderW x renderH (GL_RG16F)
    uint32_t renderWidth = 0;
    uint32_t renderHeight = 0;
    uint32_t displayWidth = 0;
    uint32_t displayHeight = 0;
    float jitterX = 0.0f;
    float jitterY = 0.0f;
    float sharpness = 0.35f;
    bool resetHistory = false;
};

class DlssBridge {
public:
    DlssBridge() = default;
    ~DlssBridge();

    bool Init(const std::wstring& pluginDataDir);
    void Shutdown();

    bool EnsureConfigured(
        uint32_t renderWidth,
        uint32_t renderHeight,
        uint32_t displayWidth,
        uint32_t displayHeight,
        const PluginConfig& cfg);

    // Executes DLSS (via D3D11 interop) or OpenGL CAS fallback and blits to FBO 0.
    bool UpscaleAndPresentToBackbuffer(const UpscaleFrameInputs& in, const PluginConfig& cfg);

    const BridgeStatus& Status() const { return m_status; }

private:
    bool InitD3D11AndInterop();
    bool InitNgx(const std::wstring& pluginDataDir);
    bool InitGlCasFallback();

    bool RecreateInteropResources(uint32_t renderW, uint32_t renderH, uint32_t displayW, uint32_t displayH);
    void ReleaseInteropResources();

    bool RecreateNgxDlssFeature(uint32_t renderW, uint32_t renderH, uint32_t displayW, uint32_t displayH, const PluginConfig& cfg);
    void ReleaseNgxDlssFeature();

    bool EvaluateNgxDlss(const UpscaleFrameInputs& in);
    bool EvaluateGlCasFallback(const UpscaleFrameInputs& in);

    BridgeStatus m_status;
    std::wstring m_dataDir;

    // D3D11 + WGL_NV_DX_interop2 state
    Microsoft::WRL::ComPtr<ID3D11Device>        m_d3dDevice;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_d3dContext;
    HANDLE m_wglDxDevice = nullptr;

    struct SharedTexture {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> d3dTex;
        GLuint glTex = 0;
        HANDLE interopHandle = nullptr;
    };

    SharedTexture m_sharedColorIn;
    SharedTexture m_sharedDepthIn;
    SharedTexture m_sharedMvIn;
    SharedTexture m_sharedColorOut;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_dlssOutputUavTex;

    GLuint m_copyReadFbo = 0;
    GLuint m_copyDrawFbo = 0;

    // OpenGL CAS fallback shader
    GLuint m_casProgram = 0;
    GLuint m_dummyVao = 0;

    // Cached configuration to detect rebuild triggers
    uint32_t m_curRenderW = 0;
    uint32_t m_curRenderH = 0;
    uint32_t m_curDisplayW = 0;
    uint32_t m_curDisplayH = 0;
    DlssQualityPreset m_curPreset = DlssQualityPreset::Off;
    DlssRenderProfile m_curProfile = DlssRenderProfile::Default;
    UpscalerBackendMode m_curBackend = UpscalerBackendMode::Auto;

#if MXB_HAS_NGX_SDK
    NVSDK_NGX_Parameter* m_ngxParams = nullptr;
    NVSDK_NGX_Handle*    m_dlssFeature = nullptr;
    bool                 m_ngxInitialized = false;
#endif
};

} // namespace mxb_dlss
