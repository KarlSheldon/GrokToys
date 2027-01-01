#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <richedit.h>

#include "a500/asm68k.hpp"
#include "a500/disk_image.hpp"
#include "a500/machine.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace a500::asmide {

struct IdeCallbacks {
  std::function<a500::Machine*()> get_machine;
  std::function<bool()> is_paused;
  std::function<void(bool)> set_paused;
  std::function<void()> refresh_main_window;
  std::function<void(int, const std::string&)> mount_adf_in_drive;
};

namespace detail {

constexpr int kIdTemplateCombo   = 9101;
constexpr int kIdBtnLoadTemplate = 9102;
constexpr int kIdBtnOpenAsm      = 9103;
constexpr int kIdBtnSaveAsm      = 9104;
constexpr int kIdBtnSaveAsmAs    = 9105;
constexpr int kIdBtnSaveAdf      = 9106;
constexpr int kIdBtnInsertInc    = 9107;
constexpr int kIdBtnRehighlight  = 9108;

constexpr int kIdCpuCombo        = 9110;
constexpr int kIdEditOrgAddr     = 9111;
constexpr int kIdEditLen         = 9112;
constexpr int kIdChkOptQuick     = 9113;
constexpr int kIdChkBootblock    = 9114;

constexpr int kIdBtnAssemble     = 9120;
constexpr int kIdBtnInjectRam    = 9121;
constexpr int kIdBtnInjectRun    = 9122;
constexpr int kIdBtnExtractRam   = 9123;
constexpr int kIdBtnDisasmToEd   = 9124;

constexpr int kIdBtnDbgPause     = 9130;
constexpr int kIdBtnDbgRun       = 9131;
constexpr int kIdBtnDbgStepIn    = 9132;
constexpr int kIdBtnDbgStepOver  = 9133;
constexpr int kIdBtnDbgStepFrame = 9134;
constexpr int kIdBtnDbgRunToAddr = 9135;

constexpr int kIdEditBpAddr      = 9140;
constexpr int kIdBtnBpAdd        = 9141;
constexpr int kIdBtnBpDel        = 9142;
constexpr int kIdBtnBpClear      = 9143;
constexpr int kIdBtnBpAtPc       = 9144;

constexpr int kIdBtnHexAtPc      = 9150;
constexpr int kIdBtnHexAtSp      = 9151;
constexpr int kIdBtnHexAtOrg     = 9152;
constexpr int kIdBtnHexChip0     = 9153;
constexpr int kIdBtnHexCustom    = 9154;
constexpr int kIdBtnHexRom       = 9155;
constexpr int kIdBtnHexPrev      = 9156;
constexpr int kIdBtnHexNext      = 9157;

constexpr int kIdEditMonCmd      = 9160;
constexpr int kIdBtnMonExec      = 9161;
constexpr int kIdBtnMonHelp      = 9162;
constexpr int kIdBtnMonTasks     = 9163;
constexpr int kIdBtnMonTrace     = 9164;
constexpr int kIdBtnMonClear     = 9165;

constexpr int kIdRichEditor      = 9170;
constexpr int kIdEditRegs        = 9171;
constexpr int kIdEditHex         = 9172;
constexpr int kIdEditConsole     = 9173;

inline std::wstring utf8_to_wide(const std::string& s) {
  if (s.empty()) return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  if (n <= 0) return L"";
  std::wstring w(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

inline std::string wide_to_utf8(const std::wstring& w) {
  if (w.empty()) return "";
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  if (n <= 0) return "";
  std::string s(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

inline std::string to_crlf(const std::string& s) {
  std::string out;
  out.reserve(s.size() + s.size() / 16);
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\n' && (i == 0 || s[i - 1] != '\r')) out.push_back('\r');
    out.push_back(s[i]);
  }
  return out;
}

inline uint32_t parse_hex_or_dec(const std::string& raw, uint32_t def_val = 0) {
  std::string s = a500::asm68k::trim_str(raw);
  if (s.empty()) return def_val;
  if (s[0] == '$') return static_cast<uint32_t>(std::strtoull(s.c_str() + 1, nullptr, 16));
  if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
    return static_cast<uint32_t>(std::strtoull(s.c_str() + 2, nullptr, 16));
  }
  bool has_hex_alpha = false;
  for (char c : s) {
    if ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) has_hex_alpha = true;
  }
  return static_cast<uint32_t>(std::strtoull(s.c_str(), nullptr, has_hex_alpha ? 16 : 16));
}

inline const char* get_template_source(int idx) {
  switch (idx) {
    case 0:
      return
          "; ============================================================================\n"
          "; Amiga 680x0 Live Copper Bar & Color Cycling Routine (Inject @ $00040000)\n"
          "; Uses INCLUDE \"hardware/custom.i\", MACRO/ENDM, local labels, and CIA mouse check\n"
          "; ============================================================================\n"
          "        INCLUDE \"hardware/custom.i\"\n"
          "        ORG     $00040000\n\n"
          "SET_COLOR MACRO\n"
          "        MOVE.W  \\1,COLOR00(A5)\n"
          "        ENDM\n\n"
          "Start:\n"
          "        MOVEM.L D0-D7/A0-A6,-(SP)\n"
          "        LEA     CUSTOM,A5               ; A5 = $DFF000 Custom Chip base\n"
          "        MOVE.W  #$0180,DMACON(A5)       ; Pause Bitplane & Copper DMA for full-screen bars\n"
          "        MOVE.W  #160,D2                 ; Number of frames to animate (~3.2 seconds)\n"
          ".frame_loop:\n"
          "        MOVE.W  #1800,D1                ; Scanline samples per frame\n"
          ".line_loop:\n"
          "        MOVEQ   #0,D0\n"
          "        MOVE.B  VHPOSR(A5),D0           ; Current vertical beam line\n"
          "        ADD.B   D2,D0\n"
          "        MOVE.W  D0,D3\n"
          "        LSL.W   #4,D0                   ; Spread across 12-bit RGB ($RGB)\n"
          "        EOR.W   D3,D0\n"
          "        ANDI.W  #$0FFF,D0\n"
          "        SET_COLOR D0                    ; Invoke macro to update COLOR00\n"
          "        DBF     D1,.line_loop\n"
          "        BTST    #6,CIAA_PRA             ; Left mouse button pressed?\n"
          "        BEQ.S   .done\n"
          "        DBF     D2,.frame_loop\n"
          ".done:\n"
          "        SET_COLOR #$005A                ; Restore Workbench blue\n"
          "        MOVE.W  #$8180,DMACON(A5)       ; Re-enable Bitplane & Copper DMA\n"
          "        MOVEM.L (SP)+,D0-D7/A0-A6\n"
          "        MOVEQ   #0,D0                   ; RETURN_OK (0)\n"
          "        RTS\n";
    case 1:
      return
          "; ============================================================================\n"
          "; AmigaOS Exec & DOS Library CLI Output Example\n"
          "; Demonstrates INCLUDE \"exec/exec_lib.i\" & \"dos/dos_lib.i\", JSR LVO(A6), PC-rel\n"
          "; ============================================================================\n"
          "        INCLUDE \"exec/exec_lib.i\"\n"
          "        INCLUDE \"dos/dos_lib.i\"\n"
          "        ORG     $00040000\n\n"
          "MSG_OUT_BUF     EQU $0007F400\n\n"
          "Main:\n"
          "        MOVEM.L D2-D7/A2-A6,-(SP)\n"
          "        LEA     HelloMsg(PC),A0         ; Echo message to IDE Debug Buffer @ $0007F400\n"
          "        LEA     MSG_OUT_BUF,A1\n"
          ".copy:  MOVE.B  (A0)+,(A1)+\n"
          "        BNE.S   .copy\n"
          "        MOVE.L  ($0004).W,D0            ; Check ExecBase pointer\n"
          "        BEQ.S   .exit\n"
          "        BTST    #0,D0\n"
          "        BNE.S   .exit\n"
          "        MOVEA.L D0,A6                   ; A6 = ExecBase\n"
          "        MOVE.L  276(A6),D0              ; ExecBase->ThisTask\n"
          "        BEQ.S   .exit                   ; Skip DOS packet I/O if Exec is in idle loop\n"
          "        MOVEA.L D0,A2\n"
          "        CMPI.B  #13,8(A2)               ; Is ThisTask a DOS Process (NT_PROCESS = 13)?\n"
          "        BNE.S   .exit\n"
          "        TST.L   156(A2)                 ; Does Process have an active CLI stdout (pr_COS)?\n"
          "        BEQ.S   .exit\n"
          "        LEA     DosName(PC),A1\n"
          "        MOVEQ   #0,D0\n"
          "        JSR     _LVOOpenLibrary(A6)\n"
          "        TST.L   D0\n"
          "        BEQ.S   .exit\n"
          "        MOVEA.L D0,A6                   ; A6 = DOSBase\n"
          "        JSR     _LVOOutput(A6)\n"
          "        MOVE.L  D0,D1                   ; D1 = stdout handle\n"
          "        BEQ.S   .close_dos\n"
          "        LEA     HelloMsg(PC),A0\n"
          "        MOVE.L  A0,D2                   ; D2 = buffer\n"
          "        MOVEQ   #HelloEnd-HelloMsg,D3   ; D3 = length\n"
          "        JSR     _LVOWrite(A6)\n"
          ".close_dos:\n"
          "        MOVEA.L A6,A1\n"
          "        MOVEA.L ($0004).W,A6\n"
          "        JSR     _LVOCloseLibrary(A6)\n"
          ".exit:\n"
          "        MOVEM.L (SP)+,D2-D7/A2-A6\n"
          "        MOVEQ   #0,D0\n"
          "        RTS\n\n"
          "DosName:  DC.B  \"dos.library\",0\n"
          "HelloMsg: DC.B  \"Hello from Amiga 680x0 Assembler IDE!\",10,0\n"
          "HelloEnd:\n"
          "        EVEN\n";
    case 2:
      return
          "; ============================================================================\n"
          "; Paula 4-Channel Hardware Audio Square-Wave Chime (Inject @ $00040000)\n"
          "; Writes waveform to Chip RAM at $0007F000 and triggers AUD0 DMA\n"
          "; ============================================================================\n"
          "        INCLUDE \"hardware/custom.i\"\n"
          "        ORG     $00040000\n\n"
          "SAMPLE_BUF      EQU $0007F000\n\n"
          "PlayTone:\n"
          "        MOVEM.L D0-D3/A0-A1,-(SP)\n"
          "        LEA     SAMPLE_BUF,A0\n"
          "        MOVE.L  #$7F7F7F7F,(A0)+\n"
          "        MOVE.L  #$80808080,(A0)+\n"
          "        LEA     CUSTOM,A1\n"
          "        MOVE.L  #SAMPLE_BUF,AUD0LCH(A1)\n"
          "        MOVE.W  #4,AUD0LEN(A1)          ; 4 words = 8 bytes\n"
          "        MOVE.W  #214,AUD0PER(A1)        ; ~830 Hz PAL period\n"
          "        MOVE.W  #64,AUD0VOL(A1)         ; Max volume (64)\n"
          "        MOVE.W  #$8201,DMACON(A1)       ; Enable DMAEN + AUD0EN\n"
          "        MOVEM.L (SP)+,D0-D3/A0-A1\n"
          "        MOVEQ   #0,D0\n"
          "        RTS\n";
    case 3:
      return
          "; ============================================================================\n"
          "; Modern 680x0 Assembler Features: RSRESET Structs, Macros, REPT & Conditionals\n"
          "; ============================================================================\n"
          "        ORG     $00040000\n\n"
          "USE_FAST_CLEAR  EQU 1\n\n"
          "; Define a Sprite structure with RSRESET\n"
          "        RSRESET\n"
          "Spr_X:          RS.W 1\n"
          "Spr_Y:          RS.W 1\n"
          "Spr_Flags:      RS.B 1\n"
          "Spr_Pad:        RS.B 1\n"
          "Spr_DataPtr:    RS.L 1\n"
          "Spr_SIZEOF:     RS.B 0\n\n"
          "CLEAR_REG MACRO\n"
          "        IFNE USE_FAST_CLEAR\n"
          "        MOVEQ   #0,\\1\n"
          "        ELSE\n"
          "        CLR.L   \\1\n"
          "        ENDC\n"
          "        ENDM\n\n"
          "DemoEntry:\n"
          "        CLEAR_REG D0\n"
          "        CLEAR_REG D1\n"
          "        LEA     SpriteTable(PC),A0\n"
          "        MOVE.W  #160,Spr_X(A0)\n"
          "        MOVE.W  #100,Spr_Y(A0)\n"
          "        MOVE.L  #Spr_SIZEOF,D0\n"
          "        RTS\n\n"
          "SpriteTable:\n"
          "        REPT    4\n"
          "        DC.W    0,0,0\n"
          "        DC.L    0\n"
          "        ENDR\n";
    default:
      return
          "; ============================================================================\n"
          "; Custom Bootable .ADF Floppy Bootblock Intro (Enable 'Bootblock .ADF' checkbox)\n"
          "; When saved to .ADF and mounted in DF0:, executes during Amiga boot!\n"
          "; ============================================================================\n"
          "        INCLUDE \"hardware/custom.i\"\n"
          "        ORG     $00040000\n\n"
          "BootEntry:\n"
          "        MOVEM.L D0-D7/A0-A6,-(SP)\n"
          "        MOVE.W  #$07FF,D1\n"
          ".flash:\n"
          "        MOVE.W  D1,$DFF180              ; Flash COLOR00\n"
          "        DBF     D1,.flash\n"
          "        MOVEM.L (SP)+,D0-D7/A0-A6\n"
          "        MOVE.L  ($0004).W,D0            ; Load ExecBase from $0004\n"
          "        BEQ.S   .fail\n"
          "        BTST    #0,D0\n"
          "        BNE.S   .fail\n"
          "        MOVEA.L D0,A6\n"
          "        LEA     DosName(PC),A1\n"
          "        JSR     -96(A6)                 ; FindResident(\"dos.library\")\n"
          "        TST.L   D0\n"
          "        BEQ.S   .fail\n"
          "        MOVEA.L D0,A0\n"
          "        MOVEA.L 22(A0),A0               ; RT_INIT\n"
          "        MOVEQ   #0,D0\n"
          "        RTS\n"
          ".fail:\n"
          "        MOVEQ   #-1,D0\n"
          "        RTS\n"
          "DosName: DC.B   \"dos.library\",0\n"
          "        EVEN\n";
  }
}

struct IdeState {
  HWND hwnd = nullptr;
  HWND h_template_combo = nullptr;
  HWND h_cpu_combo = nullptr;
  HWND h_edit_org = nullptr;
  HWND h_edit_len = nullptr;
  HWND h_chk_opt = nullptr;
  HWND h_chk_boot = nullptr;
  HWND h_edit_bp = nullptr;
  HWND h_edit_cmd = nullptr;
  HWND h_editor = nullptr;
  HWND h_regs = nullptr;
  HWND h_hex = nullptr;
  HWND h_console = nullptr;

  HFONT font_ui = nullptr;
  HFONT font_mono = nullptr;
  HFONT font_mono_sm = nullptr;
  HBRUSH br_bg = nullptr;
  HBRUSH br_panel = nullptr;

  IdeCallbacks cb;
  std::string current_asm_path;
  a500::asm68k::AsmResult last_asm;
  uint32_t hex_view_addr = 0x00040000;
  bool suppress_highlight = false;
  std::string console_log;

  bool call_active = false;
  uint32_t call_target_start = 0;
  uint32_t call_tramp_addr = 0;
  uint32_t saved_os_ret_pc = 0;
  uint32_t saved_os_ssp = 0;
  uint32_t saved_os_usp = 0;
  uint32_t saved_os_msp = 0;
  uint16_t saved_os_sr = 0;
  uint32_t saved_os_d[8]{};
  uint32_t saved_os_a[7]{};
  std::string last_call_summary;
};

inline IdeState& state() {
  static IdeState s;
  return s;
}

inline std::string get_window_text_utf8(HWND h) {
  if (!h) return "";
  int len = GetWindowTextLengthW(h);
  if (len <= 0) return "";
  std::wstring w(static_cast<size_t>(len) + 1, L'\0');
  GetWindowTextW(h, w.data(), len + 1);
  w.resize(static_cast<size_t>(len));
  return wide_to_utf8(w);
}

inline void set_window_text_utf8(HWND h, const std::string& s) {
  if (!h) return;
  std::wstring w = utf8_to_wide(to_crlf(s));
  SetWindowTextW(h, w.c_str());
}

inline void append_console(const std::string& msg) {
  auto& st = state();
  st.console_log += to_crlf(msg);
  if (st.console_log.size() > 131072) {
    st.console_log.erase(0, st.console_log.size() - 98304);
  }
  if (st.h_console) {
    std::wstring w = utf8_to_wide(st.console_log);
    SetWindowTextW(st.h_console, w.c_str());
    int len = GetWindowTextLengthW(st.h_console);
    SendMessageW(st.h_console, EM_SETSEL, len, len);
    SendMessageW(st.h_console, EM_SCROLLCARET, 0, 0);
  }
}

// Live Syntax Highlighter for the 680x0 RichEdit20W editor
inline void apply_syntax_highlighting() {
  auto& st = state();
  if (!st.h_editor || st.suppress_highlight) return;
  st.suppress_highlight = true;

  SendMessageW(st.h_editor, WM_SETREDRAW, FALSE, 0);
  CHARRANGE old_sel{};
  SendMessageW(st.h_editor, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&old_sel));
  POINT scroll_pt{};
  SendMessageW(st.h_editor, EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll_pt));

