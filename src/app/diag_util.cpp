// Pure helpers of the diagnostics; see diag_util.h.
#include "diag_util.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

#include "card/storage.h"
#include "dolphin/pad.h"

namespace fzgx::app::diag {

std::string stamp(int year, int month, int day, int hour, int minute, int second) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%04d%02d%02d-%02d%02d%02d", year, month, day, hour, minute, second);
  return buf;
}

std::vector<std::string> oldest_beyond(std::vector<std::string> names, const std::string& prefix, size_t keep) {
  names.erase(std::remove_if(names.begin(), names.end(),
                             [&prefix](const std::string& n) { return n.compare(0, prefix.size(), prefix) != 0; }),
              names.end());
  std::sort(names.begin(), names.end());
  const size_t room = keep > 0 ? keep - 1 : 0;  // the one about to be added takes a place
  if (names.size() <= room) return {};
  names.resize(names.size() - room);
  return names;
}

std::vector<std::string> oldest_beyond(const std::vector<std::string>& names, const std::vector<std::string>& prefixes,
                                       size_t keep) {
  std::vector<std::string> all;  // oldest first: the first prefix's names by name, then the next prefix's ...
  for (const std::string& prefix : prefixes) {
    std::vector<std::string> some = oldest_beyond(names, prefix, 0);  // keep 0: all of them, sorted
    all.insert(all.end(), some.begin(), some.end());
  }
  const size_t room = keep > 0 ? keep - 1 : 0;  // the one about to be added takes a place
  if (all.size() <= room) return {};
  all.resize(all.size() - room);
  return all;
}

std::string line_prefix(int hour, int minute, int second, int msec, long frame, bool error_stream) {
  char buf[48];
  if (frame < 0) {
    std::snprintf(buf, sizeof buf, "%02d:%02d:%02d.%03d %7s %c ", hour, minute, second, msec, "-",
                  error_stream ? '!' : '|');
  } else {
    std::snprintf(buf, sizeof buf, "%02d:%02d:%02d.%03d %7ld %c ", hour, minute, second, msec, frame,
                  error_stream ? '!' : '|');
  }
  return buf;
}

std::vector<std::string> ini_changes(const std::string& file, const std::string& before_text,
                                     const std::string& after_text, size_t max_lines) {
  struct Value {
    std::string section, key, value;
  };
  auto find = [](std::vector<Value>& in, const std::string& section, const std::string& key) {
    return std::find_if(in.begin(), in.end(), [&](const Value& v) { return v.section == section && v.key == key; });
  };
  // the file's settings in the order of their first appearance, each with its last value
  auto read = [&find](const std::string& text) {
    std::vector<Value> values;
    for (const port::storage::IniEntry& e : port::storage::parse_ini(text)) {
      const auto it = find(values, e.section, e.key);
      if (it != values.end())
        it->value = e.value;
      else
        values.push_back({e.section, e.key, e.value});
    }
    return values;
  };
  std::vector<Value> before = read(before_text), after = read(after_text);
  auto shown = [](const std::string& value) { return value.empty() ? std::string("\"\"") : value; };
  std::vector<std::string> out;
  size_t more = 0;
  auto compare = [&](const Value& v, const std::string& old_value, const std::string& new_value) {
    if (old_value == new_value) return;
    if (out.size() >= max_lines) {
      more++;
      return;
    }
    out.push_back(file + (v.section.empty() ? std::string() : " [" + v.section + "]") + " " + v.key + ": " +
                  shown(old_value) + " -> " + shown(new_value));
  };
  for (const Value& v : after) {
    const auto b = find(before, v.section, v.key);
    compare(v, b != before.end() ? b->value : std::string(), v.value);
  }
  for (const Value& v : before)
    if (find(after, v.section, v.key) == after.end()) compare(v, v.value, std::string());
  if (more > 0) out.push_back(file + ": " + std::to_string(more) + " more settings changed (not listed)");
  return out;
}

const char* window_state(bool fullscreen, bool maximized) {
  return fullscreen ? "fullscreen" : maximized ? "maximized" : "windowed";
}

