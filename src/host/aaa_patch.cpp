#include "a500/aaa_patch.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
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

static constexpr uint8_t kMem64[] = {
#include "lib68060_mem64.inc"
};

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
  a.l(80);                      // lib_PosSize (struct Library=34 + 68060-64 fields)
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
  a.ref_rel16("fn_alloc64", "functable");      // -54  AllocMem64(d0=hi, d1=lo) -> d0/d1
  a.ref_rel16("fn_free64", "functable");       // -60  FreeMem64(d0=hi, d1=lo, d2=size hi, d3=size lo)
  a.ref_rel16("fn_avail64", "functable");      // -66  AvailMem64(a0=largest2u32*) -> d0/d1
  a.w(0xFFFF);

  // InitFunc(d0=libBase, a0=segList, a6=SysBase) -> d0=libBase
  a.label("lib_init");
  a.w2(0x48E7, 0x3C34);  // movem.l d2-d5/a2-a3/a5,-(sp)
  a.w(0x2440);           // movea.l d0,a2            ; a2 = libBase
  a.w2(0x254E, 0x0022);  // move.l  a6,$22(a2)       ; SysBase
  a.w2(0x2548, 0x0026);  // move.l  a0,$26(a2)       ; SegList
  // Is this a 68060-64? GETMEM64 is an illegal instruction elsewhere: catch that for this task.
  a.w2(0x266E, 0x0114);  // movea.l ThisTask(a6),a3
  a.w2(0x282B, 0x0032);  // move.l  tc_TrapCode(a3),d4
  a.w(0x41FA);
  a.ref_pc16("no64_trap");  // lea  no64_trap(pc),a0
  a.w2(0x2748, 0x0032);  // move.l  a0,tc_TrapCode(a3)
  a.w2(0x4E7C, 0xA010);  // GETMEM64 #2,D0          ; the part above 4 GB that is not
  a.w2(0x4E7C, 0xA218);  // GETMEM64 #3,D1          ; also Zorro III RAM of the system
  a.w2(0x4E7C, 0xD002);  // UNPACK64 D0.H,D2
  a.w2(0x4E7C, 0xD203);  // UNPACK64 D1.H,D3
  a.w2(0x2542, 0x002A);  // move.l  d2,$2A(a2)       ; Fast64BaseHi
  a.w2(0x2540, 0x002E);  // move.l  d0,$2E(a2)       ; Fast64BaseLo
  a.w2(0x2543, 0x0032);  // move.l  d3,$32(a2)       ; Fast64SizeHi
  a.w2(0x2541, 0x0036);  // move.l  d1,$36(a2)       ; Fast64SizeLo
  a.w2(0x257C, 0x3036);
  a.w2(0x3034, 0x003A);  // move.l  #'0604',$3A(a2)  ; 68060-64 signature, zero without one
  // Only now it is known to be a 68060. On an older CPU these flags would crash exec.
  a.w2(0x006E, 0x00FF);
  a.w(0x0128);           // ori.w   #$00FF,$0128(a6)   ; AttnFlags: 68060 and its FPU
  a.w(0x2A4E);           // movea.l a6,a5
  a.w(0x2C4A);           // movea.l a2,a6
  a.w(0x6100);
  a.ref_pc16("mem64");   // bsr.w   mem64            ; makes the list of free memory
  a.w(0x2C4D);           // movea.l a5,a6
  a.label("no64");
  a.w2(0x2744, 0x0032);  // move.l  d4,tc_TrapCode(a3)
  a.w(0x200A);           // move.l  a2,d0
  a.w2(0x4CDF, 0x2C3C);  // movem.l (sp)+,d2-d5/a2-a3/a5
  a.w(0x4E75);           // rts

  a.label("no64_trap");  // the vector number is on top of the exception frame
  a.w(0x588F);           // addq.l  #4,sp
  a.w(0x2F7C);
  a.ref_reloc32("no64");
  a.w(0x0002);           // move.l  #no64,2(sp)
  a.w(0x4E73);           // rte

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
  a.bcc_s(0x66, "expunge_later");
  a.w2(0x202E, 0x0032);  // move.l  $32(a6),d0       ; and not while memory is in use
  a.w2(0xB0AE, 0x0048);  // cmp.l   $48(a6),d0
  a.bcc_s(0x66, "expunge_later");
  a.w2(0x202E, 0x0036);  // move.l  $36(a6),d0
  a.w2(0xB0AE, 0x004C);  // cmp.l   $4C(a6),d0
  a.bcc_s(0x67, "do_expunge");
  a.label("expunge_later");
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

  // The functions return 0 without a 68060-64, and for addresses above 4 GB without memory.

  // LVO -30: Get64MemInfo(a0=uint32_t out[4] {baseHi,baseLo,sizeHi,sizeLo}) -> d0=sizeHi, d1=sizeLo
  a.label("fn_getmem64");
  a.w2(0xB0FC, 0x0000);  // cmpa.w  #0,a0
  a.bcc_s(0x67, "getmem_done");
  a.w2(0x20EE, 0x002A);  // move.l  $2A(a6),(a0)+    ; baseHi
  a.w2(0x20EE, 0x002E);  // move.l  $2E(a6),(a0)+    ; baseLo
  a.w2(0x20EE, 0x0032);  // move.l  $32(a6),(a0)+    ; sizeHi
  a.w2(0x20AE, 0x0036);  // move.l  $36(a6),(a0)     ; sizeLo
  a.label("getmem_done");
  a.w2(0x202E, 0x0032);  // move.l  $32(a6),d0
  a.w2(0x222E, 0x0036);  // move.l  $36(a6),d1
  a.w(0x4E75);           // rts

  // LVO -36: Read64Ext(d0=addrHi, d1=addrLo, a0=uint32_t out[2]*) -> d0=valLo, d1=valHi
  a.label("fn_read64");
  a.w2(0x4AAE, 0x003A);  // tst.l   $3A(a6)
  a.bcc_s(0x67, "read64_none");
  a.w2(0x4E7C, 0xC200);  // PACK64  D0.L,D1.H        ; D1.Q = addr64
  a.w(0x4A80);           // tst.l   d0
  a.bcc_s(0x67, "read64_ok");
  a.w2(0x4E7C, 0x7151);  // PROBE64 (D1.Q),D0
  a.w2(0x4E7C, 0x6088);  // SUBQ.Q  #8,D0
  a.bcc_s(0x6B, "read64_none");
  a.label("read64_ok");
  a.w2(0x4E7C, 0x8001);  // LD64.Q  (D1.Q),D0        ; D0.Q = *addr64
  a.w2(0x4E7C, 0xD001);  // UNPACK64 D0.H,D1         ; d1 = valHi, d0 = valLo
  a.label("read64_store");
  a.w2(0xB0FC, 0x0000);  // cmpa.w  #0,a0
  a.bcc_s(0x67, "read64_done");
  a.w(0x2081);           // move.l  d1,(a0)          ; out[0] = valHi
  a.w2(0x2140, 0x0004);  // move.l  d0,4(a0)         ; out[1] = valLo
  a.label("read64_done");
  a.w(0x4E75);           // rts
  a.label("read64_none");
  a.w(0x7000);           // moveq   #0,d0
  a.w(0x7200);           // moveq   #0,d1
  a.bcc_s(0x60, "read64_store");

  // LVO -42: Write64Ext(d0=addrHi, d1=addrLo, d2=valHi, d3=valLo) -> d0=1
  a.label("fn_write64");
  a.w2(0x4AAE, 0x003A);  // tst.l   $3A(a6)
  a.bcc_s(0x67, "ext64_fail");
  a.w2(0x4E7C, 0xC200);  // PACK64  D0.L,D1.H        ; D1.Q = addr64
  a.w(0x4A80);           // tst.l   d0
  a.bcc_s(0x67, "write64_ok");
  a.w2(0x4E7C, 0x7151);  // PROBE64 (D1.Q),D0
  a.w2(0x4E7C, 0x6088);  // SUBQ.Q  #8,D0
  a.bcc_s(0x6B, "ext64_fail");
  a.label("write64_ok");
  a.w2(0x4E7C, 0xC602);  // PACK64  D2.L,D3.H        ; D3.Q = val64
  a.w2(0x4E7C, 0x9601);  // ST64.Q  D3,(D1.Q)        ; *addr64 = val64
  a.w(0x7001);           // moveq   #1,d0
  a.w(0x4E75);           // rts
  a.label("ext64_fail");
  a.w(0x7000);           // moveq   #0,d0
  a.w(0x4E75);           // rts

  // LVO -48: Copy64Ext(a0=uint32_t ptrs[4]{srcHi,srcLo,dstHi,dstLo}, d0=qwords) -> d0=qwords
  a.label("fn_copy64");
  a.w2(0x4AAE, 0x003A);  // tst.l   $3A(a6)
  a.bcc_s(0x67, "ext64_fail");
  a.w2(0x48E7, 0x3C00);  // movem.l d2-d5,-(sp)
  a.w(0x2810);           // move.l  (a0),d4          ; srcHi
  a.w2(0x2428, 0x0004);  // move.l  4(a0),d2         ; srcLo
  a.w2(0x2A28, 0x0008);  // move.l  8(a0),d5         ; dstHi
  a.w2(0x2628, 0x000C);  // move.l  12(a0),d3        ; dstLo
  a.w2(0x4E7C, 0xC404);  // PACK64  D4.L,D2.H        ; D2.Q = src64
  a.w2(0x4E7C, 0xC605);  // PACK64  D5.L,D3.H        ; D3.Q = dst64
  a.w(0x4A84);           // tst.l   d4
  a.bcc_s(0x67, "copy64_src");
  a.w2(0x4E7C, 0x7352);  // PROBE64 (D2.Q),D1
  a.w2(0x4E7C, 0x1283);  // LSR.Q   #3,D1            ; quadwords from there on
  a.w(0xB280);           // cmp.l   d0,d1
  a.bcc_s(0x65, "copy64_none");
  a.label("copy64_src");
  a.w(0x4A85);           // tst.l   d5
  a.bcc_s(0x67, "copy64_dst");
  a.w2(0x4E7C, 0x7353);  // PROBE64 (D3.Q),D1
  a.w2(0x4E7C, 0x1283);  // LSR.Q   #3,D1
  a.w(0xB280);           // cmp.l   d0,d1
  a.bcc_s(0x65, "copy64_none");
  a.label("copy64_dst");
  a.w2(0x4E7C, 0xB002);  // COPY64  (D2.Q),(D3.Q),D0
  a.label("copy64_done");
  a.w2(0x4CDF, 0x003C);  // movem.l (sp)+,d2-d5
  a.w(0x4E75);           // rts
  a.label("copy64_none");
  a.w(0x7000);           // moveq   #0,d0
  a.bcc_s(0x60, "copy64_done");

  // guest/lib68060/mem64.S: set up, and LVO -54, -60, -66
  a.label("mem64");
  const uint32_t mem64 = static_cast<uint32_t>(a.code.size());
  a.code.insert(a.code.end(), std::begin(kMem64), std::end(kMem64));
  a.labels["fn_alloc64"] = mem64 + 4;
  a.labels["fn_free64"] = mem64 + 8;
  a.labels["fn_avail64"] = mem64 + 12;

  a.label("libname");
  a.cstr("68060.library");
  a.label("libid");
  a.cstr("68060 46.4 (01.01.2027) GrokToys 68060-64\r\n");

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

