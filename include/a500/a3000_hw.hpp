#pragma once

#include "a500/disk_image.hpp"

#include <cstdint>
#include <deque>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace a500 {

// Resolves any 0 manufacturer/product IDs in expansion card catalogs to authentic Amiga AutoConfig IDs.
void resolve_card_autoconfig_id(const char* manufacturer, const char* name, int card_seed,
                                uint16_t& inout_manuf, uint8_t& inout_prod);
inline void resolve_card_autoconfig_id(const char* manufacturer, int card_seed,
                                       uint16_t table_manuf, uint8_t table_prod,
                                       uint16_t& out_manuf, uint8_t& out_prod) {
  out_manuf = table_manuf;
  out_prod = table_prod;
  resolve_card_autoconfig_id(manufacturer, "", card_seed, out_manuf, out_prod);
}

// SCSI Sequential Access Magnetic Tape Drive (e.g. Archive Viper 150S / Wangtek on A3000UX).
class ScsiTape {
 public:
  void attach(const std::string& path);
  void reset();
  bool attached() const { return enabled_; }
  void set_enabled(bool en) { enabled_ = en; }
  const std::string& path() const { return path_; }

  size_t size_bytes() const { return data_.size(); }
  size_t position() const { return pos_; }
  uint32_t filemarks() const { return static_cast<uint32_t>(marks_.size()); }
  bool write_protected() const { return wp_; }
  void set_write_protected(bool wp) { wp_ = wp; }
  bool save();

  // Execute a 6-byte SCSI CDB. Returns SCSI status (0=GOOD, 2=CHECK CONDITION).
  uint8_t exec_cdb(const uint8_t* cdb, int cdb_len, const uint8_t* data_out, size_t out_len,
                   std::vector<uint8_t>& data_in);

 private:
  bool enabled_ = false;
  bool wp_ = false;
  bool dirty_ = false;
  std::string path_;
  std::vector<uint8_t> data_;
  std::vector<size_t> marks_;
  size_t pos_ = 0;
  size_t mark_idx_ = 0;
  uint8_t sense_[18]{};
};

// Amiga 3000 / 3000T / 3000UX SuperDMAC + WD33C93A SCSI + Ramsey motherboard controller.
class A3000Scsi {
 public:
  void reset(bool is_a3000);
  void set_chip_revisions(uint8_t ramsey_rev, uint8_t sdmac_rev, uint8_t buster_rev) {
    ramsey_rev_ = ramsey_rev;
    sdmac_rev_ = sdmac_rev;
    buster_rev_ = buster_rev;
  }
  uint8_t ramsey_rev() const { return ramsey_rev_; }
  uint8_t ramsey_ctrl() const { return ramsey_ctrl_; }
  uint8_t sdmac_rev() const { return sdmac_rev_; }
  uint8_t buster_rev() const { return buster_rev_; }
  uint8_t read8(uint32_t addr);
  void write8(uint32_t addr, uint8_t value);
  uint16_t read16(uint32_t addr);
  void write16(uint32_t addr, uint16_t value);

  bool irq() const { return (sdmac_istr_ & 0x08u) != 0 && (sdmac_cntr_ & 0x04u) != 0; }
  ScsiTape& tape() { return tape_; }
  const ScsiTape& tape() const { return tape_; }
  void set_mo(class ScsiMoDrive* mo) { mo_ = mo; }

 private:
  void exec_wd_cmd(uint8_t cmd);

  bool enabled_ = false;
  uint8_t ramsey_ctrl_ = 0x08;
  uint8_t ramsey_rev_ = 0x0Du;  // $0D = CSG 390541-04 Ramsey-04, $0F = CSG 390541-07 Ramsey-07
  uint8_t sdmac_rev_ = 2u;      // 2 = CSG 390537-02 Super DMAC-02, 4 = CSG 390537-04 Super DMAC-04
  uint8_t buster_rev_ = 7u;     // 7 = Super Buster Rev 7, 9 = Rev 9, 11 = Rev 11
  uint16_t sdmac_istr_ = 0;
  uint16_t sdmac_cntr_ = 0;
  uint32_t sdmac_acr_ = 0;
  uint8_t wd_sasr_ = 0;
  uint8_t wd_aux_ = 0;
  uint8_t wd_regs_[32]{};
  uint8_t wd_cdb_[12]{};
  std::vector<uint8_t> wd_buf_;
  size_t wd_pos_ = 0;
  ScsiTape tape_;
  class ScsiMoDrive* mo_ = nullptr;
};

// SCSI Magneto-Optical (MO) Drive (e.g. Sony SMO-S501 / Fujitsu M2511A, SCSI ID 2).
class ScsiMoDrive {
 public:
  bool attach(const std::string& path, bool read_only = false);
  void eject();
  void reset();
  bool enabled() const { return enabled_; }
  void set_enabled(bool en) { enabled_ = en; }
  bool media_present() const { return file_.is_open() && size_bytes_ > 0; }
  bool read_only() const { return ro_; }
  const std::string& path() const { return path_; }
  uint64_t size_bytes() const { return size_bytes_; }
  uint32_t block_size() const { return 512u; }

  uint8_t exec_cdb(const uint8_t* cdb, int cdb_len, const uint8_t* data_out, size_t out_len,
                   std::vector<uint8_t>& data_in);

 private:
  bool enabled_ = false;
  bool ro_ = false;
  std::string path_;
  std::fstream file_;
  uint64_t size_bytes_ = 0;
  uint8_t sense_[18]{};
};

// Commodore A2090 / A2090A / A2090B / A2091 / A4091 SCSI Controller:
// mode: 0=Disabled, 1=A2090 (514/1), 2=A2090A (514/1 Autoboot), 3=A2090B (514/1 OEM Autoboot),
//       4=A2091 (514/3 DMAC + WD33C93A), 5=A4091 (514/84 Zorro III NCR 53C710 Fast SCSI-2).
class A2090Scsi {
 public:
  using TargetHandler = std::function<uint8_t(uint8_t target, const uint8_t* cdb, int cdb_len,
                                              const uint8_t* data_out, size_t out_len,
                                              std::vector<uint8_t>& data_in)>;
  using DmaWriteFn = std::function<void(uint32_t addr, uint8_t val)>;
  using DmaReadFn = std::function<uint8_t(uint32_t addr)>;

  void reset(bool enabled);
  void reset_mode(int mode, std::vector<uint8_t> rom = {});
  bool enabled() const { return enabled_; }
  int mode() const { return mode_; }
  bool is_a2091() const { return mode_ == 4; }
  bool is_a4091() const { return mode_ == 5; }
  uint16_t manuf_id() const { return 514u; }
  uint8_t prod_id() const { return mode_ == 5 ? 0x54u : (mode_ == 4 ? 0x03u : 0x01u); }
  bool configured() const { return configured_; }
  uint32_t base_addr() const { return base_addr_; }
  bool irq() const {
    return enabled_ && (((istat_ & 0xC0u) != 0 && (ctrl_ & 0x10u) != 0) ||
                        ((ncr_istat_ & 0x03u) != 0 && (ncr_sien_ != 0 || ncr_dien_ != 0)));
  }
  const std::vector<uint8_t>& rom() const { return rom_; }
  uint32_t dbg_ac_reads() const { return dbg_ac_reads_; }
  uint32_t dbg_rom_reads() const { return dbg_rom_reads_; }
  uint32_t dbg_ncr_reads() const { return dbg_ncr_reads_; }
  uint32_t dbg_ncr_writes() const { return dbg_ncr_writes_; }
  uint32_t dbg_diag_reads() const { return dbg_diag_reads_; }
  const char* dbg_diag_log() const { return dbg_diag_log_; }

  void set_target_handler(TargetHandler fn) { target_fn_ = std::move(fn); }
  // The disk port of the A4091, for the driver patch in guest/aaamodes/scsi64.c: whether a
  // unit is a disk, and the transfer that an IOStdReq at this address asks for.
  void set_disk_port(std::function<bool(int unit)> present, std::function<void(int unit, uint32_t io)> transfer) {
    port_present_ = std::move(present);
    port_transfer_ = std::move(transfer);
  }
  void set_dma_callbacks(DmaReadFn rd, DmaWriteFn wr) {
    dma_read_ = std::move(rd);
    dma_write_ = std::move(wr);
  }

  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);
  bool mem_read8(uint32_t addr, uint8_t& val);
  bool mem_write8(uint32_t addr, uint8_t val);
  bool mem_read16(uint32_t addr, uint16_t& val);
  bool mem_write16(uint32_t addr, uint16_t val);

 private:
  void exec_wd_cmd(uint8_t cmd);
  void exec_ncr_script();

  bool enabled_ = false;
  int mode_ = 0;
  bool configured_ = false;
  uint32_t base_addr_ = 0;
  uint16_t cfg_hi_ = 0;
  uint8_t cfg_lo_ = 0;
  uint32_t dma_addr_ = 0;
  uint32_t dma_len_ = 0;
  bool dma_armed_ = false;
  uint8_t ctrl_ = 0;
  uint8_t istat_ = 0;
  uint8_t wd_sasr_ = 0;
  uint8_t wd_aux_ = 0;
  uint8_t wd_regs_[32]{};
  uint8_t wd_cdb_[12]{};
  std::vector<uint8_t> wd_buf_;
  size_t wd_pos_ = 0;
  // NCR 53C710 registers for Commodore A4091 (mode 5)
  uint8_t ncr_scntl0_ = 0xC0;
  uint8_t ncr_scntl1_ = 0x00;
  uint8_t ncr_sdid_ = 0x00;
  uint8_t ncr_sien_ = 0x00;
  uint8_t ncr_scid_ = 0x80;  // Host ID 7
  uint8_t ncr_istat_ = 0x00;
  uint8_t ncr_dstat_ = 0x80; // DFE (DMA FIFO empty)
  uint8_t ncr_sstat0_ = 0x00;
  uint8_t ncr_dien_ = 0x00;
  uint32_t ncr_dsa_ = 0;
  uint32_t ncr_dsp_ = 0;
  uint32_t ncr_dsps_ = 0;
  uint32_t ncr_scratch_ = 0;
  uint32_t ncr_dnad_ = 0;
  uint32_t ncr_temp_ = 0;
  uint8_t ncr_sfbr_ = 0;
  bool ncr_carry_ = false;
  uint8_t ncr_target_ = 0;
  uint8_t ncr_phase_ = 0;
  bool ncr_connected_ = false;
  bool ncr_waiting_reselect_ = false;
  uint32_t ncr_reselect_alt_ = 0;
  bool ncr_have_cdb_ = false;
  bool ncr_cdb_exec_ = false;
  uint8_t ncr_cdb_[16]{};
  int ncr_cdb_len_ = 0;
  uint8_t ncr_status_ = 0;
  std::vector<uint8_t> ncr_data_;
  size_t ncr_data_pos_ = 0;
  std::vector<uint8_t> ncr_dout_;
  mutable uint32_t dbg_ac_reads_ = 0;
  uint32_t dbg_rom_reads_ = 0;
  uint32_t dbg_ncr_reads_ = 0;
  uint32_t dbg_ncr_writes_ = 0;
  uint32_t dbg_diag_reads_ = 0;
  char dbg_diag_log_[256]{};
  uint32_t ncr_dma_r32(uint32_t addr) const;
  void ncr_dma_w32(uint32_t addr, uint32_t val);
  void ncr_run_cdb();
  uint8_t ncr_reg_read(uint8_t reg);
  void ncr_reg_write(uint8_t reg, uint8_t val);
  std::vector<uint8_t> rom_;
  TargetHandler target_fn_;
  std::function<bool(int)> port_present_;
  std::function<void(int, uint32_t)> port_transfer_;
  uint32_t port_arg_ = 0;
  DmaReadFn dma_read_;
  DmaWriteFn dma_write_;
};

// Commodore A2630 68030 Accelerator Zorro II AutoConfig 4 MB RAM (Manuf 0x0202, Prod 0x51).
class A2630Card {
 public:
  void reset(bool enabled);
  bool enabled() const { return enabled_; }
  bool configured() const { return configured_; }
  uint32_t base_addr() const { return base_addr_; }

  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);
  bool mem_read8(uint32_t addr, uint8_t& val) const;
  bool mem_write8(uint32_t addr, uint8_t val);
  bool mem_read16(uint32_t addr, uint16_t& val) const;
  bool mem_write16(uint32_t addr, uint16_t val);

 private:
  bool enabled_ = false;
  bool configured_ = false;
  uint32_t base_addr_ = 0;
  std::vector<uint8_t> ram_;
};

// Commodore A2410 TIGA Graphics Card (TMS34010 GSP + 1 MB VRAM + 256-color CLUT) for A3000UX.
class A2410Tiga {
 public:
  void reset(bool enabled);
  bool enabled() const { return enabled_; }
  bool configured() const { return configured_; }
  uint32_t base_addr() const { return base_addr_; }

  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);
  bool mem_read8(uint32_t addr, uint8_t& val);
  bool mem_write8(uint32_t addr, uint8_t val);
  bool mem_read16(uint32_t addr, uint16_t& val);
  bool mem_write16(uint32_t addr, uint16_t val);

  int width() const { return width_; }
  int height() const { return height_; }
  int disp_w() const { return width_; }
  int disp_h() const { return height_; }
  const std::vector<uint8_t>& vram() const { return vram_; }
  void set_clut(uint8_t idx, uint8_t r, uint8_t g, uint8_t b);
  void render_argb(std::vector<uint32_t>& out) const;

 private:
  bool enabled_ = false;
  bool configured_ = false;
  uint32_t base_addr_ = 0;
  uint16_t cfg_hi_ = 0;
  uint8_t cfg_lo_ = 0;
  uint32_t hst_addr_ = 0;
  uint16_t hst_ctl_ = 0x0100;  // TMS34010 host interface increment-on-read/write
  int width_ = 1024;
  int height_ = 768;
  std::vector<uint8_t> vram_;
  uint32_t clut_[256]{};
};

// Generic Zorro II AutoConfig Fast RAM Card (supports 512 KB, 1 MB, 1.5 MB, 2 MB, 4 MB, 8 MB).
// Used for Micron Amiga Memory 1000 (2 MB), GargantuaRAM (1/1.5/2/4/8 MB), Micron A500 (2 MB),
// PP&S EXP-8000+ (2/4/8 MB), Commodore A2052 (2 MB), and Commodore A2058 (2/4/8 MB).
class Zorro2RamCard {
 public:
  void reset(bool enabled, uint32_t size_kb, uint16_t manuf_id = 0x0202, uint8_t prod_id = 0x0A);
  bool enabled() const { return enabled_; }
  bool configured() const { return next_unit_ >= unit_count_; }
  uint32_t size_kb() const { return total_kb_; }
  uint16_t manuf_id() const { return manuf_id_; }
  uint8_t prod_id() const { return prod_id_; }
  uint32_t base_addr(int unit = 0) const { return (unit >= 0 && unit < 2) ? units_[unit].base : 0; }

  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);
  bool mem_read8(uint32_t addr, uint8_t& val) const;
  bool mem_write8(uint32_t addr, uint8_t val);
  bool mem_read16(uint32_t addr, uint16_t& val) const;
  bool mem_write16(uint32_t addr, uint16_t val);

 private:
  struct Unit {
    uint32_t base = 0;
    uint32_t size_bytes = 0;
    uint8_t er_type = 0xE6;
    bool configured = false;
    std::vector<uint8_t> ram;
  };
  bool enabled_ = false;
  uint32_t total_kb_ = 0;
  uint16_t manuf_id_ = 0x0202;
  uint8_t prod_id_ = 0x0A;
  int unit_count_ = 0;
  int next_unit_ = 0;
  Unit units_[2]{};
};

// Commodore A2232 7-Port Intelligent Serial Interface Board (Manuf 0x0202, Prod 0x46 = 70, 64 KB Zorro II).
// Features 16 KB shared 65CE02 SRAM ($0000..$3FFF), 65CE02 reset/start strobes, and host
// serial-to-file / file-to-serial mapping across 7 serial channels.
class A2232Serial {
 public:
  void reset(bool enabled);
  bool enabled() const { return enabled_; }
  bool configured() const { return configured_; }
  uint32_t base_addr() const { return base_addr_; }
  bool cpu_running() const { return cpu_running_; }

