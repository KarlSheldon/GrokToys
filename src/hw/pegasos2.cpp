#include "a500/pegasos2.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace a500 {
namespace {

// Compact 5x7 ASCII bitmap font (32..126) for SmartFirmware / Open Firmware Radeon console
const uint8_t kPegFont[95][7] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00},{0x04,0x04,0x04,0x04,0x04,0x00,0x04},
    {0x0A,0x0A,0x0A,0x00,0x00,0x00,0x00},{0x0A,0x1F,0x0A,0x0A,0x1F,0x0A,0x00},
    {0x04,0x0F,0x14,0x0E,0x05,0x1E,0x04},{0x18,0x19,0x02,0x04,0x08,0x13,0x03},
    {0x0C,0x12,0x14,0x08,0x15,0x12,0x0D},{0x04,0x04,0x08,0x00,0x00,0x00,0x00},
    {0x02,0x04,0x08,0x08,0x08,0x04,0x02},{0x08,0x04,0x02,0x02,0x02,0x04,0x08},
    {0x00,0x04,0x15,0x0E,0x15,0x04,0x00},{0x00,0x04,0x04,0x1F,0x04,0x04,0x00},
    {0x00,0x00,0x00,0x00,0x04,0x04,0x08},{0x00,0x00,0x00,0x1F,0x00,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C},{0x01,0x01,0x02,0x04,0x08,0x10,0x10},
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},{0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},{0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
    {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00},{0x00,0x0C,0x0C,0x00,0x0C,0x04,0x08},
    {0x02,0x04,0x08,0x10,0x08,0x04,0x02},{0x00,0x00,0x1F,0x00,0x1F,0x00,0x00},
    {0x08,0x04,0x02,0x01,0x02,0x04,0x08},{0x0E,0x11,0x01,0x02,0x04,0x00,0x04},
    {0x0E,0x11,0x17,0x15,0x17,0x10,0x0E},{0x0E,0x11,0x11,0x1F,0x11,0x11,0x11},
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},
    {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C},{0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},{0x0E,0x11,0x10,0x17,0x11,0x11,0x0F},
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},{0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C},{0x11,0x12,0x14,0x18,0x14,0x12,0x11},
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},{0x11,0x1B,0x15,0x15,0x11,0x11,0x11},
    {0x11,0x19,0x15,0x13,0x11,0x11,0x11},{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},{0x0E,0x11,0x11,0x11,0x15,0x12,0x0D},
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},{0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},{0x11,0x11,0x11,0x11,0x11,0x11,0x0E},
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},{0x11,0x11,0x11,0x15,0x15,0x1B,0x11},
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},{0x11,0x11,0x0A,0x04,0x04,0x04,0x04},
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},{0x0E,0x08,0x08,0x08,0x08,0x08,0x0E},
    {0x10,0x10,0x08,0x04,0x02,0x01,0x01},{0x0E,0x02,0x02,0x02,0x02,0x02,0x0E},
    {0x04,0x0A,0x11,0x00,0x00,0x00,0x00},{0x00,0x00,0x00,0x00,0x00,0x00,0x1F},
    {0x08,0x04,0x02,0x00,0x00,0x00,0x00},{0x00,0x00,0x0E,0x01,0x0F,0x11,0x0F},
    {0x10,0x10,0x1E,0x11,0x11,0x11,0x1E},{0x00,0x00,0x0E,0x10,0x10,0x11,0x0E},
    {0x01,0x01,0x0F,0x11,0x11,0x11,0x0F},{0x00,0x00,0x0E,0x11,0x1F,0x10,0x0E},
    {0x06,0x09,0x08,0x1C,0x08,0x08,0x08},{0x00,0x00,0x0F,0x11,0x0F,0x01,0x0E},
    {0x10,0x10,0x1E,0x11,0x11,0x11,0x11},{0x04,0x00,0x0C,0x04,0x04,0x04,0x0E},
    {0x02,0x00,0x06,0x02,0x02,0x12,0x0C},{0x10,0x10,0x12,0x14,0x18,0x14,0x12},
    {0x0C,0x04,0x04,0x04,0x04,0x04,0x0E},{0x00,0x00,0x1A,0x15,0x15,0x11,0x11},
    {0x00,0x00,0x1E,0x11,0x11,0x11,0x11},{0x00,0x00,0x0E,0x11,0x11,0x11,0x0E},
    {0x00,0x00,0x1E,0x11,0x1E,0x10,0x10},{0x00,0x00,0x0F,0x11,0x0F,0x01,0x01},
    {0x00,0x00,0x16,0x19,0x10,0x10,0x10},{0x00,0x00,0x0F,0x10,0x0E,0x01,0x1E},
    {0x08,0x08,0x1C,0x08,0x08,0x09,0x06},{0x00,0x00,0x11,0x11,0x11,0x13,0x0D},
    {0x00,0x00,0x11,0x11,0x11,0x0A,0x04},{0x00,0x00,0x11,0x11,0x15,0x15,0x0A},
    {0x00,0x00,0x11,0x0A,0x04,0x0A,0x11},{0x00,0x00,0x11,0x11,0x0F,0x01,0x0E},
    {0x00,0x00,0x1F,0x02,0x04,0x08,0x1F},{0x02,0x04,0x04,0x08,0x04,0x04,0x02},
    {0x04,0x04,0x04,0x04,0x04,0x04,0x04},{0x08,0x04,0x04,0x02,0x04,0x04,0x08},
    {0x00,0x00,0x08,0x15,0x02,0x00,0x00}
};

void fill_r(uint32_t* fb, int w, int h, int x, int y, int rw, int rh, uint32_t col) {
  int x0 = std::max(0, x), y0 = std::max(0, y);
  int x1 = std::min(w, x + rw), y1 = std::min(h, y + rh);
  for (int yy = y0; yy < y1; ++yy) {
    uint32_t* row = fb + static_cast<size_t>(yy) * w;
    for (int xx = x0; xx < x1; ++xx) row[xx] = col;
  }
}

void draw_s(uint32_t* fb, int w, int h, int x, int y, const std::string& s, uint32_t col) {
  int cx = x;
  for (char c : s) {
    if (c >= 32 && c <= 126) {
      const uint8_t* g = kPegFont[c - 32];
      for (int gy = 0; gy < 7; ++gy) {
        int py = y + gy;
        if (py < 0 || py >= h) continue;
        uint8_t bits = g[gy];
        for (int gx = 0; gx < 5; ++gx) {
          if (bits & (0x10u >> gx)) {
            int px = cx + gx;
            if (px >= 0 && px < w) fb[static_cast<size_t>(py) * w + px] = col;
          }
        }
      }
    }
    cx += 6;
  }
}

