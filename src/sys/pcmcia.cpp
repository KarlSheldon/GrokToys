#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#endif

#include "a500/pcmcia.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace a500 {

namespace {

constexpr uint8_t kGwMac[6] = {0x02, 0x50, 0x52, 0x49, 0x53, 0x01};
constexpr uint32_t kClientIp = 0x0A00020Fu;  // 10.0.2.15
constexpr uint32_t kGwIp = 0x0A000202u;      // 10.0.2.2
constexpr uint32_t kDnsIp = 0x08080808u;     // 8.8.8.8

uint16_t rd16_be(const uint8_t* p) {
  return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

uint32_t rd32_be(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

void wr16_be(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v >> 8);
  p[1] = static_cast<uint8_t>(v);
}

void wr32_be(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v >> 24);
  p[1] = static_cast<uint8_t>(v >> 16);
  p[2] = static_cast<uint8_t>(v >> 8);
  p[3] = static_cast<uint8_t>(v);
}

uint16_t ip_checksum(const uint8_t* data, size_t len, uint32_t init = 0) {
  uint32_t sum = init;
  for (size_t i = 0; i + 1 < len; i += 2) {
    sum += rd16_be(data + i);
  }
  if (len & 1) sum += static_cast<uint32_t>(data[len - 1]) << 8;
  while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
  return static_cast<uint16_t>(~sum & 0xFFFFu);
}

uint16_t l4_checksum(uint32_t src_ip, uint32_t dst_ip, uint8_t proto, const uint8_t* payload, size_t len) {
  uint32_t sum = (src_ip >> 16) + (src_ip & 0xFFFFu) + (dst_ip >> 16) + (dst_ip & 0xFFFFu) +
                 static_cast<uint32_t>(proto) + static_cast<uint32_t>(len);
  return ip_checksum(payload, len, sum);
}

std::vector<uint8_t> build_eth_ipv4(const uint8_t* dst_mac, const uint8_t* src_mac,
                                    uint32_t src_ip, uint32_t dst_ip, uint8_t proto,
                                    const uint8_t* l4, size_t l4_len) {
  std::vector<uint8_t> pkt(14 + 20 + l4_len, 0);
  std::memcpy(pkt.data(), dst_mac, 6);
  std::memcpy(pkt.data() + 6, src_mac, 6);
  wr16_be(pkt.data() + 12, 0x0800u);
  uint8_t* ip = pkt.data() + 14;
  ip[0] = 0x45;
  wr16_be(ip + 2, static_cast<uint16_t>(20 + l4_len));
  wr16_be(ip + 4, 0x1234u);
  ip[8] = 64;
  ip[9] = proto;
  wr32_be(ip + 12, src_ip);
  wr32_be(ip + 16, dst_ip);
  wr16_be(ip + 10, ip_checksum(ip, 20));
  if (l4_len > 0) std::memcpy(ip + 20, l4, l4_len);
  return pkt;
}

}  // namespace

struct Pcmcia::NatSocket {
#ifdef _WIN32
  SOCKET sock = INVALID_SOCKET;
#else
  int sock = -1;
#endif
  uint8_t proto = 0;  // 6=TCP, 17=UDP
  uint32_t src_ip = 0;
  uint16_t src_port = 0;
  uint32_t dst_ip = 0;
  uint16_t dst_port = 0;
  uint32_t my_seq = 0x10000000u;
  uint32_t peer_ack = 0;
  bool tcp_connected = false;
  bool tcp_syn_sent = false;
};

Pcmcia::Pcmcia() {
#ifdef _WIN32
  WSADATA wsa{};
  wsa_ready_ = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
#endif
}

Pcmcia::~Pcmcia() {
  save_flash();
  wifi_close_sockets();
#ifdef _WIN32
  if (wsa_ready_) WSACleanup();
#endif
}

void Pcmcia::configure(PcmciaType type, int size_mb, const std::string& flash_path, bool slot_enabled) {
  if (type_ == PcmciaType::Flash && flash_dirty_) {
    save_flash();
  }
  wifi_close_sockets();

  type_ = type;
  if (size_mb != 1 && size_mb != 2 && size_mb != 4) size_mb = 2;
  size_mb_ = size_mb;
  flash_path_ = flash_path;
  slot_enabled_ = slot_enabled;
  flash_dirty_ = false;
  flash_cmd_ = 0xFF;

  if (type_ == PcmciaType::Sram) {
    mem_.assign(static_cast<size_t>(size_mb_) * 1024u * 1024u, 0);
  } else if (type_ == PcmciaType::Flash) {
    const size_t sz = static_cast<size_t>(size_mb_) * 1024u * 1024u;
    mem_.assign(sz, 0xFFu);
    if (!flash_path_.empty()) {
      std::ifstream in(flash_path_, std::ios::binary);
      if (in) {
        in.seekg(0, std::ios::end);
        std::streamoff len = in.tellg();
        in.seekg(0, std::ios::beg);
        if (len > 0) {
          size_t to_read = static_cast<size_t>(std::min<std::streamoff>(len, static_cast<std::streamoff>(sz)));
          in.read(reinterpret_cast<char*>(mem_.data()), static_cast<std::streamsize>(to_read));
        }
      }
    }
  } else {
    mem_.clear();
  }

  build_cis();
  reset();
}

