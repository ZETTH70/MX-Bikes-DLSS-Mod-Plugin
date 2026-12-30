#include "gl_hooks.h"
#include "gl_loader.h"
#include "logger.h"
#include "overlay_ui.h"

#include <MinHook.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace mxb_dlss {

namespace {

// Original function trampolines
using PFN_wglSwapBuffers     = BOOL (WINAPI*)(HDC);
using PFN_glViewport         = void (APIENTRY*)(GLint, GLint, GLsizei, GLsizei);
using PFN_glScissor          = void (APIENTRY*)(GLint, GLint, GLsizei, GLsizei);
using PFN_glOrtho            = void (APIENTRY*)(GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble);
using PFN_glFrustum          = void (APIENTRY*)(GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble);
using PFN_glLoadMatrixf      = void (APIENTRY*)(const GLfloat*);
using PFN_glMultMatrixf      = void (APIENTRY*)(const GLfloat*);
using PFN_glLoadMatrixd      = void (APIENTRY*)(const GLdouble*);
using PFN_glMultMatrixd      = void (APIENTRY*)(const GLdouble*);
using PFN_glDrawElements     = void (APIENTRY*)(GLenum, GLsizei, GLenum, const GLvoid*);
using PFN_glDrawArrays       = void (APIENTRY*)(GLenum, GLint, GLsizei);
using PFN_wglGetProcAddress  = PROC (WINAPI*)(LPCSTR);

PFN_wglSwapBuffers        g_origSwapBuffers       = nullptr;
PFN_glViewport            g_origGlViewport        = nullptr;
PFN_glScissor             g_origGlScissor         = nullptr;
PFN_glOrtho               g_origGlOrtho           = nullptr;
PFN_glFrustum             g_origGlFrustum         = nullptr;
PFN_glLoadMatrixf         g_origGlLoadMatrixf     = nullptr;
PFN_glMultMatrixf         g_origGlMultMatrixf     = nullptr;
PFN_glLoadMatrixd         g_origGlLoadMatrixd     = nullptr;
PFN_glMultMatrixd         g_origGlMultMatrixd     = nullptr;
PFN_glDrawElements        g_origGlDrawElements    = nullptr;
PFN_glDrawArrays          g_origGlDrawArrays      = nullptr;
PFN_wglGetProcAddress     g_origWglGetProcAddress  = nullptr;
PFNGLBINDFRAMEBUFFERPROC  g_origGlBindFramebuffer  = nullptr;
PFNGLBLITFRAMEBUFFERPROC  g_origGlBlitFramebuffer  = nullptr;
PFNGLUNIFORMMATRIX4FVPROC g_origGlUniformMatrix4fv = nullptr;

bool GetFormatAndTypeForInternalFormat(GLint internalFmt, GLenum& outFmt, GLenum& outType) {
    switch (internalFmt) {
        case GL_RGBA:
        case GL_RGBA8:
        case GL_SRGB8_ALPHA8:
            outFmt = GL_RGBA; outType = GL_UNSIGNED_BYTE; return true;
        case GL_RGB:
        case GL_RGB8:
        case GL_SRGB8:
            outFmt = GL_RGB; outType = GL_UNSIGNED_BYTE; return true;
        case GL_RGBA16F:
            outFmt = GL_RGBA; outType = GL_HALF_FLOAT; return true;
        case GL_RGBA32F:
            outFmt = GL_RGBA; outType = GL_FLOAT; return true;
        case GL_RGB16F:
            outFmt = GL_RGB; outType = GL_HALF_FLOAT; return true;
        case GL_RGB32F:
            outFmt = GL_RGB; outType = GL_FLOAT; return true;
        case GL_R11F_G11F_B10F:
            outFmt = GL_RGB; outType = GL_FLOAT; return true;
        case GL_RGB10_A2:
            outFmt = GL_RGBA; outType = GL_UNSIGNED_INT; return true;
        case GL_R8:
            outFmt = GL_RED; outType = GL_UNSIGNED_BYTE; return true;
        case GL_RG8:
            outFmt = GL_RG; outType = GL_UNSIGNED_BYTE; return true;
        case GL_R16F:
            outFmt = GL_RED; outType = GL_HALF_FLOAT; return true;
        case GL_R32F:
            outFmt = GL_RED; outType = GL_FLOAT; return true;
        case GL_RG16F:
            outFmt = GL_RG; outType = GL_HALF_FLOAT; return true;
        case GL_RG32F:
            outFmt = GL_RG; outType = GL_FLOAT; return true;
        case GL_DEPTH_COMPONENT:
        case GL_DEPTH_COMPONENT16:
        case GL_DEPTH_COMPONENT24:
        case GL_DEPTH_COMPONENT32:
            outFmt = GL_DEPTH_COMPONENT; outType = GL_UNSIGNED_INT; return true;
        case GL_DEPTH_COMPONENT32F:
            outFmt = GL_DEPTH_COMPONENT; outType = GL_FLOAT; return true;
        case GL_DEPTH_STENCIL:
        case GL_DEPTH24_STENCIL8:
            outFmt = GL_DEPTH_STENCIL; outType = GL_UNSIGNED_INT_24_8; return true;
        case GL_DEPTH32F_STENCIL8:
            outFmt = GL_DEPTH_STENCIL; outType = GL_FLOAT_32_UNSIGNED_INT_24_8_REV; return true;
        default:
            return false;
    }
}

uint64_t MakeAttachmentKey(GLenum objectType, GLuint id) {
    return (static_cast<uint64_t>(objectType) << 32) | static_cast<uint64_t>(id);
}

// GLSL fullscreen pass that exports:
//   location 0: R32F hardware depth copy (for D3D11 interop)
//   location 1: RG16F camera motion vectors reconstructed from depth + prevViewProj * invCurrViewProj
const char* kMvVertSrc = R"GLSL(
#version 330 core
out vec2 vUv;
void main() {
    vec2 pos = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    vUv = pos;
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

const char* kMvFragSrc = R"GLSL(
#version 330 core
in vec2 vUv;
layout(location = 0) out float outDepth;
layout(location = 1) out vec2 outMotionVec;

uniform sampler2D uDepthTex;
uniform mat4 uInvCurrViewProj;
uniform mat4 uPrevViewProj;
uniform int uHasValidCamera;
uniform vec2 uMvSignScale;
uniform float uCockpitDepthCutoff;

void main() {
    float d = texture(uDepthTex, vUv).r;
    outDepth = d;

    if (uHasValidCamera == 0 || d >= 0.99999) {
        outMotionVec = vec2(0.0);
        return;
    }

    // Suppress static-world camera MV on close first-person bike/handlebars/hands (they move WITH the camera)
    float cockpitWeight = smoothstep(uCockpitDepthCutoff - 0.015, uCockpitDepthCutoff + 0.008, d);
    if (cockpitWeight <= 0.001) {
        outMotionVec = vec2(0.0);
        return;
    }

    vec4 clipCurr = vec4(vUv * 2.0 - 1.0, d * 2.0 - 1.0, 1.0);
    vec4 worldPos = uInvCurrViewProj * clipCurr;
    if (abs(worldPos.w) < 1e-6) {
        outMotionVec = vec2(0.0);
        return;
    }
    worldPos /= worldPos.w;

    vec4 clipPrev = uPrevViewProj * worldPos;
    if (abs(clipPrev.w) < 1e-6) {
        outMotionVec = vec2(0.0);
        return;
    }
    vec2 uvPrev = (clipPrev.xy / clipPrev.w) * 0.5 + 0.5;

    // DLSS expects motion vector in UV space (previous - current), with Y flipped for D3D11
    vec2 mv = uvPrev - vUv;
    mv.y = -mv.y;
    mv *= uMvSignScale * cockpitWeight;
    outMotionVec = clamp(mv, vec2(-0.5), vec2(0.5));
}
)GLSL";

void Mat4Identity(float m[16]) {
    std::memset(m, 0, sizeof(float) * 16);
    m[0] = m[5] = m[10] = m[15] = 1.0f;
}

// Column-major 4x4 matrix multiplication: out = a * b
void Mat4Mul(const float a[16], const float b[16], float out[16]) {
    float r[16]{};
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            r[c * 4 + row] =
                a[0 * 4 + row] * b[c * 4 + 0] +
                a[1 * 4 + row] * b[c * 4 + 1] +
                a[2 * 4 + row] * b[c * 4 + 2] +
                a[3 * 4 + row] * b[c * 4 + 3];
        }
    }
    std::memcpy(out, r, sizeof(r));
}

