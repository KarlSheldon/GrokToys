#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace a500::asm68k {

struct AsmOptions {
  int cpu_level = 68020;           // 68000, 68010, 68020, 68030, 68040, 68060, 68080
  uint32_t default_org = 0x040000; // Default load / ORG address in Amiga RAM
  bool optimize_quick = true;      // MOVE.L #-128..127,Dn -> MOVEQ; ADD/SUB #1..8 -> ADDQ/SUBQ
  bool optimize_branches = true;   // Unsized BRA/BSR/Bcc in -128..126 -> .S short branch
  bool case_insensitive = true;    // Treat labels case-insensitively if true
  bool generate_hunk = false;      // Also produce wrapped AmigaDOS Hunk executable bytes
  bool bootblock_mode = false;     // Compute 1024-byte DOS\0 bootblock checksum
  std::string base_dir;            // Directory for INCLUDE / INCBIN resolution
};

struct AsmSymbol {
  std::string name;
  int64_t value = 0;
  bool is_equ = false;
  int defined_line = 0;
};

struct AsmListingLine {
  int line_no = 0;
  uint32_t address = 0;
  std::vector<uint8_t> bytes;
  std::string source;
};

struct AsmResult {
  bool ok = false;
  uint32_t org = 0x040000;
  std::vector<uint8_t> code;
  std::vector<AsmSymbol> symbols;
  std::vector<AsmListingLine> listing;
  std::vector<std::string> errors;
  std::vector<std::string> warnings;
  std::string listing_text;
};

struct DisasmLine {
  uint32_t address = 0;
  uint32_t byte_len = 2;
  std::vector<uint16_t> words;
  std::string mnemonic;
  std::string operands;
  std::string comment;
  bool is_call = false;   // JSR, BSR, TRAP
  bool is_branch = false; // BRA, Bcc, DBcc, JMP, RTS, RTE, RTR
};

inline std::string trim_str(const std::string& s) {
  size_t a = 0;
  while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
  size_t b = s.size();
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
  return s.substr(a, b - a);
}

inline std::string upper_str(std::string s) {
  for (char& c : s) {
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
  }
  return s;
}

inline std::string hex_u16(uint16_t v) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "$%04X", static_cast<unsigned>(v));
  return buf;
}

inline std::string hex_u32(uint32_t v) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "$%08X", static_cast<unsigned>(v));
  return buf;
}

// Known Amiga Custom Chip / CIA / Exec hardware address names for disassembly annotation
inline const char* amiga_hw_symbol(uint32_t addr) {
  switch (addr) {
    case 0x000004: return "ExecBase";
    case 0xDFF002: return "DMACONR";
    case 0xDFF004: return "VPOSR";
    case 0xDFF006: return "VHPOSR";
    case 0xDFF00A: return "JOY0DAT";
    case 0xDFF00C: return "JOY1DAT";
    case 0xDFF010: return "ADKCONR";
    case 0xDFF016: return "POTGOR";
    case 0xDFF018: return "SERDATR";
    case 0xDFF01C: return "INTENAR";
    case 0xDFF01E: return "INTREQR";
    case 0xDFF020: return "DSKPTH";
    case 0xDFF024: return "DSKLEN";
    case 0xDFF040: return "BLTCON0";
    case 0xDFF042: return "BLTCON1";
    case 0xDFF044: return "BLTAFWM";
    case 0xDFF046: return "BLTALWM";
    case 0xDFF048: return "BLTCPTH";
    case 0xDFF04C: return "BLTBPTH";
    case 0xDFF050: return "BLTAPTH";
    case 0xDFF054: return "BLTDPTH";
    case 0xDFF058: return "BLTSIZE";
    case 0xDFF060: return "BLTCMOD";
    case 0xDFF062: return "BLTBMOD";
    case 0xDFF064: return "BLTAMOD";
    case 0xDFF066: return "BLTDMOD";
    case 0xDFF080: return "COP1LCH";
    case 0xDFF084: return "COP2LCH";
    case 0xDFF088: return "COPJMP1";
    case 0xDFF08A: return "COPJMP2";
    case 0xDFF08E: return "DIWSTRT";
    case 0xDFF090: return "DIWSTOP";
    case 0xDFF092: return "DDFSTRT";
    case 0xDFF094: return "DDFSTOP";
    case 0xDFF096: return "DMACON";
    case 0xDFF09A: return "INTENA";
    case 0xDFF09C: return "INTREQ";
    case 0xDFF09E: return "ADKCON";
    case 0xDFF0A0: return "AUD0LCH";
    case 0xDFF0A4: return "AUD0LEN";
    case 0xDFF0A6: return "AUD0PER";
    case 0xDFF0A8: return "AUD0VOL";
    case 0xDFF0E0: return "BPL1PTH";
    case 0xDFF100: return "BPLCON0";
    case 0xDFF102: return "BPLCON1";
    case 0xDFF104: return "BPLCON2";
    case 0xDFF108: return "BPL1MOD";
    case 0xDFF10A: return "BPL2MOD";
    case 0xDFF180: return "COLOR00";
    case 0xDFF182: return "COLOR01";
    case 0xDFF184: return "COLOR02";
    case 0xDFF186: return "COLOR03";
    case 0xBFE001: return "CIAA_PRA";
    case 0xBFE101: return "CIAA_PRB";
    case 0xBFE201: return "CIAA_DDRA";
    case 0xBFE301: return "CIAA_DDRB";
    case 0xBFEC01: return "CIAA_SDR";
    case 0xBFED01: return "CIAA_ICR";
    case 0xBFEE01: return "CIAA_CRA";
    case 0xBFD000: return "CIAB_PRA";
    case 0xBFD100: return "CIAB_PRB";
    case 0xBFDD00: return "CIAB_ICR";
    case 0x01000000: return "TONI_ID";
    case 0x01000004: return "TONI_FPGA_REV";
    case 0x01000008: return "TONI_STATUS";
    case 0x01000010: return "TONI_SYSCTRL";
    case 0x01001010: return "TONI_DRAMCTRL";
    case 0x010023F0: return "SUPERIO_INDEX";
    case 0x010023F1: return "SUPERIO_DATA";
    default: return nullptr;
  }
}

// Built-in virtual Amiga includes so INCLUDE "hardware/custom.i", "exec/exec_lib.i", etc. work out-of-the-box
inline bool get_builtin_include(const std::string& raw_path, std::string& out_content) {
  std::string p = upper_str(raw_path);
  for (char& c : p) {
    if (c == '\\') c = '/';
  }
  if (p.find("CUSTOM.I") != std::string::npos || p == "HARDWARE.I") {
    out_content =
        "; Built-in Amiga hardware/custom.i equates\n"
        "CUSTOM          EQU $DFF000\n"
        "DMACONR         EQU $002\n"
        "VPOSR           EQU $004\n"
        "VHPOSR          EQU $006\n"
        "JOY0DAT         EQU $00A\n"
        "JOY1DAT         EQU $00C\n"
        "ADKCONR         EQU $010\n"
        "POTGOR          EQU $016\n"
        "INTENAR         EQU $01C\n"
        "INTREQR         EQU $01E\n"
        "DSKPTH          EQU $020\n"
        "DSKLEN          EQU $024\n"
        "BLTCON0         EQU $040\n"
        "BLTCON1         EQU $042\n"
        "BLTAFWM         EQU $044\n"
        "BLTALWM         EQU $046\n"
        "BLTCPTH         EQU $048\n"
        "BLTBPTH         EQU $04C\n"
        "BLTAPTH         EQU $050\n"
        "BLTDPTH         EQU $054\n"
        "BLTSIZE         EQU $058\n"
        "BLTCMOD         EQU $060\n"
        "BLTBMOD         EQU $062\n"
        "BLTAMOD         EQU $064\n"
        "BLTDMOD         EQU $066\n"
        "COP1LC          EQU $080\n"
        "COP1LCH         EQU $080\n"
        "COP2LC          EQU $084\n"
        "COP2LCH         EQU $084\n"
        "COPJMP1         EQU $088\n"
        "COPJMP2         EQU $08A\n"
        "DIWSTRT         EQU $08E\n"
        "DIWSTOP         EQU $090\n"
        "DDFSTRT         EQU $092\n"
        "DDFSTOP         EQU $094\n"
        "DMACON          EQU $096\n"
        "INTENA          EQU $09A\n"
        "INTREQ          EQU $09C\n"
        "ADKCON          EQU $09E\n"
        "AUD0LCH         EQU $0A0\n"
        "AUD0LEN         EQU $0A4\n"
        "AUD0PER         EQU $0A6\n"
        "AUD0VOL         EQU $0A8\n"
        "BPL1PTH         EQU $0E0\n"
        "BPLCON0         EQU $100\n"
        "BPLCON1         EQU $102\n"
        "BPLCON2         EQU $104\n"
        "BPL1MOD         EQU $108\n"
        "BPL2MOD         EQU $10A\n"
        "COLOR00         EQU $180\n"
        "COLOR01         EQU $182\n"
        "COLOR02         EQU $184\n"
        "COLOR03         EQU $186\n"
        "CIAA_PRA        EQU $BFE001\n"
        "CIAB_PRA        EQU $BFD000\n";
    return true;
  }
  if (p.find("EXEC") != std::string::npos) {
    out_content =
        "; Built-in Amiga exec/exec_lib.i LVO equates\n"
        "ExecBase        EQU $000004\n"
        "_LVOSupervisor  EQU -30\n"
        "_LVOForbid      EQU -132\n"
        "_LVOPermit      EQU -138\n"
        "_LVODisable     EQU -120\n"
        "_LVOEnable      EQU -126\n"
        "_LVOAllocMem    EQU -198\n"
        "_LVOFreeMem     EQU -210\n"
        "_LVOFindTask    EQU -294\n"
        "_LVOWait        EQU -318\n"
        "_LVOSignal      EQU -324\n"
        "_LVOGetMsg      EQU -372\n"
        "_LVOReplyMsg    EQU -378\n"
        "_LVOWaitPort    EQU -384\n"
        "_LVOCloseLibrary EQU -414\n"
        "_LVOOpenDevice  EQU -444\n"
        "_LVOCloseDevice EQU -450\n"
        "_LVODoIO        EQU -456\n"
        "_LVOOpenLibrary EQU -552\n";
    return true;
  }
  if (p.find("DOS") != std::string::npos) {
    out_content =
        "; Built-in Amiga dos/dos_lib.i LVO equates\n"
        "_LVOOpen        EQU -30\n"
        "_LVOClose       EQU -36\n"
        "_LVORead        EQU -42\n"
        "_LVOWrite       EQU -48\n"
        "_LVOInput       EQU -54\n"
        "_LVOOutput      EQU -60\n"
        "_LVODelay       EQU -198\n"
        "MODE_OLDFILE    EQU 1005\n"
        "MODE_NEWFILE    EQU 1006\n";
    return true;
  }
  if (p.find("INTUITION") != std::string::npos || p.find("GFX") != std::string::npos) {
    out_content =
        "; Built-in Amiga intuition/graphics LVO equates\n"
        "_LVOOpenWindow  EQU -204\n"
        "_LVOCloseWindow EQU -72\n"
        "_LVOOpenScreen  EQU -198\n"
        "_LVOCloseScreen EQU -66\n"
        "_LVOWaitTOF     EQU -270\n"
        "_LVOOwnBlitter  EQU -456\n"
        "_LVODisownBlitter EQU -462\n";
    return true;
  }
  return false;
}

