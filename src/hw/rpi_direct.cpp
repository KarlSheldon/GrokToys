#include "a500/rpi_direct.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace a500 {
namespace {

// Compact 5x7 uppercase/ASCII bitmap font (covers ASCII 32..126) for crisp RPi 3A+ HDMI rendering.
static const uint8_t kFont5x7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x5F,0x00,0x00}, {0x00,0x07,0x00,0x07,0x00},
    {0x14,0x7F,0x14,0x7F,0x14}, {0x24,0x2A,0x7F,0x2A,0x12}, {0x23,0x13,0x08,0x64,0x62},
    {0x36,0x49,0x55,0x22,0x50}, {0x00,0x05,0x03,0x00,0x00}, {0x00,0x1C,0x22,0x41,0x00},
    {0x00,0x41,0x22,0x1C,0x00}, {0x14,0x08,0x3E,0x08,0x14}, {0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08}, {0x00,0x60,0x60,0x00,0x00},
    {0x20,0x10,0x08,0x04,0x02}, {0x3E,0x51,0x49,0x45,0x3E}, {0x00,0x42,0x7F,0x40,0x00},
    {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4B,0x31}, {0x18,0x14,0x12,0x7F,0x10},
    {0x27,0x45,0x45,0x45,0x39}, {0x3C,0x4A,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1E}, {0x00,0x36,0x36,0x00,0x00},
    {0x00,0x56,0x36,0x00,0x00}, {0x08,0x14,0x22,0x41,0x00}, {0x14,0x14,0x14,0x14,0x14},
    {0x00,0x41,0x22,0x14,0x08}, {0x02,0x01,0x51,0x09,0x06}, {0x32,0x49,0x79,0x41,0x3E},
    {0x7E,0x11,0x11,0x11,0x7E}, {0x7F,0x49,0x49,0x49,0x36}, {0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C}, {0x7F,0x49,0x49,0x49,0x41}, {0x7F,0x09,0x09,0x09,0x01},
    {0x3E,0x41,0x49,0x49,0x7A}, {0x7F,0x08,0x08,0x08,0x7F}, {0x00,0x41,0x7F,0x41,0x00},
    {0x20,0x40,0x41,0x3F,0x01}, {0x7F,0x08,0x14,0x22,0x41}, {0x7F,0x40,0x40,0x40,0x40},
    {0x7F,0x02,0x0C,0x02,0x7F}, {0x7F,0x04,0x08,0x10,0x7F}, {0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06}, {0x3E,0x41,0x51,0x21,0x5E}, {0x7F,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31}, {0x01,0x01,0x7F,0x01,0x01}, {0x3F,0x40,0x40,0x40,0x3F},
    {0x1F,0x20,0x40,0x20,0x1F}, {0x3F,0x40,0x38,0x40,0x3F}, {0x63,0x14,0x08,0x14,0x63},
    {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43}, {0x00,0x7F,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20}, {0x00,0x41,0x41,0x7F,0x00}, {0x04,0x02,0x01,0x02,0x04},
    {0x40,0x40,0x40,0x40,0x40}, {0x00,0x01,0x02,0x04,0x00}, {0x20,0x54,0x54,0x54,0x78},
    {0x7F,0x48,0x44,0x44,0x38}, {0x38,0x44,0x44,0x44,0x20}, {0x38,0x44,0x44,0x48,0x7F},
    {0x38,0x54,0x54,0x54,0x18}, {0x08,0x7E,0x09,0x01,0x02}, {0x0C,0x52,0x52,0x52,0x3E},
    {0x7F,0x08,0x04,0x04,0x78}, {0x00,0x44,0x7D,0x40,0x00}, {0x20,0x40,0x44,0x3D,0x00},
    {0x7F,0x10,0x28,0x44,0x00}, {0x00,0x41,0x7F,0x40,0x00}, {0x7C,0x04,0x18,0x04,0x78},
    {0x7C,0x08,0x04,0x04,0x78}, {0x38,0x44,0x44,0x44,0x38}, {0x7C,0x14,0x14,0x14,0x08},
    {0x08,0x14,0x14,0x18,0x7C}, {0x7C,0x08,0x04,0x04,0x08}, {0x48,0x54,0x54,0x54,0x20},
    {0x04,0x3F,0x44,0x40,0x20}, {0x3C,0x40,0x40,0x20,0x7C}, {0x1C,0x20,0x40,0x20,0x1C},
    {0x3C,0x40,0x30,0x40,0x3C}, {0x44,0x28,0x10,0x28,0x44}, {0x0C,0x50,0x50,0x50,0x3C},
    {0x44,0x64,0x54,0x4C,0x44}, {0x00,0x08,0x36,0x41,0x00}, {0x00,0x00,0x7F,0x00,0x00},
    {0x00,0x41,0x36,0x08,0x00}, {0x08,0x04,0x08,0x10,0x08},
};

uint16_t rd_le16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}
uint32_t rd_le32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
void wr_le32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFu);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
  p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
  p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

