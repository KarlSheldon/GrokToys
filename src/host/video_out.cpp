#include "a500/video_out.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace a500 {
namespace {

constexpr float kPi = 3.14159265f;
// PAL-B/G quantities. Colour subcarrier and the 7.09 MHz hires pixel clock
// give the well-known ~0.625 cycles/pixel. Sound intercarrier is 5.5 MHz.
constexpr float kFscOverPix = 4.43361875f / 7.09379f;
constexpr float kSoundBeatOverPix = (5.5e6f - 4.43361875e6f) / 7.09379e6f;

float clampf(float v, float a, float b) { return std::max(a, std::min(b, v)); }

// Centre of each knob is 0.5. Contrast and colour are gains (1 at centre).
// Brightness is an offset on luma after that gain, the way a TV's brightness
// control shifts the black level.
void tv_knobs(float& y, float& u, float& v, const VideoSettings& s) {
  float contrast = 0.25f + clampf(s.contrast, 0.f, 1.f) * 1.5f;
  float bright = (clampf(s.brightness, 0.f, 1.f) - 0.5f) * 0.55f;
  float sat = clampf(s.colour, 0.f, 1.f) * 2.f;
  y = (y - 0.5f) * contrast + 0.5f + bright;
  u *= sat;
  v *= sat;
}

bool knobs_neutral(const VideoSettings& s) {
  return std::fabs(s.brightness - 0.5f) < 0.004f && std::fabs(s.contrast - 0.5f) < 0.004f &&
         std::fabs(s.colour - 0.5f) < 0.004f;
}

float hash01(int x, int y, int n) {
  uint32_t h = static_cast<uint32_t>(x * 374761393 + y * 668265263 + n * 1440662683);
  h = (h ^ (h >> 13)) * 1274126177u;
  h ^= h >> 16;
  return static_cast<float>(h & 0xFFFFFF) / static_cast<float>(0xFFFFFF);
}

struct Pix {
  float r, g, b;
};

Pix unpack(uint32_t p) {
  return {((p >> 16) & 255) / 255.f, ((p >> 8) & 255) / 255.f, (p & 255) / 255.f};
}

uint32_t pack(Pix p) {
  auto ch = [](float v) {
    int i = static_cast<int>(std::lround(clampf(v, 0.f, 1.f) * 255.f));
    return static_cast<uint32_t>(i);
  };
  return (ch(p.r) << 16) | (ch(p.g) << 8) | ch(p.b);
}

// Horizontal box. The MC1377 chroma filter is a bandpass in time, so the
// baseband equivalent is a low-pass along the line, not down the picture.
void blur_h(const std::vector<float>& in, std::vector<float>& out, int w, int h, int radius) {
  out.resize(in.size());
  if (radius <= 0) {
    out = in;
    return;
  }
  std::vector<float> pref(static_cast<size_t>(w) + 1);
  for (int y = 0; y < h; ++y) {
    pref[0] = 0;
    const float* row = in.data() + static_cast<size_t>(y) * w;
    for (int x = 0; x < w; ++x) pref[x + 1] = pref[x] + row[x];
    float* dst = out.data() + static_cast<size_t>(y) * w;
    for (int x = 0; x < w; ++x) {
      int a = std::max(0, x - radius);
      int b = std::min(w - 1, x + radius);
      dst[x] = (pref[b + 1] - pref[a]) / static_cast<float>(b - a + 1);
    }
  }
}

Pix sample_rgb(const std::vector<Pix>& img, int w, int h, float x, float y) {
  if (w <= 0 || h <= 0 || x < 0.f || y < 0.f || x > static_cast<float>(w - 1) ||
      y > static_cast<float>(h - 1))
    return {0, 0, 0};
  int x0 = std::min(static_cast<int>(x), w - 1);
  int y0 = std::min(static_cast<int>(y), h - 1);
  float fx = x - static_cast<float>(x0);
  float fy = y - static_cast<float>(y0);
  auto at = [&](int xx, int yy) { return img[static_cast<size_t>(yy) * w + xx]; };
  Pix a = at(x0, y0);
  Pix b = at(std::min(x0 + 1, w - 1), y0);
  Pix c = at(x0, std::min(y0 + 1, h - 1));
  Pix d = at(std::min(x0 + 1, w - 1), std::min(y0 + 1, h - 1));
  auto lerp = [](float p, float q, float t) { return p + (q - p) * t; };
  Pix o;
  o.r = lerp(lerp(a.r, b.r, fx), lerp(c.r, d.r, fx), fy);
  o.g = lerp(lerp(a.g, b.g, fx), lerp(c.g, d.g, fx), fy);
  o.b = lerp(lerp(a.b, b.b, fx), lerp(c.b, d.b, fx), fy);
  return o;
}

const char* path_name(VideoPath p) {
  if (p == VideoPath::Composite) return "composite";
  if (p == VideoPath::Rf) return "rf";
  return "rgb";
}
const char* mask_name(CrtMask m) {
  if (m == CrtMask::Slot) return "slot";
  if (m == CrtMask::Grille) return "grille";
  return "shadow";
}
VideoPath parse_path(const std::string& s) {
  if (s == "composite") return VideoPath::Composite;
  if (s == "rf") return VideoPath::Rf;
  return VideoPath::Rgb;
}
CrtMask parse_mask(const std::string& s) {
  if (s == "slot") return CrtMask::Slot;
  if (s == "grille") return CrtMask::Grille;
  return CrtMask::Shadow;
}

}  // namespace

VideoSettings preset_clean() { return {}; }

VideoSettings preset_1084s() {
  VideoSettings s;
  s.path = VideoPath::Rgb;
  s.scanline = 0.28f;
  s.bloom = 0.08f;
  s.persistence = 0.04f;
  s.curvature = 0.06f;
  s.mask = CrtMask::Slot;
  s.mask_strength = 0.22f;
  s.convergence = 0.04f;
  s.sharpness = 0.9f;
  s.glare = 0.04f;
  s.brightness = 0.52f;
  s.contrast = 0.56f;
  s.colour = 0.52f;
  return s;
}

VideoSettings preset_composite_tv() {
  VideoSettings s;
  s.path = VideoPath::Composite;
  s.chroma_bw = 0.42f;
  s.bleed = 0.38f;
  s.sharpness = 0.48f;
  s.scanline = 0.4f;
  s.bloom = 0.18f;
  s.persistence = 0.12f;
  s.curvature = 0.22f;
  s.mask = CrtMask::Slot;
  s.mask_strength = 0.28f;
  s.convergence = 0.12f;
  s.reflection = 0.1f;
  s.glare = 0.08f;
  s.brightness = 0.48f;
  s.contrast = 0.60f;
  s.colour = 0.68f;
  return s;
}

