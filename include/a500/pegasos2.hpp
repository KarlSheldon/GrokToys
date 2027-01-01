#pragma once

#include "a500/print_sink.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace a500 {

// Clean-room emulation of the Genesi / bPlan Pegasos II PowerPC AmigaNG system:
// - CPU: IBM PowerPC 750CXe (G3 @ 600 MHz, PVR 0x00082314) or
//        Motorola/Freescale MPC7447 (G4 @ 1000 MHz + AltiVec, PVR 0x80020101)
// - Northbridge: Marvell Discovery II (MV64361, PCI 11AB:6460), 256/512/1024 MB DDR,
//                256 KB SRAM, dual PCI/AGP buses, built-in Gigabit Ethernet
// - Southbridge: VIA VT8231 (PCI 1106:8231) with dual 8259A PIC, 8254 PIT, MC146818 RTC,
//                i8042 PS/2 keyboard & mouse, 16550A COM1 serial (to/from file),
//                LPT1 printer (PrintSink), 82077AA FDC (single floppy),
//                dual ATA-100 IDE channels (4 HDD / CD-ROM / CD-RW drives), AC'97 audio, USB 1.1
// - Video: ATI Radeon 9200 / 9250 (RV280, PCI 1002:5961 / 1002:5960) on AGP (PCI Bus 0)
// - Expansion: 3 x 32-bit PCI slots on PCI Bus 1 + built-in Ethernet + host bsdsocket bridge
// - Firmware: IEEE 1275 SmartFirmware / Open Firmware console, device tree, RTAS, & ELF32-PPC loader
class Pegasos2System {
 public:
  static constexpr int kDefaultWidth = 800;
  static constexpr int kDefaultHeight = 600;

  static constexpr uint32_t kPvrG3_750CXe = 0x00082314u;  // IBM PowerPC 750CXe v3.1 (600 MHz)
  static constexpr uint32_t kPvrG4_7447   = 0x80020101u;  // Freescale MPC7447 v1.1 (1000 MHz, AltiVec)

  static constexpr uint32_t kMvRegBase   = 0xF1000000u;   // Marvell MV64361 internal registers (64 KB)
  static constexpr uint32_t kSramBase    = 0xF2000000u;   // MV64361 256 KB integrated SRAM
  static constexpr uint32_t kAgpMemBase  = 0x80000000u;   // PCI Bus 0 (AGP) memory window (Radeon VRAM)
  static constexpr uint32_t kAgpMmioBase = 0x88000000u;   // Radeon RV280 64 KB MMIO registers
  static constexpr uint32_t kPciMemBase  = 0xC0000000u;   // PCI Bus 1 memory window
  static constexpr uint32_t kPci0IoBase  = 0xFE000000u;   // PCI Bus 0 I/O window
  static constexpr uint32_t kPci1IoBase  = 0xFE010000u;   // PCI Bus 1 (ISA/VIA) I/O window
  static constexpr uint32_t kRomBase     = 0xFFF00000u;   // 512 KB SmartFirmware Flash ROM

  struct Config {
    bool g4 = false;                // false = G3 (IBM 750CXe 600 MHz), true = G4 (MPC7447 1000 MHz)
    int ram_mb = 256;               // 256, 512, or 1024 MB DDR (capped cleanly for host memory)
    bool radeon_9250 = false;       // false = Radeon 9200 (0x5961), true = Radeon 9250 (0x5960)
    std::string firmware_rom;       // Optional external pegasos2.rom (512 KB)
    std::string ide_path[4];        // 0=Pri Master, 1=Pri Slave, 2=Sec Master (CD), 3=Sec Slave
    bool ide_is_cd[4] = {false, false, true, false};
    std::string floppy_path;        // Single 3.5" floppy drive image
    std::string serial_out_file;    // COM1 serial output capture file
    std::string serial_in_file;     // COM1 serial input source file
    bool bsdsocket_bridge = true;   // Allow host TCP/IP bridge alongside MV64361/VIA Ethernet
  };

  struct PciDevice {
    uint8_t bus = 0;
    uint8_t dev = 0;
    uint8_t func = 0;
    uint16_t vendor_id = 0xFFFF;
    uint16_t device_id = 0xFFFF;
    uint32_t class_rev = 0;
    uint8_t header_type = 0;
    uint8_t irq_line = 0;
    uint8_t irq_pin = 0;
    uint32_t bar[6]{};
    uint32_t bar_size[6]{};
    uint8_t cfg[256]{};
    std::string name;
  };

