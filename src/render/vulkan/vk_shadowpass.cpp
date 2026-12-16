// The shadow pass of the shadow quality option (0.4.0; docs/RENDERER.md "Shadow pass", gx.h GXPortPassBegin /
// GXPortPassEnd): at the higher qualities the draws, clears and texture copies of a shadow texture (the machines',
// story chapter 2's boulders') go to a separate single-sample colour and depth target of the pass's native rectangle
// times the internal resolution times the quality (Backend::begin_pass / end_pass), whose copies make bigger shadow
// textures - a mipmap copy (the machines' 64 x 64 shadow) with renderer-made detail levels (vk_draw.cpp
// copy_to_texture, pass_mipmaps); the EFB keeps its contents.
//
// How: begin_pass swaps the target's images in for the EFB's (efb_color_ / efb_depth_; the multisampled images of
// edge smoothing are put aside), so that every draw, clear and copy uses them as it would the EFB, at the pass's pixels
// per native pixel (tsx / tsy); end_pass swaps them back. The target covers the native rectangle from the EFB's corner
// (0, 0) on, so native coordinates need no offset (the game's passes start there). A clear in the pass is done on the
// EFB too when the pass ends: the EFB then has what the console's has after the pass (the game's copies clear the
// corner they read), and nothing outside the shadows differs from the normal quality.
//
// Its pipelines are those of sample mode 0 (single-sampled); while the EFB is multisampled, the pipeline worker makes
// them, never the game thread (0.2.1): asked as soon as edge smoothing is on and the shadow quality above Normal
// (vk_pipelines.cpp ask_mode0_for_shadows: at the start, once a frame, from the in-game menu, which waits for them
// before the game goes on, and at a pass). A pass that comes before the worker has made them (a change without the
// menu: the input script's "!shadow-quality=") is waited for in a headless or virtual-time run (the same pictures in
// every run, as the post-process smoothing); a player's window does not wait: begin_pass declines it, so the shadow is
// drawn at normal quality into the EFB as when the pass is unsupported, and once the worker has made them
// take_pass_redraw has the application ask the game to draw the shadows again (render.h take_shadow_redraw). A shadow
// drawn every frame (a machine's view along its path, the boulders') gets the pass by itself at its next frame.
//
// The frame interpolation's replays (gx/interp.cpp) record the passes and replay them into a second target
// (pass_targets_[1], while replay_), so that a replay in the middle of the game's pass (the GX front end puts the
// game's pass aside for it) leaves the game's target as it was.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <mutex>

#include "stall_marker.h"
#include "vk_internal.h"

namespace fzgx::render::vk {

// Whether a pass under a multisampled EFB can draw now with sample mode 0's pipelines (above). Game thread.
bool VulkanBackend::pass_pipelines_ready() {
  // (their table, and the worker asked unless it is or is making them; nothing when they are made)
  if (!pipe_tables_[0] || (!pipe_mode0_wanted_.load() && !pipe_mode0_running_.load())) want_mode0_pipelines();
  if (!pipe_tables_[0]) return false;
  // made; or nobody makes them beforehand (no worker, FZGX_PIPELINES=off): the game thread then, as any pipeline
  if (pipe_mode_built_[0].load(std::memory_order_acquire) || !pipe_worker_running_ || pipe_prebuild_.empty())
    return true;
  if ((!headless_ && !cfg_.deterministic) || pass_no_wait_) {  // a player's window (or FZGX_SHADOW_PASS_WAIT=0)
    if (!pass_declined_) {
      std::printf("render: shadow pass: drawn at normal quality until the worker thread has made its single-sample "
                  "pipelines (edge smoothing is on)\n");
      std::fflush(stdout);
    }
    pass_declined_ = true;
    return false;
  }
  // headless or virtual time: the same pictures in every run, so the pass waits for the worker (no pipeline is made
  // here); asked again if a switch of the edge smoothing stopped the worker's pass for them before its end
  const auto t0 = std::chrono::steady_clock::now();
  {
    const fzgx::stall::Block waiting("vk pipelines wait (the shadow pass: the worker thread makes its pipelines)");
    std::unique_lock<std::mutex> lk(pipe_mutex_);
    while (!pipe_mode_built_[0].load(std::memory_order_acquire) && !pipe_finished_) {
      if (!pipe_mode0_wanted_.load() && !pipe_mode0_running_.load()) {
        pipe_mode0_wanted_ = true;
        pipe_cv_.notify_all();
      }
      pipe_cv_.wait_for(lk, std::chrono::milliseconds(50));
    }
  }
  Timing& tm = timing_mut();
  tm.pipeline_waits++;
  tm.pipeline_wait_ns += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
                             std::chrono::steady_clock::now() - t0)
                             .count();
  return true;
}

// render.h take_shadow_redraw (once a frame, game thread): the passes declined above can run now.
bool VulkanBackend::take_pass_redraw() {
  if (!pass_declined_) return false;
  if (shadow_quality() <= 1) {  // (back at Normal meanwhile: what was drawn is right; that change asked for a redraw)
    pass_declined_ = false;
    return false;
  }
  if (pipe_worker_running_ && !pipe_mode_built_[0].load(std::memory_order_acquire)) return false;
  pass_declined_ = false;
  std::printf("render: shadow pass: its pipelines are made: the shadows are drawn again\n");
  std::fflush(stdout);
  return true;
}

void VulkanBackend::pass_use_mode(uint32_t mode) {
  pipe_mode_ = mode;
  pipe_table_ = pipe_tables_[mode].get();
  pipe_state_ = pipe_states_[mode].get();
  last_pipeline_ = VK_NULL_HANDLE;  // (the draw's cache of the last key's pipeline)
  last_pipeline_key_ = ~0u;
  bound_pipeline_ = VK_NULL_HANDLE;
}