bool Mat4Invert(const float m[16], float invOut[16]) {
    float inv[16];
    inv[0]  =  m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
    inv[4]  = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
    inv[8]  =  m[4]*m[9]*m[15]  - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
    inv[12] = -m[4]*m[9]*m[14]  + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];

    inv[1]  = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
    inv[5]  =  m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
    inv[9]  = -m[0]*m[9]*m[15]  + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
    inv[13] =  m[0]*m[9]*m[14]  - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];

    inv[2]  =  m[1]*m[6]*m[15]  - m[1]*m[7]*m[14]  - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7]  - m[13]*m[3]*m[6];
    inv[6]  = -m[0]*m[6]*m[15]  + m[0]*m[7]*m[14]  + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7]  + m[12]*m[3]*m[6];
    inv[10] =  m[0]*m[5]*m[15]  - m[0]*m[7]*m[13]  - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7]  - m[12]*m[3]*m[5];
    inv[14] = -m[0]*m[5]*m[14]  + m[0]*m[6]*m[13]  + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6]  + m[12]*m[2]*m[5];

    inv[3]  = -m[1]*m[6]*m[11]  + m[1]*m[7]*m[10]  + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7]   + m[9]*m[3]*m[6];
    inv[7]  =  m[0]*m[6]*m[11]  - m[0]*m[7]*m[10]  - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7]   - m[8]*m[3]*m[6];
    inv[11] = -m[0]*m[5]*m[11]  + m[0]*m[7]*m[9]   + m[4]*m[1]*m[11] - m[4]*m[3]*m[9]  - m[8]*m[1]*m[7]   + m[8]*m[3]*m[5];
    inv[15] =  m[0]*m[5]*m[10]  - m[0]*m[6]*m[9]   - m[4]*m[1]*m[10] + m[4]*m[2]*m[9]  + m[8]*m[1]*m[6]   - m[8]*m[2]*m[5];

    float det = m[0]*inv[0] + m[1]*inv[4] + m[2]*inv[8] + m[3]*inv[12];
    if (std::fabs(det) < 1e-8f) {
        return false;
    }
    const float invDet = 1.0f / det;
    for (int i = 0; i < 16; ++i) {
        invOut[i] = inv[i] * invDet;
    }
    return true;
}

bool IsPerspectiveMatrix(const float m[16]) {
    // Standard OpenGL perspective projection has m[11] == -1, m[15] == 0, non-zero diagonal X/Y, and zero off-diagonal col0/col1
    return (std::fabs(m[11] + 1.0f) < 0.05f) &&
           (std::fabs(m[15]) < 0.05f) &&
           (std::fabs(m[0]) > 0.1f) &&
           (std::fabs(m[5]) > 0.1f) &&
           (std::fabs(m[1]) < 0.01f) &&
           (std::fabs(m[4]) < 0.01f);
}

} // namespace

GlHooks& GlHooks::Get() {
    static GlHooks instance;
    return instance;
}

bool GlHooks::Install(const std::wstring& pluginDir) {
    if (m_installed) {
        return true;
    }

    m_pluginDir = pluginDir;
    QueryPerformanceFrequency(&m_perfFreq);
    QueryPerformanceCounter(&m_lastFrameTime);
    Mat4Identity(m_currProj);
    Mat4Identity(m_currView);
    Mat4Identity(m_currViewProj);
    Mat4Identity(m_prevViewProj);

    if (MH_Initialize() != MH_OK) {
        Logger::Error("MH_Initialize failed.");
        return false;
    }

    HMODULE hGl = GetModuleHandleW(L"opengl32.dll");
    if (!hGl) {
        hGl = LoadLibraryW(L"opengl32.dll");
    }
    if (!hGl) {
        Logger::Error("Could not locate opengl32.dll.");
        return false;
    }

    auto hookProc = [&](const char* name, LPVOID detour, LPVOID* orig) -> bool {
        FARPROC addr = GetProcAddress(hGl, name);
        if (!addr) {
            Logger::Warn("OpenGL export %s not found.", name);
            return false;
        }
        MH_STATUS st = MH_CreateHook(reinterpret_cast<LPVOID>(addr), detour, orig);
        if (st != MH_OK) {
            Logger::Error("MH_CreateHook(%s) failed: %d", name, static_cast<int>(st));
            return false;
        }
        return true;
    };

    bool ok = true;
    ok &= hookProc("wglSwapBuffers",    reinterpret_cast<LPVOID>(&Hook_wglSwapBuffers),    reinterpret_cast<LPVOID*>(&g_origSwapBuffers));
    ok &= hookProc("glViewport",        reinterpret_cast<LPVOID>(&Hook_glViewport),        reinterpret_cast<LPVOID*>(&g_origGlViewport));
    ok &= hookProc("glScissor",         reinterpret_cast<LPVOID>(&Hook_glScissor),         reinterpret_cast<LPVOID*>(&g_origGlScissor));
    ok &= hookProc("glOrtho",           reinterpret_cast<LPVOID>(&Hook_glOrtho),           reinterpret_cast<LPVOID*>(&g_origGlOrtho));
    ok &= hookProc("glFrustum",         reinterpret_cast<LPVOID>(&Hook_glFrustum),         reinterpret_cast<LPVOID*>(&g_origGlFrustum));
    ok &= hookProc("glLoadMatrixf",     reinterpret_cast<LPVOID>(&Hook_glLoadMatrixf),     reinterpret_cast<LPVOID*>(&g_origGlLoadMatrixf));
    hookProc("glMultMatrixf",           reinterpret_cast<LPVOID>(&Hook_glMultMatrixf),     reinterpret_cast<LPVOID*>(&g_origGlMultMatrixf));
    hookProc("glLoadMatrixd",           reinterpret_cast<LPVOID>(&Hook_glLoadMatrixd),     reinterpret_cast<LPVOID*>(&g_origGlLoadMatrixd));
    hookProc("glMultMatrixd",           reinterpret_cast<LPVOID>(&Hook_glMultMatrixd),     reinterpret_cast<LPVOID*>(&g_origGlMultMatrixd));
    hookProc("glDrawElements",          reinterpret_cast<LPVOID>(&Hook_glDrawElements),    reinterpret_cast<LPVOID*>(&g_origGlDrawElements));
    hookProc("glDrawArrays",            reinterpret_cast<LPVOID>(&Hook_glDrawArrays),      reinterpret_cast<LPVOID*>(&g_origGlDrawArrays));
    hookProc("wglGetProcAddress",       reinterpret_cast<LPVOID>(&Hook_wglGetProcAddress), reinterpret_cast<LPVOID*>(&g_origWglGetProcAddress));

    if (!ok || MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        Logger::Error("Failed to enable OpenGL hooks.");
        MH_Uninitialize();
        return false;
    }

    m_installed = true;
    Logger::Info("OpenGL hooks installed successfully.");
    return true;
}

void GlHooks::Uninstall() {
    if (!m_installed) {
        return;
    }

    MH_DisableHook(MH_ALL_HOOKS);
    MH_Uninitialize();

    OverlayUI::Get().Shutdown();
    m_bridge.Shutdown();
    ReleaseOffscreenTargets();

    m_installed = false;
    m_glInitialized = false;
    Logger::Info("OpenGL hooks uninstalled.");
}

void GlHooks::OnFirstFrame(HDC hdc) {
    m_hwnd = WindowFromDC(hdc);
    if (!m_hwnd) {
        return;
    }

    if (!LoadGlFunctions()) {
        Logger::Error("Failed to load modern OpenGL functions.");
        return;
    }

    // Hook glBindFramebuffer if available so game FBOs (shadow maps, reflections) stay isolated
    if (Gl().BindFramebuffer) {
        if (MH_CreateHook(
                reinterpret_cast<LPVOID>(Gl().BindFramebuffer),
                reinterpret_cast<LPVOID>(&Hook_glBindFramebuffer),
                reinterpret_cast<LPVOID*>(&g_origGlBindFramebuffer)) == MH_OK) {
            MH_EnableHook(reinterpret_cast<LPVOID>(Gl().BindFramebuffer));
        }
    }
    if (Gl().BlitFramebuffer) {
        if (MH_CreateHook(
                reinterpret_cast<LPVOID>(Gl().BlitFramebuffer),
                reinterpret_cast<LPVOID>(&Hook_glBlitFramebuffer),
                reinterpret_cast<LPVOID*>(&g_origGlBlitFramebuffer)) == MH_OK) {
            MH_EnableHook(reinterpret_cast<LPVOID>(Gl().BlitFramebuffer));
        }
    }
    if (Gl().UniformMatrix4fv) {
        if (MH_CreateHook(
                reinterpret_cast<LPVOID>(Gl().UniformMatrix4fv),
                reinterpret_cast<LPVOID>(&Hook_glUniformMatrix4fv),
                reinterpret_cast<LPVOID*>(&g_origGlUniformMatrix4fv)) == MH_OK) {
            MH_EnableHook(reinterpret_cast<LPVOID>(Gl().UniformMatrix4fv));
        }
    }

    m_mvProgram = CompileGlProgram(kMvVertSrc, kMvFragSrc, "CameraMotionVectors");
    Gl().GenVertexArrays(1, &m_dummyVao);

    m_bridge.Init(m_pluginDir);
    OverlayUI::Get().Init(m_hwnd);

    const char* glVendor   = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
    const char* glRenderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const char* glVersion  = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    Logger::Info("GL Context: vendor=%s | renderer=%s | version=%s",
                 glVendor ? glVendor : "?", glRenderer ? glRenderer : "?", glVersion ? glVersion : "?");

    m_glInitialized = true;
    Logger::Info("GlHooks runtime initialized on HWND=0x%p", static_cast<void*>(m_hwnd));
}

void GlHooks::ReleaseOffscreenTargets() {
    RestoreAllGameFbos();
    if (m_sceneFbo)        { Gl().DeleteFramebuffers(1, &m_sceneFbo); m_sceneFbo = 0; }
    if (m_depthResolveFbo) { Gl().DeleteFramebuffers(1, &m_depthResolveFbo); m_depthResolveFbo = 0; }
    if (m_auxFbo)          { Gl().DeleteFramebuffers(1, &m_auxFbo); m_auxFbo = 0; }
    if (m_sceneColorTex)   { glDeleteTextures(1, &m_sceneColorTex); m_sceneColorTex = 0; }
    if (m_sceneDepthTex)   { glDeleteTextures(1, &m_sceneDepthTex); m_sceneDepthTex = 0; }
    if (m_depthResolveTex) { glDeleteTextures(1, &m_depthResolveTex); m_depthResolveTex = 0; }
    if (m_linearDepthTex)  { glDeleteTextures(1, &m_linearDepthTex); m_linearDepthTex = 0; }
    if (m_motionVecTex)    { glDeleteTextures(1, &m_motionVecTex); m_motionVecTex = 0; }
    if (m_mvProgram)       { Gl().DeleteProgram(m_mvProgram); m_mvProgram = 0; }
    if (m_dummyVao)        { Gl().DeleteVertexArrays(1, &m_dummyVao); m_dummyVao = 0; }
    m_targetRenderW = 0;
    m_targetRenderH = 0;
    m_depthResolveW = 0;
    m_depthResolveH = 0;
}