  void set_output_file(const std::string& path);
  const std::string& output_file() const { return out_path_; }
  bool set_input_file(const std::string& path);
  const std::string& input_file() const { return in_path_; }
  void queue_rx_data(const std::string& bytes);
  const std::string& tx_buffer() const { return tx_buf_; }
  size_t rx_available() const { return rx_pos_ < rx_buf_.size() ? (rx_buf_.size() - rx_pos_) : 0; }

  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);
  bool mem_read8(uint32_t addr, uint8_t& val);
  bool mem_write8(uint32_t addr, uint8_t val);
  bool mem_read16(uint32_t addr, uint16_t& val);
  bool mem_write16(uint32_t addr, uint16_t val);

 private:
  void emit_tx_byte(uint8_t b);
  uint8_t pop_rx_byte();

  bool enabled_ = false;
  bool configured_ = false;
  bool cpu_running_ = false;
  uint32_t base_addr_ = 0;
  std::vector<uint8_t> sram_;  // 16 KB shared SRAM ($0000..$3FFF)
  std::string out_path_;
  std::string in_path_;
  std::string tx_buf_;
  std::vector<uint8_t> rx_buf_;
  size_t rx_pos_ = 0;
};

// Phase 5 CyberStorm PPC: PowerPC 604e RISC Co-Processor (150 / 180 / 200 / 233 MHz)
// + $F60000 Dual-Processor Mailbox, Doorbell Interrupt, and Bus Bridge Controller.
class Ppc604e {
 public:
  using MemRead8Fn = std::function<uint8_t(uint32_t addr)>;
  using MemWrite8Fn = std::function<void(uint32_t addr, uint8_t val)>;

  static constexpr uint32_t kPvr604e = 0x00090204u;  // PowerPC 604e v2.4 (CyberStorm PPC)
  static constexpr uint32_t kPvr603e = 0x00060103u;  // PowerPC 603e v1.3 (Blizzard PPC)

  void reset(bool enabled, int clock_mhz = 200, bool is_603e = false);
  bool enabled() const { return enabled_; }
  bool is_603e() const { return is_603e_; }
  const char* cpu_name() const { return is_603e_ ? "603e" : "604e"; }
  bool running() const { return enabled_ && running_ && !halted_; }
  bool halted() const { return halted_; }
  int clock_mhz() const { return clock_mhz_; }
  int mhz() const { return clock_mhz_; }
  void set_clock_mhz(int mhz);

  void set_memory_callbacks(MemRead8Fn rd, MemWrite8Fn wr) {
    mem_read8_ = std::move(rd);
    mem_write8_ = std::move(wr);
  }
  void set_bus_callbacks(MemRead8Fn rd, MemWrite8Fn wr) {
    set_memory_callbacks(std::move(rd), std::move(wr));
  }

  // Execute one or N PowerPC 604e instructions.
  void step();
  void step(int count) { run_instructions(count); }
  void run_instructions(int count);

  // $F60000..$F600FF 68k <-> PowerPC 604e Mailbox & Control Register Aperture
  bool bridge_read8(uint32_t addr, uint8_t& val) const;
  bool bridge_write8(uint32_t addr, uint8_t val);
  bool m68k_irq_pending() const { return enabled_ && ((irq_stat_ & 0x02u) != 0) && ((irq_ena_ & 0x02u) != 0); }
  bool irq_to_68k() const { return m68k_irq_pending(); }

  uint32_t read32(uint32_t addr) const;
  void write32(uint32_t addr, uint32_t val);
  uint16_t read16(uint32_t addr) const;
  void write16(uint32_t addr, uint16_t val);
  uint8_t read8(uint32_t addr) const;
  void write8(uint32_t addr, uint8_t val);

  // Architectural registers
  uint32_t gpr[32]{};
  double fpr[32]{};
  uint32_t pc = 0xFFF00100u;
  uint32_t lr = 0;
  uint32_t ctr = 0;
  uint32_t cr = 0;
  uint32_t xer = 0;
  uint32_t fpscr = 0;
  uint32_t msr = 0x00000040u;
  uint32_t pvr = kPvr604e;
  uint32_t hid0 = 0x0000C000u;  // I-cache + D-cache enabled (32 KB + 32 KB)
  uint32_t hid1 = 0x50000000u;  // PLL multiplier
  uint32_t srr0 = 0;
  uint32_t srr1 = 0;
  uint32_t sprg[4]{};
  uint32_t sdr1 = 0;
  uint32_t dar = 0;
  uint32_t dsisr = 0;
  uint32_t dec = 0xFFFFFFFFu;
  uint64_t tb = 0;
  uint64_t insns_executed = 0;

  uint32_t mailbox(int idx) const { return (idx >= 0 && idx < 8) ? mbox_[idx] : 0; }
  void set_mailbox(int idx, uint32_t v) { if (idx >= 0 && idx < 8) mbox_[idx] = v; }

 private:
  void update_cr0(int32_t res);
  void set_cr_field(int field, uint8_t nib);
  uint8_t get_cr_field(int field) const;
  bool eval_branch_cond(uint8_t bo, uint8_t bi);

  bool enabled_ = false;
  bool is_603e_ = false;
  bool running_ = false;
  bool halted_ = false;
  int clock_mhz_ = 200;
  uint32_t entry_pc_ = 0x08000000u;
  uint32_t mbox_[8]{};
  uint8_t ctrl_ = 0x01u;  // Bit 0: RESET, Bit 1: RUN, Bit 7: PPC604E_PRESENT
  uint8_t irq_stat_ = 0;  // Bit 0: 68k->PPC doorbell, Bit 1: PPC->68k doorbell
  uint8_t irq_ena_ = 0x03u;
  uint32_t reserve_addr_ = 0;
  bool reserve_valid_ = false;
  MemRead8Fn mem_read8_;
  MemWrite8Fn mem_write8_;
};

// Phase 5 CyberVision PPC Graphics Card (3Dlabs Permedia 2 + 230 MHz RAMDAC + 8 MB 64-bit SGRAM)
// Attaches to the local high-speed PCI expansion slot of the CyberStorm Mk III and CyberStorm PPC.
class CyberVisionPpc {
 public:
  static constexpr uint32_t kVramSize = 8u * 1024u * 1024u;     // 8 MB 64-bit SGRAM
  static constexpr uint32_t kApertureBe = 0xE0000000u;          // Big-Endian linear framebuffer ($E0000000..$E07FFFFF)
  static constexpr uint32_t kApertureLe = 0xE0800000u;          // Byte-swapped aperture ($E0800000..$E0FFFFFF)
  static constexpr uint32_t kMmioBase = 0xEF000000u;            // Permedia 2 MMIO registers ($EF000000..$EF01FFFF)
  static constexpr uint32_t kBridgeMmioBase = 0x00F00000u;      // 24-bit bridge discovery/control window

  void reset(bool enabled);
  bool enabled() const { return enabled_; }
  bool rtg_active() const { return enabled_ && rtg_enabled_; }
  void set_rtg_active(bool on) { rtg_enabled_ = on; }
  bool has_vram_pixels() const { return vram_written_; }
  void set_vram_written(bool on) { vram_written_ = on; }

  int width() const { return width_; }
  int height() const { return height_; }
  int disp_w() const { return width_; }
  int disp_h() const { return height_; }
  int bpp() const { return bpp_; }
  uint32_t screen_base() const { return screen_base_; }
  uint32_t stride() const { return stride_; }
  void set_mode(int width, int height, int bpp, uint32_t base = 0);
  void set_byte_swap(bool on) { byte_swap_ = on; }
  bool byte_swap() const { return byte_swap_; }
  void set_yuv422(bool on) { yuv422_ = on; }
  bool yuv422() const { return yuv422_; }
  void set_clut(uint8_t idx, uint8_t r, uint8_t g, uint8_t b);
  uint32_t clut(uint8_t idx) const { return clut_[idx]; }

  const std::vector<uint8_t>& vram() const { return vram_; }
  std::vector<uint8_t>& vram() { return vram_; }

  bool mem_read8(uint32_t addr, uint8_t& val);
  bool mem_write8(uint32_t addr, uint8_t val);
  bool mem_read16(uint32_t addr, uint16_t& val);
  bool mem_write16(uint32_t addr, uint16_t val);
  uint32_t reg_read32(uint32_t reg_off) const;
  void reg_write32(uint32_t reg_off, uint32_t val);

  // Hardware 2D/3D Permedia 2 operations
  void fill_rect(int x, int y, int w, int h, uint32_t color);
  void blit_rect(int src_x, int src_y, int dst_x, int dst_y, int w, int h);
  void render_argb(std::vector<uint32_t>& out) const;

 private:
  void exec_permedia2_render(uint32_t cmd);

  bool enabled_ = false;
  bool rtg_enabled_ = false;
  bool vram_written_ = false;
  int width_ = 800;
  int height_ = 600;
  int bpp_ = 32;  // 8, 15, 16, 24, or 32
  bool byte_swap_ = false;
  bool yuv422_ = false;
  uint32_t screen_base_ = 0;
  uint32_t stride_ = 800 * 4;
  uint8_t dac_widx_ = 0;
  uint8_t dac_ridx_ = 0;
  uint8_t dac_comp_ = 0;
  uint8_t dac_rgb_[3]{};
  uint32_t clut_[256]{};
  std::vector<uint8_t> vram_;

  // Permedia 2 2D/3D Drawing Engine registers
  int32_t pm2_xdom_ = 0;
  int32_t pm2_dxdom_ = 0;
  int32_t pm2_xsub_ = 0;
  int32_t pm2_dxsub_ = 0;
  int32_t pm2_y_ = 0;
  int32_t pm2_dy_ = 1;
  int32_t pm2_count_ = 0;
  uint32_t pm2_block_color_ = 0;
  uint32_t pm2_fb_data_ = 0;
  int32_t pm2_src_offset_ = 0;
  uint32_t pm2_video_ctrl_ = 0x00000001u;
  uint32_t pm2_int_ena_ = 0;
  uint32_t pm2_int_flags_ = 0;
  uint8_t reg_latch_[4]{};
};

// ============================================================================
// Unified Retargetable Graphics (RTG) Card Emulation (All 26 Cards from
// https://amiga.resource.cx/dir/rtg)
// ============================================================================
enum class RtgCardId : int {
  None = 0,
  Ameristar1600Gx = 1,             // Ameristar 1600GX (Zorro III, A3000/A4000, 1053/20, Weitek 91460, 2 MB)
  ArMaxOmniBus = 2,                // ArMax oMniBus (Zorro II + ISA, A2000/A3000/A4000, 2181/0, ET4000AX, 1 MB)
  AteoPixel64 = 3,                 // Atéo Concepts Pixel 64 (A1200 AtéoBus, A1200, 2026/254, GD5434, 2 MB)
  CommodoreA2410 = 4,              // Commodore A2410 (Zorro II, A2000/A3000/A4000, 1030/0, TMS34010, 2 MB)
  DkbInferno = 5,                  // DKB Inferno (WildFire PCI / Zorro, A2000/A3000/A4000, 2012/19, GD5446, 4 MB)
  DkbTalon = 6,                    // DKB The Talon (Zorro II, A2000/A3000/A4000, 2012/18, S3 86C911, 2 MB)
  GvpEgs110_24 = 7,                // GVP EGS 110/24 (GVP Combo / Zorro II/III, A2000/A3000/A4000, 2017/255, G364, 4/8 MB)
  GvpEgs28_24Spectrum = 8,         // GVP EGS 28/24 Spectrum (Zorro II/III, A2000/A3000/A4000, 2193/1, GD5428, 2 MB)
  HelfrichPiccolo = 9,             // Helfrich Piccolo (Zorro II/III, A2000/A3000/A4000, 2195/5, GD5426, 2 MB)
  HelfrichPiccoloSd64 = 10,        // Helfrich Piccolo SD64 (Zorro II/III, A2000/A3000/A4000, 2195/10, GD5434, 4 MB)
  HelfrichRainbow3 = 11,           // Helfrich Rainbow III (Zorro III, A3000/A4000, 2145/33, INMOS G365, 4 MB)
  MacroSystemAltais = 12,          // MacroSystem Altais (DraCoBus / Zorro III, A3000/A4000, 18260/19, NCR 77C32BLT, 4 MB)
  MacroSystemRetinaZ2 = 13,        // MacroSystem Retina Z2 (Zorro II, A2000/A3000/A4000, 18260/6, NCR 77C22E+, 4 MB)
  MacroSystemRetinaBltZ3 = 14,     // MacroSystem Retina BLT Z3 (Zorro III, A3000/A4000, 18260/16, NCR 77C32BLT, 4 MB)
  AlineaPVision = 15,              // Alinea / Oliver Achten P-Vision (PCMCIA HDMI RTG, A600/A1200, 2588/1, FPGA, 4 MB)
  Phase5BlizzardVisionPpc = 16,    // Phase 5 BlizzardVision PPC (A1200 Blizzard PPC Local PCI, 8512/68, Permedia 2, 8 MB)
  Phase5CyberVision64 = 17,        // Phase 5 CyberVision 64 (Zorro III, A3000/A4000, 8512/34, S3 Trio64, 4 MB)
  Phase5CyberVision64_3d = 18,     // Phase 5 CyberVision 64/3D (Zorro II/III, A2000/A3000/A4000, 8512/67, S3 ViRGE, 4 MB)
  Phase5CyberVision64_3dProto = 19,// Phase 5 CyberVision 64/3D Prototype (Zorro II/III, A2000/A3000/A4000, 8512/67, 4 MB)
  Phase5CyberVisionPpc = 20,       // Phase 5 CyberVision PPC (A3000/A4000 CyberStorm Local PCI, 8512/68, Permedia 2, 8 MB)
  VillageTronicPicasso2 = 21,      // Village Tronic Picasso II (Zorro II, A2000/A3000/A4000, 2167/11, GD5426, 2 MB)
  VillageTronicPicasso2Plus = 22,  // Village Tronic Picasso II+ (Zorro II, A2000/A3000/A4000, 2167/11, GD5428, 2 MB)
  VillageTronicPicasso4 = 23,      // Village Tronic Picasso IV (Zorro II/III, A2000/A3000/A4000, 2167/24, GD5446, 4 MB)
  XPertDomino = 24,                // X-Pert / Village Tronic Domino (Zorro II, A2000/A3000/A4000, 2167/1, ET4000, 1 MB)
  XPertMerlin = 25,                // X-Pert / ProDev Merlin (Zorro II/III, A2000/A3000/A4000, 2117/4, ET4000/W32, 4 MB)
  XPertVisiona = 26,               // X-Pert / Viona Visiona (Zorro II, A2000/A3000/A4000, 2117/1, IMS G300C, 4 MB)
  ApolloVampireV4Saga = 27,        // Apollo Team Vampire V4 Super AGA (SAGA) (A500/A600/A1200/A1500/A2000/A3000/A4000, 5016/1, 68080 + SAGA, 16 MB)
  MatayPrometheusVoodoo3 = 28,     // Matay Prometheus Zorro III PCI Bridge + 3dfx Voodoo 3 3000 PCI (A3000/A4000/A1200+Z3i, 44359/1, 16 MB, Warp3D/PPC)
  MntZz9000 = 29,                  // MNT ZZ9000 (Zynq-7020 FPGA + Dual ARM Cortex-A9 + RTG + Scandoubler + Ethernet + USB + RAM + ZZ9000AX Audio, 28014/3,4)
  PiStormVideoCore = 30,           // PiStorm / Emu68 Broadcom VideoCore IV HDMI RTG (RPi 3A+ 2GB, VideoCore.card / pigfx020.card, 5195/1, 16 MB)
  VoodooBansheePci = 31,           // 3dfx Voodoo Banshee PCI (16 MB SGRAM @ 100 MHz, 128-bit 2D/3D Banshee, PCI 0x121A:0x0003, Voodoo.card + Warp3D)
  Voodoo3_2000Pci = 32,            // 3dfx Voodoo 3 2000 PCI (16 MB SDRAM @ 143 MHz, 300 MHz RAMDAC, PCI 0x121A:0x0005, Subsys 0x0036, Voodoo.card + Warp3D)
  Voodoo4_4500Pci = 33,            // 3dfx Voodoo 4 4500 PCI (32 MB SDRAM @ 166 MHz, Single VSA-100 Napalm, 32-bit 3D, 2x FSAA, PCI 0x121A:0x0009, W3D_Napalm)
  Voodoo5_5500Pci = 34,            // 3dfx Voodoo 5 5500 PCI (64 MB SDRAM @ 166 MHz, Dual VSA-100 Napalm SLI, 4x RGSSAA, PCI 0x121A:0x0009, W3D_Napalm)
  WinUaeGfx = 35,                  // WinUAE Built-In RTG (UAEGFX Zorro II / Zorro III, 2011/96, uaegfx.card / Picasso96, 16..64 MB)
  Count = 36
};

