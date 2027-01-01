#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace a500 {

// Host-side picture path. The chipset still writes Denise's 12-bit RGB
// (expanded to 8 bits per channel in the framebuffer). Nothing here runs
// inside Agnus or Denise.

enum class VideoPath { Rgb, Composite, Rf };
enum class CrtMask { Shadow, Slot, Grille };

// Sliders are 0..1 except where a preset comment says otherwise.
// 0 means that effect is off.
struct VideoSettings {
  VideoPath path = VideoPath::Rgb;
  // RF demodulator
  float signal = 1.f;
  float noise = 0.f;
  float ghost = 0.f;
  float tuning = 0.f;
  // Composite (MC1377 chroma path + PAL-D decoder)
  float chroma_bw = 0.55f;
  float bleed = 0.f;
  float sharpness = 1.f;
  // CRT
  float scanline = 0.f;
  float bloom = 0.f;
  float persistence = 0.f;
  float curvature = 0.f;
  float mask_strength = 0.f;
  CrtMask mask = CrtMask::Shadow;
  float convergence = 0.f;
  // Glass
  float reflection = 0.f;
  float glare = 0.f;
  // Monitor / TV knobs. 0.5 is the centre detent (no change). Applied in every
  // path, on the demodulated Y/U/V of composite and RF and on the same
  // luma/chroma split of clean RGB, before CRT geometry.
  float brightness = 0.5f;
  float contrast = 0.5f;
  float colour = 0.5f;
  // Commodore 1084 CRT monitor bezel surround (always keeps exact 4:3 outer & inner geometry).
  bool bezel = true;
};

struct BezelRect {
  int x = 0, y = 0, w = 0, h = 0;
  bool contains(int px, int py) const {
    return px >= x && px < x + w && py >= y && py < y + h;
  }
};

struct BezelLayout {
  int outer_w = 0, outer_h = 0;    // Exact 4:3 outer monitor cabinet (4*mon_k x 3*mon_k)
  int screen_x = 0, screen_y = 0;  // Inner CRT screen top-left inside outer cabinet
  int screen_w = 0, screen_h = 0;  // Exact 4:3 inner CRT phosphor aperture (4*scr_k x 3*scr_k)
  int gasket = 0;                  // Dark inner CRT bezel frame thickness
  int chamfer = 0;                 // 3D beveled plastic recess thickness
  BezelRect badge;                 // C= commodore 1084 nameplate on lower-left chin
  BezelRect input_btn;             // Interactive INPUT select button (AMIGA / RTG) on lower chin
  BezelRect flap;                  // Interactive hinged control door on lower-center/right chin
  BezelRect power_btn;             // Interactive power push-button on lower-right chin
  BezelRect power_led;             // Green power LED lens beside power button
};

BezelLayout compute_bezel_layout(int avail_w, int avail_h);

class Bezel1084 {
 public:
  // Renders the 1084 cabinet + composited CRT screen (screen_px must be layout.screen_w * layout.screen_h)
  // into out_px (layout.outer_w * layout.outer_h, 0x00RRGGBB).
  // power_led_state: 0 = off, 1 = dim green, 2 = bright green.
  // rtg_input_active: false = AMIGA native display input selected, true = RTG graphics output selected.
  // rpi_direct_active: true = PiStorm Raspberry Pi 3A+ Direct HDMI console selected.
  // pc_bridge_active: true = PC Bridgeboard CGA/VGA display output selected.
  void compose(const uint32_t* screen_px, uint32_t* out_px, const BezelLayout& layout,
               bool flap_open, int power_led_state, bool rtg_input_active = false,
               bool rtg_card_present = false, bool rpi_direct_active = false,
               bool pc_bridge_active = false);

 private:
  int cached_w_ = 0;
  int cached_h_ = 0;
  bool cached_flap_ = false;
  int cached_led_ = -1;
  bool cached_rtg_in_ = false;
  bool cached_rtg_pres_ = false;
  bool cached_rpi_in_ = false;
  bool cached_pc_in_ = false;
  std::vector<uint32_t> cached_frame_;
  std::vector<uint8_t> corner_alpha_;  // CRT glass corner rounding opacity (255 = screen, 0 = gasket)
  void rebuild_cache(const BezelLayout& L, bool flap_open, int power_led_state,
                     bool rtg_input_active, bool rtg_card_present, bool rpi_direct_active,
                     bool pc_bridge_active);
};

VideoSettings preset_clean();
VideoSettings preset_1084s();
VideoSettings preset_composite_tv();
VideoSettings preset_bad_rf();

// CPU reference pipeline used by tests and as the Windows fallback when
// Direct3D 11 is unavailable. `frame` selects the PAL subcarrier phase and
// the interlace field. Persistence is kept inside the processor.
class VideoProcessor {
 public:
  void process(const uint32_t* src, uint32_t* dst, int w, int h, int frame, const VideoSettings& s);

