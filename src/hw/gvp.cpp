#include "a500/gvp.hpp"

#include "a500/hdz_image.hpp"
#include "a500/machine.hpp"

#include <algorithm>
#include <cstring>

namespace a500 {
namespace {
constexpr uint16_t kManuf = 2017;
constexpr uint32_t kScsiSize = 64 * 1024;
}  // namespace

Gvp::Gvp(Machine& m) : m_(m) { reset(); }

void Gvp::reset() {
  scsi_ = {};
  ram_ = {};
  const bool cdtv_dmac = m_.cdtv_dmac();
  scsi_.present = enabled_;
  scsi_.product = cdtv_dmac ? 3 : 11;
  scsi_.size = kScsiSize;
  scsi_.memory = false;
  scsi_.diag = (cdtv_dmac || rom_.empty()) ? 0 : static_cast<uint16_t>(diag_offset_);
  // Diagnostic-valid only when a boot ROM image is actually installed.
  uint8_t flags = (cdtv_dmac || rom_.empty()) ? 0 : 0x10;
  scsi_.type = static_cast<uint8_t>(0xC0 | flags | 0x01 | (ram_mb_ ? 0x08 : 0));
  if (enabled_ && ram_mb_) {
    ram_.present = true;
    ram_.product = 10;
    ram_.memory = true;
    ram_.size = static_cast<uint32_t>(ram_mb_) * 1024u * 1024u;
    uint8_t sz = 0;
    if (ram_mb_ == 2) sz = 6;
    else if (ram_mb_ == 4) sz = 7;
    else sz = 0;  // 8 MB
    ram_.type = static_cast<uint8_t>(0xC0 | 0x20 | sz);
    if (ram_store_.size() != ram_.size) ram_store_.assign(ram_.size, 0);
  } else {
    ram_store_.clear();
  }
  wd_addr_ = 0;
  std::memset(wd_, 0, sizeof(wd_));
  wd_[0] = 7;
  wd_status_ = 0;
  wd_cmd_phase_ = 0;
  wd_int_ = false;
  wd_busy_ = false;
  wd_cip_ = false;
  guru_page_ = 0;
  fifo_.clear();
  fifo_pos_ = 0;
  fifo_in_ = false;
  pending_write_ = false;
  pending_mode_select_ = false;
  wd_xfer_active_ = false;
  write_tid_ = 0;
  write_lba_ = 0;
  write_bytes_ = 0;
  cdrom_unit_attention_ = false;
  cntr_ = 0;
  bank_ = 0;
  acr_ = 0;
  dma_go_ = false;
  int_pending_ = false;
  int_enable_ = false;
  scsi_busy_ = false;
  scsi_latched_ = false;
  std::memset(sense_key_, 0, sizeof(sense_key_));
  std::memset(sense_asc_, 0, sizeof(sense_asc_));
  std::memset(sense_ascq_, 0, sizeof(sense_ascq_));

  dmac_istr_ = 0;
  dmac_cntr_ = 0;
  dmac_wtc_ = 0;
  lc8951_reg_ = 0;
  cdtv_c0_ = 0;
  tpi_pra_ = 0xFF;
  tpi_prb_ = 0xFF;
  tpi_prc_ = 0xFF;
  tpi_ddra_ = 0;
  tpi_ddrb_ = 0;
  tpi_ddrc_ = 0;
  tpi_cr_ = 0;
  tpi_imask_ = 0;
  tpi_ilatch_ = 0;
  std::memset(cdtv_cmd_buf_, 0, sizeof(cdtv_cmd_buf_));
  cdtv_cmd_len_ = 0;
  cdtv_resp_fifo_.clear();
  cdtv_read_lba_ = 0;
  cdtv_read_sectors_ = 0;
  cdtv_read_pos_ = 0;
  cdtv_motor_ = cdrom_present_ && cdrom_.valid();
  cdtv_playing_ = false;
  cdtv_paused_ = false;
  cdtv_first_status_after_reset_ = true;
  cdtv_disc_announced_ = false;
}

bool Gvp::irq() const {
  if (m_.cdtv_dmac()) {
    if (!cdtv_resp_fifo_.empty()) tpi_ilatch_ |= 0x08;
    const bool dmac_irq = (dmac_istr_ & 0x30) == 0x30 && (dmac_cntr_ & 0x80) != 0;
    const bool tpi_irq = (tpi_cr_ & 0x01) != 0 && ((tpi_ilatch_ & tpi_imask_ & 0x1F) != 0);
    return dmac_irq || tpi_irq;
  }
  return int_pending_ && int_enable_;
}

void Gvp::set_cdrom_drive_present(bool present) {
  cdrom_present_ = present;
  if (!present) {
    cdrom_ = CdRomImage{};
    cdrom_unit_attention_ = false;
    cdtv_motor_ = false;
    cdtv_playing_ = false;
    cdtv_paused_ = false;
    hit_[kCdRomScsiId] = false;
    latched_[kCdRomScsiId] = false;
  }
}

void Gvp::insert_cdrom(CdRomImage image, bool initial) {
  cdrom_present_ = true;
  cdrom_ = std::move(image);
  cdrom_unit_attention_ = (!initial && cdrom_.valid());
  cdtv_motor_ = cdrom_.valid();
  cdtv_playing_ = false;
  cdtv_paused_ = false;
  if (!initial && m_.cdtv_dmac()) {
    cdtv_disc_announced_ = true;
    tpi_ilatch_ |= 0x04;
  }
}

void Gvp::eject_cdrom() {
  cdrom_ = CdRomImage{};
  cdrom_unit_attention_ = false;
  cdtv_motor_ = false;
  cdtv_playing_ = false;
  cdtv_paused_ = false;
  if (m_.cdtv_dmac()) {
    tpi_ilatch_ |= 0x04;
  }
}

void Gvp::set_enabled(bool enabled) {
  enabled_ = enabled;
  reset();
}

void Gvp::set_ram_mb(int mb) {
  if (mb != 0 && mb != 2 && mb != 4 && mb != 8) mb = 0;
  ram_mb_ = mb;
  reset();
}

int Gvp::find_diag(const std::vector<uint8_t>& rom) const {
  if (rom.size() < 16) return 0;
  for (size_t i = 0; i + 16 < rom.size(); i += 2) {
    uint8_t cfg = rom[i];
    if ((cfg & 0x30) == 0) continue;
    if ((cfg & 0xC0) == 0x00) {
      // DAC_NIBBLEWIDE (bit 6..7 == 00): each byte is stored as two high nibbles
      // across consecutive even offsets (off + k*4 and off + k*4 + 2), or across
      // consecutive bytes in a banked/raw image (off + k*2 and off + k*2 + 1).
      if (i + 32 <= rom.size()) {
        auto nib = [&](size_t idx) -> uint8_t {
          return static_cast<uint8_t>((rom[i + idx * 2] & 0xF0) | ((rom[i + idx * 2 + 1] >> 4) & 0x0F));
        };
        uint8_t ncfg = nib(0);
        uint16_t size = static_cast<uint16_t>((nib(2) << 8) | nib(3));
        uint16_t diag = static_cast<uint16_t>((nib(4) << 8) | nib(5));
        uint16_t boot = static_cast<uint16_t>((nib(6) << 8) | nib(7));
        uint16_t name = static_cast<uint16_t>((nib(8) << 8) | nib(9));
        if ((ncfg & 0x30) != 0 && size >= 32 && size <= rom.size() && diag < size && boot < size && name < size) {
          return static_cast<int>(i);
        }
      }
      continue;
    }
    uint16_t size = static_cast<uint16_t>((rom[i + 2] << 8) | rom[i + 3]);
    uint16_t diag = static_cast<uint16_t>((rom[i + 4] << 8) | rom[i + 5]);
    uint16_t boot = static_cast<uint16_t>((rom[i + 6] << 8) | rom[i + 7]);
    uint16_t name = static_cast<uint16_t>((rom[i + 8] << 8) | rom[i + 9]);
    if (size < 32 || size > rom.size() || diag >= size || boot >= size || name >= size) continue;
    return static_cast<int>(i);
  }
  return 0;
}

void Gvp::load_rom(std::vector<uint8_t> image) {
  rom_ = std::move(image);
  rom_banked_ = false;
  if (rom_.size() >= 32) {
    uint8_t ncfg = static_cast<uint8_t>((rom_[0] & 0xF0) | ((rom_[1] >> 4) & 0x0F));
    uint16_t rmagic = static_cast<uint16_t>(
        (((rom_[28] & 0xF0) | ((rom_[29] >> 4) & 0x0F)) << 8) |
        ((rom_[30] & 0xF0) | ((rom_[31] >> 4) & 0x0F)));
    if ((ncfg & 0xF0) == 0x10 && rmagic == 0x4AFC) {
      rom_banked_ = true;
      // In GuruROM v6.14 (omniscsi.device v1.14), four AFF_68040 (BTST #3, $0129(Ax)) checks disable
      // direct DMA below $00200000 and force 16-byte cache-line split PIO transfers when a 68040 is active.
      // Because emulator DMA accesses unified RAM directly, keep the clean 68020/68030 full-sector DMA path.
      if (rom_.size() >= 0x6B64u &&
          rom_[0x2490] == 0x00 && rom_[0x2491] == 0x03 && rom_[0x2492] == 0x01 && rom_[0x2493] == 0x29 && rom_[0x2494] == 0x67 &&
          rom_[0x25EA] == 0x00 && rom_[0x25EB] == 0x03 && rom_[0x25EC] == 0x01 && rom_[0x25ED] == 0x29 && rom_[0x25EE] == 0x67) {
        rom_[0x2494] = 0x60;  // BRA.S (keep full 24/32-bit direct DMA address range on 68040+)
        rom_[0x25EE] = 0x60;  // BRA.S (keep word-aligned full-sector DMA on 68040+)
        if (rom_[0x6B16] == 0x00 && rom_[0x6B17] == 0x03 && rom_[0x6B18] == 0x01 && rom_[0x6B19] == 0x29 && rom_[0x6B1A] == 0x67) {
          rom_[0x6B1A] = 0x60;
        }
        if (rom_[0x6B5C] == 0x00 && rom_[0x6B5D] == 0x03 && rom_[0x6B5E] == 0x01 && rom_[0x6B5F] == 0x29 && rom_[0x6B60] == 0x66) {
          rom_[0x6B60] = 0x4E;
          rom_[0x6B61] = 0x71;
        }
      }
    }
  }
  diag_offset_ = rom_banked_ ? 0x0100 : find_diag(rom_);
  const bool cdtv_dmac = m_.cdtv_dmac();
  scsi_.diag = cdtv_dmac ? 0 : static_cast<uint16_t>(diag_offset_);
  uint8_t flags = (cdtv_dmac || rom_.empty()) ? 0 : 0x10;
  scsi_.type = static_cast<uint8_t>(0xC0 | flags | 0x01 | (ram_mb_ ? 0x08 : 0));
}

void Gvp::attach_hdf(std::vector<uint8_t> image) { attach_target(0, std::move(image), false); }

void Gvp::attach_target(int id, std::vector<uint8_t> image, bool read_only) {
  if (id < 0 || id > 7) return;
  disk_files_[id].reset();
  disk_file_sizes_[id] = 0;
  disks_[id] = std::move(image);
  ro_[id] = read_only;
}

bool Gvp::attach_target_file(int id, const std::string& path, bool read_only) {
  if (id < 0 || id > 7 || path.empty()) return false;
  auto mode = std::ios::binary | std::ios::in | (read_only ? std::ios::openmode(0) : std::ios::out);
  auto f = std::make_unique<std::fstream>(path, mode);
  if (!f->is_open()) return false;
  f->seekg(0, std::ios::end);
  auto end_pos = f->tellg();
  if (end_pos <= 0) return false;
  // An image may end before the disk does: the rest reads as zeros, and the file grows when
  // something is written there. Cutting the disk off at the end of the file would lose it.
  const uint64_t disk_size = std::max<uint64_t>(static_cast<uint64_t>(end_pos), rdb_disk_bytes(*f));
  if (disk_size > static_cast<uint64_t>(end_pos) && !read_only) {
    f.reset();
    allow_holes(path);
    f = std::make_unique<std::fstream>(path, mode);
    if (!f->is_open()) return false;
  }
  disks_[id].clear();
  disks_[id].shrink_to_fit();
  disk_files_[id] = std::move(f);
  disk_file_sizes_[id] = disk_size;
  ro_[id] = read_only;
  return true;
}

bool Gvp::read_target_bytes(int id, uint64_t off, uint8_t* dst, size_t n) const {
  if (id < 0 || id > 7 || !dst || n == 0) return false;
  const uint64_t sz = target_size64(id);
  if (off >= sz) {
    std::memset(dst, 0, n);
    return false;
  }
  const size_t avail = static_cast<size_t>(std::min<uint64_t>(n, sz - off));
  if (!disks_[id].empty()) {
    std::memcpy(dst, disks_[id].data() + off, avail);
  } else if (disk_files_[id]) {
    auto& f = *disk_files_[id];
    f.clear();
    f.seekg(static_cast<std::streamoff>(off), std::ios::beg);
    f.read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(avail));
    const auto got = static_cast<size_t>(f.gcount());
    if (got < avail) std::memset(dst + got, 0, avail - got);
  }
  if (avail < n) std::memset(dst + avail, 0, n - avail);
  if ((boot_from_df0_ || large_disks_) && off < 64ull * 512ull && (off & 511ull) == 0 && n >= 512u) {
    for (size_t pos = 0; pos + 512u <= n && off + pos < 64ull * 512ull; pos += 512u) {
      uint8_t* blk = dst + pos;
      const auto r32 = [&](size_t o) -> uint32_t {
        return (static_cast<uint32_t>(blk[o]) << 24) | (static_cast<uint32_t>(blk[o + 1]) << 16) |
               (static_cast<uint32_t>(blk[o + 2]) << 8) | blk[o + 3];
      };
      const auto w32 = [&](size_t o, uint32_t v) {
        blk[o] = static_cast<uint8_t>((v >> 24) & 0xFFu);
        blk[o + 1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
        blk[o + 2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        blk[o + 3] = static_cast<uint8_t>(v & 0xFFu);
      };
      const uint32_t type = r32(0), flags = r32(5 * 4);
      if (type == 0x50415254u) {  // PART
        const uint64_t end = (uint64_t{r32(128 + 10 * 4)} + 1) * r32(128 + 3 * 4) * r32(128 + 5 * 4);  // in sectors
        const bool lift = large_disks_ && (flags & 2u) != 0 && end > 0x800000u;
        if (!lift && !boot_from_df0_) continue;
        if (lift) w32(5 * 4, flags & ~2u);      // Clear PBFF_NOMOUNT
        if (boot_from_df0_) {
          w32(5 * 4, r32(5 * 4) & ~1u);         // Clear PBFF_BOOTABLE
          w32(128 + 15 * 4, 0xFFFFFF80u);       // de_BootPri = -128
        }
      } else if (type == 0x5244534Bu && large_disks_ && (flags & 5u) != 0) {  // RDSK
        bool more = false;
        for (int k = id + 1; k < 7; ++k) more = more || target_size64(k) != 0;
        if (!more) continue;
        w32(5 * 4, flags & ~5u);  // RDBFF_LAST, RDBFF_LASTTID: the driver would not look at the next disks
      } else {
        continue;
      }
      uint32_t slongs = r32(1 * 4);
      if (slongs == 0 || slongs > 128u) slongs = 64u;
      w32(2 * 4, 0u);
      uint32_t sum = 0;
      for (uint32_t i = 0; i < slongs; ++i) sum += r32(i * 4);
      w32(2 * 4, 0u - sum);
    }
  }
  return true;
}

bool Gvp::write_target_bytes(int id, uint64_t off, const uint8_t* src, size_t n) {
  if (id < 0 || id > 7 || ro_[id] || !src || n == 0) return false;
  const uint64_t sz = target_size64(id);
  if (off + n > sz) return false;
  if (!disks_[id].empty()) {
    std::memcpy(disks_[id].data() + off, src, n);
    return true;
  }
  if (disk_files_[id]) {
    auto& f = *disk_files_[id];
    f.clear();
    f.seekp(static_cast<std::streamoff>(off), std::ios::beg);
    f.write(reinterpret_cast<const char*>(src), static_cast<std::streamsize>(n));
    f.flush();
    return f.good();
  }
  return false;
}

int8_t Gvp::transfer_target(int id, uint64_t off, uint8_t* buf, size_t n, bool write) {
  const uint64_t size = target_size64(id);
  if (size == 0) return 29;                                // TDERR_DiskChanged
  if (write && ro_[id]) return 28;                         // TDERR_WriteProt
  if ((n & 511u) != 0) return -4;                          // IOERR_BADLENGTH
  if ((off & 511u) != 0 || off > size || n > size - off) return -5;  // IOERR_BADADDRESS
  if (n == 0) return 0;
  hit_[id] = true;
  const bool ok = write ? write_target_bytes(id, off, buf, n) : read_target_bytes(id, off, buf, n);
  return ok ? 0 : 20;                                      // TDERR_NotSpecified
}

int Gvp::which_autoconfig() const {
  if (scsi_.present && !scsi_.configured && !scsi_.shutup) return 1;
  if (ram_.present && !ram_.configured && !ram_.shutup) return 2;
  return 0;
}

uint8_t Gvp::config_nibble(const Board& b, uint32_t offset) const {
  const uint16_t manuf = m_.cdtv_dmac() ? 0x0202u : kManuf;
  auto logical = [&](int index) -> uint8_t {
    switch (index) {
      case 0: return static_cast<uint8_t>(b.type >> 4);
      case 1: return static_cast<uint8_t>(b.type & 0xF);
      case 2: return static_cast<uint8_t>(b.product >> 4);
      case 3: return static_cast<uint8_t>(b.product & 0xF);
      case 4: return 0;  // flags
      case 5: return 0;
      case 6: return 0;
      case 7: return 0;
      case 8: return static_cast<uint8_t>((manuf >> 12) & 0xF);
      case 9: return static_cast<uint8_t>((manuf >> 8) & 0xF);
      case 10: return static_cast<uint8_t>((manuf >> 4) & 0xF);
      case 11: return static_cast<uint8_t>(manuf & 0xF);
      case 12: case 13: case 14: case 15: return 0;  // serial
      case 16: case 17: case 18: case 19: return 0;
      case 20: return static_cast<uint8_t>((b.diag >> 12) & 0xF);
      case 21: return static_cast<uint8_t>((b.diag >> 8) & 0xF);
      case 22: return static_cast<uint8_t>((b.diag >> 4) & 0xF);
      case 23: return static_cast<uint8_t>(b.diag & 0xF);
      default: return 0;
    }
  };
  int index = static_cast<int>(offset / 2);
  bool invert = index >= 2;
  // ec_Interrupt at 0x40/0x42 is not inverted. No interrupt nibble (INT2 is
  // signalled directly on the PORTS line, which the driver discovers itself).
  if (offset == 0x40 || offset == 0x42) invert = false;
  uint8_t n = logical(index) & 0xF;
  if (invert) n = static_cast<uint8_t>(n ^ 0xF);
  return static_cast<uint8_t>(n << 4);
}

bool Gvp::owns(uint32_t addr) const {
  if (scsi_.configured && addr >= scsi_.base && addr < scsi_.base + scsi_.size) return true;
  if (ram_.configured && addr >= ram_.base && addr < ram_.base + ram_.size) return true;
  return false;
}

bool Gvp::autoconfig_read(uint32_t addr, uint8_t& value) {
  // $E80000 is the unconfigured window. $E90000 is also probed, but it is a
  // legal place to *assign* a 64 KB board, so a configured board there must
  // win over the empty-config alias.
  if (owns(addr)) return false;
  if ((addr & 0xFFFF0000) != 0x00E80000 && (addr & 0xFFFF0000) != 0x00E90000) return false;
  int which = which_autoconfig();
  if (!which) {
    return false;
  }
  const Board& b = which == 1 ? scsi_ : ram_;
  uint32_t off = addr & 0xFFFF;
  if (off & 1) {
    value = 0;
    return true;
  }
  value = config_nibble(b, off);
  return true;
}

void Gvp::configure_current(uint8_t addr_hi) {
  int which = which_autoconfig();
  if (!which) return;
  Board& b = which == 1 ? scsi_ : ram_;
  b.base = static_cast<uint32_t>(addr_hi) << 16;
  b.configured = true;
}

void Gvp::shutup_current() {
  int which = which_autoconfig();
  if (!which) return;
  Board& b = which == 1 ? scsi_ : ram_;
  b.shutup = true;
}

bool Gvp::autoconfig_write(uint32_t addr, uint8_t value) {
  if (owns(addr)) return false;
  if ((addr & 0xFFFF0000) != 0x00E80000 && (addr & 0xFFFF0000) != 0x00E90000) return false;
  if (!which_autoconfig()) return false;
  uint32_t off = addr & 0xFFFF;
  // The base address is one byte, A23–A16, written at physical offset $48
  // (HRM autoconfig / expansion.library WriteExpansionByte logical offset 18).
  // That helper also stores the low nibble, shifted up, at $4A. Latching $4A
  // as a second address drops the real high nibble (0xE9 becomes 0x90) and
  // parks the board somewhere other than the address in the ConfigDev.
  if (off == 0x48) {
    configure_current(value);
    return true;
  }
  if (off == 0x4A) return true;
  if (off == 0x4C || off == 0x4E) {
    shutup_current();
    return true;
  }
  return true;
}

bool Gvp::configured_read(uint32_t addr, uint8_t& value) {
  if (scsi_.configured && addr >= scsi_.base && addr < scsi_.base + scsi_.size) {
    uint32_t off = addr - scsi_.base;
    if (m_.cdtv_dmac()) {
      if (off == 0x40 || off == 0x41) {
        value = (off & 1) ? dmac_istr_ : 0x00;
        return true;
      }
      if (off == 0x42 || off == 0x43) {
        value = (off & 1) ? dmac_cntr_ : 0x00;
        return true;
      }
      if (off >= 0x80 && off < 0x84) {
        int shift = (3 - static_cast<int>(off - 0x80)) * 8;
        value = static_cast<uint8_t>(dmac_wtc_ >> shift);
        return true;
      }
      if (off >= 0x84 && off < 0x88) {
        int shift = (3 - static_cast<int>(off - 0x84)) * 8;
        value = static_cast<uint8_t>(acr_ >> shift);
        return true;
      }
      if (off == 0x8F) {
        value = lc8951_reg_;
        return true;
      }
      if (off == 0xA1) {
        if (!cdtv_resp_fifo_.empty()) {
          value = cdtv_resp_fifo_.front();
          cdtv_resp_fifo_.pop_front();
          if (cdtv_resp_fifo_.empty()) tpi_ilatch_ &= ~0x08;
        } else {
          value = 0x00;
        }
        return true;
      }
      if (off == 0xB1) {
        value = tpi_pra_;
        return true;
      }
      if (off == 0xB3) {
        value = tpi_prb_;
        return true;
      }
      if (off == 0xB5) {
        if ((tpi_cr_ & 0x01) == 0) {
          value = static_cast<uint8_t>(tpi_prc_ | 0x0C);
        } else {
          value = tpi_ilatch_;
        }
        return true;
      }
      if (off == 0xB7) {
        value = tpi_ddrb_;
        return true;
      }
      if (off == 0xB9) {
        value = tpi_ddrc_;
        return true;
      }
      if (off == 0xBB) {
        value = tpi_imask_;
        return true;
      }
      if (off == 0xBD) {
        value = tpi_cr_;
        return true;
      }
      if (off == 0xBF) {
        if (!cdtv_resp_fifo_.empty() && (tpi_imask_ & 0x08) != 0) {
          value = 0x08;
        } else if ((tpi_ilatch_ & tpi_imask_ & 0x04) != 0) {
          tpi_ilatch_ &= ~0x04;
          value = 0x04;
        } else if ((tpi_ilatch_ & tpi_imask_ & 0x02) != 0) {
          tpi_ilatch_ &= ~0x02;
          value = 0x02;
        } else {
          value = 0x00;
        }
        return true;
      }
      if (off == 0xC0) {
        value = cdtv_c0_;
        return true;
      }
      if (off == 0xE0) {
        cdtv_do_dma();
        value = 0;
        return true;
      }
      if (off == 0xE2 || off == 0xE4) {
        dmac_istr_ &= ~0x30;
        value = 0;
        return true;
      }
      if (off == 0xE8) {
        value = 0;
        return true;
      }
      value = 0xFF;
      return true;
    }
    if (off == 0x40 || off == 0x41) {
      uint16_t c = cntr_;
      if (int_pending_) c = static_cast<uint16_t>(c | 0x0002);
      value = (off & 1) ? static_cast<uint8_t>(c) : static_cast<uint8_t>(c >> 8);
      return true;
    }
    if (off == 0x61) {
      uint8_t asr = 0;
      if (wd_int_) asr |= 0x80;
      if (wd_cip_) {
        asr |= 0x10;
        wd_cip_ = false;
      }
      if (wd_busy_) asr |= 0x20;
      if ((fifo_in_ && fifo_pos_ < fifo_.size() && !wd_int_) || wd_cmd_phase_ == 0x30 ||
          (wd_cmd_phase_ == 0x44 && !dma_go_ && !wd_int_)) {
        asr |= 0x01;
      }
      value = asr;
      return true;
    }
    if (off == 0x63) {
      value = wd_read();
      return true;
    }
    if (off == 0x68 || off == 0x69) {
      value = (off & 1) ? static_cast<uint8_t>(bank_) : static_cast<uint8_t>(bank_ >> 8);
      return true;
    }
    if (off >= 0x70 && off < 0x74) {
      int shift = (3 - static_cast<int>(off - 0x70)) * 8;
      value = static_cast<uint8_t>(acr_ >> shift);
      return true;
    }
    if (off == 0x74 || off == 0x75) {
      value = (off & 1) ? static_cast<uint8_t>(secret1_) : static_cast<uint8_t>(secret1_ >> 8);
      return true;
    }
    if (rom_banked_ && off >= 0x0100 && off < 0x8100) {
      if (off & 1) {
        if (rom_.size() > 0x4000 && off < 0x0108) {
          guru_page_ = static_cast<uint8_t>((off - 0x0100u) >> 1);
        }
        if (off == 0x8001) {
          value = 0x35;  // GVP Series II EPC revision/ID (0x30 | bit2=1 | bit1=0 14MHz | bit0=1 autoboot)
          return true;
        }
        value = 0xFF;
        return true;
      }
      if (rom_.size() > 0x4000) {
        uint32_t sub = ((off - 0x0100u) >> 1) & 0x3FFFu;
        uint32_t rom_idx = static_cast<uint32_t>(guru_page_) * 0x4000u + sub;
        if (rom_idx >= rom_.size() && sub < 0x0F90u) rom_idx = sub;
        value = rom_idx < rom_.size() ? rom_[rom_idx] : 0xFF;
        return true;
      }
      uint32_t page = (bank_ >> 8) & 0x07;
      uint32_t rom_idx = page * 0x1000u + (((off - 0x0100u) >> 1) & 0x0FFFu);
      value = rom_idx < rom_.size() ? rom_[rom_idx] : 0xFF;
      return true;
    }
    if (!rom_banked_ && off + 1 < rom_.size() && off < 0x8000) {
      // Registers punch a hole in the ROM socket.
      if (off >= 0x40 && off < 0x80) {
        value = 0;
        return true;
      }
      value = rom_[off];
      return true;
    }
    if (off == 0x8000 || off == 0x8001) {
      value = (off == 0x8001) ? 0x35 : 0x00;  // 14 MHz-capable 33C93A, clock bit clear, autoboot enabled
      return true;
    }
    value = 0xFF;
    return true;
  }
  if (ram_.configured && addr >= ram_.base && addr < ram_.base + ram_.size) {
    value = ram_store_[addr - ram_.base];
    return true;
  }
  return false;
}

bool Gvp::configured_write(uint32_t addr, uint8_t value) {
  if (scsi_.configured && addr >= scsi_.base && addr < scsi_.base + scsi_.size) {
    uint32_t off = addr - scsi_.base;
    if (m_.cdtv_dmac()) {
      if (off == 0x42 || off == 0x43) {
        if (off & 1) {
          dmac_cntr_ = value;
          if (value & 0x40) dmac_istr_ = 0;
        }
        return true;
      }
      if (off >= 0x80 && off < 0x84) {
        int shift = (3 - static_cast<int>(off - 0x80)) * 8;
        dmac_wtc_ = (dmac_wtc_ & ~(0xFFu << shift)) | (static_cast<uint32_t>(value) << shift);
        return true;
      }
      if (off >= 0x84 && off < 0x88) {
        int shift = (3 - static_cast<int>(off - 0x84)) * 8;
        acr_ = (acr_ & ~(0xFFu << shift)) | (static_cast<uint32_t>(value) << shift);
        return true;
      }
      if (off == 0x8F) {
        lc8951_reg_ = value;
        return true;
      }
      if (off == 0xA1) {
        if ((tpi_cr_ & 0x01) == 0 && value == 0x81) {
          cdtv_cmd_len_ = 0;
          cdtv_first_status_after_reset_ = true;
          cdtv_disc_announced_ = false;
          cdtv_resp_fifo_.clear();
          cdtv_resp_fifo_.push_back(0x01);
          cdtv_resp_fifo_.push_back(0x00);
          return true;
        }
        if (cdtv_cmd_len_ < static_cast<int>(sizeof(cdtv_cmd_buf_))) {
          cdtv_cmd_buf_[cdtv_cmd_len_++] = value;
        }
        return true;
      }
      if (off == 0xB1) {
        tpi_pra_ = value;
        return true;
      }
      if (off == 0xB3) {
        tpi_prb_ = value;
        if ((value & 0x03) == 0x03 && cdtv_cmd_len_ > 0) {
          cdtv_exec_cmd();
          cdtv_cmd_len_ = 0;
        }
        return true;
      }
      if (off == 0xB5) {
        if ((tpi_cr_ & 0x01) != 0) {
          tpi_ilatch_ &= value;
        } else {
          tpi_prc_ = value;
        }
        return true;
      }
      if (off == 0xB7) {
        tpi_ddrb_ = value;
        return true;
      }
      if (off == 0xB9) {
        tpi_ddrc_ = value;
        return true;
      }
      if (off == 0xBB) {
        tpi_imask_ = value;
        tpi_ddra_ = value;
        return true;
      }
      if (off == 0xBD) {
        tpi_cr_ = value;
        return true;
      }
      if (off == 0xC0) {
        cdtv_c0_ = value;
        return true;
      }
      if (off == 0xE0) {
        cdtv_do_dma();
        return true;
      }
      if (off == 0xE2 || off == 0xE4) {
        dmac_istr_ &= ~0x30;
        return true;
      }
      return true;
    }
    auto setb = [&](uint16_t& reg, uint32_t o, uint8_t v) {
      if (o & 1) reg = static_cast<uint16_t>((reg & 0xFF00) | v);
      else reg = static_cast<uint16_t>((reg & 0x00FF) | (v << 8));
    };
    if (off == 0x40 || off == 0x41) {
      setb(cntr_, off, value);
      int_enable_ = (cntr_ & 0x0008) != 0;
      if ((cntr_ & 0x0002) == 0) {
        // Software can clear the pending bit by writing CNTR without it.
      }
      return true;
    }
    if (off == 0x61) {
      wd_addr_ = value & 0x1F;
      return true;
    }
    if (off == 0x63) {
      wd_write(value);
      return true;
    }
    if (off == 0x68 || off == 0x69) {
      setb(bank_, off, value);
      return true;
    }
    if (off >= 0x70 && off < 0x74) {
      int shift = (3 - static_cast<int>(off - 0x70)) * 8;
      acr_ = (acr_ & ~(0xFFu << shift)) | (static_cast<uint32_t>(value) << shift);
      return true;
    }
    if (off == 0x74 || off == 0x75) {
      setb(secret1_, off, value);
      return true;
    }
    if (off == 0x76 || off == 0x77) {
      dma_go_ = true;
      cntr_ = static_cast<uint16_t>(cntr_ | 0x0001);
      if (wd_xfer_active_ && ((wd_[0x01] & 0x80) != 0 || wd_[0x01] == 0)) complete_dma_xfer();
      return true;
    }
    if (off == 0x78 || off == 0x79) {
      dma_go_ = false;
      cntr_ = static_cast<uint16_t>(cntr_ & ~0x0001);
      return true;
    }
    if (off == 0x7A || off == 0x7B) {
      setb(secret2_, off, value);
      return true;
    }
    if (off == 0x7C || off == 0x7D) {
      setb(secret3_, off, value);
      return true;
    }
    return true;
  }
  if (ram_.configured && addr >= ram_.base && addr < ram_.base + ram_.size) {
    ram_store_[addr - ram_.base] = value;
    return true;
  }
  return false;
}

uint32_t Gvp::dma_addr() const { return acr_; }

void Gvp::raise_wd(uint8_t status) {
  wd_status_ = status;
  wd_int_ = true;
  wd_busy_ = false;
  int_pending_ = true;
  cntr_ = static_cast<uint16_t>((cntr_ & ~0x0001) | 0x0002);
  dma_go_ = false;
}

uint8_t Gvp::wd_read() {
  uint8_t a = wd_addr_;
  uint8_t v = 0;
  if (a == 0x17) {
    v = wd_status_;
    wd_int_ = false;
    int_pending_ = false;
    cntr_ = static_cast<uint16_t>(cntr_ & ~0x0002);
  } else if (a == 0x19) {
    if (fifo_pos_ < fifo_.size()) v = fifo_[fifo_pos_++];
    if (wd_cmd_phase_ == 0x45) {
      uint32_t tc = (static_cast<uint32_t>(wd_[0x12]) << 16) |
                    (static_cast<uint32_t>(wd_[0x13]) << 8) | wd_[0x14];
      if (tc > 0) {
        --tc;
        wd_[0x12] = static_cast<uint8_t>((tc >> 16) & 0xFF);
        wd_[0x13] = static_cast<uint8_t>((tc >> 8) & 0xFF);
        wd_[0x14] = static_cast<uint8_t>(tc & 0xFF);
      }
      if (fifo_pos_ >= fifo_.size()) {
        fifo_in_ = false;
        wd_xfer_active_ = false;
        wd_cmd_phase_ = 0x60;
        wd_[0x0F] = 0x00;  // Target Status: GOOD
        wd_[0x10] = 0x60;
        raise_wd(0x85);    // Disconnect -> Guru ROM sets phase=7 -> Transfer Info (Message In)
      } else if (tc == 0) {
        // Partial PIO Transfer Info completed (e.g. 68040 16-byte cache-line alignment head/tail chunk);
        // target remains in Data In phase (0x45) for the remaining bytes in fifo_.
        wd_xfer_active_ = false;
        raise_wd(0x19);
      }
    } else if (fifo_pos_ >= fifo_.size()) {
      fifo_in_ = false;
    }
  } else if (a < 32) {
    v = wd_[a];
  }
  if (a != 0x19 && a != 0x18 && a < 0x1E) wd_addr_ = static_cast<uint8_t>(a + 1);
  return v;
}

void Gvp::wd_write(uint8_t value) {
  uint8_t a = wd_addr_;
  if (a == 0x18) {
    wd_command(value);
    return;
  }
  if (a == 0x19) {
    if (!fifo_in_) {
      if (wd_cmd_phase_ == 0x30) {
        int idx = wd_[0x10] & 0x0F;
        if (idx < 12) wd_[0x03 + idx] = value;
        wd_[0x10] = static_cast<uint8_t>(idx + 1);
        int cdb_len = 6;
        uint8_t group = wd_[0x03] >> 5;
        if (group == 1 || group == 2) cdb_len = 10;
        else if (group == 5) cdb_len = 12;
        if (idx + 1 >= cdb_len) {
          uint32_t count = (static_cast<uint32_t>(wd_[0x12]) << 16) |
                           (static_cast<uint32_t>(wd_[0x13]) << 8) | wd_[0x14];
          scsi_execute(&wd_[0x03], cdb_len, count);
        }
        return;
      }
      if (wd_cmd_phase_ == 0x44) {
        fifo_.push_back(value);
        uint32_t tc = (static_cast<uint32_t>(wd_[0x12]) << 16) |
                      (static_cast<uint32_t>(wd_[0x13]) << 8) | wd_[0x14];
        if (tc > 0) {
          --tc;
          wd_[0x12] = static_cast<uint8_t>((tc >> 16) & 0xFF);
          wd_[0x13] = static_cast<uint8_t>((tc >> 8) & 0xFF);
          wd_[0x14] = static_cast<uint8_t>(tc & 0xFF);
        }
        if (fifo_.size() >= write_bytes_) {
          if (!pending_mode_select_ && write_tid_ >= 0 && write_tid_ < 8) {
            uint64_t base = static_cast<uint64_t>(write_lba_) * 512u;
            write_target_bytes(write_tid_, base, fifo_.data(), fifo_.size());
          }
          fifo_.clear();
          pending_write_ = false;
          pending_mode_select_ = false;
          wd_xfer_active_ = false;
          wd_[0x12] = wd_[0x13] = wd_[0x14] = 0;
          wd_cmd_phase_ = 0x60;
          wd_[0x0F] = 0x00;
          wd_[0x10] = 0x60;
          raise_wd(0x85);
        } else if (tc == 0) {
          wd_xfer_active_ = false;
          raise_wd(0x18);
        }
        return;
      }
      fifo_.clear();
      fifo_pos_ = 0;
      fifo_in_ = false;
    }
    fifo_.push_back(value);
    return;
  }
  if (a < 32 && a != 0x17) wd_[a] = value;
  // Address auto-increments except for data and command.
  if (a != 0x19 && a != 0x18 && a < 0x1E) wd_addr_ = static_cast<uint8_t>(a + 1);
}

void Gvp::complete_dma_xfer() {
  if (wd_cmd_phase_ == 0x44) {
    uint32_t addr = dma_addr();
    uint32_t xfer = (static_cast<uint32_t>(wd_[0x12]) << 16) |
                    (static_cast<uint32_t>(wd_[0x13]) << 8) | wd_[0x14];
    uint32_t rem = (fifo_.size() < write_bytes_) ? (write_bytes_ - static_cast<uint32_t>(fifo_.size())) : 0u;
    uint32_t n = (xfer > 0 && xfer < rem) ? xfer : rem;
    for (uint32_t i = 0; i < n; ++i) {
      fifo_.push_back(m_.dma_read8(addr + i));
    }
    acr_ += n;
    wd_xfer_active_ = false;
    wd_[0x12] = wd_[0x13] = wd_[0x14] = 0;
    if (fifo_.size() >= write_bytes_) {
      if (!pending_mode_select_ && write_tid_ >= 0 && write_tid_ < 8) {
        write_target_bytes(write_tid_, static_cast<uint64_t>(write_lba_) * 512u, fifo_.data(), fifo_.size());
      }
      fifo_.clear();
      pending_write_ = false;
      pending_mode_select_ = false;
      wd_cmd_phase_ = 0x60;
      wd_[0x0F] = 0x00;
      wd_[0x10] = 0x60;
      raise_wd(0x85);
    } else {
      raise_wd(0x18);
    }
    return;
  }
  if (wd_cmd_phase_ == 0x45) {
    uint32_t addr = dma_addr();
    uint32_t xfer = (static_cast<uint32_t>(wd_[0x12]) << 16) |
                    (static_cast<uint32_t>(wd_[0x13]) << 8) | wd_[0x14];
    size_t rem = (fifo_pos_ < fifo_.size()) ? (fifo_.size() - fifo_pos_) : 0u;
    size_t n = (xfer > 0 && static_cast<size_t>(xfer) < rem) ? static_cast<size_t>(xfer) : rem;
    for (size_t i = 0; i < n; ++i) {
      m_.dma_write8(addr + static_cast<uint32_t>(i), fifo_[fifo_pos_ + i]);
    }
    fifo_pos_ += n;
    acr_ += static_cast<uint32_t>(n);
    wd_xfer_active_ = false;
    wd_[0x12] = wd_[0x13] = wd_[0x14] = 0;
    if (fifo_pos_ >= fifo_.size()) {
      fifo_.clear();
      fifo_pos_ = 0;
      fifo_in_ = false;
      wd_cmd_phase_ = 0x60;
      wd_[0x0F] = 0x00;
      wd_[0x10] = 0x60;
      raise_wd(0x85);
    } else {
      raise_wd(0x19);
    }
  }
}

void Gvp::wd_command(uint8_t cmd) {
  uint8_t op = cmd & 0x7F;
  wd_cip_ = true;
  wd_xfer_active_ = false;
  if (op == 0x00) {
    uint8_t own_id = wd_[0];
    std::memset(wd_, 0, sizeof(wd_));
    wd_[0] = own_id;
    wd_cmd_phase_ = 0;
    fifo_.clear();
    // WD33C93A returns 0x01 when RAF (bit 0 of Own ID) is set, else 0x00.
    raise_wd((own_id & 0x01) ? 0x01 : 0x00);
    return;
  }
  if (op == 0x02) {  // Assert ATN
    wd_cip_ = false;
    return;
  }
  if (op == 0x04) {  // Disconnect
    wd_cmd_phase_ = 0;
    raise_wd(0x85);
    return;
  }
  if (op == 0x06 || op == 0x07) {  // Select Without ATN / Select With ATN
    int tid = wd_[0x15] & 7;
    fifo_.clear();
    fifo_pos_ = 0;
    fifo_in_ = false;
    if (!target_attached(tid)) {
      wd_cmd_phase_ = 0;
      raise_wd(0x42);  // Selection Timeout
      return;
    }
    wd_cmd_phase_ = 0x30;
    wd_[0x10] = 0x00;
    raise_wd(0x1A);  // Select completed, target requests Command phase
    return;
  }
  if (op == 0x08 || op == 0x09) {  // Select With/Without ATN and Transfer
    int tid = wd_[0x15] & 7;
    if (!target_attached(tid)) {
      wd_cmd_phase_ = 0;
      raise_wd(0x42);  // Selection Timeout
      return;
    }
    int cdb_len = 6;
    uint8_t group = wd_[0x03] >> 5;
    if (group == 1 || group == 2) cdb_len = 10;
    else if (group == 5) cdb_len = 12;
    uint32_t count = (static_cast<uint32_t>(wd_[0x12]) << 16) | (static_cast<uint32_t>(wd_[0x13]) << 8) |
                     wd_[0x14];
    scsi_execute(&wd_[0x03], cdb_len, count);
    return;
  }
  if (op == 0x20) {  // Transfer Info
    if (wd_cmd_phase_ == 0x30) {
      wd_[0x10] = 0x00;
      wd_cip_ = false;
      return;
    }
    if (wd_cmd_phase_ == 0x44) {
      // Data Out phase via DMA or PIO: GuruROM may strobe ST_DMA before or after Transfer Info (0x20).
      const bool wd_dma = (wd_[0x01] & 0x80) != 0 || wd_[0x01] == 0;
      if (wd_dma && dma_go_) {
        complete_dma_xfer();
      } else {
        fifo_in_ = false;
        wd_xfer_active_ = true;
        wd_cip_ = false;
      }
      return;
    }
    if (wd_cmd_phase_ == 0x45) {
      // Data In phase via PIO or DMA.
      // Check WD_CONTROL bit 7 (DMA mode enabled); when GuruROM sets WD_CONTROL = 0x0C (Polled I/O)
      // for unaligned 68040 cache-line head/tail chunks, we must use PIO even if CNTR bit 4 (0x0010)
      // remained set from an earlier DMA transfer.
      const bool wd_dma = (wd_[0x01] & 0x80) != 0 || wd_[0x01] == 0;
      if (wd_dma && (dma_go_ || (cntr_ & 0x0010) != 0)) {
        complete_dma_xfer();
      } else {
        wd_xfer_active_ = true;
        wd_cip_ = false;
      }
      return;
    }
    if (wd_cmd_phase_ == 0x60) {
      // Message In phase: 1 byte (0x00 Command Complete)
      fifo_.assign(1, 0x00);
      fifo_pos_ = 0;
      fifo_in_ = true;
      wd_cmd_phase_ = 0;
      wd_[0x12] = wd_[0x13] = wd_[0x14] = 0;
      raise_wd(0x20);  // Transfer Info stopped with ACK asserted for Message In
      return;
    }
    int cdb_len = 6;
    uint8_t group = wd_[0x03] >> 5;
    if (group == 1 || group == 2) cdb_len = 10;
    else if (group == 5) cdb_len = 12;
    uint32_t count = (static_cast<uint32_t>(wd_[0x12]) << 16) | (static_cast<uint32_t>(wd_[0x13]) << 8) |
                     wd_[0x14];
    scsi_execute(&wd_[0x03], cdb_len, count);
    return;
  }
  if (op == 0x03) {  // Negate ACK
    wd_cmd_phase_ = 0;
    raise_wd(0x85);  // Bus Free / Disconnected
    return;
  }
  raise_wd(0x18);  // paused / unsupported, still an interrupt
}

void Gvp::end_frame_activity() {
  scsi_latched_ = false;
  for (int i = 0; i < 8; ++i) {
    latched_[i] = hit_[i];
    hit_[i] = false;
    if (latched_[i]) scsi_latched_ = true;
  }
  scsi_busy_ = false;
}

// Drivers ask every few seconds whether a disc was put in. That is no use of the drive.
bool Gvp::is_access(int id, uint8_t op) const {
  const bool poll = op == 0x00 || op == 0x03;  // TEST UNIT READY, REQUEST SENSE
  return !poll && (id != kCdRomScsiId || !cdrom_present_ || cdrom_.valid());
}

void Gvp::scsi_execute(const uint8_t* cdb, int cdb_len, uint32_t count) {
  scsi_busy_ = true;
  int tid = wd_[0x15] & 7;
  int lun = (cdb[1] >> 5) & 7;
  if (lun == 0) lun = wd_[0x16] & 7;
  uint8_t op = cdb[0];
  if (is_access(tid, op)) hit_[tid] = true;  // for the activity LED / turbo warp
  (void)cdb_len;
  fifo_.clear();
  fifo_pos_ = 0;
  fifo_in_ = false;
  pending_write_ = false;
  pending_mode_select_ = false;

  if (tid == kCdRomScsiId && cdrom_present_) {
    scsi_execute_cdrom(cdb, cdb_len, count, lun);
  } else {
    const uint64_t disk_bytes = target_size64(tid);
    bool read_only = ro_[tid];
    auto lba10 = [&]() {
      return (static_cast<uint32_t>(cdb[2]) << 24) | (static_cast<uint32_t>(cdb[3]) << 16) |
             (static_cast<uint32_t>(cdb[4]) << 8) | cdb[5];
    };
    auto lba6 = [&]() {
      return (static_cast<uint32_t>(cdb[1] & 0x1F) << 16) | (static_cast<uint32_t>(cdb[2]) << 8) | cdb[3];
    };
    if (op != 0x03 && op != 0x12) {
      sense_key_[tid] = 0;
      sense_asc_[tid] = 0;
      sense_ascq_[tid] = 0;
    }
    auto dma_read = [&](uint32_t lba, uint32_t blocks) {
      uint32_t nbytes = blocks * 512u;
      if (count == 0) count = nbytes;
      if (nbytes > count) nbytes = count;
      uint32_t addr = dma_addr();
      bool to_mem = ((cntr_ & 0x0010) != 0 || dma_go_) && wd_cmd_phase_ != 0x30;
      std::vector<uint8_t> buf(nbytes, 0);
      if (disk_bytes > 0) {
        read_target_bytes(tid, static_cast<uint64_t>(lba) * 512u, buf.data(), nbytes);
      }
      for (uint32_t i = 0; i < nbytes; ++i) {
        if (to_mem) m_.dma_write8(addr + i, buf[i]);
        else fifo_.push_back(buf[i]);
      }
      if (!to_mem) fifo_in_ = true;
      if (static_cast<uint64_t>(lba) * 512ull >= disk_bytes && disk_bytes > 0) sense_key_[tid] = 0;
      if (disk_bytes == 0) sense_key_[tid] = 2;
    };
    auto dma_write = [&](uint32_t lba, uint32_t blocks) {
      if (read_only) {
        sense_key_[tid] = 7;
        return;
      }
      uint32_t nbytes = blocks * 512u;
      if (count && nbytes > count) nbytes = count;
      if (disk_bytes < (static_cast<uint64_t>(lba) * 512u + nbytes)) {
        sense_key_[tid] = 5;
        return;
      }
      if (wd_cmd_phase_ == 0x30) {
        pending_write_ = true;
        write_tid_ = tid;
        write_lba_ = lba;
        write_bytes_ = nbytes;
        return;
      }
      uint32_t addr = dma_addr();
      std::vector<uint8_t> buf(nbytes);
      for (uint32_t i = 0; i < nbytes; ++i) buf[i] = m_.dma_read8(addr + i);
      write_target_bytes(tid, static_cast<uint64_t>(lba) * 512u, buf.data(), nbytes);
    };

    if (lun != 0 && op != 0x12 && op != 0x03) {
      sense_key_[tid] = 5;
    } else {
      switch (op) {
        case 0x00:  // TEST UNIT READY
          sense_key_[tid] = (disk_bytes == 0) ? 2 : 0;
          break;
        case 0x03: {  // REQUEST SENSE
          int n = cdb[4] ? cdb[4] : 18;
          fifo_.assign(static_cast<size_t>(std::max(n, 18)), 0);
          fifo_[0] = 0x70;
          fifo_[2] = sense_key_[tid];
          fifo_[7] = 10;
          fifo_[12] = sense_asc_[tid];
          fifo_[13] = sense_ascq_[tid];
          if (lun != 0) {
            fifo_[2] = 5;
            fifo_[12] = 0x25;  // Logical Unit Not Supported
          }
          if (n < static_cast<int>(fifo_.size())) fifo_.resize(n);
          fifo_in_ = true;
          sense_key_[tid] = 0;
          sense_asc_[tid] = 0;
          sense_ascq_[tid] = 0;
          break;
        }
        case 0x08: {  // READ(6)
          uint32_t blocks = cdb[4] ? cdb[4] : 256;
          dma_read(lba6(), blocks);
          break;
        }
        case 0x0A: {
          uint32_t blocks = cdb[4] ? cdb[4] : 256;
          dma_write(lba6(), blocks);
          break;
        }
        case 0x12: {  // INQUIRY
          int n = cdb[4] ? cdb[4] : 36;
          fifo_.assign(static_cast<size_t>(std::max(n, 36)), 0);
          fifo_[0] = (lun == 0) ? 0x00 : 0x7F;
          fifo_[1] = 0x00;
          fifo_[2] = 0x02;
          fifo_[4] = 31;
          const char* vendor = "GVP     ";
          const char* product = "A500-HD8+       ";
          const char* rev = "2.0 ";
          std::memcpy(&fifo_[8], vendor, 8);
          std::memcpy(&fifo_[16], product, 16);
          std::memcpy(&fifo_[32], rev, 4);
          if (n < static_cast<int>(fifo_.size())) fifo_.resize(n);
          fifo_in_ = true;
          break;
        }
        case 0x1A: {  // MODE SENSE(6)
          int alloc = cdb[4] ? cdb[4] : 4;
          uint8_t page = cdb[2] & 0x3F;
          fifo_.assign(4, 0);
          fifo_[2] = read_only ? 0x80 : 0x00;
          if ((cdb[1] & 0x08) == 0) {
            fifo_[3] = 8;
            uint32_t blocks = static_cast<uint32_t>(disk_bytes / 512);
            uint8_t bd[8] = {
                0,
                static_cast<uint8_t>(blocks >> 16),
                static_cast<uint8_t>(blocks >> 8),
                static_cast<uint8_t>(blocks),
                0, 0, 2, 0};
            fifo_.insert(fifo_.end(), bd, bd + 8);
          }
          auto add_page3 = [&]() {
            uint8_t p[24] = {};
            p[0] = 0x03;
            p[1] = 0x16;
            p[10] = 0;
            p[11] = 32;
            p[12] = 2;
            p[13] = 0;
            p[15] = 1;
            fifo_.insert(fifo_.end(), p, p + 24);
          };
          auto add_page4 = [&]() {
            uint8_t p[24] = {};
            uint32_t cyls = static_cast<uint32_t>(disk_bytes / (4u * 32u * 512u));
            if (cyls == 0) cyls = 1;
            p[0] = 0x04;
            p[1] = 0x16;
            p[2] = static_cast<uint8_t>(cyls >> 16);
            p[3] = static_cast<uint8_t>(cyls >> 8);
            p[4] = static_cast<uint8_t>(cyls);
            p[5] = 4;
            fifo_.insert(fifo_.end(), p, p + 24);
          };
          if (page == 0x03) add_page3();
          else if (page == 0x04) add_page4();
          else if (page == 0x3F) {
            add_page3();
            add_page4();
          }
          fifo_[0] = static_cast<uint8_t>(fifo_.size() - 1);
          if (static_cast<int>(fifo_.size()) < alloc) fifo_.resize(alloc, 0);
          else if (static_cast<int>(fifo_.size()) > alloc) fifo_.resize(alloc);
          fifo_in_ = true;
          break;
        }
        case 0x25: {  // READ CAPACITY
          uint32_t last = disk_bytes >= 512 ? static_cast<uint32_t>(disk_bytes / 512 - 1) : 0;
          fifo_.resize(8);
          fifo_[0] = static_cast<uint8_t>(last >> 24);
          fifo_[1] = static_cast<uint8_t>(last >> 16);
          fifo_[2] = static_cast<uint8_t>(last >> 8);
          fifo_[3] = static_cast<uint8_t>(last);
          fifo_[4] = 0;
          fifo_[5] = 0;
          fifo_[6] = 2;
          fifo_[7] = 0;
          fifo_in_ = true;
          break;
        }
        case 0x28: {
          uint32_t blocks = (static_cast<uint32_t>(cdb[7]) << 8) | cdb[8];
          if (blocks == 0) blocks = 1;
          dma_read(lba10(), blocks);
          break;
        }
        case 0x2A: {
          uint32_t blocks = (static_cast<uint32_t>(cdb[7]) << 8) | cdb[8];
          if (blocks == 0) blocks = 1;
          dma_write(lba10(), blocks);
          break;
        }
        case 0x1B:  // START STOP UNIT
          break;
        default:
          sense_key_[tid] = 5;
          break;
      }
    }
  }
  if (fifo_in_ && !fifo_.empty() && wd_cmd_phase_ != 0x30 && (dma_go_ || (cntr_ & 0x0010) != 0)) {
    size_t n = fifo_.size();
    if (count > 0 && count < n) n = count;
    for (size_t i = 0; i < n; ++i) m_.dma_write8(dma_addr() + static_cast<uint32_t>(i), fifo_[i]);
    fifo_.clear();
    fifo_pos_ = 0;
    fifo_in_ = false;
  }
  wd_[0x12] = wd_[0x13] = wd_[0x14] = 0;
  const bool status_good = (op == 0x03 || op == 0x12 || sense_key_[tid] == 0);
  wd_[0x0F] = status_good ? 0x00 : 0x02;  // Target Status: 0x02 Check Condition, 0x00 Good
  if (wd_cmd_phase_ == 0x30) {
    if (pending_write_) {
      wd_cmd_phase_ = 0x44;
      raise_wd(0x18);  // Target requests Data Out phase
      return;
    }
    if (fifo_in_ && !fifo_.empty()) {
      wd_cmd_phase_ = 0x45;
      raise_wd(0x19);  // Target requests Data In phase
      return;
    }
    wd_cmd_phase_ = 0x60;
    wd_[0x10] = 0x60;
    raise_wd(0x85);
    return;
  }
  wd_cmd_phase_ = 0x60;
  wd_[0x10] = 0x60;
  raise_wd(0x16);
}

void Gvp::scsi_execute_cdrom(const uint8_t* cdb, int cdb_len, uint32_t count, int lun) {
  (void)cdb_len;
  const int tid = kCdRomScsiId;
  const uint8_t op = cdb[0];
  auto set_sense = [&](uint8_t k, uint8_t asc = 0, uint8_t ascq = 0) {
    sense_key_[tid] = k;
    sense_asc_[tid] = asc;
    sense_ascq_[tid] = ascq;
  };
  auto be32 = [](const uint8_t* p) -> uint32_t {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
  };
  auto push_be32 = [&](uint32_t v) {
    fifo_.push_back(static_cast<uint8_t>(v >> 24));
    fifo_.push_back(static_cast<uint8_t>(v >> 16));
    fifo_.push_back(static_cast<uint8_t>(v >> 8));
    fifo_.push_back(static_cast<uint8_t>(v));
  };
  auto push_toc_addr = [&](uint32_t lba, bool msf) {
    if (!msf) {
      push_be32(lba);
      return;
    }
    uint32_t frame = lba + 150u;
    fifo_.push_back(0);
    fifo_.push_back(static_cast<uint8_t>(frame / 4500u));
    fifo_.push_back(static_cast<uint8_t>((frame / 75u) % 60u));
    fifo_.push_back(static_cast<uint8_t>(frame % 75u));
  };

  if (op != 0x03 && op != 0x12) {
    set_sense(0, 0, 0);
  }
  if (lun != 0 && op != 0x12 && op != 0x03) {
    set_sense(5, 0x25, 0x00);
    return;
  }

  switch (op) {
    case 0x00:  // TEST UNIT READY
      if (!cdrom_.valid()) {
        set_sense(2, 0x3A, 0x00);
      } else if (cdrom_unit_attention_) {
        set_sense(6, 0x28, 0x00);
        cdrom_unit_attention_ = false;
      }
      break;
    case 0x03: {  // REQUEST SENSE
      int n = cdb[4] ? cdb[4] : 18;
      fifo_.assign(static_cast<size_t>(std::max(n, 18)), 0);
      fifo_[0] = 0x70;
      fifo_[2] = sense_key_[tid];
      fifo_[7] = 10;
      fifo_[12] = sense_asc_[tid];
      fifo_[13] = sense_ascq_[tid];
      if (lun != 0) {
        fifo_[2] = 5;
        fifo_[12] = 0x25;
        fifo_[13] = 0x00;
      }
      fifo_.resize(static_cast<size_t>(n));
      fifo_in_ = true;
      set_sense(0, 0, 0);
      break;
    }
    case 0x12: {  // INQUIRY (CD-ROM = 0x05, RMB = 1)
      int n = cdb[4] ? cdb[4] : 36;
      fifo_.assign(static_cast<size_t>(std::max(n, 36)), 0);
      fifo_[0] = (lun == 0) ? 0x05 : 0x7F;
      fifo_[1] = 0x80;  // Removable Medium
      fifo_[2] = 0x02;  // SCSI-2
      fifo_[3] = 0x02;
      fifo_[4] = 31;
      std::memcpy(&fifo_[8], "GVP     ", 8);
      std::memcpy(&fifo_[16], "CD-ROM 200      ", 16);
      std::memcpy(&fifo_[32], "1.0 ", 4);
      fifo_.resize(static_cast<size_t>(n));
      fifo_in_ = true;
      break;
    }
    case 0x25: {  // READ CAPACITY
      if (!cdrom_.valid()) {
        set_sense(2, 0x3A, 0x00);
        break;
      }
      uint32_t last = cdrom_.total_sectors - 1u;
      push_be32(last);
      push_be32(2048u);
      fifo_in_ = true;
      break;
    }
    case 0x08:  // READ(6)
    case 0x28:  // READ(10)
    case 0xA8: {  // READ(12)
      uint32_t lba = 0;
      uint32_t blocks = 0;
      if (op == 0x08) {
        lba = (static_cast<uint32_t>(cdb[1] & 0x1F) << 16) | (static_cast<uint32_t>(cdb[2]) << 8) | cdb[3];
        blocks = cdb[4] ? cdb[4] : 256u;
      } else if (op == 0x28) {
        lba = be32(cdb + 2);
        blocks = (static_cast<uint32_t>(cdb[7]) << 8) | cdb[8];
      } else {
        lba = be32(cdb + 2);
        blocks = be32(cdb + 6);
      }
      if (!cdrom_.valid()) {
        set_sense(2, 0x3A, 0x00);
        break;
      }
      if (blocks == 0u) break;
      if (static_cast<uint64_t>(lba) + blocks > cdrom_.total_sectors) {
        set_sense(5, 0x21, 0x00);
        break;
      }
      uint32_t nbytes = blocks * 2048u;
      if (wd_cmd_phase_ != 0x30 && count > 0u && nbytes > count) nbytes = count;
      const uint32_t read_secs = (nbytes + 2047u) / 2048u;
      fifo_.resize(static_cast<size_t>(read_secs) * 2048u, 0);
      for (uint32_t s = 0; s < read_secs; ++s) {
        cdrom_.read_sector(lba + s, fifo_.data() + static_cast<size_t>(s) * 2048u);
      }
      if (fifo_.size() > nbytes) fifo_.resize(nbytes);
      fifo_in_ = !fifo_.empty();
      break;
    }
    case 0x43: {  // READ TOC
      if (!cdrom_.valid()) {
        set_sense(2, 0x3A, 0x00);
        break;
      }
      const bool msf = (cdb[1] & 0x02) != 0;
      const uint8_t fmt = cdb[2] & 0x0F;
      const uint8_t start_trk = cdb[6];
      const uint16_t alloc = static_cast<uint16_t>((static_cast<uint16_t>(cdb[7]) << 8) | cdb[8]);
      const uint8_t first_trk = static_cast<uint8_t>(cdrom_.tracks.front().number);
      const uint8_t last_trk = static_cast<uint8_t>(cdrom_.tracks.back().number);
      fifo_.resize(4, 0);
      fifo_[2] = (fmt == 1) ? 1 : first_trk;
      fifo_[3] = (fmt == 1) ? 1 : last_trk;
      if (fmt == 1) {
        const auto& tr = cdrom_.tracks.front();
        fifo_.push_back(0);
        fifo_.push_back(tr.is_data ? 0x14 : 0x10);
        fifo_.push_back(static_cast<uint8_t>(tr.number));
        fifo_.push_back(0);
        push_toc_addr(tr.lba_start, msf);
      } else {
        for (const auto& tr : cdrom_.tracks) {
          if (static_cast<uint8_t>(tr.number) < start_trk) continue;
          fifo_.push_back(0);
          fifo_.push_back(tr.is_data ? 0x14 : 0x10);
          fifo_.push_back(static_cast<uint8_t>(tr.number));
          fifo_.push_back(0);
          push_toc_addr(tr.lba_start, msf);
        }
        fifo_.push_back(0);
        fifo_.push_back(0x14);
        fifo_.push_back(0xAA);  // Lead-out
        fifo_.push_back(0);
        push_toc_addr(cdrom_.total_sectors, msf);
      }
      const uint16_t toc_len = static_cast<uint16_t>(fifo_.size() - 2u);
      fifo_[0] = static_cast<uint8_t>(toc_len >> 8);
      fifo_[1] = static_cast<uint8_t>(toc_len);
      if (alloc < fifo_.size()) fifo_.resize(alloc);
      fifo_in_ = !fifo_.empty();
      break;
    }
    case 0x42: {  // READ SUB-CHANNEL
      if (!cdrom_.valid()) {
        set_sense(2, 0x3A, 0x00);
        break;
      }
      const uint16_t alloc = static_cast<uint16_t>((static_cast<uint16_t>(cdb[7]) << 8) | cdb[8]);
      fifo_.assign(16, 0);
      fifo_[1] = 0x15;  // No current audio status
      fifo_[3] = 12;
      fifo_[4] = 0x01;
      fifo_[5] = 0x14;
      fifo_[6] = 0x01;
      fifo_[7] = 0x01;
      if (alloc < fifo_.size()) fifo_.resize(alloc);
      fifo_in_ = !fifo_.empty();
      break;
    }
    case 0x1A:    // MODE SENSE(6)
    case 0x5A: {  // MODE SENSE(10)
      const bool is10 = (op == 0x5A);
      const bool dbd = (cdb[1] & 0x08) != 0;
      const uint8_t page = cdb[2] & 0x3F;
      const uint16_t alloc = is10 ? static_cast<uint16_t>((cdb[7] << 8) | cdb[8]) : cdb[4];
      fifo_.assign(is10 ? 8u : 4u, 0);
      fifo_[is10 ? 3u : 2u] = 0x80;  // Write protected
      if (!dbd && cdrom_.valid()) {
        fifo_[is10 ? 7u : 3u] = 8u;
        const uint32_t blks = cdrom_.total_sectors;
        uint8_t bd[8] = {
            0,
            static_cast<uint8_t>(blks >> 16),
            static_cast<uint8_t>(blks >> 8),
            static_cast<uint8_t>(blks),
            0, 0x00, 0x08, 0x00};  // 2048 bytes/sector
        fifo_.insert(fifo_.end(), bd, bd + 8);
      }
      auto add_p01 = [&]() {
        uint8_t p[12] = {0x01, 0x0A, 0x24, 0x05};
        fifo_.insert(fifo_.end(), p, p + 12);
      };
      auto add_p0d = [&]() {
        uint8_t p[8] = {0x0D, 0x06, 0x00, 0x02, 0x00, 0x3C, 0x00, 0x4B};
        fifo_.insert(fifo_.end(), p, p + 8);
      };
      auto add_p2a = [&]() {
        uint8_t p[24] = {0x2A, 0x16, 0x03, 0x00, 0x71, 0x60, 0x28, 0x00,
                         0x02, 0xC2, 0x00, 0x02, 0x02, 0x00, 0x02, 0xC2};
        fifo_.insert(fifo_.end(), p, p + 24);
      };
      if (page == 0x01) add_p01();
      else if (page == 0x0D) add_p0d();
      else if (page == 0x2A) add_p2a();
      else if (page == 0x3F) {
        add_p01();
        add_p0d();
        add_p2a();
      }
      else if (page != 0x00) {  // such as the geometry of a hard disk: INVALID FIELD IN CDB
        fifo_.clear();
        set_sense(5, 0x24, 0x00);
        break;
      }
      if (is10) {
        const uint16_t ml = static_cast<uint16_t>(fifo_.size() - 2u);
        fifo_[0] = static_cast<uint8_t>(ml >> 8);
        fifo_[1] = static_cast<uint8_t>(ml);
      } else {
        fifo_[0] = static_cast<uint8_t>(fifo_.size() - 1u);
      }
      if (alloc < fifo_.size()) fifo_.resize(alloc);
      fifo_in_ = !fifo_.empty();
      break;
    }
    case 0x15:    // MODE SELECT(6)
    case 0x55: {  // MODE SELECT(10)
      const uint32_t plen = (op == 0x15) ? cdb[4] : static_cast<uint32_t>((cdb[7] << 8) | cdb[8]);
      if (plen > 0u && wd_cmd_phase_ == 0x30) {
        pending_write_ = true;
        pending_mode_select_ = true;
        write_tid_ = tid;
        write_bytes_ = plen;
      }
      break;
    }
    case 0x0A:
    case 0x2A:
      set_sense(7, 0x27, 0x00);  // WRITE PROTECTED
      break;
    case 0x1B:  // START STOP UNIT
    case 0x1E:  // PREVENT ALLOW MEDIUM REMOVAL
    case 0x2B:  // SEEK(10)
    case 0x2F:  // VERIFY
    case 0x34:  // PRE-FETCH
    case 0x35:  // SYNCHRONIZE CACHE
      break;
    default:
      set_sense(5, 0x20, 0x00);
      break;
  }
}

uint8_t Gvp::exec_cdrom_cdb(const uint8_t* cdb, int cdb_len, std::vector<uint8_t>& data_in) {
  if (is_access(kCdRomScsiId, cdb[0])) hit_[kCdRomScsiId] = true;
  fifo_.clear();
  scsi_execute_cdrom(cdb, cdb_len, 0, cdb[1] >> 5);
  data_in = std::move(fifo_);
  fifo_.clear();
  fifo_in_ = false;
  return cdb[0] != 0x03 && cdb[0] != 0x12 && sense_key_[kCdRomScsiId] != 0 ? 2 : 0;
}

uint8_t Gvp::exec_target_cdb(int id, const uint8_t* cdb, int cdb_len,
                             const uint8_t* data_out, size_t out_len,
                             std::vector<uint8_t>& data_in) {
  (void)cdb_len;
  data_in.clear();
  if (id < 0 || id >= 8) return 2;
  const uint64_t disk_bytes = target_size64(id);
  if (disk_bytes == 0) {
    sense_key_[id] = 2;
    return 2;
  }
  uint8_t op = cdb[0];
  if (op != 0x03 && op != 0x12) {
    sense_key_[id] = 0;
    sense_asc_[id] = 0;
    sense_ascq_[id] = 0;
  }
  auto lba6 = [&]() -> uint32_t {
    return (static_cast<uint32_t>(cdb[1] & 0x1F) << 16) | (static_cast<uint32_t>(cdb[2]) << 8) | cdb[3];
  };
  auto lba10 = [&]() -> uint32_t {
    return (static_cast<uint32_t>(cdb[2]) << 24) | (static_cast<uint32_t>(cdb[3]) << 16) |
           (static_cast<uint32_t>(cdb[4]) << 8) | cdb[5];
  };
  switch (op) {
    case 0x00:  // TEST UNIT READY
    case 0x1B:  // START STOP UNIT
    case 0x2F:  // VERIFY
    case 0x35:  // SYNCHRONIZE CACHE
      return 0;
    case 0x03: {  // REQUEST SENSE
      size_t len = cdb[4] ? cdb[4] : 18u;
      data_in.assign(len, 0);
      if (len >= 13) {
        data_in[0] = 0x70;
        data_in[2] = sense_key_[id] & 0x0Fu;
        data_in[7] = 10;
        data_in[12] = sense_asc_[id];
        data_in[13] = (len > 13) ? sense_ascq_[id] : 0;
      }
      return 0;
    }
    case 0x12: {  // INQUIRY
      size_t len = std::max<size_t>(36, cdb[4]);
      data_in.assign(len, 0);
      data_in[0] = 0x00;  // Direct-access block device
      data_in[2] = 0x02;  // SCSI-2
      data_in[3] = 0x02;
      data_in[4] = 31;
      std::memcpy(data_in.data() + 8, "COMMODOR", 8);
      std::memcpy(data_in.data() + 16, "AMIX-SCSI-DISK  ", 16);
      std::memcpy(data_in.data() + 32, "1.00", 4);
      if (cdb[4] > 0 && data_in.size() > cdb[4]) data_in.resize(cdb[4]);
      return 0;
    }
    case 0x25: {  // READ CAPACITY(10)
      uint64_t total_blocks = disk_bytes / 512ull;
      uint32_t last_lba = total_blocks > 0 ? static_cast<uint32_t>(total_blocks - 1ull) : 0;
      data_in = {
          static_cast<uint8_t>((last_lba >> 24) & 0xFF),
          static_cast<uint8_t>((last_lba >> 16) & 0xFF),
          static_cast<uint8_t>((last_lba >> 8) & 0xFF),
          static_cast<uint8_t>(last_lba & 0xFF),
          0x00, 0x00, 0x02, 0x00  // 512 bytes/sector
      };
      return 0;
    }
    case 0x1A: {  // MODE SENSE(6)
      const int alloc = cdb[4] ? cdb[4] : 4;
      const uint8_t page = static_cast<uint8_t>(cdb[2] & 0x3F);
      uint32_t blocks = static_cast<uint32_t>(std::min<uint64_t>(disk_bytes / 512ull, 0xFFFFFFull));
      data_in = {0x00, 0x00, static_cast<uint8_t>(ro_[id] ? 0x80 : 0x00), 0x08,
                 0x00,
                 static_cast<uint8_t>((blocks >> 16) & 0xFF),
                 static_cast<uint8_t>((blocks >> 8) & 0xFF),
                 static_cast<uint8_t>(blocks & 0xFF),
                 0x00, 0x00, 0x02, 0x00};
      uint32_t heads = 16;
      uint32_t spt = 63;
      const uint32_t total_blocks = static_cast<uint32_t>(std::min<uint64_t>(disk_bytes / 512ull, 0xFFFFFFFFull));
      while (heads < 255 && (total_blocks / (heads * spt) > 65535u)) ++heads;
      while (spt < 255 && (total_blocks / (heads * spt) > 65535u)) ++spt;
      auto add_page3 = [&]() {
        uint8_t p[24] = {};
        p[0] = 0x03;
        p[1] = 0x16;
        p[10] = static_cast<uint8_t>(spt >> 8);
        p[11] = static_cast<uint8_t>(spt);
        p[12] = 2;
        p[15] = 1;
        data_in.insert(data_in.end(), p, p + 24);
      };
      auto add_page4 = [&]() {
        uint8_t p[24] = {};
        uint32_t cyls = total_blocks / (heads * spt);
        if (cyls == 0) cyls = 1;
        p[0] = 0x04;
        p[1] = 0x16;
        p[2] = static_cast<uint8_t>(cyls >> 16);
        p[3] = static_cast<uint8_t>(cyls >> 8);
        p[4] = static_cast<uint8_t>(cyls);
        p[5] = static_cast<uint8_t>(heads);
        data_in.insert(data_in.end(), p, p + 24);
      };
      if (page == 0x03) add_page3();
      else if (page == 0x04) add_page4();
      else if (page == 0x3F || page == 0x00) {
        add_page3();
        add_page4();
      }
      data_in[0] = static_cast<uint8_t>(data_in.size() - 1);
      if (static_cast<int>(data_in.size()) > alloc) data_in.resize(static_cast<size_t>(alloc));
      return 0;
    }
    case 0x15:  // MODE SELECT(6)
      return 0;
    case 0x08:  // READ(6)
    case 0x28: {  // READ(10)
      uint32_t lba = (op == 0x08) ? lba6() : lba10();
      uint32_t blocks = (op == 0x08) ? (cdb[4] ? cdb[4] : 256u) : ((static_cast<uint32_t>(cdb[7]) << 8) | cdb[8]);
      uint64_t off = static_cast<uint64_t>(lba) * 512ull;
      size_t n = static_cast<size_t>(blocks) * 512u;
      if (off + n > disk_bytes) {
        sense_key_[id] = 5;
        return 2;
      }
      data_in.resize(n, 0);
      read_target_bytes(id, off, data_in.data(), n);
      return 0;
    }
    case 0x0A:  // WRITE(6)
    case 0x2A: {  // WRITE(10)
      if (ro_[id]) {
        sense_key_[id] = 7;
        return 2;
      }
      uint32_t lba = (op == 0x0A) ? lba6() : lba10();
      uint32_t blocks = (op == 0x0A) ? (cdb[4] ? cdb[4] : 256u) : ((static_cast<uint32_t>(cdb[7]) << 8) | cdb[8]);
      uint64_t off = static_cast<uint64_t>(lba) * 512ull;
      size_t n = static_cast<size_t>(blocks) * 512u;
      if (off + n > disk_bytes || !data_out || out_len < n) {
        sense_key_[id] = 5;
        return 2;
      }
      if (!write_target_bytes(id, off, data_out, n)) {
        sense_key_[id] = 4;  // hardware error: the host could not write, for example a full disk
        return 2;
      }
      return 0;
    }
    default:
      sense_key_[id] = 5;
      sense_asc_[id] = 0x20;
      return 2;
  }
}

uint8_t Gvp::cdtv_status_byte() const {
  if (!cdrom_present_ || !cdrom_.valid()) {
    return 0x01;  // QSF_READY
  }
  uint8_t st = 0x41;  // QSF_DISK | QSF_READY
  if (cdtv_motor_) st |= 0x20;  // QSF_SPIN
  if (cdtv_playing_) st |= 0x04;  // QSF_AUDIO
  return st;
}

void Gvp::cdtv_exec_cmd() {
  if (cdtv_cmd_len_ <= 0) return;
  const uint8_t op = cdtv_cmd_buf_[0];
  switch (op) {
    case 0x81: {  // STATUS (1 byte response)
      uint8_t st = cdtv_status_byte();
      if (cdtv_first_status_after_reset_) {
        cdtv_first_status_after_reset_ = false;
        st = 0x01;  // Report door open / no disc on initial reset poll so $0140(A6) bit 6 syncs to 0
      }
      cdtv_resp_fifo_.push_back(st);
      tpi_ilatch_ |= 0x08;
      break;
    }
    case 0x82: {  // ERROR / INFO (6 byte response)
      for (int i = 0; i < 6; ++i) cdtv_resp_fifo_.push_back(0x00);
      tpi_ilatch_ |= 0x08;
      break;
    }
    case 0x83: {  // DRIVE VERSION (6 byte response)
      const uint8_t ver[6] = {'1', '.', '0', ' ', 0x00, 0x00};
      for (int i = 0; i < 6; ++i) cdtv_resp_fifo_.push_back(ver[i]);
      tpi_ilatch_ |= 0x08;
      break;
    }
    case 0x84: {  // MODE SELECT (0 byte response)
      if (cdrom_present_ && cdrom_.valid() && !cdtv_disc_announced_) {
        cdtv_disc_announced_ = true;
        cdtv_motor_ = true;
        tpi_ilatch_ |= 0x04;  // Trigger /STCH so cdtv.device detects disc insertion and reads TOC
      }
      break;
    }
    case 0x87: {  // READ SUBQ (13 byte response)
      bool is_data = true;
      uint8_t trk_num = 1;
      uint32_t trk_lba = 0;
      if (cdrom_.valid() && !cdrom_.tracks.empty()) {
        is_data = cdrom_.tracks[0].is_data;
        trk_num = cdrom_.tracks[0].number;
        trk_lba = cdrom_.tracks[0].lba_start;
      }
      const bool msf = (cdtv_cmd_len_ >= 2 && cdtv_cmd_buf_[1] != 0);
      const uint32_t abs_lba = cdtv_read_lba_;
      const uint32_t rel_lba = abs_lba >= trk_lba ? (abs_lba - trk_lba) : 0;
      uint8_t status = 0x15;  // SQSTAT_NOSTAT
      if (cdtv_playing_) status = cdtv_paused_ ? 0x12 : 0x11;
      cdtv_resp_fifo_.push_back(status);
      cdtv_resp_fifo_.push_back(is_data ? 0x14 : 0x10);
      cdtv_resp_fifo_.push_back(trk_num);
      cdtv_resp_fifo_.push_back(0x01);  // Index 1
      auto push_addr = [&](uint32_t lba, bool add_pregap) {
        if (msf) {
          uint32_t f = lba + (add_pregap ? 150u : 0u);
          cdtv_resp_fifo_.push_back(0x00);
          cdtv_resp_fifo_.push_back(static_cast<uint8_t>(f / 4500u));
          cdtv_resp_fifo_.push_back(static_cast<uint8_t>((f / 75u) % 60u));
          cdtv_resp_fifo_.push_back(static_cast<uint8_t>(f % 75u));
        } else {
          cdtv_resp_fifo_.push_back(static_cast<uint8_t>((lba >> 24) & 0xFF));
          cdtv_resp_fifo_.push_back(static_cast<uint8_t>((lba >> 16) & 0xFF));
          cdtv_resp_fifo_.push_back(static_cast<uint8_t>((lba >> 8) & 0xFF));
          cdtv_resp_fifo_.push_back(static_cast<uint8_t>(lba & 0xFF));
        }
      };
      push_addr(abs_lba, true);
      push_addr(rel_lba, false);
      cdtv_resp_fifo_.push_back(0x00);
      tpi_ilatch_ |= 0x08;
      break;
    }
    case 0x89: {  // READ TOC HEADER (5 byte response)
      uint8_t first_trk = 1;
      uint8_t last_trk = 1;
      uint32_t lead_out = cdrom_.valid() ? cdrom_.total_sectors : 0;
      if (cdrom_.valid() && !cdrom_.tracks.empty()) {
        first_trk = cdrom_.tracks.front().number;
        last_trk = cdrom_.tracks.back().number;
      }
      cdtv_resp_fifo_.push_back(first_trk);
      cdtv_resp_fifo_.push_back(last_trk);
      cdtv_resp_fifo_.push_back(static_cast<uint8_t>((lead_out >> 16) & 0xFF));
      cdtv_resp_fifo_.push_back(static_cast<uint8_t>((lead_out >> 8) & 0xFF));
      cdtv_resp_fifo_.push_back(static_cast<uint8_t>(lead_out & 0xFF));
      tpi_ilatch_ |= 0x08;
      break;
    }
    case 0x8A: {  // READ TOC ENTRY (8 byte response)
      const bool msf = (cdtv_cmd_len_ >= 2 && cdtv_cmd_buf_[1] != 0);
      const uint8_t req_trk = (cdtv_cmd_len_ >= 3) ? cdtv_cmd_buf_[2] : 1;
      bool is_data = true;
      uint32_t lba = 0;
      if (cdrom_.valid()) {
        for (const auto& t : cdrom_.tracks) {
          if (t.number == req_trk) {
            is_data = t.is_data;
            lba = t.lba_start;
            break;
          }
        }
      }
      cdtv_resp_fifo_.push_back(0x00);
      cdtv_resp_fifo_.push_back(is_data ? 0x14 : 0x10);
      cdtv_resp_fifo_.push_back(req_trk);
      cdtv_resp_fifo_.push_back(0x00);
      if (msf) {
        uint32_t f = lba + 150u;
        cdtv_resp_fifo_.push_back(0x00);
        cdtv_resp_fifo_.push_back(static_cast<uint8_t>(f / 4500u));
        cdtv_resp_fifo_.push_back(static_cast<uint8_t>((f / 75u) % 60u));
        cdtv_resp_fifo_.push_back(static_cast<uint8_t>(f % 75u));
      } else {
        cdtv_resp_fifo_.push_back(static_cast<uint8_t>((lba >> 24) & 0xFF));
        cdtv_resp_fifo_.push_back(static_cast<uint8_t>((lba >> 16) & 0xFF));
        cdtv_resp_fifo_.push_back(static_cast<uint8_t>((lba >> 8) & 0xFF));
        cdtv_resp_fifo_.push_back(static_cast<uint8_t>(lba & 0xFF));
      }
      tpi_ilatch_ |= 0x08;
      break;
    }
    case 0x01: {  // SEEK
      if (cdtv_cmd_len_ >= 4) {
        cdtv_read_lba_ = (static_cast<uint32_t>(cdtv_cmd_buf_[1]) << 16) |
                         (static_cast<uint32_t>(cdtv_cmd_buf_[2]) << 8) |
                         static_cast<uint32_t>(cdtv_cmd_buf_[3]);
      }
      cdtv_motor_ = true;
      cdtv_playing_ = false;
      hit_[kCdRomScsiId] = true;
      break;
    }
    case 0x02: {  // READ
      if (cdtv_cmd_len_ >= 6) {
        cdtv_read_lba_ = (static_cast<uint32_t>(cdtv_cmd_buf_[1]) << 16) |
                         (static_cast<uint32_t>(cdtv_cmd_buf_[2]) << 8) |
                         static_cast<uint32_t>(cdtv_cmd_buf_[3]);
        cdtv_read_sectors_ = (static_cast<uint32_t>(cdtv_cmd_buf_[4]) << 8) |
                             static_cast<uint32_t>(cdtv_cmd_buf_[5]);
        cdtv_read_pos_ = 0;
      }
      cdtv_motor_ = true;
      cdtv_playing_ = false;
      hit_[kCdRomScsiId] = true;
      scsi_busy_ = true;
      break;
    }
    case 0x04:  // MOTOR ON
      cdtv_motor_ = true;
      break;
    case 0x05:  // MOTOR OFF
      cdtv_motor_ = false;
      cdtv_playing_ = false;
      cdtv_paused_ = false;
      break;
    case 0x09:  // PLAY LSN
    case 0x0A:  // PLAY MSF (or STOP when all zero)
    case 0x0B: {  // PLAY TRACK
      bool all_zero = true;
      for (int i = 1; i < cdtv_cmd_len_; ++i) {
        if (cdtv_cmd_buf_[i] != 0) all_zero = false;
      }
      if (op == 0x0A && all_zero) {
        cdtv_playing_ = false;
        cdtv_paused_ = false;
      } else {
        cdtv_motor_ = true;
        cdtv_playing_ = cdrom_present_ && cdrom_.valid();
        cdtv_paused_ = false;
        hit_[kCdRomScsiId] = true;
      }
      break;
    }
    case 0x8B: {  // PAUSE
      cdtv_paused_ = (cdtv_cmd_len_ >= 2 && cdtv_cmd_buf_[1] != 0);
      break;
    }
    case 0xA3:  // FRONT PANEL ENABLE/DISABLE
    default:
      break;
  }
}

void Gvp::cdtv_do_dma() {
  if ((dmac_cntr_ & 0x10) != 0 && dmac_wtc_ > 0) {
    uint32_t bytes = dmac_wtc_ * 2u;
    uint64_t disc_off = static_cast<uint64_t>(cdtv_read_lba_) * 2048ull + cdtv_read_pos_;
    uint8_t sec_buf[2048]{};
    uint32_t cached_lba = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < bytes; ++i) {
      uint64_t cur = disc_off + i;
      uint32_t lba = static_cast<uint32_t>(cur >> 11);
      if (lba != cached_lba) {
        std::memset(sec_buf, 0, sizeof(sec_buf));
        if (cdrom_present_ && cdrom_.valid()) {
          cdrom_.read_sector(lba, sec_buf);
        }
        cached_lba = lba;
      }
      m_.dma_write8(acr_ + i, sec_buf[cur & 2047u]);
    }
    acr_ += bytes;
    cdtv_read_pos_ += bytes;
    dmac_wtc_ = 0;
    dmac_istr_ |= 0x30;
    hit_[kCdRomScsiId] = true;
    scsi_busy_ = true;
  }
}

}  // namespace a500
