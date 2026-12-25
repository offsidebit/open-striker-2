// Minimal OpenGL 3.3 core loader (functions fetched through SDL).
#pragma once
#define GL_SILENCE_DEPRECATION
#include <SDL.h>
#include <SDL_opengl.h>

// Windows links only the functions of OpenGL 1.1; elsewhere the system header declares this one too.
#define glActiveTexture vs2glActiveTexture

// OpenGL 4.5, unknown to the headers of older SDL2 releases.
#ifndef GL_ZERO_TO_ONE
#define GL_ZERO_TO_ONE 0x935F
typedef void(APIENTRYP PFNGLCLIPCONTROLPROC)(GLenum origin, GLenum depth);
#endif

namespace vs2gl {
#define VS2_GL_FUNCS(X)                                                                                               \
    X(PFNGLGENBUFFERSPROC, glGenBuffers)                                                                              \
    X(PFNGLBINDBUFFERPROC, glBindBuffer)                                                                              \
    X(PFNGLBUFFERDATAPROC, glBufferData) X(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays) X(                            \
        PFNGLBINDVERTEXARRAYPROC, glBindVertexArray) X(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer)           \
        X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray) X(PFNGLCREATESHADERPROC, glCreateShader) X(    \
            PFNGLSHADERSOURCEPROC, glShaderSource) X(PFNGLCOMPILESHADERPROC, glCompileShader)                         \
            X(PFNGLGETSHADERIVPROC, glGetShaderiv) X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog) X(                \
                PFNGLCREATEPROGRAMPROC, glCreateProgram) X(PFNGLATTACHSHADERPROC, glAttachShader)                     \
                X(PFNGLLINKPROGRAMPROC, glLinkProgram) X(PFNGLUSEPROGRAMPROC, glUseProgram) X(                        \
                    PFNGLGETPROGRAMIVPROC, glGetProgramiv) X(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog)         \
                    X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) X(PFNGLUNIFORM1IPROC, glUniform1i) X(        \
                        PFNGLUNIFORM1FPROC, glUniform1f) X(PFNGLUNIFORM2FPROC, glUniform2f) X(PFNGLUNIFORM4FPROC,     \
                                                                                              glUniform4f)            \
                        X(PFNGLUNIFORM3FPROC, glUniform3f) X(PFNGLBINDATTRIBLOCATIONPROC, glBindAttribLocation) X(    \
                            PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers) X(PFNGLBINDFRAMEBUFFERPROC,                  \
                                                                           glBindFramebuffer)                         \
                            X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D) X(                               \
                                PFNGLGENRENDERBUFFERSPROC, glGenRenderbuffers) X(PFNGLBINDRENDERBUFFERPROC,           \
                                                                                 glBindRenderbuffer)                  \
                                X(PFNGLRENDERBUFFERSTORAGEPROC, glRenderbufferStorage) X(                             \
                                    PFNGLFRAMEBUFFERRENDERBUFFERPROC, glFramebufferRenderbuffer)                      \
                                    X(PFNGLBLITFRAMEBUFFERPROC, glBlitFramebuffer) X(                                 \
                                        PFNGLACTIVETEXTUREPROC, glActiveTexture) X(PFNGLGENSAMPLERSPROC, glGenSamplers) \
                                        X(PFNGLSAMPLERPARAMETERIPROC, glSamplerParameteri)                            \
                                            X(PFNGLSAMPLERPARAMETERFPROC, glSamplerParameterf)                        \
                                                X(PFNGLBINDSAMPLERPROC, glBindSampler)                                \
                                                    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus)      \
                                                        X(PFNGLBLENDFUNCSEPARATEPROC, glBlendFuncSeparate)            \
                                                            X(PFNGLGENERATEMIPMAPPROC, glGenerateMipmap)              \
                                                                X(PFNGLBUFFERSUBDATAPROC, glBufferSubData)            \
                                                                    X(PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC,        \
                                                                      glRenderbufferStorageMultisample)

// Newer or optional functions: null when the driver has none.
#define VS2_GL_OPTIONAL(X)                                                                                            \
    X(PFNGLCLIPCONTROLPROC, glClipControl)                                                                            \
    X(PFNGLTEXSTORAGE2DPROC, glTexStorage2D)                                                                          \
    X(PFNGLGENQUERIESPROC, glGenQueries)                                                                              \
    X(PFNGLBEGINQUERYPROC, glBeginQuery)                                                                              \
    X(PFNGLENDQUERYPROC, glEndQuery)                                                                                  \
    X(PFNGLGETQUERYOBJECTUI64VPROC, glGetQueryObjectui64v)

#define VS2_DECL(T, N) extern T N;
VS2_GL_FUNCS(VS2_DECL)
VS2_GL_OPTIONAL(VS2_DECL)
#undef VS2_DECL
bool load(void* (*getProc)(const char*));

// Memory for `levels` sizes of the bound RGBA texture. glTexStorage2D is OpenGL 4.2: macOS stops at 4.1.
inline void texture_storage(int levels, int width, int height) {
    if (glTexStorage2D) {
        glTexStorage2D(GL_TEXTURE_2D, levels, GL_RGBA8, width, height);
        return;
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, levels - 1);
    for (int level = 0; level < levels; ++level) {
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        width = width > 1 ? width / 2 : 1;
        height = height > 1 ? height / 2 : 1;
    }
}
}  // namespace vs2gl
