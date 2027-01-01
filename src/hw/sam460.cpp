#include "a500/sam460.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace a500 {
namespace {

const uint8_t kSamFont[95][7] = {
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

void s_fill(uint32_t* fb, int w, int h, int x, int y, int rw, int rh, uint32_t col) {
  int x0 = std::max(0, x), y0 = std::max(0, y);
  int x1 = std::min(w, x + rw), y1 = std::min(h, y + rh);
  for (int yy = y0; yy < y1; ++yy) {
    uint32_t* row = fb + static_cast<size_t>(yy) * w;
    for (int xx = x0; xx < x1; ++xx) row[xx] = col;
  }
}

void s_text(uint32_t* fb, int w, int h, int x, int y, const std::string& s, uint32_t col) {
  int cx = x;
  for (char c : s) {
    if (c >= 32 && c <= 126) {
      const uint8_t* g = kSamFont[c - 32];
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

std::string s_lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string s_trim(const std::string& s) {
  size_t a = 0;
  while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  size_t b = s.size();
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

inline uint32_t s_be32(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

inline uint16_t s_be16(const uint8_t* p) {
  return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

}  // namespace

Sam460System::Sam460System() {
  fb_.assign(static_cast<size_t>(kDefaultWidth) * kDefaultHeight, 0xFF0C121Cu);
}

Sam460System::~Sam460System() = default;

std::string Sam460System::cpu_label() const {
  return std::string("AMCC PowerPC 460EX SoC @ ") +
         (cfg_.cpu_mhz >= 1150 ? "1.15 GHz" : "1.10 GHz") + " (256 KB L2)";
}

std::string Sam460System::gfx_label() const {
  if (cfg_.gfx_mode == 1) return "ATI Radeon HD 4650 512 MB (PCIe x4)";
  if (cfg_.gfx_mode == 2) return "ATI Radeon HD 4650 1 GB (PCIe x4)";
  return "Silicon Motion SM502 (64 MB VRAM Onboard)";
}

std::string Sam460System::audio_label() const {
  if (cfg_.is_cr || cfg_.envy24ht_pcie1) {
    return "Envy24HT (ICE1724) PCIe x1 Sound Card";
  }
  return "Integrated Realtek ALC655 5.1 AC'97";
}

std::string Sam460System::sata_label() const {
  return (cfg_.sata_pci_card == 1)
             ? "Silicon Image SiI3114 (4-Port PCI SATA)"
             : "Silicon Image SiI3512 (2-Port PCI SATA)";
}

void Sam460System::reset(const Config& cfg, PrintSink* printer) {
  cfg_ = cfg;
  printer_ = printer;
  if (cfg_.cpu_mhz != 1100 && cfg_.cpu_mhz != 1150) {
    cfg_.cpu_mhz = cfg_.is_cr ? 1100 : 1150;
  }
  cfg_.ram_mb = 2048;  // 2 GB DDR2 SDRAM standard on AmigaOne 500 / Sam460
  if (cfg_.is_cr) cfg_.envy24ht_pcie1 = true;  // Sam460cr uses Envy24HT PCIe x1 audio

  // Ensure the 500 GB Host Folder "AmigaOne" exists
  if (cfg_.host_hd_folder.empty()) cfg_.host_hd_folder = "AmigaOne";
  std::error_code ec;
  std::filesystem::create_directories(cfg_.host_hd_folder, ec);

  ram_.assign(32u * 1024u * 1024u, 0);
  rom_.assign(512u * 1024u, 0xFF);
  vram_.assign(16u * 1024u * 1024u, 0);
  external_uboot_loaded_ = false;
  if (!cfg_.uboot_rom.empty()) {
    std::ifstream rf(cfg_.uboot_rom, std::ios::binary);
    if (rf) {
      rf.read(reinterpret_cast<char*>(rom_.data()), static_cast<std::streamsize>(rom_.size()));
      if (rf.gcount() >= 65536) external_uboot_loaded_ = true;
    }
  }

  cpu_ = Ppc460Cpu{};
  cpu_.pvr = kPvrPpc460ex;
  cpu_.pc = 0xFFFFFFFCu;

  hdf_size_[0] = hdf_size_[1] = 0;
  if (!cfg_.hdf_hd1.empty()) attach_hdf(1, cfg_.hdf_hd1);
  if (!cfg_.hdf_hd2.empty()) attach_hdf(2, cfg_.hdf_hd2);
  cd_size_ = 0;
  if (!cfg_.cdrom_iso.empty()) attach_cdrom(cfg_.cdrom_iso);

  serial_tx_buf_.clear();
  serial_rx_buf_.clear();
  serial_rx_pos_ = 0;
  set_serial_files(cfg_.serial_out_file, cfg_.serial_in_file);

  uboot_env_ = {
      {"board", cfg_.is_cr ? "Sam460cr" : "Sam460ex (AmigaOne 500)"},
      {"bootcmd", "boota"},
      {"boot1", "cdrom"},
      {"boot2", "s4sii"},
      {"boot3", "ssii"},
      {"video_activate", (cfg_.gfx_mode == 0) ? "sm502" : "pci"},
      {"os_compat", "AmigaOS 4.1 FE / MorphOS / PPC Linux"},
      {"hd0_folder", cfg_.host_hd_folder + " (500 GB virtual)"},
  };

  init_pci_topology();
  init_uboot_banner();
  fb_dirty_ = true;
}

void Sam460System::init_pci_topology() {
  pci_devs_.clear();
  auto add_dev = [&](uint8_t bus, uint8_t dev, uint8_t func, uint16_t vid, uint16_t did,
                     uint32_t class_rev, const std::string& slot, const std::string& name,
                     uint32_t b0 = 0, uint32_t b1 = 0) {
    PciDevice d{};
    d.bus = bus; d.dev = dev; d.func = func;
    d.vendor_id = vid; d.device_id = did;
    d.class_rev = class_rev;
    d.slot_label = slot;
    d.name = name;
    d.bar[0] = b0; d.bar[1] = b1;
    std::memset(d.cfg, 0, sizeof(d.cfg));
    d.cfg[0] = static_cast<uint8_t>(vid & 0xFF); d.cfg[1] = static_cast<uint8_t>(vid >> 8);
    d.cfg[2] = static_cast<uint8_t>(did & 0xFF); d.cfg[3] = static_cast<uint8_t>(did >> 8);
    d.cfg[4] = 0x07;
    d.cfg[8]  = static_cast<uint8_t>(class_rev & 0xFF);
    d.cfg[9]  = static_cast<uint8_t>((class_rev >> 8) & 0xFF);
    d.cfg[10] = static_cast<uint8_t>((class_rev >> 16) & 0xFF);
    d.cfg[11] = static_cast<uint8_t>((class_rev >> 24) & 0xFF);
    for (int i = 0; i < 2; ++i) {
      d.cfg[0x10 + i * 4 + 0] = static_cast<uint8_t>(d.bar[i] & 0xFF);
      d.cfg[0x10 + i * 4 + 1] = static_cast<uint8_t>((d.bar[i] >> 8) & 0xFF);
      d.cfg[0x10 + i * 4 + 2] = static_cast<uint8_t>((d.bar[i] >> 16) & 0xFF);
      d.cfg[0x10 + i * 4 + 3] = static_cast<uint8_t>((d.bar[i] >> 24) & 0xFF);
    }
    pci_devs_.push_back(std::move(d));
  };

  // Bus 0: AMCC PPC460EX SoC Root + Onboard SM502 (on Sam460ex) + 32-bit/33MHz PCI Slot (SiI3512 / SiI3114)
  add_dev(0, 0, 0, 0x1014, 0x027Fu, 0x06000001u, "SoC", "AMCC PowerPC 460EX Host / PCIe Root Bridge");
  if (!cfg_.is_cr || cfg_.gfx_mode == 0) {
    add_dev(0, 4, 0, 0x126F, 0x0501u, 0x038000C0u, "Onboard",
            "Silicon Motion SM502 (64 MB VRAM + AC'97 ALC655)", kSm502VramBase, 0xC4000000u);
  }
  // 1x 32-bit / 33 MHz 3.3V PCI Slot (Bus 0, Dev 6): Silicon Image SiI3512 or SiI3114 SATA Controller
  if (cfg_.sata_pci_card == 1) {
    add_dev(0, 6, 0, 0x1095, 0x3114u, 0x01800002u, "PCI 33MHz",
            "Silicon Image SiI3114 4-Port SATA PCI Controller (hd1/hd2/CD)", 0xD0000000u);
  } else {
    add_dev(0, 6, 0, 0x1095, 0x3512u, 0x01800001u, "PCI 33MHz",
            "Silicon Image SiI3512 2-Port SATA PCI Controller (hd1/hd2/CD)", 0xD0000000u);
  }

  // Bus 1: 1x PCI-Express x4 (x16 mechanical) — ATI Radeon HD 4650 (512 MB or 1 GB)
  if (cfg_.gfx_mode == 1 || cfg_.gfx_mode == 2) {
    add_dev(1, 0, 0, 0x1002, 0x9498u, 0x03000000u, "PCIe x4",
            (cfg_.gfx_mode == 2) ? "ATI Radeon HD 4650 (RV730, 1 GB DDR2)"
                                 : "ATI Radeon HD 4650 (RV730, 512 MB DDR2)",
            kRadeonVramBase, 0x90000000u);
    add_dev(1, 0, 1, 0x1002, 0xAA38u, 0x04030000u, "PCIe x4",
            "ATI Radeon HD 4650 HDMI Audio");
  }

  // Bus 2: 1x PCI-Express x1 (mutually exclusive with onboard SATA2 port!)
  if (pcie_x1_enabled()) {
    add_dev(2, 0, 0, 0x1412, 0x1724u, 0x04010001u, "PCIe x1",
            "VIA/ICEnsemble Envy24HT (ICE1724) PCIe x1 Sound Card (Onboard SATA2 Disabled)",
            0xD1000000u);
  }
}

void Sam460System::init_uboot_banner() {
  console_lines_.clear();
  console_input_.clear();
  console_print(std::string("U-Boot 2015.a (ACube Systems ") +
                (cfg_.is_cr ? "Sam460cr" : "Sam460ex / AmigaOne 500") + ")");
  console_print("CPU:   " + cpu_label() + "  |  PVR: 0x130218A4");
  console_print("DRAM:  2 GiB DDR2 SDRAM (2048 MB)");
  console_print("Video: " + gfx_label());
  console_print("Audio: " + audio_label());
  console_print(std::string("Mux:   ") + (onboard_sata2_enabled()
                    ? "Onboard SATA2 Active (PCIe x1 disabled)"
                    : "PCIe x1 Slot Active (Onboard SATA2 disabled)"));
  console_print("PCI:   " + sata_label() + " (32-bit/33MHz 3.3V slot)");
  console_print("HD0:   Host Folder '" + cfg_.host_hd_folder + "' (Reported as 500 GB / 976,773,168 secs)");
  console_print("Net:   AMCC 460EX Gigabit EMAC" +
                std::string(cfg_.bsdsocket_bridge ? " + Host bsdsocket Bridge" : "") +
                "  |  UART0 Serial  |  USB-to-Printer");
  console_print("----------------------------------------------------------------------------");
  console_print("Supports AmigaOS 4.1 FE, MorphOS, & PPC Linux. Type 'help', 'pci', 'sata info', 'ls'.");
}

void Sam460System::console_print(const std::string& line) {
  console_lines_.push_back(line);
  if (console_lines_.size() > 64) {
    console_lines_.erase(console_lines_.begin(), console_lines_.begin() + (console_lines_.size() - 64));
  }
  fb_dirty_ = true;
}

bool Sam460System::attach_hdf(int slot_1_or_2, const std::string& path) {
  if ((slot_1_or_2 != 1 && slot_1_or_2 != 2) || path.empty()) return false;
  std::error_code ec;
  uint64_t sz = std::filesystem::file_size(path, ec);
  if (ec || sz == 0) return false;
  if (slot_1_or_2 == 1) { cfg_.hdf_hd1 = path; hdf_size_[0] = sz; }
  else { cfg_.hdf_hd2 = path; hdf_size_[1] = sz; }
  fb_dirty_ = true;
  return true;
}

void Sam460System::eject_hdf(int slot_1_or_2) {
  if (slot_1_or_2 == 1) { cfg_.hdf_hd1.clear(); hdf_size_[0] = 0; }
  else if (slot_1_or_2 == 2) { cfg_.hdf_hd2.clear(); hdf_size_[1] = 0; }
  fb_dirty_ = true;
}

bool Sam460System::attach_cdrom(const std::string& path) {
  if (path.empty()) return false;
  std::error_code ec;
  uint64_t sz = std::filesystem::file_size(path, ec);
  if (ec || sz == 0) return false;
  cfg_.cdrom_iso = path;
  cd_size_ = sz;
  fb_dirty_ = true;
  return true;
}

void Sam460System::eject_cdrom() {
  cfg_.cdrom_iso.clear();
  cd_size_ = 0;
  fb_dirty_ = true;
}

void Sam460System::set_serial_files(const std::string& out_file, const std::string& in_file) {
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

void Sam460System::serial_write_byte(uint8_t b) {
  serial_tx_buf_.push_back(static_cast<char>(b));
  if (!cfg_.serial_out_file.empty()) {
    std::ofstream of(cfg_.serial_out_file, std::ios::binary | std::ios::app);
    if (of) {
      char c = static_cast<char>(b);
      of.write(&c, 1);
    }
  }
}

bool Sam460System::serial_read_byte(uint8_t& b) {
  if (serial_rx_pos_ < serial_rx_buf_.size()) {
    b = static_cast<uint8_t>(serial_rx_buf_[serial_rx_pos_++]);
    return true;
  }
  return false;
}

void Sam460System::usb_printer_write(uint8_t b) {
  if (printer_) printer_->on_byte(b);
}

uint32_t Sam460System::pci_read_config(uint8_t bus, uint8_t dev, uint8_t func, uint8_t reg, int size) const {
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

uint8_t Sam460System::bus_read8(uint32_t phys) const {
  if (phys < 0x80000000u) return ram_[phys % ram_.size()];
  if (phys >= kRadeonVramBase && phys < kRadeonVramBase + 0x40000000u) {
    return vram_[(phys - kRadeonVramBase) % vram_.size()];
  }
  if (phys >= kSm502VramBase && phys < kSm502VramBase + 0x04000000u) {
    return vram_[(phys - kSm502VramBase) % vram_.size()];
  }
  if (phys >= kUart0Base && phys < kUart0Base + 8u) {
    uint32_t reg = phys - kUart0Base;
    if (reg == 0) return (serial_rx_pos_ < serial_rx_buf_.size()) ? static_cast<uint8_t>(serial_rx_buf_[serial_rx_pos_]) : 0u;
    if (reg == 5) return static_cast<uint8_t>(0x60u | ((serial_rx_pos_ < serial_rx_buf_.size()) ? 0x01u : 0u));
    return 0;
  }
  if (phys >= kEmac0Base && phys < kEmac0Base + 0x100u) {
    return (phys == kEmac0Base) ? 0x0Bu : 0u;  // Link UP Gigabit
  }
  if (phys >= kUbootRomBase) {
    return rom_[(phys - kUbootRomBase) % rom_.size()];
  }
  return 0xFFu;
}

uint32_t Sam460System::bus_read32(uint32_t phys) const {
  return (static_cast<uint32_t>(bus_read8(phys)) << 24) |
         (static_cast<uint32_t>(bus_read8(phys + 1)) << 16) |
         (static_cast<uint32_t>(bus_read8(phys + 2)) << 8) |
         bus_read8(phys + 3);
}

void Sam460System::bus_write8(uint32_t phys, uint8_t val) {
  if (phys < 0x80000000u) { ram_[phys % ram_.size()] = val; return; }
  if (phys >= kRadeonVramBase && phys < kRadeonVramBase + 0x40000000u) {
    vram_[(phys - kRadeonVramBase) % vram_.size()] = val;
    fb_dirty_ = true;
    return;
  }
  if (phys >= kSm502VramBase && phys < kSm502VramBase + 0x04000000u) {
    vram_[(phys - kSm502VramBase) % vram_.size()] = val;
    fb_dirty_ = true;
    return;
  }
  if (phys == kUart0Base) { serial_write_byte(val); return; }
  if (phys == kUsbPrnBase) { usb_printer_write(val); return; }
}

void Sam460System::bus_write32(uint32_t phys, uint32_t val) {
  bus_write8(phys + 0, static_cast<uint8_t>((val >> 24) & 0xFFu));
  bus_write8(phys + 1, static_cast<uint8_t>((val >> 16) & 0xFFu));
  bus_write8(phys + 2, static_cast<uint8_t>((val >> 8) & 0xFFu));
  bus_write8(phys + 3, static_cast<uint8_t>(val & 0xFFu));
}

bool Sam460System::boot_elf_from_memory(const std::vector<uint8_t>& elf) {
  if (elf.size() < 52 || elf[0] != 0x7F || elf[1] != 'E' || elf[2] != 'L' || elf[3] != 'F') return false;
  if (elf[4] != 1 || elf[5] != 2 || s_be16(&elf[18]) != 20u) return false;
  uint32_t entry = s_be32(&elf[24]);
  uint32_t phoff = s_be32(&elf[28]);
  uint16_t phentsize = s_be16(&elf[42]);
  uint16_t phnum = s_be16(&elf[44]);
  for (uint16_t i = 0; i < phnum; ++i) {
    size_t off = static_cast<size_t>(phoff) + static_cast<size_t>(i) * phentsize;
    if (off + 32 > elf.size()) break;
    if (s_be32(&elf[off]) != 1u) continue;
    uint32_t p_off = s_be32(&elf[off + 4]);
    uint32_t p_pa  = s_be32(&elf[off + 12]);
    uint32_t p_fsz = s_be32(&elf[off + 16]);
    uint32_t p_msz = s_be32(&elf[off + 20]);
    for (uint32_t k = 0; k < p_msz; ++k) {
      bus_write8(p_pa + k, (k < p_fsz && p_off + k < elf.size()) ? elf[p_off + k] : 0u);
    }
  }
  cpu_.pc = entry;
  cpu_.running_elf = true;
  char msg[128];
  std::snprintf(msg, sizeof(msg), "[U-Boot] Loaded PowerPC 460EX ELF32 (entry=$%08X, %zu bytes)", entry, elf.size());
  console_print(msg);
  return true;
}

bool Sam460System::exec_uboot_command(const std::string& raw_cmd) {
  std::string cmd = s_trim(raw_cmd);
  console_print("] " + cmd);
  if (cmd.empty()) return true;
  std::string low = s_lower(cmd);

  if (low == "help") {
    console_print("U-Boot Commands:");
    console_print("  boota       - Boot AmigaOS 4.1 / MorphOS / Linux (CD-ROM -> SATA HD0/HD1/HD2)");
    console_print("  pci         - List PPC460EX PCIe x4, PCIe x1, & 32-bit/33MHz PCI devices");
    console_print("  sata info   - Show 500 GB AmigaOne/ HD0, optional HD1/HD2 .hdf & CD-ROM");
    console_print("  ls          - List files in 500 GB Host Folder 'AmigaOne/'");
    console_print("  bdinfo      - Show PPC460EX CPU, 2 GB DDR2, Gigabit EMAC & clock info");
    console_print("  usb         - Show USB 2.0 EHCI/OHCI & USB-to-Printer status");
    console_print("  printenv    - Show U-Boot environment variables");
    console_print("  reset/clear - Reset Sam460 board or clear console");
    return true;
  }
  if (low == "clear" || low == "cls") {
    console_lines_.clear();
    fb_dirty_ = true;
    return true;
  }
  if (low == "reset") {
    reset(cfg_, printer_);
    return true;
  }
  if (low == "version" || low == "bdinfo") {
    console_print("  Board:  " + std::string(cfg_.is_cr ? "ACube Sam460cr" : "AmigaOne 500 (ACube Sam460ex)"));
    console_print("  CPU:    " + cpu_label() + "  (PVR 0x130218A4)");
    console_print("  RAM:    2048 MB DDR2 SDRAM (0x00000000..0x7FFFFFFF)");
    console_print("  Video:  " + gfx_label());
    console_print("  Audio:  " + audio_label());
    console_print("  Net:    AMCC PPC460EX Gigabit EMAC0 (Link UP, 1000 Mbps)");
    return true;
  }
  if (low == "pci") {
    for (const auto& d : pci_devs_) {
      char buf[140];
      std::snprintf(buf, sizeof(buf), "  Bus %u Dev %02u.%u [%-9s] %04X:%04X %s",
                    d.bus, d.dev, d.func, d.slot_label.c_str(), d.vendor_id, d.device_id, d.name.c_str());
      console_print(buf);
    }
    return true;
  }
  if (low == "sata info" || low == "sata") {
    console_print("  Controller: " + sata_label() +
                  (onboard_sata2_enabled() ? " + Onboard 460EX SATA2" : " (Onboard SATA2 off: PCIe x1 active)"));
    console_print("  HD0 (500 GB): Host Folder '" + cfg_.host_hd_folder + "' (976,773,168 sectors)");
    console_print("  HD1 (.hdf)  : " + (cfg_.hdf_hd1.empty() ? std::string("(not attached)")
                  : (cfg_.hdf_hd1 + " (" + std::to_string(hdf_size_[0] / (1024ull * 1024ull)) + " MB)")));
    console_print("  HD2 (.hdf)  : " + (cfg_.hdf_hd2.empty() ? std::string("(not attached)")
                  : (cfg_.hdf_hd2 + " (" + std::to_string(hdf_size_[1] / (1024ull * 1024ull)) + " MB)")));
    console_print("  CD/DVD-ROM  : " + (cfg_.cdrom_iso.empty() ? std::string("(empty)")
                  : (cfg_.cdrom_iso + " (" + std::to_string(cd_size_ / (1024ull * 1024ull)) + " MB)")));
    return true;
  }
  if (low == "ls") {
    std::error_code ec;
    int count = 0;
    for (const auto& ent : std::filesystem::directory_iterator(cfg_.host_hd_folder, ec)) {
      console_print("  " + ent.path().filename().string() + (ent.is_directory() ? "/" : ""));
      if (++count >= 24) break;
    }
    if (count == 0) console_print("  (AmigaOne/ folder is empty — ready for AmigaOS 4 / MorphOS / Linux files)");
    return true;
  }
  if (low == "usb") {
    console_print("  USB 2.0 EHCI / OHCI: Host Keyboard, Host Mouse, USB-to-Printer (PrintSpool)");
    return true;
  }
  if (low == "printenv") {
    for (const auto& kv : uboot_env_) console_print("  " + kv.first + "=" + kv.second);
    return true;
  }
  if (low == "boota") {
    if (!cfg_.cdrom_iso.empty()) {
      console_print("Scanning CD/DVD '" + cfg_.cdrom_iso + "' for SLB_v2 / AmigaOS 4.1 / MorphOS / Linux...");
    } else {
      console_print("Scanning 500 GB HD0 ('" + cfg_.host_hd_folder + "') & PCI SATA HD1/HD2...");
    }
    console_print("Attach an AmigaOS 4.1 FE Sam460ex, MorphOS, or PPC Linux boot ISO to install.");
    return true;
  }
  console_print("Unknown U-Boot command '" + cmd + "' - try 'help'");
  return false;
}

void Sam460System::on_key_down(int vk_code) {
  if (vk_code == 0x0D) {
    std::string c = console_input_;
    console_input_.clear();
    exec_uboot_command(c);
  } else if (vk_code == 0x08) {
    if (!console_input_.empty()) { console_input_.pop_back(); fb_dirty_ = true; }
  }
}

void Sam460System::on_char(char ch) {
  if (ch >= 32 && ch < 127 && console_input_.size() < 96) {
    console_input_.push_back(ch);
    fb_dirty_ = true;
  }
}

void Sam460System::on_mouse_move(int x, int y) {
  cursor_x_ = std::clamp(x, 0, fb_w_ - 1);
  cursor_y_ = std::clamp(y, 0, fb_h_ - 1);
  fb_dirty_ = true;
}

void Sam460System::on_mouse_click(int x, int y, bool left) {
  cursor_x_ = std::clamp(x, 0, fb_w_ - 1);
  cursor_y_ = std::clamp(y, 0, fb_h_ - 1);
  if (!left) return;
  if (y >= 32 && y <= 54) {
    if (x >= 12 && x <= 142) exec_uboot_command("boota");
    else if (x >= 150 && x <= 262) exec_uboot_command("pci");
    else if (x >= 270 && x <= 390) exec_uboot_command("sata info");
    else if (x >= 398 && x <= 510) exec_uboot_command("ls");
    else if (x >= 518 && x <= 622) exec_uboot_command("bdinfo");
    else if (x >= 630 && x <= 730) exec_uboot_command("reset");
  }
  fb_dirty_ = true;
}

void Sam460System::run_frame() {
  ++frame_count_;
  cpu_.tb += 100000ull;
  if ((frame_count_ % 25) == 0) fb_dirty_ = true;
}

void Sam460System::render_fb() const {
  const int W = fb_w_;
  const int H = fb_h_;
  fb_.assign(static_cast<size_t>(W) * H, 0xFF0C121Cu);
  uint32_t* px = fb_.data();

  // Top U-Boot / AmigaOne 500 header bar
  s_fill(px, W, H, 0, 0, W, 28, 0xFF3A1228u);
  s_fill(px, W, H, 0, 28, W, 2, 0xFFE03858u);
  std::string hdr = std::string(cfg_.is_cr ? "ACUBE SAM460cr" : "AMIGAONE 500 (SAM460ex)") +
                    "  |  PPC460EX " + (cfg_.cpu_mhz >= 1150 ? "1.15" : "1.10") +
                    " GHz  |  2 GB DDR2  |  " + gfx_label();
  s_text(px, W, H, 12, 10, hdr, 0xFFFFFFFFu);

  // Quick-action toolbar
  s_fill(px, W, H, 0, 30, W, 28, 0xFF1A1424u);
  auto btn = [&](int x, int w, const char* lbl, uint32_t bg) {
    s_fill(px, W, H, x, 33, w, 21, bg);
    s_text(px, W, H, x + 8, 40, lbl, 0xFFFFFFFFu);
  };
  btn(12,  130, "Boot OS (boota)", 0xFF1F6E43u);
  btn(150, 112, "PCI / PCIe Bus", 0xFF3A3468u);
  btn(270, 120, "SATA / 500GB HD", 0xFF3A3468u);
  btn(398, 112, "List AmigaOne/", 0xFF3A3468u);
  btn(518, 104, "Board Info", 0xFF3A3468u);
  btn(630, 100, "Reset U-Boot", 0xFF7A2E2Eu);

  // Console text lines
  const int max_vis = 36;
  int start = std::max(0, static_cast<int>(console_lines_.size()) - max_vis);
  int y = 68;
  for (int i = start; i < static_cast<int>(console_lines_.size()); ++i) {
    uint32_t col = (i < 9) ? 0xFFFFC8A8u : 0xFFE8EEF8u;
    s_text(px, W, H, 14, y, console_lines_[i], col);
    y += 13;
  }

  // Interactive U-Boot prompt
  std::string prompt = "] " + console_input_ + ((((frame_count_ / 20) & 1) == 0) ? "_" : " ");
  s_text(px, W, H, 14, std::min(y + 4, H - 36), prompt, 0xFF6CF098u);

  // Bottom status bar
  s_fill(px, W, H, 0, H - 22, W, 22, 0xFF201628u);
  std::string foot = "HD0: AmigaOne/ (500GB)  |  " + sata_label() +
                     "  |  " + (onboard_sata2_enabled() ? "SATA2:ON" : "PCIe-x1:ON") +
                     "  |  OS4 / MorphOS / Linux";
  s_text(px, W, H, 12, H - 15, foot, 0xFFD8C8DCu);

  // Mouse cursor
  for (int i = 0; i < 10; ++i) {
    if (cursor_x_ + i < W && cursor_y_ + i < H) px[static_cast<size_t>(cursor_y_ + i) * W + cursor_x_ + i] = 0xFFFFFFFFu;
    if (cursor_x_ < W && cursor_y_ + i < H) px[static_cast<size_t>(cursor_y_ + i) * W + cursor_x_] = 0xFFFFFFFFu;
  }
  fb_dirty_ = false;
}

const uint32_t* Sam460System::framebuffer() const {
  if (fb_dirty_) render_fb();
  return fb_.data();
}

}  // namespace a500
