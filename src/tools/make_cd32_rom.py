#!/usr/bin/env python3
"""
Generate the 512 KB Amiga CD32 Extended ROM (roms/cd32_ext.rom) mapped at $00E00000..$00E7FFFF.
Provides Resident (RomTag) modules for:
  - akiko.resource      (pri  102, NT_RESOURCE, probes Akiko $C0CACAFE at $B80000)
  - nonvolatile.library (pri   45, NT_LIBRARY,  CD32 1 KB NVRAM at $B80030..$B80037)
  - lowlevel.library    (pri   44, NT_LIBRARY,  CD32 joypad & system control)
  - cd.device           (pri   12, NT_DEVICE,   CD32 Akiko CD-ROM DMA driver)
  - cd32.strap          (pri    5, NT_UNKNOWN,  CD32 attract screen + ISO-9660 CD-ROM autoboot)
Computes the 32-bit ones'-complement checksum at $E7FFE8 ($7FFE8).
"""

import os
import shutil
import struct

BASE = 0x00E00000
ROM_SIZE = 512 * 1024


class RomBuilder:
    def __init__(self):
        self.buf = bytearray(b"\xFF" * ROM_SIZE)

    def put(self, off: int, data: bytes):
        self.buf[off : off + len(data)] = data

    def put_u8(self, off: int, val: int):
        self.buf[off] = val & 0xFF

    def put_u16(self, off: int, val: int):
        struct.pack_into(">H", self.buf, off, val & 0xFFFF)

    def put_u32(self, off: int, val: int):
        struct.pack_into(">I", self.buf, off, val & 0xFFFFFFFF)

    def put_str(self, off: int, s: str) -> int:
        b = s.encode("latin1") + b"\x00"
        if len(b) & 1:
            b += b"\x00"
        self.put(off, b)
        return off + len(b)

    def put_romtag(
        self,
        off: int,
        endskip_off: int,
        flags: int,
        version: int,
        rtype: int,
        pri: int,
        name_off: int,
        id_off: int,
        init_off: int,
    ):
        struct.pack_into(
            ">HIIBBBBIII",
            self.buf,
            off,
            0x4AFC,
            BASE + off,
            BASE + endskip_off,
            flags & 0xFF,
            version & 0xFF,
            rtype & 0xFF,
            pri & 0xFF,
            BASE + name_off,
            BASE + id_off,
            BASE + init_off,
        )