VideoSettings preset_bad_rf() {
  VideoSettings s = preset_composite_tv();
  s.path = VideoPath::Rf;
  s.signal = 0.28f;
  s.noise = 0.72f;
  s.ghost = 0.55f;
  s.tuning = 0.45f;
  s.chroma_bw = 0.25f;
  s.bleed = 0.55f;
  s.sharpness = 0.3f;
  s.mask = CrtMask::Shadow;
  s.mask_strength = 0.4f;
  s.scanline = 0.5f;
  s.brightness = 0.42f;
  s.contrast = 0.38f;
  s.colour = 0.32f;
  return s;
}

void VideoProcessor::process(const uint32_t* src, uint32_t* dst, int w, int h, int frame,
                             const VideoSettings& set) {
  const int n = w * h;
  if (n <= 0) return;
  const bool encode = set.path != VideoPath::Rgb;
  const bool rf = set.path == VideoPath::Rf;
  const bool crt = set.scanline > 0.001f || set.bloom > 0.001f || set.persistence > 0.001f ||
                   set.curvature > 0.001f || set.mask_strength > 0.001f || set.convergence > 0.001f ||
                   set.reflection > 0.001f || set.glare > 0.001f || encode || !knobs_neutral(set);
  if (!crt) {
    std::copy(src, src + n, dst);
    persist_.assign(static_cast<size_t>(n) * 3, 0.f);
    persist_w_ = w;
    persist_h_ = h;
    return;
  }

  y_.resize(static_cast<size_t>(n));
  u_.resize(static_cast<size_t>(n));
  v_.resize(static_cast<size_t>(n));
  auto& Y = y_;
  auto& U = u_;
  auto& V = v_;
  for (int i = 0; i < n; ++i) {
    Pix p = unpack(src[i]);
    // MC1377 luminance matrix (Motorola data sheet): Y = 0.30R + 0.59G + 0.11B.
    float y = 0.30f * p.r + 0.59f * p.g + 0.11f * p.b;
    float by = p.b - y;
    float ry = p.r - y;
    // PAL baseband scaling used with the encoder's R-Y / B-Y modulators (BT.470).
    Y[i] = y;
    U[i] = 0.492f * by;
    V[i] = 0.877f * ry;
  }

  const int h_scale = (w >= 1100) ? 2 : 1;
  const int scan_div = (h >= 900) ? 2 : 1;

  auto& Ub = ub_;
  auto& Vb = vb_;
  auto& Yb = yb_;
  if (encode) {
    int cr = (1 + static_cast<int>(std::lround((1.f - clampf(set.chroma_bw, 0.f, 1.f)) * 6.f))) * h_scale;
    int lr = static_cast<int>(std::lround((1.f - clampf(set.sharpness, 0.f, 1.f)) * 3.f));
    if (rf) lr += 1;
    lr *= h_scale;
    blur_h(U, Ub, w, h, cr);
    blur_h(V, Vb, w, h, cr);
    if (lr > 0) blur_h(Y, Yb, w, h, lr);
    else Yb = Y;
    // PAL line delay (the receiver's 64 µs glass delay, not a pin on the MC1377).
    // U is averaged; V is restored after the encoder's line-alternate phase.
    for (int y = h - 1; y >= 0; --y) {
      int sy = y / scan_div;
      float sign = (sy & 1) ? -1.f : 1.f;
      float prev = (sy & 1) ? 1.f : -1.f;
      for (int x = 0; x < w; ++x) {
        size_t i = static_cast<size_t>(y) * w + x;
        float u1 = Ub[i];
        float v1 = Vb[i] * sign;
        float u0 = u1;
        float v0 = v1;
        if (y >= scan_div) {
          size_t j = i - static_cast<size_t>(scan_div) * static_cast<size_t>(w);
          u0 = Ub[j];
          v0 = Vb[j] * prev;
        }
        float udec = 0.5f * (u1 + u0);
        float vdec = 0.5f * (v1 - v0) * sign;
        float fx = static_cast<float>(x) / static_cast<float>(h_scale);
        float fy = static_cast<float>(y) / static_cast<float>(scan_div);
        float phase = kPi * 2.f * (kFscOverPix * fx + 0.75f * fy + 0.05f * frame);
        float crawl = std::sin(phase);
        float quad = std::cos(phase);
        float bleed = set.bleed * 0.18f;
        Yb[i] += bleed * (udec * crawl + vdec * quad);
        Ub[i] = udec;
        Vb[i] = vdec;
      }
    }
    if (rf) {
      float sig = clampf(set.signal, 0.05f, 1.f);
      int delay = (8 + static_cast<int>(set.tuning * 10.f)) * h_scale;
      float ghost = set.ghost * 0.55f;
      float drift = (set.tuning - 0.f) * 0.35f;  // hue rotation, radians-ish
      float cs = std::cos(drift);
      float sn = std::sin(drift);
      for (int y = 0; y < h; ++y) {
        int fy = y / scan_div;
        for (int x = 0; x < w; ++x) {
          size_t i = static_cast<size_t>(y) * w + x;
          int gx = x - delay;
          float gy = 0;
          if (gx >= 0) gy = Yb[static_cast<size_t>(y) * w + gx];
          float yv = Yb[i] * (0.35f + 0.65f * sig) + ghost * gy;
          float uu = Ub[i];
          float vv = Vb[i];
          float ur = uu * cs - vv * sn;
          float vr = uu * sn + vv * cs;
          int hx = x / h_scale;
          float snow = (hash01(hx, fy, frame) - 0.5f) * set.noise * (1.15f - sig);
          float buzz = std::sin(kPi * 2.f * (kSoundBeatOverPix * static_cast<float>(hx) + 0.17f * frame));
          yv += snow + buzz * (0.04f * set.noise + 0.03f * set.tuning);
          // A little co-channel hash on the chroma.
          ur += snow * 0.25f;
          vr += snow * 0.25f;
          Yb[i] = yv;
          Ub[i] = ur * sig;
          Vb[i] = vr * sig;
        }
      }
    }
  }

  std::vector<Pix> linear(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) {
    if (!encode) {
      Pix srcp = unpack(src[i]);
      float y = 0.30f * srcp.r + 0.59f * srcp.g + 0.11f * srcp.b;
      float u = 0.492f * (srcp.b - y);
      float v = 0.877f * (srcp.r - y);
      tv_knobs(y, u, v, set);
      Pix p;
      p.r = y + v / 0.877f;
      p.b = y + u / 0.492f;
      p.g = (y - 0.30f * p.r - 0.11f * p.b) / 0.59f;
      linear[i] = p;
      continue;
    }
    float y = Yb[i];
    float u = Ub[i];
    float v = Vb[i];
    // TV brightness / contrast / colour, after demodulation and before the tube.
    tv_knobs(y, u, v, set);
    // Inverse of the matrix above. U and V are already scaled by 0.492 and 0.877.
    Pix p;
    p.r = y + v / 0.877f;
    p.b = y + u / 0.492f;
    p.g = (y - 0.30f * p.r - 0.11f * p.b) / 0.59f;
    linear[i] = p;
  }

  if (persist_.size() != static_cast<size_t>(n) * 3 || persist_w_ != w || persist_h_ != h) {
    persist_.assign(static_cast<size_t>(n) * 3, 0.f);
    persist_w_ = w;
    persist_h_ = h;
  }

  const float curve = set.curvature;
  const float conv = set.convergence * 2.2f * static_cast<float>(h_scale);
  for (int y = 0; y < h; ++y) {
    const int scan_row = y / scan_div;
    for (int x = 0; x < w; ++x) {
      float nx = (static_cast<float>(x) / std::max(1, w - 1)) * 2.f - 1.f;
      float ny = (static_cast<float>(y) / std::max(1, h - 1)) * 2.f - 1.f;
      float r2 = nx * nx + ny * ny;
      float k = curve * 0.18f;
      float sx = nx * (1.f + k * r2);
      float sy = ny * (1.f + k * r2);
      float fx = (sx * 0.5f + 0.5f) * (w - 1);
      float fy = (sy * 0.5f + 0.5f) * (h - 1);
      Pix pr = sample_rgb(linear, w, h, fx - conv, fy);
      Pix pg = sample_rgb(linear, w, h, fx, fy);
      Pix pb = sample_rgb(linear, w, h, fx + conv, fy);
      Pix p{pr.r, pg.g, pb.b};
      // Bloom: bright cores spill into this sample from a wider tap.
      if (set.bloom > 0.001f) {
        Pix wide = sample_rgb(linear, w, h, fx, fy);
        float lum = 0.30f * wide.r + 0.59f * wide.g + 0.11f * wide.b;
        float spill = std::max(0.f, lum - 0.72f) * set.bloom * 1.4f;
        p.r += spill;
        p.g += spill;
        p.b += spill;
      }
      float scan = 1.f;
      if (((scan_row + frame) & 1) != 0) scan = 1.f - 0.72f * set.scanline;
      // Interlace flicker: the other field is a few percent down.
      if ((frame & 1) != 0) scan *= 1.f - 0.06f * set.scanline;
      p.r *= scan;
      p.g *= scan;
      p.b *= scan;
      if (set.mask_strength > 0.001f) {
        int col = x / h_scale;
        int m = col % 3;
        float keep = 1.f - set.mask_strength * 0.85f;
        if (set.mask == CrtMask::Grille) {
          if (m != 0) p.r *= keep;
          if (m != 1) p.g *= keep;
          if (m != 2) p.b *= keep;
        } else if (set.mask == CrtMask::Slot) {
          int row = (scan_row / 2) % 3;
          if (row != 0) p.r *= keep;
          if (row != 1) p.g *= keep;
          if (row != 2) p.b *= keep;
        } else {
          int triad = (col + (scan_row % 2)) % 3;
          if (triad != 0) p.r *= keep;
          if (triad != 1) p.g *= keep;
          if (triad != 2) p.b *= keep;
        }
      }
      float vig = 1.f - curve * 0.35f * r2;
      p.r *= vig;
      p.g *= vig;
      p.b *= vig;
      size_t i3 = (static_cast<size_t>(y) * w + x) * 3;
      float pers = clampf(set.persistence, 0.f, 0.92f);
      p.r = p.r * (1.f - pers) + persist_[i3] * pers;
      p.g = p.g * (1.f - pers) + persist_[i3 + 1] * pers;
      p.b = p.b * (1.f - pers) + persist_[i3 + 2] * pers;
      // Glass: a broad top highlight plus a little room light in the blacks.
      float gx = nx;
      float gy = ny + 0.35f;
      float refl = std::exp(-(gx * gx * 1.6f + gy * gy * 3.5f)) * set.reflection * 0.55f;
      p.r += refl + set.glare * 0.12f;
      p.g += refl + set.glare * 0.12f;
      p.b += refl * 1.05f + set.glare * 0.14f;
      persist_[i3] = p.r;
      persist_[i3 + 1] = p.g;
      persist_[i3 + 2] = p.b;
      dst[static_cast<size_t>(y) * w + x] = pack(p);
    }
  }
}

