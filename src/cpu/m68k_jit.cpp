// Translation of 68020-68060 code into x86-64 code. docs/M68K-JIT.md describes how it works.
#include "a500/m68k_jit.hpp"

#include "a500/bus.hpp"
#include "a500/m68k.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#if defined(__x86_64__) || defined(_M_X64)
#define A500_JIT 1
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <intrin.h>
#else
#include <cpuid.h>
#include <sys/mman.h>
#endif
#else
#define A500_JIT 0
#endif

namespace a500 {

namespace {

constexpr size_t kArena = 48u << 20;
constexpr uint32_t kPages = 1u << 20;
// In tables_: the pages for reading, those for writing, and where jumps to an address in a register go.
constexpr int32_t kWriteTable = kPages * 8;
constexpr int32_t kJumpTable = kPages * 16;
constexpr uint32_t kJumps = 1u << 16;
constexpr size_t kTables = size_t{kPages} * 16 + size_t{kJumps} * 16;
constexpr int kMaxBlock = 48;

// Why translated code came back.
enum Reason : uint32_t { kContinue, kStep, kLink, kBudget };

void* code_memory(size_t n) {
#if !A500_JIT
  (void)n;
  return nullptr;
#elif defined(_WIN32)
  return VirtualAlloc(nullptr, n, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
#else
  void* p = mmap(nullptr, n, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  return p == MAP_FAILED ? nullptr : p;
#endif
}
void* zero_memory(size_t n) {
#if defined(_WIN32) && A500_JIT
  return VirtualAlloc(nullptr, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#elif A500_JIT
  void* p = mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  return p == MAP_FAILED ? nullptr : p;
#else
  (void)n;
  return nullptr;
#endif
}
void free_memory(void* p, size_t n) {
  if (p == nullptr) return;
#if defined(_WIN32) && A500_JIT
  (void)n;
  VirtualFree(p, 0, MEM_RELEASE);
#elif A500_JIT
  munmap(p, n);
#else
  (void)n;
#endif
}

}  // namespace

// What the translated code works on, in rbx. Registers 0-7 are D0-D7, 8-15 are A0-A7.
struct M68kJit::State {
  uint32_t r[16];
  uint32_t hi[8];    // the upper halves of D0-D7 on a 68060-64
  double fp[8];
  uint64_t quad_base;   // the RAM above 4 GB: its address,
  uint64_t quad_limit;  // where an access of eight bytes no longer fits, from there on,
  uint64_t quad_way;    // and how far it is to the PC's memory
  double fres;       // the last result of the FPU, for its conditions
  double tmp;
  double fres2;      // the same, while tmp is taken
  int64_t budget;    // instructions that may still run
  uint32_t pc;
  uint32_t reason;
  uint16_t ccr;      // low byte: V; high byte: N, Z and C where LAHF puts them
  uint8_t x;
  uint8_t fset;      // fres is newer than the FPSR
  uint8_t fused;     // an FPU instruction ran
  uint32_t fpcr;
  uint32_t fpiar;
  uint32_t size;     // of the memory access, for the slow way
  Site* link;
  M68kJit* self;
};

struct M68kJit::Site {  // a jump to another block
  uint8_t* at;         // its 32-bit distance
  const uint8_t* stub;
  uint32_t target;
  Block* from;
  Block* to = nullptr;
};

struct M68kJit::Block {
  uint32_t pc = 0, bytes = 0;
  const uint8_t* entry = nullptr;
  const uint8_t* host = nullptr;  // the 68k code
  bool in_ram = false;
  std::vector<uint8_t> was;
  std::vector<std::unique_ptr<Site>> sites;
  std::vector<Site*> incoming;
};

#if A500_JIT

namespace {

enum Reg { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11, R12, R13, R14, R15 };
enum Alu { ADD, OR, ADC, SBB, AND, SUB, XOR, CMP };
enum { CC_O, CC_NO, CC_B, CC_AE, CC_E, CC_NE, CC_BE, CC_A, CC_S, CC_NS, CC_P, CC_NP, CC_L, CC_GE, CC_LE, CC_G };
constexpr uint8_t kCond[16] = {0xFF, 0xFF, CC_A, CC_BE, CC_AE, CC_B, CC_NE, CC_E, CC_NO, CC_O, CC_NS, CC_S, CC_GE, CC_L, CC_G, CC_LE};

// Which registers of the PC hold which of the 68k. The others stay in memory.
constexpr int8_t kHost[16] = {RSI, RDI, R8, R9, R10, -1, -1, -1, R11, R12, R13, -1, -1, -1, RBP, R14};

struct Op {  // a register, or [rbx + at]
  bool mem;
  int reg;
  int32_t at;
};
constexpr Op reg(int r) { return {false, r, 0}; }

struct Asm {
  uint8_t* p = nullptr;

  void b(int v) { *p++ = static_cast<uint8_t>(v); }
  void d(uint32_t v) { std::memcpy(p, &v, 4), p += 4; }
  void q(uint64_t v) { std::memcpy(p, &v, 8), p += 8; }

  void modrm(int r, const Op& m) {
    if (!m.mem) return b(0xC0 | (r & 7) << 3 | (m.reg & 7));
    if (m.at >= -128 && m.at < 128) b(0x40 | (r & 7) << 3 | RBX), b(m.at);
    else b(0x80 | (r & 7) << 3 | RBX), d(static_cast<uint32_t>(m.at));
  }
  // size 8 is 64 bits. r8: the reg field is a register of a byte.
  void op(int size, int code, int r, const Op& m, bool byte_r = false, bool byte_m = false) {
    if (size == 2) b(0x66);
    int rex = (size == 8 ? 8 : 0) | (r >= 8 ? 4 : 0) | (!m.mem && m.reg >= 8 ? 1 : 0);
    if ((byte_r && r >= 4) || (byte_m && !m.mem && m.reg >= 4)) rex |= 0x40;
    if (rex) b(0x40 | rex);
    if (code > 0xFF) b(code >> 8);
    b(code & 0xFF);
    modrm(r, m);
  }
  void alu(Alu o, int size, const Op& to, int from) { op(size, o * 8 + (size != 1), from, to, size == 1, size == 1); }
  void alu(Alu o, int size, int to, const Op& from) { op(size, o * 8 + 2 + (size != 1), to, from, size == 1, size == 1); }
  void alui(Alu o, int size, const Op& to, uint32_t v) {
    const auto sv = static_cast<int32_t>(size == 2 ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(v))) : v);
    if (size == 1) op(1, 0x80, o, to, false, true), b(static_cast<int>(v));
    else if (sv >= -128 && sv < 128) op(size, 0x83, o, to), b(sv);
    else {
      op(size, 0x81, o, to);
      if (size == 2) b(static_cast<int>(v)), b(static_cast<int>(v >> 8));
      else d(v);
    }
  }
  void mov(int size, const Op& to, int from) { op(size, 0x88 + (size != 1), from, to, size == 1, size == 1); }
  void mov(int size, int to, const Op& from) { op(size, 0x8A + (size != 1), to, from, size == 1, size == 1); }
  void movi(int size, const Op& to, uint32_t v) {
    if (!to.mem && size == 4) {
      if (to.reg >= 8) b(0x41);
      b(0xB8 | (to.reg & 7)), d(v);
      return;
    }
    op(size, 0xC6 + (size != 1), 0, to, false, size == 1);
    if (size == 1) b(static_cast<int>(v));
    else if (size == 2) b(static_cast<int>(v)), b(static_cast<int>(v >> 8));
    else d(v);
  }
  void movq(int to, uint64_t v) { b(to >= 8 ? 0x49 : 0x48), b(0xB8 | (to & 7)), q(v); }
  void test(int size, const Op& m, int r) { op(size, 0x84 + (size != 1), r, m, size == 1, size == 1); }
  void movzx(int to, int size, const Op& from) { op(4, size == 1 ? 0x0FB6 : 0x0FB7, to, from, false, size == 1); }
  void movsx(int to, int size, const Op& from) { op(4, size == 1 ? 0x0FBE : 0x0FBF, to, from, false, size == 1); }
  void shift(int kind, int size, const Op& m, int n) { op(size, 0xC0 + (size != 1), kind, m, false, size == 1), b(n); }  // 0 rol 1 ror 4 shl 5 shr 7 sar
  void shift_cl(int kind, int size, const Op& m) { op(size, 0xD2 + (size != 1), kind, m, false, size == 1); }
  void setcc(int cc, const Op& m) { op(4, 0x0F90 | cc, 0, m, false, true); }
  void bswap(int r, bool wide = false) {
    const int rex = (wide ? 8 : 0) | (r >= 8 ? 1 : 0);
    if (rex) b(0x40 | rex);
    b(0x0F), b(0xC8 | (r & 7));
  }
  void swap2() { b(0x86), b(0xF2); }  // xchg dl, dh: leaves the flags

  // lea to, [base + index * scale + disp]; 32 bits. No index: -1. No base: -1.
  void lea(int to, int base, int index, int scale, int32_t disp) {
    const int rex = (to >= 8 ? 4 : 0) | (index >= 8 ? 2 : 0) | (base >= 8 ? 1 : 0);
    if (rex) b(0x40 | rex);
    b(0x8D);
    address(to, base, index, scale, disp);
  }
  void address(int r, int base, int index, int scale, int32_t disp) {
    if (index < 0 && base >= 0 && (base & 7) != RSP) {
      if (disp >= -128 && disp < 128) b(0x40 | (r & 7) << 3 | (base & 7)), b(disp);
      else b(0x80 | (r & 7) << 3 | (base & 7)), d(static_cast<uint32_t>(disp));
      return;
    }
    const int sib = scale << 6 | ((index < 0 ? RSP : index) & 7) << 3 | ((base < 0 ? RBP : base) & 7);
    if (base < 0) b((r & 7) << 3 | RSP), b(sib), d(static_cast<uint32_t>(disp));
    else if (disp >= -128 && disp < 128) b(0x40 | (r & 7) << 3 | RSP), b(sib), b(disp);
    else b(0x80 | (r & 7) << 3 | RSP), b(sib), d(static_cast<uint32_t>(disp));
  }
  // The memory of the 68k: [rcx + rax + disp]
  void guest(int size, int code, int r, int32_t disp = 0, int prefix = 0) {
    if (size == 2) b(0x66);
    if (prefix) b(prefix);
    int rex = (size == 8 ? 8 : 0) | (r >= 8 ? 4 : 0);
    if (rex) b(0x40 | rex);
    if (code > 0xFF) b(code >> 8);
    b(code & 0xFF);
    address(r, RCX, RAX, 0, disp);
  }

  void sse(int prefix, int code, int x, const Op& m, bool wide = false) {
    if (prefix) b(prefix);
    const int rex = (wide ? 8 : 0) | (x >= 8 ? 4 : 0) | (!m.mem && m.reg >= 8 ? 1 : 0);
    if (rex) b(0x40 | rex);
    b(0x0F), b(code);
    modrm(x, m);
  }

  uint8_t* jcc(int cc) { b(0x0F), b(0x80 | cc), d(0); return p; }  // returns the end of it
  uint8_t* jmp() { b(0xE9), d(0); return p; }
  void call(const uint8_t* to) { b(0xE8), d(0), land(p, to); }
  void jmp(const uint8_t* to) { b(0xE9), d(0), land(p, to); }
  static void land(uint8_t* end, const uint8_t* to) {
    const auto n = static_cast<int32_t>(to - end);
    std::memcpy(end - 4, &n, 4);
  }
  void here(uint8_t* end) { land(end, p); }
};

bool has_sse41() {
  static const bool yes = [] {
#ifdef _WIN32
    int r[4]{};
    __cpuid(r, 1);
    return (r[2] & (1 << 19)) != 0;
#else
    unsigned a = 0, b = 0, c = 0, d = 0;
    return __get_cpuid(1, &a, &b, &c, &d) != 0 && (c & (1u << 19)) != 0;
#endif
  }();
  return yes;
}
bool has_lahf() {
#ifdef _WIN32
  int r[4]{};
  __cpuid(r, static_cast<int>(0x80000001u));
  return (r[2] & 1) != 0;
#else
  unsigned a = 0, b = 0, c = 0, d = 0;
  return __get_cpuid(0x80000001u, &a, &b, &c, &d) != 0 && (c & 1u) != 0;
#endif
}

}  // namespace

// What an instruction does with the condition codes, and where the block goes on.
struct JitInfo {
  int words = 1;       // its length
  bool sets = false;   // N, Z, V and C get new values
  bool uses = false;   // it needs the old ones, or may
  bool leaves = false; // the interpreter may have to do it, with the right ones in SR if it does not set them
  bool ends = false;   // the block ends here
  bool step = false;   // only the interpreter can do it: the block ends before it
};

struct JitCompiler {
  using State = M68kJit::State;
  using Site = M68kJit::Site;
  using Block = M68kJit::Block;
#define AT(field) static_cast<int32_t>(offsetof(State, field))

  JitCompiler(M68kJit& j, Block& b, const uint8_t* c) : jit(j), block(b), code(c) {}

  M68kJit& jit;
  Block& block;
  const uint8_t* code;      // the 68k code at start
  uint32_t start = 0;
  uint32_t room = 0;        // bytes of it that can be read
  Asm a;
  bool live = true;         // somebody looks at the condition codes after this instruction
  enum Flags { kNone, kAll, kNoV, kOnlyZ } host = kNone;  // what the flags of the PC hold
  JitInfo info;
  uint32_t pc = 0;          // of the instruction
  int index = 0, count = 0; // its number in the block, and how many there are
  int words = 1;            // read so far
  bool dry = false;
  bool fpu = false, fpu060 = false;

  struct Undo {
    int r;
    int32_t n;
  };
  struct Cold {  // what is rarely needed, after the block
    enum Kind { kRead, kWrite, kStepHere, kAfterHelp, kBudget } kind;
    uint8_t* from;
    uint8_t* back;
    uint32_t pc;
    int index;
    int size;
    Undo undo[2];
    int undos;
  };
  std::vector<Cold> cold;
  Undo undo[2]{};
  int undos = 0;
  struct Out {
    uint8_t* from;
    uint32_t target;
  };
  std::vector<Out> outs;

