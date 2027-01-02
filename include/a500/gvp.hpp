#pragma once

#include "a500/disk_image.hpp"

#include <cstdint>
#include <deque>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace a500 {

class Machine;

// GVP Impact A500-HD8+ Series II.
//
// AutoConfig manufacturer 2017. Product 11 is the SCSI controller (64 KB,
// diagnostic ROM valid). Product 10 is the Fast RAM board and is only
// presented for the real jumper settings: 0 (absent), 2, 4 or 8 MB.
//
// The SCSI register window matches the Series II / DPRC layout published via
// the WD33C93A datasheet and the board's public register placement: CNTR at
// offset 0x40, WD33C93 auxiliary status at 0x61, data at 0x63, BANK at 0x68,
// DMA address at 0x70, start/stop strobes at 0x76 and 0x78.
class Gvp {
 public:
  explicit Gvp(Machine& m);

  static constexpr int kCdRomScsiId = 2;

  void reset();
  void set_enabled(bool enabled);
  void set_ram_mb(int mb);  // 0, 2, 4 or 8
  void load_rom(std::vector<uint8_t> image);
  void attach_hdf(std::vector<uint8_t> image);
  void attach_target(int id, std::vector<uint8_t> image, bool read_only);
  bool attach_target_file(int id, const std::string& path, bool read_only);
  void set_cdrom_drive_present(bool present);
  bool cdrom_drive_present() const { return cdrom_present_; }
  void insert_cdrom(CdRomImage image, bool initial = false);
  void eject_cdrom();
  bool cdrom_inserted() const { return cdrom_present_ && cdrom_.valid(); }
  bool cdrom_active() const { return cdrom_present_ && target_active(kCdRomScsiId); }
  const std::string& cdrom_volume_id() const { return cdrom_.volume_id; }
  const CdRomImage& cdrom_image() const { return cdrom_; }

  bool hdf_attached() const { return target_size64(0) > 0; }
  bool target_attached(int id) const {
    if (id < 0 || id >= 8) return false;
    if (id == kCdRomScsiId && cdrom_present_) return true;
    return target_size64(id) > 0;
  }
  uint64_t target_size64(int id) const {
    if (id < 0 || id >= 8) return 0;
    return !disks_[id].empty() ? static_cast<uint64_t>(disks_[id].size()) : disk_file_sizes_[id];
  }
  uint32_t target_bytes(int id) const {
    uint64_t sz = target_size64(id);
    return sz > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(sz);
  }
  bool target_active(int id) const { return id >= 0 && id < 8 && latched_[id]; }
  uint32_t hdf_bytes() const { return target_bytes(0); }
  // One transfer of whole sectors for the A4091's disk port. Returns 0 or the error
  // number of an Amiga disk driver.
  int8_t transfer_target(int id, uint64_t off, uint8_t* buf, size_t n, bool write);
  uint8_t exec_target_cdb(int id, const uint8_t* cdb, int cdb_len,
                          const uint8_t* data_out, size_t out_len,
                          std::vector<uint8_t>& data_in);

  // A command for the CD-ROM drive, from another controller.
  uint8_t exec_cdrom_cdb(const uint8_t* cdb, int cdb_len, std::vector<uint8_t>& data_in);

  // Unconfigured board visible at $E80000. Returns false if the access is not ours.
  bool autoconfig_read(uint32_t addr, uint8_t& value);
  bool autoconfig_write(uint32_t addr, uint8_t value);

  bool configured_read(uint32_t addr, uint8_t& value);
  bool configured_write(uint32_t addr, uint8_t value);

  bool enabled() const { return enabled_; }
  bool fast_ram_read8(uint32_t addr, uint8_t& out) const {
    if (ram_.configured && addr >= ram_.base) {
      uint32_t off = addr - ram_.base;
      if (off < ram_.size && off < ram_store_.size()) {
        out = ram_store_[off];
        return true;
      }
    }
    return false;
  }
  bool fast_ram_write8(uint32_t addr, uint8_t v) {
    if (ram_.configured && addr >= ram_.base) {
      uint32_t off = addr - ram_.base;
      if (off < ram_.size && off < ram_store_.size()) {
        ram_store_[off] = v;
        return true;
      }
    }
    return false;
  }
  bool fast_ram_read16(uint32_t addr, uint16_t& out) const {
    if (ram_.configured && addr >= ram_.base) {
      uint32_t off = addr - ram_.base;
      if (off + 1 < ram_.size && off + 1 < ram_store_.size()) {
        out = static_cast<uint16_t>((static_cast<uint16_t>(ram_store_[off]) << 8) | ram_store_[off + 1]);
        return true;
      }
    }
    return false;
  }
  bool fast_ram_write16(uint32_t addr, uint16_t v) {
    if (ram_.configured && addr >= ram_.base) {
      uint32_t off = addr - ram_.base;
      if (off + 1 < ram_.size && off + 1 < ram_store_.size()) {
        ram_store_[off] = static_cast<uint8_t>(v >> 8);
        ram_store_[off + 1] = static_cast<uint8_t>(v);
        return true;
      }
    }
    return false;
  }

