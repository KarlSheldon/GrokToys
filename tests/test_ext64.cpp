// The 64-bit instructions of the 68060-64, docs/M68060-64.md. Results are compared with the
// compiler's own 128-bit arithmetic.
#include "a500/m68k.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <random>
#include <vector>

namespace {

using u128 = unsigned __int128;
using i128 = __int128;
int g_failed = 0, g_ok = 0;

void expect(bool cond, const char* msg) {
  if (cond) {
    ++g_ok;
    return;
  }
  if (++g_failed < 40) std::fprintf(stderr, "FAIL %s\n", msg);
}

constexpr uint64_t kHigh = uint64_t{1} << 32;
constexpr uint32_t kHighSize = 0x10000, kShared = 0x1000;

class Ram : public a500::Bus {
 public:
  std::vector<uint8_t> mem = std::vector<uint8_t>(1 << 20, 0), high = std::vector<uint8_t>(kHighSize, 0);
  int ipl = 0;
  bool ext = true;
  CpuModel model = CpuModel::M68060;
  uint8_t read8(uint32_t a) override { return mem[a & 0xFFFFF]; }
  void write8(uint32_t a, uint8_t v) override { mem[a & 0xFFFFF] = v; }
  int interrupt_level() const override { return ipl; }
  CpuModel cpu_model() const override { return model; }
  bool cpu_64bit() const override { return ext; }
  uint64_t fast64_base() const override { return kHigh; }
  uint64_t fast64_size() const override { return kHighSize; }
  uint64_t fast64_private_base() const override { return kHigh + kShared; }
  uint8_t* fast64_ptr(uint64_t a, uint64_t n) override {
    return a >= kHigh && a - kHigh <= kHighSize && n <= kHighSize - (a - kHigh) ? high.data() + (a - kHigh) : nullptr;
  }
  void w16(uint32_t a, uint16_t v) { write8(a, static_cast<uint8_t>(v >> 8)), write8(a + 1, static_cast<uint8_t>(v)); }
  void w32(uint32_t a, uint32_t v) { w16(a, static_cast<uint16_t>(v >> 16)), w16(a + 2, static_cast<uint16_t>(v)); }
  uint32_t r32(uint32_t a) { return (uint32_t{mem[a]} << 24) | (mem[a + 1] << 16) | (mem[a + 2] << 8) | mem[a + 3]; }
  void w64(uint32_t a, uint64_t v) { w32(a, static_cast<uint32_t>(v >> 32)), w32(a + 4, static_cast<uint32_t>(v)); }
  uint64_t r64(uint32_t a) { return (uint64_t{r32(a)} << 32) | r32(a + 4); }
};

constexpr uint32_t kCode = 0x1000, kStack = 0x8000, kUser = 0x9000;
constexpr uint32_t handler(int vector) { return 0x2000 + static_cast<uint32_t>(vector) * 16; }
constexpr uint16_t X = 16, N = 8, Z = 4, V = 2, C = 1;

struct Cpu {
  Ram ram;
  a500::M68k cpu{ram};
  Cpu() {
    ram.w32(0, kStack);
    ram.w32(4, kCode);
    for (int v = 2; v < 64; ++v) ram.w32(static_cast<uint32_t>(v) * 4, handler(v));
    cpu.reset();
  }
  void start(const std::vector<uint16_t>& code, uint16_t sr = 0x2700) {
    uint32_t at = kCode;
    for (uint16_t w : code) ram.w16(at, w), at += 2;
    cpu.sr = sr;
    cpu.pc = kCode;
    cpu.a[7] = cpu.ssp = kStack;
    cpu.usp = kUser;
    if (!(sr & 0x2000)) cpu.a[7] = kUser;
  }
  uint16_t run(const std::vector<uint16_t>& code, uint16_t ccr = 0) {
    start(code, static_cast<uint16_t>(0x2700 | ccr));
    cpu.step();
    return cpu.sr & 31;
  }
  bool trapped(int vector) const { return cpu.pc == handler(vector); }
};

uint16_t ext(int page, int fn, int dn, int mode, int reg) {
  return static_cast<uint16_t>((fn << 12) | (dn << 9) | (page << 6) | (mode << 3) | reg);
}
uint16_t nz(uint64_t v) { return static_cast<uint16_t>((v >> 63 ? N : 0) | (v == 0 ? Z : 0)); }

std::mt19937_64 rng(68060);
uint64_t value() {  // edges are where arithmetic goes wrong
  static const uint64_t edge[] = {0, 1, 2, ~uint64_t{0}, uint64_t{1} << 63, (uint64_t{1} << 63) - 1, kHigh, kHigh - 1, 0x80000000u, 0xFFFF8000u, 0x80, 0xFFFFFFFF80000000u};
  const uint64_t r = rng();
  if (r % 3 == 0) return edge[rng() % 12];
  return r % 3 == 1 ? rng() >> (rng() % 64) : rng();
}

struct Result {
  uint64_t v;
  uint16_t ccr;
  bool trap = false;
};
using Oracle = std::function<Result(uint64_t d, uint64_t s, uint16_t ccr)>;

Result keep_x(uint64_t v, uint16_t ccr) { return {v, static_cast<uint16_t>(nz(v) | (ccr & X))}; }
Result add(uint64_t d, uint64_t s, uint16_t ccr, bool x) {
  const unsigned in = x && (ccr & X) ? 1 : 0;
  const u128 u = u128{d} + s + in;
  const i128 i = i128{static_cast<int64_t>(d)} + static_cast<int64_t>(s) + in;
  const uint64_t v = static_cast<uint64_t>(u);
  uint16_t f = nz(v);
  if (x && !(ccr & Z)) f &= ~Z;
  if (u >> 64) f |= C | X;
  if (i != static_cast<int64_t>(v)) f |= V;
  return {v, f};
}
Result sub(uint64_t d, uint64_t s, uint16_t ccr, bool x) {
  const unsigned in = x && (ccr & X) ? 1 : 0;
  const i128 i = i128{static_cast<int64_t>(d)} - static_cast<int64_t>(s) - in;
  const uint64_t v = d - s - in;
  uint16_t f = nz(v);
  if (x && !(ccr & Z)) f &= ~Z;
  if (u128{d} < u128{s} + in) f |= C | X;
  if (i != static_cast<int64_t>(v)) f |= V;
  return {v, f};
}
Result shift(int fn, uint64_t d, int n, uint16_t ccr) {  // one bit at a time
  bool c = false;
  uint16_t x = ccr & X;
  for (int i = 0; i < n; ++i) {
    const bool left = fn == 0 || fn == 3;
    c = left ? d >> 63 : d & 1;
    const uint64_t in = fn == 2 ? d >> 63 : (fn >= 3 ? c : 0);
    d = left ? (d << 1) | in : (d >> 1) | (in << 63);
    if (fn <= 2) x = c ? X : 0;
  }
  return {d, static_cast<uint16_t>(nz(d) | (c ? C : 0) | x)};
}

void check(const char* name, int page, int fn, const Oracle& oracle, bool writes = true) {
  Cpu m;
  for (int i = 0; i < 3000; ++i) {
    const uint64_t d = value(), s = value();
    const uint16_t ccr = rng() & 31;
    const int mode = page == 1 && i % 2 ? 2 : 0;  // register and memory
    m.cpu.set_d64(3, d);
    m.cpu.set_d64(5, s);
    m.cpu.a[5] = 0x4000;
    m.ram.w64(0x4000, s);
    const uint16_t f = m.run({0x4E7C, ext(page, fn, page == 1 && fn == 11 ? 0 : 3, mode, 5)}, ccr);
    const Result r = oracle(d, s, ccr);
    if (r.trap) {
      expect(m.trapped(5) && m.cpu.d64(3) == d, name);
      continue;
    }
    expect(m.cpu.pc == kCode + 4 && m.cpu.d64(3) == (writes ? r.v : d) && f == r.ccr && m.cpu.d64(5) == s, name);
  }
}

void test_arithmetic() {
  check("CMP.Q", 1, 0, [](auto d, auto s, auto c) { auto r = sub(d, s, c, false); r.ccr = static_cast<uint16_t>((r.ccr & ~X) | (c & X)); return r; }, false);
  check("ADDX.Q", 1, 1, [](auto d, auto s, auto c) { return add(d, s, c, true); });
  check("SUBX.Q", 1, 2, [](auto d, auto s, auto c) { return sub(d, s, c, true); });
  check("ADDF.Q", 1, 3, [](auto d, auto s, auto c) { return add(d, s, c, false); });
  check("SUBF.Q", 1, 4, [](auto d, auto s, auto c) { return sub(d, s, c, false); });
  check("MULHU.Q", 1, 5, [](auto d, auto s, auto c) { return keep_x(static_cast<uint64_t>((u128{d} * s) >> 64), c); });
  check("MULHS.Q", 1, 6, [](auto d, auto s, auto c) {
    return keep_x(static_cast<uint64_t>((i128{static_cast<int64_t>(d)} * static_cast<int64_t>(s)) >> 64), c);
  });
  const auto divide = [](bool is_signed, bool rem) {
    return [=](uint64_t d, uint64_t s, uint16_t c) -> Result {
      if (s == 0) return {d, 0, true};
      const i128 a = is_signed ? i128{static_cast<int64_t>(d)} : i128{d}, b = is_signed ? i128{static_cast<int64_t>(s)} : i128{s};
      const i128 q = rem ? a % b : a / b;
      if (is_signed && q == (i128{1} << 63)) return {d, static_cast<uint16_t>((c & ~C) | V)};
      return keep_x(static_cast<uint64_t>(q), c);
    };
  };
  check("DIVU.Q", 1, 7, divide(false, false));
  check("DIVS.Q", 1, 8, divide(true, false));
  check("REMU.Q", 1, 9, divide(false, true));
  check("REMS.Q", 1, 10, divide(true, true));
  check("TST.Q", 1, 11, [](auto, auto s, auto c) { return keep_x(s, c); }, false);

  const char* const shifts[] = {"LSL.Q", "LSR.Q", "ASR.Q", "ROL.Q", "ROR.Q"};
  for (int fn = 0; fn < 5; ++fn) check(shifts[fn], 3, fn, [fn](auto d, auto s, auto c) { return shift(fn, d, s & 63, c); });

  const auto logic = [](std::function<uint64_t(uint64_t)> f) { return [f](uint64_t, uint64_t s, uint16_t c) { return keep_x(f(s), c); }; };
  check("NEG.Q", 4, 0, [](auto, auto s, auto c) { return sub(0, s, c, false); });
  check("NOT.Q", 4, 1, logic([](uint64_t s) { return ~s; }));
  check("ABS.Q", 4, 2, [](auto, auto s, auto c) {
    auto r = keep_x(static_cast<int64_t>(s) < 0 ? 0 - s : s, c);
    if (s == uint64_t{1} << 63) r.ccr |= V;
    return r;
  });
  check("EXTS.L", 4, 3, logic([](uint64_t s) { return static_cast<uint64_t>(int64_t{static_cast<int32_t>(s)}); }));
  check("EXTU.L", 4, 4, logic([](uint64_t s) { return uint64_t{static_cast<uint32_t>(s)}; }));
  check("EXTS.W", 4, 5, logic([](uint64_t s) { return static_cast<uint64_t>(int64_t{static_cast<int16_t>(s)}); }));
  check("EXTS.B", 4, 6, logic([](uint64_t s) { return static_cast<uint64_t>(int64_t{static_cast<int8_t>(s)}); }));
  check("BSWAP.Q", 4, 7, logic([](uint64_t s) { return __builtin_bswap64(s); }));
  const auto count = [](int from, int step) {
    return [=](uint64_t s) {
      uint64_t n = 0;
      for (int b = from; b >= 0 && b < 64 && !((s >> b) & 1); b += step) ++n;
      return n;
    };
  };
  check("CLZ.Q", 4, 8, logic(count(63, -1)));
  check("CTZ.Q", 4, 9, logic(count(0, 1)));
  check("POPCNT.Q", 4, 10, logic([](uint64_t s) { uint64_t n = 0; for (; s; s >>= 1) n += s & 1; return n; }));
  // The first version's instructions keep their flags.
  for (int fn : {0, 1, 2, 3, 4, 5, 7}) {
    check("page 0", 0, fn, [fn](auto d, auto s, auto c) {
      const uint64_t v[] = {s, d + s, d - s, d & s, d | s, d ^ s, 0, d * s};
      return keep_x(v[fn], c);
    });
  }
}

void test_immediate_forms() {
  Cpu m;
  for (int n = 0; n < 64; ++n) {
    const uint64_t d = value();
    const uint16_t ccr = rng() & 31;
    for (int fn = 0; fn < 12; ++fn) {
      m.cpu.set_d64(2, d);
      const uint16_t f = m.run({0x4E7D, static_cast<uint16_t>(ext(2, fn, 2, 0, 0) | n)}, ccr);
      Result r = fn < 5 ? shift(fn, d, n, ccr) : keep_x(fn == 5 ? d + n : fn == 6 ? d - n : n, ccr);
      if (fn >= 8) {
        const uint64_t bit = uint64_t{1} << n;
        const uint64_t v[] = {d, d ^ bit, d & ~bit, d | bit};
        r = {v[fn - 8], static_cast<uint16_t>((ccr & ~Z) | (d & bit ? 0 : Z))};
      }
      expect(m.cpu.d64(2) == r.v && f == r.ccr, "shift, bit and small constant with an immediate number");
      if (fn >= 8) {
        m.cpu.set_d64(2, d);
        m.cpu.set_d64(6, static_cast<uint64_t>(n) + (rng() << 6));
        const uint16_t f2 = m.run({0x4E7C, ext(3, fn, 2, 0, 6)}, ccr);
        expect(m.cpu.d64(2) == r.v && f2 == r.ccr, "bit instruction with the number in a register");
      }
    }
  }
  for (int cc = 0; cc < 16; ++cc) {  // MOVcc must agree with Scc
    for (uint16_t ccr = 0; ccr < 32; ++ccr) {
      m.cpu.d[0] = 0;
      m.run({static_cast<uint16_t>(0x50C0 | (cc << 8))}, ccr);
      const bool yes = (m.cpu.d[0] & 0xFF) != 0;
      m.cpu.set_d64(1, 1111), m.cpu.set_d64(4, kHigh * 9);
      const uint16_t f = m.run({0x4E7C, ext(6, cc, 1, 0, 4)}, ccr);
      expect(m.cpu.d64(1) == (yes ? kHigh * 9 : 1111) && f == ccr, "MOVcc.Q follows the condition and keeps the flags");
    }
  }
  m.cpu.set_d64(1, 5), m.cpu.set_d64(4, kHigh * 9);
  m.run({0x4E7C, ext(4, 11, 1, 0, 4)});
  expect(m.cpu.d64(1) == kHigh * 9 && m.cpu.d64(4) == 5, "EXG.Q");
}

void test_addressing() {
  Cpu m;
  const uint64_t v = 0x0123456789ABCDEFu;
  m.ram.w64(0x4000, v);
  const auto load = [&](std::vector<uint16_t> tail, int mode, int reg) {
    m.cpu.set_d64(0, 0);
    tail.insert(tail.begin(), {0x4E7C, ext(0, 0, 0, mode, reg)});
    m.run(tail);
    return m.cpu.d64(0) == v && m.cpu.pc == kCode + tail.size() * 2;
  };
  m.cpu.a[1] = 0x4000;
  expect(load({}, 3, 1) && m.cpu.a[1] == 0x4008, "(An)+ moves on by 8");
  expect(load({}, 4, 1) && m.cpu.a[1] == 0x4000, "-(An) moves back by 8");
  m.cpu.a[1] = 0x3FF0;
  expect(load({0x0010}, 5, 1), "(d16,An)");
  m.cpu.d[2] = 8;
  expect(load({0x2808}, 6, 1), "(d8,An,Xn)");
  expect(load({0x4000}, 7, 0), "(xxx).W");
  expect(load({0x0000, 0x4000}, 7, 1), "(xxx).L");
  expect(load({0x2FFC}, 7, 2), "(d16,PC)");
  expect(load({0x0123, 0x4567, 0x89AB, 0xCDEF}, 7, 4), "#<quadword>");
  m.cpu.a[1] = 0x5008;
  m.cpu.set_d64(0, v);
  m.run({0x4E7C, ext(0, 6, 0, 4, 1)});
  expect(m.ram.r64(0x5000) == v && m.cpu.a[1] == 0x5000, "MOVE.Q Dn,-(An)");

  for (int i = 0; i < 8; ++i) m.cpu.set_d64(i, v * static_cast<uint64_t>(i + 1));
  m.cpu.a[2] = 0x6040;
  m.run({0x4E7C, ext(5, 12, 0, 4, 2)});
  expect(m.cpu.a[2] == 0x6000 && m.ram.r64(0x6000) == v && m.ram.r64(0x6038) == v * 8, "SAVE64 -(An)");
  for (int i = 0; i < 8; ++i) m.cpu.set_d64(i, 0);
  m.run({0x4E7C, ext(5, 13, 0, 3, 2)});
  bool same = m.cpu.a[2] == 0x6040;
  for (int i = 0; i < 8; ++i) same = same && m.cpu.d64(i) == v * static_cast<uint64_t>(i + 1);
  expect(same, "REST64 (An)+");
}

void test_high_memory() {
  Cpu m;
  const uint64_t v = 0x8123456789ABCDEFu, at = kHigh + kHighSize - 8;
  for (int size : {0, 1, 2, 3}) {
    const int bytes = 1 << size;
    const uint64_t mask = size == 3 ? ~uint64_t{0} : (uint64_t{1} << (8 * bytes)) - 1;
    for (const uint64_t base : {at, uint64_t{0x7000}}) {
      m.cpu.set_d64(1, base + static_cast<uint64_t>(bytes)), m.cpu.set_d64(0, v);
      m.run({0x4E7C, ext(5, 8 + size, 0, 4, 1)});
      expect(m.cpu.d64(1) == base, "ST64 -(Dn) moves the pointer back");
      m.cpu.set_d64(0, 0);
      m.run({0x4E7C, ext(5, size == 3 ? 6 : size, 0, 3, 1)});
      expect(m.cpu.d64(0) == (v & mask) && m.cpu.d64(1) == base + static_cast<uint64_t>(bytes), "LD64 (Dn)+");
      if (size < 3) {
        m.cpu.set_d64(1, base);
        m.run({0x4E7C, ext(5, 3 + size, 0, 2, 1)});
        const int s = 64 - 8 * bytes;
        expect(m.cpu.d64(0) == static_cast<uint64_t>(static_cast<int64_t>(v << s) >> s), "LD64S extends the sign");
      }
    }
  }
  const uint64_t info[] = {kHigh, kHighSize, kHigh + kShared, kHighSize - kShared, 0xFE03};
  for (int i = 0; i < 5; ++i) {
    m.run({0x4E7C, ext(0, 10, 0, i, 0)});
    expect(m.cpu.d64(0) == info[i], "GETMEM64");
  }
  for (const auto& [addr, left] : std::vector<std::pair<uint64_t, uint64_t>>{
           {at, 8}, {kHigh, kHighSize}, {kHigh - 1, 0}, {at + 8, 0}, {0x4000, 0}, {~uint64_t{0}, 0}}) {
    m.cpu.set_d64(1, addr);
    m.run({0x4E7C, ext(5, 7, 0, 2, 1)});
    expect(m.cpu.d64(0) == left, "PROBE64");
  }
  // No memory: an access error, and neither registers nor memory change.
  const auto before = m.ram.mem;
  for (uint64_t bad : {at + 1, at + 8, kHigh * 2, ~uint64_t{0}, kHigh - 4, uint64_t{1} << 63}) {
    for (uint16_t e : {ext(0, 8, 0, 0, 1), ext(0, 9, 0, 0, 1), ext(5, 6, 0, 3, 1), ext(5, 11, 0, 2, 1)}) {
      m.cpu.set_d64(0, v), m.cpu.set_d64(1, bad);
      m.run({0x4E7C, e});
      expect(m.trapped(2) && m.cpu.d64(0) == v && m.cpu.d64(1) == bad, "access error for an address without memory");
    }
  }
  expect(std::equal(before.begin(), before.begin() + 0x1000, m.ram.mem.begin()) && !std::any_of(m.ram.high.begin(), m.ram.high.end() - 8, [](uint8_t b) { return b; }),
         "a refused access writes nowhere");
}

void test_copy() {
  Cpu m;
  const uint32_t n = 3000;
  for (uint32_t i = 0; i < n * 8; ++i) m.ram.high[i] = static_cast<uint8_t>(rng());
  const auto setup = [&] { m.cpu.set_d64(0, 0x700000000u + n), m.cpu.set_d64(1, kHigh), m.cpu.set_d64(2, kHigh + 0x8000); };
  setup();
  // User mode, with a level 3 interrupt after the first piece whose handler uses the same registers.
  m.start({0x4E7C, ext(0, 11, 0, 0, 1), 0x7001}, 0x0000);
  const uint32_t h = handler(27);
  const uint16_t body[] = {0x48E7, 0xFF00, 0x4E7C, static_cast<uint16_t>(ext(2, 7, 1, 0, 0) | 9), 0x4E7C, static_cast<uint16_t>(ext(2, 3, 1, 0, 0) | 40), 0x4CDF, 0x00FF, 0x4E73};
  for (size_t i = 0; i < 9; ++i) m.ram.w16(h + static_cast<uint32_t>(i) * 2, body[i]);
  m.ram.ipl = 3;
  m.cpu.step();
  expect(m.cpu.pc == h, "an interrupt gets in between the pieces of COPY64");
  m.ram.ipl = 0;
  int steps = 0;
  while (m.cpu.pc != kCode + 4 && ++steps < 100) m.cpu.step();
  expect(std::equal(m.ram.high.begin(), m.ram.high.begin() + n * 8, m.ram.high.begin() + 0x8000), "COPY64 copies everything after an interrupt");
  expect(m.cpu.d64(1) == kHigh + n * 8 && m.cpu.d64(2) == kHigh + 0x8000 + n * 8 && m.cpu.d64(0) == 0x700000000u + n, "COPY64 moves both pointers on and keeps the count");
  // A range that runs past the end is refused as a whole.
  setup();
  m.cpu.set_d64(2, kHigh + kHighSize - 800);
  const auto high = m.ram.high;
  m.run({0x4E7C, ext(0, 11, 0, 0, 1)});
  expect(m.trapped(2) && m.ram.high == high && m.cpu.d64(1) == kHigh, "COPY64 past the end copies nothing");
  // Overlapping, upwards by one quadword: repeats the first one, as it always did.
  setup();
  m.cpu.set_d64(0, 600), m.cpu.set_d64(2, kHigh + 8);
  m.start({0x4E7C, ext(0, 11, 0, 0, 1)});
  m.cpu.step(), m.cpu.step();
  bool repeats = true;
  for (int i = 8; i < 601 * 8; ++i) repeats = repeats && m.ram.high[static_cast<size_t>(i)] == m.ram.high[static_cast<size_t>(i % 8)];
  expect(repeats, "overlapping COPY64");
}

void test_guards() {
  Cpu m;
  // Everything that is not defined is an illegal instruction without any other effect.
  int defined = 0;
  for (uint32_t e = 0; e < 0x10000; ++e) {
    const int fn = static_cast<int>(e >> 12), dn = (e >> 9) & 7, page = (e >> 6) & 7, mode = (e >> 3) & 7, reg = e & 7;
    const bool ea = mode != 1 && (mode != 7 || reg <= 4), store = mode >= 2 && (mode != 7 || reg <= 1);
    bool good = false;
    if (page == 0) {
      good = fn == 6 ? store : fn < 8 ? ea : fn == 10 ? mode <= 4 && reg == 0 : fn < 14 && mode == 0;
      if (fn == 11 && (dn == reg || dn == ((reg + 1) & 7))) good = false;
    } else if (page == 1) good = ea && (fn < 11 || (fn == 11 && dn == 0));
    else if (page == 2) good = fn < 12;
    else if (page == 3) good = mode == 0 && fn < 12 && (fn < 5 || fn > 7);
    else if (page == 4) good = mode == 0 && fn < 12;
    else if (page == 5) good = fn < 12 ? mode == 2 || (fn != 7 && (mode == 3 || mode == 4)) : dn == 0 && ((fn == 12 && mode == 4) || (fn == 13 && mode == 3));
    else if (page == 6) good = mode == 0;
    else if (fn < 2) good = (e & 63) < 7;  // page 7, the MMU
    else if (fn == 2) good = dn == 0 && (mode == 2 || (e & 63) == 0);
    else good = fn <= 8 && mode == 2;
    defined += good;
    for (int i = 0; i < 8; ++i) m.cpu.set_d64(i, 0x100000060u), m.cpu.a[i] = 0x4000;
    m.ram.w64(0x4000, 3);
    m.ram.w64(0x60, 3);
    m.run({0x4E7C, static_cast<uint16_t>(e), 0x0060, 0x0060, 0x0060, 0x0060});
    const bool trap = m.trapped(4);
    if (trap == good) std::fprintf(stderr, "extension word %04X\n", e);
    expect(trap != good, "defined instructions run and the others trap");
    if (trap) {
      bool same = m.ram.r32(kStack - 6) == kCode;
      for (int i = 0; i < 7; ++i) same = same && m.cpu.a[i] == 0x4000;
      for (int i = 0; i < 8; ++i) same = same && m.cpu.d64(i) == 0x100000060u;
      expect(same, "an illegal instruction changes nothing and its address is in the frame");
    }
  }
  std::printf("%d extension words are defined\n", defined);

  // Other processors, and a 68060 with the extension off, do not have the instructions.
  using Model = a500::Bus::CpuModel;
  for (Model model : {Model::M68000, Model::M68030, Model::M68040, Model::M68060, Model::M68080}) {
    m.ram.model = model;
    m.ram.ext = model != Model::M68060;
    m.cpu.set_d64(0, 7);
    m.run({0x4E7C, ext(2, 7, 0, 0, 5)});
    expect(m.trapped(4) && m.cpu.d[0] == 7, "$4E7C is illegal on every other processor");
  }
}

// The MMU of page 7. Registers: 0 TC64, 1 URP64, 2 SRP64, 3 and 4 TT64, 5 MMUSR64, 6 FAR64.
struct MmuCpu : Cpu {
  void set(int rc, uint64_t v) {
    cpu.set_d64(7, v);
    run({0x4E7C, ext(7, 1, 7, rc >> 3, rc & 7)});
  }
  uint64_t get(int rc) {
    run({0x4E7C, ext(7, 0, 7, rc >> 3, rc & 7)});
    return cpu.d64(7);
  }
  // One instruction with D1.Q as its address and D0.Q as its data
  void op(uint16_t e, uint64_t addr, uint64_t data = 0, bool user = false) {
    cpu.set_d64(1, addr), cpu.set_d64(0, data);
    start({0x4E7C, e}, user ? 0 : 0x2700);
    cpu.step();
  }
  uint64_t descriptor(uint64_t at) { return at >= kHigh ? high64(at) : ram.r64(static_cast<uint32_t>(at)); }
  uint64_t high64(uint64_t at) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | ram.high[at - kHigh + static_cast<uint64_t>(i)];
    return v;
  }
  void table(uint64_t at, uint64_t v) {
    if (at < kHigh) return ram.w64(static_cast<uint32_t>(at), v);
    for (int i = 7; i >= 0; --i, v >>= 8) ram.high[at - kHigh + static_cast<uint64_t>(i)] = static_cast<uint8_t>(v);
  }
};

