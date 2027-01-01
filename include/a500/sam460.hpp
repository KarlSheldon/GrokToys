#pragma once

#include "a500/print_sink.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace a500 {

// Clean-room emulation of the AmigaOne 500 (ACube Systems Sam460ex / Sam460cr):
// - SoC: Applied Micro (AMCC) PowerPC 460EX (Book-E) @ 1.10 GHz or 1.15 GHz, 256 KB L2 cache
// - Memory: 2 GB DDR2 SDRAM
// - Bootloader: U-Boot (external u-boot-sam460.bin or built-in interactive U-Boot + ELF32-PPC/amigaboot.ub loader)
// - Graphics: Integrated Silicon Motion SM502 (64 MB VRAM) OR ATI Radeon HD 4650 (512 MB / 1 GB) on PCIe x4
// - Audio: Integrated 5.1 Realtek ALC655 (Sam460ex) OR Envy24HT PCIe x1 sound card (Sam460cr)
// - Slots: 1x PCIe x4 (x16 mech), 1x PCIe x1 (mutually exclusive with onboard SATA2), 1x 32-bit/33MHz 3.3V PCI
// - Storage: 500 GB primary HD backed by host folder "AmigaOne/" (reported as 500 GB / 976,773,168 sectors),
//            plus optional .hdf drives (hd1, hd2) & CD-ROM on PCI SATA Silicon Image SiI3512 or SiI3114
// - I/O: Integrated PPC460EX Gigabit Ethernet (+ bsdsocket bridge), 1x Serial UART (to/from file),
//        USB-to-Printer routed to standard PrintSink/PrintSpool, host keyboard & mouse
// - Target OS: AmigaOS 4.1 Final Edition (Sam460ex), MorphOS, PowerPC Linux
class Sam460System {
 public:
  static constexpr int kDefaultWidth = 800;
  static constexpr int kDefaultHeight = 600;

  static constexpr uint32_t kPvrPpc460ex    = 0x130218A4u;  // AMCC PowerPC 460EX Rev B
  static constexpr uint64_t kVirtual500Gb   = 500107862016ull;  // Exact 500 GB (976,773,168 * 512 B)
  static constexpr uint64_t kVirtual500Secs = 976773168ull;

  static constexpr uint32_t kSm502VramBase  = 0xC0000000u;
  static constexpr uint32_t kRadeonVramBase = 0x80000000u;
  static constexpr uint32_t kUart0Base      = 0xEF600300u;  // PPC460EX 16550A UART0
  static constexpr uint32_t kEmac0Base      = 0xEF600E00u;  // PPC460EX Gigabit EMAC0
  static constexpr uint32_t kUsbPrnBase     = 0xEF601000u;  // USB-to-Printer class bridge
  static constexpr uint32_t kUbootRomBase   = 0xFFF80000u;  // 512 KB U-Boot Flash ROM

  enum class GfxOption : int {
    Sm502_64MB = 0,       // Integrated Silicon Motion SM502 (64 MB VRAM)
    RadeonHD4650_512MB = 1,
    RadeonHD4650_1GB = 2,
  };

  enum class SataCard : int {
    SiI3512 = 0,  // Silicon Image SiI3512 (PCI 1095:3512, 2-port SATA)
    SiI3114 = 1,  // Silicon Image SiI3114 (PCI 1095:3114, 4-port SATA)
  };

  struct Config {
    bool is_cr = false;                 // false = Sam460ex (AmigaOne 500), true = Sam460cr
    int cpu_mhz = 1150;                 // 1100 MHz (1.10 GHz) or 1150 MHz (1.15 GHz)
    int ram_mb = 2048;                  // 2 GB DDR2 SDRAM
    int gfx_mode = 0;                   // 0 = SM502 64MB, 1 = Radeon HD 4650 512MB, 2 = Radeon HD 4650 1GB
    bool envy24ht_pcie1 = false;        // true = Envy24HT PCIe x1 sound card (disables onboard SATA2)
    int sata_pci_card = 0;              // 0 = SiI3512, 1 = SiI3114 on 32-bit/33MHz PCI slot
    std::string uboot_rom;              // Optional external u-boot-sam460.bin (512 KB)
    std::string host_hd_folder;         // Host folder "AmigaOne" reported as 500 GB HD0
    std::string hdf_hd1;                // Optional .hdf attached as HD1 on PCI SATA card
    std::string hdf_hd2;                // Optional .hdf attached as HD2 on PCI SATA card
    std::string cdrom_iso;              // Optional .iso CD/DVD (OS4.1 / MorphOS / Linux)
    std::string serial_out_file;        // UART0 serial output file
    std::string serial_in_file;         // UART0 serial input file
    bool bsdsocket_bridge = true;       // Host TCP/IP bridge alongside integrated Gigabit EMAC
  };

