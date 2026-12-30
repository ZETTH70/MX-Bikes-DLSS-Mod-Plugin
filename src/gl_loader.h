#pragma once

#include <Windows.h>
#include <GL/gl.h>
#include <cstddef>
#include <cstdint>

// Standard OpenGL constants missing from Windows' legacy <GL/gl.h>
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER                     0x8D40
#define GL_READ_FRAMEBUFFER                0x8CA8
#define GL_DRAW_FRAMEBUFFER                0x8CA9
#define GL_FRAMEBUFFER_BINDING             0x8CA6
#define GL_READ_FRAMEBUFFER_BINDING        0x8CAA
#define GL_DRAW_FRAMEBUFFER_BINDING        0x8CA6
#define GL_COLOR_ATTACHMENT0               0x8CE0
#define GL_COLOR_ATTACHMENT1               0x8CE1
#define GL_DEPTH_ATTACHMENT                0x8D00
#define GL_DEPTH_STENCIL_ATTACHMENT        0x821A
#define GL_FRAMEBUFFER_COMPLETE            0x8CD5
#define GL_DEPTH_COMPONENT24               0x81A6
#define GL_DEPTH_COMPONENT32F              0x8CAC
#define GL_DEPTH24_STENCIL8                0x88F0
#define GL_DEPTH_STENCIL                   0x84F9
#define GL_UNSIGNED_INT_24_8               0x84FA
#define GL_CLAMP_TO_EDGE                   0x812F
#define GL_TEXTURE0                        0x84C0
#define GL_TEXTURE1                        0x84C1
#define GL_TEXTURE2                        0x84C2
#define GL_ACTIVE_TEXTURE                  0x84E0
#define GL_RG                              0x8227
#define GL_RG16F                           0x822F
#define GL_R32F                            0x822E
#define GL_HALF_FLOAT                      0x140B
#define GL_VERTEX_SHADER                   0x8B31
#define GL_FRAGMENT_SHADER                 0x8B30
#define GL_COMPILE_STATUS                  0x8B81
#define GL_LINK_STATUS                     0x8B82
#define GL_CURRENT_PROGRAM                 0x8B8D
#define GL_VERTEX_ARRAY_BINDING            0x85B5
#define GL_SAMPLES                         0x80A9
#define GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE 0x8CD0
#define GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME 0x8CD1
#define GL_RENDERBUFFER                    0x8D41
#define GL_RENDERBUFFER_BINDING            0x8CA7
#define GL_RENDERBUFFER_WIDTH              0x8D42
#define GL_RENDERBUFFER_HEIGHT             0x8D43
#define GL_RENDERBUFFER_INTERNAL_FORMAT    0x8D44
#define GL_RENDERBUFFER_SAMPLES            0x8CAB
#define GL_STENCIL_ATTACHMENT              0x8D20
#define GL_TEXTURE_2D_MULTISAMPLE          0x9100
#define GL_TEXTURE_BINDING_2D_MULTISAMPLE  0x9104
#define GL_TEXTURE_SAMPLES                 0x9106
#define GL_TEXTURE_FIXED_SAMPLE_LOCATIONS  0x9107
#define GL_TEXTURE_IMMUTABLE_FORMAT        0x912F
#define GL_RGBA16F                         0x881A
#define GL_RGBA32F                         0x8814
#define GL_RGB16F                          0x881B
#define GL_RGB32F                          0x8815
#define GL_R11F_G11F_B10F                  0x8C3A
#define GL_RGB10_A2                        0x8059
#define GL_SRGB8_ALPHA8                    0x8C43
#define GL_SRGB8                           0x8C41
#define GL_R8                              0x8229
#define GL_RG8                             0x822B
#define GL_R16F                            0x822D
#define GL_RG32F                           0x8230
#define GL_DEPTH_COMPONENT16               0x81A5
#define GL_DEPTH_COMPONENT32               0x81A7
#define GL_DEPTH32F_STENCIL8               0x8CAD
#define GL_FLOAT_32_UNSIGNED_INT_24_8_REV  0x8DAD
#endif

// WGL_NV_DX_interop2 access flags
#ifndef WGL_ACCESS_READ_ONLY_NV
#define WGL_ACCESS_READ_ONLY_NV            0x0000
#define WGL_ACCESS_READ_WRITE_NV           0x0001
#define WGL_ACCESS_WRITE_DISCARD_NV        0x0002
#endif

using GLchar = char;
using GLsizeiptr = ptrdiff_t;