bool has_resident(const std::vector<RomResident>& all, std::string_view name) {
  return std::any_of(all.begin(), all.end(), [&](const RomResident& r) { return r.name == name; });
}

bool is_kickstart_3(const std::vector<uint8_t>& kick) {
  return kick.size() == 512 * 1024 && ((kick[12] << 8) | kick[13]) >= 39 && ((kick[12] << 8) | kick[13]) <= 40;
}

// guest/aaamodes/romtag.S: the residents, and the vectors for the filesystem.
constexpr size_t kModuleResidents[] = {0, 28, 56};
constexpr uint32_t kModuleVectors = 84;

// Kickstart 3.1's filesystem computes the byte offset on the disk in two places, with 32 bits:
//   move.w 158(a5),d1 / lsl.l d1,d0 / add.l 160(a5),d0 / move.l d0,44(a1)
// The first is for synchronous transfers, sets io_Command after it, and ends in
//   jsr DoIO(a6) / move.l (sp)+,d0
// The second is for SendIO, with io_Command already set. All three call the module instead.
// The steps that take the number of a bitmap block as a signed 16-bit number call it too.
bool patch_filesystem(std::vector<uint8_t>& kick, uint32_t module) {
  static constexpr uint8_t kOffset[] = {0x32, 0x2D, 0x00, 0x9E, 0xE3, 0xA8, 0xD0, 0xAD, 0x00, 0xA0, 0x23, 0x40, 0x00, 0x2C};
  static constexpr uint8_t kDoIo[] = {0x4E, 0xAE, 0xFE, 0x38, 0x20, 0x1F};
  std::vector<size_t> at;
  for (size_t i = 0; i + sizeof kOffset <= kick.size(); i += 2) {
    if (std::equal(std::begin(kOffset), std::end(kOffset), kick.begin() + static_cast<std::ptrdiff_t>(i))) at.push_back(i);
  }
  // In the ROM the transfer itself comes 50 bytes before the first place.
  if (at.size() != 2 || at[0] < 50 || !std::equal(std::begin(kDoIo), std::end(kDoIo), kick.begin() + static_cast<std::ptrdiff_t>(at[0] - 50))) {
    return false;
  }
  struct Step {
    std::vector<uint8_t> code;
    size_t places;
    uint32_t vector;
  };
  static const Step kBitmapSteps[] = {
      // divu.w 184(a5),d0 / lsl.w #2,d0 / movea.l 172(a5),a2 / adda.w d0,a2
      {{0x80, 0xED, 0x00, 0xB8, 0xE5, 0x48, 0x24, 0x6D, 0x00, 0xAC, 0xD4, 0xC0}, 2, 3},
      // move.w 186(a5),d0 / ext.l d0 / lsl.l #2,d0
      {{0x30, 0x2D, 0x00, 0xBA, 0x48, 0xC0, 0xE5, 0x88}, 2, 4},
      // move.w d0,186(a5) / ext.l d0 / lsl.l #2,d0
      {{0x3B, 0x40, 0x00, 0xBA, 0x48, 0xC0, 0xE5, 0x88}, 1, 5},
      // move.w 184(a5),d0 / ext.l d0
      {{0x30, 0x2D, 0x00, 0xB8, 0x48, 0xC0}, 2, 6},
  };
  std::vector<size_t> bitmap_at[std::size(kBitmapSteps)];
  for (size_t s = 0; s < std::size(kBitmapSteps); ++s) {
    const auto& code = kBitmapSteps[s].code;
    for (size_t i = 0; i + code.size() <= kick.size(); i += 2) {
      if (std::equal(code.begin(), code.end(), kick.begin() + static_cast<std::ptrdiff_t>(i))) bitmap_at[s].push_back(i);
    }
    if (bitmap_at[s].size() != kBitmapSteps[s].places) return false;
  }
  const auto call = [&](size_t where, size_t length, uint32_t vector) {
    kick[where] = 0x4E;
    kick[where + 1] = 0xB9;  // jsr
    patch_be32(kick, where + 2, module + kModuleVectors + 4 * vector);
    for (size_t i = where + 6; i < where + length; i += 2) {
      kick[i] = 0x4E;
      kick[i + 1] = 0x71;  // nop
    }
  };
  call(at[0], sizeof kOffset, 0);
  call(at[1], sizeof kOffset, 1);
  call(at[0] - 50, sizeof kDoIo, 2);
  for (size_t s = 0; s < std::size(kBitmapSteps); ++s) {
    for (const size_t where : bitmap_at[s]) call(where, kBitmapSteps[s].code.size(), kBitmapSteps[s].vector);
  }
  return true;
}

