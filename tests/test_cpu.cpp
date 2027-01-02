#include "a500/m68k.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

int g_failed = 0;

void expect(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL %s\n", msg);
    ++g_failed;
  }
}

class Ram : public a500::Bus {
 public:
  std::vector<uint8_t> mem = std::vector<uint8_t>(1 << 20, 0);
  int ipl_pin = 0;
  bool is_030 = false;
  CpuModel model = CpuModel::M68EC030;
  bool has_fpu = false;
  int fpu_ovr = 0;  // 0=default, 1=M68881, 2=M68882, 3=Internal68040, 4=Internal68060, 5=Internal68080
  int mmu_ovr = 0;  // 0=default, 1=M68451, 2=M68851, 3=M68461
  uint32_t last_bus_addr = 0;
  uint8_t read8(uint32_t addr) override {
    last_bus_addr = addr;
    return mem[addr & 0xfffff];
  }
  void write8(uint32_t addr, uint8_t v) override {
    last_bus_addr = addr;
    mem[addr & 0xfffff] = v;
  }
  int interrupt_level() const override { return ipl_pin; }
  CpuModel cpu_model() const override { return is_030 ? model : CpuModel::M68000; }
  bool fpu_present() const override { return has_fpu; }
  FpuModel fpu_model() const override {
    if (fpu_ovr == 1) return FpuModel::M68881;
    if (fpu_ovr == 2) return FpuModel::M68882;
    if (fpu_ovr == 3) return FpuModel::Internal68040;
    if (fpu_ovr == 4) return FpuModel::Internal68060;
    if (fpu_ovr == 5) return FpuModel::Internal68080;
    return a500::Bus::fpu_model();
  }
  MmuModel mmu_model() const override {
    if (mmu_ovr == 1) return MmuModel::M68451;
    if (mmu_ovr == 2) return MmuModel::M68851;
    if (mmu_ovr == 3) return MmuModel::M68461;
    return a500::Bus::mmu_model();
  }
  void w16(uint32_t a, uint16_t v) {
    mem[a] = static_cast<uint8_t>(v >> 8);
    mem[a + 1] = static_cast<uint8_t>(v);
  }
  void w32(uint32_t a, uint32_t v) {
    w16(a, static_cast<uint16_t>(v >> 16));
    w16(a + 2, static_cast<uint16_t>(v));
  }
  uint16_t r16(uint32_t a) const {
    return static_cast<uint16_t>((mem[a] << 8) | mem[a + 1]);
  }
  uint32_t r32(uint32_t a) const {
    return (static_cast<uint32_t>(r16(a)) << 16) | r16(a + 2);
  }
};

void plant(a500::M68k& cpu, Ram& ram, uint32_t pc, std::initializer_list<uint16_t> words) {
  uint32_t a = pc;
  for (uint16_t w : words) {
    ram.w16(a, w);
    a += 2;
  }
  ram.w16(a, 0x4E71);  // NOP
  cpu.sr = 0x2700;
  cpu.ssp = 0x8000;
  cpu.a[7] = 0x8000;
  cpu.pc = pc;
  cpu.stopped = false;
  cpu.halted = false;
}

}  // namespace