  struct PciDevice {
    uint8_t bus = 0;
    uint8_t dev = 0;
    uint8_t func = 0;
    uint16_t vendor_id = 0xFFFF;
    uint16_t device_id = 0xFFFF;
    uint32_t class_rev = 0;
    uint32_t bar[6]{};
    uint8_t cfg[256]{};
    std::string slot_label;
    std::string name;
  };

  struct Ppc460Cpu {
    uint32_t gpr[32]{};
    uint32_t pc = 0xFFFFFFFCu;
    uint32_t lr = 0;
    uint32_t ctr = 0;
    uint32_t cr = 0;
    uint32_t xer = 0;
    uint32_t msr = 0;
    uint32_t pvr = kPvrPpc460ex;
    uint64_t tb = 0;
    bool running_elf = false;
    bool halted = false;
    uint64_t insn_count = 0;
  };

  Sam460System();
  ~Sam460System();

  void reset(const Config& cfg, PrintSink* printer = nullptr);
  const Config& config() const { return cfg_; }
  const Ppc460Cpu& cpu() const { return cpu_; }

  bool is_cr() const { return cfg_.is_cr; }
  int cpu_mhz() const { return cfg_.cpu_mhz; }
  int ram_mb() const { return cfg_.ram_mb; }
  bool onboard_sata2_enabled() const { return !cfg_.is_cr && !cfg_.envy24ht_pcie1; }
  bool pcie_x1_enabled() const { return cfg_.is_cr || cfg_.envy24ht_pcie1; }
  uint64_t primary_hd_bytes() const { return kVirtual500Gb; }
  const std::string& host_hd_folder() const { return cfg_.host_hd_folder; }
  std::string cpu_label() const;
  std::string gfx_label() const;
  std::string audio_label() const;
  std::string sata_label() const;

  // Live media attach/eject
  bool attach_hdf(int slot_1_or_2, const std::string& path);
  void eject_hdf(int slot_1_or_2);
  bool attach_cdrom(const std::string& path);
  void eject_cdrom();

  // Serial UART0 (to/from file) & USB-to-Printer (PrintSink)
  void set_serial_files(const std::string& out_file, const std::string& in_file);
  void set_printer(PrintSink* sink) { printer_ = sink; }
  void serial_write_byte(uint8_t b);
  bool serial_read_byte(uint8_t& b);
  void usb_printer_write(uint8_t b);
  const std::string& serial_tx_log() const { return serial_tx_buf_; }

  // Host Keyboard & Mouse
  void on_key_down(int vk_code);
  void on_char(char ch);
  void on_mouse_move(int x, int y);
  void on_mouse_click(int x, int y, bool left);

  // PCI / PCIe enumeration & physical bus access
  uint32_t pci_read_config(uint8_t bus, uint8_t dev, uint8_t func, uint8_t reg, int size) const;
  const std::vector<PciDevice>& pci_devices() const { return pci_devs_; }
  uint8_t bus_read8(uint32_t phys) const;
  uint32_t bus_read32(uint32_t phys) const;
  void bus_write8(uint32_t phys, uint8_t val);
  void bus_write32(uint32_t phys, uint32_t val);

  // Execution & Video Output
  void run_frame();
  bool exec_uboot_command(const std::string& cmd);
  bool boot_elf_from_memory(const std::vector<uint8_t>& elf);
  int fb_width() const { return fb_w_; }
  int fb_height() const { return fb_h_; }
  const uint32_t* framebuffer() const;

 private:
  void init_pci_topology();
  void init_uboot_banner();
  void console_print(const std::string& line);
  void render_fb() const;

  Config cfg_;
  Ppc460Cpu cpu_;
  PrintSink* printer_ = nullptr;

  std::vector<uint8_t> ram_;   // 32 MB working RAM backing (reported as 2 GB DDR2)
  std::vector<uint8_t> rom_;   // 512 KB U-Boot Flash ROM
  std::vector<uint8_t> vram_;  // 16 MB VRAM working aperture (SM502 64MB / Radeon HD 4650 512MB/1GB)
  bool external_uboot_loaded_ = false;

  std::vector<PciDevice> pci_devs_;
  uint64_t hdf_size_[2]{};  // hd1, hd2 sizes on PCI SATA card
  uint64_t cd_size_ = 0;

  std::string serial_tx_buf_;
  std::string serial_rx_buf_;
  size_t serial_rx_pos_ = 0;

  std::vector<std::string> console_lines_;
  std::string console_input_;
  std::vector<std::pair<std::string, std::string>> uboot_env_;
  int fb_w_ = kDefaultWidth;
  int fb_h_ = kDefaultHeight;
  int cursor_x_ = 400;
  int cursor_y_ = 300;
  int frame_count_ = 0;
  mutable bool fb_dirty_ = true;
  mutable std::vector<uint32_t> fb_;
};

}  // namespace a500
