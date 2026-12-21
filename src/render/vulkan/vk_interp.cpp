// Frame interpolation and pacing support of the Vulkan backend (docs/FRAMERATE.md): a second EFB for the replayed
// pictures, so that the game's EFB keeps the picture it is drawing (backend.h set_replay_target), the VI's commit of
// a picture without showing it, and presents that never wait for the display (present_ready).
#include <utility>

#include "stall_marker.h"
#include "vk_internal.h"

namespace fzgx::render::vk {

// vk_device.cpp: the reason the next create_swapchain logs (the swapchain was found out of date here).
void note_swapchain_rebuild(const char* reason);

bool VulkanBackend::set_replay_target(bool on) {
  if (on == replay_) return true;
  end_rendering();
  std::swap(efb_color_, efb_alt_color_);
  std::swap(efb_depth_, efb_alt_depth_);
  std::swap(efb_ms_color_, efb_alt_ms_color_);  // (edge smoothing's multisampled images, vk_msaa.cpp)
  std::swap(efb_ms_depth_, efb_alt_ms_depth_);
  const uint32_t ms_want = samples_ > 1 ? (uint32_t)samples_ : 0;
  const uint32_t ms_have = efb_ms_color_.img ? efb_ms_color_.samples : 0;
  if (on && (!efb_color_.img || efb_color_.w != efb_alt_color_.w || efb_color_.h != efb_alt_color_.h ||
             ms_want != ms_have)) {
    destroy_later(efb_color_);  // made before a change of the internal resolution (or of the edge smoothing)
    destroy_later(efb_depth_);
    destroy_later(efb_ms_color_);
    destroy_later(efb_ms_depth_);
    if (!create_efb()) {
      std::swap(efb_color_, efb_alt_color_);
      std::swap(efb_depth_, efb_alt_depth_);
      std::swap(efb_ms_color_, efb_alt_ms_color_);
      std::swap(efb_ms_depth_, efb_alt_ms_depth_);
      return false;
    }
  }
  resolved_.forget();  // (the other EFB: resolved again where it is read)
  resolved_depth_.forget();
  if (on) {
    replay_saved_display_ = last_display_;
  } else {
    last_display_ = replay_saved_display_;  // the next present() shows the game's picture again
  }
  replay_ = on;
  efb_gen_++;  // EFB peeks read the game's EFB again
  return true;
}

// The second EFB goes (its images are freed once the GPU has finished with them; the next set_replay_target(true) makes
// a new one): when the EFB changes size or edge smoothing (set_scale) - it no longer fits - and when the interpolation
// is switched off (drop_replay_target). Else it stayed for the rest of the session in fixed-60 mode: up to about 370 MB
// with supersampling 8x at a 3840x1344 EFB (330 MB of it the multisampled images). Never during a replay (efb_alt_* is
// the game's EFB then).
void VulkanBackend::free_replay_target() {
  if (replay_) return;
  for (Image* i : {&efb_alt_color_, &efb_alt_depth_, &efb_alt_ms_color_, &efb_alt_ms_depth_}) destroy_later(*i);
}

void VulkanBackend::drop_replay_target() { free_replay_target(); }

// ---- frame pacing (render.h commit / present_ready, docs/FRAMERATE.md) ------------------------------------------

// present() without the window: the picture becomes the shown one (readbacks, thumbnails), the GPU frame ends; the UI
// overlay waits for the next present to the window.
void VulkanBackend::commit(bool black) {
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
  end_frame(false);
}

// Acquires the next swapchain image without waiting (timeout 0); the next present_to_window uses it.
bool VulkanBackend::present_ready() {
  if (headless_ || pre_idx_ >= 0) return true;
  if ((!sc_ || sc_dirty_) && !create_swapchain()) return false;  // minimised: nothing to show
  VkSemaphore& sem = pre_sems_[pre_next_];
  if (!sem) {
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    if (vkCreateSemaphore(dev_, &si, nullptr, &sem) != VK_SUCCESS) {
      sem = VK_NULL_HANDLE;
      return true;  // the present acquires the usual way
    }
  }
  uint32_t idx = 0;
  VkResult r;
  {
    const stall::Block blocked("vk acquire next image (without waiting)");
    r = vkAcquireNextImageKHR(dev_, sc_, 0, sem, VK_NULL_HANDLE, &idx);
  }
  if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) {
    pre_idx_ = (int)idx;
    pre_sem_ = sem;
    pre_next_ = (pre_next_ + 1) % kPreAcquire;  // (suboptimal: the present says so again and the swapchain is re-made)
    return true;
  }
  if (r == VK_ERROR_OUT_OF_DATE_KHR) {
    sc_dirty_ = true;
    note_swapchain_rebuild("out of date at an early acquire (VK_ERROR_OUT_OF_DATE_KHR)");
    return true;
  }
  return false;  // VK_NOT_READY / VK_TIMEOUT: every image is queued for the display
}

