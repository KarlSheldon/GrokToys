#include "a500/m68k.hpp"
#include "a500/m68k_jit.hpp"

#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <sstream>

namespace a500 {

namespace {
inline int popcount16(uint16_t x) { return std::popcount(x); }

// What DIVU.W and DIVS.W take on a 68000, with the opcode: its microcode subtracts and shifts
// bit by bit, and gives up at once when the result does not fit.
int divu_cycles_68000(uint32_t dividend, uint16_t divisor) {
  if ((dividend >> 16) >= divisor) return 10;
  const uint32_t high = static_cast<uint32_t>(divisor) << 16;
  int n = 38;
  for (int i = 0; i < 15; ++i) {
    const bool top = (dividend & 0x80000000u) != 0;
    dividend <<= 1;
    if (top) {
      dividend -= high;
    } else {
      n += 2;
      if (dividend >= high) {
        dividend -= high;
        --n;
      }
    }
  }
  return n * 2;
}

int divs_cycles_68000(int32_t dividend, int16_t divisor) {
  const uint32_t n1 = dividend < 0 ? 0u - static_cast<uint32_t>(dividend) : static_cast<uint32_t>(dividend);
  const uint32_t n2 = static_cast<uint32_t>(divisor < 0 ? -static_cast<int32_t>(divisor) : divisor);
  int n = dividend < 0 ? 7 : 6;
  if ((n1 >> 16) >= n2) return (n + 2) * 2;
  n += 55;
  if (divisor >= 0) n += dividend >= 0 ? -1 : 1;
  const uint32_t q = n1 / n2;
  for (int bit = 15; bit > 0; --bit) n += (q >> bit & 1) == 0;
  return n * 2;
}

inline int clz32(uint32_t x) {
  if (x == 0) return 32;
  int n = 0;
  if ((x & 0xFFFF0000u) == 0) { n += 16; x <<= 16; }
  if ((x & 0xFF000000u) == 0) { n += 8;  x <<= 8; }
  if ((x & 0xF0000000u) == 0) { n += 4;  x <<= 4; }
  if ((x & 0xC0000000u) == 0) { n += 2;  x <<= 2; }
  if ((x & 0x80000000u) == 0) { n += 1; }
  return n;
}
}  // namespace

M68k::M68k(Bus& bus) : bus_(bus) {}
M68k::~M68k() = default;

M68kJit* M68k::jit() {
  if (!jit_tried_) {
    jit_tried_ = true;
    auto j = std::make_unique<M68kJit>(*this, bus_);
    if (j->ready()) jit_ = std::move(j);
    jit_watches_ = jit_ != nullptr;
  }
  return jit_.get();
}

void M68k::plain_only(uint32_t addr, uint32_t size, bool write) {
  if (!jit_->plain(addr, size, write)) throw M68kJit::Retry();
}
void M68k::report_write(uint32_t addr, uint32_t size) {
  if (helping_) {
    plain_only(addr, size, true);
    uint32_t old = 0;
    for (uint32_t i = 0; i < size; ++i) old = old << 8 | bus_.read8(addr + i);
    helped_writes_.push_back({addr, size, old});
  }
  jit_->wrote(addr, size);
}

void M68k::reset() {
  sr = 0x2700;
  vbr = 0;
  cacr = 0;
  caar = 0;
  sfc = 0;
  dfc = 0;
  msp = 0;
  buscr = 0;
  iepc = 0;
  depc = 0;
  rex_prefix_ = 0;
  if (bus_.cpu_model() == Bus::CpuModel::M68080) {
    pcr = 0x04800100u;  // Apollo Core 68080 (Viper) ID
  } else if (bus_.cpu_model() == Bus::CpuModel::M68060) {
    pcr = 0x04300100u;  // Motorola MC68060 Full ID
  } else if (bus_.cpu_model() == Bus::CpuModel::M68LC060 || bus_.cpu_model() == Bus::CpuModel::M68EC060) {
    pcr = 0x04310100u;  // Motorola MC68LC060 / MC68EC060 ID
  } else {
    pcr = 0;
  }
  for (uint32_t& r : d_high) r = 0;
  for (uint32_t& r : d_hi) r = 0;
  for (uint32_t& r : b_reg) r = 0;
  for (uint64_t& r : e_reg) r = 0;
  for (double& f : fp) f = 0.0;
  fpcr = 0;
  fpsr = 0;
  fpiar = 0;
  fpu_null_state_ = true;
  mmu_crp = 0;
  mmu_srp = 0;
  mmu_drp = 0;
  mmu_tc = 0;
  mmu_tt0 = 0;
  mmu_tt1 = 0;
  mmu_itt0 = 0;
  mmu_itt1 = 0;
  mmu_dtt0 = 0;
  mmu_dtt1 = 0;
  mmu_mmusr = 0;
  mmu_pcsr = 0;
  mmu_cal = 0;
  mmu_val = 0;
  mmu_scc = 0;
  for (int i = 0; i < 8; ++i) {
    mmu_bad[i] = 0;
    mmu_bac[i] = 0;
  }
  mmu_flush_atc();
  handling_fault_ = false;
  reset_ext64();
  stopped = false;
  halted = false;
  last_ipl_ = 0;
  ssp = read32(0);
  a[7] = ssp;
  usp = 0;
  pc = read32(4);
  cycles = 0;
  if (jit_) jit_->forget_map();
}

bool M68k::mmu_active() const {
  if (!bus_.cpu_mmu()) return false;
  const auto mm = bus_.mmu_model();
  if (mm == Bus::MmuModel::M68451) return m68451_enabled_;
  if (mm == Bus::MmuModel::M68461 && m68461_enabled_) return true;
  if ((mmu_tc & 0x80000000u) != 0) return true;
  if (bus_.cpu_040_plus() && (mmu_tc & 0x00008000u) != 0) return true;
  return false;
}

void M68k::refresh_cpu_cache() {
  const auto m = bus_.cpu_model();
  cached_cpu_010_plus_ = (m != Bus::CpuModel::M68000 && m != Bus::CpuModel::M68EC000);
  cached_cpu_030_ = (static_cast<int>(m) >= static_cast<int>(Bus::CpuModel::M68EC020));
  cached_cpu_040_plus_ = (static_cast<int>(m) >= static_cast<int>(Bus::CpuModel::M68EC040));
  cached_cpu_060_plus_ = (static_cast<int>(m) >= static_cast<int>(Bus::CpuModel::M68EC060));
  cached_cpu_080_ = (m == Bus::CpuModel::M68080);
  cached_24bit_bus_ = bus_.cpu_24bit_bus();
  cached_mmu_active_ = mmu_active();
}

std::string M68k::dump_state() const {
  std::ostringstream o;
  o << "PC=" << std::hex << pc << " SR=" << sr << " SSP=" << ssp << " USP=" << usp;
  if (bus_.cpu_030()) o << " MSP=" << msp << " VBR=" << vbr << " CACR=" << cacr;
  o << "\n";
  for (int i = 0; i < 8; ++i) o << "D" << i << "=" << d[i] << " ";
  o << "\n";
  for (int i = 0; i < 8; ++i) o << "A" << i << "=" << a[i] << " ";
  o << "\nlast op @" << last_pc << " = " << last_op << "\ntrace:";
  for (int i = 0; i < 64; ++i) {
    uint32_t p = trace_ring[(trace_pos + i) & 63];
    if (p) o << " " << p;
  }
  o << "\n";
  return o.str();
}

void M68k::sync_sp_from_a7() {
  if ((sr & SR_S) == 0) {
    usp = a[7];
  } else if (cached_cpu_030_ && (sr & SR_M)) {
    msp = a[7];
  } else {
    ssp = a[7];
  }
}

void M68k::load_a7_from_sr(uint16_t new_sr) {
  if ((new_sr & SR_S) == 0) {
    a[7] = usp;
  } else if (cached_cpu_030_ && (new_sr & SR_M)) {
    a[7] = msp;
  } else {
    a[7] = ssp;
  }
}

void M68k::write_sr(uint16_t new_sr) {
  sync_sp_from_a7();
  uint16_t mask = cached_cpu_030_ ? 0xF71Fu : 0xA71Fu;
  sr = static_cast<uint16_t>(new_sr & mask);
  load_a7_from_sr(sr);
}

uint8_t M68k::read8(uint32_t addr) {
  if (cached_mmu_active_) addr = mmu_translate(addr, false, false);
  if (cached_24bit_bus_) addr &= 0x00FFFFFFu;
  cycles += 4;
  if (helping_) plain_only(addr, 1, false);
  return bus_.read8(addr);
}

uint16_t M68k::read16(uint32_t addr) {
  if (addr & 1) {
    if (!cached_cpu_030_) {
      address_error(addr, true);
      throw BusFault();
    }
    cycles += 6;
    uint32_t a0 = addr, a1 = addr + 1;
    if (cached_mmu_active_) {
      a0 = mmu_translate(a0, false, false);
      a1 = mmu_translate(a1, false, false);
    }
    if (cached_24bit_bus_) {
      a0 &= 0x00FFFFFFu;
      a1 &= 0x00FFFFFFu;
    }
    if (helping_) plain_only(a0, 2, false);
    uint16_t hi = bus_.read8(a0);
    uint16_t lo = bus_.read8(a1);
    return static_cast<uint16_t>((hi << 8) | lo);
  }
  if (cached_mmu_active_) addr = mmu_translate(addr, false, false);
  if (cached_24bit_bus_) addr &= 0x00FFFFFFu;
  cycles += 4;
  if (helping_) plain_only(addr, 2, false);
  return bus_.read16(addr);
}

uint32_t M68k::read32(uint32_t addr) {
  if (cached_cpu_030_ && !cached_24bit_bus_ && (addr & 3) == 0 && addr >= 0x07000000u &&
      !cached_mmu_active_) {
    // 32-bit bus transfer (Motherboard 32-bit Ramsey Fast RAM $07000000+, CPU Local 32/64-bit Fast RAM $08000000+,
    // and Zorro III 32-bit Fast RAM / I/O $10000000+) completes in a single 4-clock bus cycle.
    // 16-bit memory (Chip RAM, Slow RAM, and Zorro II Fast RAM < $01000000) falls through to two 16-bit transfers.
    cycles += 4;
    if (helping_) plain_only(addr, 4, false);
    uint32_t hi = bus_.read16(addr);
    uint32_t lo = bus_.read16(addr + 2);
    return (hi << 16) | lo;
  }
  uint32_t hi = read16(addr);
  uint32_t lo = read16(addr + 2);
  return (hi << 16) | lo;
}

void M68k::write8(uint32_t addr, uint8_t v) {
  if (cached_mmu_active_) addr = mmu_translate(addr, true, false);
  if (cached_24bit_bus_) addr &= 0x00FFFFFFu;
  cycles += 4;
  if (jit_watches_) report_write(addr, 1);
  bus_.write8(addr, v);
}

void M68k::write16(uint32_t addr, uint16_t v) {
  if (addr & 1) {
    if (!cached_cpu_030_) {
      address_error(addr, false);
      throw BusFault();
    }
    cycles += 6;
    uint32_t a0 = addr, a1 = addr + 1;
    if (cached_mmu_active_) {
      a0 = mmu_translate(a0, true, false);
      a1 = mmu_translate(a1, true, false);
    }
    if (cached_24bit_bus_) {
      a0 &= 0x00FFFFFFu;
      a1 &= 0x00FFFFFFu;
    }
    if (jit_watches_) report_write(a0, 1), report_write(a1, 1);
    bus_.write8(a0, static_cast<uint8_t>(v >> 8));
    bus_.write8(a1, static_cast<uint8_t>(v));
    return;
  }
  if (cached_mmu_active_) addr = mmu_translate(addr, true, false);
  if (cached_24bit_bus_) addr &= 0x00FFFFFFu;
  cycles += 4;
  if (jit_watches_) report_write(addr, 2);
  bus_.write16(addr, v);
}

void M68k::write32(uint32_t addr, uint32_t v) {
  if (cached_cpu_030_ && !cached_24bit_bus_ && (addr & 3) == 0 && addr >= 0x07000000u &&
      !cached_mmu_active_) {
    // 32-bit bus transfer on CPU Fast RAM ($07000000..$0FFFFFFF) & Zorro III Fast RAM ($10000000+)
    cycles += 4;
    if (jit_watches_) report_write(addr, 4);
    bus_.write16(addr, static_cast<uint16_t>(v >> 16));
    bus_.write16(addr + 2, static_cast<uint16_t>(v));
    return;
  }
  write16(addr, static_cast<uint16_t>(v >> 16));
  write16(addr + 2, static_cast<uint16_t>(v));
}

uint16_t M68k::fetch() {
  if (pc & 1) {
    address_error(pc, true, true);
    throw BusFault();
  }
  // 68020/030 (CACR bit 0) and 68040/060/080 (CACR bit 15) on-chip instruction cache hits in 2 clocks
  // in Fast RAM (Z2 $200000..$9FFFFF, CPU Fast RAM $07000000+, Z3 Fast RAM $10000000+) and ROM ($E00000+),
  // but never on the 7.09 MHz Agnus Chip Bus (Chip RAM $000000..$1FFFFF or Slow RAM $A00000..$D7FFFF).
  const bool icache_on = cached_cpu_030_ && ((cacr & 0x00008001u) != 0);
  const bool fast_or_rom = (pc >= 0x00200000u && pc < 0x00A00000u) || pc >= 0x00E00000u;
  cycles += (icache_on && fast_or_rom) ? 2 : 4;
  uint32_t phys = cached_mmu_active_ ? mmu_translate(pc, false, true) : pc;
  if (cached_24bit_bus_) phys &= 0x00FFFFFFu;
  uint16_t w = bus_.read16(phys);
  pc += 2;
  return w;
}

void M68k::push16(uint16_t v) {
  a[7] -= 2;
  sync_sp_from_a7();
  write16(a[7], v);
}

void M68k::push32(uint32_t v) {
  push16(static_cast<uint16_t>(v));
  push16(static_cast<uint16_t>(v >> 16));
}

uint16_t M68k::pop16() {
  uint16_t v = read16(a[7]);
  a[7] += 2;
  sync_sp_from_a7();
  return v;
}

uint32_t M68k::pop32() {
  uint32_t hi = pop16();
  uint32_t lo = pop16();
  return (hi << 16) | lo;
}

void M68k::set_supervisor(bool on) {
  bool cur = (sr & SR_S) != 0;
  if (cur == on) return;
  sync_sp_from_a7();
  if (on) sr |= SR_S;
  else sr &= ~SR_S;
  load_a7_from_sr(sr);
}

void M68k::group2(int vector, uint32_t stacked_pc, int format, uint32_t fault_addr) {
  if (handling_fault_) {
    halted = true;
    throw BusFault();
  }
  handling_fault_ = true;
  uint16_t old = sr;
  save_ext64(a[7]);
  set_supervisor(true);
  sr &= ~(SR_T | SR_T0);
  bool is_irq = (vector >= 24 && vector <= 31);
  if (is_irq) {
    int level = vector - 24;
    sr = static_cast<uint16_t>((sr & ~SR_I) | (level << 8));
  }
  if (cached_cpu_010_plus_) {
    // 68010/68020/68EC030/68040/68060 exception frame includes Format/Vector Offset word at +6(SP).
    uint16_t voff = static_cast<uint16_t>((vector * 4) & 0x0FFFu);
    if (format == 2 && cached_cpu_030_) {
      push32(fault_addr);
      push16(static_cast<uint16_t>(0x2000u | voff));
    } else {
      push16(voff);
    }
    push32(stacked_pc);
    push16(old);
    if (is_irq && cached_cpu_030_ && (sr & SR_M)) {
      // M68030UM 8.1.9: Interrupt with M=1 switches to ISP and pushes a Format $1 throwaway frame.
      sync_sp_from_a7();
      uint16_t m_sr = sr;
      sr &= ~SR_M;
      load_a7_from_sr(sr);
      push16(static_cast<uint16_t>(0x1000u | voff));
      push32(stacked_pc);
      push16(m_sr);
    }
    pc = read32(vbr + static_cast<uint32_t>(vector * 4));
    cycles += 14;
  } else {
    // MC68000 group 1/2 frame is SR + PC only (M68000UM 9th ed., Figure 6-5).
    push32(stacked_pc);
    push16(old);
    pc = read32(static_cast<uint32_t>(vector * 4));
    // M68000UM Table 8-14, less the bus cycles above and that of the opcode: 34 for most, 38 for
    // CHK and zero divide, and 44 for an interrupt and 34 for trace, which have no opcode.
    cycles += is_irq ? 24 : (vector == 5 || vector == 6 || vector == 9) ? 14 : 10;
  }
  handling_fault_ = false;
  stopped = false;
}

void M68k::bus_error(uint32_t addr, bool write, bool instr) {
  if (handling_fault_) {
    handling_fault_ = false;
    halted = true;
    throw BusFault();
  }
  handling_fault_ = true;
  int fc_ovr = mmu_fc_override_;
  mmu_fc_override_ = -1;
  uint16_t old = sr;
  save_ext64(cached_mmu_active_ ? step_a7_ : a[7]);  // step() puts A7 back after an MMU fault
  set_supervisor(true);
  sr &= ~(SR_T | SR_T0);
  if (cached_cpu_030_) {
    // M68030 Format $A short bus cycle fault frame (16 words = 32 bytes).
    uint16_t fc = (fc_ovr >= 0)
                      ? static_cast<uint16_t>(fc_ovr & 7u)
                      : static_cast<uint16_t>((old & SR_S) ? (instr ? 6 : 5) : (instr ? 2 : 1));
    uint16_t fault_bits = 0x0100u;  // DF (Data Cycle Fault)
    if (instr) {
      if (addr == op_pc_ + 4u) {
        fault_bits = 0x4000u | 0x1000u;  // FB | RB (Stage B = op_pc + 4)
      } else if (addr == op_pc_ + 2u || (addr == op_pc_ && (addr & 0xFFFu) != 0xFFEu)) {
        fault_bits = 0x8000u | 0x2000u;  // FC | RC (Stage C)
      }
    }
    uint16_t ssw = static_cast<uint16_t>(fc | (write ? 0u : 0x0040u) | fault_bits);
    push16(0);
    push16(0);
    push32(0);
    push16(0);
    push16(0);
    push32(addr);  // +$10 Data Cycle Fault Address
    push16(0);     // +$0E Pipe Stage B
    push16(0);     // +$0C Pipe Stage C
    push16(ssw);   // +$0A Special Status Word
    push16(0);     // +$08 Internal Register
    push16(static_cast<uint16_t>(0xA000u | (2 * 4)));
    push32(op_pc_);
    push16(old);
    pc = read32(vbr + 2 * 4);
    cycles += 36;
  } else {
    push32(op_pc_);
    push16(old);
    pc = read32(2 * 4);
    cycles += 18;
  }
  handling_fault_ = false;
  stopped = false;
}

void M68k::address_error(uint32_t addr, bool is_read, bool instr) {
  if (handling_fault_) {
    handling_fault_ = false;
    halted = true;
    throw BusFault();
  }
  handling_fault_ = true;
  uint16_t old = sr;
  save_ext64(a[7]);
  set_supervisor(true);
  sr &= ~(SR_T | SR_T0);
  if (cached_cpu_030_) {
    // M68030 Format $A short bus/address fault frame (16 words = 32 bytes).
    for (int i = 0; i < 12; ++i) push16(0);
    push16(static_cast<uint16_t>(0xA000u | (3 * 4)));
    push32(op_pc_);
    push16(old);
    pc = read32(vbr + 3 * 4);
    cycles += 36;
  } else {
    // MC68000 bus/address-error frame (M68000UM Figure 6-7), lowest address first:
    // special status, access address, instruction register, SR, PC.
    // The rest of the status word holds what was in the instruction register. After a jump to an
    // odd address, the PC in the frame is 4 before it; otherwise 2 before the next word to fetch.
    const uint16_t fc = static_cast<uint16_t>(((old & SR_S) ? 4 : 0) | (instr ? 2 : 1));
    const uint16_t status =
        static_cast<uint16_t>((ir_ & 0xFFE0u) | (is_read ? 0x10u : 0u) | (instr ? 0x08u : 0u) | fc);
    push32(instr ? addr - 4 : pc - 2);
    push16(old);
    push16(ir_);
    push32(addr);
    push16(status);
    pc = read32(3 * 4);
    cycles += 18;
  }
  handling_fault_ = false;
  stopped = false;
}

void M68k::illegal(uint32_t stacked_pc) {
  int vector = 4;
  uint16_t op = ir_;
  if ((op & 0xF000) == 0xA000) {
    vector = 10;
    stacked_pc = op_pc_;
  } else if ((op & 0xF000) == 0xF000) {
    vector = 11;
    stacked_pc = op_pc_;
  }
  group2(vector, stacked_pc);
  throw BusFault();
}

void M68k::privilege() {
  // M68000UM 6.3.7: the saved PC is the first word of the privileged instruction.
  group2(8, op_pc_);
  throw BusFault();
}

void M68k::service_interrupt() {
  int level = bus_.interrupt_level();
  int mask = (sr >> 8) & 7;
  bool take = false;
  if (level == 7) take = last_ipl_ != 7;
  else if (level > mask) take = true;
  last_ipl_ = level;
  if (!take) return;
  try {
    group2(24 + level, pc);
  } catch (const BusFault&) {
  }
}

void M68k::apply_add(uint32_t dst, uint32_t src, int x, int size, bool sticky_z, bool write_flags,
                     uint32_t& res) {
  uint32_t m = mask_of(size);
  uint32_t sm = 1u << msb_of(size);
  dst &= m;
  src &= m;
  uint64_t sum = static_cast<uint64_t>(dst) + src + static_cast<uint32_t>(x);
  res = static_cast<uint32_t>(sum) & m;
  if (!write_flags) return;
  uint16_t s = static_cast<uint16_t>(sr & ~(SR_C | SR_X | SR_V | SR_N | (sticky_z ? 0 : SR_Z)));
  if (sum > m) s |= SR_C | SR_X;
  if (((~(dst ^ src)) & (dst ^ res) & sm) != 0) s |= SR_V;
  if (res & sm) s |= SR_N;
  if (sticky_z) {
    if (res != 0) s &= ~SR_Z;
  } else if (res == 0) {
    s |= SR_Z;
  }
  sr = s;
}

void M68k::apply_sub(uint32_t dst, uint32_t src, int x, int size, bool sticky_z, bool write_flags,
                     uint32_t& res) {
  uint32_t m = mask_of(size);
  uint32_t sm = 1u << msb_of(size);
  dst &= m;
  src &= m;
  uint64_t need = static_cast<uint64_t>(src) + static_cast<uint32_t>(x);
  bool borrow = static_cast<uint64_t>(dst) < need;
  res = static_cast<uint32_t>(static_cast<uint64_t>(dst) - need) & m;
  if (!write_flags) return;
  uint16_t s = static_cast<uint16_t>(sr & ~(SR_C | SR_X | SR_V | SR_N | (sticky_z ? 0 : SR_Z)));
  if (borrow) s |= SR_C | SR_X;
  if (((dst ^ src) & (dst ^ res) & sm) != 0) s |= SR_V;
  if (res & sm) s |= SR_N;
  if (sticky_z) {
    if (res != 0) s &= ~SR_Z;
  } else if (res == 0) {
    s |= SR_Z;
  }
  sr = s;
}

// CMP and the like: as a subtraction, but X stays.
void M68k::compare(uint32_t dst, uint32_t src, int size) {
  const uint16_t x = sr & SR_X;
  uint32_t res = 0;
  apply_sub(dst, src, 0, size, false, true, res);
  sr = static_cast<uint16_t>((sr & ~SR_X) | x);
}

bool M68k::condition(int cc) const {
  bool n = (sr & SR_N) != 0;
  bool z = (sr & SR_Z) != 0;
  bool v = (sr & SR_V) != 0;
  bool c = (sr & SR_C) != 0;
  switch (cc & 15) {
    case 0: return true;
    case 1: return false;
    case 2: return !c && !z;
    case 3: return c || z;
    case 4: return !c;
    case 5: return c;
    case 6: return !z;
    case 7: return z;
    case 8: return !v;
    case 9: return v;
    case 10: return !n;
    case 11: return n;
    case 12: return n == v;
    case 13: return n != v;
    case 14: return !z && (n == v);
    default: return z || (n != v);
  }
}

uint32_t M68k::read_imm(int size) {
  if (size == 1) return fetch() & 0xffu;
  if (size == 2) return fetch();
  uint32_t hi = fetch();
  return (hi << 16) | fetch();
}

uint32_t M68k::decode_ext_ea(uint32_t base, bool base_valid) {
  uint16_t ext = fetch();
  int xr = (ext >> 12) & 7;
  uint32_t xn = (ext & 0x8000) ? a[xr] : d[xr];
  if ((ext & 0x0800) == 0) xn = sext(xn, 2);
  if (cached_cpu_030_) {
    int scale = (ext >> 9) & 3;
    xn <<= scale;
    if (ext & 0x0100) {
      // M68020/68030 Full Extension Word (M68030UM Figure 2-12)
      bool bs = (ext & 0x0080) != 0;
      bool is = (ext & 0x0040) != 0;
      int bd_size = (ext >> 4) & 3;
      int iis = ext & 7;
      if (bd_size == 0) illegal(op_pc_ + 2);
      uint32_t b = (!bs && base_valid) ? base : 0;
      uint32_t idx = is ? 0 : xn;
      uint32_t bd = 0;
      if (bd_size == 2) bd = sext(fetch(), 2);
      else if (bd_size == 3) bd = read_imm(4);
      if (iis == 0) {
        cycles += 2;
        return b + bd + idx;
      }
      if ((is && iis >= 4) || iis == 4) illegal(op_pc_ + 2);
      bool post_index = !is && (iis >= 5);
      int od_size = iis & 3;
      uint32_t ptr_addr = post_index ? (b + bd) : (b + bd + idx);
      uint32_t ptr = read32(ptr_addr);
      uint32_t od = 0;
      if (od_size == 2) od = sext(fetch(), 2);
      else if (od_size == 3) od = read_imm(4);
      cycles += 4;
      return post_index ? (ptr + idx + od) : (ptr + od);
    }
  }
  cycles += 2;  // M68000UM Table 8-1: (d8,An,Xn) / (d8,PC,Xn) adds 2 internal index cycles
  auto disp = static_cast<int8_t>(ext & 0xff);
  return (base_valid ? base : 0u) + xn + static_cast<uint32_t>(static_cast<int32_t>(disp));
}

uint32_t M68k::ea_compute(int mode, int reg, int size, bool writing) {
  switch (mode) {
    case 0:
    case 1: return 0;
    case 2:
      return a[reg];
    case 3: {
      uint32_t addr = a[reg];
      a[reg] = addr + static_cast<uint32_t>(ea_delta(reg, size));
      if (reg == 7) sync_sp_from_a7();
      return addr;
    }
    case 4: {
      if (!writing) cycles += 2;  // M68000UM Table 8-1..8-3: -(An) 2-clock internal pre-decrement
      uint32_t addr = a[reg] - static_cast<uint32_t>(ea_delta(reg, size));
      a[reg] = addr;
      if (reg == 7) sync_sp_from_a7();
      return addr;
    }
    case 5: {
      auto disp = static_cast<int16_t>(fetch());
      return a[reg] + static_cast<uint32_t>(static_cast<int32_t>(disp));
    }
    case 6:
      return decode_ext_ea(a[reg], true);
    case 7:
      switch (reg) {
        case 0: {
          auto w = static_cast<int16_t>(fetch());
          return static_cast<uint32_t>(static_cast<int32_t>(w));
        }
        case 1: {
          uint32_t hi = fetch();
          return (hi << 16) | fetch();
        }
        case 2: {
          if (writing) illegal(op_pc_ + 2);
          uint32_t ext_at = pc;
          auto disp = static_cast<int16_t>(fetch());
          return ext_at + static_cast<uint32_t>(static_cast<int32_t>(disp));
        }
        case 3: {
          if (writing) illegal(op_pc_ + 2);
          uint32_t ext_at = pc;
          return decode_ext_ea(ext_at, true);
        }
        case 4:
          if (writing) illegal(op_pc_ + 2);
          return 0;
        default: illegal(op_pc_ + 2);
      }
      break;
    default: break;
  }
  illegal(op_pc_ + 2);
  return 0;
}

uint32_t M68k::read_ea(int mode, int reg, int size, bool rmw) {
  reuse_ea_ = false;
  if (mode == 0) return dn(reg, size);
  if (mode == 1) {
    if (size == 1) return a[reg] & 0xffu;
    if (size == 2) return a[reg] & 0xffffu;
    return a[reg];
  }
  if (mode == 7 && reg == 4) return read_imm(size);
  uint32_t addr = ea_compute(mode, reg, size, false);
  if (rmw) {
    last_ea_ = addr;
    reuse_ea_ = true;
  }
  if (size == 1) return read8(addr);
  if (size == 2) return read16(addr);
  return read32(addr);
}

void M68k::write_ea(int mode, int reg, int size, uint32_t v) {
  v &= mask_of(size);
  if (reuse_ea_ && mode >= 2) {
    reuse_ea_ = false;
    uint32_t addr = last_ea_;
    if (size == 1) write8(addr, static_cast<uint8_t>(v));
    else if (size == 2) write16(addr, static_cast<uint16_t>(v));
    else write32(addr, v);
    return;
  }
  reuse_ea_ = false;
  if (mode == 0) {
    set_dn(reg, size, v);
    return;
  }
  if (mode == 1) {
    if (size == 1) illegal(op_pc_ + 2);
    if (size == 2) a[reg] = sext(v, 2);
    else a[reg] = v;
    if (reg == 7) sync_sp_from_a7();
    return;
  }
  uint32_t addr = ea_compute(mode, reg, size, true);
  if (size == 1) write8(addr, static_cast<uint8_t>(v));
  else if (size == 2) write16(addr, static_cast<uint16_t>(v));
  else write32(addr, v);
}

uint32_t M68k::ea_control(int mode, int reg) {
  if (mode == 1 || mode == 3 || mode == 4 || mode == 0) illegal(op_pc_ + 2);
  if (mode == 7 && reg >= 4) illegal(op_pc_ + 2);
  if (mode == 6 || (mode == 7 && reg == 3)) cycles += 2;  // M68000UM Table 8-10: index control EA +2
  return ea_compute(mode, reg, 4, false);
}

void M68k::branch(int disp8) {
  // Word/Long displacement is relative to the extension word itself (op_pc_ + 2).
  if (disp8 == 0) {
    uint32_t base = pc;
    auto disp = static_cast<int16_t>(fetch());
    pc = static_cast<uint32_t>(static_cast<int32_t>(base) + disp);
    cycles += 2;  // fetch(op)=4 + fetch(disp16)=4 + 2 = 10 cycles (M68000UM Table 8-9)
  } else if (disp8 == 0xFF && cached_cpu_030_) {
    uint32_t base = pc;
    auto disp = static_cast<int32_t>(read_imm(4));
    pc = static_cast<uint32_t>(static_cast<int32_t>(base) + disp);
    cycles += 2;
  } else {
    pc = static_cast<uint32_t>(static_cast<int32_t>(pc) + static_cast<int8_t>(disp8));
    cycles += 6;  // fetch(op)=4 + 6 = 10 cycles (M68000UM Table 8-9)
  }
}

void M68k::do_shift(int kind, int dir, int size, uint32_t& value, int count) {
  uint32_t m = mask_of(size);
  uint32_t sm = 1u << msb_of(size);
  value &= m;
  count &= 63;
  if (count == 0) {
    if (kind == 2) {
      if (sr & SR_X) sr |= SR_C;
      else sr &= ~SR_C;
    } else {
      sr &= ~SR_C;
    }
    sr &= ~SR_V;
    set_nz(value, size);
    return;
  }
  bool c = false;
  bool overflow = false;
  uint32_t x = (sr & SR_X) ? 1u : 0u;
  for (int i = 0; i < count; ++i) {
    if (dir) {
      c = (value & sm) != 0;
      uint32_t rotated_in = 0;
      if (kind == 3) rotated_in = c ? 1u : 0u;
      if (kind == 2) rotated_in = x;
      uint32_t nv = ((value << 1) | rotated_in) & m;
      if (kind == 0 && ((nv ^ value) & sm)) overflow = true;
      if (kind == 2) x = c ? 1u : 0u;
      value = nv;
    } else {
      c = (value & 1u) != 0;
      uint32_t nv = 0;
      if (kind == 0) {
        nv = ((value >> 1) | (value & sm)) & m;
      } else if (kind == 1) {
        nv = (value >> 1) & m;
      } else if (kind == 3) {
        nv = ((value >> 1) | (c ? sm : 0)) & m;
      } else {
        nv = ((value >> 1) | (x ? sm : 0)) & m;
        x = c ? 1u : 0u;
      }
      value = nv;
    }
  }
  if (kind != 3) {
    if (c) sr |= SR_X;
    else sr &= ~SR_X;
  }
  if (c) sr |= SR_C;
  else sr &= ~SR_C;
  if (kind == 0 && dir && overflow) sr |= SR_V;
  else sr &= ~SR_V;
  set_nz(value, size);
}

// As the 68000 does it, also for digits above 9. V is undefined in the manual, but the same each time.
void M68k::bcd_add(uint8_t dst, uint8_t src, int x, uint8_t& res, bool& carry) {
  const unsigned sum = static_cast<unsigned>(dst) + src + static_cast<unsigned>(x);
  const unsigned binary = ((src & dst) | (~sum & (src | dst))) & 0x88u;    // carries out of each digit
  const unsigned decimal = (((sum + 0x66u) ^ sum) & 0x110u) >> 1;          // digits above 9
  const unsigned fix = (binary | decimal) - ((binary | decimal) >> 2);
  const unsigned r = sum + fix;
  res = static_cast<uint8_t>(r);
  carry = ((binary | (sum & ~r)) & 0x80u) != 0;
  bcd_overflow(~sum & r);
}

void M68k::bcd_sub(uint8_t dst, uint8_t src, int x, uint8_t& res, bool& carry) {
  const unsigned diff = static_cast<unsigned>(dst) - src - static_cast<unsigned>(x);
  const unsigned borrow = ((~static_cast<unsigned>(dst) & src) | (~static_cast<unsigned>(dst ^ src) & diff)) & 0x88u;
  const unsigned r = diff - (borrow - (borrow >> 2));
  res = static_cast<uint8_t>(r);
  carry = ((borrow | (~diff & r)) & 0x80u) != 0;
  bcd_overflow(diff & ~r);
}

void M68k::bcd_overflow(unsigned bits) {
  if (!cached_cpu_010_plus_ && (bits & 0x80u)) sr |= SR_V;
  else sr &= ~SR_V;
}

void M68k::exec_move(uint16_t op) {
  int size_bits = (op >> 12) & 3;
  int size = size_bits == 1 ? 1 : size_bits == 3 ? 2 : 4;
  int dreg = (op >> 9) & 7;
  int dmode = (op >> 6) & 7;
  int smode = (op >> 3) & 7;
  int sreg = op & 7;
  if (dmode == 1) {
    if (size == 1) illegal(op_pc_ + 2);
    uint32_t v = read_ea(smode, sreg, size);
    if (size == 2) a[dreg] = sext(v, 2);
    else a[dreg] = v;
    if (dreg == 7) sync_sp_from_a7();
    return;  // Bus transfers in fetch/read_ea already account for exact M68000UM MOVEA cycles.
  }
  uint32_t v = read_ea(smode, sreg, size);
  write_ea(dmode, dreg, size, v);
  set_logic(v, size);
}

void M68k::exec_bit_movep(uint16_t op) {
  int reg = (op >> 9) & 7;
  int mode = (op >> 3) & 7;
  int ereg = op & 7;
  int kind = (op >> 6) & 3;
  // MOVEP when the "mode" field is An.
  if ((op & 0x0138) == 0x0108) {
    auto disp = static_cast<int16_t>(fetch());
    uint32_t addr = a[ereg] + static_cast<uint32_t>(static_cast<int32_t>(disp));
    bool to_reg = (op & 0x0080) == 0;
    bool longw = (op & 0x0040) != 0;
    if (to_reg) {
      uint32_t v = 0;
      int n = longw ? 4 : 2;
      for (int i = 0; i < n; ++i) v = (v << 8) | read8(addr + static_cast<uint32_t>(i * 2));
      if (longw) d[reg] = v;
      else d[reg] = (d[reg] & 0xffff0000u) | (v & 0xffff);
    } else {
      uint32_t v = d[reg];
      int n = longw ? 4 : 2;
      if (!longw) v <<= 16;
      for (int i = 0; i < n; ++i) {
        write8(addr + static_cast<uint32_t>(i * 2), static_cast<uint8_t>(v >> 24));
        v <<= 8;
      }
    }
    return;  // fetch(4) + disp(4) + 2*4 or 4*4 = exact 16 (word) / 24 (long) cycles!
  }
  bool dynamic = (op & 0x0100) != 0;
  int bit = 0;
  if (dynamic) {
    bit = static_cast<int>(d[reg]);
  } else {
    bit = fetch() & 0xff;
  }
  if (mode == 0) {
    bit &= 31;
    uint32_t mask = 1u << bit;
    bool was = (d[ereg] & mask) != 0;
    if (was) sr &= ~SR_Z;
    else sr |= SR_Z;
    if (kind == 1) d[ereg] ^= mask;
    else if (kind == 2) d[ereg] &= ~mask;
    else if (kind == 3) d[ereg] |= mask;
    // M68000UM Table 8-8: BTST 6, BCHG and BSET up to 8, BCLR up to 10; 2 less for the lower word.
    cycles += (kind == 0) ? 2 : (kind == 2 ? 6 : 4) - (bit < 16 ? 2 : 0);
    return;
  }
  bit &= 7;
  if (kind != 0 && (mode == 1 || (mode == 7 && ereg >= 2))) illegal(op_pc_ + 2);
  if (kind == 0 && (mode == 1 || (mode == 7 && ereg >= 4 && !dynamic))) illegal(op_pc_ + 2);
  if (kind == 0 && mode == 7 && ereg == 4) {
    uint32_t imm = read_imm(1);
    cycles += 2;  // 10
    uint8_t mask = static_cast<uint8_t>(1u << bit);
    if (imm & mask) sr &= ~SR_Z;
    else sr |= SR_Z;
    return;
  }
  uint32_t addr = ea_compute(mode, ereg, 1, false);
  uint8_t mem = read8(addr);
  uint8_t mask = static_cast<uint8_t>(1u << bit);
  if (mem & mask) sr &= ~SR_Z;
  else sr |= SR_Z;
  if (kind == 1) mem ^= mask;
  else if (kind == 2) mem &= static_cast<uint8_t>(~mask);
  else if (kind == 3) mem |= mask;
  if (kind != 0) write8(addr, mem);
}

void M68k::exec_bitfield(uint16_t op) {
  int bf_op = (op >> 8) & 7;  // 0=BFTST, 1=BFEXTU, 2=BFCHG, 3=BFEXTS, 4=BFCLR, 5=BFFFO, 6=BFSET, 7=BFINS
  int mode = (op >> 3) & 7;
  int reg = op & 7;
  bool modifies = (bf_op == 2 || bf_op == 4 || bf_op == 6 || bf_op == 7);
  if (mode == 1 || mode == 3 || mode == 4) illegal(op_pc_ + 2);
  if (mode == 7 && (reg == 4 || (modifies && reg >= 2))) illegal(op_pc_ + 2);

  uint16_t ext = fetch();
  int dn_reg = (ext >> 12) & 7;
  int32_t offset = (ext & 0x0800) ? static_cast<int32_t>(d[(ext >> 6) & 7])
                                  : static_cast<int32_t>((ext >> 6) & 31);
  int width = (ext & 0x0020) ? static_cast<int>(d[ext & 7] & 31u) : static_cast<int>(ext & 31);
  if (width == 0) width = 32;
  uint64_t wmask = (width == 32) ? 0xFFFFFFFFull : ((1ull << width) - 1ull);
  uint64_t msb_mask = 1ull << (width - 1);

  uint32_t field = 0;
  if (mode == 0) {
    int bit_off = static_cast<int>(static_cast<uint32_t>(offset) & 31u);
    uint64_t d64 = (static_cast<uint64_t>(d[reg]) << 32) | d[reg];
    field = static_cast<uint32_t>((d64 >> (64 - bit_off - width)) & wmask);
    uint32_t flag_val = (bf_op == 7) ? static_cast<uint32_t>(d[dn_reg] & wmask) : field;
    sr &= ~(SR_N | SR_Z | SR_V | SR_C);
    if (flag_val == 0) sr |= SR_Z;
    if (flag_val & msb_mask) sr |= SR_N;

    if (modifies) {
      uint32_t nval = field;
      if (bf_op == 2) nval = (~field) & static_cast<uint32_t>(wmask);
      else if (bf_op == 4) nval = 0;
      else if (bf_op == 6) nval = static_cast<uint32_t>(wmask);
      else if (bf_op == 7) nval = static_cast<uint32_t>(d[dn_reg] & wmask);
      uint32_t cur = d[reg];
      for (int i = 0; i < width; ++i) {
        int bpos = 31 - ((bit_off + i) & 31);
        uint32_t bit = (nval >> (width - 1 - i)) & 1u;
        if (bit) cur |= (1u << bpos);
        else cur &= ~(1u << bpos);
      }
      d[reg] = cur;
    }
  } else {
    uint32_t base_addr = ea_compute(mode, reg, 1, false);
    int32_t byte_off = (offset >= 0) ? (offset / 8) : ((offset - 7) / 8);
    int bit_off = offset - byte_off * 8;  // 0..7
    uint32_t addr = base_addr + static_cast<uint32_t>(byte_off);
    int nbytes = (bit_off + width + 7) / 8;  // 1..5 bytes
    uint64_t buf = 0;
    for (int i = 0; i < nbytes; ++i) {
      buf = (buf << 8) | read8(addr + static_cast<uint32_t>(i));
    }
    int shift = nbytes * 8 - bit_off - width;
    field = static_cast<uint32_t>((buf >> shift) & wmask);
    uint32_t flag_val = (bf_op == 7) ? static_cast<uint32_t>(d[dn_reg] & wmask) : field;
    sr &= ~(SR_N | SR_Z | SR_V | SR_C);
    if (flag_val == 0) sr |= SR_Z;
    if (flag_val & msb_mask) sr |= SR_N;

    if (modifies) {
      uint64_t nval = field;
      if (bf_op == 2) nval = (~static_cast<uint64_t>(field)) & wmask;
      else if (bf_op == 4) nval = 0;
      else if (bf_op == 6) nval = wmask;
      else if (bf_op == 7) nval = static_cast<uint64_t>(d[dn_reg]) & wmask;
      buf = (buf & ~(wmask << shift)) | (nval << shift);
      for (int i = nbytes - 1; i >= 0; --i) {
        write8(addr + static_cast<uint32_t>(i), static_cast<uint8_t>(buf & 0xffu));
        buf >>= 8;
      }
    }
  }

  if (bf_op == 1) {
    d[dn_reg] = field;
  } else if (bf_op == 3) {
    if (width < 32 && (field & msb_mask)) {
      d[dn_reg] = field | ~static_cast<uint32_t>(wmask);
    } else {
      d[dn_reg] = field;
    }
  } else if (bf_op == 5) {
    if (field == 0) {
      d[dn_reg] = static_cast<uint32_t>(offset + width);
    } else {
      int lead = clz32(field) - (32 - width);
      d[dn_reg] = static_cast<uint32_t>(offset + lead);
    }
  }
  cycles += 4;
}

void M68k::exec_mul_long(uint16_t op) {
  uint16_t ext = fetch();
  int mode = (op >> 3) & 7;
  int reg = op & 7;
  if (mode == 1) illegal(op_pc_ + 2);
  int dl = (ext >> 12) & 7;
  int dh = ext & 7;
  bool is_signed = (ext & 0x0800) != 0;
  bool size64 = (ext & 0x0400) != 0;
  uint32_t src = read_ea(mode, reg, 4);
  sr &= ~(SR_N | SR_Z | SR_V | SR_C);
  if (is_signed) {
    int64_t prod = static_cast<int64_t>(static_cast<int32_t>(d[dl])) *
                   static_cast<int64_t>(static_cast<int32_t>(src));
    if (size64) {
      d[dh] = static_cast<uint32_t>(static_cast<uint64_t>(prod) >> 32);
      d[dl] = static_cast<uint32_t>(prod);
      if (prod == 0) sr |= SR_Z;
      if (prod < 0) sr |= SR_N;
    } else {
      d[dl] = static_cast<uint32_t>(prod);
      if (prod < -2147483648LL || prod > 2147483647LL) sr |= SR_V;
      if (d[dl] == 0) sr |= SR_Z;
      if (d[dl] & 0x80000000u) sr |= SR_N;
    }
  } else {
    uint64_t prod = static_cast<uint64_t>(d[dl]) * static_cast<uint64_t>(src);
    if (size64) {
      d[dh] = static_cast<uint32_t>(prod >> 32);
      d[dl] = static_cast<uint32_t>(prod);
      if (prod == 0) sr |= SR_Z;
      if (prod >> 63) sr |= SR_N;  // also when both halves go to one register
    } else {
      d[dl] = static_cast<uint32_t>(prod);
      if ((prod >> 32) != 0) sr |= SR_V;
      if (d[dl] == 0) sr |= SR_Z;
      if (d[dl] & 0x80000000u) sr |= SR_N;
    }
  }
  cycles += cached_cpu_060_plus_ ? 0 : 20;  // 2 clocks on a 68060: less than its two words take to fetch
}

void M68k::exec_div_long(uint16_t op) {
  uint16_t ext = fetch();
  int mode = (op >> 3) & 7;
  int reg = op & 7;
  if (mode == 1) illegal(op_pc_ + 2);
  int dq = (ext >> 12) & 7;
  int dr = ext & 7;
  bool is_signed = (ext & 0x0800) != 0;
  bool size64 = (ext & 0x0400) != 0;
  uint32_t src = read_ea(mode, reg, 4);
  if (src == 0) {
    group2(5, pc, 2, op_pc_);
    throw BusFault();
  }
  sr &= ~SR_C;
  if (is_signed) {
    int64_t dividend = size64
        ? static_cast<int64_t>((static_cast<uint64_t>(d[dr]) << 32) | d[dq])
        : static_cast<int64_t>(static_cast<int32_t>(d[dq]));
    int64_t divisor = static_cast<int64_t>(static_cast<int32_t>(src));
    if (dividend == std::numeric_limits<int64_t>::min() && divisor == -1) {
      sr |= SR_V;
      cycles += 36;
      return;
    }
    int64_t q = dividend / divisor;
    int64_t r = dividend % divisor;
    if (q < -2147483648LL || q > 2147483647LL) {
      sr |= SR_V;
      cycles += 36;
      return;
    }
    sr &= ~SR_V;
    if (dr != dq) d[dr] = static_cast<uint32_t>(r);
    d[dq] = static_cast<uint32_t>(q);
    set_nz(d[dq], 4);
  } else {
    uint64_t dividend = size64 ? ((static_cast<uint64_t>(d[dr]) << 32) | d[dq])
                               : static_cast<uint64_t>(d[dq]);
    uint64_t divisor = src;
    uint64_t q = dividend / divisor;
    uint64_t r = dividend % divisor;
    if (q > 0xFFFFFFFFull) {
      sr |= SR_V;
      cycles += 36;
      return;
    }
    sr &= ~SR_V;
    if (dr != dq) d[dr] = static_cast<uint32_t>(r);
    d[dq] = static_cast<uint32_t>(q);
    set_nz(d[dq], 4);
  }
  cycles += 36;
}

void M68k::exec_cas(uint16_t op) {
  int size_code = (op >> 9) & 3;  // 1=B, 2=W, 3=L
  int size = (size_code == 1) ? 1 : (size_code == 2 ? 2 : 4);
  int mode = (op >> 3) & 7;
  int reg = op & 7;
  if (mode == 7 && reg == 4 && (size == 2 || size == 4)) {
    // CAS2 Dc1:Dc2, Du1:Du2, (Rn1):(Rn2)
    uint16_t ext1 = fetch();
    uint16_t ext2 = fetch();
    int dc1 = ext1 & 7, du1 = (ext1 >> 6) & 7, rn1 = (ext1 >> 12) & 7;
    int dc2 = ext2 & 7, du2 = (ext2 >> 6) & 7, rn2 = (ext2 >> 12) & 7;
    uint32_t addr1 = (ext1 & 0x8000) ? a[rn1] : d[rn1];
    uint32_t addr2 = (ext2 & 0x8000) ? a[rn2] : d[rn2];
    uint32_t mem1 = (size == 2) ? read16(addr1) : read32(addr1);
    uint32_t mem2 = (size == 2) ? read16(addr2) : read32(addr2);
    compare(mem1, dn(dc1, size), size);
    if (mem1 == dn(dc1, size)) {
      compare(mem2, dn(dc2, size), size);
    }
    if (mem1 == dn(dc1, size) && mem2 == dn(dc2, size)) {
      if (size == 2) {
        write16(addr1, static_cast<uint16_t>(d[du1]));
        write16(addr2, static_cast<uint16_t>(d[du2]));
      } else {
        write32(addr1, d[du1]);
        write32(addr2, d[du2]);
      }
    } else {
      set_dn(dc1, size, mem1);
      if (dc1 != dc2) set_dn(dc2, size, mem2);
    }
    return;
  }
  if (mode == 0 || mode == 1 || (mode == 7 && reg >= 2)) illegal(op_pc_ + 2);
  uint16_t ext = fetch();
  int dc = ext & 7;
  int du = (ext >> 6) & 7;
  uint32_t mem = read_ea(mode, reg, size, true);
  compare(mem, dn(dc, size), size);
  if (mem == dn(dc, size)) {
    write_ea(mode, reg, size, dn(du, size));
  } else {
    reuse_ea_ = false;
    set_dn(dc, size, mem);
  }
}

void M68k::exec_cmp2_chk2(uint16_t op) {
  int size_code = (op >> 9) & 3;
  int size = (size_code == 0) ? 1 : (size_code == 1 ? 2 : 4);
  int mode = (op >> 3) & 7;
  int reg = op & 7;
  if (mode == 0 || mode == 1 || mode == 3 || mode == 4 || (mode == 7 && reg == 4)) illegal(op_pc_ + 2);
  uint16_t ext = fetch();
  int rn = (ext >> 12) & 7;
  bool is_an = (ext & 0x8000) != 0;
  bool is_chk = (ext & 0x0800) != 0;
  uint32_t addr = ea_compute(mode, reg, size, false);
  uint32_t lo_u = (size == 1) ? read8(addr) : (size == 2 ? read16(addr) : read32(addr));
  uint32_t hi_u = (size == 1) ? read8(addr + 1) : (size == 2 ? read16(addr + 2) : read32(addr + 4));
  uint32_t val_u = is_an ? a[rn] : dn(rn, size);
  if (is_an && size < 4) {
    lo_u = sext(lo_u, size);
    hi_u = sext(hi_u, size);
    size = 4;
  }
  int32_t val_s = static_cast<int32_t>(sext(val_u, size));
  int32_t lo_s = static_cast<int32_t>(sext(lo_u, size));
  int32_t hi_s = static_cast<int32_t>(sext(hi_u, size));
  bool eq = (val_u == lo_u) || (val_u == hi_u);
  bool out = (lo_s <= hi_s) ? (val_s < lo_s || val_s > hi_s)
                            : (val_u < lo_u || val_u > hi_u);
  sr &= ~(SR_Z | SR_C);
  if (eq) sr |= SR_Z;
  if (out) {
    sr |= SR_C;
    if (is_chk) {
      group2(6, pc, 2, op_pc_);
      throw BusFault();
    }
  }
}

void M68k::exec_fpu(uint16_t op) {
  int cp_id = (op >> 9) & 7;
  // On 68060 / 68080, PCR bit 1 (DFP) disables the FPU and traps to Line-F.
  if (cp_id != 1 || !bus_.fpu_present() || (cached_cpu_060_plus_ && (pcr & 0x02u) != 0)) illegal(op_pc_ + 2);
  int type = (op >> 6) & 7;
  int mode = (op >> 3) & 7;
  int reg = op & 7;

  auto round_fpcr = [&](double v) -> double {
    switch ((fpcr >> 4) & 3) {
      case 1: return std::trunc(v);
      case 2: return std::floor(v);
      case 3: return std::ceil(v);
      default: return std::nearbyint(v);
    }
  };

  auto read_packed_bcd = [&](uint32_t hi, uint32_t mid, uint32_t lo) -> double {
    bool sm = (hi & 0x80000000u) != 0;
    bool se = (hi & 0x40000000u) != 0;
    int exp = ((hi >> 24) & 0x0Fu) * 100 + ((hi >> 20) & 0x0Fu) * 10 + ((hi >> 16) & 0x0Fu);
    if (se) exp = -exp;
    double mant = static_cast<double>(hi & 0x0Fu);
    for (int shift = 28; shift >= 0; shift -= 4) {
      mant = mant * 10.0 + static_cast<double>((mid >> shift) & 0x0Fu);
    }
    for (int shift = 28; shift >= 0; shift -= 4) {
      mant = mant * 10.0 + static_cast<double>((lo >> shift) & 0x0Fu);
    }
    double val = mant * std::pow(10.0, exp - 16);
    return sm ? -val : val;
  };

  auto write_packed_bcd = [&](double v, uint32_t& hi, uint32_t& mid, uint32_t& lo) {
    hi = 0; mid = 0; lo = 0;
    if (v == 0.0) {
      if (std::signbit(v)) hi = 0x80000000u;
      return;
    }
    bool sm = std::signbit(v);
    double av = std::fabs(v);
    int exp = static_cast<int>(std::floor(std::log10(av)));
    double scaled = av / std::pow(10.0, exp - 16);
    uint64_t digits = static_cast<uint64_t>(std::llround(scaled));
    if (digits >= 100000000000000000ULL) { digits /= 10; ++exp; }
    bool se = (exp < 0);
    int aexp = se ? -exp : exp;
    uint32_t d[17]{};
    for (int i = 16; i >= 0; --i) { d[i] = static_cast<uint32_t>(digits % 10ULL); digits /= 10ULL; }
    hi = (sm ? 0x80000000u : 0u) | (se ? 0x40000000u : 0u) |
         (static_cast<uint32_t>((aexp / 100) % 10) << 24) |
         (static_cast<uint32_t>((aexp / 10) % 10) << 20) |
         (static_cast<uint32_t>(aexp % 10) << 16) | d[0];
    for (int i = 0; i < 8; ++i) {
      mid |= (d[1 + i] << (28 - i * 4));
      lo  |= (d[9 + i] << (28 - i * 4));
    }
  };

  auto update_fpsr_cc = [&](double v) {
    uint32_t cc = 0;
    if (std::isnan(v)) cc |= 0x01000000u;
    else {
      if (std::isinf(v)) cc |= 0x02000000u;
      if (v == 0.0) cc |= 0x04000000u;
      if (std::signbit(v)) cc |= 0x08000000u;
    }
    fpsr = (fpsr & 0xF0FFFFFFu) | cc;
  };

  auto fpu_cond = [&](int pred) -> bool {
    bool nan = (fpsr & 0x01000000u) != 0;
    bool z = (fpsr & 0x04000000u) != 0;
    bool n = (fpsr & 0x08000000u) != 0;
    switch (pred & 0x0F) {
      case 0x0: return false;
      case 0x1: return z;
      case 0x2: return !(nan || z || n);
      case 0x3: return z || !(nan || n);
      case 0x4: return n && !(nan || z);
      case 0x5: return z || (n && !nan);
      case 0x6: return !(nan || z);
      case 0x7: return !nan;
      case 0x8: return nan;
      case 0x9: return nan || z;
      case 0xA: return nan || !(n || z);
      case 0xB: return nan || z || !n;
      case 0xC: return nan || (n && !z);
      case 0xD: return nan || z || n;
      case 0xE: return !z;
      default:  return true;
    }
  };

  if (type == 4) {  // FSAVE <ea>
    if ((sr & SR_S) == 0) privilege();
    if (fpu_null_state_) {
      write_ea(mode, reg, 4, 0x00000000u);
    } else {
      const auto fm = bus_.fpu_model();
      if (fm == Bus::FpuModel::Internal68040 || fm == Bus::FpuModel::Internal68060 ||
          fm == Bus::FpuModel::Internal68080) {
        // 68040 / 68060 / 68080 4-byte FPU idle frame ($41000000)
        write_ea(mode, reg, 4, 0x41000000u);
      } else {
        // MC68881: 28-byte idle frame ($1F180000 + 24 bytes = 7 longwords).
        // MC68882: 60-byte idle frame ($1F380000 + 56 bytes = 15 longwords).
        const bool is_881 = (fm == Bus::FpuModel::M68881);
        const uint32_t hdr = is_881 ? 0x1F180000u : 0x1F380000u;
        const int total_bytes = is_881 ? 28 : 60;
        const int extra_longs = is_881 ? 6 : 14;
        if (mode == 4) {
          a[reg] -= static_cast<uint32_t>(total_bytes);
          if (reg == 7) sync_sp_from_a7();
          write32(a[reg], hdr);
          for (int i = 1; i <= extra_longs; ++i) write32(a[reg] + static_cast<uint32_t>(i * 4), 0);
        } else {
          uint32_t addr = ea_compute(mode, reg, 4, true);
          write32(addr, hdr);
          for (int i = 1; i <= extra_longs; ++i) write32(addr + static_cast<uint32_t>(i * 4), 0);
        }
      }
    }
    return;
  }
  if (type == 5) {  // FRESTORE <ea>
    if ((sr & SR_S) == 0) privilege();
    uint32_t hdr = 0;
    if (mode == 3) {
      hdr = read32(a[reg]);
      uint32_t sz = (hdr >> 16) & 0xFFu;
      a[reg] += 4 + sz;
      if (reg == 7) sync_sp_from_a7();
    } else {
      uint32_t addr = ea_compute(mode, reg, 4, false);
      hdr = read32(addr);
    }
    fpu_null_state_ = ((hdr >> 24) == 0);
    return;
  }
  if (type == 2 || type == 3) {  // FBcc.W / FBcc.L (and FNOP = 0xF280 0x0000)
    int pred = op & 0x3F;
    uint32_t base = pc;
    int32_t disp = (type == 2) ? static_cast<int32_t>(static_cast<int16_t>(fetch()))
                               : static_cast<int32_t>(read_imm(4));
    if (fpu_cond(pred)) {
      pc = static_cast<uint32_t>(static_cast<int32_t>(base) + disp);
    }
    cycles += 4;
    return;
  }
  if (type == 1) {  // FDBcc / FScc / FTRAPcc
    uint16_t ext = fetch();
    int pred = ext & 0x3F;
    if (mode == 1) {  // FDBcc
      uint32_t base = pc;
      int16_t disp = static_cast<int16_t>(fetch());
      if (!fpu_cond(pred)) {
        uint16_t cnt = static_cast<uint16_t>((d[reg] - 1) & 0xffffu);
        d[reg] = (d[reg] & 0xffff0000u) | cnt;
        if (cnt != 0xffffu) pc = static_cast<uint32_t>(static_cast<int32_t>(base) + disp);
      }
      return;
    }
    if (mode == 7 && (reg == 2 || reg == 3 || reg == 4)) {  // FTRAPcc
      if (reg == 2) fetch();
      else if (reg == 3) read_imm(4);
      if (fpu_cond(pred)) {
        group2(7, pc, 2, op_pc_);
        throw BusFault();
      }
      return;
    }
    write_ea(mode, reg, 1, fpu_cond(pred) ? 0xFFu : 0x00u);
    return;
  }

  // Type 0: General FPU instruction (command word follows)
  fpu_null_state_ = false;
  fpiar = op_pc_;
  uint16_t cmd = fetch();
  int opclass = (cmd >> 13) & 7;

  auto read_ext80 = [&](uint32_t hi, uint32_t mid, uint32_t lo) -> double {
    bool sign = (hi & 0x80000000u) != 0;
    int exp = (hi >> 16) & 0x7FFFu;
    uint64_t mant = (static_cast<uint64_t>(mid) << 32) | lo;
    if (exp == 0 && mant == 0) return sign ? -0.0 : 0.0;
    if (exp == 0x7FFF) {
      double inf = (mant & 0x7FFFFFFFFFFFFFFFull) ? std::numeric_limits<double>::quiet_NaN()
                                                  : std::numeric_limits<double>::infinity();
      return sign ? -inf : inf;
    }
    double v = std::ldexp(static_cast<double>(mant), exp - 16383 - 63);
    return sign ? -v : v;
  };

  auto write_ext80 = [&](double v, uint32_t& hi, uint32_t& mid, uint32_t& lo) {
    bool sign = std::signbit(v);
    uint32_t sbit = sign ? 0x80000000u : 0u;
    if (std::isnan(v)) {
      hi = sbit | 0x7FFF0000u; mid = 0xFFFFFFFFu; lo = 0xFFFFFFFFu; return;
    }
    if (std::isinf(v)) {
      hi = sbit | 0x7FFF0000u; mid = 0x80000000u; lo = 0; return;
    }
    if (v == 0.0) {
      hi = sbit; mid = 0; lo = 0; return;
    }
    int exp = 0;
    double frac = std::frexp(std::fabs(v), &exp);  // 0.5 <= frac < 1.0
    int biased = exp - 1 + 16383;
    if (biased <= 0) { hi = sbit; mid = 0; lo = 0; return; }
    if (biased >= 0x7FFF) { hi = sbit | 0x7FFF0000u; mid = 0x80000000u; lo = 0; return; }
    uint64_t mant = static_cast<uint64_t>(std::ldexp(frac, 64));
    hi = sbit | (static_cast<uint32_t>(biased & 0x7FFF) << 16);
    mid = static_cast<uint32_t>(mant >> 32);
    lo = static_cast<uint32_t>(mant);
  };

  if (opclass == 4 || opclass == 5) {  // FMOVE to/from FPCR/FPSR/FPIAR
    bool to_mem = (opclass == 5);
    int regsel = (cmd >> 10) & 7;
    int nregs = ((regsel & 4) ? 1 : 0) + ((regsel & 2) ? 1 : 0) + ((regsel & 1) ? 1 : 0);
    if (nregs <= 1) {
      if (!to_mem) {
        uint32_t v = read_ea(mode, reg, 4);
        if (regsel & 4) fpcr = v;
        if (regsel & 2) fpsr = v;
        if (regsel & 1) fpiar = v;
      } else {
        uint32_t v = (regsel & 4) ? fpcr : ((regsel & 2) ? fpsr : fpiar);
        write_ea(mode, reg, 4, v);
      }
    } else if (mode == 4 && to_mem) {
      if (regsel & 1) { a[reg] -= 4; write32(a[reg], fpiar); }
      if (regsel & 2) { a[reg] -= 4; write32(a[reg], fpsr); }
      if (regsel & 4) { a[reg] -= 4; write32(a[reg], fpcr); }
      if (reg == 7) sync_sp_from_a7();
    } else if (mode == 3 && !to_mem) {
      if (regsel & 4) { fpcr = read32(a[reg]); a[reg] += 4; }
      if (regsel & 2) { fpsr = read32(a[reg]); a[reg] += 4; }
      if (regsel & 1) { fpiar = read32(a[reg]); a[reg] += 4; }
      if (reg == 7) sync_sp_from_a7();
    } else {
      uint32_t addr = ea_compute(mode, reg, 4, to_mem);
      if (!to_mem) {
        if (regsel & 4) { fpcr = read32(addr); addr += 4; }
        if (regsel & 2) { fpsr = read32(addr); addr += 4; }
        if (regsel & 1) { fpiar = read32(addr); }
      } else {
        if (regsel & 4) { write32(addr, fpcr); addr += 4; }
        if (regsel & 2) { write32(addr, fpsr); addr += 4; }
        if (regsel & 1) { write32(addr, fpiar); }
      }
    }
    return;
  }

  if (opclass == 6 || opclass == 7) {  // FMOVEM FPn list
    bool to_mem = (opclass == 7);
    bool dynamic = (cmd & 0x0800) != 0;
    uint8_t list = dynamic ? static_cast<uint8_t>(d[(cmd >> 4) & 7]) : static_cast<uint8_t>(cmd & 0xFF);
    if (mode == 4 && to_mem) {
      // To -(An) bit n of the list stands for FPn, and FP7 goes first, to the highest address.
      for (int r = 7; r >= 0; --r) {
        if ((list & ((cmd & 0x1000) ? 0x80u >> r : 1u << r)) == 0) continue;
        uint32_t hi = 0, mid = 0, lo = 0;
        write_ext80(fp[r], hi, mid, lo);
        a[reg] -= 12;
        if (reg == 7) sync_sp_from_a7();
        write32(a[reg], hi);
        write32(a[reg] + 4, mid);
        write32(a[reg] + 8, lo);
      }
    } else {
      uint32_t addr = (mode == 3) ? a[reg] : ea_compute(mode, reg, 4, to_mem);
      for (int i = 0; i < 8; ++i) {
        if ((list & (0x80u >> i)) == 0) continue;
        if (to_mem) {
          uint32_t hi = 0, mid = 0, lo = 0;
          write_ext80(fp[i], hi, mid, lo);
          write32(addr, hi);
          write32(addr + 4, mid);
          write32(addr + 8, lo);
        } else {
          uint32_t hi = read32(addr);
          uint32_t mid = read32(addr + 4);
          uint32_t lo = read32(addr + 8);
          fp[i] = read_ext80(hi, mid, lo);
        }
        addr += 12;
      }
      if (mode == 3) {
        a[reg] = addr;
        if (reg == 7) sync_sp_from_a7();
      }
    }
    return;
  }

  if (opclass == 3) {  // FMOVE FPn, <ea>
    int fmt = (cmd >> 10) & 7;
    int src_fp = (cmd >> 7) & 7;
    double v = fp[src_fp];
    if (fmt == 0) {  // .L
      int32_t iv = static_cast<int32_t>(round_fpcr(v));
      write_ea(mode, reg, 4, static_cast<uint32_t>(iv));
    } else if (fmt == 1) {  // .S
      float fv = static_cast<float>(v);
      uint32_t bits = 0;
      std::memcpy(&bits, &fv, 4);
      write_ea(mode, reg, 4, bits);
    } else if (fmt == 2 || fmt == 3) {  // .X or .P (96-bit)
      uint32_t hi = 0, mid = 0, lo = 0;
      if (fmt == 3) write_packed_bcd(v, hi, mid, lo);
      else write_ext80(v, hi, mid, lo);
      if (mode == 4) {
        a[reg] -= 12;
        if (reg == 7) sync_sp_from_a7();
        write32(a[reg], hi); write32(a[reg] + 4, mid); write32(a[reg] + 8, lo);
      } else if (mode == 3) {
        write32(a[reg], hi); write32(a[reg] + 4, mid); write32(a[reg] + 8, lo);
        a[reg] += 12;
        if (reg == 7) sync_sp_from_a7();
      } else {
        uint32_t addr = ea_compute(mode, reg, 4, true);
        write32(addr, hi); write32(addr + 4, mid); write32(addr + 8, lo);
      }
    } else if (fmt == 4) {  // .W
      int16_t iv = static_cast<int16_t>(round_fpcr(v));
      write_ea(mode, reg, 2, static_cast<uint16_t>(iv));
    } else if (fmt == 5) {  // .D
      uint64_t bits = 0;
      std::memcpy(&bits, &v, 8);
      if (mode == 4) {
        a[reg] -= 8;
        if (reg == 7) sync_sp_from_a7();
        write32(a[reg], static_cast<uint32_t>(bits >> 32));
        write32(a[reg] + 4, static_cast<uint32_t>(bits));
      } else if (mode == 3) {
        write32(a[reg], static_cast<uint32_t>(bits >> 32));
        write32(a[reg] + 4, static_cast<uint32_t>(bits));
        a[reg] += 8;
        if (reg == 7) sync_sp_from_a7();
      } else {
        uint32_t addr = ea_compute(mode, reg, 4, true);
        write32(addr, static_cast<uint32_t>(bits >> 32));
        write32(addr + 4, static_cast<uint32_t>(bits));
      }
    } else if (fmt == 6) {  // .B
      int8_t iv = static_cast<int8_t>(round_fpcr(v));
      write_ea(mode, reg, 1, static_cast<uint8_t>(iv));
    }
    cycles += cached_cpu_060_plus_ ? 0 : 8;
    return;
  }

  // opclass 0 (FPm -> FPn) or opclass 2 (<ea> -> FPn, or FMOVECR when cmd bit 14..10 == 10111)
  int dst_fp = (cmd >> 7) & 7;
  int fop = cmd & 0x7F;
  if (opclass == 2 && ((cmd >> 10) & 7) == 7) {  // FMOVECR #ccc, FPn
    double c = 0.0;
    switch (fop) {
      case 0x00: c = 3.14159265358979323846; break;
      case 0x0B: c = std::log10(2.0); break;
      case 0x0C: c = std::exp(1.0); break;
      case 0x0D: c = std::log2(std::exp(1.0)); break;
      case 0x0E: c = std::log10(std::exp(1.0)); break;
      case 0x0F: c = 0.0; break;
      case 0x30: c = std::log(2.0); break;
      case 0x31: c = std::log(10.0); break;
      case 0x32: c = 1.0; break;
      case 0x33: c = 1e1; break;
      case 0x34: c = 1e2; break;
      case 0x35: c = 1e4; break;
      case 0x36: c = 1e8; break;
      case 0x37: c = 1e16; break;
      case 0x38: c = 1e32; break;
      case 0x39: c = 1e64; break;
      case 0x3A: c = 1e128; break;
      case 0x3B: c = 1e256; break;
      default: break;
    }
    fp[dst_fp] = c;
    update_fpsr_cc(c);
    cycles += 6;
    return;
  }

  double src = 0.0;
  if (opclass == 0) {
    src = fp[(cmd >> 10) & 7];
  } else {
    int fmt = (cmd >> 10) & 7;
    if (fmt == 0) {  // .L
      src = static_cast<double>(static_cast<int32_t>(read_ea(mode, reg, 4)));
    } else if (fmt == 1) {  // .S
      uint32_t bits = read_ea(mode, reg, 4);
      float fv = 0.0f;
      std::memcpy(&fv, &bits, 4);
      src = static_cast<double>(fv);
    } else if (fmt == 2 || fmt == 3) {  // .X or .P
      uint32_t hi = 0, mid = 0, lo = 0;
      if (mode == 7 && reg == 4) {
        hi = read_imm(4); mid = read_imm(4); lo = read_imm(4);
      } else if (mode == 3) {
        hi = read32(a[reg]); mid = read32(a[reg] + 4); lo = read32(a[reg] + 8);
        a[reg] += 12; if (reg == 7) sync_sp_from_a7();
      } else if (mode == 4) {
        a[reg] -= 12; if (reg == 7) sync_sp_from_a7();
        hi = read32(a[reg]); mid = read32(a[reg] + 4); lo = read32(a[reg] + 8);
      } else {
        uint32_t addr = ea_compute(mode, reg, 4, false);
        hi = read32(addr); mid = read32(addr + 4); lo = read32(addr + 8);
      }
      src = (fmt == 3) ? read_packed_bcd(hi, mid, lo) : read_ext80(hi, mid, lo);
    } else if (fmt == 4) {  // .W
      src = static_cast<double>(static_cast<int16_t>(read_ea(mode, reg, 2)));
    } else if (fmt == 5) {  // .D
      uint64_t bits = 0;
      if (mode == 7 && reg == 4) {
        uint64_t hi = read_imm(4), lo = read_imm(4);
        bits = (hi << 32) | lo;
      } else if (mode == 3) {
        uint64_t hi = read32(a[reg]), lo = read32(a[reg] + 4);
        a[reg] += 8; if (reg == 7) sync_sp_from_a7();
        bits = (hi << 32) | lo;
      } else if (mode == 4) {
        a[reg] -= 8; if (reg == 7) sync_sp_from_a7();
        uint64_t hi = read32(a[reg]), lo = read32(a[reg] + 4);
        bits = (hi << 32) | lo;
      } else {
        uint32_t addr = ea_compute(mode, reg, 4, false);
        uint64_t hi = read32(addr), lo = read32(addr + 4);
        bits = (hi << 32) | lo;
      }
      std::memcpy(&src, &bits, 8);
    } else if (fmt == 6) {  // .B
      src = static_cast<double>(static_cast<int8_t>(read_ea(mode, reg, 1)));
    }
  }

  double res = fp[dst_fp];
  bool store_dst = true;
  // The 68040 and 68060 have FSop ($40+) and FDop ($44+), which round to single and to double. Without
  // bits 6 and 2 they are the numbers of the plain operations, but for FSSQRT and FDSQRT ($41, $45).
  const bool to_single = (fop & 0x44) == 0x40;
  if (fop & 0x40) fop = (fop & 0x3B) == 0x01 ? 0x04 : fop & 0x3B;
  switch (fop & 0x3F) {
    case 0x00: res = src; break;                            // FMOVE
    case 0x01: res = round_fpcr(src); break;                // FINT
    case 0x02: res = std::sinh(src); break;                 // FSINH
    case 0x03: res = std::trunc(src); break;                // FINTRZ
    case 0x04: res = std::sqrt(src); break;                 // FSQRT
    case 0x06: res = std::log1p(src); break;                // FLOGNP1
    case 0x08: res = std::expm1(src); break;                // FETOXM1
    case 0x09: res = std::tanh(src); break;                 // FTANH
    case 0x0A: res = std::atan(src); break;                 // FATAN
    case 0x0C: res = std::asin(src); break;                 // FASIN
    case 0x0D: res = std::atanh(src); break;                // FATANH
    case 0x0E: res = std::sin(src); break;                  // FSIN
    case 0x0F: res = std::tan(src); break;                  // FTAN
    case 0x10: res = std::exp(src); break;                  // FETOX
    case 0x11: res = std::exp2(src); break;                 // FTWOTOX
    case 0x12: res = std::pow(10.0, src); break;            // FTENTOX
    case 0x14: res = std::log(src); break;                  // FLOGN
    case 0x15: res = std::log10(src); break;                // FLOG10
    case 0x16: res = std::log2(src); break;                 // FLOG2
    case 0x18: res = std::fabs(src); break;                 // FABS
    case 0x19: res = std::cosh(src); break;                 // FCOSH
    case 0x1A: res = -src; break;                           // FNEG
    case 0x1C: res = std::acos(src); break;                 // FACOS
    case 0x1D: res = std::cos(src); break;                  // FCOS
    case 0x1E: res = (src == 0.0) ? 0.0 : static_cast<double>(std::ilogb(src)); break;  // FGETEXP
    case 0x1F: {                                            // FGETMAN
      int exp_unused = 0;
      res = (src == 0.0) ? 0.0 : std::frexp(src, &exp_unused) * 2.0;
      break;
    }
    case 0x20: res = fp[dst_fp] / src; break;               // FDIV
    case 0x21: {                                            // FMOD
      double q = std::trunc(fp[dst_fp] / src);
      int iq = static_cast<int>(q);
      uint32_t qbyte = (static_cast<uint32_t>(std::abs(iq)) & 0x7Fu) | (std::signbit(q) ? 0x80u : 0u);
      fpsr = (fpsr & 0xFF00FFFFu) | (qbyte << 16);
      res = std::fmod(fp[dst_fp], src);
      break;
    }
    case 0x22: res = fp[dst_fp] + src; break;               // FADD
    case 0x23: res = fp[dst_fp] * src; break;               // FMUL
    case 0x24: res = fp[dst_fp] / src; break;               // FSGLDIV
    case 0x25: {                                            // FREM
      double q = std::nearbyint(fp[dst_fp] / src);
      int iq = static_cast<int>(q);
      uint32_t qbyte = (static_cast<uint32_t>(std::abs(iq)) & 0x7Fu) | (std::signbit(q) ? 0x80u : 0u);
      fpsr = (fpsr & 0xFF00FFFFu) | (qbyte << 16);
      res = std::remainder(fp[dst_fp], src);
      break;
    }
    case 0x26: res = std::ldexp(fp[dst_fp], static_cast<int>(src)); break;  // FSCALE
    case 0x27: res = fp[dst_fp] * src; break;               // FSGLMUL
    case 0x28: res = fp[dst_fp] - src; break;               // FSUB
    case 0x30: case 0x31: case 0x32: case 0x33:
    case 0x34: case 0x35: case 0x36: case 0x37: {           // FSINCOS
      fp[cmd & 7] = std::cos(src);
      res = std::sin(src);
      break;
    }
    case 0x38: res = fp[dst_fp] - src; store_dst = false; break;  // FCMP
    case 0x3A: res = src; store_dst = false; break;               // FTST
    default: break;
  }
  if (to_single) res = static_cast<double>(static_cast<float>(res));
  if (store_dst) fp[dst_fp] = res;
  update_fpsr_cc(res);
  // 68060: FADD and FMUL take 3 clocks, FDIV 37, FSQRT 68; the two words of the instruction take as long to fetch as the first two.
  const int fn = fop & 0x3F;
  cycles += !cached_cpu_060_plus_ ? 12 : fn == 0x04 ? 64 : fn == 0x20 || fn == 0x24 ? 33 : fn == 0x00 || fn == 0x01 || fn == 0x03 || fn == 0x18 || fn == 0x1A || (fn >= 0x22 && fn != 0x25 && fn != 0x26 && (fn < 0x30 || fn > 0x37)) ? 0 : 12;
}

void M68k::m68451_set_descriptor(int idx, uint16_t lba, uint16_t lam, uint16_t pba,
                                 uint8_t asn, uint8_t ssr, uint8_t asm_mask) {
  auto& d = m68451_desc_[idx & 31];
  d.lba = lba;
  d.lam = lam;
  d.pba = pba;
  d.asn = asn;
  d.ssr = ssr;
  d.asm_mask = asm_mask;
  m68451_enabled_ = false;
  for (const auto& entry : m68451_desc_) {
    if (entry.ssr & 0x01u) {
      m68451_enabled_ = true;
      break;
    }
  }
  mmu_flush_atc();
}

void M68k::m68451_write_reg8(uint32_t off, uint8_t val) {
  off &= 0x3Fu;
  if (off < 0x10u) {
    m68451_ast_[off] = val;
    return;
  }
  switch (off) {
    case 0x20: m68451_ac_.lba = static_cast<uint16_t>((static_cast<uint16_t>(val) << 8) | (m68451_ac_.lba & 0xFFu)); break;
    case 0x21: m68451_ac_.lba = static_cast<uint16_t>((m68451_ac_.lba & 0xFF00u) | val); break;
    case 0x22: m68451_ac_.lam = static_cast<uint16_t>((static_cast<uint16_t>(val) << 8) | (m68451_ac_.lam & 0xFFu)); break;
    case 0x23: m68451_ac_.lam = static_cast<uint16_t>((m68451_ac_.lam & 0xFF00u) | val); break;
    case 0x24: m68451_ac_.pba = static_cast<uint16_t>((static_cast<uint16_t>(val) << 8) | (m68451_ac_.pba & 0xFFu)); break;
    case 0x25: m68451_ac_.pba = static_cast<uint16_t>((m68451_ac_.pba & 0xFF00u) | val); break;
    case 0x26: m68451_ac_.asn = val; break;
    case 0x27: m68451_ac_.ssr = val; break;
    case 0x28: m68451_ac_.asm_mask = val; break;
    case 0x29: m68451_dp_ = val & 31u; break;
    case 0x2B: m68451_gsr_ = val; break;
    case 0x2D: m68451_ivr_ = val; break;
    case 0x30:  // Load Descriptor operation: copies AC into DESC[DP]
      m68451_set_descriptor(m68451_dp_, m68451_ac_.lba, m68451_ac_.lam, m68451_ac_.pba,
                            m68451_ac_.asn, m68451_ac_.ssr, m68451_ac_.asm_mask);
      break;
    case 0x32:  // Read Descriptor operation: copies DESC[DP] into AC
      m68451_ac_ = m68451_desc_[m68451_dp_ & 31u];
      break;
    default: break;
  }
}

uint8_t M68k::m68451_read_reg8(uint32_t off) const {
  off &= 0x3Fu;
  if (off < 0x10u) return m68451_ast_[off];
  switch (off) {
    case 0x20: return static_cast<uint8_t>(m68451_ac_.lba >> 8);
    case 0x21: return static_cast<uint8_t>(m68451_ac_.lba & 0xFFu);
    case 0x22: return static_cast<uint8_t>(m68451_ac_.lam >> 8);
    case 0x23: return static_cast<uint8_t>(m68451_ac_.lam & 0xFFu);
    case 0x24: return static_cast<uint8_t>(m68451_ac_.pba >> 8);
    case 0x25: return static_cast<uint8_t>(m68451_ac_.pba & 0xFFu);
    case 0x26: return m68451_ac_.asn;
    case 0x27: return m68451_ac_.ssr;
    case 0x28: return m68451_ac_.asm_mask;
    case 0x29: return m68451_dp_;
    case 0x2A: return m68451_rdp_;
    case 0x2B: return m68451_gsr_;
    case 0x2C: return m68451_lsr_;
    case 0x2D: return m68451_ivr_;
    default: return 0;
  }
}

void M68k::m68461_map_page(uint32_t vpage, uint32_t ppage, bool wp, bool sup) {
  if (m68461_tlb_.size() != 512u) m68461_tlb_.assign(512u, M68461Entry{});
  auto& e = m68461_tlb_[vpage & 511u];
  e.phys_page = ppage;
  e.valid = true;
  e.wp = wp;
  e.sup = sup;
  e.used = false;
  e.mod = false;
  m68461_enabled_ = true;
  mmu_flush_atc();
}

void M68k::mmu_flush_atc() {
  for (auto& e : mmu_atc_) e = AtcEntry{};
  refresh_cpu_cache();
}

void M68k::mmu_flush_addr(uint32_t addr) {
  int ps = static_cast<int>((mmu_tc >> 20) & 0xFu);
  if (cached_cpu_040_plus_ && (mmu_tc & 0x80000000u) == 0 && (mmu_tc & 0x00008000u) != 0) {
    ps = (mmu_tc & 0x00004000u) ? 13 : 12;
  } else if (ps < 8) {
    ps = 12;
  }
  uint32_t tag_v = addr >> ps;
  for (auto& e : mmu_atc_) {
    if (e.valid && (e.tag & 0x7FFFFFFFu) == tag_v) e.valid = false;
  }
}

uint32_t M68k::mmu_translate(uint32_t addr, bool write, bool instr) {
  bool sup = (mmu_fc_override_ >= 0) ? ((mmu_fc_override_ & 4) != 0) : ((sr & SR_S) != 0);
  const auto mm = bus_.mmu_model();

  // 1. Motorola MC68451 32-Segment MMU translation
  if (mm == Bus::MmuModel::M68451 && m68451_enabled_) {
    int fc = (mmu_fc_override_ >= 0) ? (mmu_fc_override_ & 7) : ((sr & SR_S) ? (instr ? 6 : 5) : (instr ? 2 : 1));
    uint8_t asn = m68451_ast_[fc];
    uint16_t log_seg = static_cast<uint16_t>((addr >> 8) & 0xFFFFu);
    for (int i = 0; i < 32; ++i) {
      auto& d = m68451_desc_[i];
      if ((d.ssr & 0x01u) == 0) continue;
      if (((d.asn ^ asn) & d.asm_mask) != 0) continue;
      if (((log_seg ^ d.lba) & d.lam) == 0) {
        m68451_rdp_ = static_cast<uint8_t>(i);
        if (write && (d.ssr & 0x02u) != 0) {
          m68451_lsr_ = 0x80u;  // Write Protect Fault
          bus_error(addr, write, instr);
          throw BusFault();
        }
        d.ssr |= static_cast<uint8_t>(0x04u | (write ? 0x10u : 0u));
        uint16_t phys_seg = static_cast<uint16_t>((d.pba & d.lam) | (log_seg & ~d.lam));
        return (static_cast<uint32_t>(phys_seg) << 8) | (addr & 0xFFu);
      }
    }
    m68451_lsr_ = 0x40u;  // Segment Fault
    bus_error(addr, write, instr);
    throw BusFault();
  }

  // 2. Motorola MC68461 512-entry hardware TLB translation
  if (mm == Bus::MmuModel::M68461 && m68461_enabled_ && m68461_tlb_.size() == 512u) {
    uint32_t vpage = (addr >> 12) & 511u;
    auto& e = m68461_tlb_[vpage];
    if (!e.valid || (e.sup && !sup) || (write && e.wp)) {
      bus_error(addr, write, instr);
      throw BusFault();
    }
    e.used = true;
    if (write) e.mod = true;
    return (e.phys_page << 12) | (addr & 0xFFFu);
  }

  // 3. Transparent Translation registers (TT0/TT1 on 68030, ITT0/ITT1 & DTT0/DTT1 on 68040/060/080)
  auto tt_match = [&](uint32_t tt) -> bool {
    if ((tt & 0x00008000u) == 0) return false;  // E bit
    uint32_t base = (tt >> 24) & 0xFFu;
    uint32_t mask = (tt >> 16) & 0xFFu;
    uint32_t top = (addr >> 24) & 0xFFu;
    if ((top & ~mask) != (base & ~mask)) return false;
    if (!cached_cpu_040_plus_) {
      if ((tt & 0x00000100u) == 0) {  // 68030 RWM=0 -> check R/W bit (bit 9: 1=read, 0=write)
        bool want_read = (tt & 0x00000200u) != 0;
        if (write == want_read) return false;
      }
    }
    return true;
  };
  if (tt_match(mmu_tt0) || tt_match(mmu_tt1)) return addr;
  if (cached_cpu_040_plus_) {
    if (instr && (tt_match(mmu_itt0) || tt_match(mmu_itt1))) return addr;
    if (!instr && (tt_match(mmu_dtt0) || tt_match(mmu_dtt1))) return addr;
  }

  auto phys_read32 = [&](uint32_t paddr) -> uint32_t {
    uint32_t hi = bus_.read16(paddr);
    uint32_t lo = bus_.read16(paddr + 2);
    return (hi << 16) | lo;
  };
  auto phys_write32 = [&](uint32_t paddr, uint32_t v) {
    bus_.write16(paddr, static_cast<uint16_t>(v >> 16));
    bus_.write16(paddr + 2, static_cast<uint16_t>(v & 0xFFFFu));
  };

  // 4. Native 68040 / 68060 / 68080 3-level Page Table (when 16-bit TC bit 15 E=1 and bit 31=0)
  if (cached_cpu_040_plus_ && (mmu_tc & 0x80000000u) == 0 && (mmu_tc & 0x00008000u) != 0) {
    const bool is_8k = (mmu_tc & 0x00004000u) != 0;
    const int ps = is_8k ? 13 : 12;
    const uint32_t page_mask = (1u << ps) - 1u;
    const uint32_t page_tag = (addr >> ps) | (sup ? 0x80000000u : 0u);
    const int idx = static_cast<int>((addr >> ps) & 63u);
    const AtcEntry& c = mmu_atc_[idx];
    if (c.valid && c.tag == page_tag) {
      if (write && c.wp) {
        bus_error(addr, write, instr);
        throw BusFault();
      }
      if (!write || c.mod) return c.phys | (addr & page_mask);
    }
    uint32_t root_base = static_cast<uint32_t>(sup ? mmu_srp : mmu_crp) & ~0x1FFu;
    uint32_t r_idx = (addr >> 25) & 0x7Fu;
    uint32_t p_idx = (addr >> 18) & 0x7Fu;
    uint32_t pg_idx = is_8k ? ((addr >> 13) & 0x1Fu) : ((addr >> 12) & 0x3Fu);
    bool wp = false;
    bool s_only = false;

    uint32_t r_desc = phys_read32(root_base + r_idx * 4u);
    if ((r_desc & 2u) == 0) { bus_error(addr, write, instr); throw BusFault(); }
    if (r_desc & 4u) wp = true;
    uint32_t p_base = r_desc & ~0x1FFu;
    uint32_t p_desc = phys_read32(p_base + p_idx * 4u);
    if ((p_desc & 2u) == 0) { bus_error(addr, write, instr); throw BusFault(); }
    if (p_desc & 4u) wp = true;
    uint32_t pg_base = p_desc & (is_8k ? ~0x7Fu : ~0xFFu);
    uint32_t pg_desc_addr = pg_base + pg_idx * 4u;
    uint32_t pg_desc = phys_read32(pg_desc_addr);
    int pdt = static_cast<int>(pg_desc & 3u);
    if (pdt == 2) {
      pg_desc_addr = pg_desc & ~3u;
      pg_desc = phys_read32(pg_desc_addr);
      pdt = static_cast<int>(pg_desc & 3u);
    }
    if (pdt == 0) { bus_error(addr, write, instr); throw BusFault(); }
    if (pg_desc & 4u) wp = true;
    if (pg_desc & 0x80u) s_only = true;
    if ((s_only && !sup) || (write && wp)) {
      bus_error(addr, write, instr);
      throw BusFault();
    }
    uint32_t want_bits = 0x08u | (write ? 0x10u : 0u);
    if ((pg_desc & want_bits) != want_bits) {
      phys_write32(pg_desc_addr, pg_desc | want_bits);
    }
    uint32_t phys_base = pg_desc & ~page_mask;
    // After a read only, the first write goes through the tables again and sets M.
    mmu_atc_[idx] = AtcEntry{page_tag, phys_base, true, wp, s_only, write || (pg_desc & 0x10u) != 0};
    return phys_base | (addr & page_mask);
  }

  int ps = static_cast<int>((mmu_tc >> 20) & 0xFu);
  if (ps < 8) ps = 12;
  uint32_t page_mask = (1u << ps) - 1u;
  uint32_t page_tag = (addr >> ps) | (sup ? 0x80000000u : 0u);
  int idx = static_cast<int>((addr >> ps) & 63u);
  const AtcEntry& c = mmu_atc_[idx];
  if (c.valid && c.tag == page_tag) {
    if (write && c.wp) {
      bus_error(addr, write, instr);
      throw BusFault();
    }
    if (!write || c.mod) {
      return c.phys | (addr & page_mask);
    }
  }

  uint64_t root = ((mmu_tc & 0x02000000u) && sup) ? mmu_srp : mmu_crp;
  uint32_t root_hi = static_cast<uint32_t>(root >> 32);
  uint32_t root_lo = static_cast<uint32_t>(root);
  int dt = static_cast<int>(root_hi & 3u);
  uint32_t tbl_addr = root_lo & ~0xFu;
  bool wp = (root_hi & 4u) != 0;
  bool s_only = false;

  int is_shift = static_cast<int>((mmu_tc >> 16) & 0xFu);
  uint32_t va_rem = addr << is_shift;
  int tis[4] = {
    static_cast<int>((mmu_tc >> 12) & 0xFu),
    static_cast<int>((mmu_tc >> 8) & 0xFu),
    static_cast<int>((mmu_tc >> 4) & 0xFu),
    static_cast<int>(mmu_tc & 0xFu),
  };

  int rem_bits = 32 - is_shift;
  auto apply_page_desc = [&](uint32_t pfield) -> uint32_t {
    uint32_t block_mask = (rem_bits >= 32) ? 0xFFFFFFFFu
                        : (rem_bits > 0)   ? ((1u << rem_bits) - 1u)
                                           : 0u;
    uint32_t phys_addr = (pfield & ~block_mask) | (addr & block_mask);
    return phys_addr & ~page_mask;
  };

  uint32_t phys_base = addr & ~page_mask;
  uint32_t page_desc_addr = 0;
  uint32_t page_desc_word = 0;
  bool desc_mod = true;
  if (dt == 0) {
    bus_error(addr, write, instr);
    throw BusFault();
  }
  if (dt == 1) {
    phys_base = apply_page_desc(root_lo);
  } else {
    for (int lvl = 0; lvl < 4 && dt >= 2; ++lvl) {
      int ti = tis[lvl];
      if (ti == 0) break;
      uint32_t index = va_rem >> (32 - ti);
      va_rem <<= ti;
      rem_bits -= ti;
      uint32_t desc_addr = tbl_addr + index * (dt == 3 ? 8u : 4u);
      uint32_t next_addr = 0;
      uint32_t status_word = 0;
      if (dt == 3) {
        uint32_t dhi = phys_read32(desc_addr);
        next_addr = phys_read32(desc_addr + 4);
        status_word = dhi;
        dt = static_cast<int>(dhi & 3u);
        if (dhi & 4u) wp = true;
        if (dhi & 0x0100u) s_only = true;
      } else {
        next_addr = phys_read32(desc_addr);
        status_word = next_addr;
        dt = static_cast<int>(next_addr & 3u);
        if (next_addr & 4u) wp = true;
      }
      if (dt == 1) {
        phys_base = apply_page_desc(next_addr);
        page_desc_addr = desc_addr;
        page_desc_word = status_word;
        desc_mod = (status_word & 0x10u) != 0;
      } else if (dt >= 2) {
        if ((status_word & 0x08u) == 0) {
          phys_write32(desc_addr, status_word | 0x08u);
        }
        tbl_addr = next_addr & ~0xFu;
      }
      if (dt == 0) break;
    }
  }

  if (dt != 1 || (s_only && !sup) || (write && wp)) {
    bus_error(addr, write, instr);
    throw BusFault();
  }

  if (page_desc_addr != 0) {
    uint32_t want_bits = 0x08u | (write ? 0x10u : 0u);
    if ((page_desc_word & want_bits) != want_bits) {
      phys_write32(page_desc_addr, page_desc_word | want_bits);
      if (write) desc_mod = true;
    }
  }

  mmu_atc_[idx] = AtcEntry{page_tag, phys_base, true, wp, s_only, desc_mod};
  return phys_base | (addr & page_mask);
}

void M68k::exec_mmu(uint16_t op) {
  const auto mm = bus_.mmu_model();
  const bool is_ec030_acu = (mm == Bus::MmuModel::EC030_ACU);
  const bool is_68851 = (mm == Bus::MmuModel::M68851);
  if (!bus_.cpu_mmu() && !is_ec030_acu) illegal(op_pc_ + 2);
  int type = (op >> 6) & 7;
  int mode = (op >> 3) & 7;
  int reg = op & 7;

  auto mmu_cond = [&](int pred) -> bool {
    switch (pred & 0x0F) {
      case 0x0: return (mmu_mmusr & 0x8000u) != 0;  // BS
      case 0x1: return (mmu_mmusr & 0x8000u) == 0;  // BC
      case 0x2: return (mmu_mmusr & 0x4000u) != 0;  // LS
      case 0x3: return (mmu_mmusr & 0x4000u) == 0;  // LC
      case 0x4: return (mmu_mmusr & 0x2000u) != 0;  // SS
      case 0x5: return (mmu_mmusr & 0x2000u) == 0;  // SC
      case 0x6: return (mmu_mmusr & 0x0800u) != 0;  // WS
      case 0x7: return (mmu_mmusr & 0x0800u) == 0;  // WC
      case 0x8: return (mmu_mmusr & 0x0400u) != 0;  // IS
      case 0x9: return (mmu_mmusr & 0x0400u) == 0;  // IC
      case 0xA: return (mmu_mmusr & 0x0200u) != 0;  // MS
      case 0xB: return (mmu_mmusr & 0x0200u) == 0;  // MC
      case 0xC: return (mmu_mmusr & 0x0040u) != 0;  // TS
      case 0xD: return (mmu_mmusr & 0x0040u) == 0;  // TC
      default:  return false;
    }
  };

  if (type == 4) {  // PSAVE <ea> (MC68851 / 68030)
    if (is_ec030_acu) illegal(op_pc_ + 2);
    if ((sr & SR_S) == 0) privilege();
    uint32_t hdr = (mmu_tc & 0x80000000u) ? 0x01000000u : 0x00000000u;
    write_ea(mode, reg, 4, hdr);
    return;
  }
  if (type == 5) {  // PRESTORE <ea>
    if (is_ec030_acu) illegal(op_pc_ + 2);
    if ((sr & SR_S) == 0) privilege();
    (void)read_ea(mode, reg, 4);
    mmu_flush_atc();
    return;
  }
  if (type == 2 || type == 3) {  // PBcc.W / PBcc.L
    int pred = op & 0x3F;
    uint32_t base = pc;
    int32_t disp = (type == 2) ? static_cast<int32_t>(static_cast<int16_t>(fetch()))
                               : static_cast<int32_t>(read_imm(4));
    if (mmu_cond(pred)) {
      pc = static_cast<uint32_t>(static_cast<int32_t>(base) + disp);
    }
    cycles += 4;
    return;
  }
  if (type == 1) {  // PDBcc / PScc / PTRAPcc
    uint16_t ext = fetch();
    int pred = ext & 0x3F;
    if (mode == 1) {
      uint32_t base = pc;
      int16_t disp = static_cast<int16_t>(fetch());
      if (!mmu_cond(pred)) {
        uint16_t cnt = static_cast<uint16_t>((d[reg] - 1) & 0xffffu);
        d[reg] = (d[reg] & 0xffff0000u) | cnt;
        if (cnt != 0xffffu) pc = static_cast<uint32_t>(static_cast<int32_t>(base) + disp);
      }
      return;
    }
    if (mode == 7 && reg >= 2) {
      if (reg == 2) (void)fetch();
      else if (reg == 3) (void)read_imm(4);
      if (mmu_cond(pred)) group2(7, pc);
      return;
    }
    write_ea(mode, reg, 1, mmu_cond(pred) ? 0xFFu : 0x00u);
    return;
  }

  if ((sr & SR_S) == 0) privilege();
  uint16_t ext = fetch();
  int optype = (ext >> 13) & 7;
  int preg = (ext >> 10) & 7;
  bool rw = (ext & 0x0200u) != 0;   // 1 = reg -> mem
  bool fd = (ext & 0x0100u) != 0;

  if (optype == 0) {  // PMOVE TT0/TT1 (68030) or AC0/AC1 (68EC030) or BAD0..7 (MC68851)
    if (is_68851 && ((ext & 0x01E0u) == 0x0100u)) {
      int b_idx = (ext >> 2) & 7;
      if (rw) write_ea(mode, reg, 2, mmu_bad[b_idx]);
      else mmu_bad[b_idx] = static_cast<uint16_t>(read_ea(mode, reg, 2));
      cycles += 4;
      return;
    }
    if (is_68851 && ((ext & 0x01E0u) == 0x0140u)) {
      int b_idx = (ext >> 2) & 7;
      if (rw) write_ea(mode, reg, 2, mmu_bac[b_idx]);
      else mmu_bac[b_idx] = static_cast<uint16_t>(read_ea(mode, reg, 2));
      cycles += 4;
      return;
    }
    uint32_t* ttp = (preg == 2) ? &mmu_tt0 : (preg == 3) ? &mmu_tt1 : nullptr;
    if (!ttp) illegal(op_pc_ + 2);
    if (rw) {
      write_ea(mode, reg, 4, *ttp);
    } else {
      *ttp = read_ea(mode, reg, 4);
      if (!fd) mmu_flush_atc();
    }
    cycles += 6;
    return;
  }

  if (optype == 1) {  // PFLUSHA / PFLUSH / PLOAD / PVALID (MC68851)
    if (is_ec030_acu) illegal(op_pc_ + 2);
    if (preg == 1) {
      mmu_flush_atc();
    } else if (preg == 0) {
      uint32_t addr = ea_compute(mode, reg, 4, false);
      mmu_flush_addr(addr);
    } else {
      mmu_flush_atc();
    }
    cycles += 6;
    return;
  }

  if (optype == 2) {  // PMOVE TC / DRP / SRP / CRP / CAL / VAL / SCC
    if (is_ec030_acu) illegal(op_pc_ + 2);  // 68EC030 has no TC/CRP/SRP!
    if (preg == 0) {  // TC (32-bit)
      if (rw) {
        write_ea(mode, reg, 4, mmu_tc);
      } else {
        mmu_tc = read_ea(mode, reg, 4);
        if (!fd) mmu_flush_atc();
        refresh_cpu_cache();
      }
    } else if ((is_68851 && preg == 1) || preg == 2 || preg == 3) {  // DRP (68851) / SRP / CRP (64-bit)
      uint64_t* rp = (preg == 1) ? &mmu_drp : (preg == 2 ? &mmu_srp : &mmu_crp);
      uint32_t addr = ea_compute(mode, reg, 4, rw);
      if (rw) {
        write32(addr, static_cast<uint32_t>(*rp >> 32));
        write32(addr + 4, static_cast<uint32_t>(*rp));
      } else {
        uint64_t hi = read32(addr);
        uint64_t lo = read32(addr + 4);
        *rp = (hi << 32) | lo;
        if (!fd) mmu_flush_atc();
      }
    } else if (is_68851 && (preg == 4 || preg == 5 || preg == 6)) {  // CAL / VAL / SCC (8-bit on MC68851)
      uint8_t* reg8 = (preg == 4) ? &mmu_cal : (preg == 5 ? &mmu_val : &mmu_scc);
      if (rw) write_ea(mode, reg, 1, *reg8);
      else *reg8 = static_cast<uint8_t>(read_ea(mode, reg, 1));
    } else {
      illegal(op_pc_ + 2);
    }
    cycles += 8;
    return;
  }

  if (optype == 3) {  // PMOVE MMUSR (PSR) / PCSR (MC68851) / ACUSR (68EC030)
    if (preg == 0) {
      if (rw) write_ea(mode, reg, 2, mmu_mmusr);
      else mmu_mmusr = static_cast<uint16_t>(read_ea(mode, reg, 2));
      cycles += 4;
      return;
    }
    if (is_68851 && preg == 1) {  // PCSR on MC68851
      if (rw) write_ea(mode, reg, 2, mmu_pcsr);
      else mmu_pcsr = static_cast<uint16_t>(read_ea(mode, reg, 2));
      cycles += 4;
      return;
    }
    illegal(op_pc_ + 2);
  }

  if (optype == 4) {  // PTEST
    uint32_t addr = ea_compute(mode, reg, 4, false);
    int level = (ext >> 10) & 7;
    bool test_read = (ext & 0x0200u) != 0;
    bool set_a = (ext & 0x0100u) != 0;
    int an = (ext >> 5) & 7;
    int fc_spec = ext & 0x1F;
    uint32_t fc = 0;
    if ((fc_spec & 0x18) == 0x10) fc = static_cast<uint32_t>(fc_spec & 7);
    else if ((fc_spec & 0x18) == 0x08) fc = d[fc_spec & 7] & 7u;
    else if (fc_spec == 0x00) fc = sfc & 7u;
    else if (fc_spec == 0x01) fc = dfc & 7u;
    else fc = ((sr & SR_S) ? 5u : 1u);
    uint16_t status = 0;
    uint32_t last_desc = 0;
    bool sup = (fc & 4u) != 0;
    auto tt_hit = [&](uint32_t tt) -> bool {
      if ((tt & 0x00008000u) == 0) return false;
      uint32_t base = (tt >> 24) & 0xFFu;
      uint32_t mask = (tt >> 16) & 0xFFu;
      return (((addr >> 24) & 0xFFu) & ~mask) == (base & ~mask);
    };
    if (tt_hit(mmu_tt0) || tt_hit(mmu_tt1)) {
      status = 0x0040u;  // T bit
    } else if (level > 0) {
      auto phys_read32 = [&](uint32_t paddr) -> uint32_t {
        return (static_cast<uint32_t>(bus_.read16(paddr)) << 16) | bus_.read16(paddr + 2);
      };
      uint64_t root = ((mmu_tc & 0x02000000u) && sup) ? mmu_srp : mmu_crp;
      uint32_t rhi = static_cast<uint32_t>(root >> 32);
      uint32_t rlo = static_cast<uint32_t>(root);
      int dt = static_cast<int>(rhi & 3u);
      uint32_t tbl_addr = rlo & ~0xFu;
      bool wp = (rhi & 4u) != 0;
      bool s_only = false;
      int depth = 0;
      int is_shift = static_cast<int>((mmu_tc >> 16) & 0xFu);
      uint32_t va_rem = addr << is_shift;
      int tis[4] = {
        static_cast<int>((mmu_tc >> 12) & 0xFu),
        static_cast<int>((mmu_tc >> 8) & 0xFu),
        static_cast<int>((mmu_tc >> 4) & 0xFu),
        static_cast<int>(mmu_tc & 0xFu),
      };
      if (dt == 0) {
        status |= 0x0400u;  // I
      } else if (dt >= 2) {
        for (int lvl = 0; lvl < level && lvl < 4 && dt >= 2; ++lvl) {
          int ti = tis[lvl];
          if (ti == 0) break;
          ++depth;
          uint32_t index = va_rem >> (32 - ti);
          va_rem <<= ti;
          last_desc = tbl_addr + index * (dt == 3 ? 8u : 4u);
          if (dt == 3) {
            uint32_t dhi = phys_read32(last_desc);
            uint32_t dlo = phys_read32(last_desc + 4);
            dt = static_cast<int>(dhi & 3u);
            if (dhi & 4u) wp = true;
            if (dhi & 0x0100u) s_only = true;
            if (dt == 1 && (dhi & 0x10u)) status |= 0x0200u;
            if (dt >= 2) tbl_addr = dlo & ~0xFu;
          } else {
            uint32_t d = phys_read32(last_desc);
            dt = static_cast<int>(d & 3u);
            if (d & 4u) wp = true;
            if (dt == 1 && (d & 0x10u)) status |= 0x0200u;
            if (dt >= 2) tbl_addr = d & ~0xFu;
          }
          if (dt == 0) { status |= 0x0400u; break; }
        }
      }
      if (wp && !test_read) status |= 0x0800u;
      else if (wp) status |= 0x0800u;
      if (s_only) status |= 0x2000u;
      status |= static_cast<uint16_t>(depth & 7);
    }
    mmu_mmusr = status;
    if (set_a) {
      a[an] = last_desc;
      if (an == 7) sync_sp_from_a7();
    }
    cycles += 12;
    return;
  }

  illegal(op_pc_ + 2);
}

void M68k::movem(uint16_t op) {
  int mode = (op >> 3) & 7;
  int reg = op & 7;
  bool to_reg = (op & 0x0400) != 0;
  int size = (op & 0x0040) ? 4 : 2;
  uint16_t list = fetch();
  if (!to_reg && mode == 3) illegal(op_pc_ + 2);
  if (to_reg && mode == 4) illegal(op_pc_ + 2);
  if (mode == 0 || mode == 1 || (mode == 7 && reg == 4)) illegal(op_pc_ + 2);
  if (!to_reg && mode == 7 && reg >= 2) illegal(op_pc_ + 2);
  if (mode == 4) {
    uint32_t addr = a[reg];
    uint32_t initial = a[reg];
    for (int i = 0; i < 16; ++i) {
      if ((list & (1u << i)) == 0) continue;
      int r = 15 - i;
      addr -= static_cast<uint32_t>(size);
      uint32_t val = (r >= 8) ? a[r - 8] : d[r];
      // MOVEM An,-(An): the 68000 stores An as it was, the 68020 and later less the operand size (M68000PRM).
      if (r >= 8 && (r - 8) == reg) val = cached_cpu_030_ ? initial - static_cast<uint32_t>(size) : initial;
      if (size == 2) write16(addr, static_cast<uint16_t>(val));
      else write32(addr, val);
    }
    a[reg] = addr;
    if (reg == 7) sync_sp_from_a7();
  } else {
    uint32_t addr = (mode == 3) ? a[reg] : ea_compute(mode, reg, size, !to_reg);
    for (int i = 0; i < 16; ++i) {
      if ((list & (1u << i)) == 0) continue;
      if (to_reg) {
        uint32_t val = (size == 2) ? sext(read16(addr), 2) : read32(addr);
        addr += static_cast<uint32_t>(size);
        if (i < 8) d[i] = val;  // MOVEM.W mem->Dn sign-extends to full 32 bits (M68000UM)!
        else a[i - 8] = val;
      } else {
        uint32_t src = (i < 8) ? d[i] : a[i - 8];
        if (size == 2) write16(addr, static_cast<uint16_t>(src));
        else write32(addr, src);
        addr += static_cast<uint32_t>(size);
      }
    }
    if (mode == 3) a[reg] = addr;  // also when the list has An: the loaded value is lost
    if (reg == 7 || (to_reg && (list & 0x8000u))) sync_sp_from_a7();
    if (to_reg) cycles += 4;  // M68000UM Table 8-11: MOVEM mem->reg performs 1 trailing dummy read (4 cycles)
  }
}

void M68k::mul_div(uint16_t op, bool is_div, bool is_signed) {
  int dn_idx = (op >> 9) & 7;
  int mode = (op >> 3) & 7;
  int reg = op & 7;
  if (mode == 1) illegal(op_pc_ + 2);
  uint32_t src = read_ea(mode, reg, 2);
  if (!is_div) {
    uint32_t res;
    uint16_t s16 = static_cast<uint16_t>(src & 0xffffu);
    if (is_signed) {
      auto a16 = static_cast<int16_t>(d[dn_idx] & 0xffffu);
      auto b16 = static_cast<int16_t>(s16);
      res = static_cast<uint32_t>(static_cast<int32_t>(a16) * static_cast<int32_t>(b16));
      // M68000UM Section 8.3: MULS = 38 + 2*m where m is 01/10 bit-pair transitions in (src << 1)
      cycles += cached_cpu_060_plus_ ? 0 : cached_cpu_030_ ? 16 : (34 + 2 * popcount16(static_cast<uint16_t>(s16 ^ (s16 << 1))));
    } else {
      res = (d[dn_idx] & 0xffffu) * s16;
      // M68000UM Section 8.3: MULU = 38 + 2*popcount(src) (fetch already added 4 -> +34 + 2*pop)
      cycles += cached_cpu_060_plus_ ? 0 : cached_cpu_030_ ? 16 : (34 + 2 * popcount16(s16));
    }
    d[dn_idx] = res;
    set_logic(res, 4);
    return;
  }
  if ((src & 0xffffu) == 0) {
    if (!cached_cpu_010_plus_) sr &= ~(SR_N | SR_Z | SR_V | SR_C);
    group2(5, pc, 2, op_pc_);
    throw BusFault();
  }
  const int time = cached_cpu_030_ ? 0
                   : is_signed     ? divs_cycles_68000(static_cast<int32_t>(d[dn_idx]), static_cast<int16_t>(src))
                                   : divu_cycles_68000(d[dn_idx], static_cast<uint16_t>(src));
  if (!is_signed) {
    uint32_t dividend = d[dn_idx];
    uint32_t divisor = src & 0xffffu;
    uint32_t q = dividend / divisor;
    uint32_t r = dividend % divisor;
    if (q > 0xffffu) {
      sr |= SR_V;
      sr &= ~SR_C;
      cycles += cached_cpu_030_ ? 24 : time - 4;
      return;
    }
    d[dn_idx] = (r << 16) | (q & 0xffffu);
    sr &= ~(SR_V | SR_C);
    set_nz(q, 2);
  } else {
    int32_t dividend = static_cast<int32_t>(d[dn_idx]);
    int16_t divisor = static_cast<int16_t>(src & 0xffffu);
    if (divisor == -1 && d[dn_idx] == 0x80000000u) {
      sr |= SR_V;
      sr &= ~SR_C;
      cycles += cached_cpu_030_ ? 24 : time - 4;
      return;
    }
    int32_t q = dividend / divisor;
    int32_t r = dividend % divisor;
    if (q > 32767 || q < -32768) {
      sr |= SR_V;
      sr &= ~SR_C;
      cycles += cached_cpu_030_ ? 24 : time - 4;
      return;
    }
    d[dn_idx] = (static_cast<uint32_t>(r) << 16) | static_cast<uint16_t>(q);
    sr &= ~(SR_V | SR_C);
    set_nz(static_cast<uint32_t>(q) & 0xffffu, 2);
  }
  cycles += cached_cpu_030_ ? 32 : time - 4;
}

void M68k::addsub_group(uint16_t op, bool is_sub) {
  int reg = (op >> 9) & 7;
  int opmode = (op >> 6) & 7;
  int mode = (op >> 3) & 7;
  int ereg = op & 7;
  if (opmode == 3 || opmode == 7) {
    // ADDA / SUBA
    int size = (opmode == 3) ? 2 : 4;
    uint32_t src = read_ea(mode, ereg, size);
    if (size == 2) src = sext(src, 2);
    uint32_t dst = a[reg];
    uint32_t res = is_sub ? (dst - src) : (dst + src);
    a[reg] = res;
    if (reg == 7) sync_sp_from_a7();
    // M68000UM Table 8-4: ADDA.W = 8+ea (+4); ADDA.L = 8 (+4) reg/#imm, 6+ea (+2) mem
    if (size == 2 || mode <= 1 || (mode == 7 && ereg == 4)) cycles += 4;
    else cycles += 2;
    return;
  }
  int size = (opmode & 3) == 0 ? 1 : ((opmode & 3) == 1 ? 2 : 4);
  bool to_ea = opmode >= 4;
  if (to_ea && (mode == 0 || mode == 1)) {
    // ADDX / SUBX
    bool mem = (mode == 1);
    int x = (sr & SR_X) ? 1 : 0;
    uint32_t src, dst;
    uint32_t addr_d = 0, addr_s = 0;
    if (!mem) {
      src = dn(ereg, size);
      dst = dn(reg, size);
    } else {
      addr_s = a[ereg] - static_cast<uint32_t>(ea_delta(ereg, size));
      a[ereg] = addr_s;
      if (ereg == 7) sync_sp_from_a7();
      addr_d = a[reg] - static_cast<uint32_t>(ea_delta(reg, size));
      a[reg] = addr_d;
      if (reg == 7) sync_sp_from_a7();
      if (size == 1) { src = read8(addr_s); dst = read8(addr_d); }
      else if (size == 2) { src = read16(addr_s); dst = read16(addr_d); }
      else { src = read32(addr_s); dst = read32(addr_d); }
    }
    uint32_t res = 0;
    if (is_sub) apply_sub(dst, src, x, size, true, true, res);
    else apply_add(dst, src, x, size, true, true, res);
    if (!mem) {
      set_dn(reg, size, res);
      if (size == 4) cycles += 4;  // ADDX.L Dy,Dx = 8 (4+4), .B/.W = 4
    } else {
      if (size == 1) write8(addr_d, static_cast<uint8_t>(res));
      else if (size == 2) write16(addr_d, static_cast<uint16_t>(res));
      else write32(addr_d, res);
      cycles += 2;  // ADDX -(Ay),-(Ax): 4+4+4+4+2 = 18 (.B/.W), 4+8+8+8+2 = 30 (.L)
    }
    return;
  }
  if (to_ea) {
    if (mode == 1 || (mode == 7 && ereg >= 2)) illegal(op_pc_ + 2);
    uint32_t src = dn(reg, size);
    uint32_t dst = read_ea(mode, ereg, size, true);
    uint32_t res = 0;
    if (is_sub) apply_sub(dst, src, 0, size, false, true, res);
    else apply_add(dst, src, 0, size, false, true, res);
    write_ea(mode, ereg, size, res);
    return;  // Exact M68000UM Table 8-4: 8+ea (.B/.W), 12+ea (.L) already paid by fetch+read+write!
  }
  if (mode == 1 && size == 1) illegal(op_pc_ + 2);
  uint32_t src = read_ea(mode, ereg, size);
  uint32_t dst = dn(reg, size);
  uint32_t res = 0;
  if (is_sub) apply_sub(dst, src, 0, size, false, true, res);
  else apply_add(dst, src, 0, size, false, true, res);
  set_dn(reg, size, res);
  if (size == 4) {
    cycles += (mode <= 1 || (mode == 7 && ereg == 4)) ? 4 : 2;
  }
}

void M68k::step() {
  refresh_cpu_cache();
  step_same_model();
}

void M68k::step_same_model() {
  if (halted) return;
  if (stopped) {
    cycles += 4;
    service_interrupt();
    return;
  }
  op_pc_ = pc;
  last_pc = pc;
  step_a7_ = a[7];
  bool tracing = (sr & SR_T) != 0;
  trace_ring[trace_pos++ & 63] = pc;
  uint32_t saved_a[8]{};
  bool was_sup = (sr & SR_S) != 0;
  bool mmu_on = cached_mmu_active_;
  if (mmu_on) {
    for (int i = 0; i < 8; ++i) saved_a[i] = a[i];
  }
  try {
    uint16_t op = fetch();
    if (cached_cpu_080_ && (op & 0xFF00u) == 0x7100u) {
      rex_prefix_ = op;
      op = fetch();
    } else {
      rex_prefix_ = 0;
    }
    ir_ = op;
    last_op = op;
    if ((op & 0xFFFEu) == 0x4E7Cu && ext64_present()) {
      exec_64();
    } else {
      exec(op);
    }
    rex_prefix_ = 0;
  } catch (const BusFault&) {
    rex_prefix_ = 0;
    if (mmu_on && !halted) {
      for (int i = 0; i < 7; ++i) a[i] = saved_a[i];
      if (!was_sup) usp = saved_a[7];
    }
    return;
  }
  if (tracing && (sr & SR_T) && !stopped) {
    try {
      group2(9, pc);
    } catch (const BusFault&) {
    }
    return;
  }
  service_interrupt();
}

bool M68k::help_jit() {
  op_pc_ = pc;
  last_pc = pc;
  step_a7_ = a[7];
  rex_prefix_ = 0;
  reuse_ea_ = false;
  helping_ = true;
  helped_writes_.clear();
  bool done = true;
  try {
    const uint16_t op = fetch();
    ir_ = last_op = op;
    if ((op & 0xFFFEu) == 0x4E7Cu && ext64_present()) exec_64();
    else exec(op);
  } catch (const BusFault&) {  // an exception, whose handler comes next
  } catch (const M68kJit::Retry&) {
    done = false;
    for (size_t i = helped_writes_.size(); i-- > 0;) {  // as if it had not begun
      const HelpedWrite& w = helped_writes_[i];
      for (uint32_t k = 0; k < w.size; ++k) bus_.write8(w.addr + k, static_cast<uint8_t>(w.old >> ((w.size - 1 - k) * 8)));
    }
    handling_fault_ = false;
    mmu_fc_override_ = -1;
  }
  helping_ = false;
  return done;
}

static inline int size_from_opmode(int opmode_low2) {
  return opmode_low2 == 0 ? 1 : (opmode_low2 == 1 ? 2 : 4);
}

void M68k::exec(uint16_t op) {
  switch (op >> 12) {
    case 0x0: {
      if ((op & 0x0138) == 0x0108) {
        exec_bit_movep(op);
        return;
      }
      int grp = (op >> 8) & 0xf;
      int size_code = (op >> 6) & 3;
      int mode = (op >> 3) & 7;
      int reg = op & 7;

      // 68010/68EC030 additions in group 0: CMP2/CHK2, CAS/CAS2, MOVES
      if (cached_cpu_010_plus_) {
        if (cached_cpu_030_ && (grp == 0x0 || grp == 0x2 || grp == 0x4) && size_code == 3) {
          exec_cmp2_chk2(op);
          return;
        }
        if (cached_cpu_030_ && (grp == 0xA || grp == 0xC || grp == 0xE) && size_code == 3) {
          exec_cas(op);
          return;
        }
        if (grp == 0xE && size_code < 3) {  // MOVES
          if ((sr & SR_S) == 0) privilege();
          int sz = size_from_opmode(size_code);
          if (mode == 0 || mode == 1 || (mode == 7 && reg >= 2)) illegal(op_pc_ + 2);
          uint16_t ext = fetch();
          int rn = (ext >> 12) & 7;
          bool is_an = (ext & 0x8000) != 0;
          bool to_ea = (ext & 0x0800) != 0;
          uint32_t ea = ea_compute(mode, reg, sz, to_ea);
          struct FcGuard {
            int& slot;
            explicit FcGuard(int& s, int fc) : slot(s) { slot = fc; }
            ~FcGuard() { slot = -1; }
          } fc_guard(mmu_fc_override_, static_cast<int>((to_ea ? dfc : sfc) & 7u));
          if (to_ea) {
            uint32_t v = is_an ? a[rn] : dn(rn, sz);
            if (sz == 1) write8(ea, static_cast<uint8_t>(v));
            else if (sz == 2) write16(ea, static_cast<uint16_t>(v));
            else write32(ea, v);
          } else {
            uint32_t v = (sz == 1) ? read8(ea) : (sz == 2) ? read16(ea) : read32(ea);
            if (is_an) {
              a[rn] = (sz < 4) ? sext(v, sz) : v;
              if (rn == 7) sync_sp_from_a7();
            } else {
              set_dn(rn, sz, v);
            }
          }
          return;
        }
      }

      if ((op & 0xF100) == 0x0100 || (op & 0xFF00) == 0x0800) {
        exec_bit_movep(op);
        return;
      }

      if ((grp == 0x0 || grp == 0x2 || grp == 0x4 || grp == 0x6 || grp == 0xA || grp == 0xC) &&
          (op & 0x0100) == 0) {
        if (mode == 7 && reg == 4 && (grp == 0x0 || grp == 0x2 || grp == 0xA)) {
          bool ccr = (op & 0x00FF) == 0x003C;
          bool srform = (op & 0x00FF) == 0x007C;
          if (ccr || srform) {
            uint16_t imm = fetch();
            if (srform) {
              if ((sr & SR_S) == 0) privilege();
              uint16_t neu = (grp == 0) ? static_cast<uint16_t>(sr | imm)
                           : (grp == 2) ? static_cast<uint16_t>(sr & imm)
                                        : static_cast<uint16_t>(sr ^ imm);
              write_sr(neu);
            } else {
              uint8_t imm8 = static_cast<uint8_t>(imm & 0x1Fu);
              uint8_t c = static_cast<uint8_t>(sr & 0x1Fu);
              if (grp == 0) c = static_cast<uint8_t>(c | imm8);
              else if (grp == 2) c = static_cast<uint8_t>(c & imm8);
              else c = static_cast<uint8_t>(c ^ imm8);
              sr = static_cast<uint16_t>((sr & 0xFF00u) | c);
            }
            cycles += 12;  // 4 (op) + 4 (imm) + 12 = 20 cycles (M68000UM Table 8-5)
            return;
          }
        }
        if (size_code == 3) illegal(op_pc_ + 2);
        int size = size_from_opmode(size_code);
        if (grp == 0xC) {  // CMPI
          if (mode == 1 || (mode == 7 && (reg == 4 || (!cached_cpu_030_ && reg >= 2)))) {
            illegal(op_pc_ + 2);
          }
          uint32_t imm = read_imm(size);
          uint32_t dst = read_ea(mode, reg, size);
          compare(dst, imm, size);
          if (mode == 0 && size == 4) cycles += 2;  // CMPI.L #imm, Dn = 14 (4+8+2)
          return;
        }
        if (mode == 1 || (mode == 7 && reg >= 2)) illegal(op_pc_ + 2);
        uint32_t imm = read_imm(size);
        uint32_t dst = read_ea(mode, reg, size, true);
        uint32_t res = 0;
        if (grp == 0) { res = dst | imm; set_logic(res, size); }
        else if (grp == 2) { res = dst & imm; set_logic(res, size); }
        else if (grp == 4) { apply_sub(dst, imm, 0, size, false, true, res); }
        else if (grp == 6) { apply_add(dst, imm, 0, size, false, true, res); }
        else { res = dst ^ imm; set_logic(res, size); }
        write_ea(mode, reg, size, res);
        if (mode == 0 && size == 4) cycles += 4;  // <op>I.L #imm, Dn = 16 (4+8+4)
        return;
      }
      illegal(op_pc_ + 2);
      return;
    }

    case 0x1:
    case 0x2:
    case 0x3:
      exec_move(op);
      return;

    case 0x4: {
      int mode = (op >> 3) & 7;
      int reg = op & 7;

      // NEGX / CLR / NEG / NOT (size_code 0..2)
      if (((op & 0xF900) == 0x4000) && ((op >> 6) & 3) != 3) {
        int sub = (op >> 8) & 0xf;
        int size = size_from_opmode((op >> 6) & 3);
        if (mode == 1 || (mode == 7 && reg >= 2)) illegal(op_pc_ + 2);
        uint32_t dst = 0;
        if (sub == 0x2 && cached_cpu_010_plus_) {
          // On 68010/68020/68030, CLR writes zero directly without reading the operand first!
          reuse_ea_ = false;
        } else {
          dst = read_ea(mode, reg, size, true);
        }
        uint32_t res = 0;
        int x = (sr & SR_X) ? 1 : 0;
        if (sub == 0x0) {  // NEGX
          apply_sub(0, dst, x, size, true, true, res);
        } else if (sub == 0x2) {  // CLR
          res = 0;
          sr = static_cast<uint16_t>((sr & ~(SR_N | SR_V | SR_C)) | SR_Z);
        } else if (sub == 0x4) {  // NEG
          apply_sub(0, dst, 0, size, false, true, res);
        } else {  // NOT
          res = (~dst) & mask_of(size);
          set_logic(res, size);
        }
        write_ea(mode, reg, size, res);
        if (mode == 0 && size == 4) cycles += 2;  // .L on Dn = 6 cycles (4+2)
        return;
      }

      if ((op & 0xFFC0) == 0x40C0) {  // MOVE from SR
        if (cached_cpu_010_plus_ && (sr & SR_S) == 0) privilege();  // Privileged on 68010/020/030/040/060!
        if (mode == 1 || (mode == 7 && reg >= 2)) illegal(op_pc_ + 2);
        if (!cached_cpu_010_plus_) {
          // 68000 performs a dummy read before writing SR.
          if (mode >= 2) (void)read_ea(mode, reg, 2, true);
          else cycles += 2;
        }
        write_ea(mode, reg, 2, sr);
        return;
      }
      if ((op & 0xFFC0) == 0x42C0) {  // MOVE from CCR (68010/68EC030)
        if (!cached_cpu_010_plus_) illegal(op_pc_ + 2);
        if (mode == 1 || (mode == 7 && reg >= 2)) illegal(op_pc_ + 2);
        write_ea(mode, reg, 2, sr & 0x00FFu);
        if (mode == 0) cycles += 2;
        return;
      }
      if ((op & 0xFFC0) == 0x44C0) {  // MOVE to CCR
        if (mode == 1) illegal(op_pc_ + 2);
        uint16_t v = static_cast<uint16_t>(read_ea(mode, reg, 2));
        sr = static_cast<uint16_t>((sr & 0xFF00u) | (v & 0x001Fu));
        cycles += 8;  // 12 + ea
        return;
      }
      if ((op & 0xFFC0) == 0x46C0) {  // MOVE to SR
        if ((sr & SR_S) == 0) privilege();
        if (mode == 1) illegal(op_pc_ + 2);
        uint16_t neu = static_cast<uint16_t>(read_ea(mode, reg, 2));
        write_sr(neu);
        cycles += 8;  // 12 + ea
        return;
      }
      if ((op & 0xFFF8) == 0x4808 && cached_cpu_030_) {  // LINK.L An, #<d32> (68020/68EC030)
        int32_t disp = static_cast<int32_t>(read_imm(4));
        uint32_t old = a[reg];
        push32(reg == 7 ? old - 4 : old);
        a[reg] = a[7];
        a[7] = static_cast<uint32_t>(static_cast<int32_t>(a[7]) + disp);
        sync_sp_from_a7();
        return;
      }
      if ((op & 0xFFC0) == 0x4800) {  // NBCD
        if (mode == 1 || (mode == 7 && reg >= 2)) illegal(op_pc_ + 2);
        uint8_t dst = static_cast<uint8_t>(read_ea(mode, reg, 1, true));
        uint8_t res = 0;
        bool carry = false;
        bcd_sub(0, dst, (sr & SR_X) ? 1 : 0, res, carry);
        if (carry) sr |= SR_C | SR_X;
        else sr &= ~(SR_C | SR_X);
        if (res) sr &= ~SR_Z;
        if (res & 0x80) sr |= SR_N;
        else sr &= ~SR_N;
        write_ea(mode, reg, 1, res);
        if (mode == 0) cycles += 2;  // NBCD Dn = 6 (4+2)
        return;
      }
      if ((op & 0xFFF8) == 0x4840) {  // SWAP
        uint32_t v = (d[reg] >> 16) | (d[reg] << 16);
        d[reg] = v;
        set_logic(v, 4);
        return;  // 4 cycles
      }
      if ((op & 0xFFF8) == 0x4848) {  // BKPT #<data>
        illegal(op_pc_ + 2);
      }
      if ((op & 0xFFC0) == 0x4840) {  // PEA
        uint32_t addr = ea_control(mode, reg);
        push32(addr);
        return;  // 4 (op) + ea_control + 8 (push32) = exact M68000UM Table 8-10!
      }
      if ((op & 0xFFF8) == 0x4880) {  // EXT.W
        uint32_t v = sext(d[reg] & 0xffu, 1);
        d[reg] = (d[reg] & 0xffff0000u) | (v & 0xffffu);
        set_logic(v, 2);
        return;  // 4 cycles
      }
      if ((op & 0xFFF8) == 0x48C0) {  // EXT.L
        uint32_t v = sext(d[reg] & 0xffffu, 2);
        d[reg] = v;
        set_logic(v, 4);
        return;  // 4 cycles
      }
      if ((op & 0xFFF8) == 0x49C0 && cached_cpu_030_) {  // EXTB.L Dn (68020/68EC030)
        uint32_t v = sext(d[reg] & 0xffu, 1);
        d[reg] = v;
        set_logic(v, 4);
        return;
      }
      if ((op & 0xFB80) == 0x4880) {  // MOVEM
        movem(op);
        return;
      }
      if ((op & 0xFFC0) == 0x4AC0) {  // TAS / ILLEGAL
        if (op == 0x4AFC) illegal(op_pc_ + 2);
        if (mode == 1 || (mode == 7 && reg >= 2)) illegal(op_pc_ + 2);
        uint8_t v = static_cast<uint8_t>(read_ea(mode, reg, 1, true));
        set_logic(v, 1);
        v |= 0x80u;
        write_ea(mode, reg, 1, v);
        if (mode >= 2) cycles += 2;  // TAS <ea> = 14 for (An) (4+4+4+2), TAS Dn = 4
        return;
      }
      if ((op & 0xFF00) == 0x4A00) {  // TST
        int size_code = (op >> 6) & 3;
        if (size_code == 3) illegal(op_pc_ + 2);
        int size = size_from_opmode(size_code);
        if (mode == 1 && (size == 1 || !cached_cpu_030_)) illegal(op_pc_ + 2);
        if (!cached_cpu_030_ && mode == 7 && reg >= 2) illegal(op_pc_ + 2);
        uint32_t v = read_ea(mode, reg, size);
        set_logic(v, size);
        return;  // 4 + ea
      }
      if ((op & 0xFFC0) == 0x4C00 && cached_cpu_030_) {  // MULU.L / MULS.L
        exec_mul_long(op);
        return;
      }
      if ((op & 0xFFC0) == 0x4C40 && cached_cpu_030_) {  // DIVU.L / DIVS.L / DIVUL.L / DIVSL.L
        exec_div_long(op);
        return;
      }
      if ((op & 0xFFF0) == 0x4E40) {  // TRAP #<vector>
        group2(32 + (op & 0xf), pc);
        throw BusFault();
      }
      if ((op & 0xFFF8) == 0x4E50) {  // LINK.W
        auto disp = static_cast<int16_t>(fetch());
        uint32_t old = a[reg];
        push32(reg == 7 ? old - 4 : old);
        a[reg] = a[7];
        a[7] = static_cast<uint32_t>(static_cast<int32_t>(a[7]) + disp);
        sync_sp_from_a7();
        return;  // 4 (op) + 4 (disp) + 8 (push32) = 16 cycles
      }
      if ((op & 0xFFF8) == 0x4E58) {  // UNLK
        a[7] = a[reg];
        sync_sp_from_a7();
        a[reg] = pop32();
        if (reg == 7) sync_sp_from_a7();
        return;  // 4 (op) + 8 (pop32) = 12 cycles
      }
      if ((op & 0xFFF0) == 0x4E60) {  // MOVE USP
        if ((sr & SR_S) == 0) privilege();
        if (op & 8) {
          a[reg] = usp;
          if (reg == 7) sync_sp_from_a7();
        } else {
          usp = a[reg];
        }
        return;  // 4 cycles
      }
      if (op == 0x4E70) {  // RESET
        if ((sr & SR_S) == 0) privilege();
        cycles += 128;  // 4 + 128 = 132 cycles (M68000UM)
        bus_.reset_peripherals();
        return;
      }
      if (op == 0x4E71) {  // NOP
        return;  // 4 cycles
      }
      if (op == 0x4E72) {  // STOP #<imm>
        uint16_t neu = fetch();
        if ((sr & SR_S) == 0 || (neu & SR_S) == 0) privilege();
        write_sr(neu);
        stopped = true;
        return;  // 4 cycles (4+4 = 8; STOP takes 4 minimum)
      }
      if (op == 0x4E73) {  // RTE
        if ((sr & SR_S) == 0) privilege();
        for (;;) {
          uint16_t neu = pop16();
          uint32_t npc = pop32();
          if (cached_cpu_010_plus_) {
            uint16_t fmt_word = pop16();
            int fmt = (fmt_word >> 12) & 0xF;
            if (fmt == 0x0) {
              write_sr(neu);
              pc = npc;
              break;
            } else if (fmt == 0x1) {
              // Throwaway 4-word frame: restore SR (which switches MSP/ISP) and pop real frame!
              write_sr(neu);
              continue;
            } else if (fmt == 0x2) {
              a[7] += 4;
              sync_sp_from_a7();
              write_sr(neu);
              pc = npc;
              break;
            } else if (fmt == 0x8) {
              // 68010 29-word long bus fault frame
              a[7] += 50;
              sync_sp_from_a7();
              write_sr(neu);
              pc = npc;
              break;
            } else if (fmt == 0x9) {
              a[7] += 12;
              sync_sp_from_a7();
              write_sr(neu);
              pc = npc;
              break;
            } else if (fmt == 0xA) {
              a[7] += 24;
              sync_sp_from_a7();
              write_sr(neu);
              pc = npc;
              break;
            } else if (fmt == 0xB) {
              a[7] += 84;
              sync_sp_from_a7();
              write_sr(neu);
              pc = npc;
              break;
            } else {
              group2(14, op_pc_);  // Format Error (vector 14)
              throw BusFault();
            }
          } else {
            write_sr(neu);
            pc = npc;
            cycles += 4;  // 4 (op) + 4 (SR) + 8 (PC) + 4 = 20 cycles
            break;
          }
        }
        restore_ext64();
        return;
      }
      if (op == 0x4E74 && cached_cpu_010_plus_) {  // RTD #<d16> (68010/020/030/040/060)
        int16_t disp = static_cast<int16_t>(fetch());
        pc = pop32();
        a[7] = static_cast<uint32_t>(static_cast<int32_t>(a[7]) + disp);
        sync_sp_from_a7();
        return;
      }
      if (op == 0x4E75) {  // RTS
        pc = pop32();
        cycles += 4;  // 4 (op) + 8 (pop32) + 4 = 16 cycles
        return;
      }
      if (op == 0x4E76) {  // TRAPV
        if (sr & SR_V) {
          group2(7, pc, 2, op_pc_);
          throw BusFault();
        }
        return;  // 4 cycles when not taken
      }
      if (op == 0x4E77) {  // RTR
        uint16_t ccr = pop16();
        sr = static_cast<uint16_t>((sr & 0xFF00u) | (ccr & 0x001Fu));
        pc = pop32();
        cycles += 4;  // 4 + 4 + 8 + 4 = 20 cycles
        return;
      }
      if (op == 0x4E7A || op == 0x4E7B) {  // MOVEC (68010/68EC030/68040/68060/68080)
        if (!cached_cpu_010_plus_) illegal(op_pc_ + 2);
        if ((sr & SR_S) == 0) privilege();
        uint16_t ext = fetch();
        int rn = (ext >> 12) & 7;
        bool is_an = (ext & 0x8000) != 0;
        uint16_t rc = ext & 0x0FFFu;
        bool to_rc = (op == 0x4E7B);
        sync_sp_from_a7();
        const bool is_010 = (bus_.cpu_model() == Bus::CpuModel::M68010);
        const bool is_040p = cached_cpu_040_plus_;
        const bool is_060p = cached_cpu_060_plus_;
        const bool is_080 = cached_cpu_080_;
        const bool has_paged_mmu = bus_.cpu_mmu();
        if (!to_rc) {
          uint32_t val = 0;
          switch (rc) {
            case 0x000: val = sfc & 7u; break;
            case 0x001: val = dfc & 7u; break;
            case 0x002: if (is_010) illegal(op_pc_); val = cacr; break;
            case 0x003: if (is_040p && has_paged_mmu) val = mmu_tc; else illegal(op_pc_); break;
            case 0x004: if (is_040p) val = mmu_itt0; else illegal(op_pc_); break;
            case 0x005: if (is_040p) val = mmu_itt1; else illegal(op_pc_); break;
            case 0x006: if (is_040p) val = mmu_dtt0; else illegal(op_pc_); break;
            case 0x007: if (is_040p) val = mmu_dtt1; else illegal(op_pc_); break;
            case 0x008: if (is_060p) val = buscr; else illegal(op_pc_); break;
            case 0x800: val = usp; break;
            case 0x801: val = vbr; break;
            case 0x802: if (is_010) illegal(op_pc_); val = caar; break;
            case 0x803: if (is_010) illegal(op_pc_); val = msp; break;
            case 0x804: if (is_010) illegal(op_pc_); val = ssp; break;
            case 0x805: if (is_040p && has_paged_mmu) val = mmu_mmusr; else illegal(op_pc_); break;
            case 0x806: if (is_040p && has_paged_mmu) val = static_cast<uint32_t>(mmu_crp); else illegal(op_pc_); break;
            case 0x807: if (is_040p && has_paged_mmu) val = static_cast<uint32_t>(mmu_srp); else illegal(op_pc_); break;
            case 0x808:
              if (is_060p) {
                uint32_t id_bits = is_080 ? 0x04800100u
                                 : (bus_.cpu_model() == Bus::CpuModel::M68060 ? 0x04300100u : 0x04310100u);
                val = id_bits | (pcr & 0x000001FFu);
              } else {
                illegal(op_pc_);
              }
              break;  // 68060 / 68080 PCR
            case 0x809: if (is_080) val = static_cast<uint32_t>(cycles); else illegal(op_pc_); break;  // 68080 CCC
            case 0x80A: if (is_080) val = iepc; else illegal(op_pc_); break;
            case 0x80B: if (is_080) val = depc; else illegal(op_pc_); break;
            default: illegal(op_pc_);
          }
          if (is_an) {
            a[rn] = val;
            if (rn == 7) sync_sp_from_a7();
          } else {
            d[rn] = val;
          }
        } else {
          uint32_t val = is_an ? a[rn] : d[rn];
          switch (rc) {
            case 0x000: sfc = val & 7u; break;
            case 0x001: dfc = val & 7u; break;
            case 0x002:
              if (is_010) illegal(op_pc_);
              // 68EC020/68020 CACR: EI(0), FI(1). 68030 adds ED/FD/WA. 68040/060/080 uses DE(31)/IE(15).
              cacr = val & (is_040p ? 0xA0808000u
                           : (bus_.cpu_model() == Bus::CpuModel::M68020 ||
                              bus_.cpu_model() == Bus::CpuModel::M68EC020 ? 0x0003u : 0x3313u));
              if (jit_) jit_->code_may_have_changed();
              break;
            case 0x003: if (is_040p && has_paged_mmu) { mmu_tc = val; mmu_flush_atc(); } else illegal(op_pc_); break;
            case 0x004: if (is_040p) { mmu_itt0 = val; mmu_tt0 = val; mmu_flush_atc(); } else illegal(op_pc_); break;
            case 0x005: if (is_040p) { mmu_itt1 = val; mmu_tt1 = val; mmu_flush_atc(); } else illegal(op_pc_); break;
            case 0x006: if (is_040p) { mmu_dtt0 = val; mmu_tt0 = val; mmu_flush_atc(); } else illegal(op_pc_); break;
            case 0x007: if (is_040p) { mmu_dtt1 = val; mmu_tt1 = val; mmu_flush_atc(); } else illegal(op_pc_); break;
            case 0x008: if (is_060p) buscr = val; else illegal(op_pc_); break;
            case 0x800: usp = val; break;
            case 0x801: vbr = val; break;
            case 0x802: if (is_010) illegal(op_pc_); caar = val; break;
            case 0x803: if (is_010) illegal(op_pc_); msp = val; load_a7_from_sr(sr); break;
            case 0x804: if (is_010) illegal(op_pc_); ssp = val; load_a7_from_sr(sr); break;
            case 0x805: if (is_040p && has_paged_mmu) mmu_mmusr = static_cast<uint16_t>(val); else illegal(op_pc_); break;
            case 0x806: if (is_040p && has_paged_mmu) { mmu_crp = (mmu_crp & 0xFFFFFFFF00000000ull) | val; mmu_flush_atc(); } else illegal(op_pc_); break;
            case 0x807: if (is_040p && has_paged_mmu) { mmu_srp = (mmu_srp & 0xFFFFFFFF00000000ull) | val; mmu_flush_atc(); } else illegal(op_pc_); break;
            case 0x808: if (is_060p) { pcr = (pcr & 0xFFFFFE00u) | (val & 0x000001FFu); if (jit_) jit_->forget_all(); } else illegal(op_pc_); break;
            case 0x809: if (!is_080) illegal(op_pc_); break;
            case 0x80A: if (is_080) iepc = val; else illegal(op_pc_); break;
            case 0x80B: if (is_080) depc = val; else illegal(op_pc_); break;
            default: illegal(op_pc_);
          }
        }
        cycles += 4;
        return;
      }
      if ((op & 0xFFC0) == 0x4E80) {  // JSR
        uint32_t dest = ea_control(mode, reg);
        if ((dest & 1) == 0 || cached_cpu_010_plus_) push32(pc);  // the 68000 faults first
        pc = dest;
        if (mode == 2) cycles += 4;
        else if (mode == 5 || (mode == 7 && (reg == 0 || reg == 2))) cycles += 2;
        else if (mode == 6 || (mode == 7 && reg == 3)) cycles += 2;
        return;
      }
      if ((op & 0xFFC0) == 0x4EC0) {  // JMP
        pc = ea_control(mode, reg);
        if (mode == 2) cycles += 4;
        else if (mode == 5 || (mode == 7 && (reg == 0 || reg == 2))) cycles += 2;
        else if (mode == 6 || (mode == 7 && reg == 3)) cycles += 2;
        return;
      }
      if ((op & 0xF1C0) == 0x41C0) {  // LEA
        int areg = (op >> 9) & 7;
        a[areg] = ea_control(mode, reg);
        if (areg == 7) sync_sp_from_a7();
        return;  // Exact M68000UM Table 8-10!
      }
      if ((op & 0xF1C0) == 0x4180 || (cached_cpu_030_ && (op & 0xF1C0) == 0x4100)) {  // CHK.W / CHK.L
        int size = ((op & 0x0080) != 0) ? 2 : 4;
        if (mode == 1) illegal(op_pc_ + 2);
        int dnreg = (op >> 9) & 7;
        int32_t bound = static_cast<int32_t>(sext(read_ea(mode, reg, size), size));
        int32_t val = static_cast<int32_t>(sext(dn(dnreg, size), size));
        sr &= ~(SR_Z | SR_V | SR_C);
        if (val == 0) sr |= SR_Z;
        if (val < 0 || val > bound) {
          if (val < 0) {
            sr |= SR_N;
            if (!cached_cpu_010_plus_ && val <= bound) cycles += 2;
          } else {
            sr &= ~SR_N;
          }
          group2(6, pc, 2, op_pc_);
          throw BusFault();
        }
        cycles += 6;  // 10 + ea
        return;
      }
      illegal(op_pc_ + 2);
      return;
    }

    case 0x5: {
      int data = (op >> 9) & 7;
      if (data == 0) data = 8;
      int size_code = (op >> 6) & 3;
      int mode = (op >> 3) & 7;
      int reg = op & 7;
      if (size_code == 3) {
        int cc = (op >> 8) & 0xf;
        if (mode == 1) {  // DBcc
          uint32_t base = pc;
          auto disp = static_cast<int16_t>(fetch());
          if (!condition(cc)) {
            uint16_t cnt = static_cast<uint16_t>((d[reg] - 1) & 0xffffu);
            d[reg] = (d[reg] & 0xffff0000u) | cnt;
            if (cnt != 0xffffu) {
              pc = static_cast<uint32_t>(static_cast<int32_t>(base) + disp);
              cycles += 2;  // 4+4+2 = 10 cycles (branch taken)
            } else {
              cycles += 6;  // 4+4+6 = 14 cycles (counter expired)
            }
          } else {
            cycles += 4;    // 4+4+4 = 12 cycles (cc true)
          }
          return;
        }
        if (cached_cpu_030_ && mode == 7 && (reg == 2 || reg == 3 || reg == 4)) {  // TRAPcc
          if (reg == 2) fetch();
          else if (reg == 3) read_imm(4);
          if (condition(cc)) {
            group2(7, pc, 2, op_pc_);
            throw BusFault();
          }
          return;
        }
        if (mode == 1 || (mode == 7 && reg >= 2)) illegal(op_pc_ + 2);
        bool cond = condition(cc);
        write_ea(mode, reg, 1, cond ? 0xffu : 0x00u);
        if (mode == 0) {
          if (cond) cycles += 2;  // Scc Dn: 4 false, 6 true
        } else {
          cycles += (mode == 4 && !cached_cpu_030_) ? 6 : 4;  // Scc <ea>: 8 + ea (-(An) is 8+6=14)
        }
        return;
      }
      int size = size_from_opmode(size_code);
      bool is_sub = (op & 0x0100) != 0;
      if (mode == 1) {  // ADDQ / SUBQ An
        if (size == 1) illegal(op_pc_ + 2);
        a[reg] = is_sub ? (a[reg] - static_cast<uint32_t>(data))
                        : (a[reg] + static_cast<uint32_t>(data));
        if (reg == 7) sync_sp_from_a7();
        cycles += 4;  // 4 + 4 = 8 cycles
        return;
      }
      if (mode == 7 && reg >= 2) illegal(op_pc_ + 2);
      uint32_t dst = read_ea(mode, reg, size, true);
      uint32_t res = 0;
      if (is_sub) apply_sub(dst, static_cast<uint32_t>(data), 0, size, false, true, res);
      else apply_add(dst, static_cast<uint32_t>(data), 0, size, false, true, res);
      write_ea(mode, reg, size, res);
      if (mode == 0 && size == 4) cycles += 4;  // ADDQ.L/SUBQ.L Dn = 8 (4+4), .B/.W = 4
      return;
    }

    case 0x6: {
      int cc = (op >> 8) & 0xf;
      int disp = op & 0xff;
      if (cc == 0) {  // BRA
        branch(disp);
        return;
      }
      if (cc == 1) {  // BSR
        uint32_t next = pc;
        if (disp == 0) next = pc + 2;
        else if (disp == 0xFF && cached_cpu_030_) next = pc + 4;
        push32(next);
        branch(disp);  // 4(op) + 8(push32) + 6 = 18 (.B), 4+8+4+2 = 18 (.W)
        return;
      }
      if (condition(cc)) {
        branch(disp);
      } else {
        if (disp == 0) fetch();
        else if (disp == 0xFF && cached_cpu_030_) read_imm(4);
        cycles += 4;  // Bcc not taken: 4+4 = 8 (.B), 4+4+4 = 12 (.W)
      }
      return;
    }

    case 0x7: {  // MOVEQ (and 68080 high-bank MOVEQ via $71xx prefix)
      if (op & 0x0100) illegal(op_pc_ + 2);
      int reg = (op >> 9) & 7;
      uint32_t val = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(op & 0xff)));
      if (cached_cpu_080_ && (rex_prefix_ & 0x0008u) != 0) {
        d_high[reg] = val;
      } else {
        d[reg] = val;
      }
      set_logic(val, 4);
      return;  // 4 cycles!
    }

