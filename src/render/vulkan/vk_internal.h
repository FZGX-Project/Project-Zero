// Vulkan 1.3 backend (volk + VMA): the EFB is a colour + depth render target at `scale_x` x `scale_y` times the
// native 640x528 (backend.h efb_scale_x); draws use one uber pipeline layout (push descriptors: vertex uniforms, pixel
// uniforms, 8 combined image samplers); EFB copies and clears are full-target triangles.
//
// Frames: two frame contexts (command buffers, fence, upload/vertex/uniform rings) alternate; a
// frame ends at present() or when a ring is full. Texture uploads go to a separate command buffer
// that is submitted just before the frame's draw commands.
#pragma once

#include <volk.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "../backend.h"
#include "../efb_resolve.h"
#include "vk_mem_alloc.h"
#include "vk_pipelines.h"

namespace fzgx::render::vk {

// Development (vk_pipelines.cpp, FZGX_PIPELINE_DELAY_MS): the worker thread waits as if `pipelines` pipelines took that
// long each (a cold driver shader cache); nothing without the variable.
void worker_test_delay(int pipelines);

#ifdef __APPLE__
// Loads MoltenVK for volk (vk_moltenvk.cpp); false (with a message on stderr) when it is not there.
bool load_moltenvk(bool headless);

// Lines as the triangles gx.vert -DWIDE_LINES widens (vk_wide_lines.cpp). The returned call's vertices and indices
// are kept here until the next one.
class WideLines {
 public:
  DrawCall triangles(const DrawCall& lines);

 private:
  std::vector<GpuVertex> vertices_;
  std::vector<uint32_t> indices_;
};

// gx.frag -DMETAL's push constants: what Metal's samplers and blending do not have.
struct MetalPush {
  float lod_bias[8] = {};  // per texture map
  uint32_t white = 0;      // the logic op GX_LO_INV, done by blending (vk_pipelines.cpp)
  bool operator==(const MetalPush&) const = default;
};
#endif

struct Buffer {
  VkBuffer buf = VK_NULL_HANDLE;
  VmaAllocation alloc = nullptr;
  uint8_t* map = nullptr;
  VkDeviceSize size = 0;
  VkDeviceSize head = 0;  // ring allocation offset
};

struct Image {
  VkImage img = VK_NULL_HANDLE;
  VmaAllocation alloc = nullptr;
  VkImageView view = VK_NULL_HANDLE;
  VkFormat fmt = VK_FORMAT_UNDEFINED;
  uint32_t w = 0, h = 0, levels = 1;
  VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
  VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
  bool copy_target = false;  // made by copy_to_texture (can be rendered to)
  float shown_at = 0.0f;     // display images: the aspect they are shown at (EfbCopy::aspect; 0 = display_aspect_)
  uint32_t samples = 1;      // samples per pixel (the multisampled EFB of edge smoothing: vk_msaa.cpp)
};

struct Frame {
  VkCommandBuffer cmd = VK_NULL_HANDLE, up = VK_NULL_HANDLE;
  bool cmd_open = false, up_open = false;
  VkFence fence = VK_NULL_HANDLE;
  bool in_flight = false;
  VkSemaphore acquire = VK_NULL_HANDLE;
  Buffer vring, uring, sring;
  std::vector<Image> dead_images;
  std::vector<Buffer> dead_buffers;
  std::vector<VkSampler> dead_samplers;  // drop_samplers (texture options): destroyed when the frame's fence signals
  // development timing: timestamps at the start and end of `cmd` (render.h timing())
  VkQueryPool queries = VK_NULL_HANDLE;
  bool query_open = false, query_written = false;
  // diagnostics: a thumbnail of the picture presented in this frame, copied into thumb_buf (request_thumbnail)
  Buffer thumb_buf;
  bool thumb_pending = false;
  int thumb_w = 0, thumb_h = 0;
};

struct SamplerHash {
  size_t operator()(const SamplerDesc& s) const {
    uint32_t f[3];
    std::memcpy(&f[0], &s.min_lod, 4);
    std::memcpy(&f[1], &s.max_lod, 4);
    std::memcpy(&f[2], &s.lod_bias, 4);
    uint64_t h = s.wrap_s | (s.wrap_t << 4) | (s.min_filter << 8) | (s.mag_filter << 12) |
                 ((uint64_t)s.max_aniso << 16) | ((uint64_t)s.aniso_any_level << 20);
    for (uint32_t v : f) h = (h ^ v) * 0x100000001B3ull;
    return (size_t)h;
  }
};

class VulkanBackend final : public Backend {
 public:
  bool init(SDL_Window* window, const Config& config) override;
  void shutdown() override;
  int scale_x() const override { return scale_x_; }
  int scale_y() const override { return scale_y_; }

  TexId create_texture(int width, int height, int levels) override;
  void upload_texture(TexId id, int level, int width, int height, const uint8_t* rgba) override;
  void destroy_texture(TexId id) override;

  void draw(const DrawCall& dc) override;
#ifdef __APPLE__
  void draw_call(const DrawCall& dc);  // (draw makes lines triangles first)
#endif