  static constexpr Op mem(int32_t at) { return {true, 0, at}; }
  static constexpr Op G(int r) { return kHost[r] >= 0 ? reg(kHost[r]) : Op{true, 0, r * 4}; }
  static Op F(int r) { return mem(AT(fp) + r * 8); }

  uint16_t word(uint32_t at) const {  // of the 68k code, at this distance from the instruction
    const uint32_t o = pc - start + at;
    return o + 2 <= room ? static_cast<uint16_t>(code[o] << 8 | code[o + 1]) : uint16_t{0x4AFC};
  }
  uint16_t next() { return word(static_cast<uint32_t>(words++) * 2); }
  uint32_t next32() {
    const uint32_t hi = next();
    return hi << 16 | next();
  }

  // ---- condition codes ----

  void save_flags(bool v_is_zero = false) {  // from the flags of the PC; they stay as they are. Changes eax.
    info.sets = true;
    if (live) {
      a.b(0x9F);  // lahf
      if (v_is_zero) a.b(0xB0), a.b(0);
      else a.setcc(CC_O, reg(RAX));
      a.mov(2, mem(AT(ccr)), RAX);
    }
    host = v_is_zero ? kNoV : kAll;
  }
  void save_x() { a.setcc(CC_B, mem(AT(x))); }
  void const_flags(bool n, bool z) {
    info.sets = true;
    if (live) a.movi(2, mem(AT(ccr)), (n ? 0x8000u : 0u) | (z ? 0x4000u : 0u));
    host = kNone;
  }
  void logic_flags(int size, const Op& m) {  // N and Z of a value, V and C clear
    info.sets = true;
    host = kNone;
    if (!live) return;
    if (m.mem) a.alui(CMP, size, m, 0);
    else a.test(size, m, m.reg);
    save_flags();
  }
  // Returns the condition of the PC that is true when that of the 68k is. Changes eax.
  int condition(int cc) {
    info.uses = true;
    const bool needs_v = cc == 8 || cc == 9 || cc >= 12;
    const bool only_z = cc == 6 || cc == 7;
    if (!(host == kAll || (host == kNoV && !needs_v) || (host == kOnlyZ && only_z))) {
      a.movzx(RAX, 2, mem(AT(ccr)));
      a.b(0x04), a.b(0x7F);  // add al, $7f: sets the overflow flag from V
      a.b(0x9E);             // sahf
      host = kAll;
    }
    return kCond[cc];
  }

  // ---- leaving ----

  size_t cold_before = 0;
  void rewind(const uint8_t* from) {  // the instruction is translated in another way
    a.p = const_cast<uint8_t*>(from);
    if (!dry) cold.resize(cold_before);
    undos = 0;
  }

  void cold_jump(typename Cold::Kind kind, uint8_t* from, int size = 0) {
    Cold c{kind, from, a.p, pc, index, size, {undo[0], undo[1]}, undos};
    info.leaves = true;
    if (!dry) cold.push_back(c);
  }
  void step_if(int cc) { cold_jump(Cold::kStepHere, a.jcc(cc)); }
  void go(uint32_t target) {  // on to another block
    uint8_t* const from = a.jmp();
    if (!dry) outs.push_back({from, target});
    info.ends = true;
  }
  void go_if(int cc, uint32_t target) {
    uint8_t* const from = a.jcc(cc);
    if (!dry) outs.push_back({from, target});
  }
  void go_edx() {  // to an address that is known when it runs
    a.mov(4, mem(AT(pc)), RDX);
    a.mov(4, RAX, reg(RDX));
    a.alui(AND, 4, reg(RAX), (kJumps - 1) << 1);
    // cmp edx, [r15 + rax * 8 + kJumpTable + 8]; jne; jmp [r15 + rax * 8 + kJumpTable]
    a.b(0x41), a.b(0x3B), a.b(0x84 | RDX << 3), a.b(0xC7), a.d(static_cast<uint32_t>(kJumpTable + 8));
    a.b(0x0F), a.b(0x80 | CC_NE), a.d(0);
    uint8_t* const miss = a.p;
    a.b(0x41), a.b(0xFF), a.b(0xA4), a.b(0xC7), a.d(static_cast<uint32_t>(kJumpTable));
    a.here(miss);
    a.movi(4, mem(AT(reason)), kContinue);
    a.jmp(jit.leave_);
    info.ends = true;
  }

  // ---- memory ----

  // The page of the address in eax; its distance to the PC's memory in rcx.
  void page(int size, bool write) {
    host = kNone;
    a.mov(4, RCX, reg(RAX));
    a.shift(5, 4, reg(RCX), 12);
    a.b(0x49), a.b(0x8B), a.b(0x80 | RCX << 3 | RSP), a.b(0xCF), a.d(static_cast<uint32_t>(write ? kWriteTable : 0));  // mov rcx, [r15 + rcx * 8 + table]
    a.op(8, 0x85, RCX, reg(RCX));
    cold_jump(write ? Cold::kWrite : Cold::kRead, a.jcc(CC_E), size);
  }
  void load(int size) {  // to edx
    page(size, false);
    fetch(size);
  }
  void fetch(int size) {
    if (size == 1) a.guest(4, 0x0FB6, RDX);
    else if (size == 2) a.guest(4, 0x0FB7, RDX), a.swap2();
    else a.guest(size, 0x8B, RDX), a.bswap(RDX, size == 8);
  }
  void store(int size) {  // edx, whose bytes are in the order of the 68k afterwards
    if (size == 1) return a.guest(1, 0x88, RDX);
    if (size == 2) a.swap2();
    else a.bswap(RDX, size == 8);
    a.guest(size, 0x89, RDX);
  }

  static int delta(int r, int size) { return r == 7 && size == 1 ? 2 : size; }