// Bus compatibility class for RTG cards:
// 1 = Zorro II (A1500, A2000, A2500, A3000, A4000)
// 2 = Zorro II / Zorro III Auto-Sensing (A1500/A2000/A2500 in Z2, A3000/A4000 in Z3)
// 3 = Zorro III / A3000-A4000 Local (A3000, A4000 only)
// 4 = A1200 Local / AtéoBus / Blizzard PPC (A1200, A1200HD only)
// 5 = A600 / A1200 PCMCIA (A600, A600HD, A1200, A1200HD only)
// 6 = Apollo Vampire V4 Super AGA (SAGA) (A500/A500+, A600, A1200, A1500/A2000/A2500, A3000/A3500, A4000)
// 7 = MNT ZZ9000 Zorro II / Zorro III Auto-Sensing + A500/A500+ Side Slot via ZZ9500CX
// 8 = PiStorm / Emu68 Broadcom VideoCore IV HDMI RTG (All Amiga Models)
// 9 = 3dfx Voodoo PCI Graphics Card on PCI Expansion Busboard (Prometheus / Mediator 1200/3000D/4000D / G-REX 1200/4000D / MicroniK Z-3i)
struct RtgCardInfo {
  int id;
  const char* slug;
  const char* name;
  const char* manufacturer;
  int year;
  const char* chipset;
  const char* bus_desc;
  int bus_class;
  uint16_t manuf_id;
  uint8_t prod_id_z2;
  uint8_t prod_id_z3;
  int default_vram_mb;
  int max_vram_mb;
  const char* driver_adf;
  const char* manual_txt;
  const char* manual_pdf;
  const char* rom_file;
};

class RtgCard {
 public:
  static constexpr int kCardCount = 35;
  static constexpr uint32_t kDefaultLinearBase = 0x40000000u;
  static constexpr uint32_t kDefaultMmioBase = 0x40800000u;

  static const RtgCardInfo* card_info(int card_id);
  static bool is_compatible(int card_id, bool is_a600, bool is_a1200, bool is_z2_box, bool is_z3_box,
                            bool is_a500_series = false);

  void reset(int card_id, int vram_mb, bool z3_bus_available, std::vector<uint8_t> rom = {});
  bool enabled() const { return card_id_ >= 1 && card_id_ <= kCardCount; }
  int card_id() const { return card_id_; }
  const RtgCardInfo* info() const { return card_info(card_id_); }
  bool configured() const { return configured_; }
  bool is_z3_mode() const { return z3_mode_; }
  uint16_t manuf_id() const { return manuf_id_; }
  uint8_t prod_id() const { return prod_id_; }
  uint32_t base_addr() const { return base_addr_; }
  uint32_t linear_base() const { return kDefaultLinearBase; }
  uint32_t mmio_base() const { return kDefaultMmioBase; }
  uint32_t vram_bytes() const { return static_cast<uint32_t>(vram_.size()); }
  int vram_mb() const { return static_cast<int>(vram_.size() / (1024u * 1024u)); }
  const std::vector<uint8_t>& rom() const { return rom_; }

  bool rtg_active() const { return enabled() && rtg_enabled_; }
  void set_rtg_active(bool on) { rtg_enabled_ = on; }
  bool has_vram_pixels() const { return vram_written_; }
  void set_vram_written(bool on) { vram_written_ = on; }
  bool hw_cursor_enabled() const { return hw_cursor_en_; }
  void set_hw_cursor_enabled(bool on) { hw_cursor_en_ = on; }
  void set_cursor_pos(int x, int y) { cur_x_ = x; cur_y_ = y; }
  void set_cursor_fg(uint32_t rgb) { cur_fg_ = 0xFF000000u | (rgb & 0x00FFFFFFu); }

  int width() const { return width_; }
  int height() const { return height_; }
  int disp_w() const { return width_; }
  int disp_h() const { return height_; }
  int bpp() const { return bpp_; }
  uint32_t stride() const { return stride_; }
  uint32_t screen_base() const { return screen_base_; }

  void set_mode(int width, int height, int bpp, uint32_t base = 0);
  void set_byte_swap(bool on) { byte_swap_ = on; }
  bool byte_swap() const { return byte_swap_; }
  void set_yuv422(bool on) { yuv422_ = on; }
  bool yuv422() const { return yuv422_; }
  void set_clut(uint8_t idx, uint8_t r, uint8_t g, uint8_t b);
  uint32_t clut(uint8_t idx) const { return clut_[idx]; }

  const std::vector<uint8_t>& vram() const { return vram_; }
  std::vector<uint8_t>& vram() { return vram_; }

  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);

  bool mem_read8(uint32_t addr, uint8_t& val);
  bool mem_write8(uint32_t addr, uint8_t val);
  bool mem_read16(uint32_t addr, uint16_t& val);
  bool mem_write16(uint32_t addr, uint16_t val);
  uint32_t reg_read32(uint32_t reg_off) const;
  void reg_write32(uint32_t reg_off, uint32_t val);

  // Hardware 2D Blitter & 3dfx Voodoo Banshee / Voodoo3 Avenger / VSA-100 Napalm Warp3D 3D Triangle Rasterizer
  void fill_rect(int x, int y, int w, int h, uint32_t color);
  void blit_rect(int src_x, int src_y, int dst_x, int dst_y, int w, int h);
  void invert_rect(int x, int y, int w, int h);
  void draw_line(int x0, int y0, int x1, int y1, uint32_t color);
  void draw_triangle(int x0, int y0, uint32_t c0, int x1, int y1, uint32_t c1,
                     int x2, int y2, uint32_t c2, bool gouraud);
  void render_argb(std::vector<uint32_t>& out) const;
  uint32_t w3d_triangles_drawn() const { return w3d_triangles_; }
  uint32_t voodoo_swap_count() const { return voodoo_swap_count_; }
  bool is_voodoo_pci() const {
    return card_id_ == static_cast<int>(RtgCardId::MatayPrometheusVoodoo3) ||
           card_id_ == static_cast<int>(RtgCardId::VoodooBansheePci) ||
           card_id_ == static_cast<int>(RtgCardId::Voodoo3_2000Pci) ||
           card_id_ == static_cast<int>(RtgCardId::Voodoo4_4500Pci) ||
           card_id_ == static_cast<int>(RtgCardId::Voodoo5_5500Pci);
  }
  bool is_winuae_gfx() const {
    return card_id_ == static_cast<int>(RtgCardId::WinUaeGfx);
  }
  uint16_t pci_vendor_id() const;
  uint16_t pci_device_id() const;
  uint16_t pci_subsys_id() const;

 private:
  void exec_blitter_cmd(uint32_t cmd);
  void exec_warp3d_cmd(uint32_t cmd);

  int card_id_ = 0;
  bool z3_mode_ = false;
  bool configured_ = false;
  bool rtg_enabled_ = false;
  bool vram_written_ = false;
  bool hw_cursor_en_ = false;
  uint16_t manuf_id_ = 0;
  uint8_t prod_id_ = 0;
  uint8_t er_type_ = 0xC1;
  uint8_t er_flags_ = 0x00;
  uint16_t cfg_hi_ = 0;
  uint8_t cfg_lo_ = 0;
  uint32_t base_addr_ = 0;
  uint32_t z2_window_size_ = 0x200000u;
  int width_ = 800;
  int height_ = 600;
  int bpp_ = 32;
  bool byte_swap_ = false;
  bool yuv422_ = false;
  uint32_t screen_base_ = 0;
  uint32_t stride_ = 800 * 4;
  uint8_t clut_idx_ = 0;
  uint32_t clut_[256]{};
  int blt_src_x_ = 0;
  int blt_src_y_ = 0;
  int blt_dst_x_ = 0;
  int blt_dst_y_ = 0;
  int blt_w_ = 0;
  int blt_h_ = 0;
  uint32_t blt_fg_ = 0xFFFFFFFFu;
  uint32_t blt_bg_ = 0xFF000000u;
  int cur_x_ = 0;
  int cur_y_ = 0;
  uint32_t cur_fg_ = 0xFFFFFFFFu;
  uint32_t cur_bg_ = 0xFF000000u;
  uint32_t cur_pat_addr_ = 0;
  int w3d_vx_[3]{};
  int w3d_vy_[3]{};
  uint32_t w3d_vc_[3]{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
  uint32_t w3d_triangles_ = 0;
  // 3dfx Voodoo Banshee / Voodoo3 Avenger / VSA-100 Napalm 2D/3D/FBI/TMU registers
  uint32_t voodoo_pci_init0_ = 0x00000000u;
  uint32_t voodoo_vid_proc_cfg_ = 0x00000181u;
  uint32_t voodoo_clip0_min_ = 0u;
  uint32_t voodoo_clip0_max_ = (2048u << 16) | 2048u;
  uint32_t voodoo_dst_base_ = 0u;
  uint32_t voodoo_dst_fmt_ = 0x00050000u;
  uint32_t voodoo_src_base_ = 0u;
  uint32_t voodoo_cmd_ = 0u;
  uint32_t voodoo_fbz_mode_ = 0x00000331u;
  uint32_t voodoo_fbz_color_path_ = 0x08000000u;
  uint32_t voodoo_alpha_mode_ = 0u;
  uint32_t voodoo_fog_mode_ = 0u;
  uint32_t voodoo_sli_cfg_ = 0u;
  uint32_t voodoo_swap_count_ = 0u;
  uint8_t reg_latch_[4]{};
  uint16_t zz_regs_[128]{};  // MNT ZZ9000 + ZZ9000AX 16-bit hardware register bank ($0000..$00FE)
  std::vector<uint8_t> vram_;
  std::vector<uint8_t> rom_;

  uint16_t zz_reg_read16(uint32_t off) const;
  void zz_reg_write16(uint32_t off, uint16_t val);
};

// ============================================================================
// Unified Amiga Network Card Emulation (All 29 Cards from
// https://amiga.resource.cx/dir/net + MNT ZZ9000 Ethernet)
// ============================================================================
enum class NetworkCardId : int {
  None = 0,
  CommodoreA2060 = 1,          // Commodore A2060 (Zorro II, A2000/A3000/A4000, 514/9, ARCNET 2.5 Mbps, 2 KB)
  CommodoreA2065 = 2,          // Commodore A2065 (Zorro II, A2000/A3000/A4000, 514/112, Am7990 LANCE 10 Mbps, 32 KB)
  AmeristarA4066 = 3,          // Ameristar / CEI A4066 (Zorro II, A2000/A3000/A4000, 1053/10, SMSC 91C90 10 Mbps, 64 KB)
  CommodoreA560 = 4,           // Commodore A560 (A500 Side Port, A500/A500+, 514/32, ARCNET 2.5 Mbps + 0/512K/1M RAM, 2 KB)
  AmeristarArcnet = 5,         // Ameristar AA2000 Arcnet (Zorro II, A2000/A3000/A4000, 1053/9, ARCNET 2.5 Mbps, 2 KB)
  AmeristarEthernet = 6,       // Ameristar AE2000 Ethernet (Zorro II, A2000/A3000/A4000, 1053/1, Am7990 LANCE, 32 KB)
  HydraAmigaNetPcmcia = 7,     // Hydra AmigaNet PCMCIA (PCMCIA, A600/A1200, NE2000 10Base2, 16 KB, hydrapcm.device)
  HydraAmigaNet2000 = 8,       // Hydra AmigaNet Z2 (Zorro II, A2000/A3000/A4000, 2121/1, DP8390 10 Mbps, 16 KB, hydra.device)
  HydraAmigaNet500 = 9,        // Hydra AmigaNet 500 (A500 Side Port, A500/A500+, 2121/1, DP8390 10 Mbps, 16 KB, hydra.device)
  GvpANet = 10,                // GVP ANet (A500 Side / Zorro II, A500/A2000/A3000/A4000, 2121/1, DP8390 10 Mbps, 16 KB)
  NationalAmigaApNet = 11,     // National Amiga APNet (PCMCIA, A600/A1200, NE2000 10 Mbps, 16 KB, cnet.device)
  VillageTronicAriadne = 12,   // Village Tronic Ariadne (Zorro II, A2000/A3000/A4000, 2167/201, Am7990 LANCE, 32 KB)
  VillageTronicAriadne2 = 13,  // Village Tronic Ariadne II (Zorro II, A2000/A3000/A4000, 2167/202, RTL8019AS, 32 KB)
  NineTilesCal032 = 14,        // Nine Tiles CAL 032 AmigaLink (Zorro II, A2000/A3000, 2088/32, Z80 + Superlink 1.5 Mbps, 8 KB)
  NineTilesCal042 = 15,        // Nine Tiles CAL 042 AmigaLink (A500 Side Port, A500/A500+, 2088/42, Z80 + Superlink, 8 KB)
  ZeusConneXion = 16,          // Zeus ConneXion (Zorro II, A2000/A3000/A4000, 2189/1 or 514/112, Am7990 LANCE, 32 KB)
  PpsDoubleTalk2000 = 17,      // PP&S DoubleTalk Z2 (Zorro II, A2000/A3000/A4000, 756/2, 68000+Z8530 AppleTalk, 32 KB)
  PpsDoubleTalk500 = 18,       // PP&S DoubleTalk 500 (A500 Side Port, A500/A500+, 756/2, 68000+Z8530 AppleTalk, 32 KB)
  AsdgEb920 = 19,              // ASDG EB920 / LAN Rover (Zorro II, A2000/A3000/A4000, 1023/254, DP8390 10 Mbps, 32 KB)
  DigiFeXInteract = 20,        // DigiFeX Interact (A500 Side / Zorro II, A500/A2000/A3000/A4000, 1048/1, AppleTalk, 16 KB)
  NationalAmigaNimiq = 21,     // National Amiga Nimiq (PCMCIA, A600/A1200, NE2000 10BaseT/2, 16 KB, cnet.device)
  E3bNorway = 22,              // E3B Norway (Zorro II / Highway, A2000/A3000/A4000, 3643/20, RTL8019AS 10BaseT, 16 KB)
  RmfQuickNet = 23,            // RMF QuickNet 500 & 2000 (A500 Side / Zorro II, A500/A2000/A3000/A4000, 2011/2, MB86950, 64 KB)
  RmfQuickNet1200 = 24,        // RMF QuickNet 1200 (A1200 Trapdoor, A1200, 2011/12, MB86950 + 0..8 MB RAM + FPU, 128 KB)
  KatoUnity = 25,              // Kato Unity / Unity-Net 10/100 (Zorro II, A2000/A3000/A4000, 2145/128, 10/100BaseTX, 16 KB)
  ICompXSurf = 26,             // Individual Computers X-Surf (Zorro II, A2000/A3000/A4000, 4626/23, RTL8019AS + IDE, 16 KB)
  ICompXSurf100 = 27,          // Individual Computers X-Surf 100 (Zorro II/III, A2000/A3000/A4000, 4626/100, AX88796 100 Mbps, 16 KB)
  ICompXSurf2 = 28,            // Individual Computers X-Surf 2 (Zorro II, A2000/A3000/A4000, 4626/23, RTL8019AS + IDE, 16 KB)
  ICompXSurf3 = 29,            // Individual Computers X-Surf 3 (Zorro II, A2000/A3000/A4000, 4626/23, RTL8019AS + IDE, 16 KB)
  MntZz9000Net = 30,           // MNT ZZ9000 100BASE-TX Ethernet (A500 ZZ9500CX / Zorro II / Zorro III, 28014/3,4, ZZ9000Net.device)
  PiStormRpiWifi = 31,         // PiStorm Raspberry Pi 3A+ BCM43455 Dual-Band 802.11ac WiFi (All Amigas, 5195/3, wifipi.device / pi-net.device)
  Count = 32
};

// Bus compatibility class for Network cards:
// 1 = Zorro II (A1500, A2000, A2500, A3000, A4000)
// 2 = Zorro II / Zorro III Auto-Sensing (A1500/A2000/A2500 in Z2, A3000/A4000 in Z3)
// 3 = A500 / A500+ Side Expansion Port Only
// 4 = A500 / A500+ Side Expansion OR Zorro II (A500, A500+, A1500, A2000, A2500, A3000, A4000)
// 5 = A600 / A1200 PCMCIA Slot (A600, A600HD, A1200, A1200HD)
// 6 = A1200 Trapdoor Slot Only (A1200, A1200HD)
struct NetworkCardInfo {
  int id;
  const char* slug;
  const char* name;
  const char* manufacturer;
  int year;
  const char* controller;
  const char* bus_desc;
  int bus_class;
  uint16_t manuf_id;
  uint8_t prod_id;
  int buffer_kb;
  int speed_kbps;  // e.g. 10000 = 10 Mbps, 100000 = 100 Mbps, 2500 = 2.5 Mbps ARCNET, 230 = AppleTalk
  const char* sana2_device;
  const char* driver_adf;
  const char* manual_txt;
  const char* manual_pdf;
  const char* rom_file;
};