  struct IdeDrive {
    bool present = false;
    bool is_atapi = false;
    std::string path;
    uint64_t size_bytes = 0;
    std::string model;
    uint8_t regs[8]{};
    uint8_t dev_ctrl = 0;
    std::vector<uint8_t> pio_buf;
    size_t pio_pos = 0;
    bool pio_write = false;
    uint32_t pending_lba = 0;
    uint32_t pending_count = 0;
  };

  struct PpcCpu {
    uint32_t gpr[32]{};
    double fpr[32]{};
    uint32_t vr[32][4]{};  // AltiVec 128-bit vector registers (G4 MPC7447)
    uint32_t pc = 0xFFF00100u;
    uint32_t lr = 0;
    uint32_t ctr = 0;
    uint32_t cr = 0;
    uint32_t xer = 0;
    uint32_t msr = 0x00000040u;  // IP=1 at reset
    uint32_t srr0 = 0;
    uint32_t srr1 = 0;
    uint32_t sprg[4]{};
    uint32_t dar = 0;
    uint32_t dsisr = 0;
    uint32_t sdr1 = 0;
    uint32_t ibat[8]{};
    uint32_t dbat[8]{};
    uint32_t sr[16]{};
    uint32_t hid0 = 0;
    uint32_t hid1 = 0;
    uint32_t l2cr = 0;
    uint32_t pvr = kPvrG3_750CXe;
    uint32_t dec = 0xFFFFFFFFu;
    uint64_t tb = 0;
    bool halted = false;
    bool running_elf = false;
    uint64_t insn_count = 0;
  };

  Pegasos2System();
  ~Pegasos2System();

  void reset(const Config& cfg, PrintSink* printer = nullptr);
  const Config& config() const { return cfg_; }
  const PpcCpu& cpu() const { return cpu_; }
  PpcCpu& cpu() { return cpu_; }

  bool is_g4() const { return cfg_.g4; }
  int cpu_mhz() const { return cfg_.g4 ? 1000 : 600; }
  std::string cpu_label() const;
  int ram_mb() const { return cfg_.ram_mb; }

  // Storage & media attach/eject (live)
  bool attach_ide(int unit, const std::string& path, bool is_cd);
  void eject_ide(int unit);
  const IdeDrive& ide_drive(int unit) const { return ide_[unit & 3]; }
  bool attach_floppy(const std::string& path);
  void eject_floppy();
  bool floppy_inserted() const { return floppy_inserted_; }
  const std::string& floppy_path() const { return floppy_path_; }

  // Serial (COM1) to/from file & Printer (LPT1)
  void set_serial_files(const std::string& out_file, const std::string& in_file);
  void set_printer(PrintSink* sink) { printer_ = sink; }
  void serial_write_byte(uint8_t b);
  bool serial_read_byte(uint8_t& b);
  void lpt_write_byte(uint8_t b);
  const std::string& serial_tx_log() const { return serial_tx_buf_; }

  // Host Keyboard & Mouse (PS/2 i8042 + Open Firmware console)
  void on_key_down(int vk_code);
  void on_char(char ch);
  void on_mouse_move(int x, int y);
  void on_mouse_click(int x, int y, bool left);

  // PCI & Bus inspection / access (for OS drivers & tests)
  uint32_t pci_read_config(uint8_t bus, uint8_t dev, uint8_t func, uint8_t reg, int size) const;
  void pci_write_config(uint8_t bus, uint8_t dev, uint8_t func, uint8_t reg, uint32_t val, int size);
  const std::vector<PciDevice>& pci_devices() const { return pci_devs_; }
  bool install_pci_slot_card(int slot_1_to_3, uint16_t vendor_id, uint16_t device_id,
                             uint32_t class_rev, const std::string& name);

  // Physical 32-bit PowerPC bus memory access
  uint8_t bus_read8(uint32_t phys) const;
  uint16_t bus_read16(uint32_t phys) const;
  uint32_t bus_read32(uint32_t phys) const;
  void bus_write8(uint32_t phys, uint8_t val);
  void bus_write16(uint32_t phys, uint16_t val);
  void bus_write32(uint32_t phys, uint32_t val);

  // Execution & Video Output (ATI Radeon 9200/9250 AGP)
  void run_frame();
  void step_cpu(int max_insns);
  bool exec_of_command(const std::string& cmd);
  bool boot_elf_from_memory(const std::vector<uint8_t>& elf, const std::string& boot_args = "");
  bool boot_from_cd_or_hd(const std::string& dev_spec, const std::string& file_path);

