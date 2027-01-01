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

#include "a500/bsdsocket.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace a500 {
namespace {

constexpr uint32_t kRomSize = 0x8000u;
constexpr uint32_t kRamSize = 0x8000u;
constexpr int      kNumVectors = 50;  // LVO -6 .. -300

constexpr uint32_t kRomNameOff   = 0x0040u;
constexpr uint32_t kRomIdOff     = 0x0060u;
constexpr uint32_t kRomInitOff   = 0x0100u;
constexpr uint32_t kRomStubsOff  = 0x0200u;

// Scratch RAM layout inside $00F78000..$00F7FFFF
constexpr uint32_t kRamNtoaAddr     = BsdSocketHost::kRamBase + 0x0200u;
constexpr uint32_t kRamHostentAddr  = BsdSocketHost::kRamBase + 0x0300u;
constexpr uint32_t kRamServentAddr  = BsdSocketHost::kRamBase + 0x1000u;
constexpr uint32_t kRamProtoentAddr = BsdSocketHost::kRamBase + 0x1800u;
constexpr uint32_t kRamErrStrAddr   = BsdSocketHost::kRamBase + 0x2000u;

inline void wr16_vec(std::vector<uint8_t>& buf, uint32_t off, uint16_t v) {
  if (off + 1 < buf.size()) {
    buf[off] = static_cast<uint8_t>(v >> 8);
    buf[off + 1] = static_cast<uint8_t>(v & 0xFFu);
  }
}

inline void wr32_vec(std::vector<uint8_t>& buf, uint32_t off, uint32_t v) {
  wr16_vec(buf, off, static_cast<uint16_t>(v >> 16));
  wr16_vec(buf, off + 2, static_cast<uint16_t>(v & 0xFFFFu));
}

uint16_t mem_r16(const BsdSocketHost::MemAccess& m, uint32_t addr) {
  return static_cast<uint16_t>((static_cast<uint16_t>(m.read8(addr)) << 8) | m.read8(addr + 1));
}

uint32_t mem_r32(const BsdSocketHost::MemAccess& m, uint32_t addr) {
  return (static_cast<uint32_t>(mem_r16(m, addr)) << 16) | mem_r16(m, addr + 2);
}

void mem_w16(const BsdSocketHost::MemAccess& m, uint32_t addr, uint16_t v) {
  m.write8(addr, static_cast<uint8_t>(v >> 8));
  m.write8(addr + 1, static_cast<uint8_t>(v & 0xFFu));
}

void mem_w32(const BsdSocketHost::MemAccess& m, uint32_t addr, uint32_t v) {
  mem_w16(m, addr, static_cast<uint16_t>(v >> 16));
  mem_w16(m, addr + 2, static_cast<uint16_t>(v & 0xFFFFu));
}

std::string read_cstr(const BsdSocketHost::MemAccess& m, uint32_t addr, size_t max_len = 512) {
  if (addr == 0) return {};
  std::string out;
  out.reserve(64);
  for (size_t i = 0; i < max_len; ++i) {
    uint8_t c = m.read8(addr + static_cast<uint32_t>(i));
    if (c == 0) break;
    out.push_back(static_cast<char>(c));
  }
  return out;
}

#ifdef _WIN32
int map_wsa_errno(int werr) {
  switch (werr) {
    case 0:                  return 0;
    case WSAEINTR:           return 4;   // EINTR
    case WSAEBADF:           return 9;   // EBADF
    case WSAEACCES:          return 13;  // EACCES
    case WSAEFAULT:          return 14;  // EFAULT
    case WSAEINVAL:          return 22;  // EINVAL
    case WSAEMFILE:          return 24;  // EMFILE
    case WSAEWOULDBLOCK:     return 35;  // EWOULDBLOCK
    case WSAEINPROGRESS:     return 36;  // EINPROGRESS
    case WSAEALREADY:        return 37;  // EALREADY
    case WSAENOTSOCK:        return 38;  // ENOTSOCK
    case WSAEDESTADDRREQ:    return 39;  // EDESTADDRREQ
    case WSAEMSGSIZE:        return 40;  // EMSGSIZE
    case WSAEPROTOTYPE:      return 41;  // EPROTOTYPE
    case WSAENOPROTOOPT:     return 42;  // ENOPROTOOPT
    case WSAEPROTONOSUPPORT: return 43;  // EPROTONOSUPPORT
    case WSAESOCKTNOSUPPORT: return 44;  // ESOCKTNOSUPPORT
    case WSAEOPNOTSUPP:      return 45;  // EOPNOTSUPP
    case WSAEPFNOSUPPORT:    return 46;  // EPFNOSUPPORT
    case WSAEAFNOSUPPORT:    return 47;  // EAFNOSUPPORT
    case WSAEADDRINUSE:      return 48;  // EADDRINUSE
    case WSAEADDRNOTAVAIL:   return 49;  // EADDRNOTAVAIL
    case WSAENETDOWN:        return 50;  // ENETDOWN
    case WSAENETUNREACH:     return 51;  // ENETUNREACH
    case WSAENETRESET:       return 52;  // ENETRESET
    case WSAECONNABORTED:    return 53;  // ECONNABORTED
    case WSAECONNRESET:      return 54;  // ECONNRESET
    case WSAENOBUFS:         return 55;  // ENOBUFS
    case WSAEISCONN:         return 56;  // EISCONN
    case WSAENOTCONN:        return 57;  // ENOTCONN
    case WSAESHUTDOWN:       return 58;  // ESHUTDOWN
    case WSAETIMEDOUT:       return 60;  // ETIMEDOUT
    case WSAECONNREFUSED:    return 61;  // ECONNREFUSED
    case WSAEHOSTDOWN:       return 64;  // EHOSTDOWN
    case WSAEHOSTUNREACH:    return 65;  // EHOSTUNREACH
    default:                 return 22;  // EINVAL
  }
}

int map_wsa_herrno(int werr) {
  switch (werr) {
    case WSAHOST_NOT_FOUND: return 1;  // HOST_NOT_FOUND
    case WSATRY_AGAIN:      return 2;  // TRY_AGAIN
    case WSANO_RECOVERY:    return 3;  // NO_RECOVERY
    case WSANO_DATA:        return 4;  // NO_DATA
    default:                return 1;
  }
}

bool read_amiga_sockaddr(const BsdSocketHost::MemAccess& m, uint32_t addr, uint32_t len, sockaddr_in& out) {
  std::memset(&out, 0, sizeof(out));
  if (addr == 0 || len < 8) return false;
  uint8_t b0 = m.read8(addr + 0);
  uint8_t b1 = m.read8(addr + 1);
  // 4.4BSD (sin_len, sin_family) OR 4.3BSD (big-endian uint16 sin_family) both put AF_INET(2) at byte 1
  uint8_t fam = (b1 != 0) ? b1 : b0;
  if (fam != 2) return false;
  out.sin_family = AF_INET;
  uint8_t port_hi = m.read8(addr + 2);
  uint8_t port_lo = m.read8(addr + 3);
  out.sin_port = htons(static_cast<uint16_t>((static_cast<uint16_t>(port_hi) << 8) | port_lo));
  uint32_t ip = (static_cast<uint32_t>(m.read8(addr + 4)) << 24) |
                (static_cast<uint32_t>(m.read8(addr + 5)) << 16) |
                (static_cast<uint32_t>(m.read8(addr + 6)) << 8) |
                static_cast<uint32_t>(m.read8(addr + 7));
  out.sin_addr.s_addr = htonl(ip);
  return true;
}

void write_amiga_sockaddr(const BsdSocketHost::MemAccess& m, uint32_t addr, uint32_t len_ptr,
                          const sockaddr_in& sa) {
  if (addr == 0) return;
  uint32_t max_len = (len_ptr != 0) ? mem_r32(m, len_ptr) : 16u;
  uint8_t raw[16]{};
  raw[0] = 16;  // sin_len
  raw[1] = 2;   // AF_INET
  uint16_t port = ntohs(sa.sin_port);
  raw[2] = static_cast<uint8_t>(port >> 8);
  raw[3] = static_cast<uint8_t>(port & 0xFFu);
  uint32_t ip = ntohl(sa.sin_addr.s_addr);
  raw[4] = static_cast<uint8_t>((ip >> 24) & 0xFFu);
  raw[5] = static_cast<uint8_t>((ip >> 16) & 0xFFu);
  raw[6] = static_cast<uint8_t>((ip >> 8) & 0xFFu);
  raw[7] = static_cast<uint8_t>(ip & 0xFFu);
  uint32_t n = std::min<uint32_t>(max_len, 16u);
  for (uint32_t i = 0; i < n; ++i) m.write8(addr + i, raw[i]);
  if (len_ptr != 0) mem_w32(m, len_ptr, 16u);
}

int map_amiga_sockopt(int level, int optname, int& out_level, int& out_opt) {
  if (level == 0xFFFF || level == SOL_SOCKET) {
    out_level = SOL_SOCKET;
    switch (optname) {
      case 0x0001: out_opt = SO_DEBUG; return 0;
      case 0x0004: out_opt = SO_REUSEADDR; return 0;
      case 0x0008: out_opt = SO_KEEPALIVE; return 0;
      case 0x0010: out_opt = SO_DONTROUTE; return 0;
      case 0x0020: out_opt = SO_BROADCAST; return 0;
      case 0x0080: out_opt = SO_LINGER; return 0;
      case 0x0100: out_opt = SO_OOBINLINE; return 0;
      case 0x1001: out_opt = SO_SNDBUF; return 0;
      case 0x1002: out_opt = SO_RCVBUF; return 0;
      case 0x1005: out_opt = SO_SNDTIMEO; return 0;
      case 0x1006: out_opt = SO_RCVTIMEO; return 0;
      case 0x1007: out_opt = SO_ERROR; return 0;
      case 0x1008: out_opt = SO_TYPE; return 0;
      default: return -1;
    }
  }
  if (level == 6 || level == IPPROTO_TCP) {
    out_level = IPPROTO_TCP;
    if (optname == 1) {
      out_opt = TCP_NODELAY;
      return 0;
    }
    return -1;
  }
  if (level == 0 || level == IPPROTO_IP) {
    out_level = IPPROTO_IP;
    out_opt = optname;
    return 0;
  }
  return -1;
}
#endif

const char* errno_string(int err) {
  switch (err) {
    case 0:  return "No error";
    case 4:  return "Interrupted system call";
    case 9:  return "Bad file descriptor";
    case 13: return "Permission denied";
    case 14: return "Bad address";
    case 22: return "Invalid argument";
    case 24: return "Too many open files";
    case 35: return "Operation would block";
    case 36: return "Operation now in progress";
    case 38: return "Socket operation on non-socket";
    case 48: return "Address already in use";
    case 49: return "Can't assign requested address";
    case 51: return "Network is unreachable";
    case 53: return "Software caused connection abort";
    case 54: return "Connection reset by peer";
    case 56: return "Socket is already connected";
    case 57: return "Socket is not connected";
    case 60: return "Operation timed out";
    case 61: return "Connection refused";
    case 65: return "No route to host";
    default: return "Unknown socket error";
  }
}

const char* herrno_string(int herr) {
  switch (herr) {
    case 0:  return "No error";
    case 1:  return "Unknown host";
    case 2:  return "Host name lookup failure";
    case 3:  return "Unknown server error";
    case 4:  return "No address associated with name";
    default: return "Unknown resolver error";
  }
}

}  // namespace