// Workbench 3.1 works out the title of a disk window ("50% full, 1,024M free, 1,024M in use") in
// bytes, with 32 bits. The module does it instead. The calls of its
// multiply and divide routines are not compared, because their distances differ from ROM to ROM.
bool patch_volume_title(std::vector<uint8_t>& kick, uint32_t module) {
  constexpr uint16_t kAny = 0xFFFF;
  static constexpr uint16_t kCode[] = {
      0x202B, 0x000C, 0x222B, 0x0014, 0x4EBA, kAny,    // blocks * bytes in a block
      0x2F40, 0x0020, 0x202B, 0x0014, 0x222B, 0x0010, 0x4EBA, kAny,  // used blocks * bytes in a block
      0x2E00, 0x202F, 0x0020, 0x9087, 0x784B, 0x7A4B,  // the rest is free; 'K'
      0xE088, 0xE488, 0x2C00, 0x0C86, 0x0000, 0x270F, 0x6306, 0x7A4D, 0xE08E, 0xE48E,
      0xE08F, 0xE48F, 0x0C87, 0x0000, 0x270F, 0x6306, 0x784D, 0xE08F, 0xE48F,
      0x202B, 0x000C, 0x2200, 0xE289, 0x202B, 0x0010, 0x2F41, 0x0020, 0x7264, 0x4EBA, kAny,
      0x222F, 0x0020, 0xD081, 0x222B, 0x000C, 0x4EBA, kAny};  // percent, rounded
  constexpr size_t kBytes = sizeof(kCode);
  size_t place = 0;
  for (size_t at = 0; at + kBytes <= kick.size(); at += 2) {
    size_t i = 0;
    while (i < std::size(kCode) && (kCode[i] == kAny || ((kick[at + 2 * i] << 8) | kick[at + 2 * i + 1]) == kCode[i])) ++i;
    if (i < std::size(kCode)) continue;
    if (place != 0) return false;
    place = at;
  }
  if (place == 0) return false;
  kick[place] = 0x4E;
  kick[place + 1] = 0xB9;  // jsr
  patch_be32(kick, place + 2, module + kModuleVectors + 4 * 7);
  kick[place + 6] = 0x60;  // bra.s to the code after it
  kick[place + 7] = static_cast<uint8_t>(kBytes - 8);
  return true;
}