  void clear_efb(const Rect& r, bool color, bool alpha, bool depth, const uint8_t rgba[4], uint32_t z24) override;
  TexId copy_to_texture(const EfbCopy& c, int& out_w, int& out_h, TexId reuse) override;
  void copy_to_display(const EfbCopy& c, const void* xfb) override;
  bool peek_color(int x, int y, uint8_t rgba[4]) override;
  bool peek_depth(int x, int y, uint32_t& z24) override;
  bool read_efb_rgba(std::vector<uint8_t>& rgba, int& w, int& h) override;
  bool texture_size(TexId id, int& w, int& h) override;                                // vk_device.cpp
  bool read_texture_rgba(TexId id, const Rect& part, std::vector<uint8_t>& rgba) override;  // vk_device.cpp

  void present(bool black) override;
  bool read_last_frame_rgba(std::vector<uint8_t>& rgba, int& w, int& h) override;
  void on_window_resized() override;  // vk_device.cpp
  void set_vsync(bool on) override {
    if (on == cfg_.vsync) return;  // (main.cpp applies the setting again after the launcher: nothing to rebuild)
    cfg_.vsync = on;
    sc_dirty_ = true;
  }
  void set_display_aspect(float aspect) override { display_aspect_ = aspect; }
  float shown_aspect() const override;
  bool set_scale(int scale_x, int scale_y) override;
  // edge smoothing (vk_msaa.cpp): the samples set_scale gives the next EFB, and what the EFB has
  bool set_samples(int samples, bool sample_shading) override;
  int samples() const override { return samples_; }
  bool sample_shading() const override { return sample_shading_; }
  void prepare_samples(int samples, bool sample_shading) override;  // vk_msaa.cpp: the worker makes their pipelines
  // vk_pipelines.cpp: the sample mode's, the shadow pass's (sample mode 0 under a multisampled EFB) or the post
  // smoothing's
  bool pipelines_pending() override;
  bool wait_pipelines_ready(int ms) override;
  void drop_replay_target() override;       // vk_interp.cpp
  void add_resources(Resources& r) override;
  DeviceInfo device_info() const override;
  void request_thumbnail(int w, int h) override {
    thumb_req_w_ = w;
    thumb_req_h_ = h;
  }
  bool take_thumbnail(std::vector<uint8_t>& rgba, int& w, int& h) override;
  void set_indicator(uint32_t rgb) override { indicator_.store(rgb); }
  void set_presentation(const Presentation& p) override {
    cfg_.stretch = p.stretch;
    // (area: smooth until the window passes are there, vk_present.cpp)
    cfg_.linear_scaling = p.filter != ScaleFilter::Nearest;
    presentation_ = p;
  }
  int max_anisotropy() const override {
    return feats_.samplerAnisotropy ? std::max(1, (int)props_.limits.maxSamplerAnisotropy) : 1;
  }
  bool overlay_init() override;
  void overlay_shutdown() override;
  void overlay_new_frame() override;
  void set_overlay(ImDrawData* draw_data) override { overlay_ = draw_data; }
  bool render_overlay_rgba(ImDrawData* draw_data, std::vector<uint8_t>& rgba, int& w, int& h) override;
  void present_paused() override;

  // ---- vk_device.cpp
  bool create_instance();
  bool pick_device();
  bool create_device();
  bool create_frames();
  bool create_efb();
  void destroy_efb();
  bool set_replay_target(bool on) override;  // vk_interp.cpp
  void commit(bool black) override;          // vk_interp.cpp (frame pacing)
  bool present_ready() override;             // vk_interp.cpp
  void drop_pre_acquire();                   // vk_interp.cpp: before the swapchain is destroyed
  BufId create_static_buffer(size_t bytes) override;  // vk_interp.cpp
  void* map_static_buffer(BufId id) override;
  void finish_static_buffer(BufId id) override;
  void destroy_static_buffer(BufId id) override;
  void destroy_static_buffers();  // at shutdown
  void destroy_pre_acquire();                // vk_interp.cpp: at shutdown
  bool create_swapchain();
  void destroy_swapchain();
  Buffer make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, bool readback = false);
  void destroy_buffer(Buffer& b);
  Image make_image(uint32_t w, uint32_t h, uint32_t levels, VkFormat fmt, VkImageUsageFlags usage,
                   VkImageAspectFlags aspect, uint32_t samples = 1);
  void destroy_image(Image& i);
  void destroy_later(Image& i);
  void barrier(VkCommandBuffer c, Image& i, VkImageLayout to);
  Frame& fr() { return frames_[cur_]; }
  VkCommandBuffer cmd();
  VkCommandBuffer up_cmd();
  void begin_frame();
  void collect_gpu_time(Frame& f);
  void end_frame(bool wait, VkSemaphore wait_sem = VK_NULL_HANDLE, VkSemaphore signal_sem = VK_NULL_HANDLE);
  static VkDeviceSize ring_alloc(Buffer& b, VkDeviceSize size, VkDeviceSize align);
  bool readback(Image& img, int x, int y, int w, int h, std::vector<uint8_t>& out);
  bool snapshot_efb();
  Buffer make_peek_buffer(VkDeviceSize size);
  VkDeviceSize peek_offset(int x, int y) const;
  void present_to_window(Image* img);
  void record_thumbnail(Image& src);
  void collect_thumbnail(Frame& f);