    case 0x8:
    case 0xC: {
      bool is_or = ((op & 0xF000) == 0x8000);
      int reg = (op >> 9) & 7;
      int opmode = (op >> 6) & 7;
      int mode = (op >> 3) & 7;
      int ereg = op & 7;
      if (opmode == 3 || opmode == 7) {
        mul_div(op, is_or, opmode == 7);
        return;
      }
      // 68EC030 PACK / UNPK in 0x8xxx group (opmode 5 = PACK, opmode 6 = UNPK, mode 0 or 1)
      if (is_or && cached_cpu_030_ && (mode == 0 || mode == 1) && (opmode == 5 || opmode == 6)) {
        uint16_t adj = fetch();
        bool mem = (mode == 1);
        if (opmode == 5) {  // PACK
          uint16_t src16 = 0;
          if (!mem) {
            src16 = static_cast<uint16_t>(d[ereg]);
          } else {
            a[ereg] -= static_cast<uint32_t>(ea_delta(ereg, 2));
            if (ereg == 7) sync_sp_from_a7();
            uint8_t lo = read8(a[ereg] + 1);
            uint8_t hi = read8(a[ereg]);
            src16 = static_cast<uint16_t>((hi << 8) | lo);
          }
          uint16_t sum = static_cast<uint16_t>(src16 + adj);
          uint8_t packed = static_cast<uint8_t>(((sum >> 4) & 0xF0u) | (sum & 0x0Fu));
          if (!mem) set_dn(reg, 1, packed);
          else {
            a[reg] -= static_cast<uint32_t>(ea_delta(reg, 1));
            if (reg == 7) sync_sp_from_a7();
            write8(a[reg], packed);
          }
        } else {  // UNPK
          uint8_t src8 = 0;
          if (!mem) src8 = static_cast<uint8_t>(d[ereg]);
          else {
            a[ereg] -= static_cast<uint32_t>(ea_delta(ereg, 1));
            if (ereg == 7) sync_sp_from_a7();
            src8 = read8(a[ereg]);
          }
          uint16_t unpk = static_cast<uint16_t>((((src8 >> 4) & 0x0Fu) << 8) | (src8 & 0x0Fu));
          uint16_t res16 = static_cast<uint16_t>(unpk + adj);
          if (!mem) set_dn(reg, 2, res16);
          else {
            a[reg] -= static_cast<uint32_t>(ea_delta(reg, 2));
            if (reg == 7) sync_sp_from_a7();
            write8(a[reg] + 1, static_cast<uint8_t>(res16));
            write8(a[reg], static_cast<uint8_t>(res16 >> 8));
          }
        }
        return;
      }

      int size = size_from_opmode(opmode & 3);
      bool to_ea = opmode >= 4;
      if (to_ea && (mode == 0 || mode == 1) && opmode == 4) {
        // ABCD / SBCD
        bool mem = (mode == 1);
        uint8_t src, dst;
        uint32_t ad = 0, as = 0;
        if (!mem) {
          src = static_cast<uint8_t>(d[ereg]);
          dst = static_cast<uint8_t>(d[reg]);
        } else {
          as = a[ereg] - static_cast<uint32_t>(ea_delta(ereg, 1));
          a[ereg] = as;
          if (ereg == 7) sync_sp_from_a7();
          ad = a[reg] - static_cast<uint32_t>(ea_delta(reg, 1));
          a[reg] = ad;
          if (reg == 7) sync_sp_from_a7();
          src = read8(as);
          dst = read8(ad);
        }
        uint8_t res = 0;
        bool carry = false;
        int x = (sr & SR_X) ? 1 : 0;
        if (is_or) bcd_sub(dst, src, x, res, carry);
        else bcd_add(dst, src, x, res, carry);
        if (carry) sr |= SR_C | SR_X;
        else sr &= ~(SR_C | SR_X);
        if (res) sr &= ~SR_Z;
        if (res & 0x80) sr |= SR_N;
        else sr &= ~SR_N;
        if (!mem) set_dn(reg, 1, res);
        else write8(ad, res);
        cycles += 2;  // ABCD/SBCD reg = 6 (4+2), mem = 18 (4+4+4+4+2)
        return;
      }
      if (!is_or && to_ea && mode == 0 && opmode == 5) {  // EXG Dx,Dy
        uint32_t t = d[reg]; d[reg] = d[ereg]; d[ereg] = t;
        cycles += 2;  // 6 cycles
        return;
      }
      if (!is_or && to_ea && mode == 1 && opmode == 5) {  // EXG Ax,Ay
        uint32_t t = a[reg]; a[reg] = a[ereg]; a[ereg] = t;
        if (reg == 7 || ereg == 7) sync_sp_from_a7();
        cycles += 2;  // 6 cycles
        return;
      }
      if (!is_or && mode == 1 && opmode == 6) {  // EXG Dx,Ay
        uint32_t t = d[reg]; d[reg] = a[ereg]; a[ereg] = t;
        if (ereg == 7) sync_sp_from_a7();
        cycles += 2;  // 6 cycles
        return;
      }
      if (to_ea) {
        if (mode == 0 || mode == 1 || (mode == 7 && ereg >= 2)) illegal(op_pc_ + 2);
        uint32_t srcv = dn(reg, size);
        uint32_t dst = read_ea(mode, ereg, size, true);
        uint32_t res = is_or ? (dst | srcv) : (dst & srcv);
        set_logic(res, size);
        write_ea(mode, ereg, size, res);
        return;  // 8+ea (.B/.W), 12+ea (.L)
      }
      if (mode == 1) illegal(op_pc_ + 2);
      uint32_t srcv = read_ea(mode, ereg, size);
      uint32_t dst = dn(reg, size);
      uint32_t res = is_or ? (dst | srcv) : (dst & srcv);
      set_dn(reg, size, res);
      set_logic(res, size);
      if (size == 4) {
        cycles += (mode == 0 || (mode == 7 && ereg == 4)) ? 4 : 2;
      }
      return;
    }