// mathieeesingbas.library 40.4 in the A4000's Kickstart: in the table of the routines for a CPU without
// a 68881, which a 68040 and 68060 use as well, the entries of IEEESPMul and IEEESPDiv do not lead
// to these routines but into the table, so that a program that multiplies crashes. Both
// routines are there.
bool patch_ieee_math(std::vector<uint8_t>& kick) {
  static constexpr uint8_t kTable[] = {0xFF, 0xFF, 0xFF, 0xE8, 0xFF, 0xF6, 0xFF, 0xE4, 0xFF, 0xC4, 0x0B, 0x1C, 0x0A, 0x76,
                                       0xFF, 0x18, 0xFF, 0x50, 0xFF, 0x00, 0xFF, 0x08, 0x07, 0x88, 0x07, 0x84, 0x00, 0x1A, 0x00, 0x1C};
  static constexpr uint8_t kStart[] = {0x20, 0x46, 0x22, 0x47, 0x2F, 0x02, 0x61};  // movea.l d6,a0 / movea.l d7,a1 / move.l d2,-(sp) / bsr
  constexpr size_t kMul = 0x636, kDiv = 0x6A0;
  const auto at = std::search(kick.begin(), kick.end(), std::begin(kTable), std::end(kTable));
  if (kick.end() - at < static_cast<std::ptrdiff_t>(kDiv + sizeof kStart)) return false;
  for (const size_t routine : {kMul, kDiv}) {
    if (!std::equal(std::begin(kStart), std::end(kStart), at + static_cast<std::ptrdiff_t>(routine))) return false;
  }
  const size_t table = static_cast<size_t>(at - kick.begin());
  patch_be16(kick, table + 26, kMul);
  patch_be16(kick, table + 28, kDiv);
  return true;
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
  const uint32_t module = kKickBase + static_cast<uint32_t>(place);
  for (const size_t resident : kModuleResidents) {
    for (size_t field : {2u, 6u, 14u, 18u, 22u}) {  // rt_MatchTag, EndSkip, Name, IdString, Init
      const size_t at = place + resident + field;
      patch_be32(kick, at, get_be32(kick, at) + module);
    }
  }
  r.large_disks = patch_filesystem(kick, module);
  patch_volume_title(kick, module);
  r.ieee_math = patch_ieee_math(kick);
  fix_kick_checksum(kick);
  r.applied = true;
  r.large_memory = true;
  r.module_offset = static_cast<uint32_t>(place);
  r.message = r.large_disks ? "AAA screen modes, all memory and 64-bit disk access added to Kickstart"
                            : "AAA screen modes and all memory added to Kickstart";
  return r;
}