BsdSocketHost::BsdSocketHost() {
  rom_.assign(kRomSize, 0);
  ram_.assign(kRamSize, 0);
#ifdef _WIN32
  WSADATA wsa{};
  if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
    wsa_ready_ = true;
  }
#endif
  build_rom();
  init_library_ram();
}

BsdSocketHost::~BsdSocketHost() {
  close_all_sockets();
#ifdef _WIN32
  if (wsa_ready_) {
    WSACleanup();
    wsa_ready_ = false;
  }
#endif
}

void BsdSocketHost::close_all_sockets() {
  for (int i = 0; i < kMaxSockets; ++i) {
    if (slots_[i].used) {
#ifdef _WIN32
      if (slots_[i].handle != static_cast<uintptr_t>(INVALID_SOCKET)) {
        closesocket(static_cast<SOCKET>(slots_[i].handle));
      }
#endif
      slots_[i] = SockSlot{};
    }
  }
}

void BsdSocketHost::reset(bool enabled) {
  close_all_sockets();
  enabled_ = enabled;
  open_count_ = 0;
  last_errno_ = 0;
  last_h_errno_ = 0;
  errno_ptr_ = 0;
  errno_ptr_size_ = 4;
  h_errno_ptr_ = 0;
  dtablesize_ = kMaxSockets;
  sigintr_mask_ = 0x00001000u;
  sigio_mask_ = 0;
  sigurg_mask_ = 0;
  total_calls_ = 0;
  ac_configured_ = false;
  ac_shutup_ = false;
  ac_base_ = 0;
  build_rom();
  init_library_ram();
}

int BsdSocketHost::active_socket_count() const {
  int n = 0;
  for (int i = 0; i < kMaxSockets; ++i) {
    if (slots_[i].used) ++n;
  }
  return n;
}

void BsdSocketHost::build_rom() {
  std::fill(rom_.begin(), rom_.end(), 0);
  // $00F70000: Extended ROM marker ($1114) + harmless JMP $00F80000
  wr16_vec(rom_, 0x0000u, 0x1114u);
  wr16_vec(rom_, 0x0002u, 0x4EF9u);
  wr32_vec(rom_, 0x0004u, 0x00F80000u);

  // $00F70040: "bsdsocket.library\0"
  static const char kName[] = "bsdsocket.library";
  std::memcpy(rom_.data() + kRomNameOff, kName, sizeof(kName));

  // $00F70060: ID string
  static const char kId[] = "bsdsocket.library 4.1 (Amiga500 Emulator BSD Socket Bridge)\r\n";
  std::memcpy(rom_.data() + kRomIdOff, kId, sizeof(kId));

  // $00F70010: struct Resident (26 bytes)
  wr16_vec(rom_, 0x0010u, 0x4AFCu);                      // rt_MatchWord = RTC_MATCHWORD
  wr32_vec(rom_, 0x0012u, kBaseAddr + 0x0010u);          // rt_MatchTag
  wr32_vec(rom_, 0x0016u, kBaseAddr + 0x0800u);          // rt_EndSkip
  rom_[0x001Au] = 0x01u;                                 // rt_Flags = RTF_COLDSTART
  rom_[0x001Bu] = 4u;                                    // rt_Version = 4
  rom_[0x001Cu] = 9u;                                    // rt_Type = NT_LIBRARY
  rom_[0x001Du] = 0u;                                    // rt_Pri = 0
  wr32_vec(rom_, 0x001Eu, kBaseAddr + kRomNameOff);      // rt_Name
  wr32_vec(rom_, 0x0022u, kBaseAddr + kRomIdOff);        // rt_IdString
  wr32_vec(rom_, 0x0026u, kBaseAddr + kRomInitOff);      // rt_Init

  // $00F70100: 68k rt_Init code:
  //   DC.W $A100            ; trap: build jump table + struct Library in $00F78000..$00F7814F
  //   LEA  $00F7812C, A1    ; A1 = LibBase
  //   JSR  -396(A6)         ; exec.library/AddLibrary(a1)
  //   MOVEQ #1, D0
  //   RTS
  uint32_t p = kRomInitOff;
  wr16_vec(rom_, p, 0xA100u); p += 2;
  wr16_vec(rom_, p, 0x43F9u); p += 2;
  wr32_vec(rom_, p, kLibBase); p += 4;
  wr16_vec(rom_, p, 0x4EAEu); p += 2;
  wr16_vec(rom_, p, 0xFE74u); p += 2;  // -396 = 0xFE74 (AddLibrary)
  wr16_vec(rom_, p, 0x7001u); p += 2;  // MOVEQ #1, D0
  wr16_vec(rom_, p, 0x4E75u); p += 2;  // RTS

  // $00F70200..: 50 trap stubs, 4 bytes each: DC.W ($A101 + idx), RTS ($4E75)
  for (int i = 0; i < kNumVectors; ++i) {
    uint32_t off = kRomStubsOff + static_cast<uint32_t>(i) * 4u;
    wr16_vec(rom_, off, static_cast<uint16_t>(0xA101u + i));
    wr16_vec(rom_, off + 2u, 0x4E75u);
  }

  // Build 64-byte Zorro II AutoConfig DiagArea (at board offset $1000):
  //   +00 da_Config     = $90 (DAC_WORDWIDE | DAC_CONFIGTIME)
  //   +01 da_Flags      = $00
  //   +02 da_Size       = $0040 (64 bytes)
  //   +04 da_DiagPoint  = $0010 (offset +16)
  //   +06 da_BootPoint  = $0000
  //   +08 da_Name       = $0000
  //   +10 da_Reserved01 = $0000
  //   +12 da_Reserved02 = $0000
  //   +16 DiagPoint 68k code:
  //       MOVEM.L A0-A1/A6, -(A7)  ; 48 E7 00 C2
  //       MOVEA.L (4).W, A6        ; 2C 78 00 04
  //       JSR     $00F70100        ; 4E B9 00 F7 01 00
  //       MOVEM.L (A7)+, A0-A1/A6  ; 4C DF 43 00
  //       MOVEQ   #1, D0           ; 70 01
  //       RTS                      ; 4E 75
  std::memset(diag_rom_, 0, sizeof(diag_rom_));
  diag_rom_[0] = 0x90u;
  diag_rom_[1] = 0x00u;
  diag_rom_[2] = 0x00u; diag_rom_[3] = 0x40u;
  diag_rom_[4] = 0x00u; diag_rom_[5] = 0x10u;
  static const uint8_t kDiagCode[] = {
      0x48, 0xE7, 0x00, 0xC2,
      0x2C, 0x78, 0x00, 0x04,
      0x4E, 0xB9, 0x00, 0xF7, 0x01, 0x00,
      0x4C, 0xDF, 0x43, 0x00,
      0x70, 0x01,
      0x4E, 0x75,
  };
  std::memcpy(diag_rom_ + 16, kDiagCode, sizeof(kDiagCode));
}