    case 0x9:
    case 0xD:
      addsub_group(op, (op & 0xF000) == 0x9000);
      return;

    case 0xB: {
      int reg = (op >> 9) & 7;
      int opmode = (op >> 6) & 7;
      int mode = (op >> 3) & 7;
      int ereg = op & 7;
      if (opmode == 3 || opmode == 7) {  // CMPA
        int size = (opmode == 3) ? 2 : 4;
        uint32_t src = read_ea(mode, ereg, size);
        if (size == 2) src = sext(src, 2);
        compare(a[reg], src, 4);
        cycles += 2;  // CMPA = 6 + ea
        return;
      }
      int size = size_from_opmode(opmode & 3);
      if (opmode >= 4 && mode == 1) {  // CMPM (Ay)+, (Ax)+
        uint32_t asrc = a[ereg];
        a[ereg] = asrc + static_cast<uint32_t>(ea_delta(ereg, size));
        if (ereg == 7) sync_sp_from_a7();
        uint32_t adst = a[reg];
        a[reg] = adst + static_cast<uint32_t>(ea_delta(reg, size));
        if (reg == 7) sync_sp_from_a7();
        uint32_t src = (size == 1) ? read8(asrc) : (size == 2 ? read16(asrc) : read32(asrc));
        uint32_t dst = (size == 1) ? read8(adst) : (size == 2 ? read16(adst) : read32(adst));
        compare(dst, src, size);
        return;  // 4+4+4 = 12 (.B/.W), 4+8+8 = 20 (.L)
      }
      if (opmode >= 4) {  // EOR Dn, <ea>
        if (mode == 1 || (mode == 7 && ereg >= 2)) illegal(op_pc_ + 2);
        uint32_t srcv = dn(reg, size);
        uint32_t dst = read_ea(mode, ereg, size, true);
        uint32_t res = dst ^ srcv;
        set_logic(res, size);
        write_ea(mode, ereg, size, res);
        if (mode == 0 && size == 4) cycles += 4;  // EOR.L Dn, Dm = 8 (4+4)
        return;
      }
      // CMP <ea>, Dn
      if (mode == 1 && size == 1) illegal(op_pc_ + 2);
      uint32_t src = read_ea(mode, ereg, size);
      compare(dn(reg, size), src, size);
      if (size == 4) cycles += 2;  // CMP.L = 6 + ea
      return;
    }

