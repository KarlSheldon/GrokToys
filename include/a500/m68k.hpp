#pragma once

#include "a500/bus.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace a500 {

class M68kJit;

// Motorola MC68000 / MC68EC030 (+ MC68882 FPU) interpreter.
//
// Modelled on the M68000 and M68030 User's Manuals (instruction set, brief and
// full extension words, exception stack frames, condition codes, control
// registers, bitfields, 64-bit mul/div, and exact M68000UM Section 8 cycle
// timings).
class M68k {
 public:
  explicit M68k(Bus& bus);
  ~M68k();

  // Translated code (m68k_jit.hpp). Null when this PC cannot do it.
  M68kJit* jit();
  // Can the next instruction be one of translated code? After refresh_cpu_cache.
  bool jit_possible() const {
    return cached_cpu_030_ && !cached_24bit_bus_ && !cached_mmu_active_ && !cached_cpu_080_ && !stopped && !halted &&
           (sr & (SR_T | SR_T0)) == 0;
  }
  // One instruction on behalf of translated code, without a look at interrupts. False when it
  // reaches something other than memory; the registers can have changed then.
  bool help_jit();

  void reset();
  // Execute one instruction, or spin one time slice while STOP'd.
  void step();
  // The same for a caller that runs many: refresh_cpu_cache first, and after a change of the
  // processor or its MMU from outside.
  void step_same_model();
  // That many steps of a stopped CPU without an interrupt.
  void wait_stopped(int steps) {
    cycles += static_cast<uint64_t>(steps) * 4;
    last_ipl_ = 0;
  }
  void refresh_cpu_cache();

  uint32_t d[8]{};
  uint32_t d_hi[8]{};  // 68060-64 high halves; 32-bit software never reads these
  uint32_t a[8]{};  // a[7] is the active stack pointer
  uint32_t usp = 0;
  uint32_t ssp = 0;  // ISP (Interrupt Stack Pointer on 68030, SSP on 68000)
  uint32_t msp = 0;  // MSP (Master Stack Pointer on 68EC030)
  uint32_t pc = 0;
  uint16_t sr = 0x2700;
  uint64_t cycles = 0;
  bool stopped = false;
  bool halted = false;

  // 68EC030 / 68040 / 68060 / 68080 supervisor control registers (MOVEC).
  uint32_t vbr = 0;
  uint32_t cacr = 0;
  uint32_t caar = 0;
  uint32_t sfc = 0;
  uint32_t dfc = 0;
  uint32_t pcr = 0;    // 68060 / 68080 Processor Configuration Register ($808)
  uint32_t buscr = 0;  // 68060 Bus Control Register ($008)
  uint32_t iepc = 0;   // 68080 Instruction Exception PC ($80A)
  uint32_t depc = 0;   // 68080 Data Exception PC ($80B)

  // Apollo 68080 (Viper) extended register banks:
  // d_high[0..7] = D8..D15, b_reg[0..7] = B0..B7 (A8..A15), e_reg[0..23] = E0..E23 (64-bit AMMX).
  uint32_t d_high[8]{};
  uint32_t b_reg[8]{};
  uint64_t e_reg[24]{};

  // 68881 / 68882 / 68040 / 68060 / 68080 FPU register file.
  double fp[8]{};
  uint32_t fpcr = 0;
  uint32_t fpsr = 0;
  uint32_t fpiar = 0;

  // Last instruction program counter and opcode, for diagnostics.
  uint32_t last_pc = 0;
  uint16_t last_op = 0;
  uint32_t trace_ring[64]{};
  int trace_pos = 0;

  std::string dump_state() const;

  static constexpr uint16_t SR_C = 0x0001;
  static constexpr uint16_t SR_V = 0x0002;
  static constexpr uint16_t SR_Z = 0x0004;
  static constexpr uint16_t SR_N = 0x0008;
  static constexpr uint16_t SR_X = 0x0010;
  static constexpr uint16_t SR_I = 0x0700;
  static constexpr uint16_t SR_M = 0x1000;
  static constexpr uint16_t SR_S = 0x2000;
  static constexpr uint16_t SR_T0 = 0x4000;
  static constexpr uint16_t SR_T = 0x8000;