  GETTEXTLENGTHEX gtl{GTL_DEFAULT, 1200};
  LONG total_chars = static_cast<LONG>(SendMessageW(st.h_editor, EM_GETTEXTLENGTHEX, reinterpret_cast<WPARAM>(&gtl), 0));
  if (total_chars <= 0) {
    SendMessageW(st.h_editor, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(st.h_editor, nullptr, FALSE);
    st.suppress_highlight = false;
    return;
  }

  std::wstring wtext(static_cast<size_t>(total_chars) + 4, L'\0');
  GETTEXTEX gt{};
  gt.cb = static_cast<DWORD>((wtext.size()) * sizeof(wchar_t));
  gt.flags = GT_DEFAULT;
  gt.codepage = 1200;
  LONG got = static_cast<LONG>(SendMessageW(st.h_editor, EM_GETTEXTEX, reinterpret_cast<WPARAM>(&gt), reinterpret_cast<LPARAM>(wtext.data())));
  if (got < 0) got = 0;
  wtext.resize(static_cast<size_t>(got));

  auto set_color_range = [&](LONG a, LONG b, COLORREF col, bool bold = false) {
    if (b <= a) return;
    CHARRANGE cr{a, b};
    SendMessageW(st.h_editor, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&cr));
    CHARFORMAT2W cf{};
    cf.cbSize = sizeof(cf);
    cf.dwMask = CFM_COLOR | CFM_BOLD;
    cf.crTextColor = col;
    cf.dwEffects = bold ? CFE_BOLD : 0;
    SendMessageW(st.h_editor, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&cf));
  };

  // Base text color: light silver
  set_color_range(0, got, RGB(225, 232, 240), false);

  auto is_directive = [](const std::string& u) -> bool {
    static const char* kDirs[] = {
        "ORG", "EQU", "SET", "REG", "SECTION", "DC", "DC.B", "DC.W", "DC.L",
        "DS", "DS.B", "DS.W", "DS.L", "DCB", "DCB.B", "DCB.W", "DCB.L",
        "EVEN", "ALIGN", "CNOP", "INCLUDE", "INCBIN", "INCDIR", "MACRO", "ENDM",
        "MEXIT", "REPT", "ENDR", "IF", "IFEQ", "IFNE", "IFGT", "IFGE", "IFLT",
        "IFLE", "IFD", "IFND", "ELSE", "ENDC", "ENDIF", "RSRESET", "RSSET",
        "RS", "RS.B", "RS.W", "RS.L", "END", "OPT", "MACHINE", "CPU", "XDEF", "XREF"
    };
    for (const char* d : kDirs) {
      if (u == d) return true;
    }
    return false;
  };

  auto is_register = [](const std::string& u) -> bool {
    if (u.size() == 2 && (u[0] == 'D' || u[0] == 'A') && u[1] >= '0' && u[1] <= '7') return true;
    if (u.size() == 3 && u[0] == 'F' && u[1] == 'P' && u[2] >= '0' && u[2] <= '7') return true;
    return u == "SP" || u == "USP" || u == "SSP" || u == "MSP" || u == "ISP" ||
           u == "PC" || u == "SR" || u == "CCR" || u == "VBR" || u == "CACR" ||
           u == "CAAR" || u == "SFC" || u == "DFC" || u == "PCR" || u == "FPCR" || u == "FPSR";
  };

  auto is_mnemonic = [](std::string u) -> bool {
    size_t dot = u.find('.');
    if (dot != std::string::npos) u.resize(dot);
    static const char* kMnems[] = {
        "MOVE", "MOVEA", "MOVEQ", "MOVEM", "MOVEP", "MOVEC", "MOVES", "LEA", "PEA",
        "ADD", "ADDA", "ADDI", "ADDQ", "ADDX", "SUB", "SUBA", "SUBI", "SUBQ", "SUBX",
        "CMP", "CMPA", "CMPI", "CMPM", "MULU", "MULS", "DIVU", "DIVS",
        "AND", "ANDI", "OR", "ORI", "EOR", "EORI", "NOT", "NEG", "NEGX", "CLR", "TST",
        "EXT", "EXTB", "SWAP", "EXG", "LINK", "UNLK", "ASL", "ASR", "LSL", "LSR",
        "ROL", "ROR", "ROXL", "ROXR", "BTST", "BSET", "BCLR", "BCHG",
        "BRA", "BSR", "BHI", "BLS", "BCC", "BCS", "BNE", "BEQ", "BVC", "BVS",
        "BPL", "BMI", "BGE", "BLT", "BGT", "BLE", "DBRA", "DBF", "DBT", "DBHI",
        "DBLS", "DBCC", "DBCS", "DBNE", "DBEQ", "DBVC", "DBVS", "DBPL", "DBMI",
        "DBGE", "DBLT", "DBGT", "DBLE", "ST", "SF", "SHI", "SLS", "SCC", "SCS",
        "SNE", "SEQ", "SVC", "SVS", "SPL", "SMI", "SGE", "SLT", "SGT", "SLE",
        "JMP", "JSR", "RTS", "RTE", "RTR", "RTD", "TRAP", "TRAPV", "CHK", "TAS",
        "NOP", "RESET", "STOP", "ILLEGAL", "ABCD", "SBCD", "NBCD", "FNOP",
        "FMOVE", "FADD", "FSUB", "FMUL", "FDIV", "FSQRT", "FTST", "FCMP"
    };
    for (const char* m : kMnems) {
      if (u == m) return true;
    }
    return false;
  };

  LONG n = static_cast<LONG>(wtext.size());
  LONG i = 0;
  bool line_start = true;
  while (i < n) {
    wchar_t wc = wtext[i];
    if (wc == L'\r' || wc == L'\n') {
      line_start = true;
      ++i;
      continue;
    }
    if (wc == L';' || (line_start && wc == L'*')) {
      LONG start = i;
      while (i < n && wtext[i] != L'\r' && wtext[i] != L'\n') ++i;
      set_color_range(start, i, RGB(106, 176, 115), false);  // Emerald green comment
      continue;
    }
    if (wc == L' ' || wc == L'\t') {
      line_start = false;
      ++i;
      continue;
    }
    if (wc == L'"' || wc == L'\'') {
      wchar_t q = wc;
      LONG start = i++;
      while (i < n && wtext[i] != q && wtext[i] != L'\r' && wtext[i] != L'\n') ++i;
      if (i < n && wtext[i] == q) ++i;
      set_color_range(start, i, RGB(240, 152, 98), false);  // Coral string literal
      line_start = false;
      continue;
    }
    if (wc == L'$' || wc == L'%' || (wc == L'#' && i + 1 < n)) {
      LONG start = i++;
      if (wc == L'#' && i < n && (wtext[i] == L'$' || wtext[i] == L'%' || wtext[i] == L'-')) ++i;
      while (i < n && (std::iswxdigit(wtext[i]) || wtext[i] == L'_')) ++i;
      set_color_range(start, i, RGB(152, 232, 180), false);  // Mint literal
      line_start = false;
      continue;
    }
    if (std::iswalpha(wc) || wc == L'_' || wc == L'.' || wc == L'\\') {
      bool at_col0 = line_start;
      LONG start = i++;
      while (i < n && (std::iswalnum(wtext[i]) || wtext[i] == L'_' || wtext[i] == L'.')) ++i;
      bool has_colon = (i < n && wtext[i] == L':');
      if (has_colon) ++i;
      std::string tok;
      for (LONG k = start; k < (has_colon ? i - 1 : i); ++k) {
        tok.push_back(static_cast<char>(wtext[k] & 0x7F));
      }
      std::string utok = a500::asm68k::upper_str(tok);
      if (has_colon || (at_col0 && !is_directive(utok) && !is_mnemonic(utok))) {
        set_color_range(start, i, RGB(110, 225, 245), true);   // Cyan bold label
      } else if (is_directive(utok)) {
        set_color_range(start, i, RGB(212, 148, 255), true);   // Violet bold directive/macro
      } else if (is_register(utok)) {
        set_color_range(start, i, RGB(255, 204, 102), true);   // Amber register
      } else if (is_mnemonic(utok)) {
        set_color_range(start, i, RGB(104, 182, 255), true);   // Sky blue bold mnemonic
      }
      line_start = false;
      continue;
    }
    if (std::iswdigit(wc)) {
      LONG start = i++;
      while (i < n && std::iswxdigit(wtext[i])) ++i;
      set_color_range(start, i, RGB(152, 232, 180), false);
      line_start = false;
      continue;
    }
    line_start = false;
    ++i;
  }

  SendMessageW(st.h_editor, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&old_sel));
  SendMessageW(st.h_editor, EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll_pt));
  SendMessageW(st.h_editor, WM_SETREDRAW, TRUE, 0);
  InvalidateRect(st.h_editor, nullptr, FALSE);
  st.suppress_highlight = false;
}