bool kickstart_lacks_workbench(const std::vector<uint8_t>& kick) {
  return is_kickstart_3(kick) && !has_resident(scan_residents(kick), "workbench.library");
}

bool kickstart_has_workbench_for_a4000(const std::vector<uint8_t>& kick) {
  if (!is_kickstart_3(kick) || kick[13] != 40) return false;
  const auto all = scan_residents(kick);
  return has_resident(all, "workbench.library") && has_resident(all, "A4000 bonus");
}

std::string find_kickstart_with_workbench(const std::vector<std::string>& folders) {
  namespace fs = std::filesystem;
  for (const auto& folder : folders) {
    std::vector<fs::path> files;
    std::error_code ec;
    for (fs::directory_iterator it(fs::path(std::u8string(folder.begin(), folder.end())), ec), end; !ec && it != end; it.increment(ec)) {
      std::error_code size_ec;
      if (it->file_size(size_ec) == 512 * 1024 && !size_ec) files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    for (const auto& file : files) {
      std::vector<uint8_t> kick(512 * 1024);
      std::ifstream in(file, std::ios::binary);
      if (!in.read(reinterpret_cast<char*>(kick.data()), static_cast<std::streamsize>(kick.size()))) continue;
      if (!kickstart_has_workbench_for_a4000(kick)) continue;
      const auto name = file.u8string();
      return {name.begin(), name.end()};
    }
  }
  return {};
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
           << "- LIBS:68060.library : gives programs the memory above 4 GB of the 68060-64: Get64MemInfo/-30,\n"
           << "                       Read64Ext/-36, Write64Ext/-42, Copy64Ext/-48, AllocMem64/-54, FreeMem64/-60,\n"
           << "                       AvailMem64/-66. See docs/M68060-64.md\n"
           << "- C:AAAScreenModes   : checks for the AAA chipset and loads the Monica CLUT\n"
           << "- C:AAAMaryAudio     : sets up Mary 16-bit 8-channel audio\n"
           << "- AAABoing           : the Boing ball demo for all NYX/AAA display modes\n\n"
           << "The NYX screen modes come from the emulator itself. For the other monitors on\n"
           << "such a disk, copy the drivers from SYS:Storage/Monitors to DEVS:Monitors.\n";
  }
  return ok;
}

}  // namespace a500
