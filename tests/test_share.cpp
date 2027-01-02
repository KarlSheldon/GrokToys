// The PC's folder as the volume PC: (src/host/pc_share.cpp): requests of AmigaDOS as L:pc-handler hands them over.
#include "a500/pc_share.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace {

int failures = 0;
void expect(bool ok, const char* what) {
  if (ok) return;
  ++failures;
  std::printf("FAIL: %s\n", what);
}

constexpr uint32_t kTrue = 0xFFFFFFFFu, kShared = 0xFFFFFFFEu, kExclusive = 0xFFFFFFFFu;

struct Amiga {
  static constexpr uint32_t kBase = 0x1000;
  static constexpr uint32_t kControl = kBase, kPacket = kBase + 0x40, kNames = kBase + 0x100, kFib = kBase + 0x400, kInfo = kBase + 0x600, kHandle = kBase + 0x700,
                            kLocks = kBase + 0x1000, kData = kBase + 0x4000;
  std::vector<uint8_t> mem = std::vector<uint8_t>(0x20000);
  a500::PcShare share;
  uint32_t error = 0, locks = 0;

  // on_card: memory that the emulator has in no one piece, so everything goes through copies
  explicit Amiga(const fs::path& dir, bool on_card = false) {
    const auto s = dir.u8string();
    const auto at = [this](uint32_t a, size_t n) -> uint8_t* { return a >= kBase && a - kBase <= mem.size() && n <= mem.size() - (a - kBase) ? &mem[a - kBase] : nullptr; };
    const auto copy = [at](uint32_t a, uint8_t* data, size_t n, bool to_amiga) {
      uint8_t* p = at(a, n);
      if (p && to_amiga) std::copy_n(data, n, p);
      else if (p) std::copy_n(p, n, data);
      return p != nullptr;
    };
    if (on_card) share.configure(std::string(s.begin(), s.end()), [](uint32_t, size_t) -> uint8_t* { return nullptr; }, copy);
    else share.configure(std::string(s.begin(), s.end()), at);
    call_start();
  }
  void call_start() {
    put(kControl, 0);
    share.call(kControl);
    put(kControl + 12, 0x111), put(kControl + 16, 0x222);
  }
  void put(uint32_t a, uint32_t v) { for (int i = 0; i < 4; ++i) mem[a - kBase + i] = static_cast<uint8_t>(v >> (24 - 8 * i)); }
  uint32_t get(uint32_t a) const { return uint32_t{mem[a - kBase]} << 24 | uint32_t{mem[a - kBase + 1]} << 16 | uint32_t{mem[a - kBase + 2]} << 8 | mem[a - kBase + 3]; }
  uint32_t name(const std::string& s, int slot = 0) {
    const uint32_t a = kNames + 0x100 * static_cast<uint32_t>(slot);
    mem[a - kBase] = static_cast<uint8_t>(s.size());
    std::memcpy(&mem[a - kBase + 1], s.data(), s.size());
    return a >> 2;
  }
  uint32_t packet(uint32_t type, uint32_t a1 = 0, uint32_t a2 = 0, uint32_t a3 = 0, uint32_t a4 = 0) {
    if (!get(kControl + 4)) put(kControl + 4, kLocks + 32 * (locks++ % 256));
    put(kPacket + 8, type);
    put(kPacket + 20, a1), put(kPacket + 24, a2), put(kPacket + 28, a3), put(kPacket + 32, a4);
    put(kControl, kPacket);
    share.call(kControl);
    put(kControl + 8, 0);
    error = get(kPacket + 16);
    return get(kPacket + 12);
  }
  uint32_t lock(const std::string& s, uint32_t from = 0, uint32_t mode = kShared) { return packet(8, from, name(s), mode); }
  uint32_t unlock(uint32_t l) { return packet(15, l); }
  uint32_t open(const std::string& s, uint32_t how, uint32_t from = 0) { return packet(how, kHandle >> 2, from, name(s)) ? get(kHandle + 36) : 0; }
  uint32_t close(uint32_t f) { return packet(1007, f); }
  uint32_t write(uint32_t f, const std::string& s) {
    std::memcpy(&mem[kData - kBase], s.data(), s.size());
    return packet('W', f, kData, static_cast<uint32_t>(s.size()));
  }
  std::string read(uint32_t f, uint32_t n) {
    const uint32_t got = packet('R', f, kData, n);
    return got == kTrue ? "(error)" : std::string(reinterpret_cast<const char*>(&mem[kData - kBase]), got);
  }
  std::string fib_name() const { return std::string(reinterpret_cast<const char*>(&mem[kFib - kBase + 9]), mem[kFib - kBase + 8]); }
  std::vector<std::string> dir(const std::string& s) {
    std::vector<std::string> names;
    const uint32_t l = lock(s);
    if (!l || packet(23, l, kFib >> 2) != kTrue) return {"(error)"};
    while (packet(24, l, kFib >> 2) == kTrue) names.push_back(fib_name());
    if (error != 232) names.push_back("(no end)");
    unlock(l);
    return names;
  }
};