bool GlHooks::EnsureDepthResolveTarget(uint32_t srcW, uint32_t srcH) {
    if (m_depthResolveFbo && m_depthResolveW == srcW && m_depthResolveH == srcH) {
        return true;
    }
    if (m_depthResolveFbo) { Gl().DeleteFramebuffers(1, &m_depthResolveFbo); m_depthResolveFbo = 0; }
    if (m_depthResolveTex) { glDeleteTextures(1, &m_depthResolveTex); m_depthResolveTex = 0; }

    glGenTextures(1, &m_depthResolveTex);
    glBindTexture(GL_TEXTURE_2D, m_depthResolveTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8,
                 static_cast<GLsizei>(srcW), static_cast<GLsizei>(srcH),
                 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    Gl().GenFramebuffers(1, &m_depthResolveFbo);
    g_origGlBindFramebuffer(GL_FRAMEBUFFER, m_depthResolveFbo);
    Gl().FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, m_depthResolveTex, 0);
    const GLenum status = Gl().CheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        Logger::Warn("Depth resolve FBO incomplete: 0x%X", status);
        return false;
    }
    m_depthResolveW = srcW;
    m_depthResolveH = srcH;
    return true;
}

void GlHooks::RestoreAllGameFbos() {
    if (m_resizedAttachments.empty()) {
        m_resizedFbos.clear();
        m_probedFbosThisSize.clear();
        m_lastScaledFboW = 0;
        m_lastScaledFboH = 0;
        return;
    }

    m_internalGlCall = true;
    GLint prevTex2D = 0, prevTexMs = 0, prevRbo = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex2D);
    glGetIntegerv(GL_TEXTURE_BINDING_2D_MULTISAMPLE, &prevTexMs);
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &prevRbo);

    for (auto& [key, info] : m_resizedAttachments) {
        if (info.curW == info.origW && info.curH == info.origH) continue;
        while (glGetError() != GL_NO_ERROR) {}
        if (info.objectType == GL_TEXTURE) {
            if (info.isMultisample && Gl().TexImage2DMultisample) {
                glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, info.id);
                Gl().TexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, info.samples,
                                           static_cast<GLenum>(info.internalFormat),
                                           static_cast<GLsizei>(info.origW), static_cast<GLsizei>(info.origH),
                                           info.fixedSampleLocations);
            } else {
                GLenum fmt = GL_RGBA, type = GL_UNSIGNED_BYTE;
                if (GetFormatAndTypeForInternalFormat(info.internalFormat, fmt, type)) {
                    glBindTexture(GL_TEXTURE_2D, info.id);
                    glTexImage2D(GL_TEXTURE_2D, 0, info.internalFormat,
                                 static_cast<GLsizei>(info.origW), static_cast<GLsizei>(info.origH),
                                 0, fmt, type, nullptr);
                }
            }
        } else if (info.objectType == GL_RENDERBUFFER && Gl().BindRenderbuffer) {
            Gl().BindRenderbuffer(GL_RENDERBUFFER, info.id);
            if (info.samples > 0 && Gl().RenderbufferStorageMultisample) {
                Gl().RenderbufferStorageMultisample(GL_RENDERBUFFER, info.samples,
                                                    static_cast<GLenum>(info.internalFormat),
                                                    static_cast<GLsizei>(info.origW), static_cast<GLsizei>(info.origH));
            } else if (Gl().RenderbufferStorage) {
                Gl().RenderbufferStorage(GL_RENDERBUFFER, static_cast<GLenum>(info.internalFormat),
                                         static_cast<GLsizei>(info.origW), static_cast<GLsizei>(info.origH));
            }
        }
        info.curW = info.origW;
        info.curH = info.origH;
    }

    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex2D));
    glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, static_cast<GLuint>(prevTexMs));
    if (Gl().BindRenderbuffer) Gl().BindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(prevRbo));

    Logger::Info("Restored %zu internal game FBOs (%zu attachments) back to native resolution.",
                 m_resizedFbos.size(), m_resizedAttachments.size());
    m_resizedAttachments.clear();
    m_resizedFbos.clear();
    m_probedFbosThisSize.clear();
    m_lastScaledFboW = 0;
    m_lastScaledFboH = 0;
    m_internalGlCall = false;
}

void GlHooks::TryScaleGameFbo(GLuint fbo, uint32_t targetW, uint32_t targetH) {
    if (fbo == 0 || fbo == m_sceneFbo || fbo == m_auxFbo || fbo == m_depthResolveFbo) {
        return;
    }
    if (!Gl().GetFramebufferAttachmentParameteriv || targetW == 0 || targetH == 0 ||
        (targetW == m_displayW && targetH == m_displayH)) {
        return;
    }
    if (m_probedFbosThisSize.count(fbo) > 0) {
        return;
    }
    m_probedFbosThisSize.insert(fbo);

    m_internalGlCall = true;
    GLint prevDrawFbo = 0, prevTex2D = 0, prevTexMs = 0, prevRbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDrawFbo);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex2D);
    glGetIntegerv(GL_TEXTURE_BINDING_2D_MULTISAMPLE, &prevTexMs);
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &prevRbo);

    g_origGlBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);

    const GLenum attachPoints[] = {
        GL_COLOR_ATTACHMENT0,
        GL_COLOR_ATTACHMENT1,
        GL_DEPTH_ATTACHMENT,
        GL_DEPTH_STENCIL_ATTACHMENT,
        GL_STENCIL_ATTACHMENT
    };

    bool anyResizedOnThisFbo = false;
    bool alreadyTrackedFullscreenFbo = (m_resizedFbos.count(fbo) > 0);

    for (GLenum att : attachPoints) {
        while (glGetError() != GL_NO_ERROR) {}
        GLint objType = GL_NONE;
        GLint objName = 0;
        Gl().GetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, att, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &objType);
        if (glGetError() != GL_NO_ERROR || objType == GL_NONE) continue;
        Gl().GetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, att, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &objName);
        if (objName <= 0) continue;

        const uint64_t key = MakeAttachmentKey(static_cast<GLenum>(objType), static_cast<GLuint>(objName));
        auto existingIt = m_resizedAttachments.find(key);

        if (objType == GL_TEXTURE) {
            bool isMs = false;
            GLint w = 0, h = 0, internalFmt = 0, samples = 0, immutable = 0;
            GLint fixedLoc = GL_TRUE;

            if (existingIt != m_resizedAttachments.end()) {
                isMs = existingIt->second.isMultisample;
                internalFmt = existingIt->second.internalFormat;
                samples = existingIt->second.samples;
                fixedLoc = existingIt->second.fixedSampleLocations;
                w = static_cast<GLint>(existingIt->second.curW);
                h = static_cast<GLint>(existingIt->second.curH);
            } else {
                while (glGetError() != GL_NO_ERROR) {}
                glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(objName));
                if (glGetError() == GL_NO_ERROR) {
                    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
                    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
                    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &internalFmt);
                    glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_IMMUTABLE_FORMAT, &immutable);
                } else {
                    while (glGetError() != GL_NO_ERROR) {}
                    glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, static_cast<GLuint>(objName));
                    if (glGetError() == GL_NO_ERROR) {
                        isMs = true;
                        glGetTexLevelParameteriv(GL_TEXTURE_2D_MULTISAMPLE, 0, GL_TEXTURE_WIDTH, &w);
                        glGetTexLevelParameteriv(GL_TEXTURE_2D_MULTISAMPLE, 0, GL_TEXTURE_HEIGHT, &h);
                        glGetTexLevelParameteriv(GL_TEXTURE_2D_MULTISAMPLE, 0, GL_TEXTURE_INTERNAL_FORMAT, &internalFmt);
                        glGetTexLevelParameteriv(GL_TEXTURE_2D_MULTISAMPLE, 0, GL_TEXTURE_SAMPLES, &samples);
                        glGetTexLevelParameteriv(GL_TEXTURE_2D_MULTISAMPLE, 0, GL_TEXTURE_FIXED_SAMPLE_LOCATIONS, &fixedLoc);
                        glGetTexParameteriv(GL_TEXTURE_2D_MULTISAMPLE, GL_TEXTURE_IMMUTABLE_FORMAT, &immutable);
                    }
                }
            }

            const bool matchesFullscreen = (w == static_cast<GLint>(m_displayW) && h == static_cast<GLint>(m_displayH));
            if ((matchesFullscreen || existingIt != m_resizedAttachments.end()) && !immutable) {
                if (w != static_cast<GLint>(targetW) || h != static_cast<GLint>(targetH)) {
                    while (glGetError() != GL_NO_ERROR) {}
                    bool resizedOk = false;
                    if (isMs && Gl().TexImage2DMultisample) {
                        glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, static_cast<GLuint>(objName));
                        Gl().TexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, samples,
                                                   static_cast<GLenum>(internalFmt),
                                                   static_cast<GLsizei>(targetW), static_cast<GLsizei>(targetH),
                                                   static_cast<GLboolean>(fixedLoc));
                        resizedOk = (glGetError() == GL_NO_ERROR);
                    } else if (!isMs) {
                        GLenum fmt = GL_RGBA, type = GL_UNSIGNED_BYTE;
                        if (GetFormatAndTypeForInternalFormat(internalFmt, fmt, type)) {
                            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(objName));
                            glTexImage2D(GL_TEXTURE_2D, 0, internalFmt,
                                         static_cast<GLsizei>(targetW), static_cast<GLsizei>(targetH),
                                         0, fmt, type, nullptr);
                            resizedOk = (glGetError() == GL_NO_ERROR);
                        }
                    }

                    if (resizedOk) {
                        if (existingIt == m_resizedAttachments.end()) {
                            ResizedAttachmentInfo info{};
                            info.objectType = GL_TEXTURE;
                            info.id = static_cast<GLuint>(objName);
                            info.isMultisample = isMs;
                            info.internalFormat = internalFmt;
                            info.samples = samples;
                            info.fixedSampleLocations = static_cast<GLboolean>(fixedLoc);
                            info.origW = static_cast<uint32_t>(w);
                            info.origH = static_cast<uint32_t>(h);
                            info.curW = targetW;
                            info.curH = targetH;
                            m_resizedAttachments[key] = info;
                        } else {
                            existingIt->second.curW = targetW;
                            existingIt->second.curH = targetH;
                        }
                        anyResizedOnThisFbo = true;
                    }
                } else {
                    anyResizedOnThisFbo = true;
                }
            }
        } else if (objType == GL_RENDERBUFFER && Gl().BindRenderbuffer && Gl().GetRenderbufferParameteriv) {
            Gl().BindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(objName));
            GLint w = 0, h = 0, internalFmt = 0, samples = 0;
            Gl().GetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &w);
            Gl().GetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, &h);
            Gl().GetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_INTERNAL_FORMAT, &internalFmt);
            Gl().GetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_SAMPLES, &samples);

            const bool matchesFullscreen = (w == static_cast<GLint>(m_displayW) && h == static_cast<GLint>(m_displayH));
            if (matchesFullscreen || existingIt != m_resizedAttachments.end()) {
                if (w != static_cast<GLint>(targetW) || h != static_cast<GLint>(targetH)) {
                    while (glGetError() != GL_NO_ERROR) {}
                    if (samples > 0 && Gl().RenderbufferStorageMultisample) {
                        Gl().RenderbufferStorageMultisample(GL_RENDERBUFFER, samples,
                                                            static_cast<GLenum>(internalFmt),
                                                            static_cast<GLsizei>(targetW), static_cast<GLsizei>(targetH));
                    } else if (Gl().RenderbufferStorage) {
                        Gl().RenderbufferStorage(GL_RENDERBUFFER, static_cast<GLenum>(internalFmt),
                                                 static_cast<GLsizei>(targetW), static_cast<GLsizei>(targetH));
                    }
                    if (glGetError() == GL_NO_ERROR) {
                        if (existingIt == m_resizedAttachments.end()) {
                            ResizedAttachmentInfo info{};
                            info.objectType = GL_RENDERBUFFER;
                            info.id = static_cast<GLuint>(objName);
                            info.internalFormat = internalFmt;
                            info.samples = samples;
                            info.origW = static_cast<uint32_t>(w);
                            info.origH = static_cast<uint32_t>(h);
                            info.curW = targetW;
                            info.curH = targetH;
                            m_resizedAttachments[key] = info;
                        } else {
                            existingIt->second.curW = targetW;
                            existingIt->second.curH = targetH;
                        }
                        anyResizedOnThisFbo = true;
                    }
                } else {
                    anyResizedOnThisFbo = true;
                }
            }
        }
    }

    if (anyResizedOnThisFbo || alreadyTrackedFullscreenFbo) {
        if (m_resizedFbos.insert(fbo).second) {
            Logger::Info("Scaled internal fullscreen FBO=%u to %ux%u", fbo, targetW, targetH);
        }
    }

    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex2D));
    glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, static_cast<GLuint>(prevTexMs));
    if (Gl().BindRenderbuffer) Gl().BindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(prevRbo));
    g_origGlBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDrawFbo));
    m_internalGlCall = false;
}