bool save_video_settings(const std::string& path, const VideoSettings& s) {
  std::ofstream o(path, std::ios::trunc);
  if (!o) return false;
  o << "[video]\n";
  o << "path=" << path_name(s.path) << "\n";
  o << "signal=" << s.signal << "\n";
  o << "noise=" << s.noise << "\n";
  o << "ghost=" << s.ghost << "\n";
  o << "tuning=" << s.tuning << "\n";
  o << "chroma_bw=" << s.chroma_bw << "\n";
  o << "bleed=" << s.bleed << "\n";
  o << "sharpness=" << s.sharpness << "\n";
  o << "scanline=" << s.scanline << "\n";
  o << "bloom=" << s.bloom << "\n";
  o << "persistence=" << s.persistence << "\n";
  o << "curvature=" << s.curvature << "\n";
  o << "mask_strength=" << s.mask_strength << "\n";
  o << "mask=" << mask_name(s.mask) << "\n";
  o << "convergence=" << s.convergence << "\n";
  o << "reflection=" << s.reflection << "\n";
  o << "glare=" << s.glare << "\n";
  o << "brightness=" << s.brightness << "\n";
  o << "contrast=" << s.contrast << "\n";
  o << "colour=" << s.colour << "\n";
  o << "bezel=" << (s.bezel ? 1 : 0) << "\n";
  return true;
}