// ============================================================================
// 680x0 Disassembler
// ============================================================================
inline DisasmLine disassemble_one(uint32_t addr, const std::function<uint16_t(uint32_t)>& read16) {
  DisasmLine out;
  out.address = addr & ~1u;
  uint32_t pc = out.address;
  auto fetch = [&]() -> uint16_t {
    uint16_t w = read16(pc);
    out.words.push_back(w);
    pc += 2;
    return w;
  };

  uint16_t op = fetch();
  static const char* kCond[16] = {"T",  "F",  "HI", "LS", "CC", "CS", "NE", "EQ",
                                  "VC", "VS", "PL", "MI", "GE", "LT", "GT", "LE"};
  static const char* kBcc[16] = {"BRA", "BSR", "BHI", "BLS", "BCC", "BCS", "BNE", "BEQ",
                                 "BVC", "BVS", "BPL", "BMI", "BGE", "BLT", "BGT", "BLE"};

  auto size_str = [](int sz) -> const char* {
    return (sz == 0) ? ".B" : (sz == 1 ? ".W" : ".L");
  };

  auto annotate_addr = [&](uint32_t target) {
    if (const char* hw = amiga_hw_symbol(target)) {
      if (!out.comment.empty()) out.comment += ", ";
      out.comment += hw;
    }
  };

  auto decode_ea = [&](int mode, int reg, int sz) -> std::string {
    char buf[64];
    switch (mode) {
      case 0:
        std::snprintf(buf, sizeof(buf), "D%d", reg);
        return buf;
      case 1:
        std::snprintf(buf, sizeof(buf), "A%d", reg);
        return buf;
      case 2:
        std::snprintf(buf, sizeof(buf), "(A%d)", reg);
        return buf;
      case 3:
        std::snprintf(buf, sizeof(buf), "(A%d)+", reg);
        return buf;
      case 4:
        std::snprintf(buf, sizeof(buf), "-(A%d)", reg);
        return buf;
      case 5: {
        int16_t d = static_cast<int16_t>(fetch());
        if (d < 0) std::snprintf(buf, sizeof(buf), "-$%X(A%d)", static_cast<unsigned>(-d), reg);
        else std::snprintf(buf, sizeof(buf), "$%X(A%d)", static_cast<unsigned>(d), reg);
        return buf;
      }
      case 6: {
        uint16_t ext = fetch();
        char xtype = (ext & 0x8000) ? 'A' : 'D';
        int xreg = (ext >> 12) & 7;
        char xsz = (ext & 0x0800) ? 'L' : 'W';
        int scale = 1 << ((ext >> 9) & 3);
        int8_t d = static_cast<int8_t>(ext & 0xFF);
        if (scale > 1) {
          std::snprintf(buf, sizeof(buf), "%d(A%d,%c%d.%c*%d)", static_cast<int>(d), reg, xtype, xreg, xsz, scale);
        } else {
          std::snprintf(buf, sizeof(buf), "%d(A%d,%c%d.%c)", static_cast<int>(d), reg, xtype, xreg, xsz);
        }
        return buf;
      }
      case 7:
        switch (reg) {
          case 0: {
            uint16_t w = fetch();
            uint32_t sx = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(w)));
            annotate_addr(sx);
            std::snprintf(buf, sizeof(buf), "($%04X).W", static_cast<unsigned>(w));
            return buf;
          }
          case 1: {
            uint32_t hi = fetch();
            uint32_t lo = fetch();
            uint32_t a = (hi << 16) | lo;
            annotate_addr(a);
            std::snprintf(buf, sizeof(buf), "$%08X", static_cast<unsigned>(a));
            return buf;
          }
          case 2: {
            uint32_t base_pc = pc;
            int16_t d = static_cast<int16_t>(fetch());
            uint32_t target = base_pc + static_cast<int32_t>(d);
            annotate_addr(target);
            std::snprintf(buf, sizeof(buf), "$%08X(PC)", static_cast<unsigned>(target));
            return buf;
          }
          case 3: {
            uint32_t base_pc = pc;
            uint16_t ext = fetch();
            char xtype = (ext & 0x8000) ? 'A' : 'D';
            int xreg = (ext >> 12) & 7;
            char xsz = (ext & 0x0800) ? 'L' : 'W';
            int8_t d = static_cast<int8_t>(ext & 0xFF);
            uint32_t target = base_pc + static_cast<int32_t>(d);
            std::snprintf(buf, sizeof(buf), "$%08X(PC,%c%d.%c)", static_cast<unsigned>(target), xtype, xreg, xsz);
            return buf;
          }
          case 4: {
            if (sz == 0) {
              uint16_t w = fetch();
              std::snprintf(buf, sizeof(buf), "#$%02X", static_cast<unsigned>(w & 0xFF));
            } else if (sz == 1) {
              uint16_t w = fetch();
              std::snprintf(buf, sizeof(buf), "#$%04X", static_cast<unsigned>(w));
            } else {
              uint32_t hi = fetch();
              uint32_t lo = fetch();
              uint32_t v = (hi << 16) | lo;
              annotate_addr(v);
              std::snprintf(buf, sizeof(buf), "#$%08X", static_cast<unsigned>(v));
            }
            return buf;
          }
        }
        break;
    }
    return "???";
  };

  auto format_reglist = [](uint16_t mask, bool predec) -> std::string {
    uint16_t m = 0;
    if (predec) {
      for (int i = 0; i < 16; ++i) {
        if (mask & (1u << i)) m |= (1u << (15 - i));
      }
    } else {
      m = mask;
    }
    std::string res;
    auto append_group = [&](char prefix, uint8_t bits) {
      int i = 0;
      while (i < 8) {
        if (!(bits & (1u << i))) { ++i; continue; }
        int j = i;
        while (j + 1 < 8 && (bits & (1u << (j + 1)))) ++j;
        if (!res.empty()) res += "/";
        res += prefix + std::to_string(i);
        if (j > i) res += "-" + std::string(1, prefix) + std::to_string(j);
        i = j + 1;
      }
    };
    append_group('D', static_cast<uint8_t>(m & 0xFF));
    append_group('A', static_cast<uint8_t>((m >> 8) & 0xFF));
    return res.empty() ? "#0" : res;
  };

  uint8_t top = static_cast<uint8_t>(op >> 12);
  if (op == 0x4E71) { out.mnemonic = "NOP"; }
  else if (op == 0x4E75) { out.mnemonic = "RTS"; out.is_branch = true; }
  else if (op == 0x4E73) { out.mnemonic = "RTE"; out.is_branch = true; }
  else if (op == 0x4E77) { out.mnemonic = "RTR"; out.is_branch = true; }
  else if (op == 0x4E70) { out.mnemonic = "RESET"; }
  else if (op == 0x4E72) {
    uint16_t imm = fetch();
    out.mnemonic = "STOP";
    out.operands = "#" + hex_u16(imm);
  } else if (op == 0x4E76) { out.mnemonic = "TRAPV"; }
  else if (op == 0x4AFC) { out.mnemonic = "ILLEGAL"; }
  else if ((op & 0xFFF0) == 0x4E40) {
    out.mnemonic = "TRAP";
    out.operands = "#" + std::to_string(op & 15);
    out.is_call = true;
  } else if ((op & 0xFFF8) == 0x4E50) {
    int16_t d = static_cast<int16_t>(fetch());
    out.mnemonic = "LINK";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "A%d,#%d", op & 7, static_cast<int>(d));
    out.operands = buf;
  } else if ((op & 0xFFF8) == 0x4E58) {
    out.mnemonic = "UNLK";
    out.operands = "A" + std::to_string(op & 7);
  } else if ((op & 0xFFF0) == 0x4E60) {
    out.mnemonic = "MOVE.L";
    if (op & 8) out.operands = "USP,A" + std::to_string(op & 7);
    else out.operands = "A" + std::to_string(op & 7) + ",USP";
  } else if (op == 0x4E7A || op == 0x4E7B) {
    uint16_t ext = fetch();
    char rtype = (ext & 0x8000) ? 'A' : 'D';
    int rnum = (ext >> 12) & 7;
    uint16_t creg = ext & 0x0FFF;
    const char* cname = "CTRL";
    switch (creg) {
      case 0x000: cname = "SFC"; break;
      case 0x001: cname = "DFC"; break;
      case 0x002: cname = "CACR"; break;
      case 0x800: cname = "USP"; break;
      case 0x801: cname = "VBR"; break;
      case 0x802: cname = "CAAR"; break;
      case 0x803: cname = "MSP"; break;
      case 0x804: cname = "ISP"; break;
      case 0x808: cname = "PCR"; break;
    }
    out.mnemonic = "MOVEC";
    std::string rn = std::string(1, rtype) + std::to_string(rnum);
    out.operands = (op == 0x4E7A) ? (std::string(cname) + "," + rn) : (rn + "," + cname);
  } else if ((op & 0xFFC0) == 0x4E80) {
    out.mnemonic = "JSR";
    out.operands = decode_ea((op >> 3) & 7, op & 7, 2);
    out.is_call = true;
  } else if ((op & 0xFFC0) == 0x4EC0) {
    out.mnemonic = "JMP";
    out.operands = decode_ea((op >> 3) & 7, op & 7, 2);
    out.is_branch = true;
  } else if (top == 6) {
    int cc = (op >> 8) & 15;
    int8_t d8 = static_cast<int8_t>(op & 0xFF);
    uint32_t base_pc = out.address + 2;
    int32_t disp = d8;
    const char* sfx = ".S";
    if (d8 == 0) {
      disp = static_cast<int16_t>(fetch());
      sfx = ".W";
    } else if (d8 == -1) {
      uint32_t hi = fetch();
      uint32_t lo = fetch();
      disp = static_cast<int32_t>((hi << 16) | lo);
      sfx = ".L";
    }
    uint32_t target = base_pc + disp;
    out.mnemonic = std::string(kBcc[cc]) + sfx;
    out.operands = hex_u32(target);
    if (cc == 1) out.is_call = true;
    else out.is_branch = true;
  } else if ((op & 0xF0F8) == 0x50C8) {
    int cc = (op >> 8) & 15;
    uint32_t base_pc = pc;
    int16_t d16 = static_cast<int16_t>(fetch());
    uint32_t target = base_pc + d16;
    out.mnemonic = (cc == 1) ? "DBF" : (std::string("DB") + kCond[cc]);
    out.operands = "D" + std::to_string(op & 7) + "," + hex_u32(target);
    out.is_branch = true;
  } else if ((op & 0xF0C0) == 0x50C0) {
    int cc = (op >> 8) & 15;
    out.mnemonic = std::string("S") + kCond[cc];
    out.operands = decode_ea((op >> 3) & 7, op & 7, 0);
  } else if (top == 5) {
    int q = (op >> 9) & 7;
    if (q == 0) q = 8;
    int sz = (op >> 6) & 3;
    out.mnemonic = std::string((op & 0x0100) ? "SUBQ" : "ADDQ") + size_str(sz);
    out.operands = "#" + std::to_string(q) + "," + decode_ea((op >> 3) & 7, op & 7, sz);
  } else if (top == 7 && (op & 0x0100) == 0) {
    int8_t imm = static_cast<int8_t>(op & 0xFF);
    out.mnemonic = "MOVEQ";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "#%d,D%d", static_cast<int>(imm), (op >> 9) & 7);
    out.operands = buf;
  } else if (top == 1 || top == 2 || top == 3) {
    int sz = (top == 1) ? 0 : (top == 3 ? 1 : 2);
    int dst_reg = (op >> 9) & 7;
    int dst_mode = (op >> 6) & 7;
    std::string src = decode_ea((op >> 3) & 7, op & 7, sz);
    std::string dst = decode_ea(dst_mode, dst_reg, sz);
    out.mnemonic = std::string(dst_mode == 1 ? "MOVEA" : "MOVE") + size_str(sz);
    out.operands = src + "," + dst;
  } else if ((op & 0xF1C0) == 0x41C0) {
    out.mnemonic = "LEA";
    out.operands = decode_ea((op >> 3) & 7, op & 7, 2) + ",A" + std::to_string((op >> 9) & 7);
  } else if ((op & 0xFFC0) == 0x4840) {
    if (((op >> 3) & 7) == 0) {
      out.mnemonic = "SWAP";
      out.operands = "D" + std::to_string(op & 7);
    } else {
      out.mnemonic = "PEA";
      out.operands = decode_ea((op >> 3) & 7, op & 7, 2);
    }
  } else if ((op & 0xFE38) == 0x4800 && ((op >> 6) & 3) >= 2) {
    out.mnemonic = ((op >> 6) & 1) ? "EXT.L" : "EXT.W";
    out.operands = "D" + std::to_string(op & 7);
  } else if ((op & 0xFFF8) == 0x49C0) {
    out.mnemonic = "EXTB.L";
    out.operands = "D" + std::to_string(op & 7);
  } else if ((op & 0xFB80) == 0x4880 && ((op >> 3) & 7) >= 2) {
    int sz = ((op >> 6) & 1) ? 2 : 1;
    bool to_reg = (op & 0x0400) != 0;
    uint16_t mask = fetch();
    int mode = (op >> 3) & 7;
    std::string ea = decode_ea(mode, op & 7, sz);
    std::string rl = format_reglist(mask, mode == 4);
    out.mnemonic = std::string("MOVEM") + size_str(sz);
    out.operands = to_reg ? (ea + "," + rl) : (rl + "," + ea);
  } else if ((op & 0xFF00) == 0x4200 && ((op >> 6) & 3) < 3) {
    int sz = (op >> 6) & 3;
    out.mnemonic = std::string("CLR") + size_str(sz);
    out.operands = decode_ea((op >> 3) & 7, op & 7, sz);
  } else if ((op & 0xFF00) == 0x4400 && ((op >> 6) & 3) < 3) {
    int sz = (op >> 6) & 3;
    out.mnemonic = std::string("NEG") + size_str(sz);
    out.operands = decode_ea((op >> 3) & 7, op & 7, sz);
  } else if ((op & 0xFF00) == 0x4600 && ((op >> 6) & 3) < 3) {
    int sz = (op >> 6) & 3;
    out.mnemonic = std::string("NOT") + size_str(sz);
    out.operands = decode_ea((op >> 3) & 7, op & 7, sz);
  } else if ((op & 0xFF00) == 0x4A00 && ((op >> 6) & 3) < 3) {
    int sz = (op >> 6) & 3;
    out.mnemonic = std::string("TST") + size_str(sz);
    out.operands = decode_ea((op >> 3) & 7, op & 7, sz);
  } else if ((op & 0xFFC0) == 0x40C0) {
    out.mnemonic = "MOVE.W";
    out.operands = "SR," + decode_ea((op >> 3) & 7, op & 7, 1);
  } else if ((op & 0xFFC0) == 0x44C0) {
    out.mnemonic = "MOVE.W";
    out.operands = decode_ea((op >> 3) & 7, op & 7, 1) + ",CCR";
  } else if ((op & 0xFFC0) == 0x46C0) {
    out.mnemonic = "MOVE.W";
    out.operands = decode_ea((op >> 3) & 7, op & 7, 1) + ",SR";
  } else if (top == 0) {
    int sub = (op >> 8) & 15;
    if ((op & 0x0100) || sub == 8) {
      static const char* kBitOp[4] = {"BTST", "BCHG", "BCLR", "BSET"};
      int bop = (op >> 6) & 3;
      std::string bit_src;
      if (op & 0x0100) {
        bit_src = "D" + std::to_string((op >> 9) & 7);
      } else {
        uint16_t bimm = fetch();
        bit_src = "#" + std::to_string(bimm & 0xFF);
      }
      out.mnemonic = kBitOp[bop];
      out.operands = bit_src + "," + decode_ea((op >> 3) & 7, op & 7, 0);
    } else if (sub == 0 || sub == 2 || sub == 4 || sub == 6 || sub == 10 || sub == 12) {
      static const char* kImmOp[16] = {"ORI", "", "ANDI", "", "SUBI", "", "ADDI", "",
                                       "", "", "EORI", "", "CMPI", "", "", ""};
      int sz = (op >> 6) & 3;
      std::string imm = decode_ea(7, 4, sz);
      if ((op & 0x3F) == 0x3C) {
        out.mnemonic = std::string(kImmOp[sub]) + size_str(sz);
        out.operands = imm + "," + (sz == 0 ? "CCR" : "SR");
      } else {
        out.mnemonic = std::string(kImmOp[sub]) + size_str(sz);
        out.operands = imm + "," + decode_ea((op >> 3) & 7, op & 7, sz);
      }
    } else {
      out.mnemonic = "DC.W";
      out.operands = hex_u16(op);
    }
  } else if (top == 8 || top == 9 || top == 11 || top == 12 || top == 13) {
    int reg = (op >> 9) & 7;
    int opmode = (op >> 6) & 7;
    int mode = (op >> 3) & 7;
    int r2 = op & 7;
    if ((top == 9 || top == 11 || top == 13) && (opmode == 3 || opmode == 7)) {
      int sz = (opmode == 3) ? 1 : 2;
      const char* base = (top == 9) ? "SUBA" : (top == 11 ? "CMPA" : "ADDA");
      out.mnemonic = std::string(base) + size_str(sz);
      out.operands = decode_ea(mode, r2, sz) + ",A" + std::to_string(reg);
    } else if (top == 8 && (opmode == 3 || opmode == 7)) {
      out.mnemonic = (opmode == 3) ? "DIVU.W" : "DIVS.W";
      out.operands = decode_ea(mode, r2, 1) + ",D" + std::to_string(reg);
    } else if (top == 12 && (opmode == 3 || opmode == 7)) {
      out.mnemonic = (opmode == 3) ? "MULU.W" : "MULS.W";
      out.operands = decode_ea(mode, r2, 1) + ",D" + std::to_string(reg);
    } else if (top == 11 && opmode >= 4 && mode == 1) {
      int sz = opmode - 4;
      out.mnemonic = std::string("CMPM") + size_str(sz);
      out.operands = "(A" + std::to_string(r2) + ")+,(A" + std::to_string(reg) + ")+";
    } else if (top == 12 && (op & 0x0130) == 0x0100 && opmode >= 4) {
      out.mnemonic = "EXG";
      if (opmode == 5) out.operands = "D" + std::to_string(reg) + ",D" + std::to_string(r2);
      else if (opmode == 6) out.operands = "A" + std::to_string(reg) + ",A" + std::to_string(r2);
      else out.operands = "D" + std::to_string(reg) + ",A" + std::to_string(r2);
    } else {
      int sz = opmode & 3;
      if (sz < 3) {
        const char* base = (top == 8) ? "OR" : (top == 9 ? "SUB" : (top == 11 ? (opmode >= 4 ? "EOR" : "CMP") : (top == 12 ? "AND" : "ADD")));
        out.mnemonic = std::string(base) + size_str(sz);
        std::string ea = decode_ea(mode, r2, sz);
        std::string dn = "D" + std::to_string(reg);
        out.operands = (opmode >= 4) ? (dn + "," + ea) : (ea + "," + dn);
      } else {
        out.mnemonic = "DC.W";
        out.operands = hex_u16(op);
      }
    }
  } else if (top == 14) {
    static const char* kShift[4] = {"AS", "LS", "ROX", "RO"};
    char dir = (op & 0x0100) ? 'L' : 'R';
    if (((op >> 6) & 3) == 3) {
      int kind = (op >> 9) & 3;
      out.mnemonic = std::string(kShift[kind]) + dir + ".W";
      out.operands = decode_ea((op >> 3) & 7, op & 7, 1);
    } else {
      int sz = (op >> 6) & 3;
      int kind = (op >> 3) & 3;
      int cnt = (op >> 9) & 7;
      out.mnemonic = std::string(kShift[kind]) + dir + size_str(sz);
      if (op & 0x0020) {
        out.operands = "D" + std::to_string(cnt) + ",D" + std::to_string(op & 7);
      } else {
        if (cnt == 0) cnt = 8;
        out.operands = "#" + std::to_string(cnt) + ",D" + std::to_string(op & 7);
      }
    }
  } else {
    out.mnemonic = "DC.W";
    out.operands = hex_u16(op);
  }

  out.byte_len = pc - out.address;
  return out;
}