  void configure_mmu(uint64_t crp, uint32_t tc, uint32_t tt0) {
    mmu_crp = crp;
    mmu_tc = tc;
    mmu_tt0 = tt0;
    mmu_itt0 = tt0;
    mmu_dtt0 = tt0;
    mmu_flush_atc();
  }
  uint32_t mmu_tc_reg() const { return mmu_tc; }
  uint32_t mmu_tt0_reg() const { return mmu_tt0; }
  uint64_t mmu_drp_reg() const { return mmu_drp; }
  uint16_t mmu_bad_reg(int idx) const { return mmu_bad[idx & 7]; }
  uint16_t mmu_mmusr_reg() const { return mmu_mmusr; }
  uint16_t mmu_read16(uint32_t addr) { refresh_cpu_cache(); return read16(addr); }

  // Motorola MC68451 32-Segment MMU configuration & I/O interface
  struct M68451Desc {
    uint16_t lba = 0;       // Logical Base Address (bits 23..8)
    uint16_t lam = 0;       // Logical Address Mask (bits 23..8)
    uint16_t pba = 0;       // Physical Base Address (bits 23..8)
    uint8_t asn = 0;        // Address Space Number
    uint8_t ssr = 0;        // Segment Status: bit0=E, bit1=WP, bit2=U, bit3=I, bit4=M
    uint8_t asm_mask = 0;   // Address Space Mask
  };
  void m68451_set_enabled(bool on) { m68451_enabled_ = on; mmu_flush_atc(); }
  uint8_t m68451_lsr() const { return m68451_lsr_; }
  void m68451_set_descriptor(int idx, uint16_t lba, uint16_t lam, uint16_t pba,
                             uint8_t asn = 0, uint8_t ssr = 0x01, uint8_t asm_mask = 0x00);
  const M68451Desc& m68451_descriptor(int idx) const { return m68451_desc_[idx & 31]; }
  void m68451_set_ast(int fc, uint8_t asn) { m68451_ast_[fc & 15] = asn; }
  void m68451_write_reg8(uint32_t off, uint8_t val);
  uint8_t m68451_read_reg8(uint32_t off) const;

  // Motorola MC68461 Memory Management Controller (512-entry hardware TLB / page table)
  struct M68461Entry {
    uint32_t phys_page = 0;
    bool valid = false;
    bool wp = false;
    bool sup = false;
    bool used = false;
    bool mod = false;
  };
  void m68461_set_enabled(bool on) { m68461_enabled_ = on; mmu_flush_atc(); }
  bool m68461_enabled() const { return m68461_enabled_; }
  void m68461_map_page(uint32_t vpage, uint32_t ppage, bool wp = false, bool sup = false);
  M68461Entry m68461_entry(uint32_t vpage) const {
    return m68461_tlb_.size() == 512u ? m68461_tlb_[vpage & 511u] : M68461Entry{};
  }

  // 68080 AMMX 64-bit register read/write helper (idx 0..7 = D0..D7 pair/64-bit, 8..31 = E0..E23)
  uint64_t ammx_reg(int idx) const;
  void set_ammx_reg(int idx, uint64_t val);

  uint64_t d64(int r) const { return (static_cast<uint64_t>(d_hi[r & 7]) << 32) | d[r & 7]; }
  void set_d64(int r, uint64_t v) {
    d[r & 7] = static_cast<uint32_t>(v);
    d_hi[r & 7] = static_cast<uint32_t>(v >> 32);
  }
  // The 68060-64 instructions (src/cpu/m68k_ext64.cpp, docs/M68060-64.md).
  bool ext64_present() const;
  void exec_64();

  [[noreturn]] void illegal_64();
  uint32_t ea_64(int mode, int reg, bool writing);
  uint64_t source_64(int mode, int reg);
  uint64_t address_64(int mode, int reg, uint32_t size);
  uint8_t* memory_64(uint64_t addr, uint64_t bytes, bool write);
  uint64_t load_64(uint64_t addr, uint32_t size);
  void store_64(uint64_t addr, uint32_t size, uint64_t value);
  void copy_64(int dn, int reg);
  void set_nz_64(uint64_t v);

  // The MMU for addresses above 4 GB (src/cpu/m68k_mmu64.cpp). Below, the 68060's own one works.
  struct Mmu64 {
    struct Entry {
      uint64_t tag = 0;
      uint64_t physical = 0;
      bool valid = false;
      bool writable = false;
    };
    uint64_t tc = 0, urp = 0, srp = 0, tt[2]{}, mmusr = 0, fault_address = 0;
    Entry atc[64]{};
  };
  Mmu64 mmu64_;
  bool mmu64_on() const { return (mmu64_.tc & 0x8000) != 0; }
  void exec_mmu64(uint16_t ext);
  void mmu64_flush();
  [[noreturn]] void fault_64(uint64_t addr, bool write, uint64_t status);
  uint64_t walk_64(uint64_t addr, bool write, bool sup, bool mark);
  uint64_t translate_64(uint64_t addr, bool write, bool sup);
  uint64_t load_translated_64(uint64_t addr, uint32_t size);
  void store_translated_64(uint64_t addr, uint32_t size, uint64_t value);
  bool physical_ram_64(uint64_t addr, uint32_t size) const;
  uint64_t physical_load_64(uint64_t addr, uint32_t size);
  void physical_store_64(uint64_t addr, uint32_t size, uint64_t value);

