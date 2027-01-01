#pragma once

#include <cstdint>

namespace a500 {

// Abstract 68000 data bus. Word and long accesses are assembled by the CPU,
// which raises an address error on an odd word or long address.
class Bus {
 public:
  virtual ~Bus() = default;
  virtual uint8_t read8(uint32_t addr) = 0;
  virtual void write8(uint32_t addr, uint8_t value) = 0;
  virtual uint16_t read16(uint32_t addr) {
    return static_cast<uint16_t>((static_cast<uint16_t>(read8(addr)) << 8) | read8(addr + 1));
  }
  virtual void write16(uint32_t addr, uint16_t value) {
    write8(addr, static_cast<uint8_t>(value >> 8));
    write8(addr + 1, static_cast<uint8_t>(value));
  }
  enum class CpuModel {
    M68000,
    M68EC000,
    M68010,
    M68EC020,
    M68020,
    M68EC030,
    M68030,
    M68EC040,
    M68LC040,
    M68040,
    M68EC060,
    M68LC060,
    M68060,
    M68080  // Apollo Core 68080 (Vampire / Viper)
  };

  enum class FpuModel {
    None,
    M68881,         // Motorola MC68881 external FPU (28-byte idle FSAVE $1F180000)
    M68882,         // Motorola MC68882 enhanced external FPU (60-byte idle FSAVE $1F380000)
    Internal68040,  // On-chip MC68040 FPU (4-byte idle FSAVE $41000000)
    Internal68060,  // On-chip MC68060 FPU
    Internal68080   // On-chip Apollo 68080 (Viper) IEEE 64-bit / AMMX FPU
  };

  enum class MmuModel {
    None,
    M68451,         // Motorola MC68451 32-segment MMU (68000 / 68010)
    M68851,         // Motorola MC68851 / 68551 PMMU coprocessor (68020)
    M68461,         // Motorola MC68461 Memory Management Controller (68010 / 68020)
    EC030_ACU,      // MC68EC030 Access Control Unit (AC0 / AC1 / ACUSR)
    Internal68030,  // On-chip MC68030 PMMU (CRP / SRP / TC / TT0 / TT1 / MMUSR)
    EC040_ACU,      // MC68EC040 Access Control Unit (IACR0-1 / DACR0-1)
    Internal68040,  // On-chip MC68040 / MC68LC040 Paged MMU
    EC060_ACU,      // MC68EC060 Access Control Unit (IACR0-1 / DACR0-1)
    Internal68060,  // On-chip MC68060 / MC68LC060 Paged MMU
    Internal68080   // On-chip Apollo 68080 (Viper) MMU
  };

  // Interrupt priority level currently asserted, 0..7. Level 7 is non-maskable.
  virtual int interrupt_level() const { return 0; }
  // Optional host trap handler (used by WinUAE RTG / uaegfx.card at $00F00000..$00F0FFFF).
  virtual bool handle_uae_trap(uint16_t /*op*/, uint32_t /*pc*/, uint32_t* /*d*/, uint32_t* /*a*/,
                               uint16_t& /*sr*/) {
    return false;
  }
  // CPU / FPU / MMU model selection.
  virtual CpuModel cpu_model() const { return CpuModel::M68000; }
  virtual bool cpu_010_plus() const {
    const auto m = cpu_model();
    return m != CpuModel::M68000 && m != CpuModel::M68EC000;
  }
  virtual bool cpu_030() const {
    const auto m = cpu_model();
    return m != CpuModel::M68000 && m != CpuModel::M68EC000 && m != CpuModel::M68010;
  }
  virtual bool cpu_040_plus() const {
    const auto m = cpu_model();
    return m == CpuModel::M68EC040 || m == CpuModel::M68LC040 || m == CpuModel::M68040 ||
           m == CpuModel::M68EC060 || m == CpuModel::M68LC060 || m == CpuModel::M68060 ||
           m == CpuModel::M68080;
  }
  virtual bool cpu_060_plus() const {
    const auto m = cpu_model();
    return m == CpuModel::M68EC060 || m == CpuModel::M68LC060 || m == CpuModel::M68060 ||
           m == CpuModel::M68080;
  }
  virtual bool cpu_080() const { return cpu_model() == CpuModel::M68080; }
  virtual bool cpu_64bit() const { return false; }
  virtual bool cpu_24bit_bus() const {
    const auto m = cpu_model();
    return m == CpuModel::M68000 || m == CpuModel::M68EC000 || m == CpuModel::M68010 ||
           m == CpuModel::M68EC020;
  }
  virtual MmuModel mmu_model() const {
    switch (cpu_model()) {
      case CpuModel::M68EC030: return MmuModel::EC030_ACU;
      case CpuModel::M68030:   return MmuModel::Internal68030;
      case CpuModel::M68EC040: return MmuModel::EC040_ACU;
      case CpuModel::M68LC040:
      case CpuModel::M68040:   return MmuModel::Internal68040;
      case CpuModel::M68EC060: return MmuModel::EC060_ACU;
      case CpuModel::M68LC060:
      case CpuModel::M68060:   return MmuModel::Internal68060;
      case CpuModel::M68080:   return MmuModel::Internal68080;
      default:                 return MmuModel::None;
    }
  }
  virtual bool cpu_mmu() const {
    const auto mm = mmu_model();
    return mm == MmuModel::M68451 || mm == MmuModel::M68851 || mm == MmuModel::M68461 ||
           mm == MmuModel::Internal68030 || mm == MmuModel::Internal68040 ||
           mm == MmuModel::Internal68060 || mm == MmuModel::Internal68080;
  }
  virtual bool fpu_present() const {
    const auto m = cpu_model();
    return m == CpuModel::M68040 || m == CpuModel::M68060 || m == CpuModel::M68080;
  }
  virtual FpuModel fpu_model() const {
    if (!fpu_present()) return FpuModel::None;
    switch (cpu_model()) {
      case CpuModel::M68040: return FpuModel::Internal68040;
      case CpuModel::M68060: return FpuModel::Internal68060;
      case CpuModel::M68080: return FpuModel::Internal68080;
      default:               return FpuModel::M68882;
    }
  }
  virtual void reset_peripherals() {}

  // 68060-64 extended 64-bit memory & data-path bus (4 GB+ CPU Fast RAM at 0x00000001_00000000).
  virtual uint64_t fast64_base() const { return 0; }
  virtual uint64_t fast64_size() const { return 0; }
  virtual uint64_t read64_ext(uint64_t addr) {
    if (addr <= 0xFFFFFFF8ull) {
      const uint32_t a = static_cast<uint32_t>(addr);
      const uint32_t hi = (static_cast<uint32_t>(read16(a)) << 16) | read16(a + 2);
      const uint32_t lo = (static_cast<uint32_t>(read16(a + 4)) << 16) | read16(a + 6);
      return (static_cast<uint64_t>(hi) << 32) | lo;
    }
    return 0;
  }
  virtual void write64_ext(uint64_t addr, uint64_t value) {
    if (addr <= 0xFFFFFFF8ull) {
      const uint32_t a = static_cast<uint32_t>(addr);
      write16(a, static_cast<uint16_t>(value >> 48));
      write16(a + 2, static_cast<uint16_t>(value >> 32));
      write16(a + 4, static_cast<uint16_t>(value >> 16));
      write16(a + 6, static_cast<uint16_t>(value));
    }
  }
};

}  // namespace a500
