// Vulkan Memory Allocator implementation (header-only library compiled once; entry points come from volk).
#include <volk.h>

#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#define VMA_IMPLEMENTATION
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wnullability-completeness"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-function"
#endif
#if defined(__clang__) && !defined(_WIN32)
// (the placeholder class of VmaWin32Handle, without VMA_EXTERNAL_MEMORY_WIN32)
#pragma clang diagnostic ignored "-Wunused-private-field"
#endif
#include "vk_mem_alloc.h"
