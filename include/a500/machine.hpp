#pragma once

#include "a500/pc_share.hpp"
#include "a500/disk_file.hpp"
#include "a500/a3000_hw.hpp"
#include "a500/aaa.hpp"
#include "a500/aaa_disk_patch.hpp"
#include "a500/aaa_patch.hpp"
#include "a500/bsdsocket.hpp"
#include "a500/bus.hpp"
#include "a500/chipset.hpp"
#include "a500/cia.hpp"
#include "a500/floppy.hpp"
#include "a500/gvp.hpp"
#include "a500/m68k.hpp"
#include "a500/pcmcia.hpp"
#include "a500/pegasos2.hpp"
#include "a500/print_sink.hpp"
#include "a500/rpi_direct.hpp"
#include "a500/sam460.hpp"

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace a500 {

// Demand-zero memory buffer for large (up to 4 GB) 68060-64 Fast RAM.
// Uses VirtualAlloc on Windows so 4 GB allocates in < 1 ms and only
// commits physical pages as touched.
class LargeRamBuffer {
 public:
  LargeRamBuffer() = default;
  ~LargeRamBuffer();
  LargeRamBuffer(const LargeRamBuffer&) = delete;
  LargeRamBuffer& operator=(const LargeRamBuffer&) = delete;
  void assign(size_t bytes, uint8_t fill = 0);
  void clear();
  bool empty() const { return size_ == 0; }
  size_t size() const { return size_; }
  uint8_t* data() { return ptr_; }
  const uint8_t* data() const { return ptr_; }
  uint8_t& operator[](size_t i) { return ptr_[i]; }
  const uint8_t& operator[](size_t i) const { return ptr_[i]; }

 private:
  uint8_t* ptr_ = nullptr;
  size_t size_ = 0;
  bool vm_owned_ = false;
};

struct Config {
  bool a1000 = false;            // Amiga 1000 (512 KB OCS Chip RAM, 8 KB Bootstrap ROM + 256 KB WCS)
  bool a1500 = false;            // Amiga 1500 UK (1 MB Chip RAM, twin internal 3.5" DD drives DF0+DF1)
  bool a2000 = false;            // Amiga 2000HD (1 MB Chip RAM, Zorro II SCSI HD + 2 MB Fast RAM)
  int a2500 = 0;                 // Amiga 2500: 0=None, 1=A2500A (1.3 OCS), 2=A2500B (2.04 ECS), 3=A2500UX
  int a2500_cpu = 0;             // A2500 CPU: 0=68020 (A2620 + 2 MB Fast), 1=68030 (A2630 + 4 MB Fast)
  bool a500_plus = false;        // Amiga 500 Plus (1 MB ECS Chip RAM, ECS Agnus/Denise, RP5C01A RTC)
  bool a600 = false;             // Amiga 600 (1 MB ECS Chip RAM, ECS Agnus/Denise, Gayle IDE, Kickstart 2.05)
  bool a1200 = false;            // Amiga 1200 (2 MB AGA Chip RAM, Alice/Lisa/Paula, 68EC020 @ 14 MHz, Gayle IDE)
  bool walker = false;           // Amiga Walker [PROTOTYPE] (1996 Escom AG / Amiga Technologies: 68030 @ 33/40 MHz, Toni XC4013 FPGA, Gayle Rev 5, F82C735 Super I/O)
  int walker_cpu_mhz = 33;       // 33 MHz MC68030FE33B (CeBIT '96 Prototype) or 40 MHz MC68EC030 (Production Target)
  int pegasos2 = 0;              // Genesi/bPlan Pegasos II PowerPC: 0=None, 1=G3 (IBM 750CXe 600 MHz), 2=G4 (MPC7447 1 GHz)
  int pegasos2_ram_mb = 512;     // Pegasos II DDR RAM: 512 MB or 1024 MB (1 GB)
  bool pegasos2_radeon9250 = false;  // false = ATI Radeon 9200 AGP, true = ATI Radeon 9250 AGP
  std::string pegasos2_rom;          // Optional external SmartFirmware pegasos2.rom (512 KB)
  std::string pegasos2_serial_out;   // Pegasos II COM1 serial output file
  std::string pegasos2_serial_in;    // Pegasos II COM1 serial input file
  int sam460 = 0;                    // AmigaOne 500 / ACube Sam460: 0=None, 1=Sam460ex (AmigaOne 500), 2=Sam460cr
  int sam460_cpu_mhz = 1150;         // AMCC PPC460EX clock: 1100 MHz (1.10 GHz) or 1150 MHz (1.15 GHz)
  int sam460_gfx = 0;                // 0=SM502 64MB, 1=Radeon HD 4650 512MB, 2=Radeon HD 4650 1GB
  bool sam460_envy24ht = false;      // Envy24HT PCIe x1 sound card (mutually exclusive with onboard SATA2)
  int sam460_sata_card = 0;          // 0=SiI3512 (2-port PCI SATA), 1=SiI3114 (4-port PCI SATA)
  std::string sam460_uboot_rom;      // Optional external u-boot-sam460.bin (512 KB)
  std::string sam460_hd_folder;      // Host folder "AmigaOne" reported as 500 GB primary HD
  std::string sam460_serial_out;     // Sam460 UART0 serial output file
  std::string sam460_serial_in;      // Sam460 UART0 serial input file
  int walker_ram_mb = 8;         // 0, 4, 8, 16, 32, 64, or 96 MB 32-bit SIMM Fast RAM via Toni XC4013 FPGA ($02000000..$07FFFFFF)
  bool walker_fpu = true;        // Optional motherboard PLCC MC68881/MC68882 FPU socket
  bool cd32 = false;             // Amiga CD32 (2 MB AGA Chip RAM, 68EC020 @ 14 MHz, Akiko C2P + NVRAM + CD-ROM, No HD)
  bool cd32_ext_floppy = false;  // Optional CD32 external floppy drive (1x DF0:) expansion
  std::string cd32_nvram;        // Optional path to persistent 1 KB CD32 NVRAM file
  bool cdtv = false;             // Amiga CDTV (1 MB ECS Chip RAM, Kickstart 1.3 + CDTV Ext ROM + SRAM + CD-ROM)
  bool cdtv_fmv = false;         // Optional CDTV Full Motion Video (FMV) expansion (CDTV only)
  std::string cdtv_sram;         // Optional path to persistent 2 KB CDTV SRAM file
  bool slow_ram = true;          // 512 KB A501 trapdoor at $C00000 (or +1 MB Chip RAM on A500+/A600)
  int gvp_ram_mb = 0;            // 0, 2, 4 or 8 (HD8+ jumper). Default 0.
  std::string kickstart;         // 256 KB or 512 KB ROM image
  std::string ext_rom;           // optional 512 KB extended ROM at $E00000
  std::string hdf;               // SCSI id 0
  std::string hd1, hd2, hd3;     // SCSI ids 1..3
  bool hd0_ro = false, hd1_ro = false, hd2_ro = false, hd3_ro = false;
  std::string boot_rom;          // HD8+ boot ROM, or empty for the fallback
  std::string a530_rom;          // A530 boot ROM, or empty for the fallback
  std::string pc_bios;           // PC286 BIOS, raw or Intel HEX, or empty for the built-in
  int drives = 2;  // 1..4, DF0 first
  // 7, 14 or 28: one, two or four times the speed of the processor, instruction by instruction.
  // kJit66 and kJitMax: from a 68020 on, translated into code of the PC (docs/M68K-JIT.md).
  // The chip bus stays at 7.09 MHz.
  int cpu_mhz = 7;
  static constexpr int kJit66 = 66;     // as a 68060 at 66 MHz, 110 million instructions a second
  static constexpr int kJitMax = 1000;  // as fast as the PC can
  bool ntsc = false;  // Video standard: false = PAL (50 Hz, default for all models), true = NTSC (60 Hz)
  // 0 mouse, 1 gamepad, 2 keyboard joystick, 3 none. Port 0 is JOY0.
  int port0 = 0;
  int port1 = 2;
  // 0 = HD8+ with the 68000. 1 = A530 with the 68EC030. 2 = None. 3 = A570 CD-ROM (A500/A500+).
  int side = 0;
  bool a570_ram_2mb = false;     // Optional 2 MB Fast RAM inside A570
  // Amiga 3000 series: 0=None, 1=A3000, 2=A3000T, 3=A3000T+40 (68040), 4=A3000UX, 5=A3500 Tower
  int a3000 = 0;
  int a3000_mhz = 25;            // 16, 25, or 33 MHz
  int a3000_chip_mb = 2;         // 1 or 2 MB Chip RAM
  int a3000_ram_mb = 16;         // 2, 4, 8, 16 MB motherboard 32-bit Fast RAM
  int z3_ram_mb = 0;             // 0, 8, 16, 32, 64 MB Zorro III Fast RAM expansion
  // A3000-range CPU accelerator expansions:
  // 0=None (Motherboard 68030 / 68040),
  // 1=GVP G-Force 040 (68040 28/33 MHz + 1/2/4/8 MB RAM + Fast SCSI-II),
  // 2=Apollo 3040 (68040 28/33/40 MHz + 4/8/16/32 MB RAM + Slow SCSI),
  // 3=Apollo 3060 (68060 50/60 MHz + 4/8/16/32 MB RAM + Slow SCSI),
  // 4=Commodore A3640 (68LC040 25 MHz, no FPU, 0 MB card RAM),
  // 5=Apollo Viper 68080 (68080 80 MHz + 16/32 MB RAM),
  // 6=Phase 5 Blizzard 4030 (68030 + 68882 @ 40/50 MHz, 0 MB card RAM - uses motherboard Fast RAM),
  // 7=Phase 5 CyberStorm Mk II (68040 @ 40 MHz or 68060 @ 50/60 MHz + 4..128 MB RAM + CyberSCSI Mk II),
  // 8=Phase 5 CyberStorm Mk III (68060 @ 50/60/66 MHz + 8..128 MB 64-bit RAM + Ultra Wide SCSI + CyberVision PPC slot),
  // 9=Phase 5 CyberStorm PPC (68040/68060 + PowerPC 604e @ 150/180/200/233 MHz + 8..128 MB 64-bit RAM + Ultra Wide SCSI + CyberVision PPC slot).
  int a3000_accel = 0;
  int a3000_accel_mhz = 28;      // 25, 28, 33, 40, 50, 60, 66 MHz
  int a3000_accel_ram_mb = 4;    // 0, 1, 2, 4, 8, 16, 32, 64, 128 MB
  bool a3000_apollo_scsi = true; // Built-in SCSI on Apollo / GVP / CyberStorm accelerators
  // A1000 expansions:
  bool a1000_a1050 = true;       // Commodore A1050 256 KB extra Chip RAM (256 KB + 256 KB = 512 KB total)
  int a1000_fast_card = 0;       // 0=None, 1=Micron Amiga Memory 1000 (2 MB Zorro II), 2=GargantuaRAM (1/1.5/2/4/8 MB)
  int a1000_fast_kb = 2048;      // 1024, 1536, 2048, 4096, 8192 KB
  // A500 trapdoor & Fast RAM / CPU / FPU / RTC expansions:
  int a500_trapdoor = 1;         // 0=None, 1=Commodore A501 512 KB Slow RAM, 2=Commodore A501+ 1 MB Chip RAM, 3=M-Tec M52MB 2 MB Slow RAM
  bool a500_a562_rtc = true;     // 3-State A562 Battery-Backed Up Clock (OKI MSM6242B at $DC0000) for Amiga 500
  int a500_fast_card = 0;        // 0=None, 1=Micron A500 2 MB Fast RAM, 2=PP&S EXP-8000+ (2/4/8 MB + 68000/68010 + 68882 FPU)
  int exp8000_ram_mb = 2;        // 2, 4, or 8 MB Fast RAM on PP&S EXP-8000+
  bool exp8000_68010 = false;    // false=68000, true=68010 CPU on PP&S EXP-8000+
  int exp8000_fpu_mhz = 0;       // 0=None, 12, 16, or 25 MHz 68882 FPU on PP&S EXP-8000+
  // A600 / A600HD Commodore A601 trapdoor expansion:
  int a601_kb = 0;               // 0=Default (uses slow_ram), 512=A601 512 KB (1.5 MB Chip), 1024=A601 1 MB (2 MB Chip)
  // A1500 / A2000 / A2500 / A3000 Zorro II RAM & A2232 Serial expansions:
  int zorro2_ram_card = 0;       // 0=None, 1=Commodore A2052 2 MB (A1500/A2000), 2=Commodore A2058 2/4/8 MB (A1500/A2000/A2500/A3000)
  int zorro2_ram_mb = 2;         // 2, 4, or 8 MB
  bool a2232 = false;            // Commodore A2232 7-port Zorro II Serial Interface Board
  std::string a2232_out_file = "a2232_serial_out.txt";
  std::string a2232_in_file;
  bool amber = true;             // Amber flicker fixer for interlaced modes
  bool hd_floppy = false;        // 1.76 MB HD + 880 KB DD floppy drive support
  bool tiga = false;             // Commodore A2410 TIGA graphics card (A3000UX)
  std::string tape_path;         // SCSI magnetic tape image (A3000UX)
  bool a2090 = false;            // Commodore A2090/A2090A Zorro II SCSI controller
  // Commodore Zorro II / Zorro III SCSI controllers:
  // 0=None, 1=Commodore A2090 (ST-506/SCSI, A2000/A3000/A4000),
  // 2=Commodore A2090A (Autoboot ST-506/SCSI, A2000/A3000/A4000),
  // 3=Commodore A2090B (OEM Autoboot ST-506/SCSI, A2000),
  // 4=Commodore A2091 (Zorro II DMA SCSI + 0/512KB/1MB/2MB Fast RAM, A2000/A3000/A4000),
  // 5=Commodore A4091 (Zorro III NCR 53C710 Fast SCSI-2 DMA, A3000/A4000).
  int commodore_scsi_ctrl = 0;
  int a2091_ram_kb = 2048;       // 0, 512, 1024, or 2048 KB Fast RAM on Commodore A2091
  bool a570_scsi = true;         // Commodore A570-SCSI expansion on A570 (A500/A500+)
  bool cdtv_scsi = false;        // Commodore CDTV-SCSI (A570-SCSI) expansion on CDTV
  // Video encoders & RF modulators & CD32 Full Motion Video (FMV):
  bool a2031_video = false;      // Commodore A2031 / A2300 Video Slot Composite & RF encoder for A2000 range
  bool a520_modulator = false;   // Commodore A520 TV / RF modulator for A500 and A500+
  bool cd32_fmv = true;          // Commodore CD32 Full Motion Video (FMV) MPEG-1 cartridge (enabled by default on CD32)
  bool a2630 = false;            // Commodore A2630 68030 + 4 MB AutoConfig Fast RAM card
  std::string mo_path;           // SCSI Magneto-Optical (MO) drive image (SCSI ID 2)
  bool mo_ro = false;
  int ec030_mhz = 40;
  bool fpu = false;
  int fpu_mhz = 40;
  int a530_ram_mb = 4;
  bool pc286 = false;
  // Optional A600/A600HD accelerator: 0 = None (68000), 1 = Apollo A620 (68020+68882), 2 = Apollo A630 (68030 MMU+68882), 3 = Apollo Viper 68080.
  int a600_accel = 0;
  int a620_ram_mb = 4;  // 1, 2, 4, 8 MB CPU Fast RAM
  int a630_ram_mb = 4;  // 4, 8, 16, 32 MB CPU Fast RAM
  int a630_mhz = 50;    // 33 or 50 MHz
  // Optional A1200/A1200HD accelerator:
  // 0 = None (Stock 68EC020 @ 14.18 MHz),
  // 1 = Vampire 1200 V2 (Apollo Core 68080 / Viper @ 80 MHz),
  // 2 = Phase 5 Blizzard PPC (PowerPC 603e @ 160/200/240/250 MHz + 68LC040/68040/68060 + up to 256 MB Fast RAM + Fast SCSI-II).
  int a1200_accel = 0;
  int a1200_vampire_ram_mb = 32;  // 4, 8, 16, 32, 64, 128, 256 MB 32-bit Fast RAM (Vampire 1200 V2 / Blizzard PPC)
  int blizzppc_68k_type = 1;      // Blizzard PPC 68k companion CPU: 0=MC68LC040, 1=MC68040, 2=MC68060
  int blizzppc_68k_mhz = 40;      // Blizzard PPC 68k clock: 25, 33, 40, 50, 60, or 66 MHz
  int blizzppc_ppc_mhz = 200;     // Blizzard PPC PowerPC 603e clock: 160, 200, 240, or 250 MHz
  // Amiga 4000 range: 0=None, 1=A4000/030 (68030 @ 25 MHz + 68882), 2=A4000/040 (A3640 68040 @ 25 MHz), 3=A4000T (Tower 68040 @ 25 MHz)
  int a4000 = 0;
  bool aaa = false;              // AAA/Nyx chipset (Andrea/Linda/Monica/Mary) in place of AGA
  bool cpu64 = false;            // 68060-64 extensions: 64-bit data paths and extra opcodes
  bool aaa_modes_patch = true;   // add the native AAA/Nyx screen modes to Kickstart and the boot disk
  std::string pc_share;          // a folder that the Amiga sees as the volume PC:
  int aaa_chip_mb = 16;          // AAA Chip RAM: 2 MB compatibility or 16 MB VRAM-class
  int aaa_fast_mb = 4096;        // CPU Fast RAM for the AAA machine (up to 4 GB)
  int a4000_ram_mb = 16;          // 2, 4, 8, 16 MB motherboard 32-bit Fast RAM at $07000000..$07FFFFFF
  // A4000-range CPU accelerators:
  // 0=None (Motherboard 68030 on A4000/030, A3640 68040 on A4000/040 & A4000T),
  // 1=Apollo Vampire 4080 / V4 (Apollo Core 68080 / Viper: AMMX + FPU + MMU @ 80 MHz),
  // 2=Commodore A3640 (Full MC68040 @ 25 MHz),
  // 3=Apollo 4040 (Full MC68040 @ 40 MHz + 32-bit Fast RAM + SCSI),
  // 4=Apollo 4060 (Full MC68060 @ 50 MHz + 32-bit Fast RAM + SCSI),
  // 5=GVP G-Force 040 / 4040 (Full MC68040 @ 28/33/40 MHz + 4..128 MB RAM + Fast SCSI-II DMA),
  // 6=GVP 4060 / T-Rex II (Full MC68060 @ 50/60 MHz or MC68040 @ 40 MHz + 4..128 MB 64-bit RAM + NCR 53C710 Fast SCSI-II),
  // 7=Phase 5 Blizzard 4030 (MC68030 + MC68882 @ 40/50 MHz, 0 MB card RAM - uses motherboard Fast RAM),
  // 8=Phase 5 CyberStorm Mk I (MC68040 @ 40 MHz or MC68060 @ 50/60 MHz + 4..128 MB RAM + CyberSCSI Fast SCSI-II),
  // 9=Phase 5 CyberStorm Mk II (MC68040 @ 40 MHz or MC68060 @ 50/60 MHz + 4..128 MB RAM + CyberSCSI Mk II Fast SCSI-II),
  // 10=Phase 5 CyberStorm Mk III (MC68060 @ 50/60/66 MHz + 8..128 MB 64-bit RAM + Ultra Wide SCSI + CyberVision PPC slot),
  // 11=Phase 5 CyberStorm PPC (MC68040/68060 + PowerPC 604e @ 150/180/200/233 MHz + 8..128 MB 64-bit RAM + Ultra Wide SCSI + CyberVision PPC slot).
  int a4000_accel = 0;
  int a4000_accel_mhz = 50;       // 25, 28, 33, 40, 50, 60, 66 MHz
  int a4000_accel_ram_mb = 32;    // 0, 4, 8, 16, 32, 64, 128 MB 32-bit/64-bit Fast RAM at $08000000
  int cstorm_68k_type = 1;        // 0=MC68040 (25/40 MHz), 1=MC68060 (50/60/66 MHz) on CyberStorm Mk I/II/PPC & GVP 4060
  int ppc_mhz = 200;              // 150, 180, 200, or 233 MHz for PowerPC 604e on CyberStorm PPC
  bool cybervision_ppc = false;   // Phase 5 CyberVision PPC (3Dlabs Permedia 2, 8 MB SGRAM) on CyberStorm Mk III / PPC
  // Retargetable Graphics (RTG) expansion card (0 = None, 1..34 = all 34 RTG cards incl. SAGA, PiStorm VideoCore, Voodoo PCI):
  int rtg_card = 0;
  int rtg_vram_mb = 0;            // 0 = Card Default, or 1, 2, 4, 8, 16, 32, 64 MB VRAM
  int display_input_mode = 0;     // 0 = Auto (RTG when card active, else Amiga), 1 = Amiga Native, 2 = RTG Output, 3 = RPi 3 Direct HDMI, 4 = PC Bridgeboard
  std::string pistorm_sd_path;    // Custom microSD card image (.img) attached to PiStorm Raspberry Pi 3A+
  // Networking expansion card (0 = None, 1..29 = all 29 network cards from amiga.resource.cx/dir/net):
  int net_card = 0;
  bool bsdsocket = false;         // Emulator-level bsdsocket.library v4.1 (AmiTCP/Roadshow TCP/IP host bridge, all models)
  bool net_a2065_emu = false;     // Zeus ConneXion jumper: true = Commodore A2065 emulation mode (514/112)
  int net_a560_ram_kb = 0;        // Commodore A560 optional RAM expansion: 0, 512, or 1024 KB
  int net_qnet1200_ram_mb = 0;    // RMF QuickNet 1200 SIMM RAM: 0, 2, 4, or 8 MB
  bool net_qnet1200_fpu = false;  // RMF QuickNet 1200 optional 68882 FPU @ 50 MHz
  // Storage (SCSI / IDE / MFM / Floppy) expansion card (0 = None, 1..228 = all 228 cards from amiga.resource.cx/dir/scsi):
  int scsi_card = 0;
  int scsi_card_ram_mb = 0;       // Optional onboard Fast RAM on storage expansion card: 0, 2, 4, or 8 MB
  // Memory expansion card (0 = None, 1..427 = all 427 RAM cards from amiga.resource.cx/dir/ram):
  int ram_card = 0;
  uint32_t ram_card_kb = 0;       // 0 = board default capacity, or explicit KB from RamCardInfo::sizes_kb
  bool ram_card_pcmcia_ok = false;// PCMCIA-friendly jumper (limits A600/A1200 RAM card so PCMCIA remains active)
  bool ram_card_fpu = false;      // Enable optional 68881/68882 FPU on RAM card (when RamCardInfo::has_fpu_socket)
  int ram_card_fpu_mhz = 25;      // FPU clock speed on RAM card (14, 16, 25, 33, 40, or 50 MHz)
  // Audio / Sampler / MIDI expansion card (0 = None, 1..134 = all 134 cards from amiga.resource.cx/dir/audio):
  int audio_card = 0;
  int audio_sampler_source = 0;   // 0 = Windows Audio Input (Mic/Line-In), 1 = 440Hz/880Hz Test Tone, 2 = Paula Loopback
  int audio_gain_pct = 100;       // Sampler / EQ input gain percentage (50, 100, 150, 200)
  // Miscellaneous CPU & FPU processor expansion card (0 = None, 1..214):
  int misc_proc_card = 0;
  int misc_proc_mhz = 0;          // 0 = card default clock MHz
  int misc_proc_ram_mb = -1;      // -1 = card default Fast RAM MB
  bool misc_proc_fpu = true;      // Enable onboard 68881/68882 FPU when supported by card
  // USB Host Controller & Serial/Parallel Multi-I/O expansion card (0 = None, 1..18):
  int usb_io_card = 0;
  std::string usb_storage_path;   // Optional host USB Flash Drive image (.img / .hdf / .adf) attached to USB Port 2
  // Second Processor / PC / Macintosh / Atari / C64 / Transputer Bridgeboard (0 = None, 1..24 from amiga.resource.cx/dir/bridge):
  int bridge_card = 0;
  std::string pc_hd_path;         // Primary PC Hard Drive C: (defaults to 20 MB FreeDOS image disks/pc_freedos_20mb.img)
  std::string pc_host_folder = "pc_shared";  // 2nd PC Hard Drive D: mapped to a Host Windows Folder for file transfer
  bool pc_share_cdrom = true;     // Allow PC Bridgeboard to use the emulated attached Amiga CD-ROM drive (E:)
  std::string amiga_host_folder;  // Optional Host Windows Folder mounted as an additional AmigaOS Hard Drive (DH1:/SHARED:)
  // MicroniK A1200 Z-3i (6860) Zorro II/III + PCI + Video + Fast SCSI-2 Busboard (amiga.resource.cx/exp/micronik1200z3, AutoConfig 3855/1):
  bool micronik_z3i = false;      // Enables 5x Zorro II/III slots, 2x/3x PCI slots, Video slot, and 123.device SCSI on A1200
  int micronik_z3i_ram_mb = 0;    // 72-pin SIMM socket on MicroniK Z-3i busboard: 0, 2, 4, or 8 MB Fast RAM
  bool micronik_z3i_scsi = true;  // Onboard QLogic FAS216 / 123.device 50-pin Fast SCSI-2 controller on MicroniK Z-3i
  bool accel_scsi_enabled = true; // Built-in Fast SCSI-II / Ultra Wide SCSI on GVP 4040/4060 & CyberStorm Mk I/II/III/PPC
  std::string scsi_hd0;           // User-definable SCSI Hard Disk 0 (ID 0) on accelerator SCSI bus
  std::string scsi_hd1;           // User-definable SCSI Hard Disk 1 (ID 1) on accelerator SCSI bus
  bool scsi_hd0_ro = false;
  bool scsi_hd1_ro = false;
  bool mmu_maprom = false;       // 68030/040/060/080 MMU: copy Kickstart ROM to 32-bit Fast RAM
  // Optional explicit CPU / FPU / MMU architecture overrides (0 = Auto from model/expansion):
  // cpu_override: 0=Auto, 1=68000, 2=68EC000, 3=68010, 4=68EC020, 5=68020, 6=68EC030, 7=68030,
  //               8=68EC040, 9=68LC040, 10=68040, 11=68EC060, 12=68LC060, 13=68060, 14=68080 (Viper)
  int cpu_override = 0;  // 13 with cpu64 is the 68060-64
  // fpu_override: 0=Auto, 1=None, 2=68881, 3=68882, 4=Internal (68040/68060/68080)
  int fpu_override = 0;
  // mmu_override: 0=Auto, 1=None, 2=68451, 3=68851 (68551), 4=68461, 5=Internal (68030/68040/68060/68080)
  int mmu_override = 0;
  int pcmcia_type = 0;           // A600/600HD PCMCIA: 0=None, 1=SRAM, 2=Flash, 3=Prism2 WiFi
  int pcmcia_size_mb = 2;        // 1, 2, or 4 MB for SRAM / Flash cards
  std::string pcmcia_flash;      // Persistent backing file for PCMCIA Flash storage card
  std::string df0;
  std::string df1;
  std::string df2;
  std::string df3;
  bool df0_enabled = true;
  bool df1_enabled = true;
  bool no_work_disk = false;  // do not put disks/work.hdf where there is no HD1
  bool df0_protect = false;
  bool df1_protect = false;
  bool df2_protect = false;
  bool df3_protect = false;
  std::string cdrom;
  bool cdrom_enabled = true;
  bool turbo_floppy = false;
  bool turbo_hd = false;
  // Virtual Centronics printer. Conversion to PDF is done by the host sink.
  bool printer = true;
  int printer_model = 0;  // 0..13 = a500::PrinterModel (PostScript, Epson 9/24-pin B&W/Colour, HP DeskJet 500/500C/550C, Star 9/24-pin B&W/Colour, Canon BJ-10/BJ-200 -> PDF)
  int printer_idle_ms = 2000;
  std::string printer_dir = "prints";
  std::string ghostscript;
  int misc_expansion_card = 0;  // 0 = None, 1..105 = MiscExpansionCard (amiga.resource.cx/dir/misc)
  int system_board_card = 0;    // 0 = None, 1..11  = AmigaSystemBoard (amiga.resource.cx/dir/system)
  std::string system_board_rom; // Optional custom MAME/arcade game ROM image for AmigaSystemBoard
  // Zorro II / Zorro III / PCI Busboards & Plug-In PCI / Secondary Expansions:
  int busboard_card = 0;        // 0 = None, 1..12 = PciBusBoard (MicroniK Z-3i/Z-2i, Mediator PCI, Prometheus PCI, G-REX PCI, Winner ZIV, AtéoBus, etc.)
  int pci_gpu_card = 0;         // PCI Slot 0 (Graphics/3D): 0=None, 1=Voodoo 3 3000, 2=Voodoo 5 5500, 3=Radeon 9200, 4=S3 ViRGE, 5=Permedia 2V
  int pci_sound_card = 0;       // PCI Slot 1 (Sound/AHI): 0=None, 1=SB128 ES1371, 2=TerraTec 512i FM801, 3=SB Live! 5.1 EMU10K1
  int pci_net_card = 0;         // PCI Slot 2 (Network): 0=None, 1=Realtek RTL8139D 100Mbps, 2=Realtek RTL8029AS 10Mbps, 3=3Com 3C905C
  int pci_usb_card = 0;         // PCI Slot 3 (USB/IDE/TV): 0=None, 1=Spider II USB 2.0 (NEC), 2=SiI0680 ATA-133 IDE, 3=Bt878 WinTV
  uint32_t secondary_exp_flags = 0; // Bit 0=Blizzard SCSI Kit IV, Bit 1=CyberSCSI Mk-II, Bit 2=BlizzardVision/CyberVision PPC, Bit 3=Picasso IV Concierto/Pablo/Paloma, Bit 4=ZZ9000AX Audio, Bit 5=Clockport/X-Surf RapidRoad USB
  // Selectable Core Chipset Versions (0 = Auto / Model Default):
  // agnus_model:
  //   0=Auto, 1=MOS 8361 (NTSC Thin Agnus 512KB), 2=MOS 8367 (PAL Thin Agnus 512KB),
  //   3=MOS 8370 (NTSC Fat Agnus 512KB), 4=MOS 8371 (PAL Fat Agnus 512KB),
  //   5=CSG 8372A (ECS Fat Agnus 1MB), 6=CSG 8372AB/8372B (ECS Super Agnus 2MB),
  //   7=CSG 8375 1MB (318069-16/17 ECS Fat Agnus), 8=CSG 8375 2MB (390544-01/02 ECS Super Agnus),
  //   9=CSG 8374 Rev 2 (391010-01 AGA Alice 2MB), 10=CSG 8374 Rev 3/4 (391010-02 AGA Alice 2MB),
  //   11=Apollo SAGA Alice (Vampire V4 / 68080 Super AGA)
  int agnus_model = 0;
  // denise_model:
  //   0=Auto, 1=MOS 8362R5 (Early A1000 OCS Denise, No EHB), 2=MOS 8362R6/R8 (OCS Denise with EHB),
  //   3=CSG 8373 Rev 1-3 (Early ECS Super Denise $FFEC), 4=CSG 8373R4 (390433-02 Production ECS Super Denise $FFFC),
  //   5=CSG 8375R0/4203 (391227-01 AGA Lisa 24-bit HAM8 $00F8), 6=Apollo SAGA Lisa (Super AGA TrueColor)
  int denise_model = 0;
  // paula_model:
  //   0=Auto, 1=MOS 8364R4 (DIP-48 Early OCS Paula), 2=CSG 8364R7 DIP (DIP-48 Revised OCS/ECS Paula),
  //   3=CSG 8364R7 PLCC (391077-01 PLCC-52 ECS/AGA Paula), 4=Apollo SAGA Paula (ARNE 16-Bit 8/16-Ch Audio)
  int paula_model = 0;
  // gary_model:
  //   0=Auto, 1=A1000 Discrete PAL/TTL Bus Logic, 2=MOS 5719 Gary (A500/A2000/CDTV),
  //   3=CSG 390540-02 Fat Gary ($DE0000 A3000/A4000), 4=CSG 4101 Gayle Rev $0D ($DE1000 A600/A1200),
  //   5=CSG 4101 Gayle Rev $0E ($DE1000 Late A1200), 6=CSG 391563-01 Akiko Rev $CAFE ($B80000 CD32),
  //   7=CSG 391424-02 AA-GAYLE-R5 + Toni XC4013 FPGA + C&T F82C735 Super I/O (Amiga Walker [PROTOTYPE])
  int gary_model = 0;
  // ramsey_model:
  //   0=Auto, 1=CSG 390541-04 Ramsey-04 ($DE0043 = $0D), 2=CSG 390541-07 Ramsey-07 ($DE0043 = $0F)
  int ramsey_model = 0;
  // dmac_model:
  //   0=Auto, 1=CSG 390563-01/02 DMAC (A590/A2091/A570/CDTV), 2=CSG 390537-02 Super DMAC-02 (A3000),
  //   3=CSG 390537-04 Super DMAC-04 (A3000T / Late A3000)
  int dmac_model = 0;
  // buster_model:
  //   0=Auto, 1=MOS 5721 Buster (Zorro II), 2=CSG 390539-07 Super Buster Rev 7 (Zorro III),
  //   3=CSG 390539-09 Super Buster Rev 9 (Zorro III DMA), 4=CSG 390539-11 Super Buster Rev 11 (Zorro III Full DMA)
  int buster_model = 0;
};

// The processors of the CPU menu, each with its MMU and FPU.
enum class CpuChoice { M68030_68881, M68030_68882, M68040, M68060, M68060_64, Other };
constexpr int kCpuChoices = static_cast<int>(CpuChoice::Other);
CpuChoice cpu_choice(const Config& cfg);  // Other: a combination that the menu does not have
void choose_cpu(Config& cfg, CpuChoice choice);
const char* cpu_choice_name(CpuChoice choice);

// Amiga 500 OCS, PAL. 512 KB chip RAM, optional trapdoor slow RAM, and an
// emulated GVP Impact A500-HD8+ on the side expansion port.
class Machine : public Bus {
 public:
  explicit Machine(Config cfg);
  ~Machine();

  uint8_t read8(uint32_t addr) override;
  void write8(uint32_t addr, uint8_t value) override;
  uint16_t read16(uint32_t addr) override;
  void write16(uint32_t addr, uint16_t value) override;
  int interrupt_level() const override;
  bool cpu_64bit() const override { return cfg_.cpu64; }
  uint64_t fast64_base() const override;
  uint64_t fast64_size() const override;
  uint8_t* fast64_ptr(uint64_t addr, uint64_t bytes) override;
  uint64_t fast64_private_base() const override;
  size_t z3_32_size() const;  // how much of it the 32-bit bus sees
  uint8_t* z3_ptr(uint32_t addr, size_t bytes);
  uint8_t* high_chip_ptr(uint32_t addr, size_t bytes);
  // 32-bit Fast RAM of the A3000 and A4000, which ends at $08000000
  uint8_t* motherboard_ram(uint32_t addr, uint32_t bytes) {
    const size_t from_end = size_t{0x08000000u} - addr;  // huge for an address above
    if (from_end > a3000_ram_.size() || from_end < bytes || cfg_.walker || cpu_24bit_bus()) return nullptr;
    return a3000_ram_.data() + (a3000_ram_.size() - from_end);
  }
  void unmap_large_ram();
  uint8_t z3_piece_[128]{};  // by 16 MB area: number of the piece of z3_ram_ there, from 1
  uint32_t z3_pieces_ = 0;
  bool high_chip_managed_ = false;
  CpuModel cpu_model() const override { return models_known_ ? cpu_model_now_ : find_cpu_model(); }
  MmuModel mmu_model() const override { return models_known_ ? mmu_model_now_ : find_mmu_model(); }
  bool cpu_24bit_bus() const override { return models_known_ ? bus_24bit_now_ : Bus::cpu_24bit_bus(); }
  // The answers while run_cycles runs; the configuration cannot change there.
  bool models_known_ = false;
  bool bus_24bit_now_ = false;
  CpuModel cpu_model_now_ = CpuModel::M68000;
  MmuModel mmu_model_now_ = MmuModel::None;
  CpuModel find_cpu_model() const {
    switch (cfg_.cpu_override) {
      case 1:  return CpuModel::M68000;
      case 2:  return CpuModel::M68EC000;
      case 3:  return CpuModel::M68010;
      case 4:  return CpuModel::M68EC020;
      case 5:  return CpuModel::M68020;
      case 6:  return CpuModel::M68EC030;
      case 7:  return CpuModel::M68030;
      case 8:  return CpuModel::M68EC040;
      case 9:  return CpuModel::M68LC040;
      case 10: return CpuModel::M68040;
      case 11: return CpuModel::M68EC060;
      case 12: return CpuModel::M68LC060;
      case 13: return CpuModel::M68060;
      case 14: return CpuModel::M68080;
      default: break;
    }
    if (cfg_.rtg_card == static_cast<int>(RtgCardId::ApolloVampireV4Saga)) {
      return CpuModel::M68080;
    }
    if (misc_proc_.enabled() && misc_proc_.info()) {
      switch (misc_proc_.info()->cpu_type) {
        case 0: return CpuModel::M68000;
        case 1: return CpuModel::M68010;
        case 2: return CpuModel::M68EC020;
        case 3: return CpuModel::M68020;
        case 4: return CpuModel::M68030;
        case 5: return CpuModel::M68EC030;
        case 6: return CpuModel::M68040;
        case 7: return CpuModel::M68060;
        default: break;
      }
    }
    if (cfg_.a4000 != 0) {
      if (cfg_.a4000_accel == 1) return CpuModel::M68080;
      if (cfg_.a4000_accel == 2 || cfg_.a4000_accel == 3 || cfg_.a4000_accel == 5 ||
          cfg_.a4000_accel == 14 || cfg_.a4000_accel == 18 || cfg_.a4000_accel == 19 ||
          cfg_.a4000_accel == 20) return CpuModel::M68040;
      if (cfg_.a4000_accel == 4 || cfg_.a4000_accel == 10 || cfg_.a4000_accel == 13) return CpuModel::M68060;
      if (cfg_.a4000_accel == 7 || cfg_.a4000_accel == 12 || cfg_.a4000_accel == 16) return CpuModel::M68030;
      if (cfg_.a4000_accel == 6 || cfg_.a4000_accel == 8 || cfg_.a4000_accel == 9 ||
          cfg_.a4000_accel == 11 || cfg_.a4000_accel == 15 || cfg_.a4000_accel == 17) {
        return (cfg_.cstorm_68k_type == 0) ? CpuModel::M68040 : CpuModel::M68060;
      }
      if (cfg_.a4000 >= 2) return CpuModel::M68040;
      return CpuModel::M68030;
    }
    if (cfg_.a3000 != 0) {
      if (cfg_.a3000_accel == 1 || cfg_.a3000_accel == 2 ||
          (cfg_.a3000_accel >= 10 && cfg_.a3000_accel <= 13)) return CpuModel::M68040;
      if (cfg_.a3000_accel == 3 || cfg_.a3000_accel == 8) return CpuModel::M68060;
      if (cfg_.a3000_accel == 4) return CpuModel::M68LC040;
      if (cfg_.a3000_accel == 5) return CpuModel::M68080;
      if (cfg_.a3000_accel == 6) return CpuModel::M68030;  // Blizzard 4030
      if (cfg_.a3000_accel == 7 || cfg_.a3000_accel == 9) {
        return (cfg_.cstorm_68k_type == 0) ? CpuModel::M68040 : CpuModel::M68060;
      }
      if (cfg_.a3000 == 3) return CpuModel::M68040;
      return CpuModel::M68030;
    }
    if (cfg_.a2500 != 0) return cfg_.a2500_cpu == 1 ? CpuModel::M68030 : CpuModel::M68020;
    if (cfg_.walker) {
      return (cfg_.walker_cpu_mhz >= 40) ? CpuModel::M68EC030 : CpuModel::M68030;
    }
    if (cfg_.a1200 && cfg_.a1200_accel == 1) return CpuModel::M68080;
    if (cfg_.a1200 && cfg_.a1200_accel == 2) {
      if (cfg_.blizzppc_68k_type == 0) return CpuModel::M68LC040;
      if (cfg_.blizzppc_68k_type == 1) return CpuModel::M68040;
      return CpuModel::M68060;
    }
    if (cfg_.a1200 || cfg_.cd32) return CpuModel::M68EC020;
    if (cfg_.a600 && cfg_.a600_accel == 1) return CpuModel::M68020;
    if (cfg_.a600 && cfg_.a600_accel == 2) return CpuModel::M68030;
    if (cfg_.a600 && cfg_.a600_accel == 3) return CpuModel::M68080;
    if (cfg_.side == 1) return CpuModel::M68EC030;
    if (!cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && !cfg_.a500_plus && !cfg_.a600 &&
        !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 && cfg_.a500_fast_card == 2 && cfg_.exp8000_68010) {
      return CpuModel::M68010;
    }
    return CpuModel::M68000;
  }
  bool fpu_present() const override {
    if (cfg_.fpu_override == 1) return false;
    if (cfg_.fpu_override >= 2 && cfg_.fpu_override <= 4) return true;
    const auto cm = cpu_model();
    if (cm == CpuModel::M68EC040 || cm == CpuModel::M68LC040 ||
        cm == CpuModel::M68EC060 || cm == CpuModel::M68LC060) {
      return false;
    }
    if (cm == CpuModel::M68040 || cm == CpuModel::M68060 || cm == CpuModel::M68080) {
      return true;
    }
    if (cfg_.walker) return cfg_.walker_fpu;
    if (cfg_.a4000 != 0) return true;
    if (cfg_.a3000 != 0) {
      if (cfg_.a3000_accel == 4) return false;  // Commodore A3640 uses 68LC040 (no FPU)
      return true;
    }
    if (!cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && !cfg_.a500_plus && !cfg_.a600 &&
        !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 && cfg_.a500_fast_card == 2 && cfg_.exp8000_fpu_mhz > 0) {
      return true;
    }
    if (cfg_.a1200 && cfg_.net_card == static_cast<int>(NetworkCardId::RmfQuickNet1200) && cfg_.net_qnet1200_fpu) {
      return true;
    }
    if (ram_exp_.fpu_active()) {
      return true;
    }
    if (misc_proc_.enabled()) {
      return misc_proc_.fpu_enabled();
    }
    return (cfg_.a2500 != 0) || (cfg_.side == 1 && cfg_.fpu) ||
           (cfg_.a600 && (cfg_.a600_accel == 1 || cfg_.a600_accel == 2 || cfg_.a600_accel == 3));
  }
  FpuModel fpu_model() const override {
    if (!fpu_present()) return FpuModel::None;
    if (cfg_.fpu_override == 2) return FpuModel::M68881;
    if (cfg_.fpu_override == 3) return FpuModel::M68882;
    const auto cm = cpu_model();
    if (cm == CpuModel::M68040) return FpuModel::Internal68040;
    if (cm == CpuModel::M68060) return FpuModel::Internal68060;
    if (cm == CpuModel::M68080) return FpuModel::Internal68080;
    if (cfg_.fpu_override == 4) return FpuModel::Internal68040;
    if (misc_proc_.enabled() && misc_proc_.info()) {
      if (misc_proc_.info()->fpu_type == 1) return FpuModel::M68881;
      if (misc_proc_.info()->fpu_type == 2) return FpuModel::M68882;
    }
    return FpuModel::M68882;
  }
  MmuModel find_mmu_model() const {
    switch (cfg_.mmu_override) {
      case 1: return MmuModel::None;
      case 2: return MmuModel::M68451;
      case 3: return MmuModel::M68851;
      case 4: return MmuModel::M68461;
      case 5: {
        const auto cm = cpu_model();
        if (cm == CpuModel::M68080) return MmuModel::Internal68080;
        if (cm == CpuModel::M68060 || cm == CpuModel::M68LC060 || cm == CpuModel::M68EC060)
          return MmuModel::Internal68060;
        if (cm == CpuModel::M68040 || cm == CpuModel::M68LC040 || cm == CpuModel::M68EC040)
          return MmuModel::Internal68040;
        return MmuModel::Internal68030;
      }
      default: break;
    }
    if ((cfg_.a2500 != 0 && cfg_.a2500_cpu == 0) ||
        (misc_proc_.enabled() && misc_proc_.card_id() == 71)) {
      return MmuModel::M68851;  // Commodore A2620 includes MC68851 PMMU alongside MC68020 + MC68882!
    }
    return Bus::mmu_model();
  }
  void reset_peripherals() override { external_reset(); }

  void reset();
  void reboot_from_df0();
  bool boot_from_df0() const { return boot_from_df0_; }
  void hot_attach_expansions(const Config& new_cfg);
  void run_frame();
  void run_cycles(uint64_t cycles);
  void step_instruction();
  void prepare_for_ram_injection(uint32_t target_addr, bool for_execution);

  // Live 680x0 Debugger & Machine Code Monitor breakpoints
  void add_breakpoint(uint32_t addr);
  void remove_breakpoint(uint32_t addr);
  void clear_breakpoints();
  bool has_breakpoint(uint32_t addr) const;
  const std::vector<uint32_t>& breakpoints() const { return debug_breakpoints_; }
  void set_temp_breakpoint(uint32_t addr) { debug_temp_bp_ = addr; debug_temp_bp_active_ = true; }
  void clear_temp_breakpoint() { debug_temp_bp_active_ = false; }
  bool debug_bp_hit() const { return debug_bp_hit_; }
  uint32_t debug_bp_hit_pc() const { return debug_bp_hit_pc_; }
  void clear_debug_bp_hit() { debug_bp_hit_ = false; }

  uint16_t chip_read16(uint32_t addr);
  void chip_write16(uint32_t addr, uint16_t value);
  uint8_t dma_read8(uint32_t addr);
  void dma_write8(uint32_t addr, uint8_t value);
  bool disk_dma_word(uint16_t& word, bool writing);
  uint16_t joy0() const;
  uint16_t joy1() const;
  uint16_t pot0dat() const;
  uint16_t pot1dat() const;
  uint16_t potgor() const;
  void cia_a_tod();
  void end_of_frame();
  void queue_key(uint8_t code);
  void serial_out(uint8_t byte);

  // Host receives PostScript bytes after the Centronics handshake accepts them.
  void set_print_sink(PrintSink* sink) { print_sink_ = sink; pegasos2_.set_printer(sink); sam460_.set_printer(sink); }
  void set_printer_enabled(bool on);
  bool printer_enabled() const { return cfg_.printer; }
  bool printer_busy() const { return printer_busy_; }
  uint32_t parallel_strobes() const { return parallel_strobes_; }
  uint32_t parallel_acks() const { return parallel_acks_; }

  void mouse_move(int dx, int dy);
  void set_mouse_buttons(bool left, bool right);
  void set_joystick(int dx, int dy, bool fire);  // port 1, digital
  void set_analog_joystick(int port, float norm_x, float norm_y, uint8_t buttons, bool connected = true);
  void set_graphics_tablet_state(bool connected, float norm_x, float norm_y, float pressure = 0.0f,
                                 uint8_t buttons = 0, bool in_proximity = false, uint8_t macro_zone = 0);
  void set_pc286(bool on) { cfg_.pc286 = on; }
  void set_port_device(int port, int kind);
  void set_port_digital(int port, int x, int y, bool fire);
  int port_device(int port) const;

  M68k& cpu() { return cpu_; }
  Chipset& chipset() { return chipset_; }
  AaaChipset& aaa_chipset() { return aaa_; }
  bool aaa_active() const { return cfg_.aaa; }
  bool has_genlock() const { return sys_board_.has_laserdisc(); }
  const AaaPatchReport& aaa_patch_report() const { return aaa_patch_; }
  const AaaDiskReport& aaa_disk_report() const { return aaa_disk_; }
  // Why a compressed hard disk image could not be opened; empty when all is well.
  const std::string& hd_image_error() const { return hd_image_error_; }
  uint8_t chip_dma_read8(uint32_t addr) const;
  const uint8_t* chip_dma_span(uint32_t addr, size_t bytes) const;  // nullptr when it is not in one piece
  const uint32_t* framebuffer() const;
  int fb_width() const;
  int fb_height() const;
  int frame() const { return chipset_.frame; }
  const std::string& log() const { return log_; }
  void trace(const std::string& s) { note(s); }
  bool halted() const { return cpu_.halted; }

  // Front-panel lamps. The power LED and the Paula low-pass share CIA-A
  // PRA bit 1 (/LED, active low): driven low is bright and filtered.
  void set_powered(bool on);
  bool powered() const { return powered_; }
  bool audio_filter_enabled() const;
  // 0 off, 1 dim (filter bypassed), 2 bright (filter in).
  int power_led() const;
  int floppy_units() const;
  bool floppy_enabled(int unit) const;
  void set_floppy_enabled(int unit, bool en);
  bool floppy_inserted(int unit) const;
  bool floppy_write_protected(int unit) const;
  void set_floppy_write_protected(int unit, bool wp);
  int floppy_cylinder(int unit) const;
  int floppy_side(int unit) const;
  const std::string& floppy_path(int unit) const;
  bool flush_floppy(int unit);
  bool floppy_led(int unit) const;
  void insert_floppy(int unit, const std::string& path, bool write_protect = false);
  void eject_floppy(int unit);
  bool mount_catweasel_disk(int unit, const std::string& path, bool write_protect = false);
  void eject_catweasel_disk(int unit);
  bool catweasel_active() const { return scsi_exp_.is_catweasel(); }
  void set_turbo_floppy(bool on);
  bool turbo_floppy() const { return cfg_.turbo_floppy; }
  void set_turbo_hd(bool on);
  bool turbo_hd() const { return cfg_.turbo_hd; }
  bool attach_hd_live(int slot, const std::string& path, bool ro = false);
  bool reload_hd_slot_live(int slot);
  bool turbo_io_active() const;
  ScsiMoDrive& mo_drive() { return mo_drive_; }
  const ScsiMoDrive& mo_drive() const { return mo_drive_; }
  A2090Scsi& a2090() { return a2090_; }
  const A2090Scsi& a2090() const { return a2090_; }
  Gvp& gvp() { return gvp_; }
  const Gvp& gvp() const { return gvp_; }
  A2630Card& a2630() { return a2630_; }
  const A2630Card& a2630() const { return a2630_; }
  bool scsi_board() const;
  bool gayle_active() const { return cfg_.a600 || cfg_.a1200 || cfg_.walker || (cfg_.cd32 && misc_exp_.enables_ide()); }
  bool ide_active() const { return cfg_.a600 || cfg_.a1200 || cfg_.walker || cfg_.a4000 != 0 || misc_proc_.has_ide() || misc_exp_.enables_ide(); }
  bool a1200_active() const { return cfg_.a1200; }
  bool walker_active() const { return cfg_.walker; }
  bool pegasos2_active() const { return cfg_.pegasos2 != 0; }
  Pegasos2System& pegasos2() { return pegasos2_; }
  const Pegasos2System& pegasos2() const { return pegasos2_; }
  bool sam460_active() const { return cfg_.sam460 != 0; }
  Sam460System& sam460() { return sam460_; }
  const Sam460System& sam460() const { return sam460_; }
  bool is_prototype() const { return cfg_.walker; }
  uint32_t toni_sysctrl() const { return toni_sysctrl_; }
  uint32_t toni_dramctrl() const { return toni_dramctrl_; }
  uint32_t walker_ram_base() const { return walker_ram_base_; }
  int walker_ram_kb() const { return static_cast<int>(walker_ram_.size() / 1024); }
  bool a4000_active() const { return cfg_.a4000 != 0; }
  bool cd32_active() const { return cfg_.cd32; }
  bool cd32_ext_rom_present() const { return cfg_.cd32 && !ext_.empty(); }
  bool cd32_fmv_present() const { return cfg_.cd32 && cfg_.cd32_fmv; }
  bool a2031_video_present() const { return (cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0) && cfg_.a2031_video; }
  bool a520_modulator_present() const {
    return (!cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && cfg_.a2500 == 0 && !cfg_.a600 && !cfg_.a1200 &&
            !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 && cfg_.a3000 == 0 && cfg_.a4000 == 0) && cfg_.a520_modulator;
  }
  bool cdtv_scsi_present() const { return cfg_.cdtv && cfg_.cdtv_scsi; }
  const std::vector<uint8_t>& cd32_nvram() const { return cd32_nvram_; }
  bool save_cd32_nvram() const;
  bool cdrom_supported() const {
    return cfg_.cd32 || cfg_.cdtv || cfg_.walker || cfg_.pegasos2 != 0 || cfg_.sam460 != 0 ||
           (cfg_.side == 3 && !cfg_.a1000 && !gayle_active() && !cfg_.cdtv && !cfg_.cd32 && cfg_.a3000 == 0 && cfg_.a4000 == 0) ||
           (cfg_.a3000 != 0) || (cfg_.a4000 != 0) || (cfg_.a2500 != 0);
  }
  bool a570_active() const {
    return cfg_.side == 3 && !cfg_.a1000 && !gayle_active() && !cfg_.cdtv && !cfg_.cd32 && cfg_.a3000 == 0 && cfg_.a4000 == 0;
  }
  bool cdtv_dmac() const { return cfg_.cdtv || a570_active(); }
  bool a3000_active() const { return cfg_.a3000 != 0; }
  bool a1500_active() const { return cfg_.a1500; }
  bool a2000_active() const { return cfg_.a2000; }
  bool a2500_active() const { return cfg_.a2500 != 0; }
  bool a2500ux_active() const { return cfg_.a2500 == 3; }
  bool amber_active() const { return cfg_.a3000 != 0 && cfg_.amber; }
  int z3_ram_kb() const { return static_cast<int>(z3_ram_.size() / 1024); }
  A3000Scsi& a3000_scsi() { return a3000_scsi_; }
  const A3000Scsi& a3000_scsi() const { return a3000_scsi_; }
  A2410Tiga& tiga() { return tiga_; }
  const A2410Tiga& tiga() const { return tiga_; }
  bool cdtv_kick13_valid() const;
  bool cdtv_ext_rom_present() const { return cfg_.cdtv && !ext_.empty(); }
  bool cdtv_fmv_present() const { return cfg_.cdtv && cfg_.cdtv_fmv; }
  const std::vector<uint8_t>& cdtv_sram() const { return cdtv_sram_; }
  bool save_sram() const;
  bool mmu_maprom_active() const { return mmu_maprom_active_; }
  uint32_t mmu_maprom_phys() const { return mmu_maprom_phys_; }
  bool pcmcia_usable() const;
  std::string pcmcia_conflict_reason() const;
  Pcmcia& pcmcia() { return pcmcia_; }
  const Pcmcia& pcmcia() const { return pcmcia_; }
  bool save_pcmcia_flash() { return pcmcia_.save_flash(); }
  // The A4000's A4091 has the CD-ROM drive as SCSI unit 2.
  bool cdrom_on_a4091() const { return cfg_.a4000 != 0 && a2090_.enabled() && a2090_.is_a4091(); }
  bool cdrom_controller() const { return gvp_.controller_present() || cdrom_on_a4091(); }
  bool gvp_cdrom_ready() const {
    return cdrom_supported() &&
           (cfg_.cd32 ? cfg_.cdrom_enabled : (cdrom_controller() && gvp_.cdrom_drive_present()));
  }
  int max_hd_units() const;
  bool hd_present(int slot) const;
  bool hd_led(int slot) const;
  uint64_t hd_bytes(int slot) const;
  // The HD lamps of the AAA machine also show the disks of its A4091.
  bool hd_on_a4091(int slot) const { return cfg_.aaa && a2090_.enabled() && gvp_.target_attached(slot); }
  bool cdrom_enabled() const { return cfg_.cdrom_enabled; }
  void set_cdrom_enabled(bool en);
  bool insert_cdrom(const std::string& path);
  void eject_cdrom();
  bool cdrom_inserted() const;
  bool cdrom_led() const;
  const std::string& cdrom_path() const { return cfg_.cdrom; }
  const std::string& cdrom_volume_id() const;
  int chip_kb() const { return static_cast<int>(chip_.size() / 1024); }
  int slow_kb() const { return static_cast<int>(slow_.size() / 1024); }
  int fast_kb() const { return gvp_.ram_mb() * 1024 + static_cast<int>(z2_ram_.size_kb()); }
  int z3_ram_mb() const { return static_cast<int>(z3_ram_.size() / (1024 * 1024)); }
  int a3000_accel_kb() const {
    return (cfg_.a3000 != 0 && cfg_.a3000_accel != 0) ? static_cast<int>(local_.size() / 1024) : 0;
  }
  int a4000_accel_kb() const {
    return (cfg_.a4000 != 0 && cfg_.a4000_accel != 0) ? static_cast<int>(local_.size() / 1024) : 0;
  }
  int cpu_local_kb() const {
    if (cfg_.walker) return static_cast<int>((walker_ram_.size() + local_.size()) / 1024);
    if (cfg_.a4000 != 0 || cfg_.a3000 != 0) return static_cast<int>((a3000_ram_.size() + local_.size()) / 1024);
    if (cfg_.a1200 && !local_.empty()) return static_cast<int>(local_.size() / 1024);
    if (cfg_.a600 && cfg_.a600_accel == 1) return cfg_.a620_ram_mb * 1024;
    if (cfg_.a600 && (cfg_.a600_accel == 2 || cfg_.a600_accel == 3)) return static_cast<int>(local_.size() / 1024);
    if (!local_.empty()) return static_cast<int>(local_.size() / 1024);
    return cfg_.side == 1 ? cfg_.a530_ram_mb * 1024 : 0;
  }
  Zorro2RamCard& z2_ram() { return z2_ram_; }
  const Zorro2RamCard& z2_ram() const { return z2_ram_; }
  A2232Serial& a2232() { return a2232_; }
  const A2232Serial& a2232() const { return a2232_; }
  Ppc604e& ppc() { return ppc_; }
  const Ppc604e& ppc() const { return ppc_; }
  bool ppc_active() const { return ppc_.enabled(); }
  CyberVisionPpc& cybervision_ppc() { return cvppc_; }
  const CyberVisionPpc& cybervision_ppc() const { return cvppc_; }
  bool cybervision_supported() const {
    return (cfg_.a1200 && cfg_.a1200_accel == 2) ||
           ((cfg_.a1200 || cfg_.walker) && (misc_proc_.card_id() == 168 || misc_proc_.card_id() == 169)) ||
           (cfg_.a3000 != 0 && (cfg_.a3000_accel == 8 || cfg_.a3000_accel == 9 ||
                                misc_proc_.card_id() == 173 || misc_proc_.card_id() == 175)) ||
           (cfg_.a4000 != 0 && (cfg_.a4000_accel == 10 || cfg_.a4000_accel == 11 ||
                                misc_proc_.card_id() == 173 || misc_proc_.card_id() == 175));
  }
  bool cybervision_active() const { return cvppc_.enabled(); }
  PciBusBoard& pci_bus() { return pci_bus_; }
  const PciBusBoard& pci_bus() const { return pci_bus_; }
  bool busboard_card_compatible(int card_id) const {
    const bool is_a500 = !cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && cfg_.a2500 == 0 && !cfg_.a600 &&
                         !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 && cfg_.a3000 == 0 && cfg_.a4000 == 0;
    const bool is_a2000 = cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0;
    return PciBusBoard::is_compatible(card_id, is_a500, cfg_.a1200 || cfg_.walker, is_a2000, cfg_.a3000 != 0, cfg_.a4000 != 0);
  }
  bool micronik_z3i_active() const {
    return (cfg_.a1200 || cfg_.walker) && (cfg_.micronik_z3i || cfg_.busboard_card == 1 || pci_bus_.card_id() == 1);
  }
  bool busboard_provides_z2() const {
    return micronik_z3i_active() || pci_bus_.provides_z2() ||
           (cfg_.busboard_card > 0 && busboard_card_compatible(cfg_.busboard_card) &&
            PciBusBoard::card_info(cfg_.busboard_card) && PciBusBoard::card_info(cfg_.busboard_card)->provides_z2);
  }
  bool busboard_provides_z3() const {
    return micronik_z3i_active() || pci_bus_.provides_z3() ||
           (cfg_.busboard_card > 0 && busboard_card_compatible(cfg_.busboard_card) &&
            PciBusBoard::card_info(cfg_.busboard_card) && PciBusBoard::card_info(cfg_.busboard_card)->provides_z3);
  }
  static bool is_voodoo_rtg_card(int cid) {
    return cid == static_cast<int>(RtgCardId::MatayPrometheusVoodoo3) ||
           cid == static_cast<int>(RtgCardId::VoodooBansheePci) ||
           cid == static_cast<int>(RtgCardId::Voodoo3_2000Pci) ||
           cid == static_cast<int>(RtgCardId::Voodoo4_4500Pci) ||
           cid == static_cast<int>(RtgCardId::Voodoo5_5500Pci);
  }
  bool busboard_provides_pci() const {
    return micronik_z3i_active() || pci_bus_.provides_pci() ||
           misc_proc_.card_id() == 160 || is_voodoo_rtg_card(cfg_.rtg_card) ||
           (cfg_.busboard_card > 0 && busboard_card_compatible(cfg_.busboard_card) &&
            PciBusBoard::card_info(cfg_.busboard_card) && PciBusBoard::card_info(cfg_.busboard_card)->provides_pci);
  }
  RtgCard& rtg() { return rtg_; }
  const RtgCard& rtg() const { return rtg_; }
  bool saga_active() const {
    return cfg_.rtg_card == static_cast<int>(RtgCardId::ApolloVampireV4Saga) ||
           cpu_model() == CpuModel::M68080;
  }
  bool winuae_rtg_active() const { return rtg_.is_winuae_gfx(); }
  uint8_t winuae_rtarea_read8(uint32_t addr) const;
  bool handle_uae_trap(uint16_t op, uint32_t pc, uint32_t* d, uint32_t* a, uint16_t& sr) override;
  uint16_t saga_vidmode() const { return saga_vidmode_; }
  uint32_t saga_plane_ptr() const { return saga_plane_ptr_; }
  bool rtg_card_compatible(int card_id) const {
    const bool is_a500 = !cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && !cfg_.a2500 && !cfg_.a600 &&
                         !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 && cfg_.a3000 == 0 && cfg_.a4000 == 0;
    const bool is_z2_box = cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || busboard_provides_z2();
    const bool is_z3_box = cfg_.a3000 != 0 || cfg_.a4000 != 0 || busboard_provides_z3() ||
                           (busboard_provides_pci() && is_voodoo_rtg_card(card_id));
    return RtgCard::is_compatible(card_id, cfg_.a600, cfg_.a1200 || cfg_.walker, is_z2_box, is_z3_box, is_a500);
  }
  bool rtg_active() const { return rtg_.enabled() || cvppc_.enabled(); }
  int display_input_mode() const { return cfg_.display_input_mode; }
  void set_display_input_mode(int mode) {
    cfg_.display_input_mode = (mode < 0 || mode > 4) ? 0 : mode;
    disp_dirty_ = true;
  }
  bool pc_bridge_active() const {
    return bridge_.enabled();
  }
  bool showing_rpi_direct() const {
    return cfg_.display_input_mode == 3 && pistorm_active();
  }
  bool showing_pc_bridge() const {
    return cfg_.display_input_mode == 4 && pc_bridge_active();
  }
  bool showing_rtg_output() const {
    if (showing_rpi_direct() || showing_pc_bridge()) return false;
    if (cfg_.display_input_mode == 1) return false;
    if (cfg_.display_input_mode == 2) return true;
    return (rtg_.enabled() && rtg_.rtg_active()) || (cvppc_.enabled() && cvppc_.rtg_active());
  }
  void toggle_display_input() {
    // Dynamic display cycle: Amiga (1) -> RTG (2) -> [RPi 3 Direct (3)] -> [PC Bridgeboard (4)] -> Amiga (1)
    int cycle[4] = {1, 2, 0, 0};
    int n = 2;
    if (pistorm_active()) cycle[n++] = 3;
    if (pc_bridge_active()) cycle[n++] = 4;
    const int cur = showing_pc_bridge() ? 4
                  : showing_rpi_direct() ? 3
                  : showing_rtg_output() ? 2 : 1;
    int next = cycle[0];
    for (int i = 0; i < n; ++i) {
      if (cycle[i] == cur) {
        next = cycle[(i + 1) % n];
        break;
      }
    }
    cfg_.display_input_mode = next;
    disp_dirty_ = true;
  }
  RpiDirectConsole& rpi_direct() { return rpi_direct_; }
  const RpiDirectConsole& rpi_direct() const { return rpi_direct_; }
  std::string active_video_output_label() const;
  NetworkCard& net() { return net_; }
  const NetworkCard& net() const { return net_; }
  BsdSocketHost& bsdsocket() { return bsdsocket_; }
  const BsdSocketHost& bsdsocket() const { return bsdsocket_; }
  bool bsdsocket_active() const { return bsdsocket_.enabled(); }
  bool net_card_compatible(int card_id) const {
    const bool is_a500 = !cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && cfg_.a2500 == 0 && !cfg_.a600 &&
                         !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 && cfg_.a3000 == 0 && cfg_.a4000 == 0;
    const bool is_z2_box = cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || busboard_provides_z2();
    const bool is_z3_box = cfg_.a3000 != 0 || cfg_.a4000 != 0 || busboard_provides_z3();
    return NetworkCard::is_compatible(card_id, is_a500, cfg_.a600, cfg_.a1200 || cfg_.walker, is_z2_box, is_z3_box);
  }
  StorageCard& scsi_exp() { return scsi_exp_; }
  const StorageCard& scsi_exp() const { return scsi_exp_; }
  bool scsi_card_compatible(int card_id) const {
    const bool is_a500 = !cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && cfg_.a2500 == 0 && !cfg_.a600 &&
                         !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 && cfg_.a3000 == 0 && cfg_.a4000 == 0;
    const bool is_z2_box = cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || busboard_provides_z2();
    return StorageCard::is_compatible(card_id, cfg_.a1000, is_a500, cfg_.a600, cfg_.a1200 || cfg_.walker,
                                      is_z2_box, cfg_.a3000 != 0 || busboard_provides_z3(),
                                      cfg_.a4000 != 0 || busboard_provides_z3(), cfg_.cdtv, cfg_.cd32);
  }
  RamCard& ram_exp() { return ram_exp_; }
  const RamCard& ram_exp() const { return ram_exp_; }
  bool ram_card_compatible(int card_id) const {
    const bool is_a500_only = !cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && cfg_.a2500 == 0 && !cfg_.a500_plus &&
                              !cfg_.a600 && !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 && cfg_.a3000 == 0 && cfg_.a4000 == 0;
    const bool is_z2_box = cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || busboard_provides_z2();
    return RamCard::is_compatible(card_id, cfg_.a1000, is_a500_only, cfg_.a500_plus,
                                  cfg_.a600, cfg_.a1200 || cfg_.walker, is_z2_box,
                                  cfg_.a3000 != 0 || busboard_provides_z3(),
                                  cfg_.a4000 != 0 || busboard_provides_z3(), cfg_.cdtv, cfg_.cd32);
  }
  AudioCard& audio_exp() { return audio_exp_; }
  const AudioCard& audio_exp() const { return audio_exp_; }
  bool audio_card_compatible(int card_id) const {
    const bool is_a500_only = !cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && cfg_.a2500 == 0 && !cfg_.a500_plus &&
                              !cfg_.a600 && !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 && cfg_.a3000 == 0 && cfg_.a4000 == 0;
    const bool is_z2_box = cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || busboard_provides_z2();
    return AudioCard::is_compatible(card_id, cfg_.a1000, is_a500_only, cfg_.a500_plus,
                                    cfg_.a600, cfg_.a1200 || cfg_.walker, is_z2_box,
                                    cfg_.a3000 != 0 || busboard_provides_z3(),
                                    cfg_.a4000 != 0 || busboard_provides_z3(), cfg_.cdtv, cfg_.cd32);
  }
  MiscProcCard& misc_proc() { return misc_proc_; }
  const MiscProcCard& misc_proc() const { return misc_proc_; }
  bool pistorm_active() const {
    return misc_proc_.is_pistorm() || cfg_.rtg_card == static_cast<int>(RtgCardId::PiStormVideoCore);
  }
  bool misc_proc_card_compatible(int card_id) const {
    const bool is_a500 = !cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && cfg_.a2500 == 0 &&
                         !cfg_.a600 && !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 &&
                         cfg_.a3000 == 0 && cfg_.a4000 == 0;
    const bool is_a2000 = cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || busboard_provides_z2();
    return MiscProcCard::is_compatible(card_id, cfg_.a1000, is_a500, cfg_.a600,
                                       is_a2000, cfg_.cdtv, cfg_.cd32,
                                       cfg_.a1200 || cfg_.walker, cfg_.a3000 != 0 || busboard_provides_z3(),
                                       cfg_.a4000 != 0 || busboard_provides_z3());
  }
  UsbIoCard& usb_io() { return usb_io_; }
  const UsbIoCard& usb_io() const { return usb_io_; }
  bool usb_io_card_compatible(int card_id) const {
    const bool is_a500_series = !cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && cfg_.a2500 == 0 &&
                                !cfg_.a600 && !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 &&
                                cfg_.a3000 == 0 && cfg_.a4000 == 0;
    const bool is_a2000 = cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || busboard_provides_z2();
    return UsbIoCard::is_compatible(card_id, cfg_.a600, cfg_.a1200 || cfg_.walker, is_a2000,
                                    cfg_.a3000 != 0 || busboard_provides_z3(),
                                    cfg_.a4000 != 0 || busboard_provides_z3(),
                                    is_a500_series);
  }
  BridgeBoardCard& bridge() { return bridge_; }
  const BridgeBoardCard& bridge() const { return bridge_; }
  bool bridge_card_compatible(int card_id) const {
    const bool is_a500_only = !cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && cfg_.a2500 == 0 && !cfg_.a500_plus &&
                              !cfg_.a600 && !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 && cfg_.a3000 == 0 && cfg_.a4000 == 0;
    const bool is_a2000 = cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || busboard_provides_z2();
    return BridgeBoardCard::is_compatible(card_id, cfg_.a1000, is_a500_only, cfg_.a500_plus,
                                          cfg_.a600, cfg_.a1200 || cfg_.walker, is_a2000,
                                          cfg_.a3000 != 0 || busboard_provides_z3(),
                                          cfg_.a4000 != 0 || busboard_provides_z3(), cfg_.cdtv, cfg_.cd32);
  }
  MiscExpansionCard& misc_exp() { return misc_exp_; }
  const MiscExpansionCard& misc_exp() const { return misc_exp_; }
  bool misc_expansion_compatible(int card_id) const {
    const bool is_a500_only = !cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && cfg_.a2500 == 0 && !cfg_.a500_plus &&
                              !cfg_.a600 && !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 && cfg_.a3000 == 0 && cfg_.a4000 == 0;
    const bool is_a2000 = cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || busboard_provides_z2();
    return MiscExpansionCard::is_compatible(card_id, cfg_.a1000, is_a500_only, cfg_.a500_plus,
                                            cfg_.a600, cfg_.a1200 || cfg_.walker, is_a2000,
                                            cfg_.a3000 != 0 || busboard_provides_z3(),
                                            cfg_.a4000 != 0 || busboard_provides_z3(), cfg_.cdtv, cfg_.cd32);
  }
  AmigaSystemBoard& sys_board() { return sys_board_; }
  const AmigaSystemBoard& sys_board() const { return sys_board_; }
  bool system_board_compatible(int card_id) const {
    const bool is_a500_only = !cfg_.a1000 && !cfg_.a1500 && !cfg_.a2000 && cfg_.a2500 == 0 && !cfg_.a500_plus &&
                              !cfg_.a600 && !cfg_.a1200 && !cfg_.walker && !cfg_.cdtv && !cfg_.cd32 && cfg_.a3000 == 0 && cfg_.a4000 == 0;
    const bool is_a2000 = cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 || busboard_provides_z2();
    return AmigaSystemBoard::is_compatible(card_id, cfg_.a1000, is_a500_only, cfg_.a500_plus,
                                           cfg_.a600, cfg_.a1200 || cfg_.walker, is_a2000,
                                           cfg_.a3000 != 0 || busboard_provides_z3(),
                                           cfg_.a4000 != 0 || busboard_provides_z3(), cfg_.cdtv, cfg_.cd32);
  }
  bool serial_rx_available() const {
    return audio_exp_.midi_rx_available() || sys_board_.serial_rx_available() || misc_exp_.serial_rx_available();
  }
  bool serial_rx_pop(uint8_t& b) {
    if (sys_board_.serial_rx_available()) return sys_board_.serial_rx_pop(b);
    if (misc_exp_.serial_rx_available()) return misc_exp_.serial_rx_pop(b);
    return audio_exp_.midi_rx_pop(b);
  }
  bool accel_has_scsi() const {
    if ((cfg_.secondary_exp_flags & 0x01u) != 0 && (cfg_.a1200 || cfg_.walker)) return true;  // Phase 5 Blizzard SCSI Kit IV
    if ((cfg_.secondary_exp_flags & 0x02u) != 0 && (cfg_.a3000 != 0 || cfg_.a4000 != 0)) return true;  // Phase 5 CyberSCSI Mk-II
    if (misc_proc_.enabled()) {
      int mcid = misc_proc_.card_id();
      if (mcid == 41 || mcid == 44 || mcid == 61 || mcid == 63 || mcid == 76 ||
          mcid == 78 || mcid == 79 || mcid == 81 || mcid == 82 || mcid == 88 ||
          mcid == 97 || mcid == 100 || mcid == 101 || mcid == 102 || mcid == 103 ||
          mcid == 117 || mcid == 119 || mcid == 120 || mcid == 122 || mcid == 123 ||
          (mcid >= 125 && mcid <= 135) || (mcid >= 137 && mcid <= 139) ||
          mcid == 142 || mcid == 144 || mcid == 146 || mcid == 147 ||
          mcid == 152 || mcid == 153 || mcid == 156 || mcid == 158 ||
          mcid == 161 || (mcid >= 163 && mcid <= 166) || mcid == 168 || mcid == 169 ||
          (mcid >= 171 && mcid <= 173) || mcid == 175 ||
          mcid == 177 || mcid == 178 || mcid == 180 || mcid == 181 || mcid == 182 ||
          misc_proc_.is_pistorm()) {
        return true;
      }
    }
    if (cfg_.a1200 && cfg_.a1200_accel == 2) return true;  // Phase 5 Blizzard PPC Fast SCSI-II (blizzppc.device)
    if (micronik_z3i_active() && cfg_.micronik_z3i_scsi) return true;  // MicroniK A1200 Z-3i QLogic FAS216 (123.device)
    if (pci_bus_.enabled() && pci_bus_.info() && pci_bus_.info()->has_onboard_scsi && cfg_.micronik_z3i_scsi) return true;
    if (cfg_.a3000 != 0) {
      return cfg_.a3000_accel == 1 || cfg_.a3000_accel == 2 || cfg_.a3000_accel == 3 ||
             cfg_.a3000_accel == 7 || cfg_.a3000_accel == 8 || cfg_.a3000_accel == 9 ||
             cfg_.a3000_accel == 11;
    }
    if (cfg_.a4000 != 0) {
      return cfg_.a4000_accel == 3 || cfg_.a4000_accel == 4 || cfg_.a4000_accel == 5 ||
             cfg_.a4000_accel == 6 || cfg_.a4000_accel == 8 || cfg_.a4000_accel == 9 ||
             cfg_.a4000_accel == 10 || cfg_.a4000_accel == 11 || cfg_.a4000_accel == 15 ||
             cfg_.a4000_accel == 16 || cfg_.a4000_accel == 17 || cfg_.a4000_accel == 19;
    }
    return false;
  }
  bool scsi_hd_present(int slot) const {
    return (slot >= 0 && slot < 2) && gvp_.controller_present() && gvp_.target_attached(slot);
  }
  uint32_t scsi_hd_bytes(int slot) const {
    return (slot >= 0 && slot < 2 && gvp_.controller_present()) ? gvp_.target_bytes(slot) : 0;
  }
  const std::vector<uint8_t>& accel_rom() const { return accel_rom_; }
  bool rtc_active() const {
    if (ram_exp_.rtc_active() || misc_proc_.has_rtc() || misc_exp_.enables_rtc()) return true;
    if (cfg_.a1000 || cfg_.a600 || cfg_.a1200) return false;
    if (cfg_.a500_plus || cfg_.a1500 || cfg_.a2000 || cfg_.a2500 != 0 ||
        cfg_.a3000 != 0 || cfg_.a4000 != 0 || cfg_.cd32 || cfg_.cdtv || cfg_.walker) {
      return true;
    }
    return cfg_.a500_a562_rtc;
  }
  bool rtc_is_rp5c01a() const {
    return cfg_.a500_plus || cfg_.a3000 != 0 || cfg_.a4000 != 0 || cfg_.cd32 || cfg_.a2500 >= 2 || cfg_.walker;
  }
  std::string cpu_label() const;
  int cpu_mhz() const { return cfg_.cpu_mhz; }
  void set_cpu_mhz(int mhz);
  bool ntsc() const { return cfg_.ntsc; }
  bool is_pal() const { return chipset_.is_pal(); }
  void set_ntsc(bool on);
  int effective_agnus_model() const;
  int effective_denise_model() const;
  int effective_paula_model() const;
  int effective_gary_model() const;
  int effective_ramsey_model() const;
  int effective_dmac_model() const;
  int effective_buster_model() const;
  void set_chipset_models(int agnus, int denise, int paula, int gary = -1,
                          int ramsey = -1, int dmac = -1, int buster = -1);
  void apply_chipset_models();
  std::string active_agnus_name() const;
  std::string active_denise_name() const;
  std::string active_paula_name() const;
  std::string active_support_chips_summary() const;
  std::string chipset_summary() const;
  std::string autoconfig_boards_summary() const;

  // Amiga Memory Architecture & Region Properties (Chip RAM, Slow RAM, Zorro II Fast RAM,
  // Zorro III Fast RAM, Motherboard 32-Bit Ramsey Fast RAM, Accelerator Local 32/64-Bit CPU Fast RAM):
  static constexpr uint16_t kMemfPublic   = 0x0001u;
  static constexpr uint16_t kMemfChip     = 0x0002u;
  static constexpr uint16_t kMemfFast     = 0x0004u;
  static constexpr uint16_t kMemfLocal    = 0x0100u;
  static constexpr uint16_t kMemf24BitDma = 0x0200u;

  struct MemoryRegionProps {
    std::string name;
    uint32_t base_addr = 0;
    uint32_t size_kb = 0;
    int bus_width_bits = 16;
    double bus_clock_mhz = 7.09379;
    bool agnus_chip_dma = false;
    bool zorro2_24bit_dma = false;
    bool dma_32bit = false;
    bool agnus_contention = false;
    bool data_cacheable = false;
    bool burst_capable = false;
    uint16_t exec_attributes = 0;
    int exec_priority = 0;
  };
  uint32_t agnus_dma_mask() const;
  uint32_t large_ram_info() const;  // AAA register $DFF498
  void map_large_ram(uint32_t request);
  bool is_chip_dma_accessible(uint32_t addr) const;
  bool is_zorro2_dma_accessible(uint32_t addr) const;
  bool is_dma32_accessible(uint32_t addr);
  // Host memory behind n bytes of plain RAM, or null when they are not all in one RAM area.
  uint8_t* ram_span(uint32_t addr, size_t n);
  bool ram_copy(uint32_t addr, uint8_t* data, size_t n, bool to_amiga);
  void scsi_disk_transfer(int unit, uint32_t io);
  PcShare pc_share_;
  uint16_t pc_share_high_ = 0;  // of an address that is being written
  MemoryRegionProps memory_region_props(uint32_t addr) const;
  std::vector<MemoryRegionProps> active_memory_regions() const;
  std::string memory_architecture_summary() const;

  bool jit_speed() const { return cfg_.cpu_mhz == Config::kJit66 || cfg_.cpu_mhz == Config::kJitMax; }
  // Million instructions a second that the processor does when it is busy; 0 without translation.
  double jit_mips() const { return jit_speed() ? jit_mips_ : 0; }
  uint8_t* plain_page(uint32_t addr, bool write) override;
  int speed_mode() const { return cfg_.cpu_mhz >= 28 ? 2 : (cfg_.cpu_mhz >= 14 ? 1 : 0); }
  // Mono samples for the frame just completed, about 44.3 kHz (PAL) / 44.7 kHz (NTSC).
  const std::vector<int16_t>& audio() const { return audio_; }
  // The same frame as left/right pairs. Only Mary differs between the two sides.
  const std::vector<int16_t>& audio_stereo() const { return audio_stereo_; }
  double audio_sample_rate() const { return chipset_.audio_sample_rate(); }

  static std::vector<uint8_t> load_file(const std::string& path);

 private:
  bool overlay_on() const;
  uint8_t a1000_rom_read8(uint32_t addr) const;
  void refresh_cia_ports();
  void parallel_strobe();
  void service_printer(int eclocks);
  void service_keyboard(int eclocks);
  void install_boot_rom();
  void external_reset();
  void note(const std::string& s);
  void open_hd_images();
  std::string open_hd_image_noted(const std::string& path);
  uint8_t rtc_read(uint32_t addr) const;
  void rtc_write(uint32_t addr, uint8_t value);
  bool attach_ide(int slot, const std::string& path, bool ro);
  void reset_ide();
  bool gayle_irq() const {
    return ide_active() &&
           (((gayle_irq_ & gayle_inten_) != 0) || (pcmcia_.irq_pending() && (gayle_inten_ & 0x40) != 0));
  }
  void raise_ide_irq();
  uint32_t ide_current_lba() const;
  void ide_set_lba(uint32_t lba);
  void ide_load_sector();
  void ide_on_sector_read_done();
  void ide_on_sector_write_done();
  void ide_exec_cmd(uint8_t cmd);
  uint8_t gayle_read8(uint32_t addr);
  void gayle_write8(uint32_t addr, uint8_t value);
  uint16_t gayle_read16(uint32_t addr);
  void gayle_write16(uint32_t addr, uint16_t value);
  uint8_t a4000_ide_read8(uint32_t addr);
  void a4000_ide_write8(uint32_t addr, uint8_t value);
  uint16_t a4000_ide_read16(uint32_t addr);
  void a4000_ide_write16(uint32_t addr, uint16_t value);
  bool akiko_irq() const { return cfg_.cd32 && ((akiko_intreq_ & akiko_intena_) != 0); }
  void akiko_c2p_recompute();
  void akiko_exec_cd_cmd(uint16_t cmd);
  uint32_t akiko_joyport_state(int port) const;
  uint8_t akiko_read8(uint32_t addr);
  void akiko_write8(uint32_t addr, uint8_t value);
  uint16_t akiko_read16(uint32_t addr);
  void akiko_write16(uint32_t addr, uint16_t value);
  uint8_t toni_read8(uint32_t addr) const;
  void toni_write8(uint32_t addr, uint8_t value);
  uint8_t superio_read8(uint32_t addr);
  void superio_write8(uint32_t addr, uint8_t value);
  void advance_color_clocks(int ccks);
  void apply_agnus_contention(bool lock_chip_clock = true);
  void apply_zorro2_bus_timing();
  void apply_zorro3_bus_timing();
  void apply_ramsey_bus_timing();
  void apply_cia_sync();
  void setup_mmu_maprom();
  void update_cpu_speed();
  void build_board_name_table();
  void maybe_populate_showconfig_table(uint32_t addr);

  Config cfg_;
  uint8_t rtc_regs_[2][16]{};
  std::vector<uint8_t> cdtv_sram_;
  std::vector<uint8_t> cdtv_fmv_ram_;
  uint8_t cdtv_fmv_regs_[16]{};
  std::vector<uint8_t> cd32_fmv_rom_;
  uint8_t cd32_fmv_regs_[64]{};
  std::vector<uint8_t> cd32_nvram_;
  uint32_t akiko_intreq_ = 0;
  uint32_t akiko_intena_ = 0;
  uint32_t akiko_dma_addr_ = 0;
  uint32_t akiko_cd_lba_ = 0;
  uint32_t akiko_cd_count_ = 0;
  uint16_t akiko_cd_cmd_ = 0;
  uint32_t akiko_cfg_ = 0;
  // The driver of the A4091 polls its CD-ROM drive every three seconds and only notices a disc
  // after an empty drive, so a swapped disc goes in with a delay.
  static constexpr int kCdSwapFrames = 220;
  void run_cdrom_swap();
  CdRomImage cdrom_next_;
  int cdrom_empty_frames_ = kCdSwapFrames;
  bool akiko_disc_changed_ = false;
  bool akiko_audio_playing_ = false;
  int akiko_cd_led_frames_ = 0;
  uint16_t akiko_nvram_addr_ = 0;
  uint8_t akiko_i2c_lines_ = 0xC0;
  uint8_t akiko_i2c_dir_ = 0x00;
  uint8_t akiko_i2c_state_ = 0;
  uint8_t akiko_i2c_bit_ = 0;
  uint8_t akiko_i2c_shift_ = 0;
  uint8_t akiko_i2c_page_ = 0;
  uint8_t akiko_i2c_addr_ = 0;
  uint8_t akiko_i2c_rw_ = 0;
  uint8_t akiko_i2c_sda_out_ = 1;
  uint32_t akiko_c2p_in_[8]{};
  uint32_t akiko_c2p_out_[8]{};
  int akiko_c2p_widx_ = 0;
  int akiko_c2p_ridx_ = 0;
  struct IdeDrive {
    std::unique_ptr<DiskFile> disk;
    uint64_t bytes() const { return disk ? disk->size() : 0; }
    std::string path;
    bool ro = false;
    bool active = false;
    int led_frames = 0;
    uint16_t cyls = 0;
    uint8_t heads = 16;
    uint8_t spt = 32;
    uint8_t active_heads = 16;
    uint8_t active_spt = 32;
    uint8_t mult_count = 1;
    uint8_t scount = 1;
    uint8_t snum = 1;
    uint8_t clow = 0;
    uint8_t chigh = 0;
    uint8_t dhead = 0xA0;
    uint8_t status = 0x00;
    uint8_t error = 0x01;
  };
  IdeDrive ide_[2];
  int ide_drv_ = 0;
  uint8_t ide_features_ = 0;
  uint8_t ide_devctrl_ = 0;
  uint8_t ide_cmd_ = 0;
  uint32_t ide_lba_ = 0;
  uint32_t ide_sectors_left_ = 0;
  uint8_t ide_block_left_ = 0;
  uint8_t ide_buf_[512]{};
  int ide_pos_ = 0;
  int gayle_id_cnt_ = 0;
  uint8_t gayle_cs_ = 0;
  uint8_t gayle_irq_ = 0;
  uint8_t gayle_inten_ = 0;
  uint8_t gayle_cfg_ = 0;
  uint8_t gayle_id_byte_ = 0xD0;
  uint8_t board_name_rom_[0x800]{};
  uint32_t showconfig_patched_addr_ = 0;
  M68k cpu_;
  Chipset chipset_;
  AaaChipset aaa_;
  AaaPatchReport aaa_patch_;
  AaaDiskReport aaa_disk_;
  std::string hd_image_error_;
  Cia cia_a_;
  Cia cia_b_;
  Gvp gvp_;
  Floppy df_[4];
  bool df_enabled_[4]{true, true, false, false};
  std::vector<uint8_t> chip_;
  std::vector<uint8_t> slow_;
  std::vector<uint8_t> local_;
  std::vector<uint8_t> kick_;
  std::vector<uint8_t> a1000_boot_;
  std::vector<uint8_t> wcs_;
  bool wcs_locked_ = false;
  std::vector<uint8_t> ext_;
  std::vector<uint8_t> fallback_rom_;
  int mouse_x_ = 0;
  int mouse_y_ = 0;
  bool lmb_ = false;
  bool rmb_ = false;
  int joy_x_ = 0;
  int joy_y_ = 0;
  bool joy_fire_ = false;
  int joy0_x_ = 0;
  int joy0_y_ = 0;
  int e_cck_ = 0;
  int cck_accum_ = 0;
  int base_fast_div_ = 2;
  int fast_div_ = 2;
  int already_clocked_ = 0;
  bool in_cpu_step_ = false;
  bool custom_hi_pending_ = false;
  uint32_t custom_hi_off_ = 0;
  uint8_t custom_hi_ = 0;
  std::string log_;
  int faults_logged_ = 0;
  PrintSink* print_sink_ = nullptr;
  bool printer_busy_ = false;
  int acks_owed_ = 0;
  int ack_e_ = 0;
  uint32_t parallel_strobes_ = 0;
  uint32_t parallel_acks_ = 0;
  bool powered_ = true;
  bool boot_from_df0_ = false;
  bool chip_bus_ = false;
  int chip_accesses_ = 0;      // by the processor, since the instruction began
  // Translated code
  void run_jit(int ccks);
  uint64_t memory_map() const;  // changes when plain_page does
  void settle_jit_speed(double frame_seconds);
  uint64_t cck_total_ = 0;
  uint64_t jit_map_ = 0;
  double jit_mips_ = 110;
  int jit_units_ = 0;          // time that has not become a colour clock yet
  int jit_slow_steps_ = 0;     // one after another by the interpreter
  double jit_seconds_ = 0;
  uint64_t jit_done_ = 0;
  uint32_t jit_a4_ = 0;        // where a table of ShowConfig may be
  bool prev_any_motor_ = false;
  bool floppy_dma_seen_ = false;
  int floppy_turbo_frames_ = 0;
  int hd_turbo_frames_ = 0;
  int sound_frames_ = 0;  // more than 0 while something plays
  std::deque<uint8_t> key_queue_;
  int key_wait_e_ = 0;
  void audio_to_stereo();
  std::vector<int16_t> audio_;
  std::vector<int16_t> audio_stereo_;
  mutable std::vector<uint32_t> disp_fb_;
  mutable std::vector<uint32_t> disp_scratch_;
  mutable bool disp_dirty_ = true;
  bool mmu_maprom_active_ = false;
  uint32_t mmu_maprom_phys_ = 0;
  Pcmcia pcmcia_;
  std::vector<uint8_t> a3000_ram_;
  LargeRamBuffer z3_ram_;
  std::vector<uint8_t> walker_ram_;
  uint32_t walker_ram_base_ = 0x06000000u;
  uint32_t toni_sysctrl_ = 0x000000FFu;
  uint32_t toni_dramctrl_ = 0x00000000u;
  uint8_t superio_idx_ = 0;
  uint8_t superio_regs_[256]{};
  uint8_t superio_uart_[8]{};
  uint8_t superio_par_[8]{};
  uint8_t superio_fdc_[8]{};
  A3000Scsi a3000_scsi_;
  A2410Tiga tiga_;
  ScsiMoDrive mo_drive_;
  A2090Scsi a2090_;
  A2630Card a2630_;
  Zorro2RamCard z2_ram_;
  A2232Serial a2232_;
  Ppc604e ppc_;
  CyberVisionPpc cvppc_;
  RtgCard rtg_;
  NetworkCard net_;
  StorageCard scsi_exp_;
  RamCard ram_exp_;
  AudioCard audio_exp_;
  MiscProcCard misc_proc_;
  UsbIoCard usb_io_;
  BridgeBoardCard bridge_;
  MiscExpansionCard misc_exp_;
  AmigaSystemBoard sys_board_;
  PciBusBoard pci_bus_;
  RpiDirectConsole rpi_direct_;
  BsdSocketHost bsdsocket_;
  Pegasos2System pegasos2_;
  Sam460System sam460_;
  void update_saga_rtg_mode();
  uint32_t saga_plane_ptr_ = 0;
  uint16_t saga_vidmode_ = 0;
  uint16_t saga_modulo_ = 0;
  uint32_t saga_clut_latch_ = 0;
  uint16_t saga_hpixel_ = 0;
  uint16_t saga_vpixel_ = 0;
  uint16_t saga_timing_[8]{};
  uint16_t saga_spr_x_ = 0x3FFFu;
  uint16_t saga_spr_y_ = 0x3FFFu;
  uint32_t saga_spr_clut_[3]{0xFFFFFFFFu, 0xFF000000u, 0xFF888888u};
  uint32_t saga_spr_bits_[16]{};
  std::vector<uint8_t> accel_rom_;
  std::vector<uint32_t> debug_breakpoints_;
  uint32_t debug_temp_bp_ = 0;
  bool debug_temp_bp_active_ = false;
  bool debug_bp_hit_ = false;
  uint32_t debug_bp_hit_pc_ = 0;
  bool debug_skip_once_ = false;
  uint32_t debug_skip_pc_ = 0;
};

}  // namespace a500