  // The address of an operand in memory to eax, before (An)+ moves on. False: not done here.
  bool address(int mode, int r, int size) {
    host = kNone;
    const Op an = G(8 + r);
    switch (mode) {
      case 2:
      case 3: a.mov(4, RAX, an); return true;
      case 4:
      case 5: {
        const int32_t n = mode == 4 ? -delta(r, size) : static_cast<int16_t>(next());
        if (!an.mem) a.lea(RAX, an.reg, -1, 0, n);
        else a.mov(4, RAX, an), a.alui(ADD, 4, reg(RAX), static_cast<uint32_t>(n));
        return true;
      }
      case 6: return indexed(an, 0);
      case 7:
        if (r == 0) return a.movi(4, reg(RAX), static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(next())))), true;
        if (r == 1) return a.movi(4, reg(RAX), next32()), true;
        if (r == 2) {
          const uint32_t at = pc + static_cast<uint32_t>(words) * 2;
          return a.movi(4, reg(RAX), at + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(next())))), true;
        }
        if (r == 3) return indexed({false, -1, 0}, pc + static_cast<uint32_t>(words) * 2);
        return false;
      default: return false;
    }
  }
  bool indexed(const Op& an, uint32_t base) {  // an.reg -1: the base is the number
    const uint16_t ext = next();
    const int scale = (ext >> 9) & 3;
    bool no_base = false, no_index = false;
    int32_t disp = static_cast<int8_t>(ext);
    if (ext & 0x100) {
      no_base = (ext & 0x80) != 0, no_index = (ext & 0x40) != 0;
      const int bd = (ext >> 4) & 3;
      if (bd == 0 || (ext & 7)) return false;
      disp = bd == 1 ? 0 : bd == 2 ? static_cast<int16_t>(next()) : static_cast<int32_t>(next32());
    }
    const bool number = !an.mem && an.reg < 0;
    if (number && !no_base) disp = static_cast<int32_t>(static_cast<uint32_t>(disp) + base);
    int b = -1, i = -1;
    if (!number && !no_base) {
      if (an.mem) a.mov(4, RAX, an), b = RAX;
      else b = an.reg;
    }
    if (!no_index) {
      const Op x = G(ext >> 12);
      if (ext & 0x800) {
        if (x.mem) a.mov(4, RCX, x), i = RCX;
        else i = x.reg;
      } else {
        a.movsx(RCX, 2, x), i = RCX;
      }
    }
    a.lea(RAX, b, i, scale, disp);
    return true;
  }
  // After the access: what (An)+ and -(An) do with An. The address is still in eax.
  void moved(int mode, int r, int size) {
    if (mode == 3) a.alui(ADD, 4, G(8 + r), static_cast<uint32_t>(delta(r, size)));
    else if (mode == 4) a.mov(4, G(8 + r), RAX);
  }

  // The number that an immediate operand is.
  uint32_t immediate(int size) { return size == 4 ? next32() : size == 2 ? next() : next() & 0xFFu; }

  // An operand to edx. Its upper part is zero. False: not done here.
  bool source(int mode, int r, int size) {
    if (mode <= 1) {
      const Op m = G((mode << 3) + r);
      if (size == 4) a.mov(4, RDX, m);
      else a.movzx(RDX, size, m);
      return true;
    }
    if (mode == 7 && r == 4) return a.movi(4, reg(RDX), immediate(size)), true;
    if (!address(mode, r, size)) return false;
    load(size);
    moved(mode, r, size);
    return true;
  }

  // ---- instructions ----

  // The interpreter does it, but on behalf of this block.
  bool help(int length, bool ends = false) {
    words = length;
    info.uses = true;
    if (jit.not_plain_.count(pc)) return only_step();
    host = kNone;
    a.movi(4, mem(AT(size)), pc);
    a.movi(4, mem(AT(pc)), ends ? 1u : pc + static_cast<uint32_t>(length) * 2);
    a.call(help_thunk());
    a.op(4, 0x85, RAX, reg(RAX));
    cold_jump(Cold::kAfterHelp, a.jcc(CC_NE));  // always, when the block ends here
    info.ends = ends;
    return true;
  }
  const uint8_t* help_thunk() const { return jit.arena_ + 16; }
  bool only_step() {
    info.step = info.ends = info.uses = true;
    return true;
  }

  // How many words of extension an operand has.
  int ea_words(int mode, int r, int size, int at) const {
    if (mode < 5) return 0;
    if (mode == 5) return 1;
    if (mode == 7) {
      if (r == 0 || r == 2) return 1;
      if (r == 1) return 2;
      if (r == 4) return size == 8 ? 4 : size == 12 ? 6 : size == 4 ? 2 : 1;
      if (r != 3) return 0;
    }
    const uint16_t ext = word(static_cast<uint32_t>(at) * 2);
    if (!(ext & 0x100)) return 1;
    static constexpr int kSize[4] = {0, 0, 1, 2};
    return 1 + kSize[(ext >> 4) & 3] + ((ext & 7) ? kSize[ext & 3] : 0);
  }
  bool help_ea(int mode, int r, int size, int before = 1) { return help(before + ea_words(mode, r, size, before)); }

  bool give_up(const uint8_t* from, int mode, int r, int size, int before = 1) {  // address() could not do it
    rewind(from);
    return help_ea(mode, r, size, before);
  }

  bool move(uint16_t op) {
    const int size = (op >> 12) == 1 ? 1 : (op >> 12) == 3 ? 2 : 4;
    const int sm = (op >> 3) & 7, sr = op & 7, dm = (op >> 6) & 7, dr = (op >> 9) & 7;
    if ((size == 1 && (sm == 1 || dm == 1)) || (dm == 7 && dr > 1) || (sm == 7 && sr > 4)) return only_step();
    uint8_t* const from = a.p;
    const auto helped = [&] {
      rewind(from);
      const int n = 1 + ea_words(sm, sr, size, 1);
      return help(n + ea_words(dm, dr, size, n));
    };
    const Op d = G((dm << 3) + dr);
    if (dm == 1) {
      if (sm <= 1 && size == 4) {
        const Op s = G((sm << 3) + sr);
        if (!d.mem) a.mov(4, d.reg, s);
        else if (!s.mem) a.mov(4, d, s.reg);
        else a.mov(4, RDX, s), a.mov(4, d, RDX);
        return true;
      }
      if (sm == 7 && sr == 4) return a.movi(4, d, size == 2 ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(next()))) : next32()), true;
      if (!source(sm, sr, size)) return helped();
      if (size == 2) a.movsx(RDX, 2, reg(RDX));
      a.mov(4, d, RDX);
      return true;
    }
    if (sm == 7 && sr == 4 && dm == 0) {
      const uint32_t v = immediate(size);
      a.movi(size, d, v);
      const_flags((v >> (size * 8 - 1)) & 1u, v == 0);
      return true;
    }
    if (!source(sm, sr, size)) return helped();
    if (dm == 0) {
      a.mov(size, d, RDX);
      logic_flags(size, reg(RDX));
      return true;
    }
    if (sm == 3) undo[undos++] = {8 + sr, -delta(sr, size)};
    if (sm == 4) undo[undos++] = {8 + sr, delta(sr, size)};
    if (!address(dm, dr, size)) return helped();
    page(size, true);
    undos = 0;
    moved(dm, dr, size);
    info.sets = true;
    if (live) a.test(size, reg(RDX), RDX);
    store(size);
    if (live) save_flags();
    return true;
  }

  // ADD, SUB, CMP, AND, OR, EOR with edx (or a number) as the second operand, to a data register
  void to_register(Alu o, int size, const Op& d, const uint32_t* number) {
    if (number) a.alui(o, size, d, *number);
    else a.alu(o, size, d, RDX);
    if (o == ADD || o == SUB) save_x();
    save_flags();
  }
  // And to memory.
  bool to_memory(Alu o, int mode, int r, int size, int from, const uint32_t* number, const uint8_t* start_at, int before) {
    if (!address(mode, r, size)) return give_up(start_at, mode, r, size, before);
    page(size, true);
    fetch(size);
    moved(mode, r, size);
    if (number) a.alui(o, size, reg(RDX), *number);
    else a.alu(o, size, RDX, G(from));
    if (o == ADD || o == SUB) save_x();
    store(size);
    save_flags();
    return true;
  }

  bool arithmetic(uint16_t op, Alu o) {  // $8 $9 $B $C $D
    const int r = (op >> 9) & 7, om = (op >> 6) & 7, mode = (op >> 3) & 7, er = op & 7;
    const int size = 1 << (om & 3);
    uint8_t* const from = a.p;
    if (om == 3 || om == 7) {
      if (o == OR) return divide(op);
      if (o == AND) return multiply(op);
      const int s = om == 3 ? 2 : 4;  // ADDA, SUBA, CMPA
      const Op d = G(8 + r);
      if (mode == 7 && er == 4) {
        const uint32_t v = s == 2 ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(next()))) : next32();
        a.alui(o, 4, d, v);
      } else {
        if (!source(mode, er, s)) return give_up(from, mode, er, s);
        if (s == 2) a.movsx(RDX, 2, reg(RDX));
        a.alu(o, 4, d, RDX);
      }
      host = kNone;
      if (o == CMP) save_flags();
      return true;
    }
    if (om >= 4) {
      if (mode <= 1 && (o == ADD || o == SUB)) return mode == 0 ? extended(o, size, r, er) : help(1);
      if (mode <= 1 && (o == OR || o == AND)) return o == OR && om != 4 ? help(2) : exchange(op, om, r, mode, er);
      if (o == CMP) {
        if (mode == 1) return compare_memory(size, r, er);
        o = XOR;
        if (mode == 0) {
          a.mov(4, RDX, G(r));
          a.alu(XOR, size, G(er), RDX);
          save_flags();
          return true;
        }
      }
      if (mode == 7 && er > 1) return only_step();
      return to_memory(o, mode, er, size, r, nullptr, from, 1);
    }
    if (mode == 1 && (size == 1 || o == AND || o == OR)) return only_step();
    if (mode == 7 && er == 4) {
      const uint32_t v = immediate(size);
      to_register(o, size, G(r), &v);
      return true;
    }
    if (mode == 7 && er > 4) return only_step();
    if (!source(mode, er, size)) return give_up(from, mode, er, size);
    to_register(o, size, G(r), nullptr);
    return true;
  }
  bool exchange(uint16_t op, int om, int r, int mode, int er) {
    if (om == 4) return help(1);  // ABCD, SBCD
    if ((op & 0xF000) != 0xC000 || (om == 6 && mode == 0)) return only_step();
    const Op x = G(om == 5 && mode == 1 ? 8 + r : r), y = G((mode << 3) + er);
    a.mov(4, RAX, x), a.mov(4, RDX, y), a.mov(4, y, RAX), a.mov(4, x, RDX);
    return true;
  }
  bool extended(Alu o, int size, int r, int er) {  // ADDX, SUBX
    a.mov(4, RDX, G(er));
    extend(o == ADD ? ADC : SBB, size, G(r), true);
    return true;
  }
  void extend(Alu o, int size, const Op& d, bool) {  // with X, and Z only goes away
    info.uses = info.sets = true;
    a.op(4, 0x0FBA, 4, mem(AT(x))), a.b(0);  // bt x, 0
    a.alu(o, size, d, RDX);
    save_x();
    if (live) {
      a.mov(1, RCX, mem(AT(ccr) + 1));
      a.b(0x9F), a.setcc(CC_O, reg(RAX));
      a.b(0x80), a.b(0xC9), a.b(0xBF);  // or cl, $bf
      a.b(0x20), a.b(0xCC);             // and ah, cl
      a.mov(2, mem(AT(ccr)), RAX);
    }
    host = kNone;
  }
  bool compare_memory(int size, int r, int er) {  // CMPM
    a.mov(4, RAX, G(8 + er));
    load(size);
    moved(3, er, size);
    undo[undos++] = {8 + er, -delta(er, size)};
    a.op(8, 0x89, RDX, mem(AT(tmp)));
    a.mov(4, RAX, G(8 + r));
    load(size);
    undos = 0;
    moved(3, r, size);
    a.alu(CMP, size, RDX, mem(AT(tmp)));
    save_flags();
    return true;
  }
  bool multiply(uint16_t op) {  // MULU.W, MULS.W
    const int r = (op >> 9) & 7, mode = (op >> 3) & 7, er = op & 7;
    const bool is_signed = (op & 0x100) != 0;
    if (mode == 1 || (mode == 7 && er > 4)) return only_step();
    uint8_t* const from = a.p;
    if (!source(mode, er, 2)) return give_up(from, mode, er, 2);
    if (is_signed) a.movsx(RDX, 2, reg(RDX)), a.movsx(RAX, 2, G(r));
    else a.movzx(RAX, 2, G(r));
    a.op(4, 0x0FAF, RDX, reg(RAX));
    a.mov(4, G(r), RDX);
    logic_flags(4, reg(RDX));
    host = live ? host : kNone;
    return true;
  }
  bool multiply_long(uint16_t op) {
    const int mode = (op >> 3) & 7, er = op & 7;
    if (mode == 1 || (mode == 7 && er > 4)) return only_step();
    uint8_t* const from = a.p;
    const uint16_t ext = next();
    if (!source(mode, er, 4)) return give_up(from, mode, er, 4, 2);
    const Op d = G((ext >> 12) & 7);
    if (ext & 0x400) {  // 64 bits in two registers
      a.mov(4, RAX, d);
      a.op(4, 0xF7, (ext & 0x800) ? 5 : 4, reg(RDX));
      a.mov(4, G(ext & 7), RDX);
      a.mov(4, d, RAX);
      host = kNone;
      info.sets = true;
      if (live) {
        a.shift(4, 8, reg(RDX), 32);
        a.alu(OR, 8, reg(RDX), RAX);
        a.test(8, reg(RDX), RDX), save_flags(true);
      }
      return true;
    }
    a.mov(4, RAX, d);
    if (ext & 0x800) a.op(4, 0x0FAF, RAX, reg(RDX));
    else a.op(4, 0xF7, 4, reg(RDX));
    a.setcc(CC_O, reg(RCX));
    a.mov(4, d, RAX);
    info.sets = true;
    if (live) {
      a.test(4, reg(RAX), RAX);
      a.b(0x9F);
      a.mov(1, RAX, reg(RCX));
      a.mov(2, mem(AT(ccr)), RAX);
    }
    host = kNone;
    return true;
  }

  bool immediate_group(uint16_t op) {  // $0
    const int mode = (op >> 3) & 7, r = op & 7, what = (op >> 9) & 7, sc = (op >> 6) & 3;
    if (op & 0x100) {
      if (mode == 1) return help(2);  // MOVEP
      return bit(op, sc, mode, r, (op >> 9) & 7, false);
    }
    if (what == 4) return bit(op, sc, mode, r, 0, true);
    if (sc == 3) {  // CMP2, CAS
      if (what == 7 || what == 5 || what == 6) return (op & 0x3F) == 0x3C ? help(3) : help_ea(mode, r, 1 << std::max(what - 5, 0), 2);
      return what < 3 ? help_ea(mode, r, 1 << what, 2) : only_step();
    }
    if (what == 7) return only_step();  // MOVES
    if (mode == 7 && r == 4) {
      if (sc == 0 && (what == 0 || what == 1 || what == 5)) return help(2);  // to CCR
      return only_step();
    }
    static constexpr Alu kOp[8] = {OR, AND, SUB, ADD, OR, XOR, CMP, CMP};
    const Alu o = kOp[what];
    const int size = 1 << sc;
    if (mode == 1 || (mode == 7 && r > (o == CMP ? 3 : 1))) return only_step();
    uint8_t* const from = a.p;
    const uint32_t v = immediate(size);
    const int before = words;
    if (mode == 0) return to_register(o, size, G(r), &v), true;
    if (o != CMP) return to_memory(o, mode, r, size, 0, &v, from, before);
    if (!source(mode, r, size)) return give_up(from, mode, r, size, before);
    a.alui(CMP, size, reg(RDX), v);
    save_flags();
    return true;
  }

  bool bit(uint16_t, int what, int mode, int r, int dn, bool number) {  // BTST BCHG BCLR BSET
    const int n = number ? next() & 0xFF : 0;
    const int before = words;
    static constexpr int kOp[4] = {4, 7, 6, 5};  // bt, btc, btr, bts
    if (mode == 1 || (mode == 7 && r > (what == 0 ? (number ? 3 : 4) : 1))) return only_step();
    if (mode == 7 && r == 4) return help(2);
    uint8_t* const from = a.p;
    const auto test_bit = [&](const Op& m, int mask) {
      if (number) {
        a.op(4, 0x0FBA, kOp[what], m), a.b(n & mask);
      } else {
        const int c = RCX;
        a.mov(4, c, G(dn));
        a.alui(AND, 4, reg(c), static_cast<uint32_t>(mask));
        static constexpr int kReg[4] = {0x0FA3, 0x0FBB, 0x0FB3, 0x0FAB};
        a.op(4, kReg[what], c, m);
      }
    };
    info.uses = true;  // the others stay
    if (mode == 0) {
      const Op m = G(r);
      if (m.mem && !number) {  // bt with a register can reach beyond the operand, but not after the mask
        test_bit(m, 31);
      } else {
        test_bit(m, 31);
      }
      bit_flag();
      return true;
    }
    if (!address(mode, r, 1)) return give_up(from - (number ? 0 : 0), mode, r, 1, before);
    page(1, what != 0);
    fetch(1);
    moved(mode, r, 1);
    if (what == 0) {
      test_bit(reg(RDX), 7);
      bit_flag();
      return true;
    }
    if (number) {
      test_bit(reg(RDX), 7);
      a.setcc(CC_AE, mem(AT(tmp)));
      store(1);
    } else {  // the number comes to ecx, where the page is
      a.op(8, 0x01, RAX, reg(RCX));  // add rcx, rax
      a.op(8, 0x89, RCX, mem(AT(tmp)));
      test_bit(reg(RDX), 7);
      a.op(8, 0x8B, RCX, mem(AT(tmp)));
      a.setcc(CC_AE, mem(AT(tmp)));
      a.b(0x88), a.b(0x11);  // mov [rcx], dl
    }
    a.mov(1, RCX, mem(AT(tmp)));
    bit_flag_cl();
    return true;
  }
  void bit_flag() {
    a.setcc(CC_AE, reg(RCX));
    bit_flag_cl();
  }
  void bit_flag_cl() {  // Z from cl, and nothing else
    if (live) {
      a.mov(1, RAX, mem(AT(ccr) + 1));
      a.b(0x24), a.b(0xBF);  // and al, $bf
      a.mov(1, RDX, reg(RCX));
      a.shift(4, 1, reg(RDX), 6);
      a.alu(OR, 1, RAX, reg(RDX));
      a.mov(1, mem(AT(ccr) + 1), RAX);
    }
    a.alui(CMP, 1, reg(RCX), 1);
    host = kOnlyZ;
  }

  bool quick(uint16_t op) {  // $5
    const int mode = (op >> 3) & 7, r = op & 7, sc = (op >> 6) & 3;
    if (sc == 3) {
      const int cc = (op >> 8) & 15;
      if (mode == 1) return count_down(cc, r);
      if (mode == 7 && r >= 2) return r <= 4 ? help(r == 2 ? 2 : r == 3 ? 3 : 1) : only_step();
      uint8_t* const from = a.p;
      if (cc < 2) {
        a.movi(4, reg(RDX), cc == 0 ? 0xFF : 0);
      } else {
        a.setcc(condition(cc), reg(RDX));
        a.op(1, 0xF6, 3, reg(RDX));  // neg dl
        host = kNone;
      }
      if (mode == 0) return a.mov(1, G(r), RDX), true;
      if (!address(mode, r, 1)) return give_up(from, mode, r, 1);
      page(1, true);
      moved(mode, r, 1);
      store(1);
      return true;
    }
    uint32_t n = (op >> 9) & 7;
    if (n == 0) n = 8;
    const Alu o = (op & 0x100) ? SUB : ADD;
    const int size = 1 << sc;
    if (mode == 1) {
      if (size == 1) return only_step();
      a.alui(o, 4, G(8 + r), n);
      host = kNone;
      return true;
    }
    if (mode == 7 && r > 1) return only_step();
    if (mode == 0) return to_register(o, size, G(r), &n), true;
    return to_memory(o, mode, r, size, 0, &n, a.p, 1);
  }
  bool count_down(int cc, int r) {  // DBcc
    const uint32_t base = pc + 2;
    const uint32_t target = base + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(next())));
    const uint32_t after = pc + 4;
    if (cc == 0) return go(after), true;
    if (cc != 1) go_if(condition(cc), after);
    a.alui(SUB, 2, G(r), 1);
    go_if(CC_AE, target);
    go(after);
    return true;
  }

  bool branch(uint16_t op) {  // $6
    const int cc = (op >> 8) & 15;
    const uint32_t base = pc + 2;
    uint32_t n = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(op)));
    if (n == 0) n = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(next())));
    else if (n == 0xFFFFFFFFu) n = next32();
    const uint32_t target = base + n, after = pc + static_cast<uint32_t>(words) * 2;
    if (cc == 1) {
      push_number(after);
    } else if (cc != 0) {
      go_if(condition(cc), target);
      go(after);
      return true;
    }
    go(target);
    return true;
  }
  void push_address() {  // where the next push goes, to eax, and its page
    a.lea(RAX, kHost[15], -1, 0, -4);
    page(4, true);
  }
  void push_number(uint32_t v) {
    push_address();
    const uint32_t s = (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24);
    a.guest(4, 0xC7, 0), a.d(s);
    a.mov(4, G(15), RAX);
  }

  bool various(uint16_t op) {  // $4
    const int mode = (op >> 3) & 7, r = op & 7, sc = (op >> 6) & 3;
    uint8_t* const from = a.p;
    if ((op & 0xF1C0) == 0x41C0) {  // LEA, EXTB
      if ((op & 0xFFF8) == 0x49C0) return a.movsx(RDX, 1, G(r)), a.mov(4, G(r), RDX), logic_flags(4, reg(RDX)), true;
      if (!control(mode, r)) return only_step();
      if (!address(mode, r, 4)) return give_up(from, mode, r, 4);
      a.mov(4, G(8 + ((op >> 9) & 7)), RAX);
      return true;
    }
    if ((op & 0xF140) == 0x4100) return mode == 1 || (op & 0xC0) == 0x40 ? only_step() : help_ea(mode, r, (op & 0x80) ? 2 : 4);  // CHK
    if ((op & 0xF900) == 0x4000 && sc != 3) {  // NEGX CLR NEG NOT
      const int what = (op >> 9) & 3, size = 1 << sc;
      if (mode == 1 || (mode == 7 && r > 1)) return only_step();
      if (mode == 0) {
        const Op d = G(r);
        if (what == 1) {
          a.movi(size, d, 0);
          const_flags(false, true);
        } else if (what == 2) {
          a.op(size, 0xF6 + (size != 1), 3, d, false, size == 1);
          save_x(), save_flags();
        } else if (what == 3) {
          a.op(size, 0xF6 + (size != 1), 2, d, false, size == 1);
          logic_flags(size, d);
        } else {
          a.mov(4, RDX, d);
          a.movi(size, d, 0);
          extend(SBB, size, d, true);
        }
        return true;
      }
      if (what == 0) return help_ea(mode, r, size);
      if (!address(mode, r, size)) return give_up(from, mode, r, size);
      page(size, true);
      if (what == 1) {
        moved(mode, r, size);
        a.guest(size, 0xC6 + (size != 1), 0);
        if (size == 1) a.b(0);
        else if (size == 2) a.b(0), a.b(0);
        else a.d(0);
        const_flags(false, true);
        return true;
      }
      fetch(size);
      moved(mode, r, size);
      a.op(size, 0xF6 + (size != 1), what == 2 ? 3 : 2, reg(RDX), false, size == 1);
      if (what == 2) save_x();
      else a.test(size, reg(RDX), RDX);
      store(size);
      save_flags();
      return true;
    }
    if ((op & 0xFFF8) == 0x4840) {  // SWAP
      a.shift(0, 4, G(r), 16);
      logic_flags(4, G(r));
      return true;
    }
    if ((op & 0xFFF8) == 0x4880) return a.movsx(RDX, 1, G(r)), a.mov(2, G(r), RDX), logic_flags(2, reg(RDX)), true;
    if ((op & 0xFFF8) == 0x48C0) return a.movsx(RDX, 2, G(r)), a.mov(4, G(r), RDX), logic_flags(4, reg(RDX)), true;
    if ((op & 0xFFC0) == 0x4840) {  // PEA
      if (!control(mode, r)) return only_step();
      if (!address(mode, r, 4)) return give_up(from, mode, r, 4);
      a.mov(4, RDX, reg(RAX));
      push_address();
      a.mov(4, G(15), RAX);
      store(4);
      return true;
    }
    if ((op & 0xFB80) == 0x4880) return many(op);
    if ((op & 0xFF00) == 0x4A00 && sc != 3) {  // TST
      const int size = 1 << sc;
      if ((mode == 1 && size == 1) || (mode == 7 && r > 4)) return only_step();
      if (mode <= 1) return logic_flags(size, G((mode << 3) + r)), true;
      if (!source(mode, r, size)) return give_up(from, mode, r, size);
      logic_flags(size, reg(RDX));
      return true;
    }
    if ((op & 0xFFC0) == 0x4C00) return multiply_long(op);
    if ((op & 0xFFC0) == 0x4C40) return divide_long(op);
    if ((op & 0xFFF8) == 0x4E50 || (op & 0xFFF8) == 0x4808) {  // LINK
      if (r == 7) return help((op & 0xFF00) == 0x4800 ? 3 : 2);
      const uint32_t n = (op & 0xFF00) == 0x4800 ? next32() : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(next())));
      push_address();
      a.mov(4, RDX, G(8 + r));
      store(4);
      a.mov(4, G(8 + r), RAX);
      a.lea(kHost[15], RAX, -1, 0, static_cast<int32_t>(n));
      return true;
    }
    if ((op & 0xFFF8) == 0x4E58) {  // UNLK
      if (r == 7) return help(1);
      a.mov(4, RAX, G(8 + r));
      load(4);
      a.lea(kHost[15], RAX, -1, 0, 4);
      a.mov(4, G(8 + r), RDX);
      return true;
    }
    if (op == 0x4E71) return true;  // NOP
    if (op == 0x4E75 || op == 0x4E74) {  // RTS, RTD
      const uint32_t n = op == 0x4E74 ? 4u + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(next()))) : 4u;
      a.mov(4, RAX, G(15));
      load(4);
      a.alui(ADD, 4, G(15), n);
      go_edx();
      return true;
    }
    if ((op & 0xFF80) == 0x4E80) {  // JSR, JMP
      if (!control(mode, r)) return only_step();
      const bool sub = (op & 0x40) == 0;
      if (mode == 7 && r <= 2) {
        const uint32_t at = pc + 2;
        const uint32_t target = r == 1 ? next32() : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(next()))) + (r == 2 ? at : 0);
        if (sub) push_number(pc + static_cast<uint32_t>(words) * 2);
        go(target);
        return true;
      }
      if (!address(mode, r, 4)) {
        rewind(from);
        return help(1 + ea_words(mode, r, 4, 1), true);
      }
      a.mov(4, RDX, reg(RAX));
      if (sub) push_number(pc + static_cast<uint32_t>(words) * 2);
      go_edx();
      return true;
    }
    if ((op & 0xFFC0) == 0x42C0 && mode != 1 && !(mode == 7 && r > 1)) return help_ea(mode, r, 2);  // MOVE from CCR
    if ((op & 0xFFC0) == 0x44C0 && mode != 1 && !(mode == 7 && r > 4)) return help_ea(mode, r, 2);  // MOVE to CCR
    if (((op & 0xFFC0) == 0x4800 || ((op & 0xFFC0) == 0x4AC0 && op != 0x4AFC)) && mode != 1 && !(mode == 7 && r > 1)) return help_ea(mode, r, 1);  // NBCD, TAS
    if (op == 0x4E7C || op == 0x4E7D) return quad();
    return only_step();
  }
  static bool control(int mode, int r) { return mode == 2 || mode == 5 || mode == 6 || (mode == 7 && r <= 3); }

  // ---- the 64-bit instructions of the 68060-64 ----

  void quad_get(int to, int r, int spare) {
    a.mov(4, to, mem(AT(hi) + r * 4));
    a.mov(4, spare, G(r));
    a.shift(4, 8, reg(to), 32);
    a.alu(OR, 8, reg(to), spare);
  }
  void quad_set(int r, int from) {  // loses the register and the flags
    a.mov(4, G(r), from);
    a.shift(5, 8, reg(from), 32);
    a.mov(4, mem(AT(hi) + r * 4), from);
    host = kNone;
  }
  void quad_result(int r, int from) {  // with N and Z
    info.sets = true;
    if (live) {
      if (from == RAX) a.op(8, 0x89, RAX, reg(RDX)), from = RDX;
      a.test(8, reg(from), from);
      save_flags(true);
    }
    quad_set(r, from);
  }
  // The address in rax can be above 4 GB. Afterwards the page is in rcx as usual.
  void quad_page(int size, bool write) {
    host = kNone;
    info.uses = true;  // where there is no RAM it becomes an exception, which keeps the flags
    a.op(8, 0x89, RAX, reg(RCX));
    a.shift(5, 8, reg(RCX), 32);
    a.b(0x74), a.b(0);  // jz low
    uint8_t* const low = a.p;
    a.op(8, 0x89, RAX, reg(RCX));
    a.alu(SUB, 8, RCX, mem(AT(quad_base)));
    a.alu(CMP, 8, RCX, mem(AT(quad_limit)));
    step_if(CC_AE);
    a.op(8, 0x8B, RCX, mem(AT(quad_way)));
    a.b(0xEB), a.b(0);  // jmp done
    uint8_t* const done = a.p;
    low[-1] = static_cast<uint8_t>(a.p - low);
    page(size, write);
    done[-1] = static_cast<uint8_t>(a.p - done);
  }
  void quad_access(int fn, int dn, int mode, int r) {  // LD64 and ST64
    const bool write = fn >= 8;
    const int size = write ? 1 << (fn - 8) : fn == 6 ? 8 : 1 << (fn % 3);
    if (write) quad_get(RDX, dn, RAX);
    quad_get(RAX, r, RCX);
    if (mode == 4) a.alui(SUB, 8, reg(RAX), static_cast<uint32_t>(size));
    quad_page(size, write);
    if (write) store(size);
    else fetch(size);
    if (mode != 2) {
      if (mode == 3) a.alui(ADD, 8, reg(RAX), static_cast<uint32_t>(size));
      quad_set(r, RAX);
    }
    if (write) return;
    if (fn >= 3 && fn < 5) a.op(8, fn == 3 ? 0x0FBE : 0x0FBF, RDX, reg(RDX));
    if (fn == 5) a.op(8, 0x63, RDX, reg(RDX));
    quad_result(dn, RDX);
  }

  bool quad() {
    if (!jit.cpu_.ext64_present()) return only_step();
    uint8_t* const from = a.p;
    const uint16_t ext = next();
    const int fn = ext >> 12, dn = (ext >> 9) & 7, page_ = (ext >> 6) & 7, mode = (ext >> 3) & 7, r = ext & 7;
    if (page_ == 7) return only_step();  // its MMU
    const bool ea = (page_ == 0 && fn <= 7) || page_ == 1;
    if (ea && (mode == 1 || (mode == 7 && r > (page_ == 0 && fn == 6 ? 1 : 4)))) return only_step();
    const auto source64 = [&] {  // to rdx
      if (mode == 0) return quad_get(RDX, r, RAX), true;
      if (mode == 7 && r == 4) {
        const uint64_t hi = next32();
        return a.movq(RDX, hi << 32 | next32()), true;
      }
      if (!address(mode, r, 8)) return false;
      load(8);
      moved(mode, r, 8);
      return true;
    };
    const auto helped = [&] {
      rewind(from);
      return ea ? help_ea(mode, r, 8, 2) : help(2);
    };
    if (page_ == 0) {
      if (fn == 6) {  // MOVE.Q Dn,<ea>
        if (mode == 0) return only_step();
        if (!address(mode, r, 8)) return helped();
        page(8, true);
        a.mov(4, RDX, mem(AT(hi) + dn * 4)), a.bswap(RDX), a.guest(4, 0x89, RDX);
        a.mov(4, RDX, G(dn)), a.bswap(RDX), a.guest(4, 0x89, RDX, 4);
        moved(mode, r, 8);
        return true;
      }
      if (fn <= 7) {
        if (!source64()) return helped();
        if (fn == 0) return quad_result(dn, RDX), true;
        quad_get(RAX, dn, RCX);
        static constexpr Alu kOp[6] = {ADD, ADD, SUB, AND, OR, XOR};
        if (fn == 7) a.op(8, 0x0FAF, RAX, reg(RDX));
        else a.alu(kOp[fn], 8, RAX, reg(RDX));
        quad_result(dn, RAX);
        return true;
      }
      if (fn == 0xB) return help(2, true);  // COPY64 can go on after an interrupt
      if (mode != 0 || fn > 0xD || fn == 0xA) return help(2);
      if (fn == 8) return quad_access(6, dn, 2, r), true;
      if (fn == 9) return quad_access(11, dn, 2, r), true;
      if (fn == 0xC) {  // PACK64
        a.mov(4, RDX, G(r));
        a.mov(4, mem(AT(hi) + dn * 4), RDX);
        if (live) quad_get(RDX, dn, RAX);
        host = kNone;
        info.sets = true;
        if (live) a.test(8, reg(RDX), RDX), save_flags(true);
        return true;
      }
      a.mov(4, RDX, mem(AT(hi) + dn * 4));  // UNPACK64
      a.mov(4, G(r), RDX);
      host = kNone;
      info.sets = true;
      if (live) a.test(8, reg(RDX), RDX), save_flags(true);
      return true;
    }
    if (page_ == 1) {
      if (fn == 0xB && dn != 0) return only_step();
      if (fn > 6 && fn != 0xB) return fn > 0xB ? only_step() : helped();  // division
      if (!source64()) return helped();
      if (fn == 0xB) {  // TST.Q
        host = kNone;
        info.sets = true;
        if (live) a.test(8, reg(RDX), RDX), save_flags(true);
        return true;
      }
      quad_get(RAX, dn, RCX);
      if (fn == 5 || fn == 6) {  // MULHU, MULHS
        a.op(8, 0xF7, fn == 5 ? 4 : 5, reg(RDX));
        quad_result(dn, RDX);
      } else if (fn == 1 || fn == 2) {
        a.op(8, 0x89, RAX, mem(AT(tmp)));
        extend(fn == 1 ? ADC : SBB, 8, mem(AT(tmp)), true);
        a.op(8, 0x8B, RDX, mem(AT(tmp)));
        quad_set(dn, RDX);
      } else {
        a.alu(fn == 3 ? ADD : fn == 4 ? SUB : CMP, 8, RAX, reg(RDX));
        if (fn != 0) save_x(), a.op(8, 0x89, RAX, reg(RDX));
        save_flags();
        if (fn != 0) quad_set(dn, RDX);
      }
      return true;
    }
    if (page_ == 2 || page_ == 3) {
      if (page_ == 3 && (mode != 0 || fn > 2)) return help(2);
      if (fn > 7) return help(2);
      const int n = ext & 63;
      if (fn == 7) {
        a.movi(4, G(dn), static_cast<uint32_t>(n)), a.movi(4, mem(AT(hi) + dn * 4), 0);
        const_flags(false, n == 0);
        return true;
      }
      quad_get(RDX, dn, RAX);
      static constexpr int kKind[5] = {4, 5, 7, 0, 1};
      if (page_ == 3) {
        a.mov(4, RCX, G(r));
        a.alui(AND, 4, reg(RCX), 63);
        a.b(0x74), a.b(0);  // jz none
        uint8_t* const none = a.p;
        a.shift_cl(kKind[fn], 8, reg(RDX));
        a.setcc(CC_B, reg(RCX));
        a.mov(1, mem(AT(x)), RCX);
        none[-1] = static_cast<uint8_t>(a.p - none);
        host = kNone;
        info.sets = true;
        if (live) rotate_flags(8, reg(RDX));
        quad_set(dn, RDX);
        return true;
      }
      if (fn == 5 || fn == 6) {
        a.alui(fn == 5 ? ADD : SUB, 8, reg(RDX), static_cast<uint32_t>(n));
        quad_result(dn, RDX);
      } else if (n == 0) {
        quad_result(dn, RDX);
      } else {
        a.shift(kKind[fn], 8, reg(RDX), n);
        info.sets = true;
        if (fn <= 2) save_x(), save_flags(true);
        else if (live) a.setcc(CC_B, reg(RCX)), rotate_flags(8, reg(RDX));
        quad_set(dn, RDX);
      }
      return true;
    }
    if (page_ == 4) {
      if (mode != 0 || fn > 0xB) return only_step();
      if (fn == 2 || (fn >= 8 && fn <= 10)) return help(2);
      quad_get(RDX, r, RAX);
      switch (fn) {
        case 0:
          a.op(8, 0xF7, 3, reg(RDX));
          save_x(), save_flags();
          quad_set(dn, RDX);
          return true;
        case 1: a.op(8, 0xF7, 2, reg(RDX)); break;
        case 3: a.op(8, 0x63, RDX, reg(RDX)); break;
        case 4: a.mov(4, RDX, reg(RDX)); break;
        case 5: a.op(8, 0x0FBF, RDX, reg(RDX)); break;
        case 6: a.op(8, 0x0FBE, RDX, reg(RDX)); break;
        case 7: a.bswap(RDX, true); break;
        default:  // EXG.Q
          quad_get(RAX, dn, RCX);
          quad_set(r, RAX);
          quad_set(dn, RDX);
          return true;
      }
      quad_result(dn, RDX);
      return true;
    }
    if (page_ == 5) {
      if (fn == 7) return help(2);
      if (fn > 0xB) return dn != 0 ? only_step() : help(2);
      if (mode < 2 || mode > 4) return only_step();
      quad_access(fn, dn, mode, r);
      return true;
    }
    if (mode != 0) return only_step();  // MOVcc.Q
    const int cc = fn == 0 ? -1 : fn == 1 ? -2 : condition(fn);
    if (cc == -2) return true;
    uint8_t* skip = nullptr;
    if (cc >= 0) a.b(0x70 | (cc ^ 1)), a.b(0), skip = a.p;
    a.mov(4, RAX, G(r)), a.mov(4, RDX, mem(AT(hi) + r * 4));
    a.mov(4, G(dn), RAX), a.mov(4, mem(AT(hi) + dn * 4), RDX);
    if (skip) skip[-1] = static_cast<uint8_t>(a.p - skip);
    return true;
  }

  // ---- division and bit fields ----

  void undo_source(int mode, int r, int size) {  // from here on the interpreter may still have to do it
    if (mode == 3) undo[undos++] = {8 + r, -delta(r, size)};
    if (mode == 4) undo[undos++] = {8 + r, delta(r, size)};
  }
  bool divide(uint16_t op) {  // DIVU.W, DIVS.W
    const int dn = (op >> 9) & 7, mode = (op >> 3) & 7, er = op & 7;
    const bool is_signed = (op & 0x100) != 0;
    if (mode == 1 || (mode == 7 && er > 4)) return only_step();
    uint8_t* const from = a.p;
    if (!source(mode, er, 2)) return give_up(from, mode, er, 2);
    info.uses = true;  // by zero, or when the result does not fit, it is for the interpreter
    host = kNone;
    undo_source(mode, er, 2);
    const Op d = G(dn);
    if (is_signed) a.movsx(RCX, 2, reg(RDX));
    else a.mov(4, RCX, reg(RDX));
    a.test(4, reg(RCX), RCX);
    step_if(CC_E);
    a.mov(4, RAX, d);
    if (is_signed) {
      a.alui(CMP, 4, reg(RCX), 0xFFFFFFFFu);
      step_if(CC_E);
      a.b(0x99);  // cdq
      a.op(4, 0xF7, 7, reg(RCX));
      a.movsx(RCX, 2, reg(RAX));
      a.alu(CMP, 4, RCX, reg(RAX));
      step_if(CC_NE);
    } else {
      a.movi(4, reg(RDX), 0);
      a.op(4, 0xF7, 6, reg(RCX));
      a.alui(CMP, 4, reg(RAX), 0xFFFF);
      step_if(CC_A);
    }
    undos = 0;
    a.shift(4, 4, reg(RDX), 16);
    a.movzx(RCX, 2, reg(RAX));
    a.alu(OR, 4, reg(RDX), RCX);
    a.mov(4, d, RDX);
    logic_flags(2, reg(RCX));
    return true;
  }
  bool divide_long(uint16_t op) {
    const int mode = (op >> 3) & 7, er = op & 7;
    if (mode == 1 || (mode == 7 && er > 4)) return only_step();
    uint8_t* const from = a.p;
    const uint16_t ext = next();
    const bool is_signed = (ext & 0x800) != 0, wide = (ext & 0x400) != 0;
    if (is_signed && wide) return help_ea(mode, er, 4, 2);
    if (!source(mode, er, 4)) return give_up(from, mode, er, 4, 2);
    info.uses = true;
    host = kNone;
    undo_source(mode, er, 4);
    const int q = (ext >> 12) & 7, rest = ext & 7;
    a.mov(4, RCX, reg(RDX));
    a.test(4, reg(RCX), RCX);
    step_if(CC_E);
    if (is_signed) {
      a.alui(CMP, 4, reg(RCX), 0xFFFFFFFFu);
      step_if(CC_E);
      a.mov(4, RAX, G(q));
      a.b(0x99);
      a.op(4, 0xF7, 7, reg(RCX));
    } else {
      if (wide) {
        a.mov(4, RDX, G(rest));
        a.alu(CMP, 4, RDX, reg(RCX));
        step_if(CC_AE);
      } else {
        a.movi(4, reg(RDX), 0);
      }
      a.mov(4, RAX, G(q));
      a.op(4, 0xF7, 6, reg(RCX));
    }
    undos = 0;
    if (rest != q) a.mov(4, G(rest), RDX);
    a.mov(4, G(q), RAX);
    logic_flags(4, reg(RAX));
    return true;
  }
  bool bit_field(uint16_t op) {
    const int what = (op >> 8) & 7, mode = (op >> 3) & 7, r = op & 7;
    const bool writes = what == 2 || what == 4 || what == 6 || what == 7;
    if (mode == 1 || mode == 3 || mode == 4 || (mode == 7 && r > (writes ? 1 : 3))) return only_step();
    uint8_t* const from = a.p;
    const uint16_t ext = next();
    const int offset = (ext >> 6) & 31, width = (ext & 31) ? ext & 31 : 32, out = 32 - width, shift = mode == 0 ? offset : offset & 7;
    if (what == 5 || (ext & 0x820) || (mode != 0 && shift + width > 32)) return help_ea(mode, r, 4, 2);
    const Op d = G(r), n = G((ext >> 12) & 7);
    const uint32_t mask = 0xFFFFFFFFu >> shift & (shift + width >= 32 ? 0xFFFFFFFFu : ~(0xFFFFFFFFu >> (shift + width)));
    const uint32_t round = shift + width > 32 ? ~(0xFFFFFFFFu >> (shift + width - 32)) : 0;  // in a register it goes on at bit 31
    const uint32_t all = shift + width > 32 ? (0xFFFFFFFFu >> shift) | round : mask;
    if (mode == 0) {
      a.mov(4, RDX, d);
      host = kNone;
    } else {
      if (!address(mode, r, 1)) return give_up(from, mode, r, 4, 2);
      if (offset >> 3) a.alui(ADD, 4, reg(RAX), static_cast<uint32_t>(offset >> 3));
      page(4, writes);
      fetch(4);
    }
    if (what == 7) {  // BFINS
      a.op(8, 0x89, RCX, mem(AT(tmp)));
      a.mov(4, RCX, n);
      if (out) a.shift(4, 4, reg(RCX), out);
      if (live) {
        a.op(8, 0x89, RAX, mem(AT(fres2)));
        a.test(4, reg(RCX), RCX), save_flags(true);
        a.op(8, 0x8B, RAX, mem(AT(fres2)));
      }
      info.sets = true;
      if (shift) a.shift(1, 4, reg(RCX), shift);
      a.alui(AND, 4, reg(RDX), ~all);
      a.alu(OR, 4, RDX, reg(RCX));
      a.op(8, 0x8B, RCX, mem(AT(tmp)));
      if (mode == 0) a.mov(4, d, RDX);
      else store(4);
      host = kNone;
      return true;
    }
    if (writes) {
      const Alu o = what == 2 ? XOR : what == 4 ? AND : OR;
      const uint32_t v = what == 4 ? ~all : all;
      if (mode == 0) {
        a.alui(o, 4, d, v);
      } else {  // the value is needed once more, for the flags
        a.mov(4, mem(AT(tmp)), RDX);
        a.alui(o, 4, reg(RDX), v);
        store(4);
        a.mov(4, RDX, mem(AT(tmp)));
      }
    }
    if (shift) a.shift(0, 4, reg(RDX), shift);
    host = kNone;
    info.sets = true;
    if (what == 1) {
      if (live) a.mov(4, RCX, reg(RDX));
      if (out) a.shift(5, 4, reg(RDX), out);
      a.mov(4, n, RDX);
      if (live) {
        if (out) a.shift(7, 4, reg(RCX), out);
        a.test(4, reg(RCX), RCX), save_flags(true);
      }
      return true;
    }
    if (out) a.shift(7, 4, reg(RDX), out);
    if (what == 3) a.mov(4, n, RDX);
    if (live) a.test(4, reg(RDX), RDX), save_flags(true);
    return true;
  }

  bool many(uint16_t op) {  // MOVEM
    const int mode = (op >> 3) & 7, r = op & 7;
    const bool load_them = (op & 0x400) != 0;
    const int size = (op & 0x40) ? 4 : 2;
    if (mode < 2 || (mode == 7 && r > (load_them ? 3 : 1)) || (load_them ? mode == 4 : mode == 3)) return only_step();
    uint8_t* const from = a.p;
    const uint16_t list = next();
    int n = 0;
    for (int i = 0; i < 16; ++i) n += (list >> i) & 1;
    if (n == 0) return help_ea(mode, r, size, 2);
    const bool base_in = mode == 4 && ((list >> (15 - (8 + r))) & 1) != 0;
    if (base_in) return help_ea(mode, r, size, 2);
    if (mode == 4) {
      const Op an = G(8 + r);
      a.mov(4, RAX, an), a.alui(SUB, 4, reg(RAX), static_cast<uint32_t>(n * size));
      host = kNone;
    } else if (!address(mode, r, size)) {
      return give_up(from, mode, r, size, 2);
    }
    page(n * size, !load_them);
    int at = 0;
    for (int i = 0; i < 16; ++i) {
      const int g = mode == 4 ? i : i;
      const bool in = mode == 4 ? ((list >> (15 - g)) & 1) != 0 : ((list >> g) & 1) != 0;
      if (!in) continue;
      const Op m = G(g);
      if (!load_them) {
        a.mov(4, RDX, m);
        if (size == 2) a.swap2();
        else a.bswap(RDX);
        a.guest(size, 0x89, RDX, at);
      } else if (size == 2) {
        a.guest(4, 0x0FB7, RDX, at), a.swap2(), a.movsx(RDX, 2, reg(RDX));
        a.mov(4, m, RDX);
      } else if (!m.mem) {
        a.guest(4, 0x8B, m.reg, at), a.bswap(m.reg);
      } else {
        a.guest(4, 0x8B, RDX, at), a.bswap(RDX), a.mov(4, m, RDX);
      }
      at += size;
    }
    if (mode == 3) a.lea(RAX, RAX, -1, 0, n * size);
    if (mode == 3 || mode == 4) a.mov(4, G(8 + r), RAX);
    return true;
  }

  bool shift(uint16_t op) {  // $E
    const int mode = (op >> 3) & 7, r = op & 7, sc = (op >> 6) & 3;
    if (sc == 3) {
      if (op & 0x800) return bit_field(op);
      if (mode < 2 || (mode == 7 && r > 1)) return only_step();
      return help_ea(mode, r, 2);
    }
    const int kind = (op >> 3) & 3, size = 1 << sc, bits = size * 8;
    const bool left = (op & 0x100) != 0;
    const Op d = G(r);
    if (kind == 2) return help(1);  // ROXL, ROXR
    int n = (op >> 9) & 7;
    static constexpr int kKind[4][2] = {{7, 4}, {5, 4}, {0, 0}, {1, 0}};
    if (!(op & 0x20)) {
      if (n == 0) n = 8;
      if (n >= bits && kind != 3) return help(1);
      if (kind == 3) {
        a.shift(kKind[3][left], size, d, n);
        info.sets = true;
        if (live) {
          a.setcc(CC_B, reg(RCX));
          rotate_flags(size, d);
        }
        host = kNone;
        return true;
      }
      const bool may_overflow = kind == 0 && left;
      if (may_overflow && live) {  // V: the sign changed on the way
        if (size == 4) a.mov(4, RCX, d);
        else a.movsx(RCX, size, d);
        a.shift(7, 4, reg(RCX), bits - 1 - n);
        a.alui(ADD, 4, reg(RCX), 1);
        a.alui(CMP, 4, reg(RCX), 1);
        a.setcc(CC_A, reg(RCX));
      }
      a.shift(kKind[kind][left], size, d, n);
      save_x();
      info.sets = true;
      if (may_overflow && live) {
        a.b(0x9F);
        a.b(0x88), a.b(0xC8);  // mov al, cl
        a.mov(2, mem(AT(ccr)), RAX);
        host = kNoV;
      } else {
        save_flags(true);
      }
      return true;
    }
    if (kind == 3) {  // ROL, ROR by a register
      if (n == r) return help(1);
      a.mov(4, RCX, G(n));
      a.alui(AND, 4, reg(RCX), 63);
      a.mov(4, mem(AT(tmp)), RCX);
      a.shift_cl(kKind[3][left], size, d);  // by the count modulo 32, which is the same
      info.sets = true;
      if (live) {
        // C is the bit that went around last, or 0 when the count is 0
        a.mov(4, RDX, d);
        if (!left) a.shift(5, 4, reg(RDX), bits - 1);
        a.alui(AND, 4, reg(RDX), 1);
        a.alui(CMP, 4, mem(AT(tmp)), 0);
        a.setcc(CC_NE, reg(RCX));
        a.alu(AND, 1, RCX, reg(RDX));
        rotate_flags(size, d);
      }
      host = kNone;
      return true;
    }
    const bool arithmetic_left = kind == 0 && left;
    a.mov(4, RCX, G(n));
    a.alui(AND, 4, reg(RCX), 63);
    if (arithmetic_left && live) {  // V: what goes out, and the sign that stays, are not all the same
      if (size == 4) a.op(8, 0x63, RDX, d);
      else a.movsx(RDX, size, d), a.op(8, 0x63, RDX, reg(RDX));
      a.op(8, 0x89, RDX, reg(RAX));
      a.shift(4, 8, reg(RDX), 64 - bits);  // the value at the top
      a.shift(4, 8, reg(RAX), 64 - bits);
      a.shift_cl(4, 8, reg(RAX));
      a.shift_cl(7, 8, reg(RAX));
      a.alu(CMP, 8, RAX, reg(RDX));
      a.setcc(CC_NE, mem(AT(tmp)));
      // From the width of the operand on, every bit goes out.
    }
    if (kind == 0 && !left) {
      if (size == 4) a.op(8, 0x63, RDX, d);  // movsxd
      else a.movsx(RDX, size, d), a.op(8, 0x63, RDX, reg(RDX));
    } else if (size == 4) {
      a.mov(4, RDX, d);
    } else {
      a.movzx(RDX, size, d);
    }
    if (!left) a.op(8, 0x01, RDX, reg(RDX));  // one place for the bit that goes out
    a.shift_cl(left ? 4 : kind == 0 ? 7 : 5, 8, reg(RDX));
    a.mov(4, RAX, reg(RCX));                   // the count
    if (left) a.op(8, 0x0FBA, 4, reg(RDX)), a.b(bits);
    else a.op(4, 0x0FBA, 4, reg(RDX)), a.b(0);
    a.setcc(CC_B, reg(RCX));
    if (!left) a.op(8, 0xD1, 7, reg(RDX));
    a.mov(size, d, RDX);
    a.op(4, 0x85, RAX, reg(RAX));
    a.b(0x74), a.b(0);  // jz: X stays
    uint8_t* const skip = a.p;
    a.mov(1, mem(AT(x)), RCX);
    skip[-1] = static_cast<uint8_t>(a.p - skip);
    info.sets = true;
    if (live) rotate_flags(size, reg(RDX));
    if (live && arithmetic_left) a.mov(1, RAX, mem(AT(tmp))), a.mov(1, mem(AT(ccr)), RAX);
    host = kNone;
    return true;
  }
  void rotate_flags(int size, const Op& m) {  // N and Z of a value, C from cl, V clear
    if (m.mem) a.alui(CMP, size, m, 0);
    else a.test(size, m, m.reg);
    a.b(0x9F);
    a.b(0xB0), a.b(0);
    a.b(0x08), a.b(0xCC);  // or ah, cl
    a.mov(2, mem(AT(ccr)), RAX);
  }

  // ---- FPU ----

  bool line_f(uint16_t op) {
    const int id = (op >> 9) & 7;
    if (id == 3) return (op & 0xFFF8) == 0xF620 ? help(2) : (op & 0xFFE0) == 0xF600 ? help(3) : only_step();  // MOVE16
    if (id != 1 || !fpu) return only_step();
    const int type = (op >> 6) & 7, mode = (op >> 3) & 7, r = op & 7;
    if (type == 2 || type == 3) return fpu_branch(op, type == 3);
    if (type == 1) {  // FDBcc, FTRAPcc, FScc
      if (mode == 1) return help(3);
      if (mode == 7 && r >= 2) return r <= 4 ? help(r == 2 ? 3 : r == 3 ? 4 : 2) : only_step();
      return help_ea(mode, r, 1, 2);
    }
    if (type != 0) return only_step();
    uint8_t* const from = a.p;
    const uint16_t cmd = next();
    const int cls = cmd >> 13;
    if (cls == 1) return only_step();
    if (cls == 4 || cls == 5) {
      const int which = (cmd >> 10) & 7;
      const bool immediate_ = cls == 4 && mode == 7 && r == 4;
      if ((mode == 0 || immediate_) && (which == 4 || which == 1)) {
        a.movi(4, mem(AT(fpiar)), pc);
        a.movi(1, mem(AT(fused)), 1);
        const Op c = mem(which == 4 ? AT(fpcr) : AT(fpiar));
        if (immediate_) a.movi(4, c, next32());
        else if (cls == 4) a.mov(4, RDX, G(r)), a.mov(4, c, RDX);
        else a.mov(4, RDX, c), a.mov(4, G(r), RDX);
        return true;
      }
    }
    if (cls >= 6 && !(cmd & 0x800)) return fpu_many(from, cmd, cls == 7, mode, r);
    if (cls >= 4) {  // the rest of FMOVEM, FMOVE to and from the control registers
      if (mode < 2 && cls >= 6) return only_step();
      if (mode == 7 && r == 4) {
        int n = 0;
        for (int i = 10; i < 13; ++i) n += (cmd >> i) & 1;
        return cls == 4 && n <= 1 ? help(4) : only_step();
      }
      return help_ea(mode, r, 4, 2);
    }
    static constexpr int kSize[8] = {4, 4, 12, 12, 2, 8, 1, 0};
    const int fmt = (cmd >> 10) & 7, size = kSize[fmt];
    if (cls == 3) return fpu_store(from, cmd, fmt, size, mode, r);
    const bool constant = cls == 2 && fmt == 7;
    int fop = cmd & 0x7F;
    const bool single = (fop & 0x44) == 0x40;
    if (fop & 0x40) fop = (fop & 0x3B) == 1 ? 4 : fop & 0x3B;
    const int words_here = cls == 2 && !constant ? 2 + ea_words(mode, r, size, 2) : 2;
    if (cls == 2 && !constant && ((mode == 1) || (mode == 0 && size > 4) || (mode == 7 && r > 4))) return only_step();
    const bool easy = !constant && (cls == 0 || fmt != 3) && (fop == 0 || (fop == 1 && has_sse41()) || fop == 4 || fop == 0x18 || fop == 0x1A || fop == 0x20 || (fop >= 0x22 && fop <= 0x24) || fop == 0x27 || fop == 0x28 || fop == 0x38 || fop == 0x3A || (fop == 3 && has_sse41()));
    if (!easy) return help(words_here);
    if (cls == 0) {
      a.sse(0xF2, 0x10, 0, F(fmt));
    } else if (!fpu_load(fmt, size, mode, r)) {
      rewind(from);
      return help(words_here);
    }
    host = kNone;
    if (cls == 2) undo_source(mode, r, size);
    const int dn = (cmd >> 7) & 7;
    bool keep = true;
    switch (fop) {
      case 0x00: break;
      case 0x01:
        a.op(1, 0xF6, 0, mem(AT(fpcr))), a.b(0x30);
        step_if(CC_NE);
        a.b(0x66), a.b(0x0F), a.b(0x3A), a.b(0x0B), a.b(0xC0), a.b(0);
        break;
      case 0x03: a.b(0x66), a.b(0x0F), a.b(0x3A), a.b(0x0B), a.b(0xC0), a.b(3); break;  // roundsd
      case 0x04: a.sse(0xF2, 0x51, 0, reg(0)); break;
      case 0x18: a.sse(0x66, 0x7E, 0, reg(RDX), true), a.op(8, 0x0FBA, 6, reg(RDX)), a.b(63), a.sse(0x66, 0x6E, 0, reg(RDX), true); break;  // btr
      case 0x1A: a.sse(0x66, 0x7E, 0, reg(RDX), true), a.op(8, 0x0FBA, 7, reg(RDX)), a.b(63), a.sse(0x66, 0x6E, 0, reg(RDX), true); break;  // btc
      case 0x3A: keep = false; break;
      default: {
        const int code = fop == 0x20 || fop == 0x24 ? 0x5E : fop == 0x22 ? 0x58 : fop == 0x23 || fop == 0x27 ? 0x59 : 0x5C;
        a.sse(0xF2, 0x10, 1, F(dn));
        a.sse(0xF2, code, 1, reg(0));
        a.sse(0xF2, 0x10, 0, reg(1));
        keep = fop != 0x38;
      }
    }
    if (single) a.sse(0xF2, 0x5A, 0, reg(0)), a.sse(0xF3, 0x5A, 0, reg(0));
    if (keep) a.sse(0xF2, 0x11, 0, F(dn));
    a.sse(0xF2, 0x11, 0, mem(AT(fres)));
    a.movi(2, mem(AT(fset)), 0x0101);  // fset and fused
    a.movi(4, mem(AT(fpiar)), pc);
    return true;
  }
  // A number of 96 bits at [rcx + rax + at], to rdx. Zero, and what a double can hold exactly.
  void extended_load(int at) {
    // rcx + rax becomes one register, so that the others are free
    a.guest(4, 0x0FB7, RDX, at), a.swap2(), a.movzx(RDX, 2, reg(RDX));
    a.mov(4, mem(AT(tmp)), RDX);
    a.alui(AND, 4, reg(RDX), 0x7FFF);
    a.alui(SUB, 4, reg(RDX), 16383 - 1023);
    a.mov(4, mem(AT(tmp) + 4), RDX);
    a.alui(SUB, 4, reg(RDX), 1);
    a.alui(CMP, 4, reg(RDX), 2046);
    a.b(0x73), a.b(0);  // jae: not an ordinary one
    uint8_t* const odd = a.p;
    a.guest(8, 0x8B, RDX, at + 4), a.bswap(RDX, true);
    a.op(4, 0xF7, 0, reg(RDX)), a.d(0x7FF);
    step_if(CC_NE);
    a.shift(4, 8, reg(RDX), 1);  // the first 1 goes away, and has to be there
    step_if(CC_AE);
    a.shift(5, 8, reg(RDX), 12);
    a.op(8, 0x89, RDX, mem(AT(fres2)));
    a.mov(4, RDX, mem(AT(tmp) + 4));
    a.shift(4, 8, reg(RDX), 52);
    a.alu(OR, 8, RDX, mem(AT(fres2)));
    a.b(0xEB), a.b(0);
    uint8_t* const sign = a.p;
    odd[-1] = static_cast<uint8_t>(a.p - odd);
    a.op(4, 0xF7, 0, mem(AT(tmp))), a.d(0x7FFF);
    step_if(CC_NE);
    a.guest(8, 0x8B, RDX, at + 4);
    a.test(8, reg(RDX), RDX);
    step_if(CC_NE);
    sign[-1] = static_cast<uint8_t>(a.p - sign);
    a.op(4, 0xF7, 0, mem(AT(tmp))), a.d(0x8000);
    a.b(0x74), a.b(5);
    a.op(8, 0x0FBA, 5, reg(RDX)), a.b(63);  // bts: 5 bytes
  }
  // rdx, a double, as 96 bits
  void extended_store(int at) {
    a.op(8, 0x89, RDX, mem(AT(tmp)));
    a.shift(5, 8, reg(RDX), 52);
    a.mov(4, mem(AT(fres2)), RDX);
    a.alui(AND, 4, reg(RDX), 0x7FF);
    a.b(0x74), a.b(0);  // zero, or very small
    uint8_t* const small = a.p;
    a.alui(CMP, 4, reg(RDX), 0x7FF);
    step_if(CC_E);
    a.alui(ADD, 4, reg(RDX), 16383 - 1023);
    a.op(4, 0xF7, 0, mem(AT(fres2))), a.d(0x800);
    a.b(0x74), a.b(0);
    uint8_t* const plus = a.p;
    a.alui(OR, 4, reg(RDX), 0x8000);
    plus[-1] = static_cast<uint8_t>(a.p - plus);
    a.shift(4, 4, reg(RDX), 16);
    a.bswap(RDX), a.guest(4, 0x89, RDX, at);
    a.op(8, 0x8B, RDX, mem(AT(tmp)));
    a.shift(4, 8, reg(RDX), 11);
    a.op(8, 0x0FBA, 5, reg(RDX)), a.b(63);
    a.b(0xEB), a.b(0);
    uint8_t* const last = a.p;
    small[-1] = static_cast<uint8_t>(a.p - small);
    a.op(8, 0x8B, RDX, mem(AT(tmp)));
    a.shift(4, 8, reg(RDX), 1);
    a.test(8, reg(RDX), RDX);
    step_if(CC_NE);
    a.mov(4, RDX, mem(AT(fres2)));
    a.shift(4, 4, reg(RDX), 20);
    a.bswap(RDX), a.guest(4, 0x89, RDX, at);
    a.movi(4, reg(RDX), 0);
    last[-1] = static_cast<uint8_t>(a.p - last);
    a.bswap(RDX, true), a.guest(8, 0x89, RDX, at + 4);
  }
  bool fpu_many(const uint8_t* from, uint16_t cmd, bool write, int mode, int r) {  // FMOVEM
    if (mode < 2 || (mode == 7 && r > (write ? 1 : 3))) return only_step();
    int order[8], n = 0;
    for (int i = 0; i < 8; ++i) {
      if (mode == 4 && write) {
        if (cmd & ((cmd & 0x1000) ? 0x80 >> i : 1 << i)) order[n++] = i;
      } else if (cmd & (0x80 >> i)) {
        order[n++] = i;
      }
    }
    if (n == 0 || (mode == 4 && !write) || (mode == 3 && write)) return help_ea(mode, r, 4, 2);
    if (mode == 4) {
      host = kNone;
      a.mov(4, RAX, G(8 + r)), a.alui(SUB, 4, reg(RAX), static_cast<uint32_t>(n * 12));
    } else if (!address(mode, r, 4)) {
      rewind(from);
      return help_ea(mode, r, 4, 2);
    }
    page(n * 12, write);
    for (int i = 0; i < n; ++i) {
      if (write) a.op(8, 0x8B, RDX, F(order[i])), extended_store(i * 12);
      else extended_load(i * 12), a.op(8, 0x89, RDX, F(order[i]));
    }
    if (mode == 3) a.alui(ADD, 4, reg(RAX), static_cast<uint32_t>(n * 12));
    if (mode == 3 || mode == 4) a.mov(4, G(8 + r), RAX);
    a.movi(1, mem(AT(fused)), 1);
    a.movi(4, mem(AT(fpiar)), pc);
    return true;
  }

  bool fpu_load(int fmt, int size, int mode, int r) {  // to xmm0
    if (fmt == 2) {
      if (mode < 2 || (mode == 7 && r == 4) || !address(mode, r, size)) return false;
      page(12, false);
      extended_load(0);
      moved(mode, r, size);
      a.sse(0x66, 0x6E, 0, reg(RDX), true);
      return true;
    }
    if (mode == 7 && r == 4) {
      if (size == 8) {
        const uint64_t hi = next32();
        a.movq(RDX, hi << 32 | next32());
      } else {
        a.movi(4, reg(RDX), immediate(size));
      }
    } else if (mode == 0) {
      a.mov(4, RDX, G(r));
    } else {
      if (!address(mode, r, size)) return false;
      load(size);
      moved(mode, r, size);
    }
    if (fmt == 5) return a.sse(0x66, 0x6E, 0, reg(RDX), true), true;
    if (fmt == 1) return a.sse(0x66, 0x6E, 0, reg(RDX)), a.sse(0xF3, 0x5A, 0, reg(0)), true;
    if (size < 4) a.movsx(RDX, size, reg(RDX));
    a.sse(0x66, 0x57, 0, reg(0));
    a.sse(0xF2, 0x2A, 0, reg(RDX));
    return true;
  }
  bool fpu_store(const uint8_t* from, uint16_t cmd, int fmt, int size, int mode, int r) {
    if (mode == 1 || (mode == 0 && size > 4) || (mode == 7 && r > 1)) return only_step();
    if (fmt == 3 || fmt == 7) return help_ea(mode, r, size, 2);
    const Op f = F((cmd >> 7) & 7);
    if (mode >= 2) {
      if (!address(mode, r, size)) {
        rewind(from);
        return help_ea(mode, r, size, 2);
      }
    }
    host = kNone;
    if (mode >= 2) page(size, true);
    if (fmt == 2) {
      a.op(8, 0x8B, RDX, f);
      extended_store(0);
      moved(mode, r, size);
      a.movi(1, mem(AT(fused)), 1);
      a.movi(4, mem(AT(fpiar)), pc);
      return true;
    }
    if (fmt != 1 && fmt != 5) {  // whole numbers, rounded to the nearest or towards zero
      a.mov(4, RDX, mem(AT(fpcr)));
      a.alui(AND, 4, reg(RDX), 0x30);
      a.b(0x74), a.b(0);
      uint8_t* const nearest = a.p;
      a.alui(CMP, 4, reg(RDX), 0x10);
      step_if(CC_NE);
      a.sse(0xF2, 0x2C, RDX, f);
      a.b(0xEB), a.b(0);
      uint8_t* const done = a.p;
      nearest[-1] = static_cast<uint8_t>(a.p - nearest);
      a.sse(0xF2, 0x2D, RDX, f);
      done[-1] = static_cast<uint8_t>(a.p - done);
    } else if (fmt == 5) a.op(8, 0x8B, RDX, f);
    else a.sse(0xF2, 0x5A, 0, f), a.sse(0x66, 0x7E, 0, reg(RDX));
    if (mode == 0) {
      a.mov(size, G(r), RDX);
    } else {
      moved(mode, r, size);
      store(size);
    }
    a.movi(1, mem(AT(fused)), 1);
    a.movi(4, mem(AT(fpiar)), pc);
    return true;
  }
  bool fpu_branch(uint16_t op, bool is_long) {
    const int pred = op & 15;
    const uint32_t base = pc + 2;
    const uint32_t n = is_long ? next32() : static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(next())));
    const uint32_t target = base + n, after = pc + static_cast<uint32_t>(words) * 2;
    info.uses = true;
    if (pred == 0 || pred == 15) return go(pred ? target : after), true;
    const bool turned = pred == 4 || pred == 5 || pred == 10 || pred == 11;  // 0 against the value
    a.sse(0x66, 0x57, 1, reg(1));
    if (turned) a.sse(0x66, 0x2E, 1, mem(AT(fres)));
    else a.sse(0xF2, 0x10, 0, mem(AT(fres))), a.sse(0x66, 0x2E, 0, reg(1));
    host = kNone;
    static constexpr int kCc[16] = {0, CC_E, CC_A, CC_AE, CC_A, CC_AE, CC_NE, CC_NP, CC_P, CC_E, CC_B, CC_BE, CC_B, CC_BE, CC_NE, 0};
    if (pred == 1) go_if(CC_P, after);
    if (pred == 14) go_if(CC_P, target);
    go_if(kCc[pred], target);
    go(after);
    return true;
  }

  bool instruction() {
    info = {};
    words = 1;
    undos = 0;
    cold_before = cold.size();
    const uint16_t op = word(0);
    bool ok = true;
    switch (op >> 12) {
      case 0x0: ok = immediate_group(op); break;
      case 0x1:
      case 0x2:
      case 0x3: ok = move(op); break;
      case 0x4: ok = various(op); break;
      case 0x5: ok = quick(op); break;
      case 0x6: ok = branch(op); break;
      case 0x7: {
        if (op & 0x100) return only_step();
        const auto v = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(op)));
        a.movi(4, G((op >> 9) & 7), v);
        const_flags((v & 0x80000000u) != 0, v == 0);
        break;
      }
      case 0x8: ok = arithmetic(op, OR); break;
      case 0x9: ok = arithmetic(op, SUB); break;
      case 0xB: ok = arithmetic(op, CMP); break;
      case 0xC: ok = arithmetic(op, AND); break;
      case 0xD: ok = arithmetic(op, ADD); break;
      case 0xE: ok = shift(op); break;
      case 0xF: ok = line_f(op); break;
      default: return only_step();
    }
    info.words = words;
    return ok;
  }

  // Returns false when there is nothing to translate: the interpreter has to do the first instruction.
  bool compile(uint8_t* to, uint8_t* scratch) {
    JitInfo infos[kMaxBlock];
    dry = true;
    pc = start;
    int n = 0;
    bool open = true;
    while (n < kMaxBlock && open) {
      if (pc - start + 24 > room) break;
      a.p = scratch;
      host = kNone;
      live = true;
      index = n;
      instruction();
      if (info.step) break;
      infos[n++] = info;
      pc += static_cast<uint32_t>(info.words) * 2;
      open = !info.ends;
    }
    if (n == 0) return false;
    const uint32_t end = pc;
    bool lives[kMaxBlock];
    bool l = true;
    for (int i = n - 1; i >= 0; --i) {
      lives[i] = l;
      if (infos[i].sets) l = false;
      if (infos[i].uses || (infos[i].leaves && !infos[i].sets)) l = true;
    }

    dry = false;
    count = n;
    a.p = to;
    block.entry = a.p;
    a.op(8, 0x83, 5, mem(AT(budget))), a.b(n);  // sub budget, n
    pc = start, index = 0;
    cold_jump(Cold::kBudget, a.jcc(CC_S));
    host = kNone;
    for (index = 0; index < n; ++index) {
      live = lives[index] || jit.all_flags_;
      instruction();
      pc += static_cast<uint32_t>(info.words) * 2;
    }
    if (open) go(end);
    for (const Cold& c : cold) finish(c);
    for (const Out& o : outs) {
      Asm::land(o.from, a.p);
      auto site = std::make_unique<Site>();
      site->at = o.from - 4, site->stub = a.p, site->target = o.target, site->from = &block;
      a.movi(4, mem(AT(pc)), o.target);
      a.movq(RAX, reinterpret_cast<uint64_t>(site.get()));
      a.op(8, 0x89, RAX, mem(AT(link)));
      a.movi(4, mem(AT(reason)), kLink);
      a.jmp(jit.leave_);
      block.sites.push_back(std::move(site));
    }
    block.bytes = end - start;
    jit.stats_.instructions += static_cast<uint64_t>(n);
    return true;
  }
  void finish(const Cold& c) {
    a.here(c.from);
    if (c.kind == Cold::kRead || c.kind == Cold::kWrite) {
      a.movi(4, mem(AT(size)), static_cast<uint32_t>(c.size));
      a.call(c.kind == Cold::kRead ? jit.read_thunk_ : jit.write_thunk_);
      a.op(8, 0x85, RCX, reg(RCX));
      Asm::land(a.jcc(CC_NE), c.back);
    }
    if (c.kind == Cold::kAfterHelp) {  // pc, reason and the registers are right; 1: not done, 2: done
      a.b(0x83), a.b(0xF8), a.b(2);    // cmp eax, 2
      a.b(0x0F), a.b(0x94), a.b(0xC0); // sete al
      a.movzx(RAX, 1, reg(RAX));
      a.b(0x48), a.b(0xF7), a.b(0xD8); // neg rax
      a.op(8, 0x05, 0, reg(0)), a.p -= 1, a.d(static_cast<uint32_t>(count - c.index));  // add rax, count - index
      a.op(8, 0x01, RAX, mem(AT(budget)));
      a.jmp(jit.leave_);
      return;
    }
    for (int i = 0; i < c.undos; ++i) a.alui(ADD, 4, G(c.undo[i].r), static_cast<uint32_t>(c.undo[i].n));
    a.op(8, 0x81, 0, mem(AT(budget))), a.d(static_cast<uint32_t>(count - c.index));
    a.movi(4, mem(AT(pc)), c.pc);
    a.movi(4, mem(AT(reason)), c.kind == Cold::kBudget ? kBudget : kStep);
    a.jmp(jit.leave_);
  }
};