bool FrameRateWatch::frame(const Sample& s, Stretch* out) {
  bool due = false;
  if (have_prev_) {
    const int64_t span = s.now_ns - prev_.now_ns;
    const int64_t wait = s.wait_ns - prev_.wait_ns;
    // a deliberate wait, a minimized window, a loading pause or a freeze: left out, the stretch ends
    const bool left_out =
        span <= 0 || wait > 0 || s.minimized || prev_.minimized || static_cast<double>(span) > rules_.gap_ms * 1e6;
    if (left_out) {
      bucket_ = Bucket{};
      due = end_stretch(s.now_ns, out);
    } else {
      if (bucket_.frames == 0) bucket_.first = prev_;
      bucket_.frames++;
      bucket_.ns += span;
      bucket_.idle_ns += s.idle_ns >= prev_.idle_ns ? s.idle_ns - prev_.idle_ns : 0;
      bucket_.longest_ns = std::max(bucket_.longest_ns, span);
      bucket_.last = s;
      if (static_cast<double>(bucket_.ns) >= rules_.bucket_s * 1e9) {
        const Bucket b = bucket_;
        bucket_ = Bucket{};
        const double fps = static_cast<double>(b.frames) * 1e9 / static_cast<double>(b.ns);
        const bool slow =
            fps < rules_.slow_fps && static_cast<double>(b.idle_ns) < rules_.idle_share_max * static_cast<double>(b.ns);
        if (!slow) {
          due = end_stretch(s.now_ns, out);
        } else {
          if (!in_stretch_) {
            in_stretch_ = true;
            stretch_ = Stretch{};
            stretch_.first_frame = b.first.frame;
            stretch_.first_scene = b.first.scene;
            std::copy(std::begin(b.first.counters), std::end(b.first.counters), stretch_start_);
          }
          stretch_.last_frame = b.last.frame;
          stretch_.last_scene = b.last.scene;
          stretch_.frames += b.frames;
          stretch_.ns += b.ns;
          stretch_.idle_ns += b.idle_ns;
          stretch_.longest_ns = std::max(stretch_.longest_ns, b.longest_ns);
          for (int i = 0; i < kCounters; i++)
            stretch_.counters[i] = b.last.counters[i] >= stretch_start_[i] ? b.last.counters[i] - stretch_start_[i] : 0;
        }
      }
    }
  }
  prev_ = s;
  have_prev_ = true;
  if (!due) due = emit_held(s.now_ns, false, out);
  return due;
}

bool FrameRateWatch::finish(int64_t now_ns, Stretch* out) {
  bucket_ = Bucket{};  // (a part of a bucket at the end: not judged)
  have_prev_ = false;
  if (end_stretch(now_ns, out)) return true;
  return emit_held(now_ns, true, out);
}

bool FrameRateWatch::end_stretch(int64_t now_ns, Stretch* out) {
  if (!in_stretch_) return false;
  in_stretch_ = false;
  if (static_cast<double>(stretch_.ns) < rules_.min_stretch_s * 1e9) return false;
  if (held_) {  // one ended since the last line and still waits: counted into this one's line
    const double held_fps = held_stretch_.fps();
    stretch_.more = held_stretch_.more + 1;
    stretch_.more_slowest_fps = held_stretch_.more > 0 ? std::min(held_stretch_.more_slowest_fps, held_fps) : held_fps;
  }
  held_stretch_ = stretch_;
  held_ = true;
  return emit_held(now_ns, false, out);
}

bool FrameRateWatch::emit_held(int64_t now_ns, bool any_time, Stretch* out) {
  if (!held_) return false;
  if (!any_time && lined_ && static_cast<double>(now_ns - line_ns_) < rules_.line_gap_s * 1e9) return false;
  *out = held_stretch_;
  held_ = false;
  lined_ = true;
  line_ns_ = now_ns;
  return true;
}

void widen_to_aspect(std::vector<uint8_t>& rgba, int& w, int h, float aspect) {
  fit_to_aspect(rgba, w, h, aspect, 1, 1);
}

namespace {

// Narrows rows of `w` pixels to `nw` (< w): each output pixel is the average of the source span it covers (16.16).
void narrow_rgba(std::vector<uint8_t>& rgba, int& w, int h, int nw) {
  std::vector<uint8_t> out(static_cast<size_t>(nw) * h * 4);
  const int64_t step = (static_cast<int64_t>(w) << 16) / nw;  // source pixels per output pixel (> 1)
  for (int x = 0; x < nw; x++) {
    const int64_t a = static_cast<int64_t>(x) * w * 65536 / nw;
    const int64_t b = x + 1 == nw ? static_cast<int64_t>(w) << 16 : a + step;
    for (int y = 0; y < h; y++) {
      const uint8_t* row = &rgba[static_cast<size_t>(y) * w * 4];
      int64_t sum[4] = {0, 0, 0, 0};
      for (int64_t p = a; p < b;) {
        const int64_t px = p >> 16, end = std::min(b, (px + 1) << 16), weight = end - p;
        for (int c = 0; c < 4; c++) sum[c] += row[px * 4 + c] * weight;
        p = end;
      }
      uint8_t* o = &out[(static_cast<size_t>(y) * nw + x) * 4];
      for (int c = 0; c < 4; c++) o[c] = static_cast<uint8_t>(std::min<int64_t>(255, (sum[c] + (b - a) / 2) / (b - a)));
    }
  }
  rgba.swap(out);
  w = nw;
}

}  // namespace