  // What a 32-bit operating system does not know of and cannot save: the upper halves of
  // D0-D7 and the progress of a COPY64. Every exception saves it for the interrupted code,
  // which is recognised by its stack, and RTE brings it back.
  struct Ext64State {
    uint32_t d_hi[8]{};
    uint32_t copied = 0;
    uint32_t copy_pc = 0;
    uint64_t serial = 0;
  };
  void save_ext64(uint32_t sp);
  void restore_ext64();
  void reset_ext64();
  std::unordered_map<uint64_t, Ext64State> ext64_saved_;
  uint64_t ext64_serial_ = 0;
  uint32_t copied_ = 0;   // quadwords that the COPY64 at copy_pc_ has done so far
  uint32_t copy_pc_ = 0;
  uint32_t step_a7_ = 0;

  void sync_sp_from_a7();
  void load_a7_from_sr(uint16_t new_sr);
  void write_sr(uint16_t new_sr);

 private:
  friend class M68kJit;
  friend struct JitCompiler;
  Bus& bus_;
  std::unique_ptr<M68kJit> jit_;
  bool jit_tried_ = false;
  bool helping_ = false;     // help_jit runs: only memory may be reached
  bool jit_watches_ = false; // writes are reported to it
  struct HelpedWrite {
    uint32_t addr, size, old;
  };
  std::vector<HelpedWrite> helped_writes_;  // by the instruction that help_jit runs
  void plain_only(uint32_t addr, uint32_t size, bool write);
  void report_write(uint32_t addr, uint32_t size);
  int last_ipl_ = 0;
  bool handling_fault_ = false;
  bool fpu_null_state_ = true;
  uint32_t op_pc_ = 0;
  uint16_t ir_ = 0;
  int mmu_fc_override_ = -1;
  uint16_t rex_prefix_ = 0;  // Apollo 68080 $71xx register bank extension prefix

  // PMMU / 68851 / 68030 / 68040 / 68060 / 68080 MMU state.
  uint64_t mmu_crp = 0;
  uint64_t mmu_srp = 0;
  uint64_t mmu_drp = 0;  // MC68851 DMA Root Pointer
  uint32_t mmu_tc = 0;
  uint32_t mmu_tt0 = 0;
  uint32_t mmu_tt1 = 0;
  uint32_t mmu_itt0 = 0;
  uint32_t mmu_itt1 = 0;
  uint32_t mmu_dtt0 = 0;
  uint32_t mmu_dtt1 = 0;
  uint16_t mmu_mmusr = 0;
  uint16_t mmu_pcsr = 0;
  uint8_t mmu_cal = 0;
  uint8_t mmu_val = 0;
  uint8_t mmu_scc = 0;
  uint16_t mmu_bad[8]{};
  uint16_t mmu_bac[8]{};
  struct AtcEntry {
    uint32_t tag = 0;
    uint32_t phys = 0;
    bool valid = false;
    bool wp = false;
    bool sup = false;
    bool mod = false;
  };
  AtcEntry mmu_atc_[64]{};

  // MC68451 32-segment MMU state
  bool m68451_enabled_ = false;
  M68451Desc m68451_desc_[32]{};
  M68451Desc m68451_ac_{};
  uint8_t m68451_ast_[16]{};
  uint8_t m68451_dp_ = 0;
  uint8_t m68451_rdp_ = 0;
  uint8_t m68451_gsr_ = 0;
  uint8_t m68451_lsr_ = 0;
  uint8_t m68451_ivr_ = 0x0F;

  // MC68461 512-entry MMC state
  bool m68461_enabled_ = false;
  std::vector<M68461Entry> m68461_tlb_;

  struct BusFault {};

  uint16_t fetch();
  uint8_t read8(uint32_t addr);
  uint16_t read16(uint32_t addr);
  uint32_t read32(uint32_t addr);
  void write8(uint32_t addr, uint8_t v);
  void write16(uint32_t addr, uint16_t v);
  void write32(uint32_t addr, uint32_t v);

