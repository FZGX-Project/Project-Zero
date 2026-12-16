// Vulkan backend: post-process smoothing of the display copies (render.h PostAA; docs/RENDERER.md "Post-process
// smoothing (FXAA, SMAA)"). With a mode on, copy_to_display makes its copy into post_src_ (an image of the display
// copy's size) and post_aa_run draws the smoothed picture from there into the display image, so the window, frame
// dumps, readbacks, thumbnails and the in-game menu's paused picture all show it. With it off nothing here runs.
//
// FXAA: one pass (post.vert + fxaa.frag). SMAA 1x: three passes (smaa.vert + smaa.frag, SMAA_PASS 0 / 1 / 2): luma
// edges into post_edges_ (RG8, cleared to 0 first: the pass discards pixels without an edge), blending weights into
// post_blend_ (RGBA8, every pixel written), neighbourhood blending into the display image.
//
// What a mode needs once - FXAA its pipeline, SMAA its three pipelines and its area and search textures - is made by
// the pipeline worker thread (vk_pipelines.cpp) as soon as the mode is set (set_post_aa: the launcher, the in-game
// menu, Config::post_aa at the start), not by the game thread at the mode's first display copy: with a cold driver
// shader cache that took 271 ms, a freeze when a player turned FXAA or SMAA on. Until the worker has them the display
// copies of a window stay unsmoothed (a picture or two at most; the in-game menu waits for them before the game goes
// on: render.h wait_pipelines_ready); a headless run, or one in virtual time (Config::deterministic: also a window's),
// waits for them at the display copy instead, so that its pictures are the same in every run. The game thread only
// uploads SMAA's textures (recorded with the first display copy that uses them). A mode whose things cannot be made is
// reported once and stays unsmoothed (Backend::mark_post_aa_failed); the other mode still works. The images of the
// passes are made at the first display copy that needs them and again when the display copy changes size.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "stall_marker.h"
#include "vk_internal.h"

// SMAA's precomputed area (160x560 RG8) and search (64x16 R8) textures (third_party/smaa/Textures, unchanged data)
#include "Textures/AreaTex.h"
#include "Textures/SearchTex.h"

