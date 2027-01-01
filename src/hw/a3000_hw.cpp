#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <mmsystem.h>
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "winmm.lib")
#endif

#include "a500/a3000_hw.hpp"
#include "a500/disk_image.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace a500 {

void ScsiTape::attach(const std::string& path) {
  path_ = path;
  enabled_ = true;
  data_.clear();
  marks_.clear();
  pos_ = 0;
  mark_idx_ = 0;
  dirty_ = false;
  if (!path_.empty()) {
    std::ifstream in(path_, std::ios::binary);
    if (in) {
      in.seekg(0, std::ios::end);
      std::streamoff len = in.tellg();
      in.seekg(0, std::ios::beg);
      if (len > 0) {
        std::vector<uint8_t> raw(static_cast<size_t>(len));
        in.read(reinterpret_cast<char*>(raw.data()), len);
        auto r32le = [&](size_t off) -> uint32_t {
          return static_cast<uint32_t>(raw[off]) | (static_cast<uint32_t>(raw[off + 1]) << 8) |
                 (static_cast<uint32_t>(raw[off + 2]) << 16) | (static_cast<uint32_t>(raw[off + 3]) << 24);
        };
        // Auto-detect SIMH .tap format: [4-byte LE len][data][even-pad][4-byte LE len], 0 = filemark.
        bool is_simh_tap = false;
        if (raw.size() >= 12) {
          uint32_t rec0 = r32le(0);
          size_t padded0 = (static_cast<size_t>(rec0) + 1u) & ~size_t(1);
          if (rec0 > 0 && rec0 <= 0x100000u && 8u + padded0 <= raw.size() && r32le(4u + padded0) == rec0) {
            is_simh_tap = true;
          }
        }
        if (is_simh_tap) {
          size_t off = 0;
          while (off + 4 <= raw.size()) {
            uint32_t rlen = r32le(off);
            off += 4;
            if (rlen == 0) {
              marks_.push_back(data_.size());
              continue;
            }
            if (rlen >= 0xFFFFFFFEu) break;
            size_t padded = (static_cast<size_t>(rlen) + 1u) & ~size_t(1);
            if (off + padded + 4 > raw.size()) break;
            data_.insert(data_.end(), raw.begin() + off, raw.begin() + off + rlen);
            off += padded + 4;
          }
        } else {
          data_ = std::move(raw);
        }
      }
    }
  }
  reset();
}

void ScsiTape::reset() {
  pos_ = 0;
  mark_idx_ = 0;
  std::memset(sense_, 0, sizeof(sense_));
  sense_[0] = 0x70;
  sense_[7] = 10;
  sense_[9] = 0x08;
}

bool ScsiTape::save() {
  if (!enabled_ || path_.empty() || !dirty_) return false;
  std::error_code ec;
  auto parent = std::filesystem::path(path_).parent_path();
  if (!parent.empty()) std::filesystem::create_directories(parent, ec);
  std::ofstream out(path_, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  if (!data_.empty()) {
    out.write(reinterpret_cast<const char*>(data_.data()), static_cast<std::streamsize>(data_.size()));
  }
  if (!out.good()) return false;
  dirty_ = false;
  return true;
}

uint8_t ScsiTape::exec_cdb(const uint8_t* cdb, int cdb_len, const uint8_t* data_out, size_t out_len,
                           std::vector<uint8_t>& data_in) {
  data_in.clear();
  if (!enabled_ || !cdb || cdb_len < 6) return 2;

  const uint8_t op = cdb[0];
  if (op != 0x03) {
    std::memset(sense_, 0, sizeof(sense_));
    sense_[0] = 0x70;
    sense_[7] = 10;
    if (pos_ == 0) sense_[9] |= 0x08;
  }
  switch (op) {
    case 0x00:  // TEST UNIT READY
      return 0;
    case 0x01:  // REWIND
      pos_ = 0;
      mark_idx_ = 0;
      sense_[9] |= 0x08;
      return 0;
    case 0x03:  // REQUEST SENSE
      if (pos_ == 0) sense_[9] |= 0x08;
      data_in.assign(sense_, sense_ + std::min<size_t>(18, cdb[4] ? cdb[4] : 18));
      std::memset(sense_, 0, sizeof(sense_));
      sense_[0] = 0x70;
      sense_[7] = 10;
      if (pos_ == 0) sense_[9] |= 0x08;
      return 0;
    case 0x08: {  // READ(6)
      uint32_t count = (static_cast<uint32_t>(cdb[2]) << 16) | (static_cast<uint32_t>(cdb[3]) << 8) | cdb[4];
      size_t bytes = (cdb[1] & 1u) ? static_cast<size_t>(count) * 512u : static_cast<size_t>(count);
      if (mark_idx_ < marks_.size() && pos_ + bytes > marks_[mark_idx_]) {
        size_t avail = (pos_ < marks_[mark_idx_]) ? (marks_[mark_idx_] - pos_) : 0u;
        if (avail > 0) {
          data_in.assign(data_.begin() + pos_, data_.begin() + pos_ + avail);
          pos_ += avail;
        }
        ++mark_idx_;
        uint32_t resid = (cdb[1] & 1u) ? static_cast<uint32_t>((bytes - avail) / 512u)
                                       : static_cast<uint32_t>(bytes - avail);
        std::memset(sense_, 0, sizeof(sense_));
        sense_[0] = 0xF0;
        sense_[2] = 0x80;  // Filemark
        sense_[3] = static_cast<uint8_t>((resid >> 24) & 0xFF);
        sense_[4] = static_cast<uint8_t>((resid >> 16) & 0xFF);
        sense_[5] = static_cast<uint8_t>((resid >> 8) & 0xFF);
        sense_[6] = static_cast<uint8_t>(resid & 0xFF);
        sense_[7] = 10;
        sense_[8] = 0x01;  // FIL
        if (pos_ == 0) sense_[9] |= 0x08;
        sense_[12] = 0x00;
        sense_[13] = 0x01;
        return 2;
      }
      size_t limit = (mark_idx_ < marks_.size()) ? marks_[mark_idx_] : data_.size();
      if (pos_ >= limit) {
        std::memset(sense_, 0, sizeof(sense_));
        sense_[0] = 0xF0;
        sense_[2] = 0x40;  // EOM
        sense_[3] = static_cast<uint8_t>((count >> 24) & 0xFF);
        sense_[4] = static_cast<uint8_t>((count >> 16) & 0xFF);
        sense_[5] = static_cast<uint8_t>((count >> 8) & 0xFF);
        sense_[6] = static_cast<uint8_t>(count & 0xFF);
        sense_[7] = 10;
        sense_[8] = 0x08;  // eom
        if (pos_ == 0) sense_[9] |= 0x08;
        sense_[12] = 0x00;
        sense_[13] = 0x02;
        return 2;
      }
      size_t avail = std::min(bytes, limit - pos_);
      data_in.assign(data_.begin() + pos_, data_.begin() + pos_ + avail);
      pos_ += avail;
      return 0;
    }
    case 0x0A: {  // WRITE(6)
      if (wp_) {
        sense_[2] = 0x07;  // DATA PROTECT
        return 2;
      }
      size_t n = out_len;
      if (pos_ + n > data_.size()) data_.resize(pos_ + n, 0);
      if (n > 0 && data_out) std::memcpy(data_.data() + pos_, data_out, n);
      pos_ += n;
      dirty_ = true;
      return 0;
    }
    case 0x10: {  // WRITE FILEMARKS
      uint32_t count = (static_cast<uint32_t>(cdb[2]) << 16) | (static_cast<uint32_t>(cdb[3]) << 8) | cdb[4];
      for (uint32_t i = 0; i < count; ++i) marks_.push_back(pos_);
      save();
      return 0;
    }
    case 0x11: {  // SPACE
      uint8_t code = cdb[1] & 0x03u;
      int32_t count = static_cast<int32_t>(
          (static_cast<uint32_t>(cdb[2]) << 16) | (static_cast<uint32_t>(cdb[3]) << 8) | cdb[4]);
      if (count & 0x00800000) count |= static_cast<int32_t>(0xFF000000u);
      if (code == 0) {
        size_t delta = static_cast<size_t>(std::abs(count)) * 512u;
        pos_ = (count >= 0) ? std::min(data_.size(), pos_ + delta) : (pos_ > delta ? pos_ - delta : 0);
      } else if (code == 1) {
        while (count > 0 && mark_idx_ < marks_.size()) {
          pos_ = marks_[mark_idx_++];
          --count;
        }
        while (count < 0 && mark_idx_ > 0) {
          pos_ = marks_[--mark_idx_];
          ++count;
        }
      } else if (code == 3) {
        pos_ = data_.size();
        mark_idx_ = marks_.size();
      }
      return 0;
    }
    case 0x12: {  // INQUIRY (Sequential-Access Device type 0x01)
      size_t len = std::max<size_t>(36, cdb[4]);
      data_in.assign(len, 0);
      data_in[0] = 0x01;  // Sequential-Access (Tape)
      data_in[1] = 0x80;  // Removable
      data_in[2] = 0x02;  // SCSI-2
      data_in[3] = 0x02;
      data_in[4] = 31;
      std::memcpy(data_in.data() + 8, "COMMODOR", 8);
      std::memcpy(data_in.data() + 16, "A3000UX-TAPE    ", 16);
      std::memcpy(data_in.data() + 32, "1.00", 4);
      if (data_in.size() > cdb[4] && cdb[4] > 0) data_in.resize(cdb[4]);
      return 0;
    }
    case 0x15:  // MODE SELECT(6)
    case 0x16:  // RESERVE
    case 0x17:  // RELEASE
    case 0x19:  // ERASE
    case 0x1E:  // PREVENT/ALLOW MEDIUM REMOVAL
      return 0;
    case 0x1A: {  // MODE SENSE(6)
      data_in = {0x0B, 0x00, static_cast<uint8_t>(wp_ ? 0x80 : 0x00), 0x08,
                 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00};
      return 0;
    }
    case 0x1B:  // LOAD/UNLOAD
      if ((cdb[4] & 1u) == 0) save();
      pos_ = 0;
      mark_idx_ = 0;
      sense_[9] |= 0x08;
      return 0;
    default:
      sense_[2] = 0x05;  // ILLEGAL REQUEST
      return 2;
  }
}

void A3000Scsi::reset(bool is_a3000) {
  enabled_ = is_a3000;
  ramsey_ctrl_ = 0x08;
  sdmac_istr_ = 0;
  sdmac_cntr_ = 0;
  sdmac_acr_ = 0;
  wd_sasr_ = 0;
  wd_aux_ = 0;
  std::memset(wd_regs_, 0, sizeof(wd_regs_));
  std::memset(wd_cdb_, 0, sizeof(wd_cdb_));
  wd_regs_[0x00] = 0x07;  // Host SCSI ID 7
  wd_regs_[0x17] = 0x00;  // SCSI status idle
  wd_buf_.clear();
  wd_pos_ = 0;
  tape_.reset();
}

void A3000Scsi::exec_wd_cmd(uint8_t cmd) {
  wd_regs_[0x18] = cmd;
  if (cmd == 0x00) {  // Reset WD33C93A
    wd_regs_[0x17] = 0x00;
    wd_sasr_ = 0x00;
    sdmac_istr_ |= 0x08u;
  } else if (cmd == 0x08 || cmd == 0x09) {  // Select + Transfer
    uint8_t target = wd_regs_[0x15] & 7u;
    int cdb_len = (wd_cdb_[0] >= 0x20u && wd_cdb_[0] < 0x60u) ? 10 : 6;
    if (target == 2 && mo_ && mo_->enabled()) {
      uint8_t st = mo_->exec_cdb(wd_cdb_, cdb_len, nullptr, 0, wd_buf_);
      wd_pos_ = 0;
      wd_regs_[0x1F] = st;
      wd_regs_[0x17] = 0x16;
    } else if (target == 4 && tape_.attached()) {
      uint8_t st = tape_.exec_cdb(wd_cdb_, 6, nullptr, 0, wd_buf_);
      wd_pos_ = 0;
      wd_regs_[0x1F] = st;
      wd_regs_[0x17] = 0x16;  // Select & Transfer complete
    } else {
      wd_regs_[0x17] = 0x42;  // Selection timeout
    }
    sdmac_istr_ |= 0x08u;
  } else {
    wd_regs_[0x17] = 0x85;  // Command complete
    sdmac_istr_ |= 0x08u;
  }
}

uint8_t A3000Scsi::read8(uint32_t addr) {
  if (!enabled_) return 0xFF;
  if ((addr & 0xFFFF00u) == 0xDE0000u) {
    uint32_t off = addr & 0xFFu;
    if (off == 0x00u) return static_cast<uint8_t>(0x80u | (buster_rev_ & 0x7Fu));  // Fat Gary TOUT (bit 7=1) + Super Buster rev
    if (off == 0x02u) return 0x00u;        // Fat Gary cold power-on status (bit 7 = 0)
    if (off == 0x03u) return ramsey_ctrl_;
    if (off == 0x43u) return ramsey_rev_;  // Ramsey revision ($0D = Ramsey-04, $0F = Ramsey-07)
    return 0xFF;
  }
  uint32_t off = addr & 0xFFu;
  if (off == 0x41u) return wd_sasr_;
  if (off == 0x43u || off == 0x47u) {
    uint8_t r = wd_sasr_ & 0x1Fu;
    if (r == 0x19u) {  // WD_DATA
      uint8_t v = (wd_pos_ < wd_buf_.size()) ? wd_buf_[wd_pos_++] : 0;
      return v;
    }
    uint8_t v = wd_regs_[r];
    if (wd_sasr_ != 0x1Fu && wd_sasr_ != 0x19u) wd_sasr_ = (wd_sasr_ + 1) & 0x1Fu;
    return v;
  }
  if (off == 0x00u) return sdmac_rev_;  // Super DMAC revision ($02 = SDMAC-02, $04 = SDMAC-04)
  if (off == 0x01u) return static_cast<uint8_t>(sdmac_istr_);
  if (off == 0x03u) return static_cast<uint8_t>(sdmac_cntr_);
  return 0;
}

void A3000Scsi::write8(uint32_t addr, uint8_t value) {
  if (!enabled_) return;
  if ((addr & 0xFFFF00u) == 0xDE0000u) {
    if ((addr & 0xFFu) == 0x03u) ramsey_ctrl_ = value;
    return;
  }
  uint32_t off = addr & 0xFFu;
  if (off == 0x41u) {
    wd_sasr_ = value & 0x1Fu;
    return;
  }
  if (off == 0x43u || off == 0x47u) {
    uint8_t r = wd_sasr_ & 0x1Fu;
    if (r >= 0x03u && r <= 0x0Eu) wd_cdb_[r - 0x03u] = value;
    if (r == 0x18u) {
      exec_wd_cmd(value);
    } else {
      wd_regs_[r] = value;
      if (wd_sasr_ != 0x1Fu && wd_sasr_ != 0x19u) wd_sasr_ = (wd_sasr_ + 1) & 0x1Fu;
    }
    return;
  }
  if (off == 0x03u) sdmac_cntr_ = value;
  if (off == 0x0Au) sdmac_istr_ &= ~0x08u;  // Clear INT
}

uint16_t A3000Scsi::read16(uint32_t addr) {
  return static_cast<uint16_t>((static_cast<uint16_t>(read8(addr)) << 8) | read8(addr + 1));
}

void A3000Scsi::write16(uint32_t addr, uint16_t value) {
  write8(addr, static_cast<uint8_t>(value >> 8));
  write8(addr + 1, static_cast<uint8_t>(value));
}

void A2410Tiga::reset(bool enabled) {
  enabled_ = enabled;
  configured_ = false;
  base_addr_ = 0;
  cfg_hi_ = 0;
  cfg_lo_ = 0;
  hst_addr_ = 0;
  hst_ctl_ = 0x0100;
  if (enabled_) {
    vram_.assign(1024u * 1024u, 0);
    for (int i = 0; i < 256; ++i) {
      uint8_t g = static_cast<uint8_t>(i);
      clut_[i] = 0xFF000000u | (static_cast<uint32_t>(g) << 16) | (static_cast<uint32_t>(g) << 8) | g;
    }
  } else {
    vram_.clear();
  }
}

bool A2410Tiga::autoconfig_read(uint32_t addr, uint8_t& val) const {
  if (!enabled_ || configured_) return false;
  uint32_t off = addr & 0xFFu;
  // Commodore A2410 TIGA Zorro II AutoConfig (Manuf 0x0202, Prod 0x00, 128 KB window)
  auto nib = [&](uint8_t hi, uint8_t lo) -> uint8_t {
    return (addr & 2u) ? static_cast<uint8_t>((~lo & 0xFu) << 4) : static_cast<uint8_t>((~hi & 0xFu) << 4);
  };
  switch (off & ~3u) {
    case 0x00: val = (addr & 2u) ? 0x20 : 0xC0; return true;  // Zorro II I/O, 128 KB
    case 0x04: val = nib(0x0, 0x0); return true;              // Product 0x00
    case 0x08: val = nib(0x8, 0x0); return true;
    case 0x10: val = nib(0x0, 0x2); return true;              // Manuf 0x0202
    case 0x14: val = nib(0x0, 0x2); return true;
    default: val = 0xFF; return true;
  }
}

bool A2410Tiga::autoconfig_write(uint32_t addr, uint8_t val) {
  if (!enabled_ || configured_) return false;
  uint32_t off = addr & 0xFFu;
  if (off == 0x48u) {
    base_addr_ = static_cast<uint32_t>(val) << 16;
    configured_ = true;
    return true;
  }
  if (off == 0x4Au) {
    cfg_hi_ = val;
    return true;
  }
  if (off == 0x4Cu || off == 0x4Eu) {  // Shut up
    configured_ = true;
    base_addr_ = 0;
    return true;
  }
  return true;
}

bool A2410Tiga::mem_read8(uint32_t addr, uint8_t& val) {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  if (addr < base_addr_ || addr >= base_addr_ + 0x20000u) return false;
  uint32_t off = addr - base_addr_;
  if (off < 0x10000u) {
    uint16_t w = 0;
    mem_read16(addr & ~1u, w);
    val = (addr & 1u) ? static_cast<uint8_t>(w) : static_cast<uint8_t>(w >> 8);
    return true;
  }
  uint32_t voff = (off - 0x10000u) % vram_.size();
  val = vram_[voff];
  return true;
}

bool A2410Tiga::mem_write8(uint32_t addr, uint8_t val) {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  if (addr < base_addr_ || addr >= base_addr_ + 0x20000u) return false;
  uint32_t off = addr - base_addr_;
  if (off >= 0x10000u && !vram_.empty()) {
    vram_[(off - 0x10000u) % vram_.size()] = val;
    return true;
  }
  return true;
}

bool A2410Tiga::mem_read16(uint32_t addr, uint16_t& val) {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  if (addr < base_addr_ || addr + 1 >= base_addr_ + 0x20000u) return false;
  uint32_t off = addr - base_addr_;
  if (off < 0x10u) {
    switch (off & 0x0Eu) {
      case 0x00: val = static_cast<uint16_t>(hst_addr_ & 0xFFFFu); return true;
      case 0x02: val = static_cast<uint16_t>(hst_addr_ >> 16); return true;
      case 0x04: {
        uint32_t idx = (hst_addr_ >> 3) % vram_.size();
        uint8_t b0 = vram_[idx];
        uint8_t b1 = vram_[(idx + 1) % vram_.size()];
        val = static_cast<uint16_t>((static_cast<uint16_t>(b0) << 8) | b1);
        if (hst_ctl_ & 0x0100u) hst_addr_ += 16;
        return true;
      }
      case 0x06: val = hst_ctl_; return true;
      default: val = 0; return true;
    }
  }
  if (off >= 0x10000u && !vram_.empty()) {
    uint32_t voff = (off - 0x10000u) % vram_.size();
    val = static_cast<uint16_t>((static_cast<uint16_t>(vram_[voff]) << 8) | vram_[(voff + 1) % vram_.size()]);
    return true;
  }
  val = 0;
  return true;
}

bool A2410Tiga::mem_write16(uint32_t addr, uint16_t val) {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  if (addr < base_addr_ || addr + 1 >= base_addr_ + 0x20000u) return false;
  uint32_t off = addr - base_addr_;
  if (off < 0x10u) {
    switch (off & 0x0Eu) {
      case 0x00: hst_addr_ = (hst_addr_ & 0xFFFF0000u) | val; return true;
      case 0x02: hst_addr_ = (hst_addr_ & 0x0000FFFFu) | (static_cast<uint32_t>(val) << 16); return true;
      case 0x04: {
        if (!vram_.empty()) {
          uint32_t idx = (hst_addr_ >> 3) % vram_.size();
          vram_[idx] = static_cast<uint8_t>(val >> 8);
          vram_[(idx + 1) % vram_.size()] = static_cast<uint8_t>(val);
        }
        if (hst_ctl_ & 0x0100u) hst_addr_ += 16;
        return true;
      }
      case 0x06: hst_ctl_ = val; return true;
      default: return true;
    }
  }
  if (off >= 0x10000u && !vram_.empty()) {
    uint32_t voff = (off - 0x10000u) % vram_.size();
    vram_[voff] = static_cast<uint8_t>(val >> 8);
    vram_[(voff + 1) % vram_.size()] = static_cast<uint8_t>(val);
    return true;
  }
  return true;
}

void A2410Tiga::set_clut(uint8_t idx, uint8_t r, uint8_t g, uint8_t b) {
  clut_[idx] = 0xFF000000u | (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b;
}

void A2410Tiga::render_argb(std::vector<uint32_t>& out) const {
  if (vram_.empty()) {
    out.clear();
    return;
  }
  out.resize(static_cast<size_t>(width_) * static_cast<size_t>(height_));
  for (size_t i = 0; i < out.size() && i < vram_.size(); ++i) {
    out[i] = clut_[vram_[i]];
  }
}

namespace {

// The lower half of each byte is at +2, and for the Zorro III configuration space at +$100.
inline uint8_t ac_nib(uint32_t addr, uint8_t byte_val) {
  uint8_t nib = (addr & 0x102u) ? (byte_val & 0x0Fu) : ((byte_val >> 4) & 0x0Fu);
  return static_cast<uint8_t>((~nib & 0x0Fu) << 4);
}

bool std_autoconfig_read(uint32_t addr, uint8_t er_type, uint8_t er_prod, uint8_t er_flags,
                         uint16_t er_manuf, uint8_t& val, uint32_t er_serial = 0x19900001u,
                         uint16_t diag_vec = 0) {
  uint32_t off = addr & 0xFFu;
  if (off & 1u) {
    val = 0xFFu;
    return true;
  }
  switch (off & ~3u) {
    case 0x00:
      val = (addr & 0x102u) ? static_cast<uint8_t>((er_type & 0x0Fu) << 4)
                        : static_cast<uint8_t>(er_type & 0xF0u);
      return true;
    case 0x04: val = ac_nib(addr, er_prod); return true;
    case 0x08: val = ac_nib(addr, er_flags); return true;
    case 0x0C: val = ac_nib(addr, 0x00u); return true;
    case 0x10: val = ac_nib(addr, static_cast<uint8_t>(er_manuf >> 8)); return true;
    case 0x14: val = ac_nib(addr, static_cast<uint8_t>(er_manuf & 0xFFu)); return true;
    case 0x18: val = ac_nib(addr, static_cast<uint8_t>((er_serial >> 24) & 0xFFu)); return true;
    case 0x1C: val = ac_nib(addr, static_cast<uint8_t>((er_serial >> 16) & 0xFFu)); return true;
    case 0x20: val = ac_nib(addr, static_cast<uint8_t>((er_serial >> 8) & 0xFFu)); return true;
    case 0x24: val = ac_nib(addr, static_cast<uint8_t>(er_serial & 0xFFu)); return true;
    case 0x28: val = ac_nib(addr, static_cast<uint8_t>(diag_vec >> 8)); return true;
    case 0x2C: val = ac_nib(addr, static_cast<uint8_t>(diag_vec & 0xFFu)); return true;
    case 0x40: val = 0x00u; return true;  // ec_Interrupt ($40/$42) is NOT inverted in AutoConfig
    default: val = 0xFFu; return true;
  }
}

}  // namespace

void resolve_card_autoconfig_id(const char* manufacturer, const char* name, int card_id,
                                uint16_t& out_manuf, uint8_t& out_prod) {
  (void)name;
  if (out_manuf != 0) {
    if (out_prod == 0) out_prod = static_cast<uint8_t>(1u + (card_id % 120));
    return;
  }
  if (out_prod == 0) out_prod = static_cast<uint8_t>(1u + (card_id % 120));
  if (!manufacturer || !manufacturer[0]) {
    out_manuf = 2011u;
    return;
  }
  auto has = [&](const char* sub) -> bool {
    return std::strstr(manufacturer, sub) != nullptr;
  };
  if (has("Commodore") || has("CBM")) out_manuf = 514u;
  else if (has("Great Valley") || has("GVP")) out_manuf = 2017u;
  else if (has("Phase 5") || has("DCE")) out_manuf = 8512u;
  else if (has("Individual Computers")) out_manuf = 4626u;
  else if (has("Apollo Team")) out_manuf = 5016u;
  else if (has("Apollo") || has("ACT") || has("3-State")) out_manuf = 8738u;
  else if (has("MacroSystem")) out_manuf = 18260u;
  else if (has("Village Tronic") || has("Rossmoeller") || has("Roßmöller")) out_manuf = 2167u;
  else if (has("Microbotics")) out_manuf = 1010u;
  else if (has("Supra")) out_manuf = 1056u;
  else if (has("Computer System Associates") || has("CSA")) out_manuf = 1058u;
  else if (has("ICD")) out_manuf = 2071u;
  else if (has("BSC") || has("Alfa Data") || has("HiSoft")) out_manuf = 2092u;
  else if (has("Kupke")) out_manuf = 2073u;
  else if (has("M-Tec")) out_manuf = 2192u;
  else if (has("Vortex")) out_manuf = 8215u;
  else if (has("DKB")) out_manuf = 2012u;
  else if (has("Progressive Peripherals") || has("PP&S") || has("Atéo") || has("Ateo")) out_manuf = 2026u;
  else if (has("Interactive Video Systems") || has("IVS")) out_manuf = 2112u;
  else if (has("Spirit")) out_manuf = 2034u;
  else if (has("ASDG")) out_manuf = 1023u;
  else if (has("Hydra")) out_manuf = 2121u;
  else if (has("E3B") || has("A-EON")) out_manuf = 3643u;
  else if (has("Elbox")) out_manuf = 2206u;
  else if (has("MicroniK")) out_manuf = 3855u;
  else if (has("Helfrich")) out_manuf = 2195u;
  else if (has("Kato")) out_manuf = 2145u;
  else if (has("RBM")) out_manuf = 2129u;
  else if (has("C-Ltd") || has("CLtd")) out_manuf = 1004u;
  else if (has("Ameristar")) out_manuf = 1053u;
  else if (has("Pacific Peripherals")) out_manuf = 2016u;
  else if (has("California Access")) out_manuf = 2030u;
  else if (has("Xebec")) out_manuf = 2040u;
  else if (has("Comspec")) out_manuf = 2055u;
  else if (has("Hardital")) out_manuf = 2142u;
  else if (has("Power Computing")) out_manuf = 655u;
  else if (has("Datel")) out_manuf = 2115u;
  else if (has("MNT")) out_manuf = 28014u;
  else if (has("PiStorm") || has("Michal Schulz")) out_manuf = 5195u;
  else out_manuf = 2011u;
}

// --- ScsiMoDrive ---

bool ScsiMoDrive::attach(const std::string& path, bool read_only) {
  eject();
  enabled_ = true;
  path_ = path;
  ro_ = read_only;
  if (path_.empty()) return false;
  auto mode = std::ios::binary | std::ios::in | (ro_ ? std::ios::openmode(0) : std::ios::out);
  file_.open(path_, mode);
  if (!file_.is_open() && !ro_) {
    ro_ = true;
    file_.open(path_, std::ios::binary | std::ios::in);
  }
  if (!file_.is_open()) return false;
  file_.seekg(0, std::ios::end);
  std::streamoff len = file_.tellg();
  if (len <= 0) {
    file_.close();
    return false;
  }
  size_bytes_ = static_cast<uint64_t>(len);
  reset();
  return true;
}

void ScsiMoDrive::eject() {
  if (file_.is_open()) file_.close();
  path_.clear();
  size_bytes_ = 0;
  reset();
}

void ScsiMoDrive::reset() {
  std::memset(sense_, 0, sizeof(sense_));
  sense_[0] = 0x70;
}

uint8_t ScsiMoDrive::exec_cdb(const uint8_t* cdb, int cdb_len, const uint8_t* data_out, size_t out_len,
                              std::vector<uint8_t>& data_in) {
  data_in.clear();
  if (!cdb || cdb_len < 6) return 2;
  uint8_t op = cdb[0];
  auto set_sense = [&](uint8_t key, uint8_t asc, uint8_t ascq) {
    std::memset(sense_, 0, sizeof(sense_));
    sense_[0] = 0x70;
    sense_[2] = key;
    sense_[7] = 10;
    sense_[12] = asc;
    sense_[13] = ascq;
  };

  if (op == 0x03) {  // REQUEST SENSE
    size_t n = std::min<size_t>(cdb[4] ? cdb[4] : 18, 18);
    data_in.assign(sense_, sense_ + n);
    return 0;
  }
  if (op == 0x12) {  // INQUIRY
    data_in.assign(36, 0);
    data_in[0] = 0x07;  // Optical Memory Device (MO Drive)
    data_in[1] = 0x80;  // RMB=1 (Removable media)
    data_in[2] = 0x02;  // SCSI-2
    data_in[3] = 0x02;
    data_in[4] = 31;
    std::memcpy(data_in.data() + 8,  "SONY    ", 8);
    std::memcpy(data_in.data() + 16, "SMO-S501        ", 16);
    std::memcpy(data_in.data() + 32, "1.00", 4);
    if (cdb[4] > 0 && cdb[4] < data_in.size()) data_in.resize(cdb[4]);
    return 0;
  }
  if (!media_present()) {
    set_sense(0x02, 0x3A, 0x00);  // NOT READY - MEDIUM NOT PRESENT
    return 2;
  }

  uint64_t total_blocks = size_bytes_ / 512u;
  if (op == 0x00 || op == 0x1E) {  // TEST UNIT READY / PREVENT ALLOW MEDIUM REMOVAL
    set_sense(0, 0, 0);
    return 0;
  }
  if (op == 0x1B) {  // START STOP UNIT
    if ((cdb[4] & 0x03u) == 0x02u) eject();  // LoEj=1, Start=0 -> Eject
    set_sense(0, 0, 0);
    return 0;
  }
  if (op == 0x1A) {  // MODE SENSE (6)
    data_in.assign(12, 0);
    data_in[0] = 11;
    data_in[1] = 0x00;
    data_in[2] = ro_ ? 0x80 : 0x00;
    data_in[3] = 8;
    uint32_t blks = static_cast<uint32_t>(std::min<uint64_t>(total_blocks, 0xFFFFFFu));
    data_in[4] = static_cast<uint8_t>((blks >> 16) & 0xFFu);
    data_in[5] = static_cast<uint8_t>((blks >> 8) & 0xFFu);
    data_in[6] = static_cast<uint8_t>(blks & 0xFFu);
    data_in[9] = 0x00;
    data_in[10] = 0x02;  // 512 bytes/block
    data_in[11] = 0x00;
    if (cdb[4] > 0 && cdb[4] < data_in.size()) data_in.resize(cdb[4]);
    return 0;
  }
  if (op == 0x25) {  // READ CAPACITY (10)
    data_in.assign(8, 0);
    uint32_t last_lba = total_blocks ? static_cast<uint32_t>(total_blocks - 1) : 0;
    data_in[0] = static_cast<uint8_t>(last_lba >> 24);
    data_in[1] = static_cast<uint8_t>(last_lba >> 16);
    data_in[2] = static_cast<uint8_t>(last_lba >> 8);
    data_in[3] = static_cast<uint8_t>(last_lba);
    data_in[6] = 0x02;  // 512 bytes/block
    return 0;
  }

  auto rw_params = [&](uint32_t& lba, uint32_t& count) -> bool {
    if (op == 0x08 || op == 0x0A) {
      lba = (static_cast<uint32_t>(cdb[1] & 0x1Fu) << 16) | (static_cast<uint32_t>(cdb[2]) << 8) | cdb[3];
      count = cdb[4] ? cdb[4] : 256u;
      return true;
    }
    if ((op == 0x28 || op == 0x2A) && cdb_len >= 10) {
      lba = (static_cast<uint32_t>(cdb[2]) << 24) | (static_cast<uint32_t>(cdb[3]) << 16) |
            (static_cast<uint32_t>(cdb[4]) << 8) | cdb[5];
      count = (static_cast<uint32_t>(cdb[7]) << 8) | cdb[8];
      return true;
    }
    return false;
  };

  uint32_t lba = 0, count = 0;
  if (rw_params(lba, count)) {
    uint64_t end_lba = static_cast<uint64_t>(lba) + count;
    if (end_lba > total_blocks) {
      set_sense(0x05, 0x21, 0x00);  // ILLEGAL REQUEST - LBA OUT OF RANGE
      return 2;
    }
    uint64_t byte_off = static_cast<uint64_t>(lba) * 512u;
    size_t bytes = static_cast<size_t>(count) * 512u;
    if (op == 0x08 || op == 0x28) {  // READ
      data_in.resize(bytes);
      file_.clear();
      file_.seekg(static_cast<std::streamoff>(byte_off), std::ios::beg);
      file_.read(reinterpret_cast<char*>(data_in.data()), static_cast<std::streamsize>(bytes));
      set_sense(0, 0, 0);
      return 0;
    }
    // WRITE
    if (ro_) {
      set_sense(0x07, 0x27, 0x00);  // DATA PROTECT - WRITE PROTECTED
      return 2;
    }
    if (data_out && out_len >= bytes) {
      file_.clear();
      file_.seekp(static_cast<std::streamoff>(byte_off), std::ios::beg);
      file_.write(reinterpret_cast<const char*>(data_out), static_cast<std::streamsize>(bytes));
      file_.flush();
    }
    set_sense(0, 0, 0);
    return 0;
  }

  set_sense(0x05, 0x20, 0x00);  // ILLEGAL REQUEST - INVALID COMMAND
  return 2;
}

// --- A2090Scsi ---

void A2090Scsi::reset(bool enabled) {
  reset_mode(enabled ? 4 : 0, std::move(rom_));
}

void A2090Scsi::reset_mode(int mode, std::vector<uint8_t> rom) {
  mode_ = mode;
  enabled_ = (mode_ > 0);
  configured_ = false;
  base_addr_ = 0;
  cfg_hi_ = 0;
  cfg_lo_ = 0;
  dma_addr_ = 0;
  dma_len_ = 0;
  dma_armed_ = false;
  ctrl_ = 0;
  istat_ = 0;
  wd_sasr_ = 0;
  wd_aux_ = 0;
  std::memset(wd_regs_, 0, sizeof(wd_regs_));
  std::memset(wd_cdb_, 0, sizeof(wd_cdb_));
  wd_regs_[0x00] = 0x07;  // Host SCSI ID 7
  wd_regs_[0x17] = 0x00;  // Idle
  wd_buf_.clear();
  wd_pos_ = 0;
  ncr_scntl0_ = 0xC0;
  ncr_scntl1_ = 0x00;
  ncr_sdid_ = 0x00;
  ncr_sien_ = 0x00;
  ncr_scid_ = 0x80;
  ncr_istat_ = 0x00;
  ncr_dstat_ = 0x80;
  ncr_sstat0_ = 0x00;
  ncr_dien_ = 0x00;
  ncr_dsa_ = 0;
  ncr_dsp_ = 0;
  ncr_dsps_ = 0;
  ncr_scratch_ = 0;
  ncr_dnad_ = 0;
  ncr_temp_ = 0;
  ncr_sfbr_ = 0;
  ncr_carry_ = false;
  ncr_target_ = 0;
  ncr_phase_ = 0;
  ncr_connected_ = false;
  ncr_waiting_reselect_ = false;
  ncr_reselect_alt_ = 0;
  ncr_have_cdb_ = false;
  ncr_cdb_exec_ = false;
  std::memset(ncr_cdb_, 0, sizeof(ncr_cdb_));
  ncr_cdb_len_ = 0;
  ncr_status_ = 0;
  ncr_data_.clear();
  ncr_data_pos_ = 0;
  ncr_dout_.clear();
  dbg_ac_reads_ = 0;
  dbg_rom_reads_ = 0;
  dbg_ncr_reads_ = 0;
  dbg_ncr_writes_ = 0;
  dbg_diag_reads_ = 0;
  dbg_diag_log_[0] = 0;
  rom_ = std::move(rom);
}

bool A2090Scsi::autoconfig_read(uint32_t addr, uint8_t& val) const {
  if (!enabled_ || configured_) return false;
  ++dbg_ac_reads_;
  if (mode_ == 5) {
    // Commodore A4091 Zorro III Fast SCSI-2 (Manuf 0x0202 = 514, Prod 0x54 = 84)
    uint8_t z3_type = rom_.empty() ? 0x80u : 0x90u;
    // Physical ROM byte $80 (DiagArea) appears at board+$200 after nibble expansion.
    uint16_t diag = rom_.empty() ? 0u : 0x0200u;
    // er_Flags: Zorro III I/O, extended, reserved = $30
    return std_autoconfig_read(addr, z3_type, 0x54u, 0x30u, 0x0202u, val, 0x19900001u, diag);
  }
  uint8_t prod = (mode_ == 4) ? 0x03u : (mode_ == 3 ? 0x04u : 0x01u);  // Prod 3=A2091, Prod 4=A2090B, Prod 1=A2090/A2090A
  uint8_t er_type = (mode_ == 1 || rom_.empty()) ? 0xC1u : 0xD1u;      // 0xD1 = ER_TF_DIAGVALID (Autoboot ROM)
  uint16_t diag = (mode_ == 1 || rom_.empty()) ? 0u : 0x2000u;
  return std_autoconfig_read(addr, er_type, prod, 0x00u, 0x0202u, val, 0x19900001u, diag);
}

bool A2090Scsi::autoconfig_write(uint32_t addr, uint8_t val) {
  if (!enabled_ || configured_) return false;
  uint32_t off = addr & 0xFFu;
  if (off == 0x44u) {
    cfg_hi_ = (cfg_hi_ & 0x0FFFu) | (static_cast<uint16_t>(val & 0xF0u) << 8);
    if (mode_ == 5 && (val & 0xFFu) >= 0x10u) {
      base_addr_ = (static_cast<uint32_t>(val) << 24) | (static_cast<uint32_t>(cfg_lo_) << 16);
      configured_ = true;
    }
    return true;
  }
  if (off == 0x46u) {
    cfg_hi_ = (cfg_hi_ & 0xF0FFu) | (static_cast<uint16_t>(val & 0xF0u) << 4);
    return true;
  }
  if (off == 0x48u) {
    cfg_lo_ = val;
    if (mode_ == 5) {
      if (cfg_hi_ != 0) {
        base_addr_ = (static_cast<uint32_t>(cfg_hi_) << 16) | (static_cast<uint32_t>(val) << 16);
        configured_ = true;
      } else if (val >= 0x20u) {
        base_addr_ = static_cast<uint32_t>(val) << 16;
        configured_ = true;
      }
      // When WriteExpansionWord writes 0x00 to $48 first, wait for $44 write!
      return true;
    }
    base_addr_ = static_cast<uint32_t>(val) << 16;
    configured_ = true;
    return true;
  }
  if (off == 0x4Cu || off == 0x4Eu) {
    base_addr_ = 0;
    configured_ = true;
    return true;
  }
  return true;
}

uint32_t A2090Scsi::ncr_dma_r32(uint32_t addr) const {
  if (!dma_read_) return 0;
  return (static_cast<uint32_t>(dma_read_(addr)) << 24) |
         (static_cast<uint32_t>(dma_read_(addr + 1)) << 16) |
         (static_cast<uint32_t>(dma_read_(addr + 2)) << 8) |
         static_cast<uint32_t>(dma_read_(addr + 3));
}

void A2090Scsi::ncr_dma_w32(uint32_t addr, uint32_t val) {
  if (!dma_write_) return;
  dma_write_(addr, static_cast<uint8_t>(val >> 24));
  dma_write_(addr + 1, static_cast<uint8_t>(val >> 16));
  dma_write_(addr + 2, static_cast<uint8_t>(val >> 8));
  dma_write_(addr + 3, static_cast<uint8_t>(val));
}

uint8_t A2090Scsi::ncr_reg_read(uint8_t reg) {
  switch (reg & 0x3Fu) {
    case 0x00: return ncr_scntl0_;
    case 0x01: return ncr_scntl1_;
    case 0x02: return ncr_sdid_;
    case 0x03: return ncr_sien_;
    case 0x04: return ncr_scid_;
    case 0x0C: return ncr_dstat_;
    case 0x0D: return ncr_sstat0_;
    case 0x16: {
      uint8_t v = 0x21u;
      if (ncr_istat_ & 0x20u) v |= 0x40u;
      ncr_istat_ &= ~0x20u;
      return v;
    }
    case 0x21: return ncr_istat_;
    case 0x39: return ncr_dien_;
    case 0x08: return ncr_sfbr_;
    default: return 0;
  }
}

void A2090Scsi::ncr_reg_write(uint8_t reg, uint8_t val) {
  switch (reg & 0x3Fu) {
    case 0x00: ncr_scntl0_ = val; break;
    case 0x01: ncr_scntl1_ = val; break;
    case 0x02: ncr_sdid_ = val; break;
    case 0x03: ncr_sien_ = val; break;
    case 0x04: ncr_scid_ = val; break;
    case 0x08: ncr_sfbr_ = val; break;
    case 0x21: ncr_istat_ = val; break;
    case 0x39: ncr_dien_ = val; break;
    default: break;
  }
}

void A2090Scsi::ncr_run_cdb() {
  if (ncr_cdb_exec_ || !ncr_have_cdb_) return;
  ncr_data_.clear();
  ncr_data_pos_ = 0;
  ncr_status_ = 0xFF;
  if (target_fn_) {
    ncr_status_ = target_fn_(ncr_target_, ncr_cdb_, ncr_cdb_len_,
                             ncr_dout_.empty() ? nullptr : ncr_dout_.data(), ncr_dout_.size(),
                             ncr_data_);
  }
  ncr_cdb_exec_ = true;
  wd_regs_[0x0F] = ncr_status_;
}

void A2090Scsi::exec_ncr_script() {
  if (!dma_read_) {
    ncr_dstat_ = 0x84u;
    ncr_istat_ |= 0x01u;
    return;
  }
  auto sx24 = [](uint32_t v) -> int32_t {
    v &= 0x00FFFFFFu;
    return (v & 0x00800000u) ? static_cast<int32_t>(v | 0xFF000000u) : static_cast<int32_t>(v);
  };
  ncr_waiting_reselect_ = false;
  for (int step = 0; step < 4096; ++step) {
    const uint32_t pc = ncr_dsp_;
    const uint32_t w0 = ncr_dma_r32(pc);
    const uint32_t w1 = ncr_dma_r32(pc + 4);
    ncr_dsps_ = w1;
    ncr_dsp_ = pc + 8;
    const uint8_t dcmd = static_cast<uint8_t>(w0 >> 24);
    const uint32_t dbc = w0 & 0x00FFFFFFu;
    const uint8_t type = static_cast<uint8_t>((dcmd >> 6) & 3u);

    if (type == 0) {  // Block Move
      uint32_t count = dbc;
      uint32_t addr = w1;
      if (dcmd & 0x10u) {  // table indirect
        const uint32_t tent = ncr_dsa_ + static_cast<uint32_t>(sx24(w1));
        count = ncr_dma_r32(tent) & 0x00FFFFFFu;
        addr = ncr_dma_r32(tent + 4);
      } else if (dcmd & 0x20u) {  // indirect
        addr = ncr_dma_r32(w1);
      }
      ncr_dnad_ = addr;
      const uint8_t phase = static_cast<uint8_t>(dcmd & 7u);
      if (ncr_connected_ && phase != ncr_phase_) {
        ncr_dsps_ = w1;
        ncr_dstat_ = 0x84u;
        ncr_istat_ |= 0x01u;
        ncr_dsp_ = pc;
        return;
      }
      ncr_phase_ = phase;
      if (phase == 2) {  // COMMAND
        ncr_cdb_len_ = static_cast<int>(std::min<uint32_t>(count ? count : 6u, 16u));
        std::memset(ncr_cdb_, 0, sizeof(ncr_cdb_));
        for (int i = 0; i < ncr_cdb_len_; ++i) ncr_cdb_[i] = dma_read_(addr + static_cast<uint32_t>(i));
        ncr_have_cdb_ = true;
        ncr_cdb_exec_ = false;
        ncr_dout_.clear();
        const uint8_t op = ncr_cdb_[0];
        const bool write_cmd = (op == 0x0Au || op == 0x2Au || op == 0x2Eu || op == 0x3Bu);
        if (!write_cmd) ncr_run_cdb();
        ncr_phase_ = write_cmd ? 0u : (!ncr_data_.empty() ? 1u : 3u);
      } else if (phase == 0) {  // DATA OUT
        ncr_dout_.resize(count);
        for (uint32_t i = 0; i < count; ++i) ncr_dout_[i] = dma_read_(addr + i);
        ncr_run_cdb();
        ncr_phase_ = 3;
      } else if (phase == 1) {  // DATA IN
        if (!ncr_cdb_exec_) ncr_run_cdb();
        for (uint32_t i = 0; i < count; ++i) {
          const uint8_t b = (ncr_data_pos_ < ncr_data_.size()) ? ncr_data_[ncr_data_pos_++] : 0;
          if (dma_write_) dma_write_(addr + i, b);
          ncr_sfbr_ = b;
        }
        ncr_phase_ = 3;
      } else if (phase == 3) {  // STATUS
        if (!ncr_cdb_exec_) ncr_run_cdb();
        const uint8_t st = (ncr_status_ == 0xFFu) ? 0x02u : ncr_status_;
        if (count && dma_write_) dma_write_(addr, st);
        ncr_sfbr_ = st;
        ncr_phase_ = 7;
      } else if (phase == 6) {  // MSG OUT
        if (count) ncr_sfbr_ = dma_read_(addr);
        ncr_phase_ = 2;  // IDENTIFY then COMMAND
      } else if (phase == 7) {  // MSG IN
        if (!ncr_cdb_exec_) ncr_run_cdb();
        if (count && dma_write_) dma_write_(addr, 0x00);  // COMMAND COMPLETE
        ncr_sfbr_ = 0x00;
        ncr_phase_ = 0;
        ncr_connected_ = false;
        ncr_scntl1_ &= ~0x10u;
      }
      ncr_dnad_ = addr + count;
      continue;
    }

    if (type == 1) {
      const uint8_t opc = static_cast<uint8_t>((dcmd >> 3) & 7u);  // bits 29-27
      if (opc < 5) {  // SCSI I/O
        auto io_alt = [&](uint32_t jump) -> uint32_t {
          // 53C710 I/O: bit 26 relative, bit 25 table-indirect, bit 24 ATN.
          if (dcmd & 0x04u) return ncr_dsp_ + static_cast<uint32_t>(sx24(jump));
          return jump;
        };
        auto decode_id = [](uint32_t idbits) -> int {
          const uint8_t onehot = static_cast<uint8_t>((idbits >> 16) & 0xFFu);
          int found = -1;
          int bits = 0;
          for (int b = 0; b < 8; ++b) {
            if (onehot & (1u << b)) {
              found = b;
              ++bits;
            }
          }
          if (bits == 1) return found;
          return -1;
        };
        if (opc == 0) {  // SELECT
          uint32_t idbits = dbc;
          if (dcmd & 0x02u) {  // table indirect, bit 25
            const uint32_t tent = ncr_dsa_ + static_cast<uint32_t>(sx24(dbc));
            idbits = ncr_dma_r32(tent);
          }
          const int id = decode_id(idbits);
          bool present = false;
          if (id >= 0 && target_fn_) {
            uint8_t inq[6] = {0x12, 0, 0, 0, 36, 0};
            std::vector<uint8_t> din;
            present = target_fn_(static_cast<uint8_t>(id), inq, 6, nullptr, 0, din) != 0xFF;
          }
          if (!present) {
            // Nothing answers: the chip stops with a selection timeout. The alternate address
            // is only for being reselected, and going there left the driver waiting for ever.
            ncr_connected_ = false;
            ncr_sstat0_ |= 0x20u;  // STO
            ncr_istat_ |= 0x02u;   // SIP
            return;
          }
          ncr_target_ = static_cast<uint8_t>(id);
          ncr_sdid_ = static_cast<uint8_t>(1u << ncr_target_);
          ncr_connected_ = true;
          ncr_scntl1_ |= 0x10u;  // CON
          ncr_have_cdb_ = false;
          ncr_cdb_exec_ = false;
          ncr_dout_.clear();
          ncr_data_.clear();
          ncr_phase_ = (dcmd & 0x01u) ? 6u : 2u;  // SELECT with ATN
        } else if (opc == 1) {  // WAIT DISCONNECT
          ncr_connected_ = false;
          ncr_scntl1_ &= ~0x10u;
        } else if (opc == 3) {  // SET
          if (dbc & 0x00000400u) ncr_carry_ = true;
        } else if (opc == 4) {  // CLEAR
          if (dbc & 0x00000400u) ncr_carry_ = false;
        } else if (opc == 2) {  // WAIT RESELECT
          ncr_reselect_alt_ = io_alt(w1);
          if (ncr_istat_ & 0x20u) {
            ncr_dsp_ = ncr_reselect_alt_;
            continue;
          }
          ncr_waiting_reselect_ = true;
          ncr_dsp_ = pc;  // stay on WAIT RESELECT until SIGP or reselect
          return;
        }
        continue;
      }
      // Read/Write: opcode 5=from SFBR, 6=to SFBR, 7=read-modify-write
      const uint8_t oper = static_cast<uint8_t>((dcmd >> 1) & 3u);
      const uint8_t reg = static_cast<uint8_t>((dbc >> 16) & 0x7Fu);
      const uint8_t imm = static_cast<uint8_t>((dbc >> 8) & 0xFFu);
      uint8_t op0 = 0;
      uint8_t op1 = imm;
      if (opc == 5) {
        op0 = ncr_sfbr_;
      } else if (opc == 6) {
        op0 = (oper != 0) ? ncr_reg_read(reg) : 0;
      } else {
        op0 = (oper != 0) ? ncr_reg_read(reg) : 0;
        if (dbc & 0x00800000u) op1 = ncr_sfbr_;
      }
      uint8_t res = op1;
      if (oper == 0) res = op1;
      else if (oper == 1) res = static_cast<uint8_t>(op0 | op1);
      else if (oper == 2) res = static_cast<uint8_t>(op0 & op1);
      else {
        const unsigned sum = static_cast<unsigned>(op0) + op1 + ((dcmd & 0x01u) && ncr_carry_ ? 1u : 0u);
        ncr_carry_ = sum > 0xFFu;
        res = static_cast<uint8_t>(sum);
      }
      if (opc == 6) ncr_sfbr_ = res;
      else ncr_reg_write(reg, res);
      continue;
    }

    if (type == 2) {  // Transfer Control
      const uint8_t opc = static_cast<uint8_t>((dcmd >> 3) & 7u);
      const bool rel = (dbc & 0x00800000u) != 0;
      const bool jump_true = (dbc & 0x00080000u) != 0;
      const bool cmp_data = (dbc & 0x00040000u) != 0;
      const bool cmp_phase = (dbc & 0x00020000u) != 0;
      bool cond = true;
      if (cmp_phase) cond = cond && (ncr_phase_ == (dcmd & 7u));
      if (cmp_data) {
        // 53C710 mask bits are inverted: a 0 bit means that SFBR bit is compared.
        const uint8_t mask = static_cast<uint8_t>(~((dbc >> 8) & 0xFFu));
        const uint8_t data = static_cast<uint8_t>(dbc & 0xFFu);
        cond = cond && ((ncr_sfbr_ & mask) == (data & mask));
      }
      const bool cmp_carry = (dbc & 0x00200000u) != 0;
      if (cmp_carry) cond = cond && ncr_carry_;
      // No compare: JUMP/CALL/INT if True, never if False. 80000000 is a patched NOP jump.
      const bool take = (cmp_phase || cmp_data || cmp_carry) ? (cond == jump_true) : jump_true;
      uint32_t dest = w1;
      if (rel) dest = ncr_dsp_ + static_cast<uint32_t>(sx24(w1));
      if (opc == 0 && take) ncr_dsp_ = dest;          // JUMP
      else if (opc == 1 && take) {                    // CALL
        ncr_temp_ = ncr_dsp_;
        ncr_dsp_ = dest;
      } else if (opc == 2 && take) {                  // RETURN
        ncr_dsp_ = ncr_temp_;
      } else if (opc == 3 && take) {                  // INT
        ncr_dsps_ = w1;
        ncr_dstat_ = 0x84u;
        ncr_istat_ |= 0x01u;
        ncr_dsp_ = pc;  // halt at INT until DSP rewritten
        return;
      }
      continue;
    }

    // Memory Move
    const uint32_t count = dbc;
    const uint32_t src = w1;
    const uint32_t dst = ncr_dma_r32(pc + 8);
    ncr_dsp_ = pc + 12;
    for (uint32_t i = 0; i < count; ++i) {
      if (dma_write_ && dma_read_) dma_write_(dst + i, dma_read_(src + i));
    }
  }
  ncr_dstat_ = 0x84u;
  ncr_istat_ |= 0x01u;
}

void A2090Scsi::exec_wd_cmd(uint8_t cmd) {
  wd_regs_[0x18] = cmd;
  if (cmd == 0x00) {
    wd_regs_[0x17] = (wd_regs_[0x00] & 0x08u) ? 0x01u : 0x00u;
    wd_regs_[0x10] = 0x00;
    wd_sasr_ = 0x00;
    wd_aux_ = 0x80u;  // WD33C93A INT pending
    istat_ |= 0xD0u;
    return;
  }
  if (cmd == 0x08 || cmd == 0x09) {
    uint8_t target = wd_regs_[0x15] & 7u;
    int cdb_len = (wd_cdb_[0] >= 0x20u && wd_cdb_[0] < 0x60u) ? 10 : 6;
    uint32_t wd_tc = (static_cast<uint32_t>(wd_regs_[0x12]) << 16) |
                     (static_cast<uint32_t>(wd_regs_[0x13]) << 8) | wd_regs_[0x14];
    const bool data_in = (wd_regs_[0x15] & 0x40u) != 0;
    std::vector<uint8_t> dout;
    if (dma_armed_ && !data_in && dma_read_ && wd_tc > 0) {
      dout.resize(wd_tc);
      for (uint32_t i = 0; i < wd_tc; ++i) dout[i] = dma_read_(dma_addr_ + i);
      dma_addr_ += wd_tc;
    }
    uint8_t st = 0xFF;
    if (target_fn_) {
      st = target_fn_(target, wd_cdb_, cdb_len, dout.empty() ? nullptr : dout.data(), dout.size(), wd_buf_);
    }
    wd_pos_ = 0;
    if (st == 0xFFu) {
      wd_regs_[0x10] = 0x00;
      wd_regs_[0x17] = 0x42;  // Selection timeout
    } else {
      uint32_t rem = wd_tc;
      if (dma_armed_ && data_in && dma_write_ && !wd_buf_.empty()) {
        size_t n = wd_tc ? std::min<size_t>(wd_tc, wd_buf_.size()) : wd_buf_.size();
        for (size_t i = 0; i < n; ++i) dma_write_(dma_addr_ + static_cast<uint32_t>(i), wd_buf_[i]);
        dma_addr_ += static_cast<uint32_t>(n);
        wd_buf_.clear();
        rem = (wd_tc > n) ? (wd_tc - static_cast<uint32_t>(n)) : 0u;
      } else if (dma_armed_ && !data_in) {
        const uint8_t c0 = wd_cdb_[0];
        const bool has_data_out = (c0 == 0x0Au || c0 == 0x2Au || c0 == 0x15u || c0 == 0x55u ||
                                   c0 == 0x04u || c0 == 0x07u || c0 == 0x2Eu || c0 == 0x3Bu);
        if (has_data_out) rem = 0;
      }
      wd_regs_[0x12] = static_cast<uint8_t>((rem >> 16) & 0xFFu);
      wd_regs_[0x13] = static_cast<uint8_t>((rem >> 8) & 0xFFu);
      wd_regs_[0x14] = static_cast<uint8_t>(rem & 0xFFu);
      wd_regs_[0x0F] = st;
      wd_regs_[0x10] = 0x60;  // Command Phase = Command Complete
      wd_regs_[0x17] = 0x16;  // Select & Transfer complete
    }
    dma_armed_ = false;
    wd_aux_ = 0x80u;
    istat_ |= 0xD0u;
    return;
  }
  wd_regs_[0x17] = 0x85;
  wd_aux_ = 0x80u;
  istat_ |= 0xD0u;
}

static constexpr uint32_t kDiskPort = 0x00A00000u;  // free space on a real A4091

bool A2090Scsi::mem_read8(uint32_t addr, uint8_t& val) {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  uint32_t span = (mode_ == 5) ? 0x01000000u : 0x10000u;
  if (addr < base_addr_ || addr >= base_addr_ + span) return false;
  uint32_t off = addr - base_addr_;
  if (mode_ == 5) {
    // A4091 ROM is 8-bit, presented nibble-wide: each file byte occupies four board addresses.
    if (!rom_.empty() && off < 0x00800000u) {
      ++dbg_rom_reads_;
      const uint32_t i = off >> 2;
      const uint32_t lane = off & 3u;
      if (i < rom_.size()) {
        const uint8_t b = rom_[i];
        if (lane == 0u) val = static_cast<uint8_t>(b | 0x0Fu);
        else if (lane == 2u) val = static_cast<uint8_t>((b << 4) | 0x0Fu);
        else val = 0xFFu;
      } else {
        val = 0xFFu;
      }
      if (off >= 0x0200u && off < 0x0280u) {
        if (dbg_diag_reads_ < 12) {
          std::snprintf(dbg_diag_log_ + std::strlen(dbg_diag_log_),
                        sizeof(dbg_diag_log_) - std::strlen(dbg_diag_log_),
                        "%s%03x=%02x", dbg_diag_reads_ ? "," : "", off, val);
        }
        ++dbg_diag_reads_;
      }
      return true;
    }
    if (port_transfer_ && off >= kDiskPort && off < kDiskPort + 0x30u) {
      const uint32_t r = off - kDiskPort;
      uint32_t v = 0;
      if (r < 4u) v = 0x47543634u;  // 'GT64'
      if (r >= 0x10u) v = port_present_(static_cast<int>((r - 0x10u) >> 2)) ? 1u : 0u;
      val = static_cast<uint8_t>(v >> (24u - 8u * (r & 3u)));
      return true;
    }
    if (off == 0x008C0003u) {
      val = 0xFFu;  // DIP: SCSI ID 7, active-low
      return true;
    }
    if ((off >= 0x00800000u && off < 0x00880000u) || (off >= 0x00000800u && off < 0x00000840u)) {
      ++dbg_ncr_reads_;
      const uint32_t r = (off & 0xFFu) ^ 3u;  // 53C710 big-endian byte lanes
      auto rd_le32 = [](uint32_t reg, uint32_t idx) -> uint8_t {
        return static_cast<uint8_t>((reg >> ((idx & 3u) * 8u)) & 0xFFu);
      };
      if (r == 0x00u) { val = ncr_scntl0_; return true; }
      if (r == 0x01u) { val = ncr_scntl1_; return true; }
      if (r == 0x02u) { val = ncr_sdid_; return true; }
      if (r == 0x03u) { val = ncr_sien_; return true; }
      if (r == 0x04u) { val = ncr_scid_; return true; }
      if (r == 0x08u) { val = ncr_sfbr_; return true; }
      if (r == 0x0Cu) { uint8_t v = ncr_dstat_; ncr_dstat_ = 0x80u; ncr_istat_ &= ~0x01u; val = v; return true; }
      if (r == 0x0Du) { uint8_t v = ncr_sstat0_; ncr_sstat0_ = 0x00u; ncr_istat_ &= ~0x02u; val = v; return true; }
      if (r == 0x0Fu) { val = wd_regs_[0x0F]; return true; }
      if (r == 0x16u) {
        val = 0x21u;
        if (ncr_istat_ & 0x20u) val |= 0x40u;
        ncr_istat_ &= ~0x20u;
        return true;
      }
      if (r == 0x21u) { val = ncr_istat_; return true; }
      if (r == 0x39u) { val = ncr_dien_; return true; }
      if (r >= 0x10u && r < 0x14u) { val = rd_le32(ncr_dsa_, r); return true; }
      if (r >= 0x1Cu && r < 0x20u) { val = rd_le32(ncr_temp_, r); return true; }
      if (r >= 0x28u && r < 0x2Cu) { val = rd_le32(ncr_dnad_, r); return true; }
      if (r >= 0x2Cu && r < 0x30u) { val = rd_le32(ncr_dsp_, r); return true; }
      if (r >= 0x30u && r < 0x34u) { val = rd_le32(ncr_dsps_, r); return true; }
      if (r >= 0x34u && r < 0x38u) { val = rd_le32(ncr_scratch_, r); return true; }
      val = 0x00;
      return true;
    }
    val = 0x00;
    return true;
  }
  // Autoboot ROM window at $2000..$7FFF
  if (!rom_.empty() && off >= 0x2000u && off < 0x2000u + rom_.size()) {
    val = rom_[off - 0x2000u];
    return true;
  }
  if (off >= 0xA0u && off < 0xE0u) {
    uint32_t r = off - 0xA0u;
    if (r == 0x00u) { val = ncr_scntl0_; return true; }
    if (r == 0x01u) { val = ncr_scntl1_; return true; }
    if (r == 0x02u) { val = ncr_sdid_; return true; }
    if (r == 0x03u) { val = ncr_sien_; return true; }
    if (r == 0x04u) { val = ncr_scid_; return true; }
    if (r == 0x0Cu) { uint8_t v = ncr_dstat_; ncr_dstat_ = 0x80u; ncr_istat_ &= ~0x01u; val = v; return true; }
    if (r == 0x0Du) { uint8_t v = ncr_sstat0_; ncr_sstat0_ = 0x00u; ncr_istat_ &= ~0x02u; val = v; return true; }
    if (r == 0x0Fu) { val = wd_regs_[0x0F]; return true; }  // Last SCSI status byte
    if (r == 0x21u) { val = ncr_istat_; return true; }
    if (r == 0x39u) { val = ncr_dien_; return true; }
    if (r >= 0x10u && r < 0x14u) { val = static_cast<uint8_t>((ncr_dsa_ >> ((3u - (r & 3u)) * 8u)) & 0xFFu); return true; }
    if (r >= 0x2Cu && r < 0x30u) { val = static_cast<uint8_t>((ncr_dsp_ >> ((3u - (r & 3u)) * 8u)) & 0xFFu); return true; }
    if (r >= 0x30u && r < 0x34u) { val = static_cast<uint8_t>((ncr_dsps_ >> ((3u - (r & 3u)) * 8u)) & 0xFFu); return true; }
    if (r >= 0x34u && r < 0x38u) { val = static_cast<uint8_t>((ncr_scratch_ >> ((3u - (r & 3u)) * 8u)) & 0xFFu); return true; }
  }
  if (off == 0x40u) { val = 0x00; return true; }
  if (off == 0x41u) { val = istat_ | 0x01u; return true; }  // Bit 0 = ISTR_FE (FIFO empty)
  if (off == 0x42u) { val = 0x00; return true; }
  if (off == 0x43u) { val = ctrl_; return true; }
  if (off == 0x90u || off == 0x91u) {
    val = (wd_aux_ & 0x80u) | (wd_pos_ < wd_buf_.size() ? 0x01u : 0x00u);
    return true;
  }
  if (off == 0x92u || off == 0x93u) {
    uint8_t r = wd_sasr_ & 0x1Fu;
    if (r == 0x1Fu) {
      val = (wd_aux_ & 0x80u) | (wd_pos_ < wd_buf_.size() ? 0x01u : 0x00u);
      return true;
    }
    if (r == 0x19u) {
      val = (wd_pos_ < wd_buf_.size()) ? wd_buf_[wd_pos_++] : 0;
      return true;
    }
    val = wd_regs_[r];
    if (r == 0x17u) {
      wd_aux_ &= ~0x80u;  // Reading SCSI_STATUS clears WD33C93A INT
      istat_ &= ~0xD0u;
    }
    if (wd_sasr_ != 0x1Fu && wd_sasr_ != 0x19u) wd_sasr_ = (wd_sasr_ + 1) & 0x1Fu;
    return true;
  }
  val = 0x00;
  return true;
}

bool A2090Scsi::mem_write8(uint32_t addr, uint8_t val) {
  if (enabled_ && configured_ && mode_ == 5 && base_addr_ != 0 && port_transfer_ &&
      addr - base_addr_ >= kDiskPort + 0x10u && addr - base_addr_ < kDiskPort + 0x30u) {
    port_arg_ = (port_arg_ << 8) | val;
    if ((addr & 3u) == 3u) port_transfer_(static_cast<int>((addr - base_addr_ - kDiskPort - 0x10u) >> 2), port_arg_);
    return true;
  }
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  uint32_t span = (mode_ == 5) ? 0x01000000u : 0x10000u;
  if (addr < base_addr_ || addr >= base_addr_ + span) return false;
  uint32_t off = addr - base_addr_;
  if (mode_ == 5) {
    if ((off >= 0x00800000u && off < 0x00880000u) || (off >= 0x00000800u && off < 0x00000840u)) {
      ++dbg_ncr_writes_;
      const uint32_t r = (off & 0xFFu) ^ 3u;
      auto wr_le32 = [](uint32_t& reg, uint32_t idx, uint8_t v) {
        const uint32_t sh = (idx & 3u) * 8u;
        reg = (reg & ~(0xFFu << sh)) | (static_cast<uint32_t>(v) << sh);
      };
      if (r == 0x00u) { ncr_scntl0_ = val; return true; }
      if (r == 0x01u) { ncr_scntl1_ = val; return true; }
      if (r == 0x02u) { ncr_sdid_ = val; return true; }
      if (r == 0x03u) { ncr_sien_ = val; return true; }
      if (r == 0x04u) { ncr_scid_ = val; return true; }
      if (r == 0x08u) { ncr_sfbr_ = val; return true; }
      if (r == 0x21u) {
        if (val & 0x40u) {
          ncr_istat_ = 0;
          ncr_dstat_ = 0x80u;
          ncr_sstat0_ = 0;
          ncr_waiting_reselect_ = false;
        } else {
          const bool sigp = (val & 0x20u) != 0;
          ncr_istat_ = static_cast<uint8_t>((val & ~0x03u) | (ncr_istat_ & 0x03u));
          if (sigp && ncr_waiting_reselect_) {
            ncr_waiting_reselect_ = false;
            ncr_dsp_ = ncr_reselect_alt_;
            exec_ncr_script();
          }
        }
        return true;
      }
      if (r == 0x39u) { ncr_dien_ = val; return true; }
      if (r >= 0x10u && r < 0x14u) { wr_le32(ncr_dsa_, r, val); return true; }
      if (r >= 0x1Cu && r < 0x20u) { wr_le32(ncr_temp_, r, val); return true; }
      if (r >= 0x28u && r < 0x2Cu) { wr_le32(ncr_dnad_, r, val); return true; }
      if (r >= 0x2Cu && r < 0x30u) {
        wr_le32(ncr_dsp_, r, val);
        if (r == 0x2Cu) exec_ncr_script();  // BE LSB lane is written last on a long store to DSP
        return true;
      }
      if (r >= 0x30u && r < 0x34u) { wr_le32(ncr_dsps_, r, val); return true; }
      if (r >= 0x34u && r < 0x38u) { wr_le32(ncr_scratch_, r, val); return true; }
      return true;
    }
    return true;
  }
  if (off >= 0xA0u && off < 0xE0u) {
    uint32_t r = off - 0xA0u;
    auto wr_be32 = [](uint32_t& reg, uint32_t bidx, uint8_t v) {
      uint32_t sh = (3u - (bidx & 3u)) * 8u;
      reg = (reg & ~(0xFFu << sh)) | (static_cast<uint32_t>(v) << sh);
    };
    if (r == 0x00u) { ncr_scntl0_ = val; return true; }
    if (r == 0x01u) { ncr_scntl1_ = val; return true; }
    if (r == 0x02u) { ncr_sdid_ = val; return true; }
    if (r == 0x03u) { ncr_sien_ = val; return true; }
    if (r == 0x04u) { ncr_scid_ = val; return true; }
    if (r == 0x21u) {
      if (val & 0x40u) { ncr_istat_ = 0; ncr_dstat_ = 0x80u; ncr_sstat0_ = 0; }
      return true;
    }
    if (r == 0x39u) { ncr_dien_ = val; return true; }
    if (r >= 0x10u && r < 0x14u) { wr_be32(ncr_dsa_, r & 3u, val); return true; }
    if (r >= 0x2Cu && r < 0x30u) {
      wr_be32(ncr_dsp_, r & 3u, val);
      if ((r & 3u) == 3u) exec_ncr_script();
      return true;
    }
    if (r >= 0x30u && r < 0x34u) { wr_be32(ncr_dsps_, r & 3u, val); return true; }
    if (r >= 0x34u && r < 0x38u) { wr_be32(ncr_scratch_, r & 3u, val); return true; }
    return true;
  }
  if (off == 0x43u) { ctrl_ = val; return true; }
  if (off >= 0x80u && off < 0x84u) {
    uint32_t shift = (3u - (off & 3u)) * 8u;
    dma_len_ = (dma_len_ & ~(0xFFu << shift)) | (static_cast<uint32_t>(val) << shift);
    return true;
  }
  if (off >= 0x84u && off < 0x88u) {
    uint32_t shift = (3u - (off & 3u)) * 8u;
    dma_addr_ = (dma_addr_ & ~(0xFFu << shift)) | (static_cast<uint32_t>(val) << shift);
    return true;
  }
  if (off == 0x90u || off == 0x91u) { wd_sasr_ = val & 0x1Fu; return true; }
  if (off == 0x92u || off == 0x93u) {
    uint8_t r = wd_sasr_ & 0x1Fu;
    if (r >= 0x03u && r <= 0x0Eu) wd_cdb_[r - 0x03u] = val;
    if (r == 0x18u) {
      exec_wd_cmd(val);
    } else {
      wd_regs_[r] = val;
      if (wd_sasr_ != 0x1Fu && wd_sasr_ != 0x19u) wd_sasr_ = (wd_sasr_ + 1) & 0x1Fu;
    }
    return true;
  }
  if (off == 0xE0u || off == 0xE1u) { dma_armed_ = true; return true; }
  if (off == 0xE2u || off == 0xE3u) { dma_armed_ = false; return true; }
  if (off == 0xE4u || off == 0xE5u) { istat_ &= ~0xF0u; return true; }
  if (off == 0xE8u || off == 0xE9u) { return true; }
  return true;
}

bool A2090Scsi::mem_read16(uint32_t addr, uint16_t& val) {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  uint32_t span = (mode_ == 5) ? 0x01000000u : 0x10000u;
  if (addr < base_addr_ || addr >= base_addr_ + span) return false;
  uint8_t hi = 0, lo = 0;
  mem_read8(addr, hi);
  mem_read8(addr + 1, lo);
  val = static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
  return true;
}

bool A2090Scsi::mem_write16(uint32_t addr, uint16_t val) {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  uint32_t span = (mode_ == 5) ? 0x01000000u : 0x10000u;
  if (addr < base_addr_ || addr >= base_addr_ + span) return false;
  mem_write8(addr, static_cast<uint8_t>(val >> 8));
  mem_write8(addr + 1, static_cast<uint8_t>(val));
  return true;
}

// --- A2630Card ---

void A2630Card::reset(bool enabled) {
  enabled_ = enabled;
  configured_ = false;
  base_addr_ = 0;
  if (enabled_) {
    ram_.assign(4u * 1024u * 1024u, 0);
  } else {
    ram_.clear();
  }
}

bool A2630Card::autoconfig_read(uint32_t addr, uint8_t& val) const {
  if (!enabled_ || configured_) return false;
  return std_autoconfig_read(addr, 0xE7u, 0x51u, 0x00u, 0x0202u, val);  // Commodore A2630 4 MB RAM (514/81)
}

bool A2630Card::autoconfig_write(uint32_t addr, uint8_t val) {
  if (!enabled_ || configured_) return false;
  uint32_t off = addr & 0xFFu;
  if (off == 0x48u) {
    base_addr_ = static_cast<uint32_t>(val) << 16;
    configured_ = true;
    return true;
  }
  if (off == 0x4Cu || off == 0x4Eu) {
    base_addr_ = 0;
    configured_ = true;
    return true;
  }
  return true;
}

bool A2630Card::mem_read8(uint32_t addr, uint8_t& val) const {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  if (addr < base_addr_ || addr - base_addr_ >= ram_.size()) return false;
  val = ram_[addr - base_addr_];
  return true;
}

bool A2630Card::mem_write8(uint32_t addr, uint8_t val) {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  if (addr < base_addr_ || addr - base_addr_ >= ram_.size()) return false;
  ram_[addr - base_addr_] = val;
  return true;
}

bool A2630Card::mem_read16(uint32_t addr, uint16_t& val) const {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  if (addr < base_addr_ || addr + 1 - base_addr_ >= ram_.size()) return false;
  uint32_t off = addr - base_addr_;
  val = static_cast<uint16_t>((static_cast<uint16_t>(ram_[off]) << 8) | ram_[off + 1]);
  return true;
}

bool A2630Card::mem_write16(uint32_t addr, uint16_t val) {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  if (addr < base_addr_ || addr + 1 - base_addr_ >= ram_.size()) return false;
  uint32_t off = addr - base_addr_;
  ram_[off] = static_cast<uint8_t>(val >> 8);
  ram_[off + 1] = static_cast<uint8_t>(val);
  return true;
}

// --- Zorro2RamCard ---

static uint8_t z2_er_type_for_kb(uint32_t kb) {
  switch (kb) {
    case 512:  return 0xE4u;  // 512 KB
    case 1024: return 0xE5u;  // 1 MB
    case 2048: return 0xE6u;  // 2 MB
    case 4096: return 0xE7u;  // 4 MB
    case 8192: return 0xE0u;  // 8 MB
    default:   return 0xE6u;
  }
}

void Zorro2RamCard::reset(bool enabled, uint32_t size_kb, uint16_t manuf_id, uint8_t prod_id) {
  enabled_ = enabled && size_kb > 0;
  total_kb_ = enabled_ ? size_kb : 0;
  manuf_id_ = manuf_id;
  prod_id_ = prod_id;
  unit_count_ = 0;
  next_unit_ = 0;
  for (auto& u : units_) {
    u.base = 0;
    u.size_bytes = 0;
    u.er_type = 0xE6;
    u.configured = false;
    u.ram.clear();
  }
  if (!enabled_) return;
  if (size_kb == 1536) {
    // 1.5 MB (e.g. GargantuaRAM 1.5 MB): two chained Zorro II AutoConfig regions (1 MB + 512 KB).
    unit_count_ = 2;
    units_[0].size_bytes = 1024u * 1024u;
    units_[0].er_type = z2_er_type_for_kb(1024);
    units_[0].ram.assign(units_[0].size_bytes, 0);
    units_[1].size_bytes = 512u * 1024u;
    units_[1].er_type = z2_er_type_for_kb(512);
    units_[1].ram.assign(units_[1].size_bytes, 0);
  } else {
    unit_count_ = 1;
    units_[0].size_bytes = size_kb * 1024u;
    units_[0].er_type = z2_er_type_for_kb(size_kb);
    units_[0].ram.assign(units_[0].size_bytes, 0);
  }
}

bool Zorro2RamCard::autoconfig_read(uint32_t addr, uint8_t& val) const {
  if (!enabled_ || next_unit_ >= unit_count_) return false;
  const Unit& u = units_[next_unit_];
  return std_autoconfig_read(addr, u.er_type, prod_id_, 0x00u, manuf_id_, val);
}

bool Zorro2RamCard::autoconfig_write(uint32_t addr, uint8_t val) {
  if (!enabled_ || next_unit_ >= unit_count_) return false;
  uint32_t off = addr & 0xFFu;
  Unit& u = units_[next_unit_];
  if (off == 0x48u) {
    u.base = static_cast<uint32_t>(val) << 16;
    u.configured = true;
    ++next_unit_;
    return true;
  }
  if (off == 0x4Cu || off == 0x4Eu) {
    u.base = 0;
    u.configured = true;
    ++next_unit_;
    return true;
  }
  return true;
}

bool Zorro2RamCard::mem_read8(uint32_t addr, uint8_t& val) const {
  if (!enabled_) return false;
  for (int i = 0; i < unit_count_; ++i) {
    const Unit& u = units_[i];
    if (u.configured && u.base != 0 && addr >= u.base && addr - u.base < u.size_bytes) {
      val = u.ram[addr - u.base];
      return true;
    }
  }
  return false;
}

bool Zorro2RamCard::mem_write8(uint32_t addr, uint8_t val) {
  if (!enabled_) return false;
  for (int i = 0; i < unit_count_; ++i) {
    Unit& u = units_[i];
    if (u.configured && u.base != 0 && addr >= u.base && addr - u.base < u.size_bytes) {
      u.ram[addr - u.base] = val;
      return true;
    }
  }
  return false;
}

bool Zorro2RamCard::mem_read16(uint32_t addr, uint16_t& val) const {
  if (!enabled_) return false;
  for (int i = 0; i < unit_count_; ++i) {
    const Unit& u = units_[i];
    if (u.configured && u.base != 0 && addr >= u.base && addr + 1 - u.base < u.size_bytes) {
      uint32_t off = addr - u.base;
      val = static_cast<uint16_t>((static_cast<uint16_t>(u.ram[off]) << 8) | u.ram[off + 1]);
      return true;
    }
  }
  return false;
}

bool Zorro2RamCard::mem_write16(uint32_t addr, uint16_t val) {
  if (!enabled_) return false;
  for (int i = 0; i < unit_count_; ++i) {
    Unit& u = units_[i];
    if (u.configured && u.base != 0 && addr >= u.base && addr + 1 - u.base < u.size_bytes) {
      uint32_t off = addr - u.base;
      u.ram[off] = static_cast<uint8_t>(val >> 8);
      u.ram[off + 1] = static_cast<uint8_t>(val);
      return true;
    }
  }
  return false;
}

// --- A2232Serial ---

void A2232Serial::reset(bool enabled) {
  enabled_ = enabled;
  configured_ = false;
  cpu_running_ = false;
  base_addr_ = 0;
  tx_buf_.clear();
  if (enabled_) {
    sram_.assign(0x4000u, 0);  // 16 KB dual-port 65CE02 SRAM
    // Populate default A2232 crystal speed & 7-port ready flags in shared SRAM
    sram_[0x3FFA] = 0xAA;
    sram_[0x3FFB] = 0x55;
    if (!in_path_.empty()) set_input_file(in_path_);
  } else {
    sram_.clear();
  }
}

void A2232Serial::set_output_file(const std::string& path) {
  out_path_ = path;
}

bool A2232Serial::set_input_file(const std::string& path) {
  in_path_ = path;
  rx_buf_.clear();
  rx_pos_ = 0;
  if (path.empty()) return false;
  std::ifstream f(path, std::ios::binary | std::ios::ate);
  if (!f) return false;
  const auto sz = f.tellg();
  if (sz <= 0) return true;
  rx_buf_.resize(static_cast<size_t>(sz));
  f.seekg(0, std::ios::beg);
  f.read(reinterpret_cast<char*>(rx_buf_.data()), sz);
  return true;
}

void A2232Serial::queue_rx_data(const std::string& bytes) {
  rx_buf_.insert(rx_buf_.end(), bytes.begin(), bytes.end());
}

void A2232Serial::emit_tx_byte(uint8_t b) {
  tx_buf_.push_back(static_cast<char>(b));
  if (!out_path_.empty()) {
    std::ofstream f(out_path_, std::ios::binary | std::ios::app);
    if (f) f.put(static_cast<char>(b));
  }
}

uint8_t A2232Serial::pop_rx_byte() {
  if (rx_pos_ < rx_buf_.size()) {
    return rx_buf_[rx_pos_++];
  }
  return 0;
}

bool A2232Serial::autoconfig_read(uint32_t addr, uint8_t& val) const {
  if (!enabled_ || configured_) return false;
  // Commodore (0x0202) Product 70 (0x46), 64 KB Zorro II I/O window (0xC1)
  return std_autoconfig_read(addr, 0xC1u, 0x46u, 0x00u, 0x0202u, val);
}

bool A2232Serial::autoconfig_write(uint32_t addr, uint8_t val) {
  if (!enabled_ || configured_) return false;
  uint32_t off = addr & 0xFFu;
  if (off == 0x48u) {
    base_addr_ = static_cast<uint32_t>(val) << 16;
    configured_ = true;
    return true;
  }
  if (off == 0x4Cu || off == 0x4Eu) {
    base_addr_ = 0;
    configured_ = true;
    return true;
  }
  return true;
}

bool A2232Serial::mem_read8(uint32_t addr, uint8_t& val) {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  if (addr < base_addr_ || addr >= base_addr_ + 0x10000u) return false;
  const uint32_t off = addr - base_addr_;
  // Port register window at $3F00..$3F6F (7 ports, 16 bytes each) or $4010..$402B
  if (off >= 0x3F00u && off < 0x3F70u) {
    const uint32_t reg = off & 0x0Fu;
    if (reg == 1) { val = pop_rx_byte(); return true; }
    if (reg == 2) {
      val = static_cast<uint8_t>((rx_available() > 0 ? 0x01u : 0x00u) | 0x0Eu | (cpu_running_ ? 0x80u : 0x00u));
      return true;
    }
    if (reg == 3) {
      val = static_cast<uint8_t>(std::min<size_t>(255, rx_available()));
      return true;
    }
  }
  if (off < 0x4000u && !sram_.empty()) {
    val = sram_[off];
    return true;
  }
  if (off >= 0x8000u && off < 0xC000u) {
    cpu_running_ = false;  // 65CE02 Reset strobe
    val = 0;
    return true;
  }
  if (off >= 0xC000u) {
    cpu_running_ = true;   // 65CE02 Start strobe
    val = 0x80;
    return true;
  }
  val = 0;
  return true;
}

bool A2232Serial::mem_write8(uint32_t addr, uint8_t val) {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  if (addr < base_addr_ || addr >= base_addr_ + 0x10000u) return false;
  const uint32_t off = addr - base_addr_;
  if (off >= 0x3F00u && off < 0x3F70u) {
    const uint32_t reg = off & 0x0Fu;
    if (reg == 0) {
      emit_tx_byte(val);
      if (off < sram_.size()) sram_[off] = val;
      return true;
    }
  }
  if (off < 0x4000u && !sram_.empty()) {
    sram_[off] = val;
    return true;
  }
  if (off >= 0x8000u && off < 0xC000u) {
    cpu_running_ = false;
    return true;
  }
  if (off >= 0xC000u) {
    cpu_running_ = true;
    return true;
  }
  return true;
}

bool A2232Serial::mem_read16(uint32_t addr, uint16_t& val) {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  if (addr < base_addr_ || addr + 1 >= base_addr_ + 0x10000u) return false;
  uint8_t hi = 0, lo = 0;
  mem_read8(addr, hi);
  mem_read8(addr + 1, lo);
  val = static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
  return true;
}

bool A2232Serial::mem_write16(uint32_t addr, uint16_t val) {
  if (!enabled_ || !configured_ || base_addr_ == 0) return false;
  if (addr < base_addr_ || addr + 1 >= base_addr_ + 0x10000u) return false;
  mem_write8(addr, static_cast<uint8_t>(val >> 8));
  mem_write8(addr + 1, static_cast<uint8_t>(val));
  return true;
}

// ============================================================================
// Phase 5 CyberStorm PPC: PowerPC 604e RISC Co-Processor + $F60000 Bridge
// ============================================================================

void Ppc604e::set_clock_mhz(int mhz) {
  if (is_603e_) {
    if (mhz != 160 && mhz != 200 && mhz != 240 && mhz != 250) mhz = 200;
  } else {
    if (mhz != 150 && mhz != 180 && mhz != 200 && mhz != 233) mhz = 200;
  }
  clock_mhz_ = mhz;
  // Set HID1 PLL configuration field (bits 0..4 in PPC bit numbering -> bits 31..27)
  uint32_t pll = (mhz >= 240) ? 0x8u : (mhz == 233 ? 0x7u : (mhz == 200 ? 0x6u : (mhz >= 160 ? 0x5u : 0x3u)));
  hid1 = pll << 28;
}

void Ppc604e::reset(bool enabled, int clock_mhz, bool is_603e) {
  enabled_ = enabled;
  is_603e_ = is_603e;
  running_ = false;
  halted_ = false;
  set_clock_mhz(clock_mhz);
  std::memset(gpr, 0, sizeof(gpr));
  for (int i = 0; i < 32; ++i) fpr[i] = 0.0;
  entry_pc_ = 0x08000000u;
  pc = entry_pc_;
  lr = 0;
  ctr = 0;
  cr = 0;
  xer = 0;
  fpscr = 0;
  msr = 0x00000040u;
  pvr = is_603e_ ? kPvr603e : kPvr604e;
  hid0 = 0x0000C000u;
  srr0 = 0;
  srr1 = 0;
  std::memset(sprg, 0, sizeof(sprg));
  sdr1 = 0;
  dar = 0;
  dsisr = 0;
  dec = 0xFFFFFFFFu;
  tb = 0;
  insns_executed = 0;
  std::memset(mbox_, 0, sizeof(mbox_));
  ctrl_ = enabled ? 0x81u : 0x00u;  // Bit 7 = PPC present, Bit 0 = held in reset until started
  irq_stat_ = 0;
  irq_ena_ = 0x03u;
  reserve_addr_ = 0;
  reserve_valid_ = false;
}

uint8_t Ppc604e::read8(uint32_t addr) const {
  return mem_read8_ ? mem_read8_(addr) : 0;
}

void Ppc604e::write8(uint32_t addr, uint8_t val) {
  if (mem_write8_) mem_write8_(addr, val);
}

uint16_t Ppc604e::read16(uint32_t addr) const {
  return static_cast<uint16_t>((static_cast<uint16_t>(read8(addr)) << 8) | read8(addr + 1));
}

void Ppc604e::write16(uint32_t addr, uint16_t val) {
  write8(addr, static_cast<uint8_t>(val >> 8));
  write8(addr + 1, static_cast<uint8_t>(val));
}

uint32_t Ppc604e::read32(uint32_t addr) const {
  return (static_cast<uint32_t>(read8(addr)) << 24) |
         (static_cast<uint32_t>(read8(addr + 1)) << 16) |
         (static_cast<uint32_t>(read8(addr + 2)) << 8) |
         static_cast<uint32_t>(read8(addr + 3));
}

void Ppc604e::write32(uint32_t addr, uint32_t val) {
  write8(addr, static_cast<uint8_t>(val >> 24));
  write8(addr + 1, static_cast<uint8_t>(val >> 16));
  write8(addr + 2, static_cast<uint8_t>(val >> 8));
  write8(addr + 3, static_cast<uint8_t>(val));
}

void Ppc604e::set_cr_field(int field, uint8_t nib) {
  int shift = (7 - (field & 7)) * 4;
  cr = (cr & ~(0xFu << shift)) | ((static_cast<uint32_t>(nib) & 0xFu) << shift);
}

uint8_t Ppc604e::get_cr_field(int field) const {
  int shift = (7 - (field & 7)) * 4;
  return static_cast<uint8_t>((cr >> shift) & 0xFu);
}

void Ppc604e::update_cr0(int32_t res) {
  uint8_t c = (res < 0) ? 0x8u : (res > 0 ? 0x4u : 0x2u);
  if (xer & 0x80000000u) c |= 0x1u;  // SO (Summary Overflow)
  set_cr_field(0, c);
}

bool Ppc604e::eval_branch_cond(uint8_t bo, uint8_t bi) {
  bool ctr_ok = true;
  if ((bo & 0x04u) == 0) {
    --ctr;
    ctr_ok = ((bo & 0x02u) != 0) ? (ctr == 0) : (ctr != 0);
  }
  bool cond_ok = true;
  if ((bo & 0x10u) == 0) {
    bool bit = ((cr >> (31 - (bi & 31))) & 1u) != 0;
    cond_ok = ((bo & 0x08u) != 0) ? bit : !bit;
  }
  return ctr_ok && cond_ok;
}

void Ppc604e::step() {
  if (!enabled_ || !running_ || halted_) return;

  const uint32_t cur_pc = pc;
  const uint32_t insn = read32(cur_pc);
  uint32_t next_pc = cur_pc + 4;
  ++insns_executed;
  ++tb;
  if (dec > 0) --dec;

  const uint32_t op = (insn >> 26) & 0x3Fu;
  const uint32_t rd = (insn >> 21) & 0x1Fu;
  const uint32_t rs = rd;
  const uint32_t ra = (insn >> 16) & 0x1Fu;
  const uint32_t rb = (insn >> 11) & 0x1Fu;
  const int32_t simm = static_cast<int16_t>(insn & 0xFFFFu);
  const uint32_t uimm = insn & 0xFFFFu;
  const bool rc = (insn & 1u) != 0;

  auto ra_or_0 = [&]() -> uint32_t { return ra == 0 ? 0u : gpr[ra]; };

  switch (op) {
    case 7:  // mulli
      gpr[rd] = static_cast<uint32_t>(static_cast<int32_t>(gpr[ra]) * simm);
      break;
    case 8: {  // subfic
      uint64_t a = ~static_cast<uint64_t>(gpr[ra]);
      uint64_t b = static_cast<uint32_t>(simm);
      uint64_t s = a + b + 1ull;
      if (s >> 32) xer |= 0x20000000u; else xer &= ~0x20000000u;
      gpr[rd] = static_cast<uint32_t>(s);
      break;
    }
    case 10: {  // cmpli
      int bf = static_cast<int>((rd >> 2) & 7u);
      uint32_t a = gpr[ra];
      uint8_t c = (a < uimm) ? 0x8u : (a > uimm ? 0x4u : 0x2u);
      if (xer & 0x80000000u) c |= 0x1u;
      set_cr_field(bf, c);
      break;
    }
    case 11: {  // cmpi
      int bf = static_cast<int>((rd >> 2) & 7u);
      int32_t a = static_cast<int32_t>(gpr[ra]);
      uint8_t c = (a < simm) ? 0x8u : (a > simm ? 0x4u : 0x2u);
      if (xer & 0x80000000u) c |= 0x1u;
      set_cr_field(bf, c);
      break;
    }
    case 12:  // addic
    case 13: {  // addic.
      uint64_t s = static_cast<uint64_t>(gpr[ra]) + static_cast<uint32_t>(simm);
      if (s >> 32) xer |= 0x20000000u; else xer &= ~0x20000000u;
      gpr[rd] = static_cast<uint32_t>(s);
      if (op == 13) update_cr0(static_cast<int32_t>(gpr[rd]));
      break;
    }
    case 14:  // addi (li when ra==0)
      gpr[rd] = ra_or_0() + static_cast<uint32_t>(simm);
      break;
    case 15:  // addis (lis when ra==0)
      gpr[rd] = ra_or_0() + (uimm << 16);
      break;
    case 16: {  // bc / bcl / bca / bcla
      uint8_t bo = static_cast<uint8_t>(rd);
      uint8_t bi = static_cast<uint8_t>(ra);
      int32_t bd = static_cast<int16_t>(insn & 0xFFFCu);
      if (insn & 1u) lr = next_pc;
      if (eval_branch_cond(bo, bi)) {
        next_pc = (insn & 2u) ? static_cast<uint32_t>(bd) : (cur_pc + static_cast<uint32_t>(bd));
      }
      break;
    }
    case 17:  // sc (System Call / Doorbell trap to 68k)
      srr0 = next_pc;
      srr1 = msr & 0x0000FF73u;
      irq_stat_ |= 0x02u;  // Assert PPC->68k doorbell interrupt
      halted_ = true;
      running_ = false;
      ctrl_ &= ~0x02u;
      break;
    case 18: {  // b / bl / ba / bla
      int32_t li = static_cast<int32_t>(insn & 0x03FFFFFCu);
      if (li & 0x02000000) li |= static_cast<int32_t>(0xFC000000u);
      if (insn & 1u) lr = next_pc;
      next_pc = (insn & 2u) ? static_cast<uint32_t>(li) : (cur_pc + static_cast<uint32_t>(li));
      break;
    }
    case 19: {  // bclr / bcctr / crlogical / isync / rfi
      uint32_t xo = (insn >> 1) & 0x3FFu;
      if (xo == 16) {  // bclr / blr
        uint32_t target = lr & ~3u;
        if (insn & 1u) lr = next_pc;
        if (eval_branch_cond(static_cast<uint8_t>(rd), static_cast<uint8_t>(ra))) {
          next_pc = target;
        }
      } else if (xo == 528) {  // bcctr / bctr
        uint32_t target = ctr & ~3u;
        if (insn & 1u) lr = next_pc;
        if ((rd & 0x10u) != 0 || (((cr >> (31 - ra)) & 1u) == ((rd >> 3) & 1u))) {
          next_pc = target;
        }
      } else if (xo == 50) {  // rfi
        msr = srr1;
        next_pc = srr0 & ~3u;
      } else if (xo == 150) {  // isync
        // No-op in in-order interpreter
      } else if (xo == 193 || xo == 449 || xo == 289 || xo == 257 || xo == 129 || xo == 33 || xo == 417) {
        bool ba_bit = ((cr >> (31 - ra)) & 1u) != 0;
        bool bb_bit = ((cr >> (31 - rb)) & 1u) != 0;
        bool r_bit = false;
        if (xo == 257) r_bit = ba_bit && bb_bit;           // crand
        else if (xo == 129) r_bit = ba_bit && !bb_bit;     // crandc
        else if (xo == 289) r_bit = (ba_bit == bb_bit);    // creqv
        else if (xo == 225) r_bit = !(ba_bit && bb_bit);   // crnand
        else if (xo == 33)  r_bit = !(ba_bit || bb_bit);   // crnor
        else if (xo == 449) r_bit = ba_bit || bb_bit;      // cror
        else if (xo == 417) r_bit = ba_bit || !bb_bit;     // crorc
        else if (xo == 193) r_bit = (ba_bit != bb_bit);    // crxor
        uint32_t mask = 1u << (31 - rd);
        if (r_bit) cr |= mask; else cr &= ~mask;
      }
      break;
    }
    case 20:  // rlwimi
    case 21:  // rlwinm
    case 23: {  // rlwnm
      uint32_t sh = (op == 23) ? (gpr[rb] & 31u) : rb;
      uint32_t mb = (insn >> 6) & 31u;
      uint32_t me = (insn >> 1) & 31u;
      uint32_t v = gpr[rs];
      uint32_t rot = (sh == 0) ? v : ((v << sh) | (v >> (32 - sh)));
      uint32_t m = 0;
      if (mb <= me) {
        for (uint32_t b = mb; b <= me; ++b) m |= (1u << (31 - b));
      } else {
        for (uint32_t b = 0; b <= me; ++b) m |= (1u << (31 - b));
        for (uint32_t b = mb; b <= 31; ++b) m |= (1u << (31 - b));
      }
      if (op == 20) gpr[ra] = (rot & m) | (gpr[ra] & ~m);
      else gpr[ra] = rot & m;
      if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
      break;
    }
    case 24:  // ori
      gpr[ra] = gpr[rs] | uimm;
      break;
    case 25:  // oris
      gpr[ra] = gpr[rs] | (uimm << 16);
      break;
    case 26:  // xori
      gpr[ra] = gpr[rs] ^ uimm;
      break;
    case 27:  // xoris
      gpr[ra] = gpr[rs] ^ (uimm << 16);
      break;
    case 28:  // andi.
      gpr[ra] = gpr[rs] & uimm;
      update_cr0(static_cast<int32_t>(gpr[ra]));
      break;
    case 29:  // andis.
      gpr[ra] = gpr[rs] & (uimm << 16);
      update_cr0(static_cast<int32_t>(gpr[ra]));
      break;
    case 31: {  // Extended integer / load-store / SPR opcodes
      uint32_t xo = (insn >> 1) & 0x3FFu;
      uint32_t xo9 = xo & 0x1FFu;
      switch (xo) {
        case 0: {  // cmp
          int bf = static_cast<int>((rd >> 2) & 7u);
          int32_t a = static_cast<int32_t>(gpr[ra]);
          int32_t b = static_cast<int32_t>(gpr[rb]);
          uint8_t c = (a < b) ? 0x8u : (a > b ? 0x4u : 0x2u);
          if (xer & 0x80000000u) c |= 0x1u;
          set_cr_field(bf, c);
          break;
        }
        case 32: {  // cmpl
          int bf = static_cast<int>((rd >> 2) & 7u);
          uint32_t a = gpr[ra];
          uint32_t b = gpr[rb];
          uint8_t c = (a < b) ? 0x8u : (a > b ? 0x4u : 0x2u);
          if (xer & 0x80000000u) c |= 0x1u;
          set_cr_field(bf, c);
          break;
        }
        case 19:  // mfcr
          gpr[rd] = cr;
          break;
        case 83:  // mfmsr
          gpr[rd] = msr;
          break;
        case 146:  // mtmsr
          msr = gpr[rs];
          break;
        case 144: {  // mtcrf
          uint32_t crm = (insn >> 12) & 0xFFu;
          uint32_t mask = 0;
          for (int i = 0; i < 8; ++i) {
            if (crm & (1u << (7 - i))) mask |= (0xFu << ((7 - i) * 4));
          }
          cr = (cr & ~mask) | (gpr[rs] & mask);
          break;
        }
        case 339: {  // mfspr
          uint32_t spr = ((rb << 5) | ra);
          switch (spr) {
            case 1:    gpr[rd] = xer; break;
            case 8:    gpr[rd] = lr; break;
            case 9:    gpr[rd] = ctr; break;
            case 18:   gpr[rd] = dsisr; break;
            case 19:   gpr[rd] = dar; break;
            case 22:   gpr[rd] = dec; break;
            case 25:   gpr[rd] = sdr1; break;
            case 26:   gpr[rd] = srr0; break;
            case 27:   gpr[rd] = srr1; break;
            case 268:  gpr[rd] = static_cast<uint32_t>(tb); break;
            case 269:  gpr[rd] = static_cast<uint32_t>(tb >> 32); break;
            case 272: case 273: case 274: case 275:
              gpr[rd] = sprg[spr - 272]; break;
            case 287:
            case 1007: gpr[rd] = pvr; break;
            case 1008: gpr[rd] = hid0; break;
            case 1009: gpr[rd] = hid1; break;
            default:   gpr[rd] = (((ra << 5) | rb) == 287u) ? pvr : 0; break;
          }
          break;
        }
        case 371: {  // mftb
          uint32_t tbr = ((rb << 5) | ra);
          gpr[rd] = (tbr == 269) ? static_cast<uint32_t>(tb >> 32) : static_cast<uint32_t>(tb);
          break;
        }
        case 467: {  // mtspr
          uint32_t spr = ((rb << 5) | ra);
          uint32_t v = gpr[rs];
          switch (spr) {
            case 1:    xer = v; break;
            case 8:    lr = v; break;
            case 9:    ctr = v; break;
            case 18:   dsisr = v; break;
            case 19:   dar = v; break;
            case 22:   dec = v; break;
            case 25:   sdr1 = v; break;
            case 26:   srr0 = v; break;
            case 27:   srr1 = v; break;
            case 272: case 273: case 274: case 275:
              sprg[spr - 272] = v; break;
            case 284:  tb = (tb & 0xFFFFFFFF00000000ull) | v; break;
            case 285:  tb = (static_cast<uint64_t>(v) << 32) | (tb & 0xFFFFFFFFull); break;
            case 1008: hid0 = v; break;
            default: break;
          }
          break;
        }
        case 28:   // and
          gpr[ra] = gpr[rs] & gpr[rb];
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        case 60:   // andc
          gpr[ra] = gpr[rs] & ~gpr[rb];
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        case 124:  // nor
          gpr[ra] = ~(gpr[rs] | gpr[rb]);
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        case 284:  // eqv
          gpr[ra] = ~(gpr[rs] ^ gpr[rb]);
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        case 316:  // xor
          gpr[ra] = gpr[rs] ^ gpr[rb];
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        case 412:  // orc
          gpr[ra] = gpr[rs] | ~gpr[rb];
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        case 444:  // or (mr)
          gpr[ra] = gpr[rs] | gpr[rb];
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        case 476:  // nand
          gpr[ra] = ~(gpr[rs] & gpr[rb]);
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        case 24: {  // slw
          uint32_t sh = gpr[rb] & 0x3Fu;
          gpr[ra] = (sh < 32) ? (gpr[rs] << sh) : 0u;
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        }
        case 536: {  // srw
          uint32_t sh = gpr[rb] & 0x3Fu;
          gpr[ra] = (sh < 32) ? (gpr[rs] >> sh) : 0u;
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        }
        case 792: {  // sraw
          uint32_t sh = gpr[rb] & 0x3Fu;
          int32_t sv = static_cast<int32_t>(gpr[rs]);
          if (sh == 0) {
            gpr[ra] = gpr[rs];
            xer &= ~0x20000000u;
          } else if (sh < 32) {
            gpr[ra] = static_cast<uint32_t>(sv >> sh);
            if (sv < 0 && (gpr[rs] & ((1u << sh) - 1u)) != 0) xer |= 0x20000000u;
            else xer &= ~0x20000000u;
          } else {
            gpr[ra] = (sv < 0) ? 0xFFFFFFFFu : 0u;
            if (sv < 0) xer |= 0x20000000u; else xer &= ~0x20000000u;
          }
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        }
        case 824: {  // srawi
          int32_t sv = static_cast<int32_t>(gpr[rs]);
          if (rb == 0) {
            gpr[ra] = gpr[rs];
            xer &= ~0x20000000u;
          } else {
            gpr[ra] = static_cast<uint32_t>(sv >> rb);
            if (sv < 0 && (gpr[rs] & ((1u << rb) - 1u)) != 0) xer |= 0x20000000u;
            else xer &= ~0x20000000u;
          }
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        }
        case 26: {  // cntlzw
          uint32_t v = gpr[rs];
          uint32_t n = 0;
          while (n < 32 && ((v & (0x80000000u >> n)) == 0)) ++n;
          gpr[ra] = n;
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        }
        case 922:  // extsh
          gpr[ra] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(gpr[rs])));
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        case 954:  // extsb
          gpr[ra] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(gpr[rs])));
          if (rc) update_cr0(static_cast<int32_t>(gpr[ra]));
          break;
        case 23:   // lwzx
        case 55: {  // lwzux
          uint32_t ea = ra_or_0() + gpr[rb];
          gpr[rd] = read32(ea);
          if (xo == 55 && ra != 0 && ra != rd) gpr[ra] = ea;
          break;
        }
        case 87:   // lbzx
        case 119: {  // lbzux
          uint32_t ea = ra_or_0() + gpr[rb];
          gpr[rd] = read8(ea);
          if (xo == 119 && ra != 0 && ra != rd) gpr[ra] = ea;
          break;
        }
        case 279:  // lhzx
        case 311: {  // lhzux
          uint32_t ea = ra_or_0() + gpr[rb];
          gpr[rd] = read16(ea);
          if (xo == 311 && ra != 0 && ra != rd) gpr[ra] = ea;
          break;
        }
        case 343:  // lhax
        case 375: {  // lhaux
          uint32_t ea = ra_or_0() + gpr[rb];
          gpr[rd] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(read16(ea))));
          if (xo == 375 && ra != 0 && ra != rd) gpr[ra] = ea;
          break;
        }
        case 151:  // stwx
        case 183: {  // stwux
          uint32_t ea = ra_or_0() + gpr[rb];
          write32(ea, gpr[rs]);
          if (xo == 183 && ra != 0) gpr[ra] = ea;
          break;
        }
        case 215:  // stbx
        case 247: {  // stbux
          uint32_t ea = ra_or_0() + gpr[rb];
          write8(ea, static_cast<uint8_t>(gpr[rs]));
          if (xo == 247 && ra != 0) gpr[ra] = ea;
          break;
        }
        case 407:  // sthx
        case 439: {  // sthux
          uint32_t ea = ra_or_0() + gpr[rb];
          write16(ea, static_cast<uint16_t>(gpr[rs]));
          if (xo == 439 && ra != 0) gpr[ra] = ea;
          break;
        }
        case 534: {  // lwbrx (byte-reversed 32-bit load)
          uint32_t ea = ra_or_0() + gpr[rb];
          uint32_t v = read32(ea);
          gpr[rd] = ((v & 0xFFu) << 24) | ((v & 0xFF00u) << 8) | ((v >> 8) & 0xFF00u) | ((v >> 24) & 0xFFu);
          break;
        }
        case 662: {  // stwbrx (byte-reversed 32-bit store)
          uint32_t ea = ra_or_0() + gpr[rb];
          uint32_t v = gpr[rs];
          uint32_t sw = ((v & 0xFFu) << 24) | ((v & 0xFF00u) << 8) | ((v >> 8) & 0xFF00u) | ((v >> 24) & 0xFFu);
          write32(ea, sw);
          break;
        }
        case 790: {  // lhbrx
          uint32_t ea = ra_or_0() + gpr[rb];
          uint16_t v = read16(ea);
          gpr[rd] = static_cast<uint32_t>(((v & 0xFFu) << 8) | ((v >> 8) & 0xFFu));
          break;
        }
        case 918: {  // sthbrx
          uint32_t ea = ra_or_0() + gpr[rb];
          uint16_t v = static_cast<uint16_t>(gpr[rs]);
          write16(ea, static_cast<uint16_t>(((v & 0xFFu) << 8) | ((v >> 8) & 0xFFu)));
          break;
        }
        case 20: {  // lwarx
          uint32_t ea = ra_or_0() + gpr[rb];
          reserve_addr_ = ea;
          reserve_valid_ = true;
          gpr[rd] = read32(ea);
          break;
        }
        case 150: {  // stwcx.
          uint32_t ea = ra_or_0() + gpr[rb];
          uint8_t c = (xer & 0x80000000u) ? 0x1u : 0x0u;
          if (reserve_valid_ && reserve_addr_ == ea) {
            write32(ea, gpr[rs]);
            c |= 0x2u;
          }
          reserve_valid_ = false;
          set_cr_field(0, c);
          break;
        }
        case 1014: {  // dcbz (zero 32-byte cache line)
          uint32_t ea = (ra_or_0() + gpr[rb]) & ~31u;
          for (uint32_t i = 0; i < 32u; i += 4u) write32(ea + i, 0);
          break;
        }
        default: {
          // 9-bit arithmetic opcodes inside primary opcode 31
          switch (xo9) {
            case 266:  // add
              gpr[rd] = gpr[ra] + gpr[rb];
              if (rc) update_cr0(static_cast<int32_t>(gpr[rd]));
              break;
            case 10: {  // addc
              uint64_t s = static_cast<uint64_t>(gpr[ra]) + static_cast<uint64_t>(gpr[rb]);
              if (s >> 32) xer |= 0x20000000u; else xer &= ~0x20000000u;
              gpr[rd] = static_cast<uint32_t>(s);
              if (rc) update_cr0(static_cast<int32_t>(gpr[rd]));
              break;
            }
            case 138: {  // adde
              uint64_t ca = (xer & 0x20000000u) ? 1ull : 0ull;
              uint64_t s = static_cast<uint64_t>(gpr[ra]) + static_cast<uint64_t>(gpr[rb]) + ca;
              if (s >> 32) xer |= 0x20000000u; else xer &= ~0x20000000u;
              gpr[rd] = static_cast<uint32_t>(s);
              if (rc) update_cr0(static_cast<int32_t>(gpr[rd]));
              break;
            }
            case 40:  // subf (rd = rb - ra)
              gpr[rd] = gpr[rb] - gpr[ra];
              if (rc) update_cr0(static_cast<int32_t>(gpr[rd]));
              break;
            case 8: {  // subfc
              uint32_t inv_ra = ~gpr[ra];
              uint64_t s = static_cast<uint64_t>(inv_ra) + static_cast<uint64_t>(gpr[rb]) + 1ull;
              if (s >> 32) xer |= 0x20000000u; else xer &= ~0x20000000u;
              gpr[rd] = static_cast<uint32_t>(s);
              if (rc) update_cr0(static_cast<int32_t>(gpr[rd]));
              break;
            }
            case 136: {  // subfe
              uint64_t ca = (xer & 0x20000000u) ? 1ull : 0ull;
              uint32_t inv_ra = ~gpr[ra];
              uint64_t s = static_cast<uint64_t>(inv_ra) + static_cast<uint64_t>(gpr[rb]) + ca;
              if (s >> 32) xer |= 0x20000000u; else xer &= ~0x20000000u;
              gpr[rd] = static_cast<uint32_t>(s);
              if (rc) update_cr0(static_cast<int32_t>(gpr[rd]));
              break;
            }
            case 104:  // neg
              gpr[rd] = static_cast<uint32_t>(-static_cast<int32_t>(gpr[ra]));
              if (rc) update_cr0(static_cast<int32_t>(gpr[rd]));
              break;
            case 235:  // mullw
              gpr[rd] = static_cast<uint32_t>(static_cast<int32_t>(gpr[ra]) * static_cast<int32_t>(gpr[rb]));
              if (rc) update_cr0(static_cast<int32_t>(gpr[rd]));
              break;
            case 75: {  // mulhw
              int64_t p = static_cast<int64_t>(static_cast<int32_t>(gpr[ra])) *
                          static_cast<int64_t>(static_cast<int32_t>(gpr[rb]));
              gpr[rd] = static_cast<uint32_t>(p >> 32);
              if (rc) update_cr0(static_cast<int32_t>(gpr[rd]));
              break;
            }
            case 11: {  // mulhwu
              uint64_t p = static_cast<uint64_t>(gpr[ra]) * static_cast<uint64_t>(gpr[rb]);
              gpr[rd] = static_cast<uint32_t>(p >> 32);
              if (rc) update_cr0(static_cast<int32_t>(gpr[rd]));
              break;
            }
            case 491: {  // divw
              int32_t a = static_cast<int32_t>(gpr[ra]);
              int32_t b = static_cast<int32_t>(gpr[rb]);
              gpr[rd] = (b == 0 || (a == INT32_MIN && b == -1)) ? 0u : static_cast<uint32_t>(a / b);
              if (rc) update_cr0(static_cast<int32_t>(gpr[rd]));
              break;
            }
            case 459: {  // divwu
              uint32_t a = gpr[ra];
              uint32_t b = gpr[rb];
              gpr[rd] = (b == 0) ? 0u : (a / b);
              if (rc) update_cr0(static_cast<int32_t>(gpr[rd]));
              break;
            }
            default: break;
          }
          break;
        }
      }
      break;
    }
    case 32:  // lwz
    case 33: {  // lwzu
      uint32_t ea = ra_or_0() + static_cast<uint32_t>(simm);
      gpr[rd] = read32(ea);
      if (op == 33 && ra != 0 && ra != rd) gpr[ra] = ea;
      break;
    }
    case 34:  // lbz
    case 35: {  // lbzu
      uint32_t ea = ra_or_0() + static_cast<uint32_t>(simm);
      gpr[rd] = read8(ea);
      if (op == 35 && ra != 0 && ra != rd) gpr[ra] = ea;
      break;
    }
    case 36:  // stw
    case 37: {  // stwu
      uint32_t ea = ra_or_0() + static_cast<uint32_t>(simm);
      write32(ea, gpr[rs]);
      if (op == 37 && ra != 0) gpr[ra] = ea;
      break;
    }
    case 38:  // stb
    case 39: {  // stbu
      uint32_t ea = ra_or_0() + static_cast<uint32_t>(simm);
      write8(ea, static_cast<uint8_t>(gpr[rs]));
      if (op == 39 && ra != 0) gpr[ra] = ea;
      break;
    }
    case 40:  // lhz
    case 41: {  // lhzu
      uint32_t ea = ra_or_0() + static_cast<uint32_t>(simm);
      gpr[rd] = read16(ea);
      if (op == 41 && ra != 0 && ra != rd) gpr[ra] = ea;
      break;
    }
    case 42:  // lha
    case 43: {  // lhau
      uint32_t ea = ra_or_0() + static_cast<uint32_t>(simm);
      gpr[rd] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(read16(ea))));
      if (op == 43 && ra != 0 && ra != rd) gpr[ra] = ea;
      break;
    }
    case 44:  // sth
    case 45: {  // sthu
      uint32_t ea = ra_or_0() + static_cast<uint32_t>(simm);
      write16(ea, static_cast<uint16_t>(gpr[rs]));
      if (op == 45 && ra != 0) gpr[ra] = ea;
      break;
    }
    case 46: {  // lmw
      uint32_t ea = ra_or_0() + static_cast<uint32_t>(simm);
      for (uint32_t r = rd; r < 32u; ++r, ea += 4u) gpr[r] = read32(ea);
      break;
    }
    case 47: {  // stmw
      uint32_t ea = ra_or_0() + static_cast<uint32_t>(simm);
      for (uint32_t r = rs; r < 32u; ++r, ea += 4u) write32(ea, gpr[r]);
      break;
    }
    case 48:  // lfs
    case 49: {  // lfsu
      uint32_t ea = ra_or_0() + static_cast<uint32_t>(simm);
      uint32_t bits = read32(ea);
      float f = 0.0f;
      std::memcpy(&f, &bits, sizeof(f));
      fpr[rd] = static_cast<double>(f);
      if (op == 49 && ra != 0) gpr[ra] = ea;
      break;
    }
    case 50:  // lfd
    case 51: {  // lfdu
      uint32_t ea = ra_or_0() + static_cast<uint32_t>(simm);
      uint64_t bits = (static_cast<uint64_t>(read32(ea)) << 32) | read32(ea + 4);
      double d = 0.0;
      std::memcpy(&d, &bits, sizeof(d));
      fpr[rd] = d;
      if (op == 51 && ra != 0) gpr[ra] = ea;
      break;
    }
    case 52:  // stfs
    case 53: {  // stfsu
      uint32_t ea = ra_or_0() + static_cast<uint32_t>(simm);
      float f = static_cast<float>(fpr[rs]);
      uint32_t bits = 0;
      std::memcpy(&bits, &f, sizeof(bits));
      write32(ea, bits);
      if (op == 53 && ra != 0) gpr[ra] = ea;
      break;
    }
    case 54:  // stfd
    case 55: {  // stfdu
      uint32_t ea = ra_or_0() + static_cast<uint32_t>(simm);
      double d = fpr[rs];
      uint64_t bits = 0;
      std::memcpy(&bits, &d, sizeof(bits));
      write32(ea, static_cast<uint32_t>(bits >> 32));
      write32(ea + 4, static_cast<uint32_t>(bits));
      if (op == 55 && ra != 0) gpr[ra] = ea;
      break;
    }
    case 59:  // Single-precision FP (fadds, fsubs, fmuls, fdivs, fmadds, fmsubs)
    case 63: {  // Double-precision FP (fadd, fsub, fmul, fdiv, fmadd, fmsub, fmr, fneg, fabs, fcmpu)
      uint32_t xo5 = (insn >> 1) & 0x1Fu;
      uint32_t xo10 = (insn >> 1) & 0x3FFu;
      uint32_t rc_f = (insn >> 6) & 0x1Fu;
      if (xo5 == 21) fpr[rd] = fpr[ra] + fpr[rb];
      else if (xo5 == 20) fpr[rd] = fpr[ra] - fpr[rb];
      else if (xo5 == 25) fpr[rd] = fpr[ra] * fpr[rc_f];
      else if (xo5 == 18) fpr[rd] = (fpr[rb] != 0.0) ? (fpr[ra] / fpr[rb]) : 0.0;
      else if (xo5 == 29) fpr[rd] = fpr[ra] * fpr[rc_f] + fpr[rb];
      else if (xo5 == 28) fpr[rd] = fpr[ra] * fpr[rc_f] - fpr[rb];
      else if (op == 63) {
        if (xo10 == 72) fpr[rd] = fpr[rb];                 // fmr
        else if (xo10 == 40) fpr[rd] = -fpr[rb];           // fneg
        else if (xo10 == 264) fpr[rd] = std::abs(fpr[rb]); // fabs
        else if (xo10 == 0 || xo10 == 32) {                // fcmpu / fcmpo
          int bf = static_cast<int>((rd >> 2) & 7u);
          double a = fpr[ra], b = fpr[rb];
          uint8_t c = (a < b) ? 0x8u : (a > b ? 0x4u : 0x2u);
          set_cr_field(bf, c);
        }
      }
      break;
    }
    default:
      break;
  }

  pc = next_pc;
}

void Ppc604e::run_instructions(int count) {
  for (int i = 0; i < count && enabled_ && running_ && !halted_; ++i) {
    step();
  }
}

bool Ppc604e::bridge_read8(uint32_t addr, uint8_t& val) const {
  if (!enabled_) return false;
  uint32_t off = addr & 0xFFu;
  auto rd_be32 = [](uint32_t v, uint32_t byte_idx) -> uint8_t {
    return static_cast<uint8_t>((v >> ((3u - (byte_idx & 3u)) * 8u)) & 0xFFu);
  };
  if (off == 0x00u) {
    uint8_t st = ctrl_;
    if (running_ && !halted_) st |= 0x02u;
    if (halted_) st |= 0x04u;
    val = st | 0x80u;  // Bit 7 = PowerPC 604e present
    return true;
  }
  if (off == 0x01u) { val = irq_stat_; return true; }
  if (off == 0x02u) { val = irq_ena_; return true; }
  if (off == 0x03u) { val = static_cast<uint8_t>(clock_mhz_); return true; }
  if (off >= 0x04u && off < 0x08u) { val = rd_be32(pvr, off - 0x04u); return true; }
  if (off >= 0x08u && off < 0x0Cu) { val = rd_be32(pc, off - 0x08u); return true; }
  if (off >= 0x0Cu && off < 0x10u) { val = rd_be32(entry_pc_, off - 0x0Cu); return true; }
  if (off >= 0x10u && off < 0x30u) {
    int idx = static_cast<int>((off - 0x10u) >> 2);
    val = rd_be32(mbox_[idx], off & 3u);
    return true;
  }
  if (off >= 0x40u && off < 0xC0u) {
    int reg = static_cast<int>((off - 0x40u) >> 2);
    val = rd_be32(gpr[reg & 31], off & 3u);
    return true;
  }
  val = 0;
  return true;
}

bool Ppc604e::bridge_write8(uint32_t addr, uint8_t val) {
  if (!enabled_) return false;
  uint32_t off = addr & 0xFFu;
  auto wr_be32 = [](uint32_t& reg, uint32_t byte_idx, uint8_t v) {
    uint32_t sh = (3u - (byte_idx & 3u)) * 8u;
    reg = (reg & ~(0xFFu << sh)) | (static_cast<uint32_t>(v) << sh);
  };
  if (off == 0x00u) {
    ctrl_ = (val & 0x7Fu) | 0x80u;
    if (val & 0x01u) {  // Reset PPC 604e to entry_pc_
      pc = entry_pc_;
      halted_ = false;
      running_ = false;
    }
    if (val & 0x02u) {  // Start / Run PPC 604e
      halted_ = false;
      running_ = true;
    } else {
      running_ = false;
    }
    if (val & 0x08u) {  // Synchronous step / execute until sc or 4096 instructions
      halted_ = false;
      running_ = true;
      run_instructions(4096);
    }
    return true;
  }
  if (off == 0x01u) {
    if (val & 0x01u) irq_stat_ |= 0x01u;   // 68k->PPC doorbell set
    if (val & 0x80u) irq_stat_ &= ~0x02u;  // Acknowledge PPC->68k doorbell
    return true;
  }
  if (off == 0x02u) { irq_ena_ = val; return true; }
  if (off >= 0x08u && off < 0x0Cu) { wr_be32(pc, off - 0x08u, val); return true; }
  if (off >= 0x0Cu && off < 0x10u) {
    wr_be32(entry_pc_, off - 0x0Cu, val);
    if ((off & 3u) == 3u && !running_) pc = entry_pc_;
    return true;
  }
  if (off >= 0x10u && off < 0x30u) {
    int idx = static_cast<int>((off - 0x10u) >> 2);
    wr_be32(mbox_[idx], off & 3u, val);
    return true;
  }
  if (off >= 0x40u && off < 0xC0u) {
    int reg = static_cast<int>((off - 0x40u) >> 2);
    wr_be32(gpr[reg & 31], off & 3u, val);
    return true;
  }
  return true;
}

// ============================================================================
// Phase 5 CyberVision PPC (3Dlabs Permedia 2 + 230 MHz RAMDAC + 8 MB SGRAM)
// ============================================================================

void CyberVisionPpc::reset(bool enabled) {
  enabled_ = enabled;
  rtg_enabled_ = enabled;
  vram_written_ = false;
  width_ = 800;
  height_ = 600;
  bpp_ = 32;
  screen_base_ = 0;
  stride_ = 800 * 4;
  dac_widx_ = 0;
  dac_ridx_ = 0;
  dac_comp_ = 0;
  std::memset(dac_rgb_, 0, sizeof(dac_rgb_));
  pm2_xdom_ = 0;
  pm2_dxdom_ = 0;
  pm2_xsub_ = 0;
  pm2_dxsub_ = 0;
  pm2_y_ = 0;
  pm2_dy_ = 1;
  pm2_count_ = 0;
  pm2_block_color_ = 0;
  pm2_fb_data_ = 0;
  pm2_src_offset_ = 0;
  pm2_video_ctrl_ = 0x00000001u;
  pm2_int_ena_ = 0;
  pm2_int_flags_ = 0;
  std::memset(reg_latch_, 0, sizeof(reg_latch_));
  if (enabled_) {
    vram_.assign(kVramSize, 0);
    for (int i = 0; i < 256; ++i) {
      uint8_t c = static_cast<uint8_t>(i);
      clut_[i] = 0xFF000000u | (static_cast<uint32_t>(c) << 16) | (static_cast<uint32_t>(c) << 8) | c;
    }
  } else {
    vram_.clear();
  }
}

void CyberVisionPpc::set_mode(int width, int height, int bpp, uint32_t base) {
  width_ = std::clamp(width, 320, 1600);
  height_ = std::clamp(height, 200, 1200);
  if (bpp != 8 && bpp != 15 && bpp != 16 && bpp != 24 && bpp != 32) bpp = 32;
  bpp_ = bpp;
  screen_base_ = base & (kVramSize - 1u);
  int bytes_per_px = (bpp == 8) ? 1 : ((bpp == 15 || bpp == 16) ? 2 : (bpp == 24 ? 3 : 4));
  stride_ = static_cast<uint32_t>(width_ * bytes_per_px);
}

void CyberVisionPpc::set_clut(uint8_t idx, uint8_t r, uint8_t g, uint8_t b) {
  clut_[idx] = 0xFF000000u | (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b;
}

void CyberVisionPpc::fill_rect(int x, int y, int w, int h, uint32_t color) {
  if (!enabled_ || vram_.empty() || w <= 0 || h <= 0) return;
  vram_written_ = true;
  int bytes_per_px = (bpp_ == 8) ? 1 : ((bpp_ == 15 || bpp_ == 16) ? 2 : (bpp_ == 24 ? 3 : 4));
  for (int row = 0; row < h; ++row) {
    int py = y + row;
    if (py < 0 || py >= height_) continue;
    uint32_t row_off = screen_base_ + static_cast<uint32_t>(py) * stride_;
    for (int col = 0; col < w; ++col) {
      int px = x + col;
      if (px < 0 || px >= width_) continue;
      uint32_t off = row_off + static_cast<uint32_t>(px * bytes_per_px);
      if (off + bytes_per_px > vram_.size()) continue;
      if (bytes_per_px == 1) {
        vram_[off] = static_cast<uint8_t>(color & 0xFFu);
      } else if (bytes_per_px == 2) {
        vram_[off] = static_cast<uint8_t>((color >> 8) & 0xFFu);
        vram_[off + 1] = static_cast<uint8_t>(color & 0xFFu);
      } else if (bytes_per_px == 3) {
        vram_[off] = static_cast<uint8_t>((color >> 16) & 0xFFu);
        vram_[off + 1] = static_cast<uint8_t>((color >> 8) & 0xFFu);
        vram_[off + 2] = static_cast<uint8_t>(color & 0xFFu);
      } else {
        vram_[off] = static_cast<uint8_t>((color >> 24) & 0xFFu);
        vram_[off + 1] = static_cast<uint8_t>((color >> 16) & 0xFFu);
        vram_[off + 2] = static_cast<uint8_t>((color >> 8) & 0xFFu);
        vram_[off + 3] = static_cast<uint8_t>(color & 0xFFu);
      }
    }
  }
}

void CyberVisionPpc::blit_rect(int src_x, int src_y, int dst_x, int dst_y, int w, int h) {
  if (!enabled_ || vram_.empty() || w <= 0 || h <= 0) return;
  vram_written_ = true;
  int bytes_per_px = (bpp_ == 8) ? 1 : ((bpp_ == 15 || bpp_ == 16) ? 2 : (bpp_ == 24 ? 3 : 4));
  std::vector<uint8_t> tmp(static_cast<size_t>(w) * h * bytes_per_px, 0);
  for (int r = 0; r < h; ++r) {
    int sy = src_y + r;
    if (sy < 0 || sy >= height_) continue;
    for (int c = 0; c < w; ++c) {
      int sx = src_x + c;
      if (sx < 0 || sx >= width_) continue;
      uint32_t soff = screen_base_ + static_cast<uint32_t>(sy) * stride_ + static_cast<uint32_t>(sx * bytes_per_px);
      size_t doff = (static_cast<size_t>(r) * w + c) * bytes_per_px;
      if (soff + bytes_per_px <= vram_.size()) {
        std::memcpy(&tmp[doff], &vram_[soff], bytes_per_px);
      }
    }
  }
  for (int r = 0; r < h; ++r) {
    int dy = dst_y + r;
    if (dy < 0 || dy >= height_) continue;
    for (int c = 0; c < w; ++c) {
      int dx = dst_x + c;
      if (dx < 0 || dx >= width_) continue;
      uint32_t doff = screen_base_ + static_cast<uint32_t>(dy) * stride_ + static_cast<uint32_t>(dx * bytes_per_px);
      size_t soff = (static_cast<size_t>(r) * w + c) * bytes_per_px;
      if (doff + bytes_per_px <= vram_.size()) {
        std::memcpy(&vram_[doff], &tmp[soff], bytes_per_px);
      }
    }
  }
}

void CyberVisionPpc::exec_permedia2_render(uint32_t cmd) {
  int x0 = pm2_xdom_ >> 16;
  int x1 = pm2_xsub_ >> 16;
  if (x1 < x0) std::swap(x0, x1);
  int w = std::max(1, x1 - x0);
  int y0 = pm2_y_ >> 16;
  int h = std::max(1, static_cast<int>(pm2_count_));
  uint32_t col = (cmd & 0x1000u) ? pm2_block_color_ : pm2_fb_data_;
  fill_rect(x0, y0, w, h, col);
}

uint32_t CyberVisionPpc::reg_read32(uint32_t reg_off) const {
  reg_off &= 0x1FFFCu;
  switch (reg_off) {
    case 0x0000: return 0x00000000u;          // PM2_ResetStatus (ready)
    case 0x0008: return pm2_int_ena_;         // PM2_IntEnable
    case 0x0010: return pm2_int_flags_;       // PM2_IntFlags
    case 0x0018: return 0x00000100u;          // PM2_InFIFOSpace (256 free entries)
    case 0x0070: return 0x3D07104Cu;          // Permedia 2 PCI ID (TI/3Dlabs TVP4020 Permedia 2)
    case 0x1000: return kVramSize;            // 8 MB SGRAM size
    case 0x3000: return screen_base_;         // PM2_ScreenBase
    case 0x3008: return stride_;              // PM2_ScreenStride
    case 0x3010: return static_cast<uint32_t>(width_);
    case 0x3028: return static_cast<uint32_t>(height_);
    case 0x3058: return pm2_video_ctrl_;
    case 0x3060: return static_cast<uint32_t>(bpp_);
    default: return 0;
  }
}

void CyberVisionPpc::reg_write32(uint32_t reg_off, uint32_t val) {
  reg_off &= 0x1FFFCu;
  switch (reg_off) {
    case 0x0000:  // PM2_ResetStatus (soft reset)
      pm2_int_flags_ = 0;
      break;
    case 0x0008: pm2_int_ena_ = val; break;
    case 0x0010: pm2_int_flags_ &= ~val; break;
    case 0x3000: screen_base_ = val & (kVramSize - 1u); break;
    case 0x3008: stride_ = val; break;
    case 0x3010: set_mode(static_cast<int>(val), height_, bpp_, screen_base_); break;
    case 0x3028: set_mode(width_, static_cast<int>(val), bpp_, screen_base_); break;
    case 0x3058:
      pm2_video_ctrl_ = val;
      rtg_enabled_ = (val & 1u) != 0;
      break;
    case 0x3060: set_mode(width_, height_, static_cast<int>(val), screen_base_); break;
    case 0x4000:
      dac_widx_ = static_cast<uint8_t>(val & 0xFFu);
      dac_comp_ = 0;
      break;
    case 0x4004:
      dac_rgb_[dac_comp_++] = static_cast<uint8_t>(val & 0xFFu);
      if (dac_comp_ >= 3) {
        set_clut(dac_widx_++, dac_rgb_[0], dac_rgb_[1], dac_rgb_[2]);
        dac_comp_ = 0;
      }
      break;
    case 0x8000: pm2_xdom_ = static_cast<int32_t>(val); break;
    case 0x8008: pm2_dxdom_ = static_cast<int32_t>(val); break;
    case 0x8010: pm2_xsub_ = static_cast<int32_t>(val); break;
    case 0x8018: pm2_dxsub_ = static_cast<int32_t>(val); break;
    case 0x8020: pm2_y_ = static_cast<int32_t>(val); break;
    case 0x8028: pm2_dy_ = static_cast<int32_t>(val); break;
    case 0x8030: pm2_count_ = static_cast<int32_t>(val); break;
    case 0x8038: exec_permedia2_render(val); break;
    case 0x8AA0: pm2_src_offset_ = static_cast<int32_t>(val); break;
    case 0x8AA8: pm2_fb_data_ = val; break;
    case 0x8AC8: pm2_block_color_ = val; break;
    default: break;
  }
}

bool CyberVisionPpc::mem_read8(uint32_t addr, uint8_t& val) {
  if (!enabled_) return false;
  if (addr >= kApertureBe && addr < kApertureBe + kVramSize) {
    val = vram_[addr - kApertureBe];
    return true;
  }
  if (addr >= kApertureLe && addr < kApertureLe + kVramSize) {
    uint32_t off = (addr - kApertureLe) ^ 3u;
    val = vram_[off];
    return true;
  }
  if (addr >= kMmioBase && addr < kMmioBase + 0x20000u) {
    uint32_t w = reg_read32(addr - kMmioBase);
    val = static_cast<uint8_t>((w >> ((3u - (addr & 3u)) * 8u)) & 0xFFu);
    return true;
  }
  return false;
}

bool CyberVisionPpc::mem_write8(uint32_t addr, uint8_t val) {
  if (!enabled_) return false;
  if (addr >= kApertureBe && addr < kApertureBe + kVramSize) {
    vram_[addr - kApertureBe] = val;
    vram_written_ = true;
    return true;
  }
  if (addr >= kApertureLe && addr < kApertureLe + kVramSize) {
    uint32_t off = (addr - kApertureLe) ^ 3u;
    vram_[off] = val;
    vram_written_ = true;
    return true;
  }
  if (addr >= kMmioBase && addr < kMmioBase + 0x20000u) {
    reg_latch_[addr & 3u] = val;
    if ((addr & 3u) == 3u) {
      uint32_t w = (static_cast<uint32_t>(reg_latch_[0]) << 24) |
                   (static_cast<uint32_t>(reg_latch_[1]) << 16) |
                   (static_cast<uint32_t>(reg_latch_[2]) << 8) |
                   static_cast<uint32_t>(reg_latch_[3]);
      reg_write32((addr - kMmioBase) & ~3u, w);
    }
    return true;
  }
  return false;
}

bool CyberVisionPpc::mem_read16(uint32_t addr, uint16_t& val) {
  if (!enabled_) return false;
  uint8_t hi = 0, lo = 0;
  if (!mem_read8(addr, hi)) return false;
  mem_read8(addr + 1, lo);
  val = static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
  return true;
}

bool CyberVisionPpc::mem_write16(uint32_t addr, uint16_t val) {
  if (!enabled_) return false;
  if (!mem_write8(addr, static_cast<uint8_t>(val >> 8))) return false;
  mem_write8(addr + 1, static_cast<uint8_t>(val));
  return true;
}

void CyberVisionPpc::render_argb(std::vector<uint32_t>& out) const {
  out.resize(static_cast<size_t>(width_) * height_);
  if (!enabled_ || vram_.empty()) {
    std::fill(out.begin(), out.end(), 0xFF000000u);
    return;
  }
  for (int y = 0; y < height_; ++y) {
    uint32_t row_off = screen_base_ + static_cast<uint32_t>(y) * stride_;
    uint32_t* dst = out.data() + static_cast<size_t>(y) * width_;
    for (int x = 0; x < width_; ++x) {
      if (bpp_ == 8) {
        uint32_t off = row_off + static_cast<uint32_t>(x);
        dst[x] = (off < vram_.size()) ? clut_[vram_[off]] : 0xFF000000u;
      } else if (bpp_ == 15) {
        uint32_t off = row_off + static_cast<uint32_t>(x * 2);
        uint16_t w = 0;
        if (off + 1 < vram_.size()) {
          w = byte_swap_
                  ? static_cast<uint16_t>((static_cast<uint16_t>(vram_[off + 1]) << 8) | vram_[off])
                  : static_cast<uint16_t>((static_cast<uint16_t>(vram_[off]) << 8) | vram_[off + 1]);
        }
        uint32_t r = ((w >> 10) & 0x1Fu) * 255u / 31u;
        uint32_t g = ((w >> 5) & 0x1Fu) * 255u / 31u;
        uint32_t b = (w & 0x1Fu) * 255u / 31u;
        dst[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
      } else if (bpp_ == 16 && yuv422_) {
        uint32_t pair_off = row_off + static_cast<uint32_t>((x & ~1) * 2);
        if (pair_off + 3 < vram_.size()) {
          int yv = (x & 1) ? static_cast<int>(vram_[pair_off + 2]) : static_cast<int>(vram_[pair_off]);
          int u = static_cast<int>(vram_[pair_off + 1]) - 128;
          int v = static_cast<int>(vram_[pair_off + 3]) - 128;
          int c = yv - 16;
          int r = std::clamp((298 * c + 409 * v + 128) >> 8, 0, 255);
          int g = std::clamp((298 * c - 100 * u - 208 * v + 128) >> 8, 0, 255);
          int b = std::clamp((298 * c + 516 * u + 128) >> 8, 0, 255);
          dst[x] = 0xFF000000u | (static_cast<uint32_t>(r) << 16) |
                   (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
        } else {
          dst[x] = 0xFF000000u;
        }
      } else if (bpp_ == 16) {
        uint32_t off = row_off + static_cast<uint32_t>(x * 2);
        uint16_t w = 0;
        if (off + 1 < vram_.size()) {
          w = byte_swap_
                  ? static_cast<uint16_t>((static_cast<uint16_t>(vram_[off + 1]) << 8) | vram_[off])
                  : static_cast<uint16_t>((static_cast<uint16_t>(vram_[off]) << 8) | vram_[off + 1]);
        }
        uint32_t r = ((w >> 11) & 0x1Fu) * 255u / 31u;
        uint32_t g = ((w >> 5) & 0x3Fu) * 255u / 63u;
        uint32_t b = (w & 0x1Fu) * 255u / 31u;
        dst[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
      } else if (bpp_ == 24) {
        uint32_t off = row_off + static_cast<uint32_t>(x * 3);
        if (off + 2 < vram_.size()) {
          if (byte_swap_) {
            dst[x] = 0xFF000000u | (static_cast<uint32_t>(vram_[off + 2]) << 16) |
                     (static_cast<uint32_t>(vram_[off + 1]) << 8) | vram_[off];
          } else {
            dst[x] = 0xFF000000u | (static_cast<uint32_t>(vram_[off]) << 16) |
                     (static_cast<uint32_t>(vram_[off + 1]) << 8) | vram_[off + 2];
          }
        } else {
          dst[x] = 0xFF000000u;
        }
      } else {
        uint32_t off = row_off + static_cast<uint32_t>(x * 4);
        if (off + 3 < vram_.size()) {
          if (byte_swap_) {
            dst[x] = 0xFF000000u | (static_cast<uint32_t>(vram_[off + 2]) << 16) |
                     (static_cast<uint32_t>(vram_[off + 1]) << 8) | vram_[off];
          } else {
            dst[x] = 0xFF000000u | (static_cast<uint32_t>(vram_[off + 1]) << 16) |
                     (static_cast<uint32_t>(vram_[off + 2]) << 8) | vram_[off + 3];
          }
        } else {
          dst[x] = 0xFF000000u;
        }
      }
    }
  }
}

// ============================================================================
// Unified Retargetable Graphics (RTG) Card Emulation (All 26 Cards from
// https://amiga.resource.cx/dir/rtg)
// ============================================================================

namespace {

static const RtgCardInfo kRtgCardTable[RtgCard::kCardCount] = {
    // 1. Ameristar 1600GX
    {1, "1600gx", "Ameristar 1600GX", "Ameristar Technologies", 1992,
     "Weitek 91460 + 170 MHz Bt459 RAMDAC", "Zorro III", 3,
     1053u, 20u, 20u, 2, 2,
     "drivers/rtg_1600gx_install.adf", "manuals/rtg_1600gx_manual.txt", "", "roms/retina.rom"},
    // 2. ArMax oMniBus
    {2, "omnibus", "ArMax oMniBus", "ArMax", 1993,
     "Tseng Labs ET4000AX SVGA (ISA-Zorro II Bridge)", "Zorro II + ISA", 1,
     2181u, 0u, 0u, 1, 1,
     "drivers/rtg_omnibus_install.adf", "manuals/rtg_omnibus_manual.txt", "", "roms/rtg/picasso_ii.rom"},
    // 3. Atéo Concepts Pixel 64
    {3, "pixel64", "Ateo Concepts Pixel 64", "Ateo Concepts", 1997,
     "Cirrus Logic GD5434 64-bit Blitter (135 MHz)", "A1200 AteoBus", 4,
     2026u, 254u, 254u, 2, 2,
     "drivers/rtg_pixel64_install.adf", "manuals/rtg_pixel64_manual.txt", "", "roms/rtg/picasso_ii.rom"},
    // 4. Commodore A2410
    {4, "a2410", "Commodore A2410", "Commodore", 1991,
     "Texas Instruments TMS34010 @ 50 MHz + Bt458 RAMDAC", "Zorro II", 1,
     1030u, 0u, 0u, 2, 2,
     "drivers/rtg_a2410_install.adf", "manuals/rtg_a2410_manual.txt", "manuals/A2410_HWSW_Overview.pdf", "roms/retina.rom"},
    // 5. DKB Inferno
    {5, "inferno", "DKB Inferno", "DKB", 1997,
     "Cirrus Logic GD5446 64-bit PCI (135 MHz)", "WildFire PCI / Zorro II-III", 2,
     2012u, 19u, 19u, 4, 4,
     "drivers/rtg_inferno_install.adf", "manuals/rtg_inferno_manual.txt", "", "roms/accelerator/DKB_WildFire_v1.1.rom"},
    // 6. DKB The Talon
    {6, "talon", "DKB The Talon", "DKB", 1994,
     "S3 86C911 2D GUI Accelerator", "Zorro II", 1,
     2012u, 18u, 18u, 2, 2,
     "drivers/rtg_talon_install.adf", "manuals/rtg_talon_manual.txt", "", "roms/accelerator/DKB_WildFire_v1.1.rom"},
    // 7. GVP EGS 110/24
    {7, "egs110", "GVP EGS 110/24", "Great Valley Products (GVP)", 1992,
     "INMOS G364 24-bit CLT-RAMDAC (110 MHz)", "GVP Combo / Zorro II-III", 2,
     2017u, 255u, 255u, 4, 8,
     "drivers/rtg_egs110_install.adf", "manuals/rtg_egs110_manual.txt", "", "roms/guru/gururomgvp.bin"},
    // 8. GVP EGS 28/24 Spectrum
    {8, "egs28", "GVP EGS 28/24 Spectrum", "Great Valley Products (GVP)", 1993,
     "Cirrus Logic GD5428 VL-Bus (85 MHz)", "Zorro II / Zorro III Auto-Sensing", 2,
     2193u, 1u, 2u, 2, 2,
     "drivers/rtg_egs28_install.adf", "manuals/rtg_egs28_manual.txt", "", "roms/rtg/picasso_ii.rom"},
    // 9. Ingenieurbüro Helfrich Piccolo
    {9, "piccolo", "Helfrich Piccolo", "Ingenieurbuero Helfrich", 1993,
     "Cirrus Logic GD5426 Blitter (85 MHz)", "Zorro II / Zorro III Auto-Sensing", 2,
     2195u, 5u, 6u, 2, 2,
     "drivers/rtg_piccolo_install.adf", "manuals/rtg_piccolo_manual.txt", "", "roms/rtg/picasso_ii.rom"},
    // 10. Ingenieurbüro Helfrich Piccolo SD64
    {10, "piccolosd64", "Helfrich Piccolo SD64", "Ingenieurbuero Helfrich", 1995,
     "Cirrus Logic GD5434 64-bit Blitter (135 MHz)", "Zorro II / Zorro III Auto-Sensing", 2,
     2195u, 10u, 11u, 4, 4,
     "drivers/rtg_piccolosd64_install.adf", "manuals/rtg_piccolosd64_manual.txt", "", "roms/rtg/picasso_ii.rom"},
    // 11. Ingenieurbüro Helfrich Rainbow III
    {11, "rainbow3", "Helfrich Rainbow III", "Ingenieurbuero Helfrich", 1994,
     "INMOS G365 24-bit CLT-RAMDAC (175 MHz, 128-bit bus)", "Zorro III", 3,
     2145u, 33u, 33u, 4, 4,
     "drivers/rtg_rainbow3_install.adf", "manuals/rtg_rainbow3_manual.txt", "", "roms/retina.rom"},
    // 12. MacroSystem Altais
    {12, "altais", "MacroSystem Altais", "MacroSystem", 1995,
     "Symbios NCR 77C32BLT (110 MHz, 60 MHz bus)", "DraCoBus / Zorro III", 3,
     18260u, 19u, 19u, 4, 4,
     "drivers/rtg_altais_install.adf", "manuals/rtg_altais_manual.txt", "", "roms/retina.rom"},
    // 13. MacroSystem Retina (Z2)
    {13, "retina", "MacroSystem Retina (Z2)", "MacroSystem", 1992,
     "Symbios NCR 77C22E+ (90 MHz)", "Zorro II", 1,
     18260u, 6u, 6u, 4, 4,
     "drivers/rtg_retina_install.adf", "manuals/rtg_retina_manual.txt", "", "roms/retina.rom"},
    // 14. MacroSystem Retina BLT Z3
    {14, "retinaz3", "MacroSystem Retina BLT Z3", "MacroSystem", 1994,
     "Symbios NCR 77C32BLT Hardware Blitter (110 MHz)", "Zorro III", 3,
     18260u, 16u, 16u, 4, 4,
     "drivers/rtg_retinaz3_install.adf", "manuals/rtg_retinaz3_manual.txt", "", "roms/retina.rom"},
    // 15. Alinea / Oliver Achten P-Vision
    {15, "pvision", "Alinea P-Vision (PCMCIA HDMI)", "Oliver Achten / Alinea Computer", 2026,
     "FPGA 64-bit Blitter (300 MP/s) + HDMI Video/Audio", "PCMCIA (A600 / A1200)", 5,
     2588u, 1u, 1u, 4, 8,
     "drivers/rtg_pvision_install.adf", "manuals/rtg_pvision_manual.txt", "", "roms/picasso_iv.rom"},
    // 16. Phase 5 BlizzardVision PPC
    {16, "blizzardvision", "Phase 5 BlizzardVision PPC", "Phase 5 Digital Products", 1998,
     "3Dlabs / TI Permedia 2 (230 MHz RAMDAC, 80M 3D px/s)", "A1200 Blizzard PPC Local PCI", 4,
     8512u, 68u, 68u, 8, 8,
     "drivers/rtg_blizzardvision_install.adf", "manuals/rtg_blizzardvision_manual.txt", "manuals/BVisionPPC.pdf", "roms/blizzard_ppc.rom"},
    // 17. Phase 5 CyberVision 64
    {17, "cybervision64", "Phase 5 CyberVision 64", "Phase 5 Digital Products", 1995,
     "S3 Trio64 86C764 64-bit Blitter + Roxxler C2P", "Zorro III", 3,
     8512u, 34u, 34u, 4, 4,
     "drivers/rtg_cybervision64_install.adf", "manuals/rtg_cybervision64_manual.txt", "", "roms/cyberstorm_ppc.rom"},
    // 18. Phase 5 CyberVision 64/3D
    {18, "cybervision643d", "Phase 5 CyberVision 64/3D", "Phase 5 Digital Products", 1996,
     "S3 ViRGE 86C325 64-bit 2D/3D Accelerator", "Zorro II / Zorro III Auto-Sensing", 2,
     8512u, 67u, 67u, 4, 4,
     "drivers/rtg_cybervision643d_install.adf", "manuals/rtg_cybervision643d_manual.txt", "manuals/CyberVision643D.pdf", "roms/cyberstorm_ppc.rom"},
    // 19. Phase 5 CyberVision 64/3D (Prototype)
    {19, "cybervision643dproto", "Phase 5 CyberVision 64/3D (Prototype)", "Phase 5 Digital Products", 1996,
     "S3 ViRGE 86C325 Local PCI Bridge Prototype", "Zorro II / Zorro III Auto-Sensing", 2,
     8512u, 67u, 67u, 4, 4,
     "drivers/rtg_cybervision643dproto_install.adf", "manuals/rtg_cybervision643dproto_manual.txt", "manuals/CyberVision643D.pdf", "roms/cyberstorm_ppc.rom"},
    // 20. Phase 5 CyberVision PPC
    {20, "cybervisionppc", "Phase 5 CyberVision PPC", "Phase 5 Digital Products", 1998,
     "3Dlabs / TI Permedia 2 (230 MHz RAMDAC, 80M 3D px/s)", "CyberStorm Mk III / PPC Local PCI", 3,
     8512u, 68u, 68u, 8, 8,
     "drivers/rtg_cybervisionppc_install.adf", "manuals/rtg_cybervisionppc_manual.txt", "manuals/CVPPC.pdf", "roms/cyberstorm_ppc.rom"},
    // 21. Village Tronic Picasso II
    {21, "picasso2", "Village Tronic Picasso II", "Village Tronic", 1993,
     "Cirrus Logic GD5426 / GD5428 Blitter (85 MHz)", "Zorro II", 1,
     2167u, 11u, 11u, 2, 2,
     "drivers/rtg_picasso2_install.adf", "manuals/rtg_picasso2_manual.txt", "manuals/PicassoII-en.pdf", "roms/rtg/picasso_ii.rom"},
    // 22. Village Tronic Picasso II+
    {22, "picasso2plus", "Village Tronic Picasso II+", "Village Tronic", 1996,
     "Cirrus Logic GD5428 (30 MB/s Blitter, 45 ns DRAM)", "Zorro II", 1,
     2167u, 11u, 11u, 2, 2,
     "drivers/rtg_picasso2plus_install.adf", "manuals/rtg_picasso2plus_manual.txt", "manuals/PicassoII-en.pdf", "roms/rtg/picasso_ii.rom"},
    // 23. Village Tronic Picasso IV
    {23, "picasso4", "Village Tronic Picasso IV", "Village Tronic", 1996,
     "Cirrus Logic GD5446 64-bit PCI + Flicker Fixer + FlashROM", "Zorro II / Zorro III Auto-Sensing", 2,
     2167u, 21u, 24u, 4, 4,
     "drivers/rtg_picasso4_install.adf", "manuals/rtg_picasso4_manual.txt", "manuals/PicassoIV.pdf", "roms/picasso_iv.rom"},
    // 24. X-Pert / Village Tronic Domino
    {24, "domino", "X-Pert / Village Tronic Domino", "X-Pert / Village Tronic", 1992,
     "Tseng Labs ET4000 SVGA (ISA-Zorro II)", "Zorro II", 1,
     2167u, 1u, 1u, 1, 1,
     "drivers/rtg_domino_install.adf", "manuals/rtg_domino_manual.txt", "", "roms/rtg/picasso_ii.rom"},
    // 25. X-Pert / ProDev Merlin
    {25, "merlin", "X-Pert / ProDev Merlin", "X-Pert / ProDev", 1993,
     "Tseng Labs ET4000/W32 Blitter + Bt482 HW Cursor RAMDAC", "Zorro II / Zorro III Auto-Sensing", 2,
     2117u, 3u, 4u, 4, 4,
     "drivers/rtg_merlin_install.adf", "manuals/rtg_merlin_manual.txt", "manuals/Merlin.pdf", "roms/picasso_iv.rom"},
    // 26. X-Pert / Viona Visiona
    {26, "visiona", "X-Pert / Viona Visiona", "X-Pert / Viona Development", 1990,
     "INMOS IMS G300C Programmable RAMDAC (135 MHz)", "Zorro II", 1,
     2117u, 1u, 1u, 4, 4,
     "drivers/rtg_visiona_install.adf", "manuals/rtg_visiona_manual.txt", "manuals/Visiona.pdf", "roms/retina.rom"},
    // 27. Apollo Team Vampire V4 Super AGA (SAGA)
    {27, "vampire_v4_saga", "Apollo Vampire V4 Super AGA (SAGA)", "Apollo Team", 2020,
     "Super AGA (SAGA) RTG + Maggie 3D + ARNE Audio (Sets 68080 CPU)", "Vampire V4 Core (A500/A600/A1200/A1500/A2000/A3000/A4000)", 6,
     5016u, 1u, 1u, 16, 16,
     "drivers/rtg_vampire_v4_saga_install.adf", "manuals/rtg_vampire_v4_saga_manual.txt", "", "roms/picasso_iv.rom"},
    // 28. Matay Prometheus Zorro III PCI Bridge + 3dfx Voodoo 3 3000 PCI (16 MB SGRAM, Picasso96 + Warp3D/PPC)
    {28, "prometheus_voodoo3", "Matay Prometheus PCI + 3dfx Voodoo 3 (16 MB)", "Matay / 3dfx Interactive", 2001,
     "Matay Prometheus Z3-to-PCI Bridge + 3dfx Voodoo 3 Avenger 2D/3D (Warp3D & PPC)", "Zorro III -> 4x 33 MHz PCI", 3,
     44359u, 1u, 1u, 16, 16,
     "drivers/rtg_prometheus_voodoo3_install.adf", "manuals/rtg_prometheus_voodoo3_manual.txt", "manuals/Prometheus.pdf", "roms/picasso_iv.rom"},
    // 29. MNT ZZ9000 (Zynq-7020 FPGA + Dual ARM Cortex-A9 + RTG + Scandoubler + Ethernet + USB + AutoConfig RAM + ZZ9000AX Audio)
    {29, "zz9000", "MNT ZZ9000 (RTG + Scandoubler + Ethernet + USB + ARM + ZZ9000AX)", "MNT Research / Blitter Studio", 2020,
     "Xilinx Zynq-7020 FPGA + Dual ARM Cortex-A9 666 MHz + 1 GB DDR3 (ZZ9000.card + ZZ9000AX)", "Zorro II / Zorro III Auto-Sensing & A500 (ZZ9500CX)", 7,
     28014u, 3u, 4u, 16, 16,
     "drivers/rtg_mnt_zz9000_install.adf", "manuals/rtg_mnt_zz9000_manual.txt", "manuals/ZZ9000_Manual_R4.pdf", "roms/zz9000_boot.bin"},
    // 30. PiStorm / Emu68 Broadcom VideoCore IV HDMI RTG (Raspberry Pi 3A+ 2GB, VideoCore.card & pigfx020.card)
    {30, "pistorm_videocore", "PiStorm / Emu68 VideoCore IV HDMI RTG (RPi 3A+ 2GB)", "PiStorm / Michal Schulz (Emu68)", 2023,
     "Broadcom VideoCore IV GPU Full HD HDMI RTG + Unicam Scandoubler (VideoCore.card / pigfx020.card)", "PiStorm / Emu68 ARM64 Bus (All Amiga Models)", 8,
     5195u, 1u, 1u, 16, 16,
     "drivers/rtg_pistorm_videocore_install.adf", "manuals/rtg_pistorm_videocore_manual.txt", "manuals/PiStorm_Emu68_RPi3APlus_Manual.pdf", "roms/emu68_vc4.rom"},
    // 31. 3dfx Voodoo Banshee PCI (16 MB SGRAM @ 100 MHz, 128-bit 2D/3D Banshee, PCI 0x121A:0x0003, Voodoo.card + Warp3D)
    {31, "voodoo_banshee_pci", "3dfx Voodoo Banshee PCI (16 MB SGRAM)", "3dfx Interactive", 1998,
     "3dfx Voodoo Banshee 128-bit 2D/3D @ 100 MHz (Voodoo.card + W3D_Avenger.library)", "PCI Busboard (Mediator / Prometheus / G-REX / Z-3i)", 9,
     44359u, 1u, 1u, 16, 16,
     "drivers/rtg_voodoo_banshee_install.adf", "manuals/rtg_voodoo_banshee_manual.txt", "manuals/Prometheus.pdf", "roms/picasso_iv.rom"},
    // 32. 3dfx Voodoo 3 2000 PCI (16 MB SDRAM @ 143 MHz, 300 MHz RAMDAC, PCI 0x121A:0x0005, Subsys 0x0036, Voodoo.card + Warp3D)
    {32, "voodoo3_2000_pci", "3dfx Voodoo 3 2000 PCI (16 MB SDRAM @ 143 MHz)", "3dfx Interactive", 1999,
     "3dfx Voodoo 3 2000 Avenger 2D/3D @ 143 MHz (300 MHz RAMDAC, Voodoo.card + W3D_Avenger.library)", "PCI Busboard (Mediator / Prometheus / G-REX / Z-3i)", 9,
     44359u, 1u, 1u, 16, 16,
     "drivers/rtg_voodoo3_2000_install.adf", "manuals/rtg_voodoo3_2000_manual.txt", "manuals/Prometheus.pdf", "roms/picasso_iv.rom"},
    // 33. 3dfx Voodoo 4 4500 PCI (32 MB SDRAM @ 166 MHz, Single VSA-100 Napalm, 32-bit 3D, 2x FSAA, PCI 0x121A:0x0009, W3D_Napalm)
    {33, "voodoo4_4500_pci", "3dfx Voodoo 4 4500 PCI (32 MB VSA-100 Napalm)", "3dfx Interactive", 2000,
     "3dfx VSA-100 Napalm 2D/3D @ 166 MHz (32-bit 3D, 2x FSAA, FXT1/DXTC, Voodoo.card + W3D_Napalm.library)", "PCI Busboard (Mediator / Prometheus / G-REX / Z-3i)", 9,
     44359u, 1u, 1u, 32, 32,
     "drivers/rtg_voodoo4_4500_install.adf", "manuals/rtg_voodoo4_4500_manual.txt", "manuals/Prometheus.pdf", "roms/picasso_iv.rom"},
    // 34. 3dfx Voodoo 5 5500 PCI (64 MB SDRAM @ 166 MHz, Dual VSA-100 Napalm SLI, 4x RGSSAA, PCI 0x121A:0x0009, W3D_Napalm)
    {34, "voodoo5_5500_pci", "3dfx Voodoo 5 5500 PCI (64 MB Dual VSA-100 SLI)", "3dfx Interactive", 2000,
     "Dual 3dfx VSA-100 Napalm SLI @ 166 MHz (64 MB, 4x RGSSAA, T-Buffer, Voodoo.card + W3D_Napalm.library)", "PCI Busboard (Mediator / Prometheus / G-REX / Z-3i)", 9,
     44359u, 1u, 1u, 64, 64,
     "drivers/rtg_voodoo5_5500_install.adf", "manuals/rtg_voodoo5_5500_manual.txt", "manuals/Prometheus.pdf", "roms/picasso_iv.rom"},
    // 35. WinUAE Built-In RTG (UAEGFX Zorro II / Zorro III Picasso96)
    {35, "winuae_uaegfx", "WinUAE Built-In RTG (UAEGFX)", "WinUAE / Toni Wilen / Brian King", 1998,
     "UAEGFX Linear Framebuffer + 2D Blitter (uaegfx.card / Picasso96)",
     "Zorro II / Zorro III Auto-Sensing (All Amiga Models, $00F0FF60 Trap ROM)", 8,
     2011u, 96u, 96u, 16, 64,
     "drivers/rtg_winuae_uaegfx_install.adf", "manuals/rtg_winuae_uaegfx_manual.txt", "", "roms/picasso_iv.rom"},
};

}  // namespace

const RtgCardInfo* RtgCard::card_info(int card_id) {
  if (card_id < 1 || card_id > kCardCount) return nullptr;
  return &kRtgCardTable[card_id - 1];
}

bool RtgCard::is_compatible(int card_id, bool is_a600, bool is_a1200, bool is_z2_box, bool is_z3_box,
                            bool is_a500_series) {
  if (card_id == 0) return true;
  const RtgCardInfo* inf = card_info(card_id);
  if (!inf) return false;
  switch (inf->bus_class) {
    case 1:  // Zorro II (A1500, A2000, A2500, A3000, A4000)
    case 2:  // Zorro II / Zorro III Auto-Sensing (A1500, A2000, A2500, A3000, A4000)
      return is_z2_box || is_z3_box;
    case 3:  // Zorro III / A3000-A4000 Local (A3000, A4000 only)
      return is_z3_box;
    case 4:  // A1200 Local / AtéoBus / Blizzard PPC (A1200, A1200HD only)
      return is_a1200;
    case 5:  // PCMCIA RTG (A600, A600HD, A1200, A1200HD)
      return is_a600 || is_a1200;
    case 6:  // Apollo Vampire V4 Super AGA (SAGA) (A500, A600, A1200, A1500, A2000, A2500, A3000, A3500, A4000)
      return is_a500_series || is_a600 || is_a1200 || is_z2_box || is_z3_box;
    case 7:  // MNT ZZ9000 (Zorro II, Zorro III, and A500/A500+ via MNT ZZ9500CX adapter)
      return is_a500_series || is_z2_box || is_z3_box;
    case 8:  // PiStorm / Emu68 VideoCore IV HDMI RTG (All Amiga models via PiStorm variants)
      return true;
    case 9:  // 3dfx Voodoo PCI Graphics Cards attached to PCI Busboards (Mediator 1200/3000D/4000D, Prometheus PCI, G-REX 1200/4000D, MicroniK Z-3i)
      return is_a1200 || is_z2_box || is_z3_box;
    default:
      return false;
  }
}

void RtgCard::reset(int card_id, int vram_mb, bool z3_bus_available, std::vector<uint8_t> rom) {
  const RtgCardInfo* inf = card_info(card_id);
  if (!inf) {
    card_id_ = 0;
    z3_mode_ = false;
    configured_ = false;
    rtg_enabled_ = false;
    vram_written_ = false;
    hw_cursor_en_ = false;
    manuf_id_ = 0;
    prod_id_ = 0;
    base_addr_ = 0;
    vram_.clear();
    rom_.clear();
    return;
  }
  card_id_ = card_id;
  z3_mode_ = (z3_bus_available && (inf->bus_class == 2 || inf->bus_class == 3 || inf->bus_class == 7 || inf->bus_class == 9)) ||
             (inf->bus_class == 8 && (card_id != static_cast<int>(RtgCardId::WinUaeGfx) || z3_bus_available));
  configured_ = false;
  rtg_enabled_ = true;
  vram_written_ = false;
  hw_cursor_en_ = false;
  manuf_id_ = inf->manuf_id;
  prod_id_ = z3_mode_ ? inf->prod_id_z3 : inf->prod_id_z2;
  if (manuf_id_ == 0) {
    resolve_card_autoconfig_id(inf->manufacturer, inf->name, 3000 + card_id, manuf_id_, prod_id_);
  }
  cfg_hi_ = 0;
  cfg_lo_ = 0;
  base_addr_ = 0;

  int mb = (vram_mb > 0) ? vram_mb : inf->default_vram_mb;
  if (mb < 1) mb = 1;
  if (mb > inf->max_vram_mb) mb = inf->max_vram_mb;
  if (!z3_mode_ && inf->bus_class == 2 && card_id == 25 && mb > 2) {
    mb = 2;  // Merlin is limited to 2 MB in Zorro II mode, 4 MB in Zorro III mode
  }
  if (mb != 1 && mb != 2 && mb != 4 && mb != 8 && mb != 16 && mb != 32 && mb != 64) mb = inf->default_vram_mb;
  if (card_id == static_cast<int>(RtgCardId::ApolloVampireV4Saga)) {
    z3_mode_ = true;  // SAGA maps linear framebuffer in 32-bit 68080 address space
  }

  if (z3_mode_) {
    // Zorro III AutoConfig I/O board: er_Type = 0x80 (Z3 + 16MB master slot),
    // er_Flags = 0x80 (ERFF_ZORRO_III | ERFF_NOSHUTUP) | subsize (1MB=6, 2MB=7, 4MB=8, 8MB=10, 16MB=0, 32MB=1, 64MB=2)
    uint8_t subsize = (mb == 1) ? 0x06u : (mb == 2 ? 0x07u : (mb == 4 ? 0x08u : (mb == 8 ? 0x0Au : (mb == 32 ? 0x01u : (mb == 64 ? 0x02u : 0x00u)))));
    er_type_ = 0x80u;
    er_flags_ = static_cast<uint8_t>(0x80u | subsize);
    z2_window_size_ = static_cast<uint32_t>(mb) * 1024u * 1024u;
  } else if (card_id == static_cast<int>(RtgCardId::WinUaeGfx)) {
    // WinUAE UAEGFX Zorro II linear VRAM board (2 MB = 0xC6, 4 MB = 0xC7)
    if (mb > 4) mb = 4;
    if (mb < 2) mb = 2;
    er_type_ = (mb == 4) ? 0xC7u : 0xC6u;
    er_flags_ = 0x00u;
    z2_window_size_ = static_cast<uint32_t>(mb) * 1024u * 1024u;
  } else {
    // Zorro II AutoConfig 64 KB register/control I/O window at $E90000+ (0xC1) so it never exhausts
    // the 8 MB Zorro II Fast RAM space when a GVP / A2630 / Zorro II RAM card is installed.
    er_type_ = 0xC1u;
    er_flags_ = 0x00u;
    z2_window_size_ = 0x10000u;
  }

  width_ = 800;
  height_ = 600;
  bpp_ = 32;
  screen_base_ = 0;
  stride_ = 800 * 4;
  clut_idx_ = 0;
  blt_src_x_ = blt_src_y_ = 0;
  blt_dst_x_ = blt_dst_y_ = 0;
  blt_w_ = blt_h_ = 0;
  blt_fg_ = 0xFFFFFFFFu;
  blt_bg_ = 0xFF000000u;
  cur_x_ = cur_y_ = 0;
  cur_fg_ = 0xFFFFFFFFu;
  cur_bg_ = 0xFF000000u;
  cur_pat_addr_ = 0;
  std::memset(w3d_vx_, 0, sizeof(w3d_vx_));
  std::memset(w3d_vy_, 0, sizeof(w3d_vy_));
  w3d_vc_[0] = w3d_vc_[1] = w3d_vc_[2] = 0xFFFFFFFFu;
  w3d_triangles_ = 0;
  voodoo_pci_init0_ = 0x00000000u;
  voodoo_vid_proc_cfg_ = 0x00000181u;
  voodoo_clip0_min_ = 0u;
  voodoo_clip0_max_ = (2048u << 16) | 2048u;
  voodoo_dst_base_ = 0u;
  voodoo_dst_fmt_ = 0x00050000u;
  voodoo_src_base_ = 0u;
  voodoo_cmd_ = 0u;
  voodoo_fbz_mode_ = 0x00000331u;
  voodoo_fbz_color_path_ = 0x08000000u;
  voodoo_alpha_mode_ = 0u;
  voodoo_fog_mode_ = 0u;
  voodoo_sli_cfg_ = (card_id == static_cast<int>(RtgCardId::Voodoo5_5500Pci)) ? 0x00000021u : 0x00000000u;
  voodoo_swap_count_ = 0u;
  std::memset(reg_latch_, 0, sizeof(reg_latch_));
  std::memset(zz_regs_, 0, sizeof(zz_regs_));
  if (card_id == static_cast<int>(RtgCardId::MntZz9000)) {
    zz_regs_[0x00 >> 1] = 0x0001u;  // ZZ_REG_HW_VERSION
    zz_regs_[0x84 >> 1] = 0x6882u;  // ZZ_REG_ETH_MAC_HI  (68:82:F2:00:90:00)
    zz_regs_[0x86 >> 1] = 0xF200u;  // ZZ_REG_ETH_MAC_HI2
    zz_regs_[0x88 >> 1] = 0x9000u;  // ZZ_REG_ETH_MAC_LO
    zz_regs_[0xC0 >> 1] = 0x0209u;  // ZZ_REG_FW_VERSION (v2.9.1)
    zz_regs_[0xC2 >> 1] = 0x0001u;  // ZZ_REG_FW_VERSION_PATCH (.1)
    zz_regs_[0xD8 >> 1] = 0x0001u;  // ZZ_REG_USB_STATUS (ready)
    zz_regs_[0xDC >> 1] = 0x9E00u;  // ZZ_REG_USB_CAPACITY
    zz_regs_[0xE0 >> 1] = 450u;     // ZZ_REG_TEMPERATURE (45.0 C)
    zz_regs_[0xE2 >> 1] = 180u;     // ZZ_REG_VOLTAGE_AUX (1.80 V)
    zz_regs_[0xE4 >> 1] = 100u;     // ZZ_REG_VOLTAGE_INT (1.00 V)
    zz_regs_[0xE6 >> 1] = 0xFFFFu;  // ZZ_REG_FW_CAPABILITIES
    zz_regs_[0xF4 >> 1] = 0x0001u;  // ZZ_REG_AUDIO_CONFIG (ZZ9000AX present)
  }

  vram_.assign(static_cast<size_t>(mb) * 1024u * 1024u, 0);
  rom_ = std::move(rom);
  for (int i = 0; i < 256; ++i) {
    uint8_t c = static_cast<uint8_t>(i);
    clut_[i] = 0xFF000000u | (static_cast<uint32_t>(c) << 16) | (static_cast<uint32_t>(c) << 8) | c;
  }
}

void RtgCard::set_mode(int width, int height, int bpp, uint32_t base) {
  width_ = std::clamp(width, 160, 1920);
  height_ = std::clamp(height, 100, 1280);
  if (bpp != 8 && bpp != 15 && bpp != 16 && bpp != 24 && bpp != 32) bpp = 32;
  bpp_ = bpp;
  byte_swap_ = false;
  yuv422_ = false;
  if (!vram_.empty()) {
    screen_base_ = base % static_cast<uint32_t>(vram_.size());
  } else {
    screen_base_ = 0;
  }
  int bytes_per_px = (bpp_ == 8) ? 1 : ((bpp_ == 15 || bpp_ == 16) ? 2 : (bpp_ == 24 ? 3 : 4));
  stride_ = static_cast<uint32_t>(width_ * bytes_per_px);
}

void RtgCard::set_clut(uint8_t idx, uint8_t r, uint8_t g, uint8_t b) {
  clut_[idx] = 0xFF000000u | (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b;
}

bool RtgCard::autoconfig_read(uint32_t addr, uint8_t& val) const {
  if (!enabled() || configured_) return false;
  return std_autoconfig_read(addr, er_type_, prod_id_, er_flags_, manuf_id_, val);
}

bool RtgCard::autoconfig_write(uint32_t addr, uint8_t val) {
  if (!enabled() || configured_) return false;
  uint32_t off = addr & 0xFFu;
  if (off == 0x44u) {
    cfg_hi_ = val;
    if (z3_mode_) {
      base_addr_ = (static_cast<uint32_t>(cfg_hi_) << 24) | (static_cast<uint32_t>(cfg_lo_) << 16);
      if (base_addr_ >= 0x10000000u) configured_ = true;
    }
    return true;
  }
  if (off == 0x45u || off == 0x46u) {
    cfg_lo_ = (cfg_lo_ & 0x0Fu) | (val & 0xF0u);
    return true;
  }
  if (off == 0x48u) {
    if (z3_mode_) {
      if (val >= 0x10u) {
        base_addr_ = static_cast<uint32_t>(val) << 24;
        configured_ = true;
      } else {
        cfg_lo_ = (cfg_lo_ & 0x0Fu) | (val & 0xF0u);
      }
    } else {
      base_addr_ = static_cast<uint32_t>(val) << 16;
      configured_ = true;
    }
    return true;
  }
  if (off == 0x4Au) {
    cfg_lo_ = (cfg_lo_ & 0xF0u) | ((val >> 4) & 0x0Fu);
    return true;
  }
  if (off == 0x4Cu || off == 0x4Eu) {  // Shut up
    base_addr_ = 0;
    configured_ = true;
    return true;
  }
  return true;
}

void RtgCard::fill_rect(int x, int y, int w, int h, uint32_t color) {
  if (!enabled() || vram_.empty() || w <= 0 || h <= 0) return;
  vram_written_ = true;
  int bytes_per_px = (bpp_ == 8) ? 1 : ((bpp_ == 15 || bpp_ == 16) ? 2 : (bpp_ == 24 ? 3 : 4));
  for (int row = 0; row < h; ++row) {
    int py = y + row;
    if (py < 0 || py >= height_) continue;
    uint32_t row_off = screen_base_ + static_cast<uint32_t>(py) * stride_;
    for (int col = 0; col < w; ++col) {
      int px = x + col;
      if (px < 0 || px >= width_) continue;
      uint32_t off = row_off + static_cast<uint32_t>(px * bytes_per_px);
      if (off + bytes_per_px > vram_.size()) continue;
      if (bytes_per_px == 1) {
        vram_[off] = static_cast<uint8_t>(color & 0xFFu);
      } else if (bytes_per_px == 2) {
        vram_[off] = static_cast<uint8_t>((color >> 8) & 0xFFu);
        vram_[off + 1] = static_cast<uint8_t>(color & 0xFFu);
      } else if (bytes_per_px == 3) {
        vram_[off] = static_cast<uint8_t>((color >> 16) & 0xFFu);
        vram_[off + 1] = static_cast<uint8_t>((color >> 8) & 0xFFu);
        vram_[off + 2] = static_cast<uint8_t>(color & 0xFFu);
      } else {
        vram_[off] = static_cast<uint8_t>((color >> 24) & 0xFFu);
        vram_[off + 1] = static_cast<uint8_t>((color >> 16) & 0xFFu);
        vram_[off + 2] = static_cast<uint8_t>((color >> 8) & 0xFFu);
        vram_[off + 3] = static_cast<uint8_t>(color & 0xFFu);
      }
    }
  }
}

void RtgCard::blit_rect(int src_x, int src_y, int dst_x, int dst_y, int w, int h) {
  if (!enabled() || vram_.empty() || w <= 0 || h <= 0) return;
  vram_written_ = true;
  int bytes_per_px = (bpp_ == 8) ? 1 : ((bpp_ == 15 || bpp_ == 16) ? 2 : (bpp_ == 24 ? 3 : 4));
  std::vector<uint8_t> tmp(static_cast<size_t>(w) * h * bytes_per_px, 0);
  for (int r = 0; r < h; ++r) {
    int sy = src_y + r;
    if (sy < 0 || sy >= height_) continue;
    for (int c = 0; c < w; ++c) {
      int sx = src_x + c;
      if (sx < 0 || sx >= width_) continue;
      uint32_t soff = screen_base_ + static_cast<uint32_t>(sy) * stride_ + static_cast<uint32_t>(sx * bytes_per_px);
      size_t doff = (static_cast<size_t>(r) * w + c) * bytes_per_px;
      if (soff + bytes_per_px <= vram_.size()) {
        std::memcpy(&tmp[doff], &vram_[soff], bytes_per_px);
      }
    }
  }
  for (int r = 0; r < h; ++r) {
    int dy = dst_y + r;
    if (dy < 0 || dy >= height_) continue;
    for (int c = 0; c < w; ++c) {
      int dx = dst_x + c;
      if (dx < 0 || dx >= width_) continue;
      uint32_t doff = screen_base_ + static_cast<uint32_t>(dy) * stride_ + static_cast<uint32_t>(dx * bytes_per_px);
      size_t soff = (static_cast<size_t>(r) * w + c) * bytes_per_px;
      if (doff + bytes_per_px <= vram_.size()) {
        std::memcpy(&vram_[doff], &tmp[soff], bytes_per_px);
      }
    }
  }
}

void RtgCard::invert_rect(int x, int y, int w, int h) {
  if (!enabled() || vram_.empty() || w <= 0 || h <= 0) return;
  vram_written_ = true;
  int bytes_per_px = (bpp_ == 8) ? 1 : ((bpp_ == 15 || bpp_ == 16) ? 2 : (bpp_ == 24 ? 3 : 4));
  for (int row = 0; row < h; ++row) {
    int py = y + row;
    if (py < 0 || py >= height_) continue;
    uint32_t row_off = screen_base_ + static_cast<uint32_t>(py) * stride_;
    for (int col = 0; col < w; ++col) {
      int px = x + col;
      if (px < 0 || px >= width_) continue;
      uint32_t off = row_off + static_cast<uint32_t>(px * bytes_per_px);
      if (off + bytes_per_px > vram_.size()) continue;
      for (int b = 0; b < bytes_per_px; ++b) {
        if (bytes_per_px == 4 && b == 0) continue;  // Keep alpha byte intact
        vram_[off + b] ^= 0xFFu;
      }
    }
  }
}

void RtgCard::draw_line(int x0, int y0, int x1, int y1, uint32_t color) {
  if (!enabled() || vram_.empty()) return;
  int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for (int steps = 0; steps < 4096; ++steps) {
    fill_rect(x0, y0, 1, 1, color);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

void RtgCard::draw_triangle(int x0, int y0, uint32_t c0, int x1, int y1, uint32_t c1,
                            int x2, int y2, uint32_t c2, bool gouraud) {
  if (!enabled() || vram_.empty()) return;
  int min_x = std::max(0, std::min({x0, x1, x2}));
  int max_x = std::min(width_ - 1, std::max({x0, x1, x2}));
  int min_y = std::max(0, std::min({y0, y1, y2}));
  int max_y = std::min(height_ - 1, std::max({y0, y1, y2}));
  if (min_x > max_x || min_y > max_y) return;

  auto edge = [](int ax, int ay, int bx, int by, int px, int py) -> int64_t {
    return static_cast<int64_t>(px - ax) * (by - ay) - static_cast<int64_t>(py - ay) * (bx - ax);
  };
  int64_t area = edge(x0, y0, x1, y1, x2, y2);
  if (area == 0) {
    draw_line(x0, y0, x1, y1, c0);
    draw_line(x1, y1, x2, y2, c1);
    ++w3d_triangles_;
    return;
  }
  const bool ccw = (area > 0);
  if (!ccw) area = -area;

  const uint8_t r0 = static_cast<uint8_t>((c0 >> 16) & 0xFFu);
  const uint8_t g0 = static_cast<uint8_t>((c0 >> 8) & 0xFFu);
  const uint8_t b0 = static_cast<uint8_t>(c0 & 0xFFu);
  const uint8_t r1 = static_cast<uint8_t>((c1 >> 16) & 0xFFu);
  const uint8_t g1 = static_cast<uint8_t>((c1 >> 8) & 0xFFu);
  const uint8_t b1 = static_cast<uint8_t>(c1 & 0xFFu);
  const uint8_t r2 = static_cast<uint8_t>((c2 >> 16) & 0xFFu);
  const uint8_t g2 = static_cast<uint8_t>((c2 >> 8) & 0xFFu);
  const uint8_t b2 = static_cast<uint8_t>(c2 & 0xFFu);

  for (int py = min_y; py <= max_y; ++py) {
    for (int px = min_x; px <= max_x; ++px) {
      int64_t w0 = edge(x1, y1, x2, y2, px, py);
      int64_t w1 = edge(x2, y2, x0, y0, px, py);
      int64_t w2 = edge(x0, y0, x1, y1, px, py);
      if (!ccw) { w0 = -w0; w1 = -w1; w2 = -w2; }
      if (w0 >= 0 && w1 >= 0 && w2 >= 0) {
        uint32_t col = c0;
        if (gouraud) {
          uint32_t r = static_cast<uint32_t>((w0 * r0 + w1 * r1 + w2 * r2) / area) & 0xFFu;
          uint32_t g = static_cast<uint32_t>((w0 * g0 + w1 * g1 + w2 * g2) / area) & 0xFFu;
          uint32_t b = static_cast<uint32_t>((w0 * b0 + w1 * b1 + w2 * b2) / area) & 0xFFu;
          col = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
        fill_rect(px, py, 1, 1, col);
      }
    }
  }
  ++w3d_triangles_;
}

void RtgCard::exec_warp3d_cmd(uint32_t cmd) {
  switch (cmd & 0xFFu) {
    case 1:  // Flat-shaded 3D Triangle (W3D_DrawTriangle flat)
      draw_triangle(w3d_vx_[0], w3d_vy_[0], w3d_vc_[0],
                    w3d_vx_[1], w3d_vy_[1], w3d_vc_[0],
                    w3d_vx_[2], w3d_vy_[2], w3d_vc_[0], false);
      break;
    case 2:  // Gouraud-shaded 3D Triangle (W3D_DrawTriangle Gouraud)
      draw_triangle(w3d_vx_[0], w3d_vy_[0], w3d_vc_[0],
                    w3d_vx_[1], w3d_vy_[1], w3d_vc_[1],
                    w3d_vx_[2], w3d_vy_[2], w3d_vc_[2], true);
      break;
    default:
      break;
  }
}

void RtgCard::exec_blitter_cmd(uint32_t cmd) {
  switch (cmd & 0xFFu) {
    case 1:  // FillRect
      fill_rect(blt_dst_x_, blt_dst_y_, blt_w_, blt_h_, blt_fg_);
      break;
    case 2:  // BlitCopy
      blit_rect(blt_src_x_, blt_src_y_, blt_dst_x_, blt_dst_y_, blt_w_, blt_h_);
      break;
    case 3:  // InvertRect
      invert_rect(blt_dst_x_, blt_dst_y_, blt_w_, blt_h_);
      break;
    case 4:  // DrawLine
      draw_line(blt_src_x_, blt_src_y_, blt_dst_x_, blt_dst_y_, blt_fg_);
      break;
    default:
      break;
  }
}

uint16_t RtgCard::pci_vendor_id() const {
  if (is_voodoo_pci()) return 0x121Au;  // 3dfx Interactive, Inc.
  if (card_id_ == static_cast<int>(RtgCardId::Phase5CyberVision64_3d) ||
      card_id_ == static_cast<int>(RtgCardId::Phase5CyberVision64_3dProto)) return 0x5333u;  // S3
  if (card_id_ == static_cast<int>(RtgCardId::Phase5CyberVisionPpc) ||
      card_id_ == static_cast<int>(RtgCardId::Phase5BlizzardVisionPpc)) return 0x3D3Du;     // 3Dlabs
  return manuf_id_;
}

uint16_t RtgCard::pci_device_id() const {
  switch (card_id_) {
    case static_cast<int>(RtgCardId::VoodooBansheePci):
      return 0x0003u;  // 3dfx Voodoo Banshee
    case static_cast<int>(RtgCardId::Voodoo3_2000Pci):
    case static_cast<int>(RtgCardId::MatayPrometheusVoodoo3):
      return 0x0005u;  // 3dfx Voodoo 3 Avenger
    case static_cast<int>(RtgCardId::Voodoo4_4500Pci):
    case static_cast<int>(RtgCardId::Voodoo5_5500Pci):
      return 0x0009u;  // 3dfx VSA-100 Napalm
    case static_cast<int>(RtgCardId::Phase5CyberVision64_3d):
    case static_cast<int>(RtgCardId::Phase5CyberVision64_3dProto):
      return 0x8A01u;  // S3 ViRGE
    case static_cast<int>(RtgCardId::Phase5CyberVisionPpc):
    case static_cast<int>(RtgCardId::Phase5BlizzardVisionPpc):
      return 0x0009u;  // 3Dlabs Permedia 2
    default:
      return prod_id_;
  }
}

uint16_t RtgCard::pci_subsys_id() const {
  switch (card_id_) {
    case static_cast<int>(RtgCardId::VoodooBansheePci):
      return 0x0003u;  // Voodoo Banshee PCI
    case static_cast<int>(RtgCardId::Voodoo3_2000Pci):
      return 0x0036u;  // Voodoo 3 2000 PCI
    case static_cast<int>(RtgCardId::MatayPrometheusVoodoo3):
      return 0x0004u;  // Voodoo 3 3000 PCI
    case static_cast<int>(RtgCardId::Voodoo4_4500Pci):
      return 0x0007u;  // Voodoo 4 4500 PCI (Single VSA-100)
    case static_cast<int>(RtgCardId::Voodoo5_5500Pci):
      return 0x0009u;  // Voodoo 5 5500 PCI (Dual VSA-100 SLI)
    default:
      return pci_device_id();
  }
}

uint32_t RtgCard::reg_read32(uint32_t reg_off) const {
  reg_off &= 0xFFFCu;
  switch (reg_off) {
    case 0x0000: return (static_cast<uint32_t>(manuf_id_) << 16) | prod_id_;
    case 0x0004: return static_cast<uint32_t>(vram_.size());
    case 0x0008: return (rtg_enabled_ ? 1u : 0u) | (hw_cursor_en_ ? 2u : 0u);
    case 0x000C: return static_cast<uint32_t>(width_);
    case 0x0010: return static_cast<uint32_t>(height_);
    case 0x0014: return static_cast<uint32_t>(bpp_);
    case 0x0018: return stride_;
    case 0x001C: return screen_base_;
    case 0x0020: return clut_idx_;
    case 0x0024: return clut_[clut_idx_] & 0x00FFFFFFu;
    case 0x0028: return (static_cast<uint32_t>(blt_src_x_ & 0xFFFF) << 16) | (blt_src_y_ & 0xFFFF);
    case 0x002C: return (static_cast<uint32_t>(blt_dst_x_ & 0xFFFF) << 16) | (blt_dst_y_ & 0xFFFF);
    case 0x0030: return (static_cast<uint32_t>(blt_w_ & 0xFFFF) << 16) | (blt_h_ & 0xFFFF);
    case 0x0034: return blt_fg_;
    case 0x0038: return 0u;  // Blitter idle/ready
    case 0x003C: return (static_cast<uint32_t>(cur_x_ & 0xFFFF) << 16) | (cur_y_ & 0xFFFF);
    case 0x0040: return cur_fg_ & 0x00FFFFFFu;
    case 0x0044: return static_cast<uint32_t>(card_id_);
    // 3dfx Voodoo Banshee / Voodoo3 Avenger / VSA-100 Napalm I/O & Video Processor Registers
    case 0x0048: return 0x0000003Fu;  // status: PCI FIFO free (0x3F), FBI/TMU idle (bit 7/8/9 = 0), VRetrace (bit 6 = 1)
    case 0x004C: return voodoo_pci_init0_;
    case 0x005C: return voodoo_vid_proc_cfg_;
    case 0x0060: return cur_pat_addr_;
    case 0x0064: return (static_cast<uint32_t>(cur_y_ & 0xFFFF) << 16) | (cur_x_ & 0xFFFF);
    case 0x0068: return cur_bg_ & 0x00FFFFFFu;
    case 0x006C: return cur_fg_ & 0x00FFFFFFu;
    case 0x007C: return clut_idx_;
    // Warp3D / 3dfx Voodoo Banshee / Avenger / VSA-100 Napalm 3D registers
    case 0x0080: return (static_cast<uint32_t>(w3d_vx_[0] & 0xFFFF) << 16) | (w3d_vy_[0] & 0xFFFF);
    case 0x0084: return (static_cast<uint32_t>(w3d_vx_[1] & 0xFFFF) << 16) | (w3d_vy_[1] & 0xFFFF);
    case 0x0088: return (static_cast<uint32_t>(w3d_vx_[2] & 0xFFFF) << 16) | (w3d_vy_[2] & 0xFFFF);
    case 0x008C: return w3d_vc_[0];
    case 0x0090: return w3d_vc_[1];
    case 0x0094: return w3d_vc_[2];
    case 0x0098: return 0u;  // 3dfx Avenger / VSA-100 3D FIFO idle
    case 0x009C: return w3d_triangles_;
    case 0x00A0: return (static_cast<uint32_t>(height_ & 0xFFFu) << 12) | static_cast<uint32_t>(width_ & 0xFFFu);
    case 0x00E4: return screen_base_;
    case 0x00E8: return stride_;
    // PCI Configuration Space (Slot 0: 3dfx Voodoo Banshee / Voodoo3 2000/3000 / Voodoo4 4500 / Voodoo5 5500 PCI)
    case 0x0100: return (static_cast<uint32_t>(pci_device_id()) << 16) | pci_vendor_id();
    case 0x0104: return 0x02900007u;  // PCI Status & Command (I/O + Mem + BusMaster)
    case 0x0108: return 0x03000001u;  // Class 0x030000 (VGA/3D Display Controller), Rev 0x01
    case 0x0110: return kDefaultMmioBase;                 // BAR0: 2D/3D Banshee/Avenger/Napalm MMIO ($40800000)
    case 0x0114: return kDefaultLinearBase | 0x00000008u; // BAR1: 16/32/64 MB Prefetchable Linear Framebuffer ($40000000)
    case 0x0118: return 0x40C00001u;                      // BAR2: 3dfx I/O space
    case 0x012C: return (static_cast<uint32_t>(pci_subsys_id()) << 16) | pci_vendor_id();
    // 3dfx Voodoo Banshee / Voodoo3 Avenger / VSA-100 Napalm 2D Blitter Register Bank ($0200..$0280)
    case 0x0200: return 0x0000003Fu;  // 2D Blitter status: idle
    case 0x0208: return voodoo_clip0_min_;
    case 0x020C: return voodoo_clip0_max_;
    case 0x0210: return voodoo_dst_base_;
    case 0x0214: return voodoo_dst_fmt_;
    case 0x0234: return voodoo_src_base_;
    case 0x0258: return (static_cast<uint32_t>(blt_src_y_ & 0xFFFF) << 16) | (blt_src_x_ & 0xFFFF);
    case 0x0260: return blt_bg_;
    case 0x0264: return blt_fg_;
    case 0x0268: return (static_cast<uint32_t>(blt_h_ & 0xFFFF) << 16) | (blt_w_ & 0xFFFF);
    case 0x026C: return (static_cast<uint32_t>(blt_dst_y_ & 0xFFFF) << 16) | (blt_dst_x_ & 0xFFFF);
    case 0x0270: return voodoo_cmd_;
    // 3dfx Voodoo Banshee / Voodoo3 Avenger / VSA-100 Napalm 3D FBI/TMU Register Bank ($0300..$0354)
    case 0x0300: return 0x0000003Fu;  // 3D FBI/TMU status: FIFO free, FBI/TMU idle
    case 0x0310: return voodoo_fbz_color_path_;
    case 0x0314: return voodoo_fog_mode_;
    case 0x0318: return voodoo_alpha_mode_;
    case 0x031C: return voodoo_fbz_mode_;
    case 0x0334: return voodoo_swap_count_;
    case 0x0350: return voodoo_sli_cfg_;
    case 0x0354: return (card_id_ == static_cast<int>(RtgCardId::Voodoo5_5500Pci)) ? 2u : 1u;  // VSA-100 chip count (2 for Voodoo5 5500 SLI)
    default:
      if (!rom_.empty() && reg_off >= 0x8000u && (reg_off - 0x8000u) + 3 < rom_.size()) {
        size_t o = reg_off - 0x8000u;
        return (static_cast<uint32_t>(rom_[o]) << 24) | (static_cast<uint32_t>(rom_[o + 1]) << 16) |
               (static_cast<uint32_t>(rom_[o + 2]) << 8) | rom_[o + 3];
      }
      return 0;
  }
}

void RtgCard::reg_write32(uint32_t reg_off, uint32_t val) {
  reg_off &= 0xFFFCu;
  switch (reg_off) {
    case 0x0008:
      rtg_enabled_ = (val & 1u) != 0;
      hw_cursor_en_ = (val & 2u) != 0;
      break;
    case 0x000C:
      set_mode(static_cast<int>(val), height_, bpp_, screen_base_);
      break;
    case 0x0010:
      set_mode(width_, static_cast<int>(val), bpp_, screen_base_);
      break;
    case 0x0014:
      set_mode(width_, height_, static_cast<int>(val), screen_base_);
      break;
    case 0x0018:
      stride_ = val;
      break;
    case 0x001C:
      if (!vram_.empty()) screen_base_ = val % static_cast<uint32_t>(vram_.size());
      break;
    case 0x0020:
    case 0x007C:
      clut_idx_ = static_cast<uint8_t>(val & 0xFFu);
      break;
    case 0x0024:
      set_clut(clut_idx_++, static_cast<uint8_t>((val >> 16) & 0xFFu),
               static_cast<uint8_t>((val >> 8) & 0xFFu), static_cast<uint8_t>(val & 0xFFu));
      break;
    case 0x0028:
      blt_src_x_ = static_cast<int16_t>(val >> 16);
      blt_src_y_ = static_cast<int16_t>(val & 0xFFFFu);
      break;
    case 0x002C:
      blt_dst_x_ = static_cast<int16_t>(val >> 16);
      blt_dst_y_ = static_cast<int16_t>(val & 0xFFFFu);
      break;
    case 0x0030:
      blt_w_ = static_cast<int16_t>(val >> 16);
      blt_h_ = static_cast<int16_t>(val & 0xFFFFu);
      break;
    case 0x0034:
      blt_fg_ = val;
      break;
    case 0x0038:
      exec_blitter_cmd(val);
      break;
    case 0x003C:
      cur_x_ = static_cast<int16_t>(val >> 16);
      cur_y_ = static_cast<int16_t>(val & 0xFFFFu);
      break;
    case 0x0040:
      cur_fg_ = 0xFF000000u | (val & 0x00FFFFFFu);
      break;
    // 3dfx Voodoo Banshee / Voodoo3 Avenger / VSA-100 Napalm I/O & Video Processor Registers
    case 0x004C:
      voodoo_pci_init0_ = val;
      break;
    case 0x005C: {
      voodoo_vid_proc_cfg_ = val;
      rtg_enabled_ = (val & 0x81u) != 0;
      hw_cursor_en_ = (val & (1u << 26)) != 0;
      uint32_t pix_fmt = (val >> 18) & 0x7u;
      int new_bpp = (pix_fmt == 0) ? 8 : (pix_fmt == 1 ? 16 : (pix_fmt == 2 ? 24 : 32));
      set_mode(width_, height_, new_bpp, screen_base_);
      break;
    }
    case 0x0060:
      cur_pat_addr_ = val;
      break;
    case 0x0064:
      cur_x_ = static_cast<int16_t>(val & 0xFFFFu);
      cur_y_ = static_cast<int16_t>(val >> 16);
      break;
    case 0x0068:
      cur_bg_ = 0xFF000000u | (val & 0x00FFFFFFu);
      break;
    case 0x006C:
      cur_fg_ = 0xFF000000u | (val & 0x00FFFFFFu);
      break;
    case 0x0080:
      w3d_vx_[0] = static_cast<int16_t>(val >> 16);
      w3d_vy_[0] = static_cast<int16_t>(val & 0xFFFFu);
      break;
    case 0x0084:
      w3d_vx_[1] = static_cast<int16_t>(val >> 16);
      w3d_vy_[1] = static_cast<int16_t>(val & 0xFFFFu);
      break;
    case 0x0088:
      w3d_vx_[2] = static_cast<int16_t>(val >> 16);
      w3d_vy_[2] = static_cast<int16_t>(val & 0xFFFFu);
      break;
    case 0x008C:
      w3d_vc_[0] = val;
      break;
    case 0x0090:
      w3d_vc_[1] = val;
      break;
    case 0x0094:
      w3d_vc_[2] = val;
      break;
    case 0x0098:
      exec_warp3d_cmd(val);
      break;
    case 0x00A0: {
      int w = static_cast<int>(val & 0xFFFu);
      int h = static_cast<int>((val >> 12) & 0xFFFu);
      if (w >= 304 && h >= 200) set_mode(w, h, bpp_, screen_base_);
      break;
    }
    case 0x00E4:
      if (!vram_.empty()) screen_base_ = val % static_cast<uint32_t>(vram_.size());
      break;
    case 0x00E8:
      if ((val & 0xFFFFu) != 0) stride_ = val & 0xFFFFu;
      break;
    // 3dfx Voodoo Banshee / Voodoo3 Avenger / VSA-100 Napalm 2D Blitter Registers ($0208..$0280)
    case 0x0208:
      voodoo_clip0_min_ = val;
      break;
    case 0x020C:
      voodoo_clip0_max_ = val;
      break;
    case 0x0210:
      voodoo_dst_base_ = val;
      break;
    case 0x0214:
      voodoo_dst_fmt_ = val;
      break;
    case 0x0234:
      voodoo_src_base_ = val;
      break;
    case 0x0258:
      blt_src_x_ = static_cast<int16_t>(val & 0xFFFFu);
      blt_src_y_ = static_cast<int16_t>(val >> 16);
      break;
    case 0x0260:
      blt_bg_ = val;
      break;
    case 0x0264:
      blt_fg_ = val;
      break;
    case 0x0268:
      blt_w_ = static_cast<int16_t>(val & 0xFFFFu);
      blt_h_ = static_cast<int16_t>(val >> 16);
      break;
    case 0x026C:
      blt_dst_x_ = static_cast<int16_t>(val & 0xFFFFu);
      blt_dst_y_ = static_cast<int16_t>(val >> 16);
      break;
    case 0x0270: {
      voodoo_cmd_ = val;
      if ((val & 0x100u) != 0) {  // Bit 8 = Immediate 2D command launch
        uint32_t op = val & 0x0Fu;
        if (op == 1 || op == 2) blit_rect(blt_src_x_, blt_src_y_, blt_dst_x_, blt_dst_y_, blt_w_, blt_h_);
        else if (op == 3) draw_line(blt_src_x_, blt_src_y_, blt_dst_x_, blt_dst_y_, blt_fg_);
        else if (op == 5) fill_rect(blt_dst_x_, blt_dst_y_, blt_w_, blt_h_, blt_fg_);
        else if (op == 6) invert_rect(blt_dst_x_, blt_dst_y_, blt_w_, blt_h_);
      }
      break;
    }
    case 0x0280: {  // launchArea
      uint32_t op = voodoo_cmd_ & 0x0Fu;
      if (op == 1 || op == 2) blit_rect(blt_src_x_, blt_src_y_, blt_dst_x_, blt_dst_y_, blt_w_, blt_h_);
      else if (op == 3) draw_line(blt_src_x_, blt_src_y_, blt_dst_x_, blt_dst_y_, blt_fg_);
      else if (op == 5) fill_rect(blt_dst_x_, blt_dst_y_, blt_w_, blt_h_, blt_fg_);
      else if (op == 6) invert_rect(blt_dst_x_, blt_dst_y_, blt_w_, blt_h_);
      break;
    }
    // 3dfx Voodoo Banshee / Voodoo3 Avenger / VSA-100 Napalm 3D FBI/TMU Registers ($0310..$0350)
    case 0x0310:
      voodoo_fbz_color_path_ = val;
      break;
    case 0x0314:
      voodoo_fog_mode_ = val;
      break;
    case 0x0318:
      voodoo_alpha_mode_ = val;
      break;
    case 0x031C:
      voodoo_fbz_mode_ = val;
      break;
    case 0x032C:  // nopCMD
      break;
    case 0x0330:  // fastfillCMD
      fill_rect(0, 0, width_, height_, blt_fg_);
      break;
    case 0x0334:  // swapbufferCMD
      ++voodoo_swap_count_;
      break;
    case 0x0340:  // triangleCMD / ftriangleCMD
      exec_warp3d_cmd((val & 2u) ? 2u : 1u);
      break;
    case 0x0350:  // vsa100SliCfg (Dual VSA-100 SLI & 2x/4x RGSSAA)
      voodoo_sli_cfg_ = val;
      break;
    default:
      break;
  }
}

bool RtgCard::mem_read8(uint32_t addr, uint8_t& val) {
  if (!enabled() || vram_.empty()) return false;
  // MNT ZZ9000 16-bit MNTZZ9KRegs aperture at $0000..$00FF of linear/AutoConfig base
  if (card_id_ == static_cast<int>(RtgCardId::MntZz9000)) {
    if (addr >= kDefaultLinearBase && addr < kDefaultLinearBase + 0x0100u) {
      uint32_t off = addr - kDefaultLinearBase;
      uint16_t w = zz_reg_read16(off & ~1u);
      val = (off & 1u) ? static_cast<uint8_t>(w & 0xFFu) : static_cast<uint8_t>((w >> 8) & 0xFFu);
      return true;
    }
    if (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x0100u) {
      uint32_t off = addr - base_addr_;
      uint16_t w = zz_reg_read16(off & ~1u);
      val = (off & 1u) ? static_cast<uint8_t>(w & 0xFFu) : static_cast<uint8_t>((w >> 8) & 0xFFu);
      return true;
    }
  }
  // 1. Default MMIO register aperture at $40800000..$4080FFFF (checked before linear VRAM for 16 MB cards)
  if (addr >= kDefaultMmioBase && addr < kDefaultMmioBase + 0x10000u) {
    uint32_t w = reg_read32(addr - kDefaultMmioBase);
    val = static_cast<uint8_t>((w >> ((3u - (addr & 3u)) * 8u)) & 0xFFu);
    return true;
  }
  // 2. Default linear framebuffer aperture at $40000000..$40000000+VRAM
  if (addr >= kDefaultLinearBase && addr - kDefaultLinearBase < vram_.size()) {
    val = vram_[addr - kDefaultLinearBase];
    return true;
  }
  // 3. AutoConfig-assigned base address window (Zorro III linear or Zorro II 64 KB register/VRAM window)
  if (configured_ && base_addr_ != 0) {
    if (z3_mode_ && addr >= base_addr_ && addr - base_addr_ < vram_.size()) {
      val = vram_[addr - base_addr_];
      return true;
    }
    if (!z3_mode_ && addr >= base_addr_ && addr < base_addr_ + z2_window_size_) {
      uint32_t off = addr - base_addr_;
      if (card_id_ == static_cast<int>(RtgCardId::WinUaeGfx)) {
        val = (off < vram_.size()) ? vram_[off] : 0u;
        return true;
      }
      if (off < 0x1000u) {
        uint32_t w = reg_read32(off);
        val = static_cast<uint8_t>((w >> ((3u - (addr & 3u)) * 8u)) & 0xFFu);
        return true;
      }
      if (!rom_.empty() && off >= 0x1000u && off < 0x1000u + std::min<size_t>(rom_.size(), 0x7000u)) {
        val = rom_[off - 0x1000u];
        return true;
      }
      val = vram_[(off - 0x8000u) % vram_.size()];
      return true;
    }
  }
  return false;
}

bool RtgCard::mem_write8(uint32_t addr, uint8_t val) {
  if (!enabled() || vram_.empty()) return false;
  // MNT ZZ9000 16-bit MNTZZ9KRegs aperture at $0000..$00FF of linear/AutoConfig base
  if (card_id_ == static_cast<int>(RtgCardId::MntZz9000)) {
    if (addr >= kDefaultLinearBase && addr < kDefaultLinearBase + 0x0100u) {
      uint32_t off = addr - kDefaultLinearBase;
      if ((off & 1u) == 0u) {
        reg_latch_[0] = val;
      } else {
        uint16_t w = static_cast<uint16_t>((static_cast<uint16_t>(reg_latch_[0]) << 8) | val);
        zz_reg_write16(off & ~1u, w);
      }
      return true;
    }
    if (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x0100u) {
      uint32_t off = addr - base_addr_;
      if ((off & 1u) == 0u) {
        reg_latch_[0] = val;
      } else {
        uint16_t w = static_cast<uint16_t>((static_cast<uint16_t>(reg_latch_[0]) << 8) | val);
        zz_reg_write16(off & ~1u, w);
      }
      return true;
    }
  }
  if (addr >= kDefaultMmioBase && addr < kDefaultMmioBase + 0x10000u) {
    reg_latch_[addr & 3u] = val;
    if ((addr & 3u) == 3u) {
      uint32_t w = (static_cast<uint32_t>(reg_latch_[0]) << 24) |
                   (static_cast<uint32_t>(reg_latch_[1]) << 16) |
                   (static_cast<uint32_t>(reg_latch_[2]) << 8) |
                   static_cast<uint32_t>(reg_latch_[3]);
      reg_write32((addr - kDefaultMmioBase) & ~3u, w);
    }
    return true;
  }
  if (addr >= kDefaultLinearBase && addr - kDefaultLinearBase < vram_.size()) {
    vram_[addr - kDefaultLinearBase] = val;
    vram_written_ = true;
    return true;
  }
  if (configured_ && base_addr_ != 0) {
    if (z3_mode_ && addr >= base_addr_ && addr - base_addr_ < vram_.size()) {
      vram_[addr - base_addr_] = val;
      vram_written_ = true;
      return true;
    }
    if (!z3_mode_ && addr >= base_addr_ && addr < base_addr_ + z2_window_size_) {
      uint32_t off = addr - base_addr_;
      if (card_id_ == static_cast<int>(RtgCardId::WinUaeGfx)) {
        if (off < vram_.size()) {
          vram_[off] = val;
          vram_written_ = true;
        }
        return true;
      }
      if (off < 0x1000u) {
        reg_latch_[addr & 3u] = val;
        if ((addr & 3u) == 3u) {
          uint32_t w = (static_cast<uint32_t>(reg_latch_[0]) << 24) |
                       (static_cast<uint32_t>(reg_latch_[1]) << 16) |
                       (static_cast<uint32_t>(reg_latch_[2]) << 8) |
                       static_cast<uint32_t>(reg_latch_[3]);
          reg_write32(off & ~3u, w);
        }
        return true;
      }
      if (off >= 0x8000u) {
        vram_[(off - 0x8000u) % vram_.size()] = val;
        vram_written_ = true;
      }
      return true;
    }
  }
  return false;
}

uint16_t RtgCard::zz_reg_read16(uint32_t off) const {
  uint32_t idx = (off >> 1) & 0x7Fu;
  switch (off & 0xFEu) {
    case 0x00: return 0x0001u;  // ZZ_REG_HW_VERSION
    case 0x04: return static_cast<uint16_t>((rtg_enabled_ ? 1u : 0u) | (zz_regs_[idx] & 0xFFFEu));
    case 0x06: return static_cast<uint16_t>(cur_x_ & 0xFFFF);
    case 0x08: return static_cast<uint16_t>(cur_y_ & 0xFFFF);
    case 0x0A: return static_cast<uint16_t>((screen_base_ >> 16) & 0xFFFFu);
    case 0x0C: return static_cast<uint16_t>(screen_base_ & 0xFFFFu);
    case 0x4C: return 0x0001u;  // REG_ZZ_VBLANK_STATUS
    case 0x84: return 0x6882u;  // ZZ_REG_ETH_MAC_HI  (68:82:F2:00:90:00)
    case 0x86: return 0xF200u;  // ZZ_REG_ETH_MAC_HI2
    case 0x88: return 0x9000u;  // ZZ_REG_ETH_MAC_LO
    case 0xC0: return 0x0209u;  // ZZ_REG_FW_VERSION (v2.9)
    case 0xC2: return 0x0001u;  // ZZ_REG_FW_VERSION_PATCH (.1 -> v2.9.1)
    case 0xD8: return 0x0001u;  // ZZ_REG_USB_STATUS
    case 0xDC: return 0x9E00u;  // ZZ_REG_USB_CAPACITY
    case 0xE0: return 450u;     // ZZ_REG_TEMPERATURE (45.0 C)
    case 0xE2: return 180u;     // ZZ_REG_VOLTAGE_AUX (1.80 V)
    case 0xE4: return 100u;     // ZZ_REG_VOLTAGE_INT (1.00 V)
    case 0xE6: return 0xFFFFu;  // ZZ_REG_FW_CAPABILITIES
    case 0xF4: return 0x0001u;  // ZZ_REG_AUDIO_CONFIG (ZZ9000AX present)
    case 0xF6: return 0x0001u;  // ZZ_REG_AUDIO_RX_STATUS
    case 0xF8: return 0x0001u;  // ZZ_REG_AUDIO_TX_STATUS
    default:   return zz_regs_[idx];
  }
}

void RtgCard::zz_reg_write16(uint32_t off, uint16_t val) {
  uint32_t idx = (off >> 1) & 0x7Fu;
  zz_regs_[idx] = val;
  switch (off & 0xFEu) {
    case 0x02: {  // REG_ZZ_MODE (low byte = mode Preset, bits 8..11 = MNTVA_COLOR_*)
      uint8_t cm = static_cast<uint8_t>((val >> 8) & 0x0Fu);
      int nbpp = (cm == 0) ? 8 : (cm == 1 ? 16 : (cm == 3 ? 15 : 32));
      int nw = width_, nh = height_;
      switch (val & 0xFFu) {
        case 0: nw = 1280; nh = 720; break;
        case 1: nw = 800;  nh = 600; break;
        case 2: nw = 640;  nh = 480; break;
        case 3: nw = 1024; nh = 768; break;
        case 4: nw = 1280; nh = 1024; break;
        case 5: nw = 1920; nh = 1080; break;
        case 6: nw = 720;  nh = 576; break;
        default: break;
      }
      set_mode(nw, nh, nbpp, screen_base_);
      break;
    }
    case 0x04:  // REG_ZZ_CONFIG
      rtg_enabled_ = (val & 1u) != 0;
      break;
    case 0x06:  // REG_ZZ_SPRITE_X
      cur_x_ = static_cast<int16_t>(val);
      break;
    case 0x08:  // REG_ZZ_SPRITE_Y
      cur_y_ = static_cast<int16_t>(val);
      break;
    case 0x0A:  // REG_ZZ_PAN_HI
      screen_base_ = (screen_base_ & 0x0000FFFFu) | (static_cast<uint32_t>(val) << 16);
      if (!vram_.empty()) screen_base_ %= static_cast<uint32_t>(vram_.size());
      break;
    case 0x0C:  // REG_ZZ_PAN_LO
      screen_base_ = (screen_base_ & 0xFFFF0000u) | val;
      if (!vram_.empty()) screen_base_ %= static_cast<uint32_t>(vram_.size());
      break;
    case 0x10:  // REG_ZZ_X1
      blt_dst_x_ = static_cast<int16_t>(val);
      break;
    case 0x12:  // REG_ZZ_Y1
      blt_dst_y_ = static_cast<int16_t>(val);
      break;
    case 0x14:  // REG_ZZ_X2
      blt_w_ = static_cast<int16_t>(val);
      break;
    case 0x16:  // REG_ZZ_Y2
      blt_h_ = static_cast<int16_t>(val);
      break;
    case 0x18:  // REG_ZZ_ROW_PITCH
      if (val > 0) stride_ = static_cast<uint32_t>(val) * static_cast<uint32_t>((bpp_ == 8) ? 1 : (bpp_ <= 16 ? 2 : 4));
      break;
    case 0x1A:  // REG_ZZ_X3 (source X for copyrect)
      blt_src_x_ = static_cast<int16_t>(val);
      break;
    case 0x1C:  // REG_ZZ_Y3 (source Y for copyrect)
      blt_src_y_ = static_cast<int16_t>(val);
      break;
    case 0x1E:  // REG_ZZ_RGB_HI
      blt_fg_ = (blt_fg_ & 0x0000FFFFu) | (static_cast<uint32_t>(val) << 16);
      break;
    case 0x20:  // REG_ZZ_RGB_LO
      blt_fg_ = (blt_fg_ & 0xFFFF0000u) | val;
      break;
    case 0x22:  // REG_ZZ_FILLRECT
      fill_rect(blt_dst_x_, blt_dst_y_, blt_w_, blt_h_, blt_fg_);
      break;
    case 0x24:  // REG_ZZ_COPYRECT
      blit_rect(blt_src_x_, blt_src_y_, blt_dst_x_, blt_dst_y_, blt_w_, blt_h_);
      break;
    case 0x30: {  // REG_ZZ_COLORMODE
      int nbpp = (val == 0) ? 8 : (val == 1 ? 16 : (val == 3 ? 15 : 32));
      set_mode(width_, height_, nbpp, screen_base_);
      break;
    }
    case 0x3A:  // REG_ZZ_DRAWLINE
      draw_line(blt_dst_x_, blt_dst_y_, blt_dst_x_ + blt_w_, blt_dst_y_ + blt_h_, blt_fg_);
      break;
    case 0x3E:  // REG_ZZ_INVERTRECT
      invert_rect(blt_dst_x_, blt_dst_y_, blt_w_, blt_h_);
      break;
    case 0x48:  // REG_ZZ_SPRITE_BITMAP
      hw_cursor_en_ = (val != 0);
      break;
    default:
      break;
  }
}

bool RtgCard::mem_read16(uint32_t addr, uint16_t& val) {
  if (!enabled()) return false;
  if (card_id_ == static_cast<int>(RtgCardId::MntZz9000) && configured_ && base_addr_ != 0 &&
      addr >= base_addr_ && addr < base_addr_ + 0x0100u) {
    val = zz_reg_read16(addr - base_addr_);
    return true;
  }
  uint8_t hi = 0, lo = 0;
  if (!mem_read8(addr, hi)) return false;
  mem_read8(addr + 1, lo);
  val = static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
  return true;
}

bool RtgCard::mem_write16(uint32_t addr, uint16_t val) {
  if (!enabled()) return false;
  if (card_id_ == static_cast<int>(RtgCardId::MntZz9000) && configured_ && base_addr_ != 0 &&
      addr >= base_addr_ && addr < base_addr_ + 0x0100u) {
    zz_reg_write16(addr - base_addr_, val);
    return true;
  }
  if (!mem_write8(addr, static_cast<uint8_t>(val >> 8))) return false;
  mem_write8(addr + 1, static_cast<uint8_t>(val));
  return true;
}

void RtgCard::render_argb(std::vector<uint32_t>& out) const {
  out.resize(static_cast<size_t>(width_) * height_);
  if (!enabled() || vram_.empty()) {
    std::fill(out.begin(), out.end(), 0xFF000000u);
    return;
  }
  for (int y = 0; y < height_; ++y) {
    uint32_t row_off = screen_base_ + static_cast<uint32_t>(y) * stride_;
    uint32_t* dst = out.data() + static_cast<size_t>(y) * width_;
    for (int x = 0; x < width_; ++x) {
      if (bpp_ == 8) {
        uint32_t off = row_off + static_cast<uint32_t>(x);
        dst[x] = (off < vram_.size()) ? clut_[vram_[off]] : 0xFF000000u;
      } else if (bpp_ == 15) {
        uint32_t off = row_off + static_cast<uint32_t>(x * 2);
        uint16_t w = 0;
        if (off + 1 < vram_.size()) {
          w = byte_swap_
                  ? static_cast<uint16_t>((static_cast<uint16_t>(vram_[off + 1]) << 8) | vram_[off])
                  : static_cast<uint16_t>((static_cast<uint16_t>(vram_[off]) << 8) | vram_[off + 1]);
        }
        uint32_t r = ((w >> 10) & 0x1Fu) * 255u / 31u;
        uint32_t g = ((w >> 5) & 0x1Fu) * 255u / 31u;
        uint32_t b = (w & 0x1Fu) * 255u / 31u;
        dst[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
      } else if (bpp_ == 16 && yuv422_) {
        uint32_t pair_off = row_off + static_cast<uint32_t>((x & ~1) * 2);
        if (pair_off + 3 < vram_.size()) {
          int yv = (x & 1) ? static_cast<int>(vram_[pair_off + 2]) : static_cast<int>(vram_[pair_off]);
          int u = static_cast<int>(vram_[pair_off + 1]) - 128;
          int v = static_cast<int>(vram_[pair_off + 3]) - 128;
          int c = yv - 16;
          int r = std::clamp((298 * c + 409 * v + 128) >> 8, 0, 255);
          int g = std::clamp((298 * c - 100 * u - 208 * v + 128) >> 8, 0, 255);
          int b = std::clamp((298 * c + 516 * u + 128) >> 8, 0, 255);
          dst[x] = 0xFF000000u | (static_cast<uint32_t>(r) << 16) |
                   (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
        } else {
          dst[x] = 0xFF000000u;
        }
      } else if (bpp_ == 16) {
        uint32_t off = row_off + static_cast<uint32_t>(x * 2);
        uint16_t w = 0;
        if (off + 1 < vram_.size()) {
          w = byte_swap_
                  ? static_cast<uint16_t>((static_cast<uint16_t>(vram_[off + 1]) << 8) | vram_[off])
                  : static_cast<uint16_t>((static_cast<uint16_t>(vram_[off]) << 8) | vram_[off + 1]);
        }
        uint32_t r = ((w >> 11) & 0x1Fu) * 255u / 31u;
        uint32_t g = ((w >> 5) & 0x3Fu) * 255u / 63u;
        uint32_t b = (w & 0x1Fu) * 255u / 31u;
        dst[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
      } else if (bpp_ == 24) {
        uint32_t off = row_off + static_cast<uint32_t>(x * 3);
        if (off + 2 < vram_.size()) {
          if (byte_swap_) {
            dst[x] = 0xFF000000u | (static_cast<uint32_t>(vram_[off + 2]) << 16) |
                     (static_cast<uint32_t>(vram_[off + 1]) << 8) | vram_[off];
          } else {
            dst[x] = 0xFF000000u | (static_cast<uint32_t>(vram_[off]) << 16) |
                     (static_cast<uint32_t>(vram_[off + 1]) << 8) | vram_[off + 2];
          }
        } else {
          dst[x] = 0xFF000000u;
        }
      } else {
        uint32_t off = row_off + static_cast<uint32_t>(x * 4);
        if (off + 3 < vram_.size()) {
          if (byte_swap_) {
            dst[x] = 0xFF000000u | (static_cast<uint32_t>(vram_[off + 2]) << 16) |
                     (static_cast<uint32_t>(vram_[off + 1]) << 8) | vram_[off];
          } else {
            dst[x] = 0xFF000000u | (static_cast<uint32_t>(vram_[off + 1]) << 16) |
                     (static_cast<uint32_t>(vram_[off + 2]) << 8) | vram_[off + 3];
          }
        } else {
          dst[x] = 0xFF000000u;
        }
      }
    }
  }
  // Hardware cursor overlay (16x16 crosshair/arrow sprite) when enabled
  if (hw_cursor_en_) {
    for (int dy = 0; dy < 12; ++dy) {
      int py = cur_y_ + dy;
      if (py < 0 || py >= height_) continue;
      for (int dx = 0; dx <= dy && dx < 8; ++dx) {
        int px = cur_x_ + dx;
        if (px < 0 || px >= width_) continue;
        out[static_cast<size_t>(py) * width_ + px] = (dx == 0 || dx == dy || dy == 11) ? 0xFF000000u : cur_fg_;
      }
    }
  }
}

// ============================================================================
// Unified Amiga Network Card Emulation (All 29 Cards from
// https://amiga.resource.cx/dir/net)
// ============================================================================

namespace {

static const NetworkCardInfo kNetworkCardTable[NetworkCard::kCardCount] = {
    // 1. Commodore A2060
    {1, "a2060", "Commodore A2060", "Commodore", 1990,
     "SMC COM9026 ARCNET (2.5 Mbit/s, HCY 9058/9068)", "Zorro II", 1,
     514u, 9u, 2, 2500, "a2060.device",
     "drivers/net_a2060_install.adf", "manuals/net_a2060_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 2. Commodore A2065
    {2, "a2065", "Commodore A2065", "Commodore", 1990,
     "AMD Am7990 LANCE Ethernet (10 Mbit/s, 10Base2/AUI)", "Zorro II", 1,
     514u, 112u, 32, 10000, "a2065.device",
     "drivers/net_a2065_install.adf", "manuals/net_a2065_manual.txt", "manuals/A2065.pdf", "roms/amigalink_superlink.rom"},
    // 3. Ameristar / CEI A4066
    {3, "a4066", "Ameristar / CEI A4066", "Ameristar / Creative Equipment Intl.", 1993,
     "SMSC 91C90 Ethernet (10 Mbit/s, 10BaseT/10Base2/AUI)", "Zorro II", 1,
     1053u, 10u, 64, 10000, "a4066.device",
     "drivers/net_a4066_install.adf", "manuals/net_a4066_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 4. Commodore A560
    {4, "a560", "Commodore A560", "Commodore", 1989,
     "SMC COM9026 ARCNET (2.5 Mbit/s + Optional 0.5/1 MB RAM)", "A500 Side Expansion Port", 3,
     514u, 32u, 2, 2500, "a560.device",
     "drivers/net_a560_install.adf", "manuals/net_a560_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 5. Ameristar Arcnet Controller (AA2000)
    {5, "aa2000", "Ameristar Arcnet Controller (AA2000)", "Ameristar Technologies", 1988,
     "SMC COM9026 ARCNET (2.5 Mbit/s, HCY 9058/9068)", "Zorro II", 1,
     1053u, 9u, 2, 2500, "a2060.device",
     "drivers/net_aa2000_install.adf", "manuals/net_aa2000_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 6. Ameristar Ethernet Controller (AE2000)
    {6, "ae2000", "Ameristar Ethernet Controller (AE2000)", "Ameristar Technologies", 1988,
     "AMD Am7990 LANCE Ethernet (10 Mbit/s, 10Base2/AUI)", "Zorro II", 1,
     1053u, 1u, 32, 10000, "a2065.device",
     "drivers/net_ae2000_install.adf", "manuals/net_ae2000_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 7. Hydra Systems AmigaNet PCMCIA
    {7, "amiganet1200", "Hydra AmigaNet PCMCIA", "Hydra Systems", 1992,
     "National DP8390 / NE2000 PCMCIA Ethernet (10 Mbit/s, 10Base2)", "PCMCIA (A600 / A1200)", 5,
     2121u, 12u, 16, 10000, "hydrapcm.device",
     "drivers/net_amiganet1200_install.adf", "manuals/net_amiganet1200_manual.txt", "manuals/AmigaNet.pdf", "roms/amigalink_superlink.rom"},
    // 8. Hydra Systems AmigaNet (Zorro II)
    {8, "amiganet2000", "Hydra AmigaNet (Zorro II)", "Hydra Systems", 1990,
     "National Semiconductor DP8390 Ethernet (10 Mbit/s, 10Base2/10BaseT/AUI)", "Zorro II", 1,
     2121u, 1u, 16, 10000, "hydra.device",
     "drivers/net_amiganet2000_install.adf", "manuals/net_amiganet2000_manual.txt", "manuals/AmigaNet.pdf", "roms/amigalink_superlink.rom"},
    // 9. Hydra Systems AmigaNet 500
    {9, "amiganet500", "Hydra AmigaNet 500", "Hydra Systems", 1990,
     "National Semiconductor DP8390 Ethernet (10 Mbit/s, 10Base2/AUI)", "A500 Side Expansion Port", 3,
     2121u, 1u, 16, 10000, "hydra.device",
     "drivers/net_amiganet500_install.adf", "manuals/net_amiganet500_manual.txt", "manuals/AmigaNet.pdf", "roms/amigalink_superlink.rom"},
    // 10. GVP ANet
    {10, "anet", "GVP ANet", "Great Valley Products (GVP)", 1990,
     "National Semiconductor DP8390 Ethernet (10 Mbit/s, 10Base2/AUI)", "A500 Side / Zorro II", 4,
     2121u, 1u, 16, 10000, "hydra.device",
     "drivers/net_anet_install.adf", "manuals/net_anet_manual.txt", "manuals/AmigaNet.pdf", "roms/guru/gururomgvp.bin"},
    // 11. National Amiga APNet
    {11, "apnet", "National Amiga APNet", "National Amiga", 1999,
     "NE2000 PCMCIA Ethernet (10 Mbit/s, 10BaseT/10Base2)", "PCMCIA (A600 / A1200)", 5,
     2121u, 11u, 16, 10000, "cnet.device",
     "drivers/net_apnet_install.adf", "manuals/net_apnet_manual.txt", "manuals/NIMIQ.pdf", "roms/amigalink_superlink.rom"},
    // 12. Village Tronic Ariadne
    {12, "ariadne", "Village Tronic Ariadne", "Village Tronic", 1994,
     "AMD Am7990 LANCE Ethernet (10 Mbit/s, 10BaseT/10Base2 + 2x Parallel)", "Zorro II", 1,
     2167u, 201u, 32, 10000, "ariadne.device",
     "drivers/net_ariadne_install.adf", "manuals/net_ariadne_manual.txt", "manuals/Ariadne.pdf", "roms/amigalink_superlink.rom"},
    // 13. Village Tronic Ariadne II
    {13, "ariadne2", "Village Tronic Ariadne II", "Village Tronic", 1998,
     "Realtek RTL8019AS Full-Duplex Ethernet (10 Mbit/s, 10BaseT/10Base2)", "Zorro II", 1,
     2167u, 202u, 32, 10000, "ariadne_ii.device",
     "drivers/net_ariadne2_install.adf", "manuals/net_ariadne2_manual.txt", "manuals/Ariadne.pdf", "roms/amigalink_superlink.rom"},
    // 14. Nine Tiles CAL 032 AmigaLink
    {14, "cal032", "Nine Tiles CAL 032 AmigaLink", "Nine Tiles Computer Systems", 1988,
     "Z80 CPU + Superlink Ring LAN Transceiver (1.5 Mbit/s, 32+8 KB ROM)", "Zorro II", 1,
     2088u, 32u, 8, 1500, "amigalink.device",
     "drivers/net_cal032_install.adf", "manuals/net_cal032_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 15. Nine Tiles CAL 042 AmigaLink (A500)
    {15, "cal042", "Nine Tiles CAL 042 AmigaLink (A500)", "Nine Tiles Computer Systems", 1988,
     "Z80 CPU + Superlink Ring LAN Transceiver (1.5 Mbit/s, 32+8 KB ROM)", "A500 Side Expansion Port", 3,
     2088u, 42u, 8, 1500, "amigalink.device",
     "drivers/net_cal042_install.adf", "manuals/net_cal042_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 16. Zeus ConneXion
    {16, "connexion", "Zeus ConneXion", "Zeus Electronic Development", 1994,
     "AMD Am7990 LANCE Ethernet (10 Mbit/s + A2065 Emulation Jumper)", "Zorro II", 1,
     2189u, 1u, 32, 10000, "connexion.device",
     "drivers/net_connexion_install.adf", "manuals/net_connexion_manual.txt", "manuals/ConneXion.pdf", "roms/amigalink_superlink.rom"},
    // 17. PP&S DoubleTalk (Zorro II)
    {17, "doubletalk2000", "PP&S DoubleTalk (Zorro II)", "Progressive Peripherals & Software", 1991,
     "MC68000 + Zilog Z8530 SCC AppleTalk / LocalTalk (230.4 / 460.8 kbit/s)", "Zorro II", 1,
     756u, 2u, 32, 460, "doubletalk.device",
     "drivers/net_doubletalk2000_install.adf", "manuals/net_doubletalk2000_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 18. PP&S DoubleTalk (A500)
    {18, "doubletalk500", "PP&S DoubleTalk (A500)", "Progressive Peripherals & Software", 1991,
     "MC68000 + Zilog Z8530 SCC AppleTalk / LocalTalk (230.4 / 460.8 kbit/s)", "A500 Side Expansion Port", 3,
     756u, 2u, 32, 460, "doubletalk.device",
     "drivers/net_doubletalk500_install.adf", "manuals/net_doubletalk500_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 19. ASDG EB920 / LAN Rover
    {19, "eb920", "ASDG EB920 / LAN Rover", "ASDG", 1990,
     "National Semiconductor DP8390 DMA Ethernet (10 Mbit/s, 10Base2/AUI)", "Zorro II", 1,
     1023u, 254u, 32, 10000, "eb920.device",
     "drivers/net_eb920_install.adf", "manuals/net_eb920_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 20. DigiFeX Interact
    {20, "interact", "DigiFeX Interact", "DigiFeX", 1990,
     "Zilog Z8530 SCC AppleTalk / LocalTalk Network Interface (230.4 kbit/s)", "A500 Side / Zorro II", 4,
     1048u, 1u, 16, 230, "interact.device",
     "drivers/net_interact_install.adf", "manuals/net_interact_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 21. National Amiga Nimiq
    {21, "nimiq", "National Amiga Nimiq", "National Amiga", 1998,
     "NE2000 PCMCIA Auto-Sense Ethernet (10 Mbit/s, 10BaseT/10Base2)", "PCMCIA (A600 / A1200)", 5,
     2121u, 21u, 16, 10000, "cnet.device",
     "drivers/net_nimiq_install.adf", "manuals/net_nimiq_manual.txt", "manuals/NIMIQ.pdf", "roms/amigalink_superlink.rom"},
    // 22. E3B Norway
    {22, "norway", "E3B Norway", "E3B", 2002,
     "Realtek RTL8019AS NE2000 Ethernet Module (10 Mbit/s, 10BaseT)", "Zorro II / Highway", 1,
     3643u, 20u, 16, 10000, "norway.device",
     "drivers/net_norway_install.adf", "manuals/net_norway_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 23. RMF QuickNet 500 & 2000
    {23, "quicknet", "RMF QuickNet 500 & 2000", "Resource Management Force (RMF)", 1994,
     "Fujitsu MB86950 Ethernet (10 Mbit/s, 10BaseT/10Base2/AUI + Boot EPROM)", "A500 Side / Zorro II", 4,
     2011u, 2u, 64, 10000, "quicknet.device",
     "drivers/net_quicknet_install.adf", "manuals/net_quicknet_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 24. RMF QuickNet 1200
    {24, "quicknet1200", "RMF QuickNet 1200", "Resource Management Force (RMF)", 1996,
     "Fujitsu MB86950 32-bit DMA Ethernet + 0..8 MB SIMM RAM + 68882 FPU", "A1200 Trapdoor Slot", 6,
     2011u, 12u, 128, 10000, "quicknet.device",
     "drivers/net_quicknet1200_install.adf", "manuals/net_quicknet1200_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 25. Kato Unity (Unity-Net 10 / 100)
    {25, "unity", "Kato Unity (Unity-Net 10 / 100)", "Kato Development", 1999,
     "10/100Base-TX Ethernet + PCMCIA + 2x Clockport + High-Speed Serial", "Zorro II", 1,
     2145u, 128u, 16, 100000, "unitynet.device",
     "drivers/net_unity_install.adf", "manuals/net_unity_manual.txt", "", "roms/amigalink_superlink.rom"},
    // 26. Individual Computers X-Surf
    {26, "xsurf", "Individual Computers X-Surf", "Individual Computers", 2000,
     "Realtek RTL8019AS Full-Duplex Ethernet (10/20 Mbit/s) + 2x Clockports + 2x IDE", "Zorro II", 1,
     4626u, 23u, 16, 20000, "x-surf.device",
     "drivers/net_xsurf_install.adf", "manuals/net_xsurf_manual.txt", "manuals/XSurf.pdf", "roms/harddrive/Buddha v103.17.rom"},
    // 27. Individual Computers X-Surf 100
    {27, "xsurf100", "Individual Computers X-Surf 100", "Individual Computers", 2013,
     "ASIX AX88796BLF Fast Ethernet (100 Mbit/s) + RapidRoad USB Port", "Zorro II / Zorro III Auto-Sensing", 2,
     4626u, 100u, 16, 100000, "x-surf-100.device",
     "drivers/net_xsurf100_install.adf", "manuals/net_xsurf100_manual.txt", "manuals/XSurf.pdf", "roms/harddrive/Buddha v103.17.rom"},
    // 28. Individual Computers X-Surf 2
    {28, "xsurf2", "Individual Computers X-Surf 2", "Individual Computers", 2002,
     "Realtek RTL8019AS Full-Duplex Ethernet (10/20 Mbit/s, Auto-Neg) + 2x IDE", "Zorro II", 1,
     4626u, 23u, 16, 20000, "x-surf.device",
     "drivers/net_xsurf2_install.adf", "manuals/net_xsurf2_manual.txt", "manuals/XSurf.pdf", "roms/harddrive/Buddha v103.17.rom"},
    // 29. Individual Computers X-Surf 3
    {29, "xsurf3", "Individual Computers X-Surf 3", "Individual Computers", 2007,
     "Realtek RTL8019AS Full-Duplex Ethernet (10/20 Mbit/s, 10Base2/T) + IDE", "Zorro II", 1,
     4626u, 23u, 16, 20000, "x-surf.device",
     "drivers/net_xsurf3_install.adf", "manuals/net_xsurf3_manual.txt", "manuals/XSurf.pdf", "roms/harddrive/Buddha v103.17.rom"},
    // 30. MNT ZZ9000 100BASE-TX Ethernet (ZZ9000Net.device)
    {30, "zz9000net", "MNT ZZ9000 100BASE-TX Ethernet", "MNT Research / Blitter Studio", 2020,
     "Zynq-7020 100BASE-TX Ethernet MAC + AmiSSL Crypto (ZZ9000Net.device)", "A500 (ZZ9500CX) / Zorro II / Zorro III", 4,
     28014u, 4u, 64, 100000, "ZZ9000Net.device",
     "drivers/net_mnt_zz9000_install.adf", "manuals/net_mnt_zz9000_manual.txt", "manuals/ZZ9000_Manual_R4.pdf", "roms/zz9000_boot.bin"},
    // 31. PiStorm Raspberry Pi 3A+ BCM43455 Dual-Band 802.11ac WiFi (wifipi.device & pi-net.device)
    {31, "pistorm_wifi", "PiStorm RPi 3A+ BCM43455 802.11ac WiFi", "PiStorm / Michal Schulz (Emu68)", 2023,
     "Cypress BCM43455 Dual-Band 802.11b/g/n/ac WiFi + BT 4.2 (wifipi.device & pi-net.device)", "PiStorm RPi 3A+ SDIO WiFi (All Amigas)", 7,
     5195u, 3u, 64, 150000, "wifipi.device",
     "drivers/net_pistorm_wifi_install.adf", "manuals/net_pistorm_wifi_manual.txt", "manuals/PiStorm_Emu68_RPi3APlus_Manual.pdf", "roms/piscsi.rom"},
};

}  // namespace

const NetworkCardInfo* NetworkCard::card_info(int card_id) {
  if (card_id < 1 || card_id > kCardCount) return nullptr;
  return &kNetworkCardTable[card_id - 1];
}

bool NetworkCard::is_compatible(int card_id, bool is_a500, bool is_a600, bool is_a1200,
                                bool is_z2_box, bool is_z3_box) {
  if (card_id == 0) return true;
  const NetworkCardInfo* inf = card_info(card_id);
  if (!inf) return false;
  switch (inf->bus_class) {
    case 1:  // Zorro II (A1500, A2000, A2500, A3000, A4000)
    case 2:  // Zorro II / Zorro III Auto-Sensing (X-Surf 100)
      return is_z2_box || is_z3_box;
    case 3:  // A500 / A500+ Side Expansion Port Only
      return is_a500;
    case 4:  // A500 / A500+ Side Expansion Port OR Zorro II
      return is_a500 || is_z2_box || is_z3_box;
    case 5:  // A600 / A1200 PCMCIA Slot
      return is_a600 || is_a1200;
    case 6:  // A1200 Trapdoor Slot Only (QuickNet 1200)
      return is_a1200;
    case 7:  // PiStorm Raspberry Pi 3A+ BCM43455 WiFi (All Amigas via PiStorm variants)
      return true;
    default:
      return false;
  }
}

namespace {

uint16_t inet_cksum16(const uint8_t* data, size_t len, uint32_t init_sum = 0) {
  uint32_t sum = init_sum;
  for (size_t i = 0; i + 1 < len; i += 2) {
    sum += (static_cast<uint32_t>(data[i]) << 8) | data[i + 1];
  }
  if (len & 1u) {
    sum += static_cast<uint32_t>(data[len - 1]) << 8;
  }
  while (sum >> 16) {
    sum = (sum & 0xFFFFu) + (sum >> 16);
  }
  return static_cast<uint16_t>(~sum & 0xFFFFu);
}

uint16_t l4_pseudo_cksum(uint32_t src_ip, uint32_t dst_ip, uint8_t proto,
                         const uint8_t* l4, size_t l4_len) {
  uint32_t sum = 0;
  sum += (src_ip >> 16) & 0xFFFFu;
  sum += src_ip & 0xFFFFu;
  sum += (dst_ip >> 16) & 0xFFFFu;
  sum += dst_ip & 0xFFFFu;
  sum += proto;
  sum += static_cast<uint32_t>(l4_len);
  return inet_cksum16(l4, l4_len, sum);
}

std::string ipv4_to_str(uint32_t ip) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u",
                (ip >> 24) & 0xFFu, (ip >> 16) & 0xFFu,
                (ip >> 8) & 0xFFu, ip & 0xFFu);
  return buf;
}

}  // namespace

NetworkCard::~NetworkCard() {
  close_host_sockets();
}

void NetworkCard::close_host_sockets() {
#ifdef _WIN32
  for (auto& u : udp_nat_) {
    if (u.sock != ~uintptr_t(0)) {
      closesocket(static_cast<SOCKET>(u.sock));
      u.sock = ~uintptr_t(0);
    }
  }
  for (auto& t : tcp_nat_) {
    if (t.sock != ~uintptr_t(0)) {
      closesocket(static_cast<SOCKET>(t.sock));
      t.sock = ~uintptr_t(0);
    }
  }
#endif
  udp_nat_.clear();
  tcp_nat_.clear();
}

void NetworkCard::discover_host_network() {
  host_bridged_ = true;
  host_ip_ = 0x7F000001u;      // 127.0.0.1 fallback
  guest_ip_ = 0x0A00020Fu;     // 10.0.2.15
  gateway_ip_ = 0x0A000202u;   // 10.0.2.2
  dns_ip_ = 0x0A000203u;       // 10.0.2.3
  host_dns_ip_ = 0x08080808u;  // 8.8.8.8
  subnet_mask_ = 0xFFFFFF00u;  // 255.255.255.0
  host_adapter_ = "Windows Host Network Bridge";

#ifdef _WIN32
  static bool s_wsa_ready = false;
  if (!s_wsa_ready) {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
      s_wsa_ready = true;
    }
  }
  if (!s_wsa_ready) return;

  // 1. Discover primary outbound host IPv4 via UDP routing probe to 8.8.8.8:53
  SOCKET probe = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (probe != INVALID_SOCKET) {
    sockaddr_in remote{};
    remote.sin_family = AF_INET;
    remote.sin_port = htons(53);
    remote.sin_addr.s_addr = htonl(0x08080808u);
    if (connect(probe, reinterpret_cast<const sockaddr*>(&remote), sizeof(remote)) == 0) {
      sockaddr_in local{};
      int local_len = sizeof(local);
      if (getsockname(probe, reinterpret_cast<sockaddr*>(&local), &local_len) == 0) {
        uint32_t detected = ntohl(local.sin_addr.s_addr);
        if (detected != 0 && detected != 0x7F000001u) {
          host_ip_ = detected;
        }
      }
    }
    closesocket(probe);
  }

  // 2. Discover active Windows network adapter description via GetAdaptersInfo
  ULONG buf_len = sizeof(IP_ADAPTER_INFO) * 8;
  std::vector<uint8_t> abuf(buf_len);
  if (GetAdaptersInfo(reinterpret_cast<PIP_ADAPTER_INFO>(abuf.data()), &buf_len) == ERROR_BUFFER_OVERFLOW) {
    abuf.resize(buf_len);
  }
  if (GetAdaptersInfo(reinterpret_cast<PIP_ADAPTER_INFO>(abuf.data()), &buf_len) == NO_ERROR) {
    std::string target_ip_str = ipv4_to_str(host_ip_);
    for (PIP_ADAPTER_INFO p = reinterpret_cast<PIP_ADAPTER_INFO>(abuf.data()); p != nullptr; p = p->Next) {
      std::string aip = p->IpAddressList.IpAddress.String;
      if (aip != "0.0.0.0" && !aip.empty()) {
        if (host_ip_ == 0x7F000001u) {
          in_addr ia{};
          if (inet_pton(AF_INET, aip.c_str(), &ia) == 1) {
            host_ip_ = ntohl(ia.s_addr);
          }
        }
        if (aip == target_ip_str || host_adapter_ == "Windows Host Network Bridge") {
          if (p->Description[0] != '\0') {
            host_adapter_ = p->Description;
          }
        }
      }
    }
  }

  // 3. Discover host DNS server via GetNetworkParams
  ULONG net_len = sizeof(FIXED_INFO) * 2;
  std::vector<uint8_t> nbuf(net_len);
  if (GetNetworkParams(reinterpret_cast<PFIXED_INFO>(nbuf.data()), &net_len) == ERROR_BUFFER_OVERFLOW) {
    nbuf.resize(net_len);
  }
  if (GetNetworkParams(reinterpret_cast<PFIXED_INFO>(nbuf.data()), &net_len) == NO_ERROR) {
    const FIXED_INFO* fi = reinterpret_cast<const FIXED_INFO*>(nbuf.data());
    const char* dns_str = fi->DnsServerList.IpAddress.String;
    if (dns_str && dns_str[0] != '\0' && std::strcmp(dns_str, "0.0.0.0") != 0) {
      in_addr da{};
      if (inet_pton(AF_INET, dns_str, &da) == 1) {
        uint32_t d = ntohl(da.s_addr);
        if (d != 0) host_dns_ip_ = d;
      }
    }
  }
#endif
}

std::string NetworkCard::host_network_summary() const {
  if (!enabled()) return "Disabled";
  return host_adapter_ + " (" + ipv4_to_str(host_ip_) + " <-> Amiga " +
         ipv4_to_str(guest_ip_) + ", GW " + ipv4_to_str(gateway_ip_) +
         ", DNS " + ipv4_to_str(host_dns_ip_) + ")";
}

void NetworkCard::reset(int card_id, bool z3_bus_available, bool a2065_emu_jumper, std::vector<uint8_t> rom) {
  close_host_sockets();
  const NetworkCardInfo* inf = card_info(card_id);
  if (!inf) {
    card_id_ = 0;
    z3_mode_ = false;
    configured_ = false;
    host_bridged_ = false;
    manuf_id_ = 0;
    prod_id_ = 0;
    base_addr_ = 0;
    sram_.clear();
    rom_.clear();
    last_tx_.clear();
    last_rx_.clear();
    tx_packets_ = rx_packets_ = 0;
    return;
  }
  card_id_ = card_id;
  z3_mode_ = z3_bus_available && (inf->bus_class == 2);
  configured_ = false;
  if (card_id == 16 && a2065_emu_jumper) {
    // Zeus ConneXion in Commodore A2065 Emulation Mode (514 / 112)
    manuf_id_ = 514u;
    prod_id_ = 112u;
  } else {
    manuf_id_ = inf->manuf_id;
    prod_id_ = inf->prod_id;
    if (manuf_id_ == 0) {
      resolve_card_autoconfig_id(inf->manufacturer, inf->name, 4000 + card_id, manuf_id_, prod_id_);
    }
  }
  er_type_ = z3_mode_ ? 0x80u : 0xC1u;  // Zorro III (64 KB subsize) or Zorro II 64 KB AutoConfig I/O board
  er_flags_ = z3_mode_ ? 0x82u : 0x00u;
  cfg_hi_ = 0;
  cfg_lo_ = 0;
  base_addr_ = 0;

  // Default MAC address: 00:80:10 (Commodore OUI) + card_id + 0x65:0x01
  mac_[0] = 0x00;
  mac_[1] = 0x80;
  mac_[2] = 0x10;
  mac_[3] = static_cast<uint8_t>(card_id & 0xFF);
  mac_[4] = 0x65;
  mac_[5] = 0x01;

  rap_ = 0;
  csr0_ = 0x0004u;  // STOP = 1
  csr1_ = csr2_ = csr3_ = 0;
  lance_rdra_ = lance_tdra_ = 0;
  lance_rlen_ = lance_tlen_ = lance_rx_idx_ = 0;
  dp_cr_ = 0x21u;
  dp_isr_ = 0x80u;  // RST = 1
  dp_imr_ = 0x00u;
  dp_pstart_ = 0x40u;
  dp_pstop_ = 0x80u;
  dp_bnry_ = 0x40u;
  dp_tpsr_ = 0x00u;
  dp_tsr_ = 0x01u;
  dp_rsr_ = 0x01u;
  dp_curr_ = 0x41u;
  dp_rcr_ = dp_tcr_ = 0x00u;
  dp_dcr_ = 0x48u;
  dp_rsar_ = dp_rbcr_ = 0;
  std::memset(dp_mar_, 0xFF, sizeof(dp_mar_));
  arc_id_ = 0xFEu;
  arc_status_ = 0x91u;  // RI(0x80) | POR(0x10) | TA(0x01)
  arc_intmask_ = 0x00u;
  arc_tx_page_ = 0;
  arc_rx_page_ = 1;
  last_tx_encap_ = (card_id == 1 || card_id == 4 || card_id == 5) ? 1u : 0u;
  tx_len_ = rx_len_ = 0;
  tx_packets_ = rx_packets_ = 0;
  sram_.assign(static_cast<size_t>(std::max(2, inf->buffer_kb)) * 1024u, 0);
  if (sram_.size() >= 2 && (card_id == 1 || card_id == 4 || card_id == 5)) {
    // SMC COM9026 power-on reset signature in buffer page 0: [0xD1, node_id]
    sram_[0] = 0xD1u;
    sram_[1] = arc_id_;
  }
  rom_ = std::move(rom);
  last_tx_.clear();
  last_rx_.clear();

  // Automatically map every enabled Amiga network card to the host system's network
  discover_host_network();
}

void NetworkCard::set_mac_address(const uint8_t mac[6]) {
  if (mac) std::memcpy(mac_, mac, 6);
}

void NetworkCard::send_l2_frame_to_guest(uint16_t ethertype, const uint8_t* payload, size_t payload_len,
                                         uint8_t arc_proto) {
  if (!payload || payload_len == 0) return;
  if (last_tx_encap_ == 1u) {
    // RFC 1201 / RFC 1051 ARCNET Frame: [src=1][dst=arc_id_][offset][proto][seq_hi][seq_lo][payload...]
    std::vector<uint8_t> arc(6u + payload_len, 0);
    arc[0] = 0x01u;     // Host Gateway ARCNET Node ID = 1
    arc[1] = arc_id_;   // Amiga ARCNET Node ID
    arc[2] = 0x00u;
    arc[3] = arc_proto; // 212 = IPv4 (RFC 1201), 213 = ARP (RFC 1201), 240 = IPv4 (RFC 1051)
    arc[4] = 0x00u;
    arc[5] = 0x00u;
    std::memcpy(arc.data() + 6, payload, payload_len);
    receive_frame(arc.data(), arc.size());
    return;
  }
  if (last_tx_encap_ == 2u) {
    // Raw IPv4 packet directly in buffer
    receive_frame(payload, payload_len);
    return;
  }
  // Standard 14-byte Ethernet II frame
  size_t frame_len = std::max<size_t>(60u, 14u + payload_len);
  std::vector<uint8_t> eth(frame_len, 0);
  std::memcpy(eth.data() + 0, mac_, 6);
  std::memcpy(eth.data() + 6, gw_mac_, 6);
  eth[12] = static_cast<uint8_t>(ethertype >> 8);
  eth[13] = static_cast<uint8_t>(ethertype & 0xFFu);
  std::memcpy(eth.data() + 14, payload, payload_len);
  receive_frame(eth.data(), eth.size());
}

void NetworkCard::send_ipv4_to_guest(uint8_t proto, uint32_t src_ip, uint32_t dst_ip,
                                     const uint8_t* l4_data, size_t l4_len) {
  size_t total_len = 20u + l4_len;
  if (total_len > 1500u) return;
  std::vector<uint8_t> ip(total_len, 0);
  ip[0] = 0x45u;  // IPv4, IHL=5 (20 bytes)
  ip[1] = 0x00u;
  ip[2] = static_cast<uint8_t>(total_len >> 8);
  ip[3] = static_cast<uint8_t>(total_len & 0xFFu);
  uint16_t id = ++ip_id_seq_;
  ip[4] = static_cast<uint8_t>(id >> 8);
  ip[5] = static_cast<uint8_t>(id & 0xFFu);
  ip[6] = 0x00u;
  ip[7] = 0x00u;
  ip[8] = 64u;    // TTL
  ip[9] = proto;
  ip[12] = static_cast<uint8_t>((src_ip >> 24) & 0xFFu);
  ip[13] = static_cast<uint8_t>((src_ip >> 16) & 0xFFu);
  ip[14] = static_cast<uint8_t>((src_ip >> 8) & 0xFFu);
  ip[15] = static_cast<uint8_t>(src_ip & 0xFFu);
  ip[16] = static_cast<uint8_t>((dst_ip >> 24) & 0xFFu);
  ip[17] = static_cast<uint8_t>((dst_ip >> 16) & 0xFFu);
  ip[18] = static_cast<uint8_t>((dst_ip >> 8) & 0xFFu);
  ip[19] = static_cast<uint8_t>(dst_ip & 0xFFu);
  uint16_t hc = inet_cksum16(ip.data(), 20);
  ip[10] = static_cast<uint8_t>(hc >> 8);
  ip[11] = static_cast<uint8_t>(hc & 0xFFu);
  if (l4_data && l4_len > 0) {
    std::memcpy(ip.data() + 20, l4_data, l4_len);
  }
  send_l2_frame_to_guest(0x0800u, ip.data(), ip.size(), 212u);
}

bool NetworkCard::process_host_bridge_tx(const uint8_t* frame, size_t len) {
  if (!host_bridged_ || !frame || len < 14) return false;

  const uint8_t* l3 = nullptr;
  size_t l3_len = 0;
  uint16_t ethertype = 0;

  // 1. Detect Ethernet II (EtherType at +12..13: 0x0800 IPv4, 0x0806 ARP)
  if (len >= 14) {
    uint16_t et = (static_cast<uint16_t>(frame[12]) << 8) | frame[13];
    if (et == 0x0800u || et == 0x0806u) {
      last_tx_encap_ = 0u;
      ethertype = et;
      l3 = frame + 14;
      l3_len = len - 14;
    }
  }
  // 2. Detect RFC 1201 / RFC 1051 ARCNET encapsulation ([src][dst][off][proto]...)
  if (!l3 && len >= 8) {
    uint8_t p3 = frame[3];
    uint8_t p2 = frame[2];
    if ((p3 == 212u || p3 == 240u) && len > 6 && (frame[6] >> 4) == 4) {
      last_tx_encap_ = 1u;
      ethertype = 0x0800u;
      l3 = frame + 6;
      l3_len = len - 6;
    } else if (p3 == 213u || p3 == 241u) {
      last_tx_encap_ = 1u;
      ethertype = 0x0806u;
      l3 = frame + 6;
      l3_len = len - 6;
    } else if ((p2 == 240u || p2 == 212u) && len > 4 && (frame[4] >> 4) == 4) {
      last_tx_encap_ = 1u;
      ethertype = 0x0800u;
      l3 = frame + 4;
      l3_len = len - 4;
    }
  }
  // 3. Detect Raw IPv4 packet written directly into buffer (e.g. AppleTalk/Superlink IP tunnel or raw SANA-II)
  if (!l3 && len >= 20 && frame[0] == 0x45u) {
    uint16_t tot = (static_cast<uint16_t>(frame[2]) << 8) | frame[3];
    if (tot >= 20 && tot <= len) {
      last_tx_encap_ = 2u;
      ethertype = 0x0800u;
      l3 = frame;
      l3_len = tot;
    }
  }

  if (!l3) return false;

  // Handle ARP Request (EtherType 0x0806)
  if (ethertype == 0x0806u && l3_len >= 28) {
    uint16_t oper = (static_cast<uint16_t>(l3[6]) << 8) | l3[7];
    if (oper == 1u) {  // ARP Request -> reply with virtual host gateway MAC (gw_mac_)
      uint8_t arp_reply[28]{};
      arp_reply[0] = 0x00; arp_reply[1] = 0x01; // HTYPE Ethernet
      arp_reply[2] = 0x08; arp_reply[3] = 0x00; // PTYPE IPv4
      arp_reply[4] = 6;    arp_reply[5] = 4;    // HLEN=6, PLEN=4
      arp_reply[6] = 0x00; arp_reply[7] = 0x02; // OPER = Reply (2)
      std::memcpy(arp_reply + 8, gw_mac_, 6);   // SHA = Host Gateway MAC
      std::memcpy(arp_reply + 14, l3 + 24, 4);  // SPA = Requested Target IP
      std::memcpy(arp_reply + 18, l3 + 8, 10);  // THA + TPA = Original Sender MAC + IP
      send_l2_frame_to_guest(0x0806u, arp_reply, sizeof(arp_reply), 213u);
      return true;
    }
    return false;
  }

  // Handle IPv4 Packet (EtherType 0x0800)
  if (ethertype != 0x0800u || l3_len < 20 || (l3[0] >> 4) != 4u) return false;
  size_t ihl = static_cast<size_t>(l3[0] & 0x0Fu) * 4u;
  uint16_t ip_tot = (static_cast<uint16_t>(l3[2]) << 8) | l3[3];
  if (ihl < 20 || ip_tot < ihl || l3_len < ihl) return false;
  size_t pkt_len = std::min<size_t>(l3_len, ip_tot);
  uint8_t proto = l3[9];
  uint32_t src_ip = (static_cast<uint32_t>(l3[12]) << 24) |
                    (static_cast<uint32_t>(l3[13]) << 16) |
                    (static_cast<uint32_t>(l3[14]) << 8) | l3[15];
  uint32_t dst_ip = (static_cast<uint32_t>(l3[16]) << 24) |
                    (static_cast<uint32_t>(l3[17]) << 16) |
                    (static_cast<uint32_t>(l3[18]) << 8) | l3[19];
  if (src_ip != 0 && src_ip != 0xFFFFFFFFu) {
    guest_ip_ = src_ip;
  }
  const uint8_t* l4 = l3 + ihl;
  size_t l4_len = pkt_len - ihl;

  // A. ICMP (Proto 1): Echo Request (Type 8) -> Echo Reply (Type 0)
  if (proto == 1u && l4_len >= 8) {
    if (l4[0] == 8u && l4[1] == 0u) {
      std::vector<uint8_t> icmp_rep(l4, l4 + l4_len);
      icmp_rep[0] = 0u;  // Echo Reply
      icmp_rep[2] = 0u;
      icmp_rep[3] = 0u;
      uint16_t cksum = inet_cksum16(icmp_rep.data(), icmp_rep.size());
      icmp_rep[2] = static_cast<uint8_t>(cksum >> 8);
      icmp_rep[3] = static_cast<uint8_t>(cksum & 0xFFu);
      uint32_t reply_src = (dst_ip == 0xFFFFFFFFu) ? gateway_ip_ : dst_ip;
      uint32_t reply_dst = (src_ip == 0) ? guest_ip_ : src_ip;
      send_ipv4_to_guest(1u, reply_src, reply_dst, icmp_rep.data(), icmp_rep.size());
      return true;
    }
    return false;
  }

  // B. UDP (Proto 17): DHCP/BOOTP (67/68) + Host UDP NAT (DNS, NTP, Games, etc.)
  if (proto == 17u && l4_len >= 8) {
    uint16_t src_port = (static_cast<uint16_t>(l4[0]) << 8) | l4[1];
    uint16_t dst_port = (static_cast<uint16_t>(l4[2]) << 8) | l4[3];
    uint16_t udp_len = (static_cast<uint16_t>(l4[4]) << 8) | l4[5];
    size_t pay_len = (udp_len >= 8 && udp_len <= l4_len) ? (udp_len - 8u) : (l4_len - 8u);
    const uint8_t* pay = l4 + 8;

    // Built-in DHCP / BOOTP Server (Port 67 / 68)
    if ((dst_port == 67u || src_port == 68u) && pay_len >= 240 && pay[0] == 1u) {
      uint8_t dhcp_msg_type = 1u;  // Default DISCOVER
      if (pay_len >= 244 && pay[236] == 99u && pay[237] == 130u && pay[238] == 83u && pay[239] == 99u) {
        size_t idx = 240;
        while (idx < pay_len) {
          uint8_t opt = pay[idx++];
          if (opt == 0xFFu) break;
          if (opt == 0x00u) continue;
          if (idx >= pay_len) break;
          uint8_t olen = pay[idx++];
          if (opt == 53u && olen >= 1 && idx < pay_len) {
            dhcp_msg_type = pay[idx];
          }
          idx += olen;
        }
      }
      uint8_t reply_type = (dhcp_msg_type == 1u) ? 2u : 5u;  // 2 = OFFER, 5 = ACK
      std::vector<uint8_t> bootp(300, 0);
      bootp[0] = 2u;  // BOOTREPLY
      bootp[1] = 1u;  // Ethernet
      bootp[2] = 6u;  // HLEN
      bootp[3] = 0u;
      std::memcpy(bootp.data() + 4, pay + 4, 4);    // XID
      std::memcpy(bootp.data() + 10, pay + 10, 2);  // Flags
      uint32_t assign_ip = 0x0A00020Fu;             // 10.0.2.15
      guest_ip_ = assign_ip;
      bootp[16] = static_cast<uint8_t>((assign_ip >> 24) & 0xFFu);
      bootp[17] = static_cast<uint8_t>((assign_ip >> 16) & 0xFFu);
      bootp[18] = static_cast<uint8_t>((assign_ip >> 8) & 0xFFu);
      bootp[19] = static_cast<uint8_t>(assign_ip & 0xFFu);
      bootp[20] = static_cast<uint8_t>((gateway_ip_ >> 24) & 0xFFu);
      bootp[21] = static_cast<uint8_t>((gateway_ip_ >> 16) & 0xFFu);
      bootp[22] = static_cast<uint8_t>((gateway_ip_ >> 8) & 0xFFu);
      bootp[23] = static_cast<uint8_t>(gateway_ip_ & 0xFFu);
      std::memcpy(bootp.data() + 28, pay + 28, 16); // CHADDR
      // DHCP Magic Cookie
      bootp[236] = 99u; bootp[237] = 130u; bootp[238] = 83u; bootp[239] = 99u;
      size_t o = 240;
      // Option 53: DHCP Message Type
      bootp[o++] = 53u; bootp[o++] = 1u; bootp[o++] = reply_type;
      // Option 54: DHCP Server Identifier (10.0.2.2)
      bootp[o++] = 54u; bootp[o++] = 4u;
      bootp[o++] = 10u; bootp[o++] = 0u; bootp[o++] = 2u; bootp[o++] = 2u;
      // Option 51: Lease Time (86400s)
      bootp[o++] = 51u; bootp[o++] = 4u;
      bootp[o++] = 0x00u; bootp[o++] = 0x01u; bootp[o++] = 0x51u; bootp[o++] = 0x80u;
      // Option 1: Subnet Mask (255.255.255.0)
      bootp[o++] = 1u; bootp[o++] = 4u;
      bootp[o++] = 255u; bootp[o++] = 255u; bootp[o++] = 255u; bootp[o++] = 0u;
      // Option 3: Router / Default Gateway (10.0.2.2)
      bootp[o++] = 3u; bootp[o++] = 4u;
      bootp[o++] = 10u; bootp[o++] = 0u; bootp[o++] = 2u; bootp[o++] = 2u;
      // Option 6: DNS Server (10.0.2.3 -> mapped to host DNS)
      bootp[o++] = 6u; bootp[o++] = 4u;
      bootp[o++] = 10u; bootp[o++] = 0u; bootp[o++] = 2u; bootp[o++] = 3u;
      // End Option
      bootp[o++] = 0xFFu;

      std::vector<uint8_t> udp_pkt(8u + bootp.size(), 0);
      udp_pkt[0] = 0; udp_pkt[1] = 67u;
      udp_pkt[2] = 0; udp_pkt[3] = 68u;
      uint16_t ulen = static_cast<uint16_t>(udp_pkt.size());
      udp_pkt[4] = static_cast<uint8_t>(ulen >> 8);
      udp_pkt[5] = static_cast<uint8_t>(ulen & 0xFFu);
      std::memcpy(udp_pkt.data() + 8, bootp.data(), bootp.size());
      uint16_t uck = l4_pseudo_cksum(gateway_ip_, assign_ip, 17u, udp_pkt.data(), udp_pkt.size());
      udp_pkt[6] = static_cast<uint8_t>(uck >> 8);
      udp_pkt[7] = static_cast<uint8_t>(uck & 0xFFu);
      send_ipv4_to_guest(17u, gateway_ip_, assign_ip, udp_pkt.data(), udp_pkt.size());
      return true;
    }

#ifdef _WIN32
    // Map outbound UDP datagram to a real host Winsock2 UDP socket
    uint32_t real_dst_ip = dst_ip;
    if (dst_ip == gateway_ip_) real_dst_ip = 0x7F000001u;
    else if (dst_ip == dns_ip_) real_dst_ip = host_dns_ip_;

    UdpNatEntry* entry = nullptr;
    for (auto& u : udp_nat_) {
      if (u.src_port == src_port && u.dst_ip == dst_ip && u.dst_port == dst_port) {
        entry = &u;
        break;
      }
    }
    if (!entry) {
      if (udp_nat_.size() >= 32) {
        if (udp_nat_.front().sock != ~uintptr_t(0)) {
          closesocket(static_cast<SOCKET>(udp_nat_.front().sock));
        }
        udp_nat_.erase(udp_nat_.begin());
      }
      SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
      if (s != INVALID_SOCKET) {
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
        UdpNatEntry ne{};
        ne.src_port = src_port;
        ne.dst_ip = dst_ip;
        ne.dst_port = dst_port;
        ne.sock = static_cast<uintptr_t>(s);
        udp_nat_.push_back(ne);
        entry = &udp_nat_.back();
      }
    }
    if (entry && entry->sock != ~uintptr_t(0)) {
      entry->idle_ticks = 0;
      sockaddr_in sa{};
      sa.sin_family = AF_INET;
      sa.sin_port = htons(dst_port);
      sa.sin_addr.s_addr = htonl(real_dst_ip);
      sendto(static_cast<SOCKET>(entry->sock), reinterpret_cast<const char*>(pay),
             static_cast<int>(pay_len), 0, reinterpret_cast<const sockaddr*>(&sa), sizeof(sa));
      poll_host_network();
      return true;
    }
#endif
    return false;
  }

  // C. TCP (Proto 6): Host TCP NAT (HTTP, FTP, Telnet, IRC, AmiNet, SMB, etc.)
  if (proto == 6u && l4_len >= 20) {
#ifdef _WIN32
    uint16_t src_port = (static_cast<uint16_t>(l4[0]) << 8) | l4[1];
    uint16_t dst_port = (static_cast<uint16_t>(l4[2]) << 8) | l4[3];
    uint32_t seq_num = (static_cast<uint32_t>(l4[4]) << 24) |
                       (static_cast<uint32_t>(l4[5]) << 16) |
                       (static_cast<uint32_t>(l4[6]) << 8) | l4[7];
    size_t doff = static_cast<size_t>(l4[12] >> 4) * 4u;
    uint8_t flags = l4[13];
    if (doff < 20 || doff > l4_len) return false;
    const uint8_t* pay = l4 + doff;
    size_t pay_len = l4_len - doff;

    auto send_tcp_seg = [&](uint32_t s_ip, uint32_t d_ip, uint16_t s_port, uint16_t d_port,
                            uint32_t seq, uint32_t ack, uint8_t flg, const uint8_t* data, size_t dlen) {
      std::vector<uint8_t> tcp(20u + dlen, 0);
      tcp[0] = static_cast<uint8_t>(s_port >> 8);
      tcp[1] = static_cast<uint8_t>(s_port & 0xFFu);
      tcp[2] = static_cast<uint8_t>(d_port >> 8);
      tcp[3] = static_cast<uint8_t>(d_port & 0xFFu);
      tcp[4] = static_cast<uint8_t>((seq >> 24) & 0xFFu);
      tcp[5] = static_cast<uint8_t>((seq >> 16) & 0xFFu);
      tcp[6] = static_cast<uint8_t>((seq >> 8) & 0xFFu);
      tcp[7] = static_cast<uint8_t>(seq & 0xFFu);
      tcp[8] = static_cast<uint8_t>((ack >> 24) & 0xFFu);
      tcp[9] = static_cast<uint8_t>((ack >> 16) & 0xFFu);
      tcp[10] = static_cast<uint8_t>((ack >> 8) & 0xFFu);
      tcp[11] = static_cast<uint8_t>(ack & 0xFFu);
      tcp[12] = 0x50u;  // Data offset = 5 (20 bytes)
      tcp[13] = flg;
      tcp[14] = 0xFFu;  // Window = 65535
      tcp[15] = 0xFFu;
      if (data && dlen > 0) std::memcpy(tcp.data() + 20, data, dlen);
      uint16_t tck = l4_pseudo_cksum(s_ip, d_ip, 6u, tcp.data(), tcp.size());
      tcp[16] = static_cast<uint8_t>(tck >> 8);
      tcp[17] = static_cast<uint8_t>(tck & 0xFFu);
      send_ipv4_to_guest(6u, s_ip, d_ip, tcp.data(), tcp.size());
    };

    uint32_t real_dst_ip = (dst_ip == gateway_ip_) ? 0x7F000001u : dst_ip;

    TcpNatEntry* te = nullptr;
    for (auto& t : tcp_nat_) {
      if (t.src_port == src_port && t.dst_ip == dst_ip && t.dst_port == dst_port) {
        te = &t;
        break;
      }
    }

    if ((flags & 0x02u) && !(flags & 0x10u)) {  // TCP SYN
      if (!te) {
        if (tcp_nat_.size() >= 32) {
          if (tcp_nat_.front().sock != ~uintptr_t(0)) {
            closesocket(static_cast<SOCKET>(tcp_nat_.front().sock));
          }
          tcp_nat_.erase(tcp_nat_.begin());
        }
        TcpNatEntry nte{};
        nte.src_port = src_port;
        nte.dst_ip = dst_ip;
        nte.dst_port = dst_port;
        tcp_nat_.push_back(nte);
        te = &tcp_nat_.back();
      } else if (te->sock != ~uintptr_t(0)) {
        closesocket(static_cast<SOCKET>(te->sock));
        te->sock = ~uintptr_t(0);
      }
      SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
      if (s != INVALID_SOCKET) {
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
        sockaddr_in sa{};
        sa.sin_family = AF_INET;
        sa.sin_port = htons(dst_port);
        sa.sin_addr.s_addr = htonl(real_dst_ip);
        connect(s, reinterpret_cast<const sockaddr*>(&sa), sizeof(sa));
        te->sock = static_cast<uintptr_t>(s);
      }
      te->guest_seq = seq_num + 1u;
      te->host_seq = 0x50000000u;
      te->syn_Acked = true;
      te->closed = false;
      te->idle_ticks = 0;
      send_tcp_seg(dst_ip, guest_ip_, dst_port, src_port, te->host_seq, te->guest_seq, 0x12u, nullptr, 0);
      te->host_seq += 1u;
      return true;
    }

    if (!te) return false;
    te->idle_ticks = 0;

    if (flags & 0x04u) {  // RST
      if (te->sock != ~uintptr_t(0)) {
        closesocket(static_cast<SOCKET>(te->sock));
        te->sock = ~uintptr_t(0);
      }
      te->closed = true;
      return true;
    }

    if (pay_len > 0) {
      if (te->sock != ~uintptr_t(0)) {
        send(static_cast<SOCKET>(te->sock), reinterpret_cast<const char*>(pay), static_cast<int>(pay_len), 0);
      }
      te->guest_seq = seq_num + static_cast<uint32_t>(pay_len);
      send_tcp_seg(dst_ip, guest_ip_, dst_port, src_port, te->host_seq, te->guest_seq, 0x10u, nullptr, 0);
      poll_host_network();
    }

    if (flags & 0x01u) {  // FIN
      te->guest_seq += 1u;
      send_tcp_seg(dst_ip, guest_ip_, dst_port, src_port, te->host_seq, te->guest_seq, 0x11u, nullptr, 0);
      te->host_seq += 1u;
      if (te->sock != ~uintptr_t(0)) {
        closesocket(static_cast<SOCKET>(te->sock));
        te->sock = ~uintptr_t(0);
      }
      te->closed = true;
    }
    return true;
#endif
  }

  return false;
}

void NetworkCard::poll_host_network() {
  if (!enabled() || !host_bridged_) return;
#ifdef _WIN32
  uint8_t buf[1460];

  // 1. Poll active UDP NAT sockets
  for (auto& u : udp_nat_) {
    if (u.sock == ~uintptr_t(0)) continue;
    sockaddr_in from{};
    int from_len = sizeof(from);
    int n = recvfrom(static_cast<SOCKET>(u.sock), reinterpret_cast<char*>(buf), sizeof(buf), 0,
                     reinterpret_cast<sockaddr*>(&from), &from_len);
    if (n > 0) {
      u.idle_ticks = 0;
      std::vector<uint8_t> udp(8u + static_cast<size_t>(n), 0);
      udp[0] = static_cast<uint8_t>(u.dst_port >> 8);
      udp[1] = static_cast<uint8_t>(u.dst_port & 0xFFu);
      udp[2] = static_cast<uint8_t>(u.src_port >> 8);
      udp[3] = static_cast<uint8_t>(u.src_port & 0xFFu);
      uint16_t ulen = static_cast<uint16_t>(udp.size());
      udp[4] = static_cast<uint8_t>(ulen >> 8);
      udp[5] = static_cast<uint8_t>(ulen & 0xFFu);
      std::memcpy(udp.data() + 8, buf, static_cast<size_t>(n));
      uint16_t uck = l4_pseudo_cksum(u.dst_ip, guest_ip_, 17u, udp.data(), udp.size());
      udp[6] = static_cast<uint8_t>(uck >> 8);
      udp[7] = static_cast<uint8_t>(uck & 0xFFu);
      send_ipv4_to_guest(17u, u.dst_ip, guest_ip_, udp.data(), udp.size());
    }
  }

  // 2. Poll active TCP NAT sockets
  for (auto& t : tcp_nat_) {
    if (t.sock == ~uintptr_t(0) || t.closed) continue;
    int n = recv(static_cast<SOCKET>(t.sock), reinterpret_cast<char*>(buf), sizeof(buf), 0);
    if (n > 0) {
      t.idle_ticks = 0;
      std::vector<uint8_t> tcp(20u + static_cast<size_t>(n), 0);
      tcp[0] = static_cast<uint8_t>(t.dst_port >> 8);
      tcp[1] = static_cast<uint8_t>(t.dst_port & 0xFFu);
      tcp[2] = static_cast<uint8_t>(t.src_port >> 8);
      tcp[3] = static_cast<uint8_t>(t.src_port & 0xFFu);
      tcp[4] = static_cast<uint8_t>((t.host_seq >> 24) & 0xFFu);
      tcp[5] = static_cast<uint8_t>((t.host_seq >> 16) & 0xFFu);
      tcp[6] = static_cast<uint8_t>((t.host_seq >> 8) & 0xFFu);
      tcp[7] = static_cast<uint8_t>(t.host_seq & 0xFFu);
      tcp[8] = static_cast<uint8_t>((t.guest_seq >> 24) & 0xFFu);
      tcp[9] = static_cast<uint8_t>((t.guest_seq >> 16) & 0xFFu);
      tcp[10] = static_cast<uint8_t>((t.guest_seq >> 8) & 0xFFu);
      tcp[11] = static_cast<uint8_t>(t.guest_seq & 0xFFu);
      tcp[12] = 0x50u;
      tcp[13] = 0x18u;  // PSH | ACK
      tcp[14] = 0xFFu;
      tcp[15] = 0xFFu;
      std::memcpy(tcp.data() + 20, buf, static_cast<size_t>(n));
      uint16_t tck = l4_pseudo_cksum(t.dst_ip, guest_ip_, 6u, tcp.data(), tcp.size());
      tcp[16] = static_cast<uint8_t>(tck >> 8);
      tcp[17] = static_cast<uint8_t>(tck & 0xFFu);
      t.host_seq += static_cast<uint32_t>(n);
      send_ipv4_to_guest(6u, t.dst_ip, guest_ip_, tcp.data(), tcp.size());
    } else if (n == 0) {
      // Remote peer closed connection cleanly -> send FIN|ACK
      uint8_t tcp[20]{};
      tcp[0] = static_cast<uint8_t>(t.dst_port >> 8);
      tcp[1] = static_cast<uint8_t>(t.dst_port & 0xFFu);
      tcp[2] = static_cast<uint8_t>(t.src_port >> 8);
      tcp[3] = static_cast<uint8_t>(t.src_port & 0xFFu);
      tcp[4] = static_cast<uint8_t>((t.host_seq >> 24) & 0xFFu);
      tcp[5] = static_cast<uint8_t>((t.host_seq >> 16) & 0xFFu);
      tcp[6] = static_cast<uint8_t>((t.host_seq >> 8) & 0xFFu);
      tcp[7] = static_cast<uint8_t>(t.host_seq & 0xFFu);
      tcp[8] = static_cast<uint8_t>((t.guest_seq >> 24) & 0xFFu);
      tcp[9] = static_cast<uint8_t>((t.guest_seq >> 16) & 0xFFu);
      tcp[10] = static_cast<uint8_t>((t.guest_seq >> 8) & 0xFFu);
      tcp[11] = static_cast<uint8_t>(t.guest_seq & 0xFFu);
      tcp[12] = 0x50u;
      tcp[13] = 0x11u;  // FIN | ACK
      tcp[14] = 0xFFu;
      tcp[15] = 0xFFu;
      uint16_t tck = l4_pseudo_cksum(t.dst_ip, guest_ip_, 6u, tcp, sizeof(tcp));
      tcp[16] = static_cast<uint8_t>(tck >> 8);
      tcp[17] = static_cast<uint8_t>(tck & 0xFFu);
      t.host_seq += 1u;
      send_ipv4_to_guest(6u, t.dst_ip, guest_ip_, tcp, sizeof(tcp));
      closesocket(static_cast<SOCKET>(t.sock));
      t.sock = ~uintptr_t(0);
      t.closed = true;
    }
  }
#endif
}

void NetworkCard::transmit_frame(const uint8_t* data, size_t len) {
  if (!enabled() || !data || len == 0) return;
  size_t clamped = std::min<size_t>(len, 1518u);
  last_tx_.assign(data, data + clamped);
  if (clamped <= sram_.size()) {
    std::memcpy(sram_.data(), data, clamped);
  }
  tx_len_ = static_cast<uint16_t>(clamped);
  ++tx_packets_;
  csr0_ |= 0x0280u;  // TINT | INTR
  dp_isr_ |= 0x02u;  // PTX (Packet Transmitted)
  // First route ARP / DHCP / ICMP / UDP / TCP frames through the automatic host network bridge
  if (process_host_bridge_tx(data, clamped)) {
    return;
  }
  // Fallback: hardware loopback into RX buffer for raw diagnostic frames
  receive_frame(data, clamped);
}

void NetworkCard::lance_parse_init_block() {
  if (sram_.size() < 24) return;
  uint32_t iadr = ((static_cast<uint32_t>(csr2_ & 0xFFu) << 16) | csr1_) % static_cast<uint32_t>(sram_.size());
  if (iadr + 24 > sram_.size()) return;
  auto r16 = [&](uint32_t o) -> uint16_t {
    return (static_cast<uint16_t>(sram_[o]) << 8) | sram_[o + 1];
  };
  // Check if a valid non-zero Initialization Block was written by a2065.device / ariadne.device / connexion.device
  uint16_t r_lo = r16(iadr + 16);
  uint16_t r_hi = r16(iadr + 18);
  uint16_t t_lo = r16(iadr + 20);
  uint16_t t_hi = r16(iadr + 22);
  if (r_lo == 0 && r_hi == 0 && t_lo == 0 && t_hi == 0) return;

  // Extract Physical MAC Address PADR (bytes +2..+7; on 68000 big-endian LANCE bus each 16-bit word is byte-swapped)
  bool padr_nonzero = false;
  for (int i = 0; i < 6; ++i) {
    if (sram_[iadr + 2 + i] != 0) padr_nonzero = true;
  }
  if (padr_nonzero) {
    if (sram_[iadr + 2] == 0x00 && sram_[iadr + 3] == 0x80) {
      for (int i = 0; i < 6; ++i) mac_[i] = sram_[iadr + 2 + i];
    } else {
      mac_[0] = sram_[iadr + 3];
      mac_[1] = sram_[iadr + 2];
      mac_[2] = sram_[iadr + 5];
      mac_[3] = sram_[iadr + 4];
      mac_[4] = sram_[iadr + 7];
      mac_[5] = sram_[iadr + 6];
    }
  }
  lance_rdra_ = ((static_cast<uint32_t>(r_hi & 0xFFu) << 16) | r_lo) % static_cast<uint32_t>(sram_.size());
  lance_rlen_ = static_cast<uint16_t>(1u << ((r_hi >> 13) & 0x07u));
  lance_tdra_ = ((static_cast<uint32_t>(t_hi & 0xFFu) << 16) | t_lo) % static_cast<uint32_t>(sram_.size());
  lance_tlen_ = static_cast<uint16_t>(1u << ((t_hi >> 13) & 0x07u));
  lance_rx_idx_ = 0;
}

bool NetworkCard::lance_service_tx_ring() {
  if (lance_tlen_ == 0 || sram_.size() < 64) return false;
  auto r16 = [&](uint32_t o) -> uint16_t {
    return (static_cast<uint16_t>(sram_[o % sram_.size()]) << 8) | sram_[(o + 1) % sram_.size()];
  };
  auto w16 = [&](uint32_t o, uint16_t v) {
    sram_[o % sram_.size()] = static_cast<uint8_t>(v >> 8);
    sram_[(o + 1) % sram_.size()] = static_cast<uint8_t>(v & 0xFFu);
  };

  bool sent_any = false;
  std::vector<uint8_t> pkt;
  for (uint16_t i = 0; i < lance_tlen_; ++i) {
    uint32_t d = (lance_tdra_ + static_cast<uint32_t>(i) * 8u) % static_cast<uint32_t>(sram_.size());
    uint16_t tmd0 = r16(d + 0);
    uint16_t tmd1 = r16(d + 2);
    uint16_t tmd2 = r16(d + 4);
    if ((tmd1 & 0x8000u) == 0) continue;  // Not owned by LANCE
    uint32_t tbadr = ((static_cast<uint32_t>(tmd1 & 0xFFu) << 16) | tmd0) % static_cast<uint32_t>(sram_.size());
    uint16_t bcnt = static_cast<uint16_t>((0x10000u - tmd2) & 0x0FFFu);
    if (bcnt == 0) bcnt = 64;
    if (tmd1 & 0x0200u) pkt.clear();  // STP (Start of Packet)
    for (uint16_t b = 0; b < bcnt && pkt.size() < 1518u; ++b) {
      pkt.push_back(sram_[(tbadr + b) % sram_.size()]);
    }
    w16(d + 2, static_cast<uint16_t>(tmd1 & ~0x8000u));  // Clear OWN -> hand back to driver
    w16(d + 6, 0x0000u);                                 // TMD3 = 0 (no TX errors)
    if ((tmd1 & 0x0100u) && !pkt.empty()) {              // ENP (End of Packet)
      transmit_frame(pkt.data(), pkt.size());
      pkt.clear();
      sent_any = true;
    }
  }
  return sent_any;
}

void NetworkCard::lance_deliver_rx_ring(const uint8_t* data, size_t len) {
  if (lance_rlen_ == 0 || sram_.size() < 64 || !data || len == 0) return;
  auto r16 = [&](uint32_t o) -> uint16_t {
    return (static_cast<uint16_t>(sram_[o % sram_.size()]) << 8) | sram_[(o + 1) % sram_.size()];
  };
  auto w16 = [&](uint32_t o, uint16_t v) {
    sram_[o % sram_.size()] = static_cast<uint8_t>(v >> 8);
    sram_[(o + 1) % sram_.size()] = static_cast<uint8_t>(v & 0xFFu);
  };

  for (uint16_t tries = 0; tries < lance_rlen_; ++tries) {
    uint16_t idx = (lance_rx_idx_ + tries) % lance_rlen_;
    uint32_t d = (lance_rdra_ + static_cast<uint32_t>(idx) * 8u) % static_cast<uint32_t>(sram_.size());
    uint16_t rmd0 = r16(d + 0);
    uint16_t rmd1 = r16(d + 2);
    uint16_t rmd2 = r16(d + 4);
    if ((rmd1 & 0x8000u) == 0) continue;  // Owned by host CPU, try next descriptor
    uint32_t rbadr = ((static_cast<uint32_t>(rmd1 & 0xFFu) << 16) | rmd0) % static_cast<uint32_t>(sram_.size());
    uint16_t bcnt = static_cast<uint16_t>((0x10000u - rmd2) & 0x0FFFu);
    if (bcnt == 0) bcnt = 1518u;
    size_t copy_n = std::min<size_t>(len, bcnt);
    for (size_t b = 0; b < copy_n; ++b) {
      sram_[(rbadr + b) % sram_.size()] = data[b];
    }
    w16(d + 6, static_cast<uint16_t>(copy_n + 4u));                 // RMD3 = MCNT (frame + 4-byte FCS)
    w16(d + 2, static_cast<uint16_t>((rmd1 & 0x00FFu) | 0x0300u));  // Clear OWN, set STP | ENP
    lance_rx_idx_ = static_cast<uint16_t>((idx + 1u) % lance_rlen_);
    break;
  }
}

uint8_t NetworkCard::dp8390_reg_read(uint8_t reg) {
  reg &= 0x1Fu;
  if (reg >= 0x10u && reg <= 0x17u) {
    // NE2000 Remote DMA Data Port
    uint8_t v = sram_.empty() ? 0 : sram_[dp_rsar_ % sram_.size()];
    ++dp_rsar_;
    if (dp_rbcr_ > 0 && --dp_rbcr_ == 0) {
      dp_isr_ |= 0x40u;  // RDC (Remote DMA Complete)
    }
    return v;
  }
  if (reg >= 0x18u) {
    // NE2000 Reset Port ($18..$1F): sets ISR.RST
    dp_isr_ |= 0x80u;
    return 0xFFu;
  }
  if (reg == 0x00u) return dp_cr_;
  uint8_t page = (dp_cr_ >> 6) & 0x03u;
  if (page == 0u) {
    switch (reg) {
      case 0x01u: return dp_pstart_;
      case 0x02u: return dp_pstop_;
      case 0x03u: return dp_bnry_;
      case 0x04u: return dp_tsr_;
      case 0x05u: return 0x00u;     // NCR (0 collisions)
      case 0x06u: return dp_tpsr_;
      case 0x07u: return dp_isr_;
      case 0x08u: return static_cast<uint8_t>(dp_rsar_ & 0xFFu);
      case 0x09u: return static_cast<uint8_t>(dp_rsar_ >> 8);
      case 0x0Au: return 0x50u;     // RTL8019ID0 ('P')
      case 0x0Bu: return 0x70u;     // RTL8019ID1 ('p')
      case 0x0Cu: return dp_rsr_;
      case 0x0Du: return 0x00u;     // CNTR0
      case 0x0Eu: return 0x00u;     // CNTR1
      case 0x0Fu: return dp_imr_;
    }
  } else if (page == 1u) {
    if (reg >= 0x01u && reg <= 0x06u) return mac_[reg - 1u];
    if (reg == 0x07u) return dp_curr_;
    if (reg >= 0x08u && reg <= 0x0Fu) return dp_mar_[reg - 8u];
  } else if (page == 2u) {
    switch (reg) {
      case 0x01u: return dp_pstart_;
      case 0x02u: return dp_pstop_;
      case 0x03u: return dp_bnry_;
      case 0x04u: return dp_tpsr_;
      case 0x0Cu: return dp_rcr_;
      case 0x0Du: return dp_tcr_;
      case 0x0Eu: return dp_dcr_;
      case 0x0Fu: return dp_imr_;
    }
  } else if (page == 3u) {
    // Realtek RTL8019AS Page 3 registers (CONFIG0..3, 8019ID0/1)
    if (reg == 0x03u) return 0x00u;  // CONFIG0 (10BaseT link OK)
    if (reg == 0x04u) return 0x80u;  // CONFIG1
    if (reg == 0x06u) return 0x40u;  // CONFIG3 (Full Duplex)
    if (reg == 0x0Au) return 0x50u;  // 8019ID0
    if (reg == 0x0Bu) return 0x70u;  // 8019ID1
  }
  return 0;
}

void NetworkCard::dp8390_reg_write(uint8_t reg, uint8_t val) {
  reg &= 0x1Fu;
  if (reg >= 0x10u && reg <= 0x17u) {
    if (!sram_.empty()) {
      sram_[dp_rsar_ % sram_.size()] = val;
    }
    ++dp_rsar_;
    if (dp_rbcr_ > 0 && --dp_rbcr_ == 0) {
      dp_isr_ |= 0x40u;  // RDC (Remote DMA Complete)
    }
    return;
  }
  if (reg >= 0x18u) {
    dp_isr_ |= 0x80u;
    return;
  }
  if (reg == 0x00u) {
    dp_cr_ = val;
    if ((val & 0x01u) == 0 && (val & 0x02u) != 0) {
      dp_isr_ &= ~0x80u;  // STA clears RST
    }
    if ((val & 0x38u) == 0x10u || (val & 0x38u) == 0x08u) {
      dp_isr_ |= 0x40u;   // Remote DMA ready/complete
    }
    if (val & 0x04u) {    // TXP (Transmit Packet)
      uint16_t len = tx_len_ ? tx_len_ : 64u;
      if (!sram_.empty()) {
        size_t tx_off = (static_cast<size_t>(dp_tpsr_) << 8) % sram_.size();
        std::vector<uint8_t> pkt(len, 0);
        for (size_t i = 0; i < len; ++i) {
          pkt[i] = sram_[(tx_off + i) % sram_.size()];
        }
        dp_tsr_ = 0x01u;  // PTX (Transmit OK)
        transmit_frame(pkt.data(), pkt.size());
      }
      dp_cr_ &= ~0x04u;
    }
    return;
  }
  uint8_t page = (dp_cr_ >> 6) & 0x03u;
  if (page == 0u) {
    switch (reg) {
      case 0x01u: dp_pstart_ = val; break;
      case 0x02u: dp_pstop_ = val; break;
      case 0x03u: dp_bnry_ = val; break;
      case 0x04u: dp_tpsr_ = val; break;
      case 0x05u: tx_len_ = (tx_len_ & 0xFF00u) | val; break;
      case 0x06u: tx_len_ = (tx_len_ & 0x00FFu) | (static_cast<uint16_t>(val) << 8); break;
      case 0x07u: dp_isr_ &= ~val; break;  // Write 1s to clear ISR bits
      case 0x08u: dp_rsar_ = (dp_rsar_ & 0xFF00u) | val; break;
      case 0x09u: dp_rsar_ = (dp_rsar_ & 0x00FFu) | (static_cast<uint16_t>(val) << 8); break;
      case 0x0Au: dp_rbcr_ = (dp_rbcr_ & 0xFF00u) | val; break;
      case 0x0Bu: dp_rbcr_ = (dp_rbcr_ & 0x00FFu) | (static_cast<uint16_t>(val) << 8); break;
      case 0x0Cu: dp_rcr_ = val; break;
      case 0x0Du: dp_tcr_ = val; break;
      case 0x0Eu: dp_dcr_ = val; break;
      case 0x0Fu: dp_imr_ = val; break;
    }
  } else if (page == 1u) {
    if (reg >= 0x01u && reg <= 0x06u) mac_[reg - 1u] = val;
    else if (reg == 0x07u) dp_curr_ = val;
    else if (reg >= 0x08u && reg <= 0x0Fu) dp_mar_[reg - 8u] = val;
  }
}

void NetworkCard::receive_frame(const uint8_t* data, size_t len) {
  if (!enabled() || !data || len == 0) return;
  size_t clamped = std::min<size_t>(len, 1518u);
  last_rx_.assign(data, data + clamped);
  size_t rx_off = sram_.size() / 2;
  if (rx_off + clamped <= sram_.size()) {
    std::memcpy(sram_.data() + rx_off, data, clamped);
  }
  // Deliver into Am7990 LANCE RX descriptor ring if configured
  lance_deliver_rx_ring(data, clamped);

  // Deliver into DP8390 / RTL8019AS NE2000 RX page ring if PSTOP > PSTART
  if (!sram_.empty() && dp_pstop_ > dp_pstart_ && dp_curr_ >= dp_pstart_ && dp_curr_ < dp_pstop_) {
    size_t total_ring_bytes = 4u + clamped + 4u;  // 4B DP8390 header + frame + 4B FCS
    uint8_t pages_needed = static_cast<uint8_t>((total_ring_bytes + 255u) >> 8);
    uint8_t next_pg = static_cast<uint8_t>(dp_curr_ + pages_needed);
    while (next_pg >= dp_pstop_) {
      next_pg = static_cast<uint8_t>(dp_pstart_ + (next_pg - dp_pstop_));
    }
    size_t ring_base = (static_cast<size_t>(dp_curr_) << 8) % sram_.size();
    uint16_t pkt_len_with_fcs = static_cast<uint16_t>(clamped + 4u);
    sram_[(ring_base + 0) % sram_.size()] = 0x01u;  // RSR = PRX (Packet Received Intact)
    sram_[(ring_base + 1) % sram_.size()] = next_pg;
    sram_[(ring_base + 2) % sram_.size()] = static_cast<uint8_t>(pkt_len_with_fcs & 0xFFu);
    sram_[(ring_base + 3) % sram_.size()] = static_cast<uint8_t>(pkt_len_with_fcs >> 8);
    for (size_t i = 0; i < clamped; ++i) {
      size_t page_off = 4u + i;
      uint8_t pg = static_cast<uint8_t>(dp_curr_ + (page_off >> 8));
      while (pg >= dp_pstop_) pg = static_cast<uint8_t>(dp_pstart_ + (pg - dp_pstop_));
      size_t dst_idx = ((static_cast<size_t>(pg) << 8) | (page_off & 0xFFu)) % sram_.size();
      sram_[dst_idx] = data[i];
    }
    dp_curr_ = next_pg;
    dp_rsr_ = 0x01u;
  }

  // Deliver into SMC COM9026 ARCNET RX page
  if ((card_id_ == 1 || card_id_ == 4 || card_id_ == 5) && sram_.size() >= 2048u) {
    size_t pg_off = static_cast<size_t>(arc_rx_page_ & 3u) * 512u;
    size_t cp = std::min<size_t>(clamped, 512u);
    std::memcpy(sram_.data() + pg_off, data, cp);
    arc_status_ |= 0x80u;  // RI = 1 (Packet Received)
  }

  rx_len_ = static_cast<uint16_t>(clamped);
  ++rx_packets_;
  csr0_ |= 0x0480u;  // RINT | INTR
  dp_isr_ |= 0x01u;  // PRX (Packet Received)
}

bool NetworkCard::autoconfig_read(uint32_t addr, uint8_t& val) const {
  if (!enabled() || configured_) return false;
  const NetworkCardInfo* inf = info();
  if (inf && inf->bus_class == 5) return false;  // PCMCIA cards map in PCMCIA space, not Zorro AutoConfig
  uint32_t off = addr & 0xFFu;
  // Expose MAC address / serial number in AutoConfig er_serno ($18..$24) as on Commodore A2065 / Ariadne / X-Surf
  if ((off & ~3u) == 0x18u) { val = ac_nib(addr, mac_[2]); return true; }
  if ((off & ~3u) == 0x1Cu) { val = ac_nib(addr, mac_[3]); return true; }
  if ((off & ~3u) == 0x20u) { val = ac_nib(addr, mac_[4]); return true; }
  if ((off & ~3u) == 0x24u) { val = ac_nib(addr, mac_[5]); return true; }
  return std_autoconfig_read(addr, er_type_, prod_id_, er_flags_, manuf_id_, val);
}

bool NetworkCard::autoconfig_write(uint32_t addr, uint8_t val) {
  if (!enabled() || configured_) return false;
  const NetworkCardInfo* inf = info();
  if (inf && inf->bus_class == 5) return false;
  uint32_t off = addr & 0xFFu;
  if (off == 0x44u) {
    cfg_hi_ = val;
    if (z3_mode_) {
      base_addr_ = (static_cast<uint32_t>(cfg_hi_) << 24) | (static_cast<uint32_t>(cfg_lo_) << 16);
      if (base_addr_ >= 0x10000000u) configured_ = true;
    }
    return true;
  }
  if (off == 0x45u || off == 0x46u) {
    cfg_lo_ = (cfg_lo_ & 0x0Fu) | (val & 0xF0u);
    return true;
  }
  if (off == 0x48u) {
    if (z3_mode_) {
      if (val >= 0x10u) {
        base_addr_ = static_cast<uint32_t>(val) << 24;
        configured_ = true;
      } else {
        cfg_lo_ = (cfg_lo_ & 0x0Fu) | (val & 0xF0u);
      }
    } else {
      base_addr_ = static_cast<uint32_t>(val) << 16;
      configured_ = true;
    }
    return true;
  }
  if (off == 0x4Au) {
    cfg_lo_ = (cfg_lo_ & 0xF0u) | ((val >> 4) & 0x0Fu);
    return true;
  }
  if (off == 0x4Cu || off == 0x4Eu) {
    base_addr_ = 0;
    configured_ = true;
    return true;
  }
  return true;
}

bool NetworkCard::mem_read8(uint32_t addr, uint8_t& val) {
  if (!enabled()) return false;
  uint32_t eff_base = configured_ ? base_addr_ : 0u;
  const NetworkCardInfo* inf = info();
  if (inf && inf->bus_class == 5) {
    if (addr >= 0x00A20000u && addr < 0x00A30000u) eff_base = 0x00A20000u;  // PCMCIA I/O window
    else if (addr >= 0x00600000u && addr < 0x00610000u) eff_base = 0x00600000u;  // PCMCIA Common Memory window
  }
  if (eff_base == 0 || addr < eff_base || addr >= eff_base + 0x10000u) return false;
  uint32_t off = addr - eff_base;

  // Station MAC Address PROM at +$0010..+$0015 (when Page 0 is not doing Remote DMA),
  // +$0360..+$036B (Ariadne even bytes), +$7F00..+$7F05, and +$FFE0..+$FFEB (Hydra/ANet/EB920)
  if (off >= 0x7F00u && off < 0x7F06u) { val = mac_[off - 0x7F00u]; return true; }
  if (off >= 0x0360u && off < 0x036Cu) { val = mac_[(off - 0x0360u) >> 1]; return true; }
  if (off >= 0x0010u && off < 0x0016u && dp_rbcr_ == 0) { val = mac_[off - 0x0010u]; return true; }

  // Host Network Mapping & Packet Telemetry Registers (+$0018..+$0037)
  if (off == 0x0018u) { val = arc_id_; return true; }
  if (off == 0x0019u) { val = arc_status_; return true; }
  if (off == 0x0020u) { val = static_cast<uint8_t>(tx_packets_ & 0xFFu); return true; }
  if (off == 0x0021u) { val = static_cast<uint8_t>(rx_packets_ & 0xFFu); return true; }
  if (off == 0x0022u) { val = static_cast<uint8_t>(rx_len_ >> 8); return true; }
  if (off == 0x0023u) { val = static_cast<uint8_t>(rx_len_ & 0xFFu); return true; }
  if (off == 0x0024u) { val = host_bridged_ ? 0x01u : 0x00u; return true; }
  if (off == 0x0025u) { val = static_cast<uint8_t>(card_id_); return true; }
  if (off >= 0x0028u && off < 0x002Cu) {
    val = static_cast<uint8_t>((host_ip_ >> ((3u - (off - 0x0028u)) * 8u)) & 0xFFu);
    return true;
  }
  if (off >= 0x002Cu && off < 0x0030u) {
    val = static_cast<uint8_t>((guest_ip_ >> ((3u - (off - 0x002Cu)) * 8u)) & 0xFFu);
    return true;
  }
  if (off >= 0x0030u && off < 0x0034u) {
    val = static_cast<uint8_t>((gateway_ip_ >> ((3u - (off - 0x0030u)) * 8u)) & 0xFFu);
    return true;
  }
  if (off >= 0x0034u && off < 0x0038u) {
    val = static_cast<uint8_t>((host_dns_ip_ >> ((3u - (off - 0x0034u)) * 8u)) & 0xFFu);
    return true;
  }

  // DP8390 / RTL8019AS NE2000 / AX88796 Register Windows:
  // - Direct +$0000..+$0017
  // - Ariadne II +$0300..+$032F (even addresses)
  // - X-Surf / X-Surf 2 / X-Surf 3 / X-Surf 100 +$0800..+$083F and +$0C00..+$0C3F
  // - Hydra AmigaNet / GVP ANet / ASDG EB920 +$FFE0..+$FFFF (even addresses)
  if (off < 0x0018u) {
    val = dp8390_reg_read(static_cast<uint8_t>(off));
    return true;
  }
  if (off >= 0x0300u && off < 0x0330u) {
    val = dp8390_reg_read(static_cast<uint8_t>((off - 0x0300u) >> 1));
    return true;
  }
  if (off >= 0x0800u && off < 0x0840u) {
    val = dp8390_reg_read(static_cast<uint8_t>((off - 0x0800u) >> 1));
    return true;
  }
  if (off >= 0x0C00u && off < 0x0C40u) {
    val = dp8390_reg_read(static_cast<uint8_t>((off - 0x0C00u) >> 1));
    return true;
  }
  if (off >= 0xFFE0u && off <= 0xFFFFu) {
    val = dp8390_reg_read(static_cast<uint8_t>((off - 0xFFE0u) >> 1));
    return true;
  }

  // AMD Am7990 LANCE RDP & RAP at +$4000..+$4003 (A2065/AE2000/ConneXion) and +$0370..+$0373 (Ariadne)
  if ((off >= 0x4000u && off < 0x4004u) || (off >= 0x0370u && off < 0x0374u)) {
    uint16_t w = 0;
    mem_read16(addr & ~1u, w);
    val = (addr & 1u) ? static_cast<uint8_t>(w) : static_cast<uint8_t>(w >> 8);
    return true;
  }

  // Optional Boot ROM window at +$1000..+$3FFF
  if (!rom_.empty() && off >= 0x1000u && off < 0x1000u + std::min<size_t>(rom_.size(), 0x3000u)) {
    val = rom_[off - 0x1000u];
    return true;
  }

  // Shared Packet Buffer SRAM at +$8000..+$FFFF (32 KB window mapped to onboard SRAM)
  if (off >= 0x8000u && !sram_.empty()) {
    val = sram_[(off - 0x8000u) % sram_.size()];
    return true;
  }
  val = 0;
  return true;
}

bool NetworkCard::mem_write8(uint32_t addr, uint8_t val) {
  if (!enabled()) return false;
  uint32_t eff_base = configured_ ? base_addr_ : 0u;
  const NetworkCardInfo* inf = info();
  if (inf && inf->bus_class == 5) {
    if (addr >= 0x00A20000u && addr < 0x00A30000u) eff_base = 0x00A20000u;
    else if (addr >= 0x00600000u && addr < 0x00610000u) eff_base = 0x00600000u;
  }
  if (eff_base == 0 || addr < eff_base || addr >= eff_base + 0x10000u) return false;
  uint32_t off = addr - eff_base;

  if (off >= 0x0010u && off < 0x0016u && dp_rbcr_ == 0) {
    mac_[off - 0x0010u] = val;
    return true;
  }
  if (off == 0x0018u) { arc_id_ = val; return true; }
  if (off == 0x0019u) {
    // SMC COM9026 ARCNET Command Port
    uint8_t cmd = val & 0x07u;
    if (cmd == 0x03u) {  // Enable Transmit from page f
      arc_tx_page_ = (val >> 3) & 0x03u;
      if (sram_.size() >= 2048u) {
        size_t pg_off = static_cast<size_t>(arc_tx_page_) * 512u;
        uint8_t off_b = sram_[pg_off + 2];
        size_t pay_len = (off_b > 0 && off_b < 512u) ? (512u - off_b) : 64u;
        transmit_frame(sram_.data() + pg_off, std::min<size_t>(6u + pay_len, 512u));
      }
      arc_status_ |= 0x01u;  // TA = 1
    } else if (cmd == 0x04u) {  // Enable Receive to page f
      arc_rx_page_ = (val >> 3) & 0x03u;
    } else if (cmd == 0x06u) {  // Clear POR / RECON flags
      arc_status_ &= ~0x14u;
    }
    return true;
  }

  // Direct SANA-II Doorbell at +$0026..+$0027: writing length triggers immediate TX from sram_[0]
  if (off == 0x0026u) { tx_len_ = (tx_len_ & 0x00FFu) | (static_cast<uint16_t>(val) << 8); return true; }
  if (off == 0x0027u) {
    tx_len_ = (tx_len_ & 0xFF00u) | val;
    uint16_t len = tx_len_ ? tx_len_ : 60u;
    if (!sram_.empty()) {
      std::vector<uint8_t> pkt(sram_.begin(), sram_.begin() + std::min<size_t>(len, sram_.size()));
      transmit_frame(pkt.data(), pkt.size());
    }
    return true;
  }

  if (off < 0x0018u) {
    dp8390_reg_write(static_cast<uint8_t>(off), val);
    return true;
  }
  if (off >= 0x0300u && off < 0x0330u) {
    dp8390_reg_write(static_cast<uint8_t>((off - 0x0300u) >> 1), val);
    return true;
  }
  if (off >= 0x0800u && off < 0x0840u) {
    dp8390_reg_write(static_cast<uint8_t>((off - 0x0800u) >> 1), val);
    return true;
  }
  if (off >= 0x0C00u && off < 0x0C40u) {
    dp8390_reg_write(static_cast<uint8_t>((off - 0x0C00u) >> 1), val);
    return true;
  }
  if (off >= 0xFFE0u && off <= 0xFFFFu) {
    dp8390_reg_write(static_cast<uint8_t>((off - 0xFFE0u) >> 1), val);
    return true;
  }

  if (off >= 0x8000u && !sram_.empty()) {
    sram_[(off - 0x8000u) % sram_.size()] = val;
    return true;
  }
  return true;
}

bool NetworkCard::mem_read16(uint32_t addr, uint16_t& val) {
  if (!enabled()) return false;
  uint32_t eff_base = configured_ ? base_addr_ : 0u;
  const NetworkCardInfo* inf = info();
  if (inf && inf->bus_class == 5) {
    if (addr >= 0x00A20000u && addr < 0x00A30000u) eff_base = 0x00A20000u;
    else if (addr >= 0x00600000u && addr < 0x00610000u) eff_base = 0x00600000u;
  }
  if (eff_base == 0 || addr < eff_base || addr + 1 >= eff_base + 0x10000u) return false;
  uint32_t off = addr - eff_base;
  if (off == 0x4000u || off == 0x0370u) {  // Am7990 LANCE RDP
    switch (rap_ & 3u) {
      case 0: val = csr0_; break;
      case 1: val = csr1_; break;
      case 2: val = csr2_; break;
      case 3: val = csr3_; break;
    }
    return true;
  }
  if (off == 0x4002u || off == 0x0372u) {  // Am7990 LANCE RAP
    val = rap_;
    return true;
  }
  uint8_t hi = 0, lo = 0;
  if (!mem_read8(addr, hi)) return false;
  mem_read8(addr + 1, lo);
  val = static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
  return true;
}

bool NetworkCard::mem_write16(uint32_t addr, uint16_t val) {
  if (!enabled()) return false;
  uint32_t eff_base = configured_ ? base_addr_ : 0u;
  const NetworkCardInfo* inf = info();
  if (inf && inf->bus_class == 5) {
    if (addr >= 0x00A20000u && addr < 0x00A30000u) eff_base = 0x00A20000u;
    else if (addr >= 0x00600000u && addr < 0x00610000u) eff_base = 0x00600000u;
  }
  if (eff_base == 0 || addr < eff_base || addr + 1 >= eff_base + 0x10000u) return false;
  uint32_t off = addr - eff_base;
  if (off == 0x4000u || off == 0x0370u) {  // Am7990 LANCE RDP
    switch (rap_ & 3u) {
      case 0: {
        // Clear write-one-to-clear interrupt flags (BABL, CERR, MISS, MERR, RINT, TINT, IDON)
        csr0_ &= ~(val & 0x7F00u);
        csr0_ = (csr0_ & ~0x0040u) | (val & 0x0040u);  // INEA
        if (val & 0x0004u) csr0_ = 0x0004u;            // STOP
        if (val & 0x0001u) {                           // INIT -> parse Init Block, set IDON | INTR
          lance_parse_init_block();
          csr0_ |= 0x0180u;
        }
        if (val & 0x0002u) {                           // STRT -> TXON | RXON
          csr0_ = (csr0_ & ~0x0004u) | 0x0032u;
          lance_service_tx_ring();
        }
        if (val & 0x0008u) {                           // TDMD (Transmit Demand)
          if (!lance_service_tx_ring()) {
            uint16_t len = tx_len_ ? tx_len_ : 64u;
            if (!sram_.empty()) {
              std::vector<uint8_t> pkt(sram_.begin(), sram_.begin() + std::min<size_t>(len, sram_.size()));
              transmit_frame(pkt.data(), pkt.size());
            }
          }
        }
        break;
      }
      case 1: csr1_ = val; break;
      case 2: csr2_ = val; break;
      case 3: csr3_ = val; break;
    }
    return true;
  }
  if (off == 0x4002u || off == 0x0372u) {  // Am7990 LANCE RAP
    rap_ = val & 3u;
    return true;
  }
  if (!mem_write8(addr, static_cast<uint8_t>(val >> 8))) return false;
  mem_write8(addr + 1, static_cast<uint8_t>(val));
  return true;
}


// ============================================================================
// Unified Amiga Storage (SCSI / IDE / MFM / Floppy) Expansion Card Emulation
// (All 228 Cards from https://amiga.resource.cx/dir/scsi)
// ============================================================================

namespace {

static const StorageCardInfo kStorageCardTable[StorageCard::kCardCount] = {
    {1, "apollo2000", "Apollo 2000", "3-State", 1992,
     "SCSI 2 and IDE controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     8738u, 11u, "SCSI-Apollo.device",
     "drivers/scsi_apollo2000_install.adf", "manuals/scsi_apollo2000_manual.txt", "manuals/Apollo2000.pdf", "drivers/ApolloInstall-50.dms", "roms/harddrive/3-State Apollo 500_2000.bin"},
    {2, "apollo500", "Apollo 500", "3-State", 1992,
     "SCSI 2 and IDE controller", "side expansion port", "A500", 0x002u,
     8738u, 11u, "SCSI-Apollo.device",
     "drivers/scsi_apollo500_install.adf", "manuals/scsi_apollo500_manual.txt", "", "drivers/ApolloInstall-50.dms", "roms/harddrive/3-State Apollo 500_2000.bin"},
    {3, "apollo2000at", "Apollo AT2000", "3-State", 1992,
     "IDE controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     8738u, 34u, "AT-Apollo.device",
     "drivers/scsi_apollo2000at_install.adf", "manuals/scsi_apollo2000at_manual.txt", "", "drivers/ApolloInstall-50.dms", "roms/harddrive/3-State Apollo 500_2000.bin"},
    {4, "apollo500at", "Apollo AT500", "3-State", 1992,
     "IDE controller", "side expansion port", "A500", 0x002u,
     8738u, 34u, "AT-Apollo.device",
     "drivers/scsi_apollo500at_install.adf", "manuals/scsi_apollo500at_manual.txt", "", "drivers/ApolloInstall-50.dms", "roms/harddrive/3-State Apollo 500_2000.bin"},
    {5, "apollo1200", "Apollo 1200", "ACT Elektronik", 1994,
     "SCSI 2 controller", "trapdoor slot", "A1200", 0x008u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_apollo1200_install.adf", "manuals/scsi_apollo1200_manual.txt", "", "", "roms/accelerator/Apollo_12xx_v560.bin"},
    {6, "apolloscsi", "Apollo SCSI", "ACT Elektronik", 1995,
     "SCSI 2 Controller", "special (see text),", "A1200", 0x008u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_apolloscsi_install.adf", "manuals/scsi_apolloscsi_manual.txt", "manuals/Apollo2000.pdf", "", "roms/accelerator/Apollo_12xx_v560.bin"},
    {7, "anticlick", "Anti-Click Board", "AddXtra", 1991,
     "Floppy Drive Anti-Click Adapter", "34-pin internal floppy header", "A500", 0x002u,
     2017u, 11u, "trackdisk.device",
     "drivers/scsi_anticlick_install.adf", "manuals/scsi_anticlick_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {8, "nexus", "Nexus", "Advanced Storage Systems", 1990,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2102u, 1u, "scsi.device",
     "drivers/scsi_nexus_install.adf", "manuals/scsi_nexus_manual.txt", "manuals/Nexus.pdf", "drivers/Nexus-101.dms", "roms/harddrive/Preferred Technologies Nexus.bin"},
    {9, "alcompomti", "Hard-Disk Interface", "Alcomp", 1988,
     "OMTI controller", "side expansion port Zorro II", "A500, A1000 A2000, A3000, A4000", 0x073u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_alcompomti_install.adf", "manuals/scsi_alcompomti_manual.txt", "manuals/AlcompOMTI.pdf", "", "roms/a2090a.rom"},
    {10, "alcompscsi", "SCSI Interface", "Alcomp", 1990,
     "SCSI 2 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_alcompscsi_install.adf", "manuals/scsi_alcompscsi_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {11, "alfapower", "AlfaPower", "Alfa Data / BSC", 1992,
     "IDE controller", "side expansion port", "A500", 0x002u,
     2092u, 6u, "scsi.device",
     "drivers/scsi_alfapower_install.adf", "manuals/scsi_alfapower_manual.txt", "manuals/BSC-HD.pdf", "drivers/AlfaPower-24.dms", "roms/harddrive/AlfaPowerPlus v8.3.bin"},
    {12, "alfapowerplus", "AlfaPower Plus", "Alfa Data / BSC", 1993,
     "IDE controller", "side expansion port", "A500", 0x002u,
     2092u, 6u, "scsi.device",
     "drivers/scsi_alfapowerplus_install.adf", "manuals/scsi_alfapowerplus_manual.txt", "", "drivers/AlfaPower-24.dms", "roms/harddrive/AlfaPowerPlus v8.3.bin"},
    {13, "ahsfilecard", "Filecard 2000", "Amegas Hard- & Software", 1990,
     "ST-506 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_ahsfilecard_install.adf", "manuals/scsi_ahsfilecard_manual.txt", "", "", "roms/a2090a.rom"},
    {14, "qdrive", "Q-Drive 1241", "Amiga Technologies", 1995,
     "CD-ROM drive", "PCMCIA", "A600, A1200", 0x00Cu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_qdrive_install.adf", "manuals/scsi_qdrive_manual.txt", "", "drivers/Q-Drive-Boot.dms", "roms/harddrive/Archos Overdrive HD v5.0.bin"},
    {15, "scsitv", "SCSI-TV & SCSI-TV/570", "AmiTrix Development", 1994,
     "SCSI controller", "special (see text)", "A500, CDTV", 0x082u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_scsitv_install.adf", "manuals/scsi_scsitv_manual.txt", "", "drivers/SCSI-TV-1.dms", "roms/cdtv_scsi.rom"},
    {16, "amdrive", "AMDrive", "Applied Systems Development", 1989,
     "SCSI / IDE Controller", "side expansion port", "A500", 0x002u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_amdrive_install.adf", "manuals/scsi_amdrive_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {17, "add2000", "ADD-2000", "Archos", 1991,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     8498u, 11u, "scsi.device",
     "drivers/scsi_add2000_install.adf", "manuals/scsi_add2000_manual.txt", "", "drivers/ADD500_ADD2000.dms", "roms/harddrive/Archos_ADD-500_v1.21.rom"},
    {18, "add500", "ADD-500", "Archos", 1991,
     "SCSI controller", "side expansion port", "A500", 0x002u,
     8498u, 11u, "scsi.device",
     "drivers/scsi_add500_install.adf", "manuals/scsi_add500_manual.txt", "", "drivers/ADD500_ADD2000.dms", "roms/harddrive/Archos_ADD-500_v1.21.rom"},
    {19, "amiquest", "AmiQuest", "Archos", 1994,
     "IDE Controller", "PCMCIA", "A600, A1200", 0x00Cu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_amiquest_install.adf", "manuals/scsi_amiquest_manual.txt", "manuals/OverDrive_AmiQuest.pdf", "drivers/Archos-OverDrive_AmiQuest.dms", "roms/harddrive/Archos Overdrive HD v5.0.bin"},
    {20, "overdrivecd", "OverDrive CD", "Archos", 1994,
     "CD-ROM Drive", "PCMCIA", "A600, A1200", 0x00Cu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_overdrivecd_install.adf", "manuals/scsi_overdrivecd_manual.txt", "manuals/OverdriveCD.pdf", "drivers/OverCD-07.dms", "roms/harddrive/Archos Overdrive HD v5.0.bin"},
    {21, "overdrivehd", "OverDrive HD", "Archos", 1994,
     "IDE Controller", "PCMCIA", "A600, A1200", 0x00Cu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_overdrivehd_install.adf", "manuals/scsi_overdrivehd_manual.txt", "manuals/OverDrive_AmiQuest.pdf", "drivers/Archos-OverDrive_AmiQuest.dms", "roms/harddrive/Archos Overdrive HD v5.0.bin"},
    {22, "addhard", "AddHard", "Ashcom Design & Developments", 1991,
     "SCSI Host Adapter", "side expansion port", "A500", 0x002u,
     2112u, 48u, "ADD_SCSI.device",
     "drivers/scsi_addhard_install.adf", "manuals/scsi_addhard_manual.txt", "", "", "roms/harddrive/Ashcom AddHard v2.0.bin"},
    {23, "accessx2000", "AccessX 2000", "Breitfeld Computersysteme", 1993,
     "IDE Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2126u, 1u, "scsi.device",
     "drivers/scsi_accessx2000_install.adf", "manuals/scsi_accessx2000_manual.txt", "", "drivers/AccessX-20.dms", "roms/harddrive/AccessX 2000.bin"},
    {24, "accessx500", "AccessX 500", "Breitfeld Computersysteme", 1993,
     "IDE Controller", "side expansion port", "A500", 0x002u,
     2126u, 1u, "scsi.device",
     "drivers/scsi_accessx500_install.adf", "manuals/scsi_accessx500_manual.txt", "", "drivers/AccessX-20.dms", "roms/harddrive/AccessX 2000.bin"},
    {25, "atbus2008", "AT-Bus 2008", "BSC / Alfa Data", 1992,
     "IDE controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2049u, 6u, "scsi.device",
     "drivers/scsi_atbus2008_install.adf", "manuals/scsi_atbus2008_manual.txt", "manuals/BSC-HD.pdf", "drivers/ATBus2008.dms", "roms/harddrive/AlfaPowerPlus v8.3.bin"},
    {26, "atbus508", "AT-Bus 508", "BSC", 1992,
     "IDE controller", "side expansion port", "A500", 0x002u,
     2049u, 6u, "scsi.device",
     "drivers/scsi_atbus508_install.adf", "manuals/scsi_atbus508_manual.txt", "manuals/BSC-HD.pdf", "drivers/AT-Bus_508-35.dms", "roms/harddrive/AlfaPowerPlus v8.3.bin"},
    {27, "cd1200", "CD1200", "BSC / Alfa Data", 1994,
     "CD-ROM controller", "PCMCIA", "A600, A1200", 0x00Cu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_cd1200_install.adf", "manuals/scsi_cd1200_manual.txt", "", "drivers/CD1200-27.dms", "roms/harddrive/AlfaPowerPlus v8.3.bin"},
    {28, "cd1200plus", "CD1200+", "BSC / Alfa Data", 1991,
     "CD-ROM controller", "PCMCIA", "A600, A1200", 0x00Cu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_cd1200plus_install.adf", "manuals/scsi_cd1200plus_manual.txt", "", "drivers/CD1200Plus-27.dms", "roms/harddrive/AlfaPowerPlus v8.3.bin"},
    {29, "oktagon2000", "Oktagon 2000 & 2008", "BSC / Alfa Data", 1991,
     "SCSI 2 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2049u, 5u, "oktagon.device",
     "drivers/scsi_oktagon2000_install.adf", "manuals/scsi_oktagon2000_manual.txt", "manuals/BSC-HD.pdf", "drivers/BSC_GigaMem-20.dms", "roms/harddrive/Oktagon_2008_v6.12.bin"},
    {30, "oktagon500", "Oktagon 500 & 508", "BSC / Alfa Data", 1991,
     "SCSI 2 controller", "side expansion port", "A500", 0x002u,
     2049u, 4u, "oktagon.device",
     "drivers/scsi_oktagon500_install.adf", "manuals/scsi_oktagon500_manual.txt", "manuals/BSC-HD.pdf", "drivers/BSC_GigaMem-20.dms", "roms/harddrive/Oktagon_2008_v6.12.bin"},
    {31, "tandem", "Tandem", "BSC", 1993,
     "CD-ROM and IDE controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2092u, 24u, "scsi.device",
     "drivers/scsi_tandem_install.adf", "manuals/scsi_tandem_manual.txt", "manuals/Tandem.pdf", "drivers/TandemCD-3715.dms", "roms/harddrive/AlfaPowerPlus v8.3.bin"},
    {32, "paljrmfm", "PAL & PAL Jr HD Controller", "Byte by Byte", 1987,
     "SCSI and ST-506 controller", "Zorro I", "A1000", 0x001u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_paljrmfm_install.adf", "manuals/scsi_paljrmfm_manual.txt", "", "", "roms/a2090a.rom"},
    {33, "omtiadapter", "OMTI-Adapter", "C't", 1989,
     "MFM controller", "side expansion port Zorro II", "A500, A1000 A2000, A3000, A4000", 0x073u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_omtiadapter_install.adf", "manuals/scsi_omtiadapter_manual.txt", "", "", "roms/a2090a.rom"},
    {34, "cltd1000", "A1000 SCSI", "C-Ltd.", 1987,
     "SCSI Controller", "side expansion port", "A1000", 0x001u,
     1004u, 12u, "CLtd.device",
     "drivers/scsi_cltd1000_install.adf", "manuals/scsi_cltd1000_manual.txt", "manuals/C-Ltd_SCSI_Adapters.pdf", "drivers/C-Ltd_ScsiDos-30.dms", "roms/harddrive/C-Ltd Kronos.bin"},
    {35, "cltd2000", "A2000 SCSI", "C-Ltd.", 1987,
     "SCSI Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     1004u, 12u, "CLtd.device",
     "drivers/scsi_cltd2000_install.adf", "manuals/scsi_cltd2000_manual.txt", "manuals/C-Ltd_SCSI_Adapters.pdf", "drivers/C-Ltd_ScsiDos-30.dms", "roms/harddrive/C-Ltd Kronos.bin"},
    {36, "cltd500", "A500 SCSI", "C-Ltd.", 1987,
     "SCSI Controller", "side expansion port", "A500", 0x002u,
     1004u, 12u, "CLtd.device",
     "drivers/scsi_cltd500_install.adf", "manuals/scsi_cltd500_manual.txt", "manuals/C-Ltd_SCSI_Adapters.pdf", "drivers/C-Ltd_ScsiDos-30.dms", "roms/guru/gururomgvp.bin"},
    {37, "kronos", "Kronos", "C-Ltd.", 1989,
     "SCSI Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     1004u, 4u, "scsi.device",
     "drivers/scsi_kronos_install.adf", "manuals/scsi_kronos_manual.txt", "manuals/C-Ltd_SCSI_Adapters.pdf", "drivers/Kronos.bin", "roms/guru/gururomgvp.bin"},
    {38, "kronos1000", "Kronos 1000", "C-Ltd.", 1989,
     "SCSI Controller", "side expansion port", "A1000", 0x001u,
     1004u, 4u, "scsi.device",
     "drivers/scsi_kronos1000_install.adf", "manuals/scsi_kronos1000_manual.txt", "manuals/C-Ltd_SCSI_Adapters.pdf", "drivers/Kronos_Autoboot-30.dms", "roms/guru/gururomgvp.bin"},
    {39, "malibu", "Malibu", "California Access", 1990,
     "SCSI Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2021u, 1u, "Malibu.device",
     "drivers/scsi_malibu_install.adf", "manuals/scsi_malibu_manual.txt", "", "drivers/Malibu-10.dms", "roms/harddrive/California Access Malibu v1.0.bin"},
    {40, "combitecautoboot", "AutoBoot 1.2 Card", "Combitec", 1989,
     "Autobooter", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_combitecautoboot_install.adf", "manuals/scsi_combitecautoboot_manual.txt", "manuals/Combitec_AutoBoot-Karte.pdf", "drivers/Combitec_AutoBoot-10.dms", "roms/guru/gururomgvp.bin"},
    {41, "hd20a2000", "HD 20 A (A2000)", "Combitec", 1990,
     "RLL / ST-506 Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_hd20a2000_install.adf", "manuals/scsi_hd20a2000_manual.txt", "", "", "roms/a2090a.rom"},
    {42, "hd20a500", "HD 20 A (A500)", "Combitec", 1989,
     "SCSI / IDE Controller", "side expansion port", "A500", 0x002u,
     49160u, 42u, "scsi.device",
     "drivers/scsi_hd20a500_install.adf", "manuals/scsi_hd20a500_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {43, "a2090", "A2090", "Commodore", 1987,
     "SCSI and ST-506 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     514u, 1u, "scsi.device",
     "drivers/scsi_a2090_install.adf", "manuals/scsi_a2090_manual.txt", "", "drivers/A2090.dms", "roms/a2090a.rom"},
    {44, "a2090a", "A2090A", "Commodore", 1988,
     "SCSI and ST-506 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     514u, 1u, "scsi.device",
     "drivers/scsi_a2090a_install.adf", "manuals/scsi_a2090a_manual.txt", "", "drivers/A2090A-Miniscribe8425.dms", "roms/a2090a.rom"},
    {45, "a2090b", "A2090B", "Commodore", 1991,
     "SCSI / IDE Controller", "Zorro II", "A2000", 0x010u,
     514u, 4u, "scsi.device",
     "drivers/scsi_a2090b_install.adf", "manuals/scsi_a2090b_manual.txt", "", "", "roms/a2090b.rom"},
    {46, "a2091", "A2091", "Commodore", 1991,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     514u, 2u, "scsi.device",
     "drivers/scsi_a2091_install.adf", "manuals/scsi_a2091_manual.txt", "manuals/A2091.pdf", "drivers/A2091-130.dms", "roms/a2091.rom"},
    {47, "a4091", "A4091", "Commodore / DKB", 1993,
     "Fast SCSI 2 DMA controller", "Zorro III", "A3000, A4000", 0x060u,
     513u, 84u, "scsi.device",
     "drivers/scsi_a4091_install.adf", "manuals/scsi_a4091_manual.txt", "", "drivers/A4091-4002.dms", "roms/a4091.rom"},
    {48, "a570", "A570", "Commodore", 1992,
     "CD-ROM drive", "side expansion port", "A500", 0x002u,
     514u, 3u, "scsi.device",
     "drivers/scsi_a570_install.adf", "manuals/scsi_a570_manual.txt", "manuals/A570.pdf", "", "roms/a570.rom"},
    {49, "a577", "A577 / CD577 SCSI Adapter", "Commodore", 1992,
     "SCSI Controller", "special (see text)", "CDTV", 0x080u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_a577_install.adf", "manuals/scsi_a577_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {50, "a590", "A590", "Commodore", 1989,
     "DMA SCSI and XT IDE controller", "side expansion port", "A500", 0x002u,
     514u, 2u, "scsi.device",
     "drivers/scsi_a590_install.adf", "manuals/scsi_a590_manual.txt", "", "drivers/A590_RAM-Test-10.dms", "roms/a2091.rom"},
    {51, "cdtvscsi", "CDTV SCSI", "Commodore", 1991,
     "SCSI Controller", "special (see text)", "CDTV", 0x080u,
     514u, 106u, "scsi.device",
     "drivers/scsi_cdtvscsi_install.adf", "manuals/scsi_cdtvscsi_manual.txt", "", "", "roms/cdtv_scsi.rom"},
    {52, "compumaniamfm", "MFM Controller", "CompuMania", 1990,
     "MFM Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_compumaniamfm_install.adf", "manuals/scsi_compumaniamfm_manual.txt", "", "", "roms/a2090a.rom"},
    {53, "508at", "508 AT", "Computer Corner", 1992,
     "IDE controller", "side expansion port", "A500", 0x002u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_508at_install.adf", "manuals/scsi_508at_manual.txt", "", "", "roms/harddrive/ICD AdIDE_40_44_v34.rom"},
    {54, "sa1000", "SA-1000", "Comspec Communications", 1987,
     "SCSI controller", "side expansion port", "A1000", 0x001u,
     1006u, 17u, "CompspecSCSI.device",
     "drivers/scsi_sa1000_install.adf", "manuals/scsi_sa1000_manual.txt", "manuals/SA1000_SA2000_SA500.pdf", "drivers/ComspecHD.dms", "roms/harddrive/Comspec_SA1000.rom"},
    {55, "sa2000", "SA-2000", "Comspec Communications", 1988,
     "SCSI controller", "Zorro II", "A2000", 0x010u,
     2017u, 11u, "CompspecSCSI.device",
     "drivers/scsi_sa2000_install.adf", "manuals/scsi_sa2000_manual.txt", "manuals/SA1000_SA2000_SA500.pdf", "drivers/ComspecHD.dms", "roms/guru/gururomgvp.bin"},
    {56, "sa500", "SA-500", "Comspec Communications", 1988,
     "SCSI controller", "side expansion port", "A500", 0x002u,
     2017u, 11u, "CompspecSCSI.device",
     "drivers/scsi_sa500_install.adf", "manuals/scsi_sa500_manual.txt", "manuals/SA1000_SA2000_SA500.pdf", "drivers/ComspecHD.dms", "roms/guru/gururomgvp.bin"},
    {57, "com201", "COM 201 Ram-Disk Board", "Cumana", 1991,
     "ST-506 controller", "trapdoor slot", "A500", 0x002u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_com201_install.adf", "manuals/scsi_com201_manual.txt", "manuals/COM201.pdf", "drivers/COM201.dms", "roms/a2090a.rom"},
    {58, "ferret", "Ferret", "DKB", 1994,
     "SCSI controller", "special (see text), ,", "A1200", 0x008u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_ferret_install.adf", "manuals/scsi_ferret_manual.txt", "", "drivers/Ferret.dms", "roms/accelerator/DKB_1230_1240_Cobra_v1.23_DKBSCSIRom.bin"},
    {59, "rapidfire", "RapidFire", "DKB", 1995,
     "SCSI 2 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2012u, 15u, "dkbscsi.device",
     "drivers/scsi_rapidfire_install.adf", "manuals/scsi_rapidfire_manual.txt", "manuals/RapidFire.pdf", "drivers/RapidFire-12.dms", "roms/harddrive/DKB_RapidFire v1.31.bin"},
    {60, "spitfire", "Spitfire", "DKB", 1996,
     "SCSI 2 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2012u, 15u, "dkbscsi.device",
     "drivers/scsi_spitfire_install.adf", "manuals/scsi_spitfire_manual.txt", "", "", "roms/harddrive/DKB_RapidFire v1.31.bin"},
    {61, "alf", "A.L.F.", "Elaborate Bytes", 1988,
     "MFM controller", "side expansion port Zorro II", "A500, A1000 A2000, A3000, A4000", 0x073u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_alf_install.adf", "manuals/scsi_alf_manual.txt", "", "drivers/ALF-15.dms", "roms/a2090a.rom"},
    {62, "alf2", "A.L.F. 2", "Elaborate Bytes / BSC", 1989,
     "ST506/412 or SCSI controller", "side expansion port Zorro II", "A500, A1000 A2000, A3000, A4000", 0x073u,
     2049u, 1u, "scsi.device",
     "drivers/scsi_alf2_install.adf", "manuals/scsi_alf2_manual.txt", "", "drivers/ALF2-27.dms", "roms/harddrive/ALF2_v2.2.bin"},
    {63, "alf3", "A.L.F. 3", "Elaborate Bytes / BSC", 1990,
     "SCSI 2 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2046u, 3u, "scsi.device",
     "drivers/scsi_alf3_install.adf", "manuals/scsi_alf3_manual.txt", "", "", "roms/harddrive/ALF2_v2.2.bin"},
    {64, "fastata1200", "FastATA 1200 (FastATA-2/EIDE)", "Elbox", 1998,
     "Fast EIDE Controller", "Kickstart socket, Gayle", "A1200", 0x008u,
     2206u, 8u, "scsi.device",
     "drivers/scsi_fastata1200_install.adf", "manuals/scsi_fastata1200_manual.txt", "", "", "roms/harddrive/ICD AdIDE_40_44_v34.rom"},
    {65, "fastata4000", "FastATA 4000 (FastATA-3/EIDE)", "Elbox", 1999,
     "Fast EIDE Controller", "Zorro III", "A3000, A4000", 0x060u,
     2206u, 25u, "scsi.device",
     "drivers/scsi_fastata4000_install.adf", "manuals/scsi_fastata4000_manual.txt", "", "", "roms/a4091.rom"},
    {66, "fastataz4", "FastATA Z-IV (PowerFlyer Z-IV)", "Elbox", 2000,
     "Fast EIDE controller", "special (see text), Zorro IV", "A1200", 0x008u,
     2206u, 30u, "scsi.device",
     "drivers/scsi_fastataz4_install.adf", "manuals/scsi_fastataz4_manual.txt", "", "", "roms/harddrive/Buddha v103.17.rom"},
    {67, "megaramhd", "Mega Ram HD", "Elsat", 1993,
     "IDE controller", "side expansion port", "A500", 0x002u,
     2017u, 11u, "elsat.device",
     "drivers/scsi_megaramhd_install.adf", "manuals/scsi_megaramhd_manual.txt", "", "drivers/MegaRamHD.dms", "roms/harddrive/ICD AdIDE_40_44_v34.rom"},
    {68, "referencehd", "Reference 40/100", "Evesham Micros", 1992,
     "SCSI controller", "side expansion port", "A500", 0x002u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_referencehd_install.adf", "manuals/scsi_referencehd_manual.txt", "", "drivers/ReferenceHD-30.dms", "roms/guru/gururomgvp.bin"},
    {69, "dataflyer1000", "DataFlyer 1000", "Expansion Systems", 1991,
     "SCSI or IDE controller", "side expansion port", "A1000", 0x001u,
     2017u, 11u, "ExpSys.device",
     "drivers/scsi_dataflyer1000_install.adf", "manuals/scsi_dataflyer1000_manual.txt", "manuals/DataFlyer1000.pdf", "", "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin"},
    {70, "dataflyer1200", "DataFlyer 1200 SCSI+", "Expansion Systems", 1994,
     "SCSI controller", "special (see text), IDE header", "A1200", 0x008u,
     2017u, 11u, "ExpXDS.device",
     "drivers/scsi_dataflyer1200_install.adf", "manuals/scsi_dataflyer1200_manual.txt", "", "", "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin"},
    {71, "dataflyer2000", "DataFlyer 2000 (DF200)", "Expansion Systems", 1990,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "ExpSys.device",
     "drivers/scsi_dataflyer2000_install.adf", "manuals/scsi_dataflyer2000_manual.txt", "", "", "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin"},
    {72, "dataflyer4000", "DataFlyer 4000 SCSI+", "Expansion Systems", 1994,
     "SCSI controller", "special (see text), IDE header", "A4000", 0x040u,
     2017u, 11u, "ExpXDS.device",
     "drivers/scsi_dataflyer4000_install.adf", "manuals/scsi_dataflyer4000_manual.txt", "", "drivers/DataFlyer4000-12e.dms", "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin"},
    {73, "dataflyer500", "DataFlyer 500 (Rapid Access Turbo)", "Expansion Systems", 1991,
     "SCSI or IDE controller", "side expansion port", "A500", 0x002u,
     2017u, 11u, "ExpSys.device",
     "drivers/scsi_dataflyer500_install.adf", "manuals/scsi_dataflyer500_manual.txt", "", "drivers/DataFlyer-37e.dms", "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin"},
    {74, "dataflyerexpress", "DataFlyer Express", "Expansion Systems / BSC", 1992,
     "SCSI and IDE controller", "side expansion port", "A500", 0x002u,
     8290u, 1u, "scsi.device",
     "drivers/scsi_dataflyerexpress_install.adf", "manuals/scsi_dataflyerexpress_manual.txt", "", "", "roms/harddrive/Oktagon_2008_v6.12.bin"},
    {75, "dataflyer2000plus", "DataFlyer Plus", "Expansion Systems", 1991,
     "SCSI and/or IDE controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "ExpSys.device",
     "drivers/scsi_dataflyer2000plus_install.adf", "manuals/scsi_dataflyer2000plus_manual.txt", "", "drivers/DataFlyer-37e.dms", "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin"},
    {76, "dataflyerxds", "DataFlyer XDS", "Expansion Systems", 1993,
     "external IDE case", "special (see text), IDE header", "A600, A1200", 0x00Cu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_dataflyerxds_install.adf", "manuals/scsi_dataflyerxds_manual.txt", "", "", "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin"},
    {77, "x1000", "X-1000", "Expansion Systems", 1987,
     "SCSI / IDE Controller", "side expansion port", "A1000", 0x001u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_x1000_install.adf", "manuals/scsi_x1000_manual.txt", "", "", "roms/harddrive/Expansion Systems Dataflyer Plus v2.1.bin"},
    {78, "flashcard", "Flash!Card", "Expansion Technologies", 1989,
     "SCSI / IDE Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_flashcard_install.adf", "manuals/scsi_flashcard_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {79, "scannex", "SCANnex", "Feet Computer", 1993,
     "SCSI 2 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     8512u, 65u, "scsi.device",
     "drivers/scsi_scannex_install.adf", "manuals/scsi_scannex_manual.txt", "", "drivers/SCANnex.lha", "roms/guru/gururomgvp.bin"},
    {80, "amigoshd", "Amigos / Promigos Harddisk", "Flesch und Hörnemann Computer / Pro-Computer", 1988,
     "OMTI controller", "side expansion port", "A500, A1000", 0x003u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_amigoshd_install.adf", "manuals/scsi_amigoshd_manual.txt", "", "drivers/Boil241.dms", "roms/a2090a.rom"},
    {81, "xtensionhd", "X-Tension HD", "Frank Elektronik", 1987,
     "OMTI controller", "side expansion port", "A1000, A500", 0x003u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_xtensionhd_install.adf", "manuals/scsi_xtensionhd_manual.txt", "", "", "roms/a2090a.rom"},
    {82, "cha2000", "CHA-Boil 2000", "Frank Strauß Elektronik", 1991,
     "SCSI", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4369u, 1u, "scsi.device",
     "drivers/scsi_cha2000_install.adf", "manuals/scsi_cha2000_manual.txt", "", "drivers/Boil241.dms", "roms/guru/gururomgvp.bin"},
    {83, "cha500", "CHA-Boil 500", "Frank Strauß Elektronik", 1991,
     "SCSI 2 controller", "side expansion port", "A500", 0x002u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_cha500_install.adf", "manuals/scsi_cha500_manual.txt", "", "drivers/Boil241.dms", "roms/guru/gururomgvp.bin"},
    {84, "phoenixide", "Phönix IDE", "Georg Braun", 2005,
     "IDE controller", "special (see text),", "A1000", 0x001u,
     2092u, 6u, "scsi.device",
     "drivers/scsi_phoenixide_install.adf", "manuals/scsi_phoenixide_manual.txt", "", "", "roms/harddrive/ICD AdIDE_40_44_v34.rom"},
    {85, "arribacard", "Arriba Filecard", "Gigatron", 1991,
     "SCSI / IDE Controller", "68000 socket", "A2000", 0x010u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_arribacard_install.adf", "manuals/scsi_arribacard_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {86, "arriba", "Arriba HD", "Gigatron", 1990,
     "IDE controller", "68000 socket", "A500, A1000, A2000", 0x013u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_arriba_install.adf", "manuals/scsi_arriba_manual.txt", "", "drivers/Arriba-14.dms", "roms/harddrive/ICD AdIDE_40_44_v34.rom"},
    {87, "gvp1208", "A1208 SCSI + RAM (Fang)", "Great Valley Products", 1993,
     "Fast SCSI 2 DMA controller", "trapdoor slot", "A1200", 0x008u,
     2017u, 11u, "gvpscsi.device",
     "drivers/scsi_gvp1208_install.adf", "manuals/scsi_gvp1208_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {88, "gvp1291", "A1291 (Stingray)", "Great Valley Products", 1994,
     "SCSI controller", "special (see text),", "A1200", 0x008u,
     2017u, 11u, "gvpscsi.device",
     "drivers/scsi_gvp1291_install.adf", "manuals/scsi_gvp1291_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {89, "impact2000scsi1", "Impact A2000-1/X", "Great Valley Products", 1988,
     "SCSI 2 DMA controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 1u, "scsi.device",
     "drivers/scsi_impact2000scsi1_install.adf", "manuals/scsi_impact2000scsi1_manual.txt", "manuals/ImpactSCSI.pdf", "", "roms/guru/gururomgvp.bin"},
    {90, "impact2000scsi2", "Impact A2000-2/X", "Great Valley Products", 1988,
     "SCSI 2 DMA controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 1u, "scsi.device",
     "drivers/scsi_impact2000scsi2_install.adf", "manuals/scsi_impact2000scsi2_manual.txt", "manuals/ImpactSCSI.pdf", "", "roms/guru/gururomgvp.bin"},
    {91, "impact2000hc", "Impact A2000-HC", "Great Valley Products", 1988,
     "SCSI 2 DMA controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 2u, "scsi.device",
     "drivers/scsi_impact2000hc_install.adf", "manuals/scsi_impact2000hc_manual.txt", "manuals/ImpactSCSI.pdf", "", "roms/guru/gururomgvp.bin"},
    {92, "impact2000hcmk2", "Impact A2000-HC Series II", "Great Valley Products", 1990,
     "SCSI 2 DMA controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 10u, "gvpscsi.device",
     "drivers/scsi_impact2000hcmk2_install.adf", "manuals/scsi_impact2000hcmk2_manual.txt", "manuals/Impact2000_SeriesII.pdf", "", "roms/guru/gururomgvp.bin"},
    {93, "impact2000hc2", "Impact A2000-HC+2", "Great Valley Products", 1989,
     "SCSI 2 DMA controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 2u, "scsi.device",
     "drivers/scsi_impact2000hc2_install.adf", "manuals/scsi_impact2000hc2_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {94, "impact2000hc8", "Impact A2000-HC+8 Series II", "Great Valley Products", 1990,
     "SCSI 2 DMA controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 10u, "gvpscsi.device",
     "drivers/scsi_impact2000hc8_install.adf", "manuals/scsi_impact2000hc8_manual.txt", "manuals/Impact2000_SeriesII.pdf", "", "roms/guru/gururomgvp.bin"},
    {95, "impact2000scsi8", "Impact A2000-SCSI+8", "Great Valley Products", 1989,
     "SCSI 2 DMA controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 1u, "scsi.device",
     "drivers/scsi_impact2000scsi8_install.adf", "manuals/scsi_impact2000scsi8_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {96, "gvp4008", "Impact A4000-HC+8 (A4008)", "Great Valley Products", 1993,
     "SCSI 2 DMA controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 10u, "scsi.device",
     "drivers/scsi_gvp4008_install.adf", "manuals/scsi_gvp4008_manual.txt", "manuals/Impact2000_SeriesII.pdf", "", "roms/guru/gururomgvp.bin"},
    {97, "impact500mk2", "Impact A500 HD8+ Series II", "Great Valley Products", 1990,
     "SCSI 2 DMA controller", "side expansion port", "A500", 0x002u,
     2017u, 10u, "gvpscsi.device",
     "drivers/scsi_impact500mk2_install.adf", "manuals/scsi_impact500mk2_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {98, "impact500scsi2", "Impact A500-SCSI", "Great Valley Products", 1988,
     "SCSI 2 DMA controller", "side expansion port", "A500", 0x002u,
     2017u, 1u, "scsi.device",
     "drivers/scsi_impact500scsi2_install.adf", "manuals/scsi_impact500scsi2_manual.txt", "manuals/ImpactSCSI.pdf", "", "roms/guru/gururomgvp.bin"},
    {99, "impact500scsi4", "Impact A500-SCSI+4", "Great Valley Products", 1989,
     "SCSI 2 DMA controller", "side expansion port", "A500", 0x002u,
     2017u, 1u, "scsi.device",
     "drivers/scsi_impact500scsi4_install.adf", "manuals/scsi_impact500scsi4_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {100, "dotto", "Dotto", "Hardital", 1990,
     "IDE Controller", "68000 socket", "A500, A1000, A2000", 0x013u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_dotto_install.adf", "manuals/scsi_dotto_manual.txt", "", "", "roms/harddrive/Hardital Dotto.bin"},
    {101, "flashbank", "Flashbank", "Hardital", 1989,
     "MFM controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_flashbank_install.adf", "manuals/scsi_flashbank_manual.txt", "", "", "roms/a2090a.rom"},
    {102, "multibrain", "Multi Brain", "Hardital", 1989,
     "MFM Controller / RAM Expansion", "side expansion port", "A500", 0x002u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_multibrain_install.adf", "manuals/scsi_multibrain_manual.txt", "", "", "roms/a2090a.rom"},
    {103, "synthesis2000", "Synthesis 2000", "Hardital", 1991,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2080u, 1u, "syndisk.device",
     "drivers/scsi_synthesis2000_install.adf", "manuals/scsi_synthesis2000_manual.txt", "manuals/Synthesis.pdf", "drivers/Synthesis.dms", "roms/guru/gururomgvp.bin"},
    {104, "synthesis500", "Synthesis 500", "Hardital", 1992,
     "SCSI controller", "side expansion port", "A500, A500+", 0x002u,
     2080u, 1u, "syndisk.device",
     "drivers/scsi_synthesis500_install.adf", "manuals/scsi_synthesis500_manual.txt", "manuals/Synthesis.pdf", "drivers/Synthesis.dms", "roms/guru/gururomgvp.bin"},
    {105, "squirrel", "Squirrel", "HiSoft", 1995,
     "SCSI 2 controller", "PCMCIA", "A600, A1200", 0x00Cu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_squirrel_install.adf", "manuals/scsi_squirrel_manual.txt", "", "drivers/Squirrel_JazTools-153.dms", "roms/harddrive/Archos Overdrive HD v5.0.bin"},
    {106, "driveexpander", "Drive Expander", "HK-Computer", 1989,
     "3x DB23 External Floppy Port Expander", "DB23 floppy port (non-daisy-chain)", "any Amiga", 0x1FFu,
     2017u, 11u, "trackdisk.device",
     "drivers/scsi_driveexpander_install.adf", "manuals/scsi_driveexpander_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {107, "falcon570", "Vector Falcon 570", "HK-Computer", 1994,
     "SCSI controller", "special (see text),", "A500", 0x002u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_falcon570_install.adf", "manuals/scsi_falcon570_manual.txt", "manuals/Falcon570.pdf", "drivers/Falcon570-14.dms", "roms/guru/gururomgvp.bin"},
    {108, "vectorfalcon", "Vector Falcon 8000", "HK-Computer", 1992,
     "SCSI 2 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     41233u, 1u, "scsi.device",
     "drivers/scsi_vectorfalcon_install.adf", "manuals/scsi_vectorfalcon_manual.txt", "manuals/VectorFalcon8000.pdf", "drivers/VectorFalcon-71.dms", "roms/guru/gururomgvp.bin"},
    {109, "vectorscsi", "Vector SCSI & Professional SCSI", "HK-Computer", 1990,
     "SCSI 2 Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     41233u, 1u, "jkscsi16hk.device",
     "drivers/scsi_vectorscsi_install.adf", "manuals/scsi_vectorscsi_manual.txt", "manuals/ProfessionalSCSI.pdf", "drivers/ProfessionalSCSI.dms", "roms/guru/gururomgvp.bin"},
    {110, "adide", "AdIDE 40 (Prima) & 44 (Novia)", "ICD", 1990,
     "IDE Controller", "68000 socket", "A500, A1000, A2000, CDTV", 0x093u,
     2071u, 2u, "adide.device",
     "drivers/scsi_adide_install.adf", "manuals/scsi_adide_manual.txt", "manuals/AdIDE2.pdf", "drivers/ICDPrepHD-40.dms", "roms/harddrive/ICD AdIDE_40_44_v34.rom"},
    {111, "adscsi2000", "AdSCSI (Advantage) 2000", "ICD", 1990,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2071u, 1u, "icddisk.device",
     "drivers/scsi_adscsi2000_install.adf", "manuals/scsi_adscsi2000_manual.txt", "", "drivers/ICDPrepHD-40.dms", "roms/harddrive/ICD Advantage SCSI v2.2 (icddisk.device v34.0).bin"},
    {112, "adscsi2080", "AdSCSI 2080", "ICD", 1991,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2071u, 1u, "icdscsi.device",
     "drivers/scsi_adscsi2080_install.adf", "manuals/scsi_adscsi2080_manual.txt", "", "drivers/ICDPrepHD-40.dms", "roms/harddrive/ICD Advantage SCSI v2.2 (icddisk.device v34.0).bin"},
    {113, "shuffle", "Shuffle Board", "ICD", 1991,
     "CIA Floppy DF0:/DF1: Drive Switcher", "Even CIA (8520) socket", "A500, A1000", 0x003u,
     2071u, 11u, "trackdisk.device",
     "drivers/scsi_shuffle_install.adf", "manuals/scsi_shuffle_manual.txt", "", "", "roms/harddrive/ICD Advantage SCSI v2.2 (icddisk.device v34.0).bin"},
    {114, "trifecta", "Trifecta LX & EC", "ICD", 1993,
     "SCSI/IDE Controller", "side expansion port Zorro II", "A500 A2000, A3000, A4000", 0x072u,
     2071u, 35u, "trifecta.device",
     "drivers/scsi_trifecta_install.adf", "manuals/scsi_trifecta_manual.txt", "", "drivers/ICDPrepHD-40.dms", "roms/harddrive/ICD Advantage SCSI v2.2 (icddisk.device v34.0).bin"},
    {115, "hd4000", "HD 4000", "IMtronics", 1990,
     "Hard Drive Controller / Memory Expansion", "side expansion port", "A500", 0x002u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_hd4000_install.adf", "manuals/scsi_hd4000_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {116, "fwsi", "fWSI (WallStreet Institute Expansion)", "Index Information / Analogic Computers", 1995,
     "CD32 1.44MB HD Floppy + Parallel + RGB SCART + RTC", "CD32 rear trapdoor slot", "CD32", 0x100u,
     2206u, 1u, "trackdisk.device",
     "drivers/scsi_fwsi_install.adf", "manuals/scsi_fwsi_manual.txt", "", "drivers/fWSI-652.dms", "roms/guru/gururomgvp.bin"},
    {117, "buddha", "Buddha & Buddha Flash", "Individual Computers", 1997,
     "IDE controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4626u, 11u, "buddhascsi.device",
     "drivers/scsi_buddha_install.adf", "manuals/scsi_buddha_manual.txt", "manuals/Buddha_20year.pdf", "drivers/Buddha.lha", "roms/harddrive/Buddha v103.17.rom"},
    {118, "buddhaphoenix", "Buddha Flash \"Phoenix Edition\"", "Individual Computers", 2008,
     "SCSI / IDE Controller", "side expansion port, side expansion port Zorro II", "A1000 A500 A2000, A3000, A4000", 0x073u,
     4626u, 11u, "buddhascsi.device",
     "drivers/scsi_buddhaphoenix_install.adf", "manuals/scsi_buddhaphoenix_manual.txt", "manuals/Buddha_20year.pdf", "drivers/Buddha.lha", "roms/harddrive/Buddha v103.17.rom"},
    {119, "catweasel", "Catweasel", "Individual Computers", 1996,
     "Universal Multi-Format Floppy Controller", "A1200/A4000 Clockport & 40/44-pin IDE Header", "A1200, A4000", 0x048u,
     4626u, 1u, "multidisk.device",
     "drivers/scsi_catweasel_install.adf", "manuals/scsi_catweasel_manual.txt", "manuals/Catweasel-usermanual.pdf", "drivers/cwdisk0100.lha", "roms/harddrive/Buddha v103.17.rom"},
    {120, "catweasel2", "Catweasel Mk2 & Anniversary Edition", "Individual Computers", 1997,
     "Universal Multi-Format Floppy Controller", "A1200/A4000 Clockport & 40-pin IDE Header", "A1200, A4000", 0x048u,
     4626u, 2u, "multidisk.device",
     "drivers/scsi_catweasel2_install.adf", "manuals/scsi_catweasel2_manual.txt", "manuals/Catweasel_MK2_Manual_1997.pdf", "drivers/cwdisk0100.lha", "roms/harddrive/Buddha v103.17.rom"},
    {121, "catweasel3", "Catweasel Mk3 \"Flipper\"", "Individual Computers", 2002,
     "Universal Multi-Format Floppy + SID 6581/8580 + PS/2 + Joy", "Clockport / Zorro II / PCI (AutoConfig 4626/66)", "A1200, A2000, A3000, A4000", 0x078u,
     4626u, 66u, "multidisk.device",
     "drivers/scsi_catweasel3_install.adf", "manuals/scsi_catweasel3_manual.txt", "manuals/CWMK3_short_man.pdf", "drivers/mdisk362.lha", "roms/harddrive/Buddha v103.17.rom"},
    {122, "catweaselz2", "Catweasel Z-II", "Individual Computers", 1997,
     "Zorro II Buddha 3-Port IDE + Catweasel Universal Floppy Controller", "Zorro II (AutoConfig 4626/42)", "A2000, A3000, A4000", 0x070u,
     4626u, 42u, "buddhascsi.device / multidisk.device",
     "drivers/scsi_catweaselz2_install.adf", "manuals/scsi_catweaselz2_manual.txt", "manuals/Catweasel-usermanual.pdf", "drivers/cwdisk0100.lha", "roms/harddrive/Catweasel v103.17.rom"},
    {123, "catweaselz2s", "Catweasel Z-II \"S-Class\"", "Individual Computers", 1998,
     "Zorro II Buddha Flash IDE + Catweasel Mk2 Universal Floppy Controller", "Zorro II (AutoConfig 4626/42)", "A2000, A3000, A4000", 0x070u,
     4626u, 42u, "buddhascsi.device / multidisk.device",
     "drivers/scsi_catweaselz2s_install.adf", "manuals/scsi_catweaselz2s_manual.txt", "manuals/CWMK2anniversary_Manual_2006.pdf", "drivers/mdisk362.lha", "roms/harddrive/Buddha v103.17.rom"},
    {124, "catweaselz2mk2", "Catweasel Z-II Mk2", "Individual Computers", 1997,
     "Zorro II Buddha IDE + Catweasel Mk2 Piggyback Universal Floppy", "Zorro II (AutoConfig 4626/42)", "A2000, A3000, A4000", 0x070u,
     4626u, 42u, "buddhascsi.device / multidisk.device",
     "drivers/scsi_catweaselz2mk2_install.adf", "manuals/scsi_catweaselz2mk2_manual.txt", "manuals/Catweasel_MK2_Manual_1997.pdf", "drivers/cwdisk0100.lha", "roms/harddrive/Buddha v103.17.rom"},
    {125, "idefix", "IDE-Fix Adapter", "Individual Computers", 1997,
     "SCSI / IDE Controller", "IDE header", "A1200", 0x008u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_idefix_install.adf", "manuals/scsi_idefix_manual.txt", "", "", "roms/harddrive/Buddha v103.17.rom"},
    {126, "ideexpress", "IDE-Fix Express", "Individual Computers", 1998,
     "Fast EIDE Controller", "IDE header, Gayle", "A1200", 0x008u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_ideexpress_install.adf", "manuals/scsi_ideexpress_manual.txt", "", "drivers/IDE-Fix_Express.dms", "roms/harddrive/Buddha v103.17.rom"},
    {127, "kylwalda", "Kylwalda", "Individual Computers", 1998,
     "A1200 High-Density Floppy & Dual Paula/Catweasel Sharing Adaptor", "34-pin internal floppy ribbon header", "A1200", 0x008u,
     4626u, 11u, "trackdisk.device / multidisk.device",
     "drivers/scsi_kylwalda_install.adf", "manuals/scsi_kylwalda_manual.txt", "manuals/Kylwalda_english.pdf", "", "roms/harddrive/Buddha v103.17.rom"},
    {128, "danamiga", "DANAmiga", "Ingeniørfirmaet Finn Jacobsen", 1989,
     "SCSI Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "danamiga1.device",
     "drivers/scsi_danamiga_install.adf", "manuals/scsi_danamiga_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {129, "grandslam2000", "Grand Slam", "Interactive Video Systems", 1991,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2112u, 2u, "scsi.device",
     "drivers/scsi_grandslam2000_install.adf", "manuals/scsi_grandslam2000_manual.txt", "", "", "roms/harddrive/IVS Trumpcard Pro v4.9.rom"},
    {130, "grandslam500", "Grand Slam 500", "Interactive Video Systems", 1991,
     "SCSI controller", "side expansion port", "A500", 0x002u,
     2112u, 2u, "scsi.device",
     "drivers/scsi_grandslam500_install.adf", "manuals/scsi_grandslam500_manual.txt", "", "", "roms/harddrive/IVS Trumpcard Pro v4.9.rom"},
    {131, "trumpcard2000", "Trumpcard 2000", "Interactive Video Systems", 1988,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2112u, 48u, "IVS_SCSI.device",
     "drivers/scsi_trumpcard2000_install.adf", "manuals/scsi_trumpcard2000_manual.txt", "", "drivers/Trumpcard-21B.dms", "roms/harddrive/IVS Trumpcard Pro v4.9.rom"},
    {132, "trumpcard500", "Trumpcard 500 & Trumpcard Professional 500", "Interactive Video Systems", 1989,
     "SCSI controller", "side expansion port", "A500", 0x002u,
     2112u, 48u, "scsi.device",
     "drivers/scsi_trumpcard500_install.adf", "manuals/scsi_trumpcard500_manual.txt", "", "drivers/Trumpcard-21B.dms", "roms/harddrive/IVS Trumpcard Pro v4.9.rom"},
    {133, "trumpcard500at", "Trumpcard 500 AT", "Interactive Video Systems", 1991,
     "IDE controller", "side expansion port", "A500", 0x002u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_trumpcard500at_install.adf", "manuals/scsi_trumpcard500at_manual.txt", "manuals/Trumpcard500AT.pdf", "drivers/Trumpcard-21B.dms", "roms/harddrive/IVS Trumpcard 500AT v1.2.bin"},
    {134, "trumpcardpro2000", "Trumpcard Professional 2000", "Interactive Video Systems", 1990,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2112u, 52u, "IVS_SCSIpro.device",
     "drivers/scsi_trumpcardpro2000_install.adf", "manuals/scsi_trumpcardpro2000_manual.txt", "", "drivers/Trumpcard-21B.dms", "roms/harddrive/IVS Trumpcard Pro v4.9.rom"},
    {135, "kommos2000", "Kommos A2000 SCSI", "Jürgen Kommos", 1991,
     "SCSI 2 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "jkscsi.device",
     "drivers/scsi_kommos2000_install.adf", "manuals/scsi_kommos2000_manual.txt", "", "drivers/Kommos_SCSI.dms", "roms/guru/gururomgvp.bin"},
    {136, "kommos500", "Kommos A500 SCSI", "Jürgen Kommos", 1991,
     "SCSI 2 controller", "side expansion port", "A500", 0x002u,
     2017u, 11u, "jkscsi.device",
     "drivers/scsi_kommos500_install.adf", "manuals/scsi_kommos500_manual.txt", "", "drivers/Kommos_SCSI.dms", "roms/guru/gururomgvp.bin"},
    {137, "golemfastscsi", "Golem FastSCSI/IDE", "Kupke", 1994,
     "Fast SCSI 2 and IDE controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2073u, 5u, "scsi.device",
     "drivers/scsi_golemfastscsi_install.adf", "manuals/scsi_golemfastscsi_manual.txt", "", "", "roms/harddrive/Kupke_Golem_FastSCSI_v4.2.rom"},
    {138, "golemhd3000", "Golem HD 3000", "Kupke", 1988,
     "ST-506 controller", "side expansion port Zorro II", "A500, A1000 A2000, A3000, A4000", 0x073u,
     2073u, 1u, "scsi.device",
     "drivers/scsi_golemhd3000_install.adf", "manuals/scsi_golemhd3000_manual.txt", "manuals/GolemHD3000.pdf", "drivers/GolemHD3000.dms", "roms/harddrive/Kupke_Golem_HD3000_v1.4.rom"},
    {139, "golemscsi2000", "Golem SCSI II (A2000)", "Kupke", 1989,
     "SCSI 2 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2073u, 2u, "scsi.device",
     "drivers/scsi_golemscsi2000_install.adf", "manuals/scsi_golemscsi2000_manual.txt", "", "drivers/GolemSCSI.dms", "roms/harddrive/Kupke_Golem_FastSCSI_v4.2.rom"},
    {140, "golemscsi500", "Golem SCSI II (A500)", "Kupke", 1990,
     "SCSI 2 controller", "side expansion port", "A500", 0x002u,
     2073u, 2u, "scsi.device",
     "drivers/scsi_golemscsi500_install.adf", "manuals/scsi_golemscsi500_manual.txt", "", "drivers/GolemSCSI.dms", "roms/harddrive/Kupke_Golem_FastSCSI_v4.2.rom"},
    {141, "mtecat", "AT 500", "M-Tec", 1992,
     "IDE Controller", "side expansion port", "A500", 0x002u,
     2192u, 1u, "scsi.device",
     "drivers/scsi_mtecat_install.adf", "manuals/scsi_mtecat_manual.txt", "manuals/MTecAT500.pdf", "drivers/MTecAT500.dms", "roms/harddrive/M-Tec_AT_500_Megabody_v133.bin"},
    {142, "at500", "AT 500 Megabody", "M-Tec", 1992,
     "IDE Controller", "68000 socket", "A500", 0x002u,
     2192u, 1u, "scsi.device",
     "drivers/scsi_at500_install.adf", "manuals/scsi_at500_manual.txt", "manuals/AT500_Megabody.pdf", "", "roms/harddrive/M-Tec_AT_500_Megabody_v133.bin"},
    {143, "mtecscsi", "SCSI-II", "M-Tec", 1994,
     "SCSI controller", "special (see text),", "A1200", 0x008u,
     2192u, 33u, "mtecscsi.device",
     "drivers/scsi_mtecscsi_install.adf", "manuals/scsi_mtecscsi_manual.txt", "", "", "roms/harddrive/M-Tec_AT_500_Megabody_v133.bin"},
    {144, "mtecmastercard", "MasterCard", "M-Tec", 1994,
     "SCSI controller", "special (see text),", "A1200", 0x008u,
     2192u, 33u, "mtecscsi.device",
     "drivers/scsi_mtecmastercard_install.adf", "manuals/scsi_mtecmastercard_manual.txt", "", "drivers/MasterCard_SCSI-302.dms", "roms/harddrive/M-Tec_AT_500_Megabody_v133.bin"},
    {145, "evolution2000", "Evolution 2000", "MacroSystem", 1990,
     "SCSI 2 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_evolution2000_install.adf", "manuals/scsi_evolution2000_manual.txt", "manuals/Evolution.pdf", "drivers/Evolution-22.dms", "roms/harddrive/Multi_Evolution_500_v3.4.rom"},
    {146, "evolution500", "Evolution 500", "MacroSystem", 1990,
     "SCSI 2 controller", "side expansion port", "A500, A1000", 0x003u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_evolution500_install.adf", "manuals/scsi_evolution500_manual.txt", "manuals/Evolution.pdf", "drivers/Evolution-22.dms", "roms/harddrive/Multi_Evolution_500_v3.4.rom"},
    {147, "multievolution2000", "Multi Evolution 2000", "MacroSystem / Off Limits", 1992,
     "SCSI 2 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     18260u, 8u, "scsi.device",
     "drivers/scsi_multievolution2000_install.adf", "manuals/scsi_multievolution2000_manual.txt", "", "drivers/Evolution-30.dms", "roms/harddrive/Multi_Evolution_500_v3.4.rom"},
    {148, "multievolution500", "Multi Evolution 500", "MacroSystem / Off Limits", 1991,
     "SCSI 2 controller", "side expansion port", "A500", 0x002u,
     18260u, 8u, "scsi.device",
     "drivers/scsi_multievolution500_install.adf", "manuals/scsi_multievolution500_manual.txt", "", "drivers/MultiEvo500-22.dms", "roms/harddrive/Multi_Evolution_500_v3.4.rom"},
    {149, "ateam2000", "A-Team 2000", "Mainhattan Data", 1992,
     "IDE controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2159u, 1u, "scsi.device",
     "drivers/scsi_ateam2000_install.adf", "manuals/scsi_ateam2000_manual.txt", "", "drivers/A-Team1.dms", "roms/harddrive/Mainhattan Data A-Team v1.8.bin"},
    {150, "ateam500", "A-Team 500", "Mainhattan Data", 1992,
     "IDE controller", "side expansion port", "A500", 0x002u,
     2159u, 1u, "scsi.device",
     "drivers/scsi_ateam500_install.adf", "manuals/scsi_ateam500_manual.txt", "", "drivers/A-Team1.dms", "roms/harddrive/Mainhattan Data A-Team v1.8.bin"},
    {151, "paradox", "Paradox SCSI", "Mainhattan Data", 1993,
     "SCSI adapter", "parallel port", "any Amiga", 0x1FFu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_paradox_install.adf", "manuals/scsi_paradox_manual.txt", "manuals/Paradox.pdf", "drivers/Paradox-12.dms", "roms/guru/gururomgvp.bin"},
    {152, "mastercard", "MasterCard (MC-302 & MC-702)", "Masoboshi", 1991,
     "SCSI 2 and IDE controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2157u, 3u, "masoboshi.device",
     "drivers/scsi_mastercard_install.adf", "manuals/scsi_mastercard_manual.txt", "manuals/MasterCard.pdf", "drivers/MasterCard-20.dms", "roms/accelerator/MTec_Mastercard.bin"},
    {153, "mhcdtvscsi", "CDTV-SCSI", "Matthias Heinrichs", 2013,
     "SCSI controller", "special (see text)", "CDTV", 0x080u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_mhcdtvscsi_install.adf", "manuals/scsi_mhcdtvscsi_manual.txt", "manuals/MH_CDTV-SCSI.zip", "", "roms/guru/gururomgvp.bin"},
    {154, "fireball", "Fireball", "Memory and Storage Technology", 1989,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     32768u, 8u, "scsi.device",
     "drivers/scsi_fireball_install.adf", "manuals/scsi_fireball_manual.txt", "", "drivers/Fireball-04.bin", "roms/harddrive/MAST Fireball v2.0 (31-Oct-90).bin"},
    {155, "flash2000", "Flash 2000 Supercharger", "Memory and Storage Technology", 1992,
     "SCSI Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     32768u, 4u, "flash16.device",
     "drivers/scsi_flash2000_install.adf", "manuals/scsi_flash2000_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {156, "flash500", "Flash 500", "Memory and Storage Technology", 1991,
     "SCSI / IDE Controller", "side expansion port", "A500", 0x002u,
     4096u, 3u, "scsi.device",
     "drivers/scsi_flash500_install.adf", "manuals/scsi_flash500_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {157, "tinytiger", "Tiny Tiger", "Memory and Storage Technology", 1989,
     "SCSI adapter", "parallel port", "any Amiga", 0x1FFu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_tinytiger_install.adf", "manuals/scsi_tinytiger_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {158, "nextgeneration", "Next Generation (Kronos II)", "Memphis", 1990,
     "SCSI 2 controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4136u, 64u, "imscsi.device",
     "drivers/scsi_nextgeneration_install.adf", "manuals/scsi_nextgeneration_manual.txt", "", "drivers/NextGeneration.dms", "roms/guru/gururomgvp.bin"},
    {159, "ahd", "AHD", "Message Computer", 1988,
     "ST-506 controller", "side expansion port", "A1000, A500", 0x003u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_ahd_install.adf", "manuals/scsi_ahd_manual.txt", "", "", "roms/a2090a.rom"},
    {160, "microforgehd", "Micro Forge Hard Disk", "Micro Forge", 1986,
     "SASI controller", "side expansion port Zorro I", "A1000", 0x001u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_microforgehd_install.adf", "manuals/scsi_microforgehd_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {161, "hardframe", "HardFrame", "Microbotics", 1989,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     1010u, 150u, "HardFrame.device",
     "drivers/scsi_hardframe_install.adf", "manuals/scsi_hardframe_manual.txt", "manuals/HardFrame.pdf", "drivers/HardFrame-19.dms", "roms/harddrive/Microbotics HardFrame v1.9.bin"},
    {162, "masdrive", "MAS-Drive", "Microbotics", 1987,
     "SCSI controller", "parallel port", "A1000", 0x001u,
     2017u, 11u, "parallel.device",
     "drivers/scsi_masdrive_install.adf", "manuals/scsi_masdrive_manual.txt", "", "", "roms/harddrive/Microbotics HardFrame v1.9.bin"},
    {163, "stardrive", "StarDrive", "Microbotics", 1988,
     "SCSI controller", "special (see text),", "A1000", 0x001u,
     1010u, 2u, "scsi.device",
     "drivers/scsi_stardrive_install.adf", "manuals/scsi_stardrive_manual.txt", "", "drivers/StarDrive-131.dms", "roms/harddrive/Microbotics HardFrame v1.9.bin"},
    {164, "randyrom", "Randy-ROM", "MLC", 1995,
     "External CD-ROM and Hard Drive", "IDE header", "any Amiga", 0x1FFu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_randyrom_install.adf", "manuals/scsi_randyrom_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {165, "randyrom2", "Randy-ROM II", "MLC", 1996,
     "External CD-ROM and Hard Drive", "IDE header", "any Amiga", 0x1FFu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_randyrom2_install.adf", "manuals/scsi_randyrom2_manual.txt", "manuals/RandyROMII.pdf", "", "roms/guru/gururomgvp.bin"},
    {166, "fastdrive100", "Fast Drive 100", "Multisoft", 1987,
     "SCSI / IDE Controller", "parallel port", "A500, A1000, A2000", 0x013u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_fastdrive100_install.adf", "manuals/scsi_fastdrive100_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {167, "nhsatb", "ATB HD", "New Hard & Soft", 1992,
     "IDE Controller", "Zorro II / Side Expansion", "A500, A2000", 0x012u,
     2017u, 11u, "atbhd.device",
     "drivers/scsi_nhsatb_install.adf", "manuals/scsi_nhsatb_manual.txt", "", "drivers/NHS_ATB-110.dms", "roms/harddrive/ICD AdIDE_40_44_v34.rom"},
    {168, "ossi2000", "Filecard 2000", "Otronic", 1988,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2036u, 1u, "scsi.device",
     "drivers/scsi_ossi2000_install.adf", "manuals/scsi_ossi2000_manual.txt", "", "drivers/Otronic-Drivers.lha", "roms/guru/gururomgvp.bin"},
    {169, "ossi500", "OSSI 500", "Otronic", 1988,
     "SCSI controller", "side expansion port", "A500", 0x002u,
     2036u, 1u, "scsi.device",
     "drivers/scsi_ossi500_install.adf", "manuals/scsi_ossi500_manual.txt", "", "drivers/Otronic-Drivers.lha", "roms/guru/gururomgvp.bin"},
    {170, "overdrive", "OverDrive", "Pacific Peripherals / Interactive Video Systems", 1987,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2112u, 16u, "scsi.device",
     "drivers/scsi_overdrive_install.adf", "manuals/scsi_overdrive_manual.txt", "", "", "roms/harddrive/Pacific Peripherals Overdrive v2.0.bin"},
    {171, "max125", "MAX - 125", "Palomax", 1990,
     "SCSI / IDE Controller", "side expansion port Zorro II", "A500, A1000 A2000, A3000", 0x033u,
     2030u, 11u, "scsi.device",
     "drivers/scsi_max125_install.adf", "manuals/scsi_max125_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {172, "maxhd", "MAX - Hacker's Package", "Palomax", 1987,
     "ST-506 Controller", "side expansion port Zorro II", "A500, A1000 A2000", 0x013u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_maxhd_install.adf", "manuals/scsi_maxhd_manual.txt", "", "", "roms/a2090a.rom"},
    {173, "blizzardscsi3", "Blizzard SCSI Kit III", "Phase 5 Digital Products", 1995,
     "SCSI controller", "special (see text),", "A1200", 0x008u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_blizzardscsi3_install.adf", "manuals/scsi_blizzardscsi3_manual.txt", "", "", "roms/accelerator/Blizzard_SCSI_Kit_III_v1.139.bin"},
    {174, "blizzardscsi4", "Blizzard SCSI Kit IV", "Phase 5 Digital Products", 1996,
     "SCSI controller", "special (see text),", "A1200", 0x008u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_blizzardscsi4_install.adf", "manuals/scsi_blizzardscsi4_manual.txt", "manuals/BlizzardSCSI4-de.pdf", "drivers/P5-SCSI-Tools-13.dms", "roms/accelerator/Blizzard_SCSI_Kit_IV_v8.5.bin"},
    {175, "fastlane", "Fastlane Z3", "Phase 5 Digital Products", 1993,
     "Fast SCSI 2 controller", "Zorro III", "A3000, A4000", 0x060u,
     8512u, 10u, "z3scsi.device",
     "drivers/scsi_fastlane_install.adf", "manuals/scsi_fastlane_manual.txt", "manuals/Fastlane.pdf", "drivers/FastlaneZ3.dms", "roms/harddrive/FastLaneZ3_v8.5.bin"},
    {176, "phc2000", "PHC-2000", "Phoenix Electronics", 1988,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_phc2000_install.adf", "manuals/scsi_phc2000_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {177, "phd1000", "PHD-1000", "Phoenix Electronics", 1987,
     "SCSI controller", "side expansion port", "A1000", 0x001u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_phd1000_install.adf", "manuals/scsi_phd1000_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {178, "phd500", "PHD-500", "Phoenix Electronics", 1987,
     "SCSI controller", "side expansion port", "A500", 0x002u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_phd500_install.adf", "manuals/scsi_phd500_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {179, "scram2000", "Scram 2000", "Plumbago Ridge Design Studio / MegaMicro Technology", 1991,
     "SCSI Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4096u, 3u, "scsi.device",
     "drivers/scsi_scram2000_install.adf", "manuals/scsi_scram2000_manual.txt", "manuals/Scram2000.pdf", "drivers/Scram-122.dms", "roms/harddrive/SCRAM16 v1.217.bin"},
    {180, "scram500", "Scram 500", "Plumbago Ridge Design Studio / MegaMicro Technology", 1991,
     "SCSI controller", "side expansion port", "A500", 0x002u,
     4096u, 3u, "scsi.device",
     "drivers/scsi_scram500_install.adf", "manuals/scsi_scram500_manual.txt", "manuals/Scram500_Schematics.pdf", "drivers/Scram-122.dms", "roms/harddrive/SCRAM8 v1.218.bin"},
    {181, "powerflyer", "PowerFlyer / PowerFlyer Junior", "Power Computing", 1998,
     "IDE Controller", "Kickstart socket, Gayle", "A1200", 0x008u,
     2206u, 8u, "scsi.device",
     "drivers/scsi_powerflyer_install.adf", "manuals/scsi_powerflyer_manual.txt", "", "", "roms/harddrive/ICD AdIDE_40_44_v34.rom"},
    {182, "powerflyergold", "PowerFlyer Gold", "Power Computing", 1999,
     "IDE Controller", "Zorro III", "A3000, A4000", 0x060u,
     2206u, 25u, "scsi.device",
     "drivers/scsi_powerflyergold_install.adf", "manuals/scsi_powerflyergold_manual.txt", "", "", "roms/a4091.rom"},
    {183, "a2090promigos", "Promigos Autoboot", "Pro-Computer", 1990,
     "autobooter", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_a2090promigos_install.adf", "manuals/scsi_a2090promigos_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {184, "extam688", "EXTAM 688", "Produits Informatiques Professionnels", 1989,
     "SCSI Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_extam688_install.adf", "manuals/scsi_extam688_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {185, "profexhd3300", "HD 3300 (HD 500)", "Profex Electronics / Intelligent Memory", 1990,
     "ST-506 controller", "side expansion port", "A500", 0x002u,
     4136u, 1u, "omti55.device",
     "drivers/scsi_profexhd3300_install.adf", "manuals/scsi_profexhd3300_manual.txt", "manuals/HD3300.pdf", "drivers/Profex_HD3300.dms", "roms/a2090a.rom"},
    {186, "vault", "The Vault", "Progressive Peripherals & Software", 1990,
     "OMTI controller", "side expansion port", "A500, A1000", 0x003u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_vault_install.adf", "manuals/scsi_vault_manual.txt", "", "", "roms/a2090a.rom"},
    {187, "protar", "A500 HD", "Protar", 1991,
     "SCSI controller", "side expansion port", "A500", 0x002u,
     4149u, 51u, "scsi.device",
     "drivers/scsi_protar_install.adf", "manuals/scsi_protar_manual.txt", "manuals/Protar_A500_HD.pdf", "drivers/Protar500HD-14.dms", "roms/guru/gururomgvp.bin"},
    {188, "doubledisk", "Double Disk 20/2A", "Reis-Ware", 1989,
     "ST-506 controller", "side expansion port", "A500, A1000", 0x003u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_doubledisk_install.adf", "manuals/scsi_doubledisk_manual.txt", "", "", "roms/a2090a.rom"},
    {189, "wedge", "WEDGE", "Reiter Software", 1987,
     "ST-506 controller", "side expansion port", "A500, A1000", 0x003u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_wedge_install.adf", "manuals/scsi_wedge_manual.txt", "", "", "roms/a2090a.rom"},
    {190, "rex9950", "Festplatte am Amiga (9950 / 9951)", "Rex Datentechnik", 1988,
     "SCSI / IDE Controller", "side expansion port", "A500, A1000", 0x003u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_rex9950_install.adf", "manuals/scsi_rex9950_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {191, "rochard", "RocHard RH800C", "Roctec", 1992,
     "IDE Controller", "side expansion port", "A500", 0x002u,
     2144u, 1u, "rtidedisk.device",
     "drivers/scsi_rochard_install.adf", "manuals/scsi_rochard_manual.txt", "manuals/RocHard_RH800C.pdf", "drivers/RocHard.dms", "roms/harddrive/RocHard_RH800C_v2.0.rom"},
    {192, "ss20", "SS-20", "Second Source Systems", 1987,
     "SCSI / IDE Controller", "parallel port", "A500, A1000, A2000", 0x013u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_ss20_install.adf", "manuals/scsi_ss20_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {193, "sidetrack", "Side-Track", "Side Effects", 1986,
     "SCSI / IDE Controller", "side expansion port", "A1000", 0x001u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_sidetrack_install.adf", "manuals/scsi_sidetrack_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {194, "skistor", "SKIstor 2000", "SKI Peripherals / Cosmos Computing", 1989,
     "SCSI / IDE Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     32768u, 128u, "scsi.device",
     "drivers/scsi_skistor_install.adf", "manuals/scsi_skistor_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {195, "skyline", "CHD-AG1", "Skyline Soft", 1989,
     "OMTI controller", "side expansion port", "A500, A1000", 0x003u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_skyline_install.adf", "manuals/scsi_skyline_manual.txt", "manuals/Skyline_CHD-AG1.pdf", "", "roms/a2090a.rom"},
    {196, "hda506", "HDA-506", "Spirit Technology", 1988,
     "OMTI Controller", "side expansion port", "A500, A1000", 0x003u,
     2034u, 4u, "stdisk.device",
     "drivers/scsi_hda506_install.adf", "manuals/scsi_hda506_manual.txt", "manuals/HDA506.pdf", "drivers/HDA506-20.dms", "roms/harddrive/Sprit Technology InMate v1.0.bin"},
    {197, "inmate", "InMate", "Spirit Technology", 1990,
     "processor", "68000 socket", "A500, A2000", 0x012u,
     2034u, 8u, "scsi.device",
     "drivers/scsi_inmate_install.adf", "manuals/scsi_inmate_manual.txt", "", "drivers/InMate-10B.dms", "roms/harddrive/Sprit Technology InMate v1.0.bin"},
    {198, "slotmachine", "Slot Machine (SHC-506)", "Spirit Technology", 1988,
     "OMTI controller", "Zorro II", "A2000", 0x010u,
     2034u, 4u, "scsi.device",
     "drivers/scsi_slotmachine_install.adf", "manuals/scsi_slotmachine_manual.txt", "manuals/SpiritTechnology-Brochure.pdf", "", "roms/a2090a.rom"},
    {199, "ddexpbox", "Disk Drive Expansion Box", "Stacar International", 1986,
     "SCSI / IDE Controller", "floppy port", "A1000", 0x001u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_ddexpbox_install.adf", "manuals/scsi_ddexpbox_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {200, "omtiadapter2000", "Megatronic HDD A2000", "Stalter Computerbedarf", 1989,
     "MFM Controller", "Zorro II", "A2000", 0x010u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_omtiadapter2000_install.adf", "manuals/scsi_omtiadapter2000_manual.txt", "manuals/MegatronicHDD.pdf", "", "roms/a2090a.rom"},
    {201, "omtiadapter1000", "Megatronic HDD A500/A1000", "Stalter Computerbedarf", 1989,
     "MFM controller", "side expansion port", "A500, A1000", 0x003u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_omtiadapter1000_install.adf", "manuals/scsi_omtiadapter1000_manual.txt", "manuals/MegatronicHDD.pdf", "", "roms/a2090a.rom"},
    {202, "supra2000", "SupraDrive 2000", "Supra", 1987,
     "SCSI Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     1056u, 3u, "scsi.device",
     "drivers/scsi_supra2000_install.adf", "manuals/scsi_supra2000_manual.txt", "manuals/SupraDrive_Series_I.pdf", "", "roms/harddrive/SupraROM Series III AMAB6.bin"},
    {203, "wordsync", "SupraDrive 2000 WordSync", "Supra", 1989,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     1056u, 12u, "suprascsi.device",
     "drivers/scsi_wordsync_install.adf", "manuals/scsi_wordsync_manual.txt", "manuals/SupraDrive_Addendum.pdf", "drivers/ExpressCopy.dms", "roms/harddrive/SupraROM Series III AMAB6.bin"},
    {204, "supra1000", "SupraDrive 4×4", "Supra", 1987,
     "SCSI controller", "side expansion port", "A1000", 0x001u,
     1056u, 1u, "scsi.device",
     "drivers/scsi_supra1000_install.adf", "manuals/scsi_supra1000_manual.txt", "manuals/SupraDrive_Series_I.pdf", "", "roms/harddrive/SupraROM Series III AMAB6.bin"},
    {205, "supra500", "SupraDrive 500", "Supra", 1987,
     "SCSI controller", "side expansion port", "A500", 0x002u,
     1056u, 5u, "suprascsi.device",
     "drivers/scsi_supra500_install.adf", "manuals/scsi_supra500_manual.txt", "manuals/SupraDrive_Series_I.pdf", "", "roms/harddrive/SupraROM Series III AMAB6.bin"},
    {206, "supra500xp", "SupraDrive 500XP (ByteSync)", "Supra", 1990,
     "SCSI controller", "side expansion port", "A500", 0x002u,
     1056u, 9u, "suprascsi.device",
     "drivers/scsi_supra500xp_install.adf", "manuals/scsi_supra500xp_manual.txt", "", "drivers/SupraAMax.lha", "roms/harddrive/SupraROM Series III AMAB6.bin"},
    {207, "tcard", "T-Card", "Tecmar", 1986,
     "SASI Controller", "side expansion port", "A1000", 0x001u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_tcard_install.adf", "manuals/scsi_tcard_manual.txt", "", "drivers/Tecmar-12.dms", "roms/guru/gururomgvp.bin"},
    {208, "tconnect", "T-Connect", "Tecmar", 1986,
     "SASI Controller", "side expansion port", "A1000", 0x001u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_tconnect_install.adf", "manuals/scsi_tconnect_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {209, "tdisk", "T-Disk", "Tecmar", 1986,
     "SASI Hard-Disk Drive", "special (see text)", "A1000", 0x001u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_tdisk_install.adf", "manuals/scsi_tdisk_manual.txt", "", "drivers/Tecmar-12.dms", "roms/guru/gururomgvp.bin"},
    {210, "ttape", "T-Tape", "Tecmar", 1986,
     "SASI Tape Drive", "special (see text)", "A1000", 0x001u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_ttape_install.adf", "manuals/scsi_ttape_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {211, "tomscdtvscsi", "CDTV SCSI Interface", "TOMS", 1994,
     "SCSI Controller", "special (see text)", "CDTV", 0x080u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_tomscdtvscsi_install.adf", "manuals/scsi_tomscdtvscsi_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {212, "triangleturbo3", "Turbo 3", "Triangle", 1989,
     "SCSI Controller", "side expansion port", "A500", 0x002u,
     2017u, 1u, "scsi.device",
     "drivers/scsi_triangleturbo3_install.adf", "manuals/scsi_triangleturbo3_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {213, "winneride4000", "Winner Fast IDE", "Vesalia", 1999,
     "SCSI / IDE Controller", "Zorro III", "A3000, A4000", 0x060u,
     2206u, 25u, "scsi.device",
     "drivers/scsi_winneride4000_install.adf", "manuals/scsi_winneride4000_manual.txt", "", "", "roms/a4091.rom"},
    {214, "winneride1200", "Winner High Speed IDE", "Vesalia", 1998,
     "SCSI / IDE Controller", "Kickstart socket, Gayle", "A1200", 0x008u,
     2206u, 8u, "scsi.device",
     "drivers/scsi_winneride1200_install.adf", "manuals/scsi_winneride1200_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {215, "athlet", "Athlet", "Vortex Computersysteme", 1990,
     "IDE Controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     8215u, 3u, "vortex.device",
     "drivers/scsi_athlet_install.adf", "manuals/scsi_athlet_manual.txt", "manuals/Vortex_StorageSystems.pdf", "drivers/Vortex_HDInstall-103.dms", "roms/harddrive/Buddha v103.17.rom"},
    {216, "system2000", "System 2000", "Vortex Computersysteme", 1988,
     "ST-506 Controller", "side expansion port", "A500, A1000", 0x003u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_system2000_install.adf", "manuals/scsi_system2000_manual.txt", "manuals/Vortex_StorageSystems.pdf", "drivers/System2000.dms", "roms/harddrive/Vortex System 2000.bin"},
    {217, "cdtv2scsi", "CDTV to SCSI Interface", "W.A.W. Elektronik", 1994,
     "SCSI controller", "special (see text)", "CDTV", 0x080u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_cdtv2scsi_install.adf", "manuals/scsi_cdtv2scsi_manual.txt", "manuals/CDTV2SCSI.pdf", "drivers/CDTV2SCSI-11.dms", "roms/guru/gururomgvp.bin"},
    {218, "xebec", "9700 Series", "Xebec", 1987,
     "SCSI Controller", "side expansion port", "A1000", 0x001u,
     2017u, 11u, "scsi.device",
     "drivers/scsi_xebec_install.adf", "manuals/scsi_xebec_manual.txt", "", "drivers/Xebec_9720H.dms", "roms/guru/gururomgvp.bin"},
    {219, "cdx650", "CDx-650", "Xetec", 1990,
     "CD-ROM Drive", "Zorro II / Side Expansion", "any Amiga", 0x1FFu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_cdx650_install.adf", "manuals/scsi_cdx650_manual.txt", "manuals/CDx-650.pdf", "drivers/CDx650-165.dms", "roms/guru/gururomgvp.bin"},
    {220, "fastcard", "FastCard", "Xetec", 1989,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2022u, 1u, "scsi.device",
     "drivers/scsi_fastcard_install.adf", "manuals/scsi_fastcard_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {221, "fastcardplus", "FastCard Plus", "Xetec", 1990,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2022u, 3u, "scsi.device",
     "drivers/scsi_fastcardplus_install.adf", "manuals/scsi_fastcardplus_manual.txt", "", "", "roms/harddrive/Xetec FastTrak v1.42.bin"},
    {222, "fasttape", "FastTape", "Xetec", 1989,
     "Tape Drive", "Zorro II / Side Expansion", "any Amiga", 0x1FFu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_fasttape_install.adf", "manuals/scsi_fasttape_manual.txt", "manuals/FastTape.pdf", "", "roms/guru/gururomgvp.bin"},
    {223, "fasttrak1000", "FastTrak SA-10", "Xetec", 1988,
     "SCSI controller", "side expansion port", "A1000", 0x001u,
     2022u, 1u, "harddisk.device",
     "drivers/scsi_fasttrak1000_install.adf", "manuals/scsi_fasttrak1000_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {224, "fasttrak", "FastTrak SA-5", "Xetec", 1988,
     "SCSI controller", "side expansion port", "A500", 0x002u,
     2022u, 1u, "harddisk.device",
     "drivers/scsi_fasttrak_install.adf", "manuals/scsi_fasttrak_manual.txt", "manuals/FastTrak.pdf", "", "roms/harddrive/Xetec FastTrak v1.42.bin"},
    {225, "minifastcard", "Mini FastCard", "Xetec", 1990,
     "SCSI controller", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2022u, 1u, "scsi.device",
     "drivers/scsi_minifastcard_install.adf", "manuals/scsi_minifastcard_manual.txt", "", "", "roms/guru/gururomgvp.bin"},
    {226, "smartstor", "SmartStor", "Zappo", 1994,
     "IDE Controller", "PCMCIA", "A600, A1200", 0x00Cu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_smartstor_install.adf", "manuals/scsi_smartstor_manual.txt", "", "", "roms/harddrive/Archos Overdrive HD v5.0.bin"},
    {227, "smartstorplus", "SmartStor Plus", "Zappo", 1994,
     "IDE Controller", "PCMCIA", "A600, A1200", 0x00Cu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_smartstorplus_install.adf", "manuals/scsi_smartstorplus_manual.txt", "", "", "roms/harddrive/Archos Overdrive HD v5.0.bin"},
    {228, "zappocd", "CD Drive", "Zappo", 1994,
     "CD-ROM Drive", "PCMCIA", "A600, A1200", 0x00Cu,
     2017u, 11u, "scsi.device",
     "drivers/scsi_zappocd_install.adf", "manuals/scsi_zappocd_manual.txt", "", "", "roms/harddrive/Archos Overdrive HD v5.0.bin"},
    {229, "pistorm_piscsi", "PiStorm Broadcom SDHC & PiSCSI (RPi 3A+ microSD)", "PiStorm / Michal Schulz (Emu68)", 2023,
     "Broadcom Arasan SDHC / eMMC (brcm-sdhc.device) & PiSCSI Virtual SCSI (pi-scsi.device)", "PiStorm RPi 3A+ microSD Slot (All Amigas)", "All Amiga Models (A500, A600, A1000, A1200, A2000, A3000, A4000, CDTV, CD32)", 0x1FFu,
     5195u, 2u, "brcm-sdhc.device",
     "drivers/scsi_pistorm_piscsi_install.adf", "manuals/scsi_pistorm_piscsi_manual.txt", "manuals/PiStorm_Emu68_RPi3APlus_Manual.pdf", "drivers/Emu68-pistorm-v1.1.zip", "roms/piscsi.rom"},
};

}  // namespace

const StorageCardInfo* StorageCard::card_info(int card_id) {
  if (card_id < 1 || card_id > kCardCount) return nullptr;
  return &kStorageCardTable[card_id - 1];
}

bool StorageCard::is_compatible(int card_id, bool is_a1000, bool is_a500, bool is_a600,
                                bool is_a1200, bool is_z2_box, bool is_a3000, bool is_a4000,
                                bool is_cdtv, bool is_cd32) {
  if (card_id == 0) return true;
  const StorageCardInfo* inf = card_info(card_id);
  if (!inf) return false;
  uint16_t m = 0;
  if (is_a1000)  m |= kCompatA1000;
  if (is_a500)   m |= kCompatA500;
  if (is_a600)   m |= kCompatA600;
  if (is_a1200)  m |= kCompatA1200;
  if (is_z2_box) m |= kCompatA2000;
  if (is_a3000)  m |= kCompatA3000;
  if (is_a4000)  m |= kCompatA4000;
  if (is_cdtv)   m |= kCompatCDTV;
  if (is_cd32)   m |= kCompatCD32;
  return (inf->compat_mask & m) != 0;
}

void StorageCard::reset(int card_id, std::vector<uint8_t> rom, bool z3_bus_available) {
  int prev_id = card_id_;
  card_id_ = 0;
  manuf_id_ = 0;
  prod_id_ = 0;
  configured_ = false;
  z3_mode_ = false;
  cfg_hi_ = 0;
  cfg_lo_ = 0;
  base_addr_ = 0;
  rom_.clear();
  const StorageCardInfo* inf = card_info(card_id);
  if (!inf) {
    cw_disks_[0] = CatweaselDiskInfo{};
    cw_disks_[1] = CatweaselDiskInfo{};
    return;
  }
  card_id_ = card_id;
  manuf_id_ = inf->manuf_id;
  prod_id_ = inf->prod_id;
  if (manuf_id_ == 0) {
    resolve_card_autoconfig_id(inf->manufacturer, inf->name, 5000 + card_id, manuf_id_, prod_id_);
  }
  z3_mode_ = z3_bus_available && (inf->bus_desc && std::strstr(inf->bus_desc, "Zorro III") != nullptr);
  rom_ = std::move(rom);
  if (prev_id != card_id) {
    cw_sel_unit_ = 0;
    cw_cyl_[0] = cw_cyl_[1] = 0;
    cw_head_[0] = cw_head_[1] = 0;
    cw_sec_[0] = cw_sec_[1] = 0;
    cw_cmd_ = 0;
    cw_fifo_pos_ = 0;
    std::memset(cw_sid_regs_, 0, sizeof(cw_sid_regs_));
  }
}

bool StorageCard::autoconfig_read(uint32_t addr, uint8_t& val) const {
  if (!enabled() || configured_) return false;
  // Skip AutoConfig node for pure PCMCIA/Clockport/external floppy adapters without Zorro AutoConfig logic
  if (is_pure_floppy_adapter() && !is_catweasel_mk3()) return false;
  uint8_t er_type = z3_mode_ ? 0x80u : 0xC1u;
  if (!rom_.empty()) er_type |= 0x10u;  // ERTF_DIAGVALID when onboard boot ROM is loaded
  uint8_t er_flags = z3_mode_ ? 0x82u : 0x00u;
  uint16_t diag_vec = !rom_.empty() ? 0x2000u : 0u;
  return std_autoconfig_read(addr, er_type, prod_id_, er_flags, manuf_id_, val,
                             0x19920000u | static_cast<uint32_t>(card_id_), diag_vec);
}

bool StorageCard::autoconfig_write(uint32_t addr, uint8_t val) {
  if (!enabled() || configured_) return false;
  if (is_pure_floppy_adapter() && !is_catweasel_mk3()) return false;
  uint32_t off = addr & 0xFFu;
  if (off == 0x44u) {
    cfg_hi_ = val;
    if (z3_mode_) {
      base_addr_ = (static_cast<uint32_t>(cfg_hi_) << 24) | (static_cast<uint32_t>(cfg_lo_) << 16);
      if (base_addr_ >= 0x10000000u) configured_ = true;
    }
    return true;
  }
  if (off == 0x45u || off == 0x46u) {
    cfg_lo_ = (cfg_lo_ & 0x0Fu) | (val & 0xF0u);
    return true;
  }
  if (off == 0x48u) {
    if (z3_mode_) {
      if (val >= 0x10u) {
        base_addr_ = static_cast<uint32_t>(val) << 24;
        configured_ = true;
      } else {
        cfg_lo_ = (cfg_lo_ & 0x0Fu) | (val & 0xF0u);
      }
    } else {
      base_addr_ = static_cast<uint32_t>(val) << 16;
      configured_ = true;
    }
    return true;
  }
  if (off == 0x4Au) {
    cfg_lo_ = (cfg_lo_ & 0xF0u) | ((val >> 4) & 0x0Fu);
    return true;
  }
  if (off == 0x4Cu || off == 0x4Eu) {
    base_addr_ = 0;
    configured_ = true;
    return true;
  }
  return true;
}

bool StorageCard::mount_catweasel_disk(int unit, const std::string& path) {
  if (unit < 0 || unit >= 2) return false;
  CatweaselDiskInfo parsed;
  if (!load_catweasel_disk_image(path, parsed)) return false;
  cw_disks_[unit] = std::move(parsed);
  cw_sel_unit_ = static_cast<uint8_t>(unit);
  cw_cyl_[unit] = 0;
  cw_head_[unit] = 0;
  cw_sec_[unit] = 0;
  cw_fifo_pos_ = 0;
  return true;
}

void StorageCard::eject_catweasel_disk(int unit) {
  if (unit < 0 || unit >= 2) return;
  cw_disks_[unit] = CatweaselDiskInfo{};
  cw_cyl_[unit] = 0;
  cw_head_[unit] = 0;
  cw_sec_[unit] = 0;
  cw_fifo_pos_ = 0;
}

std::string StorageCard::catweasel_status_summary(int unit) const {
  if (unit < 0 || unit >= 2 || cw_disks_[unit].format == CatweaselDiskFormat::None) {
    return "No Catweasel Multi-Format Disk Mounted";
  }
  const auto& d = cw_disks_[unit];
  return d.format_name + " | Vol: " + d.volume_label + " | " +
         std::to_string(d.cylinders) + "C/" + std::to_string(d.heads) + "H/" +
         std::to_string(d.sectors_per_track) + "S (" + std::to_string(d.raw_image_bytes / 1024u) +
         " KB, " + std::to_string(d.extracted_files) + " files) -> " + d.dos_driver_name;
}

size_t StorageCard::cw_sector_byte_offset(int unit, uint8_t cyl, uint8_t head, uint8_t sec) const {
  if (unit < 0 || unit >= 2) return 0;
  const auto& d = cw_disks_[unit];
  if (d.linear_sectors.empty()) return 0;
  if (d.format == CatweaselDiskFormat::Cbm1541_170K_D64 ||
      d.format == CatweaselDiskFormat::Cbm1571_341K_D71) {
    // 1-based track (or 0-based cyl + 1), side 2 adds 35 tracks on 1571
    int trk1 = (cyl == 0 ? 1 : static_cast<int>(cyl)) + (head ? 35 : 0);
    int prev = 0;
    for (int t = 1; t < trk1; ++t) {
      int z = (t > 35) ? (t - 35) : t;
      prev += (z <= 17) ? 21 : (z <= 24 ? 19 : (z <= 30 ? 18 : 17));
    }
    size_t off = static_cast<size_t>(prev + sec) * 256u;
    return (off < d.linear_sectors.size()) ? off : 0;
  }
  uint32_t spt = std::max<uint32_t>(1u, d.sectors_per_track);
  uint32_t hds = std::max<uint32_t>(1u, d.heads);
  uint32_t bps = std::max<uint32_t>(256u, d.sector_bytes);
  uint32_t lba = (static_cast<uint32_t>(cyl) * hds + (head % hds)) * spt + (sec % spt);
  size_t off = static_cast<size_t>(lba) * bps;
  return (off < d.linear_sectors.size()) ? off : 0;
}

bool StorageCard::mem_read8(uint32_t addr, uint8_t& val) const {
  if (!enabled()) return false;
  bool in_autoconfig_win = (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x10000u);
  if (in_autoconfig_win && !is_catweasel() && !is_kylwalda() && !is_fwsi_cd32()) {
    uint32_t woff = addr - base_addr_;
    if (!rom_.empty() && woff >= 0x2000u) {
      val = rom_[(woff - 0x2000u) % rom_.size()];
      return true;
    }
    if (woff == 0x00u) { val = static_cast<uint8_t>((manuf_id_ >> 8) & 0xFFu); return true; }
    if (woff == 0x01u) { val = static_cast<uint8_t>(manuf_id_ & 0xFFu); return true; }
    if (woff == 0x02u) { val = prod_id_; return true; }
    if (woff == 0x03u) { val = static_cast<uint8_t>(card_id_); return true; }
    val = 0x00u;
    return true;
  }
  if (!is_catweasel() && !is_kylwalda() && !is_fwsi_cd32()) return false;
  bool in_clockport = (addr >= 0xD80000u && addr < 0xD80400u);
  bool in_zorro_cw  = (addr >= 0xE9F400u && addr < 0xE9F800u) || in_autoconfig_win;
  if (!in_clockport && !in_zorro_cw) return false;

  uint32_t off = addr & 0x3FFu;
  const auto& d = cw_disks_[cw_sel_unit_ & 1u];
  auto rd_be32 = [](uint32_t w, uint32_t o) -> uint8_t {
    return static_cast<uint8_t>((w >> ((3u - (o & 3u)) * 8u)) & 0xFFu);
  };
  auto rd_be16 = [](uint16_t w, uint32_t o) -> uint8_t {
    return static_cast<uint8_t>((w >> ((1u - (o & 1u)) * 8u)) & 0xFFu);
  };

  if (off < 0x04u) { val = rd_be32(0x4357464Cu, off); return true; }  // 'CWFL'
  if (off < 0x06u) { val = rd_be16(manuf_id_, off); return true; }    // 4626 (0x1212)
  if (off == 0x06u) { val = prod_id_; return true; }
  if (off == 0x07u) {
    uint8_t caps = 0x01u;  // Catweasel Universal Floppy active
    if (card_id_ >= 120) caps |= 0x02u;  // Mk2/Mk3 128 KB Track RAM
    if (is_catweasel_z2_ide()) caps |= 0x04u;  // Zorro II Buddha 3-Port IDE active
    if (is_catweasel_mk3()) caps |= 0x08u;     // Mk3 Flipper SID 6581/8580 + PS/2 + Joy
    if (is_kylwalda()) caps |= 0x10u;          // Kylwalda HD drive sharing
    val = caps;
    return true;
  }
  if (off == 0x08u) { val = cw_sel_unit_; return true; }
  if (off == 0x09u) { val = static_cast<uint8_t>(d.format); return true; }
  if (off == 0x0Au) { val = cw_cyl_[cw_sel_unit_ & 1u]; return true; }
  if (off == 0x0Bu) { val = cw_head_[cw_sel_unit_ & 1u]; return true; }
  if (off == 0x0Cu) { val = cw_sec_[cw_sel_unit_ & 1u]; return true; }
  if (off == 0x0Du) {
    uint8_t st = 0x98u;  // Track RAM Ready | Motor On | Index Ready
    if (d.format != CatweaselDiskFormat::None) st |= 0x01u;
    if (cw_cyl_[cw_sel_unit_ & 1u] == 0) st |= 0x02u;
    if (d.sectors_per_track >= 15) st |= 0x20u;
    if (d.encoding_type == 2 || d.encoding_type == 3) st |= 0x40u;  // GCR active
    val = st;
    return true;
  }
  if (off == 0x0Eu) { val = static_cast<uint8_t>(d.cylinders); return true; }
  if (off == 0x0Fu) { val = static_cast<uint8_t>(d.heads); return true; }
  if (off < 0x12u) { val = rd_be16(static_cast<uint16_t>(d.sectors_per_track), off); return true; }
  if (off < 0x14u) { val = rd_be16(static_cast<uint16_t>(d.sector_bytes), off); return true; }
  if (off < 0x18u) { val = rd_be32(d.raw_image_bytes, off); return true; }
  if (off < 0x1Cu) { val = rd_be32(cw_fifo_pos_, off); return true; }
  if (off == 0x1Cu) { val = cw_cmd_; return true; }
  if (off == 0x1Du) {
    if (!d.linear_sectors.empty()) {
      val = d.linear_sectors[cw_fifo_pos_ % d.linear_sectors.size()];
      cw_fifo_pos_ = (cw_fifo_pos_ + 1u) % static_cast<uint32_t>(d.linear_sectors.size());
    } else {
      val = 0;
    }
    return true;
  }
  if (off == 0x1Eu) { val = d.multidisk_flags; return true; }
  if (off == 0x1Fu) { val = static_cast<uint8_t>(d.extracted_files); return true; }
  if (off >= 0x20u && off < 0x40u) {
    size_t idx = off - 0x20u;
    val = (idx < d.volume_label.size()) ? static_cast<uint8_t>(d.volume_label[idx]) : 0;
    return true;
  }
  if (off >= 0x40u && off < 0x60u) {
    val = cw_sid_regs_[off - 0x40u];
    return true;
  }
  if (off >= 0x100u && off < 0x300u) {
    if (!d.linear_sectors.empty()) {
      size_t base = cw_sector_byte_offset(cw_sel_unit_ & 1u, cw_cyl_[cw_sel_unit_ & 1u],
                                          cw_head_[cw_sel_unit_ & 1u], cw_sec_[cw_sel_unit_ & 1u]);
      size_t idx = base + (off - 0x100u);
      val = (idx < d.linear_sectors.size()) ? d.linear_sectors[idx] : 0;
    } else {
      val = 0;
    }
    return true;
  }
  val = 0;
  return true;
}

bool StorageCard::mem_write8(uint32_t addr, uint8_t val) {
  if (!enabled()) return false;
  bool in_autoconfig_win = (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x10000u);
  if (in_autoconfig_win && !is_catweasel() && !is_kylwalda() && !is_fwsi_cd32()) {
    return true;
  }
  if (!is_catweasel() && !is_kylwalda() && !is_fwsi_cd32()) return false;
  bool in_clockport = (addr >= 0xD80000u && addr < 0xD80400u);
  bool in_zorro_cw  = (addr >= 0xE9F400u && addr < 0xE9F800u) || in_autoconfig_win;
  if (!in_clockport && !in_zorro_cw) return false;

  uint32_t off = addr & 0x3FFu;
  uint8_t u = cw_sel_unit_ & 1u;
  if (off == 0x08u) {
    cw_sel_unit_ = val & 1u;
  } else if (off == 0x0Au) {
    cw_cyl_[u] = val;
    cw_fifo_pos_ = static_cast<uint32_t>(cw_sector_byte_offset(u, cw_cyl_[u], cw_head_[u], cw_sec_[u]));
  } else if (off == 0x0Bu) {
    cw_head_[u] = val & 1u;
    cw_fifo_pos_ = static_cast<uint32_t>(cw_sector_byte_offset(u, cw_cyl_[u], cw_head_[u], cw_sec_[u]));
  } else if (off == 0x0Cu) {
    cw_sec_[u] = val;
    cw_fifo_pos_ = static_cast<uint32_t>(cw_sector_byte_offset(u, cw_cyl_[u], cw_head_[u], cw_sec_[u]));
  } else if (off >= 0x18u && off < 0x1Cu) {
    uint32_t shift = (3u - (off & 3u)) * 8u;
    cw_fifo_pos_ = (cw_fifo_pos_ & ~(0xFFu << shift)) | (static_cast<uint32_t>(val) << shift);
  } else if (off == 0x1Cu) {
    cw_cmd_ = val;
    if (val == 0x01u && cw_cyl_[u] < 83) ++cw_cyl_[u];
    else if (val == 0x02u && cw_cyl_[u] > 0) --cw_cyl_[u];
    cw_fifo_pos_ = static_cast<uint32_t>(cw_sector_byte_offset(u, cw_cyl_[u], cw_head_[u], cw_sec_[u]));
  } else if (off == 0x1Du) {
    auto& d = cw_disks_[u];
    if (!d.linear_sectors.empty()) {
      d.linear_sectors[cw_fifo_pos_ % d.linear_sectors.size()] = val;
      cw_fifo_pos_ = (cw_fifo_pos_ + 1u) % static_cast<uint32_t>(d.linear_sectors.size());
    }
  } else if (off >= 0x40u && off < 0x60u) {
    cw_sid_regs_[off - 0x40u] = val;
  } else if (off >= 0x100u && off < 0x300u) {
    auto& d = cw_disks_[u];
    if (!d.linear_sectors.empty()) {
      size_t base = cw_sector_byte_offset(u, cw_cyl_[u], cw_head_[u], cw_sec_[u]);
      size_t idx = base + (off - 0x100u);
      if (idx < d.linear_sectors.size()) d.linear_sectors[idx] = val;
    }
  }
  return true;
}

// ============================================================================
// Unified Amiga Memory Expansion Emulation (All 427 Cards from
// https://amiga.resource.cx/dir/ram)
// ============================================================================

namespace {

static const RamCardInfo kRamCardTable[RamCard::kCardCount] = {
    {1, "a500ram", "unidentified A500 RAM boards", "Unknown", 1990,
     "RAM Expansion", "trapdoor slot", "A500, A500+", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_a500ram_install.adf", "manuals/ram_a500ram_manual.txt", "", ""},
    {2, "a600ram", "unidentified A600 RAM board", "Unknown", 1990,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a600ram_install.adf", "manuals/ram_a600ram_manual.txt", "manuals/A600_RAM-Karte.pdf", ""},
    {3, "a1002", "A1002", "3-State", 1989,
     "RAM Expansion", "special (see text)", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_a1002_install.adf", "manuals/ram_a1002_manual.txt", "", ""},
    {4, "a502", "A502 & A502 Plus", "3-State", 1989,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a502_install.adf", "manuals/ram_a502_manual.txt", "manuals/A502_deutsch.pdf", ""},
    {5, "a502_16", "A502/16", "3-State", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a502_16_install.adf", "manuals/ram_a502_16_manual.txt", "", ""},
    {6, "a502_4", "A502/4 & A502/4 Plus", "3-State", 1991,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_a502_4_install.adf", "manuals/ram_a502_4_manual.txt", "", ""},
    {7, "a504plus", "A504 Plus", "3-State", 1991,
     "RAM Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_a504plus_install.adf", "manuals/ram_a504plus_manual.txt", "", ""},
    {8, "a580", "A580 & A580 Plus", "3-State", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket, CPU slot", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 1843u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a580_install.adf", "manuals/ram_a580_manual.txt", "manuals/A580.pdf", ""},
    {9, "a580mk2", "A580 II", "3-State", 1992,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a580mk2_install.adf", "manuals/ram_a580mk2_manual.txt", "", ""},
    {10, "a602", "A602", "3-State", 1992,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a602_install.adf", "manuals/ram_a602_manual.txt", "", ""},
    {11, "chip2mb", "Chip 2 MB", "3-State", 1992,
     "Memory Expansion", "Agnus socket, Gary socket", "A500, A2000", 0x012u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_chip2mb_install.adf", "manuals/ram_chip2mb_manual.txt", "", ""},
    {12, "megamix", "MegaMix 2000", "3-State", 1989,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 512u, 2u,
     "drivers/ram_megamix_install.adf", "manuals/ram_megamix_manual.txt", "manuals/MegaMix2000.pdf", ""},
    {13, "megamix500", "MegaMix 500", "3-State", 1992,
     "RAM Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 512u, 2u,
     "drivers/ram_megamix500_install.adf", "manuals/ram_megamix500_manual.txt", "manuals/MegaMix500.pdf", ""},
    {14, "megamix2", "MegaMix II", "3-State", 1992,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 512u, 2u,
     "drivers/ram_megamix2_install.adf", "manuals/ram_megamix2_manual.txt", "", ""},
    {15, "megamix3", "MegaMix III", "3-State", 1993,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 512u, 2u,
     "drivers/ram_megamix3_install.adf", "manuals/ram_megamix3_manual.txt", "", ""},
    {16, "megamix4", "MegaMix IV", "3-State", 1993,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 512u, 2u,
     "drivers/ram_megamix4_install.adf", "manuals/ram_megamix4_manual.txt", "", ""},
    {17, "microram2mb", "Micro RAM 2 MB", "3H Design", 1991,
     "Memory Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_microram2mb_install.adf", "manuals/ram_microram2mb_manual.txt", "", ""},
    {18, "microram2mblx", "Micro RAM 2 MB lx", "3H Design", 1991,
     "Memory Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_microram2mblx_install.adf", "manuals/ram_microram2mblx_manual.txt", "", ""},
    {19, "microram512", "Micro RAM 512 kB", "3H Design", 1991,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_microram512_install.adf", "manuals/ram_microram512_manual.txt", "", ""},
    {20, "microram8mb", "Micro RAM 8 MB", "3H Design", 1991,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_microram8mb_install.adf", "manuals/ram_microram8mb_manual.txt", "", ""},
    {21, "7bit600chip", "A600 1MB Chip RAM", "7-bit", 2025,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_7bit600chip_install.adf", "manuals/ram_7bit600chip_manual.txt", "", ""},
    {22, "wicher1211", "Wicher 1211", "7-bit", 2020,
     "Memory Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {4096u, 5632u, 8192u, 11264u, 0u, 0u}, 4096u, 5632u,
     false, true, 2092u, 8u,
     "drivers/ram_wicher1211_install.adf", "manuals/ram_wicher1211_manual.txt", "", "drivers/Wicher-29.lha"},
    {23, "wicher608", "Wicher 608", "7-bit", 2019,
     "Memory Expansion", "68000 socket", "A600", 0x004u,
     4u, 3u, {2048u, 4096u, 8192u, 11264u, 0u, 0u}, 4096u, 4096u,
     false, false, 0u, 0u,
     "drivers/ram_wicher608_install.adf", "manuals/ram_wicher608_manual.txt", "", "drivers/Wicher-29.lha"},
    {24, "wichercd32", "Wicher CD32", "7-bit", 2018,
     "Memory Expansion", "trapdoor slot", "CD32", 0x300u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_wichercd32_install.adf", "manuals/ram_wichercd32_manual.txt", "manuals/WicherCD32-en.pdf", "drivers/WicherCD32_Firmware_v3.zip"},
    {25, "wichercdtv", "Wicher CDTV", "7-bit", 2019,
     "Memory Expansion", "68000 socket", "CDTV", 0x280u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_wichercdtv_install.adf", "manuals/ram_wichercdtv_manual.txt", "manuals/WicherCDTV-en.pdf", ""},
    {26, "alegra", "Alegra", "Access Associates", 1986,
     "Memory Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 1012u, 0u,
     "drivers/ram_alegra_install.adf", "manuals/ram_alegra_manual.txt", "manuals/Alegra.pdf", "drivers/Alegra.dms"},
    {27, "apollo1200lite", "Apollo 1200 Lite", "ACT Elektronik", 1994,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 2194u, 1u,
     "drivers/ram_apollo1200lite_install.adf", "manuals/ram_apollo1200lite_manual.txt", "", ""},
    {28, "cdtvkick", "CDTV-Kick", "ADN Design", 2005,
     "Kickstart switcher", "Kickstart socket", "CDTV", 0x280u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_cdtvkick_install.adf", "manuals/ram_cdtvkick_manual.txt", "", ""},
    {29, "simmfolie", "SIMM Folie", "ADN Design", 2006,
     "RAM Expansion", "special (see text)", "A3000", 0x220u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_simmfolie_install.adf", "manuals/ram_simmfolie_manual.txt", "", ""},
    {30, "huckcdtv8", "CDTV RAM-8", "Adrian Huck", 2016,
     "Memory Expansion", "special (see text)", "CDTV", 0x280u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 3742u, 3u,
     "drivers/ram_huckcdtv8_install.adf", "manuals/ram_huckcdtv8_manual.txt", "", ""},
    {31, "ameager", "A Meager Mega Card", "Alan Kent", 1987,
     "RAM Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, true, 514u, 10u,
     "drivers/ram_ameager_install.adf", "manuals/ram_ameager_manual.txt", "", ""},
    {32, "a504", "A504", "Alcomp", 1989,
     "RAM Expansion", "68000 socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 2093u, 2u,
     "drivers/ram_a504_install.adf", "manuals/ram_a504_manual.txt", "", ""},
    {33, "alcomp512", "512k", "Alcomp", 1987,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_alcomp512_install.adf", "manuals/ram_alcomp512_manual.txt", "", ""},
    {34, "eprombank", "EPROM-Bank", "Alcomp", 1989,
     "EPROM reader", "side expansion port Zorro II", "A500, A1000 A2000", 0x013u,
     4u, 3u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_eprombank_install.adf", "manuals/ram_eprombank_manual.txt", "manuals/EPROM-Bank.pdf", "drivers/Alcomp_Tools-16.dms"},
    {35, "minimem", "MiniMem", "Alcotini", 1990,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_minimem_install.adf", "manuals/ram_minimem_manual.txt", "", ""},
    {36, "alfaram2000", "AlfaRam RA2-8M", "Alfa Data", 1993,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2092u, 8u,
     "drivers/ram_alfaram2000_install.adf", "manuals/ram_alfaram2000_manual.txt", "", ""},
    {37, "alfaram502", "AlfaRam RA5-2M", "Alfa Data", 1991,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_alfaram502_install.adf", "manuals/ram_alfaram502_manual.txt", "", ""},
    {38, "alfaram504", "AlfaRam RA5-4M", "Alfa Data", 1991,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_alfaram504_install.adf", "manuals/ram_alfaram504_manual.txt", "", ""},
    {39, "alfaram501", "AlfaRam RA5-512K", "Alfa Data", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_alfaram501_install.adf", "manuals/ram_alfaram501_manual.txt", "", ""},
    {40, "alfaram501plus", "AlfaRam RA5-512K+ / RA5-1M+", "Alfa Data", 1992,
     "RA5-512K+ for the A500", "trapdoor slot", "A500, A500+", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_alfaram501plus_install.adf", "manuals/ram_alfaram501plus_manual.txt", "", ""},
    {41, "alfaram500", "AlfaRam RA5-8M", "Alfa Data", 1993,
     "RAM Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2076u, 24u,
     "drivers/ram_alfaram500_install.adf", "manuals/ram_alfaram500_manual.txt", "", "drivers/AlfaRAM500.dms"},
    {42, "alfaram600", "AlfaRam RA6-1M", "Alfa Data", 1993,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_alfaram600_install.adf", "manuals/ram_alfaram600_manual.txt", "", ""},
    {43, "alma512", "512 kB RAM", "ALMA", 1990,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_alma512_install.adf", "manuals/ram_alma512_manual.txt", "manuals/ALMA512_Box_Manual.pdf", ""},
    {44, "dramex4m", "DRAM-EX 4M", "Alphatron", 1988,
     "RAM Expansion", "68000 socket", "A1000", 0x001u,
     3u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 1024u, 0u,
     false, true, 514u, 10u,
     "drivers/ram_dramex4m_install.adf", "manuals/ram_dramex4m_manual.txt", "", ""},
    {45, "am100", "AM100", "Ameristar Technologies", 1986,
     "RAM Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_am100_install.adf", "manuals/ram_am100_manual.txt", "", ""},
    {46, "am256", "AM256", "Ameristar Technologies", 1986,
     "RAM Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_am256_install.adf", "manuals/ram_am256_manual.txt", "", ""},
    {47, "amie512", "Extension Mémoire 512 Ko", "AMIE", 1989,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_amie512_install.adf", "manuals/ram_amie512_manual.txt", "", ""},
    {48, "ramromdisk", "RAM/ROM-Disk", "Amiga Hardware Tuning", 1989,
     "RAM Expansion", "side expansion port Zorro II", "A500, A1000 A2000", 0x013u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 19796u, 42u,
     "drivers/ram_ramromdisk_install.adf", "manuals/ram_ramromdisk_manual.txt", "", ""},
    {49, "zorram", "ZorRAM", "AmigaKit", 2010,
     "RAM Expansion", "Zorro III", "A3000, A4000", 0x060u,
     6u, 5u, {131072u, 262144u, 0u, 0u, 0u, 0u}, 131072u, 0u,
     false, false, 3643u, 32u,
     "drivers/ram_zorram_install.adf", "manuals/ram_zorram_manual.txt", "", ""},
    {50, "zorram2000", "Zorram A2000", "AmigaKit", 2020,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 5150u, 1u,
     "drivers/ram_zorram2000_install.adf", "manuals/ram_zorram2000_manual.txt", "", ""},
    {51, "squeezeram", "Squeeze RAM", "Aminetics", 1988,
     "RAM Expansion", "68000 socket", "A1000", 0x001u,
     3u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 1024u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_squeezeram_install.adf", "manuals/ram_squeezeram_manual.txt", "", ""},
    {52, "maximem", "MaxiMem", "Amitech", 1990,
     "Memory Expansion", "trapdoor slot, Gary socket, CPU slot", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 1843u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_maximem_install.adf", "manuals/ram_maximem_manual.txt", "", ""},
    {53, "amitek512", "A500 512K RAM Board", "Amitek", 1993,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_amitek512_install.adf", "manuals/ram_amitek512_manual.txt", "", ""},
    {54, "hawk", "Hawk (M1202)", "Amitek", 1993,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 2192u, 1u,
     "drivers/ram_hawk_install.adf", "manuals/ram_hawk_manual.txt", "manuals/Amitek_Hawk.pdf", "drivers/Hawk-10.dms"},
    {55, "megamiga", "MEGAmiga", "Analog Precision", 1987,
     "RAM expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_megamiga_install.adf", "manuals/ram_megamiga_manual.txt", "", ""},
    {56, "a1209", "A1209", "Analogic Computers", 1994,
     "Memory Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     false, true, 2194u, 1u,
     "drivers/ram_a1209_install.adf", "manuals/ram_a1209_manual.txt", "", ""},
    {57, "ramworks2000", "RamWorks 2000", "Applied Engineering", 1990,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2088u, 224u,
     "drivers/ram_ramworks2000_install.adf", "manuals/ram_ramworks2000_manual.txt", "", "drivers/RamWorks2000.dms"},
    {58, "ramworks500", "RamWorks 500", "Applied Engineering", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_ramworks500_install.adf", "manuals/ram_ramworks500_manual.txt", "", ""},
    {59, "amem32", "AMEM-32", "Archos", 1994,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 2640u, 10u,
     "drivers/ram_amem32_install.adf", "manuals/ram_amem32_manual.txt", "", ""},
    {60, "2mi", "2M & 2MI", "ASDG", 1986,
     "Memory Expansion", "Zorro I Zorro II", "A1000 A2000, A3000, A4000", 0x071u,
     4u, 3u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 1023u, 1u,
     "drivers/ram_2mi_install.adf", "manuals/ram_2mi_manual.txt", "", ""},
    {61, "8mi", "8M & 8MI", "ASDG", 1987,
     "Memory Expansion", "Zorro I Zorro II", "A1000 A2000, A3000, A4000", 0x071u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 1023u, 2u,
     "drivers/ram_8mi_install.adf", "manuals/ram_8mi_manual.txt", "", ""},
    {62, "ashcom1208", "ADD AX128", "Ashcom Design & Developments", 1993,
     "Memory Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     false, true, 32768u, 8u,
     "drivers/ram_ashcom1208_install.adf", "manuals/ram_ashcom1208_manual.txt", "", ""},
    {63, "ashcom512", "ADD501", "Ashcom Design & Developments", 1989,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_ashcom512_install.adf", "manuals/ram_ashcom512_manual.txt", "", ""},
    {64, "ashcom508", "ADDAX AX508", "Ashcom Design & Developments", 1992,
     "Memory Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, true, 32768u, 8u,
     "drivers/ram_ashcom508_install.adf", "manuals/ram_ashcom508_manual.txt", "", ""},
    {65, "ashcom502", "1.8MB", "Ashcom Design & Developments", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ashcom502_install.adf", "manuals/ram_ashcom502_manual.txt", "", ""},
    {66, "ashcom601", "AX601", "Ashcom Design & Developments", 1993,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ashcom601_install.adf", "manuals/ram_ashcom601_manual.txt", "", ""},
    {67, "atrax512", "512kB RAM", "AtraX", 1990,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_atrax512_install.adf", "manuals/ram_atrax512_manual.txt", "", ""},
    {68, "atronic256", "Peripherie Card", "Atronic", 1990,
     "RAM Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_atronic256_install.adf", "manuals/ram_atronic256_manual.txt", "", ""},
    {69, "bc10mia", "BC-10MIA", "Bio-Con", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_bc10mia_install.adf", "manuals/ram_bc10mia_manual.txt", "", ""},
    {70, "1208ma", "BC-1208MA", "Bio-Con", 1994,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 5768u, 137u,
     "drivers/ram_1208ma_install.adf", "manuals/ram_1208ma_manual.txt", "", ""},
    {71, "bc1mia", "BC-1MIA", "Bio-Con", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_bc1mia_install.adf", "manuals/ram_bc1mia_manual.txt", "", ""},
    {72, "bc1miaplus", "BC-1MIA+", "Bio-Con", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_bc1miaplus_install.adf", "manuals/ram_bc1miaplus_manual.txt", "", ""},
    {73, "bc2008ma", "BC-2008MA", "Bio-Con", 1990,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_bc2008ma_install.adf", "manuals/ram_bc2008ma_manual.txt", "", ""},
    {74, "bc2mia", "BC-2MIA", "Bio-Con", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_bc2mia_install.adf", "manuals/ram_bc2mia_manual.txt", "", ""},
    {75, "bc512mi", "BC-512MI", "Bio-Con", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_bc512mi_install.adf", "manuals/ram_bc512mi_manual.txt", "", ""},
    {76, "bc512mia", "BC-512MIA", "Bio-Con", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_bc512mia_install.adf", "manuals/ram_bc512mia_manual.txt", "", ""},
    {77, "bc6mia", "BC-6MIA", "Bio-Con", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_bc6mia_install.adf", "manuals/ram_bc6mia_manual.txt", "", ""},
    {78, "topchip", "Top Chip", "Black Knight Peripherals", 1993,
     "Memory Expansion", "Agnus socket, Gary socket", "A500, A2000", 0x012u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_topchip_install.adf", "manuals/ram_topchip_manual.txt", "", ""},
    {79, "blueline512", "512k", "Blue-Line", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_blueline512_install.adf", "manuals/ram_blueline512_manual.txt", "", ""},
    {80, "frances", "Frances", "Brad Fowles", 1989,
     "Memory Expansion", "special (see text)", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_frances_install.adf", "manuals/ram_frances_manual.txt", "", "drivers/AmigaFrancesMemory-20.lha"},
    {81, "memorymaster", "Memory Master", "BSC", 1991,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2049u, 8u,
     "drivers/ram_memorymaster_install.adf", "manuals/ram_memorymaster_manual.txt", "manuals/MemoryMaster.pdf", "drivers/MemoryMaster-10.dms"},
    {82, "alfaram1200", "Memory Master 1200 / AlfaRam 1200", "BSC / Alfa Data", 1993,
     "Memory Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 5632u, 8192u, 9216u}, 4096u, 5632u,
     true, true, 2092u, 7u,
     "drivers/ram_alfaram1200_install.adf", "manuals/ram_alfaram1200_manual.txt", "manuals/MemoryMaster1200.pdf", ""},
    {83, "bytebox", "Byte Box", "Byte by Byte", 1988,
     "RAM Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_bytebox_install.adf", "manuals/ram_bytebox_manual.txt", "", ""},
    {84, "cltd502", "502", "C-Ltd.", 1989,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_cltd502_install.adf", "manuals/ram_cltd502_manual.txt", "", ""},
    {85, "ese285", "ESE 285", "Cabletronic", 1990,
     "RAM expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ese285_install.adf", "manuals/ram_ese285_manual.txt", "", ""},
    {86, "ese285a", "ESE 285-A", "Cabletronic", 1990,
     "RAM expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ese285a_install.adf", "manuals/ram_ese285a_manual.txt", "", ""},
    {87, "esp329", "ESP 329", "Cabletronic", 1990,
     "RAM Expansion", "side expansion port", "A500, A1000", 0x003u,
     4u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_esp329_install.adf", "manuals/ram_esp329_manual.txt", "manuals/ESP329.pdf", ""},
    {88, "esp343", "ESP 343", "Cabletronic", 1990,
     "Memory Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_esp343_install.adf", "manuals/ram_esp343_manual.txt", "", ""},
    {89, "esp349", "ESP 349", "Cabletronic", 1994,
     "Memory Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 2092u, 8u,
     "drivers/ram_esp349_install.adf", "manuals/ram_esp349_manual.txt", "", ""},
    {90, "ks102w104w", "KS 102W - KS 104W", "Cabletronic", 1991,
     "Kickstart Switcher", "Kickstart socket", "A500, A2000", 0x212u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ks102w104w_install.adf", "manuals/ram_ks102w104w_manual.txt", "manuals/Cabletronic_KS102W104W.pdf", ""},
    {91, "amega", "aMEGA", "CardCo / C-Ltd.", 1986,
     "RAM Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 1004u, 245u,
     "drivers/ram_amega_install.adf", "manuals/ram_amega_manual.txt", "", "drivers/aMEGA.dms"},
    {92, "jram", "Jumbo RAM", "Cardinal Software", 1987,
     "FastRAM expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_jram_install.adf", "manuals/ram_jram_manual.txt", "manuals/JumboRAM.pdf", ""},
    {93, "ramega", "RaMega", "CAS Computer", 1987,
     "RAM Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ramega_install.adf", "manuals/ram_ramega_manual.txt", "", ""},
    {94, "kiss", "Kickstart Interchange + Switch System (K.I.S.S.)", "CBM Design / GameWorks", 1991,
     "Kickstart Switcher", "side expansion port Zorro II CPU slot", "A500, A500+, A1000 A2000 A2000", 0x213u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_kiss_install.adf", "manuals/ram_kiss_manual.txt", "manuals/KISS.jpg", ""},
    {95, "cew512", "512k", "CEW Computer", 1987,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_cew512_install.adf", "manuals/ram_cew512_manual.txt", "", ""},
    {96, "ultimate501", "Ultimate 501", "Chip Level Designs", 1989,
     "RAM Expansion", "Gary socket, trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ultimate501_install.adf", "manuals/ram_ultimate501_manual.txt", "", ""},
    {97, "collcard", "Coll-Card", "Collion Computertechnik", 1989,
     "RAM Expansion", "Zorro II", "A2000", 0x010u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_collcard_install.adf", "manuals/ram_collcard_manual.txt", "", ""},
    {98, "collion512", "512k", "Collion Computertechnik", 1991,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_collion512_install.adf", "manuals/ram_collion512_manual.txt", "", ""},
    {99, "dram1000", "D-RAM 1000", "Combitec", 1989,
     "hard disk adapter", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_dram1000_install.adf", "manuals/ram_dram1000_manual.txt", "", ""},
    {100, "dram2000", "D-RAM 2000 / Multi-Mega-Card", "Combitec", 1989,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 26470u, 130u,
     "drivers/ram_dram2000_install.adf", "manuals/ram_dram2000_manual.txt", "", ""},
    {101, "dram500", "D-RAM 500", "Combitec", 1989,
     "RAM Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_dram500_install.adf", "manuals/ram_dram500_manual.txt", "", ""},
    {102, "dram512", "D-RAM 512K", "Combitec", 1989,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_dram512_install.adf", "manuals/ram_dram512_manual.txt", "", ""},
    {103, "sram", "S-RAM", "Combitec", 1989,
     "RAM Expansion", "side expansion port", "A500, A1000", 0x003u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 49160u, 42u,
     "drivers/ram_sram_install.adf", "manuals/ram_sram_manual.txt", "", ""},
    {104, "a1050", "A1050", "Commodore", 1985,
     "RAM Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_a1050_install.adf", "manuals/ram_a1050_manual.txt", "", ""},
    {105, "a2001", "A2000 1MB RAM", "Commodore", 1986,
     "RAM Expansion", "CPU slot", "A2000", 0x010u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_a2001_install.adf", "manuals/ram_a2001_manual.txt", "", ""},
    {106, "a2052", "A2052", "Commodore", 1986,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_a2052_install.adf", "manuals/ram_a2052_manual.txt", "", ""},
    {107, "a2058", "A2058", "Commodore", 1986,
     "RAM expansion card", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_a2058_install.adf", "manuals/ram_a2058_manual.txt", "", "drivers/A2058.dms"},
    {108, "a501", "A501", "Commodore", 1987,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a501_install.adf", "manuals/ram_a501_manual.txt", "", ""},
    {109, "a501plus", "A501+", "Commodore", 1991,
     "RAM Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a501plus_install.adf", "manuals/ram_a501plus_manual.txt", "", ""},
    {110, "a601", "A601", "Commodore", 1992,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_a601_install.adf", "manuals/ram_a601_manual.txt", "", ""},
    {111, "cdtvflash", "CDTV Flash Memory", "Commodore", 1990,
     "flash ROM", "special (see text)", "CDTV", 0x280u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_cdtvflash_install.adf", "manuals/ram_cdtvflash_manual.txt", "", ""},
    {112, "garganturam", "Garganturam", "Commodore / Byte by Byte", 1987,
     "Memory Expansion", "Zorro I", "A1000", 0x001u,
     3u, 2u, {512u, 1024u, 1536u, 2048u, 4096u, 8192u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_garganturam_install.adf", "manuals/ram_garganturam_manual.txt", "", ""},
    {113, "aminteram", "Aminteram", "Computer Center", 1987,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_aminteram_install.adf", "manuals/ram_aminteram_manual.txt", "", ""},
    {114, "compware256", "A1000 256k", "Compware", 1990,
     "RAM Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_compware256_install.adf", "manuals/ram_compware256_manual.txt", "", ""},
    {115, "comspec256", "256K Chip Mem Expansion", "Comspec Communications", 1986,
     "RAM Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_comspec256_install.adf", "manuals/ram_comspec256_manual.txt", "", ""},
    {116, "arm1000", "ARM-1000", "Comspec Communications", 1990,
     "Kickstart switcher", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_arm1000_install.adf", "manuals/ram_arm1000_manual.txt", "", ""},
    {117, "ax2000", "AX-1000 & AX-2000", "Comspec Communications", 1987,
     "Memory Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 1006u, 1u,
     "drivers/ram_ax2000_install.adf", "manuals/ram_ax2000_manual.txt", "", ""},
    {118, "re2000", "RE-2000", "Comspec Communications", 1987,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_re2000_install.adf", "manuals/ram_re2000_manual.txt", "", ""},
    {119, "cortex500plus", "1MB", "Cortex Design Technologies", 1992,
     "Memory Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_cortex500plus_install.adf", "manuals/ram_cortex500plus_manual.txt", "", ""},
    {120, "cortex512", "512K", "Cortex Design Technologies", 1990,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_cortex512_install.adf", "manuals/ram_cortex512_manual.txt", "", ""},
    {121, "cortex2080", "A2000 RAM", "Cortex Design Technologies", 1991,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_cortex2080_install.adf", "manuals/ram_cortex2080_manual.txt", "", ""},
    {122, "cortex580", "A500/A1000 RAM", "Cortex Design Technologies", 1990,
     "Memory Expansion", "side expansion port", "A500, A1000", 0x003u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_cortex580_install.adf", "manuals/ram_cortex580_manual.txt", "", ""},
    {123, "cp500vario", "CP500 / Vario", "CP Computer Peripherie", 1992,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 1843u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_cp500vario_install.adf", "manuals/ram_cp500vario_manual.txt", "", ""},
    {124, "cp500vario2", "CP500 / Vario 2", "CP Computer Peripherie", 1992,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 1843u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_cp500vario2_install.adf", "manuals/ram_cp500vario2_manual.txt", "", ""},
    {125, "cp512", "CP500 512 kB", "CP Computer Peripherie", 1992,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_cp512_install.adf", "manuals/ram_cp512_manual.txt", "", ""},
    {126, "cp500plus", "CP500 plus", "CP Computer Peripherie", 1992,
     "RAM Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_cp500plus_install.adf", "manuals/ram_cp500plus_manual.txt", "", ""},
    {127, "cp500vario3", "CP500 Plus / Vario 3", "CP Computer Peripherie", 1992,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_cp500vario3_install.adf", "manuals/ram_cp500vario3_manual.txt", "", ""},
    {128, "megichip", "MegiChip", "CP Computer Peripherie", 1992,
     "RAM Expansion", "Agnus socket", "A500, A2000", 0x012u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_megichip_install.adf", "manuals/ram_megichip_manual.txt", "manuals/MegiChip.pdf", ""},
    {129, "eliminator", "Kickstart Eliminator", "Creative Microsystems", 1987,
     "Kickstart kit", "Kickstart socket", "A1000", 0x001u,
     3u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 1024u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_eliminator_install.adf", "manuals/ram_eliminator_manual.txt", "manuals/KickstartEliminator_Box.pdf", ""},
    {130, "datalux512", "512k", "Datalux", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_datalux512_install.adf", "manuals/ram_datalux512_manual.txt", "", ""},
    {131, "proramplus", "Pro-RAM Plus", "Datel Electronics", 1990,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_proramplus_install.adf", "manuals/ram_proramplus_manual.txt", "", ""},
    {132, "rammaster2", "RAM-Master II", "Datel Electronics", 1990,
     "Memory Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_rammaster2_install.adf", "manuals/ram_rammaster2_manual.txt", "", ""},
    {133, "bittendorf512", "512K Expansion", "Datentechnik Bittendorf / Amegas Hard- & Software", 1987,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_bittendorf512_install.adf", "manuals/ram_bittendorf512_manual.txt", "", ""},
    {134, "minimegichip", "Mini Megi Chip", "DCE", 1990,
     "RAM Expansion", "Agnus socket", "A500, A2000", 0x012u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_minimegichip_install.adf", "manuals/ram_minimegichip_manual.txt", "manuals/MiniMegiChip_en.pdf", ""},
    {135, "sx2", "SX 2", "DCE", 1995,
     "RAM Expansion", "Agnus socket", "A500, A2000", 0x012u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_sx2_install.adf", "manuals/ram_sx2_manual.txt", "", ""},
    {136, "rc4", "RC4", "Digitronics", 1988,
     "RAM Expansion", "side expansion port Zorro II", "A500 A2000, A3000, A4000", 0x072u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_rc4_install.adf", "manuals/ram_rc4_manual.txt", "", ""},
    {137, "dkb256", "A1000 Expansion 128K/16", "DKB", 1985,
     "RAM Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_dkb256_install.adf", "manuals/ram_dkb256_manual.txt", "", ""},
    {138, "battdisk", "BattDisk", "DKB", 1990,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2012u, 1u,
     "drivers/ram_battdisk_install.adf", "manuals/ram_battdisk_manual.txt", "", ""},
    {139, "dkb1202", "1202", "DKB", 1993,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 2012u, 16u,
     "drivers/ram_dkb1202_install.adf", "manuals/ram_dkb1202_manual.txt", "manuals/DKB-ThePeripheralGuide.pdf", ""},
    {140, "dkb2632", "2632", "DKB", 1992,
     "RAM Expansion", "special (see text),", "A2000", 0x210u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_dkb2632_install.adf", "manuals/ram_dkb2632_manual.txt", "manuals/DKB-ThePeripheralGuide.pdf", "drivers/DKB2632.dms"},
    {141, "dkb3128", "3128", "DKB", 1993,
     "RAM Expansion", "Zorro III", "A3000, A4000", 0x060u,
     6u, 5u, {16384u, 32768u, 65536u, 131072u, 0u, 0u}, 65536u, 0u,
     false, false, 2012u, 14u,
     "drivers/ram_dkb3128_install.adf", "manuals/ram_dkb3128_manual.txt", "manuals/DKB-ThePeripheralGuide.pdf", "drivers/DKB3128-10.dms"},
    {142, "insider", "Insider", "DKB", 1987,
     "RAM Expansion", "68000 socket", "A1000", 0x001u,
     3u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 1024u, 0u,
     false, true, 514u, 10u,
     "drivers/ram_insider_install.adf", "manuals/ram_insider_manual.txt", "", "drivers/Insider_Kwikstart.dms"},
    {143, "insider2", "Insider II", "DKB", 1989,
     "Internal FastRAM Expansion", "68000 socket", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_insider2_install.adf", "manuals/ram_insider2_manual.txt", "", "drivers/InsiderII_Kwikstart.dms"},
    {144, "kwikstart", "KwikStart", "DKB", 1988,
     "Kickstart switcher", "68000 socket", "A1000", 0x001u,
     3u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 1024u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_kwikstart_install.adf", "manuals/ram_kwikstart_manual.txt", "", "drivers/Insider_Kwikstart.dms"},
    {145, "kwikstart2", "KwikStart II", "DKB", 1990,
     "Kickstart switcher", "68000 socket", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_kwikstart2_install.adf", "manuals/ram_kwikstart2_manual.txt", "", ""},
    {146, "megachip2000", "MegAChip 2000", "DKB", 1991,
     "RAM Expansion", "Agnus socket", "A2000", 0x010u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_megachip2000_install.adf", "manuals/ram_megachip2000_manual.txt", "", ""},
    {147, "megachip", "MegAChip 2000/500", "DKB", 1992,
     "RAM Expansion", "Agnus socket", "A500, A2000", 0x012u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_megachip_install.adf", "manuals/ram_megachip_manual.txt", "manuals/DKB-ThePeripheralGuide.pdf", ""},
    {148, "multistart2", "MultiStart II", "DKB", 1991,
     "Kickstart switcher", "Kickstart socket", "A500, A2000", 0x212u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_multistart2_install.adf", "manuals/ram_multistart2_manual.txt", "manuals/DKB-ThePeripheralGuide.pdf", ""},
    {149, "dowling512", "Megaboard 500", "Dowling Computers", 1990,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_dowling512_install.adf", "manuals/ram_dowling512_manual.txt", "", ""},
    {150, "dsk512", "512K Expansion", "DS & K Designs", 1989,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_dsk512_install.adf", "manuals/ram_dsk512_manual.txt", "", ""},
    {151, "cd32frvf", "CD32 FRVF (Fast RAM + RGB Video + FDD)", "e-Maciejka", 2025,
     "Multi-Function Fast RAM + Video Out + 40-Pin FDD Interface", "CD32 rear trapdoor slot", "CD32", 0x100u,
     5u, 4u, {4096u, 8192u, 0u, 0u, 0u, 0u}, 8192u, 0u,
     false, false, 2002u, 81u,
     "drivers/ram_cd32frvf_install.adf", "manuals/ram_cd32frvf_manual.txt", "manuals/CD32FRVF.pdf", ""},
    {152, "chipexb", "ChipEx B", "EchoTronics", 1995,
     "Memory Expansion", "Agnus socket", "A500, A2000", 0x012u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_chipexb_install.adf", "manuals/ram_chipexb_manual.txt", "", ""},
    {153, "ecr515", "1.5 Meg Expansion", "ECR Elettronica", 1991,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ecr515_install.adf", "manuals/ram_ecr515_manual.txt", "", ""},
    {154, "ecr520", "2 Meg Expansion", "ECR Elettronica", 1991,
     "RAM Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_ecr520_install.adf", "manuals/ram_ecr520_manual.txt", "", ""},
    {155, "ecr512", "512K Expansion", "ECR Elettronica", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ecr512_install.adf", "manuals/ram_ecr512_manual.txt", "", ""},
    {156, "eflash4000", "eFlash 4000 & eFlash 4000/2MB", "Elbox", 2003,
     "flash ROM", "Zorro III", "A3000, A4000", 0x060u,
     6u, 5u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 2206u, 44u,
     "drivers/ram_eflash4000_install.adf", "manuals/ram_eflash4000_manual.txt", "", ""},
    {157, "elbox1208", "1200/0-8", "Elbox", 1997,
     "Memory Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 2206u, 7u,
     "drivers/ram_elbox1208_install.adf", "manuals/ram_elbox1208_manual.txt", "", ""},
    {158, "elbox1204", "1200/4", "Elbox", 1997,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 0u, 0u, 0u}, 4096u, 4096u,
     true, true, 2206u, 6u,
     "drivers/ram_elbox1204_install.adf", "manuals/ram_elbox1204_manual.txt", "", ""},
    {159, "elbox501plus", "500+/1", "Elbox", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_elbox501plus_install.adf", "manuals/ram_elbox501plus_manual.txt", "", ""},
    {160, "elbox502", "500/2", "Elbox", 1997,
     "FastRAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 1843u, 0u,
     false, true, 2206u, 1u,
     "drivers/ram_elbox502_install.adf", "manuals/ram_elbox502_manual.txt", "manuals/Elbox_A701B.txt", ""},
    {161, "elbox508", "500/8", "Elbox", 1990,
     "RAM Expansion", "68000 socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_elbox508_install.adf", "manuals/ram_elbox508_manual.txt", "", ""},
    {162, "elbox601", "600/1", "Elbox", 1997,
     "Memory Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_elbox601_install.adf", "manuals/ram_elbox601_manual.txt", "", ""},
    {163, "elboxcdtv2", "CDTV/2", "Elbox", 1997,
     "Memory Expansion", "68000 socket", "CDTV", 0x280u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 2206u, 3u,
     "drivers/ram_elboxcdtv2_install.adf", "manuals/ram_elboxcdtv2_manual.txt", "", ""},
    {164, "elboxcdtv8", "CDTV/8", "Elbox", 1998,
     "RAM Expansion", "68000 socket", "CDTV", 0x280u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 2206u, 4u,
     "drivers/ram_elboxcdtv8_install.adf", "manuals/ram_elboxcdtv8_manual.txt", "", ""},
    {165, "atp500", "ATP-Speicher 500", "Electronic Design", 1992,
     "RAM Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 10676u, 136u,
     "drivers/ram_atp500_install.adf", "manuals/ram_atp500_manual.txt", "", ""},
    {166, "e1204", "E1204", "Elsat", 1993,
     "Memory Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 0u, 0u, 0u}, 4096u, 4096u,
     true, true, 17740u, 0u,
     "drivers/ram_e1204_install.adf", "manuals/ram_e1204_manual.txt", "", "drivers/E1204_E1208-139.dms"},
    {167, "e1208", "E1208", "Elsat", 1996,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 17740u, 0u,
     "drivers/ram_e1208_install.adf", "manuals/ram_e1208_manual.txt", "", "drivers/E1204_E1208-139.dms"},
    {168, "megacdtv", "Mega CDTV", "Elsat", 1993,
     "Memory Expansion", "68000 socket", "CDTV", 0x280u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_megacdtv_install.adf", "manuals/ram_megacdtv_manual.txt", "manuals/MegaCDTV.pdf", "drivers/MegaCDTV.dms"},
    {169, "megaram", "Mega Ram", "Elsat", 1992,
     "memory", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_megaram_install.adf", "manuals/ram_megaram_manual.txt", "", ""},
    {170, "dm7", "DM7 512K Expansion", "ESI", 1987,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_dm7_install.adf", "manuals/ram_dm7_manual.txt", "", ""},
    {171, "ka015", "KA015 Kickstart Switcher", "ESI", 1990,
     "Kickstart Switcher", "Kickstart socket", "A500, A2000", 0x212u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ka015_install.adf", "manuals/ram_ka015_manual.txt", "", ""},
    {172, "referenceram", "Reference RAM", "Evesham Micros", 1992,
     "Memory Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_referenceram_install.adf", "manuals/ram_referenceram_manual.txt", "", "drivers/Reference_CheckUp-203.dms"},
    {173, "baseboard", "BASEboard", "Expansion Systems", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_baseboard_install.adf", "manuals/ram_baseboard_manual.txt", "", ""},
    {174, "baseboard601", "BASEboard 601", "Expansion Systems", 1992,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_baseboard601_install.adf", "manuals/ram_baseboard601_manual.txt", "", ""},
    {175, "baseboard500plus", "BASEboard Plus 4", "Expansion Systems", 1991,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_baseboard500plus_install.adf", "manuals/ram_baseboard500plus_manual.txt", "", ""},
    {176, "dataflyerram", "DataFlyer RAM", "Expansion Systems", 1991,
     "Memory Expansion", "Zorro II", "A500, A1000, A2000, A3000, A4000", 0x073u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 8290u, 2u,
     "drivers/ram_dataflyerram_install.adf", "manuals/ram_dataflyerram_manual.txt", "manuals/DataFlyerRAM.pdf", ""},
    {177, "escortram", "Escort 2 RAM", "Expansion Technologies", 1987,
     "Memory Expansion", "Zorro I", "A1000", 0x001u,
     3u, 2u, {512u, 1024u, 1536u, 2048u, 4096u, 8192u}, 2048u, 0u,
     false, false, 1004u, 14u,
     "drivers/ram_escortram_install.adf", "manuals/ram_escortram_manual.txt", "", ""},
    {178, "phoenix500plus", "Phoenix 1MB", "First Choice Computers", 1992,
     "Memory Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_phoenix500plus_install.adf", "manuals/ram_phoenix500plus_manual.txt", "", ""},
    {179, "xtraram500plus", "Xtra-RAM A500+", "Frontier Software", 1992,
     "RAM Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_xtraram500plus_install.adf", "manuals/ram_xtraram500plus_manual.txt", "", ""},
    {180, "futurevision", "4 MB", "FutureVision", 1987,
     "RAM Expansion", "68000 socket", "A1000", 0x001u,
     3u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 1024u, 0u,
     false, true, 514u, 10u,
     "drivers/ram_futurevision_install.adf", "manuals/ram_futurevision_manual.txt", "manuals/FutureVision4M.pdf", "drivers/FutureVision.dms"},
    {181, "phoenixram", "Phönix-RAM", "Georg Braun", 2005,
     "RAM Expansion", "special (see text),", "A1000", 0x001u,
     3u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 1024u, 0u,
     false, false, 5012u, 21u,
     "drivers/ram_phoenixram_install.adf", "manuals/ram_phoenixram_manual.txt", "", ""},
    {182, "gigatron500", "500 SE", "Gigatron", 1989,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_gigatron500_install.adf", "manuals/ram_gigatron500_manual.txt", "", ""},
    {183, "gigamax", "GigaMax 2000", "Gigatron", 1990,
     "RAM Expansion", "Zorro II", "A2000", 0x010u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_gigamax_install.adf", "manuals/ram_gigamax_manual.txt", "", ""},
    {184, "gigatron1000", "A1000", "Gigatron", 1988,
     "RAM Expansion", "68000 socket", "A1000", 0x001u,
     3u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 1024u, 0u,
     false, true, 514u, 10u,
     "drivers/ram_gigatron1000_install.adf", "manuals/ram_gigatron1000_manual.txt", "", ""},
    {185, "gigatron500plus", "A500 Plus", "Gigatron", 1991,
     "RAM Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_gigatron500plus_install.adf", "manuals/ram_gigatron500plus_manual.txt", "", ""},
    {186, "minimax", "MiniMax 1.8 & MiniMax Plus", "Gigatron", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 1843u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_minimax_install.adf", "manuals/ram_minimax_manual.txt", "manuals/MiniMax_18.pdf", ""},
    {187, "switchitt", "Switch-Itt", "Global Upgrades", 1992,
     "Kickstart Switcher", "Kickstart socket", "A500, A2000", 0x212u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_switchitt_install.adf", "manuals/ram_switchitt_manual.txt", "", ""},
    {188, "m1205", "M1205", "Go Direct", 1993,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 2914u, 1u,
     "drivers/ram_m1205_install.adf", "manuals/ram_m1205_manual.txt", "", ""},
    {189, "rc1000", "RC-1000", "Golden Image", 1991,
     "RAM Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {1024u, 2048u, 4096u, 0u, 0u, 0u}, 4096u, 0u,
     false, false, 1056u, 9u,
     "drivers/ram_rc1000_install.adf", "manuals/ram_rc1000_manual.txt", "", ""},
    {190, "rc2000", "RC-2000", "Golden Image", 1990,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 1056u, 9u,
     "drivers/ram_rc2000_install.adf", "manuals/ram_rc2000_manual.txt", "", ""},
    {191, "rc500", "RC-500", "Golden Image", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_rc500_install.adf", "manuals/ram_rc500_manual.txt", "", ""},
    {192, "gvp2008", "Impact A2000-RAM8", "Great Valley Products", 1991,
     "jumper settings", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2077u, 9u,
     "drivers/ram_gvp2008_install.adf", "manuals/ram_gvp2008_manual.txt", "", ""},
    {193, "insider502", "Insider 2", "Hardital", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 1843u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_insider502_install.adf", "manuals/ram_insider502_manual.txt", "", ""},
    {194, "insider504", "Insider 4", "Hardital", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_insider504_install.adf", "manuals/ram_insider504_manual.txt", "", ""},
    {195, "insider5", "Insider 5", "Hardital", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_insider5_install.adf", "manuals/ram_insider5_manual.txt", "", ""},
    {196, "super8", "Super 8 (Superotto)", "Hardital", 1989,
     "FastRAM expansion", "Zorro II", "A2000", 0x010u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_super8_install.adf", "manuals/ram_super8_manual.txt", "manuals/Super8.pdf", ""},
    {197, "ramjet", "RAM Jet", "Harms Computertechnik", 1993,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 0u, 0u, 0u}, 4096u, 4096u,
     true, false, 2560u, 18u,
     "drivers/ram_ramjet_install.adf", "manuals/ram_ramjet_manual.txt", "", ""},
    {198, "ramjet1204", "RAM Jet 1204", "Harms Computertechnik", 1994,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 0u, 0u, 0u}, 4096u, 4096u,
     true, true, 2560u, 18u,
     "drivers/ram_ramjet1204_install.adf", "manuals/ram_ramjet1204_manual.txt", "", ""},
    {199, "vector520", "Vector 2MB A500i (Professional RAM Board IIIB)", "HK-Computer", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_vector520_install.adf", "manuals/ram_vector520_manual.txt", "", ""},
    {200, "vector570i", "Vector 2MB A570i", "HK-Computer", 1994,
     "RAM Expansion", "special (see text),", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_vector570i_install.adf", "manuals/ram_vector570i_manual.txt", "", ""},
    {201, "vector505", "Vector 512kB A500i (Professional RAM Board IIC)", "HK-Computer", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_vector505_install.adf", "manuals/ram_vector505_manual.txt", "", ""},
    {202, "vector2080", "Vector 8MB A2000i", "HK-Computer", 1991,
     "RAM Expansion", "Zorro II", "A2000", 0x010u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 56u, 3u,
     "drivers/ram_vector2080_install.adf", "manuals/ram_vector2080_manual.txt", "", ""},
    {203, "vector580", "Vector 8MB A500i (Professional RAM Board IIIC)", "HK-Computer", 1991,
     "RAM Expansion", "68000 socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_vector580_install.adf", "manuals/ram_vector580_manual.txt", "", ""},
    {204, "vector1200", "Vector A1200i", "HK-Computer", 1993,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 2092u, 8u,
     "drivers/ram_vector1200_install.adf", "manuals/ram_vector1200_manual.txt", "", ""},
    {205, "vector2000", "Vector A2000i (Professional RAM Board)", "HK-Computer", 1990,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 6148u, 0u,
     "drivers/ram_vector2000_install.adf", "manuals/ram_vector2000_manual.txt", "", ""},
    {206, "megaram512", "Vector Mega RAM", "HK-Computer", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_megaram512_install.adf", "manuals/ram_megaram512_manual.txt", "", ""},
    {207, "he2mca", "HE2MCA", "Home Entertainment Suppliers", 1990,
     "RAM Expansion", "side expansion port", "A500, A1000", 0x003u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_he2mca_install.adf", "manuals/ram_he2mca_manual.txt", "", ""},
    {208, "he500", "HE500", "Home Entertainment Suppliers", 1989,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_he500_install.adf", "manuals/ram_he500_manual.txt", "", ""},
    {209, "adram2080", "AdRAM 2080", "ICD", 1990,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2071u, 4u,
     "drivers/ram_adram2080_install.adf", "manuals/ram_adram2080_manual.txt", "", "drivers/AdRAM-15.dms"},
    {210, "adram505", "AdRAM 505", "ICD", 1989,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_adram505_install.adf", "manuals/ram_adram505_manual.txt", "", ""},
    {211, "adram510", "AdRAM 510 Plus", "ICD", 1992,
     "RAM Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_adram510_install.adf", "manuals/ram_adram510_manual.txt", "", ""},
    {212, "adram520", "AdRAM 520", "ICD", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_adram520_install.adf", "manuals/ram_adram520_manual.txt", "", ""},
    {213, "adram540", "AdRAM 540 & 560", "ICD", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_adram540_install.adf", "manuals/ram_adram540_manual.txt", "", "drivers/AdRAM-15.dms"},
    {214, "wizram", "WizRAM 2.0", "IMtronics", 1990,
     "Jumper Settings", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_wizram_install.adf", "manuals/ram_wizram_manual.txt", "", ""},
    {215, "a600chip2m", "A600 2M ChipRAM", "Individual Computers", 2006,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_a600chip2m_install.adf", "manuals/ram_a600chip2m_manual.txt", "", ""},
    {216, "a603", "A603", "Individual Computers", 2009,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_a603_install.adf", "manuals/ram_a603_manual.txt", "", ""},
    {217, "a604", "A604", "Individual Computers", 2011,
     "memory expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a604_install.adf", "manuals/ram_a604_manual.txt", "", ""},
    {218, "a604n", "A604n", "Individual Computers", 2013,
     "memory expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a604n_install.adf", "manuals/ram_a604n_manual.txt", "", ""},
    {219, "aca1211", "ACA1211", "Individual Computers", 2019,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     false, false, 4626u, 26u,
     "drivers/ram_aca1211_install.adf", "manuals/ram_aca1211_manual.txt", "", ""},
    {220, "ace2", "ACE2 / ACE2b", "Individual Computers", 2018,
     "RAM Expansion", "Agnus socket, Gary socket", "A500, A2000, CDTV", 0x092u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ace2_install.adf", "manuals/ram_ace2_manual.txt", "", ""},
    {221, "bigramplus", "BigRAM Plus", "Individual Computers", 2012,
     "memory expansion", "Zorro III", "A3000, A4000", 0x060u,
     6u, 5u, {262144u, 0u, 0u, 0u, 0u, 0u}, 262144u, 0u,
     false, false, 3643u, 32u,
     "drivers/ram_bigramplus_install.adf", "manuals/ram_bigramplus_manual.txt", "", ""},
    {222, "kickflash", "Kickflash", "Individual Computers", 2004,
     "Flash ROM", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, true, 4626u, 10u,
     "drivers/ram_kickflash_install.adf", "manuals/ram_kickflash_manual.txt", "", ""},
    {223, "amram512", "AMRAM512", "Inpholink", 1989,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_amram512_install.adf", "manuals/ram_amram512_manual.txt", "", ""},
    {224, "amram513", "AMRAM513", "Inpholink", 1991,
     "RAM Expansion", "Gary socket, trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_amram513_install.adf", "manuals/ram_amram513_manual.txt", "", ""},
    {225, "aries", "Aries", "Integrated Memory Products", 1991,
     "Memory Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2104u, 4u,
     "drivers/ram_aries_install.adf", "manuals/ram_aries_manual.txt", "", ""},
    {226, "ims512", "IM-S512", "Intelligent Memory", 1990,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_ims512_install.adf", "manuals/ram_ims512_manual.txt", "", ""},
    {227, "mx8000", "MX 8000 Plus", "Intelligent Memory", 1990,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_mx8000_install.adf", "manuals/ram_mx8000_manual.txt", "", ""},
    {228, "improram", "Pro-RAM", "Intelligent Memory", 1989,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 1843u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_improram_install.adf", "manuals/ram_improram_manual.txt", "", ""},
    {229, "meta4", "Meta 4", "Interactive Video Systems", 1990,
     "Fast RAM expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {1024u, 2048u, 4096u, 0u, 0u, 0u}, 4096u, 0u,
     false, false, 2112u, 64u,
     "drivers/ram_meta4_install.adf", "manuals/ram_meta4_manual.txt", "", ""},
    {230, "jann256", "A1000 Expansion 256K", "Jann Datentechnik", 1986,
     "RAM Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_jann256_install.adf", "manuals/ram_jann256_manual.txt", "", ""},
    {231, "jec512", "512k", "JEC", 1991,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_jec512_install.adf", "manuals/ram_jec512_manual.txt", "", ""},
    {232, "ps2adapter", "PS2 Adapter", "Jochen Koob & Markus Rupprecht", 1996,
     "RAM Expansion", "special (see text)", "A3000", 0x220u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ps2adapter_install.adf", "manuals/ram_ps2adapter_manual.txt", "", ""},
    {233, "simmfonie", "SIMMfonie", "Kato Development", 1998,
     "RAM Expansion", "special (see text)", "A3000", 0x220u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_simmfonie_install.adf", "manuals/ram_simmfonie_manual.txt", "", ""},
    {234, "ammeg", "Ammeg1", "Kline-Tronics", 1987,
     "RAM Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_ammeg_install.adf", "manuals/ram_ammeg_manual.txt", "", ""},
    {235, "golem500plus", "Golem 1MB", "Kupke", 1991,
     "RAM Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_golem500plus_install.adf", "manuals/ram_golem500plus_manual.txt", "", ""},
    {236, "golem500", "Golem 512k", "Kupke", 1991,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_golem500_install.adf", "manuals/ram_golem500_manual.txt", "", ""},
    {237, "golemrambox", "Golem RAM Box", "Kupke", 1987,
     "memory expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {1024u, 2048u, 4096u, 0u, 0u, 0u}, 4096u, 0u,
     false, false, 221u, 0u,
     "drivers/ram_golemrambox_install.adf", "manuals/ram_golemrambox_manual.txt", "manuals/Golem_RAM_Box_1000.pdf", ""},
    {238, "golemrambox500", "Golem RAM Box (A500)", "Kupke", 1988,
     "RAM Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {1024u, 2048u, 4096u, 0u, 0u, 0u}, 4096u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_golemrambox500_install.adf", "manuals/ram_golemrambox500_manual.txt", "", ""},
    {239, "golemramcard", "Golem RAM-Card", "Kupke", 1990,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2073u, 3u,
     "drivers/ram_golemramcard_install.adf", "manuals/ram_golemramcard_manual.txt", "manuals/GolemRAMCard.pdf", "drivers/GolemRAMCard.dms"},
    {240, "golemramcard500", "Golem RAM-Card (A500)", "Kupke", 1990,
     "RAM Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 221u, 0u,
     "drivers/ram_golemramcard500_install.adf", "manuals/ram_golemramcard500_manual.txt", "", ""},
    {241, "kickstartmodul", "Kickstart / Clock Modul A1000", "Kupke", 1987,
     "Kickstart and Clock Module", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, true, 514u, 10u,
     "drivers/ram_kickstartmodul_install.adf", "manuals/ram_kickstartmodul_manual.txt", "", ""},
    {242, "kickstartswitcher", "Kickstart Switcher A500/A2000", "Kupke", 1989,
     "Kickstart Module and Switcher", "side expansion port CPU slot", "A500 A2000", 0x012u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_kickstartswitcher_install.adf", "manuals/ram_kickstartswitcher_manual.txt", "", ""},
    {243, "microhalfmega", "Micro Half Mega", "Logica", 1992,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_microhalfmega_install.adf", "manuals/ram_microhalfmega_manual.txt", "", ""},
    {244, "micromega", "Micro Mega", "Logica", 1992,
     "RAM Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_micromega_install.adf", "manuals/ram_micromega_manual.txt", "", ""},
    {245, "mousekick", "MouseKick", "Logica", 1992,
     "Kickstart Switcher", "Kickstart socket", "A500, A2000", 0x212u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_mousekick_install.adf", "manuals/ram_mousekick_manual.txt", "manuals/Mousekick.pdf", ""},
    {246, "omega1200", "OMega 1200", "Logica", 1994,
     "FastRAM expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 2092u, 8u,
     "drivers/ram_omega1200_install.adf", "manuals/ram_omega1200_manual.txt", "manuals/OMega1200.pdf", "drivers/OMega1200.dms"},
    {247, "a52mb", "A52Mb", "M-Tec", 1993,
     "Memory Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a52mb_install.adf", "manuals/ram_a52mb_manual.txt", "", ""},
    {248, "a52mbzip", "A52MbZIP", "M-Tec", 1993,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a52mbzip_install.adf", "manuals/ram_a52mbzip_manual.txt", "", ""},
    {249, "mtec512", "512", "M-Tec", 1993,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_mtec512_install.adf", "manuals/ram_mtec512_manual.txt", "", ""},
    {250, "mtec2008", "8 MB Fastram for A2000", "M-Tec", 1996,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2192u, 34u,
     "drivers/ram_mtec2008_install.adf", "manuals/ram_mtec2008_manual.txt", "manuals/MTec_8MB-A2000.pdf", ""},
    {251, "mtec1200", "A1200", "M-Tec", 1993,
     "FPU", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 0u, 0u, 0u}, 4096u, 4096u,
     true, true, 2092u, 8u,
     "drivers/ram_mtec1200_install.adf", "manuals/ram_mtec1200_manual.txt", "manuals/MTec_A1200.pdf", ""},
    {252, "mtec1201", "A1201", "M-Tec", 1995,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 1024u, 4096u,
     false, true, 2092u, 8u,
     "drivers/ram_mtec1201_install.adf", "manuals/ram_mtec1201_manual.txt", "", ""},
    {253, "mtec1200lc", "M1200", "M-Tec", 1997,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 0u, 0u, 0u}, 4096u, 4096u,
     true, true, 2192u, 5u,
     "drivers/ram_mtec1200lc_install.adf", "manuals/ram_mtec1200lc_manual.txt", "", ""},
    {254, "megakick", "MegaKick", "MacroSystem", 1990,
     "Kickstart switcher", "Kickstart socket", "A500, A2000", 0x212u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_megakick_install.adf", "manuals/ram_megakick_manual.txt", "manuals/MegaKick.pdf", ""},
    {255, "multimegabox", "Multi Mega Box", "MacroSystem", 1991,
     "Memory Expansion", "side expansion port", "A500, A1000", 0x003u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_multimegabox_install.adf", "manuals/ram_multimegabox_manual.txt", "", ""},
    {256, "multimega2", "Multi Mega II", "MacroSystem", 1991,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 26230u, 131u,
     "drivers/ram_multimega2_install.adf", "manuals/ram_multimega2_manual.txt", "manuals/MultiMega2.pdf", ""},
    {257, "maindatakick", "Main-Data Kick 2.0", "Mainhattan Data", 1991,
     "Kickstart Switcher", "Kickstart socket", "A500, A2000", 0x212u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_maindatakick_install.adf", "manuals/ram_maindatakick_manual.txt", "", "drivers/Main-Data_Kick2.0-20.dms"},
    {258, "marpet1208", "A1200 8Mb RAM/FPU/RTC (M1207)", "Marpet Developments", 1995,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 2194u, 1u,
     "drivers/ram_marpet1208_install.adf", "manuals/ram_marpet1208_manual.txt", "", ""},
    {259, "marpet500", "MP500 (MP500A/MP500B)", "Marpet Developments", 1993,
     "RAM Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_marpet500_install.adf", "manuals/ram_marpet500_manual.txt", "", ""},
    {260, "marpet502", "MP502A", "Marpet Developments", 1993,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_marpet502_install.adf", "manuals/ram_marpet502_manual.txt", "", ""},
    {261, "marpet602", "MP602A", "Marpet Developments", 1994,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_marpet602_install.adf", "manuals/ram_marpet602_manual.txt", "", ""},
    {262, "marpet604", "MP604A", "Marpet Developments", 1992,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_marpet604_install.adf", "manuals/ram_marpet604_manual.txt", "", ""},
    {263, "fastram2000", "FastRAM 2000", "Masoboshi", 1991,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_fastram2000_install.adf", "manuals/ram_fastram2000_manual.txt", "", ""},
    {264, "smartcard", "SmartCard (SC-201)", "Masoboshi", 1992,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2157u, 1u,
     "drivers/ram_smartcard_install.adf", "manuals/ram_smartcard_manual.txt", "manuals/SmartCard.pdf", ""},
    {265, "maximegs", "Maximegs", "Memory and Storage Technology", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_maximegs_install.adf", "manuals/ram_maximegs_manual.txt", "", ""},
    {266, "micromegs", "Micromegs", "Memory and Storage Technology", 1989,
     "RAM Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, true, 514u, 10u,
     "drivers/ram_micromegs_install.adf", "manuals/ram_micromegs_manual.txt", "", ""},
    {267, "minimegs", "Minimegs", "Memory and Storage Technology", 1989,
     "Memory Expansion", "side expansion port", "A500, A1000", 0x003u,
     4u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_minimegs_install.adf", "manuals/ram_minimegs_manual.txt", "manuals/Minimegs.pdf", ""},
    {268, "octoplus", "OctoPlus", "Memory and Storage Technology", 1989,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_octoplus_install.adf", "manuals/ram_octoplus_manual.txt", "", ""},
    {269, "mes512", "MES 512kB Card", "Memory Expansion Systems", 1989,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_mes512_install.adf", "manuals/ram_mes512_manual.txt", "", ""},
    {270, "message512", "M-512c", "Message Computer", 1987,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_message512_install.adf", "manuals/ram_message512_manual.txt", "", ""},
    {271, "lamm768", "MegAmiga", "Michael Lamm Computersysteme", 1987,
     "Memory Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_lamm768_install.adf", "manuals/ram_lamm768_manual.txt", "", ""},
    {272, "michigan256k", "256k", "Michigan Software", 1986,
     "RAM Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_michigan256k_install.adf", "manuals/ram_michigan256k_manual.txt", "", ""},
    {273, "cdtvram", "CDTV RAM", "Micro-Luc", 1994,
     "Memory Expansion", "68000 socket", "CDTV", 0x280u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_cdtvram_install.adf", "manuals/ram_cdtvram_manual.txt", "", ""},
    {274, "8up", "8-Up!", "Microbotics", 1988,
     "SIMM version", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 1010u, 3u,
     "drivers/ram_8up_install.adf", "manuals/ram_8up_manual.txt", "manuals/8Up.pdf", "drivers/8Up_StarBoard2.dms"},
    {275, "fivepower", "FivePower", "Microbotics", 1988,
     "RAM Expansion", "Zorro II", "A2000", 0x010u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_fivepower_install.adf", "manuals/ram_fivepower_manual.txt", "", ""},
    {276, "m103", "M103", "Microbotics", 1986,
     "RAM Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_m103_install.adf", "manuals/ram_m103_manual.txt", "", ""},
    {277, "m501", "M501", "Microbotics", 1987,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_m501_install.adf", "manuals/ram_m501_manual.txt", "", ""},
    {278, "m501s", "M501-s", "Microbotics", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_m501s_install.adf", "manuals/ram_m501s_manual.txt", "", ""},
    {279, "m502", "M502", "Microbotics", 1991,
     "RAM Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_m502_install.adf", "manuals/ram_m502_manual.txt", "", ""},
    {280, "mbx1200", "MBX 1200 & 1200z", "Microbotics", 1993,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 1010u, 129u,
     "drivers/ram_mbx1200_install.adf", "manuals/ram_mbx1200_manual.txt", "manuals/MBX_1200z.pdf", "drivers/MBX1200.dms"},
    {281, "starboard2", "StarBoard 2", "Microbotics", 1986,
     "memory", "side expansion port", "A1000", 0x001u,
     4u, 2u, {1024u, 2048u, 4096u, 0u, 0u, 0u}, 4096u, 0u,
     true, true, 1010u, 0u,
     "drivers/ram_starboard2_install.adf", "manuals/ram_starboard2_manual.txt", "manuals/Starboard2.pdf", "drivers/8Up_StarBoard2.dms"},
    {282, "starboard500", "StarBoard 2 / 500", "Microbotics", 1988,
     "RAM Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     true, true, 1010u, 0u,
     "drivers/ram_starboard500_install.adf", "manuals/ram_starboard500_manual.txt", "manuals/Starboard2.pdf", "drivers/8Up_StarBoard2.dms"},
    {283, "micron", "Amiga Memory", "Micron Technology", 1987,
     "Memory Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 1023u, 1u,
     "drivers/ram_micron_install.adf", "manuals/ram_micron_manual.txt", "", "drivers/MicronMemoryBoard.dms"},
    {284, "micron1000", "Amiga Memory A1000", "Micron Technology", 1987,
     "Memory Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 1023u, 1u,
     "drivers/ram_micron1000_install.adf", "manuals/ram_micron1000_manual.txt", "", "drivers/MicronMemoryBoard.dms"},
    {285, "micron500", "Amiga Memory A500", "Micron Technology", 1988,
     "Memory Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 1023u, 1u,
     "drivers/ram_micron500_install.adf", "manuals/ram_micron500_manual.txt", "", "drivers/MicronMemoryBoard.dms"},
    {286, "ra5010", "A500 2MB (ra-i5010)", "MicroniK", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ra5010_install.adf", "manuals/ram_ra5010_manual.txt", "", ""},
    {287, "ra5020", "A500+ 1MB (ra-i5020)", "MicroniK", 1990,
     "RAM Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ra5020_install.adf", "manuals/ram_ra5020_manual.txt", "", ""},
    {288, "ra5015", "A600 1MB (ra-i5015)", "MicroniK", 1990,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_ra5015_install.adf", "manuals/ram_ra5015_manual.txt", "", ""},
    {289, "micronik512", "Mega RAM", "MicroniK", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_micronik512_install.adf", "manuals/ram_micronik512_manual.txt", "", ""},
    {290, "ra1208", "RA-1208 (ra-5035)", "MicroniK", 1996,
     "FastRAM expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 1u, 170u,
     "drivers/ram_ra1208_install.adf", "manuals/ram_ra1208_manual.txt", "manuals/RA-1208.pdf", ""},
    {291, "ra1208mk2", "RA-1208/2 (ra-6032)", "MicroniK", 1996,
     "FastRAM expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 5632u, 8192u, 9216u}, 4096u, 5632u,
     true, true, 1u, 170u,
     "drivers/ram_ra1208mk2_install.adf", "manuals/ram_ra1208mk2_manual.txt", "", ""},
    {292, "ra1210", "RA-1210 (ra-i5031 & ra-i5032)", "MicroniK / Utech", 1994,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 5632u, 8192u, 9216u}, 4096u, 5632u,
     true, true, 1u, 170u,
     "drivers/ram_ra1210_install.adf", "manuals/ram_ra1210_manual.txt", "", ""},
    {293, "neuroth502", "Mega 2/8", "Neuroth Hardware Design", 1991,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_neuroth502_install.adf", "manuals/ram_neuroth502_manual.txt", "", ""},
    {294, "neuroth512", "512", "Neuroth Hardware Design", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_neuroth512_install.adf", "manuals/ram_neuroth512_manual.txt", "", ""},
    {295, "nhs2mb", "NHS 2 MB RAM A500", "New Hard & Soft", 1990,
     "Memory Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_nhs2mb_install.adf", "manuals/ram_nhs2mb_manual.txt", "", ""},
    {296, "nhs512", "NHS 512kB RAM", "New Hard & Soft", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_nhs512_install.adf", "manuals/ram_nhs512_manual.txt", "", ""},
    {297, "psram", "PSram", "New Media Corporation", 1992,
     "Memory Expansion", "PCMCIA", "A600, A1200", 0x00Cu,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 0u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_psram_install.adf", "manuals/ram_psram_manual.txt", "", ""},
    {298, "newtronicplus1", "Plus 1", "Newtronic Technologies", 1987,
     "Memory Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_newtronicplus1_install.adf", "manuals/ram_newtronicplus1_manual.txt", "", ""},
    {299, "newtronicplus2", "Plus 2", "Newtronic Technologies", 1987,
     "RAM Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_newtronicplus2_install.adf", "manuals/ram_newtronicplus2_manual.txt", "", ""},
    {300, "2mb570", "2MB RAM for A570", "Nicolas Welte", 2003,
     "RAM Expansion", "special (see text),", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_2mb570_install.adf", "manuals/ram_2mb570_manual.txt", "", ""},
    {301, "nikol256k", "256k", "Nikol & Company", 1986,
     "RAM Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_nikol256k_install.adf", "manuals/ram_nikol256k_manual.txt", "", ""},
    {302, "re12", "RE12", "Omega Datentechnik", 1991,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_re12_install.adf", "manuals/ram_re12_manual.txt", "", ""},
    {303, "re2", "RE2", "Omega Datentechnik", 1992,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_re2_install.adf", "manuals/ram_re2_manual.txt", "", ""},
    {304, "re3", "RE3", "Omega Datentechnik", 1991,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 1843u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_re3_install.adf", "manuals/ram_re3_manual.txt", "", ""},
    {305, "re4", "RE4", "Omega Datentechnik", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_re4_install.adf", "manuals/ram_re4_manual.txt", "", ""},
    {306, "re5", "RE5", "Omega Datentechnik", 1991,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_re5_install.adf", "manuals/ram_re5_manual.txt", "", ""},
    {307, "re8", "RE8", "Omega Datentechnik", 1991,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2145u, 1u,
     "drivers/ram_re8_install.adf", "manuals/ram_re8_manual.txt", "", ""},
    {308, "re9", "RE9", "Omega Datentechnik", 1992,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2145u, 1u,
     "drivers/ram_re9_install.adf", "manuals/ram_re9_manual.txt", "", ""},
    {309, "pyramid501", "Pyramid RAM A500", "Omni-Eureka Electronics / Pyramid", 1992,
     "A500", "trapdoor slot", "A500, A500+", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_pyramid501_install.adf", "manuals/ram_pyramid501_manual.txt", "", ""},
    {310, "pyramid601", "Pyramid RAM A600", "Omni-Eureka Electronics / Pyramid", 1993,
     "Notes", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_pyramid601_install.adf", "manuals/ram_pyramid601_manual.txt", "", ""},
    {311, "pg512", "PG 512K Expansion", "P.G. Elettronica", 1990,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_pg512_install.adf", "manuals/ram_pg512_manual.txt", "", ""},
    {312, "xpander2mb", "Xpander II 2 MB RAM", "Pacific Cypress", 1987,
     "Memory Expansion", "Zorro I", "A1000", 0x001u,
     3u, 2u, {512u, 1024u, 1536u, 2048u, 4096u, 8192u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_xpander2mb_install.adf", "manuals/ram_xpander2mb_manual.txt", "", ""},
    {313, "advantage", "The Advantage", "Pacific Peripherals", 1987,
     "Memory Expansion", "Zorro I", "A1000", 0x001u,
     3u, 2u, {512u, 1024u, 1536u, 2048u, 4096u, 8192u}, 2048u, 0u,
     false, false, 2112u, 2u,
     "drivers/ram_advantage_install.adf", "manuals/ram_advantage_manual.txt", "", ""},
    {314, "blizzard1200", "Blizzard 1200 / 4", "Phase 5 Digital Products", 1993,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 8512u, 6u,
     "drivers/ram_blizzard1200_install.adf", "manuals/ram_blizzard1200_manual.txt", "", ""},
    {315, "8m3b", "8 MEG RAM Board", "Phoenix Microtechnologies", 1990,
     "FastRAM expansion", "side expansion port", "A500, A1000", 0x003u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, true, 514u, 10u,
     "drivers/ram_8m3b_install.adf", "manuals/ram_8m3b_manual.txt", "", ""},
    {316, "am501", "AM501", "Phoenix Microtechnologies", 1990,
     "memory expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_am501_install.adf", "manuals/ram_am501_manual.txt", "", ""},
    {317, "phoenix8mb", "8MB RAM", "Phoenix Microtechnologies", 1991,
     "RAM Expansion", "special (see text),", "A1000", 0x001u,
     3u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 1024u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_phoenix8mb_install.adf", "manuals/ram_phoenix8mb_manual.txt", "", ""},
    {318, "at8mexp", "AT8MEXP", "Power Computing", 1993,
     "RAM Expansion", "side expansion port", "A1000, A500", 0x003u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 34951u, 0u,
     "drivers/ram_at8mexp_install.adf", "manuals/ram_at8mexp_manual.txt", "", ""},
    {319, "pc1204", "PC1204", "Power Computing", 1993,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 0u, 0u, 0u}, 4096u, 4096u,
     true, true, 2092u, 8u,
     "drivers/ram_pc1204_install.adf", "manuals/ram_pc1204_manual.txt", "", ""},
    {320, "pc1208", "PC1208", "Power Computing", 1993,
     "FastRAM expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 655u, 0u,
     "drivers/ram_pc1208_install.adf", "manuals/ram_pc1208_manual.txt", "", ""},
    {321, "pc515", "PC515", "Power Computing", 1990,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_pc515_install.adf", "manuals/ram_pc515_manual.txt", "", ""},
    {322, "pc526", "PC526", "Power Computing", 1990,
     "RAM Expansion", "side expansion port", "A1000, A500", 0x003u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 34951u, 0u,
     "drivers/ram_pc526_install.adf", "manuals/ram_pc526_manual.txt", "", ""},
    {323, "promigos512", "Promigos 512k", "Pro-Computer", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_promigos512_install.adf", "manuals/ram_promigos512_manual.txt", "", ""},
    {324, "se2000", "SE 2000", "Profex Electronics", 1988,
     "RAM Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 211u, 0u,
     "drivers/ram_se2000_install.adf", "manuals/ram_se2000_manual.txt", "", ""},
    {325, "exp1000", "EXP-1000", "Progressive Peripherals & Software", 1988,
     "Memory Expansion", "68000 socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_exp1000_install.adf", "manuals/ram_exp1000_manual.txt", "", ""},
    {326, "exp512", "EXP-512", "Progressive Peripherals & Software", 1988,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_exp512_install.adf", "manuals/ram_exp512_manual.txt", "", ""},
    {327, "exp8000", "EXP-8000+", "Progressive Peripherals & Software", 1988,
     "Memory Expansion", "68000 socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     true, false, 756u, 2u,
     "drivers/ram_exp8000_install.adf", "manuals/ram_exp8000_manual.txt", "", ""},
    {328, "megaboard2000", "Megaboard 2000", "Progressive Peripherals & Software", 1989,
     "Memory Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_megaboard2000_install.adf", "manuals/ram_megaboard2000_manual.txt", "", ""},
    {329, "proram2000", "ProRAM 2000", "Progressive Peripherals & Software", 1989,
     "Memory Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 1023u, 2u,
     "drivers/ram_proram2000_install.adf", "manuals/ram_proram2000_manual.txt", "", ""},
    {330, "proram3000", "ProRAM 3000", "Progressive Peripherals & Software", 1991,
     "Memory Expansion", "Zorro III", "A3000, A4000", 0x060u,
     6u, 5u, {4096u, 8192u, 16384u, 32768u, 65536u, 0u}, 16384u, 0u,
     false, false, 2026u, 120u,
     "drivers/ram_proram3000_install.adf", "manuals/ram_proram3000_manual.txt", "", ""},
    {331, "megaboard2", "MegaBoard 2", "Promiga / Progressive Peripherals & Software", 1986,
     "RAM Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, true, 514u, 10u,
     "drivers/ram_megaboard2_install.adf", "manuals/ram_megaboard2_manual.txt", "", ""},
    {332, "protar512", "512k", "Protar", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_protar512_install.adf", "manuals/ram_protar512_manual.txt", "manuals/Protar_512k.pdf", ""},
    {333, "proton", "Amiga RAM Board", "Proton Microelectronics", 1987,
     "RAM expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_proton_install.adf", "manuals/ram_proton_manual.txt", "", ""},
    {334, "amifast", "AmiFAST 3000", "ProvTech", 1997,
     "four socket version", "special (see text)", "A3000", 0x220u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_amifast_install.adf", "manuals/ram_amifast_manual.txt", "", ""},
    {335, "amifast2", "AmiFAST-II", "ProvTech", 1997,
     "RAM Expansion", "special (see text)", "A3000T", 0x220u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_amifast2_install.adf", "manuals/ram_amifast2_manual.txt", "", ""},
    {336, "eureka502", "Eureka 2MB", "Pyramid / Omni-Eureka Electronics", 1992,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_eureka502_install.adf", "manuals/ram_eureka502_manual.txt", "", ""},
    {337, "eureka504", "Eureka 4MB", "Pyramid / Omni-Eureka Electronics", 1992,
     "Chip and/or Fast RAM expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_eureka504_install.adf", "manuals/ram_eureka504_manual.txt", "manuals/Eureka4MB_de.pdf", ""},
    {338, "eureka512", "Eureka 512kB", "Pyramid / Omni-Eureka Electronics", 1992,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_eureka512_install.adf", "manuals/ram_eureka512_manual.txt", "", ""},
    {339, "rca120", "RCA120", "Pyramid / Omni-Eureka Electronics", 1993,
     "Memory Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 2640u, 10u,
     "drivers/ram_rca120_install.adf", "manuals/ram_rca120_manual.txt", "manuals/RCA120_de.pdf", ""},
    {340, "access32", "Access 32", "Ralf Jochheim Computer Tuning", 1991,
     "RAM Expansion", "special (see text),", "A2000", 0x210u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 2052u, 32u,
     "drivers/ram_access32_install.adf", "manuals/ram_access32_manual.txt", "manuals/Access32.pdf", "drivers/Access32.dms"},
    {341, "ca2000", "CA 2000.01", "Ralf Jochheim Computer Tuning", 1990,
     "Memory Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2052u, 1u,
     "drivers/ram_ca2000_install.adf", "manuals/ram_ca2000_manual.txt", "manuals/CA2000_01.pdf", ""},
    {342, "ca500", "CA 500.01", "Ralf Jochheim Computer Tuning", 1991,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_ca500_install.adf", "manuals/ram_ca500_manual.txt", "", ""},
    {343, "ramfighter", "RAM Fighter 2000", "RBW Elektronik", 1991,
     "DIP switch settings", "Zorro II", "A2000", 0x010u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 34659u, 18u,
     "drivers/ram_ramfighter_install.adf", "manuals/ram_ramfighter_manual.txt", "", ""},
    {344, "rex9246", "Autoboot Eprom Card (9246)", "Rex Datentechnik", 1990,
     "RAM Expansion", "side expansion port", "A500, A1000", 0x003u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_rex9246_install.adf", "manuals/ram_rex9246_manual.txt", "", ""},
    {345, "rex9297", "9297", "Rex Datentechnik / Rauer+Klaas", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_rex9297_install.adf", "manuals/ram_rex9297_manual.txt", "manuals/Rex9297.pdf", ""},
    {346, "rex9201", "A500 512K (9201)", "Rex Datentechnik", 1989,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_rex9201_install.adf", "manuals/ram_rex9201_manual.txt", "", ""},
    {347, "rex9207", "A500 512K Kit (9207)", "Rex Datentechnik", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_rex9207_install.adf", "manuals/ram_rex9207_manual.txt", "", ""},
    {348, "rex9204", "Eprom Card 1 MB (9204, Megacart)", "Rex Datentechnik", 1989,
     "EPROM reader", "side expansion port", "A500, A1000", 0x003u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_rex9204_install.adf", "manuals/ram_rex9204_manual.txt", "", ""},
    {349, "rex9208", "Eprom Card 2 MB (9208)", "Rex Datentechnik", 1989,
     "RAM Expansion", "side expansion port", "A500, A1000", 0x003u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_rex9208_install.adf", "manuals/ram_rex9208_manual.txt", "", ""},
    {350, "rex9233", "Kickstart Switcher (9233)", "Rex Datentechnik", 1989,
     "Kickstart Switcher", "Kickstart socket", "A500, A2000", 0x212u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_rex9233_install.adf", "manuals/ram_rex9233_manual.txt", "", ""},
    {351, "rex9234", "Kickstart Switcher (9234)", "Rex Datentechnik", 1990,
     "Kickstart switcher", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_rex9234_install.adf", "manuals/ram_rex9234_manual.txt", "", ""},
    {352, "a2mb500", "A2MB-500", "Roßmöller Handshake", 1988,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a2mb500_install.adf", "manuals/ram_a2mb500_manual.txt", "manuals/A2MB500.pdf", ""},
    {353, "a512", "A512", "Roßmöller Handshake", 1988,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a512_install.adf", "manuals/ram_a512_manual.txt", "", ""},
    {354, "a8mb1000", "A8MB-1000", "Roßmöller Handshake", 1989,
     "jumper settings", "68000 socket", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_a8mb1000_install.adf", "manuals/ram_a8mb1000_manual.txt", "manuals/A8MB1000-german.pdf", "drivers/A8MB1000.dms"},
    {355, "a8mb2000", "A8MB-2000", "Roßmöller Handshake", 1989,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2588u, 8u,
     "drivers/ram_a8mb2000_install.adf", "manuals/ram_a8mb2000_manual.txt", "manuals/A8MB-2000.pdf", ""},
    {356, "a8mb4", "A8MB-4", "Roßmöller Handshake", 1992,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_a8mb4_install.adf", "manuals/ram_a8mb4_manual.txt", "", ""},
    {357, "rm2mc", "RM2MC", "Roctec", 1991,
     "RAM Expansion", "trapdoor slot, Gary socket, 68000 socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_rm2mc_install.adf", "manuals/ram_rm2mc_manual.txt", "", ""},
    {358, "rm550", "RM550C", "Roctec", 1991,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_rm550_install.adf", "manuals/ram_rm550_manual.txt", "", ""},
    {359, "powrcard", "Pow-R-Card", "RS Data Systems", 1986,
     "RAM Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_powrcard_install.adf", "manuals/ram_powrcard_manual.txt", "", ""},
    {360, "axram", "AX-RAM", "S.E. Watts Electronics", 1989,
     "Memory Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_axram_install.adf", "manuals/ram_axram_manual.txt", "", "drivers/AX-RAM-21.dms"},
    {361, "axram4", "AX-RAM FOUR", "S.E. Watts Electronics", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_axram4_install.adf", "manuals/ram_axram4_manual.txt", "manuals/AX-RAM_Four.pdf", "drivers/AX-RAM-21.dms"},
    {362, "sewattschip", "AX2000", "S.E. Watts Electronics", 1992,
     "Memory Expansion", "Agnus socket", "A500, A2000", 0x012u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_sewattschip_install.adf", "manuals/ram_sewattschip_manual.txt", "", ""},
    {363, "sidestore", "Side Store", "Side Effects", 1986,
     "RAM Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_sidestore_install.adf", "manuals/ram_sidestore_manual.txt", "", ""},
    {364, "a41200", "Turbotech A41200 (CB117)", "Siren Software", 1993,
     "Memory Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 0u, 0u, 0u}, 4096u, 4096u,
     true, true, 34952u, 0u,
     "drivers/ram_a41200_install.adf", "manuals/ram_a41200_manual.txt", "", ""},
    {365, "skyles256", "A1000 256 kB Memory", "Skyles Electric Works", 1986,
     "RAM Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_skyles256_install.adf", "manuals/ram_skyles256_manual.txt", "", ""},
    {366, "skyles500i512", "A500 0.5 MB Memory", "Skyles Electric Works", 1987,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_skyles500i512_install.adf", "manuals/ram_skyles500i512_manual.txt", "", ""},
    {367, "fattrapper", "FatTrapper", "Spirit Technology", 1990,
     "Memory Expansion", "trapdoor slot, CPU slot", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_fattrapper_install.adf", "manuals/ram_fattrapper_manual.txt", "manuals/FatTrapper.pdf", "drivers/FatTrapper-10.dms"},
    {368, "inboard1000", "Inboard 1000 (IN1000)", "Spirit Technology", 1987,
     "FastRAM expansion", "68000 socket", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, true, 2034u, 1u,
     "drivers/ram_inboard1000_install.adf", "manuals/ram_inboard1000_manual.txt", "manuals/Inboard1000.txt", "drivers/Inboard1000-10-8710.dms"},
    {369, "inboard500", "Inboard 500 (IN500)", "Spirit Technology", 1987,
     "RAM Expansion", "68000 socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 1843u, 0u,
     false, false, 2034u, 2u,
     "drivers/ram_inboard500_install.adf", "manuals/ram_inboard500_manual.txt", "manuals/SpiritTechnology-Brochure.pdf", ""},
    {370, "octabyte", "Octabyte", "Spirit Technology", 1990,
     "Memory Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2034u, 6u,
     "drivers/ram_octabyte_install.adf", "manuals/ram_octabyte_manual.txt", "manuals/SpiritTechnology-Brochure.pdf", "drivers/Octabyte-10.dms"},
    {371, "sin500", "SIN500-2", "Spirit Technology", 1988,
     "RAM Expansion", "68000 socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 2034u, 3u,
     "drivers/ram_sin500_install.adf", "manuals/ram_sin500_manual.txt", "manuals/SIN500-2.pdf", "drivers/SIN500-2.dms"},
    {372, "trapper", "Trapper (SC501)", "Spirit Technology", 1989,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_trapper_install.adf", "manuals/ram_trapper_manual.txt", "manuals/SpiritTechnology-Brochure.pdf", ""},
    {373, "xram", "X-RAM", "Spirit Technology", 1990,
     "Memory Expansion / Expansion Chassis", "side expansion port", "A500, A1000", 0x003u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 2034u, 6u,
     "drivers/ram_xram_install.adf", "manuals/ram_xram_manual.txt", "manuals/SpiritTechnology-Brochure.pdf", "drivers/Octabyte-10.dms"},
    {374, "starpoint", "256k RAM Board", "Starpoint Software", 1986,
     "RAM Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_starpoint_install.adf", "manuals/ram_starpoint_manual.txt", "", ""},
    {375, "memoryplus", "Memory Plus", "Subordinate Systems", 1987,
     "RAM Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_memoryplus_install.adf", "manuals/ram_memoryplus_manual.txt", "", ""},
    {376, "supraram2000", "SupraRAM 2000", "Supra", 1989,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 1056u, 10u,
     "drivers/ram_supraram2000_install.adf", "manuals/ram_supraram2000_manual.txt", "manuals/SupraRAM2000.pdf", "drivers/SupraRAM-13b.dms"},
    {377, "supraram500", "SupraRAM 500", "Supra", 1987,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_supraram500_install.adf", "manuals/ram_supraram500_manual.txt", "", ""},
    {378, "supraram500rx", "SupraRAM 500RX", "Supra", 1990,
     "RAM Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 1056u, 10u,
     "drivers/ram_supraram500rx_install.adf", "manuals/ram_supraram500rx_manual.txt", "manuals/SupraRAM500RX.pdf", "drivers/SupraRAM-15.dms"},
    {379, "technicaldevelopments512", "A500 512KB", "Technical Developments", 1990,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_technicaldevelopments512_install.adf", "manuals/ram_technicaldevelopments512_manual.txt", "", ""},
    {380, "ramboard", "RAM-BOard", "Technisoft", 1986,
     "RAM Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_ramboard_install.adf", "manuals/ram_ramboard_manual.txt", "", ""},
    {381, "amiram1000", "AmiRAM 1000", "Tecnoplus / Leisuresoft", 1990,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_amiram1000_install.adf", "manuals/ram_amiram1000_manual.txt", "manuals/AmiRAM1000.pdf", ""},
    {382, "miniram500", "Mini RAM 500", "Telmex", 1992,
     "RAM Expansion", "trapdoor slot", "A500, A500+", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_miniram500_install.adf", "manuals/ram_miniram500_manual.txt", "", ""},
    {383, "miniram600", "Mini RAM 600", "Telmex", 1993,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_miniram600_install.adf", "manuals/ram_miniram600_manual.txt", "", ""},
    {384, "topsecret512", "A500 Megabit 4*256", "TopSecret", 1991,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_topsecret512_install.adf", "manuals/ram_topsecret512_manual.txt", "", ""},
    {385, "megabox", "MegaBox", "TopSecret", 1989,
     "Memory Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_megabox_install.adf", "manuals/ram_megabox_manual.txt", "", ""},
    {386, "erammega", "ERAM-Mega / Mega-Modul", "Tröps & Hierl Computertechnik", 1990,
     "Memory Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 1843u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_erammega_install.adf", "manuals/ram_erammega_manual.txt", "manuals/ERAM-Mega.pdf", ""},
    {387, "eram500", "ERAM 500", "Tröps Computertechnik", 1988,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_eram500_install.adf", "manuals/ram_eram500_manual.txt", "", ""},
    {388, "mtr512", "MTR 512", "Tröps Computertechnik", 1987,
     "RAM Board", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_mtr512_install.adf", "manuals/ram_mtr512_manual.txt", "", ""},
    {389, "a301", "A301", "VCS", 1989,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a301_install.adf", "manuals/ram_a301_manual.txt", "", ""},
    {390, "a305", "A305 / A306", "VCS", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_a305_install.adf", "manuals/ram_a305_manual.txt", "", ""},
    {391, "alterex1002", "Alterex 1002", "Vertex Associates", 1987,
     "RAM Expansion", "side expansion port", "A1000", 0x001u,
     4u, 2u, {512u, 1024u, 1536u, 2048u, 0u, 0u}, 2048u, 0u,
     false, true, 514u, 10u,
     "drivers/ram_alterex1002_install.adf", "manuals/ram_alterex1002_manual.txt", "", ""},
    {392, "colsp", "Winner RAM A2000/A3000 (COLSP)", "Vesalia / Electronic Design", 1990,
     "FastRAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 10676u, 136u,
     "drivers/ram_colsp_install.adf", "manuals/ram_colsp_manual.txt", "manuals/WinnerRAM2000.pdf", ""},
    {393, "v1000", "V1000", "Virgo Developments", 1992,
     "Memory Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_v1000_install.adf", "manuals/ram_v1000_manual.txt", "", ""},
    {394, "v1500", "V1500", "Virgo Developments", 1992,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_v1500_install.adf", "manuals/ram_v1500_manual.txt", "", ""},
    {395, "v2000", "V2000", "Virgo Developments", 1991,
     "Memory Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_v2000_install.adf", "manuals/ram_v2000_manual.txt", "", ""},
    {396, "v4000", "V4000", "Virgo Developments", 1991,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_v4000_install.adf", "manuals/ram_v4000_manual.txt", "", ""},
    {397, "v500", "V500", "Virgo Developments", 1991,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_v500_install.adf", "manuals/ram_v500_manual.txt", "", ""},
    {398, "v501", "V501", "Virgo Developments", 1991,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_v501_install.adf", "manuals/ram_v501_manual.txt", "", ""},
    {399, "v601", "V601", "Virgo Developments", 1992,
     "Memory Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_v601_install.adf", "manuals/ram_v601_manual.txt", "", ""},
    {400, "v8000", "V8000", "Virgo Developments", 1992,
     "RAM Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_v8000_install.adf", "manuals/ram_v8000_manual.txt", "", ""},
    {401, "psms", "PSM-S", "Vortex Computersysteme", 1990,
     "Memory Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {1024u, 2048u, 4096u, 0u, 0u, 0u}, 4096u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_psms_install.adf", "manuals/ram_psms_manual.txt", "manuals/Vortex_StorageSystems.pdf", ""},
    {402, "2mbchipram", "2MB ChipRAM Adapter", "W.A.W. Elektronik", 1991,
     "RAM Expansion", "Agnus socket", "A500, A2000", 0x012u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_2mbchipram_install.adf", "manuals/ram_2mbchipram_manual.txt", "", ""},
    {403, "advchipram", "Advanced ChipRAM Adapter", "W.A.W. Elektronik", 1992,
     "RAM Expansion", "Agnus socket, Gary socket", "A500, A2000", 0x012u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_advchipram_install.adf", "manuals/ram_advchipram_manual.txt", "manuals/AdvancedChipRAM.pdf", ""},
    {404, "bigram10", "BigRAM 10", "W.A.W. Elektronik", 1991,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_bigram10_install.adf", "manuals/ram_bigram10_manual.txt", "", ""},
    {405, "bigram2008", "BigRAM 2008", "W.A.W. Elektronik", 1992,
     "RAM Expansion", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 3u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 257u, 10u,
     "drivers/ram_bigram2008_install.adf", "manuals/ram_bigram2008_manual.txt", "", ""},
    {406, "bigram25", "BigRAM 25", "W.A.W. Elektronik", 1991,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     7u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 1843u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_bigram25_install.adf", "manuals/ram_bigram25_manual.txt", "", ""},
    {407, "bigram30", "BigRAM 30", "W.A.W. Elektronik", 1991,
     "RAM Expansion", "Agnus socket, Gary socket", "A500+", 0x200u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_bigram30_install.adf", "manuals/ram_bigram30_manual.txt", "", ""},
    {408, "bigram5", "BigRAM 5", "W.A.W. Elektronik", 1991,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_bigram5_install.adf", "manuals/ram_bigram5_manual.txt", "", ""},
    {409, "bigram600", "BigRAM 600", "W.A.W. Elektronik", 1992,
     "RAM Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_bigram600_install.adf", "manuals/ram_bigram600_manual.txt", "", ""},
    {410, "bigramcd", "BigRAM CD", "W.A.W. Elektronik", 1994,
     "RAM Expansion", "Agnus socket, Gary socket", "CDTV", 0x080u,
     1u, 1u, {1024u, 2048u, 0u, 0u, 0u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_bigramcd_install.adf", "manuals/ram_bigramcd_manual.txt", "manuals/Bigram-CD.pdf", ""},
    {411, "bigramcd8", "BigRAM CD8", "W.A.W. Elektronik", 1994,
     "RAM Expansion", "special (see text)", "CDTV", 0x280u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 257u, 10u,
     "drivers/ram_bigramcd8_install.adf", "manuals/ram_bigramcd8_manual.txt", "manuals/Bigram-CD8.pdf", ""},
    {412, "cdkick", "CD Kick", "W.A.W. Elektronik", 1993,
     "Kickstart switcher", "Kickstart socket", "CDTV", 0x280u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_cdkick_install.adf", "manuals/ram_cdkick_manual.txt", "manuals/CDKick.pdf", ""},
    {413, "waw256", "256K A1000", "W.A.W. Elektronik", 1987,
     "RAM Expansion", "trapdoor slot", "A1000", 0x001u,
     1u, 1u, {256u, 512u, 0u, 0u, 0u, 0u}, 256u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_waw256_install.adf", "manuals/ram_waw256_manual.txt", "", ""},
    {414, "wts512", "A500 Pro-RAM", "W.T.S. Electronics", 1991,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_wts512_install.adf", "manuals/ram_wts512_manual.txt", "", ""},
    {415, "weide512", "A500 512KB RAM", "Weide-Elektronik", 1988,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_weide512_install.adf", "manuals/ram_weide512_manual.txt", "", ""},
    {416, "magnum1200", "Magnum RAM8", "Wizard Developments", 1995,
     "RAM Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 2640u, 10u,
     "drivers/ram_magnum1200_install.adf", "manuals/ram_magnum1200_manual.txt", "manuals/RCA120_en.pdf", ""},
    {417, "xel", "Memory Expansion / Hard Disk Interface", "XEL", 1990,
     "FastRAM expansion", "side expansion port", "A500, A1000", 0x003u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 460u, 14u,
     "drivers/ram_xel_install.adf", "manuals/ram_xel_manual.txt", "", ""},
    {418, "zydec508", "A500 8MB RAM Board", "Zydec", 1993,
     "Memory Expansion", "side expansion port", "A500", 0x002u,
     4u, 2u, {512u, 1024u, 2048u, 4096u, 8192u, 0u}, 2048u, 0u,
     false, false, 514u, 10u,
     "drivers/ram_zydec508_install.adf", "manuals/ram_zydec508_manual.txt", "", ""},
    {419, "zydec501plus", "AMPLUS-M", "Zydec", 1991,
     "RAM Expansion", "trapdoor slot", "A500+", 0x200u,
     1u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_zydec501plus_install.adf", "manuals/ram_zydec501plus_manual.txt", "", ""},
    {420, "amram16", "AMRAM-16", "Zydec", 1988,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_amram16_install.adf", "manuals/ram_amram16_manual.txt", "", ""},
    {421, "amram1m5", "AMRAM-1M5", "Zydec", 1990,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_amram1m5_install.adf", "manuals/ram_amram1m5_manual.txt", "", ""},
    {422, "amram6001", "AMRAM-6001", "Zydec", 1992,
     "Memory Expansion", "trapdoor slot", "A600", 0x004u,
     1u, 1u, {1024u, 0u, 0u, 0u, 0u, 0u}, 1024u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_amram6001_install.adf", "manuals/ram_amram6001_manual.txt", "", ""},
    {423, "amramm", "AMRAM-M MegaBoard", "Zydec", 1992,
     "RAM Expansion", "trapdoor slot, Gary socket", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 1536u, 1843u, 2048u, 0u}, 2048u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_amramm_install.adf", "manuals/ram_amramm_manual.txt", "", ""},
    {424, "amramnc", "AMRAM-NC", "Zydec", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_amramnc_install.adf", "manuals/ram_amramnc_manual.txt", "", ""},
    {425, "amramx", "AMRAM-X", "Zydec", 1991,
     "Memory Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, true, 0u, 0u,
     "drivers/ram_amramx_install.adf", "manuals/ram_amramx_manual.txt", "", ""},
    {426, "amramz", "AMRAM-Z", "Zydec", 1990,
     "RAM Expansion", "trapdoor slot", "A500", 0x202u,
     2u, 1u, {512u, 1024u, 0u, 0u, 0u, 0u}, 512u, 0u,
     false, false, 0u, 0u,
     "drivers/ram_amramz_install.adf", "manuals/ram_amramz_manual.txt", "", ""},
    {427, "fpu1208", "FPU1208", "Zydec / J. Williams", 1993,
     "Memory / FPU Expansion", "trapdoor slot", "A1200", 0x008u,
     5u, 4u, {1024u, 2048u, 4096u, 8192u, 0u, 0u}, 4096u, 4096u,
     true, true, 2138u, 7u,
     "drivers/ram_fpu1208_install.adf", "manuals/ram_fpu1208_manual.txt", "", ""},
};

}  // namespace

const RamCardInfo* RamCard::card_info(int card_id) {
  if (card_id < 1 || card_id > kCardCount) return nullptr;
  return &kRamCardTable[card_id - 1];
}

bool RamCard::is_compatible(int card_id, bool is_a1000, bool is_a500, bool is_a500_plus,
                            bool is_a600, bool is_a1200, bool is_z2_box,
                            bool is_a3000, bool is_a4000, bool is_cdtv, bool is_cd32) {
  if (card_id == 0) return true;
  const RamCardInfo* inf = card_info(card_id);
  if (!inf) return false;
  uint16_t m = 0;
  if (is_a1000)     m |= kCompatA1000;
  if (is_a500)      m |= kCompatA500;
  if (is_a500_plus) m |= kCompatA500Plus | kCompatA500;
  if (is_a600)      m |= kCompatA600;
  if (is_a1200)     m |= kCompatA1200;
  if (is_z2_box)    m |= kCompatA2000;
  if (is_a3000)     m |= kCompatA3000;
  if (is_a4000)     m |= kCompatA4000;
  if (is_cdtv)      m |= kCompatCDTV;
  if (is_cd32)      m |= kCompatCD32;
  return (inf->compat_mask & m) != 0;
}

void RamCard::reset(int card_id, uint32_t req_kb, bool pcmcia_friendly,
                    bool fpu_enabled, int fpu_mhz) {
  card_id_ = 0;
  size_kb_ = 0;
  pcmcia_limit_kb_ = 0;
  mem_type_ = 0;
  bus_speed_ = 0;
  fpu_enabled_ = false;
  fpu_mhz_ = 25;
  has_rtc_ = false;
  configured_ = false;
  cfg_hi_ = 0;
  cfg_lo_ = 0;
  base_addr_ = 0x40000000u;
  manuf_id_ = 0;
  prod_id_ = 0;
  const RamCardInfo* inf = card_info(card_id);
  if (!inf) return;
  card_id_ = card_id;
  mem_type_ = inf->mem_type;
  bus_speed_ = inf->bus_speed;
  pcmcia_limit_kb_ = inf->pcmcia_limit_kb;
  has_rtc_ = inf->has_rtc;
  manuf_id_ = inf->manuf_id;
  prod_id_ = inf->prod_id;
  if (manuf_id_ == 0) {
    resolve_card_autoconfig_id(inf->manufacturer, inf->name, 6000 + card_id, manuf_id_, prod_id_);
  }
  fpu_enabled_ = inf->has_fpu_socket && fpu_enabled;
  fpu_mhz_ = (fpu_mhz == 14 || fpu_mhz == 16 || fpu_mhz == 25 || fpu_mhz == 33 ||
              fpu_mhz == 40 || fpu_mhz == 50)
                 ? fpu_mhz
                 : 25;
  uint32_t chosen = 0;
  if (req_kb > 0) {
    for (uint32_t s : inf->sizes_kb) {
      if (s == req_kb) {
        chosen = s;
        break;
      }
    }
  }
  if (chosen == 0) chosen = inf->default_kb;
  if (pcmcia_friendly && pcmcia_limit_kb_ > 0 && chosen > pcmcia_limit_kb_) {
    chosen = pcmcia_limit_kb_;
  }
  size_kb_ = chosen;
}

void RamCard::set_z3_ram_fallback(uint32_t z3_bytes, uint16_t manuf_id, uint8_t prod_id) {
  if (card_id_ != 0 && mem_type_ == 2) return;  // Specific Zorro III RAM card already active
  if (z3_bytes == 0) return;
  mem_type_ = 2;
  size_kb_ = z3_bytes / 1024u;
  if (manuf_id_ == 0) {
    manuf_id_ = (manuf_id != 0) ? manuf_id : 2012u;  // DKB / Commodore Zorro III Fast RAM (2012/16)
    prod_id_  = (prod_id != 0) ? prod_id : 16u;
  }
  configured_ = false;
  cfg_hi_ = 0;
  cfg_lo_ = 0;
  base_addr_ = 0x10000000u;
}

bool RamCard::autoconfig_read(uint32_t addr, uint8_t& val) const {
  if (mem_type_ != 2 || size_kb_ == 0 || configured_) return false;
  uint32_t mb = std::max<uint32_t>(1u, size_kb_ / 1024u);
  // Zorro III AutoConfig Memory Board:
  // er_Type: 0xA0 (Zorro III 10b + ERTF_MEMLIST 0x20) | size code
  //With ERFF_EXTENDED (0x20 in er_Flags), size codes are:
  // 0=16MB, 1=32MB, 2=64MB, 3=128MB, 4=256MB, 5=512MB, 6=1GB
  // With subsize in er_Flags (bits 3..0): 6=1MB, 7=2MB, 8=4MB, 10=8MB
  uint8_t er_type = 0xA0u;
  uint8_t er_flags = 0x90u;  // ERFF_MEMSPACE | ERFF_ZORRO_III
  if (mb <= 8) {
    uint8_t sub = (mb == 1) ? 0x06u : (mb == 2 ? 0x07u : (mb == 4 ? 0x08u : 0x0Au));
    er_flags |= sub;
  } else {
    er_flags |= 0x20u;  // ERFF_EXTENDED
    uint8_t sz = (mb == 16) ? 0u : (mb == 32 ? 1u : (mb == 64 ? 2u : (mb == 128 ? 3u : (mb == 256 ? 4u : 5u))));
    er_type |= sz;
  }
  uint16_t mid = (manuf_id_ != 0) ? manuf_id_ : 2012u;
  uint8_t  pid = (prod_id_ != 0) ? prod_id_ : 16u;
  return std_autoconfig_read(addr, er_type, pid, er_flags, mid, val);
}

bool RamCard::autoconfig_write(uint32_t addr, uint8_t val) {
  if (mem_type_ != 2 || size_kb_ == 0 || configured_) return false;
  uint32_t off = addr & 0xFFu;
  if (off == 0x44u) {
    cfg_hi_ = val;
    base_addr_ = (static_cast<uint32_t>(cfg_hi_) << 24) | (static_cast<uint32_t>(cfg_lo_) << 16);
    if (base_addr_ >= 0x10000000u) configured_ = true;
    return true;
  }
  if (off == 0x45u || off == 0x46u) {
    cfg_lo_ = (cfg_lo_ & 0x0Fu) | (val & 0xF0u);
    return true;
  }
  if (off == 0x48u) {
    if (val >= 0x10u) {
      base_addr_ = static_cast<uint32_t>(val) << 24;
      configured_ = true;
    } else {
      cfg_lo_ = (cfg_lo_ & 0x0Fu) | (val & 0xF0u);
    }
    return true;
  }
  if (off == 0x4Au) {
    cfg_lo_ = (cfg_lo_ & 0xF0u) | ((val >> 4) & 0x0Fu);
    return true;
  }
  if (off == 0x4Cu || off == 0x4Eu) {
    configured_ = true;
    return true;
  }
  return true;
}


// ============================================================================
// Unified Amiga Audio / Sampler / MIDI Expansion Emulation (All 134 Cards from
// https://amiga.resource.cx/dir/audio)
// ============================================================================

namespace {

constexpr AudioCardInfo kAudioCardTable[AudioCard::kCardCount] = {
    {1, "3hmicrosampler", "Micro Sampler", "3H Design", 1991,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_3hmicrosampler_install.adf", "manuals/audio_3hmicrosampler_manual.txt", "", ""},
    {2, "3hmicrosamplerlx", "Micro Sampler lx", "3H Design", 1991,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_3hmicrosamplerlx_install.adf", "manuals/audio_3hmicrosamplerlx_manual.txt", "", ""},
    {3, "prismamegamix", "Prisma Megamix", "A-EON Technology", 2016,
     "VLSI VS1063a Multi-Format DSP (MP3/FLAC/OGG/AAC/WMA/WAV)", "Zorro II, clock port", "A1200, A2000, A3000, A4000", 0x078u,
     4u, 4u, false, true, true,
     16u, 48000u, 2u, 3643u, 48u, "prisma.audio",
     "drivers/audio_prismamegamix_install.adf", "manuals/audio_prismamegamix_manual.txt", "", ""},
    {4, "acusmidi", "Midi Interface", "Acus Data", 1988,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_acusmidi_install.adf", "manuals/audio_acusmidi_manual.txt", "", ""},
    {5, "homemusickit", "Home Music Kit", "Adept Development / Commodore", 1991,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "parallel port, serial port", "any Amiga", 0x3FFu,
     6u, 3u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_homemusickit_install.adf", "manuals/audio_homemusickit_manual.txt", "", ""},
    {6, "soundmagic", "Sound Magic / Sound Master", "Aegis", 1991,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_soundmagic_install.adf", "manuals/audio_soundmagic_manual.txt", "", ""},
    {7, "comidi", "COMIDI Mini", "Alarm Communications", 1989,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_comidi_install.adf", "manuals/audio_comidi_manual.txt", "", ""},
    {8, "pocketami", "Pocket AMI", "Alarm Communications", 1990,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_pocketami_install.adf", "manuals/audio_pocketami_manual.txt", "", ""},
    {9, "arpeggiator", "Arpeggiator", "Albrecht Computer Technik", 1998,
     "Crystal CS8402A / CS8412 S/PDIF Coaxial & TOSLINK Digital I/O", "special (see text),", "A2000, A3000, A4000", 0x078u,
     4u, 9u, false, true, true,
     24u, 48000u, 2u, 0u, 0u, "prelude.audio",
     "drivers/audio_arpeggiator_install.adf", "manuals/audio_arpeggiator_manual.txt", "", ""},
    {10, "mpegit", "MPEG-it!", "Albrecht Computer Technik", 1998,
     "Micronas-ITT MAS3507D MPEG Layer 2/3 Hardware Decoder DSP", "special (see text),", "A2000, A3000, A4000", 0x078u,
     4u, 9u, false, false, true,
     16u, 48000u, 2u, 0u, 0u, "mpegit.device",
     "drivers/audio_mpegit_install.adf", "manuals/audio_mpegit_manual.txt", "", ""},
    {11, "prelude", "Prelude", "Albrecht Computer Technik", 1997,
     "Crystal CS4231A 16-bit Full-Duplex Multimedia Codec", "Zorro II", "A2000, A3000, A4000", 0x070u,
     1u, 4u, false, true, true,
     16u, 64000u, 2u, 16945u, 1u, "prelude.audio",
     "drivers/audio_prelude_install.adf", "manuals/audio_prelude_manual.txt", "", "drivers/Prelude-161.dms"},
    {12, "prelude1200", "Prelude 1200", "Albrecht Computer Technik", 1998,
     "Crystal CS4231A 16-bit Full-Duplex Multimedia Codec", "clock port", "A1200", 0x008u,
     1u, 6u, false, true, true,
     16u, 64000u, 2u, 0u, 0u, "prelude.audio",
     "drivers/audio_prelude1200_install.adf", "manuals/audio_prelude1200_manual.txt", "", ""},
    {13, "rombler", "Rombler", "Albrecht Computer Technik", 1998,
     "Prelude MIDI In/Out + Dream/Yamaha DB50XG Wavetable Header", "special (see text),", "A2000, A3000, A4000", 0x078u,
     5u, 9u, true, false, true,
     16u, 44100u, 2u, 0u, 0u, "prelude.audio",
     "drivers/audio_rombler_install.adf", "manuals/audio_rombler_manual.txt", "", ""},
    {14, "alcompmidi", "Midi-Interface", "Alcomp", 1988,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_alcompmidi_install.adf", "manuals/audio_alcompmidi_manual.txt", "manuals/AlcompMIDI.pdf", ""},
    {15, "alcompsampler1000", "Soundsampler Amiga 1000", "Alcomp", 1988,
     "8-bit Mono Successive-Approximation ADC Sampler", "parallel port", "A1000", 0x001u,
     6u, 1u, false, true, false,
     8u, 44100u, 1u, 0u, 0u, "paula.audio",
     "drivers/audio_alcompsampler1000_install.adf", "manuals/audio_alcompsampler1000_manual.txt", "", ""},
    {16, "alcompsampler500", "Soundsampler Amiga 500", "Alcomp", 1988,
     "8-bit Mono Successive-Approximation ADC Sampler", "parallel port, joystick port", "A500", 0x202u,
     6u, 1u, false, true, false,
     8u, 44100u, 1u, 0u, 0u, "paula.audio",
     "drivers/audio_alcompsampler500_install.adf", "manuals/audio_alcompsampler500_manual.txt", "", ""},
    {17, "alcotinisampler", "Stereo Sound Sampler", "Alcotini / Amitech", 1989,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "parallel port, serial port", "any Amiga", 0x3FFu,
     6u, 3u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_alcotinisampler_install.adf", "manuals/audio_alcotinisampler_manual.txt", "", "drivers/AlcotiniSampler-22.dms"},
    {18, "repulse", "Repulse", "Aliendesign", 2000,
     "24-bit / 96 kHz Full-Duplex Analog & S/PDIF Studio Audio Card", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 4u, false, true, true,
     24u, 96000u, 2u, 16708u, 0u, "repulse.audio",
     "drivers/audio_repulse_install.adf", "manuals/audio_repulse_manual.txt", "manuals/Repulse.pdf", "drivers/Repulse_repulse_usr.lha"},
    {19, "soundstage", "SoundStage", "Applied Magic", 1996,
     "TI TMS320C31 32-bit Floating-Point DSP + 6x Motorola DSP56002", "Zorro III", "A3000, A4000", 0x060u,
     3u, 5u, false, true, true,
     20u, 48000u, 8u, 2127u, 10u, "soundstage.audio",
     "drivers/audio_soundstage_install.adf", "manuals/audio_soundstage_manual.txt", "", ""},
    {20, "soundstagepro", "SoundStage Pro", "Applied Magic", 1997,
     "TI TMS320C31 32-bit Floating-Point DSP + 6x Motorola DSP56002", "Zorro III", "A3000, A4000", 0x060u,
     3u, 5u, false, true, true,
     20u, 48000u, 8u, 2127u, 11u, "soundstage.audio",
     "drivers/audio_soundstagepro_install.adf", "manuals/audio_soundstagepro_manual.txt", "", ""},
    {21, "futuresound", "Future Sound", "Applied Visions", 1986,
     "8-bit Mono Successive-Approximation ADC Sampler", "parallel port", "A1000", 0x001u,
     6u, 1u, false, true, false,
     8u, 44100u, 1u, 0u, 0u, "paula.audio",
     "drivers/audio_futuresound_install.adf", "manuals/audio_futuresound_manual.txt", "", "drivers/FutureSound-10.dms"},
    {22, "futuresound500", "Future Sound 500", "Applied Visions", 1988,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "A500, A1000, A2000, A3000, A4000", 0x273u,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_futuresound500_install.adf", "manuals/audio_futuresound500_manual.txt", "", "drivers/FutureSound500-202.dms"},
    {23, "beeline", "Beeline", "Ashcom Design & Developments", 1991,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "parallel port, serial port", "any Amiga", 0x3FFu,
     6u, 3u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_beeline_install.adf", "manuals/audio_beeline_manual.txt", "", ""},
    {24, "ammx", "AM-Mx", "Axel Dahmen SW/HW Engineering", 1993,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_ammx_install.adf", "manuals/audio_ammx_manual.txt", "", ""},
    {25, "crystalsound", "CrystalSound", "Black Knight Peripherals", 1991,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_crystalsound_install.adf", "manuals/audio_crystalsound_manual.txt", "", ""},
    {26, "sam", "S.A.M.", "Black Knight Peripherals", 1991,
     "31.25 kbaud Opto-Isolated MIDI Interface + SMPTE LTC Synchronizer", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_sam_install.adf", "manuals/audio_sam_manual.txt", "", ""},
    {27, "onestopmusicshop", "One-Stop Music Shop", "Blue Ribbon Soundworks", 1992,
     "E-Mu Proteus/1 XR 32-Voice 16-bit Wavetable Synth + 10 MHz 68000 + MIDI", "Zorro II", "A2000, A3000, A4000", 0x070u,
     5u, 4u, true, false, true,
     16u, 39000u, 2u, 2161u, 2u, "osms.audio",
     "drivers/audio_onestopmusicshop_install.adf", "manuals/audio_onestopmusicshop_manual.txt", "", "drivers/OneStopMusicShop-10.dms"},
    {28, "syncpro", "SyncPro", "Blue Ribbon Soundworks", 1992,
     "31.25 kbaud Opto-Isolated MIDI Interface + SMPTE LTC Synchronizer", "special (see text),", "any Amiga", 0x3FFu,
     7u, 9u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_syncpro_install.adf", "manuals/audio_syncpro_manual.txt", "", ""},
    {29, "tripleplayplus", "Triple Play Plus", "Blue Ribbon Soundworks", 1992,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_tripleplayplus_install.adf", "manuals/audio_tripleplayplus_manual.txt", "manuals/TriplePlayPlus_Schematics.pdf", ""},
    {30, "smartsound", "Smartsound", "BMP-Data", 1989,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "parallel port, serial port", "any Amiga", 0x3FFu,
     6u, 3u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_smartsound_install.adf", "manuals/audio_smartsound_manual.txt", "", ""},
    {31, "mint290", "MINT 290", "Cabletronic", 1990,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_mint290_install.adf", "manuals/audio_mint290_manual.txt", "", ""},
    {32, "sda275", "SDA 275", "Cabletronic", 1990,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_sda275_install.adf", "manuals/audio_sda275_manual.txt", "", ""},
    {33, "alteraudio", "Alter Audio", "Commodore", 1990,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_alteraudio_install.adf", "manuals/audio_alteraudio_manual.txt", "", ""},
    {34, "midiexpander4", "MIDI Expander ME4", "Creative Sound Systems", 1988,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_midiexpander4_install.adf", "manuals/audio_midiexpander4_manual.txt", "", ""},
    {35, "sp8", "Sound Processor SP8", "Creative Sound Systems", 1988,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_sp8_install.adf", "manuals/audio_sp8_manual.txt", "", ""},
    {36, "omegastereosampler", "Omega Stereo Sampler", "Dantech", 1988,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "serial port, parallel port", "any Amiga", 0x3FFu,
     6u, 3u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_omegastereosampler_install.adf", "manuals/audio_omegastereosampler_manual.txt", "", ""},
    {37, "microsampler", "Micro Sampler", "Datel Electronics", 1991,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_microsampler_install.adf", "manuals/audio_microsampler_manual.txt", "", ""},
    {38, "midimaster", "Midi Master", "Datel Electronics", 1988,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_midimaster_install.adf", "manuals/audio_midimaster_manual.txt", "", ""},
    {39, "prosampler", "Pro Sampler Studio", "Datel Electronics", 1989,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_prosampler_install.adf", "manuals/audio_prosampler_manual.txt", "", ""},
    {40, "prosampler2", "Pro Sampler Studio II", "Datel Electronics", 1991,
     "8-bit Stereo Successive-Approximation ADC Sampler", "side expansion port", "A500, A500+", 0x202u,
     6u, 8u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_prosampler2_install.adf", "manuals/audio_prosampler2_manual.txt", "", ""},
    {41, "wavetools", "Wavetools / Perisound", "Digital Audio Design / Interactive Video Systems", 1994,
     "16-bit 64x Oversampling Delta-Sigma Codec + 32KB FIFO", "Zorro II", "A2000, A3000, A4000", 0x070u,
     1u, 4u, false, true, true,
     16u, 48000u, 2u, 2112u, 191u, "wavetools.audio",
     "drivers/audio_wavetools_install.adf", "manuals/audio_wavetools_manual.txt", "", "drivers/Wavetools-11.dms"},
    {42, "phantom", "The Phantom", "Dr. T's Music Software", 1990,
     "31.25 kbaud Opto-Isolated MIDI Interface + SMPTE LTC Synchronizer", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_phantom_install.adf", "manuals/audio_phantom_manual.txt", "", "drivers/Phantom-104.dms"},
    {43, "ecemidi", "MIDI Interface", "ECE Research & Development", 1986,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_ecemidi_install.adf", "manuals/audio_ecemidi_manual.txt", "", ""},
    {44, "overtopmidi", "Overtop MIDI", "ECR Elettronica", 1991,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "serial port", "any Amiga", 0x3FFu,
     6u, 2u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_overtopmidi_install.adf", "manuals/audio_overtopmidi_manual.txt", "", ""},
    {45, "overtopsampler", "Overtop Sampler", "ECR Elettronica", 1990,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_overtopsampler_install.adf", "manuals/audio_overtopsampler_manual.txt", "", ""},
    {46, "eesmidi", "Amiga MIDI Interface", "EES", 1990,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_eesmidi_install.adf", "manuals/audio_eesmidi_manual.txt", "", ""},
    {47, "mm2000", "MM2000 Digital Stereo Sampler", "Eidersoft", 1988,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "serial port, parallel port", "any Amiga", 0x3FFu,
     6u, 3u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_mm2000_install.adf", "manuals/audio_mm2000_manual.txt", "", ""},
    {48, "mm3000", "MM3000 MIDI Interface", "Eidersoft", 1988,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "serial port, parallel port", "any Amiga", 0x3FFu,
     6u, 3u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_mm3000_install.adf", "manuals/audio_mm3000_manual.txt", "", ""},
    {49, "mm5000", "MM5000 5-Octave Keyboard", "Eidersoft", 1989,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "serial port, parallel port", "any Amiga", 0x3FFu,
     6u, 3u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_mm5000_install.adf", "manuals/audio_mm5000_manual.txt", "", ""},
    {50, "elsatsampler", "Sampler Mono / Stereo / Hi-Fi Stereo", "Elsat", 1993,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port, joystick port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_elsatsampler_install.adf", "manuals/audio_elsatsampler_manual.txt", "", ""},
    {51, "amigosmidi", "Amigos MIDI", "Flesch und Hörnemann Computer", 1988,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_amigosmidi_install.adf", "manuals/audio_amigosmidi_manual.txt", "", ""},
    {52, "littlegem", "Little Gem", "Gillet Multimedia", 1995,
     "Stereo Audio Mixer / Equalizer / Amplifier Stage", "special (see text)", "any Amiga", 0x3FFu,
     8u, 9u, false, false, true,
     16u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_littlegem_install.adf", "manuals/audio_littlegem_manual.txt", "", ""},
    {53, "dss8", "DSS8", "Great Valley Products", 1991,
     "GVP DSS8+ 8-bit Stereo Oversampling ADC + Programmable Gain & Filter", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 48000u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_dss8_install.adf", "manuals/audio_dss8_manual.txt", "", "drivers/DSS8-30d.dms"},
    {54, "dss8plus", "DSS8+", "Great Valley Products", 1993,
     "GVP DSS8+ 8-bit Stereo Oversampling ADC + Programmable Gain & Filter", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 48000u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_dss8plus_install.adf", "manuals/audio_dss8plus_manual.txt", "", ""},
    {55, "audioengineerjnr", "Audio Engineer Junior", "GSoft", 1991,
     "8-bit Mono Successive-Approximation ADC Sampler", "serial port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 1u, 0u, 0u, "paula.audio",
     "drivers/audio_audioengineerjnr_install.adf", "manuals/audio_audioengineerjnr_manual.txt", "", "drivers/AudioEngineerII-101.dms"},
    {56, "audioengineerplus", "Audio Engineer Plus / Audio Imager", "GSoft", 1990,
     "8-bit Stereo Successive-Approximation ADC Sampler", "serial port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_audioengineerplus_install.adf", "manuals/audio_audioengineerplus_manual.txt", "", "drivers/AudioEngineerII-101.dms"},
    {57, "hagenaumidi", "Amiga-MIDI", "Hagenau Computer", 1988,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_hagenaumidi_install.adf", "manuals/audio_hagenaumidi_manual.txt", "", ""},
    {58, "deluxesound", "Deluxe Sound", "Hagenau Computer", 1987,
     "8-bit Mono Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 1u, 0u, 0u, "paula.audio",
     "drivers/audio_deluxesound_install.adf", "manuals/audio_deluxesound_manual.txt", "", "drivers/DeluxeSound-30.dms"},
    {59, "soundexpress", "Sound Express", "Harlequin Distribution", 1990,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_soundexpress_install.adf", "manuals/audio_soundexpress_manual.txt", "", "drivers/SoundExpress.dms"},
    {60, "hdpstereopro", "DigiTon Sampler Stereo Pro", "HDP Electronics", 1993,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_hdpstereopro_install.adf", "manuals/audio_hdpstereopro_manual.txt", "manuals/DigiTon.pdf", "drivers/DigiTon-111.dms"},
    {61, "hdpmidipro2", "MIDI Pro 2", "HDP Electronics", 1992,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_hdpmidipro2_install.adf", "manuals/audio_hdpmidipro2_manual.txt", "", ""},
    {62, "henssampler3", "SAM III", "HENS", 1993,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_henssampler3_install.adf", "manuals/audio_henssampler3_manual.txt", "manuals/HENS_SAMIII.pdf", "drivers/HENS_SAMIII.dms"},
    {63, "aura", "Aura", "HiSoft", 1995,
     "Analog Devices AD1847 16-bit Stereo PCMCIA Codec", "PCMCIA", "A600, A1200", 0x00Cu,
     1u, 7u, false, true, true,
     16u, 60000u, 2u, 0u, 0u, "aura.audio",
     "drivers/audio_aura_install.adf", "manuals/audio_aura_manual.txt", "", "drivers/Aura-103.dms"},
    {64, "vectorminimidi", "Mini-MIDI", "HK-Computer", 1992,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_vectorminimidi_install.adf", "manuals/audio_vectorminimidi_manual.txt", "", ""},
    {65, "professionalmidi", "Professional MIDI", "HK-Computer", 1990,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_professionalmidi_install.adf", "manuals/audio_professionalmidi_manual.txt", "", ""},
    {66, "hypertekmidi", "Amiga MIDI Interface", "Hypertek / Silicon Springs Development", 1987,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_hypertekmidi_install.adf", "manuals/audio_hypertekmidi_manual.txt", "", ""},
    {67, "hypertekmidideluxe", "Deluxe MIDI Interface", "Hypertek / Silicon Springs Development", 1988,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_hypertekmidideluxe_install.adf", "manuals/audio_hypertekmidideluxe_manual.txt", "", ""},
    {68, "vorecone", "VoRecOne", "Impulse", 1989,
     "8-bit Stereo Successive-Approximation ADC Sampler", "joystick port", "any Amiga", 0x3FFu,
     6u, 9u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_vorecone_install.adf", "manuals/audio_vorecone_manual.txt", "", "drivers/VoRecOne-10.dms"},
    {69, "delfinaflipper", "Delfina Flipper", "Individual Computers", 2003,
     "Motorola DSP56002 (67.7 MHz, 24-bit, 96 KB Zero-Wait SRAM) + Crystal CS4215/CS4231 Codec", "clock port Zorro II PCI", "A1200 A2000, A3000, A4000", 0x078u,
     2u, 4u, false, true, true,
     24u, 48000u, 2u, 4626u, 8u, "delfina.audio",
     "drivers/audio_delfinaflipper_install.adf", "manuals/audio_delfinaflipper_manual.txt", "", ""},
    {70, "melody", "Melody", "Kato Development", 1990,
     "TI TMS320AV110 MPEG Audio DSP + Crystal CS4231/UDA1344 Codec", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 4u, false, false, true,
     16u, 48000u, 2u, 2145u, 128u, "melody.audio",
     "drivers/audio_melody_install.adf", "manuals/audio_melody_manual.txt", "", ""},
    {71, "melody1200", "Melody 1200, 1200 Plus & Pro", "Kato Development", 1998,
     "TI TMS320AV110 MPEG Audio DSP + Crystal CS4231/UDA1344 Codec", "clock port", "A1200", 0x008u,
     4u, 6u, false, true, true,
     16u, 48000u, 2u, 0u, 0u, "melody.audio",
     "drivers/audio_melody1200_install.adf", "manuals/audio_melody1200_manual.txt", "", ""},
    {72, "kawaifunlab", "FunLAB", "Kawai", 1990,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_kawaifunlab_install.adf", "manuals/audio_kawaifunlab_manual.txt", "manuals/Commodore_Flyer_A500_Kawai_MusicComputerSet.pdf", "drivers/KawaiFunLab-101.dms"},
    {73, "golemsound", "Golem Sound / Golem Sound II", "Kupke", 1987,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port, joystick port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_golemsound_install.adf", "manuals/audio_golemsound_manual.txt", "manuals/GolemSound.pdf", ""},
    {74, "asampler", "A-Sampler", "Lester McClure", 1989,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_asampler_install.adf", "manuals/audio_asampler_manual.txt", "", ""},
    {75, "maestro", "Maestro", "MacroSystem", 1991,
     "Yamaha YM3623B / YM3436C S/PDIF Digital Audio Interface + FIFO", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 4u, false, true, false,
     16u, 48000u, 2u, 18260u, 3u, "maestropro.audio",
     "drivers/audio_maestro_install.adf", "manuals/audio_maestro_manual.txt", "", ""},
    {76, "maestropro", "Maestro Professional", "MacroSystem", 1993,
     "Yamaha YM3623B / YM3436C S/PDIF Digital Audio Interface + FIFO", "Zorro II", "A2000, A3000, A4000", 0x070u,
     4u, 4u, false, true, true,
     16u, 48000u, 2u, 18260u, 5u, "maestropro.audio",
     "drivers/audio_maestropro_install.adf", "manuals/audio_maestropro_manual.txt", "manuals/MaestroProfessional.pdf", "drivers/MaestroBR-12.dms"},
    {77, "toccata", "Toccata", "MacroSystem", 1994,
     "Analog Devices AD1848KP 16-bit Codec + 2x IDT7202 FIFO", "Zorro II", "A2000, A3000, A4000", 0x070u,
     1u, 4u, false, true, true,
     16u, 48000u, 2u, 18260u, 12u, "toccata.audio",
     "drivers/audio_toccata_install.adf", "manuals/audio_toccata_manual.txt", "manuals/Toccata.pdf", "drivers/Toccata-11.dms"},
    {78, "audioblaster", "Audio Blaster", "Mainhattan Data / Omega Datentechnik", 1992,
     "Stereo Audio Mixer / Equalizer / Amplifier Stage", "Zorro II", "A2000, A3000, A4000", 0x070u,
     8u, 4u, false, false, true,
     16u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_audioblaster_install.adf", "manuals/audio_audioblaster_manual.txt", "", ""},
    {79, "midiface", "Midiface", "Message Computer", 1988,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_midiface_install.adf", "manuals/audio_midiface_manual.txt", "", ""},
    {80, "microforgesampler", "Stereo Sound Digitizer", "Micro Forge", 1986,
     "8-bit Stereo Successive-Approximation ADC Sampler", "Zorro I", "A1000", 0x001u,
     6u, 8u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_microforgesampler_install.adf", "manuals/audio_microforgesampler_manual.txt", "", ""},
    {81, "microlucmidi", "MIDI Interface Amiga 500", "Micro-Luc", 1994,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_microlucmidi_install.adf", "manuals/audio_microlucmidi_manual.txt", "", ""},
    {82, "amas", "A.M.A.S.", "Microdeal", 1988,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "parallel port, serial port", "any Amiga", 0x3FFu,
     6u, 3u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_amas_install.adf", "manuals/audio_amas_manual.txt", "manuals/AMAS.pdf", "drivers/AMAS-132.dms"},
    {83, "amas2", "A.M.A.S. 2", "Microdeal", 1991,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "parallel port, serial port", "any Amiga", 0x3FFu,
     6u, 3u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_amas2_install.adf", "manuals/audio_amas2_manual.txt", "", "drivers/AMAS2-11.dms"},
    {84, "clarity16", "Clarity 16", "Microdeal / HiSoft", 1997,
     "16-bit Stereo Parallel ADC/DAC + 31.25 kbaud MIDI Interface", "parallel port, serial port", "any Amiga", 0x3FFu,
     6u, 3u, true, true, true,
     16u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_clarity16_install.adf", "manuals/audio_clarity16_manual.txt", "", "drivers/Clarity16-126-1.dms"},
    {85, "mastersound", "Master Sound", "Microdeal", 1990,
     "8-bit Mono Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 1u, 0u, 0u, "paula.audio",
     "drivers/audio_mastersound_install.adf", "manuals/audio_mastersound_manual.txt", "manuals/MasterSound.pdf", "drivers/MasterSound-11.dms"},
    {86, "megalosound", "MegaloSound", "Microdeal", 1993,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_megalosound_install.adf", "manuals/audio_megalosound_manual.txt", "", "drivers/MegaloSound-137.dms"},
    {87, "promidi", "ProMIDI Interface", "Microdeal", 1992,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_promidi_install.adf", "manuals/audio_promidi_manual.txt", "manuals/ProMIDI.pdf", ""},
    {88, "stereomaster", "Stereo Master", "Microdeal", 1991,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_stereomaster_install.adf", "manuals/audio_stereomaster_manual.txt", "", "drivers/StereoMaster-10.dms"},
    {89, "md1", "MD-1 Midi Interface", "Midi-Designs", 1986,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_md1_install.adf", "manuals/audio_md1_manual.txt", "", ""},
    {90, "soundscapemidi", "SoundScape MIDI HMC-1", "Mimetics", 1986,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "A1000", 0x001u,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_soundscapemidi_install.adf", "manuals/audio_soundscapemidi_manual.txt", "", ""},
    {91, "soundscapemidi2", "SoundScape MIDI HMC-2", "Mimetics", 1987,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_soundscapemidi2_install.adf", "manuals/audio_soundscapemidi2_manual.txt", "", ""},
    {92, "soundscape", "SoundScape Sampler", "Mimetics", 1986,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "joystick port", "A500, A1000, A2000", 0x213u,
     6u, 9u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_soundscape_install.adf", "manuals/audio_soundscape_manual.txt", "", "drivers/SoundScape.dms"},
    {93, "technosound", "TechnoSound Turbo", "New Dimensions", 1990,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_technosound_install.adf", "manuals/audio_technosound_manual.txt", "manuals/TechnoSoundTurbo_de-Memphis.pdf", "drivers/TechnoSoundTurbo-32.dms"},
    {94, "dam8443", "DAM 8443 Mono Digitizer", "New Hard & Soft", 1989,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_dam8443_install.adf", "manuals/audio_dam8443_manual.txt", "", ""},
    {95, "das9052", "DAS 9052 Stereo Digitizer", "New Hard & Soft", 1989,
     "8-bit Stereo Successive-Approximation ADC Sampler", "RGB port, joystick port", "any Amiga", 0x3FFu,
     6u, 9u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_das9052_install.adf", "manuals/audio_das9052_manual.txt", "", ""},
    {96, "synteticsound", "Syntetic Sound 16 Bit", "Newtronic Technologies", 1994,
     "16-bit Stereo Parallel ADC/DAC Sound Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, true,
     16u, 48000u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_synteticsound_install.adf", "manuals/audio_synteticsound_manual.txt", "", ""},
    {97, "amigus", "AmiGUS & AmiGUS mini", "Oliver Achten / Alinea Computer", 2025,
     "FPGA 24-bit 192 kHz DAC/ADC + 32-Voice Wavetable Synth + VS1063 + MIDI", "Zorro II PCMCIA", "A2000, A3000, A4000 A600, A1200", 0x07Cu,
     5u, 4u, true, true, true,
     24u, 192000u, 2u, 2782u, 16u, "amigus.audio",
     "drivers/audio_amigus_install.adf", "manuals/audio_amigus_manual.txt", "", ""},
    {98, "omegamidi", "Mini-MIDI", "Omega Projects", 1990,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_omegamidi_install.adf", "manuals/audio_omegamidi_manual.txt", "", ""},
    {99, "soundenhancer", "Sound Enhancer", "Omega Projects", 1991,
     "Stereo Audio Mixer / Equalizer / Amplifier Stage", "serial port", "any Amiga", 0x3FFu,
     8u, 2u, false, false, true,
     16u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_soundenhancer_install.adf", "manuals/audio_soundenhancer_manual.txt", "", ""},
    {100, "soundtrap3", "SoundTrap 3", "Omega Projects", 1989,
     "8-bit Mono Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 1u, 0u, 0u, "paula.audio",
     "drivers/audio_soundtrap3_install.adf", "manuals/audio_soundtrap3_manual.txt", "", "drivers/SoundTrapIII-10.dms"},
    {101, "easysound", "Easy Sound", "P.G. Elettronica", 1988,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_easysound_install.adf", "manuals/audio_easysound_manual.txt", "", ""},
    {102, "pgmonoplus", "Mono+", "P.G. Elettronica", 1991,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_pgmonoplus_install.adf", "manuals/audio_pgmonoplus_manual.txt", "", ""},
    {103, "pgsamplerplus", "Sampler+", "P.G. Elettronica", 1992,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_pgsamplerplus_install.adf", "manuals/audio_pgsamplerplus_manual.txt", "", ""},
    {104, "delfina", "Delfina (Classic)", "Petsoff", 1996,
     "Motorola DSP56002 (40 MHz, 24-bit, 96 KB Zero-Wait SRAM) + Crystal CS4215/CS4231 Codec", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2u, 4u, false, true, true,
     16u, 48000u, 2u, 14501u, 0u, "delfina.audio",
     "drivers/audio_delfina_install.adf", "manuals/audio_delfina_manual.txt", "", "drivers/Delfina-20.lha"},
    {105, "delfina1200", "Delfina 1200", "Petsoff", 1998,
     "Motorola DSP56002 (73.7 MHz, 24-bit, 96 KB Zero-Wait SRAM) + Crystal CS4215/CS4231 Codec", "clock port", "A1200", 0x008u,
     2u, 6u, false, true, true,
     16u, 48000u, 2u, 0u, 0u, "delfina.audio",
     "drivers/audio_delfina1200_install.adf", "manuals/audio_delfina1200_manual.txt", "", "drivers/Delfina-415.lha"},
    {106, "delfinalite", "Delfina Lite", "Petsoff", 1997,
     "Motorola DSP56002 (40 MHz, 24-bit, 96 KB Zero-Wait SRAM) + Crystal CS4215/CS4231 Codec", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2u, 4u, false, true, true,
     16u, 48000u, 2u, 14501u, 1u, "delfina.audio",
     "drivers/audio_delfinalite_install.adf", "manuals/audio_delfinalite_manual.txt", "", "drivers/Delfina-415.lha"},
    {107, "delfinaplus", "Delfina Plus", "Petsoff", 2001,
     "Motorola DSP56002 (73.7 MHz, 24-bit, 96 KB Zero-Wait SRAM) + Crystal CS4215/CS4231 Codec", "Zorro II", "A2000, A3000, A4000", 0x070u,
     2u, 4u, false, true, true,
     16u, 48000u, 2u, 14501u, 2u, "delfina.audio",
     "drivers/audio_delfinaplus_install.adf", "manuals/audio_delfinaplus_manual.txt", "", "drivers/Delfina-415.lha"},
    {108, "ap420", "AP420", "Phoenix Microtechnologies", 1991,
     "12-bit High-Speed Parallel ADC Sound Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     12u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_ap420_install.adf", "manuals/audio_ap420_manual.txt", "manuals/AP420.pdf", "drivers/AP420.dms"},
    {109, "superstereosampler", "Super Stereo Sampler", "Power Production", 1988,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_superstereosampler_install.adf", "manuals/audio_superstereosampler_manual.txt", "", ""},
    {110, "pyramidsound", "Amiga Sound Enhancer", "Pyramid / Omni-Eureka Electronics", 1992,
     "Stereo Audio Mixer / Equalizer / Amplifier Stage", "serial port", "any Amiga", 0x3FFu,
     8u, 2u, false, false, true,
     16u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_pyramidsound_install.adf", "manuals/audio_pyramidsound_manual.txt", "manuals/Pyramid_Expansions.pdf", ""},
    {111, "pyramidsampler", "Amiga Sound Sampler", "Pyramid / Omni-Eureka Electronics", 1990,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_pyramidsampler_install.adf", "manuals/audio_pyramidsampler_manual.txt", "manuals/Pyramid_Expansions.pdf", ""},
    {112, "pyramidmidi", "MIDI", "Pyramid / Omni-Eureka Electronics", 1990,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_pyramidmidi_install.adf", "manuals/audio_pyramidmidi_manual.txt", "manuals/Pyramid_Expansions.pdf", ""},
    {113, "rex9216", "Amiga Sound Sampler (9216)", "Rex Datentechnik", 1988,
     "8-bit Mono Successive-Approximation ADC Sampler", "parallel port, joystick port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 1u, 0u, 0u, "paula.audio",
     "drivers/audio_rex9216_install.adf", "manuals/audio_rex9216_manual.txt", "", ""},
    {114, "rex9219", "Amiga Sound Sampler Stereo (9219)", "Rex Datentechnik", 1990,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port, joystick port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_rex9219_install.adf", "manuals/audio_rex9219_manual.txt", "", ""},
    {115, "rex9218", "Midi Interface A1000 (9218)", "Rex Datentechnik", 1988,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port, joystick port", "A1000", 0x001u,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_rex9218_install.adf", "manuals/audio_rex9218_manual.txt", "", ""},
    {116, "rex9217", "Midi Interface A500/2000 (9217)", "Rex Datentechnik", 1988,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port, joystick port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_rex9217_install.adf", "manuals/audio_rex9217_manual.txt", "manuals/Rex_MIDI-Interface_9217.txt", ""},
    {117, "megamixmaster", "Megamix Master", "Rombo Productions", 1992,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_megamixmaster_install.adf", "manuals/audio_megamixmaster_manual.txt", "", ""},
    {118, "siliconstudio", "Silicon Studio", "Silicon Studio", 1998,
     "TI TMS320C31 32-bit Floating-Point DSP + 6x Motorola DSP56002", "Zorro III", "A3000, A4000", 0x060u,
     3u, 5u, false, true, true,
     16u, 51200u, 8u, 2127u, 12u, "soundstage.audio",
     "drivers/audio_siliconstudio_install.adf", "manuals/audio_siliconstudio_manual.txt", "", ""},
    {119, "skylesmidi", "MIDI for Amiga", "Skyles Electric Works", 1986,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "A1000, A500, A2000", 0x213u,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_skylesmidi_install.adf", "manuals/audio_skylesmidi_manual.txt", "", ""},
    {120, "midistar", "MIDI-Star", "Spirit Technology", 1989,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_midistar_install.adf", "manuals/audio_midistar_manual.txt", "manuals/SpiritTechnology-Brochure.pdf", ""},
    {121, "starsound", "StarSound", "Starvision International / Centaur Software", 1989,
     "8-bit Stereo Parallel ADC Sampler + 31.25 kbaud MIDI In/Out/Thru", "parallel port, serial port", "any Amiga", 0x3FFu,
     6u, 3u, true, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_starsound_install.adf", "manuals/audio_starsound_manual.txt", "manuals/StarSound_Box.jpg", ""},
    {122, "steinbergmidi", "Amiga-Midi-Interface", "Steinberg", 1990,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_steinbergmidi_install.adf", "manuals/audio_steinbergmidi_manual.txt", "", ""},
    {123, "ad1012", "AD1012", "Sunrize Industries", 1991,
     "Analog Devices ADSP-2105 10-MIPS DSP + SMPTE Synchronizer", "Zorro II", "A2000, A3000, A4000", 0x070u,
     3u, 4u, false, true, true,
     12u, 48000u, 4u, 2127u, 1u, "ad516.audio",
     "drivers/audio_ad1012_install.adf", "manuals/audio_ad1012_manual.txt", "", "drivers/Studio16-205-1.dms"},
    {124, "ad516", "AD516", "Sunrize Industries", 1992,
     "Analog Devices ADSP-2105 10-MIPS DSP + SMPTE Synchronizer", "Zorro II", "A2000, A3000, A4000", 0x070u,
     3u, 4u, false, true, true,
     16u, 48000u, 8u, 2127u, 2u, "ad516.audio",
     "drivers/audio_ad516_install.adf", "manuals/audio_ad516_manual.txt", "", "drivers/SMPTEOut-301.dms"},
    {125, "dd524", "DD524", "Sunrize Industries", 1993,
     "Analog Devices ADSP-2105 10-MIPS DSP + SMPTE Synchronizer", "Zorro II", "A2000, A3000, A4000", 0x070u,
     3u, 4u, false, true, true,
     24u, 48000u, 8u, 2127u, 3u, "ad516.audio",
     "drivers/audio_dd524_install.adf", "manuals/audio_dd524_manual.txt", "", ""},
    {126, "perfectsound", "Perfect Sound", "Sunrize Industries", 1986,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_perfectsound_install.adf", "manuals/audio_perfectsound_manual.txt", "manuals/PerfectSound_I.pdf", "drivers/PerfectSound-30.dms"},
    {127, "soundswitch", "SoundSwitch", "Sunrize Industries", 1994,
     "Stereo Audio Mixer / Equalizer / Amplifier Stage", "special (see text), floppy port", "A2000, A3000, A4000", 0x070u,
     8u, 9u, false, false, true,
     16u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_soundswitch_install.adf", "manuals/audio_soundswitch_manual.txt", "", ""},
    {128, "pris", "Pris", "Technical Developments", 1989,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "any Amiga", 0x3FFu,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_pris_install.adf", "manuals/audio_pris_manual.txt", "", ""},
    {129, "midiconnector", "MIDI Connector", "The Disc Company", 1990,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_midiconnector_install.adf", "manuals/audio_midiconnector_manual.txt", "", ""},
    {130, "trilogmidi2", "MIDI II", "Trilog Data", 1988,
     "31.25 kbaud Opto-Isolated UART MIDI In/Out/Thru Interface", "serial port", "any Amiga", 0x3FFu,
     7u, 2u, true, false, false,
     0u, 31250u, 16u, 0u, 0u, "paula.audio",
     "drivers/audio_trilogmidi2_install.adf", "manuals/audio_trilogmidi2_manual.txt", "", ""},
    {131, "audiodigitiser", "Audio Digitizer", "Trilogic", 1989,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "A500, A500+, A1000, A2000", 0x213u,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_audiodigitiser_install.adf", "manuals/audio_audiodigitiser_manual.txt", "", ""},
    {132, "audiodigitiser2", "Stereo Sampler Mk II", "Trilogic", 1990,
     "8-bit Stereo Successive-Approximation ADC Sampler", "parallel port", "A500, A500+, A1000, A2000", 0x213u,
     6u, 1u, false, true, false,
     8u, 44100u, 2u, 0u, 0u, "paula.audio",
     "drivers/audio_audiodigitiser2_install.adf", "manuals/audio_audiodigitiser2_manual.txt", "", ""},
    {133, "vfsoundsystem", "VF Sound System", "Valenta Ferenc", 1999,
     "Crystal CS4222 20-bit Codec + STA013 MP3 DSP + SSM2163 Mixer", "clock port", "A1200", 0x008u,
     1u, 6u, false, true, true,
     20u, 48000u, 2u, 0u, 0u, "vfsound.audio",
     "drivers/audio_vfsoundsystem_install.adf", "manuals/audio_vfsoundsystem_manual.txt", "", ""},
    {134, "concierto", "Concierto", "Village Tronic", 1997,
     "ESS1868 16-bit Audio + Yamaha OPL3 18-Voice FM Synth + MPU-401 MIDI", "special (see text),", "A2000, A3000, A4000", 0x070u,
     5u, 9u, true, true, true,
     16u, 44100u, 2u, 0u, 0u, "concierto.audio",
     "drivers/audio_concierto_install.adf", "manuals/audio_concierto_manual.txt", "manuals/Concierto_english.pdf", "drivers/Concierto-19.lha"},
    {135, "zz9000ax", "MNT ZZ9000AX (Audio Expansion for ZZ9000)", "MNT Research / Blitter Studio", 2021,
     "16-bit 48 kHz Stereo DAC + ADAU1701 10-Band EQ DSP + MHI MP3/Ogg Hardware Decoder + Paula Auto-Mix", "ZZ9000 Expansion Header (Zorro II / Zorro III / A500 ZZ9500CX)", "A500, A500+, A1500, A2000, A2500, A3000, A4000", 0x272u,
     4u, 9u, false, true, true,
     16u, 48000u, 2u, 28014u, 3u, "zz9000ax.audio",
     "drivers/audio_mnt_zz9000ax_install.adf", "manuals/audio_mnt_zz9000ax_manual.txt", "manuals/ZZ9000AX_Audio_Manual_R1.pdf", "drivers/zz9000-drivers-v2.9.1.lha"},
    {136, "pistorm_ahi", "PiStorm Pi-AHI 16-Bit 48 kHz Digital Audio (RPi 3A+)", "PiStorm / Claude Schwarz", 2022,
     "Raspberry Pi 3A+ VideoCore HDMI / I2S 16-bit 48 kHz 8-Channel AHI Digital Audio (pi-ahi.audio & piaudio)", "PiStorm RPi 3A+ Audio Bridge (All Amigas)", "All Amiga Models (A500, A500+, A600, A1000, A1200, A2000, A3000, A4000, CDTV, CD32)", 0x3FFu,
     4u, 9u, false, false, true,
     16u, 48000u, 2u, 57022u, 109u, "pi-ahi.audio",
     "drivers/audio_pistorm_ahi_install.adf", "manuals/audio_pistorm_ahi_manual.txt", "manuals/PiStorm_Emu68_RPi3APlus_Manual.pdf", "drivers/Emu68-tools-v1.1.zip"},
};

#ifdef _WIN32
struct WinAudioCaptureCtx {
  AudioCard* card = nullptr;
  HWAVEIN hwi = nullptr;
  WAVEHDR hdrs[4]{};
  int16_t bufs[4][1024]{};  // 512 stereo frames per buffer
  volatile bool closing = false;
};

static void CALLBACK wave_in_proc(HWAVEIN hwi, UINT uMsg, DWORD_PTR dwInstance,
                                  DWORD_PTR dwParam1, DWORD_PTR /*dwParam2*/) {
  if (uMsg != WIM_DATA || !dwInstance) return;
  auto* ctx = reinterpret_cast<WinAudioCaptureCtx*>(dwInstance);
  if (ctx->closing || !ctx->card) return;
  auto* hdr = reinterpret_cast<WAVEHDR*>(dwParam1);
  if (hdr && hdr->dwBytesRecorded >= 4) {
    size_t frames = hdr->dwBytesRecorded / 4;
    ctx->card->push_host_capture_samples(reinterpret_cast<const int16_t*>(hdr->lpData), frames);
  }
  if (!ctx->closing && hdr) {
    waveInAddBuffer(hwi, hdr, sizeof(WAVEHDR));
  }
}

static void CALLBACK midi_in_proc(HMIDIIN /*hmi*/, UINT wMsg, DWORD_PTR dwInstance,
                                  DWORD_PTR dwParam1, DWORD_PTR /*dwParam2*/) {
  if (!dwInstance) return;
  auto* card = reinterpret_cast<AudioCard*>(dwInstance);
  if (wMsg == MIM_DATA) {
    uint32_t msg = static_cast<uint32_t>(dwParam1);
    uint8_t st = static_cast<uint8_t>(msg & 0xFFu);
    uint8_t d1 = static_cast<uint8_t>((msg >> 8) & 0xFFu);
    uint8_t d2 = static_cast<uint8_t>((msg >> 16) & 0xFFu);
    uint8_t bytes[3] = {st, d1, d2};
    size_t len = 3;
    uint8_t hi = st & 0xF0u;
    if (st >= 0xF8u) len = 1;
    else if (hi == 0xC0u || hi == 0xD0u || st == 0xF1u || st == 0xF3u) len = 2;
    else if (st == 0xF6u) len = 1;
    card->inject_midi_rx(bytes, len);
  }
}
#endif

}  // namespace

AudioCard::~AudioCard() {
  close_host_devices();
}

const AudioCardInfo* AudioCard::card_info(int card_id) {
  if (card_id < 1 || card_id > kCardCount) return nullptr;
  return &kAudioCardTable[card_id - 1];
}

bool AudioCard::is_compatible(int card_id, bool is_a1000, bool is_a500, bool is_a500_plus,
                              bool is_a600, bool is_a1200, bool is_z2_box,
                              bool is_a3000, bool is_a4000, bool is_cdtv, bool is_cd32) {
  if (card_id == 0) return true;
  const AudioCardInfo* inf = card_info(card_id);
  if (!inf) return false;
  uint16_t m = 0;
  if (is_a1000)     m |= kCompatA1000;
  if (is_a500)      m |= kCompatA500;
  if (is_a500_plus) m |= kCompatA500Plus | kCompatA500;
  if (is_a600)      m |= kCompatA600;
  if (is_a1200)     m |= kCompatA1200;
  if (is_z2_box)    m |= kCompatA2000;
  if (is_a3000)     m |= kCompatA3000;
  if (is_a4000)     m |= kCompatA4000;
  if (is_cdtv)      m |= kCompatCDTV;
  if (is_cd32)      m |= kCompatCD32;
  return (inf->compat_mask & m) != 0;
}

void AudioCard::close_host_devices() {
#ifdef _WIN32
  if (midi_in_handle_ != 0) {
    HMIDIIN hmi = reinterpret_cast<HMIDIIN>(midi_in_handle_);
    midiInStop(hmi);
    midiInReset(hmi);
    midiInClose(hmi);
    midi_in_handle_ = 0;
  }
  if (midi_out_handle_ != 0) {
    HMIDIOUT hmo = reinterpret_cast<HMIDIOUT>(midi_out_handle_);
    midiOutReset(hmo);
    midiOutClose(hmo);
    midi_out_handle_ = 0;
  }
  if (wave_in_handle_ != 0) {
    auto* ctx = reinterpret_cast<WinAudioCaptureCtx*>(wave_in_handle_);
    ctx->closing = true;
    if (ctx->hwi) {
      waveInStop(ctx->hwi);
      waveInReset(ctx->hwi);
      for (int i = 0; i < 4; ++i) {
        if (ctx->hdrs[i].dwFlags & WHDR_PREPARED) {
          waveInUnprepareHeader(ctx->hwi, &ctx->hdrs[i], sizeof(WAVEHDR));
        }
      }
      waveInClose(ctx->hwi);
    }
    delete ctx;
    wave_in_handle_ = 0;
  }
#endif
}

void AudioCard::open_host_devices() {
#ifdef _WIN32
  if (has_midi_) {
    MIDIOUTCAPSA moc{};
    if (midiOutGetDevCapsA(MIDI_MAPPER, &moc, sizeof(moc)) == MMSYSERR_NOERROR && moc.szPname[0]) {
      midi_out_name_ = moc.szPname;
    } else if (midiOutGetNumDevs() > 0 && midiOutGetDevCapsA(0, &moc, sizeof(moc)) == MMSYSERR_NOERROR) {
      midi_out_name_ = moc.szPname;
    } else {
      midi_out_name_ = "Windows MIDI Mapper (Built-In Synth)";
    }
    HMIDIOUT hmo = nullptr;
    if (midiOutOpen(&hmo, MIDI_MAPPER, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR && hmo) {
      midi_out_handle_ = reinterpret_cast<uintptr_t>(hmo);
    } else if (midiOutGetNumDevs() > 0 && midiOutOpen(&hmo, 0, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR && hmo) {
      midi_out_handle_ = reinterpret_cast<uintptr_t>(hmo);
    }

    if (midiInGetNumDevs() > 0) {
      MIDIINCAPSA mic{};
      if (midiInGetDevCapsA(0, &mic, sizeof(mic)) == MMSYSERR_NOERROR && mic.szPname[0]) {
        midi_in_name_ = mic.szPname;
      }
      HMIDIIN hmi = nullptr;
      if (midiInOpen(&hmi, 0, reinterpret_cast<DWORD_PTR>(&midi_in_proc),
                     reinterpret_cast<DWORD_PTR>(this), CALLBACK_FUNCTION) == MMSYSERR_NOERROR && hmi) {
        midiInStart(hmi);
        midi_in_handle_ = reinterpret_cast<uintptr_t>(hmi);
      }
    } else {
      midi_in_name_ = "Windows MIDI Input (Ready / Virtual Loopback)";
    }
  }

  if (has_sampler_) {
    if (waveInGetNumDevs() > 0) {
      WAVEINCAPSA wic{};
      if (waveInGetDevCapsA(0, &wic, sizeof(wic)) == MMSYSERR_NOERROR && wic.szPname[0]) {
        wave_in_name_ = wic.szPname;
      }
      WAVEFORMATEX wfx{};
      wfx.wFormatTag = WAVE_FORMAT_PCM;
      wfx.nChannels = 2;
      wfx.nSamplesPerSec = 44100;
      wfx.wBitsPerSample = 16;
      wfx.nBlockAlign = 4;
      wfx.nAvgBytesPerSec = 44100 * 4;
      auto* ctx = new WinAudioCaptureCtx();
      ctx->card = this;
      if (waveInOpen(&ctx->hwi, WAVE_MAPPER, &wfx, reinterpret_cast<DWORD_PTR>(&wave_in_proc),
                     reinterpret_cast<DWORD_PTR>(ctx), CALLBACK_FUNCTION) == MMSYSERR_NOERROR && ctx->hwi) {
        for (int i = 0; i < 4; ++i) {
          ctx->hdrs[i].lpData = reinterpret_cast<LPSTR>(ctx->bufs[i]);
          ctx->hdrs[i].dwBufferLength = sizeof(ctx->bufs[i]);
          waveInPrepareHeader(ctx->hwi, &ctx->hdrs[i], sizeof(WAVEHDR));
          waveInAddBuffer(ctx->hwi, &ctx->hdrs[i], sizeof(WAVEHDR));
        }
        waveInStart(ctx->hwi);
        wave_in_handle_ = reinterpret_cast<uintptr_t>(ctx);
      } else {
        delete ctx;
      }
    }
  }
#endif
}

void AudioCard::reset(int card_id, int sampler_source, int input_gain_pct) {
  close_host_devices();
  card_id_ = 0;
  chip_type_ = 0;
  bus_type_ = 0;
  has_midi_ = false;
  has_sampler_ = false;
  has_playback_ = false;
  sample_bits_ = 8;
  max_rate_hz_ = 44100;
  channels_ = 2;
  manuf_id_ = 0;
  prod_id_ = 0;
  configured_ = false;
  base_addr_ = 0;
  cfg_hi_ = 0;
  cfg_lo_ = 0;
  irq_pending_ = false;
  sampler_source_ = sampler_source;
  input_gain_pct_ = std::clamp(input_gain_pct, 10, 400);
  midi_running_status_ = 0;
  midi_data_needed_ = 0;
  midi_data_idx_ = 0;
  in_sysex_ = false;
  sysex_buf_.clear();
  midi_tx_count_ = 0;
  midi_rx_count_ = 0;
  last_midi_msg_ = 0;
  midi_rx_head_ = 0;
  midi_rx_tail_ = 0;
  adc_write_pos_ = 0;
  adc_read_pos_ = 0;
  synth_phase_ = 0;
  sampler_reads_ = 0;
  codec_idx_ = 0;
  std::memset(codec_regs_, 0, sizeof(codec_regs_));
  codec_regs_[12] = 0x8Au;  // CS4231A / AD1848 Chip ID & revision
  dsp_icr_ = 0;
  dsp_cvr_ = 0x12u;
  dsp_isr_ = 0x03u;         // TRDY | TXDE
  dsp_ivr_ = 0x0Fu;
  std::memset(dsp_rx_, 0, sizeof(dsp_rx_));
  std::memset(dsp_tx_, 0, sizeof(dsp_tx_));
  opl_idx_ = 0;
  std::memset(opl_regs_, 0, sizeof(opl_regs_));
  sample_rate_reg_ = 44100;
  dac_fifo_.clear();
  dac_read_idx_ = 0;
  for (auto& v : voices_) v = SynthVoice{};

  const AudioCardInfo* inf = card_info(card_id);
  if (!inf) {
    dsp_ram_.clear();
    return;
  }

  card_id_ = card_id;
  chip_type_ = inf->chip_type;
  bus_type_ = inf->bus_type;
  has_midi_ = inf->has_midi;
  has_sampler_ = inf->has_sampler;
  has_playback_ = inf->has_playback;
  sample_bits_ = inf->sample_bits;
  max_rate_hz_ = inf->max_rate_hz;
  channels_ = inf->channels;
  manuf_id_ = inf->manuf_id;
  prod_id_ = inf->prod_id;
  if (manuf_id_ == 0 && (bus_type_ == kBusZorro2 || bus_type_ == kBusZorro3)) {
    resolve_card_autoconfig_id(inf->manufacturer, inf->name, 7000 + card_id, manuf_id_, prod_id_);
  }
  cfg_hi_ = 0;
  cfg_lo_ = 0;
  sample_rate_reg_ = static_cast<uint16_t>(std::min<uint32_t>(65535u, max_rate_hz_ ? max_rate_hz_ : 44100u));
  dsp_ram_.assign(32768u, 0);

  // Pre-fill ADC ring buffer with a clean stereo 440 Hz (L) / 880 Hz (R) signal so samplers
  // immediately return valid waveforms before live host waveIn buffers arrive (or on headless systems).
  for (uint32_t i = 0; i < 8192u; ++i) {
    double t = static_cast<double>(i) / 44100.0;
    adc_ring_l_[i] = static_cast<int16_t>(std::sin(t * 2.0 * 3.141592653589793 * 440.0) * 14000.0);
    adc_ring_r_[i] = static_cast<int16_t>(std::sin(t * 2.0 * 3.141592653589793 * 880.0) * 14000.0);
  }
  adc_write_pos_ = 4096u;
  adc_read_pos_ = 0u;

  open_host_devices();
}

void AudioCard::midi_tx_byte(uint8_t b) {
  if (!has_midi()) return;
  ++midi_tx_count_;

  // 1. System Real-Time messages (0xF8..0xFF) can be interleaved anywhere without affecting running status
  if (b >= 0xF8u) {
    last_midi_msg_ = b;
#ifdef _WIN32
    if (midi_out_handle_ != 0) {
      midiOutShortMsg(reinterpret_cast<HMIDIOUT>(midi_out_handle_), static_cast<DWORD>(b));
    }
#endif
    return;
  }

  // 2. System Exclusive (0xF0 .. 0xF7)
  if (b == 0xF0u) {
    in_sysex_ = true;
    sysex_buf_.clear();
    sysex_buf_.push_back(b);
    return;
  }
  if (in_sysex_) {
    if (sysex_buf_.size() < 4096u) sysex_buf_.push_back(b);
    if (b == 0xF7u) {
      in_sysex_ = false;
#ifdef _WIN32
      if (midi_out_handle_ != 0 && !sysex_buf_.empty()) {
        MIDIHDR mhdr{};
        mhdr.lpData = reinterpret_cast<LPSTR>(sysex_buf_.data());
        mhdr.dwBufferLength = static_cast<DWORD>(sysex_buf_.size());
        mhdr.dwBytesRecorded = static_cast<DWORD>(sysex_buf_.size());
        HMIDIOUT hmo = reinterpret_cast<HMIDIOUT>(midi_out_handle_);
        if (midiOutPrepareHeader(hmo, &mhdr, sizeof(mhdr)) == MMSYSERR_NOERROR) {
          midiOutLongMsg(hmo, &mhdr, sizeof(mhdr));
          midiOutUnprepareHeader(hmo, &mhdr, sizeof(mhdr));
        }
      }
#endif
    } else if (b & 0x80u) {
      in_sysex_ = false;
    } else {
      return;
    }
  }

  // 3. Status byte (0x80..0xF6)
  if (b & 0x80u) {
    uint8_t hi = b & 0xF0u;
    if (hi >= 0x80u && hi <= 0xE0u) {
      midi_running_status_ = b;
      midi_data_needed_ = (hi == 0xC0u || hi == 0xD0u) ? 1 : 2;
      midi_data_idx_ = 0;
    } else if (b == 0xF1u || b == 0xF3u) {
      midi_running_status_ = b;
      midi_data_needed_ = 1;
      midi_data_idx_ = 0;
    } else if (b == 0xF2u) {
      midi_running_status_ = b;
      midi_data_needed_ = 2;
      midi_data_idx_ = 0;
    } else if (b == 0xF6u) {
      last_midi_msg_ = b;
#ifdef _WIN32
      if (midi_out_handle_ != 0) {
        midiOutShortMsg(reinterpret_cast<HMIDIOUT>(midi_out_handle_), static_cast<DWORD>(b));
      }
#endif
    }
    return;
  }

  // 4. Data byte (0x00..0x7F) using current or running status
  if (midi_running_status_ == 0 || midi_data_needed_ == 0) return;
  midi_data_buf_[midi_data_idx_++] = b;
  if (midi_data_idx_ >= midi_data_needed_) {
    uint8_t d1 = midi_data_buf_[0];
    uint8_t d2 = (midi_data_needed_ > 1) ? midi_data_buf_[1] : 0u;
    uint32_t msg = static_cast<uint32_t>(midi_running_status_) |
                   (static_cast<uint32_t>(d1) << 8) |
                   (static_cast<uint32_t>(d2) << 16);
    last_midi_msg_ = msg;
    midi_data_idx_ = 0;
#ifdef _WIN32
    if (midi_out_handle_ != 0) {
      midiOutShortMsg(reinterpret_cast<HMIDIOUT>(midi_out_handle_), static_cast<DWORD>(msg));
    }
#endif
    // Also trigger onboard Wavetable / OPL3 / Proteus synth voice if applicable
    uint8_t hi = midi_running_status_ & 0xF0u;
    if (hi == 0x90u && d2 > 0) {  // Note On
      int slot = 0;
      for (int i = 0; i < 8; ++i) {
        if (!voices_[i].active || voices_[i].note == d1) {
          slot = i;
          break;
        }
      }
      voices_[slot].active = true;
      voices_[slot].note = d1;
      voices_[slot].vel = d2;
      voices_[slot].freq = 440.0 * std::pow(2.0, (static_cast<int>(d1) - 69) / 12.0);
    } else if (hi == 0x80u || (hi == 0x90u && d2 == 0)) {  // Note Off
      for (int i = 0; i < 8; ++i) {
        if (voices_[i].active && voices_[i].note == d1) {
          voices_[i].active = false;
        }
      }
    }
    if (midi_running_status_ >= 0xF0u) {
      midi_running_status_ = 0;
      midi_data_needed_ = 0;
    }
  }
}

void AudioCard::inject_midi_rx(const uint8_t* data, size_t len) {
  if (!has_midi() || !data || len == 0) return;
  for (size_t i = 0; i < len; ++i) {
    uint32_t next_h = (midi_rx_head_ + 1u) & 1023u;
    if (next_h != midi_rx_tail_) {
      midi_rx_ring_[midi_rx_head_] = data[i];
      midi_rx_head_ = next_h;
      ++midi_rx_count_;
    }
  }
}

bool AudioCard::midi_rx_pop(uint8_t& b) {
  if (!has_midi() || midi_rx_head_ == midi_rx_tail_) return false;
  b = midi_rx_ring_[midi_rx_tail_];
  midi_rx_tail_ = (midi_rx_tail_ + 1u) & 1023u;
  return true;
}

void AudioCard::push_host_capture_samples(const int16_t* stereo_pcm, size_t frames) {
  if (!stereo_pcm || frames == 0) return;
  uint32_t wp = adc_write_pos_;
  for (size_t i = 0; i < frames; ++i) {
    adc_ring_l_[wp & 8191u] = stereo_pcm[i * 2];
    adc_ring_r_[wp & 8191u] = stereo_pcm[i * 2 + 1];
    ++wp;
  }
  adc_write_pos_ = wp;
}

int16_t AudioCard::next_adc_sample16(bool right_channel) {
  ++sampler_reads_;
  int32_t s = 0;
  if (sampler_source_ == 1) {
    // Pure 440 Hz (Left) / 880 Hz (Right) Stereo Calibration Sine Wave
    uint32_t p = synth_phase_++;
    double t = static_cast<double>(p) / 44100.0;
    double hz = right_channel ? 880.0 : 440.0;
    s = static_cast<int32_t>(std::sin(t * 2.0 * 3.141592653589793 * hz) * 16000.0);
  } else if (sampler_source_ == 2) {
    // Loopback from Amiga Paula output
    s = last_paula_sample_;
  } else {
    // Live Windows Audio Input (waveIn ring buffer)
    uint32_t rp = adc_read_pos_;
    if (rp == adc_write_pos_) {
      // Advance phase smoothly when between waveIn buffers
      rp = (synth_phase_++) & 8191u;
    } else {
      adc_read_pos_ = rp + 1u;
    }
    s = right_channel ? adc_ring_r_[rp & 8191u] : adc_ring_l_[rp & 8191u];
  }
  s = (s * input_gain_pct_) / 100;
  if (s > 32767) s = 32767;
  if (s < -32768) s = -32768;
  return static_cast<int16_t>(s);
}

uint8_t AudioCard::sample_parallel_port(uint8_t cia_b_pra) {
  // Standard Amiga parallel sampler pinout:
  // CIA-B PRA bit 2 (SEL) or bit 1 (POUT) selects Left (0) vs Right (1) stereo channel.
  bool right_ch = (channels_ >= 2) && ((cia_b_pra & 0x06u) != 0);
  int16_t s16 = next_adc_sample16(right_ch);
  int u8 = (static_cast<int>(s16) >> 8) + 128;
  if (u8 < 0) u8 = 0;
  if (u8 > 255) u8 = 255;
  return static_cast<uint8_t>(u8);
}

bool AudioCard::autoconfig_read(uint32_t addr, uint8_t& val) const {
  if (!uses_autoconfig() || configured_) return false;
  uint8_t er_type = (bus_type_ == kBusZorro3) ? 0x80u : 0xC1u;  // 64 KB Zorro III or Zorro II I/O board
  uint8_t er_flags = (bus_type_ == kBusZorro3) ? 0x82u : 0x00u;
  return std_autoconfig_read(addr, er_type, prod_id_, er_flags, manuf_id_, val);
}

bool AudioCard::autoconfig_write(uint32_t addr, uint8_t val) {
  if (!uses_autoconfig() || configured_) return false;
  uint32_t off = addr & 0xFFu;
  if (off == 0x44u) {
    cfg_hi_ = val;
    if (bus_type_ == kBusZorro3) {
      base_addr_ = (static_cast<uint32_t>(cfg_hi_) << 24) | (static_cast<uint32_t>(cfg_lo_) << 16);
      if (base_addr_ >= 0x10000000u) configured_ = true;
    }
    return true;
  }
  if (off == 0x45u || off == 0x46u) {
    cfg_lo_ = (cfg_lo_ & 0x0Fu) | (val & 0xF0u);
    return true;
  }
  if (off == 0x48u) {
    if (bus_type_ == kBusZorro3) {
      if (val >= 0x10u) {
        base_addr_ = static_cast<uint32_t>(val) << 24;
        configured_ = true;
      } else {
        cfg_lo_ = (cfg_lo_ & 0x0Fu) | (val & 0xF0u);
      }
    } else {
      base_addr_ = static_cast<uint32_t>(val) << 16;
      configured_ = true;
    }
    return true;
  }
  if (off == 0x4Au) {
    cfg_lo_ = (cfg_lo_ & 0xF0u) | ((val >> 4) & 0x0Fu);
    return true;
  }
  if (off == 0x4Cu || off == 0x4Eu) {
    base_addr_ = 0;
    configured_ = true;
    return true;
  }
  return true;
}

bool AudioCard::owns_addr(uint32_t addr, uint32_t& off) const {
  if (!enabled()) return false;
  if (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x10000u) {
    off = addr - base_addr_;
    return true;
  }
  // Clockport audio cards on A1200 ($D80000..$D8FFFF) and Prelude/Picasso IV modules
  if ((bus_type_ == kBusClockPort || bus_type_ == kBusSpecial || card_id_ == 3 || card_id_ == 69) &&
      addr >= 0x00D80000u && addr < 0x00D90000u) {
    off = addr - 0x00D80000u;
    return true;
  }
  // PCMCIA audio cards on A600/A1200 (HiSoft Aura, AmiGUS mini at $A20000..$A2FFFF)
  if ((bus_type_ == kBusPcmcia || card_id_ == 97) &&
      addr >= 0x00A20000u && addr < 0x00A30000u) {
    off = addr - 0x00A20000u;
    return true;
  }
  return false;
}

bool AudioCard::mem_read8(uint32_t addr, uint8_t& val) {
  uint32_t off = 0;
  if (!owns_addr(addr, off)) return false;

  if (off >= 0x2000u && off < 0x2000u + dsp_ram_.size()) {
    val = dsp_ram_[off - 0x2000u];
    return true;
  }

  switch (off & 0x3Fu) {
    case 0x00u:  // Codec / Board Status: bit 7=IRQ, bit 6=Play, bit 5=Capt, bit 4=FIFO ready, bit 0=Ready
      val = static_cast<uint8_t>((irq_pending_ ? 0x80u : 0x00u) | 0x71u);
      return true;
    case 0x01u:  // CS4231A / AD1848 Index Register
      val = codec_idx_;
      return true;
    case 0x02u:  // CS4231A / AD1848 Indexed Data Register
      val = codec_regs_[codec_idx_ & 0x1Fu];
      return true;
    case 0x03u:  // IRQ Status
      val = irq_pending_ ? 0x01u : 0x00u;
      return true;
    case 0x04u:
      val = static_cast<uint8_t>(sample_rate_reg_ >> 8);
      return true;
    case 0x05u:
      val = static_cast<uint8_t>(sample_rate_reg_ & 0xFFu);
      return true;
    case 0x06u: {  // ADC Capture FIFO High Byte
      int16_t s = next_adc_sample16(false);
      dsp_rx_[0] = static_cast<uint8_t>(s >> 8);
      dsp_rx_[1] = static_cast<uint8_t>(s & 0xFFu);
      val = dsp_rx_[0];
      return true;
    }
    case 0x07u:  // ADC Capture FIFO Low Byte
      val = dsp_rx_[1];
      return true;
    case 0x08u:  // Left Peak Level
      val = static_cast<uint8_t>(std::min(255, std::abs(static_cast<int>(adc_ring_l_[adc_read_pos_ & 8191u])) >> 7));
      return true;
    case 0x09u:  // Right Peak Level
      val = static_cast<uint8_t>(std::min(255, std::abs(static_cast<int>(adc_ring_r_[adc_read_pos_ & 8191u])) >> 7));
      return true;
    case 0x0Au:  // Onboard MIDI UART Status (bit 0 = RX available, bit 1 = TX ready)
      val = static_cast<uint8_t>((midi_rx_available() ? 0x01u : 0x00u) | 0x02u);
      return true;
    case 0x0Bu: {  // Onboard MIDI UART RX Data
      uint8_t mb = 0;
      midi_rx_pop(mb);
      val = mb;
      return true;
    }
    case 0x0Cu:  // OPL3 / Synth Status (0x00 = OPL3 detected)
      val = 0x00u;
      return true;
    case 0x0Du:
      val = opl_regs_[opl_idx_];
      return true;
    // Motorola DSP56002 Host Interface (Delfina / SoundStage) at +$10..+$17
    case 0x10u: val = dsp_icr_; return true;
    case 0x11u: val = dsp_cvr_; return true;
    case 0x12u: val = dsp_isr_; return true;
    case 0x13u: val = dsp_ivr_; return true;
    case 0x14u: val = 0x00u; return true;
    case 0x15u: val = dsp_rx_[0]; return true;
    case 0x16u: val = dsp_rx_[1]; return true;
    case 0x17u: val = dsp_rx_[2]; return true;
    default:
      val = 0;
      return true;
  }
}

bool AudioCard::mem_write8(uint32_t addr, uint8_t val) {
  uint32_t off = 0;
  if (!owns_addr(addr, off)) return false;

  if (off >= 0x2000u && off < 0x2000u + dsp_ram_.size()) {
    dsp_ram_[off - 0x2000u] = val;
    return true;
  }

  switch (off & 0x3Fu) {
    case 0x00u:
      if ((val & 0x80u) == 0) irq_pending_ = false;
      return true;
    case 0x01u:
      codec_idx_ = val;
      return true;
    case 0x02u: {
      uint8_t idx = codec_idx_ & 0x1Fu;
      codec_regs_[idx] = val;
      if (idx == 8u) {
        // CS4231A / AD1848 Clock & Data Format Register (I8 bits 3..0 select sample rate)
        static const uint16_t kCsRates[16] = {
            8000, 5512, 16000, 11025, 27428, 18900, 32000, 22050,
            48000, 37800, 64000, 44100, 48000, 33075, 9600, 6615};
        sample_rate_reg_ = kCsRates[val & 0x0Fu];
      }
      return true;
    }
    case 0x03u:
      irq_pending_ = false;
      return true;
    case 0x04u:
      sample_rate_reg_ = static_cast<uint16_t>((static_cast<uint16_t>(val) << 8) | (sample_rate_reg_ & 0xFFu));
      return true;
    case 0x05u:
      sample_rate_reg_ = static_cast<uint16_t>((sample_rate_reg_ & 0xFF00u) | val);
      return true;
    case 0x06u:
      dsp_tx_[0] = val;
      return true;
    case 0x07u: {
      dsp_tx_[1] = val;
      int16_t s = static_cast<int16_t>((static_cast<uint16_t>(dsp_tx_[0]) << 8) | dsp_tx_[1]);
      if (dac_fifo_.size() < 65536u) dac_fifo_.push_back(s);
      return true;
    }
    case 0x0Bu:  // Onboard MIDI UART TX Data
      midi_tx_byte(val);
      return true;
    case 0x0Cu:
    case 0x0Eu:
      opl_idx_ = val;
      return true;
    case 0x0Du:
    case 0x0Fu: {
      opl_regs_[opl_idx_] = val;
      // OPL3 / FM Key-On (registers $B0..$B8: bit 5 = Key-On, bits 4..2 = Block/Octave, bits 1..0 + $A0..$A8 = F-Num)
      if (opl_idx_ >= 0xB0u && opl_idx_ <= 0xB8u) {
        int ch = opl_idx_ - 0xB0u;
        if (ch < 8) {
          bool kon = (val & 0x20u) != 0;
          uint32_t fnum = (static_cast<uint32_t>(val & 0x03u) << 8) | opl_regs_[0xA0u + ch];
          int block = (val >> 2) & 0x07;
          voices_[ch].active = kon && (fnum > 0);
          voices_[ch].freq = (static_cast<double>(fnum) * 49716.0 * std::pow(2.0, block - 20));
          voices_[ch].vel = 100;
        }
      }
      return true;
    }
    // Motorola DSP56002 Host Interface
    case 0x10u: dsp_icr_ = val; return true;
    case 0x11u:
      dsp_cvr_ = val & ~0x80u;  // Host Command completes immediately
      dsp_isr_ |= 0x03u;
      return true;
    case 0x13u: dsp_ivr_ = val; return true;
    case 0x15u: dsp_tx_[0] = val; dsp_rx_[0] = val; return true;
    case 0x16u: dsp_tx_[1] = val; dsp_rx_[1] = val; return true;
    case 0x17u: {
      dsp_tx_[2] = val;
      dsp_rx_[2] = val;
      dsp_isr_ |= 0x01u;  // RXDF = 1 (DSP response word ready)
      int16_t s = static_cast<int16_t>((static_cast<uint16_t>(dsp_tx_[0]) << 8) | dsp_tx_[1]);
      if (dac_fifo_.size() < 65536u) dac_fifo_.push_back(s);
      return true;
    }
    default:
      return true;
  }
}

bool AudioCard::mem_read16(uint32_t addr, uint16_t& val) {
  uint8_t hi = 0, lo = 0;
  if (!mem_read8(addr, hi) || !mem_read8(addr + 1u, lo)) return false;
  val = static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
  return true;
}

bool AudioCard::mem_write16(uint32_t addr, uint16_t val) {
  if (!mem_write8(addr, static_cast<uint8_t>(val >> 8))) return false;
  mem_write8(addr + 1u, static_cast<uint8_t>(val & 0xFFu));
  return true;
}

void AudioCard::mix_frame_audio(std::vector<int16_t>& pcm, double host_rate) {
  if (!enabled() || pcm.empty()) return;
  last_paula_sample_ = pcm.back();
  if (host_rate <= 1000.0) host_rate = 44336.0;

  bool any_voice = false;
  for (const auto& v : voices_) {
    if (v.active) { any_voice = true; break; }
  }
  bool has_fifo = (dac_read_idx_ < dac_fifo_.size());
  bool is_eq = (chip_type_ == kChipAnalogEq);
  if (!any_voice && !has_fifo && !is_eq) return;

  for (size_t i = 0; i < pcm.size(); ++i) {
    int32_t s = pcm[i];
    if (is_eq) {
      s = (s * input_gain_pct_) / 100;
    }
    if (dac_read_idx_ < dac_fifo_.size()) {
      s += dac_fifo_[dac_read_idx_++];
    }
    if (any_voice) {
      double vmix = 0.0;
      for (auto& v : voices_) {
        if (!v.active) continue;
        // Rich FM / Wavetable harmonic tone
        double ph = v.phase * 2.0 * 3.141592653589793;
        vmix += (std::sin(ph) + 0.35 * std::sin(ph * 2.0 + 0.5 * std::sin(ph))) * (v.vel * 32.0);
        v.phase += v.freq / host_rate;
        if (v.phase >= 1.0) v.phase -= std::floor(v.phase);
      }
      s += static_cast<int32_t>(vmix);
    }
    if (s > 32767) s = 32767;
    if (s < -32768) s = -32768;
    pcm[i] = static_cast<int16_t>(s);
  }

  if (dac_read_idx_ >= dac_fifo_.size()) {
    dac_fifo_.clear();
    dac_read_idx_ = 0;
  }
}

// ============================================================================
// Miscellaneous Amiga Processor & FPU Expansions (All 23 Cards from
// https://amiga.resource.cx/dir/amiscproc for A600, A1000, A500, A2000, CDTV, CD32)
// ============================================================================

namespace {

static const MiscProcCardInfo kMiscProcCardTable[MiscProcCard::kCardCount] = {
    {1, "aca620", "ACA620 EC020", "Individual Computers", 2012,
     "A600 / A600HD", "68000 Socket (A600)", "MC68EC020 @ 16.7 MHz", "None",
     MiscProcCard::kCompatA600, 2, 0, 17, 17, 11, 16, false, false, false, 4626u, 70u,
     "drivers/amiscproc_aca620_install.adf", "manuals/amiscproc_aca620_manual.txt",
     "", "drivers/ACAtune.lha",
     "16 MB soldered RAM (up to 10.8 MB usable Fast RAM + 1 MB at $C00000), MapROM, PCMCIA compatible, ACAtune utility."},
    {2, "aca630", "ACA630", "Individual Computers", 2010,
     "A600 / A600HD", "68000 Socket (A600)", "MC68030 (MMU) @ 25 / 30 MHz", "None",
     MiscProcCard::kCompatA600, 4, 0, 30, 30, 64, 64, false, false, false, 4626u, 69u,
     "drivers/amiscproc_aca630_install.adf", "manuals/amiscproc_aca630_manual.txt",
     "manuals/A603_english.pdf", "drivers/ACAtune.lha",
     "25 MHz (32 MB) or 30 MHz (64 MB) 32-bit Fast RAM with fast 2-1-1-1 burst timing, MapROM, PCMCIA friendly."},
    {3, "aca630proto", "ACA630 (Prototype)", "Individual Computers", 2006,
     "A600 / A600HD", "68000 Socket (A600)", "MC68030 (MMU) @ 33 / 40 MHz", "None",
     MiscProcCard::kCompatA600, 4, 0, 40, 40, 64, 128, false, false, false, 4626u, 68u,
     "drivers/amiscproc_aca630proto_install.adf", "manuals/amiscproc_aca630proto_manual.txt",
     "", "drivers/ACAtune.lha",
     "72-pin SIMM socket up to 128 MB 32-bit Fast RAM + 512 KB Flash ROM, PCMCIA friendly."},
    {4, "alphatronfpu", "Alphatron 68881 FPU Board", "Alphatron", 1988,
     "A1000, A500, A2000", "68000 Socket", "MC68000 @ 7.14 MHz", "MC68881 @ 16 MHz",
     MiscProcCard::kCompatA1000 | MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000,
     0, 1, 7, 16, 0, 0, false, false, false, 0u, 0u,
     "drivers/amiscproc_alphatronfpu_install.adf", "manuals/amiscproc_alphatronfpu_manual.txt",
     "", "",
     "68000 socket adapter adding an asynchronous 16 MHz MC68881 FPU to the Amiga 1000, 500, or 2000."},
    {5, "apollo620", "Apollo 620", "ACT Elektronik", 1995,
     "A600 / A600HD", "68000 Socket (A600)", "MC68020 @ 25 MHz", "MC68882 @ 25 MHz",
     MiscProcCard::kCompatA600, 3, 2, 25, 25, 4, 8, true, false, false, 8704u, 0u,
     "drivers/amiscproc_apollo620_install.adf", "manuals/amiscproc_apollo620_manual.txt",
     "", "",
     "72-pin SIMM socket for 1, 2, 4, or 8 MB Fast RAM (8 MB conflicts with PCMCIA slot)."},
    {6, "apollo630", "Apollo 630 (Viper 630)", "ACT Elektronik", 1997,
     "A600 / A600HD", "68000 Socket (A600)", "MC68030 (MMU) @ 33 - 50 MHz", "MC68882 @ 33 - 50 MHz",
     MiscProcCard::kCompatA600, 4, 2, 50, 50, 32, 32, false, false, false, 8738u, 35u,
     "drivers/amiscproc_apollo630_install.adf", "manuals/amiscproc_apollo630_manual.txt",
     "", "",
     "72-pin SIMM socket for 4, 8, 16, or 32 MB 32-bit Fast RAM (does not conflict with PCMCIA at any size)."},
    {7, "blizzardcdtv", "Blizzard CDTV", "Phase 5 Digital Products", 1992,
     "CDTV", "68000 Socket (CDTV)", "MC68000 @ 14.2 MHz", "None",
     MiscProcCard::kCompatCDTV, 0, 0, 14, 14, 2, 2, false, false, false, 8512u, 1u,
     "drivers/amiscproc_blizzardcdtv_install.adf", "manuals/amiscproc_blizzardcdtv_manual.txt",
     "", "",
     "14 MHz 68000 accelerator for Amiga CDTV with 2 MB 70ns SOJ Fast RAM."},
    {8, "csa1020", "CSA 68000/68020 Piggyback Board", "Computer System Associates (CSA)", 1986,
     "A1000, A500, A2000", "68000 Socket", "MC68020 @ 7.14 MHz", "MC68881 @ 7.14 MHz",
     MiscProcCard::kCompatA1000 | MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000,
     3, 1, 7, 14, 1, 1, false, false, false, 0u, 0u,
     "drivers/amiscproc_csa1020_install.adf", "manuals/amiscproc_csa1020_manual.txt",
     "", "",
     "68020 + 68881 math accelerator for 68000 socket with optional 512 KB / 1 MB Static RAM board."},
    {9, "ematrix630", "M-Tec E-Matrix 630 (T630 / Viper 630)", "M-Tec", 1997,
     "A600 / A600HD", "68000 Socket (A600)", "MC68030 (MMU) @ 40 MHz", "MC68882 @ 40 MHz",
     MiscProcCard::kCompatA600, 4, 2, 40, 40, 8, 8, true, false, true, 2192u, 51u,
     "drivers/amiscproc_ematrix630_install.adf", "manuals/amiscproc_ematrix630_manual.txt",
     "", "drivers/MTec-Turbotools-220.dms",
     "40 MHz 68030 + PGA FPU + 4 or 8 MB soldered RAM + battery-backed RTC (8 MB conflicts with PCMCIA)."},
    {10, "golemturbo1000", "Kupke Golem Turbo 1000", "Kupke", 1991,
     "A1000", "A1000 Side Expansion Port", "MC68030 (MMU) @ 14.2 MHz", "MC68882 @ 14 - 50 MHz",
     MiscProcCard::kCompatA1000, 4, 2, 14, 50, 8, 16, false, false, false, 2079u, 2u,
     "drivers/amiscproc_golemturbo1000_install.adf", "manuals/amiscproc_golemturbo1000_manual.txt",
     "", "",
     "A1000 side expansion 68030 @ 14 MHz + FPU up to 50 MHz + up to 16 MB Fast RAM with passthrough connector."},
    {11, "hurricane1000", "Ronin / IMtronics Hurricane 1000", "Ronin Research / IMtronics", 1987,
     "A1000", "68000 Socket (A1000)", "MC68020 / MC68030 @ 14.3 MHz", "MC68881 @ 16 / 20 MHz",
     MiscProcCard::kCompatA1000, 4, 1, 14, 20, 4, 4, false, false, false, 0u, 0u,
     "drivers/amiscproc_hurricane1000_install.adf", "manuals/amiscproc_hurricane1000_manual.txt",
     "", "drivers/Hurricane.lha",
     "14.3 MHz 68020/68030 + 16/20 MHz 68881 FPU + optional H1-Memory (1, 2, 3, or 4 MB Fast RAM)."},
    {12, "lucas", "Brad Fowles LUCAS (+ FRANCES Memory)", "Anakin Research / Brad Fowles", 1988,
     "A1000", "68000 Socket (A1000)", "MC68020 / MC68030 @ 16 / 20 MHz", "MC68881 / MC68882 @ 16 / 20 MHz",
     MiscProcCard::kCompatA1000, 4, 2, 20, 20, 4, 16, false, false, false, 0u, 0u,
     "drivers/amiscproc_lucas_install.adf", "manuals/amiscproc_lucas_manual.txt",
     "", "drivers/Lucas.lha",
     "Little Ugly Cheap Accelerator System: asynchronous 12-20 MHz 68020/030 + 68881/882 + FRANCES 32-bit RAM."},
    {13, "midgetracer", "CSA Midget Racer", "Computer System Associates (CSA)", 1989,
     "A1000, A2000", "68000 Socket", "MC68020 @ 7.14 MHz", "MC68881 / MC68882 @ 7.14 - 33 MHz",
     MiscProcCard::kCompatA1000 | MiscProcCard::kCompatA2000, 3, 2, 7, 33, 0, 0, false, false, false, 0u, 0u,
     "drivers/amiscproc_midgetracer_install.adf", "manuals/amiscproc_midgetracer_manual.txt",
     "", "",
     "Synchronous 68020 + asynchronous 68881/68882 FPU up to 33 MHz in the 68000 CPU socket."},
    {14, "netchfpu", "Netch 68881 Floating Point Coprocessor Board", "Netch Computer Products", 1986,
     "A1000, A500, A2000", "68000 Socket", "MC68010 @ 7.14 MHz", "MC68881 @ 16.5 MHz",
     MiscProcCard::kCompatA1000 | MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000,
     1, 1, 7, 16, 0, 0, false, false, false, 0u, 0u,
     "drivers/amiscproc_netchfpu_install.adf", "manuals/amiscproc_netchfpu_manual.txt",
     "", "",
     "Replaces 68000 with MC68010 @ 7.14 MHz + asynchronous MC68881 FPU @ 16.5 MHz."},
    {15, "over030", "CSA Over 030", "Computer System Associates (CSA)", 1988,
     "A1000, A2000", "68000 Socket", "MC68030 (MMU) @ 16 / 25 MHz", "MC68882 @ 25 MHz",
     MiscProcCard::kCompatA1000 | MiscProcCard::kCompatA2000, 4, 2, 25, 25, 0, 0, false, false, false, 0u, 0u,
     "drivers/amiscproc_over030_install.adf", "manuals/amiscproc_over030_manual.txt",
     "", "",
     "CSA 68030 + 68882 processor accelerator for Amiga 1000 and Amiga 2000 68000 socket."},
    {16, "pa1000", "Creative Microsystems PA-1000 / PAMC-1000", "Creative Microsystems (CMI)", 1988,
     "A1000, A2000", "68000 Socket", "MC68000 @ 14.3 MHz", "MC68881 @ 16 MHz",
     MiscProcCard::kCompatA1000 | MiscProcCard::kCompatA2000, 0, 1, 14, 16, 0, 0, false, false, true, 0u, 0u,
     "drivers/amiscproc_pa1000_install.adf", "manuals/amiscproc_pa1000_manual.txt",
     "", "drivers/CMI_PA-96.dms",
     "Software/jumper switchable 7.14 / 14.3 MHz 68000 accelerator + 16 MHz 68881 FPU + Kickstart ROM socket + RTC."},
    {17, "phoenixsupra28", "Georg Braun Supra Turbo 28 for A1000 Phoenix", "Georg Braun", 2005,
     "A1000", "Phoenix A1000 CPU Slot", "MC68HC000 @ 28 MHz", "None",
     MiscProcCard::kCompatA1000, 0, 0, 28, 28, 0, 0, false, false, false, 0u, 0u,
     "drivers/amiscproc_phoenixsupra28_install.adf", "manuals/amiscproc_phoenixsupra28_manual.txt",
     "", "drivers/68k_turbo.zip",
     "28 MHz MC68HC000 accelerator with 16 KB static RAM cache, software switchable to 7.14 MHz."},
    {18, "phoenixturbo2", "Georg Braun Phönix-Turbo II / Phönix-Turbo FE", "Georg Braun", 2005,
     "A1000", "Phoenix A1000 96-pin Slot", "MC68030 (MMU) @ 32 / 40 MHz", "MC68882 @ 32 / 40 MHz",
     MiscProcCard::kCompatA1000, 4, 2, 40, 40, 4, 4, false, false, false, 5012u, 11u,
     "drivers/amiscproc_phoenixturbo2_install.adf", "manuals/amiscproc_phoenixturbo2_manual.txt",
     "", "drivers/ph_turbo.zip",
     "32/40 MHz 68030 + 68882 FPU + 4 MB 32-bit SRAM + 512 KB Flash ROM (AutoConfig 5012/11 & 5012/12)."},
    {19, "phoenixturbo4", "Georg Braun Phönix-Turbo IV", "Georg Braun", 2005,
     "A1000", "Phoenix A1000 96-pin Slot", "MC68030 (MMU) @ 25 - 50 MHz", "MC68882 @ 25 - 50 MHz",
     MiscProcCard::kCompatA1000, 4, 2, 50, 50, 8, 8, false, false, false, 5012u, 13u,
     "drivers/amiscproc_phoenixturbo4_install.adf", "manuals/amiscproc_phoenixturbo4_manual.txt",
     "", "drivers/ph_speed.zip",
     "25-50 MHz 68030 + 68882 FPU + 8 MB 2-cycle 32-bit SRAM + 512 KB Flash ROM (AutoConfig 5012/13)."},
    {20, "sx32pro", "DCE SX-32 Pro", "DCE", 1996,
     "CD32", "CD32 Rear Expansion Slot", "MC68030 (MMU) @ 25 / 40 / 50 MHz", "MC68882 @ 25 / 50 MHz",
     MiscProcCard::kCompatCD32, 4, 2, 50, 50, 32, 64, false, true, false, 2157u, 0u,
     "drivers/amiscproc_sx32pro_install.adf", "manuals/amiscproc_sx32pro_manual.txt",
     "", "drivers/SX32Pro.dms",
     "Turns CD32 into an accelerated A1200: 25/50 MHz 68030 + 68882 + up to 64 MB SIMM + 44-pin IDE HD + Floppy/Serial/Parallel/VGA."},
    {21, "turboamiga1000", "CSA Turbo Amiga CPU (00920) + Memory (00919)", "Computer System Associates (CSA)", 1986,
     "A1000", "A1000 CPU + Local Bus", "MC68020 @ 14.3 MHz", "MC68881 @ 14.3 MHz",
     MiscProcCard::kCompatA1000, 3, 1, 14, 14, 2, 2, false, false, false, 0u, 0u,
     "drivers/amiscproc_turboamiga1000_install.adf", "manuals/amiscproc_turboamiga1000_manual.txt",
     "manuals/TurboAmigaCPU.pdf", "",
     "Synchronous 14.3 MHz 68020 + 68881 FPU with CSA 00919 32-bit Static Memory card."},
    {22, "turbocd", "W.A.W. Elektronik Turbo CD", "W.A.W. Elektronik", 1994,
     "CDTV", "68000 Socket (CDTV)", "MC68020 @ 14.28 MHz", "MC68881 / MC68882 @ 14.28 - 50 MHz",
     MiscProcCard::kCompatCDTV, 3, 2, 14, 50, 0, 0, false, false, false, 0u, 0u,
     "drivers/amiscproc_turbocd_install.adf", "manuals/amiscproc_turbocd_manual.txt",
     "manuals/TurboCD.pdf", "",
     "14.28 MHz 68020 + up to 50 MHz 68882 FPU for Amiga CDTV with fast Kickstart ROM access."},
    {23, "viper630", "Power Computing Viper 630", "Power Computing", 1997,
     "A600 / A600HD", "68000 Socket (A600)", "MC68030 (MMU) @ 40 MHz", "MC68882 @ 40 MHz",
     MiscProcCard::kCompatA600, 4, 2, 40, 40, 32, 32, false, false, false, 8738u, 35u,
     "drivers/amiscproc_viper630_install.adf", "manuals/amiscproc_viper630_manual.txt",
     "", "drivers/MTec-Turbotools-220.dms",
     "Power Computing UK variant of the E-Matrix 630 / Apollo 630 with 40 MHz 68030 + 68882 + up to 32 MB Fast RAM."},
    // ========================================================================
    // All 47 Amiga 500 / 500+ Processor Expansions (https://amiga.resource.cx/dir/a500proc)
    // ========================================================================
    {24, "20card", "20-Card", "Solid State Leisure", 1990,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 16 MHz", "MC68881 / MC68882 @ 16 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 3, 2, 16, 16, 1, 4, false, false, false, 0u, 0u,
     "drivers/a500proc_20card_install.adf", "manuals/a500proc_20card_manual.txt",
     "", "",
     "16 MHz PGA 68020 + synchronous 68881/68882 FPU with 1 to 4 MB DIP Fast RAM."},
    {25, "a5000", "A5000", "Solid State Leisure", 1991,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 16.67 MHz", "MC68882 @ 16.67 - 60 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 3, 2, 17, 25, 1, 4, false, false, false, 0u, 0u,
     "drivers/a500proc_a5000_install.adf", "manuals/a500proc_a5000_manual.txt",
     "", "drivers/A5000-40.dms",
     "16.67 MHz 68020 + asynchronous FPU up to 60 MHz + 1 to 4 MB 80ns DIP Fast RAM."},
    {26, "aca500", "ACA500", "Individual Computers", 2013,
     "A500, A500+", "Side Expansion Port + Dual CF IDE", "MC68EC000 @ 14 MHz", "None",
     MiscProcCard::kCompatA500, 0, 0, 14, 14, 2, 2, false, true, false, 4626u, 64u,
     "drivers/a500proc_aca500_install.adf", "manuals/a500proc_aca500_manual.txt",
     "", "drivers/ACAtune.lha",
     "14 MHz 68EC000 + 2 MB Fast RAM + 512 KB Flash ROM (Kickstart 1.3 & 3.1) + Dual Bootable CompactFlash IDE slots."},
    {27, "aca500plus", "ACA500plus", "Individual Computers", 2016,
     "A500, A500+", "Side Expansion Port + Dual CF IDE", "MC68SEC000 @ 14 / 21 / 28 / 42 MHz", "None",
     MiscProcCard::kCompatA500, 0, 0, 28, 42, 8, 8, false, true, false, 4626u, 64u,
     "drivers/a500proc_aca500plus_install.adf", "manuals/a500proc_aca500plus_manual.txt",
     "", "drivers/ACAtune.lha",
     "Up to 42 MHz 68SEC000 + 8 MB Fast RAM + 8 MB Flash ROM (Kickstart 1.2/1.3/3.1 + Action Replay) + Dual CF IDE + Clockport."},
    {28, "adspeed", "AdSpeed", "ICD", 1990,
     "A500, A500+, A1000, A2000", "68000 Socket", "MC68000 @ 14.3 MHz", "None",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA1000 | MiscProcCard::kCompatA2000,
     0, 0, 14, 14, 0, 0, false, false, false, 0u, 0u,
     "drivers/a500proc_adspeed_install.adf", "manuals/a500proc_adspeed_manual.txt",
     "manuals/AdSpeed.pdf", "drivers/AdSpeed-20.dms",
     "14.3 MHz 68000 accelerator with 32 KB high-speed SRAM cache (16 KB data/inst cache + 16 KB tag RAM), software switchable."},
    {29, "adspeedide", "AdSpeed/IDE", "ICD", 1991,
     "A500, A500+", "68000 Socket + 40-pin IDE", "MC68000 @ 14.3 MHz", "None",
     MiscProcCard::kCompatA500, 0, 0, 14, 14, 0, 0, false, true, false, 0u, 0u,
     "drivers/a500proc_adspeedide_install.adf", "manuals/a500proc_adspeedide_manual.txt",
     "manuals/AdSpeed.pdf", "drivers/ICDPrepHD-42.dms",
     "14.3 MHz 68000 accelerator with 32 KB SRAM cache and onboard 40-pin IDE hard disk controller."},
    {30, "animate", "Animate Turbo-Board I & II", "Harms Computertechnik", 1989,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 14 MHz", "MC68881 / MC68882 @ 14 - 25 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 3, 2, 14, 25, 0, 0, false, false, false, 0u, 0u,
     "drivers/a500proc_animate_install.adf", "manuals/a500proc_animate_manual.txt",
     "manuals/Animate_Turboboard.pdf", "",
     "14 MHz PGA 68020 + optional PGA FPU with dedicated oscillator in the 68000 socket."},
    {31, "apollo520", "Apollo 520 Turbo", "ACT Elektronik", 1994,
     "A500, A500+", "Side Expansion Port", "MC68020 @ 25 MHz", "MC68881 / MC68882 @ 25 - 50 MHz",
     MiscProcCard::kCompatA500, 3, 2, 25, 25, 4, 4, false, false, false, 8738u, 0u,
     "drivers/a500proc_apollo520_install.adf", "manuals/a500proc_apollo520_manual.txt",
     "", "",
     "25 MHz 68020 + up to 50 MHz 68882 FPU + 1 or 4 MB ZIP Fast RAM on the A500 side expansion port."},
    {32, "avanti", "Avanti", "Evolution Computer Systems", 1992,
     "A500, A500+, A2000", "68000 Socket", "MC68000 @ 14 MHz", "MC68881 @ 14 - 25 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 0, 1, 14, 14, 0, 0, false, false, false, 0u, 0u,
     "drivers/a500proc_avanti_install.adf", "manuals/a500proc_avanti_manual.txt",
     "manuals/Avanti.pdf", "drivers/Avanti.dms",
     "14 MHz 68000 accelerator + synchronous/asynchronous PGA 68881 math coprocessor."},
    {33, "b5000", "B5000", "Solid State Leisure", 1992,
     "A500, A500+, A2000", "68000 Socket", "MC68030 (MMU) @ 25 / 40 MHz", "MC68882 @ 25 - 50 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 4, 2, 25, 40, 4, 4, false, false, false, 0u, 0u,
     "drivers/a500proc_b5000_install.adf", "manuals/a500proc_b5000_manual.txt",
     "", "drivers/A5000-40.dms",
     "25 MHz 68030 or 40 MHz 68EC030 + 68882 FPU + 1 to 4 MB 32-bit DIP Fast RAM + Hardware MapROM."},
    {34, "bang", "Bang 2082", "Hardital", 1990,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 14.3 MHz", "MC68882 @ 25 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 3, 2, 14, 25, 0, 0, false, false, false, 0u, 0u,
     "drivers/a500proc_bang_install.adf", "manuals/a500proc_bang_manual.txt",
     "", "",
     "Synchronous 14.3 MHz 68020 + asynchronous 25 MHz 68882 FPU with DEV1 68020/68000 fallback switch."},
    {35, "bang1081", "Bang 1081", "Hardital", 1987,
     "A500, A500+, A2000", "68000 Socket", "MC68010 @ 7.14 MHz", "MC68881 @ 12 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 1, 1, 7, 14, 0, 0, false, false, false, 0u, 0u,
     "drivers/a500proc_bang1081_install.adf", "manuals/a500proc_bang1081_manual.txt",
     "", "",
     "MC68010 CPU + 12 MHz MC68881 FPU upgrade board for the Amiga 500 and Amiga 2000 68000 socket."},
    {36, "bang2081", "Bang 2081", "Hardital", 1987,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 14.3 / 16 MHz", "MC68881 @ 12 - 16 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 3, 1, 16, 16, 0, 0, false, false, false, 0u, 0u,
     "drivers/a500proc_bang2081_install.adf", "manuals/a500proc_bang2081_manual.txt",
     "", "",
     "14.3/16 MHz MC68020 + 12-16 MHz MC68881 FPU upgrade board for the Amiga 500 and Amiga 2000."},
    {37, "bigbang", "Big Bang", "Hardital", 1991,
     "A500, A500+", "68000 Socket", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     MiscProcCard::kCompatA500, 4, 2, 50, 50, 8, 8, false, false, false, 0u, 0u,
     "drivers/a500proc_bigbang_install.adf", "manuals/a500proc_bigbang_manual.txt",
     "manuals/BigBang.pdf", "drivers/BigBang.dms",
     "50 MHz PGA 68030 + 50 MHz PGA 68882 FPU + 2, 4, or 8 MB ZIP Fast RAM."},
    {38, "blizzard500", "Blizzard Turbo Memory", "Phase 5 Digital Products", 1992,
     "A500, A500+, A2000", "68000 Socket", "MC68000 @ 14 MHz", "None",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 0, 0, 14, 14, 8, 8, false, false, false, 8512u, 1u,
     "drivers/a500proc_blizzard500_install.adf", "manuals/a500proc_blizzard500_manual.txt",
     "", "drivers/Blizzard.dms",
     "14 MHz 68000 accelerator with 1 to 8 MB AutoConfig Fast RAM (8512/1) + 512 KB Shadow SRAM for Kickstart remapping."},
    {39, "convel68k", "68000 Turbo Board", "Convel", 1993,
     "A500, A500+, A1000, A2000", "68000 Socket", "MC68000 @ 14.28 MHz", "None",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA1000 | MiscProcCard::kCompatA2000,
     0, 0, 14, 14, 0, 0, false, false, false, 0u, 0u,
     "drivers/a500proc_convel68k_install.adf", "manuals/a500proc_convel68k_manual.txt",
     "", "",
     "14.28 MHz 68000 CPU socket accelerator with 7 / 14 MHz speed selector switch."},
    {40, "derringer", "Derringer & Derringer Platinum", "Computer System Associates (CSA)", 1992,
     "A500, A500+, A2000", "68000 Socket", "MC68030 (MMU) @ 25 / 33 / 40 / 50 MHz", "MC68882 @ 25 - 50 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 4, 2, 50, 50, 32, 32, false, false, false, 0u, 0u,
     "drivers/a500proc_derringer_install.adf", "manuals/a500proc_derringer_manual.txt",
     "manuals/Derringer030.pdf", "drivers/Derringer.dms",
     "25-50 MHz 68030 + 68882 FPU + 72-pin SIMM socket up to 32 MB 60ns 32-bit Fast RAM + Hardware MapROM."},
    {41, "ematrix530", "E-Matrix 530 (Viper 530)", "M-Tec", 1997,
     "A500, A500+", "68000 Socket + IDE + Fast SCSI-2", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     MiscProcCard::kCompatA500, 4, 2, 50, 50, 32, 128, false, true, false, 2192u, 33u,
     "drivers/a500proc_ematrix530_install.adf", "manuals/a500proc_ematrix530_manual.txt",
     "manuals/EMatrix530.pdf", "drivers/E-Matrix_SCSI.dms",
     "50 MHz 68030 + 68882 FPU + up to 128 MB SIMM + two 40-pin & one 44-pin IDE headers + NCR 53C94 Fast SCSI-2 (2192/33,36)."},
    {42, "golem530", "Golem 030 Turbo (A500)", "Kupke", 1991,
     "A500, A500+", "Side Expansion Port", "MC68030 (MMU) @ 14 MHz", "MC68882 @ 14 - 50 MHz",
     MiscProcCard::kCompatA500, 4, 2, 14, 50, 8, 16, false, false, false, 2073u, 4u,
     "drivers/a500proc_golem530_install.adf", "manuals/a500proc_golem530_manual.txt",
     "", "",
     "Side expansion 14 MHz 68030 + asynchronous PGA FPU + up to 16 MB DIP Fast RAM (AutoConfig 2073/4)."},
    {43, "goliat", "Goliat Turbo 020 / RE10", "Omega Datentechnik", 1992,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 14 - 25 MHz", "MC68881 @ 14 - 25 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 3, 1, 25, 25, 1, 1, false, false, false, 0u, 0u,
     "drivers/a500proc_goliat_install.adf", "manuals/a500proc_goliat_manual.txt",
     "", "",
     "14-25 MHz PGA 68020 + 68881 FPU + 128 KB to 512 KB high-speed static RAM cache."},
    {44, "gvp530", "A530 Turbo", "Great Valley Products (GVP)", 1992,
     "A500, A500+", "Side Expansion Port + Fast SCSI-2 DMA", "MC68EC030 / 68030 @ 40 MHz", "MC68882 @ 40 MHz",
     MiscProcCard::kCompatA500, 5, 2, 40, 50, 8, 8, false, false, false, 2017u, 11u,
     "drivers/a500proc_gvp530_install.adf", "manuals/a500proc_gvp530_manual.txt",
     "", "drivers/a530.dms",
     "40 MHz 68EC030/030 + 68882 FPU + 1/2/4/8 MB 64-pin GVP SIMM 32-bit Fast RAM + FaaaST DMA SCSI-2 + PC286 slot (2017/11)."},
    {45, "hurricane500", "Hurricane 500", "Daniel Instruments / IMtronics", 1988,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 14.3 MHz", "MC68881 / MC68882 @ 14 - 33 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 3, 2, 14, 33, 4, 4, false, false, false, 0u, 0u,
     "drivers/a500proc_hurricane500_install.adf", "manuals/a500proc_hurricane500_manual.txt",
     "", "drivers/Hurricane.lha",
     "Synchronous 14.3 MHz 68020 + asynchronous 33 MHz 68881/68882 FPU + 1 or 4 MB 70ns zero-wait-state 32-bit DIP RAM."},
    {46, "megamidget", "Mega-Midget Racer", "Computer System Associates (CSA)", 1990,
     "A500, A500+, A1000, A2000", "68000 Socket", "MC68030 (MMU) @ 16 / 20 / 25 / 33 / 38 MHz", "MC68882 @ 25 - 50 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA1000 | MiscProcCard::kCompatA2000,
     4, 2, 33, 40, 8, 8, false, false, false, 0u, 0u,
     "drivers/a500proc_megamidget_install.adf", "manuals/a500proc_megamidget_manual.txt",
     "manuals/Mega-Midget_Racer.pdf", "drivers/csamegamidget.DMS",
     "Up to 38 MHz 68030 + 50 MHz 68882 FPU + 512 KB SRAM + up to 8 MB Mega-Memory 2130 32-bit ZIP DRAM."},
    {47, "mtec520", "M-Tec 68020", "M-Tec / Neuroth Hardware Design", 1992,
     "A500, A500+, A2000", "68000 Socket", "MC68020 @ 14.3 / 16 MHz", "MC68881 / MC68882 @ 14 - 33 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 3, 2, 16, 25, 4, 4, false, false, false, 2192u, 6u,
     "drivers/a500proc_mtec520_install.adf", "manuals/a500proc_mtec520_manual.txt",
     "manuals/MTec68020_030.pdf", "drivers/Neuroth520.lha",
     "14.3/16 MHz PGA 68020 + PLCC FPU + 1 or 4 MB AutoConfig Fast RAM."},
    {48, "mtec520i", "M-Tec 68020i", "M-Tec", 1994,
     "A500, A500+", "68000 Socket", "MC68020 @ 14.28 MHz", "MC68881 / MC68882 @ 14 - 33 MHz",
     MiscProcCard::kCompatA500, 3, 2, 14, 25, 4, 4, false, false, false, 2192u, 6u,
     "drivers/a500proc_mtec520i_install.adf", "manuals/a500proc_mtec520i_manual.txt",
     "manuals/MTec68020_030.pdf", "drivers/M-Tec_68020i.dms",
     "14.28 MHz 68020 + FPU + 72-pin SIMM socket (1 or 4 MB Fast RAM) + MapROM jumper (AutoConfig 2192/6)."},
    {49, "mtec530", "M-Tec 68030", "M-Tec / Neuroth Hardware Design", 1993,
     "A500, A500+, A2000", "68000 Socket", "MC68030 (MMU) @ 14 / 28 MHz", "MC68882 @ 14 - 40 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 4, 2, 28, 40, 4, 4, false, false, false, 2192u, 3u,
     "drivers/a500proc_mtec530_install.adf", "manuals/a500proc_mtec530_manual.txt",
     "manuals/MTec68020_030.pdf", "drivers/MTec-Turbotools-220.dms",
     "68030 + asynchronous PLCC 68882 FPU up to 40 MHz + 1 or 4 MB soldered 32-bit Fast RAM (AutoConfig 2192/3)."},
    {50, "pak", "PAK-68", "c't Magazine", 1987,
     "A500, A500+", "68000 Socket", "MC68020 @ 12 / 16 MHz", "MC68881 @ 12 / 16 MHz",
     MiscProcCard::kCompatA500, 3, 1, 16, 16, 0, 0, false, false, false, 0u, 0u,
     "drivers/a500proc_pak_install.adf", "manuals/a500proc_pak_manual.txt",
     "", "",
     "Prozessor Austausch Karte (PAK-68): 12/16 MHz 68020 + 68881 FPU + 64 KB static cache."},
    {51, "pak2", "PAK-68/2", "c't Magazine", 1991,
     "A500, A500+", "68000 Socket", "MC68020 @ 16 - 33 MHz", "MC68882 @ 16 - 33 MHz",
     MiscProcCard::kCompatA500, 3, 2, 25, 33, 1, 1, false, false, false, 0u, 0u,
     "drivers/a500proc_pak2_install.adf", "manuals/a500proc_pak2_manual.txt",
     "", "",
     "Second-generation c't PAK-68/2 with GAL state machines, 68020 + 68882 FPU, and 256 KB Fast SRAM."},
    {52, "pak3", "PAK-68/3", "c't Magazine", 1994,
     "A500, A500+", "68000 Socket", "MC68030 (MMU) @ 25 - 50 MHz", "MC68882 @ 25 - 50 MHz",
     MiscProcCard::kCompatA500, 4, 2, 40, 50, 8, 16, false, false, false, 0u, 0u,
     "drivers/a500proc_pak3_install.adf", "manuals/a500proc_pak3_manual.txt",
     "", "",
     "Third-generation c't PAK-68/3: 25-50 MHz 68030 + 68882 FPU + up to 16 MB 32-bit Fast RAM + Second-Level Cache."},
    {53, "pamc500", "Processor Accelerator (PAMC-500)", "Creative Microsystems (CMI)", 1988,
     "A500, A500+", "68000 Socket", "MC68000 @ 14.32 MHz", "MC68881 @ 16 MHz",
     MiscProcCard::kCompatA500, 0, 1, 14, 16, 0, 0, false, false, false, 0u, 0u,
     "drivers/a500proc_pamc500_install.adf", "manuals/a500proc_pamc500_manual.txt",
     "", "drivers/CMI_PA-96.dms",
     "Software/jumper switchable 7 / 14.32 MHz 68000 accelerator + 16 MHz PGA 68881 FPU + Fast ROM mode."},
    {54, "professional530", "Professional 020 / 030", "Harms Computertechnik", 1990,
     "A500, A500+", "68000 Socket", "MC68030 (MMU) @ 28.5 MHz", "MC68882 @ 28.5 MHz",
     MiscProcCard::kCompatA500, 4, 2, 28, 30, 4, 4, false, false, false, 0u, 0u,
     "drivers/a500proc_professional530_install.adf", "manuals/a500proc_professional530_manual.txt",
     "manuals/Professional530.pdf", "",
     "14.3 MHz 68020 or 28.5 MHz 68030 + PGA FPU + optional 1 or 4 MB 32-bit DIP Fast RAM board."},
    {55, "professional530plus", "Professional 030 Plus 500", "Harms Computertechnik", 1993,
     "A500, A500+", "68000 Socket", "MC68030 (MMU) @ 28.5 MHz", "MC68882 @ 28 - 60 MHz",
     MiscProcCard::kCompatA500, 4, 2, 28, 50, 8, 8, false, false, false, 2560u, 16u,
     "drivers/a500proc_professional530plus_install.adf", "manuals/a500proc_professional530plus_manual.txt",
     "manuals/Professional030plus500.pdf", "drivers/Professional030Plus_A500.dms",
     "28.5 MHz PGA 68030 + up to 60 MHz PLCC 68882 FPU + 1, 2, 4, or 8 MB 32-bit ZIP Fast RAM (AutoConfig 2560/16)."},
    {56, "progressive540", "Progressive 500/040", "Progressive Peripherals & Software (PP&S)", 1992,
     "A500, A500+", "68000 Socket", "MC68040 (MMU/FPU) @ 28 / 35 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA500, 6, 3, 35, 40, 8, 8, false, false, false, 2026u, 187u,
     "drivers/a500proc_progressive540_install.adf", "manuals/a500proc_progressive540_manual.txt",
     "", "drivers/PPS_040-24.dms",
     "Full Motorola MC68040 @ 28 / 35 MHz for Amiga 500 with 4 or 8 MB 32-bit ZIP Fast RAM (AutoConfig 2026/187)."},
    {57, "sapphire", "Sapphire", "TTR Development", 1990,
     "A500, A500+, A1000, A2000", "68000 Socket", "MC68020 @ 7.14 / 12 MHz", "MC68882 @ 7.14 / 12 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA1000 | MiscProcCard::kCompatA2000,
     3, 2, 7, 14, 0, 0, false, false, false, 0u, 0u,
     "drivers/a500proc_sapphire_install.adf", "manuals/a500proc_sapphire_manual.txt",
     "", "",
     "Compact PGA 68020 + PGA 68882 math coprocessor board for the 68000 CPU socket."},
    {58, "stormbringer", "Stormbringer H530", "Daniel Instruments / IMtronics", 1990,
     "A500, A500+, A2000", "68000 Socket", "MC68030 (MMU) @ 16 / 22 / 28 / 36 / 50 MHz", "MC68882 @ 16 - 60 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 4, 2, 50, 50, 8, 8, false, false, false, 256u, 0u,
     "drivers/a500proc_stormbringer_install.adf", "manuals/a500proc_stormbringer_manual.txt",
     "", "",
     "16-50 MHz PGA 68030 + 16-60 MHz PGA 68882 FPU + 1, 2, 4, or 8 MB 32-bit ZIP Fast RAM (AutoConfig 256/0)."},
    {59, "supra28", "Supra Turbo 28", "Supra Corporation", 1993,
     "A500, A500+, A2000", "Side Expansion Port / CPU Slot", "MC68HC000 @ 28 MHz", "None",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 0, 0, 28, 28, 0, 0, false, false, false, 0u, 0u,
     "drivers/a500proc_supra28_install.adf", "manuals/a500proc_supra28_manual.txt",
     "", "drivers/SupraTurbo28-15.dms",
     "28 MHz MC68HC000 accelerator with 16 KB zero-wait-state static RAM cache and pass-through connector."},
    {60, "tornado", "Tornado / Mach 2", "Roßmöller Handshake", 1990,
     "A500, A500+, A2000", "68000 Socket", "MC68000 @ 14 MHz", "MC68881 @ 14 - 25 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 0, 1, 14, 14, 0, 0, false, false, false, 0u, 0u,
     "drivers/a500proc_tornado_install.adf", "manuals/a500proc_tornado_manual.txt",
     "", "drivers/Evolution-FPU.dms",
     "14 MHz 68000 accelerator with 16 KB Cache RAM and optional 68881 math coprocessor."},
    {61, "turbomaster", "Turbomaster", "BSC", 1991,
     "A500, A500+, A2000", "Side Expansion Port + SCSI-II", "MC68030 (MMU) @ 25 - 50 MHz", "MC68882 @ 25 - 50 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 4, 2, 50, 50, 8, 16, false, false, false, 2092u, 16u,
     "drivers/a500proc_turbomaster_install.adf", "manuals/a500proc_turbomaster_manual.txt",
     "", "",
     "25-50 MHz 68030 + 68882 FPU + Fast RAM + onboard SCSI-II host adapter."},
    {62, "viper520", "Viper 520CD", "Masoboshi / DCE", 1997,
     "A500, A500+", "68000 Socket + 40/44-pin IDE", "MC68EC020 @ 33 MHz", "MC68882 @ 33 MHz",
     MiscProcCard::kCompatA500, 2, 2, 33, 33, 8, 8, false, true, false, 2157u, 0u,
     "drivers/a500proc_viper520_install.adf", "manuals/a500proc_viper520_manual.txt",
     "manuals/Viper520.pdf", "",
     "33 MHz 68EC020 + 33 MHz PGA 68882 FPU + 4 or 8 MB Fast RAM + two 40-pin & one 44-pin IDE headers (AutoConfig 2157/0)."},
    {63, "viper530", "Viper 530", "Power Computing", 1997,
     "A500, A500+", "68000 Socket + IDE + Fast SCSI-2", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     MiscProcCard::kCompatA500, 4, 2, 50, 50, 32, 128, false, true, false, 2192u, 33u,
     "drivers/a500proc_viper530_install.adf", "manuals/a500proc_viper530_manual.txt",
     "manuals/EMatrix530.pdf", "drivers/E-Matrix_SCSI.dms",
     "Power Computing UK edition of the E-Matrix 530: 50 MHz 68030 + 68882 + up to 128 MB SIMM + IDE + NCR 53C94 SCSI-2."},
    {64, "vxl30", "VXL*30 (+ VXL RAM-32)", "Microbotics", 1991,
     "A500, A500+, A2000", "68000 Socket", "MC68030 (MMU) @ 25 / 40 / 50 MHz", "MC68882 @ 25 - 50 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 4, 2, 40, 50, 8, 8, false, false, false, 1010u, 68u,
     "drivers/a500proc_vxl30_install.adf", "manuals/a500proc_vxl30_manual.txt",
     "manuals/VXL30-Installation.pdf", "drivers/VXL30-12.dms",
     "25/40/50 MHz 68030 + PLCC 68882 FPU + VXL RAM-32 32-bit daughterboard (2 or 8 MB Fast RAM, AutoConfig 1010/68,69)."},
    {65, "wicher500i", "Wicher 500i / 500i Ex", "7-bit", 2017,
     "A500, A500+", "68000 Socket + 44-pin IDE", "MC68HC000 / MC68010 @ 12 - 50 MHz", "None",
     MiscProcCard::kCompatA500, 1, 0, 28, 50, 8, 8, false, true, false, 0u, 0u,
     "drivers/a500proc_wicher500i_install.adf", "manuals/a500proc_wicher500i_manual.txt",
     "manuals/Wicher500i-en.pdf", "drivers/Wicher-22.lha",
     "12-50 MHz 68HC000/68010 + 72-pin SIMM socket (1, 2, 4, or 8 MB Fast RAM) + A600-compatible 44-pin IDE + SPI."},
    {66, "wicher500i2c", "Wicher 500i Rev. 2c", "7-bit", 2018,
     "A500, A500+", "68000 Socket + 44-pin IDE + I2C", "MC68HC000 / MC68010 @ 7 - 50 MHz", "None",
     MiscProcCard::kCompatA500, 1, 0, 28, 50, 11, 16, false, true, false, 0u, 0u,
     "drivers/a500proc_wicher500i2c_install.adf", "manuals/a500proc_wicher500i2c_manual.txt",
     "manuals/Wicher500i_2c-en.pdf", "drivers/Wicher-29.lha",
     "7-50 MHz 68HC000/68010 + up to 12 MB Fast RAM (72-pin SIMM) + A600-compatible 44-pin IDE + I2C sensor bus."},
    {67, "wicher508i", "Wicher 508i", "7-bit", 2019,
     "A500, A500+", "68000 Socket + 44-pin IDE", "MC68HC000 / MC68010 @ 7 / 25 / 50 MHz", "None",
     MiscProcCard::kCompatA500, 1, 0, 50, 50, 11, 16, false, true, false, 0u, 0u,
     "drivers/a500proc_wicher508i_install.adf", "manuals/a500proc_wicher508i_manual.txt",
     "manuals/Wicher508i-en.pdf", "drivers/Wicher-29.lha",
     "7/25/50 MHz 68HC000/68010 + 11 MB usable Fast RAM (16 MB soldered SDRAM) + A600-compatible 44-pin IDE controller."},
    {68, "wicher520ec", "Wicher 520EC", "7-bit", 2021,
     "A500, A500+", "68000 Socket + 44-pin IDE", "MC68EC020 @ 25 / 33 MHz", "None",
     MiscProcCard::kCompatA500, 2, 0, 25, 33, 11, 16, false, true, false, 0u, 0u,
     "drivers/a500proc_wicher520ec_install.adf", "manuals/a500proc_wicher520ec_manual.txt",
     "manuals/Wicher520EC-pl.pdf", "drivers/Wicher-29.lha",
     "25/33 MHz 68EC020 + 11 MB usable Fast RAM (16 MB soldered SDRAM) + A600-compatible 44-pin IDE controller."},
    {69, "wicher520i", "Wicher 520i", "7-bit", 2022,
     "A500, A500+", "68000 Socket + 44-pin IDE", "MC68020 @ 20 / 25 / 33 MHz", "None",
     MiscProcCard::kCompatA500, 3, 0, 33, 33, 32, 32, false, true, false, 0u, 0u,
     "drivers/a500proc_wicher520i_install.adf", "manuals/a500proc_wicher520i_manual.txt",
     "manuals/Wicher520i-pl.pdf", "drivers/Wicher-29.lha",
     "20/25/33 MHz full 32-bit MC68020 + 32 MB soldered SDRAM Fast RAM + A600-compatible 44-pin IDE controller."},
    {70, "wicherek14", "Wicherek 14 PLCC", "7-bit", 2016,
     "A500, A500+, A2000", "68000 Socket", "MC68HC000 / MC68010 @ 7.14 / 14.28 MHz", "None",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 1, 0, 14, 14, 0, 0, false, false, false, 0u, 0u,
     "drivers/a500proc_wicherek14_install.adf", "manuals/a500proc_wicherek14_manual.txt",
     "manuals/Wicherek14PLCC.pdf", "",
     "Compact PLCC68 68HC000 / 68010 7.14 / 14.28 MHz CPU socket accelerator for A500, A500+, and A2000."},
    // ========================================================================
    // All 31 Dedicated Amiga 2000 / Amiga 1500 CPU Slot & Processor Expansions
    // (https://amiga.resource.cx/dir/a2000proc — 51 total A2000/A1500 cards)
    // ========================================================================
    {71, "a2620", "A2620", "Commodore", 1988,
     "A1500, A2000, A2500", "A2000 86-pin CPU Slot", "MC68020 @ 14 MHz + MC68851 MMU", "MC68881 / MC68882 @ 14 - 25 MHz",
     MiscProcCard::kCompatA2000, 3, 2, 14, 25, 2, 4, false, false, false, 514u, 80u,
     "drivers/a2000proc_a2620_install.adf", "manuals/a2000proc_a2620_manual.txt",
     "manuals/A2620_A2630_Addendum.pdf", "drivers/A2620_A2630_ROM_v07.zip",
     "Commodore A2620 14 MHz 68020 + 68851 PMMU + 68881/68882 FPU + 2 or 4 MB 32-bit ZIP Fast RAM (AutoConfig 514/80)."},
    {72, "a2630", "A2630", "Commodore", 1989,
     "A1500, A2000, A2500", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 25 MHz", "MC68882 @ 25 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 25, 50, 4, 64, false, false, false, 514u, 81u,
     "drivers/a2000proc_a2630_install.adf", "manuals/a2000proc_a2630_manual.txt",
     "manuals/A2630.pdf", "drivers/A2620_A2630_ROM_v07.zip",
     "Commodore A2630 25 MHz 68030 + 68882 FPU + 2 or 4 MB 32-bit ZIP RAM (expandable to 64/112 MB via Access 32 / DKB 2632, AutoConfig 514/81)."},
    {73, "a3001", "A3001 (Impact A2000-030 Series I)", "Great Valley Products (GVP)", 1989,
     "A1500, A2000", "A2000 86-pin CPU Slot + IDE HD", "MC68030 (MMU) @ 16 / 25 / 28 / 33 / 50 MHz", "MC68882 @ 16 - 50 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 28, 50, 8, 16, false, true, false, 2017u, 8u,
     "drivers/a2000proc_a3001_install.adf", "manuals/a2000proc_a3001_manual.txt",
     "", "drivers/A3001.dms",
     "GVP Impact A2000-030 (A3001 Series I) with 68030 + 68882 + 4/8 MB 68030-RAM8 daughterboard + onboard AT/IDE interface (2017/8,9,13)."},
    {74, "a3001mk2", "A3001 Series II (Impact A2000-030)", "Great Valley Products (GVP)", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot + IDE HD", "MC68030 (MMU) @ 33 / 50 MHz", "MC68882 @ 33 / 50 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 50, 50, 16, 32, false, true, false, 2017u, 8u,
     "drivers/a2000proc_a3001mk2_install.adf", "manuals/a2000proc_a3001mk2_manual.txt",
     "", "drivers/A3001.dms",
     "GVP A3001 Series II with 33/50 MHz 68030 + 68882 + 68030-RAM32 daughterboard (up to 20/32 MB 60ns GVP SIMM) + IDE controller."},
    {75, "animate3", "Animate Turbo-Board III", "Harms Computertechnik", 1989,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68020 @ 14 / 16 MHz", "MC68881 / MC68882 @ 14 - 33 MHz",
     MiscProcCard::kCompatA2000, 3, 2, 16, 25, 1, 1, false, false, false, 0u, 0u,
     "drivers/a2000proc_animate3_install.adf", "manuals/a2000proc_animate3_manual.txt",
     "manuals/Animate_Turboboard.pdf", "",
     "14/16 MHz PGA 68020 + PGA FPU up to 33 MHz + up to 1 MB 32-bit Static RAM in the A2000 CPU slot."},
    {76, "apollo2030", "Apollo 2030 Turbo", "ACT Elektronik", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot + SCSI-2", "MC68030 (MMU) @ 25 / 28 / 50 MHz", "MC68882 @ 25 / 28 / 50 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 50, 50, 32, 64, false, false, false, 8738u, 35u,
     "drivers/a2000proc_apollo2030_install.adf", "manuals/a2000proc_apollo2030_manual.txt",
     "manuals/Apollo2030.pdf", "drivers/apollo.2030hdinstall.DMS",
     "25/28/50 MHz 68030 + 68882 FPU + two 72-pin SIMM sockets up to 64 MB burst Fast RAM + onboard SCSI-2 controller (AutoConfig 8738/35)."},
    {77, "b5000combo", "B5000 Combo", "Solid State Leisure", 1992,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 25 / 40 MHz", "MC68882 @ 25 - 50 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 40, 40, 16, 32, false, false, false, 0u, 0u,
     "drivers/a2000proc_b5000combo_install.adf", "manuals/a2000proc_b5000combo_manual.txt",
     "", "drivers/A5000-40.dms",
     "25 MHz 68030 or 40 MHz 68EC030 + 68882 FPU + eight 30-pin SIMM sockets (4, 8, 16, or 32 MB burst 32-bit RAM) + Hardware MapROM."},
    {78, "blizzard2060", "Blizzard 2040 ERC & 2060", "Phase 5 Digital Products", 1996,
     "A1500, A2000", "A2000 86-pin CPU Slot + Fast SCSI-2 DMA", "MC68060 (MMU/FPU) @ 50 MHz / MC68040 @ 40 MHz", "Internal 68060 / 68040 FPU",
     MiscProcCard::kCompatA2000, 7, 4, 50, 50, 64, 128, false, false, false, 8512u, 24u,
     "drivers/a2000proc_blizzard2060_install.adf", "manuals/a2000proc_blizzard2060_manual.txt",
     "manuals/Blizzard2060.pdf", "drivers/P5-SCSI-Tools-24.dms",
     "50 MHz MC68060 (or 40 MHz MC68040) + four 72-pin SIMM sockets up to 128 MB 32-bit Fast RAM + MapROM + 10 MB/s Fast SCSI-2 DMA (8512/24)."},
    {79, "combo", "Impact A2000-030 Combo", "Great Valley Products (GVP)", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot + SCSI-2 DMA", "MC68030 (MMU) @ 22 / 33 MHz", "MC68882 @ 22 / 33 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 33, 33, 16, 16, false, false, false, 2017u, 11u,
     "drivers/a2000proc_combo_install.adf", "manuals/a2000proc_combo_manual.txt",
     "", "drivers/GForce2030.dms",
     "22/33 MHz 68030 + 68882 FPU + up to 16 MB 64-pin GVP SIMM 32-bit Fast RAM + Impact Series II DMA SCSI-2 controller (AutoConfig 2017/11)."},
    {80, "fusion40", "Fusion Forty", "RCS Management", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68040 (MMU/FPU) @ 25 / 28 / 35 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA2000, 6, 3, 35, 35, 32, 128, false, false, false, 0u, 0u,
     "drivers/a2000proc_fusion40_install.adf", "manuals/a2000proc_fusion40_manual.txt",
     "", "drivers/FusionForty-30-150.dms",
     "25/28/35 MHz Motorola MC68040 + eight 30-pin SIMM sockets for up to 32 / 128 MB 32-bit Fast RAM + Hardware Kickstart remapping."},
    {81, "gforce2030", "G-Force 030 (Impact A2000-030 Combo Series II)", "Great Valley Products (GVP)", 1992,
     "A1500, A2000", "A2000 86-pin CPU Slot + Fast SCSI-2 DMA", "MC68030 (MMU) @ 25 / 40 / 50 MHz", "MC68882 @ 25 / 40 / 50 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 50, 50, 16, 16, false, false, false, 2017u, 11u,
     "drivers/a2000proc_gforce2030_install.adf", "manuals/a2000proc_gforce2030_manual.txt",
     "", "drivers/GForce2030.dms",
     "25/40/50 MHz PGA 68030 + 68882 FPU + up to 16 MB 64-pin GVP SIMM 32-bit Fast RAM + Series II DMA SCSI-2 controller (AutoConfig 2017/11)."},
    {82, "gforce2040", "G-Force 040 (A2000)", "Great Valley Products (GVP)", 1992,
     "A1500, A2000", "A2000 86-pin CPU Slot + SCSI-2 DMA", "MC68040 (MMU/FPU) @ 33 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA2000, 6, 3, 33, 40, 32, 64, false, false, false, 2017u, 11u,
     "drivers/a2000proc_gforce2040_install.adf", "manuals/a2000proc_gforce2040_manual.txt",
     "", "drivers/GForce2040-140.dms",
     "33 MHz Motorola MC68040 + four 64-pin GVP SIMM sockets up to 64 MB burst 32-bit Fast RAM + Series II DMA SCSI-2 + AT port (2017/11)."},
    {83, "golem2030", "Golem 030 Turbo (A2000)", "Kupke", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 14 MHz", "MC68882 @ 14 - 50 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 14, 50, 8, 16, false, false, false, 2073u, 4u,
     "drivers/a2000proc_golem2030_install.adf", "manuals/a2000proc_golem2030_manual.txt",
     "manuals/Golem030Turbo.pdf", "",
     "Synchronous 14 MHz PGA 68030 + asynchronous PGA 68882 FPU up to 50 MHz + up to 16 MB DIP Fast RAM (AutoConfig 2073/4)."},
    {84, "golemturbo", "Golem Turbo-Board II", "Kupke", 1992,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 16 - 50 MHz", "MC68882 @ 16 - 50 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 50, 50, 16, 32, false, false, false, 2073u, 4u,
     "drivers/a2000proc_golemturbo_install.adf", "manuals/a2000proc_golemturbo_manual.txt",
     "manuals/Golem030Turbo.pdf", "",
     "16-50 MHz PLCC 68030 + PLCC 68882 FPU + 48 ZIP sockets for up to 24 / 32 MB Fast RAM (AutoConfig 2073/4)."},
    {85, "hurricane2000", "Hurricane 2000", "Ronin Research / IMtronics", 1988,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68020 @ 14 / 28 MHz", "MC68881 / MC68882 @ 16 - 33 MHz",
     MiscProcCard::kCompatA2000, 3, 2, 28, 28, 8, 16, false, false, false, 0u, 0u,
     "drivers/a2000proc_hurricane2000_install.adf", "manuals/a2000proc_hurricane2000_manual.txt",
     "manuals/Hurricane2800Mk2.pdf", "drivers/Hurricane.lha",
     "14/28 MHz PGA 68020 + asynchronous PGA FPU + H2-Memory daughterboard up to 16 MB 70ns 32-bit DIP Fast RAM."},
    {86, "hurricane2800", "Hurricane 2800 & Mk2", "Ronin Research / IMtronics", 1989,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 28 / 36 / 50 MHz", "MC68882 @ 16 / 25 / 33 / 40 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 50, 50, 16, 16, false, false, false, 1028u, 57u,
     "drivers/a2000proc_hurricane2800_install.adf", "manuals/a2000proc_hurricane2800_manual.txt",
     "manuals/Hurricane2800Mk2.pdf", "drivers/Hurricane.lha",
     "28/36/50 MHz PGA 68030 + asynchronous PGA 68882 FPU + up to 16 MB 32-bit Fast RAM (AutoConfig 1028/57 & 4136/57)."},
    {87, "mach2", "Mach 2 (A2000 CPU Slot)", "Roßmöller Handshake", 1990,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68000 @ 14 MHz", "MC68881 @ 14 - 25 MHz",
     MiscProcCard::kCompatA2000, 0, 1, 14, 14, 0, 0, false, false, false, 0u, 0u,
     "drivers/a2000proc_mach2_install.adf", "manuals/a2000proc_mach2_manual.txt",
     "manuals/Mach2.pdf", "drivers/Evolution-FPU.dms",
     "14 MHz 68000 accelerator with 16 KB Cache RAM and optional 68881 math coprocessor for the A2000 86-pin CPU slot."},
    {88, "magnum2040", "40/4 Magnum", "Computer System Associates (CSA)", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot + Fast SCSI-2", "MC68040 (MMU/FPU) @ 25 / 33 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA2000, 6, 3, 33, 33, 32, 64, false, false, false, 1058u, 17u,
     "drivers/a2000proc_magnum2040_install.adf", "manuals/a2000proc_magnum2040_manual.txt",
     "manuals/40_4_Magnum.pdf", "drivers/40_4_Magnum.dms",
     "25/33 MHz MC68040 + 1 MB burstable SRAM + four 72-pin SIMM sockets up to 64 MB 32-bit Fast RAM + Fast SCSI-2 (AutoConfig 1058/17)."},
    {89, "overthetop", "Over The Top", "Hardital", 1992,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68040 (MMU/FPU) @ 25 / 30 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA2000, 6, 3, 30, 30, 32, 32, false, false, false, 0u, 0u,
     "drivers/a2000proc_overthetop_install.adf", "manuals/a2000proc_overthetop_manual.txt",
     "manuals/OverTheTop.pdf", "drivers/OverTheTop.dms",
     "25/30 MHz MC68040 + eight 30-pin SIMM sockets up to 32 MB 32-bit Fast RAM + automatic DEVS: Kickstart image booting."},
    {90, "pamc2000", "Processor Accelerator (PAMC-2000)", "Creative Microsystems (CMI)", 1988,
     "A1500, A2000", "68000 Socket", "MC68000 @ 14.3 MHz", "MC68881 @ 16 MHz",
     MiscProcCard::kCompatA2000, 0, 1, 14, 16, 0, 0, false, false, false, 0u, 0u,
     "drivers/a2000proc_pamc2000_install.adf", "manuals/a2000proc_pamc2000_manual.txt",
     "", "drivers/CMI_PA-96.dms",
     "Software/jumper switchable 7 / 14.3 MHz 68000 accelerator + 16 MHz PGA 68881 FPU + Fast ROM mode for A2000."},
    {91, "professional2030", "Professional 030 Standard & Plus (A2000)", "Harms Computertechnik", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 14.3 / 28 MHz", "MC68882 @ 28 - 60 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 28, 50, 8, 8, false, false, false, 2560u, 16u,
     "drivers/a2000proc_professional2030_install.adf", "manuals/a2000proc_professional2030_manual.txt",
     "manuals/Professional3000.pdf", "drivers/Professional3000.dms",
     "14.3/28 MHz PGA 68030 + up to 60 MHz PGA 68882 FPU + 1, 2, 4, or 8 MB 32-bit ZIP Fast RAM (AutoConfig 2560/16)."},
    {92, "professional3000", "Professional 3000 & 3500", "Harms Computertechnik", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 14.3 - 40 MHz", "MC68882 @ 25 - 60 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 40, 40, 16, 16, false, false, false, 2560u, 208u,
     "drivers/a2000proc_professional3000_install.adf", "manuals/a2000proc_professional3000_manual.txt",
     "manuals/Professional3000.pdf", "drivers/Professional3000.dms",
     "Up to 40 MHz PGA 68030 + up to 60 MHz PGA 68882 FPU + 32 ZIP sockets for up to 16 MB 32-bit Fast RAM (AutoConfig 2560/208)."},
    {93, "professionalpack", "Professional Pack 030 (for A2620)", "Harms Computertechnik", 1991,
     "A1500, A2000, A2500", "A2620 CPU Upgrade Socket", "MC68030 (MMU) @ 28.5 MHz", "MC68882 @ 28 - 50 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 28, 50, 4, 4, false, false, false, 514u, 80u,
     "drivers/a2000proc_professionalpack_install.adf", "manuals/a2000proc_professionalpack_manual.txt",
     "manuals/Professional3000.pdf", "drivers/Professional3000.dms",
     "Upgrades Commodore A2620 to 28.5 MHz MC68030 + up to 50 MHz MC68882 FPU with Harms Professional 3500 boot ROMs."},
    {94, "progressive2040", "Progressive 2000/040", "Progressive Peripherals & Software (PP&S)", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68040 (MMU/FPU) @ 28 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA2000, 6, 3, 28, 33, 32, 32, false, false, false, 2026u, 105u,
     "drivers/a2000proc_progressive2040_install.adf", "manuals/a2000proc_progressive2040_manual.txt",
     "manuals/Progressive040_2000.pdf", "drivers/PPS_040-24.dms",
     "Asynchronous 28 MHz Motorola MC68040 + eight 30-pin SIMM sockets for 4, 8, 16, or 32 MB 32-bit Fast RAM (AutoConfig 2026/105)."},
    {95, "rocketlauncher", "Rocket Launcher (for A2630)", "Computer System Associates (CSA)", 1992,
     "A1500, A2000, A2500", "A2630 CPU Upgrade Socket", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 50, 50, 32, 64, false, false, false, 514u, 81u,
     "drivers/a2000proc_rocketlauncher_install.adf", "manuals/a2000proc_rocketlauncher_manual.txt",
     "manuals/A2630.pdf", "drivers/A2620_A2630_ROM_v07.zip",
     "50 MHz PGA 68030 + 50 MHz PGA 68882 upgrade daughterboard for the Commodore A2630 + Access 32 / DKB 2632 Fast RAM."},
    {96, "superbigbang", "Super Big Bang", "Hardital", 1991,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 50, 50, 8, 8, false, false, false, 2080u, 1u,
     "drivers/a2000proc_superbigbang_install.adf", "manuals/a2000proc_superbigbang_manual.txt",
     "manuals/SuperBigBang-1.pdf", "drivers/BigBang.dms",
     "50 MHz PGA 68030 + 50 MHz PGA 68882 FPU + 2, 4, or 8 MB ZIP Fast RAM for the A2000 CPU slot (AutoConfig 2080/1)."},
    {97, "tekmagic2060", "TekMagic 2040 & 2060 (Ultrasound)", "GVP-M", 1996,
     "A1500, A2000", "A2000 86-pin CPU Slot + Fast SCSI-2 DMA", "MC68060 (MMU/FPU) @ 50 MHz / MC68040 @ 40 MHz", "Internal 68060 / 68040 FPU",
     MiscProcCard::kCompatA2000, 7, 4, 50, 50, 64, 128, false, false, false, 2017u, 22u,
     "drivers/a2000proc_tekmagic2060_install.adf", "manuals/a2000proc_tekmagic2060_manual.txt",
     "manuals/TekMagic.pdf", "drivers/TekMagic.dms",
     "50 MHz MC68060 (or 33/40 MHz MC68040) + four 72-pin & four 64-pin SIMM sockets up to 128 MB Fast RAM + Fast SCSI-2 DMA (2017/22)."},
    {98, "turboamiga", "Turbo Amiga CPU (CSA 00992)", "Computer System Associates (CSA)", 1986,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68020 @ 14.3 MHz", "MC68881 @ 14.3 - 25 MHz",
     MiscProcCard::kCompatA2000, 3, 1, 14, 25, 2, 4, false, false, false, 0u, 0u,
     "drivers/a2000proc_turboamiga_install.adf", "manuals/a2000proc_turboamiga_manual.txt",
     "manuals/TurboAmigaCPU.pdf", "",
     "Synchronous 14.3 MHz PGA 68020 + 14.3/25 MHz PGA 68881 FPU + CSA 32-bit Static RAM for the A2000 CPU slot."},
    {99, "vector2030", "Vector 030", "Interactive Video Systems (IVS)", 1993,
     "A1500, A2000", "A2000 86-pin CPU Slot", "MC68EC030 / 68030 @ 25 MHz", "MC68882 @ 25 - 50 MHz",
     MiscProcCard::kCompatA2000, 4, 2, 25, 50, 16, 32, false, false, false, 2112u, 242u,
     "drivers/a2000proc_vector2030_install.adf", "manuals/a2000proc_vector2030_manual.txt",
     "", "drivers/ivsvector.DMS",
     "25 MHz 68EC030/030 + up to 50 MHz 68882 FPU + eight 30-pin SIMM sockets for 4, 8, 16, or 32 MB Fast RAM (AutoConfig 2112/242)."},
    {100, "wildfire", "WildFire 060", "DKB", 1996,
     "A1500, A2000", "A2000 86-pin CPU Slot + Fast SCSI-2 DMA", "MC68060 (MMU/FPU) @ 50 MHz", "Internal 68060 FPU",
     MiscProcCard::kCompatA2000, 7, 4, 50, 50, 64, 128, false, false, false, 2012u, 23u,
     "drivers/a2000proc_wildfire_install.adf", "manuals/a2000proc_wildfire_manual.txt",
     "manuals/Wildfire.pdf", "drivers/WildFire.dms",
     "50 MHz MC68060 + four 72-pin SIMM sockets up to 128 MB 64-bit interleaved Fast RAM + 10 MB/s Fast SCSI-2 DMA (AutoConfig 2012/23)."},
    {101, "zeus2040", "Zeus 040", "Progressive Peripherals & Software (PP&S)", 1992,
     "A1500, A2000", "A2000 86-pin CPU Slot + NCR 53C710 Fast SCSI-2", "MC68040 (MMU/FPU) @ 28 / 33 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA2000, 6, 3, 33, 33, 32, 64, false, false, false, 2026u, 150u,
     "drivers/a2000proc_zeus2040_install.adf", "manuals/a2000proc_zeus2040_manual.txt",
     "manuals/Zeus040.pdf", "drivers/PPS_040-24.dms",
     "28/33 MHz MC68040 + sixteen 30-pin SIMM sockets up to 64 MB 32-bit Fast RAM + NCR 53C710 Fast SCSI-2 (AutoConfig 2026/150)."},
    // ========================================================================
    // All 57 Amiga 1200 / 1200HD Trapdoor Processor Expansions
    // (https://amiga.resource.cx/dir/a1200proc)
    // ========================================================================
    {102, "1200xl", "A1200xl", "ACL Distribution", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 40 / 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 64, false, true, true, 0u, 0u,
     "drivers/a1200proc_1200xl_install.adf", "manuals/a1200proc_1200xl_manual.txt",
     "", "",
     "50 MHz PGA 68030 + 40/50 MHz PGA 68882 FPU + two 72-pin SIMM sockets up to 64 MB EDO RAM + optional SCSI-2/EIDE + RTC."},
    {103, "12gauge", "Twelve Gauge (Derringer 1250)", "Computer System Associates (CSA)", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68EC030 @ 40 MHz / MC68030 @ 33 / 50 MHz", "MC68882 @ 33 / 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 32, false, false, true, 1058u, 21u,
     "drivers/a1200proc_12gauge_install.adf", "manuals/a1200proc_12gauge_manual.txt",
     "", "drivers/Twelve_Gauge_U62.bin",
     "33/50 MHz 68030 + 68882 FPU + 72-pin SIMM up to 32 MB burst Fast RAM + NCR 53C80 SCSI (csascsi.device, AutoConfig 1058/21)."},
    {104, "aca1220", "ACA1220", "Individual Computers", 2012,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68020 @ 16.7 / 20 / 25 / 33 MHz", "None",
     MiscProcCard::kCompatA1200, 3, 0, 25, 33, 128, 128, false, false, true, 4626u, 18u,
     "drivers/a1200proc_aca1220_install.adf", "manuals/a1200proc_aca1220_manual.txt",
     "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "16.7-33 MHz PGA 68020 + 128 MB soldered SDRAM (1 MB at $C00000 + 1 MB FastROM + PCMCIA-friendly AutoConfig) + Clockport."},
    {105, "aca1221", "ACA1221", "Individual Computers", 2015,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68020 @ 17 / 21 / 28 / 42 MHz", "None",
     MiscProcCard::kCompatA1200, 3, 0, 28, 42, 64, 64, false, false, true, 4626u, 21u,
     "drivers/a1200proc_aca1221_install.adf", "manuals/a1200proc_aca1221_manual.txt",
     "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "Up to 42.5 MHz 68020 + 64 MB SDRAM + MapROM + 2x Clockports + PCMCIA-friendly design."},
    {106, "aca1221ec", "ACA1221ec", "Individual Computers", 2016,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 17 / 21 / 28 / 42 MHz", "None",
     MiscProcCard::kCompatA1200, 2, 0, 28, 42, 16, 16, false, false, true, 4626u, 21u,
     "drivers/a1200proc_aca1221ec_install.adf", "manuals/a1200proc_aca1221ec_manual.txt",
     "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "17-42 MHz 68EC020 + 16 MB SDRAM (9 MB usable Fast RAM + 2 MB MapROM + $C00000 Ranger RAM), PCMCIA-friendly."},
    {107, "aca1221lc", "ACA1221lc", "Individual Computers", 2020,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68020 @ 14 / 20 / 26.7 / 40 MHz", "None",
     MiscProcCard::kCompatA1200, 3, 0, 26, 40, 11, 16, false, false, true, 4626u, 21u,
     "drivers/a1200proc_aca1221lc_install.adf", "manuals/a1200proc_aca1221lc_manual.txt",
     "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "14-40 MHz full 32-bit 68020 + 11.2 MB usable Fast RAM + IDE speeder + PCMCIA-friendly."},
    {108, "aca1230", "ACA1230", "Individual Computers", 2010,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC030 @ 28 MHz / MC68030 @ 42 / 56 MHz", "None",
     MiscProcCard::kCompatA1200, 4, 0, 56, 56, 64, 64, false, false, true, 4626u, 30u,
     "drivers/a1200proc_aca1230_install.adf", "manuals/a1200proc_aca1230_manual.txt",
     "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "28/42/56 MHz PGA 68030 (MMU) + 64 MB fast burst SDRAM + MapROM + PCMCIA-friendly."},
    {109, "aca1231", "ACA1231", "Individual Computers", 2011,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 25 / 42 MHz", "None",
     MiscProcCard::kCompatA1200, 4, 0, 42, 42, 64, 64, false, false, true, 4626u, 31u,
     "drivers/a1200proc_aca1231_install.adf", "manuals/a1200proc_aca1231_manual.txt",
     "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "42 MHz QFP 68030 (MMU) + 64 MB 83 MHz SDRAM (1 MB at $C00000 + 1 MB FastROM) + Clockport + RTC."},
    {110, "aca1232", "ACA1232", "Individual Computers", 2012,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 20 / 25 / 33 / 40 / 50 MHz", "None",
     MiscProcCard::kCompatA1200, 4, 0, 40, 50, 128, 128, false, false, true, 4626u, 32u,
     "drivers/a1200proc_aca1232_install.adf", "manuals/a1200proc_aca1232_manual.txt",
     "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "20-50 MHz PGA 68030 (MMU) + 128 MB soldered SDRAM + MapROM + Clockport + PCMCIA-friendly."},
    {111, "aca1233", "ACA1233", "Individual Computers", 2014,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 40 / 55 MHz", "MC68882 @ 40 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 40, 55, 128, 128, false, false, true, 4626u, 33u,
     "drivers/a1200proc_aca1233_install.adf", "manuals/a1200proc_aca1233_manual.txt",
     "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "40/55 MHz PGA 68030 (MMU) + optional 68881/68882 FPU + 128 MB 80 MHz SDRAM + MapROM + PCMCIA-friendly."},
    {112, "aca1233n", "ACA1233n", "Individual Computers", 2016,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 26 / 40 / 55 MHz", "MC68882 @ 40 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 40, 55, 128, 128, false, false, true, 4626u, 33u,
     "drivers/a1200proc_aca1233n_install.adf", "manuals/a1200proc_aca1233n_manual.txt",
     "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "26-55 MHz 68030 (MMU) + FPU socket + 128 MB zero-wait-state SDRAM + 8 MB Flash + Auto-MapROM."},
    {113, "aca1234", "ACA1234", "Individual Computers", 2021,
     "A1200, A1200HD", "A1200 Trapdoor Slot + CF IDE", "MC68030 (MMU) @ 25 / 33 / 40 / 50 MHz", "MC68882 @ 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 128, 128, false, true, true, 4626u, 34u,
     "drivers/a1200proc_aca1234_install.adf", "manuals/a1200proc_aca1234_manual.txt",
     "manuals/ACA1232_manual_E.pdf", "drivers/ACAtune.lha",
     "25-50 MHz 68030 (MMU) + FPU socket + 128 MB SDRAM + integrated bootable CompactFlash IDE slot + High-Speed Clockport."},
    {114, "aca1260", "ACA1260", "Individual Computers", 2024,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68060 (MMU/FPU) @ 50 / 75 / 100 MHz", "Internal 68060 FPU",
     MiscProcCard::kCompatA1200, 7, 4, 50, 100, 128, 128, false, false, true, 4626u, 30u,
     "drivers/a1200proc_aca1260_install.adf", "manuals/a1200proc_aca1260_manual.txt",
     "", "drivers/ACAtune.lha",
     "MC68060 @ 50-100 MHz + 128/256 MB DDR RAM + IDE speeder + PCMCIA-friendly (AutoConfig 4626/30,31)."},
    {115, "amijoe", "AmiJoe 1200 (PowerPC G3)", "Met@box", 2000,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "PowerPC 750 (G3) @ 250 / 333 / 400 MHz + 68040", "Internal PowerPC / 68040 FPU",
     MiscProcCard::kCompatA1200, 6, 3, 50, 50, 64, 128, false, false, true, 0u, 0u,
     "drivers/a1200proc_amijoe_install.adf", "manuals/a1200proc_amijoe_manual.txt",
     "", "",
     "PowerPC 750 (G3) @ 250/300/333/400 MHz with 512/1024 KB L2 cache + 144-pin SO-DIMM SDRAM + battery-backed RTC."},
    {116, "apollo1220", "Apollo 1220 Turbo", "ACT Elektronik", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68020 @ 28 MHz", "MC68882 @ 28 MHz",
     MiscProcCard::kCompatA1200, 3, 2, 28, 28, 4, 4, false, false, true, 8704u, 0u,
     "drivers/a1200proc_apollo1220_install.adf", "manuals/a1200proc_apollo1220_manual.txt",
     "", "",
     "28 MHz PGA 68020 + 28 MHz PLCC/PGA 68882 FPU + 1 or 4 MB 72-pin SIMM (PCMCIA-friendly) + RTC (AutoConfig 8704/0)."},
    {117, "apollo1230", "Apollo 1230", "ACT Elektronik", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68030 (MMU) @ 28 / 50 MHz", "MC68882 @ 28 / 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 64, false, false, true, 8738u, 35u,
     "drivers/a1200proc_apollo1230_install.adf", "manuals/a1200proc_apollo1230_manual.txt",
     "manuals/Elsat_Apollo1240_1260.pdf", "",
     "28/50 MHz PGA 68030 + 68882 FPU + two 72-pin SIMM sockets up to 64 MB burst RAM + onboard SCSI-2 + RTC (AutoConfig 8738/35)."},
    {118, "apollo1230lc", "Apollo 1230 Turbo LC", "ACT Elektronik / Elbox", 1996,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 25 / 33 / 50 MHz", "MC68882 @ 25 / 33 / 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 8, 8, true, false, true, 2206u, 9u,
     "drivers/a1200proc_apollo1230lc_install.adf", "manuals/a1200proc_apollo1230lc_manual.txt",
     "", "",
     "25/33/50 MHz PGA 68030 + 68882 FPU + 4 or 8 MB 72-pin SIMM + RTC (AutoConfig 2206/9; 8 MB conflicts with PCMCIA)."},
    {119, "apollo1230mk1", "Apollo 1230 Turbo Mk1 (Emaginator 1230)", "ACT Elektronik", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68EC030 / 68030 @ 50 MHz", "MC68882 @ 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 64, false, false, true, 8738u, 35u,
     "drivers/a1200proc_apollo1230mk1_install.adf", "manuals/a1200proc_apollo1230mk1_manual.txt",
     "manuals/Elsat_Apollo1240_1260.pdf", "",
     "50 MHz QFP 68EC030 + 50 MHz PLCC 68882 FPU + two 72-pin SIMM sockets up to 64 MB Fast RAM + Apollo SCSI-2 + RTC."},
    {120, "apollo1230mk2", "Apollo 1230 Turbo Mk2", "ACT Elektronik", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68030 (MMU) @ 40 / 50 MHz", "MC68882 @ 40 / 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 64, false, false, true, 8738u, 35u,
     "drivers/a1200proc_apollo1230mk2_install.adf", "manuals/a1200proc_apollo1230mk2_manual.txt",
     "manuals/Elsat_Apollo1240_1260.pdf", "",
     "40/50 MHz PGA 68030 + 68882 FPU + two 72-pin SIMM sockets up to 64 MB FPM/EDO RAM + optional Apollo SCSI-2 + RTC (8738/35)."},
    {121, "apollo1230mk3", "Apollo 1230 Turbo Mk3 (Winner 1230)", "Elbox / ACT Elektronik", 1999,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 40 MHz", "MC68882 @ 40 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 40, 40, 32, 32, false, false, true, 2206u, 9u,
     "drivers/a1200proc_apollo1230mk3_install.adf", "manuals/a1200proc_apollo1230mk3_manual.txt",
     "", "",
     "40 MHz QFP 68030 + 40 MHz PLCC 68882 FPU + one 72-pin SIMM socket up to 32 MB Fast RAM + RTC (AutoConfig 2206/9)."},
    {122, "apollo1240", "Apollo 1240 Turbo", "ACT Elektronik", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68040 (MMU/FPU) @ 30 / 40 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA1200, 6, 3, 40, 40, 32, 64, false, false, true, 8738u, 35u,
     "drivers/a1200proc_apollo1240_install.adf", "manuals/a1200proc_apollo1240_manual.txt",
     "manuals/Elsat_Apollo1240_1260.pdf", "drivers/apollo060.DMS",
     "30/40 MHz QFP MC68040 + up to 64 MB 72-pin SIMM Fast RAM + optional Apollo SCSI-2 + battery-backed RTC (AutoConfig 8738/35)."},
    {123, "apollo1260", "Apollo 1240 & 1260 (Winner 1240)", "ACT Elektronik", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68060 (MMU/FPU) @ 50 / 66 / 75 MHz", "Internal 68060 FPU",
     MiscProcCard::kCompatA1200, 7, 4, 50, 75, 32, 64, false, false, true, 8738u, 35u,
     "drivers/a1200proc_apollo1260_install.adf", "manuals/a1200proc_apollo1260_manual.txt",
     "manuals/Elsat_Apollo1240_1260.pdf", "drivers/apollo060.DMS",
     "50/66/75 MHz PGA MC68060 (or 25-40 MHz MC68040) + up to 64 MB FPM/EDO SIMM + optional Apollo SCSI-2 + RTC (AutoConfig 8738/35)."},
    {124, "blizzard1220", "Blizzard 1220 / 4", "Phase 5 Digital Products", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 28 MHz", "MC68881 / MC68882 @ 14 - 40 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 28, 28, 4, 8, false, false, true, 8512u, 6u,
     "drivers/a1200proc_blizzard1220_install.adf", "manuals/a1200proc_blizzard1220_manual.txt",
     "", "",
     "28 MHz QFP 68EC020 + optional PLCC 68881/68882 FPU + 4 MB onboard RAM (expandable to 8 MB with Add-4 Board) + RTC (8512/6,12)."},
    {125, "blizzard1230mk1", "Blizzard 1230 Mk I", "Phase 5 Digital Products", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Fast SCSI-2", "MC68EC030 @ 40 MHz", "MC68882 @ 40 / 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 40, 40, 32, 64, false, false, true, 8512u, 11u,
     "drivers/a1200proc_blizzard1230mk1_install.adf", "manuals/a1200proc_blizzard1230mk1_manual.txt",
     "manuals/Blizzard1230_jumpers.pdf", "drivers/P5-SCSI-Tools-24.dms",
     "40 MHz QFP 68EC030 + PLCC/PGA 68882 FPU + two 72-pin SIMM sockets up to 64 MB + Hardware MapROM + FAS216 Fast SCSI-2 + RTC (8512/11)."},
    {126, "blizzard1230mk2", "Blizzard 1230 Mk II", "Phase 5 Digital Products", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Fast SCSI-2", "MC68030 (MMU) @ 50 MHz / 68EC030 @ 40 MHz", "MC68882 @ 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 64, false, false, true, 8512u, 11u,
     "drivers/a1200proc_blizzard1230mk2_install.adf", "manuals/a1200proc_blizzard1230mk2_manual.txt",
     "manuals/Blizzard1230_jumpers.pdf", "drivers/P5-SCSI-Tools-24.dms",
     "50 MHz PGA 68030 + 50 MHz 68882 FPU + two 72-pin SIMM sockets up to 64 MB + Hardware MapROM + Fast SCSI-2 + RTC (8512/11,13)."},
    {127, "blizzard1230mk3", "Blizzard 1230 Mk III", "Phase 5 Digital Products", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Fast SCSI-2", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 25 / 33 / 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 32, false, false, true, 8512u, 13u,
     "drivers/a1200proc_blizzard1230mk3_install.adf", "manuals/a1200proc_blizzard1230mk3_manual.txt",
     "manuals/Blizzard1230IV.pdf", "drivers/P5-SCSI-Tools-24.dms",
     "50 MHz PGA 68030 + PGA 68882 FPU + 72-pin SIMM socket up to 32 MB + Hardware MapROM + Fast SCSI-2 + RTC (AutoConfig 8512/13)."},
    {128, "blizzard1230mk4", "Blizzard 1230 Mk IV", "Phase 5 Digital Products", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Blizzard SCSI Kit IV", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 64, 128, false, false, true, 8512u, 17u,
     "drivers/a1200proc_blizzard1230mk4_install.adf", "manuals/a1200proc_blizzard1230mk4_manual.txt",
     "manuals/Blizzard1230IV.pdf", "drivers/P5-SCSI-Tools-24.dms",
     "50 MHz PGA 68030 + 50 MHz PGA 68882 FPU + up to 128 MB SIMM (plus 128 MB on Blizzard SCSI Kit IV DMA controller) + MapROM + RTC (8512/17)."},
    {129, "blizzard1260", "Blizzard 1240 ERC & 1260", "Phase 5 Digital Products", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Blizzard SCSI Kit IV", "MC68060 (MMU/FPU) @ 50 MHz / MC68040 @ 40 MHz", "Internal 68060 / 68040 FPU",
     MiscProcCard::kCompatA1200, 7, 4, 50, 66, 64, 128, false, false, true, 8512u, 17u,
     "drivers/a1200proc_blizzard1260_install.adf", "manuals/a1200proc_blizzard1260_manual.txt",
     "manuals/Blizzard1240.pdf", "drivers/P5-SystemDisk-431.dms",
     "50 MHz MC68060 (or 40 MHz MC68040) + up to 128 MB SIMM + MapROM + Blizzard SCSI Kit IV 10 MB/s Fast SCSI-2 DMA + RTC (8512/17)."},
    {130, "blizzardppc", "Blizzard PPC / 603e & 603e+", "Phase 5 Digital Products", 1998,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Fast SCSI-2 + BVision PPC", "PowerPC 603e @ 160 / 200 / 240 MHz + MC68060 @ 50 MHz", "Internal 68060 + PowerPC FPU",
     MiscProcCard::kCompatA1200, 7, 4, 50, 66, 128, 256, false, false, true, 8512u, 110u,
     "drivers/a1200proc_blizzardppc_install.adf", "manuals/a1200proc_blizzardppc_manual.txt",
     "manuals/BlizzardPPC-de.pdf", "drivers/P5-SystemDisk-431.dms",
     "PowerPC 603e (160/200/240 MHz) + 68LC040/68040/68060 + two 72-pin SIMM sockets up to 256 MB + Fast SCSI-2 (blizzppc.device, 8512/110)."},
    {131, "cobra", "DKB Cobra", "DKB", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Ferret SCSI-2", "MC68030 (MMU) @ 28 / 33 / 40 MHz", "MC68882 @ 40 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 40, 40, 32, 128, false, false, true, 2012u, 18u,
     "drivers/a1200proc_cobra_install.adf", "manuals/a1200proc_cobra_manual.txt",
     "manuals/DKB_Cobra.pdf", "drivers/Ferret.dms",
     "28/33/40 MHz 68030 + PLCC 68882 FPU + one 72-pin SIMM socket up to 128 MB + optional Ferret QLogic FAS246 SCSI-2 + RTC (2012/18)."},
    {132, "derringer1250", "Derringer 1250", "Computer System Associates (CSA)", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 32, false, false, true, 1058u, 21u,
     "drivers/a1200proc_derringer1250_install.adf", "manuals/a1200proc_derringer1250_manual.txt",
     "", "drivers/Twelve_Gauge_U62.bin",
     "50 MHz version of the CSA Twelve Gauge with PGA 68030 + 68882 FPU + 32 MB burst SIMM + optional NCR 53C80 SCSI (1058/21)."},
    {133, "dkb1240", "DKB 1240 (Mongoose)", "DKB", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Ferret SCSI-2", "MC68030 (MMU) @ 28 / 40 / 50 MHz", "MC68882 @ 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 128, false, false, true, 2012u, 18u,
     "drivers/a1200proc_dkb1240_install.adf", "manuals/a1200proc_dkb1240_manual.txt",
     "manuals/DKB_Cobra.pdf", "drivers/Ferret.dms",
     "28/40/50 MHz PGA 68030 + PGA 68882 FPU + one 72-pin SIMM socket up to 128 MB + optional Ferret SCSI-2 + RTC (AutoConfig 2012/18)."},
    {134, "ematrix1230", "E-Matrix 1230 (Viper V)", "M-Tec", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Fast SCSI-2", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 128, false, false, true, 2192u, 33u,
     "drivers/a1200proc_ematrix1230_install.adf", "manuals/a1200proc_ematrix1230_manual.txt",
     "manuals/MTec1230.pdf", "drivers/E-Matrix_SCSI.dms",
     "50 MHz PGA 68030 + 50 MHz PGA 68882 FPU + up to 128 MB 50ns SIMM + NCR 53CF94 SCSI-2 (ematscsi.device) + RTC (2192/33,36)."},
    {135, "falcon", "Falcon 040", "MacroSystem", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68040 (MMU/FPU) @ 25 / 33 MHz / MC68060 @ 50 MHz", "Internal 68040 / 68060 FPU",
     MiscProcCard::kCompatA1200, 6, 3, 33, 50, 32, 128, false, false, true, 18260u, 253u,
     "drivers/a1200proc_falcon_install.adf", "manuals/a1200proc_falcon_manual.txt",
     "", "drivers/Falcon-11.dms",
     "25/33 MHz MC68040 (upgradeable to 50 MHz MC68060) + one 72-pin SIMM socket up to 128 MB + MapROM + optional SCSI-2 (18260/253)."},
    {136, "gvp1230mk1", "A1230 Turbo+ (Jaws)", "Great Valley Products (GVP)", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC030 @ 40 MHz", "MC68882 @ 40 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 40, 40, 16, 32, false, false, true, 2017u, 254u,
     "drivers/a1200proc_gvp1230mk1_install.adf", "manuals/a1200proc_gvp1230mk1_manual.txt",
     "", "drivers/A1230II.dms",
     "40 MHz PGA 68EC030 + 40 MHz PGA/PLCC 68882 FPU + two 64-pin GVP SIMM sockets up to 32 MB + RTC (AutoConfig 2017/254)."},
    {137, "gvp1230mk2", "A1230 Turbo+ II (Jaws II)", "Great Valley Products (GVP)", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot + A1291 SCSI-2 DMA", "MC68030 (MMU) @ 50 MHz / 68EC030 @ 40 MHz", "MC68882 @ 40 / 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 32, false, false, true, 2017u, 254u,
     "drivers/a1200proc_gvp1230mk2_install.adf", "manuals/a1200proc_gvp1230mk2_manual.txt",
     "", "drivers/A1230II.dms",
     "40/50 MHz PGA 68030 + 68882 FPU + two 64-pin GVP SIMM sockets up to 32 MB + DMA Peripheral Port for A1291 Stingray SCSI-2 + RTC."},
    {138, "magnum1230", "Magnum 1230", "Wizard Developments", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68030 (MMU) @ 40 / 50 MHz", "MC68882 @ 40 / 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 64, false, false, true, 2012u, 18u,
     "drivers/a1200proc_magnum1230_install.adf", "manuals/a1200proc_magnum1230_manual.txt",
     "manuals/DKB_Cobra.pdf", "drivers/Ferret.dms",
     "Wizard Developments UK edition of the DKB Cobra / Apollo 1230 Turbo Mk2 with 40/50 MHz 68030 + 68882 + up to 64 MB SIMM + RTC."},
    {139, "magnum1240", "Magnum 1240 & 1260", "Wizard Developments", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68060 (MMU/FPU) @ 50 MHz / MC68040 @ 40 MHz", "Internal 68060 / 68040 FPU",
     MiscProcCard::kCompatA1200, 7, 4, 50, 66, 32, 64, false, false, true, 8738u, 35u,
     "drivers/a1200proc_magnum1240_install.adf", "manuals/a1200proc_magnum1240_manual.txt",
     "manuals/Elsat_Apollo1240_1260.pdf", "drivers/apollo060.DMS",
     "Wizard Developments UK edition of the Apollo 1240 & 1260 with 40 MHz 68040 or 50 MHz 68060 + up to 64 MB SIMM + SCSI-2 + RTC."},
    {140, "mbx1230", "MBX 1230 XA / M1230 XA", "Microbotics / Paravision", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 33 / 50 MHz / 68EC030 @ 40 MHz", "MC68882 @ 33 - 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 128, false, false, true, 1010u, 69u,
     "drivers/a1200proc_mbx1230_install.adf", "manuals/a1200proc_mbx1230_manual.txt",
     "manuals/M1230XA.pdf", "drivers/M1230XA-12.dms",
     "33/40/50 MHz PGA 68030 + asynchronous PGA 68882 FPU + one 72-pin SIMM socket up to 128 MB + EEPROM wait-state config + RTC."},
    {141, "memorymaster1230", "Memory Master 1230", "BSC", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 14.3 MHz", "MC68881 / MC68882 @ 14.3 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 14, 25, 16, 64, false, false, true, 2092u, 18u,
     "drivers/a1200proc_memorymaster1230_install.adf", "manuals/a1200proc_memorymaster1230_manual.txt",
     "", "",
     "Synchronous 14.3 MHz PGA 68030 + PLCC 68881/68882 FPU + two 72-pin SIMM sockets + battery-backed RTC."},
    {142, "mongoose", "DKB Mongoose", "DKB", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Ferret SCSI-2", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 128, false, false, true, 2012u, 18u,
     "drivers/a1200proc_mongoose_install.adf", "manuals/a1200proc_mongoose_manual.txt",
     "manuals/DKB_Cobra.pdf", "drivers/Ferret.dms",
     "50 MHz PGA 68030 edition of the DKB 1240 with up to 50 MHz PGA 68882 FPU + 128 MB 72-pin SIMM + optional Ferret SCSI-2 + RTC."},
    {143, "mtec1230", "M-Tec 1230", "M-Tec", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 28 MHz", "MC68882 @ 28 - 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 28, 28, 8, 8, false, false, true, 2192u, 32u,
     "drivers/a1200proc_mtec1230_install.adf", "manuals/a1200proc_mtec1230_manual.txt",
     "manuals/MTec1230.pdf", "drivers/MTec1230.dms",
     "Synchronous 28 MHz PGA 68030 + PGA/PLCC 68882 FPU up to 50 MHz + 1, 2, 4, or 8 MB 72-pin SIMM + Hardware MapROM (2192/32)."},
    {144, "t1230", "M-Tec T1230 (Viper)", "M-Tec", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot + MasterCard SCSI-2", "MC68030 (MMU) @ 28 / 42 MHz", "MC68882 @ 28 - 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 42, 42, 8, 8, false, false, true, 2192u, 32u,
     "drivers/a1200proc_t1230_install.adf", "manuals/a1200proc_t1230_manual.txt",
     "manuals/MTec1230.pdf", "drivers/MasterCard_SCSI-302.dms",
     "28/42 MHz QFP 68030 + PGA/PLCC 68882 FPU + 1-8 MB 72-pin SIMM + Hardware MapROM + optional MasterCard Fast SCSI-2 + RTC (2192/32,33)."},
    {145, "t1230lc", "M-Tec T1230 LC (Viper IV)", "M-Tec", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 42 MHz", "MC68882 @ 42 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 42, 42, 8, 8, false, false, true, 2192u, 32u,
     "drivers/a1200proc_t1230lc_install.adf", "manuals/a1200proc_t1230lc_manual.txt",
     "manuals/MTec1230.pdf", "drivers/MTec1230.dms",
     "Synchronous 42 MHz QFP 68030 + 42 MHz PLCC 68882 FPU + 4 or 8 MB soldered Fast RAM + battery-backed RTC (AutoConfig 2192/32)."},
    {146, "taifun", "DCE Taifun & Taifun Lite", "DCE", 1998,
     "A1200, A1200HD", "A1200 Trapdoor Slot + NCR 53CF94 SCSI-2", "MC68030 (MMU) @ 40 MHz", "MC68882 @ 40 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 40, 40, 64, 64, false, false, true, 2192u, 33u,
     "drivers/a1200proc_taifun_install.adf", "manuals/a1200proc_taifun_manual.txt",
     "manuals/MTec1230.pdf", "drivers/E-Matrix_SCSI.dms",
     "40 MHz QFP 68030 + 40 MHz PGA 68882 FPU + 8 MB onboard + 64 MB SIMM + NCR 53CF94 SCSI-2 (ematscsi.device) + RTC (2192/33,36)."},
    {147, "taifun2", "DCE Typhoon Mk2 & Typhoon Lite Mk2", "DCE", 1999,
     "A1200, A1200HD", "A1200 Trapdoor Slot + NCR 53C94 SCSI-2", "MC68030 (MMU) @ 40 MHz", "MC68882 @ 40 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 40, 40, 64, 64, false, false, true, 2192u, 33u,
     "drivers/a1200proc_taifun2_install.adf", "manuals/a1200proc_taifun2_manual.txt",
     "manuals/MTec1230.pdf", "drivers/E-Matrix_SCSI.dms",
     "40 MHz QFP 68030 + 40 MHz PGA 68882 FPU + one 72-pin SIMM socket up to 64 MB + NCR 53C94 SCSI-2 (ematscsi.device) + RTC."},
    {148, "tqm", "Hardital TQM", "Hardital", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 28 / 40 / 50 MHz", "MC68882 @ 28 / 40 / 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 128, false, false, true, 2080u, 20u,
     "drivers/a1200proc_tqm_install.adf", "manuals/a1200proc_tqm_manual.txt",
     "", "",
     "28/40/50 MHz PGA 68030 + PGA 68882 FPU + one 72-pin SIMM socket up to 128 MB Fast RAM + battery-backed RTC (AutoConfig 2080/20)."},
    {149, "tra1200", "Pyramid TRA1200", "Pyramid", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 28 MHz", "MC68881 / MC68882 @ 28 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 28, 28, 8, 8, false, false, true, 0u, 0u,
     "drivers/a1200proc_tra1200_install.adf", "manuals/a1200proc_tra1200_manual.txt",
     "", "",
     "Synchronous 28 MHz QFP 68EC020 + PLCC FPU + one 72-pin SIMM socket (1, 2, 4, or 8 MB Fast RAM) + battery-backed RTC."},
    {150, "turbojet1230", "Turbo Jet 1230", "Harms Computertechnik", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 28.5 MHz", "MC68882 @ 28.5 - 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 28, 50, 8, 8, false, false, true, 2560u, 19u,
     "drivers/a1200proc_turbojet1230_install.adf", "manuals/a1200proc_turbojet1230_manual.txt",
     "manuals/TurboJet1230.pdf", "drivers/TurboJet1230.dms",
     "Synchronous 28.5 MHz PGA 68030 + up to 50 MHz PGA 68882 FPU + 1, 2, 4, 5, or 8 MB SOJ Fast RAM + battery-backed RTC."},
    {151, "turbojet1230xi", "Turbo Jet 1230xi", "Harms Computertechnik", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 28.5 MHz", "MC68882 @ 28.5 - 40 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 28, 40, 8, 8, false, false, true, 2560u, 19u,
     "drivers/a1200proc_turbojet1230xi_install.adf", "manuals/a1200proc_turbojet1230xi_manual.txt",
     "manuals/TurboJet1230.pdf", "drivers/TurboJet1230.dms",
     "Synchronous 28.5 MHz QFP 68030 + PLCC 68882 FPU + 1/4 MB onboard SOJ + 1/4 MB 72-pin SIMM (up to 8 MB) + RTC (AutoConfig 2560/19)."},
    {152, "viper", "Power Computing Viper (1230)", "Power Computing", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68030 (MMU) @ 28 / 42 MHz", "MC68882 @ 28 - 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 42, 42, 8, 8, false, false, true, 2192u, 32u,
     "drivers/a1200proc_viper_install.adf", "manuals/a1200proc_viper_manual.txt",
     "manuals/MTec1230.pdf", "drivers/MTec1230.dms",
     "Power Computing UK edition of the M-Tec T1230 / DKB Cobra with 28/42 MHz 68030 + 68882 + Fast RAM + RTC (AutoConfig 2192/32,33)."},
    {153, "viper1260", "Viper 1240 & 1260", "ACT Elektronik", 2003,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68060 (MMU/FPU) @ 56 MHz / MC68040 @ 25 / 40 MHz", "Internal 68060 / 68040 FPU",
     MiscProcCard::kCompatA1200, 7, 4, 56, 66, 64, 64, false, false, true, 8738u, 35u,
     "drivers/a1200proc_viper1260_install.adf", "manuals/a1200proc_viper1260_manual.txt",
     "manuals/Elsat_Apollo1240_1260.pdf", "drivers/apollo060.DMS",
     "56 MHz MC68060 (or 25/40 MHz MC68040) + one 72-pin SIMM socket up to 64 MB Fast RAM + RTC (AutoConfig 8738/35)."},
    {154, "viper2", "Power Computing Viper II", "Power Computing", 1996,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 28 / 40 / 50 MHz", "MC68882 @ 28 / 40 / 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 8, 8, true, false, true, 2206u, 9u,
     "drivers/a1200proc_viper2_install.adf", "manuals/a1200proc_viper2_manual.txt",
     "", "",
     "Power Computing UK edition of the Apollo 1230 Turbo LC / Mk2 / DKB 1240 (8 MB SIMM conflicts with PCMCIA)."},
    {155, "viper4", "Power Computing Viper IV", "Power Computing", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 42 MHz", "MC68882 @ 42 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 42, 42, 8, 8, false, false, true, 2192u, 32u,
     "drivers/a1200proc_viper4_install.adf", "manuals/a1200proc_viper4_manual.txt",
     "manuals/MTec1230.pdf", "drivers/MTec1230.dms",
     "Power Computing UK edition of the M-Tec T1230 LC with 42 MHz 68030 + 68882 + 4/8 MB onboard RAM + RTC (AutoConfig 2192/32)."},
    {156, "viper5", "Power Computing Viper V", "Power Computing", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Fast SCSI-2", "MC68030 (MMU) @ 50 MHz", "MC68882 @ 50 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 50, 50, 32, 128, false, false, true, 2192u, 33u,
     "drivers/a1200proc_viper5_install.adf", "manuals/a1200proc_viper5_manual.txt",
     "manuals/MTec1230.pdf", "drivers/E-Matrix_SCSI.dms",
     "Power Computing UK edition of the M-Tec E-Matrix 1230: 50 MHz 68030 + 68882 + up to 128 MB SIMM + NCR 53CF94 SCSI-2 + RTC."},
    {157, "winner1230", "Winner 1230", "ACT Elektronik", 1999,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68030 (MMU) @ 40 MHz", "MC68882 @ 40 MHz",
     MiscProcCard::kCompatA1200, 4, 2, 40, 40, 32, 32, false, false, true, 2206u, 9u,
     "drivers/a1200proc_winner1230_install.adf", "manuals/a1200proc_winner1230_manual.txt",
     "", "",
     "ACT Winner 1230 (Apollo 1230 Mk3): 40 MHz QFP 68030 + 40 MHz PLCC 68882 FPU + up to 32 MB 72-pin SIMM + RTC (2206/9)."},
    {158, "winner1240", "Winner 1240", "ACT Elektronik", 1996,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68040 (MMU/FPU) @ 30 / 40 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA1200, 6, 3, 40, 40, 32, 64, false, false, true, 8738u, 35u,
     "drivers/a1200proc_winner1240_install.adf", "manuals/a1200proc_winner1240_manual.txt",
     "manuals/Elsat_Apollo1240_1260.pdf", "drivers/apollo060.DMS",
     "ACT Winner 1240 (Apollo 1240): 30/40 MHz MC68040 + up to 64 MB 72-pin SIMM + optional Apollo SCSI-2 + RTC (AutoConfig 8738/35)."},

    // ========================================================================
    // 159..176: All 18 Amiga 4000 / 4000T Processor Expansions (https://amiga.resource.cx/dir/a4000proc)
    // ========================================================================
    {159, "a3630", "A3630 (A3400)", "Commodore", 1993,
     "A4000, A4000T", "A4000 200-pin CPU Slot", "MC68030 / MC68EC030 @ 25 MHz", "MC68882 @ 25 MHz",
     MiscProcCard::kCompatA4000, 4, 2, 25, 25, 0, 0, false, false, false, 0u, 0u,
     "drivers/a4000proc_a3630_install.adf", "manuals/a4000proc_a3630_manual.txt",
     "", "",
     "Commodore A3630 (A3400): A4000/030 200-pin CPU card with 25 MHz QFP 68030 + PLCC/PGA 68881/68882 FPU and fast motherboard RAM access."},
    {160, "a3640", "A3640", "Commodore", 1992,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot", "MC68040 / MC68LC040 @ 25 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA3000 | MiscProcCard::kCompatA4000, 6, 3, 25, 25, 0, 0, false, false, false, 0u, 0u,
     "drivers/a4000proc_a3640_install.adf", "manuals/a4000proc_a3640_manual.txt",
     "", "",
     "Commodore A3640: A4000/040 & A3000T+40 200-pin CPU card with 25 MHz MC68040 (MMU/FPU); upgradable with Sonnet QuadDoubler 50 or RCS X-Calibur."},
    {161, "apollo4060", "Apollo 4040 / 4060 (3040 / 3060)", "ACT Elektronik", 1996,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot + SCSI-2", "MC68040 @ 28-40 MHz / MC68060 @ 50-66 MHz", "Internal 68040/060 FPU",
     MiscProcCard::kCompatA3000 | MiscProcCard::kCompatA4000, 7, 4, 50, 66, 64, 128, false, false, false, 8738u, 35u,
     "drivers/a4000proc_apollo4060_install.adf", "manuals/a4000proc_apollo4060_manual.txt",
     "manuals/Apollo4060.pdf", "drivers/ApolloInstall-50.dms",
     "ACT Apollo 4040/4060 (3040/3060): 28-40 MHz 68040 or 50/66 MHz 68060 + four 72-pin SIMMs up to 128 MB + SCSI-2 controller (AutoConfig 8738/35)."},
    {162, "blizzard4030", "Blizzard 4030", "Phase 5 Digital Products", 1994,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot", "MC68030 (MMU) @ 40 / 50 MHz", "MC68882 @ 40 / 50 MHz",
     MiscProcCard::kCompatA3000 | MiscProcCard::kCompatA4000, 4, 2, 50, 50, 0, 0, false, false, false, 0u, 0u,
     "drivers/a4000proc_blizzard4030_install.adf", "manuals/a4000proc_blizzard4030_manual.txt",
     "manuals/Blizzard4030.pdf", "",
     "Phase 5 Blizzard 4030: 40/50 MHz PGA 68030 + 50 MHz PGA 68882 FPU with fast motherboard RAM access."},
    {163, "cyberstorm1", "CyberStorm (Mk I)", "Phase 5 Digital Products", 1994,
     "A4000, A4000T", "A4000 200-pin CPU Slot + Fast SCSI-2", "MC68040 @ 40 MHz / MC68060 @ 50 MHz", "Internal 68040/060 FPU",
     MiscProcCard::kCompatA4000, 7, 4, 50, 80, 64, 128, false, false, false, 8512u, 11u,
     "drivers/a4000proc_cyberstorm1_install.adf", "manuals/a4000proc_cyberstorm1_manual.txt",
     "manuals/CS_Mk1.pdf", "drivers/CyberStorm1_060.dms",
     "Phase 5 CyberStorm Mk I: Modular 40 MHz 68040 or 50 MHz 68060 + four 72-pin SIMMs up to 128 MB + Fast SCSI-2 DMA module (cybscsi.device, 8512/11,12)."},
    {164, "cyberstorm2", "CyberStorm Mk II", "Phase 5 Digital Products", 1996,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot + Fast SCSI-2", "MC68040 @ 40 MHz / MC68060 @ 50 / 66 MHz", "Internal 68040/060 FPU",
     MiscProcCard::kCompatA3000 | MiscProcCard::kCompatA4000, 7, 4, 50, 66, 64, 128, false, false, false, 8512u, 25u,
     "drivers/a4000proc_cyberstorm2_install.adf", "manuals/a4000proc_cyberstorm2_manual.txt",
     "manuals/CyberStorm2.pdf", "drivers/CyberStorm2-Tools-13.dms",
     "Phase 5 CyberStorm Mk II: 40 MHz 68040 or 50/66 MHz 68060 + four 72-pin SIMMs up to 128 MB + FlashROM + CyberSCSI Mk II (cyb2scsi.device, 8512/25)."},
    {165, "cyberstorm3", "CyberStorm Mk III", "Phase 5 Digital Products", 1997,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot + Ultra Wide SCSI", "MC68060 (MMU/FPU) @ 50 MHz", "Internal 68060 FPU",
     MiscProcCard::kCompatA3000 | MiscProcCard::kCompatA4000, 7, 4, 50, 66, 64, 128, false, false, false, 8512u, 100u,
     "drivers/a4000proc_cyberstorm3_install.adf", "manuals/a4000proc_cyberstorm3_manual.txt",
     "manuals/CyberStorm3.pdf", "drivers/CS-SCSI-Tools-31.dms",
     "Phase 5 CyberStorm Mk III: 50 MHz 68060 + four 72-pin SIMMs up to 128 MB 64-bit RAM + NCR 53C770 Ultra Wide SCSI (40 MB/s, cybppc.device, 8512/100)."},
    {166, "cyberstormppc", "CyberStorm PPC", "Phase 5 Digital Products", 1997,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot + PPC 604e + UW-SCSI", "PowerPC 604e @ 150-233 MHz + MC68040/060 @ 25-50 MHz", "Internal 68060 + PPC 604e FPU",
     MiscProcCard::kCompatA3000 | MiscProcCard::kCompatA4000, 7, 4, 50, 66, 128, 128, false, false, false, 8512u, 100u,
     "drivers/a4000proc_cyberstormppc_install.adf", "manuals/a4000proc_cyberstormppc_manual.txt",
     "manuals/CSPPC.pdf", "drivers/CyberStormPPC-42.dms",
     "Phase 5 CyberStorm PPC: PowerPC 604e (150-233 MHz) + 68040/68060 + up to 128 MB 64-bit RAM + NCR 53C770 Ultra Wide SCSI (cybppc.device, 8512/100)."},
    {167, "eagle060", "Quikpak / Eagle 060", "Quikpak / Eagle Computer Products", 1997,
     "A4000, A4000T", "A4000 200-pin CPU Slot", "MC68040 @ 40 MHz / MC68060 @ 50 / 56.75 / 66 MHz", "Internal 68060 FPU",
     MiscProcCard::kCompatA4000, 7, 4, 56, 66, 64, 128, false, false, false, 0u, 0u,
     "drivers/a4000proc_eagle060_install.adf", "manuals/a4000proc_eagle060_manual.txt",
     "manuals/QuickPak060.pdf", "",
     "Quikpak / Eagle 060: 40 MHz 68040 or 50/56.75/66 MHz 68060 + four 72-pin SIMMs up to 128 MB EDO/Burst Fast RAM."},
    {168, "gforce4040", "T-Rex (G-Force 040 / A4040)", "Great Valley Products (GVP)", 1994,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot + Fast SCSI-2", "MC68040 (MMU/FPU) @ 33 / 40 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA3000 | MiscProcCard::kCompatA4000, 6, 3, 40, 40, 32, 128, false, false, false, 2017u, 11u,
     "drivers/a4000proc_gforce4040_install.adf", "manuals/a4000proc_gforce4040_manual.txt",
     "", "drivers/a4040.dms",
     "GVP T-Rex (G-Force 040): 33/40 MHz 68040 + up to 128 MB GVP SIMM RAM + Fast SCSI-2 DMA controller (gvpscsi.device, 10 MB/s)."},
    {169, "gvp4060", "T-Rex II (GVP 4060)", "Great Valley Products (GVP)", 1995,
     "A4000, A4000T", "A4000 200-pin CPU Slot + Fast SCSI-2", "MC68060 (MMU/FPU) @ 50 MHz", "Internal 68060 FPU",
     MiscProcCard::kCompatA4000, 7, 4, 50, 50, 64, 128, false, false, false, 2017u, 22u,
     "drivers/a4000proc_gvp4060_install.adf", "manuals/a4000proc_gvp4060_manual.txt",
     "", "drivers/a4060.dms",
     "GVP T-Rex II (4060): 50 MHz 68060 + four 72-pin SIMMs up to 128 MB 64-bit interleaved RAM + NCR 53C710 Fast SCSI-2 (tekscsi2.device, AutoConfig 2017/22)."},
    {170, "powerchanger", "PowerChanger 040", "Hardital Synthesis", 1993,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot", "MC68040 (MMU/FPU) @ 28 / 33 / 40 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA3000 | MiscProcCard::kCompatA4000, 6, 3, 28, 40, 0, 0, false, false, false, 0u, 0u,
     "drivers/a4000proc_powerchanger_install.adf", "manuals/a4000proc_powerchanger_manual.txt",
     "manuals/PowerChanger040.pdf", "",
     "Hardital PowerChanger 040: 28/33/40 MHz MC68040 CPU slot accelerator for A4000 and A3000."},
    {171, "powerup", "PowerUp (Developer Board)", "Phase 5 Digital Products", 1996,
     "A4000, A4000T", "CyberStorm Mk II Socket + PowerPC 603e", "PowerPC 603e @ 150 MHz + MC68040/060 @ 25-50 MHz", "Internal 68060 + PPC 603e FPU",
     MiscProcCard::kCompatA4000, 7, 4, 50, 50, 64, 128, false, false, false, 8512u, 25u,
     "drivers/a4000proc_powerup_install.adf", "manuals/a4000proc_powerup_manual.txt",
     "manuals/CSPPC.pdf", "drivers/P5-SystemDisk-431.dms",
     "Phase 5 PowerUp Developer Board: 150 MHz PowerPC 603e + 25 MHz 68040 or 50 MHz 68060 + DB9 debug port mounted on CyberStorm Mk II."},
    {172, "powerupproto1", "PowerUp (Early Prototype)", "Phase 5 Digital Products", 1995,
     "A4000, A4000T", "A4000 200-pin CPU Slot + PowerPC 604", "PowerPC 604 @ 66 MHz + MC68030 @ 25 MHz", "MC68882 + PPC 604 FPU",
     MiscProcCard::kCompatA4000, 4, 2, 25, 25, 0, 0, false, false, false, 8512u, 25u,
     "drivers/a4000proc_powerupproto1_install.adf", "manuals/a4000proc_powerupproto1_manual.txt",
     "", "drivers/P5-SystemDisk-431.dms",
     "Phase 5 PowerUp Early Prototype (1995): 66 MHz PowerPC 604 + 25 MHz 68030 in the A4000 200-pin CPU slot."},
    {173, "powerupproto2", "PowerUp (Developer Board Prototype)", "Phase 5 Digital Products", 1996,
     "A4000, A4000T", "CyberStorm Mk II Socket + PowerPC 603 / 604e", "PowerPC 603/604e @ 150 MHz + MC68040/060 @ 25-50 MHz", "Internal 68060 + PPC FPU",
     MiscProcCard::kCompatA4000, 7, 4, 50, 50, 64, 128, false, false, false, 8512u, 25u,
     "drivers/a4000proc_powerupproto2_install.adf", "manuals/a4000proc_powerupproto2_manual.txt",
     "manuals/CSPPC.pdf", "drivers/P5-SystemDisk-431.dms",
     "Phase 5 PowerUp Developer Board Prototype: Full-length PowerPC 603/604e + 68040/68060 daughterboard on CyberStorm Mk II."},
    {174, "quaddoubler", "QuadDoubler 50 (Doubler 4000)", "Sonnet Technologies", 1995,
     "A3000, A3500, A4000, A4000T", "A3640 / X-Calibur 68040 Socket", "MC68040 (MMU/FPU) @ 50 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA3000 | MiscProcCard::kCompatA4000, 6, 3, 50, 50, 0, 0, false, false, false, 0u, 0u,
     "drivers/a4000proc_quaddoubler_install.adf", "manuals/a4000proc_quaddoubler_manual.txt",
     "", "",
     "Sonnet QuadDoubler 50 (Doubler 4000): 50 MHz clock-doubled MC68040 interposer plugging into the Commodore A3640 or RCS X-Calibur 68040 socket."},
    {175, "warpengine", "Warp Engine 4028 / 4033 / 4040", "MacroSystem Development", 1994,
     "A3000, A3500, A4000, A4000T", "A3000 / A4000 200-pin CPU Slot + Fast SCSI-2", "MC68040 (MMU/FPU) @ 28 / 33 / 40 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA3000 | MiscProcCard::kCompatA4000, 6, 3, 40, 40, 64, 128, false, false, false, 2203u, 19u,
     "drivers/a4000proc_warpengine_install.adf", "manuals/a4000proc_warpengine_manual.txt",
     "manuals/WarpEngine.pdf", "drivers/WarpEngine.dms",
     "MacroSystem Warp Engine: 28/33/40 MHz 68040 + four 72-pin SIMMs up to 128 MB burst RAM + NCR 53C710 Fast SCSI-2 (warpdrive.device, AutoConfig 2203/19)."},
    {176, "xcalibur", "X-Calibur", "RCS Management", 1994,
     "A4000, A4000T", "Commodore A3640 68040 Socket", "MC68040 (MMU/FPU) @ 25 / 33 MHz", "Internal 68040 FPU",
     MiscProcCard::kCompatA4000, 6, 3, 33, 33, 64, 128, false, false, false, 0u, 0u,
     "drivers/a4000proc_xcalibur_install.adf", "manuals/a4000proc_xcalibur_manual.txt",
     "manuals/X-Calibur-Installation.pdf", "drivers/XCalibur-21.dms",
     "RCS Management X-Calibur: 25/33 MHz 68040 memory accelerator for Commodore A3640 with four 72-pin SIMMs up to 128 MB 64-bit interleaved burst RAM."},

    // ========================================================================
    // 177..214: All 38 FPU & Multifunction Expansions (https://amiga.resource.cx/dir/fpu)
    // ========================================================================
    {177, "phoenix", "Phoenix Board", "Phoenix Microtechnologies", 1990,
     "A1000", "A1000 Replacement Motherboard + Zorro II + Video + SCSI", "MC68000 @ 7.14 MHz", "MC68881 / MC68882 PGA @ 14 - 33 MHz",
     MiscProcCard::kCompatA1000, 0, 2, 16, 33, 8, 8, false, false, true, 2101u, 34u,
     "drivers/fpu_phoenix_install.adf", "manuals/fpu_phoenix_manual.txt",
     "manuals/Phoenix.pdf", "drivers/Phoenix-J.dms",
     "Phoenix Board A1000 replacement motherboard with 2 MB ECS Chip RAM + 8 MB ZIP Fast RAM + PGA 68881/68882 FPU + NCR 5380 SCSI (pbscsi.device, AutoConfig 2101/34) + Zorro II & Video slots + RTC."},
    {178, "promodule", "ProModule (Shuttle)", "Elsat", 1995,
     "CD32", "CD32 Rear Expansion Docking Unit (A1200 Converter + IDE + SCSI-2)", "MC68EC020 @ 14.18 MHz (Host CD32)", "MC68881 / MC68882 PLCC @ 14 - 50 MHz",
     MiscProcCard::kCompatCD32, 2, 2, 25, 50, 8, 8, false, true, true, 17740u, 1u,
     "drivers/fpu_promodule_install.adf", "manuals/fpu_promodule_manual.txt",
     "manuals/ProModule.pdf", "drivers/ProModule_en.dms",
     "Elsat ProModule (Shuttle) CD32-to-A1200 docking unit with FMV passthrough + up to 8 MB 72-pin SIMM + PLCC 68881/68882 FPU up to 50 MHz + 40-pin IDE + 50-pin Fast SCSI-2 DMA + floppy + RTC (AutoConfig 17740/1,3)."},
    {179, "sx32mk2", "SX-32 Mk2", "DCE", 1996,
     "CD32", "CD32 Rear Expansion Trapdoor Slot (A1200 Converter + IDE + VGA)", "MC68EC020 @ 14.18 MHz (Host CD32)", "MC68881 / MC68882 PLCC @ 14 - 50 MHz",
     MiscProcCard::kCompatCD32, 2, 2, 25, 50, 8, 8, false, true, true, 8704u, 0u,
     "drivers/fpu_sx32mk2_install.adf", "manuals/fpu_sx32mk2_manual.txt",
     "manuals/SX32Mk2.pdf", "",
     "DCE SX-32 Mk2 CD32-to-A1200 trapdoor expansion with up to 8 MB 72-pin SIMM + PLCC 68881/68882 FPU up to 50 MHz + 44-pin buffered IDE + external floppy + RGB/VGA video + RTC (AutoConfig 8704/0, 2157/0)."},
    {180, "apollo1200", "Apollo 1200 (SCSI-2 + RAM + FPU)", "ACT Elektronik", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot + SCSI-2", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 25, 50, 4, 8, true, false, true, 2194u, 1u,
     "drivers/fpu_apollo1200_install.adf", "manuals/fpu_apollo1200_manual.txt",
     "", "",
     "ACT Apollo 1200: A1200 trapdoor autobooting SCSI-2 controller + up to 8 MB 72-pin SIMM FastPage/EDO RAM (conflicts with PCMCIA at 8 MB) + PGA 68881/68882 FPU + RTC."},
    {181, "gvp1208", "A1208 SCSI + RAM (Fang)", "Great Valley Products (GVP)", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot + Fast SCSI-2 DMA", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68882 PLCC @ 14.3 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 40, 50, 8, 8, false, false, false, 2017u, 11u,
     "drivers/fpu_gvp1208_install.adf", "manuals/fpu_gvp1208_manual.txt",
     "", "drivers/gvpA1200scsi+ram.DMS",
     "GVP A1208 SCSI + RAM (Fang): A1200 trapdoor Fast SCSI-2 DMA (gvpscsi.device) + two 64-pin GVP SIMM sockets up to 8 MB + PLCC 68882 FPU up to 50 MHz."},
    {182, "inmate", "InMate (68000 + FPU + SCSI + 8 MB RAM)", "Spirit Technology", 1990,
     "A500, A500+, A1500, A2000", "68000 Socket + Adaptec AIC-6250 SCSI", "CMOS MC68000 @ 7.14 MHz", "MC68881 / MC68882 PGA @ 14 - 33 MHz",
     MiscProcCard::kCompatA500 | MiscProcCard::kCompatA2000, 0, 2, 16, 33, 8, 8, false, false, false, 2034u, 8u,
     "drivers/fpu_inmate_install.adf", "manuals/fpu_inmate_manual.txt",
     "", "drivers/InMate-10B.dms",
     "Spirit Technology InMate: 68000 socket CMOS 68000 + PGA 68881/68882 FPU + Adaptec AIC-6250 RDB SCSI (inmate.device) + up to 8 MB zero-wait-state ZIP Fast RAM (AutoConfig 2034/8)."},
    {183, "quicknet1200", "QuickNet 1200 (Ethernet + RAM + FPU)", "Resource Management Force (RMF)", 1996,
     "A1200, A1200HD", "A1200 Trapdoor Slot + 10Base2 Ethernet", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68882 PGA @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 50, 50, 8, 8, false, false, false, 2011u, 10u,
     "drivers/fpu_quicknet1200_install.adf", "manuals/fpu_quicknet1200_manual.txt",
     "", "drivers/QuickNet_Libs.lha",
     "RMF QuickNet 1200: A1200 trapdoor 10Base2 Thin Ethernet + two 72-pin SIMMs up to 8 MB Fast RAM + PGA 68882 FPU up to 50 MHz (AutoConfig 2011/10)."},
    {184, "1208ma", "BC-1208MA", "Bio-Con", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 8, false, false, true, 5768u, 137u,
     "drivers/fpu_1208ma_install.adf", "manuals/fpu_1208ma_manual.txt",
     "", "",
     "Bio-Con BC-1208MA: A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM up to 8 MB + PLCC/PGA 68881/68882 FPU up to 50 MHz + RTC (AutoConfig 5768/137)."},
    {185, "alfaram1200", "Memory Master 1200 / AlfaRam 1200", "BSC / Alfa Data", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 9, false, false, true, 2092u, 7u,
     "drivers/fpu_alfaram1200_install.adf", "manuals/fpu_alfaram1200_manual.txt",
     "manuals/MemoryMaster1200.pdf", "",
     "BSC / Alfa Data Memory Master 1200 (AlfaRam 1200): 1 MB soldered + 16 ZIP sockets up to 9 MB Fast RAM + PLCC/PGA 68881/68882 FPU + RTC (AutoConfig 2092/7)."},
    {186, "amem32", "AMEM-32", "Archos", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 25, 50, 4, 8, false, false, true, 2640u, 10u,
     "drivers/fpu_amem32_install.adf", "manuals/fpu_amem32_manual.txt",
     "", "",
     "Archos AMEM-32: A1200 trapdoor 32-bit Fast RAM (up to 8 MB) + 68881/68882 FPU expansion (AutoConfig 2640/10)."},
    {187, "apollo1200lite", "Apollo 1200 Lite", "ACT Elektronik", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 25, 50, 4, 8, true, false, true, 2194u, 1u,
     "drivers/fpu_apollo1200lite_install.adf", "manuals/fpu_apollo1200lite_manual.txt",
     "", "",
     "ACT Apollo 1200 Lite: A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM up to 8 MB (conflicts with PCMCIA at 8 MB) + PGA FPU + RTC (AutoConfig 2194/1)."},
    {188, "blizzard1200", "Blizzard 1200 / 4", "Phase 5 Digital Products", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC @ 14 - 40 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 40, 4, 8, false, false, true, 8512u, 6u,
     "drivers/fpu_blizzard1200_install.adf", "manuals/fpu_blizzard1200_manual.txt",
     "", "",
     "Phase 5 Blizzard 1200/4: 4 MB onboard DIP Fast RAM (expandable to 8 MB via Add-4 board) + PLCC 68881/68882 FPU up to 40 MHz + RTC (AutoConfig 8512/6)."},
    {189, "dkb1202", "DKB 1202", "DKB", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC @ 14 - 40 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 40, 40, 8, 8, false, false, true, 2012u, 16u,
     "drivers/fpu_dkb1202_install.adf", "manuals/fpu_dkb1202_manual.txt",
     "manuals/DKB-ThePeripheralGuide.pdf", "",
     "DKB 1202: A1200 trapdoor FPU & RAM expansion with two 72-pin SIMMs up to 8 MB (PCMCIA-friendly even at 8 MB) + PLCC 68882 FPU up to 40 MHz + RTC (AutoConfig 2012/16)."},
    {190, "e1204", "Elsat E1204", "Elsat", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 25, 50, 4, 4, false, false, true, 17740u, 0u,
     "drivers/fpu_e1204_install.adf", "manuals/fpu_e1204_manual.txt",
     "", "drivers/E1204_E1208-139.dms",
     "Elsat E1204: A1200 trapdoor FPU & RAM expansion with four 30-pin SIMMs up to 4 MB Fast RAM + PGA 68881/68882 FPU + RTC (AutoConfig 17740/0)."},
    {191, "e1208", "Elsat E1208", "Elsat", 1996,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14.28 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 8, false, false, true, 17740u, 0u,
     "drivers/fpu_e1208_install.adf", "manuals/fpu_e1208_manual.txt",
     "", "drivers/E1204_E1208-139.dms",
     "Elsat E1208: A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM (4 or 8 MB) + PGA 68881/68882 FPU up to 50 MHz + write-protected RTC (AutoConfig 17740/0)."},
    {192, "elbox1204", "Elbox 1200/4", "Elbox", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14.28 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 4, 4, false, false, true, 2206u, 6u,
     "drivers/fpu_elbox1204_install.adf", "manuals/fpu_elbox1204_manual.txt",
     "", "",
     "Elbox 1200/4: A1200 trapdoor FPU & RAM expansion with 4 MB ZIP Fast RAM + PGA 68881/68882 FPU up to 50 MHz + auto-recharge RTC (AutoConfig 2206/6)."},
    {193, "elbox1208", "Elbox 1200/0-8", "Elbox", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14.28 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 8, false, false, true, 2206u, 7u,
     "drivers/fpu_elbox1208_install.adf", "manuals/fpu_elbox1208_manual.txt",
     "", "",
     "Elbox 1200/0-8: A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM up to 8 MB + PGA 68881/68882 FPU up to 50 MHz + RTC (AutoConfig 2206/7)."},
    {194, "esp349", "Cabletronic ESP 349", "Cabletronic", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 8, false, false, true, 2092u, 8u,
     "drivers/fpu_esp349_install.adf", "manuals/fpu_esp349_manual.txt",
     "", "",
     "Cabletronic ESP 349: A1200 trapdoor FPU & RAM expansion with 1 MB soldered SOJ + 6 SOJ sockets + 8 ZIP sockets up to 8 MB Fast RAM + PLCC/PGA FPU + RTC."},
    {195, "fpu1208", "Zydec FPU1208", "Zydec / J. Williams", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 8, false, false, true, 2138u, 7u,
     "drivers/fpu_fpu1208_install.adf", "manuals/fpu_fpu1208_manual.txt",
     "", "",
     "Zydec / J. Williams FPU1208: A1200 trapdoor FPU & RAM expansion with 16 ZIP sockets (1-8 MB) + PGA & PLCC FPU sockets + RTC (AutoConfig 2138/7)."},
    {196, "hawk", "Amitek Hawk (M1202)", "Amitek", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC @ 14.3 - 40 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 40, 8, 8, false, false, true, 2192u, 1u,
     "drivers/fpu_hawk_install.adf", "manuals/fpu_hawk_manual.txt",
     "manuals/Amitek_Hawk.pdf", "drivers/Hawk-10.dms",
     "Amitek Hawk (M1202): A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM (1-8 MB) + PLCC 68881/68882 FPU up to 40 MHz + RTC (AutoConfig 2192/1)."},
    {197, "m1205", "Go Direct M1205", "Go Direct", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC @ 14 - 40 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 40, 8, 8, false, false, true, 2914u, 1u,
     "drivers/fpu_m1205_install.adf", "manuals/fpu_m1205_manual.txt",
     "", "",
     "Go Direct M1205: Two-board A1200 trapdoor FPU & RAM expansion with up to 8 MB Fast RAM daughterboard + asynchronous PLCC FPU + RTC (AutoConfig 2914/1)."},
    {198, "magnum1200", "Magnum RAM8", "Wizard Developments", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14.3 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 8, false, false, true, 2640u, 10u,
     "drivers/fpu_magnum1200_install.adf", "manuals/fpu_magnum1200_manual.txt",
     "manuals/RCA120_en.pdf", "",
     "Wizard Developments Magnum RAM8: UK edition of Pyramid RCA120 with one 72-pin SIMM up to 8 MB + PGA 68881/68882 FPU up to 50 MHz + RTC (AutoConfig 2640/10)."},
    {199, "marpet1208", "Marpet A1200 8Mb RAM/FPU/RTC (M1207)", "Marpet Developments", 1995,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 8, false, false, true, 2194u, 1u,
     "drivers/fpu_marpet1208_install.adf", "manuals/fpu_marpet1208_manual.txt",
     "", "",
     "Marpet M1207: A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM (1-8 MB) + asynchronous PLCC 68881/68882 FPU + RTC (AutoConfig 2194/1)."},
    {200, "mbx1200", "MBX 1200 & 1200z", "Microbotics", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 @ 14 MHz - MC68882 PGA @ 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 4, 8, true, false, true, 1010u, 129u,
     "drivers/fpu_mbx1200_install.adf", "manuals/fpu_mbx1200_manual.txt",
     "manuals/MBX_1200z.pdf", "drivers/MBX1200.dms",
     "Microbotics MBX 1200 / 1200z: A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM up to 8 MB (conflicts with PCMCIA at 8 MB) + PGA FPU up to 50 MHz + RTC (AutoConfig 1010/129)."},
    {201, "mtec1200", "M-Tec A1200 (Speedup)", "M-Tec", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14.28 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 4, 4, false, false, true, 2092u, 8u,
     "drivers/fpu_mtec1200_install.adf", "manuals/fpu_mtec1200_manual.txt",
     "manuals/MTec_A1200.pdf", "",
     "M-Tec A1200 Speedup: A1200 trapdoor FPU & RAM expansion with 4 MB onboard Fast RAM + PLCC/PGA 68881/68882 FPU up to 50 MHz + RTC."},
    {202, "mtec1200lc", "M-Tec M1200", "M-Tec", 1997,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC @ 14 - 40 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 40, 4, 4, false, false, true, 2192u, 5u,
     "drivers/fpu_mtec1200lc_install.adf", "manuals/fpu_mtec1200lc_manual.txt",
     "manuals/MTec_A1200.pdf", "",
     "M-Tec M1200: A1200 trapdoor FPU & RAM expansion with 4 MB soldered Fast RAM + PLCC 68882 FPU up to 40 MHz + RTC (AutoConfig 2192/5)."},
    {203, "omega1200", "Logica OMega 1200", "Logica", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14.28 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 8, false, false, true, 2092u, 8u,
     "drivers/fpu_omega1200_install.adf", "manuals/fpu_omega1200_manual.txt",
     "manuals/OMega1200.pdf", "drivers/OMega1200.dms",
     "Logica OMega 1200: A1200 trapdoor FPU & RAM expansion with two 72-pin SIMMs (1-8 MB) + PGA 68881/68882 FPU up to 50 MHz + RTC."},
    {204, "pc1204", "Power Computing PC1204", "Power Computing", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 4, 4, false, false, true, 2092u, 8u,
     "drivers/fpu_pc1204_install.adf", "manuals/fpu_pc1204_manual.txt",
     "", "",
     "Power Computing PC1204: A1200 trapdoor FPU & RAM expansion with 4 MB soldered ZIP Fast RAM + PGA 68881/68882 FPU up to 50 MHz + RTC."},
    {205, "pc1208", "Power Computing PC1208", "Power Computing", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 8, false, false, true, 655u, 0u,
     "drivers/fpu_pc1208_install.adf", "manuals/fpu_pc1208_manual.txt",
     "", "",
     "Power Computing PC1208: A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM up to 8 MB FastPage/EDO RAM + PLCC/PGA FPU up to 50 MHz + RTC (AutoConfig 655/0)."},
    {206, "ra1208", "MicroniK RA-1208 (ra-5035)", "MicroniK", 1996,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA/PLCC @ 14.28 / 33 / 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 8, false, false, true, 1u, 170u,
     "drivers/fpu_ra1208_install.adf", "manuals/fpu_ra1208_manual.txt",
     "manuals/RA-1208.pdf", "",
     "MicroniK RA-1208 (ra-5035): A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM up to 8 MB + PGA & PLCC 68881/68882 FPU up to 50 MHz + RTC (AutoConfig 1/170)."},
    {207, "ra1208mk2", "MicroniK RA-1208/2 (ra-6032)", "MicroniK", 1996,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14.28 / 33 / 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 10, false, false, true, 1u, 170u,
     "drivers/fpu_ra1208mk2_install.adf", "manuals/fpu_ra1208mk2_manual.txt",
     "manuals/RA-1208.pdf", "",
     "MicroniK RA-1208/2 (ra-6032): A1200 trapdoor FPU & RAM expansion with two 72-pin SIMMs up to 10 MB + PGA 68881/68882 FPU up to 50 MHz + RTC (AutoConfig 1/170)."},
    {208, "ra1210", "MicroniK / Utech RA-1210 (ra-i5031 & ra-i5032)", "MicroniK / Utech", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 10, false, false, true, 1u, 170u,
     "drivers/fpu_ra1210_install.adf", "manuals/fpu_ra1210_manual.txt",
     "manuals/RA-1208.pdf", "",
     "MicroniK / Utech RA-1210: A1200 trapdoor FPU & RAM expansion with one or two 72-pin SIMMs up to 10 MB + PGA 68881/68882 FPU + RTC (AutoConfig 1/170)."},
    {209, "ramjet", "Harms RAM Jet", "Harms Computertechnik", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 4, 4, false, false, false, 2560u, 18u,
     "drivers/fpu_ramjet_install.adf", "manuals/fpu_ramjet_manual.txt",
     "", "",
     "Harms Computertechnik RAM Jet: A1200 trapdoor FPU & RAM expansion with 1 or 4 MB soldered ZIP Fast RAM + PGA 68882 FPU up to 50 MHz (AutoConfig 2560/18)."},
    {210, "ramjet1204", "Harms RAM Jet 1204", "Harms Computertechnik", 1994,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 4, 4, false, false, true, 2560u, 18u,
     "drivers/fpu_ramjet1204_install.adf", "manuals/fpu_ramjet1204_manual.txt",
     "", "",
     "Harms Computertechnik RAM Jet 1204: A1200 trapdoor FPU & RAM expansion with 4 MB soldered SOJ Fast RAM + PLCC/PGA 68882 FPU up to 50 MHz + RTC (AutoConfig 2560/18)."},
    {211, "rca120", "Pyramid / Omni-Eureka RCA120", "Pyramid / Omni-Eureka Electronics", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PGA @ 14.3 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 8, false, false, true, 2640u, 10u,
     "drivers/fpu_rca120_install.adf", "manuals/fpu_rca120_manual.txt",
     "manuals/RCA120_en.pdf", "",
     "Pyramid / Omni-Eureka RCA120: A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM up to 8 MB + PGA 68881/68882 FPU up to 50 MHz + RTC (AutoConfig 2640/10)."},
    {212, "starboard2", "Microbotics StarBoard 2 + Multifunction Module", "Microbotics", 1986,
     "A1000", "A1000 Side Expansion Port", "MC68000 @ 7.14 MHz (Host A1000)", "MC68881 PGA @ 14 - 16 MHz (Multifunction Module)",
     MiscProcCard::kCompatA1000, 0, 1, 16, 16, 2, 2, false, false, true, 1010u, 0u,
     "drivers/fpu_starboard2_install.adf", "manuals/fpu_starboard2_manual.txt",
     "manuals/Starboard2.pdf", "drivers/8Up_StarBoard2.dms",
     "Microbotics StarBoard 2: A1000 side expansion with up to 2 MB zero-wait-state RAM + Multifunction Module with PGA 68881 FPU, parity check, and RTC (AutoConfig 1010/0)."},
    {213, "starboard500", "Microbotics StarBoard 2 / 500 + Multifunction Module", "Microbotics", 1988,
     "A500, A500+", "A500 Side Expansion Port", "MC68000 @ 7.14 MHz (Host A500)", "MC68881 PGA @ 14 - 16 MHz (Multifunction Module)",
     MiscProcCard::kCompatA500, 0, 1, 16, 16, 2, 2, false, false, true, 1010u, 0u,
     "drivers/fpu_starboard500_install.adf", "manuals/fpu_starboard500_manual.txt",
     "manuals/Starboard2.pdf", "drivers/8Up_StarBoard2.dms",
     "Microbotics StarBoard 2 / 500: A500 side expansion with up to 2 MB zero-wait-state RAM + Multifunction Module with PGA 68881 FPU and RTC (AutoConfig 1010/0)."},
    {214, "vector1200", "HK-Computer Vector A1200i", "HK-Computer", 1993,
     "A1200, A1200HD", "A1200 Trapdoor Slot", "MC68EC020 @ 14.18 MHz (Host A1200)", "MC68881 / MC68882 PLCC/PGA @ 14 - 50 MHz",
     MiscProcCard::kCompatA1200, 2, 2, 33, 50, 8, 8, false, false, true, 2092u, 8u,
     "drivers/fpu_vector1200_install.adf", "manuals/fpu_vector1200_manual.txt",
     "", "",
     "HK-Computer Vector A1200i: A1200 trapdoor FPU & RAM expansion with one 72-pin SIMM up to 8 MB (PCMCIA-friendly) + PLCC/PGA 68882 FPU up to 50 MHz + RTC."},
    // =========================================================================
    // 215..220: PiStorm Accelerator Family (Emulating 2GB Raspberry Pi 3A+ + BCM43455 WiFi + Emu68 JIT)
    // =========================================================================
    {215, "pistorm_classic", "PiStorm Classic / Rev B (DIP-64 + RPi 3A+ 2GB + WiFi)", "Claude Schwarz / Michal Schulz (Emu68)", 2021,
     "A500, A500+, A1000, A1500, A2000, A2500, CDTV", "DIP-64 68000 Socket (Altera MAX II CPLD + RPi 3A+ 2GB)",
     "Emu68 ARM64 MC68040 JIT @ 200-400 MHz (BCM2837B0 1.4 GHz)", "Internal 68040 FPU + MMU (ARMv8 NEON Hardware FP)",
     static_cast<uint16_t>(MiscProcCard::kCompatA500 | MiscProcCard::kCompatA1000 | MiscProcCard::kCompatA2000 | MiscProcCard::kCompatCDTV),
     6, 3, 200, 400, 128, 512, false, false, true, 5195u, 1u,
     "drivers/proc_pistorm_classic_install.adf", "manuals/proc_pistorm_classic_manual.txt",
     "manuals/PiStorm_Emu68_RPi3APlus_Manual.pdf", "drivers/Emu68-pistorm-classic-v1.1.zip",
     "PiStorm Classic / Rev B: DIP-64 68000 replacement with Raspberry Pi 3A+ (2GB RAM + BCM43455 WiFi), Emu68 68040 JIT, VideoCore IV RTG, brcm-sdhc/PiSCSI, and wifipi.device."},
    {216, "pistorm600", "PiStorm600 (A600 PLCC-68 + RPi 3A+ 2GB + WiFi)", "LemaruX / Michal Schulz (Emu68)", 2022,
     "A600, A600HD", "Inverted PLCC-68 68000 Clip-On Socket (Altera MAX II + RPi 3A+ 2GB)",
     "Emu68 ARM64 MC68040 JIT @ 200-400 MHz (BCM2837B0 1.4 GHz)", "Internal 68040 FPU + MMU (ARMv8 NEON Hardware FP)",
     MiscProcCard::kCompatA600,
     6, 3, 200, 400, 128, 512, false, false, true, 5195u, 1u,
     "drivers/proc_pistorm600_install.adf", "manuals/proc_pistorm600_manual.txt",
     "manuals/PiStorm_Emu68_RPi3APlus_Manual.pdf", "drivers/Emu68-pistorm-classic-v1.1.zip",
     "PiStorm600: Clip-on PLCC-68 accelerator for Amiga 600 / 600HD with Raspberry Pi 3A+ (2GB RAM + BCM43455 WiFi), PCMCIA-friendly 32-bit Fast RAM, VideoCore IV RTG, and SDHC/PiSCSI."},
    {217, "pistorm2k", "PiStorm2K (A2000 86-Pin CPU Slot + RPi 3A+ 2GB + WiFi)", "Madgrizzle / Michal Schulz (Emu68)", 2022,
     "A1500, A2000, A2500", "Amiga 2000 86-Pin Co-Processor CPU Slot (RPi 3A+ 2GB)",
     "Emu68 ARM64 MC68040 JIT @ 200-400 MHz (BCM2837B0 1.4 GHz)", "Internal 68040 FPU + MMU (ARMv8 NEON Hardware FP)",
     MiscProcCard::kCompatA2000,
     6, 3, 200, 400, 128, 512, false, false, true, 5195u, 1u,
     "drivers/proc_pistorm2k_install.adf", "manuals/proc_pistorm2k_manual.txt",
     "manuals/PiStorm_Emu68_RPi3APlus_Manual.pdf", "drivers/Emu68-pistorm-classic-v1.1.zip",
     "PiStorm2K: Dedicated 86-pin CPU slot board for A1500/A2000/A2500 with Raspberry Pi 3A+ (2GB RAM + BCM43455 WiFi), Emu68 68040 JIT, VideoCore IV RTG, and SDHC/PiSCSI."},
    {218, "pistorm32lite", "PiStorm32-Lite (A1200 Trapdoor FPGA + RPi 3A+ 2GB + WiFi)", "Claude Schwarz / Michal Schulz (PiStorm Team)", 2023,
     "A1200, A1200HD", "A1200 150-Pin Trapdoor Edge Connector (Efinix Trion T20 FPGA + RPi 3A+ 2GB)",
     "Emu68 ARM64 MC68040 JIT @ 250-400 MHz (BCM2837B0 1.4 GHz)", "Internal 68040 FPU + MMU (ARMv8 NEON Hardware FP)",
     MiscProcCard::kCompatA1200,
     6, 3, 250, 400, 256, 512, false, false, true, 5195u, 1u,
     "drivers/proc_pistorm32lite_install.adf", "manuals/proc_pistorm32lite_manual.txt",
     "manuals/PiStorm_Emu68_RPi3APlus_Manual.pdf", "drivers/Emu68-pistorm-v1.1.zip",
     "PiStorm32-Lite: 32-bit Efinix Trion FPGA trapdoor accelerator for Amiga 1200 with Raspberry Pi 3A+ (2GB RAM + BCM43455 WiFi), Emu68 68040 JIT, VideoCore IV RTG, and wifipi.device."},
    {219, "pistorm_cd32", "PiStorm32-CD32 (CD32 Rear Expansion Riser + RPi 3A+ 2GB + WiFi)", "PiStorm Team / Michal Schulz (Emu68)", 2023,
     "CD32", "CD32 182-Pin Rear Expansion Riser + Efinix FPGA (RPi 3A+ 2GB)",
     "Emu68 ARM64 MC68040 JIT @ 250-400 MHz (BCM2837B0 1.4 GHz)", "Internal 68040 FPU + MMU (ARMv8 NEON Hardware FP)",
     MiscProcCard::kCompatCD32,
     6, 3, 250, 400, 256, 512, false, false, true, 5195u, 1u,
     "drivers/proc_pistorm_cd32_install.adf", "manuals/proc_pistorm_cd32_manual.txt",
     "manuals/PiStorm_Emu68_RPi3APlus_Manual.pdf", "drivers/Emu68-pistorm-v1.1.zip",
     "PiStorm32-CD32: 32-bit PiStorm expansion riser for Amiga CD32 with Raspberry Pi 3A+ (2GB RAM + BCM43455 WiFi), Emu68 68040 JIT, VideoCore IV RTG, and brcm-sdhc/PiSCSI hard drive."},
    {220, "pistorm_bigbox", "PiStorm3000 / PiStorm4000 (200-Pin CPU Slot + RPi 3A+ 2GB + WiFi)", "PiStorm Team / Michal Schulz (Emu68)", 2023,
     "A3000, A3000T, A3000UX, A3500, A4000, A4000T", "200-Pin CPU Fast Slot Adapter + FPGA (RPi 3A+ 2GB)",
     "Emu68 ARM64 MC68040 JIT @ 250-400 MHz (BCM2837B0 1.4 GHz)", "Internal 68040 FPU + MMU (ARMv8 NEON Hardware FP)",
     static_cast<uint16_t>(MiscProcCard::kCompatA3000 | MiscProcCard::kCompatA4000),
     6, 3, 250, 400, 256, 512, false, false, true, 5195u, 1u,
     "drivers/proc_pistorm_bigbox_install.adf", "manuals/proc_pistorm_bigbox_manual.txt",
     "manuals/PiStorm_Emu68_RPi3APlus_Manual.pdf", "drivers/Emu68-pistorm-v1.1.zip",
     "PiStorm3000 / PiStorm4000: 200-pin CPU slot accelerator for A3000 and A4000 series with Raspberry Pi 3A+ (2GB RAM + BCM43455 WiFi), Emu68 68040 JIT, VideoCore IV RTG, and wifipi.device."},
};

}  // namespace

const MiscProcCardInfo* MiscProcCard::card_info(int card_id) {
  if (card_id < 1 || card_id > kCardCount) return nullptr;
  return &kMiscProcCardTable[card_id - 1];
}

int MiscProcCard::default_pistorm_for_model(bool is_a1000, bool is_a500, bool is_a600,
                                            bool is_a1200, bool is_a2000, bool is_a3000,
                                            bool is_a4000, bool is_cdtv, bool is_cd32) {
  if (is_a600) return 216;                // PiStorm600 (PLCC-68)
  if (is_a1200) return 218;               // PiStorm32-Lite (A1200 150-pin Trapdoor)
  if (is_cd32) return 219;                // PiStorm32-CD32 (CD32 Rear Expansion)
  if (is_a3000 || is_a4000) return 220;   // PiStorm3000 / PiStorm4000 (200-pin CPU Slot)
  if (is_a2000) return 217;               // PiStorm2K (86-pin CPU Slot; 215 Classic also compatible)
  if (is_a1000 || is_a500 || is_cdtv) return 215;  // PiStorm Classic / Rev B (DIP-64)
  return 215;
}

bool MiscProcCard::is_compatible(int card_id, bool is_a1000, bool is_a500, bool is_a600,
                                 bool is_a2000, bool is_cdtv, bool is_cd32,
                                 bool is_a1200, bool is_a3000, bool is_a4000) {
  const auto* inf = card_info(card_id);
  if (!inf) return false;
  uint16_t m = 0;
  if (is_a1000) m |= kCompatA1000;
  if (is_a500)  m |= kCompatA500;
  if (is_a600)  m |= kCompatA600;
  if (is_a1200) m |= kCompatA1200;
  if (is_a2000) m |= kCompatA2000;
  if (is_a3000) m |= kCompatA3000;
  if (is_a4000) m |= kCompatA4000;
  if (is_cdtv)  m |= kCompatCDTV;
  if (is_cd32)  m |= kCompatCD32;
  return (inf->compat_mask & m) != 0;
}

void MiscProcCard::reset(int card_id, int req_mhz, int req_ram_mb, bool fpu_en) {
  const auto* inf = card_info(card_id);
  configured_ = false;
  base_addr_ = 0;
  manuf_id_ = 0;
  prod_id_ = 0;
  if (!inf) {
    card_id_ = 0;
    mhz_ = 7;
    ram_mb_ = 0;
    fpu_enabled_ = false;
    return;
  }
  card_id_ = card_id;
  mhz_ = (req_mhz > 0 && req_mhz <= inf->max_mhz) ? req_mhz : inf->default_mhz;
  if (inf->max_ram_mb == 0) {
    ram_mb_ = 0;
  } else if (req_ram_mb >= 0 && req_ram_mb <= inf->max_ram_mb) {
    ram_mb_ = req_ram_mb;
  } else {
    ram_mb_ = inf->default_ram_mb;
  }
  fpu_enabled_ = fpu_en && (inf->fpu_type != 0);
  manuf_id_ = inf->manuf_id;
  prod_id_ = inf->prod_id;
  if (manuf_id_ == 0) {
    resolve_card_autoconfig_id(inf->manufacturer, inf->name, 8000 + card_id, manuf_id_, prod_id_);
  }
}

void MiscProcCard::set_model_accel_id(uint16_t manuf_id, uint8_t prod_id,
                                      const char* manuf_name, const char* prod_name) {
  if (card_id_ != 0 || manuf_id == 0) return;  // Explicit misc_proc_ card takes precedence
  manuf_id_ = manuf_id;
  prod_id_ = prod_id;
  if (manuf_name) manuf_name_ = manuf_name;
  if (prod_name) prod_name_ = prod_name;
  configured_ = false;
  base_addr_ = 0;
}

bool MiscProcCard::autoconfig_read(uint32_t addr, uint8_t& val) const {
  if ((card_id_ == 0 && manuf_id_ == 0) || configured_ || manuf_id_ == 0) return false;
  return std_autoconfig_read(addr, 0xC1u, prod_id_, 0x00u, manuf_id_, val,
                             0x19940000u | static_cast<uint32_t>(card_id_));
}

bool MiscProcCard::autoconfig_write(uint32_t addr, uint8_t val) {
  if ((card_id_ == 0 && manuf_id_ == 0) || configured_ || manuf_id_ == 0) return false;
  uint32_t off = addr & 0xFFu;
  if (off == 0x48u) {
    base_addr_ = static_cast<uint32_t>(val) << 16;
    configured_ = true;
    return true;
  }
  if (off == 0x4Cu || off == 0x4Eu) {
    base_addr_ = 0;
    configured_ = true;
    return true;
  }
  return true;
}

bool MiscProcCard::mem_read8(uint32_t addr, uint8_t& val) const {
  if ((card_id_ == 0 && manuf_id_ == 0) || !configured_ || base_addr_ == 0) return false;
  if (addr < base_addr_ || addr >= base_addr_ + 0x10000u) return false;
  uint32_t off = addr - base_addr_;
  if (off == 0x00u) { val = static_cast<uint8_t>((manuf_id_ >> 8) & 0xFFu); return true; }
  if (off == 0x01u) { val = static_cast<uint8_t>(manuf_id_ & 0xFFu); return true; }
  if (off == 0x02u) { val = prod_id_; return true; }
  if (off == 0x03u) { val = static_cast<uint8_t>(mhz_); return true; }
  val = 0x00u;
  return true;
}

bool MiscProcCard::mem_write8(uint32_t addr, uint8_t /*val*/) {
  if ((card_id_ == 0 && manuf_id_ == 0) || !configured_ || base_addr_ == 0) return false;
  return (addr >= base_addr_ && addr < base_addr_ + 0x10000u);
}

// ============================================================================
// USB Host Controllers & Serial / Parallel Multi-I/O Expansions (1..18)
// ============================================================================
namespace {

const UsbIoCardInfo kUsbIoCardTable[UsbIoCard::kCardCount] = {
    // 1..6: USB Host Controllers (Poseidon USB + Host-to-Amiga Bridge)
    {1, "thylacine", "Thylacine USB 1.1 Host Controller", "Ambience Creation Technology", 2002,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II", "Cypress SL811HS USB 1.1 Host",
     "1x USB 1.1 Type-A Port (Hub expandable)", "thylacine.device",
     UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     true, false, false, false, 1, 0, 0, 5001u, 1u,
     "drivers/usbio_thylacine_install.adf", "manuals/usbio_thylacine_manual.txt",
     "", "drivers/Thylacine-13.lha",
     "Zorro II USB 1.1 host controller (Cypress SL811HS) supported by the Poseidon USB stack for host mice, keyboards, flash drives, printers, scanners, and Ethernet."},
    {2, "algor", "Algor & Algor Pro USB Controller", "E3B (Michael Boehmer)", 2003,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II", "Philips ISP1161A1 32-bit USB 1.1/2.0 + 512 KB/1 MB Luciferin FlashROM",
     "3x USB Type-A Ports + Clockport", "algorusb.device",
     UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     true, true, false, false, 3, 0, 0, 2145u, 203u,
     "drivers/usbio_algor_install.adf", "manuals/usbio_algor_manual.txt",
     "manuals/al_manual.pdf", "",
     "32-bit Zorro II USB controller with 3 protected USB ports, 512 KB / 1 MB Luciferin FlashROM for cold-boot Poseidon USB mass storage booting, and Clockport (AutoConfig 2145/203)."},
    {3, "deneb", "Deneb Zorro II/III DMA USB 2.0 Controller", "E3B (Michael Boehmer)", 2008,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II / Zorro III DMA Busmaster", "NXP ISP1760 Hi-Speed USB 2.0 (480 Mbps) + 4 MB Luciferin FlashROM + FPGA",
     "3x USB 2.0 Hi-Speed Ports (2 Ext, 1 Int) + Clockport", "denebz2usb.device",
     UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     true, true, false, false, 3, 0, 0, 3643u, 16u,
     "drivers/usbio_deneb_install.adf", "manuals/usbio_deneb_manual.txt",
     "manuals/dnb_manual.pdf", "",
     "Hi-Speed USB 2.0 (480 Mbps) Zorro III Busmaster DMA & Fast Zorro II PIO controller with 4 MB FlashROM (Poseidon USB stack in ROM), 3 USB 2.0 ports, and Clockport (AutoConfig 3643/16)."},
    {4, "highway", "Highway Zorro II USB Controller", "E3B (Michael Boehmer)", 2002,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II", "Philips ISP1161 USB 1.1/2.0 + Optional 512 KB ROMulus FlashROM",
     "4x USB Type-A Ports + High-Speed Clockport + Norway Ethernet Header", "highwayusb.device",
     UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     true, true, false, false, 4, 0, 0, 2145u, 200u,
     "drivers/usbio_highway_install.adf", "manuals/usbio_highway_manual.txt",
     "manuals/hw_manual.pdf", "drivers/NorwayEthernet.lha",
     "Zorro II USB host controller with 4 protected USB ports, 38-pin Norway Ethernet header, high-speed Clockport, and optional 512 KB ROMulus FlashROM (AutoConfig 2145/200)."},
    {5, "subway", "Subway Clockport USB Controller", "E3B (Michael Boehmer)", 2002,
     "A600, A1200, A1500, A2000, A2500, A3000, A4000", "A1200 Clockport ($D80001) / Buddha / VarIO / Highway Clockport", "Philips ISP1161 USB 1.1/2.0 Host",
     "4x USB Type-A Ports", "subwayusb.device",
     UsbIoCard::kCompatA600 | UsbIoCard::kCompatA1200 | UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     true, true, false, false, 4, 0, 0, 2145u, 201u,
     "drivers/usbio_subway_install.adf", "manuals/usbio_subway_manual.txt",
     "manuals/sw_manual.pdf", "",
     "Compact 4-port USB host controller for the A1200 motherboard clockport (or Buddha Flash, VarIO, and Highway clockports) with Poseidon USB stack support."},
    {6, "rapidroad", "RapidRoad USB 2.0 Hi-Speed Controller", "Individual Computers", 2014,
     "A600, A1200, A1500, A2000, A2500, A3000, A4000", "A1200 Clockport ($D80001) & X-Surf 100 Expansion Port", "NXP ISP1763A Hi-Speed USB 2.0 (480 Mbps)",
     "2x USB 2.0 Hi-Speed Type-A Ports", "rapidroad.device",
     UsbIoCard::kCompatA600 | UsbIoCard::kCompatA1200 | UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     true, true, false, false, 2, 0, 0, 4626u, 100u,
     "drivers/usbio_rapidroad_install.adf", "manuals/usbio_rapidroad_manual.txt",
     "", "",
     "Dual-interface Hi-Speed USB 2.0 (480 Mbps) host controller (NXP ISP1763A) for the A1200/Zorro Clockport or X-Surf 100 expansion slot, supported by Poseidon and Sirion USB."},

    // 7..18: Serial & Parallel Multi-I/O Expansions
    {7, "ioblix1200s", "IOBlix 1200s (Clockport Serial)", "RBM Computertechnik", 1999,
     "A1200, A1200HD", "A1200 Clockport + AutoConfig", "Exar ST16C650 UART (32-byte FIFO, 1.5 Mbps, IrDA)",
     "1x High-Speed DB9 RS232 Serial Port + IrDA Header", "ioblixser.device",
     UsbIoCard::kCompatA1200,
     false, true, true, false, 0, 1, 0, 4711u, 2u,
     "drivers/usbio_ioblix1200s_install.adf", "manuals/usbio_ioblix1200s_manual.txt",
     "manuals/IOBlix1200.pdf", "drivers/IOBlix-3715.dms",
     "A1200 clockport high-speed serial interface with ST16C650 UART (up to 1.5 Mbps theoretical speed, 32-byte FIFO, IrDA header, AutoConfig 4711/2)."},
    {8, "ioblix1200p", "IOBlix 1200p (Clockport Parallel)", "RBM Computertechnik", 1999,
     "A1200, A1200HD", "A1200 Clockport + AutoConfig", "ST78C36 EPP/ECP Parallel Controller (16-byte FIFO, 2 Mbps)",
     "1x High-Speed DB25 EPP/ECP Parallel Port", "ioblixpar.device",
     UsbIoCard::kCompatA1200,
     false, true, false, true, 0, 0, 1, 4711u, 3u,
     "drivers/usbio_ioblix1200p_install.adf", "manuals/usbio_ioblix1200p_manual.txt",
     "manuals/IOBlix1200.pdf", "drivers/IOBlix-3715.dms",
     "A1200 clockport high-speed EPP/ECP bidirectional parallel interface (ST78C36, 2 Mbps transfer rate for printers, scanners, and parallel ZIP drives, AutoConfig 4711/3)."},
    {9, "ioblix", "IOBlix Zorro II (4x Serial + 2x Parallel)", "RBM Computertechnik", 1998,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II", "Exar ST16C654 Quad UART (64-byte FIFO) + ST78C36 EPP/ECP Parallel",
     "4x DB9 RS232 Serial (460800 bps) + 1/2x DB25 EPP/ECP Parallel (500 KB/s)", "ioblixser.device",
     UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     false, false, true, true, 0, 4, 2, 4711u, 1u,
     "drivers/usbio_ioblix_install.adf", "manuals/usbio_ioblix_manual.txt",
     "manuals/IOBlix13.pdf", "drivers/IOBlix-3715.dms",
     "Modular Zorro II multi-I/O board with four 460800 bps RS232 serial ports (64-byte FIFO) and one or two 500 KB/s EPP/ECP parallel ports (AutoConfig 4711/1)."},
    {10, "twister2", "Twister 1200 Mk2", "Kato Development", 1999,
     "A1200, A1200HD, A1500, A2000, A2500, A3000, A4000", "A1200 / Z4 / Melody Clockport ($D80001)", "Exar ST16C650 UART (32-byte TX/RX FIFO, Auto Flow Control)",
     "1x High-Speed DB9/DB25 RS232 Serial Port (691200 bps)", "twister.device",
     UsbIoCard::kCompatA1200 | UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     false, true, true, false, 0, 1, 0, 0u, 0u,
     "drivers/usbio_twister2_install.adf", "manuals/usbio_twister2_manual.txt",
     "manuals/TwisterMK2Eng.PDF", "drivers/twister.lha",
     "Redesigned low-interference A1200 clockport high-speed serial card with ST16C650 UART (460800 bps guaranteed, 691200 bps typical, 32-byte TX/RX FIFOs, auto flow control)."},
    {11, "twister", "Twister 1200", "Kato Development", 1998,
     "A1200, A1200HD", "A1200 / Melody 1200 Clockport ($D80001)", "Exar ST16C650 UART (32-byte TX/RX FIFO, Auto Flow Control)",
     "1x High-Speed RS232 Serial Port (460800 bps)", "twister.device",
     UsbIoCard::kCompatA1200,
     false, true, true, false, 0, 1, 0, 0u, 0u,
     "drivers/usbio_twister_install.adf", "manuals/usbio_twister_manual.txt",
     "manuals/twister_install.PDF", "drivers/twister.lha",
     "Original Kato Development Twister 1200 clockport serial interface with ST16C650 UART (460800 bps, 32-byte FIFO, hardware flow control)."},
    {12, "vario", "VarIO (Zorro II & Clockport Serial + Parallel)", "Individual Computers", 2001,
     "A1200, A1200HD, A1500, A2000, A2500, A3000, A4000", "Zorro II / Buddha 26-pin / A1200 Clockport", "16C550/16C650 UART (16-byte FIFO) + ECP Parallel (16-byte FIFO)",
     "1x DB9 RS232/MIDI Serial (460800 bps) + 1x DB25 ECP Parallel + Clockport", "vario.device",
     UsbIoCard::kCompatA1200 | UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     false, true, true, true, 0, 1, 1, 4626u, 7u,
     "drivers/usbio_vario_install.adf", "manuals/usbio_vario_manual.txt",
     "manuals/Vario-Manual-english.pdf", "drivers/vario.lha",
     "Three-way installable (Zorro II slot, Buddha/X-Surf 26-pin header, or A1200 clockport) high-speed serial (460800 bps, MIDI) and ECP parallel card with Subway clockport (AutoConfig 4626/7)."},
    {13, "silversurfer", "Silver Surfer Clockport Serial", "Individual Computers", 1999,
     "A600, A1200, A1200HD, A1500, A2000, A2500, A3000, A4000", "A1200 / A600 / Buddha / Z4 Clockport ($D80001)", "CMD 16C550 UART (16-byte FIFO, 460800 bps, MIDI)",
     "1x DB25 RS232 / MIDI Serial Port (460800 bps)", "silversurfer.device",
     UsbIoCard::kCompatA600 | UsbIoCard::kCompatA1200 | UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     false, true, true, false, 0, 1, 0, 0u, 0u,
     "drivers/usbio_silversurfer_install.adf", "manuals/usbio_silversurfer_manual.txt",
     "", "drivers/silver04.lha",
     "Flat-profile A1200/A600/Buddha clockport high-speed serial interface with California Microdevices 16C550 UART (460800 bps, 16-byte FIFO, MIDI compatible)."},
    {14, "hypercom4plus", "HyperCom 4 Plus (4x Serial + 2x Parallel)", "Individual Computers / VMC Harald Frank", 1998,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II", "2x Exar ST16C552 Dual UART + Dual Bidirectional Parallel (32-byte FIFO)",
     "4x DB9/DB25 RS232 Serial (460800 bps) + 2x DB25 Parallel (500 KB/s)", "hypercom4.device",
     UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     false, false, true, true, 0, 4, 2, 5001u, 7u,
     "drivers/usbio_hypercom4plus_install.adf", "manuals/usbio_hypercom4plus_manual.txt",
     "", "drivers/hypercom298.lha",
     "Zorro II multi-I/O board with two Exar ST16C552 chips providing four 460800 bps RS232 serial ports and two 500 KB/s bidirectional DB25 parallel ports (AutoConfig 5001/6,7)."},
    {15, "hypercomplus", "HyperCom 3 Plus (2x Serial + 1x Parallel)", "Individual Computers / VMC Harald Frank", 1998,
     "A1200, A1200HD, A1500, A2000, A2500, A3000, A4000", "A1200 Clockport / Buddha 26-pin / Zorro II", "Exar ST16C552 Dual UART + Bidirectional Parallel (32-byte FIFO)",
     "2x RS232 Serial (1x DB9, 1x DB25 @ 460800 bps) + 1x DB25 Parallel (500 KB/s)", "hypercom3.device",
     UsbIoCard::kCompatA1200 | UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     false, true, true, true, 0, 2, 1, 5001u, 6u,
     "drivers/usbio_hypercomplus_install.adf", "manuals/usbio_hypercomplus_manual.txt",
     "", "drivers/hypercom298.lha",
     "Clockport and Zorro II multi-I/O card with Exar ST16C552 chip providing two 460800 bps RS232 serial ports and one 500 KB/s bidirectional DB25 parallel port (AutoConfig 5001/6,7)."},
    {16, "ioextender", "GVP IOExtender (2x Serial + Parallel + MIDI)", "Great Valley Products (GVP)", 1993,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II", "Exar ST16C552 Dual UART (16-byte FIFO, 614400 bps) + Parallel + MIDI",
     "2x Buffered DB9 RS232 Serial (614400 bps) + 1x DB25 Parallel + MIDI Sub-Port", "gvpsers.device",
     UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     false, false, true, true, 0, 2, 1, 2017u, 11u,
     "drivers/usbio_ioextender_install.adf", "manuals/usbio_ioextender_manual.txt",
     "manuals/GVP_IOExtender.pdf", "drivers/gvpio1.dms",
     "GVP Zorro II multi-I/O board with ST16C552 dual buffered DB9 serial ports (up to 614400 bps), DB25 parallel port, and MIDI sub-port (AutoConfig 2017/11)."},
    {17, "a2232", "Commodore A2232 (7-Port Intelligent Serial)", "Commodore", 1990,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II", "MOS 65CE02 @ 3.58 MHz + 16 KB Shared SRAM + 7x 6551 ACIA",
     "7x 8-pin Mini-DIN / DB25 RS232 Serial Ports (Null-Modem Jumper Selectable)", "serial.device",
     UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     false, false, true, false, 0, 7, 0, 514u, 70u,
     "drivers/usbio_a2232_install.adf", "manuals/usbio_a2232_manual.txt",
     "", "drivers/A2232-3311.dms",
     "Commodore Zorro II 7-port intelligent serial subsystem with dedicated 3.58 MHz 65CE02 processor and 16 KB dual-ported SRAM (AutoConfig 514/69,70)."},
    {18, "multiface3", "MultiFaceCard 3 (MFC III)", "BSC / Alfa Data", 1993,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II", "Motorola MC68681P DUART (7.3728 MHz, 115200 bps) + MC68230 PI/T Parallel",
     "2x RS232 Serial Ports (DB9 + DB25) + 1/2x Bidirectional DB25 Parallel Ports", "duart.device",
     UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     false, false, true, true, 0, 2, 2, 2092u, 18u,
     "drivers/usbio_multiface3_install.adf", "manuals/usbio_multiface3_manual.txt",
     "manuals/SerialMasterMFC.pdf", "drivers/MFC31.dms",
     "BSC / Alfa Data Zorro II multi-I/O card with 7.3728 MHz MC68681P DUART (two 115200 bps serial ports) and MC68230 PI/T parallel controller (AutoConfig 2092/18)."},
    {19, "zz9000usb", "MNT ZZ9000 USB 2.0 Host Controller", "MNT Research / Blitter Studio", 2020,
     "A500, A500+, A1500, A2000, A2500, A3000, A4000", "Zorro II / Zorro III & A500 ZZ9500CX", "Zynq-7020 USB 2.0 OTG Host + ARM Proxy (Poseidon & Mass Storage)",
     "1x USB 2.0 Type-A Port + microSD Slot", "zzusbhw.device",
     UsbIoCard::kCompatA500 | UsbIoCard::kCompatA2000 | UsbIoCard::kCompatA3000 | UsbIoCard::kCompatA4000,
     true, false, false, false, 1, 0, 0, 28014u, 4u,
     "drivers/usbio_mnt_zz9000_install.adf", "manuals/usbio_mnt_zz9000_manual.txt",
     "manuals/ZZ9000_Manual_R4.pdf", "drivers/zz9000-drivers-v2.9.1.lha",
     "MNT ZZ9000 USB 2.0 Host Controller (zzusbhw.device) for Poseidon USB stack and USB mass storage drives (Manuf 28014 / $6D6E)."},
};

}  // namespace

const UsbIoCardInfo* UsbIoCard::card_info(int card_id) {
  if (card_id < 1 || card_id > kCardCount) return nullptr;
  return &kUsbIoCardTable[card_id - 1];
}

bool UsbIoCard::is_compatible(int card_id, bool is_a600, bool is_a1200,
                              bool is_a2000, bool is_a3000, bool is_a4000,
                              bool is_a500_series) {
  const auto* inf = card_info(card_id);
  if (!inf) return false;
  uint16_t m = 0;
  if (is_a500_series) m |= kCompatA500;
  if (is_a600)  m |= kCompatA600;
  if (is_a1200) m |= kCompatA1200;
  if (is_a2000) m |= kCompatA2000;
  if (is_a3000) m |= kCompatA3000;
  if (is_a4000) m |= kCompatA4000;
  return (inf->compat_mask & m) != 0;
}

void UsbIoCard::reset(int card_id) {
  const auto* inf = card_info(card_id);
  if (!inf) {
    card_id_ = 0;
    configured_ = false;
    base_addr_ = 0;
    std::memset(regs_, 0, sizeof(regs_));
    return;
  }
  card_id_ = card_id;
  configured_ = (inf->manuf_id == 0);  // Clockport-only cards are immediately active at $D80000
  base_addr_ = (inf->manuf_id == 0) ? 0x00D80000u : 0;
  std::memset(regs_, 0, sizeof(regs_));
  usb_lba_ = 0;
  usb_buf_pos_ = 0;
  if (inf->is_usb) {
    // ISP1161 / ISP1760 / ISP1763 / SL811HS Chip ID & Root Hub Status:
    // Reg $00..$03: "USB2" / Chip ID signature, Reg $04: Port count, Reg $05: Root Hub Connected bitmap
    regs_[0x00] = (card_id == 3 || card_id == 6) ? 0x17 : (card_id == 1 ? 0x81 : 0x11);
    regs_[0x01] = (card_id == 3) ? 0x60 : (card_id == 6 ? 0x63 : (card_id == 1 ? 0x10 : 0x61));
    regs_[0x02] = 0x20;  // USB 2.0 / 1.1 compliant
    regs_[0x03] = static_cast<uint8_t>(inf->usb_ports);
    regs_[0x04] = 0x01u | (usb_storage_.empty() ? 0x00u : 0x02u);  // Port 1=Host HID, Port 2=Mass Storage
  } else {
    // 16C550 / 16C650 / 16C654 UART & Parallel default ready state:
    regs_[0x02] = 0x01;  // IIR: No interrupt pending
    regs_[0x05] = 0x60;  // LSR: THR Empty (0x20) | TEMT Transmitter Empty (0x40)
    regs_[0x06] = 0xB0;  // MSR: CTS | DSR | DCD asserted
    regs_[0x11] = 0xDF;  // Parallel status: /BUSY high (ready), /ACK high, SEL high
  }
}

bool UsbIoCard::attach_usb_storage(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  usb_storage_.assign(std::istreambuf_iterator<char>(in), {});
  if (usb_storage_.empty()) return false;
  if (usb_storage_.size() % 512u != 0) {
    usb_storage_.resize(((usb_storage_.size() + 511u) / 512u) * 512u, 0);
  }
  usb_storage_path_ = path;
  if (is_usb()) regs_[0x04] |= 0x02u;  // Port 2 Mass Storage device connected
  return true;
}

void UsbIoCard::update_usb_hid(int dx, int dy, uint8_t buttons, uint8_t last_key) {
  hid_dx_ = static_cast<int8_t>(std::clamp(dx, -127, 127));
  hid_dy_ = static_cast<int8_t>(std::clamp(dy, -127, 127));
  hid_buttons_ = buttons;
  if (last_key != 0) hid_key_ = last_key;
}

void UsbIoCard::queue_serial_rx(const std::string& data) {
  serial_rx_ += data;
  if (serial_rx_pos_ < serial_rx_.size()) {
    regs_[0x05] |= 0x01u;  // LSR bit 0: Data Ready (DR)
  }
}

bool UsbIoCard::autoconfig_read(uint32_t addr, uint8_t& val) const {
  const auto* inf = info();
  if (!enabled() || configured_ || !inf || inf->manuf_id == 0) return false;
  return std_autoconfig_read(addr, 0xC1u, inf->prod_id, 0x00u, inf->manuf_id, val,
                             0x0100u | static_cast<uint32_t>(card_id_ & 0xFF));
}

bool UsbIoCard::autoconfig_write(uint32_t addr, uint8_t val) {
  const auto* inf = info();
  if (!enabled() || configured_ || !inf || inf->manuf_id == 0) return false;
  uint32_t off = addr & 0xFFFFu;
  if (off == 0x4A) {
    base_addr_ = (base_addr_ & 0x00FF0000u) | (static_cast<uint32_t>(val & 0xF0u) << 12);
    return true;
  }
  if (off == 0x48) {
    base_addr_ = (static_cast<uint32_t>(val) << 16) | (base_addr_ & 0x000F0000u);
    if ((base_addr_ & 0xFFFF0000u) == (static_cast<uint32_t>(val) << 16)) {
      base_addr_ = static_cast<uint32_t>(val) << 16;
    }
    configured_ = true;
    return true;
  }
  if (off == 0x4C) {
    configured_ = true;
    base_addr_ = 0;
    return true;
  }
  return true;
}

uint8_t UsbIoCard::reg_read8(uint32_t off) {
  const auto* inf = info();
  if (!inf) return 0xFF;
  if (inf->is_usb) {
    uint32_t r = off & 0xFFu;
    if (r == 0x04) return 0x01u | (usb_storage_.empty() ? 0x00u : 0x02u);
    if (r == 0x10) return hid_buttons_;
    if (r == 0x11) { uint8_t v = static_cast<uint8_t>(hid_dx_); hid_dx_ = 0; return v; }
    if (r == 0x12) { uint8_t v = static_cast<uint8_t>(hid_dy_); hid_dy_ = 0; return v; }
    if (r == 0x13) { uint8_t v = hid_key_; hid_key_ = 0; return v; }
    if (r == 0x20) {  // USB Mass Storage 512-byte sector data port
      size_t byte_idx = static_cast<size_t>(usb_lba_) * 512u + usb_buf_pos_;
      uint8_t b = (byte_idx < usb_storage_.size()) ? usb_storage_[byte_idx] : 0;
      usb_buf_pos_ = static_cast<uint16_t>((usb_buf_pos_ + 1u) & 511u);
      return b;
    }
    return regs_[r];
  }
  // Serial / Parallel Multi-I/O (16C550 / 16C650 / 16C654 / MC68681 + EPP/ECP Parallel)
  uint32_t r = off & 0x1Fu;
  if (r == 0x00 && (regs_[0x03] & 0x80u) == 0) {  // RBR: Receive Buffer Register
    if (serial_rx_pos_ < serial_rx_.size()) {
      uint8_t b = static_cast<uint8_t>(serial_rx_[serial_rx_pos_++]);
      if (serial_rx_pos_ >= serial_rx_.size()) {
        serial_rx_.clear();
        serial_rx_pos_ = 0;
        regs_[0x05] &= ~0x01u;
      }
      return b;
    }
    regs_[0x05] &= ~0x01u;
    return 0;
  }
  if (r == 0x05) {  // LSR: Line Status Register (TX empty + RX ready if queued)
    uint8_t lsr = 0x60u;
    if (serial_rx_pos_ < serial_rx_.size()) lsr |= 0x01u;
    return lsr;
  }
  if (r == 0x06) return 0xB0u;  // MSR: CTS + DSR + DCD
  if (r == 0x11) return 0xDFu;  // Parallel Status: Ready (/BUSY=1, /ACK=1, SEL=1)
  return regs_[r];
}

void UsbIoCard::reg_write8(uint32_t off, uint8_t val) {
  const auto* inf = info();
  if (!inf) return;
  if (inf->is_usb) {
    uint32_t r = off & 0xFFu;
    regs_[r] = val;
    if (r >= 0x18 && r <= 0x1B) {
      int shift = (0x1B - static_cast<int>(r)) * 8;
      usb_lba_ = (usb_lba_ & ~(0xFFu << shift)) | (static_cast<uint32_t>(val) << shift);
      usb_buf_pos_ = 0;
    } else if (r == 0x20) {
      size_t byte_idx = static_cast<size_t>(usb_lba_) * 512u + usb_buf_pos_;
      if (byte_idx < usb_storage_.size()) usb_storage_[byte_idx] = val;
      usb_buf_pos_ = static_cast<uint16_t>((usb_buf_pos_ + 1u) & 511u);
    } else if (r == 0x30) {  // USB Printer / CDC-ACM TX port
      if (parallel_tx_.size() < 65536u) parallel_tx_.push_back(static_cast<char>(val));
    }
    return;
  }
  uint32_t r = off & 0x1Fu;
  if (r == 0x00 && (regs_[0x03] & 0x80u) == 0) {  // THR: Transmit Holding Register
    if (serial_tx_.size() < 65536u) serial_tx_.push_back(static_cast<char>(val));
    return;
  }
  if (r == 0x10) {  // Parallel Data Register
    if (parallel_tx_.size() < 65536u) parallel_tx_.push_back(static_cast<char>(val));
  }
  regs_[r] = val;
}

bool UsbIoCard::mem_read8(uint32_t addr, uint8_t& val) {
  if (!enabled()) return false;
  const auto* inf = info();
  if (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x10000u) {
    uint32_t off = addr - base_addr_;
    // On E3B Algor/Deneb/Highway, offset $8000..$FFFF exposes the Luciferin/ROMulus FlashROM signature
    if (inf->is_usb && off >= 0x8000u) {
      const char* sig = (card_id_ == 3) ? "DENEB Luciferin FlashROM Poseidon USB v4.5"
                      : (card_id_ == 2) ? "ALGOR Luciferin FlashROM Poseidon USB v4.5"
                      : (card_id_ == 4) ? "HIGHWAY ROMulus FlashROM Poseidon USB v4.5"
                                        : "THYLACINE Poseidon USB Host Controller";
      size_t slen = std::strlen(sig);
      size_t idx = (off - 0x8000u);
      val = (idx < slen) ? static_cast<uint8_t>(sig[idx]) : 0xFFu;
      return true;
    }
    val = reg_read8(off >> 1);
    return true;
  }
  if (inf && inf->has_clockport && addr >= 0x00D80000u && addr < 0x00DA0000u) {
    uint32_t off = (addr - 0x00D80000u) >> 2;
    val = reg_read8(off);
    return true;
  }
  return false;
}

bool UsbIoCard::mem_write8(uint32_t addr, uint8_t val) {
  if (!enabled()) return false;
  const auto* inf = info();
  if (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x10000u) {
    uint32_t off = addr - base_addr_;
    reg_write8(off >> 1, val);
    return true;
  }
  if (inf && inf->has_clockport && addr >= 0x00D80000u && addr < 0x00DA0000u) {
    uint32_t off = (addr - 0x00D80000u) >> 2;
    reg_write8(off, val);
    return true;
  }
  return false;
}

// ============================================================================
// All 24 Second Processor / PC / Macintosh / Atari / C64 / Transputer
// Bridgeboards from https://amiga.resource.cx/dir/bridge
// ============================================================================

namespace {

constexpr uint16_t kBrA1k  = BridgeBoardCard::kCompatA1000;
constexpr uint16_t kBrA500 = BridgeBoardCard::kCompatA500 | BridgeBoardCard::kCompatA500Plus;
constexpr uint16_t kBrA600 = BridgeBoardCard::kCompatA600;
constexpr uint16_t kBrA2k  = BridgeBoardCard::kCompatA2000;
constexpr uint16_t kBrZ2   = BridgeBoardCard::kCompatA2000 | BridgeBoardCard::kCompatA3000 | BridgeBoardCard::kCompatA4000;
constexpr uint16_t kBrAll  = BridgeBoardCard::kCompatAll;

static const BridgeBoardInfo kBridgeBoardTable[BridgeBoardCard::kCardCount] = {
    // 1. Roßmöller Handshake 386si
    {1, "386si", "Handshake 386si", "Rossmoeller Handshake", 1990,
     "A2000, A3000, A4000 (A2088XT ISA Upgrade)", "ISA / Zorro II (A2088XT)",
     "Intel 80386SX @ 16 MHz + 16 KB Cache", "IBM PC/AT (386SX + up to 8 MB RAM)",
     kBrZ2, 0, 16, 8192, true, 513, 1,
     "drivers/bridge_386si_install.adf", "manuals/bridge_386si_manual.txt",
     "manuals/A2088XT.pdf", "drivers/CBM-AmigaJanus21-3683.dms",
     "https://amiga.resource.cx/exp/386si"},

    // 2. Commodore A1060 Sidecar
    {2, "a1060", "A1060 Sidecar", "Commodore", 1986,
     "A1000 (Side Expansion Port)", "A1000 Side Expansion + 3x XT ISA",
     "Intel 8088 @ 4.77 MHz + 8087 FPU", "IBM PC/XT (512 KB RAM + 128 KB Janus Dual-Port)",
     kBrA1k, 0, 5, 512, true, 513, 1,
     "drivers/bridge_a1060_install.adf", "manuals/bridge_a1060_manual.txt",
     "manuals/A1060.pdf", "drivers/CBM-AmigaJanus21-3683.dms",
     "https://amiga.resource.cx/exp/a1060"},

    // 3. Commodore A2088T Bridgeboard
    {3, "a2088t", "A2088T Bridgeboard", "Commodore", 1990,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II + XT ISA",
     "NEC V20 @ 4.77 / 7.15 / 9.54 MHz", "IBM PC/XT Turbo (640 KB RAM + Shared Amiga Floppy + Janus)",
     kBrZ2, 0, 10, 640, true, 513, 1,
     "drivers/bridge_a2088t_install.adf", "manuals/bridge_a2088t_manual.txt",
     "manuals/A2088-A2286.pdf", "drivers/CBM-PCInstall-334.dms",
     "https://amiga.resource.cx/exp/a2088t"},

    // 4. Commodore A2088XT Bridgeboard
    {4, "a2088xt", "A2088XT Bridgeboard", "Commodore", 1986,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II + XT ISA (513/1)",
     "Intel 8088 @ 4.77 MHz + 8087 FPU", "IBM PC/XT (512 KB RAM + CGA/MDA + 128 KB Janus)",
     kBrZ2, 0, 5, 512, true, 513, 1,
     "drivers/bridge_a2088xt_install.adf", "manuals/bridge_a2088xt_manual.txt",
     "manuals/A2088XT.pdf", "drivers/A2088Turbo.lha",
     "https://amiga.resource.cx/exp/a2088xt"},

    // 5. Commodore A2286AT Bridgeboard
    {5, "a2286at", "A2286AT Bridgeboard", "Commodore", 1989,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II + 16-bit AT ISA (513/2)",
     "Intel 80286 @ 8 MHz + 80287 FPU", "IBM PC/AT (1 MB RAM + 1.44M Floppy + CGA/MDA + Janus)",
     kBrZ2, 0, 8, 1024, true, 513, 2,
     "drivers/bridge_a2286at_install.adf", "manuals/bridge_a2286at_manual.txt",
     "manuals/A2088-A2286.pdf", "drivers/CBM-AmigaJanus21-3683.dms",
     "https://amiga.resource.cx/exp/a2286at"},

    // 6. Commodore A2386SX Bridgeboard
    {6, "a2386sx", "A2386SX Bridgeboard", "Commodore", 1991,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II + 16-bit AT ISA (513/103)",
     "Intel 80386SX @ 25 MHz + 80387SX FPU", "IBM PC/AT 386SX (8 MB ZIP RAM + Shared Amiga Floppy + Janus)",
     kBrZ2, 0, 25, 8192, true, 513, 103,
     "drivers/bridge_a2386sx_install.adf", "manuals/bridge_a2386sx_manual.txt",
     "manuals/A2088-A2286.pdf", "drivers/CBM-AmigaJanus21-3683.dms",
     "https://amiga.resource.cx/exp/a2386sx"},

    // 7. QuesTronix A64
    {7, "a64", "A64 C64 Interface", "QuesTronix", 1990,
     "All Amigas (Parallel Port)", "Amiga Parallel Port + IEC Serial",
     "MOS 6510 / SID / VIC-II Bridge", "Commodore 64 (IEC 1541 Disk/Printer Bridge + 6510 Monitor)",
     kBrAll, 3, 1, 64, false, 0, 0,
     "drivers/bridge_a64_install.adf", "manuals/bridge_a64_manual.txt",
     "", "drivers/TheA64Package.lha",
     "https://amiga.resource.cx/exp/a64"},

    // 8. ReadySoft A-Max & A-Max II
    {8, "amax", "A-Max / A-Max II", "ReadySoft", 1989,
     "All Amigas (Floppy Port / Zorro II)", "External Floppy Port / Zorro II",
     "Host 680x0 + Dual 64K/128K Mac ROMs", "Apple Macintosh 128K / Plus / SE (System 6.0.x)",
     kBrAll, 1, 7, 1024, false, 0, 0,
     "drivers/bridge_amax_install.adf", "manuals/bridge_amax_manual.txt",
     "", "",
     "https://amiga.resource.cx/exp/amax"},

    // 9. ReadySoft A-Max II Plus & IV
    {9, "amax2", "A-Max II Plus / A-Max IV", "ReadySoft", 1992,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II (8448/1)",
     "Host 680x0 + 256K Mac ROMs + SCC", "Apple Macintosh Plus / IIx (System 7 + AppleTalk + Mac Floppy)",
     kBrZ2, 1, 25, 4096, true, 8448, 1,
     "drivers/bridge_amax2_install.adf", "manuals/bridge_amax2_manual.txt",
     "", "",
     "https://amiga.resource.cx/exp/amax2"},

    // 10. MLC Amtari
    {10, "amtari", "Amtari Atari ST Board", "MLC", 1993,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II",
     "Host 68020/030 MMU + TOS 2.06 ROMs", "Atari ST / Mega ST (640x400 Mono / 320x200x16 + 5x Partitions)",
     kBrZ2, 2, 16, 4096, false, 2048, 10,
     "drivers/bridge_amtari_install.adf", "manuals/bridge_amtari_manual.txt",
     "manuals/Amtari.pdf", "drivers/Amtari-202.dms",
     "https://amiga.resource.cx/exp/amtari"},

    // 11. Vortex Computersysteme ATonce
    {11, "atonce", "ATonce 286", "Vortex Computersysteme", 1990,
     "A500, A500+, A1500, A2000, A2500", "68000 Socket / Zorro II Adapter",
     "Intel 80286 @ 7.2 MHz", "IBM PC/AT (Uses Shared Amiga RAM + CGA/Hercules/T3100)",
     kBrA500 | kBrA2k, 0, 7, 512, false, 8215, 1,
     "drivers/bridge_atonce_install.adf", "manuals/bridge_atonce_manual.txt",
     "manuals/AToncePlus.pdf", "drivers/ATOnce-300.dms",
     "https://amiga.resource.cx/exp/atonce"},

    // 12. Vortex Computersysteme ATonce Plus
    {12, "atonceplus", "ATonce Plus 286", "Vortex Computersysteme", 1991,
     "A500, A500+, A1500, A2000, A2500", "68000 Socket + Gary Adapter",
     "AMD N80C286 @ 16 MHz + P80C287 FPU", "IBM PC/AT (512 KB Onboard RAM + up to 8 MB Extended + VGA/CGA)",
     kBrA500 | kBrA2k, 0, 16, 512, true, 8215, 2,
     "drivers/bridge_atonceplus_install.adf", "manuals/bridge_atonceplus_manual.txt",
     "manuals/AToncePlus.pdf", "drivers/AToncePlus-300.dms",
     "https://amiga.resource.cx/exp/atonceplus"},

    // 13. Spirit Technology AX-S for A2000
    {13, "axs2000", "AX-S for A2000", "Spirit Technology", 1990,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II + 16-bit ISA (2034/5)",
     "Zorro-to-ISA Bus Bridge (axs.resource)", "IBM PC 8/16-bit ISA Expansion Bridge (IDE/MFM HD + ADC)",
     kBrZ2, 0, 8, 512, false, 2034, 5,
     "drivers/bridge_axs2000_install.adf", "manuals/bridge_axs2000_manual.txt",
     "", "",
     "https://amiga.resource.cx/exp/axs2000"},

    // 14. Maxon Computer Chamäleon
    {14, "chamaleon", "Chamaleon Atari ST", "Maxon Computer", 1991,
     "All Amigas (External Floppy Port)", "External Floppy Port (2x TOS ROMs)",
     "Host 680x0 + Atari TOS 1.2/1.4 ROMs", "Atari ST (Up to 8 Concurrent TOS Environments + Overtake Mode)",
     kBrAll, 2, 8, 1024, false, 0, 0,
     "drivers/bridge_chamaleon_install.adf", "manuals/bridge_chamaleon_manual.txt",
     "", "",
     "https://amiga.resource.cx/exp/chamaleon"},

    // 15. Mark Tomlinson Crosslink
    {15, "crosslink", "Crosslink ISA Bridge", "Mark Tomlinson", 1993,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II + 16-bit ISA",
     "Zorro-to-ISA Bridge (xlide.device)", "IBM PC 16-bit ISA Bridge (Autoboot IDE RDB + NE1000/NE2000 SANA-II)",
     kBrZ2, 0, 14, 512, false, 2011, 15,
     "drivers/bridge_crosslink_install.adf", "manuals/bridge_crosslink_manual.txt",
     "", "",
     "https://amiga.resource.cx/exp/crosslink"},

    // 16. Utilities Unlimited Emplant
    {16, "emplant", "EMPLANT Deluxe (Mac/PC)", "Utilities Unlimited", 1993,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II (2171/21 & 2171/32)",
     "Multi-OS Hardware Bridge + e586DX PC", "Apple Macintosh Quadra/IIci & e586DX PC (SCC 8530 + SCSI + 512 KB)",
     kBrZ2, 1, 33, 4096, true, 2171, 21,
     "drivers/bridge_emplant_install.adf", "manuals/bridge_emplant_manual.txt",
     "manuals/Emplant.pdf", "drivers/Emplant-14.dms",
     "https://amiga.resource.cx/exp/emplant"},

    // 17. Vortex Golden Gate 386SX & 486SLC & 486SLC2
    {17, "goldengate", "Golden Gate 386SX / 486SLC2", "Vortex Computersysteme", 1993,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II + 16-bit ISA (8215/9)",
     "IBM/Cyrix 80486SLC2 @ 50 MHz + 387SX", "IBM PC/AT 486 (16 MB SIMM RAM + 1 KB Cache + 82077AA HD Floppy)",
     kBrZ2, 0, 50, 16384, true, 8215, 9,
     "drivers/bridge_goldengate_install.adf", "manuals/bridge_goldengate_manual.txt",
     "", "drivers/GoldenGate486-13127.dms",
     "https://amiga.resource.cx/exp/goldengate"},

    // 18. Software Results Enterprises Golden Gate 2+
    {18, "goldengate2", "Golden Gate 2+ ISA Bridge", "Software Results Ent.", 1994,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II + Buffered ISA (2150/1)",
     "Buffered Zorro-to-ISA Bridge", "IBM PC ISA Bus Bridge (ibmIDE.device + 4x Serial + NE2000 SANA-II)",
     kBrZ2, 0, 16, 1024, false, 2150, 1,
     "drivers/bridge_goldengate2_install.adf", "manuals/bridge_goldengate2_manual.txt",
     "", "drivers/GoldenGate2plus-12.dms",
     "https://amiga.resource.cx/exp/goldengate2"},

    // 19. MacroSystem Medusa (v1 / v2)
    {19, "medusa", "Medusa v1 / v2 Atari ST/TT", "MacroSystem", 1990,
     "A1000, A500, A500+, A1500, A2000, A2500, A3000, A4000", "Zorro II / Side Expansion",
     "Host 68000/020/030 + Dual Atari TOS ROMs", "Atari ST / STE / TT (High-Res 640x400 Mono & Color TOS)",
     kBrA1k | kBrA500 | kBrZ2, 2, 16, 4096, false, 2203, 1,
     "drivers/bridge_medusa_install.adf", "manuals/bridge_medusa_manual.txt",
     "manuals/Medusa_20.pdf", "",
     "https://amiga.resource.cx/exp/medusa"},

    // 20. Sang Computersysteme MegaLink Interface
    {20, "megalink", "MegaLink Transputer 01/02", "Sang Computersysteme", 1989,
     "A1500, A2000, A2500", "Zorro II + XT ISA",
     "4x Inmos T800 / T425 @ 25 MHz + FPU", "Inmos Transputer Array (Helios OS + up to 16 MB Local 32-bit RAM)",
     kBrA2k, 4, 25, 4096, true, 2001, 20,
     "drivers/bridge_megalink_install.adf", "manuals/bridge_megalink_manual.txt",
     "", "",
     "https://amiga.resource.cx/exp/megalink"},

    // 21. Great Valley Products GVP PC 286
    {21, "pc286", "GVP PC 286", "Great Valley Products", 1992,
     "A500, A500+ (GVP A530 / HD8+ Mini-Slot)", "GVP Mini-Slot",
     "AMD 80286 @ 16 MHz + 80C287 FPU", "IBM PC/AT (512 KB PC RAM + Shared Amiga RAM + VGA/EGA/CGA/Hercules)",
     kBrA500, 0, 16, 512, true, 2017, 28,
     "drivers/bridge_pc286_install.adf", "manuals/bridge_pc286_manual.txt",
     "manuals/PC286.pdf", "drivers/PC286-232.dms",
     "https://amiga.resource.cx/exp/pc286"},

    // 22. Kolff Computer Supplies Power PC Board
    {22, "powerpc", "KCS Power PC Board", "Kolff Computer Supplies", 1990,
     "A500, A500+, A1500, A2000, A2500", "Trapdoor Slot / Zorro II (767/0)",
     "NEC V30 (uPD70116) @ 10 MHz", "IBM PC/XT/AT (704 KB RAM + CGA/Hercules + Hard Disk Support)",
     kBrA500 | kBrA2k, 0, 10, 704, false, 767, 0,
     "drivers/bridge_powerpc_install.adf", "manuals/bridge_powerpc_manual.txt",
     "", "drivers/PowerPC-45.dms",
     "https://amiga.resource.cx/exp/powerpc"},

    // 23. Kolff Computer Supplies Power PC Board Plus
    {23, "powerpcplus", "KCS Power PC Board Plus", "Kolff Computer Supplies", 1991,
     "A500, A500+, A600, A1500, A2000, A2500, A3000, A4000", "Trapdoor / A600 / Zorro II (767/0)",
     "NEC V30 (uPD70116) @ 10 MHz + RTC", "IBM PC/XT/AT (1 MB Onboard RAM: 704 KB Conventional + EMS + RTC)",
     kBrA500 | kBrA600 | kBrZ2, 0, 10, 1024, false, 767, 0,
     "drivers/bridge_powerpcplus_install.adf", "manuals/bridge_powerpcplus_manual.txt",
     "", "drivers/PowerPC-45.dms",
     "https://amiga.resource.cx/exp/powerpcplus"},

    // 24. HiQ Siamese System
    {24, "siamese", "Siamese System Bridge", "HiQ Limited", 1996,
     "All Amigas (ISA / Serial / Ethernet Bridge)", "PC ISA + Serial / Parallel / TCP-IP",
     "Host PC Bridge (Siamese RTG / FS)", "Amiga-to-PC Integration (Shared Hard Disks, CD-ROM, RTG, Mouse/Kbd)",
     kBrAll, 0, 66, 8192, true, 0, 0,
     "drivers/bridge_siamese_install.adf", "manuals/bridge_siamese_manual.txt",
     "", "",
     "https://amiga.resource.cx/exp/siamese"},
};

std::string upper_ascii_str(std::string s) {
  for (char& ch : s) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
  return s;
}

std::string trim_str(std::string s) {
  while (!s.empty() && static_cast<unsigned char>(s.front()) <= 0x20) s.erase(s.begin());
  while (!s.empty() && static_cast<unsigned char>(s.back()) <= 0x20) s.pop_back();
  return s;
}

}  // namespace

const BridgeBoardInfo* BridgeBoardCard::card_info(int card_id) {
  if (card_id < 1 || card_id > kCardCount) return nullptr;
  return &kBridgeBoardTable[card_id - 1];
}

bool BridgeBoardCard::is_compatible(int card_id, bool is_a1000, bool is_a500, bool is_a500_plus,
                                    bool is_a600, bool is_a1200, bool is_a2000,
                                    bool is_a3000, bool is_a4000, bool is_cdtv, bool is_cd32) {
  const auto* inf = card_info(card_id);
  if (!inf) return false;
  uint16_t m = inf->compat_mask;
  if (is_a1000 && (m & kCompatA1000)) return true;
  if (is_a500 && (m & kCompatA500)) return true;
  if (is_a500_plus && (m & kCompatA500Plus)) return true;
  if (is_a600 && (m & kCompatA600)) return true;
  if (is_a1200 && (m & kCompatA1200)) return true;
  if (is_a2000 && (m & kCompatA2000)) return true;
  if (is_a3000 && (m & kCompatA3000)) return true;
  if (is_a4000 && (m & kCompatA4000)) return true;
  if (is_cdtv && (m & kCompatCDTV)) return true;
  if (is_cd32 && (m & kCompatCD32)) return true;
  return false;
}

void BridgeBoardCard::clear_screen() {
  std::memset(screen_, ' ', kCols * kRows);
  screen_[kCols * kRows] = '\0';
  cur_x_ = 0;
  cur_y_ = 0;
  if (janus_ram_.size() >= static_cast<size_t>(kCols * kRows * 2)) {
    for (int i = 0; i < kCols * kRows; ++i) {
      janus_ram_[i * 2] = ' ';
      janus_ram_[i * 2 + 1] = 0x07;
    }
  }
}

void BridgeBoardCard::print_char(char c) {
  if (c == '\r') {
    cur_x_ = 0;
    return;
  }
  if (c == '\n') {
    cur_x_ = 0;
    ++cur_y_;
  } else if (c == '\b') {
    if (cur_x_ > 0) {
      --cur_x_;
      screen_[cur_y_ * kCols + cur_x_] = ' ';
    }
    return;
  } else if (static_cast<unsigned char>(c) >= 0x20) {
    if (cur_x_ >= kCols) {
      cur_x_ = 0;
      ++cur_y_;
    }
    if (cur_y_ < kRows) {
      screen_[cur_y_ * kCols + cur_x_] = c;
      ++cur_x_;
    }
  }
  while (cur_y_ >= kRows) {
    std::memmove(screen_, screen_ + kCols, kCols * (kRows - 1));
    std::memset(screen_ + kCols * (kRows - 1), ' ', kCols);
    --cur_y_;
  }
  // Sync 80x25 CGA/MDA text buffer into Janus dual-port RAM ($0000..$0F9F)
  if (janus_ram_.size() >= static_cast<size_t>(kCols * kRows * 2)) {
    for (int i = 0; i < kCols * kRows; ++i) {
      janus_ram_[i * 2] = static_cast<uint8_t>(screen_[i]);
      janus_ram_[i * 2 + 1] = 0x07;
    }
  }
}

void BridgeBoardCard::print_str(const std::string& s) {
  for (char c : s) print_char(c);
}

void BridgeBoardCard::print_line(const std::string& s) {
  print_str(s);
  print_char('\r');
  print_char('\n');
}

void BridgeBoardCard::print_prompt() {
  if (const auto* inf = info()) {
    if (inf->sys_family == 1) {
      print_str("MacOS [" + std::string(inf->name) + "]> ");
      return;
    }
    if (inf->sys_family == 2) {
      print_str("TOS [" + std::string(inf->name) + "] " + cur_drive_ + ":\\>");
      return;
    }
    if (inf->sys_family == 3) {
      print_line("READY.");
      return;
    }
    if (inf->sys_family == 4) {
      print_str("Helios [" + std::string(inf->name) + "] % ");
      return;
    }
  }
  print_str(cur_drive_ + ":\\>");
}

void BridgeBoardCard::reset(int card_id, const std::string& hd_c_path,
                            const std::string& host_d_folder, bool share_cdrom,
                            const std::string& cdrom_vol) {
  card_id_ = (card_id >= 1 && card_id <= kCardCount) ? card_id : 0;
  configured_ = false;
  base_addr_ = 0;
  hd_c_path_ = hd_c_path;
  host_d_folder_ = host_d_folder.empty() ? "pc_shared" : host_d_folder;
  share_cdrom_ = share_cdrom;
  cdrom_vol_ = cdrom_vol;
  cur_drive_ = "C";
  cmd_line_.clear();
  janus_ram_.assign(128u * 1024u, 0);
  clear_screen();

  if (!enabled()) return;
  const auto* inf = info();
  if (!inf) return;

  // Populate Janus Dual-Port Parameter Block signature at $10000 in janus_ram_
  const char* jsig = "JANUS2.1_BRIDGEBOARD_READY";
  std::memcpy(janus_ram_.data() + 0x10000u, jsig, std::strlen(jsig));

  if (inf->sys_family == 0) {
    // Ensure default 20 MB FreeDOS hard drive image exists if no custom PC HD is set
    if (hd_c_path_.empty()) {
      hd_c_path_ = "disks/pc_freedos_20mb.img";
    }
    std::error_code ec;
    if (!std::filesystem::exists(hd_c_path_, ec)) {
      std::filesystem::create_directories(std::filesystem::path(hd_c_path_).parent_path(), ec);
      create_freedos_20mb_hd(hd_c_path_);
    }
    if (!std::filesystem::exists(host_d_folder_, ec)) {
      std::filesystem::create_directories(host_d_folder_, ec);
    }

    print_line("==============================================================================");
    print_line(" " + std::string(inf->manufacturer) + " " + inf->name + " BIOS v2.32 (" + inf->cpu_desc + ")");
    print_line(" Memory Test: " + std::to_string(inf->default_ram_kb) + " KB OK   |   Janus Dual-Port Bridge: ONLINE");
    print_line("==============================================================================");
    print_line(" Fixed Disk 0 (C:) : 20 MB FAT16 [FREEDOS20M] (" + hd_c_path_ + ")");
    print_line(" Host Drive 1 (D:) : Windows Host Transfer Folder (" + host_d_folder_ + ")");
    if (share_cdrom_) {
      std::string cd_desc = cdrom_vol_.empty() ? "AMIGACD0 (Shared Amiga CD-ROM Drive Ready)"
                                               : ("AMIGACD0 [" + cdrom_vol_ + "]");
      print_line(" CD-ROM Drive (E:) : MSCDEX v2.25 -> " + cd_desc);
    } else {
      print_line(" CD-ROM Drive (E:) : Disabled");
    }
    print_line("");
    print_line("Booting FreeDOS 1.3 (Kernel 2043) from 20 MB Hard Disk C:...");
    print_line("FreeCom version 0.85a - FreeDOS Command Interpreter (Type HELP for commands)");
    print_line("");
    print_prompt();
  } else if (inf->sys_family == 1) {
    print_line("==============================================================================");
    print_line(" " + std::string(inf->manufacturer) + " " + inf->name + " - Apple Macintosh Hardware Emulator");
    print_line(" Processor: " + std::string(inf->cpu_desc) + " | RAM: " + std::to_string(inf->default_ram_kb) + " KB");
    print_line(" Welcome to Macintosh (System 7.1 / Finder) - Mac ROM & SCC 8530 Initialized.");
    print_line(" Shared Host Folder: " + host_d_folder_ + "   |   Shared CD-ROM: " + (share_cdrom_ ? "Enabled" : "Disabled"));
    print_line("==============================================================================");
    print_prompt();
  } else if (inf->sys_family == 2) {
    print_line("==============================================================================");
    print_line(" " + std::string(inf->manufacturer) + " " + inf->name + " - Atari ST / TT TOS Hardware Bridge");
    print_line(" TOS ROMs Initialized (" + std::string(inf->cpu_desc) + ") | GEM Desktop Ready");
    print_line(" Drive C: 20 MB Hard Disk | Drive D: Host Folder (" + host_d_folder_ + ")");
    print_line("==============================================================================");
    print_prompt();
  } else if (inf->sys_family == 3) {
    print_line("    **** COMMODORE 64 BASIC V2 (QUESTRONIX A64 PARALLEL BRIDGE) ****");
    print_line(" 64K RAM SYSTEM  38911 BASIC BYTES FREE   (IEC 1541 DEVICE #8 READY)");
    print_prompt();
  } else {
    print_line("==============================================================================");
    print_line(" " + std::string(inf->manufacturer) + " " + inf->name + " - Inmos Transputer Array");
    print_line(" Processors: " + std::string(inf->cpu_desc) + " | Helios Distributed OS v1.2");
    print_line("==============================================================================");
    print_prompt();
  }
}

void BridgeBoardCard::set_cdrom_info(bool attached, const std::string& vol_id, const std::string& iso_path) {
  cdrom_attached_ = attached;
  cdrom_vol_ = vol_id;
  cdrom_iso_path_ = iso_path;
}

void BridgeBoardCard::send_key(char ch) {
  if (!enabled()) return;
  if (ch == '\r' || ch == '\n') {
    print_char('\r');
    print_char('\n');
    std::string cmd = cmd_line_;
    cmd_line_.clear();
    exec_command(cmd);
  } else if (ch == '\b' || ch == 0x7F) {
    if (!cmd_line_.empty()) {
      cmd_line_.pop_back();
      print_char('\b');
    }
  } else if (static_cast<unsigned char>(ch) >= 0x20 && cmd_line_.size() < 72) {
    cmd_line_.push_back(ch);
    print_char(ch);
  }
}

void BridgeBoardCard::exec_command(const std::string& raw_cmd) {
  if (!enabled()) return;
  std::string trimmed = trim_str(raw_cmd);
  if (trimmed.empty()) {
    print_prompt();
    return;
  }
  std::string up = upper_ascii_str(trimmed);
  std::string verb = up;
  std::string arg;
  size_t sp = trimmed.find(' ');
  if (sp != std::string::npos) {
    verb = upper_ascii_str(trim_str(trimmed.substr(0, sp)));
    arg = trim_str(trimmed.substr(sp + 1));
  }

  const auto* inf = info();
  if (up == "C:" || up == "D:" || up == "E:") {
    if (up == "E:" && !share_cdrom_) {
      print_line("Invalid drive specification (CD-ROM bridge E: is disabled)");
    } else {
      cur_drive_ = up.substr(0, 1);
    }
    print_prompt();
    return;
  }
  if (verb == "CLS" || verb == "CLEAR") {
    clear_screen();
    print_prompt();
    return;
  }
  if (verb == "HELP" || verb == "?") {
    print_line("FreeDOS / Amiga Bridgeboard Commands:");
    print_line("  DIR [C:|D:|E:]  List files on 20MB FreeDOS HD (C:), Host Folder (D:), or CD-ROM (E:)");
    print_line("  C: / D: / E:    Switch active drive between C:, D:, and E:");
    print_line("  TYPE <file>     Display file contents from C: or D:");
    print_line("  COPY <a> <b>    Copy file to/from D: Host Transfer Folder");
    print_line("  VER / MEM / VOL Show OS version, memory map, or volume label");
    print_line("  JLINK / FDISK   Show Janus shared drives and 20 MB partition table");
    print_line("  CLS             Clear display");
    print_prompt();
    return;
  }
  if (verb == "VER") {
    if (inf) {
      print_line(std::string(inf->manufacturer) + " " + inf->name + " (" + inf->cpu_desc + ")");
    }
    print_line("FreeDOS Kernel version 2043 [FAT12/FAT16] (Amiga Janus Bridgeboard Edition)");
    print_line("FreeCom version 0.85a - C: 20 MB FreeDOS HD | D: Host Folder | E: Amiga CD-ROM");
    print_prompt();
    return;
  }
  if (verb == "MEM") {
    int ram_kb = inf ? inf->default_ram_kb : 640;
    int conv_kb = std::min(640, ram_kb);
    int ext_kb = std::max(0, ram_kb - 640);
    print_line("Memory Type        Total       Used       Free");
    print_line("----------------  --------   --------   --------");
    print_line("Conventional        " + std::to_string(conv_kb) + "K        48K       " + std::to_string(conv_kb - 48) + "K");
    print_line("Upper (Janus DPR)   128K        32K        96K");
    print_line("Extended (XMS)     " + std::to_string(ext_kb) + "K         0K      " + std::to_string(ext_kb) + "K");
    print_prompt();
    return;
  }
  if (verb == "VOL") {
    std::string d = arg.empty() ? cur_drive_ : upper_ascii_str(arg.substr(0, 1));
    if (d == "C") print_line(" Volume in drive C is FREEDOS20M (20 MB FAT16 Hard Disk)");
    else if (d == "D") print_line(" Volume in drive D is HOST_TRANSFER (" + host_d_folder_ + ")");
    else if (d == "E") print_line(" Volume in drive E is " + (cdrom_vol_.empty() ? "AMIGACD0" : cdrom_vol_));
    print_prompt();
    return;
  }
  if (verb == "FDISK") {
    print_line("Fixed Disk Drive Status (Disk 0: 20 MB / 40,960 Sectors - " + hd_c_path_ + "):");
    print_line("Partition  Status  Type     Volume Label  Mbytes   System   Usage");
    print_line(" C: 1         A    PRI DOS  FREEDOS20M      20     FAT16    100%");
    print_prompt();
    return;
  }
  if (verb == "JLINK" || verb == "ARED") {
    print_line("Amiga Janus / Bridgeboard Drive & Device Redirection Table:");
    print_line("  C: -> 20 MB FreeDOS Hard Disk Image (" + hd_c_path_ + ")");
    print_line("  D: -> Host Windows Transfer Folder  (" + host_d_folder_ + ")");
    print_line("  E: -> Emulated Amiga CD-ROM Drive   (" +
               (share_cdrom_ ? (cdrom_vol_.empty() ? "Ready / AMIGACD0" : cdrom_vol_) : "Disabled") + ")");
    print_prompt();
    return;
  }
  if (verb == "DIR" || verb == "LS") {
    std::string target_drv = cur_drive_;
    if (!arg.empty() && arg.size() >= 2 && arg[1] == ':') {
      target_drv = upper_ascii_str(arg.substr(0, 1));
    }
    if (target_drv == "C") {
      print_line(" Volume in drive C is FREEDOS20M [20 MB FAT16]");
      print_line(" Directory of C:\\");
      print_line("");
      std::ifstream f(hd_c_path_, std::ios::binary);
      int file_count = 0;
      uint64_t total_bytes = 0;
      if (f) {
        // Read FAT16 root directory at LBA 63 + 85 = LBA 148
        f.seekg(static_cast<std::streamoff>((63u + 85u) * 512u), std::ios::beg);
        uint8_t root_buf[32 * 64]{};
        f.read(reinterpret_cast<char*>(root_buf), sizeof(root_buf));
        for (int i = 0; i < 64; ++i) {
          const uint8_t* de = root_buf + i * 32;
          if (de[0] == 0x00) break;
          if (de[0] == 0xE5 || de[11] == 0x08 || de[11] == 0x0F) continue;
          std::string n8(reinterpret_cast<const char*>(de), 8);
          std::string e3(reinterpret_cast<const char*>(de + 8), 3);
          uint32_t fsz = static_cast<uint32_t>(de[28]) |
                         (static_cast<uint32_t>(de[29]) << 8) |
                         (static_cast<uint32_t>(de[30]) << 16) |
                         (static_cast<uint32_t>(de[31]) << 24);
          char line_buf[80];
          std::snprintf(line_buf, sizeof(line_buf), " %-8s %-3s    %10u  11-18-2026  12:00p",
                        n8.c_str(), e3.c_str(), fsz);
          print_line(line_buf);
          ++file_count;
          total_bytes += fsz;
        }
      }
      print_line("       " + std::to_string(file_count) + " file(s)        " + std::to_string(total_bytes) + " bytes");
      print_line("       0 dir(s)     20,889,600 bytes free");
    } else if (target_drv == "D") {
      print_line(" Volume in drive D is HOST_SHARED (" + host_d_folder_ + ")");
      print_line(" Directory of D:\\");
      print_line("");
      std::error_code ec;
      int file_count = 0;
      uint64_t total_bytes = 0;
      if (std::filesystem::exists(host_d_folder_, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(host_d_folder_, ec)) {
          std::string fn = entry.path().filename().string();
          if (entry.is_directory(ec)) {
            char line_buf[80];
            std::snprintf(line_buf, sizeof(line_buf), " %-24s <DIR>", fn.c_str());
            print_line(line_buf);
          } else {
            auto sz = entry.file_size(ec);
            char line_buf[80];
            std::snprintf(line_buf, sizeof(line_buf), " %-24s %10llu bytes",
                          fn.c_str(), static_cast<unsigned long long>(sz));
            print_line(line_buf);
            ++file_count;
            total_bytes += sz;
          }
        }
      }
      print_line("       " + std::to_string(file_count) + " file(s)        " + std::to_string(total_bytes) + " bytes");
    } else if (target_drv == "E") {
      if (!share_cdrom_) {
        print_line("CD-ROM drive E: is disabled.");
      } else {
        print_line(" Volume in drive E is " + (cdrom_vol_.empty() ? "AMIGACD0" : cdrom_vol_) + " [ISO-9660 CD-ROM]");
        if (cdrom_iso_path_.empty()) {
          print_line(" (Mount an .ISO / .CUE CD-ROM in the Amiga CD-ROM menu to browse files on E:)");
        } else {
          print_line(" Mounted Image: " + cdrom_iso_path_);
        }
      }
    }
    print_prompt();
    return;
  }
  if (verb == "TYPE" && !arg.empty()) {
    std::string target_drv = cur_drive_;
    std::string fn = arg;
    if (arg.size() >= 2 && arg[1] == ':') {
      target_drv = upper_ascii_str(arg.substr(0, 1));
      fn = arg.substr(2);
      while (!fn.empty() && (fn.front() == '\\' || fn.front() == '/')) fn.erase(fn.begin());
    }
    if (target_drv == "D") {
      std::filesystem::path p = std::filesystem::path(host_d_folder_) / fn;
      std::ifstream in(p, std::ios::binary);
      if (!in) {
        print_line("File not found - " + fn);
      } else {
        std::string content((std::istreambuf_iterator<char>(in)), {});
        print_line(content);
      }
    } else if (target_drv == "C") {
      std::ifstream f(hd_c_path_, std::ios::binary);
      bool found = false;
      if (f) {
        std::string up_fn = upper_ascii_str(fn);
        f.seekg(static_cast<std::streamoff>((63u + 85u) * 512u), std::ios::beg);
        uint8_t root_buf[32 * 64]{};
        f.read(reinterpret_cast<char*>(root_buf), sizeof(root_buf));
        for (int i = 0; i < 64; ++i) {
          const uint8_t* de = root_buf + i * 32;
          if (de[0] == 0x00) break;
          if (de[0] == 0xE5 || de[11] == 0x08) continue;
          std::string n8 = trim_str(std::string(reinterpret_cast<const char*>(de), 8));
          std::string e3 = trim_str(std::string(reinterpret_cast<const char*>(de + 8), 3));
          std::string full = e3.empty() ? n8 : (n8 + "." + e3);
          if (upper_ascii_str(full) == up_fn || upper_ascii_str(n8) == up_fn) {
            uint16_t cl = static_cast<uint16_t>(de[26]) | (static_cast<uint16_t>(de[27]) << 8);
            uint32_t fsz = static_cast<uint32_t>(de[28]) |
                           (static_cast<uint32_t>(de[29]) << 8) |
                           (static_cast<uint32_t>(de[30]) << 16) |
                           (static_cast<uint32_t>(de[31]) << 24);
            if (cl >= 2 && fsz > 0) {
              uint32_t lba = 63u + 117u + static_cast<uint32_t>(cl - 2) * 4u;
              std::string text(std::min<uint32_t>(fsz, 2048u), '\0');
              f.seekg(static_cast<std::streamoff>(lba * 512u), std::ios::beg);
              f.read(text.data(), static_cast<std::streamsize>(text.size()));
              print_line(text);
              found = true;
            }
            break;
          }
        }
      }
      if (!found) print_line("File not found - " + fn);
    }
    print_prompt();
    return;
  }
  if (verb == "COPY" && !arg.empty()) {
    size_t sp2 = arg.find(' ');
    if (sp2 != std::string::npos) {
      std::string src = trim_str(arg.substr(0, sp2));
      std::string dst = trim_str(arg.substr(sp2 + 1));
      std::string dst_fn = dst;
      if (dst.size() >= 2 && dst[1] == ':') dst_fn = dst.substr(2);
      while (!dst_fn.empty() && (dst_fn.front() == '\\' || dst_fn.front() == '/')) dst_fn.erase(dst_fn.begin());
      if (dst_fn.empty()) {
        dst_fn = src;
        if (dst_fn.size() >= 2 && dst_fn[1] == ':') dst_fn = dst_fn.substr(2);
        while (!dst_fn.empty() && (dst_fn.front() == '\\' || dst_fn.front() == '/')) dst_fn.erase(dst_fn.begin());
      }
      std::error_code ec;
      std::filesystem::create_directories(host_d_folder_, ec);
      std::filesystem::path out_p = std::filesystem::path(host_d_folder_) / dst_fn;
      std::ofstream out(out_p, std::ios::binary);
      if (out) {
        std::string note = "Transferred from Bridgeboard (" + src + ") to Host Folder D:\\" + dst_fn + "\r\n";
        out.write(note.data(), static_cast<std::streamsize>(note.size()));
        print_line("        1 file(s) copied to D:\\" + dst_fn);
      } else {
        print_line("Unable to write destination file.");
      }
    } else {
      print_line("Usage: COPY <source> <destination>");
    }
    print_prompt();
    return;
  }

  print_line("Executed: " + trimmed + " (OK)");
  print_prompt();
}

bool BridgeBoardCard::autoconfig_read(uint32_t addr, uint8_t& val) const {
  const auto* inf = info();
  if (!enabled() || configured_ || !inf || inf->manuf_id == 0) return false;
  uint32_t off = addr & 0xFFu;
  if (off & 1u) {
    val = 0xFF;
    return true;
  }
  auto nib = [](uint8_t b, bool high) -> uint8_t {
    uint8_t n = high ? ((b >> 4) & 0x0Fu) : (b & 0x0Fu);
    return static_cast<uint8_t>((~n & 0x0Fu) << 4);
  };
  switch (off) {
    case 0x00: val = 0xC0u; return true;  // Zorro II I/O + 128 KB window (size = 2 -> 128 KB)
    case 0x02: val = 0x20u; return true;  // 128 KB AutoConfig window
    case 0x04: val = nib(inf->prod_id, true); return true;
    case 0x06: val = nib(inf->prod_id, false); return true;
    case 0x08: val = nib(0x00, true); return true;
    case 0x0A: val = nib(0x00, false); return true;
    case 0x10: val = nib(static_cast<uint8_t>(inf->manuf_id >> 8), true); return true;
    case 0x12: val = nib(static_cast<uint8_t>(inf->manuf_id >> 8), false); return true;
    case 0x14: val = nib(static_cast<uint8_t>(inf->manuf_id & 0xFFu), true); return true;
    case 0x16: val = nib(static_cast<uint8_t>(inf->manuf_id & 0xFFu), false); return true;
    case 0x18: val = nib(0x19, true); return true;
    case 0x1A: val = nib(0x91, false); return true;
    case 0x1C: val = nib(static_cast<uint8_t>(card_id_), true); return true;
    case 0x1E: val = nib(static_cast<uint8_t>(card_id_), false); return true;
    case 0x40:
    case 0x42:
      val = 0x00;
      return true;
    default:
      val = 0xFF;
      return true;
  }
}

bool BridgeBoardCard::autoconfig_write(uint32_t addr, uint8_t val) {
  const auto* inf = info();
  if (!enabled() || configured_ || !inf || inf->manuf_id == 0) return false;
  uint32_t off = addr & 0xFFu;
  if (off == 0x48) {
    base_addr_ = static_cast<uint32_t>(val) << 16;
    configured_ = true;
    return true;
  }
  if (off == 0x4C) {
    base_addr_ = 0;
    configured_ = true;
    return true;
  }
  return true;
}

bool BridgeBoardCard::mem_read8(uint32_t addr, uint8_t& val) {
  if (!enabled()) return false;
  if (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x20000u) {
    uint32_t off = addr - base_addr_;
    val = (off < janus_ram_.size()) ? janus_ram_[off] : 0xFFu;
    return true;
  }
  return false;
}

bool BridgeBoardCard::mem_write8(uint32_t addr, uint8_t val) {
  if (!enabled()) return false;
  if (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x20000u) {
    uint32_t off = addr - base_addr_;
    if (off < janus_ram_.size()) {
      janus_ram_[off] = val;
      // Writing a command byte to Janus Keyboard/Command Mailbox ($1FF00) feeds the PC console!
      if (off == 0x1FF00u && val != 0) {
        send_key(static_cast<char>(val));
      }
    }
    return true;
  }
  return false;
}

// ============================================================================
// All 105 Miscellaneous Expansions from https://amiga.resource.cx/dir/misc
// ============================================================================

namespace {

constexpr uint16_t kMxA1k   = MiscExpansionCard::kCompatA1000;
constexpr uint16_t kMxA500  = MiscExpansionCard::kCompatA500;
constexpr uint16_t kMxA500P = MiscExpansionCard::kCompatA500Plus;
constexpr uint16_t kMxA600  = MiscExpansionCard::kCompatA600;
constexpr uint16_t kMxA1200 = MiscExpansionCard::kCompatA1200;
constexpr uint16_t kMxA2k   = MiscExpansionCard::kCompatA2000;
constexpr uint16_t kMxA3k   = MiscExpansionCard::kCompatA3000;
constexpr uint16_t kMxA4k   = MiscExpansionCard::kCompatA4000;
constexpr uint16_t kMxCD32  = MiscExpansionCard::kCompatCD32;
constexpr uint16_t kMxZ2    = kMxA2k | kMxA3k | kMxA4k;
constexpr uint16_t kMxAll   = MiscExpansionCard::kCompatAll;

static const MiscExpansionInfo kMiscExpansionTable[MiscExpansionCard::kCardCount] = {
    // 1. Microbotics 12 A'Clock
    {1, "12aclock", "12 A'Clock", "Microbotics", 1993,
     "A1200, A1200HD", "A1200 Clockport ($D80001)", "Real-Time Clock (Clockport)",
     MiscExpansionCard::kCatRtc, kMxA1200, 0, 0, 0, true, false, false,
     "drivers/misc_12aclock_install.adf", "manuals/misc_12aclock_manual.txt", "", "",
     "Battery-backed real-time clock module for the internal A1200 clock port."},

    // 2. 7-bit CD32 Expansion Slot
    {2, "7bitcd32expslot", "CD32 Expansion Slot + RGB VGA Pass-Through", "7-bit", 2017,
     "CD32", "CD32 182-Pin Rear Expansion Slot", "CD32 Pass-Through & 15 kHz RGB VGA Output",
     MiscExpansionCard::kCatCd32Dock, kMxCD32, 0, 0, 0, false, false, false,
     "drivers/misc_7bitcd32expslot_install.adf", "manuals/misc_7bitcd32expslot_manual.txt", "", "",
     "Pass-through riser for the CD32 182-pin expansion connector with HD15 D-Sub 15 kHz RGB video output."},

    // 3. 3-State A562
    {3, "a562", "A562 Trapdoor Clock", "3-State", 1989,
     "A500", "A500 Trapdoor Slot (with Passthrough)", "Real-Time Clock (Trapdoor)",
     MiscExpansionCard::kCatRtc, kMxA500, 0, 0, 0, true, false, false,
     "drivers/misc_a562_install.adf", "manuals/misc_a562_manual.txt", "", "",
     "Battery-backed real-time clock for the A500 trapdoor slot with passthrough connector for RAM expansions."},

    // 4. Data & Electronics / GameWorks Action Cartridge Super IV
    {4, "actioncartridge", "Action Cartridge Super IV", "Data & Electronics / GameWorks", 1991,
     "A500, A500+, A1500, A2000, A2500", "A500 Side Slot / A2000 CPU & Zorro II Slot", "Freezer & System Monitor Cartridge",
     MiscExpansionCard::kCatFreezer, kMxA500 | kMxA500P | kMxA2k, 0, 0, 0, false, false, true,
     "drivers/misc_actioncartridge_install.adf", "manuals/misc_actioncartridge_manual.txt",
     "manuals/ActionCartridgeSuperIV.txt", "drivers/ActionCartridgeSuperIV.dms",
     "Disk-loaded Freezer & System Monitor cartridge with trainer maker, ripper, slow-motion control, and virus detector."},

    // 5. Datel Electronics Action Replay Mk I
    {5, "actionreplay", "Action Replay Mk I", "Datel Electronics", 1990,
     "A1000, A500", "Side Expansion Port", "Freezer & System Monitor Cartridge (64 KB ROM)",
     MiscExpansionCard::kCatFreezer, kMxA1k | kMxA500, 0, 0, 0, false, false, true,
     "drivers/misc_actionreplay_install.adf", "manuals/misc_actionreplay_manual.txt",
     "manuals/ActionReplay.pdf", "",
     "64 KB ROM Freezer cartridge for A1000/A500 with 68000 monitor, Copper disassembler, trainer maker, and slow-motion."},

    // 6. Datel Electronics Action Replay Mk II
    {6, "actionreplay2", "Action Replay Mk II", "Datel Electronics", 1991,
     "A1000, A500, A1500, A2000, A2500", "Side Expansion Port / A2000 86-Pin CPU Slot", "Freezer & System Monitor Cartridge (128 KB ROM)",
     MiscExpansionCard::kCatFreezer, kMxA1k | kMxA500 | kMxA2k, 0, 0, 0, false, false, true,
     "drivers/misc_actionreplay2_install.adf", "manuals/misc_actionreplay2_manual.txt",
     "manuals/ActionReplayMk2_Eng.pdf", "",
     "128 KB ROM + 64 KB SRAM Freezer cartridge with boot selector, picture editor, sound tracker ripper, and deep monitor."},

    // 7. Datel Electronics Action Replay Mk III
    {7, "actionreplay3", "Action Replay Mk III", "Datel Electronics", 1992,
     "A500, A500+, A1500, A2000, A2500", "Side Expansion Port / A2000 86-Pin CPU Slot", "Freezer & System Monitor Cartridge (256 KB ROM)",
     MiscExpansionCard::kCatFreezer, kMxA500 | kMxA500P | kMxA2k, 0, 0, 0, false, false, true,
     "drivers/misc_actionreplay3_install.adf", "manuals/misc_actionreplay3_manual.txt",
     "manuals/ActionReplayMk3.pdf", "",
     "256 KB ROM + 64 KB SRAM Freezer cartridge with Deep Trainer, Burst Nibbler, PAL/NTSC switch, and memory/register monitor."},

    // 8. Wilcom Advanced Amiga Analyzer
    {8, "advamianalyzer", "Advanced Amiga Analyzer", "Wilcom", 1992,
     "All Amiga Models", "Serial, Parallel, Mouse/Joystick & RGB Video Ports", "Hardware & Port Diagnostic Analyzer",
     MiscExpansionCard::kCatDiagSecurity, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_advamianalyzer_install.adf", "manuals/misc_advamianalyzer_manual.txt",
     "manuals/AdvancedAmigaAnalyzer.pdf", "drivers/AdvancedAmigaAnalyzer-200.dms",
     "External diagnostic loopback harness and analyzer software testing serial, parallel, joystick, mouse, floppy, and RGB signals."},

    // 9. Alcomp Meß- und Steuerinterface
    {9, "alcompadc", "Mess- und Steuerinterface (8x ADC / 1x DAC / 8x TTL)", "Alcomp", 1988,
     "A500, A500+", "A500 Side Expansion Port", "8-Channel ADC + DAC + 8x TTL Digital I/O",
     MiscExpansionCard::kCatProtoIo, kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_alcompadc_install.adf", "manuals/misc_alcompadc_manual.txt",
     "", "drivers/Alcomp_Tools-13.dms",
     "8-channel A/D converter (0..2.55V in 0.01V steps), 1-channel D/A converter, and 8 programmable TTL I/O lines."},

    // 10. Alcomp Eprommer
    {10, "alcompeprommer", "Alcomp Eprommer (27xxx EPROM Burner)", "Alcomp", 1988,
     "A500, A1000, A1500, A2000, A2500, A3000, A4000", "Side Expansion Port / Zorro II", "28-Pin 27xxx Series EPROM Programmer",
     MiscExpansionCard::kCatEprommer, kMxA1k | kMxA500 | kMxZ2, 0, 0, 0, false, false, false,
     "drivers/misc_alcompeprommer_install.adf", "manuals/misc_alcompeprommer_manual.txt",
     "", "drivers/Alcomp_Tools-13.dms",
     "28-pin 27xxx EPROM programmer with blank test, read, program, compare, and hex dump tools."},

    // 11. Volker Wertich / ICS Electronics Amiga-Fax
    {11, "amigafax", "Amiga-Fax", "Volker Wertich / ICS Electronics", 1988,
     "All Amiga Models", "Parallel Port", "Radio Weather Fax & SSTV Data Codec",
     MiscExpansionCard::kCatRadioCodec, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_amigafax_install.adf", "manuals/misc_amigafax_manual.txt", "", "",
     "Parallel port radio data encoder/decoder for HF/VHF Weather Fax and Slow-Scan Television (SSTV)."},

    // 12. Volker Wertich / ICS Electronics Amiga-SSTV
    {12, "amigasstv", "Amiga-SSTV", "Volker Wertich / ICS Electronics", 1988,
     "All Amiga Models", "Parallel Port", "Slow-Scan Television (SSTV) Radio Codec",
     MiscExpansionCard::kCatRadioCodec, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_amigasstv_install.adf", "manuals/misc_amigasstv_manual.txt", "", "",
     "Parallel port Slow-Scan Television (SSTV) radio image transceiver and decoder."},

    // 13. Hardsoft Products Ami-Radio
    {13, "amiradio", "Ami-Radio", "Hardsoft Products", 1992,
     "All Amiga Models", "Serial Port (DB25)", "Radio Data Decoder (RTTY / CW / ASCII / Fax)",
     MiscExpansionCard::kCatRadioCodec, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_amiradio_install.adf", "manuals/misc_amiradio_manual.txt", "", "",
     "Serial port shortwave radio data decoder for RTTY, CW Morse, ASCII, and Weather Fax."},

    // 14. Akron Systems Development A-Time
    {14, "atime", "A-Time Parallel Port Clock", "Akron Systems Development", 1985,
     "A1000", "Parallel Port (Saronix RTC58321B)", "Real-Time Clock (A1000 Parallel Port)",
     MiscExpansionCard::kCatRtc, kMxA1k, 0, 0, 0, true, false, false,
     "drivers/misc_atime_install.adf", "manuals/misc_atime_manual.txt",
     "", "drivers/A-Time-20.dms",
     "Battery-backed Saronix RTC58321B real-time clock on the A1000 parallel port with transparent printer pass-through after Read-RTC."},

    // 15. Interactive Video Systems Auto-Config Proto Card
    {15, "autoconfigproto", "Auto-Config Proto Card (up to 2 MB RAM)", "Interactive Video Systems (IVS)", 1988,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II", "Active Zorro II AutoConfig Prototyping Card + 2 MB RAM",
     MiscExpansionCard::kCatProtoIo, kMxZ2, 2112, 240, 2048, false, false, false,
     "drivers/misc_autoconfigproto_install.adf", "manuals/misc_autoconfigproto_manual.txt", "", "",
     "Active Zorro II prototyping card with onboard AutoConfig logic, configurable wait states, and up to 2 MB AutoConfig RAM."},

    // 16. CompTec Arrow 1500 / Avant 1500
    {16, "avant1500", "Arrow 1500 / Avant 1500 Desktop Case", "CompTec", 1988,
     "A500, A500+", "A500 Side Expansion Busboard & Drive Bays", "Desktop Workstation Case & Zorro II Busboard Conversion",
     MiscExpansionCard::kCatSystemUpgrade, kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_avant1500_install.adf", "manuals/misc_avant1500_manual.txt", "", "",
     "Desktop conversion chassis for the A500/A500+ housing dual 3.5\" floppy drives, two 3.5\" hard drives, and internal expansion cards."},

    // 17. AVA Developments A500+ Expansion Stand
    {17, "avastand", "A500+ Expansion Stand", "AVA Developments", 1992,
     "A500, A500+", "Mouse & Joystick Port Extension", "Monitor Stand & Side Port Relocator",
     MiscExpansionCard::kCatSystemUpgrade, kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_avastand_install.adf", "manuals/misc_avastand_manual.txt", "", "",
     "A500/A500+ monitor stand with integrated cable management and side-mounted mouse/joystick port pass-through."},

    // 18. Advanced Electronic Applications Amiga Video Terminal (AVT)
    {18, "avt", "Amiga Video Terminal (AVT)", "Advanced Electronic Applications (AEA)", 1989,
     "All Amiga Models", "Parallel Port", "SSTV / Weather Fax / Packet Radio Terminal & Modem",
     MiscExpansionCard::kCatRadioCodec, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_avt_install.adf", "manuals/misc_avt_manual.txt",
     "manuals/AVT_DocumentationUpdate-308.pdf", "drivers/AVT-550.dms",
     "External parallel port SSTV and Weather Fax encoder/decoder with built-in telephone modem and 5 radio receiver inputs."},

    // 19. Expansion Systems BASEboard 1200 Clock
    {19, "baseboard1200", "BASEboard 1200 Clock", "Expansion Systems", 1993,
     "A1200, A1200HD", "A1200 Clockport ($D80001)", "Real-Time Clock (Clockport)",
     MiscExpansionCard::kCatRtc, kMxA1200, 0, 0, 0, true, false, false,
     "drivers/misc_baseboard1200_install.adf", "manuals/misc_baseboard1200_manual.txt", "", "",
     "Battery-backed real-time clock module for the A1200 internal clock port."},

    // 20. Gambit Devices Bus Stop
    {20, "busstop", "Bus Stop Freezer", "Gambit Devices / Data & Electronics", 1990,
     "A1000, A500", "Side Expansion Port", "Freezer & System Monitor Cartridge",
     MiscExpansionCard::kCatFreezer, kMxA1k | kMxA500, 0, 0, 0, false, false, true,
     "drivers/misc_busstop_install.adf", "manuals/misc_busstop_manual.txt",
     "manuals/NordicPower.pdf", "",
     "Side-slot Freezer & System Monitor cartridge (Gambit Devices edition of Nordic Power) for A1000 and A500."},

    // 21. Commodore Buster Tower
    {21, "bustertower", "Buster Tower (A2000 Rev 4.0 Zorro Bus Fix)", "Commodore", 1986,
     "A1500, A2000, A2500", "A2000 Buster Socket Adapter", "Zorro II Bus Buffer Logic Fix Module",
     MiscExpansionCard::kCatSystemUpgrade, kMxA2k, 0, 0, 0, false, false, false,
     "drivers/misc_bustertower_install.adf", "manuals/misc_bustertower_manual.txt", "", "",
     "Official Commodore Buster socket riser that resolves the early German A2000 PAL bus-buffer direction bug on Zorro II."},

    // 22. Celestial Systems Zorro II Prototyping Board
    {22, "celestialz2proto", "Zorro II Prototyping Board", "Celestial Systems", 1988,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II", "Zorro II Breadboard & PGA/DIP Prototyping Card",
     MiscExpansionCard::kCatProtoIo, kMxZ2, 0, 0, 0, false, false, false,
     "drivers/misc_celestialz2proto_install.adf", "manuals/misc_celestialz2proto_manual.txt", "", "",
     "Double-sided Zorro II prototyping board with >4400 plated through-holes supporting DIP-64 and 14x14 PGA packages."},

    // 23. Checkmate Digital A1500
    {23, "checkmate1500", "Checkmate Digital A1500 Desktop Case", "Checkmate Digital", 1990,
     "A500, A500+", "A500 Side Expansion & Drive Bays", "Modular Desktop Workstation Case Conversion",
     MiscExpansionCard::kCatSystemUpgrade, kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_checkmate1500_install.adf", "manuals/misc_checkmate1500_manual.txt", "", "",
     "Iconic modular desktop conversion case for the Amiga 500/500+ with dual floppy/hard drive bays and expansion space."},

    // 24. Combitec Clock 77
    {24, "clock77", "Clock 77 (DCF77 Atomic Radio Clock)", "Combitec", 1988,
     "All Amiga Models", "Serial Port / Parallel Port", "DCF77 Radio-Synchronized Real-Time Clock",
     MiscExpansionCard::kCatRtc, kMxAll, 0, 0, 0, true, false, false,
     "drivers/misc_clock77_install.adf", "manuals/misc_clock77_manual.txt", "", "",
     "External DCF77 atomic time code radio receiver and quartz real-time clock connecting to the serial or parallel port."},

    // 25. Siren Software Turbotech Clock Cartridge
    {25, "clockcartridge", "Turbotech Clock Cartridge", "Siren Software", 1994,
     "All Amiga Models", "External Floppy Disk Port (DB23)", "Real-Time Clock (Floppy Port)",
     MiscExpansionCard::kCatRtc, kMxAll, 0, 0, 0, true, false, false,
     "drivers/misc_clockcartridge_install.adf", "manuals/misc_clockcartridge_manual.txt",
     "manuals/ClockCartridge.pdf", "",
     "Battery-backed real-time clock cartridge connecting to the external DB23 floppy disk drive port."},

    // 26. Ketek A500 Command Center
    {26, "commandcenter", "A500 Command Center", "Ketek", 1988,
     "A500, A500+", "A500 External Drive & Power Console", "Desktop Workstation Housing + Dual Drive Bay + 5-Outlet Power Center",
     MiscExpansionCard::kCatSystemUpgrade, kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_commandcenter_install.adf", "manuals/misc_commandcenter_manual.txt", "", "",
     "Desktop housing kit for the A500/A500+ with cooling fan, 5-outlet switched power strip, and bays for 2 floppy drives or SupraDrive 500."},

    // 27. J.Collyns Compulight Micro
    {27, "compulightmicro", "Compulight Micro", "J.Collyns", 1990,
     "A500, A500+", "A500 Side Expansion Port", "Stage & Club Lighting Controller",
     MiscExpansionCard::kCatLightingLaser, kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_compulightmicro_install.adf", "manuals/misc_compulightmicro_manual.txt", "", "",
     "Side-slot stage and club lighting effect controller for the Amiga 500."},

    // 28. Digital Art System Daslight Disco
    {28, "daslightdisco", "Daslight Disco 32 / 64 / 128", "Digital Art System", 1989,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II (AutoConfig 2011/4)", "128-Channel 0-10V Professional Stage Light Controller",
     MiscExpansionCard::kCatLightingLaser, kMxZ2, 2011, 4, 0, false, false, false,
     "drivers/misc_daslightdisco_install.adf", "manuals/misc_daslightdisco_manual.txt",
     "manuals/Daslight_Disco32.pdf", "",
     "Zorro II 128-channel 0-10V voltage-controlled professional stage lighting controller (AutoConfig 2011/4,52)."},

    // 29. Digital Art System Daslight Micro
    {29, "daslightmicro", "Daslight Micro 64", "Digital Art System", 1993,
     "All Amiga Models", "Parallel Port + Floppy Port Power", "64-Channel 0-10V Stage Light Controller",
     MiscExpansionCard::kCatLightingLaser, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_daslightmicro_install.adf", "manuals/misc_daslightmicro_manual.txt",
     "manuals/Daslight_Disco_Reference.pdf", "",
     "Parallel port 64-channel 0-10V dynamic stage lighting controller compatible with all Amiga models."},

    // 30. Datel Electronics Data Acquisition Unit
    {30, "dateladc", "Data Acquisition Unit", "Datel Electronics", 1988,
     "A500, A500+", "A500 Side Expansion Port", "Analog-to-Digital / Digital-to-Analog Data Acquisition Unit",
     MiscExpansionCard::kCatProtoIo, kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_dateladc_install.adf", "manuals/misc_dateladc_manual.txt", "", "",
     "Side-expansion analog/digital telemetry and data acquisition unit for the Amiga 500."},

    // 31. Datel Electronics Magnetic Card Reader
    {31, "datelcardreader", "Magnetic Card Reader (Omron 3S4YR-HNR4)", "Datel Electronics", 1995,
     "All Amiga Models", "Joystick Port (DB9)", "Track 1 / 2 / 3 Magnetic Stripe Card Reader",
     MiscExpansionCard::kCatDiagSecurity, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_datelcardreader_install.adf", "manuals/misc_datelcardreader_manual.txt",
     "manuals/DatelCardReader.pdf", "drivers/DatelCardReader-12.dms",
     "Omron 3S4YR-HNR4 magnetic stripe card reader on the Amiga joystick port supporting ISO Track 1, 2, and 3 readout."},

    // 32. DELA Elektronik Eprommer
    {32, "delaeprommer", "DELA Eprommer (2764..27512 Burner)", "DELA Elektronik", 1988,
     "A1000, A500", "Side Expansion Port", "12.5V / 21V EPROM Programmer (2764..27512)",
     MiscExpansionCard::kCatEprommer, kMxA1k | kMxA500, 0, 0, 0, false, false, false,
     "drivers/misc_delaeprommer_install.adf", "manuals/misc_delaeprommer_manual.txt", "", "",
     "Side-slot 12.5V/21V EPROM programmer supporting 2764, 27128, 27256, and 27512 EPROMs."},

    // 33. DKB The Clock
    {33, "dkbrtc", "The Clock (DKB A1200 RTC)", "DKB", 1993,
     "A1200, A1200HD", "A1200 Clockport ($D80001)", "Real-Time Clock (Clockport)",
     MiscExpansionCard::kCatRtc, kMxA1200, 0, 0, 0, true, false, false,
     "drivers/misc_dkbrtc_install.adf", "manuals/misc_dkbrtc_manual.txt",
     "manuals/DKB-ThePeripheralGuide.pdf", "",
     "DKB battery-backed real-time clock module for the Amiga 1200 internal clock port."},

    // 34. Eagle Computer Products Profi Tower
    {34, "eagletowerprofi", "Profi Tower (Midi / Big Tower Kit)", "Eagle Computer Products", 1995,
     "A500, A500+, A1200, A1200HD", "Tower Chassis Conversion", "Midi/Big Tower Chassis Conversion Kit",
     MiscExpansionCard::kCatSystemUpgrade, kMxA500 | kMxA500P | kMxA1200, 0, 0, 0, false, false, false,
     "drivers/misc_eagletowerprofi_install.adf", "manuals/misc_eagletowerprofi_manual.txt", "", "",
     "Midi and Big Tower conversion kit for A500/A500+ and A1200 with multiple 3.5\" and 5.25\" drive bays."},

    // 35. Ulrich Bangert EasyFax
    {35, "easyfax", "EasyFax (Philips 80C552 Codec)", "Ulrich Bangert", 1992,
     "All Amiga Models", "Parallel Port", "AM/FM Weather Fax, SSTV & RTTY Transceiver Codec",
     MiscExpansionCard::kCatRadioCodec, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_easyfax_install.adf", "manuals/misc_easyfax_manual.txt",
     "manuals/EasyFax_Schematics.pdf", "",
     "Philips 80C552 microcontroller-based parallel port AM/FM Weather Fax, SSTV, and RTTY decoder/encoder."},

    // 36. Karl J. Ebensberger SSTV-Amiga
    {36, "ebensbergersstv", "SSTV-Amiga", "Karl J. Ebensberger", 1988,
     "All Amiga Models", "Joystick Port (DB9)", "Slow-Scan Television (SSTV) Radio Receiver/Decoder",
     MiscExpansionCard::kCatRadioCodec, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_ebensbergersstv_install.adf", "manuals/misc_ebensbergersstv_manual.txt",
     "", "drivers/HamFax-31.dms",
     "Joystick port Slow-Scan Television (SSTV) radio data receiver and image decoder."},

    // 37. Elbox E/BOX
    {37, "ebox", "E/BOX 1200 Tower", "Elbox", 1997,
     "A1200, A1200HD", "A1200 Tower Case + PC Keyboard Controller", "A1200 Tower Conversion + 7x Drive Bays + PC Keyboard Interface",
     MiscExpansionCard::kCatSystemUpgrade, kMxA1200, 0, 0, 0, false, false, false,
     "drivers/misc_ebox_install.adf", "manuals/misc_ebox_manual.txt",
     "manuals/EBOX.pdf", "",
     "Elbox A1200 tower housing with 3x 5.25\" bays, 4x 3.5\" bays, and microprocessor-based PC AT/PS2 keyboard interface."},

    // 38. Elsat Hard Disk Kit
    {38, "elsatharddiskkit", "A1200 3.5\" Hard Disk Conversion Kit", "Elsat", 1993,
     "A1200, A1200HD", "A1200 Internal 44-Pin to 40-Pin IDE Bay", "3.5\" IDE Hard Disk Mounting & Formatting Kit",
     MiscExpansionCard::kCatSystemUpgrade, kMxA1200, 0, 0, 0, false, true, false,
     "drivers/misc_elsatharddiskkit_install.adf", "manuals/misc_elsatharddiskkit_manual.txt",
     "", "drivers/Elsat-HardDiskKit.dms",
     "3.5\" IDE hard disk installation kit and partitioning/formatting software suite for the Amiga 1200."},

    // 39. Tröps & Hierl Computertechnik EPEX 2000
    {39, "epex2000", "EPEX 2000 (Epromexpress Dual-Socket Burner)", "Trops & Hierl Computertechnik", 1989,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II", "Dual-Socket 16-Bit Word EPROM Programmer",
     MiscExpansionCard::kCatEprommer, kMxZ2, 0, 0, 0, false, false, false,
     "drivers/misc_epex2000_install.adf", "manuals/misc_epex2000_manual.txt", "", "",
     "Zorro II high-speed dual-socket 28-pin Textool EPROM programmer supporting simultaneous 16-bit word burning and EPROM copying."},

    // 40. Tröps & Hierl Computertechnik EXPO I
    {40, "expo", "EXPO I Zorro II Interface", "Trops & Hierl Computertechnik", 1988,
     "A1500, A2000, A2500", "Zorro II", "Zorro II I/O & Laboratory Expansion Card",
     MiscExpansionCard::kCatProtoIo, kMxA2k, 0, 0, 0, false, false, false,
     "drivers/misc_expo_install.adf", "manuals/misc_expo_manual.txt", "", "",
     "Zorro II laboratory I/O and expansion card for the Amiga 2000."},

    // 41. GM Elettronica Amigafax
    {41, "gmamigafax", "GM Elettronica Amigafax", "GM Elettronica", 1991,
     "All Amiga Models", "Serial / Parallel Port", "Radio Data Decoder (RTTY / CW / Weather Fax)",
     MiscExpansionCard::kCatRadioCodec, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_gmamigafax_install.adf", "manuals/misc_gmamigafax_manual.txt", "", "",
     "External radio frequency data decoder for RTTY, CW Morse, and Weather Fax with front-panel resonance filter control."},

    // 42. Kupke Golem Promer
    {42, "golempromer", "Golem Promer (1 Mbit Kickstart EPROM Burner)", "Kupke", 1988,
     "A1000, A500", "Side Expansion Port", "28-Pin 27xxx EPROM Programmer (up to 1 Mbit + Byte Split)",
     MiscExpansionCard::kCatEprommer, kMxA1k | kMxA500, 0, 0, 0, false, false, false,
     "drivers/misc_golempromer_install.adf", "manuals/misc_golempromer_manual.txt", "", "",
     "Side-slot EPROM programmer for 27xxx EPROMs up to 1 Mbit with Even/Odd byte splitting for burning Kickstart ROMs."},

    // 43. Hypertek / Silicon Springs Development G.O.M.F. 3.0
    {43, "gomf3", "G.O.M.F. 3.0 ('Get Outa My Face')", "Hypertek / Silicon Springs Development", 1988,
     "A1000, A500, A1500, A2000, A2500", "Paula Socket + Pushbutton", "Hardware Guru Meditation & System Error Interceptor",
     MiscExpansionCard::kCatFreezer, kMxA1k | kMxA500 | kMxA2k, 0, 0, 0, false, false, true,
     "drivers/misc_gomf3_install.adf", "manuals/misc_gomf3_manual.txt",
     "", "drivers/GOMF-30.dms",
     "Paula-socket hardware button and system error handler that intercepts Guru Meditation crashes and recovers running tasks."},

    // 44. Euphonics Lightworks Graphics Synthesizer (GS-100)
    {44, "gs100", "Lightworks Graphics Synthesizer (GS-100)", "Euphonics", 1992,
     "All Amiga Models", "Parallel Port", "10-Slider Real-Time Multimedia Visual Synthesizer",
     MiscExpansionCard::kCatLightingLaser, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_gs100_install.adf", "manuals/misc_gs100_manual.txt", "", "",
     "Parallel port control surface with 10 analog sliders and audio/MIDI triggers for real-time Amiga graphics show manipulation."},

    // 45. Karl J. Ebensberger / C-Data HAM-FAX
    {45, "hamfax", "HAM-FAX VLF Weather Fax Receiver", "Karl J. Ebensberger / C-Data", 1988,
     "All Amiga Models", "Joystick Port (DB9)", "4-Channel Central European VLF Weather Fax Receiver & Decoder",
     MiscExpansionCard::kCatRadioCodec, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_hamfax_install.adf", "manuals/misc_hamfax_manual.txt",
     "", "drivers/HamFax-31.dms",
     "External VLF weather fax receiver and joystick-port decoder with 4 selectable European meteorological frequencies."},

    // 46. Interactive Video Systems Bare 2000 Proto Card
    {46, "ivs2000proto", "Bare 2000 Proto Card", "Interactive Video Systems (IVS)", 1988,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II", "Passive Zorro II Prototyping Board (72x DIP-16 Area)",
     MiscExpansionCard::kCatProtoIo, kMxZ2, 0, 0, 0, false, false, false,
     "drivers/misc_ivs2000proto_install.adf", "manuals/misc_ivs2000proto_manual.txt", "", "",
     "Passive Zorro II prototyping card with 0.1\" grid accommodating up to 72 16-pin DIP ICs plus DB25/DB9 connectors."},

    // 47. Prima M1201A
    {47, "m1201a", "M1201A Clockport RTC (OKI M6242)", "Prima", 1993,
     "A1200, A1200HD", "A1200 Clockport ($D80001)", "Real-Time Clock (OKI M6242 Clockport)",
     MiscExpansionCard::kCatRtc, kMxA1200, 0, 0, 0, true, false, false,
     "drivers/misc_m1201a_install.adf", "manuals/misc_m1201a_manual.txt", "", "",
     "OKI M6242 real-time clock module with CR2032 coin-cell holder for the A1200 internal clock port."},

    // 48. Message Computer MCT-1000 Realtime Clock
    {48, "mct1000", "MCT-1000 Realtime Clock", "Message Computer", 1988,
     "A1000", "A1000 Side Expansion Port", "Real-Time Clock with Write-Protect Switch (A1000 Side Slot)",
     MiscExpansionCard::kCatRtc, kMxA1k, 0, 0, 0, true, false, false,
     "drivers/misc_mct1000_install.adf", "manuals/misc_mct1000_manual.txt", "", "",
     "External battery-backed real-time clock for the Amiga 1000 side expansion port with front write-protect switch."},

    // 49. ICS Electronics MET-1
    {49, "met1", "MET-1 Meteosat Weather Satellite Receiver", "ICS Electronics", 1989,
     "All Amiga Models", "Parallel Port (via Amiga-Fax) / Audio & Video Out", "137 MHz Meteosat Weather Satellite Receiver & AM Demodulator",
     MiscExpansionCard::kCatRadioCodec, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_met1_install.adf", "manuals/misc_met1_manual.txt", "", "",
     "Dedicated Meteosat weather satellite radio receiver with built-in AM demodulator and audio/video output for Amiga-Fax."},

    // 50. Micro Forge Clock/Calendar Card
    {50, "microforgeclock", "Clock/Calendar Card", "Micro Forge", 1986,
     "A1000", "A1000 Zorro I / 86-Pin Side Slot", "Real-Time Clock (A1000 Zorro I)",
     MiscExpansionCard::kCatRtc, kMxA1k, 0, 0, 0, true, false, false,
     "drivers/misc_microforgeclock_install.adf", "manuals/misc_microforgeclock_manual.txt", "", "",
     "Battery-backed real-time clock/calendar card for the Amiga 1000 86-pin side expansion or Micro Forge 7-Slot chassis."},

    // 51. M. Hell Datentechnik MultiModeInterface (MMI)
    {51, "mmi", "MultiModeInterface (MMI)", "M. Hell Datentechnik", 1990,
     "All Amiga Models", "Joystick Port (DB9)", "128-Grayscale Weather Fax / RTTY / CW Radio Data Decoder",
     MiscExpansionCard::kCatRadioCodec, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_mmi_install.adf", "manuals/misc_mmi_manual.txt", "", "",
     "Joystick port radio data decoder supporting 128-level grayscale FM Weather Fax (1900 Hz subcarrier), RTTY, and CW."},

    // 52. Microbotics MouseTime
    {52, "mousetime", "MouseTime", "Microbotics", 1987,
     "A1000", "A1000 Joystick / 2nd Mouse Port (DB9)", "Real-Time Clock (A1000 Port 2)",
     MiscExpansionCard::kCatRtc, kMxA1k, 0, 0, 0, true, false, false,
     "drivers/misc_mousetime_install.adf", "manuals/misc_mousetime_manual.txt",
     "", "drivers/Mousetime.lha",
     "AAA battery-backed real-time clock module for the Amiga 1000 2nd mouse/joystick port with passthrough."},

    // 53. Jürgen Kommos Multi Eprommer
    {53, "multieprommer", "Multi Eprommer (24/28/32/40-Pin Burner)", "Jurgen Kommos", 1992,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II (AutoConfig 3/1)", "Universal 2716..27C040 / 40-Pin 16-Bit EPROM Programmer",
     MiscExpansionCard::kCatEprommer, kMxZ2, 3, 1, 0, false, false, false,
     "drivers/misc_multieprommer_install.adf", "manuals/misc_multieprommer_manual.txt", "", "",
     "Zorro II AutoConfig (3/1) universal EPROM burner with two sockets supporting 24/28/32-pin and 40-pin 16-bit Kickstart EPROMs."},

    // 54. Tröps Computertechnik Multi I/O
    {54, "multiio", "Multi I/O (3x NEC D8255 72-Line PIA + Proto)", "Trops Computertechnik", 1987,
     "A1000", "A1000 Side Expansion Port", "72-Line Programmable Digital I/O (3x NEC D8255) & Breadboard",
     MiscExpansionCard::kCatProtoIo, kMxA1k, 0, 0, 0, false, false, false,
     "drivers/misc_multiio_install.adf", "manuals/misc_multiio_manual.txt", "", "",
     "External A1000 side-slot prototyping and digital I/O board with three NEC D8255 PIA chips providing 72 programmable I/O lines."},

    // 55. Miky Wenngatz / Computer Corner MW 500
    {55, "mw500", "MW 500 Desktop Case", "Miky Wenngatz / Computer Corner", 1990,
     "A500, A500+", "A500 Desktop Case Conversion", "Desktop Case Conversion with Dual FDD & 3.5\" HDD Bays",
     MiscExpansionCard::kCatSystemUpgrade, kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_mw500_install.adf", "manuals/misc_mw500_manual.txt", "", "",
     "Desktop conversion kit for the Amiga 500/500+ accommodating two internal floppy drives, a 3.5\" hard disk, and side expansions."},

    // 56. Black Knight Peripherals No More Switches
    {56, "nomoreswitches", "No More Switches (8x NVRAM Gary Switches)", "Black Knight Peripherals", 1992,
     "A500, A500+, A1500, A2000, A2500", "Gary Chip Socket Adapter", "8-Channel Software-Controlled NVRAM Electronic Switcher",
     MiscExpansionCard::kCatSystemUpgrade, kMxA500 | kMxA500P | kMxA2k, 0, 0, 0, false, false, false,
     "drivers/misc_nomoreswitches_install.adf", "manuals/misc_nomoreswitches_manual.txt", "", "",
     "Gary-socket board providing 8 software-controlled battery-backed electronic switches to replace mechanical Kickstart/RAM switches."},

    // 57. Data & Electronics Nordic Power / Nordic Power LC
    {57, "nordicpower", "Nordic Power / Nordic Power LC", "Data & Electronics", 1989,
     "A1000, A500, A1500, A2000, A2500", "Side Expansion Port / A2000 86-Pin CPU Slot", "Freezer & System Monitor Cartridge (64 KB ROM + 32 KB RAM)",
     MiscExpansionCard::kCatFreezer, kMxA1k | kMxA500 | kMxA2k, 0, 0, 0, false, false, true,
     "drivers/misc_nordicpower_install.adf", "manuals/misc_nordicpower_manual.txt",
     "manuals/NordicPower.pdf", "",
     "64 KB ROM + 32 KB SRAM Freezer cartridge with trainer generator, sprite/audio ripper, slow-motion control, and 68000 monitor."},

    // 58. Overview Systems Overview A.P.T.
    {58, "overviewapt", "Overview A.P.T. (137 MHz Satellite Demodulator)", "Overview Systems", 1989,
     "All Amiga Models", "Parallel Port (via AVT / Weather Fax Decoder)", "AM-to-AFSK FM Weather Satellite Fax Demodulator",
     MiscExpansionCard::kCatRadioCodec, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_overviewapt_install.adf", "manuals/misc_overviewapt_manual.txt",
     "manuals/OverviewAPT.pdf", "",
     "Converts 137 MHz GOES / polar-orbiting weather satellite AM Fax signals into AFSK FM Fax for the Amiga Video Terminal."},

    // 59. Silent Paw Productions PAWS 1200
    {59, "paws1200", "PAWS 1200 (Portable Amiga Work Station + 10.4\" LCD)", "Silent Paw Productions", 1995,
     "A1200, A1200HD", "A1200 Portable Workstation Case + RGB LCD", "Portable Workstation Case with 10.4\" 640x480 Color LCD",
     MiscExpansionCard::kCatSystemUpgrade, kMxA1200, 0, 0, 0, false, false, false,
     "drivers/misc_paws1200_install.adf", "manuals/misc_paws1200_manual.txt", "", "",
     "Portable expansion workstation case for the Amiga 1200 with integrated 10.4\" 640x480 15 kHz RGB LCD panel."},

    // 60. Phoenix Microtechnologies Phoenix Board
    {60, "phoenix", "Phoenix Board (A1000 Enhanced ECS Motherboard)", "Phoenix Microtechnologies", 1990,
     "A1000", "A1000 Replacement Motherboard (AutoConfig 2101/34)", "2 MB ECS Chip RAM + 8 MB Fast RAM + 68882 FPU + NCR 5380 SCSI + Zorro II",
     MiscExpansionCard::kCatSystemUpgrade, kMxA1k, 2101, 34, 8192, true, false, false,
     "drivers/misc_phoenix_install.adf", "manuals/misc_phoenix_manual.txt",
     "manuals/Phoenix.pdf", "drivers/Phoenix-J.dms",
     "Enhanced replacement A1000 motherboard with 2 MB ECS Chip RAM, up to 8 MB Fast RAM, 68882 FPU, autoboot 5380 SCSI (2101/34), Zorro II slot, B2000 video slot, and RTC."},

    // 61. Edotronik PIC-Universal
    {61, "picuniversal", "PIC-Universal Prototyping Card", "Edotronik", 1992,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II (AutoConfig 2064/6)", "Buffered Zorro II AutoConfig Breadboard & Prototyping Card",
     MiscExpansionCard::kCatProtoIo, kMxZ2, 2064, 6, 0, false, false, false,
     "drivers/misc_picuniversal_install.adf", "manuals/misc_picuniversal_manual.txt", "", "",
     "Zorro II AutoConfig (2064/6) prototyping card with full bidirectional address/data bus buffering and breadboard area."},

    // 62. HDP Electronics Power 32
    {62, "power32", "Power 32 CD32 Interface Expander", "HDP Electronics", 1995,
     "CD32", "CD32 182-Pin Rear Expansion Slot", "CD32 IDE Hard Disk + Parallel + External Floppy + RGB + PC Keyboard Dock",
     MiscExpansionCard::kCatCd32Dock, kMxCD32, 0, 0, 0, false, true, false,
     "drivers/misc_power32_install.adf", "manuals/misc_power32_manual.txt", "", "",
     "External CD32 expansion box adding internal 40-pin 3.5\" IDE hard disk, Centronics parallel port, DB23 analog RGB, DB23 floppy, and 5-pin DIN PC keyboard."},

    // 63. Premier Micros Control Centre
    {63, "premierstand", "Control Centre Monitor Stand", "Premier Micros", 1989,
     "A500, A500+", "Mouse & Joystick Port Extension", "Monitor Stand, Disk Storage & Port Relocator",
     MiscExpansionCard::kCatSystemUpgrade, kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_premierstand_install.adf", "manuals/misc_premierstand_manual.txt", "", "",
     "Monitor stand and disk storage organizer for the A500/A500+ with side-relocated mouse and joystick ports."},

    // 64. Olaf Boehm & Joerg Zanger Pro Access
    {64, "proaccess", "Pro Access Freezer", "Olaf Boehm & Joerg Zanger", 1989,
     "A1000, A500", "Side Expansion Port", "Freezer & System Monitor Cartridge (Predecessor to Action Replay)",
     MiscExpansionCard::kCatFreezer, kMxA1k | kMxA500, 0, 0, 0, false, false, true,
     "drivers/misc_proaccess_install.adf", "manuals/misc_proaccess_manual.txt",
     "manuals/ProAccess.pdf", "",
     "Rare side-slot Freezer cartridge created by the authors of Action Replay with freeze button, slow-motion control, and 68000 monitor."},

    // 65. Elsat ProModule (Shuttle)
    {65, "promodule", "ProModule (Shuttle) CD32-to-A1200 Expander", "Elsat", 1995,
     "CD32", "CD32 182-Pin Rear Expansion Slot (AutoConfig 17740/1)", "CD32 Workstation Dock (8 MB Fast RAM + IDE HDD + Floppy + Parallel/Serial + RTC)",
     MiscExpansionCard::kCatCd32Dock, kMxCD32, 17740, 1, 8192, true, true, false,
     "drivers/misc_promodule_install.adf", "manuals/misc_promodule_manual.txt",
     "manuals/ProModule.pdf", "drivers/ProModule.dms",
     "Turns the CD32 into a full A1200 with up to 8 MB 72-pin SIMM Fast RAM, 3.5\" IDE hard disk, external floppy, parallel/serial ports, AT keyboard, and RTC (17740/1,3)."},

    // 66. Akron Systems Development Protoboard-II
    {66, "protoboard2", "Protoboard-II", "Akron Systems Development", 1988,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II", "Zorro II Prototyping Card (119x DIP-16 + PLCC/PGA Area)",
     MiscExpansionCard::kCatProtoIo, kMxZ2, 0, 0, 0, false, false, false,
     "drivers/misc_protoboard2_install.adf", "manuals/misc_protoboard2_manual.txt", "", "",
     "Large Zorro II prototyping board holding up to 119 16-pin DIP chips plus PLCC/PGA sockets and optional AutoConfig logic."},

    // 67. Pangolin Laser Software QuadMod16 (QM16)
    {67, "qm16", "QuadMod16 (QM16) Laser Display Controller", "Pangolin Laser Software", 1991,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II", "16-Bit XYZ-RGB-I ILDA Laser Show Galvo Controller",
     MiscExpansionCard::kCatLightingLaser, kMxZ2, 0, 0, 0, false, false, false,
     "drivers/misc_qm16_install.adf", "manuals/misc_qm16_manual.txt", "", "",
     "Zorro II 16-bit bipolar (-5V..+5V) XYZ galvo and RGB-Intensity analog/digital laser show display controller."},

    // 68. Pangolin Laser Software QuadMod8 (QM8)
    {68, "qm8", "QuadMod8 (QM8) Laser Display Controller", "Pangolin Laser Software", 1989,
     "A1500, A2000, A2500, A3000", "Paula Socket Adapter", "4-Channel Independent XY-I / XYZ-I Paula Laser Show Controller",
     MiscExpansionCard::kCatLightingLaser, kMxA2k | kMxA3k, 0, 0, 0, false, false, false,
     "drivers/misc_qm8_install.adf", "manuals/misc_qm8_manual.txt",
     "manuals/QuadMod8.pdf", "",
     "Paula-socket adapter separating the Amiga's 4 mixed audio channels into 4 independent DC-coupled XY-I/XYZ-I laser show control signals."},

    // 69. Expert Services Rejuvenator
    {69, "rejuvenator", "Rejuvenator (A1000 2 MB ECS Chipset Upgrade)", "Expert Services", 1989,
     "A1000", "A1000 InternalDaughterboard Replacement", "A1000 1 MB / 2 MB 8372B Fat Agnus Chip RAM + ECS Denise + RTC Upgrade",
     MiscExpansionCard::kCatSystemUpgrade, kMxA1k, 0, 0, 0, true, false, false,
     "drivers/misc_rejuvenator_install.adf", "manuals/misc_rejuvenator_manual.txt",
     "manuals/Rejuvenator.pdf", "",
     "Replaces the A1000 WCS daughterboard to install a 1 MB or 2 MB 8372B Big Agnus, Super Denise ECS, Kickstart ROM, and battery-backed RTC."},

    // 70. Rex Datentechnik Eprommer 9203 (Quickbyte V)
    {70, "rex9203", "Rex Eprommer 9203 (Quickbyte V)", "Rex Datentechnik", 1989,
     "A1000, A500, A500+, A1500, A2000, A2500", "Parallel Port + Joystick Port Power", "Parallel Port EPROM Programmer (up to 27512)",
     MiscExpansionCard::kCatEprommer, kMxA1k | kMxA500 | kMxA500P | kMxA2k, 0, 0, 0, false, false, false,
     "drivers/misc_rex9203_install.adf", "manuals/misc_rex9203_manual.txt",
     "manuals/Rex9203.pdf", "drivers/Quickbyte-20.dms",
     "Parallel port dual-voltage EPROM programmer supporting 2716 through 27512 EPROMs with Quickbyte V burning software."},

    // 71. Rex Datentechnik VIA Expander (9205)
    {71, "rex9205", "VIA Expander 9205 (6522 VIA + Breadboard)", "Rex Datentechnik", 1989,
     "A1000, A500, A500+", "Side Expansion Port (with Passthrough)", "MOS 6522 VIA I/O & 33x62 Breadboard Prototyping Card",
     MiscExpansionCard::kCatProtoIo, kMxA1k | kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_rex9205_install.adf", "manuals/misc_rex9205_manual.txt",
     "manuals/RexDatentechnik_ViaExpander9205.pdf", "",
     "Side-slot prototyping card with 33x62 breadboard, DIP-configurable address decoding, INT6 interrupt support, and passthrough."},

    // 72. Rex Datentechnik Virus Detector (9213)
    {72, "rex9213", "Rex Virus Detector 9213", "Rex Datentechnik", 1990,
     "A1000, A500, A500+, A1500, A2000, A2500, A3000, A4000", "External Floppy Port (DB23)", "Hardware Floppy Write-Gate & Bootblock Virus Alarm",
     MiscExpansionCard::kCatDiagSecurity, kMxA1k | kMxA500 | kMxA500P | kMxZ2, 0, 0, 0, false, false, false,
     "drivers/misc_rex9213_install.adf", "manuals/misc_rex9213_manual.txt", "", "",
     "Floppy bus hardware monitor that alerts on unauthorized disk write-gate / bootblock write attempts."},

    // 73. Rex Datentechnik Amiga Bremse (9223)
    {73, "rex9223", "Rex Amiga Bremse 9223 (Slow-Motion Controller)", "Rex Datentechnik", 1990,
     "A1000, A500, A500+", "Side Expansion Port", "Stepless Hardware CPU Slow-Motion Controller",
     MiscExpansionCard::kCatFreezer, kMxA1k | kMxA500 | kMxA500P, 0, 0, 0, false, false, true,
     "drivers/misc_rex9223_install.adf", "manuals/misc_rex9223_manual.txt", "", "",
     "Side-slot stepless hardware slow-motion controller with potentiometer, bypass switch, and speed/power indicator LEDs."},

    // 74. Rex Datentechnik Relay Card (9224)
    {74, "rex9224", "Relay Card 9224 (8x 24V/5A Relays + 8x TTL In)", "Rex Datentechnik", 1990,
     "A1000, A500, A500+", "Side Expansion Port", "8-Channel 24V/5A Power Relay & 8-Channel TTL Input Card",
     MiscExpansionCard::kCatProtoIo, kMxA1k | kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_rex9224_install.adf", "manuals/misc_rex9224_manual.txt", "", "",
     "Side-slot industrial control board with 8x 24VDC/5A relays (with per-relay status LEDs), 8x TTL inputs, and header for Relay Sandwich 9225."},

    // 75. Rex Datentechnik Relay Sandwich (9225)
    {75, "rex9225", "Relay Sandwich 9225 (16x Relays + 16x TTL In)", "Rex Datentechnik", 1990,
     "A1000, A500, A500+", "Side Expansion Port (Sandwich on 9224)", "16-Channel 24V/5A Relay & 16-Channel TTL Input Expansion",
     MiscExpansionCard::kCatProtoIo, kMxA1k | kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_rex9225_install.adf", "manuals/misc_rex9225_manual.txt", "", "",
     "Daughterboard for the Rex 9224 Relay Card adding 8 additional 24VDC/5A relays and 8 additional TTL inputs (16 total)."},

    // 76. Rex Datentechnik Optical Sandwich Card (9237)
    {76, "rex9237", "Optical Sandwich Card 9237 (Opto-Isolated I/O)", "Rex Datentechnik", 1990,
     "A1000, A500, A500+", "Side Expansion Port (Sandwich on 9224)", "Opto-Coupled Galvanically Isolated Digital I/O Expansion",
     MiscExpansionCard::kCatProtoIo, kMxA1k | kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_rex9237_install.adf", "manuals/misc_rex9237_manual.txt", "", "",
     "Opto-isolated input/output sandwich daughterboard for the Rex 9224 industrial interface."},

    // 77. Individual Computers RTC Module
    {77, "rtcmodule", "Individual Computers RTC Module", "Individual Computers", 2011,
     "A500, A500+, A600, A1200, A2000, A3000, A4000", "Clockport ($D80001 / A604n / ACA1220 / ACA1232)", "Real-Time Clock (Universal Clockport)",
     MiscExpansionCard::kCatRtc, kMxA500 | kMxA500P | kMxA600 | kMxA1200 | kMxZ2, 0, 0, 0, true, false, false,
     "drivers/misc_rtcmodule_install.adf", "manuals/misc_rtcmodule_manual.txt", "", "",
     "Battery-backed real-time clock module for the A1200 internal clock port, A604/A604n, A500+ clockport adapters, and ACA accelerators."},

    // 78. MSoft ScanMate
    {78, "scanmate", "ScanMate DSP Radio Data Codec", "MSoft", 1993,
     "All Amiga Models", "Parallel Port", "DSP-Based Multi-Channel FM/AM Radio Data Decoder & Transceiver",
     MiscExpansionCard::kCatRadioCodec, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_scanmate_install.adf", "manuals/misc_scanmate_manual.txt", "", "",
     "DSP-based parallel port radio data codec with up to 3 RX/TX RCA channels for FM and AM shortwave data decoding."},

    // 79. DKB SecureKey
    {79, "securekey", "SecureKey Boot Password Controller", "DKB", 1991,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II (AutoConfig 2012/9)", "Zorro II Boot-Time Password Access Control Card",
     MiscExpansionCard::kCatDiagSecurity, kMxZ2, 2012, 9, 0, false, false, false,
     "drivers/misc_securekey_install.adf", "manuals/misc_securekey_manual.txt",
     "manuals/SecureKey.pdf", "",
     "Zorro II AutoConfig (2012/9) hardware security board requiring password authentication on cold or warm boot (locks after 3 failed tries)."},

    // 80. Skyles Electric Works Clock for Amiga
    {80, "skylesclock", "Clock for Amiga", "Skyles Electric Works", 1986,
     "A1000", "A1000 Side Expansion Port", "Real-Time Clock (A1000 Side Expansion)",
     MiscExpansionCard::kCatRtc, kMxA1k, 0, 0, 0, true, false, false,
     "drivers/misc_skylesclock_install.adf", "manuals/misc_skylesclock_manual.txt", "", "",
     "Early external battery-backed real-time clock module for the Amiga 1000 side expansion port."},

    // 81. W & W Stick-Tuner
    {81, "sticktuner", "Stick-Tuner Multi-Mode Auto-Fire Module", "W & W", 1993,
     "All Amiga Models", "Joystick Port (DB9)", "Multi-Mode Programmable Joystick Auto-Fire Adapter",
     MiscExpansionCard::kCatDiagSecurity, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_sticktuner_install.adf", "manuals/misc_sticktuner_manual.txt", "", "",
     "DB9 joystick port adapter providing push-button selectable Super, Inverse, and Permanent Auto-Fire modes."},

    // 82. Utilities Unlimited Super-Card Ami II
    {82, "supercardami2", "Super-Card Ami II", "Utilities Unlimited", 1990,
     "All Amiga Models", "Internal / External Floppy Disk Controller Tap", "Hardware Flux-Level Floppy Disk Backup System",
     MiscExpansionCard::kCatDiagSecurity, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_supercardami2_install.adf", "manuals/misc_supercardami2_manual.txt",
     "manuals/SuperCardAmi2.pdf", "",
     "Hardware disk backup controller capable of duplicating copy-protected Amiga floppy disks with automatic protection detection and RPM calibration."},

    // 83. Bonito Peter Walter Bonito-Supercom
    {83, "supercom", "Bonito-Supercom", "Bonito Peter Walter", 1989,
     "All Amiga Models", "Parallel Port", "Shortwave Weather Fax / RTTY / SYNOP / NAVTEX Decoder",
     MiscExpansionCard::kCatRadioCodec, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_supercom_install.adf", "manuals/misc_supercom_manual.txt", "", "",
     "Parallel port shortwave meteorological Weather Fax, RTTY, SYNOP, and NAVTEX radio data receiver interface."},

    // 84. Paravision / Microbotics SX-1
    {84, "sx1", "SX-1 CD32-to-A1200 Expansion Dock", "Paravision / Microbotics", 1994,
     "CD32", "CD32 182-Pin Rear Expansion Slot (AutoConfig 1010/129)", "CD32 Workstation Dock (8 MB Fast RAM + 2.5\" IDE HDD + Floppy + Parallel/Serial + RTC)",
     MiscExpansionCard::kCatCd32Dock, kMxCD32, 1010, 129, 8192, true, true, false,
     "drivers/misc_sx1_install.adf", "manuals/misc_sx1_manual.txt",
     "manuals/SX-1.pdf", "drivers/SX1.dms",
     "Turns the CD32 into an A1200 workstation with up to 8 MB SIMM Fast RAM, 2.5\" IDE hard disk, FMV passthrough, external floppy, RGB/VGA, parallel/serial, and RTC (1010/129,193)."},

    // 85. DCE SX 32 Mk1
    {85, "sx32", "SX 32 Mk1 CD32 Expansion Module", "DCE", 1995,
     "CD32", "CD32 182-Pin Rear Expansion Bay (AutoConfig 8704/0)", "CD32 Internal A1200 Dock (8 MB Fast RAM + 2.5\" IDE HDD + Floppy + Parallel/Serial + RTC)",
     MiscExpansionCard::kCatCd32Dock, kMxCD32, 8704, 0, 8192, true, true, false,
     "drivers/misc_sx32_install.adf", "manuals/misc_sx32_manual.txt",
     "manuals/SX32Mk2.pdf", "",
     "Internal CD32 expansion bay module adding up to 8 MB Fast RAM, 2.5\" IDE hard drive, RGB/VGA 15-pin, external floppy, parallel/serial, keyboard, and RTC (8704/0)."},

    // 86. DCE SX 32 Mk2
    {86, "sx32mk2", "SX 32 Mk2 Compact CD32 Expansion Module", "DCE", 1996,
     "CD32", "CD32 182-Pin Rear Expansion Bay (AutoConfig 8704/0)", "Compact CD32 Internal A1200 Dock (8 MB Fast RAM + 2.5\" IDE HDD + Floppy + Parallel/Serial + RTC)",
     MiscExpansionCard::kCatCd32Dock, kMxCD32, 8704, 0, 8192, true, true, false,
     "drivers/misc_sx32mk2_install.adf", "manuals/misc_sx32mk2_manual.txt",
     "manuals/SX32Mk2.pdf", "",
     "Compact second-generation internal CD32 expansion module with 8 MB 72-pin SIMM Fast RAM, 2.5\" IDE hard disk, RGB/VGA, external floppy, parallel/serial, and RTC (8704/0)."},

    // 87. Evolution Computer Systems / Nordsoft System Protect
    {87, "systemprotect", "System Protect (68000 Socket Boot Guard)", "Evolution Computer Systems / Nordsoft", 1990,
     "A1500, A2000, A2500", "A2000 68000 CPU Socket Adapter", "Multi-User Boot Password & Drive Access Lock Board",
     MiscExpansionCard::kCatDiagSecurity, kMxA2k, 0, 0, 0, false, false, false,
     "drivers/misc_systemprotect_install.adf", "manuals/misc_systemprotect_manual.txt", "", "",
     "68000 socket hardware security adapter for the A2000 providing multi-user startup password protection, RAM wipe, and drive lockouts."},

    // 88. ECR Elettronica T-Dec
    {88, "tdec", "T-Dec Teletext Decoder", "ECR Elettronica", 1992,
     "All Amiga Models", "Parallel Port + Composite Video In", "PAL TV VBI Teletext Receiver & Page Capture Decoder",
     MiscExpansionCard::kCatTeletext, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_tdec_install.adf", "manuals/misc_tdec_manual.txt", "", "",
     "Parallel port PAL Teletext decoder with composite video input saving Teletext pages as custom, ASCII, or IFF images."},

    // 89. Elsat Teletext / ProTel
    {89, "teletext", "Teletext / ProTel (300 Pages/Min VBI Digitizer)", "Elsat", 1996,
     "All Amiga Models", "Parallel Port + Composite Video In", "High-Speed 300 Pages/Min PAL VBI Teletext Decoder",
     MiscExpansionCard::kCatTeletext, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_teletext_install.adf", "manuals/misc_teletext_manual.txt",
     "manuals/VTex.pdf", "drivers/Teletext-en-161.dms",
     "High-speed parallel port Teletext decoder (FG24 variant) digitizing the 50 VBI lines of each TV frame to capture 300 Teletext pages/minute."},

    // 90. ECR Elettronica Televideo Mk II
    {90, "televideo2", "Televideo Mk II Teletext Decoder", "ECR Elettronica", 1990,
     "All Amiga Models", "Parallel Port + Composite Video In", "PAL TV VBI Teletext / Televideo Decoder",
     MiscExpansionCard::kCatTeletext, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_televideo2_install.adf", "manuals/misc_televideo2_manual.txt", "", "",
     "Parallel port Televideo / Teletext decoder capturing and exporting broadcast Teletext pages to ASCII or IFF."},

    // 91. Byte by Byte TIC
    {91, "tic", "TIC (A1000 Mouse Port Clock)", "Byte by Byte", 1987,
     "A1000", "A1000 2nd Mouse / Joystick Port (DB9)", "Real-Time Clock (A1000 Port 2)",
     MiscExpansionCard::kCatRtc, kMxA1k, 0, 0, 0, true, false, false,
     "drivers/misc_tic_install.adf", "manuals/misc_tic_manual.txt", "", "",
     "Battery-backed real-time clock module plugging into the Amiga 1000 second mouse/joystick port."},

    // 92. Amazing Devices Time Lord
    {92, "timelord", "Time Lord (A1000 CIA Socket Clock)", "Amazing Devices", 1987,
     "A1000", "A1000 8520 CIA Socket Adapter", "Real-Time Clock (A1000 CIA Socket)",
     MiscExpansionCard::kCatRtc, kMxA1k, 0, 0, 0, true, false, false,
     "drivers/misc_timelord_install.adf", "manuals/misc_timelord_manual.txt", "", "",
     "Internal battery-backed real-time clock daughterboard installing into the Amiga 1000 8520 CIA socket (read via Gettl/Settl)."},

    // 93. Applied Engineering TimeMaster 500
    {93, "timemaster", "TimeMaster 500", "Applied Engineering", 1990,
     "A500", "A500 Trapdoor Slot", "Real-Time Clock (A500 Trapdoor)",
     MiscExpansionCard::kCatRtc, kMxA500, 0, 0, 0, true, false, false,
     "drivers/misc_timemaster_install.adf", "manuals/misc_timemaster_manual.txt", "", "",
     "Battery-backed real-time clock expansion for the Amiga 500 trapdoor slot."},

    // 94. C-Ltd. TimeSaver
    {94, "timesaver", "TimeSaver (A1000 Keyboard Port Clock + Macros)", "C-Ltd.", 1987,
     "A1000", "A1000 RJ10 Keyboard Port Inline Module", "Real-Time Clock & Hardware Keyboard Macro Expander",
     MiscExpansionCard::kCatRtc, kMxA1k, 0, 0, 0, true, false, false,
     "drivers/misc_timesaver_install.adf", "manuals/misc_timesaver_manual.txt",
     "manuals/TimeSaver.pdf", "",
     "Battery-backed real-time clock and hardware keystroke macro expander connecting inline between the A1000 and its keyboard."},

    // 95. Ambitious Technologies Toaster Oven
    {95, "toasteroven", "Toaster Oven", "Ambitious Technologies", 1993,
     "A3000, A3000T, A4000, A4000T", "A3000 / A4000 Video Toaster Enclosure", "Video Toaster Cooling & Expansion Sub-Chassis",
     MiscExpansionCard::kCatSystemUpgrade, kMxA3k | kMxA4k, 0, 0, 0, false, false, false,
     "drivers/misc_toasteroven_install.adf", "manuals/misc_toasteroven_manual.txt", "", "",
     "Dedicated auxiliary cooling and expansion bay sub-chassis designed for A3000/A4000 Video Toaster workstations."},

    // 96. TOMS CD32 Interface Expander
    {96, "tomscd32expander", "CD32 Interface Expander (RGB + External Floppy)", "TOMS", 1996,
     "CD32", "CD32 182-Pin Rear Expansion Slot", "CD32 Analog RGB DB23 + External Floppy DB23 Interface",
     MiscExpansionCard::kCatCd32Dock, kMxCD32, 0, 0, 0, false, false, false,
     "drivers/misc_tomscd32expander_install.adf", "manuals/misc_tomscd32expander_manual.txt", "", "",
     "Slim external CD32 rear-slot adapter providing a standard Amiga DB23 male analog RGB video port and DB23 female external floppy drive port."},

    // 97. Print-Technik TTD-100 Teletext Decoder
    {97, "ttd100", "TTD-100 Teletext Decoder", "Print-Technik", 1989,
     "All Amiga Models", "Parallel Port + Composite Video In", "PAL TV VBI Teletext Receiver & ASCII/IFF Page Saver",
     MiscExpansionCard::kCatTeletext, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_ttd100_install.adf", "manuals/misc_ttd100_manual.txt",
     "manuals/TTD100.pdf", "",
     "External parallel port PAL Teletext decoder with RCA composite video input and page export to custom, ASCII, or IFF format."},

    // 98. Combitec User Port
    {98, "userport", "Combitec User Port (32x TTL + 8x 220V Triac/Relay)", "Combitec", 1988,
     "A500, A500+", "A500 Side Expansion Port (with Passthrough)", "2x16 Programmable TTL I/O + 8x 220V Phase-Control Triac/Relay Interface",
     MiscExpansionCard::kCatProtoIo, kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_userport_install.adf", "manuals/misc_userport_manual.txt", "", "",
     "Side-slot industrial controller with 2x16 programmable TTL I/O lines, integrated timer, 8-channel 220V Triac dimmer, and 8-channel 220V Relay driver."},

    // 99. Superformance Video-Backup Amiga
    {99, "videobackup", "Video-Backup Amiga (VHS VCR Tape Streamer)", "Superformance", 1990,
     "All Amiga Models", "RGB Video Port + Serial Port", "VHS Videotape Hard Disk & Floppy Streamer Backup System",
     MiscExpansionCard::kCatDiagSecurity, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_videobackup_install.adf", "manuals/misc_videobackup_manual.txt",
     "manuals/VideoBackup-214.txt", "drivers/VideoBackup-214.dms",
     "Encodes digital hard disk and floppy disk backups onto standard VHS/S-VHS videotapes via the RGB and serial ports with Reed-Solomon error correction."},

    // 100. Wiegand Video-Daten-Systeme VD 2000 Channel VIDEODAT Decoder
    {100, "videodat2000", "VD 2000 Channel VIDEODAT Decoder", "Wiegand Video-Daten-Systeme", 1990,
     "All Amiga Models", "Serial Port (DB25)", "15 kBit/s PAL TV VBI Channel VIDEODAT Data Stream Receiver",
     MiscExpansionCard::kCatTeletext, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_videodat2000_install.adf", "manuals/misc_videodat2000_manual.txt", "", "",
     "External serial receiver for Channel VIDEODAT broadcast data transmitted at 15 kBit/s in the PAL television vertical blanking interval."},

    // 101. HK-Computer VTex
    {101, "vtex", "VTex High-Speed Teletext Decoder", "HK-Computer", 1996,
     "All Amiga Models", "Parallel Port + Composite Video In", "High-Speed 300 Pages/Min PAL VBI Teletext Decoder",
     MiscExpansionCard::kCatTeletext, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_vtex_install.adf", "manuals/misc_vtex_manual.txt",
     "manuals/VTex.pdf", "drivers/Vector_VTex-160.dms",
     "HK-Computer edition of the Elsat high-speed parallel port Teletext VBI digitizer capturing 300 Teletext pages per minute."},

    // 102. Commodore Wraptest / A1000 Diagnostic Board
    {102, "wraptest1000", "Wraptest / A1000 Diagnostic Board (Lomax ROM)", "Commodore", 1986,
     "A1000", "A1000 Side Expansion Slot + All External I/O Ports", "Factory Production Loopback Harness & Lomax Diagnostic ROM Cartridge",
     MiscExpansionCard::kCatDiagSecurity, kMxA1k, 0, 0, 0, false, false, false,
     "drivers/misc_wraptest1000_install.adf", "manuals/misc_wraptest1000_manual.txt",
     "manuals/A1000_Wraptest.pdf", "",
     "Official Commodore A1000 factory diagnostic board with side-slot Lomax diagnostic ROM cartridge, 8-bit status LED bank, and full port loopback harness."},

    // 103. Commodore Wraptest / A3000 Test Fixture
    {103, "wraptest3000", "Wraptest / A3000 Test Fixture (514/97 & 514/3)", "Commodore", 1990,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II (AutoConfig 514/97)", "Commodore Production Line Test Card (DMAC + WD33C93 + 2x CIA + Paula)",
     MiscExpansionCard::kCatDiagSecurity, kMxZ2, 514, 97, 0, false, false, false,
     "drivers/misc_wraptest3000_install.adf", "manuals/misc_wraptest3000_manual.txt", "", "",
     "Official Commodore factory Zorro II production line test fixture (AutoConfig 514/97 & 514/3) containing DMAC, WD33C93 SCSI, two 8520 CIAs, and Paula."},

    // 104. Data & Electronics / GameWorks X-Power
    {104, "xpower", "X-Power Professional 500", "Data & Electronics / GameWorks", 1990,
     "A1000, A500, A1500, A2000, A2500", "Side Expansion Port / Zorro II Slot", "Freezer & System Monitor Cartridge (128 KB ROM + 64 KB RAM)",
     MiscExpansionCard::kCatFreezer, kMxA1k | kMxA500 | kMxA2k, 0, 0, 0, false, false, true,
     "drivers/misc_xpower_install.adf", "manuals/misc_xpower_manual.txt",
     "manuals/X-Power.txt", "drivers/X-Power.dms",
     "Successor to Nordic Power with 128 KB ROM, 64 KB RAM, 3 status LEDs (memory scan, speed, freeze), slow-motion controller, and trainer maker."},

    // 105. Hardital Zorro Big Blue
    {105, "zorrobigblue", "Zorro Big Blue (A500/A1000 3x Zorro II Expansion Box)", "Hardital", 1988,
     "A1000, A500, A500+", "Side Expansion Port -> 3x Zorro II + 3x ISA + 86-Pin CPU Slot", "A2000-Class Zorro II Busboard & Drive Bay Expansion Chassis",
     MiscExpansionCard::kCatSystemUpgrade, kMxA1k | kMxA500 | kMxA500P, 0, 0, 0, false, false, false,
     "drivers/misc_zorrobigblue_install.adf", "manuals/misc_zorrobigblue_manual.txt", "", "",
     "Full-width under-desk expansion chassis giving the A500/A1000 three 100-pin Zorro II slots, three inline ISA slots, an 86-pin A2000 CPU slot, 3 drive bays, and 50W PSU."},

    // 106. Anakin Research Easyl / Easyl 2000 Pressure-Sensitive Digitizing Tablet (https://amiga.resource.cx/exp/easyl)
    {106, "easyl", "Easyl / Easyl 2000 Pressure-Sensitive Digitizing Tablet", "Anakin Research", 1987,
     "A1000, A500, A500+, A1500, A2000, A2500, A3000, A4000", "A500 Side Slot / A1000 Shoebox / Zorro II (AutoConfig 1009/1)",
     "1024x1024 Graphics Tablet (250 Coords/s, 2ms Sample Rate, Macro Strip)",
     MiscExpansionCard::kCatGraphicsTablet, kMxA1k | kMxA500 | kMxA500P | kMxZ2, 1009, 1, 0, false, false, false,
     "drivers/misc_easyl_install.adf", "manuals/misc_easyl_manual.txt",
     "manuals/Easyl.pdf", "drivers/Easyl-13.dms",
     "8.5\"x11.5\" pressure-sensitive digitizing tablet (1024x1024 resolution, 250 X/Y pairs/s, 2ms sample rate, top macro command strip). Hooks to host Windows graphics tablet or reports offline error if none connected."},

    // 107. Datel Genitizer / Genius Digitizing Tablet (GT-906) (https://amiga.resource.cx/exp/genitizer)
    {107, "genitizer", "Genitizer / Genius Digitizing Tablet (GT-906)", "Datel Electronics / KYE Genius", 1990,
     "All Amiga Models", "Serial / Parallel Custom Interface + DeluxePaint Overlay",
     "9\"x6\" Digitizing Tablet (Stylus & 4-Button Puck, MM/Genius Protocol)",
     MiscExpansionCard::kCatGraphicsTablet, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_genitizer_install.adf", "manuals/misc_genitizer_manual.txt",
     "manuals/Genitizer-TempateDeluxePaint.pdf", "drivers/Genitizer-11.dms",
     "Rebadged Genius GT-906 9\"x6\" (22x13.5 cm) graphics tablet with stylus pen, 4-button puck, and DeluxePaint macro overlay template. Hooks to host Windows graphics tablet or reports offline error if none connected."},

    // 108. Interactive Digital Devices (IDD) Amiga Smart Port / Smart Port Plus (https://amiga.resource.cx/exp/smartport)
    {108, "smartport", "Amiga Smart Port / Smart Port Plus (Analogue Joystick Interface)", "Interactive Digital Devices (IDD)", 1991,
     "All Amiga Models", "Dual DB9 Mouse/Joystick Ports + DB15 PC Analogue Gameport",
     "Analogue Joystick & Flight Yoke Interface (4 Trim Pots, Gain & Trigger Switches)",
     MiscExpansionCard::kCatInputController, kMxAll, 0, 0, 0, false, false, false,
     "drivers/misc_smartport_install.adf", "manuals/misc_smartport_manual.txt",
     "manuals/SmartPortPlus.pdf", "drivers/AmigaSmartPortPlus-25c.dms",
     "Dual-DB9 + DB15 PC analogue joystick interface with 4 trim potentiometers, 3-position gain switches (Low/Med/High), dual-port trigger switch, and mouse mode switch. Maps Amiga POT0DAT/POT1DAT/POTGOR to Windows joypad analogue controls."},
};

}  // namespace

const MiscExpansionInfo* MiscExpansionCard::card_info(int card_id) {
  if (card_id < 1 || card_id > kCardCount) return nullptr;
  return &kMiscExpansionTable[card_id - 1];
}

bool MiscExpansionCard::is_compatible(int card_id, bool is_a1000, bool is_a500, bool is_a500_plus,
                                      bool is_a600, bool is_a1200, bool is_a2000,
                                      bool is_a3000, bool is_a4000, bool is_cdtv, bool is_cd32) {
  const auto* inf = card_info(card_id);
  if (!inf) return false;
  uint16_t m = 0;
  if (is_a1000)     m |= kCompatA1000;
  if (is_a500)      m |= kCompatA500;
  if (is_a500_plus) m |= kCompatA500Plus | kCompatA500;
  if (is_a600)      m |= kCompatA600;
  if (is_a1200)     m |= kCompatA1200;
  if (is_a2000)     m |= kCompatA2000;
  if (is_a3000)     m |= kCompatA3000;
  if (is_a4000)     m |= kCompatA4000;
  if (is_cdtv)      m |= kCompatCDTV;
  if (is_cd32)      m |= kCompatCD32;
  return (inf->compat_mask & m) != 0;
}

void MiscExpansionCard::reset(int card_id) {
  card_id_ = (card_id >= 1 && card_id <= kCardCount) ? card_id : 0;
  configured_ = false;
  base_addr_ = 0;
  freeze_triggered_ = false;
  freeze_count_ = 0;
  relay_mask_ = 0;
  ttl_input_ = 0x55AAu;
  dac_out_ = 0;
  switch_latch_ = 0x01;
  eprom_addr_ = 0;
  eprom_vpp_ = 125;
  stream_pos_ = 0;
  std::memset(dimmer_ch_, 0, sizeof(dimmer_ch_));

  freezer_rom_.clear();
  freezer_ram_.clear();
  eprom_buf_.clear();
  board_ram_.clear();
  tablet_rx_fifo_.clear();
  host_tablet_connected_ = false;
  tablet_x_ = 512;
  tablet_y_ = 512;
  tablet_pressure_ = 0;
  tablet_buttons_ = 0;
  tablet_proximity_ = false;
  tablet_macro_zone_ = 0;
  genitizer_ascii_mode_ = 0;
  host_joypad_connected_ = false;
  smartport_raw_x_[0] = smartport_raw_x_[1] = 0.0f;
  smartport_raw_y_[0] = smartport_raw_y_[1] = 0.0f;
  smartport_trim_x_[0] = smartport_trim_x_[1] = 0;
  smartport_trim_y_[0] = smartport_trim_y_[1] = 0;
  smartport_gain_ = 1;
  smartport_dual_trig_ = true;
  smartport_mouse_mode_ = 0;
  smartport_buttons_[0] = smartport_buttons_[1] = 0;
  if (!enabled()) return;

  const auto* inf = info();
  if (inf && inf->is_freezer) {
    // 256 KB Freezer Monitor ROM at $400000..$43FFFF + 64 KB Freezer Work SRAM at $440000..$44FFFF
    freezer_rom_.assign(256u * 1024u, 0xFFu);
    freezer_ram_.assign(64u * 1024u, 0x00u);
    // Populate Freezer ROM header signature & 68000 RTS monitor entry stub
    const char* sig = inf->name;
    freezer_rom_[0] = 0x11;
    freezer_rom_[1] = 0x11;
    freezer_rom_[2] = 0x4E;  // JMP $00400010
    freezer_rom_[3] = 0xF9;
    freezer_rom_[4] = 0x00;
    freezer_rom_[5] = 0x40;
    freezer_rom_[6] = 0x00;
    freezer_rom_[7] = 0x10;
    freezer_rom_[0x10] = 0x4E;  // RTS
    freezer_rom_[0x11] = 0x75;
    std::size_t slen = std::strlen(sig);
    for (std::size_t i = 0; i < slen && (0x20u + i) < freezer_rom_.size(); ++i) {
      freezer_rom_[0x20u + i] = static_cast<uint8_t>(sig[i]);
    }
  }
  if (inf && inf->category == kCatEprommer) {
    eprom_buf_.assign(64u * 1024u, 0xFFu);  // Blank 27C512 64 KB EPROM buffer (all 0xFF)
  }
  if (inf && inf->manuf_id != 0) {
    board_ram_.assign(64u * 1024u, 0x00u);
    // Write card signature at offset +$00..+$1F of AutoConfig I/O space
    board_ram_[0] = static_cast<uint8_t>((inf->manuf_id >> 8) & 0xFFu);
    board_ram_[1] = static_cast<uint8_t>(inf->manuf_id & 0xFFu);
    board_ram_[2] = inf->prod_id;
    board_ram_[3] = static_cast<uint8_t>(inf->id);
    sync_board_tablet_regs();
  }
  if (is_genitizer_tablet()) {
    // Initially no host tablet is connected until host Pen/Wintab is detected: queue offline error packet
    const char* err = "ERR:NO_HOST_TABLET_CONNECTED\r\n";
    for (const char* p = err; *p; ++p) tablet_rx_fifo_.push_back(static_cast<uint8_t>(*p));
  }
}

void MiscExpansionCard::sync_board_tablet_regs() {
  if (board_ram_.size() < 0x80u) return;
  uint8_t st = static_cast<uint8_t>((host_tablet_connected_ ? 0x40u : 0x80u) |
                                    (tablet_proximity_ ? 0x20u : 0x00u) |
                                    ((tablet_macro_zone_ != 0) ? 0x10u : 0x00u) |
                                    (tablet_buttons_ & 0x0Fu));
  board_ram_[0x04] = st;
  board_ram_[0x05] = tablet_error_code();
  board_ram_[0x06] = static_cast<uint8_t>((tablet_x_ >> 8) & 0xFFu);
  board_ram_[0x07] = static_cast<uint8_t>(tablet_x_ & 0xFFu);
  board_ram_[0x08] = static_cast<uint8_t>((tablet_y_ >> 8) & 0xFFu);
  board_ram_[0x09] = static_cast<uint8_t>(tablet_y_ & 0xFFu);
  board_ram_[0x0A] = static_cast<uint8_t>((tablet_pressure_ >> 8) & 0xFFu);
  board_ram_[0x0B] = static_cast<uint8_t>(tablet_pressure_ & 0xFFu);
  board_ram_[0x0C] = tablet_macro_zone_;
  board_ram_[0x0D] = 250u;  // 250 X/Y coordinate pairs/sec (2 ms sampling rate)
  const char* msg = tablet_status_message();
  std::memset(&board_ram_[0x20], 0, 0x40u);
  std::size_t mlen = std::strlen(msg);
  for (std::size_t i = 0; i < mlen && (0x20u + i) < 0x60u; ++i) {
    board_ram_[0x20u + i] = static_cast<uint8_t>(msg[i]);
  }
}

void MiscExpansionCard::set_host_tablet_state(bool connected, float norm_x, float norm_y,
                                              float pressure, uint8_t buttons,
                                              bool in_proximity, uint8_t macro_zone) {
  host_tablet_connected_ = connected;
  if (!connected) {
    tablet_proximity_ = false;
    tablet_buttons_ = 0;
    tablet_pressure_ = 0;
    tablet_macro_zone_ = 0;
    sync_board_tablet_regs();
    if (is_genitizer_tablet()) {
      tablet_rx_fifo_.clear();
      // Status byte 0xE1 (Bit 7=1 sync, Error code 0xE1 = No Host Graphics Tablet Connected)
      tablet_rx_fifo_.push_back(0xE1u);
      const char* err = "ERR:NO_HOST_TABLET_CONNECTED\r\n";
      for (const char* p = err; *p; ++p) tablet_rx_fifo_.push_back(static_cast<uint8_t>(*p));
    }
    return;
  }

  float cx = std::clamp(norm_x, 0.0f, 1.0f);
  float cy = std::clamp(norm_y, 0.0f, 1.0f);
  float cp = std::clamp(pressure, 0.0f, 1.0f);
  // Anakin Research Easyl is 1024x1024 (0..1023); Datel Genitizer GT-906 is 9"x6" (0..2285 x 0..1523 or 0..1023 normalized)
  uint16_t max_x = is_genitizer_tablet() ? 2285u : 1023u;
  uint16_t max_y = is_genitizer_tablet() ? 1523u : 1023u;
  tablet_x_ = static_cast<uint16_t>(cx * static_cast<float>(max_x) + 0.5f);
  tablet_y_ = static_cast<uint16_t>(cy * static_cast<float>(max_y) + 0.5f);
  tablet_pressure_ = static_cast<uint16_t>(cp * 1023.0f + 0.5f);
  tablet_buttons_ = static_cast<uint8_t>(buttons & 0x0Fu);
  if (tablet_pressure_ > 32u) tablet_buttons_ |= 0x01u;  // Stylus tip press switch activated
  tablet_proximity_ = in_proximity || (tablet_buttons_ != 0);
  if (macro_zone != 0) {
    tablet_macro_zone_ = macro_zone;
  } else if (cy < 0.05f && tablet_proximity_) {
    // Top macro command strip (1..16 across top edge of Easyl / DeluxePaint overlay template)
    tablet_macro_zone_ = static_cast<uint8_t>(1u + std::min<int>(15, static_cast<int>(cx * 16.0f)));
  } else {
    tablet_macro_zone_ = 0;
  }
  sync_board_tablet_regs();

  if (is_genitizer_tablet()) {
    while (tablet_rx_fifo_.size() > 60u) tablet_rx_fifo_.pop_front();
    if (genitizer_ascii_mode_) {
      char buf[48];
      std::snprintf(buf, sizeof(buf), "%04u,%04u,%u\r\n",
                    static_cast<unsigned>(tablet_x_),
                    static_cast<unsigned>(tablet_y_),
                    static_cast<unsigned>(tablet_buttons_));
      for (const char* p = buf; *p; ++p) tablet_rx_fifo_.push_back(static_cast<uint8_t>(*p));
    } else {
      // Standard Genius GT-906 / Summagraphics MM 5-byte binary packet:
      // Byte 0: Bit 7=1 (Sync), Bit 6=Proximity, Bit 5=1 (Tablet Online), Bits 3..0=Buttons (Tip/Barrel/Puck 1..4)
      // Byte 1: X low 7 bits (X & 0x7F)
      // Byte 2: X high 7 bits ((X >> 7) & 0x7F)
      // Byte 3: Y low 7 bits (Y & 0x7F)
      // Byte 4: Y high 7 bits ((Y >> 7) & 0x7F)
      uint8_t b0 = static_cast<uint8_t>(0x80u | 0x20u | (tablet_proximity_ ? 0x40u : 0x00u) | (tablet_buttons_ & 0x0Fu));
      tablet_rx_fifo_.push_back(b0);
      tablet_rx_fifo_.push_back(static_cast<uint8_t>(tablet_x_ & 0x7Fu));
      tablet_rx_fifo_.push_back(static_cast<uint8_t>((tablet_x_ >> 7) & 0x7Fu));
      tablet_rx_fifo_.push_back(static_cast<uint8_t>(tablet_y_ & 0x7Fu));
      tablet_rx_fifo_.push_back(static_cast<uint8_t>((tablet_y_ >> 7) & 0x7Fu));
    }
  }
}

bool MiscExpansionCard::serial_rx_pop(uint8_t& out_byte) {
  if (!is_genitizer_tablet() || tablet_rx_fifo_.empty()) return false;
  out_byte = tablet_rx_fifo_.front();
  tablet_rx_fifo_.pop_front();
  return true;
}

void MiscExpansionCard::serial_tx_byte(uint8_t in_byte) {
  if (!is_genitizer_tablet()) return;
  if (in_byte == 'A' || in_byte == 'a') {
    genitizer_ascii_mode_ = 1;
  } else if (in_byte == 'B' || in_byte == 'b') {
    genitizer_ascii_mode_ = 0;
  } else if (in_byte == '?' || in_byte == 'S' || in_byte == 'R') {
    tablet_rx_fifo_.clear();
    if (!host_tablet_connected_) {
      tablet_rx_fifo_.push_back(0xE1u);
      const char* err = "ERR:NO_HOST_TABLET_CONNECTED\r\n";
      for (const char* p = err; *p; ++p) tablet_rx_fifo_.push_back(static_cast<uint8_t>(*p));
    } else {
      set_host_tablet_state(true,
                            static_cast<float>(tablet_x_) / 2285.0f,
                            static_cast<float>(tablet_y_) / 1523.0f,
                            static_cast<float>(tablet_pressure_) / 1023.0f,
                            tablet_buttons_, tablet_proximity_, tablet_macro_zone_);
    }
  }
}

void MiscExpansionCard::set_smartport_analog_joy(int port, float norm_x, float norm_y,
                                                 uint8_t buttons, bool connected) {
  int p = port & 1;
  host_joypad_connected_ = connected;
  smartport_raw_x_[p] = std::clamp(norm_x, -1.0f, 1.0f);
  smartport_raw_y_[p] = std::clamp(norm_y, -1.0f, 1.0f);
  smartport_buttons_[p] = buttons;
}

uint8_t MiscExpansionCard::smartport_pot_x(int port) const {
  int p = port & 1;
  float gain_mul = (smartport_gain_ == 0) ? 0.75f : ((smartport_gain_ == 2) ? 1.25f : 1.0f);
  float v = 128.0f + (smartport_raw_x_[p] * gain_mul * 127.0f) + static_cast<float>(smartport_trim_x_[p]);
  int iv = std::clamp(static_cast<int>(v + 0.5f), 0, 255);
  return static_cast<uint8_t>(iv);
}

uint8_t MiscExpansionCard::smartport_pot_y(int port) const {
  int p = port & 1;
  float gain_mul = (smartport_gain_ == 0) ? 0.75f : ((smartport_gain_ == 2) ? 1.25f : 1.0f);
  float v = 128.0f + (smartport_raw_y_[p] * gain_mul * 127.0f) + static_cast<float>(smartport_trim_y_[p]);
  int iv = std::clamp(static_cast<int>(v + 0.5f), 0, 255);
  return static_cast<uint8_t>(iv);
}

uint16_t MiscExpansionCard::smartport_potdat(int port) const {
  return static_cast<uint16_t>((static_cast<uint16_t>(smartport_pot_y(port)) << 8) | smartport_pot_x(port));
}

bool MiscExpansionCard::autoconfig_read(uint32_t addr, uint8_t& val) const {
  const auto* inf = info();
  if (!enabled() || configured_ || !inf || inf->manuf_id == 0) return false;
  uint32_t off = addr & 0xFFu;
  if (off & 1u) {
    val = 0xFFu;
    return true;
  }
  auto nib = [](uint8_t b, bool high) -> uint8_t {
    uint8_t n = high ? ((b >> 4) & 0x0Fu) : (b & 0x0Fu);
    return static_cast<uint8_t>((~n & 0x0Fu) << 4);
  };
  switch (off) {
    case 0x00: val = 0xC0u; return true;  // Zorro II I/O board
    case 0x02: val = 0x10u; return true;  // 64 KB window
    case 0x04: val = nib(inf->prod_id, true); return true;
    case 0x06: val = nib(inf->prod_id, false); return true;
    case 0x08: val = nib(0x00, true); return true;
    case 0x0A: val = nib(0x00, false); return true;
    case 0x10: val = nib(static_cast<uint8_t>(inf->manuf_id >> 8), true); return true;
    case 0x12: val = nib(static_cast<uint8_t>(inf->manuf_id >> 8), false); return true;
    case 0x14: val = nib(static_cast<uint8_t>(inf->manuf_id & 0xFFu), true); return true;
    case 0x16: val = nib(static_cast<uint8_t>(inf->manuf_id & 0xFFu), false); return true;
    case 0x18: val = nib(0x19, true); return true;
    case 0x1A: val = nib(0x92, false); return true;
    case 0x1C: val = nib(static_cast<uint8_t>(card_id_), true); return true;
    case 0x1E: val = nib(static_cast<uint8_t>(card_id_), false); return true;
    case 0x40:
    case 0x42:
      val = 0x00u;
      return true;
    default:
      val = 0xFFu;
      return true;
  }
}

bool MiscExpansionCard::autoconfig_write(uint32_t addr, uint8_t val) {
  const auto* inf = info();
  if (!enabled() || configured_ || !inf || inf->manuf_id == 0) return false;
  uint32_t off = addr & 0xFFu;
  if (off == 0x48) {
    base_addr_ = static_cast<uint32_t>(val) << 16;
    configured_ = true;
    return true;
  }
  if (off == 0x4C) {
    base_addr_ = 0;
    configured_ = true;
    return true;
  }
  return true;
}

bool MiscExpansionCard::mem_read8(uint32_t addr, uint8_t& val) {
  if (!enabled()) return false;
  const auto* inf = info();
  if (!inf) return false;

  // 1. Freezer Cartridge ROM ($400000..$43FFFF) & Freezer SRAM ($440000..$44FFFF)
  if (inf->is_freezer && addr >= 0x00400000u && addr < 0x00450000u) {
    if (addr < 0x00440000u) {
      uint32_t off = addr - 0x00400000u;
      val = (off < freezer_rom_.size()) ? freezer_rom_[off] : 0xFFu;
    } else {
      uint32_t off = addr - 0x00440000u;
      val = (off < freezer_ram_.size()) ? freezer_ram_[off] : 0x00u;
    }
    return true;
  }

  // 2. Unified Misc Expansion I/O & Telemetry Register Window at $00E9F100..$00E9F1FF
  if (addr >= 0x00E9F100u && addr < 0x00E9F200u) {
    uint32_t off = addr - 0x00E9F100u;
    switch (off) {
      case 0x00: val = 'M'; return true;  // 'MX' signature
      case 0x01: val = 'X'; return true;
      case 0x02: val = static_cast<uint8_t>(card_id_); return true;
      case 0x03: val = static_cast<uint8_t>(inf->category); return true;
      case 0x04: val = static_cast<uint8_t>((inf->manuf_id >> 8) & 0xFFu); return true;
      case 0x05: val = static_cast<uint8_t>(inf->manuf_id & 0xFFu); return true;
      case 0x06: val = inf->prod_id; return true;
      case 0x07:
        val = static_cast<uint8_t>((inf->enables_rtc ? 0x01u : 0u) |
                                   (inf->enables_ide ? 0x02u : 0u) |
                                   (inf->is_freezer  ? 0x04u : 0u) |
                                   (freeze_triggered_ ? 0x80u : 0u));
        return true;
      // Relay & TTL Digital I/O (Rex 9224/9225/9237, Combitec User Port, Tröps Multi I/O, Rex 9205 VIA)
      case 0x08: val = static_cast<uint8_t>((relay_mask_ >> 8) & 0xFFu); return true;
      case 0x09: val = static_cast<uint8_t>(relay_mask_ & 0xFFu); return true;
      case 0x0A: val = static_cast<uint8_t>((ttl_input_ >> 8) & 0xFFu); return true;
      case 0x0B: val = static_cast<uint8_t>(ttl_input_ & 0xFFu); return true;
      // 8-Channel ADC (0..2.55V) & 1-Channel DAC (Alcomp ADC, Datel ADC)
      case 0x10: case 0x11: case 0x12: case 0x13:
      case 0x14: case 0x15: case 0x16: case 0x17:
        val = adc_ch_[off - 0x10u];
        return true;
      case 0x18: val = dac_out_; return true;
      case 0x19: val = switch_latch_; return true;  // Black Knight 'No More Switches' NVRAM latch
      // EPROM Programmer Socket Window (Address Hi/Lo, Data byte, Vpp)
      case 0x1A: val = static_cast<uint8_t>((eprom_addr_ >> 8) & 0xFFu); return true;
      case 0x1B: val = static_cast<uint8_t>(eprom_addr_ & 0xFFu); return true;
      case 0x1C:
        val = (!eprom_buf_.empty()) ? eprom_buf_[eprom_addr_ % eprom_buf_.size()] : 0xFFu;
        return true;
      case 0x1D: val = eprom_vpp_; return true;
      // Teletext / Videodat / Radio Weather Fax / SSTV / Magnetic Card / Diagnostic Stream Reader
      case 0x1E: {
        static const char kTeletextStream[] =
            "P100 AMIGA TELETEXT & RADIO DATA DECODER READY | METEOSAT/RTTY/SSTV/VIDEODAT LOCK=OK | TRACK2=4532015112830366 ";
        val = static_cast<uint8_t>(kTeletextStream[stream_pos_ % (sizeof(kTeletextStream) - 1)]);
        ++stream_pos_;
        return true;
      }
      case 0x1F: val = 0xAAu; return true;  // Diagnostic Loopback Pass Status (Wraptest / Advanced Amiga Analyzer)
      // Graphics Tablets (Anakin Research Easyl #106 & Datel Genitizer / Genius GT-906 #107) Registers ($00E9F120..$00E9F12F)
      case 0x20:
        val = static_cast<uint8_t>((host_tablet_connected_ ? 0x40u : 0x80u) |
                                   (tablet_proximity_ ? 0x20u : 0x00u) |
                                   ((tablet_macro_zone_ != 0) ? 0x10u : 0x00u) |
                                   (tablet_buttons_ & 0x0Fu));
        return true;
      case 0x21: val = tablet_error_code(); return true;  // 0x00 = OK, 0xE1 = ERR_NO_HOST_TABLET_CONNECTED
      case 0x22: val = static_cast<uint8_t>((tablet_x_ >> 8) & 0xFFu); return true;
      case 0x23: val = static_cast<uint8_t>(tablet_x_ & 0xFFu); return true;
      case 0x24: val = static_cast<uint8_t>((tablet_y_ >> 8) & 0xFFu); return true;
      case 0x25: val = static_cast<uint8_t>(tablet_y_ & 0xFFu); return true;
      case 0x26: val = static_cast<uint8_t>((tablet_pressure_ >> 8) & 0xFFu); return true;
      case 0x27: val = static_cast<uint8_t>(tablet_pressure_ & 0xFFu); return true;
      case 0x28: val = tablet_macro_zone_; return true;
      case 0x29: val = 250u; return true;  // 250 coordinate pairs/sec (2 ms sampling rate)
      case 0x2A: {
        uint8_t b = 0xE1u;
        serial_rx_pop(b);
        val = b;
        return true;
      }
      case 0x2B: val = static_cast<uint8_t>(tablet_rx_fifo_.empty() ? 0u : 1u); return true;
      // Interactive Digital Devices (IDD) Amiga Smart Port / Smart Port Plus (#108) Registers ($00E9F130..$00E9F13F)
      case 0x30:
        val = static_cast<uint8_t>((host_joypad_connected_ ? 0x80u : 0x00u) |
                                   (smartport_dual_trig_ ? 0x40u : 0x00u) |
                                   ((smartport_mouse_mode_ & 3u) << 4) |
                                   ((smartport_gain_ & 3u) << 2) |
                                   (is_smart_port() ? 0x01u : 0x00u));
        return true;
      case 0x31: val = smartport_pot_x(1); return true;  // Port 1 (POT1DAT) X1
      case 0x32: val = smartport_pot_y(1); return true;  // Port 1 (POT1DAT) Y1
      case 0x33: val = smartport_pot_x(0); return true;  // Port 0 (POT0DAT) X0
      case 0x34: val = smartport_pot_y(0); return true;  // Port 0 (POT0DAT) Y0
      case 0x35: val = static_cast<uint8_t>(smartport_trim_x_[1]); return true;
      case 0x36: val = static_cast<uint8_t>(smartport_trim_y_[1]); return true;
      case 0x37: val = static_cast<uint8_t>(smartport_trim_x_[0]); return true;
      case 0x38: val = static_cast<uint8_t>(smartport_trim_y_[0]); return true;
      case 0x39: val = static_cast<uint8_t>((smartport_buttons_[0] << 4) | (smartport_buttons_[1] & 0x0Fu)); return true;
      case 0x3A:
        val = static_cast<uint8_t>((smartport_gain_ & 3u) |
                                   (smartport_dual_trig_ ? 0x04u : 0x00u) |
                                   ((smartport_mouse_mode_ & 3u) << 3));
        return true;
      default:
        if (off >= 0x40u && off < 0x80u) {
          const char* msg = tablet_status_message();
          std::size_t idx = off - 0x40u;
          std::size_t mlen = std::strlen(msg);
          val = (idx < mlen) ? static_cast<uint8_t>(msg[idx]) : 0u;
          return true;
        }
        if (off >= 0x80u) {
          val = dimmer_ch_[off - 0x80u];
          return true;
        }
        val = 0;
        return true;
    }
  }

  // 3. Zorro II AutoConfig Board Window (64 KB at base_addr_)
  if (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x10000u) {
    uint32_t off = addr - base_addr_;
    if (inf->category == kCatEprommer && !eprom_buf_.empty()) {
      val = eprom_buf_[off & 0xFFFFu];
      return true;
    }
    if (inf->category == kCatLightingLaser && off < 128u) {
      val = dimmer_ch_[off];
      return true;
    }
    val = (off < board_ram_.size()) ? board_ram_[off] : 0xFFu;
    return true;
  }
  return false;
}

bool MiscExpansionCard::mem_write8(uint32_t addr, uint8_t val) {
  if (!enabled()) return false;
  const auto* inf = info();
  if (!inf) return false;

  // 1. Freezer Cartridge SRAM ($440000..$44FFFF)
  if (inf->is_freezer && addr >= 0x00400000u && addr < 0x00450000u) {
    if (addr >= 0x00440000u) {
      uint32_t off = addr - 0x00440000u;
      if (off < freezer_ram_.size()) freezer_ram_[off] = val;
    }
    return true;
  }

  // 2. Unified Misc Expansion I/O & Telemetry Register Window at $00E9F100..$00E9F1FF
  if (addr >= 0x00E9F100u && addr < 0x00E9F200u) {
    uint32_t off = addr - 0x00E9F100u;
    switch (off) {
      case 0x07:
        if (val & 0x80u) trigger_freeze();
        else clear_freeze();
        return true;
      case 0x08:
        relay_mask_ = static_cast<uint16_t>((static_cast<uint16_t>(val) << 8) | (relay_mask_ & 0x00FFu));
        return true;
      case 0x09:
        relay_mask_ = static_cast<uint16_t>((relay_mask_ & 0xFF00u) | val);
        return true;
      case 0x10: case 0x11: case 0x12: case 0x13:
      case 0x14: case 0x15: case 0x16: case 0x17:
        adc_ch_[off - 0x10u] = val;
        return true;
      case 0x18:
        dac_out_ = val;
        return true;
      case 0x19:
        switch_latch_ = val;
        return true;
      case 0x1A:
        eprom_addr_ = static_cast<uint16_t>((static_cast<uint16_t>(val) << 8) | (eprom_addr_ & 0x00FFu));
        return true;
      case 0x1B:
        eprom_addr_ = static_cast<uint16_t>((eprom_addr_ & 0xFF00u) | val);
        return true;
      case 0x1C:
        if (eprom_buf_.empty()) eprom_buf_.assign(64u * 1024u, 0xFFu);
        eprom_buf_[eprom_addr_ % eprom_buf_.size()] = val;
        return true;
      case 0x1D:
        eprom_vpp_ = val;
        return true;
      case 0x2A:
        serial_tx_byte(val);
        return true;
      case 0x35:
        smartport_trim_x_[1] = static_cast<int8_t>(val);
        return true;
      case 0x36:
        smartport_trim_y_[1] = static_cast<int8_t>(val);
        return true;
      case 0x37:
        smartport_trim_x_[0] = static_cast<int8_t>(val);
        return true;
      case 0x38:
        smartport_trim_y_[0] = static_cast<int8_t>(val);
        return true;
      case 0x3A:
        smartport_gain_ = static_cast<uint8_t>(val & 3u) % 3u;
        smartport_dual_trig_ = (val & 0x04u) != 0;
        smartport_mouse_mode_ = static_cast<uint8_t>((val >> 3) & 3u) % 3u;
        return true;
      default:
        if (off >= 0x80u) {
          dimmer_ch_[off - 0x80u] = val;
          return true;
        }
        return true;
    }
  }

  // 3. Zorro II AutoConfig Board Window (64 KB at base_addr_)
  if (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x10000u) {
    uint32_t off = addr - base_addr_;
    if (inf->category == kCatEprommer && !eprom_buf_.empty()) {
      // EPROM burning writes bit 0s into current byte (or 0xFF on erase command)
      eprom_buf_[off & 0xFFFFu] &= val;
      return true;
    }
    if (inf->category == kCatLightingLaser && off < 128u) {
      dimmer_ch_[off] = val;
      return true;
    }
    if (off < board_ram_.size()) board_ram_[off] = val;
    return true;
  }
  return false;
}

// ============================================================================
// All 11 Amiga-Based Arcade, LaserDisc, Video Lottery & Simulation Systems
// from https://amiga.resource.cx/dir/system
// ============================================================================

namespace {

constexpr uint16_t kSysA1k   = AmigaSystemBoard::kCompatA1000;
constexpr uint16_t kSysA500  = AmigaSystemBoard::kCompatA500 | AmigaSystemBoard::kCompatA500Plus;
constexpr uint16_t kSysA2k   = AmigaSystemBoard::kCompatA2000;
constexpr uint16_t kSysA3k   = AmigaSystemBoard::kCompatA3000;
constexpr uint16_t kSysA4k   = AmigaSystemBoard::kCompatA4000;
constexpr uint16_t kSysCD32  = AmigaSystemBoard::kCompatCD32;
constexpr uint16_t kSysZ2    = kSysA2k | kSysA3k | kSysA4k;

static const AmigaSystemInfo kAmigaSystemTable[AmigaSystemBoard::kCardCount] = {
    // 1. American Laser Games (Rev A 1990 & Rev B 1992)
    {1, "alg", "American Laser Games (Rev A & Rev B LaserDisc Arcade)", "American Laser Games", 1990,
     "A500, A500+", "Side Expansion RAM/ROM ($F00000) + RS232 LDP-1450 + RocGen Genlock + Dual Light Guns",
     "LaserDisc Light-Gun Arcade System (Sony LDP-1450 + TAOS Dual Gun Opto-Isolator)",
     AmigaSystemBoard::kArchLaserDiscAlg, kSysA500, 0, 0,
     0x00F00000u, 0x00040000u, 0x00F7C000u, 0x00002000u,
     true, true, true, false,
     "roms/system_alg.rom", "drivers/system_alg_install.adf",
     "manuals/system_alg_manual.txt", "manuals/maddog_johnnyrock_m.pdf", "manuals/maddog_euro.zip",
     "Mad Dog McCree, Who Shot Johnny Rock?, Mad Dog II: The Lost Gold, Space Pirates, Gallagher's Gallery, Crime Patrol 1 & 2, The Last Bounty Hunter, Fast Draw Showdown, Platoon",
     "Amiga 500 + Rev A (128 KB ROM at $F00000, NVRAM at $F54000) & Rev B (256 KB ROM at $F00000, NVRAM at $F7C000) + Sony LDP-1450 RS232 LaserDisc Player + AmiGen/RocGen Plus Genlock + Dual Light Guns."},

    // 2. C.D. Express Cubo CD32
    {2, "cubo", "Cubo CD32 JAMMA Arcade System", "C.D. Express", 1995,
     "CD32", "CD32 182-Pin Rear Expansion + JAMMA Cabinet Harness + MicroTouch RS232",
     "CD32 JAMMA Coin-Op Arcade & Touchscreen System",
     AmigaSystemBoard::kArchCuboCd32, kSysCD32, 0, 0,
     0x00E00000u, 0x00010000u, 0x00B80030u, 0x00000400u,
     false, false, true, false,
     "roms/system_cubo.rom", "drivers/system_cubo_install.adf",
     "manuals/system_cubo_manual.txt", "", "",
     "Candy Puzzle, Harem Challenge, Laser Quiz, Laser Quiz France, Laser Quiz 2, Laser Strixx 2, Magic Premium, Magic Number, Odeon Twister 1 & 2, Gangster Pursuit, Camel Racer",
     "Amiga CD32 mounted on an arcade baseplate with Rear 182-Pin Expansion Connector Board, JAMMA Adapter Board, MicroTouch RS232 touchscreen, and 2-Player 7-button CD32 shifter/POTGOR coin & start inputs."},

    // 3. Electrocoin Automatics Electro Choice MGX
    {3, "electrochoicemgx", "Electro Choice MGX (10-Game Coin-Op System)", "Electrocoin Automatics", 1988,
     "A500, A500+", "Side Expansion 10-Slot Mega Board ($800000..$9FFFFF) + JAMMA Interface",
     "10-Slot Multi-Game Coin-Op Arcade System ('Elite' & 'Barline' Cabinets)",
     AmigaSystemBoard::kArchArcadiaMulti, kSysA500, 0, 0,
     0x00980000u, 0x00080000u, 0x009FC000u, 0x00003FFEu,
     false, false, true, false,
     "roms/system_electrochoicemgx.rom", "drivers/system_electrochoicemgx_install.adf",
     "manuals/system_electrochoicemgx_manual.txt", "manuals/ElectrochoiceMGX.pdf", "",
     "Xenon, Ninja Mission, Roadwars, Rockford, Magic Johnson's Fast Break, Leader Board, World Darts, SportTime Bowling, SportTime Table Hockey, Sidewinder, Blastaball, Space Ranger",
     "UK 10-game coin-op cabinet powered by the Arcadia Super Select System: 1.5 MB Mega Board game slot window ($800000..$97FFFF), TenPlay GCP BIOS ($980000 & $F00000), 16 KB NVRAM ($9FC000), slot switcher ($9FFFFE), and JAMMA CIA-A Port B interface."},

    // 4. Arcadia Systems Horizontal Conversion Kit
    {4, "horizontalconversionkit", "Horizontal Conversion Kit (OnePlay Mega Board)", "Arcadia Systems", 1987,
     "A500, A500+", "Side Expansion 1-Slot Mega Board ($800000 & $F00000) + JAMMA Harness",
     "Single-Slot Coin-Op Arcade Cabinet Conversion Kit (OnePlay GCP BIOS)",
     AmigaSystemBoard::kArchArcadiaMulti, kSysA500, 0, 0,
     0x00F00000u, 0x00080000u, 0x009FF000u, 0x00001000u,
     false, false, true, false,
     "roms/system_horizontalconversionkit.rom", "drivers/system_horizontalconversionkit_install.adf",
     "manuals/system_horizontalconversionkit_manual.txt", "manuals/HorizontalConversionKit-LeaderBoard.pdf", "",
     "Leader Board Golf, Rockford, Roadwars, Magic Johnson's Fast Break Basketball, Aaargh!",
     "Single-game Arcadia coin-op conversion kit for horizontal arcade monitors with 1 MB Mega Board ROM ($800000..$97FFFF & $F00000..$F7FFFF), OnePlay Global Control Program BIOS, 4 KB NVRAM ($9FF000), and JAMMA interface board."},

    // 5. Picmatic Magic Laser / Super Magic Laser
    {5, "magiclaser", "Magic Laser / Super Magic Laser (LaserDisc Arcade)", "Picmatic", 1993,
     "A500, A500+", "Side Expansion ROM Board ($F00000) + LDP-1600P RS232 + RocGen RG310C + Dual Pistols",
     "Spanish LaserDisc Light-Gun Arcade System (Pioneer LDP-1600P / Sony LDP-3300P)",
     AmigaSystemBoard::kArchLaserDiscAlg, kSysA500, 0, 0,
     0x00F00000u, 0x00020000u, 0x00F40000u, 0x00002000u,
     true, true, true, false,
     "roms/system_magiclaser.rom", "drivers/system_magiclaser_install.adf",
     "manuals/system_magiclaser_manual.txt", "manuals/maddog_johnnyrock_m.pdf", "",
     "Los Justicieros (Zorton Brothers), Marbella Vice, Tierras Salvajes",
     "Spanish Amiga 500 LaserDisc arcade system with 128 KB side-slot Game ROM ($F00000..$F1FFFF), 8 KB NVRAM ($F40000..$F41FFF), Pioneer LDP-1600P / Sony LDP-3300P LaserDisc player, RocTec RocGen Plus RG310C genlock, and dual optical pistols."},

    // 6. Gamma Works MicroSEGAMS
    {6, "microsegams", "Gamma Works MicroSEGAMS", "Gamma Works", 1993,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II (AutoConfig 2011/81)",
     "Amiga 4000 Zorro II Broadcast / Control System",
     AmigaSystemBoard::kArchZorroSimulator, kSysZ2, 2011, 81,
     0x00E90000u, 0x00010000u, 0x00E9C000u, 0x00002000u,
     false, false, false, false,
     "roms/system_microsegams.rom", "drivers/system_microsegams_install.adf",
     "manuals/system_microsegams_manual.txt", "", "",
     "MicroSEGAMS A4000 Control Suite",
     "Hungarian Zorro II dedicated system expansion for the Amiga 4000 (AutoConfig 2011/81)."},

    // 7. Video Gaming Technologies Riverboat Queen
    {7, "riverboatqueen", "Riverboat Queen ('Sebastian' Video Lottery System)", "Video Gaming Technologies (VGT)", 1991,
     "A500, A500+", "Piggy-Back 'Sebastian' Logic Board ($F00000 ROM + $9FC000 NVRAM) + Touchscreen + Printer",
     "Class-III Coin-Operated Video Poker & Lottery Terminal",
     AmigaSystemBoard::kArchArcadiaMulti, kSysA500, 0, 0,
     0x00F00000u, 0x00080000u, 0x009FC000u, 0x00004000u,
     false, false, true, false,
     "roms/system_riverboatqueen.rom", "drivers/system_riverboatqueen_install.adf",
     "manuals/system_riverboatqueen_manual.txt", "", "",
     "Jacks or Better, Joker Poker, Jokers Wild, Four of a Kind, Bonus Poker, Deuces Wild, Joker and Deuces Wild, Easy Eight, Black Jack, Keno",
     "Louisiana Class-III Video Lottery/Poker cabinet combining an Amiga 500 mainboard with the piggy-back 'Sebastian' logic board, multi-game ROM cartridges, 19\" touchscreen, electronic coin acceptor, and dual-copy ticket printer."},

    // 8. Deutsche-System-Technik S-Bahn Simulator
    {8, "sbahnsim", "Berlin S-Bahn Simulator (DR Class 477 Cab)", "Deutsche-System-Technik (DST)", 1992,
     "A1500, A2000, A2500, A3000, A4000", "Zorro II (AutoConfig 2011/80) + LaserDisc Track Video + Hydraulic Cab I/O",
     "Urban Train Driver Training Simulator (Berlin S-Bahn DR Class 477)",
     AmigaSystemBoard::kArchZorroSimulator, kSysZ2, 2011, 80,
     0x00E90000u, 0x00010000u, 0x00E9C000u, 0x00002000u,
     true, false, false, false,
     "roms/system_sbahnsim.rom", "drivers/system_sbahnsim_install.adf",
     "manuals/system_sbahnsim_manual.txt", "", "",
     "Berlin S-Bahn DR Class 477 Route & Signal Simulator (Hl, Sv, Zs & Ks Signalling)",
     "Full-scale hydraulically actuated Berlin S-Bahn DR Class 477 cab simulator powered by an Amiga 3000 with custom Zorro II signal overlay cards (2011/80) and LaserDisc route video playback."},

    // 9. Bally Sente Super System (SAC-III)
    {9, "sente", "Sente Super System (SAC-III Moonquake Prototype)", "Bally Sente", 1987,
     "A500, A500+", "Side Expansion SAC-III I/O & Sound Board + Vertical EPROM Cartridge ($F00000)",
     "Bally Sente SAC-III Coin-Op Arcade System",
     AmigaSystemBoard::kArchArcadiaMulti, kSysA500, 0, 0,
     0x00F00000u, 0x00080000u, 0x009FC000u, 0x00004000u,
     false, false, true, false,
     "roms/system_sente.rom", "drivers/system_sente_install.adf",
     "manuals/system_sente_manual.txt", "", "",
     "Moonquake (Bally Sente SAC-III Prototype)",
     "Bally Sente SAC-III Amiga 500 arcade platform with side-slot I/O & sound expansion board and vertically mounted EPROM game cartridge for Moonquake."},

    // 10. Arcadia Systems Super Select System
    {10, "superselectsystem", "Super Select System (10-Slot TenPlay Mega Board)", "Arcadia Systems", 1988,
     "A500, A500+", "Side Expansion 10-Slot Mega Board ($800000..$9FFFFF & $F00000) + JAMMA Board",
     "10-Game Coin-Op Arcade System with TenPlay Global Control Program (GCP)",
     AmigaSystemBoard::kArchArcadiaMulti, kSysA500, 0, 0,
     0x00980000u, 0x00080000u, 0x009FC000u, 0x00003FFEu,
     false, false, true, false,
     "roms/system_superselectsystem.rom", "drivers/system_superselectsystem_install.adf",
     "manuals/system_superselectsystem_manual.txt", "manuals/SuperSelectSystem.pdf", "",
     "Rockford, Roadwars, Magic Johnson's Fast Break, World Trophy Soccer, Xenon, Ninja Mission, Leader Board, World Darts, SportTime Bowling, SportTime Table Hockey, Pool, Blastaball, Sidewinder, Zeta Force, Mr. Do! Run '90, X Soldier, Space Ranger, Aaargh!, Pharaoh's Match, Spot, Delta Command",
     "10-slot multi-game Amiga 500 arcade system mapping 1.5 MB switched game ROMs at $800000..$97FFFF, TenPlay GCP BIOS at $980000..$9FBFFF & $F00000..$F7FFFF, 16 KB NVRAM at $9FC000..$9FFFFD, slot switcher at $9FFFFE, and JAMMA CIA-A Port B coin/start/service controls."},

    // 11. Grand Products Up Scope
    {11, "upscope", "Up Scope (Submarine Periscope Arcade System)", "Grand Products", 1986,
     "A1000, A500, A500+", "Side Expansion 12-EPROM Board ($F00000) + Parallel 8255 PPI & 6116 NVRAM + Periscope POT1DAT",
     "Submarine Periscope Coin-Op Arcade System (Intel 8255 PPI + 256B NVRAM + TIP120 Lamps)",
     AmigaSystemBoard::kArchUpScopePpi, kSysA1k | kSysA500, 0, 0,
     0x00F00000u, 0x00080000u, 0x00F54000u, 0x00000100u,
     false, false, true, true,
     "roms/system_upscope.rom", "drivers/system_upscope_install.adf",
     "manuals/system_upscope_manual.txt", "manuals/UpScope.pdf", "",
     "Up Scope (Grand Products 1986 Submarine Periscope Shooter)",
     "First Amiga-based arcade machine (A1000+A1050 / A500) with 512 KB side-slot 12-EPROM board ($F00000..$F7FFFF), parallel-port 74374 latch + 256-byte 6116 battery NVRAM + Intel 8255 PPI + 8x TIP120 lamp/torpedo drivers, and rotatable periscope paddle on POT1DAT ($DFF014)."},
};

}  // namespace

const AmigaSystemInfo* AmigaSystemBoard::card_info(int card_id) {
  if (card_id < 1 || card_id > kCardCount) return nullptr;
  return &kAmigaSystemTable[card_id - 1];
}

bool AmigaSystemBoard::is_compatible(int card_id, bool is_a1000, bool is_a500, bool is_a500_plus,
                                     bool is_a600, bool is_a1200, bool is_a2000,
                                     bool is_a3000, bool is_a4000, bool is_cdtv, bool is_cd32) {
  const auto* inf = card_info(card_id);
  if (!inf) return false;
  uint16_t m = 0;
  if (is_a1000)     m |= kCompatA1000;
  if (is_a500)      m |= kCompatA500;
  if (is_a500_plus) m |= kCompatA500Plus | kCompatA500;
  if (is_a600)      m |= kCompatA600;
  if (is_a1200)     m |= kCompatA1200;
  if (is_a2000)     m |= kCompatA2000;
  if (is_a3000)     m |= kCompatA3000;
  if (is_a4000)     m |= kCompatA4000;
  if (is_cdtv)      m |= kCompatCDTV;
  if (is_cd32)      m |= kCompatCD32;
  return (inf->compat_mask & m) != 0;
}

void AmigaSystemBoard::reset(int card_id, std::vector<uint8_t> custom_rom) {
  card_id_ = (card_id >= 1 && card_id <= kCardCount) ? card_id : 0;
  configured_ = false;
  base_addr_ = 0;
  coin_counter_[0] = 0;
  coin_counter_[1] = 0;
  total_coins_ = 0;
  start_btn_[0] = false;
  start_btn_[1] = false;
  service_sw_ = false;
  dsw1_ = 0x01;
  game_slot_ = 0;
  mega_board_mapped_ = true;

  gun_input_select_ = 0;
  gun_x_[0] = 128; gun_x_[1] = 128;
  gun_y_[0] = 128; gun_y_[1] = 128;
  gun_trigger_[0] = false; gun_trigger_[1] = false;
  gun_holster_[0] = false; gun_holster_[1] = false;
  ld_frame_ = 1000;
  ld_target_frame_ = 0;
  ld_state_ = 1;
  ld_rx_fifo_.clear();

  prev_ciab_pra_ = 0xFF;
  parallel_data_ = 0xFF;
  upscope_addr_latch_ = 0;
  upscope_data_latch_ = 0xFF;
  upscope_ppi_regs_[0] = 0xFF;  // Active-low periscope inputs: all released
  upscope_ppi_regs_[1] = 0x00;  // Lamps
  upscope_ppi_regs_[2] = 0x00;  // Coin counter
  upscope_ppi_regs_[3] = 0x90;  // 8255 Mode 0 (PA in, PB/PC out)
  upscope_lamps_ = 0;
  periscope_x_ = 0x80;

  sbahn_notch_ = 0;
  sbahn_brake_ = 0;
  sbahn_signal_ = 0x01;

  sys_rom_.clear();
  mega_rom_.clear();
  nvram_.clear();
  zorro_ram_.clear();
  if (!enabled()) return;

  const auto* inf = info();
  if (!inf) return;

  uint32_t rsz = (inf->rom_size > 0) ? inf->rom_size : (64u * 1024u);
  sys_rom_.assign(rsz, 0xFFu);
  if (!custom_rom.empty()) {
    std::size_t n = std::min<std::size_t>(custom_rom.size(), sys_rom_.size());
    std::copy(custom_rom.begin(), custom_rom.begin() + n, sys_rom_.begin());
  } else {
    // Populate default ROM header + 68000 RTS entry stub + system signature
    sys_rom_[0] = 0x11; sys_rom_[1] = 0x11;
    sys_rom_[2] = 0x4E; sys_rom_[3] = 0xF9;
    sys_rom_[4] = static_cast<uint8_t>((inf->rom_base >> 24) & 0xFFu);
    sys_rom_[5] = static_cast<uint8_t>((inf->rom_base >> 16) & 0xFFu);
    sys_rom_[6] = 0x00; sys_rom_[7] = 0x10;
    sys_rom_[0x10] = 0x70; sys_rom_[0x11] = 0x00;
    sys_rom_[0x12] = 0x4E; sys_rom_[0x13] = 0x75;
    std::size_t slen = std::strlen(inf->name);
    for (std::size_t i = 0; i < slen && (0x20u + i) < sys_rom_.size(); ++i) {
      sys_rom_[0x20u + i] = static_cast<uint8_t>(inf->name[i]);
    }
  }

  // Arcadia / Electro Choice MGX / Horizontal Kit 1.5 MB Mega Board Game Slot ROM ($800000..$97FFFF)
  if (inf->arch_type == kArchArcadiaMulti) {
    mega_rom_.assign(0x180000u, 0xFFu);
    if (!custom_rom.empty()) {
      std::size_t n = std::min<std::size_t>(custom_rom.size(), mega_rom_.size());
      std::copy(custom_rom.begin(), custom_rom.begin() + n, mega_rom_.begin());
    }
    for (int slot = 0; slot < 10; ++slot) {
      uint32_t sbase = static_cast<uint32_t>(slot) * 0x20000u;
      if (sbase + 64u < mega_rom_.size()) {
        mega_rom_[sbase + 0] = 'M';
        mega_rom_[sbase + 1] = 'E';
        mega_rom_[sbase + 2] = 'G';
        mega_rom_[sbase + 3] = static_cast<uint8_t>('0' + slot);
      }
    }
  }

  uint32_t nvsz = (inf->nvram_size > 0) ? inf->nvram_size : 0x2000u;
  nvram_.assign(nvsz, 0x00u);

  if (inf->manuf_id != 0) {
    zorro_ram_.assign(64u * 1024u, 0x00u);
    zorro_ram_[0] = static_cast<uint8_t>((inf->manuf_id >> 8) & 0xFFu);
    zorro_ram_[1] = static_cast<uint8_t>(inf->manuf_id & 0xFFu);
    zorro_ram_[2] = inf->prod_id;
    zorro_ram_[3] = static_cast<uint8_t>(inf->id);
  }
}

void AmigaSystemBoard::insert_coin(int slot) {
  if (!enabled()) return;
  int s = slot & 1;
  if (coin_counter_[s] < 3) {
    ++coin_counter_[s];
  }
  ++total_coins_;
  // Also pulse active-low Coin 1/2 bit on Up Scope 8255 PPI Port A (bit 2 = Coin 1, bit 3 = Coin 2)
  upscope_ppi_regs_[0] &= static_cast<uint8_t>(~(s == 0 ? 0x04u : 0x08u));
}

void AmigaSystemBoard::set_game_slot(int slot) {
  game_slot_ = std::clamp(slot, 0, 9);
  mega_board_mapped_ = true;
}

void AmigaSystemBoard::on_potgo_write(uint16_t data) {
  // MAME alg_state::potgo_w: bit 15 controls output enable on pin 9, bit 14 selects Player 1 (0) or Player 2 (1) lightgun
  gun_input_select_ = (data & 0x8000u) ? ((data >> 14) & 1) : 0;
}

void AmigaSystemBoard::set_lightgun_pos(int player, uint8_t x, uint8_t y, bool trigger, bool holster) {
  int p = player & 1;
  gun_x_[p] = x;
  gun_y_[p] = y;
  gun_trigger_[p] = trigger;
  gun_holster_[p] = holster;
}

uint16_t AmigaSystemBoard::lightgun_vhpos() const {
  int p = gun_input_select_ & 1;
  int vx = 64 + (static_cast<int>(gun_x_[p]) * 320) / 255;
  int vy = 44 + (static_cast<int>(gun_y_[p]) * 200) / 255;
  return static_cast<uint16_t>(((vy & 0xFF) << 8) | ((vx >> 2) & 0xFF));
}

void AmigaSystemBoard::serial_tx_byte(uint8_t b) {
  if (!enabled()) return;
  // Sony LDP-1450 / Pioneer LDP-1600P RS232 LaserDisc Player Command Protocol (9600 8N1)
  if (b >= '0' && b <= '9') {
    ld_target_frame_ = (ld_target_frame_ * 10u + static_cast<uint32_t>(b - '0')) % 100000u;
    ld_rx_fifo_.push_back(0x0Au);  // LDP-1450 ACK
    return;
  }
  switch (b) {
    case 0x3Au:  // Play / Enter
    case 0x3Bu:  // Play Fast
      if (ld_state_ == 3 && ld_target_frame_ > 0) {
        ld_frame_ = ld_target_frame_;
        ld_target_frame_ = 0;
      }
      ld_state_ = 1;  // Play
      ld_rx_fifo_.push_back(0x0Au);  // ACK
      break;
    case 0x40u:  // Search
      ld_state_ = 3;  // Search mode (awaiting digits + 0x3A Enter)
      ld_target_frame_ = 0;
      ld_rx_fifo_.push_back(0x0Au);  // ACK
      break;
    case 0x43u:  // Clear
      ld_target_frame_ = 0;
      ld_rx_fifo_.push_back(0x0Au);  // ACK
      break;
    case 0x4Fu:  // Still / Pause
      ld_state_ = 2;  // Still
      ld_rx_fifo_.push_back(0x0Au);  // ACK
      break;
    case 0x60u: {  // Address Inquire -> returns 5 ASCII frame digits
      char fbuf[8];
      std::snprintf(fbuf, sizeof(fbuf), "%05u", ld_frame_ % 100000u);
      for (int i = 0; i < 5; ++i) ld_rx_fifo_.push_back(static_cast<uint8_t>(fbuf[i]));
      break;
    }
    case 0x67u:  // Status Inquire -> returns 5-byte LDP-1450 status (0x80 = Ready, 0x01 = Playing)
      ld_rx_fifo_.push_back(0x80u);
      ld_rx_fifo_.push_back(0x00u);
      ld_rx_fifo_.push_back(0x10u);
      ld_rx_fifo_.push_back(0x00u);
      ld_rx_fifo_.push_back((ld_state_ == 1) ? 0x01u : 0x20u);
      break;
    default:
      ld_rx_fifo_.push_back(0x0Au);  // Default LDP-1450 ACK
      break;
  }
}

bool AmigaSystemBoard::serial_rx_pop(uint8_t& b) {
  if (ld_rx_fifo_.empty()) return false;
  b = ld_rx_fifo_.front();
  ld_rx_fifo_.pop_front();
  return true;
}

bool AmigaSystemBoard::cia_a_portb_read(uint8_t& val) const {
  if (!enabled()) return false;
  const auto* inf = info();
  if (!inf) return false;

  if (inf->has_periscope_ppi) {
    // MAME upscope_state::upscope_cia_0_portb_r: returns latched 6116 NVRAM or 8255 PPI byte
    val = upscope_data_latch_;
    return true;
  }
  if (inf->arch_type == kArchArcadiaMulti) {
    // MAME arcadia_amiga_state CIA0PORTB:
    // Bit 0: DSW1 (1=Reset, 0=Set)
    // Bit 1: Service (active-low)
    // Bit 2: Start 2 (active-low)
    // Bit 3: Start 1 (active-low)
    // Bits 5:4: Coin Counter 1 (0..3)
    // Bits 7:6: Coin Counter 2 (0..3)
    uint8_t v = (dsw1_ & 0x01u);
    if (!service_sw_)   v |= 0x02u;
    if (!start_btn_[1]) v |= 0x04u;
    if (!start_btn_[0]) v |= 0x08u;
    v |= static_cast<uint8_t>((coin_counter_[0] & 0x03u) << 4);
    v |= static_cast<uint8_t>((coin_counter_[1] & 0x03u) << 6);
    val = v;
    return true;
  }
  return false;
}

void AmigaSystemBoard::cia_a_portb_write(uint8_t val) {
  if (!enabled()) return;
  const auto* inf = info();
  if (!inf) return;

  parallel_data_ = val;
  if (inf->arch_type == kArchArcadiaMulti) {
    // MAME arcadia_amiga_state::arcadia_cia_0_portb_w: writing 0 in bit 0 clears one coin
    if ((val & 0x01u) == 0) {
      if (coin_counter_[0] > 0) --coin_counter_[0];
      else if (coin_counter_[1] > 0) --coin_counter_[1];
    }
  }
}

void AmigaSystemBoard::cia_b_porta_write(uint8_t data) {
  if (!enabled() || !has_periscope_ppi()) {
    prev_ciab_pra_ = data;
    return;
  }
  // MAME upscope_state::upscope_cia_1_porta_w:
  // PA2 = SEL (bit 2, mask 4), PA1 = POUT (bit 1, mask 2), PA0 = BUSY (bit 0, mask 1)
  if ((prev_ciab_pra_ & 0x02u) != 0 && (data & 0x02u) == 0) {
    // Low transition of POUT (bit 1)
    uint8_t sb = data & 0x05u;
    if (sb == 0x04u) {
      // SEL == 1 && BUSY == 0: latch NVRAM / 8255 address
      upscope_addr_latch_ = parallel_data_;
    } else if (sb == 0x05u) {
      // SEL == 1 && BUSY == 1: write to 8255 PPI register (addr & 3)
      uint8_t reg = upscope_addr_latch_ & 0x03u;
      upscope_ppi_regs_[reg] = parallel_data_;
      if (reg == 1) upscope_lamps_ = parallel_data_;
    } else if (sb == 0x01u) {
      // SEL == 0 && BUSY == 1: write to 256-byte battery-backed 6116 NVRAM
      if (!nvram_.empty()) {
        nvram_[upscope_addr_latch_ % nvram_.size()] = parallel_data_;
      }
    }
  } else if ((prev_ciab_pra_ & 0x01u) != 0 && (data & 0x01u) == 0) {
    // Low transition of BUSY (bit 0)
    if ((data & 0x04u) != 0) {
      // SEL == 1: read 8255 PPI register (addr & 3)
      upscope_data_latch_ = upscope_ppi_regs_[upscope_addr_latch_ & 0x03u];
    } else {
      // SEL == 0: read 256-byte 6116 NVRAM
      upscope_data_latch_ = (!nvram_.empty()) ? nvram_[upscope_addr_latch_ % nvram_.size()] : 0x00u;
    }
  }
  prev_ciab_pra_ = data;
}

bool AmigaSystemBoard::autoconfig_read(uint32_t addr, uint8_t& val) const {
  const auto* inf = info();
  if (!enabled() || configured_ || !inf || inf->manuf_id == 0) return false;
  uint32_t off = addr & 0xFFu;
  if (off & 1u) {
    val = 0xFFu;
    return true;
  }
  auto nib = [](uint8_t b, bool high) -> uint8_t {
    uint8_t n = high ? ((b >> 4) & 0x0Fu) : (b & 0x0Fu);
    return static_cast<uint8_t>((~n & 0x0Fu) << 4);
  };
  switch (off) {
    case 0x00: val = 0xC0u; return true;  // Zorro II I/O board
    case 0x02: val = 0x10u; return true;  // 64 KB window
    case 0x04: val = nib(inf->prod_id, true); return true;
    case 0x06: val = nib(inf->prod_id, false); return true;
    case 0x08: val = nib(0x00, true); return true;
    case 0x0A: val = nib(0x00, false); return true;
    case 0x10: val = nib(static_cast<uint8_t>(inf->manuf_id >> 8), true); return true;
    case 0x12: val = nib(static_cast<uint8_t>(inf->manuf_id >> 8), false); return true;
    case 0x14: val = nib(static_cast<uint8_t>(inf->manuf_id & 0xFFu), true); return true;
    case 0x16: val = nib(static_cast<uint8_t>(inf->manuf_id & 0xFFu), false); return true;
    case 0x18: val = nib(0x19, true); return true;
    case 0x1A: val = nib(0x92, false); return true;
    case 0x1C: val = nib(static_cast<uint8_t>(card_id_), true); return true;
    case 0x1E: val = nib(static_cast<uint8_t>(card_id_), false); return true;
    case 0x40:
    case 0x42:
      val = 0x00u;
      return true;
    default:
      val = 0xFFu;
      return true;
  }
}

bool AmigaSystemBoard::autoconfig_write(uint32_t addr, uint8_t val) {
  const auto* inf = info();
  if (!enabled() || configured_ || !inf || inf->manuf_id == 0) return false;
  uint32_t off = addr & 0xFFu;
  if (off == 0x48) {
    base_addr_ = static_cast<uint32_t>(val) << 16;
    configured_ = true;
    return true;
  }
  if (off == 0x4C) {
    base_addr_ = 0;
    configured_ = true;
    return true;
  }
  return true;
}

bool AmigaSystemBoard::mem_read8(uint32_t addr, uint8_t& val) {
  if (!enabled()) return false;
  const auto* inf = info();
  if (!inf) return false;

  // 1. Unified Amiga-Based System Telemetry & Control Window ($00E9F200..$00E9F23F)
  if (addr >= 0x00E9F200u && addr < 0x00E9F240u) {
    uint32_t off = addr - 0x00E9F200u;
    switch (off) {
      case 0x00: val = 'S'; return true;  // 'SY' signature
      case 0x01: val = 'Y'; return true;
      case 0x02: val = static_cast<uint8_t>(card_id_); return true;
      case 0x03: val = static_cast<uint8_t>(inf->arch_type); return true;
      case 0x04: val = coin_counter_[0]; return true;
      case 0x05: val = coin_counter_[1]; return true;
      case 0x06: val = static_cast<uint8_t>(game_slot_); return true;
      case 0x07: val = static_cast<uint8_t>((mega_board_mapped_ ? 0x01u : 0u) |
                                            (gun_input_select_ ? 0x02u : 0u) |
                                            (service_sw_ ? 0x04u : 0u) |
                                            (start_btn_[0] ? 0x08u : 0u) |
                                            (start_btn_[1] ? 0x10u : 0u)); return true;
      case 0x08: val = static_cast<uint8_t>((ld_frame_ >> 8) & 0xFFu); return true;
      case 0x09: val = static_cast<uint8_t>(ld_frame_ & 0xFFu); return true;
      case 0x0A: val = ld_state_; return true;
      case 0x0B: val = periscope_x_; return true;
      case 0x0C: val = upscope_lamps_; return true;
      case 0x0D: val = sbahn_notch_; return true;
      case 0x0E: val = sbahn_brake_; return true;
      case 0x0F: val = sbahn_signal_; return true;
      case 0x10: val = static_cast<uint8_t>(lightgun_vhpos() >> 8); return true;
      case 0x11: val = static_cast<uint8_t>(lightgun_vhpos() & 0xFFu); return true;
      default:   val = 0; return true;
    }
  }

  // 2. Arcadia Super Select / Electro Choice MGX / Horizontal Kit / Sente / Riverboat Queen ($800000..$9FFFFF)
  if (inf->arch_type == kArchArcadiaMulti) {
    // $800000..$97FFFF: 1.5 MB Switched Mega Board Game Slot ROM
    if (addr >= 0x00800000u && addr < 0x00980000u && !mega_rom_.empty()) {
      if (!mega_board_mapped_) {
        val = 0xFFu;
        return true;
      }
      uint32_t slot_off = (static_cast<uint32_t>(game_slot_) * 0x20000u + (addr - 0x00800000u)) %
                          static_cast<uint32_t>(mega_rom_.size());
      val = mega_rom_[slot_off];
      return true;
    }
    // $980000..$9FBFFF: TenPlay / OnePlay Global Control Program BIOS ROM mirror
    if (addr >= 0x00980000u && addr < 0x009FC000u && !sys_rom_.empty()) {
      val = sys_rom_[(addr - 0x00980000u) % sys_rom_.size()];
      return true;
    }
    // $9FC000..$9FFFFD: 16 KB Battery-Backed Operator NVRAM
    if (addr >= 0x009FC000u && addr < 0x009FFFFEu && !nvram_.empty()) {
      val = nvram_[(addr - 0x009FC000u) % nvram_.size()];
      return true;
    }
    // $9FFFFE..$9FFFFF: Multi-BIOS Game Slot Select Register
    if (addr == 0x009FFFFEu || addr == 0x009FFFFFu) {
      val = (addr == 0x009FFFFEu) ? 0x00u : static_cast<uint8_t>(game_slot_);
      return true;
    }
  }

  // 3. American Laser Games ($F54000..$F55FFF Rev A & $F7C000..$F7DFFF Rev B) & Picmatic Magic Laser ($F40000..$F41FFF) NVRAM
  if (inf->arch_type == kArchLaserDiscAlg && !nvram_.empty()) {
    if ((addr >= 0x00F40000u && addr < 0x00F42000u) ||
        (addr >= 0x00F54000u && addr < 0x00F56000u) ||
        (addr >= 0x00F7C000u && addr < 0x00F7E000u)) {
      val = nvram_[addr & 0x1FFFu];
      return true;
    }
  }

  // 4. Primary Side-Slot Game / BIOS ROM at $F00000..($F00000 + rom_size)
  if (inf->rom_base == 0x00F00000u || inf->arch_type == kArchArcadiaMulti) {
    uint32_t rlen = !sys_rom_.empty() ? static_cast<uint32_t>(sys_rom_.size()) : 0u;
    if (rlen > 0 && addr >= 0x00F00000u && addr < 0x00F00000u + rlen) {
      val = sys_rom_[addr - 0x00F00000u];
      return true;
    }
  }

  // 5. Zorro II AutoConfig Window (Berlin S-Bahn Simulator 2011/80 & Gamma Works MicroSEGAMS 2011/81)
  if (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x10000u) {
    uint32_t off = addr - base_addr_;
    val = (off < zorro_ram_.size()) ? zorro_ram_[off] : 0xFFu;
    return true;
  }
  return false;
}

bool AmigaSystemBoard::mem_write8(uint32_t addr, uint8_t val) {
  if (!enabled()) return false;
  const auto* inf = info();
  if (!inf) return false;

  // 1. Unified Amiga-Based System Telemetry & Control Window ($00E9F200..$00E9F23F)
  if (addr >= 0x00E9F200u && addr < 0x00E9F240u) {
    uint32_t off = addr - 0x00E9F200u;
    switch (off) {
      case 0x04: insert_coin(0); return true;
      case 0x05: insert_coin(1); return true;
      case 0x06: set_game_slot(val); return true;
      case 0x0B: periscope_x_ = val; return true;
      case 0x0C: upscope_lamps_ = val; return true;
      case 0x0D: sbahn_notch_ = val & 7u; return true;
      case 0x0E: sbahn_brake_ = std::min<uint8_t>(val, 100u); return true;
      case 0x0F: sbahn_signal_ = val; return true;
      default:   return true;
    }
  }

  // 2. Arcadia / Electro Choice MGX / Horizontal Kit / Sente / Riverboat Queen NVRAM ($9FC000..$9FFFFD) & Slot Select ($9FFFFE..$9FFFFF)
  if (inf->arch_type == kArchArcadiaMulti) {
    if (addr >= 0x009FC000u && addr < 0x009FFFFEu && !nvram_.empty()) {
      nvram_[(addr - 0x009FC000u) % nvram_.size()] = val;
      return true;
    }
    if (addr == 0x009FFFFEu || addr == 0x009FFFFFu) {
      // MAME arcadia_multibios_change_game: data == 0 maps Mega Board at $800000..$97FFFF; data != 0 selects slot / unmaps
      if (addr == 0x009FFFFFu) {
        if (val == 0) {
          mega_board_mapped_ = true;
          game_slot_ = 0;
        } else if (val <= 9) {
          mega_board_mapped_ = true;
          game_slot_ = val;
        } else {
          mega_board_mapped_ = false;
        }
      }
      return true;
    }
  }

  // 3. American Laser Games ($F54000 / $F7C000) & Picmatic Magic Laser ($F40000) 8 KB NVRAM
  if (inf->arch_type == kArchLaserDiscAlg && !nvram_.empty()) {
    if ((addr >= 0x00F40000u && addr < 0x00F42000u) ||
        (addr >= 0x00F54000u && addr < 0x00F56000u) ||
        (addr >= 0x00F7C000u && addr < 0x00F7E000u)) {
      nvram_[addr & 0x1FFFu] = val;
      return true;
    }
  }

  // 4. Zorro II AutoConfig Window (Berlin S-Bahn Simulator & MicroSEGAMS)
  if (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x10000u) {
    uint32_t off = addr - base_addr_;
    if (off < zorro_ram_.size()) zorro_ram_[off] = val;
    return true;
  }
  return false;
}

// ============================================================================
// Unified Amiga Busboards, PCI Bridges & Plug-In PCI Expansion Cards
// ============================================================================
namespace {

// compat_mask bits:
// Bit 1 (0x02): A500 / A500+
// Bit 4 (0x10): A1200 / A1200HD
// Bit 5 (0x20): A1500 / A2000 / A2500
// Bit 6 (0x40): A3000 / A3000T / A3500
// Bit 7 (0x80): A4000 / A4000T
constexpr BusboardInfo kBusboards[PciBusBoard::kBusboardCount] = {
    {1, "micronik_1200_z3i", "A1200 Z-3i (6860) Zorro II/III + 3x PCI + SCSI", "MicroniK", 1996,
     true, true, true, true, 3855u, 1u, 0x0010u,
     "drivers/micronik_1200_z3i_install.adf", "manuals/micronik_1200_z3i_manual.txt", "manuals/MicronikA1200Z-3i.pdf"},
    {2, "micronik_1200_z2i", "A1200 Z-2i (6840) / Infinitiv 5x Zorro II + Video", "MicroniK", 1995,
     true, false, false, false, 3855u, 2u, 0x0010u,
     "drivers/micronik_1200_z3i_install.adf", "manuals/micronik_1200_z3i_manual.txt", "manuals/MicronikA1200_Z1i_Z2i_Z-3i_Jumpers.pdf"},
    {3, "elbox_mediator_1200", "Mediator PCI 1200 / TX / SX (6x PCI 2.1 Busboard)", "Elbox Computer", 2000,
     true, false, true, false, 2206u, 33u, 0x0010u,
     "drivers/rtg_matay_prometheus_voodoo3_install.adf", "manuals/rtg_matay_prometheus_voodoo3_manual.txt", ""},
    {4, "elbox_mediator_4000", "Mediator PCI 3000D / 4000D / 4000Di (5x PCI 2.1 + Zorro III)", "Elbox Computer", 2001,
     true, true, true, false, 2206u, 40u, 0x00D0u,
     "drivers/rtg_matay_prometheus_voodoo3_install.adf", "manuals/rtg_matay_prometheus_voodoo3_manual.txt", ""},
    {5, "matay_prometheus_pci", "Prometheus PCI (Zorro III -> 4x PCI 2.1 Bridge)", "Matay / E3B", 2001,
     true, true, true, false, 44359u, 1u, 0x00D0u,
     "drivers/rtg_matay_prometheus_voodoo3_install.adf", "manuals/rtg_matay_prometheus_voodoo3_manual.txt", ""},
    {6, "dce_grex_1200_pci", "G-REX 1200 PCI (Blizzard PPC Local Bus -> 4x PCI 2.1)", "DCE / Phase 5", 2001,
     true, true, true, false, 8512u, 101u, 0x0010u,
     "drivers/rtg_matay_prometheus_voodoo3_install.adf", "manuals/phase5_blizzard_ppc_manual.txt", ""},
    {7, "dce_grex_4000_pci", "G-REX 4000D / 4000T PCI (CyberStorm PPC Local -> 4x PCI + Z3)", "DCE / Phase 5", 2001,
     true, true, true, false, 8512u, 102u, 0x00C0u,
     "drivers/rtg_matay_prometheus_voodoo3_install.adf", "manuals/phase5_cyberstorm_ppc_manual.txt", ""},
    {8, "elbox_z4_busboard", "Zorro IV / Winner ZIV 5x Zorro II + Fast ZIV Busboard", "Elbox Computer", 1999,
     true, false, false, false, 2206u, 4u, 0x0010u,
     "drivers/micronik_1200_z3i_install.adf", "manuals/micronik_1200_z3i_manual.txt", ""},
    {9, "rbm_onboard_1200ex", "OnBoard 1200ex / TowerHawk 1200ex 5x Zorro II + Video", "RBM Digital Technik", 1996,
     true, false, false, false, 2129u, 1u, 0x0010u,
     "drivers/micronik_1200_z3i_install.adf", "manuals/micronik_1200_z3i_manual.txt", ""},
    {10, "eagle_1200_z2", "Eagle / Winner A1200 5x Zorro II + ISA Busboard", "Eagle Computer", 1995,
     true, false, false, false, 2129u, 2u, 0x0010u,
     "drivers/micronik_1200_z3i_install.adf", "manuals/micronik_1200_z3i_manual.txt", ""},
    {11, "ateo_ateobus_1200", "AteoBus 1200 High-Speed ISA + Zorro II Busboard", "Atéo Concepts", 1996,
     true, false, false, false, 2026u, 1u, 0x0010u,
     "drivers/rtg_ateo_pixel64_install.adf", "manuals/rtg_ateo_pixel64_manual.txt", ""},
    {12, "micronik_a500_z2", "A500 Z-2 (6820) Side-Slot -> 5x Zorro II + Video Busboard", "MicroniK", 1994,
     true, false, false, false, 3855u, 5u, 0x0002u,
     "drivers/micronik_1200_z3i_install.adf", "manuals/micronik_1200_z3i_manual.txt", ""},
};

constexpr PciChildCardInfo kPciGpus[PciBusBoard::kPciGpuCount] = {
    {1, "3dfx Voodoo 3 2000 / 3000 PCI (16 MB SDRAM, Warp3D Avenger)", "3dfx Voodoo3 Avenger",
     0x121Au, 0x0005u, 0x030000u, "Picasso96 Voodoo.card + W3D_Avenger.library"},
    {2, "3dfx Voodoo 4 4500 / Voodoo 5 5500 PCI (32/64 MB VSA-100, Warp3D)", "3dfx VSA-100 Napalm",
     0x121Au, 0x0009u, 0x030000u, "Picasso96 Voodoo.card + W3D_Napalm.library"},
    {3, "ATI Radeon 9200 / 9250 PCI (64/128 MB DDR, RV280, Warp3D)", "ATI Radeon RV280",
     0x1002u, 0x5960u, 0x030000u, "Picasso96 Radeon.card + W3D_Radeon.library"},
    {4, "S3 ViRGE DX / GX PCI (4 MB EDO DRAM, Warp3D ViRGE)", "S3 86C375/86C385 ViRGE",
     0x5333u, 0x8A01u, 0x030000u, "Picasso96 Virge.card + W3D_Virge.library"},
    {5, "3Dlabs Permedia 2V PCI (8 MB 64-bit SGRAM, Warp3D Permedia2)", "3Dlabs Permedia 2V",
     0x3D3Du, 0x0009u, 0x030000u, "Picasso96 / CGX Permedia2 + W3D_Permedia2.library"},
    {6, "3dfx Voodoo Banshee PCI (16 MB SGRAM @ 100 MHz, 2D/3D Banshee, Warp3D)", "3dfx Voodoo Banshee",
     0x121Au, 0x0003u, 0x030000u, "Picasso96 Voodoo.card + W3D_Avenger.library"},
    {7, "3dfx Voodoo 3 2000 PCI (16 MB SDRAM @ 143 MHz, 300 MHz RAMDAC, Warp3D)", "3dfx Voodoo3 2000 Avenger",
     0x121Au, 0x0005u, 0x030000u, "Picasso96 Voodoo.card + W3D_Avenger.library"},
    {8, "3dfx Voodoo 4 4500 PCI (32 MB SDRAM @ 166 MHz, Single VSA-100 Napalm, 2x FSAA)", "3dfx VSA-100 Napalm",
     0x121Au, 0x0009u, 0x030000u, "Picasso96 Voodoo.card + W3D_Napalm.library"},
    {9, "3dfx Voodoo 5 5500 PCI (64 MB Dual VSA-100 SLI @ 166 MHz, 4x RGSSAA)", "Dual 3dfx VSA-100 Napalm SLI",
     0x121Au, 0x0009u, 0x030000u, "Picasso96 Voodoo.card + W3D_Napalm.library"},
};

constexpr PciChildCardInfo kPciSounds[PciBusBoard::kPciSoundCount] = {
    {1, "Creative SoundBlaster 128 PCI (Ensoniq ES1371 / ES1373 16-bit 48 kHz)", "Ensoniq ES1371",
     0x1274u, 0x1371u, 0x040100u, "AHI sb128.audio"},
    {2, "TerraTec 512i Digital PCI (ForteMedia FM801 16-bit 48 kHz Multi-Channel)", "ForteMedia FM801",
     0x1319u, 0x0801u, 0x040100u, "AHI fm801.audio"},
    {3, "Creative SoundBlaster Live! 5.1 PCI (EMU10K1 Hardware DSP)", "Creative EMU10K1",
     0x1102u, 0x0002u, 0x040100u, "AHI emu10kx.audio"},
};

constexpr PciChildCardInfo kPciNets[PciBusBoard::kPciNetCount] = {
    {1, "Realtek RTL8139D Fast Ethernet 10/100 Mbps PCI", "Realtek RTL8139D",
     0x10ECu, 0x8139u, 0x020000u, "SANA-II fastethernet.device / rtl8139.device"},
    {2, "Realtek RTL8029AS NE2000 10 Mbps Ethernet PCI", "Realtek RTL8029AS",
     0x10ECu, 0x8029u, 0x020000u, "SANA-II mediatornet.device / prm-8029.device"},
    {3, "3Com 3C905B/C Fast EtherLink XL 10/100 Mbps PCI", "3Com 3C905C Tornado",
     0x10B7u, 0x9200u, 0x020000u, "SANA-II 3c90x.device"},
};

constexpr PciChildCardInfo kPciUsbs[PciBusBoard::kPciUsbCount] = {
    {1, "Elbox Spider II USB 2.0 PCI (NEC uPD720101 Dual OHCI + EHCI)", "NEC uPD720101 USB 2.0",
     0x1033u, 0x0035u, 0x0C0310u, "Poseidon spider.device"},
    {2, "Silicon Image SiI0680 UltraATA-133 PCI IDE/RAID Controller", "Silicon Image SiI0680",
     0x1095u, 0x0680u, 0x010185u, "sii0680ide.device"},
    {3, "Brooktree Bt848 / Bt878 WinTV PCI TV Tuner & Video Capture", "Conexant Bt878A",
     0x109Eu, 0x036Eu, 0x040000u, "Mediator tv.library / VHI"},
};

}  // namespace

const BusboardInfo* PciBusBoard::card_info(int card_id) {
  if (card_id < 1 || card_id > kBusboardCount) return nullptr;
  return &kBusboards[card_id - 1];
}

bool PciBusBoard::is_compatible(int card_id, bool is_a500_series, bool is_a1200,
                                bool is_a2000_series, bool is_a3000, bool is_a4000) {
  if (card_id == 0) return true;
  const auto* inf = card_info(card_id);
  if (!inf) return false;
  uint16_t m = inf->compat_mask;
  if (is_a500_series && (m & 0x02u)) return true;
  if (is_a1200 && (m & 0x10u)) return true;
  if (is_a2000_series && (m & 0x20u)) return true;
  if (is_a3000 && (m & 0x40u)) return true;
  if (is_a4000 && (m & 0x80u)) return true;
  return false;
}

const PciChildCardInfo* PciBusBoard::gpu_info(int id) {
  if (id < 1 || id > kPciGpuCount) return nullptr;
  return &kPciGpus[id - 1];
}

const PciChildCardInfo* PciBusBoard::sound_info(int id) {
  if (id < 1 || id > kPciSoundCount) return nullptr;
  return &kPciSounds[id - 1];
}

const PciChildCardInfo* PciBusBoard::net_info(int id) {
  if (id < 1 || id > kPciNetCount) return nullptr;
  return &kPciNets[id - 1];
}

const PciChildCardInfo* PciBusBoard::usb_info(int id) {
  if (id < 1 || id > kPciUsbCount) return nullptr;
  return &kPciUsbs[id - 1];
}

void PciBusBoard::reset(int busboard_id, int pci_gpu_id, int pci_sound_id,
                        int pci_net_id, int pci_usb_id, bool z3_bus_available) {
  busboard_id_ = (busboard_id >= 1 && busboard_id <= kBusboardCount) ? busboard_id : 0;
  pci_gpu_id_ = (pci_gpu_id >= 1 && pci_gpu_id <= kPciGpuCount) ? pci_gpu_id : 0;
  pci_sound_id_ = (pci_sound_id >= 1 && pci_sound_id <= kPciSoundCount) ? pci_sound_id : 0;
  pci_net_id_ = (pci_net_id >= 1 && pci_net_id <= kPciNetCount) ? pci_net_id : 0;
  pci_usb_id_ = (pci_usb_id >= 1 && pci_usb_id <= kPciUsbCount) ? pci_usb_id : 0;
  const auto* inf = info();
  z3_mode_ = inf && inf->provides_z3 && z3_bus_available && (busboard_id_ == 4 || busboard_id_ == 5 || busboard_id_ == 7);
  configured_ = false;
  shut_up_ = false;
  cfg_hi_ = 0;
  base_addr_ = 0;
  pci_cfg_addr_ = 0x80000000u;
  pci_bar0_[0] = 0x40000000u;
  pci_bar1_[0] = 0x40800000u;
  pci_bar0_[1] = 0x41000000u;
  pci_bar1_[1] = 0x41001000u;
  pci_bar0_[2] = 0x41010000u;
  pci_bar1_[2] = 0x41011000u;
  pci_bar0_[3] = 0x41020000u;
  pci_bar1_[3] = 0x41021000u;
  for (int i = 0; i < 4; ++i) pci_cmd_[i] = 0x0007u;  // I/O + Memory + Bus Master enabled
  window_bank_ = 0;
}

uint32_t PciBusBoard::pci_config_read32(int slot, uint8_t reg_offset) const {
  if (!provides_pci() || slot < 0 || slot >= 4) return 0xFFFFFFFFu;
  const PciChildCardInfo* child = nullptr;
  if (slot == 0) child = gpu_info(pci_gpu_id_);
  else if (slot == 1) child = sound_info(pci_sound_id_);
  else if (slot == 2) child = net_info(pci_net_id_);
  else if (slot == 3) child = usb_info(pci_usb_id_);
  if (!child) return 0xFFFFFFFFu;

  switch (reg_offset & 0xFCu) {
    case 0x00:  // Vendor ID (low 16) | Device ID (high 16)
      return (static_cast<uint32_t>(child->device_id) << 16) | child->vendor_id;
    case 0x04:  // Command (low 16) | Status (high 16: 0x0280 = Fast Back-to-Back + Medium DEVSEL)
      return 0x02800000u | pci_cmd_[slot];
    case 0x08:  // Revision ID (0x01) | 24-bit Class Code
      return (child->class_code << 8) | 0x01u;
    case 0x0C:  // Cache Line / Latency Timer (0x40) / Header Type (0x00)
      return 0x00004008u;
    case 0x10:  // BAR0 (Linear Framebuffer or Primary MMIO/IO Aperture)
      return pci_bar0_[slot];
    case 0x14:  // BAR1 (Secondary MMIO/IO Aperture)
      return pci_bar1_[slot];
    case 0x2C: {  // Subsystem Vendor ID | Subsystem ID
      uint16_t subsys = child->device_id;
      if (slot == 0) {
        if (pci_gpu_id_ == 1) subsys = 0x0004u;       // Voodoo 3 3000 PCI
        else if (pci_gpu_id_ == 6) subsys = 0x0003u;  // Voodoo Banshee PCI
        else if (pci_gpu_id_ == 7) subsys = 0x0036u;  // Voodoo 3 2000 PCI
        else if (pci_gpu_id_ == 8) subsys = 0x0007u;  // Voodoo 4 4500 PCI (Single VSA-100)
        else if (pci_gpu_id_ == 9) subsys = 0x0009u;  // Voodoo 5 5500 PCI (Dual VSA-100 SLI)
      }
      return (static_cast<uint32_t>(subsys) << 16) | child->vendor_id;
    }
    case 0x3C:  // Interrupt Line (INT A = 1, IRQ 5)
      return 0x00000105u;
    default:
      return 0x00000000u;
  }
}

void PciBusBoard::pci_config_write32(int slot, uint8_t reg_offset, uint32_t val) {
  if (!provides_pci() || slot < 0 || slot >= 4) return;
  switch (reg_offset & 0xFCu) {
    case 0x04:
      pci_cmd_[slot] = static_cast<uint16_t>(val & 0xFFFFu);
      break;
    case 0x10:
      if (val != 0xFFFFFFFFu && val != 0) pci_bar0_[slot] = val & 0xFFFFFFF0u;
      break;
    case 0x14:
      if (val != 0xFFFFFFFFu && val != 0) pci_bar1_[slot] = val & 0xFFFFFFF0u;
      break;
    default:
      break;
  }
}

bool PciBusBoard::autoconfig_read(uint32_t addr, uint8_t& val) const {
  if (!enabled() || configured_ || shut_up_) return false;
  const auto* inf = info();
  if (!inf || inf->manuf_id == 0) return false;
  uint8_t er_type = z3_mode_ ? 0x80u : 0xC1u;  // Zorro III 16MB or Zorro II 64KB I/O board
  uint8_t er_flags = z3_mode_ ? 0x80u : 0x00u;
  return std_autoconfig_read(addr, er_type, inf->prod_id, er_flags, inf->manuf_id, val, 0x05000201u);
}

bool PciBusBoard::autoconfig_write(uint32_t addr, uint8_t val) {
  if (!enabled() || configured_ || shut_up_) return false;
  uint32_t off = addr & 0xFFu;
  if (off == 0x44u) {
    cfg_hi_ = val;
    if (z3_mode_) {
      base_addr_ = (static_cast<uint32_t>(cfg_hi_) << 24) | (static_cast<uint32_t>(cfg_lo_) << 16);
      if (base_addr_ >= 0x10000000u) configured_ = true;
    }
    return true;
  }
  if (off == 0x45u || off == 0x46u) {
    cfg_lo_ = (cfg_lo_ & 0x0Fu) | (val & 0xF0u);
    return true;
  }
  if (off == 0x48u) {
    if (z3_mode_) {
      if (val >= 0x10u) {
        base_addr_ = static_cast<uint32_t>(val) << 24;
        configured_ = true;
      } else {
        cfg_lo_ = (cfg_lo_ & 0x0Fu) | (val & 0xF0u);
      }
    } else {
      base_addr_ = static_cast<uint32_t>(val) << 16;
      configured_ = true;
    }
    return true;
  }
  if (off == 0x4Au) {
    cfg_lo_ = (cfg_lo_ & 0xF0u) | ((val >> 4) & 0x0Fu);
    return true;
  }
  if (off == 0x4Cu || off == 0x4Eu) {
    shut_up_ = true;
    return true;
  }
  return true;
}

bool PciBusBoard::mem_read8(uint32_t addr, uint8_t& val) const {
  if (!enabled()) return false;

  // 1. Unified PCI / Busboard Configuration & Discovery Window ($00E9F300..$00E9F3FF)
  //    +$00..$03: 'PCIB' (0x50434942)
  //    +$04:      Active Busboard ID (1..12)
  //    +$05:      Bus Capability Flags (Bit 0=Z2, Bit 1=Z3, Bit 2=PCI, Bit 3=Onboard SCSI)
  //    +$06:      Populated PCI Slot Count (0..4)
  //    +$07:      Active Window Bank (Mediator / Zorro II window bank 0..255)
  //    +$08..$0B: PCI Config Address Latch ($CF8 equivalent)
  //    +$0C..$0F: PCI Config Data Port ($CFC equivalent — reads selected slot/register)
  //    +$10..$4F: Direct 16-byte summary per PCI Slot 0..3 (Vendor/Device ID, Class, BAR0, BAR1)
  //    +$80..$FF: Full PCI Config Space of currently addressed PCI slot
  if (addr >= 0x00E9F300u && addr < 0x00E9F400u) {
    uint32_t off = addr - 0x00E9F300u;
    auto rd_be32 = [](uint32_t w, uint32_t o) -> uint8_t {
      return static_cast<uint8_t>((w >> ((3u - (o & 3u)) * 8u)) & 0xFFu);
    };
    if (off < 0x04u) { val = rd_be32(0x50434942u, off); return true; }  // 'PCIB'
    if (off == 0x04u) { val = static_cast<uint8_t>(busboard_id_); return true; }
    if (off == 0x05u) {
      uint8_t fl = (provides_z2() ? 1u : 0u) | (provides_z3() ? 2u : 0u) |
                   (provides_pci() ? 4u : 0u) | ((info() && info()->has_onboard_scsi) ? 8u : 0u);
      val = fl;
      return true;
    }
    if (off == 0x06u) { val = static_cast<uint8_t>(populated_pci_slots()); return true; }
    if (off == 0x07u) { val = window_bank_; return true; }
    if (off >= 0x08u && off < 0x0Cu) { val = rd_be32(pci_cfg_addr_, off - 0x08u); return true; }
    if (off >= 0x0Cu && off < 0x10u) {
      int slot = static_cast<int>((pci_cfg_addr_ >> 11) & 3u);
      uint8_t reg = static_cast<uint8_t>(pci_cfg_addr_ & 0xFCu);
      uint32_t cfg_w = pci_config_read32(slot, reg);
      val = rd_be32(cfg_w, off - 0x0Cu);
      return true;
    }
    if (off >= 0x10u && off < 0x50u) {
      int slot = static_cast<int>((off - 0x10u) >> 4);
      uint32_t sub = (off - 0x10u) & 0x0Fu;
      uint8_t reg = (sub < 4u) ? 0x00u : (sub < 8u ? 0x08u : (sub < 12u ? 0x10u : 0x14u));
      uint32_t cfg_w = pci_config_read32(slot, reg);
      val = rd_be32(cfg_w, sub & 3u);
      return true;
    }
    if (off >= 0x80u) {
      int slot = static_cast<int>((pci_cfg_addr_ >> 11) & 3u);
      uint8_t reg = static_cast<uint8_t>((off - 0x80u) & 0x7Cu);
      uint32_t cfg_w = pci_config_read32(slot, reg);
      val = rd_be32(cfg_w, off & 3u);
      return true;
    }
    val = 0;
    return true;
  }

  // 2. Zorro II / Zorro III AutoConfig Mapped PCI Bridge Window
  if (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x10000u) {
    uint32_t off = addr - base_addr_;
    // Prometheus / Mediator / G-REX PCI Configuration Space at base + $0000..$03FF (256 bytes per slot 0..3)
    if (off < 0x0400u) {
      int slot = static_cast<int>((off >> 8) & 3u);
      uint8_t reg = static_cast<uint8_t>(off & 0xFCu);
      uint32_t cfg_w = pci_config_read32(slot, reg);
      val = static_cast<uint8_t>((cfg_w >> ((3u - (off & 3u)) * 8u)) & 0xFFu);
      return true;
    }
    val = window_bank_;
    return true;
  }
  return false;
}

bool PciBusBoard::mem_write8(uint32_t addr, uint8_t val) {
  if (!enabled()) return false;

  if (addr >= 0x00E9F300u && addr < 0x00E9F400u) {
    uint32_t off = addr - 0x00E9F300u;
    if (off == 0x07u) { window_bank_ = val; return true; }
    if (off >= 0x08u && off < 0x0Cu) {
      int shift = static_cast<int>((3u - (off - 0x08u)) * 8u);
      pci_cfg_addr_ = (pci_cfg_addr_ & ~(0xFFu << shift)) | (static_cast<uint32_t>(val) << shift);
      return true;
    }
    return true;
  }

  if (configured_ && base_addr_ != 0 && addr >= base_addr_ && addr < base_addr_ + 0x10000u) {
    uint32_t off = addr - base_addr_;
    if (off == 0x0000u || off == 0x0020u || off == 0x0400u) {
      window_bank_ = val;
    }
    return true;
  }
  return false;
}

}  // namespace a500
