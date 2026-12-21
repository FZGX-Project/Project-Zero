// Vulkan backend: the GX draw pipelines (docs/RENDERER.md "Pipelines").
//
// Every combination of the fixed-function state that is Vulkan pipeline state (a pipeline key, vk_pipelines.h) needs a
// VkPipeline of its own, and the driver compiles the shaders when one is created: usually a fraction of a millisecond
// (the driver keeps compiled shaders on disk), but up to 200 ms the first time after a driver update - a late picture
// when it happens while the game draws. So a worker thread, started as soon as the device exists, makes one pipeline
// after the other: the 7 EFB clear pipelines (one per write mask, vk_draw.cpp), the keys the game is known to use
// (pipeline_keys.inc, recorded from the test scenarios with tools/render/pipeline_keys.py), then the keys this computer
// needed before that no list had (the learned list <save>/vulkan_pipelines.txt). A pipeline the game needs before the
// worker came to it is made on the game thread as before 0.2.1; if the worker is making that very one at that moment,
// the game thread waits for it instead. The pipelines are kept in one table of slots (the GX keys, then the clear
// masks: vk_pipelines.h kPipelineSlots) per sample mode of edge smoothing (vk_pipelines.h kSampleModes: the EFB's
// samples are pipeline state); whoever claims a slot in the mode's pipe_state_ makes it, so nothing is made twice, and
// every pipeline made is in a pipe_table_, which destroy_pipelines empties. A change of edge smoothing (vk_msaa.cpp
// prepare_samples, then the switch) has the worker make the lists' keys for the new mode, as at start, and makes the
// draws use that mode's table; the worker also makes what a post-process smoothing mode needs (vk_postaa.cpp) as soon
// as it is set, and (0.4.0) sample mode 0's keys while the EFB is multisampled and the shadow quality is above Normal
// (the shadow pass draws single-sampled: vk_shadowpass.cpp). pipelines_pending / wait_pipelines_ready let the in-game
// menu wait for all of them before the game goes on. A
// key that no list has is logged and added to the learned list; the worker writes the file (the game thread never
// waits for the disk). The worker stops (and is joined) at shutdown - also when the launcher switches the graphics API
// (the in-game menu's "Restart now" starts the program again) - and when the device is lost.
//
// No VkPipelineCache: each key is made once per device, and the drivers keep caches of their own (on disk, some
// in memory too), so a cache of ours, in memory or in a file, would add nothing.
//
// Development switches (environment):
//   FZGX_PIPELINES=off          no pre-building: every pipeline is made when the game first needs it (as before 0.2.1)
//   FZGX_PIPELINES=wait         render::init waits until the worker has made all its keys (the first frame needs none)
//   FZGX_PIPELINE_KEYS_OUT=FILE records the keys the game uses: no pre-building, every key made is appended to FILE as
//                               "0x<key> <display copies so far>" ("%p" in FILE becomes the process id, for parallel
//                               runs); tools/render/pipeline_keys.py makes pipeline_keys.inc from such files
//   FZGX_PIPELINE_DELAY_MS=N    the worker waits N ms before each pipeline it makes, as with a driver whose shader
//                               cache does not have them yet (tests of the in-game menu's wait: ctest app_ingame_menu)
//   FZGX_SHADOW_PASS_WAIT=0     a headless or virtual-time run does not wait for the shadow pass's pipelines either:
//                               it declines the pass until the worker has made them, as a player's window does
//                               (vk_shadowpass.cpp; ctest render_pipelines_msaa4_shadow_live_decline)
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "dolphin/gx.h"
#include "stall_marker.h"
#include "vk_internal.h"

