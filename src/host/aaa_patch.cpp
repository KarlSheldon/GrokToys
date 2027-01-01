#include "a500/aaa_patch.hpp"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace a500 {
namespace {

void put_be16(std::vector<uint8_t>& o, uint16_t v) {
  o.push_back(static_cast<uint8_t>(v >> 8));
  o.push_back(static_cast<uint8_t>(v));
}

void put_be32(std::vector<uint8_t>& o, uint32_t v) {
  o.push_back(static_cast<uint8_t>(v >> 24));
  o.push_back(static_cast<uint8_t>(v >> 16));
  o.push_back(static_cast<uint8_t>(v >> 8));
  o.push_back(static_cast<uint8_t>(v));
}

void patch_be16(std::vector<uint8_t>& o, size_t off, uint16_t v) {
  o[off] = static_cast<uint8_t>(v >> 8);
  o[off + 1] = static_cast<uint8_t>(v);
}

void patch_be32(std::vector<uint8_t>& o, size_t off, uint32_t v) {
  o[off] = static_cast<uint8_t>(v >> 24);
  o[off + 1] = static_cast<uint8_t>(v >> 16);
  o[off + 2] = static_cast<uint8_t>(v >> 8);
  o[off + 3] = static_cast<uint8_t>(v);
}

// Tiny position-aware 68k hunk builder for single-hunk AmigaOS executables & libraries.
struct HunkAsm {
  std::vector<uint8_t> code;
  std::vector<uint32_t> relocs;
  std::map<std::string, uint32_t> labels;
  struct Fixup {
    size_t pos;
    std::string target;
    int kind;  // 0=reloc32, 1=pc16(from pos), 2=rel16(from base), 3=branch8(from pos+1)
    std::string base;
  };
  std::vector<Fixup> fixups;

  uint32_t here() const { return static_cast<uint32_t>(code.size()); }
  void label(const std::string& name) { labels[name] = here(); }
  void align2() {
    if (code.size() & 1u) code.push_back(0);
  }
  void align4() {
    while (code.size() & 3u) code.push_back(0);
  }
  void w(uint16_t v) { put_be16(code, v); }
  void w2(uint16_t a, uint16_t b) {
    put_be16(code, a);
    put_be16(code, b);
  }
  void l(uint32_t v) { put_be32(code, v); }
  void b(uint8_t v) { code.push_back(v); }
  void cstr(const char* s) {
    while (*s) code.push_back(static_cast<uint8_t>(*s++));
    code.push_back(0);
  }
  void ref_reloc32(const std::string& target) {
    const uint32_t off = here();
    relocs.push_back(off);
    fixups.push_back({off, target, 0, ""});
    l(0);
  }
  void ref_pc16(const std::string& target) {
    fixups.push_back({here(), target, 1, ""});
    w(0);
  }
  void ref_rel16(const std::string& target, const std::string& base) {
    fixups.push_back({here(), target, 2, base});
    w(0);
  }
  void bcc_s(uint8_t cond_hi, const std::string& target) {
    b(cond_hi);
    fixups.push_back({here(), target, 3, ""});
    b(0);
  }
  void bcc_w(uint16_t opcode, const std::string& target) {
    w(opcode);
    ref_pc16(target);
  }

  // Emit standard AmigaOS Workbench/CLI startup wrapper prologue.
  // Sets a6 = ExecBase, a5 = WBStartup* (or 0 if launched from CLI).
  void emit_wb_prologue(const std::string& cli_lbl) {
    w2(0x48E7, 0x3F3E);  // movem.l d2-d7/a2-a6,-(sp)
    w2(0x2C78, 0x0004);  // movea.l 4.w,a6
    w(0x93C9);           // suba.l  a1,a1
    w2(0x4EAE, 0xFEDA);  // jsr     _LVOFindTask(a6)
    w(0x2840);           // movea.l d0,a4
    w(0x9BCD);           // suba.l  a5,a5
    w2(0x4AAC, 0x00AC);  // tst.l   pr_CLI(a4)
    bcc_s(0x66, cli_lbl);  // bne.s cli_lbl
    w2(0x41EC, 0x005C);  // lea     pr_MsgPort(a4),a0
    w2(0x4EAE, 0xFE80);  // jsr     _LVOWaitPort(a6)
    w2(0x41EC, 0x005C);  // lea     pr_MsgPort(a4),a0
    w2(0x4EAE, 0xFE8C);  // jsr     _LVOGetMsg(a6)
    w(0x2A40);           // movea.l d0,a5
    label(cli_lbl);
  }