inline std::vector<DisasmLine> disassemble_buffer(const uint8_t* data, size_t size, uint32_t base_addr, size_t max_insns = 256) {
  std::vector<DisasmLine> res;
  size_t off = 0;
  auto rd16 = [&](uint32_t addr) -> uint16_t {
    uint32_t rel = addr - base_addr;
    if (rel + 1 < size) {
      return static_cast<uint16_t>((static_cast<uint16_t>(data[rel]) << 8) | data[rel + 1]);
    }
    return 0;
  };
  while (off + 1 < size && res.size() < max_insns) {
    DisasmLine dl = disassemble_one(base_addr + static_cast<uint32_t>(off), rd16);
    res.push_back(dl);
    off += std::max<uint32_t>(2u, dl.byte_len);
  }
  return res;
}

inline std::string format_disasm_as_asm_source(const std::vector<DisasmLine>& lines, uint32_t org_addr) {
  std::ostringstream oss;
  char hdr[128];
  std::snprintf(hdr, sizeof(hdr), "; Disassembled 680x0 Code (%zu instructions)\n        ORG     $%08X\n\n",
                lines.size(), static_cast<unsigned>(org_addr));
  oss << hdr;
  for (const auto& l : lines) {
    std::string hex_w;
    for (size_t i = 0; i < l.words.size(); ++i) {
      char wb[8];
      std::snprintf(wb, sizeof(wb), "%s%04X", (i ? " " : ""), static_cast<unsigned>(l.words[i]));
      hex_w += wb;
    }
    char row[256];
    std::snprintf(row, sizeof(row), "L_%06X: %-8s %-24s ; $%08X: %-14s%s%s\n",
                  static_cast<unsigned>(l.address & 0xFFFFFFu),
                  l.mnemonic.c_str(),
                  l.operands.c_str(),
                  static_cast<unsigned>(l.address),
                  hex_w.c_str(),
                  l.comment.empty() ? "" : " | ",
                  l.comment.c_str());
    oss << row;
  }
  return oss.str();
}

// ============================================================================
// Two-Pass 680x0 Macro Assembler, Preprocessor & Expression Evaluator
// ============================================================================
namespace detail {

struct PreprocLine {
  int orig_line = 1;
  std::string text;
};

struct MacroDef {
  std::vector<std::string> body;
};

inline std::vector<std::string> split_csv_respecting_quotes_and_parens(const std::string& s) {
  std::vector<std::string> out;
  std::string cur;
  int paren = 0;
  char quote = 0;
  for (size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (quote) {
      cur.push_back(c);
      if (c == quote) quote = 0;
      continue;
    }
    if (c == '\'' || c == '"') {
      quote = c;
      cur.push_back(c);
      continue;
    }
    if (c == '(') ++paren;
    else if (c == ')' && paren > 0) --paren;
    if (c == ',' && paren == 0) {
      out.push_back(trim_str(cur));
      cur.clear();
    } else {
      cur.push_back(c);
    }
  }
  std::string last = trim_str(cur);
  if (!last.empty() || !out.empty()) out.push_back(last);
  return out;
}

inline std::string strip_comment(const std::string& line) {
  std::string t = trim_str(line);
  if (t.empty() || t[0] == '*' || t[0] == ';') return "";
  char quote = 0;
  for (size_t i = 0; i < line.size(); ++i) {
    char c = line[i];
    if (quote) {
      if (c == quote) quote = 0;
      continue;
    }
    if (c == '\'' || c == '"') {
      quote = c;
      continue;
    }
    if (c == ';') return line.substr(0, i);
  }
  return line;
}

inline void split_asm_statement(const std::string& raw, std::string& out_label,
                                std::string& out_mnemonic, std::string& out_operands) {
  out_label.clear();
  out_mnemonic.clear();
  out_operands.clear();
  std::string s = strip_comment(raw);
  if (trim_str(s).empty()) return;

  size_t pos = 0;
  const bool starts_ws = (s[0] == ' ' || s[0] == '\t');
  if (!starts_ws) {
    while (pos < s.size() && s[pos] != ' ' && s[pos] != '\t' && s[pos] != ':') ++pos;
    out_label = s.substr(0, pos);
    if (pos < s.size() && s[pos] == ':') ++pos;
  } else {
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
    // Check if indented label with colon: e.g. "  .loop:"
    size_t scan = pos;
    while (scan < s.size() && s[scan] != ' ' && s[scan] != '\t' && s[scan] != ':' && s[scan] != '=') ++scan;
    if (scan < s.size() && s[scan] == ':') {
      out_label = s.substr(pos, scan - pos);
      pos = scan + 1;
    }
  }

  while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t')) ++pos;
  if (pos >= s.size()) return;

  if (s[pos] == '=') {
    out_mnemonic = "=";
    out_operands = trim_str(s.substr(pos + 1));
    return;
  }
  size_t mstart = pos;
  while (pos < s.size() && s[pos] != ' ' && s[pos] != '\t') ++pos;
  out_mnemonic = s.substr(mstart, pos - mstart);
  out_operands = trim_str(s.substr(pos));

  // Handle "LABEL = EXPR" where '=' is glued or separated
  if (out_label.empty() && !out_operands.empty() && out_operands[0] == '=') {
    out_label = out_mnemonic;
    out_mnemonic = "=";
    out_operands = trim_str(out_operands.substr(1));
  }
}

class ExprParser {
 public:
  ExprParser(const std::string& s, uint32_t cur_pc, const std::string& scope_label,
             const std::map<std::string, int64_t>& syms, bool case_insens, bool allow_undef)
      : s_(s), pc_(cur_pc), scope_(scope_label), syms_(syms), ci_(case_insens), allow_undef_(allow_undef) {}