// In the arena first: how translated code is entered and left, and how it calls C++.
void M68kJit::make_stubs() {
  using C = JitCompiler;
  Asm a;
#ifdef _WIN32
  constexpr int kArg[3] = {RCX, RDX, R8};
#else
  constexpr int kArg[3] = {RDI, RSI, RDX};
#endif
  const auto load_all = [&] {
    for (int g = 0; g < 16; ++g)
      if (kHost[g] >= 0) a.mov(4, kHost[g], C::mem(g * 4));
  };
  const auto store_all = [&] {
    for (int g = 0; g < 16; ++g)
      if (kHost[g] >= 0) a.mov(4, C::mem(g * 4), kHost[g]);
  };
  const auto call = [&](const void* f) { a.movq(RAX, reinterpret_cast<uint64_t>(f)), a.b(0xFF), a.b(0xD0); };

  // help_thunk: at a fixed place. Before the jump to it, size is the address of the instruction and pc of the next one.
  a.p = arena_ + 16;
  store_all();
  a.b(0x48), a.b(0x83), a.b(0xEC), a.b(40);  // sub rsp, 40
  a.op(8, 0x8B, kArg[0] == RCX ? RCX : RDI, reg(RBX));
  a.mov(4, kArg[1], C::mem(static_cast<int32_t>(offsetof(State, size))));
  a.mov(4, kArg[2], C::mem(static_cast<int32_t>(offsetof(State, pc))));
  call(reinterpret_cast<const void*>(&M68kJit::help));
  a.b(0x48), a.b(0x83), a.b(0xC4), a.b(40);
  load_all();
  a.b(0xC3);

  const int saved[8] = {RBX, RBP, RSI, RDI, R12, R13, R14, R15};
  const auto push = [&](int r) { if (r >= 8) a.b(0x41); a.b(0x50 | (r & 7)); };
  const auto pop = [&](int r) { if (r >= 8) a.b(0x41); a.b(0x58 | (r & 7)); };
  enter_ = a.p;  // (state, code, tables)
  for (const int r : saved) push(r);
  a.b(0x48), a.b(0x83), a.b(0xEC), a.b(40);
  a.op(8, 0x8B, RBX, reg(kArg[0]));
  a.op(8, 0x8B, RAX, reg(kArg[1]));
  a.op(8, 0x8B, R15, reg(kArg[2]));
  load_all();
  a.b(0xFF), a.b(0xE0);  // jmp rax

  leave_ = a.p;
  store_all();
  a.b(0x48), a.b(0x83), a.b(0xC4), a.b(40);
  for (int i = 7; i >= 0; --i) pop(saved[i]);
  a.b(0xC3);

  // The page of eax, when it is not in the table: its distance to rcx, or 0.
  const int kept[8] = {RAX, RDX, RSI, RDI, R8, R9, R10, R11};
  for (const bool write : {false, true}) {
    (write ? write_thunk_ : read_thunk_) = a.p;
    for (const int r : kept) push(r);
    a.b(0x48), a.b(0x83), a.b(0xEC), a.b(40);
    a.mov(4, kArg[1], reg(RAX));
    a.op(8, 0x8B, kArg[0], reg(RBX));
    call(reinterpret_cast<const void*>(write ? &M68kJit::page_for_write : &M68kJit::page_for_read));
    a.op(8, 0x8B, RCX, reg(RAX));
    a.b(0x48), a.b(0x83), a.b(0xC4), a.b(40);
    for (int i = 7; i >= 0; --i) pop(kept[i]);
    a.b(0xC3);
  }
  stubs_end_ = (static_cast<size_t>(a.p - arena_) + 63) & ~size_t{63};
  arena_used_ = stubs_end_;
}

