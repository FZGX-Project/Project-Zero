// Frame interpolation (docs/FRAMERATE.md): the recording of game pictures and their replay with interpolated
// transforms, for pictures shown between two game frames ("unlocked" frame rates). The game keeps stepping at 60 Hz
// and its code never runs for these pictures: the renderer replays the backend operations of the newest picture
// (draws with their decoded vertices and uniform blocks, clears, EFB copies) into a second EFB, with the position and
// normal matrices and the lights of the draws the game tagged (gx.h GXPortInterp*: camera views and objects such as
// the machines) moved to where the camera and the objects are at the fraction `t` between the picture before and the
// newest one. Untagged draws and orthographic (2D) draws are replayed unchanged, except 2D draws anchored to a 3D point
// (GXPortInterpAnchor2D: moved as the point's projection moves) and texture matrices that scroll
// (GXPortInterpTexScroll: moved back by the rest of their change per frame). Draws the game queues and draws later
// (ordering tables, particle and line lists, the font's sprite queue: GXPortInterpQueue / Dequeue) keep the tags of
// the moment they were queued (object, texture scrolls and 2D anchor).
#include "interp.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "dolphin/gx.h"
#include "gx_internal.h"
#include "render.h"
#include "stall_marker.h"

namespace fzgx::render {

namespace gx::interp {
bool g_recording = false;
void (*g_pacing_hook)() = nullptr;
}  // namespace gx::interp

namespace {

// ---- matrices --------------------------------------------------------------------------------------------------

struct Mat34 {
  float m[3][4];
};

Mat34 mat_from(const float src[3][4]) {
  Mat34 r;
  std::memcpy(r.m, src, sizeof r.m);
  return r;
}

// a * b (affine, the implicit fourth row is 0 0 0 1)
Mat34 mat_mul(const Mat34& a, const Mat34& b) {
  Mat34 r;
  for (int i = 0; i < 3; i++) {
    for (int j = 0; j < 4; j++) {
      float v = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j];
      if (j == 3) v += a.m[i][3];
      r.m[i][j] = v;
    }
  }
  return r;
}

bool mat_inverse(const Mat34& a, Mat34& out) {
  const float (*m)[4] = a.m;
  const float c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1];
  const float c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2];
  const float c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
  const float det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
  if (!(std::fabs(det) > 1e-12f)) return false;
  const float id = 1.0f / det;
  float r[3][3];
  r[0][0] = c00 * id;
  r[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * id;
  r[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * id;
  r[1][0] = c01 * id;
  r[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * id;
  r[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * id;
  r[2][0] = c02 * id;
  r[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * id;
  r[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * id;
  for (int i = 0; i < 3; i++) {
    for (int j = 0; j < 3; j++) out.m[i][j] = r[i][j];
    out.m[i][3] = -(r[i][0] * m[0][3] + r[i][1] * m[1][3] + r[i][2] * m[2][3]);
  }
  return true;
}

struct Quat {
  float w, x, y, z;
};

Quat quat_from(const float r[3][3]) {
  Quat q;
  const float tr = r[0][0] + r[1][1] + r[2][2];
  if (tr > 0.0f) {
    const float s = std::sqrt(tr + 1.0f) * 2.0f;
    q = {0.25f * s, (r[2][1] - r[1][2]) / s, (r[0][2] - r[2][0]) / s, (r[1][0] - r[0][1]) / s};
  } else if (r[0][0] > r[1][1] && r[0][0] > r[2][2]) {
    const float s = std::sqrt(1.0f + r[0][0] - r[1][1] - r[2][2]) * 2.0f;
    q = {(r[2][1] - r[1][2]) / s, 0.25f * s, (r[0][1] + r[1][0]) / s, (r[0][2] + r[2][0]) / s};
  } else if (r[1][1] > r[2][2]) {
    const float s = std::sqrt(1.0f + r[1][1] - r[0][0] - r[2][2]) * 2.0f;
    q = {(r[0][2] - r[2][0]) / s, (r[0][1] + r[1][0]) / s, 0.25f * s, (r[1][2] + r[2][1]) / s};
  } else {
    const float s = std::sqrt(1.0f + r[2][2] - r[0][0] - r[1][1]) * 2.0f;
    q = {(r[1][0] - r[0][1]) / s, (r[0][2] + r[2][0]) / s, (r[1][2] + r[2][1]) / s, 0.25f * s};
  }
  return q;
}

void quat_to(const Quat& q, float r[3][3]) {
  const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
  const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
  const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
  r[0][0] = 1.0f - 2.0f * (yy + zz);
  r[0][1] = 2.0f * (xy - wz);
  r[0][2] = 2.0f * (xz + wy);
  r[1][0] = 2.0f * (xy + wz);
  r[1][1] = 1.0f - 2.0f * (xx + zz);
  r[1][2] = 2.0f * (yz - wx);
  r[2][0] = 2.0f * (xz - wy);
  r[2][1] = 2.0f * (yz + wx);
  r[2][2] = 1.0f - 2.0f * (xx + yy);
}

float quat_dot(const Quat& a, const Quat& b) { return a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z; }

Quat quat_slerp(const Quat& a, Quat b, float t) {
  float d = quat_dot(a, b);
  if (d < 0.0f) {
    b = {-b.w, -b.x, -b.y, -b.z};
    d = -d;
  }
  float wa, wb;
  if (d > 0.9995f) {
    wa = 1.0f - t;
    wb = t;
  } else {
    const float th = std::acos(std::min(d, 1.0f));
    const float s = std::sin(th);
    wa = std::sin((1.0f - t) * th) / s;
    wb = std::sin(t * th) / s;
  }
  Quat q{wa * a.w + wb * b.w, wa * a.x + wb * b.x, wa * a.y + wb * b.y, wa * a.z + wb * b.z};
  const float n = std::sqrt(quat_dot(q, q));
  if (n > 0.0f) q = {q.w / n, q.x / n, q.y / n, q.z / n};
  return q;
}

// An affine transform as rotation * scale (per column) + translation; false if the 3x3 part is not a rotation times
// a positive scale per axis (shear, mirror).
struct Pose {
  Quat q;
  float s[3];
  float p[3];
};

bool decompose(const Mat34& a, Pose& out) {
  float r[3][3];
  for (int j = 0; j < 3; j++) {
    const float len = std::sqrt(a.m[0][j] * a.m[0][j] + a.m[1][j] * a.m[1][j] + a.m[2][j] * a.m[2][j]);
    if (!(len > 1e-8f)) return false;
    out.s[j] = len;
    for (int i = 0; i < 3; i++) r[i][j] = a.m[i][j] / len;
  }
  for (int j = 0; j < 3; j++) {
    for (int k = j + 1; k < 3; k++) {
      const float d = r[0][j] * r[0][k] + r[1][j] * r[1][k] + r[2][j] * r[2][k];
      if (std::fabs(d) > 2e-3f) return false;
    }
  }
  const float det = r[0][0] * (r[1][1] * r[2][2] - r[1][2] * r[2][1]) -
                    r[0][1] * (r[1][0] * r[2][2] - r[1][2] * r[2][0]) +
                    r[0][2] * (r[1][0] * r[2][1] - r[1][1] * r[2][0]);
  if (det < 0.9f) return false;
  out.q = quat_from(r);
  for (int i = 0; i < 3; i++) out.p[i] = a.m[i][3];
  return true;
}

Mat34 mat_lerp(const Mat34& a, const Mat34& b, float t) {
  Mat34 r;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 4; j++) r.m[i][j] = a.m[i][j] + (b.m[i][j] - a.m[i][j]) * t;
  return r;
}

// Object (model -> world) transforms: rotation by slerp, scale and position linearly.
Mat34 interp_object(const Mat34& a, const Mat34& b, float t) {
  Pose pa, pb;
  if (!decompose(a, pa) || !decompose(b, pb)) return mat_lerp(a, b, t);
  float r[3][3];
  quat_to(quat_slerp(pa.q, pb.q, t), r);
  Mat34 out;
  for (int i = 0; i < 3; i++) {
    for (int j = 0; j < 3; j++) out.m[i][j] = r[i][j] * (pa.s[j] + (pb.s[j] - pa.s[j]) * t);
    out.m[i][3] = pa.p[i] + (pb.p[i] - pa.p[i]) * t;
  }
  return out;
}

// View (world -> view) transforms: the camera position moves linearly, its orientation by slerp.
// Returns false for a cut (the camera jumped: a different camera, a respawn): no interpolation then.
constexpr float kCutDistance = 60.0f;       // world units (metres) the eye may move in one game frame
constexpr float kCutCosHalfAngle = 0.866f;  // cos(30 degrees): the view may turn by at most 60 degrees per frame
constexpr float kJumpDistance = 60.0f;      // an object that moved more than this in one game frame jumped
// ... or turned by more than 90 degrees (cos 90 = 0): a pop of its orientation (the countdown rings 2 and 3: 164 / 133
// degrees), a machine put back on the course in another direction - the console shows these as a jump too. Measured
// largest turns per game frame in normal play (docs/FRAMERATE.md "Replay"): machines 45 degrees (the spin attack 25),
// scene objects 33, the lens flare's sprites 41
constexpr float kJumpCosAngle = 0.0f;

// The rotation of an affine transform's 3x3 part, also with a scale per axis, some shear or a mirror: the columns made
// orthonormal (Gram-Schmidt), the third one the cross product of the first two; `mirror` = the 3x3 part mirrors (a
// negative determinant). False if the first two columns are degenerate (a zero scale).
bool rotation_part(const Mat34& a, float r[3][3], bool& mirror) {
  float c[3][3];  // columns
  for (int j = 0; j < 3; j++)
    for (int i = 0; i < 3; i++) c[j][i] = a.m[i][j];
  const auto dot = [](const float* x, const float* y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
  const float l0 = std::sqrt(dot(c[0], c[0]));
  if (!(l0 > 1e-6f)) return false;
  for (float& v : c[0]) v /= l0;
  const float d = dot(c[1], c[0]);
  for (int i = 0; i < 3; i++) c[1][i] -= d * c[0][i];
  const float l1 = std::sqrt(dot(c[1], c[1]));
  if (!(l1 > 1e-6f)) return false;
  for (float& v : c[1]) v /= l1;
  const float x[3] = {c[0][1] * c[1][2] - c[0][2] * c[1][1], c[0][2] * c[1][0] - c[0][0] * c[1][2],
                      c[0][0] * c[1][1] - c[0][1] * c[1][0]};
  mirror = dot(x, c[2]) < 0.0f;
  for (int i = 0; i < 3; i++) {
    r[i][0] = c[0][i];
    r[i][1] = c[1][i];
    r[i][2] = x[i];
  }
  return true;
}

// True if an object turned too far between two game pictures to be interpolated (kJumpCosAngle). The angle of the
// turn R = Ra^T Rb: cos = (trace(R) - 1) / 2. A part that changed between mirrored and not (a scale through 0, e.g. a
// course object growing from nothing) has no turn to compare: it stays interpolated (linearly, interp_object).
bool turned_too_far(const Mat34& a, const Mat34& b) {
  float ra[3][3], rb[3][3];
  bool ma = false, mb = false;
  if (!rotation_part(a, ra, ma) || !rotation_part(b, rb, mb) || ma != mb) return false;
  float tr = 0.0f;
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) tr += ra[i][j] * rb[i][j];
  return (tr - 1.0f) * 0.5f < kJumpCosAngle;
}

bool interp_view(const Mat34& a, const Mat34& b, float t, Mat34& out) {
  Pose pa, pb;
  if (!decompose(a, pa) || !decompose(b, pb)) {
    out = mat_lerp(a, b, t);
    return true;
  }
  float ra[3][3], rb[3][3];
  quat_to(pa.q, ra);
  quat_to(pb.q, rb);
  float ea[3], eb[3];  // eye = -R^T T (scale ~1 for a view matrix)
  for (int i = 0; i < 3; i++) {
    ea[i] = -(ra[0][i] * a.m[0][3] + ra[1][i] * a.m[1][3] + ra[2][i] * a.m[2][3]) / pa.s[i];
    eb[i] = -(rb[0][i] * b.m[0][3] + rb[1][i] * b.m[1][3] + rb[2][i] * b.m[2][3]) / pb.s[i];
  }
  const float dx = eb[0] - ea[0], dy = eb[1] - ea[1], dz = eb[2] - ea[2];
  if (dx * dx + dy * dy + dz * dz > kCutDistance * kCutDistance) return false;
  if (std::fabs(quat_dot(pa.q, pb.q)) < kCutCosHalfAngle) return false;
  float r[3][3];
  quat_to(quat_slerp(pa.q, pb.q, t), r);
  float e[3];
  for (int i = 0; i < 3; i++) e[i] = ea[i] + (eb[i] - ea[i]) * t;
  for (int i = 0; i < 3; i++) {
    const float s = pa.s[i] + (pb.s[i] - pa.s[i]) * t;
    for (int j = 0; j < 3; j++) out.m[i][j] = r[i][j] * s;
  }
  for (int i = 0; i < 3; i++) out.m[i][3] = -(out.m[i][0] * e[0] + out.m[i][1] * e[1] + out.m[i][2] * e[2]);
  return true;
}

// ---- recordings --------------------------------------------------------------------------------------------------

struct ViewTag {
  bool valid = false;
  bool cut = false;
  bool vp_seen = false;  // vp is the viewport of a draw through the view's camera (else the one at the tag)
  Mat34 v{};
  float proj[6] = {};  // the camera's projection (VertexUniforms::proj p0..p5) when the view was tagged
  float vp[6] = {};    // the viewport of the view's camera draws (anchors: NDC -> EFB pixels)
};

struct ObjTag {
  uint32_t id = 0;
  const void* key = nullptr;  // gx.h GXPortInterpObjectEx's key (GXPortInterpObject id 0: the matrix's address)
  int8_t view = -1;           // the camera view the object was tagged in (part of its identity)
  bool has_prev = false;      // GX_PORT_INTERP_PREV: prev = where it was in the previous game picture
  Mat34 m{};                  // model -> world
  Mat34 prev{};
};

struct ObjKey {
  const void* key;
  uint32_t id;
  int32_t view;
  bool operator==(const ObjKey& o) const { return key == o.key && id == o.id && view == o.view; }
};
struct ObjKeyHash {
  size_t operator()(const ObjKey& k) const noexcept {
    uint64_t h = (uint64_t)(uintptr_t)k.key * 0x9E3779B97F4A7C15ull;
    h ^= (((uint64_t)k.id << 8) | (uint8_t)k.view) * 0xC2B2AE3D27D4EB4Full;
    return (size_t)(h ^ (h >> 29));
  }
};

// GXPortInterpAnchor2D: a point of a view's view space (of an object, if any) that orthographic draws follow
struct Anchor {
  int8_t view = -1;
  int32_t obj = -1;
  float p[3] = {};
  float weight[2] = {1.0f, 1.0f};  // GXPortInterpAnchor2DEx / ExXY: the draws move by these times the point's screen
                                   // motion (x, y)
};

// GXPortInterpTexScroll: the texture matrices that scroll, with their change per game frame
constexpr int kScrollSlots = 10;  // GX_TEXMTX0..9
struct ScrollSet {
  uint8_t n = 0;
  uint8_t row[kScrollSlots] = {};  // VertexUniforms::posmtx row of the matrix (GX_TEXMTXn = 30 + 3n)
  float d[kScrollSlots][2] = {};
  bool operator==(const ScrollSet& o) const {
    if (n != o.n) return false;
    for (int i = 0; i < n; i++)
      if (row[i] != o.row[i] || d[i][0] != o.d[i][0] || d[i][1] != o.d[i][1]) return false;
    return true;
  }
};

// the tag state of a draw (and of a queued item: GXPortInterpQueue)
struct TagState {
  int32_t obj = -1;     // index in Recording::objs, -1: none
  int32_t scroll = -1;  // index in Recording::scrolls, -1: none
  int32_t anchor = -1;  // index in Recording::anchors, -1: none (a queued 2D sprite: the font's sprite queue)
};

struct DrawOp {
  RasterState rs;
  uint32_t v_off = 0, v_count = 0, i_off = 0, i_count = 0;
  uint32_t vu = 0, pu = 0;  // snapshot indices
  TexId tex[8] = {};
  SamplerDesc samp[8];
  float viewport[6] = {};
  Rect scissor;
  int8_t view = -1;     // camera view tag, -1: none
  int32_t obj = -1;     // index in Recording::objs, -1: none
  int32_t anchor = -1;  // index in Recording::anchors, -1: none
  int32_t scroll = -1;  // index in Recording::scrolls, -1: none
};

struct ClearOp {
  Rect r;
  bool color = false, alpha = false, depth = false;
  uint8_t rgba[4] = {};
  uint32_t z = 0;
};

struct CopyOp {
  EfbCopy c;
  TexId id = 0;
};

// The shadow pass (0.4.0): Backend::begin_pass(mult, r), or end_pass when mult is 0.
struct PassOp {
  int mult = 0;
  Rect r;
};

enum class OpKind : uint8_t { Draw, Clear, Copy, Pass };
struct Op {
  OpKind kind;
  uint32_t index;
};

constexpr int kViews = 4;

struct Recording {
  std::vector<Op> ops;
  std::vector<DrawOp> draws;
  std::vector<ClearOp> clears;
  std::vector<CopyOp> copies;
  std::vector<PassOp> passes;
  std::vector<GpuVertex> verts;
  std::vector<uint32_t> idx;
  std::vector<VertexUniforms> vus;
  std::vector<PixelUniforms> pus;
  uint64_t vu_ver = 0, pu_ver = 0;  // the game's versions of the last snapshots
  ViewTag views[kViews];
  std::vector<ObjTag> objs;
  std::unordered_map<ObjKey, int32_t, ObjKeyHash> obj_index;  // identity -> index in objs
  std::vector<int32_t> match;  // per object: its index in the picture before (set when the picture is finished)
  std::vector<Anchor> anchors;
  std::vector<ScrollSet> scrolls;
  std::unordered_map<const void*, TagState> queued;  // GXPortInterpQueue: item -> the tags current then
  std::vector<TexId> destroys;        // textures the game freed during this picture: destroyed when it is retired
  std::unordered_set<TexId> sampled;  // every texture the picture's draws sample
  EfbCopy disp;
  bool closed = false;
  // the vertices and indices in a static buffer of the backend (backend.h create_static_buffer), written once when the
  // picture is finished, so that its replays do not copy them again (0: the replays copy them)
  BufId sbuf = 0;
  uint32_t s_first_index = 0;  // the first index's element in sbuf (after the vertices)

  void reset() {
    ops.clear();
    draws.clear();
    clears.clear();
    copies.clear();
    passes.clear();
    verts.clear();
    idx.clear();
    vus.clear();
    pus.clear();
    vu_ver = pu_ver = 0;
    for (ViewTag& v : views) v = ViewTag{};
    objs.clear();
    obj_index.clear();
    match.clear();
    anchors.clear();
    scrolls.clear();
    queued.clear();
    destroys.clear();
    sampled.clear();
    disp = EfbCopy{};
    closed = false;
  }
  bool has_views() const {
    for (const ViewTag& v : views)
      if (v.valid) return true;
    return false;
  }
};

Recording g_rec[3];
Recording* g_cur = &g_rec[0];  // being recorded
Recording* g_new = &g_rec[1];  // the newest finished picture (replayed)
Recording* g_old = &g_rec[2];  // the picture before it (its tags only)
// the current tags of the picture being recorded (indices into *g_cur)
int8_t g_view = -1;
int8_t g_last_view = -1;  // the last view tagged in this picture (anchors outside a view's draws)
int32_t g_obj = -1;
int32_t g_anchor = -1;
int32_t g_scroll = -1;
bool g_deq_active = false;  // inside a run of GXPortInterpDequeue calls
TagState g_deq_base;        // ... the tags current at its first call

// development switch FZGX_INTERP_NO_NEW_TAGS=1: the tags of 0.2.0 (GXPortInterpObjectEx, Queue / Dequeue, Anchor2D,
// TexScroll) are ignored, for A/B comparisons (docs/FRAMERATE.md)
bool no_new_tags() {
  static const bool off = [] {
    const char* e = std::getenv("FZGX_INTERP_NO_NEW_TAGS");
    return e && e[0] == '1';
  }();
  return off;
}

// replay-private textures for the EFB copies a replayed picture makes (the game's own copies stay untouched)
std::unordered_map<TexId, TexId> g_private;
std::unordered_set<TexId> g_copy_ids;  // textures made by the game's EFB copies (InterpStats::stale_copy_draws)
// EFB copy textures the game freed and no recording draws any more, kept for the copy-on-write of copy_reuse (instead
// of a new GPU image at every copy of an effect that samples the previous frame's copy): id -> native copy size
struct Pooled {
  TexId id;
  int w, h;
};
std::vector<Pooled> g_pool;
constexpr size_t kPoolMax = 16;
std::unordered_map<TexId, std::pair<int, int>> g_copy_size;  // the game's copy textures: native size
TexId g_handed = 0;           // the pooled texture copy_reuse offered to the backend for the copy being made
uint64_t g_version = 0;       // uniform versions of replayed draws (high bit set: never one of the game's)
const char g_replay_xfb = 0;  // display image key of the replayed pictures
InterpStats g_stats;

uint64_t next_version() { return (1ull << 63) | ++g_version; }

bool camera_proj(const VertexUniforms& vu, const ViewTag& view) {
  float cur[6];
  std::memcpy(cur, vu.proj[0], 4 * sizeof(float));
  cur[4] = vu.proj[1][0];
  cur[5] = vu.proj[1][1];
  return std::memcmp(cur, view.proj, sizeof cur) == 0;
}

void reset_tags() {
  g_view = -1;
  g_last_view = -1;
  g_obj = -1;
  g_anchor = -1;
  g_scroll = -1;
  g_deq_active = false;
  g_deq_base = TagState{};
}

// Makes these tags current for the following draws; the pending batch is drawn under the old ones first (only when
// something changes, so that batching stays as it is).
void set_tags(int32_t obj, int32_t scroll, int32_t anchor) {
  if (obj == g_obj && scroll == g_scroll && anchor == g_anchor) return;
  gx::flush();
  g_obj = obj;
  g_scroll = scroll;
  g_anchor = anchor;
}

void destroy_now(TexId id) {
  Backend* be = gx::backend();
  g_copy_ids.erase(id);
  auto it = g_private.find(id);
  if (it != g_private.end()) {
    if (be && it->second) be->destroy_texture(it->second);
    g_private.erase(it);
  }
  auto sz = g_copy_size.find(id);
  if (sz != g_copy_size.end()) {  // an EFB copy texture: kept for a later copy of the same size
    const std::pair<int, int> wh = sz->second;
    g_copy_size.erase(sz);
    if (gx::interp::g_recording && g_pool.size() < kPoolMax) {
      g_pool.push_back({id, wh.first, wh.second});
      return;
    }
  }
  if (be && id) be->destroy_texture(id);
}

void destroy_pool() {
  Backend* be = gx::backend();
  for (const Pooled& p : g_pool)
    if (be) be->destroy_texture(p.id);
  g_pool.clear();
}

void release_static(Recording& r) {
  if (!r.sbuf) return;
  if (Backend* be = gx::backend()) be->destroy_static_buffer(r.sbuf);
  r.sbuf = 0;
}

// A finished picture's vertices and indices into a static buffer (two large copies instead of one per replay).
void make_static(Recording& r) {
  Backend* be = gx::backend();
  if (!be || r.verts.empty()) return;
  const size_t vb = r.verts.size() * sizeof(GpuVertex), ib = r.idx.size() * sizeof(uint32_t);
  r.sbuf = be->create_static_buffer(vb + ib);
  auto* m = static_cast<uint8_t*>(be->map_static_buffer(r.sbuf));
  if (!m) {
    release_static(r);
    return;
  }
  std::memcpy(m, r.verts.data(), vb);
  std::memcpy(m + vb, r.idx.data(), ib);
  be->finish_static_buffer(r.sbuf);
  r.s_first_index = (uint32_t)(vb / sizeof(uint32_t));
  g_stats.static_bytes += vb + ib;
}

void drop_all() {
  for (Recording& r : g_rec) {
    for (TexId id : r.destroys) destroy_now(id);
    release_static(r);
    r.reset();
  }
  Backend* be = gx::backend();
  for (auto& [k, v] : g_private)
    if (be && v) be->destroy_texture(v);
  g_private.clear();
  g_copy_ids.clear();
  g_copy_size.clear();
  destroy_pool();
  g_handed = 0;
  reset_tags();
}

}  // namespace

// ---- recording hooks (gx front end) ---------------------------------------------------------------------------

namespace gx::interp {

void record_draw(const DrawCall& dc) {
  Recording& r = *g_cur;
  if (r.vus.empty() || dc.vu_version != r.vu_ver) {
    r.vus.push_back(*dc.vu);
    r.vu_ver = dc.vu_version;
  }
  if (r.pus.empty() || dc.pu_version != r.pu_ver) {
    r.pus.push_back(*dc.pu);
    r.pu_ver = dc.pu_version;
  }
  DrawOp d;
  d.rs = dc.rs;
  d.v_off = (uint32_t)r.verts.size();
  d.v_count = dc.vertex_count;
  r.verts.insert(r.verts.end(), dc.vertices, dc.vertices + dc.vertex_count);
  d.i_off = (uint32_t)r.idx.size();
  d.i_count = dc.index_count;
  r.idx.insert(r.idx.end(), dc.indices, dc.indices + dc.index_count);
  d.vu = (uint32_t)r.vus.size() - 1;
  d.pu = (uint32_t)r.pus.size() - 1;
  std::memcpy(d.tex, dc.tex, sizeof d.tex);
  for (TexId id : d.tex)
    if (id) r.sampled.insert(id);
  for (int i = 0; i < 8; i++) d.samp[i] = dc.samp[i];
  std::memcpy(d.viewport, dc.viewport, sizeof d.viewport);
  d.scissor = dc.scissor;
  d.view = g_view;
  d.obj = g_obj;
  d.anchor = g_anchor;
  d.scroll = g_scroll;
  if (g_view >= 0) {  // the viewport of the view's camera (GXPortInterpAnchor2D: NDC -> EFB pixels)
    ViewTag& vt = r.views[g_view];
    if (!vt.vp_seen && dc.vu->proj[1][2] == 0.0f && camera_proj(*dc.vu, vt)) {
      std::memcpy(vt.vp, dc.viewport, sizeof vt.vp);
      vt.vp_seen = true;
    }
  }
  r.ops.push_back({OpKind::Draw, (uint32_t)r.draws.size()});
  r.draws.push_back(d);
}

void record_clear(const Rect& rect, bool color, bool alpha, bool depth, const uint8_t rgba[4], uint32_t z24) {
  Recording& r = *g_cur;
  ClearOp c;
  c.r = rect;
  c.color = color;
  c.alpha = alpha;
  c.depth = depth;
  std::memcpy(c.rgba, rgba, 4);
  c.z = z24;
  r.ops.push_back({OpKind::Clear, (uint32_t)r.clears.size()});
  r.clears.push_back(c);
}

void record_copy_tex(const EfbCopy& c, TexId id) {
  if (g_handed && g_handed != id) {  // the pooled texture did not fit (another internal resolution): not needed
    if (Backend* be = gx::backend()) be->destroy_texture(g_handed);
  }
  g_handed = 0;
  if (!id) return;
  Recording& r = *g_cur;
  r.ops.push_back({OpKind::Copy, (uint32_t)r.copies.size()});
  r.copies.push_back({c, id});
  g_copy_ids.insert(id);
  g_copy_size[id] = {std::max(1, c.half ? c.src.w / 2 : c.src.w), std::max(1, c.half ? c.src.h / 2 : c.src.h)};
}

void record_pass(int mult, const Rect& rect) {
  Recording& r = *g_cur;
  r.ops.push_back({OpKind::Pass, (uint32_t)r.passes.size()});
  r.passes.push_back({mult, rect});
}

void record_copy_disp(const EfbCopy& c, const void*) {
  Recording* done = g_cur;
  done->disp = c;
  done->closed = true;
  make_static(*done);
  // its objects in the picture before it (the one replayed with it from now on): matched once here, by identity
  done->match.assign(done->objs.size(), -1);
  for (size_t o = 0; o < done->objs.size(); o++) {
    const ObjTag& ob = done->objs[o];
    const auto it = g_new->obj_index.find(ObjKey{ob.key, ob.id, ob.view});
    if (it != g_new->obj_index.end()) done->match[o] = it->second;
  }
  // the picture replayed until now is retired: the textures freed while it was recorded are no longer drawn
  for (TexId id : g_new->destroys) destroy_now(id);
  g_new->destroys.clear();
  release_static(*g_new);  // (only its tags are used from now on)
  Recording* reuse = g_old;
  g_old = g_new;
  g_new = done;
  g_cur = reuse;
  release_static(*g_cur);
  g_cur->reset();
  reset_tags();
  g_stats.pictures++;
}

TexId copy_reuse(TexId old, const EfbCopy& c) {
  // a recorded picture samples the old copy (the newest finished one, or the one being recorded before this copy): it
  // must keep its contents for the replays, so the copy goes to another texture - one of the same size the game freed
  // earlier, or a new one
  if (!g_recording || !old || (!g_new->sampled.count(old) && !g_cur->sampled.count(old))) return old;
  g_stats.copies_kept++;
  const int w = std::max(1, c.half ? c.src.w / 2 : c.src.w), h = std::max(1, c.half ? c.src.h / 2 : c.src.h);
  for (size_t i = 0; i < g_pool.size(); i++) {
    if (g_pool[i].w == w && g_pool[i].h == h) {
      g_handed = g_pool[i].id;
      g_pool.erase(g_pool.begin() + (ptrdiff_t)i);
      return g_handed;
    }
  }
  return 0;
}

bool defer_destroy(TexId id) {
  if (!g_recording) return false;
  g_cur->destroys.push_back(id);
  return true;
}

void drop_recordings() {
  if (g_recording) drop_all();
}

}  // namespace gx::interp

// ---- host API (render.h) -----------------------------------------------------------------------------------------

void set_interpolation(bool on) {
  if (on == gx::interp::g_recording) return;
  gx::flush();
  if (!on) {
    drop_all();
    if (Backend* be = gx::backend()) be->drop_replay_target();  // the second EFB of the replays (backend.h)
  }
  gx::interp::g_recording = on;
}

bool interpolation_enabled() { return gx::interp::g_recording; }

void set_pacing_hook(void (*hook)()) { gx::interp::g_pacing_hook = hook; }

bool can_interpolate() {
  return gx::interp::g_recording && g_new->closed && g_old->closed && g_new->has_views() && !g_new->draws.empty();
}

const InterpStats& interp_stats() { return g_stats; }

namespace {

// The corrections of one replay (present_interpolated), computed when a draw first needs them.
struct Replay {
  const Recording* a = nullptr;  // the picture before
  const Recording* b = nullptr;  // the newest picture (replayed)
  float t = 1.0f;
  bool view_ok[kViews] = {};
  Mat34 vt[kViews], vb_inv[kViews], corr[kViews];
  float proj[kViews][6];
  std::vector<int8_t> obj_state;  // 0: not computed yet, 1: obj_corr valid, -1: no correction
  std::vector<Mat34> obj_corr;    // model correction in world space (interpolated pose * inverse of the newest pose)
  std::vector<int8_t> anchor_state;
  std::vector<std::array<float, 2>> anchor_ndc;  // the change of the anchor's NDC position (B -> t)

  bool object(int32_t o) {
    int8_t& st = obj_state[(size_t)o];
    if (st) return st > 0;
    st = -1;
    const ObjTag& ob = b->objs[(size_t)o];
    const int32_t m = b->match[(size_t)o];
    const Mat34* am = m >= 0 ? &a->objs[(size_t)m].m : (ob.has_prev ? &ob.prev : nullptr);
    if (!am) return false;
    // not moved: the camera's correction (the same draws, and their runs share the camera's uniform block)
    if (std::memcmp(am->m, ob.m.m, sizeof ob.m.m) == 0) return false;
    const float dx = ob.m.m[0][3] - am->m[0][3], dy = ob.m.m[1][3] - am->m[1][3], dz = ob.m.m[2][3] - am->m[2][3];
    if (dx * dx + dy * dy + dz * dz > kJumpDistance * kJumpDistance) return false;
    if (turned_too_far(*am, ob.m)) return false;  // (a pop or a reset of its orientation: shown as on the console)
    Mat34 mb_inv;
    if (!mat_inverse(ob.m, mb_inv)) return false;
    obj_corr[(size_t)o] = mat_mul(interp_object(*am, ob.m, t), mb_inv);
    st = 1;
    return true;
  }

  // the view-space correction of view v's draws of object o (-1: none): Vt * (Mt * Mb^-1) * Vb^-1, or the camera's
  Mat34 view_correction(int v, int32_t o) {
    if (o >= 0 && object(o)) {
      g_stats.object_draws++;
      return mat_mul(vt[v], mat_mul(obj_corr[(size_t)o], vb_inv[v]));
    }
    return corr[v];
  }

  // GXPortInterpAnchor2D: the change of the anchor's normalised device coordinates from the newest picture to t
  bool anchor(int32_t i, float& dnx, float& dny) {
    int8_t& st = anchor_state[(size_t)i];
    if (!st) {
      st = -1;
      const Anchor& an = b->anchors[(size_t)i];
      const int v = an.view;
      if (v >= 0 && v < kViews && view_ok[v]) {
        Mat34 l = view_correction(v, an.obj);
        const float* p = an.p;
        float q[3];
        for (int r = 0; r < 3; r++) q[r] = l.m[r][0] * p[0] + l.m[r][1] * p[1] + l.m[r][2] * p[2] + l.m[r][3];
        const float* pb = b->views[v].proj;  // GX perspective: clip x = p0 x + p1 z, y = p2 y + p3 z, w = -z
        const float* pt = proj[v];
        if (p[2] < -1e-4f && q[2] < -1e-4f) {
          const float nbx = (pb[0] * p[0] + pb[1] * p[2]) / -p[2], nby = (pb[2] * p[1] + pb[3] * p[2]) / -p[2];
          const float ntx = (pt[0] * q[0] + pt[1] * q[2]) / -q[2], nty = (pt[2] * q[1] + pt[3] * q[2]) / -q[2];
          anchor_ndc[(size_t)i] = {ntx - nbx, nty - nby};
          if (std::isfinite(ntx - nbx) && std::isfinite(nty - nby)) st = 1;
        }
      }
    }
    if (st < 0) return false;
    dnx = anchor_ndc[(size_t)i][0];
    dny = anchor_ndc[(size_t)i][1];
    return true;
  }
};

Replay g_replay;  // (its vectors are reused by every replay)

}  // namespace

bool present_interpolated(float t) {
  Backend* be = gx::backend();
  if (!be || !can_interpolate()) return false;
  // the stall catcher's (stall_marker.h): the replay draws and presents (its waits have their own markers inside)
  const stall::Block replaying("in-between picture (unlocked frame rate: replay and present)");
  const auto t0 = std::chrono::steady_clock::now();
  gx::flush();
  // a shadow pass the game is drawing (gx_state.cpp, 0.4.0) is put aside for the replay and taken up again after it
  const bool resume_game_pass = gx::pass_suspend();
  if (!be->set_replay_target(true)) {
    if (resume_game_pass) gx::pass_resume();
    return false;
  }
  bool pass_on = false;  // the replay's own shadow pass (its recorded PassOps)
  const Recording& b = *g_new;
  const Recording& a = *g_old;
  t = std::clamp(t, 0.0f, 1.0f);
  // 1: the picture itself (development: FZGX_INTERP_CORRECT=1 corrects at 1 too, with corrections that are the
  // identity up to rounding - fzgx --interp 1 then checks the correction code on the game's pictures)
  static const bool correct_at_1 = [] {
    const char* e = std::getenv("FZGX_INTERP_CORRECT");
    return e && e[0] == '1';
  }();
  const bool corrections = t < 1.0f || correct_at_1;

  Replay& rp = g_replay;
  rp.a = &a;
  rp.b = &b;
  rp.t = t;
  rp.obj_state.assign(b.objs.size(), 0);
  rp.obj_corr.resize(b.objs.size());
  rp.anchor_state.assign(b.anchors.size(), 0);
  rp.anchor_ndc.resize(b.anchors.size());
  // per view: the interpolated view matrix and the correction from the newest picture's view space to it
  for (int v = 0; v < kViews; v++) {
    rp.view_ok[v] = false;
    if (!corrections || !b.views[v].valid || !a.views[v].valid || b.views[v].cut) continue;
    if (!mat_inverse(b.views[v].v, rp.vb_inv[v])) continue;
    if (!interp_view(a.views[v].v, b.views[v].v, t, rp.vt[v])) {
      g_stats.cuts++;
      continue;
    }
    rp.corr[v] = mat_mul(rp.vt[v], rp.vb_inv[v]);
    for (int i = 0; i < 6; i++) rp.proj[v][i] = a.views[v].proj[i] + (b.views[v].proj[i] - a.views[v].proj[i]) * t;
    rp.view_ok[v] = true;
  }

  // the uniform block of the current run of draws with the same snapshot and tags (recomputed when they change)
  struct RunKey {
    uint32_t vu;
    int32_t view, obj, anchor, scroll;
    bool operator==(const RunKey& o) const {
      return vu == o.vu && view == o.view && obj == o.obj && anchor == o.anchor && scroll == o.scroll;
    }
  };
  VertexUniforms vu_fix;
  RunKey run{UINT32_MAX, -2, -2, -2, -2};
  const VertexUniforms* vu_ptr = nullptr;
  uint64_t vu_ver = 0;
  int64_t pu_key = -1;
  uint64_t pu_ver = 0;
  std::unordered_map<TexId, TexId> remap;  // the game's EFB copy textures made by this picture -> replay copies

  for (const Op& op : b.ops) {
    if (op.kind == OpKind::Clear) {
      const ClearOp& c = b.clears[op.index];
      be->clear_efb(c.r, c.color, c.alpha, c.depth, c.rgba, c.z);
      continue;
    }
    if (op.kind == OpKind::Pass) {
      const PassOp& p = b.passes[op.index];
      if (pass_on) be->end_pass();
      pass_on = p.mult > 1 && be->begin_pass(p.mult, p.r);
      continue;
    }
    if (op.kind == OpKind::Copy) {
      const CopyOp& c = b.copies[op.index];
      TexId& priv = g_private[c.id];
      int w = 0, h = 0;
      const TexId n = be->copy_to_texture(c.c, w, h, priv);
      if (priv && n != priv) be->destroy_texture(priv);
      priv = n;
      remap[c.id] = n;
      continue;
    }
    const DrawOp& d = b.draws[op.index];
    const VertexUniforms* src = &b.vus[d.vu];
    const bool persp = src->proj[1][2] == 0.0f;
    // only draws through the view's camera are corrected: same perspective projection as the camera's. Other passes
    // inside a view (the pilot faces rendered for the HUD, render-to-texture effects) use cameras of their own.
    const bool fix = d.view >= 0 && rp.view_ok[d.view] && persp && camera_proj(*src, b.views[d.view]);
    // an object without a correction (not in the picture before, not moved, jumped) is drawn as the camera's draws: the
    // same run (one uniform block fewer)
    const int32_t obj = fix && d.obj >= 0 && rp.object(d.obj) ? d.obj : -1;
    // orthographic draws anchored to a 3D point (GXPortInterpAnchor2D) move with its projection; texture scrolls
    const int32_t anc = corrections && !persp ? d.anchor : -1;
    const int32_t scr = corrections ? d.scroll : -1;
    const RunKey key{d.vu, fix ? d.view : -1, obj, anc, scr};
    if (!(key == run)) {
      run = key;
      vu_ver = next_version();
      g_stats.uniform_bytes += sizeof(VertexUniforms);
      vu_ptr = src;
      if (fix || anc >= 0 || scr >= 0) vu_fix = *src;
      if (fix) {
        const int v = d.view;
        const Mat34 l = rp.view_correction(v, obj);
        for (int m = 0; m < 10; m++) {  // GX_PNMTX0..9: rows 3m..3m+2
          Mat34 p;
          for (int r = 0; r < 3; r++) std::memcpy(p.m[r], src->posmtx[3 * m + r], sizeof p.m[r]);
          const Mat34 q = mat_mul(l, p);
          for (int r = 0; r < 3; r++) std::memcpy(vu_fix.posmtx[3 * m + r], q.m[r], sizeof q.m[r]);
          // normal matrix of the slot: 9 floats from float 9m, rows of three
          const float* n = &src->nrmmtx[0][0] + 9 * m;
          float* o = &vu_fix.nrmmtx[0][0] + 9 * m;
          for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++) o[3 * r + c] = l.m[r][0] * n[c] + l.m[r][1] * n[3 + c] + l.m[r][2] * n[6 + c];
        }
        const Mat34& cv = rp.corr[v];  // lights are in view space: they move with the camera only
        for (int i = 0; i < 8; i++) {
          const float* p = src->lights[i][3];
          const float* dir = src->lights[i][4];
          for (int r = 0; r < 3; r++) {
            vu_fix.lights[i][3][r] = cv.m[r][0] * p[0] + cv.m[r][1] * p[1] + cv.m[r][2] * p[2] + cv.m[r][3];
            vu_fix.lights[i][4][r] = cv.m[r][0] * dir[0] + cv.m[r][1] * dir[1] + cv.m[r][2] * dir[2];
          }
        }
        std::memcpy(vu_fix.proj[0], rp.proj[v], 4 * sizeof(float));  // the camera's zoom too
        vu_fix.proj[1][0] = rp.proj[v][4];
        vu_fix.proj[1][1] = rp.proj[v][5];
        vu_ptr = &vu_fix;
        g_stats.fixed_runs++;
      }
      float dnx, dny;
      if (anc >= 0 && rp.anchor(anc, dnx, dny)) {
        // the NDC change of the anchor in its view -> EFB pixels (the view camera's viewport) -> this draw's NDC (its
        // viewport) -> its eye units (orthographic: ndc x = p0 x + p1, y = p2 y + p3): a translation of its matrices
        const Anchor& an = b.anchors[(size_t)anc];
        const float* vp3 = b.views[an.view].vp;
        dnx *= an.weight[0];
        dny *= an.weight[1];
        const float p0 = src->proj[0][0], p2 = src->proj[0][2];
        if (d.viewport[2] != 0.0f && d.viewport[3] != 0.0f && p0 != 0.0f && p2 != 0.0f) {
          const float dx = dnx * (vp3[2] / d.viewport[2]) / p0, dy = dny * (vp3[3] / d.viewport[3]) / p2;
          for (int m = 0; m < 10; m++) {
            vu_fix.posmtx[3 * m][3] += dx;
            vu_fix.posmtx[3 * m + 1][3] += dy;
          }
          vu_ptr = &vu_fix;
        }
      }
      if (scr >= 0) {  // the texture matrices where they were at t: minus (1 - t) of the change per game frame
        const ScrollSet& s = b.scrolls[(size_t)scr];
        const float back = 1.0f - t;
        for (int i = 0; i < s.n; i++) {
          vu_fix.posmtx[s.row[i]][3] -= back * s.d[i][0];
          vu_fix.posmtx[s.row[i] + 1][3] -= back * s.d[i][1];
        }
        vu_ptr = &vu_fix;
      }
    }
    if ((int64_t)d.pu != pu_key) {
      pu_key = d.pu;
      pu_ver = next_version();
      g_stats.uniform_bytes += sizeof(PixelUniforms);
    }
    DrawCall dc;
    dc.rs = d.rs;
    dc.vertices = b.verts.data() + d.v_off;
    dc.vertex_count = d.v_count;
    dc.indices = b.idx.data() + d.i_off;
    dc.buf = b.sbuf;  // (the same vertices and indices, already in the backend's memory)
    dc.buf_first_vertex = d.v_off;
    dc.buf_first_index = b.s_first_index + d.i_off;
    dc.index_count = d.i_count;
    dc.vu = vu_ptr;
    dc.vu_version = vu_ver;
    dc.pu = &b.pus[d.pu];
    dc.pu_version = pu_ver;
    for (int i = 0; i < 8; i++) {
      TexId id = d.tex[i];
      if (id) {
        auto it = remap.find(id);
        if (it != remap.end())
          id = it->second;
        else if (g_copy_ids.count(id))
          g_stats.stale_copy_draws++;  // a copy of an earlier picture: the game may have overwritten it since
      }
      dc.tex[i] = id;
      dc.samp[i] = d.samp[i];
    }
    std::memcpy(dc.viewport, d.viewport, sizeof dc.viewport);
    dc.scissor = d.scissor;
    be->draw(dc);
    if (!b.sbuf) g_stats.vertex_bytes += (uint64_t)d.v_count * sizeof(GpuVertex) + (uint64_t)d.i_count * 4;
  }
  if (pass_on) be->end_pass();  // (a pass the recording did not end: ended before its display copy)
  const auto t1 = std::chrono::steady_clock::now();
  be->copy_to_display(b.disp, &g_replay_xfb);
  be->present(false);
  be->set_replay_target(false);
  if (resume_game_pass) gx::pass_resume();
  const auto t2 = std::chrono::steady_clock::now();
  g_stats.presented++;
  g_stats.cpu_ns += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(t2 - t0).count();
  g_stats.replay_ns += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count();
  g_stats.present_ns += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(t2 - t1).count();
  return true;
}

}  // namespace fzgx::render

// ---- game tags (gx.h port extension) -----------------------------------------------------------------------------

using namespace fzgx::render;

namespace {

void object_tag(uint32_t id, const void* key, const float (*mtx)[4], const float (*prev)[4], uint32_t flags) {
  Mat34 m = mat_from(mtx);
  if (flags & GX_PORT_INTERP_IN_VIEW) {  // matrix A = view * world: world = view^-1 * A
    Mat34 vinv;
    if (g_view < 0 || !g_cur->views[g_view].valid || !mat_inverse(g_cur->views[g_view].v, vinv)) {
      set_tags(-1, g_scroll, -1);
      return;
    }
    m = mat_mul(vinv, m);
  }
  const ObjKey k{key, id, g_view};
  int32_t found;
  const auto it = g_cur->obj_index.find(k);
  if (it != g_cur->obj_index.end()) {
    found = it->second;
  } else {
    found = (int32_t)g_cur->objs.size();
    ObjTag o;
    o.id = id;
    o.key = key;
    o.view = g_view;
    o.m = m;
    if ((flags & GX_PORT_INTERP_PREV) && prev) {
      o.has_prev = true;
      o.prev = mat_from(prev);
    }
    g_cur->objs.push_back(o);
    g_cur->obj_index.emplace(k, found);
  }
  set_tags(found, g_scroll, -1);
}

}  // namespace

extern "C" {

GXBool GXPortInterpActive(void) { return gx::interp::g_recording ? GX_TRUE : GX_FALSE; }

void GXPortInterpView(u32 view, const Mtx view_mtx) {
  if (!gx::interp::g_recording || view >= (u32)kViews) return;
  gx::flush();  // the pending batch was drawn under the previous tags
  ViewTag& t = g_cur->views[view];
  if (!t.valid) {
    t.valid = true;
    t.v = mat_from(view_mtx);
    std::memcpy(t.proj, gx::g.vu.proj[0], 4 * sizeof(float));
    t.proj[4] = gx::g.vu.proj[1][0];
    t.proj[5] = gx::g.vu.proj[1][1];
    std::memcpy(t.vp, gx::g.viewport, sizeof t.vp);  // (until a draw through the camera shows its viewport)
  }
  reset_tags();
  g_view = (int8_t)view;
  g_last_view = (int8_t)view;
}

void GXPortInterpViewEnd(void) {
  if (!gx::interp::g_recording) return;
  gx::flush();
  const int8_t last = g_last_view;
  reset_tags();
  g_last_view = last;
}

void GXPortInterpCut(u32 view) {
  if (!gx::interp::g_recording || view >= (u32)kViews) return;
  g_cur->views[view].cut = true;
}

void GXPortInterpObject(u32 id, const Mtx world_mtx) {
  if (!gx::interp::g_recording) return;
  object_tag(id, id ? nullptr : static_cast<const void*>(world_mtx), world_mtx, nullptr, 0);
}

void GXPortInterpObjectEx(u32 id, const void* key, const Mtx mtx, const Mtx prev_mtx, u32 flags) {
  if (!gx::interp::g_recording || no_new_tags()) return;
  object_tag(id, key, mtx, prev_mtx, flags);
}

void GXPortInterpObjectEnd(void) {
  if (!gx::interp::g_recording) return;
  set_tags(-1, -1, -1);
}

void GXPortInterpQueue(const void* item) {
  if (!gx::interp::g_recording || no_new_tags() || !item) return;
  g_cur->queued[item] = TagState{g_obj, g_scroll, g_anchor};
}

void GXPortInterpDequeue(const void* item) {
  if (!gx::interp::g_recording || no_new_tags()) return;
  if (!g_deq_active) {
    g_deq_active = true;
    g_deq_base = TagState{g_obj, g_scroll, g_anchor};
  }
  TagState s = g_deq_base;
  if (item) {
    const auto it = g_cur->queued.find(item);
    if (it != g_cur->queued.end()) s = it->second;
  } else {
    g_deq_active = false;
  }
  set_tags(s.obj, s.scroll, s.anchor);
}

void GXPortInterpAnchor2D(f32 x, f32 y, f32 z) { GXPortInterpAnchor2DExXY(x, y, z, 1.0f, 1.0f); }

void GXPortInterpAnchor2DEx(f32 x, f32 y, f32 z, f32 weight) { GXPortInterpAnchor2DExXY(x, y, z, weight, weight); }

void GXPortInterpAnchor2DExXY(f32 x, f32 y, f32 z, f32 wx, f32 wy) {
  if (!gx::interp::g_recording || no_new_tags()) return;
  const int8_t view = g_view >= 0 ? g_view : g_last_view;
  if (view < 0 || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(wx) ||
      !std::isfinite(wy)) {
    set_tags(g_obj, g_scroll, -1);
    return;
  }
  Anchor an;
  an.view = view;
  an.obj = g_obj;
  an.p[0] = x;
  an.p[1] = y;
  an.p[2] = z;
  an.weight[0] = wx;
  an.weight[1] = wy;
  g_cur->anchors.push_back(an);
  set_tags(g_obj, g_scroll, (int32_t)g_cur->anchors.size() - 1);
}

void GXPortInterpAnchor2DEnd(void) {
  if (!gx::interp::g_recording || no_new_tags()) return;
  set_tags(g_obj, g_scroll, -1);
}

void GXPortInterpTexScroll(u32 texmtx, f32 du, f32 dv) {
  if (!gx::interp::g_recording || no_new_tags()) return;
  if (texmtx < GX_TEXMTX0 || texmtx > GX_TEXMTX9 || (texmtx - GX_TEXMTX0) % 3 != 0) return;
  if (!std::isfinite(du)) du = 0.0f;
  if (!std::isfinite(dv)) dv = 0.0f;
  ScrollSet s = g_scroll >= 0 ? g_cur->scrolls[(size_t)g_scroll] : ScrollSet{};
  const uint8_t row = (uint8_t)texmtx;
  int at = -1;
  for (int i = 0; i < s.n; i++)
    if (s.row[i] == row) at = i;
  if (du == 0.0f && dv == 0.0f) {  // ends this matrix's scroll
    if (at >= 0) {
      for (int i = at; i + 1 < s.n; i++) {
        s.row[i] = s.row[i + 1];
        s.d[i][0] = s.d[i + 1][0];
        s.d[i][1] = s.d[i + 1][1];
      }
      s.n--;
    }
  } else {
    if (at < 0) at = s.n++;
    s.row[at] = row;
    s.d[at][0] = du;
    s.d[at][1] = dv;
  }
  if (g_scroll >= 0 && s == g_cur->scrolls[(size_t)g_scroll]) return;
  int32_t idx = -1;
  if (s.n) {
    g_cur->scrolls.push_back(s);
    idx = (int32_t)g_cur->scrolls.size() - 1;
  }
  set_tags(g_obj, idx, g_anchor);
}

void GXPortInterpTexScrollEnd(void) {
  if (!gx::interp::g_recording || no_new_tags()) return;
  set_tags(g_obj, -1, g_anchor);
}

}  // extern "C"