  // Emit standard AmigaOS Workbench/CLI epilogue returning d0 = 0.
  void emit_wb_epilogue(const std::string& exit_lbl, const std::string& nowb_lbl) {
    label(exit_lbl);
    w(0x200D);           // move.l  a5,d0
    bcc_s(0x67, nowb_lbl);  // beq.s nowb_lbl
    w2(0x4EAE, 0xFF7C);  // jsr     _LVOForbid(a6)
    w(0x224D);           // movea.l a5,a1
    w2(0x4EAE, 0xFE86);  // jsr     _LVOReplyMsg(a6)
    label(nowb_lbl);
    w(0x7000);           // moveq   #0,d0
    w2(0x4CDF, 0x7CFC);  // movem.l (sp)+,d2-d7/a2-a6
    w(0x4E75);           // rts
  }

  std::vector<uint8_t> build() {
    align4();
    label("__END__");
    for (const auto& f : fixups) {
      const uint32_t tgt = labels.at(f.target);
      if (f.kind == 0) {
        patch_be32(code, f.pos, tgt);
      } else if (f.kind == 1) {
        const int32_t disp = static_cast<int32_t>(tgt) - static_cast<int32_t>(f.pos);
        patch_be16(code, f.pos, static_cast<uint16_t>(disp));
      } else if (f.kind == 2) {
        const uint32_t base = labels.at(f.base);
        const int32_t disp = static_cast<int32_t>(tgt) - static_cast<int32_t>(base);
        patch_be16(code, f.pos, static_cast<uint16_t>(disp));
      } else if (f.kind == 3) {
        const int32_t disp = static_cast<int32_t>(tgt) - static_cast<int32_t>(f.pos + 1);
        code[f.pos] = static_cast<uint8_t>(disp);
      }
    }
    const uint32_t longs = static_cast<uint32_t>(code.size() / 4);
    std::vector<uint8_t> out;
    put_be32(out, 0x000003F3);  // HUNK_HEADER
    put_be32(out, 0);           // no resident libs
    put_be32(out, 1);           // 1 hunk
    put_be32(out, 0);           // first hunk
    put_be32(out, 0);           // last hunk
    put_be32(out, longs);       // hunk 0 size in longs
    put_be32(out, 0x000003E9);  // HUNK_CODE
    put_be32(out, longs);
    out.insert(out.end(), code.begin(), code.end());
    if (!relocs.empty()) {
      put_be32(out, 0x000003EC);  // HUNK_RELOC32
      put_be32(out, static_cast<uint32_t>(relocs.size()));
      put_be32(out, 0);           // target hunk 0
      for (uint32_t r : relocs) put_be32(out, r);
      put_be32(out, 0);           // end of reloc32
    }
    put_be32(out, 0x000003F2);  // HUNK_END
    return out;
  }
};

bool write_file(const std::filesystem::path& p, const std::vector<uint8_t>& data) {
  if (!p.parent_path().empty()) std::filesystem::create_directories(p.parent_path());
  std::ofstream out(p, std::ios::binary);
  if (!out) return false;
  out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  return static_cast<bool>(out);
}

}  // namespace