bool M68kJit::supported() { return has_lahf(); }

#else   // another processor

void M68kJit::make_stubs() {}
bool M68kJit::supported() { return false; }

#endif

M68kJit::M68kJit(M68k& cpu, Bus& bus) : cpu_(cpu), bus_(bus) {
  if (!supported()) return;
  arena_ = static_cast<uint8_t*>(code_memory(kArena));
  tables_ = static_cast<uint8_t*>(zero_memory(kTables));
  code_lines_ = static_cast<uint64_t*>(zero_memory((size_t{kPages} + 1) * 8));
  if (!arena_ || !tables_ || !code_lines_) {
    free_memory(arena_, kArena), free_memory(tables_, kTables), free_memory(code_lines_, (size_t{kPages} + 1) * 8);
    arena_ = nullptr, tables_ = nullptr, code_lines_ = nullptr;
    return;
  }
  st_ = new State{};
  st_->self = this;
  make_stubs();
  clear_jumps();
}

M68kJit::~M68kJit() {
  delete st_;
  free_memory(arena_, kArena), free_memory(tables_, kTables), free_memory(code_lines_, (size_t{kPages} + 1) * 8);
}

void M68kJit::state_in() {
  State& s = *st_;
  std::memcpy(s.r, cpu_.d, 32), std::memcpy(s.r + 8, cpu_.a, 32);
  std::memcpy(s.hi, cpu_.d_hi, 32);
  std::memcpy(s.fp, cpu_.fp, 64);
  const uint16_t sr = cpu_.sr;
  s.ccr = static_cast<uint16_t>(((sr & M68k::SR_V) ? 1 : 0) | ((sr & M68k::SR_N) ? 0x8000 : 0) | ((sr & M68k::SR_Z) ? 0x4000 : 0) | ((sr & M68k::SR_C) ? 0x0100 : 0));
  s.x = (sr & M68k::SR_X) ? 1 : 0;
  const uint32_t f = cpu_.fpsr;
  double v = (f & 0x04000000u) ? 0.0 : (f & 0x02000000u) ? std::numeric_limits<double>::infinity() : 1.0;
  if (f & 0x08000000u) v = -v;
  if (f & 0x01000000u) v = std::numeric_limits<double>::quiet_NaN();
  s.fres = v;
  s.fset = s.fused = 0;
  s.fpcr = cpu_.fpcr, s.fpiar = cpu_.fpiar;
}

