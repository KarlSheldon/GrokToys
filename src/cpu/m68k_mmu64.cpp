// The MMU of the 68060-64 for addresses above 4 GB: page 7 of its instructions.
// Registers, tables and instructions are described in docs/M68060-64.md.
#include "a500/bus.hpp"
#include "a500/m68k.hpp"

namespace a500 {
namespace {

constexpr uint64_t k4GB = uint64_t{1} << 32;
constexpr uint64_t kPageMask = 0xFFF;
constexpr uint64_t kAddressMask = 0x0000FFFFFFFFF000;  // of a descriptor

constexpr uint64_t kEnable = 0x8000;    // TC64, TT64

// Descriptors, where possible with the bits of the 68040 and 68060
constexpr uint64_t kValid = 0x01;
constexpr uint64_t kLarge = 0x02;       // on level 2 or 3: a page of 1 GB or 2 MB
constexpr uint64_t kWriteProtect = 0x04;
constexpr uint64_t kUsed = 0x08;
constexpr uint64_t kModified = 0x10;
constexpr uint64_t kSupervisor = 0x80;

// MMUSR64
constexpr uint64_t kResident = 0x001;
constexpr uint64_t kTransparent = 0x002;
constexpr uint64_t kNoMemory = 0x020;
constexpr uint64_t kWrite = 0x100;
constexpr int kLevelShift = 9;

}  // namespace

void M68k::fault_64(uint64_t addr, bool write, uint64_t status) {
  mmu64_.fault_address = addr;
  mmu64_.mmusr = (status & ~kResident) | (write ? kWrite : 0);
  bus_error(static_cast<uint32_t>(addr), write, false);
  throw BusFault();
}

bool M68k::physical_ram_64(uint64_t addr, uint32_t size) const {
  return addr + size <= k4GB ? addr < k4GB : bus_.fast64_ptr(addr, size) != nullptr;
}

uint64_t M68k::physical_load_64(uint64_t addr, uint32_t size) {
  uint64_t v = 0;
  if (const uint8_t* p = bus_.fast64_ptr(addr, size)) {
    for (uint32_t i = 0; i < size; ++i) v = (v << 8) | p[i];
    return v;
  }
  const auto at = static_cast<uint32_t>(addr);
  if ((size | at) & 1) {
    for (uint32_t i = 0; i < size; ++i) v = (v << 8) | bus_.read8(at + i);
  } else {
    for (uint32_t i = 0; i < size; i += 2) v = (v << 16) | bus_.read16(at + i);
  }
  return v;
}

void M68k::physical_store_64(uint64_t addr, uint32_t size, uint64_t v) {
  if (uint8_t* p = bus_.fast64_ptr(addr, size)) {
    for (uint32_t i = size; i-- > 0; v >>= 8) p[i] = static_cast<uint8_t>(v);
    return;
  }
  const auto at = static_cast<uint32_t>(addr);
  if ((size | at) & 1) {
    for (uint32_t i = 0; i < size; ++i) bus_.write8(at + i, static_cast<uint8_t>(v >> (8 * (size - 1 - i))));
  } else {
    for (uint32_t i = 0; i < size; i += 2) bus_.write16(at + i, static_cast<uint16_t>(v >> (8 * (size - 2 - i))));
  }
}

// What the tables say about an address above 4 GB: the physical page and the bits of MMUSR64.
// "mark" sets U and M as an access would.
uint64_t M68k::walk_64(uint64_t addr, bool write, bool sup, bool mark) {
  const auto done = [&](uint64_t physical, uint64_t bits) {
    if (!physical_ram_64(physical & ~kPageMask, 1)) return (physical & ~kPageMask) | bits | kNoMemory;
    const bool refused = (write && (bits & kWriteProtect)) || (!sup && (bits & kSupervisor));
    return (physical & ~kPageMask) | bits | (refused ? 0 : kResident);
  };
  if (!mmu64_on()) return done(addr, kTransparent);
  for (const uint64_t tt : mmu64_.tt) {
    if (!(tt & kEnable) || (!(tt & 0x4000) && ((tt & 0x2000) != 0) != sup)) continue;
    const int bits = static_cast<int>((tt >> 16) & 63);
    if ((addr ^ tt) >> (bits < 24 ? 24 : bits)) continue;
    return done(addr, kTransparent | (tt & kWriteProtect));
  }
  if (addr >> 48) return uint64_t{5} << kLevelShift;

  uint64_t at[4], desc[4], bits = 0;
  uint64_t table = (sup ? mmu64_.srp : mmu64_.urp) & kAddressMask;
  int level = 0;
  uint64_t offset = 0;
  for (;; ++level) {
    const int shift = 39 - 9 * level;
    at[level] = table + ((addr >> shift) & 511) * 8;
    const uint64_t here = static_cast<uint64_t>(level + 1) << kLevelShift;
    if (!physical_ram_64(at[level], 8)) return here | kNoMemory;
    const uint64_t d = desc[level] = physical_load_64(at[level], 8);
    if (!(d & kValid) || (d >> 48)) return here;
    bits |= d & (kWriteProtect | kSupervisor);
    table = d & kAddressMask;
    offset = (uint64_t{1} << shift) - 1;
    if (level == 3 || (level != 0 && (d & kLarge))) break;
  }
  const uint64_t result = done((table & ~offset) | (addr & offset), bits);
  if (mark && (result & kResident)) {
    for (int i = 0; i <= level; ++i) {
      const uint64_t want = desc[i] | kUsed | (i == level && write ? kModified : 0);
      if (want != desc[i]) physical_store_64(at[i], 8, want);
      desc[i] = want;
    }
  }
  return result | (desc[level] & kModified);
}

// The physical address of one byte above 4 GB, or an access error.
uint64_t M68k::translate_64(uint64_t addr, bool write, bool sup) {
  const uint64_t tag = (addr >> 12) | (uint64_t{sup} << 63);
  Mmu64::Entry& e = mmu64_.atc[(addr >> 12) & 63];
  if (!e.valid || e.tag != tag || (write && !e.writable)) {
    const uint64_t r = walk_64(addr, write, sup, true);
    if (!(r & kResident)) fault_64(addr, write, r);
    e = {tag, r & kAddressMask, true, write};  // a first write goes through the tables again, to set M
    cycles += 16;
  }
  return e.physical | (addr & kPageMask);
}

// Both pages are looked up before anything is read or written, so a fault leaves no half of it.
uint64_t M68k::load_translated_64(uint64_t addr, uint32_t size) {
  const bool sup = (sr & SR_S) != 0;
  const auto first = static_cast<uint32_t>(4096 - (addr & kPageMask));
  const uint64_t p = translate_64(addr, false, sup);
  cycles += 4;
  if (size <= first) return physical_load_64(p, size);
  const uint64_t q = translate_64(addr + first, false, sup);
  const uint64_t hi = physical_load_64(p, first);
  return (hi << (8 * (size - first))) | physical_load_64(q, size - first);
}

void M68k::store_translated_64(uint64_t addr, uint32_t size, uint64_t v) {
  const bool sup = (sr & SR_S) != 0;
  const auto first = static_cast<uint32_t>(4096 - (addr & kPageMask));
  const uint64_t p = translate_64(addr, true, sup);
  cycles += 4;
  if (size <= first) return physical_store_64(p, size, v);
  const uint64_t q = translate_64(addr + first, true, sup);
  physical_store_64(p, first, v >> (8 * (size - first)));
  physical_store_64(q, size - first, v);
}

void M68k::exec_mmu64(uint16_t ext) {
  const int fn = (ext >> 12) & 15, dn = (ext >> 9) & 7, mode = (ext >> 3) & 7, reg = ext & 7;
  uint64_t* const control[] = {&mmu64_.tc, &mmu64_.urp, &mmu64_.srp, &mmu64_.tt[0], &mmu64_.tt[1], &mmu64_.mmusr, &mmu64_.fault_address};
  const bool movec = fn <= 1, flush = fn == 2;
  const bool defined = movec ? (ext & 63) < 7 : flush ? dn == 0 && (mode == 2 || (mode == 0 && reg == 0)) : fn <= 8 && mode == 2;
  if (!defined) illegal_64();
  if (!(sr & SR_S)) privilege();

  const uint64_t addr = d64(reg);
  const auto result = [&](uint64_t v) {
    set_d64(dn, v);
    set_nz_64(v);
  };
  cycles += 8;
  switch (fn) {
    case 0x0: set_d64(dn, *control[ext & 63]); return;  // MOVEC.Q Rc,Dn
    case 0x1:                                           // MOVEC.Q Dn,Rc
      *control[ext & 63] = d64(dn);
      mmu64_flush();
      return;
    case 0x2: mmu64_flush(); return;  // PFLUSH64 (Ds.Q), PFLUSHA64
    case 0x3:                         // PTESTR64 (Ds.Q),Dn
    case 0x4:                         // PTESTW64
      mmu64_.mmusr = addr < k4GB ? 0 : walk_64(addr, fn == 4, (dfc & 4) != 0, false) | (fn == 4 ? kWrite : 0);
      result(mmu64_.mmusr);
      return;
    case 0x5:    // PLPAR64 (Ds.Q),Dn
    case 0x6: {  // PLPAW64
      if (addr < k4GB) fault_64(addr, fn == 6, 0);
      result(translate_64(addr, fn == 6, (dfc & 4) != 0));
      return;
    }
    case 0x7:  // LDPHYS.Q (Ds.Q),Dn
      if (!physical_ram_64(addr, 8)) fault_64(addr, false, kNoMemory);
      result(physical_load_64(addr, 8));
      return;
    default:  // STPHYS.Q Dn,(Ds.Q)
      if (!physical_ram_64(addr, 8)) fault_64(addr, true, kNoMemory);
      physical_store_64(addr, 8, d64(dn));
      return;
  }
}

void M68k::mmu64_flush() {
  for (auto& e : mmu64_.atc) e.valid = false;
}

}  // namespace a500
