// OpenGL function loader of the OpenGL backend: one function pointer for exactly every GL function the backend calls,
// loaded through SDL_GL_GetProcAddress once the context is current (no other loader library). Types and constants come
// from the Khronos header <GL/glcorearb.h> (macOS: <OpenGL/gl3.h> plus gl_apple.h).
//
// The pointers are process-wide: the contexts of the backend (the main one and the one shared with it for other
// threads, gl_internal.h) are created by the same driver, whose entry points are the same for both (WGL requires the
// same pixel format, which they share through the window).
#pragma once

#if defined(__APPLE__)
#define GL_SILENCE_DEPRECATION 1
#include <OpenGL/gl3.h>
#include <OpenGL/gl3ext.h>

#include "gl_apple.h"
#else
#include <GL/glcorearb.h>
#endif

namespace fzgx::render::gl {

// X(type, name): every function of OpenGL 4.1 core the backend calls (required)
#define FZGX_GL_FUNCTIONS(X)                                     \
  X(PFNGLGETERRORPROC, glGetError)                               \
  X(PFNGLGETINTEGERVPROC, glGetIntegerv)                         \
  X(PFNGLGETFLOATVPROC, glGetFloatv)                             \
  X(PFNGLGETSTRINGPROC, glGetString)                             \
  X(PFNGLGETSTRINGIPROC, glGetStringi)                           \
  X(PFNGLENABLEPROC, glEnable)                                   \
  X(PFNGLDISABLEPROC, glDisable)                                 \
  X(PFNGLVIEWPORTINDEXEDFPROC, glViewportIndexedf)               \
  X(PFNGLVIEWPORTPROC, glViewport)                               \
  X(PFNGLSCISSORPROC, glScissor)                                 \
  X(PFNGLCLEARPROC, glClear)                                     \
  X(PFNGLCLEARCOLORPROC, glClearColor)                           \
  X(PFNGLCLEARDEPTHPROC, glClearDepth)                           \
  X(PFNGLCOLORMASKPROC, glColorMask)                             \
  X(PFNGLDEPTHMASKPROC, glDepthMask)                             \
  X(PFNGLDEPTHFUNCPROC, glDepthFunc)                             \
  X(PFNGLDEPTHRANGEPROC, glDepthRange)                           \
  X(PFNGLCULLFACEPROC, glCullFace)                               \
  X(PFNGLFRONTFACEPROC, glFrontFace)                             \
  X(PFNGLLOGICOPPROC, glLogicOp)                                 \
  X(PFNGLLINEWIDTHPROC, glLineWidth)                             \
  X(PFNGLPIXELSTOREIPROC, glPixelStorei)                         \
  X(PFNGLREADPIXELSPROC, glReadPixels)                           \
  X(PFNGLREADBUFFERPROC, glReadBuffer)                           \
  X(PFNGLFLUSHPROC, glFlush)                                     \
  X(PFNGLFINISHPROC, glFinish)                                   \
  X(PFNGLGENTEXTURESPROC, glGenTextures)                         \
  X(PFNGLDELETETEXTURESPROC, glDeleteTextures)                   \
  X(PFNGLBINDTEXTUREPROC, glBindTexture)                         \
  X(PFNGLACTIVETEXTUREPROC, glActiveTexture)                     \
  X(PFNGLTEXIMAGE2DPROC, glTexImage2D)                           \
  X(PFNGLTEXSUBIMAGE2DPROC, glTexSubImage2D)                     \
  X(PFNGLTEXPARAMETERIPROC, glTexParameteri)                     \
  X(PFNGLDRAWARRAYSPROC, glDrawArrays)                           \
  X(PFNGLDRAWELEMENTSBASEVERTEXPROC, glDrawElementsBaseVertex)   \
  X(PFNGLBLENDFUNCSEPARATEPROC, glBlendFuncSeparate)             \
  X(PFNGLBLENDEQUATIONSEPARATEPROC, glBlendEquationSeparate)     \
  X(PFNGLBLENDCOLORPROC, glBlendColor)                           \
  X(PFNGLGENBUFFERSPROC, glGenBuffers)                           \
  X(PFNGLDELETEBUFFERSPROC, glDeleteBuffers)                     \
  X(PFNGLBINDBUFFERPROC, glBindBuffer)                           \
  X(PFNGLBUFFERDATAPROC, glBufferData)                           \
  X(PFNGLBUFFERSUBDATAPROC, glBufferSubData)                     \
  X(PFNGLMAPBUFFERRANGEPROC, glMapBufferRange)                   \
  X(PFNGLUNMAPBUFFERPROC, glUnmapBuffer)                         \
  X(PFNGLFLUSHMAPPEDBUFFERRANGEPROC, glFlushMappedBufferRange)   \
  X(PFNGLBINDBUFFERRANGEPROC, glBindBufferRange)                 \
  X(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays)                 \
  X(PFNGLDELETEVERTEXARRAYSPROC, glDeleteVertexArrays)           \
  X(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray)                 \
  X(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer)         \
  X(PFNGLVERTEXATTRIBIPOINTERPROC, glVertexAttribIPointer)       \
  X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray) \
  X(PFNGLCREATESHADERPROC, glCreateShader)                       \
  X(PFNGLSHADERSOURCEPROC, glShaderSource)                       \
  X(PFNGLCOMPILESHADERPROC, glCompileShader)                     \
  X(PFNGLGETSHADERIVPROC, glGetShaderiv)                         \
  X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog)               \
  X(PFNGLDELETESHADERPROC, glDeleteShader)                       \
  X(PFNGLCREATEPROGRAMPROC, glCreateProgram)                     \
  X(PFNGLATTACHSHADERPROC, glAttachShader)                       \
  X(PFNGLLINKPROGRAMPROC, glLinkProgram)                         \
  X(PFNGLGETPROGRAMIVPROC, glGetProgramiv)                       \
  X(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog)             \
  X(PFNGLDELETEPROGRAMPROC, glDeleteProgram)                     \
  X(PFNGLUSEPROGRAMPROC, glUseProgram)                           \
  X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation)           \
  X(PFNGLGETUNIFORMBLOCKINDEXPROC, glGetUniformBlockIndex)       \
  X(PFNGLUNIFORMBLOCKBINDINGPROC, glUniformBlockBinding)         \
  X(PFNGLPROGRAMUNIFORM1IVPROC, glProgramUniform1iv)             \
  X(PFNGLPROGRAMUNIFORM1FPROC, glProgramUniform1f)               \
  X(PFNGLPROGRAMUNIFORM4FVPROC, glProgramUniform4fv)             \
  X(PFNGLPROGRAMUNIFORM4UIVPROC, glProgramUniform4uiv)           \
  X(PFNGLUNIFORMMATRIX4FVPROC, glUniformMatrix4fv)               \
  X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers)                 \
  X(PFNGLDELETEFRAMEBUFFERSPROC, glDeleteFramebuffers)           \
  X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer)                 \
  X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D)       \
  X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus)   \
  X(PFNGLBLITFRAMEBUFFERPROC, glBlitFramebuffer)                 \
  X(PFNGLGENRENDERBUFFERSPROC, glGenRenderbuffers)               \
  X(PFNGLDELETERENDERBUFFERSPROC, glDeleteRenderbuffers)         \
  X(PFNGLBINDRENDERBUFFERPROC, glBindRenderbuffer)               \
  X(PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC, glRenderbufferStorageMultisample) \
  X(PFNGLFRAMEBUFFERRENDERBUFFERPROC, glFramebufferRenderbuffer) \
  X(PFNGLMINSAMPLESHADINGPROC, glMinSampleShading)               \
  X(PFNGLGENSAMPLERSPROC, glGenSamplers)                         \
  X(PFNGLDELETESAMPLERSPROC, glDeleteSamplers)                   \
  X(PFNGLBINDSAMPLERPROC, glBindSampler)                         \
  X(PFNGLSAMPLERPARAMETERIPROC, glSamplerParameteri)             \
  X(PFNGLSAMPLERPARAMETERFPROC, glSamplerParameterf)             \
  X(PFNGLFENCESYNCPROC, glFenceSync)                             \
  X(PFNGLCLIENTWAITSYNCPROC, glClientWaitSync)                   \
  X(PFNGLWAITSYNCPROC, glWaitSync)                               \
  X(PFNGLDELETESYNCPROC, glDeleteSync)                           \
  X(PFNGLGENQUERIESPROC, glGenQueries)                           \
  X(PFNGLDELETEQUERIESPROC, glDeleteQueries)                     \
  X(PFNGLQUERYCOUNTERPROC, glQueryCounter)                       \
  X(PFNGLGETQUERYOBJECTIVPROC, glGetQueryObjectiv)               \
  X(PFNGLGETQUERYOBJECTUI64VPROC, glGetQueryObjectui64v)

// optional functions (newer versions / extensions; null when the driver lacks them or FZGX_GL_PLAIN41=1)
#define FZGX_GL_OPTIONAL_FUNCTIONS(X)                      \
  X(PFNGLCLIPCONTROLPROC, glClipControl)                   \
  X(PFNGLBUFFERSTORAGEPROC, glBufferStorage)               \
  X(PFNGLTEXSTORAGE2DPROC, glTexStorage2D)                 \
  X(PFNGLDEBUGMESSAGECALLBACKPROC, glDebugMessageCallback) \
  X(PFNGLDEBUGMESSAGECONTROLPROC, glDebugMessageControl)   \
  X(PFNGLGETGRAPHICSRESETSTATUSPROC, glGetGraphicsResetStatus)

#define FZGX_GL_DECLARE(type, name) extern type name;
FZGX_GL_FUNCTIONS(FZGX_GL_DECLARE)
FZGX_GL_OPTIONAL_FUNCTIONS(FZGX_GL_DECLARE)
#undef FZGX_GL_DECLARE

// Loads every function (the context must be current). False (with a message on stderr naming the first missing
// function) if a required one is missing. The optional ones stay null when their extension / version is absent.
bool load_functions();

}  // namespace fzgx::render::gl
