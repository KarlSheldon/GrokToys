#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace a500 {

// Emulator-level bsdsocket.library v4.1 (AmiTCP/IP & Roadshow compatible) host bridge.
// Works across ALL Amiga models (A1000..A4000T, CDTV, CD32, Walker) via a 64 KB
// extended ROM + scratch RAM window at $00F70000..$00F7FFFF and 68k A-line traps ($A100..$A13F).
class BsdSocketHost {
 public:
  static constexpr uint32_t kBaseAddr    = 0x00F70000u;
  static constexpr uint32_t kEndAddr     = 0x00F80000u;
  static constexpr uint32_t kRamBase     = 0x00F78000u;
  static constexpr uint32_t kLibBase     = 0x00F7812Cu;  // 50 LVOs * 6 bytes = 300 bytes below LibBase
  static constexpr int      kMaxSockets  = 64;

  struct MemAccess {
    std::function<uint8_t(uint32_t)> read8;
    std::function<void(uint32_t, uint8_t)> write8;
  };

  BsdSocketHost();
  ~BsdSocketHost();

  void reset(bool enabled);
  bool enabled() const { return enabled_; }
  void close_all_sockets();

  // Memory-mapped $00F70000..$00F7FFFF (32 KB ROMTag/stubs + 32 KB writable library/scratch RAM)
  uint8_t read8(uint32_t addr) const;
  void write8(uint32_t addr, uint8_t v);

  // Zorro II AutoConfig 64 KB Diag ROM (Manuf 2011 / Prod 82) so expansion.library
  // automatically registers bsdsocket.library v4.1 on EVERY Kickstart (1.2 through 3.2+)!
  bool autoconfig_read(uint32_t addr, uint8_t& value) const;
  bool autoconfig_write(uint32_t addr, uint8_t value);
  bool configured_read(uint32_t addr, uint8_t& value) const;

  // Handles A-line traps $A100..$A13F executed inside $00F70000..$00F7FFFF
  bool handle_trap(uint16_t op, uint32_t* d, uint32_t* a, uint16_t& sr, const MemAccess& mem);

  // Diagnostics / stats
  int open_count() const { return open_count_; }
  int active_socket_count() const;
  int last_errno() const { return last_errno_; }
  int last_h_errno() const { return last_h_errno_; }
  uint32_t total_calls() const { return total_calls_; }

 private:
  struct SockSlot {
    bool used = false;
    uintptr_t handle = ~uintptr_t(0);
    int domain = 2;
    int type = 1;
    int protocol = 0;
    bool nonblocking = false;
    int32_t release_id = -1;
  };

  void build_rom();
  void init_library_ram();
  int alloc_fd(int preferred = -1);
  bool valid_fd(int fd) const;
  void set_errno(int err, const MemAccess& mem);
  void set_h_errno(int herr, const MemAccess& mem);
  uint32_t write_cstr_ram(uint32_t ram_addr, const std::string& s, uint32_t max_len);

  bool enabled_ = false;
  bool wsa_ready_ = false;
  int open_count_ = 0;
  int last_errno_ = 0;
  int last_h_errno_ = 0;
  uint32_t errno_ptr_ = 0;
  int errno_ptr_size_ = 4;
  uint32_t h_errno_ptr_ = 0;
  int dtablesize_ = kMaxSockets;
  uint32_t sigintr_mask_ = 0x00001000u;  // SIGBREAKF_CTRL_C
  uint32_t sigio_mask_ = 0;
  uint32_t sigurg_mask_ = 0;
  uint32_t total_calls_ = 0;

  std::vector<uint8_t> rom_;  // 32 KB: $00F70000..$00F77FFF
  std::vector<uint8_t> ram_;  // 32 KB: $00F78000..$00F7FFFF
  uint8_t diag_rom_[64]{};
  bool ac_configured_ = false;
  bool ac_shutup_ = false;
  uint32_t ac_base_ = 0;
  SockSlot slots_[kMaxSockets]{};
};

}  // namespace a500
