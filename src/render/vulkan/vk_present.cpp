// The picture in the window (0.4.0; docs/RENDERER.md "The window's picture", docs/SETTINGS.md "Graphics"): how the
// display copy is scaled into the window (smooth, smooth and even = area, sharp), sharpening and brightness.
//
// record_window_picture draws the display image into the window's swapchain image (present_to_window, vk_device.cpp)
// or into read_window_rgba's image (development, tests: the same picture, headless too). With every option the blit
// cannot do at its default - smooth or sharp scaling, sharpening 0, brightness 0 - it is the vkCmdBlitImage of before
// 0.4.0, command for command, so the default window is byte-identical. Otherwise the window passes draw it with
// present.frag (post.vert's full-target triangle, viewport = the picture's rectangle) under dynamic rendering into the
// swapchain image's view: one pass (scaling, and the brightness) or, with sharpening, two (scaling into win_mid_, an
// image of the picture's size, then sharpening and the brightness into the target). The indicator square is then a
// vkCmdClearAttachments in the same rendering; the UI overlay follows as before.
//
// The passes' pipelines (one per target colour format) are made by the pipeline worker thread (vk_pipelines.cpp
// pipeline_worker -> run_present_jobs) when a present first needs them, never on the game thread (0.2.1); the window
// shows the blit until they are there (a picture or two). read_window_rgba waits for them (the same picture in every
// run). With the defaults nothing here makes or allocates anything.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "stall_marker.h"
#include "vk_internal.h"

