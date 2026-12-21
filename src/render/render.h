// Host-side interface of the renderer (the part the platform layer and tools talk to; the game
// itself only uses the GX API in include/dolphin/gx.h).
//
// Threading: every function here and every GX function must be called from the same thread (the
// thread that currently runs game code, see docs/ARCHITECTURE.md "Baton").
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct SDL_Window;
struct ImDrawData;  // Dear ImGui (the UI overlay below)

namespace fzgx::render {

#ifdef __APPLE__
// The Vulkan library that comes with the game (src/render/vulkan/vk_moltenvk.cpp), found by the program's run path. The
// program names it to SDL (SDL_HINT_VULKAN_LIBRARY) before it makes a window.
constexpr char kMoltenVkLibrary[] = "@rpath/libMoltenVK.dylib";
#endif

enum class BackendKind { Vulkan, OpenGL };  // OpenGL: the 4.1 core backend (src/render/gl, docs/RENDERER.md)

// Post-process smoothing of every display copy (docs/RENDERER.md "Anti-aliasing"): none, NVIDIA's FXAA 3.11 (Falcor
// 4.4, third_party/fxaa) or SMAA 1x (Jimenez et al., third_party/smaa).
enum class PostAA : uint8_t { Off, FXAA, SMAA };

struct Config {
  BackendKind backend = BackendKind::Vulkan;
  // Internal resolution of the EFB (the GameCube's 640x528 embedded frame buffer) in multiples of
  // the native size; 0 = pick from the window height (at least 1).
  int internal_scale = 1;
  bool vsync = true;
  // Edge smoothing (docs/RENDERER.md "Anti-aliasing"): samples per EFB pixel, 1 (off), 2, 4 or 8 (multisampling; the
  // backend uses the most its GPU offers up to it), and with sample_shading every sample is shaded (supersampling: also
  // the edges inside see-through textures).
  int msaa_samples = 1;
  bool sample_shading = false;
  PostAA post_aa = PostAA::Off;  // post-process smoothing of every display copy
  bool headless = false;      // no window / swapchain: frames are only kept for read_last_frame_rgba
  // The run's time is virtual (--virtual-time: tests, scripted runs): where a window's renderer would go on without
  // something that is still being made (Vulkan: the post-process smoothing's pipelines from the worker thread), it
  // waits for it as headless runs do, so that the pictures are the same in every run.
  bool deterministic = false;
  bool validation = false;    // Vulkan validation layer (if installed); also FZGX_VK_VALIDATE=1
  bool stretch = false;       // false: keep the picture's aspect (set_display_aspect) letterboxed in the window
  bool linear_scaling = true; // filter used when scaling the picture into the window
  // The widest picture the game may draw (the ultrawide option's aspect, docs/WIDESCREEN.md; set_wide_aspect): above
  // 16:9 the EFB gets more horizontal pixels per native pixel (backend.h efb_scale_x); 0 (or up to 16:9): square
  // EFB pixels as always.
  float wide_aspect = 0.0f;
  // The run's save folder ("" = none): the Vulkan backend keeps the list of pipelines it had to make during play there
  // (vulkan_pipelines.txt) and makes them before they are needed at the next start (docs/RENDERER.md "Pipelines").
  std::string save_dir;
};

// Starts the renderer. `window` must have been created with SDL_WINDOW_VULKAN (SDL_WINDOW_OPENGL for
// BackendKind::OpenGL; ignored and may be null when config.headless). Returns false (with a message on stderr) if no
// usable GPU exists.
bool init(SDL_Window* window, const Config& config);
// The graphics API of the running renderer: "Vulkan", "OpenGL" ("" before init()).
const char* backend_name();
void shutdown();
bool is_initialized();

// Called by the VI layer at a retrace when the game handed a frame to the VI (GXCopyDisp +
// VIFlush): shows the most recent display copy letterboxed in the window, or a black picture when
// `black` (VISetBlack). Headless: keeps the picture for read_last_frame_rgba.
void present(bool black = false);
// True if GXCopyDisp produced a picture that present() has not shown yet.
bool frame_pending();
// The picture shown by the last present() (or, if none yet, the last display copy) as RGBA8 (opaque),
// top-down rows; at the internal resolution. Returns false if there is no frame.
bool read_last_frame_rgba(std::vector<uint8_t>& rgba, int& width, int& height);
// Reads the EFB color buffer (RGBA8, internal resolution, alpha as stored).
bool read_efb_rgba(std::vector<uint8_t>& rgba, int& width, int& height);

// Aspect (width / height) of the pictures the game draws from now on (the VI layer's VISetDisplayAspect calls it): each
// display copy (GXCopyDisp) keeps the aspect set when it was made, and present() shows it at that aspect in the
// window (fitted with black bars unless Config::stretch); 4/3 by default. The game's 16:9 mode sets 16/9: its
// anamorphic picture is stretched horizontally as on a 16:9 TV; the ultrawide option sets wider aspects for its
// widened race pictures (docs/RENDERER.md "Display aspect", docs/WIDESCREEN.md). Values that are not > 0 are ignored.
// Any thread; may be called before init().
void set_display_aspect(float aspect);
float display_aspect();
// The aspect of the picture read_last_frame_rgba returns (the shown display copy's): frame dumps, problem reports.
float last_frame_aspect();

// Window size changed (SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED); also detected automatically.
void on_window_resized();
// Changes the internal resolution (same meaning as Config::internal_scale). The EFB is made again (its contents are
// lost): at once when nothing was drawn since the last display copy (between frames), else right after the next
// display copy (GXCopyDisp), so a change in the middle of a frame does not spoil that frame.
void set_internal_scale(int scale);
// Changes Config::wide_aspect (the ultrawide option's aspect; 0 = none), which decides the EFB's horizontal scale; the
// EFB is made again like set_internal_scale when that scale changes.
void set_wide_aspect(float aspect);
void set_vsync(bool on);
int internal_scale_x100();    // EFB pixels per native pixel, times 100 (horizontal)
int internal_scale_y_x100();  // ... vertical (Config::internal_scale; differs from the horizontal one only above 16:9)
// ---- The picture in the window (0.4.0; docs/RENDERER.md "The window's picture", docs/SETTINGS.md "Graphics") --------
// How the picture is scaled into the window: smooth (bilinear, the default), smooth and even (area: each window pixel
// the average of the picture pixels it covers), sharp (nearest pixel).
enum class ScaleFilter : uint8_t { Bilinear, Area, Nearest };
// Presentation options, live from the next present (also the paused picture of the in-game menu): stretch (fill the
// window instead of keeping the picture's aspect: Config::stretch), the scaling filter (Config::linear_scaling:
// Bilinear or Nearest), sharpening 0 (off) .. 100 % and brightness -50 .. 50 (0: as the game) of the picture in the
// window, the same at every internal resolution. They change only the window: frame dumps, readbacks and thumbnails
// never; read_window_rgba shows them. Defaults (Bilinear, 0, 0) present exactly as before. Any thread (stored
// atomically; the backend takes them at its next present).
struct Presentation {
  bool stretch = false;
  ScaleFilter filter = ScaleFilter::Bilinear;
  int sharpen_pct = 0;  // 0..100
  int brightness = 0;   // -50..50
  bool operator==(const Presentation&) const = default;
};
void set_presentation(const Presentation& p);
Presentation presentation();
// Development (input scripts' "!window-dump=NAME", the window tests): the picture as the window of ww x wh pixels
// shows it now (the last present's display copy fitted, scaled, sharpened and brightened as presented, black bars
// included; no UI overlay, no indicator square), RGBA8 top-down, opaque. Works headless too (the same composition into
// an image of that size). False when the backend cannot (yet).
bool read_window_rgba(int ww, int wh, std::vector<uint8_t>& rgba, int& width, int& height);

// ---- Texture options (0.4.0; docs/RENDERER.md "Texture options") ---------------------------------------------------
// The 3D world's textures (perspective draws of decoded game textures; never EFB copies, menus, text, the HUD or
// movies): the filter (Game = as the game asks: its own filters, trilinear where it has detail levels; Bilinear = the
// detail levels not blended; Nearest = pixelated up close), the detail level's sharpness in quarter levels (-8 softer
// .. 8 sharper, 0 = the game's LOD bias), and anisotropic filtering (0 = as the game asks, 4x on its track surfaces;
// else the count forced: 1 (off), 2, 4, 8, 16, at most max_anisotropy()). Live from the next draw. Any thread: the GX
// front end reads them once per draw and compares texture_options_generation(), which changes with every change.
enum class TexFilter : uint8_t { Game, Bilinear, Nearest };
struct TextureOptions {
  TexFilter filter = TexFilter::Game;
  int sharpness_q = 0;  // -8..8
  int aniso = 0;        // 0, 1, 2, 4, 8, 16
  bool operator==(const TextureOptions&) const = default;
};
void set_texture_options(const TextureOptions& o);
TextureOptions texture_options();
uint32_t texture_options_generation();
// The most anisotropic filtering the GPU offers (1: none, e.g. the plain OpenGL 4.1 fallback); 1 before init().
int max_anisotropy();
// The count forced that really runs: 0 while the setting is "as the game asks" (or the GPU has none), else the forced
// count limited to max_anisotropy() (the frame-rate counter shows it).
int anisotropy_in_use();

// ---- Shadow quality (0.4.0; docs/RENDERER.md "Shadow pass") ---------------------------------------------------------
// The machines' shadow textures (and story chapter 2's boulder shadows) drawn at `mult` (1 = normal: as the internal
// resolution, 2 = high, 4 = very high) times their size in a separate pass (gx.h GXPortPassBegin / GXPortPassEnd). The
// game draws a machine's shadow once per race: the application asks it to draw them again after a change
// (car_port_shadows_redraw). Any thread; from the next shadow pass.
void set_shadow_quality(int mult);
int shadow_quality();
// True once when shadows were drawn at normal quality for a while although a higher one is set, and the pass can run
// now: Vulkan with edge smoothing on in a player's window, right after the shadow quality was raised without the
// in-game menu's wait (its single-sample pipelines are made by the worker thread, never by the game thread). The
// application then asks the game to draw them again (car_port_shadows_redraw). Game thread, once a frame.
bool take_shadow_redraw();

// ---- Console colours (0.4.0; docs/RENDERER.md "Console colours") ----------------------------------------------------
// 0: off (the default: 8 bits a channel), 1: the console's 6-bit colours with its ordered dithering, applied when the
// game's EFB has the RGBA6 pixel format and the picture is copied (display and texture copies; an approximation of the
// console, which writes 6 bits at every pixel). From the next copy. Any thread.
void set_console_colour(int mode);
int console_colour();
// The vertical copy filter of display copies (GXSetCopyFilter): the game's interlaced TV mode asks for the console's
// deflicker filter, which mixes every line with the lines above and below it (1/4, 1/2, 1/4). true (the renderer's
// default) = applied as the game asks; false = the lines above and below get no weight (each line stays sharp; a
// filter whose weights do not add up to 1 keeps its brightness change). The program sets false unless --deflicker
// (docs/RENDERER.md "Display copies: the deflicker filter"). Live: the next display copy. Any thread.
void set_copy_filter(bool as_game);
bool copy_filter();
// Anti-aliasing, live (docs/RENDERER.md "Anti-aliasing"; the player's Edge smoothing and Post-process smoothing
// settings): set_edge_smoothing = Config::msaa_samples / sample_shading (the EFB is made again like set_internal_scale
// when they change: at once between frames, else right after the next display copy); set_post_smoothing =
// Config::post_aa from the next display copy on. Frame dumps and readbacks show both (they are part of the picture).
void set_edge_smoothing(int samples, bool sample_shading);
void set_post_smoothing(PostAA mode);
int edge_samples();  // samples per EFB pixel in use (1: off; less than asked when the GPU offers fewer)
bool edge_sample_shading();  // every sample shaded (supersampling; false when off, or when the GPU cannot shade so)
PostAA post_smoothing();     // the post-process smoothing set (Config::post_aa, set_post_smoothing)
// The post-process smoothing the display copies get: post_smoothing(), or Off when the GPU cannot run that mode (its
// pipelines or textures could not be made: Backend::post_aa_failed). The frame-rate counter shows this one.
PostAA post_smoothing_in_use();
// Work a change of the anti-aliasing started and not finished yet: on Vulkan a worker thread makes the pipelines of
// the new edge smoothing's sample mode and of the post-process smoothing (and SMAA's textures) as soon as they are
// set, and (0.4.0) the shadow pass's single-sample ones when the shadow quality is above Normal with edge smoothing on;
// on OpenGL the post-process smoothing's programs are still to be made. The in-game menu waits for it before the
// game goes on, so that the game thread does not make them right when the race resumes (a freeze of tens to hundreds
// of milliseconds when the driver's shader cache does not have them yet). wait_pipelines_ready: until nothing is
// pending, at most `ms` milliseconds; true when nothing is pending (OpenGL: makes the programs now, on this thread).
bool pipelines_pending();
bool wait_pipelines_ready(int ms);

// ---- UI overlay: the launcher and the in-game menu (Dear ImGui; docs/SETTINGS.md) ------------------------------------
// The application owns the ImGui context and its platform side (imgui_impl_sdl3) and builds the UI frames; the
// renderer draws them with its backend's ImGui renderer (Vulkan: imgui_impl_vulkan; an OpenGL backend:
// imgui_impl_opengl3) into the window over the game picture at present(), so frame dumps, readbacks and thumbnails
// never show the UI. Use: overlay_init() once after init() with the ImGui context current (false: this backend has no
// UI renderer); per UI frame overlay_new_frame() before ImGui::NewFrame(), and after ImGui::Render()
// set_overlay(ImGui::GetDrawData()): the next present() draws it once (a present without a new set_overlay shows no
// UI). overlay_shutdown() before ImGui's context is destroyed (shutdown() does it too).
bool overlay_init();
void overlay_shutdown();
void overlay_new_frame();
void set_overlay(ImDrawData* draw_data);
// Development (fzgx --ui-dump, headless too): draws `draw_data` alone over a black picture of its display size (times
// its framebuffer scale) and reads it back as RGBA8, top-down, opaque. The textures of the draw data are updated as at
// a present.
bool render_overlay_rgba(ImDrawData* draw_data, std::vector<uint8_t>& rgba, int& width, int& height);
// The in-game menu (docs/SETTINGS.md): while the game is paused, shows the picture the last present() showed again
// (black if none) with the UI overlay of set_overlay over it. Nothing the game, frame dumps, readbacks or thumbnails see
// changes: the shown picture, the EFB, the display copies and the frame statistics stay as they were. Headless: drops
// the overlay. Presentation options (set_presentation, the window's size) apply as at present().
void present_paused();

// The GX library raises "interrupts" (draw sync token, draw done). By default their callbacks run
// immediately inside the GX call; the OS layer installs a dispatcher to run them at the next safe
// point instead (it receives the callback to run).
void set_interrupt_dispatcher(std::function<void(std::function<void()>)> dispatch);

struct Stats {
  uint64_t frames = 0;            // display copies
  uint64_t draws = 0;             // GX primitives (GXBegin or display list primitives)
  uint64_t batches = 0;           // backend draw calls
  uint64_t vertices = 0;
  uint64_t texture_uploads = 0;   // decoded texture images (all levels count as one)
  uint64_t texture_cache_hits = 0;
  uint64_t efb_copies = 0;        // GXCopyTex
  uint64_t efb_copy_images = 0;   // GPU images created for them (a copy repeated to its destination reuses its own)
  uint64_t peeks = 0;             // GXPeekZ / GXPeekARGB (each is a GPU round trip)
  uint64_t dl_calls = 0;
  uint64_t unknown_dl_commands = 0;
  // EFB copies read back into memory (gx.h GXPortCopyToMemory, 0.6.0; each is a GPU round trip). Not in the
  // statistics line the program prints (src/app/main.cpp "[frame N]"), which tools/render/vk_guard.py compares.
  uint64_t copy_readbacks = 0;
};
const Stats& stats();
void reset_stats();

// Development (fzgx --mem-log): the renderer's live resources, to see that none of them grows over a long session.
struct Resources {
  uint64_t textures = 0;        // live texture images (decoded game textures and EFB copies)
  uint64_t texture_cache = 0;   // texture cache entries (decoded game textures)
  uint64_t efb_copies = 0;      // EFB copies kept at their destination address
  uint64_t displays = 0;        // display images (one per external frame buffer the game uses)
  uint64_t pipelines = 0;       // graphics pipelines (one per raster state)
  uint64_t samplers = 0;
  uint64_t pending_frees = 0;   // images and buffers waiting for the GPU to finish with them
  uint64_t gpu_bytes = 0;       // device memory allocated for images and buffers
  uint64_t gpu_allocations = 0;
  uint64_t gpu_block_bytes = 0; // device memory blocks taken from the driver (the allocations live in them)
  uint64_t gpu_blocks = 0;
};
Resources resources();

// Development timing (fzgx --perf): host CPU time spent in the renderer by stage (exclusive: a stage
// called from another one is not counted twice) and GPU execution time of the submitted command buffers
// (timestamp queries, counted when the GPU has finished them). Costs a few clock reads per draw batch while
// enabled; nothing while disabled.
enum class Stage : uint8_t {
  Vertices,  // vertex decoding (immediate mode, display lists), index generation
  Draws,     // draw batches: state snapshot, uniform upload, command recording
  Textures,  // texture cache: hashing game memory, decoding, uploads, palettes
  Copies,    // EFB copies and clears
  Readback,  // EFB peeks and frame readback (each waits for the GPU)
  Present,   // end of frame: command submission, swapchain acquire/present
  Count
};
struct Timing {
  uint64_t cpu_ns[(int)Stage::Count] = {};
  uint64_t gpu_ns = 0;          // GPU time of finished submissions
  uint64_t gpu_submits = 0;     // submissions measured
  uint64_t pipelines = 0;       // graphics pipelines the game thread created (each compiles the shaders for its state)
  uint64_t pipeline_ns = 0;     // CPU time of those creations (also counted in the stage that needed them)
  // Vulkan: pipelines made at start by a worker thread before the game needed them (docs/RENDERER.md "Pipelines");
  // counted when the worker has finished.
  uint64_t prebuilt_pipelines = 0;
  uint64_t prebuilt_ns = 0;     // the worker's wall time from its start to its last pipeline
  uint64_t pipeline_waits = 0;  // the game thread needed a pipeline the worker was making and waited for it
  uint64_t pipeline_wait_ns = 0;
  // edge smoothing (docs/RENDERER.md "Edge smoothing"): resolves of the multisampled EFB (a copy, peek or readback read
  // a part of it not resolved since the last draw or clear)
  uint64_t efb_resolves = 0;
};
void set_timing(bool enabled);
bool timing_enabled();
const Timing& timing();

// Writes RGBA8 pixels as a PNG file (uncompressed deflate); used by tools and screenshots.
bool write_png(const std::string& path, const uint8_t* rgba, int width, int height);

// Diagnostics (session log header, docs/DIAGNOSTICS.md): the GPU the renderer uses.
struct DeviceInfo {
  std::string backend;         // "Vulkan"
  std::string gpu;             // device name
  std::string type;            // "discrete", "integrated", "virtual", "cpu", "other"
  std::string driver;          // driver name and version as the driver reports them (VkPhysicalDeviceDriverProperties)
  std::string api;             // API version the device supports, e.g. "1.4.312"
  uint32_t vendor_id = 0, device_id = 0, driver_version = 0;  // raw values
  // constant destination alpha by dual-source blending (docs/RENDERER.md); false: approximated (Vulkan without the
  // dualSrcBlend feature, or FZGX_VK_NO_DUAL_SRC=1)
  bool dual_source_blend = false;
};
DeviceInfo device_info();  // empty strings before init()

// Diagnostics (problem reports, docs/DIAGNOSTICS.md): a small copy of the picture of the next present() (the
// shown display copy scaled to width x height, RGBA8 top-down, alpha 255), read back without waiting for the GPU:
// take_thumbnail() hands it over a few presents later (false until then). One request at a time; a new request
// replaces one that was not served yet. Headless too.
void request_thumbnail(int width, int height);
bool take_thumbnail(std::vector<uint8_t>& rgba, int& width, int& height);

// Diagnostics (problem reports): a small square of colour 0xRRGGBB in the top right corner of the picture in the
// window (not in the display copy: frame dumps and readbacks never show it); 0 removes it. Any thread.
void set_indicator(uint32_t rgb);

// ---- Frame interpolation (docs/FRAMERATE.md) ------------------------------------------------------------------------
// The game steps at 60 Hz; pictures between two game frames are drawn by replaying the newest game picture with the
// camera and object transforms the game tagged (gx.h GXPortInterp*) interpolated towards the picture before it. The
// game's code never runs for them. Off by default: nothing is recorded (the tags cost one test each).
void set_interpolation(bool on);  // on: record every picture from now on; off: drop the recordings
bool interpolation_enabled();
// The last two pictures can be interpolated (both finished, the newest has tagged camera views).
bool can_interpolate();
// Draws the newest picture with the transforms at `t` between the picture before it (0) and itself (1) into a second
// EFB and presents it (headless: kept for read_last_frame_rgba). The game's EFB, display images and recordings stay
// as they were. False if there is nothing to interpolate or the backend cannot (set_replay_target).
bool present_interpolated(float t);
struct InterpStats {
  uint64_t pictures = 0;      // game pictures recorded
  uint64_t presented = 0;     // interpolated pictures presented
  uint64_t cuts = 0;          // views not interpolated because the camera jumped
  uint64_t fixed_runs = 0;    // runs of draws whose transforms were corrected
  uint64_t object_draws = 0;  // ... of them for a tagged object
  uint64_t stale_copy_draws = 0;  // replayed draws sampling an EFB copy of an earlier picture
  uint64_t copies_kept = 0;       // game EFB copies given a new texture because a recorded picture samples the old one
  uint64_t cpu_ns = 0;        // host time spent in present_interpolated
  uint64_t replay_ns = 0;     // ... of it replaying the draws (command recording, vertex and uniform uploads)
  uint64_t present_ns = 0;    // ... of it in the display copy and present (submission, waiting for a free frame)
  uint64_t vertex_bytes = 0;   // vertices and indices of the replayed draws copied at a replay (no static buffers)
  uint64_t static_bytes = 0;   // ... copied once per recorded picture into a static buffer (backend.h)
  uint64_t uniform_bytes = 0;  // uniform blocks uploaded by the replays
};
const InterpStats& interp_stats();

// ---- Frame pacing (unlocked frame rates: src/app/frame_pacer.h, docs/FRAMERATE.md) ---------------------------------
// The VI's retrace while the pacer presents to the window: like present(black) for everything the renderer keeps (the
// GPU frame ends; read_last_frame_rgba, frame dumps and thumbnails show the game's picture), but the window is not
// presented to.
void commit(bool black = false);
// False if a present to the window now would wait for the display (vertical sync and every swapchain image queued);
// then nothing should be drawn for the window yet. Headless: always true. Does not block.
bool present_ready();
// Shows the game's newest picture (the last display copy) in the window again; the renderer's state is unchanged.
void present_latest();
// Called after each draw batch the GX front end hands to the backend (the game is drawing; nullptr: none). The frame
// pacer presents from here when a deadline passes while the game draws (the scheduler's safe points are rare then);
// the hook may call every function of this section (it is not called again from inside them).
void set_pacing_hook(void (*hook)());

}  // namespace fzgx::render