inline void refresh_hex_viewer() {
  auto& st = state();
  if (!st.h_hex) return;
  a500::Machine* m = st.cb.get_machine ? st.cb.get_machine() : nullptr;

  std::ostringstream oss;
  uint32_t base = st.hex_view_addr & ~15u;
  char hdr[128];
  std::snprintf(hdr, sizeof(hdr),
                "Hex Viewer @ $%08X  |  00 01 02 03 04 05 06 07  08 09 0A 0B 0C 0D 0E 0F  |  ASCII\r\n"
                "--------------------------------------------------------------------------------------------\r\n",
                static_cast<unsigned>(base));
  oss << hdr;

  for (int row = 0; row < 16; ++row) {
    uint32_t raddr = base + static_cast<uint32_t>(row * 16);
    char lbuf[160];
    int p = std::snprintf(lbuf, sizeof(lbuf), "  $%08X             |  ", static_cast<unsigned>(raddr));
    char asc[18]{};
    for (int col = 0; col < 16; ++col) {
      uint8_t b = 0;
      if (m) {
        b = m->read8(raddr + static_cast<uint32_t>(col));
      } else if (raddr + col >= st.last_asm.org &&
                 (raddr + col - st.last_asm.org) < st.last_asm.code.size()) {
        b = st.last_asm.code[raddr + col - st.last_asm.org];
      }
      p += std::snprintf(lbuf + p, sizeof(lbuf) - p, "%02X%s", b, (col == 7) ? "  " : " ");
      asc[col] = (b >= 32 && b < 127) ? static_cast<char>(b) : '.';
    }
    std::snprintf(lbuf + p, sizeof(lbuf) - p, " |  %s\r\n", asc);
    oss << lbuf;
  }
  set_window_text_utf8(st.h_hex, oss.str());
}

inline void refresh_debugger_pane() {
  auto& st = state();
  if (!st.h_regs) return;
  a500::Machine* m = st.cb.get_machine ? st.cb.get_machine() : nullptr;
  if (!m) {
    set_window_text_utf8(st.h_regs, "No active Amiga Machine instance.");
    return;
  }
  const auto& cpu = m->cpu();
  const auto& cs = m->chipset();
  const bool paused = st.cb.is_paused ? st.cb.is_paused() : false;

  std::ostringstream oss;
  char buf[512];
  std::snprintf(buf, sizeof(buf),
                "STATUS: %-18s | PC=$%08X  SR=$%04X [%c%c%c%c%c I=%d %c%c%c%c%c]  Cycles=%llu\r\n"
                "D0=$%08X D1=$%08X D2=$%08X D3=$%08X | A0=$%08X A1=$%08X A2=$%08X A3=$%08X\r\n"
                "D4=$%08X D5=$%08X D6=$%08X D7=$%08X | A4=$%08X A5=$%08X A6=$%08X A7=$%08X\r\n"
                "USP=$%08X SSP=$%08X MSP=$%08X VBR=$%08X CACR=$%08X | Frame=%d Beam=(V:%3d,H:%3d)\r\n"
                "DMACON=$%04X INTENA=$%04X INTREQ=$%04X COP1LC=$%06X COP2LC=$%06X | BPs=%zu\r\n",
                m->debug_bp_hit() ? "BREAKPOINT HIT" : (paused ? "PAUSED (DEBUG)" : (cpu.halted ? "CPU HALTED" : "RUNNING LIVE")),
                cpu.pc, cpu.sr,
                (cpu.sr & 0x8000) ? 'T' : '-',
                (cpu.sr & 0x4000) ? 't' : '-',
                (cpu.sr & 0x2000) ? 'S' : 'U',
                (cpu.sr & 0x1000) ? 'M' : '-',
                (cpu.sr & 0x0700) ? 'I' : '-',
                (cpu.sr >> 8) & 7,
                (cpu.sr & 0x0010) ? 'X' : '-',
                (cpu.sr & 0x0008) ? 'N' : '-',
                (cpu.sr & 0x0004) ? 'Z' : '-',
                (cpu.sr & 0x0002) ? 'V' : '-',
                (cpu.sr & 0x0001) ? 'C' : '-',
                static_cast<unsigned long long>(cpu.cycles),
                cpu.d[0], cpu.d[1], cpu.d[2], cpu.d[3], cpu.a[0], cpu.a[1], cpu.a[2], cpu.a[3],
                cpu.d[4], cpu.d[5], cpu.d[6], cpu.d[7], cpu.a[4], cpu.a[5], cpu.a[6], cpu.a[7],
                cpu.usp, cpu.ssp, cpu.msp, cpu.vbr, cpu.cacr,
                cs.frame, cs.vpos, cs.hpos,
                cs.dmacon, cs.intena, cs.intreq, cs.cop1lc(), cs.cop2lc(),
                m->breakpoints().size());
  oss << buf;

  // Stack top preview
  uint32_t sp = cpu.a[7] & ~1u;
  std::snprintf(buf, sizeof(buf),
                "STACK (A7=$%08X): %04X %04X  %04X %04X  %04X %04X  %04X %04X  |  Active BPs:",
                sp, m->read16(sp), m->read16(sp + 2), m->read16(sp + 4), m->read16(sp + 6),
                m->read16(sp + 8), m->read16(sp + 10), m->read16(sp + 12), m->read16(sp + 14));
  oss << buf;
  if (m->breakpoints().empty()) {
    oss << " (none)";
  } else {
    for (uint32_t bp : m->breakpoints()) {
      char bpb[16];
      std::snprintf(bpb, sizeof(bpb), " $%06X", static_cast<unsigned>(bp));
      oss << bpb;
    }
  }
  if (!st.last_call_summary.empty()) {
    oss << "  |  " << st.last_call_summary;
  }
  oss << "\r\n--------------------------------------------------------------------------------------------\r\n";

  // Live disassembly stream starting at current PC
  uint32_t dpc = cpu.pc & ~1u;
  auto rd16 = [&](uint32_t a) -> uint16_t { return m->read16(a); };
  for (int i = 0; i < 8; ++i) {
    auto dl = a500::asm68k::disassemble_one(dpc, rd16);
    std::string w_str;
    for (size_t k = 0; k < std::min<size_t>(dl.words.size(), 3); ++k) {
      char wb[8];
      std::snprintf(wb, sizeof(wb), "%04X ", dl.words[k]);
      w_str += wb;
    }
    const bool is_cur = (i == 0);
    const bool has_bp = m->has_breakpoint(dl.address);
    char row[200];
    std::snprintf(row, sizeof(row), "%s%s $%08X: %-15s %-8s %-26s%s%s\r\n",
                  is_cur ? ">>>" : "   ",
                  has_bp ? "[BP]" : "    ",
                  dl.address,
                  w_str.c_str(),
                  dl.mnemonic.c_str(),
                  dl.operands.c_str(),
                  dl.comment.empty() ? "" : " ; ",
                  dl.comment.c_str());
    oss << row;
    dpc += std::max<uint32_t>(2u, dl.byte_len);
  }
  set_window_text_utf8(st.h_regs, oss.str());
}

inline a500::asm68k::AsmOptions current_asm_options() {
  auto& st = state();
  a500::asm68k::AsmOptions opts;
  static const int kCpuLevels[] = {68000, 68010, 68020, 68030, 68040, 68060, 68080};
  int cidx = st.h_cpu_combo ? static_cast<int>(SendMessageW(st.h_cpu_combo, CB_GETCURSEL, 0, 0)) : 2;
  if (cidx < 0 || cidx >= 7) cidx = 2;
  opts.cpu_level = kCpuLevels[cidx];
  opts.default_org = parse_hex_or_dec(get_window_text_utf8(st.h_edit_org), 0x00040000);
  opts.optimize_quick = !st.h_chk_opt || (SendMessageW(st.h_chk_opt, BM_GETCHECK, 0, 0) == BST_CHECKED);
  opts.bootblock_mode = st.h_chk_boot && (SendMessageW(st.h_chk_boot, BM_GETCHECK, 0, 0) == BST_CHECKED);
  if (!st.current_asm_path.empty()) {
    opts.base_dir = std::filesystem::path(st.current_asm_path).parent_path().string();
  }
  return opts;
}

inline bool do_assemble_current(bool verbose_to_console = true) {
  auto& st = state();
  std::string src = get_window_text_utf8(st.h_editor);
  auto opts = current_asm_options();
  st.last_asm = a500::asm68k::assemble(src, opts);
  if (verbose_to_console) {
    append_console("\r\n" + st.last_asm.listing_text);
  }
  if (st.last_asm.ok) {
    char obuf[32];
    std::snprintf(obuf, sizeof(obuf), "$%08X", static_cast<unsigned>(st.last_asm.org));
    set_window_text_utf8(st.h_edit_org, obuf);
    st.hex_view_addr = st.last_asm.org;
    refresh_hex_viewer();
  }
  return st.last_asm.ok;
}

