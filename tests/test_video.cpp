#include "a500/png.hpp"
#include "a500/video_out.hpp"
#ifdef _WIN32
#include "../src/frontend/video_d3d11.hpp"
#endif

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failed = 0;

void expect(bool cond, const char* msg) {
  if (!cond) {
    std::cerr << "FAIL " << msg << "\n";
    ++g_failed;
  }
}

uint32_t rgb(int r, int g, int b) {
  return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
}

double mean_abs(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
  double s = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    int ar = (a[i] >> 16) & 255, ag = (a[i] >> 8) & 255, ab = a[i] & 255;
    int br = (b[i] >> 16) & 255, bg = (b[i] >> 8) & 255, bb = b[i] & 255;
    s += std::abs(ar - br) + std::abs(ag - bg) + std::abs(ab - bb);
  }
  return s / static_cast<double>(a.size() * 3);
}

bool write_frame(const std::string& path, const std::vector<uint32_t>& px, int w, int h) {
  std::vector<uint8_t> rgb(static_cast<size_t>(w * h * 3));
  for (int i = 0; i < w * h; ++i) {
    rgb[i * 3] = static_cast<uint8_t>(px[i] >> 16);
    rgb[i * 3 + 1] = static_cast<uint8_t>(px[i] >> 8);
    rgb[i * 3 + 2] = static_cast<uint8_t>(px[i]);
  }
  return a500::write_png(path, rgb.data(), w, h);
}

}  // namespace