bool load_video_settings(const std::string& path, VideoSettings& s) {
  std::ifstream in(path);
  if (!in) return false;
  std::string line;
  auto grab = [](const std::string& v, float& dst) {
    try {
      dst = std::stof(v);
    } catch (...) {
    }
  };
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    auto eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string k = line.substr(0, eq);
    std::string v = line.substr(eq + 1);
    if (k == "path") s.path = parse_path(v);
    else if (k == "mask") s.mask = parse_mask(v);
    else if (k == "signal") grab(v, s.signal);
    else if (k == "noise") grab(v, s.noise);
    else if (k == "ghost") grab(v, s.ghost);
    else if (k == "tuning") grab(v, s.tuning);
    else if (k == "chroma_bw") grab(v, s.chroma_bw);
    else if (k == "bleed") grab(v, s.bleed);
    else if (k == "sharpness") grab(v, s.sharpness);
    else if (k == "scanline") grab(v, s.scanline);
    else if (k == "bloom") grab(v, s.bloom);
    else if (k == "persistence") grab(v, s.persistence);
    else if (k == "curvature") grab(v, s.curvature);
    else if (k == "mask_strength") grab(v, s.mask_strength);
    else if (k == "convergence") grab(v, s.convergence);
    else if (k == "reflection") grab(v, s.reflection);
    else if (k == "glare") grab(v, s.glare);
    else if (k == "brightness") grab(v, s.brightness);
    else if (k == "contrast") grab(v, s.contrast);
    else if (k == "colour") grab(v, s.colour);
    else if (k == "bezel") s.bezel = (std::stoi(v) != 0);
  }
  return true;
}

BezelLayout compute_bezel_layout(int avail_w, int avail_h) {
  BezelLayout L{};
  if (avail_w <= 0) avail_w = 4;
  if (avail_h <= 0) avail_h = 3;
  const int mon_k = (std::max)(24, (std::min)(avail_w / 4, avail_h / 3));
  L.outer_w = mon_k * 4;
  L.outer_h = mon_k * 3;
  const int scr_k = (std::max)(16, ((mon_k * 49 + 30) / 120) * 2);
  L.screen_w = scr_k * 4;
  L.screen_h = scr_k * 3;
  L.screen_x = (L.outer_w - L.screen_w) / 2;
  L.screen_y = ((L.outer_h - L.screen_h) * 36 + 50) / 100;
  L.gasket = (std::max)(3, (std::min)(L.screen_y / 3, L.outer_w / 72));
  L.chamfer = (std::max)(4, (std::min)((L.screen_y - L.gasket) / 2, L.outer_w / 56));

  const int chin_top = L.screen_y + L.screen_h + L.gasket + L.chamfer + (std::max)(2, L.outer_h / 180);
  const int chin_bot = L.outer_h - (std::max)(4, L.outer_h / 96);
  const int chin_h = (std::max)(16, chin_bot - chin_top);

  // Commodore 1084 nameplate badge on lower-left chin aligned with CRT bezel edge
  L.badge.x = (std::max)(6, L.screen_x - L.gasket);
  L.badge.h = (std::max)(12, (chin_h * 66) / 100);
  L.badge.y = chin_top + (chin_h - L.badge.h) / 2;
  L.badge.w = (std::max)(104, (L.outer_w * 24) / 100);

  // Hinged front adjustment flap centered-right in lower chin
  L.flap.x = L.screen_x + (L.screen_w * 50) / 100;
  L.flap.w = (std::max)(56, (L.screen_w * 29) / 100);
  L.flap.h = (std::max)(14, (chin_h * 84) / 100);
  L.flap.y = chin_top + (chin_h - L.flap.h) / 2;

  // Video Input Selector push-button (AMIGA / RTG) between Commodore badge and front control flap
  const int gap_pad = (std::max)(6, L.outer_w / 90);
  const int gap_x0 = L.badge.x + L.badge.w + gap_pad;
  const int gap_x1 = L.flap.x - gap_pad;
  const int avail_gap = (std::max)(44, gap_x1 - gap_x0);
  L.input_btn.w = std::clamp(avail_gap, 44, (std::max)(68, (L.outer_w * 16) / 100));
  L.input_btn.h = (std::max)(12, (chin_h * 64) / 100);
  L.input_btn.x = gap_x0 + (avail_gap - L.input_btn.w) / 2;
  L.input_btn.y = chin_top + (chin_h - L.input_btn.h) / 2;

  // Push-button power switch on lower-right chin + green LED indicator to its left
  const int right_edge = (std::min)(L.outer_w - 6, L.screen_x + L.screen_w + L.gasket);
  const int btn_s = (std::max)(12, (chin_h * 58) / 100);
  L.power_btn.x = right_edge - btn_s;
  L.power_btn.y = chin_top + (chin_h - btn_s) / 2;
  L.power_btn.w = btn_s;
  L.power_btn.h = btn_s;

  const int led_w = (std::max)(6, (btn_s * 52) / 100);
  const int led_h = (std::max)(4, (btn_s * 30) / 100);
  L.power_led.x = L.power_btn.x - led_w - (std::max)(6, btn_s / 2);
  L.power_led.y = L.power_btn.y + (btn_s - led_h) / 2;
  L.power_led.w = led_w;
  L.power_led.h = led_h;
  return L;
}