inline void execute_monitor_command(const std::string& raw_cmd) {
  auto& st = state();
  std::string cmd_line = a500::asm68k::trim_str(raw_cmd);
  if (cmd_line.empty()) return;
  append_console("\r\n> " + cmd_line + "\r\n");

  a500::Machine* m = st.cb.get_machine ? st.cb.get_machine() : nullptr;
  if (!m) {
    append_console("Error: No active Amiga Machine instance.\r\n");
    return;
  }

  std::istringstream iss(cmd_line);
  std::string verb;
  iss >> verb;
  std::string uverb = a500::asm68k::upper_str(verb);

  if (uverb == "HELP" || uverb == "?") {
    append_console(
        "=== 680x0 Machine Code Monitor & Live Debugger Commands ===\r\n"
        "  r / regs                   : Display all 680x0 CPU, FPU & Custom Chip registers\r\n"
        "  d [addr] [count]           : Disassemble [count] (default 16) instructions at [addr] (default PC)\r\n"
        "  m [addr] [len]             : Hex & ASCII memory dump at [addr] (default 256 bytes)\r\n"
        "  w <addr> <b0> [b1...]      : Write hex bytes into emulator memory at <addr>\r\n"
        "  ew <addr> <word>           : Write 16-bit big-endian word at <addr>\r\n"
        "  el <addr> <long>           : Write 32-bit big-endian longword at <addr>\r\n"
        "  f <addr> <len> <byte>      : Fill <len> bytes at <addr> with <byte>\r\n"
        "  find <addr> <len> <hex/\"s\">: Search memory range for hex byte or \"ASCII\" string\r\n"
        "  s [count]                  : Single-step [count] (default 1) instructions (Step Into)\r\n"
        "  n                          : Step Over subroutine call (JSR / BSR / TRAP / DBcc)\r\n"
        "  g [addr]                   : Go / Resume execution (optionally set PC = [addr])\r\n"
        "  b <addr> / bd <addr>       : Add / Delete breakpoint at <addr>\r\n"
        "  bl / bc                    : List all breakpoints / Clear all breakpoints\r\n"
        "  set <reg> <val>            : Set CPU register (D0..D7, A0..A7, PC, SR, USP, SSP, VBR)\r\n"
        "  tasks / libs / devs        : Inspect live AmigaOS ExecBase tasks, libraries & devices\r\n"
        "  custom / cop               : Inspect Paula/Agnus/Denise DMA, IRQs & Copper list\r\n"
        "  tr                         : Dump 64-entry CPU execution PC trace ring buffer\r\n"
        "  cls                        : Clear debug console output\r\n");
    return;
  }
  if (uverb == "CLS" || uverb == "CLEAR") {
    st.console_log.clear();
    set_window_text_utf8(st.h_console, "");
    return;
  }
  if (uverb == "R" || uverb == "REGS") {
    append_console(m->cpu().dump_state());
    refresh_debugger_pane();
    return;
  }
  if (uverb == "D" || uverb == "DISASM") {
    std::string a_tok, c_tok;
    iss >> a_tok >> c_tok;
    uint32_t addr = a_tok.empty() ? m->cpu().pc : parse_hex_or_dec(a_tok, m->cpu().pc);
    int cnt = c_tok.empty() ? 16 : std::clamp(static_cast<int>(parse_hex_or_dec(c_tok, 16)), 1, 256);
    auto rd16 = [&](uint32_t a) -> uint16_t { return m->read16(a); };
    std::ostringstream dss;
    uint32_t cur = addr & ~1u;
    for (int i = 0; i < cnt; ++i) {
      auto dl = a500::asm68k::disassemble_one(cur, rd16);
      std::string ws;
      for (uint16_t w : dl.words) {
        char wb[8];
        std::snprintf(wb, sizeof(wb), "%04X ", w);
        ws += wb;
      }
      char row[200];
      std::snprintf(row, sizeof(row), "  $%08X: %-15s %-8s %-26s%s%s\r\n",
                    dl.address, ws.c_str(), dl.mnemonic.c_str(), dl.operands.c_str(),
                    dl.comment.empty() ? "" : " ; ", dl.comment.c_str());
      dss << row;
      cur += std::max<uint32_t>(2u, dl.byte_len);
    }
    append_console(dss.str());
    return;
  }
  if (uverb == "M" || uverb == "MEM") {
    std::string a_tok, l_tok;
    iss >> a_tok >> l_tok;
    uint32_t addr = a_tok.empty() ? st.hex_view_addr : parse_hex_or_dec(a_tok, st.hex_view_addr);
    uint32_t len = l_tok.empty() ? 128u : std::clamp(parse_hex_or_dec(l_tok, 128u), 16u, 4096u);
    st.hex_view_addr = addr;
    refresh_hex_viewer();
    std::ostringstream mss;
    for (uint32_t off = 0; off < len; off += 16) {
      uint32_t ra = addr + off;
      char row[160];
      int p = std::snprintf(row, sizeof(row), "  $%08X: ", ra);
      char asc[17]{};
      for (uint32_t c = 0; c < 16; ++c) {
        uint8_t b = m->read8(ra + c);
        p += std::snprintf(row + p, sizeof(row) - p, "%02X ", b);
        asc[c] = (b >= 32 && b < 127) ? static_cast<char>(b) : '.';
      }
      std::snprintf(row + p, sizeof(row) - p, " |%s|\r\n", asc);
      mss << row;
    }
    append_console(mss.str());
    return;
  }
  if (uverb == "W" || uverb == "EW" || uverb == "EL") {
    std::string a_tok;
    iss >> a_tok;
    uint32_t addr = parse_hex_or_dec(a_tok, 0x040000);
    uint32_t cur = addr;
    std::string v_tok;
    int written = 0;
    while (iss >> v_tok) {
      uint32_t v = parse_hex_or_dec(v_tok, 0);
      if (uverb == "W") { m->write8(cur++, static_cast<uint8_t>(v & 0xFF)); ++written; }
      else if (uverb == "EW") { m->write16(cur, static_cast<uint16_t>(v & 0xFFFF)); cur += 2; written += 2; }
      else {
        m->write16(cur, static_cast<uint16_t>((v >> 16) & 0xFFFF));
        m->write16(cur + 2, static_cast<uint16_t>(v & 0xFFFF));
        cur += 4;
        written += 4;
      }
    }
    st.hex_view_addr = addr;
    refresh_hex_viewer();
    refresh_debugger_pane();
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Wrote %d bytes at $%08X.\r\n", written, addr);
    append_console(msg);
    return;
  }
  if (uverb == "F" || uverb == "FILL") {
    std::string a_tok, l_tok, v_tok;
    iss >> a_tok >> l_tok >> v_tok;
    uint32_t addr = parse_hex_or_dec(a_tok, 0x040000);
    uint32_t len = std::min<uint32_t>(parse_hex_or_dec(l_tok, 16), 1048576u);
    uint8_t val = static_cast<uint8_t>(parse_hex_or_dec(v_tok, 0) & 0xFF);
    for (uint32_t i = 0; i < len; ++i) m->write8(addr + i, val);
    st.hex_view_addr = addr;
    refresh_hex_viewer();
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Filled $%X bytes at $%08X with $%02X.\r\n", len, addr, val);
    append_console(msg);
    return;
  }
  if (uverb == "FIND") {
    std::string a_tok, l_tok;
    iss >> a_tok >> l_tok;
    std::string pat_str;
    std::getline(iss, pat_str);
    pat_str = a500::asm68k::trim_str(pat_str);
    uint32_t addr = parse_hex_or_dec(a_tok, 0x000000);
    uint32_t len = std::min<uint32_t>(parse_hex_or_dec(l_tok, 0x080000), 16u * 1024u * 1024u);
    std::vector<uint8_t> needle;
    if (pat_str.size() >= 2 && pat_str.front() == '"' && pat_str.back() == '"') {
      for (size_t i = 1; i + 1 < pat_str.size(); ++i) needle.push_back(static_cast<uint8_t>(pat_str[i]));
    } else {
      std::istringstream piss(pat_str);
      std::string bt;
      while (piss >> bt) needle.push_back(static_cast<uint8_t>(parse_hex_or_dec(bt, 0) & 0xFF));
    }
    if (needle.empty()) {
      append_console("Usage: find <start_addr> <len> <hex_bytes or \"ascii\">\r\n");
      return;
    }
    int hits = 0;
    std::ostringstream hss;
    for (uint32_t i = 0; i + needle.size() <= len; ++i) {
      bool match = true;
      for (size_t k = 0; k < needle.size(); ++k) {
        if (m->read8(addr + i + static_cast<uint32_t>(k)) != needle[k]) { match = false; break; }
      }
      if (match) {
        char hb[64];
        std::snprintf(hb, sizeof(hb), "  Match #%d at $%08X\r\n", ++hits, addr + i);
        hss << hb;
        if (hits >= 32) { hss << "  (stopped at 32 matches)\r\n"; break; }
      }
    }
    if (hits == 0) append_console("No matches found.\r\n");
    else append_console(hss.str());
    return;
  }
  if (uverb == "S" || uverb == "STEP") {
    std::string c_tok;
    iss >> c_tok;
    int cnt = c_tok.empty() ? 1 : std::clamp(static_cast<int>(parse_hex_or_dec(c_tok, 1)), 1, 10000);
    if (st.cb.set_paused) st.cb.set_paused(true);
    m->cpu().stopped = false;
    m->cpu().halted = false;
    for (int i = 0; i < cnt; ++i) m->step_instruction();
    refresh_debugger_pane();
    refresh_hex_viewer();
    if (st.cb.refresh_main_window) st.cb.refresh_main_window();
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Stepped %d instruction(s) -> PC=$%08X\r\n", cnt, m->cpu().pc);
    append_console(msg);
    return;
  }
  if (uverb == "N" || uverb == "NEXT") {
    if (st.cb.set_paused) st.cb.set_paused(true);
    m->cpu().stopped = false;
    m->cpu().halted = false;
    auto rd16 = [&](uint32_t a) -> uint16_t { return m->read16(a); };
    auto dl = a500::asm68k::disassemble_one(m->cpu().pc, rd16);
    if (dl.is_call) {
      uint32_t next_pc = dl.address + dl.byte_len;
      m->set_temp_breakpoint(next_pc);
      if (st.cb.set_paused) st.cb.set_paused(false);
      char msg[96];
      std::snprintf(msg, sizeof(msg), "Stepping over %s -> temp breakpoint at $%08X\r\n",
                    dl.mnemonic.c_str(), next_pc);
      append_console(msg);
    } else {
      m->step_instruction();
      refresh_debugger_pane();
      refresh_hex_viewer();
      if (st.cb.refresh_main_window) st.cb.refresh_main_window();
    }
    return;
  }
  if (uverb == "G" || uverb == "GO") {
    std::string a_tok;
    iss >> a_tok;
    if (!a_tok.empty()) {
      uint32_t new_pc = parse_hex_or_dec(a_tok, m->cpu().pc) & ~1u;
      m->prepare_for_ram_injection(new_pc, true);
      m->cpu().pc = new_pc;
    } else {
      m->cpu().stopped = false;
      m->cpu().halted = false;
    }
    m->clear_debug_bp_hit();
    if (st.cb.set_paused) st.cb.set_paused(false);
    refresh_debugger_pane();
    if (st.cb.refresh_main_window) st.cb.refresh_main_window();
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Resumed live execution from PC=$%08X.\r\n", m->cpu().pc);
    append_console(msg);
    return;
  }
  if (uverb == "B" || uverb == "BP") {
    std::string a_tok;
    iss >> a_tok;
    uint32_t addr = a_tok.empty() ? m->cpu().pc : parse_hex_or_dec(a_tok, m->cpu().pc);
    m->add_breakpoint(addr);
    refresh_debugger_pane();
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Breakpoint added at $%08X.\r\n", addr & ~1u);
    append_console(msg);
    return;
  }
  if (uverb == "BD" || uverb == "BPDEL") {
    std::string a_tok;
    iss >> a_tok;
    uint32_t addr = parse_hex_or_dec(a_tok, m->cpu().pc);
    m->remove_breakpoint(addr);
    refresh_debugger_pane();
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Breakpoint removed at $%08X.\r\n", addr & ~1u);
    append_console(msg);
    return;
  }
  if (uverb == "BC") {
    m->clear_breakpoints();
    refresh_debugger_pane();
    append_console("Cleared all breakpoints.\r\n");
    return;
  }
  if (uverb == "BL") {
    if (m->breakpoints().empty()) {
      append_console("No active breakpoints.\r\n");
    } else {
      std::ostringstream bss;
      bss << "Active Breakpoints:\r\n";
      for (size_t i = 0; i < m->breakpoints().size(); ++i) {
        char bb[64];
        std::snprintf(bb, sizeof(bb), "  #%zu: $%08X\r\n", i + 1, m->breakpoints()[i]);
        bss << bb;
      }
      append_console(bss.str());
    }
    return;
  }
  if (uverb == "SET") {
    std::string r_tok, v_tok;
    iss >> r_tok >> v_tok;
    std::string ur = a500::asm68k::upper_str(r_tok);
    uint32_t val = parse_hex_or_dec(v_tok, 0);
    auto& cpu = m->cpu();
    if (ur.size() == 2 && ur[0] == 'D' && ur[1] >= '0' && ur[1] <= '7') cpu.d[ur[1] - '0'] = val;
    else if (ur.size() == 2 && ur[0] == 'A' && ur[1] >= '0' && ur[1] <= '7') {
      cpu.a[ur[1] - '0'] = val;
      if (ur[1] == '7') cpu.sync_sp_from_a7();
    }
    else if (ur == "SP") { cpu.a[7] = val; cpu.sync_sp_from_a7(); }
    else if (ur == "PC") { cpu.pc = val & ~1u; cpu.stopped = false; cpu.halted = false; }
    else if (ur == "SR") cpu.write_sr(static_cast<uint16_t>(val & 0xFFFF));
    else if (ur == "USP") cpu.usp = val;
    else if (ur == "SSP") cpu.ssp = val;
    else if (ur == "MSP") cpu.msp = val;
    else if (ur == "VBR") cpu.vbr = val;
    else if (ur == "CACR") cpu.cacr = val;
    else {
      append_console("Unknown register: " + r_tok + "\r\n");
      return;
    }
    refresh_debugger_pane();
    char msg[96];
    std::snprintf(msg, sizeof(msg), "Set %s = $%08X\r\n", ur.c_str(), val);
    append_console(msg);
    return;
  }
  if (uverb == "TR" || uverb == "TRACE") {
    const auto& cpu = m->cpu();
    auto rd16 = [&](uint32_t a) -> uint16_t { return m->read16(a); };
    std::ostringstream tss;
    tss << "=== CPU 64-Instruction Execution Trace Ring Buffer (Oldest -> Newest) ===\r\n";
    for (int i = 0; i < 64; ++i) {
      uint32_t tpc = cpu.trace_ring[(cpu.trace_pos + i) & 63];
      if (tpc == 0) continue;
      auto dl = a500::asm68k::disassemble_one(tpc, rd16);
      char row[160];
      std::snprintf(row, sizeof(row), "  [-%2d] $%08X: %-8s %s\r\n",
                    64 - i, dl.address, dl.mnemonic.c_str(), dl.operands.c_str());
      tss << row;
    }
    append_console(tss.str());
    return;
  }
  if (uverb == "CUSTOM" || uverb == "COP") {
    const auto& cs = m->chipset();
    std::ostringstream css;
    char cb[512];
    std::snprintf(cb, sizeof(cb),
                  "=== Amiga Custom Chip & Copper State ===\r\n"
                  "  Frame=%d  VPos=%d  HPos=%d  PAL=%d  ECS=%d  AGA=%d\r\n"
                  "  DMACON=$%04X  INTENA=$%04X  INTREQ=$%04X  ADKCON=$%04X\r\n"
                  "  BPLCON0=$%04X BPLCON1=$%04X BPLCON2=$%04X DIWSTRT=$%04X DIWSTOP=$%04X\r\n"
                  "  COP1LC=$%06X  COP2LC=$%06X  COP_PC=$%06X\r\n  Copper Disassembly @ COP1LC ($%06X):\r\n",
                  cs.frame, cs.vpos, cs.hpos, cs.is_pal() ? 1 : 0, cs.ecs ? 1 : 0, cs.aga ? 1 : 0,
                  cs.dmacon, cs.intena, cs.intreq, cs.adkcon,
                  cs.custom_reg16(0x100), cs.custom_reg16(0x102), cs.custom_reg16(0x104),
                  cs.custom_reg16(0x08E), cs.custom_reg16(0x090),
                  cs.cop1lc(), cs.cop2lc(), cs.cop_pc(), cs.cop1lc());
    css << cb;
    uint32_t caddr = cs.cop1lc();
    for (int i = 0; i < 16; ++i) {
      uint16_t w1 = m->read16(caddr + i * 4);
      uint16_t w2 = m->read16(caddr + i * 4 + 2);
      char crow[128];
      if ((w1 & 1) == 0) {
        uint32_t reg_addr = 0xDFF000u + (w1 & 0x01FEu);
        const char* rname = a500::asm68k::amiga_hw_symbol(reg_addr);
        std::snprintf(crow, sizeof(crow), "    $%06X: %04X %04X  MOVE #$%04X -> $DFF%03X (%s)\r\n",
                      caddr + i * 4, w1, w2, w2, w1 & 0x1FEu, rname ? rname : "REG");
      } else {
        std::snprintf(crow, sizeof(crow), "    $%06X: %04X %04X  %s VP=$%02X HP=$%02X (Mask $%04X)\r\n",
                      caddr + i * 4, w1, w2, (w2 & 1) ? "SKIP" : "WAIT",
                      (w1 >> 8) & 0xFF, w1 & 0xFE, w2);
      }
      css << crow;
      if (w1 == 0xFFFF && w2 == 0xFFFE) break;
    }
    append_console(css.str());
    return;
  }
  if (uverb == "TASKS" || uverb == "LIBS" || uverb == "DEVS") {
    auto r32 = [&](uint32_t a) -> uint32_t {
      return (static_cast<uint32_t>(m->read16(a)) << 16) | m->read16(a + 2);
    };
    auto rstr = [&](uint32_t ptr) -> std::string {
      if (ptr < 0x400u || ptr >= 0x10000000u) return "";
      std::string s;
      for (int i = 0; i < 48; ++i) {
        uint8_t ch = m->read8(ptr + i);
        if (ch == 0) break;
        if (ch < 32 || ch > 126) return "";
        s.push_back(static_cast<char>(ch));
      }
      return s;
    };
    uint32_t eb = r32(4u);
    std::ostringstream ess;
    char eh[128];
    std::snprintf(eh, sizeof(eh), "=== AmigaOS ExecBase ($%08X) Live Inspection ===\r\n", eb);
    ess << eh;
    if (eb >= 0x400u && eb < 0x10000000u) {
      auto walk_list = [&](const char* title, uint32_t list_off) {
        ess << "  " << title << ":\r\n";
        uint32_t node = r32(eb + list_off);
        for (int k = 0; k < 48 && node >= 0x400u && node < 0x10000000u; ++k) {
          uint32_t succ = r32(node);
          if (succ == 0) break;
          uint8_t ntype = m->read8(node + 8);
          int8_t npri = static_cast<int8_t>(m->read8(node + 9));
          std::string nm = rstr(r32(node + 10));
          char nrow[128];
          std::snprintf(nrow, sizeof(nrow), "    $%08X  pri=%4d  type=%2u  \"%s\"\r\n",
                        node, static_cast<int>(npri), static_cast<unsigned>(ntype), nm.c_str());
          ess << nrow;
          node = succ;
        }
      };
      if (uverb == "TASKS") {
        uint32_t tt = r32(eb + 276u);
        ess << "  ThisTask (Running): $" << a500::asm68k::hex_u32(tt).substr(1)
            << " \"" << rstr(r32(tt + 10u)) << "\"\r\n";
        walk_list("TaskReady", 406u);
        walk_list("TaskWait", 420u);
      } else if (uverb == "LIBS") {
        walk_list("LibList", 378u);
      } else {
        walk_list("DeviceList", 350u);
      }
    }
    append_console(ess.str());
    return;
  }

  append_console("Unknown monitor command '" + verb + "'. Type 'help' for a list of commands.\r\n");
}