void test_mmu() {
  const uint16_t load = ext(5, 6, 0, 2, 1), store = ext(5, 11, 0, 2, 1);
  const uint16_t testr = ext(7, 3, 0, 2, 1), testw = ext(7, 4, 0, 2, 1), plpar = ext(7, 5, 0, 2, 1), plpaw = ext(7, 6, 0, 2, 1);
  const uint16_t ldphys = ext(7, 7, 0, 2, 1), stphys = ext(7, 8, 0, 2, 1);
  MmuCpu m;
  for (int rc = 0; rc < 7; ++rc) m.set(rc, 0x1234567800000000u + static_cast<uint64_t>(rc));
  bool same = true;
  for (int rc = 0; rc < 7; ++rc) same = same && m.get(rc) == 0x1234567800000000u + static_cast<uint64_t>(rc);
  expect(same, "MOVEC.Q writes and reads the MMU registers");
  for (int fn = 0; fn <= 8; ++fn) {
    m.op(ext(7, fn, 0, fn == 2 || fn < 2 ? 0 : 2, fn == 2 ? 0 : 1), kHigh, 5, true);
    expect(m.trapped(8) && m.cpu.d64(0) == 5 && m.ram.r32(kStack - 6) == kCode, "a user program cannot use the MMU instructions");
  }
  m.cpu.reset();
  expect(m.get(0) == 0 && m.get(1) == 0 && m.get(6) == 0, "a reset switches the MMU off");

  // 4 KB pages at $123_45678000, with the tables in low memory or above 4 GB
  const uint64_t va = 0x12345678000u, data = 0xFEDCBA9876543210u;
  for (const uint64_t tables : {uint64_t{0x20000}, kHigh + 0x8000}) {
    const uint64_t l1 = tables, l2 = tables + 0x1000, l3 = tables + 0x2000, l4 = tables + 0x3000;
    const uint64_t d1 = l1 + (va >> 39 & 511) * 8, d2 = l2 + (va >> 30 & 511) * 8, d3 = l3 + (va >> 21 & 511) * 8, d4 = l4 + (va >> 12 & 511) * 8;
    m.cpu.reset();
    m.cpu.dfc = 5;
    std::fill(m.ram.high.begin(), m.ram.high.end(), uint8_t{0});
    m.table(d1, l2 | 1), m.table(d2, l3 | 1), m.table(d3, l4 | 1);
    m.table(d4, (kHigh + 0x2000) | 1);
    m.table(d4 + 8, 0x40000 | 1);  // the next page is in low memory
    m.set(1, l1), m.set(2, l1);
    m.op(load, va);
    expect(m.trapped(2) && m.get(6) == va && (m.get(5) & 0x20), "without TC64 a virtual address has no memory");
    m.set(0, 0x8000);
    m.op(testw, va + 0x123);
    expect(m.cpu.d64(0) == ((kHigh + 0x2000) | 0x101) && m.get(5) == m.cpu.d64(0) && m.descriptor(d4) == ((kHigh + 0x2000) | 1),
           "PTESTW64 tells where a page is and marks nothing");
    m.op(load, va);
    expect(!m.trapped(2) && m.cpu.d64(0) == 0 && m.descriptor(d1) == (l2 | 9) && m.descriptor(d4) == ((kHigh + 0x2000) | 9), "a read sets U");
    m.op(store, va + 0x10, data);
    expect(m.high64(kHigh + 0x2010) == data && m.descriptor(d4) == ((kHigh + 0x2000) | 0x19) && m.descriptor(d3) == (l4 | 9), "a write goes to the page and sets M");
    m.op(ldphys, kHigh + 0x2010);
    expect(m.cpu.d64(0) == data, "LDPHYS.Q is not translated");
    m.op(stphys, 0x40100, data);
    m.op(load, va + 0x1100);
    expect(m.cpu.d64(0) == data && m.ram.r64(0x40100) == data, "a page can be in low memory");
    m.op(store, va + 0xFFD, data);
    m.op(load, va + 0xFFD);
    expect(m.cpu.d64(0) == data && m.ram.high[0x2FFD] == 0xFE && m.ram.r32(0x40000) == 0x98765432u && m.ram.mem[0x40004] == 0x10, "a quadword across two pages");
    for (int size : {0, 1, 2}) {  // the smaller loads and stores, across the same border
      const int bytes = 1 << size;
      const uint64_t at = va + 0x1000 - static_cast<uint64_t>(bytes > 1);
      m.op(ext(5, 8 + size, 0, 2, 1), at, data);
      m.op(ext(5, size, 0, 2, 1), at);
      expect(m.cpu.d64(0) == (data & ((uint64_t{1} << (8 * bytes)) - 1)), "small accesses across two pages");
    }
    m.op(plpaw, va + 0x1234);
    expect(m.cpu.d64(0) == 0x40234 && !m.trapped(2), "PLPAW64");

    // Protection
    m.table(d4 + 8, 0x40000 | 5);
    m.op(store, va + 0x1000, 1);
    expect(m.ram.r64(0x40000) == 1, "a changed table counts after a flush");
    m.op(ext(7, 2, 0, 0, 0), 0);
    m.op(store, va + 0xFFC, data);
    expect(m.trapped(2) && m.get(6) == va + 0x1000 && (m.get(5) & 0xFFF) == 0x104 && m.cpu.d64(0) != 0, "a write-protected page");
    expect(m.high64(kHigh + 0x2FF8) != 0 && m.ram.r64(0x40000) == 1, "half a store is never done");
    m.op(load, va + 0x1000);
    expect(m.cpu.d64(0) == 1, "a write-protected page can be read");
    m.op(plpaw, va + 0x1000, 77);
    expect(m.trapped(2) && m.cpu.d64(0) == 77, "PLPAW64 to a write-protected page");
    m.table(d3, l4 | 0x81);
    m.op(ext(7, 2, 0, 2, 1), va);
    m.op(load, va);
    expect(!m.trapped(2), "the system reads a page of its own");
    m.op(load, va, 5, true);
    expect(m.trapped(2) && m.cpu.d64(0) == 5 && m.cpu.pc == handler(2), "a user program does not");
    m.cpu.dfc = 1;
    m.op(testr, va);
    expect((m.cpu.d64(0) & 0xFFF) == 0x090, "PTESTR64 looks for the space in DFC");
    m.cpu.dfc = 5;
    m.op(plpar, va);
    expect(m.cpu.d64(0) == kHigh + 0x2000, "PLPAR64");

    // The user's own tables
    m.table(d3, l4 | 1);
    m.set(1, l2);
    m.op(load, va, 5, true);
    expect(m.trapped(2) && (m.get(5) >> 9 & 7) == 1, "URP64 is for user programs, SRP64 for the system");
    m.set(1, l1);

    // Large pages
    m.table(d3, kHigh | 3);
    m.op(ext(7, 2, 0, 0, 0), 0);
    const uint64_t big = (va & ~uint64_t{0x1FFFFF}) + 0x2010;
    m.op(load, big);
    expect(m.cpu.d64(0) == data, "a page of 2 MB");
    m.op(load, big + kHighSize);
    expect(m.trapped(2) && (m.get(5) & 0x20), "a page without memory behind it");
    m.table(d2, kHigh | 3);
    m.op(ext(7, 2, 0, 0, 0), 0);
    m.op(testr, (va & ~uint64_t{0x3FFFFFFF}) + 0x2010);
    expect(m.cpu.d64(0) == ((kHigh + 0x2000) | 1), "a page of 1 GB");

    // Invalid descriptors, by level
    m.table(d2, l3 | 1), m.table(d3, l4 | 1);
    int level = 1;
    for (const uint64_t d : {d1, d2, d3, d4}) {
      const uint64_t was = m.descriptor(d);
      for (const uint64_t bad : {was & ~uint64_t{1}, was | uint64_t{1} << 48}) {
        m.table(d, bad);
        m.op(ext(7, 2, 0, 0, 0), 0);
        m.op(load, va, 9);
        expect(m.trapped(2) && (m.get(5) >> 9 & 7) == static_cast<uint64_t>(level), "MMUSR64 names the level of an invalid descriptor");
      }
      m.table(d, was);
      ++level;
    }
    for (const uint64_t far : {va | uint64_t{1} << 48, ~uint64_t{7}}) {
      m.op(load, far);
      expect(m.trapped(2) && m.get(6) == far && (m.get(5) >> 9 & 7) == 5, "addresses have 48 bits");
    }

    // Transparent translation: $1_00000000 for the system only, and read-only for all
    m.set(3, kHigh | 32 << 16 | 0xA000);
    m.op(load, kHigh + 0x2010);
    expect(m.cpu.d64(0) == data, "TT64 lets an address through");
    m.op(load, kHigh + 0x2010, 3, true);
    expect(m.trapped(2), "TT64 for the system only");
    m.set(4, kHigh | 32 << 16 | 0xC004);
    m.op(load, kHigh + 0x2010, 3, true);
    expect(m.cpu.d64(0) == data, "TT64 for both");
    m.op(store, kHigh + 0x2010, 3, true);
    expect(m.trapped(2) && m.high64(kHigh + 0x2010) == data, "TT64 with write protection");
    // Below 4 GB nothing changes
    m.op(store, 0x50000, data);
    m.op(load, 0x50000, 0, true);
    expect(m.cpu.d64(0) == data, "addresses below 4 GB are left to the 68060's own MMU");
    m.op(testr, 0x50000);
    expect(m.cpu.d64(0) == 0, "PTESTR64 below 4 GB");
    m.op(load, kHigh - 4);
    expect(m.trapped(2), "no quadword across the 4 GB border");
  }
}