// OpenGL function pointer types
using PFNGLGENFRAMEBUFFERSPROC        = void (APIENTRY*)(GLsizei, GLuint*);
using PFNGLDELETEFRAMEBUFFERSPROC     = void (APIENTRY*)(GLsizei, const GLuint*);
using PFNGLBINDFRAMEBUFFERPROC        = void (APIENTRY*)(GLenum, GLuint);
using PFNGLFRAMEBUFFERTEXTURE2DPROC   = void (APIENTRY*)(GLenum, GLenum, GLenum, GLuint, GLint);
using PFNGLCHECKFRAMEBUFFERSTATUSPROC = GLenum (APIENTRY*)(GLenum);
using PFNGLBLITFRAMEBUFFERPROC        = void (APIENTRY*)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
using PFNGLDRAWBUFFERSPROC            = void (APIENTRY*)(GLsizei, const GLenum*);
using PFNGLACTIVETEXTUREPROC          = void (APIENTRY*)(GLenum);
using PFNGLCREATESHADERPROC           = GLuint (APIENTRY*)(GLenum);
using PFNGLSHADERSOURCEPROC           = void (APIENTRY*)(GLuint, GLsizei, const GLchar* const*, const GLint*);
using PFNGLCOMPILESHADERPROC          = void (APIENTRY*)(GLuint);
using PFNGLGETSHADERIVPROC            = void (APIENTRY*)(GLuint, GLenum, GLint*);
using PFNGLGETSHADERINFOLOGPROC       = void (APIENTRY*)(GLuint, GLsizei, GLsizei*, GLchar*);
using PFNGLDELETESHADERPROC           = void (APIENTRY*)(GLuint);
using PFNGLCREATEPROGRAMPROC          = GLuint (APIENTRY*)();
using PFNGLATTACHSHADERPROC           = void (APIENTRY*)(GLuint, GLuint);
using PFNGLLINKPROGRAMPROC            = void (APIENTRY*)(GLuint);
using PFNGLGETPROGRAMIVPROC           = void (APIENTRY*)(GLuint, GLenum, GLint*);
using PFNGLGETPROGRAMINFOLOGPROC      = void (APIENTRY*)(GLuint, GLsizei, GLsizei*, GLchar*);
using PFNGLDELETEPROGRAMPROC          = void (APIENTRY*)(GLuint);
using PFNGLUSEPROGRAMPROC             = void (APIENTRY*)(GLuint);
using PFNGLGETUNIFORMLOCATIONPROC     = GLint (APIENTRY*)(GLuint, const GLchar*);
using PFNGLUNIFORM1IPROC              = void (APIENTRY*)(GLint, GLint);
using PFNGLUNIFORM1FPROC              = void (APIENTRY*)(GLint, GLfloat);
using PFNGLUNIFORM2FPROC              = void (APIENTRY*)(GLint, GLfloat, GLfloat);
using PFNGLUNIFORMMATRIX4FVPROC       = void (APIENTRY*)(GLint, GLsizei, GLboolean, const GLfloat*);
using PFNGLGENVERTEXARRAYSPROC        = void (APIENTRY*)(GLsizei, GLuint*);
using PFNGLDELETEVERTEXARRAYSPROC     = void (APIENTRY*)(GLsizei, const GLuint*);
using PFNGLBINDVERTEXARRAYPROC        = void (APIENTRY*)(GLuint);
using PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVPROC = void (APIENTRY*)(GLenum, GLenum, GLenum, GLint*);
using PFNGLBINDRENDERBUFFERPROC       = void (APIENTRY*)(GLenum, GLuint);
using PFNGLRENDERBUFFERSTORAGEPROC    = void (APIENTRY*)(GLenum, GLenum, GLsizei, GLsizei);
using PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC = void (APIENTRY*)(GLenum, GLsizei, GLenum, GLsizei, GLsizei);
using PFNGLGETRENDERBUFFERPARAMETERIVPROC = void (APIENTRY*)(GLenum, GLenum, GLint*);
using PFNGLTEXIMAGE2DMULTISAMPLEPROC  = void (APIENTRY*)(GLenum, GLsizei, GLenum, GLsizei, GLsizei, GLboolean);

// WGL_NV_DX_interop2 function pointer types
using PFNWGLDXOPENDEVICENVPROC        = HANDLE (WINAPI*)(void* dxDevice);
using PFNWGLDXCLOSEDEVICENVPROC       = BOOL (WINAPI*)(HANDLE hDevice);
using PFNWGLDXREGISTEROBJECTNVPROC    = HANDLE (WINAPI*)(HANDLE hDevice, void* dxObject, GLuint name, GLenum type, GLenum access);
using PFNWGLDXUNREGISTEROBJECTNVPROC  = BOOL (WINAPI*)(HANDLE hDevice, HANDLE hObject);
using PFNWGLDXLOCKOBJECTSNVPROC       = BOOL (WINAPI*)(HANDLE hDevice, GLint count, HANDLE* hObjects);
using PFNWGLDXUNLOCKOBJECTSNVPROC     = BOOL (WINAPI*)(HANDLE hDevice, GLint count, HANDLE* hObjects);

