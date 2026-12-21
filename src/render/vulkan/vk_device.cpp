// Vulkan backend: instance, device, memory, frame contexts, swapchain, presentation and readback.
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "stall_marker.h"
#include "vk_internal.h"

namespace fzgx::render::vk {

// The stall catcher's markers (stall_marker.h, docs/DIAGNOSTICS.md "Stalls") are around the calls below that can
// wait: fence waits, submissions, the swapchain, memory allocations.

namespace {

// Why the swapchain is made again (create_swapchain logs it): set where this file and vk_interp.cpp find it out of
// date (note_swapchain_rebuild); without a note the window's size changed or the vsync setting did (vk_internal.h
// on_window_resized / set_vsync).
const char* g_rebuild_reason = nullptr;
bool g_minimized_swapchain = false;  // the last try found a zero window size (minimized): the next one is a restore

VKAPI_ATTR VkBool32 VKAPI_CALL debug_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT,
                                        const VkDebugUtilsMessengerCallbackDataEXT* d, void*) {
  std::fprintf(stderr, "[vulkan %s] %s\n", (sev & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) ? "error" : "warning",
               d->pMessage);
  return VK_FALSE;
}

bool has_ext(const std::vector<VkExtensionProperties>& v, const char* name) {
  for (const auto& e : v)
    if (!std::strcmp(e.extensionName, name)) return true;
  return false;
}

#ifdef __APPLE__
// Vulkan on Metal is a "portability" implementation: the Vulkan loader lists it only to a program that asks for such
// ones, and a device that has this extension must be made with it.
constexpr char kPortabilitySubset[] = "VK_KHR_portability_subset";

bool instance_has_portability_enumeration() {
  uint32_t n = 0;
  vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
  std::vector<VkExtensionProperties> ext(n);
  vkEnumerateInstanceExtensionProperties(nullptr, &n, ext.data());
  return has_ext(ext, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
}

bool device_is_portability_subset(VkPhysicalDevice device) {
  uint32_t n = 0;
  vkEnumerateDeviceExtensionProperties(device, nullptr, &n, nullptr);
  std::vector<VkExtensionProperties> ext(n);
  vkEnumerateDeviceExtensionProperties(device, nullptr, &n, ext.data());
  return has_ext(ext, kPortabilitySubset);
}
#endif

}  // namespace

#define VK_CHECK(expr)                                                                         \
  do {                                                                                         \
    const VkResult r_ = (expr);                                                                \
    if (r_ != VK_SUCCESS) {                                                                    \
      std::fprintf(stderr, "render: Vulkan error %d at %s:%d (%s)\n", (int)r_, __FILE__, __LINE__, #expr); \
      return false;                                                                            \
    }                                                                                          \
  } while (0)

// ---- instance / device ------------------------------------------------------------------------------

bool VulkanBackend::create_instance() {
#ifdef __APPLE__
  if (!load_moltenvk(headless_)) return false;
#else
  VK_CHECK(volkInitialize());
#endif
  std::vector<const char*> layers, exts;
  if (cfg_.validation) {
    uint32_t n = 0;
    vkEnumerateInstanceLayerProperties(&n, nullptr);
    std::vector<VkLayerProperties> lp(n);
    vkEnumerateInstanceLayerProperties(&n, lp.data());
    bool have = false;
    for (auto& l : lp) have = have || !std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation");
    if (have) {
      layers.push_back("VK_LAYER_KHRONOS_validation");
      exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    } else {
      std::fprintf(stderr, "render: validation layer requested but not installed\n");
      cfg_.validation = false;
    }
  }
  if (!headless_) {
    Uint32 n = 0;
    const char* const* e = SDL_Vulkan_GetInstanceExtensions(&n);
    if (!e) {
      std::fprintf(stderr, "render: SDL has no Vulkan support: %s\n", SDL_GetError());
      return false;
    }
    for (Uint32 i = 0; i < n; i++) exts.push_back(e[i]);
  }
  VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  ai.pApplicationName = "fzgx";
  ai.apiVersion = VK_API_VERSION_1_3;
  VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
#ifdef __APPLE__
  if (instance_has_portability_enumeration()) {
    exts.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    ci.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
  }
#endif
  ci.pApplicationInfo = &ai;
  ci.enabledLayerCount = (uint32_t)layers.size();
  ci.ppEnabledLayerNames = layers.data();
  ci.enabledExtensionCount = (uint32_t)exts.size();
  ci.ppEnabledExtensionNames = exts.data();
  VK_CHECK(vkCreateInstance(&ci, nullptr, &inst_));
  volkLoadInstance(inst_);
  if (cfg_.validation) {
    VkDebugUtilsMessengerCreateInfoEXT mi{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
    mi.pfnUserCallback = debug_cb;
    vkCreateDebugUtilsMessengerEXT(inst_, &mi, nullptr, &dbg_);
  }
  if (!headless_ && !SDL_Vulkan_CreateSurface(win_, inst_, nullptr, &surf_)) {
    std::fprintf(stderr, "render: surface creation failed: %s\n", SDL_GetError());
    return false;
  }
  return true;
}

bool VulkanBackend::pick_device() {
  uint32_t n = 0;
  vkEnumeratePhysicalDevices(inst_, &n, nullptr);
  std::vector<VkPhysicalDevice> devs(n);
  vkEnumeratePhysicalDevices(inst_, &n, devs.data());
  int forced = -1;
  if (const char* e = std::getenv("FZGX_VK_DEVICE")) forced = std::atoi(e);
  int best = -1, best_score = -1;
  for (uint32_t i = 0; i < n; i++) {
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(devs[i], &p);
    if (p.apiVersion < VK_API_VERSION_1_3) continue;
    uint32_t ne = 0;
    vkEnumerateDeviceExtensionProperties(devs[i], nullptr, &ne, nullptr);
    std::vector<VkExtensionProperties> ext(ne);
    vkEnumerateDeviceExtensionProperties(devs[i], nullptr, &ne, ext.data());
    if (!has_ext(ext, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME)) continue;
    if (!headless_ && !has_ext(ext, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) continue;
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &f13;
    vkGetPhysicalDeviceFeatures2(devs[i], &f2);
    if (!f13.dynamicRendering || !f13.synchronization2 || !f13.shaderDemoteToHelperInvocation) continue;
    uint32_t nq = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &nq, nullptr);
    std::vector<VkQueueFamilyProperties> qp(nq);
    vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &nq, qp.data());
    int q = -1;
    for (uint32_t k = 0; k < nq && q < 0; k++) {
      if (!(qp[k].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
      if (!headless_) {
        VkBool32 sup = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(devs[i], k, surf_, &sup);
        if (!sup) continue;
      }
      q = (int)k;
    }
    if (q < 0) continue;
    int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1);
    if ((int)i == forced) score = 100;
    if (score > best_score) {
      best_score = score, best = (int)i, qfam_ = (uint32_t)q;
      timestamps_ = qp[q].timestampValidBits > 0;
    }
  }
  if (best < 0) {
    std::fprintf(stderr, "render: no Vulkan 1.3 device with dynamic rendering and push descriptors\n");
    return false;
  }
  phys_ = devs[best];
  vkGetPhysicalDeviceProperties(phys_, &props_);
  vkGetPhysicalDeviceFeatures(phys_, &feats_);
  // development (docs/SETTINGS.md): FZGX_VK_NO_DUAL_SRC=1 acts as a GPU without the dualSrcBlend feature (the device
  // is made without it), so the fallback of constant destination alpha (vk_pipelines.cpp make_gx_pipeline) can be
  // tested on any GPU
  const char* no_dual = std::getenv("FZGX_VK_NO_DUAL_SRC");
  if (no_dual && no_dual[0] && no_dual[0] != '0') feats_.dualSrcBlend = VK_FALSE;
  if (!feats_.dualSrcBlend)
    std::fprintf(stderr, "render: no dual-source blending%s: constant destination alpha is approximated (the TEV's "
                         "alpha times the constant; docs/RENDERER.md)\n",
                 no_dual && no_dual[0] && no_dual[0] != '0' ? " (FZGX_VK_NO_DUAL_SRC)" : "");
  ts_period_ns_ = props_.limits.timestampPeriod;
  if (std::getenv("FZGX_VK_VERBOSE")) std::fprintf(stderr, "render: Vulkan device %s\n", props_.deviceName);
  return true;
}

bool VulkanBackend::create_device() {
  float prio = 1.0f;
  VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  qci.queueFamilyIndex = qfam_;
  qci.queueCount = 1;
  qci.pQueuePriorities = &prio;
  VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
  f13.dynamicRendering = VK_TRUE;
  f13.synchronization2 = VK_TRUE;
  f13.shaderDemoteToHelperInvocation = VK_TRUE;  // glslc maps `discard` to demote for Vulkan 1.3
  VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
  f2.pNext = &f13;
  f2.features.samplerAnisotropy = feats_.samplerAnisotropy;
  f2.features.wideLines = feats_.wideLines;
  f2.features.largePoints = feats_.largePoints;
  f2.features.logicOp = feats_.logicOp;
  f2.features.dualSrcBlend = feats_.dualSrcBlend;  // constant destination alpha (vk_pipelines.cpp, 0.8.1)
  f2.features.sampleRateShading = feats_.sampleRateShading;  // supersampling (edge smoothing, vk_msaa.cpp)
  f2.features.shaderSampledImageArrayDynamicIndexing = feats_.shaderSampledImageArrayDynamicIndexing;
  std::vector<const char*> exts = {VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME};
  if (!headless_) exts.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
#ifdef __APPLE__
  if (device_is_portability_subset(phys_)) exts.push_back(kPortabilitySubset);
#endif
  VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  dci.pNext = &f2;
  dci.queueCreateInfoCount = 1;
  dci.pQueueCreateInfos = &qci;
  dci.enabledExtensionCount = (uint32_t)exts.size();
  dci.ppEnabledExtensionNames = exts.data();
  VK_CHECK(vkCreateDevice(phys_, &dci, nullptr, &dev_));
  volkLoadDevice(dev_);
  vkGetDeviceQueue(dev_, qfam_, 0, &queue_);

  VmaVulkanFunctions vf{};
  vf.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
  vf.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
  VmaAllocatorCreateInfo aci{};
  aci.physicalDevice = phys_;
  aci.device = dev_;
  aci.instance = inst_;
  aci.vulkanApiVersion = VK_API_VERSION_1_3;
  aci.pVulkanFunctions = &vf;
  VK_CHECK(vmaCreateAllocator(&aci, &vma_));

  VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  pi.queueFamilyIndex = qfam_;
  VK_CHECK(vkCreateCommandPool(dev_, &pi, nullptr, &pool_));
  return true;
}

// ---- memory -------------------------------------------------------------------------------------------

Buffer VulkanBackend::make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, bool readback) {
  Buffer b;
  VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  bi.size = size;
  bi.usage = usage;
  VmaAllocationCreateInfo ai{};
  ai.usage = VMA_MEMORY_USAGE_AUTO;
  ai.flags = (readback ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT) |
             VMA_ALLOCATION_CREATE_MAPPED_BIT;
  VmaAllocationInfo info{};
  const stall::Block blocked("vk buffer allocation (VMA)");
  if (vmaCreateBuffer(vma_, &bi, &ai, &b.buf, &b.alloc, &info) != VK_SUCCESS) {
    std::fprintf(stderr, "render: buffer allocation of %llu bytes failed\n", (unsigned long long)size);
    return Buffer{};
  }
  b.map = static_cast<uint8_t*>(info.pMappedData);
  b.size = size;
  return b;
}

void VulkanBackend::destroy_buffer(Buffer& b) {
  if (b.buf) vmaDestroyBuffer(vma_, b.buf, b.alloc);
  b = Buffer{};
}

Image VulkanBackend::make_image(uint32_t w, uint32_t h, uint32_t levels, VkFormat fmt, VkImageUsageFlags usage,
                                VkImageAspectFlags aspect, uint32_t samples) {
  Image i;
  VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  ci.imageType = VK_IMAGE_TYPE_2D;
  ci.format = fmt;
  ci.extent = {std::max(1u, w), std::max(1u, h), 1};
  ci.mipLevels = levels;
  ci.arrayLayers = 1;
  ci.samples = (VkSampleCountFlagBits)samples;  // (more than 1: the EFB of edge smoothing, vk_msaa.cpp)
  ci.tiling = VK_IMAGE_TILING_OPTIMAL;
  ci.usage = usage;
  ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  VmaAllocationCreateInfo ai{};
  ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  const stall::Block blocked("vk image allocation (VMA: textures, EFB copies)");
  if (vmaCreateImage(vma_, &ci, &ai, &i.img, &i.alloc, nullptr) != VK_SUCCESS) {
    std::fprintf(stderr, "render: image allocation %ux%u failed\n", w, h);
    return Image{};
  }
  VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  vi.image = i.img;
  vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
  vi.format = fmt;
  vi.subresourceRange = {aspect, 0, levels, 0, 1};
  vkCreateImageView(dev_, &vi, nullptr, &i.view);
  i.fmt = fmt;
  i.w = std::max(1u, w), i.h = std::max(1u, h), i.levels = levels;
  i.aspect = aspect;
  i.samples = samples;
  return i;
}

void VulkanBackend::destroy_image(Image& i) {
  if (i.view) vkDestroyImageView(dev_, i.view, nullptr);
  if (i.img) vmaDestroyImage(vma_, i.img, i.alloc);
  i = Image{};
}

void VulkanBackend::destroy_later(Image& i) {
  if (i.img) fr().dead_images.push_back(i);
  i = Image{};
}

void VulkanBackend::barrier(VkCommandBuffer c, Image& i, VkImageLayout to) {
  if (i.layout == to) return;
  VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
  b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
  b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
  b.oldLayout = i.layout;
  b.newLayout = to;
  b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.image = i.img;
  b.subresourceRange = {i.aspect, 0, VK_REMAINING_MIP_LEVELS, 0, 1};
  VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dep.imageMemoryBarrierCount = 1;
  dep.pImageMemoryBarriers = &b;
  vkCmdPipelineBarrier2(c, &dep);
  i.layout = to;
}

VkDeviceSize VulkanBackend::ring_alloc(Buffer& b, VkDeviceSize size, VkDeviceSize align) {
  const VkDeviceSize off = (b.head + align - 1) / align * align;
  if (off + size > b.size) return ~0ull;
  b.head = off + size;
  return off;
}

// ---- frames -------------------------------------------------------------------------------------------

bool VulkanBackend::create_frames() {
  for (Frame& f : frames_) {
    VkCommandBuffer cbs[2];
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = pool_;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 2;
    VK_CHECK(vkAllocateCommandBuffers(dev_, &ai, cbs));
    f.cmd = cbs[0];
    f.up = cbs[1];
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK_CHECK(vkCreateFence(dev_, &fi, nullptr, &f.fence));
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VK_CHECK(vkCreateSemaphore(dev_, &si, nullptr, &f.acquire));
    if (timestamps_) {
      VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
      qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
      qi.queryCount = 2;
      if (vkCreateQueryPool(dev_, &qi, nullptr, &f.queries) != VK_SUCCESS) f.queries = VK_NULL_HANDLE;
    }
    f.vring = make_buffer(32u << 20, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    f.uring = make_buffer(8u << 20, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    f.sring = make_buffer(32u << 20, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    if (!f.vring.buf || !f.uring.buf || !f.sring.buf) return false;
  }
  cur_ = 0;
  return true;
}

VkCommandBuffer VulkanBackend::cmd() {
  Frame& f = fr();
  if (!f.cmd_open) {
    vkResetCommandBuffer(f.cmd, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f.cmd, &bi);
    f.cmd_open = true;
    invalidate_state();
    if (f.queries && timing_enabled()) {
      vkCmdResetQueryPool(f.cmd, f.queries, 0, 2);
      vkCmdWriteTimestamp2(f.cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, f.queries, 0);
      f.query_open = true;
    }
  }
  return f.cmd;
}

VkCommandBuffer VulkanBackend::up_cmd() {
  Frame& f = fr();
  if (!f.up_open) {
    vkResetCommandBuffer(f.up, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f.up, &bi);
    f.up_open = true;
  }
  return f.up;
}

void VulkanBackend::collect_gpu_time(Frame& f) {
  if (!f.query_written) return;
  f.query_written = false;
  uint64_t t[2] = {0, 0};
  if (vkGetQueryPoolResults(dev_, f.queries, 0, 2, sizeof t, t, sizeof t[0], VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) return;
  Timing& tm = timing_mut();
  tm.gpu_ns += (uint64_t)((double)(t[1] - t[0]) * ts_period_ns_);
  tm.gpu_submits++;
}

void VulkanBackend::begin_frame() {
  Frame& f = fr();
  if (f.in_flight) {
    const stall::Block blocked("vk fence wait (the GPU still draws an older frame)");
    if (vkWaitForFences(dev_, 1, &f.fence, VK_TRUE, ~0ull) == VK_ERROR_DEVICE_LOST && !reported_device_lost_) {
      reported_device_lost_ = true;
      std::fprintf(stderr, "render: error: the GPU device was lost (driver crash or reset); the picture stops\n");
    }
    vkResetFences(dev_, 1, &f.fence);
    f.in_flight = false;
    collect_gpu_time(f);
    collect_thumbnail(f);
  }
  f.vring.head = f.uring.head = f.sring.head = 0;
  for (Image& i : f.dead_images) destroy_image(i);
  f.dead_images.clear();
  for (Buffer& b : f.dead_buffers) destroy_buffer(b);
  f.dead_buffers.clear();
  for (VkSampler smp : f.dead_samplers) vkDestroySampler(dev_, smp, nullptr);
  f.dead_samplers.clear();
  invalidate_state();
  vu_off_ = pu_off_ = ~0ull;  // the uniform ring was recycled
}

void VulkanBackend::end_frame(bool wait, VkSemaphore wait_sem, VkSemaphore signal_sem) {
  end_rendering();
  Frame& f = fr();
  if (!f.cmd_open && !f.up_open && !wait_sem && !signal_sem) return;
  VkCommandBuffer cbs[2];
  uint32_t n = 0;
  if (f.up_open) {
    vkEndCommandBuffer(f.up);
    cbs[n++] = f.up;
    f.up_open = false;
  }
  if (f.cmd_open) {
    if (f.query_open) {
      vkCmdWriteTimestamp2(f.cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, f.queries, 1);
      f.query_open = false;
      f.query_written = true;
    }
    vkEndCommandBuffer(f.cmd);
    cbs[n++] = f.cmd;
    f.cmd_open = false;
  }
  VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  si.commandBufferCount = n;
  si.pCommandBuffers = cbs;
  const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  if (wait_sem) {
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &wait_sem;
    si.pWaitDstStageMask = &stage;
  }
  if (signal_sem) {
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &signal_sem;
  }
  VkResult submitted;
  {
    const stall::Block blocked("vk queue submit");
    submitted = vkQueueSubmit(queue_, 1, &si, f.fence);
  }
  if (const VkResult r = submitted; r != VK_SUCCESS) {
    std::fprintf(stderr, "render: vkQueueSubmit failed (VkResult %d%s)\n", (int)r,
                 r == VK_ERROR_DEVICE_LOST ? ": the GPU device was lost" : "");
  }
  f.in_flight = true;
  if (wait) {
    const stall::Block blocked("vk fence wait (until the GPU finished this frame)");
    vkWaitForFences(dev_, 1, &f.fence, VK_TRUE, ~0ull);
    vkResetFences(dev_, 1, &f.fence);
    f.in_flight = false;
    collect_gpu_time(f);
    collect_thumbnail(f);
  }
  cur_ = (cur_ + 1) % kFrames;
  begin_frame();
}

// ---- EFB ------------------------------------------------------------------------------------------------

bool VulkanBackend::create_efb() {
  efb_gen_++;
  const uint32_t w = kEfbW * scale_x_, h = kEfbH * scale_y_;
  efb_color_ = make_image(w, h, 1, VK_FORMAT_R8G8B8A8_UNORM,
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                              VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT);
  efb_depth_ = make_image(w, h, 1, VK_FORMAT_D32_SFLOAT,
                          VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                              VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                          VK_IMAGE_ASPECT_DEPTH_BIT);
  if (!efb_color_.img || !efb_depth_.img) return false;
  VkCommandBuffer c = cmd();
  barrier(c, efb_color_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  barrier(c, efb_depth_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  VkClearColorValue cc{};
  cc.float32[3] = 1.0f;
  const VkImageSubresourceRange cr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdClearColorImage(c, efb_color_.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc, 1, &cr);
  const VkClearDepthStencilValue dc{1.0f, 0};
  const VkImageSubresourceRange dr{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
  vkCmdClearDepthStencilImage(c, efb_depth_.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &dc, 1, &dr);
  return create_efb_ms();  // edge smoothing: the multisampled images draws render into (vk_msaa.cpp)
}

void VulkanBackend::destroy_efb() {
  destroy_later(efb_color_);
  destroy_later(efb_depth_);
  destroy_later(efb_ms_color_);
  destroy_later(efb_ms_depth_);
}

bool VulkanBackend::set_scale(int scale_x, int scale_y) {
  scale_y = std::clamp(scale_y, 1, 8);
  scale_x = std::clamp(scale_x, scale_y, kMaxScaleX);
  while (scale_x > scale_y && kEfbW * (uint32_t)scale_x > props_.limits.maxImageDimension2D) scale_x--;
  const bool same_samples = samples_req_ == samples_ && shading_req_ == sample_shading_;  // (set_samples)
  if (scale_x == scale_x_ && scale_y == scale_y_ && efb_color_.img && same_samples) return true;
  end_frame(true);
  destroy_efb();
  free_replay_target();  // (vk_interp.cpp: the second EFB of the old size and samples; a replay makes a new one)
  scale_x_ = scale_x;
  scale_y_ = scale_y;
  samples_ = samples_req_;
  sample_shading_ = shading_req_;
  use_sample_mode(sample_mode(samples_, sample_shading_));  // (vk_pipelines.cpp: the draws' pipelines)
  return create_efb_or_off();  // (vk_msaa.cpp: without edge smoothing when its images cannot be made)
}

float VulkanBackend::shown_aspect() const {
  auto it = have_display_ ? displays_.find(presented_ && shown_ ? shown_ : last_display_) : displays_.end();
  return it != displays_.end() && it->second.shown_at > 0.0f ? it->second.shown_at : display_aspect_;
}

// ---- lifecycle ---------------------------------------------------------------------------------------------

bool VulkanBackend::init(SDL_Window* window, const Config& config) {
  cfg_ = config;
  headless_ = config.headless || !window;
  win_ = headless_ ? nullptr : window;
  scale_y_ = config.internal_scale;
  if (scale_y_ <= 0) {
    int pw = 0, ph = 480;
    if (win_) SDL_GetWindowSizeInPixels(win_, &pw, &ph);
    scale_y_ = (ph + 479) / 480;
  }
  scale_y_ = std::clamp(scale_y_, 1, 8);
  scale_x_ = efb_scale_x(scale_y_, config.wide_aspect);
  if (!create_instance() || !pick_device() || !create_device() || !create_frames()) return false;
  while (scale_x_ > scale_y_ && kEfbW * (uint32_t)scale_x_ > props_.limits.maxImageDimension2D) scale_x_--;
  set_samples(config.msaa_samples, config.sample_shading);  // edge smoothing (vk_msaa.cpp): the EFB's samples
  samples_ = samples_req_;
  sample_shading_ = shading_req_;
  begin_frame();
  if (!create_efb_or_off() || !create_pipeline_objects()) return false;  // (vk_msaa.cpp)
  white_ = make_image(1, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT);
  {
    VkCommandBuffer c = cmd();
    barrier(c, white_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearColorValue wc{};
    wc.float32[0] = wc.float32[1] = wc.float32[2] = wc.float32[3] = 1.0f;
    const VkImageSubresourceRange rr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(c, white_.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &wc, 1, &rr);
    barrier(c, white_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  }
  end_frame(true);
  if (!headless_) create_swapchain();  // may fail while minimised; retried at present
  return true;
}

void VulkanBackend::shutdown() {
  if (!dev_) {
    if (inst_) {
      if (surf_) vkDestroySurfaceKHR(inst_, surf_, nullptr);
      if (dbg_) vkDestroyDebugUtilsMessengerEXT(inst_, dbg_, nullptr);
      vkDestroyInstance(inst_, nullptr);
      inst_ = VK_NULL_HANDLE;
    }
    return;
  }
  vkDeviceWaitIdle(dev_);
  overlay_shutdown();
  for (Frame& f : frames_) {
    f.in_flight = false;
    for (Image& i : f.dead_images) destroy_image(i);
    f.dead_images.clear();
    for (Buffer& b : f.dead_buffers) destroy_buffer(b);
    f.dead_buffers.clear();
    for (VkSampler smp : f.dead_samplers) vkDestroySampler(dev_, smp, nullptr);
    f.dead_samplers.clear();
    destroy_buffer(f.vring);
    destroy_buffer(f.uring);
    destroy_buffer(f.sring);
    if (f.fence) vkDestroyFence(dev_, f.fence, nullptr);
    if (f.acquire) vkDestroySemaphore(dev_, f.acquire, nullptr);
    if (f.queries) vkDestroyQueryPool(dev_, f.queries, nullptr);
    destroy_buffer(f.thumb_buf);
    f = Frame{};
  }
  for (Image& i : textures_) destroy_image(i);
  textures_.clear();
  free_ids_.clear();
  for (auto& [k, i] : displays_) destroy_image(i);
  displays_.clear();
  destroy_image(efb_color_);
  destroy_image(efb_depth_);
  destroy_image(efb_alt_color_);  // frame interpolation (vk_interp.cpp)
  destroy_image(efb_alt_depth_);
  for (Image* i : {&efb_ms_color_, &efb_ms_depth_, &efb_alt_ms_color_, &efb_alt_ms_depth_}) destroy_image(*i);
  destroy_image(white_);
  destroy_buffer(readback_);
  destroy_buffer(peek_buf_);
  destroy_image(thumb_img_);
  destroy_image(mark_);
  stop_pipeline_worker();  // (it may be making the post-process smoothing's pipelines and textures)
  destroy_post_aa();       // post-process smoothing (vk_postaa.cpp)
  destroy_window_passes(); // the window's picture (0.4.0, vk_present.cpp)
  destroy_pipeline_objects();
  destroy_swapchain();
  destroy_pre_acquire();  // frame pacing (vk_interp.cpp)
  destroy_static_buffers();
  if (pool_) vkDestroyCommandPool(dev_, pool_, nullptr);
  if (vma_) vmaDestroyAllocator(vma_);
  vkDestroyDevice(dev_, nullptr);
  dev_ = VK_NULL_HANDLE;
  if (surf_) vkDestroySurfaceKHR(inst_, surf_, nullptr);
  if (dbg_) vkDestroyDebugUtilsMessengerEXT(inst_, dbg_, nullptr);
  vkDestroyInstance(inst_, nullptr);
  inst_ = VK_NULL_HANDLE;
}

// ---- swapchain / presentation ----------------------------------------------------------------------------------

void note_swapchain_rebuild(const char* reason) { g_rebuild_reason = reason; }

void VulkanBackend::on_window_resized() {
  // SDL reports a new pixel size also when the size stays: once for every new window (its first size, the one the
  // swapchain was just made with - the rebuild of 1280x960 -> 1280x960 right after every start, about 10 ms with a GPU
  // idle wait). The swapchain is made again only for a real change; present_to_window still rebuilds it whenever the
  // driver finds it out of date.
  if (sc_ && !sc_dirty_ && win_) {
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(win_, &pw, &ph);
    if (pw > 0 && ph > 0 && (uint32_t)pw == sc_extent_.width && (uint32_t)ph == sc_extent_.height) return;
  }
  sc_dirty_ = true;
}

bool VulkanBackend::create_swapchain() {
  const stall::Block blocked("vk swapchain (re)creation");
  const auto start = std::chrono::steady_clock::now();
  VkSurfaceCapabilitiesKHR caps;
  if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys_, surf_, &caps) != VK_SUCCESS) return false;
  VkExtent2D ext = caps.currentExtent;
  if (ext.width == 0xFFFFFFFFu) {
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(win_, &pw, &ph);
    ext = {(uint32_t)pw, (uint32_t)ph};
  }
  if (ext.width == 0 || ext.height == 0) {  // minimised
    g_minimized_swapchain = true;
    return false;
  }
  // why (logged below): the first one, a restore after minimizing, the note of the code that found it out of date,
  // else a change of the window's size or of the vsync setting
  const bool had = sc_ != VK_NULL_HANDLE;
  const char* why = g_minimized_swapchain ? "the window was restored"
                    : g_rebuild_reason    ? g_rebuild_reason
                    : had                 ? "the window's size or the vsync setting changed"
                                          : "for the window";
  const VkExtent2D old_extent = sc_extent_;
  uint32_t nf = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(phys_, surf_, &nf, nullptr);
  std::vector<VkSurfaceFormatKHR> fmts(nf);
  vkGetPhysicalDeviceSurfaceFormatsKHR(phys_, surf_, &nf, fmts.data());
  if (fmts.empty()) return false;
  VkSurfaceFormatKHR pick = fmts[0];
  for (auto& f : fmts)
    if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
        f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
      pick = f;
      break;
    }
  uint32_t np = 0;
  vkGetPhysicalDeviceSurfacePresentModesKHR(phys_, surf_, &np, nullptr);
  std::vector<VkPresentModeKHR> modes(np);
  vkGetPhysicalDeviceSurfacePresentModesKHR(phys_, surf_, &np, modes.data());
  VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
  if (!cfg_.vsync) {
    for (auto m : modes)
      if (m == VK_PRESENT_MODE_MAILBOX_KHR) mode = m;
    if (mode == VK_PRESENT_MODE_FIFO_KHR)
      for (auto m : modes)
        if (m == VK_PRESENT_MODE_IMMEDIATE_KHR) mode = m;
  }
  uint32_t count = std::max(caps.minImageCount + 1, 3u);
  if (caps.maxImageCount) count = std::min(count, caps.maxImageCount);
  VkSwapchainCreateInfoKHR si{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  si.surface = surf_;
  si.minImageCount = count;
  si.imageFormat = pick.format;
  si.imageColorSpace = pick.colorSpace;
  si.imageExtent = ext;
  si.imageArrayLayers = 1;
  si.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                  (window_dump_path() ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0u);  // (development: vk_present.cpp)
  si.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  si.preTransform = caps.currentTransform;
  si.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  si.presentMode = mode;
  si.clipped = VK_TRUE;
  si.oldSwapchain = sc_;
  VkSwapchainKHR nsc = VK_NULL_HANDLE;
  if (vkCreateSwapchainKHR(dev_, &si, nullptr, &nsc) != VK_SUCCESS) return false;
  double idle_ms = 0;
  {
    const stall::Block idle("vk device wait idle (swapchain rebuild)");
    const auto t0 = std::chrono::steady_clock::now();
    vkDeviceWaitIdle(dev_);
    idle_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  }
  destroy_swapchain();
  sc_ = nsc;
  sc_extent_ = ext;
  sc_format_ = pick.format;
  uint32_t n = 0;
  vkGetSwapchainImagesKHR(dev_, sc_, &n, nullptr);
  sc_images_.resize(n);
  vkGetSwapchainImagesKHR(dev_, sc_, &n, sc_images_.data());
  VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  sc_done_.resize(n);
  for (auto& s : sc_done_) vkCreateSemaphore(dev_, &sci, nullptr, &s);
  // views for the UI overlay, which renders into the swapchain image (vk_overlay.cpp)
  sc_views_.assign(n, VK_NULL_HANDLE);
  for (uint32_t i = 0; i < n; i++) {
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = sc_images_[i];
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = sc_format_;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCreateImageView(dev_, &vi, nullptr, &sc_views_[i]);
  }
  sc_dirty_ = false;
  // the session log (docs/DIAGNOSTICS.md): every swapchain with its reason and what it cost
  const double total_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  const char* mode_text = mode == VK_PRESENT_MODE_FIFO_KHR      ? "vsync (FIFO)"
                          : mode == VK_PRESENT_MODE_MAILBOX_KHR ? "no vsync (MAILBOX)"
                                                                : "no vsync (IMMEDIATE)";
  // the images' colour format (the window passes make their pipeline for it: tests/app/check_window_passes.cmake)
  char format[32];
  if (pick.format == VK_FORMAT_B8G8R8A8_UNORM || pick.format == VK_FORMAT_R8G8B8A8_UNORM)
    std::snprintf(format, sizeof format, "%s", pick.format == VK_FORMAT_B8G8R8A8_UNORM ? "BGRA8" : "RGBA8");
  else
    std::snprintf(format, sizeof format, "format %d", (int)pick.format);
  if (had) {
    std::printf("render: swapchain rebuilt (%s): %ux%u -> %ux%u, %u images %s, %s, %.1f ms (GPU idle wait %.1f ms)\n",
                why, old_extent.width, old_extent.height, ext.width, ext.height, n, format, mode_text, total_ms,
                idle_ms);
  } else {
    std::printf("render: swapchain made (%s): %ux%u, %u images %s, %s, %.1f ms\n", why, ext.width, ext.height, n,
                format, mode_text, total_ms);
  }
  g_rebuild_reason = nullptr;
  g_minimized_swapchain = false;
  return true;
}

void VulkanBackend::destroy_swapchain() {
  drop_pre_acquire();  // frame pacing (vk_interp.cpp)
  for (auto& v : sc_views_)
    if (v) vkDestroyImageView(dev_, v, nullptr);
  sc_views_.clear();
  for (auto& s : sc_done_)
    if (s) vkDestroySemaphore(dev_, s, nullptr);
  sc_done_.clear();
  sc_images_.clear();
  if (sc_) vkDestroySwapchainKHR(dev_, sc_, nullptr);
  sc_ = VK_NULL_HANDLE;
}

void VulkanBackend::present(bool black) {
  end_rendering();
  Image* img = nullptr;
  if (!black && have_display_) {
    auto it = displays_.find(last_display_);
    if (it != displays_.end()) img = &it->second;
  }
  shown_ = img ? last_display_ : nullptr;
  shown_black_ = img == nullptr;
  presented_ = true;
  if (img && thumb_req_w_ > 0) record_thumbnail(*img);
  if (headless_) {
    overlay_ = nullptr;
    end_frame(false);
    return;
  }
  present_to_window(img);
  overlay_ = nullptr;  // the UI's draw data is drawn once (also when the window could not show it)
}

void VulkanBackend::present_paused() {
  if (headless_) {
    overlay_ = nullptr;
    return;
  }
  end_rendering();
  Image* img = nullptr;
  if (!shown_black_ && shown_) {  // the picture of the last present (not a display copy made since)
    auto it = displays_.find(shown_);
    if (it != displays_.end()) img = &it->second;
  }
  present_to_window(img);
  overlay_ = nullptr;
}

void VulkanBackend::present_to_window(Image* img) {
  if (!sc_ || sc_dirty_) {
    if (!create_swapchain()) {
      end_frame(false);
      return;
    }
  }
  VkSemaphore acquire = fr().acquire;
  uint32_t idx = 0;
  VkResult r;
  if (pre_idx_ >= 0) {  // acquired without waiting by present_ready() (frame pacing, vk_interp.cpp)
    acquire = pre_sem_;
    idx = (uint32_t)pre_idx_;
    pre_idx_ = -1;
    r = VK_SUCCESS;
  } else {
    const stall::Block blocked("vk acquire next image (waits for the display)");
    r = vkAcquireNextImageKHR(dev_, sc_, 1000000000ull, acquire, VK_NULL_HANDLE, &idx);
  }
  if (r == VK_ERROR_OUT_OF_DATE_KHR) {
    sc_dirty_ = true;
    note_swapchain_rebuild("out of date at acquire (VK_ERROR_OUT_OF_DATE_KHR)");
    end_frame(false);
    return;
  }
  if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
    if (!reported_acquire_) {  // once: a swapchain that cannot be acquired fails at every frame
      reported_acquire_ = true;
      std::fprintf(stderr, "render: error: vkAcquireNextImageKHR failed (VkResult %d); the window shows no new picture\n",
                   (int)r);
    }
    end_frame(false);
    return;
  }
  VkCommandBuffer c = cmd();
  auto sc_barrier = [&](VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = sc_images_[idx];
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.imageMemoryBarrierCount = 1;
    d.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(c, &d);
  };
  sc_barrier(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  VkClearColorValue black{};
  const VkImageSubresourceRange rr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdClearColorImage(c, sc_images_[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &rr);
  // the picture with its black bars and the indicator square (vk_present.cpp: the blit of before 0.4.0 with the default
  // presentation options, the window passes otherwise)
  WindowTarget target;
  target.img = sc_images_[idx];
  target.view = idx < sc_views_.size() ? sc_views_[idx] : VK_NULL_HANDLE;
  target.format = sc_format_;
  target.extent = sc_extent_;
  target.layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  record_window_picture(c, target, img, true, false);
  VkImageLayout sc_layout = target.layout;
  // the UI overlay (launcher, in-game menu) over the picture: only in the window, never in dumps or readbacks
  bool with_ui = false;
  if (ImDrawData* ui = overlay_; ui && ui_ready_ && idx < sc_views_.size() && sc_views_[idx]) {
    sc_barrier(sc_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    sc_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    record_overlay(c, sc_views_[idx], sc_format_, sc_extent_, ui);
    with_ui = true;
  }
  overlay_ = nullptr;
  // development: FZGX_VK_WINDOW_DUMP writes the window's picture (vk_present.cpp; the frame then waits for the GPU)
  const bool dumped = window_dump_path() && record_window_dump(c, sc_images_[idx], sc_layout, with_ui);
  sc_barrier(sc_layout, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
  const VkSemaphore done = sc_done_[idx];
  end_frame(dumped, acquire, done);
  if (dumped) write_window_dump();
  VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  pi.waitSemaphoreCount = 1;
  pi.pWaitSemaphores = &done;
  pi.swapchainCount = 1;
  pi.pSwapchains = &sc_;
  pi.pImageIndices = &idx;
  {
    const stall::Block blocked("vk present");
    r = vkQueuePresentKHR(queue_, &pi);
  }
  if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) {
    sc_dirty_ = true;
    note_swapchain_rebuild(r == VK_SUBOPTIMAL_KHR ? "suboptimal at present (VK_SUBOPTIMAL_KHR)"
                                                  : "out of date at present (VK_ERROR_OUT_OF_DATE_KHR)");
  } else if (r != VK_SUCCESS && !reported_present_) {
    reported_present_ = true;
    std::fprintf(stderr, "render: error: vkQueuePresentKHR failed (VkResult %d)\n", (int)r);
  }
}

// ---- diagnostics: device information and thumbnails -----------------------------------------------------

DeviceInfo VulkanBackend::device_info() const {
  DeviceInfo d;
  if (!phys_) return d;
  VkPhysicalDeviceDriverProperties drv{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
  VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
  p2.pNext = &drv;
  vkGetPhysicalDeviceProperties2(phys_, &p2);
  const VkPhysicalDeviceProperties& p = p2.properties;
  d.backend = "Vulkan";
  d.gpu = p.deviceName;
  d.type = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? "discrete"
           : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? "integrated"
           : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU    ? "virtual"
           : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU            ? "cpu"
                                                                     : "other";
  d.driver = std::string(drv.driverName) + (drv.driverInfo[0] ? std::string(" ") + drv.driverInfo : std::string());
  char api[32];
  std::snprintf(api, sizeof api, "%u.%u.%u", VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion),
                VK_API_VERSION_PATCH(p.apiVersion));
  d.api = api;
  d.vendor_id = p.vendorID;
  d.device_id = p.deviceID;
  d.driver_version = p.driverVersion;
  d.dual_source_blend = fs_dual_ != VK_NULL_HANDLE;  // (made only with the dualSrcBlend feature, vk_draw.cpp)
  return d;
}

// Records into the frame's command buffer: `src` (the presented display copy) scaled into thumb_img_ and copied to
// the frame's host buffer; collect_thumbnail() picks it up once the frame's fence has signalled.
void VulkanBackend::record_thumbnail(Image& src) {
  const int w = thumb_req_w_, h = thumb_req_h_;
  thumb_req_w_ = thumb_req_h_ = 0;
  Frame& f = fr();
  if (f.thumb_pending) return;
  if (!thumb_img_.img || (int)thumb_img_.w != w || (int)thumb_img_.h != h) {
    if (thumb_img_.img) destroy_later(thumb_img_);
    thumb_img_ = make_image((uint32_t)w, (uint32_t)h, 1, VK_FORMAT_R8G8B8A8_UNORM,
                            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                            VK_IMAGE_ASPECT_COLOR_BIT);
    if (!thumb_img_.img) return;
  }
  const VkDeviceSize bytes = (VkDeviceSize)w * h * 4;
  if (f.thumb_buf.size < bytes) {  // the earlier work of this frame context is finished (begin_frame waited for it)
    destroy_buffer(f.thumb_buf);
    f.thumb_buf = make_buffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
    if (!f.thumb_buf.buf) return;
  }
  VkCommandBuffer c = cmd();
  const VkImageLayout old = src.layout;
  barrier(c, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  barrier(c, thumb_img_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  VkImageBlit blit{};
  blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  blit.srcOffsets[1] = {(int32_t)src.w, (int32_t)src.h, 1};
  blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  blit.dstOffsets[1] = {w, h, 1};
  vkCmdBlitImage(c, src.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, thumb_img_.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                 &blit, VK_FILTER_LINEAR);
  barrier(c, thumb_img_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  VkBufferImageCopy region{};
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.imageExtent = {(uint32_t)w, (uint32_t)h, 1};
  vkCmdCopyImageToBuffer(c, thumb_img_.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, f.thumb_buf.buf, 1, &region);
  barrier(c, src, old == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : old);
  f.thumb_pending = true;
  f.thumb_w = w;
  f.thumb_h = h;
}

void VulkanBackend::collect_thumbnail(Frame& f) {
  if (!f.thumb_pending) return;
  f.thumb_pending = false;
  const VkDeviceSize bytes = (VkDeviceSize)f.thumb_w * f.thumb_h * 4;
  vmaInvalidateAllocation(vma_, f.thumb_buf.alloc, 0, bytes);
  thumb_ready_.assign(f.thumb_buf.map, f.thumb_buf.map + bytes);
  thumb_ready_w_ = f.thumb_w;
  thumb_ready_h_ = f.thumb_h;
  thumb_has_ = true;
}

bool VulkanBackend::take_thumbnail(std::vector<uint8_t>& rgba, int& w, int& h) {
  if (!thumb_has_) return false;
  thumb_has_ = false;
  rgba.swap(thumb_ready_);
  w = thumb_ready_w_;
  h = thumb_ready_h_;
  return true;
}

// ---- readback ------------------------------------------------------------------------------------------------

bool VulkanBackend::readback(Image& img, int x, int y, int w, int h, std::vector<uint8_t>& out) {
  if (!img.img || w <= 0 || h <= 0) return false;
  x = std::clamp(x, 0, (int)img.w - 1);
  y = std::clamp(y, 0, (int)img.h - 1);
  w = std::min(w, (int)img.w - x);
  h = std::min(h, (int)img.h - y);
  const VkDeviceSize bytes = (VkDeviceSize)w * h * 4;
  const stall::Block blocked("GPU readback (a picture read by the CPU)");
  end_rendering();
  if (readback_.size < bytes) {
    end_frame(true);
    destroy_buffer(readback_);
    readback_ = make_buffer(std::max<VkDeviceSize>(bytes, 1u << 20), VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
    if (!readback_.buf) return false;
  }
  VkCommandBuffer c = cmd();
  const VkImageLayout old = img.layout;
  barrier(c, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  VkBufferImageCopy region{};
  region.imageSubresource = {img.aspect, 0, 0, 1};
  region.imageOffset = {x, y, 0};
  region.imageExtent = {(uint32_t)w, (uint32_t)h, 1};
  vkCmdCopyImageToBuffer(c, img.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_.buf, 1, &region);
  barrier(c, img, old == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : old);
  end_frame(true);
  vmaInvalidateAllocation(vma_, readback_.alloc, 0, bytes);
  out.assign(readback_.map, readback_.map + bytes);
  return true;
}

// The copy goes to video memory the CPU can map (resizable BAR / the 256 MB window): copying the EFB there
// does not cross the bus, and a peek then reads its 4 bytes directly (one bus read). Without such memory:
// host memory (the whole copy crosses the bus).
Buffer VulkanBackend::make_peek_buffer(VkDeviceSize size) {
  Buffer b;
  VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  bi.size = size;
  bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  VmaAllocationCreateInfo ai{};
  ai.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
  ai.requiredFlags =
      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  VmaAllocationInfo info{};
  if (vmaCreateBuffer(vma_, &bi, &ai, &b.buf, &b.alloc, &info) == VK_SUCCESS) {
    b.map = static_cast<uint8_t*>(info.pMappedData);
    b.size = size;
    return b;
  }
  return make_buffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
}

// EFB peeks: the game reads single pixels synchronously (e.g. a list of points after drawing, every
// frame). Each GPU round trip costs a submission and a wait, so the first peek after the EFB changed
// copies the whole colour and depth buffers at once (make_peek_buffer); further peeks read that copy
// until the next draw or clear.
bool VulkanBackend::snapshot_efb() {
  if (peek_gen_ == efb_gen_ && peek_buf_.buf) return true;
  const uint32_t w = efb_color_.w, h = efb_color_.h;
  const VkDeviceSize plane = (VkDeviceSize)w * h * 4;  // RGBA8 / D32
  if (!efb_color_.img || !efb_depth_.img || efb_depth_.w != w || efb_depth_.h != h) return false;
  const stall::Block blocked("EFB peek snapshot (the game reads EFB pixels)");
  end_rendering();
  resolve_efb_all();  // edge smoothing (vk_msaa.cpp)
  if (peek_buf_.size < 2 * plane) {
    end_frame(true);
    destroy_buffer(peek_buf_);
    peek_buf_ = make_peek_buffer(2 * plane);
    if (!peek_buf_.buf) return false;
  }
  VkCommandBuffer c = cmd();
  const VkImageLayout old_c = efb_color_.layout, old_d = efb_depth_.layout;
  barrier(c, efb_color_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  barrier(c, efb_depth_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  VkBufferImageCopy region{};
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.imageExtent = {w, h, 1};
  vkCmdCopyImageToBuffer(c, efb_color_.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, peek_buf_.buf, 1, &region);
  region.bufferOffset = plane;
  region.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
  vkCmdCopyImageToBuffer(c, efb_depth_.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, peek_buf_.buf, 1, &region);
  barrier(c, efb_color_, old_c == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : old_c);
  barrier(c, efb_depth_, old_d == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : old_d);
  end_frame(true);
  vmaInvalidateAllocation(vma_, peek_buf_.alloc, 0, 2 * plane);
  peek_gen_ = efb_gen_;
  return true;
}

// Offset of the sample a peek at native pixel (x, y) reads: the centre sample of the pixel.
VkDeviceSize VulkanBackend::peek_offset(int x, int y) const {
  const int px = std::clamp(x * scale_x_ + scale_x_ / 2, 0, (int)efb_color_.w - 1);
  const int py = std::clamp(y * scale_y_ + scale_y_ / 2, 0, (int)efb_color_.h - 1);
  return ((VkDeviceSize)py * efb_color_.w + (VkDeviceSize)px) * 4;
}

bool VulkanBackend::peek_color(int x, int y, uint8_t rgba[4]) {
  if (!snapshot_efb()) return false;
  std::memcpy(rgba, peek_buf_.map + peek_offset(x, y), 4);
  return true;
}

bool VulkanBackend::peek_depth(int x, int y, uint32_t& z24) {
  if (!snapshot_efb()) return false;
  float z;
  std::memcpy(&z, peek_buf_.map + (VkDeviceSize)efb_color_.w * efb_color_.h * 4 + peek_offset(x, y), 4);
  z24 = (uint32_t)std::clamp((double)z * 16777215.0 + 0.5, 0.0, 16777215.0);
  return true;
}

bool VulkanBackend::read_efb_rgba(std::vector<uint8_t>& rgba, int& w, int& h) {
  w = (int)efb_color_.w;
  h = (int)efb_color_.h;
  resolve_efb_all();  // edge smoothing (vk_msaa.cpp)
  return readback(efb_color_, 0, 0, w, h, rgba);
}

// An EFB copy read back into game memory (gx.h GXPortCopyToMemory): the copy's texture, level 0 (a mipmap copy of the
// shadow pass has more levels; the copy itself is level 0). Copy textures are RGBA8 (copy_to_texture), the layout
// readback() copies byte for byte.
bool VulkanBackend::texture_size(TexId id, int& w, int& h) {
  if (!id || id > textures_.size() || !textures_[id - 1].img) return false;
  w = (int)textures_[id - 1].w;
  h = (int)textures_[id - 1].h;
  return true;
}

bool VulkanBackend::read_texture_rgba(TexId id, const Rect& part, std::vector<uint8_t>& rgba) {
  if (!id || id > textures_.size() || reported_device_lost_) return false;
  Image& img = textures_[id - 1];
  if (!img.img || img.fmt != VK_FORMAT_R8G8B8A8_UNORM) return false;
  if (part.x < 0 || part.y < 0 || part.w <= 0 || part.h <= 0 || part.x + part.w > (int)img.w ||
      part.y + part.h > (int)img.h)
    return false;
  // (a device lost meanwhile is seen here when begin_frame's fence wait, which readback's end_frame reaches, found it;
  // else the bytes are meaningless but harmless: they are only a picture)
  return readback(img, part.x, part.y, part.w, part.h, rgba) && !reported_device_lost_;
}

bool VulkanBackend::read_last_frame_rgba(std::vector<uint8_t>& rgba, int& w, int& h) {
  auto it = have_display_ ? displays_.find(presented_ && shown_ ? shown_ : last_display_) : displays_.end();
  if (presented_ && shown_black_) {  // the last present showed black
    w = it != displays_.end() ? (int)it->second.w : 640 * scale_x_;
    h = it != displays_.end() ? (int)it->second.h : 480 * scale_y_;
    rgba.assign((size_t)w * h * 4, 0);
    for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
    return true;
  }
  if (it == displays_.end()) return false;
  w = (int)it->second.w;
  h = (int)it->second.h;
  return readback(it->second, 0, 0, w, h, rgba);
}

}  // namespace fzgx::render::vk