    case 0xE: {
      int mode = (op >> 3) & 7;
      int reg = op & 7;
      if (((op >> 6) & 3) == 3) {
        if (op & 0x0800) {
          if (!cached_cpu_030_) illegal(op_pc_ + 2);
          exec_bitfield(op);
          return;
        }
        // Memory shift, one bit, word
        if (mode == 0 || mode == 1 || (mode == 7 && reg >= 2)) illegal(op_pc_ + 2);
        int kind = (op >> 9) & 3;
        int dir = (op >> 8) & 1;
        uint32_t v = read_ea(mode, reg, 2, true);
        do_shift(kind, dir, 2, v, 1);
        write_ea(mode, reg, 2, v);
        return;  // 4(op) + 4(read16) + 4(write16) + ea_ext = exact 8+ea!
      }
      int countreg = (op >> 9) & 7;
      int dir = (op >> 8) & 1;
      int size = size_from_opmode((op >> 6) & 3);
      bool count_in_reg = (op & 0x0020) != 0;
      int kind = (op >> 3) & 3;
      int count = count_in_reg ? static_cast<int>(d[countreg] & 63u) : countreg;
      if (!count_in_reg && count == 0) count = 8;
      uint32_t v = dn(reg, size);
      do_shift(kind, dir, size, v, count);
      set_dn(reg, size, v);
      if (cached_cpu_030_) {
        cycles += 2;  // 68EC030 hardware barrel shifter
      } else {
        cycles += ((size == 4) ? 4 : 2) + 2 * count;  // M68000UM Table 8-7: 6+2n (.B/.W), 8+2n (.L)
      }
      return;
    }