std::string text(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

}  // namespace

int main() {
  const fs::path top = fs::temp_directory_path() / ("pc_share_test_" + std::to_string(std::random_device{}()));
  const fs::path root = top / "shared";
  for (const bool on_card : {true, false}) {
    fs::remove_all(top);
    fs::create_directories(root / "Drawer" / "Inner");
    std::ofstream(top / "secret.txt") << "secret";
    std::ofstream(root / "Hello.txt", std::ios::binary) << "hello from the PC";
    std::ofstream(root / fs::path(u"\u00DCn\u00EF.txt")) << "latin";
    std::ofstream(root / fs::path(u"\u65E5\u672C.txt")) << "kanji";
    std::ofstream(root / (std::string(150, 'n') + ".jpeg")) << "long";
    Amiga a(root, on_card);
    expect(a.share.on(), "the folder is shared");

    // Names and drawers
    const uint32_t hello = a.lock("PC:hELLO.TXT");
    expect(hello && a.get((hello << 2) + 12) == 0x222 && a.get((hello << 2) + 16) == 0x111, "a lock, whatever the case of the letters");
    expect(a.packet(23, hello, Amiga::kFib >> 2) == kTrue && a.fib_name() == "Hello.txt" && static_cast<int32_t>(a.get(Amiga::kFib + 4)) < 0 && a.get(Amiga::kFib + 124) == 17,
           "a file is examined");
    expect(a.get(Amiga::kFib + 132) > 17000 && a.get(Amiga::kFib + 136) < 1440 && a.get(Amiga::kFib + 140) < 3000, "with its date");
    expect(!a.lock("Hello.txt", 0, kExclusive) && a.error == 202, "no exclusive lock on what is in use");
    expect(!a.packet(16, 0, a.name("Hello.txt")) && a.error == 202, "nor can it be deleted");
    const uint32_t parent = a.packet(29, hello), none = a.packet(29, parent);
    expect(parent && !none && a.error == 0, "the root has no parent");
    expect(a.unlock(hello) == kTrue && a.unlock(parent) == kTrue, "unlock");
    expect(!a.packet(23, hello, Amiga::kFib >> 2) && a.error == 211, "a lock that was given back is not valid");
    const auto names = a.dir("");
    expect(names.size() == 5, "all files are listed");
    const auto has = [&](const std::string& s) { return std::find(names.begin(), names.end(), s) != names.end(); };
    expect(has("\xDCn\xEF.txt") && has("__.txt") && has(std::string(101, 'n') + ".jpeg") && has("Drawer"), "names as the Amiga can show them");
    for (const auto& n : names) {
      const uint32_t l = a.lock(n);
      expect(l != 0, "what is listed can be found");
      a.unlock(l);
    }
    expect(a.dir("Drawer") == std::vector<std::string>{"Inner"} && a.dir("Drawer/Inner").empty(), "drawers");
    expect(a.dir("Drawer/Inner//").size() == 1, "a slash goes up");

    // Nothing outside of the folder
    for (const char* s : {"/", "//secret.txt", "/secret.txt", "..", "../secret.txt", "Drawer/../../secret.txt", "..\\secret.txt", "Drawer///secret.txt", "PC:/secret.txt", "PC:../secret.txt", ".", "C:\\", "/shared"})
      expect(!a.lock(s) && a.error != 0, s);
    expect(!a.open("../x", 1006) && a.error == 204, "no drawer above");
    for (const char* s : {"..\\x", "con", "NUL.txt", "com1", "lpt9.png", "a\\b", "a?b", "a*", "a\"b", "a|b", "a<b", "end.", "end ", "aux .txt", "a\nb", "COM\xB9"})
      expect(!a.open(s, 1006) && a.error == 210, s);
    expect(!fs::exists(top / "x") && !fs::exists(root.parent_path() / "x"), "nothing was written outside");

    // Files
    uint32_t f = a.open("Hello.txt", 1005);
    expect(f && a.read(f, 5) == "hello" && a.packet(1008, f, static_cast<uint32_t>(-2), 1) == 5 && a.read(f, 50) == "PC" && a.read(f, 50).empty(), "reading and seeking");
    expect(a.packet(1008, f, 1, 1) == kTrue && a.error == 219 && a.packet(1008, f, 0, 0) == 17, "no seeking past the end");
    expect(a.packet('R', f, 0x40000000, 10) == kTrue, "memory that is not there");
    a.close(f);
    expect(!a.close(f) && a.error == 211, "closed only once");
    f = a.open("new.bin", 1006);
    expect(f && a.write(f, "0123456789") == 10 && a.packet(1008, f, 2, kTrue) == 10 && a.write(f, "xx") == 2, "writing");
    expect(text(root / "new.bin") == "01xx456789", "the PC sees it at once");
    expect(!a.open("new.bin", 1005) && a.error == 202, "a new file is for one program only");
    expect(a.packet(1022, f, 4, kTrue) == 4 && a.packet(1034, f, Amiga::kFib >> 2) == kTrue && a.get(Amiga::kFib + 124) == 4, "cut");
    a.close(f);
    expect(text(root / "new.bin") == "01xx", "after closing");
    f = a.open("new.bin", 1004);
    expect(f && a.packet(1008, f, 0, 1) == 0 && a.write(f, "++") == 2, "added at the end");
    const uint32_t dup = a.packet(1030, f), up = a.packet(1031, f);
    expect(dup && up && a.packet(40, up, 0) == kTrue && !a.packet(40, dup, up), "locks from a file");
    a.unlock(dup), a.unlock(up), a.close(f);
    expect(text(root / "new.bin") == "01xx++", "added");
    expect(!a.open("nothing", 1005) && a.error == 205 && !a.open("Drawer", 1005) && a.error == 212 && !a.open("no/file", 1006) && a.error == 204, "errors of Open");

    // Changes
    uint32_t d = a.packet(22, 0, a.name("Made"));
    expect(d && fs::is_directory(root / "Made"), "a new drawer");
    a.unlock(d);
    expect(!a.packet(22, 0, a.name("made")) && a.error == 203, "only once");
    d = a.lock("Made");
    expect(a.packet(17, 0, a.name("new.bin"), d, a.name("Moved", 1)) == kTrue && text(root / "Made" / "Moved") == "01xx++", "moved");
    a.unlock(d);
    expect(!a.packet(17, 0, a.name("Hello.txt"), 0, a.name("Made", 1)) && a.error == 203, "not over another one");
    expect(a.packet(17, 0, a.name("Hello.txt"), 0, a.name("HELLO.TXT", 1)) == kTrue && a.dir("")[a.dir("").size() - 1] != "Hello.txt" && fs::exists(root / "HELLO.TXT"), "another case");
    expect(!a.packet(17, 0, a.name("HELLO.TXT"), 0, a.name("..\\h", 1)) && a.error == 210, "no bad new name");
    expect(!a.packet(16, 0, a.name("Made")) && a.error == 216, "a full drawer stays");
    expect(a.packet(16, 0, a.name("Made/Moved")) == kTrue && a.packet(16, 0, a.name("Made")) == kTrue && !fs::exists(root / "Made"), "deleted");
    expect(!a.packet(16, 0, a.name("")) && a.error == 202 && fs::exists(root), "the folder itself stays");
    a.put(Amiga::kInfo, 7701), a.put(Amiga::kInfo + 4, 750), a.put(Amiga::kInfo + 8, 1500);
    expect(a.packet(34, 0, 0, a.name("HELLO.TXT"), Amiga::kInfo) == kTrue, "set the date");
    const uint32_t l = a.lock("HELLO.TXT");
    a.packet(23, l, Amiga::kFib >> 2);
    expect(a.get(Amiga::kFib + 132) == 7701 && a.get(Amiga::kFib + 136) == 750 && a.get(Amiga::kFib + 140) / 50 == 30, "the same date comes back");
    expect(a.packet(25, Amiga::kInfo >> 2) == kTrue && a.get(Amiga::kInfo + 12) > 0 && a.get(Amiga::kInfo + 12) < 0x800000 && a.get(Amiga::kInfo + 32) == 1, "room on the disk");
    expect(!a.packet(4711) && a.error == 209, "an unknown request");

    // A restart of the Amiga closes everything
    a.call_start();
    expect(!a.packet(23, l, Amiga::kFib >> 2) && a.error == 211, "no lock outlives a restart");
    expect(a.lock("HELLO.TXT", 0, kExclusive) != 0, "and nothing is in use any more");
  }
  for (const bool on_card : {true, false}) {
    // Nonsense must not get out of the folder, nor bring the emulator down.
    Amiga a(root, on_card);
    std::mt19937 rng(5);
    const uint32_t types[] = {7, 8, 15, 16, 17, 19, 21, 22, 23, 24, 25, 26, 27, 28, 29, 31, 34, 40, 'R', 'W', 1004, 1005, 1006, 1007, 1008, 1022, 1026, 1027, 1030, 1031, 1034};
    const char* parts[] = {"Drawer", "a", "b", "..", ".", "", "/", ":", "\\", "con", "x.png", "PC", " ", "Inner"};
    std::vector<uint32_t> known = {0, 1, 5, 0xFFFFFFFF, 0x40000000, Amiga::kFib >> 2, Amiga::kHandle >> 2, Amiga::kLocks >> 2, Amiga::kData};
    for (int i = 0; i < 20000; ++i) {
      for (int slot = 0; slot < 2; ++slot) {
        std::string s;
        for (uint32_t k = rng() % 5; k > 0; --k) s += std::string(parts[rng() % std::size(parts)]) + (rng() % 2 ? "/" : "");
        a.name(s, slot);
      }
      uint32_t v[4];
      for (auto& x : v) x = rng() % 3 == 0 ? (Amiga::kNames >> 2) + 64 * (rng() % 2) : rng() % 8 == 0 ? rng() % 64 : known[rng() % known.size()];
      const uint32_t r = a.packet(types[rng() % std::size(types)], v[0], v[1], v[2] % 5000, v[3]);
      if (r && r != kTrue && known.size() < 40) known.push_back(r);
      if (rng() % 500 == 0) a.call_start();
    }
    expect(text(top / "secret.txt") == "secret", "what is beside the folder is untouched");
    int beside = 0;
    for (const auto& e : fs::directory_iterator(top)) (void)e, ++beside;
    expect(beside == 2, "nothing new beside the folder");
  }
  std::error_code ec;
  fs::remove_all(top, ec);
  if (failures == 0) std::puts("shared folder tests passed");
  return failures != 0;
}
