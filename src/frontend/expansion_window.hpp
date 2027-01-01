#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "a500/a3000_hw.hpp"
#include "a500/machine.hpp"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace a500::expwin {

struct CmdIds {
  int side_hd = 2000;
  int side_a530 = 2001;
  int side_none = 2002;
  int fpu = 2003;
  int a530_ram = 2010;
  int a530_clk = 2020;
  int pc286 = 2030;
  int a600_acc_none = 2040;
  int a600_acc_a620 = 2041;
  int a600_acc_a630 = 2042;
  int a600_acc_viper = 2043;
  int a620_ram = 2050;
  int a630_clk33 = 2060;
  int a630_clk50 = 2061;
  int a630_ram = 2070;
  int cdtv_fmv = 2080;
  int cdtv_ext_floppy = 2081;
  int mmu_maprom = 2082;
  int cd32_ext_floppy = 2083;
  int pcmcia_none = 2090;
  int pcmcia_sram1 = 2091;
  int pcmcia_sram2 = 2092;
  int pcmcia_sram4 = 2093;
  int pcmcia_flash1 = 2094;
  int pcmcia_flash2 = 2095;
  int pcmcia_flash4 = 2096;
  int pcmcia_wifi = 2097;
  int pcmcia_flash_file = 2098;
  int side_a570 = 2100;
  int a570_ram_2mb = 2101;
  int a570_util_disk = 2102;
  int a3000_clk16 = 2110;
  int a3000_clk25 = 2111;
  int a3000_clk33 = 2112;
  int a3000_chip1 = 2115;
  int a3000_chip2 = 2116;
  int a3000_fast2 = 2120;
  int a3000_fast4 = 2121;
  int a3000_fast8 = 2122;
  int a3000_fast16 = 2123;
  int a3000_z3_0 = 2130;
  int a3000_z3_8 = 2131;
  int a3000_z3_16 = 2132;
  int a3000_z3_32 = 2133;
  int a3000_z3_64 = 2134;
  int amber_flicker = 2140;
  int hd_floppy = 2141;
  int a3000_tiga = 2142;
  int a3000_tape_file = 2143;
  int mo_attach = 2144;
  int mo_eject = 2145;
  int a3k_acc_none = 2200;
  int a3k_acc_mhz25 = 2210;
  int a3k_acc_ram0 = 2220;
  int a3k_disk_gforce = 2230;
  int a3k_disk_apollo = 2231;
  int a3k_disk_a3640 = 2232;
  int a1000_a1050 = 2240;
  int a1000_fast_none = 2241;
  int a1000_fast_micron = 2242;
  int a1000_fast_garg10 = 2243;
  int a500_trap_none = 2250;
  int a500_trap_a501 = 2251;
  int a500_trap_a501p = 2252;
  int a500_trap_mtec2m = 2253;
  int a500_fast_none = 2254;
  int a500_fast_micron = 2255;
  int a500_fast_exp2 = 2256;
  int a500_fast_exp4 = 2257;
  int a500_fast_exp8 = 2258;
  int exp8000_cpu00 = 2260;
  int exp8000_cpu10 = 2261;
  int exp8000_fpu_none = 2262;
  int exp8000_fpu12 = 2263;
  int exp8000_fpu16 = 2264;
  int exp8000_fpu25 = 2265;
  int a500_a562_rtc = 2266;
  int a601_none = 2270;
  int a601_512 = 2271;
  int a601_1024 = 2272;
  int z2_ram_none = 2280;
  int z2_ram_a2052 = 2281;
  int z2_ram_a2058_2 = 2282;
  int z2_ram_a2058_4 = 2283;
  int z2_ram_a2058_8 = 2284;
  int a2232_enable = 2285;
  int a2232_out_file = 2286;
  int a2232_in_file = 2287;
  int a2232_disk = 2288;
  int a1200_acc_none = 2290;
  int a1200_acc_vampire = 2291;
  int a1200_vamp_ram16 = 2292;
  int a1200_vamp_ram32 = 2293;
  int a1200_vamp_ram64 = 2294;
  int a1200_vamp_ram128 = 2295;
  int a4k_acc_none = 2350;
  int a4k_acc_ram0 = 2370;
  int a4k_acc_mhz25 = 2380;
  int a4k_fast2 = 2390;
  int cs_cpu_040 = 2400;
  int cs_cpu_060 = 2401;
  int ppc_mhz_150 = 2402;
  int ppc_mhz_180 = 2403;
  int ppc_mhz_200 = 2404;
  int ppc_mhz_233 = 2405;
  int cvppc_enable = 2406;
  int accel_scsi_enable = 2407;
  int scsi_hd0_attach = 2410;
  int scsi_hd0_detach = 2411;
  int scsi_hd1_attach = 2412;
  int scsi_hd1_detach = 2413;
  int mk_scsi_hdf_40 = 2415;
  int drv_gvp4040 = 2420;
  int drv_gvp4060 = 2421;
  int drv_blizz4030 = 2422;
  int drv_csmk1 = 2423;
  int drv_csmk2 = 2424;
  int drv_csmk3 = 2425;
  int drv_csppc = 2426;
  int drv_cvppc = 2427;
  int drv_powerup = 2428;
  int man_gvp4040 = 2430;
  int man_gvp4060 = 2431;
  int man_blizz4030 = 2432;
  int man_csmk1 = 2433;
  int man_csmk2 = 2434;
  int man_csmk3 = 2435;
  int man_csppc = 2436;
  int man_cvppc = 2437;
  int man_powerup = 2438;
  int a1200_acc_blizzppc = 2445;
  int a1200_vamp_ram4 = 2446;
  int a1200_vamp_ram8 = 2447;
  int a1200_vamp_ram256 = 2448;
  int blizzppc_68k_lc040 = 2450;
  int blizzppc_68k_040 = 2451;
  int blizzppc_68k_060 = 2452;
  int blizzppc_603e_160 = 2453;
  int blizzppc_603e_200 = 2454;
  int blizzppc_603e_240 = 2455;
  int blizzppc_603e_250 = 2456;
  int blizzppc_mhz_25 = 2457;
  int drv_blizzppc = 2463;
  int man_blizzppc = 2464;
  int cbm_scsi_none = 2470;
  int cbm_scsi_a2090 = 2471;
  int cbm_scsi_a2090a = 2472;
  int cbm_scsi_a2090b = 2473;
  int cbm_scsi_a2091 = 2474;
  int cbm_scsi_a4091 = 2475;
  int a2091_ram0 = 2476;
  int a2091_ram512 = 2477;
  int a2091_ram1024 = 2478;
  int a2091_ram2048 = 2479;
  int cdtv_scsi = 2480;
  int a570_scsi = 2481;
  int a2031_video = 2482;
  int a520_mod = 2483;
  int cd32_fmv = 2484;
  int drv_cbm_a2090 = 2490;
  int man_cbm_a2090 = 2500;
  int man_cbm_a2031 = 2507;
  int man_cbm_a520 = 2508;
  int man_cbm_cd32_fmv = 2509;
  int a3k_acc_extra_base = 2510;  // 2510..2513 -> a3000_accel = 10..13
  int a3k_acc_drv0 = 2520;
  int a3k_acc_drv1 = 2521;
  int a3k_acc_pkg = 2522;
  int a3k_acc_man = 2523;
  int a3k_acc_pdf = 2524;
  int micronik_z3i_enable = 2530;
  int micronik_z3i_ram0 = 2531;  // 2531..2534 -> 0, 2, 4, 8 MB
  int micronik_z3i_scsi = 2535;
  int micronik_z3i_drv0 = 2536;
  int micronik_z3i_dms1 = 2537;
  int micronik_z3i_man = 2538;
  int micronik_z3i_pdf1 = 2539;
  int micronik_z3i_pdf2 = 2540;
  int rtg_mount_prom_lha = 2541;
  int rtg_mount_voodoo_lha = 2542;
  int rtg_mount_warp3d_lha = 2543;
  int rtg_mount_warp3d_ppc = 2544;
  int rtg_insert_warp3d_adf = 2545;
  int rtg_insert_p96_adf = 2546;
  int rtg_insert_cgx3_adf = 2547;
  int rtg_insert_cgx4_adf = 2548;
  int rtg_mount_cgx3_lha = 2549;
  int a4k_acc_extra_base = 2550;  // 2550..2558 -> a4000_accel = 12..20
  int a4k_acc_drv0 = 2560;
  int a4k_acc_drv1 = 2561;
  int a4k_acc_pkg = 2562;
  int a4k_acc_man = 2563;
  int a4k_acc_pdf = 2564;
  int rtg_card_none = 2600;
  int rtg_vram_def = 2730;
  int rtg_vram_1 = 2731;
  int rtg_vram_2 = 2732;
  int rtg_vram_4 = 2733;
  int rtg_vram_8 = 2734;
  int rtg_vram_16 = 2735;
  int rtg_vram_32 = 2736;
  int rtg_vram_64 = 2737;
  int rtg_insert_drv0 = 2640;
  int rtg_insert_drv1 = 2641;
  int rtg_mount_lha_p2 = 2642;
  int rtg_mount_lha_p4 = 2643;
  int rtg_mount_lha_ret = 2644;
  int rtg_view_manual = 2645;
  int rtg_view_pdf = 2646;
  int rtg_open_folder = 2647;
  int rtg_mount_lha_saga = 2648;
  int rtg_mount_lha_p96 = 2649;
  int net_card_none = 2800;
  int net_a2065_emu = 2839;
  int net_a560_ram0 = 2920;
  int net_a560_ram512 = 2921;
  int net_a560_ram1024 = 2922;
  int net_qnet1200_ram0 = 2923;
  int net_qnet1200_ram2 = 2924;
  int net_qnet1200_ram4 = 2925;
  int net_qnet1200_ram8 = 2926;
  int net_qnet1200_fpu = 2927;
  int net_insert_drv0 = 2840;
  int net_insert_drv1 = 2841;
  int net_mount_lha_ariadne = 2842;
  int net_mount_lha_ariadne2 = 2843;
  int net_mount_lha_quicknet = 2844;
  int net_view_manual = 2845;
  int net_view_pdf = 2846;
  int scsi_card_none = 5000;
  int scsi_card_ram0 = 5230;
  int scsi_card_ram2 = 5231;
  int scsi_card_ram4 = 5232;
  int scsi_card_ram8 = 5233;
  int scsi_card_drv0 = 5240;
  int scsi_card_drv1 = 5241;
  int scsi_card_pkg = 5242;
  int scsi_card_man = 5243;
  int scsi_card_pdf = 5244;
  int catweasel_mount_df0 = 5245;
  int catweasel_mount_df1 = 5246;
  int catweasel_mount_sample = 5247;
  int ram_card_none = 6000;
  int ram_card_sz0 = 6430;
  int ram_card_pcmcia = 6440;
  int ram_card_fpu = 6441;
  int ram_card_fpu_mhz0 = 6442;
  int ram_card_drv0 = 6450;
  int ram_card_drv1 = 6451;
  int ram_card_pkg = 6452;
  int ram_card_man = 6453;
  int ram_card_pdf = 6454;
  int audio_card_none = 7000;
  int audio_src_mic = 7140;
  int audio_src_tone = 7141;
  int audio_src_paula = 7142;
  int audio_gain_50 = 7145;
  int audio_gain_100 = 7146;
  int audio_gain_150 = 7147;
  int audio_gain_200 = 7148;
  int audio_drv0 = 7150;
  int audio_drv1 = 7151;
  int audio_pkg = 7152;
  int audio_man = 7153;
  int audio_pdf = 7154;
  int misc_proc_none = 8000;      // 8000 = None, 8001..8220 = MiscProcCard 1..220 (amiscproc + a500proc + a2000proc + a1200proc + a4000proc + fpu + pistorm)
  int misc_proc_mhz0 = 8250;      // 8250..8259 = 7, 14, 17, 20, 25, 30, 40, 50, 66, 100 MHz
  int misc_proc_ram0 = 8260;      // 8260..8270 = 0, 1, 2, 4, 8, 11, 16, 32, 64, 128, 256 MB
  int misc_proc_fpu = 8271;
  int misc_proc_drv0 = 8272;
  int misc_proc_drv1 = 8273;
  int misc_proc_pkg = 8274;
  int misc_proc_man = 8275;
  int misc_proc_pdf = 8276;
  int usbio_none = 8300;          // 8300 = None, 8301..8318 = UsbIoCard 1..18 (6 USB + 12 Multi-I/O)
  int usbio_usb_attach = 8320;
  int usbio_usb_detach = 8321;
  int usbio_drv0 = 8322;
  int usbio_drv1 = 8323;
  int usbio_pkg = 8324;
  int usbio_man = 8325;
  int usbio_pdf = 8326;
  int exp_win_add = 8400;        // 'ATTACH': attach expansions without reset and return to emulation
  int exp_win_add_reset = 8401;  // 'ATTACH & RESET': reset keeping added expansions and return to emulation
  int exp_win_restore = 8402;    // 'RESTORE': restore machine back to default and reset emulation
  int exp_win_cancel = 8403;     // 'CANCEL': discard un-attached changes and close window
  int exp_win_snapshot = 8404;   // 'SNAPSHOT (DEFAULT)': save exact setup as default for next load
  int bridge_none = 8500;        // 8500 = None, 8501..8524 = BridgeBoardCard 1..24 (amiga.resource.cx/dir/bridge)
  int bridge_pc_hd_c = 8530;
  int bridge_pc_hd_freedos = 8531;
  int bridge_pc_host_d = 8532;
  int bridge_pc_cdrom_e = 8533;
  int bridge_open_console = 8534;
  int bridge_drv0 = 8535;
  int bridge_drv1 = 8536;
  int bridge_pkg = 8537;
  int bridge_man = 8538;
  int bridge_pdf = 8539;
  int amiga_host_folder_attach = 8540;
  int amiga_host_folder_detach = 8541;
  int zz9000_enable_suite = 8550;
  int zz9000ax_toggle = 8551;
  int zz9000_mount_lha = 8552;
  int zz9000_insert_adf0 = 8553;
  int zz9000_pdf_main = 8554;
  int zz9000_pdf_ax = 8555;
  int zz9000_pdf_a500 = 8556;
  int pistorm_enable_suite = 8560;
  int pistorm_insert_adf0 = 8561;
  int pistorm_mount_tools = 8562;
  int pistorm_open_sd = 8563;
  int pistorm_pdf_man = 8564;
  int pistorm_txt_man = 8565;
  int coffin_mount_adf0 = 8566;
  int coffin_attach_hd = 8567;
  int misc_exp_none = 8600;       // 8600 = None, 8601..8708 = MiscExpansionCard 1..108 (amiga.resource.cx/dir/misc + tablets + smartport)
  int misc_exp_drv0 = 8710;
  int misc_exp_drv1 = 8711;
  int misc_exp_pkg = 8712;
  int misc_exp_man = 8713;
  int misc_exp_pdf = 8714;
  int misc_exp_freeze = 8715;
  int misc_exp_smart_gain0 = 8716;
  int misc_exp_smart_gain1 = 8717;
  int misc_exp_smart_gain2 = 8718;
  int misc_exp_smart_dual_trig = 8719;
  int misc_exp_smart_mouse0 = 8720;
  int misc_exp_smart_mouse1 = 8721;
  int misc_exp_smart_mouse2 = 8722;
  int misc_exp_smart_center_trim = 8723;
  int sys_board_none = 8750;      // 8750 = None, 8751..8761 = AmigaSystemBoard 1..11 (amiga.resource.cx/dir/system)
  int sys_board_coin1 = 8770;
  int sys_board_coin2 = 8771;
  int sys_board_start1 = 8772;
  int sys_board_start2 = 8773;
  int sys_board_service = 8774;
  int sys_board_next_slot = 8775;
  int sys_board_browse_rom = 8776;
  int sys_board_def_rom = 8777;
  int sys_board_drv0 = 8778;
  int sys_board_drv1 = 8779;
  int sys_board_man = 8780;
  int sys_board_pdf = 8781;
  int sys_board_zip = 8782;
  int busboard_none = 8800;       // 8800 = None, 8801..8812 = PciBusBoard 1..12
  int busboard_drv0 = 8815;
  int busboard_drv1 = 8816;
  int busboard_pkg = 8817;
  int busboard_man = 8818;
  int busboard_pdf = 8819;
  int pci_gpu_none = 8820;        // 8820 = None, 8821..8825 = PCI Slot 0 GPU 1..5
  int pci_snd_none = 8830;        // 8830 = None, 8831..8833 = PCI Slot 1 Sound 1..3
  int pci_net_none = 8840;        // 8840 = None, 8841..8843 = PCI Slot 2 Network 1..3
  int pci_usb_none = 8850;        // 8850 = None, 8851..8853 = PCI Slot 3 USB/IDE/TV 1..3
  int sec_exp_base = 8860;        // 8860..8865 = Secondary Expansion bit toggles 0..5
  int chipset_inspector = 8990;   // Chipset, Memory Architecture & AutoConfig Board Inspector
  int rom_set_base = 1700;
  int rom_built_base = 1710;
  int open_model_carousel = 2440;
  int gvp_ram_0 = 1510;
  int gvp_ram_2 = 1511;
  int gvp_ram_4 = 1512;
  int gvp_ram_8 = 1513;
  int slow_ram = 1500;
  int browse_exp_rom = 2720;
  int model_a2500a_20 = 1057;
  int model_a2500a_30 = 1058;
  int model_a2500b_20 = 1059;
  int model_a2500b_30 = 1060;
};

struct PopupChoice {
  int cmd_id = 0;
  std::wstring label;
  bool checked = false;
};

struct HitZone {
  RECT rc{};
  int cmd_id = 0;  // >0 = direct WM_COMMAND, <0 = open popup menu index (-cmd_id - 1)
  bool active = false;
  int style = 0;   // 0=pill, 1=dropdown, 2=action-btn (green/blue), 3=rom-btn
  std::wstring text;
};

struct PopupMenuSpec {
  std::vector<PopupChoice> items;
  RECT anchor_rc{};
};

struct ExpWinState {
  HWND hwnd = nullptr;
  HWND owner = nullptr;
  const Config* cfg = nullptr;
  std::function<Machine*()> get_mac;
  std::function<std::wstring()> get_model_name;
  std::function<void(int)> exec_cmd;
  int scroll_y = 0;
  int content_h = 800;
  std::vector<HitZone> hits;
  std::vector<PopupMenuSpec> popups;
};

inline ExpWinState g_exp;
inline constexpr CmdIds kIds{};

inline std::wstring widen_utf8(const std::string& s) {
  if (s.empty()) return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
  if (!w.empty() && w.back() == L'\0') w.pop_back();
  return w;
}

inline std::wstring short_filename(const std::string& p, const wchar_t* fallback) {
  if (p.empty()) return fallback;
  std::error_code ec;
  auto fn = std::filesystem::path(widen_utf8(p)).filename().wstring();
  return fn.empty() ? fallback : fn;
}

inline void fill_rrect(HDC dc, const RECT& r, int rad, COLORREF fill, COLORREF border, int bw = 1) {
  HBRUSH br = CreateSolidBrush(fill);
  HPEN pen = CreatePen(PS_SOLID, bw, border);
  HGDIOBJ obr = SelectObject(dc, br);
  HGDIOBJ open = SelectObject(dc, pen);
  RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
  SelectObject(dc, obr);
  SelectObject(dc, open);
  DeleteObject(br);
  DeleteObject(pen);
}