namespace {

inline uint32_t pack_rgb(int r, int g, int b) {
  r = std::clamp(r, 0, 255);
  g = std::clamp(g, 0, 255);
  b = std::clamp(b, 0, 255);
  return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

inline uint32_t blend_rgb(uint32_t bg, uint32_t fg, int alpha_255) {
  if (alpha_255 <= 0) return bg;
  if (alpha_255 >= 255) return fg;
  int inv = 255 - alpha_255;
  int r = (((bg >> 16) & 255) * inv + ((fg >> 16) & 255) * alpha_255 + 127) / 255;
  int g = (((bg >> 8) & 255) * inv + ((fg >> 8) & 255) * alpha_255 + 127) / 255;
  int b = ((bg & 255) * inv + (fg & 255) * alpha_255 + 127) / 255;
  return pack_rgb(r, g, b);
}

inline uint32_t shade_rgb(uint32_t c, int delta) {
  return pack_rgb(static_cast<int>((c >> 16) & 255) + delta,
                  static_cast<int>((c >> 8) & 255) + delta,
                  static_cast<int>(c & 255) + delta);
}

// Crisp 5x7 uppercase/lowercase glyphs for "commodore", "1084", "POWER", and knob labels.
struct TinyGlyph {
  char ch;
  uint8_t rows[7];
};

const uint8_t* find_glyph(char ch) {
  static const TinyGlyph kFont[] = {
      {'c', {0x00, 0x00, 0x0E, 0x10, 0x10, 0x10, 0x0E}},
      {'o', {0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E}},
      {'m', {0x00, 0x00, 0x1A, 0x15, 0x15, 0x11, 0x11}},
      {'d', {0x01, 0x01, 0x0D, 0x13, 0x11, 0x13, 0x0D}},
      {'r', {0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10}},
      {'e', {0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E}},
      {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}},
      {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
      {'2', {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F}},
      {'3', {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}},
      {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
      {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
      {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
      {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
      {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
      {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
      {'A', {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
      {'B', {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}},
      {'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}},
      {'D', {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}},
      {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}},
      {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
      {'G', {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}},
      {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
      {'I', {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}},
      {'J', {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}},
      {'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}},
      {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}},
      {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}},
      {'N', {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}},
      {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
      {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
      {'Q', {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}},
      {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
      {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
      {'T', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
      {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
      {'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}},
      {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11}},
      {'X', {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}},
      {'Y', {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}},
      {'Z', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}},
      {':', {0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00}},
      {'/', {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10}},
      {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
  };
  for (const auto& g : kFont) {
    if (g.ch == ch) return g.rows;
  }
  return nullptr;
}

void draw_text(uint32_t* px, int w, int h, int x0, int y0, const char* s, int scale, uint32_t color) {
  if (scale < 1) scale = 1;
  int cx = x0;
  for (const char* p = s; *p; ++p) {
    if (*p == ' ') {
      cx += 4 * scale;
      continue;
    }
    const uint8_t* rows = find_glyph(*p);
    if (rows) {
      for (int ry = 0; ry < 7; ++ry) {
        for (int rx = 0; rx < 5; ++rx) {
          if ((rows[ry] & (1 << (4 - rx))) == 0) continue;
          for (int sy = 0; sy < scale; ++sy) {
            int yy = y0 + ry * scale + sy;
            if (yy < 0 || yy >= h) continue;
            for (int sx = 0; sx < scale; ++sx) {
              int xx = cx + rx * scale + sx;
              if (xx < 0 || xx >= w) continue;
              px[static_cast<size_t>(yy) * w + xx] = color;
            }
          }
        }
      }
    }
    cx += 6 * scale;
  }
}

void fill_rect(uint32_t* px, int w, int h, int x0, int y0, int rw, int rh, uint32_t color) {
  int x1 = (std::min)(w, x0 + rw);
  int y1 = (std::min)(h, y0 + rh);
  x0 = (std::max)(0, x0);
  y0 = (std::max)(0, y0);
  for (int y = y0; y < y1; ++y) {
    uint32_t* row = px + static_cast<size_t>(y) * w;
    for (int x = x0; x < x1; ++x) row[x] = color;
  }
}

void draw_bevel_box(uint32_t* px, int w, int h, int x0, int y0, int rw, int rh,
                    uint32_t hi, uint32_t lo, int thick) {
  if (rw <= 2 || rh <= 2) return;
  for (int t = 0; t < thick; ++t) {
    fill_rect(px, w, h, x0 + t, y0 + t, rw - 2 * t, 1, hi);
    fill_rect(px, w, h, x0 + t, y0 + t, 1, rh - 2 * t, hi);
    fill_rect(px, w, h, x0 + t, y0 + rh - 1 - t, rw - 2 * t, 1, lo);
    fill_rect(px, w, h, x0 + rw - 1 - t, y0 + t, 1, rh - 2 * t, lo);
  }
}

}  // namespace

void Bezel1084::rebuild_cache(const BezelLayout& L, bool flap_open, int power_led_state,
                              bool rtg_input_active, bool rtg_card_present,
                              bool rpi_direct_active, bool pc_bridge_active) {
  const int W = L.outer_w;
  const int H = L.outer_h;
  cached_w_ = W;
  cached_h_ = H;
  cached_flap_ = flap_open;
  cached_led_ = power_led_state;
  cached_rtg_in_ = rtg_input_active;
  cached_rtg_pres_ = rtg_card_present;
  cached_rpi_in_ = rpi_direct_active;
  cached_pc_in_ = pc_bridge_active;
  cached_frame_.assign(static_cast<size_t>(W) * H, 0);

  uint32_t* px = cached_frame_.data();
  const int chin_groove_y = L.screen_y + L.screen_h + L.gasket + L.chamfer;

  // 1. Warm Commodore 1084 ABS plastic shell base gradient + subtle matte texture.
  for (int y = 0; y < H; ++y) {
    float t = static_cast<float>(y) / static_cast<float>((std::max)(1, H - 1));
    int br = static_cast<int>(205.f - t * 15.f);
    int bg = static_cast<int>(198.f - t * 14.f);
    int bb = static_cast<int>(182.f - t * 13.f);
    if (y > chin_groove_y) {
      br -= 5;
      bg -= 5;
      bb -= 5;
    }
    uint32_t* row = px + static_cast<size_t>(y) * W;
    for (int x = 0; x < W; ++x) {
      uint32_t hsh = static_cast<uint32_t>(x * 374761393u + y * 668265263u);
      hsh = (hsh ^ (hsh >> 13)) * 1274126177u;
      int g = static_cast<int>((hsh >> 24) & 3u) - 1;
      row[x] = pack_rgb(br + g, bg + g, bb + g);
    }
  }

  // Outer monitor cabinet bevel highlight / shadow + molded horizontal chin seam.
  const int outer_b = (std::max)(2, W / 260);
  draw_bevel_box(px, W, H, 0, 0, W, H, pack_rgb(225, 220, 208), pack_rgb(120, 113, 101), outer_b);
  draw_bevel_box(px, W, H, outer_b, outer_b, W - 2 * outer_b, H - 2 * outer_b,
                 pack_rgb(212, 206, 192), pack_rgb(154, 146, 134), 1);
  fill_rect(px, W, H, outer_b, chin_groove_y, W - 2 * outer_b, 1, pack_rgb(142, 135, 123));
  fill_rect(px, W, H, outer_b, chin_groove_y + 1, W - 2 * outer_b, 1, pack_rgb(216, 210, 198));

  // 2. Sculpted 4-sided 3D trapezoid CRT recess chamfers.
  const int ch_x0 = L.screen_x - L.gasket - L.chamfer;
  const int ch_y0 = L.screen_y - L.gasket - L.chamfer;
  const int ch_x1 = L.screen_x + L.screen_w + L.gasket + L.chamfer;
  const int ch_y1 = L.screen_y + L.screen_h + L.gasket + L.chamfer;
  const int gs_x0 = L.screen_x - L.gasket;
  const int gs_y0 = L.screen_y - L.gasket;
  const int gs_x1 = L.screen_x + L.screen_w + L.gasket;
  const int gs_y1 = L.screen_y + L.screen_h + L.gasket;

  for (int y = ch_y0; y < ch_y1; ++y) {
    if (y < 0 || y >= H) continue;
    for (int x = ch_x0; x < ch_x1; ++x) {
      if (x < 0 || x >= W) continue;
      if (x >= gs_x0 && x < gs_x1 && y >= gs_y0 && y < gs_y1) continue;
      // Normalized chamfer distances from the four trapezoid edges.
      float dt = static_cast<float>(y - ch_y0) / static_cast<float>(L.chamfer);
      float db = static_cast<float>(ch_y1 - 1 - y) / static_cast<float>(L.chamfer);
      float dl = static_cast<float>(x - ch_x0) / static_cast<float>(L.chamfer);
      float dr = static_cast<float>(ch_x1 - 1 - x) / static_cast<float>(L.chamfer);
      int face = 0;  // 0 top, 1 left, 2 right, 3 bottom
      float d = dt;
      if (dl < d) { d = dl; face = 1; }
      if (dr < d) { d = dr; face = 2; }
      if (db < d) { d = db; face = 3; }
      static const uint32_t kFaceCol[4] = {
          0x008A8376u,  // top downward slope in shadow
          0x00ABA496u,  // left slope
          0x009B9486u,  // right slope
          0x00DBD4C6u,  // bottom shelf catching top light
      };
      int grad = static_cast<int>((0.5f - clampf(d, 0.f, 1.f)) * 18.f);
      px[static_cast<size_t>(y) * W + x] = shade_rgb(kFaceCol[face], grad);
    }
  }
  draw_bevel_box(px, W, H, ch_x0, ch_y0, ch_x1 - ch_x0, ch_y1 - ch_y0,
                 pack_rgb(138, 131, 120), pack_rgb(220, 214, 202), 1);

  // 3. Dark anthracite CRT inner bezel / tube surround + corner shadow mask.
  for (int y = gs_y0; y < gs_y1; ++y) {
    if (y < 0 || y >= H) continue;
    int dy = (std::min)(y - gs_y0, gs_y1 - 1 - y);
    for (int x = gs_x0; x < gs_x1; ++x) {
      if (x < 0 || x >= W) continue;
      int dx = (std::min)(x - gs_x0, gs_x1 - 1 - x);
      int d = (std::min)(dx, dy);
      int v = 24 + (std::min)(18, d * 2);
      px[static_cast<size_t>(y) * W + x] = pack_rgb(v, v + 1, v + 4);
    }
  }
  draw_bevel_box(px, W, H, gs_x0, gs_y0, gs_x1 - gs_x0, gs_y1 - gs_y0,
                 pack_rgb(64, 65, 70), pack_rgb(12, 12, 14), 1);
  // Dark glass shadow rim tightly hugging the CRT phosphor window.
  draw_bevel_box(px, W, H, L.screen_x - 2, L.screen_y - 2, L.screen_w + 4, L.screen_h + 4,
                 pack_rgb(10, 10, 12), pack_rgb(28, 29, 33), 2);

  // Build rounded-CRT corner alpha table once per size so the tube corners look gently curved.
  const int cr = std::clamp((std::min)(L.screen_w, L.screen_h) / 48, 3, 9);
  corner_alpha_.assign(static_cast<size_t>(L.screen_w) * L.screen_h, 255);
  for (int cy = 0; cy < cr; ++cy) {
    for (int cx = 0; cx < cr; ++cx) {
      float dx = static_cast<float>(cr - cx) - 0.5f;
      float dy = static_cast<float>(cr - cy) - 0.5f;
      float dist = std::sqrt(dx * dx + dy * dy);
      float a = clampf(static_cast<float>(cr) + 0.5f - dist, 0.f, 1.f);
      uint8_t av = static_cast<uint8_t>(std::lround(a * 255.f));
      const int xs[2] = {cx, L.screen_w - 1 - cx};
      const int ys[2] = {cy, L.screen_h - 1 - cy};
      for (int py : ys) {
        for (int pxx : xs) {
          corner_alpha_[static_cast<size_t>(py) * L.screen_w + pxx] = av;
        }
      }
    }
  }

  // 4. Lower-left Commodore "C= commodore 1084" anodized badge plaque.
  {
    const BezelRect& B = L.badge;
    const uint32_t plaque_dark = pack_rgb(44, 42, 40);
    const uint32_t silver_pad = pack_rgb(168, 166, 160);
    fill_rect(px, W, H, B.x, B.y, B.w, B.h, plaque_dark);
    draw_bevel_box(px, W, H, B.x, B.y, B.w, B.h, pack_rgb(92, 87, 79), pack_rgb(225, 220, 208), 1);

    // Metallic brushed silver "1084" badge plate on right ~30% of plaque.
    int mod_w = (B.w * 30) / 100;
    int mod_x = B.x + B.w - mod_w - 2;
    fill_rect(px, W, H, mod_x, B.y + 2, mod_w, B.h - 4, silver_pad);
    draw_bevel_box(px, W, H, mod_x, B.y + 2, mod_w, B.h - 4,
                   pack_rgb(205, 203, 198), pack_rgb(104, 102, 98), 1);

    // Authentic Commodore "C=" Chickenlips logo (blue 'C', upper blue flag, lower red flag).
    const int logo_s = (std::max)(8, (B.h * 58) / 100);
    const int lx0 = B.x + (std::max)(4, B.h / 4);
    const int ly0 = B.y + (B.h - logo_s) / 2;
    const float rad_out = static_cast<float>(logo_s) * 0.48f;
    const float rad_in = static_cast<float>(logo_s) * 0.25f;
    const float c_cx = static_cast<float>(lx0) + rad_out + 1.f;
    const float c_cy = static_cast<float>(ly0) + static_cast<float>(logo_s) * 0.5f;
    const uint32_t c_blue = pack_rgb(30, 92, 184);
    const uint32_t c_red = pack_rgb(214, 42, 42);
    for (int py = ly0 - 1; py <= ly0 + logo_s + 1; ++py) {
      if (py < 0 || py >= H) continue;
      for (int pxx = lx0 - 1; pxx <= lx0 + logo_s + (logo_s / 2); ++pxx) {
        if (pxx < 0 || pxx >= W) continue;
        float dx = static_cast<float>(pxx) - c_cx;
        float dy = static_cast<float>(py) - c_cy;
        float r = std::sqrt(dx * dx + dy * dy);
        // 'C' ring open on the right wedge
        if (r <= rad_out && r >= rad_in && (dx < rad_out * 0.36f || std::fabs(dy) > rad_out * 0.28f)) {
          px[static_cast<size_t>(py) * W + pxx] = c_blue;
        }
        // Two pennant bars extending right out of the 'C' gap
        float gap = rad_out * 0.10f;
        float bar_x0 = c_cx + rad_out * 0.34f;
        float bar_x1 = c_cx + static_cast<float>(logo_s) * 0.88f;
        if (static_cast<float>(pxx) >= bar_x0 && static_cast<float>(pxx) <= bar_x1) {
          float skew = (static_cast<float>(pxx) - bar_x0) * 0.25f;
          if (dy < -gap && dy > -rad_out * 0.68f + skew) {
            px[static_cast<size_t>(py) * W + pxx] = c_blue;
          } else if (dy > gap && dy < rad_out * 0.68f - skew) {
            px[static_cast<size_t>(py) * W + pxx] = c_red;
          }
        }
      }
    }

    int text_sc = (std::max)(1, B.h / 18);
    int tx = lx0 + logo_s + (logo_s * 55) / 100;
    int ty = B.y + (B.h - 7 * text_sc) / 2;
    draw_text(px, W, H, tx, ty, "commodore", text_sc, pack_rgb(232, 228, 218));
    int num_sc = (std::max)(1, B.h / 16);
    int num_w = (4 * 6 - 1) * num_sc;
    int nx = mod_x + (mod_w - num_w) / 2;
    int ny = B.y + (B.h - 7 * num_sc) / 2;
    draw_text(px, W, H, nx, ny, "1084", num_sc, pack_rgb(38, 38, 40));
  }

  // 5. Lower-center/right hinged control panel door (clicks toggle Display Effects).
  {
    const BezelRect& F = L.flap;
    draw_bevel_box(px, W, H, F.x - 1, F.y - 1, F.w + 2, F.h + 2,
                   pack_rgb(118, 112, 102), pack_rgb(225, 220, 208), 1);
    if (!flap_open) {
      fill_rect(px, W, H, F.x, F.y, F.w, F.h, pack_rgb(186, 179, 165));
      draw_bevel_box(px, W, H, F.x, F.y, F.w, F.h, pack_rgb(214, 208, 195), pack_rgb(132, 126, 114), 1);
      // Finger-pull recess notch near top center of closed door.
      int notch_w = (std::max)(16, F.w / 4);
      fill_rect(px, W, H, F.x + (F.w - notch_w) / 2, F.y + 2, notch_w, (std::max)(2, F.h / 7),
                pack_rgb(122, 116, 106));
      fill_rect(px, W, H, F.x + 8, F.y + (F.h * 56) / 100, F.w - 16, 1, pack_rgb(162, 155, 142));
      fill_rect(px, W, H, F.x + 8, F.y + (F.h * 56) / 100 + 1, F.w - 16, 1, pack_rgb(206, 200, 187));
    } else {
      // Open compartment revealing 6 miniature CRT potentiometers (BRT, CNT, COL, TINT, H.P, V.S).
      fill_rect(px, W, H, F.x, F.y, F.w, F.h, pack_rgb(30, 31, 34));
      draw_bevel_box(px, W, H, F.x, F.y, F.w, F.h, pack_rgb(14, 14, 16), pack_rgb(66, 66, 70), 2);
      static const char* kKnobLabs[6] = {"B", "C", "S", "T", "H", "V"};
      const int kr = std::clamp(F.h / 5, 3, 7);
      for (int i = 0; i < 6; ++i) {
        int kx = F.x + ((i * 2 + 1) * F.w) / 12;
        int ky = F.y + (F.h * 46) / 100;
        for (int dy = -kr; dy <= kr; ++dy) {
          for (int dx = -kr; dx <= kr; ++dx) {
            if (dx * dx + dy * dy > kr * kr) continue;
            int gx = kx + dx, gy = ky + dy;
            if (gx >= 0 && gx < W && gy >= 0 && gy < H) {
              uint32_t kcol = (dx * dx + dy * dy > (kr - 1) * (kr - 1))
                                  ? pack_rgb(20, 20, 22)
                                  : ((i & 1) ? pack_rgb(84, 110, 88) : pack_rgb(122, 120, 114));
              px[static_cast<size_t>(gy) * W + gx] = kcol;
            }
          }
        }
        // Screwdriver slot line
        fill_rect(px, W, H, kx - 1, ky - kr + 2, 2, kr, pack_rgb(218, 214, 200));
        if (F.h >= 22) {
          draw_text(px, W, H, kx - 2, F.y + 2, kKnobLabs[i], 1, pack_rgb(168, 164, 152));
        }
      }
      // Dropped plastic lip at bottom of open bay.
      fill_rect(px, W, H, F.x, F.y + F.h - (std::max)(3, F.h / 7), F.w, (std::max)(3, F.h / 7),
                pack_rgb(174, 168, 154));
    }
  }

  // 5B. Lower-chin Monitor Video Input Select push-button (switches between AMIGA and RTG video output).
  {
    const BezelRect& IB = L.input_btn;
    if (IB.w >= 28 && IB.h >= 10) {
      // Recessed bezel well
      fill_rect(px, W, H, IB.x - 2, IB.y - 2, IB.w + 4, IB.h + 4, pack_rgb(122, 115, 104));
      draw_bevel_box(px, W, H, IB.x - 2, IB.y - 2, IB.w + 4, IB.h + 4,
                     pack_rgb(98, 92, 83), pack_rgb(222, 216, 204), 1);

      // Tactile 1084 push-button cap
      const uint32_t cap_bg = rtg_input_active ? pack_rgb(162, 156, 144) : pack_rgb(188, 181, 167);
      fill_rect(px, W, H, IB.x, IB.y, IB.w, IB.h, cap_bg);
      const bool alt_in = rtg_input_active || rpi_direct_active || pc_bridge_active;
      draw_bevel_box(px, W, H, IB.x, IB.y, IB.w, IB.h,
                     alt_in ? pack_rgb(112, 106, 96) : pack_rgb(222, 216, 204),
                     alt_in ? pack_rgb(212, 206, 194) : pack_rgb(118, 112, 100),
                     1);

      // Silk-screened "INPUT" legend above the button when chin height permits
      if (L.outer_w >= 600 && IB.y > chin_groove_y + 7) {
        int lx = IB.x + (IB.w - 29) / 2;
        draw_text(px, W, H, lx, IB.y - 8, "INPUT", 1, pack_rgb(86, 80, 72));
      }

      // Status indicator window inside button: AMIGA (green), RTG (cyan), RPI3 (pink), or PC (amber)
      const int in_pad = (std::max)(2, IB.h / 6);
      const int win_x = IB.x + in_pad;
      const int win_y = IB.y + in_pad;
      const int win_w = (std::max)(20, IB.w - 2 * in_pad);
      const int win_h = (std::max)(6, IB.h - 2 * in_pad);
      fill_rect(px, W, H, win_x, win_y, win_w, win_h, pack_rgb(32, 33, 36));
      draw_bevel_box(px, W, H, win_x, win_y, win_w, win_h,
                     pack_rgb(18, 18, 20), pack_rgb(76, 74, 70), 1);

      // Left / Right indicator LEDs + active mode label ("AMIGA", "RTG", "RPI3", or "PC")
      const int led_s = std::clamp(win_h - 4, 3, 6);
      const int led_y = win_y + (win_h - led_s) / 2;
      const uint32_t amiga_led = !alt_in ? pack_rgb(72, 244, 96) : pack_rgb(24, 52, 28);
      const uint32_t rtg_led   = pc_bridge_active  ? pack_rgb(255, 192, 48)
                               : (rpi_direct_active ? pack_rgb(240, 68, 148)
                               : (rtg_input_active  ? pack_rgb(48, 224, 255)
                               : (rtg_card_present  ? pack_rgb(130, 96, 28) : pack_rgb(38, 42, 46))));
      fill_rect(px, W, H, win_x + 3, led_y, led_s, led_s, amiga_led);
      fill_rect(px, W, H, win_x + win_w - 3 - led_s, led_y, led_s, led_s, rtg_led);

      if (win_h >= 7) {
        const char* mode_str = pc_bridge_active ? "PC" : (rpi_direct_active ? "RPI3" : (rtg_input_active ? "RTG" : "AMIGA"));
        const int str_len = pc_bridge_active ? 2 : (rpi_direct_active ? 4 : (rtg_input_active ? 3 : 5));
        const int str_px = str_len * 6 - 1;
        const int tx = win_x + (win_w - str_px) / 2;
        const int ty = win_y + (win_h - 7) / 2;
        const uint32_t txt_col = pc_bridge_active  ? pack_rgb(255, 206, 84)
                               : (rpi_direct_active ? pack_rgb(255, 110, 175)
                               : (rtg_input_active  ? pack_rgb(130, 240, 255)
                                                    : pack_rgb(140, 248, 152)));
        draw_text(px, W, H, tx, ty, mode_str, 1, txt_col);
      }
    }
  }

  // 6. Lower-right Power push-button and diffused green Power LED.
  {
    const BezelRect& P = L.power_btn;
    const bool p_on = power_led_state > 0;
    fill_rect(px, W, H, P.x - 2, P.y - 2, P.w + 4, P.h + 4, pack_rgb(128, 121, 110));
    fill_rect(px, W, H, P.x, P.y, P.w, P.h, p_on ? pack_rgb(164, 157, 144) : pack_rgb(194, 187, 173));
    draw_bevel_box(px, W, H, P.x, P.y, P.w, P.h,
                   p_on ? pack_rgb(108, 102, 92) : pack_rgb(226, 220, 208),
                   p_on ? pack_rgb(210, 204, 192) : pack_rgb(112, 106, 96),
                   (std::max)(1, P.w / 10));
    if (L.outer_w >= 600 && P.y > chin_groove_y + 7) {
      int lx = P.x + (P.w - 29) / 2;
      draw_text(px, W, H, lx, P.y - 8, "POWER", 1, pack_rgb(86, 80, 72));
    }

    const BezelRect& E = L.power_led;
    // Soft green optical glow around active power LED
    if (power_led_state > 0) {
      const float halo_r = static_cast<float>((std::max)(E.w, E.h)) * 1.4f;
      const float ex = static_cast<float>(E.x) + static_cast<float>(E.w) * 0.5f;
      const float ey = static_cast<float>(E.y) + static_cast<float>(E.h) * 0.5f;
      const int strength = (power_led_state >= 2) ? 95 : 40;
      const int x0 = (std::max)(0, static_cast<int>(ex - halo_r));
      const int x1 = (std::min)(W - 1, static_cast<int>(ex + halo_r));
      const int y0 = (std::max)(0, static_cast<int>(ey - halo_r));
      const int y1 = (std::min)(H - 1, static_cast<int>(ey + halo_r));
      for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
          float dx = static_cast<float>(x) - ex;
          float dy = static_cast<float>(y) - ey;
          float d = std::sqrt(dx * dx + dy * dy);
          if (d >= halo_r) continue;
          float f = (1.f - d / halo_r);
          int a = static_cast<int>(f * f * static_cast<float>(strength));
          px[static_cast<size_t>(y) * W + x] =
              blend_rgb(px[static_cast<size_t>(y) * W + x], pack_rgb(54, 240, 82), a);
        }
      }
    }
    draw_bevel_box(px, W, H, E.x - 1, E.y - 1, E.w + 2, E.h + 2,
                   pack_rgb(24, 26, 24), pack_rgb(138, 132, 120), 1);
    const uint32_t led_col = (power_led_state >= 2) ? pack_rgb(76, 250, 96)
                           : (power_led_state == 1) ? pack_rgb(38, 148, 52)
                                                    : pack_rgb(26, 46, 28);
    fill_rect(px, W, H, E.x, E.y, E.w, E.h, led_col);
    if (power_led_state > 0 && E.w >= 6 && E.h >= 4) {
      fill_rect(px, W, H, E.x + 1, E.y + 1, E.w / 2, 1,
                power_led_state >= 2 ? pack_rgb(210, 255, 212) : pack_rgb(100, 210, 115));
    }
  }
}

void Bezel1084::compose(const uint32_t* screen_px, uint32_t* out_px, const BezelLayout& L,
                        bool flap_open, int power_led_state, bool rtg_input_active,
                        bool rtg_card_present, bool rpi_direct_active, bool pc_bridge_active) {
  if (!out_px || L.outer_w <= 0 || L.outer_h <= 0) return;
  if (cached_w_ != L.outer_w || cached_h_ != L.outer_h ||
      cached_flap_ != flap_open || cached_led_ != power_led_state ||
      cached_rtg_in_ != rtg_input_active || cached_rtg_pres_ != rtg_card_present ||
      cached_rpi_in_ != rpi_direct_active || cached_pc_in_ != pc_bridge_active ||
      cached_frame_.size() != static_cast<size_t>(L.outer_w) * L.outer_h) {
    rebuild_cache(L, flap_open, power_led_state, rtg_input_active, rtg_card_present,
                  rpi_direct_active, pc_bridge_active);
  }
  std::copy(cached_frame_.begin(), cached_frame_.end(), out_px);
  if (!screen_px) return;
  const uint32_t corner_gasket = pack_rgb(14, 15, 18);
  for (int sy = 0; sy < L.screen_h; ++sy) {
    const int dy = L.screen_y + sy;
    if (dy < 0 || dy >= L.outer_h) continue;
    const uint32_t* srow = screen_px + static_cast<size_t>(sy) * L.screen_w;
    uint32_t* drow = out_px + static_cast<size_t>(dy) * L.outer_w + L.screen_x;
    const uint8_t* arow = corner_alpha_.data() + static_cast<size_t>(sy) * L.screen_w;
    for (int sx = 0; sx < L.screen_w; ++sx) {
      const uint8_t a = arow[sx];
      if (a == 255) {
        drow[sx] = srow[sx];
      } else {
        drow[sx] = blend_rgb(corner_gasket, srow[sx], a);
      }
    }
  }
}

}  // namespace a500
