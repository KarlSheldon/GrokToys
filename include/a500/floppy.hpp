#pragma once

#include <cstdint>
#include <vector>

namespace a500 {

// DF0/DF1. ADF images are decoded as AmigaDOS tracks and re-encoded as MFM
// the way Paula's disk DMA presents them (sync $4489, odd/even longwords).
class Floppy {
 public:
  void insert(std::vector<uint8_t> adf, bool write_protected, bool initial_boot = false);
  void eject();
  void reset();
  bool inserted() const { return inserted_; }
  bool write_protected() const { return protect_; }
  void set_write_protected(bool wp) { protect_ = wp; }
  void set_external(bool ext) { external_ = ext; }
  void set_hd_capable(bool hd) { hd_capable_ = hd; }
  bool hd_capable() const { return hd_capable_; }
  bool is_hd_disk() const { return hd_capable_ && adf_.size() >= 1802240u; }
  // /CHNG is active (low) until a step pulse is seen after insertion.
  bool change_latched() const { return changed_; }
  int cylinder() const { return cyl_; }
  int side() const { return side_; }
  const std::vector<uint8_t>& adf_data() const { return adf_; }

  void set_cia_lines(bool selected, bool motor_signal);
  void select(bool on);
  void set_side(int side);
  void step(int direction_towards_zero);
  bool track0() const { return cyl_ == 0; }
  // During the 32-bit ID shift an external 3.5" DD drive pulses /RDY low (32 zeros -> DRT_AMIGA).
  bool ready() const;
  bool motor_on() const { return motor_; }
  void set_motor(bool on);
  int id_clocks() const { return id_clocks_; }

  // Paula pulls or writes one MFM word. Returns false if the drive has nothing to give or is write-protected.
  bool dma_word(uint16_t& word, bool writing);
  bool flush_dirty_track();

 private:
  void build_track();
  std::vector<uint8_t> adf_;
  std::vector<uint16_t> track_;
  size_t bit_index_ = 0;
  int cyl_ = 0;
  int side_ = 0;
  int built_track_ = -1;
  bool inserted_ = false;
  bool protect_ = false;
  bool external_ = false;
  bool hd_capable_ = false;
  bool changed_ = true;
  bool motor_ = false;
  bool selected_ = false;
  bool track_dirty_ = false;
  bool id_mode_ = false;
  bool id_ready_ = false;
  uint32_t id_ = 0xFFFFFFFFu;
  int id_clocks_ = 0;
  bool id_bit_ = true;
};

}  // namespace a500