void M68kJit::state_out() {
  State& s = *st_;
  std::memcpy(cpu_.d, s.r, 32), std::memcpy(cpu_.a, s.r + 8, 32);
  std::memcpy(cpu_.d_hi, s.hi, 32);
  cpu_.sync_sp_from_a7();
  const unsigned c = s.ccr;
  cpu_.sr = static_cast<uint16_t>((cpu_.sr & 0xFFE0u) | ((c & 1u) ? M68k::SR_V : 0) | ((c & 0x8000u) ? M68k::SR_N : 0) | ((c & 0x4000u) ? M68k::SR_Z : 0) | ((c & 0x0100u) ? M68k::SR_C : 0) | (s.x ? M68k::SR_X : 0));
  if (s.fused) {
    std::memcpy(cpu_.fp, s.fp, 64);
    cpu_.fpiar = s.fpiar;
    cpu_.fpcr = s.fpcr;
    cpu_.fpu_null_state_ = false;
  }
  if (s.fset) {
    const double v = s.fres;
    uint32_t cc = 0;
    if (std::isnan(v)) cc = 0x01000000u;
    else cc = (std::isinf(v) ? 0x02000000u : 0u) | (v == 0.0 ? 0x04000000u : 0u) | (std::signbit(v) ? 0x08000000u : 0u);
    cpu_.fpsr = (cpu_.fpsr & 0xF0FFFFFFu) | cc;
  }
  cpu_.pc = s.pc;
}