  void push16(uint16_t v);
  void push32(uint32_t v);
  uint16_t pop16();
  uint32_t pop32();

  void set_supervisor(bool on);
  void group2(int vector, uint32_t stacked_pc, int format = 0, uint32_t fault_addr = 0);
  void address_error(uint32_t addr, bool is_read, bool instr = false);
  void bus_error(uint32_t addr, bool write, bool instr);
  void illegal(uint32_t stacked_pc);
  void privilege();
  void service_interrupt();

  static constexpr uint32_t mask_of(int size) {
    return size == 1 ? 0xffu : (size == 2 ? 0xffffu : 0xffffffffu);
  }
  static constexpr int msb_of(int size) {
    return size == 1 ? 7 : (size == 2 ? 15 : 31);
  }
  static constexpr uint32_t sext(uint32_t v, int size) {
    return size == 1 ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(v)))
         : size == 2 ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(v)))
                     : v;
  }
  static constexpr int ea_delta(int reg, int size) {
    return (size == 1 && reg == 7) ? 2 : size;
  }

  uint32_t dn(int r, int size) const { return d[r] & mask_of(size); }
  void set_dn(int r, int size, uint32_t v) {
    if (size == 4) d[r] = v;
    else {
      uint32_t m = mask_of(size);
      d[r] = (d[r] & ~m) | (v & m);
    }
  }

  uint32_t read_imm(int size);
  uint32_t decode_ext_ea(uint32_t base, bool base_valid);
  uint32_t ea_compute(int mode, int reg, int size, bool writing);
  // rmw: remember the address so the following write_ea does not fetch extensions again.
  uint32_t read_ea(int mode, int reg, int size, bool rmw = false);
  void write_ea(int mode, int reg, int size, uint32_t v);
  uint32_t last_ea_ = 0;
  bool reuse_ea_ = false;
  uint32_t ea_control(int mode, int reg);

  void set_nz(uint32_t v, int size) {
    uint32_t m = mask_of(size);
    v &= m;
    uint16_t s = static_cast<uint16_t>(sr & ~(SR_N | SR_Z));
    if (v & (1u << msb_of(size))) s |= SR_N;
    if (v == 0) s |= SR_Z;
    sr = s;
  }
  void set_logic(uint32_t v, int size) {
    uint32_t m = mask_of(size);
    v &= m;
    uint16_t s = static_cast<uint16_t>(sr & ~(SR_N | SR_Z | SR_V | SR_C));
    if (v & (1u << msb_of(size))) s |= SR_N;
    if (v == 0) s |= SR_Z;
    sr = s;
  }

  void apply_add(uint32_t dst, uint32_t src, int x, int size, bool sticky_z, bool write_flags,
                 uint32_t& res);
  void apply_sub(uint32_t dst, uint32_t src, int x, int size, bool sticky_z, bool write_flags,
                 uint32_t& res);

  bool condition(int cc) const;
  void branch(int disp8);
  void exec(uint16_t op);
  void exec_move(uint16_t op);
  void exec_bit_movep(uint16_t op);
  void exec_bitfield(uint16_t op);
  void exec_mul_long(uint16_t op);
  void exec_div_long(uint16_t op);
  void exec_cas(uint16_t op);
  void exec_cmp2_chk2(uint16_t op);
  void exec_fpu(uint16_t op);
  void exec_mmu(uint16_t op);
  void exec_ammx(uint16_t op);
  bool mmu_active() const;
  uint32_t mmu_translate(uint32_t addr, bool write, bool instr);
  void mmu_flush_atc();
  void mmu_flush_addr(uint32_t addr);
  void do_shift(int kind, int dir, int size, uint32_t& value, int count);

  void movem(uint16_t op);
  void mul_div(uint16_t op, bool is_div, bool is_signed);
  void addsub_group(uint16_t op, bool is_sub);
  void bcd_add(uint8_t dst, uint8_t src, int x, uint8_t& res, bool& carry);
  void compare(uint32_t dst, uint32_t src, int size);
  void bcd_overflow(unsigned bits);
  void bcd_sub(uint8_t dst, uint8_t src, int x, uint8_t& res, bool& carry);

  // Hot-path cached CPU/MMU flags refreshed at instruction start & MMU changes
  bool cached_mmu_active_ = false;
  bool cached_24bit_bus_ = true;
  bool cached_cpu_010_plus_ = false;
  bool cached_cpu_030_ = false;
  bool cached_cpu_040_plus_ = false;
  bool cached_cpu_060_plus_ = false;
  bool cached_cpu_080_ = false;
};

}  // namespace a500