std::vector<uint8_t> build_68060_library() {
  HunkAsm a;

  // Safe CLI entry if accidentally executed directly
  a.w(0x70FF);  // moveq #-1,d0
  a.w(0x4E75);  // rts

  // Exec Resident (RomTag)
  a.label("romtag");
  a.w(0x4AFC);                  // rt_MatchWord = RTC_MATCHWORD
  a.ref_reloc32("romtag");      // rt_MatchTag
  a.ref_reloc32("__END__");     // rt_EndSkip
  a.b(0x80);                    // rt_Flags = RTF_AUTOINIT
  a.b(46);                      // rt_Version = 46
  a.b(9);                       // rt_Type = NT_LIBRARY
  a.b(0);                       // rt_Pri = 0
  a.ref_reloc32("libname");     // rt_Name
  a.ref_reloc32("libid");       // rt_IdString
  a.ref_reloc32("inittable");   // rt_Init

  a.align2();
  a.label("inittable");
  a.l(64);                      // lib_PosSize (struct Library=34 + 68060-64 fields)
  a.ref_reloc32("functable");   // relative word function table
  a.l(0);                       // DataTable (none)
  a.ref_reloc32("lib_init");    // InitFunc

  a.label("functable");
  a.w(0xFFFF);  // relative word-offset table marker
  a.ref_rel16("lib_open", "functable");        // -6   Open
  a.ref_rel16("lib_close", "functable");       // -12  Close
  a.ref_rel16("lib_expunge", "functable");     // -18  Expunge
  a.ref_rel16("lib_ext", "functable");         // -24  ExtFunc
  a.ref_rel16("fn_getmem64", "functable");     // -30  Get64MemInfo(a0=info4u32*)
  a.ref_rel16("fn_read64", "functable");       // -36  Read64Ext(d0=hi, d1=lo, a0=out2u32*)
  a.ref_rel16("fn_write64", "functable");      // -42  Write64Ext(d0=hi, d1=lo, d2=vhi, d3=vlo)
  a.ref_rel16("fn_copy64", "functable");       // -48  Copy64Ext(a0=srcDst4u32*, d0=qwords)
  a.w(0xFFFF);

  // InitFunc(d0=libBase, a0=segList, a6=SysBase) -> d0=libBase
  a.label("lib_init");
  a.w2(0x48E7, 0x3C30);  // movem.l d2-d5/a2-a3,-(sp)
  a.w(0x2440);           // movea.l d0,a2            ; a2 = libBase
  a.w2(0x254E, 0x0022);  // move.l  a6,$22(a2)       ; SysBase
  a.w2(0x2548, 0x0026);  // move.l  a0,$26(a2)       ; SegList
  // Advertise 68060 + internal FPU in ExecBase->AttnFlags (+$128)
  a.w2(0x006E, 0x00FF);
  a.w(0x0128);           // ori.w   #$00FF,$0128(a6)
  // Query 68060-64 extended Fast RAM base & size via GETMEM64 ($4E7C)
  a.w2(0x4E7C, 0xA000);  // GETMEM64 base -> D0.Q
  a.w2(0x4E7C, 0xA208);  // GETMEM64 size -> D1.Q
  a.w2(0x4E7C, 0xD002);  // UNPACK64 D0.H -> D2.L
  a.w2(0x4E7C, 0xD203);  // UNPACK64 D1.H -> D3.L
  a.w2(0x2542, 0x002A);  // move.l  d2,$2A(a2)       ; Fast64BaseHi
  a.w2(0x2540, 0x002E);  // move.l  d0,$2E(a2)       ; Fast64BaseLo
  a.w2(0x2543, 0x0032);  // move.l  d3,$32(a2)       ; Fast64SizeHi
  a.w2(0x2541, 0x0036);  // move.l  d1,$36(a2)       ; Fast64SizeLo
  a.w2(0x257C, 0x3036);
  a.w2(0x3034, 0x003A);  // move.l  #'0604',$3A(a2)  ; 68060-64 signature
  a.w(0x200A);           // move.l  a2,d0
  a.w2(0x4CDF, 0x0C3C);  // movem.l (sp)+,d2-d5/a2-a3
  a.w(0x4E75);           // rts

  // Open(a6=libBase) -> d0=libBase
  a.label("lib_open");
  a.w2(0x526E, 0x0020);  // addq.w  #1,lib_OpenCnt(a6)
  a.w2(0x08AE, 0x0003);
  a.w(0x000E);           // bclr    #3,lib_Flags(a6) ; LIBF_DELEXP
  a.w(0x200E);           // move.l  a6,d0
  a.w(0x4E75);           // rts

  // Close(a6=libBase) -> d0=0 or SegList
  a.label("lib_close");
  a.w2(0x536E, 0x0020);  // subq.w  #1,lib_OpenCnt(a6)
  a.bcc_s(0x66, "close_ret0");
  a.w2(0x082E, 0x0003);
  a.w(0x000E);           // btst    #3,lib_Flags(a6)
  a.bcc_s(0x67, "close_ret0");
  a.bcc_s(0x60, "lib_expunge");
  a.label("close_ret0");
  a.w(0x7000);           // moveq   #0,d0
  a.w(0x4E75);           // rts

  // Expunge(a6=libBase) -> d0=0 or SegList
  a.label("lib_expunge");
  a.w2(0x4A6E, 0x0020);  // tst.w   lib_OpenCnt(a6)
  a.bcc_s(0x67, "do_expunge");
  a.w2(0x08EE, 0x0003);
  a.w(0x000E);           // bset    #3,lib_Flags(a6)
  a.w(0x7000);           // moveq   #0,d0
  a.w(0x4E75);           // rts
  a.label("do_expunge");
  a.w2(0x48E7, 0x3022);  // movem.l d2-d3/a2/a6,-(sp)
  a.w(0x244E);           // movea.l a6,a2
  a.w2(0x242A, 0x0026);  // move.l  $26(a2),d2       ; SegList
  a.w2(0x2C6A, 0x0022);  // movea.l $22(a2),a6       ; SysBase
  a.w(0x224A);           // movea.l a2,a1
  a.w2(0x4EAE, 0xFF04);  // jsr     _LVORemove(a6)
  a.w(0x7000);           // moveq   #0,d0
  a.w2(0x302A, 0x0010);  // move.w  lib_NegSize(a2),d0
  a.w(0x224A);           // movea.l a2,a1
  a.w(0x93C0);           // suba.l  d0,a1
  a.w(0x7600);           // moveq   #0,d3
  a.w2(0x362A, 0x0012);  // move.w  lib_PosSize(a2),d3
  a.w(0xD083);           // add.l   d3,d0
  a.w2(0x4EAE, 0xFF2E);  // jsr     _LVOFreeMem(a6)
  a.w(0x2002);           // move.l  d2,d0
  a.w2(0x4CDF, 0x440C);  // movem.l (sp)+,d2-d3/a2/a6
  a.w(0x4E75);           // rts

  a.label("lib_ext");
  a.w(0x7000);           // moveq   #0,d0
  a.w(0x4E75);           // rts

  // LVO -30: Get64MemInfo(a0=uint32_t out[4] {baseHi,baseLo,sizeHi,sizeLo}) -> d0=sizeHi, d1=sizeLo
  a.label("fn_getmem64");
  a.w2(0x4E7C, 0xA000);  // GETMEM64 base -> D0.Q
  a.w2(0x4E7C, 0xA208);  // GETMEM64 size -> D1.Q
  a.w2(0x4E7C, 0xD002);  // UNPACK64 D0.H -> D2.L
  a.w2(0x4E7C, 0xD203);  // UNPACK64 D1.H -> D3.L
  a.w2(0xB0FC, 0x0000);  // cmpa.w  #0,a0
  a.bcc_s(0x67, "getmem_done");
  a.w(0x2082);           // move.l  d2,(a0)          ; baseHi
  a.w2(0x2140, 0x0004);  // move.l  d0,4(a0)         ; baseLo
  a.w2(0x2143, 0x0008);  // move.l  d3,8(a0)         ; sizeHi
  a.w2(0x2141, 0x000C);  // move.l  d1,12(a0)        ; sizeLo
  a.label("getmem_done");
  a.w(0x2003);           // move.l  d3,d0            ; return sizeHi (1 = 4 GB)
  a.w(0x4E75);           // rts

  // LVO -36: Read64Ext(d0=addrHi, d1=addrLo, a0=uint32_t out[2]*) -> d0=valLo, d1=valHi
  a.label("fn_read64");
  a.w2(0x4E7C, 0xC200);  // PACK64  D0.L -> D1.H     ; D1.Q = addr64
  a.w2(0x4E7C, 0x8001);  // LD64.Q  (D1.Q), D0.Q     ; D0.Q = *addr64
  a.w2(0x4E7C, 0xD001);  // UNPACK64 D0.H -> D1.L    ; d1 = valHi, d0 = valLo
  a.w2(0xB0FC, 0x0000);  // cmpa.w  #0,a0
  a.bcc_s(0x67, "read64_done");
  a.w(0x2081);           // move.l  d1,(a0)          ; out[0] = valHi
  a.w2(0x2140, 0x0004);  // move.l  d0,4(a0)         ; out[1] = valLo
  a.label("read64_done");
  a.w(0x4E75);           // rts

  // LVO -42: Write64Ext(d0=addrHi, d1=addrLo, d2=valHi, d3=valLo) -> d0=1
  a.label("fn_write64");
  a.w2(0x4E7C, 0xC200);  // PACK64  D0.L -> D1.H     ; D1.Q = addr64
  a.w2(0x4E7C, 0xC602);  // PACK64  D2.L -> D3.H     ; D3.Q = val64
  a.w2(0x4E7C, 0x9601);  // ST64.Q  D3.Q, (D1.Q)     ; *addr64 = val64
  a.w(0x7001);           // moveq   #1,d0
  a.w(0x4E75);           // rts

  // LVO -48: Copy64Ext(a0=uint32_t ptrs[4]{srcHi,srcLo,dstHi,dstLo}, d0=qwords) -> d0=qwords
  a.label("fn_copy64");
  a.w2(0x48E7, 0x3C00);  // movem.l d2-d5,-(sp)
  a.w(0x2810);           // move.l  (a0),d4          ; srcHi
  a.w2(0x2428, 0x0004);  // move.l  4(a0),d2         ; srcLo
  a.w2(0x2A28, 0x0008);  // move.l  8(a0),d5         ; dstHi
  a.w2(0x2628, 0x000C);  // move.l  12(a0),d3        ; dstLo
  a.w2(0x4E7C, 0xC404);  // PACK64  D4.L -> D2.H     ; D2.Q = src64
  a.w2(0x4E7C, 0xC605);  // PACK64  D5.L -> D3.H     ; D3.Q = dst64
  a.w2(0x4E7C, 0xB002);  // COPY64  (D2.Q)->(D3.Q), D0.L qwords
  a.w2(0x4CDF, 0x003C);  // movem.l (sp)+,d2-d5
  a.w(0x4E75);           // rts

  a.label("libname");
  a.cstr("68060.library");
  a.label("libid");
  a.cstr("68060 46.1 (01.01.2027) GrokToys 68060-64\r\n");

  return a.build();
}