  // ---- vk_postaa.cpp: post-process smoothing of every display copy (FXAA, SMAA; docs/RENDERER.md "Post-process
  // smoothing (FXAA, SMAA)"). copy_to_display asks post_aa_source for the image to copy into (null: the mode is off,
  // the copy goes into the display image as always), then post_aa_run draws the smoothed picture into it.
  // What a mode needs that is made once - FXAA: its pipeline; SMAA: its three pipelines and the images of its two
  // textures with their data in a staging buffer - is made by the pipeline worker as soon as the mode is set
  // (set_post_aa, request_post_aa); the display copies stay unsmoothed until it is there (a window), or wait for it
  // (headless and virtual-time runs, Config::deterministic: the same pictures in every run). The game thread uploads
  // SMAA's textures at its first use.
  void set_post_aa(PostAA mode) override {
    post_request_.store((uint8_t)mode, std::memory_order_relaxed);
    request_post_aa(mode);
  }
  Image* post_aa_source(uint32_t w, uint32_t h);
  void post_aa_run(Image& dst);
  bool post_aa_prepare(uint32_t w, uint32_t h);
  bool post_aa_ready(PostAA mode);  // game thread: the mode's pipelines and textures are there (false: not yet, failed)
  void request_post_aa(PostAA mode);  // any thread: the worker is to make what `mode` needs
  bool claim_post_aa(int which, bool worker);  // makes what post_state_[which] stands for if nobody did (any thread)
  void run_post_jobs();             // the worker: the modes asked for (request_post_aa)
  bool post_aa_pending() const;     // the mode set still waits for the worker
  bool make_post_layout();          // the descriptor set and pipeline layouts both modes use (post_mutex_)
  bool make_post_pipelines(int which);  // FXAA's pipeline / SMAA's three (any thread)
  bool make_smaa_textures();        // SMAA's textures' images and staging buffer (any thread)
  void upload_smaa_textures();      // ... their upload, recorded at the first display copy with SMAA (game thread)
  void post_pass(int pipe, Image& dst, Image* const src[3], bool clear);
  void destroy_post_aa();  // shutdown (after the worker stopped)
  std::atomic<uint8_t> post_request_{0};  // PostAA (set_post_aa: any thread), taken at the next display copy
  PostAA post_mode_ = PostAA::Off;        // of the display copy being made
  // per mode (0: FXAA, 1: SMAA): kPipeNone, kPipeMaking (claimed by the worker or the game thread), kPipeMade, or
  // kPostFailed (Backend::mark_post_aa_failed, reported once); asked of the worker (pipe_mutex_)
  static constexpr uint8_t kPostFailed = 3;
  std::atomic<uint8_t> post_state_[2] = {};
  std::atomic<bool> post_job_[2] = {};
  bool post_counted_[2] = {};  // game thread: the worker's pipelines of the mode were counted (render.h Timing)
  std::atomic<uint64_t> post_ns_[2] = {};  // the time the mode's things took to make (the log line)
  std::mutex post_mutex_;                  // make_post_layout
  bool smaa_uploaded_ = false;             // game thread: upload_smaa_textures recorded
  VkDescriptorSetLayout post_set_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout post_layout_ = VK_NULL_HANDLE;
  VkShaderModule post_vs_[4] = {}, post_fs_[4] = {};
  VkPipeline post_pipes_[4] = {};  // FXAA, SMAA edges, weights, blending
  Image post_src_, post_edges_, post_blend_, smaa_area_, smaa_search_;
  Buffer smaa_stage_;  // SMAA's textures' data until upload_smaa_textures

  // ---- vk_overlay.cpp (the UI overlay: Dear ImGui's Vulkan renderer)
  // Draws `draw_data` into `view` (an image of `format`, layout COLOR_ATTACHMENT_OPTIMAL, contents kept) of size
  // `extent`.
  void record_overlay(VkCommandBuffer c, VkImageView view, VkFormat format, VkExtent2D extent, ImDrawData* draw_data);

  // ---- vk_draw.cpp
  bool create_pipeline_objects();
  void destroy_pipeline_objects();
  VkShaderModule make_shader(const uint32_t* code, size_t bytes);
  // vkCreateGraphicsPipelines of the EFB clear pipeline of a write mask (colour 1 | alpha 2 | depth 4) for an EFB of
  // the sample mode `mode` (vk_pipelines.h; any thread)
  VkPipeline make_clear_pipeline(uint32_t mask, uint32_t mode, VkResult& result);