namespace fzgx::render::vk {

namespace {

// SPIR-V generated at build time by glslc (src/render/CMakeLists.txt) from src/render/shaders
const uint32_t kPostVert[] =
#include "post_vert.inc"
    ;
const uint32_t kPresentFrag[] =
#include "present_frag.inc"
    ;

// present.frag's push constants
struct WinPC {
  float rect[4];    // the picture's top left corner (gl_FragCoord units), 1 (y grows downwards), 0
  float size[4];    // the picture's width and height in the target, the source's width and height
  float params[4];  // sharpening strength 0..1, the brightness exponent, 0, 0
  uint32_t info[4];  // the pass (0 scale, 1 sharpen), the filter (0 smooth, 1 area, 2 sharp), brightness on, 0
};
static_assert(sizeof(WinPC) == 64);

const char* format_name(VkFormat f) {
  return f == VK_FORMAT_R8G8B8A8_UNORM ? "RGBA8" : f == VK_FORMAT_B8G8R8A8_UNORM ? "BGRA8" : "another format";
}

// The presentation's options the blit cannot do: area scaling, sharpening, brightness.
bool needs_passes(const Presentation& p) {
  return p.filter == ScaleFilter::Area || p.sharpen_pct > 0 || p.brightness != 0;
}

// One layout transition of a whole colour image (the swapchain's, which has no Image of its own).
void layout_barrier(VkCommandBuffer c, VkImage img, VkImageLayout from, VkImageLayout to) {
  VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
  b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
  b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
  b.oldLayout = from;
  b.newLayout = to;
  b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.image = img;
  b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  d.imageMemoryBarrierCount = 1;
  d.pImageMemoryBarriers = &b;
  vkCmdPipelineBarrier2(c, &d);
}

}  // namespace

// ---- the pipelines ------------------------------------------------------------------------------------------------

// The pipeline worker: every slot asked for (window_pipeline). Clears the request.
void VulkanBackend::run_present_jobs() {
  present_job_ = false;
  for (int slot = 0; slot < kWinSlots; slot++) {
    uint8_t s = kWinWanted;
    if (!win_state_[slot].compare_exchange_strong(s, kPipeMaking, std::memory_order_acq_rel)) continue;
    const auto t0 = std::chrono::steady_clock::now();
    worker_test_delay(1);  // (development: FZGX_PIPELINE_DELAY_MS, vk_pipelines.cpp)
    const bool ok = make_window_pipeline(slot);
    const uint64_t ns =
        (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
    win_ns_.fetch_add(ns, std::memory_order_relaxed);
    const VkFormat f = slot == 0 ? VK_FORMAT_R8G8B8A8_UNORM
                       : slot == 1 ? VK_FORMAT_B8G8R8A8_UNORM
                                   : (VkFormat)win_other_format_.load();
    if (ok)
      std::fprintf(stderr, "render: window picture: the pipeline for %s targets made in %.1f ms on the pipeline worker "
                           "thread\n", format_name(f), (double)ns / 1e6);
    else
      std::fprintf(stderr, "render: window picture: the pipeline for %s targets could not be made (the window keeps "
                           "smooth scaling without sharpening and brightness)\n", format_name(f));
    {
      std::lock_guard<std::mutex> lk(pipe_mutex_);  // (a waiting game thread checks the state under the mutex)
      win_state_[slot].store(ok ? kPipeMade : kWinFailed, std::memory_order_release);
    }
    pipe_cv_.notify_all();
  }
}

// present.frag with post.vert for colour attachments of slot's format (any thread; the layout and shader modules are
// made by the first call).
bool VulkanBackend::make_window_pipeline(int slot) {
  std::lock_guard<std::mutex> lk(win_mutex_);
  if (!win_layout_) {
    if (!win_set_layout_) {
      VkDescriptorSetLayoutBinding b{};
      b.binding = 0;
      b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      b.descriptorCount = 1;
      b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
      VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
      ci.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
      ci.bindingCount = 1;
      ci.pBindings = &b;
      if (vkCreateDescriptorSetLayout(dev_, &ci, nullptr, &win_set_layout_) != VK_SUCCESS) return false;
    }
    VkPushConstantRange pr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(WinPC)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &win_set_layout_;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &pr;
    if (vkCreatePipelineLayout(dev_, &pl, nullptr, &win_layout_) != VK_SUCCESS) {
      win_layout_ = VK_NULL_HANDLE;
      return false;
    }
  }
  if (!win_vs_) win_vs_ = make_shader(kPostVert, sizeof kPostVert);
  if (!win_fs_) win_fs_ = make_shader(kPresentFrag, sizeof kPresentFrag);
  if (!win_vs_ || !win_fs_) return false;
  VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                           {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
  st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  st[0].module = win_vs_;
  st[0].pName = "main";
  st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  st[1].module = win_fs_;
  st[1].pName = "main";
  VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  vp.viewportCount = vp.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.cullMode = VK_CULL_MODE_NONE;
  rs.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState cba{};
  cba.colorWriteMask = 15;
  VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  cb.attachmentCount = 1;
  cb.pAttachments = &cba;
  VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  ds.dynamicStateCount = 2;
  ds.pDynamicStates = dyn;
  const VkFormat cf = slot == 0 ? VK_FORMAT_R8G8B8A8_UNORM
                      : slot == 1 ? VK_FORMAT_B8G8R8A8_UNORM
                                  : (VkFormat)win_other_format_.load();
  VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  ri.colorAttachmentCount = 1;
  ri.pColorAttachmentFormats = &cf;
  VkGraphicsPipelineCreateInfo pci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  pci.pNext = &ri;
  pci.stageCount = 2;
  pci.pStages = st;
  pci.pVertexInputState = &vi;
  pci.pInputAssemblyState = &ia;
  pci.pViewportState = &vp;
  pci.pRasterizationState = &rs;
  pci.pMultisampleState = &ms;
  pci.pColorBlendState = &cb;
  pci.pDynamicState = &ds;
  pci.layout = win_layout_;
  VkPipeline p = VK_NULL_HANDLE;
  if (vkCreateGraphicsPipelines(dev_, VK_NULL_HANDLE, 1, &pci, nullptr, &p) != VK_SUCCESS) return false;
  win_pipes_[slot].store(p, std::memory_order_release);
  pipe_count_.fetch_add(1, std::memory_order_relaxed);
  return true;
}

VkPipeline VulkanBackend::window_pipeline(VkFormat format, bool wait) {
  int slot = format == VK_FORMAT_R8G8B8A8_UNORM ? 0 : format == VK_FORMAT_B8G8R8A8_UNORM ? 1 : 2;
  if (slot == 2) {  // another swapchain format: the third slot, if it is free or has this format
    int none = 0;
    if (!win_other_format_.compare_exchange_strong(none, (int)format) && none != (int)format) return VK_NULL_HANDLE;
  }
  uint8_t s = win_state_[slot].load(std::memory_order_acquire);
  if (s == kPipeMade) return win_pipes_[slot].load(std::memory_order_acquire);
  if (s == kWinFailed) return VK_NULL_HANDLE;
  if (s == kWinNone && pipe_worker_running_) {
    uint8_t none = kWinNone;
    if (win_state_[slot].compare_exchange_strong(none, kWinWanted, std::memory_order_acq_rel)) {
      {
        std::lock_guard<std::mutex> lk(pipe_mutex_);
        present_job_ = true;
      }
      pipe_cv_.notify_all();
    }
  }
  if (!wait) return VK_NULL_HANDLE;
  if (pipe_worker_running_) {
    const stall::Block waiting("vk window picture wait (the worker thread is making its pipeline)");
    std::unique_lock<std::mutex> lk(pipe_mutex_);
    pipe_cv_.wait(lk, [&] {
      const uint8_t now = win_state_[slot].load(std::memory_order_acquire);
      return now == kPipeMade || now == kWinFailed || pipe_finished_;
    });
  }
  // no worker (it could not start, or it stopped): made here (development readbacks only; a window waits for the
  // worker instead: wait is false there)
  s = win_state_[slot].load(std::memory_order_acquire);
  if (s == kWinNone || s == kWinWanted) {
    if (win_state_[slot].compare_exchange_strong(s, kPipeMaking, std::memory_order_acq_rel)) {
      const bool ok = make_window_pipeline(slot);
      std::lock_guard<std::mutex> lk(pipe_mutex_);
      win_state_[slot].store(ok ? kPipeMade : kWinFailed, std::memory_order_release);
    }
  }
  return win_state_[slot].load(std::memory_order_acquire) == kPipeMade ? win_pipes_[slot].load() : VK_NULL_HANDLE;
}

void VulkanBackend::destroy_window_passes() {
  destroy_image(win_mid_);
  destroy_image(win_read_);
  destroy_buffer(win_dump_buf_);
  for (auto& p : win_pipes_)
    if (VkPipeline q = p.exchange(VK_NULL_HANDLE)) vkDestroyPipeline(dev_, q, nullptr);
  for (auto& s : win_state_) s = kWinNone;
  for (VkShaderModule* m : {&win_vs_, &win_fs_})
    if (*m) vkDestroyShaderModule(dev_, *m, nullptr), *m = VK_NULL_HANDLE;
  if (win_layout_) vkDestroyPipelineLayout(dev_, win_layout_, nullptr), win_layout_ = VK_NULL_HANDLE;
  if (win_set_layout_) vkDestroyDescriptorSetLayout(dev_, win_set_layout_, nullptr), win_set_layout_ = VK_NULL_HANDLE;
}

// ---- the picture ----------------------------------------------------------------------------------------------------

void VulkanBackend::record_window_picture(VkCommandBuffer c, WindowTarget& t, Image* img, bool square, bool wait) {
  if (!img) return;
  int dw = (int)t.extent.width, dh = (int)t.extent.height;
  // the picture at its display aspect (4:3, 16:9 in the game's wide mode, wider in the ultrawide option's race
  // pictures: the aspect its display copy was made for), with black bars
  const float aspect = img->shown_at > 0.0f ? img->shown_at : display_aspect_;
  if (!cfg_.stretch) {
    if ((float)dw / (float)dh > aspect)
      dw = (int)((float)dh * aspect + 0.5f);
    else
      dh = (int)((float)dw / aspect + 0.5f);
  }
  const int dx = ((int)t.extent.width - dw) / 2, dy = ((int)t.extent.height - dh) / 2;
  const VkImageSubresourceRange rr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  const uint32_t indicator = square ? indicator_.load() : 0;

  // the window passes: when an option needs them and their pipelines are there
  const Presentation p = presentation_;
  if (needs_passes(p) && t.view && dw > 0 && dh > 0) {  // (no view of the target: the blit)
    const bool sharpen = p.sharpen_pct > 0;
    const VkPipeline pipe = window_pipeline(t.format, wait);
    const VkPipeline mid_pipe = sharpen && pipe ? window_pipeline(VK_FORMAT_R8G8B8A8_UNORM, wait) : VK_NULL_HANDLE;
    bool mid_ok = !sharpen || mid_pipe;
    if (pipe && mid_ok && sharpen && (!win_mid_.img || (int)win_mid_.w != dw || (int)win_mid_.h != dh)) {
      destroy_later(win_mid_);  // (the GPU may still read it: freed when this frame context comes round again)
      win_mid_ = make_image((uint32_t)dw, (uint32_t)dh, 1, VK_FORMAT_R8G8B8A8_UNORM,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                            VK_IMAGE_ASPECT_COLOR_BIT);
      mid_ok = win_mid_.img != VK_NULL_HANDLE;
    }
    if (pipe && mid_ok) {
      const uint32_t filter = p.filter == ScaleFilter::Area ? 1u : p.filter == ScaleFilter::Nearest ? 2u : 0u;
      const bool bright = p.brightness != 0;
      const float exponent = bright ? (float)(1.0 / std::pow(1.5, (double)p.brightness / 50.0)) : 1.0f;
      const float strength = (float)p.sharpen_pct / 100.0f;
      barrier(c, *img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      // one full-picture pass of `pl` from `src` (sampled bilinearly by the smooth filter) into `view`; `with_square`:
      // the target (else the intermediate image)
      const auto pass = [&](VkPipeline pl, VkImageView view, VkExtent2D area, VkImageView src, const VkRect2D& r,
                            const WinPC& pc, bool with_square) {
        VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        ca.imageView = view;
        ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        // (the window: the black bars of the clear stay; the intermediate image: every pixel is written)
        ca.loadOp = with_square ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        ri.renderArea = {{0, 0}, area};
        ri.layerCount = 1;
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &ca;
        vkCmdBeginRendering(c, &ri);
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pl);
        const VkViewport vp{(float)r.offset.x, (float)r.offset.y, (float)r.extent.width, (float)r.extent.height, 0.0f,
                            1.0f};
        vkCmdSetViewport(c, 0, 1, &vp);
        vkCmdSetScissor(c, 0, 1, &r);
        const VkDescriptorImageInfo ii{linear_clamp_, src, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstBinding = 0;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &ii;
        vkCmdPushDescriptorSetKHR(c, VK_PIPELINE_BIND_POINT_GRAPHICS, win_layout_, 0, 1, &w);
        vkCmdPushConstants(c, win_layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdDraw(c, 3, 1, 0, 0);
        // diagnostics: the indicator square (set_indicator) in the picture's top right corner, as the blit draws it
        if (with_square && indicator != 0 && dw >= 64 && dh >= 64) {
          const int s = std::max(8, dh / 24);
          VkClearAttachment ca2{};
          ca2.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
          ca2.colorAttachment = 0;
          ca2.clearValue.color.float32[0] = (float)((indicator >> 16) & 0xFF) / 255.0f;
          ca2.clearValue.color.float32[1] = (float)((indicator >> 8) & 0xFF) / 255.0f;
          ca2.clearValue.color.float32[2] = (float)(indicator & 0xFF) / 255.0f;
          ca2.clearValue.color.float32[3] = 1.0f;
          const VkClearRect cr{{{dx + dw - 2 * s, dy + s}, {(uint32_t)s, (uint32_t)s}}, 0, 1};
          vkCmdClearAttachments(c, 1, &ca2, 1, &cr);
        }
        vkCmdEndRendering(c);
      };
      const VkRect2D rect{{dx, dy}, {(uint32_t)dw, (uint32_t)dh}};
      WinPC pc{};
      pc.rect[2] = 1.0f;
      pc.params[0] = strength;
      pc.params[1] = exponent;
      pc.info[1] = filter;
      if (sharpen) {  // scaling into the intermediate image, read 1:1 by the sharpening pass
        pc.size[0] = (float)dw, pc.size[1] = (float)dh, pc.size[2] = (float)img->w, pc.size[3] = (float)img->h;
        win_mid_.layout = VK_IMAGE_LAYOUT_UNDEFINED;  // (every pixel is written)
        barrier(c, win_mid_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        pass(mid_pipe, win_mid_.view, {(uint32_t)dw, (uint32_t)dh}, img->view, {{0, 0}, {(uint32_t)dw, (uint32_t)dh}},
             pc, false);
        barrier(c, win_mid_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        pc.size[2] = (float)dw, pc.size[3] = (float)dh;
        pc.info[0] = 1;
      } else {
        pc.size[0] = (float)dw, pc.size[1] = (float)dh, pc.size[2] = (float)img->w, pc.size[3] = (float)img->h;
      }
      pc.rect[0] = (float)dx, pc.rect[1] = (float)dy;
      pc.info[2] = bright ? 1u : 0u;
      layout_barrier(c, t.img, t.layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
      t.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      pass(pipe, t.view, t.extent, sharpen ? win_mid_.view : img->view, rect, pc, true);
      invalidate_state();  // (another pipeline and descriptors were bound)
      return;
    }
  }

  // the blit (before 0.4.0 the only way; with the defaults the window's picture is exactly this)
  barrier(c, *img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  VkImageBlit blit{};
  blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  blit.srcOffsets[1] = {(int32_t)img->w, (int32_t)img->h, 1};
  blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  blit.dstOffsets[0] = {dx, dy, 0};
  blit.dstOffsets[1] = {dx + dw, dy + dh, 1};
  vkCmdBlitImage(c, img->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                 &blit, cfg_.linear_scaling ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
  barrier(c, *img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  // diagnostics: the indicator square (set_indicator) in the picture's top right corner
  if (const uint32_t rgb = indicator; rgb != 0 && dw >= 64 && dh >= 64) {
    if (!mark_.img) {
      mark_ = make_image(1, 1, 1, VK_FORMAT_R8G8B8A8_UNORM,
                         VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                         VK_IMAGE_ASPECT_COLOR_BIT);
    }
    if (mark_.img) {
      barrier(c, mark_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
      VkClearColorValue col{};
      col.float32[0] = (float)((rgb >> 16) & 0xFF) / 255.0f;
      col.float32[1] = (float)((rgb >> 8) & 0xFF) / 255.0f;
      col.float32[2] = (float)(rgb & 0xFF) / 255.0f;
      col.float32[3] = 1.0f;
      vkCmdClearColorImage(c, mark_.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &col, 1, &rr);
      barrier(c, mark_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
      const int s = std::max(8, dh / 24);
      VkImageBlit mb{};
      mb.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      mb.srcOffsets[1] = {1, 1, 1};
      mb.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      mb.dstOffsets[0] = {dx + dw - 2 * s, dy + s, 0};
      mb.dstOffsets[1] = {dx + dw - s, dy + 2 * s, 1};
      vkCmdBlitImage(c, mark_.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                     &mb, VK_FILTER_NEAREST);
    }
  }
}

// render.h read_window_rgba: the picture of the last present composed for a window of ww x wh, as present_to_window
// composes it (no UI overlay, no indicator square), into win_read_ and read back.
bool VulkanBackend::read_window_rgba(int ww, int wh, std::vector<uint8_t>& rgba, int& w, int& h) {
  if (ww <= 0 || wh <= 0) return false;
  end_rendering();
  Image* img = nullptr;
  if (!(presented_ && shown_black_) && have_display_) {
    auto it = displays_.find(presented_ && shown_ ? shown_ : last_display_);
    if (it != displays_.end()) img = &it->second;
  }
  if (!win_read_.img || (int)win_read_.w != ww || (int)win_read_.h != wh) {
    destroy_later(win_read_);
    win_read_ = make_image((uint32_t)ww, (uint32_t)wh, 1, VK_FORMAT_R8G8B8A8_UNORM,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                               VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT);
    if (!win_read_.img) return false;
  }
  VkCommandBuffer c = cmd();
  win_read_.layout = VK_IMAGE_LAYOUT_UNDEFINED;  // (cleared below)
  barrier(c, win_read_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  VkClearColorValue black{};
  const VkImageSubresourceRange rr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdClearColorImage(c, win_read_.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &rr);
  WindowTarget t;
  t.img = win_read_.img;
  t.view = win_read_.view;
  t.format = VK_FORMAT_R8G8B8A8_UNORM;
  t.extent = {(uint32_t)ww, (uint32_t)wh};
  t.layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  record_window_picture(c, t, img, false, true);
  win_read_.layout = t.layout;
  w = ww;
  h = wh;
  return readback(win_read_, 0, 0, ww, wh, rgba);
}

// ---- development: FZGX_VK_WINDOW_DUMP -------------------------------------------------------------------------------

const char* VulkanBackend::window_dump_path() {
  static const char* const path = [] {
    const char* e = std::getenv("FZGX_VK_WINDOW_DUMP");
    return e && *e ? e : nullptr;
  }();
  return path;
}

// Records the copy of the swapchain image `img` (in `layout`, which it is in again afterwards) into win_dump_buf_;
// false: this present is not written ("%d" and no UI overlay, or no buffer).
bool VulkanBackend::record_window_dump(VkCommandBuffer c, VkImage img, VkImageLayout layout, bool ui) {
  const char* path = window_dump_path();
  const bool ui_only = std::strstr(path, "%d") != nullptr;
  if (ui_only && !ui) return false;
  const VkDeviceSize bytes = (VkDeviceSize)sc_extent_.width * sc_extent_.height * 4;
  if (win_dump_buf_.size < bytes) {
    destroy_buffer(win_dump_buf_);  // (every earlier copy into it was waited for)
    win_dump_buf_ = make_buffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
    if (!win_dump_buf_.buf) return false;
  }
  if (ui_only) {
    char name[1024];
    std::snprintf(name, sizeof name, path, win_dump_count_++);
    win_dump_file_ = name;
  } else {
    win_dump_file_ = path;
  }
  layout_barrier(c, img, layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  VkBufferImageCopy region{};
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.imageExtent = {sc_extent_.width, sc_extent_.height, 1};
  vkCmdCopyImageToBuffer(c, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, win_dump_buf_.buf, 1, &region);
  layout_barrier(c, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, layout);
  return true;
}

void VulkanBackend::write_window_dump() {
  const int w = (int)sc_extent_.width, h = (int)sc_extent_.height;
  vmaInvalidateAllocation(vma_, win_dump_buf_.alloc, 0, (VkDeviceSize)w * h * 4);
  std::vector<uint8_t> px(win_dump_buf_.map, win_dump_buf_.map + (size_t)w * h * 4);
  const bool bgra = sc_format_ == VK_FORMAT_B8G8R8A8_UNORM || sc_format_ == VK_FORMAT_B8G8R8A8_SRGB;
  for (size_t i = 0; i < px.size(); i += 4) {
    if (bgra) std::swap(px[i], px[i + 2]);
    px[i + 3] = 255;
  }
  write_png(win_dump_file_, px.data(), w, h);
}

}  // namespace fzgx::render::vk