// COPY64 through the tables, with a page that the access error handler brings in.
void test_mmu_copy() {
  MmuCpu m;
  const uint64_t va = uint64_t{7} << 32;
  m.table(0x20000, 0x21000 | 1), m.table(0x21000 + 28 * 8, 0x22000 | 1), m.table(0x22000, 0x23000 | 1);
  for (uint64_t i = 0; i < 8; ++i) m.table(0x23000 + i * 8, (kHigh + (7 - i) * 0x1000) | 1);  // pages in the opposite order
  for (uint64_t i = 8; i < 12; ++i) m.table(0x23000 + i * 8, (0x60000 + i * 0x1000) | 1);
  m.set(1, 0x20000), m.set(2, 0x20000), m.set(0, 0x8000);
  for (const uint64_t skew : {0, 8, 3}) {
    for (const uint64_t to_skew : {0, 16, 5}) {
      for (auto& b : m.ram.high) b = static_cast<uint8_t>(rng());
      const uint64_t from = va + skew, to = va + 0x8000 + to_skew, n = 1500;
      m.table(0x23000 + 2 * 8, (kHigh + 5 * 0x1000));  // not there
      m.table(0x23000 + 10 * 8, (0x6A000 | 5));        // write-protected
      m.op(ext(7, 2, 0, 0, 0), 0);
      m.cpu.set_d64(0, n), m.cpu.set_d64(1, from), m.cpu.set_d64(2, to);
      m.start({0x4E7C, ext(0, 11, 0, 0, 1), 0x4E71}, 0);
      int faults = 0, steps = 0;
      while (m.cpu.pc != kCode + 4 && ++steps < 200) {
        m.cpu.step();
        if (!m.trapped(2)) continue;
        ++faults;
        const uint64_t page = (m.cpu.mmu64_.fault_address - va) >> 12;
        m.table(0x23000 + page * 8, m.descriptor(0x23000 + page * 8) % 0x1000 == 5 ? 0x6A001 : (kHigh + 0x5000) | 1);
        m.cpu.mmu64_flush();
        m.ram.w16(handler(2), 0x4E73);
      }
      const auto at = [&](uint64_t a) { const uint64_t p = m.cpu.walk_64(a, false, false, false) & ~uint64_t{0xFFF}; return p >= kHigh ? m.ram.high[p - kHigh + (a & 0xFFF)] : m.ram.mem[p + (a & 0xFFF)]; };
      bool good = faults == 2 && m.cpu.d64(1) == from + n * 8 && m.cpu.d64(2) == to + n * 8 && m.cpu.d64(0) == n;
      for (uint64_t i = 0; i < n * 8; ++i) good = good && at(from + i) == at(to + i);
      expect(good, "COPY64 goes on after the access errors of two pages");
    }
  }
}

