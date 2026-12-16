// OpenGL function loader (gl_loader.h).
#include "gl_loader.h"

#include <SDL3/SDL_video.h>

#include <cstdio>

namespace fzgx::render::gl {

#define FZGX_GL_DEFINE(type, name) type name = nullptr;
FZGX_GL_FUNCTIONS(FZGX_GL_DEFINE)
FZGX_GL_OPTIONAL_FUNCTIONS(FZGX_GL_DEFINE)
#undef FZGX_GL_DEFINE

bool load_functions() {
  bool ok = true;
#define FZGX_GL_LOAD(type, name)                                                                    \
  name = reinterpret_cast<type>(SDL_GL_GetProcAddress(#name));                                      \
  if (!name && ok) {                                                                                \
    std::fprintf(stderr, "render: OpenGL: the driver has no %s (OpenGL 4.1 core needed)\n", #name); \
    ok = false;                                                                                     \
  }
  FZGX_GL_FUNCTIONS(FZGX_GL_LOAD)
#undef FZGX_GL_LOAD
#define FZGX_GL_LOAD_OPTIONAL(type, name) name = reinterpret_cast<type>(SDL_GL_GetProcAddress(#name));
  FZGX_GL_OPTIONAL_FUNCTIONS(FZGX_GL_LOAD_OPTIONAL)
#undef FZGX_GL_LOAD_OPTIONAL
  if (!glGetGraphicsResetStatus)  // (ARB_robustness names it with a suffix; 4.5 and KHR_robustness without)
    glGetGraphicsResetStatus =
        reinterpret_cast<PFNGLGETGRAPHICSRESETSTATUSPROC>(SDL_GL_GetProcAddress("glGetGraphicsResetStatusARB"));
  return ok;
}

}  // namespace fzgx::render::gl