  int fb_width() const { return fb_w_; }
  int fb_height() const { return fb_h_; }
  const uint32_t* framebuffer() const;
  const std::vector<std::string>& console_lines() const { return console_lines_; }

 private:
  void init_pci_bus();
  void init_firmware_banner();
  void console_print(const std::string& line);
  void render_radeon_fb() const;
  void handle_of_client_call();
  void handle_rtas_call();
  uint32_t translate_ea(uint32_t ea) const;

  // Legacy ISA I/O ports (0x0000..0xFFFF via VIA VT8231)
  uint8_t isa_io_read8(uint16_t port) const;
  void isa_io_write8(uint16_t port, uint8_t val);
  uint16_t isa_io_read16(uint16_t port) const;
  void isa_io_write16(uint16_t port, uint16_t val);

  // IDE ATA-100 / ATAPI command processing
  void ide_exec_command(int ch, uint8_t cmd);
  void ide_identify(IdeDrive& drv, bool atapi);
  bool read_file_sectors(const std::string& path, uint64_t lba, uint32_t count,
                         uint32_t sector_size, std::vector<uint8_t>& out) const;
  bool write_file_sectors(const std::string& path, uint64_t lba, uint32_t count,
                          uint32_t sector_size, const uint8_t* data);

  Config cfg_;
  PpcCpu cpu_;
  PrintSink* printer_ = nullptr;

  // Host-backed system memory (32 MB working backing store mapped across configured DDR window,
  // plus 256 KB MV64361 SRAM, 512 KB SmartFirmware ROM, and 16 MB Radeon VRAM aperture)
  std::vector<uint8_t> ram_;
  std::vector<uint8_t> sram_;
  std::vector<uint8_t> rom_;
  std::vector<uint8_t> vram_;
  bool external_rom_loaded_ = false;

  // MV64361 Northbridge state
  uint32_t mv_pci0_cfg_addr_ = 0;
  uint32_t mv_pci1_cfg_addr_ = 0;
  uint32_t mv_irq_cause_lo_ = 0;
  uint32_t mv_irq_mask_lo_ = 0;
  uint32_t mv_eth_regs_[64]{};

  // PCI Bus 0 (AGP) + Bus 1 (VIA VT8231 + 3x PCI Slots + Ethernet)
  std::vector<PciDevice> pci_devs_;

  // ATI Radeon 9200 / 9250 (RV280) state
  bool radeon_gfx_active_ = false;
  int fb_w_ = kDefaultWidth;
  int fb_h_ = kDefaultHeight;
  int fb_bpp_ = 32;
  uint32_t radeon_crtc_offset_ = 0;
  uint32_t radeon_crtc_pitch_ = 800;
  uint32_t radeon_crtc_gen_cntl_ = 0;
  uint32_t radeon_clut_[256]{};
  uint8_t radeon_clut_idx_ = 0;

  // VIA VT8231 Southbridge peripherals
  IdeDrive ide_[4]{};
  int ide_sel_[2] = {0, 0};
  bool floppy_inserted_ = false;
  std::string floppy_path_;
  uint64_t floppy_size_ = 0;
  uint8_t fdc_dor_ = 0;
  uint8_t fdc_msr_ = 0x80;
  uint8_t rtc_index_ = 0;
  uint8_t rtc_cmos_[128]{};
  uint8_t pic_master_mask_ = 0xFF;
  uint8_t pic_slave_mask_ = 0xFF;
  uint8_t superio_idx_ = 0;
  uint8_t superio_regs_[256]{};
  std::vector<uint8_t> kbd_queue_;
  std::string serial_tx_buf_;
  std::string serial_rx_buf_;
  size_t serial_rx_pos_ = 0;
  uint8_t uart_lcr_ = 0x03;
  uint8_t uart_ier_ = 0;
  uint8_t uart_mcr_ = 0;
  uint8_t lpt_data_ = 0;
  uint8_t lpt_ctrl_ = 0;

  // SmartFirmware / Open Firmware interactive console & environment
  std::vector<std::string> console_lines_;
  std::string console_input_;
  std::vector<std::pair<std::string, std::string>> nvram_env_;
  int cursor_x_ = 400;
  int cursor_y_ = 300;
  int frame_count_ = 0;
  mutable bool fb_dirty_ = true;
  mutable std::vector<uint32_t> fb_;
};

}  // namespace a500