// The 68060's own MMU: M is set by the first write, also when a read came before.
void test_modified_bit() {
  Cpu m;
  m.ram.w32(0x20000, 0x20200 | 3), m.ram.w32(0x20200, 0x20400 | 3);
  for (uint32_t i = 0; i < 64; ++i) m.ram.w32(0x20400 + i * 4, i << 12 | 1);
  m.cpu.configure_mmu(0x20000, 0x8000, 0);
  m.cpu.a[0] = 0x6000;
  m.start({0x2010, 0x2080}, 0);  // move.l (a0),d0; move.l d0,(a0)
  m.cpu.step();
  expect((m.ram.r32(0x20400 + 6 * 4) & 0x1F) == 9, "a read sets U only");
  m.cpu.step();
  expect((m.ram.r32(0x20400 + 6 * 4) & 0x1F) == 0x19, "a write after it sets M");
}

void test_task_switch() {
  // What exec does: a timer interrupt, then an RTE to another task with its own stack, and
  // later one back to the first. The upper halves must follow the tasks.
  Cpu m;
  for (bool other_uses_them : {true, false}) {
    for (int i = 0; i < 8; ++i) m.cpu.set_d64(i, 0xA00000000u * static_cast<uint64_t>(i + 1) + 1);
    m.start({0x4E71, 0x4E71}, 0);
    m.ram.w16(handler(27), 0x4E73);
    m.ram.ipl = 3;
    m.cpu.step();
    m.ram.ipl = 0;
    const uint32_t frame = m.cpu.a[7], back = m.ram.r32(frame + 2);
    m.cpu.usp = other_uses_them ? 0xB000 : 0xC000;  // the other task
    m.ram.w32(frame + 2, 0x3000);
    m.cpu.step();
    bool zero = m.cpu.pc == 0x3000;
    for (uint32_t h : m.cpu.d_hi) zero = zero && h == 0;
    expect(zero, "a task does not see another one's upper halves");
    if (other_uses_them) m.cpu.set_d64(0, 0xB00000000u);
    m.ram.w16(0x3000, 0x4E71);
    m.ram.ipl = 3;
    m.cpu.step();
    m.ram.ipl = 0;
    m.cpu.usp = kUser;
    m.ram.w32(m.cpu.a[7] + 2, back);
    m.cpu.step();
    bool same = m.cpu.pc == back;
    for (int i = 0; i < 8; ++i) same = same && m.cpu.d_hi[i] == 10u * static_cast<uint32_t>(i + 1);
    expect(same, "the upper halves come back with the task");
  }
  // A trap handler that uses 64-bit registers, and supervisor code that is interrupted.
  m.cpu.set_d64(4, 0x1234567800000000u);
  m.start({0x4E40});
  m.ram.w16(handler(32), 0x4E7C), m.ram.w16(handler(32) + 2, static_cast<uint16_t>(ext(2, 7, 4, 0, 0) | 1)), m.ram.w16(handler(32) + 4, 0x4E73);
  m.cpu.step(), m.cpu.step(), m.cpu.step();
  expect(m.cpu.pc == kCode + 2 && m.cpu.d_hi[4] == 0x12345678u, "a trap handler cannot damage the upper halves");
  // Tasks that never come back do not fill the memory.
  for (uint32_t i = 0; i < 20000; ++i) {
    m.cpu.set_d64(4, 0x1234567800000000u);
    m.start({0x4E40}, 0);
    m.cpu.a[7] = m.cpu.usp = 0x10000 + i * 8;
    m.cpu.step();
  }
  m.cpu.step(), m.cpu.step();
  expect(m.cpu.d_hi[4] == 0x12345678u, "the latest state survives many abandoned ones");
}