inline LRESULT CALLBACK ide_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  auto& st = state();
  switch (msg) {
    case WM_CREATE: {
      st.hwnd = hwnd;
      st.font_ui = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
      st.font_mono = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 FIXED_PITCH | FF_MODERN, L"Consolas");
      st.font_mono_sm = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                    FIXED_PITCH | FF_MODERN, L"Consolas");
      st.br_bg = CreateSolidBrush(RGB(198, 191, 175));
      st.br_panel = CreateSolidBrush(RGB(28, 29, 33));

      HINSTANCE inst = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE));
      auto mk_btn = [&](const wchar_t* txt, int id, int x, int y, int w, int h) -> HWND {
        HWND b = CreateWindowW(L"BUTTON", txt, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                               x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
        SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_ui), TRUE);
        return b;
      };
      auto mk_lbl = [&](const wchar_t* txt, int x, int y, int w, int h) -> HWND {
        HWND l = CreateWindowW(L"STATIC", txt, WS_CHILD | WS_VISIBLE,
                               x, y, w, h, hwnd, nullptr, inst, nullptr);
        SendMessageW(l, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_ui), TRUE);
        return l;
      };

      // Row 1: File, Templates, Includes & .ADF Export
      mk_lbl(L"Template:", 10, 10, 66, 22);
      st.h_template_combo = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                                          78, 7, 206, 200, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdTemplateCombo)), inst, nullptr);
      SendMessageW(st.h_template_combo, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_ui), TRUE);
      SendMessageW(st.h_template_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"1. Copper Rainbow & Macro Demo"));
      SendMessageW(st.h_template_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"2. AmigaOS Exec & DOS CLI Output"));
      SendMessageW(st.h_template_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"3. Paula Audio Hardware Chime"));
      SendMessageW(st.h_template_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"4. RSRESET Structs, Macros & REPT"));
      SendMessageW(st.h_template_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"5. Bootable .ADF Bootblock Intro"));
      SendMessageW(st.h_template_combo, CB_SETCURSEL, 0, 0);

      mk_btn(L"Load Template", kIdBtnLoadTemplate, 288, 6, 110, 25);
      mk_btn(L"Load .ASM...", kIdBtnOpenAsm, 402, 6, 96, 25);
      mk_btn(L"Save .ASM", kIdBtnSaveAsm, 502, 6, 86, 25);
      mk_btn(L"Save As...", kIdBtnSaveAsmAs, 592, 6, 82, 25);
      mk_btn(L"Save Code to .ADF Floppy...", kIdBtnSaveAdf, 678, 6, 188, 25);
      mk_btn(L"+Include/Macro", kIdBtnInsertInc, 870, 6, 116, 25);

      // Row 2: Modern Assembler Options & Assemble / Disassemble / Inject / Extract
      mk_lbl(L"CPU:", 10, 40, 34, 22);
      st.h_cpu_combo = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                                     46, 37, 88, 200, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdCpuCombo)), inst, nullptr);
      SendMessageW(st.h_cpu_combo, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_ui), TRUE);
      for (const wchar_t* cn : {L"68000", L"68010", L"68020", L"68030", L"68040", L"68060", L"68080"}) {
        SendMessageW(st.h_cpu_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(cn));
      }
      SendMessageW(st.h_cpu_combo, CB_SETCURSEL, 2, 0);

      mk_lbl(L"ORG/Addr:", 140, 40, 68, 22);
      st.h_edit_org = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"$00040000", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                      210, 37, 84, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdEditOrgAddr)), inst, nullptr);
      SendMessageW(st.h_edit_org, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_mono), TRUE);

      mk_lbl(L"Len:", 300, 40, 32, 22);
      st.h_edit_len = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"$0080", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                      334, 37, 58, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdEditLen)), inst, nullptr);
      SendMessageW(st.h_edit_len, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_mono), TRUE);

      st.h_chk_opt = CreateWindowW(L"BUTTON", L"Opt Quick", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                   398, 38, 88, 22, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdChkOptQuick)), inst, nullptr);
      SendMessageW(st.h_chk_opt, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_ui), TRUE);
      SendMessageW(st.h_chk_opt, BM_SETCHECK, BST_CHECKED, 0);

      st.h_chk_boot = CreateWindowW(L"BUTTON", L"Bootblock .ADF", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                    490, 38, 118, 22, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdChkBootblock)), inst, nullptr);
      SendMessageW(st.h_chk_boot, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_ui), TRUE);

      mk_btn(L"Assemble", kIdBtnAssemble, 614, 36, 86, 26);
      mk_btn(L"Inject -> RAM", kIdBtnInjectRam, 704, 36, 108, 26);
      mk_btn(L"Inject && Call", kIdBtnInjectRun, 816, 36, 106, 26);
      mk_btn(L"Extract <- RAM", kIdBtnExtractRam, 926, 36, 112, 26);
      mk_btn(L"Disassemble RAM -> Editor", kIdBtnDisasmToEd, 1042, 36, 188, 26);
      mk_btn(L"Highlight", kIdBtnRehighlight, 1234, 36, 84, 26);

      // Right Pane Top Controls: Live Debugger Step & Breakpoints
      mk_btn(L"Pause / Break", kIdBtnDbgPause, 996, 6, 104, 25);
      mk_btn(L"Run / Go (F5)", kIdBtnDbgRun, 1104, 6, 104, 25);
      mk_btn(L"Step In (F11)", kIdBtnDbgStepIn, 1212, 6, 104, 25);
      mk_btn(L"Step Over (F10)", kIdBtnDbgStepOver, 1320, 6, 116, 25);
      mk_btn(L"Step Frame", kIdBtnDbgStepFrame, 1440, 6, 94, 25);

      // Left Pane: RichEdit 680x0 Assembler Editor with Syntax Highlighting
      LoadLibraryW(L"Msftedit.dll");
      LoadLibraryW(L"Riched20.dll");
      st.h_editor = CreateWindowExW(WS_EX_CLIENTEDGE, RICHEDIT_CLASSW, L"",
                                    WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL |
                                        ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_WANTRETURN,
                                    10, 68, 600, 720, hwnd,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdRichEditor)), inst, nullptr);
      if (!st.h_editor) {
        st.h_editor = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                      WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL |
                                          ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_WANTRETURN,
                                      10, 68, 600, 720, hwnd,
                                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdRichEditor)), inst, nullptr);
      }
      SendMessageW(st.h_editor, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_mono), TRUE);
      SendMessageW(st.h_editor, EM_SETBKGNDCOLOR, 0, RGB(28, 29, 33));
      SendMessageW(st.h_editor, EM_SETEVENTMASK, 0, ENM_CHANGE);
      SendMessageW(st.h_editor, EM_EXLIMITTEXT, 0, 2 * 1024 * 1024);

      // Right Top Pane: Live CPU / Chipset Registers & Disassembly at PC
      st.h_regs = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                  WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
                                  618, 68, 928, 235, hwnd,
                                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdEditRegs)), inst, nullptr);
      SendMessageW(st.h_regs, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_mono_sm), TRUE);

      // Breakpoints & Hex Viewer Navigation Bar
      HWND lbl_bp = mk_lbl(L"BP Addr:", 618, 310, 58, 22);
      SetWindowLongPtrW(lbl_bp, GWLP_ID, 9190);
      st.h_edit_bp = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"$00040000", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                     678, 307, 80, 24, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdEditBpAddr)), inst, nullptr);
      SendMessageW(st.h_edit_bp, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_mono_sm), TRUE);
      mk_btn(L"+BP", kIdBtnBpAdd, 762, 306, 50, 25);
      mk_btn(L"-BP", kIdBtnBpDel, 816, 306, 50, 25);
      mk_btn(L"BP@PC", kIdBtnBpAtPc, 870, 306, 66, 25);
      mk_btn(L"Clear BPs", kIdBtnBpClear, 940, 306, 78, 25);
      mk_btn(L"Run->Addr", kIdBtnDbgRunToAddr, 1022, 306, 84, 25);

      mk_btn(L"Hex@PC", kIdBtnHexAtPc, 1112, 306, 72, 25);
      mk_btn(L"@SP", kIdBtnHexAtSp, 1188, 306, 50, 25);
      mk_btn(L"@ORG", kIdBtnHexAtOrg, 1242, 306, 58, 25);
      mk_btn(L"Custom", kIdBtnHexCustom, 1304, 306, 66, 25);
      mk_btn(L"ROM", kIdBtnHexRom, 1374, 306, 52, 25);
      mk_btn(L"<-256", kIdBtnHexPrev, 1430, 306, 56, 25);
      mk_btn(L"+256->", kIdBtnHexNext, 1490, 306, 56, 25);

      // Right Middle Pane: Interactive Hex Viewer
      st.h_hex = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                 WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
                                 618, 336, 928, 210, hwnd,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdEditHex)), inst, nullptr);
      SendMessageW(st.h_hex, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_mono_sm), TRUE);

      // Right Bottom Pane: Live Debugging Console & Machine Code Monitor Command Line
      st.h_console = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                     WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                                     618, 552, 928, 204, hwnd,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdEditConsole)), inst, nullptr);
      SendMessageW(st.h_console, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_mono_sm), TRUE);

      HWND lbl_mon = mk_lbl(L"Monitor>", 618, 764, 62, 22);
      SetWindowLongPtrW(lbl_mon, GWLP_ID, 9191);
      st.h_edit_cmd = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"help", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                      682, 761, 470, 25, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdEditMonCmd)), inst, nullptr);
      SendMessageW(st.h_edit_cmd, WM_SETFONT, reinterpret_cast<WPARAM>(st.font_mono), TRUE);
      mk_btn(L"Execute Cmd", kIdBtnMonExec, 1156, 760, 106, 26);
      mk_btn(L"Help", kIdBtnMonHelp, 1266, 760, 56, 26);
      mk_btn(L"Exec Tasks", kIdBtnMonTasks, 1326, 760, 88, 26);
      mk_btn(L"PC Trace", kIdBtnMonTrace, 1418, 760, 76, 26);
      mk_btn(L"Cls", kIdBtnMonClear, 1498, 760, 48, 26);

      // Load initial template #0 and highlight
      set_window_text_utf8(st.h_editor, get_template_source(0));
      apply_syntax_highlighting();
      st.console_log.clear();
      append_console(
          "Motorola 680x0 Assembler IDE, Machine Code Monitor & Live Debugger Ready.\r\n"
          "Supports 68000/010/020/030/040/060/080, MACRO/ENDM, INCLUDE, REPT, RSRESET, Live RAM Inject/Extract, .ADF Export & Step Debugging.\r\n"
          "Type 'help' in the Monitor> prompt below or click Assemble / Inject -> RAM.\r\n");
      refresh_debugger_pane();
      refresh_hex_viewer();
      SetTimer(hwnd, 1, 150, nullptr);
      return 0;
    }
    case WM_SIZE: {
      int cw = LOWORD(lp);
      int ch = HIWORD(lp);
      if (cw > 400 && ch > 300) {
        int left_w = std::max(380, (cw * 40) / 100);
        int right_x = left_w + 18;
        int right_w = std::max(380, cw - right_x - 10);
        int ed_h = std::max(200, ch - 78);
        if (st.h_editor) MoveWindow(st.h_editor, 10, 68, left_w, ed_h, TRUE);

        int regs_h = 235;
        if (st.h_regs) MoveWindow(st.h_regs, right_x, 68, right_w, regs_h, TRUE);

        int bp_y = 306;
        int bx = right_x;
        if (HWND h = GetDlgItem(hwnd, 9190)) { MoveWindow(h, bx, bp_y + 4, 58, 22, TRUE); }
        bx += 60;
        if (st.h_edit_bp) { MoveWindow(st.h_edit_bp, bx, bp_y + 1, 80, 24, TRUE); }
        bx += 84;
        struct BpBtn { int id; int w; };
        const BpBtn bp_btns[] = {
            {kIdBtnBpAdd, 50}, {kIdBtnBpDel, 50}, {kIdBtnBpAtPc, 66},
            {kIdBtnBpClear, 78}, {kIdBtnDbgRunToAddr, 84},
            {kIdBtnHexAtPc, 72}, {kIdBtnHexAtSp, 50}, {kIdBtnHexAtOrg, 58},
            {kIdBtnHexCustom, 66}, {kIdBtnHexRom, 52}, {kIdBtnHexPrev, 56}, {kIdBtnHexNext, 56}
        };
        for (size_t i = 0; i < std::size(bp_btns); ++i) {
          if (i == 5) bx += 6;
          if (HWND h = GetDlgItem(hwnd, bp_btns[i].id)) {
            MoveWindow(h, bx, bp_y, bp_btns[i].w, 25, TRUE);
          }
          bx += bp_btns[i].w + 4;
        }

        int hex_y = 336;
        int hex_h = std::max(140, (ch - hex_y - 46) * 45 / 100);
        if (st.h_hex) MoveWindow(st.h_hex, right_x, hex_y, right_w, hex_h, TRUE);

        int con_y = hex_y + hex_h + 6;
        int con_h = std::max(100, ch - con_y - 38);
        if (st.h_console) MoveWindow(st.h_console, right_x, con_y, right_w, con_h, TRUE);

        int mon_y = con_y + con_h + 6;
        int mon_btns_w = 106 + 4 + 56 + 4 + 88 + 4 + 76 + 4 + 48;
        if (HWND h = GetDlgItem(hwnd, 9191)) MoveWindow(h, right_x, mon_y + 4, 62, 22, TRUE);
        int cmd_x = right_x + 64;
        int cmd_w = std::max(120, right_x + right_w - cmd_x - mon_btns_w - 6);
        if (st.h_edit_cmd) MoveWindow(st.h_edit_cmd, cmd_x, mon_y + 1, cmd_w, 25, TRUE);
        int mbx = cmd_x + cmd_w + 6;
        const BpBtn mon_btns[] = {
            {kIdBtnMonExec, 106}, {kIdBtnMonHelp, 56}, {kIdBtnMonTasks, 88},
            {kIdBtnMonTrace, 76}, {kIdBtnMonClear, 48}
        };
        for (const auto& mb : mon_btns) {
          if (HWND h = GetDlgItem(hwnd, mb.id)) MoveWindow(h, mbx, mon_y, mb.w, 26, TRUE);
          mbx += mb.w + 4;
        }
      }
      return 0;
    }
    case WM_TIMER: {
      if (wp == 1 && IsWindowVisible(hwnd)) {
        a500::Machine* m = st.cb.get_machine ? st.cb.get_machine() : nullptr;
        if (m && m->debug_bp_hit()) {
          if (st.cb.set_paused && st.cb.is_paused && !st.cb.is_paused()) {
            st.cb.set_paused(true);
            char msg[128];
            std::snprintf(msg, sizeof(msg), "\r\n[BREAKPOINT HIT at PC=$%08X]\r\n", m->debug_bp_hit_pc());
            append_console(msg);
          }
        }
        if (m && st.call_active) {
          uint32_t cur_pc = m->cpu().pc & ~1u;
          if (cur_pc < st.call_target_start || cur_pc > st.call_tramp_addr + 6u) {
            st.call_active = false;
            char cmsg[160];
            std::snprintf(cmsg, sizeof(cmsg),
                          "LAST CALL @ $%08X: RTS completed -> returned cleanly to $%08X",
                          st.call_target_start, st.saved_os_ret_pc);
            st.last_call_summary = cmsg;
            std::snprintf(cmsg, sizeof(cmsg),
                          "Live injected routine @ $%08X finished (RTS) and returned cleanly to AmigaOS @ $%08X.\r\n",
                          st.call_target_start, st.saved_os_ret_pc);
            append_console(cmsg);
            refresh_hex_viewer();
          }
        }
        refresh_debugger_pane();
      }
      return 0;
    }
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT: {
      HDC hdc = reinterpret_cast<HDC>(wp);
      HWND ctrl = reinterpret_cast<HWND>(lp);
      if (msg == WM_CTLCOLOREDIT || ctrl == st.h_regs || ctrl == st.h_hex || ctrl == st.h_console) {
        SetTextColor(hdc, RGB(232, 226, 214));
        SetBkColor(hdc, RGB(28, 29, 33));
        return reinterpret_cast<LRESULT>(st.br_panel);
      }
      SetTextColor(hdc, RGB(36, 33, 29));
      SetBkColor(hdc, RGB(198, 191, 175));
      return reinterpret_cast<LRESULT>(st.br_bg);
    }
    case WM_COMMAND: {
      int id = LOWORD(wp);
      int code = HIWORD(wp);
      if (id == kIdRichEditor && code == EN_CHANGE) {
        return 0;
      }
      a500::Machine* m = st.cb.get_machine ? st.cb.get_machine() : nullptr;

      if (id == kIdBtnRehighlight) {
        apply_syntax_highlighting();
        return 0;
      }
      if (id == kIdBtnLoadTemplate) {
        int idx = static_cast<int>(SendMessageW(st.h_template_combo, CB_GETCURSEL, 0, 0));
        set_window_text_utf8(st.h_editor, get_template_source(idx < 0 ? 0 : idx));
        apply_syntax_highlighting();
        SendMessageW(st.h_chk_boot, BM_SETCHECK, (idx == 4) ? BST_CHECKED : BST_UNCHECKED, 0);
        return 0;
      }
      if (id == kIdBtnInsertInc) {
        std::string cur = get_window_text_utf8(st.h_editor);
        std::string snippet =
            "        INCLUDE \"hardware/custom.i\"\n"
            "        INCLUDE \"exec/exec_lib.i\"\n"
            "        INCLUDE \"dos/dos_lib.i\"\n\n"
            "WAIT_VBL MACRO\n"
            ".wv\\@:  MOVE.B  $DFF006,D0\n"
            "        CMPI.B  #\\1,D0\n"
            "        BNE.S   .wv\\@\n"
            "        ENDM\n\n";
        set_window_text_utf8(st.h_editor, snippet + cur);
        apply_syntax_highlighting();
        return 0;
      }
      if (id == kIdBtnOpenAsm) {
        wchar_t file[MAX_PATH]{};
        OPENFILENAMEW ofn{sizeof(ofn)};
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = L"680x0 Assembly Source (*.asm;*.s;*.i)\0*.asm;*.s;*.i\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile = file;
        ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn)) {
          std::ifstream f(file, std::ios::binary);
          if (f) {
            std::ostringstream ss;
            ss << f.rdbuf();
            st.current_asm_path = wide_to_utf8(file);
            set_window_text_utf8(st.h_editor, ss.str());
            apply_syntax_highlighting();
            append_console("Loaded .ASM file: " + st.current_asm_path + "\r\n");
          }
        }
        return 0;
      }
      if (id == kIdBtnSaveAsm || id == kIdBtnSaveAsmAs) {
        std::wstring target_w = utf8_to_wide(st.current_asm_path);
        if (id == kIdBtnSaveAsmAs || target_w.empty()) {
          wchar_t file[MAX_PATH] = L"program.asm";
          OPENFILENAMEW ofn{sizeof(ofn)};
          ofn.hwndOwner = hwnd;
          ofn.lpstrFilter = L"680x0 Assembly Source (*.asm)\0*.asm\0All Files (*.*)\0*.*\0";
          ofn.lpstrFile = file;
          ofn.nMaxFile = MAX_PATH;
          ofn.lpstrDefExt = L"asm";
          ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
          if (!GetSaveFileNameW(&ofn)) return 0;
          target_w = file;
          st.current_asm_path = wide_to_utf8(target_w);
        }
        std::string txt = get_window_text_utf8(st.h_editor);
        std::ofstream out(target_w, std::ios::binary);
        if (out) {
          out.write(txt.data(), static_cast<std::streamsize>(txt.size()));
          append_console("Saved .ASM source file: " + st.current_asm_path + "\r\n");
        }
        return 0;
      }
      if (id == kIdBtnSaveAdf) {
        apply_syntax_highlighting();
        if (!do_assemble_current(true) || st.last_asm.code.empty()) {
          MessageBoxW(hwnd, L"Assembly failed or produced 0 bytes. Check the Build/Debug Console for errors.",
                      L"680x0 Assembler Error", MB_OK | MB_ICONERROR);
          return 0;
        }
        wchar_t file[MAX_PATH] = L"asm68k_program.adf";
        OPENFILENAMEW ofn{sizeof(ofn)};
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = L"Amiga 3.5\" Floppy Disk Image (*.adf)\0*.adf\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile = file;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrDefExt = L"adf";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetSaveFileNameW(&ofn)) {
          std::string adf_path = wide_to_utf8(file);
          std::string stem = std::filesystem::path(file).stem().string();
          bool boot_mode = (SendMessageW(st.h_chk_boot, BM_GETCHECK, 0, 0) == BST_CHECKED);
          std::string src = get_window_text_utf8(st.h_editor);
          if (a500::create_adf_with_assembled_code(adf_path, stem, st.last_asm.code, src, boot_mode)) {
            append_console("Saved assembled code, AmigaDOS Hunk executable, .bin & .asm to .ADF floppy: " + adf_path + "\r\n");
            if (st.cb.mount_adf_in_drive) {
              int ans = MessageBoxW(hwnd,
                                    L"Saved assembled 680x0 code to .ADF floppy disk image!\n\n"
                                    L"Mount this .ADF disk in DF0: now?",
                                    L"680x0 .ADF Floppy Created", MB_YESNO | MB_ICONQUESTION);
              if (ans == IDYES) {
                st.cb.mount_adf_in_drive(0, adf_path);
                append_console("Mounted " + adf_path + " in DF0:.\r\n");
              }
            }
          } else {
            append_console("Failed to write .ADF floppy image: " + adf_path + "\r\n");
          }
        }
        return 0;
      }
      if (id == kIdBtnAssemble) {
        apply_syntax_highlighting();
        do_assemble_current(true);
        return 0;
      }
      if (id == kIdBtnInjectRam || id == kIdBtnInjectRun) {
        apply_syntax_highlighting();
        if (!do_assemble_current(true) || st.last_asm.code.empty()) {
          MessageBoxW(hwnd,
                      L"Assembly failed or produced 0 bytes.\nCheck the Build / Debug Console for syntax errors.",
                      L"680x0 Assembler — Inject Error", MB_OK | MB_ICONERROR);
          return 0;
        }
        if (!m) {
          append_console("Error: No active Amiga Machine instance.\r\n");
          return 0;
        }
        const bool is_call = (id == kIdBtnInjectRun);
        const uint32_t target = st.last_asm.org & ~1u;

        // If a previous injected call is still active, restore the saved AmigaOS context before re-injecting
        if (is_call && st.call_active &&
            m->cpu().pc >= st.call_target_start && m->cpu().pc <= st.call_tramp_addr + 6u) {
          m->cpu().ssp = st.saved_os_ssp;
          m->cpu().usp = st.saved_os_usp;
          m->cpu().msp = st.saved_os_msp;
          m->cpu().write_sr(st.saved_os_sr);
          m->cpu().pc = st.saved_os_ret_pc;
          for (int r = 0; r < 8; ++r) m->cpu().d[r] = st.saved_os_d[r];
          for (int r = 0; r < 7; ++r) m->cpu().a[r] = st.saved_os_a[r];
          st.call_active = false;
        }

        // Prepare machine: drop /OVL if targeting Chip RAM, clear STOP/HALT, and ensure a valid stack pointer
        m->prepare_for_ram_injection(target, is_call);

        for (size_t i = 0; i < st.last_asm.code.size(); ++i) {
          m->write8(target + static_cast<uint32_t>(i), st.last_asm.code[i]);
        }
        st.hex_view_addr = target;
        char msg[200];
        std::snprintf(msg, sizeof(msg),
                      "Injected %zu bytes of assembled 680x0 machine code into Emulator RAM at $%08X..$%08X.\r\n",
                      st.last_asm.code.size(), target,
                      target + static_cast<uint32_t>(st.last_asm.code.size()) - 1u);
        append_console(msg);

        if (is_call) {
          // Save interrupted AmigaOS CPU state so the return trampoline restores all registers & SR cleanly on RTS
          m->cpu().sync_sp_from_a7();
          st.saved_os_ret_pc = m->cpu().pc & ~1u;
          st.saved_os_sr = m->cpu().sr;
          st.saved_os_ssp = m->cpu().ssp;
          st.saved_os_usp = m->cpu().usp;
          st.saved_os_msp = m->cpu().msp;
          for (int r = 0; r < 8; ++r) st.saved_os_d[r] = m->cpu().d[r];
          for (int r = 0; r < 7; ++r) st.saved_os_a[r] = m->cpu().a[r];

          // Write 6-byte register-restoring return trampoline right after injected code:
          //   MOVEM.L (SP)+,D0-D7/A0-A6  ($4CDF $7FFF)
          //   RTE                        ($4E73)
          const uint32_t tramp_addr = (target + static_cast<uint32_t>(st.last_asm.code.size()) + 3u) & ~1u;
          m->write16(tramp_addr + 0u, 0x4CDFu);
          m->write16(tramp_addr + 2u, 0x7FFFu);
          m->write16(tramp_addr + 4u, 0x4E73u);

          // Enter Supervisor mode with IPL=7 ($2700) so VBlank/CIA IRQs cannot preempt the injected call mid-routine
          m->cpu().write_sr(static_cast<uint16_t>((st.saved_os_sr & 0x001Fu) | 0x2700u));
          m->cpu().a[7] &= ~1u;

          auto write_be32 = [&](uint32_t a, uint32_t v) {
            m->write16(a, static_cast<uint16_t>((v >> 16) & 0xFFFFu));
            m->write16(a + 2u, static_cast<uint16_t>(v & 0xFFFFu));
          };

          // Push RTE exception frame (Format $0 word on 68010+, ret_pc, saved_os_sr)
          if (m->cpu_010_plus()) {
            m->cpu().a[7] -= 2u;
            m->write16(m->cpu().a[7], 0x0000u);
          }
          m->cpu().a[7] -= 4u;
          write_be32(m->cpu().a[7], st.saved_os_ret_pc);
          m->cpu().a[7] -= 2u;
          m->write16(m->cpu().a[7], st.saved_os_sr);

          // Push saved D0-D7 and A0-A6 (60 bytes) for MOVEM.L (SP)+,D0-D7/A0-A6
          m->cpu().a[7] -= 60u;
          for (int r = 0; r < 8; ++r) {
            write_be32(m->cpu().a[7] + static_cast<uint32_t>(r * 4), st.saved_os_d[r]);
          }
          for (int r = 0; r < 7; ++r) {
            write_be32(m->cpu().a[7] + 32u + static_cast<uint32_t>(r * 4), st.saved_os_a[r]);
          }

          // Push trampoline return address for the injected routine's RTS
          m->cpu().a[7] -= 4u;
          write_be32(m->cpu().a[7], tramp_addr);
          m->cpu().sync_sp_from_a7();
          m->cpu().pc = target;

          st.call_active = true;
          st.call_target_start = target;
          st.call_tramp_addr = tramp_addr;

          // Clear debug output buffer at $0007F400 before running
          if (target > 0x0007F500u || target + st.last_asm.code.size() < 0x0007F400u) {
            m->write8(0x0007F400u, 0);
          }

          // Unpause emulation (also dismisses Boing startup splash screen if active)
          if (st.cb.set_paused) st.cb.set_paused(false);

          // Execute initial synchronous slice so bounded subroutines finish immediately and report output registers,
          // while multi-frame visual/audio routines render their first frame and continue running live at 50/60 Hz
          constexpr int kMaxSyncSteps = 25000;
          int steps_run = 0;
          uint64_t cyc_before = m->cpu().cycles;
          bool hit_user_bp = false;
          while (m->cpu().pc != tramp_addr && !m->cpu().halted && steps_run < kMaxSyncSteps) {
            if (steps_run > 0 && m->has_breakpoint(m->cpu().pc)) {
              hit_user_bp = true;
              break;
            }
            m->step_instruction();
            ++steps_run;
          }
          uint64_t cyc_used = m->cpu().cycles - cyc_before;

          if (hit_user_bp) {
            if (st.cb.set_paused) st.cb.set_paused(true);
            char bpmsg[160];
            std::snprintf(bpmsg, sizeof(bpmsg),
                          "[BREAKPOINT HIT inside injected routine at PC=$%08X after %d instruction(s)]\r\n",
                          m->cpu().pc, steps_run);
            append_console(bpmsg);
            st.last_call_summary = "PAUSED AT BP $" + a500::asm68k::hex_u32(m->cpu().pc).substr(1);
          } else if (m->cpu().pc == tramp_addr) {
            // Bounded routine finished and hit RTS! Snapshot its output registers before trampoline restores OS state
            uint32_t out_d[8]{}, out_a[8]{};
            for (int r = 0; r < 8; ++r) {
              out_d[r] = m->cpu().d[r];
              out_a[r] = m->cpu().a[r];
            }
            // Step the 2 trampoline instructions: MOVEM.L (SP)+,D0-D7/A0-A6 and RTE
            m->step_instruction();
            m->step_instruction();
            st.call_active = false;

            // Check if the routine wrote an ASCII output message to $0007F400
            uint8_t first_ch = m->read8(0x0007F400u);
            if (first_ch >= 32 && first_ch < 127) {
              std::string out_txt;
              for (uint32_t k = 0; k < 256; ++k) {
                uint8_t ch = m->read8(0x0007F400u + k);
                if (ch == 0) break;
                if (ch >= 32 || ch == '\n' || ch == '\t') out_txt.push_back(static_cast<char>(ch));
              }
              if (!out_txt.empty()) {
                append_console("[Program Output]: " + out_txt + (out_txt.back() == '\n' ? "" : "\r\n"));
              }
            }

            char sum_buf[160];
            std::snprintf(sum_buf, sizeof(sum_buf),
                          "LAST CALL @ $%08X: RTS ok (%d instrs, D0=$%08X D1=$%08X A0=$%08X)",
                          target, steps_run, out_d[0], out_d[1], out_a[0]);
            st.last_call_summary = sum_buf;

            char rmsg[512];
            std::snprintf(rmsg, sizeof(rmsg),
                          "Executed injected routine @ $%08X -> RTS completed in %d instruction(s) (%llu cycles), returned to $%08X.\r\n"
                          "  Result D0-D3: D0=$%08X D1=$%08X D2=$%08X D3=$%08X\r\n"
                          "  Result D4-D7: D4=$%08X D5=$%08X D6=$%08X D7=$%08X\r\n"
                          "  Result A0-A6: A0=$%08X A1=$%08X A2=$%08X A3=$%08X A4=$%08X A5=$%08X A6=$%08X\r\n",
                          target, steps_run, static_cast<unsigned long long>(cyc_used), st.saved_os_ret_pc,
                          out_d[0], out_d[1], out_d[2], out_d[3],
                          out_d[4], out_d[5], out_d[6], out_d[7],
                          out_a[0], out_a[1], out_a[2], out_a[3], out_a[4], out_a[5], out_a[6]);
            append_console(rmsg);

            // Run 1 frame so any audio DMA (e.g. Paula chime) or video register change takes immediate effect
            m->run_frame();
          } else if (m->cpu().halted) {
            st.call_active = false;
            st.last_call_summary = "FAULT / HALTED @ $" + a500::asm68k::hex_u32(m->cpu().pc).substr(1);
            append_console("Warning: CPU halted during injected routine execution.\r\n");
          } else {
            // Multi-frame live demo/loop (e.g. Template #1 Copper Rainbow Bars): render first frame immediately
            // and let the main window's 50/60 Hz loop animate the remaining frames until RTS
            m->run_frame();
            char lmsg[200];
            std::snprintf(lmsg, sizeof(lmsg),
                          "RUNNING INJECTED ROUTINE @ $%08X (Return -> $%08X)",
                          target, st.saved_os_ret_pc);
            st.last_call_summary = lmsg;
            std::snprintf(lmsg, sizeof(lmsg),
                          "Executing live multi-frame routine @ $%08X on Emulator Display (trampoline @ $%08X -> return $%08X)...\r\n",
                          target, tramp_addr, st.saved_os_ret_pc);
            append_console(lmsg);
          }
        }
        refresh_debugger_pane();
        refresh_hex_viewer();
        if (st.cb.refresh_main_window) st.cb.refresh_main_window();
        return 0;
      }
      if (id == kIdBtnExtractRam || id == kIdBtnDisasmToEd) {
        if (!m) return 0;
        uint32_t addr = parse_hex_or_dec(get_window_text_utf8(st.h_edit_org), 0x00040000);
        uint32_t len = std::clamp(parse_hex_or_dec(get_window_text_utf8(st.h_edit_len), 0x80), 2u, 65536u);
        std::vector<uint8_t> buf(len);
        for (uint32_t i = 0; i < len; ++i) buf[i] = m->read8(addr + i);
        st.hex_view_addr = addr;
        refresh_hex_viewer();
        auto dlines = a500::asm68k::disassemble_buffer(buf.data(), buf.size(), addr, 512);
        std::string asm_txt = a500::asm68k::format_disasm_as_asm_source(dlines, addr);
        if (id == kIdBtnDisasmToEd) {
          set_window_text_utf8(st.h_editor, asm_txt);
          apply_syntax_highlighting();
          append_console("Disassembled $" + a500::asm68k::hex_u32(len).substr(1) +
                         " bytes from Emulator RAM @ " + a500::asm68k::hex_u32(addr) + " into Editor.\r\n");
        } else {
          append_console("\r\n=== Extracted & Disassembled from Emulator RAM @ " +
                         a500::asm68k::hex_u32(addr) + " (" + std::to_string(len) + " bytes) ===\r\n" + asm_txt);
        }
        return 0;
      }
      if (id == kIdBtnDbgPause) {
        if (st.cb.set_paused) st.cb.set_paused(true);
        refresh_debugger_pane();
        refresh_hex_viewer();
        append_console("Emulation paused in 680x0 Live Debugger.\r\n");
        return 0;
      }
      if (id == kIdBtnDbgRun) {
        execute_monitor_command("g");
        return 0;
      }
      if (id == kIdBtnDbgStepIn) {
        execute_monitor_command("s 1");
        return 0;
      }
      if (id == kIdBtnDbgStepOver) {
        execute_monitor_command("n");
        return 0;
      }
      if (id == kIdBtnDbgStepFrame) {
        if (m) {
          if (st.cb.set_paused) st.cb.set_paused(true);
          m->clear_debug_bp_hit();
          m->run_frame();
          refresh_debugger_pane();
          refresh_hex_viewer();
          if (st.cb.refresh_main_window) st.cb.refresh_main_window();
          append_console("Advanced 1 full PAL/NTSC frame.\r\n");
        }
        return 0;
      }
      if (id == kIdBtnDbgRunToAddr) {
        if (m) {
          uint32_t target = parse_hex_or_dec(get_window_text_utf8(st.h_edit_bp), 0x040000);
          m->set_temp_breakpoint(target);
          m->clear_debug_bp_hit();
          if (st.cb.set_paused) st.cb.set_paused(false);
          append_console("Running until one-shot breakpoint at " + a500::asm68k::hex_u32(target) + "...\r\n");
        }
        return 0;
      }
      if (id == kIdBtnBpAdd) {
        execute_monitor_command("b " + get_window_text_utf8(st.h_edit_bp));
        return 0;
      }
      if (id == kIdBtnBpDel) {
        execute_monitor_command("bd " + get_window_text_utf8(st.h_edit_bp));
        return 0;
      }
      if (id == kIdBtnBpAtPc) {
        if (m) {
          set_window_text_utf8(st.h_edit_bp, a500::asm68k::hex_u32(m->cpu().pc));
          execute_monitor_command("b " + a500::asm68k::hex_u32(m->cpu().pc));
        }
        return 0;
      }
      if (id == kIdBtnBpClear) {
        execute_monitor_command("bc");
        return 0;
      }
      if (id == kIdBtnHexAtPc && m) { st.hex_view_addr = m->cpu().pc & ~15u; refresh_hex_viewer(); return 0; }
      if (id == kIdBtnHexAtSp && m) { st.hex_view_addr = m->cpu().a[7] & ~15u; refresh_hex_viewer(); return 0; }
      if (id == kIdBtnHexAtOrg) { st.hex_view_addr = parse_hex_or_dec(get_window_text_utf8(st.h_edit_org), 0x040000); refresh_hex_viewer(); return 0; }
      if (id == kIdBtnHexCustom) { st.hex_view_addr = 0xDFF000; refresh_hex_viewer(); return 0; }
      if (id == kIdBtnHexRom) { st.hex_view_addr = 0xF80000; refresh_hex_viewer(); return 0; }
      if (id == kIdBtnHexPrev) { st.hex_view_addr = (st.hex_view_addr - 256u) & 0xFFFFFFu; refresh_hex_viewer(); return 0; }
      if (id == kIdBtnHexNext) { st.hex_view_addr = (st.hex_view_addr + 256u) & 0xFFFFFFu; refresh_hex_viewer(); return 0; }

      if (id == kIdBtnMonExec) {
        execute_monitor_command(get_window_text_utf8(st.h_edit_cmd));
        return 0;
      }
      if (id == kIdBtnMonHelp) { execute_monitor_command("help"); return 0; }
      if (id == kIdBtnMonTasks) { execute_monitor_command("tasks"); return 0; }
      if (id == kIdBtnMonTrace) { execute_monitor_command("tr"); return 0; }
      if (id == kIdBtnMonClear) { execute_monitor_command("cls"); return 0; }
      return 0;
    }
    case WM_CLOSE: {
      ShowWindow(hwnd, SW_HIDE);
      return 0;
    }
    case WM_DESTROY: {
      KillTimer(hwnd, 1);
      if (st.font_ui) { DeleteObject(st.font_ui); st.font_ui = nullptr; }
      if (st.font_mono) { DeleteObject(st.font_mono); st.font_mono = nullptr; }
      if (st.font_mono_sm) { DeleteObject(st.font_mono_sm); st.font_mono_sm = nullptr; }
      if (st.br_bg) { DeleteObject(st.br_bg); st.br_bg = nullptr; }
      if (st.br_panel) { DeleteObject(st.br_panel); st.br_panel = nullptr; }
      st.hwnd = nullptr;
      return 0;
    }
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace detail

