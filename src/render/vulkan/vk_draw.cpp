// Vulkan backend: pipelines, samplers, textures, draws, EFB clears and copies.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "dolphin/gx.h"
#include "vk_internal.h"

namespace fzgx::render::vk {

namespace {

// SPIR-V generated at build time by glslc (-mfmt=c) from src/render/shaders
const uint32_t kGxVert[] =
#include "gx_vert.inc"
    ;
#ifdef __APPLE__
const uint32_t kGxVertLines[] =  // (lines as rectangles: gx.vert -DWIDE_LINES)
#include "gx_vert_lines.inc"
    ;
#endif
const uint32_t kGxFrag[] =
#include "gx_frag.inc"
    ;
const uint32_t kGxFragZtex[] =
#include "gx_frag_ztex.inc"
    ;
const uint32_t kGxFragDual[] =  // (constant destination alpha: gx.frag -DDUAL_SRC)
#include "gx_frag_dual.inc"
    ;
const uint32_t kGxFragZtexDual[] =
#include "gx_frag_ztex_dual.inc"
    ;
#if defined(__linux__) || defined(__APPLE__)
// supersampling's versions (gx.frag -DPER_SAMPLE: the inputs interpolated at each sample; vk_msaa.cpp)
const uint32_t kGxFragPerSample[] =
#include "gx_frag_per_sample.inc"
    ;
const uint32_t kGxFragZtexPerSample[] =
#include "gx_frag_ztex_per_sample.inc"
    ;
const uint32_t kGxFragDualPerSample[] =
#include "gx_frag_dual_per_sample.inc"
    ;
const uint32_t kGxFragZtexDualPerSample[] =
#include "gx_frag_ztex_dual_per_sample.inc"
    ;
#endif
const uint32_t kCopyVert[] =
#include "copy_vert.inc"
    ;
const uint32_t kCopyFrag[] =
#include "copy_frag.inc"
    ;
const uint32_t kClearFrag[] =
#include "clear_frag.inc"
    ;

struct CopyPush {
  float src[4];
  float inv[4];
  float vf[4];
  uint32_t info[4];
};
static_assert(sizeof(CopyPush) == 64, "push constant layout");

}  // namespace

VkShaderModule VulkanBackend::make_shader(const uint32_t* code, size_t bytes) {
  VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  ci.codeSize = bytes;
  ci.pCode = code;
  VkShaderModule m = VK_NULL_HANDLE;
  if (vkCreateShaderModule(dev_, &ci, nullptr, &m) != VK_SUCCESS) std::fprintf(stderr, "render: shader module failed\n");
  return m;
}

bool VulkanBackend::create_pipeline_objects() {
  vs_ = make_shader(kGxVert, sizeof kGxVert);
#ifdef __APPLE__
  lines_vs_ = make_shader(kGxVertLines, sizeof kGxVertLines);
  if (!lines_vs_) return false;
#endif
  fs_ = make_shader(kGxFrag, sizeof kGxFrag);
  fs_ztex_ = make_shader(kGxFragZtex, sizeof kGxFragZtex);
  if (feats_.dualSrcBlend) {  // (without the feature: the old rule, vk_pipelines.cpp make_gx_pipeline)
    fs_dual_ = make_shader(kGxFragDual, sizeof kGxFragDual);
    fs_ztex_dual_ = make_shader(kGxFragZtexDual, sizeof kGxFragZtexDual);
    if (!fs_dual_ || !fs_ztex_dual_) return false;
  }
#if defined(__linux__) || defined(__APPLE__)
  // supersampling's versions (vk_msaa.cpp); their per-sample inputs need the sampleRateShading feature
  if (feats_.sampleRateShading) {
    fs_per_sample_ = make_shader(kGxFragPerSample, sizeof kGxFragPerSample);
    fs_ztex_per_sample_ = make_shader(kGxFragZtexPerSample, sizeof kGxFragZtexPerSample);
    if (!fs_per_sample_ || !fs_ztex_per_sample_) return false;
    if (feats_.dualSrcBlend) {
      fs_dual_per_sample_ = make_shader(kGxFragDualPerSample, sizeof kGxFragDualPerSample);
      fs_ztex_dual_per_sample_ = make_shader(kGxFragZtexDualPerSample, sizeof kGxFragZtexDualPerSample);
      if (!fs_dual_per_sample_ || !fs_ztex_dual_per_sample_) return false;
    }
  }
#endif
  copy_vs_ = make_shader(kCopyVert, sizeof kCopyVert);
  copy_fs_ = make_shader(kCopyFrag, sizeof kCopyFrag);
  clear_fs_ = make_shader(kClearFrag, sizeof kClearFrag);
  if (!vs_ || !fs_ || !fs_ztex_ || !copy_vs_ || !copy_fs_ || !clear_fs_) return false;

  {  // draws: vertex uniforms, pixel uniforms, 8 textures (push descriptors)
    VkDescriptorSetLayoutBinding b[3] = {};
    b[0].binding = 0;
    b[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    b[0].descriptorCount = 1;
    b[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    b[1].binding = 1;
    b[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    b[1].descriptorCount = 1;
    b[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    b[2].binding = 2;
    b[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b[2].descriptorCount = 8;
    b[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    ci.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    ci.bindingCount = 3;
    ci.pBindings = b;
    if (vkCreateDescriptorSetLayout(dev_, &ci, nullptr, &gx_set_layout_) != VK_SUCCESS) return false;
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &gx_set_layout_;
#ifdef __APPLE__
    const VkPushConstantRange metal{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(MetalPush)};
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &metal;
#endif
    if (vkCreatePipelineLayout(dev_, &pl, nullptr, &gx_layout_) != VK_SUCCESS) return false;
  }
  {  // copies: EFB colour + depth samplers, push constants
    VkDescriptorSetLayoutBinding b[2] = {};
    for (int i = 0; i < 2; i++) {
      b[i].binding = (uint32_t)i;
      b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      b[i].descriptorCount = 1;
      b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    ci.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    ci.bindingCount = 2;
    ci.pBindings = b;
    if (vkCreateDescriptorSetLayout(dev_, &ci, nullptr, &copy_set_layout_) != VK_SUCCESS) return false;
    VkPushConstantRange pr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(CopyPush)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &copy_set_layout_;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &pr;
    if (vkCreatePipelineLayout(dev_, &pl, nullptr, &copy_layout_) != VK_SUCCESS) return false;
    pl.setLayoutCount = 0;
    pl.pSetLayouts = nullptr;
    if (vkCreatePipelineLayout(dev_, &pl, nullptr, &clear_layout_) != VK_SUCCESS) return false;
  }
  {
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    vkCreateSampler(dev_, &si, nullptr, &linear_clamp_);
    si.magFilter = si.minFilter = VK_FILTER_NEAREST;
    vkCreateSampler(dev_, &si, nullptr, &nearest_clamp_);
  }
  {  // copy pipeline (RGBA8 target, no depth)
    VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                             {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = copy_vs_;
    st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = copy_fs_;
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
    const VkFormat cf = VK_FORMAT_R8G8B8A8_UNORM;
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
    pci.layout = copy_layout_;
    if (vkCreateGraphicsPipelines(dev_, VK_NULL_HANDLE, 1, &pci, nullptr, &copy_pipeline_) != VK_SUCCESS) return false;
  }
  return start_pipelines();  // the GX draw and clear pipelines (vk_pipelines.cpp): the worker thread starts making them
}

void VulkanBackend::destroy_pipeline_objects() {
  stop_pipeline_worker();
  destroy_pipelines();
  destroy_pass_targets();  // (the shadow pass's images, vk_shadowpass.cpp: shutdown, the device idle)
  last_pipeline_ = VK_NULL_HANDLE;
  last_pipeline_key_ = ~0u;
  for (VkSampler& s : last_sampler_) s = VK_NULL_HANDLE;
  if (copy_pipeline_) vkDestroyPipeline(dev_, copy_pipeline_, nullptr);
  for (auto& [k, s] : samplers_) vkDestroySampler(dev_, s, nullptr);
  samplers_.clear();
  for (VkSampler s : {linear_clamp_, nearest_clamp_})
    if (s) vkDestroySampler(dev_, s, nullptr);
  for (VkShaderModule m : {vs_, fs_, fs_ztex_, fs_dual_, fs_ztex_dual_, copy_vs_, copy_fs_, clear_fs_})
    if (m) vkDestroyShaderModule(dev_, m, nullptr);
  fs_dual_ = fs_ztex_dual_ = VK_NULL_HANDLE;
#ifdef __APPLE__
  if (lines_vs_) vkDestroyShaderModule(dev_, lines_vs_, nullptr);
  lines_vs_ = VK_NULL_HANDLE;
#endif
#if defined(__linux__) || defined(__APPLE__)
  for (VkShaderModule m : {fs_per_sample_, fs_ztex_per_sample_, fs_dual_per_sample_, fs_ztex_dual_per_sample_})
    if (m) vkDestroyShaderModule(dev_, m, nullptr);
  fs_per_sample_ = fs_ztex_per_sample_ = fs_dual_per_sample_ = fs_ztex_dual_per_sample_ = VK_NULL_HANDLE;
#endif
  for (VkPipelineLayout l : {gx_layout_, copy_layout_, clear_layout_})
    if (l) vkDestroyPipelineLayout(dev_, l, nullptr);
  for (VkDescriptorSetLayout l : {gx_set_layout_, copy_set_layout_})
    if (l) vkDestroyDescriptorSetLayout(dev_, l, nullptr);
}

// The pipeline of an EFB clear with the write mask (colour 1 | alpha 2 | depth 4): a full-screen triangle limited by the
// scissor. Made with the GX pipelines (vk_pipelines.cpp: the worker makes the 7 masks at start; clear_pipeline looks
// them up). With edge smoothing (sample mode `mode`) it writes every sample of the pixels it covers.
VkPipeline VulkanBackend::make_clear_pipeline(uint32_t mask, uint32_t mode, VkResult& result) {
  VkPipeline p = VK_NULL_HANDLE;
  VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                           {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
  st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  st[0].module = copy_vs_;
  st[0].pName = "main";
  st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  st[1].module = clear_fs_;
  st[1].pName = "main";
  VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  vp.viewportCount = vp.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo rz{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rz.polygonMode = VK_POLYGON_MODE_FILL;
  rz.cullMode = VK_CULL_MODE_NONE;
  rz.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  ms.rasterizationSamples = (VkSampleCountFlagBits)sample_mode_samples(mode);
  VkPipelineDepthStencilStateCreateInfo dss{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
  dss.depthTestEnable = (mask & 4) ? VK_TRUE : VK_FALSE;
  dss.depthWriteEnable = (mask & 4) ? VK_TRUE : VK_FALSE;
  dss.depthCompareOp = VK_COMPARE_OP_ALWAYS;
  VkPipelineColorBlendAttachmentState cba{};
  cba.colorWriteMask = ((mask & 1) ? (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT) : 0u) |
                       ((mask & 2) ? VK_COLOR_COMPONENT_A_BIT : 0u);
  VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  cb.attachmentCount = 1;
  cb.pAttachments = &cba;
  VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  ds.dynamicStateCount = 2;
  ds.pDynamicStates = dyn;
  const VkFormat cf = VK_FORMAT_R8G8B8A8_UNORM;
  VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
  ri.colorAttachmentCount = 1;
  ri.pColorAttachmentFormats = &cf;
  ri.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
  VkGraphicsPipelineCreateInfo pci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  pci.pNext = &ri;
  pci.stageCount = 2;
  pci.pStages = st;
  pci.pVertexInputState = &vi;
  pci.pInputAssemblyState = &ia;
  pci.pViewportState = &vp;
  pci.pRasterizationState = &rz;
  pci.pMultisampleState = &ms;
  pci.pDepthStencilState = &dss;
  pci.pColorBlendState = &cb;
  pci.pDynamicState = &ds;
  pci.layout = clear_layout_;
  result = vkCreateGraphicsPipelines(dev_, VK_NULL_HANDLE, 1, &pci, nullptr, &p);
  if (result != VK_SUCCESS) {
    std::fprintf(stderr, "render: clear pipeline creation failed (mask %u)\n", mask);
    p = VK_NULL_HANDLE;
  }
  return p;
}

VkSampler VulkanBackend::sampler(const SamplerDesc& s) {
  auto it = samplers_.find(s);
  if (it != samplers_.end()) return it->second;
  auto addr = [](uint8_t w) {
    return w == GX_REPEAT ? VK_SAMPLER_ADDRESS_MODE_REPEAT
                          : (w == GX_MIRROR ? VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
  };
  const uint8_t f = s.min_filter;
  VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  si.magFilter = s.mag_filter == GX_NEAR ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
  si.minFilter = (f == GX_LINEAR || f == GX_LIN_MIP_NEAR || f == GX_LIN_MIP_LIN) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
  si.mipmapMode = (f == GX_NEAR_MIP_LIN || f == GX_LIN_MIP_LIN) ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
  si.addressModeU = addr(s.wrap_s);
  si.addressModeV = addr(s.wrap_t);
  si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  // the GX range of the bias (-4 .. 3.99, the texture sharpness up to 4) within what the device offers (Vulkan
  // guarantees 2; some drivers offer 15)
  const float bias_limit = props_.limits.maxSamplerLodBias;
  si.mipLodBias = std::clamp(s.lod_bias, -bias_limit, bias_limit);
#ifdef __APPLE__
  si.mipLodBias = 0.0f;  // (Metal's samplers have none: MetalPush)
#endif
  const bool mips = f >= GX_NEAR_MIP_NEAR;
  si.minLod = mips ? s.min_lod : 0.0f;
  si.maxLod = mips ? s.max_lod : 0.0f;
  // anisotropic filtering: 1 << max_aniso samples (2x, 4x: the game's own, on textures with detail levels; up to 16x
  // forced by the texture options, also without detail levels: aniso_any_level), at most what the device offers
  if (s.max_aniso > 0 && feats_.samplerAnisotropy && (mips || s.aniso_any_level)) {
    si.anisotropyEnable = VK_TRUE;
    si.maxAnisotropy = std::min((float)(1u << std::min<uint32_t>(s.max_aniso, 4)), props_.limits.maxSamplerAnisotropy);
  }
  VkSampler smp = VK_NULL_HANDLE;
  vkCreateSampler(dev_, &si, nullptr, &smp);
  samplers_[s] = smp;
  return smp;
}

// ---- rendering pass -----------------------------------------------------------------------------------

void VulkanBackend::begin_rendering() {
  if (rendering_) return;
  VkCommandBuffer c = cmd();
  Image &color = draw_color(), &depth = draw_depth();  // (edge smoothing: the multisampled images, vk_msaa.cpp)
  barrier(c, color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  barrier(c, depth, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
  VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  ca.imageView = color.view;
  ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingAttachmentInfo da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  da.imageView = depth.view;
  da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
  da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
  ri.renderArea = {{0, 0}, {color.w, color.h}};
  ri.layerCount = 1;
  ri.colorAttachmentCount = 1;
  ri.pColorAttachments = &ca;
  ri.pDepthAttachment = &da;
  vkCmdBeginRendering(c, &ri);
  rendering_ = true;
  bound_pipeline_ = VK_NULL_HANDLE;
  dyn_valid_ = false;
  desc_valid_ = false;
}

void VulkanBackend::end_rendering() {
  if (!rendering_) return;
  vkCmdEndRendering(fr().cmd);
  rendering_ = false;
}

// ---- textures ------------------------------------------------------------------------------------------

TexId VulkanBackend::create_texture(int width, int height, int levels) {
  Image img = make_image((uint32_t)width, (uint32_t)height, (uint32_t)std::max(1, levels), VK_FORMAT_R8G8B8A8_UNORM,
                         VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
  if (!img.img) return 0;
  TexId id;
  if (!free_ids_.empty()) {
    id = free_ids_.back();
    free_ids_.pop_back();
    textures_[id - 1] = img;
  } else {
    textures_.push_back(img);
    id = (TexId)textures_.size();
  }
  return id;
}

void VulkanBackend::upload_texture(TexId id, int level, int width, int height, const uint8_t* rgba) {
  if (!id || id > textures_.size()) return;
  Image& img = textures_[id - 1];
  const VkDeviceSize bytes = (VkDeviceSize)width * height * 4;
  Buffer* src = &fr().sring;
  VkDeviceSize off = ring_alloc(fr().sring, bytes, 16);
  if (off == ~0ull) {  // does not fit into this frame's staging ring: temporary buffer
    fr().dead_buffers.push_back(make_buffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT));
    src = &fr().dead_buffers.back();
    if (!src->buf) return;
    off = 0;
  }
  std::memcpy(src->map + off, rgba, bytes);
  VkCommandBuffer u = up_cmd();
  VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
  b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  b.srcAccessMask = 0;
  b.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
  b.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.image = img.img;
  b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)level, 1, 0, 1};
  VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dep.imageMemoryBarrierCount = 1;
  dep.pImageMemoryBarriers = &b;
  vkCmdPipelineBarrier2(u, &dep);
  VkBufferImageCopy region{};
  region.bufferOffset = off;
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)level, 0, 1};
  region.imageExtent = {(uint32_t)width, (uint32_t)height, 1};
  vkCmdCopyBufferToImage(u, src->buf, img.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
  b.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
  b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
  b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  b.dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT;
  b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  vkCmdPipelineBarrier2(u, &dep);
  img.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

void VulkanBackend::destroy_texture(TexId id) {
  if (!id || id > textures_.size() || !textures_[id - 1].img) return;
  destroy_later(textures_[id - 1]);
  free_ids_.push_back(id);
}

void VulkanBackend::add_resources(Resources& r) {
  r.textures = textures_.size() - free_ids_.size();
  r.displays = displays_.size();
  r.pipelines = pipe_count_.load(std::memory_order_relaxed);
  r.samplers = samplers_.size();
  for (const Frame& f : frames_)
    r.pending_frees += f.dead_images.size() + f.dead_buffers.size() + f.dead_samplers.size();
  if (vma_) {
    VmaTotalStatistics st;
    vmaCalculateStatistics(vma_, &st);
    r.gpu_bytes = st.total.statistics.allocationBytes;
    r.gpu_allocations = st.total.statistics.allocationCount;
    r.gpu_block_bytes = st.total.statistics.blockBytes;
    r.gpu_blocks = st.total.statistics.blockCount;
  }
}

// ---- draws -----------------------------------------------------------------------------------------------

#ifdef __APPLE__
// macOS: Metal has only lines of one pixel, so a line draw is first made the triangles of its rectangles
// (vk_wide_lines.cpp); draw_call then draws as draw does on the other systems.
void VulkanBackend::draw(const DrawCall& dc) {
  if (dc.rs.topology == Topology::Lines)
    draw_call(wide_lines_.triangles(dc));
  else
    draw_call(dc);
}

// (its own heading keeps the other systems' draw as it is)
void VulkanBackend::draw_call(const DrawCall& dc) {
#else
void VulkanBackend::draw(const DrawCall& dc) {
#endif
  if (!dc.vertex_count || !dc.index_count || !dc.vu || !dc.pu) return;
  efb_gen_++;
  // vertices and indices already in a static buffer (frame interpolation's replays): nothing to copy
  const Static* st = dc.buf && dc.buf <= statics_.size() && statics_[dc.buf - 1].draw ? &statics_[dc.buf - 1] : nullptr;
  const VkDeviceSize vbytes = st ? 0 : (VkDeviceSize)dc.vertex_count * sizeof(GpuVertex);
  const VkDeviceSize ibytes = st ? 0 : (VkDeviceSize)dc.index_count * 4;
  const VkDeviceSize ualign = std::max<VkDeviceSize>(props_.limits.minUniformBufferOffsetAlignment, 16);
  VkDeviceSize vo = ~0ull, io = ~0ull;
  // The rings are mapped device memory (write-combined, often across the PCIe bus): only ever write them,
  // a read (even a read-modify-write of one float) stalls for the bus round trip.
  for (int attempt = 0; attempt < 2; attempt++) {
    Frame& f = fr();
    const VkDeviceSize vhead = f.vring.head, uhead = f.uring.head;
    if (st) {
      vo = (VkDeviceSize)dc.buf_first_vertex * sizeof(GpuVertex);
      io = (VkDeviceSize)dc.buf_first_index * 4;
    } else {
      vo = ring_alloc(f.vring, vbytes, sizeof(GpuVertex));  // vertices are addressed by index (vertexOffset)
      io = vo == ~0ull ? ~0ull : ring_alloc(f.vring, ibytes, 4);
    }
    bool ok = vo != ~0ull && io != ~0ull;
    if (ok && (vu_off_ == ~0ull || vu_version_ != dc.vu_version)) {
      const VkDeviceSize o = ring_alloc(f.uring, sizeof(VertexUniforms), ualign);
      if (o == ~0ull) {
        ok = false;
      } else {
        VertexUniforms* u = reinterpret_cast<VertexUniforms*>(f.uring.map + o);
        constexpr size_t kRaster = offsetof(VertexUniforms, raster);
        std::memcpy(u, dc.vu, kRaster);
        // line width and point size: square, in vertical EFB pixels (EFB pixels are wider than tall only for pictures
        // wider than 16:9, which show them square; the shadow pass's pixels: tsy)
#ifdef __APPLE__
        const float raster[4] = {dc.vu->raster[0] * (float)tsy(), dc.vu->raster[1] * (float)tsy(),
                                 dc.vu->raster[2] * (float)tsx(), dc.vu->raster[3] * (float)tsy()};
#else
        const float raster[4] = {dc.vu->raster[0] * (float)tsy(), dc.vu->raster[1] * (float)tsy(), dc.vu->raster[2],
                                 dc.vu->raster[3]};
#endif
        std::memcpy(u->raster, raster, sizeof raster);
        std::memcpy(reinterpret_cast<uint8_t*>(u) + kRaster + sizeof raster,
                    reinterpret_cast<const uint8_t*>(dc.vu) + kRaster + sizeof raster,
                    sizeof *u - kRaster - sizeof raster);
        vu_off_ = o;
        vu_version_ = dc.vu_version;
      }
    }
    if (ok && (pu_off_ == ~0ull || pu_version_ != dc.pu_version)) {
      const VkDeviceSize o = ring_alloc(f.uring, sizeof(PixelUniforms), ualign);
      if (o == ~0ull) {
        ok = false;
      } else {
        PixelUniforms* u = reinterpret_cast<PixelUniforms*>(f.uring.map + o);
        constexpr size_t kEfb = offsetof(PixelUniforms, efb);
        static_assert(kEfb + sizeof(PixelUniforms::efb) == sizeof(PixelUniforms), "efb is the last member");
        std::memcpy(u, dc.pu, kEfb);
        const float efb[4] = {(float)tsx(), (float)tsy(), dc.pu->efb[2], dc.pu->efb[3]};
        std::memcpy(u->efb, efb, sizeof efb);
        pu_off_ = o;
        pu_version_ = dc.pu_version;
      }
    }
    if (ok) break;
    f.vring.head = vhead;
    f.uring.head = uhead;
    if (attempt == 1 || vbytes + ibytes + 64 > f.vring.size) {
      std::fprintf(stderr, "render: draw of %u vertices does not fit the vertex ring\n", dc.vertex_count);
      return;
    }
    end_frame(false);  // rings full: submit what we have and continue in the other frame context
  }
  Frame& f = fr();
  if (!st) {
    std::memcpy(f.vring.map + vo, dc.vertices, vbytes);
    std::memcpy(f.vring.map + io, dc.indices, ibytes);
  }

  begin_rendering();
  VkCommandBuffer c = f.cmd;
  const uint32_t key = pipeline_key(dc.rs);
  if (key != last_pipeline_key_ || !last_pipeline_) {
    last_pipeline_ = gx_pipeline(key);
    last_pipeline_key_ = key;
  }
  const VkPipeline p = last_pipeline_;
  if (!p) return;
  if (p != bound_pipeline_) {
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
    bound_pipeline_ = p;
  }

  // dynamic state (EFB pixels, or the shadow pass target's: tsx / tsy)
  const int isx = tsx(), isy = tsy();
  const float sx = (float)isx, s = (float)isy;
  VkViewport vp{dc.viewport[0] * sx, dc.viewport[1] * s, dc.viewport[2] * sx, dc.viewport[3] * s,
                std::clamp(dc.viewport[4], 0.0f, 1.0f), std::clamp(dc.viewport[5], 0.0f, 1.0f)};
  if (vp.width <= 0.0f) vp.width = 1.0f;
  if (vp.height == 0.0f) vp.height = 1.0f;
  // (within the target: always so for the EFB, whose native scissor is within 640 x 528; the shadow pass's target may
  // be smaller)
  const int scx = std::min(dc.scissor.x * isx, (int)efb_color_.w);
  const int scy = std::min(dc.scissor.y * isy, (int)efb_color_.h);
  VkRect2D sc{{scx, scy},
              {(uint32_t)std::min(dc.scissor.w * isx, (int)efb_color_.w - scx),
               (uint32_t)std::min(dc.scissor.h * isy, (int)efb_color_.h - scy)}};
  VkCullModeFlags cull = VK_CULL_MODE_NONE;
  if (dc.rs.topology == Topology::Triangles) {
    if (dc.rs.cull == GX_CULL_FRONT) cull = VK_CULL_MODE_FRONT_BIT;
    else if (dc.rs.cull == GX_CULL_BACK) cull = VK_CULL_MODE_BACK_BIT;
    else if (dc.rs.cull == GX_CULL_ALL) cull = VK_CULL_MODE_FRONT_AND_BACK;
  }
  const bool zt = dc.rs.z_enable, zw = dc.rs.z_enable && dc.rs.z_update;
  const VkCompareOp zop = (VkCompareOp)(dc.rs.z_func & 7u);  // GXCompare has the VkCompareOp order
  float line = std::max(1.0f, dc.vu->raster[0] * s);
  line = feats_.wideLines ? std::min(line, props_.limits.lineWidthRange[1]) : 1.0f;
  const float da = dc.pu->pe[1] / 255.0f;
  if (!dyn_valid_) {
    vkCmdSetFrontFace(c, VK_FRONT_FACE_CLOCKWISE);  // GX front faces are clockwise on the (y down) screen
  }
  if (!dyn_valid_ || std::memcmp(&vp, &dyn_.vp, sizeof vp)) vkCmdSetViewport(c, 0, 1, &vp), dyn_.vp = vp;
  if (!dyn_valid_ || std::memcmp(&sc, &dyn_.sc, sizeof sc)) vkCmdSetScissor(c, 0, 1, &sc), dyn_.sc = sc;
  if (!dyn_valid_ || cull != dyn_.cull) vkCmdSetCullMode(c, cull), dyn_.cull = cull;
  if (!dyn_valid_ || zt != dyn_.zt) vkCmdSetDepthTestEnable(c, zt), dyn_.zt = zt;
  if (!dyn_valid_ || zw != dyn_.zw) vkCmdSetDepthWriteEnable(c, zw), dyn_.zw = zw;
  if (!dyn_valid_ || zop != dyn_.zop) vkCmdSetDepthCompareOp(c, zop), dyn_.zop = zop;
  if (!dyn_valid_ || line != dyn_.line) vkCmdSetLineWidth(c, line), dyn_.line = line;
  if (!dyn_valid_ || da != dyn_.dst_alpha) {
    const float bc[4] = {0.0f, 0.0f, 0.0f, da};
    vkCmdSetBlendConstants(c, bc);
    dyn_.dst_alpha = da;
  }
  dyn_valid_ = true;

  // descriptors
  VkImageView views[8];
  VkSampler smps[8];
  for (int i = 0; i < 8; i++) {
    const TexId t = dc.tex[i];
    if (t && t <= textures_.size() && textures_[t - 1].img) {
      views[i] = textures_[t - 1].view;
      if (!last_sampler_[i] || !(dc.samp[i] == last_sampler_desc_[i])) {
        last_sampler_[i] = sampler(dc.samp[i]);
        last_sampler_desc_[i] = dc.samp[i];
      }
      smps[i] = last_sampler_[i];
    } else {
      views[i] = white_.view;
      smps[i] = nearest_clamp_;
    }
  }
#ifdef __APPLE__
  MetalPush metal;
  for (int i = 0; i < 8; i++) metal.lod_bias[i] = dc.tex[i] ? dc.samp[i].lod_bias : 0.0f;
  metal.white = inverts_destination(dc.rs);
  if (!desc_valid_ || !(metal == metal_push_)) {
    vkCmdPushConstants(c, gx_layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof metal, &metal);
    metal_push_ = metal;
  }
#endif
  if (!desc_valid_ || pushed_vu_ != vu_off_ || pushed_pu_ != pu_off_ || std::memcmp(views, pushed_views_, sizeof views) ||
      std::memcmp(smps, pushed_samplers_, sizeof smps)) {
    VkDescriptorBufferInfo bi[2] = {{f.uring.buf, vu_off_, sizeof(VertexUniforms)}, {f.uring.buf, pu_off_, sizeof(PixelUniforms)}};
    VkDescriptorImageInfo ii[8];
    for (int i = 0; i < 8; i++) ii[i] = {smps[i], views[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w[3] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET},
                                 {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
    for (int i = 0; i < 2; i++) {
      w[i].dstBinding = (uint32_t)i;
      w[i].descriptorCount = 1;
      w[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
      w[i].pBufferInfo = &bi[i];
    }
    w[2].dstBinding = 2;
    w[2].descriptorCount = 8;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[2].pImageInfo = ii;
    vkCmdPushDescriptorSetKHR(c, VK_PIPELINE_BIND_POINT_GRAPHICS, gx_layout_, 0, 3, w);
    pushed_vu_ = vu_off_;
    pushed_pu_ = pu_off_;
    std::memcpy(pushed_views_, views, sizeof views);
    std::memcpy(pushed_samplers_, smps, sizeof smps);
    desc_valid_ = true;
  }

  const VkBuffer vbuf = st ? st->draw : f.vring.buf;
  if (!bufs_bound_ || bound_vbuf_ != vbuf) {  // the whole vertex ring (or static buffer) stays bound; draws address their part
    const VkDeviceSize zero = 0;
    vkCmdBindVertexBuffers(c, 0, 1, &vbuf, &zero);
    vkCmdBindIndexBuffer(c, vbuf, 0, VK_INDEX_TYPE_UINT32);
    bufs_bound_ = true;
    bound_vbuf_ = vbuf;
  }
  vkCmdDrawIndexed(c, dc.index_count, 1, (uint32_t)(io / 4), (int32_t)(vo / sizeof(GpuVertex)), 0);
}

// ---- clears and copies -------------------------------------------------------------------------------------

void VulkanBackend::clear_efb(const Rect& r, bool color, bool alpha, bool depth, const uint8_t rgba[4], uint32_t z24) {
  const uint32_t mask = (color ? 1u : 0u) | (alpha ? 2u : 0u) | (depth ? 4u : 0u);
  if (!mask) return;
  efb_gen_++;
  // the shadow pass (vk_shadowpass.cpp): its target is cleared now, the EFB when the pass ends
  if (pass_on_) pass_clears_.push_back({r, color, alpha, depth, {rgba[0], rgba[1], rgba[2], rgba[3]}, z24});
  const int x0 = std::min(std::clamp(r.x, 0, (int)kEfbW) * tsx(), (int)efb_color_.w);
  const int y0 = std::min(std::clamp(r.y, 0, (int)kEfbH) * tsy(), (int)efb_color_.h);
  const int x1 = std::min(std::clamp(r.x + r.w, 0, (int)kEfbW) * tsx(), (int)efb_color_.w);
  const int y1 = std::min(std::clamp(r.y + r.h, 0, (int)kEfbH) * tsy(), (int)efb_color_.h);
  if (x1 <= x0 || y1 <= y0) return;
  const VkPipeline p = clear_pipeline(mask);
  if (!p) return;
  begin_rendering();
  VkCommandBuffer c = fr().cmd;
  vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
  bound_pipeline_ = VK_NULL_HANDLE;
  dyn_valid_ = false;  // the clear pipeline has static depth / cull state
  const VkViewport vp{0.0f, 0.0f, (float)efb_color_.w, (float)efb_color_.h, 0.0f, 1.0f};
  const VkRect2D sc{{x0, y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}};
  vkCmdSetViewport(c, 0, 1, &vp);
  vkCmdSetScissor(c, 0, 1, &sc);
  CopyPush pc{};
  for (int i = 0; i < 4; i++) pc.src[i] = rgba[i] / 255.0f;
  pc.vf[3] = (float)((z24 & 0xFFFFFF) / 16777215.0);
  vkCmdPushConstants(c, clear_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
  vkCmdDraw(c, 3, 1, 0, 0);
}

void VulkanBackend::run_copy(Image& dst, const EfbCopy& c) {
  end_rendering();
  // edge smoothing: the part of the multisampled EFB the copy reads, resolved (vk_msaa.cpp; nothing without it, and
  // nothing in the shadow pass, whose target is single-sampled), its depth only for a copy of a Z format
  const int isx = tsx(), isy = tsy();
  resolve_efb(copy_source_rect(c.src.x, c.src.y, c.src.w, c.src.h, isx, isy, (int)efb_color_.w, (int)efb_color_.h),
              c.depth);
  VkCommandBuffer cb = cmd();
  barrier(cb, efb_color_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  barrier(cb, efb_depth_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
  dst.layout = VK_IMAGE_LAYOUT_UNDEFINED;  // previous contents are replaced
  barrier(cb, dst, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  ca.imageView = dst.view;
  ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
  ri.renderArea = {{0, 0}, {dst.w, dst.h}};
  ri.layerCount = 1;
  ri.colorAttachmentCount = 1;
  ri.pColorAttachments = &ca;
  vkCmdBeginRendering(cb, &ri);
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, copy_pipeline_);
  const VkViewport vp{0.0f, 0.0f, (float)dst.w, (float)dst.h, 0.0f, 1.0f};
  const VkRect2D sc{{0, 0}, {dst.w, dst.h}};
  vkCmdSetViewport(cb, 0, 1, &vp);
  vkCmdSetScissor(cb, 0, 1, &sc);
  VkDescriptorImageInfo ii[2] = {{linear_clamp_, efb_color_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                 {nearest_clamp_, efb_depth_.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL}};
  VkWriteDescriptorSet w[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
  for (int i = 0; i < 2; i++) {
    w[i].dstBinding = (uint32_t)i;
    w[i].descriptorCount = 1;
    w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[i].pImageInfo = &ii[i];
  }
  vkCmdPushDescriptorSetKHR(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, copy_layout_, 0, 2, w);
  const float sx = (float)isx, s = (float)isy;
  CopyPush pc{};
  pc.src[0] = c.src.x * sx, pc.src[1] = c.src.y * s, pc.src[2] = c.src.w * sx, pc.src[3] = c.src.h * s;
  pc.inv[0] = 1.0f / (float)efb_color_.w, pc.inv[1] = 1.0f / (float)efb_color_.h, pc.inv[2] = s;
  pc.info[2] = (uint32_t)isx;  // (vf[3] is the copy triangle's depth in copy.vert)
  pc.inv[3] = c.gamma == GX_GM_1_7 ? 1.7f : (c.gamma == GX_GM_2_2 ? 2.2f : 1.0f);
  const float above = (c.vfilter[0] + c.vfilter[1]) / 64.0f, mid = (c.vfilter[2] + c.vfilter[3] + c.vfilter[4]) / 64.0f,
              below = (c.vfilter[5] + c.vfilter[6]) / 64.0f;
  pc.vf[0] = above, pc.vf[1] = mid, pc.vf[2] = below;
  const bool filter = c.vfilter_on && (above != 0.0f || below != 0.0f || mid != 1.0f);
  pc.info[0] = c.format;
  // (bits 5 and 6: the console colours of 0.4.0, copy.frag)
  pc.info[1] = (c.depth ? 1u : 0u) | (c.intensity ? 2u : 0u) | (c.efb_alpha ? 0u : 4u) | (c.half ? 8u : 0u) |
               (filter ? 16u : 0u) | (c.six_bit ? 32u : 0u) | (c.dither ? 64u : 0u);
  vkCmdPushConstants(cb, copy_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
  vkCmdDraw(cb, 3, 1, 0, 0);
  vkCmdEndRendering(cb);
  barrier(cb, dst, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  bound_pipeline_ = VK_NULL_HANDLE;
  dyn_valid_ = false;
  desc_valid_ = false;
}

TexId VulkanBackend::copy_to_texture(const EfbCopy& c, int& out_w, int& out_h, TexId reuse) {
  const int nw = std::max(1, c.half ? c.src.w / 2 : c.src.w), nh = std::max(1, c.half ? c.src.h / 2 : c.src.h);
  const uint32_t w = (uint32_t)(nw * tsx()), h = (uint32_t)(nh * tsy());
  // the shadow pass (vk_shadowpass.cpp): a mipmap copy (the game's 2x2 box-filtered copy) gets all its detail levels,
  // made from the copy, so that the bigger shadow texture does not flicker where it is drawn small
  uint32_t levels = 1;
  if (pass_on_ && c.half)
    while ((std::max(w, h) >> levels) > 0) levels++;
  Image* level0 = levels > 1 ? &pass_targets_[pass_which_].scratch : nullptr;
  if (level0 && (!level0->img || level0->w != w || level0->h != h)) {
    destroy_later(*level0);
    // (sampled: run_copy leaves its destination readable by shaders)
    *level0 = make_image(w, h, 1, VK_FORMAT_R8G8B8A8_UNORM,
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                             VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                         VK_IMAGE_ASPECT_COLOR_BIT);
    if (!level0->img) return 0;
  }
  if (reuse && reuse <= textures_.size()) {
    // the copy the game makes again (every frame for some effects): overwrite the old picture in place. The barrier of
    // run_copy orders the overwrite after every command recorded or submitted before, which may still read it.
    Image& old = textures_[reuse - 1];
    if (old.img && old.copy_target && old.w == w && old.h == h && old.levels == levels) {
      if (level0) {
        run_copy(*level0, c);
        pass_mipmaps(old, *level0);
      } else {
        run_copy(old, c);
      }
      out_w = (int)w;
      out_h = (int)h;
      return reuse;
    }
  }
  Image img = make_image(w, h, levels, VK_FORMAT_R8G8B8A8_UNORM,
                         VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                             (level0 ? VK_IMAGE_USAGE_TRANSFER_DST_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT),
                         VK_IMAGE_ASPECT_COLOR_BIT);
  if (!img.img) return 0;
  img.copy_target = true;
  if (level0) {
    run_copy(*level0, c);
    pass_mipmaps(img, *level0);
  } else {
    run_copy(img, c);
  }
  TexId id;
  if (!free_ids_.empty()) {
    id = free_ids_.back();
    free_ids_.pop_back();
    textures_[id - 1] = img;
  } else {
    textures_.push_back(img);
    id = (TexId)textures_.size();
  }
  out_w = (int)img.w;
  out_h = (int)img.h;
  return id;
}

void VulkanBackend::copy_to_display(const EfbCopy& c, const void* xfb) {
  // once a frame (game thread): the pipeline worker's log line when it has finished; a lost device stops it
  if (!pipe_reported_) report_pipelines();
  if (reported_device_lost_ && pipe_worker_running_) stop_pipeline_worker();
  // the shadow pass draws single-sampled: with edge smoothing on and a higher shadow quality, the worker also makes
  // sample mode 0's pipelines (asked as soon as both are set; before the next race's shadows are drawn)
  ask_mode0_for_shadows();
  const uint32_t w = (uint32_t)std::max(1, c.src.w) * scale_x_;
  const uint32_t h = (uint32_t)std::max(1, (int)std::lround(c.src.h * c.yscale)) * scale_y_;
  auto it = displays_.find(xfb);
  if (it == displays_.end()) {
    if (displays_.size() >= 6 && !display_order_.empty()) {  // keep a few frame buffers only
      auto old = displays_.find(display_order_.front());
      if (old != displays_.end()) {
        destroy_later(old->second);
        displays_.erase(old);
      }
      display_order_.erase(display_order_.begin());
    }
    it = displays_.emplace(xfb, Image{}).first;
    display_order_.push_back(xfb);
  }
  Image& img = it->second;
  if (!img.img || img.w != w || img.h != h) {
    destroy_later(img);
    img = make_image(w, h, 1, VK_FORMAT_R8G8B8A8_UNORM,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT);
    if (!img.img) return;
  }
  if (Image* post = post_aa_source(w, h)) {  // post-process smoothing (vk_postaa.cpp): copy, then smooth into img
    run_copy(*post, c);
    post_aa_run(img);
  } else {
    run_copy(img, c);
  }
  img.shown_at = c.aspect;
  last_display_ = xfb;
  have_display_ = true;
}

// ---- texture options (0.4.0; render.h set_texture_options, docs/RENDERER.md "Texture options") ---------------------

// The options changed (the GX front end, game thread, before the next draw): every sampler made so far is destroyed
// once the GPU has finished the frame being recorded (the frame's dead list, vk_device.cpp begin_frame), and every
// cache that holds one forgets it; the next draws make the samplers of the new descs.
void VulkanBackend::drop_samplers() {
  for (auto& [desc, smp] : samplers_) fr().dead_samplers.push_back(smp);
  samplers_.clear();
  for (VkSampler& s : last_sampler_) s = VK_NULL_HANDLE;
  for (VkSampler& s : pushed_samplers_) s = VK_NULL_HANDLE;
  desc_valid_ = false;
}

Backend* create_vulkan_backend_impl() { return new VulkanBackend(); }

}  // namespace fzgx::render::vk

namespace fzgx::render {
Backend* create_vulkan_backend() { return vk::create_vulkan_backend_impl(); }
}  // namespace fzgx::render
