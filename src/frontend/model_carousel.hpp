#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

namespace a500::carousel {

struct ModelEntry {
  int cmd_id;
  const wchar_t* name;
  const wchar_t* badge;
  const wchar_t* details1;
  const wchar_t* details2;
  int style;     // 0=A1000, 1=A500, 2=A600, 3=A1200, 4=CDTV, 5=CD32, 6=A2000, 7=A3000/A4000, 8=Tower
  int sub_flag;  // e.g. 1=Sidecar(HD8+/A530), 2=TwinDrive(A1500), 3=A4000 styling
};

inline constexpr ModelEntry kModels[] = {
    {1030, L"Amiga 1000 (Boot ROM)", L"1985 OCS", L"68000 7.09 MHz • 512 KB Chip", L"8 KB Boot ROM + 256 KB WCS", 0, 0},
    {1031, L"Amiga 1000", L"1985 OCS", L"68000 7.09 MHz • 512 KB Chip", L"Kickstart 1.1 • 1x 3.5\" DD", 0, 0},
    {1032, L"Amiga 500 (Kick 1.2)", L"1987 OCS", L"68000 7.09 MHz • 512K + 512K", L"Kickstart 1.2 • DF0 + DF1", 1, 0},
    {1033, L"Amiga 500 (Kick 1.3)", L"1987 OCS", L"68000 7.09 MHz • 512K + 512K", L"Kickstart 1.3 • DF0 + DF1", 1, 0},
    {1034, L"Amiga 500 + GVP HD8+", L"OCS + SCSI", L"68000 7.09 MHz • 2 MB Fast", L"Kickstart 1.3 • 40 MB SCSI HD", 1, 1},
    {1035, L"Amiga 500 + GVP A530", L"68EC030 Turbo", L"68EC030 + 68882 @ 40 MHz", L"4 MB 32-bit Fast • 40 MB SCSI HD", 1, 1},
    {1036, L"Amiga 500 Plus", L"1991 ECS", L"68000 7.09 MHz • 1 MB Chip", L"ECS Agnus/Denise • Kickstart 2.04", 1, 0},
    {1055, L"Amiga 1500 (UK)", L"1990 ECS", L"68000 7.09 MHz • 1 MB Chip", L"Twin Internal 3.5\" DF0+DF1 • KS 1.3", 6, 2},
    {1056, L"Amiga 2000HD", L"Big-Box Zorro II", L"68000 7.09 MHz • 1M Chip + 2M Fast", L"Zorro II SCSI 40 MB HD • KS 1.3", 6, 0},
    {1057, L"Amiga 2500A / 20", L"A2620 68020", L"68020 + 68882 + 68851 @ 14 MHz", L"1 MB OCS Chip + 2 MB Fast • 40M SCSI HD", 6, 0},
    {1058, L"Amiga 2500A / 30", L"A2630 68030", L"68030 + 68882 @ 25 MHz (MMU)", L"1 MB OCS Chip + 4 MB Fast • 40M SCSI HD", 6, 0},
    {1059, L"Amiga 2500B / 20", L"ECS + 68020", L"68020 + 68882 + 68851 @ 14 MHz", L"1 MB ECS Chip + 2 MB Fast • 40M SCSI HD", 6, 0},
    {1060, L"Amiga 2500B / 30", L"ECS + 68030", L"68030 + 68882 @ 25 MHz (MMU)", L"1 MB ECS Chip + 4 MB Fast • 40M SCSI HD", 6, 0},
    {1061, L"Amiga 2500UX", L"AT&T AMIX Unix", L"68030 + 68882 @ 25 MHz • Tape", L"A2090 SCSI • AMIX Unix HD", 6, 0},
    {1037, L"Amiga 600", L"1992 ECS", L"68000 7.09 MHz • 1 MB Chip", L"PCMCIA + Gayle IDE • Kickstart 2.05", 2, 0},
    {1038, L"Amiga 600HD", L"ECS + IDE HD", L"68000 7.09 MHz • 1 MB Chip", L"40 MB Internal IDE HD • WB 2.05", 2, 1},
    {1063, L"Amiga 1200 (KS 3.0)", L"1992 AGA", L"68EC020 @ 14.18 MHz • 2 MB AGA", L"Alice/Lisa 24-bit Palette • KS 3.0", 3, 0},
    {1064, L"Amiga 1200 (KS 3.1)", L"AGA 32-bit", L"68EC020 @ 14.18 MHz • 2 MB AGA", L"Alice/Lisa 24-bit Palette • KS 3.1", 3, 0},
    {1065, L"Amiga 1200HD", L"AGA + IDE HD", L"68EC020 @ 14.18 MHz • 2 MB AGA", L"40 MB Internal IDE HD • WB 3.1", 3, 1},
    {1039, L"Commodore CDTV", L"1991 Multimedia", L"68000 7.09 MHz • 1 MB ECS Chip", L"ISO-9660 CD-ROM • 2 KB SRAM • KS 1.3", 4, 0},
    {1066, L"Amiga CD32", L"1993 32-bit Console", L"68EC020 @ 14.18 MHz • 2 MB AGA", L"Akiko C2P + CD-ROM + FMV MPEG-1", 5, 0},
    {1050, L"Amiga 3000 (KS 2.04)", L"1990 32-bit Zorro III", L"68030 + 68882 @ 25 MHz • Amber", L"2M Chip + 16M Fast • 40M SCSI HD", 7, 0},
    {1062, L"Amiga 3000 (KS 3.1)", L"32-bit Zorro III", L"68030 + 68882 @ 25 MHz • Amber", L"2M Chip + 16M Fast • 40M SCSI HD • WB 3.1", 7, 0},
    {1051, L"Amiga 3000T Tower", L"33 MHz Tower", L"68030 + 68882 @ 33 MHz • Amber", L"2M Chip + 16M Fast • 40M SCSI HD", 8, 0},
    {1052, L"Amiga 3000T+40", L"68040 Tower", L"Motorola MC68040 @ 33 MHz (FPU/MMU)", L"2M Chip + 16M Fast • 40M SCSI HD • WB 3.1", 8, 0},
    {1053, L"Amiga 3000UX", L"AMIX + A2410 TIGA", L"68030 + 68882 @ 25 MHz • Tape", L"A2410 TIGA Graphics • AMIX Unix HD", 7, 0},
    {1054, L"Amiga 3500 Tower", L"A3500 Tower", L"68030 + 68882 @ 25 MHz • Amber", L"2M Chip + 4M Fast • 40M SCSI HD", 8, 0},
    {1067, L"Amiga 4000 / 030", L"1992 AGA Workstation", L"68030 + 68882 @ 25 MHz • AGA", L"2M Chip + 16M Fast • 40M IDE HD • KS 3.1", 7, 3},
    {1068, L"Amiga 4000 / 040", L"A3640 68040 AGA", L"Motorola MC68040 @ 25 MHz • AGA", L"2M Chip + 16M Fast • 40M IDE HD • KS 3.1", 7, 3},
    {1069, L"Amiga 4000T Tower", L"1994 Flagship Tower", L"Motorola MC68040 @ 25 MHz • AGA", L"2M Chip + 16M Fast • 40M IDE HD • KS 3.1", 8, 3},
    {1070, L"Amiga Walker [PROTOTYPE]", L"1996 PROTOTYPE", L"68030 + 68882 @ 33 MHz • Toni XC4013 FPGA", L"2M AGA + 8M Toni SIMM • KS 3.2 v43.1 • 40M E-IDE + 4x CD", 8, 4},
    {1071, L"Amiga 1200HD + PiStorm32", L"WB 3.1 + Emu68 v1.1", L"68040 JIT @ 100 MHz • 256 MB Fast", L"VideoCore IV RTG • WiFi • Pi-AHI • 40M WB 3.1 + Emu68 HD", 3, 2},
    {1072, L"Amiga 1200HD + Vampire V2", L"68080 CoffinOS R65", L"Apollo Core 68080 @ 80 MHz • 128 MB Fast", L"Super AGA RTG • Maggie 3D • ARNE • 40M CoffinOS R65 HD", 3, 2},
};

inline constexpr int kModelCount = static_cast<int>(sizeof(kModels) / sizeof(kModels[0]));

struct CarouselState {
  HWND hwnd = nullptr;
  std::function<void(int)> on_select;
  double angle = 0.0;        // Current cylinder rotation in item units (0..kModelCount)
  double target_angle = 0.0; // Target cylinder rotation in item units
  int selected_idx = 3;
  bool dragging = false;
  int drag_start_x = 0;
  double drag_start_angle = 0.0;
  RECT left_btn_rc{};
  RECT right_btn_rc{};
  RECT select_btn_rc{};
  RECT cancel_btn_rc{};
  struct CardHit {
    RECT rc{};
    int model_idx = 0;
  };
  std::vector<CardHit> visible_cards;
};

inline CarouselState g_car;

inline COLORREF scale_rgb(int r, int g, int b, double shade) {
  int sr = std::clamp(static_cast<int>(r * shade), 0, 255);
  int sg = std::clamp(static_cast<int>(g * shade), 0, 255);
  int sb = std::clamp(static_cast<int>(b * shade), 0, 255);
  return RGB(sr, sg, sb);
}

inline void fill_round(HDC dc, const RECT& r, int rad, COLORREF fill, COLORREF edge, int pen_w = 1) {
  HBRUSH br = CreateSolidBrush(fill);
  HPEN pen = CreatePen(PS_SOLID, pen_w, edge);
  HGDIOBJ obr = SelectObject(dc, br);
  HGDIOBJ open = SelectObject(dc, pen);
  RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
  SelectObject(dc, obr);
  SelectObject(dc, open);
  DeleteObject(br);
  DeleteObject(pen);
}

// Renders an authentic ~3cm x 3cm illustration of each Amiga model inside `pic`
inline void draw_model_picture(HDC dc, const RECT& pic, const ModelEntry& m, double shade) {
  // Backdrop studio gradient panel inside the 3cm x 3cm frame
  fill_round(dc, pic, 10, scale_rgb(28, 34, 46, shade), scale_rgb(86, 104, 136, shade), 1);
  RECT inner{pic.left + 3, pic.top + 3, pic.right - 3, pic.bottom - 3};
  fill_round(dc, inner, 8, scale_rgb(36, 44, 60, shade), scale_rgb(52, 64, 86, shade), 1);

  const int w = pic.right - pic.left;
  const int h = pic.bottom - pic.top;
  const int cx = (pic.left + pic.right) / 2;
  const int cy = (pic.top + pic.bottom) / 2;

  // Draw miniature Commodore 1084 CRT monitor behind desktop/wedge systems (except Tower/CDTV/CD32)
  if (m.style == 0 || m.style == 1 || m.style == 2 || m.style == 3 || m.style == 6 || m.style == 7) {
    int mw = static_cast<int>(w * 0.56);
    int mh = static_cast<int>(h * 0.42);
    int my = pic.top + static_cast<int>(h * 0.08);
    RECT mon{cx - mw / 2, my, cx + mw / 2, my + mh};
    fill_round(dc, mon, 5, scale_rgb(214, 206, 190, shade), scale_rgb(110, 104, 92, shade));
    RECT scr{mon.left + 5, mon.top + 4, mon.right - 5, mon.bottom - 6};
    // Amiga Workbench blue or Kickstart screen
    bool aga = (m.style == 3 || m.sub_flag == 3);
    fill_round(dc, scr, 3, aga ? scale_rgb(48, 92, 168, shade) : scale_rgb(0, 85, 170, shade),
               scale_rgb(20, 24, 32, shade));
    // Workbench titlebar + window inside CRT screen
    RECT tb{scr.left + 2, scr.top + 2, scr.right - 2, scr.top + 5};
    HBRUSH wbr = CreateSolidBrush(scale_rgb(245, 245, 248, shade));
    FillRect(dc, &tb, wbr);
    RECT wnd{scr.left + 5, scr.top + 8, scr.right - 6, scr.bottom - 4};
    FrameRect(dc, &wnd, wbr);
    DeleteObject(wbr);
  }

  if (m.style == 0) {
    // Amiga 1000 Desktop box + keyboard garage + red LED
    RECT box{cx - static_cast<int>(w * 0.40), cy + 2, cx + static_cast<int>(w * 0.40), cy + static_cast<int>(h * 0.24)};
    fill_round(dc, box, 4, scale_rgb(224, 218, 202, shade), scale_rgb(120, 114, 100, shade));
    RECT slot{box.right - static_cast<int>(w * 0.28), box.top + 5, box.right - 6, box.top + 9};
    fill_round(dc, slot, 2, scale_rgb(35, 35, 38, shade), scale_rgb(80, 80, 84, shade));
    RECT kbd{cx - static_cast<int>(w * 0.36), box.bottom + 2, cx + static_cast<int>(w * 0.36), pic.bottom - 8};
    fill_round(dc, kbd, 3, scale_rgb(212, 206, 190, shade), scale_rgb(110, 104, 92, shade));
    RECT keys{kbd.left + 4, kbd.top + 3, kbd.right - 4, kbd.bottom - 3};
    fill_round(dc, keys, 2, scale_rgb(168, 160, 146, shade), scale_rgb(95, 90, 82, shade));
  } else if (m.style == 1 || m.style == 2 || m.style == 3) {
    // Wedge models: A500 (beige), A600 (compact white), A1200 (wide white)
    int cr = (m.style == 1) ? 218 : 238;
    int cg = (m.style == 1) ? 210 : 236;
    int cb = (m.style == 1) ? 190 : 230;
    double wf = (m.style == 2) ? 0.34 : 0.42;
    int left_x = cx - static_cast<int>(w * wf);
    int right_x = cx + static_cast<int>(w * wf);
    if (m.style == 1 && m.sub_flag == 1) {
      // Sidecar expansion on left (GVP HD8+ / A530)
      RECT sc{pic.left + 6, cy + 2, left_x + 8, pic.bottom - 9};
      fill_round(dc, sc, 4, scale_rgb(196, 190, 174, shade), scale_rgb(104, 98, 86, shade));
      RECT led{sc.left + 4, sc.top + 5, sc.left + 10, sc.top + 8};
      HBRUSH lbr = CreateSolidBrush(scale_rgb(255, 165, 20, shade));
      FillRect(dc, &led, lbr);
      DeleteObject(lbr);
    }
    RECT wedge{left_x, cy + 2, right_x, pic.bottom - 8};
    fill_round(dc, wedge, 5, scale_rgb(cr, cg, cb, shade), scale_rgb(116, 110, 98, shade));
    // Top ventilation grille lines + LEDs on right
    RECT led1{wedge.right - 18, wedge.top + 4, wedge.right - 12, wedge.top + 7};
    RECT led2{wedge.right - 10, wedge.top + 4, wedge.right - 4, wedge.top + 7};
    HBRUSH rbr = CreateSolidBrush(scale_rgb(240, 50, 40, shade));
    HBRUSH gbr = CreateSolidBrush(scale_rgb(50, 220, 70, shade));
    FillRect(dc, &led1, rbr);
    FillRect(dc, &led2, gbr);
    DeleteObject(rbr);
    DeleteObject(gbr);
    // Keyboard area + separate numpad on A500/A1200
    int kright = (m.style == 2) ? (wedge.right - 5) : (wedge.right - static_cast<int>(w * 0.16));
    RECT main_keys{wedge.left + 5, wedge.top + 10, kright, wedge.bottom - 4};
    fill_round(dc, main_keys, 2, scale_rgb(184, 178, 164, shade), scale_rgb(105, 100, 90, shade));
    if (m.style != 2) {
      RECT npad{kright + 2, wedge.top + 10, wedge.right - 4, wedge.bottom - 4};
      fill_round(dc, npad, 2, scale_rgb(184, 178, 164, shade), scale_rgb(105, 100, 90, shade));
    }
  } else if (m.style == 4) {
    // Commodore CDTV matte black Hi-Fi component player
    RECT body{cx - static_cast<int>(w * 0.43), cy - static_cast<int>(h * 0.16),
              cx + static_cast<int>(w * 0.43), cy + static_cast<int>(h * 0.22)};
    fill_round(dc, body, 5, scale_rgb(26, 28, 32, shade), scale_rgb(90, 94, 104, shade));
    // CD caddy slot on left
    RECT caddy{body.left + 6, body.top + 10, cx - 4, body.top + 18};
    fill_round(dc, caddy, 2, scale_rgb(14, 15, 18, shade), scale_rgb(68, 72, 80, shade));
    // Amber VFD display on right
    RECT vfd{cx + 2, body.top + 8, body.right - 7, body.bottom - 10};
    fill_round(dc, vfd, 3, scale_rgb(38, 26, 12, shade), scale_rgb(195, 140, 45, shade));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, scale_rgb(255, 195, 65, shade));
    RECT vtxt = vfd;
    DrawTextW(dc, L"CDTV", -1, &vtxt, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
  } else if (m.style == 5) {
    // Amiga CD32 charcoal game console with circular top CD lid + controller
    RECT body{cx - static_cast<int>(w * 0.40), cy - static_cast<int>(h * 0.18),
              cx + static_cast<int>(w * 0.40), cy + static_cast<int>(h * 0.22)};
    fill_round(dc, body, 8, scale_rgb(58, 62, 70, shade), scale_rgb(112, 118, 130, shade));
    // Circular CD lid in center
    int rad = static_cast<int>(std::min(w, h) * 0.17);
    RECT lid{cx - rad, (body.top + body.bottom) / 2 - rad, cx + rad, (body.top + body.bottom) / 2 + rad};
    fill_round(dc, lid, rad * 2, scale_rgb(46, 50, 58, shade), scale_rgb(135, 142, 156, shade));
    // Red/Blue CD32 accent badge
    RECT b1{body.left + 7, body.bottom - 9, body.left + 15, body.bottom - 4};
    HBRUSH rbr = CreateSolidBrush(scale_rgb(230, 50, 50, shade));
    FillRect(dc, &b1, rbr);
    DeleteObject(rbr);
  } else if (m.style == 6 || m.style == 7) {
    // Big-Box Desktop (A1500 / A2000 / A2500 / A3000 / A4000)
    int cr = (m.style == 7) ? 232 : 216;
    int cg = (m.style == 7) ? 228 : 208;
    int cb = (m.style == 7) ? 216 : 188;
    RECT box{cx - static_cast<int>(w * 0.42), cy - 2, cx + static_cast<int>(w * 0.42), pic.bottom - 14};
    fill_round(dc, box, 4, scale_rgb(cr, cg, cb, shade), scale_rgb(112, 106, 94, shade));
    // Drive bays on right
    RECT bay1{cx + 2, box.top + 5, box.right - 6, box.top + 11};
    RECT bay2{cx + 2, box.top + 13, box.right - 6, box.top + 19};
    fill_round(dc, bay1, 2, scale_rgb(44, 44, 48, shade), scale_rgb(90, 90, 96, shade));
    fill_round(dc, bay2, 2, scale_rgb(44, 44, 48, shade), scale_rgb(90, 90, 96, shade));
    // Detached keyboard in front
    RECT kbd{cx - static_cast<int>(w * 0.36), pic.bottom - 12, cx + static_cast<int>(w * 0.36), pic.bottom - 5};
    fill_round(dc, kbd, 2, scale_rgb(196, 190, 176, shade), scale_rgb(100, 96, 86, shade));
  } else if (m.style == 8) {
    if (m.sub_flag == 4) {
      // Amiga Walker [PROTOTYPE] curved dark charcoal vacuum-cleaner style mini-tower + PROTOTYPE badge
      RECT tow{pic.left + 8, pic.top + 8, cx - 2, pic.bottom - 8};
      fill_round(dc, tow, 14, scale_rgb(42, 46, 52, shade), scale_rgb(225, 85, 45, shade), 2);
      // Curved top CD-ROM door & 3.5" floppy bay
      RECT cd_bay{tow.left + 5, tow.top + 8, tow.right - 5, tow.top + 16};
      RECT fd_bay{tow.left + 7, tow.top + 19, tow.right - 7, tow.top + 25};
      fill_round(dc, cd_bay, 3, scale_rgb(24, 26, 30, shade), scale_rgb(120, 130, 145, shade));
      fill_round(dc, fd_bay, 2, scale_rgb(24, 26, 30, shade), scale_rgb(120, 130, 145, shade));
      // Glowing green/amber Walker LEDs
      RECT led{tow.left + 8, tow.top + 29, tow.left + 16, tow.top + 33};
      HBRUSH lbr = CreateSolidBrush(scale_rgb(60, 235, 95, shade));
      FillRect(dc, &led, lbr);
      DeleteObject(lbr);
      // Monitor beside Walker showing Kickstart 3.2 (43.1) / WB 3.2 screen + PROTOTYPE tag
      RECT mon{cx + 2, cy - static_cast<int>(h * 0.24), pic.right - 6, cy + static_cast<int>(h * 0.16)};
      fill_round(dc, mon, 4, scale_rgb(216, 210, 194, shade), scale_rgb(108, 102, 90, shade));
      RECT scr{mon.left + 4, mon.top + 4, mon.right - 4, mon.bottom - 5};
      fill_round(dc, scr, 2, scale_rgb(44, 90, 168, shade), scale_rgb(20, 24, 32, shade));
      RECT pbadge{cx + 2, pic.bottom - 20, pic.right - 6, pic.bottom - 7};
      fill_round(dc, pbadge, 3, scale_rgb(185, 42, 32, shade), scale_rgb(255, 160, 120, shade));
      SetBkMode(dc, TRANSPARENT);
      SetTextColor(dc, scale_rgb(255, 250, 240, shade));
      DrawTextW(dc, L"PROTO", -1, &pbadge, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
    } else {
      // Floor Tower (A3000T / A3500 / A4000T) + monitor beside it
      RECT tow{pic.left + 10, pic.top + 10, cx - 4, pic.bottom - 8};
      fill_round(dc, tow, 4, scale_rgb(228, 222, 208, shade), scale_rgb(112, 106, 94, shade));
      for (int b = 0; b < 3; ++b) {
        RECT bay{tow.left + 5, tow.top + 8 + b * 10, tow.right - 5, tow.top + 15 + b * 10};
        fill_round(dc, bay, 2, scale_rgb(52, 52, 56, shade), scale_rgb(100, 100, 104, shade));
      }
      RECT mon{cx + 2, cy - static_cast<int>(h * 0.22), pic.right - 8, cy + static_cast<int>(h * 0.18)};
      fill_round(dc, mon, 4, scale_rgb(216, 210, 194, shade), scale_rgb(108, 102, 90, shade));
      RECT scr{mon.left + 4, mon.top + 4, mon.right - 4, mon.bottom - 5};
      fill_round(dc, scr, 2, scale_rgb(44, 90, 168, shade), scale_rgb(20, 24, 32, shade));
    }
  }
}

inline void step_animation(HWND hwnd) {
  double diff = g_car.target_angle - g_car.angle;
  if (std::fabs(diff) < 0.004) {
    g_car.angle = g_car.target_angle;
  } else {
    g_car.angle += diff * 0.24;
    InvalidateRect(hwnd, nullptr, FALSE);
  }
}

inline void rotate_by(HWND hwnd, int delta_items) {
  g_car.target_angle = std::round(g_car.target_angle) + delta_items;
  int idx = static_cast<int>(std::round(g_car.target_angle)) % kModelCount;
  if (idx < 0) idx += kModelCount;
  g_car.selected_idx = idx;
  InvalidateRect(hwnd, nullptr, FALSE);
}

inline LRESULT CALLBACK carousel_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_TIMER:
      if (!g_car.dragging) step_animation(hwnd);
      return 0;

    case WM_MOUSEWHEEL: {
      short z = GET_WHEEL_DELTA_WPARAM(wp);
      rotate_by(hwnd, (z > 0) ? -1 : 1);
      return 0;
    }

    case WM_KEYDOWN:
      if (wp == VK_LEFT) { rotate_by(hwnd, -1); return 0; }
      if (wp == VK_RIGHT) { rotate_by(hwnd, 1); return 0; }
      if (wp == VK_RETURN) {
        int idx = g_car.selected_idx;
        ShowWindow(hwnd, SW_HIDE);
        if (g_car.on_select && idx >= 0 && idx < kModelCount) {
          g_car.on_select(kModels[idx].cmd_id);
        }
        return 0;
      }
      if (wp == VK_ESCAPE) {
        ShowWindow(hwnd, SW_HIDE);
        return 0;
      }
      break;

    case WM_LBUTTONDOWN: {
      POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
      if (PtInRect(&g_car.left_btn_rc, pt)) {
        rotate_by(hwnd, -1);
        return 0;
      }
      if (PtInRect(&g_car.right_btn_rc, pt)) {
        rotate_by(hwnd, 1);
        return 0;
      }
      if (PtInRect(&g_car.select_btn_rc, pt)) {
        int idx = g_car.selected_idx;
        ShowWindow(hwnd, SW_HIDE);
        if (g_car.on_select && idx >= 0 && idx < kModelCount) {
          g_car.on_select(kModels[idx].cmd_id);
        }
        return 0;
      }
      if (PtInRect(&g_car.cancel_btn_rc, pt)) {
        ShowWindow(hwnd, SW_HIDE);
        return 0;
      }
      // Check if user clicked a visible card on the cylinder (front-most first)
      for (int i = static_cast<int>(g_car.visible_cards.size()) - 1; i >= 0; --i) {
        if (PtInRect(&g_car.visible_cards[i].rc, pt)) {
          int clicked_idx = g_car.visible_cards[i].model_idx;
          if (clicked_idx == g_car.selected_idx && std::fabs(g_car.angle - g_car.target_angle) < 0.15) {
            ShowWindow(hwnd, SW_HIDE);
            if (g_car.on_select) g_car.on_select(kModels[clicked_idx].cmd_id);
            return 0;
          }
          // Shortest angular path around cylinder
          int cur_mod = ((static_cast<int>(std::round(g_car.target_angle)) % kModelCount) + kModelCount) % kModelCount;
          int delta = clicked_idx - cur_mod;
          if (delta > kModelCount / 2) delta -= kModelCount;
          if (delta < -kModelCount / 2) delta += kModelCount;
          rotate_by(hwnd, delta);
          return 0;
        }
      }
      g_car.dragging = true;
      g_car.drag_start_x = pt.x;
      g_car.drag_start_angle = g_car.angle;
      SetCapture(hwnd);
      return 0;
    }

    case WM_MOUSEMOVE: {
      if (g_car.dragging) {
        int x = static_cast<short>(LOWORD(lp));
        int dx = x - g_car.drag_start_x;
        g_car.angle = g_car.drag_start_angle - (dx / 135.0);
        g_car.target_angle = std::round(g_car.angle);
        int idx = ((static_cast<int>(g_car.target_angle) % kModelCount) + kModelCount) % kModelCount;
        g_car.selected_idx = idx;
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    }

    case WM_LBUTTONUP:
      if (g_car.dragging) {
        g_car.dragging = false;
        ReleaseCapture();
        g_car.target_angle = std::round(g_car.angle);
        int idx = ((static_cast<int>(g_car.target_angle) % kModelCount) + kModelCount) % kModelCount;
        g_car.selected_idx = idx;
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;

    case WM_PAINT: {
      PAINTSTRUCT ps{};
      HDC dc = BeginPaint(hwnd, &ps);
      RECT rc{};
      GetClientRect(hwnd, &rc);
      HDC mem = CreateCompatibleDC(dc);
      HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
      HGDIOBJ obmp = SelectObject(mem, bmp);

      // Warm Commodore 1084 ABS plastic cabinet shell background
      HBRUSH bg = CreateSolidBrush(RGB(198, 191, 175));
      FillRect(mem, &rc, bg);
      DeleteObject(bg);

      // 1084 outer cabinet 3D bevel highlight & shadow
      {
        HPEN hi = CreatePen(PS_SOLID, 2, RGB(225, 220, 208));
        HPEN lo = CreatePen(PS_SOLID, 2, RGB(120, 113, 101));
        HGDIOBJ op = SelectObject(mem, hi);
        MoveToEx(mem, 1, rc.bottom - 2, nullptr);
        LineTo(mem, 1, 1);
        LineTo(mem, rc.right - 2, 1);
        SelectObject(mem, lo);
        MoveToEx(mem, rc.right - 2, 1, nullptr);
        LineTo(mem, rc.right - 2, rc.bottom - 2);
        LineTo(mem, 1, rc.bottom - 2);
        SelectObject(mem, op);
        DeleteObject(hi);
        DeleteObject(lo);
      }

      UINT dpi = 96;
      if (auto pGetDpi = reinterpret_cast<UINT(WINAPI*)(HWND)>(
              GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"))) {
        UINT d = pGetDpi(hwnd);
        if (d >= 72 && d <= 384) dpi = d;
      }
      // ~3.0 cm x 3.0 cm picture in physical screen pixels (30 mm / 25.4 mm * dpi = 1.1811 * dpi)
      const int pic_3cm = std::clamp(static_cast<int>(std::round(dpi * (30.0 / 25.4))), 108, 168);

      HFONT ftitle = CreateFontW(-19, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
      HFONT fcard = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
      HFONT fsm = CreateFontW(-11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
      HFONT farrow = CreateFontW(-26, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 DEFAULT_PITCH | FF_SWISS, L"Segoe UI Symbol");

      // Top 1084 dark anthracite nameplate header plaque
      RECT hdr_plaque{14, 8, rc.right - 14, 42};
      fill_round(mem, hdr_plaque, 6, RGB(44, 42, 40), RGB(120, 113, 101), 1);
      SetBkMode(mem, TRANSPARENT);
      SelectObject(mem, ftitle);
      SetTextColor(mem, RGB(230, 224, 212));
      RECT hdr_rc{14, 8, rc.right - 14, 42};
      DrawTextW(mem, L"Amiga Model Selector \u2014 3D Rotating Cylinder", -1, &hdr_rc,
                DT_SINGLELINE | DT_CENTER | DT_VCENTER);

      const int cx = rc.right / 2;
      const int cy = 205;
      const double cyl_radius = std::max(280.0, rc.right * 0.36);

      // Draw 3D Cylinder top & bottom elliptical drum rims in 1084 chamfer tone
      HPEN rim_pen = CreatePen(PS_SOLID, 2, RGB(142, 135, 123));
      HBRUSH null_br = static_cast<HBRUSH>(GetStockObject(NULL_BRUSH));
      HGDIOBJ open = SelectObject(mem, rim_pen);
      HGDIOBJ obr = SelectObject(mem, null_br);
      Ellipse(mem, static_cast<int>(cx - cyl_radius - 20), cy - 148,
              static_cast<int>(cx + cyl_radius + 20), cy - 92);
      Ellipse(mem, static_cast<int>(cx - cyl_radius - 20), cy + 88,
              static_cast<int>(cx + cyl_radius + 20), cy + 144);
      SelectObject(mem, open);
      SelectObject(mem, obr);
      DeleteObject(rim_pen);

      // Collect visible facet cards around the front & back of the cylinder and painter-sort by depth (cos(theta))
      struct DrawItem {
        int idx;
        double theta;
        double depth;
      };
      std::vector<DrawItem> items;
      // Show 9 facets around the cylinder (-4..+4 around current angle, step = 22.5 degrees)
      int base_i = static_cast<int>(std::round(g_car.angle));
      for (int off = -4; off <= 4; ++off) {
        int raw_i = base_i + off;
        int m_idx = ((raw_i % kModelCount) + kModelCount) % kModelCount;
        double d_slot = raw_i - g_car.angle;
        double theta = d_slot * (3.14159265358979323846 / 7.2);  // ~25 deg per facet
        if ( std::fabs(theta) > 2.65) continue;
        items.push_back({m_idx, theta, std::cos(theta)});
      }
      std::sort(items.begin(), items.end(),
                [](const DrawItem& a, const DrawItem& b) { return a.depth < b.depth; });

      g_car.visible_cards.clear();
      for (const auto& it : items) {
        const auto& m = kModels[it.idx];
        double sin_t = std::sin(it.theta);
        double cos_t = it.depth;  // -1 (back of cylinder) .. +1 (front of cylinder)
        double norm_z = (cos_t + 1.0) * 0.5;  // 0..1

        int sx = cx + static_cast<int>( std::round(cyl_radius * sin_t));
        // Cylindrical perspective curve (cards curve upward slightly towards the back of the cylinder)
        int sy = cy - static_cast<int>(std::round((1.0 - cos_t) * 18.0));

        double scale = 0.52 + 0.48 * norm_z;
        // Cylindrical horizontal foreshortening
        double horiz_foreshorten = std::max(0.42, 0.35 + 0.65 * std::max(0.0, cos_t));
        int pic_w = std::max(46, static_cast<int>(std::round(pic_3cm * scale * horiz_foreshorten)));
        int pic_h = std::max(46, static_cast<int>(std::round(pic_3cm * scale)));

        int card_w = pic_w + static_cast<int>(std::round(34 * scale));
        int card_h = pic_h + static_cast<int>(std::round(82 * scale));

        RECT card_rc{sx - card_w / 2, sy - card_h / 2, sx + card_w / 2, sy + card_h / 2};
        double shade = 0.48 + 0.52 * norm_z;
        bool is_front = (it.idx == g_car.selected_idx && cos_t > 0.92);

        COLORREF c_bg = is_front ? RGB(225, 220, 208) : scale_rgb(205, 198, 182, shade);
        COLORREF c_edge = is_front ? RGB(30, 92, 184) : scale_rgb(120, 113, 101, shade);
        fill_round(mem, card_rc, static_cast<int>(12 * scale), c_bg, c_edge, is_front ? 2 : 1);

        // ~3cm x 3cm Model Picture at top of card
        int py = card_rc.top + static_cast<int>(std::round(10 * scale));
        RECT pic_rc{sx - pic_w / 2, py, sx + pic_w / 2, py + pic_h};
        draw_model_picture(mem, pic_rc, m, shade);

        // Model Name + Details underneath the 3cm x 3cm picture
        if (cos_t > -0.15) {
          SelectObject(mem, fcard);
          SetTextColor(mem, is_front ? RGB(28, 25, 22) : scale_rgb(48, 44, 38, shade));
          RECT name_rc{card_rc.left + 4, pic_rc.bottom + 4, card_rc.right - 4, pic_rc.bottom + 24};
          DrawTextW(mem, m.name, -1, &name_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS);

          SelectObject(mem, fsm);
          SetTextColor(mem, is_front ? RGB(30, 92, 184) : scale_rgb(40, 82, 148, shade));
          RECT badge_rc{card_rc.left + 4, name_rc.bottom, card_rc.right - 4, name_rc.bottom + 16};
          DrawTextW(mem, m.badge, -1, &badge_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS);

          if (scale > 0.76) {
            SetTextColor(mem, is_front ? RGB(74, 68, 60) : scale_rgb(88, 82, 74, shade));
            RECT det1_rc{card_rc.left + 4, badge_rc.bottom + 1, card_rc.right - 4, badge_rc.bottom + 17};
            DrawTextW(mem, m.details1, -1, &det1_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS);
            RECT det2_rc{card_rc.left + 4, det1_rc.bottom, card_rc.right - 4, det1_rc.bottom + 16};
            DrawTextW(mem, m.details2, -1, &det2_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS);
          }
        }

        if (cos_t > 0.0) {
          g_car.visible_cards.push_back({card_rc, it.idx});
        }
      }

      // Left & Right Horizontal Cylinder Scroll Arrows styled as 1084 push-buttons
      g_car.left_btn_rc = {18, cy - 34, 68, cy + 34};
      g_car.right_btn_rc = {rc.right - 68, cy - 34, rc.right - 18, cy + 34};
      fill_round(mem, g_car.left_btn_rc, 12, RGB(44, 42, 40), RGB(120, 113, 101), 2);
      fill_round(mem, g_car.right_btn_rc, 12, RGB(44, 42, 40), RGB(120, 113, 101), 2);
      SelectObject(mem, farrow);
      SetTextColor(mem, RGB(230, 224, 212));
      DrawTextW(mem, L"\u25C0", -1, &g_car.left_btn_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
      DrawTextW(mem, L"\u25B6", -1, &g_car.right_btn_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER);

      // Selected Model Summary Bar (1084 badge plaque style) + Action Buttons at bottom
      const auto& sel = kModels[std::clamp(g_car.selected_idx, 0, kModelCount - 1)];
      RECT info_box{84, rc.bottom - 96, rc.right - 84, rc.bottom - 48};
      fill_round(mem, info_box, 8, RGB(44, 42, 40), RGB(120, 113, 101), 1);
      SelectObject(mem, fcard);
      SetTextColor(mem, RGB(240, 235, 224));
      std::wstring sum1 = std::wstring(sel.name) + L"  [" + sel.badge + L"]";
      RECT s1_rc{info_box.left + 12, info_box.top + 5, info_box.right - 12, info_box.top + 25};
      DrawTextW(mem, sum1.c_str(), -1, &s1_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER);

      SelectObject(mem, fsm);
      SetTextColor(mem, RGB(196, 190, 178));
      std::wstring sum2 = std::wstring(sel.details1) + L"   \u2022   " + sel.details2;
      RECT s2_rc{info_box.left + 12, info_box.top + 25, info_box.right - 12, info_box.bottom - 4};
      DrawTextW(mem, sum2.c_str(), -1, &s2_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER);

      g_car.select_btn_rc = {cx - 170, rc.bottom - 40, cx + 30, rc.bottom - 8};
      g_car.cancel_btn_rc = {cx + 44, rc.bottom - 40, cx + 170, rc.bottom - 8};
      fill_round(mem, g_car.select_btn_rc, 7, RGB(30, 92, 184), RGB(18, 56, 120), 2);
      fill_round(mem, g_car.cancel_btn_rc, 7, RGB(178, 171, 156), RGB(114, 108, 96), 1);
      SelectObject(mem, fcard);
      SetTextColor(mem, RGB(250, 255, 250));
      DrawTextW(mem, L"Select && Boot Model", -1, &g_car.select_btn_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
      SetTextColor(mem, RGB(36, 33, 29));
      DrawTextW(mem, L"Close", -1, &g_car.cancel_btn_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER);

      DeleteObject(ftitle);
      DeleteObject(fcard);
      DeleteObject(fsm);
      DeleteObject(farrow);

      BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
      SelectObject(mem, obmp);
      DeleteObject(bmp);
      DeleteDC(mem);
      EndPaint(hwnd, &ps);
      return 0;
    }

    case WM_CLOSE:
      ShowWindow(hwnd, SW_HIDE);
      return 0;

    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

inline void open_window(HWND owner, int current_model_cmd_id, std::function<void(int)> on_select) {
  g_car.on_select = std::move(on_select);
  for (int i = 0; i < kModelCount; ++i) {
    if (kModels[i].cmd_id == current_model_cmd_id) {
      g_car.selected_idx = i;
      g_car.angle = static_cast<double>(i);
      g_car.target_angle = static_cast<double>(i);
      break;
    }
  }

  if (g_car.hwnd) {
    ShowWindow(g_car.hwnd, SW_SHOW);
    SetForegroundWindow(g_car.hwnd);
    InvalidateRect(g_car.hwnd, nullptr, FALSE);
    return;
  }

  static bool registered = false;
  if (!registered) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = carousel_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"A500ModelCarouselWnd";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    RegisterClassW(&wc);
    registered = true;
  }

  RECT wr{0, 0, 940, 480};
  const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
  AdjustWindowRect(&wr, style, FALSE);
  g_car.hwnd = CreateWindowExW(
      0, L"A500ModelCarouselWnd",
      L"Select Amiga Model (3D Rotating Cylinder Carousel)", style,
      CW_USEDEFAULT, CW_USEDEFAULT, wr.right - wr.left, wr.bottom - wr.top,
      owner, nullptr, GetModuleHandleW(nullptr), nullptr);
  SetTimer(g_car.hwnd, 1, 16, nullptr);
  ShowWindow(g_car.hwnd, SW_SHOW);
  SetFocus(g_car.hwnd);
}

}  // namespace a500::carousel