std::vector<uint8_t> build_aaa_screenmodes() {
  HunkAsm a;
  a.emit_wb_prologue("is_cli");

  // Probe AAA MONITORID ($00DFF48A == $0AAA)
  a.w(0x0C79);
  a.w(0x0AAA);
  a.l(0x00DFF48Au);             // cmpi.w  #$0AAA,$00DFF48A
  a.bcc_w(0x6600, "exit");      // bne.w   exit

  // Open graphics.library v39+ (KS 3.1/3.2) to confirm GraphicsBase is up
  a.w(0x43FA);
  a.ref_pc16("gfx_name");       // lea     gfx_name(pc),a1
  a.w(0x7027);                  // moveq   #39,d0
  a.w2(0x4EAE, 0xFDD8);         // jsr     _LVOOpenLibrary(a6)
  a.w(0x4A80);                  // tst.l   d0
  a.bcc_w(0x6700, "exit");      // beq.w   exit
  a.w(0x2640);                  // movea.l d0,a3            ; a3 = GfxBase

  // Register AAA ScreenMode palette seed in Monica CLUT ($DFFC00..$DFFC0C)
  // (classic Workbench 3.1 4-color gray/black/white/blue) without switching
  // away from compat mode (BPLCON remains 0 until user chooses an AAA mode).
  a.w(0x207C);
  a.l(0x00DFFC00u);             // movea.l #$00DFFC00,a0
  a.w(0x20FC);
  a.l(0x00AAAAAAu);             // move.l  #$00AAAAAA,(a0)+ ; CLUT 0: WB gray
  a.w(0x20FC);
  a.l(0x00000000u);             // move.l  #$00000000,(a0)+ ; CLUT 1: black
  a.w(0x20FC);
  a.l(0x00FFFFFFu);             // move.l  #$00FFFFFF,(a0)+ ; CLUT 2: white
  a.w(0x20FC);
  a.l(0x006688BBu);             // move.l  #$006688BB,(a0)+ ; CLUT 3: WB blue

  // Handshake AAA ScreenModes active with Monica/Andrea ($00DFF48C = 'AAA1')
  a.w(0x23FC);
  a.l(0x41414131u);
  a.l(0x00DFF48Cu);             // move.l  #'AAA1',$00DFF48C

  // Close graphics.library
  a.w(0x224B);                  // movea.l a3,a1
  a.w2(0x4EAE, 0xFE62);         // jsr     _LVOCloseLibrary(a6)

  a.emit_wb_epilogue("exit", "nowb");

  a.label("gfx_name");
  a.cstr("graphics.library");
  return a.build();
}