  // ---- vk_pipelines.cpp: the GX draw pipelines (docs/RENDERER.md "Pipelines"). One per pipeline key (vk_pipelines.h),
  // in a table of every possible key, followed by the slots of the EFB clear pipelines (one per write mask); a table
  // for each sample mode of edge smoothing (vk_pipelines.h kSampleModes), made when the mode is first used. A worker
  // thread started with the device makes the clear pipelines and the keys of the lists (the game's, pipeline_keys.inc,
  // and the learned list in the save folder) before the game needs them, for the sample mode in use and again after a
  // switch to another one (use_sample_mode); one the game needs first is made on the game thread as before (or waited
  // for if the worker is making that very one).
  // The draw's lookup: one atomic load (null: not made yet, or its creation failed).
  VkPipeline gx_pipeline(uint32_t key) {
    const VkPipeline p = pipe_table_[key].load(std::memory_order_acquire);
    return p ? p : pipeline_slow(key);
  }
  // The clear's (vk_draw.cpp clear_efb; mask 1..7): the same lookup in the clear slots.
  VkPipeline clear_pipeline(uint32_t mask) {
    const uint32_t slot = clear_pipeline_slot(mask);
    const VkPipeline p = pipe_table_[slot].load(std::memory_order_acquire);
    return p ? p : pipeline_slow(slot);
  }
  VkPipeline pipeline_slow(uint32_t slot);
  // the key's or the clear mask's pipeline for the sample mode `mode` (any thread)
  VkPipeline make_pipeline(uint32_t mode, uint32_t slot, VkResult& result);
  VkPipeline make_gx_pipeline(uint32_t key, uint32_t mode, VkResult& result);  // vkCreateGraphicsPipelines (any thread)
  void publish_pipeline(uint32_t mode, uint32_t slot, VkPipeline p);  // into the mode's table, wakes waiters
  // The draws use the pipelines of sample mode `mode` from now on (game thread; vk_msaa.cpp set_scale): its table is
  // made if needed and the worker makes the lists' keys for it unless it already has.
  void use_sample_mode(uint32_t mode);
  // The worker makes the lists' keys for sample mode `mode` unless it has (game thread: use_sample_mode, and
  // prepare_samples before the EFB is made with it); its table is made first if needed.
  void prebuild_sample_mode(uint32_t mode);
  void free_replay_target();  // vk_interp.cpp: the second EFB's images go (not during a replay)
  bool start_pipelines();         // create_pipeline_objects: the table, the lists, the worker
  void stop_pipeline_worker();    // joins it (pending learned keys are written first): shutdown, a lost device
  void destroy_pipelines();       // every pipeline made (after stop_pipeline_worker)
  void pipeline_worker();         // the worker thread
  // the worker: the pre-build list's keys for sample mode `mode`; `for_pass`: sample mode 0's for the shadow pass under
  // a multisampled EFB (its own log line; the EFB mode's pass keeps its numbers for report_pipelines)
  void prebuild_pass(uint32_t mode, bool for_pass = false);
  void report_pipelines();       // the log line once the worker has finished (game thread)
  void learn_pipeline(uint32_t key, double ms);  // a key no list had, made on the game thread
  // At the end of the process (atexit; the renderer may still run): the worker stops and writes what it has to
  // write, waiting at most `ms` milliseconds for it.
  void finish_pipeline_worker(int ms);
  VkSampler sampler(const SamplerDesc& s);
  void begin_rendering();
  void end_rendering();
  // Command buffer state is unknown (new command buffer, other pipeline bound).
  void invalidate_state() {
    bound_pipeline_ = VK_NULL_HANDLE;
    dyn_valid_ = false;
    desc_valid_ = false;
    bufs_bound_ = false;
  }
  void run_copy(Image& dst, const EfbCopy& c);

  // ---- vk_msaa.cpp: edge smoothing (docs/RENDERER.md "Edge smoothing"). With more than one sample the draws and
  // clears go to the multisampled images efb_ms_color_ / efb_ms_depth_, and efb_color_ / efb_depth_ (what copies,
  // peeks and readbacks read) receive their resolve: resolve_efb before every read of a part not resolved since the
  // last change.
  bool create_efb_ms();   // the multisampled images of an EFB of samples_ (create_efb)
  bool create_efb_or_off();  // create_efb, else (multisampled images refused) create_efb without edge smoothing
  // r in EFB pixels: colour = the samples' average; depth = sample 0, only when the reader asks for it (a copy of a Z
  // format, peeks): the copies of colour, nearly all of them, leave the depth samples unresolved
  void resolve_efb(const EfbRect& r, bool depth);
  void resolve_efb_all() { resolve_efb({0, 0, (int)efb_color_.w, (int)efb_color_.h}, true); }
  Image& draw_color() { return efb_ms_color_.img ? efb_ms_color_ : efb_color_; }  // what draws and clears write
  Image& draw_depth() { return efb_ms_depth_.img ? efb_ms_depth_ : efb_depth_; }
  int supported_samples(int samples) const;  // the most the device offers up to `samples` (1, 2, 4, 8)