uint64_t M68kJit::page_for_read(State* s, uint32_t addr) { return s->self->page(addr, s->size, false); }
uint64_t M68kJit::page_for_write(State* s, uint32_t addr) { return s->self->page(addr, s->size, true); }

uint64_t M68kJit::page(uint32_t addr, uint32_t size, bool write) {
  const uint32_t n = addr >> 12;
  const bool inside = (addr & 0xFFFu) + size <= 0x1000u;
  SlowPage& known = slow_pages_[write][n % std::size(slow_pages_[0])];
  if (known.page == n && inside) return write && code_at(addr, size) ? 0 : known.distance;
  const uint8_t* const h = bus_.plain_page(n << 12, write);
  if (h == nullptr) return 0;
  const bool goes_on = n + 1 < kPages && bus_.plain_page((n + 1) << 12, write) == h + 4096;
  if (!inside && !goes_on) return 0;
  const uint64_t distance = reinterpret_cast<uint64_t>(h) - (uint64_t{n} << 12);
  if (write && (code_lines_[n] | code_lines_[n + 1]) != 0) {
    known = {n, distance};  // data next to code, as in most programs
    return code_at(addr, size) ? 0 : distance;
  }
  if (goes_on) {
    std::memcpy(tables_ + (write ? kWriteTable : 0) + size_t{n} * 8, &distance, 8);
    known_pages_.push_back(n);
  } else {
    known = {n, distance};
  }
  return distance;
}