inline void open_asm_ide_window(HWND parent, const IdeCallbacks& cb, bool pause_on_enter = false) {
  auto& st = detail::state();
  st.cb = cb;
  if (pause_on_enter && st.cb.set_paused) {
    st.cb.set_paused(true);
  }
  if (st.hwnd && IsWindow(st.hwnd)) {
    ShowWindow(st.hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(st.hwnd);
    detail::refresh_debugger_pane();
    detail::refresh_hex_viewer();
    return;
  }

  HINSTANCE inst = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(parent, GWLP_HINSTANCE));
  static bool registered = false;
  if (!registered) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = detail::ide_wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(198, 191, 175));
    wc.lpszClassName = L"A500AsmIdeWnd";
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(101));
    RegisterClassW(&wc);
    registered = true;
  }

  RECT wr{0, 0, 1556, 796};
  AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
  CreateWindowExW(0, L"A500AsmIdeWnd",
                  L"Motorola 680x0 Assembler IDE, Disassembler, Machine Code Monitor & Live Debugger",
                  WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                  CW_USEDEFAULT, CW_USEDEFAULT,
                  wr.right - wr.left, wr.bottom - wr.top,
                  nullptr, nullptr, inst, nullptr);
}

inline void notify_emulation_step() {
  auto& st = detail::state();
  a500::Machine* m = st.cb.get_machine ? st.cb.get_machine() : nullptr;
  if (m && m->debug_bp_hit()) {
    if (st.cb.set_paused) st.cb.set_paused(true);
    if (st.hwnd && IsWindow(st.hwnd)) {
      ShowWindow(st.hwnd, SW_SHOWNORMAL);
      detail::refresh_debugger_pane();
      detail::refresh_hex_viewer();
      char msg[128];
      std::snprintf(msg, sizeof(msg), "\r\n[BREAKPOINT HIT at PC=$%08X]\r\n", m->debug_bp_hit_pc());
      detail::append_console(msg);
    }
  }
}

