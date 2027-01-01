#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace a500::splash {

// Synthesizes the traditional Apple Macintosh startup chime (rich multi-voice F# major / G major
// organ-piano chord with warm harmonics, stereo chorus detuning, and 2.5s reverberant decay)
// into a persistent in-memory RIFF WAVE buffer and plays it asynchronously via WinMM.
inline void play_mac_startup_chime() {
  static std::vector<uint8_t> wav_buf;
  if (wav_buf.empty()) {
    constexpr int kSampleRate = 44100;
    constexpr double kDurationSec = 2.60;
    const int num_samples = static_cast<int>(kSampleRate * kDurationSec);
    const int data_bytes = num_samples * 4;  // 16-bit stereo (2 channels * 2 bytes)
    wav_buf.resize(44 + static_cast<size_t>(data_bytes));

    auto write_u32 = [&](size_t off, uint32_t v) { std::memcpy(&wav_buf[off], &v, 4); };
    auto write_u16 = [&](size_t off, uint16_t v) { std::memcpy(&wav_buf[off], &v, 2); };

    // RIFF WAVE header
    std::memcpy(&wav_buf[0], "RIFF", 4);
    write_u32(4, static_cast<uint32_t>(36 + data_bytes));
    std::memcpy(&wav_buf[8], "WAVEfmt ", 8);
    write_u32(16, 16);
    write_u16(20, 1);  // PCM
    write_u16(22, 2);  // Stereo
    write_u32(24, kSampleRate);
    write_u32(28, kSampleRate * 4);
    write_u16(32, 4);
    write_u16(34, 16);
    std::memcpy(&wav_buf[36], "data", 4);
    write_u32(40, static_cast<uint32_t>(data_bytes));

    // Classic Macintosh startup chord frequencies (F# major / G#9 voicing across 4 octaves):
    // F#2 (92.50 Hz), C#3 (138.59 Hz), F#3 (185.00 Hz), A#3 (233.08 Hz),
    // C#4 (277.18 Hz), F#4 (369.99 Hz), G#4 (415.30 Hz), A#4 (466.16 Hz), C#5 (554.37 Hz)
    struct Voice {
      double freq;
      double amp;
      double pan;     // -1.0 left .. +1.0 right
      double decay;
    };
    static constexpr Voice kVoices[] = {
        {92.499,  0.22, -0.15, 1.45},
        {138.591, 0.18,  0.20, 1.55},
        {184.997, 0.20, -0.35, 1.65},
        {233.082, 0.16,  0.35, 1.75},
        {277.183, 0.15, -0.25, 1.85},
        {369.994, 0.16,  0.25, 1.95},
        {415.305, 0.08, -0.45, 2.10},
        {466.164, 0.12,  0.40, 2.05},
        {554.365, 0.09,  0.00, 2.25},
    };
    constexpr double kTwoPi = 6.28318530717958647692;
    int16_t* pcm = reinterpret_cast<int16_t*>(&wav_buf[44]);

    for (int i = 0; i < num_samples; ++i) {
      const double t = static_cast<double>(i) / static_cast<double>(kSampleRate);
      // Crisp 18 ms piano/chime attack + smooth tail fade at end
      const double attack = 1.0 - std::exp(-t / 0.014);
      const double tail_fade = (t > kDurationSec - 0.18)
                                   ? std::clamp((kDurationSec - t) / 0.18, 0.0, 1.0)
                                   : 1.0;
      double left = 0.0;
      double right = 0.0;
      for (const auto& v : kVoices) {
        const double env = attack * std::exp(-t * v.decay) * tail_fade;
        // Fundamental + warm 2nd & 3rd harmonics with slight stereo chorus detuning
        const double fL = v.freq * (1.0 - 0.0008 * v.pan);
        const double fR = v.freq * (1.0 + 0.0008 * v.pan);
        const double sigL = std::sin(kTwoPi * fL * t) +
                            0.35 * std::sin(kTwoPi * (2.0 * fL) * t) * std::exp(-t * 1.2) +
                            0.12 * std::sin(kTwoPi * (3.0 * fL) * t) * std::exp(-t * 2.4);
        const double sigR = std::sin(kTwoPi * fR * t) +
                            0.35 * std::sin(kTwoPi * (2.0 * fR) * t) * std::exp(-t * 1.2) +
                            0.12 * std::sin(kTwoPi * (3.0 * fR) * t) * std::exp(-t * 2.4);
        const double gainL = v.amp * (0.5 * (1.0 - 0.45 * v.pan));
        const double gainR = v.amp * (0.5 * (1.0 + 0.45 * v.pan));
        left += sigL * env * gainL;
        right += sigR * env * gainR;
      }
      int sL = static_cast<int>(std::lround(std::clamp(left, -0.98, 0.98) * 32000.0));
      int sR = static_cast<int>(std::lround(std::clamp(right, -0.98, 0.98) * 32000.0));
      pcm[i * 2 + 0] = static_cast<int16_t>(sL);
      pcm[i * 2 + 1] = static_cast<int16_t>(sR);
    }
  }
  PlaySoundW(reinterpret_cast<LPCWSTR>(wav_buf.data()), nullptr,
             SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

// Renders the restyled Amiga Boing Ball startup splash screen and "Press To Start" button
// into `crt_px` (crt_w x crt_h, 0x00RRGGBB) which is then framed by the 1084 CRT monitor bezel.
inline void render_boing_startup_screen(HDC ref_dc, uint32_t* crt_px, int crt_w, int crt_h,
                                        const wchar_t* model_name, double time_sec,
                                        bool btn_hover, RECT& out_btn_crt_rc) {
  if (!crt_px || crt_w <= 0 || crt_h <= 0) return;

  // 1. Render restyled cyber-grid backdrop & 3D raycast Amiga Boing Ball
  const double cx = crt_w * 0.50;
  const double bounce = std::abs(std::sin(time_sec * 2.35)) * (crt_h * 0.045);
  const double cy = crt_h * 0.38 - bounce;
  const double radius = std::min(crt_w, crt_h) * 0.235;
  const double inv_r = 1.0 / std::max(1.0, radius);

  // Iconic 16-degree axial tilt of the Amiga Boing Ball
  constexpr double kTiltRad = -16.0 * (3.14159265358979323846 / 180.0);
  const double cos_t = std::cos(kTiltRad);
  const double sin_t = std::sin(kTiltRad);
  const double rot_phase = time_sec * 2.2;

  // Floor horizon at 72% of CRT height
  const int floor_y = (crt_h * 72) / 100;
  const int grid_step = std::max(18, crt_w / 16);

  // Shadow center offset behind and below the ball
  const double sh_cx = cx + radius * 0.28;
  const double sh_cy = cy + radius * 0.22;
  const double sh_r2 = (radius * 1.04) * (radius * 1.04);

  for (int y = 0; y < crt_h; ++y) {
    uint32_t* row = crt_px + static_cast<size_t>(y) * static_cast<size_t>(crt_w);
    const double v_norm = static_cast<double>(y) / static_cast<double>(std::max(1, crt_h - 1));

    // Base twilight indigo-violet background gradient
    int bg_r = static_cast<int>(18.0 + 16.0 * v_norm);
    int bg_g = static_cast<int>(16.0 + 22.0 * (1.0 - std::abs(v_norm - 0.55)));
    int bg_b = static_cast<int>(42.0 + 48.0 * (1.0 - v_norm * 0.5));

    const bool on_back_wall = (y < floor_y);
    const bool h_grid_wall = on_back_wall && ((floor_y - y) % grid_step == 0);

    for (int x = 0; x < crt_w; ++x) {
      int r = bg_r;
      int g = bg_g;
      int b = bg_b;

      // Classic Boing grid lines (restyled with soft neon magenta/indigo glow)
      if (on_back_wall) {
        const int dx_center = std::abs(x - crt_w / 2);
        const bool v_grid_wall = (dx_center % grid_step == 0);
        if (h_grid_wall || v_grid_wall) {
          r += 58;
          g += 24;
          b += 86;
        }
      } else {
        // Perspective floor grid
        const double fy = static_cast<double>(y - floor_y + 1) / static_cast<double>( std::max(1, crt_h - floor_y));
        const double persp_x = (static_cast<double>(x - crt_w / 2)) / (0.35 + fy * 1.15);
        const int gx = static_cast<int>(std::floor(persp_x + 10000.0)) % grid_step;
        const int gy = static_cast<int>(std::floor(std::pow(fy, 0.58) * 18.0));
        const int prev_gy = static_cast<int>(std::floor(std::pow(std::max(0.0, fy - 1.5 / crt_h), 0.58) * 18.0));
        if (gx == 0 || gy != prev_gy || y == floor_y) {
          r += 64;
          g += 28;
          b += 96;
        }
      }

      // Soft cast shadow behind the Boing Ball
      const double sdx = x - sh_cx;
      const double sdy = y - sh_cy;
      const double sd2 = sdx * sdx + sdy * sdy;
      if (sd2 < sh_r2) {
        const double atten = 0.38 + 0.62 * (sd2 / sh_r2);
        r = static_cast<int>(r * atten);
        g = static_cast<int>(g * atten);
        b = static_cast<int>(b * atten);
      }

      // Floor contact shadow ellipse
      const double fdx = (x - cx) / (radius * 0.95);
      const double fdy = (y - (floor_y + radius * 0.18)) / (radius * 0.20);
      const double fd2 = fdx * fdx + fdy * fdy;
      if (fd2 < 1.0) {
        const double atten = 0.45 + 0.55 * fd2;
        r = static_cast<int>(r * atten);
        g = static_cast<int>(g * atten);
        b = static_cast<int>(b * atten);
      }

      // 3D Sphere intersection for the Restyled Amiga Boing Ball
      const double nx = (x - cx) * inv_r;
      const double ny = (y - cy) * inv_r;
      const double r2 = nx * nx + ny * ny;
      if (r2 < 1.0) {
        const double nz = std::sqrt(1.0 - r2);
        // Rotate normal by 16-degree Z-tilt
        const double tx = nx * cos_t - ny * sin_t;
        const double ty = nx * sin_t + ny * cos_t;
        const double tz = nz;

        // Spherical coordinates (8 latitude bands, 16 longitude segments)
        const double lat = std::acos(std::clamp(ty, -1.0, 1.0));  // 0 .. pi
        double lon = std::atan2(tx, tz) + rot_phase;              // -pi .. pi + phase
        while (lon < 0.0) lon += 6.283185307179586;

        const int lat_idx = static_cast<int>((lat / 3.141592653589793) * 8.0);
        const int lon_idx = static_cast<int>((lon / 6.283185307179586) * 16.0);
        const bool is_red = ((lat_idx + lon_idx) & 1) == 0;

        // Lighting: directional key light from upper-left-front + cool rim light
        constexpr double lx = -0.42;
        constexpr double ly = -0.48;
        constexpr double lz = 0.77;
        const double ndotl = std::max(0.18, nx * lx + ny * ly + nz * lz);

        // Specular highlight (Blinn-Phong)
        constexpr double hx = -0.22;
        constexpr double hy = -0.26;
        constexpr double hz = 0.94;
        const double spec = std::pow(std::max(0.0, nx * hx + ny * hy + nz * hz), 42.0);
        const double rim = std::pow(1.0 - nz, 3.0) * 0.35;

        double sr = is_red ? 236.0 : 246.0;
        double sg = is_red ? 22.0  : 248.0;
        double sb = is_red ? 38.0  : 255.0;

        sr = sr * ndotl + 255.0 * spec * 0.85 + 110.0 * rim;
        sg = sg * ndotl + 255.0 * spec * 0.85 + 150.0 * rim;
        sb = sb * ndotl + 255.0 * spec * 0.85 + 255.0 * rim;

        // Smooth edge antialiasing over the outer 1.5 pixels
        const double edge_aa = std::clamp((1.0 - std::sqrt(r2)) * (radius * 0.65), 0.0, 1.0);
        r = static_cast<int>(r * (1.0 - edge_aa) + std::clamp(sr, 0.0, 255.0) * edge_aa);
        g = static_cast<int>(g * (1.0 - edge_aa) + std::clamp(sg, 0.0, 255.0) * edge_aa);
        b = static_cast<int>(b * (1.0 - edge_aa) + std::clamp(sb, 0.0, 255.0) * edge_aa);
      }

      row[x] = (static_cast<uint32_t>(std::clamp(r, 0, 255)) << 16) |
               (static_cast<uint32_t>(std::clamp(g, 0, 255)) << 8) |
               static_cast<uint32_t>(std::clamp(b, 0, 255));
    }
  }

  // 2. Overlay Restyled Typography & "Press To Start" Button at Mid-Bottom via GDI DIBSection
  BITMAPINFO bmi{};
  bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bmi.bmiHeader.biWidth = crt_w;
  bmi.bmiHeader.biHeight = -crt_h;
  bmi.bmiHeader.biPlanes = 1;
  bmi.bmiHeader.biBitCount = 32;
  bmi.bmiHeader.biCompression = BI_RGB;

  void* dib_bits = nullptr;
  HDC mdc = CreateCompatibleDC(ref_dc);
  HBITMAP dib = CreateDIBSection(mdc, &bmi, DIB_RGB_COLORS, &dib_bits, nullptr, 0);
  if (dib && dib_bits) {
    std::memcpy(dib_bits, crt_px, static_cast<size_t>(crt_w) * static_cast<size_t>(crt_h) * 4);
    HGDIOBJ obmp = SelectObject(mdc, dib);
    SetBkMode(mdc, TRANSPARENT);

    const int title_pt = std::max(24, crt_h / 11);
    const int sub_pt = std::max(13, crt_h / 30);
    const int btn_pt = std::max(16, crt_h / 24);

    HFONT f_logo = CreateFontW(-title_pt, 0, 0, 0, FW_HEAVY, TRUE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HFONT f_sub = CreateFontW(-sub_pt, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HFONT f_btn = CreateFontW(-btn_pt, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    // Restyled "AMIGA" Logo Banner below the Boing Ball
    const int logo_top = static_cast<int>(crt_h * 0.64);
    SelectObject(mdc, f_logo);
    RECT shadow_rc{4, logo_top + 3, crt_w, logo_top + title_pt + 18};
    SetTextColor(mdc, RGB(12, 8, 28));
    DrawTextW(mdc, L"A M I G A", -1, &shadow_rc, DT_CENTER | DT_TOP | DT_SINGLELINE);

    RECT logo_rc{0, logo_top, crt_w, logo_top + title_pt + 15};
    SetTextColor(mdc, RGB(248, 250, 255));
    DrawTextW(mdc, L"A M I G A", -1, &logo_rc, DT_CENTER | DT_TOP | DT_SINGLELINE);

    // Rainbow accent bar under "A M I G A"
    const int bar_w = std::min(crt_w - 80, std::max(180, crt_w / 3));
    const int bar_x0 = (crt_w - bar_w) / 2;
    const int bar_y = logo_top + title_pt + 8;
    const COLORREF rainbow[6] = {
        RGB(238, 36, 54), RGB(250, 138, 28), RGB(250, 218, 36),
        RGB(52, 202, 78), RGB(44, 152, 245), RGB(164, 76, 238),
    };
    for (int i = 0; i < 6; ++i) {
      RECT seg{bar_x0 + (bar_w * i) / 6, bar_y, bar_x0 + (bar_w * (i + 1)) / 6, bar_y + 4};
      HBRUSH rbr = CreateSolidBrush(rainbow[i]);
      FillRect(mdc, &seg, rbr);
      DeleteObject(rbr);
    }

    // Active Machine Subtitle
    SelectObject(mdc, f_sub);
    std::wstring sub_txt = std::wstring(model_name ? model_name : L"Amiga") +
                           L"  \u2022  Commodore 1084S Display System";
    RECT sub_rc{0, bar_y + 9, crt_w, bar_y + 9 + sub_pt + 10};
    SetTextColor(mdc, RGB(195, 215, 250));
    DrawTextW(mdc, sub_txt.c_str(), -1, &sub_rc, DT_CENTER | DT_TOP | DT_SINGLELINE);

    // Mid-Bottom "Press To Start" Button
    const int btn_w = std::clamp(crt_w / 3, 210, 310);
    const int btn_h = std::clamp(crt_h / 11, 42, 56);
    const int btn_x = (crt_w - btn_w) / 2;
    const int btn_y = crt_h - btn_h - std::max(22, crt_h / 18);
    out_btn_crt_rc = {btn_x, btn_y, btn_x + btn_w, btn_y + btn_h};

    COLORREF btn_fill = btn_hover ? RGB(228, 38, 52) : RGB(42, 98, 188);
    COLORREF btn_edge = btn_hover ? RGB(255, 195, 200) : RGB(135, 198, 255);
    HBRUSH bbr = CreateSolidBrush(btn_fill);
    HPEN bpen = CreatePen(PS_SOLID, 2, btn_edge);
    HGDIOBJ obr = SelectObject(mdc, bbr);
    HGDIOBJ open = SelectObject(mdc, bpen);
    RoundRect(mdc, out_btn_crt_rc.left, out_btn_crt_rc.top,
              out_btn_crt_rc.right, out_btn_crt_rc.bottom, 14, 14);
    SelectObject(mdc, obr);
    SelectObject(mdc, open);
    DeleteObject(bbr);
    DeleteObject(bpen);

    SelectObject(mdc, f_btn);
    SetTextColor(mdc, RGB(255, 255, 255));
    DrawTextW(mdc, L"Press To Start", -1, &out_btn_crt_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    DeleteObject(f_logo);
    DeleteObject(f_sub);
    DeleteObject(f_btn);

    std::memcpy(crt_px, dib_bits, static_cast<size_t>(crt_w) * static_cast<size_t>(crt_h) * 4);
    SelectObject(mdc, obmp);
    DeleteObject(dib);
  }
  DeleteDC(mdc);
}

// Modal requester popped up when the user presses the On/Off Power button on the 1084 monitor bezel.
// Returns: 1 = Reset Amiga, 2 = Exit Emulator, 0 = Cancel.
inline int show_1084_power_requester(HWND owner) {
  struct ReqState {
    int result = 0;
    int hover = 0;
    RECT btn_reset{};
    RECT btn_exit{};
    RECT btn_cancel{};
  };
  static ReqState st;
  st = ReqState{};

  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"A500PowerReqWnd";
    wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
      auto* s = reinterpret_cast<ReqState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
      switch (msg) {
        case WM_CREATE: {
          auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
          SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
          return 0;
        }
        case WM_KEYDOWN:
          if (wp == VK_ESCAPE) {
            if (s) s->result = 0;
            DestroyWindow(hwnd);
            return 0;
          } else if (wp == VK_RETURN) {
            if (s) s->result = 1;
            DestroyWindow(hwnd);
            return 0;
          }
          break;
        case WM_MOUSEMOVE: {
          if (!s) break;
          POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
          int h = PtInRect(&s->btn_reset, pt) ? 1
                : PtInRect(&s->btn_exit, pt) ? 2
                : PtInRect(&s->btn_cancel, pt) ? 3 : 0;
          if (h != s->hover) {
            s->hover = h;
            InvalidateRect(hwnd, nullptr, FALSE);
          }
          return 0;
        }
        case WM_LBUTTONDOWN: {
          if (!s) break;
          POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
          if (PtInRect(&s->btn_reset, pt)) {
            s->result = 1;
            DestroyWindow(hwnd);
          } else if (PtInRect(&s->btn_exit, pt)) {
            s->result = 2;
            DestroyWindow(hwnd);
          } else if (PtInRect(&s->btn_cancel, pt)) {
            s->result = 0;
            DestroyWindow(hwnd);
          }
          return 0;
        }
        case WM_PAINT: {
          PAINTSTRUCT ps{};
          HDC dc = BeginPaint(hwnd, &ps);
          RECT cr{};
          GetClientRect(hwnd, &cr);
          // Warm Commodore 1084 ABS plastic cabinet shell background
          HBRUSH bg = CreateSolidBrush(RGB(190, 184, 169));
          FillRect(dc, &cr, bg);
          DeleteObject(bg);

          // 1084 molded inner panel with warm bevel edge
          RECT frm{8, 8, cr.right - 8, cr.bottom - 8};
          HBRUSH fbr = CreateSolidBrush(RGB(205, 198, 182));
          HPEN fpen = CreatePen(PS_SOLID, 2, RGB(120, 113, 101));
          HGDIOBJ obr = SelectObject(dc, fbr);
          HGDIOBJ open = SelectObject(dc, fpen);
          RoundRect(dc, frm.left, frm.top, frm.right, frm.bottom, 10, 10);

          // 1084 dark anthracite header plaque inside frame
          RECT hdr_plaque{16, 16, cr.right - 16, 50};
          HBRUSH pbr = CreateSolidBrush(RGB(44, 42, 40));
          HPEN ppen = CreatePen(PS_SOLID, 1, RGB(92, 87, 79));
          SelectObject(dc, pbr);
          SelectObject(dc, ppen);
          RoundRect(dc, hdr_plaque.left, hdr_plaque.top, hdr_plaque.right, hdr_plaque.bottom, 6, 6);
          DeleteObject(pbr);
          DeleteObject(ppen);

          HFONT f_title = CreateFontW(-17, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                      DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
          HFONT f_body = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                     OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                     DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
          HFONT f_btn = CreateFontW(-14, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                    DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
          SetBkMode(dc, TRANSPARENT);

          SelectObject(dc, f_title);
          SetTextColor(dc, RGB(230, 224, 212));
          RECT tr{24, 18, cr.right - 24, 48};
          DrawTextW(dc, L"Commodore 1084 Power Switch", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

          SelectObject(dc, f_body);
          SetTextColor(dc, RGB(44, 40, 35));
          RECT br{24, 58, cr.right - 24, 106};
          DrawTextW(dc, L"Select an action for the 1084 monitor power button:\nReset the current Amiga system or exit the emulator.",
                    -1, &br, DT_CENTER | DT_WORDBREAK);

          if (s) {
            const int by = cr.bottom - 58;
            s->btn_reset  = {24,  by, 154, by + 36};
            s->btn_exit   = {168, by, 298, by + 36};
            s->btn_cancel = {312, by, cr.right - 24, by + 36};

            auto draw_btn = [&](const RECT& r, const wchar_t* txt, COLORREF fill, COLORREF edge, COLORREF tcol = RGB(255, 255, 255)) {
              HBRUSH b = CreateSolidBrush(fill);
              HPEN p = CreatePen(PS_SOLID, 2, edge);
              SelectObject(dc, b);
              SelectObject(dc, p);
              RoundRect(dc, r.left, r.top, r.right, r.bottom, 8, 8);
              DeleteObject(b);
              DeleteObject(p);
              SelectObject(dc, f_btn);
              SetTextColor(dc, tcol);
              RECT trc = r;
              DrawTextW(dc, txt, -1, &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            };

            draw_btn(s->btn_reset, L"Reset Amiga",
                     s->hover == 1 ? RGB(42, 108, 204) : RGB(30, 92, 184), RGB(18, 56, 120));
            draw_btn(s->btn_exit, L"Exit Emulator",
                     s->hover == 2 ? RGB(214, 54, 54) : RGB(184, 38, 38), RGB(118, 22, 22));
            draw_btn(s->btn_cancel, L"Cancel",
                     s->hover == 3 ? RGB(224, 218, 204) : RGB(178, 171, 156), RGB(114, 108, 96),
                     RGB(36, 33, 29));
          }

          SelectObject(dc, obr);
          SelectObject(dc, open);
          DeleteObject(fbr);
          DeleteObject(fpen);
          DeleteObject(f_title);
          DeleteObject(f_body);
          DeleteObject(f_btn);
          EndPaint(hwnd, &ps);
          return 0;
        }
        case WM_CLOSE:
          if (s) s->result = 0;
          DestroyWindow(hwnd);
          return 0;
      }
      return DefWindowProcW(hwnd, msg, wp, lp);
    };
    RegisterClassExW(&wc);
    registered = true;
  }

  RECT ow{};
  if (owner && GetWindowRect(owner, &ow)) {
  } else {
    ow = {200, 200, 1000, 800};
  }
  const int dlg_w = 446;
  const int dlg_h = 205;
  const int dx = ow.left + ((ow.right - ow.left) - dlg_w) / 2;
  const int dy = ow.top + ((ow.bottom - ow.top) - dlg_h) / 2;

  if (owner) EnableWindow(owner, FALSE);
  HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_TOPMOST, L"A500PowerReqWnd",
                             L"1084 Monitor Power — Reset or Exit",
                             WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                             dx, dy, dlg_w, dlg_h, owner, nullptr, GetModuleHandleW(nullptr), &st);
  MSG msg{};
  while (IsWindow(dlg) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  if (owner) {
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
  }
  return st.result;
}

}  // namespace a500::splash