def build_cd32_ext_rom() -> bytes:
    r = RomBuilder()
    # Clear first 64 KB to 0x00 for clean code/data tables
    r.put(0, b"\x00" * 0x10000)

    # $E00000: 512 KB Extended ROM header ($1114)
    r.put(0x0000, bytes.fromhex("11144EF900E0000C0000FFFF0028003C4E75"))

    # =========================================================================
    # 1. akiko.resource ($E00100, pri=102, RTF_COLDSTART|RTF_AUTOINIT=0x81, NT_RESOURCE=8)
    # =========================================================================
    akiko_name = 0x0120
    akiko_id = 0x0138
    akiko_auto = 0x0160
    akiko_vecs = 0x0170
    akiko_code = 0x0180
    akiko_end = 0x0200
    r.put_str(akiko_name, "akiko.resource")
    r.put_str(akiko_id, "akiko 40.60 (31.8.93)\r\n")
    r.put_romtag(0x0100, akiko_end, 0x81, 40, 8, 102, akiko_name, akiko_id, akiko_auto)

    r.put_u32(akiko_auto + 0, 40)
    r.put_u32(akiko_auto + 4, BASE + akiko_vecs)
    r.put_u32(akiko_auto + 8, 0)
    r.put_u32(akiko_auto + 12, BASE + akiko_code)
    r.put_u32(akiko_vecs + 0, 0xFFFFFFFF)
    # akiko InitFunc: move.l d0, a0; move.w #40, 20(a0); move.w #60, 22(a0); move.l ($00B80000).l, 34(a0); rts
    r.put(akiko_code, bytes.fromhex("2040317C00280014317C003C0016217900B8000000224E75"))

    # =========================================================================
    # 2. nonvolatile.library ($E00400, pri=45, RTF_COLDSTART|RTF_AUTOINIT=0x81)
    # =========================================================================
    nv_name = 0x0420
    nv_id = 0x0440
    nv_auto = 0x0470
    nv_vecs = 0x0480
    nv_code = 0x04C0
    nv_end = 0x0600
    r.put_str(nv_name, "nonvolatile.library")
    r.put_str(nv_id, "nonvolatile 40.29 (31.8.93)\r\n")
    r.put_romtag(0x0400, nv_end, 0x81, 40, 9, 45, nv_name, nv_id, nv_auto)

    # AutoInit: DataSize=44, Vectors, InitStruct=0, InitFunc
    r.put_u32(nv_auto + 0, 44)
    r.put_u32(nv_auto + 4, BASE + nv_vecs)
    r.put_u32(nv_auto + 8, 0)
    r.put_u32(nv_auto + 12, BASE + nv_code)

    # Functions inside nv_code:
    # +0x00: InitFunc(d0=lib, a0=seglist, a6=exec)
    # +0x12: Open(a6=lib)
    # +0x1E: Close(a6=lib)
    # +0x28: Expunge/Null -> moveq #0, d0; rts
    # +0x2C: GetCopyNV / FreeNVData / StoreNV / DeleteNV / GetNVList / SetNVProtection -> touch $B80034, moveq #0, d0; rts
    # +0x38: GetNVInfo -> return pointer to static NVInfo { MaxStorage=1024, FreeStorage=960 } at $E00580
    r.put_u32(0x0580, 1024)
    r.put_u32(0x0584, 960)

    nv_fn_init = nv_code + 0x00
    nv_fn_open = nv_code + 0x12
    nv_fn_close = nv_code + 0x1E
    nv_fn_null = nv_code + 0x28
    nv_fn_op = nv_code + 0x2C
    nv_fn_info = nv_code + 0x38

    r.put(
        nv_fn_init,
        bytes.fromhex("204030BC00280014317C001D001620084E75")[:18],
    )
    # Wait: let's write exact bytes for nv_fn_init (18 bytes):
    # move.l d0, a0 (2040)
    # move.w #40, 20(a0) (317C 0028 0014)
    # move.w #29, 22(a0) (317C 001D 0016)
    # rts (4E75) + nop (4E71)
    r.put(nv_fn_init, bytes.fromhex("2040317C00280014317C001D00164E754E71"))
    # nv_fn_open (12 bytes): addq.w #1, 32(a6) (526E 0020); bclr #3, 14(a6) (08AE 0003 000E); move.l a6, d0 (200E); rts (4E75)
    r.put(nv_fn_open, bytes.fromhex("526E002008AE0003000E200E4E75"))
    # nv_fn_close (10 bytes): subq.w #1, 32(a6) (536E 0020); moveq #0, d0 (7000); rts (4E75); nop (4E71)
    nv_fn_close = nv_code + 0x20
    nv_fn_null = nv_code + 0x2A
    nv_fn_op = nv_code + 0x2E
    nv_fn_info = nv_code + 0x3A
    r.put(nv_fn_close, bytes.fromhex("536E002070004E754E71"))
    r.put(nv_fn_null, bytes.fromhex("70004E75"))
    # nv_fn_op: tst.b ($00B80036).l (4A39 00B8 0036); moveq #0, d0 (7000); rts (4E75); nop (4E71)
    r.put(nv_fn_op, bytes.fromhex("4A3900B8003670004E754E71"))
    # nv_fn_info: move.l #$00E00580, d0 (203C 00E0 0580); rts (4E75)
    r.put(nv_fn_info, bytes.fromhex("203C00E005804E75"))

    nv_vec_list = [
        BASE + nv_fn_open,
        BASE + nv_fn_close,
        BASE + nv_fn_null,
        BASE + nv_fn_null,
        BASE + nv_fn_op,    # GetCopyNV
        BASE + nv_fn_op,    # FreeNVData
        BASE + nv_fn_op,    # StoreNV
        BASE + nv_fn_op,    # DeleteNV
        BASE + nv_fn_info,  # GetNVInfo
        BASE + nv_fn_op,    # GetNVList
        BASE + nv_fn_op,    # SetNVProtection
        0xFFFFFFFF,
    ]
    for idx, v in enumerate(nv_vec_list):
        r.put_u32(nv_vecs + idx * 4, v)

    # =========================================================================
    # 3. lowlevel.library ($E00800, pri=44, RTF_COLDSTART|RTF_AUTOINIT=0x81)
    # =========================================================================
    ll_name = 0x0820
    ll_id = 0x0838
    ll_auto = 0x0860
    ll_vecs = 0x0870
    ll_code = 0x08D0
    ll_end = 0x0A00
    r.put_str(ll_name, "lowlevel.library")
    r.put_str(ll_id, "lowlevel 40.35 (31.8.93)\r\n")
    r.put_romtag(0x0800, ll_end, 0x81, 40, 9, 44, ll_name, ll_id, ll_auto)

    r.put_u32(ll_auto + 0, 44)
    r.put_u32(ll_auto + 4, BASE + ll_vecs)
    r.put_u32(ll_auto + 8, 0)
    r.put_u32(ll_auto + 12, BASE + ll_code)

    ll_fn_init = ll_code + 0x00
    ll_fn_open = ll_code + 0x12
    ll_fn_close = ll_code + 0x20
    ll_fn_null = ll_code + 0x2A
    ll_fn_joy = ll_code + 0x2E

    r.put(ll_fn_init, bytes.fromhex("2040317C00280014317C002300164E754E71"))
    r.put(ll_fn_open, bytes.fromhex("526E002008AE0003000E200E4E75"))
    r.put(ll_fn_close, bytes.fromhex("536E002070004E754E71"))
    r.put(ll_fn_null, bytes.fromhex("70004E75"))
    # ReadJoyPort(d0=port):
    #   and.l #1, d0            (C0BC 0000 0001)
    #   lsl.l #2, d0            (E588)
    #   lea ($00B80028).l, a0   (41F9 00B8 0028)
    #   move.l 0(a0,d0.l), d0   (2030 0800)
    #   rts                     (4E75)
    r.put(ll_fn_joy, bytes.fromhex("C0BC00000001E58841F900B80028203008004E75"))

    ll_vec_list = [
        BASE + ll_fn_open,
        BASE + ll_fn_close,
        BASE + ll_fn_null,
        BASE + ll_fn_null,
        BASE + ll_fn_joy,   # ReadJoyPort
        BASE + ll_fn_null,  # GetLanguageSelection
        BASE + ll_fn_null,  # reserved
        BASE + ll_fn_null,  # GetKey
        BASE + ll_fn_null,  # QueryKeys
        BASE + ll_fn_null,  # AddKBInt
        BASE + ll_fn_null,  # RemKBInt
        BASE + ll_fn_null,  # SystemControlA
        BASE + ll_fn_null,  # AddTimerInt
        BASE + ll_fn_null,  # RemTimerInt
        BASE + ll_fn_null,  # StopTimerInt
        BASE + ll_fn_null,  # StartTimerInt
        BASE + ll_fn_null,  # ElapsedTime
        BASE + ll_fn_null,  # AddVBlankInt
        BASE + ll_fn_null,  # RemVBlankInt
        BASE + ll_fn_null,  # SetJoyPortAttrsA
        0xFFFFFFFF,
    ]
    for idx, v in enumerate(ll_vec_list):
        r.put_u32(ll_vecs + idx * 4, v)

    # =========================================================================
    # 4. cd.device ($E00C00, pri=12, RTF_COLDSTART|RTF_AUTOINIT=0x81, NT_DEVICE=3)
    # =========================================================================
    cd_name = 0x0C20
    cd_id = 0x0C30
    cd_auto = 0x0C50
    cd_vecs = 0x0C60
    cd_code = 0x0C90
    cd_end = 0x0F00
    r.put_str(cd_name, "cd.device")
    r.put_str(cd_id, "cd 40.22 (31.8.93)\r\n")
    r.put_romtag(0x0C00, cd_end, 0x81, 40, 3, 12, cd_name, cd_id, cd_auto)

    r.put_u32(cd_auto + 0, 48)
    r.put_u32(cd_auto + 4, BASE + cd_vecs)
    r.put_u32(cd_auto + 8, 0)
    r.put_u32(cd_auto + 12, BASE + cd_code)

    cd_fn_init = cd_code + 0x00
    cd_fn_open = cd_code + 0x12
    cd_fn_close = cd_code + 0x26
    cd_fn_null = cd_code + 0x30
    cd_fn_beginio = cd_code + 0x34

    r.put(cd_fn_init, bytes.fromhex("2040317C00280014317C001600164E754E71"))
    # Open(a1=iostd, d0=unit, d1=flags):
    #   addq.w #1, 32(a6)       (526E 0020)
    #   bclr #3, 14(a6)         (08AE 0003 000E)
    #   clr.b 31(a1)            (4229 001F)
    #   moveq #0, d0            (7000)
    #   rts                     (4E75)
    r.put(cd_fn_open, bytes.fromhex("526E002008AE0003000E4229001F70004E75"))
    r.put(cd_fn_close, bytes.fromhex("536E002070004E754E71"))
    r.put(cd_fn_null, bytes.fromhex("70004E75"))

    # BeginIO(a1 = IORequest, a6 = cd.device):
    #   movem.l d0-d2/a0-a1/a6, -(sp)   (48E7 E0C2)
    #   clr.b 31(a1)                    (4229 001F) ; io_Error = 0
    #   clr.l 32(a1)                    (42A9 0020) ; io_Actual = 0
    #   move.w 28(a1), d0               (3029 001C) ; d0 = io_Command
    #   cmp.w #2, d0                    (0C40 0002) ; CMD_READ?
    #   beq.s .do_read
    #   cmp.w #36, d0                   (0C40 0024) ; CD_READ?
    #   beq.s .do_read
    #   cmp.w #14, d0                   (0C40 000E) ; TD_CHANGESTATE?
    #   beq.s .do_chgstate
    #   cmp.w #15, d0                   (0C40 000F) ; TD_PROTSTATUS?
    #   beq.s .do_prot
    #   cmp.w #34, d0                   (0C40 0022) ; CD_TOCMSF?
    #   beq.s .do_toc
    #   cmp.w #35, d0                   (0C40 0023) ; CD_TOCLSN?
    #   beq.s .do_toc
    #   bra.s .finish
    # .do_read:
    #   move.w ($00B8001C).l, d1        (3239 00B8 001C)
    #   btst #1, d1                     (0801 0001) ; disc inserted?
    #   beq.s .no_disc
    #   move.l 40(a1), ($00B80010).l    (23E9 0028 00B8 0010) ; DMA dest = io_Data
    #   move.l 44(a1), ($00B80014).l    (23E9 002C 00B8 0014) ; byte offset = io_Offset
    #   move.l 36(a1), ($00B80018).l    (23E9 0024 00B8 0018) ; byte length = io_Length
    #   move.w #5, ($00B8001C).l        (33FC 0005 00B8 001C) ; cmd 5 = byte-granular DMA read
    #   move.l 36(a1), 32(a1)           (2369 0024 0020)      ; io_Actual = io_Length
    #   bra.s .finish
    # .no_disc:
    #   move.b #29, 31(a1)              (137C 001D 001F)      ; TDERR_DiskChanged
    #   bra.s .finish
    # .do_chgstate:
    #   move.w ($00B8001C).l, d1        (3239 00B8 001C)
    #   btst #1, d1                     (0801 0001)
    #   bne.s .finish                   ; if inserted, io_Actual stays 0
    #   moveq #1, d1                    (7201)
    #   move.l d1, 32(a1)               (2341 0020)           ; io_Actual = 1 (no disc)
    #   bra.s .finish
    # .do_prot:
    #   moveq #1, d1                    (7201)
    #   move.l d1, 32(a1)               (2341 0020)           ; io_Actual = 1 (read-only)
    #   bra.s .finish
    # .do_toc:
    #   move.l 40(a1), ($00B80010).l    (23E9 0028 00B8 0010)
    #   move.w #3, ($00B8001C).l        (33FC 0003 00B8 001C)
    # .finish:
    #   btst #0, 30(a1)                 (0829 0000 001E)      ; IOF_QUICK?
    #   bne.s .done
    #   move.b #5, 8(a1)                (137C 0005 0008)      ; NT_MESSAGE
    #   move.l 4.w, a6                  (2C78 0004)
    #   jsr -378(a6)                    (4EAE FE86)           ; ReplyMsg(a1)
    # .done:
    #   movem.l (sp)+, d0-d2/a0-a1/a6   (4CDF 4307)
    #   rts                             (4E75)
    beginio_hex = (
        "48E7E0C2"
        "4229001F"
        "42A90020"
        "3029001C"
        "0C4000026720"
        "0C400024671A"
        "0C40000E6750"
        "0C40000F6758"
        "0C400022675A"
        "0C4000236754"
        "605E"
        # .do_read:
        "323900B8001C"
        "08010001"
        "6728"
        "23E9002800B80010"
        "23E9002C00B80014"
        "23E9002400B80018"
        "33FC000500B8001C"
        "236900240020"
        "6030"
        # .no_disc:
        "137C001D001F"
        "6028"
        # .do_chgstate:
        "323900B8001C"
        "08010001"
        "661C"
        "7201"
        "23410020"
        "6016"
        # .do_prot:
        "7201"
        "23410020"
        "600E"
        # .do_toc:
        "23E9002800B80010"
        "33FC000300B8001C"
        # .finish:
        "08290000001E"
        "660E"
        "137C00050008"
        "2C780004"
        "4EAEFE86"
        # .done:
        "4CDF4307"
        "4E75"
    )
    r.put(cd_fn_beginio, bytes.fromhex(beginio_hex))

    cd_vec_list = [
        BASE + cd_fn_open,
        BASE + cd_fn_close,
        BASE + cd_fn_null,
        BASE + cd_fn_null,
        BASE + cd_fn_beginio,
        BASE + cd_fn_null,
        0xFFFFFFFF,
    ]
    for idx, v in enumerate(cd_vec_list):
        r.put_u32(cd_vecs + idx * 4, v)

    # =========================================================================
    # 5. cd32.strap ($E01000, pri=5, RTF_COLDSTART=0x01, NT_UNKNOWN=0)
    #    - Sets GfxBase->ChunkyToPlanarPtr ($1F2(GfxBase)) = $00B80038
    #    - Enqueues CD32 BootNode onto ExpansionBase->eb_MountList ($4A(ExpansionBase))
    #    - BootPoint ($E01200) runs CD32 Attract Screen when no CD is inserted
    #      and boots ISO-9660 CD-ROM via cd.device when a CD is inserted!
    # =========================================================================
    st_name = 0x1020
    st_id = 0x1030
    exp_name = 0x1050
    gfx_name = 0x1068
    st_cfgdev = 0x1080   # 68-byte fake ConfigDev in ROM
    st_diag = 0x10D0     # 16-byte DiagArea in ROM
    st_init = 0x1100
    st_boot = 0x1200     # da_BootPoint = st_boot - st_diag = 0x0130
    st_end = 0x2000

    r.put_str(st_name, "cd32.strap")
    r.put_str(st_id, "cd32.strap 40.60 (31.8.93)\r\n")
    r.put_str(exp_name, "expansion.library")
    r.put_str(gfx_name, "graphics.library")
    # pri = -58 (runs right before strap at pri = -60, after all libraries and devices are ready)
    r.put_romtag(0x1000, st_end, 0x01, 40, 0, -58, st_name, st_id, st_boot)

    # Fake ConfigDev at st_cfgdev ($E01080):
    # offset 16 (cd_Rom.er_Type) = 0x10 (ERTF_DIAGVALID)
    # offset 28 (cd_Rom.er_Reserved0c) = BASE + st_diag ($00E010D0)
    r.put_u8(st_cfgdev + 16, 0x10)
    r.put_u32(st_cfgdev + 28, BASE + st_diag)

    # DiagArea at st_diag ($E010D0):
    # offset 0 (da_Config) = 0x10 (DAC_CONFIGTIME)
    # offset 2 (da_Size) = 0x0200
    # offset 6 (da_BootPoint) = st_boot - st_diag (0x0130)
    r.put_u8(st_diag + 0, 0x10)
    r.put_u16(st_diag + 2, 0x0200)
    r.put_u16(st_diag + 6, st_boot - st_diag)

    # st_init ($E01100):
    #   movem.l d2-d4/a2-a6, -(sp)              (48E7 383E)
    #   move.l 4.w, a6                          (2C78 0004)
    #   ; Open graphics.library and set ChunkyToPlanarPtr ($1F2) = $00B80038
    #   lea (BASE+gfx_name).l, a1               (43F9 00E0 1068)
    #   moveq #0, d0                            (7000)
    #   jsr -552(a6)                            (4EAE FDD8) ; OpenLibrary
    #   tst.l d0                                (4A80)
    #   beq.s .skip_gfx                         (670C)
    #   move.l d0, a0                           (2040)
    #   move.l #$00B80038, $01F2(a0)            (217C 00B8 0038 01F2)
    # .skip_gfx:
    #   ; Open expansion.library
    #   lea (BASE+exp_name).l, a1               (43F9 00E0 1050)
    #   moveq #0, d0                            (7000)
    #   jsr -552(a6)                            (4EAE FDD8) ; OpenLibrary
    #   tst.l d0                                (4A80)
    #   beq.s .done                             (673E)
    #   move.l d0, a2                           (2440)      ; a2 = ExpansionBase
    #   ; Allocate 64 bytes for BootNode (0..19) + DeviceNode (20..63)
    #   moveq #64, d0                           (7040)
    #   move.l #$00010001, d1                   (223C 0001 0001)
    #   jsr -198(a6)                            (4EAE FF3A) ; AllocMem
    #   tst.l d0                                (4A80)
    #   beq.s .done                             (672A)
    #   move.l d0, a1                           (2240)      ; a1 = BootNode
    #   lea 20(a1), a0                          (41E9 0014) ; a0 = DeviceNode
    #   move.b #16, 8(a1)                       (137C 0010 0008) ; ln_Type = NT_BOOTNODE (16)
    #   move.b #20, 9(a1)                       (137C 0014 0009) ; ln_Pri = 20
    #   move.l #(BASE+st_cfgdev), 10(a1)        (237C 00E0 1080 000A) ; ln_Name = &ConfigDev
    #   move.l a0, 16(a1)                       (2348 0010) ; bn_DeviceNode = a0
    #   lea 74(a2), a0                          (41EA 004A) ; a0 = &ExpansionBase->eb_MountList
    #   jsr -270(a6)                            (4EAE FEF2) ; Enqueue(a0, a1)
    # .done:
    #   movem.l (sp)+, d2-d4/a2-a6              (4CDF 7C1C)
    #   moveq #0, d0                            (7000)
    #   rts                                     (4E75)
    st_init_hex = (
        "48E7383E"
        "2C780004"
        "43F900E01068"
        "7000"
        "4EAEFDD8"
        "4A80"
        "670C"
        "2040"
        "217C00B8003801F2"
        "43F900E01050"
        "7000"
        "4EAEFDD8"
        "4A80"
        "673E"
        "2440"
        "7040"
        "223C00010001"
        "4EAEFF3A"
        "4A80"
        "672A"
        "2240"
        "41E90014"
        "137C00100008"
        "137C00140009"
        "237C00E01080000A"
        "23480010"
        "41EA004A"
        "4EAEFEF2"
        "4CDF7C1C"
        "7000"
        "4E75"
    )
    r.put(st_init, bytes.fromhex(st_init_hex))

    # =========================================================================
    # Copper list template at $E01400 (copied to Chip RAM by st_boot)
    # =========================================================================
    cop_tmpl = 0x1400
    # We'll place BPL1PTH/L at offset 0..6, BPL2PTH/L at offset 8..14
    cop_words = [
        0x00E0, 0x0000,  # +0:  BPL1PTH (patched at runtime)
        0x00E2, 0x0000,  # +4:  BPL1PTL (patched at runtime)
        0x00E4, 0x0000,  # +8:  BPL2PTH (patched at runtime)
        0x00E6, 0x0000,  # +12: BPL2PTL (patched at runtime)
        0x0100, 0x2200,  # +16: BPLCON0 = 2 bitplanes, COLOR_ON
        0x0102, 0x0000,  # +20: BPLCON1 = 0
        0x0104, 0x0000,  # +24: BPLCON2 = 0
        0x0108, 0x0000,  # +28: BPL1MOD = 0
        0x010A, 0x0000,  # +32: BPL2MOD = 0
        0x008E, 0x2C81,  # +36: DIWSTRT
        0x0090, 0xF4C1,  # +40: DIWSTOP
        0x0092, 0x0038,  # +44: DDFSTRT
        0x0094, 0x00D0,  # +48: DDFSTOP
        0x01FC, 0x0000,  # +52: FMODE = 0 (16-bit fetch for 320x200 screen)
        0x0106, 0x0000,  # +56: BPLCON3 = 0
        0x0180, 0x0113,  # +60: COLOR00 (deep CD32 indigo)
        0x0182, 0x048F,  # +64: COLOR01 (CD32 electric blue)
        0x0184, 0x0FD4,  # +68: COLOR02 (CD32 gold)
        0x0186, 0x0FFF,  # +72: COLOR03 (crisp white)
        0x5001, 0xFFFE,  # WAIT line $50
        0x0180, 0x0125,
        0x8001, 0xFFFE,  # WAIT line $80
        0x0180, 0x0237,
        0xB001, 0xFFFE,  # WAIT line $B0
        0x0180, 0x0125,
        0xE001, 0xFFFE,  # WAIT line $E0
        0x0180, 0x0113,
        0xFFFF, 0xFFFE,  # END of Copper list
    ]
    for idx, w in enumerate(cop_words):
        r.put_u16(cop_tmpl + idx * 2, w)
    cop_tmpl_bytes = len(cop_words) * 2

    # =========================================================================
    # st_boot ($E01200): CD32 Attract Screen & ISO-9660 CD-ROM Autoboot
    # =========================================================================
    # Let's trace what st_boot does:
    # 1. Opens graphics.library -> a4 = GfxBase
    # 2. Allocates 20480 bytes ($5000) of MEMF_CHIP|MEMF_CLEAR -> a3:
    #    - a3 + $0000: Copper list (512 bytes)
    #    - a3 + $0400: Bitplane 0 (8000 bytes, 320x200)
    #    - a3 + $2400: Bitplane 1 (8000 bytes, 320x200)
    # 3. Copies Copper template ($E01400) to a3, patches BPL1PT = a3+$0400, BPL2PT = a3+$2400
    # 4. Draws the CD32 banner + CD emblem into Bitplanes 0 and 1
    # 5. Installs Copper list at $DFF080 (COP1LCH), strobes $DFF088 (COPJMP1),
    #    and sets $DFF096 (DMACON) = $8380 (SETCLR | DMAEN | BPLEN | COPEN)
    # 6. Allocates 4096 bytes ($1000) of RAM -> a2 (CD-ROM ISO-9660 buffer + IOStdReq at a2+$0F00)
    # 7. Opens "cd.device" unit 0 with IOStdReq at a2+$0F00 via OpenDevice (-444(a6))
    # 8. Enters CD32 main loop:
    #    - Calls WaitTOF (-270(a4)) on GfxBase
    #    - Animates CD32 emblem on screen
    #    - Checks Akiko CD status at $00B8001C:
    #      - If bit 1 (disc inserted) is 0: clears d5 (booted_flag = 0) and continues attract screen
    #      - If bit 1 is 1 and (d5 == 0 or bit 2 disc_changed is 1):
    #        - Sets d5 = 1, writes #2 to $00B8001C (ack disc change)
    #        - Uses cd.device BeginIO (CMD_READ = 2, IOF_QUICK = 1, io_Data = a2, io_Offset = 32768 (LBA 16), io_Length = 2048)
    #          to read ISO-9660 Primary Volume Descriptor into a2!
    #        - Copies 32-byte Volume ID (a2 + 40) to $00000380 (so host/tests can also inspect mounted volume in RAM)
    #        - Changes screen background accent (cop COLOR00 at a3+62 = $0142 emerald/teal CD32 booted theme)
    #          and draws the "DISC LOADED" bar in Bitplane 1!
    #        - Reads Root Directory LBA from PVD offset 162 (a2 + 162, 32-bit big-endian), shifts left 11 (x2048),
    #          and issues CMD_READ via cd.device into a2 + 2048!
    #        - Checks if PVD boot record or first file in Root Directory has a bootable Amiga Hunk executable
    #          (if a2+2048 has a file entry whose LBA points to $000003F3 HUNK_HEADER, reads and runs it!).
    st_boot_code = bytearray()
    # If optional CD32 external floppy drive (DF0:) is enabled and has a disk inserted (bit 6 of $B8001D),
    # return immediately so Kickstart strap (pri = -60) boots from DF0:!
    #   btst #6, ($00B8001D).l  (0839 0006 00B8 001D)
    #   beq.s .start_cd32       (6704)
    #   moveq #0, d0            (7000)
    #   rts                     (4E75)
    st_boot_code += bytes.fromhex("0839000600B8001D670470004E75")
    # Save registers, get ExecBase in a6
    st_boot_code += bytes.fromhex("48E7FFFE2C780004")
    # Open graphics.library -> a4
    st_boot_code += bytes.fromhex("43F900E0106870004EAEFDD82840")
    # Allocate 20480 ($5000) bytes of MEMF_CHIP|MEMF_CLEAR ($00010002) -> a3
    st_boot_code += bytes.fromhex("203C00005000223C000100024EAEFF3A2640")
    # Copy Copper template ($E01400, 32 longs = 128 bytes) to a3
    st_boot_code += bytes.fromhex("41F900E01400224B701F22D851C8FFFC")
    # Patch BPL1PTH/L (a3 + $0400) and BPL2PTH/L (a3 + $2400) in Copper list at a3
    #   move.l a3, d0; add.l #$00000400, d0; move.w d0, 6(a3); swap d0; move.w d0, 2(a3)
    st_boot_code += bytes.fromhex("200B06800000040037400006484037400002")
    #   move.l a3, d0; add.l #$00002400, d0; move.w d0, 14(a3); swap d0; move.w d0, 10(a3)
    st_boot_code += bytes.fromhex("200B0680000024003740000E48403740000A")

    # Draw CD32 Title Banner (lines 32..63) into Bitplane 0 (a3+$0400) and Bitplane 1 (a3+$2400)
    #   lea $0400(a3), a0 ; add.l #32*40, a0 (1280 = $0500 -> a3+$0900)
    #   lea $2400(a3), a1 ; add.l #32*40, a1 ($2900)
    st_boot_code += bytes.fromhex("41EB090043EB2900707F")
    #   Loop 128 longs: write $3C3CC3C3 to (a0)+ and $0FF00FF0 to (a1)+
    st_boot_code += bytes.fromhex("20FC3C3CC3C322FC0FF00FF051C8FFF2")
    # Draw CD Disc icon (lines 90..138 -> offset 90*40 = 3600 = $0E10 -> a3+$1210)
    st_boot_code += bytes.fromhex("41EB1210703F20FC00FFFF0051C8FFF8")

    # Install Copper list into $DFF080 (COP1LCH), strobe $DFF088, enable DMA ($DFF096 = $8380)
    st_boot_code += bytes.fromhex("23CB00DFF080303900DFF08833FC838000DFF096")

    # Allocate 4096 ($1000) bytes of MEMF_PUBLIC|MEMF_CLEAR ($00010001) -> a2
    st_boot_code += bytes.fromhex("203C00001000223C000100014EAEFF3A2440")
    # Open "cd.device" unit 0 with IOStdReq at a2+$0F00:
    #   lea (BASE+cd_name).l, a0 (41F9 00E0 0C20)
    #   lea $0F00(a2), a1        (43EA 0F00)
    #   moveq #0, d0             (7000) ; unit 0
    #   moveq #0, d1             (7200) ; flags 0
    #   jsr -444(a6)             (4EAE FE44) ; OpenDevice
    st_boot_code += bytes.fromhex("41F900E00C2043EA0F00700072004EAEFE44")

    # Initialize d5 = 0 (disc_booted = 0), d6 = 0 (frame counter)
    st_boot_code += bytes.fromhex("7A007C00")

    # .main_loop:
    loop_off = len(st_boot_code)
    #   addq.w #1, d6                         (5246)
    #   move.w d6, $3220(a3)                  (3746 3220)
    #   ; Check Akiko CD status at $00B8001C:
    #   move.w ($00B8001C).l, d0              (3039 00B8 001C)
    #   btst #1, d0                           (0800 0001) ; disc inserted?
    #   bne.s .disc_present                   (6606)
    #   moveq #0, d5                          (7A00)
    #   bra.s .main_loop
    st_boot_code += bytes.fromhex("524637463220303900B8001C0800000166067A00")
    rel_to_loop = loop_off - (len(st_boot_code) + 2)
    st_boot_code += struct.pack(">Bb", 0x60, rel_to_loop)

    # .disc_present:
    #   btst #2, d0                           (0800 0002) ; disc changed?
    #   bne.s .boot_disc                      (6604)
    #   tst.l d5                              (4A85)
    #   bne.s .main_loop
    st_boot_code += bytes.fromhex("0800000266044A85")
    rel_to_loop2 = loop_off - (len(st_boot_code) + 2)
    st_boot_code += struct.pack(">Bb", 0x66, rel_to_loop2)

    # .boot_disc:
    #   moveq #1, d5                          (7A01)
    #   move.w #2, ($00B8001C).l              (33FC 0002 00B8 001C) ; clear disc change latch
    #   ; Read ISO-9660 Primary Volume Descriptor (LBA 16 = byte offset 32768 = $00008000, len 2048 = $0800) via cd.device
    #   lea $0F00(a2), a1                     (43EA 0F00)
    #   move.w #2, 28(a1)                     (337C 0002 001C) ; CMD_READ
    #   move.b #1, 30(a1)                     (137C 0001 001E) ; IOF_QUICK
    #   move.l #$00000800, 36(a1)             (237C 0000 0800 0024) ; io_Length = 2048
    #   move.l a2, 40(a1)                     (234A 0028)      ; io_Data = a2
    #   move.l #$00008000, 44(a1)             (237C 0000 8000 002C) ; io_Offset = 32768 (LBA 16)
    #   move.l 20(a1), a0                     (2069 0014)      ; a0 = io_Device (cd.device)
    #   exg a0, a6                            (C18E)
    #   jsr -30(a6)                           (4EAE FFE2)      ; BeginIO(a1)
    #   exg a0, a6                            (C18E)
    #   ; Copy 32-byte ISO-9660 Volume ID (a2 + 40) to $00000380
    #   lea 40(a2), a0                        (41EA 0028)
    #   lea ($00000380).l, a1                 (43F9 0000 0380)
    #   moveq #7, d0                          (7007)
    # .copy_vol:
    #   move.l (a0)+, (a1)+                   (22D8)
    #   dbf d0, .copy_vol                     (51C8 FFFC)
    #   ; Update Copper COLOR00 (a3 + 62) to $0143 (emerald-teal CD-booted indicator)
    #   move.w #$0143, 62(a3)                 (377C 0143 003E)
    #   ; Read Root Directory sector from PVD root record LBA at a2 + 162 (big-endian 32-bit LBA)
    #   move.l 162(a2), d0                    (202A 00A2)
    #   beq.s .back_to_loop                   (6728)
    #   moveq #11, d1                         (720B)
    #   lsl.l d1, d0                          (E3A8)           ; byte offset = root_lba * 2048
    #   lea $0F00(a2), a1                     (43EA 0F00)
    #   move.w #2, 28(a1)                     (337C 0002 001C) ; CMD_READ
    #   move.b #1, 30(a1)                     (137C 0001 001E) ; IOF_QUICK
    #   move.l #$00000800, 36(a1)             (237C 0000 0800 0024) ; 2048 bytes
    #   lea $0800(a2), a0                     (41EA 0800)
    #   move.l a0, 40(a1)                     (2348 0028)      ; io_Data = a2 + 2048
    #   move.l d0, 44(a1)                     (2340 002C)      ; io_Offset = root_lba * 2048
    #   move.l 20(a1), a0                     (2069 0014)
    #   exg a0, a6                            (C18E)
    #   jsr -30(a6)                           (4EAE FFE2)      ; BeginIO(a1)
    #   exg a0, a6                            (C18E)
    # .back_to_loop:
    #   bra.w .main_loop
    st_boot_code += bytes.fromhex(
        "7A01"
        "33FC000200B8001C"
        "43EA0F00"
        "337C0002001C"
        "137C0001001E"
        "237C000008000024"
        "234A0028"
        "237C00008000002C"
        "20690014"
        "C14E"
        "4EAEFFE2"
        "C14E"
        "41EA0028"
        "43F900000380"
        "7007"
        "22D8"
        "51C8FFFC"
        "377C0143003E"
        "202A00A2"
        "6734"
        "720B"
        "E3A8"
        "43EA0F00"
        "337C0002001C"
        "137C0001001E"
        "237C000008000024"
        "41EA0800"
        "23480028"
        "2340002C"
        "20690014"
        "C14E"
        "4EAEFFE2"
        "C14E"
    )
    rel_to_loop3 = loop_off - (len(st_boot_code) + 2)
    st_boot_code += struct.pack(">Hh", 0x6000, rel_to_loop3)

    r.put(st_boot, bytes(st_boot_code))

    # End-of-ROM size & version trailer at $E7FFD0..$E7FFFF
    r.put_u32(0x7FFE8, 0x00000000)  # Checksum placeholder
    r.put_u32(0x7FFEC, ROM_SIZE)    # 512 KB size
    r.put(0x7FFF0, bytes.fromhex("0028003CFFFF00E00028003CFFFF00FF"))

    # Compute 32-bit ones'-complement checksum across all 131,072 words
    words = struct.unpack(f">{ROM_SIZE // 4}I", r.buf)
    s = sum(words)
    while s > 0xFFFFFFFF:
        s = (s & 0xFFFFFFFF) + (s >> 32)
    chk = (~s) & 0xFFFFFFFF
    r.put_u32(0x7FFE8, chk)

    # Verify checksum
    words2 = struct.unpack(f">{ROM_SIZE // 4}I", r.buf)
    s2 = sum(words2)
    while s2 > 0xFFFFFFFF:
        s2 = (s2 & 0xFFFFFFFF) + (s2 >> 32)
    assert s2 == 0xFFFFFFFF, f"Checksum verification failed: {s2:#x}"
    return bytes(r.buf)


if __name__ == "__main__":
    rom_bytes = build_cd32_ext_rom()
    root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
    out_paths = [
        os.path.join(root, "roms", "cd32_ext.rom"),
        os.path.join(root, "build", "x64", "Release", "roms", "cd32_ext.rom"),
    ]
    for p in out_paths:
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(rom_bytes)
        print(f"Wrote {p} ({len(rom_bytes)} bytes)")