std::string to_lower_str(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string trim_str(const std::string& s) {
  size_t a = 0;
  while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
  size_t b = s.size();
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
  return s.substr(a, b - a);
}

void fill_rect(uint32_t* fb, int W, int H, int x, int y, int w, int h, uint32_t col) {
  int x0 = (std::max)(0, x), y0 = (std::max)(0, y);
  int x1 = (std::min)(W, x + w), y1 = (std::min)(H, y + h);
  for (int py = y0; py < y1; ++py) {
    uint32_t* row = fb + static_cast<size_t>(py) * W;
    for (int px = x0; px < x1; ++px) row[px] = col;
  }
}

void draw_rect_outline(uint32_t* fb, int W, int H, int x, int y, int w, int h, uint32_t col) {
  fill_rect(fb, W, H, x, y, w, 1, col);
  fill_rect(fb, W, H, x, y + h - 1, w, 1, col);
  fill_rect(fb, W, H, x, y, 1, h, col);
  fill_rect(fb, W, H, x + w - 1, y, 1, h, col);
}

void draw_text(uint32_t* fb, int W, int H, int x, int y, const std::string& text, uint32_t col, int scale = 1) {
  int cx = x;
  for (unsigned char ch : text) {
    if (ch < 32 || ch > 126) ch = '?';
    const uint8_t* glyph = kFont5x7[ch - 32];
    for (int col_i = 0; col_i < 5; ++col_i) {
      uint8_t bits = glyph[col_i];
      for (int row_i = 0; row_i < 7; ++row_i) {
        if ((bits >> row_i) & 1u) {
          fill_rect(fb, W, H, cx + col_i * scale, y + row_i * scale, scale, scale, col);
        }
      }
    }
    cx += 6 * scale;
    if (cx >= W - 6) break;
  }
}

// Top toolbar buttons layout (y = 32..56)
struct ToolbarBtn {
  int x, y, w, h;
  const char* label;
  int id;
};
static const ToolbarBtn kToolbar[] = {
    {12,  34, 108, 22, "F1:Settings",  0},
    {126, 34, 108, 22, "F2:Terminal",  1},
    {240, 34, 114, 22, "F3:config.txt", 2},
    {364, 34, 98,  22, "Attach SD",    3},
    {468, 34, 92,  22, "Eject SD",     4},
    {566, 34, 106, 22, "Reboot RPi",   5},
    {678, 34, 110, 22, "-> RTG Mode",  6},
};

}  // namespace

RpiDirectConsole::RpiDirectConsole() {
  init_default_settings();
  fb_.assign(static_cast<size_t>(kWidth) * kHeight, 0xFF101622u);
}

void RpiDirectConsole::init_default_settings() {
  settings_ = {
      {"arm_freq",        "ARM Cortex-A53 Clock (MHz)",   "1400",     {"1000", "1200", "1400", "1500"}},
      {"gpu_mem",         "VideoCore IV GPU Memory (MB)", "128",      {"64", "128", "256"}},
      {"hdmi_mode",       "HDMI Direct Resolution",       "800x600",  {"800x600", "1024x768", "1280x720", "1920x1080"}},
      {"emu68_jit_cache", "Emu68 JIT Cache Size (MB)",    "64",       {"16", "32", "64", "128"}},
      {"emu68_fpu",       "Emu68 Hardware FPU",           "1",        {"1", "0"}},
      {"pistorm_rtg",     "VideoCore IV RTG Output",      "1",        {"1", "0"}},
      {"pistorm_wifi",    "BCM43455 Dual-Band WiFi",      "1",        {"1", "0"}},
      {"pistorm_ahi",     "Pi-AHI 16-bit 48kHz Audio",    "1",        {"1", "0"}},
      {"enable_uart",     "Serial UART Debug Console",    "1",        {"1", "0"}},
      {"boot_delay",      "Boot Delay (seconds)",         "0",        {"0", "1", "2", "5"}},
  };
}

void RpiDirectConsole::reset(const std::string& sd_path) {
  init_default_settings();
  term_lines_.clear();
  term_input_.clear();
  selected_setting_ = 0;
  config_scroll_ = 0;
  boot_count_ = 0;
  if (!sd_path.empty()) {
    attach_sd(sd_path);
  } else {
    eject_sd();
  }
}

bool RpiDirectConsole::attach_sd(const std::string& path) {
  std::error_code ec;
  if (path.empty() || !std::filesystem::exists(path, ec)) {
    eject_sd();
    status_banner_ = "SD image not found: " + path;
    dirty_ = true;
    return false;
  }
  sd_path_ = path;
  sd_size_bytes_ = std::filesystem::file_size(path, ec);
  sd_inserted_ = true;
  parse_sd_image();
  sync_settings_from_config_txt();
  ++boot_count_;
  boot_anim_frames_ = 18;
  status_banner_ = "SD attached: " + std::filesystem::path(path).filename().string() +
                   " (" + std::to_string(sd_size_bytes_ / (1024ull * 1024ull)) + " MB)";
  term_lines_.clear();
  log_line("Raspberry Pi 3 Model A+ (BCM2837B0 64-bit Quad Cortex-A53)");
  log_line("PiStorm / Emu68 Direct HDMI Console  |  Boot #" + std::to_string(boot_count_));
  log_line("microSD: " + sd_path_ + " (" + std::to_string(sd_size_bytes_ / (1024ull * 1024ull)) + " MB)");
  if (fat_part_sectors_ > 0) {
    log_line("FAT Boot Partition: LBA " + std::to_string(fat_part_lba_) + " (" +
             std::to_string(fat_part_sectors_ / 2048u) + " MB), " +
             std::to_string(boot_files_.size()) + " boot file(s)");
  }
  if (rdb_part_sectors_ > 0) {
    log_line("Amiga RDB Partition (0x76): LBA " + std::to_string(rdb_part_lba_) + " (" +
             std::to_string(rdb_part_sectors_ / 2048u) + " MB)");
  }
  log_line("Type 'help' for commands, or press F1 for Emu68/raspi-config settings.");
  dirty_ = true;
  return true;
}