void fit_to_aspect(std::vector<uint8_t>& rgba, int& w, int h, float aspect, int scale_x, int scale_y) {
  double width = static_cast<double>(w) * aspect / static_cast<double>(4.0f / 3.0f);
  if (scale_x != scale_y && scale_x > 0 && scale_y > 0) width = width * scale_y / scale_x;
  const int nw = static_cast<int>(std::lround(width));
  if (nw < w && nw >= 1 && h > 0) {
    narrow_rgba(rgba, w, h, nw);
    return;
  }
  if (nw <= w || w < 2 || h <= 0) return;
  std::vector<uint8_t> out(static_cast<size_t>(nw) * h * 4);
  for (int x = 0; x < nw; x++) {
    // centre of output pixel x in source pixels, minus 0.5: left source pixel and weight of the right one
    int64_t sx = ((static_cast<int64_t>(x) << 16) + (1 << 15)) * w / nw - (1 << 15);
    if (sx < 0) sx = 0;
    int x0 = static_cast<int>(sx >> 16);
    int f = static_cast<int>(sx & 0xFFFF);
    if (x0 >= w - 1) {
      x0 = w - 2;
      f = 0x10000;
    }
    for (int y = 0; y < h; y++) {
      const uint8_t* a = &rgba[(static_cast<size_t>(y) * w + x0) * 4];
      uint8_t* o = &out[(static_cast<size_t>(y) * nw + x) * 4];
      for (int c = 0; c < 4; c++) o[c] = static_cast<uint8_t>((a[c] * (0x10000 - f) + a[c + 4] * f + 0x8000) >> 16);
    }
  }
  rgba.swap(out);
  w = nw;
}

void letterbox_to_screen(std::vector<uint8_t>& rgba, int& w, int& h, float picture_aspect, float screen_aspect) {
  if (!(picture_aspect > 0.0f) || !(screen_aspect > 0.0f) || w < 1 || h < 1) return;
  // the canvas in the picture's own pixel units: as wide as the picture's height asks for (bars left and right), or as
  // tall as its width asks for (bars above and below); the picture keeps its pixels and goes in the middle
  int cw = w, ch = h;
  if (screen_aspect > picture_aspect)
    cw = static_cast<int>(std::lround(static_cast<double>(w) * screen_aspect / picture_aspect));
  else
    ch = static_cast<int>(std::lround(static_cast<double>(h) * picture_aspect / screen_aspect));
  if (cw == w && ch == h) return;
  std::vector<uint8_t> out(static_cast<size_t>(cw) * ch * 4, 0);
  for (size_t i = 3; i < out.size(); i += 4) out[i] = 255;  // black, opaque (as the window's bars)
  const int x0 = (cw - w) / 2, y0 = (ch - h) / 2;
  for (int y = 0; y < h; y++)
    std::memcpy(&out[(static_cast<size_t>(y + y0) * cw + x0) * 4], &rgba[static_cast<size_t>(y) * w * 4],
                static_cast<size_t>(w) * 4);
  rgba.swap(out);
  w = cw;
  h = ch;
}

std::vector<uint8_t> wav_bytes(const int16_t* samples, size_t frames, int channels, int rate) {
  const uint32_t data = static_cast<uint32_t>(frames * channels * 2);
  std::vector<uint8_t> out(44 + static_cast<size_t>(data));
  auto put32 = [&out](size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) out[at + i] = static_cast<uint8_t>(v >> (8 * i));
  };
  auto put16 = [&out](size_t at, uint32_t v) {
    out[at] = static_cast<uint8_t>(v);
    out[at + 1] = static_cast<uint8_t>(v >> 8);
  };
  std::memcpy(out.data(), "RIFF", 4);
  put32(4, 36 + data);
  std::memcpy(out.data() + 8, "WAVEfmt ", 8);
  put32(16, 16);
  put16(20, 1);  // PCM
  put16(22, static_cast<uint32_t>(channels));
  put32(24, static_cast<uint32_t>(rate));
  put32(28, static_cast<uint32_t>(rate * channels * 2));
  put16(32, static_cast<uint32_t>(channels * 2));
  put16(34, 16);
  std::memcpy(out.data() + 36, "data", 4);
  put32(40, data);
  for (size_t i = 0; i < frames * channels; i++) put16(44 + 2 * i, static_cast<uint16_t>(samples[i]));
  return out;
}