  bool parse(int64_t& val, std::string& err) {
    pos_ = 0;
    err_.clear();
    val = parse_or();
    skip_ws();
    if (pos_ < s_.size() && err_.empty()) {
      err_ = "Unexpected token in expression: '" + s_.substr(pos_) + "'";
    }
    err = err_;
    return err_.empty();
  }

  bool had_undefined() const { return had_undef_; }

 private:
  std::string s_;
  size_t pos_ = 0;
  uint32_t pc_ = 0;
  std::string scope_;
  const std::map<std::string, int64_t>& syms_;
  bool ci_ = true;
  bool allow_undef_ = false;
  bool had_undef_ = false;
  std::string err_;

  void skip_ws() {
    while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t')) ++pos_;
  }

  int64_t parse_or() {
    int64_t v = parse_xor();
    for (;;) {
      skip_ws();
      if (pos_ < s_.size() && s_[pos_] == '|' && (pos_ + 1 >= s_.size() || s_[pos_ + 1] != '|')) {
        ++pos_;
        v |= parse_xor();
      } else break;
    }
    return v;
  }

  int64_t parse_xor() {
    int64_t v = parse_and();
    for (;;) {
      skip_ws();
      if (pos_ < s_.size() && s_[pos_] == '^') {
        ++pos_;
        v ^= parse_and();
      } else break;
    }
    return v;
  }

  int64_t parse_and() {
    int64_t v = parse_shift();
    for (;;) {
      skip_ws();
      if (pos_ < s_.size() && s_[pos_] == '&' && (pos_ + 1 >= s_.size() || s_[pos_ + 1] != '&')) {
        ++pos_;
        v &= parse_shift();
      } else break;
    }
    return v;
  }

  int64_t parse_shift() {
    int64_t v = parse_add();
    for (;;) {
      skip_ws();
      if (pos_ + 1 < s_.size() && s_[pos_] == '<' && s_[pos_ + 1] == '<') {
        pos_ += 2;
        v <<= (parse_add() & 63);
      } else if (pos_ + 1 < s_.size() && s_[pos_] == '>' && s_[pos_ + 1] == '>') {
        pos_ += 2;
        v >>= (parse_add() & 63);
      } else break;
    }
    return v;
  }

  int64_t parse_add() {
    int64_t v = parse_mul();
    for (;;) {
      skip_ws();
      if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) {
        char op = s_[pos_++];
        int64_t r = parse_mul();
        v = (op == '+') ? (v + r) : (v - r);
      } else break;
    }
    return v;
  }

  int64_t parse_mul() {
    int64_t v = parse_unary();
    for (;;) {
      skip_ws();
      if (pos_ < s_.size() && (s_[pos_] == '*' || s_[pos_] == '/' || s_[pos_] == '%')) {
        char op = s_[pos_++];
        int64_t r = parse_unary();
        if (op == '*') v *= r;
        else if (op == '/') v = (r != 0) ? (v / r) : 0;
        else v = (r != 0) ? (v % r) : 0;
      } else break;
    }
    return v;
  }

  int64_t parse_unary() {
    skip_ws();
    if (pos_ < s_.size()) {
      if (s_[pos_] == '+') { ++pos_; return parse_unary(); }
      if (s_[pos_] == '-') { ++pos_; return -parse_unary(); }
      if (s_[pos_] == '~') { ++pos_; return ~parse_unary(); }
      if (s_[pos_] == '!') { ++pos_; return !parse_unary(); }
    }
    return parse_primary();
  }

  int64_t parse_primary() {
    skip_ws();
    if (pos_ >= s_.size()) {
      if (err_.empty()) err_ = "Expected expression";
      return 0;
    }
    char c = s_[pos_];
    if (c == '(') {
      ++pos_;
      int64_t v = parse_or();
      skip_ws();
      if (pos_ < s_.size() && s_[pos_] == ')') ++pos_;
      else if (err_.empty()) err_ = "Missing closing ')'";
      return v;
    }
    if (c == '*') {
      ++pos_;
      return static_cast<int64_t>(pc_);
    }
    if (c == '$') {
      ++pos_;
      uint64_t v = 0;
      size_t start = pos_;
      while (pos_ < s_.size() && std::isxdigit(static_cast<unsigned char>(s_[pos_]))) {
        char hc = s_[pos_++];
        uint64_t d = (hc <= '9') ? (hc - '0') : ((std::toupper(static_cast<unsigned char>(hc)) - 'A') + 10);
        v = (v << 4) | d;
      }
      if (pos_ == start && err_.empty()) err_ = "Invalid hex literal";
      return static_cast<int64_t>(v);
    }
    if (c == '%') {
      ++pos_;
      uint64_t v = 0;
      size_t start = pos_;
      while (pos_ < s_.size() && (s_[pos_] == '0' || s_[pos_] == '1')) {
        v = (v << 1) | static_cast<uint64_t>(s_[pos_++] - '0');
      }
      if (pos_ == start && err_.empty()) err_ = "Invalid binary literal";
      return static_cast<int64_t>(v);
    }
    if (c == '@') {
      ++pos_;
      uint64_t v = 0;
      while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '7') {
        v = (v << 3) | static_cast<uint64_t>(s_[pos_++] - '0');
      }
      return static_cast<int64_t>(v);
    }
    if (c == '\'' || c == '"') {
      char q = s_[pos_++];
      uint64_t v = 0;
      while (pos_ < s_.size() && s_[pos_] != q) {
        v = (v << 8) | static_cast<uint8_t>(s_[pos_++]);
      }
      if (pos_ < s_.size() && s_[pos_] == q) ++pos_;
      return static_cast<int64_t>(v);
    }
    if (std::isdigit(static_cast<unsigned char>(c))) {
      if (c == '0' && pos_ + 1 < s_.size() && (s_[pos_ + 1] == 'x' || s_[pos_ + 1] == 'X')) {
        pos_ += 2;
        uint64_t v = 0;
        while (pos_ < s_.size() && std::isxdigit(static_cast<unsigned char>(s_[pos_]))) {
          char hc = s_[pos_++];
          uint64_t d = (hc <= '9') ? (hc - '0') : ((std::toupper(static_cast<unsigned char>(hc)) - 'A') + 10);
          v = (v << 4) | d;
        }
        return static_cast<int64_t>(v);
      }
      uint64_t v = 0;
      while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
        v = v * 10 + static_cast<uint64_t>(s_[pos_++] - '0');
      }
      return static_cast<int64_t>(v);
    }
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '.') {
      size_t start = pos_;
      while (pos_ < s_.size() &&
             (std::isalnum(static_cast<unsigned char>(s_[pos_])) || s_[pos_] == '_' || s_[pos_] == '.')) {
        ++pos_;
      }
      std::string sym = s_.substr(start, pos_ - start);
      // Strip trailing .W or .L size suffix on symbol if used as "label.w"
      if (sym.size() > 2 && sym[sym.size() - 2] == '.') {
        char sc = static_cast<char>(std::toupper(static_cast<unsigned char>(sym.back())));
        if (sc == 'W' || sc == 'L') sym.resize(sym.size() - 2);
      }
      if (!sym.empty() && sym[0] == '.' && !scope_.empty()) {
        sym = scope_ + sym;
      }
      std::string key = ci_ ? upper_str(sym) : sym;
      auto it = syms_.find(key);
      if (it != syms_.end()) return it->second;
      had_undef_ = true;
      if (!allow_undef_ && err_.empty()) {
        err_ = "Undefined symbol: '" + sym + "'";
      }
      return static_cast<int64_t>(pc_);
    }
    if (err_.empty()) err_ = std::string("Unexpected character '") + c + "'";
    ++pos_;
    return 0;
  }
};

struct ParsedEA {
  int mode = -1;
  int reg = -1;
  std::vector<uint16_t> ext;
  int64_t imm_val = 0;
  bool is_sr = false;
  bool is_ccr = false;
  bool is_usp = false;
  int ctrl_reg = -1;
  uint16_t reg_mask = 0;       // Normal bitmask: bit 0..7=D0..D7, bit 8..15=A0..A7
  uint16_t reg_mask_predec = 0;// Reversed bitmask for -(An)
  bool has_reg_mask = false;
};

inline int parse_data_or_addr_reg(const std::string& tok, bool& is_addr) {
  std::string u = upper_str(trim_str(tok));
  if (u == "SP") { is_addr = true; return 7; }
  if (u.size() == 2 && (u[0] == 'D' || u[0] == 'A') && u[1] >= '0' && u[1] <= '7') {
    is_addr = (u[0] == 'A');
    return u[1] - '0';
  }
  return -1;
}

inline bool try_parse_reglist(const std::string& tok, uint16_t& out_norm, uint16_t& out_predec) {
  std::string u = upper_str(trim_str(tok));
  if (u.empty()) return false;
  uint16_t mask = 0;
  size_t i = 0;
  while (i < u.size()) {
    while (i < u.size() && (u[i] == '/' || u[i] == ' ')) ++i;
    if (i >= u.size()) break;
    bool a1 = false;
    if (i + 1 >= u.size()) return false;
    int r1 = parse_data_or_addr_reg(u.substr(i, 2), a1);
    if (r1 < 0) return false;
    int b1 = (a1 ? 8 : 0) + r1;
    i += 2;
    if (i < u.size() && u[i] == '-') {
      ++i;
      if (i + 1 >= u.size()) return false;
      bool a2 = false;
      int r2 = parse_data_or_addr_reg(u.substr(i, 2), a2);
      if (r2 < 0) return false;
      int b2 = (a2 ? 8 : 0) + r2;
      i += 2;
      if (b1 > b2) std::swap(b1, b2);
      for (int b = b1; b <= b2; ++b) mask |= static_cast<uint16_t>(1u << b);
    } else {
      mask |= static_cast<uint16_t>(1u << b1);
    }
    if (i < u.size() && u[i] != '/') return false;
  }
  if (mask == 0) return false;
  out_norm = mask;
  uint16_t rev = 0;
  for (int b = 0; b < 16; ++b) {
    if (mask & (1u << b)) rev |= static_cast<uint16_t>(1u << (15 - b));
  }
  out_predec = rev;
  return true;
}

}  // namespace detail