void RpiDirectConsole::eject_sd() {
  sd_inserted_ = false;
  sd_path_.clear();
  sd_size_bytes_ = 0;
  fat_part_lba_ = fat_part_sectors_ = 0;
  rdb_part_lba_ = rdb_part_sectors_ = 0;
  boot_files_.clear();
  config_txt_.clear();
  cmdline_txt_.clear();
  status_banner_ = "No microSD card inserted - click [Attach SD] to load an SD image";
  log_line("[SDHCI] microSD card removed. Insert SD card image to boot RPi 3A+.");
  dirty_ = true;
}

void RpiDirectConsole::reboot() {
  if (!sd_inserted_ || sd_path_.empty()) {
    status_banner_ = "Cannot boot: No microSD card inserted!";
    log_line("[BOOT] ERROR: No microSD card detected on mmc0.");
    dirty_ = true;
    return;
  }
  attach_sd(sd_path_);
  status_banner_ = "Raspberry Pi 3A+ rebooted cleanly from microSD (Boot #" + std::to_string(boot_count_) + ")";
  dirty_ = true;
}

void RpiDirectConsole::parse_sd_image() {
  boot_files_.clear();
  config_txt_.clear();
  cmdline_txt_.clear();
  fat_part_lba_ = fat_part_sectors_ = 0;
  rdb_part_lba_ = rdb_part_sectors_ = 0;
  fat_is_fat32_ = false;

  std::ifstream f(sd_path_, std::ios::binary);
  if (!f) return;

  uint8_t sec0[512]{};
  f.read(reinterpret_cast<char*>(sec0), 512);
  if (f.gcount() != 512) return;

  // Check MBR partition table (0x55AA signature)
  if (sec0[510] == 0x55 && sec0[511] == 0xAA) {
    for (int i = 0; i < 4; ++i) {
      const uint8_t* pe = sec0 + 446 + i * 16;
      uint8_t ptype = pe[4];
      uint32_t lba = rd_le32(pe + 8);
      uint32_t cnt = rd_le32(pe + 12);
      if (cnt == 0) continue;
      if ((ptype == 0x06 || ptype == 0x0B || ptype == 0x0C || ptype == 0x0E || ptype == 0x04) && fat_part_sectors_ == 0) {
        fat_part_lba_ = lba;
        fat_part_sectors_ = cnt;
      } else if (ptype == 0x76 && rdb_part_sectors_ == 0) {
        rdb_part_lba_ = lba;
        rdb_part_sectors_ = cnt;
      }
    }
  }
  // If no MBR partition found, check if sector 0 itself is a FAT VBR
  if (fat_part_sectors_ == 0 && (std::memcmp(sec0 + 54, "FAT", 3) == 0 || std::memcmp(sec0 + 82, "FAT", 3) == 0)) {
    fat_part_lba_ = 0;
    fat_part_sectors_ = static_cast<uint32_t>(sd_size_bytes_ / 512u);
  }
  if (fat_part_sectors_ == 0) return;

  uint8_t vbr[512]{};
  f.seekg(static_cast<std::streamoff>(static_cast<uint64_t>(fat_part_lba_) * 512ull), std::ios::beg);
  f.read(reinterpret_cast<char*>(vbr), 512);
  if (f.gcount() != 512) return;

  fat_bytes_per_sec_ = rd_le16(vbr + 11);
  if (fat_bytes_per_sec_ != 512) fat_bytes_per_sec_ = 512;
  fat_sec_per_clus_ = vbr[13] ? vbr[13] : 1;
  fat_reserved_sec_ = rd_le16(vbr + 14);
  fat_num_fats_ = vbr[16] ? vbr[16] : 2;
  fat_root_entries_ = rd_le16(vbr + 17);
  uint16_t fat16_spf = rd_le16(vbr + 22);
  uint32_t fat32_spf = rd_le32(vbr + 36);
  fat_is_fat32_ = (fat16_spf == 0 && fat32_spf != 0);
  fat_sectors_per_fat_ = fat_is_fat32_ ? fat32_spf : fat16_spf;
  fat32_root_cluster_ = fat_is_fat32_ ? rd_le32(vbr + 44) : 0;

  uint32_t root_dir_secs = ((static_cast<uint32_t>(fat_root_entries_) * 32u) + 511u) / 512u;
  fat_root_lba_ = fat_part_lba_ + fat_reserved_sec_ + fat_num_fats_ * fat_sectors_per_fat_;
  fat_data_lba_ = fat_root_lba_ + (fat_is_fat32_ ? 0u : root_dir_secs);

  auto read_file_bytes = [&](uint32_t first_clus, uint32_t sz) -> std::string {
    if (first_clus < 2 || sz == 0 || sz > 262144u) return {};
    uint64_t off = static_cast<uint64_t>(fat_data_lba_ + (first_clus - 2u) * fat_sec_per_clus_) * 512ull;
    if (off + sz > sd_size_bytes_) return {};
    std::string out(sz, '\0');
    f.clear();
    f.seekg(static_cast<std::streamoff>(off), std::ios::beg);
    f.read(&out[0], static_cast<std::streamsize>(sz));
    return out;
  };

  uint32_t dir_lba = fat_is_fat32_ ? (fat_data_lba_ + (fat32_root_cluster_ - 2u) * fat_sec_per_clus_) : fat_root_lba_;
  uint32_t scan_secs = fat_is_fat32_ ? fat_sec_per_clus_ : (std::min)(root_dir_secs, 32u);
  for (uint32_t s = 0; s < scan_secs; ++s) {
    uint8_t dsec[512]{};
    uint64_t sec_off = static_cast<uint64_t>(dir_lba + s) * 512ull;
    f.clear();
    f.seekg(static_cast<std::streamoff>(sec_off), std::ios::beg);
    f.read(reinterpret_cast<char*>(dsec), 512);
    if (f.gcount() != 512) break;
    for (int e = 0; e < 16; ++e) {
      const uint8_t* ent = dsec + e * 32;
      if (ent[0] == 0x00) return;
      if (ent[0] == 0xE5 || (ent[11] & 0x0F) == 0x0F || (ent[11] & 0x08) != 0) continue;
      std::string base(reinterpret_cast<const char*>(ent), 8);
      std::string ext(reinterpret_cast<const char*>(ent + 8), 3);
      while (!base.empty() && base.back() == ' ') base.pop_back();
      while (!ext.empty() && ext.back() == ' ') ext.pop_back();
      std::string name = ext.empty() ? base : (base + "." + ext);
      uint32_t clus = static_cast<uint32_t>(rd_le16(ent + 26)) |
                      (static_cast<uint32_t>(rd_le16(ent + 20)) << 16);
      uint32_t fsz = rd_le32(ent + 28);
      SdFileEntry sfe;
      sfe.name = name;
      sfe.size = fsz;
      sfe.first_cluster = clus;
      sfe.dir_entry_off = static_cast<uint32_t>(sec_off + e * 32);
      boot_files_.push_back(sfe);
      std::string low = to_lower_str(name);
      if (low == "config.txt") {
        config_txt_ = read_file_bytes(clus, fsz);
      } else if (low == "cmdline.txt") {
        cmdline_txt_ = read_file_bytes(clus, fsz);
      }
    }
  }
}