std::vector<uint8_t> build_aaa_mary_audio() {
  HunkAsm a;
  a.emit_wb_prologue("is_cli");

  // Verify Kickstart 3.1/3.2 (ExecBase->lib_Version >= 40)
  a.w2(0x0C6E, 40);
  a.w(0x0014);                  // cmpi.w  #40,lib_Version(a6)
  a.bcc_w(0x6D00, "exit");      // blt.w   exit

  // Verify AAA chipset MONITORID ($00DFF48A == $0AAA)
  a.w(0x0C79);
  a.w(0x0AAA);
  a.l(0x00DFF48Au);             // cmpi.w  #$0AAA,$00DFF48A
  a.bcc_w(0x6600, "exit");      // bne.w   exit

  // Pre-load enhanced LIBS:68060.library if present so 68060-64 AttnFlags & vectors stay resident
  a.w(0x43FA);
  a.ref_pc16("cpu60_name");     // lea     cpu60_name(pc),a1
  a.w(0x7000);                  // moveq   #0,d0
  a.w2(0x4EAE, 0xFDD8);         // jsr     _LVOOpenLibrary(a6)
  a.w(0x4A80);                  // tst.l   d0
  a.bcc_s(0x67, "mary_init");   // beq.s   mary_init
  a.w(0x2240);                  // movea.l d0,a1
  a.w2(0x4EAE, 0xFE62);         // jsr     _LVOCloseLibrary(a6)

  // Initialize Mary 16-bit 8-channel audio registers ($DFF4A0..$DFF4FC)
  // Channels 4 & 5 = Left 16-bit wide (ctl = $0006, disabled until DMA audio plays),
  // Channels 6 & 7 = Right 16-bit wide (ctl = $000A), volume = 64, period = 124 (~28.6 kHz).
  a.label("mary_init");
  a.w(0x207C);
  a.l(0x00DFF4A0u);             // movea.l #$00DFF4A0,a0
  a.w(0x7203);                  // moveq   #3,d1            ; 4 channels (ch 4..7)
  a.label("ch_loop");
  a.w(0x4298);                  // clr.l   (a0)+            ; AUDxLC = 0
  a.w(0x4298);                  // clr.l   (a0)+            ; AUDxLEN = 0
  a.w(0x20FC);
  a.l(124u);                    // move.l  #124,(a0)+       ; AUDxPER = 124
  a.w(0x20FC);
  a.l(64u);                     // move.l  #64,(a0)+        ; AUDxVOL = 64
  a.w(0x4298);                  // clr.l   (a0)+            ; reserved
  a.w(0x7406);                  // moveq   #$06,d2          ; 16-bit wide + Left
  a.w(0x0C01);
  a.w(0x0002);                  // cmpi.b  #2,d1            ; d1 = 3,2 -> left; 1,0 -> right
  a.bcc_s(0x64, "ch_pan_ok");   // bcc.s   ch_pan_ok
  a.w(0x740A);                  // moveq   #$0A,d2          ; 16-bit wide + Right
  a.label("ch_pan_ok");
  a.w(0x20C2);                  // move.l  d2,(a0)+         ; AUDxCTL
  a.w(0x51C9);
  a.ref_pc16("ch_loop");        // dbra    d1,ch_loop

  // Activate Mary enhanced audio mode ($00DFF490 = 'MARY')
  a.w(0x23FC);
  a.l(0x4D415259u);
  a.l(0x00DFF490u);             // move.l  #'MARY',$00DFF490

  a.emit_wb_epilogue("exit", "nowb");

  a.label("cpu60_name");
  a.cstr("68060.library");
  return a.build();
}

