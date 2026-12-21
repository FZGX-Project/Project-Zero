// Vulkan backend: edge smoothing - MSAA and supersampling of the EFB (docs/RENDERER.md "Edge smoothing").
//
// With 2, 4 or 8 samples the draws and clears render into multisampled images (efb_ms_color_ RGBA8, efb_ms_depth_ D32F)
// instead of the single-sample EFB images. Those (efb_color_ / efb_depth_) stay what everything that reads the EFB
// reads - texture and display copies (run_copy), peeks (snapshot_efb), read_efb_rgba - and receive the resolve of the
// multisampled ones right before such a read: an empty rendering pass that loads the multisampled images and resolves
// them at its end (colour: the average of the samples; depth: sample 0, a depth one of the pixel's surfaces really has
// there - an average of depths would be a depth nothing has, and only sample 0 is a resolve mode every device offers).
// The pass covers only the part the reader needs (a copy's source rectangle) and is skipped when no draw or clear came
// since a resolve of that part (efb_resolve.h ResolvedArea, one for colour and one for depth). Depth is resolved only
// for the readers of depth (copies of a Z format, peeks): the game's copies are nearly all of colour, and the depth
// samples are the larger half of the pass's work (about 3 of its 7 ms a frame at 2x with 4 samples on a MacBook Neo). The multisampled images keep their contents across
// frames and copies like the console's EFB (load and store, never an undefined layout after their first clear).
//
// Supersampling is multisampling with sample shading (minSampleShading 1): the pixel shader runs for every sample, so
// that the edges an alpha test cuts out of a texture (fences, plants, the crowd) are smoothed too; it needs the device
// feature sampleRateShading (else it is MSAA). The sample count and the sample shading are pipeline state: each sample
// mode has its own table of pipelines (vk_pipelines.cpp). Sample shading alone lets a driver interpolate the shader's
// inputs once per pixel (Mesa's drivers do: every sample then reads the same texel); on Linux supersampling's pipelines
// use gx.frag's PER_SAMPLE versions, whose inputs are interpolated at each sample (Windows: the same shaders as MSAA).
//
// A change (set_samples, then set_scale from render.cpp's apply_efb_size, which calls both between two frames or right
// after a display copy) makes the EFB again with its contents lost, like a change of the internal resolution, and makes
// the draws use the new mode's pipelines, which the worker thread makes (vk_pipelines.cpp use_sample_mode) - started
// already by prepare_samples when the setting changed, so that the in-game menu can wait for them before the game goes
// on (render.h wait_pipelines_ready).
#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "vk_internal.h"

