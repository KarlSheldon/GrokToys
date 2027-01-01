#include "a500/disk_image.hpp"
#include "a500/machine.hpp"
#include "a500/png.hpp"

#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

int arg_int(int argc, char** argv, const std::string& key, int def) {
  for (int i = 1; i + 1 < argc; ++i)
    if (argv[i] == key) return std::stoi(argv[i + 1]);
  return def;
}

std::string arg_str(int argc, char** argv, const std::string& key, const std::string& def) {
  for (int i = 1; i + 1 < argc; ++i)
    if (argv[i] == key) return argv[i + 1];
  return def;
}

}  // namespace

int main(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--create-adf" && i + 2 < argc) {
      std::string kind = argv[i + 2];
      a500::AdfKind k = a500::AdfKind::Ofs;
      if (kind == "raw" || kind == "unformatted") k = a500::AdfKind::Unformatted;
      else if (kind == "ffs") k = a500::AdfKind::Ffs;
      std::string label = i + 3 < argc && argv[i + 3][0] != '-' ? argv[i + 3] : "Empty";
      return a500::create_adf(argv[i + 1], k, label) ? 0 : 1;
    }
    if (a == "--create-hdf" && i + 3 < argc) {
      int mb = std::stoi(argv[i + 2]);
      std::string layout = argv[i + 3];
      bool rdb = layout != "raw";
      bool ffs = layout == "ffs" || layout == "rdb-ffs";
      std::string label = i + 4 < argc && argv[i + 4][0] != '-' ? argv[i + 4] : "DH0";
      return a500::create_hdf(argv[i + 1], mb, rdb, ffs, label) ? 0 : 1;
    }
    if (a == "--create-hdf-sparse" && i + 2 < argc) {
      int gb = std::stoi(argv[i + 2]);
      std::string label = i + 3 < argc && argv[i + 3][0] != '-' ? argv[i + 3] : "DH0";
      return a500::create_hdf_sparse(argv[i + 1], gb, true, label) ? 0 : 1;
    }
  }
  a500::Config cfg;
  cfg.a4000 = 2;
  cfg.aaa = true;
  cfg.cpu64 = true;
  cfg.cpu_override = arg_int(argc, argv, "--cpu", 13);
  if (arg_int(argc, argv, "--aaa", 1) == 0) {
    cfg.aaa = false;
    cfg.cpu64 = false;
  }
  cfg.aaa_chip_mb = arg_int(argc, argv, "--chip", 16);
  cfg.aaa_fast_mb = arg_int(argc, argv, "--fast", 64);  // headless default keeps RAM modest; GUI uses 4 GB
  cfg.scsi_card = 0;
  cfg.commodore_scsi_ctrl = 5;
  cfg.a2090 = true;
  const int scsi_mode = arg_int(argc, argv, "--scsi", 1);
  if (scsi_mode == 0) {
    cfg.scsi_card = 0;
    cfg.commodore_scsi_ctrl = 0;
    cfg.a2090 = false;
    cfg.accel_scsi_enabled = false;
  } else if (scsi_mode == 2) {
    cfg.scsi_card = 0;
    cfg.commodore_scsi_ctrl = 0;
    cfg.a2090 = false;
    cfg.accel_scsi_enabled = true;
  }
  cfg.kickstart = arg_str(argc, argv, "--rom", "media/kick31_a4000_beta.rom");
  cfg.scsi_hd0 = arg_str(argc, argv, "--hdf", "");
  cfg.ext_rom = arg_str(argc, argv, "--ext", "roms/aros/aros-amiga-m68k-ext.bin");
  cfg.hdf.clear();
  cfg.hd1 = arg_str(argc, argv, "--hd1", "");
  cfg.hd2 = arg_str(argc, argv, "--hd2", "");
  cfg.hd3 = arg_str(argc, argv, "--hd3", "");
  cfg.boot_rom = arg_str(argc, argv, "--boot-rom", "");
  cfg.df0 = arg_str(argc, argv, "--df0", "");
  cfg.df1 = arg_str(argc, argv, "--df1", "");
  cfg.df2 = arg_str(argc, argv, "--df2", "");
  cfg.df3 = arg_str(argc, argv, "--df3", "");
  cfg.drives = arg_int(argc, argv, "--drives", 2);
  cfg.cpu_mhz = arg_int(argc, argv, "--cpu-mhz", 7);
  std::string side = arg_str(argc, argv, "--side", "hd8");
  cfg.side = side == "a530" ? 1 : 0;
  cfg.a530_ram_mb = arg_int(argc, argv, "--a530-ram", cfg.side ? 4 : 0);
  cfg.ec030_mhz = arg_int(argc, argv, "--ec030-mhz", 40);
  cfg.fpu = arg_int(argc, argv, "--fpu", 0) != 0;
  cfg.fpu_mhz = arg_int(argc, argv, "--fpu-mhz", cfg.ec030_mhz);
  cfg.slow_ram = arg_int(argc, argv, "--slow", 1) != 0;
  cfg.gvp_ram_mb = arg_int(argc, argv, "--gvp-ram", 0);
  int frames = arg_int(argc, argv, "--frames", 50);
  std::string png = arg_str(argc, argv, "--png", "boot.png");

  a500::Machine mac(cfg);
  std::cout << "ROM " << cfg.kickstart << " bytes loaded, PC=" << std::hex << mac.cpu().pc << std::dec
            << " frames=" << frames << " chipkb=" << mac.chip_kb()
            << " aaa=" << (mac.aaa_active() ? 1 : 0) << "\n";
  uint32_t sum = 0;
  int mismatches = 0;
  auto rom = a500::Machine::load_file(cfg.kickstart);
  for (uint32_t a = 0xF80000; a < 0x1000000; a += 2) {
    const uint16_t got = mac.read16(a);
    const uint32_t off = a - 0xF80000;
    const uint16_t exp = (off + 1 < rom.size())
                             ? static_cast<uint16_t>((rom[off] << 8) | rom[off + 1])
                             : 0;
    if (got != exp && mismatches < 8) {
      std::cout << std::hex << "ROM mismatch @" << a << " got=" << got << " exp=" << exp << std::dec << "\n";
      ++mismatches;
    } else if (got != exp) {
      ++mismatches;
    }
    if ((a & 2u) == 0) {
      const uint32_t v = (static_cast<uint32_t>(got) << 16) | mac.read16(a + 2);
      const uint64_t s = static_cast<uint64_t>(sum) + v;
      sum = static_cast<uint32_t>(s);
      if (s > 0xFFFFFFFFull) ++sum;
    }
  }
  std::cout << "ROM mismatches=" << mismatches
            << (mac.aaa_patch_report().applied ? " (the AAA screen mode module and checksum are patched in memory)" : "")
            << "\n";
  std::cout << std::hex << "diag F00000=" << mac.read16(0xF00000)
            << " VPOSR=" << mac.read16(0xDFF004)
            << " DENISEID=" << mac.read16(0xDFF07C)
            << " MONITORID=" << mac.read16(0xDFF48A)
            << " ROMSUM=" << sum
            << " ROM0=" << mac.read16(0xF80000) << mac.read16(0xF80002)
            << " DF0=" << (mac.floppy_inserted(0) ? 1 : 0)
            << std::dec << "\n";
  if (mac.cpu().pc == 0) {
    std::cerr << "ROM did not provide a reset vector. Is the Kickstart/AROS image missing?\n";
    return 2;
  }
  for (int i = 0; i < frames && !mac.halted(); ++i) {
    mac.run_frame();
  }
  const uint32_t* fb = mac.framebuffer();
  const int fb_w = mac.fb_width();
  const int fb_h = mac.fb_height();
  std::vector<uint8_t> rgb(static_cast<size_t>(fb_w) * fb_h * 3);
  for (size_t i = 0; i < rgb.size() / 3; ++i) {
    uint32_t p = fb[i];
    rgb[i * 3] = static_cast<uint8_t>(p >> 16);
    rgb[i * 3 + 1] = static_cast<uint8_t>(p >> 8);
    rgb[i * 3 + 2] = static_cast<uint8_t>(p);
  }
  if (!a500::write_png(png, rgb.data(), fb_w, fb_h)) {
    std::cerr << "failed to write " << png << "\n";
    return 1;
  }
  std::cout << "frame " << mac.frame() << " halted=" << mac.halted()
            << " wrote " << png << " (" << fb_w << "x" << fb_h << ")\n";
  if (mac.aaa_active()) {
    const uint32_t execbase = (static_cast<uint32_t>(mac.read16(4)) << 16) | mac.read16(6);
    const uint16_t attn = (execbase > 0x100 && execbase < 0x10000000u) ? mac.read16(execbase + 0x128) : 0;
    std::cout << "AAA status: screenmodes=" << (mac.aaa_chipset().screenmodes_registered() ? 1 : 0)
              << " mary_audio=" << (mac.aaa_chipset().mary_audio_enabled() ? 1 : 0)
              << " clut0=" << std::hex << mac.aaa_chipset().read32(0xC00)
              << " AttnFlags=" << attn << std::dec
              << " fast64_mb=" << (mac.fast64_size() / (1024ull * 1024ull)) << "\n";
  }
  std::cout << mac.cpu().dump_state();
  if (!mac.log().empty()) std::cout << mac.log();
  return mac.halted() ? 3 : 0;
}