int main() {
  constexpr int W = 640;
  constexpr int H = 312;
  std::vector<uint32_t> src(static_cast<size_t>(W * H));
  const uint32_t bars[8] = {rgb(255, 255, 255), rgb(255, 255, 0), rgb(0, 255, 255), rgb(0, 255, 0),
                            rgb(255, 0, 255),   rgb(255, 0, 0),   rgb(0, 0, 255),   rgb(0, 0, 0)};
  for (int y = 0; y < H; ++y) {
    for (int x = 0; x < W; ++x) {
      uint32_t c = bars[(x * 8) / W];
      if (y > H * 3 / 4) {
        // One-pixel colour stripes: this is what a 1.3 MHz chroma filter smears.
        int k = x & 1;
        c = k ? rgb(255, 0, 0) : rgb(0, 255, 0);
      } else if (y > H / 2 && x > W / 3 && x < W / 3 + 40) {
        c = rgb(255, 255, 255);
      }
      src[static_cast<size_t>(y) * W + x] = c;
    }
  }

  std::filesystem::create_directories("/opt/cursor/artifacts");
  expect(write_frame("/opt/cursor/artifacts/a520_before.png", src, W, H), "write source png");

  a500::VideoProcessor proc;
  std::vector<uint32_t> dst(src.size());

  proc.process(src.data(), dst.data(), W, H, 0, a500::preset_clean());
  expect(dst == src, "clean RGB is a copy of Denise's framebuffer");

  a500::VideoSettings comp = a500::preset_composite_tv();
  proc.process(src.data(), dst.data(), W, H, 1, comp);
  double d_comp = mean_abs(src, dst);
  std::cout << "composite mean abs " << d_comp << "\n";
  expect(d_comp > 4.0, "composite encoder moves the colour bars");
  expect(write_frame("/opt/cursor/artifacts/a520_composite.png", dst, W, H), "write composite png");

  a500::VideoSettings rf = a500::preset_bad_rf();
  std::vector<uint32_t> rfpx(src.size());
  proc.process(src.data(), rfpx.data(), W, H, 2, rf);
  double d_rf = mean_abs(src, rfpx);
  double d_between = mean_abs(dst, rfpx);
  std::cout << "rf mean abs " << d_rf << " vs composite " << d_between << "\n";
  expect(d_rf > 4.0, "RF path moves the picture");
  expect(d_between > 1.0, "RF noise and ghosting differ from composite");
  expect(write_frame("/opt/cursor/artifacts/a520_rf.png", rfpx, W, H), "write rf png");

  a500::VideoSettings grille = a500::preset_1084s();
  grille.mask = a500::CrtMask::Grille;
  grille.mask_strength = 0.75f;
  grille.scanline = 0.35f;
  grille.curvature = 0.12f;
  std::vector<uint32_t> gpx(src.size());
  proc.process(src.data(), gpx.data(), W, H, 0, grille);
  expect(mean_abs(src, gpx) > 2.0, "aperture grille changes a white field");
  bool split = false;
  for (int x = W / 3 + 4; x < W / 3 + 30 && !split; ++x) {
    uint32_t p = gpx[static_cast<size_t>(H / 2 + 10) * W + x];
    int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
    if (r != g || g != b) split = true;
  }
  expect(split, "grille mask separates RGB on white");
  expect(write_frame("/opt/cursor/artifacts/crt_grille.png", gpx, W, H), "write grille png");

  // Picture knobs. Neutral is the centre detent. Colour is applied on the
  // demodulated chroma, so turning it down pulls a red bar toward gray.
  {
    std::vector<uint32_t> chip(4);
    chip[0] = rgb(128, 128, 128);
    chip[1] = rgb(220, 40, 40);
    chip[2] = rgb(40, 40, 220);
    chip[3] = rgb(40, 180, 40);
    std::vector<uint32_t> neutral(4), bright(4), grey(4), vivid(4);
    a500::VideoSettings kn = a500::preset_clean();
    proc.process(chip.data(), neutral.data(), 2, 2, 0, kn);
    expect(neutral == chip, "centre detent leaves RGB unchanged");
    kn.brightness = 1.f;
    proc.process(chip.data(), bright.data(), 2, 2, 0, kn);
    int g0 = (neutral[0] >> 16) & 255;
    int g1 = (bright[0] >> 16) & 255;
    expect(g1 > g0 + 20, "brightness raised a mid gray");
    std::vector<uint32_t> reds(8, rgb(220, 40, 40));
    std::vector<uint32_t> grey_row(8), vivid_row(8);
    kn = a500::preset_clean();
    kn.path = a500::VideoPath::Composite;
    kn.chroma_bw = 1.f;
    kn.sharpness = 1.f;
    kn.bleed = 0.f;
    kn.colour = 0.f;
    proc.process(reds.data(), grey_row.data(), 8, 1, 0, kn);
    kn.colour = 1.f;
    proc.process(reds.data(), vivid_row.data(), 8, 1, 0, kn);
    grey[1] = grey_row[4];
    vivid[1] = vivid_row[4];
    auto chroma = [](uint32_t p) {
      int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
      return std::abs(r - g) + std::abs(r - b);
    };
    expect(chroma(vivid[1]) > chroma(grey[1]) + 30, "colour knob restores chroma after demodulation");
    expect(write_frame("/opt/cursor/artifacts/picture_before.png", src, W, H), "write knob before");
    a500::VideoSettings shown = a500::preset_composite_tv();
    shown.brightness = 0.62f;
    shown.contrast = 0.78f;
    shown.colour = 0.88f;
    std::vector<uint32_t> knobbed(src.size());
    proc.process(src.data(), knobbed.data(), W, H, 1, shown);
    expect(mean_abs(src, knobbed) > 4.0, "knobs move the composite picture");
    expect(write_frame("/opt/cursor/artifacts/picture_knobs.png", knobbed, W, H), "write knob after");
  }

  std::string ini = (std::filesystem::temp_directory_path() / "a500-video.ini").string();
  expect(a500::save_video_settings(ini, rf), "save video ini");
  a500::VideoSettings loaded;
  expect(a500::load_video_settings(ini, loaded), "load video ini");
  expect(loaded.path == a500::VideoPath::Rf, "ini keeps RF path");
  expect(std::fabs(loaded.noise - rf.noise) < 0.01f, "ini keeps noise");
  expect(std::fabs(loaded.brightness - rf.brightness) < 0.01f, "ini keeps brightness");
  expect(std::fabs(loaded.contrast - rf.contrast) < 0.01f, "ini keeps contrast");
  expect(std::fabs(loaded.colour - rf.colour) < 0.01f, "ini keeps colour");
  expect(loaded.mask == a500::CrtMask::Shadow, "ini keeps shadow mask");
  expect(loaded.bezel == true, "ini defaults bezel to true");
  rf.bezel = false;
  expect(a500::save_video_settings(ini, rf), "save video ini with bezel off");
  loaded.bezel = true;
  expect(a500::load_video_settings(ini, loaded), "load video ini with bezel off");
  expect(loaded.bezel == false, "ini restores bezel=0");

  // Exact 4:3 aspect-ratio geometry and box resampler invariants
  {
    struct Case { int rw, rh, ew, eh; };
    const Case cases[] = {
        {704, 292, 704, 528},
        {704, 242, 704, 528},
        {704, 584, 784, 588},
        {1408, 292, 1408, 1056},
        {1408, 584, 1408, 1056},
        {736, 496, 736, 552},
        {736, 992, 1328, 996},
        {640, 312, 640, 480},
    };
    for (const auto& c : cases) {
      int aw = 0, ah = 0;
      a500::aspect_4_3_size(c.rw, c.rh, aw, ah);
      expect(aw == c.ew && ah == c.eh && aw * 3 == ah * 4,
             "aspect_4_3_size produces exact 4:3 lossless dimensions");
    }

    // Identity 704x528 -> 704x528
    std::vector<uint32_t> id_src(704 * 528), id_dst(704 * 528, 0), scratch;
    for (size_t i = 0; i < id_src.size(); ++i) {
      id_src[i] = static_cast<uint32_t>(i * 2654435761u) & 0x00FFFFFFu;
    }
    a500::resample_box(id_src.data(), 704, 528, id_dst.data(), 704, 528, &scratch);
    expect(id_dst == id_src, "resample_box identity copy is exact");

    // Constant color unity preservation across aspect mappings
    const uint32_t kSolid = 0x003A7BC9u;
    const int unity[][4] = {{704, 292, 704, 528}, {704, 584, 784, 588}, {1408, 292, 960, 720}};
    for (const auto& u : unity) {
      std::vector<uint32_t> s(static_cast<size_t>(u[0]) * u[1], kSolid);
      std::vector<uint32_t> d(static_cast<size_t>(u[2]) * u[3], 0);
      a500::resample_box(s.data(), u[0], u[1], d.data(), u[2], u[3], &scratch);
      bool all_exact = true;
      for (uint32_t px : d) {
        if (px != kSolid) { all_exact = false; break; }
      }
      expect(all_exact, "resample_box preserves constant solid color");
    }

    // 1px SHRES vertical stripes (1408x292) retain every stripe when downsampled to 4:3 presets
    std::vector<uint32_t> stripes(1408 * 292);
    for (int y = 0; y < 292; ++y) {
      for (int x = 0; x < 1408; ++x) {
        stripes[static_cast<size_t>(y) * 1408 + x] = (x & 1) ? 0x00FFFFFFu : 0x00000000u;
      }
    }
    const int shres_targets[][2] = {{640, 480}, {800, 600}, {960, 720}};
    for (const auto& t : shres_targets) {
      std::vector<uint32_t> out_s(static_cast<size_t>(t[0]) * t[1], 0);
      a500::resample_box(stripes.data(), 1408, 292, out_s.data(), t[0], t[1], &scratch);
      bool no_dropped_col = true;
      const uint32_t* mid_row = out_s.data() + static_cast<size_t>(t[1] / 2) * t[0];
      for (int x = 0; x < t[0]; ++x) {
        if ((mid_row[x] & 0x00FFFFFFu) == 0) { no_dropped_col = false; break; }
      }
      expect(no_dropped_col, "resample_box preserves 1px SHRES vertical stripes");
    }
  }

  // Multi-resolution processing (4:3 PAL HiRes, Laced, SHRES Laced, Productivity)
  {
    const int sizes[][2] = {{704, 528}, {784, 588}, {1408, 1056}, {736, 552}};
    a500::VideoSettings ag = a500::preset_1084s();
    ag.mask = a500::CrtMask::Grille;
    const a500::VideoSettings modes[] = {
        a500::preset_clean(),
        a500::preset_composite_tv(),
        a500::preset_bad_rf(),
        ag,
    };
    a500::VideoProcessor mproc;
    for (const auto& sz : sizes) {
      int rw = sz[0], rh = sz[1];
      std::vector<uint32_t> img(static_cast<size_t>(rw) * rh, rgb(12, 34, 56));
      for (int y = 0; y < rh; ++y) {
        for (int x = 0; x < rw; ++x) {
          img[static_cast<size_t>(y) * rw + x] =
              ((x ^ y) & 1) ? rgb(220, 180, 60) : rgb(40, 80, 200);
        }
      }
      std::vector<uint32_t> out(img.size());
      for (int mi = 0; mi < 4; ++mi) {
        std::fill(out.begin(), out.end(), 0u);
        mproc.process(img.data(), out.data(), rw, rh, mi, modes[mi]);
        bool any_nonzero = false;
        for (size_t i = 0; i < out.size(); ++i) {
          if ((out[i] & 0xFFFFFFu) != 0) { any_nonzero = true; break; }
        }
        expect(any_nonzero, "multi-res video processor renders non-zero pixels");
      }
    }
  }

  // Commodore 1084 Bezel 4:3 outer & inner geometry, compositing, flap & power LED states
  {
    const int presets[][2] = {
        {640, 480}, {800, 600}, {960, 720}, {1024, 768}, {1280, 960}, {1440, 1080}, {750, 500}};
    for (const auto& p : presets) {
      a500::BezelLayout L = a500::compute_bezel_layout(p[0], p[1]);
      expect(L.outer_w * 3 == L.outer_h * 4, "1084 outer cabinet is exact 4:3");
      expect(L.screen_w * 3 == L.screen_h * 4, "1084 inner CRT screen is exact 4:3");
      expect(L.screen_x >= 0 && L.screen_y >= 0 &&
                 L.screen_x + L.screen_w <= L.outer_w &&
                 L.screen_y + L.screen_h <= L.outer_h,
             "1084 CRT aperture fits inside outer bezel");
      expect(L.flap.y >= L.screen_y + L.screen_h && L.flap.y + L.flap.h <= L.outer_h,
             "1084 control flap fits in lower chin");
      expect(L.power_btn.x > L.flap.x + L.flap.w && L.power_btn.x + L.power_btn.w <= L.outer_w,
             "1084 power button positioned cleanly on right chin");
      expect(L.badge.x + L.badge.w <= L.flap.x, "1084 badge left of control flap without overlap");
    }

    a500::BezelLayout L = a500::compute_bezel_layout(960, 720);
    std::vector<uint32_t> scr(static_cast<size_t>(L.screen_w) * L.screen_h, rgb(12, 68, 136));
    std::vector<uint32_t> out_closed(static_cast<size_t>(L.outer_w) * L.outer_h, 0);
    std::vector<uint32_t> out_open(static_cast<size_t>(L.outer_w) * L.outer_h, 0);
    std::vector<uint32_t> out_off(static_cast<size_t>(L.outer_w) * L.outer_h, 0);

    a500::Bezel1084 bez;
    bez.compose(scr.data(), out_closed.data(), L, false, 2);
    bez.compose(scr.data(), out_open.data(), L, true, 2);
    bez.compose(scr.data(), out_off.data(), L, false, 0);

    uint32_t mid_px = out_closed[static_cast<size_t>(L.screen_y + L.screen_h / 2) * L.outer_w +
                                 L.screen_x + L.screen_w / 2];
    expect(mid_px == rgb(12, 68, 136), "1084 bezel preserves CRT interior pixels");

    int fx = L.flap.x + L.flap.w / 2;
    int fy = L.flap.y + L.flap.h / 2;
    expect(out_closed[static_cast<size_t>(fy) * L.outer_w + fx] !=
               out_open[static_cast<size_t>(fy) * L.outer_w + fx],
           "1084 bezel open flap visually differs from closed flap");

    int ex = L.power_led.x + L.power_led.w / 2;
    int ey = L.power_led.y + L.power_led.h / 2;
    uint32_t led_on = out_closed[static_cast<size_t>(ey) * L.outer_w + ex];
    uint32_t led_off = out_off[static_cast<size_t>(ey) * L.outer_w + ex];
    expect(((led_on >> 8) & 255) > ((led_off >> 8) & 255) + 80,
           "1084 green power LED brightens when powered on");
  }

#ifdef _WIN32
  // D3D11 GPU shader orientation: RGB, Composite, and RF must never flip vertically or mirror horizontally.
  {
    constexpr int W = 128;
    constexpr int H = 96;
    std::vector<uint32_t> quad(static_cast<size_t>(W) * H);
    for (int y = 0; y < H; ++y) {
      for (int x = 0; x < W; ++x) {
        const bool right = (x >= W / 2);
        const bool bottom = (y >= H / 2);
        quad[static_cast<size_t>(y) * W + x] =
            (!bottom && !right) ? rgb(240, 20, 20)
          : (!bottom &&  right) ? rgb(20, 240, 20)
          : ( bottom && !right) ? rgb(20, 20, 240)
                                : rgb(240, 240, 20);
      }
    }
    a500::VideoD3D11 d3d;
    expect(d3d.init(), "VideoD3D11 init");
    std::vector<uint32_t> out(quad.size());
    struct ModeCase { a500::VideoSettings set; const char* name; };
    const ModeCase cases[] = {
      {a500::preset_1084s(), "RGB 1084S"},
      {a500::preset_composite_tv(), "Composite TV"},
      {a500::preset_bad_rf(), "RF"},
    };
    auto avg_patch = [&](int x0, int x1, int y0, int y1, double& ar, double& ag, double& ab) {
      double sr = 0, sg = 0, sb = 0;
      int cnt = 0;
      for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
          uint32_t p = out[static_cast<size_t>(y) * W + x];
          sr += (p >> 16) & 255;
          sg += (p >> 8) & 255;
          sb += p & 255;
          ++cnt;
        }
      }
      ar = sr / cnt;
      ag = sg / cnt;
      ab = sb / cnt;
    };
    for (int i = 0; i < 3; ++i) {
      expect(d3d.process(quad.data(), out.data(), W, H, i + 1, cases[i].set), "VideoD3D11 process");
      double r = 0, g = 0, b = 0;
      avg_patch(20, 43, 16, 31, r, g, b);
      expect(r > g + 40 && r > b + 40, "D3D11 top-left remains Red (not flipped/mirrored)");
      avg_patch(84, 107, 16, 31, r, g, b);
      expect(g > r + 40 && g > b + 40, "D3D11 top-right remains Green (not flipped/mirrored)");
      avg_patch(20, 43, 64, 79, r, g, b);
      expect(b > r + 40 && b > g + 40, "D3D11 bottom-left remains Blue (not flipped/mirrored)");
      avg_patch(84, 107, 64, 79, r, g, b);
      expect(r > b + 30 && g > b + 30, "D3D11 bottom-right remains Yellow (not flipped/mirrored)");
    }
  }