void GlHooks::CaptureDepthFrom3dFbo(GLuint srcFbo, uint32_t srcW, uint32_t srcH) {
    if (!m_sceneFbo || srcFbo == 0 || srcFbo == m_sceneFbo || srcW == 0 || srcH == 0) {
        return;
    }

    m_internalGlCall = true;
    GLint prevReadFbo = 0, prevDrawFbo = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevReadFbo);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDrawFbo);
    const GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST);
    if (prevScissor) glDisable(GL_SCISSOR_TEST);

    // Check if source 3D FBO is multisampled (MSAA)
    g_origGlBindFramebuffer(GL_READ_FRAMEBUFFER, srcFbo);
    GLint samples = 0;
    glGetIntegerv(GL_SAMPLES, &samples);

    // Clear any prior GL errors before probing blit
    while (glGetError() != GL_NO_ERROR) {}

    bool blitted = false;
    if (samples > 1 && (srcW != m_targetRenderW || srcH != m_targetRenderH)) {
        // MSAA depth blit must resolve 1:1 first, then downsample to renderW x renderH
        if (EnsureDepthResolveTarget(srcW, srcH)) {
            g_origGlBindFramebuffer(GL_READ_FRAMEBUFFER, srcFbo);
            g_origGlBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_depthResolveFbo);
            Gl().BlitFramebuffer(0, 0, static_cast<GLint>(srcW), static_cast<GLint>(srcH),
                                 0, 0, static_cast<GLint>(srcW), static_cast<GLint>(srcH),
                                 GL_DEPTH_BUFFER_BIT, GL_NEAREST);
            if (glGetError() == GL_NO_ERROR) {
                g_origGlBindFramebuffer(GL_READ_FRAMEBUFFER, m_depthResolveFbo);
                g_origGlBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_sceneFbo);
                Gl().BlitFramebuffer(0, 0, static_cast<GLint>(srcW), static_cast<GLint>(srcH),
                                     0, 0, static_cast<GLint>(m_targetRenderW), static_cast<GLint>(m_targetRenderH),
                                     GL_DEPTH_BUFFER_BIT, GL_NEAREST);
                blitted = (glGetError() == GL_NO_ERROR);
            }
        }
    } else {
        g_origGlBindFramebuffer(GL_READ_FRAMEBUFFER, srcFbo);
        g_origGlBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_sceneFbo);
        Gl().BlitFramebuffer(0, 0, static_cast<GLint>(srcW), static_cast<GLint>(srcH),
                             0, 0, static_cast<GLint>(m_targetRenderW), static_cast<GLint>(m_targetRenderH),
                             GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        blitted = (glGetError() == GL_NO_ERROR);
    }

    if (blitted) {
        m_capturedDepthThisFrame = true;
    }

    if (m_tracingThisFrame && m_traceLinesRemaining > 0) {
        --m_traceLinesRemaining;
        Logger::Info("[TRACE] CaptureDepthFrom3dFbo(fbo=%u, %ux%u, samples=%d) -> %s",
                     srcFbo, srcW, srcH, samples, blitted ? "OK" : "FAILED");
    }

    g_origGlBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(prevReadFbo));
    g_origGlBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDrawFbo));
    if (prevScissor) glEnable(GL_SCISSOR_TEST);
    m_internalGlCall = false;
}

bool GlHooks::EnsureOffscreenTargets(uint32_t renderW, uint32_t renderH) {
    if (m_sceneFbo && m_targetRenderW == renderW && m_targetRenderH == renderH) {
        return true;
    }

    if (m_sceneFbo)       { Gl().DeleteFramebuffers(1, &m_sceneFbo); m_sceneFbo = 0; }
    if (m_auxFbo)         { Gl().DeleteFramebuffers(1, &m_auxFbo); m_auxFbo = 0; }
    if (m_sceneColorTex)  { glDeleteTextures(1, &m_sceneColorTex); m_sceneColorTex = 0; }
    if (m_sceneDepthTex)  { glDeleteTextures(1, &m_sceneDepthTex); m_sceneDepthTex = 0; }
    if (m_linearDepthTex) { glDeleteTextures(1, &m_linearDepthTex); m_linearDepthTex = 0; }
    if (m_motionVecTex)   { glDeleteTextures(1, &m_motionVecTex); m_motionVecTex = 0; }

    auto createTex2D = [](GLuint& tex, GLint internalFmt, GLenum fmt, GLenum type, uint32_t w, uint32_t h, GLint filter) {
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, internalFmt, static_cast<GLsizei>(w), static_cast<GLsizei>(h), 0, fmt, type, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };

    createTex2D(m_sceneColorTex,  GL_RGBA8,            GL_RGBA,          GL_UNSIGNED_BYTE,   renderW, renderH, GL_LINEAR);
    createTex2D(m_sceneDepthTex,  GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, renderW, renderH, GL_NEAREST);
    createTex2D(m_linearDepthTex, GL_R32F,             GL_RED,           GL_FLOAT,           renderW, renderH, GL_NEAREST);
    createTex2D(m_motionVecTex,   GL_RG16F,            GL_RG,            GL_HALF_FLOAT,      renderW, renderH, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);

    Gl().GenFramebuffers(1, &m_sceneFbo);
    Gl().BindFramebuffer(GL_FRAMEBUFFER, m_sceneFbo);
    Gl().FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_sceneColorTex, 0);
    Gl().FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, m_sceneDepthTex, 0);
    const GLenum sceneStatus = Gl().CheckFramebufferStatus(GL_FRAMEBUFFER);

    Gl().GenFramebuffers(1, &m_auxFbo);
    Gl().BindFramebuffer(GL_FRAMEBUFFER, m_auxFbo);
    Gl().FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_linearDepthTex, 0);
    Gl().FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, m_motionVecTex, 0);
    const GLenum drawBufs[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
    Gl().DrawBuffers(2, drawBufs);
    const GLenum auxStatus = Gl().CheckFramebufferStatus(GL_FRAMEBUFFER);

    Gl().BindFramebuffer(GL_FRAMEBUFFER, 0);

    if (sceneStatus != GL_FRAMEBUFFER_COMPLETE || auxStatus != GL_FRAMEBUFFER_COMPLETE) {
        Logger::Error("Offscreen FBO incomplete (scene=0x%X, aux=0x%X)", sceneStatus, auxStatus);
        return false;
    }

    m_targetRenderW = renderW;
    m_targetRenderH = renderH;
    m_resetHistoryNextFrame = true;
    Logger::Info("Offscreen scaled FBO created: %ux%u", renderW, renderH);
    return true;
}