namespace fzgx::render::vk {

int VulkanBackend::supported_samples(int samples) const {
  if (samples <= 1 || !phys_) return 1;
  VkSampleCountFlags counts = props_.limits.framebufferColorSampleCounts & props_.limits.framebufferDepthSampleCounts;
  // (and what the EFB's two formats offer as optimal images that are rendered to)
  for (const auto& [fmt, usage] : {std::pair{VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT},
                                   std::pair{VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT}}) {
    VkImageFormatProperties ip{};
    if (vkGetPhysicalDeviceImageFormatProperties(phys_, fmt, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                                                 usage | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &ip) == VK_SUCCESS)
      counts &= ip.sampleCounts;
  }
  for (int n = std::min(samples, 8); n > 1; n /= 2)
    if (counts & (VkSampleCountFlags)n) return n;
  return 1;
}

bool VulkanBackend::set_samples(int samples, bool sample_shading) {
  const int want = samples == 2 || samples == 4 || samples == 8 ? samples : 1;
  const int n = supported_samples(want);
  const bool shading = n > 1 && sample_shading && feats_.sampleRateShading;
  // Said once per request: render.cpp gives the same request again at every remake of the EFB (another internal
  // resolution or window size), which says nothing new. A new request says it, also when the GPU's limit makes it run
  // the same as the one before (MSAA 8x, then 4x, then 8x again on a GPU that offers 4 samples: the second 8x runs as
  // the 4x before it).
  const bool new_request = want != asked_samples_ || sample_shading != asked_shading_;
  asked_samples_ = want;
  asked_shading_ = sample_shading;
  if (new_request && (n != want || (sample_shading && want > 1 && !shading)))
    std::printf("render: edge smoothing: %d samples%s asked for, the GPU offers %d%s\n", want,
                sample_shading ? " with sample shading" : "", n,
                sample_shading && want > 1 && !shading ? " without sample shading" : "");
  samples_req_ = n;
  shading_req_ = shading;
  return samples_req_ != samples_ || shading_req_ != sample_shading_;
}

void VulkanBackend::prepare_samples(int samples, bool sample_shading) {
  // the sample mode set_samples will choose for this request (the GPU's limits, as there)
  const int n = supported_samples(samples == 2 || samples == 4 || samples == 8 ? samples : 1);
  const uint32_t mode = sample_mode(n, n > 1 && sample_shading && feats_.sampleRateShading);
  if (!pipe_table_) return;  // (no pipelines yet: init makes them for the EFB it makes)
  pipe_wanted_mode_ = mode;
  prebuild_sample_mode(mode);  // (vk_pipelines.cpp: nothing when its keys are made or being made)
}

bool VulkanBackend::create_efb_ms() {
  efb_ms_color_ = Image{};
  efb_ms_depth_ = Image{};
  resolved_.forget();
  resolved_depth_.forget();
  if (samples_ <= 1) return true;
  // development (tests): FZGX_FORCE_EDGE_FAIL=N - the next N multisampled EFBs "cannot be made", as without the video
  // memory for them (edge smoothing then goes off, create_efb_or_off, and is tried again at the next remake)
  static int force_fail = [] {
    const char* e = std::getenv("FZGX_FORCE_EDGE_FAIL");
    return e ? std::atoi(e) : 0;
  }();
  if (force_fail > 0) {
    force_fail--;
    std::fprintf(stderr, "render: FZGX_FORCE_EDGE_FAIL: the multisampled EFB is not made\n");
    return false;
  }
  const uint32_t w = efb_color_.w, h = efb_color_.h, n = (uint32_t)samples_;
  // (transfer dst: the first clear; never sampled: everything reads the resolved images)
  efb_ms_color_ = make_image(w, h, 1, VK_FORMAT_R8G8B8A8_UNORM,
                             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                             VK_IMAGE_ASPECT_COLOR_BIT, n);
  efb_ms_depth_ = make_image(w, h, 1, VK_FORMAT_D32_SFLOAT,
                             VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                             VK_IMAGE_ASPECT_DEPTH_BIT, n);
  if (!efb_ms_color_.img || !efb_ms_depth_.img) {
    destroy_later(efb_ms_color_);
    destroy_later(efb_ms_depth_);
    return false;
  }
  // cleared like the single-sample images (create_efb): black with alpha 1, depth 1 - the two agree, nothing to resolve
  VkCommandBuffer c = cmd();
  barrier(c, efb_ms_color_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  barrier(c, efb_ms_depth_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  VkClearColorValue cc{};
  cc.float32[3] = 1.0f;
  const VkImageSubresourceRange cr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdClearColorImage(c, efb_ms_color_.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc, 1, &cr);
  const VkClearDepthStencilValue dc{1.0f, 0};
  const VkImageSubresourceRange dr{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
  vkCmdClearDepthStencilImage(c, efb_ms_depth_.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &dc, 1, &dr);
  resolved_.add(efb_gen_, {0, 0, (int)w, (int)h});
  resolved_depth_.add(efb_gen_, {0, 0, (int)w, (int)h});
  return true;
}

bool VulkanBackend::create_efb_or_off() {
  if (create_efb()) return true;
  if (samples_ == 1) return false;
  // the multisampled images could not be made (video memory): the EFB without edge smoothing
  std::fprintf(stderr, "render: edge smoothing (%d samples) is off: its EFB could not be made\n", samples_);
  destroy_efb();
  samples_ = samples_req_ = 1;
  sample_shading_ = shading_req_ = false;
  use_sample_mode(0);  // (before the pipelines exist, at init, nothing to do: they start with samples_)
  return create_efb();
}

void VulkanBackend::resolve_efb(const EfbRect& want, bool depth) {
  if (!efb_ms_color_.img) return;
  const EfbRect r{std::clamp(want.x0, 0, (int)efb_color_.w), std::clamp(want.y0, 0, (int)efb_color_.h),
                  std::clamp(want.x1, 0, (int)efb_color_.w), std::clamp(want.y1, 0, (int)efb_color_.h)};
  if (r.empty()) return;
  const bool color = !resolved_.covers(efb_gen_, r);
  depth = depth && !resolved_depth_.covers(efb_gen_, r);
  if (!color && !depth) return;
  end_rendering();
  VkCommandBuffer c = cmd();
  VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
  ri.renderArea = {{r.x0, r.y0}, {(uint32_t)(r.x1 - r.x0), (uint32_t)(r.y1 - r.y0)}};
  ri.layerCount = 1;
  VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  if (color) {
    barrier(c, efb_ms_color_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    barrier(c, efb_color_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    ca.imageView = efb_ms_color_.view;
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ca.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
    ca.resolveImageView = efb_color_.view;
    ca.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
  }
  VkRenderingAttachmentInfo da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  if (depth) {
    barrier(c, efb_ms_depth_, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    barrier(c, efb_depth_, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    da.imageView = efb_ms_depth_.view;
    da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    da.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;  // (every Vulkan 1.2 device offers it for depth)
    da.resolveImageView = efb_depth_.view;
    da.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    ri.pDepthAttachment = &da;
  }
  vkCmdBeginRendering(c, &ri);  // no draws: the pass only resolves at its end
  vkCmdEndRendering(c);
  if (color) resolved_.add(efb_gen_, r);
  if (depth) resolved_depth_.add(efb_gen_, r);
  timing_mut().efb_resolves++;
}

}  // namespace fzgx::render::vk