void Pcmcia::reset() {
  cor_ = 0;
  flash_cmd_ = 0xFF;
  if (type_ == PcmciaType::Wifi) {
    wifi_reset();
  }
}

bool Pcmcia::save_flash() {
  if (type_ != PcmciaType::Flash || mem_.empty() || flash_path_.empty()) return false;
  std::error_code ec;
  auto parent = std::filesystem::path(flash_path_).parent_path();
  if (!parent.empty()) std::filesystem::create_directories(parent, ec);
  std::ofstream out(flash_path_, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  out.write(reinterpret_cast<const char*>(mem_.data()), static_cast<std::streamsize>(mem_.size()));
  if (!out.good()) return false;
  flash_dirty_ = false;
  return true;
}

void Pcmcia::build_cis() {
  cis_.clear();
  auto add_tuple = [&](uint8_t code, std::initializer_list<uint8_t> body) {
    cis_.push_back(code);
    cis_.push_back(static_cast<uint8_t>(body.size()));
    for (uint8_t b : body) cis_.push_back(b);
  };

  if (type_ == PcmciaType::Sram) {
    uint8_t sz_code = (size_mb_ == 1) ? 0x05u : (size_mb_ == 2) ? 0x06u : 0x07u;
    // CISTPL_DEVICE: SRAM (0x62), size units
    add_tuple(0x01, {0x62, sz_code, 0xFF});
    // CISTPL_VERS_1
    cis_.push_back(0x15);
    const char v[] = "\x04\x01Amiga\0PCMCIA SRAM\0\0";
    cis_.push_back(sizeof(v) - 1);
    cis_.insert(cis_.end(), v, v + sizeof(v) - 1);
    cis_.push_back(0xFF);
  } else if (type_ == PcmciaType::Flash) {
    uint8_t sz_code = (size_mb_ == 1) ? 0x05u : (size_mb_ == 2) ? 0x06u : 0x07u;
    // CISTPL_DEVICE: FLASH (0x52)
    add_tuple(0x01, {0x52, sz_code, 0xFF});
    // CISTPL_VERS_1
    cis_.push_back(0x15);
    const char v[] = "\x04\x01Amiga\0PCMCIA Flash\0\0";
    cis_.push_back(sizeof(v) - 1);
    cis_.insert(cis_.end(), v, v + sizeof(v) - 1);
    cis_.push_back(0xFF);
  } else if (type_ == PcmciaType::Wifi) {
    // CISTPL_VERS_1: Intersil HFA384x/IEEE (compatible with prism2.device)
    cis_.push_back(0x15);
    const char v[] = "\x04\x01INTERSIL\0HFA384x/IEEE\0Version 01.02\0\0";
    cis_.push_back(sizeof(v) - 1);
    cis_.insert(cis_.end(), v, v + sizeof(v) - 1);
    // CISTPL_MANFID: 0x0156 (Intersil), card 0x0002
    add_tuple(0x20, {0x56, 0x01, 0x02, 0x00});
    // CISTPL_FUNCID: Network adapter (0x06)
    add_tuple(0x21, {0x06, 0x00});
    // CISTPL_CONFIG: TPCC_SZ=1, TPCC_LAST=1, TPCC_RADR=$03E0, TPCC_RMSK=0x01
    add_tuple(0x1A, {0x01, 0x01, 0xE0, 0x03, 0x01});
    // CISTPL_CFTABLE_ENTRY: index=0x01, default, I/O 16-bit 64-byte window
    add_tuple(0x1B, {0xC1, 0x41, 0x99, 0x55, 0x6A, 0x36});
    cis_.push_back(0xFF);
  }
}

bool Pcmcia::irq_pending() const {
  if (!card_present() || type_ != PcmciaType::Wifi) return false;
  return (p2_evstat_ & p2_inten_) != 0;
}

void Pcmcia::poll() {
  if (!card_present() || type_ != PcmciaType::Wifi) return;
  wifi_poll_sockets();
}

uint8_t Pcmcia::mem_read8(uint32_t offset) {
  if (!card_present() || mem_.empty()) return 0xFF;
  if (type_ == PcmciaType::Flash) {
    if (flash_cmd_ == 0x90u) {
      if ((offset & 0x3u) == 0) return 0x89u;  // Intel Manufacturer ID
      if ((offset & 0x3u) == 1 || (offset & 0x3u) == 2) return 0xA2u;  // 28F008/016 Device ID
      return 0x00u;
    }
    if (flash_cmd_ == 0x70u) return 0x80u;  // Ready status
  }
  if (offset < mem_.size()) return mem_[offset];
  return 0xFF;
}

void Pcmcia::mem_write8(uint32_t offset, uint8_t value) {
  if (!card_present() || mem_.empty()) return;
  if (type_ == PcmciaType::Sram) {
    if (offset < mem_.size()) mem_[offset] = value;
    return;
  }
  if (type_ == PcmciaType::Flash) {
    if (flash_cmd_ == 0x40u || flash_cmd_ == 0x10u) {
      if (offset < mem_.size()) {
        mem_[offset] = value;
        flash_dirty_ = true;
      }
      flash_cmd_ = 0xFF;
      return;
    }
    if (flash_cmd_ == 0x20u && value == 0xD0u) {
      uint32_t blk = offset & ~0xFFFFu;
      uint32_t end = std::min<uint32_t>(blk + 0x10000u, static_cast<uint32_t>(mem_.size()));
      for (uint32_t i = blk; i < end; ++i) mem_[i] = 0xFFu;
      flash_dirty_ = true;
      flash_cmd_ = 0xFF;
      return;
    }
    if (value == 0xFFu || value == 0x90u || value == 0x70u || value == 0x40u || value == 0x10u || value == 0x20u) {
      flash_cmd_ = value;
      if (value == 0xFFu) return;
      return;
    }
    if (offset < mem_.size()) {
      mem_[offset] = value;
      flash_dirty_ = true;
    }
  }
}

uint16_t Pcmcia::mem_read16(uint32_t offset) {
  return static_cast<uint16_t>((static_cast<uint16_t>(mem_read8(offset)) << 8) | mem_read8(offset + 1));
}

void Pcmcia::mem_write16(uint32_t offset, uint16_t value) {
  mem_write8(offset, static_cast<uint8_t>(value >> 8));
  mem_write8(offset + 1, static_cast<uint8_t>(value));
}

uint8_t Pcmcia::attr_read8(uint32_t offset) {
  if (!card_present()) return 0xFF;
  if (offset == 0x07C0u || offset == 0x03E0u) return cor_;
  // Amiga Gayle maps PCMCIA Attribute Memory bytes at even addresses ($A00000, $A00002, ...)
  if ((offset & 1u) == 0) {
    uint32_t idx = offset >> 1;
    if (idx < cis_.size()) return cis_[idx];
  }
  return 0xFF;
}

void Pcmcia::attr_write8(uint32_t offset, uint8_t value) {
  if (!card_present()) return;
  if (offset == 0x07C0u || offset == 0x03E0u) {
    if (value & 0x80u) {
      reset();
    } else {
      cor_ = value;
    }
  }
}

uint8_t Pcmcia::io_read8(uint32_t offset) {
  uint16_t w = io_read16(offset & ~1u);
  return (offset & 1u) ? static_cast<uint8_t>(w >> 8) : static_cast<uint8_t>(w & 0xFFu);
}

void Pcmcia::io_write8(uint32_t offset, uint8_t value) {
  uint16_t cur = io_read16(offset & ~1u);
  uint16_t w = (offset & 1u) ? static_cast<uint16_t>((cur & 0x00FFu) | (static_cast<uint16_t>(value) << 8))
                             : static_cast<uint16_t>((cur & 0xFF00u) | value);
  io_write16(offset & ~1u, w);
}

uint16_t Pcmcia::io_read16(uint32_t offset) {
  if (!card_present() || type_ != PcmciaType::Wifi) return 0xFFFF;
  uint32_t reg = offset & 0x3Eu;
  switch (reg) {
    case 0x00: return p2_cmd_;
    case 0x02: return p2_param_[0];
    case 0x04: return p2_param_[1];
    case 0x06: return p2_param_[2];
    case 0x08: return p2_status_;
    case 0x0A: return p2_resp_[0];
    case 0x0C: return p2_resp_[1];
    case 0x0E: return p2_resp_[2];
    case 0x10: return p2_infofid_;
    case 0x12: return p2_rxfid_;
    case 0x14: return p2_allocfid_;
    case 0x16: return p2_txcomplfid_;
    case 0x18: return p2_select_[0];
    case 0x1A: return p2_select_[1];
    case 0x1C: return p2_offset_[0];
    case 0x1E: return p2_offset_[1];
    case 0x20: return wifi_bap_read16(0);
    case 0x22: return wifi_bap_read16(1);
    case 0x28: return p2_swsupport0_;
    case 0x30: return p2_evstat_;
    case 0x32: return p2_inten_;
    default: return 0x0000;
  }
}

void Pcmcia::io_write16(uint32_t offset, uint16_t value) {
  if (!card_present() || type_ != PcmciaType::Wifi) return;
  uint32_t reg = offset & 0x3Eu;
  switch (reg) {
    case 0x00: wifi_exec_cmd(value); break;
    case 0x02: p2_param_[0] = value; break;
    case 0x04: p2_param_[1] = value; break;
    case 0x06: p2_param_[2] = value; break;
    case 0x18: wifi_bap_seek(0, value, p2_offset_[0]); break;
    case 0x1A: wifi_bap_seek(1, value, p2_offset_[1]); break;
    case 0x1C: wifi_bap_seek(0, p2_select_[0], value & 0x0FFEu); break;
    case 0x1E: wifi_bap_seek(1, p2_select_[1], value & 0x0FFEu); break;
    case 0x20: wifi_bap_write16(0, value); break;
    case 0x22: wifi_bap_write16(1, value); break;
    case 0x28: p2_swsupport0_ = value; break;
    case 0x32: p2_inten_ = value; break;
    case 0x34: p2_evstat_ &= static_cast<uint16_t>(~value); break;  // EVACK
    default: break;
  }
}

void Pcmcia::wifi_reset() {
  wifi_close_sockets();
  p2_cmd_ = 0;
  p2_status_ = 0;
  p2_resp_[0] = p2_resp_[1] = p2_resp_[2] = 0;
  p2_param_[0] = p2_param_[1] = p2_param_[2] = 0;
  p2_infofid_ = 0;
  p2_rxfid_ = 0;
  p2_allocfid_ = 0;
  p2_txcomplfid_ = 0;
  p2_swsupport0_ = 0;
  p2_evstat_ = 0;
  p2_inten_ = 0;
  p2_select_[0] = p2_select_[1] = 0;
  p2_offset_[0] = p2_offset_[1] = 0;
  p2_enabled_ = false;
  p2_next_fid_ = 0x0100;
  wifi_fids_.clear();
  wifi_rx_queue_.clear();
}

void Pcmcia::wifi_close_sockets() {
  for (auto& ns : nat_sockets_) {
#ifdef _WIN32
    if (ns.sock != INVALID_SOCKET) closesocket(ns.sock);
#endif
  }
  nat_sockets_.clear();
}

void Pcmcia::wifi_exec_cmd(uint16_t cmd) {
  p2_cmd_ = cmd;
  uint16_t op = cmd & 0x003Fu;
  p2_status_ = static_cast<uint16_t>(op);
  p2_resp_[0] = p2_resp_[1] = p2_resp_[2] = 0;

  switch (op) {
    case 0x00:  // INIT
      p2_enabled_ = false;
      wifi_fids_.clear();
      p2_evstat_ |= 0x0010u;  // EV_CMD
      break;
    case 0x01:  // ENABLE MAC
      p2_enabled_ = true;
      p2_evstat_ |= 0x0010u;
      break;
    case 0x02:  // DISABLE MAC
      p2_enabled_ = false;
      p2_evstat_ |= 0x0010u;
      break;
    case 0x0A: {  // ALLOC TX buffer
      uint16_t sz = std::max<uint16_t>(64, std::min<uint16_t>(2048, p2_param_[0]));
      uint16_t fid = p2_next_fid_++;
      if (p2_next_fid_ >= 0x0F00u) p2_next_fid_ = 0x0100u;
      wifi_fids_.push_back({fid, std::vector<uint8_t>(sz, 0)});
      p2_allocfid_ = fid;
      p2_evstat_ |= 0x0018u;  // EV_CMD | EV_ALLOC
      break;
    }
    case 0x0B: {  // TRANSMIT
      uint16_t fid = p2_param_[0];
      std::vector<uint8_t> tx_data;
      bool found = false;
      for (auto it = wifi_fids_.begin(); it != wifi_fids_.end(); ++it) {
        if (it->fid == fid) {
          tx_data = std::move(it->data);
          wifi_fids_.erase(it);
          found = true;
          break;
        }
      }
      if (found) wifi_handle_tx_frame(tx_data);
      p2_txcomplfid_ = fid;
      p2_evstat_ |= 0x0012u;  // EV_CMD | EV_TX
      break;
    }
    case 0x21: {  // ACCESS RID
      bool write = (cmd & 0x0100u) != 0;
      uint16_t rid = p2_param_[0];
      if (!write) {
        std::vector<uint8_t> buf;
        if (rid == 0xFC01u) {  // Own MAC address (2-byte len + 2-byte rid + 6-byte MAC)
          buf = {0x04, 0x00, 0x01, 0xFC, mac_addr_[0], mac_addr_[1], mac_addr_[2],
                 mac_addr_[3], mac_addr_[4], mac_addr_[5]};
        } else if (rid == 0xFD40u) {  // Link status (1 = connected)
          buf = {0x02, 0x00, 0x40, 0xFD, 0x01, 0x00};
        } else if (rid == 0xFD43u || rid == 0xFD44u) {  // Firmware / Station ID
          buf = {0x04, 0x00, static_cast<uint8_t>(rid), static_cast<uint8_t>(rid >> 8),
                 0x01, 0x00, 0x04, 0x00, 0x02, 0x00};
        } else {
          buf = {0x02, 0x00, static_cast<uint8_t>(rid), static_cast<uint8_t>(rid >> 8), 0x00, 0x00};
        }
        wifi_fids_.erase(
            std::remove_if(wifi_fids_.begin(), wifi_fids_.end(), [&](const WifiFrame& f) { return f.fid == rid; }),
            wifi_fids_.end());
        wifi_fids_.push_back({rid, std::move(buf)});
      }
      p2_evstat_ |= 0x0010u;  // EV_CMD
      break;
    }
    default:
      p2_evstat_ |= 0x0010u;
      break;
  }
}

void Pcmcia::wifi_bap_seek(int bap, uint16_t fid, uint16_t off) {
  p2_select_[bap] = fid;
  p2_offset_[bap] = off;
}

uint16_t Pcmcia::wifi_bap_read16(int bap) {
  uint16_t fid = p2_select_[bap];
  uint16_t off = p2_offset_[bap];
  p2_offset_[bap] += 2;
  for (const auto& f : wifi_fids_) {
    if (f.fid == fid) {
      uint8_t lo = (off < f.data.size()) ? f.data[off] : 0;
      uint8_t hi = (off + 1 < f.data.size()) ? f.data[off + 1] : 0;
      return static_cast<uint16_t>(lo | (static_cast<uint16_t>(hi) << 8));
    }
  }
  return 0;
}

void Pcmcia::wifi_bap_write16(int bap, uint16_t val) {
  uint16_t fid = p2_select_[bap];
  uint16_t off = p2_offset_[bap];
  p2_offset_[bap] += 2;
  for (auto& f : wifi_fids_) {
    if (f.fid == fid) {
      if (off + 1 >= f.data.size()) f.data.resize(off + 2, 0);
      f.data[off] = static_cast<uint8_t>(val & 0xFFu);
      f.data[off + 1] = static_cast<uint8_t>(val >> 8);
      return;
    }
  }
}

void Pcmcia::wifi_inject_rx(const uint8_t* frame, size_t len) {
  if (!frame || len < 14) return;
  wifi_rx_queue_.emplace_back(frame, frame + len);
  ++wifi_rx_packets_;
  // Promote first queued frame into p2_rxfid_ if none active
  if (p2_rxfid_ == 0 && !wifi_rx_queue_.empty()) {
    uint16_t fid = p2_next_fid_++;
    if (p2_next_fid_ >= 0x0F00u) p2_next_fid_ = 0x0100u;
    wifi_fids_.push_back({fid, std::move(wifi_rx_queue_.front())});
    wifi_rx_queue_.erase(wifi_rx_queue_.begin());
    p2_rxfid_ = fid;
    p2_evstat_ |= 0x0001u;  // EV_RX
  }
}

void Pcmcia::wifi_handle_tx_frame(const std::vector<uint8_t>& frame) {
  // Accept raw Ethernet II frames (14-byte header) or Prism2 TX descriptor (60-byte header + Ethernet II)
  const uint8_t* eth = frame.data();
  size_t len = frame.size();
  if (len >= 60 + 14 && (rd16_be(eth + 12) != 0x0800u && rd16_be(eth + 12) != 0x0806u)) {
    eth += 60;
    len -= 60;
  }
  if (len < 14) return;
  ++wifi_tx_packets_;

  uint16_t ethertype = rd16_be(eth + 12);
  if (ethertype == 0x0806u && len >= 42) {
    // ARP request -> reply for gateway 10.0.2.2
    uint16_t op = rd16_be(eth + 20);
    uint32_t tpa = rd32_be(eth + 38);
    if (op == 1 && (tpa == kGwIp || tpa == kDnsIp)) {
      uint8_t rep[42]{};
      std::memcpy(rep, eth + 6, 6);
      std::memcpy(rep + 6, kGwMac, 6);
      wr16_be(rep + 12, 0x0806u);
      wr16_be(rep + 14, 1);
      wr16_be(rep + 16, 0x0800u);
      rep[18] = 6;
      rep[19] = 4;
      wr16_be(rep + 20, 2);  // ARP Reply
      std::memcpy(rep + 22, kGwMac, 6);
      wr32_be(rep + 28, tpa);
      std::memcpy(rep + 32, eth + 6, 6);
      std::memcpy(rep + 38, eth + 28, 4);
      wifi_inject_rx(rep, sizeof(rep));
    }
    return;
  }

  if (ethertype != 0x0800u || len < 34) return;
  const uint8_t* ip = eth + 14;
  size_t ihl = static_cast<size_t>(ip[0] & 0x0Fu) * 4u;
  if (ihl < 20 || 14 + ihl > len) return;
  uint8_t proto = ip[9];
  uint32_t src_ip = rd32_be(ip + 12);
  uint32_t dst_ip = rd32_be(ip + 16);
  const uint8_t* l4 = ip + ihl;
  size_t l4_len = std::min<size_t>(len - 14 - ihl, rd16_be(ip + 2) - ihl);

  // ICMP Echo Request to virtual gateway 10.0.2.2
  if (proto == 1 && dst_ip == kGwIp && l4_len >= 8 && l4[0] == 8) {
    std::vector<uint8_t> icmp(l4, l4 + l4_len);
    icmp[0] = 0;  // Echo Reply
    icmp[2] = icmp[3] = 0;
    wr16_be(icmp.data() + 2, ip_checksum(icmp.data(), icmp.size()));
    auto pkt = build_eth_ipv4(eth + 6, kGwMac, kGwIp, src_ip, 1, icmp.data(), icmp.size());
    wifi_inject_rx(pkt.data(), pkt.size());
    return;
  }

  // UDP
  if (proto == 17 && l4_len >= 8) {
    uint16_t sport = rd16_be(l4);
    uint16_t dport = rd16_be(l4 + 2);
    const uint8_t* payload = l4 + 8;
    size_t plen = l4_len - 8;

    // Built-in DHCP server (UDP 68 -> 67)
    if (dport == 67 && plen >= 240 && payload[0] == 1) {
      uint8_t msg_type = 0;
      for (size_t o = 240; o < plen;) {
        uint8_t opt = payload[o++];
        if (opt == 0xFF) break;
        if (opt == 0) continue;
        if (o >= plen) break;
        uint8_t olen = payload[o++];
        if (opt == 53 && olen >= 1 && o < plen) msg_type = payload[o];
        o += olen;
      }
      if (msg_type == 1 || msg_type == 3) {  // DISCOVER or REQUEST
        std::vector<uint8_t> dhcp(300, 0);
        dhcp[0] = 2;  // BOOTREPLY
        dhcp[1] = 1;
        dhcp[2] = 6;
        std::memcpy(dhcp.data() + 4, payload + 4, 4);    // xid
        wr32_be(dhcp.data() + 16, kClientIp);             // yiaddr 10.0.2.15
        wr32_be(dhcp.data() + 20, kGwIp);                 // siaddr 10.0.2.2
        std::memcpy(dhcp.data() + 28, payload + 28, 16);  // chaddr
        dhcp[236] = 99; dhcp[237] = 130; dhcp[238] = 83; dhcp[239] = 99;
        size_t o = 240;
        dhcp[o++] = 53; dhcp[o++] = 1; dhcp[o++] = (msg_type == 1) ? 2 : 5;  // OFFER / ACK
        dhcp[o++] = 54; dhcp[o++] = 4; wr32_be(dhcp.data() + o, kGwIp); o += 4;
        dhcp[o++] = 1;  dhcp[o++] = 4; wr32_be(dhcp.data() + o, 0xFFFFFF00u); o += 4;
        dhcp[o++] = 3;  dhcp[o++] = 4; wr32_be(dhcp.data() + o, kGwIp); o += 4;
        dhcp[o++] = 6;  dhcp[o++] = 4; wr32_be(dhcp.data() + o, kDnsIp); o += 4;
        dhcp[o++] = 0xFF;
        std::vector<uint8_t> udp(8 + dhcp.size(), 0);
        wr16_be(udp.data(), 67);
        wr16_be(udp.data() + 2, 68);
        wr16_be(udp.data() + 4, static_cast<uint16_t>(udp.size()));
        std::memcpy(udp.data() + 8, dhcp.data(), dhcp.size());
        wr16_be(udp.data() + 6, l4_checksum(kGwIp, kClientIp, 17, udp.data(), udp.size()));
        auto pkt = build_eth_ipv4(eth + 6, kGwMac, kGwIp, kClientIp, 17, udp.data(), udp.size());
        wifi_inject_rx(pkt.data(), pkt.size());
      }
      return;
    }

#ifdef _WIN32
    if (!wsa_ready_) return;
    NatSocket* ns = nullptr;
    for (auto& s : nat_sockets_) {
      if (s.proto == 17 && s.src_port == sport && s.dst_ip == dst_ip && s.dst_port == dport) {
        ns = &s;
        break;
      }
    }
    if (!ns && nat_sockets_.size() < 32) {
      SOCKET sk = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
      if (sk != INVALID_SOCKET) {
        u_long nb = 1;
        ioctlsocket(sk, FIONBIO, &nb);
        NatSocket entry;
        entry.sock = sk;
        entry.proto = 17;
        entry.src_ip = src_ip;
        entry.src_port = sport;
        entry.dst_ip = dst_ip;
        entry.dst_port = dport;
        nat_sockets_.push_back(entry);
        ns = &nat_sockets_.back();
      }
    }
    if (ns && ns->sock != INVALID_SOCKET) {
      sockaddr_in sa{};
      sa.sin_family = AF_INET;
      sa.sin_port = htons(dport);
      sa.sin_addr.s_addr = htonl(dst_ip);
      sendto(ns->sock, reinterpret_cast<const char*>(payload), static_cast<int>(plen), 0,
             reinterpret_cast<const sockaddr*>(&sa), sizeof(sa));
    }
#endif
    return;
  }

  // TCP
#ifdef _WIN32
  if (proto == 6 && l4_len >= 20 && wsa_ready_) {
    uint16_t sport = rd16_be(l4);
    uint16_t dport = rd16_be(l4 + 2);
    uint32_t seq = rd32_be(l4 + 4);
    uint8_t doff = static_cast<uint8_t>((l4[12] >> 4) * 4);
    uint8_t flags = l4[13];
    if (doff < 20 || doff > l4_len) return;
    const uint8_t* payload = l4 + doff;
    size_t plen = l4_len - doff;

    auto send_tcp_reply = [&](NatSocket& s, uint8_t rflags, const uint8_t* data, size_t dlen) {
      std::vector<uint8_t> tcp(20 + dlen, 0);
      wr16_be(tcp.data(), s.dst_port);
      wr16_be(tcp.data() + 2, s.src_port);
      wr32_be(tcp.data() + 4, s.my_seq);
      wr32_be(tcp.data() + 8, s.peer_ack);
      tcp[12] = 0x50;
      tcp[13] = rflags;
      wr16_be(tcp.data() + 14, 8192);
      if (dlen > 0) std::memcpy(tcp.data() + 20, data, dlen);
      wr16_be(tcp.data() + 16, l4_checksum(s.dst_ip, s.src_ip, 6, tcp.data(), tcp.size()));
      auto pkt = build_eth_ipv4(mac_addr_, kGwMac, s.dst_ip, s.src_ip, 6, tcp.data(), tcp.size());
      wifi_inject_rx(pkt.data(), pkt.size());
      s.my_seq += static_cast<uint32_t>(dlen) + ((rflags & 0x03u) ? 1u : 0u);
    };

    NatSocket* ns = nullptr;
    for (auto& s : nat_sockets_) {
      if (s.proto == 6 && s.src_port == sport && s.dst_ip == dst_ip && s.dst_port == dport) {
        ns = &s;
        break;
      }
    }
    if ((flags & 0x02u) && !ns && nat_sockets_.size() < 32) {  // SYN
      SOCKET sk = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
      if (sk != INVALID_SOCKET) {
        u_long nb = 1;
        ioctlsocket(sk, FIONBIO, &nb);
        sockaddr_in sa{};
        sa.sin_family = AF_INET;
        sa.sin_port = htons(dport);
        sa.sin_addr.s_addr = htonl(dst_ip);
        connect(sk, reinterpret_cast<const sockaddr*>(&sa), sizeof(sa));
        NatSocket entry;
        entry.sock = sk;
        entry.proto = 6;
        entry.src_ip = src_ip;
        entry.src_port = sport;
        entry.dst_ip = dst_ip;
        entry.dst_port = dport;
        entry.peer_ack = seq + 1;
        entry.tcp_syn_sent = true;
        nat_sockets_.push_back(entry);
      }
      return;
    }
    if (ns && ns->sock != INVALID_SOCKET) {
      if (flags & 0x04u) {  // RST
        closesocket(ns->sock);
        ns->sock = INVALID_SOCKET;
        return;
      }
      if (plen > 0) {
        send(ns->sock, reinterpret_cast<const char*>(payload), static_cast<int>(plen), 0);
        ns->peer_ack += static_cast<uint32_t>(plen);
        send_tcp_reply(*ns, 0x10u, nullptr, 0);  // ACK
      }
      if (flags & 0x01u) {  // FIN
        ns->peer_ack += 1;
        send_tcp_reply(*ns, 0x11u, nullptr, 0);  // FIN+ACK
        closesocket(ns->sock);
        ns->sock = INVALID_SOCKET;
      }
    }
  }
#endif
}

void Pcmcia::wifi_poll_sockets() {
#ifdef _WIN32
  if (!wsa_ready_ || nat_sockets_.empty()) return;
  for (size_t i = 0; i < nat_sockets_.size();) {
    NatSocket& ns = nat_sockets_[i];
    if (ns.sock == INVALID_SOCKET) {
      nat_sockets_.erase(nat_sockets_.begin() + i);
      continue;
    }
    if (ns.proto == 17) {
      uint8_t buf[1472];
      sockaddr_in from{};
      int fromlen = sizeof(from);
      int n = recvfrom(ns.sock, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                       reinterpret_cast<sockaddr*>(&from), &fromlen);
      if (n > 0) {
        std::vector<uint8_t> udp(8 + static_cast<size_t>(n), 0);
        wr16_be(udp.data(), ns.dst_port);
        wr16_be(udp.data() + 2, ns.src_port);
        wr16_be(udp.data() + 4, static_cast<uint16_t>(udp.size()));
        std::memcpy(udp.data() + 8, buf, static_cast<size_t>(n));
        wr16_be(udp.data() + 6, l4_checksum(ns.dst_ip, ns.src_ip, 17, udp.data(), udp.size()));
        auto pkt = build_eth_ipv4(mac_addr_, kGwMac, ns.dst_ip, ns.src_ip, 17, udp.data(), udp.size());
        wifi_inject_rx(pkt.data(), pkt.size());
      }
    } else if (ns.proto == 6) {
      if (ns.tcp_syn_sent && !ns.tcp_connected) {
        fd_set wfds{};
        FD_ZERO(&wfds);
        FD_SET(ns.sock, &wfds);
        timeval tv{0, 0};
        if (select(0, nullptr, &wfds, nullptr, &tv) > 0) {
          ns.tcp_connected = true;
          uint8_t tcp[20]{};
          wr16_be(tcp, ns.dst_port);
          wr16_be(tcp + 2, ns.src_port);
          wr32_be(tcp + 4, ns.my_seq);
          wr32_be(tcp + 8, ns.peer_ack);
          tcp[12] = 0x50;
          tcp[13] = 0x12;  // SYN+ACK
          wr16_be(tcp + 14, 8192);
          wr16_be(tcp + 16, l4_checksum(ns.dst_ip, ns.src_ip, 6, tcp, sizeof(tcp)));
          auto pkt = build_eth_ipv4(mac_addr_, kGwMac, ns.dst_ip, ns.src_ip, 6, tcp, sizeof(tcp));
          wifi_inject_rx(pkt.data(), pkt.size());
          ns.my_seq += 1;
        }
      } else if (ns.tcp_connected) {
        uint8_t buf[1400];
        int n = recv(ns.sock, reinterpret_cast<char*>(buf), sizeof(buf), 0);
        if (n > 0) {
          std::vector<uint8_t> tcp(20 + static_cast<size_t>(n), 0);
          wr16_be(tcp.data(), ns.dst_port);
          wr16_be(tcp.data() + 2, ns.src_port);
          wr32_be(tcp.data() + 4, ns.my_seq);
          wr32_be(tcp.data() + 8, ns.peer_ack);
          tcp[12] = 0x50;
          tcp[13] = 0x18;  // PSH+ACK
          wr16_be(tcp.data() + 14, 8192);
          std::memcpy(tcp.data() + 20, buf, static_cast<size_t>(n));
          wr16_be(tcp.data() + 16, l4_checksum(ns.dst_ip, ns.src_ip, 6, tcp.data(), tcp.size()));
          auto pkt = build_eth_ipv4(mac_addr_, kGwMac, ns.dst_ip, ns.src_ip, 6, tcp.data(), tcp.size());
          wifi_inject_rx(pkt.data(), pkt.size());
          ns.my_seq += static_cast<uint32_t>(n);
        }
      }
    }
    ++i;
  }
#endif
}

}  // namespace a500