void RpiDirectConsole::sync_settings_from_config_txt() {
  std::istringstream iss(config_txt_);
  std::string line;
  while (std::getline(iss, line)) {
    std::string t = trim_str(line);
    if (t.empty() || t[0] == '#') continue;
    size_t eq = t.find('=');
    if (eq == std::string::npos) continue;
    std::string k = to_lower_str(trim_str(t.substr(0, eq)));
    std::string v = trim_str(t.substr(eq + 1));
    for (auto& st : settings_) {
      if (to_lower_str(st.key) == k) {
        st.value = v;
      }
    }
  }
}

std::string RpiDirectConsole::build_config_txt_from_settings() const {
  std::ostringstream oss;
  oss << "# Raspberry Pi 3A+ / PiStorm Emu68 Configuration (config.txt)\n";
  oss << "arm_64bit=1\n";
  oss << "kernel=Emu68-pistorm32lite\n";
  oss << "initramfs Emu68-pistorm32lite.img followkernel\n";
  for (const auto& st : settings_) {
    oss << st.key << "=" << st.value << "\n";
  }
  return oss.str();
}

bool RpiDirectConsole::save_config_to_sd() {
  if (!sd_inserted_ || sd_path_.empty()) {
    status_banner_ = "Save failed: No SD card attached";
    dirty_ = true;
    return false;
  }
  config_txt_ = build_config_txt_from_settings();
  // Write directly back into the FAT boot partition's CONFIG.TXT entry if present
  for (auto& bf : boot_files_) {
    if (to_lower_str(bf.name) == "config.txt" && bf.first_cluster >= 2) {
      std::fstream f(sd_path_, std::ios::in | std::ios::out | std::ios::binary);
      if (!f) break;
      uint32_t clus_bytes = static_cast<uint32_t>(fat_sec_per_clus_) * 512u;
      std::string payload = config_txt_;
      if (payload.size() > clus_bytes) payload.resize(clus_bytes);
      uint64_t data_off = static_cast<uint64_t>(fat_data_lba_ + (bf.first_cluster - 2u) * fat_sec_per_clus_) * 512ull;
      f.seekp(static_cast<std::streamoff>(data_off), std::ios::beg);
      f.write(payload.data(), static_cast<std::streamsize>(payload.size()));
      // Update directory entry file size (offset +28)
      uint8_t sz_le[4]{};
      wr_le32(sz_le, static_cast<uint32_t>(payload.size()));
      f.seekp(static_cast<std::streamoff>(bf.dir_entry_off + 28u), std::ios::beg);
      f.write(reinterpret_cast<const char*>(sz_le), 4);
      f.flush();
      bf.size = static_cast<uint32_t>(payload.size());
      status_banner_ = "Saved config.txt (" + std::to_string(payload.size()) + " bytes) to SD card!";
      log_line("[SD] Saved config.txt to " + sd_path_);
      dirty_ = true;
      return true;
    }
  }
  status_banner_ = "Updated config.txt in RPi memory (attach FAT boot SD to persist)";
  dirty_ = true;
  return true;
}