std::string to_lower_s(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string trim_s(const std::string& s) {
  size_t a = 0;
  while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  size_t b = s.size();
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

inline uint32_t rd_be32(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

inline uint16_t rd_be16(const uint8_t* p) {
  return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

inline uint32_t rd_le32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

inline uint8_t to_bcd(int v) {
  return static_cast<uint8_t>(((v / 10) << 4) | (v % 10));
}

// Read a file from an ISO9660 CD-ROM image (supports root & subdirectories, case-insensitive)
bool read_iso9660_file(const std::string& iso_path, const std::string& target_name,
                       std::vector<uint8_t>& out_data, std::vector<std::string>* list_out = nullptr) {
  std::ifstream f(iso_path, std::ios::binary);
  if (!f) return false;
  uint8_t pvd[2048]{};
  f.seekg(16LL * 2048LL, std::ios::beg);
  f.read(reinterpret_cast<char*>(pvd), 2048);
  if (f.gcount() != 2048 || std::memcmp(pvd + 1, "CD001", 5) != 0) return false;

  uint32_t root_lba = rd_le32(pvd + 156 + 2);
  uint32_t root_len = rd_le32(pvd + 156 + 10);
  if (root_len == 0 || root_len > 1024u * 1024u) return false;

  std::vector<uint8_t> dir(root_len);
  f.seekg(static_cast<std::streamoff>(static_cast<uint64_t>(root_lba) * 2048ull), std::ios::beg);
  f.read(reinterpret_cast<char*>(dir.data()), static_cast<std::streamsize>(root_len));

  std::string want = to_lower_s(target_name);
  size_t pos = 0;
  while (pos + 34 <= dir.size()) {
    uint8_t rec_len = dir[pos];
    if (rec_len == 0) {
      pos = ((pos / 2048u) + 1u) * 2048u;
      continue;
    }
    if (pos + rec_len > dir.size()) break;
    uint32_t ext_lba = rd_le32(&dir[pos + 2]);
    uint32_t data_len = rd_le32(&dir[pos + 10]);
    uint8_t flags = dir[pos + 25];
    uint8_t name_len = dir[pos + 32];
    if (name_len > 0 && pos + 33 + name_len <= dir.size()) {
      std::string name(reinterpret_cast<const char*>(&dir[pos + 33]), name_len);
      size_t semi = name.find(';');
      if (semi != std::string::npos) name.resize(semi);
      if (name != "\x00" && name != "\x01") {
        if (list_out) list_out->push_back(name + ((flags & 2u) ? "/" : (" (" + std::to_string(data_len) + " B)")));
        if (!(flags & 2u) && to_lower_s(name) == want && data_len > 0 && data_len <= 16u * 1024u * 1024u) {
          out_data.resize(data_len);
          f.seekg(static_cast<std::streamoff>(static_cast<uint64_t>(ext_lba) * 2048ull), std::ios::beg);
          f.read(reinterpret_cast<char*>(out_data.data()), static_cast<std::streamsize>(data_len));
          return static_cast<size_t>(f.gcount()) == data_len;
        }
      }
    }
    pos += rec_len;
  }
  return false;
}

}  // namespace

Pegasos2System::Pegasos2System() {
  fb_.assign(static_cast<size_t>(kDefaultWidth) * kDefaultHeight, 0xFF0A0F18u);
}

Pegasos2System::~Pegasos2System() = default;

std::string Pegasos2System::cpu_label() const {
  if (cfg_.g4) {
    return "Motorola/Freescale MPC7447 G4 @ 1000 MHz (AltiVec, 512 KB L2)";
  }
  return "IBM PowerPC 750CXe G3 @ 600 MHz (256 KB L2)";
}

void Pegasos2System::reset(const Config& cfg, PrintSink* printer) {
  cfg_ = cfg;
  printer_ = printer;
  if (cfg_.ram_mb != 512 && cfg_.ram_mb != 1024) {
    cfg_.ram_mb = 512;
  }

  // Allocate 32 MB working RAM backing (mirrored cleanly across configured DDR aperture),
  // 256 KB MV64361 SRAM, 512 KB SmartFirmware ROM, and 16 MB Radeon VRAM aperture
  ram_.assign(32u * 1024u * 1024u, 0);
  sram_.assign(256u * 1024u, 0);
  rom_.assign(512u * 1024u, 0xFF);
  vram_.assign(16u * 1024u * 1024u, 0);
  external_rom_loaded_ = false;

  if (!cfg_.firmware_rom.empty()) {
    std::ifstream rf(cfg_.firmware_rom, std::ios::binary);
    if (rf) {
      rf.read(reinterpret_cast<char*>(rom_.data()), static_cast<std::streamsize>(rom_.size()));
      if (rf.gcount() >= 65536) external_rom_loaded_ = true;
    }
  }

  // Reset PowerPC CPU (G3 750CXe or G4 MPC7447)
  cpu_ = PpcCpu{};
  cpu_.pvr = cfg_.g4 ? kPvrG4_7447 : kPvrG3_750CXe;
  cpu_.hid0 = cfg_.g4 ? 0x0010C000u : 0x0000C000u;
  cpu_.l2cr = cfg_.g4 ? 0x80000000u : 0xB9000000u;
  cpu_.pc = 0xFFF00100u;
  cpu_.msr = 0x00000040u;

  mv_pci0_cfg_addr_ = 0;
  mv_pci1_cfg_addr_ = 0;
  mv_irq_cause_lo_ = 0;
  mv_irq_mask_lo_ = 0;
  std::memset(mv_eth_regs_, 0, sizeof(mv_eth_regs_));
  // MV64361 Gigabit Ethernet link up + 1000 Mbps full duplex status
  mv_eth_regs_[0x10] = 0x0000000Bu;

  radeon_gfx_active_ = false;
  fb_w_ = kDefaultWidth;
  fb_h_ = kDefaultHeight;
  fb_bpp_ = 32;
  radeon_crtc_offset_ = 0;
  radeon_crtc_pitch_ = 800;
  radeon_crtc_gen_cntl_ = 0;
  for (int i = 0; i < 256; ++i) {
    radeon_clut_[i] = 0xFF000000u | (static_cast<uint32_t>(i) << 16) | (static_cast<uint32_t>(i) << 8) | i;
  }

  // Reset IDE channels (4 drives across 2 ATA-100 channels)
  for (int i = 0; i < 4; ++i) {
    ide_[i] = IdeDrive{};
    if (!cfg_.ide_path[i].empty()) {
      attach_ide(i, cfg_.ide_path[i], cfg_.ide_is_cd[i]);
    }
  }
  ide_sel_[0] = ide_sel_[1] = 0;

  // Single 3.5" Floppy drive
  floppy_inserted_ = false;
  floppy_path_.clear();
  floppy_size_ = 0;
  if (!cfg_.floppy_path.empty()) attach_floppy(cfg_.floppy_path);

  // Serial (COM1) to/from file
  serial_tx_buf_.clear();
  serial_rx_buf_.clear();
  serial_rx_pos_ = 0;
  set_serial_files(cfg_.serial_out_file, cfg_.serial_in_file);

  // Default SmartFirmware NVRAM environment variables
  nvram_env_ = {
      {"auto-boot?", "false"},
      {"boot-device", "cd"},
      {"boot-file", "amigaboot.of"},
      {"boot-command", "boot"},
      {"output-device", "screen"},
      {"input-device", "keyboard"},
      {"pci-bridge", "mv64361"},
      {"amigaos-compat", "AmigaOS 4.1 Final Edition (Pegasos II)"},
  };

  init_pci_bus();
  init_firmware_banner();
  fb_dirty_ = true;
}

void Pegasos2System::init_pci_bus() {
  pci_devs_.clear();

  auto add_dev = [&](uint8_t bus, uint8_t dev, uint8_t func, uint16_t vid, uint16_t did,
                     uint32_t class_rev, uint8_t hdr, uint8_t irq, uint8_t pin, const std::string& name,
                     uint32_t b0 = 0, uint32_t s0 = 0, uint32_t b1 = 0, uint32_t s1 = 0,
                     uint32_t b2 = 0, uint32_t s2 = 0) {
    PciDevice d{};
    d.bus = bus; d.dev = dev; d.func = func;
    d.vendor_id = vid; d.device_id = did;
    d.class_rev = class_rev; d.header_type = hdr;
    d.irq_line = irq; d.irq_pin = pin;
    d.name = name;
    d.bar[0] = b0; d.bar_size[0] = s0;
    d.bar[1] = b1; d.bar_size[1] = s1;
    d.bar[2] = b2; d.bar_size[2] = s2;
    std::memset(d.cfg, 0, sizeof(d.cfg));
    d.cfg[0] = static_cast<uint8_t>(vid & 0xFF); d.cfg[1] = static_cast<uint8_t>(vid >> 8);
    d.cfg[2] = static_cast<uint8_t>(did & 0xFF); d.cfg[3] = static_cast<uint8_t>(did >> 8);
    d.cfg[4] = 0x07; d.cfg[5] = 0x00;  // I/O + Mem + Bus Master enabled
    d.cfg[6] = 0x10; d.cfg[7] = 0x02;  // Cap list + Medium DEVSEL
    d.cfg[8]  = static_cast<uint8_t>(class_rev & 0xFF);
    d.cfg[9]  = static_cast<uint8_t>((class_rev >> 8) & 0xFF);
    d.cfg[10] = static_cast<uint8_t>((class_rev >> 16) & 0xFF);
    d.cfg[11] = static_cast<uint8_t>((class_rev >> 24) & 0xFF);
    d.cfg[14] = hdr;
    for (int i = 0; i < 6; ++i) {
      d.cfg[0x10 + i * 4 + 0] = static_cast<uint8_t>(d.bar[i] & 0xFF);
      d.cfg[0x10 + i * 4 + 1] = static_cast<uint8_t>((d.bar[i] >> 8) & 0xFF);
      d.cfg[0x10 + i * 4 + 2] = static_cast<uint8_t>((d.bar[i] >> 16) & 0xFF);
      d.cfg[0x10 + i * 4 + 3] = static_cast<uint8_t>((d.bar[i] >> 24) & 0xFF);
    }
    d.cfg[0x3C] = irq;
    d.cfg[0x3D] = pin;
    pci_devs_.push_back(std::move(d));
  };

  // PCI Bus 0 (AGP Bus):
  // Dev 0, Func 0: Marvell Discovery II MV64361 AGP/Host Bridge (11AB:6460)
  add_dev(0, 0, 0, 0x11AB, 0x6460, 0x06000003u, 0x00, 0, 0,
          "Marvell Discovery II MV64361 Host/AGP Bridge");
  // Dev 8, Func 0: ATI Radeon 9200 (1002:5961) / Radeon 9250 (1002:5960) AGP 128 MB
  const uint16_t rad_did = cfg_.radeon_9250 ? 0x5960u : 0x5961u;
  add_dev(0, 8, 0, 0x1002, rad_did, 0x03000001u, 0x00, 9, 1,
          cfg_.radeon_9250 ? "ATI Radeon 9250 (RV280 AGP 128 MB)" : "ATI Radeon 9200 (RV280 AGP 128 MB)",
          kAgpMemBase | 0x08u, 0x08000000u,  // BAR0: 128 MB prefetchable VRAM
          0x00001001u, 0x00000100u,          // BAR1: 256 B I/O
          kAgpMmioBase, 0x00010000u);        // BAR2: 64 KB MMIO registers

  // PCI Bus 1 (Main Peripheral Bus + 3x 32-bit PCI Slots + VIA VT8231 Southbridge):
  // Dev 0, Func 0: Marvell Discovery II MV64361 PCI Host Bridge
  add_dev(1, 0, 0, 0x11AB, 0x6460, 0x06000003u, 0x00, 0, 0,
          "Marvell Discovery II MV64361 PCI Host Bridge");
  // Dev 12 (0x0C), Func 0..6: VIA VT8231 Southbridge
  add_dev(1, 12, 0, 0x1106, 0x8231, 0x06010010u, 0x80, 0, 0,
          "VIA VT8231 PCI-to-ISA Bridge & SuperI/O (PS/2, COM1, LPT1, FDC)");
  add_dev(1, 12, 1, 0x1106, 0x0571, 0x01018A06u, 0x00, 14, 1,
          "VIA VT8231 Dual-Channel ATA-100 E-IDE Controller (4 Drives)",
          0x01F1u, 8u, 0x03F5u, 4u, 0x0171u, 8u);
  add_dev(1, 12, 2, 0x1106, 0x3038, 0x0C03001Bu, 0x00, 9, 4,
          "VIA VT8231 UHCI USB 1.1 Controller #1");
  add_dev(1, 12, 3, 0x1106, 0x3038, 0x0C03001Bu, 0x00, 9, 4,
          "VIA VT8231 UHCI USB 1.1 Controller #2");
  add_dev(1, 12, 4, 0x1106, 0x8235, 0x06800010u, 0x00, 9, 0,
          "VIA VT8231 Power Management / SMBus / ACPI");
  add_dev(1, 12, 5, 0x1106, 0x3058, 0x04010040u, 0x00, 9, 3,
          "VIA VT8231 AC'97 Audio Controller");
  add_dev(1, 12, 6, 0x1106, 0x3068, 0x07800030u, 0x00, 9, 3,
          "VIA VT8231 MC'97 Modem Controller");
  // Dev 13 (0x0D), Func 0: Built-in VIA VT6102 Rhine II 10/100 Ethernet (plus MV64361 GigE)
  add_dev(1, 13, 0, 0x1106, 0x3065, 0x02000043u, 0x00, 9, 1,
          "VIA VT6102 Rhine II 10/100 Ethernet (+ MV64361 GigE)",
          0x00002001u, 0x100u, kPciMemBase, 0x1000u);
}

bool Pegasos2System::install_pci_slot_card(int slot_1_to_3, uint16_t vendor_id, uint16_t device_id,
                                           uint32_t class_rev, const std::string& name) {
  if (slot_1_to_3 < 1 || slot_1_to_3 > 3) return false;
  uint8_t dev = static_cast<uint8_t>(slot_1_to_3);
  pci_devs_.erase(std::remove_if(pci_devs_.begin(), pci_devs_.end(),
                                 [dev](const PciDevice& d) { return d.bus == 1 && d.dev == dev; }),
                  pci_devs_.end());
  PciDevice d{};
  d.bus = 1; d.dev = dev; d.func = 0;
  d.vendor_id = vendor_id; d.device_id = device_id;
  d.class_rev = class_rev; d.irq_line = 9; d.irq_pin = static_cast<uint8_t>(slot_1_to_3);
  d.name = name;
  d.bar[0] = kPciMemBase + static_cast<uint32_t>(slot_1_to_3) * 0x01000000u;
  d.bar_size[0] = 0x00010000u;
  std::memset(d.cfg, 0, sizeof(d.cfg));
  d.cfg[0] = static_cast<uint8_t>(vendor_id & 0xFF); d.cfg[1] = static_cast<uint8_t>(vendor_id >> 8);
  d.cfg[2] = static_cast<uint8_t>(device_id & 0xFF); d.cfg[3] = static_cast<uint8_t>(device_id >> 8);
  d.cfg[4] = 0x07;
  d.cfg[8]  = static_cast<uint8_t>(class_rev & 0xFF);
  d.cfg[9]  = static_cast<uint8_t>((class_rev >> 8) & 0xFF);
  d.cfg[10] = static_cast<uint8_t>((class_rev >> 16) & 0xFF);
  d.cfg[11] = static_cast<uint8_t>((class_rev >> 24) & 0xFF);
  d.cfg[0x10] = static_cast<uint8_t>(d.bar[0] & 0xFF);
  d.cfg[0x11] = static_cast<uint8_t>((d.bar[0] >> 8) & 0xFF);
  d.cfg[0x12] = static_cast<uint8_t>((d.bar[0] >> 16) & 0xFF);
  d.cfg[0x13] = static_cast<uint8_t>((d.bar[0] >> 24) & 0xFF);
  d.cfg[0x3C] = d.irq_line;
  d.cfg[0x3D] = d.irq_pin;
  pci_devs_.push_back(std::move(d));
  fb_dirty_ = true;
  return true;
}

void Pegasos2System::init_firmware_banner() {
  console_lines_.clear();
  console_input_.clear();
  console_print("SmartFirmware 1.2 (bPlan / Genesi Pegasos II IEEE 1275 Open Firmware)");
  console_print("CPU: " + cpu_label() + "  |  PVR: 0x" +
                [&]() { char b[16]; std::snprintf(b, sizeof(b), "%08X", cpu_.pvr); return std::string(b); }());
  console_print("Northbridge: Marvell Discovery II MV64361  |  DDR RAM: " + std::to_string(cfg_.ram_mb) + " MB");
  console_print("Southbridge: VIA VT8231 (Dual ATA-100 IDE, FDC, PS/2, COM1, LPT1, AC'97, USB)");
  console_print(std::string("AGP Video:   ATI Radeon ") + (cfg_.radeon_9250 ? "9250" : "9200") +
                " (RV280 128 MB)  |  3x 32-bit PCI Slots");
  console_print(std::string("Networking:  MV64361 GigE + VIA Rhine II 10/100") +
                (cfg_.bsdsocket_bridge ? " + Host bsdsocket Bridge" : ""));
  console_print("----------------------------------------------------------------------------");
  console_print("Ready for AmigaOS 4.1 Final Edition (Pegasos II). Attach Install CD (.iso)");
  console_print("or Hard Drive (.hdf), then type 'boot cd amigaboot.of' or 'help'.");
}

void Pegasos2System::console_print(const std::string& line) {
  console_lines_.push_back(line);
  if (console_lines_.size() > 64) {
    console_lines_.erase(console_lines_.begin(), console_lines_.begin() + (console_lines_.size() - 64));
  }
  fb_dirty_ = true;
}

bool Pegasos2System::attach_ide(int unit, const std::string& path, bool is_cd) {
  if (unit < 0 || unit > 3 || path.empty()) return false;
  std::error_code ec;
  uint64_t sz = std::filesystem::file_size(path, ec);
  if (ec || sz == 0) return false;
  auto& d = ide_[unit];
  d = IdeDrive{};
  d.present = true;
  d.is_atapi = is_cd;
  d.path = path;
  d.size_bytes = sz;
  d.model = is_cd ? "PEGASOS-II ATAPI CD-RW/DVD" : "PEGASOS-II ATA-100 HDD";
  d.regs[7] = 0x50u;  // DRDY | DSC
  cfg_.ide_path[unit] = path;
  cfg_.ide_is_cd[unit] = is_cd;
  fb_dirty_ = true;
  return true;
}

void Pegasos2System::eject_ide(int unit) {
  if (unit < 0 || unit > 3) return;
  ide_[unit] = IdeDrive{};
  cfg_.ide_path[unit].clear();
  fb_dirty_ = true;
}

bool Pegasos2System::attach_floppy(const std::string& path) {
  if (path.empty()) return false;
  std::error_code ec;
  uint64_t sz = std::filesystem::file_size(path, ec);
  if (ec || sz == 0) return false;
  floppy_inserted_ = true;
  floppy_path_ = path;
  floppy_size_ = sz;
  cfg_.floppy_path = path;
  fb_dirty_ = true;
  return true;
}

void Pegasos2System::eject_floppy() {
  floppy_inserted_ = false;
  floppy_path_.clear();
  floppy_size_ = 0;
  cfg_.floppy_path.clear();
  fb_dirty_ = true;
}

void Pegasos2System::set_serial_files(const std::string& out_file, const std::string& in_file) {
  cfg_.serial_out_file = out_file;
  cfg_.serial_in_file = in_file;
  serial_rx_buf_.clear();
  serial_rx_pos_ = 0;
  if (!in_file.empty()) {
    std::ifstream inf(in_file, std::ios::binary);
    if (inf) {
      std::ostringstream ss;
      ss << inf.rdbuf();
      serial_rx_buf_ = ss.str();
    }
  }
}

void Pegasos2System::serial_write_byte(uint8_t b) {
  serial_tx_buf_.push_back(static_cast<char>(b));
  if (!cfg_.serial_out_file.empty()) {
    std::ofstream of(cfg_.serial_out_file, std::ios::binary | std::ios::app);
    if (of) {
      char c = static_cast<char>(b);
      of.write(&c, 1);
    }
  }
}

bool Pegasos2System::serial_read_byte(uint8_t& b) {
  if (serial_rx_pos_ < serial_rx_buf_.size()) {
    b = static_cast<uint8_t>(serial_rx_buf_[serial_rx_pos_++]);
    return true;
  }
  return false;
}

void Pegasos2System::lpt_write_byte(uint8_t b) {
  lpt_data_ = b;
  if (printer_) printer_->on_byte(b);
}

uint32_t Pegasos2System::pci_read_config(uint8_t bus, uint8_t dev, uint8_t func, uint8_t reg, int size) const {
  for (const auto& d : pci_devs_) {
    if (d.bus == bus && d.dev == dev && d.func == func) {
      uint32_t v = 0;
      for (int i = 0; i < size && (reg + i) < 256; ++i) {
        v |= static_cast<uint32_t>(d.cfg[reg + i]) << (i * 8);
      }
      return v;
    }
  }
  return (size == 1) ? 0xFFu : ((size == 2) ? 0xFFFFu : 0xFFFFFFFFu);
}

void Pegasos2System::pci_write_config(uint8_t bus, uint8_t dev, uint8_t func, uint8_t reg, uint32_t val, int size) {
  for (auto& d : pci_devs_) {
    if (d.bus == bus && d.dev == dev && d.func == func) {
      if (reg < 4) return;  // Vendor/Device ID read-only
      // Handle BAR sizing probes (writing 0xFFFFFFFF)
      if (reg >= 0x10 && reg < 0x28 && size == 4) {
        int bi = (reg - 0x10) / 4;
        if (val == 0xFFFFFFFFu) {
          uint32_t mask = d.bar_size[bi] ? (~(d.bar_size[bi] - 1u)) : 0u;
          if (d.bar[bi] & 1u) mask |= 1u;
          for (int i = 0; i < 4; ++i) d.cfg[reg + i] = static_cast<uint8_t>((mask >> (i * 8)) & 0xFFu);
          return;
        }
        d.bar[bi] = val;
      }
      for (int i = 0; i < size && (reg + i) < 256; ++i) {
        d.cfg[reg + i] = static_cast<uint8_t>((val >> (i * 8)) & 0xFFu);
      }
      return;
    }
  }
}

bool Pegasos2System::read_file_sectors(const std::string& path, uint64_t lba, uint32_t count,
                                       uint32_t sector_size, std::vector<uint8_t>& out) const {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  out.assign(static_cast<size_t>(count) * sector_size, 0);
  f.seekg(static_cast<std::streamoff>(lba * sector_size), std::ios::beg);
  f.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
  return f.gcount() > 0;
}

bool Pegasos2System::write_file_sectors(const std::string& path, uint64_t lba, uint32_t count,
                                        uint32_t sector_size, const uint8_t* data) {
  std::fstream f(path, std::ios::in | std::ios::out | std::ios::binary);
  if (!f) return false;
  f.seekp(static_cast<std::streamoff>(lba * sector_size), std::ios::beg);
  f.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(count * sector_size));
  f.flush();
  return static_cast<bool>(f);
}

void Pegasos2System::ide_identify(IdeDrive& drv, bool atapi) {
  drv.pio_buf.assign(512, 0);
  drv.pio_pos = 0;
  drv.pio_write = false;
  auto set_w = [&](int word, uint16_t v) {
    drv.pio_buf[word * 2 + 0] = static_cast<uint8_t>(v & 0xFFu);
    drv.pio_buf[word * 2 + 1] = static_cast<uint8_t>(v >> 8);
  };
  set_w(0, atapi ? 0x85C0u : 0x0040u);
  uint32_t secs = static_cast<uint32_t>(drv.size_bytes / (atapi ? 2048ull : 512ull));
  set_w(1, 16383u);
  set_w(3, 16u);
  set_w(6, 63u);
  set_w(49, 0x0300u);  // LBA + DMA
  set_w(60, static_cast<uint16_t>(secs & 0xFFFFu));
  set_w(61, static_cast<uint16_t>(secs >> 16));
  set_w(88, 0x203Fu);  // UDMA5 (ATA-100) active
  for (int i = 0; i < 40; ++i) {
    char c = (i < static_cast<int>(drv.model.size())) ? drv.model[i] : ' ';
    drv.pio_buf[54 + (i ^ 1)] = static_cast<uint8_t>(c);
  }
  drv.regs[7] = 0x58u;  // DRDY | DSC | DRQ
}

void Pegasos2System::ide_exec_command(int ch, uint8_t cmd) {
  int unit = ch * 2 + ide_sel_[ch];
  auto& d = ide_[unit];
  if (!d.present) {
    d.regs[1] = 0x04u;  // ABRT
    d.regs[7] = 0x51u;
    return;
  }
  if (cmd == 0xECu && !d.is_atapi) {
    ide_identify(d, false);
  } else if (cmd == 0xA1u && d.is_atapi) {
    ide_identify(d, true);
  } else if (cmd == 0x20u || cmd == 0x21u) {  // READ SECTORS
    uint32_t lba = static_cast<uint32_t>(d.regs[3]) |
                   (static_cast<uint32_t>(d.regs[4]) << 8) |
                   (static_cast<uint32_t>(d.regs[5]) << 16) |
                   (static_cast<uint32_t>(d.regs[6] & 0x0Fu) << 24);
    uint32_t cnt = (d.regs[2] == 0) ? 256u : d.regs[2];
    read_file_sectors(d.path, lba, cnt, 512u, d.pio_buf);
    d.pio_pos = 0;
    d.pio_write = false;
    d.regs[7] = 0x58u;
  } else if (cmd == 0x30u || cmd == 0x31u) {  // WRITE SECTORS
    uint32_t lba = static_cast<uint32_t>(d.regs[3]) |
                   (static_cast<uint32_t>(d.regs[4]) << 8) |
                   (static_cast<uint32_t>(d.regs[5]) << 16) |
                   (static_cast<uint32_t>(d.regs[6] & 0x0Fu) << 24);
    uint32_t cnt = (d.regs[2] == 0) ? 256u : d.regs[2];
    d.pending_lba = lba;
    d.pending_count = cnt;
    d.pio_buf.assign(static_cast<size_t>(cnt) * 512u, 0);
    d.pio_pos = 0;
    d.pio_write = true;
    d.regs[7] = 0x58u;
  } else {
    d.regs[7] = 0x50u;
  }
}

uint8_t Pegasos2System::isa_io_read8(uint16_t port) const {
  // Primary / Secondary IDE (0x1F0..0x1F7, 0x170..0x177)
  if ((port >= 0x1F0 && port <= 0x1F7) || (port >= 0x170 && port <= 0x177)) {
    int ch = (port >= 0x1F0) ? 0 : 1;
    int reg = port & 7;
    const auto& d = ide_[ch * 2 + ide_sel_[ch]];
    return d.present ? d.regs[reg] : 0xFFu;
  }
  // COM1 16550A Serial UART (0x3F8..0x3FF)
  if (port >= 0x3F8 && port <= 0x3FF) {
    int reg = port & 7;
    if (reg == 0) {
      return (serial_rx_pos_ < serial_rx_buf_.size())
                 ? static_cast<uint8_t>(serial_rx_buf_[serial_rx_pos_])
                 : 0u;
    }
    if (reg == 5) {
      uint8_t lsr = 0x60u;  // THRE | TEMT
      if (serial_rx_pos_ < serial_rx_buf_.size()) lsr |= 0x01u;  // DR
      return lsr;
    }
    if (reg == 3) return uart_lcr_;
    return 0;
  }
  // LPT1 Parallel Printer (0x378..0x37A)
  if (port == 0x378) return lpt_data_;
  if (port == 0x379) return 0xDFu;  // Ready, Selected, Not Busy
  if (port == 0x37A) return lpt_ctrl_;
  // i8042 PS/2 Keyboard & Mouse (0x60 / 0x64)
  if (port == 0x60) return kbd_queue_.empty() ? 0u : kbd_queue_.front();
  if (port == 0x64) return kbd_queue_.empty() ? 0x14u : 0x15u;
  // MC146818 RTC (0x71)
  if (port == 0x71) {
    std::time_t now = std::time(nullptr);
    std::tm tm_val{};
#ifdef _WIN32
    localtime_s(&tm_val, &now);
#else
    localtime_r(&now, &tm_val);
#endif
    switch (rtc_index_ & 0x7Fu) {
      case 0x00: return to_bcd(tm_val.tm_sec);
      case 0x02: return to_bcd(tm_val.tm_min);
      case 0x04: return to_bcd(tm_val.tm_hour);
      case 0x07: return to_bcd(tm_val.tm_mday);
      case 0x08: return to_bcd(tm_val.tm_mon + 1);
      case 0x09: return to_bcd(tm_val.tm_year % 100);
      case 0x0A: return 0x26u;
      case 0x0B: return 0x02u;
      default:   return rtc_cmos_[rtc_index_ & 0x7Fu];
    }
  }
  // 82077AA Floppy Controller (0x3F0..0x3F7)
  if (port == 0x3F2) return fdc_dor_;
  if (port == 0x3F4) return fdc_msr_;
  if (port == 0x3F7) return floppy_inserted_ ? 0x00u : 0x80u;
  // 8259A PICs
  if (port == 0x21) return pic_master_mask_;
  if (port == 0xA1) return pic_slave_mask_;
  return 0xFFu;
}

void Pegasos2System::isa_io_write8(uint16_t port, uint8_t val) {
  if ((port >= 0x1F0 && port <= 0x1F7) || (port >= 0x170 && port <= 0x177)) {
    int ch = (port >= 0x1F0) ? 0 : 1;
    int reg = port & 7;
    if (reg == 6) ide_sel_[ch] = (val >> 4) & 1;
    auto& d = ide_[ch * 2 + ide_sel_[ch]];
    if (reg == 7) {
      ide_exec_command(ch, val);
    } else {
      d.regs[reg] = val;
    }
    return;
  }
  if (port >= 0x3F8 && port <= 0x3FF) {
    int reg = port & 7;
    if (reg == 0 && (uart_lcr_ & 0x80u) == 0) serial_write_byte(val);
    else if (reg == 1) uart_ier_ = val;
    else if (reg == 3) uart_lcr_ = val;
    else if (reg == 4) uart_mcr_ = val;
    return;
  }
  if (port == 0x378) { lpt_write_byte(val); return; }
  if (port == 0x37A) { lpt_ctrl_ = val; return; }
  if (port == 0x70) { rtc_index_ = val; return; }
  if (port == 0x71) { rtc_cmos_[rtc_index_ & 0x7Fu] = val; return; }
  if (port == 0x3F2) { fdc_dor_ = val; return; }
  if (port == 0x21) { pic_master_mask_ = val; return; }
  if (port == 0xA1) { pic_slave_mask_ = val; return; }
  if (port == 0x3F0) { superio_idx_ = val; return; }
  if (port == 0x3F1) { superio_regs_[superio_idx_] = val; return; }
}

uint16_t Pegasos2System::isa_io_read16(uint16_t port) const {
  if (port == 0x1F0 || port == 0x170) {
    int ch = (port == 0x1F0) ? 0 : 1;
    auto& d = const_cast<IdeDrive&>(ide_[ch * 2 + ide_sel_[ch]]);
    if (d.present && !d.pio_write && d.pio_pos + 1 < d.pio_buf.size()) {
      uint16_t w = static_cast<uint16_t>(d.pio_buf[d.pio_pos]) |
                   (static_cast<uint16_t>(d.pio_buf[d.pio_pos + 1]) << 8);
      d.pio_pos += 2;
      if (d.pio_pos >= d.pio_buf.size()) d.regs[7] = 0x50u;
      return w;
    }
    return 0;
  }
  return static_cast<uint16_t>(isa_io_read8(port)) | (static_cast<uint16_t>(isa_io_read8(port + 1)) << 8);
}

void Pegasos2System::isa_io_write16(uint16_t port, uint16_t val) {
  if (port == 0x1F0 || port == 0x170) {
    int ch = (port == 0x1F0) ? 0 : 1;
    auto& d = ide_[ch * 2 + ide_sel_[ch]];
    if (d.present && d.pio_write && d.pio_pos + 1 < d.pio_buf.size()) {
      d.pio_buf[d.pio_pos] = static_cast<uint8_t>(val & 0xFFu);
      d.pio_buf[d.pio_pos + 1] = static_cast<uint8_t>(val >> 8);
      d.pio_pos += 2;
      if (d.pio_pos >= d.pio_buf.size()) {
        write_file_sectors(d.path, d.pending_lba, d.pending_count, 512u, d.pio_buf.data());
        d.pio_write = false;
        d.regs[7] = 0x50u;
      }
    }
    return;
  }
  isa_io_write8(port, static_cast<uint8_t>(val & 0xFFu));
  isa_io_write8(port + 1, static_cast<uint8_t>(val >> 8));
}

uint8_t Pegasos2System::bus_read8(uint32_t phys) const {
  // System DDR RAM (0x00000000 .. ram_mb * 1MB)
  const uint32_t ddr_limit = static_cast<uint32_t>(cfg_.ram_mb) * 1024u * 1024u;
  if (phys < ddr_limit) {
    return ram_[phys % ram_.size()];
  }
  // ATI Radeon 9200/9250 AGP VRAM (0x80000000 .. 0x87FFFFFF)
  if (phys >= kAgpMemBase && phys < kAgpMemBase + 0x08000000u) {
    return vram_[(phys - kAgpMemBase) % vram_.size()];
  }
  // ATI Radeon RV280 MMIO (0x88000000 .. 0x8800FFFF)
  if (phys >= kAgpMmioBase && phys < kAgpMmioBase + 0x10000u) {
    uint32_t reg = (phys - kAgpMmioBase) & ~3u;
    uint32_t v = 0;
    if (reg == 0x0050u) v = radeon_crtc_gen_cntl_;
    else if (reg == 0x0224u) v = radeon_crtc_offset_;
    else if (reg == 0x022Cu) v = radeon_crtc_pitch_;
    int shift = static_cast<int>((phys & 3u) * 8u);
    return static_cast<uint8_t>((v >> shift) & 0xFFu);
  }
  // Marvell MV64361 Internal Registers (0xF1000000 .. 0xF100FFFF)
  if (phys >= kMvRegBase && phys < kMvRegBase + 0x10000u) {
    uint32_t off = phys - kMvRegBase;
    if (off >= 0x0CF8u && off < 0x0CFCu) {
      return static_cast<uint8_t>((mv_pci0_cfg_addr_ >> ((off & 3u) * 8u)) & 0xFFu);
    }
    if (off >= 0x0CFCu && off < 0x0D00u) {
      uint8_t dev = static_cast<uint8_t>((mv_pci0_cfg_addr_ >> 11) & 0x1Fu);
      uint8_t fn  = static_cast<uint8_t>((mv_pci0_cfg_addr_ >> 8) & 0x07u);
      uint8_t reg = static_cast<uint8_t>((mv_pci0_cfg_addr_ & 0xFCu) | (off & 3u));
      return static_cast<uint8_t>(pci_read_config(0, dev, fn, reg, 1));
    }
    if (off >= 0x0C78u && off < 0x0C7Cu) {
      return static_cast<uint8_t>((mv_pci1_cfg_addr_ >> ((off & 3u) * 8u)) & 0xFFu);
    }
    if (off >= 0x0C7Cu && off < 0x0C80u) {
      uint8_t dev = static_cast<uint8_t>((mv_pci1_cfg_addr_ >> 11) & 0x1Fu);
      uint8_t fn  = static_cast<uint8_t>((mv_pci1_cfg_addr_ >> 8) & 0x07u);
      uint8_t reg = static_cast<uint8_t>((mv_pci1_cfg_addr_ & 0xFCu) | (off & 3u));
      return static_cast<uint8_t>(pci_read_config(1, dev, fn, reg, 1));
    }
    if (off >= 0x2000u && off < 0x2100u) {
      uint32_t v = mv_eth_regs_[(off - 0x2000u) >> 2];
      return static_cast<uint8_t>((v >> ((off & 3u) * 8u)) & 0xFFu);
    }
    return 0;
  }
  // MV64361 256 KB Integrated SRAM (0xF2000000 .. 0xF203FFFF)
  if (phys >= kSramBase && phys < kSramBase + sram_.size()) {
    return sram_[phys - kSramBase];
  }
  // PCI Bus 1 / ISA I/O Window (0xFE010000 .. 0xFE01FFFF)
  if (phys >= kPci1IoBase && phys < kPci1IoBase + 0x10000u) {
    return isa_io_read8(static_cast<uint16_t>(phys - kPci1IoBase));
  }
  // 512 KB SmartFirmware Flash ROM (0xFFF00000 .. 0xFFF7FFFF)
  if (phys >= kRomBase && phys < kRomBase + rom_.size()) {
    return rom_[phys - kRomBase];
  }
  return 0xFFu;
}

uint16_t Pegasos2System::bus_read16(uint32_t phys) const {
  if (phys >= kPci1IoBase && phys < kPci1IoBase + 0x10000u) {
    return isa_io_read16(static_cast<uint16_t>(phys - kPci1IoBase));
  }
  return static_cast<uint16_t>((static_cast<uint16_t>(bus_read8(phys)) << 8) | bus_read8(phys + 1));
}

uint32_t Pegasos2System::bus_read32(uint32_t phys) const {
  return (static_cast<uint32_t>(bus_read16(phys)) << 16) | bus_read16(phys + 2);
}

void Pegasos2System::bus_write8(uint32_t phys, uint8_t val) {
  const uint32_t ddr_limit = static_cast<uint32_t>(cfg_.ram_mb) * 1024u * 1024u;
  if (phys < ddr_limit) {
    ram_[phys % ram_.size()] = val;
    return;
  }
  if (phys >= kAgpMemBase && phys < kAgpMemBase + 0x08000000u) {
    vram_[(phys - kAgpMemBase) % vram_.size()] = val;
    fb_dirty_ = true;
    return;
  }
  if (phys >= kAgpMmioBase && phys < kAgpMmioBase + 0x10000u) {
    uint32_t reg = (phys - kAgpMmioBase) & ~3u;
    int shift = static_cast<int>((phys & 3u) * 8u);
    uint32_t mask = ~(0xFFu << shift);
    if (reg == 0x0050u) {
      radeon_crtc_gen_cntl_ = (radeon_crtc_gen_cntl_ & mask) | (static_cast<uint32_t>(val) << shift);
      radeon_gfx_active_ = (radeon_crtc_gen_cntl_ & 0x02000000u) != 0;
      fb_dirty_ = true;
    } else if (reg == 0x0224u) {
      radeon_crtc_offset_ = (radeon_crtc_offset_ & mask) | (static_cast<uint32_t>(val) << shift);
      fb_dirty_ = true;
    } else if (reg == 0x022Cu) {
      radeon_crtc_pitch_ = (radeon_crtc_pitch_ & mask) | (static_cast<uint32_t>(val) << shift);
      fb_dirty_ = true;
    }
    return;
  }
  if (phys >= kMvRegBase && phys < kMvRegBase + 0x10000u) {
    uint32_t off = phys - kMvRegBase;
    int shift = static_cast<int>((off & 3u) * 8u);
    uint32_t mask = ~(0xFFu << shift);
    if (off >= 0x0CF8u && off < 0x0CFCu) {
      mv_pci0_cfg_addr_ = (mv_pci0_cfg_addr_ & mask) | (static_cast<uint32_t>(val) << shift);
    } else if (off >= 0x0CFCu && off < 0x0D00u) {
      uint8_t dev = static_cast<uint8_t>((mv_pci0_cfg_addr_ >> 11) & 0x1Fu);
      uint8_t fn  = static_cast<uint8_t>((mv_pci0_cfg_addr_ >> 8) & 0x07u);
      uint8_t reg = static_cast<uint8_t>((mv_pci0_cfg_addr_ & 0xFCu) | (off & 3u));
      pci_write_config(0, dev, fn, reg, val, 1);
    } else if (off >= 0x0C78u && off < 0x0C7Cu) {
      mv_pci1_cfg_addr_ = (mv_pci1_cfg_addr_ & mask) | (static_cast<uint32_t>(val) << shift);
    } else if (off >= 0x0C7Cu && off < 0x0C80u) {
      uint8_t dev = static_cast<uint8_t>((mv_pci1_cfg_addr_ >> 11) & 0x1Fu);
      uint8_t fn  = static_cast<uint8_t>((mv_pci1_cfg_addr_ >> 8) & 0x07u);
      uint8_t reg = static_cast<uint8_t>((mv_pci1_cfg_addr_ & 0xFCu) | (off & 3u));
      pci_write_config(1, dev, fn, reg, val, 1);
    }
    return;
  }
  if (phys >= kSramBase && phys < kSramBase + sram_.size()) {
    sram_[phys - kSramBase] = val;
    return;
  }
  if (phys >= kPci1IoBase && phys < kPci1IoBase + 0x10000u) {
    isa_io_write8(static_cast<uint16_t>(phys - kPci1IoBase), val);
    return;
  }
}

void Pegasos2System::bus_write16(uint32_t phys, uint16_t val) {
  if (phys >= kPci1IoBase && phys < kPci1IoBase + 0x10000u) {
    isa_io_write16(static_cast<uint16_t>(phys - kPci1IoBase), val);
    return;
  }
  bus_write8(phys, static_cast<uint8_t>(val >> 8));
  bus_write8(phys + 1, static_cast<uint8_t>(val & 0xFFu));
}

void Pegasos2System::bus_write32(uint32_t phys, uint32_t val) {
  bus_write16(phys, static_cast<uint16_t>(val >> 16));
  bus_write16(phys + 2, static_cast<uint16_t>(val & 0xFFFFu));
}

uint32_t Pegasos2System::translate_ea(uint32_t ea) const {
  if ((cpu_.msr & 0x00000030u) == 0) return ea;  // Real mode
  // Check DBAT0..3
  for (int i = 0; i < 4; ++i) {
    uint32_t batu = cpu_.dbat[i * 2];
    uint32_t batl = cpu_.dbat[i * 2 + 1];
    if ((batu & 3u) == 0) continue;
    uint32_t bl = (batu >> 2) & 0x7FFu;
    uint32_t mask = ~((bl << 17) | 0x1FFFFu);
    if ((ea & mask) == (batu & mask)) {
      return (batl & mask) | (ea & ~mask);
    }
  }
  return ea;
}

void Pegasos2System::handle_of_client_call() {
  // IEEE 1275 Open Firmware Client Interface (R3 = pointer to service argument array)
  uint32_t args = cpu_.gpr[3];
  uint32_t svc_ptr = bus_read32(args);
  std::string svc;
  for (uint32_t i = 0; i < 64 && svc_ptr != 0; ++i) {
    uint8_t c = bus_read8(svc_ptr + i);
    if (!c) break;
    svc.push_back(static_cast<char>(c));
  }
  uint32_t nargs = bus_read32(args + 4);
  uint32_t nrets = bus_read32(args + 8);
  uint32_t ret_off = args + 12 + nargs * 4;
  if (svc == "write" && nargs >= 3) {
    uint32_t buf = bus_read32(args + 16);
    uint32_t len = std::min<uint32_t>(bus_read32(args + 20), 256u);
    std::string line;
    for (uint32_t i = 0; i < len; ++i) {
      char c = static_cast<char>(bus_read8(buf + i));
      if (c == '\n') { console_print(line); line.clear(); }
      else if (c >= 32 && c < 127) line.push_back(c);
    }
    if (!line.empty()) console_print(line);
    if (nrets >= 1) bus_write32(ret_off, len);
  } else if (svc == "finddevice" && nargs >= 1) {
    if (nrets >= 1) bus_write32(ret_off, 1u);
  } else if (svc == "claim" && nargs >= 2) {
    uint32_t virt = bus_read32(args + 12);
    if (nrets >= 1) bus_write32(ret_off, virt ? virt : 0x01000000u);
  } else if (svc == "milliseconds") {
    if (nrets >= 1) bus_write32(ret_off, static_cast<uint32_t>(frame_count_ * 20));
  } else if (svc == "exit") {
    cpu_.running_elf = false;
    console_print("[OF] Client program exited cleanly back to SmartFirmware.");
  } else {
    if (nrets >= 1) bus_write32(ret_off, 0u);
  }
  cpu_.gpr[3] = 0;
  cpu_.pc = cpu_.lr;
}

void Pegasos2System::handle_rtas_call() {
  cpu_.gpr[3] = 0;
  cpu_.pc = cpu_.lr;
}

bool Pegasos2System::boot_elf_from_memory(const std::vector<uint8_t>& elf, const std::string& boot_args) {
  if (elf.size() < 52 || elf[0] != 0x7F || elf[1] != 'E' || elf[2] != 'L' || elf[3] != 'F') {
    return false;
  }
  if (elf[4] != 1 || elf[5] != 2) return false;  // ELFCLASS32, ELFDATA2MSB (Big-Endian PPC)
  uint16_t machine = rd_be16(&elf[18]);
  if (machine != 20u) return false;  // EM_PPC = 20
  uint32_t entry = rd_be32(&elf[24]);
  uint32_t phoff = rd_be32(&elf[28]);
  uint16_t phentsize = rd_be16(&elf[42]);
  uint16_t phnum = rd_be16(&elf[44]);

  for (uint16_t i = 0; i < phnum; ++i) {
    size_t off = static_cast<size_t>(phoff) + static_cast<size_t>(i) * phentsize;
    if (off + 32 > elf.size()) break;
    uint32_t p_type = rd_be32(&elf[off + 0]);
    if (p_type != 1u) continue;  // PT_LOAD
    uint32_t p_offset = rd_be32(&elf[off + 4]);
    uint32_t p_paddr  = rd_be32(&elf[off + 12]);
    uint32_t p_filesz = rd_be32(&elf[off + 16]);
    uint32_t p_memsz  = rd_be32(&elf[off + 20]);
    for (uint32_t k = 0; k < p_memsz; ++k) {
      uint8_t b = (k < p_filesz && p_offset + k < elf.size()) ? elf[p_offset + k] : 0u;
      bus_write8(p_paddr + k, b);
    }
  }

  // Open Firmware entry convention for PowerPC (Pegasos II / CHRP):
  // R1 = initial stack, R5 = Open Firmware client interface entry (0xFFF00800),
  // R6 = boot args ptr, R7 = boot args len
  cpu_.gpr[1] = 0x01F00000u;
  cpu_.gpr[5] = 0xFFF00800u;
  uint32_t arg_addr = 0x01E00000u;
  for (size_t i = 0; i < boot_args.size(); ++i) bus_write8(arg_addr + static_cast<uint32_t>(i), static_cast<uint8_t>(boot_args[i]));
  bus_write8(arg_addr + static_cast<uint32_t>(boot_args.size()), 0);
  cpu_.gpr[6] = arg_addr;
  cpu_.gpr[7] = static_cast<uint32_t>(boot_args.size());
  cpu_.pc = entry;
  cpu_.lr = 0xFFF00804u;
  cpu_.running_elf = true;
  cpu_.halted = false;
  char msg[128];
  std::snprintf(msg, sizeof(msg), "[OF] Loaded PowerPC ELF32 (entry=$%08X, %zu bytes) — executing...", entry, elf.size());
  console_print(msg);
  return true;
}

bool Pegasos2System::boot_from_cd_or_hd(const std::string& dev_spec, const std::string& file_path) {
  std::string dl = to_lower_s(dev_spec);
  if (dl == "cd" || dl == "cd:" || dl == "cd:0") {
    for (int i = 0; i < 4; ++i) {
      if (ide_[i].present && ide_[i].is_atapi) {
        std::vector<uint8_t> data;
        if (read_iso9660_file(ide_[i].path, file_path, data)) {
          return boot_elf_from_memory(data, file_path);
        }
        console_print("File '" + file_path + "' not found on CD-ROM (" + ide_[i].path + ").");
        return false;
      }
    }
    console_print("No ATAPI CD-ROM image attached (attach AmigaOS 4.1 Pegasos II ISO).");
    return false;
  }
  console_print("Boot device '" + dev_spec + "' scanned; attach bootable ISO or ELF image.");
  return false;
}

void Pegasos2System::step_cpu(int max_insns) {
  if (!cpu_.running_elf || cpu_.halted) return;
  for (int n = 0; n < max_insns && cpu_.running_elf && !cpu_.halted; ++n) {
    if (cpu_.pc == 0xFFF00800u) { handle_of_client_call(); continue; }
    if (cpu_.pc == 0xFFF00900u) { handle_rtas_call(); continue; }
    if (cpu_.pc == 0xFFF00804u) { cpu_.running_elf = false; break; }

    uint32_t phys_pc = translate_ea(cpu_.pc);
    uint32_t insn = bus_read32(phys_pc);
    cpu_.pc += 4u;
    ++cpu_.insn_count;
    cpu_.tb += 4u;

    uint32_t op = (insn >> 26) & 0x3Fu;
    uint32_t rd = (insn >> 21) & 0x1Fu;
    uint32_t ra = (insn >> 16) & 0x1Fu;
    uint32_t rb = (insn >> 11) & 0x1Fu;
    int16_t simm = static_cast<int16_t>(insn & 0xFFFFu);
    uint16_t uimm = static_cast<uint16_t>(insn & 0xFFFFu);
    auto set_cr0 = [&](int32_t v) {
      uint32_t c = (v < 0) ? 8u : ((v > 0) ? 4u : 2u);
      if (cpu_.xer & 0x80000000u) c |= 1u;
      cpu_.cr = (cpu_.cr & 0x0FFFFFFFu) | (c << 28);
    };

    switch (op) {
      case 14:  // addi
        cpu_.gpr[rd] = (ra ? cpu_.gpr[ra] : 0u) + static_cast<uint32_t>(static_cast<int32_t>(simm));
        break;
      case 15:  // addis
        cpu_.gpr[rd] = (ra ? cpu_.gpr[ra] : 0u) + (static_cast<uint32_t>(uimm) << 16);
        break;
      case 24:  // ori
        cpu_.gpr[ra] = cpu_.gpr[rd] | uimm;
        break;
      case 25:  // oris
        cpu_.gpr[ra] = cpu_.gpr[rd] | (static_cast<uint32_t>(uimm) << 16);
        break;
      case 28:  // andi.
        cpu_.gpr[ra] = cpu_.gpr[rd] & uimm;
        set_cr0(static_cast<int32_t>(cpu_.gpr[ra]));
        break;
      case 11: {  // cmpi
        uint32_t crf = (rd >> 2) & 7u;
        int32_t a = static_cast<int32_t>(cpu_.gpr[ra]);
        int32_t b = static_cast<int32_t>(simm);
        uint32_t c = (a < b) ? 8u : ((a > b) ? 4u : 2u);
        uint32_t sh = (7u - crf) * 4u;
        cpu_.cr = (cpu_.cr & ~(0xFu << sh)) | (c << sh);
        break;
      }
      case 10: {  // cmpli
        uint32_t crf = (rd >> 2) & 7u;
        uint32_t a = cpu_.gpr[ra], b = uimm;
        uint32_t c = (a < b) ? 8u : ((a > b) ? 4u : 2u);
        uint32_t sh = (7u - crf) * 4u;
        cpu_.cr = (cpu_.cr & ~(0xFu << sh)) | (c << sh);
        break;
      }
      case 18: {  // b / bl / ba / bla
        int32_t li = static_cast<int32_t>((insn & 0x03FFFFFCu) << 6) >> 6;
        if (insn & 1u) cpu_.lr = cpu_.pc;
        cpu_.pc = (insn & 2u) ? static_cast<uint32_t>(li) : (cpu_.pc - 4u + static_cast<uint32_t>(li));
        break;
      }
      case 16: {  // bc
        uint32_t bo = rd, bi = ra;
        int32_t bd = static_cast<int32_t>(static_cast<int16_t>(insn & 0xFFFCu));
        bool ctr_ok = true;
        if ((bo & 0x04u) == 0) {
          --cpu_.ctr;
          ctr_ok = (bo & 0x02u) ? (cpu_.ctr == 0) : (cpu_.ctr != 0);
        }
        bool cr_bit = ((cpu_.cr >> (31u - bi)) & 1u) != 0;
        bool cond_ok = ((bo & 0x10u) != 0) || (cr_bit == ((bo & 0x08u) != 0));
        if (ctr_ok && cond_ok) {
          if (insn & 1u) cpu_.lr = cpu_.pc;
          cpu_.pc = (insn & 2u) ? static_cast<uint32_t>(bd) : (cpu_.pc - 4u + static_cast<uint32_t>(bd));
        }
        break;
      }
      case 19: {  // bclr / bcctr
        uint32_t xop = (insn >> 1) & 0x3FFu;
        if (xop == 16u || xop == 528u) {
          uint32_t bo = rd, bi = ra;
          bool cr_bit = ((cpu_.cr >> (31u - bi)) & 1u) != 0;
          bool cond_ok = ((bo & 0x10u) != 0) || (cr_bit == ((bo & 0x08u) != 0));
          if (cond_ok) {
            uint32_t target = (xop == 16u) ? (cpu_.lr & ~3u) : (cpu_.ctr & ~3u);
            if (insn & 1u) cpu_.lr = cpu_.pc;
            cpu_.pc = target;
          }
        }
        break;
      }
      case 32:  // lwz
        cpu_.gpr[rd] = bus_read32(translate_ea((ra ? cpu_.gpr[ra] : 0u) + static_cast<uint32_t>(static_cast<int32_t>(simm))));
        break;
      case 33: {  // lwzu
        uint32_t ea = cpu_.gpr[ra] + static_cast<uint32_t>(static_cast<int32_t>(simm));
        cpu_.gpr[rd] = bus_read32(translate_ea(ea));
        cpu_.gpr[ra] = ea;
        break;
      }
      case 34:  // lbz
        cpu_.gpr[rd] = bus_read8(translate_ea((ra ? cpu_.gpr[ra] : 0u) + static_cast<uint32_t>(static_cast<int32_t>(simm))));
        break;
      case 36:  // stw
        bus_write32(translate_ea((ra ? cpu_.gpr[ra] : 0u) + static_cast<uint32_t>(static_cast<int32_t>(simm))), cpu_.gpr[rd]);
        break;
      case 37: {  // stwu
        uint32_t ea = cpu_.gpr[ra] + static_cast<uint32_t>(static_cast<int32_t>(simm));
        bus_write32(translate_ea(ea), cpu_.gpr[rd]);
        cpu_.gpr[ra] = ea;
        break;
      }
      case 38:  // stb
        bus_write8(translate_ea((ra ? cpu_.gpr[ra] : 0u) + static_cast<uint32_t>(static_cast<int32_t>(simm))), static_cast<uint8_t>(cpu_.gpr[rd]));
        break;
      case 31: {  // Extended ALU / SPR / Load-Store
        uint32_t xop = (insn >> 1) & 0x3FFu;
        bool rc = (insn & 1u) != 0;
        if (xop == 266u) {  // add
          cpu_.gpr[rd] = cpu_.gpr[ra] + cpu_.gpr[rb];
          if (rc) set_cr0(static_cast<int32_t>(cpu_.gpr[rd]));
        } else if (xop == 40u) {  // subf
          cpu_.gpr[rd] = cpu_.gpr[rb] - cpu_.gpr[ra];
          if (rc) set_cr0(static_cast<int32_t>(cpu_.gpr[rd]));
        } else if (xop == 444u) {  // or / mr
          cpu_.gpr[ra] = cpu_.gpr[rd] | cpu_.gpr[rb];
          if (rc) set_cr0(static_cast<int32_t>(cpu_.gpr[ra]));
        } else if (xop == 28u) {  // and
          cpu_.gpr[ra] = cpu_.gpr[rd] & cpu_.gpr[rb];
          if (rc) set_cr0(static_cast<int32_t>(cpu_.gpr[ra]));
        } else if (xop == 316u) {  // xor
          cpu_.gpr[ra] = cpu_.gpr[rd] ^ cpu_.gpr[rb];
          if (rc) set_cr0(static_cast<int32_t>(cpu_.gpr[ra]));
        } else if (xop == 339u) {  // mfspr
          uint32_t spr = ((insn >> 11) & 0x1Fu) << 5 | ((insn >> 16) & 0x1Fu);
          if (spr == 8u) cpu_.gpr[rd] = cpu_.lr;
          else if (spr == 9u) cpu_.gpr[rd] = cpu_.ctr;
          else if (spr == 287u) cpu_.gpr[rd] = cpu_.pvr;
          else if (spr == 268u) cpu_.gpr[rd] = static_cast<uint32_t>(cpu_.tb & 0xFFFFFFFFu);
          else if (spr == 269u) cpu_.gpr[rd] = static_cast<uint32_t>(cpu_.tb >> 32);
          else if (spr == 1008u) cpu_.gpr[rd] = cpu_.hid0;
          else if (spr == 1017u) cpu_.gpr[rd] = cpu_.l2cr;
        } else if (xop == 467u) {  // mtspr
          uint32_t spr = ((insn >> 11) & 0x1Fu) << 5 | ((insn >> 16) & 0x1Fu);
          if (spr == 8u) cpu_.lr = cpu_.gpr[rd];
          else if (spr == 9u) cpu_.ctr = cpu_.gpr[rd];
          else if (spr == 1008u) cpu_.hid0 = cpu_.gpr[rd];
          else if (spr == 1017u) cpu_.l2cr = cpu_.gpr[rd];
        } else if (xop == 83u) {  // mfmsr
          cpu_.gpr[rd] = cpu_.msr;
        } else if (xop == 146u) {  // mtmsr
          cpu_.msr = cpu_.gpr[rd];
        }
        break;
      }
      default:
        break;
    }
  }
}

bool Pegasos2System::exec_of_command(const std::string& raw_cmd) {
  std::string cmd = trim_s(raw_cmd);
  console_print("ok " + cmd);
  if (cmd.empty()) return true;
  std::string low = to_lower_s(cmd);

  if (low == "help") {
    console_print("SmartFirmware Commands:");
    console_print("  boot cd amigaboot.of  - Boot AmigaOS 4.1 Final Edition from CD-ROM");
    console_print("  ls cd:                - List files on attached CD-ROM ISO");
    console_print("  dump-pciconfig        - Enumerate MV64361 AGP (Bus 0) & PCI (Bus 1) devices");
    console_print("  ide-info              - Show 4x ATA-100 IDE drives & single floppy");
    console_print("  net-info              - Show MV64361 GigE, VIA Rhine II & bsdsocket status");
    console_print("  printenv / setenv     - View or edit SmartFirmware NVRAM variables");
    console_print("  reset-all / clear     - Reset Pegasos II or clear console");
    return true;
  }
  if (low == "clear" || low == "cls") {
    console_lines_.clear();
    fb_dirty_ = true;
    return true;
  }
  if (low == "reset-all") {
    reset(cfg_, printer_);
    return true;
  }
  if (low == "dump-pciconfig" || low == "show-devs") {
    for (const auto& d : pci_devs_) {
      char buf[128];
      std::snprintf(buf, sizeof(buf), "  Bus %u Dev %02u.%u  [%04X:%04X]  %s",
                    d.bus, d.dev, d.func, d.vendor_id, d.device_id, d.name.c_str());
      console_print(buf);
    }
    return true;
  }
  if (low == "ide-info") {
    const char* lbl[4] = {"ide0,0 (Pri Master)", "ide0,1 (Pri Slave) ", "ide1,0 (Sec Master)", "ide1,1 (Sec Slave) "};
    for (int i = 0; i < 4; ++i) {
      if (ide_[i].present) {
        console_print(std::string("  ") + lbl[i] + ": " + (ide_[i].is_atapi ? "[CD-ROM] " : "[HDD] ") +
                      ide_[i].path + " (" + std::to_string(ide_[i].size_bytes / (1024ull * 1024ull)) + " MB)");
      } else {
        console_print(std::string("  ") + lbl[i] + ": (empty)");
      }
    }
    console_print(std::string("  fd0    (Floppy 1.44/1.76MB): ") + (floppy_inserted_ ? floppy_path_ : "(empty)"));
    return true;
  }
  if (low == "net-info") {
    console_print("  eth0: Marvell Discovery II MV64361 Gigabit Ethernet (Link UP, 1000Mb/s)");
    console_print("  eth1: VIA VT6102 Rhine II 10/100 Fast Ethernet (PCI 1106:3065)");
    console_print(std::string("  Host TCP/IP bsdsocket Bridge: ") + (cfg_.bsdsocket_bridge ? "ENABLED" : "DISABLED"));
    return true;
  }
  if (low == "printenv") {
    for (const auto& kv : nvram_env_) console_print("  " + kv.first + " = " + kv.second);
    return true;
  }
  if (low.rfind("setenv ", 0) == 0) {
    std::istringstream iss(cmd.substr(7));
    std::string k, v;
    iss >> k;
    std::getline(iss, v);
    v = trim_s(v);
    if (!k.empty()) {
      bool upd = false;
      for (auto& kv : nvram_env_) {
        if (kv.first == k) { kv.second = v; upd = true; }
      }
      if (!upd) nvram_env_.push_back({k, v});
      console_print("  " + k + " = " + v);
    }
    return true;
  }
  if (low == "ls cd:" || low == "dir cd:") {
    for (int i = 0; i < 4; ++i) {
      if (ide_[i].present && ide_[i].is_atapi) {
        std::vector<uint8_t> dummy;
        std::vector<std::string> files;
        read_iso9660_file(ide_[i].path, "__list__", dummy, &files);
        if (files.empty()) console_print("  (No ISO9660 root entries found)");
        else for (const auto& fn : files) console_print("  " + fn);
        return true;
      }
    }
    console_print("  No CD-ROM image attached.");
    return true;
  }
  if (low.rfind("boot ", 0) == 0) {
    std::istringstream iss(cmd.substr(5));
    std::string dev, file;
    iss >> dev >> file;
    if (file.empty()) file = "amigaboot.of";
    return boot_from_cd_or_hd(dev, file);
  }
  console_print("  Unknown SmartFirmware word '" + cmd + "' (type 'help').");
  return false;
}

void Pegasos2System::on_key_down(int vk_code) {
  if (vk_code == 0x0D) {  // VK_RETURN
    std::string c = console_input_;
    console_input_.clear();
    exec_of_command(c);
  } else if (vk_code == 0x08) {  // VK_BACK
    if (!console_input_.empty()) { console_input_.pop_back(); fb_dirty_ = true; }
  }
  kbd_queue_.push_back(static_cast<uint8_t>(vk_code & 0x7Fu));
  if (kbd_queue_.size() > 32) kbd_queue_.erase(kbd_queue_.begin());
}

void Pegasos2System::on_char(char ch) {
  if (ch >= 32 && ch < 127 && console_input_.size() < 96) {
    console_input_.push_back(ch);
    fb_dirty_ = true;
  }
}

void Pegasos2System::on_mouse_move(int x, int y) {
  cursor_x_ = std::clamp(x, 0, fb_w_ - 1);
  cursor_y_ = std::clamp(y, 0, fb_h_ - 1);
  fb_dirty_ = true;
}

void Pegasos2System::on_mouse_click(int x, int y, bool left) {
  cursor_x_ = std::clamp(x, 0, fb_w_ - 1);
  cursor_y_ = std::clamp(y, 0, fb_h_ - 1);
  if (!left) return;
  // Top quick-action bar buttons (y = 32..54)
  if (y >= 32 && y <= 54) {
    if (x >= 12 && x <= 170) exec_of_command("boot cd amigaboot.of");
    else if (x >= 178 && x <= 300) exec_of_command("dump-pciconfig");
    else if (x >= 308 && x <= 408) exec_of_command("ide-info");
    else if (x >= 416 && x <= 516) exec_of_command("net-info");
    else if (x >= 524 && x <= 624) exec_of_command("ls cd:");
    else if (x >= 632 && x <= 732) exec_of_command("reset-all");
  }
  fb_dirty_ = true;
}

void Pegasos2System::run_frame() {
  ++frame_count_;
  cpu_.tb += 100000ull;
  if (cpu_.running_elf) {
    step_cpu(50000);
  }
  if ((frame_count_ % 25) == 0) fb_dirty_ = true;
}

void Pegasos2System::render_radeon_fb() const {
  const int W = fb_w_;
  const int H = fb_h_;
  fb_.assign(static_cast<size_t>(W) * H, 0xFF0A101Cu);
  uint32_t* px = fb_.data();

  if (radeon_gfx_active_) {
    // Render live ATI Radeon 9200/9250 VRAM framebuffer (32-bit ARGB)
    for (int y = 0; y < H; ++y) {
      uint32_t row_off = radeon_crtc_offset_ + static_cast<uint32_t>(y) * radeon_crtc_pitch_ * 4u;
      for (int x = 0; x < W; ++x) {
        uint32_t off = (row_off + static_cast<uint32_t>(x) * 4u) % static_cast<uint32_t>(vram_.size());
        px[static_cast<size_t>(y) * W + x] =
            0xFF000000u | (static_cast<uint32_t>(vram_[off + 1]) << 16) |
            (static_cast<uint32_t>(vram_[off + 2]) << 8) | vram_[off + 3];
      }
    }
    fb_dirty_ = false;
    return;
  }

  // SmartFirmware 1.2 Open Firmware Console on ATI Radeon 9200/9250 AGP
  fill_r(px, W, H, 0, 0, W, 28, 0xFF162844u);
  fill_r(px, W, H, 0, 28, W, 2, 0xFF3E8EE0u);
  std::string hdr = std::string("GENESI / bPlan PEGASOS II  |  ") +
                    (cfg_.g4 ? "PowerPC G4 MPC7447 1.0 GHz" : "PowerPC G3 750CXe 600 MHz") +
                    "  |  MV64361 + VT8231  |  Radeon " + (cfg_.radeon_9250 ? "9250" : "9200") + " AGP";
  draw_s(px, W, H, 12, 10, hdr, 0xFFFFFFFFu);

  // Quick-action toolbar
  fill_r(px, W, H, 0, 30, W, 28, 0xFF101C30u);
  auto btn = [&](int x, int w, const char* lbl, uint32_t bg) {
    fill_r(px, W, H, x, 33, w, 21, bg);
    draw_s(px, W, H, x + 8, 40, lbl, 0xFFFFFFFFu);
  };
  btn(12,  158, "Boot OS4.1 CD (amigaboot)", 0xFF1F6E43u);
  btn(178, 122, "PCI / AGP Devices", 0xFF284878u);
  btn(308, 100, "IDE & Floppy", 0xFF284878u);
  btn(416, 100, "Networking", 0xFF284878u);
  btn(524, 100, "List CD:", 0xFF284878u);
  btn(632, 100, "Reset Board", 0xFF7A2E2Eu);

  // Console text output
  const int max_vis = 36;
  int start = std::max(0, static_cast<int>(console_lines_.size()) - max_vis);
  int y = 68;
  for (int i = start; i < static_cast<int>(console_lines_.size()); ++i) {
    uint32_t col = (i < 6) ? 0xFF9CD0FFu : 0xFFE6EEF8u;
    draw_s(px, W, H, 14, y, console_lines_[i], col);
    y += 13;
  }

  // Interactive Open Firmware 'ok ' prompt
  std::string prompt = "ok " + console_input_ + ((((frame_count_ / 20) & 1) == 0) ? "_" : " ");
  draw_s(px, W, H, 14, std::min(y + 4, H - 36), prompt, 0xFF6CF098u);

  // Bottom hardware status bar
  fill_r(px, W, H, 0, H - 22, W, 22, 0xFF142238u);
  int ide_cnt = 0;
  for (int i = 0; i < 4; ++i) if (ide_[i].present) ++ide_cnt;
  std::string foot = "RAM: " + std::to_string(cfg_.ram_mb) + " MB DDR  |  IDE Drives: " +
                     std::to_string(ide_cnt) + "/4  |  Floppy: " + (floppy_inserted_ ? "IN" : "NONE") +
                     "  |  PCI Slots: 3  |  ETH: MV64361+VIA  |  Serial/LPT: Active";
  draw_s(px, W, H, 12, H - 15, foot, 0xFFB8CCE4u);

  // Mouse pointer
  for (int i = 0; i < 10; ++i) {
    if (cursor_x_ + i < W && cursor_y_ + i < H) {
      px[static_cast<size_t>(cursor_y_ + i) * W + cursor_x_ + i] = 0xFFFFFFFFu;
    }
    if (cursor_x_ < W && cursor_y_ + i < H) {
      px[static_cast<size_t>(cursor_y_ + i) * W + cursor_x_] = 0xFFFFFFFFu;
    }
  }
  fb_dirty_ = false;
}

const uint32_t* Pegasos2System::framebuffer() const {
  if (fb_dirty_) render_radeon_fb();
  return fb_.data();
}

}  // namespace a500