class NetworkCard {
 public:
  static constexpr int kCardCount = 31;

  NetworkCard() = default;
  ~NetworkCard();
  NetworkCard(const NetworkCard&) = delete;
  NetworkCard& operator=(const NetworkCard&) = delete;

  static const NetworkCardInfo* card_info(int card_id);
  static bool is_compatible(int card_id, bool is_a500, bool is_a600, bool is_a1200, bool is_z2_box, bool is_z3_box);

  void reset(int card_id, bool z3_bus_available, bool a2065_emu_jumper = false, std::vector<uint8_t> rom = {});
  bool enabled() const { return card_id_ >= 1 && card_id_ <= kCardCount; }
  int card_id() const { return card_id_; }
  const NetworkCardInfo* info() const { return card_info(card_id_); }
  bool configured() const { return configured_; }
  bool is_z3_mode() const { return z3_mode_; }
  uint16_t manuf_id() const { return manuf_id_; }
  uint8_t prod_id() const { return prod_id_; }
  uint32_t base_addr() const { return base_addr_; }
  uint32_t buffer_bytes() const { return static_cast<uint32_t>(sram_.size()); }
  int buffer_kb() const { return static_cast<int>(sram_.size() / 1024u); }
  const uint8_t* mac_address() const { return mac_; }
  void set_mac_address(const uint8_t mac[6]);
  const std::vector<uint8_t>& rom() const { return rom_; }
  bool irq() const {
    return enabled() &&
           (((csr0_ & 0x0080u) != 0 && (csr0_ & 0x0040u) != 0) ||
            ((dp_isr_ & dp_imr_) != 0));
  }

  // Automatic Host System Network Mapping (Winsock2 L2/L3 Bridge + NAT/DHCP/ARP/DNS/ICMP/UDP/TCP)
  bool host_bridged() const { return enabled() && host_bridged_; }
  uint32_t host_ip() const { return host_ip_; }
  uint32_t guest_ip() const { return guest_ip_; }
  uint32_t gateway_ip() const { return gateway_ip_; }
  uint32_t dns_ip() const { return dns_ip_; }
  uint32_t host_dns_ip() const { return host_dns_ip_; }
  uint32_t subnet_mask() const { return subnet_mask_; }
  const std::string& host_adapter_name() const { return host_adapter_; }
  std::string host_network_summary() const;
  void poll_host_network();

  uint32_t tx_packets() const { return tx_packets_; }
  uint32_t rx_packets() const { return rx_packets_; }
  const std::vector<uint8_t>& last_tx_frame() const { return last_tx_; }
  const std::vector<uint8_t>& last_rx_frame() const { return last_rx_; }

  // Transmit an Ethernet / ARCNET / AppleTalk frame (automatically routed to host network + loopback)
  void transmit_frame(const uint8_t* data, size_t len);
  void receive_frame(const uint8_t* data, size_t len);

  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);

  bool mem_read8(uint32_t addr, uint8_t& val);
  bool mem_write8(uint32_t addr, uint8_t val);
  bool mem_read16(uint32_t addr, uint16_t& val);
  bool mem_write16(uint32_t addr, uint16_t val);

 private:
  struct UdpNatEntry {
    uint16_t src_port = 0;
    uint32_t dst_ip = 0;
    uint16_t dst_port = 0;
    uintptr_t sock = ~uintptr_t(0);
    uint32_t idle_ticks = 0;
  };
  struct TcpNatEntry {
    uint16_t src_port = 0;
    uint32_t dst_ip = 0;
    uint16_t dst_port = 0;
    uintptr_t sock = ~uintptr_t(0);
    uint32_t guest_seq = 0;
    uint32_t host_seq = 0;
    bool syn_Acked = false;
    bool closed = false;
    uint32_t idle_ticks = 0;
  };

  void discover_host_network();
  void close_host_sockets();
  bool process_host_bridge_tx(const uint8_t* frame, size_t len);
  void send_l2_frame_to_guest(uint16_t ethertype, const uint8_t* payload, size_t payload_len,
                              uint8_t arc_proto = 212u);
  void send_ipv4_to_guest(uint8_t proto, uint32_t src_ip, uint32_t dst_ip,
                          const uint8_t* l4_data, size_t l4_len);
  void lance_parse_init_block();
  bool lance_service_tx_ring();
  void lance_deliver_rx_ring(const uint8_t* data, size_t len);
  uint8_t dp8390_reg_read(uint8_t reg);
  void dp8390_reg_write(uint8_t reg, uint8_t val);

  int card_id_ = 0;
  bool z3_mode_ = false;
  bool configured_ = false;
  bool host_bridged_ = false;
  uint16_t manuf_id_ = 0;
  uint8_t prod_id_ = 0;
  uint8_t er_type_ = 0xC1;
  uint8_t er_flags_ = 0x00;
  uint16_t cfg_hi_ = 0;
  uint8_t cfg_lo_ = 0;
  uint32_t base_addr_ = 0;
  uint8_t mac_[6]{0x00, 0x80, 0x10, 0x20, 0x65, 0x01};
  uint8_t gw_mac_[6]{0x52, 0x54, 0x00, 0x12, 0x34, 0x56};
  uint32_t host_ip_ = 0x7F000001u;      // Detected host IPv4 address
  uint32_t guest_ip_ = 0x0A00020Fu;     // 10.0.2.15 (Amiga IP)
  uint32_t gateway_ip_ = 0x0A000202u;   // 10.0.2.2  (Host Gateway)
  uint32_t dns_ip_ = 0x0A000203u;       // 10.0.2.3  (Virtual DNS)
  uint32_t host_dns_ip_ = 0x08080808u;  // 8.8.8.8 or host DNS
  uint32_t subnet_mask_ = 0xFFFFFF00u;  // 255.255.255.0
  uint16_t ip_id_seq_ = 0x1000u;
  std::string host_adapter_;
  uint16_t rap_ = 0;       // Am7990 LANCE Register Address Port
  uint16_t csr0_ = 0x0004; // Am7990 CSR0 (STOP=1)
  uint16_t csr1_ = 0;      // Am7990 CSR1 (IADR[15:0])
  uint16_t csr2_ = 0;      // Am7990 CSR2 (IADR[23:16])
  uint16_t csr3_ = 0;      // Am7990 CSR3 (BSWP/ACON/BCON)
  uint32_t lance_rdra_ = 0;
  uint32_t lance_tdra_ = 0;
  uint16_t lance_rlen_ = 0;
  uint16_t lance_tlen_ = 0;
  uint16_t lance_rx_idx_ = 0;
  uint8_t dp_cr_ = 0x21;   // DP8390 / RTL8019AS Command Register
  uint8_t dp_isr_ = 0x80;  // DP8390 Interrupt Status Register (RST=1)
  uint8_t dp_imr_ = 0x00;
  uint8_t dp_pstart_ = 0x40;
  uint8_t dp_pstop_ = 0x80;
  uint8_t dp_bnry_ = 0x40;
  uint8_t dp_tpsr_ = 0x00;
  uint8_t dp_tsr_ = 0x01;
  uint8_t dp_rsr_ = 0x01;
  uint8_t dp_curr_ = 0x41;
  uint8_t dp_rcr_ = 0x00;
  uint8_t dp_tcr_ = 0x00;
  uint8_t dp_dcr_ = 0x48;
  uint16_t dp_rsar_ = 0x0000;
  uint16_t dp_rbcr_ = 0x0000;
  uint8_t dp_mar_[8]{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
  uint8_t arc_id_ = 0xFE;       // ARCNET Node ID (1..255)
  uint8_t arc_status_ = 0x91;   // COM9026 Status: RI(0x80) | POR(0x10) | TA(0x01)
  uint8_t arc_intmask_ = 0x00;
  uint8_t arc_tx_page_ = 0;
  uint8_t arc_rx_page_ = 1;
  uint8_t last_tx_encap_ = 0; // 0=Ethernet II, 1=ARCNET RFC1201, 2=Raw IPv4
  uint16_t tx_len_ = 0;
  uint16_t rx_len_ = 0;
  uint32_t tx_packets_ = 0;
  uint32_t rx_packets_ = 0;
  std::vector<uint8_t> sram_;
  std::vector<uint8_t> rom_;
  std::vector<uint8_t> last_tx_;
  std::vector<uint8_t> last_rx_;
  std::vector<UdpNatEntry> udp_nat_;
  std::vector<TcpNatEntry> tcp_nat_;
};

// ============================================================================
// Unified Amiga Storage (SCSI / IDE / MFM / Floppy) Expansion Card Catalog
// (All 228 Cards from https://amiga.resource.cx/dir/scsi)
// ============================================================================

struct StorageCardInfo {
  int id;
  const char* slug;
  const char* name;
  const char* manufacturer;
  int year;
  const char* controller;
  const char* bus_desc;
  const char* amiga_models;
  uint16_t compat_mask;
  uint16_t manuf_id;
  uint8_t prod_id;
  const char* device_name;
  const char* driver_adf;
  const char* manual_txt;
  const char* manual_pdf;
  const char* install_pkg;
  const char* rom_file;
};

class StorageCard {
 public:
  static constexpr int kCardCount = 229;
  static constexpr uint16_t kCompatA1000 = 1u << 0;
  static constexpr uint16_t kCompatA500  = 1u << 1;
  static constexpr uint16_t kCompatA600  = 1u << 2;
  static constexpr uint16_t kCompatA1200 = 1u << 3;
  static constexpr uint16_t kCompatA2000 = 1u << 4;
  static constexpr uint16_t kCompatA3000 = 1u << 5;
  static constexpr uint16_t kCompatA4000 = 1u << 6;
  static constexpr uint16_t kCompatCDTV  = 1u << 7;
  static constexpr uint16_t kCompatCD32  = 1u << 8;

  static const StorageCardInfo* card_info(int card_id);
  static bool is_compatible(int card_id, bool is_a1000, bool is_a500, bool is_a600,
                            bool is_a1200, bool is_z2_box, bool is_a3000, bool is_a4000,
                            bool is_cdtv, bool is_cd32);

  void reset(int card_id, std::vector<uint8_t> rom = {}, bool z3_bus_available = false);
  bool enabled() const { return card_id_ >= 1 && card_id_ <= kCardCount; }
  int card_id() const { return card_id_; }
  const StorageCardInfo* info() const { return card_info(card_id_); }
  uint16_t manuf_id() const { return manuf_id_; }
  uint8_t prod_id() const { return prod_id_; }
  bool configured() const { return configured_; }
  bool is_z3_mode() const { return z3_mode_; }
  uint32_t base_addr() const { return base_addr_; }
  const std::vector<uint8_t>& rom() const { return rom_; }
  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);

  // Floppy / Catweasel / CD32 Disk Expansion Classification
  bool is_catweasel() const { return card_id_ >= 119 && card_id_ <= 124; }
  bool is_catweasel_z2_ide() const { return card_id_ >= 122 && card_id_ <= 124; }
  bool is_catweasel_mk3() const { return card_id_ == 121; }
  bool is_kylwalda() const { return card_id_ == 127; }
  bool is_shuffle() const { return card_id_ == 113; }
  bool is_drive_expander() const { return card_id_ == 106; }
  bool is_anticlick() const { return card_id_ == 7; }
  bool is_fwsi_cd32() const { return card_id_ == 116; }
  bool is_pure_floppy_adapter() const {
    return card_id_ == 7 || card_id_ == 106 || card_id_ == 113 || card_id_ == 116 ||
           (card_id_ >= 119 && card_id_ <= 121) || card_id_ == 127;
  }

  // Catweasel Universal Floppy Controller Multi-Format Disk Mounting & Register I/O
  // Clockport Base: $D80000..$D803FF | Zorro II / PCI MMIO Window: $E9F400..$E9F7FF
  bool mount_catweasel_disk(int unit, const std::string& path);
  void eject_catweasel_disk(int unit);
  bool catweasel_disk_inserted(int unit) const {
    return unit >= 0 && unit < 2 && cw_disks_[unit].format != CatweaselDiskFormat::None;
  }
  const CatweaselDiskInfo& catweasel_disk(int unit) const {
    return cw_disks_[(unit >= 0 && unit < 2) ? unit : 0];
  }
  std::string catweasel_status_summary(int unit = 0) const;

  bool mem_read8(uint32_t addr, uint8_t& val) const;
  bool mem_write8(uint32_t addr, uint8_t val);

 private:
  size_t cw_sector_byte_offset(int unit, uint8_t cyl, uint8_t head, uint8_t sec) const;

  int card_id_ = 0;
  uint16_t manuf_id_ = 0;
  uint8_t prod_id_ = 0;
  bool z3_mode_ = false;
  bool configured_ = false;
  uint32_t base_addr_ = 0;
  uint16_t cfg_hi_ = 0;
  uint8_t cfg_lo_ = 0;
  std::vector<uint8_t> rom_;

  // Catweasel Controller State (2 Drives: Unit 0 CW0:/MD0: and Unit 1 CW1:/MD1:)
  CatweaselDiskInfo cw_disks_[2]{};
  uint8_t cw_sel_unit_ = 0;
  uint8_t cw_cyl_[2]{0, 0};
  uint8_t cw_head_[2]{0, 0};
  uint8_t cw_sec_[2]{0, 0};
  uint8_t cw_cmd_ = 0;
  mutable uint32_t cw_fifo_pos_ = 0;
  uint8_t cw_sid_regs_[32]{};  // Catweasel Mk3 Flipper onboard MOS 6581/8580 SID registers
};

// ============================================================================
// Unified Amiga Memory Expansion Emulation (All 427 Cards from
// https://amiga.resource.cx/dir/ram)
// ============================================================================

struct RamCardInfo {
  int id;                     // 1..427
  const char* slug;
  const char* name;
  const char* manufacturer;
  int year;
  const char* summary;
  const char* bus_desc;
  const char* amiga_models;
  uint16_t compat_mask;
  uint8_t mem_type;           // 1=Chip, 2=Slow/Ranger, 3=Fast Z1, 4=Fast Z2, 5=Fast 32-bit, 6=Fast Z3, 7=Chip+Slow
  uint8_t bus_speed;          // 1=Chip/Slow 7.09MHz, 2=Zorro I 16-bit, 3=Zorro II 16-bit, 4=32-bit Fast, 5=Zorro III 32-bit
  uint32_t sizes_kb[6];       // Selectable capacities in KB
  uint32_t default_kb;        // Default capacity in KB
  uint32_t pcmcia_limit_kb;   // 0=no PCMCIA conflict, >0=disables PCMCIA when selected_kb > pcmcia_limit_kb
  bool has_fpu_socket;        // Board has 68881/68882 FPU socket
  bool has_rtc;               // Board has battery-backed RTC
  uint16_t manuf_id;
  uint8_t prod_id;
  const char* driver_adf;
  const char* manual_txt;
  const char* manual_pdf;
  const char* install_pkg;
};

class RamCard {
 public:
  static constexpr int kCardCount = 427;
  static constexpr uint16_t kCompatA1000    = 1u << 0;
  static constexpr uint16_t kCompatA500     = 1u << 1;
  static constexpr uint16_t kCompatA600     = 1u << 2;
  static constexpr uint16_t kCompatA1200    = 1u << 3;
  static constexpr uint16_t kCompatA2000    = 1u << 4;
  static constexpr uint16_t kCompatA3000    = 1u << 5;
  static constexpr uint16_t kCompatA4000    = 1u << 6;
  static constexpr uint16_t kCompatCDTV     = 1u << 7;
  static constexpr uint16_t kCompatCD32     = 1u << 8;
  static constexpr uint16_t kCompatA500Plus = 1u << 9;

  enum MemType : uint8_t {
    kMemChip        = 1,
    kMemSlow        = 2,
    kMemFastZ1      = 3,
    kMemFastZ2      = 4,
    kMemFast32      = 5,
    kMemFastZ3      = 6,
    kMemChipAndSlow = 7,
  };