namespace {

constexpr uint8_t kAaaModesModule[] = {
#include "aaa_modes_module.inc"
};
constexpr uint32_t kKickBase = 0x00F80000u;
constexpr size_t kKickSize = 512u * 1024u;

uint32_t get_be32(const std::vector<uint8_t>& b, size_t off) {
  return (static_cast<uint32_t>(b[off]) << 24) | (static_cast<uint32_t>(b[off + 1]) << 16) |
         (static_cast<uint32_t>(b[off + 2]) << 8) | b[off + 3];
}

// Walk the image the way exec does: a resident is $4AFC followed by a pointer
// to itself, and the scan then continues at rt_EndSkip.
struct RomResident {
  size_t begin;
  size_t end;
  std::string name;
};
std::vector<RomResident> scan_residents(const std::vector<uint8_t>& kick) {
  std::vector<RomResident> out;
  for (size_t off = 0; off + 26 <= kick.size();) {
    if (kick[off] != 0x4A || kick[off + 1] != 0xFC || get_be32(kick, off + 2) != kKickBase + off) {
      off += 2;
      continue;
    }
    RomResident r{off, off + 26, ""};
    const uint32_t end = get_be32(kick, off + 6);
    if (end > kKickBase + off && end <= kKickBase + kick.size()) r.end = (end - kKickBase + 1u) & ~size_t{1};
    for (size_t p = get_be32(kick, off + 14) - kKickBase; p < kick.size() && kick[p] && r.name.size() < 64; ++p)
      r.name.push_back(static_cast<char>(kick[p]));
    off = r.end;
    out.push_back(std::move(r));
  }
  return out;
}

// The ones-complement sum (carry added back in) of all longwords is $FFFFFFFF.
void fix_kick_checksum(std::vector<uint8_t>& kick) {
  const size_t at = kick.size() - 24;
  patch_be32(kick, at, 0);
  uint32_t sum = 0;
  for (size_t i = 0; i < kick.size(); i += 4) {
    const uint32_t v = get_be32(kick, i);
    sum += v;
    if (sum < v) ++sum;
  }
  patch_be32(kick, at, ~sum);
}

}  // namespace