 private:
  std::vector<float> persist_;
  std::vector<float> y_, u_, v_, ub_, vb_, yb_;
  int persist_w_ = 0;
  int persist_h_ = 0;
};

bool save_video_settings(const std::string& path, const VideoSettings& s);
bool load_video_settings(const std::string& path, VideoSettings& s);

// Computes lossless exact 4:3 display dimensions (out_w * 3 == out_h * 4)
// enclosing raw_w x raw_h with out_w % 8 == 0 and out_h % 6 == 0.
inline void aspect_4_3_size(int raw_w, int raw_h, int& out_w, int& out_h) {
  if (raw_w <= 0 || raw_h <= 0) {
    out_w = 704;
    out_h = 528;
    return;
  }
  if (static_cast<int64_t>(raw_w) * 3 >= static_cast<int64_t>(raw_h) * 4) {
    out_w = ((raw_w + 7) / 8) * 8;
    out_h = (out_w * 3) / 4;
  } else {
    out_h = ((raw_h + 5) / 6) * 6;
    out_w = (out_h * 4) / 3;
  }
}

namespace detail {

struct BoxSpan {
  int start = 0;
  int count = 0;
  size_t offset = 0;
};

inline void build_box_spans(int src_n, int dst_n,
                            std::vector<BoxSpan>& spans,
                            std::vector<uint32_t>& weights) {
  spans.resize(static_cast<size_t>(dst_n));
  weights.clear();
  weights.reserve(static_cast<size_t>(dst_n) *
                  static_cast<size_t>((std::max)(1, (src_n + dst_n - 1) / dst_n + 2)));
  const double scale = static_cast<double>(src_n) / static_cast<double>(dst_n);
  for (int d = 0; d < dst_n; ++d) {
    const double a = static_cast<double>(d) * scale;
    const double b = static_cast<double>(d + 1) * scale;
    int i0 = std::clamp(static_cast<int>(std::floor(a)), 0, src_n - 1);
    const int i1 = std::clamp(static_cast<int>(std::ceil(b)) - 1, i0, src_n - 1);
    const double inv_len = 1024.0 / (std::max)(1e-12, b - a);
    const size_t base = weights.size();
    double cum_src = 0.0;
    uint32_t cum_q = 0;
    for (int i = i0; i <= i1; ++i) {
      const double ov = (std::min)(b, static_cast<double>(i + 1)) - (std::max)(a, static_cast<double>(i));
      if (ov > 0.0) cum_src += ov * inv_len;
      uint32_t next_q = (i == i1)
                            ? 1024u
                            : static_cast<uint32_t>(
                                  std::clamp<long>(std::lround(cum_src), static_cast<long>(cum_q), 1024L));
      weights.push_back(next_q - cum_q);
      cum_q = next_q;
    }
    int count = i1 - i0 + 1;
    int first_nz = 0;
    while (first_nz < count && weights[base + static_cast<size_t>(first_nz)] == 0u) ++first_nz;
    int last_nz = count - 1;
    while (last_nz > first_nz && weights[base + static_cast<size_t>(last_nz)] == 0u) --last_nz;
    if (first_nz > 0 || last_nz < count - 1) {
      const int new_count = last_nz - first_nz + 1;
      for (int k = 0; k < new_count; ++k) {
        weights[base + static_cast<size_t>(k)] = weights[base + static_cast<size_t>(first_nz + k)];
      }
      weights.resize(base + static_cast<size_t>(new_count));
      i0 += first_nz;
      count = new_count;
    }
    spans[static_cast<size_t>(d)] = {i0, count, base};
  }
}

inline void resample_h(const uint32_t* src, int src_w, int h, uint32_t* dst, int dst_w) {
  std::vector<BoxSpan> spans;
  std::vector<uint32_t> weights;
  build_box_spans(src_w, dst_w, spans, weights);
  for (int y = 0; y < h; ++y) {
    const uint32_t* srow = src + static_cast<size_t>(y) * static_cast<size_t>(src_w);
    uint32_t* drow = dst + static_cast<size_t>(y) * static_cast<size_t>(dst_w);
    for (int x = 0; x < dst_w; ++x) {
      const BoxSpan& sp = spans[static_cast<size_t>(x)];
      if (sp.count == 1) {
        drow[x] = srow[sp.start];
      } else if (sp.count == 2) {
        const uint32_t p0 = srow[sp.start];
        const uint32_t p1 = srow[sp.start + 1];
        const uint32_t w0 = weights[sp.offset];
        const uint32_t w1 = weights[sp.offset + 1];
        const uint32_t r = (((p0 >> 16) & 255u) * w0 + ((p1 >> 16) & 255u) * w1 + 512u) >> 10;
        const uint32_t g = (((p0 >> 8) & 255u) * w0 + ((p1 >> 8) & 255u) * w1 + 512u) >> 10;
        const uint32_t b = ((p0 & 255u) * w0 + (p1 & 255u) * w1 + 512u) >> 10;
        drow[x] = (r << 16) | (g << 8) | b;
      } else {
        uint32_t sr = 512u, sg = 512u, sb = 512u;
        const uint32_t* w = weights.data() + sp.offset;
        for (int k = 0; k < sp.count; ++k) {
          const uint32_t p = srow[sp.start + k];
          const uint32_t wk = w[k];
          sr += ((p >> 16) & 255u) * wk;
          sg += ((p >> 8) & 255u) * wk;
          sb += (p & 255u) * wk;
        }
        drow[x] = ((sr >> 10) << 16) | ((sg >> 10) << 8) | (sb >> 10);
      }
    }
  }
}

inline void resample_v(const uint32_t* src, int w, int src_h, uint32_t* dst, int dst_h) {
  std::vector<BoxSpan> spans;
  std::vector<uint32_t> weights;
  build_box_spans(src_h, dst_h, spans, weights);
  const size_t stride = static_cast<size_t>(w);
  for (int y = 0; y < dst_h; ++y) {
    const BoxSpan& sp = spans[static_cast<size_t>(y)];
    uint32_t* drow = dst + static_cast<size_t>(y) * stride;
    if (sp.count == 1) {
      std::copy_n(src + static_cast<size_t>(sp.start) * stride, stride, drow);
    } else if (sp.count == 2) {
      const uint32_t* s0 = src + static_cast<size_t>(sp.start) * stride;
      const uint32_t* s1 = s0 + stride;
      const uint32_t w0 = weights[sp.offset];
      const uint32_t w1 = weights[sp.offset + 1];
      for (int x = 0; x < w; ++x) {
        const uint32_t p0 = s0[x];
        const uint32_t p1 = s1[x];
        const uint32_t r = (((p0 >> 16) & 255u) * w0 + ((p1 >> 16) & 255u) * w1 + 512u) >> 10;
        const uint32_t g = (((p0 >> 8) & 255u) * w0 + ((p1 >> 8) & 255u) * w1 + 512u) >> 10;
        const uint32_t b = ((p0 & 255u) * w0 + (p1 & 255u) * w1 + 512u) >> 10;
        drow[x] = (r << 16) | (g << 8) | b;
      }
    } else {
      const uint32_t* wptr = weights.data() + sp.offset;
      for (int x = 0; x < w; ++x) {
        uint32_t sr = 512u, sg = 512u, sb = 512u;
        for (int k = 0; k < sp.count; ++k) {
          const uint32_t p = src[static_cast<size_t>(sp.start + k) * stride + static_cast<size_t>(x)];
          const uint32_t wk = wptr[k];
          sr += ((p >> 16) & 255u) * wk;
          sg += ((p >> 8) & 255u) * wk;
          sb += (p & 255u) * wk;
        }
        drow[x] = ((sr >> 10) << 16) | ((sg >> 10) << 8) | (sb >> 10);
      }
    }
  }
}

}  // namespace detail