inline AsmResult assemble(const std::string& source, const AsmOptions& opts = {}) {
  using namespace detail;
  AsmResult res;
  res.org = opts.default_org;

  // Step 1: Preprocess INCLUDE, MACRO/ENDM, REPT/ENDR
  std::vector<PreprocLine> raw_lines;
  auto split_lines = [](const std::string& txt) -> std::vector<std::string> {
    std::vector<std::string> out;
    std::istringstream iss(txt);
    std::string l;
    while (std::getline(iss, l)) {
      if (!l.empty() && l.back() == '\r') l.pop_back();
      out.push_back(l);
    }
    return out;
  };

  std::function<void(const std::string&, int)> expand_includes = [&](const std::string& txt, int depth) {
    if (depth > 8) return;
    auto lines = split_lines(txt);
    for (int idx = 0; idx < static_cast<int>(lines.size()); ++idx) {
      std::string lbl, mn, ops;
      split_asm_statement(lines[idx], lbl, mn, ops);
      std::string umn = upper_str(mn);
      if (umn == "INCLUDE") {
        std::string path = trim_str(ops);
        if (path.size() >= 2 && ((path.front() == '"' && path.back() == '"') ||
                                 (path.front() == '\'' && path.back() == '\''))) {
          path = path.substr(1, path.size() - 2);
        }
        std::string inc_txt;
        bool loaded = false;
        if (!opts.base_dir.empty()) {
          std::ifstream f(std::filesystem::path(opts.base_dir) / path);
          if (f) {
            std::ostringstream ss;
            ss << f.rdbuf();
            inc_txt = ss.str();
            loaded = true;
          }
        }
        if (!loaded) {
          std::ifstream f(path);
          if (f) {
            std::ostringstream ss;
            ss << f.rdbuf();
            inc_txt = ss.str();
            loaded = true;
          }
        }
        if (!loaded) {
          static const char* kSdkIncDirs[] = {
              "developer/sdk/ndk_3.1/include",
              "developer/sdk/ndk_3.5_3.9/include",
              "developer/sdk/ndk_3.0/include",
              "developer/sdk/ndk_2.04_2.1/include",
              "developer/sdk/ndk_1.2_1.3/include",
              "../../../developer/sdk/ndk_3.1/include",
              "../../../developer/sdk/ndk_3.5_3.9/include",
              "../../../developer/sdk/ndk_3.0/include",
              "../../../developer/sdk/ndk_2.04_2.1/include",
              "../../../developer/sdk/ndk_1.2_1.3/include",
          };
          for (const char* sdir : kSdkIncDirs) {
            std::ifstream f(std::filesystem::path(sdir) / path);
            if (f) {
              std::ostringstream ss;
              ss << f.rdbuf();
              inc_txt = ss.str();
              loaded = true;
              break;
            }
          }
        }
        if (!loaded) loaded = get_builtin_include(path, inc_txt);
        if (loaded) {
          expand_includes(inc_txt, depth + 1);
        } else {
          res.warnings.push_back("Line " + std::to_string(idx + 1) + ": INCLUDE file not found: " + path);
        }
      } else {
        raw_lines.push_back({idx + 1, lines[idx]});
      }
    }
  };
  expand_includes(source, 0);

  // Expand MACRO / ENDM and REPT / ENDR
  std::map<std::string, MacroDef> macros;
  std::vector<PreprocLine> expanded;
  int macro_uid = 0;

  for (size_t i = 0; i < raw_lines.size(); ++i) {
    std::string lbl, mn, ops;
    split_asm_statement(raw_lines[i].text, lbl, mn, ops);
    std::string umn = upper_str(mn);
    if (umn == "MACRO") {
      std::string mname = upper_str(!lbl.empty() ? lbl : ops);
      MacroDef mdef;
      ++i;
      while (i < raw_lines.size()) {
        std::string l2, m2, o2;
        split_asm_statement(raw_lines[i].text, l2, m2, o2);
        if (upper_str(m2) == "ENDM") break;
        mdef.body.push_back(raw_lines[i].text);
        ++i;
      }
      if (!mname.empty()) macros[mname] = std::move(mdef);
      continue;
    }
    if (umn == "REPT") {
      std::map<std::string, int64_t> dummy;
      int64_t cnt = 0;
      std::string e;
      ExprParser ep(ops, res.org, "", dummy, true, true);
      ep.parse(cnt, e);
      if (cnt < 0) cnt = 0;
      if (cnt > 4096) cnt = 4096;
      std::vector<PreprocLine> rbody;
      ++i;
      int nest = 1;
      while (i < raw_lines.size()) {
        std::string l2, m2, o2;
        split_asm_statement(raw_lines[i].text, l2, m2, o2);
        std::string um2 = upper_str(m2);
        if (um2 == "REPT") ++nest;
        else if (um2 == "ENDR") {
          if (--nest == 0) break;
        }
        rbody.push_back(raw_lines[i]);
        ++i;
      }
      for (int r = 0; r < cnt; ++r) {
        for (const auto& bl : rbody) expanded.push_back(bl);
      }
      continue;
    }

    // Check if mnemonic is a macro invocation (with optional .B/.W/.L suffix)
    std::string base_mn = umn;
    std::string sz_arg = "W";
    size_t dot = base_mn.find('.');
    if (dot != std::string::npos) {
      sz_arg = base_mn.substr(dot + 1);
      base_mn = base_mn.substr(0, dot);
    }
    auto mit = macros.find(base_mn);
    if (mit != macros.end()) {
      if (!lbl.empty()) {
        expanded.push_back({raw_lines[i].orig_line, lbl + ":"});
      }
      ++macro_uid;
      auto margs = ops.empty() ? std::vector<std::string>{} : split_csv_respecting_quotes_and_parens(ops);
      for (const std::string& mline : mit->second.body) {
        std::string l2, m2, o2;
        split_asm_statement(mline, l2, m2, o2);
        if (upper_str(m2) == "MEXIT") break;
        std::string sub;
        for (size_t c = 0; c < mline.size(); ++c) {
          if (mline[c] == '\\' && c + 1 < mline.size()) {
            char nxt = mline[c + 1];
            if (nxt == '@') {
              sub += "_" + std::to_string(macro_uid);
              ++c;
              continue;
            }
            if (nxt == '0') {
              sub += sz_arg;
              ++c;
              continue;
            }
            if (nxt >= '1' && nxt <= '9') {
              size_t aidx = static_cast<size_t>(nxt - '1');
              if (aidx < margs.size()) sub += margs[aidx];
              ++c;
              continue;
            }
          }
          sub.push_back(mline[c]);
        }
        expanded.push_back({raw_lines[i].orig_line, sub});
      }
      continue;
    }
    expanded.push_back(raw_lines[i]);
  }

  // Two-pass assembly
  std::map<std::string, int64_t> sym_map;
  std::map<std::string, bool> sym_is_equ;
  std::map<std::string, int> sym_line;

  auto sym_key = [&](const std::string& name) -> std::string {
    return opts.case_insensitive ? upper_str(name) : name;
  };

  for (int pass = 1; pass <= 2; ++pass) {
    res.code.clear();
    res.listing.clear();
    res.errors.clear();
    uint32_t pc = res.org;
    int64_t rs_counter = 0;
    std::string cur_scope;
    std::vector<bool> cond_stack;

    auto cond_active = [&]() -> bool {
      for (bool b : cond_stack) {
        if (!b) return false;
      }
      return true;
    };

    auto eval_expr = [&](const std::string& expr_str, int line_no, int64_t& out_val) -> bool {
      ExprParser ep(expr_str, pc, cur_scope, sym_map, opts.case_insensitive, pass == 1);
      std::string err;
      if (!ep.parse(out_val, err)) {
        if (pass == 2) {
          res.errors.push_back("Line " + std::to_string(line_no) + ": " + err);
        }
        return false;
      }
      return true;
    };

    for (const auto& pl : expanded) {
      const int lno = pl.orig_line;
      const uint32_t line_start_pc = pc;
      const size_t code_start_idx = res.code.size();

      std::string lbl, mn, ops;
      split_asm_statement(pl.text, lbl, mn, ops);
      std::string umn = upper_str(mn);

      // Conditional assembly directives
      if (umn == "IF" || umn == "IFNE" || umn == "IFEQ" || umn == "IFGT" ||
          umn == "IFGE" || umn == "IFLT" || umn == "IFLE" || umn == "IFD" || umn == "IFND") {
        if (!cond_active()) {
          cond_stack.push_back(false);
        } else if (umn == "IFD" || umn == "IFND") {
          bool exists = sym_map.find(sym_key(trim_str(ops))) != sym_map.end();
          cond_stack.push_back(umn == "IFD" ? exists : !exists);
        } else {
          int64_t v = 0;
          eval_expr(ops, lno, v);
          bool ok = false;
          if (umn == "IF" || umn == "IFNE") ok = (v != 0);
          else if (umn == "IFEQ") ok = (v == 0);
          else if (umn == "IFGT") ok = (v > 0);
          else if (umn == "IFGE") ok = (v >= 0);
          else if (umn == "IFLT") ok = (v < 0);
          else if (umn == "IFLE") ok = (v <= 0);
          cond_stack.push_back(ok);
        }
        continue;
      }
      if (umn == "ELSE") {
        if (!cond_stack.empty()) cond_stack.back() = !cond_stack.back();
        continue;
      }
      if (umn == "ENDC" || umn == "ENDIF") {
        if (!cond_stack.empty()) cond_stack.pop_back();
        continue;
      }
      if (!cond_active()) continue;

      if (umn == "END") break;

      // Handle EQU / = / SET / RS directives before assigning PC to label
      if (umn == "EQU" || umn == "=" || umn == "SET") {
        int64_t v = 0;
        if (eval_expr(ops, lno, v) && !lbl.empty()) {
          std::string full_lbl = (lbl[0] == '.' && !cur_scope.empty()) ? (cur_scope + lbl) : lbl;
          std::string k = sym_key(full_lbl);
          sym_map[k] = v;
          sym_is_equ[k] = true;
          sym_line[k] = lno;
        }
        if (pass == 2) res.listing.push_back({lno, line_start_pc, {}, pl.text});
        continue;
      }
      if (umn == "RSRESET") {
        rs_counter = 0;
        sym_map[sym_key("__RS")] = 0;
        continue;
      }
      if (umn == "RSSET") {
        int64_t v = 0;
        eval_expr(ops, lno, v);
        rs_counter = v;
        sym_map[sym_key("__RS")] = rs_counter;
        continue;
      }
      if (umn == "RS.B" || umn == "RS.W" || umn == "RS.L" || umn == "RS") {
        int unit = (umn == "RS.B") ? 1 : (umn == "RS.L" ? 4 : 2);
        int64_t cnt = 1;
        if (!ops.empty()) eval_expr(ops, lno, cnt);
        if (!lbl.empty()) {
          std::string k = sym_key(lbl);
          sym_map[k] = rs_counter;
          sym_is_equ[k] = true;
          sym_line[k] = lno;
        }
        rs_counter += cnt * unit;
        sym_map[sym_key("__RS")] = rs_counter;
        continue;
      }

      // Record label at current PC
      if (!lbl.empty()) {
        std::string full_lbl = lbl;
        if (lbl[0] == '.') {
          if (!cur_scope.empty()) full_lbl = cur_scope + lbl;
        } else {
          cur_scope = lbl;
        }
        std::string k = sym_key(full_lbl);
        sym_map[k] = static_cast<int64_t>(pc);
        sym_is_equ[k] = false;
        sym_line[k] = lno;
      }

      if (umn.empty()) {
        if (pass == 2 && !trim_str(pl.text).empty()) {
          res.listing.push_back({lno, line_start_pc, {}, pl.text});
        }
        continue;
      }

      auto emit8 = [&](uint8_t b) {
        res.code.push_back(b);
        ++pc;
      };
      auto emit16 = [&](uint16_t w) {
        res.code.push_back(static_cast<uint8_t>(w >> 8));
        res.code.push_back(static_cast<uint8_t>(w & 0xFF));
        pc += 2;
      };
      auto emit32 = [&](uint32_t l) {
        emit16(static_cast<uint16_t>(l >> 16));
        emit16(static_cast<uint16_t>(l & 0xFFFF));
      };
      auto align_even = [&]() {
        if (pc & 1u) emit8(0);
      };

      // Assembler Directives
      if (umn == "ORG") {
        int64_t v = 0;
        if (eval_expr(ops, lno, v)) {
          if (res.code.empty()) {
            res.org = static_cast<uint32_t>(v);
            pc = res.org;
          } else if (static_cast<uint32_t>(v) >= pc) {
            uint32_t pad = static_cast<uint32_t>(v) - pc;
            if (pad <= 1024u * 1024u) {
              res.code.insert(res.code.end(), pad, 0);
              pc = static_cast<uint32_t>(v);
            }
          }
        }
        if (pass == 2) res.listing.push_back({lno, pc, {}, pl.text});
        continue;
      }
      if (umn == "SECTION" || umn == "OPT" || umn == "MACHINE" || umn == "CPU" ||
          umn == "XDEF" || umn == "XREF" || umn == "PUBLIC" || umn == "GLOBAL") {
        if (pass == 2) res.listing.push_back({lno, line_start_pc, {}, pl.text});
        continue;
      }
      if (umn == "EVEN") {
        align_even();
        if (pass == 2) res.listing.push_back({lno, line_start_pc, {}, pl.text});
        continue;
      }
      if (umn == "ALIGN") {
        int64_t a = 2;
        if (!ops.empty()) eval_expr(ops, lno, a);
        if (a > 1) {
          while ((pc % static_cast<uint32_t>(a)) != 0) emit8(0);
        }
        continue;
      }
      if (umn == "CNOP") {
        auto args = split_csv_respecting_quotes_and_parens(ops);
        int64_t off_v = 0, align_v = 2;
        if (args.size() >= 1) eval_expr(args[0], lno, off_v);
        if (args.size() >= 2) eval_expr(args[1], lno, align_v);
        if (align_v > 1) {
          while ((pc % static_cast<uint32_t>(align_v)) != static_cast<uint32_t>(off_v % align_v)) emit8(0);
        }
        continue;
      }
      if (umn == "INCBIN") {
        std::string path = trim_str(ops);
        if (path.size() >= 2 && ((path.front() == '"' && path.back() == '"') ||
                                 (path.front() == '\'' && path.back() == '\''))) {
          path = path.substr(1, path.size() - 2);
        }
        std::ifstream f(!opts.base_dir.empty() ? (std::filesystem::path(opts.base_dir) / path) : std::filesystem::path(path),
                        std::ios::binary);
        if (!f) f.open(path, std::ios::binary);
        if (f) {
          std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
          res.code.insert(res.code.end(), bytes.begin(), bytes.end());
          pc += static_cast<uint32_t>(bytes.size());
        } else if (pass == 2) {
          res.errors.push_back("Line " + std::to_string(lno) + ": INCBIN file not found: " + path);
        }
        continue;
      }
      if (umn == "DC.B" || umn == "DC.W" || umn == "DC.L" || umn == "DC" ||
          umn == "BYTE" || umn == "WORD" || umn == "LONG") {
        int dsz = (umn == "DC.B" || umn == "BYTE") ? 0 : ((umn == "DC.L" || umn == "LONG") ? 2 : 1);
        if (dsz > 0) align_even();
        auto items = split_csv_respecting_quotes_and_parens(ops);
        for (const std::string& item : items) {
          if (dsz == 0 && item.size() >= 2 &&
              ((item.front() == '"' && item.back() == '"') || (item.front() == '\'' && item.back() == '\''))) {
            for (size_t ci = 1; ci + 1 < item.size(); ++ci) emit8(static_cast<uint8_t>(item[ci]));
          } else {
            int64_t v = 0;
            eval_expr(item, lno, v);
            if (dsz == 0) emit8(static_cast<uint8_t>(v & 0xFF));
            else if (dsz == 1) emit16(static_cast<uint16_t>(v & 0xFFFF));
            else emit32(static_cast<uint32_t>(v));
          }
        }
        if (pass == 2) {
          std::vector<uint8_t> lbytes(res.code.begin() + code_start_idx, res.code.end());
          res.listing.push_back({lno, line_start_pc, std::move(lbytes), pl.text});
        }
        continue;
      }
      if (umn == "DS.B" || umn == "DS.W" || umn == "DS.L" || umn == "DS" ||
          umn == "DCB.B" || umn == "DCB.W" || umn == "DCB.L" || umn == "DCB") {
        bool is_dcb = (umn.rfind("DCB", 0) == 0);
        int dsz = (umn.size() >= 2 && umn.back() == 'B' && umn != "DCB") ? 0 : ((umn.back() == 'L') ? 2 : 1);
        if (dsz > 0) align_even();
        auto args = split_csv_respecting_quotes_and_parens(ops);
        int64_t cnt = 0, fill_v = 0;
        if (args.size() >= 1) eval_expr(args[0], lno, cnt);
        if (is_dcb && args.size() >= 2) eval_expr(args[1], lno, fill_v);
        if (cnt < 0) cnt = 0;
        if (cnt > 262144) cnt = 262144;
        for (int64_t k = 0; k < cnt; ++k) {
          if (dsz == 0) emit8(static_cast<uint8_t>(fill_v & 0xFF));
          else if (dsz == 1) emit16(static_cast<uint16_t>(fill_v & 0xFFFF));
          else emit32(static_cast<uint32_t>(fill_v));
        }
        if (pass == 2) {
          std::vector<uint8_t> lbytes(res.code.begin() + code_start_idx, res.code.end());
          res.listing.push_back({lno, line_start_pc, std::move(lbytes), pl.text});
        }
        continue;
      }

      // All 680x0 instructions require word alignment
      align_even();

      // Split mnemonic into base + size suffix (.B, .W, .L, .S)
      std::string op_base = umn;
      int sz = 1;  // 0=B, 1=W, 2=L
      bool explicit_size = false;
      bool short_branch = false;
      size_t dot = op_base.find('.');
      if (dot != std::string::npos) {
        std::string sfx = op_base.substr(dot + 1);
        op_base = op_base.substr(0, dot);
        explicit_size = true;
        if (sfx == "B" || sfx == "S") {
          sz = 0;
          short_branch = true;
        } else if (sfx == "W") {
          sz = 1;
        } else if (sfx == "L") {
          sz = 2;
        }
      }

      auto args = ops.empty() ? std::vector<std::string>{} : split_csv_respecting_quotes_and_parens(ops);

      // Parse an Effective Address token
      auto parse_ea = [&](const std::string& raw_ea, int ea_sz, uint32_t ext_pc_offset) -> ParsedEA {
        ParsedEA pea;
        std::string t = trim_str(raw_ea);
        std::string u = upper_str(t);
        if (u == "SR") { pea.is_sr = true; return pea; }
        if (u == "CCR") { pea.is_ccr = true; return pea; }
        if (u == "USP") { pea.is_usp = true; pea.ctrl_reg = 0x800; return pea; }
        if (u == "SFC") { pea.ctrl_reg = 0x000; return pea; }
        if (u == "DFC") { pea.ctrl_reg = 0x001; return pea; }
        if (u == "CACR") { pea.ctrl_reg = 0x002; return pea; }
        if (u == "VBR") { pea.ctrl_reg = 0x801; return pea; }
        if (u == "CAAR") { pea.ctrl_reg = 0x802; return pea; }
        if (u == "MSP") { pea.ctrl_reg = 0x803; return pea; }
        if (u == "ISP") { pea.ctrl_reg = 0x804; return pea; }
        if (u == "PCR") { pea.ctrl_reg = 0x808; return pea; }

        bool is_a = false;
        int rn = parse_data_or_addr_reg(u, is_a);
        if (rn >= 0) {
          pea.mode = is_a ? 1 : 0;
          pea.reg = rn;
          return pea;
        }

        if (try_parse_reglist(u, pea.reg_mask, pea.reg_mask_predec)) {
          pea.has_reg_mask = true;
          return pea;
        }

        // Immediate #expr
        if (!t.empty() && t[0] == '#') {
          pea.mode = 7;
          pea.reg = 4;
          int64_t v = 0;
          eval_expr(t.substr(1), lno, v);
          pea.imm_val = v;
          if (ea_sz == 0) pea.ext.push_back(static_cast<uint16_t>(v & 0xFF));
          else if (ea_sz == 1) pea.ext.push_back(static_cast<uint16_t>(v & 0xFFFF));
          else {
            pea.ext.push_back(static_cast<uint16_t>((static_cast<uint32_t>(v) >> 16) & 0xFFFF));
            pea.ext.push_back(static_cast<uint16_t>(static_cast<uint32_t>(v) & 0xFFFF));
          }
          return pea;
        }

        // Predecrement -(An)
        if (u.size() >= 5 && u[0] == '-' && u[1] == '(' && u.back() == ')') {
          bool ia = false;
          int r = parse_data_or_addr_reg(u.substr(2, u.size() - 3), ia);
          if (r >= 0 && ia) {
            pea.mode = 4;
            pea.reg = r;
            return pea;
          }
        }
        // Postincrement (An)+
        if (u.size() >= 5 && u[0] == '(' && u[u.size() - 2] == ')' && u.back() == '+') {
          bool ia = false;
          int r = parse_data_or_addr_reg(u.substr(1, u.size() - 3), ia);
          if (r >= 0 && ia) {
            pea.mode = 3;
            pea.reg = r;
            return pea;
          }
        }

        // Check for "(...).W" or "(...).L" or "expr.W" / "expr.L"
        bool force_short_abs = false;
        bool force_long_abs = false;
        if (u.size() > 2 && u[u.size() - 2] == '.' && (u.back() == 'W' || u.back() == 'L')) {
          force_short_abs = (u.back() == 'W');
          force_long_abs = (u.back() == 'L');
          t = t.substr(0, t.size() - 2);
          u = upper_str(t);
        }

        // Check if form is "disp(base[,idx])" or "(inside)"
        size_t lp = t.find('(');
        size_t rp = t.rfind(')');
        if (lp != std::string::npos && rp == t.size() - 1 && !force_short_abs && !force_long_abs) {
          std::string prefix = trim_str(t.substr(0, lp));
          std::string inside = trim_str(t.substr(lp + 1, rp - lp - 1));
          auto in_parts = split_csv_respecting_quotes_and_parens(inside);

          // Simple (An)
          if (prefix.empty() && in_parts.size() == 1) {
            bool ia = false;
            int r = parse_data_or_addr_reg(in_parts[0], ia);
            if (r >= 0 && ia) {
              pea.mode = 2;
              pea.reg = r;
              return pea;
            }
          }

          // New syntax (d16,An) or (d8,An,Xn)
          if (prefix.empty() && in_parts.size() >= 2) {
            bool ia0 = false;
            int r0 = parse_data_or_addr_reg(in_parts[0], ia0);
            if (r0 < 0 && upper_str(in_parts[0]) != "PC") {
              prefix = in_parts[0];
              in_parts.erase(in_parts.begin());
            }
          }

          if (in_parts.size() == 1) {
            std::string bstr = upper_str(in_parts[0]);
            bool ia = false;
            int r = parse_data_or_addr_reg(bstr, ia);
            if (r >= 0 && ia) {
              int64_t disp = 0;
              if (!prefix.empty()) eval_expr(prefix, lno, disp);
              pea.mode = 5;
              pea.reg = r;
              pea.ext.push_back(static_cast<uint16_t>(disp & 0xFFFF));
              return pea;
            }
            if (bstr == "PC") {
              int64_t target = 0;
              if (!prefix.empty()) eval_expr(prefix, lno, target);
              int64_t disp = target - static_cast<int64_t>(pc + ext_pc_offset);
              pea.mode = 7;
              pea.reg = 2;
              pea.ext.push_back(static_cast<uint16_t>(disp & 0xFFFF));
              return pea;
            }
          } else if (in_parts.size() == 2) {
            std::string bstr = upper_str(in_parts[0]);
            std::string xstr = upper_str(in_parts[1]);
            int scale_bits = 0;
            size_t star = xstr.find('*');
            if (star != std::string::npos) {
              int sc = std::atoi(xstr.substr(star + 1).c_str());
              if (sc == 2) scale_bits = 1;
              else if (sc == 4) scale_bits = 2;
              else if (sc == 8) scale_bits = 3;
              xstr = xstr.substr(0, star);
            }
            bool x_long = false;
            size_t xdot = xstr.find('.');
            if (xdot != std::string::npos) {
              x_long = (xstr.substr(xdot + 1) == "L");
              xstr = xstr.substr(0, xdot);
            }
            bool xia = false;
            int xreg = parse_data_or_addr_reg(xstr, xia);
            if (xreg >= 0) {
              uint16_t extw = static_cast<uint16_t>((xia ? 0x8000 : 0) | (xreg << 12) |
                                                    (x_long ? 0x0800 : 0) | (scale_bits << 9));
              bool bia = false;
              int breg = parse_data_or_addr_reg(bstr, bia);
              if (breg >= 0 && bia) {
                int64_t disp = 0;
                if (!prefix.empty()) eval_expr(prefix, lno, disp);
                extw |= static_cast<uint16_t>(disp & 0xFF);
                pea.mode = 6;
                pea.reg = breg;
                pea.ext.push_back(extw);
                return pea;
              }
              if (bstr == "PC") {
                int64_t target = 0;
                if (!prefix.empty()) eval_expr(prefix, lno, target);
                int64_t disp = target - static_cast<int64_t>(pc + ext_pc_offset);
                extw |= static_cast<uint16_t>(disp & 0xFF);
                pea.mode = 7;
                pea.reg = 3;
                pea.ext.push_back(extw);
                return pea;
              }
            }
          }
        }

        // Absolute address (xxx).W or (xxx).L
        int64_t addr_v = 0;
        eval_expr(t, lno, addr_v);
        if (force_short_abs) {
          pea.mode = 7;
          pea.reg = 0;
          pea.ext.push_back(static_cast<uint16_t>(addr_v & 0xFFFF));
        } else {
          pea.mode = 7;
          pea.reg = 1;
          pea.ext.push_back(static_cast<uint16_t>((static_cast<uint32_t>(addr_v) >> 16) & 0xFFFF));
          pea.ext.push_back(static_cast<uint16_t>(static_cast<uint32_t>(addr_v) & 0xFFFF));
        }
        return pea;
      };

      auto emit_ea_ext = [&](const ParsedEA& pea) {
        for (uint16_t w : pea.ext) emit16(w);
      };

      // Condition code lookup
      auto find_cc = [](const std::string& cstr) -> int {
        if (cstr == "T") return 0;
        if (cstr == "F" || cstr == "RA") return 1;
        if (cstr == "HI") return 2;
        if (cstr == "LS") return 3;
        if (cstr == "CC" || cstr == "HS") return 4;
        if (cstr == "CS" || cstr == "LO") return 5;
        if (cstr == "NE") return 6;
        if (cstr == "EQ") return 7;
        if (cstr == "VC") return 8;
        if (cstr == "VS") return 9;
        if (cstr == "PL") return 10;
        if (cstr == "MI") return 11;
        if (cstr == "GE") return 12;
        if (cstr == "LT") return 13;
        if (cstr == "GT") return 14;
        if (cstr == "LE") return 15;
        return -1;
      };

      // Encode 680x0 Instructions
      bool handled = true;
      if (op_base == "NOP") emit16(0x4E71);
      else if (op_base == "RTS") emit16(0x4E75);
      else if (op_base == "RTE") emit16(0x4E73);
      else if (op_base == "RTR") emit16(0x4E77);
      else if (op_base == "RESET") emit16(0x4E70);
      else if (op_base == "TRAPV") emit16(0x4E76);
      else if (op_base == "ILLEGAL") emit16(0x4AFC);
      else if (op_base == "FNOP") { emit16(0xF280); emit16(0x0000); }
      else if (op_base == "STOP" && args.size() == 1) {
        ParsedEA a0 = parse_ea(args[0], 1, 2);
        emit16(0x4E72);
        emit16(static_cast<uint16_t>(a0.imm_val & 0xFFFF));
      } else if (op_base == "RTD" && args.size() == 1) {
        ParsedEA a0 = parse_ea(args[0], 1, 2);
        emit16(0x4E74);
        emit16(static_cast<uint16_t>(a0.imm_val & 0xFFFF));
      } else if (op_base == "TRAP" && args.size() == 1) {
        ParsedEA a0 = parse_ea(args[0], 1, 2);
        emit16(static_cast<uint16_t>(0x4E40 | (a0.imm_val & 15)));
      } else if (op_base == "LINK" && args.size() == 2) {
        ParsedEA a0 = parse_ea(args[0], 1, 2);
        ParsedEA a1 = parse_ea(args[1], 1, 2);
        emit16(static_cast<uint16_t>(0x4E50 | (a0.reg & 7)));
        emit16(static_cast<uint16_t>(a1.imm_val & 0xFFFF));
      } else if (op_base == "UNLK" && args.size() == 1) {
        ParsedEA a0 = parse_ea(args[0], 1, 2);
        emit16(static_cast<uint16_t>(0x4E58 | (a0.reg & 7)));
      } else if (op_base == "SWAP" && args.size() == 1) {
        ParsedEA a0 = parse_ea(args[0], 1, 2);
        emit16(static_cast<uint16_t>(0x4840 | (a0.reg & 7)));
      } else if ((op_base == "EXT" || op_base == "EXTB") && args.size() == 1) {
        ParsedEA a0 = parse_ea(args[0], sz, 2);
        if (op_base == "EXTB") emit16(static_cast<uint16_t>(0x49C0 | (a0.reg & 7)));
        else emit16(static_cast<uint16_t>((sz == 2 ? 0x48C0 : 0x4880) | (a0.reg & 7)));
      } else if (op_base == "PEA" && args.size() == 1) {
        ParsedEA a0 = parse_ea(args[0], 2, 2);
        emit16(static_cast<uint16_t>(0x4840 | ((a0.mode & 7) << 3) | (a0.reg & 7)));
        emit_ea_ext(a0);
      } else if (op_base == "LEA" && args.size() == 2) {
        ParsedEA src = parse_ea(args[0], 2, 2);
        ParsedEA dst = parse_ea(args[1], 2, 2);
        emit16(static_cast<uint16_t>(0x41C0 | ((dst.reg & 7) << 9) | ((src.mode & 7) << 3) | (src.reg & 7)));
        emit_ea_ext(src);
      } else if ((op_base == "JSR" || op_base == "JMP") && args.size() == 1) {
        ParsedEA dst = parse_ea(args[0], 2, 2);
        uint16_t base_op = (op_base == "JSR") ? 0x4E80 : 0x4EC0;
        emit16(static_cast<uint16_t>(base_op | ((dst.mode & 7) << 3) | (dst.reg & 7)));
        emit_ea_ext(dst);
      } else if ((op_base == "CLR" || op_base == "NEG" || op_base == "NEGX" ||
                  op_base == "NOT" || op_base == "TST") && args.size() == 1) {
        ParsedEA dst = parse_ea(args[0], sz, 2);
        uint16_t bop = (op_base == "NEGX") ? 0x4000 : (op_base == "CLR" ? 0x4200 : (op_base == "NEG" ? 0x4400 : (op_base == "NOT" ? 0x4600 : 0x4A00)));
        emit16(static_cast<uint16_t>(bop | ((sz & 3) << 6) | ((dst.mode & 7) << 3) | (dst.reg & 7)));
        emit_ea_ext(dst);
      } else if (op_base == "TAS" && args.size() == 1) {
        ParsedEA dst = parse_ea(args[0], 0, 2);
        emit16(static_cast<uint16_t>(0x4AC0 | ((dst.mode & 7) << 3) | (dst.reg & 7)));
        emit_ea_ext(dst);
      } else if (op_base == "MOVEQ" && args.size() == 2) {
        ParsedEA src = parse_ea(args[0], 0, 2);
        ParsedEA dst = parse_ea(args[1], 2, 2);
        emit16(static_cast<uint16_t>(0x7000 | ((dst.reg & 7) << 9) | (src.imm_val & 0xFF)));
      } else if (op_base == "MOVEC" && args.size() == 2) {
        ParsedEA a0 = parse_ea(args[0], 2, 2);
        ParsedEA a1 = parse_ea(args[1], 2, 2);
        if (a0.ctrl_reg >= 0) {
          emit16(0x4E7A);
          emit16(static_cast<uint16_t>(((a1.mode == 1 ? 1 : 0) << 15) | ((a1.reg & 7) << 12) | (a0.ctrl_reg & 0x0FFF)));
        } else {
          emit16(0x4E7B);
          emit16(static_cast<uint16_t>(((a0.mode == 1 ? 1 : 0) << 15) | ((a0.reg & 7) << 12) | (a1.ctrl_reg & 0x0FFF)));
        }
      } else if (op_base == "MOVEM" && args.size() == 2) {
        if (!explicit_size) sz = 2;
        ParsedEA a0 = parse_ea(args[0], sz, 4);
        ParsedEA a1 = parse_ea(args[1], sz, 4);
        int sz_bit = (sz == 2) ? 1 : 0;
        if (a0.has_reg_mask) {
          uint16_t mask = (a1.mode == 4) ? a0.reg_mask_predec : a0.reg_mask;
          emit16(static_cast<uint16_t>(0x4880 | (sz_bit << 6) | ((a1.mode & 7) << 3) | (a1.reg & 7)));
          emit16(mask);
          emit_ea_ext(a1);
        } else {
          emit16(static_cast<uint16_t>(0x4C80 | (sz_bit << 6) | ((a0.mode & 7) << 3) | (a0.reg & 7)));
          emit16(a1.reg_mask);
          emit_ea_ext(a0);
        }
      } else if ((op_base == "MOVE" || op_base == "MOVEA") && args.size() == 2) {
        ParsedEA src = parse_ea(args[0], sz, 2);
        ParsedEA dst = parse_ea(args[1], sz, 2 + static_cast<uint32_t>(src.ext.size() * 2));
        if (src.is_usp && dst.mode == 1) {
          emit16(static_cast<uint16_t>(0x4E68 | (dst.reg & 7)));
        } else if (dst.is_usp && src.mode == 1) {
          emit16(static_cast<uint16_t>(0x4E60 | (src.reg & 7)));
        } else if (src.is_sr) {
          emit16(static_cast<uint16_t>(0x40C0 | ((dst.mode & 7) << 3) | (dst.reg & 7)));
          emit_ea_ext(dst);
        } else if (dst.is_ccr) {
          emit16(static_cast<uint16_t>(0x44C0 | ((src.mode & 7) << 3) | (src.reg & 7)));
          emit_ea_ext(src);
        } else if (dst.is_sr) {
          emit16(static_cast<uint16_t>(0x46C0 | ((src.mode & 7) << 3) | (src.reg & 7)));
          emit_ea_ext(src);
        } else if (opts.optimize_quick && op_base == "MOVE" && sz == 2 &&
                   src.mode == 7 && src.reg == 4 && dst.mode == 0 &&
                   src.imm_val >= -128 && src.imm_val <= 127) {
          emit16(static_cast<uint16_t>(0x7000 | ((dst.reg & 7) << 9) | (src.imm_val & 0xFF)));
        } else {
          uint16_t sz_code = (sz == 0) ? 1 : (sz == 1 ? 3 : 2);
          emit16(static_cast<uint16_t>((sz_code << 12) | ((dst.reg & 7) << 9) |
                                       ((dst.mode & 7) << 6) | ((src.mode & 7) << 3) | (src.reg & 7)));
          emit_ea_ext(src);
          emit_ea_ext(dst);
        }
      } else if ((op_base == "ADDQ" || op_base == "SUBQ") && args.size() == 2) {
        ParsedEA src = parse_ea(args[0], sz, 2);
        ParsedEA dst = parse_ea(args[1], sz, 2);
        int q = static_cast<int>(src.imm_val) & 7;
        uint16_t bop = (op_base == "SUBQ") ? 0x5100 : 0x5000;
        emit16(static_cast<uint16_t>(bop | (q << 9) | ((sz & 3) << 6) | ((dst.mode & 7) << 3) | (dst.reg & 7)));
        emit_ea_ext(dst);
      } else if ((op_base == "ADDI" || op_base == "SUBI" || op_base == "CMPI" ||
                  op_base == "ANDI" || op_base == "ORI" || op_base == "EORI") && args.size() == 2) {
        ParsedEA src = parse_ea(args[0], sz, 2);
        ParsedEA dst = parse_ea(args[1], sz, 2 + static_cast<uint32_t>(src.ext.size() * 2));
        uint16_t bop = (op_base == "ORI") ? 0x0000 : (op_base == "ANDI" ? 0x0200 : (op_base == "SUBI" ? 0x0400 : (op_base == "ADDI" ? 0x0600 : (op_base == "EORI" ? 0x0A00 : 0x0C00))));
        if (dst.is_ccr) {
          emit16(static_cast<uint16_t>(bop | 0x003C));
          emit_ea_ext(src);
        } else if (dst.is_sr) {
          emit16(static_cast<uint16_t>(bop | 0x007C));
          emit_ea_ext(src);
        } else {
          emit16(static_cast<uint16_t>(bop | ((sz & 3) << 6) | ((dst.mode & 7) << 3) | (dst.reg & 7)));
          emit_ea_ext(src);
          emit_ea_ext(dst);
        }
      } else if ((op_base == "ADD" || op_base == "ADDA" || op_base == "SUB" || op_base == "SUBA" ||
                  op_base == "CMP" || op_base == "CMPA" || op_base == "AND" || op_base == "OR" ||
                  op_base == "EOR") && args.size() == 2) {
        ParsedEA src = parse_ea(args[0], sz, 2);
        ParsedEA dst = parse_ea(args[1], sz, 2 + static_cast<uint32_t>(src.ext.size() * 2));
        if (dst.is_ccr || dst.is_sr) {
          uint16_t bop = (op_base == "OR") ? 0x0000 : (op_base == "AND" ? 0x0200 : 0x0A00);
          emit16(static_cast<uint16_t>(bop | (dst.is_sr ? 0x007C : 0x003C)));
          emit_ea_ext(src);
        } else if (opts.optimize_quick && (op_base == "ADD" || op_base == "SUB" || op_base == "ADDA" || op_base == "SUBA") &&
                   src.mode == 7 && src.reg == 4 && src.imm_val >= 1 && src.imm_val <= 8) {
          int q = static_cast<int>(src.imm_val) & 7;
          uint16_t bop = (op_base == "SUB" || op_base == "SUBA") ? 0x5100 : 0x5000;
          emit16(static_cast<uint16_t>(bop | (q << 9) | ((sz & 3) << 6) | ((dst.mode & 7) << 3) | (dst.reg & 7)));
          emit_ea_ext(dst);
        } else if (src.mode == 7 && src.reg == 4 &&
                   (dst.mode != 0 && dst.mode != 1)) {
          uint16_t bop = (op_base == "OR") ? 0x0000 : (op_base == "AND" ? 0x0200 : (op_base == "SUB" ? 0x0400 : (op_base == "ADD" ? 0x0600 : (op_base == "EOR" ? 0x0A00 : 0x0C00))));
          emit16(static_cast<uint16_t>(bop | ((sz & 3) << 6) | ((dst.mode & 7) << 3) | (dst.reg & 7)));
          emit_ea_ext(src);
          emit_ea_ext(dst);
        } else if (dst.mode == 1 || op_base == "ADDA" || op_base == "SUBA" || op_base == "CMPA") {
          uint16_t top_w = (op_base == "SUB" || op_base == "SUBA") ? 0x9000 : ((op_base == "CMP" || op_base == "CMPA") ? 0xB000 : 0xD000);
          uint16_t opmode = (sz == 2) ? 7 : 3;
          emit16(static_cast<uint16_t>(top_w | ((dst.reg & 7) << 9) | (opmode << 6) | ((src.mode & 7) << 3) | (src.reg & 7)));
          emit_ea_ext(src);
        } else if (op_base == "EOR") {
          emit16(static_cast<uint16_t>(0xB100 | ((src.reg & 7) << 9) | ((sz & 3) << 6) | ((dst.mode & 7) << 3) | (dst.reg & 7)));
          emit_ea_ext(dst);
        } else {
          uint16_t top_w = (op_base == "OR") ? 0x8000 : (op_base == "SUB" ? 0x9000 : (op_base == "CMP" ? 0xB000 : (op_base == "AND" ? 0xC000 : 0xD000)));
          if (dst.mode == 0) {
            emit16(static_cast<uint16_t>(top_w | ((dst.reg & 7) << 9) | ((sz & 3) << 6) | ((src.mode & 7) << 3) | (src.reg & 7)));
            emit_ea_ext(src);
          } else {
            emit16(static_cast<uint16_t>(top_w | 0x0100 | ((src.reg & 7) << 9) | ((sz & 3) << 6) | ((dst.mode & 7) << 3) | (dst.reg & 7)));
            emit_ea_ext(dst);
          }
        }
      } else if ((op_base == "MULU" || op_base == "MULS" || op_base == "DIVU" || op_base == "DIVS") && args.size() == 2) {
        ParsedEA src = parse_ea(args[0], 1, 2);
        ParsedEA dst = parse_ea(args[1], 1, 2);
        uint16_t bop = (op_base == "DIVU") ? 0x80C0 : (op_base == "DIVS" ? 0x81C0 : (op_base == "MULU" ? 0xC0C0 : 0xC1C0));
        emit16(static_cast<uint16_t>(bop | ((dst.reg & 7) << 9) | ((src.mode & 7) << 3) | (src.reg & 7)));
        emit_ea_ext(src);
      } else if ((op_base == "BTST" || op_base == "BCHG" || op_base == "BCLR" || op_base == "BSET") && args.size() == 2) {
        uint16_t bop = (op_base == "BTST") ? 0 : (op_base == "BCHG" ? 1 : (op_base == "BCLR" ? 2 : 3));
        ParsedEA bsrc = parse_ea(args[0], 0, 2);
        ParsedEA dst = parse_ea(args[1], 0, (bsrc.mode == 0) ? 2 : 4);
        if (bsrc.mode == 0) {
          emit16(static_cast<uint16_t>(0x0100 | ((bsrc.reg & 7) << 9) | (bop << 6) | ((dst.mode & 7) << 3) | (dst.reg & 7)));
          emit_ea_ext(dst);
        } else {
          emit16(static_cast<uint16_t>(0x0800 | (bop << 6) | ((dst.mode & 7) << 3) | (dst.reg & 7)));
          emit16(static_cast<uint16_t>(bsrc.imm_val & 0xFF));
          emit_ea_ext(dst);
        }
      } else if ((op_base == "ASL" || op_base == "ASR" || op_base == "LSL" || op_base == "LSR" ||
                  op_base == "ROL" || op_base == "ROR" || op_base == "ROXL" || op_base == "ROXR") &&
                 (args.size() == 1 || args.size() == 2)) {
        uint16_t dir = (op_base.back() == 'L') ? 0x0100 : 0x0000;
        std::string sk = op_base.substr(0, op_base.size() - 1);
        uint16_t kind = (sk == "AS") ? 0 : (sk == "LS" ? 1 : (sk == "ROX" ? 2 : 3));
        if (args.size() == 1) {
          ParsedEA dst = parse_ea(args[0], 1, 2);
          if (dst.mode == 0) {
            emit16(static_cast<uint16_t>(0xE000 | dir | (1 << 9) | ((sz & 3) << 6) | (kind << 3) | (dst.reg & 7)));
          } else {
            emit16(static_cast<uint16_t>(0xE0C0 | dir | (kind << 9) | ((dst.mode & 7) << 3) | (dst.reg & 7)));
            emit_ea_ext(dst);
          }
        } else {
          ParsedEA cnt = parse_ea(args[0], sz, 2);
          ParsedEA dst = parse_ea(args[1], sz, 2);
          if (cnt.mode == 0) {
            emit16(static_cast<uint16_t>(0xE020 | dir | ((cnt.reg & 7) << 9) | ((sz & 3) << 6) | (kind << 3) | (dst.reg & 7)));
          } else {
            int cval = static_cast<int>(cnt.imm_val) & 7;
            emit16(static_cast<uint16_t>(0xE000 | dir | (cval << 9) | ((sz & 3) << 6) | (kind << 3) | (dst.reg & 7)));
          }
        }
      } else if (op_base == "EXG" && args.size() == 2) {
        ParsedEA a0 = parse_ea(args[0], 2, 2);
        ParsedEA a1 = parse_ea(args[1], 2, 2);
        if (a0.mode == 0 && a1.mode == 0) {
          emit16(static_cast<uint16_t>(0xC140 | ((a0.reg & 7) << 9) | (a1.reg & 7)));
        } else if (a0.mode == 1 && a1.mode == 1) {
          emit16(static_cast<uint16_t>(0xC148 | ((a0.reg & 7) << 9) | (a1.reg & 7)));
        } else if (a0.mode == 0 && a1.mode == 1) {
          emit16(static_cast<uint16_t>(0xC188 | ((a0.reg & 7) << 9) | (a1.reg & 7)));
        } else {
          emit16(static_cast<uint16_t>(0xC188 | ((a1.reg & 7) << 9) | (a0.reg & 7)));
        }
      } else if ((op_base == "BRA" || op_base == "BSR" ||
                  (op_base.size() == 3 && op_base[0] == 'B' && find_cc(op_base.substr(1)) >= 2)) &&
                 args.size() == 1) {
        int cc = (op_base == "BRA") ? 0 : (op_base == "BSR" ? 1 : find_cc(op_base.substr(1)));
        int64_t target = 0;
        eval_expr(args[0], lno, target);
        int64_t disp = target - static_cast<int64_t>(pc + 2);
        if (short_branch) {
          uint8_t d8 = static_cast<uint8_t>(disp & 0xFF);
          if (d8 == 0 || d8 == 0xFF) d8 = 2;
          emit16(static_cast<uint16_t>(0x6000 | (cc << 8) | d8));
        } else if (explicit_size && sz == 2) {
          emit16(static_cast<uint16_t>(0x60FF | (cc << 8)));
          emit32(static_cast<uint32_t>(disp));
        } else {
          emit16(static_cast<uint16_t>(0x6000 | (cc << 8)));
          emit16(static_cast<uint16_t>(disp & 0xFFFF));
        }
      } else if ((op_base == "DBRA" || op_base == "DBF" ||
                  (op_base.size() >= 3 && op_base.rfind("DB", 0) == 0 && find_cc(op_base.substr(2)) >= 0)) &&
                 args.size() == 2) {
        int cc = (op_base == "DBRA" || op_base == "DBF") ? 1 : find_cc(op_base.substr(2));
        ParsedEA dn = parse_ea(args[0], 1, 2);
        int64_t target = 0;
        eval_expr(args[1], lno, target);
        int64_t disp = target - static_cast<int64_t>(pc + 2);
        emit16(static_cast<uint16_t>(0x50C8 | (cc << 8) | (dn.reg & 7)));
        emit16(static_cast<uint16_t>(disp & 0xFFFF));
      } else if (op_base.size() >= 2 && op_base[0] == 'S' && find_cc(op_base.substr(1)) >= 0 && args.size() == 1) {
        int cc = find_cc(op_base.substr(1));
        ParsedEA dst = parse_ea(args[0], 0, 2);
        emit16(static_cast<uint16_t>(0x50C0 | (cc << 8) | ((dst.mode & 7) << 3) | (dst.reg & 7)));
        emit_ea_ext(dst);
      } else {
        handled = false;
        if (pass == 2) {
          res.errors.push_back("Line " + std::to_string(lno) + ": Unknown or invalid instruction: " + mn + " " + ops);
        }
      }

      if (pass == 2 && handled) {
        std::vector<uint8_t> lbytes(res.code.begin() + code_start_idx, res.code.end());
        res.listing.push_back({lno, line_start_pc, std::move(lbytes), pl.text});
      }
    }
  }

  // Populate sorted symbol list and formatted listing text
  for (const auto& kv : sym_map) {
    if (kv.first == "__RS") continue;
    res.symbols.push_back({kv.first, kv.second, sym_is_equ[kv.first], sym_line[kv.first]});
  }

  std::ostringstream lss;
  char hdr[160];
  std::snprintf(hdr, sizeof(hdr),
                "=== Motorola 680x0 Macro Assembler Build Output ===\r\n"
                "Target CPU: %d | Origin: $%08X | Code Size: %zu bytes (%zu instructions/directives) | Errors: %zu\r\n\r\n",
                opts.cpu_level, static_cast<unsigned>(res.org), res.code.size(), res.listing.size(), res.errors.size());
  lss << hdr;
  for (const std::string& e : res.errors) lss << "[ERROR] " << e << "\r\n";
  for (const std::string& w : res.warnings) lss << "[WARN]  " << w << "\r\n";
  if (!res.errors.empty() || !res.warnings.empty()) lss << "\r\n";

  lss << "--- Assembly Listing ---\r\n";
  for (const auto& ll : res.listing) {
    std::string hex_b;
    for (size_t i = 0; i < std::min<size_t>(ll.bytes.size(), 8); i += 2) {
      char wb[8];
      if (i + 1 < ll.bytes.size()) {
        std::snprintf(wb, sizeof(wb), "%02X%02X ", ll.bytes[i], ll.bytes[i + 1]);
      } else {
        std::snprintf(wb, sizeof(wb), "%02X   ", ll.bytes[i]);
      }
      hex_b += wb;
    }
    char row[256];
    std::snprintf(row, sizeof(row), "%4d  $%08X: %-20s %s\r\n",
                  ll.line_no, static_cast<unsigned>(ll.address), hex_b.c_str(), ll.source.c_str());
    lss << row;
  }

  if (!res.symbols.empty()) {
    lss << "\r\n--- Symbol Table ---\r\n";
    for (const auto& s : res.symbols) {
      char srow[128];
      std::snprintf(srow, sizeof(srow), "  %-24s = $%08llX (%lld)%s\r\n",
                    s.name.c_str(),
                    static_cast<unsigned long long>(static_cast<uint32_t>(s.value)),
                    static_cast<long long>(s.value),
                    s.is_equ ? " [EQU]" : " [LABEL]");
      lss << srow;
    }
  }

  res.listing_text = lss.str();
  res.ok = res.errors.empty();
  return res;
}

}  // namespace a500::asm68k
