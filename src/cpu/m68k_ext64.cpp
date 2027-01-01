// The 68060-64: 64-bit instructions for the 68060, behind $4E7C and $4E7D, which are illegal
// on every 68k. Encoding and rules are in docs/M68060-64.md. Anything that is not defined
// there is an illegal instruction, so software can find out what exists, and nothing takes
// effect before the whole instruction has been checked.
#include "a500/bus.hpp"
#include "a500/m68k.hpp"

#include <algorithm>
#include <bit>
#include <cstring>

namespace a500 {
namespace {

constexpr uint64_t kTop = uint64_t{1} << 63;
constexpr uint64_t k4GB = uint64_t{1} << 32;
constexpr uint64_t kFeatures = 0x0000FE03;  // version 3 (bits 0-7); bit 8+n: page n exists
constexpr uint32_t kCopyPiece = 512;        // quadwords between two looks at the interrupts
constexpr size_t kMaxSaved = 4096;

uint64_t mulhu(uint64_t a, uint64_t b) {
  const uint64_t al = a & 0xFFFFFFFFu, ah = a >> 32, bl = b & 0xFFFFFFFFu, bh = b >> 32;
  const uint64_t mid = ah * bl + ((al * bl) >> 32);
  const uint64_t mid2 = al * bh + (mid & 0xFFFFFFFFu);
  return ah * bh + (mid >> 32) + (mid2 >> 32);
}

uint64_t sign_extend(uint64_t v, uint32_t bytes) {
  const int shift = 64 - 8 * static_cast<int>(bytes);
  return static_cast<uint64_t>(static_cast<int64_t>(v << shift) >> shift);
}

uint64_t load_be(const uint8_t* p, uint32_t size) {
  uint64_t v = 0;
  for (uint32_t i = 0; i < size; ++i) v = (v << 8) | p[i];
  return v;
}

void store_be(uint8_t* p, uint32_t size, uint64_t v) {
  for (uint32_t i = size; i-- > 0; v >>= 8) p[i] = static_cast<uint8_t>(v);
}

}  // namespace

bool M68k::ext64_present() const { return bus_.cpu_64bit() && bus_.cpu_model() == Bus::CpuModel::M68060; }

void M68k::illegal_64() {
  group2(4, op_pc_);
  throw BusFault();
}

void M68k::set_nz_64(uint64_t v) {
  sr &= ~(SR_N | SR_Z | SR_V | SR_C);
  if (v == 0) sr |= SR_Z;
  if (v & kTop) sr |= SR_N;
}

// The address of a quadword operand. Immediates are not addresses: see source_64.
uint32_t M68k::ea_64(int mode, int reg, bool writing) {
  if (mode <= 1 || (mode == 7 && reg >= (writing ? 2 : 4))) illegal_64();
  if (mode != 3 && mode != 4) return ea_compute(mode, reg, 4, writing);
  if (mode == 4) a[reg] -= 8;
  const uint32_t addr = a[reg];
  if (mode == 3) a[reg] += 8;
  if (reg == 7) sync_sp_from_a7();
  return addr;
}

uint64_t M68k::source_64(int mode, int reg) {
  if (mode == 0) return d64(reg);
  if (mode == 7 && reg == 4) {
    const uint64_t hi = read_imm(4);
    return (hi << 32) | read_imm(4);
  }
  const uint32_t addr = ea_64(mode, reg, false);
  const uint64_t hi = read32(addr);
  return (hi << 32) | read32(addr + 4);
}

// RAM above 4 GB, or null for an address below it, which goes through the MMU as usual.
// Anything else is an access error, like an address without memory on a real 68060.
uint8_t* M68k::memory_64(uint64_t addr, uint64_t bytes, bool write) {
  if (uint8_t* p = bus_.fast64_ptr(addr, bytes)) return p;
  if (addr < k4GB && bytes <= k4GB - addr) return nullptr;
  fault_64(addr, write, 0x20);
}

uint64_t M68k::load_64(uint64_t addr, uint32_t size) {
  if (mmu64_on() && addr >= k4GB) return load_translated_64(addr, size);
  if (const uint8_t* p = memory_64(addr, size, false)) {
    cycles += 4;
    return load_be(p, size);
  }
  const uint32_t at = static_cast<uint32_t>(addr);
  if (size == 1) return read8(at);
  if (size == 2) return read16(at);
  if (size == 4) return read32(at);
  const uint64_t hi = read32(at);
  return (hi << 32) | read32(at + 4);
}

void M68k::store_64(uint64_t addr, uint32_t size, uint64_t v) {
  if (mmu64_on() && addr >= k4GB) return store_translated_64(addr, size, v);
  if (uint8_t* p = memory_64(addr, size, true)) {
    cycles += 4;
    store_be(p, size, v);
    return;
  }
  const uint32_t at = static_cast<uint32_t>(addr);
  if (size == 1) {
    write8(at, static_cast<uint8_t>(v));
  } else if (size == 2) {
    write16(at, static_cast<uint16_t>(v));
  } else if (size == 4) {
    write32(at, static_cast<uint32_t>(v));
  } else {
    write32(at, static_cast<uint32_t>(v >> 32));
    write32(at + 4, static_cast<uint32_t>(v));
  }
}

// COPY64 works in pieces, and an interrupt between them finds the instruction unfinished,
// with both pointers moved on and the count as it was. It then goes on after the RTE. With
// the 64-bit MMU on, a piece also ends with a page, and so an access error finds it there too.
void M68k::copy_64(int dn, int reg) {
  const int to = (reg + 1) & 7;
  if (dn == reg || dn == to) illegal_64();
  if (copy_pc_ != op_pc_ || copied_ > d[dn]) copied_ = 0;
  const uint64_t left = d[dn] - copied_;
  uint64_t src = d64(reg), dst = d64(to);
  if (left != 0) {
    const uint8_t* from = nullptr;
    uint8_t* into = nullptr;
    uint32_t n = static_cast<uint32_t>(std::min<uint64_t>(left, kCopyPiece));
    if (mmu64_on()) {
      const bool sup = (sr & SR_S) != 0;
      const auto page = [&](uint64_t addr) { return static_cast<uint32_t>(4096 - (addr & 4095)) / 8; };
      n = std::max(1u, std::min({n, page(src), page(dst)}));
      const bool whole = page(src) != 0 && page(dst) != 0;  // else one quadword across two pages
      if (src >= k4GB && whole) from = bus_.fast64_ptr(translate_64(src, false, sup), uint64_t{n} * 8);
      if (dst >= k4GB && whole) into = bus_.fast64_ptr(translate_64(dst, true, sup), uint64_t{n} * 8);
    } else {
      from = memory_64(src, left * 8, false);
      into = memory_64(dst, left * 8, true);
    }
    if (from && into && (from + n * 8 <= into || into + n * 8 <= from)) {
      std::memcpy(into, from, size_t{n} * 8);
      cycles += n * 2;
    } else {
      for (uint32_t i = 0; i < n; ++i) store_64(dst + i * 8, 8, load_64(src + i * 8, 8));
    }
    set_d64(reg, src + uint64_t{n} * 8);
    set_d64(to, dst + uint64_t{n} * 8);
    if (n < left) {
      copied_ += n;
      copy_pc_ = op_pc_;
      pc = op_pc_;
      return;
    }
  }
  copied_ = 0;
  cycles += 4;
}

// (Dn.Q), (Dn.Q)+ and -(Dn.Q), numbered like the modes of address registers.
uint64_t M68k::address_64(int mode, int reg, uint32_t size) {
  if (mode != 2 && mode != 3 && mode != 4) illegal_64();
  return d64(reg) - (mode == 4 ? size : 0);
}

void M68k::exec_64() {
  const uint16_t ext = fetch();
  const int fn = (ext >> 12) & 15;
  const int dn = (ext >> 9) & 7;
  const int page = (ext >> 6) & 7;
  const int mode = (ext >> 3) & 7;
  const int reg = ext & 7;
  const uint64_t dst = d64(dn);
  const auto result = [&](uint64_t v) {
    set_d64(dn, v);
    set_nz_64(v);
    cycles += 2;
  };

  switch (page) {
    case 0:  // the first version's instructions
      switch (fn) {
        case 0x0: result(source_64(mode, reg)); return;        // MOVE.Q <ea>,Dn
        case 0x1: result(dst + source_64(mode, reg)); return;  // ADD.Q
        case 0x2: result(dst - source_64(mode, reg)); return;  // SUB.Q
        case 0x3: result(dst & source_64(mode, reg)); return;  // AND.Q
        case 0x4: result(dst | source_64(mode, reg)); return;  // OR.Q
        case 0x5: result(dst ^ source_64(mode, reg)); return;  // EOR.Q
        case 0x6: {                                            // MOVE.Q Dn,<ea>
          const uint32_t addr = ea_64(mode, reg, true);
          write32(addr, static_cast<uint32_t>(dst >> 32));
          write32(addr + 4, static_cast<uint32_t>(dst));
          cycles += 4;
          return;
        }
        case 0x7: result(dst * source_64(mode, reg)); return;  // MULU.Q
        case 0xA: {                                            // GETMEM64 #mode,Dn
          const uint64_t own = bus_.fast64_private_base();
          const uint64_t info[] = {bus_.fast64_base(), bus_.fast64_size(), own,
                                   own != 0 ? bus_.fast64_base() + bus_.fast64_size() - own : 0, kFeatures};
          if (mode > 4 || reg != 0) illegal_64();
          result(info[mode]);
          return;
        }
        default: break;
      }
      if (mode != 0) illegal_64();
      switch (fn) {
        case 0x8: result(load_64(d64(reg), 8)); return;  // LD64.Q (Ds.Q),Dn
        case 0x9:                                        // ST64.Q Dn,(Ds.Q)
          store_64(d64(reg), 8, dst);
          cycles += 4;
          return;
        case 0xB: copy_64(dn, reg); return;  // COPY64
        case 0xC:                            // PACK64 Ds.L,Dn.H
          d_hi[dn] = d[reg];
          set_nz_64(d64(dn));
          cycles += 2;
          return;
        case 0xD:  // UNPACK64 Dn.H,Ds.L
          d[reg] = d_hi[dn];
          set_nz_64(d[reg]);
          cycles += 2;
          return;
        default: illegal_64();
      }

    case 1: {  // arithmetic with all flags, and division
      if (fn > 0xB) illegal_64();
      if (fn == 0xB && dn != 0) illegal_64();
      const uint64_t src = source_64(mode, reg);
      const uint64_t x = (sr & SR_X) ? 1 : 0;
      switch (fn) {
        case 0x1:    // ADDX.Q
        case 0x3: {  // ADDF.Q
          const uint64_t sum = dst + src + (fn == 1 ? x : 0);
          const bool was_zero = (sr & SR_Z) != 0;
          result(sum);
          if (fn == 1 && !was_zero) sr &= ~SR_Z;  // like ADDX: Z covers the whole long number
          sr &= ~SR_X;
          if (((dst & src) | ((dst | src) & ~sum)) & kTop) sr |= SR_C | SR_X;
          if ((~(dst ^ src) & (dst ^ sum)) & kTop) sr |= SR_V;
          return;
        }
        case 0x0:    // CMP.Q
        case 0x2:    // SUBX.Q
        case 0x4: {  // SUBF.Q
          const uint64_t diff = dst - src - (fn == 2 ? x : 0);
          const bool was_zero = (sr & SR_Z) != 0;
          if (fn == 0) set_nz_64(diff);
          else result(diff);
          if (fn == 2 && !was_zero) sr &= ~SR_Z;
          const bool borrow = (((~dst & src) | ((~dst | src) & diff)) & kTop) != 0;
          if (fn != 0) sr &= ~SR_X;
          if (borrow) sr |= fn == 0 ? SR_C : (SR_C | SR_X);
          if (((dst ^ src) & (dst ^ diff)) & kTop) sr |= SR_V;
          return;
        }
        case 0x5: result(mulhu(dst, src)); return;  // MULHU.Q
        case 0x6:                                   // MULHS.Q
          result(mulhu(dst, src) - ((dst & kTop) ? src : 0) - ((src & kTop) ? dst : 0));
          return;
        case 0xB: set_nz_64(src); return;  // TST.Q
        default: break;
      }
      if (src == 0) {  // the same exception as DIVU and DIVS
        group2(5, pc, 2, op_pc_);
        throw BusFault();
      }
      cycles += 36;
      if (fn == 0x7) return result(dst / src);  // DIVU.Q
      if (fn == 0x9) return result(dst % src);  // REMU.Q
      const auto n = static_cast<int64_t>(dst), by = static_cast<int64_t>(src);
      if (by == -1) {  // the host's division would trap on -2^63 / -1
        if (fn == 0xA) return result(0);
        if (dst == kTop) {  // like DIVS on an overflow: V set and Dn as it was
          sr = static_cast<uint16_t>((sr & ~SR_C) | SR_V);
          return;
        }
        return result(0 - dst);
      }
      result(static_cast<uint64_t>(fn == 0x8 ? n / by : n % by));  // DIVS.Q, REMS.Q
      return;
    }

    case 2:    // shifts, bits and small constants: the last six bits are the number
    case 3: {  // shifts and bits: the number is in a register, modulo 64
      if (page == 3 && (mode != 0 || (fn >= 5 && fn <= 7))) illegal_64();
      if (fn > 0xB) illegal_64();
      const int n = page == 2 ? ext & 63 : static_cast<int>(d[reg] & 63u);
      if (fn >= 8) {  // BTST.Q, BCHG.Q, BCLR.Q, BSET.Q, in the 68000's order
        const uint64_t bit = uint64_t{1} << n;
        sr &= ~SR_Z;
        if (!(dst & bit)) sr |= SR_Z;
        if (fn == 0x9) set_d64(dn, dst ^ bit);
        if (fn == 0xA) set_d64(dn, dst & ~bit);
        if (fn == 0xB) set_d64(dn, dst | bit);
        cycles += 2;
        return;
      }
      if (fn == 0x5) return result(dst + static_cast<uint64_t>(n));  // ADDQ.Q
      if (fn == 0x6) return result(dst - static_cast<uint64_t>(n));  // SUBQ.Q
      if (fn == 0x7) return result(static_cast<uint64_t>(n));        // MOVEQ.Q
      const bool right = fn == 1 || fn == 2 || fn == 4;
      uint64_t v = dst;
      if (fn == 0x0) v = dst << n;                                                  // LSL.Q
      if (fn == 0x1) v = dst >> n;                                                  // LSR.Q
      if (fn == 0x2) v = static_cast<uint64_t>(static_cast<int64_t>(dst) >> n);     // ASR.Q
      if (fn == 0x3) v = std::rotl(dst, n);                                         // ROL.Q
      if (fn == 0x4) v = std::rotr(dst, n);                                         // ROR.Q
      result(v);
      if (n != 0) {
        const bool out = ((right ? dst >> (n - 1) : dst >> (64 - n)) & 1) != 0;
        if (out) sr |= SR_C;
        if (fn <= 2) sr = static_cast<uint16_t>(out ? sr | SR_X : sr & ~SR_X);
      }
      return;
    }

    case 4: {  // one operand, register to register
      if (mode != 0 || fn > 0xB) illegal_64();
      const uint64_t src = d64(reg);
      switch (fn) {
        case 0x0:  // NEG.Q
          result(0 - src);
          sr &= ~SR_X;
          if (src != 0) sr |= SR_C | SR_X;
          if (src == kTop) sr |= SR_V;
          return;
        case 0x1: result(~src); return;                     // NOT.Q
        case 0x2:                                           // ABS.Q
          result((src & kTop) ? 0 - src : src);
          if (src == kTop) sr |= SR_V;
          return;
        case 0x3: result(sign_extend(src, 4)); return;      // EXTS.L
        case 0x4: result(src & 0xFFFFFFFFu); return;        // EXTU.L
        case 0x5: result(sign_extend(src, 2)); return;      // EXTS.W
        case 0x6: result(sign_extend(src, 1)); return;      // EXTS.B
        case 0x7: {                                         // BSWAP.Q
          uint8_t b[8];
          store_be(b, 8, src);
          std::reverse(b, b + 8);
          result(load_be(b, 8));
          return;
        }
        case 0x8: result(static_cast<uint64_t>(std::countl_zero(src))); return;  // CLZ.Q
        case 0x9: result(static_cast<uint64_t>(std::countr_zero(src))); return;  // CTZ.Q
        case 0xA: result(static_cast<uint64_t>(std::popcount(src))); return;     // POPCNT.Q
        default:                                            // EXG.Q
          set_d64(reg, dst);
          set_d64(dn, src);
          cycles += 2;
          return;
      }
    }

    case 5: {  // memory
      if (fn <= 0x6) {  // LD64U.B/.W/.L, LD64S.B/.W/.L, LD64.Q
        const uint32_t size = fn == 6 ? 8 : 1u << (fn % 3);
        const uint64_t addr = address_64(mode, reg, size);
        uint64_t v = load_64(addr, size);
        if (fn >= 3 && fn < 6) v = sign_extend(v, size);
        if (mode != 2) set_d64(reg, mode == 3 ? addr + size : addr);
        result(v);
        return;
      }
      if (fn == 0x7) {  // PROBE64 (Ds.Q),Dn: bytes of RAM above 4 GB from here on
        if (mode != 2) illegal_64();
        const uint64_t addr = d64(reg), base = bus_.fast64_base(), size = bus_.fast64_size();
        result(base != 0 && addr >= base && addr - base < size ? size - (addr - base) : 0);
        return;
      }
      if (fn <= 0xB) {  // ST64.B/.W/.L/.Q
        const uint32_t size = 1u << (fn - 8);
        const uint64_t addr = address_64(mode, reg, size);
        store_64(addr, size, dst);
        if (mode != 2) set_d64(reg, mode == 3 ? addr + size : addr);
        cycles += 2;
        return;
      }
      if (dn != 0) illegal_64();
      if (fn == 0xC && mode == 4) {  // SAVE64 -(An): D0.Q to D7.Q, lowest address first
        const uint32_t addr = a[reg] - 64;
        for (int i = 7; i >= 0; --i) {
          write32(addr + static_cast<uint32_t>(i) * 8 + 4, d[i]);
          write32(addr + static_cast<uint32_t>(i) * 8, d_hi[i]);
        }
        a[reg] = addr;
      } else if (fn == 0xD && mode == 3) {  // REST64 (An)+
        uint64_t v[8];
        for (uint32_t i = 0; i < 8; ++i) {
          const uint64_t hi = read32(a[reg] + i * 8);
          v[i] = (hi << 32) | read32(a[reg] + i * 8 + 4);
        }
        for (int i = 0; i < 8; ++i) set_d64(i, v[i]);
        a[reg] += 64;
      } else {
        illegal_64();
      }
      if (reg == 7) sync_sp_from_a7();
      return;
    }

    case 6:  // MOVcc.Q Ds,Dn: fn is the condition, as in Bcc and Scc
      if (mode != 0) illegal_64();
      if (condition(fn)) set_d64(dn, d64(reg));
      cycles += 2;
      return;

    default: exec_mmu64(ext); return;
  }
}

void M68k::save_ext64(uint32_t sp) {
  const uint64_t key = (uint64_t{(sr & SR_S) != 0} << 32) | sp;
  uint32_t any = copied_;
  for (uint32_t h : d_hi) any |= h;
  if (any == 0) {
    if (!ext64_saved_.empty()) ext64_saved_.erase(key);
    return;
  }
  if (ext64_saved_.size() >= kMaxSaved) {  // left by tasks that were removed: drop the older half
    const uint64_t limit = ext64_serial_ - kMaxSaved / 2;
    std::erase_if(ext64_saved_, [&](const auto& e) { return e.second.serial < limit; });
  }
  Ext64State& s = ext64_saved_[key];
  std::copy(std::begin(d_hi), std::end(d_hi), s.d_hi);
  s.copied = copied_;
  s.copy_pc = copy_pc_;
  s.serial = ++ext64_serial_;
  copied_ = 0;
}

void M68k::restore_ext64() {
  if (!ext64_present()) return;
  const uint64_t key = (uint64_t{(sr & SR_S) != 0} << 32) | a[7];
  const auto it = ext64_saved_.empty() ? ext64_saved_.end() : ext64_saved_.find(key);
  const Ext64State s = it != ext64_saved_.end() ? it->second : Ext64State{};
  if (it != ext64_saved_.end()) ext64_saved_.erase(it);
  std::copy(std::begin(s.d_hi), std::end(s.d_hi), d_hi);
  copied_ = s.copied;
  copy_pc_ = s.copy_pc;
}

void M68k::reset_ext64() {
  std::fill(std::begin(d_hi), std::end(d_hi), 0u);
  ext64_saved_.clear();
  copied_ = 0;
  mmu64_ = Mmu64{};
}

}  // namespace a500