  // ---- state
  Config cfg_;
  bool headless_ = true;
  int scale_x_ = 1, scale_y_ = 1;  // EFB pixels per native pixel (backend.h efb_scale_x)
  float display_aspect_ = 4.0f / 3.0f;  // shape of the presented picture in the window (set_display_aspect)
  static constexpr uint32_t kEfbW = 640, kEfbH = 528;
  SDL_Window* win_ = nullptr;
  VkInstance inst_ = VK_NULL_HANDLE;
  VkDebugUtilsMessengerEXT dbg_ = VK_NULL_HANDLE;
  VkSurfaceKHR surf_ = VK_NULL_HANDLE;
  VkPhysicalDevice phys_ = VK_NULL_HANDLE;
  VkPhysicalDeviceProperties props_{};
  VkPhysicalDeviceFeatures feats_{};
  VkDevice dev_ = VK_NULL_HANDLE;
  uint32_t qfam_ = 0;
  VkQueue queue_ = VK_NULL_HANDLE;
  bool timestamps_ = false;  // the queue supports timestamps
  double ts_period_ns_ = 1.0;
  VmaAllocator vma_ = nullptr;
  VkCommandPool pool_ = VK_NULL_HANDLE;

  static constexpr int kFrames = 2;
  std::array<Frame, kFrames> frames_;
  int cur_ = 0;
  bool rendering_ = false;

  VkSwapchainKHR sc_ = VK_NULL_HANDLE;
  std::vector<VkImage> sc_images_;
  std::vector<VkSemaphore> sc_done_;
  VkExtent2D sc_extent_{};
  VkFormat sc_format_ = VK_FORMAT_UNDEFINED;
  std::vector<VkImageView> sc_views_;  // one per swapchain image (the UI overlay renders into them)
  bool sc_dirty_ = false;
  // ---- the window's picture (0.4.0, vk_present.cpp; docs/RENDERER.md "The window's picture"): the presentation
  // options (set_presentation) and the work the pipeline worker does for them (run_present_jobs: the window passes'
  // pipelines; present_job_ asks for it, the worker clears it)
  Presentation presentation_;
  std::atomic<bool> present_job_{false};
  void run_present_jobs();  // the worker (vk_present.cpp)
  // An image the window's picture is composed into: the swapchain image of a present (layout TRANSFER_DST_OPTIMAL,
  // cleared to black), or read_window_rgba's image; `layout` follows what record_window_picture does to it.
  struct WindowTarget {
    VkImage img = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    VkImageLayout layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  };
  // The display image `img` (null: black only) at its aspect in the target, with black bars: the blit of before 0.4.0
  // while every presentation option the blit cannot do is at its default (or their pipelines are not made yet and
  // `wait` is false), else the window passes (present.frag). `square`: the problem report's indicator square too.
  void record_window_picture(VkCommandBuffer c, WindowTarget& t, Image* img, bool square, bool wait);
  bool read_window_rgba(int ww, int wh, std::vector<uint8_t>& rgba, int& w, int& h) override;
  // The window passes' pipeline for targets of `format` (null: not made yet - asked of the pipeline worker -, or it
  // failed). `wait`: until the worker has made it (made here when there is no worker).
  VkPipeline window_pipeline(VkFormat format, bool wait);
  bool make_window_pipeline(int slot);  // any thread (win_mutex_)
  void destroy_window_passes();         // shutdown, after the worker stopped
  // per target colour format (0: RGBA8 - the sharpening's intermediate image and read_window_rgba's -, 1: BGRA8, 2: the
  // swapchain's when it is another one, win_other_format_): kWinNone, kWinWanted (asked of the worker), kPipeMaking,
  // kPipeMade (win_pipes_ holds it) or kWinFailed
  static constexpr int kWinSlots = 3;
  static constexpr uint8_t kWinNone = 0, kWinWanted = 4, kWinFailed = 5;
  std::atomic<uint8_t> win_state_[kWinSlots] = {};
  std::atomic<VkPipeline> win_pipes_[kWinSlots] = {};
  std::atomic<int> win_other_format_{0};
  std::atomic<uint64_t> win_ns_{0};  // the time the pipelines took (the log line)
  std::mutex win_mutex_;            // make_window_pipeline
  VkDescriptorSetLayout win_set_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout win_layout_ = VK_NULL_HANDLE;
  VkShaderModule win_vs_ = VK_NULL_HANDLE, win_fs_ = VK_NULL_HANDLE;
  Image win_mid_;   // sharpening: the scaled picture (the picture's rectangle in size), read by the sharpening pass
  Image win_read_;  // read_window_rgba's picture
  // Development (FZGX_VK_WINDOW_DUMP=<file.png>, as OpenGL's FZGX_GL_WINDOW_DUMP): what each present puts into the
  // window (the swapchain image, the UI overlay included) written to the file (the last one stays); a name with "%d":
  // only the presents with the UI overlay, numbered. Only with the variable the swapchain is made with
  // TRANSFER_SRC usage and the present waits for the GPU (window_dump_path(): its value, else null).
  static const char* window_dump_path();
  bool record_window_dump(VkCommandBuffer c, VkImage img, VkImageLayout layout, bool ui);  // the copy (present)
  void write_window_dump();  // after the frame's fence: the PNG
  Buffer win_dump_buf_;
  std::string win_dump_file_;  // the file of the copy recorded
  int win_dump_count_ = 0;     // "%d": the UI presents written
  // UI overlay (vk_overlay.cpp): imgui_impl_vulkan is set up for colour attachments of ui_format_ (the swapchain's)
  bool ui_ready_ = false;
  VkFormat ui_format_ = VK_FORMAT_UNDEFINED;
  ImDrawData* overlay_ = nullptr;  // drawn by the next present_to_window