void GlHooks::RunMotionVectorAndDepthPass() {
    if (!m_mvProgram || !m_auxFbo) {
        return;
    }

    const PluginConfig& cfg = ConfigManager::Get().Config();
    float invCurrViewProj[16]{};
    const bool validCamera = cfg.enableCameraMotionVectors &&
                             m_hasCurrProj &&
                             m_hasPrevViewProj &&
                             Mat4Invert(m_currViewProj, invCurrViewProj);

    GLint prevProg = 0, prevVao = 0, prevActive = 0, prevTex = 0;
    GLint prevVp[4]{};
    GLboolean prevDepth = glIsEnabled(GL_DEPTH_TEST);
    GLboolean prevBlend = glIsEnabled(GL_BLEND);
    GLboolean prevCull  = glIsEnabled(GL_CULL_FACE);
    GLboolean prevScis  = glIsEnabled(GL_SCISSOR_TEST);

    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActive);
    glGetIntegerv(GL_VIEWPORT, prevVp);

    Gl().BindFramebuffer(GL_FRAMEBUFFER, m_auxFbo);
    g_origGlViewport(0, 0, static_cast<GLsizei>(m_targetRenderW), static_cast<GLsizei>(m_targetRenderH));
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);

    Gl().UseProgram(m_mvProgram);
    Gl().ActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    glBindTexture(GL_TEXTURE_2D, m_sceneDepthTex);

    Gl().Uniform1i(Gl().GetUniformLocation(m_mvProgram, "uDepthTex"), 0);
    Gl().Uniform1i(Gl().GetUniformLocation(m_mvProgram, "uHasValidCamera"), (validCamera && cfg.mvScale > 0.001f) ? 1 : 0);
    const float sx = cfg.mvScale * (cfg.invertMvX ? -1.0f : 1.0f);
    const float sy = cfg.mvScale * (cfg.invertMvY ? -1.0f : 1.0f);
    Gl().Uniform2f(Gl().GetUniformLocation(m_mvProgram, "uMvSignScale"), sx, sy);
    Gl().Uniform1f(Gl().GetUniformLocation(m_mvProgram, "uCockpitDepthCutoff"), cfg.cockpitDepthCutoff);
    if (validCamera) {
        Gl().UniformMatrix4fv(Gl().GetUniformLocation(m_mvProgram, "uInvCurrViewProj"), 1, GL_FALSE, invCurrViewProj);
        Gl().UniformMatrix4fv(Gl().GetUniformLocation(m_mvProgram, "uPrevViewProj"), 1, GL_FALSE, m_prevViewProj);
    }

    Gl().BindVertexArray(m_dummyVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    Gl().BindVertexArray(static_cast<GLuint>(prevVao));
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex));
    Gl().ActiveTexture(static_cast<GLenum>(prevActive));
    Gl().UseProgram(static_cast<GLuint>(prevProg));
    g_origGlViewport(prevVp[0], prevVp[1], prevVp[2], prevVp[3]);

    if (prevDepth) glEnable(GL_DEPTH_TEST);
    if (prevBlend) glEnable(GL_BLEND);
    if (prevCull)  glEnable(GL_CULL_FACE);
    if (prevScis)  glEnable(GL_SCISSOR_TEST);
}