  bool irq() const;
  bool controller_present() const { return scsi_.present && !scsi_.shutup; }
  // Latched at end of frame so the host lamp stays lit for the whole paint.
  bool scsi_activity() const { return scsi_latched_; }
  void end_frame_activity();
  uint32_t scsi_base() const { return scsi_.base; }
  uint32_t ram_base() const { return ram_.base; }
  bool scsi_configured() const { return scsi_.configured; }
  bool ram_configured() const { return ram_.configured; }
  int ram_mb() const { return ram_mb_; }
  // Partitions beyond the first 4 GB may be marked "do not mount" on the disk, because a system
  // without 64-bit disk access would write over the start of the disk. This lifts the mark. It also lets the driver find a
  // disk behind one that says it is the last.
  void set_large_disks(bool on) { large_disks_ = on; }
  void set_boot_from_df0(bool on) { boot_from_df0_ = on; }
  bool boot_from_df0() const { return boot_from_df0_; }

 private:
  struct Board {
    bool present = false;
    bool configured = false;
    bool shutup = false;
    uint8_t type = 0;
    uint8_t product = 0;
    uint16_t diag = 0;
    uint32_t base = 0;
    uint32_t size = 0;
    bool memory = false;
  };

  Machine& m_;
  bool enabled_ = true;
  Board scsi_;
  Board ram_;
  int ram_mb_ = 0;
  std::vector<uint8_t> rom_;
  std::vector<uint8_t> ram_store_;
  std::vector<uint8_t> disks_[8];
  mutable std::unique_ptr<std::fstream> disk_files_[8];
  uint64_t disk_file_sizes_[8]{};
  bool ro_[8]{};
  bool hit_[8]{};
  bool latched_[8]{};
  bool is_access(int id, uint8_t op) const;
  int diag_offset_ = 0;

  uint8_t wd_addr_ = 0;
  uint8_t wd_[32]{};
  uint8_t wd_status_ = 0;
  uint8_t wd_cmd_phase_ = 0;
  bool wd_int_ = false;
  bool wd_busy_ = false;
  bool wd_cip_ = false;
  bool rom_banked_ = false;
  uint8_t guru_page_ = 0;
  std::vector<uint8_t> fifo_;
  size_t fifo_pos_ = 0;
  bool fifo_in_ = false;
  bool pending_write_ = false;
  bool pending_mode_select_ = false;
  bool wd_xfer_active_ = false;
  int write_tid_ = 0;
  uint32_t write_lba_ = 0;
  uint32_t write_bytes_ = 0;

  bool cdrom_present_ = false;
  bool cdrom_unit_attention_ = false;
  CdRomImage cdrom_;

  uint16_t cntr_ = 0;
  uint16_t bank_ = 0;
  uint32_t acr_ = 0;
  uint16_t secret1_ = 0, secret2_ = 0, secret3_ = 0;
  bool dma_go_ = false;
  bool int_pending_ = false;
  bool int_enable_ = false;
  bool scsi_busy_ = false;
  bool scsi_latched_ = false;
  uint8_t sense_key_[8]{};
  uint8_t sense_asc_[8]{};
  uint8_t sense_ascq_[8]{};

  // CDTV / A570 DMAC (390563-02) + MOS 6525 Tri-Port + Matsushita CR-511-B state
  uint8_t dmac_istr_ = 0;
  uint8_t dmac_cntr_ = 0;
  uint32_t dmac_wtc_ = 0;
  uint8_t lc8951_reg_ = 0;
  uint8_t cdtv_c0_ = 0;
  uint8_t tpi_pra_ = 0xFF;
  uint8_t tpi_prb_ = 0xFF;
  uint8_t tpi_prc_ = 0xFF;
  uint8_t tpi_ddra_ = 0;
  uint8_t tpi_ddrb_ = 0;
  uint8_t tpi_ddrc_ = 0;
  uint8_t tpi_cr_ = 0;
  uint8_t tpi_imask_ = 0;
  mutable uint8_t tpi_ilatch_ = 0;
  uint8_t cdtv_cmd_buf_[16]{};
  int cdtv_cmd_len_ = 0;
  std::deque<uint8_t> cdtv_resp_fifo_;
  uint32_t cdtv_read_lba_ = 0;
  uint32_t cdtv_read_sectors_ = 0;
  uint32_t cdtv_read_pos_ = 0;
  bool cdtv_motor_ = false;
  bool cdtv_playing_ = false;
  bool cdtv_paused_ = false;
  bool cdtv_first_status_after_reset_ = true;
  bool cdtv_disc_announced_ = false;
  bool boot_from_df0_ = false;
  bool large_disks_ = false;

  uint8_t cdtv_status_byte() const;
  void cdtv_exec_cmd();
  void cdtv_do_dma();

  bool owns(uint32_t addr) const;
  int which_autoconfig() const;
  uint8_t config_nibble(const Board& b, uint32_t offset) const;
  void configure_current(uint8_t addr_hi);
  void shutup_current();
  int find_diag(const std::vector<uint8_t>& rom) const;
  void wd_write(uint8_t value);
  uint8_t wd_read();
  void wd_command(uint8_t cmd);
  void complete_dma_xfer();
  void scsi_execute(const uint8_t* cdb, int cdb_len, uint32_t count);
  void scsi_execute_cdrom(const uint8_t* cdb, int cdb_len, uint32_t count, int lun);
  void raise_wd(uint8_t status);
  uint32_t dma_addr() const;
  bool read_target_bytes(int id, uint64_t off, uint8_t* dst, size_t n) const;
  bool write_target_bytes(int id, uint64_t off, const uint8_t* src, size_t n);
};

}  // namespace a500
