// What the OpenGL backend uses of OpenGL newer than 4.1, for macOS: Apple's headers end with 4.1. All of it belongs to
// the optional functions of gl_loader.h and their features (gl_device.cpp detect_features), which Apple's OpenGL does
// not have, so none of it is used at run time there. Values and types as in the Khronos registry (<GL/glcorearb.h>).
// Included by gl_loader.h after Apple's headers.
#pragma once

using GLDEBUGPROC = void (*)(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length,
                             const GLchar* message, const void* user);
using PFNGLCLIPCONTROLPROC = void (*)(GLenum origin, GLenum depth);
using PFNGLBUFFERSTORAGEPROC = void (*)(GLenum target, GLsizeiptr size, const void* data, GLbitfield flags);
using PFNGLDEBUGMESSAGECALLBACKPROC = void (*)(GLDEBUGPROC callback, const void* user);
using PFNGLDEBUGMESSAGECONTROLPROC = void (*)(GLenum source, GLenum type, GLenum severity, GLsizei count,
                                              const GLuint* ids, GLboolean enabled);
using PFNGLGETGRAPHICSRESETSTATUSPROC = GLenum (*)();

// ARB_clip_control (4.5)
constexpr GLenum GL_ZERO_TO_ONE = 0x935F;
// ARB_buffer_storage (4.4)
constexpr GLbitfield GL_MAP_PERSISTENT_BIT = 0x0040;
constexpr GLbitfield GL_MAP_COHERENT_BIT = 0x0080;
// KHR_debug (4.3)
constexpr GLenum GL_DEBUG_OUTPUT_SYNCHRONOUS = 0x8242;
constexpr GLenum GL_DEBUG_TYPE_ERROR = 0x824C;
constexpr GLenum GL_DEBUG_SEVERITY_NOTIFICATION = 0x826B;
constexpr GLenum GL_DEBUG_OUTPUT = 0x92E0;
// KHR_robustness (4.5)
constexpr GLenum GL_CONTEXT_LOST = 0x0507;
constexpr GLenum GL_GUILTY_CONTEXT_RESET = 0x8253;
constexpr GLenum GL_INNOCENT_CONTEXT_RESET = 0x8254;