bool VulkanBackend::begin_pass(int mult, const Rect& r) {
  if (pass_on_ || mult < 2 || r.x < 0 || r.y < 0 || r.w <= 0 || r.h <= 0 || !efb_color_.img) return false;
  const int sx = scale_x_ * mult, sy = scale_y_ * mult;
  const uint32_t w = (uint32_t)((r.x + r.w) * sx), h = (uint32_t)((r.y + r.h) * sy);
  if (w > props_.limits.maxImageDimension2D || h > props_.limits.maxImageDimension2D) return false;
  const uint32_t mode = pipe_mode_;
  if (mode != 0 && !pass_pipelines_ready()) return false;  // a multisampled EFB: the pass draws with mode 0's
  const int which = replay_ ? 1 : 0;
  PassTarget& t = pass_targets_[which];
  if (!t.color.img || t.color.w != w || t.color.h != h) {
    destroy_later(t.color);
    destroy_later(t.depth);
    t.color = make_image(w, h, 1, VK_FORMAT_R8G8B8A8_UNORM,
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                             VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                         VK_IMAGE_ASPECT_COLOR_BIT);
    t.depth = make_image(w, h, 1, VK_FORMAT_D32_SFLOAT,
                         VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                             VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                         VK_IMAGE_ASPECT_DEPTH_BIT);
    if (!t.color.img || !t.depth.img) {
      destroy_later(t.color);
      destroy_later(t.depth);
      return false;
    }
    // cleared once, like the EFB (create_efb); the game's passes clear or fill what they read before they read it
    end_rendering();
    VkCommandBuffer c = cmd();
    barrier(c, t.color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    barrier(c, t.depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkClearColorValue cc{};
    cc.float32[3] = 1.0f;
    const VkImageSubresourceRange cr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(c, t.color.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc, 1, &cr);
    const VkClearDepthStencilValue dc{1.0f, 0};
    const VkImageSubresourceRange dr{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    vkCmdClearDepthStencilImage(c, t.depth.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &dc, 1, &dr);
  }
  end_rendering();
  std::swap(efb_color_, t.color);
  std::swap(efb_depth_, t.depth);
  std::swap(efb_ms_color_, pass_ms_[0]);
  std::swap(efb_ms_depth_, pass_ms_[1]);
  pass_on_ = true;
  pass_which_ = which;
  pass_sx_ = sx;
  pass_sy_ = sy;
  pass_saved_mode_ = mode;
  if (mode != 0) pass_use_mode(0);
  pass_clears_.clear();
  vu_off_ = pu_off_ = ~0ull;  // the uniform blocks again, with the pass's pixels per native pixel
  efb_gen_++;
  return true;
}

void VulkanBackend::end_pass() {
  if (!pass_on_) return;
  end_rendering();
  PassTarget& t = pass_targets_[pass_which_];
  std::swap(efb_color_, t.color);
  std::swap(efb_depth_, t.depth);
  std::swap(efb_ms_color_, pass_ms_[0]);
  std::swap(efb_ms_depth_, pass_ms_[1]);
  pass_on_ = false;
  if (pass_saved_mode_ != 0) pass_use_mode(pass_saved_mode_);
  vu_off_ = pu_off_ = ~0ull;
  efb_gen_++;
  // the pass's clears on the EFB (the console's EFB has them: the game's copies cleared what they read)
  for (const PassClear& c : pass_clears_) clear_efb(c.r, c.color, c.alpha, c.depth, c.rgba, c.z);
  pass_clears_.clear();
}

// A mipmap copy of the pass: `level0` (rendered by run_copy, single level) into level 0 of `dst`, every further level
// a linear 2:1 blit (a 2x2 box filter) of the one before; dst ends readable by shaders.
void VulkanBackend::pass_mipmaps(Image& dst, Image& level0) {
  end_rendering();
  VkCommandBuffer cb = cmd();
  barrier(cb, level0, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  dst.layout = VK_IMAGE_LAYOUT_UNDEFINED;  // (every level is written again)
  barrier(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  VkImageCopy copy{};
  copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.extent = {dst.w, dst.h, 1};
  vkCmdCopyImage(cb, level0.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                 &copy);
  // a layout change of `count` levels from `level` on (the levels made are sources of the next one)
  const auto level_barrier = [&](uint32_t level, uint32_t count, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = dst.img;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, count, 0, 1};
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cb, &dep);
  };
  int32_t w = (int32_t)dst.w, h = (int32_t)dst.h;
  for (uint32_t l = 1; l < dst.levels; l++) {
    level_barrier(l - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    const int32_t nw = std::max(1, w / 2), nh = std::max(1, h / 2);
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l - 1, 0, 1};
    blit.srcOffsets[1] = {w, h, 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1};
    blit.dstOffsets[1] = {nw, nh, 1};
    vkCmdBlitImage(cb, dst.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                   &blit, VK_FILTER_LINEAR);
    w = nw, h = nh;
  }
  if (dst.levels > 1)
    level_barrier(0, dst.levels - 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  level_barrier(dst.levels - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  dst.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  bound_pipeline_ = VK_NULL_HANDLE;
  dyn_valid_ = false;
  desc_valid_ = false;
}

// Shutdown (vk_device.cpp, after the EFB's images went; the device idle): whatever the slots hold - the pass's images,
// or the EFB's while a pass was on - is destroyed (each image is in exactly one place).
void VulkanBackend::destroy_pass_targets() {
  for (PassTarget& t : pass_targets_)
    for (Image* i : {&t.color, &t.depth, &t.scratch}) destroy_image(*i);
  for (Image& i : pass_ms_) destroy_image(i);
  pass_clears_.clear();
  pass_on_ = false;
}

}  // namespace fzgx::render::vk