void GlHooks::ResolveSceneToBackbuffer() {
    if (m_resolvedThisFrame || !m_upscalingActive || !m_sceneFbo) {
        return;
    }

    m_internalGlCall = true;
    m_inScaledScenePass = false;
    m_resolvedThisFrame = true;

    const PluginConfig& cfg = ConfigManager::Get().Config();
    RunMotionVectorAndDepthPass();

    UpscaleFrameInputs inputs{};
    inputs.glColorTexture = m_sceneColorTex;
    inputs.glLinearDepthTexture = m_linearDepthTex;
    inputs.glMotionVecTexture = m_motionVecTex;
    inputs.renderWidth = m_targetRenderW;
    inputs.renderHeight = m_targetRenderH;
    inputs.displayWidth = m_displayW;
    inputs.displayHeight = m_displayH;
    // CRITICAL: Only report jitter to DLSS if jitter was actually injected into the 3D projection this frame!
    inputs.jitterX = (cfg.enableJitter && m_jitterAppliedThisFrame) ? m_jitterX : 0.0f;
    inputs.jitterY = (cfg.enableJitter && m_jitterAppliedThisFrame) ? m_jitterY : 0.0f;
    inputs.sharpness = cfg.sharpness;
    inputs.resetHistory = m_resetHistoryNextFrame;

    if (m_tracingThisFrame) {
        // Sample center pixel of depth buffer to verify whether 3D depth was written to m_sceneFbo
        float centerDepth = 1.0f;
        Gl().BindFramebuffer(GL_READ_FRAMEBUFFER, m_auxFbo);
        glReadPixels(static_cast<GLint>(m_targetRenderW / 2), static_cast<GLint>(m_targetRenderH / 2),
                     1, 1, GL_RED, GL_FLOAT, &centerDepth);
        Gl().BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        m_metrics.depthBufferPopulated = (centerDepth < 0.9999f && centerDepth > 0.0001f);
        Logger::Info("[TRACE] Resolve: centerDepth=%.5f (populated=%s), sawPersp=%d, jitterApplied=%d, mvCam=%d",
                     centerDepth, m_metrics.depthBufferPopulated ? "YES" : "NO",
                     m_sawPerspectiveThisFrame ? 1 : 0, m_jitterAppliedThisFrame ? 1 : 0, m_hasCurrProj ? 1 : 0);
    }

    if (!m_bridge.UpscaleAndPresentToBackbuffer(inputs, cfg)) {
        // Emergency safe blit if forced backend failed
        Gl().BindFramebuffer(GL_READ_FRAMEBUFFER, m_sceneFbo);
        Gl().BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        Gl().BlitFramebuffer(
            0, 0, static_cast<GLint>(m_targetRenderW), static_cast<GLint>(m_targetRenderH),
            0, 0, static_cast<GLint>(m_displayW), static_cast<GLint>(m_displayH),
            GL_COLOR_BUFFER_BIT, GL_LINEAR);
    }

    if (g_origGlBindFramebuffer) {
        g_origGlBindFramebuffer(GL_FRAMEBUFFER, 0);
    } else {
        Gl().BindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    // Restore native viewport for any subsequent 2D HUD / ImGui rendering
    g_origGlViewport(0, 0, static_cast<GLsizei>(m_displayW), static_cast<GLsizei>(m_displayH));
    m_resetHistoryNextFrame = false;
    m_internalGlCall = false;
}

void GlHooks::BeginScaledScenePass() {
    if (!m_upscalingActive || !m_sceneFbo) {
        m_inScaledScenePass = false;
        return;
    }

    m_internalGlCall = true;
    if (g_origGlBindFramebuffer) {
        g_origGlBindFramebuffer(GL_FRAMEBUFFER, m_sceneFbo);
    } else {
        Gl().BindFramebuffer(GL_FRAMEBUFFER, m_sceneFbo);
    }
    g_origGlViewport(0, 0, static_cast<GLsizei>(m_targetRenderW), static_cast<GLsizei>(m_targetRenderH));
    m_inScaledScenePass = true;
    m_resolvedThisFrame = false;
    m_sawPerspectiveThisFrame = false;
    m_jitterAppliedThisFrame = false;
    m_capturedDepthThisFrame = false;
    m_pendingViewCapture = false;
    m_capturedWorldCameraThisFrame = false;
    m_worldCameraFbo = 0;
    m_active3dFbo = 0;
    m_active3dW = 0;
    m_active3dH = 0;
    m_gameBoundFbo = 0;
    m_internalGlCall = false;
}

void GlHooks::ApplyProjectionJitter(float* projMat16) const {
    const PluginConfig& cfg = ConfigManager::Get().Config();
    if (!cfg.enableJitter || !m_upscalingActive || m_targetRenderW == 0 || m_targetRenderH == 0) {
        return;
    }
    // Exact OpenGL (+Y up) <-> D3D11 DLSS (+Y down) sub-pixel Halton jitter convention
    const float jxSign = cfg.invertJitterX ? 1.0f : -1.0f;
    const float jySign = cfg.invertJitterY ? -1.0f : 1.0f;
    projMat16[8] += jxSign * (m_jitterX * 2.0f) / static_cast<float>(m_targetRenderW);
    projMat16[9] += jySign * (m_jitterY * 2.0f) / static_cast<float>(m_targetRenderH);
}

void GlHooks::OnSwapBuffers(HDC hdc) {
    if (!m_glInitialized) {
        OnFirstFrame(hdc);
    }
    if (!m_glInitialized || !m_hwnd) {
        return;
    }

    // Measure frame timing
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    const float dtMs = static_cast<float>(now.QuadPart - m_lastFrameTime.QuadPart) * 1000.0f /
                       static_cast<float>(std::max<LONGLONG>(m_perfFreq.QuadPart, 1));
    m_lastFrameTime = now;
    if (dtMs > 0.05f && dtMs < 500.0f) {
        m_smoothedMs = m_smoothedMs * 0.9f + dtMs * 0.1f;
    }

    // Query window client dimensions
    RECT rc{};
    GetClientRect(m_hwnd, &rc);
    const uint32_t dispW = static_cast<uint32_t>(std::max<LONG>(rc.right - rc.left, 64));
    const uint32_t dispH = static_cast<uint32_t>(std::max<LONG>(rc.bottom - rc.top, 64));
    m_displayW = dispW;
    m_displayH = dispH;

    // 1) If 3D scene was not already resolved at glOrtho HUD boundary, resolve it now
    if (m_upscalingActive && !m_resolvedThisFrame) {
        m_metrics.hudPassSeparated = false;
        ResolveSceneToBackbuffer();
    }

    // 2) Poll F6 hotkey (works even with DirectInput / other overlays) and render ImGui at native res
    OverlayUI::Get().PollToggleHotkey();

    m_internalGlCall = true;
    if (g_origGlBindFramebuffer) {
        g_origGlBindFramebuffer(GL_FRAMEBUFFER, 0);
    } else if (Gl().BindFramebuffer) {
        Gl().BindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    g_origGlViewport(0, 0, static_cast<GLsizei>(dispW), static_cast<GLsizei>(dispH));

    OverlayUI::Get().RenderFrame(m_metrics, m_bridge.Status());
    m_internalGlCall = false;

    // 3) Advance camera history & jitter for next frame
    if (m_hasCurrProj) {
        std::memcpy(m_prevViewProj, m_currViewProj, sizeof(m_prevViewProj));
        m_hasPrevViewProj = true;
    }
    m_metrics.cameraMatrixCaptured = m_hasCurrProj;
    m_metrics.jitterApplied = m_jitterAppliedThisFrame;
    m_metrics.onTrack = m_onTrack;
    m_metrics.scaledInternalFboCount = static_cast<uint32_t>(m_resizedFbos.size());
    m_hasCurrProj = false;

    if (m_tracingThisFrame) {
        Logger::Info("[TRACE] === End of traced frame ===");
        m_tracingThisFrame = false;
    }
    if ((m_onTrack && !m_autoTracedTrack) || m_traceRequested) {
        m_tracingThisFrame = true;
        m_traceRequested = false;
        if (m_onTrack) m_autoTracedTrack = true;
        m_traceLinesRemaining = 120;
        Logger::Info("[TRACE] === Start 1-frame OpenGL pipeline trace (onTrack=%d, disp=%ux%u, render=%ux%u) ===",
                     m_onTrack ? 1 : 0, dispW, dispH, m_targetRenderW, m_targetRenderH);
    }

    // 4) Reconfigure upscaler if resolution or F6 menu settings changed
    const PluginConfig& cfg = ConfigManager::Get().Config();
    const bool allowedHere = !cfg.onlyActiveOnTrack || m_onTrack;
    const bool wantUpscaling = cfg.enabled && allowedHere && (cfg.qualityPreset != DlssQualityPreset::Off);
    const RenderResolution rr = ComputeRenderResolution(dispW, dispH, cfg.qualityPreset, cfg.customRenderScale);

    m_metrics.fps = (m_smoothedMs > 0.01f) ? (1000.0f / m_smoothedMs) : 0.0f;
    m_metrics.frameTimeMs = m_smoothedMs;
    m_metrics.displayWidth = dispW;
    m_metrics.displayHeight = dispH;
    m_metrics.renderWidth = wantUpscaling ? rr.width : dispW;
    m_metrics.renderHeight = wantUpscaling ? rr.height : dispH;
    m_metrics.scalePercent = wantUpscaling ? (rr.scaleFactor * 100.0f) : 100.0f;

    if (wantUpscaling) {
        if (cfg.scaleInternal3dFbos) {
            if (rr.width != m_lastScaledFboW || rr.height != m_lastScaledFboH) {
                m_probedFbosThisSize.clear();
                m_lastScaledFboW = rr.width;
                m_lastScaledFboH = rr.height;
                if (rr.width == dispW && rr.height == dispH) {
                    RestoreAllGameFbos();
                }
            }
        } else if (!m_resizedAttachments.empty()) {
            RestoreAllGameFbos();
        }

        if (EnsureOffscreenTargets(rr.width, rr.height) &&
            m_bridge.EnsureConfigured(rr.width, rr.height, dispW, dispH, cfg)) {
            m_upscalingActive = true;
            ++m_frameIndex;
            const uint32_t phases = ComputeJitterPhaseCount(rr.scaleFactor);
            ComputeHaltonJitter(m_frameIndex, phases, m_jitterX, m_jitterY);
            BeginScaledScenePass();
        } else {
            m_upscalingActive = false;
            m_inScaledScenePass = false;
        }
    } else {
        if (!m_resizedAttachments.empty()) {
            RestoreAllGameFbos();
        }
        m_upscalingActive = false;
        m_inScaledScenePass = false;
    }
}

BOOL WINAPI GlHooks::Hook_wglSwapBuffers(HDC hdc) {
    GlHooks& self = Get();
    self.OnSwapBuffers(hdc);
    return g_origSwapBuffers(hdc);
}

void APIENTRY GlHooks::Hook_glViewport(GLint x, GLint y, GLsizei width, GLsizei height) {
    GlHooks& self = Get();
    if (!self.m_internalGlCall && self.m_tracingThisFrame && self.m_traceLinesRemaining > 0) {
        --self.m_traceLinesRemaining;
        Logger::Info("[TRACE] glViewport(%d,%d,%d,%d) boundFbo=%u scaledPass=%d",
                     x, y, width, height, self.m_gameBoundFbo, self.m_inScaledScenePass ? 1 : 0);
    }
    const bool fboIsScaled = (self.m_gameBoundFbo == 0) || (self.m_resizedFbos.count(self.m_gameBoundFbo) > 0);
    if (!self.m_internalGlCall && self.m_inScaledScenePass && fboIsScaled &&
        self.m_displayW > 0 && self.m_displayH > 0) {
        const float sx = static_cast<float>(self.m_targetRenderW) / static_cast<float>(self.m_displayW);
        const float sy = static_cast<float>(self.m_targetRenderH) / static_cast<float>(self.m_displayH);
        const GLint   nx = static_cast<GLint>(std::lround(static_cast<float>(x) * sx));
        const GLint   ny = static_cast<GLint>(std::lround(static_cast<float>(y) * sy));
        const GLsizei nw = std::max<GLsizei>(1, static_cast<GLsizei>(std::lround(static_cast<float>(width) * sx)));
        const GLsizei nh = std::max<GLsizei>(1, static_cast<GLsizei>(std::lround(static_cast<float>(height) * sy)));
        g_origGlViewport(nx, ny, nw, nh);
        return;
    }
    g_origGlViewport(x, y, width, height);
}

void APIENTRY GlHooks::Hook_glScissor(GLint x, GLint y, GLsizei width, GLsizei height) {
    GlHooks& self = Get();
    const bool fboIsScaled = (self.m_gameBoundFbo == 0) || (self.m_resizedFbos.count(self.m_gameBoundFbo) > 0);
    if (!self.m_internalGlCall && self.m_inScaledScenePass && fboIsScaled &&
        self.m_displayW > 0 && self.m_displayH > 0) {
        const float sx = static_cast<float>(self.m_targetRenderW) / static_cast<float>(self.m_displayW);
        const float sy = static_cast<float>(self.m_targetRenderH) / static_cast<float>(self.m_displayH);
        const GLint   nx = static_cast<GLint>(std::lround(static_cast<float>(x) * sx));
        const GLint   ny = static_cast<GLint>(std::lround(static_cast<float>(y) * sy));
        const GLsizei nw = std::max<GLsizei>(0, static_cast<GLsizei>(std::lround(static_cast<float>(width) * sx)));
        const GLsizei nh = std::max<GLsizei>(0, static_cast<GLsizei>(std::lround(static_cast<float>(height) * sy)));
        g_origGlScissor(nx, ny, nw, nh);
        return;
    }
    g_origGlScissor(x, y, width, height);
}

void APIENTRY GlHooks::Hook_glOrtho(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar) {
    GlHooks& self = Get();
    const PluginConfig& cfg = ConfigManager::Get().Config();

    if (!self.m_internalGlCall && self.m_tracingThisFrame && self.m_traceLinesRemaining > 0) {
        --self.m_traceLinesRemaining;
        Logger::Info("[TRACE] glOrtho(%.1f,%.1f,%.1f,%.1f) boundFbo=%u sawPersp=%d",
                     left, right, bottom, top, self.m_gameBoundFbo, self.m_sawPerspectiveThisFrame ? 1 : 0);
    }

    // Detect transition from 3D world rendering -> 2D HUD rendering
    if (!self.m_internalGlCall &&
        cfg.detectHudOrthoPass &&
        self.m_inScaledScenePass &&
        self.m_sawPerspectiveThisFrame &&
        self.m_gameBoundFbo == 0) {
        self.m_metrics.hudPassSeparated = true;
        self.ResolveSceneToBackbuffer();
    }

    g_origGlOrtho(left, right, bottom, top, zNear, zFar);
}

void APIENTRY GlHooks::Hook_glFrustum(GLdouble left, GLdouble right, GLdouble bottom, GLdouble top, GLdouble zNear, GLdouble zFar) {
    GlHooks& self = Get();
    g_origGlFrustum(left, right, bottom, top, zNear, zFar);

    if (!self.m_internalGlCall && self.m_tracingThisFrame && self.m_traceLinesRemaining > 0) {
        --self.m_traceLinesRemaining;
        Logger::Info("[TRACE] glFrustum(%.3f,%.3f,%.3f,%.3f,%.3f,%.1f) boundFbo=%u",
                     left, right, bottom, top, zNear, zFar, self.m_gameBoundFbo);
    }

    // MX Bikes & Graphics Overhaul render the 3D world via glFrustum onto internal FBOs (e.g. fbo=65, fbo=17)
    if (!self.m_internalGlCall && self.m_inScaledScenePass) {
        GLint vp[4]{};
        glGetIntegerv(GL_VIEWPORT, vp);
        const bool isMainSceneViewport =
            (vp[2] == static_cast<GLint>(self.m_displayW) && vp[3] == static_cast<GLint>(self.m_displayH)) ||
            (vp[2] == static_cast<GLint>(self.m_targetRenderW) && vp[3] == static_cast<GLint>(self.m_targetRenderH));

        GLint matrixMode = 0;
        glGetIntegerv(GL_MATRIX_MODE, &matrixMode);
        if (matrixMode == GL_PROJECTION && isMainSceneViewport) {
            float proj[16]{};
            glGetFloatv(GL_PROJECTION_MATRIX, proj);

            // Capture camera projection from the first main 3D world pass (avoid overwriting with cockpit/post passes)
            if (!self.m_capturedWorldCameraThisFrame) {
                std::memcpy(self.m_currProj, proj, sizeof(proj));
                self.m_pendingViewCapture = true;
                self.m_worldCameraFbo = self.m_gameBoundFbo;
            }
            self.m_sawPerspectiveThisFrame = true;

            if (self.m_gameBoundFbo != 0) {
                self.m_active3dFbo = self.m_gameBoundFbo;
                self.m_active3dW = static_cast<uint32_t>(vp[2]);
                self.m_active3dH = static_cast<uint32_t>(vp[3]);
            }

            if (ConfigManager::Get().Config().enableJitter) {
                self.ApplyProjectionJitter(proj);
                self.m_jitterAppliedThisFrame = true;
                g_origGlLoadMatrixf(proj);
            }
        }
    }
}

void APIENTRY GlHooks::Hook_glLoadMatrixf(const GLfloat* m) {
    GlHooks& self = Get();
    if (!self.m_internalGlCall && m && self.m_inScaledScenePass) {
        GLint matrixMode = 0;
        glGetIntegerv(GL_MATRIX_MODE, &matrixMode);
        if (matrixMode == GL_PROJECTION && IsPerspectiveMatrix(m)) {
            if (self.m_tracingThisFrame && self.m_traceLinesRemaining > 0) {
                --self.m_traceLinesRemaining;
                Logger::Info("[TRACE] glLoadMatrixf(PROJECTION persp) boundFbo=%u", self.m_gameBoundFbo);
            }
            if (self.m_gameBoundFbo == 0) {
                std::memcpy(self.m_currProj, m, sizeof(float) * 16);
                glGetFloatv(GL_MODELVIEW_MATRIX, self.m_currView);
                Mat4Mul(self.m_currProj, self.m_currView, self.m_currViewProj);
                self.m_hasCurrProj = true;
                self.m_sawPerspectiveThisFrame = true;

                float jittered[16]{};
                std::memcpy(jittered, m, sizeof(jittered));
                self.ApplyProjectionJitter(jittered);
                self.m_jitterAppliedThisFrame = ConfigManager::Get().Config().enableJitter;
                g_origGlLoadMatrixf(jittered);
                return;
            }
        }
    }
    g_origGlLoadMatrixf(m);
}

void APIENTRY GlHooks::Hook_glMultMatrixf(const GLfloat* m) {
    GlHooks& self = Get();
    g_origGlMultMatrixf(m);
    if (!self.m_internalGlCall && m && self.m_inScaledScenePass) {
        GLint matrixMode = 0;
        glGetIntegerv(GL_MATRIX_MODE, &matrixMode);
        if (matrixMode == GL_PROJECTION) {
            float proj[16]{};
            glGetFloatv(GL_PROJECTION_MATRIX, proj);
            if (IsPerspectiveMatrix(proj)) {
                if (self.m_tracingThisFrame && self.m_traceLinesRemaining > 0) {
                    --self.m_traceLinesRemaining;
                    Logger::Info("[TRACE] glMultMatrixf(PROJECTION persp) boundFbo=%u", self.m_gameBoundFbo);
                }
                if (self.m_gameBoundFbo == 0) {
                    std::memcpy(self.m_currProj, proj, sizeof(proj));
                    glGetFloatv(GL_MODELVIEW_MATRIX, self.m_currView);
                    Mat4Mul(self.m_currProj, self.m_currView, self.m_currViewProj);
                    self.m_hasCurrProj = true;
                    self.m_sawPerspectiveThisFrame = true;

                    self.ApplyProjectionJitter(proj);
                    self.m_jitterAppliedThisFrame = ConfigManager::Get().Config().enableJitter;
                    g_origGlLoadMatrixf(proj);
                }
            }
        }
    }
}

void APIENTRY GlHooks::Hook_glLoadMatrixd(const GLdouble* m) {
    GlHooks& self = Get();
    if (!self.m_internalGlCall && m && self.m_inScaledScenePass) {
        GLint matrixMode = 0;
        glGetIntegerv(GL_MATRIX_MODE, &matrixMode);
        if (matrixMode == GL_PROJECTION) {
            float mf[16]{};
            for (int i = 0; i < 16; ++i) mf[i] = static_cast<float>(m[i]);
            if (IsPerspectiveMatrix(mf)) {
                if (self.m_tracingThisFrame && self.m_traceLinesRemaining > 0) {
                    --self.m_traceLinesRemaining;
                    Logger::Info("[TRACE] glLoadMatrixd(PROJECTION persp) boundFbo=%u", self.m_gameBoundFbo);
                }
                if (self.m_gameBoundFbo == 0) {
                    std::memcpy(self.m_currProj, mf, sizeof(mf));
                    glGetFloatv(GL_MODELVIEW_MATRIX, self.m_currView);
                    Mat4Mul(self.m_currProj, self.m_currView, self.m_currViewProj);
                    self.m_hasCurrProj = true;
                    self.m_sawPerspectiveThisFrame = true;

                    self.ApplyProjectionJitter(mf);
                    self.m_jitterAppliedThisFrame = ConfigManager::Get().Config().enableJitter;
                    g_origGlLoadMatrixf(mf);
                    return;
                }
            }
        }
    }
    g_origGlLoadMatrixd(m);
}

void APIENTRY GlHooks::Hook_glMultMatrixd(const GLdouble* m) {
    GlHooks& self = Get();
    g_origGlMultMatrixd(m);
    if (!self.m_internalGlCall && m && self.m_inScaledScenePass) {
        GLint matrixMode = 0;
        glGetIntegerv(GL_MATRIX_MODE, &matrixMode);
        if (matrixMode == GL_PROJECTION) {
            float proj[16]{};
            glGetFloatv(GL_PROJECTION_MATRIX, proj);
            if (IsPerspectiveMatrix(proj)) {
                if (self.m_tracingThisFrame && self.m_traceLinesRemaining > 0) {
                    --self.m_traceLinesRemaining;
                    Logger::Info("[TRACE] glMultMatrixd(PROJECTION persp) boundFbo=%u", self.m_gameBoundFbo);
                }
                if (self.m_gameBoundFbo == 0) {
                    std::memcpy(self.m_currProj, proj, sizeof(proj));
                    glGetFloatv(GL_MODELVIEW_MATRIX, self.m_currView);
                    Mat4Mul(self.m_currProj, self.m_currView, self.m_currViewProj);
                    self.m_hasCurrProj = true;
                    self.m_sawPerspectiveThisFrame = true;

                    self.ApplyProjectionJitter(proj);
                    self.m_jitterAppliedThisFrame = ConfigManager::Get().Config().enableJitter;
                    g_origGlLoadMatrixf(proj);
                }
            }
        }
    }
}

void APIENTRY GlHooks::Hook_glUniformMatrix4fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat* value) {
    GlHooks& self = Get();
    if (!self.m_internalGlCall && value && count == 1 && transpose == GL_FALSE &&
        self.m_inScaledScenePass && IsPerspectiveMatrix(value)) {
        if (self.m_tracingThisFrame && self.m_traceLinesRemaining > 0) {
            --self.m_traceLinesRemaining;
            Logger::Info("[TRACE] glUniformMatrix4fv(loc=%d persp) boundFbo=%u", location, self.m_gameBoundFbo);
        }
        if (self.m_gameBoundFbo == 0) {
            std::memcpy(self.m_currProj, value, sizeof(float) * 16);
            glGetFloatv(GL_MODELVIEW_MATRIX, self.m_currView);
            Mat4Mul(self.m_currProj, self.m_currView, self.m_currViewProj);
            self.m_hasCurrProj = true;
            self.m_sawPerspectiveThisFrame = true;

            float jittered[16]{};
            std::memcpy(jittered, value, sizeof(jittered));
            self.ApplyProjectionJitter(jittered);
            self.m_jitterAppliedThisFrame = ConfigManager::Get().Config().enableJitter;
            g_origGlUniformMatrix4fv(location, count, transpose, jittered);
            return;
        }
    }
    g_origGlUniformMatrix4fv(location, count, transpose, value);
}

void APIENTRY GlHooks::Hook_glDrawElements(GLenum mode, GLsizei count, GLenum type, const GLvoid* indices) {
    GlHooks& self = Get();
    if (!self.m_internalGlCall && self.m_pendingViewCapture && self.m_gameBoundFbo == self.m_worldCameraFbo) {
        float mv[16]{};
        glGetFloatv(GL_MODELVIEW_MATRIX, mv);
        // Require non-zero camera translation (skip skybox passes that sit at origin 0,0,0)
        const float tMagSq = mv[12]*mv[12] + mv[13]*mv[13] + mv[14]*mv[14];
        if (tMagSq > 0.01f) {
            std::memcpy(self.m_currView, mv, sizeof(mv));
            Mat4Mul(self.m_currProj, self.m_currView, self.m_currViewProj);
            self.m_hasCurrProj = true;
            self.m_pendingViewCapture = false;
            self.m_capturedWorldCameraThisFrame = true;
            if (self.m_tracingThisFrame && self.m_traceLinesRemaining > 0) {
                --self.m_traceLinesRemaining;
                Logger::Info("[TRACE] Captured world camera View (DrawElements, fbo=%u) t=(%.2f, %.2f, %.2f)",
                             self.m_gameBoundFbo, mv[12], mv[13], mv[14]);
            }
        }
    }
    g_origGlDrawElements(mode, count, type, indices);
}

void APIENTRY GlHooks::Hook_glDrawArrays(GLenum mode, GLint first, GLsizei count) {
    GlHooks& self = Get();
    if (!self.m_internalGlCall && self.m_pendingViewCapture && self.m_gameBoundFbo == self.m_worldCameraFbo) {
        float mv[16]{};
        glGetFloatv(GL_MODELVIEW_MATRIX, mv);
        const float tMagSq = mv[12]*mv[12] + mv[13]*mv[13] + mv[14]*mv[14];
        if (tMagSq > 0.01f) {
            std::memcpy(self.m_currView, mv, sizeof(mv));
            Mat4Mul(self.m_currProj, self.m_currView, self.m_currViewProj);
            self.m_hasCurrProj = true;
            self.m_pendingViewCapture = false;
            self.m_capturedWorldCameraThisFrame = true;
            if (self.m_tracingThisFrame && self.m_traceLinesRemaining > 0) {
                --self.m_traceLinesRemaining;
                Logger::Info("[TRACE] Captured world camera View (DrawArrays, fbo=%u) t=(%.2f, %.2f, %.2f)",
                             self.m_gameBoundFbo, mv[12], mv[13], mv[14]);
            }
        }
    }
    g_origGlDrawArrays(mode, first, count);
}

void APIENTRY GlHooks::Hook_glBindFramebuffer(GLenum target, GLuint framebuffer) {
    GlHooks& self = Get();
    if (!self.m_internalGlCall) {
        if (self.m_tracingThisFrame && self.m_traceLinesRemaining > 0) {
            --self.m_traceLinesRemaining;
            Logger::Info("[TRACE] glBindFramebuffer(target=0x%X, fbo=%u) scaledPass=%d",
                         target, framebuffer, self.m_inScaledScenePass ? 1 : 0);
        }
        if (target == GL_READ_FRAMEBUFFER) {
            self.m_gameReadFbo = framebuffer;
        }
        if (target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER) {
            if (target == GL_FRAMEBUFFER) {
                self.m_gameReadFbo = framebuffer;
            }
            // Right when the game finishes rendering 3D onto m_active3dFbo (e.g. fbo=65 or fbo=17) and binds
            // a different draw FBO (e.g. post-process fbo=16), grab its real 3D depth buffer for DLSS!
            if (self.m_inScaledScenePass &&
                self.m_active3dFbo != 0 &&
                self.m_gameBoundFbo == self.m_active3dFbo &&
                framebuffer != self.m_active3dFbo) {
                self.CaptureDepthFrom3dFbo(self.m_active3dFbo, self.m_active3dW, self.m_active3dH);
            }

            self.m_gameBoundFbo = framebuffer;
            if (framebuffer == 0 && self.m_inScaledScenePass && self.m_sceneFbo) {
                g_origGlBindFramebuffer(target, self.m_sceneFbo);
                GLint vp[4]{};
                glGetIntegerv(GL_VIEWPORT, vp);
                if (vp[2] == static_cast<GLint>(self.m_displayW) && vp[3] == static_cast<GLint>(self.m_displayH)) {
                    g_origGlViewport(0, 0, static_cast<GLsizei>(self.m_targetRenderW), static_cast<GLsizei>(self.m_targetRenderH));
                }
                return;
            }

            // Dynamically resize fullscreen internal 3D/post-process FBOs so the GPU truly renders fewer pixels!
            if (framebuffer != 0 && self.m_inScaledScenePass && ConfigManager::Get().Config().scaleInternal3dFbos) {
                g_origGlBindFramebuffer(target, framebuffer);
                self.TryScaleGameFbo(framebuffer, self.m_targetRenderW, self.m_targetRenderH);
                if (self.m_resizedFbos.count(framebuffer) > 0) {
                    GLint vp[4]{};
                    glGetIntegerv(GL_VIEWPORT, vp);
                    if (vp[2] == static_cast<GLint>(self.m_displayW) && vp[3] == static_cast<GLint>(self.m_displayH)) {
                        g_origGlViewport(0, 0, static_cast<GLsizei>(self.m_targetRenderW), static_cast<GLsizei>(self.m_targetRenderH));
                    }
                }
                return;
            }
        }
    }
    g_origGlBindFramebuffer(target, framebuffer);
}

void APIENTRY GlHooks::Hook_glBlitFramebuffer(
    GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1,
    GLint dstX0, GLint dstY0, GLint dstX1, GLint dstY1,
    GLbitfield mask, GLenum filter) {
    GlHooks& self = Get();
    if (!self.m_internalGlCall && self.m_inScaledScenePass && self.m_displayW > 0 && self.m_displayH > 0) {
        const float sx = static_cast<float>(self.m_targetRenderW) / static_cast<float>(self.m_displayW);
        const float sy = static_cast<float>(self.m_targetRenderH) / static_cast<float>(self.m_displayH);

        const bool readScaled = (self.m_gameReadFbo == 0) || (self.m_resizedFbos.count(self.m_gameReadFbo) > 0);
        const bool drawScaled = (self.m_gameBoundFbo == 0) || (self.m_resizedFbos.count(self.m_gameBoundFbo) > 0);

        if (readScaled && srcX1 == static_cast<GLint>(self.m_displayW) && srcY1 == static_cast<GLint>(self.m_displayH)) {
            srcX0 = static_cast<GLint>(std::lround(static_cast<float>(srcX0) * sx));
            srcY0 = static_cast<GLint>(std::lround(static_cast<float>(srcY0) * sy));
            srcX1 = static_cast<GLint>(self.m_targetRenderW);
            srcY1 = static_cast<GLint>(self.m_targetRenderH);
        }
        if (drawScaled && dstX1 == static_cast<GLint>(self.m_displayW) && dstY1 == static_cast<GLint>(self.m_displayH)) {
            dstX0 = static_cast<GLint>(std::lround(static_cast<float>(dstX0) * sx));
            dstY0 = static_cast<GLint>(std::lround(static_cast<float>(dstY0) * sy));
            dstX1 = static_cast<GLint>(self.m_targetRenderW);
            dstY1 = static_cast<GLint>(self.m_targetRenderH);
        }
    }
    g_origGlBlitFramebuffer(srcX0, srcY0, srcX1, srcY1, dstX0, dstY0, dstX1, dstY1, mask, filter);
}

PROC WINAPI GlHooks::Hook_wglGetProcAddress(LPCSTR procName) {
    PROC p = g_origWglGetProcAddress(procName);
    if (procName && p) {
        if (std::strcmp(procName, "glBindFramebuffer") == 0 && !g_origGlBindFramebuffer) {
            if (MH_CreateHook(
                    reinterpret_cast<LPVOID>(p),
                    reinterpret_cast<LPVOID>(&Hook_glBindFramebuffer),
                    reinterpret_cast<LPVOID*>(&g_origGlBindFramebuffer)) == MH_OK) {
                MH_EnableHook(reinterpret_cast<LPVOID>(p));
            }
        } else if (std::strcmp(procName, "glBlitFramebuffer") == 0 && !g_origGlBlitFramebuffer) {
            if (MH_CreateHook(
                    reinterpret_cast<LPVOID>(p),
                    reinterpret_cast<LPVOID>(&Hook_glBlitFramebuffer),
                    reinterpret_cast<LPVOID*>(&g_origGlBlitFramebuffer)) == MH_OK) {
                MH_EnableHook(reinterpret_cast<LPVOID>(p));
            }
        } else if (std::strcmp(procName, "glUniformMatrix4fv") == 0 && !g_origGlUniformMatrix4fv) {
            if (MH_CreateHook(
                    reinterpret_cast<LPVOID>(p),
                    reinterpret_cast<LPVOID>(&Hook_glUniformMatrix4fv),
                    reinterpret_cast<LPVOID*>(&g_origGlUniformMatrix4fv)) == MH_OK) {
                MH_EnableHook(reinterpret_cast<LPVOID>(p));
            }
        }
    }
    return p;
}

} // namespace mxb_dlss