bool BsdSocketHost::autoconfig_read(uint32_t addr, uint8_t& value) const {
  if (!enabled_ || ac_configured_ || ac_shutup_) return false;
  if ((addr & 0xFFFF0000u) != 0x00E80000u) return false;
  uint32_t off = addr & 0xFFFFu;
  if (off & 1u) { value = 0x00u; return true; }
  auto ac_byte = [](uint32_t reg) -> uint8_t {
    switch (reg) {
      case 0x00: return 0xD1u;  // Zorro II (0xC0) | ERTF_DIAGVALID (0x10) | 64 KB (0x01)
      case 0x04: return 82u;    // er_Product = 82 (WinUAE bsdsocket)
      case 0x08: return 0x00u;  // er_Flags
      case 0x10: return 0x07u;  // er_Manufacturer hi (2011 = 0x07DB)
      case 0x14: return 0xDBu;  // er_Manufacturer lo
      case 0x18: return 'B';    // er_SerialNumber "BSD4"
      case 0x1C: return 'S';
      case 0x20: return 'D';
      case 0x24: return '4';
      case 0x28: return 0x10u;  // er_InitDiagVec hi ($1000)
      case 0x2C: return 0x00u;  // er_InitDiagVec lo
      default:   return 0x00u;
    }
  };
  uint32_t reg = off & 0xFCu;
  bool lo_nib = (off & 0x02u) != 0u;
  uint8_t b = ac_byte(reg);
  uint8_t nib = lo_nib ? static_cast<uint8_t>((b << 4) & 0xF0u) : static_cast<uint8_t>(b & 0xF0u);
  if (reg != 0x00u) nib = static_cast<uint8_t>((~nib) & 0xF0u);
  value = nib;
  return true;
}

bool BsdSocketHost::autoconfig_write(uint32_t addr, uint8_t value) {
  if (!enabled_ || ac_configured_ || ac_shutup_) return false;
  if ((addr & 0xFFFF0000u) != 0x00E80000u) return false;
  uint32_t off = addr & 0xFFFFu;
  if (off == 0x48u) {
    ac_base_ = static_cast<uint32_t>(value) << 16;
    ac_configured_ = true;
    return true;
  }
  if (off == 0x4Au) return true;
  if (off == 0x4Cu || off == 0x4Eu) {
    ac_shutup_ = true;
    return true;
  }
  return true;
}

bool BsdSocketHost::configured_read(uint32_t addr, uint8_t& value) const {
  if (!enabled_ || !ac_configured_) return false;
  if (addr < ac_base_ || addr >= ac_base_ + 0x10000u) return false;
  uint32_t off = addr - ac_base_;
  if (off >= 0x1000u && off < 0x1000u + sizeof(diag_rom_)) {
    value = diag_rom_[off - 0x1000u];
    return true;
  }
  value = 0x00u;
  return true;
}

void BsdSocketHost::init_library_ram() {
  std::fill(ram_.begin(), ram_.end(), 0);
  // Build 50-entry jump table right before kLibBase ($00F7812C):
  // LVO -(6 * (idx + 1)) is at kLibBase - 6 * (idx + 1)
  // Each entry: JMP $00F70200 + idx*4  (4E F9 xx xx xx xx)
  const uint32_t lib_off = kLibBase - kRamBase;  // 0x012C = 300
  for (int i = 0; i < kNumVectors; ++i) {
    uint32_t joff = lib_off - static_cast<uint32_t>(i + 1) * 6u;
    wr16_vec(ram_, joff, 0x4EF9u);
    wr32_vec(ram_, joff + 2u, kBaseAddr + kRomStubsOff + static_cast<uint32_t>(i) * 4u);
  }
  // struct Library (34 bytes, padded to 36) at kLibBase ($00F7812C):
  // +00 ln_Succ (4), +04 ln_Pred (4)
  ram_[lib_off + 8u] = 9u;                                    // ln_Type = NT_LIBRARY
  ram_[lib_off + 9u] = 0u;                                    // ln_Pri = 0
  wr32_vec(ram_, lib_off + 10u, kBaseAddr + kRomNameOff);     // ln_Name = "bsdsocket.library"
  ram_[lib_off + 14u] = 0x06u;                                // lib_Flags = LIBF_SUMUSED | LIBF_CHANGED
  ram_[lib_off + 15u] = 0u;                                   // lib_pad
  wr16_vec(ram_, lib_off + 16u, static_cast<uint16_t>(kNumVectors * 6));  // lib_NegSize = 300
  wr16_vec(ram_, lib_off + 18u, 36u);                         // lib_PosSize = 36
  wr16_vec(ram_, lib_off + 20u, 4u);                          // lib_Version = 4
  wr16_vec(ram_, lib_off + 22u, 1u);                          // lib_Revision = 1
  wr32_vec(ram_, lib_off + 24u, kBaseAddr + kRomIdOff);       // lib_IdString
  wr32_vec(ram_, lib_off + 28u, 0u);                          // lib_Sum
  wr16_vec(ram_, lib_off + 32u, 0u);                          // lib_OpenCnt
}

uint8_t BsdSocketHost::read8(uint32_t addr) const {
  if (!enabled_ || addr < kBaseAddr || addr >= kEndAddr) return 0u;
  uint32_t off = addr - kBaseAddr;
  if (off < kRomSize) return rom_[off];
  return ram_[off - kRomSize];
}

void BsdSocketHost::write8(uint32_t addr, uint8_t v) {
  if (!enabled_ || addr < kRamBase || addr >= kEndAddr) return;
  ram_[addr - kRamBase] = v;
}

int BsdSocketHost::alloc_fd(int preferred) {
  if (preferred >= 0 && preferred < dtablesize_ && !slots_[preferred].used) {
    return preferred;
  }
  for (int i = 0; i < dtablesize_ && i < kMaxSockets; ++i) {
    if (!slots_[i].used) return i;
  }
  return -1;
}

bool BsdSocketHost::valid_fd(int fd) const {
  return fd >= 0 && fd < kMaxSockets && slots_[fd].used;
}

void BsdSocketHost::set_errno(int err, const MemAccess& mem) {
  last_errno_ = err;
  if (errno_ptr_ != 0) {
    if (errno_ptr_size_ == 1) {
      mem.write8(errno_ptr_, static_cast<uint8_t>(err & 0xFF));
    } else if (errno_ptr_size_ == 2) {
      mem_w16(mem, errno_ptr_, static_cast<uint16_t>(err & 0xFFFF));
    } else {
      mem_w32(mem, errno_ptr_, static_cast<uint32_t>(err));
    }
  }
}

void BsdSocketHost::set_h_errno(int herr, const MemAccess& mem) {
  last_h_errno_ = herr;
  if (h_errno_ptr_ != 0) {
    mem_w32(mem, h_errno_ptr_, static_cast<uint32_t>(herr));
  }
}

uint32_t BsdSocketHost::write_cstr_ram(uint32_t ram_addr, const std::string& s, uint32_t max_len) {
  if (ram_addr < kRamBase || ram_addr >= kEndAddr || max_len == 0) return 0;
  uint32_t off = ram_addr - kRamBase;
  uint32_t avail = std::min<uint32_t>(max_len - 1u, kRamSize - 1u - off);
  uint32_t n = std::min<uint32_t>(static_cast<uint32_t>(s.size()), avail);
  if (n > 0) std::memcpy(ram_.data() + off, s.data(), n);
  ram_[off + n] = 0u;
  return ram_addr;
}