int main() {
  Ram ram;
  a500::M68k cpu(ram);

  // MOVEQ
  plant(cpu, ram, 0x400, {0x7001});  // MOVEQ #1, D0
  cpu.step();
  expect(cpu.d[0] == 1, "moveq 1");
  expect((cpu.sr & 0xF) == 0, "moveq flags clear");

  plant(cpu, ram, 0x400, {0x70FF});  // MOVEQ #-1, D0
  cpu.step();
  expect(cpu.d[0] == 0xFFFFFFFF, "moveq -1");
  expect(cpu.sr & 8, "moveq N");

  // ADD.L D0, D1
  cpu.d[0] = 5;
  cpu.d[1] = 7;
  plant(cpu, ram, 0x400, {0xD280});  // ADD.L D0, D1
  cpu.d[0] = 5;
  cpu.d[1] = 7;
  cpu.step();
  expect(cpu.d[1] == 12, "add.l d0,d1");

  // ADD.L sets C and X
  cpu.d[0] = 0xFFFFFFFF;
  cpu.d[1] = 1;
  plant(cpu, ram, 0x400, {0xD280});
  cpu.d[0] = 0xFFFFFFFF;
  cpu.d[1] = 1;
  cpu.step();
  expect(cpu.d[1] == 0, "add wrap");
  expect(cpu.sr & 1, "add carry");
  expect(cpu.sr & 0x10, "add extend");
  expect(cpu.sr & 4, "add zero");

  // SUB.W
  cpu.d[0] = 0x00000010;
  plant(cpu, ram, 0x400, {0x9040});  // SUB.W D0, D0? 1001 000 001 000 000 = SUB.W D0,D0
  // opmode 001 = word EA to Dn. 0x9040 = 1001 000 001 000 000 yes SUB.W D0,D0
  cpu.d[0] = 0x10;
  cpu.step();
  expect((cpu.d[0] & 0xFFFF) == 0, "sub.w d0,d0");
  expect(cpu.sr & 4, "sub zero");

  // ANDI.B #0x0F, D0
  cpu.d[0] = 0xFF;
  plant(cpu, ram, 0x400, {0x0200, 0x000F});
  cpu.d[0] = 0xFF;
  cpu.step();
  expect((cpu.d[0] & 0xFF) == 0x0F, "andi.b");

  // ADDI.L #1, (4,A0)
  cpu.a[0] = 0x1000;
  ram.w32(0x1004, 41);
  plant(cpu, ram, 0x400, {0x06A8, 0x0000, 0x0001, 0x0004});
  cpu.a[0] = 0x1000;
  cpu.step();
  expect(ram.r16(0x1004) == 0 && ram.r16(0x1006) == 42, "addi.l d16");

  // BRA.S
  plant(cpu, ram, 0x400, {0x6002, 0x4E71, 0x7003});
  cpu.step();
  expect(cpu.pc == 0x404, "bra.s landed");
  cpu.step();
  expect(cpu.d[0] == 3, "bra target moveq");

  // BSR / RTS
  plant(cpu, ram, 0x400, {0x6102, 0x4E71, 0x7007, 0x4E75});
  cpu.a[7] = 0x2000;
  cpu.ssp = 0x2000;
  cpu.step();  // bsr
  expect(cpu.pc == 0x404, "bsr target");
  cpu.step();  // moveq
  cpu.step();  // rts
  expect(cpu.pc == 0x402, "rts back");
  expect(cpu.d[0] == 7, "bsr side effect");

  // JSR / RTS absolute
  plant(cpu, ram, 0x400, {0x4EB9, 0x0000, 0x0500, 0x7001});
  ram.w16(0x500, 0x4E75);
  cpu.a[7] = 0x2000;
  cpu.step();
  expect(cpu.pc == 0x500, "jsr abs");
  cpu.step();
  expect(cpu.pc == 0x406, "rts from jsr");

  // DBF
  cpu.d[0] = 2;
  plant(cpu, ram, 0x400, {0x51C8, 0xFFFE});  // DBF D0, *-2 (back to the opcode)
  cpu.d[0] = 2;
  cpu.step();
  expect((cpu.d[0] & 0xFFFF) == 1, "dbf dec");
  expect(cpu.pc == 0x400, "dbf branch");
  cpu.step();
  expect((cpu.d[0] & 0xFFFF) == 0, "dbf dec2");
  cpu.step();
  expect((cpu.d[0] & 0xFFFF) == 0xFFFF, "dbf to -1");
  expect(cpu.pc == 0x404, "dbf fallthrough");

  // LSL.W #1, D0
  cpu.d[0] = 0x8001;
  plant(cpu, ram, 0x400, {0xE348});  // LSL.W #1, D0
  cpu.d[0] = 0x8001;
  cpu.step();
  expect((cpu.d[0] & 0xFFFF) == 0x0002, "lsl.w");
  expect(cpu.sr & 1, "lsl carry from bit15");

  // ASL.B #1 overflow
  cpu.d[0] = 0x40;
  plant(cpu, ram, 0x400, {0xE300});  // ASL.B #1,D0 type 00: 1110 001 1 00 0 00 000 = 0xE300
  cpu.d[0] = 0x40;
  cpu.step();
  expect((cpu.d[0] & 0xFF) == 0x80, "asl.b");
  expect(cpu.sr & 2, "asl overflow");
  expect(cpu.sr & 8, "asl negative");

  // MULU
  cpu.d[0] = 0x0006;
  plant(cpu, ram, 0x400, {0xC0FC, 0x0007});  // MULU #7, D0
  cpu.d[0] = 6;
  cpu.step();
  expect(cpu.d[0] == 42, "mulu");

  // MULS negative
  cpu.d[0] = 0xFFFE;  // -2
  plant(cpu, ram, 0x400, {0xC1FC, 0x0003});  // MULS #3, D0
  cpu.d[0] = 0xFFFE;
  cpu.step();
  expect(cpu.d[0] == static_cast<uint32_t>(-6), "muls");

  // DIVU
  cpu.d[0] = 100;
  plant(cpu, ram, 0x400, {0x80FC, 0x0007});  // DIVU #7, D0
  cpu.d[0] = 100;
  cpu.step();
  expect((cpu.d[0] & 0xFFFF) == 14, "divu quot");
  expect((cpu.d[0] >> 16) == 2, "divu rem");

  // DIVU by zero
  ram.w32(0, 0x9000);          // ssp
  ram.w32(4, 0x100);           // pc reset unused
  ram.w32(5 * 4, 0x3000);      // div0 vector
  cpu.d[0] = 5;
  cpu.a[7] = 0x8000;
  cpu.ssp = 0x8000;
  cpu.sr = 0x2700;
  plant(cpu, ram, 0x400, {0x80FC, 0x0000, 0x7001});
  cpu.d[0] = 5;
  cpu.a[7] = 0x8000;
  cpu.sr = 0x2000;
  cpu.step();
  expect(cpu.pc == 0x3000, "div0 vector");
  expect(cpu.d[0] == 5, "div0 dest unchanged");
  // frame: SR, PC of next insn (after immediate), vector offset
  uint16_t fsr = ram.r16(cpu.a[7]);
  expect((fsr & 0x2000) != 0, "div0 stacked S");

  // Privilege: MOVE to SR in user mode
  ram.w32(8 * 4, 0x3100);
  plant(cpu, ram, 0x400, {0x46FC, 0x2700});
  cpu.sr = 0x0000;
  cpu.a[7] = 0x7000;
  cpu.usp = 0x7000;
  cpu.ssp = 0x8000;
  cpu.step();
  expect(cpu.pc == 0x3100, "privilege vector");
  expect(cpu.sr & 0x2000, "now supervisor");
  expect(cpu.a[7] == 0x8000 - 6, "68000 frame is SR+PC");
  uint32_t priv_pc = (static_cast<uint32_t>(ram.r16(0x8000 - 4)) << 16) | ram.r16(0x8000 - 2);
  expect(priv_pc == 0x400, "privilege stacks the faulting instruction");

  // Illegal
  ram.w32(4 * 4, 0x3200);
  plant(cpu, ram, 0x400, {0x4AFC});
  cpu.sr = 0x2000;
  cpu.a[7] = 0x8000;
  cpu.ssp = 0x8000;
  cpu.step();
  expect(cpu.pc == 0x3200, "illegal vector");
  uint32_t stacked_pc = (static_cast<uint32_t>(ram.r16(0x8000 - 4)) << 16) | ram.r16(0x8000 - 2);
  expect(stacked_pc == 0x402, "illegal stacked pc is the next instruction");

  // MOVE.L (A0)+, D0 and postinc
  ram.w32(0x1100, 0x11223344);
  cpu.a[0] = 0x1100;
  plant(cpu, ram, 0x400, {0x2018});  // MOVE.L (A0)+, D0
  cpu.a[0] = 0x1100;
  cpu.step();
  expect(cpu.d[0] == 0x11223344, "move postinc data");
  expect(cpu.a[0] == 0x1104, "postinc");

  // LEA
  cpu.a[0] = 0x2000;
  plant(cpu, ram, 0x400, {0x41E8, 0x0010});  // LEA (16,A0), A0
  cpu.a[0] = 0x2000;
  cpu.step();
  expect(cpu.a[0] == 0x2010, "lea d16");

  // MOVEM.L D0-D1/A0, -(A7) and back
  cpu.d[0] = 0x11111111;
  cpu.d[1] = 0x22222222;
  cpu.a[0] = 0x33333333;
  cpu.a[7] = 0x9000;
  cpu.ssp = 0x9000;
  cpu.sr = 0x2000;
  // MOVEM.L D0-D1/A0, -(A7): reg-to-mem, long, predec
  // mask: bit0 = A7 ... for predec bit0 is A7, bit15 is D0.
  // We want D0, D1, A0.
  // predec order stored: bit0 A7 ... bit7 A0 ... bit14 D1, bit15 D0
  // A0 is bit 7, D1 is bit 14, D0 is bit 15.
  // mask = (1<<15)|(1<<14)|(1<<7) = 0xC080
  plant(cpu, ram, 0x400, {0x48E7, 0xC080});
  cpu.d[0] = 0x11111111;
  cpu.d[1] = 0x22222222;
  cpu.a[0] = 0x33333333;
  cpu.a[7] = 0x9000;
  cpu.sr = 0x2000;
  cpu.step();
  expect(cpu.a[7] == 0x9000 - 12, "movem predec sp");
  expect(ram.r16(0x9000 - 12) == 0x1111, "movem d0 hi");

  // BTST
  cpu.d[0] = 0x8;
  plant(cpu, ram, 0x400, {0x0800, 0x0003});  // BTST #3, D0
  cpu.d[0] = 0x8;
  cpu.step();
  expect((cpu.sr & 4) == 0, "btst set means Z clear");
  plant(cpu, ram, 0x400, {0x0800, 0x0002});
  cpu.d[0] = 0x8;
  cpu.step();
  expect(cpu.sr & 4, "btst clear means Z set");

  // BCC not taken
  cpu.sr = 0x2000;  // Z clear
  plant(cpu, ram, 0x400, {0x6702, 0x7001, 0x7002});  // BEQ.S +2
  cpu.sr = 0x2000;
  cpu.step();
  expect(cpu.pc == 0x402, "beq not taken");

  cpu.sr = 0x2004;
  plant(cpu, ram, 0x400, {0x6702, 0x7001, 0x7002});
  cpu.sr = 0x2004;
  cpu.step();
  expect(cpu.pc == 0x404, "beq taken");

  // ADDX sticky Z
  cpu.d[0] = 0;
  cpu.d[1] = 0;
  cpu.sr = 0x2010;  // X set, Z set
  plant(cpu, ram, 0x400, {0xD300});  // ADDX.B D0, D1? 
  // ADDX.B Dy, Dx: 1101 rx 1 00 00 0 ry
  // D1 = rx? 1101 001 100 000 000 = 0xD100 is ADDX.B D0, D1
  // I encoded 0xD300 = 1101 011 ... that's D3. Let me use 0xD100.
  plant(cpu, ram, 0x400, {0xD300});  // ADDX.B D0, D1
  cpu.d[0] = 0;
  cpu.d[1] = 0;
  cpu.sr = 0x2014;  // X and Z
  cpu.step();
  expect((cpu.d[1] & 0xFF) == 1, "addx with X");
  expect((cpu.sr & 4) == 0, "addx clears Z when result nonzero");

  plant(cpu, ram, 0x400, {0xD300});
  cpu.d[0] = 0;
  cpu.d[1] = 0;
  cpu.sr = 0x2004;  // Z set, X clear
  cpu.step();
  expect((cpu.d[1] & 0xFF) == 0, "addx zero");
  expect(cpu.sr & 4, "addx sticky Z stays");

  // --- Exact Motorola M68000UM Section 8 instruction cycle timings ---
  auto measure_cycles = [&](std::initializer_list<uint16_t> words) -> uint64_t {
    plant(cpu, ram, 0x400, words);
    uint64_t c0 = cpu.cycles;
    cpu.step();
    return cpu.cycles - c0;
  };
  expect(measure_cycles({0x4E71}) == 4, "timing NOP == 4");
  expect(measure_cycles({0x702A}) == 4, "timing MOVEQ == 4");
  expect(measure_cycles({0x3200}) == 4, "timing MOVE.W D0,D1 == 4");
  expect(measure_cycles({0x2200}) == 4, "timing MOVE.L D0,D1 == 4");
  cpu.a[0] = 0x1200;
  cpu.a[1] = 0x1300;
  expect(measure_cycles({0x22D8}) == 20, "timing MOVE.L (A0)+,(A1)+ == 20");
  cpu.a[0] = 0x1210;
  expect(measure_cycles({0x3020}) == 10, "timing MOVE.W -(A0),D0 == 10");
  cpu.a[0] = 0x1210;
  expect(measure_cycles({0x3100}) == 8, "timing MOVE.W D0,-(A0) == 8");
  expect(measure_cycles({0xD240}) == 4, "timing ADD.W D0,D1 == 4");
  expect(measure_cycles({0xD280}) == 8, "timing ADD.L D0,D1 == 8");
  expect(measure_cycles({0xE948}) == 14, "timing LSL.W #4,D0 == 14 (6+2*4)");
  expect(measure_cycles({0x6004}) == 10, "timing BRA.S == 10");
  plant(cpu, ram, 0x400, {0x6704});
  cpu.sr = 0x2000;  // Z=0 -> BEQ.S not taken
  {
    uint64_t c0 = cpu.cycles;
    cpu.step();
    expect(cpu.cycles - c0 == 8, "timing BEQ.S not taken == 8");
  }
  cpu.d[0] = 0x0006;
  expect(measure_cycles({0xC0FC, 0x0007}) == 48, "timing MULU #7,D0 == 48 (38+4+2*3)");

  // --- Complete 68000 instructions: MOVEP.L, ABCD, SBCD, CMPM ---
  cpu.a[0] = 0x1400;
  cpu.d[0] = 0xDEADBEEFu;
  plant(cpu, ram, 0x400, {0x01C8, 0x0002});  // MOVEP.L D0, (2,A0)
  cpu.a[0] = 0x1400;
  cpu.d[0] = 0xDEADBEEFu;
  cpu.step();
  expect(ram.read8(0x1402) == 0xDE && ram.read8(0x1404) == 0xAD &&
             ram.read8(0x1406) == 0xBE && ram.read8(0x1408) == 0xEF,
         "MOVEP.L reg-to-mem");
  cpu.d[1] = 0;
  plant(cpu, ram, 0x400, {0x0348, 0x0002});  // MOVEP.L (2,A0), D1
  cpu.a[0] = 0x1400;
  cpu.step();
  expect(cpu.d[1] == 0xDEADBEEFu, "MOVEP.L mem-to-reg");

  plant(cpu, ram, 0x400, {0xC300});  // ABCD D0, D1
  cpu.d[0] = 0x29;
  cpu.d[1] = 0x71;
  cpu.sr = 0x2004;
  cpu.step();
  expect((cpu.d[1] & 0xFF) == 0x00 && (cpu.sr & 1) != 0 && (cpu.sr & 4) != 0, "ABCD 29+71=00 carry+stickyZ");

  // --- 68EC030 Full Opcode & Addressing Mode Suite ---
  ram.is_030 = true;

  // 1) Misaligned 32-bit data read/write at odd address $1501 (legal on 68020/68EC030!)
  plant(cpu, ram, 0x400, {0x23C0, 0x0000, 0x1501, 0x2239, 0x0000, 0x1501});
  cpu.d[0] = 0xCAFEBABEu;
  cpu.d[1] = 0;
  cpu.step();  // MOVE.L D0, ($1501).L
  cpu.step();  // MOVE.L ($1501).L, D1
  expect(!cpu.halted && cpu.d[1] == 0xCAFEBABEu, "68EC030 misaligned odd data access");

  // 2) Scaled index (d8, A0, D0.L*4) and Full Extension Word memory indirect ([bd,A0,D0.L*4],od)
  ram.w32(0x2000 + 3 * 4 + 8, 0x12345678u);
  plant(cpu, ram, 0x400, {0x2230, 0x0C08});  // MOVE.L (8,A0,D0.L*4), D1
  cpu.a[0] = 0x2000;
  cpu.d[0] = 3;
  cpu.d[1] = 0;
  cpu.step();
  expect(cpu.d[1] == 0x12345678u, "68EC030 scaled index D0.L*4");

  // Full extension word: ([0x10, A0, D0.L*4], 0x04) -> ptr at 0x2000+0x10+0x0C = 0x201C -> 0x3000 + 4 = 0x3004
  ram.w32(0x201C, 0x3000);
  ram.w32(0x3004, 0x87654321u);
  // ext = D0(0000) L(1) scale*4(10) full(1) BS=0 IS=0 BD=word(10) 0 IIS=pre+word_od(010) = 0x0D22
  plant(cpu, ram, 0x400, {0x2230, 0x0D22, 0x0010, 0x0004});
  cpu.a[0] = 0x2000;
  cpu.d[0] = 3;
  cpu.d[1] = 0;
  cpu.step();
  expect(cpu.d[1] == 0x87654321u, "68EC030 full extension word pre-indexed memory indirect");

  // Full extension word post-indexed: ([0x10, A0], D0.L*4, 0x04) -> ptr at 0x2010 -> 0x3100 + 12 + 4 = 0x3110
  ram.w32(0x2010, 0x3100);
  ram.w32(0x3110, 0xA5A55A5Au);
  // IIS=post+word_od(110) = 0x0D26
  plant(cpu, ram, 0x400, {0x2230, 0x0D26, 0x0010, 0x0004});
  cpu.a[0] = 0x2000;
  cpu.d[0] = 3;
  cpu.d[1] = 0;
  cpu.step();
  expect(cpu.d[1] == 0xA5A55A5Au, "68EC030 full extension word post-indexed memory indirect");

  // 3) EXTB.L, 64-bit MULU.L / DIVUL.L, Bitfields (BFEXTU, BFEXTS, BFINS, BFFFO)
  plant(cpu, ram, 0x400, {0x49C0});  // EXTB.L D0
  cpu.d[0] = 0x1234FF80u;
  cpu.step();
  expect(cpu.d[0] == 0xFFFFFF80u, "68EC030 EXTB.L");

  // MULU.L D0, D1:D2 (0x4C00, ext = Dl=2(010) signed=0 size64=1(0x0400) Dh=1 = 0x2401)
  plant(cpu, ram, 0x400, {0x4C00, 0x2401});
  cpu.d[0] = 0x80000000u;
  cpu.d[2] = 0x00000004u;
  cpu.d[1] = 0;
  cpu.step();
  expect(cpu.d[1] == 2u && cpu.d[2] == 0u, "68EC030 64-bit MULU.L Dh:Dl");

  // DIVU.L D0, D1:D2 (64/32 -> Dr=1, Dq=2: 0x4C40, ext = 0x2401)
  plant(cpu, ram, 0x400, {0x4C40, 0x2401});
  cpu.d[1] = 2u;
  cpu.d[2] = 5u;  // dividend = (2 << 32) | 5 = 8589934597
  cpu.d[0] = 0x80000000u;  // divisor = 2147483648 -> q = 4, r = 5
  cpu.step();
  expect(cpu.d[2] == 4u && cpu.d[1] == 5u, "68EC030 64/32-bit DIVU.L Dr:Dq");

  // BFEXTS D0{8:12}, D1 -> op = 0xEBC0, ext = Dn=1(001) Do=0 off=8(001000) Dw=0 width=12(01100) = 0x120C
  plant(cpu, ram, 0x400, {0xEBC0, 0x120C});
  cpu.d[0] = 0x00FF0000u;  // bits 31..24 = 0x00, bits 23..12 = 0xFF0 (-16)
  cpu.d[1] = 0;
  cpu.step();
  expect(cpu.d[1] == 0xFFFFFFF0u, "68EC030 BFEXTS");

  // BFINS D1, (A0){4:12} -> op = 0xEFD0, ext = Dn=1 off=4 width=12 = 0x110C
  ram.w32(0x2200, 0x00000000u);
  plant(cpu, ram, 0x400, {0xEFD0, 0x110C});
  cpu.a[0] = 0x2200;
  cpu.d[1] = 0x0ABCu;
  cpu.step();
  expect(ram.r16(0x2200) == 0x0ABCu, "68EC030 BFINS memory bitfield");

  // BFFFO D0{0:32}, D1 -> op = 0xEDC0, ext = Dn=1 off=0 width=0(32) = 0x1000
  plant(cpu, ram, 0x400, {0xEDC0, 0x1000});
  cpu.d[0] = 0x00100000u;  // leading one at bit offset 11 from MSB
  cpu.step();
  expect(cpu.d[1] == 11u, "68EC030 BFFFO");

  // CAS.L D0, D1, (A0) -> op = 0x0ED0, ext = Du=1(001 << 6 = 0x0040) Dc=0 = 0x0040
  ram.w32(0x2300, 0x11112222u);
  plant(cpu, ram, 0x400, {0x0ED0, 0x0040});
  cpu.a[0] = 0x2300;
  cpu.d[0] = 0x11112222u;
  cpu.d[1] = 0x99998888u;
  cpu.step();
  expect(ram.r16(0x2300) == 0x9999 && ram.r16(0x2302) == 0x8888, "68EC030 CAS.L compare-and-swap");

  // MOVEC D0, VBR -> TRAP #0 uses relocated VBR + 8-byte Format $0 frame -> RTE returns cleanly!
  ram.w32(0x4000 + 32 * 4, 0x0550);
  ram.w16(0x0550, 0x7055);  // MOVEQ #$55, D0
  ram.w16(0x0552, 0x4E73);  // RTE
  plant(cpu, ram, 0x400, {0x4E7B, 0x0801, 0x4E40, 0x7209});  // MOVEC D0,VBR ; TRAP #0 ; MOVEQ #9,D1
  cpu.d[0] = 0x4000;
  cpu.d[1] = 0;
  cpu.a[7] = 0x8000;
  cpu.ssp = 0x8000;
  cpu.step();  // MOVEC D0, VBR
  expect(cpu.vbr == 0x4000, "68EC030 MOVEC sets VBR");
  cpu.step();  // TRAP #0
  expect(cpu.pc == 0x0550 && cpu.a[7] == 0x8000 - 8, "68EC030 VBR trap + 4-word Format $0 stack frame");
  cpu.step();  // MOVEQ #$55, D0
  cpu.step();  // RTE
  cpu.step();  // MOVEQ #9, D1
  expect(cpu.d[0] == 0x55 && cpu.d[1] == 9, "68EC030 RTE from Format $0 frame");

  // 4) 68882 FPU arithmetic: FMOVE.L #9, FP0 ; FSQRT.X FP0, FP1 ; FMOVE.L FP1, D0
  ram.has_fpu = true;
  // FMOVE.L #9, FP0: op=0xF23C (mode 7 reg 4), cmd=010(opclass 2) 000(.L) 000(FP0) 0000000 = 0x4000, imm32=9
  // FSQRT.X FP0, FP1: op=0xF200, cmd=000(opclass 0) 000(FP0) 001(FP1) 0000100(FSQRT) = 0x0084
  // FMOVE.L FP1, D0:  op=0xF200 (mode 0 reg 0), cmd=011(opclass 3) 000(.L) 001(FP1) 0000000 = 0x6080
  plant(cpu, ram, 0x400, {0xF23C, 0x4000, 0x0000, 0x0009, 0xF200, 0x0084, 0xF200, 0x6080});
  cpu.d[0] = 0;
  cpu.step();
  cpu.step();
  cpu.step();
  expect(cpu.d[0] == 3u, "68882 FPU FMOVE.L + FSQRT + FMOVE.L");

  // 5) 68882 Exec context switch roundtrip: FSAVE -(A5) ; FMOVEM.X FP0-FP7,-(A5) ; FMOVEM.L FPCR/FPSR/FPIAR,-(A5)
  //    followed by FMOVEM.L (A5)+,FPCR/FPSR/FPIAR ; FMOVEM.X (A5)+,FP0-FP7 ; FRESTORE (A5)+
  plant(cpu, ram, 0x400, {
      0xF325,               // FSAVE -(A5)
      0xF225, 0xE0FF,       // FMOVEM.X FP0-FP7, -(A5)
      0xF225, 0xBC00,       // FMOVEM.L FPCR/FPSR/FPIAR, -(A5)
      0xF21D, 0x9C00,       // FMOVEM.L (A5)+, FPCR/FPSR/FPIAR
      0xF21D, 0xD0FF,       // FMOVEM.X (A5)+, FP0-FP7
      0xF35D                // FRESTORE (A5)+
  });
  cpu.a[5] = 0x6000;
  cpu.a[7] = 0x8000;
  cpu.ssp = 0x8000;
  cpu.fpcr = 0x00000010u;
  cpu.step();  // FSAVE -(A5) -> 60 bytes
  cpu.step();  // FMOVEM.X -> 96 bytes
  cpu.step();  // FMOVEM.L -> 12 bytes
  expect(cpu.a[5] == 0x6000u - 60u - 96u - 12u && cpu.a[7] == 0x8000u,
         "68882 FSAVE/FMOVEM -(A5) decrements A5 without touching A7");
  cpu.fpcr = 0;
  cpu.fp[1] = 0.0;
  cpu.step();  // FMOVEM.L (A5)+
  cpu.step();  // FMOVEM.X (A5)+
  cpu.step();  // FRESTORE (A5)+
  expect(cpu.a[5] == 0x6000u && cpu.a[7] == 0x8000u && cpu.fpcr == 0x10u && cpu.fp[1] == 3.0,
         "68882 FMOVEM/FRESTORE (A5)+ restores FP state and A5 cleanly");

  // 68882 extended ops: FGETEXP, FGETMAN, FMOD quotient in FPSR, and .P packed BCD
  cpu.fp[0] = 12.0;  // 1.5 * 2^3 -> exp=3, man=1.5
  plant(cpu, ram, 0x400, {
    0xF200, 0x009E,  // FGETEXP FP0, FP1 (opclass 0, src=0, dst=1, op=0x1E)
    0xF200, 0x011F,  // FGETMAN FP0, FP2 (opclass 0, src=0, dst=2, op=0x1F)
  });
  cpu.step();
  cpu.step();
  expect(cpu.fp[1] == 3.0 && cpu.fp[2] == 1.5, "68882 FGETEXP / FGETMAN");

  // FMOVEM of some of the registers, as compilers save them: FP2-FP4 to -(A5) and back; FP2 is at the lowest address
  plant(cpu, ram, 0x400, {0xF225, 0xE01C, 0xF21D, 0xD038});
  cpu.a[5] = 0x6000;
  for (int i = 0; i < 8; ++i) cpu.fp[i] = i + 1.5;
  cpu.step();
  expect(cpu.a[5] == 0x6000u - 36u, "FMOVEM FP2-FP4,-(A5) writes three registers");
  expect(ram.r16(0x6000 - 36) == 0x4000 && ram.r16(0x6000 - 32) == 0xE000, "FMOVEM to -(An) puts FP2 first");
  for (int i = 2; i < 5; ++i) cpu.fp[i] = -1.0;
  cpu.step();
  for (int i = 0; i < 8; ++i) expect(cpu.fp[i] == i + 1.5, "FMOVEM FP2-FP4 keeps every register");

  // FSop and FDop of the 68040 and 68060, FP0 op FP1 -> FP1
  {
    struct { int op; double a, b, want; } const t[] = {
        {0x40, 2.5, 9, 2.5}, {0x44, 2.5, 9, 2.5}, {0x41, 16, 9, 4}, {0x45, 16, 9, 4}, {0x58, -2, 9, 2}, {0x5C, -2, 9, 2},
        {0x5A, 2, 9, -2}, {0x5E, 2, 9, -2}, {0x60, 4, 10, 2.5}, {0x64, 4, 10, 2.5}, {0x62, 4, 10, 14}, {0x66, 4, 10, 14},
        {0x63, 4, 10, 40}, {0x67, 4, 10, 40}, {0x68, 4, 10, 6}, {0x6C, 4, 10, 6},
        {0x60, 3, 1, static_cast<double>(1.0f / 3.0f)}, {0x64, 3, 1, 1.0 / 3.0}};
    for (const auto& x : t) {
      cpu.fp[0] = x.a;
      cpu.fp[1] = x.b;
      plant(cpu, ram, 0x400, {0xF200, static_cast<uint16_t>(0x0080 | x.op)});
      cpu.step();
      char name[40];
      std::snprintf(name, sizeof name, "FPU operation $%02X", x.op);
      expect(cpu.fp[1] == x.want, name);
    }
  }

  cpu.fp[0] = 7.0;
  cpu.fp[1] = 22.0;
  plant(cpu, ram, 0x400, {0xF200, 0x00A1});  // FMOD FP0, FP1 (22 mod 7 = 1, quot = 3)
  cpu.step();
  expect(cpu.fp[1] == 1.0 && ((cpu.fpsr >> 16) & 0xFFu) == 3u, "68882 FMOD quotient in FPSR");

  cpu.fp[0] = -123.45;
  cpu.fp[1] = 0.0;
  cpu.a[0] = 0x7000;
  plant(cpu, ram, 0x400, {
    0xF210, 0x6C00,  // FMOVE.P FP0, (A0) (opclass 3, fmt=3, src=0)
    0xF210, 0x4C80,  // FMOVE.P (A0), FP1 (opclass 2, fmt=3, dst=1)
  });
  cpu.step();
  cpu.step();
  expect(cpu.fp[1] < -123.449 && cpu.fp[1] > -123.451, "68882 FMOVE.P packed BCD roundtrip");

  // 68020 specifics: CACR only retains I-cache bits (0x0003) and cp_id==0 traps Line-F
  ram.model = a500::Bus::CpuModel::M68020;
  ram.w32(cpu.vbr + 11 * 4, 0x0700);
  ram.w16(0x0700, 0x4E73);  // RTE
  plant(cpu, ram, 0x400, {
    0x4E7B, 0x0002,  // MOVEC D0, CACR
    0xF000, 0x2400,  // PFLUSHA (illegal on 68020)
  });
  cpu.d[0] = 0xFFFFFFFFu;
  cpu.step();
  expect(cpu.cacr == 0x0003u, "68020 CACR masks D-cache bits");
  cpu.step();
  expect(cpu.pc == 0x0700, "68020 traps cp_id==0 PMMU op to Line-F");

  // 68030 PMMU: PMOVE CRP/TC, PFLUSHA, paged translation, and write-protect fault
  ram.model = a500::Bus::CpuModel::M68030;
  cpu.vbr = 0;
  // Set up 2-level short table for 20-bit VA (IS=12, TIA=4, TIB=4, PS=12 -> 4KB pages):
  // L1 table at 0x010000 (16 entries), L2 table at 0x011000 (16 entries).
  // Map VA 0x00050000 (L1 idx 5, L2 idx 0) -> PA 0x00060000 (RW)
  // Map VA 0x00051000 (L1 idx 5, L2 idx 1) -> PA 0x00061000 (WP=1, bit 2)
  // Map VA 0x00000000 (L1 idx 0, L2 idx 0..15) -> identity RW so code/stack/vectors stay mapped
  ram.w32(0x010000 + 0 * 4, 0x00012002u);  // L1[0] -> L2_id at 0x012000 (DT=2 short table)
  for (uint32_t i = 0; i < 16; ++i) ram.w32(0x012000 + i * 4, (i << 12) | 1u);  // identity pages 0x00000..0x0F000
  ram.w32(0x010000 + 5 * 4, 0x00011002u);  // L1[5] -> L2 at 0x011000
  ram.w32(0x011000 + 0 * 4, 0x00060001u);  // PA 0x060000 RW (DT=1)
  ram.w32(0x011000 + 1 * 4, 0x00061005u);  // PA 0x061000 WP (DT=1 | WP=4)
  ram.w32(0x008000, 0x80000002u);  // CRP hi: DT=2 (short table)
  ram.w32(0x008004, 0x00010000u);  // CRP lo: L1 table at 0x010000
  ram.w32(0x008008, 0x80CC4400u);  // TC: E=1, PS=12 (4KB), IS=12, TIA=4, TIB=4
  ram.w32(0x060000, 0xCAFE1234u);
  ram.w32(0x000008, 0x00000800u);  // Bus Error vector 2 -> 0x0800
  ram.w16(0x000800, 0x7242);       // MOVEQ #$42, D1
  ram.w16(0x000802, 0x4E71);       // NOP
  plant(cpu, ram, 0x400, {
    0xF039, 0x4C00, 0x0000, 0x8000,  // PMOVE ($8000).L, CRP
    0xF039, 0x4000, 0x0000, 0x8008,  // PMOVE ($8008).L, TC
    0xF000, 0x2400,                  // PFLUSHA
    0x2039, 0x0005, 0x0000,          // MOVE.L ($00050000).L, D0
    0x23C0, 0x0005, 0x1000,          // MOVE.L D0, ($00051000).L -> WP Bus Error!
  });
  cpu.a[7] = 0x8000;
  cpu.ssp = 0x8000;
  cpu.d[0] = 0;
  cpu.d[1] = 0;
  cpu.step();  // PMOVE CRP
  cpu.step();  // PMOVE TC
  cpu.step();  // PFLUSHA
  cpu.step();  // MOVE.L ($50000), D0
  expect(cpu.d[0] == 0xCAFE1234u, "68030 MMU translates VA 0x50000 -> PA 0x60000");
  cpu.step();  // MOVE.L D0, ($51000) -> Bus Error vector 2
  expect(cpu.pc == 0x0800u, "68030 MMU write-protect fault vectors to Bus Error");
  cpu.step();  // MOVEQ #$42, D1
  expect(cpu.d[1] == 0x42u, "68030 Bus Error handler executes");
  cpu.configure_mmu(0, 0, 0);  // Disable 68030 MMU for subsequent tests

  // =========================================================================
  // Full Motorola 680x0 & Apollo 68080 (Viper), FPU, and MMU Family Coverage
  // =========================================================================

  // 1) MC68EC000 & MC68010: VBR, SFC/DFC, MOVES, RTD, MOVE from CCR, privileged MOVE from SR
  ram.model = a500::Bus::CpuModel::M68EC000;
  cpu.vbr = 0;
  ram.w32(4 * 4, 0x0900);  // Illegal Instruction vector 4 -> 0x0900
  plant(cpu, ram, 0x400, {0x4E7B, 0x0801});  // MOVEC D0, VBR (illegal on 68EC000)
  cpu.step();
  expect(cpu.pc == 0x0900u, "68EC000 traps MOVEC to Illegal Instruction");

  ram.model = a500::Bus::CpuModel::M68010;
  plant(cpu, ram, 0x400, {
    0x4E7B, 0x0801,  // MOVEC D0, VBR
    0x4E7B, 0x1000,  // MOVEC D1, SFC
    0x4E7B, 0x2001,  // MOVEC D2, DFC
    0x0E90, 0x3800,  // MOVES.L D3, (A0)
    0x0E90, 0x4000,  // MOVES.L (A0), D4
    0x42C5,          // MOVE CCR, D5
    0x4E74, 0x0008,  // RTD #8
  });
  cpu.d[0] = 0x00001000u;
  cpu.d[1] = 5u;
  cpu.d[2] = 5u;
  cpu.d[3] = 0xDEADBEEFu;
  cpu.d[4] = 0;
  cpu.a[0] = 0x3000u;
  cpu.sr = 0x271Fu;  // XNZVC all set
  ram.w32(0x8000, 0x00000500u);  // Return address for RTD
  cpu.step();  // MOVEC D0, VBR
  cpu.step();  // MOVEC D1, SFC
  cpu.step();  // MOVEC D2, DFC
  expect(cpu.vbr == 0x1000u && cpu.sfc == 5u && cpu.dfc == 5u, "68010 MOVEC VBR/SFC/DFC");
  cpu.step();  // MOVES.L D3, (A0)
  cpu.step();  // MOVES.L (A0), D4
  expect(cpu.d[4] == 0xDEADBEEFu, "68010 MOVES.L roundtrip");
  cpu.step();  // MOVE CCR, D5
  expect((cpu.d[5] & 0xFFu) == 0x1Fu, "68010 MOVE from CCR");
  cpu.step();  // RTD #8
  expect(cpu.pc == 0x0500u && cpu.a[7] == 0x800Cu, "68010 RTD #8 pops PC and adjusts SP");
  cpu.vbr = 0;

  // 2) MC68EC020 (24-bit external address bus) vs MC68020 (32-bit external address bus)
  ram.model = a500::Bus::CpuModel::M68EC020;
  plant(cpu, ram, 0x400, {0x23C0, 0x1234, 0x5678});  // MOVE.L D0, ($12345678).L
  cpu.d[0] = 0x11223344u;
  cpu.step();
  expect((ram.last_bus_addr & 0xFF000000u) == 0u, "68EC020 masks external bus addresses to 24 bits");

  ram.model = a500::Bus::CpuModel::M68020;
  plant(cpu, ram, 0x400, {0x23C0, 0x1234, 0x5678});  // MOVE.L D0, ($12345678).L
  cpu.step();
  expect((ram.last_bus_addr & 0xFF000000u) == 0x12000000u, "68020 preserves full 32-bit external bus addresses");

  // 3) MC68EC030 Access Control Unit (AC0/AC1/ACUSR allowed; TC/CRP trap to Line-F)
  ram.model = a500::Bus::CpuModel::M68EC030;
  ram.w32(11 * 4, 0x0920u);  // Line-F vector 11 -> 0x0920
  ram.w32(0x3100, 0x08078100u);  // AC0 value
  plant(cpu, ram, 0x400, {
    0xF039, 0x0800, 0x0000, 0x3100,  // PMOVE ($3100).L, AC0 (optype=0, preg=2 -> 0x0800)
    0xF039, 0x4000, 0x0000, 0x3100,  // PMOVE ($3100).L, TC  (traps on 68EC030!)
  });
  cpu.configure_mmu(0, 0, 0);
  cpu.step();  // PMOVE AC0
  expect(cpu.mmu_tt0_reg() == 0x08078100u, "68EC030 ACU accepts PMOVE to AC0");
  cpu.step();  // PMOVE TC -> Line-F
  expect(cpu.pc == 0x0920u, "68EC030 ACU traps PMOVE TC to Line-F");
  cpu.configure_mmu(0, 0, 0);

  // 4) MC68881 vs MC68882 FPU differentiation (28-byte vs 60-byte FSAVE idle frame)
  ram.model = a500::Bus::CpuModel::M68020;
  ram.has_fpu = true;
  ram.fpu_ovr = 1;  // MC68881
  plant(cpu, ram, 0x400, {0xF325});  // FSAVE -(A5)
  cpu.a[5] = 0x6000u;
  cpu.step();
  expect(cpu.a[5] == 0x6000u - 28u && ram.r32(cpu.a[5]) == 0x1F180000u,
         "MC68881 FSAVE writes 28-byte idle frame ($1F180000)");

  ram.fpu_ovr = 2;  // MC68882
  plant(cpu, ram, 0x400, {0xF325});  // FSAVE -(A5)
  cpu.a[5] = 0x6000u;
  cpu.step();
  expect(cpu.a[5] == 0x6000u - 60u && ram.r32(cpu.a[5]) == 0x1F380000u,
         "MC68882 FSAVE writes 60-byte idle frame ($1F380000)");
  ram.fpu_ovr = 0;

  // 5) MC68EC040, MC68LC040, and MC68040 (MOVEC URP/SRP/TC/ITT0/DTT0, 3-level MMU, PFLUSHA, PTESTR, 68040 FSAVE)
  ram.model = a500::Bus::CpuModel::M68EC040;
  ram.has_fpu = false;
  ram.w32(11 * 4, 0x0940u);
  plant(cpu, ram, 0x400, {0xF200, 0x0000});  // FMOVE FP0, FP0 -> Line-F on 68EC040
  cpu.step();
  expect(cpu.pc == 0x0940u, "68EC040 traps FPU instructions to Line-F");

  ram.model = a500::Bus::CpuModel::M68LC040;
  // Build 68040 3-level page table (7-bit root, 7-bit ptr, 6-bit 4KB page):
  // Root table at 0x020000, Ptr table at 0x021000, Page table0 (VA 0x00000000) at 0x022000, Page table1 (VA 0x00040000) at 0x023000
  ram.w32(0x020000 + 0 * 4, 0x00021002u);  // Root[0] -> Ptr table at 0x021000 (UDT=2 resident)
  ram.w32(0x021000 + 0 * 4, 0x00022002u);  // Ptr[0]  -> Page table0 at 0x022000 (VA 0x000000..0x03FFFF)
  ram.w32(0x021000 + 1 * 4, 0x00023002u);  // Ptr[1]  -> Page table1 at 0x023000 (VA 0x040000..0x07FFFF)
  for (uint32_t i = 0; i < 64; ++i) {
    ram.w32(0x022000 + i * 4, (i << 12) | 0x01u);  // Identity map 0x00000..0x3FFFF (PDT=1)
  }
  ram.w32(0x023000 + 0 * 4, 0x00070001u);  // Map VA 0x00040000 -> PA 0x00070000 (PDT=1, RW)
  ram.w32(0x070000, 0x04040404u);
  plant(cpu, ram, 0x400, {
    0x4E7B, 0x0807,          // MOVEC D0, SRP ($807)
    0x4E7B, 0x1003,          // MOVEC D1, TC  ($003)
    0xF518,                  // PFLUSHA (68040/68060 encoding)
    0xF568,                  // PTESTR (A0) -> sets MMUSR
    0x4E7A, 0x2805,          // MOVEC MMUSR ($805), D2
    0x2639, 0x0004, 0x0000,  // MOVE.L ($00040000).L, D3
  });
  cpu.d[0] = 0x00020000u;  // SRP = 0x020000
  cpu.d[1] = 0x8000u;      // 68040 TC: E=1 (bit 15), P=0 (4 KB pages)
  cpu.d[2] = 0;
  cpu.d[3] = 0;
  cpu.a[0] = 0x00040000u;
  cpu.step();  // MOVEC SRP
  cpu.step();  // MOVEC TC
  cpu.step();  // PFLUSHA
  cpu.step();  // PTESTR (A0)
  cpu.step();  // MOVEC MMUSR, D2
  cpu.step();  // MOVE.L ($40000), D3
  expect((cpu.d[2] & 0xF001u) == 0x0001u && cpu.d[3] == 0x04040404u,
         "68LC040 3-level MMU translates VA 0x40000 -> PA 0x70000 and updates MMUSR on PTESTR");
  cpu.configure_mmu(0, 0, 0);

  ram.model = a500::Bus::CpuModel::M68040;
  ram.has_fpu = true;
  plant(cpu, ram, 0x400, {0xF325});  // FSAVE -(A5)
  cpu.a[5] = 0x6000u;
  cpu.step();
  expect(cpu.a[5] == 0x6000u - 4u && ram.r32(cpu.a[5]) == 0x41000000u,
         "68040 internal FPU writes 4-byte $41000000 FSAVE frame");

  // 6) MC68EC060, MC68LC060, and MC68060 (PCR, PLPAR, LPSTOP)
  ram.model = a500::Bus::CpuModel::M68LC060;
  plant(cpu, ram, 0x400, {0x4E7A, 0x0808});  // MOVEC PCR ($808), D0
  cpu.d[0] = 0;
  cpu.step();
  expect(cpu.d[0] == 0x04310100u, "68LC060 PCR reports ID 0x04310100");

  ram.model = a500::Bus::CpuModel::M68060;
  plant(cpu, ram, 0x400, {
    0x4E7B, 0x1807,          // MOVEC D1, SRP ($807)
    0x4E7B, 0x2003,          // MOVEC D2, TC  ($003)
    0x4E7A, 0x0808,          // MOVEC PCR ($808), D0
    0xF5C8,                  // PLPAR (A0) -> translates A0 in-place!
    0xF800, 0x01C0, 0x2000,  // LPSTOP #$2000
  });
  cpu.d[1] = 0x00020000u;
  cpu.d[2] = 0x8000u;
  cpu.a[0] = 0x00040567u;
  cpu.step();  // MOVEC D1, SRP
  cpu.step();  // MOVEC D2, TC
  cpu.step();  // MOVEC PCR, D0
  expect(cpu.d[0] == 0x04300100u, "68060 PCR reports ID 0x04300100");
  cpu.step();  // PLPAR (A0)
  expect(cpu.a[0] == 0x00070567u, "68060 PLPAR translates logical address in A0 to physical address");
  cpu.step();  // LPSTOP #$2000
  expect(cpu.stopped && cpu.sr == 0x2000u, "68060 LPSTOP #<imm> enters low-power stop state");
  cpu.stopped = false;
  cpu.configure_mmu(0, 0, 0);

  // 7) Apollo Core 68080 (Viper / Vampire): PCR 0x04800100, CCC ($809), $71xx B/A register bank extension, and AMMX 64-bit SIMD
  ram.model = a500::Bus::CpuModel::M68080;
  ram.w32(0x3200, 0x10203040u);
  ram.w32(0x3204, 0x01020304u);
  ram.w32(0x3208, 0x05050505u);
  ram.w32(0x320C, 0x06060606u);
  plant(cpu, ram, 0x400, {
    0x4E7A, 0x0808,          // MOVEC PCR ($808), D0 -> 0x04800100
    0x7108, 0x702A,          // REX prefix ($7108 bit 3 = high bank) + MOVEQ #42, D8
    0xFE50, 0x0101,          // AMMX LOAD (A0), E1       (op=0xFE50 mode=2 reg=0 bit6=1 -> reg_d=9(E1), ammx_op=0x01)
    0xFE51, 0x0201,          // AMMX LOAD (A1), E2       (op=0xFE51 mode=2 reg=1 bit6=1 -> reg_d=10(E2), ammx_op=0x01)
    0xFED1, 0x1310,          // AMMX PADDB (A1), E1, E3  (op=0xFED1 bit7=1(reg_b=8+1=9=E1), bit6=1(reg_d=8+3=11=E3), ammx_op=0x10)
    0xFE92, 0x3003,          // AMMX STORE E3, (A2)      (op=0xFE92 mode=2 reg=2 bit7=1 -> reg_b=8+3=11(E3), ammx_op=0x03)
    0x4E7A, 0x1809,          // MOVEC CCC ($809), D1
  });
  cpu.d[0] = 0;
  cpu.d[1] = 0;
  cpu.d_high[0] = 0;
  cpu.a[0] = 0x3200u;
  cpu.a[1] = 0x3208u;
  cpu.a[2] = 0x3210u;
  cpu.step();  // MOVEC PCR, D0
  expect(cpu.d[0] == 0x04800100u, "Apollo 68080 (Viper) PCR reports ID 0x04800100");
  cpu.step();  // REX ($7108) + MOVEQ #42, D8 (executes prefix + instruction in one step)
  expect(cpu.d_high[0] == 42u && cpu.d[0] == 0x04800100u, "Apollo 68080 $71xx prefix writes high register D8");
  cpu.step();  // AMMX LOAD (A0), E1
  cpu.step();  // AMMX LOAD (A1), E2
  cpu.step();  // AMMX PADDB (A1), E1, E3
  cpu.step();  // AMMX STORE E3, (A2)
  cpu.step();  // MOVEC CCC, D1
  expect(ram.r32(0x3210) == 0x15253545u && ram.r32(0x3214) == 0x0708090Au && cpu.d[1] != 0u,
         "Apollo 68080 (Viper) 64-bit AMMX LOAD / PADDB / STORE and CCC counter");

  // 8) MC68451 Segment MMU (for 68000 / 68010)
  ram.model = a500::Bus::CpuModel::M68010;
  ram.mmu_ovr = 1;  // MC68451
  // Descriptor 0: identity map 0x000000..0x00FFFF (LBA=0x0000, LAM=0xFF00, PBA=0x0000, ASN=0, SSR=0x01 E=1, ASM=0)
  cpu.m68451_set_descriptor(0, 0x0000u, 0xFF00u, 0x0000u, 0x00u, 0x01u, 0x00u);
  // Descriptor 1: map logical 0x050000..0x05FFFF -> physical 0x080000..0x08FFFF (RW, E=1)
  cpu.m68451_set_descriptor(1, 0x0500u, 0xFF00u, 0x0800u, 0x00u, 0x01u, 0x00u);
  // Descriptor 2: map logical 0x060000..0x06FFFF -> physical 0x090000..0x09FFFF (WP=1 bit 1, E=1 bit 0 -> SSR=0x03)
  cpu.m68451_set_descriptor(2, 0x0600u, 0xFF00u, 0x0900u, 0x00u, 0x03u, 0x00u);
  ram.w32(0x080120, 0x68451000u);
  ram.w32(2 * 4, 0x0960u);  // Bus Error vector 2 -> 0x0960
  plant(cpu, ram, 0x400, {
    0x2039, 0x0005, 0x0120,  // MOVE.L ($00050120).L, D0
    0x23C0, 0x0006, 0x0000,  // MOVE.L D0, ($00060000).L -> WP fault!
  });
  cpu.d[0] = 0;
  cpu.step();  // Read translated via MC68451 Descriptor 1
  expect(cpu.d[0] == 0x68451000u && (cpu.m68451_descriptor(1).ssr & 0x04u) != 0u,
         "MC68451 translates segment 0x05xxxx -> 0x08xxxx and sets U bit");
  cpu.step();  // Write to WP segment 0x06xxxx -> Bus Error
  expect(cpu.pc == 0x0960u && (cpu.m68451_lsr() & 0x80u) != 0u,
         "MC68451 write-protect fault vectors to Bus Error and records LSR fault");
  cpu.m68451_set_enabled(false);
  ram.mmu_ovr = 0;

  // 9) MC68851 (68551) PMMU Coprocessor on MC68020 (DRP, BAD0/BAC0, CAL/VAL, PSAVE/PRESTORE, page translation)
  ram.model = a500::Bus::CpuModel::M68020;
  ram.mmu_ovr = 2;  // MC68851
  ram.w32(0x008000, 0x80000002u);  // CRP hi (DT=2 short table)
  ram.w32(0x008004, 0x00010000u);  // CRP lo (L1 table at 0x010000)
  ram.w32(0x008100, 0x80000002u);  // DRP hi
  ram.w32(0x008104, 0x00010000u);  // DRP lo
  ram.w32(0x008108, 0x80CC4400u);  // TC: E=1, PS=12, IS=12, TIA=4, TIB=4
  ram.w16(0x00810C, 0xCAFEu);      // BAD0
  plant(cpu, ram, 0x400, {
    0xF039, 0x4400, 0x0000, 0x8100,  // PMOVE ($8100).L, DRP (optype=2, preg=1 -> 0x4400)
    0xF039, 0x4C00, 0x0000, 0x8000,  // PMOVE ($8000).L, CRP (optype=2, preg=3 -> 0x4C00)
    0xF039, 0x4000, 0x0000, 0x8108,  // PMOVE ($8108).L, TC  (optype=2, preg=0 -> 0x4000)
    0xF039, 0x0100, 0x0000, 0x810C,  // PMOVE ($810C).W, BAD0 (optype=0, ext=0x0100)
    0xF125,                          // PSAVE -(A5)
    0x2039, 0x0005, 0x0000,          // MOVE.L ($00050000).L, D0 -> PA 0x060000 (0xCAFE1234)
  });
  cpu.a[5] = 0x6000u;
  cpu.d[0] = 0;
  cpu.step();  // PMOVE DRP
  cpu.step();  // PMOVE CRP
  cpu.step();  // PMOVE TC
  cpu.step();  // PMOVE BAD0
  cpu.step();  // PSAVE -(A5)
  cpu.step();  // MOVE.L ($50000), D0
  expect(cpu.mmu_drp_reg() == 0x8000000200010000ull && cpu.mmu_bad_reg(0) == 0xCAFEu &&
         cpu.a[5] == 0x6000u - 4u && cpu.d[0] == 0xCAFE1234u,
         "MC68851 (68551) PMMU on 68020 handles DRP, BAD0, PSAVE, and page translation");
  cpu.configure_mmu(0, 0, 0);
  ram.mmu_ovr = 0;

  // 10) MC68461 Memory Management Controller (512-entry hardware TLB)
  ram.model = a500::Bus::CpuModel::M68020;
  ram.mmu_ovr = 3;  // MC68461
  for (uint32_t p = 0; p < 16; ++p) cpu.m68461_map_page(p, p, false, false);  // Identity map 0x00000..0x0FFFF
  cpu.m68461_map_page(0x55u, 0x88u, false, false);  // VA 0x055000 -> PA 0x088000 (RW)
  cpu.m68461_map_page(0x56u, 0x89u, true, false);   // VA 0x056000 -> PA 0x089000 (WP)
  cpu.m68461_set_enabled(true);
  ram.w32(0x088004, 0x68461BEEu);
  ram.w32(2 * 4, 0x0980u);  // Bus Error vector 2 -> 0x0980
  plant(cpu, ram, 0x400, {
    0x2039, 0x0005, 0x5004,  // MOVE.L ($00055004).L, D0
    0x23C0, 0x0005, 0x6000,  // MOVE.L D0, ($00056000).L -> WP fault!
  });
  cpu.d[0] = 0;
  cpu.step();  // Read VA 0x55004 -> PA 0x88004
  expect(cpu.d[0] == 0x68461BEEu && cpu.m68461_entry(0x55u).used,
         "MC68461 MMC translates 4KB page 0x55 -> 0x88 and sets used bit");
  cpu.step();  // Write to WP page 0x56 -> Bus Error
  expect(cpu.pc == 0x0980u, "MC68461 MMC write-protect fault vectors to Bus Error");
  cpu.m68461_set_enabled(false);
  ram.mmu_ovr = 0;

  // 11) M68000UM Table 8-6 & 8-10 indexed EA control timings (LEA/PEA/JMP/JSR (d8,An,Xn), Scc -(An), ROXL #0 C=X)
  ram.is_030 = false;
  cpu.a[0] = 0x1000u;
  cpu.a[1] = 0x2000u;
  cpu.d[1] = 4u;
  expect(measure_cycles({0x41F0, 0x1008}) == 12, "timing LEA (8,A0,D1.W),A0 == 12 (Table 8-10)");
  cpu.a[0] = 0x1000u;
  expect(measure_cycles({0x4870, 0x1008}) == 20, "timing PEA (8,A0,D1.W) == 20 (Table 8-10)");
  cpu.a[0] = 0x0500u;
  cpu.d[1] = 0u;
  expect(measure_cycles({0x4EF0, 0x1000}) == 14, "timing JMP (0,A0,D1.W) == 14 (Table 8-10)");
  cpu.a[0] = 0x0500u;
  expect(measure_cycles({0x4EB0, 0x1000}) == 22, "timing JSR (0,A0,D1.W) == 22 (Table 8-10)");
  cpu.a[0] = 0x1200u;
  expect(measure_cycles({0x50E0}) == 14, "timing ST -(A0) == 14 (8 + 6 predecrement, Table 8-6)");
  // ROXL.W #0, D0 (shift count in D1=0) sets C = X
  plant(cpu, ram, 0x400, {0xE370});  // ROXL.W D1, D0
  cpu.d[0] = 0x1234u;
  cpu.d[1] = 0u;
  cpu.sr = 0x2010u;  // X=1, C=0
  cpu.step();
  expect((cpu.sr & 0x0001u) != 0u && (cpu.sr & 0x0010u) != 0u,
         "ROXL with count==0 sets Carry flag equal to Extend flag (M68000PRM)");

  // 68000 details that differ from the later processors, checked against recordings of a real one.
  ram.is_030 = false;
  const auto run68k = [&](std::initializer_list<uint16_t> code, uint16_t sr) {
    plant(cpu, ram, 0x400, code);
    cpu.sr = sr;
    cpu.a[7] = 0x3000u;
    const uint64_t before = cpu.cycles;
    cpu.step();
    return static_cast<int>(cpu.cycles - before);
  };
  cpu.d[0] = 1u;
  cpu.d[1] = 2u;
  run68k({0xB041}, 0x2010u);  // CMP.W D1,D0
  expect((cpu.sr & 0x1Fu) == 0x19u, "CMP sets N and C and leaves X alone");

  run68k({0x4E57, 0xFFF0}, 0x2000u);  // LINK A7,#-16
  expect(ram.r32(0x2FFCu) == 0x2FFCu && cpu.a[7] == 0x2FECu, "LINK A7 stores the stack pointer after the push");

  cpu.a[0] = 0x2000u;
  ram.w32(0x2000u, 0x11111111u);
  ram.w32(0x2004u, 0x22222222u);
  run68k({0x4CD8, 0x0101}, 0x2000u);  // MOVEM.L (A0)+,D0/A0
  expect(cpu.d[0] == 0x11111111u && cpu.a[0] == 0x2008u, "MOVEM (An)+ leaves the final address in An");

  cpu.a[0] = 0x2000u;
  run68k({0x48E0, 0x0080}, 0x2000u);  // MOVEM.L A0,-(A0)
  expect(ram.r32(0x1FFCu) == 0x2000u, "a 68000 MOVEM -(An) stores the An it started with");
  ram.is_030 = true;
  cpu.a[0] = 0x2000u;
  run68k({0x48E0, 0x0080}, 0x2000u);
  expect(ram.r32(0x1FFCu) == 0x1FFCu, "a 68030 MOVEM -(An) stores the decremented An");
  ram.is_030 = false;

  cpu.d[0] = 0x0000000Fu;
  cpu.d[1] = 0x00000001u;
  run68k({0xC101}, 0x2000u);  // ABCD D1,D0
  expect((cpu.d[0] & 0xFFu) == 0x16u, "ABCD corrects a digit that is not decimal");

  cpu.d[0] = 76543u;
  cpu.d[1] = 1u;
  expect(run68k({0x80C1}, 0x2000u) == 10, "DIVU that overflows takes 10 cycles");
  cpu.d[0] = 0xFFFFu;
  cpu.d[1] = 1u;
  const int ones = run68k({0x80C1}, 0x2000u);
  cpu.d[0] = 0u;
  const int zeros = run68k({0x80C1}, 0x2000u);
  expect(ones >= 76 && zeros <= 136 && ones < zeros, "DIVU time depends on the quotient, from 76 to 136 cycles");

  cpu.d[0] = 0u;
  cpu.d[1] = 3u;
  const int low_bit = run68k({0x03C0}, 0x2000u);  // BSET D1,D0
  cpu.d[1] = 19u;
  expect(low_bit == 6 && run68k({0x03C0}, 0x2000u) == 8, "BSET on a register is faster for bits 0 to 15");

  // Address error: a read through an odd pointer, then a jump to an odd address.
  ram.w32(3 * 4, 0x0800u);
  cpu.a[0] = 0x2001u;
  run68k({0x3010}, 0x2704u);  // MOVE.W (A0),D0
  expect(cpu.pc == 0x0800u && ram.r16(0x2FF2u) == 0x3015u && ram.r32(0x2FF4u) == 0x2001u &&
             ram.r16(0x2FF8u) == 0x3010u && ram.r16(0x2FFAu) == 0x2704u && ram.r32(0x2FFCu) == 0x0400u,
         "address error frame for a read");
  cpu.a[0] = 0x2001u;
  run68k({0x4ED0}, 0x2700u);  // JMP (A0)
  cpu.step();
  expect(cpu.pc == 0x0800u && ram.r16(0x2FF2u) == 0x4EDEu && ram.r32(0x2FF4u) == 0x2001u &&
             ram.r16(0x2FF8u) == 0x4ED0u && ram.r32(0x2FFCu) == 0x1FFDu,
         "address error frame for a jump");

  if (g_failed) {
    std::fprintf(stderr, "%d cpu checks failed\n%s\n", g_failed, cpu.dump_state().c_str());
    return 1;
  }
  std::puts("cpu tests passed");
  return 0;
}