  enum BusSpeed : uint8_t {
    kSpeedChipSlow = 1,
    kSpeedZorro1   = 2,
    kSpeedZorro2   = 3,
    kSpeedFast32   = 4,
    kSpeedZorro3   = 5,
    kSpeedCpuLocal = 4,
  };

  static const RamCardInfo* card_info(int card_id);
  static bool is_compatible(int card_id, bool is_a1000, bool is_a500, bool is_a500_plus,
                            bool is_a600, bool is_a1200, bool is_z2_box,
                            bool is_a3000, bool is_a4000, bool is_cdtv, bool is_cd32);
  static bool is_compatible(int card_id, bool is_a1000, bool is_a500_series,
                            bool is_a600, bool is_a1200, bool is_z2_box,
                            bool is_a3000, bool is_a4000, bool is_cdtv) {
    return is_compatible(card_id, is_a1000, is_a500_series, is_a500_series,
                         is_a600, is_a1200, is_z2_box, is_a3000, is_a4000, is_cdtv, false);
  }

  void reset(int card_id, uint32_t req_kb = 0, bool pcmcia_friendly = false,
             bool fpu_enabled = false, int fpu_mhz = 25);
  bool enabled() const { return card_id_ >= 1 && card_id_ <= kCardCount; }
  int card_id() const { return card_id_; }
  const RamCardInfo* info() const { return card_info(card_id_); }
  uint32_t size_kb() const { return size_kb_; }
  uint32_t effective_kb() const { return size_kb_; }
  uint8_t mem_type() const { return mem_type_; }
  uint8_t bus_speed() const { return bus_speed_; }
  const char* mem_type_label() const {
    switch (mem_type_) {
      case kMemChip: return "Chip RAM";
      case kMemSlow: return "Slow/Ranger RAM";
      case kMemFastZ1: return "Zorro I Fast";
      case kMemFastZ2: return "Zorro II Fast";
      case kMemFast32: return "32-bit Fast";
      case kMemFastZ3: return "Zorro III Fast";
      case kMemChipAndSlow: return "Chip+Slow RAM";
      default: return "Fast RAM";
    }
  }
  bool conflicts_with_pcmcia() const {
    return enabled() && pcmcia_limit_kb_ > 0 && size_kb_ > pcmcia_limit_kb_;
  }
  bool blocks_pcmcia() const { return conflicts_with_pcmcia(); }
  bool fpu_active() const { return enabled() && fpu_enabled_; }
  int fpu_mhz() const { return fpu_mhz_; }
  bool rtc_active() const { return enabled() && has_rtc_; }
  uint16_t manuf_id() const { return manuf_id_; }
  uint8_t prod_id() const { return prod_id_; }
  bool configured() const { return configured_; }
  uint32_t base_addr() const { return base_addr_; }
  void set_z3_ram_fallback(uint32_t kb, uint16_t manuf = 0x0202u, uint8_t prod = 0x0Au);
  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);

 private:
  int card_id_ = 0;
  uint32_t size_kb_ = 0;
  uint32_t pcmcia_limit_kb_ = 0;
  uint8_t mem_type_ = 0;
  uint8_t bus_speed_ = 0;
  bool fpu_enabled_ = false;
  int fpu_mhz_ = 25;
  bool has_rtc_ = false;
  uint16_t manuf_id_ = 0;
  uint8_t prod_id_ = 0;
  bool z3_autoconfig_ = false;
  bool configured_ = false;
  uint32_t base_addr_ = 0;
  uint16_t cfg_hi_ = 0;
  uint8_t cfg_lo_ = 0;
};

// ============================================================================
// Unified Amiga Audio / Sampler / MIDI Expansion Emulation (All 134 Cards from
// https://amiga.resource.cx/dir/audio)
// ============================================================================

struct AudioCardInfo {
  int id;                     // 1..134
  const char* slug;
  const char* name;
  const char* manufacturer;
  int year;
  const char* chip_name;
  const char* bus_desc;
  const char* amiga_models;
  uint16_t compat_mask;
  uint8_t chip_type;          // 1=CS4231/AD1848, 2=DSP56002, 3=ADSP2105/TMS320, 4=MPEG/SPDIF, 5=Synth/OPL3/Proteus, 6=ParSampler, 7=SerMIDI, 8=AnalogEQ
  uint8_t bus_type;           // 1=Parallel, 2=Serial, 3=Par+Ser, 4=Zorro II, 5=Zorro III, 6=ClockPort, 7=PCMCIA, 8=SideSlot, 9=Special
  bool has_midi;              // Provides MIDI In/Out/Thru bridged to Windows MIDI (winmm)
  bool has_sampler;           // Provides ADC / Sound Sampler bridged to Windows Audio Input (waveIn)
  bool has_playback;          // Provides DAC / DSP / Synth playback mixed into host audio output
  uint8_t sample_bits;        // 8, 12, 16, 20, or 24 bits (0 for MIDI-only)
  uint32_t max_rate_hz;       // Max sampling rate in Hz (e.g. 28867, 44100, 48000, 64000, 96000, 192000)
  uint8_t channels;           // 1=Mono, 2=Stereo, 4/8=Multitrack, 16=MIDI channels
  uint16_t manuf_id;          // Zorro II/III AutoConfig Manufacturer ID (0 if non-AutoConfig)
  uint8_t prod_id;            // Zorro II/III AutoConfig Product ID
  const char* ahi_device;     // AHI / Sound driver device name
  const char* driver_adf;
  const char* manual_txt;
  const char* manual_pdf;
  const char* install_pkg;
};

class AudioCard {
 public:
  static constexpr int kCardCount = 136;
  static constexpr uint16_t kCompatA1000    = 1u << 0;
  static constexpr uint16_t kCompatA500     = 1u << 1;
  static constexpr uint16_t kCompatA600     = 1u << 2;
  static constexpr uint16_t kCompatA1200    = 1u << 3;
  static constexpr uint16_t kCompatA2000    = 1u << 4;
  static constexpr uint16_t kCompatA3000    = 1u << 5;
  static constexpr uint16_t kCompatA4000    = 1u << 6;
  static constexpr uint16_t kCompatCDTV     = 1u << 7;
  static constexpr uint16_t kCompatCD32     = 1u << 8;
  static constexpr uint16_t kCompatA500Plus = 1u << 9;

  enum ChipType : uint8_t {
    kChipCodecCS4231 = 1,
    kChipDsp56002    = 2,
    kChipAdsp2105    = 3,
    kChipMpegDecoder = 4,
    kChipSynthOplWT  = 5,
    kChipParSampler  = 6,
    kChipSerMidi     = 7,
    kChipAnalogEq    = 8,
  };

  enum BusType : uint8_t {
    kBusParallel  = 1,
    kBusSerial    = 2,
    kBusParAndSer = 3,
    kBusZorro2    = 4,
    kBusZorro3    = 5,
    kBusClockPort = 6,
    kBusPcmcia    = 7,
    kBusSideSlot  = 8,
    kBusSpecial   = 9,
  };

  AudioCard() = default;
  ~AudioCard();

  static const AudioCardInfo* card_info(int card_id);
  static bool is_compatible(int card_id, bool is_a1000, bool is_a500, bool is_a500_plus,
                            bool is_a600, bool is_a1200, bool is_z2_box,
                            bool is_a3000, bool is_a4000, bool is_cdtv, bool is_cd32);
  static bool is_compatible(int card_id, bool is_a1000, bool is_a500_series,
                            bool is_a600, bool is_a1200, bool is_z2_box,
                            bool is_a3000, bool is_a4000, bool is_cdtv, bool is_cd32 = false) {
    return is_compatible(card_id, is_a1000, is_a500_series, is_a500_series,
                         is_a600, is_a1200, is_z2_box, is_a3000, is_a4000, is_cdtv, is_cd32);
  }

  void reset(int card_id, int sampler_source = 0, int input_gain_pct = 100);
  void close_host_devices();

  bool enabled() const { return card_id_ >= 1 && card_id_ <= kCardCount; }
  int card_id() const { return card_id_; }
  uint8_t bus_type() const { return bus_type_; }
  const AudioCardInfo* info() const { return card_info(card_id_); }
  bool has_midi() const { return enabled() && has_midi_; }
  bool has_sampler() const { return enabled() && has_sampler_; }
  bool has_playback() const { return enabled() && has_playback_; }
  bool uses_autoconfig() const { return enabled() && (bus_type_ == kBusZorro2 || bus_type_ == kBusZorro3) && manuf_id_ != 0; }
  bool configured() const { return configured_; }
  uint32_t base_addr() const { return base_addr_; }
  uint16_t manuf_id() const { return manuf_id_; }
  uint8_t prod_id() const { return prod_id_; }
  bool irq() const { return enabled() && irq_pending_; }

  // Host Windows MIDI In / Out bridge
  bool host_midi_out_open() const { return midi_out_handle_ != 0; }
  bool host_midi_in_open() const { return midi_in_handle_ != 0; }
  const std::string& midi_out_device_name() const { return midi_out_name_; }
  const std::string& midi_in_device_name() const { return midi_in_name_; }
  void midi_tx_byte(uint8_t b);
  void inject_midi_rx(const uint8_t* data, size_t len);
  bool midi_rx_available() const { return midi_rx_head_ != midi_rx_tail_; }
  bool midi_rx_pop(uint8_t& b);
  uint32_t midi_tx_count() const { return midi_tx_count_; }
  uint32_t midi_rx_count() const { return midi_rx_count_; }
  uint32_t last_midi_short_msg() const { return last_midi_msg_; }

  // Host Windows Audio Input (waveIn) & Parallel/Card Sampler bridge
  bool host_wave_in_open() const { return wave_in_handle_ != 0; }
  const std::string& wave_in_device_name() const { return wave_in_name_; }
  int sampler_source() const { return sampler_source_; }
  void set_sampler_source(int src) { sampler_source_ = src; }
  int input_gain_pct() const { return input_gain_pct_; }
  void set_input_gain_pct(int pct) { input_gain_pct_ = pct; }
  uint8_t sample_parallel_port(uint8_t cia_b_pra);
  int16_t next_adc_sample16(bool right_channel);
  void push_host_capture_samples(const int16_t* stereo_pcm, size_t frames);
  uint32_t sampler_read_count() const { return sampler_reads_; }

  // Zorro II / Zorro III AutoConfig + Memory-Mapped Codec/DSP/MIDI I/O ($E80000, $E90000+, $D80000 Clockport, $A20000 PCMCIA)
  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);
  bool mem_read8(uint32_t addr, uint8_t& val);
  bool mem_write8(uint32_t addr, uint8_t val);
  bool mem_read16(uint32_t addr, uint16_t& val);
  bool mem_write16(uint32_t addr, uint16_t val);

  // Mixes card DAC FIFO, OPL3/Proteus/AmiGUS synth voices, and EQ stage into emulator audio frame
  void mix_frame_audio(std::vector<int16_t>& pcm, double host_rate);

 private:
  void open_host_devices();
  bool owns_addr(uint32_t addr, uint32_t& off) const;

  int card_id_ = 0;
  uint8_t chip_type_ = 0;
  uint8_t bus_type_ = 0;
  bool has_midi_ = false;
  bool has_sampler_ = false;
  bool has_playback_ = false;
  uint8_t sample_bits_ = 8;
  uint32_t max_rate_hz_ = 44100;
  uint8_t channels_ = 2;
  uint16_t manuf_id_ = 0;
  uint8_t prod_id_ = 0;
  bool configured_ = false;
  uint32_t base_addr_ = 0;
  uint16_t cfg_hi_ = 0;
  uint8_t cfg_lo_ = 0;
  bool irq_pending_ = false;

  // Host MIDI state
  uintptr_t midi_out_handle_ = 0;
  uintptr_t midi_in_handle_ = 0;
  std::string midi_out_name_ = "Windows MIDI Mapper";
  std::string midi_in_name_ = "Windows MIDI Input";
  uint8_t midi_running_status_ = 0;
  uint8_t midi_data_buf_[2]{};
  int midi_data_needed_ = 0;
  int midi_data_idx_ = 0;
  bool in_sysex_ = false;
  std::vector<uint8_t> sysex_buf_;
  uint32_t midi_tx_count_ = 0;
  uint32_t midi_rx_count_ = 0;
  uint32_t last_midi_msg_ = 0;
  uint8_t midi_rx_ring_[1024]{};
  volatile uint32_t midi_rx_head_ = 0;
  volatile uint32_t midi_rx_tail_ = 0;

  // Host waveIn Sampler state
  uintptr_t wave_in_handle_ = 0;
  std::string wave_in_name_ = "Windows Default Audio Input";
  int sampler_source_ = 0;   // 0=Windows Mic/Line-In (+test tone fallback), 1=440Hz/880Hz Test Tone, 2=Paula Loopback
  int input_gain_pct_ = 100;
  int16_t adc_ring_l_[8192]{};
  int16_t adc_ring_r_[8192]{};
  volatile uint32_t adc_write_pos_ = 0;
  uint32_t adc_read_pos_ = 0;
  uint32_t synth_phase_ = 0;
  uint32_t sampler_reads_ = 0;
  int16_t last_paula_sample_ = 0;

  // Emulated Codec (CS4231A / AD1848) + DSP (DSP56002 / ADSP-2105 / VS1063) + Synth (OPL3 / Proteus / AmiGUS)
  uint8_t codec_idx_ = 0;
  uint8_t codec_regs_[32]{};
  uint8_t dsp_icr_ = 0;
  uint8_t dsp_cvr_ = 0x12;
  uint8_t dsp_isr_ = 0x03;  // TRDY | TXDE
  uint8_t dsp_ivr_ = 0x0F;
  uint8_t dsp_rx_[3]{};
  uint8_t dsp_tx_[3]{};
  uint8_t opl_idx_ = 0;
  uint8_t opl_regs_[256]{};
  uint16_t sample_rate_reg_ = 44100;
  std::vector<int16_t> dac_fifo_;
  size_t dac_read_idx_ = 0;
  std::vector<uint8_t> dsp_ram_;

  struct SynthVoice {
    bool active = false;
    uint8_t note = 60;
    uint8_t vel = 100;
    double phase = 0.0;
    double freq = 440.0;
  } voices_[8]{};
};

// ============================================================================
// Amiga Processor & FPU Expansions:
// - 1..23    : All 23 Cards from https://amiga.resource.cx/dir/amiscproc
// - 24..70   : All 47 A500 / A500+ Cards from https://amiga.resource.cx/dir/a500proc
// - 71..101  : All 31 Dedicated A2000 / A1500 CPU Slot Cards from https://amiga.resource.cx/dir/a2000proc
//              (51 total A2000/A1500 cards including the 20 shared A500/A2000 socket cards)
// - 102..158 : All 57 A1200 / A1200HD Trapdoor Cards from https://amiga.resource.cx/dir/a1200proc
// - 159..176 : All 18 A4000 / A4000T CPU Slot Cards from https://amiga.resource.cx/dir/a4000proc
// - 177..214 : All 38 FPU & Multifunction Expansions from https://amiga.resource.cx/dir/fpu
//              (40 total FPU expansions including Alphatron #2 and Netch #17)
// ============================================================================

struct MiscProcCardInfo {
  int id;                     // 1..214
  const char* slug;
  const char* name;
  const char* manufacturer;
  int year;
  const char* amiga_models;
  const char* bus_desc;
  const char* cpu_desc;
  const char* fpu_desc;
  uint16_t compat_mask;
  uint8_t cpu_type;           // 0=68000, 1=68010, 2=68EC020, 3=68020, 4=68030 (MMU), 5=68EC030, 6=68040 (MMU/FPU), 7=68060 (MMU/FPU)
  uint8_t fpu_type;           // 0=None, 1=68881, 2=68882, 3=Internal 68040 FPU, 4=Internal 68060 FPU
  int default_mhz;
  int max_mhz;
  int default_ram_mb;
  int max_ram_mb;
  bool pcmcia_conflict_above_4mb;
  bool has_ide;               // True on SX-32 Pro, SX-32 Mk2, ProModule, ACA500/plus, AdSpeed/IDE, E-Matrix 530, Viper 520/530, Wicher, GVP A3001, A1200xl, ACA1234
  bool has_rtc;               // True on M-Tec E-Matrix 630, CMI PA-1000, Phoenix Board, ProModule, SX-32 Mk2, and A1200 trapdoor cards with RTC
  uint16_t manuf_id;
  uint8_t prod_id;
  const char* driver_adf;
  const char* manual_txt;
  const char* manual_pdf;
  const char* install_pkg;
  const char* notes;
};