bool M68kJit::plain(uint32_t addr, uint32_t size, bool write) {
  const uint32_t last = addr + size - 1;
  return last >= addr && bus_.plain_page(addr & ~0xFFFu, write) != nullptr &&
         ((addr ^ last) < 0x1000u || bus_.plain_page(last & ~0xFFFu, write) != nullptr);
}

bool M68kJit::code_at(uint32_t addr, uint32_t size) const {
  for (uint32_t a = addr & ~63u; a - (addr & ~63u) < size + (addr & 63u); a += 64) {
    if (code_lines_[a >> 12] >> ((a >> 6) & 63u) & 1u) return true;
  }
  return false;
}

// One instruction by the interpreter, in the middle of a block. 0: go on. 1: it was not done, because
// it reaches more than memory. 2: done, but the block cannot go on.
int M68kJit::help(State* s, uint32_t pc, uint32_t next) {
  M68kJit& j = *s->self;
  M68k& c = j.cpu_;
  ++j.stats_.helped;
  s->pc = pc;
  j.state_out();
  uint32_t d[8], a[8];
  uint32_t hi[8];
  std::memcpy(d, c.d, 32), std::memcpy(a, c.a, 32), std::memcpy(hi, c.d_hi, 32);
  const uint32_t usp = c.usp, ssp = c.ssp, msp = c.msp, fpsr = c.fpsr;
  const uint16_t sr = c.sr;
  const bool null_state = c.fpu_null_state_;
  const uint32_t drops = j.drops_;
  if (!c.help_jit()) {
    std::memcpy(c.d, d, 32), std::memcpy(c.a, a, 32), std::memcpy(c.d_hi, hi, 32);
    c.usp = usp, c.ssp = ssp, c.msp = msp, c.sr = sr, c.fpsr = fpsr, c.pc = pc;
    std::memcpy(c.fp, s->fp, 64), c.fpiar = s->fpiar, c.fpcr = s->fpcr, c.fpu_null_state_ = null_state;
    j.state_in();
    j.not_plain_.insert(pc);  // the blocks with it are made again without it
    const auto it = j.by_page_.find(pc >> 12);
    if (it != j.by_page_.end()) {
      const std::vector<Block*> here = it->second;
      for (Block* b : here)
        if (pc - b->pc < b->bytes) j.drop(b);
    }
    s->pc = pc, s->reason = kStep;
    return 1;
  }
  const uint32_t now = c.pc;
  j.state_in();
  s->pc = now, s->reason = kContinue;
  return now == next && j.drops_ == drops && (c.fpsr & 0x05000000u) != 0x05000000u && !c.stopped && !c.halted && ((sr ^ c.sr) & 0xFF00u) == 0 ? 0 : 2;
}

void M68kJit::forget_map() {
  if (!ready()) return;
  forget_all();
  for (const uint32_t n : known_pages_) {
    std::memset(tables_ + size_t{n} * 8, 0, 8);
    std::memset(tables_ + kWriteTable + size_t{n} * 8, 0, 8);
  }
  known_pages_.clear();
  for (auto& pages : slow_pages_)
    for (SlowPage& p : pages) p = {};
}

void M68kJit::forget_all() {
  if (!ready()) return;
  for (auto& [pc, b] : blocks_) dead_.push_back(std::move(b));
  for (const auto& [page, list] : by_page_) code_lines_[page] = 0;
  blocks_.clear(), by_page_.clear(), not_plain_.clear();
  clear_jumps();
  arena_used_ = stubs_end_;
  ++drops_;
}

void M68kJit::clear_jumps() {
  const uint64_t none[2] = {0, 1};  // no code is at 1
  for (uint32_t i = 0; i < kJumps; ++i) std::memcpy(tables_ + kJumpTable + size_t{i} * 16, none, 16);
}

void M68kJit::drop(Block* b) {
  for (Site* s : b->incoming) Asm::land(s->at + 4, s->stub), s->to = nullptr;
  b->incoming.clear();
  for (const auto& s : b->sites) {
    if (s->to == nullptr) continue;
    auto& in = s->to->incoming;
    in.erase(std::remove(in.begin(), in.end(), s.get()), in.end());
    s->to = nullptr;
  }
  uint8_t* const t = tables_ + kJumpTable + size_t{(b->pc >> 1) & (kJumps - 1)} * 16;
  uint64_t at = 0;
  std::memcpy(&at, t, 8);
  const uint64_t none[2] = {0, 1};
  if (b->entry != nullptr && at == reinterpret_cast<uint64_t>(b->entry)) std::memcpy(t, none, 16);
  for (uint32_t p = b->pc >> 12; p <= (b->pc + b->bytes - 1) >> 12; ++p) {
    auto& list = by_page_[p];
    list.erase(std::remove(list.begin(), list.end(), b), list.end());
    if (!b->in_ram) continue;
    uint64_t lines = 0;
    for (const Block* o : list) {
      const uint32_t from = std::max(o->pc, p << 12), to = std::min(o->pc + o->bytes, (p << 12) + 4096);
      for (uint32_t l = from >> 6; l <= (to - 1) >> 6; ++l) lines |= uint64_t{1} << (l & 63u);
    }
    code_lines_[p] = lines;
  }
  const auto it = blocks_.find(b->pc);
  if (it != blocks_.end() && it->second.get() == b) {
    dead_.push_back(std::move(it->second));
    blocks_.erase(it);
  }
  ++drops_, ++stats_.dropped;
}

void M68kJit::wrote_code(uint32_t addr, uint32_t size) {
  if (!code_at(addr, size)) return;
  for (uint32_t p = addr >> 12; p <= (addr + size - 1) >> 12; ++p) {
    const auto it = by_page_.find(p);
    if (it == by_page_.end()) continue;
    const std::vector<Block*> here = it->second;
    for (Block* b : here)
      if (b->in_ram && addr < b->pc + b->bytes && b->pc < addr + size) drop(b);
  }
}

void M68kJit::code_may_have_changed() {
  std::vector<Block*> changed;
  for (const auto& [pc, b] : blocks_)
    if (b->in_ram && std::memcmp(b->host, b->was.data(), b->was.size()) != 0) changed.push_back(b.get());
  for (Block* b : changed) drop(b);
}
void M68kJit::code_may_have_changed(uint32_t addr, uint32_t size) {
  for (uint32_t p = addr >> 12; p <= (addr + size - 1) >> 12; ++p) {
    const auto it = by_page_.find(p);
    if (it == by_page_.end()) continue;
    const std::vector<Block*> here = it->second;
    for (Block* b : here)
      if (b->in_ram && std::memcmp(b->host, b->was.data(), b->was.size()) != 0) drop(b);
  }
}

M68kJit::Block* M68kJit::block_at(uint32_t pc) {
#if A500_JIT
  const auto it = blocks_.find(pc);
  if (it != blocks_.end()) return it->second.get();
  if (pc & 1) return nullptr;
  const uint8_t* const h = bus_.plain_page(pc & ~0xFFFu, false);
  if (h == nullptr) return nullptr;
  if (arena_used_ + (256u << 10) > kArena) forget_all();
  uint32_t room = 0x1000u - (pc & 0xFFFu);
  if (bus_.plain_page((pc & ~0xFFFu) + 0x1000u, false) == h + 4096) room += 4096;
  auto b = std::make_unique<Block>();
  b->pc = pc;
  b->host = h + (pc & 0xFFFu);
  JitCompiler c(*this, *b, b->host);
  c.start = pc, c.room = room;
  c.fpu = bus_.fpu_present() && !(bus_.cpu_060_plus() && (cpu_.pcr & 2u) != 0);
  if (c.compile(arena_ + arena_used_, arena_ + kArena - 4096)) {
    arena_used_ = (static_cast<size_t>(c.a.p - arena_) + 15) & ~size_t{15};
  } else {  // the interpreter has to do the first instruction: there is no code, and this is remembered
    b->bytes = 2;
  }
  b->in_ram = bus_.plain_page(pc & ~0xFFFu, true) != nullptr;
  if (b->in_ram) b->was.assign(b->host, b->host + b->bytes);
  for (uint32_t p = pc >> 12; p <= (pc + b->bytes - 1) >> 12; ++p) {
    by_page_[p].push_back(b.get());
    if (!b->in_ram) continue;
    const uint32_t from = std::max(pc, p << 12), to = std::min(pc + b->bytes, (p << 12) + 4096);
    for (uint32_t l = from >> 6; l <= (to - 1) >> 6; ++l) code_lines_[p] |= uint64_t{1} << (l & 63u);
    // Writes there take the slow way from now on, and so do those that come over from the page before.
    std::memset(tables_ + kWriteTable + size_t{p} * 8, 0, 8);
    if (p > 0) std::memset(tables_ + kWriteTable + size_t{p - 1} * 8, 0, 8);
  }
  ++stats_.blocks;
  return (blocks_[pc] = std::move(b)).get();
#else
  (void)pc;
  return nullptr;
#endif
}

int M68kJit::run(int instructions) {
  wants_step_ = false;
  if (!ready()) return wants_step_ = true, 0;
  dead_.clear();
  State& s = *st_;
  const uint64_t quads = cpu_.ext64_present() && !cpu_.mmu64_on() ? bus_.fast64_size() : 0;
  s.quad_base = quads >= 8 ? bus_.fast64_base() : ~uint64_t{0};
  s.quad_limit = quads >= 8 ? quads - 7 : 0;
  s.quad_way = quads >= 8 ? reinterpret_cast<uint64_t>(bus_.fast64_ptr(s.quad_base, 8)) - s.quad_base : 0;
  state_in();
  s.pc = cpu_.pc;
  s.budget = instructions;
  s.link = nullptr;
  uint32_t drops = drops_;
  using Enter = void (*)(State*, const uint8_t*, uint8_t*);
  for (;;) {
    Block* const b = block_at(s.pc);
    if ((cpu_.fpsr & 0x05000000u) == 0x05000000u && !s.fset) {  // zero and not a number: only a program can write that
      wants_step_ = true;
      break;
    }
    if (b == nullptr || b->entry == nullptr) {
      wants_step_ = true;
      break;
    }
    if (s.link != nullptr && drops == drops_ && s.link->to == nullptr) {  // next time directly
#if A500_JIT
      Asm::land(s.link->at + 4, b->entry);
#endif
      s.link->to = b;
      b->incoming.push_back(s.link);
    } else if (s.link == nullptr) {
      uint8_t* const t = tables_ + kJumpTable + size_t{(s.pc >> 1) & (kJumps - 1)} * 16;
      const auto at = reinterpret_cast<uint64_t>(b->entry);
      std::memcpy(t, &at, 8), std::memcpy(t + 8, &s.pc, 4);
    }
    s.link = nullptr;
    drops = drops_;
    reinterpret_cast<Enter>(reinterpret_cast<uintptr_t>(enter_))(&s, b->entry, tables_);
    if (s.reason == kStep) {
      wants_step_ = true;
      ++stats_.exits;
      break;
    }
    if (s.reason == kBudget || s.budget <= 0) break;
    if (s.reason != kLink) s.link = nullptr;
  }
  state_out();
  return static_cast<int>(instructions - s.budget);
}

}  // namespace a500