// Separable pixel-coverage (area-box / sharp-bilinear) resampler on 0x00RRGGBB pixels.
// Preserves fine SHRES/HiRes columns and solid colours without dropping pixels or overflowing channels.
inline void resample_box(const uint32_t* src, int src_w, int src_h,
                         uint32_t* dst, int dst_w, int dst_h,
                         std::vector<uint32_t>* scratch = nullptr) {
  if (!src || !dst || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) return;
  if (src_w == dst_w && src_h == dst_h) {
    if (src != dst) {
      std::copy_n(src, static_cast<size_t>(src_w) * static_cast<size_t>(src_h), dst);
    }
    return;
  }
  if (src_w == dst_w) {
    detail::resample_v(src, src_w, src_h, dst, dst_h);
    return;
  }
  if (src_h == dst_h) {
    detail::resample_h(src, src_w, src_h, dst, dst_w);
    return;
  }
  std::vector<uint32_t> local_scratch;
  std::vector<uint32_t>& buf = scratch ? *scratch : local_scratch;
  if (static_cast<int64_t>(dst_w) * src_h <= static_cast<int64_t>(src_w) * dst_h) {
    buf.resize(static_cast<size_t>(dst_w) * static_cast<size_t>(src_h));
    detail::resample_h(src, src_w, src_h, buf.data(), dst_w);
    detail::resample_v(buf.data(), dst_w, src_h, dst, dst_h);
  } else {
    buf.resize(static_cast<size_t>(src_w) * static_cast<size_t>(dst_h));
    detail::resample_v(src, src_w, src_h, buf.data(), dst_h);
    detail::resample_h(buf.data(), src_w, dst_h, dst, dst_w);
  }
}

}  // namespace a500