// ============================================================================
// Running System Monitor Pop-Out Window with "Enter 680x0 Live Debugger..."
// ============================================================================
namespace sysmon {

constexpr int kIdBtnEnterDebugger = 9201;
constexpr int kIdBtnRefreshSysMon = 9202;
constexpr int kIdBtnCloseSysMon   = 9203;
constexpr int kIdEditSysMonText   = 9204;

struct SysMonState {
  HWND hwnd = nullptr;
  HWND h_text = nullptr;
  HFONT font_ui = nullptr;
  HFONT font_mono = nullptr;
  IdeCallbacks cb;
};

inline SysMonState& sm_state() {
  static SysMonState s;
  return s;
}

inline void refresh_sysmon_text() {
  auto& sm = sm_state();
  if (!sm.h_text) return;
  a500::Machine* m = sm.cb.get_machine ? sm.cb.get_machine() : nullptr;
  if (!m) return;

  const auto& cpu = m->cpu();
  const auto& cs = m->chipset();
  std::ostringstream oss;
  char hdr[512];
  std::snprintf(hdr, sizeof(hdr),
                "=== Live Running System Monitor ===\r\n"
                "CPU State : PC=$%08X  SR=$%04X  USP=$%08X  SSP=$%08X  VBR=$%08X  CACR=$%08X  Cycles=%llu\r\n"
                "Registers : D0=$%08X D1=$%08X D2=$%08X D3=$%08X  A0=$%08X A1=$%08X A6=$%08X A7=$%08X\r\n"
                "Video/DMA : Frame=%d  Beam=(V:%d, H:%d)  DMACON=$%04X  INTENA=$%04X  INTREQ=$%04X  COP1LC=$%06X\r\n\r\n",
                cpu.pc, cpu.sr, cpu.usp, cpu.ssp, cpu.vbr, cpu.cacr,
                static_cast<unsigned long long>(cpu.cycles),
                cpu.d[0], cpu.d[1], cpu.d[2], cpu.d[3],
                cpu.a[0], cpu.a[1], cpu.a[6], cpu.a[7],
                cs.frame, cs.vpos, cs.hpos, cs.dmacon, cs.intena, cs.intreq, cs.cop1lc());
  oss << hdr;
  oss << m->chipset_summary() << "\n"
      << m->memory_architecture_summary() << "\n"
      << m->autoconfig_boards_summary();
  detail::set_window_text_utf8(sm.h_text, oss.str());
}

inline LRESULT CALLBACK sysmon_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  auto& sm = sm_state();
  switch (msg) {
    case WM_CREATE: {
      sm.hwnd = hwnd;
      sm.font_ui = CreateFontW(-14, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
      sm.font_mono = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                 FIXED_PITCH | FF_MODERN, L"Consolas");
      HINSTANCE inst = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE));