AaaPatchReport patch_kickstart_for_aaa(std::vector<uint8_t>& kick) {
  AaaPatchReport r;
  if (kick.size() != kKickSize) {
    r.message = "Kickstart is not a 512 KB image; AAA screen modes not added";
    return r;
  }
  const int version = (kick[12] << 8) | kick[13];
  if (kick[0] != 0x11 || kick[1] != 0x14 || version < 39) {
    r.message = "Kickstart is older than 3.0; AAA screen modes not added";
    return r;
  }
  const auto residents = scan_residents(kick);
  for (const auto& res : residents) {
    if (res.name == "aaamodes") {
      r.applied = true;
      r.module_offset = static_cast<uint32_t>(res.begin);
      r.message = "Kickstart already contains the AAA screen modes";
      return r;
    }
  }
  // Use erased ($FF) space that exec scans, i.e. that no other resident skips
  // over, and leave the last 24 bytes (checksum, size, vectors) alone.
  const size_t need = sizeof(kAaaModesModule);
  const size_t limit = kick.size() - 24;
  size_t place = 0;
  for (size_t run = 0, off = 0; off < limit; ++off) {
    if (kick[off] != 0xFF) {
      run = off + 1;
      continue;
    }
    const size_t start = (run + 7) & ~size_t{3};  // keep a gap after the previous module
    if (off + 1 < start + need) continue;
    bool skipped = false;
    for (const auto& res : residents) {
      if (start < res.end && start + need > res.begin) skipped = true;
    }
    if (!skipped) {
      place = start;
      break;
    }
  }
  if (place == 0) {
    r.message = "No free space in this Kickstart; AAA screen modes not added";
    return r;
  }
  std::memcpy(kick.data() + place, kAaaModesModule, need);
  for (size_t field : {2u, 6u, 14u, 18u, 22u}) {  // rt_MatchTag, EndSkip, Name, IdString, Init
    patch_be32(kick, place + field, get_be32(kick, place + field) + kKickBase + static_cast<uint32_t>(place));
  }
  fix_kick_checksum(kick);
  r.applied = true;
  r.module_offset = static_cast<uint32_t>(place);
  r.message = "AAA screen modes added to Kickstart";
  return r;
}

