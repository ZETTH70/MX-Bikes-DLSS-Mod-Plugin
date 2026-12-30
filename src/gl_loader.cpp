#include "gl_loader.h"
#include "logger.h"

namespace mxb_dlss {

namespace {
GlFunctions g_gl;

template <typename T>
bool LoadProc(T& fn, const char* name) {
    fn = reinterpret_cast<T>(wglGetProcAddress(name));
    return fn != nullptr;
}
} // namespace

GlFunctions& Gl() {
    return g_gl;
}

bool LoadGlFunctions() {
    if (g_gl.loaded) {
        return true;
    }

    bool ok = true;
    ok &= LoadProc(g_gl.GenFramebuffers,        "glGenFramebuffers");
    ok &= LoadProc(g_gl.DeleteFramebuffers,     "glDeleteFramebuffers");
    ok &= LoadProc(g_gl.BindFramebuffer,        "glBindFramebuffer");
    ok &= LoadProc(g_gl.FramebufferTexture2D,   "glFramebufferTexture2D");
    ok &= LoadProc(g_gl.CheckFramebufferStatus, "glCheckFramebufferStatus");
    ok &= LoadProc(g_gl.BlitFramebuffer,        "glBlitFramebuffer");
    ok &= LoadProc(g_gl.DrawBuffers,            "glDrawBuffers");
    ok &= LoadProc(g_gl.ActiveTexture,          "glActiveTexture");
    ok &= LoadProc(g_gl.CreateShader,           "glCreateShader");
    ok &= LoadProc(g_gl.ShaderSource,           "glShaderSource");
    ok &= LoadProc(g_gl.CompileShader,          "glCompileShader");
    ok &= LoadProc(g_gl.GetShaderiv,            "glGetShaderiv");
    ok &= LoadProc(g_gl.GetShaderInfoLog,       "glGetShaderInfoLog");
    ok &= LoadProc(g_gl.DeleteShader,           "glDeleteShader");
    ok &= LoadProc(g_gl.CreateProgram,          "glCreateProgram");
    ok &= LoadProc(g_gl.AttachShader,           "glAttachShader");
    ok &= LoadProc(g_gl.LinkProgram,            "glLinkProgram");
    ok &= LoadProc(g_gl.GetProgramiv,           "glGetProgramiv");
    ok &= LoadProc(g_gl.GetProgramInfoLog,      "glGetProgramInfoLog");
    ok &= LoadProc(g_gl.DeleteProgram,          "glDeleteProgram");
    ok &= LoadProc(g_gl.UseProgram,             "glUseProgram");
    ok &= LoadProc(g_gl.GetUniformLocation,     "glGetUniformLocation");
    ok &= LoadProc(g_gl.Uniform1i,              "glUniform1i");
    ok &= LoadProc(g_gl.Uniform1f,              "glUniform1f");
    ok &= LoadProc(g_gl.Uniform2f,              "glUniform2f");
    ok &= LoadProc(g_gl.UniformMatrix4fv,       "glUniformMatrix4fv");
    ok &= LoadProc(g_gl.GenVertexArrays,        "glGenVertexArrays");
    ok &= LoadProc(g_gl.DeleteVertexArrays,     "glDeleteVertexArrays");
    ok &= LoadProc(g_gl.BindVertexArray,        "glBindVertexArray");
    LoadProc(g_gl.GetFramebufferAttachmentParameteriv, "glGetFramebufferAttachmentParameteriv");
    LoadProc(g_gl.BindRenderbuffer,             "glBindRenderbuffer");
    LoadProc(g_gl.RenderbufferStorage,          "glRenderbufferStorage");
    LoadProc(g_gl.RenderbufferStorageMultisample, "glRenderbufferStorageMultisample");
    LoadProc(g_gl.GetRenderbufferParameteriv,   "glGetRenderbufferParameteriv");
    LoadProc(g_gl.TexImage2DMultisample,        "glTexImage2DMultisample");

    bool interopOk = true;
    interopOk &= LoadProc(g_gl.wglDXOpenDeviceNV,       "wglDXOpenDeviceNV");
    interopOk &= LoadProc(g_gl.wglDXCloseDeviceNV,      "wglDXCloseDeviceNV");
    interopOk &= LoadProc(g_gl.wglDXRegisterObjectNV,   "wglDXRegisterObjectNV");
    interopOk &= LoadProc(g_gl.wglDXUnregisterObjectNV, "wglDXUnregisterObjectNV");
    interopOk &= LoadProc(g_gl.wglDXLockObjectsNV,      "wglDXLockObjectsNV");
    interopOk &= LoadProc(g_gl.wglDXUnlockObjectsNV,    "wglDXUnlockObjectsNV");

    g_gl.hasDxInterop = interopOk;
    g_gl.loaded = ok;

    Logger::Info("OpenGL entry points loaded (core=%s, WGL_NV_DX_interop2=%s)",
                 ok ? "yes" : "no", interopOk ? "yes" : "no");
    return ok;
}

GLuint CompileGlProgram(const char* vertSrc, const char* fragSrc, const char* debugName) {
    auto compileShader = [&](GLenum type, const char* src) -> GLuint {
        GLuint sh = g_gl.CreateShader(type);
        g_gl.ShaderSource(sh, 1, &src, nullptr);
        g_gl.CompileShader(sh);
        GLint compiled = 0;
        g_gl.GetShaderiv(sh, GL_COMPILE_STATUS, &compiled);
        if (!compiled) {
            char log[1024]{};
            g_gl.GetShaderInfoLog(sh, sizeof(log), nullptr, log);
            Logger::Error("Shader compile error (%s): %s", debugName, log);
            g_gl.DeleteShader(sh);
            return 0;
        }
        return sh;
    };

    GLuint vs = compileShader(GL_VERTEX_SHADER, vertSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fragSrc);
    if (!vs || !fs) {
        if (vs) g_gl.DeleteShader(vs);
        if (fs) g_gl.DeleteShader(fs);
        return 0;
    }

    GLuint prog = g_gl.CreateProgram();
    g_gl.AttachShader(prog, vs);
    g_gl.AttachShader(prog, fs);
    g_gl.LinkProgram(prog);
    g_gl.DeleteShader(vs);
    g_gl.DeleteShader(fs);

    GLint linked = 0;
    g_gl.GetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[1024]{};
        g_gl.GetProgramInfoLog(prog, sizeof(log), nullptr, log);
        Logger::Error("Program link error (%s): %s", debugName, log);
        g_gl.DeleteProgram(prog);
        return 0;
    }
    return prog;
}

} // namespace mxb_dlss