namespace mxb_dlss {

struct GlFunctions {
    bool loaded = false;
    bool hasDxInterop = false;

    PFNGLGENFRAMEBUFFERSPROC        GenFramebuffers = nullptr;
    PFNGLDELETEFRAMEBUFFERSPROC     DeleteFramebuffers = nullptr;
    PFNGLBINDFRAMEBUFFERPROC        BindFramebuffer = nullptr;
    PFNGLFRAMEBUFFERTEXTURE2DPROC   FramebufferTexture2D = nullptr;
    PFNGLCHECKFRAMEBUFFERSTATUSPROC CheckFramebufferStatus = nullptr;
    PFNGLBLITFRAMEBUFFERPROC        BlitFramebuffer = nullptr;
    PFNGLDRAWBUFFERSPROC            DrawBuffers = nullptr;
    PFNGLACTIVETEXTUREPROC          ActiveTexture = nullptr;
    PFNGLCREATESHADERPROC           CreateShader = nullptr;
    PFNGLSHADERSOURCEPROC           ShaderSource = nullptr;
    PFNGLCOMPILESHADERPROC          CompileShader = nullptr;
    PFNGLGETSHADERIVPROC            GetShaderiv = nullptr;
    PFNGLGETSHADERINFOLOGPROC       GetShaderInfoLog = nullptr;
    PFNGLDELETESHADERPROC           DeleteShader = nullptr;
    PFNGLCREATEPROGRAMPROC          CreateProgram = nullptr;
    PFNGLATTACHSHADERPROC           AttachShader = nullptr;
    PFNGLLINKPROGRAMPROC            LinkProgram = nullptr;
    PFNGLGETPROGRAMIVPROC           GetProgramiv = nullptr;
    PFNGLGETPROGRAMINFOLOGPROC      GetProgramInfoLog = nullptr;
    PFNGLDELETEPROGRAMPROC          DeleteProgram = nullptr;
    PFNGLUSEPROGRAMPROC             UseProgram = nullptr;
    PFNGLGETUNIFORMLOCATIONPROC     GetUniformLocation = nullptr;
    PFNGLUNIFORM1IPROC              Uniform1i = nullptr;
    PFNGLUNIFORM1FPROC              Uniform1f = nullptr;
    PFNGLUNIFORM2FPROC              Uniform2f = nullptr;
    PFNGLUNIFORMMATRIX4FVPROC       UniformMatrix4fv = nullptr;
    PFNGLGENVERTEXARRAYSPROC        GenVertexArrays = nullptr;
    PFNGLDELETEVERTEXARRAYSPROC     DeleteVertexArrays = nullptr;
    PFNGLBINDVERTEXARRAYPROC        BindVertexArray = nullptr;
    PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVPROC GetFramebufferAttachmentParameteriv = nullptr;
    PFNGLBINDRENDERBUFFERPROC       BindRenderbuffer = nullptr;
    PFNGLRENDERBUFFERSTORAGEPROC    RenderbufferStorage = nullptr;
    PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC RenderbufferStorageMultisample = nullptr;
    PFNGLGETRENDERBUFFERPARAMETERIVPROC GetRenderbufferParameteriv = nullptr;
    PFNGLTEXIMAGE2DMULTISAMPLEPROC  TexImage2DMultisample = nullptr;

    PFNWGLDXOPENDEVICENVPROC        wglDXOpenDeviceNV = nullptr;
    PFNWGLDXCLOSEDEVICENVPROC       wglDXCloseDeviceNV = nullptr;
    PFNWGLDXREGISTEROBJECTNVPROC    wglDXRegisterObjectNV = nullptr;
    PFNWGLDXUNREGISTEROBJECTNVPROC  wglDXUnregisterObjectNV = nullptr;
    PFNWGLDXLOCKOBJECTSNVPROC       wglDXLockObjectsNV = nullptr;
    PFNWGLDXUNLOCKOBJECTSNVPROC     wglDXUnlockObjectsNV = nullptr;
};

GlFunctions& Gl();
bool LoadGlFunctions();
GLuint CompileGlProgram(const char* vertSrc, const char* fragSrc, const char* debugName);

} // namespace mxb_dlss