class MiscProcCard {
 public:
  static constexpr int kAmiscProcCount = 23;
  static constexpr int kA500ProcFirst  = 24;
  static constexpr int kA500ProcCount  = 47;
  static constexpr int kA2000ProcFirst = 71;
  static constexpr int kA2000ProcCount = 31;
  static constexpr int kA1200ProcFirst = 102;
  static constexpr int kA1200ProcCount = 57;
  static constexpr int kA4000ProcFirst = 159;
  static constexpr int kA4000ProcCount = 18;
  static constexpr int kFpuProcFirst   = 177;
  static constexpr int kFpuProcCount   = 38;
  static constexpr int kPiStormFirst   = 215;
  static constexpr int kPiStormCount   = 6;
  static constexpr int kCardCount      = 220;
  static constexpr uint16_t kCompatA1000 = 1u << 0;
  static constexpr uint16_t kCompatA500  = 1u << 1;
  static constexpr uint16_t kCompatA600  = 1u << 2;
  static constexpr uint16_t kCompatA1200 = 1u << 3;
  static constexpr uint16_t kCompatA2000 = 1u << 4;
  static constexpr uint16_t kCompatA3000 = 1u << 5;
  static constexpr uint16_t kCompatA4000 = 1u << 6;
  static constexpr uint16_t kCompatCDTV  = 1u << 7;
  static constexpr uint16_t kCompatCD32  = 1u << 8;

  static const MiscProcCardInfo* card_info(int card_id);
  static bool is_compatible(int card_id, bool is_a1000, bool is_a500, bool is_a600,
                            bool is_a2000, bool is_cdtv, bool is_cd32,
                            bool is_a1200 = false, bool is_a3000 = false, bool is_a4000 = false);
  static int default_pistorm_for_model(bool is_a1000, bool is_a500, bool is_a600,
                                       bool is_a1200, bool is_a2000, bool is_a3000,
                                       bool is_a4000, bool is_cdtv, bool is_cd32);
  static bool is_pistorm_card(int card_id) {
    return card_id >= kPiStormFirst && card_id < kPiStormFirst + kPiStormCount;
  }

  void reset(int card_id, int req_mhz = 0, int req_ram_mb = -1, bool fpu_en = true);
  bool enabled() const { return card_id_ >= 1 && card_id_ <= kCardCount; }
  bool is_pistorm() const { return card_id_ >= kPiStormFirst && card_id_ < kPiStormFirst + kPiStormCount; }
  int card_id() const { return card_id_; }
  const MiscProcCardInfo* info() const { return card_info(card_id_); }
  int mhz() const { return mhz_; }
  int ram_mb() const { return ram_mb_; }
  bool fpu_enabled() const { return enabled() && fpu_enabled_ && (info() && info()->fpu_type != 0); }
  bool conflicts_with_pcmcia() const {
    const auto* inf = info();
    return enabled() && inf && inf->pcmcia_conflict_above_4mb && ram_mb_ > 4;
  }
  bool has_ide() const {
    const auto* inf = info();
    return enabled() && inf && inf->has_ide;
  }
  bool has_rtc() const {
    const auto* inf = info();
    return enabled() && inf && inf->has_rtc;
  }
  uint16_t manuf_id() const { return manuf_id_; }
  uint8_t prod_id() const { return prod_id_; }
  bool configured() const { return configured_; }
  uint32_t base_addr() const { return base_addr_; }
  const std::string& board_manuf_name() const { return manuf_name_; }
  const std::string& board_prod_name() const { return prod_name_; }
  void set_model_accel_id(uint16_t manuf_id, uint8_t prod_id, const char* manuf_name = nullptr, const char* prod_name = nullptr);
  void mark_autoconfig_handled() { configured_ = true; }
  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);
  bool mem_read8(uint32_t addr, uint8_t& val) const;
  bool mem_write8(uint32_t addr, uint8_t val);

 private:
  int card_id_ = 0;
  int mhz_ = 7;
  int ram_mb_ = 0;
  bool fpu_enabled_ = true;
  uint16_t manuf_id_ = 0;
  uint8_t prod_id_ = 0;
  bool configured_ = false;
  uint32_t base_addr_ = 0;
  std::string manuf_name_;
  std::string prod_name_;
};

// ============================================================================
// Amiga USB Host Controllers & Serial / Parallel Multi-I/O Expansions:
// - 1..6  : USB Host Controllers (Poseidon USB + Host-to-Amiga Bridge):
//           Thylacine, Algor/Algor Pro, Deneb, Highway, Subway, RapidRoad
// - 7..18 : Serial & Parallel Multi-I/O Expansions:
//           IOBlix 1200s, IOBlix 1200p, IOBlix Z2, Twister 1200 Mk2,
//           Twister 1200, VarIO, Silver Surfer, HyperCom 4 Plus,
//           HyperCom 3 Plus, GVP IOExtender, Commodore A2232, MultiFaceCard 3
// ============================================================================

struct UsbIoCardInfo {
  int id;                     // 1..18
  const char* slug;
  const char* name;
  const char* manufacturer;
  int year;
  const char* amiga_models;
  const char* bus_desc;
  const char* chip_desc;
  const char* ports_desc;
  const char* device_name;
  uint16_t compat_mask;
  bool is_usb;                // true for 1..6 (USB host controllers), false for 7..18 (Serial/Parallel I/O)
  bool has_clockport;         // true if card connects to or provides a Clockport ($D80000..$D9FFFF)
  bool has_serial;            // true if card provides RS232 / MIDI serial port(s)
  bool has_parallel;          // true if card provides EPP/ECP / bidirectional parallel port(s)
  int usb_ports;              // number of USB Type-A ports (1..4)
  int serial_ports;           // number of RS232 serial ports (0..7)
  int parallel_ports;         // number of DB25 parallel ports (0..2)
  uint16_t manuf_id;          // Zorro II/III AutoConfig Manufacturer ID (0 if Clockport-only)
  uint8_t prod_id;            // Zorro II/III AutoConfig Product ID
  const char* driver_adf;
  const char* manual_txt;
  const char* manual_pdf;
  const char* install_pkg;
  const char* notes;
};

class UsbIoCard {
 public:
  static constexpr int kUsbFirst  = 1;
  static constexpr int kUsbCount  = 6;
  static constexpr int kIoFirst   = 7;
  static constexpr int kIoCount   = 12;
  static constexpr int kCardCount = 19;

  static constexpr uint16_t kCompatA500  = 1u << 1;
  static constexpr uint16_t kCompatA600  = 1u << 2;
  static constexpr uint16_t kCompatA1200 = 1u << 3;
  static constexpr uint16_t kCompatA2000 = 1u << 4;
  static constexpr uint16_t kCompatA3000 = 1u << 5;
  static constexpr uint16_t kCompatA4000 = 1u << 6;

  static const UsbIoCardInfo* card_info(int card_id);
  static bool is_compatible(int card_id, bool is_a600, bool is_a1200,
                            bool is_a2000, bool is_a3000, bool is_a4000,
                            bool is_a500_series = false);

  void reset(int card_id);
  bool enabled() const { return card_id_ >= 1 && card_id_ <= kCardCount; }
  int card_id() const { return card_id_; }
  const UsbIoCardInfo* info() const { return card_info(card_id_); }
  bool configured() const { return configured_; }
  uint32_t base_addr() const { return base_addr_; }
  bool is_usb() const { return enabled() && info() && info()->is_usb; }
  bool has_serial() const { return enabled() && info() && info()->has_serial; }
  bool has_parallel() const { return enabled() && info() && info()->has_parallel; }

  // Host-to-Amiga USB Bridge (HID mouse/keyboard, Mass Storage image, USB Printer)
  bool attach_usb_storage(const std::string& path);
  void detach_usb_storage() { usb_storage_.clear(); usb_storage_path_.clear(); }
  bool usb_storage_attached() const { return !usb_storage_.empty(); }
  const std::string& usb_storage_path() const { return usb_storage_path_; }
  uint32_t usb_storage_bytes() const { return static_cast<uint32_t>(usb_storage_.size()); }
  void update_usb_hid(int dx, int dy, uint8_t buttons, uint8_t last_key);

  // Serial / Parallel host I/O queues
  void queue_serial_rx(const std::string& data);
  const std::string& serial_tx_log() const { return serial_tx_; }
  const std::string& parallel_tx_log() const { return parallel_tx_; }

  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);
  bool mem_read8(uint32_t addr, uint8_t& val);
  bool mem_write8(uint32_t addr, uint8_t val);

 private:
  uint8_t reg_read8(uint32_t off);
  void reg_write8(uint32_t off, uint8_t val);

  int card_id_ = 0;
  bool configured_ = false;
  uint32_t base_addr_ = 0;
  uint8_t regs_[256]{};
  uint32_t usb_lba_ = 0;
  uint16_t usb_buf_pos_ = 0;
  std::vector<uint8_t> usb_storage_;
  std::string usb_storage_path_;
  int8_t hid_dx_ = 0;
  int8_t hid_dy_ = 0;
  uint8_t hid_buttons_ = 0;
  uint8_t hid_key_ = 0;
  std::string serial_rx_;
  size_t serial_rx_pos_ = 0;
  std::string serial_tx_;
  std::string parallel_tx_;
};

// ============================================================================
// Second Processor / PC / Macintosh / Atari / C64 / Transputer Bridgeboards
// (All 24 Expansions from https://amiga.resource.cx/dir/bridge):
//   1: Roßmöller Handshake 386si (A2088XT 386SX @ 16 MHz + 8 MB RAM)
//   2: Commodore A1060 Sidecar (A1000 8088 @ 4.77 MHz + 8087 + 512 KB + Janus)
//   3: Commodore A2088T Bridgeboard (Zorro II NEC V20 @ 9.54 MHz + 640 KB + Janus)
//   4: Commodore A2088XT Bridgeboard (Zorro II 8088 @ 4.77 MHz + 8087 + 512 KB + Janus)
//   5: Commodore A2286AT Bridgeboard (Zorro II 80286 @ 8 MHz + 80287 + 1 MB + Janus)
//   6: Commodore A2386SX Bridgeboard (Zorro II 80386SX @ 25 MHz + 80387 + 8 MB + Janus)
//   7: QuesTronix A64 (Parallel Port MOS 6510 C64 + IEC 1541 Bridge)
//   8: ReadySoft A-Max & A-Max II (Floppy / Zorro II Apple Macintosh 128K/Plus/SE)
//   9: ReadySoft A-Max II Plus & IV (Zorro II 8448/1 Apple Macintosh + AppleTalk SCC)
//  10: MLC Amtari (Zorro II Atari ST / Mega ST TOS 1.06/2.06 Hardware Bridge)
//  11: Vortex ATonce (68000 Socket / Zorro II 80286 @ 7.2 MHz PC AT Coprocessor)
//  12: Vortex ATonce Plus (68000 Socket N80C286 @ 16 MHz + P80C287 + 512 KB RAM)
//  13: Spirit Technology AX-S for A2000 (Zorro II 2034/5 8/16-bit PC ISA Bridge)
//  14: Maxon Chamäleon (External Floppy Port Atari ST TOS 1.2/1.4 Bridge)
//  15: Mark Tomlinson Crosslink (Zorro II + ISA Bridge + xlide.device + NE2000)
//  16: Utilities Unlimited EMPLANT Deluxe (Zorro II 2171/21 Mac / e586DX PC Bridge)
//  17: Vortex Golden Gate 386SX/486SLC/486SLC2 (Zorro II 8215/9 486SLC2 @ 50 MHz + 16 MB)
//  18: Software Results Golden Gate 2+ (Zorro II 2150/1 ISA Bridge + ibmIDE.device)
//  19: MacroSystem Medusa v1/v2 (Zorro II / Side Slot Atari ST/STE/TT Hardware Bridge)
//  20: Sang MegaLink Interface 01/02 (Zorro II Inmos T414/T800/T425 Transputer Array)
//  21: Great Valley Products GVP PC 286 (GVP Mini-Slot 80286 @ 16 MHz + 512 KB RAM)
//  22: Kolff Computer Supplies KCS Power PC Board (Trapdoor / Zorro II 767/0 NEC V30)
//  23: Kolff Computer Supplies KCS Power PC Board Plus (Trapdoor/A600/Z2 767/0 V30 1 MB)
//  24: HiQ Siamese System (ISA / Serial / Network Amiga-to-PC RTG/Drive/CD-ROM Bridge)
// ============================================================================

struct BridgeBoardInfo {
  int id;                     // 1..24
  const char* slug;
  const char* name;
  const char* manufacturer;
  int year;
  const char* amiga_models;
  const char* bus_desc;
  const char* cpu_desc;
  const char* sys_desc;
  uint16_t compat_mask;
  uint8_t sys_family;         // 0=IBM PC/XT/AT/386/486, 1=Apple Macintosh, 2=Atari ST/TT, 3=Commodore 64, 4=Inmos Transputer
  int default_mhz;
  int default_ram_kb;
  bool has_fpu;
  uint16_t manuf_id;          // Zorro II AutoConfig Manufacturer ID (0 if non-AutoConfig)
  uint8_t prod_id;            // Zorro II AutoConfig Product ID
  const char* driver_adf;
  const char* manual_txt;
  const char* manual_pdf;
  const char* install_pkg;
  const char* url;
};

class BridgeBoardCard {
 public:
  static constexpr int kCardCount = 24;

  static constexpr uint16_t kCompatA1000    = 1u << 0;
  static constexpr uint16_t kCompatA500     = 1u << 1;
  static constexpr uint16_t kCompatA600     = 1u << 2;
  static constexpr uint16_t kCompatA1200    = 1u << 3;
  static constexpr uint16_t kCompatA2000    = 1u << 4;
  static constexpr uint16_t kCompatA3000    = 1u << 5;
  static constexpr uint16_t kCompatA4000    = 1u << 6;
  static constexpr uint16_t kCompatCDTV     = 1u << 7;
  static constexpr uint16_t kCompatCD32     = 1u << 8;
  static constexpr uint16_t kCompatA500Plus = 1u << 9;
  static constexpr uint16_t kCompatAll      = 0x03FFu;

  static constexpr int kCols = 80;
  static constexpr int kRows = 25;

  static const BridgeBoardInfo* card_info(int card_id);
  static bool is_compatible(int card_id, bool is_a1000, bool is_a500, bool is_a500_plus,
                            bool is_a600, bool is_a1200, bool is_a2000,
                            bool is_a3000, bool is_a4000, bool is_cdtv, bool is_cd32);

  void reset(int card_id, const std::string& hd_c_path = "",
             const std::string& host_d_folder = "", bool share_cdrom = true,
             const std::string& cdrom_vol = "");

  bool enabled() const { return card_id_ >= 1 && card_id_ <= kCardCount; }
  int card_id() const { return card_id_; }
  const BridgeBoardInfo* info() const { return card_info(card_id_); }
  bool is_pc_family() const { return enabled() && info() && info()->sys_family == 0; }
  bool configured() const { return configured_; }
  uint32_t base_addr() const { return base_addr_; }

  // PC Storage & CD-ROM Bridge configuration
  const std::string& hd_c_path() const { return hd_c_path_; }
  const std::string& host_d_folder() const { return host_d_folder_; }
  bool share_cdrom() const { return share_cdrom_; }
  void set_cdrom_info(bool attached, const std::string& vol_id, const std::string& iso_path);
  void configure(int card_id, const std::string& hd_c_path, const std::string& host_d_folder, bool share_cdrom) {
    reset(card_id, hd_c_path, host_d_folder, share_cdrom, cdrom_vol_);
  }
  void set_pc_host_folder(const std::string& folder) { host_d_folder_ = folder; }
  void set_share_cdrom(bool en) { share_cdrom_ = en; }
  uint32_t pc_hd_bytes() const { return enabled() ? (20u * 1024u * 1024u) : 0u; }

  // Interactive 80x25 Text Console & Command Execution (FreeDOS C:, Host Folder D:, CD-ROM E:)
  const char* text_screen() const { return screen_; }
  int cursor_x() const { return cur_x_; }
  int cursor_y() const { return cur_y_; }
  const std::string& current_drive() const { return cur_drive_; }
  const std::string& cmd_line() const { return cmd_line_; }
  void send_key(char ch);
  void exec_command(const std::string& cmd);
  void exec_dos_command(const std::string& cmd) { exec_command(cmd); }
  std::string last_command_output() const { return std::string(screen_); }