bool BsdSocketHost::handle_trap(uint16_t op, uint32_t* d, uint32_t* a, uint16_t& /*sr*/,
                                const MemAccess& mem) {
  if (!enabled_) return false;
  if (op < 0xA100u || op > 0xA100u + kNumVectors) return false;

  if (op == 0xA100u) {
    init_library_ram();
    return true;
  }

  ++total_calls_;
  const int idx = static_cast<int>(op - 0xA101u);

  // 0: Open (-6)
  if (idx == 0) {
    ++open_count_;
    const uint32_t lib_off = kLibBase - kRamBase;
    wr16_vec(ram_, lib_off + 32u, static_cast<uint16_t>(open_count_));
    d[0] = kLibBase;
    return true;
  }
  // 1: Close (-12)
  if (idx == 1) {
    if (open_count_ > 0) --open_count_;
    const uint32_t lib_off = kLibBase - kRamBase;
    wr16_vec(ram_, lib_off + 32u, static_cast<uint16_t>(open_count_));
    d[0] = 0;  // Never expunge ROM library
    return true;
  }
  // 2: Expunge (-18) / 3: ExtFunc (-24)
  if (idx == 2 || idx == 3) {
    d[0] = 0;
    return true;
  }

#ifdef _WIN32
  switch (idx) {
    case 4: {  // -30: socket(domain=D0, type=D1, protocol=D2)
      int domain = static_cast<int>(d[0]);
      int type = static_cast<int>(d[1]);
      int proto = static_cast<int>(d[2]);
      int wdom = (domain == 2) ? AF_INET : domain;
      int wtype = (type == 1) ? SOCK_STREAM : (type == 2 ? SOCK_DGRAM : (type == 3 ? SOCK_RAW : type));
      int fd = alloc_fd();
      if (fd < 0) {
        set_errno(24, mem);  // EMFILE
        d[0] = 0xFFFFFFFFu;
        return true;
      }
      SOCKET s = ::socket(wdom, wtype, proto);
      if (s == INVALID_SOCKET) {
        set_errno(map_wsa_errno(WSAGetLastError()), mem);
        d[0] = 0xFFFFFFFFu;
        return true;
      }
      slots_[fd].used = true;
      slots_[fd].handle = static_cast<uintptr_t>(s);
      slots_[fd].domain = domain;
      slots_[fd].type = type;
      slots_[fd].protocol = proto;
      slots_[fd].nonblocking = false;
      slots_[fd].release_id = -1;
      set_errno(0, mem);
      d[0] = static_cast<uint32_t>(fd);
      return true;
    }

    case 5: {  // -36: bind(s=D0, name=A0, namelen=D1)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      sockaddr_in sa{};
      if (!read_amiga_sockaddr(mem, a[0], d[1], sa)) { set_errno(22, mem); d[0] = 0xFFFFFFFFu; return true; }
      int rc = ::bind(static_cast<SOCKET>(slots_[fd].handle), reinterpret_cast<const sockaddr*>(&sa), sizeof(sa));
      if (rc == SOCKET_ERROR) {
        set_errno(map_wsa_errno(WSAGetLastError()), mem);
        d[0] = 0xFFFFFFFFu;
      } else {
        set_errno(0, mem);
        d[0] = 0;
      }
      return true;
    }

    case 6: {  // -42: listen(s=D0, backlog=D1)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      int rc = ::listen(static_cast<SOCKET>(slots_[fd].handle), static_cast<int>(d[1]));
      if (rc == SOCKET_ERROR) {
        set_errno(map_wsa_errno(WSAGetLastError()), mem);
        d[0] = 0xFFFFFFFFu;
      } else {
        set_errno(0, mem);
        d[0] = 0;
      }
      return true;
    }

    case 7: {  // -48: accept(s=D0, addr=A0, addrlen=A1)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      int nfd = alloc_fd();
      if (nfd < 0) { set_errno(24, mem); d[0] = 0xFFFFFFFFu; return true; }
      sockaddr_in sa{};
      int slen = sizeof(sa);
      SOCKET cs = ::accept(static_cast<SOCKET>(slots_[fd].handle), reinterpret_cast<sockaddr*>(&sa), &slen);
      if (cs == INVALID_SOCKET) {
        set_errno(map_wsa_errno(WSAGetLastError()), mem);
        d[0] = 0xFFFFFFFFu;
        return true;
      }
      slots_[nfd].used = true;
      slots_[nfd].handle = static_cast<uintptr_t>(cs);
      slots_[nfd].domain = slots_[fd].domain;
      slots_[nfd].type = slots_[fd].type;
      slots_[nfd].protocol = slots_[fd].protocol;
      if (a[0] != 0) write_amiga_sockaddr(mem, a[0], a[1], sa);
      set_errno(0, mem);
      d[0] = static_cast<uint32_t>(nfd);
      return true;
    }

    case 8: {  // -54: connect(s=D0, name=A0, namelen=D1)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      sockaddr_in sa{};
      if (!read_amiga_sockaddr(mem, a[0], d[1], sa)) { set_errno(22, mem); d[0] = 0xFFFFFFFFu; return true; }
      int rc = ::connect(static_cast<SOCKET>(slots_[fd].handle), reinterpret_cast<const sockaddr*>(&sa), sizeof(sa));
      if (rc == SOCKET_ERROR) {
        set_errno(map_wsa_errno(WSAGetLastError()), mem);
        d[0] = 0xFFFFFFFFu;
      } else {
        set_errno(0, mem);
        d[0] = 0;
      }
      return true;
    }

    case 9: {  // -60: sendto(s=D0, msg=A0, len=D1, flags=D2, to=A1, tolen=D3)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      uint32_t len = std::min<uint32_t>(d[1], 65536u);
      std::vector<char> buf(len);
      for (uint32_t i = 0; i < len; ++i) buf[i] = static_cast<char>(mem.read8(a[0] + i));
      const bool temp_nb = ((d[2] & 0x80u) != 0) && !slots_[fd].nonblocking;
      if (temp_nb) { u_long m = 1; ::ioctlsocket(static_cast<SOCKET>(slots_[fd].handle), FIONBIO, &m); }
      int rc = SOCKET_ERROR;
      if (a[1] != 0 && d[3] >= 8) {
        sockaddr_in sa{};
        if (!read_amiga_sockaddr(mem, a[1], d[3], sa)) {
          if (temp_nb) { u_long m = 0; ::ioctlsocket(static_cast<SOCKET>(slots_[fd].handle), FIONBIO, &m); }
          set_errno(22, mem); d[0] = 0xFFFFFFFFu; return true;
        }
        rc = ::sendto(static_cast<SOCKET>(slots_[fd].handle), buf.data(), static_cast<int>(len),
                      static_cast<int>(d[2] & 0x0Fu), reinterpret_cast<const sockaddr*>(&sa), sizeof(sa));
      } else {
        rc = ::send(static_cast<SOCKET>(slots_[fd].handle), buf.data(), static_cast<int>(len),
                    static_cast<int>(d[2] & 0x0Fu));
      }
      int werr = (rc == SOCKET_ERROR) ? WSAGetLastError() : 0;
      if (temp_nb) { u_long m = 0; ::ioctlsocket(static_cast<SOCKET>(slots_[fd].handle), FIONBIO, &m); }
      if (rc == SOCKET_ERROR) {
        set_errno(map_wsa_errno(werr), mem);
        d[0] = 0xFFFFFFFFu;
      } else {
        set_errno(0, mem);
        d[0] = static_cast<uint32_t>(rc);
      }
      return true;
    }

    case 10: {  // -66: send(s=D0, msg=A0, len=D1, flags=D2)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      uint32_t len = std::min<uint32_t>(d[1], 65536u);
      std::vector<char> buf(len);
      for (uint32_t i = 0; i < len; ++i) buf[i] = static_cast<char>(mem.read8(a[0] + i));
      const bool temp_nb = ((d[2] & 0x80u) != 0) && !slots_[fd].nonblocking;
      if (temp_nb) { u_long m = 1; ::ioctlsocket(static_cast<SOCKET>(slots_[fd].handle), FIONBIO, &m); }
      int rc = ::send(static_cast<SOCKET>(slots_[fd].handle), buf.data(), static_cast<int>(len),
                      static_cast<int>(d[2] & 0x0Fu));
      int werr = (rc == SOCKET_ERROR) ? WSAGetLastError() : 0;
      if (temp_nb) { u_long m = 0; ::ioctlsocket(static_cast<SOCKET>(slots_[fd].handle), FIONBIO, &m); }
      if (rc == SOCKET_ERROR) {
        set_errno(map_wsa_errno(werr), mem);
        d[0] = 0xFFFFFFFFu;
      } else {
        set_errno(0, mem);
        d[0] = static_cast<uint32_t>(rc);
      }
      return true;
    }

    case 11: {  // -72: recvfrom(s=D0, buf=A0, len=D1, flags=D2, from=A1, fromlen=A2)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      uint32_t len = std::min<uint32_t>(d[1], 65536u);
      std::vector<char> buf(len);
      sockaddr_in sa{};
      int slen = sizeof(sa);
      const bool temp_nb = ((d[2] & 0x80u) != 0) && !slots_[fd].nonblocking;
      if (temp_nb) { u_long m = 1; ::ioctlsocket(static_cast<SOCKET>(slots_[fd].handle), FIONBIO, &m); }
      int rc = ::recvfrom(static_cast<SOCKET>(slots_[fd].handle), buf.data(), static_cast<int>(len),
                          static_cast<int>(d[2] & 0x0Fu),
                          (a[1] != 0) ? reinterpret_cast<sockaddr*>(&sa) : nullptr,
                          (a[1] != 0) ? &slen : nullptr);
      int werr = (rc == SOCKET_ERROR) ? WSAGetLastError() : 0;
      if (temp_nb) { u_long m = 0; ::ioctlsocket(static_cast<SOCKET>(slots_[fd].handle), FIONBIO, &m); }
      if (rc == SOCKET_ERROR) {
        set_errno(map_wsa_errno(werr), mem);
        d[0] = 0xFFFFFFFFu;
      } else {
        for (int i = 0; i < rc; ++i) mem.write8(a[0] + static_cast<uint32_t>(i), static_cast<uint8_t>(buf[i]));
        if (a[1] != 0) write_amiga_sockaddr(mem, a[1], a[2], sa);
        set_errno(0, mem);
        d[0] = static_cast<uint32_t>(rc);
      }
      return true;
    }

    case 12: {  // -78: recv(s=D0, buf=A0, len=D1, flags=D2)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      uint32_t len = std::min<uint32_t>(d[1], 65536u);
      std::vector<char> buf(len);
      const bool temp_nb = ((d[2] & 0x80u) != 0) && !slots_[fd].nonblocking;
      if (temp_nb) { u_long m = 1; ::ioctlsocket(static_cast<SOCKET>(slots_[fd].handle), FIONBIO, &m); }
      int rc = ::recv(static_cast<SOCKET>(slots_[fd].handle), buf.data(), static_cast<int>(len),
                      static_cast<int>(d[2] & 0x0Fu));
      int werr = (rc == SOCKET_ERROR) ? WSAGetLastError() : 0;
      if (temp_nb) { u_long m = 0; ::ioctlsocket(static_cast<SOCKET>(slots_[fd].handle), FIONBIO, &m); }
      if (rc == SOCKET_ERROR) {
        set_errno(map_wsa_errno(werr), mem);
        d[0] = 0xFFFFFFFFu;
      } else {
        for (int i = 0; i < rc; ++i) mem.write8(a[0] + static_cast<uint32_t>(i), static_cast<uint8_t>(buf[i]));
        set_errno(0, mem);
        d[0] = static_cast<uint32_t>(rc);
      }
      return true;
    }

    case 13: {  // -84: shutdown(s=D0, how=D1)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      int how = (d[1] == 0) ? SD_RECEIVE : (d[1] == 1 ? SD_SEND : SD_BOTH);
      int rc = ::shutdown(static_cast<SOCKET>(slots_[fd].handle), how);
      if (rc == SOCKET_ERROR) {
        set_errno(map_wsa_errno(WSAGetLastError()), mem);
        d[0] = 0xFFFFFFFFu;
      } else {
        set_errno(0, mem);
        d[0] = 0;
      }
      return true;
    }

    case 14: {  // -90: setsockopt(s=D0, level=D1, optname=D2, optval=A0, optlen=D3)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      int wlvl = 0, wopt = 0;
      if (map_amiga_sockopt(static_cast<int>(d[1]), static_cast<int>(d[2]), wlvl, wopt) != 0) {
        set_errno(42, mem);  // ENOPROTOOPT
        d[0] = 0xFFFFFFFFu;
        return true;
      }
      int rc = 0;
      if (wopt == SO_LINGER && d[3] >= 4) {
        struct linger lg{};
        lg.l_onoff = static_cast<u_short>(mem_r16(mem, a[0]));
        lg.l_linger = static_cast<u_short>(mem_r16(mem, a[0] + 2));
        rc = ::setsockopt(static_cast<SOCKET>(slots_[fd].handle), wlvl, wopt,
                          reinterpret_cast<const char*>(&lg), sizeof(lg));
      } else {
        int val = (d[3] >= 4) ? static_cast<int>(mem_r32(mem, a[0])) : static_cast<int>(mem.read8(a[0]));
        rc = ::setsockopt(static_cast<SOCKET>(slots_[fd].handle), wlvl, wopt,
                          reinterpret_cast<const char*>(&val), sizeof(val));
      }
      if (rc == SOCKET_ERROR) {
        set_errno(map_wsa_errno(WSAGetLastError()), mem);
        d[0] = 0xFFFFFFFFu;
      } else {
        set_errno(0, mem);
        d[0] = 0;
      }
      return true;
    }

    case 15: {  // -96: getsockopt(s=D0, level=D1, optname=D2, optval=A0, optlen=A1)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      int wlvl = 0, wopt = 0;
      if (map_amiga_sockopt(static_cast<int>(d[1]), static_cast<int>(d[2]), wlvl, wopt) != 0) {
        set_errno(42, mem);
        d[0] = 0xFFFFFFFFu;
        return true;
      }
      int val = 0;
      int vlen = sizeof(val);
      int rc = ::getsockopt(static_cast<SOCKET>(slots_[fd].handle), wlvl, wopt,
                            reinterpret_cast<char*>(&val), &vlen);
      if (rc == SOCKET_ERROR) {
        set_errno(map_wsa_errno(WSAGetLastError()), mem);
        d[0] = 0xFFFFFFFFu;
      } else {
        if (wopt == SO_ERROR) val = map_wsa_errno(val);
        if (a[0] != 0) mem_w32(mem, a[0], static_cast<uint32_t>(val));
        if (a[1] != 0) mem_w32(mem, a[1], 4u);
        set_errno(0, mem);
        d[0] = 0;
      }
      return true;
    }

    case 16: {  // -102: getsockname(s=D0, name=A0, namelen=A1)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      sockaddr_in sa{};
      int slen = sizeof(sa);
      int rc = ::getsockname(static_cast<SOCKET>(slots_[fd].handle), reinterpret_cast<sockaddr*>(&sa), &slen);
      if (rc == SOCKET_ERROR) {
        set_errno(map_wsa_errno(WSAGetLastError()), mem);
        d[0] = 0xFFFFFFFFu;
      } else {
        write_amiga_sockaddr(mem, a[0], a[1], sa);
        set_errno(0, mem);
        d[0] = 0;
      }
      return true;
    }

    case 17: {  // -108: getpeername(s=D0, name=A0, namelen=A1)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      sockaddr_in sa{};
      int slen = sizeof(sa);
      int rc = ::getpeername(static_cast<SOCKET>(slots_[fd].handle), reinterpret_cast<sockaddr*>(&sa), &slen);
      if (rc == SOCKET_ERROR) {
        set_errno(map_wsa_errno(WSAGetLastError()), mem);
        d[0] = 0xFFFFFFFFu;
      } else {
        write_amiga_sockaddr(mem, a[0], a[1], sa);
        set_errno(0, mem);
        d[0] = 0;
      }
      return true;
    }

    case 18: {  // -114: IoctlSocket(s=D0, req=D1, argp=A0)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      uint32_t req = d[1];
      if (req == 0x8004667Eu) {  // FIONBIO
        u_long mode = (a[0] != 0 && mem_r32(mem, a[0]) != 0) ? 1u : 0u;
        int rc = ::ioctlsocket(static_cast<SOCKET>(slots_[fd].handle), FIONBIO, &mode);
        slots_[fd].nonblocking = (mode != 0);
        d[0] = (rc == 0) ? 0u : 0xFFFFFFFFu;
      } else if (req == 0x4004667Fu) {  // FIONREAD
        u_long avail = 0;
        int rc = ::ioctlsocket(static_cast<SOCKET>(slots_[fd].handle), FIONREAD, &avail);
        if (rc == 0 && a[0] != 0) mem_w32(mem, a[0], static_cast<uint32_t>(avail));
        d[0] = (rc == 0) ? 0u : 0xFFFFFFFFu;
      } else {
        d[0] = 0;
      }
      return true;
    }

    case 19: {  // -120: CloseSocket(s=D0)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      closesocket(static_cast<SOCKET>(slots_[fd].handle));
      slots_[fd] = SockSlot{};
      set_errno(0, mem);
      d[0] = 0;
      return true;
    }

    case 20: {  // -126: WaitSelect(nfds=D0, readfds=A0, writefds=A1, exceptfds=A2, timeout=A3, signals=D1)
      int nfds = std::min<int>(static_cast<int>(d[0]), kMaxSockets);
      fd_set rfds, wfds, efds;
      FD_ZERO(&rfds);
      FD_ZERO(&wfds);
      FD_ZERO(&efds);
      auto load_fdset = [&](uint32_t ptr, fd_set& dst) -> bool {
        if (ptr == 0) return false;
        bool any = false;
        for (int fd = 0; fd < nfds; ++fd) {
          uint32_t word = mem_r32(mem, ptr + static_cast<uint32_t>(fd / 32) * 4u);
          if ((word & (1u << (fd % 32))) && valid_fd(fd)) {
            FD_SET(static_cast<SOCKET>(slots_[fd].handle), &dst);
            any = true;
          }
        }
        return any;
      };
      bool has_r = load_fdset(a[0], rfds);
      bool has_w = load_fdset(a[1], wfds);
      bool has_e = load_fdset(a[2], efds);
      timeval tv{};
      if (a[3] != 0) {
        uint32_t sec = mem_r32(mem, a[3]);
        uint32_t usec = mem_r32(mem, a[3] + 4u);
        // Clamp wait so WaitSelect never stalls the emulator UI loop
        uint64_t total_us = static_cast<uint64_t>(sec) * 1000000ull + usec;
        if (total_us > 10000ull) total_us = 10000ull;
        tv.tv_sec = static_cast<long>(total_us / 1000000ull);
        tv.tv_usec = static_cast<long>(total_us % 1000000ull);
      } else {
        tv.tv_sec = 0;
        tv.tv_usec = 2000;
      }
      int rc = 0;
      if (has_r || has_w || has_e) {
        rc = ::select(0, has_r ? &rfds : nullptr, has_w ? &wfds : nullptr, has_e ? &efds : nullptr, &tv);
      }
      if (rc == SOCKET_ERROR) {
        set_errno(map_wsa_errno(WSAGetLastError()), mem);
        d[0] = 0xFFFFFFFFu;
        return true;
      }
      auto store_fdset = [&](uint32_t ptr, const fd_set& src) {
        if (ptr == 0) return;
        int nwords = (nfds + 31) / 32;
        for (int w = 0; w < nwords; ++w) {
          uint32_t mask = 0;
          for (int b = 0; b < 32; ++b) {
            int fd = w * 32 + b;
            if (fd < nfds && valid_fd(fd) && FD_ISSET(static_cast<SOCKET>(slots_[fd].handle), &src)) {
              mask |= (1u << b);
            }
          }
          mem_w32(mem, ptr + static_cast<uint32_t>(w) * 4u, mask);
        }
      };
      if (a[0] != 0) store_fdset(a[0], rfds);
      if (a[1] != 0) store_fdset(a[1], wfds);
      if (a[2] != 0) store_fdset(a[2], efds);
      if (d[1] != 0) mem_w32(mem, d[1], 0u);  // signals = 0 (no break signal received)
      set_errno(0, mem);
      d[0] = static_cast<uint32_t>(rc);
      return true;
    }

    case 21: {  // -132: SetSocketSignals(SIGINTR=D0, SIGIO=D1, SIGURG=D2)
      sigintr_mask_ = d[0];
      sigio_mask_ = d[1];
      sigurg_mask_ = d[2];
      d[0] = 0;
      return true;
    }

    case 22: {  // -138: getdtablesize()
      d[0] = static_cast<uint32_t>(dtablesize_);
      return true;
    }

    case 23: {  // -144: ObtainSocket(id=D0, domain=D1, type=D2, protocol=D3)
      int32_t id = static_cast<int32_t>(d[0]);
      for (int i = 0; i < kMaxSockets; ++i) {
        if (slots_[i].used && slots_[i].release_id == id) {
          slots_[i].release_id = -1;
          d[0] = static_cast<uint32_t>(i);
          return true;
        }
      }
      set_errno(9, mem);
      d[0] = 0xFFFFFFFFu;
      return true;
    }

    case 24:    // -150: ReleaseSocket(s=D0, id=D1)
    case 25: {  // -156: ReleaseCopyOfSocket(s=D0, id=D1)
      int fd = static_cast<int>(d[0]);
      if (!valid_fd(fd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      int32_t id = static_cast<int32_t>(d[1]);
      if (id == -1) id = 1000 + fd;
      slots_[fd].release_id = id;
      d[0] = static_cast<uint32_t>(id);
      return true;
    }

    case 26: {  // -162: Errno()
      d[0] = static_cast<uint32_t>(last_errno_);
      return true;
    }

    case 27: {  // -168: SetErrnoPtr(errno_p=A0, size=D0)
      errno_ptr_ = a[0];
      errno_ptr_size_ = (d[0] == 1 || d[0] == 2 || d[0] == 4) ? static_cast<int>(d[0]) : 4;
      d[0] = 0;
      return true;
    }

    case 28: {  // -174: Inet_NtoA(in=D0)
      uint32_t ip = d[0];
      char buf[32]{};
      std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u",
                    (ip >> 24) & 0xFFu, (ip >> 16) & 0xFFu, (ip >> 8) & 0xFFu, ip & 0xFFu);
      d[0] = write_cstr_ram(kRamNtoaAddr, buf, 32u);
      return true;
    }

    case 29: {  // -180: inet_addr(cp=A0)
      std::string s = read_cstr(mem, a[0], 64);
      in_addr ia{};
      if (inet_pton(AF_INET, s.c_str(), &ia) == 1) {
        d[0] = ntohl(ia.s_addr);
      } else {
        d[0] = 0xFFFFFFFFu;
      }
      return true;
    }

    case 30: {  // -186: Inet_LnaOf(in=D0)
      uint32_t ip = d[0];
      if ((ip & 0x80000000u) == 0) d[0] = ip & 0x00FFFFFFu;
      else if ((ip & 0xC0000000u) == 0x80000000u) d[0] = ip & 0x0000FFFFu;
      else d[0] = ip & 0x000000FFu;
      return true;
    }

    case 31: {  // -192: Inet_NetOf(in=D0)
      uint32_t ip = d[0];
      if ((ip & 0x80000000u) == 0) d[0] = (ip >> 24) & 0xFFu;
      else if ((ip & 0xC0000000u) == 0x80000000u) d[0] = (ip >> 16) & 0xFFFFu;
      else d[0] = (ip >> 8) & 0xFFFFFFu;
      return true;
    }

    case 32: {  // -198: Inet_MakeAddr(net=D0, lna=D1)
      uint32_t net = d[0], lna = d[1];
      if (net < 128u) d[0] = (net << 24) | (lna & 0x00FFFFFFu);
      else if (net < 65536u) d[0] = (net << 16) | (lna & 0x0000FFFFu);
      else d[0] = (net << 8) | (lna & 0x000000FFu);
      return true;
    }

    case 33: {  // -204: inet_network(cp=A0)
      std::string s = read_cstr(mem, a[0], 64);
      uint32_t parts[4]{};
      int n = 0;
      std::istringstream iss(s);
      std::string tok;
      bool ok = !s.empty();
      while (ok && std::getline(iss, tok, '.') && n < 4) {
        if (tok.empty()) { ok = false; break; }
        unsigned long v = 0;
        for (char c : tok) {
          if (c < '0' || c > '9') { ok = false; break; }
          v = v * 10ul + static_cast<unsigned long>(c - '0');
        }
        if (v > 255ul) ok = false;
        parts[n++] = static_cast<uint32_t>(v);
      }
      if (!ok || n == 0) d[0] = 0xFFFFFFFFu;
      else if (n == 1) d[0] = parts[0];
      else if (n == 2) d[0] = (parts[0] << 8) | parts[1];
      else if (n == 3) d[0] = (parts[0] << 16) | (parts[1] << 8) | parts[2];
      else d[0] = (parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) | parts[3];
      return true;
    }

    case 34: {  // -210: gethostbyname(name=A0)
      std::string name = read_cstr(mem, a[0], 256);
      addrinfo hints{}, *res = nullptr;
      hints.ai_family = AF_INET;
      hints.ai_flags = AI_CANONNAME;
      int rc = ::getaddrinfo(name.c_str(), nullptr, &hints, &res);
      if (rc != 0 || !res) {
        set_h_errno(map_wsa_herrno(WSAGetLastError()), mem);
        d[0] = 0;
        return true;
      }
      std::vector<uint32_t> addrs;
      std::string canon = (res->ai_canonname && res->ai_canonname[0]) ? res->ai_canonname : name;
      for (addrinfo* cur = res; cur && addrs.size() < 8; cur = cur->ai_next) {
        if (cur->ai_family == AF_INET && cur->ai_addr) {
          auto* sin = reinterpret_cast<sockaddr_in*>(cur->ai_addr);
          uint32_t ip = ntohl(sin->sin_addr.s_addr);
          if (std::find(addrs.begin(), addrs.end(), ip) == addrs.end()) addrs.push_back(ip);
        }
      }
      ::freeaddrinfo(res);
      if (addrs.empty()) {
        set_h_errno(4, mem);  // NO_DATA
        d[0] = 0;
        return true;
      }
      // Build Amiga big-endian struct hostent at kRamHostentAddr:
      // +00 h_name (4), +04 h_aliases (4), +08 h_addrtype (4), +12 h_length (4), +16 h_addr_list (4)
      uint32_t base = kRamHostentAddr;
      uint32_t off = base - kRamBase;
      uint32_t aliases_ptr = base + 0x20u;     // NULL-terminated alias array
      uint32_t addrlist_ptr = base + 0x30u;    // array of pointers to 4-byte IPv4 addrs
      uint32_t addrs_data = base + 0x60u;      // raw 4-byte IPv4 addrs
      uint32_t name_ptr = base + 0xA0u;        // canonical name string
      write_cstr_ram(name_ptr, canon, 256u);
      wr32_vec(ram_, aliases_ptr - kRamBase, 0u);
      for (size_t i = 0; i < addrs.size(); ++i) {
        uint32_t ip_addr = addrs_data + static_cast<uint32_t>(i) * 4u;
        wr32_vec(ram_, ip_addr - kRamBase, addrs[i]);
        wr32_vec(ram_, (addrlist_ptr - kRamBase) + static_cast<uint32_t>(i) * 4u, ip_addr);
      }
      wr32_vec(ram_, (addrlist_ptr - kRamBase) + static_cast<uint32_t>(addrs.size()) * 4u, 0u);
      wr32_vec(ram_, off + 0u, name_ptr);
      wr32_vec(ram_, off + 4u, aliases_ptr);
      wr32_vec(ram_, off + 8u, 2u);   // AF_INET
      wr32_vec(ram_, off + 12u, 4u);  // h_length = 4
      wr32_vec(ram_, off + 16u, addrlist_ptr);
      set_h_errno(0, mem);
      d[0] = base;
      return true;
    }

    case 35: {  // -216: gethostbyaddr(addr=A0, len=D0, type=D1)
      if (a[0] == 0 || d[0] < 4 || d[1] != 2) {
        set_h_errno(1, mem);
        d[0] = 0;
        return true;
      }
      sockaddr_in sa{};
      sa.sin_family = AF_INET;
      uint32_t ip = mem_r32(mem, a[0]);
      sa.sin_addr.s_addr = htonl(ip);
      char host[256]{};
      if (::getnameinfo(reinterpret_cast<const sockaddr*>(&sa), sizeof(sa),
                        host, sizeof(host), nullptr, 0, 0) != 0) {
        std::snprintf(host, sizeof(host), "%u.%u.%u.%u",
                      (ip >> 24) & 0xFFu, (ip >> 16) & 0xFFu, (ip >> 8) & 0xFFu, ip & 0xFFu);
      }
      uint32_t base = kRamHostentAddr;
      uint32_t off = base - kRamBase;
      uint32_t aliases_ptr = base + 0x20u;
      uint32_t addrlist_ptr = base + 0x30u;
      uint32_t addrs_data = base + 0x60u;
      uint32_t name_ptr = base + 0xA0u;
      write_cstr_ram(name_ptr, host, 256u);
      wr32_vec(ram_, aliases_ptr - kRamBase, 0u);
      wr32_vec(ram_, addrs_data - kRamBase, ip);
      wr32_vec(ram_, addrlist_ptr - kRamBase, addrs_data);
      wr32_vec(ram_, addrlist_ptr - kRamBase + 4u, 0u);
      wr32_vec(ram_, off + 0u, name_ptr);
      wr32_vec(ram_, off + 4u, aliases_ptr);
      wr32_vec(ram_, off + 8u, 2u);
      wr32_vec(ram_, off + 12u, 4u);
      wr32_vec(ram_, off + 16u, addrlist_ptr);
      set_h_errno(0, mem);
      d[0] = base;
      return true;
    }

    case 36:    // -222: getnetbyname
    case 37: {  // -228: getnetbyaddr
      d[0] = 0;
      return true;
    }

    case 38: {  // -234: getservbyname(name=A0, proto=A1)
      std::string name = read_cstr(mem, a[0], 64);
      std::string proto = (a[1] != 0) ? read_cstr(mem, a[1], 32) : "";
      servent* se = ::getservbyname(name.c_str(), proto.empty() ? nullptr : proto.c_str());
      if (!se) { d[0] = 0; return true; }
      uint32_t base = kRamServentAddr;
      uint32_t off = base - kRamBase;
      uint32_t aliases_ptr = base + 0x20u;
      uint32_t name_ptr = base + 0x40u;
      uint32_t proto_ptr = base + 0xA0u;
      write_cstr_ram(name_ptr, se->s_name ? se->s_name : name, 96u);
      write_cstr_ram(proto_ptr, se->s_proto ? se->s_proto : proto, 32u);
      wr32_vec(ram_, aliases_ptr - kRamBase, 0u);
      wr32_vec(ram_, off + 0u, name_ptr);
      wr32_vec(ram_, off + 4u, aliases_ptr);
      wr32_vec(ram_, off + 8u, static_cast<uint32_t>(ntohs(se->s_port)));
      wr32_vec(ram_, off + 12u, proto_ptr);
      d[0] = base;
      return true;
    }

    case 39: {  // -240: getservbyport(port=D0, proto=A0)
      std::string proto = (a[0] != 0) ? read_cstr(mem, a[0], 32) : "";
      servent* se = ::getservbyport(htons(static_cast<u_short>(d[0] & 0xFFFFu)),
                                    proto.empty() ? nullptr : proto.c_str());
      if (!se) { d[0] = 0; return true; }
      uint32_t base = kRamServentAddr;
      uint32_t off = base - kRamBase;
      uint32_t aliases_ptr = base + 0x20u;
      uint32_t name_ptr = base + 0x40u;
      uint32_t proto_ptr = base + 0xA0u;
      write_cstr_ram(name_ptr, se->s_name ? se->s_name : "", 96u);
      write_cstr_ram(proto_ptr, se->s_proto ? se->s_proto : proto, 32u);
      wr32_vec(ram_, aliases_ptr - kRamBase, 0u);
      wr32_vec(ram_, off + 0u, name_ptr);
      wr32_vec(ram_, off + 4u, aliases_ptr);
      wr32_vec(ram_, off + 8u, static_cast<uint32_t>(ntohs(se->s_port)));
      wr32_vec(ram_, off + 12u, proto_ptr);
      d[0] = base;
      return true;
    }

    case 40: {  // -246: getprotobyname(name=A0)
      std::string name = read_cstr(mem, a[0], 64);
      protoent* pe = ::getprotobyname(name.c_str());
      if (!pe) { d[0] = 0; return true; }
      uint32_t base = kRamProtoentAddr;
      uint32_t off = base - kRamBase;
      uint32_t aliases_ptr = base + 0x20u;
      uint32_t name_ptr = base + 0x40u;
      write_cstr_ram(name_ptr, pe->p_name ? pe->p_name : name, 64u);
      wr32_vec(ram_, aliases_ptr - kRamBase, 0u);
      wr32_vec(ram_, off + 0u, name_ptr);
      wr32_vec(ram_, off + 4u, aliases_ptr);
      wr32_vec(ram_, off + 8u, static_cast<uint32_t>(pe->p_proto));
      d[0] = base;
      return true;
    }

    case 41: {  // -252: getprotobynumber(proto=D0)
      protoent* pe = ::getprotobynumber(static_cast<int>(d[0]));
      if (!pe) { d[0] = 0; return true; }
      uint32_t base = kRamProtoentAddr;
      uint32_t off = base - kRamBase;
      uint32_t aliases_ptr = base + 0x20u;
      uint32_t name_ptr = base + 0x40u;
      write_cstr_ram(name_ptr, pe->p_name ? pe->p_name : "", 64u);
      wr32_vec(ram_, aliases_ptr - kRamBase, 0u);
      wr32_vec(ram_, off + 0u, name_ptr);
      wr32_vec(ram_, off + 4u, aliases_ptr);
      wr32_vec(ram_, off + 8u, static_cast<uint32_t>(pe->p_proto));
      d[0] = base;
      return true;
    }

    case 42: {  // -258: vsyslog(pri=D0, msg=A0, args=A1)
      d[0] = 0;
      return true;
    }

    case 43: {  // -264: Dup2Socket(oldfd=D0, newfd=D1)
      int oldfd = static_cast<int>(d[0]);
      int newfd = static_cast<int>(d[1]);
      if (!valid_fd(oldfd)) { set_errno(9, mem); d[0] = 0xFFFFFFFFu; return true; }
      if (newfd == -1) newfd = alloc_fd();
      if (newfd < 0 || newfd >= kMaxSockets) { set_errno(24, mem); d[0] = 0xFFFFFFFFu; return true; }
      if (newfd == oldfd) { d[0] = static_cast<uint32_t>(newfd); return true; }
      if (slots_[newfd].used) {
        closesocket(static_cast<SOCKET>(slots_[newfd].handle));
        slots_[newfd] = SockSlot{};
      }
      WSAPROTOCOL_INFOW pi{};
      if (WSADuplicateSocketW(static_cast<SOCKET>(slots_[oldfd].handle), GetCurrentProcessId(), &pi) != 0) {
        set_errno(map_wsa_errno(WSAGetLastError()), mem);
        d[0] = 0xFFFFFFFFu;
        return true;
      }
      SOCKET dup = WSASocketW(FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, &pi, 0, 0);
      if (dup == INVALID_SOCKET) {
        set_errno(map_wsa_errno(WSAGetLastError()), mem);
        d[0] = 0xFFFFFFFFu;
        return true;
      }
      slots_[newfd] = slots_[oldfd];
      slots_[newfd].handle = static_cast<uintptr_t>(dup);
      d[0] = static_cast<uint32_t>(newfd);
      return true;
    }

    case 44:    // -270: sendmsg
    case 45: {  // -276: recvmsg
      set_errno(45, mem);  // EOPNOTSUPP
      d[0] = 0xFFFFFFFFu;
      return true;
    }

    case 46: {  // -282: gethostname(name=A0, namelen=D0)
      char host[256]{};
      if (::gethostname(host, sizeof(host)) != 0) {
        std::snprintf(host, sizeof(host), "amiga");
      }
      uint32_t max_len = d[0];
      if (a[0] != 0 && max_len > 0) {
        uint32_t n = std::min<uint32_t>(static_cast<uint32_t>(std::strlen(host)), max_len - 1u);
        for (uint32_t i = 0; i < n; ++i) mem.write8(a[0] + i, static_cast<uint8_t>(host[i]));
        mem.write8(a[0] + n, 0u);
      }
      d[0] = 0;
      return true;
    }

    case 47: {  // -288: gethostid()
      uint32_t host_ip = 0x7F000001u;  // fallback 127.0.0.1
      char hname[256]{};
      if (::gethostname(hname, sizeof(hname)) == 0) {
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET;
        if (::getaddrinfo(hname, nullptr, &hints, &res) == 0 && res) {
          for (addrinfo* cur = res; cur; cur = cur->ai_next) {
            if (cur->ai_family == AF_INET && cur->ai_addr) {
              uint32_t ip = ntohl(reinterpret_cast<sockaddr_in*>(cur->ai_addr)->sin_addr.s_addr);
              if (ip != 0 && (ip >> 24) != 127u) {
                host_ip = ip;
                break;
              }
            }
          }
          ::freeaddrinfo(res);
        }
      }
      d[0] = host_ip;
      return true;
    }

    case 48: {  // -294: SocketBaseTagList(tags=A0)
      uint32_t tp = a[0];
      int guard = 0;
      while (tp != 0 && guard++ < 128) {
        uint32_t tag = mem_r32(mem, tp);
        uint32_t val = mem_r32(mem, tp + 4u);
        if (tag == 0u) break;           // TAG_DONE
        if (tag == 1u) { tp += 8u; continue; }  // TAG_IGNORE
        if (tag == 2u) { tp = val; continue; }  // TAG_MORE
        if (tag == 3u) { tp += 8u * (1u + val); continue; }  // TAG_SKIP

        // AmiTCP v4 SocketBaseTagList encoding:
        // bit 31 = TAG_USER (0x80000000)
        // bit 0  = 0: GET, 1: SET
        // bit 1  = 0: VAL (direct), 1: REF (indirect pointer)
        // bits 2..15 = code
        const bool is_set = (tag & 1u) != 0u;
        const bool is_ref = (tag & 2u) != 0u;
        const uint32_t code = (tag >> 2) & 0x3FFFu;
        auto read_in = [&]() -> uint32_t {
          return is_ref && val != 0 ? mem_r32(mem, val) : val;
        };
        auto write_out = [&](uint32_t outv) {
          if (is_ref && val != 0) mem_w32(mem, val, outv);
        };
        switch (code) {
          case 1:  // SBTC_BREAKMASK
            if (is_set) sigintr_mask_ = read_in(); else write_out(sigintr_mask_);
            break;
          case 2:  // SBTC_SIGIOMASK
            if (is_set) sigio_mask_ = read_in(); else write_out(sigio_mask_);
            break;
          case 3:  // SBTC_SIGURGMASK
            if (is_set) sigurg_mask_ = read_in(); else write_out(sigurg_mask_);
            break;
          case 6:  // SBTC_ERRNO
            if (is_set) set_errno(static_cast<int>(read_in()), mem); else write_out(static_cast<uint32_t>(last_errno_));
            break;
          case 7:  // SBTC_HERRNO
            if (is_set) set_h_errno(static_cast<int>(read_in()), mem); else write_out(static_cast<uint32_t>(last_h_errno_));
            break;
          case 8:  // SBTC_DTABLESIZE
            if (is_set) dtablesize_ = std::clamp<int>(static_cast<int>(read_in()), 1, kMaxSockets);
            else write_out(static_cast<uint32_t>(dtablesize_));
            break;
          case 11: // SBTC_ERRNOBYTEPTR
            if (is_set) { errno_ptr_ = read_in(); errno_ptr_size_ = 1; }
            break;
          case 12: // SBTC_ERRNOWORDPTR
            if (is_set) { errno_ptr_ = read_in(); errno_ptr_size_ = 2; }
            break;
          case 13: // SBTC_ERRNOLONGPTR
            if (is_set) { errno_ptr_ = read_in(); errno_ptr_size_ = 4; }
            break;
          case 14: // SBTC_HERRNOLONGPTR
            if (is_set) h_errno_ptr_ = read_in();
            break;
          case 15: // SBTC_ERRNOSTRPTR
          case 16: // SBTC_HERRNOSTRPTR
          case 17: // SBTC_IOERRNOSTRPTR
          case 18: // SBTC_S2ERRNOSTRPTR
          case 19: { // SBTC_S2WERRNOSTRPTR
            int ecode = static_cast<int>(read_in());
            const char* es = (code == 16) ? herrno_string(ecode) : errno_string(ecode);
            uint32_t sp = write_cstr_ram(kRamErrStrAddr, es, 128u);
            if (is_ref && val != 0) mem_w32(mem, val, sp);
            break;
          }
          default:
            break;
        }
        tp += 8u;
      }
      d[0] = 0;  // 0 = all tags processed
      return true;
    }

    case 49: {  // -300: GetSocketEvents(eventmaskp=A0)
      if (a[0] != 0) mem_w32(mem, a[0], 0u);
      d[0] = 0xFFFFFFFFu;  // -1 = no pending events
      return true;
    }

    default:
      d[0] = 0xFFFFFFFFu;
      return true;
  }
#else
  set_errno(45, mem);
  d[0] = 0xFFFFFFFFu;
  return true;
#endif
}

}  // namespace a500