  Image efb_color_, efb_depth_, white_;
  // frame interpolation (vk_interp.cpp): the second EFB while the game's is put aside, the game's display image
  Image efb_alt_color_, efb_alt_depth_;
  // edge smoothing (vk_msaa.cpp): the samples of the EFB (1: off) and whether every sample is shaded; what set_samples
  // asked for (the next set_scale makes the EFB with it); the multisampled images (of the game's EFB and of the second
  // one) and the part of the EFB resolved since its last change
  int samples_ = 1, samples_req_ = 1;
  bool sample_shading_ = false, shading_req_ = false;
  int asked_samples_ = 0;  // the last request given to set_samples (0: none yet), for its log line
  bool asked_shading_ = false;
  Image efb_ms_color_, efb_ms_depth_, efb_alt_ms_color_, efb_alt_ms_depth_;
  ResolvedArea resolved_, resolved_depth_;  // colour, depth
  bool replay_ = false;
  const void* replay_saved_display_ = nullptr;
  // frame pacing (vk_interp.cpp present_ready): a swapchain image acquired without waiting, used by the next
  // present_to_window; its semaphore comes from a small ring of its own (each is waited for by exactly one submission,
  // which has finished when the ring comes round again: every acquire is followed by a present, i.e. an end_frame)
  static constexpr int kPreAcquire = 4;
  VkSemaphore pre_sems_[kPreAcquire] = {};
  int pre_next_ = 0;
  int pre_idx_ = -1;  // the acquired image, -1: none
  VkSemaphore pre_sem_ = VK_NULL_HANDLE;
  std::vector<VkSemaphore> pre_graveyard_;  // given up with a swapchain (destroyed at shutdown)
  // static buffers (vk_interp.cpp, backend.h create_static_buffer): BufId - 1. Written by the CPU in `stage` (host
  // memory), then copied by the GPU into `gpu` (device memory) at finish_static_buffer; draws read `gpu` once it exists.
  struct Static {
    Buffer stage, gpu;
    VkBuffer draw = VK_NULL_HANDLE;  // the buffer draws bind
  };
  std::vector<Static> statics_;
  std::vector<BufId> free_statics_;
  VkBuffer bound_vbuf_ = VK_NULL_HANDLE;  // the buffer bound as vertex and index buffer (the ring or a static one)
  Buffer readback_;
  // EFB peeks read a host copy of the EFB (snapshot_efb) made after the last change (efb_gen_: draws, clears)
  Buffer peek_buf_;
  uint64_t efb_gen_ = 1, peek_gen_ = 0;
  // diagnostics thumbnails (request_thumbnail / take_thumbnail)
  int thumb_req_w_ = 0, thumb_req_h_ = 0;  // requested size, 0: no request
  Image thumb_img_;                        // the scaled copy (TRANSFER_DST + TRANSFER_SRC)
  // diagnostics indicator (set_indicator): a 1x1 image cleared to the colour and blitted onto the swapchain image
  std::atomic<uint32_t> indicator_{0};
  Image mark_;
  std::vector<uint8_t> thumb_ready_;       // the last thumbnail the GPU finished
  int thumb_ready_w_ = 0, thumb_ready_h_ = 0;
  bool thumb_has_ = false;
  // device lost / presentation errors already reported (stderr; the session log shows them)
  bool reported_device_lost_ = false, reported_acquire_ = false, reported_present_ = false;

  std::vector<Image> textures_;  // TexId - 1
  std::vector<TexId> free_ids_;
  std::unordered_map<const void*, Image> displays_;
  std::vector<const void*> display_order_;
  const void* last_display_ = nullptr;
  bool have_display_ = false;
  const void* shown_ = nullptr;
  bool shown_black_ = true;
  bool presented_ = false;