  // Zorro II AutoConfig & Janus Dual-Port Memory ($E80000 / configured 64KB..128KB window)
  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);
  bool mem_read8(uint32_t addr, uint8_t& val);
  bool mem_write8(uint32_t addr, uint8_t val);

 private:
  void clear_screen();
  void print_char(char c);
  void print_str(const std::string& s);
  void print_line(const std::string& s);
  void print_prompt();

  int card_id_ = 0;
  bool configured_ = false;
  uint32_t base_addr_ = 0;
  std::string hd_c_path_;
  std::string host_d_folder_;
  bool share_cdrom_ = true;
  bool cdrom_attached_ = false;
  std::string cdrom_vol_;
  std::string cdrom_iso_path_;

  char screen_[kCols * kRows + 1]{};
  int cur_x_ = 0;
  int cur_y_ = 0;
  std::string cur_drive_ = "C";
  std::string cmd_line_;
  std::vector<uint8_t> janus_ram_;
};

// ============================================================================
// All 105 Miscellaneous Expansions (https://amiga.resource.cx/dir/misc):
// - Real-Time Clock (RTC) Expansions (Clockport, Trapdoor, Parallel, Side Slot,
//   Floppy Port, Keyboard Port, CIA Socket, Joystick Port)
// - Freezer & System Monitor Cartridges / Slow-Motion Controllers
//   (Action Replay Mk I/II/III, Action Cartridge Super IV, Nordic Power,
//    X-Power, Pro Access, Bus Stop, G.O.M.F. 3.0, Rex Amiga Bremse 9223)
// - CD32 Expansion Docks & Interface Expanders
//   (SX-1, SX 32 Mk1, SX 32 Mk2, Elsat ProModule, Power 32, TOMS CD32 Expander,
//    7-bit CD32 Expansion Slot)
// - Motherboard / Chipset Upgrades, Expansion Chassis & Tower Kits
//   (Phoenix Board, Expert Services Rejuvenator, Zorro Big Blue, Avant 1500,
//    Checkmate A1500, A500 Command Center, MW 500, PAWS 1200, Elbox E/BOX,
//    Eagle Profi Tower, Elsat Hard Disk Kit, Buster Tower, No More Switches,
//    AVA Stand, Premier Control Centre, Toaster Oven)
// - EPROM Programmers / Burners
//   (Multi Eprommer, EPEX 2000, Alcomp Eprommer, DELA Eprommer, Golem Promer,
//    Rex Eprommer 9203 / Quickbyte V)
// - Teletext / Videotext & TV VBI Data Decoders
//   (Elsat Teletext / ProTel, HK-Computer VTex, Print-Technik TTD-100,
//    ECR T-Dec, ECR Televideo Mk II, Wiegand Videodat VD 2000)
// - Radio Data / SSTV / Weather Fax / RTTY / Meteosat Decoders
//   (AEA Amiga Video Terminal, Amiga-Fax, Amiga-SSTV, Ami-Radio, EasyFax,
//    SSTV-Amiga, GM Amigafax, HAM-FAX, MET-1, MultiModeInterface MMI,
//    Overview A.P.T., MSoft ScanMate, Bonito-Supercom)
// - Stage Lighting / DMX & Pangolin ILDA Laser Show Controllers
//   (Daslight Disco 32/64/128, Daslight Micro, Compulight Micro,
//    Euphonics Lightworks GS-100, Pangolin QuadMod16 QM16, QuadMod8 QM8)
// - Data Acquisition (ADC/DAC), Industrial Relays, 8255/6522 & Prototyping
//   (Alcomp ADC/DAC, Datel ADC, Combitec User Port, Rex Relay 9224/9225/9237,
//    Rex VIA Expander 9205, Tröps Multi I/O, Edotronik PIC-Universal,
//    IVS Auto-Config Proto, IVS Bare 2000 Proto, Celestial Z2 Proto,
//    Akron Protoboard-II, Tröps EXPO I)
// - Hardware Diagnostics, Boot Security, Disk/VCR Backup & Input Peripherals
//   (Wilcom Advanced Amiga Analyzer, Commodore A1000 Wraptest,
//    Commodore A3000 Wraptest Fixture, DKB SecureKey, System Protect,
//    Datel Magnetic Card Reader, W&W Stick-Tuner, Rex Virus Detector 9213,
//    Utilities Unlimited Super-Card Ami II, Superformance Video-Backup)
// ============================================================================

struct MiscExpansionInfo {
  int id;                     // 1..105
  const char* slug;
  const char* name;
  const char* manufacturer;
  int year;
  const char* amiga_models;
  const char* bus_desc;
  const char* category_desc;
  int category;               // MiscExpansionCard::kCat*
  uint16_t compat_mask;
  uint16_t manuf_id;          // Zorro II AutoConfig Manufacturer ID (0 if non-AutoConfig)
  uint8_t prod_id;            // Zorro II AutoConfig Product ID
  int default_ram_kb;         // Onboard Fast RAM in KB (e.g. 8192 for SX-1/SX32/ProModule/Phoenix, 2048 for AutoConfigProto)
  bool enables_rtc;           // Activates Battery-Backed Real-Time Clock
  bool enables_ide;           // Activates Gayle/IDE hard disk controller (e.g. CD32 docks, Elsat HD kit)
  bool is_freezer;            // Freezer cartridge / system monitor at $400000 + Level-7 NMI
  const char* driver_adf;     // Bootable 880 KB OFS driver/utility disk in drivers/
  const char* manual_txt;     // Reference manual in manuals/
  const char* manual_pdf;     // Official PDF/TXT manual in manuals/ (empty if none)
  const char* install_pkg;    // Official driver disk / archive in drivers/ (empty if none)
  const char* notes;
};

class MiscExpansionCard {
 public:
  static constexpr int kCardCount = 108;

  static constexpr int kCatRtc             = 1;
  static constexpr int kCatFreezer         = 2;
  static constexpr int kCatCd32Dock        = 3;
  static constexpr int kCatSystemUpgrade   = 4;
  static constexpr int kCatEprommer        = 5;
  static constexpr int kCatTeletext        = 6;
  static constexpr int kCatRadioCodec      = 7;
  static constexpr int kCatLightingLaser   = 8;
  static constexpr int kCatProtoIo         = 9;
  static constexpr int kCatDiagSecurity    = 10;
  static constexpr int kCatGraphicsTablet  = 11;  // Anakin Research Easyl (106), Datel Genitizer / Genius GT-906 (107)
  static constexpr int kCatInputController = 12;  // Interactive Digital Devices (IDD) Amiga Smart Port / Smart Port Plus (108)

  static constexpr uint16_t kCompatA1000    = 1u << 0;
  static constexpr uint16_t kCompatA500     = 1u << 1;
  static constexpr uint16_t kCompatA600     = 1u << 2;
  static constexpr uint16_t kCompatA1200    = 1u << 3;
  static constexpr uint16_t kCompatA2000    = 1u << 4;
  static constexpr uint16_t kCompatA3000    = 1u << 5;
  static constexpr uint16_t kCompatA4000    = 1u << 6;
  static constexpr uint16_t kCompatCDTV     = 1u << 7;
  static constexpr uint16_t kCompatCD32     = 1u << 8;
  static constexpr uint16_t kCompatA500Plus = 1u << 9;
  static constexpr uint16_t kCompatAll      = 0x03FFu;

  static const MiscExpansionInfo* card_info(int card_id);
  static bool is_compatible(int card_id, bool is_a1000, bool is_a500, bool is_a500_plus,
                            bool is_a600, bool is_a1200, bool is_a2000,
                            bool is_a3000, bool is_a4000, bool is_cdtv, bool is_cd32);

  void reset(int card_id);

  bool enabled() const { return card_id_ >= 1 && card_id_ <= kCardCount; }
  int card_id() const { return card_id_; }
  const MiscExpansionInfo* info() const { return card_info(card_id_); }
  int category() const { return info() ? info()->category : 0; }
  bool enables_rtc() const { return enabled() && info() && info()->enables_rtc; }
  bool enables_ide() const { return enabled() && info() && info()->enables_ide; }
  bool is_freezer() const { return enabled() && info() && info()->is_freezer; }
  int default_ram_kb() const { return (enabled() && info()) ? info()->default_ram_kb : 0; }
  bool configured() const { return configured_; }
  uint32_t base_addr() const { return base_addr_; }

  // Freezer Cartridge ($400000..$47FFFF) & Freeze NMI trigger
  bool freezer_active() const { return freeze_triggered_; }
  uint32_t freeze_count() const { return freeze_count_; }
  void trigger_freeze() {
    if (is_freezer()) {
      freeze_triggered_ = true;
      ++freeze_count_;
    }
  }
  void clear_freeze() { freeze_triggered_ = false; }

  // Hardware I/O state accessors (Relays, ADC/DAC, EPROM buffer, Stage Dimmer/Laser, Switch latches)
  uint16_t relay_mask() const { return relay_mask_; }
  void set_relay_mask(uint16_t m) { relay_mask_ = m; }
  uint8_t adc_channel(int ch) const { return adc_ch_[ch & 7]; }
  void set_adc_channel(int ch, uint8_t v) { adc_ch_[ch & 7] = v; }
  uint8_t dac_output() const { return dac_out_; }
  uint8_t switch_latch() const { return switch_latch_; }
  uint8_t dimmer_channel(int ch) const { return dimmer_ch_[ch & 127]; }

  // Graphics Tablets (Anakin Research Easyl #106, Datel Genitizer / Genius GT-906 #107)
  // Hooks to Windows host graphics tablet (Wintab32 / Windows Pointer Pen API) if connected;
  // reports hardware error 0xE1 ("ERR:NO_HOST_TABLET_CONNECTED") to Amiga software when no host tablet is connected.
  bool is_graphics_tablet() const { return enabled() && (card_id_ == 106 || card_id_ == 107); }
  bool is_easyl_tablet() const { return enabled() && card_id_ == 106; }
  bool is_genitizer_tablet() const { return enabled() && card_id_ == 107; }
  void set_host_tablet_state(bool connected, float norm_x, float norm_y,
                             float pressure = 0.0f, uint8_t buttons = 0,
                             bool in_proximity = false, uint8_t macro_zone = 0);
  bool host_tablet_connected() const { return host_tablet_connected_; }
  uint16_t tablet_x() const { return tablet_x_; }
  uint16_t tablet_y() const { return tablet_y_; }
  uint16_t tablet_pressure() const { return tablet_pressure_; }
  uint8_t tablet_buttons() const { return tablet_buttons_; }
  bool tablet_proximity() const { return tablet_proximity_; }
  uint8_t tablet_macro_zone() const { return tablet_macro_zone_; }
  uint8_t tablet_error_code() const { return host_tablet_connected_ ? 0x00u : 0xE1u; }
  const char* tablet_status_message() const {
    return host_tablet_connected_ ? "OK: HOST GRAPHICS TABLET CONNECTED"
                                  : "ERR: NO HOST GRAPHICS TABLET CONNECTED";
  }
  bool serial_rx_available() const { return is_genitizer_tablet() && !tablet_rx_fifo_.empty(); }
  bool serial_rx_pop(uint8_t& out_byte);
  void serial_tx_byte(uint8_t in_byte);

  // Interactive Digital Devices (IDD) Amiga Smart Port / Smart Port Plus (#108)
  // Maps Amiga analogue joystick registers (POT0DAT $DFF012, POT1DAT $DFF014, POTGO $DFF034, POTGOR $DFF016)
  // directly to Windows joypad analogue thumbsticks & triggers with 4 trim pots, 3-position gain switch,
  // dual-port trigger enable switch, and 3-position mouse mode switch.
  bool is_smart_port() const { return enabled() && card_id_ == 108; }
  void set_smartport_analog_joy(int port, float norm_x, float norm_y, uint8_t buttons, bool connected);
  void set_smartport_trim(int port, int8_t trim_x, int8_t trim_y) {
    smartport_trim_x_[port & 1] = trim_x;
    smartport_trim_y_[port & 1] = trim_y;
  }
  int8_t smartport_trim_x(int port) const { return smartport_trim_x_[port & 1]; }
  int8_t smartport_trim_y(int port) const { return smartport_trim_y_[port & 1]; }
  void set_smartport_gain(uint8_t gain) { smartport_gain_ = gain % 3u; }  // 0=Low, 1=Medium, 2=High
  uint8_t smartport_gain() const { return smartport_gain_; }
  void set_smartport_dual_trigger(bool en) { smartport_dual_trig_ = en; }
  bool smartport_dual_trigger() const { return smartport_dual_trig_; }
  void set_smartport_mouse_mode(uint8_t mode) { smartport_mouse_mode_ = mode % 3u; }  // 0=Normal, 1=Off, 2=Special
  uint8_t smartport_mouse_mode() const { return smartport_mouse_mode_; }
  uint8_t smartport_pot_x(int port) const;
  uint8_t smartport_pot_y(int port) const;
  uint16_t smartport_potdat(int port) const;
  uint8_t smartport_buttons(int port) const { return smartport_buttons_[port & 1]; }
  bool host_joypad_connected() const { return host_joypad_connected_; }

  // Zorro II AutoConfig ($E80000), Freezer ROM/RAM ($400000..$47FFFF), and I/O Register Window ($00E9F100..$00E9F1FF)
  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);
  bool mem_read8(uint32_t addr, uint8_t& val);
  bool mem_write8(uint32_t addr, uint8_t val);

 private:
  void sync_board_tablet_regs();

  int card_id_ = 0;
  bool configured_ = false;
  uint32_t base_addr_ = 0;
  bool freeze_triggered_ = false;
  uint32_t freeze_count_ = 0;
  uint16_t relay_mask_ = 0;
  uint16_t ttl_input_ = 0x55AAu;
  uint8_t adc_ch_[8]{128, 140, 160, 180, 200, 220, 240, 255};
  uint8_t dac_out_ = 0;
  uint8_t switch_latch_ = 0x01;
  uint8_t dimmer_ch_[128]{};
  uint16_t eprom_addr_ = 0;
  uint8_t eprom_vpp_ = 125;  // 12.5V
  uint32_t stream_pos_ = 0;
  // Graphics Tablet state (Anakin Research Easyl & Datel Genitizer GT-906)
  bool host_tablet_connected_ = false;
  uint16_t tablet_x_ = 512;
  uint16_t tablet_y_ = 512;
  uint16_t tablet_pressure_ = 0;
  uint8_t tablet_buttons_ = 0;
  bool tablet_proximity_ = false;
  uint8_t tablet_macro_zone_ = 0;
  uint8_t genitizer_ascii_mode_ = 0;
  std::deque<uint8_t> tablet_rx_fifo_;
  // IDD Amiga Smart Port / Smart Port Plus state
  bool host_joypad_connected_ = false;
  float smartport_raw_x_[2]{0.0f, 0.0f};
  float smartport_raw_y_[2]{0.0f, 0.0f};
  int8_t smartport_trim_x_[2]{0, 0};
  int8_t smartport_trim_y_[2]{0, 0};
  uint8_t smartport_gain_ = 1;         // 0=Low (75%), 1=Med (100%), 2=High (125%)
  bool smartport_dual_trig_ = true;    // Dual-port trigger enable switch
  uint8_t smartport_mouse_mode_ = 0;   // 0=Normal, 1=Off, 2=Special
  uint8_t smartport_buttons_[2]{0, 0}; // Bit 0=Btn1/Fire1, Bit 1=Btn2/PotX, Bit 2=Btn3/PotY, Bit 3=Btn4
  std::vector<uint8_t> freezer_rom_;
  std::vector<uint8_t> freezer_ram_;
  std::vector<uint8_t> eprom_buf_;
  std::vector<uint8_t> board_ram_;
};

// ============================================================================
// All 11 Amiga-Based Arcade, LaserDisc, Video Lottery & Simulation Systems
// (https://amiga.resource.cx/dir/system):
//  1. alg                     : American Laser Games (Rev A & Rev B, A500 + LDP-1450 + Dual Light Guns)
//  2. cubo                    : C.D. Express Cubo CD32 (CD32 + JAMMA + MicroTouch Touchscreen)
//  3. electrochoicemgx        : Electrocoin Automatics Electro Choice MGX (A500 10-Game Arcadia System)
//  4. horizontalconversionkit : Arcadia Systems Horizontal Conversion Kit (A500 OnePlay Mega Board)
//  5. magiclaser              : Picmatic Magic Laser / Super Magic Laser (A500 + LDP-1600P + Light Guns)
//  6. microsegams             : Gamma Works MicroSEGAMS (A4000 Zorro II System)
//  7. riverboatqueen          : Video Gaming Technologies Riverboat Queen (A500 'Sebastian' Video Poker)
//  8. sbahnsim                : Deutsche-System-Technik Berlin S-Bahn Simulator (A3000 Zorro II DR 477)
//  9. sente                   : Bally Sente Super System SAC-III (A500 Moonquake Arcade System)
// 10. superselectsystem       : Arcadia Systems Super Select System (A500 10-Slot TenPlay Mega Board)
// 11. upscope                 : Grand Products Up Scope (A1000/A500 Submarine Periscope Arcade System)
// ============================================================================