constexpr uint8_t kMem64[] = {
#include "../src/host/lib68060_mem64.inc"
};

// The allocator of 68060.library (guest/lib68060), against a map of the bytes in use.
void test_allocator() {
  constexpr uint32_t kLib = 0x20000, kExec = 0x21000, kAt = 0x22000, kSize = kHighSize - kShared;
  constexpr uint64_t kStart = kHigh + kShared;
  Cpu m;
  for (size_t i = 0; i < sizeof(kMem64); ++i) m.ram.write8(kAt + static_cast<uint32_t>(i), kMem64[i]);
  int forbidden = 0;
  m.ram.w16(kExec - 132, 0x4E75), m.ram.w16(kExec - 138, 0x4E75);
  m.ram.w32(kLib + 34, kExec);
  m.ram.w64(kLib + 42, kStart), m.ram.w64(kLib + 50, kSize);
  const auto call = [&](uint32_t entry, uint64_t a, uint64_t b, uint32_t a0 = 0) {
    m.start({0x4E71});
    for (int i = 0; i < 8; ++i) m.cpu.set_d64(i, 0xDEAD0000BEEF0000u + static_cast<uint64_t>(i));
    m.cpu.d[0] = static_cast<uint32_t>(a >> 32), m.cpu.d[1] = static_cast<uint32_t>(a);
    m.cpu.d[2] = static_cast<uint32_t>(b >> 32), m.cpu.d[3] = static_cast<uint32_t>(b);
    const uint32_t d2 = m.cpu.d[2], d3 = m.cpu.d[3], d7 = m.cpu.d[7];
    m.cpu.a[0] = a0, m.cpu.a[6] = kLib;
    m.cpu.a[7] -= 4, m.ram.w32(m.cpu.a[7], kCode);
    m.cpu.ssp = m.cpu.a[7];
    m.cpu.pc = kAt + entry * 4;
    for (int i = 0; i < 200000 && m.cpu.pc != kCode; ++i) {
      if (m.cpu.pc == kExec - 132) ++forbidden;
      if (m.cpu.pc == kExec - 138) --forbidden;
      m.cpu.step();
    }
    expect(m.cpu.pc == kCode && m.cpu.a[7] == kStack && m.cpu.a[6] == kLib && forbidden == 0, "the call returns");
    expect(m.cpu.d[2] == d2 && m.cpu.d[3] == d3 && m.cpu.d[7] == d7, "the call keeps d2-d7");
    return (static_cast<uint64_t>(m.cpu.d[0]) << 32) | m.cpu.d[1];
  };
  const auto alloc = [&](uint64_t n) { return call(1, n, 0); };
  const auto release = [&](uint64_t at, uint64_t n) { return call(2, at, n) >> 32; };
  expect(alloc(16) == 0 && release(kStart, 16) == 0 && call(3, 0, 0) == 0, "no memory without a 68060-64");
  call(0, 0, 0);
  m.ram.w32(kLib + 58, 0x30363034);
  expect(call(3, 0, 0, 0x30000) == kSize && m.ram.r64(0x30000) == kSize, "all of it is free at first");
  expect(alloc(0) == 0 && alloc(kSize + 1) == 0 && alloc(~uint64_t{0}) == 0 && alloc(uint64_t{1} << 33) == 0, "too much");
  expect(alloc(kSize) == kStart && alloc(1) == 0 && release(kStart, kSize) == 1, "all of it in one piece");

  std::mt19937 rng(64);
  std::vector<uint8_t> used(kSize / 16, 0);
  struct Block {
    uint64_t at, n;
  };
  std::vector<Block> blocks;
  for (int round = 0; round < 20000; ++round) {
    const auto units = [](uint64_t n) { return static_cast<size_t>((n + 15) / 16); };
    if (blocks.empty() || rng() % 9 > 3) {
      const uint64_t n = 1 + rng() % (rng() % 8 == 0 ? 20000 : 900);
      const uint64_t at = alloc(n);
      size_t longest = 0, run = 0;
      for (uint8_t u : used) run = u ? 0 : run + 1, longest = std::max(longest, run);
      expect((at != 0) == (longest >= units(n)), "memory is found if there is a piece as large");
      if (at == 0) continue;
      bool ok = at % 16 == 0 && at >= kStart && at - kStart + n <= kSize;
      for (size_t i = 0; ok && i < units(n); ++i) ok = used[(at - kStart) / 16 + i]++ == 0;
      expect(ok, "a piece is inside the memory and nobody else's");
      if (!ok) return;
      std::fill_n(m.ram.high.begin() + static_cast<long>(at - kHigh), n, uint8_t{0xEE});  // it is ours to write
      blocks.push_back({at, n});
    } else {
      const size_t k = rng() % blocks.size();
      const Block b = blocks[k];
      expect(release(b.at + 8, b.n) == 0 && release(b.at, kSize) == 0 && release(0x1000, 16) == 0 && release(kHigh, 16) == 0 &&
                 release(kHigh + kHighSize, 16) == 0 && release(b.at, ~uint64_t{0}) == 0 && release(b.at, 0) == 0,
             "what was never allocated is not freed");
      expect(release(b.at, b.n) == 1, "a piece is freed");
      expect(release(b.at, b.n) == 0, "and not twice");
      for (size_t i = 0; i < units(b.n); ++i) used[(b.at - kStart) / 16 + i] = 0;
      blocks[k] = blocks.back(), blocks.pop_back();
    }
    size_t left = 0, longest = 0, run = 0;
    for (uint8_t u : used) left += !u, run = u ? 0 : run + 1, longest = std::max(longest, run);
    expect(call(3, 0, 0, 0x30000) == left * 16 && m.ram.r64(0x30000) == longest * 16, "AvailMem64");
  }
  for (const Block& b : blocks) release(b.at, b.n);
  expect(m.ram.r64(kLib + 64) == kStart && m.ram.r64(kLib + 72) == kSize && alloc(kSize) == kStart, "everything joins again");
}

}  // namespace

int main() {
  test_allocator();
  test_arithmetic();
  test_immediate_forms();
  test_addressing();
  test_high_memory();
  test_copy();
  test_guards();
  test_mmu();
  test_mmu_copy();
  test_modified_bit();
  test_task_switch();
  std::printf("%d checks ok, %d failed\n", g_ok, g_failed);
  return g_failed ? 1 : 0;
}
