#include "a500/machine.hpp"
#include "a500/m68k_jit.hpp"
#include "a500/pc286.hpp"

#include "a500/aaa_disk_patch.hpp"
#include "a500/aaa_patch.hpp"
#include "a500/disk_image.hpp"
#include "a500/fallback_rom.hpp"
#include "a500/gzip.hpp"
#include "a500/disk_file.hpp"
#include "a500/hdz_image.hpp"
#include "a500/video_out.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace a500 {

LargeRamBuffer::~LargeRamBuffer() { clear(); }

void LargeRamBuffer::clear() {
  if (!ptr_) return;
#ifdef _WIN32
  if (vm_owned_) {
    VirtualFree(ptr_, 0, MEM_RELEASE);
  } else {
    delete[] ptr_;
  }
#else
  delete[] ptr_;
#endif
  ptr_ = nullptr;
  size_ = 0;
  vm_owned_ = false;
}

void LargeRamBuffer::assign(size_t bytes, uint8_t fill) {
  clear();
  if (bytes == 0) return;
#ifdef _WIN32
  if (fill == 0 && bytes >= 64u * 1024u * 1024u) {
    void* p = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (p) {
      ptr_ = static_cast<uint8_t*>(p);
      size_ = bytes;
      vm_owned_ = true;
      return;
    }
  }
#endif
  ptr_ = new uint8_t[bytes];
  std::memset(ptr_, fill, bytes);
  size_ = bytes;
  vm_owned_ = false;
}

CpuChoice cpu_choice(const Config& cfg) {
  if (cfg.mmu_override != 0 && cfg.mmu_override != 5) return CpuChoice::Other;
  if (cfg.cpu_override == 7 && cfg.fpu_override == 2) return CpuChoice::M68030_68881;
  if (cfg.cpu_override == 7 && (cfg.fpu_override == 3 || (cfg.fpu_override == 0 && cfg.a4000 != 0))) return CpuChoice::M68030_68882;
  if (cfg.fpu_override != 0 && cfg.fpu_override != 4) return CpuChoice::Other;
  if (cfg.cpu_override == 10) return CpuChoice::M68040;
  if (cfg.cpu_override == 13) return cfg.cpu64 ? CpuChoice::M68060_64 : CpuChoice::M68060;
  return CpuChoice::Other;
}

void choose_cpu(Config& cfg, CpuChoice choice) {
  if (choice == CpuChoice::Other) return;
  const bool is_030 = choice == CpuChoice::M68030_68881 || choice == CpuChoice::M68030_68882;
  cfg.cpu_override = is_030 ? 7 : choice == CpuChoice::M68040 ? 10 : 13;
  cfg.fpu_override = choice == CpuChoice::M68030_68881 ? 2 : is_030 ? 3 : 0;
  cfg.mmu_override = 0;
  cfg.cpu64 = choice == CpuChoice::M68060_64;
}

const char* cpu_choice_name(CpuChoice choice) {
  static constexpr const char* names[] = {"68030 + 68881", "68030 + 68882", "68040", "68060", "68060-64", "other CPU"};
  return names[static_cast<int>(choice)];
}

size_t Machine::z3_32_size() const {
  if (aaa_patch_.large_memory) return static_cast<size_t>(z3_pieces_) << 24;
  return std::min<size_t>(z3_ram_.size(), 512u * 1024u * 1024u);
}

// Zorro III RAM as the 32-bit bus sees it. The patched Kickstart puts it where it wants it
// (map_large_ram); otherwise it is one board, which also shows at $10000000.
uint8_t* Machine::z3_ptr(uint32_t addr, size_t bytes) {
  if (addr < 0x10000000u || z3_ram_.empty()) return nullptr;
  if (aaa_patch_.large_memory) {
    if (addr >= 0x80000000u) return nullptr;
    const uint32_t piece = z3_piece_[addr >> 24];
    if (piece == 0) return nullptr;
    const uint32_t in = addr & 0xFFFFFFu;
    for (size_t k = 1; in + bytes > (k << 24); ++k) {  // the next pieces have to follow in RAM too
      if ((addr >> 24) + k >= 0x80u || z3_piece_[(addr >> 24) + k] != piece + k) return nullptr;
    }
    return z3_ram_.data() + ((static_cast<size_t>(piece) - 1) << 24) + in;
  }
  const size_t size = z3_32_size();
  for (const uint32_t base : {0x10000000u, ram_exp_.base_addr()}) {
    if (base >= 0x10000000u && addr >= base && addr - base <= size && bytes <= size - (addr - base)) {
      return z3_ram_.data() + (addr - base);
    }
  }
  return nullptr;
}

// AAA Chip RAM above 2 MB for the CPU: at $02200000 once the patched Kickstart has asked for it,
// so that the lower 24 bits are the address for the chips, and at $80000000 before that.
uint8_t* Machine::high_chip_ptr(uint32_t addr, size_t bytes) {
  if (!cfg_.aaa || chip_.size() <= 0x200000u) return nullptr;
  const size_t size = chip_.size() - 0x200000u;
  const uint32_t base = high_chip_managed_ ? 0x02200000u : 0x80000000u;
  if (addr < base || addr - base > size || bytes > size - (addr - base)) return nullptr;
  return chip_.data() + 0x200000u + (addr - base);
}

// $DFF498, see guest/aaamodes/memory.c
uint32_t Machine::large_ram_info() const {
  if (!aaa_patch_.large_memory) return 0;
  const uint32_t chip_mb = chip_.size() > 0x200000u ? static_cast<uint32_t>(chip_.size() >> 20) - 2u : 0u;
  return (chip_mb << 16) | (static_cast<uint32_t>(z3_ram_.size() >> 24) - z3_pieces_);
}

void Machine::map_large_ram(uint32_t request) {
  if (!aaa_patch_.large_memory) return;
  uint32_t area = request >> 24;
  if (request == 0) return unmap_large_ram();  // the system starts again
  if (area == 0x02u) high_chip_managed_ = true;
  for (uint32_t n = request & 0xFFFFu; n > 0 && area >= 0x10u && area < 0x80u; --n, ++area) {
    if (z3_piece_[area] != 0 || z3_pieces_ >= (z3_ram_.size() >> 24)) return;
    z3_piece_[area] = static_cast<uint8_t>(++z3_pieces_);
  }
}

void Machine::unmap_large_ram() {
  std::memset(z3_piece_, 0, sizeof(z3_piece_));
  z3_pieces_ = 0;
  high_chip_managed_ = false;
}

uint64_t Machine::fast64_base() const {
  return (!z3_ram_.empty() && cfg_.cpu64) ? 0x0000000100000000ull : 0ull;
}

uint64_t Machine::fast64_size() const {
  return cfg_.cpu64 ? static_cast<uint64_t>(z3_ram_.size()) : 0ull;
}

uint8_t* Machine::fast64_ptr(uint64_t addr, uint64_t bytes) {
  const uint64_t base = fast64_base();
  if (base == 0 || addr < base || addr - base > z3_ram_.size() || bytes > z3_ram_.size() - (addr - base)) return nullptr;
  return z3_ram_.data() + (addr - base);
}

uint64_t Machine::fast64_private_base() const {
  return fast64_base() != 0 ? fast64_base() + z3_32_size() : 0;
}

namespace {
constexpr uint32_t kChipSizeOcs = 512 * 1024;
constexpr uint32_t kSlowSize = 512 * 1024;

uint8_t rom_at(const std::vector<uint8_t>& rom, uint32_t off) {
  if (rom.empty()) return 0;
  if (rom.size() == 256 * 1024) off &= (256 * 1024 - 1);
  else if (rom.size() == 512 * 1024) {
    if (off >= rom.size()) return 0xFF;
  } else if (off >= rom.size()) {
    return 0xFF;
  }
  return rom[off];
}

void attach_gvp_hdf(Gvp& gvp, int slot, const std::string& path, bool ro) {
  if (path.empty()) return;
  // The disk stays in its file, whatever its size, and everything written goes there.
  if (gvp.attach_target_file(slot, path, ro) || gvp.attach_target_file(slot, path, true)) return;
  gvp.attach_target(slot, {}, ro);
}
}  // namespace

std::vector<uint8_t> Machine::load_file(const std::string& path) {
  return load_maybe_gzip(path);
}

Machine::Machine(Config cfg)
    : cfg_(std::move(cfg)), cpu_(*this), chipset_(*this), aaa_(*this), gvp_(*this) {
  if (cfg_.a3000 != 0) {
    cfg_.a1000 = false;
    cfg_.a1500 = false;
    cfg_.a2000 = false;
    cfg_.a2500 = 0;
    cfg_.a500_plus = false;
    cfg_.a600 = false;
    cfg_.a1200 = false;
    cfg_.walker = false;
    cfg_.cd32 = false;
    cfg_.cdtv = false;
    cfg_.a600_accel = 0;
    cfg_.side = 0;
    cfg_.slow_ram = false;
    if (cfg_.a3000 >= 2) {  // A3000T / A3000T+40 / A3000UX: 2 MB Chip RAM standard
      cfg_.a3000_chip_mb = 2;
      if (cfg_.a3000 == 2 || cfg_.a3000 == 3) {
        cfg_.a3000_ram_mb = 16;
        cfg_.a3000_mhz = 33;
      } else if (cfg_.a3000 == 4) {
        cfg_.a3000_mhz = 25;
        cfg_.tiga = true;
      }
    }
    if (cfg_.a3000_chip_mb != 1 && cfg_.a3000_chip_mb != 2) cfg_.a3000_chip_mb = 2;
    if (cfg_.a3000_ram_mb != 2 && cfg_.a3000_ram_mb != 4 && cfg_.a3000_ram_mb != 8 && cfg_.a3000_ram_mb != 16)
      cfg_.a3000_ram_mb = 16;
    if (cfg_.z3_ram_mb != 0 && cfg_.z3_ram_mb != 8 && cfg_.z3_ram_mb != 16 &&
        cfg_.z3_ram_mb != 32 && cfg_.z3_ram_mb != 64 && cfg_.z3_ram_mb != 4096)
      cfg_.z3_ram_mb = 0;
    if (cfg_.a3000_mhz != 16 && cfg_.a3000_mhz != 25 && cfg_.a3000_mhz != 33) cfg_.a3000_mhz = 25;
  }
  if (cfg_.a2500 != 0) {
    cfg_.a1000 = false;
    cfg_.a1500 = false;
    cfg_.a2000 = false;
    cfg_.a500_plus = false;
    cfg_.a600 = false;
    cfg_.a1200 = false;
    cfg_.walker = false;
    cfg_.cdtv = false;
    cfg_.a3000 = 0;
    cfg_.slow_ram = false;
    cfg_.side = 0;
    if (cfg_.a2500 == 3) cfg_.a2500_cpu = 1;  // A2500UX uses A2630 68030 (MMU) + 68882
  }
  if (cfg_.a2000) {
    cfg_.a1000 = false;
    cfg_.a1500 = false;
    cfg_.a500_plus = false;
    cfg_.a600 = false;
    cfg_.a1200 = false;
    cfg_.walker = false;
    cfg_.cdtv = false;
    cfg_.a3000 = 0;
    cfg_.slow_ram = false;
    if (cfg_.side == 2) cfg_.side = 0;
    if (cfg_.gvp_ram_mb == 0) cfg_.gvp_ram_mb = 2;
  }
  if (cfg_.a1500) {
    cfg_.a1000 = false;
    cfg_.a500_plus = false;
    cfg_.a600 = false;
    cfg_.a1200 = false;
    cfg_.walker = false;
    cfg_.cdtv = false;
    cfg_.a3000 = 0;
    cfg_.slow_ram = false;
    if (cfg_.drives < 2) cfg_.drives = 2;
    cfg_.df0_enabled = true;
    cfg_.df1_enabled = true;
  }
  if (cfg_.a1000) {
    cfg_.a500_plus = false;
    cfg_.a600 = false;
    cfg_.a1200 = false;
    cfg_.walker = false;
    cfg_.cdtv = false;
    cfg_.slow_ram = false;
  }
  if (cfg_.walker) {
    cfg_.a1000 = false;
    cfg_.a1500 = false;
    cfg_.a2000 = false;
    cfg_.a2500 = 0;
    cfg_.a500_plus = false;
    cfg_.a600 = false;
    cfg_.a1200 = false;
    cfg_.cd32 = false;
    cfg_.cdtv = false;
    cfg_.a3000 = 0;
    cfg_.a4000 = 0;
    cfg_.a600_accel = 0;
    cfg_.a1200_accel = 0;
    cfg_.side = 2;
    cfg_.slow_ram = false;
    cfg_.gvp_ram_mb = 0;
    cfg_.hd_floppy = true;
    cfg_.drives = 1;
    cfg_.df1_enabled = false;
    cfg_.df1.clear();
    cfg_.cdrom_enabled = true;
    if (cfg_.walker_cpu_mhz != 33 && cfg_.walker_cpu_mhz != 40) cfg_.walker_cpu_mhz = 33;
    if (cfg_.walker_ram_mb != 0 && cfg_.walker_ram_mb != 4 && cfg_.walker_ram_mb != 8 &&
        cfg_.walker_ram_mb != 16 && cfg_.walker_ram_mb != 32 && cfg_.walker_ram_mb != 64 &&
        cfg_.walker_ram_mb != 96) {
      cfg_.walker_ram_mb = 8;
    }
  }
  if (cfg_.a1200) {
    cfg_.a1000 = false;
    cfg_.a1500 = false;
    cfg_.a2000 = false;
    cfg_.a2500 = 0;
    cfg_.a500_plus = false;
    cfg_.a600 = false;
    cfg_.cd32 = false;
    cfg_.cdtv = false;
    cfg_.a3000 = 0;
    cfg_.a600_accel = 0;
    cfg_.side = 2;
    cfg_.slow_ram = false;
    cfg_.gvp_ram_mb = 0;
  }
  if (cfg_.cd32) {
    cfg_.a1000 = false;
    cfg_.a1500 = false;
    cfg_.a2000 = false;
    cfg_.a2500 = 0;
    cfg_.a500_plus = false;
    cfg_.a600 = false;
    cfg_.a1200 = false;
    cfg_.cdtv = false;
    cfg_.cdtv_fmv = false;
    cfg_.a3000 = 0;
    cfg_.a600_accel = 0;
    cfg_.side = 2;
    cfg_.slow_ram = false;
    cfg_.gvp_ram_mb = 0;
    cfg_.hdf.clear();
    cfg_.hd1.clear();
    cfg_.hd2.clear();
    cfg_.hd3.clear();
    cfg_.drives = 1;
    if (!cfg_.cd32_ext_floppy && cfg_.df0.empty()) cfg_.df0_enabled = false;
    else cfg_.df0_enabled = true;
    cfg_.df1_enabled = false;
    cfg_.df1.clear();
    cfg_.df2.clear();
    cfg_.df3.clear();
    cfg_.cdrom_enabled = true;
  }
  if (cfg_.cdtv) {
    cfg_.a500_plus = false;
    cfg_.a600 = false;
    cfg_.a1200 = false;
    cfg_.a600_accel = 0;
    cfg_.side = 2;
    cfg_.slow_ram = false;
    cfg_.gvp_ram_mb = 0;
    cfg_.hdf.clear();
    cfg_.hd1.clear();
    cfg_.hd2.clear();
    cfg_.hd3.clear();
    cfg_.drives = 1;
    cfg_.df1_enabled = false;
    cfg_.df1.clear();
  } else {
    cfg_.cdtv_fmv = false;
  }
  if (cfg_.aaa) {
    cfg_.a4000 = cfg_.a4000 ? cfg_.a4000 : 2;
    if (cfg_.cpu_override == 0) choose_cpu(cfg_, CpuChoice::M68060_64);
    cfg_.z3_ram_mb = cfg_.aaa_fast_mb > 0 ? cfg_.aaa_fast_mb : 4096;
    if (cfg_.commodore_scsi_ctrl == 0 && !cfg_.a2090 && cfg_.scsi_card == 0) {
      if (cfg_.scsi_hd0.empty() && cfg_.scsi_hd1.empty() && cfg_.hdf.empty()) {
        cfg_.accel_scsi_enabled = false;
      }
    } else {
      cfg_.commodore_scsi_ctrl = 5;  // Commodore A4091 Zorro III SCSI-2
      cfg_.a2090 = true;
      cfg_.scsi_card = 0;  // A4091 is the Commodore controller; do not also plug card 47
      cfg_.accel_scsi_enabled = true;
    }
  }
  if (cfg_.a4000 != 0) {
    cfg_.a1000 = false;
    cfg_.a1500 = false;
    cfg_.a2000 = false;
    cfg_.a2500 = 0;
    cfg_.a500_plus = false;
    cfg_.a600 = false;
    cfg_.a1200 = false;
    cfg_.cd32 = false;
    cfg_.cdtv = false;
    cfg_.a3000 = 0;
    cfg_.a600_accel = 0;
    cfg_.a1200_accel = 0;
    cfg_.side = 2;
    cfg_.slow_ram = false;
    cfg_.gvp_ram_mb = 0;
    if (cfg_.a4000_ram_mb != 2 && cfg_.a4000_ram_mb != 4 && cfg_.a4000_ram_mb != 8 && cfg_.a4000_ram_mb != 16)
      cfg_.a4000_ram_mb = 16;
  }
  if (cfg_.a3000 == 0) {
    cfg_.a3000_accel = 0;
  }
  if (cfg_.a4000 == 0) {
    cfg_.a4000_accel = 0;
  }
  if (cfg_.a3000 != 4 && cfg_.a2500 != 3) {
    cfg_.a2090 = false;
    cfg_.a2630 = false;
  }
  // Synchronize MicroniK A1200 Z-3i (6860) and unified Busboard / PCI Busboard configuration:
  if (cfg_.a1200 && cfg_.micronik_z3i && cfg_.busboard_card == 0) {
    cfg_.busboard_card = 1;  // MicroniK A1200 Z-3i (6860)
  }
  if (!busboard_card_compatible(cfg_.busboard_card)) {
    cfg_.busboard_card = 0;
  }
  if (cfg_.a1200 && cfg_.busboard_card == 1) {
    cfg_.micronik_z3i = true;
  }
  // If a 3dfx Voodoo PCI card (rtg_card == 28, 31, 32, 33, 34) is selected without an explicit busboard, enable a compatible PCI busboard:
  if (cfg_.busboard_card == 0 && is_voodoo_rtg_card(cfg_.rtg_card)) {
    if (busboard_card_compatible(5)) cfg_.busboard_card = 5;       // Matay Prometheus PCI (A3000/A4000)
    else if (busboard_card_compatible(3)) cfg_.busboard_card = 3;  // Elbox Mediator PCI 1200 (A1200)
    else if (busboard_card_compatible(1)) cfg_.busboard_card = 1;  // MicroniK A1200 Z-3i
    if (cfg_.pci_gpu_card == 0) {
      if (cfg_.rtg_card == static_cast<int>(RtgCardId::VoodooBansheePci)) cfg_.pci_gpu_card = 6;
      else if (cfg_.rtg_card == static_cast<int>(RtgCardId::Voodoo3_2000Pci)) cfg_.pci_gpu_card = 7;
      else if (cfg_.rtg_card == static_cast<int>(RtgCardId::Voodoo4_4500Pci)) cfg_.pci_gpu_card = 8;
      else if (cfg_.rtg_card == static_cast<int>(RtgCardId::Voodoo5_5500Pci)) cfg_.pci_gpu_card = 9;
      else cfg_.pci_gpu_card = 1;  // 3dfx Voodoo 3 2000/3000 PCI
    }
  }
  const bool z3_for_busboard = cfg_.a3000 != 0 || cfg_.a4000 != 0 ||
                               (PciBusBoard::card_info(cfg_.busboard_card) &&
                                PciBusBoard::card_info(cfg_.busboard_card)->provides_z3);
  pci_bus_.reset(cfg_.busboard_card, cfg_.pci_gpu_card, cfg_.pci_sound_card,
                 cfg_.pci_net_card, cfg_.pci_usb_card, z3_for_busboard);
  // Apply Related Secondary Expansion Flags on primary expansion cards first:
  if ((cfg_.secondary_exp_flags & 0x04u) != 0) {
    cfg_.cybervision_ppc = true;  // Phase 5 BlizzardVision PPC / CyberVision PPC Local-Bus RTG
  }
  if ((cfg_.secondary_exp_flags & 0x08u) != 0 &&
      cfg_.rtg_card == static_cast<int>(RtgCardId::VillageTronicPicasso4) && cfg_.audio_card == 0) {
    cfg_.audio_card = 134;  // Village Tronic Concierto IV 16-bit Audio/MIDI module on Picasso IV
  }
  if ((cfg_.secondary_exp_flags & 0x10u) != 0 &&
      cfg_.rtg_card == static_cast<int>(RtgCardId::MntZz9000) && cfg_.audio_card == 0) {
    cfg_.audio_card = 135;  // MNT ZZ9000AX 16-bit Audio module on MNT ZZ9000
  }
  if ((cfg_.secondary_exp_flags & 0x20u) != 0 && cfg_.usb_io_card == 0) {
    cfg_.usb_io_card = 5;   // Individual Computers RapidRoad / Subway Clockport/X-Surf USB Host
  }
  // Apply Plug-In PCI Cards when a PCI Busboard (or DKB WildFire PCI) is active:
  const bool pci_active = pci_bus_.provides_pci() || cfg_.misc_proc_card == 160;
  if (pci_active) {
    if (cfg_.pci_gpu_card > 0 && cfg_.rtg_card == 0) {
      if (cfg_.pci_gpu_card == 4) cfg_.rtg_card = static_cast<int>(RtgCardId::Phase5CyberVision64_3d);
      else if (cfg_.pci_gpu_card == 5) cfg_.rtg_card = static_cast<int>(RtgCardId::Phase5CyberVisionPpc);
      else if (cfg_.pci_gpu_card == 6) cfg_.rtg_card = static_cast<int>(RtgCardId::VoodooBansheePci);
      else if (cfg_.pci_gpu_card == 7) cfg_.rtg_card = static_cast<int>(RtgCardId::Voodoo3_2000Pci);
      else if (cfg_.pci_gpu_card == 8) cfg_.rtg_card = static_cast<int>(RtgCardId::Voodoo4_4500Pci);
      else if (cfg_.pci_gpu_card == 9 || cfg_.pci_gpu_card == 2) cfg_.rtg_card = static_cast<int>(RtgCardId::Voodoo5_5500Pci);
      else cfg_.rtg_card = static_cast<int>(RtgCardId::MatayPrometheusVoodoo3);
    }
    if (cfg_.pci_sound_card > 0 && cfg_.audio_card == 0) {
      cfg_.audio_card = 11;  // 16-bit PCI/Zorro AHI Audio synthesis (Prelude / ES1371 / FM801 / EMU10K1)
    }
    if (cfg_.pci_net_card > 0 && cfg_.net_card == 0) {
      cfg_.net_card = static_cast<int>(NetworkCardId::ICompXSurf);  // 10/100 Mbps PCI Ethernet SANA-II
    }
    if (cfg_.pci_usb_card == 1 && cfg_.usb_io_card == 0) {
      cfg_.usb_io_card = 6;  // Elbox Spider II USB 2.0 Host Controller (Poseidon USB)
    }
  }
  if (!scsi_card_compatible(cfg_.scsi_card)) {
    cfg_.scsi_card = 0;
  }
  if (cfg_.scsi_card > 0) {
    std::vector<uint8_t> srom;
    if (const auto* sinf = StorageCard::card_info(cfg_.scsi_card); sinf && sinf->rom_file && sinf->rom_file[0] != '\0') {
      srom = load_file(sinf->rom_file);
      if (srom.empty()) srom = load_file(std::string("../../../") + sinf->rom_file);
    }
    scsi_exp_.reset(cfg_.scsi_card, std::move(srom), cfg_.a3000 != 0 || cfg_.a4000 != 0 || busboard_provides_z3());
    if (cfg_.cdtv && !scsi_exp_.is_pure_floppy_adapter()) cfg_.cdtv_scsi = true;
    if (scsi_exp_.is_catweasel() || scsi_exp_.is_kylwalda() || scsi_exp_.is_fwsi_cd32()) {
      cfg_.hd_floppy = true;
    }
    if (cfg_.cd32 && (scsi_exp_.is_fwsi_cd32() || scsi_exp_.is_drive_expander())) {
      cfg_.cd32_ext_floppy = true;
      cfg_.df0_enabled = true;
    }
    if (!cfg_.cd32 && !cfg_.cdtv && scsi_exp_.is_drive_expander()) {
      cfg_.drives = 4;
      cfg_.df0_enabled = true;
      cfg_.df1_enabled = true;
    }
    // Automatically attach a default 40 MB hard drive as applicable to the current model
    if (!cfg_.cd32 && !scsi_exp_.is_pure_floppy_adapter() && cfg_.hdf.empty() && cfg_.scsi_hd0.empty()) {
      const char* def_hd = "disks/a500_scsi_40mb.hdf";
      if (cfg_.a4000 == 3) def_hd = "disks/a4000t_wb31.hdf";
      else if (cfg_.a4000 == 2) def_hd = "disks/a4000_040_wb31.hdf";
      else if (cfg_.a4000 == 1) def_hd = "disks/a4000_030_wb31.hdf";
      else if (cfg_.a3000 == 5) def_hd = "disks/a3500_wb20.hdf";
      else if (cfg_.a3000 == 4) def_hd = "disks/a3000ux_amix.hdf";
      else if (cfg_.a3000 == 3) def_hd = "disks/a3000t40_wb31.hdf";
      else if (cfg_.a3000 == 2) def_hd = "disks/a3000t_wb20.hdf";
      else if (cfg_.a3000 == 1) def_hd = "disks/a3000_wb20.hdf";
      else if (cfg_.a2500 == 3) def_hd = "disks/a2500ux_amix.hdf";
      else if (cfg_.a2500 == 2) def_hd = (cfg_.a2500_cpu == 1) ? "disks/a2500b_030.hdf" : "disks/a2500b_020.hdf";
      else if (cfg_.a2500 == 1) def_hd = (cfg_.a2500_cpu == 1) ? "disks/a2500a_030.hdf" : "disks/a2500a_020.hdf";
      else if (cfg_.a2000) def_hd = "disks/a2000hd.hdf";
      else if (cfg_.a1500) def_hd = "disks/a1500_scsi_40mb.hdf";
      else if (cfg_.walker) def_hd = "disks/walker_hd.hdf";
      else if (cfg_.a1200) def_hd = "disks/a1200hd-40mb.hdf";
      else if (cfg_.a600) def_hd = "disks/a600hd-40mb.hdf";
      else if (cfg_.cdtv) def_hd = "disks/cdtv_scsi_40mb.hdf";
      else if (cfg_.a1000) def_hd = "disks/a1000_scsi_40mb.hdf";
      else if (cfg_.a500_plus) def_hd = "disks/a500plus_scsi_40mb.hdf";
      std::ifstream chk(def_hd, std::ios::binary);
      if (chk) {
        cfg_.hdf = def_hd;
      } else {
        std::string alt = std::string("../../../") + def_hd;
        std::ifstream chk2(alt, std::ios::binary);
        if (chk2) cfg_.hdf = alt;
        else cfg_.hdf = def_hd;
      }
    }
  } else {
    scsi_exp_.reset(0);
  }
  if (!ram_card_compatible(cfg_.ram_card)) {
    cfg_.ram_card = 0;
  }
  ram_exp_.reset(cfg_.ram_card, cfg_.ram_card_kb, cfg_.ram_card_pcmcia_ok,
                 cfg_.ram_card_fpu, cfg_.ram_card_fpu_mhz);
  if (ram_exp_.enabled()) {
    cfg_.ram_card_kb = ram_exp_.size_kb();
    if (cfg_.cd32 && ram_exp_.card_id() == 151) {  // e-Maciejka CD32 FRVF (4/8 MB Fast RAM + Video Out + 40-pin FDD)
      cfg_.cd32_ext_floppy = true;
      cfg_.df0_enabled = true;
      cfg_.hd_floppy = true;
    }
  }
  if (!misc_proc_card_compatible(cfg_.misc_proc_card)) {
    cfg_.misc_proc_card = 0;
  }
  misc_proc_.reset(cfg_.misc_proc_card, cfg_.misc_proc_mhz, cfg_.misc_proc_ram_mb, cfg_.misc_proc_fpu);
  if (misc_proc_.enabled()) {
    cfg_.misc_proc_mhz = misc_proc_.mhz();
    cfg_.misc_proc_ram_mb = misc_proc_.ram_mb();
    if (misc_proc_.has_ide()) {
      if (cfg_.cd32) {
        cfg_.cd32_ext_floppy = true;
        cfg_.df0_enabled = true;
      }
      if (cfg_.hdf.empty()) {
        static const char* kIdeHd[] = {
            "disks/a1200hd-40mb.hdf", "../../../disks/a1200hd-40mb.hdf",
            "disks/a600hd-40mb.hdf", "../../../disks/a600hd-40mb.hdf"};
        for (const char* p : kIdeHd) {
          std::ifstream chk(p, std::ios::binary);
          if (chk) { cfg_.hdf = p; break; }
        }
      }
    }
  }
  if (!misc_expansion_compatible(cfg_.misc_expansion_card)) {
    cfg_.misc_expansion_card = 0;
  }
  misc_exp_.reset(cfg_.misc_expansion_card);
  if (misc_exp_.enabled()) {
    if (cfg_.cd32 && misc_exp_.category() == MiscExpansionCard::kCatCd32Dock) {
      cfg_.cd32_ext_floppy = true;
      cfg_.df0_enabled = true;
    }
    if (misc_exp_.enables_ide() && cfg_.hdf.empty()) {
      static const char* kIdeHd[] = {
          "disks/a1200hd-40mb.hdf", "../../../disks/a1200hd-40mb.hdf",
          "disks/a600hd-40mb.hdf", "../../../disks/a600hd-40mb.hdf"};
      for (const char* p : kIdeHd) {
        std::ifstream chk(p, std::ios::binary);
        if (chk) { cfg_.hdf = p; break; }
      }
    }
  }
  if (!system_board_compatible(cfg_.system_board_card)) {
    cfg_.system_board_card = 0;
  }
  if (cfg_.system_board_card > 0) {
    std::vector<uint8_t> sys_rom;
    if (!cfg_.system_board_rom.empty()) {
      sys_rom = load_file(cfg_.system_board_rom);
    }
    if (sys_rom.empty()) {
      if (const auto* sinf = AmigaSystemBoard::card_info(cfg_.system_board_card);
          sinf && sinf->default_rom && sinf->default_rom[0] != '\0') {
        sys_rom = load_file(sinf->default_rom);
        if (sys_rom.empty()) sys_rom = load_file(std::string("../../../") + sinf->default_rom);
      }
    }
    sys_board_.reset(cfg_.system_board_card, std::move(sys_rom));
    if (cfg_.a1000 && cfg_.system_board_card == 11) {
      cfg_.a1000_a1050 = true;  // Grand Products Up Scope on A1000 requires A1050 512 KB Chip RAM
    }
  } else {
    sys_board_.reset(0);
  }
  const bool a500_1mb_chip = (!cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && cfg_.a2500 == 0 && !cfg_.a500_plus &&
                              !cfg_.a600 && !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 && cfg_.a3000 == 0 &&
                              cfg_.a4000 == 0 && cfg_.slow_ram && cfg_.a500_trapdoor == 2);
  chipset_.aaa = cfg_.aaa;
  chipset_.aga = cfg_.a1200 || cfg_.walker || cfg_.cd32 || (cfg_.a4000 != 0);
  chipset_.ecs = cfg_.a1200 || cfg_.walker || cfg_.cd32 || (cfg_.a4000 != 0) || cfg_.a500_plus || a500_1mb_chip || cfg_.a600 ||
                 cfg_.cdtv || cfg_.a1500 || cfg_.a2000 || (cfg_.a2500 >= 2) || (cfg_.a3000 != 0);
  if (cfg_.aaa) {
    chipset_.aga = true;  // AGA-compatible decode so Kickstart 3.1 can paint; AAA IDs/registers sit beside it
    chipset_.ecs = true;
  }
  chipset_.ntsc = cfg_.ntsc;
  chipset_.amber_flicker_fixer = (cfg_.a3000 != 0) && cfg_.amber;
  chipset_.turbo_floppy = cfg_.turbo_floppy;
  if (cfg_.walker) {
    chip_.assign(2u * 1024u * 1024u, 0);
    if (cfg_.walker_ram_mb > 0) {
      uint32_t mb = static_cast<uint32_t>(cfg_.walker_ram_mb);
      uint32_t lower_mb = (mb == 96u) ? 64u : (mb / 2u);
      walker_ram_base_ = 0x06000000u - lower_mb * 1024u * 1024u;
      walker_ram_.assign(static_cast<size_t>(mb) * 1024u * 1024u, 0);
    } else {
      walker_ram_.clear();
      walker_ram_base_ = 0x06000000u;
    }
  } else if (cfg_.a4000 != 0) {
    const uint32_t chip_mb = cfg_.aaa ? static_cast<uint32_t>(cfg_.aaa_chip_mb > 0 ? cfg_.aaa_chip_mb : 16) : 2u;
    chip_.assign(static_cast<size_t>(chip_mb) * 1024u * 1024u, 0);
    a3000_ram_.assign(static_cast<size_t>(cfg_.a4000_ram_mb) * 1024u * 1024u, 0);
    if (cfg_.z3_ram_mb > 0) z3_ram_.assign(static_cast<size_t>(cfg_.z3_ram_mb) * 1024u * 1024u, 0);
  } else if (cfg_.a3000 != 0) {
    chip_.assign(static_cast<size_t>(cfg_.a3000_chip_mb) * 1024u * 1024u, 0);
    a3000_ram_.assign(static_cast<size_t>(cfg_.a3000_ram_mb) * 1024u * 1024u, 0);
    if (cfg_.z3_ram_mb > 0) z3_ram_.assign(static_cast<size_t>(cfg_.z3_ram_mb) * 1024u * 1024u, 0);
  } else if (cfg_.a1200 || cfg_.cd32) {
    chip_.assign(2u * 1024u * 1024u, 0);
  } else if (cfg_.cdtv || cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0) {
    chip_.assign(1u * 1024u * 1024u, 0);
  } else if (cfg_.a600) {
    uint32_t chip_sz = (1u * 1024u * 1024u);
    if (cfg_.a601_kb == 512) chip_sz = 1536u * 1024u;
    else if (cfg_.a601_kb == 1024 || (cfg_.a601_kb == 0 && cfg_.slow_ram)) chip_sz = 2u * 1024u * 1024u;
    chip_.assign(chip_sz, 0);
  } else if (cfg_.a500_plus) {
    uint32_t chip_sz = cfg_.slow_ram ? (2u * 1024u * 1024u) : (1u * 1024u * 1024u);
    chip_.assign(chip_sz, 0);
  } else if (cfg_.a1000) {
    // Amiga 1000: 256 KB base Chip RAM + optional 256 KB Commodore A1050 = 512 KB total Chip RAM.
    // Phoenix Microtechnologies Phoenix Board (misc_proc_card == 177 or misc_expansion_card == 60)
    // and Expert Services Rejuvenator (misc_expansion_card == 69) upgrade A1000 to 2 MB ECS Fat Agnus Chip RAM.
    if (misc_proc_.card_id() == 177 || misc_exp_.card_id() == 60 || misc_exp_.card_id() == 69) {
      chip_.assign(2u * 1024u * 1024u, 0);
      chipset_.ecs = true;
    } else {
      chip_.assign(cfg_.a1000_a1050 ? (512u * 1024u) : (256u * 1024u), 0);
    }
  } else {
    if (a500_1mb_chip) {
      chip_.assign(1024u * 1024u, 0);
    } else {
      chip_.assign(kChipSizeOcs, 0);
      if (cfg_.slow_ram && cfg_.a500_trapdoor != 0) {
        if (cfg_.a500_trapdoor == 3) {
          slow_.assign(2048u * 1024u, 0);  // M-Tec M52MB 2 MB Slow RAM
        } else {
          slow_.assign(kSlowSize, 0);      // Commodore A501 512 KB Slow RAM
        }
      }
    }
  }
  if (ram_exp_.enabled()) {
    const uint8_t mt = ram_exp_.mem_type();
    const uint32_t rkb = ram_exp_.size_kb();
    if (mt == RamCard::kMemChip) {
      if (cfg_.a1000) {
        cfg_.a1000_a1050 = true;
        uint32_t target_kb = std::min<uint32_t>(1024u, 256u + rkb);
        chip_.assign(static_cast<size_t>(target_kb) * 1024u, 0);
      } else {
        uint32_t base_kb = (cfg_.a500_plus || cfg_.a600 || cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || cfg_.cdtv)
                               ? 1024u
                               : 512u;
        uint32_t target_kb = std::min<uint32_t>(2048u, std::max<uint32_t>(rkb, base_kb + rkb));
        chip_.assign(static_cast<size_t>(target_kb) * 1024u, 0);
        if (chip_.size() >= 1024u * 1024u) chipset_.ecs = true;
      }
    } else if (mt == RamCard::kMemSlow) {
      slow_.assign(static_cast<size_t>(rkb) * 1024u, 0);
    } else if (mt == RamCard::kMemChipAndSlow) {
      if (chip_.size() < 1024u * 1024u) {
        chip_.assign(1024u * 1024u, 0);
        chipset_.ecs = true;
      }
      slow_.assign(static_cast<size_t>(rkb) * 1024u, 0);
    } else if (mt == RamCard::kMemFastZ3) {
      z3_ram_.assign(static_cast<size_t>(rkb) * 1024u, 0);
    }
  }
  rtc_regs_[0][0xD] = rtc_is_rp5c01a() ? 0x08 : 0x00;  // RP5C01A Timer Enable (TE=1) or MSM6242B HOLD=0/BUSY=0
  rtc_regs_[0][0xF] = 0x04;                            // MSM6242B 24-hour mode (bit 2 = 1)
  rtc_regs_[1][0xA] = 0x01;                            // RP5C01A 24-hour mode (Bank 1 Reg A = 1)
  if (!cfg_.kickstart.empty()) kick_ = load_file(cfg_.kickstart);
  if (cfg_.a4000 != 0 && kick_.empty()) {
    static const char* kKickA4000Candidates[] = {
        "media/kick31_a4000_beta.rom", "roms/kick31_a4000.rom", "../../../roms/kick31_a4000.rom",
        "roms/kick30_a4000.rom", "../../../roms/kick30_a4000.rom",
        "roms/kick31_a4000t.rom", "../../../roms/kick31_a4000t.rom",
        "roms/kick31_a1200.rom", "../../../roms/kick31_a1200.rom"};
    for (const char* c : kKickA4000Candidates) {
      kick_ = load_file(c);
      if (!kick_.empty()) { cfg_.kickstart = c; break; }
    }
  }
  if (cfg_.a4000 != 0 && kick_.size() == 512u * 1024u &&
      cfg_.kickstart.find("kick31_a4000t") != std::string::npos) {
    // kick31_a4000t.rom (40.70) omits workbench.library from the 512 KB ROM to make room for the
    // NCR 53C710 driver and requires LIBS:workbench.library on disk; substitute kick31_a4000.rom
    // (40.68), which has both A4000 IDE scsi.device and workbench.library in ROM.
    auto rk = load_file("roms/kick31_a4000.rom");
    if (rk.empty()) rk = load_file("../../../roms/kick31_a4000.rom");
    if (rk.size() == 512u * 1024u) kick_ = std::move(rk);
  }
  // After every substitution above, so whichever Kickstart is used gets the modes.
  aaa_patch_ = {};
  pc_share_.configure(cfg_.pc_share, [this](uint32_t addr, size_t n) { return ram_span(addr, n); },
                      [this](uint32_t addr, uint8_t* data, size_t n, bool to_amiga) { return ram_copy(addr, data, n, to_amiga); });
  if (cfg_.aaa && cfg_.aaa_modes_patch && !kick_.empty()) aaa_patch_ = patch_kickstart_for_aaa(kick_);
  if (cfg_.a3000 != 0 && cfg_.hdf.empty() && cfg_.scsi_hd0.empty()) {
    const char* a3k_hd = (cfg_.a3000 == 5) ? "disks/a3500_wb20.hdf"
                       : (cfg_.a3000 == 4) ? "disks/a3000ux_amix.hdf"
                       : (cfg_.a3000 == 3) ? "disks/a3000t40_wb31.hdf"
                       : (cfg_.a3000 == 2) ? "disks/a3000t_wb20.hdf"
                                           : "disks/a3000_wb20.hdf";
    std::ifstream chk(a3k_hd, std::ios::binary);
    if (chk) {
      cfg_.hdf = a3k_hd;
    } else {
      std::string alt = std::string("../../../") + a3k_hd;
      std::ifstream chk2(alt, std::ios::binary);
      if (chk2) cfg_.hdf = alt;
    }
  }
  if (cfg_.a3000 != 0 && kick_.empty()) {
    static const char* kKickA3000Candidates[] = {
        "roms/kick204.rom", "../../../roms/kick204.rom",
        "roms/kick31_a600.rom", "../../../roms/kick31_a600.rom",
        "roms/kick31_a4000.rom", "../../../roms/kick31_a4000.rom"};
    for (const char* c : kKickA3000Candidates) {
      kick_ = load_file(c);
      if (!kick_.empty()) { cfg_.kickstart = c; break; }
    }
  }
  if (cfg_.a3000 != 0 && kick_.size() == 512u * 1024u &&
      cfg_.kickstart.find("_a3000") != std::string::npos) {
    // A3000-specific ROM dumps (kick20_a3000, kick204_a3000, kick31_a3000) build 68030 MMU tables
    // at $07F80000 and expect motherboard SuperDMAC rather than AutoConfig GVP/GuruROM; substitute
    // the clean 37.175 (KS 2.04) or 40.68 (KS 3.1) ROM so A3000 / A3000T boots reliably from HD.
    const bool want_ks31 = (kick_[13] >= 40);
    const char* rep1 = want_ks31 ? "roms/kick31_a600.rom" : "roms/kick204.rom";
    const char* rep2 = want_ks31 ? "../../../roms/kick31_a600.rom" : "../../../roms/kick204.rom";
    auto rk = load_file(rep1);
    if (rk.empty()) rk = load_file(rep2);
    if (rk.size() == 512u * 1024u) kick_ = std::move(rk);
  }
  if (cfg_.walker) {
    if (cfg_.hdf.empty() && cfg_.df0.empty()) {
      static const char* kWalkerHdCandidates[] = {
          "disks/walker_hd.hdf", "../../../disks/walker_hd.hdf"};
      for (const char* h : kWalkerHdCandidates) {
        std::ifstream chk(h, std::ios::binary);
        if (chk) { cfg_.hdf = h; break; }
      }
    }
    if (kick_.empty()) {
      static const char* kKickWalkerCandidates[] = {
          "roms/kick32_walker.rom", "../../../roms/kick32_walker.rom",
          "roms/amiga-os-320-walker.rom", "../../../roms/amiga-os-320-walker.rom",
          "roms/kick31_a1200.rom", "../../../roms/kick31_a1200.rom"};
      for (const char* c : kKickWalkerCandidates) {
        kick_ = load_file(c);
        if (!kick_.empty()) { cfg_.kickstart = c; break; }
      }
    }
  }
  if ((cfg_.a1200 || cfg_.cd32) && kick_.empty()) {
    static const char* kKickA1200Candidates[] = {
        "roms/kick31_a1200.rom", "../../../roms/kick31_a1200.rom",
        "roms/kick31_cd32.rom", "../../../roms/kick31_cd32.rom",
        "roms/kick30_a1200.rom", "../../../roms/kick30_a1200.rom",
        "roms/kick31_a600.rom", "../../../roms/kick31_a600.rom"};
    for (const char* c : kKickA1200Candidates) {
      kick_ = load_file(c);
      if (!kick_.empty()) { cfg_.kickstart = c; break; }
    }
  }
  if (cfg_.cdtv && kick_.empty()) {
    static const char* kKick13Candidates[] = {"roms/kick13.rom", "../../../roms/kick13.rom"};
    for (const char* c : kKick13Candidates) {
      kick_ = load_file(c);
      if (!kick_.empty()) { cfg_.kickstart = c; break; }
    }
  }
  if (cfg_.a1000) {
    wcs_.assign(256 * 1024, 0);
    if (!kick_.empty() && kick_.size() <= 64 * 1024) {
      a1000_boot_ = kick_;
      wcs_locked_ = false;
    } else {
      if (!cfg_.kickstart.empty()) {
        auto sib = std::filesystem::path(cfg_.kickstart).parent_path() / "kick_a1000_boot.rom";
        a1000_boot_ = load_file(sib.string());
      }
      static const char* kBootCandidates[] = {
          "roms/kick_a1000_boot.rom",
          "../../../roms/kick_a1000_boot.rom",
      };
      for (const char* c : kBootCandidates) {
        if (!a1000_boot_.empty()) break;
        a1000_boot_ = load_file(c);
      }
      if (!kick_.empty()) {
        size_t n = kick_.size() < wcs_.size() ? kick_.size() : wcs_.size();
        std::copy(kick_.begin(), kick_.begin() + n, wcs_.begin());
      }
      wcs_locked_ = a1000_boot_.empty();
    }
  }
  if (!cfg_.ext_rom.empty()) ext_ = load_file(cfg_.ext_rom);
  if (cfg_.cd32) {
    if (kick_.size() == 1024u * 1024u) {
      // Combined 1 MB CD32 ROM: split into 512 KB Kickstart ($F80000) and 512 KB Extended ROM ($E00000)
      bool first_is_kick = (kick_[4] == 0x00 && kick_[5] == 0xF8);
      if (first_is_kick) {
        if (ext_.empty()) ext_.assign(kick_.begin() + 512u * 1024u, kick_.end());
        kick_.resize(512u * 1024u);
      } else {
        if (ext_.empty()) ext_.assign(kick_.begin(), kick_.begin() + 512u * 1024u);
        kick_.erase(kick_.begin(), kick_.begin() + 512u * 1024u);
      }
    }
    if (ext_.empty()) {
      static const char* kCd32ExtCandidates[] = {
          "roms/cd32_ext.rom", "../../../roms/cd32_ext.rom"};
      for (const char* c : kCd32ExtCandidates) {
        ext_ = load_file(c);
        if (!ext_.empty()) { cfg_.ext_rom = c; break; }
      }
    }
    // If kick31_cd32.rom (512 KB 40.60, which lacks workbench/icon/gadtools/cia in $F80000 and
    // JMPs to $E00002 before SP is initialized) was selected alongside our synthesized cd32_ext.rom,
    // use kick31_a1200.rom (40.68) so CD32 boots cleanly without crashing at start.
    if (kick_.size() == 512u * 1024u && ext_.size() == 512u * 1024u &&
        ext_[0] == 0x11 && ext_[1] == 0x14 && ext_[6] == 0x00 && ext_[7] == 0x0C &&
        !(kick_[0x376] == 0x00 && kick_[0x377] == 0xF0)) {
      static const char* kKick31A1200[] = {"roms/kick31_a1200.rom", "../../../roms/kick31_a1200.rom"};
      for (const char* c : kKick31A1200) {
        auto k = load_file(c);
        if (k.size() == 512u * 1024u) {
          kick_ = std::move(k);
          break;
        }
      }
    }
    // If using a standard Kickstart 3.1 (e.g. kick31_a1200.rom) whose RomTag scan table at $0376
    // scans $00F00000..$00F80000, update the second scan entry to $00E00000..$00E80000 for CD32
    // and recompute the 32-bit ones'-complement ROM checksum at $7FFE8.
    if (kick_.size() == 512u * 1024u && !ext_.empty() &&
        kick_[0x376] == 0x00 && kick_[0x377] == 0xF0 && kick_[0x37A] == 0x00 && kick_[0x37B] == 0xF8) {
      kick_[0x377] = 0xE0;
      kick_[0x37B] = 0xE8;
      kick_[0x7FFE8] = kick_[0x7FFE9] = kick_[0x7FFEA] = kick_[0x7FFEB] = 0;
      uint64_t sum = 0;
      for (size_t off = 0; off < kick_.size(); off += 4) {
        uint32_t w = (static_cast<uint32_t>(kick_[off]) << 24) |
                     (static_cast<uint32_t>(kick_[off + 1]) << 16) |
                     (static_cast<uint32_t>(kick_[off + 2]) << 8) |
                     static_cast<uint32_t>(kick_[off + 3]);
        sum += w;
      }
      while (sum > 0xFFFFFFFFull) sum = (sum & 0xFFFFFFFFull) + (sum >> 32);
      uint32_t fix = ~static_cast<uint32_t>(sum);
      kick_[0x7FFE8] = static_cast<uint8_t>(fix >> 24);
      kick_[0x7FFE9] = static_cast<uint8_t>(fix >> 16);
      kick_[0x7FFEA] = static_cast<uint8_t>(fix >> 8);
      kick_[0x7FFEB] = static_cast<uint8_t>(fix);
    }
    cd32_nvram_.assign(1024u, 0);
    if (!cfg_.cd32_nvram.empty()) {
      auto saved = load_file(cfg_.cd32_nvram);
      if (!saved.empty()) {
        size_t n = saved.size() < cd32_nvram_.size() ? saved.size() : cd32_nvram_.size();
        std::copy(saved.begin(), saved.begin() + n, cd32_nvram_.begin());
      }
    }
    if (cfg_.cd32_fmv) {
      cd32_fmv_rom_ = load_file("roms/cd32_fmv.rom");
      if (cd32_fmv_rom_.empty()) cd32_fmv_rom_ = load_file("../../../roms/cd32_fmv.rom");
      if (cd32_fmv_rom_.empty()) cd32_fmv_rom_.assign(256u * 1024u, 0xFF);
      cdtv_fmv_ram_.assign(512u * 1024u, 0);
      std::memset(cd32_fmv_regs_, 0, sizeof(cd32_fmv_regs_));
      cd32_fmv_regs_[0] = 0x04;   // C-Cube CL450 MPEG-1 Video Decoder ID high ($0450)
      cd32_fmv_regs_[1] = 0x50;   // C-Cube CL450 MPEG-1 Video Decoder ID low
      cd32_fmv_regs_[2] = 0x64;   // LSI Logic L64111 MPEG Audio Decoder ID high ($6411)
      cd32_fmv_regs_[3] = 0x11;   // LSI Logic L64111 MPEG Audio Decoder ID low
      cd32_fmv_regs_[4] = 0x81;   // Status: Bit 7=FMV Cartridge Present, Bit 0=CL450 Ready
      cd32_fmv_regs_[5] = 0x01;   // Control: Bit 0=Decoder Enabled
      cd32_fmv_regs_[16] = 0x64;  // LSI Logic L64111 MPEG Audio Decoder ID high at $B80050 ($6411)
      cd32_fmv_regs_[17] = 0x11;  // LSI Logic L64111 MPEG Audio Decoder ID low at $B80051
    } else {
      cd32_fmv_rom_.clear();
    }
  }
  if ((cfg_.cdtv || a570_active()) && ext_.empty()) {
    static const char* kCdtvOnlyCandidates[] = {
        "roms/cdtv_ext.rom", "roms/cdtv.rom", "roms/a570.rom",
        "../../../roms/cdtv_ext.rom", "../../../roms/cdtv.rom", "../../../roms/a570.rom",
    };
    static const char* kA570Candidates[] = {
        "roms/cdtv_ext.rom", "roms/a570.rom", "roms/cdtv.rom",
        "../../../roms/cdtv_ext.rom", "../../../roms/a570.rom", "../../../roms/cdtv.rom",
    };
    const char* const* list = cfg_.cdtv ? kCdtvOnlyCandidates : kA570Candidates;
    for (int i = 0; i < 6; ++i) {
      ext_ = load_file(list[i]);
      if (!ext_.empty()) { cfg_.ext_rom = list[i]; break; }
    }
  }
  if ((cfg_.cdtv || a570_active()) && ext_.size() == 256u * 1024u) {
    uint64_t sum = 0;
    for (size_t off = 0; off < ext_.size(); off += 4) {
      if (off == 0x3FFE8u) continue;
      uint32_t w = (static_cast<uint32_t>(ext_[off]) << 24) |
                   (static_cast<uint32_t>(ext_[off + 1]) << 16) |
                   (static_cast<uint32_t>(ext_[off + 2]) << 8) |
                   static_cast<uint32_t>(ext_[off + 3]);
      sum += w;
    }
    while (sum > 0xFFFFFFFFull) sum = (sum & 0xFFFFFFFFull) + (sum >> 32);
    uint32_t cur = (static_cast<uint32_t>(ext_[0x3FFE8]) << 24) |
                   (static_cast<uint32_t>(ext_[0x3FFE9]) << 16) |
                   (static_cast<uint32_t>(ext_[0x3FFEA]) << 8) |
                   static_cast<uint32_t>(ext_[0x3FFEB]);
    uint64_t total = sum + cur;
    while (total > 0xFFFFFFFFull) total = (total & 0xFFFFFFFFull) + (total >> 32);
    if (total != 0xFFFFFFFFull && cur == 0xFFFFFFFFu) {
      uint32_t fix = ~static_cast<uint32_t>(sum);
      ext_[0x3FFE8] = static_cast<uint8_t>(fix >> 24);
      ext_[0x3FFE9] = static_cast<uint8_t>(fix >> 16);
      ext_[0x3FFEA] = static_cast<uint8_t>(fix >> 8);
      ext_[0x3FFEB] = static_cast<uint8_t>(fix);
    }
  }
  if (cfg_.cdtv || a570_active()) {
    cdtv_sram_.assign(a570_active() ? 4096u : 2048u, 0);
    if (!cfg_.cdtv_sram.empty()) {
      auto saved = load_file(cfg_.cdtv_sram);
      if (!saved.empty()) {
        size_t n = saved.size() < cdtv_sram_.size() ? saved.size() : cdtv_sram_.size();
        std::copy(saved.begin(), saved.begin() + n, cdtv_sram_.begin());
      }
    }
    if (cfg_.cdtv && cfg_.cdtv_fmv) {
      cdtv_fmv_ram_.assign(512u * 1024u, 0);
      cdtv_fmv_regs_[0] = 0x01;  // FMV module present & ready
      cdtv_fmv_regs_[1] = 0xCD;  // Commodore CDTV-FMV signature
    }
  }
  if (cfg_.side != 0 && cfg_.side != 3) cfg_.gvp_ram_mb = 0;
  const bool want_a2630 = cfg_.a2630;
  // Determine Commodore SCSI controller mode:
  // 0=None, 1=A2090, 2=A2090A, 3=A2090B (A2000), 4=A2091, 5=A4091 (A3000/A4000).
  int scsi_ctrl_mode = cfg_.commodore_scsi_ctrl;
  if (scsi_ctrl_mode < 0 || scsi_ctrl_mode > 5) scsi_ctrl_mode = 0;
  const bool is_a2k_box = cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0;
  const bool is_a3k_a4k = cfg_.a3000 != 0 || cfg_.a4000 != 0;
  if (scsi_ctrl_mode == 3 && !is_a2k_box) scsi_ctrl_mode = 0;  // A2090B is A2000-range only
  if (scsi_ctrl_mode == 5 && !is_a3k_a4k) scsi_ctrl_mode = 0;  // A4091 is A3000/A4000-range only
  if ((scsi_ctrl_mode == 1 || scsi_ctrl_mode == 2 || scsi_ctrl_mode == 4) && !is_a2k_box && !is_a3k_a4k) {
    scsi_ctrl_mode = 0;
  }
  if (scsi_ctrl_mode == 0 && cfg_.a2090) {
    scsi_ctrl_mode = 4;  // Legacy cfg_.a2090 boolean compatibility
  }
  const bool want_a2090 = (scsi_ctrl_mode > 0);
  a2630_.reset(want_a2630);
  if (want_a2630 && cfg_.gvp_ram_mb > 4) cfg_.gvp_ram_mb = 4;  // 4 MB A2630 + 4 MB GVP = 8 MB Zorro II
  // Configure Zorro II Fast RAM expansion cards (A1000, A500, A1500/A2000/A2500/A3000, or A2091 RAM) and Commodore A2232 Serial
  uint32_t z2_kb = 0;
  uint16_t z2_manuf = 0x0202;
  uint8_t z2_prod = 0x0A;
  if (cfg_.a1000) {
    if (cfg_.a1000_fast_card == 1) {
      z2_kb = 2048; z2_manuf = 0x07E1; z2_prod = 0x01;  // Micron Amiga Memory 1000 2 MB Zorro II Fast RAM
    } else if (cfg_.a1000_fast_card == 2) {
      z2_kb = (cfg_.a1000_fast_kb == 1024 || cfg_.a1000_fast_kb == 1536 || cfg_.a1000_fast_kb == 2048 ||
               cfg_.a1000_fast_kb == 4096 || cfg_.a1000_fast_kb == 8192)
                  ? static_cast<uint32_t>(cfg_.a1000_fast_kb)
                  : 2048u;
      z2_manuf = 0x0404; z2_prod = 0x01;                // Commodore / Byte by Byte GargantuaRAM
    }
  } else if ((cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || cfg_.a3000 != 0 || cfg_.a4000 != 0 || busboard_provides_z2()) &&
             (cfg_.zorro2_ram_card != 0 || (cfg_.commodore_scsi_ctrl == 4 && cfg_.a2091_ram_kb > 0))) {
    if (cfg_.zorro2_ram_card == 1 && (cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || busboard_provides_z2())) {
      z2_kb = 2048; z2_manuf = 0x0202; z2_prod = 0x0A;  // Commodore A2052 2 MB Fast RAM
    } else if (cfg_.zorro2_ram_card == 2 && (cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || cfg_.a3000 != 0 || cfg_.a4000 != 0 || busboard_provides_z2())) {
      int mb = (cfg_.zorro2_ram_mb == 2 || cfg_.zorro2_ram_mb == 4 || cfg_.zorro2_ram_mb == 8) ? cfg_.zorro2_ram_mb : 2;
      z2_kb = static_cast<uint32_t>(mb) * 1024u;
      z2_manuf = 0x0202; z2_prod = 0x0A;                // Commodore A2058 2/4/8 MB Zorro II Fast RAM
    } else if (cfg_.commodore_scsi_ctrl == 4 && cfg_.a2091_ram_kb > 0) {
      // Commodore A2091 onboard Fast RAM (512 KB, 1 MB, or 2 MB, AutoConfig 514/10)
      if (cfg_.a2091_ram_kb != 512 && cfg_.a2091_ram_kb != 1024 && cfg_.a2091_ram_kb != 2048) {
        cfg_.a2091_ram_kb = 2048;
      }
      z2_kb = static_cast<uint32_t>(cfg_.a2091_ram_kb);
      z2_manuf = 0x0202;
      z2_prod = 0x0A;
    }
  } else if (!cfg_.a500_plus && !cfg_.a600 && !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32) {
    if (cfg_.a500_fast_card == 1) {
      z2_kb = 2048; z2_manuf = 0x07E1; z2_prod = 0x02;  // Micron A500 2 MB Fast RAM
    } else if (cfg_.a500_fast_card == 2) {
      int mb = (cfg_.exp8000_ram_mb == 2 || cfg_.exp8000_ram_mb == 4 || cfg_.exp8000_ram_mb == 8) ? cfg_.exp8000_ram_mb : 2;
      z2_kb = static_cast<uint32_t>(mb) * 1024u;
      z2_manuf = 0x0800; z2_prod = 0x01;                // PP&S EXP-8000+ 2/4/8 MB Fast RAM
    } else if (cfg_.net_card == static_cast<int>(NetworkCardId::CommodoreA560) && cfg_.net_a560_ram_kb > 0) {
      z2_kb = (cfg_.net_a560_ram_kb >= 1024) ? 1024u : 512u;
      z2_manuf = 0x0202; z2_prod = 0x0A;                // Commodore A560 0.5 / 1 MB RAM expansion
    }
  } else if (cfg_.a500_plus && cfg_.net_card == static_cast<int>(NetworkCardId::CommodoreA560) && cfg_.net_a560_ram_kb > 0) {
    z2_kb = (cfg_.net_a560_ram_kb >= 1024) ? 1024u : 512u;
    z2_manuf = 0x0202; z2_prod = 0x0A;
  } else if ((cfg_.a1200 || cfg_.walker) && cfg_.net_card == static_cast<int>(NetworkCardId::RmfQuickNet1200) && cfg_.net_qnet1200_ram_mb > 0) {
    int qmb = (cfg_.net_qnet1200_ram_mb == 2 || cfg_.net_qnet1200_ram_mb == 4 || cfg_.net_qnet1200_ram_mb == 8)
                  ? cfg_.net_qnet1200_ram_mb
                  : 4;
    z2_kb = static_cast<uint32_t>(qmb) * 1024u;
    z2_manuf = 2011u; z2_prod = 10u;
  } else if ((cfg_.a1200 || cfg_.walker) && micronik_z3i_active()) {
    // MicroniK A1200 Z-3i (6860) Busboard (AutoConfig 3855/1): optional 72-pin SIMM RAM (2, 4, or 8 MB)
    if (cfg_.micronik_z3i_ram_mb == 2 || cfg_.micronik_z3i_ram_mb == 4 || cfg_.micronik_z3i_ram_mb == 8) {
      z2_kb = static_cast<uint32_t>(cfg_.micronik_z3i_ram_mb) * 1024u;
    } else if (cfg_.micronik_z3i_ram_mb > 0) {
      cfg_.micronik_z3i_ram_mb = 4;
      z2_kb = 4096u;
    }
    z2_manuf = 3855u;
    z2_prod = 1u;
  } else if (pci_bus_.enabled() && pci_bus_.info() && cfg_.micronik_z3i_ram_mb > 0) {
    int bmb = (cfg_.micronik_z3i_ram_mb == 2 || cfg_.micronik_z3i_ram_mb == 4 || cfg_.micronik_z3i_ram_mb == 8)
                  ? cfg_.micronik_z3i_ram_mb
                  : 4;
    z2_kb = static_cast<uint32_t>(bmb) * 1024u;
    z2_manuf = pci_bus_.manuf_id() ? pci_bus_.manuf_id() : 3855u;
    z2_prod = pci_bus_.prod_id() ? pci_bus_.prod_id() : 1u;
  }
  if (scsi_exp_.enabled() && cfg_.scsi_card_ram_mb > 0 && z2_kb == 0) {
    int smb = (cfg_.scsi_card_ram_mb == 2 || cfg_.scsi_card_ram_mb == 4 || cfg_.scsi_card_ram_mb == 8)
                  ? cfg_.scsi_card_ram_mb
                  : 2;
    z2_kb = static_cast<uint32_t>(smb) * 1024u;
    z2_manuf = scsi_exp_.manuf_id() ? scsi_exp_.manuf_id() : 0x0202u;
    z2_prod = scsi_exp_.prod_id() ? scsi_exp_.prod_id() : 0x0Au;
  }
  if (ram_exp_.enabled()) {
    const uint8_t mt = ram_exp_.mem_type();
    if (mt == RamCard::kMemFastZ1 || mt == RamCard::kMemFastZ2 || mt == RamCard::kMemFast32) {
      const auto* rinf = ram_exp_.info();
      z2_kb = std::min<uint32_t>(8192u, ram_exp_.size_kb());
      z2_manuf = (rinf && rinf->manuf_id) ? rinf->manuf_id : 0x0202u;
      z2_prod = (rinf && rinf->prod_id) ? rinf->prod_id : 0x0Au;
    }
  }
  if (misc_proc_.enabled() && misc_proc_.ram_mb() > 0 && z2_kb == 0) {
    const auto* minf = misc_proc_.info();
    // Cards with Zorro II AutoConfig or 24-bit Fast RAM (ACA620, Apollo 620, Blizzard CDTV, CSA 1020,
    // E-Matrix 630, Hurricane 1000, Turbo Amiga 1000, Golem Turbo 1000, Phönix-Turbo II/IV, SX-32 Pro, A1200 trapdoor)
    uint32_t max_z2_kb = ((cfg_.a600 || cfg_.a1200) && !minf->pcmcia_conflict_above_4mb) ? 4096u : 8192u;
    z2_kb = std::min<uint32_t>(max_z2_kb, static_cast<uint32_t>(misc_proc_.ram_mb()) * 1024u);
    z2_manuf = (minf && minf->manuf_id) ? minf->manuf_id : 0x0202u;
    z2_prod = (minf && minf->prod_id) ? minf->prod_id : 0x0Au;
  }
  if (misc_exp_.enabled() && misc_exp_.default_ram_kb() > 0 && z2_kb == 0) {
    const auto* xinf = misc_exp_.info();
    z2_kb = std::min<uint32_t>(8192u, static_cast<uint32_t>(misc_exp_.default_ram_kb()));
    z2_manuf = (xinf && xinf->manuf_id) ? xinf->manuf_id : 0x0202u;
    z2_prod = (xinf && xinf->prod_id) ? xinf->prod_id : 0x0Au;
  }
  if (z2_kb > 0 && z2_kb / 1024 + static_cast<uint32_t>(cfg_.gvp_ram_mb) > 8) {
    cfg_.gvp_ram_mb = std::max(0, 8 - static_cast<int>((z2_kb + 1023) / 1024));
  }
  z2_ram_.reset(z2_kb > 0, z2_kb, z2_manuf, z2_prod);
  if (!usb_io_card_compatible(cfg_.usb_io_card)) {
    cfg_.usb_io_card = 0;
  }
  usb_io_.reset(cfg_.usb_io_card);
  if (usb_io_.is_usb() && !cfg_.usb_storage_path.empty()) {
    usb_io_.attach_usb_storage(cfg_.usb_storage_path);
  }
  if (cfg_.pc286 && cfg_.bridge_card == 0) {
    cfg_.bridge_card = 21;  // GVP PC 286
  }
  if (!bridge_card_compatible(cfg_.bridge_card)) {
    cfg_.bridge_card = 0;
  }
  bridge_.reset(cfg_.bridge_card, cfg_.pc_hd_path, cfg_.pc_host_folder, cfg_.pc_share_cdrom);
  if (bridge_.enabled() && cfg_.pc_hd_path.empty()) {
    cfg_.pc_hd_path = bridge_.hd_c_path();
  }
  if (!cfg_.amiga_host_folder.empty()) {
    std::string shared_hdf = "disks/amiga_host_shared.hdf";
    if (create_hdf_from_host_folder(cfg_.amiga_host_folder, shared_hdf, "HostShared", 20)) {
      if (cfg_.hdf.empty()) cfg_.hdf = shared_hdf;
      else if (cfg_.hd1.empty() || cfg_.hd1.find("amiga_host_shared.hdf") != std::string::npos) cfg_.hd1 = shared_hdf;
      else cfg_.scsi_hd1 = shared_hdf;
    }
  }
  open_hd_images();
  // The first launch with the AAA screen modes sets up the Workbench disk, before
  // any controller opens it.
  aaa_disk_ = {};
  if (aaa_patch_.applied) {
    if (!cfg_.scsi_hd0.empty() && !cfg_.scsi_hd0_ro) {
      aaa_disk_ = patch_workbench_disk_for_aaa(cfg_.scsi_hd0);
      if (aaa_disk_.workbench && aaa_patch_.large_disks) {
        const std::string message = format_new_workbench_partitions(cfg_.scsi_hd0);
        if (!message.empty()) aaa_disk_.message += "; " + message;
      }
    }
    if (!aaa_disk_.workbench && !cfg_.hdf.empty() && !cfg_.hd0_ro) {
      aaa_disk_ = patch_workbench_disk_for_aaa(cfg_.hdf);
    }
  }
  if (!aaa_patch_.applied && pc_share_.on()) {  // PC: on every other Amiga too
    if (!cfg_.scsi_hd0.empty() && !cfg_.scsi_hd0_ro) aaa_disk_ = add_pc_share_to_disk(cfg_.scsi_hd0);
    if (!aaa_disk_.workbench && !cfg_.hdf.empty() && !cfg_.hd0_ro) aaa_disk_ = add_pc_share_to_disk(cfg_.hdf);
  }
  for (const auto& message : {aaa_patch_.message, aaa_disk_.message}) {
    if (!message.empty()) note("AAA: " + message + "\n");
  }
  // Automount the 80 MB FFS-formatted work.hdf (mounted as WORK:) on HD1 for all HD models when HD1 is empty.
  if (!cfg_.no_work_disk && !cfg_.cd32 && !cfg_.cdtv && cfg_.hd1.empty() && cfg_.scsi_hd1.empty()) {
    const std::string& boot_hd = !cfg_.hdf.empty() ? cfg_.hdf : cfg_.scsi_hd0;
    if (!boot_hd.empty()) {
      std::error_code ec;
      uint64_t bsz = std::filesystem::file_size(boot_hd, ec);
      if (ec && boot_hd.rfind("../../../", 0) != 0) {
        bsz = std::filesystem::file_size("../../../" + boot_hd, ec);
      }
      if (!ec && bsz >= 1024ull * 1024ull) {
        cfg_.hd1 = ensure_work_hdf();
      }
    }
  }
  if (pistorm_active()) {
    std::string sd_img = cfg_.pistorm_sd_path;
    if (sd_img.empty()) {
      sd_img = "disks/pistorm_rpi3aplus_sdcard.img";
      if (load_file("disks/wb13.adf").empty() && !load_file("../../../disks/wb13.adf").empty()) {
        sd_img = "../../../disks/pistorm_rpi3aplus_sdcard.img";
      }
      create_pistorm_rpi_sdcard_img(sd_img);
    }
    rpi_direct_.reset(sd_img);
    if (misc_proc_.is_pistorm() && cfg_.scsi_hd0.empty() && cfg_.hdf.empty()) {
      std::string pi_hdf = "disks/pistorm_official_tools.hdf";
      if (load_file(pi_hdf).empty() && !load_file("../../../" + pi_hdf).empty()) {
        pi_hdf = "../../../" + pi_hdf;
      }
      cfg_.scsi_hd0 = pi_hdf;
    }
  }
  const bool want_a2232 = (cfg_.a2232 || cfg_.usb_io_card == 17) &&
                          (cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || cfg_.a3000 != 0 || cfg_.a4000 != 0 || micronik_z3i_active());
  a2232_.set_output_file(cfg_.a2232_out_file);
  a2232_.set_input_file(cfg_.a2232_in_file);
  a2232_.reset(want_a2232);
  mo_drive_.set_enabled(cfg_.a3000 != 0 || cfg_.a2500 != 0);
  if (!cfg_.mo_path.empty()) mo_drive_.attach(cfg_.mo_path, cfg_.mo_ro);
  a3000_scsi_.set_mo(&mo_drive_);
  std::vector<uint8_t> scsi_ctrl_rom;
  if (cfg_.commodore_scsi_ctrl >= 2 && cfg_.commodore_scsi_ctrl <= 5) {
    const char* rfile = (cfg_.commodore_scsi_ctrl == 2) ? "roms/a2090a.rom"
                      : (cfg_.commodore_scsi_ctrl == 3) ? "roms/a2090b.rom"
                      : (cfg_.commodore_scsi_ctrl == 4) ? "roms/a2091.rom"
                                                        : "roms/a4091.rom";
    scsi_ctrl_rom = load_file(rfile);
    if (scsi_ctrl_rom.empty()) scsi_ctrl_rom = load_file(std::string("../../../") + rfile);
  }
  a2090_.reset_mode(scsi_ctrl_mode, std::move(scsi_ctrl_rom));
  if (want_a2090) {
    a2090_.set_target_handler([this](uint8_t target, const uint8_t* cdb, int cdb_len,
                                     const uint8_t* dout, size_t dlen, std::vector<uint8_t>& din) -> uint8_t {
      if ((target == 0 || target == 1) && gvp_.target_attached(target))
        return gvp_.exec_target_cdb(target, cdb, cdb_len, dout, dlen, din);
      if (target == 2 && cdrom_on_a4091() && gvp_.cdrom_drive_present()) return gvp_.exec_cdrom_cdb(cdb, cdb_len, din);
      if (target == 2 && mo_drive_.enabled()) return mo_drive_.exec_cdb(cdb, cdb_len, dout, dlen, din);
      if (target == 4 && a3000_scsi_.tape().attached()) return a3000_scsi_.tape().exec_cdb(cdb, cdb_len, dout, dlen, din);
      return 0xFF;
    });
    a2090_.set_dma_callbacks([this](uint32_t addr) { return read8(addr); },
                             [this](uint32_t addr, uint8_t v) { write8(addr, v); });
    gvp_.set_large_disks(aaa_patch_.large_disks);
    a2090_.set_disk_port([this](int unit) { return unit < 2 && gvp_.target_size64(unit) > 0; },
                         [this](int unit, uint32_t io) { scsi_disk_transfer(unit, io); });
  }
  if (cfg_.a3000 != 0) {
    if (cfg_.a3000 == 4 && cfg_.gvp_ram_mb == 0 && z2_kb == 0) cfg_.gvp_ram_mb = 4;
    gvp_.set_enabled(true);
    gvp_.set_ram_mb(cfg_.gvp_ram_mb);
    install_boot_rom();
    const std::string& s0 = !cfg_.scsi_hd0.empty() ? cfg_.scsi_hd0 : cfg_.hdf;
    const bool r0 = !cfg_.scsi_hd0.empty() ? cfg_.scsi_hd0_ro : cfg_.hd0_ro;
    const std::string& s1 = !cfg_.scsi_hd1.empty() ? cfg_.scsi_hd1 : cfg_.hd1;
    const bool r1 = !cfg_.scsi_hd1.empty() ? cfg_.scsi_hd1_ro : cfg_.hd1_ro;
    if (!s0.empty()) attach_gvp_hdf(gvp_, 0, s0, r0);
    if (!s1.empty()) attach_gvp_hdf(gvp_, 1, s1, r1);
    cfg_.cdrom_enabled = true;
    a3000_scsi_.reset(true);
    if (cfg_.a3000 == 4) {
      a3000_scsi_.tape().attach(cfg_.tape_path.empty() ? "disks/a3000ux_tape.tap" : cfg_.tape_path);
    }
    tiga_.reset(cfg_.a3000 == 4 && cfg_.tiga);
  } else if (cfg_.a2500 != 0) {
    gvp_.set_enabled(true);
    gvp_.set_ram_mb(cfg_.gvp_ram_mb);
    install_boot_rom();
    const std::string& s0 = !cfg_.scsi_hd0.empty() ? cfg_.scsi_hd0 : cfg_.hdf;
    const bool r0 = !cfg_.scsi_hd0.empty() ? cfg_.scsi_hd0_ro : cfg_.hd0_ro;
    const std::string& s1 = !cfg_.scsi_hd1.empty() ? cfg_.scsi_hd1 : cfg_.hd1;
    const bool r1 = !cfg_.scsi_hd1.empty() ? cfg_.scsi_hd1_ro : cfg_.hd1_ro;
    if (!s0.empty()) attach_gvp_hdf(gvp_, 0, s0, r0);
    if (!s1.empty()) attach_gvp_hdf(gvp_, 1, s1, r1);
    if (cfg_.a2500 == 3) {
      a3000_scsi_.tape().attach(cfg_.tape_path.empty() ? "disks/a2500ux_tape.tap" : cfg_.tape_path);
    }
  } else if (a570_active()) {
    gvp_.set_enabled(true);
    gvp_.set_ram_mb(cfg_.a570_ram_2mb ? 2 : 0);
    cfg_.cdrom_enabled = true;
    if (cfg_.a570_scsi) {
      const std::string& s0 = !cfg_.scsi_hd0.empty() ? cfg_.scsi_hd0 : cfg_.hdf;
      const bool r0 = !cfg_.scsi_hd0.empty() ? cfg_.scsi_hd0_ro : cfg_.hd0_ro;
      const std::string& s1 = !cfg_.scsi_hd1.empty() ? cfg_.scsi_hd1 : cfg_.hd1;
      const bool r1 = !cfg_.scsi_hd1.empty() ? cfg_.scsi_hd1_ro : cfg_.hd1_ro;
      if (!s0.empty()) attach_gvp_hdf(gvp_, 0, s0, r0);
      if (!s1.empty()) attach_gvp_hdf(gvp_, 1, s1, r1);
    }
  } else if (cfg_.cdtv) {
    gvp_.set_enabled(true);
    gvp_.set_ram_mb(0);
    cfg_.cdrom_enabled = true;
    if (cfg_.cdtv_scsi) {
      const std::string& s0 = !cfg_.scsi_hd0.empty() ? cfg_.scsi_hd0 : cfg_.hdf;
      const bool r0 = !cfg_.scsi_hd0.empty() ? cfg_.scsi_hd0_ro : cfg_.hd0_ro;
      const std::string& s1 = !cfg_.scsi_hd1.empty() ? cfg_.scsi_hd1 : cfg_.hd1;
      const bool r1 = !cfg_.scsi_hd1.empty() ? cfg_.scsi_hd1_ro : cfg_.hd1_ro;
      if (!s0.empty()) attach_gvp_hdf(gvp_, 0, s0, r0);
      if (!s1.empty()) attach_gvp_hdf(gvp_, 1, s1, r1);
    }
  } else if (cfg_.cd32) {
    // Amiga CD32 uses Akiko ($B80000) for CD-ROM DMA; no Zorro II GVP/DMAC board at $E80000.
    // When DCE SX-32 Pro (misc_proc_card == 20) or PiStorm32-CD32 (219) is installed, attach hard drives!
    gvp_.set_enabled(misc_proc_.is_pistorm());
    gvp_.set_ram_mb(0);
    cfg_.cdrom_enabled = true;
    if (misc_proc_.is_pistorm() && !cfg_.scsi_hd0.empty()) {
      install_boot_rom();
      attach_gvp_hdf(gvp_, 0, cfg_.scsi_hd0, cfg_.scsi_hd0_ro);
    }
    if (misc_proc_.has_ide() || misc_exp_.enables_ide()) {
      if (!cfg_.hdf.empty()) attach_ide(0, cfg_.hdf, cfg_.hd0_ro);
      if (!cfg_.hd1.empty()) attach_ide(1, cfg_.hd1, cfg_.hd1_ro);
    }
  } else if (cfg_.a4000 != 0) {
    // Amiga 4000 range: internal IDE controller ($DD2020) for HD0/HD1 + Fat Gary / Ramsey ($DE0000).
    // When an A4000 SCSI accelerator (G-Force 040, GVP 4060, CyberStorm Mk I/II/III/PPC, Apollo 4040/4060),
    // Commodore SCSI controller (A2090/A2090A/A2091/A4091), or A4000T SCSI is active, enable SCSI for scsi_hd0 / scsi_hd1.
    const bool want_a4000_scsi = (cfg_.accel_scsi_enabled &&
                                  (accel_has_scsi() || !cfg_.scsi_hd0.empty() || !cfg_.scsi_hd1.empty())) ||
                                 want_a2090;
    // GVP remains the disk backend for A4091, but the GVP Zorro board itself
    // must stay off when the Commodore controller is the SCSI card.
    gvp_.set_enabled(want_a4000_scsi && !want_a2090);
    gvp_.set_ram_mb(0);
    if (want_a4000_scsi) {
      if (!want_a2090) install_boot_rom();
      if (!cfg_.scsi_hd0.empty()) attach_gvp_hdf(gvp_, 0, cfg_.scsi_hd0, cfg_.scsi_hd0_ro);
      if (!cfg_.scsi_hd1.empty()) attach_gvp_hdf(gvp_, 1, cfg_.scsi_hd1, cfg_.scsi_hd1_ro);
    }
    a3000_scsi_.reset(true);
    if (!cfg_.hdf.empty()) attach_ide(0, cfg_.hdf, cfg_.hd0_ro);
    if (!cfg_.hd1.empty()) attach_ide(1, cfg_.hd1, cfg_.hd1_ro);
  } else if (gayle_active()) {
    // On Amiga 600 and Amiga 1200, HD0 and HD1 use the shared internal Gayle IDE controller ($DA0000).
    // If an A1200 SCSI accelerator (Blizzard PPC, Blizzard SCSI Kit IV, CSA Twelve Gauge, Apollo SCSI, etc.)
    // or MicroniK A1200 Z-3i (123.device) is active on A1200, enable SCSI for scsi_hd0/scsi_hd1.
    const bool want_a1200_scsi = cfg_.a1200 &&
                                 (((cfg_.a1200_accel == 2 || accel_has_scsi()) && cfg_.accel_scsi_enabled &&
                                   (!cfg_.scsi_hd0.empty() || !cfg_.scsi_hd1.empty())) ||
                                  (cfg_.micronik_z3i && cfg_.micronik_z3i_scsi));
    gvp_.set_enabled(want_a1200_scsi);
    gvp_.set_ram_mb(0);
    if (want_a1200_scsi) {
      install_boot_rom();
      if (!cfg_.scsi_hd0.empty()) attach_gvp_hdf(gvp_, 0, cfg_.scsi_hd0, cfg_.scsi_hd0_ro);
      if (!cfg_.scsi_hd1.empty()) attach_gvp_hdf(gvp_, 1, cfg_.scsi_hd1, cfg_.scsi_hd1_ro);
    }
    if (!cfg_.hdf.empty()) attach_ide(0, cfg_.hdf, cfg_.hd0_ro);
    if (!cfg_.hd1.empty()) attach_ide(1, cfg_.hd1, cfg_.hd1_ro);
  } else {
    const bool scsi_hdd_ctrl = scsi_exp_.enabled() && !scsi_exp_.is_pure_floppy_adapter();
    bool gvp_on = (cfg_.side != 2) || want_a2090 || scsi_hdd_ctrl || misc_proc_.is_pistorm();
    gvp_.set_enabled(gvp_on);
    gvp_.set_ram_mb(cfg_.gvp_ram_mb);
    install_boot_rom();
    const std::string& s0 = !cfg_.scsi_hd0.empty() ? cfg_.scsi_hd0 : cfg_.hdf;
    const bool r0 = !cfg_.scsi_hd0.empty() ? cfg_.scsi_hd0_ro : cfg_.hd0_ro;
    const std::string& s1 = !cfg_.scsi_hd1.empty() ? cfg_.scsi_hd1 : cfg_.hd1;
    const bool r1 = !cfg_.scsi_hd1.empty() ? cfg_.scsi_hd1_ro : cfg_.hd1_ro;
    if ((cfg_.side == 0 || cfg_.side == 1 || want_a2090 || scsi_hdd_ctrl || misc_proc_.is_pistorm()) && !s0.empty()) {
      attach_gvp_hdf(gvp_, 0, s0, r0);
    }
    if ((cfg_.side == 0 || cfg_.side == 1 || want_a2090 || scsi_hdd_ctrl || misc_proc_.is_pistorm()) && !s1.empty()) {
      attach_gvp_hdf(gvp_, 1, s1, r1);
    }
    if (misc_proc_.has_ide() || misc_exp_.enables_ide()) {
      if (!cfg_.hdf.empty()) attach_ide(0, cfg_.hdf, cfg_.hd0_ro);
      if (!cfg_.hd1.empty()) attach_ide(1, cfg_.hd1, cfg_.hd1_ro);
    }
  }
  if (cdrom_supported() && (gvp_.enabled() || cfg_.cd32 || cdrom_on_a4091()) && (cfg_.cdrom_enabled || !cfg_.cdrom.empty())) {
    gvp_.set_cdrom_drive_present(true);
    if (!cfg_.cdrom.empty()) {
      CdRomImage cd;
      if (load_cdrom_image(cfg_.cdrom, cd)) {
        gvp_.insert_cdrom(std::move(cd), true);
        if (cfg_.cd32) akiko_disc_changed_ = true;
      }
    }
  } else {
    gvp_.set_cdrom_drive_present(false);
  }
  if (bridge_.enabled()) {
    bridge_.set_cdrom_info(cdrom_inserted(), cdrom_volume_id(), cfg_.cdrom);
  }
  if (!cfg_.a600) cfg_.a600_accel = 0;
  if (!cfg_.a1200) cfg_.a1200_accel = 0;
  if (cfg_.cpu_mhz != 14 && cfg_.cpu_mhz != 28 && !jit_speed()) cfg_.cpu_mhz = 7;
  auto valid_ram_mb = [](int mb) {
    return mb == 0 || mb == 1 || mb == 2 || mb == 4 || mb == 8 || mb == 16 || mb == 32 || mb == 64 || mb == 128;
  };
  auto mhz_to_div = [](int mhz, bool is_060) {
    if (mhz >= 66) return 22;
    if (mhz >= 60) return 20;
    if (mhz >= 50) return is_060 ? 18 : 16;
    if (mhz >= 40) return 16;
    if (mhz >= 33) return 14;
    if (mhz >= 28) return 11;
    return is_060 ? 14 : 10;
  };
  std::string accel_rom_file;
  std::string accel_rom_sig;
  if (cfg_.a4000 != 0) {
    if (cfg_.a4000_accel == 1) {  // Apollo Vampire 4080 / V4 (68080 Viper: AMMX + FPU + MMU @ 80 MHz)
      if (cfg_.a4000_accel_ram_mb != 16 && cfg_.a4000_accel_ram_mb != 32 &&
          cfg_.a4000_accel_ram_mb != 64 && cfg_.a4000_accel_ram_mb != 128) {
        cfg_.a4000_accel_ram_mb = 32;
      }
      local_.assign(static_cast<size_t>(cfg_.a4000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = 24;
    } else if (cfg_.a4000_accel == 2) {  // Commodore A3640 (MC68040 @ 25 MHz, 0 MB card RAM)
      cfg_.a4000_accel_ram_mb = 0;
      cfg_.a4000_accel_mhz = 25;
      local_.clear();
      base_fast_div_ = 10;
    } else if (cfg_.a4000_accel == 3) {  // Apollo 4040 (MC68040 @ 40 MHz + 16/32/64/128 MB Fast RAM)
      if (cfg_.a4000_accel_ram_mb != 16 && cfg_.a4000_accel_ram_mb != 32 &&
          cfg_.a4000_accel_ram_mb != 64 && cfg_.a4000_accel_ram_mb != 128) {
        cfg_.a4000_accel_ram_mb = 32;
      }
      local_.assign(static_cast<size_t>(cfg_.a4000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = 16;
    } else if (cfg_.a4000_accel == 4) {  // Apollo 4060 (MC68060 @ 50 MHz + 16/32/64/128 MB Fast RAM)
      if (cfg_.a4000_accel_ram_mb != 16 && cfg_.a4000_accel_ram_mb != 32 &&
          cfg_.a4000_accel_ram_mb != 64 && cfg_.a4000_accel_ram_mb != 128) {
        cfg_.a4000_accel_ram_mb = 32;
      }
      local_.assign(static_cast<size_t>(cfg_.a4000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = 18;
    } else if (cfg_.a4000_accel == 5) {  // GVP G-Force 040 / 4040 (MC68040 @ 25/28/33/40 MHz, 0..64 MB RAM + Fast SCSI-II)
      if (cfg_.a4000_accel_mhz != 25 && cfg_.a4000_accel_mhz != 28 && cfg_.a4000_accel_mhz != 33 && cfg_.a4000_accel_mhz != 40)
        cfg_.a4000_accel_mhz = 33;
      if (!valid_ram_mb(cfg_.a4000_accel_ram_mb) || cfg_.a4000_accel_ram_mb > 64) cfg_.a4000_accel_ram_mb = 16;
      local_.assign(static_cast<size_t>(cfg_.a4000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a4000_accel_mhz, false);
      accel_rom_file = "roms/gvp_4040.rom";
      accel_rom_sig = "GVP G-Force 040 (4040) gvpscsi.device v4.15";
    } else if (cfg_.a4000_accel == 6) {  // GVP 4060 / T-Rex II (MC68040/060 @ 33/40/50/60/66 MHz, 0..128 MB RAM + Fast DMA SCSI-II)
      if (cfg_.a4000_accel_mhz != 25 && cfg_.a4000_accel_mhz != 33 && cfg_.a4000_accel_mhz != 40 &&
          cfg_.a4000_accel_mhz != 50 && cfg_.a4000_accel_mhz != 60 && cfg_.a4000_accel_mhz != 66)
        cfg_.a4000_accel_mhz = 50;
      if (!valid_ram_mb(cfg_.a4000_accel_ram_mb)) cfg_.a4000_accel_ram_mb = 32;
      local_.assign(static_cast<size_t>(cfg_.a4000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a4000_accel_mhz, cfg_.cstorm_68k_type != 0);
      accel_rom_file = "roms/gvp_4060.rom";
      accel_rom_sig = "GVP 4060 T-Rex II gvpscsi.device v4.15";
    } else if (cfg_.a4000_accel == 7) {  // Phase 5 Blizzard 4030 (MC68030 + 68882 @ 25/33/40/50 MHz)
      if (cfg_.a4000_accel_mhz != 25 && cfg_.a4000_accel_mhz != 33 && cfg_.a4000_accel_mhz != 40 && cfg_.a4000_accel_mhz != 50)
        cfg_.a4000_accel_mhz = 50;
      if (!valid_ram_mb(cfg_.a4000_accel_ram_mb)) cfg_.a4000_accel_ram_mb = 0;
      local_.assign(static_cast<size_t>(cfg_.a4000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a4000_accel_mhz, false);
      accel_rom_file = "roms/blizzard_4030.rom";
      accel_rom_sig = "Phase 5 Blizzard 4030 68030/50MHz MapROM";
    } else if (cfg_.a4000_accel == 8) {  // Phase 5 CyberStorm Mk I (MC68040/060 @ 25/33/40/50/60/66 MHz, 0..128 MB RAM + Fast SCSI-II)
      if (cfg_.a4000_accel_mhz != 25 && cfg_.a4000_accel_mhz != 33 && cfg_.a4000_accel_mhz != 40 &&
          cfg_.a4000_accel_mhz != 50 && cfg_.a4000_accel_mhz != 60 && cfg_.a4000_accel_mhz != 66)
        cfg_.a4000_accel_mhz = 50;
      if (!valid_ram_mb(cfg_.a4000_accel_ram_mb)) cfg_.a4000_accel_ram_mb = 32;
      local_.assign(static_cast<size_t>(cfg_.a4000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a4000_accel_mhz, cfg_.cstorm_68k_type != 0);
      accel_rom_file = "roms/cyberstorm_mk1.rom";
      accel_rom_sig = "Phase 5 CyberStorm Mk I cybscsi.device";
    } else if (cfg_.a4000_accel == 9) {  // Phase 5 CyberStorm Mk II (MC68040/060 @ 25/33/40/50/60/66 MHz, 0..128 MB FlashROM + SCSI-II)
      if (cfg_.a4000_accel_mhz != 25 && cfg_.a4000_accel_mhz != 33 && cfg_.a4000_accel_mhz != 40 &&
          cfg_.a4000_accel_mhz != 50 && cfg_.a4000_accel_mhz != 60 && cfg_.a4000_accel_mhz != 66)
        cfg_.a4000_accel_mhz = 50;
      if (!valid_ram_mb(cfg_.a4000_accel_ram_mb)) cfg_.a4000_accel_ram_mb = 32;
      local_.assign(static_cast<size_t>(cfg_.a4000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a4000_accel_mhz, cfg_.cstorm_68k_type != 0);
      accel_rom_file = "roms/cyberstorm_mk2.rom";
      accel_rom_sig = "Phase 5 CyberStorm Mk II FlashROM cybscsi.device";
    } else if (cfg_.a4000_accel == 10) {  // Phase 5 CyberStorm Mk III (MC68060 @ 50/60/66 MHz, 0..128 MB 64-bit RAM + Ultra Wide SCSI + CVPPC)
      if (cfg_.a4000_accel_mhz != 50 && cfg_.a4000_accel_mhz != 60 && cfg_.a4000_accel_mhz != 66 &&
          cfg_.a4000_accel_mhz != 40 && cfg_.a4000_accel_mhz != 33)
        cfg_.a4000_accel_mhz = 50;
      if (!valid_ram_mb(cfg_.a4000_accel_ram_mb)) cfg_.a4000_accel_ram_mb = 64;
      local_.assign(static_cast<size_t>(cfg_.a4000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a4000_accel_mhz, true);
      accel_rom_file = "roms/cyberstorm_mk3.rom";
      accel_rom_sig = "Phase 5 CyberStorm Mk III Symbios 53C770 UW-SCSI cybppc.device";
    } else if (cfg_.a4000_accel == 11) {  // Phase 5 CyberStorm PPC (MC68040/060 + PowerPC 604e @ 150/180/200/233 MHz, 0..128 MB RAM + UW-SCSI + CVPPC)
      if (cfg_.a4000_accel_mhz != 25 && cfg_.a4000_accel_mhz != 33 && cfg_.a4000_accel_mhz != 40 &&
          cfg_.a4000_accel_mhz != 50 && cfg_.a4000_accel_mhz != 60 && cfg_.a4000_accel_mhz != 66)
        cfg_.a4000_accel_mhz = 50;
      if (cfg_.ppc_mhz != 150 && cfg_.ppc_mhz != 180 && cfg_.ppc_mhz != 200 && cfg_.ppc_mhz != 233)
        cfg_.ppc_mhz = 200;
      if (!valid_ram_mb(cfg_.a4000_accel_ram_mb)) cfg_.a4000_accel_ram_mb = 64;
      local_.assign(static_cast<size_t>(cfg_.a4000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a4000_accel_mhz, cfg_.cstorm_68k_type != 0);
      accel_rom_file = "roms/cyberstorm_ppc.rom";
      accel_rom_sig = "Phase 5 CyberStorm PPC 604e ppc.library cybppc.device";
    } else if (cfg_.a4000_accel == 12) {  // Commodore A3630 / A3400 (MC68030 + 68882 @ 25 MHz, 0 MB card RAM)
      cfg_.a4000_accel_mhz = 25;
      cfg_.a4000_accel_ram_mb = 0;
      local_.clear();
      base_fast_div_ = 7;
    } else if (cfg_.a4000_accel == 13) {  // Quikpak / Eagle 060 (MC68060 @ 50/56.75/60/66 MHz, up to 128 MB EDO RAM)
      if (cfg_.a4000_accel_mhz < 40 || cfg_.a4000_accel_mhz > 66) cfg_.a4000_accel_mhz = 56;
      if (!valid_ram_mb(cfg_.a4000_accel_ram_mb) || cfg_.a4000_accel_ram_mb == 0) cfg_.a4000_accel_ram_mb = 64;
      local_.assign(static_cast<size_t>(cfg_.a4000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a4000_accel_mhz, true);
    } else if (cfg_.a4000_accel == 14) {  // Hardital PowerChanger 040 (MC68040 @ 28/33/40 MHz, 0 MB card RAM)
      if (cfg_.a4000_accel_mhz != 28 && cfg_.a4000_accel_mhz != 33 && cfg_.a4000_accel_mhz != 40)
        cfg_.a4000_accel_mhz = 28;
      cfg_.a4000_accel_ram_mb = 0;
      local_.clear();
      base_fast_div_ = mhz_to_div(cfg_.a4000_accel_mhz, false);
    } else if (cfg_.a4000_accel == 15 || cfg_.a4000_accel == 17) {  // Phase 5 PowerUp Developer Board / Prototype (PPC 603e/604e @ 150 MHz + 68040/060)
      if (cfg_.a4000_accel_mhz != 25 && cfg_.a4000_accel_mhz != 50) cfg_.a4000_accel_mhz = 50;
      if (cfg_.ppc_mhz != 150 && cfg_.ppc_mhz != 180 && cfg_.ppc_mhz != 200 && cfg_.ppc_mhz != 233)
        cfg_.ppc_mhz = 150;
      if (!valid_ram_mb(cfg_.a4000_accel_ram_mb) || cfg_.a4000_accel_ram_mb == 0) cfg_.a4000_accel_ram_mb = 64;
      local_.assign(static_cast<size_t>(cfg_.a4000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a4000_accel_mhz, cfg_.cstorm_68k_type != 0);
      accel_rom_file = "roms/cyberstorm_ppc.rom";
      accel_rom_sig = "Phase 5 PowerUp Developer Board ppc.library cyb2scsi.device";
    } else if (cfg_.a4000_accel == 16) {  // Phase 5 PowerUp Early Prototype (PPC 604 @ 66 MHz + MC68030 @ 25 MHz)
      cfg_.a4000_accel_mhz = 25;
      cfg_.a4000_accel_ram_mb = 0;
      local_.clear();
      base_fast_div_ = 7;
    } else if (cfg_.a4000_accel == 18) {  // Sonnet QuadDoubler 50 / Doubler 4000 (MC68040 @ 50 MHz)
      cfg_.a4000_accel_mhz = 50;
      cfg_.a4000_accel_ram_mb = 0;
      local_.clear();
      base_fast_div_ = 16;
    } else if (cfg_.a4000_accel == 19) {  // MacroSystem Warp Engine 4028/4033/4040 (MC68040 @ 28/33/40 MHz + up to 128 MB RAM + Fast SCSI-2)
      if (cfg_.a4000_accel_mhz != 28 && cfg_.a4000_accel_mhz != 33 && cfg_.a4000_accel_mhz != 40)
        cfg_.a4000_accel_mhz = 40;
      if (!valid_ram_mb(cfg_.a4000_accel_ram_mb) || cfg_.a4000_accel_ram_mb == 0) cfg_.a4000_accel_ram_mb = 64;
      local_.assign(static_cast<size_t>(cfg_.a4000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a4000_accel_mhz, false);
      accel_rom_file = "roms/accelerator/WarpEngine_4040.rom";
      accel_rom_sig = "MacroSystem Warp Engine 4040 warpdrive.device";
    } else if (cfg_.a4000_accel == 20) {  // RCS Management X-Calibur (MC68040 @ 25/33 MHz + up to 128 MB 64-bit Burst RAM)
      if (cfg_.a4000_accel_mhz != 25 && cfg_.a4000_accel_mhz != 33) cfg_.a4000_accel_mhz = 33;
      if (!valid_ram_mb(cfg_.a4000_accel_ram_mb) || cfg_.a4000_accel_ram_mb == 0) cfg_.a4000_accel_ram_mb = 64;
      local_.assign(static_cast<size_t>(cfg_.a4000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a4000_accel_mhz, false);
    } else {
      local_.clear();
      base_fast_div_ = (cfg_.a4000 >= 2) ? 10 : 7;  // A4000/040 & A4000T @ 25 MHz 040; A4000/030 @ 25 MHz 030
    }
  } else if (cfg_.a3000 != 0) {
    if (cfg_.a3000_accel == 1) {  // GVP G-Force 040 (MC68040 @ 25/28/33/40 MHz, 0..64 MB 32-bit Fast RAM)
      if (cfg_.a3000_accel_mhz != 25 && cfg_.a3000_accel_mhz != 28 && cfg_.a3000_accel_mhz != 33 && cfg_.a3000_accel_mhz != 40)
        cfg_.a3000_accel_mhz = 28;
      if (!valid_ram_mb(cfg_.a3000_accel_ram_mb) || cfg_.a3000_accel_ram_mb > 64) {
        cfg_.a3000_accel_ram_mb = 4;
      }
      if (cfg_.a3000_accel_ram_mb > 0) {
        local_.assign(static_cast<size_t>(cfg_.a3000_accel_ram_mb) * 1024u * 1024u, 0);
      }
      base_fast_div_ = mhz_to_div(cfg_.a3000_accel_mhz, false);
      accel_rom_file = "roms/gvp_4040.rom";
      accel_rom_sig = "GVP G-Force 040 gvpscsi.device v4.15";
    } else if (cfg_.a3000_accel == 2) {  // Apollo 3040 (MC68040 @ 28/33/40 MHz, 4/8/16/32 MB RAM + Slow SCSI)
      if (cfg_.a3000_accel_mhz != 28 && cfg_.a3000_accel_mhz != 33 && cfg_.a3000_accel_mhz != 40)
        cfg_.a3000_accel_mhz = 40;
      if (cfg_.a3000_accel_ram_mb != 4 && cfg_.a3000_accel_ram_mb != 8 &&
          cfg_.a3000_accel_ram_mb != 16 && cfg_.a3000_accel_ram_mb != 32) {
        cfg_.a3000_accel_ram_mb = 8;
      }
      local_.assign(static_cast<size_t>(cfg_.a3000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = (cfg_.a3000_accel_mhz >= 40) ? 16 : (cfg_.a3000_accel_mhz >= 33 ? 14 : 11);
    } else if (cfg_.a3000_accel == 3) {  // Apollo 3060 (MC68060 @ 50/60 MHz, 4/8/16/32 MB RAM + Slow SCSI)
      if (cfg_.a3000_accel_mhz != 50 && cfg_.a3000_accel_mhz != 60) cfg_.a3000_accel_mhz = 50;
      if (cfg_.a3000_accel_ram_mb != 4 && cfg_.a3000_accel_ram_mb != 8 &&
          cfg_.a3000_accel_ram_mb != 16 && cfg_.a3000_accel_ram_mb != 32) {
        cfg_.a3000_accel_ram_mb = 16;
      }
      local_.assign(static_cast<size_t>(cfg_.a3000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = (cfg_.a3000_accel_mhz >= 60) ? 20 : 18;
    } else if (cfg_.a3000_accel == 4) {  // Commodore A3640 (MC68LC040 @ 25 MHz, no FPU, no card RAM)
      cfg_.a3000_accel_mhz = 25;
      cfg_.a3000_accel_ram_mb = 0;
      local_.clear();
      base_fast_div_ = 10;
    } else if (cfg_.a3000_accel == 5) {  // Apollo Viper 68080 (AMMX + FPU + MMU @ 80 MHz, 32 MB Fast RAM)
      cfg_.a3000_accel_mhz = 80;
      if (cfg_.a3000_accel_ram_mb != 16 && cfg_.a3000_accel_ram_mb != 32) cfg_.a3000_accel_ram_mb = 32;
      local_.assign(static_cast<size_t>(cfg_.a3000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = 24;
    } else if (cfg_.a3000_accel == 6) {  // Phase 5 Blizzard 4030 (MC68030 + 68882 @ 25/33/40/50 MHz)
      if (cfg_.a3000_accel_mhz != 25 && cfg_.a3000_accel_mhz != 33 && cfg_.a3000_accel_mhz != 40 && cfg_.a3000_accel_mhz != 50)
        cfg_.a3000_accel_mhz = 50;
      if (!valid_ram_mb(cfg_.a3000_accel_ram_mb)) cfg_.a3000_accel_ram_mb = 0;
      local_.assign(static_cast<size_t>(cfg_.a3000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a3000_accel_mhz, false);
      accel_rom_file = "roms/blizzard_4030.rom";
      accel_rom_sig = "Phase 5 Blizzard 4030 68030/50MHz MapROM";
    } else if (cfg_.a3000_accel == 7) {  // Phase 5 CyberStorm Mk II (MC68040/060 @ 25/33/40/50/60/66 MHz, 0..128 MB RAM + SCSI-II)
      if (cfg_.a3000_accel_mhz != 25 && cfg_.a3000_accel_mhz != 33 && cfg_.a3000_accel_mhz != 40 &&
          cfg_.a3000_accel_mhz != 50 && cfg_.a3000_accel_mhz != 60 && cfg_.a3000_accel_mhz != 66)
        cfg_.a3000_accel_mhz = 50;
      if (!valid_ram_mb(cfg_.a3000_accel_ram_mb)) cfg_.a3000_accel_ram_mb = 32;
      local_.assign(static_cast<size_t>(cfg_.a3000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a3000_accel_mhz, cfg_.cstorm_68k_type != 0);
      accel_rom_file = "roms/cyberstorm_mk2.rom";
      accel_rom_sig = "Phase 5 CyberStorm Mk II FlashROM cybscsi.device";
    } else if (cfg_.a3000_accel == 8) {  // Phase 5 CyberStorm Mk III (MC68060 @ 50/60/66 MHz, 0..128 MB 64-bit RAM + UW-SCSI + CVPPC)
      if (cfg_.a3000_accel_mhz != 50 && cfg_.a3000_accel_mhz != 60 && cfg_.a3000_accel_mhz != 66 &&
          cfg_.a3000_accel_mhz != 40 && cfg_.a3000_accel_mhz != 33)
        cfg_.a3000_accel_mhz = 50;
      if (!valid_ram_mb(cfg_.a3000_accel_ram_mb)) cfg_.a3000_accel_ram_mb = 64;
      local_.assign(static_cast<size_t>(cfg_.a3000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a3000_accel_mhz, true);
      accel_rom_file = "roms/cyberstorm_mk3.rom";
      accel_rom_sig = "Phase 5 CyberStorm Mk III Symbios 53C770 UW-SCSI cybppc.device";
    } else if (cfg_.a3000_accel == 9) {  // Phase 5 CyberStorm PPC (MC68040/060 + PowerPC 604e @ 150/180/200/233 MHz, 0..128 MB RAM + UW-SCSI + CVPPC)
      if (cfg_.a3000_accel_mhz != 25 && cfg_.a3000_accel_mhz != 33 && cfg_.a3000_accel_mhz != 40 &&
          cfg_.a3000_accel_mhz != 50 && cfg_.a3000_accel_mhz != 60 && cfg_.a3000_accel_mhz != 66)
        cfg_.a3000_accel_mhz = 50;
      if (cfg_.ppc_mhz != 150 && cfg_.ppc_mhz != 180 && cfg_.ppc_mhz != 200 && cfg_.ppc_mhz != 233)
        cfg_.ppc_mhz = 200;
      if (!valid_ram_mb(cfg_.a3000_accel_ram_mb)) cfg_.a3000_accel_ram_mb = 64;
      local_.assign(static_cast<size_t>(cfg_.a3000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a3000_accel_mhz, cfg_.cstorm_68k_type != 0);
      accel_rom_file = "roms/cyberstorm_ppc.rom";
      accel_rom_sig = "Phase 5 CyberStorm PPC 604e ppc.library cybppc.device";
    } else if (cfg_.a3000_accel == 10) {  // Hardital PowerChanger 040 (MC68040 @ 28/33/40 MHz, 0 MB card RAM)
      if (cfg_.a3000_accel_mhz != 28 && cfg_.a3000_accel_mhz != 33 && cfg_.a3000_accel_mhz != 40)
        cfg_.a3000_accel_mhz = 28;
      cfg_.a3000_accel_ram_mb = 0;
      local_.clear();
      base_fast_div_ = mhz_to_div(cfg_.a3000_accel_mhz, false);
    } else if (cfg_.a3000_accel == 11) {  // MacroSystem Warp Engine 3028/3033/3040 (MC68040 @ 28/33/40 MHz + 0..128 MB RAM + NCR 53C710 SCSI-2)
      if (cfg_.a3000_accel_mhz != 28 && cfg_.a3000_accel_mhz != 33 && cfg_.a3000_accel_mhz != 40)
        cfg_.a3000_accel_mhz = 40;
      if (!valid_ram_mb(cfg_.a3000_accel_ram_mb)) cfg_.a3000_accel_ram_mb = 32;
      local_.assign(static_cast<size_t>(cfg_.a3000_accel_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.a3000_accel_mhz, false);
      accel_rom_file = "roms/accelerator/WarpEngine_v1.0.rom";
      accel_rom_sig = "MacroSystem Warp Engine 3040 warpdrive.device";
    } else if (cfg_.a3000_accel == 12) {  // PP&S Mercury 040 (MC68040 @ 28/33/35 MHz + up to 32 MB 32-bit Fast RAM)
      if (cfg_.a3000_accel_mhz != 28 && cfg_.a3000_accel_mhz != 33 && cfg_.a3000_accel_mhz != 35 && cfg_.a3000_accel_mhz != 40)
        cfg_.a3000_accel_mhz = 33;
      if (!valid_ram_mb(cfg_.a3000_accel_ram_mb) || cfg_.a3000_accel_ram_mb > 32) cfg_.a3000_accel_ram_mb = 16;
      if (cfg_.a3000_accel_ram_mb > 0) {
        local_.assign(static_cast<size_t>(cfg_.a3000_accel_ram_mb) * 1024u * 1024u, 0);
      }
      base_fast_div_ = mhz_to_div(cfg_.a3000_accel_mhz, false);
      accel_rom_file = "roms/accelerator/PPS_Mercury_v2.40.rom";
      accel_rom_sig = "PP&S Mercury 040 v2.40";
    } else if (cfg_.a3000_accel == 13) {  // PP&S A3000/040 (MC68040 @ 25 MHz synchronous, 0 MB card RAM)
      cfg_.a3000_accel_mhz = 25;
      cfg_.a3000_accel_ram_mb = 0;
      local_.clear();
      base_fast_div_ = 10;
    } else {
      base_fast_div_ = (cfg_.a3000 == 3 || cfg_.a3000_mhz >= 33) ? 14 : (cfg_.a3000_mhz >= 25 ? 7 : 4);
    }
  } else if (cfg_.walker) {
    cfg_.a530_ram_mb = 0;
    base_fast_div_ = (cfg_.walker_cpu_mhz >= 40) ? 11 : 9;  // 33 MHz MC68030FE33B or 40 MHz MC68EC030
  } else if (cfg_.a1200 || cfg_.cd32) {
    cfg_.a530_ram_mb = 0;
    if (cfg_.a1200 && cfg_.a1200_accel == 1) {  // Vampire 1200 V2: Apollo Core 68080 (AMMX + FPU + MMU) @ 80 MHz
      if (cfg_.a1200_vampire_ram_mb != 16 && cfg_.a1200_vampire_ram_mb != 32 &&
          cfg_.a1200_vampire_ram_mb != 64 && cfg_.a1200_vampire_ram_mb != 128) {
        cfg_.a1200_vampire_ram_mb = 32;
      }
      local_.assign(static_cast<size_t>(cfg_.a1200_vampire_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = 24;
    } else if (cfg_.a1200 && cfg_.a1200_accel == 2) {
      // Phase 5 Blizzard PPC: PowerPC 603e (160/200/240/250 MHz) + 68LC040/68040/68060 + 4..256 MB Fast RAM + Fast SCSI-II
      if (cfg_.blizzppc_68k_type < 0 || cfg_.blizzppc_68k_type > 2) cfg_.blizzppc_68k_type = 1;
      if (cfg_.blizzppc_ppc_mhz != 160 && cfg_.blizzppc_ppc_mhz != 200 &&
          cfg_.blizzppc_ppc_mhz != 240 && cfg_.blizzppc_ppc_mhz != 250) {
        cfg_.blizzppc_ppc_mhz = 200;
      }
      if (cfg_.blizzppc_68k_mhz != 25 && cfg_.blizzppc_68k_mhz != 33 && cfg_.blizzppc_68k_mhz != 40 &&
          cfg_.blizzppc_68k_mhz != 50 && cfg_.blizzppc_68k_mhz != 60 && cfg_.blizzppc_68k_mhz != 66) {
        cfg_.blizzppc_68k_mhz = (cfg_.blizzppc_68k_type == 2) ? 50 : (cfg_.blizzppc_68k_type == 0 ? 25 : 40);
      }
      if (cfg_.a1200_vampire_ram_mb != 4 && cfg_.a1200_vampire_ram_mb != 8 &&
          cfg_.a1200_vampire_ram_mb != 16 && cfg_.a1200_vampire_ram_mb != 32 &&
          cfg_.a1200_vampire_ram_mb != 64 && cfg_.a1200_vampire_ram_mb != 128 &&
          cfg_.a1200_vampire_ram_mb != 256) {
        cfg_.a1200_vampire_ram_mb = 64;
      }
      local_.assign(static_cast<size_t>(cfg_.a1200_vampire_ram_mb) * 1024u * 1024u, 0);
      base_fast_div_ = mhz_to_div(cfg_.blizzppc_68k_mhz, cfg_.blizzppc_68k_type == 2);
      accel_rom_file = (cfg_.blizzppc_68k_type == 2) ? "roms/blizzard_ppc.rom" : "roms/blizzard_ppc_040.rom";
      accel_rom_sig = "Phase 5 Blizzard PPC 603e v44.71 ppc.library blizzppc.device";
    } else {
      if (cfg_.a1200 && cfg_.net_card == static_cast<int>(NetworkCardId::RmfQuickNet1200) &&
          cfg_.net_qnet1200_ram_mb > 0) {
        int qmb = (cfg_.net_qnet1200_ram_mb == 2 || cfg_.net_qnet1200_ram_mb == 4 || cfg_.net_qnet1200_ram_mb == 8)
                      ? cfg_.net_qnet1200_ram_mb
                      : 4;
        local_.assign(static_cast<size_t>(qmb) * 1024u * 1024u, 0);
      } else if ((cfg_.a1200 || cfg_.cd32) && ram_exp_.enabled() && ram_exp_.mem_type() == RamCard::kMemFast32) {
        local_.assign(static_cast<size_t>(ram_exp_.size_kb()) * 1024u, 0);
      }
      base_fast_div_ = 4;  // 68EC020 @ 14.18 MHz
    }
  } else if (cfg_.a2500 != 0) {
    local_.assign((cfg_.a2500_cpu == 1 ? 4u : 2u) * 1024u * 1024u, 0);
    base_fast_div_ = (cfg_.a2500_cpu == 1) ? 7 : 4;
    accel_rom_file = (cfg_.a2500_cpu == 1) ? "roms/a2630.rom" : "roms/a2620.rom";
    accel_rom_sig = (cfg_.a2500_cpu == 1) ? "Commodore A2630 Rev 07" : "Commodore A2620 Rev 02";
  } else if (cfg_.a600 && cfg_.a600_accel == 1) {  // Apollo A620: 68020 @ 25 MHz + 68882 @ 25 MHz
    cfg_.side = 2;
    cfg_.a530_ram_mb = 0;
    if (cfg_.a620_ram_mb != 1 && cfg_.a620_ram_mb != 2 && cfg_.a620_ram_mb != 4 && cfg_.a620_ram_mb != 8)
      cfg_.a620_ram_mb = 4;
    local_.assign(static_cast<size_t>(cfg_.a620_ram_mb) * 1024 * 1024, 0);
    base_fast_div_ = 7;
    accel_rom_file = "roms/accelerator/Apollo_630_v561.bin";
    accel_rom_sig = "ACT Apollo 620/630 v5.61";
  } else if (cfg_.a600 && cfg_.a600_accel == 2) {  // Apollo A630 (Viper 630): 68030 MMU + 68882 @ 33/50 MHz
    cfg_.side = 2;
    cfg_.a530_ram_mb = 0;
    if (cfg_.a630_ram_mb != 4 && cfg_.a630_ram_mb != 8 && cfg_.a630_ram_mb != 16 && cfg_.a630_ram_mb != 32)
      cfg_.a630_ram_mb = 4;
    if (cfg_.a630_mhz != 33 && cfg_.a630_mhz != 50) cfg_.a630_mhz = 50;
    local_.assign(static_cast<size_t>(cfg_.a630_ram_mb) * 1024 * 1024, 0);
    base_fast_div_ = (cfg_.a630_mhz >= 50) ? 14 : 9;
    accel_rom_file = "roms/accelerator/Apollo_630_v561.bin";
    accel_rom_sig = "ACT Apollo 630 v5.61";
  } else if (cfg_.a600 && cfg_.a600_accel == 3) {  // Apollo Viper 68080: 68080 (AMMX + FPU + MMU) @ 80 MHz
    cfg_.side = 2;
    cfg_.a530_ram_mb = 0;
    if (cfg_.a630_ram_mb != 16 && cfg_.a630_ram_mb != 32) cfg_.a630_ram_mb = 32;
    local_.assign(static_cast<size_t>(cfg_.a630_ram_mb) * 1024 * 1024, 0);
    base_fast_div_ = 24;
  } else if (cfg_.side == 1) {
    cfg_.gvp_ram_mb = 0;
    if (cfg_.a530_ram_mb != 0 && cfg_.a530_ram_mb != 1 && cfg_.a530_ram_mb != 2 && cfg_.a530_ram_mb != 4 &&
        cfg_.a530_ram_mb != 8)
      cfg_.a530_ram_mb = 4;
    local_.assign(static_cast<size_t>(cfg_.a530_ram_mb) * 1024 * 1024, 0);
    if (cfg_.ec030_mhz != 25 && cfg_.ec030_mhz != 33 && cfg_.ec030_mhz != 40 && cfg_.ec030_mhz != 50)
      cfg_.ec030_mhz = 40;
    base_fast_div_ = (cfg_.ec030_mhz >= 50) ? 14 : (cfg_.ec030_mhz >= 40) ? 11 : (cfg_.ec030_mhz >= 33) ? 9 : 7;
  } else {
    cfg_.a530_ram_mb = 0;
    base_fast_div_ = 2;
  }
  if (misc_proc_.enabled()) {
    if (misc_proc_.ram_mb() > 0) {
      local_.assign(static_cast<size_t>(misc_proc_.ram_mb()) * 1024u * 1024u, 0);
    }
    int mm = misc_proc_.mhz();
    int mdiv = (mm >= 50) ? 16 : (mm >= 40 ? 14 : (mm >= 30 ? 10 : (mm >= 25 ? 7 : (mm >= 14 ? 4 : 2))));
    if (mdiv > base_fast_div_) base_fast_div_ = mdiv;
    if (misc_proc_.card_id() == 5 || misc_proc_.card_id() == 6 || misc_proc_.card_id() == 23) {
      accel_rom_file = "roms/accelerator/Apollo_630_v561.bin";
      accel_rom_sig = "ACT Apollo 620/630 v5.61";
    } else if (misc_proc_.card_id() == 102) {
      accel_rom_file = "drivers/Twelve_Gauge_U62.bin";
      accel_rom_sig = "CSA Twelve Gauge csascsi.device U62";
    } else if (misc_proc_.card_id() == 130) {
      accel_rom_file = "roms/blizzard_ppc.rom";
      accel_rom_sig = "Phase 5 Blizzard PPC 603e v44.71 ppc.library blizzppc.device";
    } else if (misc_proc_.card_id() == 182) {
      accel_rom_file = "drivers/InMate-12.BIN";
      accel_rom_sig = "Spirit Technology InMate v1.2 U14 inmate.device";
    } else if (misc_proc_.is_pistorm()) {
      accel_rom_file = "roms/piscsi.rom";
      accel_rom_sig = "PiStorm / Emu68 RPi 3A+ 2GB brcm-sdhc.device pi-scsi.device wifipi.device";
    }
  }
  if (cfg_.cdtv && cfg_.cdtv_scsi && accel_rom_file.empty()) {
    accel_rom_file = "roms/cdtv_scsi.rom";
    accel_rom_sig = "Commodore CDTV-SCSI (A570-SCSI) scsi.device v35.19";
  }
  accel_rom_.clear();
  if (!accel_rom_file.empty()) {
    accel_rom_ = load_file(accel_rom_file);
    if (accel_rom_.empty()) accel_rom_ = load_file("../../../" + accel_rom_file);
    if (accel_rom_.empty()) {
      accel_rom_.assign(65536u, 0xFF);
      accel_rom_[0] = 'P';
      accel_rom_[1] = '5';
      accel_rom_[2] = 'F';
      accel_rom_[3] = 'W';
      accel_rom_[4] = 0x4E;  // RTS
      accel_rom_[5] = 0x75;
      for (size_t i = 0; i < accel_rom_sig.size() && 16u + i < accel_rom_.size(); ++i) {
        accel_rom_[16u + i] = static_cast<uint8_t>(accel_rom_sig[i]);
      }
      if (16u + accel_rom_sig.size() < accel_rom_.size()) accel_rom_[16u + accel_rom_sig.size()] = 0;
    }
  }
  const bool want_blizz_ppc = (cfg_.a1200 && (cfg_.a1200_accel == 2 || cfg_.misc_proc_card == 115 || cfg_.misc_proc_card == 130));
  const bool want_a4k_ppc = (cfg_.a4000 != 0) &&
                            (cfg_.a4000_accel == 11 || cfg_.a4000_accel == 15 ||
                             cfg_.a4000_accel == 16 || cfg_.a4000_accel == 17 ||
                             cfg_.misc_proc_card == 166 || cfg_.misc_proc_card == 171 ||
                             cfg_.misc_proc_card == 172 || cfg_.misc_proc_card == 173);
  const bool want_ppc = (cfg_.a3000 != 0 && (cfg_.a3000_accel == 9 || cfg_.misc_proc_card == 166)) ||
                        want_a4k_ppc ||
                        want_blizz_ppc;
  ppc_.set_bus_callbacks([this](uint32_t a) { return read8(a); },
                         [this](uint32_t a, uint8_t v) { write8(a, v); });
  ppc_.reset(want_ppc, want_blizz_ppc ? cfg_.blizzppc_ppc_mhz : cfg_.ppc_mhz, want_blizz_ppc);
  saga_plane_ptr_ = 0;
  saga_vidmode_ = 0;
  saga_modulo_ = 0;
  saga_clut_latch_ = 0;
  saga_hpixel_ = 0;
  saga_vpixel_ = 0;
  std::fill(std::begin(saga_timing_), std::end(saga_timing_), uint16_t{0});
  saga_spr_x_ = 0x3FFFu;
  saga_spr_y_ = 0x3FFFu;
  saga_spr_clut_[0] = 0xFFFFFFFFu;
  saga_spr_clut_[1] = 0xFF000000u;
  saga_spr_clut_[2] = 0xFF888888u;
  std::fill(std::begin(saga_spr_bits_), std::end(saga_spr_bits_), uint32_t{0});
  const bool explicit_v4_rtg = (cfg_.rtg_card == static_cast<int>(RtgCardId::ApolloVampireV4Saga));
  if (saga_active() && cfg_.rtg_card == 0) {
    cfg_.rtg_card = static_cast<int>(RtgCardId::ApolloVampireV4Saga);
  }
  if (misc_proc_.is_pistorm() && cfg_.rtg_card == 0) {
    cfg_.rtg_card = static_cast<int>(RtgCardId::PiStormVideoCore);
  }
  if (!rtg_card_compatible(cfg_.rtg_card)) {
    cfg_.rtg_card = 0;
  }
  if (explicit_v4_rtg && cfg_.rtg_card == static_cast<int>(RtgCardId::ApolloVampireV4Saga)) {
    // Apollo Vampire V4 Super AGA (SAGA) replicates the Vampire V4 Standalone / Firebird / Icedrake / Manticore:
    // - Upgrades CPU to Apollo Core 68080 (AMMX + FPU + MMU @ 80 MHz)
    // - Upgrades chipset to full Super AGA (SAGA) with 2 MB Chip RAM and 128 MB 64-bit Fast RAM
    chipset_.ecs = true;
    chipset_.aga = true;
    if (chip_.size() < 2u * 1024u * 1024u) {
      chip_.resize(2u * 1024u * 1024u, 0);
    }
    if (local_.size() < 128u * 1024u * 1024u) {
      local_.assign(128u * 1024u * 1024u, 0);
    }
    if (base_fast_div_ < 24) base_fast_div_ = 24;
  }
  std::vector<uint8_t> rtg_rom;
  if (const auto* rinf = RtgCard::card_info(cfg_.rtg_card); rinf && rinf->rom_file && rinf->rom_file[0] != '\0') {
    rtg_rom = load_file(rinf->rom_file);
    if (rtg_rom.empty()) rtg_rom = load_file(std::string("../../../") + rinf->rom_file);
  }
  const bool has_z3_bus = (cfg_.a3000 != 0 || cfg_.a4000 != 0 || busboard_provides_z3());
  const bool rtg_z3 = has_z3_bus || (cfg_.rtg_card == static_cast<int>(RtgCardId::WinUaeGfx) && !cpu_24bit_bus());
  rtg_.reset(cfg_.rtg_card, cfg_.rtg_vram_mb, rtg_z3, std::move(rtg_rom));
  const bool want_cvppc = (cybervision_supported() && (cfg_.cybervision_ppc || (cfg_.secondary_exp_flags & 0x04u) != 0)) ||
                          cfg_.rtg_card == static_cast<int>(RtgCardId::Phase5CyberVisionPpc) ||
                          cfg_.rtg_card == static_cast<int>(RtgCardId::Phase5BlizzardVisionPpc);
  cvppc_.reset(want_cvppc);
  if (!net_card_compatible(cfg_.net_card)) {
    cfg_.net_card = 0;
  }
  std::vector<uint8_t> net_rom;
  if (const auto* ninf = NetworkCard::card_info(cfg_.net_card); ninf && ninf->rom_file && ninf->rom_file[0] != '\0') {
    net_rom = load_file(ninf->rom_file);
    if (net_rom.empty()) net_rom = load_file(std::string("../../../") + ninf->rom_file);
  }
  net_.reset(cfg_.net_card, has_z3_bus, cfg_.net_a2065_emu, std::move(net_rom));
  bsdsocket_.reset(cfg_.bsdsocket);
  if (cfg_.pegasos2 != 0) {
    Pegasos2System::Config pcfg;
    pcfg.g4 = (cfg_.pegasos2 == 2);
    pcfg.ram_mb = cfg_.pegasos2_ram_mb;
    pcfg.radeon_9250 = cfg_.pegasos2_radeon9250;
    pcfg.firmware_rom = cfg_.pegasos2_rom;
    pcfg.ide_path[0] = cfg_.hdf;
    pcfg.ide_path[1] = cfg_.hd1;
    pcfg.ide_path[2] = cfg_.cdrom;
    pcfg.ide_path[3] = cfg_.scsi_hd1;
    pcfg.ide_is_cd[0] = false;
    pcfg.ide_is_cd[1] = false;
    pcfg.ide_is_cd[2] = true;
    pcfg.ide_is_cd[3] = false;
    pcfg.floppy_path = cfg_.df0;
    pcfg.serial_out_file = cfg_.pegasos2_serial_out;
    pcfg.serial_in_file = cfg_.pegasos2_serial_in;
    pcfg.bsdsocket_bridge = cfg_.bsdsocket;
    pegasos2_.reset(pcfg, cfg_.printer ? print_sink_ : nullptr);
  }
  if (cfg_.sam460 != 0) {
    Sam460System::Config scfg;
    scfg.is_cr = (cfg_.sam460 == 2);
    scfg.cpu_mhz = cfg_.sam460_cpu_mhz;
    scfg.ram_mb = 2048;
    scfg.gfx_mode = cfg_.sam460_gfx;
    scfg.envy24ht_pcie1 = cfg_.sam460_envy24ht || scfg.is_cr;
    scfg.sata_pci_card = cfg_.sam460_sata_card;
    scfg.uboot_rom = cfg_.sam460_uboot_rom;
    scfg.host_hd_folder = cfg_.sam460_hd_folder.empty() ? "AmigaOne" : cfg_.sam460_hd_folder;
    scfg.hdf_hd1 = cfg_.hdf;
    scfg.hdf_hd2 = cfg_.hd1;
    scfg.cdrom_iso = cfg_.cdrom;
    scfg.serial_out_file = cfg_.sam460_serial_out;
    scfg.serial_in_file = cfg_.sam460_serial_in;
    scfg.bsdsocket_bridge = cfg_.bsdsocket;
    sam460_.reset(scfg, cfg_.printer ? print_sink_ : nullptr);
  }
  if (!audio_card_compatible(cfg_.audio_card)) {
    cfg_.audio_card = 0;
  }
  audio_exp_.reset(cfg_.audio_card, cfg_.audio_sampler_source, cfg_.audio_gain_pct);
  update_cpu_speed();
  if (cfg_.cd32 || cfg_.cdtv) {
    cfg_.drives = 1;
  } else {
    if (cfg_.drives < 1) cfg_.drives = 1;
    if (cfg_.drives > 4) cfg_.drives = 4;
  }
  df_[0].set_external(cfg_.cdtv || cfg_.cd32);
  df_[1].set_external(!cfg_.a1500);
  for (int i = 2; i < 4; ++i) df_[i].set_external(true);
  for (int i = 0; i < 4; ++i)
    df_[i].set_hd_capable((cfg_.a3000 != 0 && cfg_.a3000 != 5) || cfg_.a4000 != 0 || cfg_.hd_floppy);
  df_enabled_[0] = cfg_.df0_enabled;
  df_enabled_[1] = !cfg_.cd32 && !cfg_.cdtv && (cfg_.drives >= 2) && cfg_.df1_enabled;
  df_enabled_[2] = !cfg_.cd32 && !cfg_.cdtv && (cfg_.drives >= 3);
  df_enabled_[3] = !cfg_.cd32 && !cfg_.cdtv && (cfg_.drives >= 4);
  const std::string* dfs[4] = {&cfg_.df0, &cfg_.df1, &cfg_.df2, &cfg_.df3};
  const bool prot[4] = {cfg_.df0_protect, cfg_.df1_protect, cfg_.df2_protect, cfg_.df3_protect};
  for (int i = 0; i < 4; ++i) {
    if (!dfs[i]->empty()) {
      if (scsi_exp_.is_catweasel() && i < 2) {
        mount_catweasel_disk(i, *dfs[i], prot[i]);
      } else {
        auto raw = load_file(*dfs[i]);
        if (raw.size() != 901120u && raw.size() != 1802240u) {
          CatweaselDiskInfo cwi;
          if (load_catweasel_disk_image(*dfs[i], cwi) && !cwi.amiga_adf_image.empty()) {
            raw = std::move(cwi.amiga_adf_image);
          }
        }
        df_[i].insert(std::move(raw), prot[i], true);
      }
    }
  }
  if (gayle_active()) {
    std::string flash_path = cfg_.pcmcia_flash.empty() ? "pcmcia_flash.bin" : cfg_.pcmcia_flash;
    pcmcia_.configure(static_cast<PcmciaType>(cfg_.pcmcia_type), cfg_.pcmcia_size_mb, flash_path, pcmcia_usable());
  } else {
    pcmcia_.configure(PcmciaType::None, 2, "", false);
  }
  reset();
}

Machine::~Machine() {
  if ((cfg_.cdtv || a570_active()) && !cfg_.cdtv_sram.empty()) save_sram();
  if (cfg_.cd32 && !cfg_.cd32_nvram.empty()) save_cd32_nvram();
  pcmcia_.save_flash();
  a3000_scsi_.tape().save();
}

bool Machine::save_sram() const {
  if ((!cfg_.cdtv && !a570_active()) || cfg_.cdtv_sram.empty() || cdtv_sram_.empty()) return false;
  std::ofstream out(cfg_.cdtv_sram, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  out.write(reinterpret_cast<const char*>(cdtv_sram_.data()), static_cast<std::streamsize>(cdtv_sram_.size()));
  return out.good();
}

bool Machine::save_cd32_nvram() const {
  if (!cfg_.cd32 || cfg_.cd32_nvram.empty() || cd32_nvram_.empty()) return false;
  std::ofstream out(cfg_.cd32_nvram, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  out.write(reinterpret_cast<const char*>(cd32_nvram_.data()), static_cast<std::streamsize>(cd32_nvram_.size()));
  return out.good();
}

bool Machine::cdtv_kick13_valid() const {
  if (kick_.size() != 256 * 1024) return false;
  uint16_t hdr = static_cast<uint16_t>((static_cast<uint16_t>(kick_[0]) << 8) | kick_[1]);
  uint16_t ver = static_cast<uint16_t>((static_cast<uint16_t>(kick_[12]) << 8) | kick_[13]);
  return hdr == 0x1111u && ver == 34u;
}

// From here on the configuration names disks that can be read and written in place.
void Machine::open_hd_images() {
  hd_image_error_.clear();
  for (std::string* path : {&cfg_.hdf, &cfg_.hd1, &cfg_.scsi_hd0, &cfg_.scsi_hd1}) {
    *path = open_hd_image_noted(*path);
  }
  settle_hard_disks(cfg_);
}

std::string Machine::open_hd_image_noted(const std::string& path) {
  const HdImage image = open_hd_image(path);
  if (!image.message.empty()) note("disk: " + image.message + "\n");
  if (image.failed) hd_image_error_ += (hd_image_error_.empty() ? "" : "\n") + image.message;
  return image.path;
}

void Machine::note(const std::string& s) {
  if (log_.size() < 200000) log_ += s;
}

bool Machine::overlay_on() const {
  // Gary sees the OVL pin. The CIA pin is pulled high while it is an input,
  // which is the reset state (DDRA = 0), so the ROM is visible at $000000.
  // Driving the pin low (DDRA bit 0 = output and PRA bit 0 = 0) drops the overlay.
  // On the Amiga Walker prototype, Toni XC4013 FPGA register $01000010 bit 1 also
  // holds /OVL active at cold reset ($000000FF) until Exec 43.4 writes $0000008D.
  bool driving = (cia_a_.ddra() & 1) != 0;
  bool pin = driving ? ((cia_a_.pra() & 1) != 0) : true;
  if (cfg_.walker && (toni_sysctrl_ & 0x02u) != 0) pin = true;
  return pin;
}

uint8_t Machine::a1000_rom_read8(uint32_t addr) const {
  if (addr < 0xFC0000) {
    // $000000..$1FFFFF (OVL=1) and $F80000..$FBFFFF read Bootstrap ROM until WCS is locked.
    if (!wcs_locked_ && !a1000_boot_.empty()) {
      return a1000_boot_[addr & (a1000_boot_.size() - 1)];
    }
  }
  return wcs_.empty() ? 0 : wcs_[addr & 0x3FFFF];
}

void Machine::refresh_cia_ports() {
  // Active-low disk and fire inputs on CIA-A PRA (HRM / 8520 port A).
  auto drive = [&](Floppy& f, bool selected) {
    uint8_t pins = 0xFF;
    if (!selected) return pins;
    if (f.ready()) pins = static_cast<uint8_t>(pins & ~0x20);
    if (f.track0()) pins = static_cast<uint8_t>(pins & ~0x10);
    if (f.write_protected()) pins = static_cast<uint8_t>(pins & ~0x08);
    if (f.change_latched() || !f.inserted()) pins = static_cast<uint8_t>(pins & ~0x04);
    return pins;
  };
  bool sel[4] = {(cia_b_.prb() & 0x08) == 0, (cia_b_.prb() & 0x10) == 0, (cia_b_.prb() & 0x20) == 0,
                 (cia_b_.prb() & 0x40) == 0};
  if (scsi_exp_.is_shuffle() && df_[1].inserted() && !df_[0].inserted()) {
    std::swap(sel[0], sel[1]);  // ICD Shuffle Board (Even CIA socket) reroutes DF0: to external DF1:
  }
  bool motor = (cia_b_.prb() & 0x80) == 0;
  int side = (cia_b_.prb() & 0x04) ? 0 : 1;
  for (int i = 0; i < 4; ++i) {
    bool on = df_enabled_[i] && sel[i];
    bool was_motor = df_[i].motor_on();
    df_[i].set_cia_lines(on, motor);
    df_[i].set_side(side);
    if (!was_motor && df_[i].motor_on() && df_[i].inserted()) {
      if (floppy_turbo_frames_ < 100) floppy_turbo_frames_ = 100;
    }
  }
  uint8_t disk = 0x3C;
  for (int i = 0; i < 4; ++i) {
    if (df_enabled_[i] && sel[i]) {
      disk = drive(df_[i], true);
      break;
    }
  }
  uint8_t fire = 0xC0;
  if (lmb_) fire = static_cast<uint8_t>(fire & ~0x40);
  if (joy_fire_) fire = static_cast<uint8_t>(fire & ~0x80);
  if (misc_exp_.is_smart_port()) {
    if (misc_exp_.smartport_buttons(0) & 0x01u) fire = static_cast<uint8_t>(fire & ~0x40);
    if (misc_exp_.smartport_buttons(1) & 0x01u) fire = static_cast<uint8_t>(fire & ~0x80);
    if (misc_exp_.smartport_dual_trigger() && (misc_exp_.smartport_buttons(1) & 0x02u)) {
      fire = static_cast<uint8_t>(fire & ~0x40);  // Dual-port trigger maps secondary trigger to Port 0 Fire 1
    }
  }
  cia_a_.pa_input = static_cast<uint8_t>(0x03 | (disk & 0x3C) | fire);
  // CIA-B PA0 BUSY, PA1 POUT, PA2 SEL. A ready printer holds BUSY and POUT
  // low and SEL high (HRM parallel connector). While a byte is being taken,
  // BUSY is high until /ACK.
  uint8_t bpa = static_cast<uint8_t>(cia_b_.pa_input & ~0x07);
  if (!cfg_.printer) bpa = static_cast<uint8_t>(bpa | 0x01);  // offline: BUSY, not selected
  else {
    if (printer_busy_) bpa = static_cast<uint8_t>(bpa | 0x01);
    bpa = static_cast<uint8_t>(bpa | 0x04);  // SEL
  }
  cia_b_.pa_input = bpa;
}

void Machine::install_boot_rom() {
  if (cdtv_dmac()) {
    gvp_.load_rom({});
    return;
  }
  const std::string& chosen = (cfg_.side == 1 && !cfg_.a530_rom.empty()) ? cfg_.a530_rom : cfg_.boot_rom;
  if (!chosen.empty()) {
    auto rom = load_file(chosen);
    if (!rom.empty()) {
      gvp_.load_rom(std::move(rom));
      return;
    }
    note("boot ROM not found, trying Guru/GVP ROMs\n");
  }
  static const char* kDefaultBootRoms[] = {
      "roms/guru/gururomgvp.bin",
      "../../../roms/guru/gururomgvp.bin",
      "roms/gvp/gvpscsi4.bin",
      "../../../roms/gvp/gvpscsi4.bin",
  };
  for (const char* candidate : kDefaultBootRoms) {
    auto rom = load_file(candidate);
    if (!rom.empty()) {
      gvp_.load_rom(std::move(rom));
      return;
    }
  }
  gvp_.load_rom(std::vector<uint8_t>(kFallbackRom, kFallbackRom + kFallbackRomSize));
}

void Machine::external_reset() {
  pc_share_.reset();
  chipset_.reset();
  cia_a_.reset();
  cia_b_.reset();
  for (int i = 0; i < 4; ++i) df_[i].reset();
  gvp_.reset();
  a2630_.reset(cfg_.a2630);
  if (a2090_.enabled()) {
    a2090_.reset_mode(a2090_.mode(), a2090_.rom());
  } else {
    a2090_.reset(cfg_.a2090);
  }
  tiga_.reset(cfg_.a3000 == 4 && cfg_.tiga);
  if (z2_ram_.enabled()) {
    z2_ram_.reset(true, z2_ram_.size_kb(), z2_ram_.manuf_id(), z2_ram_.prod_id());
  }
  if (pci_bus_.enabled()) {
    pci_bus_.reset(pci_bus_.card_id(), pci_bus_.gpu_card(), pci_bus_.sound_card(),
                   pci_bus_.net_card(), pci_bus_.usb_card(), pci_bus_.is_z3_mode());
  }
  const bool has_z3_bus = (cfg_.a3000 != 0 || cfg_.a4000 != 0 || busboard_provides_z3());
  if (rtg_.enabled()) {
    auto rrom = rtg_.rom();
    rtg_.reset(rtg_.card_id(), rtg_.vram_mb(), has_z3_bus, std::move(rrom));
  }
  if (net_.enabled()) {
    auto nrom = net_.rom();
    net_.reset(net_.card_id(), has_z3_bus, cfg_.net_a2065_emu, std::move(nrom));
  }
  bsdsocket_.reset(cfg_.bsdsocket);
  if (scsi_exp_.enabled()) {
    auto srom = scsi_exp_.rom();
    scsi_exp_.reset(scsi_exp_.card_id(), std::move(srom), has_z3_bus);
  }
  if (ram_exp_.enabled()) {
    ram_exp_.reset(ram_exp_.card_id(), ram_exp_.size_kb(), cfg_.ram_card_pcmcia_ok,
                   cfg_.ram_card_fpu, cfg_.ram_card_fpu_mhz);
  } else if (!z3_ram_.empty() && has_z3_bus && !aaa_patch_.large_memory) {
    ram_exp_.set_z3_ram_fallback(static_cast<uint32_t>(z3_32_size()), 2012u, 16u);
  }
  if (audio_exp_.enabled()) {
    audio_exp_.reset(audio_exp_.card_id(), cfg_.audio_sampler_source, cfg_.audio_gain_pct);
  }
  if (misc_proc_.enabled()) {
    misc_proc_.reset(misc_proc_.card_id(), misc_proc_.mhz(), misc_proc_.ram_mb(), cfg_.misc_proc_fpu);
  } else {
    misc_proc_.reset(0, 0, 0, false);
  }
  if (a2232_.enabled()) {
    a2232_.reset(true);
  }
  if (usb_io_.enabled()) {
    std::string usb_p = !usb_io_.usb_storage_path().empty() ? usb_io_.usb_storage_path() : cfg_.usb_storage_path;
    usb_io_.reset(usb_io_.card_id());
    if (usb_io_.is_usb() && !usb_p.empty()) {
      usb_io_.attach_usb_storage(usb_p);
    }
  }
  if (bridge_.enabled()) {
    bridge_.reset(bridge_.card_id(), cfg_.pc_hd_path, cfg_.pc_host_folder, cfg_.pc_share_cdrom, cdrom_volume_id());
    bridge_.set_cdrom_info(cdrom_inserted(), cdrom_volume_id(), cfg_.cdrom);
  }
  if (misc_exp_.enabled()) {
    misc_exp_.reset(misc_exp_.card_id());
  }
  if (sys_board_.enabled()) {
    std::vector<uint8_t> sys_rom;
    if (!cfg_.system_board_rom.empty()) sys_rom = load_file(cfg_.system_board_rom);
    if (sys_rom.empty() && sys_board_.info() && sys_board_.info()->default_rom) {
      sys_rom = load_file(sys_board_.info()->default_rom);
      if (sys_rom.empty()) sys_rom = load_file(std::string("../../../") + sys_board_.info()->default_rom);
    }
    sys_board_.reset(sys_board_.card_id(), std::move(sys_rom));
  }
  if (ppc_.enabled()) {
    ppc_.reset(true, ppc_.is_603e() ? cfg_.blizzppc_ppc_mhz : cfg_.ppc_mhz, ppc_.is_603e());
  }
  if (cvppc_.enabled()) {
    cvppc_.reset(true);
  }
  akiko_intreq_ = 0;
  akiko_intena_ = 0;
  akiko_c2p_widx_ = 0;
  akiko_c2p_ridx_ = 0;
  akiko_i2c_state_ = 0;
  akiko_i2c_bit_ = 0;
  akiko_i2c_sda_out_ = 1;
  toni_sysctrl_ = 0x000000FFu;
  toni_dramctrl_ = 0x00000000u;
  superio_idx_ = 0;
  std::memset(superio_regs_, 0, sizeof(superio_regs_));
  superio_regs_[0x00] = 0x35u;  // Chips & Technologies F82C735 Super I/O Chip ID
  superio_regs_[0x01] = 0x73u;  // F82C735 Revision
  superio_regs_[0x02] = 0x0Fu;  // UART + EPP Parallel + 82077AA HD FDC + IDE active
  superio_regs_[0x07] = 0x35u;  // Device ID $35
  superio_regs_[0x10] = 0x35u;  // Alias Chip ID $35
  superio_regs_[0x11] = 0x73u;  // Alias Revision $73
  std::memset(superio_uart_, 0, sizeof(superio_uart_));
  superio_uart_[5] = 0x60u;     // 16550A LSR: THRE=1, TEMT=1
  superio_uart_[6] = 0xB0u;     // 16550A MSR: CTS=1, DSR=1, DCD=1
  std::memset(superio_par_, 0, sizeof(superio_par_));
  superio_par_[1] = 0xD8u;      // IEEE-1284 EPP Status: Not Busy, ACK high, Selected
  std::memset(superio_fdc_, 0, sizeof(superio_fdc_));
  superio_fdc_[4] = 0x80u;      // 82077AA MSR: RQM=1
  install_boot_rom();
  if (ide_active()) {
    if (!ide_[0].disk && !cfg_.hdf.empty()) attach_ide(0, cfg_.hdf, cfg_.hd0_ro);
    if (!ide_[1].disk && !cfg_.hd1.empty()) attach_ide(1, cfg_.hd1, cfg_.hd1_ro);
    reset_ide();
    if (gvp_.enabled()) {
      if (!gvp_.target_attached(0) && !cfg_.scsi_hd0.empty()) attach_gvp_hdf(gvp_, 0, cfg_.scsi_hd0, cfg_.scsi_hd0_ro);
      if (!gvp_.target_attached(1) && !cfg_.scsi_hd1.empty()) attach_gvp_hdf(gvp_, 1, cfg_.scsi_hd1, cfg_.scsi_hd1_ro);
    }
  } else {
    if ((cfg_.side == 0 || cfg_.side == 1 || scsi_exp_.enabled() || cfg_.a3000 != 0 || cfg_.a2500 != 0 ||
         (cfg_.cdtv && cfg_.cdtv_scsi) || (a570_active() && cfg_.a570_scsi) || a2090_.enabled()) &&
        gvp_.enabled()) {
      const std::string& s0 = !cfg_.scsi_hd0.empty() ? cfg_.scsi_hd0 : cfg_.hdf;
      const bool r0 = !cfg_.scsi_hd0.empty() ? cfg_.scsi_hd0_ro : cfg_.hd0_ro;
      const std::string& s1 = !cfg_.scsi_hd1.empty() ? cfg_.scsi_hd1 : cfg_.hd1;
      const bool r1 = !cfg_.scsi_hd1.empty() ? cfg_.scsi_hd1_ro : cfg_.hd1_ro;
      if (!gvp_.target_attached(0) && !s0.empty()) attach_gvp_hdf(gvp_, 0, s0, r0);
      if (!gvp_.target_attached(1) && !s1.empty()) attach_gvp_hdf(gvp_, 1, s1, r1);
    }
  }
  acks_owed_ = 0;
  ack_e_ = 0;
  printer_busy_ = false;
  key_queue_.clear();
  key_wait_e_ = 0;
  bool any_floppy = false;
  for (int i = 0; i < 4; ++i) {
    if (df_enabled_[i] && df_[i].inserted()) any_floppy = true;
  }
  floppy_dma_seen_ = false;
  if (any_floppy) {
    int boot_frames = (cfg_.a1000 && !wcs_locked_ && kick_.size() <= 64 * 1024) ? 1850
                    : (cfg_.side != 2) ? 1150 : 380;
    if (floppy_turbo_frames_ < boot_frames) floppy_turbo_frames_ = boot_frames;
  }
  bool any_hd = gvp_.cdrom_inserted();
  for (int i = 0; i < max_hd_units(); ++i) {
    if (hd_present(i)) any_hd = true;
  }
  if (any_hd && hd_turbo_frames_ < 750) hd_turbo_frames_ = 750;
  apply_chipset_models();
  build_board_name_table();
  disp_dirty_ = true;
  note("external RESET\n");
}

void Machine::reset() {
  external_reset();
  cpu_.reset();
  if (cfg_.aaa) aaa_.reset();
  unmap_large_ram();
  pcmcia_.reset();
  setup_mmu_maprom();
  refresh_cia_ports();
  disp_dirty_ = true;
  note("CPU reset PC=" + std::to_string(cpu_.pc) + "\n");
}

void Machine::hot_attach_expansions(const Config& new_cfg) {
  cfg_ = new_cfg;
  open_hd_images();
  if (cfg_.a1200 && cfg_.micronik_z3i && cfg_.busboard_card == 0) {
    cfg_.busboard_card = 1;
  }
  if (!busboard_card_compatible(cfg_.busboard_card)) {
    cfg_.busboard_card = 0;
  }
  if (cfg_.a1200 && cfg_.busboard_card == 1) {
    cfg_.micronik_z3i = true;
  }
  if (cfg_.busboard_card == 0 && is_voodoo_rtg_card(cfg_.rtg_card)) {
    if (busboard_card_compatible(5)) cfg_.busboard_card = 5;
    else if (busboard_card_compatible(3)) cfg_.busboard_card = 3;
    else if (busboard_card_compatible(1)) cfg_.busboard_card = 1;
    if (cfg_.pci_gpu_card == 0) {
      if (cfg_.rtg_card == static_cast<int>(RtgCardId::VoodooBansheePci)) cfg_.pci_gpu_card = 6;
      else if (cfg_.rtg_card == static_cast<int>(RtgCardId::Voodoo3_2000Pci)) cfg_.pci_gpu_card = 7;
      else if (cfg_.rtg_card == static_cast<int>(RtgCardId::Voodoo4_4500Pci)) cfg_.pci_gpu_card = 8;
      else if (cfg_.rtg_card == static_cast<int>(RtgCardId::Voodoo5_5500Pci)) cfg_.pci_gpu_card = 9;
      else cfg_.pci_gpu_card = 1;
    }
  }
  const bool z3_for_busboard = cfg_.a3000 != 0 || cfg_.a4000 != 0 ||
                               (PciBusBoard::card_info(cfg_.busboard_card) &&
                                PciBusBoard::card_info(cfg_.busboard_card)->provides_z3);
  pci_bus_.reset(cfg_.busboard_card, cfg_.pci_gpu_card, cfg_.pci_sound_card,
                 cfg_.pci_net_card, cfg_.pci_usb_card, z3_for_busboard);
  if ((cfg_.secondary_exp_flags & 0x04u) != 0) cfg_.cybervision_ppc = true;
  if ((cfg_.secondary_exp_flags & 0x08u) != 0 &&
      cfg_.rtg_card == static_cast<int>(RtgCardId::VillageTronicPicasso4) && cfg_.audio_card == 0) {
    cfg_.audio_card = 134;
  }
  if ((cfg_.secondary_exp_flags & 0x10u) != 0 &&
      cfg_.rtg_card == static_cast<int>(RtgCardId::MntZz9000) && cfg_.audio_card == 0) {
    cfg_.audio_card = 135;
  }
  if ((cfg_.secondary_exp_flags & 0x20u) != 0 && cfg_.usb_io_card == 0) {
    cfg_.usb_io_card = 5;
  }
  const bool pci_active = pci_bus_.provides_pci() || cfg_.misc_proc_card == 160;
  if (pci_active) {
    if (cfg_.pci_gpu_card > 0 && cfg_.rtg_card == 0) {
      if (cfg_.pci_gpu_card == 4) cfg_.rtg_card = static_cast<int>(RtgCardId::Phase5CyberVision64_3d);
      else if (cfg_.pci_gpu_card == 5) cfg_.rtg_card = static_cast<int>(RtgCardId::Phase5CyberVisionPpc);
      else if (cfg_.pci_gpu_card == 6) cfg_.rtg_card = static_cast<int>(RtgCardId::VoodooBansheePci);
      else if (cfg_.pci_gpu_card == 7) cfg_.rtg_card = static_cast<int>(RtgCardId::Voodoo3_2000Pci);
      else if (cfg_.pci_gpu_card == 8) cfg_.rtg_card = static_cast<int>(RtgCardId::Voodoo4_4500Pci);
      else if (cfg_.pci_gpu_card == 9 || cfg_.pci_gpu_card == 2) cfg_.rtg_card = static_cast<int>(RtgCardId::Voodoo5_5500Pci);
      else cfg_.rtg_card = static_cast<int>(RtgCardId::MatayPrometheusVoodoo3);
    }
    if (cfg_.pci_sound_card > 0 && cfg_.audio_card == 0) cfg_.audio_card = 11;
    if (cfg_.pci_net_card > 0 && cfg_.net_card == 0) cfg_.net_card = static_cast<int>(NetworkCardId::ICompXSurf);
    if (cfg_.pci_usb_card == 1 && cfg_.usb_io_card == 0) cfg_.usb_io_card = 6;
  }
  if (!scsi_card_compatible(cfg_.scsi_card)) cfg_.scsi_card = 0;
  if (scsi_exp_.card_id() != cfg_.scsi_card) {
    if (cfg_.scsi_card > 0) {
      std::vector<uint8_t> srom;
      if (const auto* sinf = StorageCard::card_info(cfg_.scsi_card); sinf && sinf->rom_file && sinf->rom_file[0] != '\0') {
        srom = load_file(sinf->rom_file);
        if (srom.empty()) srom = load_file(std::string("../../../") + sinf->rom_file);
      }
      scsi_exp_.reset(cfg_.scsi_card, std::move(srom), cfg_.a3000 != 0 || cfg_.a4000 != 0 || busboard_provides_z3());
    } else {
      scsi_exp_.reset(0);
    }
  }
  if (scsi_exp_.is_catweasel() || scsi_exp_.is_kylwalda() || scsi_exp_.is_fwsi_cd32()) {
    cfg_.hd_floppy = true;
    for (int i = 0; i < 4; ++i) df_[i].set_hd_capable(true);
  }
  if (cfg_.cd32 && (scsi_exp_.is_fwsi_cd32() || scsi_exp_.is_drive_expander())) {
    cfg_.cd32_ext_floppy = true;
    cfg_.df0_enabled = true;
    df_enabled_[0] = true;
  }
  if (!cfg_.cd32 && !cfg_.cdtv && scsi_exp_.is_drive_expander()) {
    cfg_.drives = 4;
    for (int i = 0; i < 4; ++i) df_enabled_[i] = true;
  }
  if (!ram_card_compatible(cfg_.ram_card)) cfg_.ram_card = 0;
  ram_exp_.reset(cfg_.ram_card, cfg_.ram_card_kb, cfg_.ram_card_pcmcia_ok,
                 cfg_.ram_card_fpu, cfg_.ram_card_fpu_mhz);
  if (ram_exp_.enabled()) {
    cfg_.ram_card_kb = ram_exp_.size_kb();
    if (cfg_.cd32 && ram_exp_.card_id() == 151) {  // e-Maciejka CD32 FRVF (4/8 MB Fast RAM + Video Out + 40-pin FDD)
      cfg_.cd32_ext_floppy = true;
      cfg_.df0_enabled = true;
      cfg_.hd_floppy = true;
      df_enabled_[0] = true;
      df_[0].set_hd_capable(true);
      size_t req_bytes = static_cast<size_t>(ram_exp_.size_kb()) * 1024u;
      if (local_.size() < req_bytes) local_.resize(req_bytes, 0);
    }
  }
  if (!misc_proc_card_compatible(cfg_.misc_proc_card)) cfg_.misc_proc_card = 0;
  misc_proc_.reset(cfg_.misc_proc_card, cfg_.misc_proc_mhz, cfg_.misc_proc_ram_mb, cfg_.misc_proc_fpu);
  if (misc_proc_.enabled()) {
    cfg_.misc_proc_mhz = misc_proc_.mhz();
    cfg_.misc_proc_ram_mb = misc_proc_.ram_mb();
    if (misc_proc_.ram_mb() > 0) {
      size_t req_bytes = static_cast<size_t>(misc_proc_.ram_mb()) * 1024u * 1024u;
      if (local_.size() < req_bytes) local_.resize(req_bytes, 0);
    }
    int mm = misc_proc_.mhz();
    int mdiv = (mm >= 50) ? 16 : (mm >= 40 ? 14 : (mm >= 30 ? 10 : (mm >= 25 ? 7 : (mm >= 14 ? 4 : 2))));
    if (mdiv > base_fast_div_) base_fast_div_ = mdiv;
  }
  if (!usb_io_card_compatible(cfg_.usb_io_card)) cfg_.usb_io_card = 0;
  if (usb_io_.card_id() != cfg_.usb_io_card) {
    usb_io_.reset(cfg_.usb_io_card);
  }
  if (usb_io_.is_usb() && !cfg_.usb_storage_path.empty()) {
    usb_io_.attach_usb_storage(cfg_.usb_storage_path);
  } else if (usb_io_.is_usb() && cfg_.usb_storage_path.empty()) {
    usb_io_.detach_usb_storage();
  }
  if (cfg_.pc286 && cfg_.bridge_card == 0) cfg_.bridge_card = 21;
  if (!bridge_card_compatible(cfg_.bridge_card)) cfg_.bridge_card = 0;
  if (bridge_.card_id() != cfg_.bridge_card || bridge_.hd_c_path() != cfg_.pc_hd_path ||
      bridge_.host_d_folder() != cfg_.pc_host_folder || bridge_.share_cdrom() != cfg_.pc_share_cdrom) {
    bridge_.reset(cfg_.bridge_card, cfg_.pc_hd_path, cfg_.pc_host_folder, cfg_.pc_share_cdrom, cdrom_volume_id());
    bridge_.set_cdrom_info(cdrom_inserted(), cdrom_volume_id(), cfg_.cdrom);
    if (bridge_.enabled() && cfg_.pc_hd_path.empty()) cfg_.pc_hd_path = bridge_.hd_c_path();
  }
  if (!misc_expansion_compatible(cfg_.misc_expansion_card)) cfg_.misc_expansion_card = 0;
  if (misc_exp_.card_id() != cfg_.misc_expansion_card) {
    misc_exp_.reset(cfg_.misc_expansion_card);
  }
  if (!system_board_compatible(cfg_.system_board_card)) cfg_.system_board_card = 0;
  if (sys_board_.card_id() != cfg_.system_board_card) {
    std::vector<uint8_t> sys_rom;
    if (!cfg_.system_board_rom.empty()) sys_rom = load_file(cfg_.system_board_rom);
    if (sys_rom.empty()) {
      if (const auto* sinf = AmigaSystemBoard::card_info(cfg_.system_board_card);
          sinf && sinf->default_rom && sinf->default_rom[0] != '\0') {
        sys_rom = load_file(sinf->default_rom);
        if (sys_rom.empty()) sys_rom = load_file(std::string("../../../") + sinf->default_rom);
      }
    }
    sys_board_.reset(cfg_.system_board_card, std::move(sys_rom));
  }
  if (pistorm_active()) {
    std::string sd_img = cfg_.pistorm_sd_path;
    if (sd_img.empty()) {
      sd_img = "disks/pistorm_rpi3aplus_sdcard.img";
      if (load_file("disks/wb13.adf").empty() && !load_file("../../../disks/wb13.adf").empty()) {
        sd_img = "../../../disks/pistorm_rpi3aplus_sdcard.img";
      }
      create_pistorm_rpi_sdcard_img(sd_img);
    }
    rpi_direct_.reset(sd_img);
    if (misc_proc_.is_pistorm() && cfg_.scsi_hd0.empty() && cfg_.hdf.empty()) {
      std::string pi_hdf = "disks/pistorm_official_tools.hdf";
      if (load_file(pi_hdf).empty() && !load_file("../../../" + pi_hdf).empty()) {
        pi_hdf = "../../../" + pi_hdf;
      }
      cfg_.scsi_hd0 = pi_hdf;
    }
  }
  const bool want_a2232 = (cfg_.a2232 || cfg_.usb_io_card == 17) &&
                          (cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || cfg_.a3000 != 0 || cfg_.a4000 != 0 || busboard_provides_z2());
  a2232_.set_output_file(cfg_.a2232_out_file);
  a2232_.set_input_file(cfg_.a2232_in_file);
  if (a2232_.enabled() != want_a2232) {
    a2232_.reset(want_a2232);
  }
  const bool has_z3_bus = (cfg_.a3000 != 0 || cfg_.a4000 != 0 || busboard_provides_z3());
  if (saga_active() && cfg_.rtg_card == 0) {
    cfg_.rtg_card = static_cast<int>(RtgCardId::ApolloVampireV4Saga);
  }
  if (misc_proc_.is_pistorm() && cfg_.rtg_card == 0) {
    cfg_.rtg_card = static_cast<int>(RtgCardId::PiStormVideoCore);
  }
  if (!rtg_card_compatible(cfg_.rtg_card)) cfg_.rtg_card = 0;
  if (rtg_.card_id() != cfg_.rtg_card) {
    std::vector<uint8_t> rtg_rom;
    if (const auto* rinf = RtgCard::card_info(cfg_.rtg_card); rinf && rinf->rom_file && rinf->rom_file[0] != '\0') {
      rtg_rom = load_file(rinf->rom_file);
      if (rtg_rom.empty()) rtg_rom = load_file(std::string("../../../") + rinf->rom_file);
    }
    const bool rtg_z3 = has_z3_bus || (cfg_.rtg_card == static_cast<int>(RtgCardId::WinUaeGfx) && !cpu_24bit_bus());
    rtg_.reset(cfg_.rtg_card, cfg_.rtg_vram_mb, rtg_z3, std::move(rtg_rom));
  }
  const bool want_cvppc = (cybervision_supported() && (cfg_.cybervision_ppc || (cfg_.secondary_exp_flags & 0x04u) != 0)) ||
                          cfg_.rtg_card == static_cast<int>(RtgCardId::Phase5CyberVisionPpc) ||
                          cfg_.rtg_card == static_cast<int>(RtgCardId::Phase5BlizzardVisionPpc);
  if (cvppc_.enabled() != want_cvppc) {
    cvppc_.reset(want_cvppc);
  }
  if (!net_card_compatible(cfg_.net_card)) cfg_.net_card = 0;
  if (net_.card_id() != cfg_.net_card) {
    std::vector<uint8_t> net_rom;
    if (const auto* ninf = NetworkCard::card_info(cfg_.net_card); ninf && ninf->rom_file && ninf->rom_file[0] != '\0') {
      net_rom = load_file(ninf->rom_file);
      if (net_rom.empty()) net_rom = load_file(std::string("../../../") + ninf->rom_file);
    }
    net_.reset(cfg_.net_card, has_z3_bus, cfg_.net_a2065_emu, std::move(net_rom));
  }
  bsdsocket_.reset(cfg_.bsdsocket);
  if (!audio_card_compatible(cfg_.audio_card)) cfg_.audio_card = 0;
  audio_exp_.reset(cfg_.audio_card, cfg_.audio_sampler_source, cfg_.audio_gain_pct);
  if (gayle_active()) {
    std::string flash_path = cfg_.pcmcia_flash.empty() ? "pcmcia_flash.bin" : cfg_.pcmcia_flash;
    pcmcia_.configure(static_cast<PcmciaType>(cfg_.pcmcia_type), cfg_.pcmcia_size_mb, flash_path, pcmcia_usable());
  }
  update_cpu_speed();
  apply_chipset_models();
  build_board_name_table();
  disp_dirty_ = true;
  note("hot_attach_expansions applied (no CPU reset)\n");
}

bool Machine::pcmcia_usable() const {
  if (!gayle_active() || cfg_.walker) return false;
  if (ram_exp_.conflicts_with_pcmcia()) return false;
  if (misc_proc_.conflicts_with_pcmcia()) return false;
  if (cfg_.gvp_ram_mb > 4) return false;
  if (cfg_.a600 && cfg_.a600_accel == 1 && cfg_.a620_ram_mb > 4) return false;
  return true;
}

std::string Machine::pcmcia_conflict_reason() const {
  if (cfg_.walker) {
    return "Amiga Walker [PROTOTYPE] removed the PCMCIA slot (card.resource & carddisk.device omitted from Kickstart 3.2 v43.1).";
  }
  if (!gayle_active()) return "PCMCIA is only available on Amiga 600 / 600HD / 1200 / 1200HD.";
  if (ram_exp_.conflicts_with_pcmcia()) {
    const auto* rinf = ram_exp_.info();
    std::string nm = rinf ? (std::string(rinf->manufacturer) + " " + rinf->name) : "RAM Expansion";
    return "Disabled: " + nm + " (" + std::to_string(ram_exp_.size_kb() / 1024) +
           " MB) overlaps $600000-$9FFFFF PCMCIA space.";
  }
  if (misc_proc_.conflicts_with_pcmcia() && misc_proc_.info()) {
    return "Disabled: " + std::string(misc_proc_.info()->manufacturer) + " " + misc_proc_.info()->name +
           " (" + std::to_string(misc_proc_.ram_mb()) + " MB) overlaps $600000-$9FFFFF PCMCIA space.";
  }
  if (cfg_.a600 && cfg_.a600_accel == 1 && cfg_.a620_ram_mb > 4) {
    return "Disabled: Apollo A620 8 MB 24-bit Fast RAM overlaps $600000-$9FFFFF PCMCIA space.";
  }
  if (cfg_.gvp_ram_mb > 4) {
    return "Disabled: 8 MB Zorro II Fast RAM overlaps $600000-$9FFFFF PCMCIA space.";
  }
  return "";
}

void Machine::setup_mmu_maprom() {
  mmu_maprom_active_ = false;
  mmu_maprom_phys_ = 0;
  if (!cfg_.mmu_maprom || !cpu_mmu() || kick_.empty()) {
    return;
  }
  std::vector<uint8_t>* ram = nullptr;
  uint32_t ram_base = 0;
  if (!local_.empty() && local_.size() >= 0x100000u) {
    ram = &local_;
    ram_base = 0x08000000u;
  } else if (!walker_ram_.empty() && walker_ram_.size() >= 0x100000u) {
    ram = &walker_ram_;
    ram_base = walker_ram_base_;
  } else if (!a3000_ram_.empty() && a3000_ram_.size() >= 0x100000u) {
    ram = &a3000_ram_;
    ram_base = 0x08000000u - static_cast<uint32_t>(a3000_ram_.size());
  } else {
    return;
  }
  const size_t maprom_off = ram->size() - 0x80000u;
  const size_t tbl_off = maprom_off - 0x1000u;
  mmu_maprom_phys_ = ram_base + static_cast<uint32_t>(maprom_off);
  const uint32_t tbl_phys = ram_base + static_cast<uint32_t>(tbl_off);

  // Copy Kickstart ROM (256 KB mirrored or 512 KB) into top 512 KB of 32-bit Fast RAM.
  if (kick_.size() == 256u * 1024u) {
    std::copy(kick_.begin(), kick_.end(), ram->begin() + maprom_off);
    std::copy(kick_.begin(), kick_.end(), ram->begin() + maprom_off + 256u * 1024u);
  } else {
    size_t n = std::min<size_t>(kick_.size(), 0x80000u);
    std::copy(kick_.begin(), kick_.begin() + n, ram->begin() + maprom_off);
  }

  auto wr32 = [&](size_t off, uint32_t v) {
    (*ram)[off] = static_cast<uint8_t>(v >> 24);
    (*ram)[off + 1] = static_cast<uint8_t>(v >> 16);
    (*ram)[off + 2] = static_cast<uint8_t>(v >> 8);
    (*ram)[off + 3] = static_cast<uint8_t>(v);
  };
  std::fill(ram->begin() + tbl_off, ram->begin() + tbl_off + 0x1000u, 0);

  // Level A (256 entries, 1 KB): entry 0 points to Level B (512 entries, 2 KB, 32 KB pages).
  const uint32_t lvl_b_phys = tbl_phys + 0x400u;
  wr32(tbl_off, lvl_b_phys | 0x02u);
  for (uint32_t i = 1; i < 256u; ++i) {
    wr32(tbl_off + i * 4u, (i << 24) | 0x01u);  // 16 MB early-termination 1:1 page descriptor
  }

  const uint32_t rom_first_page = 0x00F80000u >> 15;  // 496
  for (uint32_t j = 0; j < 512u; ++j) {
    uint32_t desc = (j << 15) | 0x01u;  // 1:1 identity page descriptor
    if (j >= rom_first_page) {
      desc = (mmu_maprom_phys_ + ((j - rom_first_page) << 15)) | 0x05u;  // MapROM + WP
    }
    wr32(tbl_off + 0x400u + j * 4u, desc);
  }

  // TC: E=1 (bit 31), PS=15 (bits 23..20, 32 KB), IS=0 (bits 19..16), TIA=8 (bits 15..12), TIB=9 (bits 11..8)
  cpu_.configure_mmu((0x00000002ull << 32) | tbl_phys, 0x80F08900u, 0x08078100u);
  mmu_maprom_active_ = true;
}

namespace {
bool chip_bus_addr(uint32_t addr) {
  if (addr < 0x200000) return true;
  if ((addr & 0xFFF000) == 0xDFF000) return true;
  if ((addr & 0xFF0000) == 0xBF0000) return true;
  return false;
}
}  // namespace

uint8_t Machine::rtc_read(uint32_t addr) const {
  if ((addr & 1) == 0) return 0xFF;
  int reg = (addr >> 2) & 0xF;
  std::time_t now = std::time(nullptr);
  std::tm tm{};
#if defined(_WIN32)
  localtime_s(&tm, &now);
#else
  localtime_r(&now, &tm);
#endif
  uint8_t nib = 0;
  if (!rtc_is_rp5c01a()) {
    // OKI MSM6242B (Amiga 500 3-State A562 RTC, A1500, A2000, A2500A, CDTV)
    switch (reg) {
      case 0x0: nib = static_cast<uint8_t>(tm.tm_sec % 10); break;
      case 0x1: nib = static_cast<uint8_t>(tm.tm_sec / 10); break;
      case 0x2: nib = static_cast<uint8_t>(tm.tm_min % 10); break;
      case 0x3: nib = static_cast<uint8_t>(tm.tm_min / 10); break;
      case 0x4: nib = static_cast<uint8_t>(tm.tm_hour % 10); break;
      case 0x5: nib = static_cast<uint8_t>(tm.tm_hour / 10); break;
      case 0x6: nib = static_cast<uint8_t>(tm.tm_mday % 10); break;
      case 0x7: nib = static_cast<uint8_t>(tm.tm_mday / 10); break;
      case 0x8: nib = static_cast<uint8_t>((tm.tm_mon + 1) % 10); break;
      case 0x9: nib = static_cast<uint8_t>((tm.tm_mon + 1) / 10); break;
      case 0xA: nib = static_cast<uint8_t>((tm.tm_year % 100) % 10); break;
      case 0xB: nib = static_cast<uint8_t>((tm.tm_year % 100) / 10); break;
      case 0xC: nib = static_cast<uint8_t>(tm.tm_wday & 7); break;
      case 0xD: nib = static_cast<uint8_t>(rtc_regs_[0][0xD] & 0x09u); break;  // bit 1 (BUSY) always 0
      case 0xE: nib = static_cast<uint8_t>(rtc_regs_[0][0xE] & 0x0Fu); break;
      case 0xF: nib = static_cast<uint8_t>(rtc_regs_[0][0xF] & 0x0Fu); break;
    }
    return static_cast<uint8_t>(0xF0 | (nib & 0xF));
  }
  // Ricoh RP5C01A (Amiga 500 Plus, A2500B/UX, A3000 series, A4000 series, CD32)
  int bank = rtc_regs_[0][0xD] & 1;
  if (reg >= 0xD) {
    if (reg == 0xD) nib = rtc_regs_[0][0xD] & 0xF;
    else if (reg == 0xE) nib = rtc_regs_[0][0xE] & 0xF;
    else nib = 0;
  } else if (bank == 0) {
    switch (reg) {
      case 0x0: nib = static_cast<uint8_t>(tm.tm_sec % 10); break;
      case 0x1: nib = static_cast<uint8_t>(tm.tm_sec / 10); break;
      case 0x2: nib = static_cast<uint8_t>(tm.tm_min % 10); break;
      case 0x3: nib = static_cast<uint8_t>(tm.tm_min / 10); break;
      case 0x4: nib = static_cast<uint8_t>(tm.tm_hour % 10); break;
      case 0x5: nib = static_cast<uint8_t>(tm.tm_hour / 10); break;
      case 0x6: nib = static_cast<uint8_t>(tm.tm_wday & 7); break;
      case 0x7: nib = static_cast<uint8_t>(tm.tm_mday % 10); break;
      case 0x8: nib = static_cast<uint8_t>(tm.tm_mday / 10); break;
      case 0x9: nib = static_cast<uint8_t>((tm.tm_mon + 1) % 10); break;
      case 0xA: nib = static_cast<uint8_t>((tm.tm_mon + 1) / 10); break;
      case 0xB: nib = static_cast<uint8_t>((tm.tm_year % 100) % 10); break;
      case 0xC: nib = static_cast<uint8_t>((tm.tm_year % 100) / 10); break;
    }
  } else {
    if (reg == 0xB) nib = static_cast<uint8_t>((tm.tm_year % 4) & 3);
    else nib = rtc_regs_[1][reg] & 0xF;
  }
  return static_cast<uint8_t>(0xF0 | (nib & 0xF));
}

void Machine::rtc_write(uint32_t addr, uint8_t value) {
  if ((addr & 1) == 0) return;
  int reg = (addr >> 2) & 0xF;
  uint8_t nib = value & 0xF;
  if (!rtc_is_rp5c01a()) {
    if (reg == 0xD) rtc_regs_[0][0xD] = nib & 0x09u;
    else if (reg == 0xE) rtc_regs_[0][0xE] = nib;
    else if (reg == 0xF) rtc_regs_[0][0xF] = nib | 0x04u;
    else rtc_regs_[0][reg] = nib;
    return;
  }
  if (reg == 0xD) {
    rtc_regs_[0][0xD] = nib & 0xB;
  } else if (reg == 0xE) {
    rtc_regs_[0][0xE] = nib;
  } else if (reg == 0xF) {
    rtc_regs_[0][0xF] = nib;
  } else {
    int bank = rtc_regs_[0][0xD] & 1;
    rtc_regs_[bank][reg] = nib;
  }
}

bool Machine::attach_ide(int slot, const std::string& path, bool ro) {
  if (slot < 0 || slot > 1) return false;
  IdeDrive& d = ide_[slot];
  d.disk.reset();  // before the same file is opened again
  d.disk = DiskFile::open(path, ro);
  d.path = path;
  d.ro = ro;
  const uint32_t sectors = static_cast<uint32_t>(std::min<uint64_t>(d.bytes() / 512, 0xFFFFFFFFu));
  if (sectors == 0) {
    d.disk.reset();
    d.cyls = 0;
    d.status = 0x00;
    return false;
  }
  uint8_t rdb[512];
  d.disk->read_sector(0, rdb);
  if (rdb[0] == 'R' && rdb[1] == 'D' && rdb[2] == 'S' && rdb[3] == 'K') {
    const auto r32 = [&](size_t off) {
      return (uint32_t{rdb[off]} << 24) | (uint32_t{rdb[off + 1]} << 16) | (uint32_t{rdb[off + 2]} << 8) | rdb[off + 3];
    };
    uint32_t rdb_cyls = r32(16 * 4);
    uint32_t rdb_spt = r32(17 * 4);
    uint32_t rdb_heads = r32(18 * 4);
    if (rdb_cyls > 0 && rdb_cyls <= 65535 && rdb_heads > 0 && rdb_heads <= 16 && rdb_spt > 0 && rdb_spt <= 63) {
      d.cyls = static_cast<uint16_t>(rdb_cyls);
      d.heads = static_cast<uint8_t>(rdb_heads);
      d.spt = static_cast<uint8_t>(rdb_spt);
      d.active_heads = d.heads;
      d.active_spt = d.spt;
      d.mult_count = 1;
      d.status = 0x50;
      d.error = 0x01;
      return true;
    }
  }
  if (sectors % (16 * 32) == 0) {
    d.heads = 16;
    d.spt = 32;
  } else if (sectors % (4 * 16) == 0) {
    d.heads = 4;
    d.spt = 16;
  } else if (sectors % 16 == 0) {
    d.heads = 1;
    d.spt = 16;
  } else {
    d.heads = 1;
    d.spt = 1;
  }
  uint32_t c = sectors / (static_cast<uint32_t>(d.heads) * d.spt);
  if (c == 0) c = 1;
  if (c > 65535) c = 65535;
  d.cyls = static_cast<uint16_t>(c);
  d.active_heads = d.heads;
  d.active_spt = d.spt;
  d.mult_count = 1;
  d.status = 0x50;
  d.error = 0x01;
  return true;
}

void Machine::reset_ide() {
  ide_drv_ = 0;
  ide_features_ = 0;
  ide_devctrl_ = 0;
  ide_cmd_ = 0;
  ide_lba_ = 0;
  ide_sectors_left_ = 0;
  ide_block_left_ = 0;
  ide_pos_ = 0;
  gayle_id_cnt_ = 0;
  gayle_cs_ = 0;
  gayle_irq_ = 0;
  gayle_inten_ = (cfg_.a4000 != 0) ? 0x80 : 0;
  gayle_cfg_ = 0;
  for (int i = 0; i < 2; ++i) {
    IdeDrive& d = ide_[i];
    d.active_heads = d.heads;
    d.active_spt = d.spt;
    d.mult_count = 1;
    d.scount = 1;
    d.snum = 1;
    d.clow = 0;
    d.chigh = 0;
    d.dhead = static_cast<uint8_t>(0xA0 | (i << 4));
    d.status = !d.disk ? 0x00 : 0x50;
    d.error = 0x01;
  }
  chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq();
}

void Machine::raise_ide_irq() {
  gayle_cs_ |= 0x80;
  if ((ide_devctrl_ & 0x02) == 0) {
    gayle_irq_ |= 0x80;
  }
  chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq();
}

uint32_t Machine::ide_current_lba() const {
  const IdeDrive& d = ide_[ide_drv_];
  if (d.dhead & 0x40) {
    return (static_cast<uint32_t>(d.dhead & 0x0F) << 24) |
           (static_cast<uint32_t>(d.chigh) << 16) |
           (static_cast<uint32_t>(d.clow) << 8) | d.snum;
  }
  uint32_t cyl = (static_cast<uint32_t>(d.chigh) << 8) | d.clow;
  uint32_t head = d.dhead & 0x0F;
  uint32_t sec = d.snum ? (d.snum - 1) : 0;
  uint32_t heads = d.active_heads ? d.active_heads : 16;
  uint32_t spt = d.active_spt ? d.active_spt : 32;
  return (cyl * heads + head) * spt + sec;
}

void Machine::ide_set_lba(uint32_t lba) {
  IdeDrive& d = ide_[ide_drv_];
  if (d.dhead & 0x40) {
    d.snum = static_cast<uint8_t>(lba & 0xFF);
    d.clow = static_cast<uint8_t>((lba >> 8) & 0xFF);
    d.chigh = static_cast<uint8_t>((lba >> 16) & 0xFF);
    d.dhead = static_cast<uint8_t>((d.dhead & 0xF0) | ((lba >> 24) & 0x0F));
    return;
  }
  uint32_t heads = d.active_heads ? d.active_heads : 16;
  uint32_t spt = d.active_spt ? d.active_spt : 32;
  uint32_t sec = (lba % spt) + 1;
  uint32_t tmp = lba / spt;
  uint32_t head = tmp % heads;
  uint32_t cyl = tmp / heads;
  d.snum = static_cast<uint8_t>(sec);
  d.clow = static_cast<uint8_t>(cyl & 0xFF);
  d.chigh = static_cast<uint8_t>((cyl >> 8) & 0xFF);
  d.dhead = static_cast<uint8_t>((d.dhead & 0xF0) | (head & 0x0F));
}

void Machine::reboot_from_df0() {
  flush_floppy(0);
  flush_floppy(1);
  df_enabled_[0] = true;
  cfg_.df0_enabled = true;
  boot_from_df0_ = true;
  gvp_.set_boot_from_df0(true);
  reset();
}

void Machine::ide_load_sector() {
  IdeDrive& d = ide_[ide_drv_];
  d.active = true;
  d.led_frames = 3;
  if (d.disk) d.disk->read_sector(ide_lba_, ide_buf_);
  else std::memset(ide_buf_, 0, sizeof ide_buf_);
  const auto is_block = [&](const char* id) { return std::memcmp(ide_buf_, id, 4) == 0; };
  // Kickstart looks for a second drive only when the first does not claim to be the last one.
  const bool first_rdb = ide_drv_ == 0 && ide_lba_ == 0 && is_block("RDSK") && (ide_buf_[23] & 0x05u) != 0;
  const bool partition = ide_lba_ < 64u && is_block("PART");
  const auto be32 = [&](size_t o) -> uint64_t {
    return (uint64_t{ide_buf_[o]} << 24) | (uint64_t{ide_buf_[o + 1]} << 16) | (uint64_t{ide_buf_[o + 2]} << 8) | ide_buf_[o + 3];
  };
  // Kickstart's IDE driver starts again at the beginning of the disk beyond 4 GB. Such a
  // partition would destroy the others, so it is not mounted. The SCSI driver is patched for it.
  const bool too_far = cfg_.aaa && partition && (be32(128 + 10 * 4) + 1) * be32(128 + 3 * 4) * be32(128 + 5 * 4) > 0x800000u;
  if (first_rdb || too_far || (boot_from_df0_ && partition)) {
    auto r32 = [&](size_t o) -> uint32_t {
      return (static_cast<uint32_t>(ide_buf_[o]) << 24) | (static_cast<uint32_t>(ide_buf_[o + 1]) << 16) |
             (static_cast<uint32_t>(ide_buf_[o + 2]) << 8) | ide_buf_[o + 3];
    };
    auto w32 = [&](size_t o, uint32_t v) {
      ide_buf_[o] = static_cast<uint8_t>((v >> 24) & 0xFFu);
      ide_buf_[o + 1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
      ide_buf_[o + 2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
      ide_buf_[o + 3] = static_cast<uint8_t>(v & 0xFFu);
    };
    uint32_t flags = r32(5 * 4);
    if (first_rdb) {
      w32(5 * 4, (flags & ~0x05u) | 0x02u);  // Clear RDBFF_LAST and RDBFF_LASTTID
    } else {
      if (too_far) flags = (flags & ~1u) | 2u;  // PBFF_NOMOUNT
      if (boot_from_df0_) {
        flags &= ~1u;                       // Clear PBFF_BOOTABLE
        w32(128 + 15 * 4, 0xFFFFFF80u);     // de_BootPri = -128
      }
      w32(5 * 4, flags);
    }
    uint32_t slongs = r32(1 * 4);
    if (slongs == 0 || slongs > 128u) slongs = 64u;
    w32(2 * 4, 0u);
    uint32_t sum = 0;
    for (uint32_t i = 0; i < slongs; ++i) sum += r32(i * 4);
    w32(2 * 4, 0u - sum);
  }
}

void Machine::ide_on_sector_read_done() {
  IdeDrive& d = ide_[ide_drv_];
  d.active = true;
  d.led_frames = 3;
  ide_pos_ = 0;
  if (ide_cmd_ != 0xEC) {
    ++ide_lba_;
    ide_set_lba(ide_lba_);
  }
  if (ide_sectors_left_ > 0) --ide_sectors_left_;
  if (ide_block_left_ > 0) --ide_block_left_;
  if (ide_sectors_left_ == 0) {
    d.status = 0x50;
    ide_cmd_ = 0;
  } else {
    ide_load_sector();
    d.status = 0x58;
    if (ide_block_left_ == 0) {
      ide_block_left_ = (ide_cmd_ == 0xC4 && d.mult_count > 0) ? d.mult_count : 1;
      raise_ide_irq();
    }
  }
}

void Machine::ide_on_sector_write_done() {
  IdeDrive& d = ide_[ide_drv_];
  d.active = true;
  d.led_frames = 3;
  ide_pos_ = 0;
  if (ide_cmd_ != 0x50 && !d.ro && d.disk) d.disk->write_sector(ide_lba_, ide_buf_);
  ++ide_lba_;
  ide_set_lba(ide_lba_);
  if (ide_sectors_left_ > 0) --ide_sectors_left_;
  if (ide_block_left_ > 0) --ide_block_left_;
  if (ide_sectors_left_ == 0) {
    d.status = 0x50;
    ide_cmd_ = 0;
    raise_ide_irq();
  } else {
    d.status = 0x58;
    if (ide_block_left_ == 0) {
      ide_block_left_ = (ide_cmd_ == 0xC5 && d.mult_count > 0) ? d.mult_count : 1;
      raise_ide_irq();
    }
  }
}

void Machine::ide_exec_cmd(uint8_t cmd) {
  gayle_cs_ &= ~0x80;
  if (cmd == 0x90) {  // EXECUTE DEVICE DIAGNOSTIC
    for (int i = 0; i < 2; ++i) {
      ide_[i].scount = 1;
      ide_[i].snum = 1;
      ide_[i].clow = 0;
      ide_[i].chigh = 0;
      ide_[i].dhead = static_cast<uint8_t>(0xA0 | (i << 4));
      ide_[i].error = 0x01;
      ide_[i].status = !ide_[i].disk ? 0x00 : 0x50;
    }
    ide_drv_ = 0;
    if (ide_[0].disk) raise_ide_irq();
    return;
  }
  IdeDrive& d = ide_[ide_drv_];
  if (!d.disk) {
    d.status = 0x00;
    return;
  }
  d.active = true;
  d.led_frames = 3;
  if ((cmd & 0xF0) == 0x10) {  // RECALIBRATE
    d.clow = 0;
    d.chigh = 0;
    d.snum = 1;
    d.error = 0;
    d.status = 0x50;
    raise_ide_irq();
    return;
  }
  if ((cmd & 0xF0) == 0x70) {  // SEEK
    d.error = 0;
    d.status = 0x50;
    raise_ide_irq();
    return;
  }
  switch (cmd) {
    case 0x91:  // INITIALIZE DEVICE PARAMETERS
      d.active_spt = d.scount ? d.scount : d.spt;
      d.active_heads = static_cast<uint8_t>((d.dhead & 0x0F) + 1);
      d.error = 0;
      d.status = 0x50;
      raise_ide_irq();
      break;
    case 0xC6:  // SET MULTIPLE MODE
      if (d.scount == 0 || d.scount > 16) {
        d.error = 0x04;
        d.status = 0x51;
      } else {
        d.mult_count = d.scount;
        d.error = 0;
        d.status = 0x50;
      }
      raise_ide_irq();
      break;
    case 0x40:
    case 0x41:  // READ VERIFY SECTORS
      d.error = 0;
      d.status = 0x50;
      raise_ide_irq();
      break;
    case 0xEC: {  // IDENTIFY DEVICE
      for (int i = 0; i < 512; ++i) ide_buf_[i] = 0;
      auto put_word = [&](int w, uint16_t val) {
        ide_buf_[w * 2] = static_cast<uint8_t>(val & 0xFF);
        ide_buf_[w * 2 + 1] = static_cast<uint8_t>(val >> 8);
      };
      auto put_str = [&](int w_start, int w_count, const char* s) {
        int len = 0;
        while (s[len] != '\0') ++len;
        for (int i = 0; i < w_count; ++i) {
          int idx0 = i * 2;
          int idx1 = i * 2 + 1;
          uint8_t c0 = (idx0 < len) ? static_cast<uint8_t>(s[idx0]) : ' ';
          uint8_t c1 = (idx1 < len) ? static_cast<uint8_t>(s[idx1]) : ' ';
          put_word(w_start + i, static_cast<uint16_t>((c0 << 8) | c1));
        }
      };
      put_word(0, 0x0040);
      put_word(1, d.cyls);
      put_word(3, d.heads);
      put_word(4, static_cast<uint16_t>(512u * d.spt));
      put_word(5, 512);
      put_word(6, d.spt);
      put_str(10, 10, cfg_.walker ? "WALKERHD0001" : (cfg_.a1200 ? "A1200HD00001" : "A600HD000001"));
      put_word(20, 3);
      put_word(21, 64);
      put_word(22, 4);
      put_str(23, 4, "1.0 ");
      put_str(27, 20, cfg_.walker ? "Amiga Technologies Walker E-IDE Hard Disk"
                                  : (cfg_.a1200 ? "Commodore A1200 Internal IDE Hard Disk"
                                                : "Commodore A600 Internal IDE Hard Disk"));
      put_word(47, 0x8010);
      put_word(48, 0);
      put_word(49, 0x0200);
      put_word(51, 0x0200);
      put_word(53, 0x0001);
      put_word(54, d.cyls);
      put_word(55, d.active_heads);
      put_word(56, d.active_spt);
      uint32_t cap = static_cast<uint32_t>(d.cyls) * d.active_heads * d.active_spt;
      put_word(57, static_cast<uint16_t>(cap & 0xFFFF));
      put_word(58, static_cast<uint16_t>(cap >> 16));
      put_word(59, static_cast<uint16_t>(0x0100 | d.mult_count));
      uint32_t total = static_cast<uint32_t>(std::min<uint64_t>(d.bytes() / 512, 0x0FFFFFFFu));  // LBA28
      put_word(60, static_cast<uint16_t>(total & 0xFFFF));
      put_word(61, static_cast<uint16_t>(total >> 16));
      ide_cmd_ = 0xEC;
      ide_pos_ = 0;
      ide_sectors_left_ = 1;
      ide_block_left_ = 1;
      d.error = 0;
      d.status = 0x58;
      raise_ide_irq();
      break;
    }
    case 0x20:
    case 0x21:
    case 0xC4: {  // READ SECTORS / READ MULTIPLE
      ide_lba_ = ide_current_lba();
      ide_sectors_left_ = (d.scount == 0) ? 256 : d.scount;
      ide_block_left_ = (cmd == 0xC4 && d.mult_count > 0) ? d.mult_count : 1;
      ide_cmd_ = cmd;
      ide_pos_ = 0;
      ide_load_sector();
      d.error = 0;
      d.status = 0x58;
      raise_ide_irq();
      break;
    }
    case 0x30:
    case 0x31:
    case 0xC5:
    case 0x50: {  // WRITE SECTORS / WRITE MULTIPLE / FORMAT TRACK
      if (d.ro) {
        d.error = 0x40;
        d.status = 0x51;
        raise_ide_irq();
        break;
      }
      ide_lba_ = ide_current_lba();
      ide_sectors_left_ = (cmd == 0x50) ? (d.scount == 0 ? d.active_spt : d.scount)
                                        : (d.scount == 0 ? 256 : d.scount);
      ide_block_left_ = (cmd == 0xC5 && d.mult_count > 0) ? d.mult_count : 1;
      ide_cmd_ = cmd;
      ide_pos_ = 0;
      d.error = 0;
      d.status = 0x58;
      break;
    }
    default:
      d.error = 0x04;
      d.status = 0x51;
      raise_ide_irq();
      break;
  }
}

uint8_t Machine::gayle_read8(uint32_t addr) {
  if ((addr & 0xFFF000) == 0xDE1000) {
    if ((addr & 0xFFF) != 0) return 0xFF;
    // Gayle ID $0D (1101 binary) or $0E (1110 binary) shifted out on bit 7 across 4 reads.
    uint8_t v = (gayle_id_cnt_ < 4) ? static_cast<uint8_t>((gayle_id_byte_ << gayle_id_cnt_) & 0x80u) : 0x00u;
    ++gayle_id_cnt_;
    return v;
  }
  uint32_t page = addr & 0xFFF000;
  if (page == 0xDA8000) {
    if (addr & 1) return 0x00;
    uint8_t cs = gayle_cs_ & 0x80u;
    if (pcmcia_.card_present()) cs |= 0x78u;  // CD + BVD1 + BVD2 + RDY
    return cs;
  }
  if (page == 0xDA9000) {
    if (addr & 1) return 0x00;
    uint8_t irq = gayle_irq_;
    if (pcmcia_.irq_pending()) irq |= 0x40u;
    return irq;
  }
  if (page == 0xDAA000) return (addr & 1) ? 0x00 : gayle_inten_;
  if (page == 0xDAB000) return (addr & 1) ? 0x00 : gayle_cfg_;
  if ((addr & 0xFFC000) == 0xDA0000) {
    uint32_t off = addr & 0x1FFF;
    if ((off & 0x101E) == 0x0000) {
      uint8_t v = (ide_pos_ < 512) ? ide_buf_[ide_pos_] : 0;
      ++ide_pos_;
      if (ide_pos_ >= 512) ide_on_sector_read_done();
      return v;
    }
    if (off & 1) return 0xFF;
    const IdeDrive& d = ide_[ide_drv_];
    switch (off & 0x101C) {
      case 0x0004: return d.error;
      case 0x0008: return d.scount;
      case 0x000C: return d.snum;
      case 0x0010:
        if (!ide_[0].disk && !ide_[1].disk) return 0xFF;
        return d.clow;
      case 0x0014: return d.chigh;
      case 0x0018: return d.dhead;
      case 0x001C:
        gayle_cs_ &= ~0x80;
        return !d.disk ? 0xFF : d.status;
      case 0x1018:
        return !d.disk ? 0xFF : d.status;
    }
  }
  return 0;
}

void Machine::gayle_write8(uint32_t addr, uint8_t value) {
  if ((addr & 0xFFF000) == 0xDE1000) {
    if ((addr & 0xFFE) == 0) gayle_id_cnt_ = 0;
    return;
  }
  uint32_t page = addr & 0xFFF000;
  if (page == 0xDA8000) return;
  if (page == 0xDA9000) {
    if ((addr & 1) == 0) {
      gayle_irq_ &= value;
      chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq();
    }
    return;
  }
  if (page == 0xDAA000) {
    if ((addr & 1) == 0) {
      gayle_inten_ = value;
      chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq();
    }
    return;
  }
  if (page == 0xDAB000) {
    if ((addr & 1) == 0) gayle_cfg_ = value;
    return;
  }
  if ((addr & 0xFFC000) == 0xDA0000) {
    uint32_t off = addr & 0x1FFF;
    if ((off & 0x101E) == 0x0000) {
      if (ide_pos_ < 512) ide_buf_[ide_pos_] = value;
      ++ide_pos_;
      if (ide_pos_ >= 512) ide_on_sector_write_done();
      return;
    }
    if (off & 1) return;
    switch (off & 0x101C) {
      case 0x0004: ide_features_ = value; break;
      case 0x0008: ide_[0].scount = ide_[1].scount = value; break;
      case 0x000C: ide_[0].snum = ide_[1].snum = value; break;
      case 0x0010: ide_[0].clow = ide_[1].clow = value; break;
      case 0x0014: ide_[0].chigh = ide_[1].chigh = value; break;
      case 0x0018:
        ide_drv_ = (value >> 4) & 1;
        ide_[0].dhead = ide_[1].dhead = value;
        break;
      case 0x001C:
        ide_exec_cmd(value);
        break;
      case 0x1018: {
        uint8_t prev = ide_devctrl_;
        ide_devctrl_ = value;
        if ((value & 0x04) && !(prev & 0x04)) {
          gayle_cs_ &= ~0x80;
          for (int i = 0; i < 2; ++i) {
            ide_[i].scount = 1;
            ide_[i].snum = 1;
            ide_[i].clow = 0;
            ide_[i].chigh = 0;
            ide_[i].dhead = static_cast<uint8_t>(0xA0 | (i << 4));
            ide_[i].error = 0x01;
            ide_[i].status = !ide_[i].disk ? 0x00 : 0x50;
          }
          ide_drv_ = 0;
        }
        break;
      }
    }
  }
}

uint16_t Machine::gayle_read16(uint32_t addr) {
  if ((addr & 0xFFC000) == 0xDA0000 && (addr & 0x101E) == 0x0000) {
    uint8_t hi = (ide_pos_ < 512) ? ide_buf_[ide_pos_] : 0;
    uint8_t lo = (ide_pos_ + 1 < 512) ? ide_buf_[ide_pos_ + 1] : 0;
    ide_pos_ += 2;
    if (ide_pos_ >= 512) ide_on_sector_read_done();
    return static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
  }
  return static_cast<uint16_t>((static_cast<uint16_t>(gayle_read8(addr)) << 8) | gayle_read8(addr + 1));
}

void Machine::gayle_write16(uint32_t addr, uint16_t value) {
  if ((addr & 0xFFC000) == 0xDA0000 && (addr & 0x101E) == 0x0000) {
    if (ide_pos_ + 1 < 512) {
      ide_buf_[ide_pos_] = static_cast<uint8_t>(value >> 8);
      ide_buf_[ide_pos_ + 1] = static_cast<uint8_t>(value);
    }
    ide_pos_ += 2;
    if (ide_pos_ >= 512) ide_on_sector_write_done();
    return;
  }
  gayle_write8(addr, static_cast<uint8_t>(value >> 8));
  gayle_write8(addr + 1, static_cast<uint8_t>(value));
}

uint8_t Machine::a4000_ide_read8(uint32_t addr) {
  uint32_t off = addr & 0x1FFFu;
  if (off == 0x1020u) return (gayle_cs_ & 0x80u) | (gayle_irq_ & 0x80u);
  if (off == 0x1021u) return 0x00u;
  if (off >= 0x0020u && off < 0x0024u) {
    return gayle_read8(0xDA2000u + (off & 1u));
  }
  if (off >= 0x0024u && off < 0x0040u) {
    if (off & 1u) return 0xFFu;
    uint32_t reg_off = (off - 0x0020u) & 0x001Cu;
    uint8_t v = gayle_read8(0xDA2000u + reg_off);
    if (reg_off == 0x001Cu) {
      gayle_irq_ &= ~0x80u;
      chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq();
    }
    return v;
  }
  if (off == 0x1018u || off == 0x101Au) {
    return gayle_read8(0xDA3018u);
  }
  return 0x00u;
}

void Machine::a4000_ide_write8(uint32_t addr, uint8_t value) {
  uint32_t off = addr & 0x1FFFu;
  if (off >= 0x0020u && off < 0x0024u) {
    gayle_write8(0xDA2000u + (off & 1u), value);
    return;
  }
  if (off >= 0x0024u && off < 0x0040u) {
    if (off & 1u) return;
    uint32_t reg_off = (off - 0x0020u) & 0x001Cu;
    gayle_write8(0xDA2000u + reg_off, value);
    return;
  }
  if (off == 0x1018u || off == 0x101Au) {
    gayle_write8(0xDA3018u, value);
  }
}

uint16_t Machine::a4000_ide_read16(uint32_t addr) {
  uint32_t off = addr & 0x1FFFu;
  if (off >= 0x0020u && off < 0x0024u) {
    return gayle_read16(0xDA2000u);
  }
  return static_cast<uint16_t>((static_cast<uint16_t>(a4000_ide_read8(addr)) << 8) | a4000_ide_read8(addr + 1));
}

void Machine::a4000_ide_write16(uint32_t addr, uint16_t value) {
  uint32_t off = addr & 0x1FFFu;
  if (off >= 0x0020u && off < 0x0024u) {
    gayle_write16(0xDA2000u, value);
    return;
  }
  a4000_ide_write8(addr, static_cast<uint8_t>(value >> 8));
  a4000_ide_write8(addr + 1, static_cast<uint8_t>(value));
}

void Machine::akiko_c2p_recompute() {
  for (int p = 0; p < 8; ++p) {
    uint32_t plane = 0;
    for (int w = 0; w < 8; ++w) {
      uint32_t in_w = akiko_c2p_in_[w];
      for (int b = 0; b < 4; ++b) {
        uint8_t px = static_cast<uint8_t>((in_w >> ((3 - b) * 8)) & 0xFFu);
        if ((px >> p) & 1u) {
          int bit_pos = 31 - (w * 4 + b);
          plane |= (1u << bit_pos);
        }
      }
    }
    akiko_c2p_out_[p] = plane;
  }
}

uint32_t Machine::akiko_joyport_state(int port) const {
  // lowlevel.library ReadJoyPort format:
  // JP_TYPE_GAMECTLR = 0x00200000, JP_TYPE_MOUSE = 0x00300000
  // JPF_JOY_UP = 8, JPF_JOY_DOWN = 4, JPF_JOY_LEFT = 2, JPF_JOY_RIGHT = 1
  // JPF_BUTTON_RED = (1<<23), JPF_BUTTON_BLUE = (1<<22)
  if (port == 0) {
    if (cfg_.port0 == 0) {
      uint32_t st = 0x00300000u | static_cast<uint32_t>(joy0() & 0xFFFFu);
      if (lmb_) st |= (1u << 23);
      if (rmb_) st |= (1u << 22);
      return st;
    }
    uint32_t st = 0x00200000u;
    if (joy0_y_ < 0) st |= 8u;
    if (joy0_y_ > 0) st |= 4u;
    if (joy0_x_ < 0) st |= 2u;
    if (joy0_x_ > 0) st |= 1u;
    if (lmb_) st |= (1u << 23);
    if (rmb_) st |= (1u << 22);
    return st;
  }
  uint32_t st = 0x00200000u;
  if (joy_y_ < 0) st |= 8u;
  if (joy_y_ > 0) st |= 4u;
  if (joy_x_ < 0) st |= 2u;
  if (joy_x_ > 0) st |= 1u;
  if (joy_fire_) st |= (1u << 23);
  return st;
}

void Machine::akiko_exec_cd_cmd(uint16_t cmd) {
  const auto& cd = gvp_.cdrom_image();
  if (cmd == 0x0001) {  // Sector-granular DMA read: akiko_cd_count_ sectors from akiko_cd_lba_ into akiko_dma_addr_
    if (!cdrom_inserted()) return;
    uint32_t dst = akiko_dma_addr_ & 0x00FFFFFFu;
    uint8_t sec[2048]{};
    for (uint32_t s = 0; s < akiko_cd_count_; ++s) {
      std::memset(sec, 0, sizeof(sec));
      cd.read_sector(akiko_cd_lba_ + s, sec);
      for (uint32_t i = 0; i < 2048u; ++i) {
        dma_write8(dst + s * 2048u + i, sec[i]);
      }
    }
    akiko_cd_led_frames_ = 15;
    if (hd_turbo_frames_ < 60) hd_turbo_frames_ = 60;
    akiko_intreq_ |= 0x80000000u;
    chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || akiko_irq();
  } else if (cmd == 0x0002) {  // Clear disc-change latch & IRQ
    akiko_disc_changed_ = false;
    akiko_intreq_ = 0;
    chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || akiko_irq();
  } else if (cmd == 0x0003) {  // Read TOC into akiko_dma_addr_
    if (!cdrom_inserted()) return;
    uint32_t dst = akiko_dma_addr_ & 0x00FFFFFFu;
    uint8_t first_trk = cd.tracks.empty() ? 1 : static_cast<uint8_t>(cd.tracks.front().number);
    uint8_t last_trk = cd.tracks.empty() ? 1 : static_cast<uint8_t>(cd.tracks.back().number);
    dma_write8(dst + 0, first_trk);
    dma_write8(dst + 1, last_trk);
    dma_write8(dst + 2, 0);
    dma_write8(dst + 3, 0);
    dma_write8(dst + 4, static_cast<uint8_t>(cd.total_sectors >> 24));
    dma_write8(dst + 5, static_cast<uint8_t>(cd.total_sectors >> 16));
    dma_write8(dst + 6, static_cast<uint8_t>(cd.total_sectors >> 8));
    dma_write8(dst + 7, static_cast<uint8_t>(cd.total_sectors));
    uint32_t off = 8;
    for (const auto& t : cd.tracks) {
      dma_write8(dst + off + 0, 0);
      dma_write8(dst + off + 1, t.is_data ? 0x14 : 0x10);
      dma_write8(dst + off + 2, static_cast<uint8_t>(t.number));
      dma_write8(dst + off + 3, 0);
      dma_write8(dst + off + 4, static_cast<uint8_t>(t.lba_start >> 24));
      dma_write8(dst + off + 5, static_cast<uint8_t>(t.lba_start >> 16));
      dma_write8(dst + off + 6, static_cast<uint8_t>(t.lba_start >> 8));
      dma_write8(dst + off + 7, static_cast<uint8_t>(t.lba_start));
      off += 8;
    }
    akiko_cd_led_frames_ = 8;
  } else if (cmd == 0x0004) {  // Play / Stop Audio
    akiko_audio_playing_ = (akiko_cd_count_ != 0 && cdrom_inserted());
  } else if (cmd == 0x0005) {  // Byte-granular DMA read: akiko_cd_count_ bytes from byte offset akiko_cd_lba_
    if (!cdrom_inserted()) return;
    uint32_t dst = akiko_dma_addr_ & 0x00FFFFFFu;
    uint64_t byte_off = akiko_cd_lba_;
    uint32_t byte_len = akiko_cd_count_;
    uint8_t sec[2048]{};
    uint32_t cached_lba = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < byte_len; ++i) {
      uint64_t cur = byte_off + i;
      uint32_t lba = static_cast<uint32_t>(cur >> 11);
      if (lba != cached_lba) {
        std::memset(sec, 0, sizeof(sec));
        cd.read_sector(lba, sec);
        cached_lba = lba;
      }
      dma_write8(dst + i, sec[cur & 2047u]);
    }
    akiko_cd_led_frames_ = 15;
    if (hd_turbo_frames_ < 60) hd_turbo_frames_ = 60;
    akiko_intreq_ |= 0x80000000u;
    chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || akiko_irq();
  }
}

uint8_t Machine::akiko_read8(uint32_t addr) {
  uint32_t off = addr - 0xB80000u;
  if (off >= 0x1000u && off < 0x1400u && !cd32_nvram_.empty()) {
    return cd32_nvram_[(off - 0x1000u) & 0x3FFu];
  }
  switch (off) {
    case 0x00: return 0xC0;  // Akiko Chip ID $C0CACAFE
    case 0x01: return 0xCA;
    case 0x02: return 0xCA;
    case 0x03: return 0xFE;
    case 0x04: case 0x05: case 0x06: case 0x07:
      return static_cast<uint8_t>(akiko_intreq_ >> ((7 - off) * 8));
    case 0x08: case 0x09: case 0x0A: case 0x0B:
      return static_cast<uint8_t>(akiko_intena_ >> ((11 - off) * 8));
    case 0x10: case 0x11: case 0x12: case 0x13:
      return static_cast<uint8_t>(akiko_dma_addr_ >> ((19 - off) * 8));
    case 0x14: case 0x15: case 0x16: case 0x17:
      return static_cast<uint8_t>(akiko_cd_lba_ >> ((23 - off) * 8));
    case 0x18: case 0x19: case 0x1A: case 0x1B:
      return static_cast<uint8_t>(akiko_cd_count_ >> ((27 - off) * 8));
    case 0x1C: return 0x00;
    case 0x1D: {
      uint8_t st = cfg_.cdrom_enabled ? 0x01 : 0x00;
      if (cdrom_inserted()) {
        st |= 0x12;  // Disc inserted + motor spinning
        const auto& cd = gvp_.cdrom_image();
        if (!cd.tracks.empty() && cd.tracks[0].is_data) st |= 0x08;
      }
      if (akiko_disc_changed_) st |= 0x04;
      if (akiko_audio_playing_) st |= 0x20;
      if (df_enabled_[0] && df_[0].inserted()) st |= 0x40;
      return st;
    }
    case 0x1E: {
      const auto& cd = gvp_.cdrom_image();
      return (cdrom_inserted() && !cd.tracks.empty()) ? static_cast<uint8_t>(cd.tracks.front().number) : 0;
    }
    case 0x1F: {
      const auto& cd = gvp_.cdrom_image();
      return (cdrom_inserted() && !cd.tracks.empty()) ? static_cast<uint8_t>(cd.tracks.back().number) : 0;
    }
    case 0x20: case 0x21: case 0x22: case 0x23: {
      uint32_t val = cdrom_inserted() ? gvp_.cdrom_image().total_sectors : akiko_cfg_;
      return static_cast<uint8_t>(val >> ((0x23 - off) * 8));
    }
    case 0x28: case 0x29: case 0x2A: case 0x2B: {
      uint32_t jp = akiko_joyport_state(0);
      return static_cast<uint8_t>(jp >> ((0x2B - off) * 8));
    }
    case 0x2C: case 0x2D: case 0x2E: case 0x2F: {
      uint32_t jp = akiko_joyport_state(1);
      return static_cast<uint8_t>(jp >> ((0x2F - off) * 8));
    }
    case 0x30: {
      uint8_t v = akiko_i2c_lines_ & 0x80u;
      if ((akiko_i2c_dir_ & 0x40u) != 0) {
        if ((akiko_i2c_lines_ & 0x40u) != 0 && akiko_i2c_sda_out_ != 0) v |= 0x40u;
      } else {
        if (akiko_i2c_sda_out_ != 0) v |= 0x40u;
      }
      return v;
    }
    case 0x32:
      return akiko_i2c_dir_;
    case 0x34:
      return static_cast<uint8_t>((akiko_nvram_addr_ >> 8) & 0x03u);
    case 0x35:
      return static_cast<uint8_t>(akiko_nvram_addr_ & 0xFFu);
    case 0x36:
    case 0x37:
      return cd32_nvram_.empty() ? 0 : cd32_nvram_[akiko_nvram_addr_ & 0x3FFu];
    case 0x38: case 0x39: case 0x3A: case 0x3B:
    case 0x3C: case 0x3D: case 0x3E: case 0x3F: {
      int sub = static_cast<int>(off & 3u);
      akiko_c2p_widx_ = 0;
      uint32_t w = akiko_c2p_out_[akiko_c2p_ridx_ & 7];
      uint8_t b = static_cast<uint8_t>((w >> ((3 - sub) * 8)) & 0xFFu);
      if (sub == 3) akiko_c2p_ridx_ = (akiko_c2p_ridx_ + 1) & 7;
      return b;
    }
    default:
      if (cfg_.cd32_fmv && off >= 0x40u && off < 0x80u) {
        return cd32_fmv_regs_[off - 0x40u];
      }
      return 0;
  }
}

void Machine::akiko_write8(uint32_t addr, uint8_t value) {
  uint32_t off = addr - 0xB80000u;
  if (off >= 0x1000u && off < 0x1400u && !cd32_nvram_.empty()) {
    cd32_nvram_[(off - 0x1000u) & 0x3FFu] = value;
    return;
  }
  if (cfg_.cd32_fmv && off >= 0x40u && off < 0x80u) {
    uint32_t foff = off - 0x40u;
    if (foff >= 4u) cd32_fmv_regs_[foff] = value;
    if (foff == 5u && (value & 0x02u) != 0) {
      // CL450 decode MPEG-1 frame command: populate decoded YUV/RGB frame signature in FMV DRAM
      cd32_fmv_regs_[4] = 0x85u;  // Bit 7=Present, Bit 2=Frame Ready, Bit 0=CL450 Ready
      if (cdtv_fmv_ram_.size() >= 16u) {
        cdtv_fmv_ram_[0] = 'M';
        cdtv_fmv_ram_[1] = 'P';
        cdtv_fmv_ram_[2] = 'E';
        cdtv_fmv_ram_[3] = 'G';
      }
    }
    return;
  }
  auto set_be32 = [](uint32_t& reg, int byte_idx, uint8_t v) {
    int shift = (3 - byte_idx) * 8;
    reg = (reg & ~(0xFFu << shift)) | (static_cast<uint32_t>(v) << shift);
  };
  switch (off) {
    case 0x04: case 0x05: case 0x06: case 0x07:
      set_be32(akiko_intreq_, static_cast<int>(off - 0x04), value);
      chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || akiko_irq();
      break;
    case 0x08: case 0x09: case 0x0A: case 0x0B:
      set_be32(akiko_intena_, static_cast<int>(off - 0x08), value);
      chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || akiko_irq();
      break;
    case 0x10: case 0x11: case 0x12: case 0x13:
      set_be32(akiko_dma_addr_, static_cast<int>(off - 0x10), value);
      break;
    case 0x14: case 0x15: case 0x16: case 0x17:
      set_be32(akiko_cd_lba_, static_cast<int>(off - 0x14), value);
      break;
    case 0x18: case 0x19: case 0x1A: case 0x1B:
      set_be32(akiko_cd_count_, static_cast<int>(off - 0x18), value);
      break;
    case 0x1C:
      akiko_cd_cmd_ = static_cast<uint16_t>((static_cast<uint16_t>(value) << 8) | (akiko_cd_cmd_ & 0x00FFu));
      break;
    case 0x1D:
      akiko_cd_cmd_ = static_cast<uint16_t>((akiko_cd_cmd_ & 0xFF00u) | value);
      akiko_exec_cd_cmd(akiko_cd_cmd_);
      break;
    case 0x20: case 0x21: case 0x22: case 0x23:
      set_be32(akiko_cfg_, static_cast<int>(off - 0x20), value);
      break;
    case 0x30: {
      uint8_t prev_scl = (akiko_i2c_lines_ >> 7) & 1u;
      uint8_t prev_sda = (akiko_i2c_lines_ >> 6) & 1u;
      akiko_i2c_lines_ = value;
      uint8_t scl = (value >> 7) & 1u;
      uint8_t sda = (value >> 6) & 1u;
      if (prev_scl && scl) {
        if (prev_sda && !sda) {  // I2C START
          akiko_i2c_state_ = 1;
          akiko_i2c_bit_ = 0;
          akiko_i2c_shift_ = 0;
          akiko_i2c_sda_out_ = 1;
        } else if (!prev_sda && sda) {  // I2C STOP
          akiko_i2c_state_ = 0;
          akiko_i2c_sda_out_ = 1;
        }
      } else if (!prev_scl && scl && akiko_i2c_state_ != 0) {
        if (akiko_i2c_state_ <= 3) {
          if (akiko_i2c_bit_ < 8) {
            akiko_i2c_shift_ = static_cast<uint8_t>((akiko_i2c_shift_ << 1) | sda);
            ++akiko_i2c_bit_;
            if (akiko_i2c_bit_ == 8) {
              akiko_i2c_sda_out_ = 0;  // ACK
            }
          } else {
            akiko_i2c_bit_ = 0;
            akiko_i2c_sda_out_ = 1;
            if (akiko_i2c_state_ == 1) {
              akiko_i2c_page_ = (akiko_i2c_shift_ >> 1) & 3u;
              akiko_i2c_rw_ = akiko_i2c_shift_ & 1u;
              akiko_i2c_state_ = akiko_i2c_rw_ ? 4 : 2;
            } else if (akiko_i2c_state_ == 2) {
              akiko_i2c_addr_ = akiko_i2c_shift_;
              akiko_i2c_state_ = 3;
            } else if (akiko_i2c_state_ == 3) {
              if (!cd32_nvram_.empty()) {
                uint16_t idx = static_cast<uint16_t>((akiko_i2c_page_ << 8) | akiko_i2c_addr_) & 0x3FFu;
                cd32_nvram_[idx] = akiko_i2c_shift_;
              }
              ++akiko_i2c_addr_;
            }
          }
        } else if (akiko_i2c_state_ == 4) {
          if (akiko_i2c_bit_ < 8) {
            ++akiko_i2c_bit_;
          } else {
            akiko_i2c_bit_ = 0;
            ++akiko_i2c_addr_;
          }
        }
      } else if (prev_scl && !scl && akiko_i2c_state_ == 4) {
        if (akiko_i2c_bit_ < 8 && !cd32_nvram_.empty()) {
          uint16_t idx = static_cast<uint16_t>((akiko_i2c_page_ << 8) | akiko_i2c_addr_) & 0x3FFu;
          akiko_i2c_sda_out_ = (cd32_nvram_[idx] >> (7 - akiko_i2c_bit_)) & 1u;
        } else {
          akiko_i2c_sda_out_ = 1;
        }
      }
      break;
    }
    case 0x32:
      akiko_i2c_dir_ = value;
      break;
    case 0x34:
      akiko_nvram_addr_ = static_cast<uint16_t>(((static_cast<uint16_t>(value) & 0x03u) << 8) | (akiko_nvram_addr_ & 0xFFu));
      break;
    case 0x35:
      akiko_nvram_addr_ = static_cast<uint16_t>((akiko_nvram_addr_ & 0x0300u) | value);
      break;
    case 0x36:
    case 0x37:
      if (!cd32_nvram_.empty()) cd32_nvram_[akiko_nvram_addr_ & 0x3FFu] = value;
      break;
    case 0x38: case 0x39: case 0x3A: case 0x3B:
    case 0x3C: case 0x3D: case 0x3E: case 0x3F: {
      int sub = static_cast<int>(off & 3u);
      akiko_c2p_ridx_ = 0;
      set_be32(akiko_c2p_in_[akiko_c2p_widx_ & 7], sub, value);
      if (sub == 3) {
        akiko_c2p_widx_ = (akiko_c2p_widx_ + 1) & 7;
        akiko_c2p_recompute();
      }
      break;
    }
    default:
      break;
  }
}

uint16_t Machine::akiko_read16(uint32_t addr) {
  return static_cast<uint16_t>((static_cast<uint16_t>(akiko_read8(addr)) << 8) | akiko_read8(addr + 1));
}

void Machine::akiko_write16(uint32_t addr, uint16_t value) {
  akiko_write8(addr, static_cast<uint8_t>(value >> 8));
  akiko_write8(addr + 1, static_cast<uint8_t>(value));
}

uint8_t Machine::toni_read8(uint32_t addr) const {
  uint32_t off = addr & 0x1FFFu;
  auto be32 = [](uint32_t v, uint32_t o) -> uint8_t {
    return static_cast<uint8_t>((v >> ((3u - (o & 3u)) * 8u)) & 0xFFu);
  };
  if (off < 0x0004u) return be32(0x544F4E49u, off);  // 'TONI' (Xilinx XC4013-5PQ208C System Controller U2)
  if (off < 0x0008u) return be32(0x58433430u, off);  // 'XC40' (Xilinx XC4013 FPGA Rev 43.1)
  if (off < 0x000Cu) {
    uint32_t st = 0x80010000u |
                  ((static_cast<uint32_t>(cfg_.walker_ram_mb) & 0xFFu) << 8) |
                  (toni_sysctrl_ & 0xFFu);
    return be32(st, off);
  }
  if (off < 0x0010u) return be32(0x39313432u, off);  // '9142' (VLSI 391425-01 Budgie + Bt101KPJ Video DAC)
  if (off >= 0x0010u && off < 0x0014u) return be32(toni_sysctrl_, off);   // TONI_SYSCTRL ($01000010)
  if (off >= 0x1010u && off < 0x1014u) return be32(toni_dramctrl_, off);  // TONI_DRAMCTRL ($01001010)
  return 0x00u;
}

void Machine::toni_write8(uint32_t addr, uint8_t value) {
  uint32_t off = addr & 0x1FFFu;
  auto set_be32 = [](uint32_t& reg, uint32_t o, uint8_t v) {
    uint32_t sh = (3u - (o & 3u)) * 8u;
    reg = (reg & ~(0xFFu << sh)) | (static_cast<uint32_t>(v) << sh);
  };
  if (off >= 0x0010u && off < 0x0014u) {
    set_be32(toni_sysctrl_, off, value);
  } else if (off >= 0x1010u && off < 0x1014u) {
    set_be32(toni_dramctrl_, off, value);
  }
}

uint8_t Machine::superio_read8(uint32_t addr) {
  // Chips & Technologies F82C735 Super I/O Controller (U29) at $01002000..$01002FFF:
  //   $010023F0: Configuration Index Register
  //   $010023F1: Configuration Data Register (Reg $00=$35 Chip ID, Reg $01=$73 Rev, Reg $07=$35 Device ID)
  //   $010023F2..$010023F7: 82077AA High-Density (1.44 MB / 1.76 MB) Floppy Disk Controller
  //   $010023F8..$010023FF: 16550A FIFO High-Speed Serial UART
  //   $01002378..$0100237F: IEEE-1284 EPP/ECP Bidirectional Parallel Port
  uint32_t off = addr & 0xFFFu;
  if (off == 0x3F0u) return superio_idx_;
  if (off == 0x3F1u) return superio_regs_[superio_idx_];
  if (off >= 0x3F0u && off < 0x3F8u) {
    if (off == 0x3F4u) return 0x80u;  // 82077AA MSR: RQM=1
    return superio_fdc_[off - 0x3F0u];
  }
  if (off >= 0x3F8u && off < 0x400u) {
    if (off == 0x3FDu) return 0x60u;  // 16550A LSR: THRE=1, TEMT=1
    if (off == 0x3FEu) return 0xB0u;  // 16550A MSR: CTS=1, DSR=1, DCD=1
    return superio_uart_[off - 0x3F8u];
  }
  if (off >= 0x378u && off < 0x380u) {
    if (off == 0x379u) return 0xD8u;  // EPP Parallel Status: Not Busy, ACK high, Selected
    return superio_par_[off - 0x378u];
  }
  return 0x00u;
}

void Machine::superio_write8(uint32_t addr, uint8_t value) {
  uint32_t off = addr & 0xFFFu;
  if (off == 0x3F0u) {
    superio_idx_ = value;
  } else if (off == 0x3F1u) {
    if (superio_idx_ != 0x00u && superio_idx_ != 0x01u && superio_idx_ != 0x07u) {
      superio_regs_[superio_idx_] = value;
    }
  } else if (off >= 0x3F2u && off < 0x3F8u) {
    superio_fdc_[off - 0x3F0u] = value;
  } else if (off >= 0x3F8u && off < 0x400u) {
    superio_uart_[off - 0x3F8u] = value;
    if (off == 0x3F8u && (superio_uart_[3] & 0x80u) == 0) {
      serial_out(value);
    }
  } else if (off >= 0x378u && off < 0x380u) {
    superio_par_[off - 0x378u] = value;
    if (off == 0x378u && print_sink_ && cfg_.printer) {
      print_sink_->on_byte(value);
    }
  }
}

void Machine::advance_color_clocks(int ccks) {
  if (ccks > 0) disp_dirty_ = true, cck_total_ += static_cast<uint64_t>(ccks);
  int e = 0;
  for (int i = 0; i < ccks; ++i) {
    chipset_.color_clock();
    if (cfg_.aaa) aaa_.color_clock();
    if (++e_cck_ >= 5) {
      e_cck_ = 0;
      ++e;
    }
  }
  if (e > 0) {
    cia_a_.advance_eclocks(e);
    cia_b_.advance_eclocks(e);
    if (acks_owed_ > 0 || print_sink_ != nullptr) service_printer(e);
    if (key_wait_e_ > 0 || !key_queue_.empty()) service_keyboard(e);
  } else if (print_sink_ != nullptr) {
    print_sink_->on_cycles(cpu_.cycles);
  }
  chipset_.cia_a_irq = cia_a_.irq_line();
  chipset_.cia_b_irq = cia_b_.irq_line();
  chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || net_.irq();
}

void Machine::apply_agnus_contention(bool lock_chip_clock) {
  if (lock_chip_clock) chip_bus_ = true, ++chip_accesses_;
  if (!in_cpu_step_) return;
  int guard = 0;
  while (guard++ < 8) {
    int wait_ccks = chipset_.cpu_chip_wait_ccks();
    if (wait_ccks <= 0) break;
    advance_color_clocks(wait_ccks);
    int wait_cpu = wait_ccks * 2;
    cpu_.cycles += static_cast<uint64_t>(wait_cpu);
    already_clocked_ += wait_cpu;
  }
}

void Machine::apply_zorro2_bus_timing() {
  // Zorro II Fast RAM ($200000..$9FFFFF):
  // - Never suffers Agnus/Alice DMA contention (unless legacy A1000 Zorro I card with kSpeedZorro1)
  // - 16-bit data bus synchronized to 7.09/7.16 MHz Buster/Gary Zorro II bus clock (4 states = 2 CCKs per word).
  //   On a standard 7 MHz 68000 (fast_div_ == 2), Zorro II Fast RAM runs with zero wait states.
  //   On a faster CPU (>7 MHz, fast_div_ > 2), each 16-bit Zorro II bus cycle synchronizes to the 7 MHz Zorro II bus.
  if (ram_exp_.enabled() && ram_exp_.bus_speed() == RamCard::kSpeedZorro1) {
    chip_bus_ = true;
    return;
  }
  if (!in_cpu_step_) return;
  if (ram_exp_.enabled() && ram_exp_.bus_speed() == RamCard::kSpeedCpuLocal) {
    return;  // 32-bit CPU-local card mapped into $200000 window runs at local CPU speed
  }
  if (fast_div_ > 4) {
    cck_accum_ += 1;
    cpu_.cycles += 2;
    already_clocked_ += 2;
  }
}

void Machine::apply_zorro3_bus_timing() {
  // Zorro III Fast RAM ($10000000+ / $40000000+):
  // - 32-bit multiplexed bus arbitrated by Super Buster (CSG 390539-07/09/11) and Fat Gary.
  // - Transfers full 32-bit longwords in a single bus cycle with zero Agnus contention.
  // - Has 1 Super Buster arbitration state when accessed from a >28 MHz local CPU accelerator (fast_div_ > 10),
  //   making it faster than 16-bit Zorro II Fast RAM and slightly slower than direct CPU-slot local Fast RAM.
  if (!in_cpu_step_) return;
  if (fast_div_ > 10) {
    cpu_.cycles += 1;
    already_clocked_ += 1;
  }
}

void Machine::apply_ramsey_bus_timing() {
  // Motherboard 32-Bit CPU Fast RAM ($07000000..$07FFFFFF) controlled by Ramsey (CSG 390541-04 / 390541-07):
  // - Runs at 16/25 MHz motherboard clock with Page Mode (bit 0), Burst Mode (bit 1), and Skip Mode (bit 4).
  // - When a >25 MHz CPU accelerator (fast_div_ > 10) accesses motherboard Ramsey RAM without Burst/Page mode,
  //   it synchronizes to the 25 MHz motherboard bus, whereas $08000000 accelerator local RAM has 0 wait states.
  if (!in_cpu_step_) return;
  if (fast_div_ > 10 && (a3000_scsi_.ramsey_ctrl() & 0x13u) == 0) {
    cpu_.cycles += 1;
    already_clocked_ += 1;
  }
}

void Machine::apply_cia_sync() {
  chip_bus_ = true, ++chip_accesses_;
  if (!in_cpu_step_) return;
  // 8520 CIA peripheral accesses synchronize the CPU to the 709.379 kHz E-clock (1 E = 5 colour clocks).
  int wait_ccks = (5 - e_cck_) % 5 + 2;
  advance_color_clocks(wait_ccks);
  int wait_cpu = wait_ccks * 2;
  cpu_.cycles += static_cast<uint64_t>(wait_cpu);
  already_clocked_ += wait_cpu;
}

uint8_t Machine::read8(uint32_t addr) {
  if (const uint8_t* p = motherboard_ram(addr, 1)) {
    apply_ramsey_bus_timing();
    return *p;
  }
  if ((addr & 0xFFFF0000u) == 0xFF000000u) {
    addr = 0x00E80000u | (addr & 0xFFFFu);
  }
  if (addr >= 0x01000000u) {
    if (!cpu_24bit_bus()) {
      if (cfg_.walker) {
        if (addr < 0x01002000u) return toni_read8(addr);
        if (addr < 0x01003000u) return superio_read8(addr);
        if (!walker_ram_.empty() && (toni_sysctrl_ & 0x80u) != 0 &&
            addr >= walker_ram_base_ && addr - walker_ram_base_ < walker_ram_.size()) {
          return walker_ram_[addr - walker_ram_base_];
        }
      }
      if (!local_.empty() && addr >= 0x08000000u && addr - 0x08000000u < local_.size())
        return local_[addr - 0x08000000u];
      {
        uint8_t v = 0;
        if (a2090_.enabled() && a2090_.mem_read8(addr, v)) return v;
        if (scsi_exp_.enabled() && scsi_exp_.mem_read8(addr, v)) return v;
      }
      if (const uint8_t* p = high_chip_ptr(addr, 1)) return *p;
      if (!a3000_ram_.empty() && addr < 0x08000000u && addr >= 0x08000000u - a3000_ram_.size()) {
        apply_ramsey_bus_timing();
        return a3000_ram_[addr - (0x08000000u - static_cast<uint32_t>(a3000_ram_.size()))];
      }
      if (const uint8_t* p = z3_ptr(addr, 1)) {
        apply_zorro3_bus_timing();
        return *p;
      }
    }
    if (cvppc_.enabled()) {
      uint8_t v = 0;
      if (cvppc_.mem_read8(addr, v)) return v;
    }
    if (addr >= 0x10000000u) {
      uint8_t v = 0;
      if (rtg_.enabled() && rtg_.mem_read8(addr, v)) return v;
      if (net_.enabled() && net_.mem_read8(addr, v)) return v;
      if (a2090_.enabled() && a2090_.mem_read8(addr, v)) return v;
      if (audio_exp_.enabled() && audio_exp_.mem_read8(addr, v)) return v;
      if (scsi_exp_.enabled() && scsi_exp_.mem_read8(addr, v)) return v;
      if (pci_bus_.enabled() && pci_bus_.mem_read8(addr, v)) return v;
    }
    if (!cpu_24bit_bus()) return 0xFF;
  } else if (cvppc_.enabled() && (addr & 0x00FF0000u) == 0x00F00000u) {
    uint8_t v = 0;
    if (cvppc_.mem_read8(addr, v)) return v;
  }
  addr &= 0x00FFFFFF;
  if (addr >= 0x00DE0800u && addr < 0x00DE1000u) {
    return board_name_rom_[addr - 0x00DE0800u];
  }
  if (addr < 0x200000) {
    if (addr < 0x200000 && overlay_on()) {
      if (cfg_.a1000) return a1000_rom_read8(addr);
      uint32_t off = addr & (kick_.size() > 256 * 1024 ? 0x7FFFF : 0x3FFFF);
      if (kick_.size() <= 256 * 1024) off &= 0x3FFFF;
      return rom_at(kick_, off);
    }
    apply_agnus_contention();
    if (cfg_.a500_plus || gayle_active() || cfg_.cd32 || cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 ||
        cfg_.a3000 != 0 || (cfg_.a1000 && !cfg_.a1000_a1050) || chip_.size() >= 1024u * 1024u) {
      return addr < chip_.size() ? chip_[addr] : 0;
    }
    return chip_[addr & (chip_.size() - 1)];
  }
  if (addr >= 0xF80000) {
    if (cfg_.a1000) return a1000_rom_read8(addr);
    return rom_at(kick_, addr - 0xF80000);
  }
  if (ppc_.enabled() && (addr & 0xFFFF00u) == 0xF60000u) {
    uint8_t v = 0;
    if (ppc_.bridge_read8(addr, v)) return v;
  }
  if (bsdsocket_.enabled() && addr >= BsdSocketHost::kBaseAddr && addr < BsdSocketHost::kEndAddr) {
    return bsdsocket_.read8(addr);
  }
  if (winuae_rtg_active() && addr >= 0xF00000u && addr < 0xF10000u) {
    return winuae_rtarea_read8(addr);
  }
  if (!accel_rom_.empty() && addr >= 0xF00000u && addr < 0xF20000u) {
    if (in_cpu_step_ && (cpu_.pc & 0xF80000u) == 0xF80000u) return 0xFF;
    return accel_rom_[(addr - 0xF00000u) % accel_rom_.size()];
  }
  if ((addr & 0xFFF000) == 0xDFF000) {
    apply_agnus_contention();
    uint32_t off12 = addr & 0xFFFu;
    uint32_t off12e = off12 & 0xFFEu;
    if (saga_active() && (off12e == 0x1D0u || off12e == 0x1D2u || off12e == 0x1E6u || off12e >= 0x1ECu)) {
      uint16_t w = read16(addr & ~1u);
      return (addr & 1u) ? static_cast<uint8_t>(w) : static_cast<uint8_t>(w >> 8);
    }
    uint16_t w = (cfg_.aaa && aaa_.handles(off12e)) ? aaa_.read16(off12e) : chipset_.read(addr & 0x1FE);
    return (addr & 1) ? static_cast<uint8_t>(w) : static_cast<uint8_t>(w >> 8);
  }
  if (!slow_.empty()) {
    const uint32_t c0_limit = std::min<uint32_t>(static_cast<uint32_t>(slow_.size()), 0x180000u);
    if (addr >= 0xC00000 && addr - 0xC00000 < c0_limit) {
      // Slow RAM ($C00000..$D7FFFF) is multiplexed through Agnus & Gary and suffers Agnus DMA contention;
      // lock_chip_clock is true unless the user enabled the host Fast (x2) / Turbo CPU speed multiplier (cfg_.cpu_mhz > 7).
      apply_agnus_contention(cfg_.cpu_mhz <= 7);
      return slow_[addr - 0xC00000];
    }
    if (slow_.size() > 0x180000u && addr >= 0xA00000 && addr - 0xA00000 < slow_.size() - 0x180000u) {
      apply_agnus_contention(cfg_.cpu_mhz <= 7);
      return slow_[0x180000u + (addr - 0xA00000)];
    }
  }
  if ((addr & 0xFF0000) == 0xE80000) {
    uint8_t v = 0;
    if (z2_ram_.autoconfig_read(addr, v)) return v;
    if (ram_exp_.autoconfig_read(addr, v)) return v;
    if (a2232_.autoconfig_read(addr, v)) return v;
    if (tiga_.autoconfig_read(addr, v)) return v;
    if (cfg_.a3000 != 0 && in_cpu_step_ && gvp_.autoconfig_read(addr, v)) return v;
    if (rtg_.autoconfig_read(addr, v)) return v;
    if (net_.autoconfig_read(addr, v)) return v;
    if (bsdsocket_.autoconfig_read(addr, v)) return v;
    if (audio_exp_.autoconfig_read(addr, v)) return v;
    if (scsi_exp_.autoconfig_read(addr, v)) return v;
    if (misc_proc_.autoconfig_read(addr, v)) return v;
    if (usb_io_.card_id() != 17 && usb_io_.autoconfig_read(addr, v)) return v;
    if (bridge_.autoconfig_read(addr, v)) return v;
    if (misc_exp_.default_ram_kb() == 0 && misc_exp_.autoconfig_read(addr, v)) return v;
    if (sys_board_.autoconfig_read(addr, v)) return v;
    if (pci_bus_.autoconfig_read(addr, v)) return v;
    if (a2630_.autoconfig_read(addr, v)) return v;
    if (a2090_.autoconfig_read(addr, v)) return v;
    if (gvp_.autoconfig_read(addr, v)) return v;
    return 0xF0;
  }
  if (bsdsocket_.enabled()) {
    uint8_t v = 0;
    if (bsdsocket_.configured_read(addr, v)) return v;
  }
  if (z2_ram_.enabled()) {
    uint8_t v = 0;
    if (z2_ram_.mem_read8(addr, v)) {
      apply_zorro2_bus_timing();
      return v;
    }
  }
  if (a2232_.enabled()) {
    uint8_t v = 0;
    if (a2232_.mem_read8(addr, v)) return v;
  }
  if (a2630_.enabled()) {
    uint8_t v = 0;
    if (a2630_.mem_read8(addr, v)) return v;
  }
  if (a2090_.enabled()) {
    uint8_t v = 0;
    if (a2090_.mem_read8(addr, v)) return v;
  }
  if (tiga_.enabled()) {
    uint8_t v = 0;
    if (tiga_.mem_read8(addr, v)) return v;
  }
  if (rtg_.enabled()) {
    uint8_t v = 0;
    if (rtg_.mem_read8(addr, v)) return v;
  }
  if (net_.enabled()) {
    uint8_t v = 0;
    if (net_.mem_read8(addr, v)) return v;
  }
  if (audio_exp_.enabled()) {
    uint8_t v = 0;
    if (audio_exp_.mem_read8(addr, v)) return v;
  }
  if (usb_io_.enabled() && usb_io_.card_id() != 17) {
    uint8_t v = 0;
    if (usb_io_.mem_read8(addr, v)) return v;
  }
  if (bridge_.enabled()) {
    uint8_t v = 0;
    if (bridge_.mem_read8(addr, v)) return v;
  }
  if (misc_exp_.enabled()) {
    uint8_t v = 0;
    if (misc_exp_.mem_read8(addr, v)) return v;
  }
  if (sys_board_.enabled()) {
    uint8_t v = 0;
    if (sys_board_.mem_read8(addr, v)) return v;
  }
  if (pci_bus_.enabled() || (addr & 0xFFFF00u) == 0xE9F300u) {
    uint8_t v = 0;
    if (pci_bus_.mem_read8(addr, v)) return v;
  }
  if (scsi_exp_.enabled()) {
    uint8_t v = 0;
    if (scsi_exp_.mem_read8(addr, v)) return v;
  }
  if (misc_proc_.enabled() || misc_proc_.manuf_id() != 0) {
    uint8_t v = 0;
    if (misc_proc_.mem_read8(addr, v)) return v;
  }
  if (misc_proc_.is_pistorm() && (addr & 0xFFFF00u) == 0xE9F000u) {
    // PiStorm / Emu68 / Raspberry Pi 3A+ (2GB RAM + BCM43455 WiFi) Hardware & DeviceTree Register Window
    uint32_t off = addr & 0xFFu;
    auto rd_be32 = [](uint32_t w, uint32_t o) -> uint8_t {
      return static_cast<uint8_t>((w >> ((3u - (o & 3u)) * 8u)) & 0xFFu);
    };
    auto rd_be16 = [](uint16_t w, uint32_t o) -> uint8_t {
      return static_cast<uint8_t>((w >> ((1u - (o & 1u)) * 8u)) & 0xFFu);
    };
    if (off < 0x04u) return rd_be32(0x50493341u, off);  // 'PI3A' (Raspberry Pi 3 Model A+ signature)
    if (off < 0x08u) return rd_be32(2048u, off);        // 2048 MB (2 GB LPDDR2 RAM)
    if (off < 0x0Cu) return rd_be32(0x01010001u, off);  // Emu68 v1.1.0 + BCM43455 WiFi Connected + SD Card Ready
    if (off < 0x10u) return rd_be32(1400u, off);        // 1400 MHz Broadcom BCM2837B0 Quad-Core Cortex-A53
    if (off < 0x12u) return rd_be16(5195u, off);        // 0x144B (5195 Emu68 Manufacturer ID)
    if (off < 0x14u) return rd_be16(0xDEBEu, off);      // 0xDEBE (57022 PiStorm Manufacturer ID)
    if (off < 0x16u) return rd_be16(425u, off);         // 42.5 C SoC temperature
    if (off < 0x18u) return rd_be16(static_cast<uint16_t>(misc_proc_.card_id()), off);
    return 0;
  }
  if (gvp_.enabled()) {
    uint8_t v = 0;
    if (gvp_.fast_ram_read8(addr, v)) {
      apply_zorro2_bus_timing();
      return v;
    }
    if (gvp_.configured_read(addr, v)) return v;
  }
  if ((addr & 0xFF0000) == 0xBF0000) {
    apply_cia_sync();
    refresh_cia_ports();
    int reg = (addr >> 8) & 0xF;
    if ((addr & 0xF000) == 0xE000) {
      if (reg == 1 && sys_board_.enabled()) {
        uint8_t sb_pb = 0;
        if (sys_board_.cia_a_portb_read(sb_pb)) {
          cia_a_.pb_input = sb_pb;
        }
      } else if (reg == 1 && audio_exp_.has_sampler() && cia_a_.ddrb() == 0) {
        cia_a_.pb_input = audio_exp_.sample_parallel_port(cia_b_.pra());
      }
      return cia_a_.read(reg);
    }
    if ((addr & 0xF000) == 0xD000) return cia_b_.read(reg);
    return 0xFF;
  }
  if (rtc_active() && (addr & 0xFFFFC0) == 0xDC0000) {
    return rtc_read(addr);
  }
  if ((cfg_.cdtv || a570_active()) && addr >= 0xDC8000 && addr < 0xDD0000 && !cdtv_sram_.empty()) {
    return cdtv_sram_[(addr - 0xDC8000) & (cdtv_sram_.size() - 1)];
  }
  if (cfg_.a4000 != 0 && addr >= 0xDD2000 && addr < 0xDD4000) {
    return a4000_ide_read8(addr);
  }
  if ((cfg_.a3000 != 0 && (addr & 0xFF0000) == 0xDD0000) ||
      ((cfg_.a3000 != 0 || cfg_.a4000 != 0) && (addr & 0xFFFF00) == 0xDE0000)) {
    return a3000_scsi_.read8(addr);
  }
  if (cfg_.cd32 && addr >= 0xB80000 && addr < 0xB90000) {
    return akiko_read8(addr);
  }
  if (cfg_.cdtv && cfg_.cdtv_fmv && addr >= 0xB80000 && addr < 0xB90000) {
    uint32_t off = addr - 0xB80000;
    if (off < 16) return cdtv_fmv_regs_[off];
    if (!cdtv_fmv_ram_.empty()) return cdtv_fmv_ram_[(off - 16) % cdtv_fmv_ram_.size()];
  }
  if (ide_active() && (addr & 0xFF0000) == 0xDA0000) {
    return gayle_read8(addr);
  }
  if ((gayle_active() || misc_proc_.has_ide()) && (addr & 0xFFF000) == 0xDE1000) {
    return gayle_read8(addr);
  }
  if (gayle_active() && pcmcia_.card_present()) {
    if (addr >= 0x600000 && addr < 0xA00000) return pcmcia_.mem_read8(addr - 0x600000);
    if (addr >= 0xA00000 && addr < 0xA20000) return pcmcia_.attr_read8(addr - 0xA00000);
    if (addr >= 0xA20000 && addr < 0xA60000) return pcmcia_.io_read8(addr - 0xA20000);
  }
  if (!cfg_.a500_plus && !gayle_active() && !cfg_.cdtv && !cfg_.cd32 && addr >= 0xC00000 && addr < 0xDC0000) {
    apply_agnus_contention();
    uint16_t w = chipset_.read(addr & 0x1FE);
    return (addr & 1) ? static_cast<uint8_t>(w) : static_cast<uint8_t>(w >> 8);
  }
  if (addr >= 0xE00000 && addr < 0xE80000) {
    if (!cfg_.cdtv && !ext_.empty()) return rom_at(ext_, addr - 0xE00000);
  }
  if ((cfg_.cdtv || a570_active()) && addr >= 0xF00000 && addr < 0xF80000) {
    if (!ext_.empty()) return rom_at(ext_, addr - 0xF00000);
  }
  if (cfg_.cd32 && cfg_.cd32_fmv && addr >= 0xF00000 && addr < 0xF80000) {
    if (addr < 0xF40000 && !cd32_fmv_rom_.empty()) {
      return cd32_fmv_rom_[(addr - 0xF00000) % cd32_fmv_rom_.size()];
    }
    if (addr >= 0xF40000 && !cdtv_fmv_ram_.empty()) {
      return cdtv_fmv_ram_[(addr - 0xF40000) % cdtv_fmv_ram_.size()];
    }
  }
  if (chip_bus_addr(addr)) chip_bus_ = true;
  return 0;
}

void Machine::write8(uint32_t addr, uint8_t value) {
  if (uint8_t* p = motherboard_ram(addr, 1)) {
    apply_ramsey_bus_timing();
    *p = value;
    return;
  }
  if ((addr & 0xFFFF0000u) == 0xFF000000u) {
    addr = 0x00E80000u | (addr & 0xFFFFu);
  }
  if (addr >= 0x01000000u) {
    if (!cpu_24bit_bus()) {
      if (cfg_.walker) {
        if (addr < 0x01002000u) { toni_write8(addr, value); return; }
        if (addr < 0x01003000u) { superio_write8(addr, value); return; }
        if (!walker_ram_.empty() && (toni_sysctrl_ & 0x80u) != 0 &&
            addr >= walker_ram_base_ && addr - walker_ram_base_ < walker_ram_.size()) {
          walker_ram_[addr - walker_ram_base_] = value;
          return;
        }
      }
      if (!local_.empty() && addr >= 0x08000000u && addr - 0x08000000u < local_.size()) {
        local_[addr - 0x08000000u] = value;
        return;
      }
      if (a2090_.enabled() && a2090_.mem_write8(addr, value)) {
        chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq();
        return;
      }
      if (scsi_exp_.enabled() && scsi_exp_.mem_write8(addr, value)) return;
      if (uint8_t* p = high_chip_ptr(addr, 1)) {
        *p = value;
        return;
      }
      if (!a3000_ram_.empty() && addr < 0x08000000u && addr >= 0x08000000u - a3000_ram_.size()) {
        apply_ramsey_bus_timing();
        a3000_ram_[addr - (0x08000000u - static_cast<uint32_t>(a3000_ram_.size()))] = value;
        return;
      }
      if (uint8_t* p = z3_ptr(addr, 1)) {
        apply_zorro3_bus_timing();
        *p = value;
        return;
      }
    }
    if (cvppc_.enabled() && cvppc_.mem_write8(addr, value)) {
      disp_dirty_ = true;
      return;
    }
    if (addr >= 0x10000000u) {
      if (rtg_.enabled() && rtg_.mem_write8(addr, value)) {
        disp_dirty_ = true;
        return;
      }
      if (net_.enabled() && net_.mem_write8(addr, value)) {
        chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || net_.irq();
        return;
      }
      if (a2090_.enabled() && a2090_.mem_write8(addr, value)) {
        chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq();
        return;
      }
      if (audio_exp_.enabled() && audio_exp_.mem_write8(addr, value)) return;
      if (scsi_exp_.enabled() && scsi_exp_.mem_write8(addr, value)) return;
      if (pci_bus_.enabled() && pci_bus_.mem_write8(addr, value)) return;
    }
    if (!cpu_24bit_bus()) return;
  } else if (cvppc_.enabled() && (addr & 0x00FF0000u) == 0x00F00000u) {
    if (cvppc_.mem_write8(addr, value)) {
      disp_dirty_ = true;
      return;
    }
  }
  addr &= 0x00FFFFFF;
  if (addr < 0x200000) {
    apply_agnus_contention();
    if (cfg_.a500_plus || gayle_active() || cfg_.cd32 || cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 ||
        cfg_.a3000 != 0 || (cfg_.a1000 && !cfg_.a1000_a1050) || chip_.size() >= 1024u * 1024u) {
      if (addr < chip_.size()) chip_[addr] = value;
      return;
    }
    chip_[addr & (chip_.size() - 1)] = value;
    return;
  }
  if (bsdsocket_.enabled() && addr >= BsdSocketHost::kRamBase && addr < BsdSocketHost::kEndAddr) {
    bsdsocket_.write8(addr, value);
    return;
  }
  if (ppc_.enabled() && (addr & 0xFFFF00u) == 0xF60000u) {
    if (ppc_.bridge_write8(addr, value)) {
      chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || ppc_.irq_to_68k();
      return;
    }
  }
  if ((addr & 0xFFF000) == 0xDFF000) {
    apply_agnus_contention();
    uint32_t off = addr & 0xFFFu;
    if ((off & 1) == 0) {
      custom_hi_pending_ = true;
      custom_hi_off_ = off & ~1u;
      custom_hi_ = value;
      return;
    }
    if (custom_hi_pending_ && custom_hi_off_ + 1 == (off & ~1u) + 1 && (off & 1)) {
      uint16_t wval = static_cast<uint16_t>((custom_hi_ << 8) | value);
      custom_hi_pending_ = false;
      if (saga_active() &&
          (custom_hi_off_ == 0x1D0u || custom_hi_off_ == 0x1D2u || custom_hi_off_ == 0x1E6u || custom_hi_off_ >= 0x1ECu)) {
        write16(0xDFF000u | custom_hi_off_, wval);
        return;
      }
      if (cfg_.aaa && aaa_.handles(custom_hi_off_)) aaa_.write16(custom_hi_off_, wval);
      else chipset_.write(custom_hi_off_ & 0x1FEu, wval);
      return;
    }
    uint16_t cur = (cfg_.aaa && aaa_.handles(off & ~1u)) ? aaa_.read16(off & ~1u) : chipset_.read(off & 0x1FEu);
    if (cfg_.aaa && aaa_.handles(off & ~1u))
      aaa_.write16(off & ~1u, static_cast<uint16_t>((cur & 0xFF00) | value));
    else
      chipset_.write(off & 0x1FEu, static_cast<uint16_t>((cur & 0xFF00) | value));
    return;
  }
  if (!slow_.empty()) {
    const uint32_t c0_limit = std::min<uint32_t>(static_cast<uint32_t>(slow_.size()), 0x180000u);
    if (addr >= 0xC00000 && addr - 0xC00000 < c0_limit) {
      apply_agnus_contention(cfg_.cpu_mhz <= 7);
      slow_[addr - 0xC00000] = value;
      return;
    }
    if (slow_.size() > 0x180000u && addr >= 0xA00000 && addr - 0xA00000 < slow_.size() - 0x180000u) {
      apply_agnus_contention(cfg_.cpu_mhz <= 7);
      slow_[0x180000u + (addr - 0xA00000)] = value;
      return;
    }
  }
  if ((addr & 0xFF0000) == 0xE80000) {
    if (z2_ram_.autoconfig_write(addr, value)) return;
    if (ram_exp_.autoconfig_write(addr, value)) return;
    if (a2232_.autoconfig_write(addr, value)) return;
    if (tiga_.autoconfig_write(addr, value)) return;
    if (cfg_.a3000 != 0 && in_cpu_step_ && gvp_.autoconfig_write(addr, value)) return;
    if (rtg_.autoconfig_write(addr, value)) return;
    if (net_.autoconfig_write(addr, value)) return;
    if (bsdsocket_.autoconfig_write(addr, value)) return;
    if (audio_exp_.autoconfig_write(addr, value)) return;
    if (scsi_exp_.autoconfig_write(addr, value)) return;
    if (misc_proc_.autoconfig_write(addr, value)) return;
    if (usb_io_.card_id() != 17 && usb_io_.autoconfig_write(addr, value)) return;
    if (bridge_.autoconfig_write(addr, value)) return;
    if (misc_exp_.default_ram_kb() == 0 && misc_exp_.autoconfig_write(addr, value)) return;
    if (sys_board_.autoconfig_write(addr, value)) return;
    if (pci_bus_.autoconfig_write(addr, value)) return;
    if (a2630_.autoconfig_write(addr, value)) return;
    if (a2090_.autoconfig_write(addr, value)) return;
    if (gvp_.autoconfig_write(addr, value)) return;
  }
  if (z2_ram_.enabled() && z2_ram_.mem_write8(addr, value)) {
    apply_zorro2_bus_timing();
    return;
  }
  if (a2232_.enabled() && a2232_.mem_write8(addr, value)) return;
  if (a2630_.enabled() && a2630_.mem_write8(addr, value)) return;
  if (a2090_.enabled() && a2090_.mem_write8(addr, value)) return;
  if (tiga_.enabled() && tiga_.mem_write8(addr, value)) return;
  if (rtg_.enabled() && rtg_.mem_write8(addr, value)) {
    disp_dirty_ = true;
    return;
  }
  if (net_.enabled() && net_.mem_write8(addr, value)) {
    chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || net_.irq();
    return;
  }
  if (audio_exp_.enabled() && audio_exp_.mem_write8(addr, value)) {
    return;
  }
  if (usb_io_.enabled() && usb_io_.card_id() != 17 && usb_io_.mem_write8(addr, value)) {
    return;
  }
  if (bridge_.enabled() && bridge_.mem_write8(addr, value)) {
    return;
  }
  if (misc_exp_.enabled() && misc_exp_.mem_write8(addr, value)) {
    return;
  }
  if (sys_board_.enabled() && sys_board_.mem_write8(addr, value)) {
    return;
  }
  if ((pci_bus_.enabled() || (addr & 0xFFFF00u) == 0xE9F300u) && pci_bus_.mem_write8(addr, value)) {
    return;
  }
  if (scsi_exp_.enabled() && scsi_exp_.mem_write8(addr, value)) {
    return;
  }
  if ((misc_proc_.enabled() || misc_proc_.manuf_id() != 0) && misc_proc_.mem_write8(addr, value)) {
    return;
  }
  if (gvp_.enabled()) {
    if (gvp_.fast_ram_write8(addr, value)) {
      apply_zorro2_bus_timing();
      return;
    }
    if (gvp_.configured_write(addr, value)) return;
  }
  if (cfg_.a1000 && addr >= 0xF80000) {
    chip_bus_ = true;
    if (addr < 0xFC0000) {
      if (!wcs_locked_) {
        wcs_locked_ = true;
        note("A1000 WCS locked\n");
      }
    } else if (!wcs_locked_ && !wcs_.empty()) {
      wcs_[addr & 0x3FFFF] = value;
    }
    return;
  }
  if ((addr & 0xFF0000) == 0xBF0000) {
    apply_cia_sync();
    int reg = (addr >> 8) & 0xF;
    if ((addr & 0xF000) == 0xE000) {
      cia_a_.write(reg, value);
      if (reg == 1 && sys_board_.enabled()) sys_board_.cia_a_portb_write(value);
      if (reg == 1 && cia_a_.consume_pc_strobe()) parallel_strobe();
      if (reg == 14 && cia_a_.consume_kbd_ack() && key_wait_e_ > 140) key_wait_e_ = 140;
    } else if ((addr & 0xF000) == 0xD000) {
      uint8_t prev = cia_b_.prb();
      cia_b_.write(reg, value);
      if (reg == 0 && sys_board_.enabled()) sys_board_.cia_b_porta_write(value);
      if (reg == 1) {
        refresh_cia_ports();
        if ((prev & 1) && (value & 1) == 0) {
          bool towards_zero = (value & 2) != 0;
          for (int i = 0; i < 4; ++i) {
            if (df_enabled_[i] && (value & (0x08 << i)) == 0) {
              df_[i].step(towards_zero);
              if (df_[i].inserted() && floppy_turbo_frames_ < 100) floppy_turbo_frames_ = 100;
            }
          }
        }
      }
    }
    refresh_cia_ports();
    return;
  }
  if (rtc_active() && (addr & 0xFFFFC0) == 0xDC0000) {
    rtc_write(addr, value);
    return;
  }
  if ((cfg_.cdtv || a570_active()) && addr >= 0xDC8000 && addr < 0xDD0000 && !cdtv_sram_.empty()) {
    cdtv_sram_[(addr - 0xDC8000) & (cdtv_sram_.size() - 1)] = value;
    return;
  }
  if (cfg_.a4000 != 0 && addr >= 0xDD2000 && addr < 0xDD4000) {
    a4000_ide_write8(addr, value);
    return;
  }
  if ((cfg_.a3000 != 0 && (addr & 0xFF0000) == 0xDD0000) ||
      ((cfg_.a3000 != 0 || cfg_.a4000 != 0) && (addr & 0xFFFF00) == 0xDE0000)) {
    a3000_scsi_.write8(addr, value);
    return;
  }
  if (cfg_.cd32 && addr >= 0xB80000 && addr < 0xB90000) {
    akiko_write8(addr, value);
    return;
  }
  if (cfg_.cdtv && cfg_.cdtv_fmv && addr >= 0xB80000 && addr < 0xB90000) {
    uint32_t off = addr - 0xB80000;
    if (off < 16) {
      if (off >= 2) cdtv_fmv_regs_[off] = value;
    } else if (!cdtv_fmv_ram_.empty()) {
      cdtv_fmv_ram_[(off - 16) % cdtv_fmv_ram_.size()] = value;
    }
    return;
  }
  if (cfg_.cd32 && cfg_.cd32_fmv && addr >= 0xF40000 && addr < 0xF80000 && !cdtv_fmv_ram_.empty()) {
    cdtv_fmv_ram_[(addr - 0xF40000) % cdtv_fmv_ram_.size()] = value;
    return;
  }
  if (ide_active() && (addr & 0xFF0000) == 0xDA0000) {
    gayle_write8(addr, value);
    return;
  }
  if ((gayle_active() || misc_proc_.has_ide()) && (addr & 0xFFF000) == 0xDE1000) {
    gayle_write8(addr, value);
    return;
  }
  if (gayle_active() && pcmcia_.card_present()) {
    if (addr >= 0x600000 && addr < 0xA00000) { pcmcia_.mem_write8(addr - 0x600000, value); return; }
    if (addr >= 0xA00000 && addr < 0xA20000) { pcmcia_.attr_write8(addr - 0xA00000, value); return; }
    if (addr >= 0xA20000 && addr < 0xA60000) { pcmcia_.io_write8(addr - 0xA20000, value); return; }
  }
  if (!cfg_.a500_plus && !gayle_active() && !cfg_.cdtv && !cfg_.cd32 && addr >= 0xC00000 && addr < 0xDC0000) {
    apply_agnus_contention();
    uint32_t off = addr & 0x1FF;
    if ((off & 1) == 0) {
      custom_hi_pending_ = true;
      custom_hi_off_ = off & ~1u;
      custom_hi_ = value;
      return;
    }
    if (custom_hi_pending_ && custom_hi_off_ + 1 == (off & ~1u) + 1 && (off & 1)) {
      chipset_.write(custom_hi_off_, static_cast<uint16_t>((custom_hi_ << 8) | value));
      custom_hi_pending_ = false;
      return;
    }
    uint16_t cur = chipset_.read(off & ~1u);
    chipset_.write(off & ~1u, static_cast<uint16_t>((cur & 0xFF00) | value));
    return;
  }
  if (chip_bus_addr(addr)) chip_bus_ = true;
}

uint16_t Machine::read16(uint32_t addr) {
  if ((addr & 0xFFFF0000u) == 0xFF000000u) {
    addr = 0x00E80000u | (addr & 0xFFFFu);
  }
  if (in_cpu_step_ && addr == cpu_.a[4] && addr != showconfig_patched_addr_ && addr >= 0x400u) {
    maybe_populate_showconfig_table(addr);
  }
  // Nearly all accesses are to the motherboard's Fast RAM or to Kickstart. No card can be there.
  if (const uint8_t* p = motherboard_ram(addr, 2)) {
    apply_ramsey_bus_timing();
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
  }
  if ((addr & 0xFFF80001u) == 0x00F80000u && !cfg_.a1000 && !kick_.empty()) {
    const uint32_t off = (addr - 0x00F80000u) & (kick_.size() == 256 * 1024 ? 0x3FFFFu : 0x7FFFFu);
    if (off + 1 < kick_.size()) return static_cast<uint16_t>((static_cast<uint16_t>(kick_[off]) << 8) | kick_[off + 1]);
  }
  if ((addr & ~7u) == PcShare::kRegisters && pc_share_.on()) {
    return addr < PcShare::kRegisters + 4 ? 0 : static_cast<uint16_t>(PcShare::kMagic >> (addr & 2 ? 0 : 16));
  }
  if (addr >= 0x01000000u) {
    if (!cpu_24bit_bus()) {
      if (cfg_.walker) {
        if (addr + 1 < 0x01002000u) {
          return static_cast<uint16_t>((static_cast<uint16_t>(toni_read8(addr)) << 8) | toni_read8(addr + 1));
        }
        if (addr >= 0x01002000u && addr + 1 < 0x01003000u) {
          return static_cast<uint16_t>((static_cast<uint16_t>(superio_read8(addr)) << 8) | superio_read8(addr + 1));
        }
        if (!walker_ram_.empty() && (toni_sysctrl_ & 0x80u) != 0 &&
            addr >= walker_ram_base_ && addr + 1 - walker_ram_base_ < walker_ram_.size()) {
          uint32_t off = addr - walker_ram_base_;
          return static_cast<uint16_t>((static_cast<uint16_t>(walker_ram_[off]) << 8) | walker_ram_[off + 1]);
        }
      }
      if (!local_.empty() && addr >= 0x08000000u && addr + 1 - 0x08000000u < local_.size()) {
        uint32_t off = addr - 0x08000000u;
        return static_cast<uint16_t>((static_cast<uint16_t>(local_[off]) << 8) | local_[off + 1]);
      }
      if (a2090_.enabled()) {
        uint16_t v16 = 0;
        if (a2090_.mem_read16(addr, v16)) return v16;
      }
      if (const uint8_t* p = high_chip_ptr(addr, 2)) {
        return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
      }
      if (!a3000_ram_.empty() && addr < 0x08000000u && addr + 1 < 0x08000000u &&
          addr >= 0x08000000u - a3000_ram_.size()) {
        apply_ramsey_bus_timing();
        uint32_t off = addr - (0x08000000u - static_cast<uint32_t>(a3000_ram_.size()));
        return static_cast<uint16_t>((static_cast<uint16_t>(a3000_ram_[off]) << 8) | a3000_ram_[off + 1]);
      }
      if (const uint8_t* p = z3_ptr(addr, 2)) {
        apply_zorro3_bus_timing();
        return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
      }
    }
    if (cvppc_.enabled()) {
      uint8_t hi = 0, lo = 0;
      if (cvppc_.mem_read8(addr, hi) && cvppc_.mem_read8(addr + 1, lo)) {
        return static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
      }
    }
    if (addr >= 0x10000000u) {
      uint16_t v16 = 0;
      if (rtg_.enabled() && rtg_.mem_read16(addr, v16)) return v16;
      if (a2090_.enabled() && a2090_.mem_read16(addr, v16)) return v16;
    }
    if (!cpu_24bit_bus()) return 0xFFFF;
  } else if (cvppc_.enabled() && (addr & 0x00FF0000u) == 0x00F00000u) {
    uint8_t hi = 0, lo = 0;
    if (cvppc_.mem_read8(addr, hi) && cvppc_.mem_read8(addr + 1, lo)) {
      return static_cast<uint16_t>((static_cast<uint16_t>(hi) << 8) | lo);
    }
  }
  uint32_t a24 = addr & 0x00FFFFFFu;
  if (a24 >= 0x00DE0800u && a24 + 1 < 0x00DE1000u) {
    uint32_t off = a24 - 0x00DE0800u;
    return static_cast<uint16_t>((static_cast<uint16_t>(board_name_rom_[off]) << 8) | board_name_rom_[off + 1]);
  }
  if (a24 + 1 < 0x200000) {
    if (!overlay_on()) {
      apply_agnus_contention();
      if (cfg_.a500_plus || gayle_active() || cfg_.cd32 || cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 ||
          cfg_.a3000 != 0 || (cfg_.a1000 && !cfg_.a1000_a1050) || chip_.size() >= 1024u * 1024u) {
        if (a24 + 1 < chip_.size()) {
          return static_cast<uint16_t>((static_cast<uint16_t>(chip_[a24]) << 8) | chip_[a24 + 1]);
        }
        return 0;
      }
      uint32_t off = a24 & (chip_.size() - 1);
      if (off + 1 < chip_.size()) {
        return static_cast<uint16_t>((static_cast<uint16_t>(chip_[off]) << 8) | chip_[off + 1]);
      }
    }
  } else if (!cfg_.cdtv && a24 >= 0xE00000 && a24 + 1 < 0xE80000 && !ext_.empty()) {
    return static_cast<uint16_t>((static_cast<uint16_t>(rom_at(ext_, a24 - 0xE00000)) << 8) |
                                 rom_at(ext_, a24 + 1 - 0xE00000));
  } else if ((cfg_.cdtv || a570_active()) && a24 >= 0xF00000 && a24 + 1 < 0xF80000 && !ext_.empty()) {
    return static_cast<uint16_t>((static_cast<uint16_t>(rom_at(ext_, a24 - 0xF00000)) << 8) |
                                 rom_at(ext_, a24 + 1 - 0xF00000));
  } else if (bsdsocket_.enabled() && a24 >= BsdSocketHost::kBaseAddr && a24 + 1 < BsdSocketHost::kEndAddr) {
    return static_cast<uint16_t>((static_cast<uint16_t>(bsdsocket_.read8(a24)) << 8) |
                                 bsdsocket_.read8(a24 + 1));
  } else if (winuae_rtg_active() && a24 >= 0xF00000u && a24 + 1 < 0xF10000u) {
    return static_cast<uint16_t>((static_cast<uint16_t>(winuae_rtarea_read8(a24)) << 8) |
                                 winuae_rtarea_read8(a24 + 1));
  } else if (!cfg_.a1000 && a24 >= 0xF80000 && !kick_.empty()) {
    uint32_t off = a24 - 0xF80000;
    if (kick_.size() == 256 * 1024) off &= (256 * 1024 - 1);
    if (off + 1 < kick_.size()) {
      return static_cast<uint16_t>((static_cast<uint16_t>(kick_[off]) << 8) | kick_[off + 1]);
    }
  } else if (cfg_.a1000 && a24 >= 0xF80000 && a24 + 1 <= 0xFFFFFF) {
    return static_cast<uint16_t>((static_cast<uint16_t>(a1000_rom_read8(a24)) << 8) | a1000_rom_read8(a24 + 1));
  } else if (!slow_.empty() && a24 >= 0xC00000 &&
             a24 + 1 < 0xC00000 + std::min<uint32_t>(static_cast<uint32_t>(slow_.size()), 0x180000u)) {
    apply_agnus_contention(cfg_.cpu_mhz <= 7);
    uint32_t off = a24 - 0xC00000;
    return static_cast<uint16_t>((static_cast<uint16_t>(slow_[off]) << 8) | slow_[off + 1]);
  } else if ((a24 & 0xFFF000) == 0xDFF000) {
    apply_agnus_contention();
    uint32_t off12 = a24 & 0xFFEu;
    if (saga_active() && (off12 == 0x1D0u || off12 == 0x1D2u || off12 == 0x1E6u || off12 >= 0x1ECu)) {
      if (off12 == 0x1D0u) return saga_spr_x_;
      if (off12 == 0x1D2u) return saga_spr_y_;
      if (off12 == 0x1E6u || off12 == 0x1F6u) return saga_modulo_;
      if (off12 == 0x1ECu) return static_cast<uint16_t>(saga_plane_ptr_ >> 16);
      if (off12 == 0x1EEu) return static_cast<uint16_t>(saga_plane_ptr_ & 0xFFFFu);
      if (off12 == 0x1F4u) return saga_vidmode_;
      if (off12 == 0x300u) return saga_hpixel_;
      if (off12 == 0x308u) return saga_vpixel_;
      if (off12 >= 0x302u && off12 <= 0x310u) {
        return saga_timing_[(off12 - 0x302u) >> 1];
      }
      if (off12 == 0x3FCu) return 0x0724u;  // Vampire V4 Standalone / Firebird Board ID + x12 multiplier
      if (off12 == 0x3FEu) return 9480u;    // Apollo V4 Core Revision (>= r8900)
      if (off12 >= 0x400u && off12 < 0x800u) {
        uint8_t cidx = static_cast<uint8_t>((off12 - 0x400u) >> 2);
        uint32_t rgb = rtg_.clut(cidx) & 0x00FFFFFFu;
        return (off12 & 2u) ? static_cast<uint16_t>(rgb & 0xFFFFu) : static_cast<uint16_t>(rgb >> 16);
      }
      if (off12 >= 0x800u && off12 < 0x880u) {
        uint32_t row = ((off12 - 0x800u) >> 2) & 0x0Fu;
        return (off12 & 2u) ? static_cast<uint16_t>(saga_spr_bits_[row] & 0xFFFFu)
                            : static_cast<uint16_t>(saga_spr_bits_[row] >> 16);
      }
      return 0;
    }
    if (off12 == 0x014u && sys_board_.has_periscope_ppi()) {
      return static_cast<uint16_t>((chipset_.read(0x014u) & 0xFF00u) | sys_board_.periscope_position());
    }
    if (cfg_.aaa && aaa_.handles(off12)) return aaa_.read16(off12);
    return chipset_.read(a24 & 0x1FE);
  } else if (gvp_.enabled()) {
    uint16_t w = 0;
    if (gvp_.fast_ram_read16(a24, w)) {
      apply_zorro2_bus_timing();
      return w;
    }
  }
  if (cfg_.cd32 && a24 >= 0xB80000 && a24 + 1 < 0xB90000) {
    return akiko_read16(a24);
  }
  if (cfg_.a4000 != 0 && a24 >= 0xDD2000 && a24 + 1 < 0xDD4000) {
    return a4000_ide_read16(a24);
  }
  if (ide_active() && (a24 & 0xFF0000) == 0xDA0000) {
    return gayle_read16(a24);
  }
  if ((gayle_active() || misc_proc_.has_ide()) && (a24 & 0xFFF000) == 0xDE1000) {
    return gayle_read16(a24);
  }
  if (gayle_active() && pcmcia_.card_present()) {
    if (a24 >= 0x600000 && a24 + 1 < 0xA00000) return pcmcia_.mem_read16(a24 - 0x600000);
    if (a24 >= 0xA20000 && a24 + 1 < 0xA60000) return pcmcia_.io_read16(a24 - 0xA20000);
  }
  if (z2_ram_.enabled()) {
    uint16_t w = 0;
    if (z2_ram_.mem_read16(a24, w)) {
      apply_zorro2_bus_timing();
      return w;
    }
  }
  if (a2232_.enabled()) {
    uint16_t w = 0;
    if (a2232_.mem_read16(a24, w)) return w;
  }
  if (a2630_.enabled()) {
    uint16_t w = 0;
    if (a2630_.mem_read16(a24, w)) return w;
  }
  if (a2090_.enabled()) {
    uint16_t w = 0;
    if (a2090_.mem_read16(a24, w)) return w;
  }
  if (tiga_.enabled()) {
    uint16_t w = 0;
    if (tiga_.mem_read16(a24, w)) return w;
  }
  if (net_.enabled()) {
    uint16_t w = 0;
    if (net_.mem_read16(a24, w)) return w;
  }
  if (audio_exp_.enabled()) {
    uint16_t w = 0;
    if (audio_exp_.mem_read16(a24, w)) return w;
  }
  return static_cast<uint16_t>((static_cast<uint16_t>(read8(addr)) << 8) | read8(addr + 1));
}

void Machine::write16(uint32_t addr, uint16_t value) {
  if (uint8_t* p = motherboard_ram(addr, 2)) {
    apply_ramsey_bus_timing();
    p[0] = static_cast<uint8_t>(value >> 8);
    p[1] = static_cast<uint8_t>(value);
    return;
  }
  if ((addr & ~3u) == PcShare::kRegisters && pc_share_.on()) {
    if (addr & 2) pc_share_.call(static_cast<uint32_t>(pc_share_high_) << 16 | value);
    else pc_share_high_ = value;
    return;
  }
  if ((addr & 0xFFFF0000u) == 0xFF000000u) {
    addr = 0x00E80000u | (addr & 0xFFFFu);
  }
  if (addr >= 0x01000000u) {
    if (!cpu_24bit_bus()) {
      if (cfg_.walker) {
        if (addr + 1 < 0x01002000u) {
          toni_write8(addr, static_cast<uint8_t>(value >> 8));
          toni_write8(addr + 1, static_cast<uint8_t>(value));
          return;
        }
        if (addr >= 0x01002000u && addr + 1 < 0x01003000u) {
          superio_write8(addr, static_cast<uint8_t>(value >> 8));
          superio_write8(addr + 1, static_cast<uint8_t>(value));
          return;
        }
        if (!walker_ram_.empty() && (toni_sysctrl_ & 0x80u) != 0 &&
            addr >= walker_ram_base_ && addr + 1 - walker_ram_base_ < walker_ram_.size()) {
          uint32_t off = addr - walker_ram_base_;
          walker_ram_[off] = static_cast<uint8_t>(value >> 8);
          walker_ram_[off + 1] = static_cast<uint8_t>(value);
          return;
        }
      }
      if (!local_.empty() && addr >= 0x08000000u && addr + 1 - 0x08000000u < local_.size()) {
        uint32_t off = addr - 0x08000000u;
        local_[off] = static_cast<uint8_t>(value >> 8);
        local_[off + 1] = static_cast<uint8_t>(value);
        return;
      }
      if (a2090_.enabled() && a2090_.mem_write16(addr, value)) {
        chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq();
        return;
      }
      if (uint8_t* p = high_chip_ptr(addr, 2)) {
        p[0] = static_cast<uint8_t>(value >> 8);
        p[1] = static_cast<uint8_t>(value);
        return;
      }
      if (!a3000_ram_.empty() && addr < 0x08000000u && addr + 1 < 0x08000000u &&
          addr >= 0x08000000u - a3000_ram_.size()) {
        apply_ramsey_bus_timing();
        uint32_t off = addr - (0x08000000u - static_cast<uint32_t>(a3000_ram_.size()));
        a3000_ram_[off] = static_cast<uint8_t>(value >> 8);
        a3000_ram_[off + 1] = static_cast<uint8_t>(value);
        return;
      }
      if (uint8_t* p = z3_ptr(addr, 2)) {
        apply_zorro3_bus_timing();
        p[0] = static_cast<uint8_t>(value >> 8);
        p[1] = static_cast<uint8_t>(value);
        return;
      }
    }
    if (cvppc_.enabled() && cvppc_.mem_write8(addr, static_cast<uint8_t>(value >> 8))) {
      cvppc_.mem_write8(addr + 1, static_cast<uint8_t>(value));
      disp_dirty_ = true;
      return;
    }
    if (rtg_.enabled() && addr >= 0x10000000u && rtg_.mem_write16(addr, value)) {
      disp_dirty_ = true;
      return;
    }
    if (!cpu_24bit_bus()) return;
  } else if (cvppc_.enabled() && (addr & 0x00FF0000u) == 0x00F00000u) {
    if (cvppc_.mem_write8(addr, static_cast<uint8_t>(value >> 8))) {
      cvppc_.mem_write8(addr + 1, static_cast<uint8_t>(value));
      disp_dirty_ = true;
      return;
    }
  }
  uint32_t a24 = addr & 0x00FFFFFFu;
  if (a24 + 1 < 0x200000) {
    apply_agnus_contention();
    if (cfg_.a500_plus || gayle_active() || cfg_.cd32 || cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 ||
        cfg_.a3000 != 0 || (cfg_.a1000 && !cfg_.a1000_a1050) || chip_.size() >= 1024u * 1024u) {
      if (a24 + 1 < chip_.size()) {
        chip_[a24] = static_cast<uint8_t>(value >> 8);
        chip_[a24 + 1] = static_cast<uint8_t>(value);
      }
      return;
    }
    uint32_t off = a24 & (chip_.size() - 1);
    if (off + 1 < chip_.size()) {
      chip_[off] = static_cast<uint8_t>(value >> 8);
      chip_[off + 1] = static_cast<uint8_t>(value);
      return;
    }
  } else if (cfg_.cd32 && a24 >= 0xB80000 && a24 + 1 < 0xB90000) {
    akiko_write16(a24, value);
    return;
  } else if (!slow_.empty() && a24 >= 0xC00000 &&
             a24 + 1 < 0xC00000 + std::min<uint32_t>(static_cast<uint32_t>(slow_.size()), 0x180000u)) {
    apply_agnus_contention(cfg_.cpu_mhz <= 7);
    uint32_t off = a24 - 0xC00000;
    slow_[off] = static_cast<uint8_t>(value >> 8);
    slow_[off + 1] = static_cast<uint8_t>(value);
    return;
  } else if ((a24 & 0xFFF000) == 0xDFF000) {
    apply_agnus_contention();
    custom_hi_pending_ = false;
    uint32_t off12 = a24 & 0xFFEu;
    if (saga_active() && (off12 == 0x1D0u || off12 == 0x1D2u || off12 == 0x1E6u || off12 >= 0x1ECu)) {
      if (off12 == 0x1D0u) {
        saga_spr_x_ = value;
        disp_dirty_ = true;
        return;
      }
      if (off12 == 0x1D2u) {
        saga_spr_y_ = value;
        disp_dirty_ = true;
        return;
      }
      if (off12 == 0x1E6u || off12 == 0x1F6u) {
        saga_modulo_ = value;
        update_saga_rtg_mode();
        return;
      }
      if (off12 == 0x1ECu) {
        saga_plane_ptr_ = (saga_plane_ptr_ & 0x0000FFFFu) | (static_cast<uint32_t>(value) << 16);
        update_saga_rtg_mode();
        return;
      }
      if (off12 == 0x1EEu) {
        saga_plane_ptr_ = (saga_plane_ptr_ & 0xFFFF0000u) | value;
        update_saga_rtg_mode();
        return;
      }
      if (off12 == 0x1F4u) {
        saga_vidmode_ = value;
        update_saga_rtg_mode();
        return;
      }
      if (off12 == 0x300u) {
        saga_hpixel_ = value;
        update_saga_rtg_mode();
        return;
      }
      if (off12 == 0x308u) {
        saga_vpixel_ = value;
        update_saga_rtg_mode();
        return;
      }
      if (off12 >= 0x302u && off12 <= 0x310u) {
        saga_timing_[(off12 - 0x302u) >> 1] = value;
        return;
      }
      if (off12 == 0x388u) {
        saga_clut_latch_ = (saga_clut_latch_ & 0x0000FFFFu) | (static_cast<uint32_t>(value) << 16);
        return;
      }
      if (off12 == 0x38Au) {
        saga_clut_latch_ = (saga_clut_latch_ & 0xFFFF0000u) | value;
        if (!rtg_.enabled()) {
          rtg_.reset(static_cast<int>(RtgCardId::ApolloVampireV4Saga), 16, true);
        }
        rtg_.set_clut(static_cast<uint8_t>((saga_clut_latch_ >> 24) & 0xFFu),
                      static_cast<uint8_t>((saga_clut_latch_ >> 16) & 0xFFu),
                      static_cast<uint8_t>((saga_clut_latch_ >> 8) & 0xFFu),
                      static_cast<uint8_t>(saga_clut_latch_ & 0xFFu));
        disp_dirty_ = true;
        return;
      }
      if (off12 >= 0x3A2u && off12 <= 0x3A6u) {
        uint32_t idx = (off12 - 0x3A2u) >> 1;
        uint32_t r = ((value >> 8) & 0x0Fu) * 17u;
        uint32_t g = ((value >> 4) & 0x0Fu) * 17u;
        uint32_t b = (value & 0x0Fu) * 17u;
        saga_spr_clut_[idx] = 0xFF000000u | (r << 16) | (g << 8) | b;
        disp_dirty_ = true;
        return;
      }
      if (off12 >= 0x400u && off12 < 0x800u) {
        if ((off12 & 2u) == 0) {
          saga_clut_latch_ = (saga_clut_latch_ & 0x0000FFFFu) | (static_cast<uint32_t>(value) << 16);
        } else {
          saga_clut_latch_ = (saga_clut_latch_ & 0xFFFF0000u) | value;
          uint8_t cidx = static_cast<uint8_t>((off12 - 0x400u) >> 2);
          if (!rtg_.enabled()) {
            rtg_.reset(static_cast<int>(RtgCardId::ApolloVampireV4Saga), 16, true);
          }
          rtg_.set_clut(cidx,
                        static_cast<uint8_t>((saga_clut_latch_ >> 16) & 0xFFu),
                        static_cast<uint8_t>((saga_clut_latch_ >> 8) & 0xFFu),
                        static_cast<uint8_t>(saga_clut_latch_ & 0xFFu));
          disp_dirty_ = true;
        }
        return;
      }
      if (off12 >= 0x800u && off12 < 0x880u) {
        uint32_t row = ((off12 - 0x800u) >> 2) & 0x0Fu;
        if ((off12 & 2u) == 0) {
          saga_spr_bits_[row] = (saga_spr_bits_[row] & 0x0000FFFFu) | (static_cast<uint32_t>(value) << 16);
        } else {
          saga_spr_bits_[row] = (saga_spr_bits_[row] & 0xFFFF0000u) | value;
        }
        disp_dirty_ = true;
        return;
      }
      return;
    }
    if (off12 == 0x034u && sys_board_.has_lightgun()) {
      sys_board_.on_potgo_write(value);
    }
    if (cfg_.aaa && aaa_.handles(off12)) aaa_.write16(off12, value);
    else chipset_.write(a24 & 0x1FE, value);
    return;
  } else if (gvp_.enabled() && gvp_.fast_ram_write16(a24, value)) {
    apply_zorro2_bus_timing();
    return;
  } else if (cfg_.a4000 != 0 && a24 >= 0xDD2000 && a24 + 1 < 0xDD4000) {
    a4000_ide_write16(a24, value);
    return;
  } else if (ide_active() && (a24 & 0xFF0000) == 0xDA0000) {
    gayle_write16(a24, value);
    return;
  } else if ((gayle_active() || misc_proc_.has_ide()) && (a24 & 0xFFF000) == 0xDE1000) {
    gayle_write16(a24, value);
    return;
  } else if (gayle_active() && pcmcia_.card_present()) {
    if (a24 >= 0x600000 && a24 + 1 < 0xA00000) { pcmcia_.mem_write16(a24 - 0x600000, value); return; }
    if (a24 >= 0xA20000 && a24 + 1 < 0xA60000) { pcmcia_.io_write16(a24 - 0xA20000, value); return; }
  } else if (z2_ram_.enabled() && z2_ram_.mem_write16(a24, value)) {
    apply_zorro2_bus_timing();
    return;
  } else if (a2232_.enabled() && a2232_.mem_write16(a24, value)) {
    return;
  } else if (a2630_.enabled() && a2630_.mem_write16(a24, value)) {
    return;
  } else if (a2090_.enabled() && a2090_.mem_write16(a24, value)) {
    return;
  } else if (tiga_.enabled() && tiga_.mem_write16(a24, value)) {
    return;
  } else if (net_.enabled() && net_.mem_write16(a24, value)) {
    chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || net_.irq();
    return;
  } else if (audio_exp_.enabled() && audio_exp_.mem_write16(a24, value)) {
    return;
  }
  write8(addr, static_cast<uint8_t>(value >> 8));
  write8(addr + 1, static_cast<uint8_t>(value));
}

int Machine::interrupt_level() const {
  if (misc_exp_.freezer_active()) return 7;
  // Recompute from the live CIA lines. const method, so the chipset copies are updated
  // by run_cycles before the CPU asks.
  return const_cast<Chipset&>(chipset_).interrupt_level();
}

uint8_t Machine::chip_dma_read8(uint32_t addr) const {
  if (chip_.empty()) return 0;
  addr &= cfg_.aaa ? 0xFFFFFFu : 0x1FFFFFu;
  if (addr < chip_.size()) return chip_[addr];
  return chip_[addr % chip_.size()];
}

const uint8_t* Machine::chip_dma_span(uint32_t addr, size_t bytes) const {
  addr &= cfg_.aaa ? 0xFFFFFFu : 0x1FFFFFu;
  return addr + bytes <= chip_.size() ? chip_.data() + addr : nullptr;
}

uint16_t Machine::chip_read16(uint32_t addr) {
  // Custom Chipset DMA (Agnus / Alice) can ONLY address Chip RAM (19-bit 512KB on OCS,
  // 20-bit 1MB on ECS 8372A/8375-1MB, 21-bit 2MB on ECS 8372B/8375-2MB & AGA Alice).
  // Slow RAM ($C00000), Zorro II Fast RAM ($200000), Zorro III Fast RAM, and CPU Fast RAM
  // are never reachable by OCS/ECS/AGA Agnus/Alice DMA pointers (upper bits are masked off).
  if (saga_active() && addr >= 0x08000000u && !local_.empty() && addr + 1 - 0x08000000u < local_.size()) {
    uint32_t off = (addr - 0x08000000u) & ~1u;
    return static_cast<uint16_t>((static_cast<uint16_t>(local_[off]) << 8) | local_[off + 1]);
  }
  uint32_t sz = static_cast<uint32_t>(chip_.size());
  if (sz == 0) return 0;
  addr &= agnus_dma_mask();
  if (addr + 1 < sz) {
    return static_cast<uint16_t>((static_cast<uint16_t>(chip_[addr]) << 8) | chip_[addr + 1]);
  }
  if ((sz & (sz - 1)) == 0) {
    uint32_t a = addr & (sz - 1);
    return static_cast<uint16_t>((static_cast<uint16_t>(chip_[a]) << 8) | chip_[(a + 1) & (sz - 1)]);
  }
  return 0;
}

void Machine::chip_write16(uint32_t addr, uint16_t value) {
  if (saga_active() && addr >= 0x08000000u && !local_.empty() && addr + 1 - 0x08000000u < local_.size()) {
    uint32_t off = (addr - 0x08000000u) & ~1u;
    local_[off] = static_cast<uint8_t>(value >> 8);
    local_[off + 1] = static_cast<uint8_t>(value);
    return;
  }
  uint32_t sz = static_cast<uint32_t>(chip_.size());
  if (sz == 0) return;
  addr &= agnus_dma_mask();
  if (addr + 1 < sz) {
    chip_[addr] = static_cast<uint8_t>(value >> 8);
    chip_[addr + 1] = static_cast<uint8_t>(value);
    return;
  }
  if ((sz & (sz - 1)) == 0) {
    uint32_t a = addr & (sz - 1);
    chip_[a] = static_cast<uint8_t>(value >> 8);
    chip_[(a + 1) & (sz - 1)] = static_cast<uint8_t>(value);
  }
}

uint8_t Machine::dma_read8(uint32_t addr) { return read8(addr); }
void Machine::dma_write8(uint32_t addr, uint8_t value) { write8(addr, value); }

bool Machine::disk_dma_word(uint16_t& word, bool writing) {
  for (int i = 0; i < 4; ++i) {
    if (!df_enabled_[i]) continue;
    if (df_[i].dma_word(word, writing)) {
      floppy_dma_seen_ = true;
      if (floppy_turbo_frames_ < 100) floppy_turbo_frames_ = 100;
      return true;
    }
  }
  return false;
}

void Machine::set_port_device(int port, int kind) {
  if (kind < 0 || kind > 3) kind = 3;
  if (port == 0) cfg_.port0 = kind;
  else cfg_.port1 = kind;
}

int Machine::port_device(int port) const { return port == 0 ? cfg_.port0 : cfg_.port1; }

void Machine::set_port_digital(int port, int x, int y, bool fire) {
  if (port == 0) {
    if (cfg_.port0 == 3) return;
    joy0_x_ = x;
    joy0_y_ = y;
    if (cfg_.port0 != 0) lmb_ = fire;
  } else {
    if (cfg_.port1 == 3) return;
    joy_x_ = x;
    joy_y_ = y;
    joy_fire_ = fire;
  }
}

uint16_t Machine::joy0() const {
  if (cfg_.port0 == 3) return 0;
  if (misc_exp_.is_smart_port() && misc_exp_.smartport_mouse_mode() == 1) return 0;  // Mouse Mode = Off
  if (cfg_.port0 == 0) return static_cast<uint16_t>(((mouse_y_ & 0xFF) << 8) | (mouse_x_ & 0xFF));
  uint16_t dat = 0;
  if (joy0_y_ < 0) dat |= 0x0100;
  if (joy0_y_ > 0) dat |= 0x0001;
  if (joy0_x_ < 0) dat |= 0x0200;
  if (joy0_x_ > 0) dat |= 0x0002;
  return dat;
}

uint16_t Machine::joy1() const {
  if (cfg_.port1 == 3) return 0;
  // Digital joystick packed into the counter bits Denise presents to software.
  uint16_t dat = 0;
  if (joy_y_ < 0) dat |= 0x0100;          // forward
  if (joy_y_ > 0) dat |= 0x0001;          // back, combined with bit 9 by software
  if (joy_x_ < 0) dat |= 0x0200;
  if (joy_x_ > 0) dat |= 0x0002;
  return dat;
}

uint16_t Machine::pot0dat() const {
  if (misc_exp_.is_smart_port() || misc_exp_.host_joypad_connected()) {
    return misc_exp_.smartport_potdat(0);
  }
  return chipset_.custom_reg16(0x012);
}

uint16_t Machine::pot1dat() const {
  if (sys_board_.has_periscope_ppi()) {
    return static_cast<uint16_t>((chipset_.custom_reg16(0x014) & 0xFF00u) | sys_board_.periscope_position());
  }
  if (misc_exp_.is_smart_port() || misc_exp_.host_joypad_connected()) {
    return misc_exp_.smartport_potdat(1);
  }
  return chipset_.custom_reg16(0x014);
}

uint16_t Machine::potgor() const {
  // Right mouse button is DATLY (bit 10), active low, on port 0.
  uint16_t v = 0xFFFF;
  if (rmb_) v = static_cast<uint16_t>(v & ~0x0400);
  if (misc_exp_.is_smart_port()) {
    uint8_t b0 = misc_exp_.smartport_buttons(0);
    uint8_t b1 = misc_exp_.smartport_buttons(1);
    if (b0 & 0x02u) v = static_cast<uint16_t>(v & ~0x0400u);  // Port 0 Button 2 (DATLY bit 10)
    if (b0 & 0x04u) v = static_cast<uint16_t>(v & ~0x0100u);  // Port 0 Button 3 (DATLX bit 8)
    if (b1 & 0x02u) v = static_cast<uint16_t>(v & ~0x4000u);  // Port 1 Button 2 (DATRY bit 14)
    if (b1 & 0x04u) v = static_cast<uint16_t>(v & ~0x1000u);  // Port 1 Button 3 (DATRX bit 12)
    if (misc_exp_.smartport_dual_trigger()) {
      if (b1 & 0x04u) v = static_cast<uint16_t>(v & ~0x0400u);  // Dual-port trigger maps Button 3 to Port 0 DATLY
      if (b1 & 0x08u) v = static_cast<uint16_t>(v & ~0x0100u);  // Dual-port trigger maps Button 4 to Port 0 DATLX
    }
  }
  return v;
}

void Machine::cia_a_tod() { cia_b_.tod_tick(); }

void Machine::end_of_frame() {
  cia_a_.tod_tick();
  gvp_.end_frame_activity();
  bool any_hd_hit = gvp_.cdrom_active();
  if (akiko_cd_led_frames_ > 0) {
    any_hd_hit = true;
    --akiko_cd_led_frames_;
  }
  if (!gayle_active() && gvp_.controller_present()) {
    for (int s = 0; s < 2; ++s) {
      if (gvp_.target_attached(s) && gvp_.target_active(s)) any_hd_hit = true;
    }
  }
  for (int i = 0; i < 2; ++i) {
    if (ide_[i].led_frames > 0) {
      any_hd_hit = true;
      --ide_[i].led_frames;
    }
    ide_[i].active = ide_[i].led_frames > 0;
  }
  if (any_hd_hit) {
    if (hd_turbo_frames_ < 45) hd_turbo_frames_ = 45;
  } else if (hd_turbo_frames_ > 0) {
    --hd_turbo_frames_;
  }

  bool any_motor = false;
  for (int i = 0; i < 4; ++i) {
    if (df_enabled_[i] && df_[i].motor_on() && df_[i].inserted()) any_motor = true;
  }
  if (any_motor && (chipset_.frame % 10) == 0) {
    cia_b_.flag_falling();
    chipset_.cia_b_irq = cia_b_.irq_line();
  }
  if (floppy_dma_seen_ && prev_any_motor_ && !any_motor && floppy_turbo_frames_ > 12) {
    floppy_turbo_frames_ = 12;
  } else if (floppy_turbo_frames_ > 0) {
    --floppy_turbo_frames_;
  }
  prev_any_motor_ = any_motor;
  disp_dirty_ = true;
}

std::string Machine::active_video_output_label() const {
  if (sam460_active()) {
    return "AmigaOne 500 / Sam460: " + sam460_.gfx_label() + " (" +
           std::to_string(sam460_.fb_width()) + "x" + std::to_string(sam460_.fb_height()) + "x32)";
  }
  if (pegasos2_active()) {
    return std::string("Pegasos II AGP: ATI Radeon ") + (cfg_.pegasos2_radeon9250 ? "9250" : "9200") +
           " (" + std::to_string(pegasos2_.fb_width()) + "x" + std::to_string(pegasos2_.fb_height()) + "x32)";
  }
  if (showing_pc_bridge()) {
    const auto* bi = bridge_.info();
    std::string bname = bi ? bi->name : "PC Bridgeboard";
    return "PC Bridgeboard: " + bname + " (640x400 VGA/CGA)";
  }
  if (showing_rpi_direct()) {
    return "RPi 3A+ Direct HDMI (PiStorm Console / Settings, 800x600)";
  }
  if (showing_rtg_output()) {
    if (cvppc_.enabled() && (cvppc_.has_vram_pixels() || !rtg_.enabled())) {
      return "RTG: Phase 5 CyberVision PPC (" +
             std::to_string(cvppc_.disp_w()) + "x" + std::to_string(cvppc_.disp_h()) + "x" +
             std::to_string(cvppc_.bpp()) + ")";
    }
    if (rtg_.enabled()) {
      const auto* inf = rtg_.info();
      std::string cname = inf ? inf->name : "RTG Graphics Card";
      return "RTG: " + cname + " (" +
             std::to_string(rtg_.disp_w()) + "x" + std::to_string(rtg_.disp_h()) + "x" +
             std::to_string(rtg_.bpp()) + ")";
    }
    return "RTG Input Selected (No RTG Graphics Card Installed)";
  }
  const char* cs_lbl = chipset_.aga ? "AGA 24-Bit RGB" : (chipset_.ecs ? "ECS RGB" : "OCS RGB");
  return std::string("Amiga Native (") + cs_lbl + ", " +
         std::to_string(chipset_.fb_width()) + "x" + std::to_string(chipset_.fb_height()) + ")";
}

int Machine::fb_width() const {
  if (cfg_.aaa && aaa_.display_active()) return aaa_.fb_width();
  if (sam460_active()) return sam460_.fb_width();
  if (pegasos2_active()) return pegasos2_.fb_width();
  if (showing_pc_bridge()) return BridgeBoardCard::kCols * 8;
  if (showing_rpi_direct()) return RpiDirectConsole::kWidth;
  if (showing_rtg_output()) {
    if (cvppc_.enabled() && (cvppc_.has_vram_pixels() || !rtg_.enabled())) return cvppc_.disp_w();
    if (rtg_.enabled()) return rtg_.disp_w();
    return 800;
  }
  int w = 0, h = 0;
  aspect_4_3_size(chipset_.fb_width(), chipset_.fb_height(), w, h);
  return w;
}

int Machine::fb_height() const {
  if (cfg_.aaa && aaa_.display_active()) return aaa_.fb_height();
  if (sam460_active()) return sam460_.fb_height();
  if (pegasos2_active()) return pegasos2_.fb_height();
  if (showing_pc_bridge()) return BridgeBoardCard::kRows * 16;
  if (showing_rpi_direct()) return RpiDirectConsole::kHeight;
  if (showing_rtg_output()) {
    if (cvppc_.enabled() && (cvppc_.has_vram_pixels() || !rtg_.enabled())) return cvppc_.disp_h();
    if (rtg_.enabled()) return rtg_.disp_h();
    return 600;
  }
  int w = 0, h = 0;
  aspect_4_3_size(chipset_.fb_width(), chipset_.fb_height(), w, h);
  return h;
}

uint8_t Machine::winuae_rtarea_read8(uint32_t addr) const {
  uint32_t off = addr & 0xFFFFu;
  // $00F0FF60: WinUAE uaelib_demux trap entry point (0xA000, RTS)
  if (off == 0xFF60u) return 0xA0u;
  if (off == 0xFF61u) return 0x00u;
  if (off == 0xFF62u) return 0x4Eu;
  if (off == 0xFF63u) return 0x75u;
  // $00F0F000..$00F0F0FF: Direct Picasso96 BoardInfo callback stubs (0xA010+idx, RTS)
  if (off >= 0xF000u && off < 0xF080u) {
    uint32_t idx = (off - 0xF000u) >> 2;
    uint32_t sub = off & 3u;
    if (sub == 0u) return 0xA0u;
    if (sub == 1u) return static_cast<uint8_t>(0x10u + idx);
    if (sub == 2u) return 0x4Eu;
    return 0x75u;
  }
  // $00F0F200: "uaegfx\0" board name string
  if (off >= 0xF200u && off < 0xF208u) {
    static const char kUaeGfxName[] = "uaegfx";
    uint32_t i = off - 0xF200u;
    return (i < sizeof(kUaeGfxName)) ? static_cast<uint8_t>(kUaeGfxName[i]) : 0u;
  }
  // $00F00000: When bsdsocket.library is enabled, expose $11144EF9 so Exec scans $00F00000..$00F7FFFF for ROMTags;
  // otherwise keep a non-$1111/$1114 header so Kickstart never mistakes rtarea for a diagnostic ROM.
  if (off >= 0x0000u && off < 0x0010u) {
    if (bsdsocket_.enabled() && off < 8u) {
      static const uint8_t kExtHdr[8] = {0x11, 0x14, 0x4E, 0xF9, 0x00, 0xF8, 0x00, 0x02};
      return kExtHdr[off];
    }
    static const uint8_t kHdr[16] = {0x00, 0x00, 0x00, 0x00, 'U', 'A', 'E', 0x00,
                                     0x00, 0x04, 0x00, 0x09, 'R', 'T', 'G', 0x00};
    return kHdr[off];
  }
  return 0x00u;
}

bool Machine::handle_uae_trap(uint16_t op, uint32_t pc, uint32_t* d, uint32_t* a, uint16_t& sr) {
  if (bsdsocket_.enabled() && (pc & 0xFFFF0000u) == BsdSocketHost::kBaseAddr) {
    BsdSocketHost::MemAccess mem{
        [this](uint32_t addr) { return this->read8(addr); },
        [this](uint32_t addr, uint8_t v) { this->write8(addr, v); },
    };
    return bsdsocket_.handle_trap(op, d, a, sr, mem);
  }
  if (!winuae_rtg_active()) return false;
  auto r16 = [&](uint32_t addr) -> uint16_t {
    return static_cast<uint16_t>((static_cast<uint16_t>(read8(addr)) << 8) | read8(addr + 1));
  };
  auto r32 = [&](uint32_t addr) -> uint32_t {
    return (static_cast<uint32_t>(r16(addr)) << 16) | r16(addr + 2);
  };
  auto w16 = [&](uint32_t addr, uint16_t v) {
    write8(addr, static_cast<uint8_t>(v >> 8));
    write8(addr + 1, static_cast<uint8_t>(v & 0xFFu));
  };
  auto w32 = [&](uint32_t addr, uint32_t v) {
    w16(addr, static_cast<uint16_t>(v >> 16));
    w16(addr + 2, static_cast<uint16_t>(v & 0xFFFFu));
  };
  auto decode_p96_fmt = [](uint32_t rgb_fmt, int& bpp, bool& byte_swap, bool& yuv422) {
    bpp = 32;
    byte_swap = false;
    yuv422 = false;
    switch (rgb_fmt) {
      case 1u:  bpp = 8; break;                           // RGBFB_CLUT
      case 2u:  bpp = 24; break;                          // RGBFB_R8G8B8
      case 3u:  bpp = 24; byte_swap = true; break;        // RGBFB_B8G8R8
      case 4u:  bpp = 16; byte_swap = true; break;        // RGBFB_R5G6B5PC
      case 5u:  bpp = 15; byte_swap = true; break;        // RGBFB_R5G5B5PC
      case 6u:  bpp = 32; break;                          // RGBFB_A8R8G8B8
      case 7u:  bpp = 32; break;                          // RGBFB_A8B8G8R8
      case 8u:  bpp = 32; break;                          // RGBFB_R8G8B8A8
      case 9u:  bpp = 32; byte_swap = true; break;        // RGBFB_B8G8R8A8
      case 10u: bpp = 16; break;                          // RGBFB_R5G6B5
      case 11u: bpp = 15; break;                          // RGBFB_R5G5B5
      case 12u: bpp = 16; byte_swap = true; break;        // RGBFB_B5G6R5PC
      case 13u: bpp = 15; byte_swap = true; break;        // RGBFB_B5G5R5PC
      case 14u: bpp = 16; yuv422 = true; break;           // RGBFB_Y4U2V2
      default:  bpp = 32; break;
    }
  };
  auto vram_offset_from_ptr = [&](uint32_t ptr) -> uint32_t {
    if (rtg_.configured() && rtg_.base_addr() != 0 && ptr >= rtg_.base_addr() &&
        ptr - rtg_.base_addr() < rtg_.vram_bytes()) {
      return ptr - rtg_.base_addr();
    }
    if (ptr >= RtgCard::kDefaultLinearBase && ptr - RtgCard::kDefaultLinearBase < rtg_.vram_bytes()) {
      return ptr - RtgCard::kDefaultLinearBase;
    }
    return 0u;
  };

  auto exec_p96_func = [&](uint32_t fn) -> uint32_t {
    switch (fn) {
      case 16u: {  // SetSwitch (D0.w = state)
        bool on = (d[0] & 0xFFFFu) != 0;
        rtg_.set_rtg_active(on);
        disp_dirty_ = true;
        return on ? 1u : 0u;
      }
      case 17u: {  // SetColorArray (A0 = bi, D0.w = start, D1.w = count)
        uint32_t bi = a[0];
        uint32_t start = d[0] & 0xFFu;
        uint32_t count = d[1] & 0xFFFFu;
        if (count > 256u) count = 256u;
        // Picasso96 BoardInfo.CLUT is at offset 0x228 (256 * 3 bytes: R, G, B)
        for (uint32_t i = 0; i < count && (start + i) < 256u; ++i) {
          uint32_t off = bi + 0x228u + (start + i) * 3u;
          rtg_.set_clut(static_cast<uint8_t>(start + i), read8(off), read8(off + 1), read8(off + 2));
        }
        disp_dirty_ = true;
        return 1u;
      }
      case 18u: {  // SetDAC (A0 = bi, D7.l = RGBFormat)
        int bpp = 32;
        bool bswap = false, yuv = false;
        decode_p96_fmt(d[7], bpp, bswap, yuv);
        rtg_.set_mode(rtg_.width(), rtg_.height(), bpp, rtg_.screen_base());
        rtg_.set_byte_swap(bswap);
        rtg_.set_yuv422(yuv);
        rtg_.set_rtg_active(true);
        disp_dirty_ = true;
        return 1u;
      }
      case 19u: {  // SetGC (A0 = bi, A1 = ModeInfo, D0.w = Border)
        uint32_t mi = a[1];
        int w = static_cast<int>(r16(mi + 26u));
        int h = static_cast<int>(r16(mi + 28u));
        int depth = static_cast<int>(read8(mi + 30u));
        int bpp = (depth <= 8) ? 8 : (depth <= 15 ? 15 : (depth <= 16 ? 16 : (depth <= 24 ? 24 : 32)));
        if (w >= 160 && h >= 100) {
          bool prev_bswap = rtg_.byte_swap();
          bool prev_yuv = rtg_.yuv422();
          rtg_.set_mode(w, h, bpp, rtg_.screen_base());
          rtg_.set_byte_swap(prev_bswap);
          rtg_.set_yuv422(prev_yuv);
          rtg_.set_rtg_active(true);
          disp_dirty_ = true;
        }
        return 1u;
      }
      case 20u: {  // SetPanning (A0 = bi, A1 = Memory, D0.w = Width, D1.w = XOff, D2.w = YOff, D7.l = RGBFormat)
        int bpp = 32;
        bool bswap = false, yuv = false;
        decode_p96_fmt(d[7], bpp, bswap, yuv);
        uint32_t vbase = vram_offset_from_ptr(a[1]);
        uint32_t bpp_bytes = (bpp == 8) ? 1u : ((bpp == 15 || bpp == 16) ? 2u : (bpp == 24 ? 3u : 4u));
        uint32_t virt_w = d[0] & 0xFFFFu;
        int16_t xoff = static_cast<int16_t>(d[1] & 0xFFFFu);
        int16_t yoff = static_cast<int16_t>(d[2] & 0xFFFFu);
        uint32_t stride = (virt_w >= static_cast<uint32_t>(rtg_.width())) ? (virt_w * bpp_bytes) : (static_cast<uint32_t>(rtg_.width()) * bpp_bytes);
        if (xoff > 0) vbase += static_cast<uint32_t>(xoff) * bpp_bytes;
        if (yoff > 0) vbase += static_cast<uint32_t>(yoff) * stride;
        rtg_.set_mode(rtg_.width(), rtg_.height(), bpp, vbase);
        rtg_.set_byte_swap(bswap);
        rtg_.set_yuv422(yuv);
        rtg_.reg_write32(0x0018u, stride);
        rtg_.set_vram_written(true);
        rtg_.set_rtg_active(true);
        disp_dirty_ = true;
        return 1u;
      }
      case 21u: {  // CalculateBytesPerRow (D0.w = Width, D7.l = RGBFormat)
        int bpp = 32;
        bool bswap = false, yuv = false;
        decode_p96_fmt(d[7], bpp, bswap, yuv);
        uint32_t bpp_bytes = (bpp == 8) ? 1u : ((bpp == 15 || bpp == 16) ? 2u : (bpp == 24 ? 3u : 4u));
        return (d[0] & 0xFFFFu) * bpp_bytes;
      }
      case 22u:  // CalculateMemory (A1 = Memory)
        return a[1];
      case 23u:  // GetCompatibleFormats
        return 0xFFFFFFFFu;
      case 24u: {  // SetDisplay (D0.b = state)
        bool prev = rtg_.rtg_active();
        rtg_.set_rtg_active((d[0] & 0xFFu) != 0);
        disp_dirty_ = true;
        return prev ? 1u : 0u;
      }
      case 25u:  // ResolvePixelClock
        return 0u;
      case 26u:  // GetPixelClock
        return 100000000u;
      case 27u:  // SetClock
      case 28u:  // SetMemoryMode
      case 29u:  // SetWriteMask
      case 30u:  // SetClearMask
      case 31u:  // SetReadPlane
      case 32u:  // WaitVerticalSync
      case 33u:  // SetInterrupt / GetVBeamPos
      case 34u:  // WaitBlitter
        return 0u;
      case 35u: {  // BlitRectNoMaskComplete (A1=SrcRI, A2=DstRI, D0=SX, D1=SY, D2=DX, D3=DY, D4=W, D5=H)
        rtg_.blit_rect(static_cast<int16_t>(d[0] & 0xFFFFu), static_cast<int16_t>(d[1] & 0xFFFFu),
                       static_cast<int16_t>(d[2] & 0xFFFFu), static_cast<int16_t>(d[3] & 0xFFFFu),
                       static_cast<int16_t>(d[4] & 0xFFFFu), static_cast<int16_t>(d[5] & 0xFFFFu));
        disp_dirty_ = true;
        return 1u;
      }
      case 36u: {  // BlitRect (A1=RI, D0=SX, D1=SY, D2=DX, D3=DY, D4=W, D5=H)
        rtg_.blit_rect(static_cast<int16_t>(d[0] & 0xFFFFu), static_cast<int16_t>(d[1] & 0xFFFFu),
                       static_cast<int16_t>(d[2] & 0xFFFFu), static_cast<int16_t>(d[3] & 0xFFFFu),
                       static_cast<int16_t>(d[4] & 0xFFFFu), static_cast<int16_t>(d[5] & 0xFFFFu));
        disp_dirty_ = true;
        return 1u;
      }
      case 37u: {  // FillRect (A1=RI, D0=X, D1=Y, D2=W, D3=H, D4=Pen)
        rtg_.fill_rect(static_cast<int16_t>(d[0] & 0xFFFFu), static_cast<int16_t>(d[1] & 0xFFFFu),
                       static_cast<int16_t>(d[2] & 0xFFFFu), static_cast<int16_t>(d[3] & 0xFFFFu),
                       d[4]);
        disp_dirty_ = true;
        return 1u;
      }
      case 38u: {  // InvertRect (A1=RI, D0=X, D1=Y, D2=W, D3=H)
        rtg_.invert_rect(static_cast<int16_t>(d[0] & 0xFFFFu), static_cast<int16_t>(d[1] & 0xFFFFu),
                         static_cast<int16_t>(d[2] & 0xFFFFu), static_cast<int16_t>(d[3] & 0xFFFFu));
        disp_dirty_ = true;
        return 1u;
      }
      case 39u: {  // InitCard / FindCard (A0 = bi)
        uint32_t bi = a[0];
        if (bi >= 0x400u) {
          uint32_t base = rtg_.configured() && rtg_.base_addr() != 0 ? rtg_.base_addr() : RtgCard::kDefaultLinearBase;
          w32(bi + 0x04u, base);              // MemoryBase
          w32(bi + 0x0Cu, rtg_.vram_bytes()); // MemorySize
          w32(bi + 0x10u, 0x00F0F200u);       // BoardName -> "uaegfx"
          w32(bi + 0x20u, 14u);               // BoardType = BT_uaegfx
          w16(bi + 0x2Cu, 0xFFFFu);           // RGBFormats = all
          w16(bi + 0x3Cu, 8u);                // BitsPerCannon = 8
          for (uint32_t i = 0; i < 5u; ++i) {
            w16(bi + 0x40u + i * 2u, 1920u);  // MaxHorResolution
            w16(bi + 0x4Au + i * 2u, 1280u);  // MaxVerResolution
          }
        }
        rtg_.set_rtg_active(true);
        disp_dirty_ = true;
        return 1u;
      }
      default:
        return 0u;
    }
  };

  if (op == 0xA000u) {
    // WinUAE uaelib_demux at $00F0FF60: ARG0 on stack at (A7 + 4)
    uint32_t arg0 = r32(a[7] + 4u);
    if (arg0 == 0u) {
      d[0] = 0x00040009u;  // WinUAE 4.9 compatible version
      return true;
    }
    if (arg0 >= 16u && arg0 <= 39u) {
      d[0] = exec_p96_func(arg0);
      return true;
    }
    d[0] = 0u;
    return true;
  }
  if (op >= 0xA010u && op <= 0xA02Cu) {
    uint32_t idx = static_cast<uint32_t>(op - 0xA010u);
    // Map direct BoardInfo stub index 0..28 to exec_p96_func / sprite helpers
    if (idx <= 16u) {
      d[0] = exec_p96_func(16u + idx);
      return true;
    }
    switch (idx) {
      case 17u: d[0] = 0u; return true;  // GetVBeamPos
      case 18u: rtg_.set_hw_cursor_enabled((d[0] & 0xFFu) != 0); disp_dirty_ = true; d[0] = 1u; return true;  // SetSprite
      case 19u: rtg_.set_cursor_pos(static_cast<int16_t>(d[0] & 0xFFFFu), static_cast<int16_t>(d[1] & 0xFFFFu)); disp_dirty_ = true; d[0] = 1u; return true;  // SetSpritePosition
      case 20u: d[0] = 1u; return true;  // SetSpriteImage
      case 21u: rtg_.set_cursor_fg(((d[1] & 0xFFu) << 16) | ((d[2] & 0xFFu) << 8) | (d[3] & 0xFFu)); disp_dirty_ = true; d[0] = 1u; return true;  // SetSpriteColor
      case 22u: d[0] = 0u; return true;  // WaitBlitter
      case 23u: d[0] = exec_p96_func(37u); return true;  // FillRect
      case 24u: d[0] = exec_p96_func(38u); return true;  // InvertRect
      case 25u: d[0] = exec_p96_func(36u); return true;  // BlitRect
      case 26u: d[0] = exec_p96_func(35u); return true;  // BlitRectNoMaskComplete
      case 27u: d[0] = 1u; return true;  // FindCard
      case 28u: d[0] = exec_p96_func(39u); return true;  // InitCard
      default:  d[0] = 0u; return true;
    }
  }
  return false;
}

void Machine::update_saga_rtg_mode() {
  uint8_t fmt_id = static_cast<uint8_t>(saga_vidmode_ & 0xFFu);
  if (fmt_id == 0) {
    rtg_.set_vram_written(false);
    disp_dirty_ = true;
    return;
  }
  uint8_t hi = static_cast<uint8_t>((saga_vidmode_ >> 8) & 0xFFu);
  int sw = 640, sh = 480;
  // Vampire V4 programmable timing ($DFF300 HPIXEL / $DFF308 VPIXEL):
  // vampiregfx.card sets $DFF1F4 high byte to (DBLSCAN_X=1 | DBLSCAN_Y=2 | SCANLINES=4),
  // which is 0x00 for 640x480 / 800x600 / 1024x768 etc., and 0x01..0x07 for doubled low-res modes.
  if (saga_hpixel_ >= 160 && saga_vpixel_ >= 100 && (hi & 0xF8u) == 0) {
    int div_x = (hi & 0x01u) ? 2 : 1;
    int div_y = (hi & 0x02u) ? 2 : 1;
    sw = std::clamp(static_cast<int>(saga_hpixel_) / div_x, 160, 1920);
    sh = std::clamp(static_cast<int>(saga_vpixel_) / div_y, 100, 1280);
  } else if (hi >= 0x01u && hi <= 0x14u) {
    // Vampire V2 fixed resolution preset IDs in $DFF1F4 high byte
    switch (hi) {
      case 0x01: sw = 320; sh = 200; break;
      case 0x02: sw = 320; sh = 240; break;
      case 0x03: sw = 320; sh = 256; break;
      case 0x04: sw = 640; sh = 400; break;
      case 0x05: sw = 640; sh = 480; break;
      case 0x06: sw = 640; sh = 512; break;
      case 0x07: sw = 960; sh = 540; break;
      case 0x08: sw = 480; sh = 270; break;
      case 0x09: sw = 304; sh = 224; break;
      case 0x0A: sw = 1280; sh = 720; break;
      case 0x0B: sw = 800; sh = 600; break;
      case 0x0C: sw = 1024; sh = 768; break;
      case 0x0D: sw = 720; sh = 576; break;
      case 0x0E: sw = 848; sh = 480; break;
      case 0x0F: sw = 640; sh = 200; break;
      case 0x10: sw = 1920; sh = 1080; break;
      case 0x11: sw = 1280; sh = 1024; break;
      case 0x12: sw = 1280; sh = 800; break;
      case 0x13: sw = 1440; sh = 900; break;
      case 0x14: sw = 720; sh = 405; break;
      default:   sw = 640; sh = 480; break;
    }
  } else if (saga_hpixel_ >= 160 && saga_vpixel_ >= 100) {
    int div_x = (hi & 0x01u) ? 2 : 1;
    int div_y = (hi & 0x02u) ? 2 : 1;
    sw = std::clamp(static_cast<int>(saga_hpixel_) / div_x, 160, 1920);
    sh = std::clamp(static_cast<int>(saga_vpixel_) / div_y, 100, 1280);
  }
  int sbpp = 8;
  bool byte_swap = false;
  bool yuv422 = false;
  switch (fmt_id) {
    case 0x01: sbpp = 8; break;                           // SAGA CLUT8
    case 0x02: sbpp = 16; break;                          // SAGA RGB16 (R5G6B5 BE)
    case 0x82: sbpp = 16; byte_swap = true; break;        // SAGA RGB16PC (R5G6B5 LE)
    case 0x03: sbpp = 15; break;                          // SAGA RGB15 (R5G5B5 BE)
    case 0x83: sbpp = 15; byte_swap = true; break;        // SAGA RGB15PC (R5G5B5 LE)
    case 0x04: sbpp = 24; break;                          // SAGA RGB24
    case 0x84: sbpp = 24; byte_swap = true; break;        // SAGA BGR24
    case 0x05: sbpp = 32; break;                          // SAGA ARGB32
    case 0x85: sbpp = 32; byte_swap = true; break;        // SAGA BGRA32PC
    case 0x06: sbpp = 16; yuv422 = true; break;           // SAGA YUV422
    default:   sbpp = 32; break;
  }
  if (!rtg_.enabled()) {
    rtg_.reset(static_cast<int>(RtgCardId::ApolloVampireV4Saga), 16, true);
  }
  uint32_t vbase = (saga_plane_ptr_ >= RtgCard::kDefaultLinearBase)
                       ? (saga_plane_ptr_ - RtgCard::kDefaultLinearBase)
                       : 0u;
  rtg_.set_mode(sw, sh, sbpp, vbase);
  rtg_.set_byte_swap(byte_swap);
  rtg_.set_yuv422(yuv422);
  int32_t eff_stride = static_cast<int32_t>(rtg_.stride()) + static_cast<int16_t>(saga_modulo_);
  if (eff_stride > 0) {
    rtg_.reg_write32(0x0018u, static_cast<uint32_t>(eff_stride));
  }
  rtg_.set_vram_written(true);
  rtg_.set_rtg_active(true);
  disp_dirty_ = true;
}

const uint32_t* Machine::framebuffer() const {
  if (cfg_.aaa && aaa_.display_active()) {
    return aaa_.framebuffer();
  }
  if (sam460_active()) {
    return sam460_.framebuffer();
  }
  if (pegasos2_active()) {
    return pegasos2_.framebuffer();
  }
  if (showing_pc_bridge()) {
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    render_pc_text(reinterpret_cast<const uint8_t*>(bridge_.text_screen()),
                   BridgeBoardCard::kCols, BridgeBoardCard::kRows, rgb, w, h);
    const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h);
    disp_fb_.resize(total);
    for (size_t i = 0; i < total; ++i) {
      disp_fb_[i] = 0xFF000000u |
                    (static_cast<uint32_t>(rgb[i * 3 + 0]) << 16) |
                    (static_cast<uint32_t>(rgb[i * 3 + 1]) << 8) |
                    static_cast<uint32_t>(rgb[i * 3 + 2]);
    }
    // Blinking VGA/CGA text cursor at (cursor_x, cursor_y)
    if (((chipset_.frame / 20) & 1) == 0) {
      int cx = std::clamp(bridge_.cursor_x(), 0, BridgeBoardCard::kCols - 1);
      int cy = std::clamp(bridge_.cursor_y(), 0, BridgeBoardCard::kRows - 1);
      for (int y = cy * 16 + 13; y < cy * 16 + 15 && y < h; ++y) {
        for (int x = cx * 8; x < cx * 8 + 8 && x < w; ++x) {
          disp_fb_[static_cast<size_t>(y) * w + x] = 0xFFFFD060u;
        }
      }
    }
    return disp_fb_.data();
  }
  if (showing_rpi_direct()) {
    return rpi_direct_.framebuffer();
  }
  if (showing_rtg_output()) {
    if (cvppc_.enabled() && (cvppc_.has_vram_pixels() || !rtg_.enabled())) {
      const int rw = cvppc_.disp_w();
      const int rh = cvppc_.disp_h();
      const size_t total = static_cast<size_t>(rw) * static_cast<size_t>(rh);
      if (disp_dirty_ || disp_fb_.size() != total) {
        if (cvppc_.has_vram_pixels()) {
          cvppc_.render_argb(disp_fb_);
        } else {
          disp_fb_.resize(total);
          resample_box(chipset_.framebuffer(), chipset_.fb_width(), chipset_.fb_height(),
                       disp_fb_.data(), rw, rh, &disp_scratch_);
        }
        disp_dirty_ = false;
      }
      return disp_fb_.data();
    }
    if (rtg_.enabled()) {
      if (saga_active() && (saga_vidmode_ & 0xFFu) != 0 && saga_plane_ptr_ != 0 &&
          saga_plane_ptr_ < RtgCard::kDefaultLinearBase) {
        // SAGA $DFF1EC plane pointer in Chip RAM ($000000) or 68080 Fast RAM ($08000000)
        auto& vram = const_cast<RtgCard&>(rtg_).vram();
        size_t bytes = static_cast<size_t>(rtg_.stride()) * static_cast<size_t>(rtg_.height());
        bytes = std::min(bytes, vram.size());
        if (saga_plane_ptr_ < chip_.size()) {
          size_t avail = std::min(bytes, chip_.size() - saga_plane_ptr_);
          std::memcpy(vram.data(), chip_.data() + saga_plane_ptr_, avail);
        } else if (saga_plane_ptr_ >= 0x08000000u && saga_plane_ptr_ - 0x08000000u < local_.size()) {
          size_t off = saga_plane_ptr_ - 0x08000000u;
          size_t avail = std::min(bytes, local_.size() - off);
          std::memcpy(vram.data(), local_.data() + off, avail);
        }
        const_cast<RtgCard&>(rtg_).set_vram_written(true);
        disp_dirty_ = true;
      }
      const int rw = rtg_.disp_w();
      const int rh = rtg_.disp_h();
      const size_t total = static_cast<size_t>(rw) * static_cast<size_t>(rh);
      if (disp_dirty_ || disp_fb_.size() != total) {
        if (rtg_.has_vram_pixels()) {
          rtg_.render_argb(disp_fb_);
          if (saga_active() && (saga_vidmode_ & 0xFFu) != 0 &&
              saga_spr_x_ < 0x3FFFu && saga_spr_y_ < 0x3FFFu) {
            bool v4_prog = (saga_hpixel_ >= 160 && saga_vpixel_ >= 100 && (((saga_vidmode_ >> 8) & 0xF8u) == 0));
            int div_x = (v4_prog && (saga_vidmode_ & 0x0100u)) ? 2 : 1;
            int div_y = (v4_prog && (saga_vidmode_ & 0x0200u)) ? 2 : 1;
            int cx = (static_cast<int>(saga_spr_x_) - 16) / div_x;
            int cy = (static_cast<int>(saga_spr_y_) - 8) / div_y;
            for (int dy = 0; dy < 16; ++dy) {
              int py = cy + dy;
              if (py < 0 || py >= rh) continue;
              uint32_t row_bits = saga_spr_bits_[dy];
              uint16_t p0 = static_cast<uint16_t>(row_bits >> 16);
              uint16_t p1 = static_cast<uint16_t>(row_bits & 0xFFFFu);
              if ((p0 | p1) == 0) continue;
              uint32_t* dst_row = disp_fb_.data() + static_cast<size_t>(py) * static_cast<size_t>(rw);
              for (int dx = 0; dx < 16; ++dx) {
                int px = cx + dx;
                if (px < 0 || px >= rw) continue;
                int bit = 15 - dx;
                uint32_t cidx = (((p1 >> bit) & 1u) << 1) | ((p0 >> bit) & 1u);
                if (cidx != 0) {
                  dst_row[px] = saga_spr_clut_[cidx - 1];
                }
              }
            }
          }
        } else {
          // Digital HDMI / VGA RTG Scandoubler / Framethrower output when AmigaOS is drawing planar screen in Chip RAM
          disp_fb_.resize(total);
          resample_box(chipset_.framebuffer(), chipset_.fb_width(), chipset_.fb_height(),
                       disp_fb_.data(), rw, rh, &disp_scratch_);
        }
        disp_dirty_ = false;
      }
      return disp_fb_.data();
    }
    // Monitor manually switched to RTG input with no RTG card installed: render dark NO RTG SIGNAL screen
    const size_t total = 800u * 600u;
    if (disp_dirty_ || disp_fb_.size() != total) {
      disp_fb_.assign(total, 0xFF0A0E14u);
      disp_dirty_ = false;
    }
    return disp_fb_.data();
  }
  int w = 0, h = 0;
  const int raw_w = chipset_.fb_width();
  const int raw_h = chipset_.fb_height();
  aspect_4_3_size(raw_w, raw_h, w, h);
  const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h);
  if (disp_dirty_ || disp_fb_.size() != total) {
    disp_fb_.resize(total);
    resample_box(chipset_.framebuffer(), raw_w, raw_h, disp_fb_.data(), w, h, &disp_scratch_);
    disp_dirty_ = false;
  }
  return disp_fb_.data();
}

void Machine::set_powered(bool on) { powered_ = on; }

bool Machine::audio_filter_enabled() const {
  // /LED is active low and only driven when DDRA bit 1 is an output.
  // Line low: bright LED and the low-pass is in circuit.
  if (!powered_) return false;
  return (cia_a_.ddra() & 0x02) != 0 && (cia_a_.pra() & 0x02) == 0;
}

int Machine::power_led() const {
  if (!powered_) return 0;
  return audio_filter_enabled() ? 2 : 1;
}

std::string Machine::cpu_label() const {
  if (sam460_active()) return sam460_.cpu_label();
  if (pegasos2_active()) return pegasos2_.cpu_label();
  std::string s;
  bool custom_speed_tag = true, cpu_named = false;
  const char* cstorm_cpu = (cfg_.cstorm_68k_type == 0) ? "MC68040" : "MC68060";
  if (cfg_.a4000 != 0) {
    std::string mname = (cfg_.a4000 == 3) ? "A4000T" : (cfg_.a4000 == 2 ? "A4000/040" : "A4000/030");
    if (cfg_.a4000_accel == 1) {
      s = mname + " + Vampire 4080 V4 (Vampire 68080): 68080 (AMMX/FPU/MMU) @ 80 MHz + " +
          std::to_string(cfg_.a4000_accel_ram_mb) + " MB RAM";
    } else if (cfg_.a4000_accel == 2) {
      s = mname + " + Commodore A3640: MC68040 (MMU/FPU) @ 25 MHz";
    } else if (cfg_.a4000_accel == 3) {
      s = mname + " + Apollo 4040: MC68040 (MMU/FPU) @ 40 MHz + " +
          std::to_string(cfg_.a4000_accel_ram_mb) + " MB RAM";
    } else if (cfg_.a4000_accel == 4) {
      s = mname + " + Apollo 4060: MC68060 (MMU/FPU) @ 50 MHz + " +
          std::to_string(cfg_.a4000_accel_ram_mb) + " MB RAM";
    } else if (cfg_.a4000_accel == 5) {
      s = mname + " + GVP G-Force 040 (4040): MC68040 @ " + std::to_string(cfg_.a4000_accel_mhz) + " MHz + " +
          std::to_string(cfg_.a4000_accel_ram_mb) + " MB RAM + SCSI-II";
    } else if (cfg_.a4000_accel == 6) {
      s = mname + " + GVP 4060 (T-Rex II): " + std::string(cstorm_cpu) + " @ " +
          std::to_string(cfg_.a4000_accel_mhz) + " MHz + " + std::to_string(cfg_.a4000_accel_ram_mb) + " MB RAM + SCSI-II";
    } else if (cfg_.a4000_accel == 7) {
      s = mname + " + Blizzard 4030: MC68030 + 68882 @ " + std::to_string(cfg_.a4000_accel_mhz) + " MHz";
      if (cfg_.a4000_accel_ram_mb > 0) s += " + " + std::to_string(cfg_.a4000_accel_ram_mb) + " MB RAM";
    } else if (cfg_.a4000_accel == 8) {
      s = mname + " + CyberStorm Mk I: " + std::string(cstorm_cpu) + " @ " +
          std::to_string(cfg_.a4000_accel_mhz) + " MHz + " + std::to_string(cfg_.a4000_accel_ram_mb) + " MB RAM";
      if (cfg_.accel_scsi_enabled) s += " + SCSI-II";
    } else if (cfg_.a4000_accel == 9) {
      s = mname + " + CyberStorm Mk II: " + std::string(cstorm_cpu) + " @ " +
          std::to_string(cfg_.a4000_accel_mhz) + " MHz + " + std::to_string(cfg_.a4000_accel_ram_mb) + " MB RAM";
      if (cfg_.accel_scsi_enabled) s += " + SCSI-II";
    } else if (cfg_.a4000_accel == 10) {
      s = mname + " + CyberStorm Mk III: MC68060 @ " + std::to_string(cfg_.a4000_accel_mhz) + " MHz + " +
          std::to_string(cfg_.a4000_accel_ram_mb) + " MB RAM + UW-SCSI";
    } else if (cfg_.a4000_accel == 11) {
      s = mname + " + CyberStorm PPC: " + std::string(cstorm_cpu) + " @ " +
          std::to_string(cfg_.a4000_accel_mhz) + " MHz + PPC 604e @ " + std::to_string(cfg_.ppc_mhz) + " MHz + " +
          std::to_string(cfg_.a4000_accel_ram_mb) + " MB RAM + UW-SCSI";
    } else if (cfg_.a4000_accel == 12) {
      s = mname + " + Commodore A3630 (A3400): MC68030 + 68882 @ 25 MHz";
    } else if (cfg_.a4000_accel == 13) {
      s = mname + " + Quikpak / Eagle 060: MC68060 @ " + std::to_string(cfg_.a4000_accel_mhz) + " MHz + " +
          std::to_string(cfg_.a4000_accel_ram_mb) + " MB EDO RAM";
    } else if (cfg_.a4000_accel == 14) {
      s = mname + " + Hardital PowerChanger 040: MC68040 @ " + std::to_string(cfg_.a4000_accel_mhz) + " MHz";
    } else if (cfg_.a4000_accel == 15) {
      s = mname + " + Phase 5 PowerUp (Dev Board): " + std::string(cstorm_cpu) + " @ " +
          std::to_string(cfg_.a4000_accel_mhz) + " MHz + PPC 603e @ " + std::to_string(cfg_.ppc_mhz) + " MHz + " +
          std::to_string(cfg_.a4000_accel_ram_mb) + " MB RAM";
    } else if (cfg_.a4000_accel == 16) {
      s = mname + " + Phase 5 PowerUp (Early Prototype): MC68030 @ 25 MHz + PPC 604 @ 66 MHz";
    } else if (cfg_.a4000_accel == 17) {
      s = mname + " + Phase 5 PowerUp (Dev Prototype): " + std::string(cstorm_cpu) + " @ " +
          std::to_string(cfg_.a4000_accel_mhz) + " MHz + PPC 604e @ " + std::to_string(cfg_.ppc_mhz) + " MHz + " +
          std::to_string(cfg_.a4000_accel_ram_mb) + " MB RAM";
    } else if (cfg_.a4000_accel == 18) {
      s = mname + " + Sonnet QuadDoubler 50 (Doubler 4000): MC68040 @ 50 MHz";
    } else if (cfg_.a4000_accel == 19) {
      s = mname + " + MacroSystem Warp Engine: MC68040 @ " + std::to_string(cfg_.a4000_accel_mhz) + " MHz + " +
          std::to_string(cfg_.a4000_accel_ram_mb) + " MB RAM + Fast SCSI-2";
    } else if (cfg_.a4000_accel == 20) {
      s = mname + " + RCS X-Calibur: MC68040 @ " + std::to_string(cfg_.a4000_accel_mhz) + " MHz + " +
          std::to_string(cfg_.a4000_accel_ram_mb) + " MB 64-bit Burst RAM";
    } else if (cfg_.aaa && cpu_choice(cfg_) != CpuChoice::Other) {
      const CpuChoice cpu = cpu_choice(cfg_);
      // Only the 68060-64 reaches the memory that AmigaOS does not see.
      const int mb = cfg_.a4000_ram_mb + (cpu == CpuChoice::M68060_64 ? cfg_.z3_ram_mb : static_cast<int>(z3_32_size() >> 20));
      s = std::string("A4000 (AAA/Nyx): ") + cpu_choice_name(cpu) + " (" + std::to_string(mb) + " MB Fast)";
      cpu_named = true;
    } else if (cfg_.a4000 >= 2) {
      s = mname + (cfg_.aaa ? " (AAA/Nyx)" : " (AGA)") + ": MC68040 (MMU/FPU) @ 25 MHz (" + std::to_string(cfg_.a4000_ram_mb) + " MB Fast)";
    } else {
      s = mname + " (AGA): 68030 @ 25 MHz + 68882 @ 25 MHz (" + std::to_string(cfg_.a4000_ram_mb) + " MB Fast)";
    }
    if (cvppc_.enabled()) s += " + CVPPC (8 MB)";
    if (mmu_maprom_active_) s += " + MapROM";
  } else if (cfg_.a3000 != 0 && cfg_.a3000_accel != 0) {
    if (cfg_.a3000_accel == 1) {
      s = "A3000 + GVP G-Force 040: MC68040 @ " + std::to_string(cfg_.a3000_accel_mhz) + " MHz + " +
          std::to_string(cfg_.a3000_accel_ram_mb) + " MB RAM";
    } else if (cfg_.a3000_accel == 2) {
      s = "A3000 + Apollo 3040: MC68040 @ " + std::to_string(cfg_.a3000_accel_mhz) + " MHz + " +
          std::to_string(cfg_.a3000_accel_ram_mb) + " MB RAM + SCSI";
    } else if (cfg_.a3000_accel == 3) {
      s = "A3000 + Apollo 3060: MC68060 @ " + std::to_string(cfg_.a3000_accel_mhz) + " MHz + " +
          std::to_string(cfg_.a3000_accel_ram_mb) + " MB RAM + SCSI";
    } else if (cfg_.a3000_accel == 4) {
      s = "A3000 + Commodore A3640: MC68LC040 @ 25 MHz (No FPU)";
    } else if (cfg_.a3000_accel == 5) {
      s = "A3000 + Apollo Viper 68080: 68080 (AMMX/FPU/MMU) @ 80 MHz + " +
          std::to_string(cfg_.a3000_accel_ram_mb) + " MB RAM";
    } else if (cfg_.a3000_accel == 6) {
      s = "A3000 + Blizzard 4030: MC68030 + 68882 @ " + std::to_string(cfg_.a3000_accel_mhz) + " MHz";
      if (cfg_.a3000_accel_ram_mb > 0) s += " + " + std::to_string(cfg_.a3000_accel_ram_mb) + " MB RAM";
    } else if (cfg_.a3000_accel == 7) {
      s = "A3000 + CyberStorm Mk II: " + std::string(cstorm_cpu) + " @ " +
          std::to_string(cfg_.a3000_accel_mhz) + " MHz + " + std::to_string(cfg_.a3000_accel_ram_mb) + " MB RAM + SCSI-II";
    } else if (cfg_.a3000_accel == 8) {
      s = "A3000 + CyberStorm Mk III: MC68060 @ " + std::to_string(cfg_.a3000_accel_mhz) + " MHz + " +
          std::to_string(cfg_.a3000_accel_ram_mb) + " MB RAM + UW-SCSI";
    } else if (cfg_.a3000_accel == 9) {
      s = "A3000 + CyberStorm PPC: " + std::string(cstorm_cpu) + " @ " +
          std::to_string(cfg_.a3000_accel_mhz) + " MHz + PPC 604e @ " + std::to_string(cfg_.ppc_mhz) + " MHz + " +
          std::to_string(cfg_.a3000_accel_ram_mb) + " MB RAM + UW-SCSI";
    } else if (cfg_.a3000_accel == 10) {
      s = "A3000 + Hardital PowerChanger 040: MC68040 @ " + std::to_string(cfg_.a3000_accel_mhz) + " MHz";
    } else if (cfg_.a3000_accel == 11) {
      s = "A3000 + MacroSystem Warp Engine: MC68040 @ " + std::to_string(cfg_.a3000_accel_mhz) + " MHz + " +
          std::to_string(cfg_.a3000_accel_ram_mb) + " MB RAM + Fast SCSI-2";
    } else if (cfg_.a3000_accel == 12) {
      s = "A3000 + PP&S Mercury 040: MC68040 @ " + std::to_string(cfg_.a3000_accel_mhz) + " MHz + " +
          std::to_string(cfg_.a3000_accel_ram_mb) + " MB RAM";
    } else if (cfg_.a3000_accel == 13) {
      s = "A3000 + PP&S A3000/040: MC68040 @ 25 MHz";
    }
    if (cvppc_.enabled()) s += " + CVPPC (8 MB)";
    if (mmu_maprom_active_) s += " + MapROM";
    if (cfg_.amber) s += " + Amber";
  } else if (cfg_.a3000 == 1) {
    std::string mhz = std::to_string(cfg_.a3000_mhz);
    s = "A3000: 68030 @ " + mhz + " MHz + 68882 @ " + mhz + " MHz";
    if (mmu_maprom_active_) s += " + MapROM";
    if (cfg_.amber) s += " + Amber";
  } else if (cfg_.a3000 == 2) {
    s = "A3000T: 68030 @ 33 MHz + 68882 @ 33 MHz + Amber";
    if (mmu_maprom_active_) s += " + MapROM";
  } else if (cfg_.a3000 == 3) {
    s = "A3000T+40: 68040 (MMU/FPU) @ 33 MHz + Amber";
    if (mmu_maprom_active_) s += " + MapROM";
  } else if (cfg_.a3000 == 4) {
    s = "A3000UX: 68030 @ 25 MHz + 68882 + Tape + TIGA";
    if (mmu_maprom_active_) s += " + MapROM";
  } else if (cfg_.a3000 == 5) {
    s = "A3500 Tower: 68030 @ 25 MHz + 68882 @ 25 MHz";
    if (cfg_.amber) s += " + Amber";
    if (mmu_maprom_active_) s += " + MapROM";
  } else if (cfg_.cdtv) {
    s = "CDTV  68000 @ 7.09 MHz";
    if (cfg_.cdtv_fmv) s += " + FMV";
    if (cfg_.cdtv_scsi) s += " + CDTV-SCSI";
    if (df_enabled_[0]) s += " + DF0:";
  } else if (cfg_.cd32) {
    s = "CD32 (AGA): 68EC020 @ 14.18 MHz (2 MB Chip + Akiko + CD-ROM)";
    if (cfg_.cd32_fmv) s += " + FMV";
    if (df_enabled_[0]) s += " + Ext DF0:";
  } else if (cfg_.walker) {
    const char* wcpu = (cfg_.walker_cpu_mhz >= 40) ? "MC68EC030" : "MC68030FE33B (MMU)";
    s = "Amiga Walker [PROTOTYPE] (AGA): " + std::string(wcpu) + " @ " +
        std::to_string(cfg_.walker_cpu_mhz) + " MHz";
    if (cfg_.walker_fpu) s += " + 68882 FPU";
    s += " (2 MB Chip";
    if (cfg_.walker_ram_mb > 0) s += " + " + std::to_string(cfg_.walker_ram_mb) + " MB Toni 32-Bit SIMM";
    s += " + Gayle R5 E-IDE)";
    if (mmu_maprom_active_) s += " + MapROM";
  } else if (cfg_.a1200) {
    if (cfg_.a1200_accel == 1) {
      s = (!cfg_.hdf.empty() || !cfg_.hd1.empty()) ? "A1200HD" : "A1200";
      s += " + Vampire 1200 V2: 68080 (AMMX/FPU/MMU) @ 80 MHz + " +
           std::to_string(cfg_.a1200_vampire_ram_mb) + " MB RAM";
      if (mmu_maprom_active_) s += " + MapROM";
    } else if (cfg_.a1200_accel == 2) {
      const char* bcpu = (cfg_.blizzppc_68k_type == 0) ? "MC68LC040"
                       : (cfg_.blizzppc_68k_type == 1) ? "MC68040"
                                                       : "MC68060";
      s = (!cfg_.hdf.empty() || !cfg_.hd1.empty()) ? "A1200HD" : "A1200";
      s += " + Blizzard PPC: " + std::string(bcpu) + " @ " + std::to_string(cfg_.blizzppc_68k_mhz) +
           " MHz + PPC 603e @ " + std::to_string(cfg_.blizzppc_ppc_mhz) + " MHz + " +
           std::to_string(cfg_.a1200_vampire_ram_mb) + " MB RAM";
      if (cfg_.accel_scsi_enabled) s += " + SCSI-II";
      if (mmu_maprom_active_) s += " + MapROM";
    } else {
      s = (!cfg_.hdf.empty() || !cfg_.hd1.empty())
              ? "A1200HD (AGA): 68EC020 @ 14.18 MHz (2 MB Chip + IDE HD)"
              : "A1200 (AGA): 68EC020 @ 14.18 MHz (2 MB Chip)";
    }
    if (cfg_.micronik_z3i) {
      s += " + MicroniK A1200 Z-3i (Z2/Z3/PCI";
      if (cfg_.micronik_z3i_ram_mb > 0) s += " + " + std::to_string(cfg_.micronik_z3i_ram_mb) + "M";
      if (cfg_.micronik_z3i_scsi) s += " + 123.device SCSI";
      s += ")";
    }
  } else if (cfg_.a600 && cfg_.a600_accel == 1) {
    s = "Apollo A620: 68020 @ 25 MHz + 68882 @ 25 MHz";
  } else if (cfg_.a600 && cfg_.a600_accel == 2) {
    std::string mhz = std::to_string(cfg_.a630_mhz);
    s = "Apollo A630: 68030 (MMU) @ " + mhz + " MHz + 68882 @ " + mhz + " MHz";
    if (mmu_maprom_active_) s += " + MapROM";
  } else if (cfg_.a600 && cfg_.a600_accel == 3) {
    s = "Apollo Viper 68080: 68080 (AMMX/FPU/MMU) @ 80 MHz + " +
        std::to_string(cfg_.a630_ram_mb) + " MB RAM";
    if (mmu_maprom_active_) s += " + MapROM";
  } else if (cfg_.side == 1) {
    s = "68EC030 @ " + std::to_string(cfg_.ec030_mhz) + " MHz";
    if (cfg_.fpu) s += " + 68882 @ " + std::to_string(cfg_.fpu_mhz) + " MHz";
  } else if (cfg_.a2500 != 0) {
    if (cfg_.a2500 == 3) {
      s = "A2500UX: 68030 @ 25 MHz (MMU) + 68882 + A2090 SCSI + Tape";
    } else {
      s = (cfg_.a2500 == 2) ? "A2500B (ECS): " : "A2500A (OCS): ";
      s += (cfg_.a2500_cpu == 1) ? "68030 @ 25 MHz + 68882 (A2630)" : "68020 @ 14 MHz + 68882 (A2620)";
    }
    if (mmu_maprom_active_) s += " + MapROM";
  } else if (cfg_.a2000) {
    s = "A2000HD: 68000 @ 7.09 MHz (1 MB Chip + Zorro II SCSI HD)";
  } else if (cfg_.a1500) {
    s = "A1500 UK: 68000 @ 7.09 MHz (Twin Internal 3.5\")";
  } else {
    custom_speed_tag = false;
    const char* cpu_name = "68000";
    switch (cpu_model()) {
      case CpuModel::M68000:   cpu_name = "68000"; break;
      case CpuModel::M68EC000: cpu_name = "68EC000"; break;
      case CpuModel::M68010:   cpu_name = "68010"; break;
      case CpuModel::M68EC020: cpu_name = "68EC020"; break;
      case CpuModel::M68020:   cpu_name = "68020"; break;
      case CpuModel::M68EC030: cpu_name = "68EC030"; break;
      case CpuModel::M68030:   cpu_name = "68030"; break;
      case CpuModel::M68EC040: cpu_name = "68EC040"; break;
      case CpuModel::M68LC040: cpu_name = "68LC040"; break;
      case CpuModel::M68040:   cpu_name = "68040"; break;
      case CpuModel::M68EC060: cpu_name = "68EC060"; break;
      case CpuModel::M68LC060: cpu_name = "68LC060"; break;
      case CpuModel::M68060:   cpu_name = "68060"; break;
      case CpuModel::M68080:   cpu_name = "68080 (Viper)"; break;
    }
    if (cfg_.cpu_mhz >= 28) {
      s = std::string(cpu_name) + (jit_speed() && cpu_030() ? " (JIT)" : " @ 28 MHz (Turbo)");
    } else if (cfg_.cpu_mhz >= 14) {
      s = std::string(cpu_name) + " @ 14 MHz (Fast x2)";
    } else {
      s = std::string(cpu_name) + " @ 7.09 MHz (Normal)";
    }
    if (cfg_.a500_fast_card == 2) {
      s += " + EXP-8000+ (" + std::to_string(cfg_.exp8000_ram_mb) + " MB";
      if (cfg_.exp8000_fpu_mhz > 0) s += " + 68882@" + std::to_string(cfg_.exp8000_fpu_mhz) + "MHz";
      s += ")";
    }
  }
  if (cfg_.cpu_override > 0 && custom_speed_tag && !cpu_named) {
    static const char* kCpuNames[] = {
        "Auto", "68000", "68EC000", "68010", "68EC020", "68020", "68EC030", "68030",
        "68EC040", "68LC040", "68040", "68EC060", "68LC060", "68060", "68080 Viper"};
    if (cfg_.cpu_override >= 1 && cfg_.cpu_override <= 14) {
      s += std::string(" [CPU: ") + kCpuNames[cfg_.cpu_override] + "]";
    }
  }
  if (cfg_.fpu_override > 0 && !cpu_named) {
    static const char* kFpuNames[] = {"Auto", "No FPU", "68881", "68882", "Internal FPU"};
    if (cfg_.fpu_override >= 1 && cfg_.fpu_override <= 4) {
      s += std::string(" [FPU: ") + kFpuNames[cfg_.fpu_override] + "]";
    }
  }
  if (cfg_.mmu_override > 0 && !cpu_named) {
    static const char* kMmuNames[] = {"Auto", "No MMU", "68451", "68851", "68461", "Internal MMU"};
    if (cfg_.mmu_override >= 1 && cfg_.mmu_override <= 5) {
      s += std::string(" [MMU: ") + kMmuNames[cfg_.mmu_override] + "]";
    }
  }
  if (custom_speed_tag) {
    if (jit_speed() && cpu_030()) s += cfg_.cpu_mhz == Config::kJitMax ? " [JIT max]" : " [JIT]";
    else if (cfg_.cpu_mhz >= 28) s += " [Turbo]";
    else if (cfg_.cpu_mhz >= 14) s += " [Fast x2]";
  }
  if (cfg_.ntsc) s += " [NTSC]";
  if (a570_active()) s += " + A570 CD";
  if (a2232_.enabled()) s += " + A2232";
  if (a2090_.enabled() && cfg_.commodore_scsi_ctrl >= 1 && cfg_.commodore_scsi_ctrl <= 5) {
    static const char* kScsiNames[] = {"", " + A2090", " + A2090A", " + A2090B", " + A2091", " + A4091"};
    s += kScsiNames[cfg_.commodore_scsi_ctrl];
  }
  if (a2031_video_present()) s += " + A2031";
  if (a520_modulator_present()) s += " + A520";
  if (rtg_.enabled() && rtg_.info()) {
    s += " + " + std::string(rtg_.info()->name) + " (" + std::to_string(rtg_.vram_mb()) + " MB RTG)";
  }
  if (net_.enabled() && net_.info()) {
    s += " + " + std::string(net_.info()->name);
  }
  if (scsi_exp_.enabled() && scsi_exp_.info()) {
    s += " + " + std::string(scsi_exp_.info()->manufacturer) + " " + scsi_exp_.info()->name;
  }
  if (ram_exp_.enabled() && ram_exp_.info()) {
    std::string sz_str = (ram_exp_.effective_kb() >= 1024 && (ram_exp_.effective_kb() % 1024) == 0)
                             ? (std::to_string(ram_exp_.effective_kb() / 1024) + " MB")
                             : (std::to_string(ram_exp_.effective_kb()) + " KB");
    s += " + " + std::string(ram_exp_.info()->manufacturer) + " " + ram_exp_.info()->name + " (" + sz_str + " " +
         ram_exp_.mem_type_label() + ")";
  }
  if (audio_exp_.enabled() && audio_exp_.info()) {
    s += " + " + std::string(audio_exp_.info()->manufacturer) + " " + audio_exp_.info()->name;
  }
  if (misc_proc_.enabled() && misc_proc_.info()) {
    const auto* minf = misc_proc_.info();
    s += " + " + std::string(minf->manufacturer) + " " + minf->name + " (" +
         std::to_string(misc_proc_.mhz()) + " MHz";
    if (misc_proc_.fpu_enabled()) {
      s += (minf->fpu_type == 1) ? " + 68881" : " + 68882";
    }
    if (misc_proc_.ram_mb() > 0) {
      s += " + " + std::to_string(misc_proc_.ram_mb()) + " MB RAM";
    }
    if (misc_proc_.has_ide()) {
      s += " + IDE HD";
    }
    s += ")";
  }
  if (usb_io_.enabled() && usb_io_.info()) {
    s += " + " + std::string(usb_io_.info()->manufacturer) + " " + usb_io_.info()->name;
  }
  if (bridge_.enabled() && bridge_.info()) {
    s += " + " + std::string(bridge_.info()->manufacturer) + " " + bridge_.info()->name;
  } else if (cfg_.pc286) {
    s += "  PC286";
  }
  if (misc_exp_.enabled() && misc_exp_.info()) {
    s += " + " + std::string(misc_exp_.info()->manufacturer) + " " + misc_exp_.info()->name;
  }
  if (sys_board_.enabled() && sys_board_.info()) {
    s += " + " + std::string(sys_board_.info()->manufacturer) + " " + sys_board_.info()->name;
  }
  if (pci_bus_.enabled() && pci_bus_.info() && pci_bus_.card_id() != 1) {
    s += " + " + std::string(pci_bus_.info()->manufacturer) + " " + pci_bus_.info()->name;
  }
  if (pci_bus_.provides_pci() || misc_proc_.card_id() == 160) {
    if (const auto* g = PciBusBoard::gpu_info(pci_bus_.gpu_card())) s += " + [PCI: " + std::string(g->name) + "]";
    if (const auto* a = PciBusBoard::sound_info(pci_bus_.sound_card())) s += " + [PCI: " + std::string(a->name) + "]";
    if (const auto* n = PciBusBoard::net_info(pci_bus_.net_card())) s += " + [PCI: " + std::string(n->name) + "]";
    if (const auto* u = PciBusBoard::usb_info(pci_bus_.usb_card())) s += " + [PCI: " + std::string(u->name) + "]";
  }
  if (!cfg_.amiga_host_folder.empty()) {
    s += " + AmigaHostHD";
  }
  return s;
}

int Machine::floppy_units() const {
  int n = 0;
  for (int i = 0; i < 4; ++i) {
    if (df_enabled_[i]) ++n;
  }
  return n;
}

bool Machine::floppy_enabled(int unit) const {
  if (unit < 0 || unit >= 4) return false;
  return df_enabled_[unit];
}

void Machine::set_floppy_enabled(int unit, bool en) {
  if (unit < 0 || unit >= 4) return;
  if ((cfg_.cdtv || cfg_.cd32) && unit != 0) en = false;
  df_enabled_[unit] = en;
  if (unit == 0) {
    cfg_.df0_enabled = en;
    if (cfg_.cd32) cfg_.cd32_ext_floppy = en;
  } else if (unit == 1) {
    cfg_.df1_enabled = en;
  }
  if (!en) {
    flush_floppy(unit);
    df_[unit].set_cia_lines(false, false);
  }
  refresh_cia_ports();
}

bool Machine::floppy_inserted(int unit) const {
  if (unit < 0 || unit >= 4) return false;
  return df_[unit].inserted();
}

bool Machine::floppy_write_protected(int unit) const {
  if (unit < 0 || unit >= 4) return false;
  return df_[unit].write_protected();
}

void Machine::set_floppy_write_protected(int unit, bool wp) {
  if (unit < 0 || unit >= 4) return;
  bool* prots[4] = {&cfg_.df0_protect, &cfg_.df1_protect, &cfg_.df2_protect, &cfg_.df3_protect};
  if (*prots[unit] != wp && wp) flush_floppy(unit);
  *prots[unit] = wp;
  df_[unit].set_write_protected(wp);
  refresh_cia_ports();
}

int Machine::floppy_cylinder(int unit) const {
  if (unit < 0 || unit >= 4) return 0;
  return df_[unit].cylinder();
}

int Machine::floppy_side(int unit) const {
  if (unit < 0 || unit >= 4) return 0;
  return df_[unit].side();
}

const std::string& Machine::floppy_path(int unit) const {
  static const std::string kEmpty;
  if (unit == 0) return cfg_.df0;
  if (unit == 1) return cfg_.df1;
  if (unit == 2) return cfg_.df2;
  if (unit == 3) return cfg_.df3;
  return kEmpty;
}

bool Machine::flush_floppy(int unit) {
  if (unit < 0 || unit >= 4) return false;
  if (!df_[unit].flush_dirty_track()) return false;
  const std::string& path = floppy_path(unit);
  if (df_[unit].write_protected() || path.empty() || df_[unit].adf_data().empty()) return false;
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  const auto& buf = df_[unit].adf_data();
  out.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
  return static_cast<bool>(out);
}

bool Machine::floppy_led(int unit) const {
  if (unit < 0 || unit >= 4 || !df_enabled_[unit]) return false;
  return df_[unit].motor_on();
}

void Machine::insert_floppy(int unit, const std::string& path, bool write_protect) {
  if (unit < 0 || unit >= 4 || ((cfg_.cdtv || cfg_.cd32) && unit != 0)) return;
  flush_floppy(unit);
  std::string* dfs[4] = {&cfg_.df0, &cfg_.df1, &cfg_.df2, &cfg_.df3};
  bool* prots[4] = {&cfg_.df0_protect, &cfg_.df1_protect, &cfg_.df2_protect, &cfg_.df3_protect};
  *dfs[unit] = path;
  *prots[unit] = write_protect;
  df_enabled_[unit] = true;
  if (unit == 0) {
    cfg_.df0_enabled = true;
    if (cfg_.cd32) cfg_.cd32_ext_floppy = true;
  } else if (unit == 1) {
    cfg_.df1_enabled = true;
  }
  if (cfg_.drives < unit + 1) cfg_.drives = unit + 1;
  if (scsi_exp_.is_catweasel() && unit < 2 && scsi_exp_.mount_catweasel_disk(unit, path)) {
    const auto& cwi = scsi_exp_.catweasel_disk(unit);
    if (cwi.amiga_adf_image.size() == 1802240u) {
      cfg_.hd_floppy = true;
      df_[unit].set_hd_capable(true);
    }
    df_[unit].insert(cwi.amiga_adf_image, write_protect, false);
    floppy_dma_seen_ = false;
    floppy_turbo_frames_ = 280;
    refresh_cia_ports();
    return;
  }
  auto data = load_file(path);
  if (data.empty()) {
    df_[unit].eject();
  } else {
    if (data.size() != 901120u && data.size() != 1802240u) {
      CatweaselDiskInfo cwi;
      if (load_catweasel_disk_image(path, cwi) && !cwi.amiga_adf_image.empty()) {
        if (unit < 2) scsi_exp_.mount_catweasel_disk(unit, path);
        data = std::move(cwi.amiga_adf_image);
      }
    }
    if (data.size() == 1802240u) {
      cfg_.hd_floppy = true;
      df_[unit].set_hd_capable(true);
    }
    df_[unit].insert(std::move(data), write_protect, false);
    floppy_dma_seen_ = false;
    floppy_turbo_frames_ = 280;
  }
  refresh_cia_ports();
}

void Machine::eject_floppy(int unit) {
  if (unit < 0 || unit >= 4) return;
  flush_floppy(unit);
  std::string* dfs[4] = {&cfg_.df0, &cfg_.df1, &cfg_.df2, &cfg_.df3};
  dfs[unit]->clear();
  if (unit < 2) scsi_exp_.eject_catweasel_disk(unit);
  df_[unit].eject();
  refresh_cia_ports();
}

bool Machine::mount_catweasel_disk(int unit, const std::string& path, bool write_protect) {
  if (unit < 0 || unit >= 2) return false;
  if (!scsi_exp_.mount_catweasel_disk(unit, path)) return false;
  const auto& cwi = scsi_exp_.catweasel_disk(unit);
  if (cwi.amiga_adf_image.empty()) return false;
  flush_floppy(unit);
  std::string* dfs[4] = {&cfg_.df0, &cfg_.df1, &cfg_.df2, &cfg_.df3};
  bool* prots[4] = {&cfg_.df0_protect, &cfg_.df1_protect, &cfg_.df2_protect, &cfg_.df3_protect};
  *dfs[unit] = path;
  *prots[unit] = write_protect;
  df_enabled_[unit] = true;
  if (unit == 0) {
    cfg_.df0_enabled = true;
    if (cfg_.cd32) cfg_.cd32_ext_floppy = true;
  } else if (unit == 1) {
    cfg_.df1_enabled = true;
  }
  if (cfg_.drives < unit + 1) cfg_.drives = unit + 1;
  if (cwi.amiga_adf_image.size() == 1802240u) {
    cfg_.hd_floppy = true;
    df_[unit].set_hd_capable(true);
  }
  df_[unit].insert(cwi.amiga_adf_image, write_protect, false);
  floppy_dma_seen_ = false;
  floppy_turbo_frames_ = 280;
  refresh_cia_ports();
  return true;
}

void Machine::eject_catweasel_disk(int unit) {
  eject_floppy(unit);
}

void Machine::update_cpu_speed() {
  if (cfg_.cpu_mhz >= 28) {
    if (!jit_speed()) cfg_.cpu_mhz = 28;
    if (cfg_.cpu_mhz != Config::kJitMax) jit_mips_ = 110;
    fast_div_ = std::max(base_fast_div_ * 4, 16);
  } else if (cfg_.cpu_mhz >= 14) {
    cfg_.cpu_mhz = 14;
    fast_div_ = base_fast_div_ * 2;
  } else {
    cfg_.cpu_mhz = 7;
    fast_div_ = base_fast_div_;
  }
  chipset_.turbo_floppy = cfg_.turbo_floppy || (cfg_.cpu_mhz >= 28);
}

void Machine::set_cpu_mhz(int mhz) {
  cfg_.cpu_mhz = (mhz == Config::kJit66 || mhz == Config::kJitMax) ? mhz : (mhz >= 28) ? 28 : (mhz >= 14 ? 14 : 7);
  update_cpu_speed();
  if (cfg_.cpu_mhz >= 28) {
    for (int i = 0; i < 4; ++i) {
      if (df_enabled_[i] && df_[i].motor_on() && df_[i].inserted()) floppy_turbo_frames_ = 60;
    }
    for (int i = 0; i < max_hd_units(); ++i) {
      if (hd_led(i)) hd_turbo_frames_ = 12;
    }
    if (cdrom_led()) hd_turbo_frames_ = 12;
  }
}

void Machine::set_ntsc(bool on) {
  cfg_.ntsc = on;
  chipset_.set_ntsc(on);
  apply_chipset_models();
  disp_dirty_ = true;
}

void Machine::set_turbo_floppy(bool on) {
  cfg_.turbo_floppy = on;
  chipset_.turbo_floppy = on || (cfg_.cpu_mhz >= 28);
  if (on) {
    for (int i = 0; i < 4; ++i) {
      if (df_enabled_[i] && df_[i].motor_on() && df_[i].inserted()) floppy_turbo_frames_ = 60;
    }
  }
}

void Machine::set_turbo_hd(bool on) {
  cfg_.turbo_hd = on;
  if (on) {
    for (int i = 0; i < max_hd_units(); ++i) {
      if (hd_led(i)) hd_turbo_frames_ = 12;
    }
    if (cdrom_led()) hd_turbo_frames_ = 12;
  }
}

bool Machine::attach_hd_live(int slot, const std::string& image_path, bool ro) {
  hd_image_error_.clear();
  const std::string path = open_hd_image_noted(image_path);
  if (!hd_image_error_.empty()) return false;
  if (sam460_active()) {
    int hd_num = (slot == 1) ? 2 : 1;
    if (hd_num == 1) cfg_.hdf = path; else cfg_.hd1 = path;
    return sam460_.attach_hdf(hd_num, path);
  }
  if (pegasos2_active()) {
    int unit = (slot == 1) ? 1 : 0;
    if (unit == 0) cfg_.hdf = path; else cfg_.hd1 = path;
    return pegasos2_.attach_ide(unit, path, false);
  }
  if (slot < 0 || slot > 1 || path.empty()) return false;
  if (ide_active()) {
    if (gvp_.target_attached(0) && same_disk(path, cfg_.scsi_hd0)) return true;  // it is there already
    if (gvp_.target_attached(1) && same_disk(path, cfg_.scsi_hd1)) return true;
    if (ide_[slot ^ 1].disk && same_disk(path, ide_[slot ^ 1].path)) return true;
    if (!attach_ide(slot, path, ro)) return false;
    if (slot == 0) { cfg_.hdf = path; cfg_.hd0_ro = ro; }
    else { cfg_.hd1 = path; cfg_.hd1_ro = ro; }
    return true;
  }
  if (gvp_.enabled()) {
    attach_gvp_hdf(gvp_, slot, path, ro);
    if (slot == 0) { cfg_.hdf = path; cfg_.hd0_ro = ro; }
    else { cfg_.hd1 = path; cfg_.hd1_ro = ro; }
    return gvp_.target_attached(slot);
  }
  return false;
}

bool Machine::reload_hd_slot_live(int slot) {
  if (slot < 0 || slot > 1) return false;
  if (ide_active() && !ide_[slot].path.empty()) {
    return attach_ide(slot, std::string(ide_[slot].path), ide_[slot].ro);
  }
  if (gvp_.enabled() && gvp_.target_attached(slot)) {
    const std::string& p = (slot == 0)
                               ? (!cfg_.scsi_hd0.empty() ? cfg_.scsi_hd0 : cfg_.hdf)
                               : (!cfg_.scsi_hd1.empty() ? cfg_.scsi_hd1 : cfg_.hd1);
    const bool r = (slot == 0)
                       ? (!cfg_.scsi_hd0.empty() ? cfg_.scsi_hd0_ro : cfg_.hd0_ro)
                       : (!cfg_.scsi_hd1.empty() ? cfg_.scsi_hd1_ro : cfg_.hd1_ro);
    if (!p.empty()) {
      attach_gvp_hdf(gvp_, slot, p, r);
      return true;
    }
  }
  return false;
}

bool Machine::turbo_io_active() const {
  // Frames that run ahead of time are not heard, so a fast CPU alone is no reason while sound plays.
  const bool turbo_sys = cfg_.cpu_mhz >= 28 && sound_frames_ == 0;
  return ((cfg_.turbo_floppy || turbo_sys) && floppy_turbo_frames_ > 0) ||
         ((cfg_.turbo_hd || turbo_sys) && hd_turbo_frames_ > 0);
}

bool Machine::scsi_board() const {
  if (cfg_.cd32) return misc_proc_.has_ide() || misc_exp_.enables_ide() || misc_proc_.is_pistorm();
  if (cfg_.cdtv) return cfg_.cdtv_scsi && gvp_.controller_present();
  return ide_active() || gvp_.controller_present() || a2090_.enabled();
}

int Machine::max_hd_units() const {
  if (cfg_.cd32) return (misc_proc_.has_ide() || misc_exp_.enables_ide() || misc_proc_.is_pistorm()) ? 2 : 0;
  if (cfg_.cdtv) return (cfg_.cdtv_scsi || scsi_exp_.enabled()) ? 2 : 0;
  if (ide_active() || cfg_.a3000 != 0 || cfg_.a2500 != 0 || a2090_.enabled() ||
      (a570_active() && cfg_.a570_scsi) || scsi_exp_.enabled() ||
      cfg_.side == 0 || cfg_.side == 1) return 2;
  return 0;
}

bool Machine::hd_present(int slot) const {
  if (slot < 0 || slot >= max_hd_units()) return false;
  if (ide_active()) return ide_[slot].disk != nullptr;
  return gvp_.controller_present() && gvp_.target_attached(slot);
}

bool Machine::hd_led(int slot) const {
  if (slot < 0 || slot >= max_hd_units()) return false;
  if (hd_on_a4091(slot)) return gvp_.target_active(slot) || (ide_[slot].disk && ide_[slot].led_frames > 0);
  if (ide_active()) return ide_[slot].disk && ide_[slot].led_frames > 0;
  return gvp_.controller_present() && gvp_.target_attached(slot) && gvp_.target_active(slot);
}

uint64_t Machine::hd_bytes(int slot) const {
  if (slot < 0 || slot >= max_hd_units()) return 0;
  if (ide_active()) return ide_[slot].bytes();
  return gvp_.target_size64(slot);
}

void Machine::set_cdrom_enabled(bool en) {
  cfg_.cdrom_enabled = en;
  if (!en || !cdrom_supported()) {
    if (!en) cfg_.cdrom.clear();
    gvp_.set_cdrom_drive_present(false);
    akiko_disc_changed_ = false;
    akiko_audio_playing_ = false;
  } else if (cdrom_controller() || cfg_.cd32) {
    gvp_.set_cdrom_drive_present(true);
  }
}

bool Machine::insert_cdrom(const std::string& path) {
  if (sam460_active()) {
    cfg_.cdrom = path;
    return sam460_.attach_cdrom(path);
  }
  if (pegasos2_active()) {
    cfg_.cdrom = path;
    return pegasos2_.attach_ide(2, path, true);
  }
  if (!cdrom_supported()) return false;
  CdRomImage img;
  if (!load_cdrom_image(path, img)) return false;
  cfg_.cdrom = path;
  cfg_.cdrom_enabled = true;
  if (cdrom_on_a4091()) {
    if (gvp_.cdrom_inserted()) cdrom_empty_frames_ = 0;
    gvp_.eject_cdrom();
    gvp_.set_cdrom_drive_present(true);
    cdrom_next_ = std::move(img);
    if (cdrom_empty_frames_ >= kCdSwapFrames) run_cdrom_swap();
  } else if (gvp_.controller_present() || cfg_.cd32) {
    gvp_.insert_cdrom(std::move(img), false);
    if (cfg_.cd32) {
      akiko_disc_changed_ = true;
      akiko_intreq_ |= 0x40000000u;
    }
    chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || akiko_irq();
    if (hd_turbo_frames_ < 90) hd_turbo_frames_ = 90;
  }
  if (bridge_.enabled()) {
    bridge_.set_cdrom_info(cdrom_inserted(), cdrom_volume_id(), cfg_.cdrom);
  }
  return true;
}

void Machine::run_cdrom_swap() {
  if (gvp_.cdrom_inserted()) return;
  if (cdrom_empty_frames_ < kCdSwapFrames) {
    ++cdrom_empty_frames_;
  } else if (cdrom_next_.valid()) {
    gvp_.insert_cdrom(std::move(cdrom_next_), false);
    cdrom_next_ = CdRomImage{};
  }
}

void Machine::eject_cdrom() {
  if (sam460_active()) {
    cfg_.cdrom.clear();
    sam460_.eject_cdrom();
    return;
  }
  if (pegasos2_active()) {
    cfg_.cdrom.clear();
    pegasos2_.eject_ide(2);
    return;
  }
  cfg_.cdrom.clear();
  cdrom_next_ = CdRomImage{};
  if (gvp_.cdrom_inserted()) cdrom_empty_frames_ = 0;
  gvp_.eject_cdrom();
  akiko_disc_changed_ = false;
  akiko_audio_playing_ = false;
  chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || akiko_irq();
  if (bridge_.enabled()) {
    bridge_.set_cdrom_info(false, "", "");
  }
}

bool Machine::cdrom_inserted() const {
  if (cfg_.cd32) return cfg_.cdrom_enabled && gvp_.cdrom_inserted();
  return cdrom_supported() && cdrom_controller() && (gvp_.cdrom_inserted() || cdrom_next_.valid());
}

bool Machine::cdrom_led() const {
  if (cfg_.cd32) return cfg_.cdrom_enabled && (akiko_cd_led_frames_ > 0 || gvp_.cdrom_active());
  return cdrom_supported() && cdrom_controller() && gvp_.cdrom_active();
}

const std::string& Machine::cdrom_volume_id() const {
  return gvp_.cdrom_volume_id();
}

void Machine::queue_key(uint8_t code) {
  if (usb_io_.is_usb()) {
    usb_io_.update_usb_hid(0, 0, (lmb_ ? 1u : 0u) | (rmb_ ? 2u : 0u), code);
  }
  if (key_queue_.size() < 256) key_queue_.push_back(code);
  service_keyboard(0);
  chipset_.cia_a_irq = cia_a_.irq_line();
}

void Machine::service_keyboard(int eclocks) {
  if (cia_a_.consume_kbd_ack() && key_wait_e_ > 140) key_wait_e_ = 140;
  if (key_wait_e_ > 0) {
    key_wait_e_ -= eclocks;
    if (key_wait_e_ < 0) key_wait_e_ = 0;
  }
  if (key_wait_e_ == 0 && !key_queue_.empty() && (cia_a_.cra() & 0x40) == 0) {
    uint8_t raw = key_queue_.front();
    key_queue_.pop_front();
    // HRM Chapter 8: Amiga keyboard rotates raw keycode left 1 bit (6-5-4-3-2-1-0-7) and inverts (~) onto KDAT.
    uint8_t enc = static_cast<uint8_t>(~((raw << 1) | (raw >> 7)));
    cia_a_.receive_serial(enc);
    key_wait_e_ = 10000;  // ~14 ms fallback if software polls SDR without SPMODE handshake
  }
}

void Machine::set_printer_enabled(bool on) {
  cfg_.printer = on;
  if (!on) {
    printer_busy_ = false;
    acks_owed_ = 0;
    ack_e_ = 0;
  }
  refresh_cia_ports();
}

void Machine::parallel_strobe() {
  ++parallel_strobes_;
  if (!cfg_.printer) return;
  uint8_t data = cia_a_.port_b_pins();
  if (print_sink_) print_sink_->on_byte(data);
  ++acks_owed_;
  if (acks_owed_ == 1) ack_e_ = 8;  // a few E clocks, then /ACK
  printer_busy_ = true;
  refresh_cia_ports();
}

void Machine::service_printer(int eclocks) {
  if (print_sink_) print_sink_->on_cycles(cpu_.cycles);
  if (acks_owed_ <= 0 || eclocks <= 0) return;
  int left = eclocks;
  while (acks_owed_ > 0 && left > 0) {
    if (ack_e_ > left) {
      ack_e_ -= left;
      left = 0;
      break;
    }
    left -= ack_e_;
    ack_e_ = 0;
    cia_a_.flag_falling();
    ++parallel_acks_;
    --acks_owed_;
    if (acks_owed_ > 0) ack_e_ = 8;
  }
  printer_busy_ = acks_owed_ > 0;
}

void Machine::serial_out(uint8_t byte) {
  if (audio_exp_.has_midi()) {
    audio_exp_.midi_tx_byte(byte);
  }
  if (sys_board_.has_laserdisc()) {
    sys_board_.serial_tx_byte(byte);
  }
  if (misc_exp_.is_genitizer_tablet()) {
    misc_exp_.serial_tx_byte(byte);
  }
  if (byte == 0 || byte == '\r') return;
  note(std::string(1, static_cast<char>(byte)));
}

void Machine::set_analog_joystick(int port, float norm_x, float norm_y, uint8_t buttons, bool connected) {
  misc_exp_.set_smartport_analog_joy(port, norm_x, norm_y, buttons, connected);
}

void Machine::set_graphics_tablet_state(bool connected, float norm_x, float norm_y, float pressure,
                                        uint8_t buttons, bool in_proximity, uint8_t macro_zone) {
  misc_exp_.set_host_tablet_state(connected, norm_x, norm_y, pressure, buttons, in_proximity, macro_zone);
}

void Machine::mouse_move(int dx, int dy) {
  mouse_x_ = (mouse_x_ + dx) & 0xFF;
  mouse_y_ = (mouse_y_ + dy) & 0xFF;
  if (usb_io_.is_usb()) {
    usb_io_.update_usb_hid(dx, dy, (lmb_ ? 1u : 0u) | (rmb_ ? 2u : 0u), 0);
  }
  if (sys_board_.has_lightgun()) {
    sys_board_.set_lightgun_pos(0, static_cast<uint8_t>(mouse_x_), static_cast<uint8_t>(mouse_y_), lmb_, rmb_);
  }
  if (sys_board_.has_periscope_ppi()) {
    sys_board_.set_periscope_position(static_cast<uint8_t>(std::clamp(mouse_x_, 2, 254)));
  }
}

void Machine::set_mouse_buttons(bool left, bool right) {
  lmb_ = left;
  rmb_ = right;
  if (usb_io_.is_usb()) {
    usb_io_.update_usb_hid(0, 0, (lmb_ ? 1u : 0u) | (rmb_ ? 2u : 0u), 0);
  }
  if (sys_board_.has_lightgun()) {
    sys_board_.set_lightgun_pos(0, static_cast<uint8_t>(mouse_x_), static_cast<uint8_t>(mouse_y_), lmb_, rmb_);
  }
}

void Machine::set_joystick(int dx, int dy, bool fire) {
  joy_x_ = dx;
  joy_y_ = dy;
  joy_fire_ = fire;
}

void Machine::add_breakpoint(uint32_t addr) {
  addr &= ~1u;
  for (uint32_t b : debug_breakpoints_) {
    if (b == addr) return;
  }
  debug_breakpoints_.push_back(addr);
}

void Machine::remove_breakpoint(uint32_t addr) {
  addr &= ~1u;
  for (auto it = debug_breakpoints_.begin(); it != debug_breakpoints_.end(); ++it) {
    if (*it == addr) {
      debug_breakpoints_.erase(it);
      return;
    }
  }
}

void Machine::clear_breakpoints() {
  debug_breakpoints_.clear();
  debug_temp_bp_active_ = false;
  debug_bp_hit_ = false;
}

bool Machine::has_breakpoint(uint32_t addr) const {
  addr &= ~1u;
  for (uint32_t b : debug_breakpoints_) {
    if (b == addr) return true;
  }
  return false;
}

void Machine::step_instruction() {
  if (cpu_.halted) return;
  debug_bp_hit_ = false;
  uint64_t before = cpu_.cycles;
  bool was_halted = cpu_.halted;
  already_clocked_ = 0;
  in_cpu_step_ = true;
  cpu_.step();
  in_cpu_step_ = false;
  if (cpu_.halted && !was_halted && faults_logged_ < 8) {
    note(cpu_.dump_state());
    ++faults_logged_;
  }
  if (ppc_.enabled() && ppc_.running()) {
    int ppc_steps = std::max(1, (ppc_.mhz() + 39) / 40);
    ppc_.step(ppc_steps);
  }
  int used = static_cast<int>(cpu_.cycles - before) - already_clocked_;
  if (used < 0) used = 0;
  int div = chip_bus_ ? 2 : fast_div_;
  chip_bus_ = false;
  cck_accum_ += used;
  int ccks = 0;
  while (cck_accum_ >= div) {
    cck_accum_ -= div;
    ++ccks;
  }
  if (ccks > 0) {
    advance_color_clocks(ccks);
  } else {
    chipset_.cia_a_irq = cia_a_.irq_line();
    chipset_.cia_b_irq = cia_b_.irq_line();
    chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || net_.irq() || ppc_.irq_to_68k();
  }
  disp_dirty_ = true;
}

void Machine::prepare_for_ram_injection(uint32_t target_addr, bool for_execution) {
  if (for_execution) {
    floppy_turbo_frames_ = 0;
    hd_turbo_frames_ = 0;
    if (cpu_.cycles < 1000 && !kick_.empty() && overlay_on()) {
      for (int i = 0; i < 4 && overlay_on(); ++i) {
        run_frame();
      }
    }
    cpu_.stopped = false;
    cpu_.halted = false;
    debug_bp_hit_ = false;
    debug_temp_bp_active_ = false;
  }
  if (overlay_on() && (target_addr & 0x00FFFFFFu) < 0x00200000u) {
    // Drop /OVL so Chip RAM $000000..$1FFFFF is mapped for CPU fetches, Disassembler, and Hex Viewer.
    cia_a_.write(2, static_cast<uint8_t>(cia_a_.ddra() | 0x01u));
    cia_a_.write(0, static_cast<uint8_t>(cia_a_.pra() & ~0x01u));
    toni_sysctrl_ &= ~0x02u;
  }
  if (for_execution) {
    auto is_valid_ram_sp = [&](uint32_t sp) -> bool {
      if ((sp & 1u) != 0 || sp < 0x00000800u) return false;
      if (sp < chip_.size()) return true;
      auto props = memory_region_props(sp);
      return props.size_kb > 0;
    };
    uint32_t default_sp = std::min<uint32_t>(static_cast<uint32_t>(chip_.size()), 0x00080000u) - 0x200u;
    if (default_sp >= target_addr && default_sp < target_addr + 0x4000u) {
      default_sp = (target_addr >= 0x00010000u) ? ((target_addr - 0x400u) & ~3u) : 0x0007FE00u;
    }
    default_sp &= ~3u;
    if (!is_valid_ram_sp(cpu_.ssp)) {
      cpu_.ssp = default_sp;
    }
    if (!is_valid_ram_sp(cpu_.a[7])) {
      cpu_.a[7] = default_sp;
      cpu_.sync_sp_from_a7();
    }
  }
  disp_dirty_ = true;
}

void Machine::run_cycles(uint64_t cycles) {
  uint64_t start = cpu_.cycles;
  const bool check_bps = !debug_breakpoints_.empty() || debug_temp_bp_active_;
  models_known_ = false;
  cpu_model_now_ = cpu_model();
  mmu_model_now_ = mmu_model();
  bus_24bit_now_ = cpu_24bit_bus();
  models_known_ = true;
  const struct Forget {
    bool& known;
    ~Forget() { known = false; }
  } forget{models_known_};
  cpu_.refresh_cpu_cache();
  chipset_.hidden = cfg_.aaa && aaa_.display_active();
  if (jit_speed() && !check_bps && !ppc_.enabled() && cpu_030() && cpu_.jit() != nullptr) {
    return run_jit(static_cast<int>((cycles + 1) / 2));
  }
  while (cpu_.cycles - start < cycles && !cpu_.halted) {
    if (check_bps) {
      const uint32_t cur_pc = cpu_.pc & ~1u;
      if (debug_skip_once_ && cur_pc == debug_skip_pc_) {
        debug_skip_once_ = false;
      } else {
        bool hit = (debug_temp_bp_active_ && cur_pc == (debug_temp_bp_ & ~1u));
        if (!hit) {
          for (uint32_t b : debug_breakpoints_) {
            if (b == cur_pc) { hit = true; break; }
          }
        }
        if (hit) {
          if (debug_temp_bp_active_ && cur_pc == (debug_temp_bp_ & ~1u)) {
            debug_temp_bp_active_ = false;
          }
          debug_bp_hit_ = true;
          debug_bp_hit_pc_ = cur_pc;
          debug_skip_once_ = true;
          debug_skip_pc_ = cur_pc;
          disp_dirty_ = true;
          break;
        }
      }
    }
    // A stopped CPU only waits for an interrupt, in steps of four cycles.
    if (cpu_.stopped && !check_bps && !chip_bus_ && !ppc_.enabled() && interrupt_level() == 0) {
      do {
        const uint64_t left = (cycles - (cpu_.cycles - start) + 3) / 4;
        const int to_clock = cck_accum_ + 4 >= fast_div_ ? 1 : (fast_div_ - cck_accum_ + 3) / 4;
        const int steps = static_cast<int>(std::min<uint64_t>(left, static_cast<uint64_t>(to_clock)));
        cpu_.wait_stopped(steps);
        cck_accum_ += steps * 4;
        int ccks = 0;
        for (; cck_accum_ >= fast_div_; ++ccks) cck_accum_ -= fast_div_;
        if (ccks > 0) advance_color_clocks(ccks);
      } while (cpu_.cycles - start < cycles && interrupt_level() == 0);
      continue;
    }
    uint64_t before = cpu_.cycles;
    bool was_halted = cpu_.halted;
    already_clocked_ = 0;
    in_cpu_step_ = true;
    cpu_.step_same_model();
    in_cpu_step_ = false;
    if (cpu_.halted && !was_halted && faults_logged_ < 8) {
      note(cpu_.dump_state());
      ++faults_logged_;
    }
    if (ppc_.enabled() && ppc_.running()) {
      int ppc_steps = std::max(1, (ppc_.mhz() + 39) / 40);
      ppc_.step(ppc_steps);
    }
    int used = static_cast<int>(cpu_.cycles - before) - already_clocked_;
    if (used < 0) used = 0;
    int div = chip_bus_ ? 2 : fast_div_;
    chip_bus_ = false;
    cck_accum_ += used;
    int ccks = 0;
    while (cck_accum_ >= div) {
      cck_accum_ -= div;
      ++ccks;
    }
    if (ccks > 0) {
      advance_color_clocks(ccks);
    } else {
      chipset_.cia_a_irq = cia_a_.irq_line();
      chipset_.cia_b_irq = cia_b_.irq_line();
      chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || net_.irq() || ppc_.irq_to_68k();
    }
  }
}

// RAM that only the CPU and DMA look at, and ROM. Everything with a register, or whose owner wants
// to know of a write, is missing here, and the interpreter reaches it with read16 and so on.
uint8_t* Machine::plain_page(uint32_t addr, bool write) {
  constexpr uint32_t kSize = 4096;
  if (cfg_.walker || cpu_24bit_bus()) return nullptr;
  if (uint8_t* p = motherboard_ram(addr, kSize)) return p;
  if (addr >= 0x01000000u) {
    if (addr >= 0xFF000000u) return nullptr;
    if (addr >= 0x08000000u && addr - 0x08000000u + uint64_t{kSize} <= local_.size()) return &local_[addr - 0x08000000u];
    if (uint8_t* p = high_chip_ptr(addr, kSize)) return p;
    return z3_ptr(addr, kSize);
  }
  if (addr < 0x200000u) {
    if (!write && overlay_on()) return nullptr;
    return chip_.size() >= (1u << 20) && addr + kSize <= chip_.size() ? &chip_[addr] : nullptr;
  }
  if (addr >= 0xF80000u && !write && !cfg_.a1000 && !cvppc_.enabled()) {
    const uint32_t at = (addr - 0xF80000u) & (kick_.size() == 256 * 1024 ? 0x3FFFFu : 0x7FFFFu);
    return at + kSize <= kick_.size() ? &kick_[at] : nullptr;
  }
  return nullptr;
}

uint64_t Machine::memory_map() const {
  uint64_t h = (overlay_on() ? 1u : 0u) | (high_chip_managed_ ? 2u : 0u) | uint64_t{z3_pieces_} << 2;
  const auto mix = [&h](uint64_t v) { h = (h ^ v) * 0x9E3779B97F4A7C15ull, h ^= h >> 31; };
  mix(ram_exp_.base_addr());
  mix(static_cast<uint64_t>(cpu_model_now_) << 8 | (fpu_present() ? 1u : 0u));
  const auto block = [&mix](const auto& v) { mix(reinterpret_cast<uintptr_t>(v.data())), mix(v.size()); };
  block(chip_), block(local_), block(a3000_ram_), block(z3_ram_), block(kick_);
  return h;
}

// The main loop with translated code. It runs for a few colour clocks at a time, 4 microseconds,
// and the chips follow; an access to them ends that at once, and happens when everything before it
// has taken its time. One colour clock is so many instructions as the speed says.
void Machine::run_jit(int ccks) {
  constexpr int kSlice = 16, kUnit = 64;  // units of time in an instruction
  M68kJit& jit = *cpu_.jit();
  const double ccks_a_second = cfg_.ntsc ? 3579545.0 : 3546895.0;
  const int clock = std::max(kUnit, static_cast<int>(jit_mips_ * 1e6 / ccks_a_second * kUnit));
  const int slow = clock / std::max(fast_div_, 1);  // for a cycle when the interpreter does it all
  const bool timed = cfg_.cpu_mhz == Config::kJitMax;
  const uint64_t until = cck_total_ + static_cast<uint64_t>(ccks);
  const auto pass = [&] {
    const int n = jit_units_ / clock;
    jit_units_ -= n * clock;
    if (n > 0) advance_color_clocks(n);
    return n > 0;
  };
  while (cck_total_ < until && !cpu_.halted) {
    const int left = static_cast<int>(std::min<uint64_t>(until - cck_total_, kSlice));
    const int level = interrupt_level();
    if (cpu_.stopped && level == 0) {
      cpu_.wait_stopped(1);
      advance_color_clocks(std::min(left, 2));
      continue;
    }
    bool stepped_alone = true;
    if (level <= ((cpu_.sr >> 8) & 7) && level != 7 && cpu_.jit_possible()) {
      const uint64_t map = memory_map();
      if (map != jit_map_) jit_map_ = map, jit.forget_map();
      const uint64_t cycles = cpu_.cycles;
      const int n = std::max(1, (left * clock - jit_units_) / kUnit);
      const auto t0 = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
      const int done = jit.run(n);
      if (timed) jit_seconds_ += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      cpu_.cycles = cycles + static_cast<uint64_t>(done) * 4;
      jit_done_ += static_cast<uint64_t>(done);
      if (const uint32_t a4 = cpu_.a[4]; a4 != jit_a4_) {  // as in read16
        jit_a4_ = a4;
        if (a4 != showconfig_patched_addr_ && a4 >= 0x400u && (a4 & 1) == 0) maybe_populate_showconfig_table(a4);
      }
      jit_units_ += done * kUnit;
      if (done > 0) {
        jit_slow_steps_ = 0;
        pass();
        if (!jit.wants_step()) continue;
      }
      stepped_alone = false;
      if (interrupt_level() > level) continue;
    }
    // One instruction by the interpreter.
    const uint64_t before = cpu_.cycles;
    const bool was_halted = cpu_.halted;
    already_clocked_ = 0;
    chip_bus_ = false;
    chip_accesses_ = 0;
    in_cpu_step_ = true;
    cpu_.step_same_model();
    in_cpu_step_ = false;
    if (cpu_.halted && !was_halted && faults_logged_ < 8) {
      note(cpu_.dump_state());
      ++faults_logged_;
    }
    int used = std::max(0, static_cast<int>(cpu_.cycles - before) - already_clocked_);
    if (chip_bus_) {  // two colour clocks for each access, as on a real chip bus
      const int n = std::max(1, chip_accesses_);
      used = std::max(0, used - n * 4);
      jit_units_ += n * 2 * clock;
    }
    chip_bus_ = false;
    // Between translated code, an instruction takes as long as one there. But when the interpreter
    // has to do everything, it is a processor of the speed that it can reach.
    if (stepped_alone || ++jit_slow_steps_ > 64) jit_units_ += used * slow;
    else jit_units_ += used * (kUnit / 4);
    if (!pass()) {
      chipset_.cia_a_irq = cia_a_.irq_line();
      chipset_.cia_b_irq = cia_b_.irq_line();
      chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || net_.irq() || ppc_.irq_to_68k();
    }
  }
}

// As fast as the PC allows: what the frame has left after the chips, with room for everything else.
void Machine::settle_jit_speed(double seconds) {
  const double frame = 1.0 / (cfg_.ntsc ? 59.94 : 50.0);
  // Only a frame with work says how fast it can be.
  if (static_cast<double>(jit_done_) > jit_mips_ * 1e6 * frame / 2 && jit_seconds_ > 1e-5) {
    const double chips = std::max(0.0, seconds - jit_seconds_);
    const double rate = static_cast<double>(jit_done_) / jit_seconds_;
    const double share = std::clamp((0.7 * frame - chips) / frame, 0.05, 0.7);
    const double mips = std::clamp(rate * share / 1e6, 50.0, 20000.0);
    jit_mips_ += (mips - jit_mips_) * (mips < jit_mips_ ? 0.5 : 0.25);
  }
  jit_done_ = 0;
  jit_seconds_ = 0;
}

void Machine::audio_to_stereo() {
  audio_stereo_.resize(audio_.size() * 2);
  for (size_t i = 0; i < audio_.size(); ++i) audio_stereo_[i * 2] = audio_stereo_[i * 2 + 1] = audio_[i];
}

void Machine::run_frame() {
  if (cdrom_on_a4091()) run_cdrom_swap();
  if (sam460_active()) {
    sam460_.run_frame();
    audio_.assign(882, 0);
    audio_to_stereo();
    return;
  }
  if (pegasos2_active()) {
    pegasos2_.run_frame();
    audio_.assign(882, 0);
    audio_to_stereo();
    return;
  }
  if (gayle_active() && pcmcia_.card_present()) {
    pcmcia_.poll();
    chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || net_.irq();
  }
  if (net_.enabled()) {
    net_.poll_host_network();
    chipset_.gvp_irq = gvp_.irq() || gayle_irq() || a2090_.irq() || net_.irq();
  }
  int last_frame = chipset_.frame;
  int target_frame = last_frame + 1;
  int max_iters = 4096;
  const auto frame_start = std::chrono::steady_clock::now();
  while (chipset_.frame < target_frame && max_iters-- > 0) {
    int rem_ccks = chipset_.remaining_frame_ccks();
    if (cpu_.halted) {
      advance_color_clocks(rem_ccks);
      break;
    }
    run_cycles(static_cast<uint64_t>(rem_ccks) * 2u);
    if (debug_bp_hit_) break;
    if (chipset_.frame < last_frame) {
      target_frame = chipset_.frame + 1;
    }
    last_frame = chipset_.frame;
  }
  if (cfg_.cpu_mhz == Config::kJitMax) {
    settle_jit_speed(std::chrono::duration<double>(std::chrono::steady_clock::now() - frame_start).count());
  }
  if (showing_rpi_direct()) {
    rpi_direct_.tick_frame();
  }
  chipset_.end_of_frame_audio(audio_);
  if (audio_exp_.enabled()) {
    audio_exp_.mix_frame_audio(audio_, chipset_.audio_sample_rate());
  }
  audio_to_stereo();
  if (cfg_.aaa) {
    aaa_.end_of_frame();
    aaa_.mix_audio(audio_stereo_);
    for (size_t i = 0; i < audio_.size(); ++i) {
      audio_[i] = static_cast<int16_t>((audio_stereo_[i * 2] + audio_stereo_[i * 2 + 1]) / 2);
    }
  }
  const auto [low, high] = std::minmax_element(audio_stereo_.begin(), audio_stereo_.end());
  if (low != audio_stereo_.end() && *high - *low > 32) {
    sound_frames_ = 50;
  } else if (sound_frames_ > 0) {
    --sound_frames_;
  }
}

int Machine::effective_agnus_model() const {
  if (cfg_.agnus_model >= 1 && cfg_.agnus_model <= 11) return cfg_.agnus_model;
  if (saga_active()) return 11;  // Apollo SAGA Alice
  if (cfg_.walker) return 10;    // CSG 8374 Rev 3/4 (391010-02 AGA Alice 2MB, VPOSR=$23/$33)
  if (cfg_.a1200 || cfg_.cd32 || cfg_.a4000 != 0) return 9;  // CSG 8374 Rev 2 (391010-01 AGA Alice 2MB, VPOSR=$22/$32)
  if (cfg_.a3000 != 0) return 6;  // CSG 8372AB / 8372B (318069-03 2MB ECS Super Agnus)
  if (cfg_.a500_plus || cfg_.a600) {
    return (chip_.size() >= 2u * 1024u * 1024u) ? 8 : 7;  // CSG 8375 2MB or 1MB ECS Fat Agnus
  }
  if (cfg_.a1500 || cfg_.a2000 || cfg_.a2500 >= 2 || cfg_.cdtv ||
      (cfg_.a2500 == 0 && chip_.size() >= 1024u * 1024u)) {
    return 5;  // CSG 8372A (318069-02 1MB ECS Fat Agnus)
  }
  if (cfg_.a1000) return cfg_.ntsc ? 1 : 2;  // MOS 8361 (NTSC) / MOS 8367 (PAL) Thin Agnus
  return cfg_.ntsc ? 3 : 4;                  // MOS 8370 (NTSC) / MOS 8371 (PAL) Fat Agnus
}

int Machine::effective_denise_model() const {
  if (cfg_.denise_model >= 1 && cfg_.denise_model <= 6) return cfg_.denise_model;
  if (saga_active()) return 6;  // Apollo SAGA Lisa
  if (cfg_.a1200 || cfg_.walker || cfg_.cd32 || cfg_.a4000 != 0) return 5;  // CSG 8375R0 / 4203 (391227-01 AGA Lisa)
  if (cfg_.a500_plus || cfg_.a600 || cfg_.a3000 != 0 || cfg_.a2500 >= 2) return 4;  // CSG 8373R4 ECS Super Denise
  return 2;  // MOS 8362R6 / 8362R8 OCS Denise (with EHB)
}

int Machine::effective_paula_model() const {
  if (cfg_.paula_model >= 1 && cfg_.paula_model <= 4) return cfg_.paula_model;
  if (saga_active()) return 4;  // Apollo SAGA Paula (ARNE 16-Bit)
  if (cfg_.a600 || cfg_.a1200 || cfg_.walker || cfg_.a4000 != 0 || cfg_.cd32) return 3;  // CSG 8364R7 PLCC-52 (391077-01)
  if (cfg_.a1000) return 1;  // MOS 8364R4 DIP-48 Early OCS Paula
  return 2;                  // CSG 8364R7 DIP-48 Revised OCS/ECS Paula
}

int Machine::effective_gary_model() const {
  if (cfg_.gary_model >= 1 && cfg_.gary_model <= 7) return cfg_.gary_model;
  if (cfg_.walker) return 7;                 // CSG 391424-02 AA-GAYLE-R5 + Toni XC4013 FPGA + C&T F82C735 Super I/O
  if (cfg_.cd32) return 6;                   // CSG 391563-01 Akiko Rev $CAFE
  if (cfg_.a600 || cfg_.a1200) return 4;     // CSG 4101 Gayle Rev $0D ($D0)
  if (cfg_.a3000 != 0 || cfg_.a4000 != 0) return 3;  // CSG 390540-02 Fat Gary
  if (cfg_.a1000) return 1;                  // A1000 Discrete PAL/TTL Bus Logic
  return 2;                                  // MOS 5719 Gary
}

int Machine::effective_ramsey_model() const {
  if (cfg_.ramsey_model >= 1 && cfg_.ramsey_model <= 2) return cfg_.ramsey_model;
  if (cfg_.a4000 != 0 || cfg_.a3000 >= 2) return 2;  // CSG 390541-07 Ramsey-07 ($0F)
  if (cfg_.a3000 == 1) return 1;                     // CSG 390541-04 Ramsey-04 ($0D)
  return 0;
}

int Machine::effective_dmac_model() const {
  if (cfg_.dmac_model >= 1 && cfg_.dmac_model <= 3) return cfg_.dmac_model;
  if (cfg_.a3000 >= 2 || cfg_.a4000 == 3) return 3;  // CSG 390537-04 Super DMAC-04
  if (cfg_.a3000 == 1) return 2;                     // CSG 390537-02 Super DMAC-02
  if (cfg_.cdtv || a570_active() || a2090_.mode() == 4 || gvp_.enabled()) return 1;  // CSG 390563-01/02 DMAC
  return 0;
}

int Machine::effective_buster_model() const {
  if (cfg_.buster_model >= 1 && cfg_.buster_model <= 4) return cfg_.buster_model;
  if (cfg_.a4000 != 0 || cfg_.a3000 >= 2 || busboard_provides_z3()) return 4;  // CSG 390539-11 Super Buster Rev 11
  if (cfg_.a3000 == 1) return 3;                                               // CSG 390539-09 Super Buster Rev 9
  if (cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || busboard_provides_z2()) return 1;  // MOS 5721 Buster
  return 0;
}

void Machine::set_chipset_models(int agnus, int denise, int paula, int gary,
                                 int ramsey, int dmac, int buster) {
  if (agnus >= 0 && agnus <= 11) cfg_.agnus_model = agnus;
  if (denise >= 0 && denise <= 6) cfg_.denise_model = denise;
  if (paula >= 0 && paula <= 4) cfg_.paula_model = paula;
  if (gary >= 0 && gary <= 7) cfg_.gary_model = gary;
  if (ramsey >= 0 && ramsey <= 2) cfg_.ramsey_model = ramsey;
  if (dmac >= 0 && dmac <= 3) cfg_.dmac_model = dmac;
  if (buster >= 0 && buster <= 4) cfg_.buster_model = buster;
  apply_chipset_models();
  disp_dirty_ = true;
}

void Machine::apply_chipset_models() {
  int ag = effective_agnus_model();
  switch (ag) {
    case 1:  // MOS 8361 (NTSC Thin Agnus 512KB)
    case 3:  // MOS 8370 (NTSC Fat Agnus 512KB)
      chipset_.agnus_id_override = 0x10;
      chipset_.ecs = false;
      chipset_.aga = false;
      if (cfg_.agnus_model > 0 && !cfg_.a1200 && !cfg_.cd32 && cfg_.a4000 == 0 && chip_.size() > 512u * 1024u) {
        chip_.resize(512u * 1024u);
      }
      break;
    case 2:  // MOS 8367 (PAL Thin Agnus 512KB)
    case 4:  // MOS 8371 (PAL Fat Agnus 512KB)
      chipset_.agnus_id_override = 0x00;
      chipset_.ecs = false;
      chipset_.aga = false;
      if (cfg_.agnus_model > 0 && !cfg_.a1200 && !cfg_.cd32 && cfg_.a4000 == 0 && chip_.size() > 512u * 1024u) {
        chip_.resize(512u * 1024u);
      }
      break;
    case 5:  // CSG 8372A (318069-02 1MB ECS Fat Agnus)
    case 7:  // CSG 8375 1MB (318069-16/17 1MB ECS Fat Agnus)
      chipset_.agnus_id_override = cfg_.ntsc ? 0x30 : 0x20;
      chipset_.ecs = true;
      if (cfg_.agnus_model > 0 && cfg_.denise_model < 5) chipset_.aga = false;
      if (chip_.size() < 1024u * 1024u) chip_.resize(1024u * 1024u, 0);
      break;
    case 6:  // CSG 8372AB / 8372B (318069-03 2MB ECS Super Agnus)
      chipset_.agnus_id_override = cfg_.ntsc ? 0x31 : 0x21;
      chipset_.ecs = true;
      if (cfg_.agnus_model > 0 && cfg_.denise_model < 5) chipset_.aga = false;
      if (chip_.size() < 2u * 1024u * 1024u) chip_.resize(2u * 1024u * 1024u, 0);
      break;
    case 8:  // CSG 8375 2MB (390544-01/02 2MB ECS Super Agnus)
      // On A500+/A600 in Auto mode (cfg_.agnus_model == 0), preserve VPOSR $20/$30 compatibility;
      // when explicitly selected via the Chipset menu (cfg_.agnus_model == 8), report $21/$31.
      chipset_.agnus_id_override = (cfg_.agnus_model == 0) ? (cfg_.ntsc ? 0x30 : 0x20)
                                                           : (cfg_.ntsc ? 0x31 : 0x21);
      chipset_.ecs = true;
      if (cfg_.agnus_model > 0 && cfg_.denise_model < 5) chipset_.aga = false;
      if (chip_.size() < 2u * 1024u * 1024u) chip_.resize(2u * 1024u * 1024u, 0);
      break;
    case 9:  // CSG 8374 Rev 2 (391010-01 AGA Alice 2MB)
      chipset_.agnus_id_override = cfg_.ntsc ? 0x32 : 0x22;
      chipset_.ecs = true;
      chipset_.aga = true;
      if (chip_.size() < 2u * 1024u * 1024u) chip_.resize(2u * 1024u * 1024u, 0);
      break;
    case 10:  // CSG 8374 Rev 3/4 (391010-02 AGA Alice 2MB)
    case 11:  // Apollo SAGA Alice (Super AGA)
    default:
      chipset_.agnus_id_override = cfg_.ntsc ? 0x33 : 0x23;
      chipset_.ecs = true;
      chipset_.aga = true;
      if (chip_.size() < 2u * 1024u * 1024u) chip_.resize(2u * 1024u * 1024u, 0);
      break;
  }

  int dn = effective_denise_model();
  switch (dn) {
    case 1:  // MOS 8362R5 (Early A1000 OCS Denise, No EHB)
      chipset_.no_ehb = true;
      chipset_.denise_id_override = 0xFFFFu;
      if (cfg_.denise_model > 0 && ag < 9) chipset_.aga = false;
      break;
    case 2:  // MOS 8362R6 / 8362R8 (Standard OCS Denise with EHB)
      chipset_.no_ehb = false;
      chipset_.denise_id_override = 0xFFFFu;
      if (cfg_.denise_model > 0 && ag < 9) chipset_.aga = false;
      break;
    case 3:  // CSG 8373 Rev 1-3 (Early ECS Super Denise, DENISEID = $FFEC)
      chipset_.no_ehb = false;
      chipset_.denise_id_override = 0xFFECu;
      chipset_.ecs = true;
      if (cfg_.denise_model > 0 && ag < 9) chipset_.aga = false;
      break;
    case 4:  // CSG 8373R4 (390433-02 Production ECS Super Denise, DENISEID = $FFFC)
      chipset_.no_ehb = false;
      chipset_.denise_id_override = 0xFFFCu;
      chipset_.ecs = true;
      if (cfg_.denise_model > 0 && ag < 9) chipset_.aga = false;
      break;
    case 5:  // CSG 8375R0 / 4203 (391227-01 AGA Lisa, LISAID = $00F8)
    case 6:  // Apollo SAGA Lisa (Super AGA TrueColor, LISAID = $00F8)
    default:
      chipset_.no_ehb = false;
      chipset_.denise_id_override = 0x00F8u;
      chipset_.ecs = true;
      chipset_.aga = true;
      break;
  }

  chipset_.paula_rev = static_cast<uint8_t>(effective_paula_model());

  int gy = effective_gary_model();
  // When gary_model == 5 is explicitly selected via the Custom Chipset menu (cfg_.gary_model == 5),
  // expose Gayle Rev 14 ($E0 -> 4-bit shift $0E); in automatic mode (cfg_.gary_model == 0) and on
  // Gayle Rev 5 (Walker) / Rev 13 (A600), shift out $D0 (4-bit shift $0D) expected by scsi.device.
  gayle_id_byte_ = (cfg_.gary_model == 5) ? 0xE0u : 0xD0u;

  int rm = effective_ramsey_model();
  uint8_t ramsey_rev = (rm == 1) ? 0x0Du : 0x0Fu;

  int dm = effective_dmac_model();
  uint8_t sdmac_rev = (dm == 3) ? 0x04u : 0x02u;

  int bu = effective_buster_model();
  uint8_t buster_rev = (bu == 2) ? 0x00u : (bu == 3 ? 0x40u : 0x60u);
  a3000_scsi_.set_chip_revisions(ramsey_rev, sdmac_rev, buster_rev);

  // Also ensure Zorro III Fast RAM fallback and model-specific accelerators register in AutoConfig
  const bool has_z3_bus = (cfg_.a3000 != 0 || cfg_.a4000 != 0 || busboard_provides_z3());
  if (!z3_ram_.empty() && has_z3_bus && !ram_exp_.enabled() && !aaa_patch_.large_memory) {
    ram_exp_.set_z3_ram_fallback(static_cast<uint32_t>(z3_32_size()), 2012u, 16u);
  }
  if (!misc_proc_.enabled()) {
    uint16_t acc_mid = 0;
    uint8_t acc_pid = 0;
    if (cfg_.a4000 != 0 && cfg_.a4000_accel > 0) {
      switch (cfg_.a4000_accel) {
        case 1:  acc_mid = 5016u; acc_pid = 4u; break;    // Apollo Vampire 4080
        case 2:  acc_mid = 514u;  acc_pid = 19u; break;   // Commodore A3640
        case 3:  acc_mid = 2203u; acc_pid = 34u; break;   // ACT Apollo 4040
        case 4:  acc_mid = 2203u; acc_pid = 35u; break;   // ACT Apollo 4060
        case 5:  acc_mid = 2017u; acc_pid = 11u; break;   // GVP G-Force 040
        case 6:  acc_mid = 2017u; acc_pid = 22u; break;   // GVP 4060 T-Rex II
        case 7:  acc_mid = 8512u; acc_pid = 11u; break;   // Phase 5 Blizzard 4030
        case 8:  acc_mid = 8512u; acc_pid = 12u; break;   // Phase 5 CyberStorm Mk I
        case 9:  acc_mid = 8512u; acc_pid = 25u; break;   // Phase 5 CyberStorm Mk II
        case 10: acc_mid = 8512u; acc_pid = 100u; break;  // Phase 5 CyberStorm Mk III
        case 11: acc_mid = 8512u; acc_pid = 100u; break;  // Phase 5 CyberStorm PPC
        case 12: acc_mid = 514u;  acc_pid = 18u; break;   // Commodore A3630
        case 13: acc_mid = 2145u; acc_pid = 60u; break;   // Quikpak 060
        case 14: acc_mid = 2200u; acc_pid = 40u; break;   // Hardital PowerChanger 040
        case 15: case 16: case 17: acc_mid = 8512u; acc_pid = 100u; break;  // Phase 5 PowerUp
        case 18: acc_mid = 2146u; acc_pid = 50u; break;   // Sonnet QuadDoubler 50
        case 19: acc_mid = 2203u; acc_pid = 19u; break;   // MacroSystem Warp Engine 4040
        case 20: acc_mid = 2147u; acc_pid = 40u; break;   // RCS X-Calibur
        default: break;
      }
    } else if (cfg_.a3000 != 0 && cfg_.a3000_accel > 0) {
      switch (cfg_.a3000_accel) {
        case 1:  acc_mid = 2017u; acc_pid = 11u; break;   // GVP G-Force 040
        case 2:  acc_mid = 2203u; acc_pid = 34u; break;   // ACT Apollo 3040
        case 3:  acc_mid = 2203u; acc_pid = 35u; break;   // ACT Apollo 3060
        case 4:  acc_mid = 514u;  acc_pid = 19u; break;   // Commodore A3640
        case 5:  acc_mid = 5016u; acc_pid = 3u; break;    // Apollo Viper 68080
        case 6:  acc_mid = 8512u; acc_pid = 11u; break;   // Phase 5 Blizzard 4030
        case 7:  acc_mid = 8512u; acc_pid = 25u; break;   // Phase 5 CyberStorm Mk II
        case 8:  acc_mid = 8512u; acc_pid = 100u; break;  // Phase 5 CyberStorm Mk III
        case 9:  acc_mid = 8512u; acc_pid = 100u; break;  // Phase 5 CyberStorm PPC
        case 10: acc_mid = 2200u; acc_pid = 40u; break;   // Hardital PowerChanger 040
        case 11: acc_mid = 2203u; acc_pid = 19u; break;   // MacroSystem Warp Engine 3040
        case 12: acc_mid = 2048u; acc_pid = 64u; break;   // PP&S Mercury 040
        case 13: acc_mid = 2048u; acc_pid = 65u; break;   // PP&S A3000/040
        default: break;
      }
    } else if (cfg_.a1200 && cfg_.a1200_accel > 0) {
      if (cfg_.a1200_accel == 1) { acc_mid = 5016u; acc_pid = 2u; }       // Vampire 1200 V2
      else if (cfg_.a1200_accel == 2) { acc_mid = 8512u; acc_pid = 110u; } // Phase 5 Blizzard PPC
    } else if (cfg_.a600 && cfg_.a600_accel > 0) {
      if (cfg_.a600_accel == 1) { acc_mid = 2203u; acc_pid = 32u; }       // Apollo A620
      else if (cfg_.a600_accel == 2) { acc_mid = 2203u; acc_pid = 33u; }  // Apollo A630
      else if (cfg_.a600_accel == 3) { acc_mid = 5016u; acc_pid = 6u; }   // Apollo Viper 68080
    }
    if (acc_mid != 0) {
      misc_proc_.set_model_accel_id(acc_mid, acc_pid);
    }
  }
}

std::string Machine::active_agnus_name() const {
  switch (effective_agnus_model()) {
    case 1:  return "MOS 8361 (NTSC Thin Agnus, DIP-48, 512 KB, VPOSR=$10)";
    case 2:  return "MOS 8367 (PAL Thin Agnus, DIP-48, 512 KB, VPOSR=$00)";
    case 3:  return "MOS 8370 (NTSC Fat Agnus, PLCC-84, 512 KB, VPOSR=$10)";
    case 4:  return "MOS 8371 (PAL Fat Agnus, PLCC-84, 512 KB, VPOSR=$00)";
    case 5:  return cfg_.ntsc ? "CSG 8372A (318069-02 ECS Fat Agnus, 1 MB, VPOSR=$30)"
                              : "CSG 8372A (318069-02 ECS Fat Agnus, 1 MB, VPOSR=$20)";
    case 6:  return cfg_.ntsc ? "CSG 8372AB/8372B (318069-03 ECS Super Agnus, 2 MB, VPOSR=$31)"
                              : "CSG 8372AB/8372B (318069-03 ECS Super Agnus, 2 MB, VPOSR=$21)";
    case 7:  return cfg_.ntsc ? "CSG 8375 1MB (318069-17 ECS Fat Agnus, 1 MB, VPOSR=$30)"
                              : "CSG 8375 1MB (318069-16 ECS Fat Agnus, 1 MB, VPOSR=$20)";
    case 8:  return cfg_.ntsc ? "CSG 8375 2MB (390544-02 ECS Super Agnus, 2 MB, VPOSR=$31)"
                              : "CSG 8375 2MB (390544-01 ECS Super Agnus, 2 MB, VPOSR=$21)";
    case 9:  return cfg_.ntsc ? "CSG 8374 Rev 2 (391010-01 AGA Alice, 2 MB, VPOSR=$32)"
                              : "CSG 8374 Rev 2 (391010-01 AGA Alice, 2 MB, VPOSR=$22)";
    case 10: return cfg_.ntsc ? "CSG 8374 Rev 3/4 (391010-02 AGA Alice, 2 MB, VPOSR=$33)"
                              : "CSG 8374 Rev 3/4 (391010-02 AGA Alice, 2 MB, VPOSR=$23)";
    case 11: return cfg_.ntsc ? "Apollo SAGA Alice (Super AGA 68080, 2 MB, VPOSR=$33)"
                              : "Apollo SAGA Alice (Super AGA 68080, 2 MB, VPOSR=$23)";
    default: return "Auto Agnus";
  }
}

std::string Machine::active_denise_name() const {
  switch (effective_denise_model()) {
    case 1: return "MOS 8362R5 (Early A1000 OCS Denise, DIP-48, No EHB, ID=$FFFF)";
    case 2: return "MOS 8362R6/8362R8 (Standard OCS Denise with EHB, DIP-48, ID=$FFFF)";
    case 3: return "CSG 8373 Rev 1-3 (Early ECS Super Denise, ID=$FFEC)";
    case 4: return "CSG 8373R4 (390433-02 Production ECS Super Denise, ID=$FFFC)";
    case 5: return "CSG 8375R0/4203 (391227-01 AGA Lisa 24-Bit HAM8, LISAID=$00F8)";
    case 6: return "Apollo SAGA Lisa (Super AGA TrueColor Chunky/Planar, LISAID=$00F8)";
    default: return "Auto Denise";
  }
}

std::string Machine::active_paula_name() const {
  switch (effective_paula_model()) {
    case 1: return "MOS 8364R4 (DIP-48 Early OCS 4-Ch 8-Bit DMA Audio / FDC / UART)";
    case 2: return "CSG 8364R7 DIP (DIP-48 Revised OCS/ECS 4-Ch 8-Bit DMA Audio / FDC)";
    case 3: return "CSG 8364R7 PLCC (391077-01 PLCC-52 ECS/AGA 4-Ch 8-Bit DMA Audio)";
    case 4: return "Apollo SAGA Paula (ARNE 16-Bit 8/16-Channel Extended DMA Audio)";
    default: return "Auto Paula";
  }
}

std::string Machine::active_support_chips_summary() const {
  std::string s;
  switch (effective_gary_model()) {
    case 1: s += "Bus: A1000 Discrete PAL/TTL"; break;
    case 2: s += "Gary: MOS 5719"; break;
    case 3: s += "Fat Gary: CSG 390540-02"; break;
    case 4: s += "Gayle: CSG 4101 Rev $0D"; break;
    case 5: s += "Gayle: CSG 4101 Rev $0E"; break;
    case 6: s += "Akiko: CSG 391563-01 ($C0CACAFE)"; break;
    case 7:
      s += "Gayle R5: CSG 391424-02 + Toni: Xilinx XC4013 FPGA ($01000000) + Budgie: VLSI 391425-01 + Super I/O: C&T F82C735 ($010023F0) + Video DAC: Bt101KPJ [PROTOTYPE]";
      break;
    default: break;
  }
  switch (effective_ramsey_model()) {
    case 1: s += " | Ramsey: CSG 390541-04 (Rev $0D)"; break;
    case 2: s += " | Ramsey: CSG 390541-07 (Rev $0F)"; break;
    default: break;
  }
  switch (effective_dmac_model()) {
    case 1: s += " | DMAC: CSG 390563-01/02"; break;
    case 2: s += " | Super DMAC: CSG 390537-02 (Rev $02)"; break;
    case 3: s += " | Super DMAC: CSG 390537-04 (Rev $04)"; break;
    default: break;
  }
  switch (effective_buster_model()) {
    case 1: s += " | Buster: MOS 5721 (Zorro II)"; break;
    case 2: s += " | Super Buster: CSG 390539-07 (Rev 7)"; break;
    case 3: s += " | Super Buster: CSG 390539-09 (Rev 9)"; break;
    case 4: s += " | Super Buster: CSG 390539-11 (Rev 11)"; break;
    default: break;
  }
  s += " | CIAs: 2x MOS 8520A";
  return s;
}

std::string Machine::chipset_summary() const {
  std::string out;
  if (is_prototype()) {
    out += "Status:      [PROTOTYPE] 1996 Amiga Technologies GmbH (ESCOM AG) CeBIT '96 Prototype\r\n";
    out += "             CPU Label: " + cpu_label() + "\r\n";
  }
  out += "Agnus/Alice: " + active_agnus_name() + "\r\n" +
         "Denise/Lisa: " + active_denise_name() + "\r\n" +
         "Paula:       " + active_paula_name() + "\r\n" +
         "Support ICs: " + active_support_chips_summary();
  return out;
}

void Machine::build_board_name_table() {
  std::memset(board_name_rom_, 0, sizeof(board_name_rom_));
  showconfig_patched_addr_ = 0;

  struct BoardIdent {
    uint16_t manuf;
    uint8_t prod;
    std::string manuf_name;
    std::string prod_name;
  };
  std::vector<BoardIdent> list;
  auto add = [&](uint16_t mid, uint8_t pid, const std::string& m, const std::string& p) {
    if (mid == 0 || list.size() >= 15) return;
    for (const auto& e : list) {
      if (e.manuf == mid && e.prod == pid) return;
    }
    list.push_back({mid, pid, m, p});
  };

  if (rtg_.enabled() && rtg_.info()) {
    add(rtg_.manuf_id(), rtg_.prod_id(), rtg_.info()->manufacturer, rtg_.info()->name);
  }
  if (net_.enabled() && net_.info()) {
    add(net_.manuf_id(), net_.prod_id(), net_.info()->manufacturer, net_.info()->name);
  }
  if (audio_exp_.enabled() && audio_exp_.info() && audio_exp_.uses_autoconfig()) {
    add(audio_exp_.manuf_id(), audio_exp_.prod_id(), audio_exp_.info()->manufacturer, audio_exp_.info()->name);
  }
  if (scsi_exp_.enabled() && scsi_exp_.info()) {
    add(scsi_exp_.manuf_id(), scsi_exp_.prod_id(), scsi_exp_.info()->manufacturer, scsi_exp_.info()->name);
  }
  if (ram_exp_.enabled() && ram_exp_.info()) {
    add(ram_exp_.manuf_id(), ram_exp_.prod_id(), ram_exp_.info()->manufacturer, ram_exp_.info()->name);
  } else if (ram_exp_.mem_type() == RamCard::kMemFastZ3 && ram_exp_.size_kb() > 0) {
    add(ram_exp_.manuf_id(), ram_exp_.prod_id(), "DKB / Commodore", "Zorro III 32-Bit Fast RAM");
  }
  if (misc_proc_.enabled() && misc_proc_.info()) {
    add(misc_proc_.manuf_id(), misc_proc_.prod_id(), misc_proc_.info()->manufacturer, misc_proc_.info()->name);
  } else if (misc_proc_.manuf_id() != 0) {
    add(misc_proc_.manuf_id(), misc_proc_.prod_id(), "Amiga Accelerator", cpu_label());
  }
  if (usb_io_.enabled() && usb_io_.info() && usb_io_.info()->manuf_id != 0) {
    add(usb_io_.info()->manuf_id, usb_io_.info()->prod_id, usb_io_.info()->manufacturer, usb_io_.info()->name);
  }
  if (bridge_.enabled() && bridge_.info() && bridge_.info()->manuf_id != 0) {
    add(bridge_.info()->manuf_id, bridge_.info()->prod_id, bridge_.info()->manufacturer, bridge_.info()->name);
  }
  if (misc_exp_.enabled() && misc_exp_.info() && misc_exp_.info()->manuf_id != 0) {
    add(misc_exp_.info()->manuf_id, misc_exp_.info()->prod_id, misc_exp_.info()->manufacturer, misc_exp_.info()->name);
  }
  if (sys_board_.enabled() && sys_board_.info() && sys_board_.info()->manuf_id != 0) {
    add(sys_board_.info()->manuf_id, sys_board_.info()->prod_id, sys_board_.info()->manufacturer, sys_board_.info()->name);
  }
  if (pci_bus_.enabled() && pci_bus_.info() && pci_bus_.info()->manuf_id != 0) {
    add(pci_bus_.info()->manuf_id, pci_bus_.info()->prod_id, pci_bus_.info()->manufacturer, pci_bus_.info()->name);
  }
  if (z2_ram_.enabled()) {
    if (ram_exp_.enabled() && ram_exp_.info()) {
      add(z2_ram_.manuf_id(), z2_ram_.prod_id(), ram_exp_.info()->manufacturer, ram_exp_.info()->name);
    } else if (misc_proc_.enabled() && misc_proc_.info()) {
      add(z2_ram_.manuf_id(), z2_ram_.prod_id(), misc_proc_.info()->manufacturer,
          std::string(misc_proc_.info()->name) + " RAM");
    } else if (scsi_exp_.enabled() && scsi_exp_.info()) {
      add(z2_ram_.manuf_id(), z2_ram_.prod_id(), scsi_exp_.info()->manufacturer,
          std::string(scsi_exp_.info()->name) + " RAM");
    } else if (z2_ram_.manuf_id() == 3855u) {
      add(3855u, 1u, "MicroniK", "A1200 Z-3i (6860) Busboard Fast RAM");
    } else if (z2_ram_.manuf_id() == 0x07E1u) {
      add(0x07E1u, z2_ram_.prod_id(), "Micron", "Zorro II Fast RAM");
    } else if (z2_ram_.manuf_id() == 0x0800u) {
      add(0x0800u, z2_ram_.prod_id(), "PP&S", "EXP-8000+ Fast RAM");
    }
  }
  if (gvp_.enabled() && !cdtv_dmac()) {
    add(2017u, 11u, "GVP", (cfg_.side == 1) ? "A530 Turbo 68EC030 + Fast SCSI-2" : "Impact Series II Fast SCSI-2");
    if (gvp_.ram_mb() > 0) {
      add(2017u, 10u, "GVP", "Impact Series II AutoConfig Fast RAM");
    }
  }

  // Layout of board_name_rom_ at $00DE0800..$00DE0FFF:
  // Header at +0: uint16_t count
  // Followed by up to 15 slots at $00DE0880 + slot * 128:
  //   +0..+3:   uint16_t manuf_id (BE), uint8_t prod_id, uint8_t flags
  //   +4..+63:  C-string Manufacturer Name (with leading space for ShowConfig VPrintf)
  //   +64..+127: C-string Product Name
  board_name_rom_[0] = 0;
  board_name_rom_[1] = static_cast<uint8_t>(list.size());
  for (size_t i = 0; i < list.size(); ++i) {
    size_t base = 0x80u + i * 0x80u;
    board_name_rom_[base + 0] = static_cast<uint8_t>((list[i].manuf >> 8) & 0xFFu);
    board_name_rom_[base + 1] = static_cast<uint8_t>(list[i].manuf & 0xFFu);
    board_name_rom_[base + 2] = list[i].prod;
    board_name_rom_[base + 3] = 0;
    std::string mstr = " " + list[i].manuf_name;
    size_t mlen = std::min<size_t>(mstr.size(), 58u);
    std::memcpy(board_name_rom_ + base + 4, mstr.data(), mlen);
    board_name_rom_[base + 4 + mlen] = '\0';
    size_t plen = std::min<size_t>(list[i].prod_name.size(), 62u);
    std::memcpy(board_name_rom_ + base + 64, list[i].prod_name.data(), plen);
    board_name_rom_[base + 64 + plen] = '\0';
  }
}

void Machine::maybe_populate_showconfig_table(uint32_t addr) {
  // Check if addr points to AmigaOS ShowConfig's 20-entry board identification table in RAM:
  // Entry 0: 02 01 01 00 (513 / 1 CBM Bridgeboard)
  // Entry 1: 08 17 01 00 (2071 / 1)
  // Entry 2: 08 17 02 00 (2071 / 2)
  auto peek8 = [&](uint32_t a) -> uint8_t {
    if (!local_.empty() && a >= 0x08000000u && a - 0x08000000u < local_.size())
      return local_[a - 0x08000000u];
    if (!walker_ram_.empty() && a >= walker_ram_base_ && a - walker_ram_base_ < walker_ram_.size())
      return walker_ram_[a - walker_ram_base_];
    if (!a3000_ram_.empty() && a < 0x08000000u && a >= 0x08000000u - a3000_ram_.size())
      return a3000_ram_[a - (0x08000000u - static_cast<uint32_t>(a3000_ram_.size()))];
    if (const uint8_t* p = z3_ptr(a, 1)) return *p;
    uint32_t a24 = a & 0x00FFFFFFu;
    if (a24 < chip_.size()) return chip_[a24];
    if (z2_ram_.enabled()) {
      uint8_t v = 0;
      if (z2_ram_.mem_read8(a24, v)) return v;
    }
    if (gvp_.enabled()) {
      uint8_t v = 0;
      if (gvp_.fast_ram_read8(a24, v)) return v;
    }
    if (!slow_.empty() && a24 >= 0xC00000u && a24 - 0xC00000u < slow_.size())
      return slow_[a24 - 0xC00000u];
    return 0xFFu;
  };
  if (peek8(addr + 0) != 0x02u || peek8(addr + 1) != 0x01u ||
      peek8(addr + 2) != 0x01u || peek8(addr + 3) != 0x00u ||
      peek8(addr + 12) != 0x08u || peek8(addr + 13) != 0x17u) {
    return;
  }
  showconfig_patched_addr_ = addr;
  uint8_t count = board_name_rom_[1];
  if (count == 0) return;

  auto poke8 = [&](uint32_t a, uint8_t val) {
    if (!local_.empty() && a >= 0x08000000u && a - 0x08000000u < local_.size()) {
      local_[a - 0x08000000u] = val;
      return;
    }
    if (!walker_ram_.empty() && a >= walker_ram_base_ && a - walker_ram_base_ < walker_ram_.size()) {
      walker_ram_[a - walker_ram_base_] = val;
      return;
    }
    if (!a3000_ram_.empty() && a < 0x08000000u && a >= 0x08000000u - a3000_ram_.size()) {
      a3000_ram_[a - (0x08000000u - static_cast<uint32_t>(a3000_ram_.size()))] = val;
      return;
    }
    if (uint8_t* p = z3_ptr(a, 1)) {
      *p = val;
      return;
    }
    uint32_t a24 = a & 0x00FFFFFFu;
    if (a24 < chip_.size()) { chip_[a24] = val; return; }
    if (z2_ram_.enabled() && z2_ram_.mem_write8(a24, val)) return;
    if (gvp_.enabled() && gvp_.fast_ram_write8(a24, val)) return;
    if (!slow_.empty() && a24 >= 0xC00000u && a24 - 0xC00000u < slow_.size()) {
      slow_[a24 - 0xC00000u] = val;
    }
  };
  auto poke32 = [&](uint32_t a, uint32_t w) {
    poke8(a + 0, static_cast<uint8_t>((w >> 24) & 0xFFu));
    poke8(a + 1, static_cast<uint8_t>((w >> 16) & 0xFFu));
    poke8(a + 2, static_cast<uint8_t>((w >> 8) & 0xFFu));
    poke8(a + 3, static_cast<uint8_t>(w & 0xFFu));
  };

  // Populate ShowConfig's 20-entry table starting from slot 19 downward (skipping any entry
  // that already matches an active board).
  int dst_slot = 19;
  for (uint8_t i = 0; i < count && dst_slot >= 1; ++i) {
    size_t rom_off = 0x80u + static_cast<size_t>(i) * 0x80u;
    uint16_t mid = static_cast<uint16_t>((static_cast<uint16_t>(board_name_rom_[rom_off]) << 8) |
                                         board_name_rom_[rom_off + 1]);
    uint8_t pid = board_name_rom_[rom_off + 2];
    bool already = false;
    for (int s = 0; s < 20; ++s) {
      uint32_t ea = addr + static_cast<uint32_t>(s) * 12u;
      uint16_t em = static_cast<uint16_t>((static_cast<uint16_t>(peek8(ea)) << 8) | peek8(ea + 1));
      uint8_t ep = peek8(ea + 2);
      if (em == mid && ep == pid) {
        already = true;
        break;
      }
    }
    if (already) continue;
    uint32_t ea = addr + static_cast<uint32_t>(dst_slot) * 12u;
    poke8(ea + 0, static_cast<uint8_t>((mid >> 8) & 0xFFu));
    poke8(ea + 1, static_cast<uint8_t>(mid & 0xFFu));
    poke8(ea + 2, pid);
    poke8(ea + 3, 0);
    poke32(ea + 4, 0x00DE0800u + static_cast<uint32_t>(rom_off + 4));
    poke32(ea + 8, 0x00DE0800u + static_cast<uint32_t>(rom_off + 64));
    --dst_slot;
  }
}

std::string Machine::autoconfig_boards_summary() const {
  std::string out;
  int idx = 1;
  auto fmt_hex = [](uint32_t v, int digits) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "$%0*X", digits, v);
    return std::string(buf);
  };
  auto append_board = [&](const std::string& bus_type, uint16_t mid, uint8_t pid,
                          const std::string& manuf, const std::string& prod,
                          bool cfgd, uint32_t base, const std::string& size_str) {
    out += "Board " + std::to_string(idx++) + " [" + bus_type + "]: " + manuf + " - " + prod +
           " (Manuf " + std::to_string(mid) + "/" + fmt_hex(mid, 4) +
           ", Prod " + std::to_string(pid) + "/" + fmt_hex(pid, 2) + ") -> ";
    if (cfgd && base != 0) {
      out += "Configured @ " + fmt_hex(base, (base >= 0x01000000u) ? 8 : 6) + " (" + size_str + ")\r\n";
    } else if (cfgd) {
      out += "Configured (" + size_str + ")\r\n";
    } else {
      out += "Ready at AutoConfig (" + size_str + ")\r\n";
    }
  };

  if (z2_ram_.enabled()) {
    std::string m = "Commodore", p = "Zorro II AutoConfig Fast RAM";
    if (ram_exp_.enabled() && ram_exp_.info()) {
      m = ram_exp_.info()->manufacturer; p = ram_exp_.info()->name;
    } else if (z2_ram_.manuf_id() == 3855u) {
      m = "MicroniK"; p = "A1200 Z-3i (6860) Busboard Fast RAM";
    }
    append_board("Zorro II RAM", z2_ram_.manuf_id(), z2_ram_.prod_id(), m, p,
                 z2_ram_.configured(), 0x00200000u, std::to_string(z2_ram_.size_kb()) + " KB");
  }
  if (ram_exp_.mem_type() == RamCard::kMemFastZ3 && ram_exp_.size_kb() > 0) {
    std::string m = (ram_exp_.info()) ? ram_exp_.info()->manufacturer : "DKB / Commodore";
    std::string p = (ram_exp_.info()) ? ram_exp_.info()->name : "Zorro III 32-Bit Fast RAM";
    append_board("Zorro III RAM", ram_exp_.manuf_id(), ram_exp_.prod_id(), m, p,
                 ram_exp_.configured(), ram_exp_.base_addr(), std::to_string(ram_exp_.size_kb() / 1024u) + " MB");
  }
  if (rtg_.enabled() && rtg_.info()) {
    append_board(rtg_.is_z3_mode() ? "Zorro III RTG" : "Zorro II RTG",
                 rtg_.manuf_id(), rtg_.prod_id(), rtg_.info()->manufacturer, rtg_.info()->name,
                 rtg_.configured(), rtg_.base_addr(), std::to_string(rtg_.vram_mb()) + " MB VRAM");
  }
  if (net_.enabled() && net_.info() && net_.info()->bus_class != 5) {
    append_board(net_.is_z3_mode() ? "Zorro III Net" : "Zorro II Net",
                 net_.manuf_id(), net_.prod_id(), net_.info()->manufacturer, net_.info()->name,
                 net_.configured(), net_.base_addr(), "64 KB I/O");
  }
  if (audio_exp_.enabled() && audio_exp_.info() && audio_exp_.uses_autoconfig()) {
    append_board((audio_exp_.bus_type() == AudioCard::kBusZorro3) ? "Zorro III Audio" : "Zorro II Audio",
                 audio_exp_.manuf_id(), audio_exp_.prod_id(), audio_exp_.info()->manufacturer, audio_exp_.info()->name,
                 audio_exp_.configured(), audio_exp_.base_addr(), "64 KB I/O");
  }
  if (scsi_exp_.enabled() && scsi_exp_.info()) {
    append_board(scsi_exp_.is_z3_mode() ? "Zorro III Storage" : "Zorro II Storage",
                 scsi_exp_.manuf_id(), scsi_exp_.prod_id(), scsi_exp_.info()->manufacturer, scsi_exp_.info()->name,
                 scsi_exp_.configured(), scsi_exp_.base_addr(), "64 KB I/O + Boot ROM");
  }
  if (misc_proc_.enabled() && misc_proc_.info()) {
    append_board("CPU Accelerator", misc_proc_.manuf_id(), misc_proc_.prod_id(),
                 misc_proc_.info()->manufacturer, misc_proc_.info()->name,
                 misc_proc_.configured(), misc_proc_.base_addr(),
                 std::to_string(misc_proc_.mhz()) + " MHz / " + std::to_string(misc_proc_.ram_mb()) + " MB");
  } else if (misc_proc_.manuf_id() != 0) {
    append_board("CPU Accelerator", misc_proc_.manuf_id(), misc_proc_.prod_id(),
                 "Amiga Accelerator", cpu_label(),
                 misc_proc_.configured(), misc_proc_.base_addr(), std::to_string(cpu_local_kb() / 1024) + " MB");
  }
  if (usb_io_.enabled() && usb_io_.info() && usb_io_.info()->manuf_id != 0) {
    append_board("Zorro II USB/IO", usb_io_.info()->manuf_id, usb_io_.info()->prod_id,
                 usb_io_.info()->manufacturer, usb_io_.info()->name,
                 usb_io_.configured(), usb_io_.base_addr(), "64 KB I/O");
  }
  if (bridge_.enabled() && bridge_.info() && bridge_.info()->manuf_id != 0) {
    append_board("Zorro II Bridge", bridge_.info()->manuf_id, bridge_.info()->prod_id,
                 bridge_.info()->manufacturer, bridge_.info()->name,
                 bridge_.configured(), bridge_.base_addr(), "128 KB Janus");
  }
  if (misc_exp_.enabled() && misc_exp_.info() && misc_exp_.info()->manuf_id != 0) {
    append_board("Zorro II Misc", misc_exp_.info()->manuf_id, misc_exp_.info()->prod_id,
                 misc_exp_.info()->manufacturer, misc_exp_.info()->name,
                 misc_exp_.configured(), misc_exp_.base_addr(), "64 KB I/O");
  }
  if (sys_board_.enabled() && sys_board_.info() && sys_board_.info()->manuf_id != 0) {
    append_board("Zorro II System", sys_board_.info()->manuf_id, sys_board_.info()->prod_id,
                 sys_board_.info()->manufacturer, sys_board_.info()->name,
                 sys_board_.configured(), sys_board_.base_addr(), "64 KB I/O");
  }
  if (pci_bus_.enabled() && pci_bus_.info()) {
    append_board(pci_bus_.is_z3_mode() ? "Zorro III PCI Bridge" : "Zorro II Busboard",
                 pci_bus_.manuf_id(), pci_bus_.prod_id(),
                 pci_bus_.info()->manufacturer, pci_bus_.info()->name,
                 pci_bus_.configured(), pci_bus_.base_addr(),
                 pci_bus_.is_z3_mode() ? "16 MB PCI Aperture" : "64 KB PCI Config");
  }
  if (a2090_.enabled()) {
    append_board(a2090_.is_a4091() ? "Zorro III SCSI" : "Zorro II SCSI",
                 a2090_.manuf_id(), a2090_.prod_id(), "Commodore",
                 a2090_.is_a4091() ? "A4091 Fast SCSI-2" : (a2090_.is_a2091() ? "A2091 DMA SCSI" : "A2090/A2090A SCSI"),
                 a2090_.configured(), a2090_.base_addr(), a2090_.is_a4091() ? "16 MB" : "64 KB");
  }
  if (a2630_.enabled()) {
    append_board("Zorro II Accel", 514u, 81u, "Commodore", "A2630 68030 + 4 MB Fast RAM",
                 true, 0x00200000u, "4 MB");
  }
  if (a2232_.enabled()) {
    append_board("Zorro II Serial", 514u, 70u, "Commodore", "A2232 7-Port Serial",
                 a2232_.configured(), 0x00E90000u, "64 KB");
  }
  if (tiga_.enabled()) {
    append_board("Zorro II Graphics", 1030u, 0u, "Commodore / U.Lowell", "A2410 TIGA TMS34010",
                 tiga_.configured(), 0x00E90000u, "64 KB");
  }
  if (gvp_.enabled()) {
    if (cdtv_dmac()) {
      append_board("Zorro II DMAC", 514u, 3u, "Commodore", cfg_.cdtv ? "CDTV DMAC Controller" : "A570 CD-ROM DMAC",
                   gvp_.scsi_configured(), 0x00E90000u, "64 KB");
    } else {
      append_board("Zorro II SCSI", 2017u, 11u, "Great Valley Products",
                   (cfg_.side == 1) ? "A530 Turbo 68EC030 SCSI" : "GVP Impact Series II SCSI",
                   gvp_.scsi_configured(), 0x00E90000u, "64 KB");
      if (gvp_.ram_mb() > 0) {
        append_board("Zorro II RAM", 2017u, 10u, "Great Valley Products", "GVP Impact Series II Fast RAM",
                     gvp_.ram_configured(), 0x00200000u, std::to_string(gvp_.ram_mb()) + " MB");
      }
    }
  }
  if (out.empty()) {
    out = "No AutoConfig expansion boards currently attached.";
  }
  return out;
}

uint32_t Machine::agnus_dma_mask() const {
  int ag = effective_agnus_model();
  if (ag <= 4) return 0x07FFFEu;               // 19-bit (512 KB) OCS Thin/Fat Agnus (8361/8367/8370/8371)
  if (ag == 5 || ag == 7) return 0x0FFFFEu;    // 20-bit (1 MB) ECS Fat Agnus (8372A / 8375 1MB)
  if (cfg_.aaa) return 0xFFFFFEu;              // 24-bit AAA Andrea Chip RAM window (up to 16 MB)
  return 0x1FFFFEu;                            // 21-bit (2 MB) ECS Super Agnus (8372B/8375 2MB) & AGA Alice (8374)
}

bool Machine::is_chip_dma_accessible(uint32_t addr) const {
  if (saga_active() && !local_.empty() && addr >= 0x08000000u && addr - 0x08000000u < local_.size()) {
    return true;
  }
  return addr < chip_.size() && addr <= (agnus_dma_mask() | 1u);
}

bool Machine::is_zorro2_dma_accessible(uint32_t addr) const {
  // 24-bit Zorro II DMA masters (A2091, GVP Series II, A590) can DMA to 24-bit Chip RAM ($000000..$1FFFFF)
  // and Zorro II Fast RAM ($200000..$9FFFFF), but NOT to Slow RAM ($C00000..$D7FFFF) or 32-bit addresses >= $01000000.
  if (addr >= 0x01000000u) return false;
  if (addr < chip_.size()) return true;
  if (addr >= 0x00200000u && addr < 0x00A00000u && (z2_ram_.enabled() || gvp_.ram_mb() > 0 || a2630_.enabled())) {
    return true;
  }
  return false;
}

bool Machine::is_dma32_accessible(uint32_t addr) {
  // 32-bit DMA masters (Super DMAC, A4091 NCR 53C710, CyberSCSI, Blizzard PPC SCSI, Warp Engine SCSI)
  if (is_zorro2_dma_accessible(addr)) return true;
  if (!walker_ram_.empty() && addr >= walker_ram_base_ && addr - walker_ram_base_ < walker_ram_.size()) return true;
  if (!a3000_ram_.empty() && addr < 0x08000000u && addr >= 0x08000000u - a3000_ram_.size()) return true;
  if (!local_.empty() && addr >= 0x08000000u && addr - 0x08000000u < local_.size()) return true;
  if (!z3_ram_.empty()) {
    // Super Buster Rev 7 (effective_buster_model() == 2) cannot perform Zorro III DMA; Rev 9 & Rev 11 can.
    if (effective_buster_model() == 2) return false;
    if (z3_ptr(addr, 1)) return true;
  }
  return false;
}

uint8_t* Machine::ram_span(uint32_t addr, size_t n) {
  const auto in = [&](uint8_t* p, uint32_t base, size_t size) -> uint8_t* {
    return addr >= base && addr - base <= size && n <= size - (addr - base) ? p + (addr - base) : nullptr;
  };
  if (addr < 0x200000u) return in(chip_.data(), 0, std::min<size_t>(chip_.size(), 0x200000u));
  if (addr < 0x01000000u) return nullptr;
  if (!local_.empty()) {
    if (uint8_t* p = in(local_.data(), 0x08000000u, local_.size())) return p;
  }
  if (!a3000_ram_.empty()) {
    if (uint8_t* p = in(a3000_ram_.data(), 0x08000000u - static_cast<uint32_t>(a3000_ram_.size()), a3000_ram_.size()))
      return p;
  }
  if (uint8_t* p = high_chip_ptr(addr, n)) return p;
  return z3_ptr(addr, n);
}

// Memory that is not in one piece here, or on a card with a window of its own: as the CPU sees it.
bool Machine::ram_copy(uint32_t addr, uint8_t* data, size_t n, bool to_amiga) {
  if (cpu_24bit_bus()) addr &= 0x00FFFFFFu;
  const uint64_t end = uint64_t{addr} + n;
  const auto in = [&](uint32_t from, uint64_t to) { return addr >= from && end <= to; };
  if (!in(0, 0x00A00000u) && !in(0x00C00000u, 0x00D80000u) && !in(0x01000000u, 1ull << 32)) return false;  // no registers
  const bool was = in_cpu_step_;
  in_cpu_step_ = false;  // takes no time on the Amiga's bus
  for (size_t i = 0; i < n; ++i) {
    if (to_amiga) write8(addr + static_cast<uint32_t>(i), data[i]);
    else data[i] = read8(addr + static_cast<uint32_t>(i));
  }
  in_cpu_step_ = was;
  return true;
}

// Does the transfer that an IOStdReq asks for: see guest/aaamodes/scsi64.c.
void Machine::scsi_disk_transfer(int unit, uint32_t io) {
  const auto get = [&](uint32_t a) {
    return (uint32_t{read8(a)} << 24) | (uint32_t{read8(a + 1)} << 16) | (uint32_t{read8(a + 2)} << 8) | read8(a + 3);
  };
  const uint16_t cmd = static_cast<uint16_t>((read8(io + 28) << 8) | read8(io + 29));
  const bool wide = cmd >= 24;  // TD64 and NSD: the upper half of the offset is in io_Actual
  const uint64_t off = (wide ? uint64_t{get(io + 32)} << 32 : 0) | get(io + 44);
  const bool write = cmd == 3 || cmd == 11 || cmd == 25 || cmd == 27 || cmd == 0xC001 || cmd == 0xC003;
  const bool seek = cmd == 10 || cmd == 26 || cmd == 0xC002;
  const uint32_t length = seek ? 0 : get(io + 36);
  const uint32_t data = get(io + 40);
  int8_t error = 0;
  uint32_t done = 0;
  if ((length & 511u) != 0) error = -4;  // IOERR_BADLENGTH
  if (uint8_t* ram = ram_span(data, length); ram && length != 0 && error == 0) {
    error = gvp_.transfer_target(unit, off, ram, length, write);
    if (error == 0) done = length;
  } else {
    // Seeks, and memory elsewhere, such as a graphics card's.
    std::vector<uint8_t> piece(std::min<uint32_t>(length, 65536));
    do {
      const uint32_t n = std::min<uint32_t>(length - done, 65536);
      if (error == 0 && write) {
        for (uint32_t i = 0; i < n; ++i) piece[i] = read8(data + done + i);
      }
      if (error == 0) error = gvp_.transfer_target(unit, off + done, piece.data(), n, write);
      if (error != 0) break;
      if (!write) {
        for (uint32_t i = 0; i < n; ++i) write8(data + done + i, piece[i]);
      }
      done += n;
    } while (done < length);
  }
  for (uint32_t i = 0; i < 4; ++i) write8(io + 32 + i, static_cast<uint8_t>(done >> (24 - 8 * i)));
  write8(io + 31, static_cast<uint8_t>(error));
}

Machine::MemoryRegionProps Machine::memory_region_props(uint32_t addr) const {
  const double cck_mhz = cfg_.ntsc ? 7.15909 : 7.09379;
  const double cpu_clk_mhz = (fast_div_ > 2) ? (cck_mhz * fast_div_ / 2.0) : cck_mhz;
  MemoryRegionProps p{};

  if (addr < 0x00200000u && !chip_.empty()) {
    p.name = "Chip RAM";
    p.base_addr = 0x00000000u;
    p.size_kb = static_cast<uint32_t>(chip_.size() / 1024u);
    p.bus_width_bits = chipset_.aga ? 32 : 16;
    p.bus_clock_mhz = cck_mhz;
    p.agnus_chip_dma = true;
    p.zorro2_24bit_dma = true;
    p.dma_32bit = true;
    p.agnus_contention = true;
    p.data_cacheable = false;  // /CIIN asserted by Gary/Fat Gary/Gayle/Alice for Chip RAM
    p.burst_capable = chipset_.aga;
    p.exec_attributes = kMemfPublic | kMemfChip | kMemf24BitDma | (chipset_.aga ? kMemfLocal : 0u);
    p.exec_priority = -10;
    return p;
  }

  if (!slow_.empty() && ((addr >= 0x00C00000u && addr < 0x00D80000u) ||
                         (slow_.size() > 0x180000u && addr >= 0x00A00000u && addr < 0x00B80000u))) {
    p.name = "Slow RAM (Trapdoor / Ranger)";
    p.base_addr = 0x00C00000u;
    p.size_kb = static_cast<uint32_t>(slow_.size() / 1024u);
    p.bus_width_bits = 16;
    p.bus_clock_mhz = cck_mhz;
    p.agnus_chip_dma = false;     // Cannot be accessed by Agnus/Alice Custom Chip DMA
    p.zorro2_24bit_dma = false;   // Gary does not generate Zorro II DMA cycles for $C00000 Ranger RAM
    p.dma_32bit = false;
    p.agnus_contention = true;    // Multiplexed through Agnus at 7.09 MHz and stalls on Agnus DMA
    p.data_cacheable = false;
    p.burst_capable = false;
    p.exec_attributes = kMemfPublic | kMemfFast;
    p.exec_priority = 0;
    return p;
  }

  if (addr >= 0x00200000u && addr < 0x00A00000u && (z2_ram_.enabled() || gvp_.ram_mb() > 0 || a2630_.enabled())) {
    const bool z1_mode = ram_exp_.enabled() && ram_exp_.bus_speed() == RamCard::kSpeedZorro1;
    const bool local_z2 = ram_exp_.enabled() && ram_exp_.bus_speed() == RamCard::kSpeedCpuLocal;
    p.name = z1_mode ? "Zorro I Fast RAM" : "Zorro II Fast RAM";
    p.base_addr = 0x00200000u;
    p.size_kb = static_cast<uint32_t>(fast_kb());
    p.bus_width_bits = local_z2 ? 32 : 16;
    p.bus_clock_mhz = local_z2 ? cpu_clk_mhz : cck_mhz;
    p.agnus_chip_dma = false;
    p.zorro2_24bit_dma = true;
    p.dma_32bit = true;
    p.agnus_contention = z1_mode;
    p.data_cacheable = true;
    p.burst_capable = false;
    p.exec_attributes = kMemfPublic | kMemfFast | kMemf24BitDma;
    p.exec_priority = 0;
    return p;
  }

  if (!walker_ram_.empty() && addr >= walker_ram_base_ && addr - walker_ram_base_ < walker_ram_.size()) {
    p.name = "Motherboard 32-Bit Dual-SIMM Fast RAM (Toni XC4013 FPGA)";
    p.base_addr = walker_ram_base_;
    p.size_kb = static_cast<uint32_t>(walker_ram_.size() / 1024u);
    p.bus_width_bits = 32;
    p.bus_clock_mhz = static_cast<double>(cfg_.walker_cpu_mhz);
    p.agnus_chip_dma = false;
    p.zorro2_24bit_dma = false;
    p.dma_32bit = true;
    p.agnus_contention = false;
    p.data_cacheable = true;
    p.burst_capable = (toni_dramctrl_ & 0x10u) != 0;
    p.exec_attributes = kMemfPublic | kMemfFast | kMemfLocal;
    p.exec_priority = 40;  // expansion.library 43.2 adds Toni 32-bit SIMM RAM at priority 40 ($28)
    return p;
  }

  if (!a3000_ram_.empty() && addr < 0x08000000u && addr >= 0x08000000u - a3000_ram_.size()) {
    const uint8_t rctrl = a3000_scsi_.ramsey_ctrl();
    p.name = "Motherboard 32-Bit CPU Fast RAM (Ramsey)";
    p.base_addr = 0x08000000u - static_cast<uint32_t>(a3000_ram_.size());
    p.size_kb = static_cast<uint32_t>(a3000_ram_.size() / 1024u);
    p.bus_width_bits = 32;
    p.bus_clock_mhz = (cfg_.a3000 != 0) ? static_cast<double>(cfg_.a3000_mhz) : 25.0;
    p.agnus_chip_dma = false;
    p.zorro2_24bit_dma = false;
    p.dma_32bit = true;
    p.agnus_contention = false;
    p.data_cacheable = true;
    p.burst_capable = (rctrl & 0x03u) != 0;  // Ramsey Page Mode (bit 0) / Burst Mode (bit 1)
    p.exec_attributes = kMemfPublic | kMemfFast | kMemfLocal;
    p.exec_priority = 10;
    return p;
  }

  if (!local_.empty() && addr >= 0x08000000u && addr - 0x08000000u < local_.size()) {
    const bool is_64bit = (cfg_.a4000 != 0 && (cfg_.a4000_accel == 1 || cfg_.a4000_accel == 6 ||
                                               cfg_.a4000_accel == 10 || cfg_.a4000_accel == 11 ||
                                               cfg_.a4000_accel == 20)) ||
                          (cfg_.a3000 != 0 && (cfg_.a3000_accel == 5 || cfg_.a3000_accel == 8 ||
                                               cfg_.a3000_accel == 9)) ||
                          saga_active();
    p.name = is_64bit ? "Accelerator Local 64-Bit Burst CPU Fast RAM"
                      : "Accelerator Local 32-Bit CPU Fast RAM";
    p.base_addr = 0x08000000u;
    p.size_kb = static_cast<uint32_t>(local_.size() / 1024u);
    p.bus_width_bits = is_64bit ? 64 : 32;
    p.bus_clock_mhz = cpu_clk_mhz;
    p.agnus_chip_dma = saga_active();
    p.zorro2_24bit_dma = false;
    p.dma_32bit = true;
    p.agnus_contention = false;
    p.data_cacheable = true;
    p.burst_capable = true;
    p.exec_attributes = kMemfPublic | kMemfFast | kMemfLocal;
    p.exec_priority = 20;
    return p;
  }

  if (const_cast<Machine*>(this)->z3_ptr(addr, 1) != nullptr) {
    p.name = cfg_.aaa ? "AAA Fast RAM (Zorro III)" : "Zorro III 32-Bit Fast RAM";
    p.base_addr = (ram_exp_.base_addr() >= 0x10000000u) ? ram_exp_.base_addr() : 0x40000000u;
    p.size_kb = static_cast<uint32_t>(z3_ram_.size() / 1024u);
    p.bus_width_bits = cfg_.cpu64 ? 64 : 32;
    p.bus_clock_mhz = 25.0;  // Super Buster Zorro III 32-bit multiplexed bus cycle rate
    p.agnus_chip_dma = false;
    p.zorro2_24bit_dma = false;
    p.dma_32bit = (effective_buster_model() != 2);  // Super Buster Rev 9/11 supports Z3 DMA; Rev 7 does not
    p.agnus_contention = false;
    p.data_cacheable = true;
    p.burst_capable = true;
    p.exec_attributes = kMemfPublic | kMemfFast;
    p.exec_priority = 10;
    return p;
  }

  p.name = "Unmapped / I/O / ROM";
  p.base_addr = addr;
  return p;
}

std::vector<Machine::MemoryRegionProps> Machine::active_memory_regions() const {
  std::vector<MemoryRegionProps> out;
  if (!chip_.empty()) out.push_back(memory_region_props(0x00000000u));
  if (!slow_.empty()) out.push_back(memory_region_props(0x00C00000u));
  if (fast_kb() > 0) out.push_back(memory_region_props(0x00200000u));
  if (!walker_ram_.empty()) out.push_back(memory_region_props(walker_ram_base_));
  if (!a3000_ram_.empty()) out.push_back(memory_region_props(0x08000000u - static_cast<uint32_t>(a3000_ram_.size())));
  if (!local_.empty()) out.push_back(memory_region_props(0x08000000u));
  if (!z3_ram_.empty()) {
    uint32_t zb = (ram_exp_.base_addr() >= 0x10000000u) ? ram_exp_.base_addr() : 0x10000000u;
    out.push_back(memory_region_props(zb));
  }
  return out;
}

std::string Machine::memory_architecture_summary() const {
  std::string s;
  auto fmt_hex = [](uint32_t v, int digits) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "$%0*X", digits, v);
    return std::string(buf);
  };
  for (const auto& r : active_memory_regions()) {
    char clk_buf[32];
    std::snprintf(clk_buf, sizeof(clk_buf), "%.2f MHz", r.bus_clock_mhz);
    s += "- " + r.name + ": " + std::to_string(r.size_kb) + " KB @ " +
         fmt_hex(r.base_addr, (r.base_addr >= 0x01000000u) ? 8 : 6) + " [" +
         std::to_string(r.bus_width_bits) + "-bit, " + clk_buf +
         ", ChipDMA=" + (r.agnus_chip_dma ? "Yes" : "No") +
         ", Z2-24BitDMA=" + (r.zorro2_24bit_dma ? "Yes" : "No") +
         ", 32BitDMA=" + (r.dma_32bit ? "Yes" : "No") +
         ", AgnusContention=" + (r.agnus_contention ? "Yes" : "No") +
         ", Cache=" + (r.data_cacheable ? (r.burst_capable ? "Burst" : "Yes") : "Inhibited(/CIIN)") +
         ", Pri=" + std::to_string(r.exec_priority) + "]\r\n";
  }
  return s;
}

}  // namespace a500