      sm.h_text = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                  WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
                                  12, 12, 856, 510, hwnd,
                                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdEditSysMonText)), inst, nullptr);
      SendMessageW(sm.h_text, WM_SETFONT, reinterpret_cast<WPARAM>(sm.font_mono), TRUE);

      HWND b_dbg = CreateWindowW(L"BUTTON", L"Enter 680x0 Live Debugger, Assembler IDE && Machine Code Monitor...",
                                 WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                 12, 532, 480, 34, hwnd,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdBtnEnterDebugger)), inst, nullptr);
      SendMessageW(b_dbg, WM_SETFONT, reinterpret_cast<WPARAM>(sm.font_ui), TRUE);

      HWND b_ref = CreateWindowW(L"BUTTON", L"Refresh Monitor",
                                 WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                 504, 532, 170, 34, hwnd,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdBtnRefreshSysMon)), inst, nullptr);
      SendMessageW(b_ref, WM_SETFONT, reinterpret_cast<WPARAM>(sm.font_ui), TRUE);

      HWND b_cls = CreateWindowW(L"BUTTON", L"Close",
                                 WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                 686, 532, 182, 34, hwnd,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdBtnCloseSysMon)), inst, nullptr);
      SendMessageW(b_cls, WM_SETFONT, reinterpret_cast<WPARAM>(sm.font_ui), TRUE);

      refresh_sysmon_text();
      SetTimer(hwnd, 1, 500, nullptr);
      return 0;
    }
    case WM_TIMER: {
      if (wp == 1 && IsWindowVisible(hwnd)) {
        refresh_sysmon_text();
      }
      return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT: {
      static HBRUSH s_crt_br = CreateSolidBrush(RGB(28, 29, 33));
      HDC hdc = reinterpret_cast<HDC>(wp);
      SetTextColor(hdc, RGB(232, 226, 214));
      SetBkColor(hdc, RGB(28, 29, 33));
      return reinterpret_cast<LRESULT>(s_crt_br);
    }
    case WM_COMMAND: {
      int id = LOWORD(wp);
      if (id == kIdBtnEnterDebugger) {
        open_asm_ide_window(hwnd, sm.cb, true);
        return 0;
      }
      if (id == kIdBtnRefreshSysMon) {
        refresh_sysmon_text();
        return 0;
      }
      if (id == kIdBtnCloseSysMon) {
        ShowWindow(hwnd, SW_HIDE);
        return 0;
      }
      return 0;
    }
    case WM_CLOSE:
      ShowWindow(hwnd, SW_HIDE);
      return 0;
    case WM_DESTROY:
      KillTimer(hwnd, 1);
      if (sm.font_ui) { DeleteObject(sm.font_ui); sm.font_ui = nullptr; }
      if (sm.font_mono) { DeleteObject(sm.font_mono); sm.font_mono = nullptr; }
      sm.hwnd = nullptr;
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

inline void open_system_monitor_window(HWND parent, const IdeCallbacks& cb) {
  auto& sm = sm_state();
  sm.cb = cb;
  if (sm.hwnd && IsWindow(sm.hwnd)) {
    ShowWindow(sm.hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(sm.hwnd);
    refresh_sysmon_text();
    return;
  }
  HINSTANCE inst = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(parent, GWLP_HINSTANCE));
  static bool registered = false;
  if (!registered) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = sysmon_wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(198, 191, 175));
    wc.lpszClassName = L"A500SysMonWnd";
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(101));
    RegisterClassW(&wc);
    registered = true;
  }
  RECT wr{0, 0, 880, 578};
  AdjustWindowRect(&wr, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
  CreateWindowExW(0, L"A500SysMonWnd",
                  L"Amiga Running System Monitor — Core Chipset, Memory Architecture, AutoConfig & Live CPU",
                  WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE,
                  CW_USEDEFAULT, CW_USEDEFAULT,
                  wr.right - wr.left, wr.bottom - wr.top,
                  parent, nullptr, inst, nullptr);
}

}  // namespace sysmon
}  // namespace a500::asmide