namespace fzgx::render::vk {

namespace {

// SPIR-V generated at build time by glslc (src/render/CMakeLists.txt) from src/render/shaders
const uint32_t kPostVert[] =
#include "post_vert.inc"
    ;
const uint32_t kFxaaFrag[] =
#include "fxaa_frag.inc"
    ;
const uint32_t kSmaaVert0[] =
#include "smaa_vert0.inc"
    ;
const uint32_t kSmaaVert1[] =
#include "smaa_vert1.inc"
    ;
const uint32_t kSmaaVert2[] =
#include "smaa_vert2.inc"
    ;
const uint32_t kSmaaFrag0[] =
#include "smaa_frag0.inc"
    ;
const uint32_t kSmaaFrag1[] =
#include "smaa_frag1.inc"
    ;
const uint32_t kSmaaFrag2[] =
#include "smaa_frag2.inc"
    ;

// The pipelines (VulkanBackend::post_pipes_): FXAA, then SMAA's three passes.
enum : int { kFxaa, kSmaaEdges, kSmaaWeights, kSmaaBlend };

}  // namespace

// ---- what a mode needs once: made by the worker (by the game thread: no worker, headless or virtual time) -----------

namespace {

const char* post_name(int which) { return which ? "SMAA" : "FXAA"; }
PostAA post_mode_of(int which) { return which ? PostAA::SMAA : PostAA::FXAA; }

// Development (tests): FZGX_FORCE_SMAA_FAIL=1 - SMAA's textures "cannot be made" (as on a GPU without the memory for
// them), so that SMAA is reported unavailable while FXAA keeps working.
bool force_smaa_fail() {
  const char* e = std::getenv("FZGX_FORCE_SMAA_FAIL");
  return e && e[0] && e[0] != '0';
}

}  // namespace

void VulkanBackend::request_post_aa(PostAA mode) {
  if (mode == PostAA::Off) return;
  const int which = mode == PostAA::SMAA ? 1 : 0;
  if (post_state_[which].load(std::memory_order_acquire) != kPipeNone) return;  // made, being made, or failed
  {
    // (taken by the worker's loop; without a worker nobody takes it and the game thread makes it at the first use)
    std::lock_guard<std::mutex> lk(pipe_mutex_);
    post_job_[which].store(true, std::memory_order_relaxed);
  }
  pipe_cv_.notify_all();
}

void VulkanBackend::run_post_jobs() {
  for (int which = 0; which < 2; which++)
    if (post_job_[which].exchange(false, std::memory_order_acq_rel)) claim_post_aa(which, true);
}

bool VulkanBackend::claim_post_aa(int which, bool worker) {
  uint8_t s = kPipeNone;
  if (!post_state_[which].compare_exchange_strong(s, kPipeMaking, std::memory_order_acq_rel)) return false;
  const auto t0 = std::chrono::steady_clock::now();
  if (worker) worker_test_delay(which ? 3 : 1);  // (development: FZGX_PIPELINE_DELAY_MS, vk_pipelines.cpp)
  const char* missing = nullptr;
  if (!make_post_pipelines(which))
    missing = which ? "its pipelines" : "its pipeline";
  else if (which == 1 && !make_smaa_textures())
    missing = "its textures";
  const uint64_t ns =
      (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
  post_ns_[which].store(ns, std::memory_order_relaxed);
  if (missing) {
    std::fprintf(stderr, "render: post-process smoothing: %s is not available (%s could not be made)\n",
                 post_name(which), missing);
    mark_post_aa_failed(post_mode_of(which));
  } else {
    std::fprintf(stderr, "render: post-process smoothing: %s made in %.1f ms on %s\n",
                 which ? "SMAA's 3 pipelines and 2 textures" : "FXAA's pipeline", (double)ns / 1e6,
                 worker ? "the pipeline worker thread" : "the game thread");
  }
  {
    std::lock_guard<std::mutex> lk(pipe_mutex_);  // (a waiting game thread checks the state under the mutex)
    post_state_[which].store(missing ? kPostFailed : kPipeMade, std::memory_order_release);
  }
  pipe_cv_.notify_all();
  return true;
}

bool VulkanBackend::post_aa_pending() const {
  const PostAA m = (PostAA)post_request_.load(std::memory_order_relaxed);
  if (m == PostAA::Off || !pipe_worker_running_) return false;
  const uint8_t s = post_state_[m == PostAA::SMAA ? 1 : 0].load(std::memory_order_acquire);
  return s == kPipeNone || s == kPipeMaking;
}

bool VulkanBackend::post_aa_ready(PostAA mode) {
  const int which = mode == PostAA::SMAA ? 1 : 0;
  uint8_t s = post_state_[which].load(std::memory_order_acquire);
  if (s == kPipeNone || s == kPipeMaking) {
    if (!headless_ && !cfg_.deterministic && pipe_worker_running_) {
      // a player's window: unsmoothed until the worker has them, the game goes on
      request_post_aa(mode);
      return false;
    }
    // headless or virtual time (Config::deterministic: the same pictures in every run, also in a window) or no worker:
    // made here, or waited for if the worker is making them
    if (claim_post_aa(which, false)) {
      Timing& tm = timing_mut();
      tm.pipelines += which ? 3 : 1;
      tm.pipeline_ns += post_ns_[which].load(std::memory_order_relaxed);
      post_counted_[which] = true;
    } else {
      const auto t0 = std::chrono::steady_clock::now();
      {
        const fzgx::stall::Block waiting("vk post-process smoothing wait (the worker thread is making its pipelines)");
        std::unique_lock<std::mutex> lk(pipe_mutex_);
        pipe_cv_.wait(lk, [&] { return post_state_[which].load(std::memory_order_acquire) >= kPipeMade; });
      }
      Timing& tm = timing_mut();
      tm.pipeline_waits++;
      tm.pipeline_wait_ns += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
                                 std::chrono::steady_clock::now() - t0)
                                 .count();
    }
    s = post_state_[which].load(std::memory_order_acquire);
  }
  if (s != kPipeMade) return false;  // failed (reported once when it happened)
  if (!post_counted_[which]) {  // the worker's: counted as pre-built (render.h Timing)
    post_counted_[which] = true;
    Timing& tm = timing_mut();
    tm.prebuilt_pipelines += which ? 3 : 1;
    tm.prebuilt_ns += post_ns_[which].load(std::memory_order_relaxed);
  }
  if (which == 1 && !smaa_uploaded_) upload_smaa_textures();
  return true;
}

// The images of the passes (made again when the display copy changes size), once the mode's pipelines and textures
// are there. False: the mode cannot run now (not made yet in a window, or it failed); the copy then goes straight
// into the display image.
bool VulkanBackend::post_aa_prepare(uint32_t w, uint32_t h) {
  if (post_aa_failed(post_mode_) || !post_aa_ready(post_mode_)) return false;
  const bool smaa = post_mode_ == PostAA::SMAA;
  constexpr VkImageUsageFlags kUse = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  const auto fit = [&](Image& i, VkFormat fmt) {
    if (i.img && i.w == w && i.h == h) return true;
    destroy_later(i);  // (the GPU may still read it: freed when this frame context comes round again)
    i = make_image(w, h, 1, fmt, kUse, VK_IMAGE_ASPECT_COLOR_BIT);
    return i.img != VK_NULL_HANDLE;
  };
  if (!fit(post_src_, VK_FORMAT_R8G8B8A8_UNORM)) return false;
  if (smaa && (!fit(post_edges_, VK_FORMAT_R8G8_UNORM) || !fit(post_blend_, VK_FORMAT_R8G8B8A8_UNORM))) return false;
  return true;
}

Image* VulkanBackend::post_aa_source(uint32_t w, uint32_t h) {
  post_mode_ = (PostAA)post_request_.load(std::memory_order_relaxed);
  // the pictures of a mode no longer in use go back (the pipelines and SMAA's two small textures stay)
  if (post_mode_ != PostAA::SMAA) destroy_later(post_edges_), destroy_later(post_blend_);
  if (post_mode_ == PostAA::Off) {
    destroy_later(post_src_);
    return nullptr;
  }
  return post_aa_prepare(w, h) ? &post_src_ : nullptr;
}

bool VulkanBackend::make_post_layout() {
  std::lock_guard<std::mutex> lk(post_mutex_);  // (the two modes may be made on two threads at once)
  if (post_layout_) return true;
  if (post_set_layout_) return false;  // (an earlier attempt failed half-way)
  {  // up to 3 textures (push descriptors), the picture's metrics as push constants
    VkDescriptorSetLayoutBinding b[3] = {};
    for (int i = 0; i < 3; i++) {
      b[i].binding = (uint32_t)i;
      b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      b[i].descriptorCount = 1;
      b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    ci.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    ci.bindingCount = 3;
    ci.pBindings = b;
    if (vkCreateDescriptorSetLayout(dev_, &ci, nullptr, &post_set_layout_) != VK_SUCCESS) return false;
    VkPushConstantRange pr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &post_set_layout_;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &pr;
    if (vkCreatePipelineLayout(dev_, &pl, nullptr, &post_layout_) != VK_SUCCESS) {
      post_layout_ = VK_NULL_HANDLE;
      return false;
    }
  }
  return true;
}

// FXAA's pipeline (which 0: post_pipes_[0]) or SMAA's three (which 1: post_pipes_[1..3]) with their shader modules.
bool VulkanBackend::make_post_pipelines(int which) {
  if (!make_post_layout()) return false;
  const int first = which ? kSmaaEdges : kFxaa, end = which ? kSmaaBlend + 1 : kFxaa + 1;
  const struct {
    const uint32_t* code;
    size_t bytes;
  } vs[4] = {{kPostVert, sizeof kPostVert}, {kSmaaVert0, sizeof kSmaaVert0}, {kSmaaVert1, sizeof kSmaaVert1},
             {kSmaaVert2, sizeof kSmaaVert2}},
    fs[4] = {{kFxaaFrag, sizeof kFxaaFrag}, {kSmaaFrag0, sizeof kSmaaFrag0}, {kSmaaFrag1, sizeof kSmaaFrag1},
             {kSmaaFrag2, sizeof kSmaaFrag2}};
  for (int i = first; i < end; i++) {
    post_vs_[i] = make_shader(vs[i].code, vs[i].bytes);
    post_fs_[i] = make_shader(fs[i].code, fs[i].bytes);
    if (!post_vs_[i] || !post_fs_[i]) return false;
  }
  VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                           {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
  st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  st[0].pName = "main";
  st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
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
  for (int i = first; i < end; i++) {
    st[0].module = post_vs_[i];
    st[1].module = post_fs_[i];
    const VkFormat cf = i == kSmaaEdges ? VK_FORMAT_R8G8_UNORM : VK_FORMAT_R8G8B8A8_UNORM;
    cba.colorWriteMask = i == kSmaaEdges ? 3u : 15u;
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
    pci.layout = post_layout_;
    if (vkCreateGraphicsPipelines(dev_, VK_NULL_HANDLE, 1, &pci, nullptr, &post_pipes_[i]) != VK_SUCCESS) {
      post_pipes_[i] = VK_NULL_HANDLE;
      return false;
    }
  }
  return true;
}

// SMAA's area and search textures: their images and their data in a staging buffer (any thread: the worker); the game
// thread records the upload at the first display copy with SMAA (upload_smaa_textures).
bool VulkanBackend::make_smaa_textures() {
  if (force_smaa_fail()) return false;  // (development: FZGX_FORCE_SMAA_FAIL)
  constexpr VkImageUsageFlags kUse = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  smaa_area_ = make_image(AREATEX_WIDTH, AREATEX_HEIGHT, 1, VK_FORMAT_R8G8_UNORM, kUse, VK_IMAGE_ASPECT_COLOR_BIT);
  smaa_search_ = make_image(SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, 1, VK_FORMAT_R8_UNORM, kUse, VK_IMAGE_ASPECT_COLOR_BIT);
  if (!smaa_area_.img || !smaa_search_.img) return false;
  smaa_stage_ = make_buffer(sizeof areaTexBytes + sizeof searchTexBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
  if (!smaa_stage_.buf) return false;
  std::memcpy(smaa_stage_.map, areaTexBytes, sizeof areaTexBytes);
  std::memcpy(smaa_stage_.map + sizeof areaTexBytes, searchTexBytes, sizeof searchTexBytes);
  return true;
}

// ... uploaded once through the staging buffer (freed with this frame context).
void VulkanBackend::upload_smaa_textures() {
  smaa_uploaded_ = true;
  const Buffer stage = smaa_stage_;
  fr().dead_buffers.push_back(smaa_stage_);
  smaa_stage_ = Buffer{};
  VkCommandBuffer u = up_cmd();  // (submitted before this frame's draw commands)
  VkDeviceSize off = 0;
  for (Image* img : {&smaa_area_, &smaa_search_}) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img->img;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(u, &dep);
    VkBufferImageCopy region{};
    region.bufferOffset = off;
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {img->w, img->h, 1};
    vkCmdCopyBufferToImage(u, stage.buf, img->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    b.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier2(u, &dep);
    img->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    off += sizeof areaTexBytes;
  }
}

// One full-target pass: `pipe` draws into `dst` from the textures `src` (bindings 0, 1, 2; null: none). `clear`: the
// target starts as 0 (SMAA's edges), else every pixel is written.
void VulkanBackend::post_pass(int pipe, Image& dst, Image* const src[3], bool clear) {
  VkCommandBuffer cb = cmd();
  dst.layout = VK_IMAGE_LAYOUT_UNDEFINED;  // previous contents are replaced
  barrier(cb, dst, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  ca.imageView = dst.view;
  ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  ca.loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
  ri.renderArea = {{0, 0}, {dst.w, dst.h}};
  ri.layerCount = 1;
  ri.colorAttachmentCount = 1;
  ri.pColorAttachments = &ca;
  vkCmdBeginRendering(cb, &ri);
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, post_pipes_[pipe]);
  const VkViewport vp{0.0f, 0.0f, (float)dst.w, (float)dst.h, 0.0f, 1.0f};
  const VkRect2D sc{{0, 0}, {dst.w, dst.h}};
  vkCmdSetViewport(cb, 0, 1, &vp);
  vkCmdSetScissor(cb, 0, 1, &sc);
  VkDescriptorImageInfo ii[3];
  VkWriteDescriptorSet w[3];
  uint32_t n = 0;
  for (uint32_t i = 0; i < 3; i++) {
    if (!src[i]) continue;
    ii[n] = {linear_clamp_, src[i]->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    w[n] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w[n].dstBinding = i;
    w[n].descriptorCount = 1;
    w[n].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[n].pImageInfo = &ii[n];
    n++;
  }
  vkCmdPushDescriptorSetKHR(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, post_layout_, 0, n, w);
  const float metrics[4] = {1.0f / (float)dst.w, 1.0f / (float)dst.h, (float)dst.w, (float)dst.h};
  vkCmdPushConstants(cb, post_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof metrics,
                     metrics);
  vkCmdDraw(cb, 3, 1, 0, 0);
  vkCmdEndRendering(cb);
  barrier(cb, dst, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void VulkanBackend::post_aa_run(Image& dst) {
  // (run_copy left post_src_ in SHADER_READ_ONLY_OPTIMAL, ended the EFB's rendering and bound its own pipeline)
  if (post_mode_ == PostAA::FXAA) {
    Image* const src[3] = {&post_src_, nullptr, nullptr};
    post_pass(kFxaa, dst, src, false);
  } else {
    Image* const edges_src[3] = {&post_src_, nullptr, nullptr};
    post_pass(kSmaaEdges, post_edges_, edges_src, true);
    Image* const weights_src[3] = {&post_edges_, &smaa_area_, &smaa_search_};
    post_pass(kSmaaWeights, post_blend_, weights_src, false);
    Image* const blend_src[3] = {&post_src_, &post_blend_, nullptr};
    post_pass(kSmaaBlend, dst, blend_src, false);
  }
  bound_pipeline_ = VK_NULL_HANDLE;
  dyn_valid_ = false;
  desc_valid_ = false;
}

void VulkanBackend::destroy_post_aa() {
  for (Image* i : {&post_src_, &post_edges_, &post_blend_, &smaa_area_, &smaa_search_}) destroy_image(*i);
  destroy_buffer(smaa_stage_);  // (SMAA made but never used)
  for (VkPipeline& p : post_pipes_)
    if (p) vkDestroyPipeline(dev_, p, nullptr), p = VK_NULL_HANDLE;
  for (int i = 0; i < 4; i++)
    for (VkShaderModule* m : {&post_vs_[i], &post_fs_[i]})
      if (*m) vkDestroyShaderModule(dev_, *m, nullptr), *m = VK_NULL_HANDLE;
  if (post_layout_) vkDestroyPipelineLayout(dev_, post_layout_, nullptr), post_layout_ = VK_NULL_HANDLE;
  if (post_set_layout_)
    vkDestroyDescriptorSetLayout(dev_, post_set_layout_, nullptr), post_set_layout_ = VK_NULL_HANDLE;
}

}  // namespace fzgx::render::vk