// The swapchain goes away (the device is idle): an image acquired but not presented gives its semaphore up - it may
// still be signalled by the presentation engine, so it is kept until shutdown instead of being reused or destroyed.
void VulkanBackend::drop_pre_acquire() {
  if (pre_idx_ >= 0) {
    for (VkSemaphore& s : pre_sems_)
      if (s == pre_sem_) s = VK_NULL_HANDLE;
    pre_graveyard_.push_back(pre_sem_);
    pre_idx_ = -1;
    pre_sem_ = VK_NULL_HANDLE;
  }
}

// ---- static buffers (backend.h create_static_buffer): a recorded picture's vertices and indices -----------------

BufId VulkanBackend::create_static_buffer(size_t bytes) {
  // host-cached memory (make_buffer's readback kind): the CPU writes it at memory speed (write-combined device memory
  // took ~2 ms for a 30-machine picture); finish_static_buffer moves it to device memory
  constexpr VkBufferUsageFlags kUsage =
      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
  Buffer b = make_buffer(std::max<VkDeviceSize>(bytes, 4), kUsage, true);
  if (b.buf) {
    VkMemoryPropertyFlags props = 0;
    vmaGetAllocationMemoryProperties(vma_, b.alloc, &props);
    if (!(props & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {  // (would need flushes): the usual upload memory instead
      destroy_buffer(b);
      b = make_buffer(std::max<VkDeviceSize>(bytes, 4), kUsage);
    }
  }
  if (!b.buf || !b.map) {
    destroy_buffer(b);
    return 0;
  }
  Static st;
  st.stage = b;
  st.draw = b.buf;
  BufId id;
  if (!free_statics_.empty()) {
    id = free_statics_.back();
    free_statics_.pop_back();
    statics_[id - 1] = st;
  } else {
    statics_.push_back(st);
    id = (BufId)statics_.size();
  }
  return id;
}

void* VulkanBackend::map_static_buffer(BufId id) {
  return id && id <= statics_.size() ? statics_[id - 1].stage.map : nullptr;
}

// The GPU copies the written buffer into device memory (in the upload command buffer, which runs before the frame's
// draws): the replays' vertex fetches then read video memory instead of host memory over the bus (measured: 1.1 ms
// instead of 0.3 ms of GPU time per replayed 1-machine race picture). Without device memory the host copy is drawn.
void VulkanBackend::finish_static_buffer(BufId id) {
  if (!id || id > statics_.size() || !statics_[id - 1].stage.buf || statics_[id - 1].gpu.buf) return;
  Static& st = statics_[id - 1];
  VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  bi.size = st.stage.size;
  bi.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  VmaAllocationCreateInfo ai{};
  ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  Buffer g;
  {
    const stall::Block blocked("vk buffer allocation (VMA: a recorded picture's vertices)");
    if (vmaCreateBuffer(vma_, &bi, &ai, &g.buf, &g.alloc, nullptr) != VK_SUCCESS) return;
  }
  g.size = st.stage.size;
  VkCommandBuffer c = up_cmd();
  const VkBufferCopy region{0, 0, st.stage.size};
  vkCmdCopyBuffer(c, st.stage.buf, g.buf, 1, &region);
  VkMemoryBarrier2 mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
  mb.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
  mb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  mb.dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT;
  mb.dstAccessMask = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT;
  VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  d.memoryBarrierCount = 1;
  d.pMemoryBarriers = &mb;
  vkCmdPipelineBarrier2(c, &d);
  fr().dead_buffers.push_back(st.stage);  // freed once this frame's commands (the copy) have run
  st.stage = Buffer{};
  st.gpu = g;
  st.draw = g.buf;
}

void VulkanBackend::destroy_static_buffer(BufId id) {
  if (!id || id > statics_.size() || !statics_[id - 1].draw) return;
  // destroyed when this frame context comes round again (its fence: the draws submitted until now have finished)
  Static& st = statics_[id - 1];
  if (st.stage.buf) fr().dead_buffers.push_back(st.stage);
  if (st.gpu.buf) fr().dead_buffers.push_back(st.gpu);
  st = Static{};
  free_statics_.push_back(id);
}

void VulkanBackend::destroy_static_buffers() {  // shutdown: the device is idle
  for (Static& st : statics_) {
    destroy_buffer(st.stage);
    destroy_buffer(st.gpu);
  }
  statics_.clear();
  free_statics_.clear();
}

void VulkanBackend::destroy_pre_acquire() {
  drop_pre_acquire();
  for (VkSemaphore& s : pre_sems_) {
    if (s) vkDestroySemaphore(dev_, s, nullptr);
    s = VK_NULL_HANDLE;
  }
  for (VkSemaphore s : pre_graveyard_) vkDestroySemaphore(dev_, s, nullptr);
  pre_graveyard_.clear();
}

}  // namespace fzgx::render::vk