namespace fzgx::render::vk {

namespace {

// kGameKeys: the keys the game uses, in the order the scenarios first needed them
#include "pipeline_keys.inc"

using Clock = std::chrono::steady_clock;

int delay_ms() {  // FZGX_PIPELINE_DELAY_MS (development)
  static const int ms = [] {
    const char* e = std::getenv("FZGX_PIPELINE_DELAY_MS");
    return e ? std::clamp(std::atoi(e), 0, 1000) : 0;
  }();
  return ms;
}

uint64_t ns_since(Clock::time_point t0) {
  return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count();
}

std::filesystem::path path_of(const std::string& utf8) {
  return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

std::string utf8_of(const std::filesystem::path& p) {
  const std::u8string u = p.u8string();
  return std::string(u.begin(), u.end());
}

FILE* open_file(const std::string& utf8, const char* mode) {
#ifdef _WIN32
  wchar_t wmode[8] = {};
  for (int i = 0; i < 7 && mode[i]; i++) wmode[i] = (wchar_t)mode[i];
  return _wfopen(path_of(utf8).c_str(), wmode);
#else
  return std::fopen(utf8.c_str(), mode);
#endif
}

VkBlendFactor src_factor(uint32_t v) {
  static const VkBlendFactor t[8] = {VK_BLEND_FACTOR_ZERO,      VK_BLEND_FACTOR_ONE,
                                     VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR,
                                     VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                     VK_BLEND_FACTOR_DST_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA};
  return t[v & 7];
}

VkBlendFactor dst_factor(uint32_t v) {
  static const VkBlendFactor t[8] = {VK_BLEND_FACTOR_ZERO,      VK_BLEND_FACTOR_ONE,
                                     VK_BLEND_FACTOR_SRC_COLOR, VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR,
                                     VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                     VK_BLEND_FACTOR_DST_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA};
  return t[v & 7];
}

// The backend whose worker runs (at most one: the renderer runs once at a time). When the process ends without
// render::shutdown (headless runs end with exit()), the atexit handler lets the worker write the keys it has queued.
std::mutex g_live_mutex;
VulkanBackend* g_live = nullptr;
bool g_atexit_set = false;

void finish_at_exit() {
  std::lock_guard<std::mutex> lk(g_live_mutex);
  if (g_live) g_live->finish_pipeline_worker(1000);
}

int process_id() {
#ifdef _WIN32
  return _getpid();
#else
  return (int)getpid();
#endif
}

}  // namespace

void worker_test_delay(int pipelines) {
  if (const int ms = delay_ms(); ms > 0 && pipelines > 0)
    std::this_thread::sleep_for(std::chrono::milliseconds(ms * pipelines));
}

// ---- keys and the learned list (vk_pipelines.h) -------------------------------------------------------------------

uint32_t pipeline_key(const RasterState& rs) {
#ifdef __APPLE__
  // macOS: a draw whose alpha test keeps every pixel has the key of the same draw with the test, plus kKeepsAllPixels
  // (vk_pipelines.h): its pipeline's shader has no discard
  if (!rs.alpha_test) {
    RasterState tested = rs;
    tested.alpha_test = true;
    return pipeline_key(tested) | kKeepsAllPixels;
  }
#endif
  uint32_t type = rs.blend_type & 3u, src = 0, dst = 0, lop = 0;
  if (type == GX_BM_BLEND) src = rs.blend_src & 7u, dst = rs.blend_dst & 7u;
  if (type == GX_BM_LOGIC) lop = rs.logic_op & 15u;
  return (uint32_t)rs.topology | (type << 2) | (src << 4) | (dst << 7) | (lop << 10) |
         ((rs.color_update ? 1u : 0u) << 14) | ((rs.alpha_update ? 1u : 0u) << 15) | ((rs.dst_alpha ? 1u : 0u) << 16) |
         ((rs.z_texture ? 1u : 0u) << 17);
}

#ifdef __APPLE__
// (vk_pipelines.h)
bool inverts_destination(const RasterState& rs) {
  return (rs.blend_type & 3u) == GX_BM_LOGIC && (rs.logic_op & 15u) == GX_LO_INV && !rs.dst_alpha;
}
#endif

RasterState pipeline_key_state(uint32_t key) {
  RasterState rs;
  rs.topology = (Topology)(key & 3u);
  rs.blend_type = (uint8_t)((key >> 2) & 3u);
  rs.blend_src = (uint8_t)((key >> 4) & 7u);
  rs.blend_dst = (uint8_t)((key >> 7) & 7u);
  rs.logic_op = (uint8_t)((key >> 10) & 15u);
  rs.color_update = ((key >> 14) & 1u) != 0;
  rs.alpha_update = ((key >> 15) & 1u) != 0;
  rs.dst_alpha = ((key >> 16) & 1u) != 0;
  rs.z_texture = ((key >> 17) & 1u) != 0;
#ifdef __APPLE__
  rs.alpha_test = (key & kKeepsAllPixels) == 0;
#endif
  return rs;
}

const char* sample_mode_name(uint32_t mode) {
  static const char* const kNames[kSampleModes] = {"1 sample", "MSAA 2x", "MSAA 4x", "MSAA 8x",
                                                   "SSAA 2x",  "SSAA 4x", "SSAA 8x"};
  return mode < kSampleModes ? kNames[mode] : "?";
}

LearnedList load_learned_list(const std::string& path) {
  LearnedList l;
  FILE* f = open_file(path, "rb");
  if (!f) {
    l.status = errno == ENOENT ? LearnedList::Status::missing : LearnedList::Status::unreadable;
    return l;
  }
  std::string text;
  char buf[4096];
  size_t n = 0;
  bool error = false;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) {
    text.append(buf, n);
    if (text.size() > (8u << 20)) break;  // far more than every key once: not a list of ours (the header decides)
  }
  error = std::ferror(f) != 0;
  std::fclose(f);
  if (error) {
    l.status = LearnedList::Status::unreadable;
    return l;
  }
  if (text.empty()) return l;  // as missing: written anew
  l.ends_with_newline = text.back() == '\n';
  if (!l.ends_with_newline) {  // the last line was cut off (the program ended while it was written): skipped
    const size_t end = text.rfind('\n');
    text.resize(end == std::string::npos ? 0 : end + 1);
    l.bad_lines++;
    if (text.empty()) {  // not even the first line is complete: not a list of this layout
      l.status = LearnedList::Status::dropped;
      return l;
    }
  }
  std::vector<bool> seen(kPipelineKeyCount);
  const std::string header = std::string(kLearnedListHeader) + std::to_string(kPipelineKeyLayout);
  size_t pos = 0;
  for (int line = 0; pos < text.size(); line++) {
    size_t end = text.find('\n', pos);
    if (end == std::string::npos) end = text.size();
    std::string s = text.substr(pos, end - pos);
    pos = end + 1;
    while (!s.empty() && (s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t')) b++;
    s.erase(0, b);
    if (line == 0) {
      if (s != header) {  // another key layout, or not such a file: dropped
        l.status = LearnedList::Status::dropped;
        l.keys.clear();
        return l;
      }
      continue;
    }
    if (s.empty() || s[0] == '#') continue;
    size_t i = 0;
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) i = 2;
    uint32_t key = 0;
    bool ok = i < s.size() && s.size() - i <= 8;
    for (; ok && i < s.size(); i++) {
      const char c = s[i];
      const int d = c >= '0' && c <= '9'   ? c - '0'
                    : c >= 'a' && c <= 'f' ? c - 'a' + 10
                    : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                           : -1;
      if (d < 0) ok = false;
      key = key * 16 + (uint32_t)(d < 0 ? 0 : d);
    }
    if (!ok || key >= kPipelineKeyCount) {
      l.bad_lines++;
      continue;
    }
    if (!seen[key]) l.keys.push_back(key), seen[key] = true;
  }
  l.status = LearnedList::Status::ok;
  return l;
}

bool write_learned_keys(const std::string& path, const std::vector<uint32_t>& keys, bool fresh, bool ends_with_newline,
                        std::string& error) {
  std::string out;
  bool rewrite = fresh;
  if (fresh) {
    out = std::string(kLearnedListHeader) + std::to_string(kPipelineKeyLayout) +
          "\n# The graphics pipelines Project Zero had to make during play because no list of the program had them\n"
          "# (docs/RENDERER.md \"Pipelines\"): they are made at start, before the game needs them. Safe to delete.\n";
  } else if (!ends_with_newline) {
    // the last line was cut off: the file is written again without it (ended by a newline it would become a key of
    // its own: "0x0c2c4" cut to "0x0c2" is key 0x000c2), then the keys
    if (FILE* in = open_file(path, "rb")) {
      char buf[4096];
      size_t n = 0;
      while ((n = std::fread(buf, 1, sizeof buf, in)) > 0) out.append(buf, n);
      std::fclose(in);
    }
    const size_t end = out.rfind('\n');
    out.resize(end == std::string::npos ? 0 : end + 1);
    rewrite = true;
  }
  char line[16];
  for (uint32_t k : keys) {
    std::snprintf(line, sizeof line, "0x%05x\n", k);
    out += line;
  }
  FILE* f = open_file(path, rewrite ? "wb" : "ab");
  if (!f) {
    error = "could not write " + path;
    return false;
  }
  bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
  ok = std::fclose(f) == 0 && ok;
  if (!ok) error = "could not write " + path;
  return ok;
}

// ---- the pipelines -------------------------------------------------------------------------------------------------

VkPipeline VulkanBackend::make_gx_pipeline(uint32_t key, uint32_t mode, VkResult& result) {
  const RasterState rs = pipeline_key_state(key);
  VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                           {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
  st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  st[0].module = vs_;
#ifdef __APPLE__
  if (rs.topology == Topology::Lines) st[0].module = lines_vs_;
#endif
  st[0].pName = "main";
  st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  // constant destination alpha (GXSetDstAlpha) with dual-source blending: the shader writes the constant as the alpha
  // and the TEV's alpha as its second output, which the colour's blend factors use (the console's rule; docs/RENDERER.md
  // "Constant destination alpha"). Not when a logic op is performed (only with the logicOp feature; without it the
  // logic op is dropped below and the draw gets the constant like a plain draw; OpenGL always performs it, gl_draw.cpp:
  // the same rule), nor without the dualSrcBlend feature or with FZGX_VK_NO_DUAL_SRC=1 (then the old approximation
  // below: the TEV's alpha times the constant).
  const bool dual = rs.dst_alpha && fs_dual_ && fs_ztex_dual_ && !((rs.blend_type & 3u) == GX_BM_LOGIC && feats_.logicOp);
  st[1].module = rs.z_texture ? (dual ? fs_ztex_dual_ : fs_ztex_) : (dual ? fs_dual_ : fs_);
#if defined(__linux__) || defined(__APPLE__)
  // supersampling: the versions whose inputs are interpolated at each sample (vk_msaa.cpp)
  if (sample_mode_shading(mode) && fs_per_sample_) {
    st[1].module = rs.z_texture ? (dual ? fs_ztex_dual_per_sample_ : fs_ztex_per_sample_)
                                : (dual ? fs_dual_per_sample_ : fs_per_sample_);
  }
#endif
  st[1].pName = "main";
#ifdef __APPLE__
  const VkBool32 alpha_test = rs.alpha_test;  // gx.frag kAlphaTest
  const VkSpecializationMapEntry alpha_test_entry{0, 0, sizeof alpha_test};
  const VkSpecializationInfo constants{1, &alpha_test_entry, sizeof alpha_test, &alpha_test};
  st[1].pSpecializationInfo = &constants;
#endif

  VkVertexInputBindingDescription bind{0, sizeof(GpuVertex), VK_VERTEX_INPUT_RATE_VERTEX};
  const VkVertexInputAttributeDescription attrs[13] = {
      {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},     {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12},
      {2, 0, VK_FORMAT_R32G32B32_SFLOAT, 24},    {3, 0, VK_FORMAT_R32G32B32_SFLOAT, 36},
      {4, 0, VK_FORMAT_R8G8B8A8_UNORM, 48},      {5, 0, VK_FORMAT_R8G8B8A8_UNORM, 52},
      {6, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 56}, {7, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 72},
      {8, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 88}, {9, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 104},
      {10, 0, VK_FORMAT_R8G8B8A8_UINT, 120},     {11, 0, VK_FORMAT_R8G8B8A8_UINT, 124},
      {12, 0, VK_FORMAT_R8G8B8A8_UINT, 128}};
  VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  vi.vertexBindingDescriptionCount = 1;
  vi.pVertexBindingDescriptions = &bind;
  vi.vertexAttributeDescriptionCount = 13;
  vi.pVertexAttributeDescriptions = attrs;
  VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  ia.topology = rs.topology == Topology::Points  ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
                : rs.topology == Topology::Lines ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST
                                                 : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
#ifdef __APPLE__
  if (rs.topology == Topology::Lines) ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;  // vk_wide_lines.cpp
#endif
  VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  vp.viewportCount = vp.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo rz{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rz.polygonMode = VK_POLYGON_MODE_FILL;
  rz.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  // edge smoothing: the EFB's samples; supersampling shades every sample (also the edges alpha tests cut into textures)
  ms.rasterizationSamples = (VkSampleCountFlagBits)sample_mode_samples(mode);
  if (sample_mode_shading(mode)) {
    ms.sampleShadingEnable = VK_TRUE;
    ms.minSampleShading = 1.0f;
  }
  VkPipelineDepthStencilStateCreateInfo dss{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};

  VkPipelineColorBlendAttachmentState cba{};
  cba.colorWriteMask =
      (rs.color_update ? (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT) : 0u) |
      (rs.alpha_update ? VK_COLOR_COMPONENT_A_BIT : 0u);
  VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  cb.attachmentCount = 1;
  cb.pAttachments = &cba;
  const uint32_t type = rs.blend_type & 3u;
  cba.colorBlendOp = cba.alphaBlendOp = VK_BLEND_OP_ADD;
  cba.srcColorBlendFactor = cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
  cba.dstColorBlendFactor = cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
  if (type == GX_BM_LOGIC && feats_.logicOp) {
    cb.logicOpEnable = VK_TRUE;
    cb.logicOp = (VkLogicOp)(rs.logic_op & 15u);  // GXLogicOp has the VkLogicOp order
  } else if (type == GX_BM_BLEND) {
    cba.blendEnable = VK_TRUE;
    cba.srcColorBlendFactor = cba.srcAlphaBlendFactor = src_factor(rs.blend_src);
    cba.dstColorBlendFactor = cba.dstAlphaBlendFactor = dst_factor(rs.blend_dst);
  } else if (type == GX_BM_SUBTRACT) {
    cba.blendEnable = VK_TRUE;
    cba.dstColorBlendFactor = cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.colorBlendOp = cba.alphaBlendOp = VK_BLEND_OP_REVERSE_SUBTRACT;
  }
#ifdef __APPLE__
  // no logic ops in Metal: the only one the game uses inverts the destination, white * (1 - destination)
  if (inverts_destination(rs)) {
    cba.blendEnable = VK_TRUE;
    cba.srcColorBlendFactor = cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
  }
#endif
  if (dual) {  // constant destination alpha: the shader's alpha is the constant, written as it is
    const auto src1 = [](VkBlendFactor f) {
      return f == VK_BLEND_FACTOR_SRC_ALPHA             ? VK_BLEND_FACTOR_SRC1_ALPHA
             : f == VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA ? VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA
                                                        : f;
    };
    cba.srcColorBlendFactor = src1(cba.srcColorBlendFactor);
    cba.dstColorBlendFactor = src1(cba.dstColorBlendFactor);
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    cba.alphaBlendOp = VK_BLEND_OP_ADD;
  } else if (rs.dst_alpha && !cb.logicOpEnable) {  // (no dual-source blending: the TEV's alpha times the constant)
    cba.blendEnable = VK_TRUE;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_CONSTANT_ALPHA;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    cba.alphaBlendOp = VK_BLEND_OP_ADD;
  }

  const VkDynamicState dyn[] = {
      VK_DYNAMIC_STATE_VIEWPORT,         VK_DYNAMIC_STATE_SCISSOR,           VK_DYNAMIC_STATE_CULL_MODE,
      VK_DYNAMIC_STATE_FRONT_FACE,       VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
      VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_LINE_WIDTH,        VK_DYNAMIC_STATE_BLEND_CONSTANTS};
  VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  ds.dynamicStateCount = (uint32_t)(sizeof dyn / sizeof dyn[0]);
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
  pci.layout = gx_layout_;
  VkPipeline p = VK_NULL_HANDLE;
  result = vkCreateGraphicsPipelines(dev_, VK_NULL_HANDLE, 1, &pci, nullptr, &p);
  if (result != VK_SUCCESS) {
    std::fprintf(stderr, "render: pipeline creation failed (key %08x, %s)\n", key, sample_mode_name(mode));
    p = VK_NULL_HANDLE;
  }
  return p;
}

VkPipeline VulkanBackend::make_pipeline(uint32_t mode, uint32_t slot, VkResult& result) {
  return slot < kPipelineKeyCount ? make_gx_pipeline(slot, mode, result)
                                  : make_clear_pipeline(slot - kPipelineKeyCount, mode, result);
}

void VulkanBackend::publish_pipeline(uint32_t mode, uint32_t slot, VkPipeline p) {
  pipe_tables_[mode][slot].store(p, std::memory_order_release);
  pipe_count_.fetch_add(1, std::memory_order_relaxed);
  {
    std::lock_guard<std::mutex> lk(pipe_mutex_);  // (a waiting game thread checks the state under the mutex)
    pipe_states_[mode][slot].store(kPipeMade, std::memory_order_release);
  }
  pipe_cv_.notify_all();
}

VkPipeline VulkanBackend::pipeline_slow(uint32_t slot) {
  std::atomic<uint8_t>& state = pipe_state_[slot];
  uint8_t s = kPipeNone;
  if (state.compare_exchange_strong(s, kPipeMaking, std::memory_order_acq_rel)) {
    // nobody made it and nobody is making it: made here, on the game thread, as before 0.2.1
    const auto t0 = Clock::now();
    VkResult r = VK_SUCCESS;
    VkPipeline p = VK_NULL_HANDLE;
    {
      // (the stall catcher's marker, stall_marker.h: the driver compiles the shaders for this state)
      const fzgx::stall::Block making("vk pipeline creation on the game thread (not made beforehand)");
      p = make_pipeline(pipe_mode_, slot, r);
    }
    const uint64_t ns = ns_since(t0);
    publish_pipeline(pipe_mode_, slot, p);
    Timing& tm = timing_mut();
    tm.pipelines++;
    tm.pipeline_ns += ns;
    if (slot >= kPipelineKeyCount) return p;  // a clear pipeline: in no key list
    const uint32_t key = slot;
    if (!pipe_keys_out_.empty()) {  // development: the keys the game uses
      const PipeWrite w{key, stats().frames, false};
      if (pipe_worker_running_) {
        {
          std::lock_guard<std::mutex> lk(pipe_mutex_);
          pipe_writes_.push_back(w);
        }
        pipe_cv_.notify_all();
      } else {
        write_pipeline_keys({w});
      }
    }
    if (!pipe_listed_[key]) learn_pipeline(key, (double)ns * 1e-6);
    return p;
  }
  if (s == kPipeMaking) {  // the worker is making this very one: wait for it (at most the time of one pipeline)
    const auto t0 = Clock::now();
    {
      const fzgx::stall::Block waiting("vk pipeline wait (the worker thread is making it)");  // (stall_marker.h)
      std::unique_lock<std::mutex> lk(pipe_mutex_);
      pipe_cv_.wait(lk, [&] { return state.load(std::memory_order_acquire) == kPipeMade; });
    }
    Timing& tm = timing_mut();
    tm.pipeline_waits++;
    tm.pipeline_wait_ns += ns_since(t0);
  }
  return pipe_table_[slot].load(std::memory_order_acquire);  // (null: its creation failed; not tried again)
}

void VulkanBackend::learn_pipeline(uint32_t key, double ms) {
  if (pipe_learn_path_.empty()) return;  // no save folder (tests, tools)
  std::printf("pipelines: 0x%05x was in no list: made on the game thread in %.1f ms (added to %s)\n", key, ms,
              kLearnedListName);
  std::fflush(stdout);
  const PipeWrite w{key, 0, true};
  if (!pipe_worker_running_) {  // (the worker could not start, or the device was lost)
    write_pipeline_keys({w});
    return;
  }
  {
    std::lock_guard<std::mutex> lk(pipe_mutex_);
    pipe_writes_.push_back(w);
  }
  pipe_cv_.notify_all();
}

void VulkanBackend::write_pipeline_keys(const std::vector<PipeWrite>& writes) {
  std::vector<uint32_t> learned;
  std::string dev;
  char line[48];
  for (const PipeWrite& w : writes) {
    if (w.learned) {
      learned.push_back(w.key);
    } else {
      std::snprintf(line, sizeof line, "0x%05x %llu\n", w.key, (unsigned long long)w.frames);
      dev += line;
    }
  }
  if (!learned.empty()) {
    std::string error;
    if (write_learned_keys(pipe_learn_path_, learned, pipe_learn_fresh_, pipe_learn_newline_, error)) {
      pipe_learn_fresh_ = false;
      pipe_learn_newline_ = true;
    } else {
      std::fprintf(stderr, "render: pipelines: %s\n", error.c_str());
    }
  }
  if (!dev.empty()) {
    if (FILE* f = open_file(pipe_keys_out_, "ab")) {
      std::fwrite(dev.data(), 1, dev.size(), f);
      std::fclose(f);
    } else {
      std::fprintf(stderr, "render: pipelines: could not write %s\n", pipe_keys_out_.c_str());
    }
  }
}

bool VulkanBackend::start_pipelines() {
  // the table of the sample mode the EFB was made with (vk_msaa.cpp; the others when a switch first uses them)
  for (uint32_t m = 0; m < kSampleModes; m++) {
    pipe_tables_[m].reset();
    pipe_states_[m].reset();
    pipe_mode_built_[m] = false;
  }
  pipe_mode_ = sample_mode(samples_, sample_shading_);
  pipe_tables_[pipe_mode_].reset(new std::atomic<VkPipeline>[kPipelineSlots]());
  pipe_states_[pipe_mode_].reset(new std::atomic<uint8_t>[kPipelineSlots]());
  pipe_table_ = pipe_tables_[pipe_mode_].get();
  pipe_state_ = pipe_states_[pipe_mode_].get();
  pipe_build_mode_ = pipe_mode_;  // the worker's first pass
  pipe_wanted_mode_ = pipe_mode_;
  pipe_running_mode_ = kNoMode;
  pipe_passes_ = 0;
  pipe_count_ = 0;
  pipe_listed_.assign(kPipelineKeyCount, 0);
  pipe_prebuild_.clear();
  pipe_writes_.clear();
  pipe_stop_ = false;
  pipe_done_ = false;
  pipe_finished_ = false;
  pipe_reported_ = false;
  pipe_built_clear_ = pipe_built_list_ = pipe_built_learned_ = pipe_prebuild_ns_ = pipe_skipped_ = 0;
  pipe_mode0_wanted_ = false;
  pipe_mode0_running_ = false;
  pass_declined_ = false;

  // the clear pipelines (every display copy of the game clears), the game's list, then the learned keys it does not
  // have
  for (uint32_t mask = 1; mask < kClearMaskCount; mask++) pipe_prebuild_.push_back(clear_pipeline_slot(mask));
  pipe_clear_end_ = pipe_prebuild_.size();
  for (uint32_t k : kGameKeys)
    if (k < kPipelineKeyCount && !pipe_listed_[k]) pipe_listed_[k] = 1, pipe_prebuild_.push_back(k);
#ifdef __APPLE__
  // macOS: every listed draw key also with kKeepsAllPixels (vk_pipelines.h), so that the draws without discard have
  // their pipelines ready too
  for (size_t i = pipe_clear_end_, n = pipe_prebuild_.size(); i < n; i++)
    if (const uint32_t k = pipe_prebuild_[i] | kKeepsAllPixels; !pipe_listed_[k])
      pipe_listed_[k] = 1, pipe_prebuild_.push_back(k);
#endif
  pipe_from_list_ = pipe_prebuild_.size();
  pipe_learn_path_.clear();
  if (!cfg_.save_dir.empty()) {
    pipe_learn_path_ = utf8_of(path_of(cfg_.save_dir) / kLearnedListName);
    const LearnedList l = load_learned_list(pipe_learn_path_);
    pipe_learn_fresh_ = l.status != LearnedList::Status::ok;
    pipe_learn_newline_ = l.ends_with_newline;
    for (uint32_t k : l.keys)
      if (!pipe_listed_[k]) pipe_listed_[k] = 1, pipe_prebuild_.push_back(k);
    if (l.status == LearnedList::Status::dropped)
      std::printf("pipelines: %s is not a list of this version's pipelines (key layout %d): it is written anew\n",
                  pipe_learn_path_.c_str(), kPipelineKeyLayout);
    else if (l.status == LearnedList::Status::unreadable)
      std::fprintf(stderr, "render: pipelines: could not read %s\n", pipe_learn_path_.c_str());
    if (l.bad_lines > 0)
      std::printf("pipelines: %d line(s) of %s skipped (not a pipeline key, or the last line cut off)\n", l.bad_lines,
                  pipe_learn_path_.c_str());
  }

  // development switches
  const char* mode = std::getenv("FZGX_PIPELINES");
  const bool off = mode && std::strcmp(mode, "off") == 0;
  const bool wait = mode && std::strcmp(mode, "wait") == 0;
  pipe_keys_out_.clear();
  if (const char* e = std::getenv("FZGX_PIPELINE_KEYS_OUT"); e && *e) {
    pipe_keys_out_ = e;
    if (const size_t p = pipe_keys_out_.find("%p"); p != std::string::npos)
      pipe_keys_out_.replace(p, 2, std::to_string(process_id()));
  }
  if (off || !pipe_keys_out_.empty()) {
    pipe_prebuild_.clear();
    pipe_clear_end_ = pipe_from_list_ = 0;
    std::printf("pipelines: no pre-building (%s)\n", off ? "FZGX_PIPELINES=off" : "FZGX_PIPELINE_KEYS_OUT");
    std::fflush(stdout);
  }
  const char* pass_wait = std::getenv("FZGX_SHADOW_PASS_WAIT");
  pass_no_wait_ = pass_wait && std::strcmp(pass_wait, "0") == 0;
  // edge smoothing on and a higher shadow quality already (the graphics API switched in the launcher): sample mode 0's
  // keys for the shadow pass right after the EFB's mode's (the worker's loop: pipe_mode0_wanted_)
  if (samples_ > 1 && shadow_quality() > 1 && !pipe_prebuild_.empty() && pipe_mode_ != 0) {
    pipe_tables_[0].reset(new std::atomic<VkPipeline>[kPipelineSlots]());
    pipe_states_[0].reset(new std::atomic<uint8_t>[kPipelineSlots]());
    pipe_mode0_wanted_ = true;
  }

  // the worker: makes the keys, then writes the learned list (and FZGX_PIPELINE_KEYS_OUT) until it is stopped
  try {
    pipe_thread_ = std::thread([this] { pipeline_worker(); });
  } catch (const std::exception&) {  // no thread: every pipeline is made when the game needs it
    std::fprintf(stderr, "render: pipelines: the worker thread could not start\n");
    pipe_prebuild_.clear();
    pipe_done_ = true;
    pipe_reported_ = true;
    return true;
  }
  pipe_worker_running_ = true;
  {
    std::lock_guard<std::mutex> lk(g_live_mutex);
    g_live = this;
    if (!g_atexit_set) g_atexit_set = std::atexit(finish_at_exit) == 0;
  }
  if (wait) {  // development: nothing is left for the game thread
    {
      std::unique_lock<std::mutex> lk(pipe_mutex_);
      pipe_cv_.wait(lk, [&] { return pipe_done_.load(); });
    }
    report_pipelines();
  }
  return true;
}

void VulkanBackend::pipeline_worker() {
  // At the normal priority, like the game thread: below it, a busy machine could hold the worker back in the middle of
  // a key the game thread then waits for. Its work is short (all keys in tens of milliseconds while the driver's cache
  // has them) and happens at start, while the game loads (and after a switch of edge smoothing).
  // Its loop: what the post-process smoothing mode set needs (vk_postaa.cpp request_post_aa: first, also between two
  // keys of a pass, since a display copy may be waiting for it), a pass over the keys for the sample mode asked for
  // (pipe_build_mode_: at start the EFB's, then each one a switch asks for), the learned list's (and
  // FZGX_PIPELINE_KEYS_OUT's) writes the game thread queues, until stopped.
  // 0.4.0 (nothing of it runs with the default options): the window passes' pipelines
  // (vk_present.cpp run_present_jobs, asked with present_job_) right after the post-process smoothing's, and the keys
  // of sample mode 0 after the EFB's own mode's pass while the EFB is multisampled (the shadow pass draws
  // single-sampled; want_mode0_pipelines). New Vulkan pipelines are never made on the game thread (0.2.1).
  std::unique_lock<std::mutex> lk(pipe_mutex_);
  for (;;) {
    pipe_cv_.wait(lk, [&] {
      return pipe_stop_.load() || !pipe_writes_.empty() || pipe_build_mode_ != kNoMode || post_job_[0].load() ||
             post_job_[1].load() || present_job_.load() || pipe_mode0_wanted_.load();
    });
    if ((post_job_[0].load() || post_job_[1].load()) && !pipe_stop_.load()) {
      lk.unlock();
      run_post_jobs();
      lk.lock();
      continue;
    }
    if (present_job_.load() && !pipe_stop_.load()) {
      lk.unlock();
      run_present_jobs();  // (clears present_job_)
      lk.lock();
      continue;
    }
    if (pipe_build_mode_ != kNoMode && !pipe_stop_.load()) {
      const uint32_t mode = pipe_build_mode_.exchange(kNoMode);
      pipe_running_mode_ = mode;
      lk.unlock();
      prebuild_pass(mode);
      lk.lock();
      pipe_running_mode_ = kNoMode;
      if (pipe_build_mode_ == kNoMode) pipe_done_ = true;  // (else the next pass follows: still not done)
      pipe_cv_.notify_all();
      continue;
    }
    if (pipe_mode0_wanted_.exchange(false) && !pipe_stop_.load()) {  // (after the EFB's own mode: above)
      pipe_mode0_running_ = true;  // (with the request taken, under the mutex: the game thread sees one of them)
      lk.unlock();
      if (!pipe_mode_built_[0].load()) prebuild_pass(0, true);
      lk.lock();
      pipe_mode0_running_ = false;
      pipe_cv_.notify_all();
      continue;
    }
    if (!pipe_writes_.empty()) {
      std::vector<PipeWrite> writes;
      writes.swap(pipe_writes_);
      lk.unlock();
      write_pipeline_keys(writes);
      lk.lock();
      continue;
    }
    break;  // stopped, and everything is written
  }
  pipe_build_mode_ = kNoMode;
  pipe_done_ = true;  // (stopped before a pass it was asked for)
  pipe_finished_ = true;
  lk.unlock();
  pipe_cv_.notify_all();
}

// One pass of the worker: the pre-build list's keys for sample mode `mode`, in its table. It stops early when the
// worker is stopped or another mode is asked for (a second switch before this one's keys were made). A pass for the
// shadow pass (`for_pass`: sample mode 0 under a multisampled EFB) prints its own line and leaves the numbers of the
// EFB mode's pass to report_pipelines (which may not have printed them yet).
void VulkanBackend::prebuild_pass(uint32_t mode, bool for_pass) {
  const auto t0 = Clock::now();
  std::atomic<uint8_t>* const states = pipe_states_[mode].get();
  uint64_t clears = 0, from_list = 0, learned = 0, skipped = 0, last_ns = 0;
  bool complete = true;
  for (size_t i = 0; i < pipe_prebuild_.size(); i++) {
    if (pipe_stop_.load(std::memory_order_relaxed) || pipe_build_mode_.load(std::memory_order_relaxed) != kNoMode) {
      complete = false;
      break;
    }
    if (post_job_[0].load(std::memory_order_relaxed) || post_job_[1].load(std::memory_order_relaxed))
      run_post_jobs();  // (the post-process smoothing set meanwhile: a display copy may wait for it)
    const uint32_t slot = pipe_prebuild_[i];
    uint8_t s = kPipeNone;
    if (!states[slot].compare_exchange_strong(s, kPipeMaking, std::memory_order_acq_rel)) {
      skipped++;  // the game thread needed it first and made it (or an earlier pass for this mode did)
      continue;
    }
    VkResult r = VK_SUCCESS;
    worker_test_delay(1);  // (development: FZGX_PIPELINE_DELAY_MS)
    publish_pipeline(mode, slot, make_pipeline(mode, slot, r));
    (i < pipe_clear_end_ ? clears : i < pipe_from_list_ ? from_list : learned)++;
    last_ns = ns_since(t0);
    if (r == VK_ERROR_DEVICE_LOST) {
      complete = false;
      break;
    }
  }
  if (for_pass) {
    // (the worker's own line, like the window passes' lines; the game thread never waits for it)
    std::printf("pipelines: the shadow pass's single-sample ones: %llu made in %.1f ms on the worker thread%s\n",
                (unsigned long long)(clears + from_list + learned), (double)last_ns * 1e-6,
                complete ? "" : " (stopped before the end: asked again later)");
    std::fflush(stdout);
    if (complete) pipe_mode_built_[mode] = true;
    return;
  }
  pipe_built_clear_ = clears;
  pipe_built_list_ = from_list;
  pipe_built_learned_ = learned;
  pipe_skipped_ = skipped;
  pipe_prebuild_ns_ = last_ns;
  pipe_pass_mode_ = mode;
  pipe_passes_++;
  if (complete) pipe_mode_built_[mode] = true;
}

void VulkanBackend::use_sample_mode(uint32_t mode) {
  if (mode >= kSampleModes || !pipe_table_) return;
  pipe_wanted_mode_ = mode;
  if (mode == pipe_mode_) return;
  prebuild_sample_mode(mode);  // (makes its table if needed; nothing when the worker made or is making its keys)
  pipe_mode_ = mode;
  pipe_table_ = pipe_tables_[mode].get();
  pipe_state_ = pipe_states_[mode].get();
  last_pipeline_ = VK_NULL_HANDLE;  // (the draw's cache of the last key's pipeline)
  last_pipeline_key_ = ~0u;
  bound_pipeline_ = VK_NULL_HANDLE;
}

void VulkanBackend::prebuild_sample_mode(uint32_t mode) {
  if (mode >= kSampleModes || !pipe_table_) return;
  if (!pipe_tables_[mode]) {  // made here, before the worker can be told about it (it reads it after the mutex)
    pipe_tables_[mode].reset(new std::atomic<VkPipeline>[kPipelineSlots]());
    pipe_states_[mode].reset(new std::atomic<uint8_t>[kPipelineSlots]());
  }
  if (!pipe_worker_running_ || pipe_prebuild_.empty() || pipe_mode_built_[mode].load()) return;
  {
    std::lock_guard<std::mutex> lk(pipe_mutex_);
    // (asked for already, or its pass is under way and nothing else was asked for since: it goes on)
    if (pipe_build_mode_ == mode || (pipe_running_mode_ == mode && pipe_build_mode_ == kNoMode)) return;
    pipe_build_mode_ = mode;
    pipe_done_ = false;
  }
  pipe_cv_.notify_all();
  pipe_reported_ = false;  // the pass's log line
}

// 0.4.0 hook (the shadow pass under a multisampled EFB): the worker makes sample mode 0's keys too, after the
// pass of the EFB's own mode. Game thread; nothing when they are made already or there is no worker.
void VulkanBackend::want_mode0_pipelines() {
  if (!pipe_table_ || pipe_mode_built_[0].load()) return;
  if (!pipe_tables_[0]) {  // (made here, before the worker can be told about it, as prebuild_sample_mode does)
    pipe_tables_[0].reset(new std::atomic<VkPipeline>[kPipelineSlots]());
    pipe_states_[0].reset(new std::atomic<uint8_t>[kPipelineSlots]());
  }
  if (!pipe_worker_running_ || pipe_prebuild_.empty()) return;
  {
    std::lock_guard<std::mutex> lk(pipe_mutex_);
    pipe_mode0_wanted_ = true;
  }
  pipe_cv_.notify_all();
}

// The shadow pass draws with sample mode 0's pipelines (vk_shadowpass.cpp): while the EFB is multisampled and the
// shadow quality is above Normal, the worker must have made them before the next pass (unless it has stopped). Game
// thread.
bool VulkanBackend::mode0_wanted_for_shadows() const {
  return samples_ > 1 && shadow_quality() > 1 && pipe_worker_running_ && !pipe_prebuild_.empty() &&
         !pipe_stop_.load(std::memory_order_relaxed) && !pipe_mode_built_[0].load(std::memory_order_acquire);
}

// Asks the worker for them as soon as they are needed: once a frame (copy_to_display), from the in-game menu's wait
// (pipelines_pending: a shadow quality raised in the menu) and at a pass (begin_pass); again when a switch of the edge
// smoothing stopped the worker's pass for them before its end.
void VulkanBackend::ask_mode0_for_shadows() {
  if (!mode0_wanted_for_shadows()) return;
  if (pipe_mode0_wanted_.load() || pipe_mode0_running_.load()) return;  // (asked, or being made)
  want_mode0_pipelines();
}

bool VulkanBackend::pipelines_pending() {
  ask_mode0_for_shadows();  // (a shadow quality raised in the in-game menu: the menu waits for them too)
  return pipelines_pending_now();
}

bool VulkanBackend::pipelines_pending_now() {
  if (!pipe_worker_running_) return false;
  // the keys of the sample mode the EFB is to have, unless the worker gave up on them (stopped, device lost)
  if (!pipe_prebuild_.empty() && !pipe_mode_built_[pipe_wanted_mode_].load(std::memory_order_acquire) &&
      !pipe_done_.load(std::memory_order_acquire))
    return true;
  if (mode0_wanted_for_shadows()) return true;  // the shadow pass's (sample mode 0 under a multisampled EFB)
  return post_aa_pending();  // (vk_postaa.cpp)
}

bool VulkanBackend::wait_pipelines_ready(int ms) {
  if (pipelines_pending()) {
    const fzgx::stall::Block waiting(
        "vk pipelines wait (a change of the graphics options: the worker thread makes them)");
    std::unique_lock<std::mutex> lk(pipe_mutex_);
    pipe_cv_.wait_for(lk, std::chrono::milliseconds(std::max(ms, 0)), [&] { return !pipelines_pending_now(); });
  }
  if (pipelines_pending()) return false;
  if (!pipe_reported_) report_pipelines();  // (the pass's log line now, not at the next display copy)
  return true;
}

void VulkanBackend::report_pipelines() {
  if (pipe_reported_ || !pipe_done_.load(std::memory_order_acquire)) return;
  pipe_reported_ = true;
  const uint64_t clears = pipe_built_clear_, from_list = pipe_built_list_, learned = pipe_built_learned_;
  const uint64_t skipped = pipe_skipped_, ns = pipe_prebuild_ns_, built = clears + from_list + learned;
  Timing& tm = timing_mut();
  tm.prebuilt_pipelines += built;
  tm.prebuilt_ns += ns;
  if (pipe_prebuild_.empty() || pipe_passes_ == 0) return;
  char extra[160] = "", mode[48] = "";
  if (built + skipped < pipe_prebuild_.size())
    std::snprintf(extra, sizeof extra, "; stopped after %llu of %zu", (unsigned long long)(built + skipped),
                  pipe_prebuild_.size());
  else if (skipped > 0 && pipe_passes_ == 1)
    std::snprintf(extra, sizeof extra, "; the game thread needed %llu of them first and made them itself",
                  (unsigned long long)skipped);
  else if (skipped > 0)
    std::snprintf(extra, sizeof extra, "; %llu of them were made already", (unsigned long long)skipped);
  // (the edge smoothing's sample mode, unless it is the first pass without it: the line of 0.2.1)
  if (pipe_pass_mode_ != 0 || pipe_passes_ > 1)
    std::snprintf(mode, sizeof mode, " for %s", pipe_pass_mode_ == 0 ? "no edge smoothing"
                                                                     : sample_mode_name(pipe_pass_mode_));
  std::printf("pipelines: %llu pre-built in %.1f ms on a worker thread%s (%llu for clears, %llu from the list, %llu "
              "learned)%s\n",
              (unsigned long long)built, (double)ns * 1e-6, mode, (unsigned long long)clears,
              (unsigned long long)from_list, (unsigned long long)learned, extra);
  std::fflush(stdout);
}

void VulkanBackend::stop_pipeline_worker() {
  {
    std::lock_guard<std::mutex> lk(g_live_mutex);
    if (g_live == this) g_live = nullptr;
  }
  if (pipe_thread_.joinable()) {
    {
      std::lock_guard<std::mutex> lk(pipe_mutex_);
      pipe_stop_ = true;
    }
    pipe_cv_.notify_all();
    pipe_thread_.join();  // it ends after the pipeline it is making and the files it has to write
  }
  pipe_worker_running_ = false;
  report_pipelines();
}

void VulkanBackend::finish_pipeline_worker(int ms) {
  std::unique_lock<std::mutex> lk(pipe_mutex_);
  pipe_stop_ = true;
  pipe_cv_.notify_all();
  pipe_cv_.wait_for(lk, std::chrono::milliseconds(ms), [&] { return pipe_finished_; });
}

void VulkanBackend::destroy_pipelines() {
  for (uint32_t m = 0; m < kSampleModes; m++) {  // every sample mode's table
    if (pipe_tables_[m]) {
      for (uint32_t slot = 0; slot < kPipelineSlots; slot++)
        if (const VkPipeline p = pipe_tables_[m][slot].load(std::memory_order_relaxed))
          vkDestroyPipeline(dev_, p, nullptr);
    }
    pipe_tables_[m].reset();
    pipe_states_[m].reset();
  }
  pipe_table_ = nullptr;
  pipe_state_ = nullptr;
  pipe_count_ = 0;
  pipe_listed_.clear();
  pipe_listed_.shrink_to_fit();
}

}  // namespace fzgx::render::vk