struct AmigaSystemInfo {
  int id;                     // 1..11
  const char* slug;
  const char* name;
  const char* manufacturer;
  int year;
  const char* amiga_models;
  const char* bus_desc;
  const char* system_type;
  int arch_type;              // AmigaSystemBoard::kArch*
  uint16_t compat_mask;
  uint16_t manuf_id;          // Zorro II AutoConfig Manufacturer ID (0 if memory-mapped / side-slot)
  uint8_t prod_id;
  uint32_t rom_base;          // Primary Side-Slot / BIOS ROM base address (e.g. $F00000 or $980000)
  uint32_t rom_size;          // Primary ROM size in bytes
  uint32_t nvram_base;        // Battery-Backed NVRAM base address (e.g. $F54000, $F7C000, $9FC000)
  uint32_t nvram_size;        // NVRAM size in bytes
  bool has_laserdisc;         // Sony LDP-1450 / Pioneer LDP-1600P RS232 LaserDisc Player + Genlock
  bool has_lightgun;          // Dual Opto-Isolated Light Guns (POTGO mux + VHPOSR beam tracking)
  bool has_jamma;             // JAMMA Cabinet Coin / Start / Service / Multi-Slot Switcher
  bool has_periscope_ppi;     // Grand Products Up Scope Parallel 8255 PPI + 6116 NVRAM + Periscope Paddle
  const char* default_rom;    // Default bootable system/BIOS ROM in roms/
  const char* driver_adf;     // Bootable 880 KB OFS operator/diagnostic disk in drivers/
  const char* manual_txt;     // Reference & operator manual in manuals/
  const char* manual_pdf;     // Official PDF manual in manuals/ (empty if none)
  const char* manual_zip;     // Official ZIP manual package in manuals/ (empty if none)
  const char* games_list;     // Supported arcade / laserdisc / simulator software titles
  const char* notes;
};

class AmigaSystemBoard {
 public:
  static constexpr int kCardCount = 11;

  static constexpr int kArchLaserDiscAlg   = 1;  // American Laser Games (Rev A/B) & Picmatic Magic Laser
  static constexpr int kArchArcadiaMulti   = 2;  // Arcadia Super Select, Electro Choice MGX, Horizontal Kit, Sente, Riverboat Queen
  static constexpr int kArchCuboCd32       = 3;  // C.D. Express Cubo CD32 JAMMA + MicroTouch
  static constexpr int kArchUpScopePpi     = 4;  // Grand Products Up Scope Parallel 8255 PPI + 6116 NVRAM + Periscope
  static constexpr int kArchZorroSimulator = 5;  // Berlin S-Bahn Simulator (A3000) & Gamma Works MicroSEGAMS (A4000)

  static constexpr uint16_t kCompatA1000    = 1u << 0;
  static constexpr uint16_t kCompatA500     = 1u << 1;
  static constexpr uint16_t kCompatA600     = 1u << 2;
  static constexpr uint16_t kCompatA1200    = 1u << 3;
  static constexpr uint16_t kCompatA2000    = 1u << 4;
  static constexpr uint16_t kCompatA3000    = 1u << 5;
  static constexpr uint16_t kCompatA4000    = 1u << 6;
  static constexpr uint16_t kCompatCDTV     = 1u << 7;
  static constexpr uint16_t kCompatCD32     = 1u << 8;
  static constexpr uint16_t kCompatA500Plus = 1u << 9;

  static const AmigaSystemInfo* card_info(int card_id);
  static bool is_compatible(int card_id, bool is_a1000, bool is_a500, bool is_a500_plus,
                            bool is_a600, bool is_a1200, bool is_a2000,
                            bool is_a3000, bool is_a4000, bool is_cdtv, bool is_cd32);

  void reset(int card_id, std::vector<uint8_t> custom_rom = {});

  bool enabled() const { return card_id_ >= 1 && card_id_ <= kCardCount; }
  int card_id() const { return card_id_; }
  const AmigaSystemInfo* info() const { return card_info(card_id_); }
  int arch_type() const { return info() ? info()->arch_type : 0; }
  bool has_laserdisc() const { return enabled() && info() && info()->has_laserdisc; }
  bool has_lightgun() const { return enabled() && info() && info()->has_lightgun; }
  bool has_jamma() const { return enabled() && info() && info()->has_jamma; }
  bool has_periscope_ppi() const { return enabled() && info() && info()->has_periscope_ppi; }
  bool configured() const { return configured_; }
  uint32_t base_addr() const { return base_addr_; }

  // Arcade Operator Controls: Coin 1/2, Start 1/2, Service, Multi-Game Slot (0..9), Lightgun & Periscope
  void insert_coin(int slot = 0);
  uint8_t coin_counter(int slot = 0) const { return coin_counter_[slot & 1]; }
  uint32_t total_coins() const { return total_coins_; }
  void set_start_button(int player, bool pressed) { start_btn_[player & 1] = pressed; }
  bool start_button(int player) const { return start_btn_[player & 1]; }
  void set_service_switch(bool on) { service_sw_ = on; }
  bool service_switch() const { return service_sw_; }
  void set_game_slot(int slot);
  int game_slot() const { return game_slot_; }
  bool mega_board_mapped() const { return mega_board_mapped_; }

  // Light Gun (American Laser Games & Picmatic Magic Laser) & Periscope (Up Scope)
  void on_potgo_write(uint16_t data);
  int gun_input_select() const { return gun_input_select_; }
  void set_lightgun_pos(int player, uint8_t x, uint8_t y, bool trigger = false, bool holster = false);
  uint16_t lightgun_vhpos() const;
  uint8_t periscope_position() const { return periscope_x_; }
  void set_periscope_position(uint8_t pos) { periscope_x_ = pos; }
  uint8_t upscope_lamps() const { return upscope_lamps_; }

  // Sony LDP-1450 / Pioneer LDP-1600P RS232 LaserDisc Player Bridge
  void serial_tx_byte(uint8_t b);
  bool serial_rx_available() const { return !ld_rx_fifo_.empty(); }
  bool serial_rx_pop(uint8_t& b);
  uint32_t laserdisc_frame() const { return ld_frame_; }
  uint8_t laserdisc_state() const { return ld_state_; }  // 0=Park, 1=Play, 2=Still, 3=Search

  // CIA-A Port B ($BFE101) & CIA-B Port A ($BFD000) Hooks for Arcadia JAMMA & Up Scope 8255 PPI / NVRAM
  bool cia_a_portb_read(uint8_t& val) const;
  void cia_a_portb_write(uint8_t val);
  void cia_b_porta_write(uint8_t val);

  // Memory Map ($800000..$9FFFFF Arcadia Mega Board/BIOS/NVRAM, $F00000..$F7FFFF System ROM/NVRAM,
  //             Zorro II AutoConfig, and $00E9F200..$00E9F2FF System Telemetry Registers)
  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);
  bool mem_read8(uint32_t addr, uint8_t& val);
  bool mem_write8(uint32_t addr, uint8_t val);

 private:
  int card_id_ = 0;
  bool configured_ = false;
  uint32_t base_addr_ = 0;

  // JAMMA & Multi-Game Slot Switcher (Arcadia Super Select / Electro Choice MGX / Cubo CD32)
  uint8_t coin_counter_[2]{0, 0};
  uint32_t total_coins_ = 0;
  bool start_btn_[2]{false, false};
  bool service_sw_ = false;
  uint8_t dsw1_ = 0x01;
  int game_slot_ = 0;
  bool mega_board_mapped_ = true;

  // Light Gun & Sony LDP-1450 / Pioneer LDP-1600P LaserDisc State
  int gun_input_select_ = 0;
  uint8_t gun_x_[2]{128, 128};
  uint8_t gun_y_[2]{128, 128};
  bool gun_trigger_[2]{false, false};
  bool gun_holster_[2]{false, false};
  uint32_t ld_frame_ = 1000;
  uint32_t ld_target_frame_ = 0;
  uint8_t ld_state_ = 1;  // 1 = Play
  std::deque<uint8_t> ld_rx_fifo_;

  // Grand Products Up Scope Parallel Port 74374 + 6116 NVRAM + Intel 8255 PPI + Periscope State
  uint8_t prev_ciab_pra_ = 0xFF;
  uint8_t parallel_data_ = 0xFF;
  uint8_t upscope_addr_latch_ = 0;
  uint8_t upscope_data_latch_ = 0xFF;
  uint8_t upscope_ppi_regs_[4]{0xFF, 0x00, 0x00, 0x90};
  uint8_t upscope_lamps_ = 0;
  uint8_t periscope_x_ = 0x80;

  // Berlin S-Bahn DR Class 477 Simulator State
  uint8_t sbahn_notch_ = 0;
  uint8_t sbahn_brake_ = 0;
  uint8_t sbahn_signal_ = 0x01;  // Hl1 'Fahrt' (Clear)

  std::vector<uint8_t> sys_rom_;
  std::vector<uint8_t> mega_rom_;
  std::vector<uint8_t> nvram_;
  std::vector<uint8_t> zorro_ram_;
};

// ============================================================================
// Unified Amiga Busboards, PCI Bridges, Plug-In PCI Expansion Cards &
// Related Secondary Expansion Modules
// (MicroniK Z-3i / Z-2i / A500-Z2, Elbox Mediator PCI 1200 / 3000D / 4000D,
//  Matay Prometheus PCI, DCE G-REX 1200 / 4000D PCI, Elbox ZIV, RBM OnBoard,
//  Eagle Z2, AteoBus + Plug-In PCI GPUs, PCI Sound, PCI Network, PCI USB/IDE/TV)
// ============================================================================
struct BusboardInfo {
  int id;                     // 1..12
  const char* slug;
  const char* name;
  const char* manufacturer;
  int year;
  bool provides_z2;           // Unlocks Zorro II slots on host machine
  bool provides_z3;           // Unlocks Zorro III slots on host machine
  bool provides_pci;          // Unlocks 4x PCI 2.1 expansion slots
  bool has_onboard_scsi;      // Onboard QLogic FAS216 / 123.device Fast SCSI-2 (MicroniK Z-3i)
  uint16_t manuf_id;          // Zorro II/III AutoConfig Manufacturer ID
  uint8_t prod_id;            // Zorro II/III AutoConfig Product ID
  uint16_t compat_mask;       // Bit 1=A500/A500+, Bit 4=A1200, Bit 5=A1500/A2000/A2500, Bit 6=A3000, Bit 7=A4000
  const char* driver_adf;
  const char* manual_txt;
  const char* manual_pdf;
};

struct PciChildCardInfo {
  int id;
  const char* name;
  const char* chipset;
  uint16_t vendor_id;
  uint16_t device_id;
  uint32_t class_code;        // 24-bit PCI class/subclass/prog-if
  const char* amiga_driver;
};

// Secondary Expansion Flags bitmask (for Config::secondary_exp_flags):
// Bit 0 (0x01): Phase 5 Blizzard SCSI Kit IV (Fast SCSI-2 1230scsi.device + 2nd SIMM socket for Blizzard 1230-IV/1240/1260)
// Bit 1 (0x02): Phase 5 CyberSCSI Mk-II Module (Fast SCSI-2 cybscsi.device for CyberStorm Mk-II)
// Bit 2 (0x04): Phase 5 BlizzardVision PPC / CyberVision PPC Local-Bus Permedia 2 8 MB RTG
// Bit 3 (0x08): Village Tronic Picasso IV Local Modules (Concierto IV 16-bit Audio/MIDI + Pablo II Video + Paloma IV TV)
// Bit 4 (0x10): MNT ZZ9000AX 16-bit Audio Module (zz9000ax.audio on MNT ZZ9000)
// Bit 5 (0x20): Clockport / X-Surf 100 Secondary Expansion (RapidRoad / Subway USB Host Controller)

class PciBusBoard {
 public:
  static constexpr int kBusboardCount = 12;
  static constexpr int kCardCount = 12;
  static constexpr int kPciGpuCount = 9;
  static constexpr int kPciSoundCount = 3;
  static constexpr int kPciNetCount = 3;
  static constexpr int kPciUsbCount = 3;

  static const BusboardInfo* card_info(int card_id);
  static bool is_compatible(int card_id, bool is_a500_series, bool is_a1200,
                            bool is_a2000_series, bool is_a3000, bool is_a4000);

  static const PciChildCardInfo* gpu_info(int id);
  static const PciChildCardInfo* sound_info(int id);
  static const PciChildCardInfo* net_info(int id);
  static const PciChildCardInfo* usb_info(int id);

  void reset(int busboard_id, int pci_gpu_id = 0, int pci_sound_id = 0,
             int pci_net_id = 0, int pci_usb_id = 0, bool z3_bus_available = false);

  bool enabled() const { return busboard_id_ >= 1 && busboard_id_ <= kBusboardCount; }
  int card_id() const { return busboard_id_; }
  const BusboardInfo* info() const { return card_info(busboard_id_); }
  uint16_t manuf_id() const { return info() ? info()->manuf_id : 0; }
  uint8_t prod_id() const { return info() ? info()->prod_id : 0; }

  bool provides_z2() const { return enabled() && info() && info()->provides_z2; }
  bool provides_z3() const { return enabled() && info() && info()->provides_z3; }
  bool provides_pci() const { return enabled() && info() && info()->provides_pci; }

  int pci_gpu_id() const { return provides_pci() ? pci_gpu_id_ : 0; }
  int pci_sound_id() const { return provides_pci() ? pci_sound_id_ : 0; }
  int pci_net_id() const { return provides_pci() ? pci_net_id_ : 0; }
  int pci_usb_id() const { return provides_pci() ? pci_usb_id_ : 0; }
  int gpu_card() const { return pci_gpu_id(); }
  int sound_card() const { return pci_sound_id(); }
  int net_card() const { return pci_net_id(); }
  int usb_card() const { return pci_usb_id(); }
  int populated_pci_slots() const {
    if (!provides_pci()) return 0;
    return (pci_gpu_id_ > 0 ? 1 : 0) + (pci_sound_id_ > 0 ? 1 : 0) +
           (pci_net_id_ > 0 ? 1 : 0) + (pci_usb_id_ > 0 ? 1 : 0);
  }

  bool configured() const { return configured_; }
  bool is_z3_mode() const { return z3_mode_; }
  uint32_t base_addr() const { return base_addr_; }

  // Read/write 32-bit PCI Configuration Space for slot (0=GPU, 1=Sound, 2=Net, 3=USB/IDE/TV), reg_offset (0x00..0xFC)
  uint32_t pci_config_read32(int slot, uint8_t reg_offset) const;
  void pci_config_write32(int slot, uint8_t reg_offset, uint32_t val);

  bool autoconfig_read(uint32_t addr, uint8_t& val) const;
  bool autoconfig_write(uint32_t addr, uint8_t val);
  bool mem_read8(uint32_t addr, uint8_t& val) const;
  bool mem_write8(uint32_t addr, uint8_t val);

 private:
  int busboard_id_ = 0;
  int pci_gpu_id_ = 0;
  int pci_sound_id_ = 0;
  int pci_net_id_ = 0;
  int pci_usb_id_ = 0;
  bool z3_mode_ = false;
  bool configured_ = false;
  bool shut_up_ = false;
  uint16_t cfg_hi_ = 0;
  uint8_t cfg_lo_ = 0;
  uint32_t base_addr_ = 0;
  uint32_t pci_cfg_addr_ = 0;  // 0x80000000 | (slot << 11) | reg
  uint32_t pci_bar0_[4]{0x40000000u, 0x41000000u, 0x41010000u, 0x41020000u};
  uint32_t pci_bar1_[4]{0x40800000u, 0x41001000u, 0x41011000u, 0x41021000u};
  uint16_t pci_cmd_[4]{0x0007u, 0x0007u, 0x0007u, 0x0007u};
  uint8_t window_bank_ = 0;
};

}  // namespace a500
