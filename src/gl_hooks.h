#pragma once

#include "config.h"
#include "dlss_bridge.h"

#include <Windows.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace mxb_dlss {

struct FrameMetrics {
    float fps = 0.0f;
    float frameTimeMs = 0.0f;
    uint32_t displayWidth = 0;
    uint32_t displayHeight = 0;
    uint32_t renderWidth = 0;
    uint32_t renderHeight = 0;
    float scalePercent = 100.0f;
    bool hudPassSeparated = false;
    bool cameraMatrixCaptured = false;
    bool jitterApplied = false;
    bool onTrack = false;
    bool depthBufferPopulated = false;
    uint32_t scaledInternalFboCount = 0;
};

class GlHooks {
public:
    static GlHooks& Get();

    bool Install(const std::wstring& pluginDir);
    void Uninstall();

    const BridgeStatus& GetBridgeStatus() const { return m_bridge.Status(); }
    const FrameMetrics& GetMetrics() const { return m_metrics; }
    void RequestHistoryReset() { m_resetHistoryNextFrame = true; }
    void RequestFrameTrace() { m_traceRequested = true; }
    void SetOnTrack(bool onTrack) { m_onTrack = onTrack; m_resetHistoryNextFrame = true; }

private:
    GlHooks() = default;

    // Hooked OpenGL / WGL callbacks
    static BOOL WINAPI Hook_wglSwapBuffers(HDC hdc);
    static void APIENTRY Hook_glViewport(GLint x, GLint y, GLsizei width, GLsizei height);
    static void APIENTRY Hook_glScissor(GLint x, GLint y, GLsizei width, GLsizei height);
    static void APIENTRY Hook_glOrtho(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar);
    static void APIENTRY Hook_glFrustum(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar);
    static void APIENTRY Hook_glLoadMatrixf(const GLfloat* m);
    static void APIENTRY Hook_glMultMatrixf(const GLfloat* m);
    static void APIENTRY Hook_glLoadMatrixd(const GLdouble* m);
    static void APIENTRY Hook_glMultMatrixd(const GLdouble* m);
    static void APIENTRY Hook_glUniformMatrix4fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value);
    static void APIENTRY Hook_glDrawElements(GLenum mode, GLsizei count, GLenum type, const GLvoid* indices);
    static void APIENTRY Hook_glDrawArrays(GLenum mode, GLint first, GLsizei count);
    static void APIENTRY Hook_glBindFramebuffer(GLenum target, GLuint framebuffer);
    static void APIENTRY Hook_glBlitFramebuffer(GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1,
                                                GLint dstX0, GLint dstY0, GLint dstX1, GLint dstY1,
                                                GLbitfield mask, GLenum filter);
    static PROC WINAPI Hook_wglGetProcAddress(LPCSTR procName);

    void OnFirstFrame(HDC hdc);
    void OnSwapBuffers(HDC hdc);
    bool EnsureOffscreenTargets(uint32_t renderW, uint32_t renderH);
    bool EnsureDepthResolveTarget(uint32_t srcW, uint32_t srcH);
    void ReleaseOffscreenTargets();
    void TryScaleGameFbo(GLuint fbo, uint32_t targetW, uint32_t targetH);
    void RestoreAllGameFbos();
    void CaptureDepthFrom3dFbo(GLuint srcFbo, uint32_t srcW, uint32_t srcH);
    void RunMotionVectorAndDepthPass();
    void ResolveSceneToBackbuffer();
    void BeginScaledScenePass();
    void ApplyProjectionJitter(float* projMat16) const;

    bool m_installed = false;
    bool m_glInitialized = false;
    std::wstring m_pluginDir;

    HWND m_hwnd = nullptr;
    DlssBridge m_bridge;
    FrameMetrics m_metrics;

    // Scaled 3D scene offscreen FBO + textures
    GLuint m_sceneFbo = 0;
    GLuint m_sceneColorTex = 0;
    GLuint m_sceneDepthTex = 0;

    // Optional MSAA depth resolve intermediate FBO (displayW x displayH)
    GLuint m_depthResolveFbo = 0;
    GLuint m_depthResolveTex = 0;
    uint32_t m_depthResolveW = 0;
    uint32_t m_depthResolveH = 0;

    // Derived inputs for DLSS (R32F depth + RG16F camera motion vectors)
    GLuint m_auxFbo = 0;
    GLuint m_linearDepthTex = 0;
    GLuint m_motionVecTex = 0;
    GLuint m_mvProgram = 0;
    GLuint m_dummyVao = 0;

    uint32_t m_targetRenderW = 0;
    uint32_t m_targetRenderH = 0;
    uint32_t m_displayW = 0;
    uint32_t m_displayH = 0;

    // Per-frame state tracking
    bool m_upscalingActive = false;
    bool m_inScaledScenePass = false;
    bool m_resolvedThisFrame = false;
    bool m_sawPerspectiveThisFrame = false;
    bool m_jitterAppliedThisFrame = false;
    bool m_internalGlCall = false;
    bool m_resetHistoryNextFrame = true;
    bool m_onTrack = false;
    bool m_traceRequested = false;
    bool m_tracingThisFrame = false;
    bool m_autoTracedTrack = false;
    int  m_traceLinesRemaining = 0;
    GLuint m_gameBoundFbo = 0;
    GLuint m_gameReadFbo = 0;
    GLuint m_active3dFbo = 0;
    uint32_t m_active3dW = 0;
    uint32_t m_active3dH = 0;
    bool m_capturedDepthThisFrame = false;
    bool m_pendingViewCapture = false;
    bool m_capturedWorldCameraThisFrame = false;
    GLuint m_worldCameraFbo = 0;

    struct ResizedAttachmentInfo {
        GLenum objectType = 0;     // GL_TEXTURE or GL_RENDERBUFFER
        GLuint id = 0;
        bool isMultisample = false;
        GLint internalFormat = 0;
        GLint samples = 0;
        GLboolean fixedSampleLocations = GL_TRUE;
        uint32_t origW = 0;
        uint32_t origH = 0;
        uint32_t curW = 0;
        uint32_t curH = 0;
    };
    std::unordered_map<uint64_t, ResizedAttachmentInfo> m_resizedAttachments;
    std::unordered_set<GLuint> m_resizedFbos;
    std::unordered_set<GLuint> m_probedFbosThisSize;
    uint32_t m_lastScaledFboW = 0;
    uint32_t m_lastScaledFboH = 0;

    uint32_t m_frameIndex = 0;
    float m_jitterX = 0.0f;
    float m_jitterY = 0.0f;

    // Camera matrices for depth-based motion vector reconstruction
    float m_currProj[16]{};
    float m_currView[16]{};
    float m_currViewProj[16]{};
    float m_prevViewProj[16]{};
    bool m_hasPrevViewProj = false;
    bool m_hasCurrProj = false;

    // FPS timing
    LARGE_INTEGER m_perfFreq{};
    LARGE_INTEGER m_lastFrameTime{};
    float m_smoothedMs = 16.6f;
};

} // namespace mxb_dlss