bool write_aaa_os_patches(const std::string& out_dir) {
  namespace fs = std::filesystem;
  const fs::path dir(out_dir);
  bool ok = true;
  ok = write_file(dir / "AAAScreenModes", build_aaa_screenmodes()) && ok;
  ok = write_file(dir / "68060.library", build_68060_library()) && ok;
  ok = write_file(dir / "AAAMaryAudio", build_aaa_mary_audio()) && ok;
  ok = write_file(dir / "AAABoing", aaa_boing_demo()) && ok;
  ok = write_file(dir / "AAABoing.info", aaa_boing_demo_icon()) && ok;
  std::ofstream readme(dir / "README-PATCHES.txt");
  if (readme) {
    readme << "GrokToys Ai-AAA files for Workbench 3.x\n"
           << "=======================================\n"
           << "The emulator adds these to the Workbench hard disk at its first start, when\n"
           << "they are missing. These copies are for disks it cannot set up by itself.\n\n"
           << "- LIBS:68060.library : 68060-64 library with 4 GB Fast RAM and 64-bit vectors\n"
           << "                       (Get64MemInfo/-30, Read64Ext/-36, Write64Ext/-42, Copy64Ext/-48)\n"
           << "- C:AAAScreenModes   : checks for the AAA chipset and loads the Monica CLUT\n"
           << "- C:AAAMaryAudio     : sets up Mary 16-bit 8-channel audio\n"
           << "- AAABoing           : the Boing ball demo for all NYX/AAA display modes\n\n"
           << "The NYX screen modes come from the emulator itself. For the other monitors on\n"
           << "such a disk, copy the drivers from SYS:Storage/Monitors to DEVS:Monitors.\n";
  }
  return ok;
}

}  // namespace a500