    case 0xA: {
      if (((op_pc_ & 0xFFFF0000u) == 0x00F00000u || (op_pc_ & 0xFFFF0000u) == 0x00F70000u) &&
          bus_.handle_uae_trap(op, op_pc_, d, a, sr)) {
        sync_sp_from_a7();
        cycles += 4;
        return;
      }
      illegal(op_pc_ + 2);
      return;
    }

    case 0xF: {
      int cpid = (op >> 9) & 7;
      if (cpid == 0) {
        exec_mmu(op);
      } else if (cpid == 2 && cached_cpu_040_plus_) {
        if ((sr & SR_S) == 0) privilege();
        if ((op & 0xFF00u) == 0xF400u) {
          // 68040/68060/68080 CINV / CPUSH cache maintenance
          if (jit_ && (op & 0x0080u) != 0) {  // the instruction cache
            const int scope = (op >> 3) & 3;
            if (scope == 1) jit_->code_may_have_changed(a[op & 7] & ~0xFu, 16);
            else if (scope == 2) jit_->code_may_have_changed(a[op & 7] & ~0xFFFu, (mmu_tc & 0x4000u) ? 8192 : 4096);
            else jit_->code_may_have_changed();
          }
          cycles += 4;
        } else if ((op & 0xFFE0u) == 0xF500u) {
          // 68040/68060/68080 PFLUSH / PFLUSHA / PFLUSHN / PFLUSHAN
          if ((op & 0x0010u) != 0) mmu_flush_atc();
          else mmu_flush_addr(a[op & 7]);
          cycles += 4;
        } else if ((op & 0xFFD8u) == 0xF548u && bus_.cpu_mmu()) {
          // 68040 PTESTR (An) / PTESTW (An). 68060 dropped PTEST; emulate it so
          // Kickstart 3.1 and 68040 software keep running without a trap.
          uint32_t vaddr = a[op & 7];
          bool test_write = (op & 0x0020u) == 0;
          try {
            uint32_t paddr = mmu_active() ? mmu_translate(vaddr, test_write, false) : vaddr;
            mmu_mmusr = static_cast<uint16_t>((paddr & 0xF000u) | 0x0009u | (test_write ? 0x0010u : 0u));
          } catch (const BusFault&) {
            handling_fault_ = false;
            mmu_mmusr = test_write ? 0x0005u : 0x0000u;
          }
          cycles += 6;
        } else if ((op & 0xFFB8u) == 0xF588u && cached_cpu_060_plus_ && bus_.cpu_mmu()) {
          // 68060 / 68080 PLPAR (An) / PLPAW (An)
          int r = op & 7;
          bool wr = (op & 0x0040u) == 0;
          a[r] = mmu_active() ? mmu_translate(a[r], wr, false) : a[r];
          if (r == 7) sync_sp_from_a7();
          cycles += 6;
        } else {
          illegal(op_pc_ + 2);
        }
      } else if (cpid == 3 && cached_cpu_040_plus_) {
        // 68040/68060/68080 MOVE16 (16-byte aligned burst transfer)
        int r_src = op & 7;
        uint32_t src_addr = a[r_src] & ~0xFu;
        uint32_t dst_addr = 0;
        uint16_t ext = fetch();
        if ((op & 0x0038) == 0x0020) {
          int r_dst = (ext >> 12) & 7;
          dst_addr = a[r_dst] & ~0xFu;
          a[r_src] += 16;
          a[r_dst] += 16;
        } else {
          uint32_t hi = fetch();
          uint32_t lo = fetch();
          dst_addr = ((hi << 16) | lo) & ~0xFu;
          if ((op & 0x0018) == 0x0000) a[r_src] += 16;
        }
        sync_sp_from_a7();
        for (uint32_t off = 0; off < 16; off += 4) write32(dst_addr + off, read32(src_addr + off));
        cycles += 8;
      } else if (cpid == 4 && op == 0xF800u && cached_cpu_060_plus_) {
        // 68060 / 68080 LPSTOP #<imm> ($F800 $01C0 <imm16>)
        uint16_t ext = fetch();
        if (ext != 0x01C0u) illegal(op_pc_ + 2);
        uint16_t neu = fetch();
        if ((sr & SR_S) == 0 || (neu & SR_S) == 0) privilege();
        write_sr(neu);
        stopped = true;
        cycles += 8;
      } else if (cpid == 7 && cached_cpu_080_) {
        // Apollo 68080 (Viper) AMMX 64-bit SIMD instructions ($FE00..$FEFF)
        exec_ammx(op);
      } else {
        exec_fpu(op);
      }
      return;
    }