void RpiDirectConsole::log_line(const std::string& line) {
  term_lines_.push_back(line);
  if (term_lines_.size() > 64) {
    term_lines_.erase(term_lines_.begin(), term_lines_.begin() + (term_lines_.size() - 64));
  }
  dirty_ = true;
}

void RpiDirectConsole::exec_terminal_command(const std::string& raw_cmd) {
  std::string cmd = trim_str(raw_cmd);
  log_line("pi@pistorm-rpi3:~ $ " + cmd);
  if (cmd.empty()) return;
  std::string low = to_lower_str(cmd);
  if (low == "help") {
    log_line("Commands: ls, cat config.txt, cat cmdline.txt, set <k>=<v>, save,");
    log_line("          sdinfo, emu68, raspi-config, install, eject, reboot, clear");
  } else if (low == "clear" || low == "cls") {
    term_lines_.clear();
  } else if (low == "ls" || low == "dir") {
    if (!sd_inserted_) {
      log_line("No microSD card inserted.");
    } else if (boot_files_.empty()) {
      log_line("(No FAT boot files found on SD card)");
    } else {
      for (const auto& bf : boot_files_) {
        log_line("  " + bf.name + "   (" + std::to_string(bf.size) + " bytes)");
      }
    }
  } else if (low == "cat config.txt") {
    std::istringstream iss(config_txt_.empty() ? build_config_txt_from_settings() : config_txt_);
    std::string l;
    while (std::getline(iss, l)) log_line("  " + trim_str(l));
  } else if (low == "cat cmdline.txt") {
    log_line("  " + (cmdline_txt_.empty() ? std::string("(empty)") : trim_str(cmdline_txt_)));
  } else if (low.rfind("set ", 0) == 0) {
    std::string kv = trim_str(cmd.substr(4));
    size_t eq = kv.find('=');
    if (eq == std::string::npos) {
      log_line("Usage: set <key>=<value>  (e.g. set arm_freq=1500)");
    } else {
      std::string k = to_lower_str(trim_str(kv.substr(0, eq)));
      std::string v = trim_str(kv.substr(eq + 1));
      bool found = false;
      for (auto& st : settings_) {
        if (to_lower_str(st.key) == k) {
          st.value = v;
          found = true;
        }
      }
      if (!found) settings_.push_back({k, k, v, {v}});
      save_config_to_sd();
    }
  } else if (low == "save") {
    save_config_to_sd();
  } else if (low == "sdinfo") {
    if (!sd_inserted_) {
      log_line("SD Status: EJECTED (no card present)");
    } else {
      log_line("SD Path: " + sd_path_);
      log_line("SD Size: " + std::to_string(sd_size_bytes_) + " bytes (" +
               std::to_string(sd_size_bytes_ / (1024ull * 1024ull)) + " MB)");
      log_line("FAT Boot: LBA " + std::to_string(fat_part_lba_) + " (" + std::to_string(fat_part_sectors_) + " secs)");
      log_line("Amiga RDB (0x76): LBA " + std::to_string(rdb_part_lba_) + " (" + std::to_string(rdb_part_sectors_) + " secs)");
    }
  } else if (low == "emu68") {
    log_line("PiStorm / Emu68 v1.1  |  RPi 3A+ BCM2837B0 64-bit ARMv8");
    log_line("VideoCore IV RTG + BCM43455 WiFi + Pi-AHI Audio + brcm-sdhc");
  } else if (low == "raspi-config" || low == "settings") {
    tab_ = Tab::Settings;
  } else if (low == "install") {
    init_default_settings();
    save_config_to_sd();
    log_line("[INSTALL] Default PiStorm + Emu68 config.txt installed to microSD.");
  } else if (low == "eject") {
    eject_sd();
  } else if (low == "reboot") {
    reboot();
  } else {
    log_line("bash: " + cmd + ": command not found (type 'help')");
  }
  dirty_ = true;
}

RpiDirectConsole::HostAction RpiDirectConsole::on_mouse_move(int x, int y) {
  cursor_x_ = std::clamp(x, 0, kWidth - 1);
  cursor_y_ = std::clamp(y, 0, kHeight - 1);
  cursor_visible_ = true;
  dirty_ = true;
  return HostAction::None;
}

