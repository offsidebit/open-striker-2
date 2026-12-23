// Minimal OpenGL 3.3 core loader (functions fetched through SDL).
#pragma once
#include <GL/gl.h>
#include <GL/glext.h>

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
                                        PFNGLTEXSTORAGE2DPROC, glTexStorage2D) X(PFNGLGENSAMPLERSPROC, glGenSamplers) \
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
    X(PFNGLGENQUERIESPROC, glGenQueries)                                                                              \
    X(PFNGLBEGINQUERYPROC, glBeginQuery)                                                                              \
    X(PFNGLENDQUERYPROC, glEndQuery)                                                                                  \
    X(PFNGLGETQUERYOBJECTUI64VPROC, glGetQueryObjectui64v)

#define VS2_DECL(T, N) extern T N;
VS2_GL_FUNCS(VS2_DECL)
VS2_GL_OPTIONAL(VS2_DECL)
#undef VS2_DECL
bool load(void* (*getProc)(const char*));
}  // namespace vs2gl
