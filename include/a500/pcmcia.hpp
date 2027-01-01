#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace a500 {

enum class PcmciaType {
  None = 0,
  Sram = 1,   // 1, 2, or 4 MB SRAM memory card at $600000..$9FFFFF
  Flash = 2,  // 1, 2, or 4 MB persistent Flash storage card at $600000..$9FFFFF
  Wifi = 3,   // Intersil Prism2 802.11b PCMCIA WiFi (Netgear MA401 / prism2.device)
};

// Amiga 600 / 600HD PCMCIA (PC Card) controller & card emulation.
// Supports SRAM (1/2/4 MB), persistent Flash (1/2/4 MB), and Intersil Prism2 WiFi
// bridged to the host network via Winsock2.
class Pcmcia {
 public:
  Pcmcia();
  ~Pcmcia();

  Pcmcia(const Pcmcia&) = delete;
  Pcmcia& operator=(const Pcmcia&) = delete;

  void configure(PcmciaType type, int size_mb, const std::string& flash_path, bool slot_enabled);
  void reset();

  bool card_present() const { return slot_enabled_ && type_ != PcmciaType::None; }
  bool slot_enabled() const { return slot_enabled_; }
  PcmciaType type() const { return type_; }
  int size_mb() const { return size_mb_; }
  const std::string& flash_path() const { return flash_path_; }

  bool irq_pending() const;
  void poll();
  bool save_flash();

  // $600000..$9FFFFF: Common Memory window (4 MB)
  uint8_t mem_read8(uint32_t offset);
  void mem_write8(uint32_t offset, uint8_t value);
  uint16_t mem_read16(uint32_t offset);
  void mem_write16(uint32_t offset, uint16_t value);

  // $A00000..$A1FFFF: Attribute Memory (CIS tuples + COR)
  uint8_t attr_read8(uint32_t offset);
  void attr_write8(uint32_t offset, uint8_t value);

  // $A20000..$A5FFFF: PCMCIA I/O Space (16-bit / 8-bit)
  uint8_t io_read8(uint32_t offset);
  void io_write8(uint32_t offset, uint8_t value);
  uint16_t io_read16(uint32_t offset);
  void io_write16(uint32_t offset, uint16_t value);

  // Inject an Ethernet II frame into the WiFi RX queue (used by host bridge & tests).
  void wifi_inject_rx(const uint8_t* frame, size_t len);
  size_t wifi_rx_queued() const { return wifi_rx_queue_.size(); }
  uint64_t wifi_tx_packets() const { return wifi_tx_packets_; }
  uint64_t wifi_rx_packets() const { return wifi_rx_packets_; }

 private:
  void build_cis();
  void wifi_reset();
  void wifi_close_sockets();
  void wifi_exec_cmd(uint16_t cmd);
  void wifi_bap_seek(int bap, uint16_t fid, uint16_t off);
  uint16_t wifi_bap_read16(int bap);
  void wifi_bap_write16(int bap, uint16_t val);
  void wifi_handle_tx_frame(const std::vector<uint8_t>& frame);
  void wifi_poll_sockets();

  PcmciaType type_ = PcmciaType::None;
  int size_mb_ = 2;
  std::string flash_path_;
  bool slot_enabled_ = true;
  bool flash_dirty_ = false;

  std::vector<uint8_t> mem_;
  std::vector<uint8_t> cis_;
  uint8_t flash_cmd_ = 0xFF;  // 0xFF = Read Array
  uint8_t cor_ = 0;

  // Intersil Prism2 (HFA384x) WiFi state
  uint16_t p2_cmd_ = 0;
  uint16_t p2_param_[3]{};
  uint16_t p2_status_ = 0;
  uint16_t p2_resp_[3]{};
  uint16_t p2_infofid_ = 0;
  uint16_t p2_rxfid_ = 0;
  uint16_t p2_allocfid_ = 0;
  uint16_t p2_txcomplfid_ = 0;
  uint16_t p2_swsupport0_ = 0;
  uint16_t p2_evstat_ = 0;
  uint16_t p2_inten_ = 0;
  uint16_t p2_select_[2]{};
  uint16_t p2_offset_[2]{};
  bool p2_enabled_ = false;
  uint16_t p2_next_fid_ = 0x0100;

  struct WifiFrame {
    uint16_t fid = 0;
    std::vector<uint8_t> data;
  };
  std::vector<WifiFrame> wifi_fids_;
  std::vector<std::vector<uint8_t>> wifi_rx_queue_;
  uint8_t mac_addr_[6]{0x00, 0x09, 0x5B, 0xA6, 0x00, 0x01};  // Netgear MA401 OUI
  std::string ssid_ = "AmigaNet";
  uint64_t wifi_tx_packets_ = 0;
  uint64_t wifi_rx_packets_ = 0;

  struct NatSocket;
  std::vector<NatSocket> nat_sockets_;
  bool wsa_ready_ = false;
};

}  // namespace a500