    default:
      illegal(op_pc_ + 2);
      return;
  }
}

uint64_t M68k::ammx_reg(int idx) const {
  idx &= 31;
  if (idx < 8) {
    return (static_cast<uint64_t>(d[idx & 6]) << 32) | d[(idx & 6) | 1];
  }
  return e_reg[idx - 8];
}

void M68k::set_ammx_reg(int idx, uint64_t val) {
  idx &= 31;
  if (idx < 8) {
    d[idx & 6] = static_cast<uint32_t>(val >> 32);
    d[(idx & 6) | 1] = static_cast<uint32_t>(val);
  } else {
    e_reg[idx - 8] = val;
  }
}

void M68k::exec_ammx(uint16_t op) {
  // Apollo Core 68080 (Viper) 64-bit AMMX SIMD vector instructions ($FE00..$FEFF)
  uint16_t ext = fetch();
  int mode = (op >> 3) & 7;
  int reg = op & 7;
  int reg_b = ((ext >> 12) & 7) | ((op & 0x0080u) ? 8 : 0) | ((rex_prefix_ & 0x0004u) ? 16 : 0);
  int reg_d = ((ext >> 8) & 7)  | ((op & 0x0040u) ? 8 : 0) | ((rex_prefix_ & 0x0001u) ? 16 : 0);
  int ammx_op = ext & 0x3Fu;

  auto read_src64 = [&]() -> uint64_t {
    if (mode == 0) {
      int r_a = reg | ((rex_prefix_ & 0x0002u) ? 8 : 0);
      return ammx_reg(r_a);
    }
    uint32_t addr = ea_compute(mode, reg, 4, false);
    uint64_t hi = read32(addr);
    uint64_t lo = read32(addr + 4);
    return (hi << 32) | lo;
  };

  if (ammx_op == 0x01) {  // LOAD <ea>, Ed
    set_ammx_reg(reg_d, read_src64());
    cycles += 2;
    return;
  }
  if (ammx_op == 0x03) {  // STORE Eb, <ea>
    uint64_t val = ammx_reg(reg_b);
    if (mode == 0) {
      set_ammx_reg(reg, val);
    } else {
      uint32_t addr = ea_compute(mode, reg, 4, true);
      write32(addr, static_cast<uint32_t>(val >> 32));
      write32(addr + 4, static_cast<uint32_t>(val));
    }
    cycles += 2;
    return;
  }

  uint64_t src_a = read_src64();
  uint64_t src_b = ammx_reg(reg_b);
  uint64_t res = 0;

  switch (ammx_op) {
    case 0x08: res = src_a & src_b; break;         // PAND
    case 0x09: res = src_a | src_b; break;         // POR
    case 0x0A: res = src_a ^ src_b; break;         // PEOR
    case 0x0C: {                                   // PAVG (8x unsigned byte average)
      for (int i = 0; i < 8; ++i) {
        int sh = i * 8;
        uint32_t a8 = (src_a >> sh) & 0xFFu;
        uint32_t b8 = (src_b >> sh) & 0xFFu;
        uint64_t avg = (a8 + b8 + 1u) >> 1;
        res |= (avg << sh);
      }
      break;
    }
    case 0x10: {                                   // PADDB (8x 8-bit SIMD byte add)
      for (int i = 0; i < 8; ++i) {
        int sh = i * 8;
        uint64_t s8 = (((src_a >> sh) & 0xFFu) + ((src_b >> sh) & 0xFFu)) & 0xFFu;
        res |= (s8 << sh);
      }
      break;
    }
    case 0x11: {                                   // PADDW (4x 16-bit SIMD word add)
      for (int i = 0; i < 4; ++i) {
        int sh = i * 16;
        uint64_t s16 = (((src_a >> sh) & 0xFFFFu) + ((src_b >> sh) & 0xFFFFu)) & 0xFFFFu;
        res |= (s16 << sh);
      }
      break;
    }
    case 0x12: {                                   // PSUBB (8x 8-bit SIMD byte subtract)
      for (int i = 0; i < 8; ++i) {
        int sh = i * 8;
        uint64_t d8 = (((src_b >> sh) & 0xFFu) - ((src_a >> sh) & 0xFFu)) & 0xFFu;
        res |= (d8 << sh);
      }
      break;
    }
    case 0x13: {                                   // PSUBW (4x 16-bit SIMD word subtract)
      for (int i = 0; i < 4; ++i) {
        int sh = i * 16;
        uint64_t d16 = (((src_b >> sh) & 0xFFFFu) - ((src_a >> sh) & 0xFFFFu)) & 0xFFFFu;
        res |= (d16 << sh);
      }
      break;
    }
    case 0x18: {                                   // PMUL88 (4x 16-bit multiply low8 * low8)
      for (int i = 0; i < 4; ++i) {
        int sh = i * 16;
        int16_t a16 = static_cast<int16_t>((src_a >> sh) & 0xFFFFu);
        int16_t b16 = static_cast<int16_t>((src_b >> sh) & 0xFFFFu);
        uint16_t p16 = static_cast<uint16_t>((static_cast<int32_t>(a16) * static_cast<int32_t>(b16)) >> 8);
        res |= (static_cast<uint64_t>(p16) << sh);
      }
      break;
    }
    default:
      res = src_a;
      break;
  }

  set_ammx_reg(reg_d, res);
  cycles += 2;
}

}  // namespace a500