RpiDirectConsole::HostAction RpiDirectConsole::on_mouse_click(int x, int y, bool left) {
  cursor_x_ = std::clamp(x, 0, kWidth - 1);
  cursor_y_ = std::clamp(y, 0, kHeight - 1);
  if (!left) return HostAction::None;

  // Check top toolbar buttons
  for (const auto& b : kToolbar) {
    if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) {
      if (b.id == 0) { tab_ = Tab::Settings; dirty_ = true; return HostAction::None; }
      if (b.id == 1) { tab_ = Tab::Terminal; dirty_ = true; return HostAction::None; }
      if (b.id == 2) { tab_ = Tab::ConfigTxt; dirty_ = true; return HostAction::None; }
      if (b.id == 3) { return HostAction::RequestAttachSd; }
      if (b.id == 4) { eject_sd(); return HostAction::None; }
      if (b.id == 5) { reboot(); return HostAction::None; }
      if (b.id == 6) { return HostAction::SwitchToRtg; }
    }
  }

  // If no SD card is inserted, check big center [Attach SD Card Image] button
  if (!sd_inserted_ && tab_ == Tab::Settings && x >= 260 && x <= 540 && y >= 310 && y <= 350) {
    return HostAction::RequestAttachSd;
  }

  if (tab_ == Tab::Settings && sd_inserted_) {
    // Settings list rows: y = 110 + i * 32
    for (int i = 0; i < static_cast<int>(settings_.size()); ++i) {
      int ry = 110 + i * 32;
      if (x >= 28 && x <= 772 && y >= ry && y < ry + 28) {
        selected_setting_ = i;
        auto& st = settings_[i];
        if (!st.choices.empty()) {
          auto it = std::find(st.choices.begin(), st.choices.end(), st.value);
          size_t next_i = (it == st.choices.end()) ? 0 : ((static_cast<size_t>(it - st.choices.begin()) + 1) % st.choices.size());
          st.value = st.choices[next_i];
          status_banner_ = "Changed " + st.key + " = " + st.value + " (click Save to write to SD)";
        }
        dirty_ = true;
        return HostAction::None;
      }
    }
    // Bottom action buttons: [Save config.txt to SD] (40..280, y=460..492), [Reboot RPi 3A+] (300..500, y=460..492)
    if (x >= 40 && x <= 280 && y >= 460 && y <= 492) {
      save_config_to_sd();
      return HostAction::None;
    }
    if (x >= 300 && x <= 500 && y >= 460 && y <= 492) {
      reboot();
      return HostAction::None;
    }
    if (x >= 520 && x <= 760 && y >= 460 && y <= 492) {
      return HostAction::SwitchToRtg;
    }
  }
  dirty_ = true;
  return HostAction::None;
}

RpiDirectConsole::HostAction RpiDirectConsole::on_key_down(int vk_code) {
  // Windows VK codes: F1=0x70, F2=0x71, F3=0x72, F4=0x73, F5=0x74, Up=0x26, Down=0x28, Left=0x25, Right=0x27, Enter=0x0D, Back=0x08, Esc=0x1B
  if (vk_code == 0x70) { tab_ = Tab::Settings; dirty_ = true; return HostAction::None; }
  if (vk_code == 0x71) { tab_ = Tab::Terminal; dirty_ = true; return HostAction::None; }
  if (vk_code == 0x72) { tab_ = Tab::ConfigTxt; dirty_ = true; return HostAction::None; }
  if (vk_code == 0x73) { return HostAction::RequestAttachSd; }
  if (vk_code == 0x74) { reboot(); return HostAction::None; }
  if (vk_code == 0x1B) { return HostAction::SwitchToRtg; }

  if (tab_ == Tab::Settings && !settings_.empty()) {
    if (vk_code == 0x26) {  // Up
      selected_setting_ = (selected_setting_ + static_cast<int>(settings_.size()) - 1) % static_cast<int>(settings_.size());
      dirty_ = true;
    } else if (vk_code == 0x28) {  // Down
      selected_setting_ = (selected_setting_ + 1) % static_cast<int>(settings_.size());
      dirty_ = true;
    } else if (vk_code == 0x25 || vk_code == 0x27 || vk_code == 0x0D || vk_code == 0x20) {  // Left/Right/Enter/Space
      auto& st = settings_[selected_setting_];
      if (!st.choices.empty()) {
        auto it = std::find(st.choices.begin(), st.choices.end(), st.value);
        size_t idx = (it == st.choices.end()) ? 0 : static_cast<size_t>(it - st.choices.begin());
        idx = (vk_code == 0x25) ? ((idx + st.choices.size() - 1) % st.choices.size()) : ((idx + 1) % st.choices.size());
        st.value = st.choices[idx];
        status_banner_ = "Changed " + st.key + " = " + st.value + " (press S to save to SD)";
        dirty_ = true;
      }
    }
  } else if (tab_ == Tab::Terminal) {
    if (vk_code == 0x08 && !term_input_.empty()) {  // Backspace
      term_input_.pop_back();
      dirty_ = true;
    } else if (vk_code == 0x0D) {  // Enter
      std::string cmd = term_input_;
      term_input_.clear();
      exec_terminal_command(cmd);
    }
  } else if (tab_ == Tab::ConfigTxt) {
    if (vk_code == 0x26 && config_scroll_ > 0) { --config_scroll_; dirty_ = true; }
    if (vk_code == 0x28) { ++config_scroll_; dirty_ = true; }
  }
  return HostAction::None;
}