  // pipeline objects
  VkDescriptorSetLayout gx_set_layout_ = VK_NULL_HANDLE, copy_set_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout gx_layout_ = VK_NULL_HANDLE, copy_layout_ = VK_NULL_HANDLE, clear_layout_ = VK_NULL_HANDLE;
  VkShaderModule vs_ = VK_NULL_HANDLE, fs_ = VK_NULL_HANDLE, fs_ztex_ = VK_NULL_HANDLE;
  // gx.frag -DDUAL_SRC (and with -DZTEX): the draws with constant destination alpha (0.8.1; null without the
  // dualSrcBlend feature)
  VkShaderModule fs_dual_ = VK_NULL_HANDLE, fs_ztex_dual_ = VK_NULL_HANDLE;
#if defined(__linux__) || defined(__APPLE__)
  // gx.frag -DPER_SAMPLE: the four above with their inputs interpolated at each sample, for supersampling (vk_msaa.cpp;
  // null without the sampleRateShading feature, the dual ones also without dualSrcBlend)
  VkShaderModule fs_per_sample_ = VK_NULL_HANDLE, fs_ztex_per_sample_ = VK_NULL_HANDLE;
  VkShaderModule fs_dual_per_sample_ = VK_NULL_HANDLE, fs_ztex_dual_per_sample_ = VK_NULL_HANDLE;
#endif
#ifdef __APPLE__
  VkShaderModule lines_vs_ = VK_NULL_HANDLE;  // gx.vert -DWIDE_LINES
  WideLines wide_lines_;
  MetalPush metal_push_;
#endif
  VkShaderModule copy_vs_ = VK_NULL_HANDLE, copy_fs_ = VK_NULL_HANDLE, clear_fs_ = VK_NULL_HANDLE;
  VkPipeline copy_pipeline_ = VK_NULL_HANDLE;
  // GX draw and EFB clear pipelines (vk_pipelines.cpp), kPipelineSlots slots: the keys, then the clear masks.
  // pipe_state_: kPipeNone, kPipeMaking (claimed by the game thread or the worker: whoever claims a slot makes it, so
  // a pipeline is made once), kPipeMade (pipe_table_ holds it, null if its creation failed). Both tables live as long
  // as the device; the game thread reads them without a lock. One pair of tables per sample mode (pipe_tables_ /
  // pipe_states_, made by the game thread in use_sample_mode before the worker is told about them); pipe_table_ /
  // pipe_state_ point at the pair of the mode in use (pipe_mode_).
  static constexpr uint8_t kPipeNone = 0, kPipeMaking = 1, kPipeMade = 2;
  std::unique_ptr<std::atomic<VkPipeline>[]> pipe_tables_[kSampleModes];
  std::unique_ptr<std::atomic<uint8_t>[]> pipe_states_[kSampleModes];
  std::atomic<VkPipeline>* pipe_table_ = nullptr;
  std::atomic<uint8_t>* pipe_state_ = nullptr;
  uint32_t pipe_mode_ = 0;
  // the sample mode the worker is to pre-build next (pipe_mutex_; kNoMode: none), whether it has finished a mode's
  // keys (worker), and the mode of its last pass (the log line, game thread after pipe_done_)
  static constexpr uint32_t kNoMode = ~0u;
  std::atomic<uint32_t> pipe_build_mode_{kNoMode};
  std::atomic<bool> pipe_mode_built_[kSampleModes] = {};
  uint32_t pipe_wanted_mode_ = 0;  // game thread: the sample mode the EFB has or is to get next (pipelines_pending)
  uint32_t pipe_running_mode_ = kNoMode;  // the mode of the worker's pass under way (pipe_mutex_; kNoMode: none)
  uint32_t pipe_pass_mode_ = 0;
  int pipe_passes_ = 0;  // the worker's passes so far (the first one's log line has the old wording)
  std::vector<uint8_t> pipe_listed_;     // per key: in a list (pipeline_keys.inc or the learned list)
  std::vector<uint32_t> pipe_prebuild_;  // the worker's slots: the clears, the game's list, the learned keys not in it
  size_t pipe_clear_end_ = 0;            // ... the first ones are the clears
  size_t pipe_from_list_ = 0;            // ... up to here the game's list
  std::atomic<uint64_t> pipe_count_{0};  // pipelines made (Resources::pipelines)
  std::string pipe_learn_path_;          // <save>/vulkan_pipelines.txt ("" = none: no save folder)
  bool pipe_learn_fresh_ = false;        // the learned file is written anew at the first key (missing, other layout)
  bool pipe_learn_newline_ = true;       // ... else it ends with a complete line
  std::string pipe_keys_out_;            // development: FZGX_PIPELINE_KEYS_OUT (every key made)
  // the worker (and writer of the learned list): pipe_mutex_ / pipe_cv_ guard the queue and the flags below and wake
  // the game thread waiting for a key the worker makes
  std::thread pipe_thread_;
  std::mutex pipe_mutex_;
  std::condition_variable pipe_cv_;
  std::atomic<bool> pipe_stop_{false};    // stop making pipelines, write what is queued, end
  std::atomic<bool> pipe_done_{false};    // the worker went through its keys (or stopped)
  bool pipe_finished_ = false;            // the worker thread ended (pipe_mutex_)
  bool pipe_worker_running_ = false;      // game thread: a worker was started and not stopped
  bool pipe_reported_ = false;            // game thread: the log line was printed
  struct PipeWrite {
    uint32_t key;
    uint64_t frames;  // display copies so far (FZGX_PIPELINE_KEYS_OUT)
    bool learned;     // true: the learned list, false: FZGX_PIPELINE_KEYS_OUT
  };
  std::vector<PipeWrite> pipe_writes_;    // queued for the worker (pipe_mutex_)
  void write_pipeline_keys(const std::vector<PipeWrite>& w);  // the files (the worker, or at once without one)
  // the worker's results (read by the game thread after pipe_done_)
  std::atomic<uint64_t> pipe_built_clear_{0}, pipe_built_list_{0}, pipe_built_learned_{0}, pipe_prebuild_ns_{0},
      pipe_skipped_{0};
  std::unordered_map<SamplerDesc, VkSampler, SamplerHash> samplers_;
  VkSampler linear_clamp_ = VK_NULL_HANDLE, nearest_clamp_ = VK_NULL_HANDLE;
  // ---- texture options and the shadow pass (0.4.0, vk_draw.cpp / vk_shadowpass.cpp; docs/RENDERER.md "Texture
  // options", "Shadow pass"): the pipelines of sample mode 0 also while the EFB is multisampled (the shadow pass draws
  // single-sampled): want_mode0_pipelines (game thread) asks the worker for them after the EFB's own mode;
  // ask_mode0_for_shadows asks as soon as the shadow quality is above Normal with edge smoothing on (once a frame, the
  // in-game menu's wait, begin_pass, the start), never the game thread making them (0.2.1)
  std::atomic<bool> pipe_mode0_wanted_{false};
  std::atomic<bool> pipe_mode0_running_{false};  // the worker's pass for them is under way
  void want_mode0_pipelines();  // vk_pipelines.cpp
  bool mode0_wanted_for_shadows() const;  // the shadow pass needs them and the worker has not made them yet
  void ask_mode0_for_shadows();  // ... then the worker is asked (unless it is, or it is making them)
  bool pipelines_pending_now();  // pipelines_pending without asking (also under pipe_mutex_)
  // texture options (vk_draw.cpp): the samplers made so far go to the frame's dead list (backend.h drop_samplers)
  void drop_samplers() override;
  // the shadow pass (vk_shadowpass.cpp; backend.h begin_pass / end_pass): while it is on, its target's images take the
  // place of the EFB's (efb_color_ / efb_depth_, the multisampled ones put aside: draws, clears and copies use them as
  // they would the EFB) and the draws use sample mode 0's pipelines; tsx() / tsy() are the pixels per native pixel of
  // what the draws, clears and copies go to (the EFB's scale, or the pass's)
  bool begin_pass(int mult, const Rect& native) override;
  void end_pass() override;
  struct PassTarget {
    Image color, depth;  // (while a pass is on: the EFB's images, swapped with these)
    Image scratch;       // a mipmap copy's level 0, rendered here and copied into its texture with the other levels
  };
  PassTarget pass_targets_[2];  // [0] the game's passes, [1] the frame interpolation's replays (replay_)
  Image pass_ms_[2];            // the EFB's multisampled images while a pass is on
  struct PassClear {
    Rect r;
    bool color, alpha, depth;
    uint8_t rgba[4];
    uint32_t z;
  };
  std::vector<PassClear> pass_clears_;  // a pass's clears: done on the EFB too when it ends (as the console's EFB)
  bool pass_on_ = false;
  int pass_which_ = 0;               // pass_targets_ index of the pass that is on
  int pass_sx_ = 1, pass_sy_ = 1;    // the pass's pixels per native pixel
  uint32_t pass_saved_mode_ = 0;     // the EFB's sample mode (pipelines) while the pass draws with mode 0's
  // A pass under a multisampled EFB before the worker has made sample mode 0's pipelines (vk_shadowpass.cpp
  // pass_pipelines_ready): a headless or virtual-time run waits for them; a player's window declines the pass (the
  // shadow drawn at normal quality into the EFB) and take_pass_redraw asks for the shadows again once they are made.
  bool pass_declined_ = false;       // a pass was declined since the last take_pass_redraw
  bool pass_no_wait_ = false;        // development: FZGX_SHADOW_PASS_WAIT=0 (decline as a player's window, tests)
  bool pass_pipelines_ready();
  bool take_pass_redraw() override;
  int tsx() const { return pass_on_ ? pass_sx_ : scale_x_; }
  int tsy() const { return pass_on_ ? pass_sy_ : scale_y_; }
  void pass_use_mode(uint32_t mode);  // the draws' pipeline table (no pre-building: see begin_pass)
  void pass_mipmaps(Image& dst, Image& level0);  // level0 into dst's level 0, the other levels box-filtered from it
  void destroy_pass_targets();       // shutdown (the device idle)

  // per-frame draw state caches
  VkPipeline bound_pipeline_ = VK_NULL_HANDLE;
  bool bufs_bound_ = false;  // the frame's vertex ring is bound as vertex and index buffer
  // lookup caches (objects live as long as the device)
  uint32_t last_pipeline_key_ = ~0u;
  VkPipeline last_pipeline_ = VK_NULL_HANDLE;
  SamplerDesc last_sampler_desc_[8];
  VkSampler last_sampler_[8] = {};
  bool dyn_valid_ = false, desc_valid_ = false;
  uint64_t vu_version_ = 0, pu_version_ = 0;
  VkDeviceSize vu_off_ = ~0ull, pu_off_ = ~0ull;
  VkDeviceSize pushed_vu_ = ~0ull, pushed_pu_ = ~0ull;
  VkImageView pushed_views_[8] = {};
  VkSampler pushed_samplers_[8] = {};
  struct Dyn {
    VkViewport vp{};
    VkRect2D sc{};
    VkCullModeFlags cull = 0;
    bool zt = false, zw = false;
    VkCompareOp zop = VK_COMPARE_OP_ALWAYS;
    float line = 1.0f;
    float dst_alpha = -1.0f;
  } dyn_;
};

}  // namespace fzgx::render::vk
