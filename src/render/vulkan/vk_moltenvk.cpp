// macOS: Vulkan on Metal through MoltenVK (docs/RENDERER.md "macOS: MoltenVK"), which comes with the game: macOS has no
// Vulkan of its own, so there is no system library to load as on Windows and Linux.
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <dlfcn.h>

#include <cstdio>

#include "render.h"
#include "vk_internal.h"

namespace fzgx::render::vk {

// Gives volk the entry point of the Vulkan library. With a window it must be the library SDL loaded for it (SDL makes
// the window's surface with it); without one it is the same choice: SDL's hint (SDL_VULKAN_LIBRARY in the environment:
// the Vulkan SDK's loader, for the validation layer), else the game's MoltenVK.
bool load_moltenvk(bool headless) {
  if (!headless) {
    const SDL_FunctionPointer loaded = SDL_Vulkan_GetVkGetInstanceProcAddr();
    if (!loaded) {
      std::fprintf(stderr, "render: SDL has loaded no Vulkan library: %s\n", SDL_GetError());
      return false;
    }
    volkInitializeCustom(reinterpret_cast<PFN_vkGetInstanceProcAddr>(loaded));
    return true;
  }
  const char* path = SDL_GetHint(SDL_HINT_VULKAN_LIBRARY);
  void* library = dlopen(path && *path ? path : kMoltenVkLibrary, RTLD_NOW | RTLD_LOCAL);
  void* entry = library ? dlsym(library, "vkGetInstanceProcAddr") : nullptr;
  if (!entry) {
    std::fprintf(stderr, "render: no Vulkan library: %s\n", dlerror());
    return false;
  }
  volkInitializeCustom(reinterpret_cast<PFN_vkGetInstanceProcAddr>(entry));
  return true;
}

}  // namespace fzgx::render::vk
