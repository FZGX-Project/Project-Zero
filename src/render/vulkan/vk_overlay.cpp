// The UI overlay of the Vulkan backend (render.h "UI overlay", docs/SETTINGS.md): Dear ImGui's Vulkan renderer
// (third_party/imgui/backends/imgui_impl_vulkan, through volk, with dynamic rendering) draws the launcher and the
// in-game menu into the swapchain image after the game picture (present_to_window), or into an image of its own for
// the development dumps of UI pages (render_overlay_rgba).
#include <imgui.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "vk_internal.h"

namespace fzgx::render::vk {

namespace {

void check_vk(VkResult r) {
  if (r != VK_SUCCESS) std::fprintf(stderr, "render: ui: Vulkan error %d\n", (int)r);
}

bool is_bgra(VkFormat f) { return f == VK_FORMAT_B8G8R8A8_UNORM || f == VK_FORMAT_B8G8R8A8_SRGB; }

}  // namespace

bool VulkanBackend::overlay_init() {
  if (ui_ready_) return true;
  if (!dev_ || !ImGui::GetCurrentContext()) return false;
  // the colour format of what the UI is drawn into: the swapchain's (headless: RGBA8, only for render_overlay_rgba)
  ui_format_ = VK_FORMAT_R8G8B8A8_UNORM;
  if (!headless_) {
    if (!sc_) create_swapchain();
    ui_format_ = sc_format_ != VK_FORMAT_UNDEFINED ? sc_format_ : VK_FORMAT_B8G8R8A8_UNORM;
  }
  ImGui_ImplVulkan_InitInfo ii{};
  ii.ApiVersion = VK_API_VERSION_1_3;
  ii.Instance = inst_;
  ii.PhysicalDevice = phys_;
  ii.Device = dev_;
  ii.QueueFamily = qfam_;
  ii.Queue = queue_;
  ii.DescriptorPoolSize = 16;  // the font atlas and a few pictures
  // ImGui keeps vertex buffers per "image" and reuses one after ImageCount draws: more than the frames in flight
  ii.MinImageCount = 2;
  ii.ImageCount = kFrames + 1;
  ii.UseDynamicRendering = true;
  ii.PipelineInfoMain.PipelineRenderingCreateInfo = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
  ii.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
  ii.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &ui_format_;
  ii.CheckVkResultFn = check_vk;
  if (!ImGui_ImplVulkan_Init(&ii)) {
    std::fprintf(stderr, "render: ui: the Vulkan renderer of the UI could not start\n");
    return false;
  }
  ui_ready_ = true;
  return true;
}

void VulkanBackend::overlay_shutdown() {
  overlay_ = nullptr;
  if (!ui_ready_) return;
  ui_ready_ = false;
  if (!ImGui::GetCurrentContext()) return;  // the context is gone already: nothing can be released through it
  if (dev_) vkDeviceWaitIdle(dev_);
  ImGui_ImplVulkan_Shutdown();
}

void VulkanBackend::overlay_new_frame() {
  if (ui_ready_) ImGui_ImplVulkan_NewFrame();
}

void VulkanBackend::record_overlay(VkCommandBuffer c, VkImageView view, VkFormat format, VkExtent2D extent,
                                   ImDrawData* draw_data) {
  if (!ui_ready_ || !draw_data || !draw_data->Valid) return;
  if (format != ui_format_ && format != VK_FORMAT_UNDEFINED) {  // a new swapchain with another format
    vkDeviceWaitIdle(dev_);                                     // the old pipeline may still be in use
    ui_format_ = format;
    ImGui_ImplVulkan_PipelineInfo pi{};
    pi.PipelineRenderingCreateInfo = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR};
    pi.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    pi.PipelineRenderingCreateInfo.pColorAttachmentFormats = &ui_format_;
    ImGui_ImplVulkan_CreateMainPipeline(&pi);
  }
  VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  ca.imageView = view;
  ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
  ri.renderArea = {{0, 0}, extent};
  ri.layerCount = 1;
  ri.colorAttachmentCount = 1;
  ri.pColorAttachments = &ca;
  vkCmdBeginRendering(c, &ri);
  ImGui_ImplVulkan_RenderDrawData(draw_data, c);  // (new font textures are uploaded on the queue right here)
  vkCmdEndRendering(c);
  invalidate_state();  // ImGui bound its own pipeline, buffers and descriptors
}

bool VulkanBackend::render_overlay_rgba(ImDrawData* draw_data, std::vector<uint8_t>& rgba, int& w, int& h) {
  if (!ui_ready_ || !draw_data || !draw_data->Valid) return false;
  w = (int)std::lround(draw_data->DisplaySize.x * draw_data->FramebufferScale.x);
  h = (int)std::lround(draw_data->DisplaySize.y * draw_data->FramebufferScale.y);
  if (w <= 0 || h <= 0 || w > 16384 || h > 16384) return false;
  Image img = make_image(
      (uint32_t)w, (uint32_t)h, 1, ui_format_,
      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
      VK_IMAGE_ASPECT_COLOR_BIT);
  if (!img.img) return false;
  end_rendering();
  VkCommandBuffer c = cmd();
  barrier(c, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  VkClearColorValue black{};
  black.float32[3] = 1.0f;
  const VkImageSubresourceRange rr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdClearColorImage(c, img.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &rr);
  barrier(c, img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  record_overlay(c, img.view, ui_format_, {(uint32_t)w, (uint32_t)h}, draw_data);
  const bool ok = readback(img, 0, 0, w, h, rgba);  // waits for the GPU
  destroy_image(img);
  if (!ok) return false;
  for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
    if (is_bgra(ui_format_)) std::swap(rgba[i], rgba[i + 2]);
    rgba[i + 3] = 255;
  }
  return true;
}

}  // namespace fzgx::render::vk
