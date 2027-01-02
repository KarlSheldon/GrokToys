// Translated code against the interpreter: the same random programs on both, compared all the time.
#include "a500/bus.hpp"
#include "a500/m68k.hpp"
#include "a500/m68k_jit.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace a500;

namespace {

int failures = 0;
int checks = 0;
void expect(bool ok, const char* what) {
  ++checks;
  if (!ok) ++failures, std::printf("FAIL %s\n", what);
}

constexpr uint32_t kRam = 0x00100000, kRamSize = 0x10000, kRom = 0x00F80000, kRomSize = 0x4000;

struct TestBus : Bus {
  CpuModel model = CpuModel::M68060;
  bool quad = false;
  std::vector<uint8_t> low = std::vector<uint8_t>(0x1000), ram = std::vector<uint8_t>(kRamSize), rom = std::vector<uint8_t>(kRomSize),
                       high = std::vector<uint8_t>(0x10000);
  uint64_t log = 1;  // what reached the hardware, and in which order
  uint8_t* at(uint32_t a, bool write) {
    if (a - kRam < kRamSize) return &ram[a - kRam];
    if (a < 0x1000) return &low[a];
    if (!write && a - kRom < kRomSize) return &rom[a - kRom];
    return nullptr;
  }
  void note(uint64_t v) { log = (log ^ v) * 0x9E3779B97F4A7C15ull, log ^= log >> 29; }
  uint8_t read8(uint32_t a) override {
    if (const uint8_t* p = at(a, false)) return *p;
    note(a);
    return static_cast<uint8_t>(log >> 20);  // like a timer: each read gives something else
  }
  void write8(uint32_t a, uint8_t v) override {
    if (uint8_t* p = at(a, true)) *p = v;
    else if (a - kRom >= kRomSize) note(uint64_t{a} << 8 | v);
  }
  uint8_t* plain_page(uint32_t a, bool write) override { return at(a & ~0xFFFu, write); }
  CpuModel cpu_model() const override { return model; }
  MmuModel mmu_model() const override { return MmuModel::None; }
  bool fpu_present() const override { return true; }
  FpuModel fpu_model() const override {
    return model == CpuModel::M68030 ? FpuModel::M68882 : model == CpuModel::M68040 ? FpuModel::Internal68040 : FpuModel::Internal68060;
  }
  bool cpu_64bit() const override { return quad; }
  uint64_t fast64_base() const override { return uint64_t{1} << 32; }
  uint64_t fast64_size() const override { return high.size(); }
  uint8_t* fast64_ptr(uint64_t a, uint64_t n) override {
    const uint64_t o = a - (uint64_t{1} << 32);
    return a >= (uint64_t{1} << 32) && o <= high.size() && n <= high.size() - o ? &high[o] : nullptr;
  }
};

struct Random {
  uint64_t s;
  uint32_t operator()() {
    s ^= s << 13, s ^= s >> 7, s ^= s << 17;
    return static_cast<uint32_t>(s >> 16);
  }
  uint32_t operator()(uint32_t n) { return (*this)() % n; }
};

// Opcodes with bits that may be anything.
struct Family {
  uint16_t value, any;
  int weight;
};
constexpr Family kFamilies[] = {
    {0x1000, 0x0FFF, 6}, {0x2000, 0x0FFF, 10}, {0x3000, 0x0FFF, 6}, {0x7000, 0x0EFF, 4}, {0x5000, 0x0FFF, 8},
    {0xD000, 0x0FFF, 8}, {0x9000, 0x0FFF, 8},  {0xB000, 0x0FFF, 8}, {0xC000, 0x0FFF, 6}, {0x8000, 0x0FFF, 5},
    {0xE000, 0x0FFF, 10}, {0x0000, 0x0FFF, 8}, {0x4000, 0x0FFF, 6}, {0x4000, 0x06BF, 4}, {0x41C0, 0x0E3F, 4},
    {0x4840, 0x003F, 2}, {0x4880, 0x047F, 4},  {0x4A00, 0x00FF, 3}, {0x4C00, 0x007F, 3}, {0x4E50, 0x000F, 2},
    {0x4E71, 0x0000, 1}, {0x4E75, 0x0000, 1},  {0x4E80, 0x007F, 2}, {0x6000, 0x0F1E, 6}, {0x6000, 0x0F00, 4},
    {0xF200, 0x003F, 14}, {0xF280, 0x000F, 3}, {0xF600, 0x003F, 1}, {0x4E7C, 0x0001, 0}, {0xF4E0, 0x001F, 1}, {0x0800, 0x00FF, 3}};

uint16_t opcode(Random& rnd, bool quad) {
  int total = quad ? 30 : 0;
  for (const Family& f : kFamilies) total += f.weight;
  int n = static_cast<int>(rnd(static_cast<uint32_t>(total)));
  for (const Family& f : kFamilies) {
    if (n < f.weight) return static_cast<uint16_t>(f.value | (rnd() & f.any));
    n -= f.weight;
  }
  return static_cast<uint16_t>(0x4E7C | (rnd() & 1));
}

uint16_t extension(Random& rnd, uint16_t op) {
  if ((op & 0xFFC0) == 0xF200 && rnd(8)) {  // a command of the FPU
    const uint32_t k = rnd(10);
    if (k < 4) return static_cast<uint16_t>(rnd() & 0x1FFF & ~0x40u);
    if (k < 8) return static_cast<uint16_t>(0x4000 | (rnd() & 0x1FFF));
    if (k < 9) return static_cast<uint16_t>(0x6000 | (rnd() & 0x1F80));
    return static_cast<uint16_t>(0x8000 | (rnd() & 0x7FFF));
  }
  switch (rnd(6)) {
    case 0: return static_cast<uint16_t>(rnd());
    case 1: return static_cast<uint16_t>(rnd(64));
    case 2: return static_cast<uint16_t>((rnd() & 0xF8FF));          // an index, short form
    case 3: return static_cast<uint16_t>((rnd() & 0xF8F7) | 0x0110); // and long
    case 4: return static_cast<uint16_t>(rnd(256) - 128);
    default: return static_cast<uint16_t>(rnd() & 0x7FFF);
  }
}

struct Pair {
  TestBus bus[2];
  M68k cpu[2]{M68k(bus[0]), M68k(bus[1])};  // the interpreter, and with translated code
};

bool equal(const Pair& p, bool flags, std::string& why) {
  const M68k& a = p.cpu[0];
  const M68k& b = p.cpu[1];
  char t[200];
  const auto differs = [&](const char* n, uint64_t x, uint64_t y) {
    if (x == y) return false;
    std::snprintf(t, sizeof t, "%s: %llx, translated %llx", n, static_cast<unsigned long long>(x), static_cast<unsigned long long>(y));
    why = t;
    return true;
  };
  if (differs("pc", a.pc, b.pc)) return false;
  for (int i = 0; i < 8; ++i) {
    const char d[] = {'D', static_cast<char>('0' + i), 0}, r[] = {'A', static_cast<char>('0' + i), 0}, f[] = {'F', static_cast<char>('0' + i), 0};
    if (differs(d, a.d[i], b.d[i]) || differs(r, a.a[i], b.a[i])) return false;
    uint64_t x = 0, y = 0;
    std::memcpy(&x, &a.fp[i], 8), std::memcpy(&y, &b.fp[i], 8);
    if (a.fp[i] != a.fp[i] && b.fp[i] != b.fp[i]) x = y = 0;  // one NaN is as good as another
    if (differs(f, x, y) || differs("upper half", a.d_hi[i], b.d_hi[i])) return false;
  }
  const uint16_t m = flags ? 0xFFFF : 0xFFF0;
  return !(differs("sr", a.sr & m, b.sr & m) || differs("usp", a.usp, b.usp) || differs("ssp", a.ssp, b.ssp) || differs("msp", a.msp, b.msp) ||
           differs("fpsr", a.fpsr & 0x0F000000, b.fpsr & 0x0F000000) || differs("fpiar", a.fpiar, b.fpiar) ||
           differs("stopped", a.stopped, b.stopped) || differs("halted", a.halted, b.halted) ||
           differs("hardware", p.bus[0].log, p.bus[1].log));
}

bool same_memory(const Pair& p) { return p.bus[0].ram == p.bus[1].ram && p.bus[0].low == p.bus[1].low && p.bus[0].high == p.bus[1].high; }

std::string memory_difference(const Pair& p) {
  char t[100] = "memory";
  for (uint32_t i = 0; i < kRamSize; ++i) {
    if (p.bus[0].ram[i] == p.bus[1].ram[i]) continue;
    std::snprintf(t, sizeof t, "memory at %x: %02x, translated %02x", kRam + i, p.bus[0].ram[i], p.bus[1].ram[i]);
    break;
  }
  return t;
}
bool thorough = false;  // look at all memory every time

uint64_t translated = 0, interpreted = 0;

bool random_program(uint64_t seed, Bus::CpuModel model, bool quad, bool exact) {
  Random rnd{seed * 0x9E3779B97F4A7C15ull + 12345};
  for (int i = 0; i < 20; ++i) rnd();
  Pair p;
  for (TestBus& b : p.bus) b.model = model, b.quad = quad;
  TestBus& first = p.bus[0];
  const auto fill = [&](std::vector<uint8_t>& v) {
    for (size_t i = 0; i + 1 < v.size();) {
      const uint16_t op = opcode(rnd, quad);
      const auto put = [&](uint16_t w) {
        if (i + 1 < v.size()) v[i] = static_cast<uint8_t>(w >> 8), v[i + 1] = static_cast<uint8_t>(w), i += 2;
      };
      put(op);
      for (uint32_t n = rnd(4); n > 0; --n) put(extension(rnd, op));
    }
  };
  fill(first.ram), fill(first.rom), fill(first.high);
  const auto code = [&] { return rnd(4) ? kRam + rnd(kRamSize / 2) * 2 : kRom + rnd(kRomSize / 2) * 2; };
  const auto address = [&]() -> uint32_t {
    switch (rnd(10)) {
      case 0: return 0xDFF000 + rnd(0x200);
      case 1: return kRam + rnd(16) * 0x1000 + rnd(32) - 16;  // the end of a page
      case 2: return rnd();
      case 3: return rnd(0x1000);
      default: return kRam + rnd(kRamSize);
    }
  };
  for (uint32_t v = 0; v < 256; ++v) {
    const uint32_t to = code();
    for (uint32_t k = 0; k < 4; ++k) first.low[v * 4 + k] = static_cast<uint8_t>(to >> (24 - k * 8));
  }
  p.bus[1] = first;
  for (M68k& c : p.cpu) c.reset(), c.cycles = 0;
  const auto shuffle = [&] {
    M68k& c = p.cpu[0];
    for (uint32_t& r : c.d) r = rnd(3) ? rnd() : rnd(64);
    for (uint32_t& r : c.d_hi) r = rnd(3) ? 1 : 0;
    for (uint32_t& r : c.a) r = address();
    for (double& f : c.fp) f = rnd(4) ? static_cast<double>(static_cast<int32_t>(rnd())) / 64 : rnd(2) ? 0.0 : -1e300;
    c.a[7] = kRam + 0x8000 + rnd(0x1000) * 2;
    c.sr = static_cast<uint16_t>(0x2000 | (rnd() & 0x1F));
    c.usp = address() & ~1u, c.msp = address() & ~1u;
    c.sync_sp_from_a7();
    c.fpsr = 0, c.fpcr = rnd(4) ? 0 : rnd() & 0x30;
    c.pc = code(), c.vbr = 0, c.stopped = c.halted = false;
    M68k& o = p.cpu[1];
    std::memcpy(o.d, c.d, 32), std::memcpy(o.d_hi, c.d_hi, 32), std::memcpy(o.a, c.a, 32), std::memcpy(o.fp, c.fp, 64);
    o.sr = c.sr, o.usp = c.usp, o.ssp = c.ssp, o.msp = c.msp, o.fpsr = c.fpsr, o.fpcr = c.fpcr, o.pc = c.pc, o.vbr = c.vbr;
    o.fpiar = c.fpiar, o.stopped = o.halted = false;
  };
  shuffle();
  M68kJit* const jit = p.cpu[1].jit();
  jit->all_flags(exact);
  std::string why;
  struct Passed {  // for the report
    uint32_t pc = 0;
    uint16_t sr = 0;
    uint8_t code[12]{};
  } path[16];
  unsigned at = 0;
  const auto pass = [&] {
    Passed& w = path[at++ & 15];
    w = {p.cpu[0].pc, p.cpu[0].sr, {}};
    for (uint32_t k = 0; k < 12; ++k)
      if (const uint8_t* q = first.at(w.pc + k, false)) w.code[k] = *q;
    p.cpu[0].step();
  };
  for (int turn = 0; turn < 3000; ++turn) {
    if (p.cpu[0].halted || p.cpu[0].stopped || rnd(40) == 0) shuffle();
    M68k& c = p.cpu[1];
    c.refresh_cpu_cache();
    const uint32_t from = c.pc;
    int done = 0;
    bool step = true, flags = true;
    if (c.jit_possible()) {
      done = jit->run(static_cast<int>(1 + rnd(200)));
      step = jit->wants_step() || done == 0;
      flags = !step || exact;
      translated += static_cast<uint64_t>(done);
    }
    for (int i = 0; i < done; ++i) pass();
    bool ok = equal(p, flags, why);
    if (ok && step) {
      pass(), c.step();
      ++interpreted;
      ok = equal(p, true, why);
    }
    if (ok && ((turn & 63) == 0 || thorough) && !same_memory(p)) ok = false, why = memory_difference(p);
    if (!ok) {
      std::printf("seed %llu model %d turn %d from %x, %d done: %s\n", static_cast<unsigned long long>(seed), static_cast<int>(model), turn, from, done, why.c_str());
      for (unsigned i = at > 16 ? at - 16 : 0; i < at; ++i) {
        const Passed& w = path[i & 15];
        std::printf("  %08x sr %04x:", w.pc, w.sr);
        for (int k = 0; k < 12; k += 2) std::printf(" %02x%02x", w.code[k], w.code[k + 1]);
        std::printf("\n");
      }
      return false;
    }
  }
  if (!same_memory(p)) return std::printf("seed %llu: memory\n", static_cast<unsigned long long>(seed)), false;
  return true;
}

void put16(TestBus& b, uint32_t a, std::initializer_list<unsigned> words) {
  for (const unsigned w : words) b.write8(a, static_cast<uint8_t>(w >> 8)), b.write8(a + 1, static_cast<uint8_t>(w)), a += 2;
}

// How many million instructions a second, in a loop as compilers make them.
double speed() {
  TestBus b;
  M68k c(b);
  c.reset();
  put16(b, kRam, {0x207C, 0x0010, 0x1000,    // movea.l #$101000,a0
                  0x323C, 0x03FF,            // move.w #1023,d1
                  0x2018,                    // l: move.l (a0)+,d0
                  0xD480, 0xB380 | 2, 0xE28A, 0x2140, 0x0400, 0x0C80, 0x0000, 0x1234, 0x6702, 0x5283,
                  0x51C9, 0xFFE8,            // dbf d1,l
                  0x60DA});                  // bra
  c.a[7] = kRam + 0x8000, c.pc = kRam;
  c.refresh_cpu_cache();
  const auto t0 = std::chrono::steady_clock::now();
  uint64_t n = 0;
  double t = 0;
  do {
    for (int i = 0; i < 100; ++i) n += static_cast<uint64_t>(c.jit()->run(10000));
    t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  } while (t < 0.2 && n != 0);
  return static_cast<double>(n) / t / 1e6;
}

// Code that changes: by the processor itself, and behind its back with a flush of the cache afterwards.
void changing_code() {
  TestBus b;
  M68k c(b);
  c.reset();
  c.refresh_cpu_cache();
  put16(b, kRam, {0x7001, 0x4E75});      // moveq #1,d0; rts
  put16(b, kRam + 0x100, {0x6100, 0xFEFE, 0x13FC, 0x0007, 0x0010, 0x0001, 0x6100, 0xFEF2, 0xF4F8, 0x6100, 0xFEEC, 0x4E72, 0x2000});
  c.a[7] = kRam + 0x8000, c.pc = kRam + 0x100, c.sr = 0x2000, c.sync_sp_from_a7();
  std::vector<uint32_t> seen;
  for (int i = 0; i < 50 && !c.stopped; ++i) {
    c.jit()->run(c.pc == kRam + 0x110 ? 0 : 1000);
    if (c.pc == kRam + 0x110) b.ram[1] = 9;  // another program loads something
    if (seen.empty() || seen.back() != c.d[0]) seen.push_back(c.d[0]);
    if (c.jit()->wants_step()) c.step();
  }
  expect(c.stopped && seen == std::vector<uint32_t>({1, 7, 9}), "changed code runs as it is now");
}

// One instruction at a time, with operands that make sense: numbers that can be divided, extended
// numbers in memory, addresses above 4 GB. It counts how many were really translated.
struct Kind {
  const char* name;
  int at_least;  // percent without the interpreter
  void (*make)(Random&, std::vector<uint16_t>&);
};
uint16_t memory_operand(Random& rnd) {  // (A0)-(A3), (An)+, -(An), (d16,An)
  return static_cast<uint16_t>((2 + rnd(4)) << 3 | rnd(4));
}
void with_operand(Random& rnd, std::vector<uint16_t>& v, uint16_t op, uint16_t ext, bool registers = true) {
  const uint16_t ea = registers && rnd(2) ? static_cast<uint16_t>(rnd(8)) : memory_operand(rnd);
  v = {static_cast<uint16_t>(op | ea), ext};
  if (ea >> 3 == 5) v.push_back(static_cast<uint16_t>(rnd(64) * 4));
}
uint16_t quad_word(uint32_t page, uint32_t fn, uint32_t dn, uint32_t mode, uint32_t r) {
  return static_cast<uint16_t>(fn << 12 | dn << 9 | page << 6 | mode << 3 | r);
}
constexpr Kind kKinds[] = {
    {"DIVU.W, DIVS.W", 40, [](Random& r, std::vector<uint16_t>& v) {
       with_operand(r, v, static_cast<uint16_t>(0x80C0 | r(8) << 9 | r(2) << 8), 0);
       v.erase(v.begin() + 1);
     }},
    {"DIVU.L, DIVS.L", 40, [](Random& r, std::vector<uint16_t>& v) {
       const bool sign = r(2) != 0;
       with_operand(r, v, 0x4C40, static_cast<uint16_t>(r(8) << 12 | (sign ? 0x800 : r(2) << 10) | r(8)));
     }},
    {"MULU.L, MULS.L", 99, [](Random& r, std::vector<uint16_t>& v) { with_operand(r, v, 0x4C00, static_cast<uint16_t>(r(8) << 12 | r(4) << 10 | r(8))); }},
    {"bit fields in registers", 85, [](Random& r, std::vector<uint16_t>& v) {
       v = {static_cast<uint16_t>(0xE8C0 | r(8) << 8 | r(8)), static_cast<uint16_t>(r(8) << 12 | r(32) << 6 | r(32))};
     }},
    {"bit fields in memory", 50, [](Random& r, std::vector<uint16_t>& v) {
       const bool near = r(2) != 0;
       v = {static_cast<uint16_t>(0xE8C0 | r(8) << 8 | (near ? 0x28 : 0x10) | r(4)), static_cast<uint16_t>(r(8) << 12 | r(32) << 6 | (1 + r(25)))};
       if (near) v.push_back(static_cast<uint16_t>(r(100)));
     }},
    {"shifts by a register", 65, [](Random& r, std::vector<uint16_t>& v) {
       v = {static_cast<uint16_t>(0xE020 | r(8) << 9 | r(2) << 8 | r(3) << 6 | r(4) << 3 | r(8))};
     }},
    {"FMOVEM", 60, [](Random& r, std::vector<uint16_t>& v) {
       const uint32_t few = (1u << r(8)) | (r(2) ? 1u << r(8) : 0);
       const uint16_t n = static_cast<uint16_t>(r(4));
       switch (r(4)) {
         case 0: v = {static_cast<uint16_t>(0xF218 | n), static_cast<uint16_t>(0xD000 | few)}; break;
         case 1: v = {static_cast<uint16_t>(0xF220 | n), static_cast<uint16_t>(0xE000 | few)}; break;
         case 2: v = {static_cast<uint16_t>(0xF228 | n), static_cast<uint16_t>(0xD000 | few), static_cast<uint16_t>(r(20) * 12)}; break;
         default: v = {static_cast<uint16_t>(0xF228 | n), static_cast<uint16_t>(0xF000 | few), static_cast<uint16_t>(r(20) * 12)};
       }
     }},
    {"FMOVE.X and sums", 60, [](Random& r, std::vector<uint16_t>& v) {
       static constexpr uint16_t kOps[] = {0x00, 0x22, 0x23, 0x28, 0x20, 0x38, 0x18, 0x1A, 0x04, 0x40, 0x44};
       const uint16_t ext = r(3) == 0 ? static_cast<uint16_t>(0x6800 | r(8) << 7) : static_cast<uint16_t>(0x4800 | r(8) << 7 | kOps[r(9)]);
       v = {static_cast<uint16_t>(0xF200 | (2 + r(3)) << 3 | r(4)), ext};
     }},
    {"FMOVE to whole numbers, FINTRZ", 50, [](Random& r, std::vector<uint16_t>& v) {
       static constexpr uint16_t kFormats[] = {0, 4, 6};
       if (r(4)) v = {static_cast<uint16_t>(0xF200 | r(8)), static_cast<uint16_t>(0x6000 | kFormats[r(3)] << 10 | r(8) << 7)};
       else v = {0xF200, static_cast<uint16_t>(r(8) << 10 | r(8) << 7 | (r(2) ? 1 : 3))};
     }},
    {"FPU control registers", 99, [](Random& r, std::vector<uint16_t>& v) {
       if (r(2)) v = {0xF23C, 0x9000, 0, static_cast<uint16_t>(r(4) << 4)};
       else v = {static_cast<uint16_t>(0xF200 | r(8)), static_cast<uint16_t>(r(2) ? 0xB000 : 0xA400)};
     }},
    {"64 bits, <ea>", 95, [](Random& r, std::vector<uint16_t>& v) {
       const uint32_t page = r(2), fn = page == 0 ? r(8) : (r(8) == 0 ? 11 : r(7));
       const bool to_memory = page == 0 && fn == 6;
       const uint32_t mode = to_memory || r(2) ? 2 + r(4) : 0, n = mode == 0 ? r(8) : r(4);
       v = {0x4E7C, quad_word(page, fn, fn == 11 ? 0 : r(8), mode, n)};
       if (mode == 5) v.push_back(static_cast<uint16_t>(r(32) * 8));
     }},
    {"64 bits, registers", 75, [](Random& r, std::vector<uint16_t>& v) {
       const uint32_t page = 2 + r(5);
       if (page == 2) v = {0x4E7C, quad_word(2, r(8), r(8), r(8), r(8))};
       else if (page == 3) v = {0x4E7C, quad_word(3, r(5), r(8), 0, r(8))};
       else if (page == 4) v = {0x4E7C, quad_word(4, r(12), r(8), 0, r(8))};
       else if (page == 5) v = {0x4E7C, quad_word(0, 12 + r(2), r(8), 0, r(8))};
       else v = {0x4E7C, quad_word(6, r(16), r(8), 0, r(8))};
     }},
    {"64 bits, above 4 GB", 95, [](Random& r, std::vector<uint16_t>& v) {
       if (r(4) == 0) v = {0x4E7C, quad_word(0, 8 + r(2), r(8), 0, 4 + r(4))};
       else v = {0x4E7C, quad_word(5, r(2) ? r(7) : 8 + r(4), r(8), 2 + r(3), 4 + r(4))};
     }},
};

bool sensible(const Kind& kind, uint64_t seed, Bus::CpuModel model, bool quad) {
  constexpr uint32_t kSlots = 1200, kCode = kRam + 0x1000, kData = kRam + 0x8000;
  Random rnd{seed * 0x9E3779B97F4A7C15ull + 99};
  for (int i = 0; i < 20; ++i) rnd();
  Pair p;
  for (TestBus& b : p.bus) b.model = model, b.quad = quad;
  TestBus& b = p.bus[0];
  for (uint8_t& v : b.high) v = static_cast<uint8_t>(rnd());
  for (uint32_t v = 0; v < 256; ++v) put16(b, v * 4, {kRam >> 16, 0x0800});
  for (uint32_t a = kData; a < kData + 0x6000; a += 12) {  // extended numbers, a few of them odd
    const uint32_t k = rnd(16);
    uint32_t w[3] = {((rnd() & 0x80000000u) | (16383 - 40 + rnd(80)) << 16), 0x80000000u | rnd(), (rnd() & 0x1FFFFFu) << 11};
    if (k == 0) w[0] &= 0x80000000u, w[1] = w[2] = 0;
    if (k == 1) w[2] |= 1;
    if (k == 2) w[1] &= 0x7FFFFFFF;
    if (k == 3) w[0] = rnd();
    for (uint32_t i = 0; i < 3; ++i) put16(b, a + i * 4, {w[i] >> 16, w[i] & 0xFFFF});
  }
  std::vector<uint16_t> code;
  for (uint32_t i = 0; i < kSlots; ++i) {
    kind.make(rnd, code);
    code.push_back(0x60FE);  // bra.s *
    for (uint32_t k = 0; k < code.size(); ++k) put16(b, kCode + i * 16 + k * 2, {code[k]});
  }
  p.bus[1] = b;
  for (M68k& c : p.cpu) c.reset(), c.refresh_cpu_cache();
  M68kJit& jit = *p.cpu[1].jit();
  int native = 0;
  for (uint32_t i = 0; i < kSlots; ++i) {
    M68k &c = p.cpu[0], &o = p.cpu[1];
    const uint32_t from = kCode + i * 16;
    for (int k = 0; k < 8; ++k) {
      const uint32_t v = rnd();
      c.d[k] = k >= 4 && quad ? rnd(0xF000) : rnd(3) == 0 ? v : rnd(2) ? rnd(300) : 0u - rnd(300);
      c.d_hi[k] = k >= 4 ? 1 : rnd(3) == 0 ? v * 7 : 0u - rnd(2);
      c.a[k] = kData + 0x900 + rnd(0x400) * 12;
      c.fp[k] = rnd(6) == 0 ? 0.0 : static_cast<double>(static_cast<int32_t>(rnd() >> rnd(24))) / (rnd(2) ? 64 : 1) * (rnd(2) ? 1 : -1);
    }
    c.a[7] = kRam + 0xF000, c.sr = static_cast<uint16_t>(0x2000 | (rnd() & 0x1F)), c.sync_sp_from_a7();
    c.fpsr = 0, c.fpcr = rnd(2) ? 0 : 0x10, c.pc = from, c.stopped = c.halted = false;
    std::memcpy(o.d, c.d, 32), std::memcpy(o.d_hi, c.d_hi, 32), std::memcpy(o.a, c.a, 32), std::memcpy(o.fp, c.fp, 64);
    o.sr = c.sr, o.usp = c.usp, o.ssp = c.ssp, o.msp = c.msp, o.fpsr = c.fpsr, o.fpcr = c.fpcr, o.pc = c.pc, o.fpiar = c.fpiar, o.stopped = o.halted = false;
    const uint64_t helped = jit.stats().helped;
    const int done = jit.run(2);
    if (done >= 1 && jit.stats().helped == helped) ++native;
    for (int k = 0; k < done; ++k) c.step();
    std::string why;
    bool ok = equal(p, done >= 1, why);
    if (done == 0) c.step(), o.step(), ok = ok && equal(p, true, why);
    if (!ok || !same_memory(p)) {
      std::printf("%s, %d done, model %d: %s:", kind.name, done, static_cast<int>(model), ok ? memory_difference(p).c_str() : why.c_str());
      for (uint32_t k = 0; k < 10; k += 2) std::printf(" %02x%02x", b.ram[from - kRam + k], b.ram[from - kRam + k + 1]);
      std::printf("\n");
      return false;
    }
  }
  const int percent = native * 100 / static_cast<int>(kSlots);
  if (std::getenv("JIT_VERBOSE")) std::printf("%s: %d%% translated\n", kind.name, percent);
  if (percent < kind.at_least) std::printf("%s: only %d%% translated\n", kind.name, percent);
  return percent >= kind.at_least;
}

}  // namespace

int main(int argc, char** argv) {
  if (!M68kJit::supported()) return std::puts("no translation on this processor"), 0;
  const uint64_t from = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 0;
  const uint64_t count = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 120;
  thorough = argc > 3;
  constexpr Bus::CpuModel kModels[] = {Bus::CpuModel::M68030, Bus::CpuModel::M68040, Bus::CpuModel::M68060, Bus::CpuModel::M68060};
  for (uint64_t s = from; s < from + count && failures < 5; ++s) expect(random_program(s, kModels[s & 3], (s & 3) == 3, (s & 4) != 0), "random program");
  for (uint64_t s = from; s < from + 2; ++s) {
    for (const Kind& k : kKinds) expect(sensible(k, s, Bus::CpuModel::M68060, true), k.name);
    for (const Kind& k : kKinds)
      if (k.name[0] != '6') expect(sensible(k, s, s & 1 ? Bus::CpuModel::M68030 : Bus::CpuModel::M68040, false), k.name);
  }
  changing_code();
  std::printf("%d checks, %d failed; %llu instructions translated, %llu interpreted; %.0f MIPS\n", checks, failures,
              static_cast<unsigned long long>(translated), static_cast<unsigned long long>(interpreted), speed());
  return failures != 0;
}