RpiDirectConsole::HostAction RpiDirectConsole::on_char(char ch) {
  if (tab_ == Tab::Terminal) {
    if (ch >= 32 && ch <= 126 && term_input_.size() < 78) {
      term_input_.push_back(ch);
      dirty_ = true;
    }
  } else if (tab_ == Tab::Settings || tab_ == Tab::ConfigTxt) {
    if (ch == 's' || ch == 'S') {
      save_config_to_sd();
    } else if (ch == 'r' || ch == 'R') {
      reboot();
    } else if (ch == 'e' || ch == 'E') {
      eject_sd();
    }
  }
  return HostAction::None;
}

void RpiDirectConsole::tick_frame() {
  ++blink_frames_;
  if (boot_anim_frames_ > 0) {
    --boot_anim_frames_;
    dirty_ = true;
  } else if ((blink_frames_ % 30) == 0 && tab_ == Tab::Terminal) {
    dirty_ = true;
  }
}

const uint32_t* RpiDirectConsole::framebuffer() const {
  if (dirty_ || fb_.size() != static_cast<size_t>(kWidth) * kHeight) {
    render();
    dirty_ = false;
  }
  return fb_.data();
}

void RpiDirectConsole::render() const {
  fb_.assign(static_cast<size_t>(kWidth) * kHeight, 0xFF0E1420u);
  uint32_t* px = fb_.data();

  // Top Raspberry Pi 3A+ Direct HDMI header bar
  fill_rect(px, kWidth, kHeight, 0, 0, kWidth, 28, 0xFF7B113Au);
  draw_text(px, kWidth, kHeight, 12, 9, "RASPBERRY PI 3 MODEL A+ DIRECT HDMI  |  PISTORM / EMU68 SETUP", 0xFFFFFFFFu, 1);
  std::string sd_tag = sd_inserted_ ? "SD: INSERTED" : "SD: EJECTED";
  draw_text(px, kWidth, kHeight, 690, 9, sd_tag, sd_inserted_ ? 0xFF88FF99u : 0xFFFF8888u, 1);

  // Interactive Toolbar
  fill_rect(px, kWidth, kHeight, 0, 28, kWidth, 34, 0xFF1A2233u);
  for (const auto& b : kToolbar) {
    bool active = (b.id == static_cast<int>(tab_));
    uint32_t bg = active ? 0xFFC51A4Au : (b.id == 6 ? 0xFF1F5E78u : 0xFF28344Au);
    fill_rect(px, kWidth, kHeight, b.x, b.y, b.w, b.h, bg);
    draw_rect_outline(px, kWidth, kHeight, b.x, b.y, b.w, b.h, active ? 0xFFFFFFFFu : 0xFF566B8Eu);
    draw_text(px, kWidth, kHeight, b.x + 8, b.y + 7, b.label, 0xFFFFFFFFu, 1);
  }

  // Body area (y = 66..560)
  if (boot_anim_frames_ > 0) {
    // Classic 4-core Raspberry Pi rainbow/boot splash
    fill_rect(px, kWidth, kHeight, 40, 90, 720, 400, 0xFF080B10u);
    for (int core = 0; core < 4; ++core) {
      fill_rect(px, kWidth, kHeight, 60 + core * 44, 108, 32, 32, 0xFFC51A4Au);
      fill_rect(px, kWidth, kHeight, 68 + core * 44, 102, 16, 8, 0xFF55BB44u);
    }
    draw_text(px, kWidth, kHeight, 60, 160, "Raspberry Pi 3 Model A+ (BCM2837B0 ARMv8 Quad-Core)", 0xFFFFFFFFu, 1);
    draw_text(px, kWidth, kHeight, 60, 180, "Initializing VideoCore IV Direct HDMI + microSDHCI...", 0xFF88DDFFu, 1);
    draw_text(px, kWidth, kHeight, 60, 200, "Reading " + sd_path_, 0xFFAAFFAAu, 1);
  } else if (!sd_inserted_ && tab_ != Tab::Terminal) {
    fill_rect(px, kWidth, kHeight, 120, 150, 560, 240, 0xFF181F2Eu);
    draw_rect_outline(px, kWidth, kHeight, 120, 150, 560, 240, 0xFFFF6666u);
    draw_text(px, kWidth, kHeight, 220, 180, "NO MICROSD CARD INSERTED", 0xFFFF8888u, 2);
    draw_text(px, kWidth, kHeight, 160, 230, "Raspberry Pi 3A+ requires an SD card image (.img/.vhd/.raw)", 0xFFDDDDDDu, 1);
    draw_text(px, kWidth, kHeight, 160, 252, "with FAT boot partition (Emu68 / PiStorm OS / config.txt).", 0xFFDDDDDDu, 1);
    fill_rect(px, kWidth, kHeight, 260, 310, 280, 40, 0xFFC51A4Au);
    draw_rect_outline(px, kWidth, kHeight, 260, 310, 280, 40, 0xFFFFFFFFu);
    draw_text(px, kWidth, kHeight, 316, 326, "Click to Attach SD Card Image", 0xFFFFFFFFu, 1);
  } else if (tab_ == Tab::Settings) {
    draw_text(px, kWidth, kHeight, 28, 76, "PiStorm / Emu68 / Raspberry Pi 3A+ Configuration (Arrow keys or Click to change)", 0xFF99CCFFu, 1);
    for (int i = 0; i < static_cast<int>(settings_.size()); ++i) {
      int ry = 110 + i * 32;
      bool sel = (i == selected_setting_);
      fill_rect(px, kWidth, kHeight, 28, ry, 744, 28, sel ? 0xFF284870u : 0xFF161E2Eu);
      draw_rect_outline(px, kWidth, kHeight, 28, ry, 744, 28, sel ? 0xFF77CCFFu : 0xFF2A3852u);
      draw_text(px, kWidth, kHeight, 40, ry + 10, settings_[i].label, sel ? 0xFFFFFFFFu : 0xFFCCDDEE, 1);
      draw_text(px, kWidth, kHeight, 440, ry + 10, settings_[i].key + " =", 0xFF88AACC, 1);
      draw_text(px, kWidth, kHeight, 600, ry + 10, "[ " + settings_[i].value + " ]", sel ? 0xFFFFFF66u : 0xFF88FF99u, 1);
    }
    // Bottom action buttons
    fill_rect(px, kWidth, kHeight, 40, 460, 240, 32, 0xFF1E6E3Eu);
    draw_rect_outline(px, kWidth, kHeight, 40, 460, 240, 32, 0xFF88FFAAu);
    draw_text(px, kWidth, kHeight, 72, 472, "[S] Save config.txt to SD", 0xFFFFFFFFu, 1);

    fill_rect(px, kWidth, kHeight, 300, 460, 200, 32, 0xFF8A2B48u);
    draw_rect_outline(px, kWidth, kHeight, 300, 460, 200, 32, 0xFFFF99BBu);
    draw_text(px, kWidth, kHeight, 336, 472, "[R] Reboot RPi 3A+", 0xFFFFFFFFu, 1);

    fill_rect(px, kWidth, kHeight, 520, 460, 240, 32, 0xFF1F5E78u);
    draw_rect_outline(px, kWidth, kHeight, 520, 460, 240, 32, 0xFF88DDFFu);
    draw_text(px, kWidth, kHeight, 548, 472, "[Esc] Switch Back to RTG", 0xFFFFFFFFu, 1);

    draw_text(px, kWidth, kHeight, 40, 514, "SD Image: " + sd_path_, 0xFFAABBCCu, 1);
    draw_text(px, kWidth, kHeight, 40, 532, "Boot Files: " + std::to_string(boot_files_.size()) +
              "  |  Keys: F1=Settings F2=Terminal F3=config.txt F4=Attach SD F5=Reboot", 0xFF7799BBu, 1);
  } else if (tab_ == Tab::Terminal) {
    fill_rect(px, kWidth, kHeight, 16, 70, 768, 488, 0xFF090D14u);
    draw_rect_outline(px, kWidth, kHeight, 16, 70, 768, 488, 0xFF334466u);
    const int max_rows = 24;
    int start = (static_cast<int>(term_lines_.size()) > max_rows) ? (static_cast<int>(term_lines_.size()) - max_rows) : 0;
    int y = 82;
    for (int i = start; i < static_cast<int>(term_lines_.size()); ++i) {
      draw_text(px, kWidth, kHeight, 26, y, term_lines_[i], 0xFFCCEEDDu, 1);
      y += 18;
    }
    std::string prompt = "pi@pistorm-rpi3:~ $ " + term_input_ + (((blink_frames_ / 30) & 1) ? "_" : " ");
    draw_text(px, kWidth, kHeight, 26, 532, prompt, 0xFF66FF88u, 1);
  } else if (tab_ == Tab::ConfigTxt) {
    fill_rect(px, kWidth, kHeight, 16, 70, 768, 488, 0xFF0E131Eu);
    draw_rect_outline(px, kWidth, kHeight, 16, 70, 768, 488, 0xFF445577u);
    draw_text(px, kWidth, kHeight, 26, 80, "config.txt on microSD (Up/Down scroll, S=Save, F1=Settings):", 0xFF99CCFFu, 1);
    std::istringstream iss(config_txt_.empty() ? build_config_txt_from_settings() : config_txt_);
    std::string l;
    int line_no = 0;
    int y = 104;
    while (std::getline(iss, l)) {
      if (line_no++ < config_scroll_) continue;
      if (y > 536) break;
      draw_text(px, kWidth, kHeight, 26, y, trim_str(l), 0xFFE0E8F0u, 1);
      y += 16;
    }
  }

  // Bottom status bar
  fill_rect(px, kWidth, kHeight, 0, 568, kWidth, 32, 0xFF151C2Au);
  draw_text(px, kWidth, kHeight, 12, 579, status_banner_, 0xFFFFDD88u, 1);

  // Crisp mouse arrow cursor
  if (cursor_visible_) {
    for (int dy = 0; dy < 14; ++dy) {
      for (int dx = 0; dx <= dy && dx < 10; ++dx) {
        int px_x = cursor_x_ + dx;
        int px_y = cursor_y_ + dy;
        if (px_x >= 0 && px_x < kWidth && px_y >= 0 && px_y < kHeight) {
          bool border = (dx == 0 || dx == dy || dy == 13);
          px[static_cast<size_t>(px_y) * kWidth + px_x] = border ? 0xFF000000u : 0xFFFFFFFFu;
        }
      }
    }
  }
}

}  // namespace a500