#endif

  // Commodore 1084 bottom-bezel INPUT SELECT button (AMIGA / RTG) layout and rendering
  {
    a500::BezelLayout lay = a500::compute_bezel_layout(800, 600);
    expect(lay.input_btn.w > 0 && lay.input_btn.h > 0, "1084 bezel layout has valid bottom INPUT SELECT button");
    expect(lay.input_btn.x > lay.badge.x + lay.badge.w && lay.input_btn.x + lay.input_btn.w <= lay.flap.x,
           "1084 bezel INPUT SELECT button is placed on bottom chin between badge and control flap");
    expect(lay.input_btn.y > lay.screen_y + lay.screen_h && lay.input_btn.y + lay.input_btn.h < lay.outer_h,
           "1084 bezel INPUT SELECT button sits inside bottom bezel chin");

    a500::Bezel1084 bez;
    std::vector<uint32_t> scr_px(static_cast<size_t>(lay.screen_w) * static_cast<size_t>(lay.screen_h), 0x00102030u);
    std::vector<uint32_t> out_amiga(static_cast<size_t>(lay.outer_w) * static_cast<size_t>(lay.outer_h));
    std::vector<uint32_t> out_rtg(static_cast<size_t>(lay.outer_w) * static_cast<size_t>(lay.outer_h));
    bez.compose(scr_px.data(), out_amiga.data(), lay, false, 2, false, true);
    bez.compose(scr_px.data(), out_rtg.data(), lay, false, 2, true, true);
    bool btn_diff = false;
    for (int y = lay.input_btn.y; y < lay.input_btn.y + lay.input_btn.h && !btn_diff; ++y) {
      for (int x = lay.input_btn.x; x < lay.input_btn.x + lay.input_btn.w; ++x) {
        if (out_amiga[static_cast<size_t>(y) * static_cast<size_t>(lay.outer_w) + static_cast<size_t>(x)] !=
            out_rtg[static_cast<size_t>(y) * static_cast<size_t>(lay.outer_w) + static_cast<size_t>(x)]) {
          btn_diff = true;
          break;
        }
      }
    }
    expect(btn_diff, "1084 bezel INPUT SELECT button LED indicator visually switches between AMIGA and RTG states");
  }

  if (g_failed) {
    std::cerr << g_failed << " video checks failed\n";
    return 1;
  }
  std::cout << "video tests passed\n";
  return 0;
}