std::string script_words(int port, const PadInput& in) {
  static const struct {
    uint16_t bit;
    const char* name;
  } kButtons[] = {
      {PAD_BUTTON_A, "A"},   {PAD_BUTTON_B, "B"},       {PAD_BUTTON_X, "X"},       {PAD_BUTTON_Y, "Y"},
      {PAD_TRIGGER_Z, "Z"},  {PAD_TRIGGER_L, "L"},      {PAD_TRIGGER_R, "R"},      {PAD_BUTTON_START, "START"},
      {PAD_BUTTON_UP, "UP"}, {PAD_BUTTON_DOWN, "DOWN"}, {PAD_BUTTON_LEFT, "LEFT"}, {PAD_BUTTON_RIGHT, "RIGHT"},
  };
  std::string words;
  auto add = [&words, port](const std::string& w) {
    if (words.empty() && port > 0)
      words = "P" + std::to_string(port + 1) + ":";
    else if (!words.empty())
      words += ' ';
    words += w;
  };
  for (const auto& b : kButtons) {
    if (in.buttons & b.bit) add(b.name);
  }
  if (in.stick_x != 0 || in.stick_y != 0) add("stick " + std::to_string(in.stick_x) + " " + std::to_string(in.stick_y));
  if (in.cstick_x != 0 || in.cstick_y != 0) {
    add("cstick " + std::to_string(in.cstick_x) + " " + std::to_string(in.cstick_y));
  }
  // the triggers' travel where it is not what a script's L / R give (input_script.cpp: 255 with the button, else 0)
  const int implied_l = (in.buttons & PAD_TRIGGER_L) ? 255 : 0;
  const int implied_r = (in.buttons & PAD_TRIGGER_R) ? 255 : 0;
  if (in.trigger_l != implied_l || in.trigger_r != implied_r) {
    add("trig " + std::to_string(in.trigger_l) + " " + std::to_string(in.trigger_r));
  }
  if (words.empty() && port > 0) add("stick 0 0");  // "P<n>:" alone is no valid word: this releases controller n
  return words;
}

void InputHistory::record(long frame, int port, const PadInput& in) {
  if (port < 0 || port >= kPorts) return;
  if (!(in == last_[port])) {
    changes_.push_back({frame, port, in});
    last_[port] = in;
  }
  while (!changes_.empty() && changes_.front().frame <= frame - window_) {
    base_[changes_.front().port] = changes_.front().in;
    changes_.pop_front();
  }
}

std::string InputHistory::script(long now, long boot_logo_hold) const {
  const long start = std::max(0L, now - window_ + 1);
  std::string out = "# Project Zero problem report: the controllers' input of presented frames " +
                    std::to_string(start) + " .. " + std::to_string(now) +
                    " (one line per change;\n"
                    "# format: src/app/input_script.h). The frames count from the start of the session, so playing it\n"
                    "# again (ProjectZero --input) reproduces the situation only approximately.\n"
                    "# The analog L and R triggers: \"trig L R\" (0..255) where they are not what the buttons say (L / R\n"
                    "# pressed: 255, else 0).\n";
  if (boot_logo_hold >= 0) {
    const std::string n = std::to_string(boot_logo_hold);
    out += "# The session held the start-up logo " + n +
           " more retraces (its frames count them): played again, the logo is held\n"
           "# as long, so the frames meet the game at the same moments.\n";
    out += "0 !boot-logo-hold=" + n + "\n";
  }
  bool any = false;
  for (int port = 0; port < kPorts; port++) {
    if (base_[port] == PadInput{}) continue;
    if (!any) out += "# the state at the window's start\n";
    any = true;
    out += std::to_string(start) + " " + script_words(port, base_[port]) + "\n";
  }
  for (const Change& c : changes_) {
    const std::string words = script_words(c.port, c.in);
    out += std::to_string(std::max(c.frame, start)) + (words.empty() ? "" : " " + words) + "\n";
  }
  return out;
}

}  // namespace fzgx::app::diag