inline void render_and_build_hits(HDC dc, int client_w, int client_h, bool paint_mode) {
  g_exp.hits.clear();
  g_exp.popups.clear();
  if (!g_exp.cfg) return;
  const Config& c = *g_exp.cfg;

  HFONT f_title = CreateFontW(-19, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
  HFONT f_sec = CreateFontW(-15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
  HFONT f_lbl = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
  HFONT f_sub = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

  HDC meas_dc = dc ? dc : CreateCompatibleDC(nullptr);

  if (paint_mode) {
    RECT bg{0, 0, client_w, client_h};
    HBRUSH bbr = CreateSolidBrush(RGB(190, 184, 169));
    FillRect(dc, &bg, bbr);
    DeleteObject(bbr);
    SetBkMode(dc, TRANSPARENT);
  }

  const int pad_x = 16;
  const int card_w = std::max(560, client_w - pad_x * 2 - 8);
  const int card_left = pad_x;
  const int card_right = pad_x + card_w;
  const int row_x0 = card_left + 196;
  const int row_xmax = card_right - 14;
  int y = 14 - g_exp.scroll_y;

  // Header Banner: Active Model + Change Model Button (1084 Nameplate Plaque style)
  {
    RECT hdr{card_left, y, card_right, y + 60};
    if (paint_mode) {
      fill_rrect(dc, hdr, 10, RGB(44, 42, 40), RGB(120, 113, 101), 1);
      SelectObject(dc, f_title);
      SetTextColor(dc, RGB(240, 235, 224));
      std::wstring mname = g_exp.get_model_name ? g_exp.get_model_name() : L"Amiga";
      std::wstring htxt = L"Expansions for " + mname;
      RECT tr{hdr.left + 16, hdr.top + 8, hdr.right - 180, hdr.top + 34};
      DrawTextW(dc, htxt.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

      SelectObject(dc, f_sub);
      SetTextColor(dc, RGB(196, 190, 178));
      RECT sr{hdr.left + 16, hdr.top + 34, hdr.right - 180, hdr.bottom - 6};
      DrawTextW(dc, L"Ordered hardware expansions compatible with the active Amiga model only.",
                -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    RECT mbtn{hdr.right - 166, hdr.top + 14, hdr.right - 14, hdr.bottom - 14};
    g_exp.hits.push_back({mbtn, kIds.open_model_carousel, false, 2, L"Change Model..."});
    if (paint_mode) {
      fill_rrect(dc, mbtn, 7, RGB(30, 92, 184), RGB(115, 175, 245), 1);
      SelectObject(dc, f_lbl);
      SetTextColor(dc, RGB(255, 255, 255));
      DrawTextW(dc, L"Change Model...", -1, &mbtn, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    y += 72;
  }

  int sec_order = 1;
  bool dry_pass = false;

  auto draw_row_label = [&](int ry, const wchar_t* text) {
    if (dry_pass || !paint_mode) return;
    SelectObject(dc, f_lbl);
    SetTextColor(dc, RGB(48, 44, 38));
    RECT r{card_left + 14, ry, row_x0 - 6, ry + 26};
    DrawTextW(dc, text, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
  };

  // Automatic row-wrapping pill helper: measures exact text width so labels never clip, and wraps cleanly onto a new line whenever rx + btn_w > row_xmax
  auto add_pill = [&](int& rx, int& ry, int w, const wchar_t* text, int cmd_id, bool active, int style = 0) {
    int needed_w = w;
    if (meas_dc && text && text[0]) {
      SelectObject(meas_dc, f_lbl);
      SIZE tsz{};
      if (GetTextExtentPoint32W(meas_dc, text, lstrlenW(text), &tsz)) {
        needed_w = std::max(w, static_cast<int>(tsz.cx) + 22);
      }
    }
    int btn_w = std::min(needed_w, std::max(60, row_xmax - row_x0));
    if (rx > row_x0 && rx + btn_w > row_xmax) {
      rx = row_x0;
      ry += 32;
    }
    RECT r{rx, ry, rx + btn_w, ry + 26};
    if (!dry_pass) {
      g_exp.hits.push_back({r, cmd_id, active, style, text});
      if (paint_mode) {
        COLORREF fill = active ? RGB(30, 92, 184)
                               : (style == 2 ? RGB(44, 118, 64)
                                             : (style == 3 ? RGB(64, 60, 56) : RGB(224, 218, 204)));
        COLORREF edge = active ? RGB(18, 56, 120)
                               : (style == 2 ? RGB(26, 78, 40)
                                             : (style == 3 ? RGB(38, 36, 33) : RGB(130, 122, 108)));
        COLORREF tcol = (active || style == 2 || style == 3) ? RGB(255, 255, 255) : RGB(36, 33, 29);
        fill_rrect(dc, r, 6, fill, edge, active ? 2 : 1);
        SelectObject(dc, f_lbl);
        SetTextColor(dc, tcol);
        RECT tr{r.left + 6, r.top, r.right - 6, r.bottom};
        DrawTextW(dc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
      }
    }
    rx += btn_w + 6;
  };

  auto add_dropdown = [&](int rx, int& ry, int w, const std::wstring& cur_label,
                          std::vector<PopupChoice> choices) {
    int needed_w = w;
    if (meas_dc && !cur_label.empty()) {
      SelectObject(meas_dc, f_lbl);
      SIZE tsz{};
      if (GetTextExtentPoint32W(meas_dc, cur_label.c_str(), static_cast<int>(cur_label.size()), &tsz)) {
        needed_w = std::max(w, static_cast<int>(tsz.cx) + 46);
      }
    }
    int box_w = std::min(needed_w, std::max(160, row_xmax - rx));
    RECT r{rx, ry, rx + box_w, ry + 28};
    if (!dry_pass) {
      int p_idx = static_cast<int>(g_exp.popups.size());
      g_exp.popups.push_back({std::move(choices), r});
      g_exp.hits.push_back({r, -(p_idx + 1), false, 1, cur_label});
      if (paint_mode) {
        fill_rrect(dc, r, 6, RGB(236, 230, 218), RGB(120, 113, 101), 1);
        SelectObject(dc, f_lbl);
        SetTextColor(dc, RGB(32, 29, 25));
        RECT tr{r.left + 10, r.top, r.right - 26, r.bottom};
        DrawTextW(dc, cur_label.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        RECT ar{r.right - 24, r.top, r.right - 6, r.bottom};
        SetTextColor(dc, RGB(30, 92, 184));
        DrawTextW(dc, L"\u25BC", -1, &ar, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      }
    }
  };

  // Two-pass dynamic section container: measures wrapped content height first, draws rounded card, then draws controls.
  auto draw_section = [&](const wchar_t* title, const wchar_t* subtitle, auto&& body_fn) {
    int ry_measure = y + 54;
    dry_pass = true;
    body_fn(ry_measure);
    dry_pass = false;

    int sec_h = std::max(88, (ry_measure - y) + 40);
    RECT rc{card_left, y, card_right, y + sec_h};
    if (paint_mode) {
      fill_rrect(dc, rc, 10, RGB(205, 198, 182), RGB(130, 122, 108), 1);
      wchar_t badge[16];
      wsprintfW(badge, L"#%d", sec_order);
      RECT brc{rc.left + 12, rc.top + 10, rc.left + 44, rc.top + 32};
      fill_rrect(dc, brc, 6, RGB(44, 42, 40), RGB(120, 113, 101), 1);
      SelectObject(dc, f_lbl);
      SetTextColor(dc, RGB(240, 235, 224));
      DrawTextW(dc, badge, -1, &brc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

      SelectObject(dc, f_sec);
      SetTextColor(dc, RGB(32, 29, 25));
      RECT tr{rc.left + 52, rc.top + 9, rc.right - 14, rc.top + 31};
      DrawTextW(dc, title, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

      if (subtitle && subtitle[0]) {
        SelectObject(dc, f_sub);
        SetTextColor(dc, RGB(88, 82, 74));
        RECT sr{rc.left + 52, rc.top + 30, rc.right - 14, rc.top + 48};
        DrawTextW(dc, subtitle, -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
      }
    }
    ++sec_order;

    int ry_draw = y + 54;
    body_fn(ry_draw);
    y += sec_h + 12;
  };

  const bool is_a500_series = !c.a1000 && !c.a1500 && !c.a2000 && c.a2500 == 0 && !c.a600 &&
                              !c.a1200 && !c.walker && !c.cdtv && !c.cd32 && c.a3000 == 0 && c.a4000 == 0 &&
                              c.pegasos2 == 0 && c.sam460 == 0;
  const int eff_busboard_id = (c.busboard_card > 0) ? c.busboard_card : ((c.a1200 && c.micronik_z3i) ? 1 : 0);
  const auto* cur_busboard = PciBusBoard::card_info(eff_busboard_id);
  const bool busboard_ok = cur_busboard &&
                           PciBusBoard::is_compatible(eff_busboard_id, is_a500_series, c.a1200 || c.walker,
                                                      c.a1500 || c.a2000 || c.a2500 != 0,
                                                      c.a3000 != 0, c.a4000 != 0);
  const bool bus_z2 = (c.a1200 && c.micronik_z3i) || (busboard_ok && cur_busboard->provides_z2);
  const bool bus_z3 = (c.a1200 && c.micronik_z3i) || (busboard_ok && cur_busboard->provides_z3);
  const bool bus_pci = (c.a1200 && c.micronik_z3i) || (busboard_ok && cur_busboard->provides_pci) ||
                       c.misc_proc_card == 160 || Machine::is_voodoo_rtg_card(c.rtg_card);
  const bool is_z2_box = c.a1500 || c.a2000 || c.a2500 != 0 || bus_z2;
  const bool is_z3_box = c.a3000 != 0 || c.a4000 != 0 || bus_z3;

  // ==========================================================================
  // 0. GENESI / bPlan PEGASOS II (PowerPC G3 / G4) — Radeon AGP + DDR RAM Only
  // ==========================================================================
  if (c.pegasos2 != 0) {
    draw_section(L"AGP Graphics Card (ATI Radeon RV280)",
                 L"Select the AGP 4x Radeon graphics card installed in the Pegasos II AGP slot",
                 [&](int& ry) {
                   draw_row_label(ry, L"AGP Radeon Card:");
                   int rx = row_x0;
                   add_pill(rx, ry, 250, L"ATI Radeon 9200 (RV280 AGP, 128 MB)", 2940, !c.pegasos2_radeon9250);
                   add_pill(rx, ry, 250, L"ATI Radeon 9250 (RV280 AGP, 128 MB)", 2941, c.pegasos2_radeon9250);
                 });

    draw_section(L"System DDR Memory (Marvell MV64361)",
                 L"Pegasos II PC2100 DDR SDRAM capacity (512 MB or 1 GB)",
                 [&](int& ry) {
                   draw_row_label(ry, L"DDR RAM Size:");
                   int rx = row_x0;
                   add_pill(rx, ry, 180, L"512 MB DDR SDRAM", 2942, c.pegasos2_ram_mb != 1024);
                   add_pill(rx, ry, 195, L"1 GB (1024 MB) DDR SDRAM", 2943, c.pegasos2_ram_mb == 1024);
                 });

    draw_section(L"Standard Built-In Pegasos II Hardware",
                 L"Onboard Marvell Discovery II MV64361 + VIA VT8231 peripherals (always standard)",
                 [&](int& ry) {
                   auto info_row = [&](const wchar_t* lbl, const wchar_t* val) {
                     draw_row_label(ry, lbl);
                     if (!dry_pass && paint_mode) {
                       SelectObject(dc, f_lbl);
                       SetTextColor(dc, RGB(34, 86, 52));
                       RECT r{row_x0, ry, row_xmax, ry + 24};
                       DrawTextW(dc, val, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                     }
                     ry += 26;
                   };
                   info_row(L"ATA-100 IDE:", L"Dual-channel E-IDE (max 4 drives: HD / CD-ROM / CD-RW) — Standard");
                   info_row(L"Floppy Drive:", L"Single 3.5\" Floppy Drive (1.44 MB PC / 1.76 MB Amiga HD) — Standard");
                   info_row(L"Networking:", L"Built-in MV64361 Gigabit + VIA Rhine II 10/100 Ethernet + bsdsocket.library v4.1");
                   info_row(L"I/O & Slots:", L"3x 32-bit PCI Slots, Host PS/2 Keyboard & Mouse, COM1 Serial File, LPT1 Printer");
                 });
  } else if (c.sam460 != 0) {
    draw_section(L"Graphics Output (Integrated SM502 or PCIe x4 Radeon HD 4650)",
                 L"Select Silicon Motion SM502 (64 MB VRAM) or ATI Radeon HD 4650 on PCIe x4 (x16 mechanical)",
                 [&](int& ry) {
                   draw_row_label(ry, L"Graphics Card:");
                   int rx = row_x0;
                   add_pill(rx, ry, 185, L"SM502 Onboard (64 MB)", 2950, c.sam460_gfx == 0);
                   add_pill(rx, ry, 200, L"Radeon HD 4650 (512 MB)", 2951, c.sam460_gfx == 1);
                   add_pill(rx, ry, 185, L"Radeon HD 4650 (1 GB)", 2952, c.sam460_gfx == 2);
                 });

    draw_section(L"AMCC PowerPC 460EX Clock & Audio / PCIe x1 Mux",
                 L"PPC460EX (1.10 / 1.15 GHz, 256 KB L2) — PCIe x1 slot is mutually exclusive with onboard SATA2",
                 [&](int& ry) {
                   draw_row_label(ry, L"PPC460EX Clock:");
                   int rx = row_x0;
                   add_pill(rx, ry, 150, L"1.10 GHz (1100 MHz)", 2953, c.sam460_cpu_mhz == 1100);
                   add_pill(rx, ry, 150, L"1.15 GHz (1150 MHz)", 2954, c.sam460_cpu_mhz != 1100);
                   ry += 34;
                   draw_row_label(ry, L"Audio / PCIe x1:");
                   rx = row_x0;
                   const bool envy = (c.sam460 == 2) || c.sam460_envy24ht;
                   add_pill(rx, ry, 265, L"Realtek ALC655 5.1 + Onboard SATA2", 2955, !envy);
                   add_pill(rx, ry, 285, L"Envy24HT PCIe x1 Audio (Disables SATA2)", 2956, envy);
                 });

    draw_section(L"32-Bit / 33 MHz 3.3V PCI SATA Controller (Optional .HDF HD1 / HD2)",
                 L"Silicon Image PCI SATA card for attaching optional .hdf hard drives (hd1/hd2) & CD/DVD",
                 [&](int& ry) {
                   draw_row_label(ry, L"PCI SATA Card:");
                   int rx = row_x0;
                   add_pill(rx, ry, 235, L"Silicon Image SiI3512 (2-Port SATA)", 2957, c.sam460_sata_card == 0);
                   add_pill(rx, ry, 235, L"Silicon Image SiI3114 (4-Port SATA)", 2958, c.sam460_sata_card == 1);
                 });

    draw_section(L"Standard Built-In AmigaOne 500 / Sam460 Hardware",
                 L"2 GB DDR2 SDRAM, 500 GB AmigaOne/ Host Folder HD0, Gigabit Ethernet, Serial & USB Printer",
                 [&](int& ry) {
                   auto info_row = [&](const wchar_t* lbl, const wchar_t* val) {
                     draw_row_label(ry, lbl);
                     if (!dry_pass && paint_mode) {
                       SelectObject(dc, f_lbl);
                       SetTextColor(dc, RGB(34, 86, 52));
                       RECT r{row_x0, ry, row_xmax, ry + 24};
                       DrawTextW(dc, val, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                     }
                     ry += 26;
                   };
                   info_row(L"DDR2 Memory:", L"2 GB (2048 MB) DDR2 SDRAM — Standard");
                   info_row(L"Primary 500 GB HD:", L"Host Folder 'AmigaOne/' (Reported as 500 GB) + Optional .hdf HD1/HD2");
                   info_row(L"Bootloader / OS:", L"U-Boot (AmigaOS 4.1 Final Edition, MorphOS, & PowerPC Linux)");
                   info_row(L"Networking / I/O:", L"Integrated Gigabit Ethernet + bsdsocket.library, Serial x1, USB-to-Printer");
                 });
  } else {

  // ==========================================================================
  // 1. AMIGA 1000 EXPANSIONS
  // ==========================================================================
  if (c.a1000) {
    draw_section(L"Internal Chip RAM & WCS Bootstrap Expansion",
                 L"Commodore A1050 256 KB front-bay expansion & Writable Control Store ROM",
                 [&](int& ry) {
                   draw_row_label(ry, L"Commodore A1050 RAM:");
                   int rx = row_x0;
                   add_pill(rx, ry, 185, L"256 KB Base Chip RAM", kIds.a1000_a1050, !c.a1000_a1050);
                   add_pill(rx, ry, 235, L"A1050 Enabled (512 KB Total Chip)", kIds.a1000_a1050, c.a1000_a1050);
                   ry += 34;
                   draw_row_label(ry, L"Kickstart / WCS ROM:");
                   rx = row_x0;
                   std::wstring klbl = L"ROM: " + short_filename(c.kickstart, L"kick11.rom");
                   add_pill(rx, ry, 240, klbl.c_str(), kIds.rom_set_base + 0, false, 3);
                   add_pill(rx, ry, 135, L"Use Built-in ROM", kIds.rom_built_base + 0, false, 3);
                 });

    draw_section(L"External Zorro II Fast RAM Expansion",
                 L"Side expansion bus Zorro II AutoConfig Fast RAM (Micron / GargantuaRAM)",
                 [&](int& ry) {
                   draw_row_label(ry, L"Zorro II RAM Card:");
                   std::wstring cur_z2 = (c.a1000_fast_card == 1) ? L"Micron Amiga Memory 1000 (2 MB Zorro II)"
                                       : (c.a1000_fast_card == 2) ? L"Commodore / Byte by Byte GargantuaRAM (1..8 MB)"
                                                                  : L"None (No External Fast RAM)";
                   add_dropdown(row_x0, ry, 440, cur_z2, {
                       {kIds.a1000_fast_none, L"None (No External Fast RAM)", c.a1000_fast_card == 0},
                       {kIds.a1000_fast_micron, L"Micron Amiga Memory 1000 (2 MB Zorro II)", c.a1000_fast_card == 1},
                       {kIds.a1000_fast_garg10 + 2, L"Commodore / Byte by Byte GargantuaRAM (1..8 MB)", c.a1000_fast_card == 2},
                   });
                   if (c.a1000_fast_card == 2) {
                     ry += 34;
                     draw_row_label(ry, L"GargantuaRAM Size:");
                     int rx = row_x0;
                     const int kbs[5] = {1024, 1536, 2048, 4096, 8192};
                     const wchar_t* klbls[5] = {L"1 MB", L"1.5 MB", L"2 MB", L"4 MB", L"8 MB"};
                     for (int i = 0; i < 5; ++i) {
                       add_pill(rx, ry, 72, klbls[i], kIds.a1000_fast_garg10 + i, c.a1000_fast_kb == kbs[i]);
                     }
                   }
                 });
  }

  // ==========================================================================
  // 2. AMIGA 500 & AMIGA 500 PLUS EXPANSIONS
  // ==========================================================================
  if (is_a500_series) {
    draw_section(L"Trapdoor Memory & Battery-Backed Clock Expansion",
                 c.a500_plus ? L"Amiga 500 Plus trapdoor Chip RAM & built-in Ricoh RP5C01A RTC"
                             : L"Amiga 500 belly trapdoor RAM (A501 / A501+ / M52MB) & 3-State A562 RTC",
                 [&](int& ry) {
                   draw_row_label(ry, L"Trapdoor RAM Card:");
                   int rx = row_x0;
                   if (c.a500_plus) {
                     add_pill(rx, ry, 180, L"1 MB Base ECS Chip", kIds.slow_ram, !c.slow_ram);
                     add_pill(rx, ry, 230, L"2 MB ECS Chip (+1 MB A501+)", kIds.slow_ram, c.slow_ram);
                     ry += 34;
                     draw_row_label(ry, L"Real-Time Clock:");
                     rx = row_x0;
                     add_pill(rx, ry, 340, L"Built-in RP5C01A Battery Clock (Host Time & Date)", 0, true);
                   } else {
                     add_pill(rx, ry, 86, L"None", kIds.a500_trap_none, c.a500_trapdoor == 0 || !c.slow_ram);
                     add_pill(rx, ry, 126, L"A501 512K Slow", kIds.a500_trap_a501, c.slow_ram && c.a500_trapdoor == 1);
                     add_pill(rx, ry, 130, L"A501+ 1M Chip", kIds.a500_trap_a501p, c.slow_ram && c.a500_trapdoor == 2);
                     add_pill(rx, ry, 140, L"M-Tec 2M Slow", kIds.a500_trap_mtec2m, c.slow_ram && c.a500_trapdoor == 3);
                     ry += 34;
                     draw_row_label(ry, L"3-State A562 Clock:");
                     rx = row_x0;
                     add_pill(rx, ry, 270, c.a500_a562_rtc ? L"A562 RTC Enabled (Host Time & Date)" : L"A562 RTC Disabled",
                              kIds.a500_a562_rtc, c.a500_a562_rtc);
                   }
                 });

    draw_section(L"86-Pin Side Expansion Slot (SCSI / Accelerator / CD-ROM)",
                 L"GVP Impact HD8+, GVP A530 68EC030 Turbo, or Commodore A570 CD-ROM",
                 [&](int& ry) {
                   draw_row_label(ry, L"Side Expansion Unit:");
                   std::wstring cur_side = (c.side == 0) ? L"GVP Impact A500-HD8+ (SCSI + 0..8 MB Fast RAM)"
                                         : (c.side == 1) ? L"GVP A530 Turbo (68EC030 + 68882 + SCSI + 0..8 MB RAM)"
                                         : (c.side == 3) ? L"Commodore A570 CD-ROM Drive + A570-SCSI"
                                                         : L"None (No 86-Pin Side Expansion)";
                   add_dropdown(row_x0, ry, 460, cur_side, {
                       {kIds.side_none, L"None (No 86-Pin Side Expansion)", c.side == 2},
                       {kIds.side_hd, L"GVP Impact A500-HD8+ (SCSI + 0..8 MB Fast RAM)", c.side == 0},
                       {kIds.side_a530, L"GVP A530 Turbo (68EC030 + 68882 + SCSI + 0..8 MB RAM)", c.side == 1},
                       {kIds.side_a570, L"Commodore A570 CD-ROM Drive + A570-SCSI", c.side == 3},
                   });
                   if (c.side == 0) {
                     ry += 34;
                     draw_row_label(ry, L"HD8+ Zorro II RAM:");
                     int rx = row_x0;
                     add_pill(rx, ry, 75, L"0 MB", kIds.gvp_ram_0, c.gvp_ram_mb == 0);
                     add_pill(rx, ry, 75, L"2 MB", kIds.gvp_ram_2, c.gvp_ram_mb == 2);
                     add_pill(rx, ry, 75, L"4 MB", kIds.gvp_ram_4, c.gvp_ram_mb == 4);
                     add_pill(rx, ry, 75, L"8 MB", kIds.gvp_ram_8, c.gvp_ram_mb == 8);
                     ry += 34;
                     draw_row_label(ry, L"HD8+ Boot ROM:");
                     rx = row_x0;
                     std::wstring bname = L"ROM: " + short_filename(c.boot_rom, L"gururomgvp.bin");
                     add_pill(rx, ry, 230, bname.c_str(), kIds.rom_set_base + 2, false, 3);
                     add_pill(rx, ry, 130, L"Default ROM", kIds.rom_built_base + 2, false, 3);
                   } else if (c.side == 1) {
                     ry += 34;
                     draw_row_label(ry, L"68EC030 / FPU Clock:");
                     int rx = row_x0;
                     const int mhz[4] = {25, 33, 40, 50};
                     for (int i = 0; i < 4; ++i) {
                       wchar_t ml[24];
                       wsprintfW(ml, L"%d MHz", mhz[i]);
                       add_pill(rx, ry, 74, ml, kIds.a530_clk + i, c.ec030_mhz == mhz[i]);
                     }
                     add_pill(rx, ry, 106, L"68882 FPU", kIds.fpu, c.fpu);
                     add_pill(rx, ry, 114, L"PC286 Module", kIds.pc286, c.pc286);
                     ry += 34;
                     draw_row_label(ry, L"A530 32-bit RAM:");
                     rx = row_x0;
                     const int rm[5] = {0, 1, 2, 4, 8};
                     for (int i = 0; i < 5; ++i) {
                       wchar_t rl[24];
                       wsprintfW(rl, L"%d MB", rm[i]);
                       add_pill(rx, ry, 70, rl, kIds.a530_ram + i, c.a530_ram_mb == rm[i]);
                     }
                     ry += 34;
                     draw_row_label(ry, L"A530 / PC286 ROMs:");
                     rx = row_x0;
                     std::wstring rname = L"A530 ROM: " + short_filename(c.a530_rom, L"gururomgvp.bin");
                     add_pill(rx, ry, 205, rname.c_str(), kIds.rom_set_base + 3, false, 3);
                     add_pill(rx, ry, 115, L"Default ROM", kIds.rom_built_base + 3, false, 3);
                     add_pill(rx, ry, 150, L"Browse PC286 BIOS...", kIds.rom_set_base + 4, false, 3);
                   } else if (c.side == 3) {
                     ry += 34;
                     draw_row_label(ry, L"A570 Expansions:");
                     int rx = row_x0;
                     add_pill(rx, ry, 190, L"A570 +2 MB Fast RAM", kIds.a570_ram_2mb, c.a570_ram_2mb);
                     add_pill(rx, ry, 210, L"A570-SCSI Rear Module", kIds.a570_scsi, c.a570_scsi);
                     ry += 34;
                     draw_row_label(ry, L"A570 ROM & Drivers:");
                     rx = row_x0;
                     add_pill(rx, ry, 155, L"Browse A570 ROM...", kIds.rom_set_base + 1, false, 3);
                     add_pill(rx, ry, 175, L"Insert A570 Disk (DF0:)", kIds.a570_util_disk, false, 2);
                     add_pill(rx, ry, 130, L"View Manual", kIds.man_cbm_a2090 + 5, false, 2);
                   }
                 });

    if (!c.a500_plus) {
      draw_section(L"Pass-Through Zorro II Fast RAM / CPU / FPU Card",
                   L"Micron A500 2 MB or PP&S EXP-8000+ (2/4/8 MB + 68000/68010 + 68882 FPU)",
                   [&](int& ry) {
                     draw_row_label(ry, L"Pass-Through Card:");
                     std::wstring cur_f = (c.a500_fast_card == 1) ? L"Micron A500 2 MB Fast RAM"
                                        : (c.a500_fast_card == 2) ? L"PP&S EXP-8000+ (2/4/8 MB + 68000/68010 + 68882 FPU)"
                                                                  : L"None";
                     add_dropdown(row_x0, ry, 460, cur_f, {
                         {kIds.a500_fast_none, L"None", c.a500_fast_card == 0},
                         {kIds.a500_fast_micron, L"Micron A500 2 MB Fast RAM", c.a500_fast_card == 1},
                         {kIds.a500_fast_exp2, L"PP&S EXP-8000+ (2/4/8 MB + 68000/68010 + 68882 FPU)", c.a500_fast_card == 2},
                     });
                     if (c.a500_fast_card == 2) {
                       ry += 34;
                       draw_row_label(ry, L"EXP-8000+ RAM & CPU:");
                       int rx = row_x0;
                       add_pill(rx, ry, 65, L"2 MB", kIds.a500_fast_exp2, c.exp8000_ram_mb == 2);
                       add_pill(rx, ry, 65, L"4 MB", kIds.a500_fast_exp4, c.exp8000_ram_mb == 4);
                       add_pill(rx, ry, 65, L"8 MB", kIds.a500_fast_exp8, c.exp8000_ram_mb == 8);
                       add_pill(rx, ry, 92, L"MC68000", kIds.exp8000_cpu00, !c.exp8000_68010);
                       add_pill(rx, ry, 92, L"MC68010", kIds.exp8000_cpu10, c.exp8000_68010);
                       ry += 34;
                       draw_row_label(ry, L"EXP-8000+ 68882 FPU:");
                       rx = row_x0;
                       add_pill(rx, ry, 80, L"No FPU", kIds.exp8000_fpu_none, c.exp8000_fpu_mhz == 0);
                       add_pill(rx, ry, 80, L"12 MHz", kIds.exp8000_fpu12, c.exp8000_fpu_mhz == 12);
                       add_pill(rx, ry, 80, L"16 MHz", kIds.exp8000_fpu16, c.exp8000_fpu_mhz == 16);
                       add_pill(rx, ry, 80, L"25 MHz", kIds.exp8000_fpu25, c.exp8000_fpu_mhz == 25);
                     }
                   });
    }

    draw_section(L"Video & Floppy Peripherals",
                 L"Commodore A520 TV / RF Modulator & 1.76 MB HD Floppy Drive",
                 [&](int& ry) {
                   draw_row_label(ry, L"Peripherals:");
                   int rx = row_x0;
                   add_pill(rx, ry, 205, L"Commodore A520 RF Modulator", kIds.a520_mod, c.a520_modulator);
                   add_pill(rx, ry, 130, L"View A520 Manual", kIds.man_cbm_a520, false, 2);
                   add_pill(rx, ry, 170, L"1.76 MB HD Floppy", kIds.hd_floppy, c.hd_floppy);
                 });
  }

  // ==========================================================================
  // 3. AMIGA 600 & AMIGA 600HD EXPANSIONS
  // ==========================================================================
  if (c.a600) {
    draw_section(L"Trapdoor Chip RAM Expansion (Commodore A601)",
                 L"Expands Amiga 600 ECS Chip RAM up to 2 MB (Note: A600 has no battery clock)",
                 [&](int& ry) {
                   draw_row_label(ry, L"A601 Trapdoor RAM:");
                   int rx = row_x0;
                   const bool no_a601 = (c.a601_kb == 0 && !c.slow_ram);
                   const bool is_512 = (c.a601_kb == 512);
                   const bool is_1m = (c.a601_kb == 1024 || (c.a601_kb == 0 && c.slow_ram));
                   add_pill(rx, ry, 145, L"None (1 MB Chip)", kIds.a601_none, no_a601);
                   add_pill(rx, ry, 170, L"A601 +512K (1.5 MB)", kIds.a601_512, is_512);
                   add_pill(rx, ry, 170, L"A601 +1 MB (2 MB Chip)", kIds.a601_1024, is_1m);
                 });

    draw_section(L"CPU Accelerator Card (Apollo A620 / A630 / Viper 68080)",
                 L"Clips over the onboard 68000 CPU to add 32-bit Fast RAM, FPU, and MMU",
                 [&](int& ry) {
                   draw_row_label(ry, L"A600 Accelerator:");
                   std::wstring cur_a6 = (c.a600_accel == 1) ? L"Apollo A620 (68020 + 68882 @ 25 MHz + 1..8 MB RAM)"
                                       : (c.a600_accel == 2) ? L"Apollo A630 / Viper 630 (68030 MMU + 68882 @ 33/50 MHz)"
                                       : (c.a600_accel == 3) ? L"Apollo Viper 68080 (68080 AMMX + FPU + MMU @ 80 MHz)"
                                                             : L"None (Stock MC68000 @ 7.09 MHz)";
                   add_dropdown(row_x0, ry, 460, cur_a6, {
                       {kIds.a600_acc_none, L"None (Stock MC68000 @ 7.09 MHz)", c.a600_accel == 0},
                       {kIds.a600_acc_a620, L"Apollo A620 (68020 + 68882 @ 25 MHz + 1..8 MB RAM)", c.a600_accel == 1},
                       {kIds.a600_acc_a630, L"Apollo A630 / Viper 630 (68030 MMU + 68882 @ 33/50 MHz)", c.a600_accel == 2},
                       {kIds.a600_acc_viper, L"Apollo Viper 68080 (68080 AMMX + FPU + MMU @ 80 MHz)", c.a600_accel == 3},
                   });
                   if (c.a600_accel == 1) {
                     ry += 34;
                     draw_row_label(ry, L"A620 Fast RAM:");
                     int rx = row_x0;
                     const int mbs[4] = {1, 2, 4, 8};
                     for (int i = 0; i < 4; ++i) {
                       wchar_t lbl[24];
                       wsprintfW(lbl, L"%d MB", mbs[i]);
                       add_pill(rx, ry, 75, lbl, kIds.a620_ram + i, c.a620_ram_mb == mbs[i]);
                     }
                   } else if (c.a600_accel >= 2) {
                     ry += 34;
                     draw_row_label(ry, L"CPU Fast RAM:");
                     int rx = row_x0;
                     const int mbs[4] = {4, 8, 16, 32};
                     for (int i = 0; i < 4; ++i) {
                       wchar_t lbl[24];
                       wsprintfW(lbl, L"%d MB", mbs[i]);
                       add_pill(rx, ry, 75, lbl, kIds.a630_ram + i, c.a630_ram_mb == mbs[i]);
                     }
                     ry += 34;
                     draw_row_label(ry, L"Clock & MapROM:");
                     rx = row_x0;
                     if (c.a600_accel == 2) {
                       add_pill(rx, ry, 80, L"33 MHz", kIds.a630_clk33, c.a630_mhz == 33);
                       add_pill(rx, ry, 80, L"50 MHz", kIds.a630_clk50, c.a630_mhz == 50);
                     }
                     add_pill(rx, ry, 175, L"MMU MapROM Enabled", kIds.mmu_maprom, c.mmu_maprom);
                   }
                 });
  }

  // ==========================================================================
  // 4. AMIGA 1200 & AMIGA 1200HD EXPANSIONS
  // ==========================================================================
  if (c.a1200) {
    draw_section(L"Trapdoor CPU & PowerPC Accelerator (A1200 / A1200HD)",
                 L"Apollo Vampire 1200 V2 (68080) or Phase 5 Blizzard PPC (PowerPC 603e + 68040/060 + SCSI-II)",
                 [&](int& ry) {
                   draw_row_label(ry, L"A1200 Accelerator:");
                   std::wstring cur_a12 = (c.a1200_accel == 1) ? L"Apollo Vampire 1200 V2 (68080 Viper @ 80 MHz)"
                                        : (c.a1200_accel == 2) ? L"Phase 5 Blizzard PPC (PowerPC 603e + 68040/060 + Fast SCSI-II)"
                                                               : L"None (Stock MC68EC020 @ 14.18 MHz)";
                   add_dropdown(row_x0, ry, 460, cur_a12, {
                       {kIds.a1200_acc_none, L"None (Stock MC68EC020 @ 14.18 MHz)", c.a1200_accel == 0},
                       {kIds.a1200_acc_vampire, L"Apollo Vampire 1200 V2 (68080 Viper @ 80 MHz)", c.a1200_accel == 1},
                       {kIds.a1200_acc_blizzppc, L"Phase 5 Blizzard PPC (PowerPC 603e + 68040/060 + Fast SCSI-II)", c.a1200_accel == 2},
                   });
                   if (c.a1200_accel >= 1) {
                     ry += 34;
                     draw_row_label(ry, L"32-bit Fast RAM:");
                     int rx = row_x0;
                     add_pill(rx, ry, 54, L"4M", kIds.a1200_vamp_ram4, c.a1200_vampire_ram_mb == 4);
                     add_pill(rx, ry, 54, L"8M", kIds.a1200_vamp_ram8, c.a1200_vampire_ram_mb == 8);
                     add_pill(rx, ry, 58, L"16M", kIds.a1200_vamp_ram16, c.a1200_vampire_ram_mb == 16);
                     add_pill(rx, ry, 58, L"32M", kIds.a1200_vamp_ram32, c.a1200_vampire_ram_mb == 32);
                     add_pill(rx, ry, 58, L"64M", kIds.a1200_vamp_ram64, c.a1200_vampire_ram_mb == 64);
                     add_pill(rx, ry, 62, L"128M", kIds.a1200_vamp_ram128, c.a1200_vampire_ram_mb == 128);
                     add_pill(rx, ry, 62, L"256M", kIds.a1200_vamp_ram256, c.a1200_vampire_ram_mb == 256);
                     add_pill(rx, ry, 92, L"MapROM", kIds.mmu_maprom, c.mmu_maprom);
                   }
                   if (c.a1200_accel == 1) {
                     ry += 34;
                     draw_row_label(ry, L"Vampire SAGA & CoffinOS:");
                     int rx = row_x0;
                     add_pill(rx, ry, 155, L"SAGA v3.4 Disk (DF0:)", kIds.rtg_insert_drv0, false, 2);
                     add_pill(rx, ry, 165, L"Mount SAGADriver.lha", kIds.rtg_mount_lha_saga, false, 3);
                     add_pill(rx, ry, 165, L"CoffinOS R65 Disk (DF0:)", kIds.coffin_mount_adf0, false, 2);
                     add_pill(rx, ry, 155, L"Attach 40M CoffinOS HD", kIds.coffin_attach_hd, false, 3);
                   }
                   if (c.a1200_accel == 2) {
                     ry += 34;
                     draw_row_label(ry, L"68k CPU & Clock:");
                     int rx = row_x0;
                     add_pill(rx, ry, 76, L"68LC040", kIds.blizzppc_68k_lc040, c.blizzppc_68k_type == 0);
                     add_pill(rx, ry, 70, L"68040", kIds.blizzppc_68k_040, c.blizzppc_68k_type == 1);
                     add_pill(rx, ry, 70, L"68060", kIds.blizzppc_68k_060, c.blizzppc_68k_type == 2);
                     const int mhzs[6] = {25, 33, 40, 50, 60, 66};
                     for (int i = 0; i < 6; ++i) {
                       wchar_t ml[16];
                       wsprintfW(ml, L"%dM", mhzs[i]);
                       add_pill(rx, ry, 46, ml, kIds.blizzppc_mhz_25 + i, c.blizzppc_68k_mhz == mhzs[i]);
                     }
                     ry += 34;
                     draw_row_label(ry, L"PPC 603e Clock:");
                     rx = row_x0;
                     const int pmhz[4] = {160, 200, 240, 250};
                     for (int i = 0; i < 4; ++i) {
                       wchar_t pl[24];
                       wsprintfW(pl, L"%d MHz", pmhz[i]);
                       add_pill(rx, ry, 80, pl, kIds.blizzppc_603e_160 + i, c.blizzppc_ppc_mhz == pmhz[i]);
                     }
                     ry += 34;
                     draw_row_label(ry, L"Fast SCSI-II Bus:");
                     rx = row_x0;
                     add_pill(rx, ry, 115, L"SCSI Enabled", kIds.accel_scsi_enable, c.accel_scsi_enabled);
                     add_pill(rx, ry, 140, L"Attach SCSI HD0...", kIds.scsi_hd0_attach, !c.scsi_hd0.empty(), 2);
                     add_pill(rx, ry, 110, L"Detach HD0", kIds.scsi_hd0_detach, false);
                     add_pill(rx, ry, 140, L"New 40M SCSI HDF...", kIds.mk_scsi_hdf_40, false, 2);
                     ry += 34;
                     draw_row_label(ry, L"ROM, Drivers & Docs:");
                     rx = row_x0;
                     add_pill(rx, ry, 135, L"Select ROM File...", kIds.browse_exp_rom, false, 3);
                     add_pill(rx, ry, 165, L"Blizzard Disk (DF0:)", kIds.drv_blizzppc, false, 2);
                     add_pill(rx, ry, 150, L"PowerUP Disk (DF0:)", kIds.drv_powerup, false, 2);
                     add_pill(rx, ry, 95, L"Manual", kIds.man_blizzppc, false, 2);
                   }
                 });

    draw_section(L"MicroniK A1200 Z-3i (6860) Zorro II/III + PCI + SCSI Busboard",
                 L"5x Zorro II/III slots, 2x/3x PCI slots, Video slot, 8M SIMM socket & QLogic FAS216 SCSI (3855/1)",
                 [&](int& ry) {
                   draw_row_label(ry, L"Z-3i Busboard:");
                   int rx = row_x0;
                   add_pill(rx, ry, 460,
                            c.micronik_z3i
                                ? L"MicroniK A1200 Z-3i (6860) Enabled (Unlocks Zorro II / Zorro III & PCI Cards)"
                                : L"Enable MicroniK A1200 Z-3i (6860) Busboard (5x Zorro II/III + PCI + SCSI)",
                            kIds.micronik_z3i_enable, c.micronik_z3i);
                   if (c.micronik_z3i) {
                     ry += 34;
                     draw_row_label(ry, L"72-pin SIMM & SCSI:");
                     rx = row_x0;
                     const int mbs[4] = {0, 2, 4, 8};
                     for (int i = 0; i < 4; ++i) {
                       wchar_t ml[20];
                       wsprintfW(ml, L"%d MB", mbs[i]);
                       add_pill(rx, ry, 62, ml, kIds.micronik_z3i_ram0 + i, c.micronik_z3i_ram_mb == mbs[i]);
                     }
                     add_pill(rx, ry, 130, L"123.device SCSI", kIds.micronik_z3i_scsi, c.micronik_z3i_scsi);
                     add_pill(rx, ry, 130, L"Attach SCSI HD0", kIds.scsi_hd0_attach, !c.scsi_hd0.empty(), 2);
                     ry += 34;
                     draw_row_label(ry, L"Drivers & Manuals:");
                     rx = row_x0;
                     add_pill(rx, ry, 135, L"Z-3i Disk (DF0:)", kIds.micronik_z3i_drv0, false, 2);
                     add_pill(rx, ry, 135, L"Mount v1.05 .DMS", kIds.micronik_z3i_dms1, false, 3);
                     add_pill(rx, ry, 92, L"Manual", kIds.micronik_z3i_man, false, 2);
                     add_pill(rx, ry, 110, L"Rev 6.8 PDF", kIds.micronik_z3i_pdf1, false, 2);
                     add_pill(rx, ry, 110, L"Jumpers PDF", kIds.micronik_z3i_pdf2, false, 2);
                   }
                 });
  }

  // ==========================================================================
  // 5. PCMCIA SLOT (SHARED FOR AMIGA 600 AND AMIGA 1200)
  // ==========================================================================
  if (c.a600 || c.a1200) {
    draw_section(L"PCMCIA Type II Expansion Slot",
                 L"16-bit credit-card memory, persistent Flash drive, or Prism2 802.11b WiFi",
                 [&](int& ry) {
                   draw_row_label(ry, L"PCMCIA Card:");
                   std::wstring cur_pc = (c.pcmcia_type == 1) ? L"SRAM Memory Card (1 / 2 / 4 MB)"
                                       : (c.pcmcia_type == 2) ? L"Persistent Flash Storage Card (1 / 2 / 4 MB)"
                                       : (c.pcmcia_type == 3) ? L"Netgear MA401 Prism2 802.11b WiFi"
                                                              : L"Empty (No PCMCIA Card)";
                   add_dropdown(row_x0, ry, 440, cur_pc, {
                       {kIds.pcmcia_none, L"Empty (No PCMCIA Card)", c.pcmcia_type == 0},
                       {kIds.pcmcia_sram2, L"SRAM Memory Card (1 / 2 / 4 MB)", c.pcmcia_type == 1},
                       {kIds.pcmcia_flash2, L"Persistent Flash Storage Card (1 / 2 / 4 MB)", c.pcmcia_type == 2},
                       {kIds.pcmcia_wifi, L"Netgear MA401 Prism2 802.11b WiFi", c.pcmcia_type == 3},
                   });
                   if (c.pcmcia_type == 1 || c.pcmcia_type == 2) {
                     ry += 34;
                     draw_row_label(ry, L"Card Capacity:");
                     int rx = row_x0;
                     int base_id = (c.pcmcia_type == 1) ? kIds.pcmcia_sram1 : kIds.pcmcia_flash1;
                     add_pill(rx, ry, 75, L"1 MB", base_id + 0, c.pcmcia_size_mb == 1);
                     add_pill(rx, ry, 75, L"2 MB", base_id + 1, c.pcmcia_size_mb == 2);
                     add_pill(rx, ry, 75, L"4 MB", base_id + 2, c.pcmcia_size_mb == 4);
                     if (c.pcmcia_type == 2) {
                       add_pill(rx, ry, 185, L"Set Flash Backing File...", kIds.pcmcia_flash_file, false, 3);
                     }
                   }
                 });
  }

  // ==========================================================================
  // 6. AMIGA 3000 & AMIGA 4000 MOTHERBOARD + CPU ACCELERATOR EXPANSIONS
  // ==========================================================================
  if (c.a3000 != 0) {
    draw_section(L"Amiga 3000 Motherboard Memory, Clock & Zorro III RAM",
                 L"Motherboard 68030/68882 clock, Chip RAM, Ramsey 32-bit Fast RAM, and Zorro III RAM",
                 [&](int& ry) {
                   draw_row_label(ry, L"Clock & Chip RAM:");
                   int rx = row_x0;
                   add_pill(rx, ry, 68, L"16 MHz", kIds.a3000_clk16, c.a3000_mhz == 16);
                   add_pill(rx, ry, 68, L"25 MHz", kIds.a3000_clk25, c.a3000_mhz == 25);
                   add_pill(rx, ry, 68, L"33 MHz", kIds.a3000_clk33, c.a3000_mhz == 33);
                   add_pill(rx, ry, 86, L"1M Chip", kIds.a3000_chip1, c.a3000_chip_mb == 1);
                   add_pill(rx, ry, 86, L"2M Chip", kIds.a3000_chip2, c.a3000_chip_mb != 1);
                   add_pill(rx, ry, 92, L"Amber FF", kIds.amber_flicker, c.amber);
                   ry += 34;
                   draw_row_label(ry, L"Motherboard Fast:");
                   rx = row_x0;
                   add_pill(rx, ry, 68, L"2 MB", kIds.a3000_fast2, c.a3000_ram_mb == 2);
                   add_pill(rx, ry, 68, L"4 MB", kIds.a3000_fast4, c.a3000_ram_mb == 4);
                   add_pill(rx, ry, 68, L"8 MB", kIds.a3000_fast8, c.a3000_ram_mb == 8);
                   add_pill(rx, ry, 72, L"16 MB", kIds.a3000_fast16, c.a3000_ram_mb >= 16);
                   add_pill(rx, ry, 120, L"MMU MapROM", kIds.mmu_maprom, c.mmu_maprom);
                   ry += 34;
                   draw_row_label(ry, L"Zorro III Fast RAM:");
                   rx = row_x0;
                   add_pill(rx, ry, 68, L"0 MB", kIds.a3000_z3_0, c.z3_ram_mb == 0);
                   add_pill(rx, ry, 68, L"8 MB", kIds.a3000_z3_8, c.z3_ram_mb == 8);
                   add_pill(rx, ry, 68, L"16 MB", kIds.a3000_z3_16, c.z3_ram_mb == 16);
                   add_pill(rx, ry, 68, L"32 MB", kIds.a3000_z3_32, c.z3_ram_mb == 32);
                   add_pill(rx, ry, 68, L"64 MB", kIds.a3000_z3_64, c.z3_ram_mb == 64);
                 });

    static const wchar_t* kA3kAccNames[14] = {
        L"None (Motherboard 68030 / 68040)",
        L"GVP G-Force 040 (MC68040 @ 25..40 MHz + Fast SCSI-II)",
        L"ACT Apollo 3040 (MC68040 @ 28..40 MHz + SCSI)",
        L"ACT Apollo 3060 (MC68060 @ 50/60 MHz + SCSI)",
        L"Commodore A3640 (MC68040 @ 25 MHz)",
        L"Apollo Vampire V4 68080 (68080 AMMX/FPU/MMU @ 80 MHz)",
        L"Phase 5 Blizzard 4030 (MC68030 + 68882 @ 25..50 MHz)",
        L"Phase 5 CyberStorm Mk II (MC68040/060 + Fast SCSI-II)",
        L"Phase 5 CyberStorm Mk III (MC68060 + Ultra Wide SCSI + CVPPC)",
        L"Phase 5 CyberStorm PPC (68040/060 + PowerPC 604e + UW-SCSI)",
        L"Hardital PowerChanger 040 (MC68040 @ 28/33/40 MHz)",
        L"MacroSystem Warp Engine 3028/3033/3040 (MC68040 + 128M + Fast SCSI-2)",
        L"PP&S Mercury 040 (MC68040 @ 28/33/35 MHz + 32 MB RAM)",
        L"PP&S A3000/040 (MC68040 @ 25 MHz)",
    };
    int acc = std::clamp(c.a3000_accel, 0, 13);
    draw_section(L"A3000 / A3500 CPU Local Slot Accelerator & PowerPC Co-Processor",
                 L"All 11 amiga.resource.cx A3000/A3500 200-pin CPU slot expansions + Apollo 68080, drivers & PDF manuals",
                 [&](int& ry) {
                   draw_row_label(ry, L"CPU Accelerator:");
                   std::vector<PopupChoice> acc_choices;
                   for (int i = 0; i < 14; ++i) {
                     int cmd_id = (i < 10) ? (kIds.a3k_acc_none + i) : (kIds.a3k_acc_extra_base + (i - 10));
                     acc_choices.push_back({cmd_id, kA3kAccNames[i], acc == i});
                   }
                   add_dropdown(row_x0, ry, 480, kA3kAccNames[acc], std::move(acc_choices));
                   if (acc != 0) {
                     ry += 34;
                     draw_row_label(ry, L"68k Clock Speed:");
                     int rx = row_x0;
                     const int mhzs[7] = {25, 28, 33, 40, 50, 60, 66};
                     for (int i = 0; i < 7; ++i) {
                       wchar_t ml[16];
                       wsprintfW(ml, L"%dM", mhzs[i]);
                       add_pill(rx, ry, 50, ml, kIds.a3k_acc_mhz25 + i, c.a3000_accel_mhz == mhzs[i]);
                     }
                     if (acc != 4 && acc != 6 && acc != 10 && acc != 13) {
                       ry += 34;
                       draw_row_label(ry, L"Accelerator RAM:");
                       rx = row_x0;
                       const int mbs[9] = {0, 1, 2, 4, 8, 16, 32, 64, 128};
                       for (int i = 0; i < 9; ++i) {
                         wchar_t rl[16];
                         wsprintfW(rl, L"%dM", mbs[i]);
                         add_pill(rx, ry, 52, rl, kIds.a3k_acc_ram0 + i, c.a3000_accel_ram_mb == mbs[i]);
                       }
                     }
                     if (acc >= 7 && acc <= 9) {
                       ry += 34;
                       draw_row_label(ry, L"68k Type & PPC:");
                       rx = row_x0;
                       add_pill(rx, ry, 78, L"MC68040", kIds.cs_cpu_040, c.cstorm_68k_type == 0);
                       add_pill(rx, ry, 78, L"MC68060", kIds.cs_cpu_060, c.cstorm_68k_type != 0);
                       if (acc == 9) {
                         const int pm[4] = {150, 180, 200, 233};
                         for (int i = 0; i < 4; ++i) {
                           wchar_t pl[20];
                           wsprintfW(pl, L"PPC %dM", pm[i]);
                           add_pill(rx, ry, 78, pl, kIds.ppc_mhz_150 + i, c.ppc_mhz == pm[i]);
                         }
                       }
                     }
                     ry += 34;
                     draw_row_label(ry, L"ROM, SCSI & Drivers:");
                     rx = row_x0;
                     if (acc == 1 || acc == 2 || acc == 3 || (acc >= 7 && acc <= 9) || acc == 11) {
                       add_pill(rx, ry, 82, L"SCSI On", kIds.accel_scsi_enable, c.accel_scsi_enabled);
                       add_pill(rx, ry, 122, L"Attach SCSI HD0", kIds.scsi_hd0_attach, !c.scsi_hd0.empty(), 2);
                     }
                     add_pill(rx, ry, 110, L"Select ROM...", kIds.browse_exp_rom, false, 3);
                     add_pill(rx, ry, 118, L"Driver (DF0:)", kIds.a3k_acc_drv0, false, 2);
                     add_pill(rx, ry, 118, L"Driver (DF1:)", kIds.a3k_acc_drv1, false, 2);
                     ry += 34;
                     draw_row_label(ry, L"Archives & Manuals:");
                     rx = row_x0;
                     if (acc == 1 || acc == 2 || acc == 3 || (acc >= 7 && acc <= 9) || acc == 11 || acc == 12) {
                       add_pill(rx, ry, 175, L"Mount Official .DMS/.LHA", kIds.a3k_acc_pkg, false, 3);
                     }
                     add_pill(rx, ry, 110, L"View Manual", kIds.a3k_acc_man, false, 2);
                     if (acc != 4 && acc != 5) {
                       add_pill(rx, ry, 135, L"Open Official PDF", kIds.a3k_acc_pdf, false, 2);
                     }
                   }
                 });
  }

  if (c.a4000 != 0) {
    draw_section(L"Amiga 4000 Motherboard & Zorro III Fast RAM",
                 L"Motherboard 32-bit Fast RAM ($07000000), Zorro III Fast RAM ($10000000), and MapROM",
                 [&](int& ry) {
                   draw_row_label(ry, L"Motherboard Fast:");
                   int rx = row_x0;
                   add_pill(rx, ry, 68, L"2 MB", kIds.a4k_fast2 + 0, c.a4000_ram_mb == 2);
                   add_pill(rx, ry, 68, L"4 MB", kIds.a4k_fast2 + 1, c.a4000_ram_mb == 4);
                   add_pill(rx, ry, 68, L"8 MB", kIds.a4k_fast2 + 2, c.a4000_ram_mb == 8);
                   add_pill(rx, ry, 72, L"16 MB", kIds.a4k_fast2 + 3, c.a4000_ram_mb >= 16);
                   add_pill(rx, ry, 130, L"MMU MapROM", kIds.mmu_maprom, c.mmu_maprom);
                   ry += 34;
                   draw_row_label(ry, L"Zorro III Fast RAM:");
                   rx = row_x0;
                   add_pill(rx, ry, 68, L"0 MB", kIds.a3000_z3_0, c.z3_ram_mb == 0);
                   add_pill(rx, ry, 68, L"8 MB", kIds.a3000_z3_8, c.z3_ram_mb == 8);
                   add_pill(rx, ry, 68, L"16 MB", kIds.a3000_z3_16, c.z3_ram_mb == 16);
                   add_pill(rx, ry, 68, L"32 MB", kIds.a3000_z3_32, c.z3_ram_mb == 32);
                   add_pill(rx, ry, 68, L"64 MB", kIds.a3000_z3_64, c.z3_ram_mb == 64);
                 });

    static const wchar_t* kA4kAccNames[21] = {
        L"None (Default A3630 68030 / A3640 68040)",
        L"Apollo Vampire 4080 / V4 (68080 Viper @ 80 MHz)",
        L"Commodore A3640 (Full MC68040 @ 25 MHz)",
        L"ACT Apollo 4040 (Full MC68040 @ 40 MHz + SCSI)",
        L"ACT Apollo 4060 (Full MC68060 @ 50 MHz + SCSI)",
        L"GVP T-Rex / G-Force 040 (MC68040 @ 33/40 MHz + Fast SCSI-II)",
        L"GVP T-Rex II / 4060 (MC68040/060 @ 33..66 MHz + Fast SCSI-II)",
        L"Phase 5 Blizzard 4030 (MC68030 + 68882 @ 25..50 MHz)",
        L"Phase 5 CyberStorm Mk I (MC68040/060 + Fast SCSI-II)",
        L"Phase 5 CyberStorm Mk II (MC68040/060 + Fast SCSI-II)",
        L"Phase 5 CyberStorm Mk III (MC68060 + Ultra Wide SCSI + CVPPC)",
        L"Phase 5 CyberStorm PPC (68040/060 + PowerPC 604e + UW-SCSI)",
        L"Commodore A3630 / A3400 (MC68030 + 68881/68882 @ 25 MHz)",
        L"Quikpak / Eagle 060 (MC68060 @ 50/56.75/66 MHz + 128M EDO RAM)",
        L"Hardital PowerChanger 040 (MC68040 @ 28/33/40 MHz)",
        L"Phase 5 PowerUp Developer Board (PPC 603e @ 150 MHz + 68040/060)",
        L"Phase 5 PowerUp Early Prototype (PPC 604 @ 66 MHz + MC68030)",
        L"Phase 5 PowerUp Developer Prototype (PPC 603/604e + 68040/060)",
        L"Sonnet QuadDoubler 50 / Doubler 4000 (MC68040 @ 50 MHz)",
        L"MacroSystem Warp Engine 4028/4033/4040 (MC68040 + 128M + Fast SCSI-2)",
        L"RCS Management X-Calibur (MC68040 @ 25/33 MHz + 128M 64-bit Burst)",
    };
    int acc = std::clamp(c.a4000_accel, 0, 20);
    draw_section(L"A4000 / A4000T CPU Slot Accelerator & PowerPC Co-Processor (amiga.resource.cx/dir/a4000proc)",
                 L"All 18 amiga.resource.cx A4000 200-pin CPU slot & socket accelerators + Apollo 68080, drivers & PDF manuals",
                 [&](int& ry) {
                   draw_row_label(ry, L"CPU Accelerator:");
                   std::vector<PopupChoice> acc_choices;
                   for (int i = 0; i < 21; ++i) {
                     int cmd_id = (i < 12) ? (kIds.a4k_acc_none + i) : (kIds.a4k_acc_extra_base + (i - 12));
                     acc_choices.push_back({cmd_id, kA4kAccNames[i], acc == i});
                   }
                   add_dropdown(row_x0, ry, 480, kA4kAccNames[acc], std::move(acc_choices));
                   if (acc != 0) {
                     ry += 34;
                     draw_row_label(ry, L"68k Clock Speed:");
                     int rx = row_x0;
                     const int mhzs[7] = {25, 28, 33, 40, 50, 60, 66};
                     for (int i = 0; i < 7; ++i) {
                       wchar_t ml[16];
                       wsprintfW(ml, L"%dM", mhzs[i]);
                       add_pill(rx, ry, 50, ml, kIds.a4k_acc_mhz25 + i, c.a4000_accel_mhz == mhzs[i]);
                     }
                     if (acc != 2 && acc != 12 && acc != 14 && acc != 16 && acc != 18) {
                       ry += 34;
                       draw_row_label(ry, L"Accelerator RAM:");
                       rx = row_x0;
                       const int mbs[9] = {0, 1, 2, 4, 8, 16, 32, 64, 128};
                       for (int i = 0; i < 9; ++i) {
                         wchar_t rl[16];
                         wsprintfW(rl, L"%dM", mbs[i]);
                         add_pill(rx, ry, 52, rl, kIds.a4k_acc_ram0 + i, c.a4000_accel_ram_mb == mbs[i]);
                       }
                     }
                     if (acc == 6 || acc == 8 || acc == 9 || acc == 11 || acc == 15 || acc == 17) {
                       ry += 34;
                       draw_row_label(ry, L"68k Type & PPC:");
                       rx = row_x0;
                       add_pill(rx, ry, 78, L"MC68040", kIds.cs_cpu_040, c.cstorm_68k_type == 0);
                       add_pill(rx, ry, 78, L"MC68060", kIds.cs_cpu_060, c.cstorm_68k_type != 0);
                       if (acc == 11 || acc == 15 || acc == 17) {
                         const int pm[4] = {150, 180, 200, 233};
                         for (int i = 0; i < 4; ++i) {
                           wchar_t pl[20];
                           wsprintfW(pl, L"PPC %dM", pm[i]);
                           add_pill(rx, ry, 78, pl, kIds.ppc_mhz_150 + i, c.ppc_mhz == pm[i]);
                         }
                       }
                     }
                     ry += 34;
                     draw_row_label(ry, L"ROM, SCSI & Drivers:");
                     rx = row_x0;
                     if (acc == 3 || acc == 4 || acc == 5 || acc == 6 || (acc >= 8 && acc <= 11) || acc == 15 || acc == 17 || acc == 19) {
                       add_pill(rx, ry, 82, L"SCSI On", kIds.accel_scsi_enable, c.accel_scsi_enabled);
                       add_pill(rx, ry, 122, L"Attach SCSI HD0", kIds.scsi_hd0_attach, !c.scsi_hd0.empty(), 2);
                     }
                     add_pill(rx, ry, 110, L"Select ROM...", kIds.browse_exp_rom, false, 3);
                     add_pill(rx, ry, 118, L"Driver (DF0:)", kIds.a4k_acc_drv0, false, 2);
                     add_pill(rx, ry, 118, L"Driver (DF1:)", kIds.a4k_acc_drv1, false, 2);
                     ry += 34;
                     draw_row_label(ry, L"Archives & Manuals:");
                     rx = row_x0;
                     if (acc == 3 || acc == 4 || acc == 5 || acc == 6 || (acc >= 8 && acc <= 11) ||
                         (acc >= 15 && acc <= 17) || acc == 19 || acc == 20) {
                       add_pill(rx, ry, 175, L"Mount Official .DMS/.LHA", kIds.a4k_acc_pkg, false, 3);
                     }
                     add_pill(rx, ry, 110, L"View Manual", kIds.a4k_acc_man, false, 2);
                     if (acc == 3 || acc == 4 || (acc >= 7 && acc <= 11) || acc == 13 || acc == 14 ||
                         acc == 15 || acc == 17 || acc == 19 || acc == 20) {
                       add_pill(rx, ry, 135, L"Open Official PDF", kIds.a4k_acc_pdf, false, 2);
                     }
                   }
                 });
  }

  // ==========================================================================
  // 7. RETARGETABLE GRAPHICS (RTG) CARDS (ONLY COMPATIBLE MODELS & CARDS)
  // ==========================================================================
  if (is_a500_series || c.a600 || c.a1200 || c.walker || is_z2_box || is_z3_box || bus_pci) {
    std::vector<PopupChoice> rtg_choices;
    rtg_choices.push_back({kIds.rtg_card_none, L"None (Native Amiga OCS / ECS / AGA Video Only)", c.rtg_card == 0});
    int compat_count = 0;
    for (int cid = 1; cid <= RtgCard::kCardCount; ++cid) {
      if (RtgCard::is_compatible(cid, c.a600, c.a1200 || c.walker, is_z2_box,
                                 is_z3_box || (bus_pci && Machine::is_voodoo_rtg_card(cid)),
                                 is_a500_series)) {
        if (const auto* inf = RtgCard::card_info(cid)) {
          std::wstring lbl = widen_utf8(std::string(inf->name) + " \u2014 " + inf->chipset + " (" +
                                        inf->bus_desc + ", " + std::to_string(inf->default_vram_mb) + " MB)");
          rtg_choices.push_back({kIds.rtg_card_none + cid, lbl, c.rtg_card == cid});
          ++compat_count;
        }
      }
    }
    const auto* cur_rtg = RtgCard::card_info(c.rtg_card);
    std::wstring cur_rtg_lbl = cur_rtg
        ? widen_utf8(std::string(cur_rtg->name) + " (" + cur_rtg->chipset + ", " + cur_rtg->bus_desc + ")")
        : L"None (Native Amiga OCS / ECS / AGA Video Only)";
    wchar_t rtg_sub[180];
    wsprintfW(rtg_sub, L"%d compatible RTG / SAGA cards available for this model (Picasso96 / CyberGraphX / SAGA)", compat_count);

    draw_section(L"Retargetable Graphics (RTG) & Super AGA Expansion Card", rtg_sub,
                 [&](int& ry) {
                   draw_row_label(ry, L"RTG Graphics Card:");
                   add_dropdown(row_x0, ry, 480, cur_rtg_lbl, rtg_choices);

                   if (cur_rtg) {
                     if (c.rtg_card == 27) {
                       ry += 34;
                       draw_row_label(ry, L"Vampire V4 Core:");
                       int rx = row_x0;
                       add_pill(rx, ry, 470,
                                L"CPU Required & Auto-Set: Apollo Core 68080 (AMMX / FPU / MMU) + 2M Chip + 128M Fast",
                                kIds.rtg_card_none + 27, true);
                     } else if (Machine::is_voodoo_rtg_card(c.rtg_card)) {
                       ry += 34;
                       draw_row_label(ry, L"3dfx Voodoo PCI:");
                       int rx = row_x0;
                       const wchar_t* vlbl = L"PCI Bridge + 3dfx Voodoo 3 3000 PCI (16 MB @ 166 MHz, 0x121A:0x0005, Warp3D)";
                       if (c.rtg_card == 31) vlbl = L"PCI Busboard + 3dfx Voodoo Banshee PCI (16 MB SGRAM @ 100 MHz, 0x121A:0x0003, Warp3D)";
                       else if (c.rtg_card == 32) vlbl = L"PCI Busboard + 3dfx Voodoo 3 2000 PCI (16 MB SDRAM @ 143 MHz, 0x121A:0x0005, Warp3D)";
                       else if (c.rtg_card == 33) vlbl = L"PCI Busboard + 3dfx Voodoo 4 4500 PCI (32 MB VSA-100 Napalm @ 166 MHz, 2x FSAA, W3D_Napalm)";
                       else if (c.rtg_card == 34) vlbl = L"PCI Busboard + 3dfx Voodoo 5 5500 PCI (64 MB Dual VSA-100 SLI @ 166 MHz, 4x RGSSAA, W3D_Napalm)";
                       add_pill(rx, ry, 515, vlbl, kIds.rtg_card_none + c.rtg_card, true);
                     }
                     ry += 34;
                     draw_row_label(ry, L"Video RAM (VRAM):");
                     int rx = row_x0;
                     wchar_t def_lbl[32];
                     wsprintfW(def_lbl, L"Default (%d MB)", cur_rtg->default_vram_mb);
                     add_pill(rx, ry, 115, def_lbl, kIds.rtg_vram_def, c.rtg_vram_mb == 0);
                     const int vms[7] = {1, 2, 4, 8, 16, 32, 64};
                     for (int i = 0; i < 7; ++i) {
                       if (vms[i] <= cur_rtg->max_vram_mb) {
                         wchar_t vl[20];
                         wsprintfW(vl, L"%d MB", vms[i]);
                         add_pill(rx, ry, 58, vl, kIds.rtg_vram_1 + i, c.rtg_vram_mb == vms[i]);
                       }
                     }
                     ry += 34;
                     draw_row_label(ry, L"Driver Install Disks:");
                     rx = row_x0;
                     add_pill(rx, ry, 160, L"Insert Driver Disk (DF0:)", kIds.rtg_insert_drv0, false, 2);
                     add_pill(rx, ry, 160, L"Insert Driver Disk (DF1:)", kIds.rtg_insert_drv1, false, 2);
                     if (c.rtg_card == 21 || c.rtg_card == 22) {
                       add_pill(rx, ry, 160, L"Mount Picasso II .LHA", kIds.rtg_mount_lha_p2, false, 3);
                     } else if (c.rtg_card == 23) {
                       add_pill(rx, ry, 160, L"Mount Picasso IV .LHA", kIds.rtg_mount_lha_p4, false, 3);
                     } else if (c.rtg_card == 12 || c.rtg_card == 13 || c.rtg_card == 14) {
                       add_pill(rx, ry, 160, L"Mount Retina v2.3 .LHA", kIds.rtg_mount_lha_ret, false, 3);
                     } else if (c.rtg_card == 27) {
                       add_pill(rx, ry, 155, L"Mount SAGADriver.lha", kIds.rtg_mount_lha_saga, false, 3);
                       add_pill(rx, ry, 145, L"Mount Picasso96.lha", kIds.rtg_mount_lha_p96, false, 3);
                     } else if (Machine::is_voodoo_rtg_card(c.rtg_card)) {
                       add_pill(rx, ry, 155, L"Mount Prometheus v2.5", kIds.rtg_mount_prom_lha, false, 3);
                       add_pill(rx, ry, 145, L"Mount Voodoo.lha", kIds.rtg_mount_voodoo_lha, false, 3);
                     } else if (c.rtg_card == 29) {
                       add_pill(rx, ry, 175, L"Mount zz9000-drivers.lha", kIds.zz9000_mount_lha, false, 3);
                       add_pill(rx, ry, 155,
                                (c.audio_card == 135) ? L"ZZ9000AX Audio: ON" : L"ZZ9000AX Audio: OFF",
                                kIds.zz9000ax_toggle, c.audio_card == 135);
                     }
                     if (Machine::is_voodoo_rtg_card(c.rtg_card) || c.rtg_card == 16 || c.rtg_card == 18 || c.rtg_card == 19) {
                       ry += 34;
                       draw_row_label(ry, L"Warp3D & Warp3D PPC:");
                       rx = row_x0;
                       add_pill(rx, ry, 155, L"Warp3D+PPC Disk (DF0:)", kIds.rtg_insert_warp3d_adf, false, 2);
                       add_pill(rx, ry, 155, L"Mount Warp3D-4.2a.lha", kIds.rtg_mount_warp3d_lha, false, 3);
                       add_pill(rx, ry, 165, L"Mount Warp3D_CPU_PPC.lha", kIds.rtg_mount_warp3d_ppc, false, 3);
                     }
                     ry += 34;
                     draw_row_label(ry, L"Picasso96 & CGX Disks:");
                     rx = row_x0;
                     add_pill(rx, ry, 118, L"P96 Disk (DF0:)", kIds.rtg_insert_p96_adf, false, 2);
                     add_pill(rx, ry, 118, L"Mount P96.lha", kIds.rtg_mount_lha_p96, false, 3);
                     add_pill(rx, ry, 118, L"CGX v3 (DF0:)", kIds.rtg_insert_cgx3_adf, false, 2);
                     add_pill(rx, ry, 118, L"CGX v4 (DF0:)", kIds.rtg_insert_cgx4_adf, false, 2);
                     add_pill(rx, ry, 118, L"Mount CGX3.lha", kIds.rtg_mount_cgx3_lha, false, 3);
                     ry += 34;
                     draw_row_label(ry, L"Manuals & Firmware:");
                     rx = row_x0;
                     {
                       std::wstring rom_lbl = (cur_rtg->rom_file && cur_rtg->rom_file[0] != '\0')
                           ? (L"ROM: " + short_filename(cur_rtg->rom_file, L"Auto") + L" (Auto)")
                           : L"Select ROM File...";
                       add_pill(rx, ry, 185, rom_lbl.c_str(), kIds.browse_exp_rom, true, 3);
                     }
                     add_pill(rx, ry, 125, L"View Card Manual", kIds.rtg_view_manual, false, 2);
                     if (cur_rtg->manual_pdf && cur_rtg->manual_pdf[0] != '\0') {
                       add_pill(rx, ry, 130, L"Open Official PDF", kIds.rtg_view_pdf, false, 2);
                     }
                     add_pill(rx, ry, 125, L"Manuals Folder...", kIds.rtg_open_folder, false, 3);
                   }
                 });
  }

  // ==========================================================================
  // 7B. NETWORKING (ETHERNET / ARCNET / APPLETALK) CARDS (ONLY COMPATIBLE MODELS)
  // ==========================================================================
  if (is_a500_series || c.a600 || c.a1200 || is_z2_box || is_z3_box) {
    std::vector<PopupChoice> net_choices;
    net_choices.push_back({kIds.net_card_none, L"None (No Network Expansion Card)", c.net_card == 0});
    int net_compat = 0;
    for (int cid = 1; cid <= NetworkCard::kCardCount; ++cid) {
      if (NetworkCard::is_compatible(cid, is_a500_series, c.a600, c.a1200, is_z2_box, is_z3_box)) {
        if (const auto* inf = NetworkCard::card_info(cid)) {
          std::wstring lbl = widen_utf8(std::string(inf->name) + " \u2014 " + inf->controller +
                                        " (" + inf->bus_desc + ", " + inf->sana2_device + ")");
          net_choices.push_back({kIds.net_card_none + cid, lbl, c.net_card == cid});
          ++net_compat;
        }
      }
    }
    const auto* cur_net = NetworkCard::card_info(c.net_card);
    std::wstring cur_net_lbl = cur_net
        ? widen_utf8(std::string(cur_net->name) + " (" + cur_net->controller + ", " + cur_net->sana2_device + ")")
        : L"None (No Network Expansion Card)";
    wchar_t net_sub[160];
    wsprintfW(net_sub, L"%d compatible network cards available for this model (SANA-II / AmiTCP / Roadshow)", net_compat);

    draw_section(L"Networking (Ethernet / ARCNET / AppleTalk) Expansion Card", net_sub,
                 [&](int& ry) {
                   draw_row_label(ry, L"Network Card:");
                   add_dropdown(row_x0, ry, 480, cur_net_lbl, net_choices);

                   if (cur_net) {
                     ry += 34;
                     draw_row_label(ry, L"Host Network Bridge:");
                     {
                       int rx = row_x0;
                       std::wstring b_lbl = widen_utf8(
                           std::string("Auto-Mapped to Host Network \u2014 ") + cur_net->sana2_device +
                           " (DHCP 10.0.2.15 / GW 10.0.2.2 / DNS)");
                       add_pill(rx, ry, 460, b_lbl.c_str(), 0, true);
                     }

                     if (c.net_card == 16) {  // Zeus ConneXion A2065 Emulation Jumper
                       ry += 34;
                       draw_row_label(ry, L"ConneXion Jumper:");
                       int rx = row_x0;
                       add_pill(rx, ry, 210, L"Native Zeus Mode (2189/1)", kIds.net_a2065_emu, !c.net_a2065_emu);
                       add_pill(rx, ry, 230, L"Commodore A2065 Emulation (514/112)", kIds.net_a2065_emu, c.net_a2065_emu);
                     } else if (c.net_card == 4) {  // Commodore A560 Optional RAM
                       ry += 34;
                       draw_row_label(ry, L"A560 Onboard RAM:");
                       int rx = row_x0;
                       add_pill(rx, ry, 95, L"0 KB RAM", kIds.net_a560_ram0, c.net_a560_ram_kb == 0);
                       add_pill(rx, ry, 105, L"512 KB RAM", kIds.net_a560_ram512, c.net_a560_ram_kb == 512);
                       add_pill(rx, ry, 105, L"1 MB RAM", kIds.net_a560_ram1024, c.net_a560_ram_kb == 1024);
                     } else if (c.net_card == 24) {  // RMF QuickNet 1200 SIMM RAM & FPU
                       ry += 34;
                       draw_row_label(ry, L"QuickNet 1200 RAM:");
                       int rx = row_x0;
                       add_pill(rx, ry, 72, L"0 MB", kIds.net_qnet1200_ram0, c.net_qnet1200_ram_mb == 0);
                       add_pill(rx, ry, 72, L"2 MB", kIds.net_qnet1200_ram2, c.net_qnet1200_ram_mb == 2);
                       add_pill(rx, ry, 72, L"4 MB", kIds.net_qnet1200_ram4, c.net_qnet1200_ram_mb == 4);
                       add_pill(rx, ry, 72, L"8 MB", kIds.net_qnet1200_ram8, c.net_qnet1200_ram_mb == 8);
                       add_pill(rx, ry, 145, L"68882 FPU @ 50 MHz", kIds.net_qnet1200_fpu, c.net_qnet1200_fpu);
                     }

                     ry += 34;
                     draw_row_label(ry, L"SANA-II Driver Disks:");
                     int rx = row_x0;
                     add_pill(rx, ry, 165, L"Insert Net Driver (DF0:)", kIds.net_insert_drv0, false, 2);
                     add_pill(rx, ry, 165, L"Insert Net Driver (DF1:)", kIds.net_insert_drv1, false, 2);
                     if (c.net_card == 12) {
                       add_pill(rx, ry, 155, L"Mount Ariadne .LHA", kIds.net_mount_lha_ariadne, false, 3);
                     } else if (c.net_card == 13) {
                       add_pill(rx, ry, 160, L"Mount Ariadne II .LHA", kIds.net_mount_lha_ariadne2, false, 3);
                     } else if (c.net_card == 23 || c.net_card == 24) {
                       add_pill(rx, ry, 160, L"Mount QuickNet .LHA", kIds.net_mount_lha_quicknet, false, 3);
                     }

                     ry += 34;
                     draw_row_label(ry, L"Manuals & Firmware:");
                     rx = row_x0;
                     {
                       std::wstring rom_lbl = (cur_net->rom_file && cur_net->rom_file[0] != '\0')
                           ? (L"ROM: " + short_filename(cur_net->rom_file, L"Auto") + L" (Auto)")
                           : L"Select ROM File...";
                       add_pill(rx, ry, 195, rom_lbl.c_str(), kIds.browse_exp_rom, true, 3);
                     }
                     add_pill(rx, ry, 130, L"View Card Manual", kIds.net_view_manual, false, 2);
                     if (cur_net->manual_pdf && cur_net->manual_pdf[0] != '\0') {
                       add_pill(rx, ry, 140, L"Open Official PDF", kIds.net_view_pdf, false, 2);
                     }
                   }
                 });
  }

  // ==========================================================================
  // 7C. STORAGE (SCSI / IDE / MFM / FLOPPY) EXPANSION CARDS (COMPATIBLE MODELS)
  // ==========================================================================
  {
    std::vector<PopupChoice> scsi_exp_choices;
    scsi_exp_choices.push_back({kIds.scsi_card_none, L"None (Default System Storage Only)", c.scsi_card == 0});
    int scsi_compat = 0;
    for (int cid = 1; cid <= StorageCard::kCardCount; ++cid) {
      if (StorageCard::is_compatible(cid, c.a1000, is_a500_series, c.a600, c.a1200,
                                     is_z2_box, c.a3000 != 0 || bus_z3, c.a4000 != 0 || bus_z3, c.cdtv, c.cd32)) {
        if (const auto* inf = StorageCard::card_info(cid)) {
          std::wstring lbl = widen_utf8(std::string(inf->manufacturer) + " " + inf->name + " \u2014 " +
                                        inf->controller + " (" + inf->bus_desc + ", " + inf->device_name + ")");
          scsi_exp_choices.push_back({kIds.scsi_card_none + cid, lbl, c.scsi_card == cid});
          ++scsi_compat;
        }
      }
    }
    const auto* cur_scsi = StorageCard::card_info(c.scsi_card);
    std::wstring cur_scsi_lbl = cur_scsi
        ? widen_utf8(std::string(cur_scsi->manufacturer) + " " + cur_scsi->name + " (" +
                     cur_scsi->controller + ", " + cur_scsi->device_name + ")")
        : L"None (Default System Storage Only)";
    wchar_t scsi_sub[180];
    wsprintfW(scsi_sub,
              L"%d compatible storage controllers for this model (attaches 40 MB HD; install drivers from disk)",
              scsi_compat);

    draw_section(L"Storage (SCSI / IDE / MFM / Floppy) Expansion Card", scsi_sub,
                 [&](int& ry) {
                   draw_row_label(ry, L"Storage Controller:");
                   add_dropdown(row_x0, ry, 480, cur_scsi_lbl, scsi_exp_choices);

                   if (cur_scsi) {
                     ry += 34;
                     draw_row_label(ry, L"Onboard Fast RAM:");
                     int rx = row_x0;
                     add_pill(rx, ry, 75, L"0 MB", kIds.scsi_card_ram0, c.scsi_card_ram_mb == 0);
                     add_pill(rx, ry, 75, L"2 MB", kIds.scsi_card_ram2, c.scsi_card_ram_mb == 2);
                     add_pill(rx, ry, 75, L"4 MB", kIds.scsi_card_ram4, c.scsi_card_ram_mb == 4);
                     add_pill(rx, ry, 75, L"8 MB", kIds.scsi_card_ram8, c.scsi_card_ram_mb == 8);
                     if (!c.cd32) {
                       std::wstring hdlbl = L"40 MB HD: " + short_filename(c.hdf, L"Attached (DH0:)");
                       add_pill(rx, ry, 195, hdlbl.c_str(), kIds.scsi_hd0_attach, !c.hdf.empty() || !c.scsi_hd0.empty(), 2);
                     }

                     ry += 34;
                     draw_row_label(ry, L"Driver Install Disks:");
                     rx = row_x0;
                     add_pill(rx, ry, 175, L"Insert Storage Driver (DF0:)", kIds.scsi_card_drv0, false, 2);
                     if (!c.cdtv && !c.cd32) {
                       add_pill(rx, ry, 175, L"Insert Storage Driver (DF1:)", kIds.scsi_card_drv1, false, 2);
                     }
                     if (cur_scsi->install_pkg && cur_scsi->install_pkg[0] != '\0') {
                       add_pill(rx, ry, 175, L"Mount Official Driver Pkg", kIds.scsi_card_pkg, false, 3);
                     }

                     ry += 34;
                     draw_row_label(ry, L"Manuals & Firmware:");
                     rx = row_x0;
                     {
                       std::wstring rom_lbl = (cur_scsi->rom_file && cur_scsi->rom_file[0] != '\0')
                           ? (L"ROM: " + short_filename(cur_scsi->rom_file, L"Auto") + L" (Auto)")
                           : L"Select ROM File...";
                       add_pill(rx, ry, 195, rom_lbl.c_str(), kIds.browse_exp_rom, true, 3);
                     }
                     add_pill(rx, ry, 130, L"View Card Manual", kIds.scsi_card_man, false, 2);
                     if (cur_scsi-> manual_pdf && cur_scsi->manual_pdf[0] != '\0') {
                       add_pill(rx, ry, 140, L"Open Official PDF", kIds.scsi_card_pdf, false, 2);
                     }

                     if ((c.scsi_card >= 119 && c.scsi_card <= 124) || c.scsi_card == 127 || c.scsi_card == 116) {
                       ry += 34;
                       draw_row_label(ry, L"Catweasel Disks:");
                       rx = row_x0;
                       add_pill(rx, ry, 175, L"Mount Any Disk (DF0:/CW0:)", kIds.catweasel_mount_df0, false, 3);
                       if (!c.cdtv && !c.cd32) {
                         add_pill(rx, ry, 175, L"Mount Any Disk (DF1:/CW1:)", kIds.catweasel_mount_df1, false, 3);
                       }
                       add_pill(rx, ry, 145, L"Sample Foreign Disks...", kIds.catweasel_mount_sample, false, 2);

                       ry += 34;
                       draw_row_label(ry, L"Mounted Format:");
                       rx = row_x0;
                       std::wstring cw_fmt_lbl = L"Supports: Amiga (.ADF/.DMS), PC (.IMG/.IMA), Atari ST (.ST/.MSA), C64 (.D64/.D71/.D81), Apple II/Mac (.DSK/.PO/.MAC), CPC/BBC (.DSK/.SSD)";
                       if (!c.df0.empty()) {
                         CatweaselDiskInfo cwi;
                         if (load_catweasel_disk_image(c.df0, cwi) && cwi.format != CatweaselDiskFormat::None) {
                           cw_fmt_lbl = widen_utf8("CW0: " + cwi.format_name + " [" + cwi.volume_label + "] -> " + cwi.dos_driver_name);
                         }
                       }
                       add_pill(rx, ry, 510, cw_fmt_lbl.c_str(), 0, true);
                     }
                   }
                 });
  }

  // ==========================================================================
  // 7D. MEMORY (CHIP / SLOW / FAST ZORRO I-II-III / TRAPDOOR) EXPANSION CARDS
  // ==========================================================================
  {
    std::vector<PopupChoice> ram_exp_choices;
    ram_exp_choices.push_back({kIds.ram_card_none, L"None (Default Motherboard / Generic RAM Only)", c.ram_card == 0});
    int ram_compat = 0;
    for (int cid = 1; cid <= RamCard::kCardCount; ++cid) {
      if (RamCard::is_compatible(cid, c.a1000, is_a500_series, c.a600, c.a1200,
                                 is_z2_box, c.a3000 != 0 || bus_z3, c.a4000 != 0 || bus_z3, c.cdtv)) {
        if (const auto* inf = RamCard::card_info(cid)) {
          const char* mtype = "Fast";
          switch (inf->mem_type) {
            case RamCard::kMemChip: mtype = "Chip RAM"; break;
            case RamCard::kMemSlow: mtype = "Slow/Ranger RAM"; break;
            case RamCard::kMemFastZ1: mtype = "Zorro I 16-bit Fast"; break;
            case RamCard::kMemFastZ2: mtype = "Zorro II 16-bit Fast"; break;
            case RamCard::kMemFast32: mtype = "32-bit Fast RAM"; break;
            case RamCard::kMemFastZ3: mtype = "Zorro III 32-bit Fast"; break;
            case RamCard::kMemChipAndSlow: mtype = "Chip + Slow/Ranger"; break;
          }
          uint32_t mkb = inf->default_kb;
          std::string max_s = (mkb >= 1024 && (mkb % 1024) == 0)
                                  ? (std::to_string(mkb / 1024) + " MB")
                                  : (std::to_string(mkb) + " KB");
          std::wstring lbl = widen_utf8(std::string(inf->manufacturer) + " " + inf->name + " \u2014 up to " +
                                        max_s + " " + mtype + " (" + inf->bus_desc + ")");
          ram_exp_choices.push_back({kIds.ram_card_none + cid, lbl, c.ram_card == cid});
          ++ram_compat;
        }
      }
    }
    const auto* cur_ram = RamCard::card_info(c.ram_card);
    std::wstring cur_ram_lbl = cur_ram
        ? widen_utf8(std::string(cur_ram->manufacturer) + " " + cur_ram->name + " (" + cur_ram->bus_desc + ")")
        : L"None (Default Motherboard / Generic RAM Only)";
    wchar_t ram_sub[190];
    wsprintfW(ram_sub,
              L"%d compatible memory boards for this model (Chip, Slow/Ranger, Zorro I/II/III, Trapdoor & PCMCIA rules)",
              ram_compat);

    draw_section(L"Memory (Chip / Slow / Fast Zorro I-II-III / Trapdoor) Expansion Card", ram_sub,
                 [&](int& ry) {
                   draw_row_label(ry, L"Memory Expansion:");
                   add_dropdown(row_x0, ry, 480, cur_ram_lbl, ram_exp_choices);

                   if (cur_ram) {
                     uint32_t eff_kb = c.ram_card_kb > 0 ? c.ram_card_kb : cur_ram->default_kb;
                     if (c.ram_card_pcmcia_ok && cur_ram->pcmcia_limit_kb > 0 && eff_kb > cur_ram->pcmcia_limit_kb) {
                       eff_kb = cur_ram->pcmcia_limit_kb;
                     }

                     ry += 34;
                     draw_row_label(ry, L"Board Capacity:");
                     int rx = row_x0;
                     for (int si = 0; si < 6; ++si) {
                       uint32_t skb = cur_ram->sizes_kb[si];
                       if (skb == 0) continue;
                       wchar_t slbl[40];
                       if (skb >= 1024 && (skb % 1024) == 0) {
                         wsprintfW(slbl, L"%u MB", skb / 1024);
                       } else if (skb == 1536) {
                         wsprintfW(slbl, L"1.5 MB");
                       } else if (skb == 2560) {
                         wsprintfW(slbl, L"2.5 MB");
                       } else if (skb == 3584) {
                         wsprintfW(slbl, L"3.5 MB");
                       } else if (skb == 5632) {
                         wsprintfW(slbl, L"5.5 MB");
                       } else if (skb == 9216) {
                         wsprintfW(slbl, L"9 MB");
                       } else if (skb == 10240) {
                         wsprintfW(slbl, L"10 MB");
                       } else {
                         wsprintfW(slbl, L"%u KB", skb);
                       }
                       bool sel = (c.ram_card_kb == 0) ? (skb == cur_ram->default_kb) : (c.ram_card_kb == skb);
                       add_pill(rx, ry, 72, slbl, kIds.ram_card_sz0 + si, sel);
                     }

                     ry += 34;
                     draw_row_label(ry, L"Bus Speed & Type:");
                     rx = row_x0;
                     {
                       const char* mtype = "Fast RAM";
                       switch (cur_ram->mem_type) {
                         case RamCard::kMemChip: mtype = "Chip RAM (DMA Agnus)"; break;
                         case RamCard::kMemSlow: mtype = "Slow/Ranger ($C00000)"; break;
                         case RamCard::kMemFastZ1: mtype = "Zorro I 16-bit Fast"; break;
                         case RamCard::kMemFastZ2: mtype = "Zorro II 16-bit Fast"; break;
                         case RamCard::kMemFast32: mtype = "32-bit Local/Trapdoor Fast"; break;
                         case RamCard::kMemFastZ3: mtype = "Zorro III 32-bit Fast ($10000000)"; break;
                         case RamCard::kMemChipAndSlow: mtype = "Chip + Slow/Ranger (Gary)"; break;
                       }
                       const char* bspd = "7.09 MHz";
                       switch (cur_ram->bus_speed) {
                         case RamCard::kSpeedChipSlow: bspd = "7.09 MHz Chip/Slow Bus"; break;
                         case RamCard::kSpeedZorro1: bspd = "7.14 MHz Zorro I Bus"; break;
                         case RamCard::kSpeedZorro2: bspd = "Zorro II 16-bit Bus (~3.5 MB/s)"; break;
                         case RamCard::kSpeedFast32: bspd = "32-bit Zero-Wait CPU Bus"; break;
                         case RamCard::kSpeedZorro3: bspd = "Zorro III 32-bit Bus (~15 MB/s)"; break;
                       }
                       std::string badge = std::string(mtype) + " @ " + bspd;
                       if (cur_ram->has_rtc) badge += " + RTC";
                       add_pill(rx, ry, 460, widen_utf8(badge).c_str(), 0, true);
                     }

                     if (cur_ram->pcmcia_limit_kb > 0 && (c.a600 || c.a1200)) {
                       ry += 34;
                       draw_row_label(ry, L"PCMCIA Slot Mode:");
                       rx = row_x0;
                       uint32_t raw_kb = c.ram_card_kb > 0 ? c.ram_card_kb : cur_ram->default_kb;
                       bool blocks = !c.ram_card_pcmcia_ok && (raw_kb > cur_ram->pcmcia_limit_kb);
                       wchar_t lim_s[48];
                       if (cur_ram->pcmcia_limit_kb == 5632) {
                         wsprintfW(lim_s, L"PCMCIA-Friendly Jumper (Cap at 5.5 MB)");
                       } else {
                         wsprintfW(lim_s, L"PCMCIA-Friendly Jumper (Cap at %u MB)", cur_ram->pcmcia_limit_kb / 1024);
                       }
                       add_pill(rx, ry, 235, lim_s, kIds.ram_card_pcmcia, c.ram_card_pcmcia_ok);
                       add_pill(rx, ry, 235,
                                blocks ? L"Status: PCMCIA DISABLED (>4MB Overlap)"
                                       : L"Status: PCMCIA Slot Active & Usable",
                                0, !blocks, blocks ? 3 : 2);
                     }

                     if (cur_ram->has_fpu_socket) {
                       ry += 34;
                       draw_row_label(ry, L"Onboard FPU Socket:");
                       rx = row_x0;
                       add_pill(rx, ry, 125, c.ram_card_fpu ? L"68882 FPU: ON" : L"68882 FPU: OFF",
                                kIds.ram_card_fpu, c.ram_card_fpu);
                       const int fmhz[6] = {14, 16, 25, 33, 40, 50};
                       int cur_fm = c.ram_card_fpu_mhz > 0 ? c.ram_card_fpu_mhz : 25;
                       for (int fi = 0; fi < 6; ++fi) {
                         wchar_t fl[24];
                         wsprintfW(fl, L"%d MHz", fmhz[fi]);
                         add_pill(rx, ry, 54, fl, kIds.ram_card_fpu_mhz0 + fi, c.ram_card_fpu && cur_fm == fmhz[fi]);
                       }
                     }

                     ry += 34;
                     draw_row_label(ry, L"Utility & AddMem Disk:");
                     rx = row_x0;
                     add_pill(rx, ry, 170, L"Insert Utility Disk (DF0:)", kIds.ram_card_drv0, false, 2);
                     if (!c.cdtv && !c.cd32) {
                       add_pill(rx, ry, 170, L"Insert Utility Disk (DF1:)", kIds.ram_card_drv1, false, 2);
                     }
                     if (cur_ram->install_pkg && cur_ram->install_pkg[0] != '\0') {
                       add_pill(rx, ry, 165, L"Mount Official Utility Pkg", kIds.ram_card_pkg, false, 3);
                     }

                     ry += 34;
                     draw_row_label(ry, L"Manuals & Reference:");
                     rx = row_x0;
                     add_pill(rx, ry, 145, L"View Board Manual", kIds.ram_card_man, false, 2);
                     if (cur_ram->manual_pdf && cur_ram->manual_pdf[0] != '\0') {
                       add_pill(rx, ry, 150, L"Open Official PDF", kIds.ram_card_pdf, false, 2);
                     }
                   }
                 });
  }

  // ==========================================================================
  // 7E. AUDIO / SOUND SAMPLER / MIDI EXPANSION CARDS (ALL 134 CARDS)
  // ==========================================================================
  {
    std::vector<PopupChoice> aud_choices;
    aud_choices.push_back({kIds.audio_card_none, L"None (Standard 4-Channel 8-bit Paula Audio Only)", c.audio_card == 0});
    int aud_compat = 0;
    const bool is_a500_only = is_a500_series && !c.a500_plus;
    for (int cid = 1; cid <= AudioCard::kCardCount; ++cid) {
      if (AudioCard::is_compatible(cid, c.a1000, is_a500_only, c.a500_plus,
                                   c.a600, c.a1200, is_z2_box,
                                   c.a3000 != 0 || bus_z3, c.a4000 != 0 || bus_z3, c.cdtv, c.cd32)) {
        if (const auto* inf = AudioCard::card_info(cid)) {
          std::wstring lbl = widen_utf8(std::string(inf->manufacturer) + " " + inf->name + " \u2014 " +
                                        inf->chip_name + " (" + inf->bus_desc + ")");
          aud_choices.push_back({kIds.audio_card_none + cid, lbl, c.audio_card == cid});
          ++aud_compat;
        }
      }
    }
    const auto* cur_aud = AudioCard::card_info(c.audio_card);
    std::wstring cur_aud_lbl = cur_aud
        ? widen_utf8(std::string(cur_aud->manufacturer) + " " + cur_aud->name + " (" +
                     cur_aud->chip_name + ", " + cur_aud->bus_desc + ")")
        : L"None (Standard 4-Channel 8-bit Paula Audio Only)";
    wchar_t aud_sub[190];
    wsprintfW(aud_sub,
              L"%d compatible audio / sampler / MIDI expansions for this model (Windows MIDI In/Out & Audio Input)",
              aud_compat);

    draw_section(L"Audio / Sound Sampler / MIDI Expansion Card", aud_sub,
                 [&](int& ry) {
                   draw_row_label(ry, L"Audio Expansion:");
                   add_dropdown(row_x0, ry, 480, cur_aud_lbl, aud_choices);

                   if (cur_aud) {
                     ry += 34;
                     draw_row_label(ry, L"Audio Chip & Bus:");
                     int rx = row_x0;
                     {
                       std::string badge = std::string(cur_aud->chip_name) + " \u2014 " + cur_aud->bus_desc;
                       if (cur_aud->sample_bits > 0) {
                         badge += " (" + std::to_string(cur_aud->sample_bits) + "-bit, " +
                                  std::to_string(cur_aud->max_rate_hz / 1000) + " kHz)";
                       }
                       add_pill(rx, ry, 480, widen_utf8(badge).c_str(), 0, true);
                     }

                     if (cur_aud->has_midi) {
                       ry += 34;
                       draw_row_label(ry, L"Windows MIDI Bridge:");
                       rx = row_x0;
                       add_pill(rx, ry, 480,
                                L"MIDI In/Out Hooked to Windows MIDI Subsystem (winmm MIDI_MAPPER @ 31,250 baud)",
                                0, true, 2);
                     }

                     if (cur_aud->has_sampler || cur_aud->chip_type == AudioCard::kChipAnalogEq) {
                       if (cur_aud->has_sampler) {
                         ry += 34;
                         draw_row_label(ry, L"Sampler Input Hook:");
                         rx = row_x0;
                         add_pill(rx, ry, 185, L"Windows Audio Input (Mic/Line)",
                                  kIds.audio_src_mic, c.audio_sampler_source == 0);
                         add_pill(rx, ry, 150, L"440/880 Hz Test Tone",
                                  kIds.audio_src_tone, c.audio_sampler_source == 1);
                         add_pill(rx, ry, 135, L"Paula Loopback",
                                  kIds.audio_src_paula, c.audio_sampler_source == 2);
                       }
                       ry += 34;
                       draw_row_label(ry, cur_aud->has_sampler ? L"Sampler Input Gain:" : L"Amplifier / EQ Gain:");
                       rx = row_x0;
                       add_pill(rx, ry, 85, L"50% (-6 dB)", kIds.audio_gain_50, c.audio_gain_pct == 50);
                       add_pill(rx, ry, 95, L"100% (0 dB)", kIds.audio_gain_100, c.audio_gain_pct == 100);
                       add_pill(rx, ry, 95, L"150% (+3.5 dB)", kIds.audio_gain_150, c.audio_gain_pct == 150);
                       add_pill(rx, ry, 95, L"200% (+6 dB)", kIds.audio_gain_200, c.audio_gain_pct == 200);
                     }

                     ry += 34;
                     draw_row_label(ry, L"Software & Drivers:");
                     rx = row_x0;
                     add_pill(rx, ry, 165, L"Insert Audio Disk (DF0:)", kIds.audio_drv0, false, 2);
                     if (!c.cdtv && !c.cd32) {
                       add_pill(rx, ry, 165, L"Insert Audio Disk (DF1:)", kIds.audio_drv1, false, 2);
                     }
                     if (cur_aud->install_pkg && cur_aud->install_pkg[0] != '\0') {
                       add_pill(rx, ry, 165, L"Mount Official Software Pkg", kIds.audio_pkg, false, 3);
                     }

                     ry += 34;
                     draw_row_label(ry, L"Manuals & Reference:");
                     rx = row_x0;
                     add_pill(rx, ry, 145, L"View Audio Manual", kIds.audio_man, false, 2);
                     if (cur_aud->manual_pdf && cur_aud->manual_pdf[0] != '\0') {
                       add_pill(rx, ry, 150, L"Open Official PDF", kIds.audio_pdf, false, 2);
                     }
                   }
                 });
  }

  // ==========================================================================
  // 7D. AMIGA 2500 CPU SLOT ACCELERATOR (A2620 / A2630)
  // ==========================================================================
  if (c.a2500 != 0) {
    draw_section(L"Amiga 2500 CPU Slot Accelerator (Commodore A2620 / A2630)",
                 L"86-pin CPU slot accelerator with 32-bit Fast RAM, 68882 FPU, and MMU",
                 [&](int& ry) {
                   draw_row_label(ry, L"A2500 CPU Card:");
                   int rx = row_x0;
                   int cmd_020 = (c.a2500 == 2) ? kIds.model_a2500b_20 : kIds.model_a2500a_20;
                   int cmd_030 = (c.a2500 == 2) ? kIds.model_a2500b_30 : kIds.model_a2500a_30;
                   add_pill(rx, ry, 225, L"A2620 (68020 + 68882 + 2M Fast)", cmd_020, c.a2500_cpu == 0);
                   add_pill(rx, ry, 225, L"A2630 (68030 + 68882 + 4M Fast)", cmd_030, c.a2500_cpu == 1);
                   ry += 34;
                   draw_row_label(ry, L"MMU & ROM:");
                   rx = row_x0;
                   add_pill(rx, ry, 140, L"MMU MapROM", kIds.mmu_maprom, c.mmu_maprom);
                   add_pill(rx, ry, 165, L"Select A2620/A2630 ROM...", kIds.browse_exp_rom, false, 3);
                   if (c.a2500 == 3) {
                     add_pill(rx, ry, 160, L"Attach UNIX Tape...", kIds.a3000_tape_file, !c.tape_path.empty(), 2);
                   }
                 });
  }

  // ==========================================================================
  // 8. ZORRO II / III SCSI, RAM & SERIAL EXPANSIONS (A1500 / A2000 / A2500 / A3000 / A4000)
  // ==========================================================================
  if (is_z2_box || is_z3_box) {
    draw_section(L"Commodore Zorro SCSI Controller Expansion",
                 is_z3_box ? L"Commodore A2090 / A2090A / A2091 (Zorro II) or A4091 Fast SCSI-2 (Zorro III)"
                           : L"Commodore A2090 / A2090A / A2090B / A2091 Zorro II SCSI & ST-506 Controllers",
                 [&](int& ry) {
                   draw_row_label(ry, L"SCSI Controller:");
                   std::vector<PopupChoice> scsi_choices = {
                       {kIds.cbm_scsi_none, L"None (Use Default Motherboard / GVP Controller)", c.commodore_scsi_ctrl == 0},
                       {kIds.cbm_scsi_a2090, L"Commodore A2090 (ST-506 / SCSI Zorro II \u2014 514/1)", c.commodore_scsi_ctrl == 1},
                       {kIds.cbm_scsi_a2090a, L"Commodore A2090A (Autoboot ST-506 / SCSI \u2014 514/1)", c.commodore_scsi_ctrl == 2},
                   };
                   if (is_z2_box) {
                     scsi_choices.push_back({kIds.cbm_scsi_a2090b, L"Commodore A2090B (OEM Autoboot ST-506 / SCSI \u2014 514/1)", c.commodore_scsi_ctrl == 3});
                   }
                   scsi_choices.push_back({kIds.cbm_scsi_a2091, L"Commodore A2091 (DMAC + WD33C93A SCSI + 0..2 MB RAM \u2014 514/3)", c.commodore_scsi_ctrl == 4});
                   if (is_z3_box) {
                     scsi_choices.push_back({kIds.cbm_scsi_a4091, L"Commodore A4091 (Zorro III NCR 53C710 Fast SCSI-2 \u2014 514/84)", c.commodore_scsi_ctrl == 5});
                   }
                   std::wstring cur_sc = L"None (Use Default Motherboard / GVP Controller)";
                   for (const auto& ch : scsi_choices) {
                     if (ch.checked) cur_sc = ch.label;
                   }
                   add_dropdown(row_x0, ry, 460, cur_sc, std::move(scsi_choices));
                   if (c.commodore_scsi_ctrl == 4) {
                     ry += 34;
                     draw_row_label(ry, L"A2091 Onboard RAM:");
                     int rx = row_x0;
                     add_pill(rx, ry, 75, L"0 KB", kIds.a2091_ram0, c.a2091_ram_kb == 0);
                     add_pill(rx, ry, 80, L"512 KB", kIds.a2091_ram512, c.a2091_ram_kb == 512);
                     add_pill(rx, ry, 75, L"1 MB", kIds.a2091_ram1024, c.a2091_ram_kb == 1024);
                     add_pill(rx, ry, 75, L"2 MB", kIds.a2091_ram2048, c.a2091_ram_kb == 2048);
                   }
                   if (c.commodore_scsi_ctrl >= 1 && c.commodore_scsi_ctrl <= 5) {
                     ry += 34;
                     draw_row_label(ry, L"ROM, Drivers & Docs:");
                     int rx = row_x0;
                     int idx = c.commodore_scsi_ctrl - 1;
                     add_pill(rx, ry, 150, L"Select SCSI ROM...", kIds.browse_exp_rom, false, 3);
                     add_pill(rx, ry, 175, L"Insert Install Disk (DF0:)", kIds.drv_cbm_a2090 + idx, false, 2);
                     add_pill(rx, ry, 130, L"View Manual", kIds.man_cbm_a2090 + idx, false, 2);
                   }
                 });

    if (is_z2_box || c.a3000 != 0) {
      draw_section(L"Zorro II Fast RAM, A2232 Multi-Serial & Peripherals",
                   L"Commodore A2052 / A2058 Zorro II Fast RAM, A2232 7-port Serial, and Video/MO",
                   [&](int& ry) {
                     draw_row_label(ry, L"Zorro II RAM Card:");
                     int rx = row_x0;
                     add_pill(rx, ry, 72, L"None", kIds.z2_ram_none, c.zorro2_ram_card == 0);
                     if (is_z2_box) {
                       add_pill(rx, ry, 102, L"A2052 2 MB", kIds.z2_ram_a2052, c.zorro2_ram_card == 1);
                     }
                     add_pill(rx, ry, 102, L"A2058 2 MB", kIds.z2_ram_a2058_2, c.zorro2_ram_card == 2 && c.zorro2_ram_mb == 2);
                     add_pill(rx, ry, 102, L"A2058 4 MB", kIds.z2_ram_a2058_4, c.zorro2_ram_card == 2 && c.zorro2_ram_mb == 4);
                     add_pill(rx, ry, 102, L"A2058 8 MB", kIds.z2_ram_a2058_8, c.zorro2_ram_card == 2 && c.zorro2_ram_mb == 8);
                     ry += 34;
                     draw_row_label(ry, L"Serial & Video Slot:");
                     rx = row_x0;
                     add_pill(rx, ry, 145, L"A2232 7-Port Serial", kIds.a2232_enable, c.a2232);
                     if (c.a2232) {
                       add_pill(rx, ry, 130, L"A2232 Disk (DF0:)", kIds.a2232_disk, false, 2);
                     }
                     if (is_z2_box) {
                       add_pill(rx, ry, 160, L"A2031 Video Encoder", kIds.a2031_video, c.a2031_video);
                     }
                     if (c.a3000 != 0 || c.a2500 != 0) {
                       add_pill(rx, ry, 135, L"Attach MO Drive...", kIds.mo_attach, !c.mo_path.empty(), 3);
                     }
                   });
    }
  }

  // ==========================================================================
  // 9. COMMODORE CDTV & AMIGA CD32 EXPANSIONS
  // ==========================================================================
  if (c.cdtv) {
    draw_section(L"Commodore CDTV Multimedia & Storage Expansions",
                 L"CDTV Full Motion Video (FMV), CDTV-SCSI Controller, and External Floppy Drive",
                 [&](int& ry) {
                   draw_row_label(ry, L"CDTV Modules:");
                   int rx = row_x0;
                   add_pill(rx, ry, 160, L"CDTV FMV (MPEG-1)", kIds.cdtv_fmv, c.cdtv_fmv);
                   add_pill(rx, ry, 160, L"CDTV-SCSI Controller", kIds.cdtv_scsi, c.cdtv_scsi);
                   add_pill(rx, ry, 160, L"External Floppy (DF0:)", kIds.cdtv_ext_floppy, c.df0_enabled);
                   ry += 34;
                   draw_row_label(ry, L"ROM & Drivers:");
                   rx = row_x0;
                   add_pill(rx, ry, 160, L"Browse CDTV Ext ROM...", kIds.rom_set_base + 1, false, 3);
                   add_pill(rx, ry, 175, L"Insert CDTV-SCSI Disk", kIds.drv_cbm_a2090 + 6, false, 2);
                   add_pill(rx, ry, 135, L"View SCSI Manual", kIds.man_cbm_a2090 + 6, false, 2);
                 });
  }

  if (c.cd32) {
    draw_section(L"Amiga CD32 Console Expansions",
                 L"Commodore CD32 Full Motion Video (FMV) MPEG-1 Cartridge & External Floppy Drive",
                 [&](int& ry) {
                   draw_row_label(ry, L"CD32 Expansions:");
                   int rx = row_x0;
                   add_pill(rx, ry, 230, L"CD32 FMV MPEG-1 Cartridge", kIds.cd32_fmv, c.cd32_fmv);
                   add_pill(rx, ry, 180, L"External Floppy (DF0:)", kIds.cd32_ext_floppy, c.df0_enabled);
                   ry += 34;
                   draw_row_label(ry, L"ROM & Drivers:");
                   rx = row_x0;
                   add_pill(rx, ry, 160, L"Browse CD32 Ext ROM...", kIds.rom_set_base + 1, false, 3);
                   add_pill(rx, ry, 175, L"Insert FMV Disk (DF0:)", kIds.drv_cbm_a2090 + 7, false, 2);
                   add_pill(rx, ry, 135, L"View FMV Manual", kIds.man_cbm_cd32_fmv, false, 2);
                 });
  }

  // ==========================================================================
  // 9B. CPU & FPU PROCESSOR EXPANSIONS (a500proc, a2000proc, a1200proc, a4000proc & amiscproc)
  // ==========================================================================
  const bool is_a2000_fam = c.a1500 || c.a2000 || c.a2500 != 0;
  if (c.a1000 || is_a500_series || c.a600 || c.a1200 || is_a2000_fam || c.a3000 != 0 || c.a4000 != 0 || c.cdtv || c.cd32) {
    const wchar_t* sec_title =
        c.a1200
            ? L"Amiga 1200 / 1200HD Trapdoor Processor Expansions (amiga.resource.cx/dir/a1200proc)"
            : (c.a4000 != 0
                   ? L"Amiga 4000 / 4000T CPU Slot & Socket Processor Expansions (amiga.resource.cx/dir/a4000proc)"
                   : (is_a500_series
                          ? L"Amiga 500 / 500+ CPU & FPU Processor Expansions (amiga.resource.cx/dir/a500proc & amiscproc)"
                          : (is_a2000_fam
                                 ? L"Amiga 2000 / 1500 CPU Slot & Processor Expansions (amiga.resource.cx/dir/a2000proc & amiscproc)"
                                 : L"CPU & FPU Processor Expansions (amiga.resource.cx/dir/amiscproc, a500proc, a1200proc & a4000proc)")));
    const wchar_t* sec_sub =
        c.a1200
            ? L"All 57 A1200 150-pin Trapdoor Accelerators (68020/030/040/060 + PowerPC + 68881/68882 FPU + 256 MB Fast RAM + SCSI-2)"
            : (c.a4000 != 0
                   ? L"All 18 A4000/A4000T 200-pin CPU Slot & Socket Accelerators (68030/040/060 + PowerPC 603e/604e + 128 MB RAM + UW-SCSI)"
                   : (is_a500_series
                          ? L"All 47 A500/A500+ CPU accelerators (68000/010/020/030/040 + FPU + Fast RAM + IDE/SCSI) + socket FPU boards"
                          : (is_a2000_fam
                                 ? L"All 51 A2000/A1500 CPU Slot & Socket Accelerators (68000/010/020/030/040/060 + FPU + Fast RAM + SCSI-2/IDE)"
                                 : L"Model-matched 68000 / 68010 / 68020 / 68030 / 68040 / 68060 + 68881 / 68882 FPU & Fast RAM accelerators")));
    draw_section(sec_title, sec_sub,
                 [&](int& ry) {
                   draw_row_label(ry, L"Processor Card:");
                   std::vector<PopupChoice> mp_choices;
                   mp_choices.push_back({kIds.misc_proc_none, L"None (No CPU / FPU Expansion Card)", c.misc_proc_card == 0});
                   std::wstring cur_mp = L"None (No CPU / FPU Expansion Card)";
                   auto add_card_range = [&](int first_id, int last_id) {
                     for (int id = first_id; id <= last_id; ++id) {
                       if (!MiscProcCard::is_compatible(id, c.a1000, is_a500_series, c.a600, is_a2000_fam,
                                                        c.cdtv, c.cd32, c.a1200, c.a3000 != 0, c.a4000 != 0))
                         continue;
                       const auto* inf = MiscProcCard::card_info(id);
                       if (!inf) continue;
                       std::string s = std::string(inf->manufacturer) + " " + inf->name + " (" +
                                       inf->cpu_desc + (inf->fpu_type ? (std::string(" + ") + inf->fpu_desc) : "") + ")";
                       std::wstring ws(s.begin(), s.end());
                       bool chk = (c.misc_proc_card == id);
                       if (chk) cur_mp = ws;
                       mp_choices.push_back({kIds.misc_proc_none + id, ws, chk});
                     }
                   };
                   if (c.a1200) {
                     add_card_range(MiscProcCard::kA1200ProcFirst, MiscProcCard::kA1200ProcFirst + MiscProcCard::kA1200ProcCount - 1);
                     add_card_range(MiscProcCard::kFpuProcFirst, MiscProcCard::kCardCount);
                   } else if (c.a4000 != 0 || c.a3000 != 0) {
                     add_card_range(MiscProcCard::kA4000ProcFirst, MiscProcCard::kA4000ProcFirst + MiscProcCard::kA4000ProcCount - 1);
                   } else if (is_a500_series) {
                     add_card_range(MiscProcCard::kA500ProcFirst, MiscProcCard::kA500ProcFirst + MiscProcCard::kA500ProcCount - 1);
                     add_card_range(1, MiscProcCard::kAmiscProcCount);
                     add_card_range(MiscProcCard::kFpuProcFirst, MiscProcCard::kCardCount);
                   } else if (is_a2000_fam) {
                     add_card_range(MiscProcCard::kA2000ProcFirst, MiscProcCard::kA2000ProcFirst + MiscProcCard::kA2000ProcCount - 1);
                     add_card_range(MiscProcCard::kA500ProcFirst, MiscProcCard::kA500ProcFirst + MiscProcCard::kA500ProcCount - 1);
                     add_card_range(1, MiscProcCard::kAmiscProcCount);
                     add_card_range(MiscProcCard::kFpuProcFirst, MiscProcCard::kCardCount);
                   } else {
                     add_card_range(1, MiscProcCard::kAmiscProcCount);
                     add_card_range(MiscProcCard::kA500ProcFirst, MiscProcCard::kCardCount);
                   }
                   add_dropdown(row_x0, ry, 520, cur_mp, std::move(mp_choices));

                   if (const auto* inf = MiscProcCard::card_info(c.misc_proc_card)) {
                     ry += 34;
                     draw_row_label(ry, L"CPU Clock & FPU:");
                     int rx = row_x0;
                     const int mhz_opts[10] = {7, 14, 17, 20, 25, 30, 40, 50, 66, 100};
                     int eff_mhz = (c.misc_proc_mhz > 0 && c.misc_proc_mhz <= inf->max_mhz)
                                       ? c.misc_proc_mhz
                                       : inf->default_mhz;
                     for (int i = 0; i < 10; ++i) {
                       if (mhz_opts[i] > inf->max_mhz && mhz_opts[i] != inf->default_mhz) continue;
                       wchar_t ml[20];
                       wsprintfW(ml, L"%d MHz", mhz_opts[i]);
                       add_pill(rx, ry, 58, ml, kIds.misc_proc_mhz0 + i, eff_mhz == mhz_opts[i]);
                     }
                     if (inf->fpu_type == 1 || inf->fpu_type == 2) {
                       add_pill(rx, ry, 98,
                                inf->fpu_type == 1 ? L"68881 FPU" : L"68882 FPU",
                                kIds.misc_proc_fpu, c.misc_proc_fpu);
                     }
                     if (inf->cpu_type == 4 || inf->cpu_type >= 6) {
                       add_pill(rx, ry, 86, L"MapROM", kIds.mmu_maprom, c.mmu_maprom);
                     }

                     if (inf->max_ram_mb > 0) {
                       ry += 34;
                       draw_row_label(ry, L"Onboard Fast RAM:");
                       rx = row_x0;
                       const int ram_opts[11] = {0, 1, 2, 4, 8, 11, 16, 32, 64, 128, 256};
                       int eff_ram = (c.misc_proc_ram_mb >= 0 && c.misc_proc_ram_mb <= inf->max_ram_mb)
                                         ? c.misc_proc_ram_mb
                                         : inf->default_ram_mb;
                       for (int i = 0; i < 11; ++i) {
                         if (ram_opts[i] > inf->max_ram_mb) continue;
                         if (ram_opts[i] == 11 && inf->default_ram_mb != 11) continue;
                         wchar_t rl[20];
                         wsprintfW(rl, L"%dM", ram_opts[i]);
                         add_pill(rx, ry, 48, rl, kIds.misc_proc_ram0 + i, eff_ram == ram_opts[i]);
                       }
                     }

                     ry += 34;
                     draw_row_label(ry, L"Drivers & Manuals:");
                     rx = row_x0;
                     add_pill(rx, ry, 130, L"Insert Disk (DF0:)", kIds.misc_proc_drv0, false, 2);
                     if (!c.cdtv && !c.cd32) {
                       add_pill(rx, ry, 130, L"Insert Disk (DF1:)", kIds.misc_proc_drv1, false, 2);
                     }
                     if (inf->install_pkg && inf->install_pkg[0] != '\0') {
                       add_pill(rx, ry, 155, L"Mount Official Package", kIds.misc_proc_pkg, false, 3);
                     }
                     add_pill(rx, ry, 105, L"View Manual", kIds.misc_proc_man, false, 2);
                     if (inf->manual_pdf && inf->manual_pdf[0] != '\0') {
                       add_pill(rx, ry, 125, L"Official PDF", kIds.misc_proc_pdf, false, 2);
                     }
                   }
                 });
  }

  // ==========================================================================
  // 9C. USB HOST CONTROLLERS & SERIAL / PARALLEL MULTI-I/O EXPANSIONS
  // ==========================================================================
  const bool has_z2_or_z3 = is_a2000_fam || c.a3000 != 0 || c.a4000 != 0 || bus_z2 || bus_z3;
  if (is_a500_series || c.a600 || c.a1200 || has_z2_or_z3) {
    draw_section(L"USB Host Controllers & Serial / Parallel Multi-I/O Expansions (Poseidon USB & High-Speed UART/EPP)",
                 L"Host-to-Amiga USB 1.1/2.0 controllers (Thylacine, Algor, Deneb, Highway, Subway, RapidRoad, ZZ9000) & 12 Serial/Parallel I/O cards",
                 [&](int& ry) {
                   draw_row_label(ry, L"USB / I/O Expansion:");
                   std::vector<PopupChoice> uio_choices;
                   uio_choices.push_back({kIds.usbio_none, L"None (No USB or Multi-I/O Expansion Card)", c.usb_io_card == 0});
                   std::wstring cur_uio = L"None (No USB or Multi-I/O Expansion Card)";
                   for (int id = 1; id <= UsbIoCard::kCardCount; ++id) {
                     if (!UsbIoCard::is_compatible(id, c.a600, c.a1200, is_a2000_fam || bus_z2,
                                                   c.a3000 != 0 || bus_z3,
                                                   c.a4000 != 0 || bus_z3,
                                                   is_a500_series))
                       continue;
                     const auto* inf = UsbIoCard::card_info(id);
                     if (!inf) continue;
                     std::string prefix = inf->is_usb ? "[USB] " : "[I/O] ";
                     std::string s = prefix + inf->manufacturer + " " + inf->name + " (" + inf->bus_desc + ")";
                     std::wstring ws(s.begin(), s.end());
                     bool chk = (c.usb_io_card == id);
                     if (chk) cur_uio = ws;
                     uio_choices.push_back({kIds.usbio_none + id, ws, chk});
                   }
                   add_dropdown(row_x0, ry, 520, cur_uio, std::move(uio_choices));

                   if (const auto* inf = UsbIoCard::card_info(c.usb_io_card)) {
                     ry += 34;
                     draw_row_label(ry, inf->is_usb ? L"Host USB Bridge:" : L"Ports & Device:");
                     int rx = row_x0;
                     if (inf->is_usb) {
                       std::wstring usb_lbl = c.usb_storage_path.empty()
                                                  ? L"Attach USB Flash Drive (.img/.hdf/.adf)..."
                                                  : (L"USB Drive: " + short_filename(c.usb_storage_path, L"Attached"));
                       add_pill(rx, ry, 275, usb_lbl.c_str(), kIds.usbio_usb_attach, !c.usb_storage_path.empty(), 2);
                       if (!c.usb_storage_path.empty()) {
                         add_pill(rx, ry, 95, L"Eject USB", kIds.usbio_usb_detach, false, 3);
                       }
                       add_pill(rx, ry, 145, L"HID Mouse/Kbd On", kIds.usbio_none + c.usb_io_card, true);
                     } else {
                       std::string pinfo = std::string(inf->ports_desc) + " [" + inf->device_name + "]";
                       std::wstring wpinfo(pinfo.begin(), pinfo.end());
                       add_pill(rx, ry, 510, wpinfo.c_str(), kIds.usbio_none + c.usb_io_card, true);
                     }

                     ry += 34;
                     draw_row_label(ry, L"Drivers & Manuals:");
                     rx = row_x0;
                     add_pill(rx, ry, 130, L"Insert Disk (DF0:)", kIds.usbio_drv0, false, 2);
                     add_pill(rx, ry, 130, L"Insert Disk (DF1:)", kIds.usbio_drv1, false, 2);
                     if (inf->install_pkg && inf->install_pkg[0] != '\0') {
                       add_pill(rx, ry, 155, L"Mount Official Package", kIds.usbio_pkg, false, 3);
                     }
                     add_pill(rx, ry, 105, L"View Manual", kIds.usbio_man, false, 2);
                     if (inf->manual_pdf && inf->manual_pdf[0] != '\0') {
                       add_pill(rx, ry, 125, L"Official PDF", kIds.usbio_pdf, false, 2);
                     }
                   }
                 });
  }

  // ==========================================================================
  // 9D. SECOND PROCESSOR / PC / MACINTOSH / ATARI / C64 / TRANSPUTER BRIDGEBOARDS
  //     (All 24 Boards from https://amiga.resource.cx/dir/bridge + 20 MB FreeDOS HD
  //      + 2nd HD Host Transfer Folder + Shared CD-ROM + AmigaOS Host Folder HD)
  // ==========================================================================
  {
    const bool is_a500_only = !c.a1000 && !c.a1500 && !c.a2000 && c.a2500 == 0 && !c.a500_plus &&
                              !c.a600 && !c.a1200 && !c.cdtv && !c.cd32 && c.a3000 == 0 && c.a4000 == 0;
    const bool br_z2 = is_a2000_fam || bus_z2;
    const bool br_a3k = c.a3000 != 0 || bus_z3;
    const bool br_a4k = c.a4000 != 0 || bus_z3;

    draw_section(L"Second Processor / PC / Macintosh / Atari / C64 Bridgeboards & Host Folder Drives",
                 L"All 24 Bridgeboards (amiga.resource.cx/dir/bridge) + 20 MB FreeDOS C: + Host Folder D: + CD-ROM E: + AmigaOS Host Folder HD",
                 [&](int& ry) {
                   draw_row_label(ry, L"Bridgeboard / CoProc:");
                   std::vector<PopupChoice> br_choices;
                   br_choices.push_back({kIds.bridge_none, L"None (No Second Processor or Bridgeboard Installed)", c.bridge_card == 0});
                   std::wstring cur_br = L"None (No Second Processor or Bridgeboard Installed)";
                   for (int id = 1; id <= BridgeBoardCard::kCardCount; ++id) {
                     if (!BridgeBoardCard::is_compatible(id, c.a1000, is_a500_only, c.a500_plus,
                                                         c.a600, c.a1200, br_z2, br_a3k, br_a4k, c.cdtv, c.cd32))
                       continue;
                     const auto* inf = BridgeBoardCard::card_info(id);
                     if (!inf) continue;
                     const char* fam = (inf->sys_family == 0) ? "[PC] "
                                     : (inf->sys_family == 1) ? "[Mac] "
                                     : (inf->sys_family == 2) ? "[Atari] "
                                     : (inf->sys_family == 3) ? "[C64] " : "[Transputer] ";
                     std::string s = std::string(fam) + inf->manufacturer + " " + inf->name + " \u2014 " + inf->cpu_desc;
                     std::wstring ws = widen_utf8(s);
                     bool chk = (c.bridge_card == id);
                     if (chk) cur_br = ws;
                     br_choices.push_back({kIds.bridge_none + id, ws, chk});
                   }
                   add_dropdown(row_x0, ry, 520, cur_br, std::move(br_choices));

                   if (const auto* inf = BridgeBoardCard::card_info(c.bridge_card)) {
                     ry += 34;
                     draw_row_label(ry, L"PC Hard Drives & CD:");
                     int rx = row_x0;
                     bool is_def_freedos = c.pc_hd_path.empty() ||
                                           c.pc_hd_path.find("pc_freedos_20mb.img") != std::string::npos;
                     std::wstring hd_c_lbl = is_def_freedos
                                                 ? L"C: 20 MB FreeDOS HD (Default)"
                                                 : (L"C: " + short_filename(c.pc_hd_path, L"Custom PC HD"));
                     add_pill(rx, ry, 210, hd_c_lbl.c_str(), kIds.bridge_pc_hd_freedos, is_def_freedos);
                     add_pill(rx, ry, 145, L"Browse PC HD (C:)...", kIds.bridge_pc_hd_c, !is_def_freedos, 3);

                     std::wstring hd_d_lbl = L"2nd HD (D: Host): " +
                                             short_filename(c.pc_host_folder.empty() ? "pc_shared" : c.pc_host_folder, L"pc_shared");
                     add_pill(rx, ry, 215, hd_d_lbl.c_str(), kIds.bridge_pc_host_d, true, 2);
                     add_pill(rx, ry, 175,
                              c.pc_share_cdrom ? L"CD-ROM Bridge (E:): ON" : L"CD-ROM Bridge (E:): OFF",
                              kIds.bridge_pc_cdrom_e, c.pc_share_cdrom);
                     add_pill(rx, ry, 205, L"Open PC / Bridge Console...", kIds.bridge_open_console, false, 2);

                     ry += 34;
                     draw_row_label(ry, L"Drivers & Manuals:");
                     rx = row_x0;
                     add_pill(rx, ry, 130, L"Insert Disk (DF0:)", kIds.bridge_drv0, false, 2);
                     if (!c.cdtv && !c.cd32) {
                       add_pill(rx, ry, 130, L"Insert Disk (DF1:)", kIds.bridge_drv1, false, 2);
                     }
                     if (inf->install_pkg && inf->install_pkg[0] != '\0') {
                       add_pill(rx, ry, 155, L"Mount Official Package", kIds.bridge_pkg, false, 3);
                     }
                     add_pill(rx, ry, 105, L"View Manual", kIds.bridge_man, false, 2);
                     if (inf->manual_pdf && inf->manual_pdf[0] != '\0') {
                       add_pill(rx, ry, 125, L"Official PDF", kIds.bridge_pdf, false, 2);
                     }
                   }

                   // AmigaOS Host Folder Hard Drive (mounts any Windows folder as an AmigaOS RDB+FFS Hard Drive)
                   if (!c.cd32) {
                     ry += 34;
                     draw_row_label(ry, L"AmigaOS Host HD:");
                     int rx = row_x0;
                     std::wstring am_lbl = c.amiga_host_folder.empty()
                                               ? L"Attach Host Folder as AmigaOS Hard Drive (DH1:/HostShared)..."
                                               : (L"Amiga Host HD: " + short_filename(c.amiga_host_folder, L"Attached"));
                     add_pill(rx, ry, 360, am_lbl.c_str(), kIds.amiga_host_folder_attach, !c.amiga_host_folder.empty(), 2);
                     if (!c.amiga_host_folder.empty()) {
                       add_pill(rx, ry, 135, L"Detach Host HD", kIds.amiga_host_folder_detach, false, 3);
                     }
                   }
                 });
  }

  // ==========================================================================
  // 9E. MNT ZZ9000 & ZZ9000AX MULTIFUNCTION EXPANSION SUITE
  //     (RTG Graphics + Scandoubler + Ethernet + USB 2.0 + ARM Cortex-A9 + ZZ9000AX Audio)
  // ==========================================================================
  if (is_a500_series || is_a2000_fam || c.a3000 != 0 || c.a4000 != 0 || (c.a1200 && c.micronik_z3i)) {
    draw_section(L"MNT ZZ9000 & ZZ9000AX Multifunction Expansion Suite (MNT Research / Blitter Studio)",
                 L"Zynq-7020 FPGA + Dual ARM Cortex-A9 666 MHz: P96 RTG (1080p) + 100BASE-TX Ethernet + USB 2.0 + ZZ9000AX AHI/MHI Audio",
                 [&](int& ry) {
                   draw_row_label(ry, L"MNT ZZ9000 & AX:");
                   int rx = row_x0;
                   const bool zz_on = (c.rtg_card == 29);
                   const bool ax_on = (c.audio_card == 135);
                   add_pill(rx, ry, 255,
                            zz_on ? L"MNT ZZ9000 Multifunction: ON" : L"Enable MNT ZZ9000 Multifunction",
                            kIds.zz9000_enable_suite, zz_on);
                   add_pill(rx, ry, 235,
                            ax_on ? L"ZZ9000AX Audio Expansion: ON" : L"ZZ9000AX Audio Expansion: OFF",
                            kIds.zz9000ax_toggle, ax_on);

                   ry += 34;
                   draw_row_label(ry, L"Drivers & Manuals:");
                   rx = row_x0;
                   add_pill(rx, ry, 150, L"Insert Disk (DF0:)", kIds.zz9000_insert_adf0, false, 2);
                   add_pill(rx, ry, 195, L"Mount zz9000-drivers-v2.9.1.lha", kIds.zz9000_mount_lha, false, 3);
                   add_pill(rx, ry, 135, L"ZZ9000 Manual PDF", kIds.zz9000_pdf_main, false, 2);
                   add_pill(rx, ry, 145, L"ZZ9000AX Audio PDF", kIds.zz9000_pdf_ax, false, 2);
                   if (is_a500_series) {
                     add_pill(rx, ry, 145, L"ZZ9500CX A500 PDF", kIds.zz9000_pdf_a500, false, 2);
                   }
                 });
  }

  // ==========================================================================
  // 9F. PISTORM & EMU68 ACCELERATOR SUITE (2GB RASPBERRY PI 3A+ + WIFI)
  //     (Supports All Amiga Models: Classic/Rev B, PiStorm600, PiStorm2K, PiStorm32-Lite, CD32, 3000/4000)
  // ==========================================================================
  {
    const bool is_a2k_any = c.a1500 || c.a2000 || c.a2500 != 0;
    const int model_ps_id = MiscProcCard::default_pistorm_for_model(
        c.a1000, is_a500_series, c.a600, c.a1200, is_a2k_any, c.a3000 != 0, c.a4000 != 0, c.cdtv, c.cd32);
    const auto* ps_inf = MiscProcCard::card_info(
        (c.misc_proc_card >= MiscProcCard::kPiStormFirst &&
         c.misc_proc_card < MiscProcCard::kPiStormFirst + MiscProcCard::kPiStormCount)
            ? c.misc_proc_card
            : model_ps_id);
    const bool ps_active = (c.misc_proc_card >= MiscProcCard::kPiStormFirst &&
                            c.misc_proc_card < MiscProcCard::kPiStormFirst + MiscProcCard::kPiStormCount);

    draw_section(L"PiStorm & Emu68 Accelerator Suite (2 GB Raspberry Pi 3A+ with WiFi Attached)",
                 L"Broadcom BCM2837B0 1.4 GHz Cortex-A53 + 2 GB RAM + BCM43455 WiFi + VideoCore IV HDMI RTG + SDHC/PiSCSI + Pi-AHI",
                 [&](int& ry) {
                   draw_row_label(ry, L"PiStorm Suite:");
                   int rx = row_x0;
                   add_pill(rx, ry, 275,
                            ps_active ? L"PiStorm + RPi 3A+ (2GB + WiFi): ON" : L"Enable PiStorm + RPi 3A+ (2GB + WiFi)",
                            kIds.pistorm_enable_suite, ps_active);
                   if (ps_inf) {
                     std::wstring v_lbl = widen_utf8(ps_inf->name);
                     add_pill(rx, ry, 290, v_lbl.c_str(), kIds.misc_proc_none + ps_inf->id,
                              c.misc_proc_card == ps_inf->id);
                   }

                   ry += 34;
                   draw_row_label(ry, L"RPi 3A+ Peripherals:");
                   rx = row_x0;
                   add_pill(rx, ry, 185, L"VideoCore IV 1080p RTG",
                            kIds.rtg_card_none + 30, c.rtg_card == 30);
                   add_pill(rx, ry, 195, L"BCM43455 WiFi (wifipi.device)",
                            kIds.net_card_none + 31, c.net_card == 31);
                   add_pill(rx, ry, 180, L"Pi-AHI 48kHz HDMI Audio",
                            kIds.audio_card_none + 136, c.audio_card == 136);

                   ry += 34;
                   draw_row_label(ry, L"SD Card & Drivers:");
                   rx = row_x0;
                   add_pill(rx, ry, 185, L"Insert Emu68 v1.1 Disk (DF0:)", kIds.pistorm_insert_adf0, false, 2);
                   add_pill(rx, ry, 165, L"Open RPi SD Card Folder", kIds.pistorm_open_sd, false, 3);
                   add_pill(rx, ry, 155, L"Open Emu68-tools.zip", kIds.pistorm_mount_tools, false, 3);
                   add_pill(rx, ry, 120, L"Manual (PDF)", kIds.pistorm_pdf_man, false, 2);
                 });
  }

  // ==========================================================================
  // 9G. MISCELLANEOUS EXPANSIONS (ALL 105 ITEMS FROM amiga.resource.cx/dir/misc)
  //     (RTC Clocks, Freezer Cartridges, CD32 Docks, Chipset/Tower Upgrades,
  //      EPROM Burners, Teletext, Radio Fax/SSTV, Lighting/Laser, ADC/Relay/Proto,
  //      Hardware Diagnostics, Security & Disk/Video Backup)
  // ==========================================================================
  {
    const bool is_a500_only = is_a500_series && !c.a500_plus;
    std::vector<PopupChoice> mx_choices;
    mx_choices.push_back({kIds.misc_exp_none, L"None (No Miscellaneous Expansion Attached)", c.misc_expansion_card == 0});
    int mx_compat = 0;
    for (int cid = 1; cid <= MiscExpansionCard::kCardCount; ++cid) {
      if (MiscExpansionCard::is_compatible(cid, c.a1000, is_a500_only, c.a500_plus,
                                           c.a600, c.a1200, is_z2_box,
                                           c.a3000 != 0 || bus_z3,
                                           c.a4000 != 0 || bus_z3,
                                           c.cdtv, c.cd32)) {
        if (const auto* inf = MiscExpansionCard::card_info(cid)) {
          std::wstring lbl = widen_utf8(std::string(inf->manufacturer) + " " + inf->name +
                                        " \u2014 " + inf->category_desc + " [" + inf->amiga_models + "]");
          mx_choices.push_back({kIds.misc_exp_none + cid, lbl, c.misc_expansion_card == cid});
          ++mx_compat;
        }
      }
    }
    const auto* cur_mx = MiscExpansionCard::card_info(c.misc_expansion_card);
    std::wstring cur_mx_lbl = cur_mx
        ? widen_utf8(std::string(cur_mx->manufacturer) + " " + cur_mx->name + " (" + cur_mx->category_desc + ")")
        : L"None (No Miscellaneous Expansion Attached)";
    wchar_t mx_sub[220];
    wsprintfW(mx_sub,
              L"%d compatible expansions for this model out of 108 total (Graphics Tablets, Smart Port Analogue Joystick, RTC, Freezers, CD32 Docks, EPROMmers, Teletext, Laser/DMX, Diagnostics)",
              mx_compat);

    draw_section(L"Miscellaneous Expansions, Graphics Tablets & Smart Port (amiga.resource.cx/dir/misc)", mx_sub,
                 [&](int& ry) {
                   draw_row_label(ry, L"Misc Expansion:");
                   add_dropdown(row_x0, ry, 520, cur_mx_lbl, std::move(mx_choices));

                   if (cur_mx) {
                     ry += 34;
                     draw_row_label(ry, L"Interface & Role:");
                     int rx = row_x0;
                     std::string badge = std::string(cur_mx->bus_desc) + " \u2014 " + cur_mx->category_desc;
                     add_pill(rx, ry, 520, widen_utf8(badge).c_str(), 0, true);

                     Machine* cur_mac = g_exp.get_mac ? g_exp.get_mac() : nullptr;
                     if (cur_mx->category == MiscExpansionCard::kCatGraphicsTablet) {
                       ry += 34;
                       draw_row_label(ry, L"Host Graphics Tablet:");
                       rx = row_x0;
                       const bool tab_conn = (cur_mac != nullptr) && cur_mac->misc_exp().host_tablet_connected();
                       if (tab_conn) {
                         std::string tmsg = "HOST GRAPHICS TABLET CONNECTED \u2014 X=" +
                             std::to_string(cur_mac->misc_exp().tablet_x()) + " Y=" +
                             std::to_string(cur_mac->misc_exp().tablet_y()) + " Pressure=" +
                             std::to_string(cur_mac->misc_exp().tablet_pressure()) + " Buttons=" +
                             std::to_string(cur_mac->misc_exp().tablet_buttons());
                         add_pill(rx, ry, 520, widen_utf8(tmsg).c_str(), 0, true);
                       } else {
                         add_pill(rx, ry, 520,
                                  L"ERROR: NO HOST GRAPHICS TABLET CONNECTED (Reporting Error 0xE1 to Amiga Software)",
                                  0, false, 3);
                       }
                     } else if (c.misc_expansion_card == 108) {
                       const uint8_t cur_gain = cur_mac ? cur_mac->misc_exp().smartport_gain() : 1u;
                       const bool cur_dtrig = cur_mac ? cur_mac->misc_exp().smartport_dual_trigger() : true;
                       const uint8_t cur_mmode = cur_mac ? cur_mac->misc_exp().smartport_mouse_mode() : 0u;
                       ry += 34;
                       draw_row_label(ry, L"Smart Port Switches:");
                       rx = row_x0;
                       add_pill(rx, ry, 105, L"Gain: Low", kIds.misc_exp_smart_gain0, cur_gain == 0);
                       add_pill(rx, ry, 105, L"Gain: Med", kIds.misc_exp_smart_gain1, cur_gain == 1);
                       add_pill(rx, ry, 105, L"Gain: High", kIds.misc_exp_smart_gain2, cur_gain == 2);
                       add_pill(rx, ry, 185,
                                cur_dtrig ? L"Dual-Port Trigger: ON" : L"Dual-Port Trigger: OFF",
                                kIds.misc_exp_smart_dual_trig, cur_dtrig);
                       ry += 34;
                       draw_row_label(ry, L"Mouse Mode & Trim:");
                       rx = row_x0;
                       add_pill(rx, ry, 115, L"Mouse: Normal", kIds.misc_exp_smart_mouse0, cur_mmode == 0);
                       add_pill(rx, ry, 105, L"Mouse: Off", kIds.misc_exp_smart_mouse1, cur_mmode == 1);
                       add_pill(rx, ry, 120, L"Mouse: Special", kIds.misc_exp_smart_mouse2, cur_mmode == 2);
                       add_pill(rx, ry, 155, L"Center 4 Trim Pots", kIds.misc_exp_smart_center_trim, false, 3);
                       if (cur_mac) {
                         ry += 34;
                         draw_row_label(ry, L"Host Analogue Joypad:");
                         rx = row_x0;
                         std::string jmsg = std::string(cur_mac->misc_exp().host_joypad_connected()
                             ? "WINDOWS JOYPAD CONNECTED \u2014 "
                             : "Host Joypad Idle (Centred) \u2014 ") +
                             "POT1DAT=(" + std::to_string(cur_mac->misc_exp().smartport_pot_x(1)) + "," +
                             std::to_string(cur_mac->misc_exp().smartport_pot_y(1)) + ") POT0DAT=(" +
                             std::to_string(cur_mac->misc_exp().smartport_pot_x(0)) + "," +
                             std::to_string(cur_mac->misc_exp().smartport_pot_y(0)) + ")";
                         add_pill(rx, ry, 520, widen_utf8(jmsg).c_str(), 0, cur_mac->misc_exp().host_joypad_connected());
                       }
                     }

                     if (cur_mx->is_freezer) {
                       ry += 34;
                       draw_row_label(ry, L"Freezer Control:");
                       rx = row_x0;
                       add_pill(rx, ry, 260, L"Press Freeze Button (Trigger Level-7 NMI)",
                                kIds.misc_exp_freeze, false, 3);
                     }

                     ry += 34;
                     draw_row_label(ry, L"Drivers & Manuals:");
                     rx = row_x0;
                     add_pill(rx, ry, 145, L"Insert Disk (DF0:)", kIds.misc_exp_drv0, false, 2);
                     if (!c.cdtv && !c.cd32) {
                       add_pill(rx, ry, 145, L"Insert Disk (DF1:)", kIds.misc_exp_drv1, false, 2);
                     }
                     if (cur_mx->install_pkg && cur_mx->install_pkg[0] != '\0') {
                       add_pill(rx, ry, 165, L"Mount Official Disk/Pkg", kIds.misc_exp_pkg, false, 3);
                     }
                     add_pill(rx, ry, 115, L"View Manual", kIds.misc_exp_man, false, 2);
                     if (cur_mx->manual_pdf && cur_mx->manual_pdf[0] != '\0') {
                       add_pill(rx, ry, 130, L"Official PDF/Doc", kIds.misc_exp_pdf, false, 2);
                     }
                   }
                 });
  }

  // ==========================================================================
  // 9H. AMIGA-BASED ARCADE, LASERDISC, VIDEO LOTTERY & SIMULATION SYSTEMS
  //     (ALL 11 ITEMS FROM https://amiga.resource.cx/dir/system)
  // ==========================================================================
  {
    const bool is_a500_only = is_a500_series && !c.a500_plus;
    std::vector<PopupChoice> sb_choices;
    sb_choices.push_back({kIds.sys_board_none, L"None (Standard Amiga Desktop / Home Computer Mode)", c.system_board_card == 0});
    int sb_compat = 0;
    for (int cid = 1; cid <= AmigaSystemBoard::kCardCount; ++cid) {
      if (AmigaSystemBoard::is_compatible(cid, c.a1000, is_a500_only, c.a500_plus,
                                          c.a600, c.a1200, is_z2_box,
                                          c.a3000 != 0 || bus_z3,
                                          c.a4000 != 0 || bus_z3,
                                          c.cdtv, c.cd32)) {
        if (const auto* inf = AmigaSystemBoard::card_info(cid)) {
          std::wstring lbl = widen_utf8(std::string(inf->manufacturer) + " " + inf->name +
                                        " \u2014 " + inf->system_type + " [" + inf->amiga_models + "]");
          sb_choices.push_back({kIds.sys_board_none + cid, lbl, c.system_board_card == cid});
          ++sb_compat;
        }
      }
    }
    const auto* cur_sb = AmigaSystemBoard::card_info(c.system_board_card);
    std::wstring cur_sb_lbl = cur_sb
        ? widen_utf8(std::string(cur_sb->manufacturer) + " " + cur_sb->name + " (" + cur_sb->system_type + ")")
        : L"None (Standard Amiga Desktop / Home Computer Mode)";
    wchar_t sb_sub[220];
    wsprintfW(sb_sub,
              L"%d compatible Amiga-based arcade / LaserDisc / simulator systems for this model (ALG, Arcadia, Cubo CD32, Electro Choice MGX, Magic Laser, Up Scope, S-Bahn)",
              sb_compat);

    draw_section(L"Amiga-Based Arcade, LaserDisc & Simulation Systems (amiga.resource.cx/dir/system)", sb_sub,
                 [&](int& ry) {
                   draw_row_label(ry, L"Amiga System:");
                   add_dropdown(row_x0, ry, 520, cur_sb_lbl, std::move(sb_choices));

                   if (cur_sb) {
                     ry += 34;
                     draw_row_label(ry, L"Hardware & Bus:");
                     int rx = row_x0;
                     add_pill(rx, ry, 520, widen_utf8(cur_sb->bus_desc).c_str(), 0, true);

                     ry += 34;
                     draw_row_label(ry, L"Arcade & Coin I/O:");
                     rx = row_x0;
                     add_pill(rx, ry, 120, L"Insert Coin 1", kIds.sys_board_coin1, false, 3);
                     add_pill(rx, ry, 120, L"Insert Coin 2", kIds.sys_board_coin2, false, 3);
                     add_pill(rx, ry, 100, L"1P Start", kIds.sys_board_start1, false, 2);
                     add_pill(rx, ry, 100, L"2P Start", kIds.sys_board_start2, false, 2);
                     add_pill(rx, ry, 130, L"Service / Test", kIds.sys_board_service, false, 2);
                     if (cur_sb->arch_type == AmigaSystemBoard::kArchArcadiaMulti) {
                       add_pill(rx, ry, 155, L"Next Game Slot (0..9)", kIds.sys_board_next_slot, false, 3);
                     }

                     ry += 34;
                     draw_row_label(ry, L"System / Game ROM:");
                     rx = row_x0;
                     std::wstring rlbl = c.system_board_rom.empty()
                                             ? widen_utf8(std::string("Built-in BIOS/ROM: ") + cur_sb->default_rom)
                                             : (L"Custom ROM: " + short_filename(c.system_board_rom, L"Loaded"));
                     add_pill(rx, ry, 285, rlbl.c_str(), kIds.sys_board_browse_rom, !c.system_board_rom.empty(), 2);
                     if (!c.system_board_rom.empty()) {
                       add_pill(rx, ry, 145, L"Use Default ROM", kIds.sys_board_def_rom, false, 3);
                     }

                     ry += 34;
                     draw_row_label(ry, L"Disks & Manuals:");
                     rx = row_x0;
                     add_pill(rx, ry, 145, L"Insert Disk (DF0:)", kIds.sys_board_drv0, false, 2);
                     if (!c.cdtv && !c.cd32) {
                       add_pill(rx, ry, 145, L"Insert Disk (DF1:)", kIds.sys_board_drv1, false, 2);
                     }
                     add_pill(rx, ry, 115, L"View Manual", kIds.sys_board_man, false, 2);
                     if (cur_sb->manual_pdf && cur_sb->manual_pdf[0] != '\0') {
                       add_pill(rx, ry, 135, L"Official PDF Manual", kIds.sys_board_pdf, false, 2);
                     }
                     if (cur_sb->manual_zip && cur_sb->manual_zip[0] != '\0') {
                       add_pill(rx, ry, 145, L"Open Manual Archive", kIds.sys_board_zip, false, 3);
                     }
                   }
                 });
  }

  // ==========================================================================
  // 9I. ZORRO II / ZORRO III / PCI BUSBOARDS, PLUG-IN PCI SLOTS & SECONDARY EXPANSIONS
  //     (Mediator PCI, Prometheus PCI, G-REX PCI, MicroniK Z-3i/Z-2i, Winner ZIV, AtéoBus
  //      + 4x PCI Expansion Card Slots + Accelerator/RTG/Clockport Secondary Modules)
  // ==========================================================================
  if (is_a500_series || c.a1200 || is_a2000_fam || c.a3000 != 0 || c.a4000 != 0) {
    std::vector<PopupChoice> bb_choices;
    bb_choices.push_back({kIds.busboard_none, L"None (Default Motherboard Expansion Bus Only)", eff_busboard_id == 0});
    int bb_compat = 0;
    for (int bid = 1; bid <= PciBusBoard::kCardCount; ++bid) {
      if (PciBusBoard::is_compatible(bid, is_a500_series, c.a1200, is_a2000_fam, c.a3000 != 0, c.a4000 != 0)) {
        if (const auto* binf = PciBusBoard::card_info(bid)) {
          std::string sdesc;
          if (binf->provides_z2) sdesc += "Zorro II ";
          if (binf->provides_z3) sdesc += (sdesc.empty() ? "" : "+ ") + std::string("Zorro III ");
          if (binf->provides_pci) sdesc += (sdesc.empty() ? "" : "+ ") + std::string("4x PCI 2.1");
          std::wstring lbl = widen_utf8(std::string(binf->manufacturer) + " " + binf->name +
                                        " \u2014 " + sdesc);
          bb_choices.push_back({kIds.busboard_none + bid, lbl, eff_busboard_id == bid});
          ++bb_compat;
        }
      }
    }
    std::wstring cur_bb_lbl = (busboard_ok && cur_busboard)
        ? widen_utf8(std::string(cur_busboard->manufacturer) + " " + cur_busboard->name)
        : L"None (Default Motherboard Expansion Bus Only)";
    wchar_t bb_sub[220];
    wsprintfW(bb_sub,
              L"%d compatible Zorro II / Zorro III / PCI Busboards for this model + 4x Plug-In PCI Card Slots & Secondary Modules",
              bb_compat);

    draw_section(L"Zorro / PCI Busboards, Plug-In PCI Expansion Slots & Secondary Modules", bb_sub,
                 [&](int& ry) {
                   draw_row_label(ry, L"Busboard / Backplane:");
                   add_dropdown(row_x0, ry, 520, cur_bb_lbl, std::move(bb_choices));

                   if (busboard_ok && cur_busboard) {
                     ry += 34;
                     draw_row_label(ry, L"Unlocked Bus Slots:");
                     int rx = row_x0;
                     std::string bdesc = std::string(cur_busboard->manufacturer) + " " + cur_busboard->name + " \u2014 Unlocks ";
                     if (cur_busboard->provides_z2) bdesc += "Zorro II ";
                     if (cur_busboard->provides_z3) bdesc += "+ Zorro III ";
                     if (cur_busboard->provides_pci) bdesc += "+ 32-bit PCI 2.1 ";
                     bdesc += "Expansions";
                     add_pill(rx, ry, 520, widen_utf8(bdesc).c_str(), 0, true);

                     ry += 34;
                     draw_row_label(ry, L"Busboard Drivers/Docs:");
                     rx = row_x0;
                     add_pill(rx, ry, 145, L"Insert Disk (DF0:)", kIds.busboard_drv0, false, 2);
                     if (!c.cdtv && !c.cd32) {
                       add_pill(rx, ry, 145, L"Insert Disk (DF1:)", kIds.busboard_drv1, false, 2);
                     }
                     add_pill(rx, ry, 110, L"View Manual", kIds.busboard_man, false, 2);
                     if (cur_busboard->manual_pdf && cur_busboard->manual_pdf[0] != '\0') {
                       add_pill(rx, ry, 125, L"Official PDF", kIds.busboard_pdf, false, 2);
                     }
                   }

                   if (bus_pci) {
                     // PCI Slot 0: Graphics / 3D Accelerator
                     ry += 34;
                     draw_row_label(ry, L"PCI Slot 0 (GPU / 3D):");
                     std::vector<PopupChoice> gpu_choices;
                     gpu_choices.push_back({kIds.pci_gpu_none, L"Empty PCI Slot 0 (No PCI Graphics Card)", c.pci_gpu_card == 0});
                     std::wstring cur_gpu = L"Empty PCI Slot 0 (No PCI Graphics Card)";
                     for (int i = 1; i <= PciBusBoard::kPciGpuCount; ++i) {
                       if (const auto* g = PciBusBoard::gpu_info(i)) {
                         std::wstring gl = widen_utf8(std::string(g->name) + " \u2014 " + g->chipset + " [" + g->amiga_driver + "]");
                         if (c.pci_gpu_card == i) cur_gpu = gl;
                         gpu_choices.push_back({kIds.pci_gpu_none + i, gl, c.pci_gpu_card == i});
                       }
                     }
                     add_dropdown(row_x0, ry, 520, cur_gpu, std::move(gpu_choices));

                     // PCI Slot 1: 16-bit PCI Audio / AHI Card
                     ry += 34;
                     draw_row_label(ry, L"PCI Slot 1 (Audio/AHI):");
                     std::vector<PopupChoice> snd_choices;
                     snd_choices.push_back({kIds.pci_snd_none, L"Empty PCI Slot 1 (No PCI Sound Card)", c.pci_sound_card == 0});
                     std::wstring cur_snd = L"Empty PCI Slot 1 (No PCI Sound Card)";
                     for (int i = 1; i <= PciBusBoard::kPciSoundCount; ++i) {
                       if (const auto* s = PciBusBoard::sound_info(i)) {
                         std::wstring sl = widen_utf8(std::string(s->name) + " \u2014 " + s->chipset + " [" + s->amiga_driver + "]");
                         if (c.pci_sound_card == i) cur_snd = sl;
                         snd_choices.push_back({kIds.pci_snd_none + i, sl, c.pci_sound_card == i});
                       }
                     }
                     add_dropdown(row_x0, ry, 520, cur_snd, std::move(snd_choices));

                     // PCI Slot 2: 10/100 Mbps PCI Network / SANA-II Card
                     ry += 34;
                     draw_row_label(ry, L"PCI Slot 2 (Ethernet):");
                     std::vector<PopupChoice> pnet_choices;
                     pnet_choices.push_back({kIds.pci_net_none, L"Empty PCI Slot 2 (No PCI Network Card)", c.pci_net_card == 0});
                     std::wstring cur_pnet = L"Empty PCI Slot 2 (No PCI Network Card)";
                     for (int i = 1; i <= PciBusBoard::kPciNetCount; ++i) {
                       if (const auto* n = PciBusBoard::net_info(i)) {
                         std::wstring nl = widen_utf8(std::string(n->name) + " \u2014 " + n->chipset + " [" + n->amiga_driver + "]");
                         if (c.pci_net_card == i) cur_pnet = nl;
                         pnet_choices.push_back({kIds.pci_net_none + i, nl, c.pci_net_card == i});
                       }
                     }
                     add_dropdown(row_x0, ry, 520, cur_pnet, std::move(pnet_choices));

                     // PCI Slot 3: USB 2.0 / UltraATA IDE / TV Tuner Card
                     ry += 34;
                     draw_row_label(ry, L"PCI Slot 3 (USB/IDE/TV):");
                     std::vector<PopupChoice> pusb_choices;
                     pusb_choices.push_back({kIds.pci_usb_none, L"Empty PCI Slot 3 (No PCI USB / IDE / TV Card)", c.pci_usb_card == 0});
                     std::wstring cur_pusb = L"Empty PCI Slot 3 (No PCI USB / IDE / TV Card)";
                     for (int i = 1; i <= PciBusBoard::kPciUsbCount; ++i) {
                       if (const auto* u = PciBusBoard::usb_info(i)) {
                         std::wstring ul = widen_utf8(std::string(u->name) + " \u2014 " + u->chipset + " [" + u->amiga_driver + "]");
                         if (c.pci_usb_card == i) cur_pusb = ul;
                         pusb_choices.push_back({kIds.pci_usb_none + i, ul, c.pci_usb_card == i});
                       }
                     }
                     add_dropdown(row_x0, ry, 520, cur_pusb, std::move(pusb_choices));
                   }

                   // Related Secondary Expansions (Accelerator SCSI Kits, Local-Bus RTG, Picasso IV Modules, Clockport USB)
                   ry += 34;
                   draw_row_label(ry, L"Secondary Modules:");
                   int rx = row_x0;
                   if (c.a1200) {
                     add_pill(rx, ry, 195, L"Blizzard SCSI Kit IV (SCSI-2)",
                              kIds.sec_exp_base + 0, (c.secondary_exp_flags & 0x01u) != 0);
                   }
                   if (c.a3000 != 0 || c.a4000 != 0) {
                     add_pill(rx, ry, 185, L"CyberSCSI Mk-II Module",
                              kIds.sec_exp_base + 1, (c.secondary_exp_flags & 0x02u) != 0);
                   }
                   if (c.a1200 || c.a3000 != 0 || c.a4000 != 0) {
                     add_pill(rx, ry, 205,
                              c.a1200 ? L"BlizzardVision PPC 8M RTG" : L"CyberVision PPC 8M RTG",
                              kIds.sec_exp_base + 2, (c.secondary_exp_flags & 0x04u) != 0 || c.cybervision_ppc);
                   }
                   add_pill(rx, ry, 215, L"Picasso IV Concierto/Pablo/Paloma",
                            kIds.sec_exp_base + 3, (c.secondary_exp_flags & 0x08u) != 0);
                   add_pill(rx, ry, 175, L"ZZ9000AX 16-bit Audio",
                            kIds.sec_exp_base + 4, (c.secondary_exp_flags & 0x10u) != 0 || c.audio_card == 135);
                   add_pill(rx, ry, 210, L"Clockport/X-Surf RapidRoad USB",
                            kIds.sec_exp_base + 5, (c.secondary_exp_flags & 0x20u) != 0);
                 });
  }

  // ==========================================================================
  // 10. AUTOCONFIG BOARD IDENTIFICATION, BUS & MODEL COMPATIBILITY VERIFIER
  // ==========================================================================
  draw_section(L"AutoConfig Board Identification & Compatibility Diagnostics",
               L"Live Zorro II ($E80000) / Zorro III ($FF000000) AutoConfig Manufacturer/Product IDs & compatibility",
               [&](int& ry) {
                 struct DiagEntry {
                   std::wstring slot;
                   std::wstring board;
                   uint16_t manuf = 0;
                   uint8_t prod = 0;
                   std::wstring bus;
                   bool compat = true;
                 };
                 std::vector<DiagEntry> rows;
                 const bool m_a1000 = c.a1000;
                 const bool m_a500 = is_a500_series;
                 const bool m_a600 = c.a600;
                 const bool m_a1200 = c.a1200 || c.walker;
                 const bool m_a2000 = c.a1500 || c.a2000 || c.a2500 != 0 || bus_z2;
                 const bool m_a3000 = c.a3000 != 0 || bus_z3;
                 const bool m_a4000 = c.a4000 != 0 || bus_z3;
                 const bool m_cdtv = c.cdtv;
                 const bool m_cd32 = c.cd32;

                 if (c.scsi_card > 0) {
                   if (const auto* inf = StorageCard::card_info(c.scsi_card)) {
                     uint16_t mf = inf->manuf_id;
                     uint8_t pr = inf->prod_id;
                     resolve_card_autoconfig_id(inf->manufacturer, inf->name, 5000 + c.scsi_card, mf, pr);
                     bool ok = StorageCard::is_compatible(c.scsi_card, m_a1000, m_a500, m_a600, m_a1200,
                                                          m_a2000, m_a3000, m_a4000, m_cdtv, m_cd32);
                     bool is_z3 = inf->bus_desc && std::strstr(inf->bus_desc, "Zorro III") != nullptr;
                     rows.push_back({L"Storage/SCSI/IDE",
                                     widen_utf8(std::string(inf->manufacturer) + " " + inf->name),
                                     mf, pr, is_z3 ? L"Zorro III 32-Bit" : L"Zorro II 16-Bit", ok});
                   }
                 }
                 if (c.ram_card > 0) {
                   if (const auto* inf = RamCard::card_info(c.ram_card)) {
                     uint16_t mf = inf->manuf_id;
                     uint8_t pr = inf->prod_id;
                     resolve_card_autoconfig_id(inf->manufacturer, inf->name, 6000 + c.ram_card, mf, pr);
                     bool ok = RamCard::is_compatible(c.ram_card, m_a1000, m_a500, c.a500_plus, m_a600, m_a1200,
                                                      m_a2000, m_a3000, m_a4000, m_cdtv, m_cd32);
                     bool is_z3 = (inf->mem_type == RamCard::kMemFastZ3) || (inf->bus_speed == RamCard::kSpeedZorro3);
                     rows.push_back({L"RAM Expansion",
                                     widen_utf8(std::string(inf->manufacturer) + " " + inf->name),
                                     mf, pr, is_z3 ? L"Zorro III 32-Bit" : L"Zorro II 16-Bit", ok});
                   }
                 }
                 if (c.rtg_card > 0) {
                   if (const auto* inf = RtgCard::card_info(c.rtg_card)) {
                     bool is_z3 = is_z3_box && (inf->bus_class == 2 || inf->bus_class == 3 || inf->bus_class == 7);
                     uint16_t mf = inf->manuf_id;
                     uint8_t pr = is_z3 ? inf->prod_id_z3 : inf->prod_id_z2;
                     resolve_card_autoconfig_id(inf->manufacturer, inf->name, 3000 + c.rtg_card, mf, pr);
                     bool ok = RtgCard::is_compatible(c.rtg_card, m_a600, m_a1200, is_z2_box,
                                                      is_z3_box || (bus_pci && Machine::is_voodoo_rtg_card(c.rtg_card)),
                                                      m_a500);
                     rows.push_back({L"RTG Graphics",
                                     widen_utf8(std::string(inf->manufacturer) + " " + inf->name),
                                     mf, pr, is_z3 ? L"Zorro III 32-Bit" : L"Zorro II 16-Bit", ok});
                   }
                 }
                 if (c.net_card > 0) {
                   if (const auto* inf = NetworkCard::card_info(c.net_card)) {
                     uint16_t mf = inf->manuf_id;
                     uint8_t pr = inf->prod_id;
                     resolve_card_autoconfig_id(inf->manufacturer, inf->name, 4000 + c.net_card, mf, pr);
                     bool ok = NetworkCard::is_compatible(c.net_card, m_a500, m_a600, m_a1200, is_z2_box, is_z3_box);
                     bool is_z3 = is_z3_box && (inf->bus_class == 2);
                     rows.push_back({L"Network Card",
                                     widen_utf8(std::string(inf->manufacturer) + " " + inf->name),
                                     mf, pr, is_z3 ? L"Zorro III 32-Bit" : L"Zorro II 16-Bit", ok});
                   }
                 }
                 if (c.audio_card > 0) {
                   if (const auto* inf = AudioCard::card_info(c.audio_card)) {
                     uint16_t mf = inf->manuf_id;
                     uint8_t pr = inf->prod_id;
                     resolve_card_autoconfig_id(inf->manufacturer, inf->name, 7000 + c.audio_card, mf, pr);
                     bool ok = AudioCard::is_compatible(c.audio_card, m_a1000, m_a500, c.a500_plus, m_a600, m_a1200,
                                                        m_a2000, m_a3000, m_a4000, m_cdtv, m_cd32);
                     bool is_z3 = (inf->bus_type == AudioCard::kBusZorro3);
                     rows.push_back({L"Sound / Audio DSP",
                                     widen_utf8(std::string(inf->manufacturer) + " " + inf->name),
                                     mf, pr, is_z3 ? L"Zorro III 32-Bit" : L"Zorro II 16-Bit", ok});
                   }
                 }
                 if (c.misc_proc_card > 0) {
                   if (const auto* inf = MiscProcCard::card_info(c.misc_proc_card)) {
                     uint16_t mf = inf->manuf_id;
                     uint8_t pr = inf->prod_id;
                     resolve_card_autoconfig_id(inf->manufacturer, inf->name, 8000 + c.misc_proc_card, mf, pr);
                     bool ok = MiscProcCard::is_compatible(c.misc_proc_card, m_a1000, m_a500, m_a600,
                                                           m_a2000, m_cdtv, m_cd32, m_a1200, m_a3000, m_a4000);
                     rows.push_back({L"CPU Accelerator",
                                     widen_utf8(std::string(inf->manufacturer) + " " + inf->name),
                                     mf, pr, L"CPU Local / AutoConfig", ok});
                   }
                 }
                 if (c.usb_io_card > 0) {
                   if (const auto* inf = UsbIoCard::card_info(c.usb_io_card)) {
                     uint16_t mf = inf->manuf_id;
                     uint8_t pr = inf->prod_id;
                     resolve_card_autoconfig_id(inf->manufacturer, inf->name, 8300 + c.usb_io_card, mf, pr);
                     bool ok = UsbIoCard::is_compatible(c.usb_io_card, m_a600, m_a1200, m_a2000, m_a3000, m_a4000, m_a500);
                     rows.push_back({L"USB / Multi-I/O",
                                     widen_utf8(std::string(inf->manufacturer) + " " + inf->name),
                                     mf, pr, L"Zorro II / Clockport", ok});
                   }
                 }
                 if (c.bridge_card > 0) {
                   if (const auto* inf = BridgeBoardCard::card_info(c.bridge_card)) {
                     uint16_t mf = inf->manuf_id;
                     uint8_t pr = inf->prod_id;
                     resolve_card_autoconfig_id(inf->manufacturer, inf->name, 8500 + c.bridge_card, mf, pr);
                     bool ok = BridgeBoardCard::is_compatible(c.bridge_card, m_a1000, m_a500, c.a500_plus, m_a600, m_a1200,
                                                              m_a2000, m_a3000, m_a4000, m_cdtv, m_cd32);
                     rows.push_back({L"Bridgeboard / PC",
                                     widen_utf8(std::string(inf->manufacturer) + " " + inf->name),
                                     mf, pr, L"Zorro II + ISA Bridge", ok});
                   }
                 }
                 if (c.misc_expansion_card > 0) {
                   if (const auto* inf = MiscExpansionCard::card_info(c.misc_expansion_card)) {
                     uint16_t mf = inf->manuf_id;
                     uint8_t pr = inf->prod_id;
                     resolve_card_autoconfig_id(inf->manufacturer, inf->name, 8600 + c.misc_expansion_card, mf, pr);
                     bool ok = MiscExpansionCard::is_compatible(c.misc_expansion_card, m_a1000, m_a500, c.a500_plus, m_a600, m_a1200,
                                                                m_a2000, m_a3000, m_a4000, m_cdtv, m_cd32);
                     rows.push_back({L"Special Expansion",
                                     widen_utf8(std::string(inf->manufacturer) + " " + inf->name),
                                     mf, pr, L"Zorro II AutoConfig", ok});
                   }
                 }
                 if (eff_busboard_id > 0 && cur_busboard) {
                   uint16_t mf = cur_busboard->manuf_id;
                   uint8_t pr = cur_busboard->prod_id;
                   resolve_card_autoconfig_id(cur_busboard->manufacturer, cur_busboard->name,
                                              8800 + eff_busboard_id, mf, pr);
                   rows.push_back({L"PCI / Zorro Busboard",
                                   widen_utf8(std::string(cur_busboard->manufacturer) + " " + cur_busboard->name),
                                   mf, pr, cur_busboard->provides_z3 ? L"Zorro III + PCI Bridge" : L"Zorro II + PCI Bridge",
                                   busboard_ok});
                 }

                 for (const auto& d : rows) {
                   draw_row_label(ry, d.slot.c_str());
                   wchar_t id_buf[512];
                   wsprintfW(id_buf, L"%s  [Manuf=%u ($%04X) Prod=%u ($%02X) | %s | %s]",
                             d.board.c_str(),
                             static_cast<unsigned>(d.manuf), static_cast<unsigned>(d.manuf),
                             static_cast<unsigned>(d.prod), static_cast<unsigned>(d.prod),
                             d.bus.c_str(),
                             d.compat ? L"COMPATIBLE \u2713" : L"INCOMPATIBLE WITH MODEL \u26A0");
                   if (!dry_pass && paint_mode) {
                     SelectObject(dc, f_lbl);
                     SetTextColor(dc, d.compat ? RGB(24, 112, 48) : RGB(184, 34, 34));
                     RECT r{row_x0, ry, row_xmax, ry + 24};
                     DrawTextW(dc, id_buf, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                   }
                   ry += 26;
                 }

                 draw_row_label(ry, L"AutoConfig Table:");
                 int rx = row_x0;
                 add_pill(rx, ry, 340, L"Open Full Chipset, Memory & AutoConfig Inspector...", kIds.chipset_inspector, false, 2);
               });

  // ==========================================================================
  // 11. SYSTEM KICKSTART & EXTENDED ROM SELECTOR
  // ==========================================================================
  draw_section(L"System Kickstart & Extended ROM Files",
               L"Inspect or select a custom Kickstart / Extended ROM file for the current machine",
               [&](int& ry) {
                 draw_row_label(ry, L"Kickstart ROM:");
                 int rx = row_x0;
                 std::wstring klbl = L"Kickstart: " + short_filename(c.kickstart, L"Default ROM");
                 add_pill(rx, ry, 235, klbl.c_str(), kIds.rom_set_base + 0, false, 3);
                 add_pill(rx, ry, 130, L"Default Kickstart", kIds.rom_built_base + 0, false, 3);
                 add_pill(rx, ry, 155, L"Browse Extended ROM...", kIds.rom_set_base + 1, false, 3);
               });

  }  // end else (classic Amiga models)

  g_exp.content_h = (y + g_exp.scroll_y) + 74;

  // Clip scrollable hit zones so they do not overlap the fixed bottom action bar
  constexpr int kFooterH = 58;
  const int footer_top = std::max(0, client_h - kFooterH);
  g_exp.hits.erase(
      std::remove_if(g_exp.hits.begin(), g_exp.hits.end(),
                     [footer_top](HitZone& hz) {
                       if (hz.rc.top >= footer_top) return true;
                       if (hz.rc.bottom > footer_top) hz.rc.bottom = footer_top;
                       return false;
                     }),
      g_exp.hits.end());

  // Fixed Bottom Action Bar: 'SNAPSHOT (DEFAULT)', 'ATTACH', 'ATTACH & RESET', 'CANCEL', and 'RESTORE' (1084 chin style)
  {
    RECT fbar{0, footer_top, client_w, client_h};
    if (paint_mode) {
      HBRUSH fbr = CreateSolidBrush(RGB(182, 175, 160));
      FillRect(dc, &fbar, fbr);
      DeleteObject(fbr);
      RECT sep_dk{0, footer_top, client_w, footer_top + 1};
      RECT sep_hi{0, footer_top + 1, client_w, footer_top + 2};
      HBRUSH sbr_dk = CreateSolidBrush(RGB(130, 122, 108));
      HBRUSH sbr_hi = CreateSolidBrush(RGB(220, 214, 202));
      FillRect(dc, &sep_dk, sbr_dk);
      FillRect(dc, &sep_hi, sbr_hi);
      DeleteObject(sbr_dk);
      DeleteObject(sbr_hi);

      SelectObject(dc, f_sub);
      SetTextColor(dc, RGB(54, 49, 43));
      RECT info_rc{pad_x, footer_top + 6, std::max<int>(pad_x + 10, client_w - 730), client_h - 6};
      DrawTextW(dc, L"Save Snapshot locks exact setup as default on next load.", -1, &info_rc,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    const int btn_y0 = footer_top + 11;
    const int btn_y1 = client_h - 11;
    const int w_snap = 176;
    const int w_add = 104;
    const int w_add_rst = 152;
    const int w_cancel = 100;
    const int w_restore = 106;
    const int gap = 8;
    int bx_restore = std::max(pad_x + w_snap + gap + w_add + gap + w_add_rst + gap + w_cancel + gap,
                              client_w - pad_x - w_restore);
    int bx_cancel = bx_restore - gap - w_cancel;
    int bx_add_rst = bx_cancel - gap - w_add_rst;
    int bx_add = bx_add_rst - gap - w_add;
    int bx_snap = bx_add - gap - w_snap;

    RECT r_snap{bx_snap, btn_y0, bx_snap + w_snap, btn_y1};
    RECT r_add{bx_add, btn_y0, bx_add + w_add, btn_y1};
    RECT r_add_rst{bx_add_rst, btn_y0, bx_add_rst + w_add_rst, btn_y1};
    RECT r_cancel{bx_cancel, btn_y0, bx_cancel + w_cancel, btn_y1};
    RECT r_restore{bx_restore, btn_y0, bx_restore + w_restore, btn_y1};

    g_exp.hits.push_back({r_snap, kIds.exp_win_snapshot, true, 1, L"SNAPSHOT (DEFAULT)"});
    g_exp.hits.push_back({r_add, kIds.exp_win_add, true, 2, L"ATTACH"});
    g_exp.hits.push_back({r_add_rst, kIds.exp_win_add_reset, true, 0, L"ATTACH & RESET"});
    g_exp.hits.push_back({r_cancel, kIds.exp_win_cancel, false, 1, L"CANCEL"});
    g_exp.hits.push_back({r_restore, kIds.exp_win_restore, false, 3, L"RESTORE"});

    if (paint_mode) {
      SelectObject(dc, f_lbl);
      fill_rrect(dc, r_snap, 7, RGB(44, 42, 40), RGB(120, 113, 101), 2);
      SetTextColor(dc, RGB(245, 224, 152));
      DrawTextW(dc, L"SNAPSHOT (DEFAULT)", -1, &r_snap, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

      fill_rrect(dc, r_add, 7, RGB(44, 118, 64), RGB(26, 78, 40), 2);
      SetTextColor(dc, RGB(255, 255, 255));
      DrawTextW(dc, L"ATTACH", -1, &r_add, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

      fill_rrect(dc, r_add_rst, 7, RGB(30, 92, 184), RGB(18, 56, 120), 2);
      SetTextColor(dc, RGB(255, 255, 255));
      DrawTextW(dc, L"ATTACH && RESET", -1, &r_add_rst, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

      fill_rrect(dc, r_cancel, 7, RGB(219, 212, 198), RGB(120, 113, 101), 2);
      SetTextColor(dc, RGB(36, 33, 29));
      DrawTextW(dc, L"CANCEL", -1, &r_cancel, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

      fill_rrect(dc, r_restore, 7, RGB(178, 38, 38), RGB(112, 22, 22), 2);
      SetTextColor(dc, RGB(255, 245, 245));
      DrawTextW(dc, L"RESTORE", -1, &r_restore, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
  }

  if (!dc && meas_dc) DeleteDC(meas_dc);
  DeleteObject(f_title);
  DeleteObject(f_sec);
  DeleteObject(f_lbl);
  DeleteObject(f_sub);
}

inline void close_window() {
  if (g_exp.hwnd && IsWindow(g_exp.hwnd)) {
    ShowWindow(g_exp.hwnd, SW_HIDE);
  }
  if (g_exp.owner && IsWindow(g_exp.owner)) {
    SetForegroundWindow(g_exp.owner);
  }
}

inline void clamp_scroll(HWND hwnd) {
  RECT cr{};
  GetClientRect(hwnd, &cr);
  int max_s = std::max(0, g_exp.content_h - static_cast<int>(cr.bottom));
  g_exp.scroll_y = std::clamp(g_exp.scroll_y, 0, max_s);
  SCROLLINFO si{};
  si.cbSize = sizeof(si);
  si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
  si.nMin = 0;
  si.nMax = std::max(1, g_exp.content_h);
  si.nPage = std::max<UINT>(1, cr.bottom);
  si.nPos = g_exp.scroll_y;
  SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
}

inline void refresh_window() {
  if (!g_exp.hwnd || !IsWindow(g_exp.hwnd)) return;
  RECT cr{};
  GetClientRect(g_exp.hwnd, &cr);
  render_and_build_hits(nullptr, cr.right, cr.bottom, false);
  clamp_scroll(g_exp.hwnd);
  InvalidateRect(g_exp.hwnd, nullptr, FALSE);
}

inline LRESULT CALLBACK exp_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_GETMINMAXINFO: {
      auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
      mmi->ptMinTrackSize.x = 680;
      mmi->ptMinTrackSize.y = 460;
      return 0;
    }
    case WM_SIZE:
      render_and_build_hits(nullptr, LOWORD(lp), HIWORD(lp), false);
      clamp_scroll(hwnd);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    case WM_VSCROLL: {
      SCROLLINFO si{};
      si.cbSize = sizeof(si);
      si.fMask = SIF_ALL;
      GetScrollInfo(hwnd, SB_VERT, &si);
      int pos = si.nPos;
      switch (LOWORD(wp)) {
        case SB_LINEUP: pos -= 32; break;
        case SB_LINEDOWN: pos += 32; break;
        case SB_PAGEUP: pos -= static_cast<int>(si.nPage); break;
        case SB_PAGEDOWN: pos += static_cast<int>(si.nPage); break;
        case SB_THUMBTRACK: pos = si.nTrackPos; break;
        default: break;
      }
      g_exp.scroll_y = pos;
      clamp_scroll(hwnd);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }
    case WM_MOUSEWHEEL: {
      int delta = GET_WHEEL_DELTA_WPARAM(wp);
      g_exp.scroll_y -= (delta / WHEEL_DELTA) * 48;
      clamp_scroll(hwnd);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }
    case WM_LBUTTONDOWN: {
      int mx = static_cast<short>(LOWORD(lp));
      int my = static_cast<short>(HIWORD(lp));
      RECT cr{};
      GetClientRect(hwnd, &cr);
      render_and_build_hits(nullptr, cr.right, cr.bottom, false);
      POINT pt{mx, my};
      for (const auto& h : g_exp.hits) {
        if (PtInRect(&h.rc, pt)) {
          if (h.cmd_id > 0) {
            if (g_exp.exec_cmd) g_exp.exec_cmd(h.cmd_id);
            refresh_window();
          } else if (h.cmd_id < 0) {
            int p_idx = -h.cmd_id - 1;
            if (p_idx >= 0 && p_idx < static_cast<int>(g_exp.popups.size())) {
              HMENU pm = CreatePopupMenu();
              for (const auto& item : g_exp.popups[p_idx].items) {
                AppendMenuW(pm, MF_STRING | (item.checked ? MF_CHECKED : 0),
                            static_cast<UINT_PTR>(item.cmd_id), item.label.c_str());
              }
              POINT anchor{h.rc.left, h.rc.bottom};
              ClientToScreen(hwnd, &anchor);
              int chosen = static_cast<int>(TrackPopupMenu(
                  pm, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, anchor.x, anchor.y, 0, hwnd, nullptr));
              DestroyMenu(pm);
              if (chosen > 0) {
                if (g_exp.exec_cmd) g_exp.exec_cmd(chosen);
                refresh_window();
              }
            }
          }
          break;
        }
      }
      return 0;
    }
    case WM_PAINT: {
      PAINTSTRUCT ps{};
      HDC dc = BeginPaint(hwnd, &ps);
      RECT cr{};
      GetClientRect(hwnd, &cr);
      int w = std::max<int>(1, cr.right);
      int h = std::max<int>(1, cr.bottom);
      HDC mdc = CreateCompatibleDC(dc);
      HBITMAP mbmp = CreateCompatibleBitmap(dc, w, h);
      HGDIOBJ obmp = SelectObject(mdc, mbmp);
      render_and_build_hits(mdc, w, h, true);
      BitBlt(dc, 0, 0, w, h, mdc, 0, 0, SRCCOPY);
      SelectObject(mdc, obmp);
      DeleteObject(mbmp);
      DeleteDC(mdc);
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_CLOSE:
      if (g_exp.exec_cmd) g_exp.exec_cmd(kIds.exp_win_add);
      ShowWindow(hwnd, SW_HIDE);
      return 0;
    default:
      return DefWindowProcW(hwnd, msg, wp, lp);
  }
}

inline void open_window(HWND owner, const Config& cfg,
                        std::function<std::wstring()> get_model_name,
                        std::function<void(int)> exec_cmd) {
  g_exp.owner = owner;
  g_exp.cfg = &cfg;
  g_exp.get_model_name = std::move(get_model_name);
  g_exp.exec_cmd = std::move(exec_cmd);

  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = exp_wnd_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(101));
    wc.hIconSm = static_cast<HICON>(LoadImageW(wc.hInstance, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"A500ExpansionsWnd";
    RegisterClassExW(&wc);
    registered = true;
  }

  if (!g_exp.hwnd || !IsWindow(g_exp.hwnd)) {
    g_exp.hwnd = CreateWindowExW(
        WS_EX_APPWINDOW, L"A500ExpansionsWnd", L"Amiga Expansions Manager (Current Model)",
        WS_OVERLAPPEDWINDOW | WS_VSCROLL,
        CW_USEDEFAULT, CW_USEDEFAULT, 880, 720,
        owner, nullptr, GetModuleHandleW(nullptr), nullptr);
  }
  g_exp.scroll_y = 0;
  std::wstring wtitle = L"Expansions \u2014 " + (g_exp.get_model_name ? g_exp.get_model_name() : L"Amiga");
  SetWindowTextW(g_exp.hwnd, wtitle.c_str());
  ShowWindow(g_exp.hwnd, SW_SHOW);
  SetForegroundWindow(g_exp.hwnd);
  refresh_window();
}

// ============================================================================
// Interactive PC / Second-Processor Bridgeboard Console Window
// Displays the 80x25 MDA/CGA/VGA text framebuffer of the active Bridgeboard
// (with 20 MB FreeDOS HD C:, Host Transfer Folder D:, and Shared CD-ROM E:)
// and forwards keyboard input directly to the FreeDOS / Coprocessor shell.
// ============================================================================
struct BridgeConsoleState {
  HWND hwnd = nullptr;
  HWND owner = nullptr;
  std::function<Machine*()> get_mac;
};

inline BridgeConsoleState g_br_con;

inline void refresh_bridge_console() {
  if (g_br_con.hwnd && IsWindow(g_br_con.hwnd) && IsWindowVisible(g_br_con.hwnd)) {
    InvalidateRect(g_br_con.hwnd, nullptr, FALSE);
  }
}

inline LRESULT CALLBACK bridge_console_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_KEYDOWN: {
      Machine* mac = g_br_con.get_mac ? g_br_con.get_mac() : nullptr;
      if (mac && mac->bridge().enabled()) {
        if (wp == VK_F1) {
          mac->bridge().exec_dos_command("HELP");
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        } else if (wp == VK_F2) {
          mac->bridge().exec_dos_command("DIR C:");
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        } else if (wp == VK_F3) {
          mac->bridge().exec_dos_command("DIR D:");
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        } else if (wp == VK_F4) {
          mac->bridge().exec_dos_command("DIR E:");
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        } else if (wp == VK_F5) {
          mac->bridge().exec_dos_command("JLINK");
          InvalidateRect(hwnd, nullptr, FALSE);
          return 0;
        }
      }
      return 0;
    }
    case WM_CHAR: {
      Machine* mac = g_br_con.get_mac ? g_br_con.get_mac() : nullptr;
      if (mac && mac->bridge().enabled()) {
        char ch = static_cast<char>(wp & 0xFF);
        if (ch == '\r' || ch == '\n' || ch == '\b' || (ch >= 32 && ch <= 126)) {
          mac->bridge().send_key(ch);
          InvalidateRect(hwnd, nullptr, FALSE);
        }
      }
      return 0;
    }
    case WM_PAINT: {
      PAINTSTRUCT ps{};
      HDC dc = BeginPaint(hwnd, &ps);
      RECT cr{};
      GetClientRect(hwnd, &cr);
      int w = std::max<int>(1, cr.right);
      int h = std::max<int>(1, cr.bottom);
      HDC mdc = CreateCompatibleDC(dc);
      HBITMAP mbmp = CreateCompatibleBitmap(dc, w, h);
      HGDIOBJ obmp = SelectObject(mdc, mbmp);

      // 1084 ABS plastic cabinet outer bezel + recessed 1084 CRT anthracite screen aperture
      HBRUSH bg = CreateSolidBrush(RGB(198, 191, 175));
      FillRect(mdc, &cr, bg);
      DeleteObject(bg);

      RECT crt_aperture{8, 36, w - 8, h - 30};
      fill_rrect(mdc, crt_aperture, 6, RGB(24, 25, 29), RGB(120, 113, 101), 2);

      Machine* mac = g_br_con.get_mac ? g_br_con.get_mac() : nullptr;
      HFONT f_mono = CreateFontW(-16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 FIXED_PITCH | FF_MODERN, L"Consolas");
      HFONT f_hdr = CreateFontW(-13, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
      SetBkMode(mdc, TRANSPARENT);

      // Top status header (1084 badge plaque style)
      RECT top_rc{8, 4, w - 8, 32};
      fill_rrect(mdc, top_rc, 5, RGB(44, 42, 40), RGB(120, 113, 101), 1);
      SelectObject(mdc, f_hdr);
      SetTextColor(mdc, RGB(236, 230, 218));
      std::wstring hdr_txt = L"PC / Coprocessor Bridgeboard Console \u2014 Type FreeDOS commands below (F1=HELP, F2=DIR C:, F3=DIR D:, F4=DIR E:, F5=JLINK)";
      if (mac && mac->bridge().enabled()) {
        if (const auto* inf = BridgeBoardCard::card_info(mac->bridge().card_id())) {
          hdr_txt = widen_utf8(std::string(inf->manufacturer) + " " + inf->name + " (" + inf->cpu_desc +
                               ")  |  C: 20 MB FreeDOS HD  |  D: Host Transfer Folder  |  E: Shared CD-ROM");
        }
      }
      RECT htxt_rc{16, 4, w - 16, 32};
      DrawTextW(mdc, hdr_txt.c_str(), -1, &htxt_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

      // 80x25 Text Framebuffer inside 1084 CRT aperture
      SelectObject(mdc, f_mono);
      if (!mac || !mac->bridge().enabled()) {
        SetTextColor(mdc, RGB(220, 180, 95));
        RECT msg_rc{20, 54, w - 20, h - 40};
        DrawTextW(mdc,
                  L"No Bridgeboard or Second Processor expansion is currently active.\r\n\r\n"
                  L"Select one of the 24 Bridgeboard expansions in the Expansions Manager "
                  L"(e.g. Commodore A2088XT, A2286AT, A2386SX, Vortex ATonce-Plus, Vortex Golden Gate 486SLC2, "
                  L"ReadySoft A-Max II/IV, Utilities Unlimited Emplant, etc.) and click 'ADD' or 'ADD and RESET'.",
                  -1, &msg_rc, DT_LEFT | DT_TOP | DT_WORDBREAK);
      } else {
        const char* scr = mac->bridge().text_screen();
        SetTextColor(mdc, RGB(110, 245, 135));
        int y_line = 42;
        for (int r = 0; r < 25; ++r) {
          std::string line(scr + r * 80, 80);
          if (r == mac->bridge().cursor_y()) {
            int cx = std::clamp(mac->bridge().cursor_x(), 0, 79);
            line[cx] = '_';
          }
          std::wstring wline = widen_utf8(line);
          TextOutW(mdc, 16, y_line, wline.c_str(), static_cast<int>(wline.size()));
          y_line += 19;
        }
      }

      // Bottom shortcut bar on 1084 chin
      RECT bot_rc{0, h - 28, w, h};
      HBRUSH bbr = CreateSolidBrush(RGB(190, 184, 169));
      FillRect(mdc, &bot_rc, bbr);
      DeleteObject(bbr);
      SelectObject(mdc, f_hdr);
      SetTextColor(mdc, RGB(44, 40, 35));
      RECT btxt_rc{12, h - 28, w - 12, h};
      DrawTextW(mdc,
                L"Shortcuts:  [F1] HELP   [F2] DIR C: (20 MB FreeDOS HD)   [F3] DIR D: (2nd HD Host Folder)   [F4] DIR E: (Shared CD-ROM)   [F5] JLINK Status",
                -1, &btxt_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

      BitBlt(dc, 0, 0, w, h, mdc, 0, 0, SRCCOPY);
      SelectObject(mdc, obmp);
      DeleteObject(mbmp);
      DeleteDC(mdc);
      DeleteObject(f_mono);
      DeleteObject(f_hdr);
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_CLOSE:
      ShowWindow(hwnd, SW_HIDE);
      return 0;
    default:
      return DefWindowProcW(hwnd, msg, wp, lp);
  }
}

inline void open_bridge_console(HWND owner, std::function<Machine*()> get_mac) {
  g_br_con.owner = owner;
  g_br_con.get_mac = std::move(get_mac);

  static bool registered = false;
  if (!registered) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = bridge_console_wnd_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_IBEAM);
    wc.lpszClassName = L"A500BridgeConsoleWnd";
    RegisterClassExW(&wc);
    registered = true;
  }

  if (!g_br_con.hwnd || !IsWindow(g_br_con.hwnd)) {
    g_br_con.hwnd = CreateWindowExW(
        WS_EX_APPWINDOW, L"A500BridgeConsoleWnd",
        L"PC / Second-Processor Bridgeboard Console (FreeDOS 20 MB HD C: + Host Folder D: + CD-ROM E:)",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 780, 590,
        owner, nullptr, GetModuleHandleW(nullptr), nullptr);
  }
  ShowWindow(g_br_con.hwnd, SW_SHOW);
  SetForegroundWindow(g_br_con.hwnd);
  SetFocus(g_br_con.hwnd);
  InvalidateRect(g_br_con.hwnd, nullptr, FALSE);
}

}  // namespace a500::expwin
