#include "a500/aaa.hpp"
#include "a500/aaa_disk_patch.hpp"
#include "a500/aaa_patch.hpp"
#include "a500/disk_image.hpp"
#include "a500/disk_tools_patch.hpp"
#include "a500/ffs_volume.hpp"
#include "a500/gzip.hpp"
#include "a500/hdz_image.hpp"
#include "a500/machine.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

static int g_fails = 0;

static void expect(bool ok, const char* msg) {
  if (!ok) {
    std::cerr << "FAIL: " << msg << "\n";
    ++g_fails;
  } else {
    std::cout << "OK: " << msg << "\n";
  }
}

static uint32_t be32(const std::vector<uint8_t>& b, size_t off) {
  return (static_cast<uint32_t>(b[off]) << 24) | (static_cast<uint32_t>(b[off + 1]) << 16) |
         (static_cast<uint32_t>(b[off + 2]) << 8) | b[off + 3];
}

static void put32(std::vector<uint8_t>& b, size_t off, uint32_t v) {
  for (int i = 0; i < 4; ++i) b[off + static_cast<size_t>(i)] = static_cast<uint8_t>(v >> (24 - i * 8));
}

static uint32_t rom_sum(const std::vector<uint8_t>& kick) {
  uint64_t sum = 0;
  for (size_t i = 0; i < kick.size(); i += 4) {
    sum += be32(kick, i);
    if (sum > 0xFFFFFFFFull) sum = (sum & 0xFFFFFFFFull) + 1;
  }
  return static_cast<uint32_t>(sum);
}

// A 512 KB image with a Kickstart header, one resident that covers erased space
// inside itself, and a free area near the end.
static std::vector<uint8_t> fake_kickstart() {
  std::vector<uint8_t> kick(512 * 1024, 0x4E);
  put32(kick, 0, 0x11144EF9u);
  put32(kick, 4, 0x00F800D2u);
  put32(kick, 12, (40u << 16) | 68u);
  std::fill(kick.begin() + 0x1000, kick.begin() + 0x4000, uint8_t{0xFF});
  kick[0x800] = 0x4A;
  kick[0x801] = 0xFC;
  put32(kick, 0x802, 0x00F80800u);
  put32(kick, 0x806, 0x00F84000u);  // rt_EndSkip: exec does not look before this
  put32(kick, 0x80E, 0x00F80820u);
  std::memcpy(kick.data() + 0x820, "first", 6);
  std::fill(kick.begin() + 0x7E000, kick.begin() + 0x7F400, uint8_t{0xFF});
  return kick;
}

static void test_kickstart_patch() {
  auto kick = fake_kickstart();
  const auto before = kick;
  const auto r = a500::patch_kickstart_for_aaa(kick);
  expect(r.applied && r.module_offset >= 0x7E000 && r.module_offset < 0x7F400,
         "screen mode module goes into free space that exec scans");
  const size_t m = r.module_offset;
  expect(kick[m] == 0x4A && kick[m + 1] == 0xFC && be32(kick, m + 2) == 0x00F80000u + m, "module resident tag is relocated");
  const uint32_t name = be32(kick, m + 14) - 0x00F80000u;
  expect(name < kick.size() && std::strcmp(reinterpret_cast<const char*>(kick.data() + name), "aaamodes") == 0,
         "module resident name is relocated");
  expect(rom_sum(kick) == 0xFFFFFFFFu, "patched Kickstart checksum is valid");
  expect(std::equal(kick.begin(), kick.begin() + 0x7E000, before.begin()) &&
             std::equal(kick.begin() + 0x7F400, kick.end() - 24, before.begin() + 0x7F400),
         "the rest of the Kickstart is unchanged");
  const auto once = kick;
  expect(a500::patch_kickstart_for_aaa(kick).applied && kick == once, "patching twice changes nothing");

  const auto refused = [](std::vector<uint8_t> image) {
    const auto copy = image;
    return !a500::patch_kickstart_for_aaa(image).applied && image == copy;
  };
  auto old_rom = before;
  put32(old_rom, 12, (37u << 16) | 175u);
  auto full = before;
  std::fill(full.begin() + 0x7E000, full.begin() + 0x7F400, uint8_t{0x4E});
  expect(refused(old_rom), "Kickstart 2.x is left alone");
  expect(refused(full), "Kickstart without free space is left alone");
  expect(refused(std::vector<uint8_t>(256 * 1024, 0xFF)), "256 KB Kickstart is left alone");
  expect(refused(std::vector<uint8_t>(512 * 1024, 0)), "an image that is not a Kickstart is left alone");
}

static void test_disk_patch() {
  namespace fs = std::filesystem;
  const std::string hdf = (fs::temp_directory_path() / "aaa_tests_wb.hdf").string();
  const auto bytes = [](const char* t) { return std::vector<uint8_t>(t, t + std::strlen(t)); };
  const auto image = [&hdf] {
    std::ifstream f(hdf, std::ios::binary);
    return std::vector<char>(std::istreambuf_iterator<char>(f), {});
  };
  expect(a500::create_hdf(hdf, 20, true, true, "WB31"), "test hard disk created");
  const auto blank = image();
  expect(!a500::patch_workbench_disk_for_aaa(hdf).workbench && image() == blank, "a disk without Workbench is left alone");

  std::vector<uint8_t> big(100000);
  for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<uint8_t>(i * 7 + i / 512);
  {
    a500::FfsVolume v(hdf, 0);
    v.add_file("C/IPrefs", big, 0, {1, 2, 3});
    v.add_file("S/Startup-Sequence", bytes("LoadWB\n"), 0, {1, 2, 3});
    v.add_file("Storage/Monitors/PAL", bytes("pal"), 5, {4, 5, 6}, "note");
    v.add_file("Storage/Monitors/PAL.info", bytes("icon"), 0, {4, 5, 6});
    v.add_file("Storage/Monitors/DblPAL", bytes("dblpal"), 0, {4, 5, 6});
    v.add_file("Storage/Monitors/A2024", bytes("a2024"), 0, {4, 5, 6});
    v.add_file("Storage/Monitors/VGAOnly.info", bytes("vga"), 0, {4, 5, 6});
    v.add_file("Devs/Monitors/DblPAL", bytes("mine"), 0, {7, 8, 9});
    v.add_file("Libs/68060.library", bytes("my library"), 0, {7, 8, 9});
    expect(image() == blank, "nothing reaches the image before commit");
    v.commit();
  }
  const auto r = a500::patch_workbench_disk_for_aaa(hdf);
  expect(r.workbench && r.applied, "Workbench disk is set up");
  {
    a500::FfsVolume v(hdf, 0);
    const auto pal = v.find("devs/monitors/pal");
    expect(pal && v.read(pal) == bytes("pal") && pal.protection == 5 && pal.date[0] == 4 && pal.comment == "note",
           "PAL monitor driver is enabled with its attributes");
    expect(v.find("Devs/Monitors/PAL.info") && !v.find("Devs/Monitors/A2024") && !v.find("Devs/Monitors/VGAOnly.info"),
           "A2024 and VGAOnly stay in Storage");
    expect(v.read(v.find("Devs/Monitors/DblPAL")) == bytes("mine") &&
               v.read(v.find("Libs/68060.library")) == bytes("my library"),
           "files that were already there are not replaced");
    expect(v.find("C/AAAScreenModes") && v.find("Prefs/Env-Archive/Sys/icontrol.prefs"), "missing files are added");
    expect(v.read(v.find("C/IPrefs")) == big, "a file with extension blocks reads back");
    const auto demo = v.read(v.find("AAABoing")), icon = v.read(v.find("AAABoing.info"));
    expect(demo == a500::aaa_boing_demo() && be32(demo, 0) == 0x3F3u, "the Boing demo is on the disk");
    expect(icon == a500::aaa_boing_demo_icon() && be32(icon, 0) == 0xE3100001u, "with its icon");
    const auto paint = v.read(v.find("NyxPaint")), paint_icon = v.read(v.find("NyxPaint.info"));
    expect(paint == a500::nyx_paint() && be32(paint, 0) == 0x3F3u, "NyxPaint is on the disk");
    expect(v.read(v.find("NyxPlay")) == a500::nyx_play() && v.read(v.find("NyxPlay.info")) == a500::nyx_play_icon(), "NyxPlay is on the disk");
    expect(paint_icon == a500::nyx_paint_icon() && be32(paint_icon, 0) == 0xE3100001u, "NyxPaint has an icon");
    expect(v.read(v.find("Nyx3D")) == a500::nyx_3d() && v.read(v.find("Nyx3D.info")) == a500::nyx_3d_icon(), "Nyx3D is on the disk");
    expect(v.read(v.find("Nyx3D-Demo.n3d")) == a500::nyx_3d_demo() && v.read(v.find("Nyx3D-Demo.n3d.info")) == a500::nyx_3d_demo_icon(), "with a scene");
    for (const auto& [path, text] : a500::nyx_scripts()) expect(!text.empty() && v.read(v.find(path)) == text, "and with example scripts");
  }
  {
    // Contents replaced, longer and shorter: the rest of the disk stays, and no block is lost.
    const auto free_bits = [&] {
      uint32_t n = 0;
      const auto all = image();
      size_t start = 0, pages = 0;  // of the partition, and its first bitmap block in the partition
      for (size_t b = 0; b + 512 <= all.size(); b += 512) {
        const std::vector<uint8_t> blk(all.begin() + static_cast<std::ptrdiff_t>(b), all.begin() + static_cast<std::ptrdiff_t>(b + 512));
        if (be32(blk, 0) != 2) continue;
        if (be32(blk, 508) == 1) pages = be32(blk, 316);
        else if (be32(blk, 508) == 2) start = b / 512 - be32(blk, 4);
      }
      if (start != 0 && pages != 0) {
        const size_t page = (start + pages) * 512;
        for (size_t i = page + 4; i < page + 512; ++i) n += static_cast<uint32_t>(std::popcount(static_cast<uint8_t>(all[i])));
      }
      expect(n != 0, "the bitmap of the test disk is found");
      return n;
    };
    const auto before = image();
    std::vector<uint8_t> longer(big.begin(), big.end());
    longer.insert(longer.end(), big.begin(), big.end());
    const uint32_t free_before = free_bits();
    for (const auto& next : {longer, bytes("short"), big}) {
      a500::FfsVolume v(hdf, 0);
      v.replace_file(v.find("C/IPrefs"), next, {9, 8, 7});
      v.commit();
      a500::FfsVolume again(hdf, 0);
      const auto f = again.find("C/IPrefs");
      expect(again.read(f) == next && f.date[0] == 9, "replaced contents read back");
      expect(again.read(again.find("AAABoing")) == a500::aaa_boing_demo() && again.find("C/AAAScreenModes"),
             "other files are untouched");
    }
    expect(free_bits() == free_before, "the blocks of the old contents are free again");
    std::ofstream(hdf, std::ios::binary).write(before.data(), static_cast<std::streamsize>(before.size()));
  }
  const auto done = image();
  expect(!a500::patch_workbench_disk_for_aaa(hdf).applied && image() == done, "setup runs only once");

  // C:NyxPatch is started right after SetPatch, wherever that is; the rest of the script stays as it was.
  const std::string three = "If EXISTS C:NyxPatch\n  C:NyxPatch\nEndIf\n";
  const struct { const char* before; std::string after; } scripts[] = {
      {"; top\n\nC:SetPatch QUIET\n\nC:IPrefs\n", "; top\n\nC:SetPatch QUIET\n" + three + "\nC:IPrefs\n"},
      {"; SetPatch is below\n  sys:c/SETPATCH >NIL:\nLoadWB\n", "; SetPatch is below\n  sys:c/SETPATCH >NIL:\n" + three + "LoadWB\n"},
      {"C:SetPatch", "C:SetPatch\n" + three},
      {"LoadWB\n", three + "LoadWB\n"},
      {"", three}};
  for (const auto& script : scripts) {
    a500::create_hdf(hdf, 20, true, true, "WB31");
    {
      a500::FfsVolume v(hdf, 0);
      v.add_file("C/IPrefs", bytes("x"), 0, {});
      v.add_file("S/Startup-Sequence", bytes(script.before), 0x40, {1, 2, 3});
      v.commit();
    }
    a500::patch_workbench_disk_for_aaa(hdf);
    a500::FfsVolume v(hdf, 0);
    const auto f = v.find("S/Startup-Sequence");
    expect(v.read(f) == bytes(script.after.c_str()) && f.protection == 0x40, "NyxPatch is started after SetPatch");
    expect(v.read(v.find("C/NyxPatch")) == a500::nyx_patch() && v.find("S/AAA-NyxPatch"), "NyxPatch is on the disk");
    const auto once = image();
    expect(!a500::patch_workbench_disk_for_aaa(hdf).applied && image() == once, "and that happens only once");
  }

  // A disk that a version without the programs set up gets only these.
  a500::create_hdf(hdf, 20, true, true, "WB31");
  {
    a500::FfsVolume v(hdf, 0);
    v.add_file("C/IPrefs", bytes("x"), 0, {});
    v.add_file("S/Startup-Sequence", bytes("x"), 0, {});
    v.add_file("S/AAA-FirstLaunch", bytes("x"), 0, {});
    v.commit();
  }
  const auto older = a500::patch_workbench_disk_for_aaa(hdf);
  expect(older.applied && older.added == std::vector<std::string>{"AAABoing", "AAABoing.info", "NyxPaint", "NyxPaint.info", "NyxPlay", "NyxPlay.info", "Nyx3D", "Nyx3D.info", "S/NyxPaint-Rosette.rexx", "S/Nyx3D-Domino.rexx", "S/Nyx3D-Stairs.rpl", "C/NyxPatch", "S/Startup-Sequence"},
         "a disk that was already set up gets the programs and the start patch");
  {
    a500::FfsVolume v(hdf, 0);
    v.replace_file(v.find("NyxPaint"), bytes("mine"), {});
    v.commit();
  }
  expect(!a500::patch_workbench_disk_for_aaa(hdf).applied, "both are added only once");

  // The PC's folder needs the drawers of a Workbench disk.
  {
    a500::FfsVolume v(hdf, 0);
    v.add_file("L/Port-Handler", bytes("x"), 0, {});
    v.add_file("Devs/DOSDrivers/PIPE", bytes("x"), 0, {});
    v.commit();
  }
  const auto share = a500::patch_workbench_disk_for_aaa(hdf);
  expect(share.applied && share.added == std::vector<std::string>{"L/pc-handler", "Devs/DOSDrivers/PC"}, "the driver of PC: is added");
  {
    a500::FfsVolume v(hdf, 0);
    const auto handler = v.read(v.find("L/pc-handler")), mount = v.read(v.find("Devs/DOSDrivers/PC"));
    expect(handler == a500::pc_share_handler() && be32(handler, 0) == 0x3F3u, "the handler of PC: is on the disk");
    expect(std::string(mount.begin(), mount.end()).find("L:pc-handler") != std::string::npos, "and its mount file names it");
  }
  expect(!a500::patch_workbench_disk_for_aaa(hdf).applied, "only once");
  expect(!a500::add_pc_share_to_disk(hdf).applied, "nor for another Amiga model");

  // The other models get PC: and nothing else.
  a500::create_hdf(hdf, 20, true, true, "WB31");
  expect(!a500::add_pc_share_to_disk(hdf).workbench, "a disk without Workbench is left alone");
  {
    a500::FfsVolume v(hdf, 0);
    v.add_file("S/Startup-Sequence", bytes("x"), 0, {});
    v.add_file("L/Port-Handler", bytes("x"), 0, {});
    v.add_file("Devs/DOSDrivers/PIPE", bytes("x"), 0, {});
    v.commit();
  }
  const auto other = a500::add_pc_share_to_disk(hdf);
  expect(other.applied && other.added == std::vector<std::string>{"L/pc-handler", "Devs/DOSDrivers/PC"}, "another Amiga model gets PC: too");
  {
    a500::FfsVolume v(hdf, 0);
    expect(!v.find("NyxPaint") && !v.find("S/AAA-FirstLaunch"), "and only that");
  }

  // An unvalidated volume (bitmap flag clear) must wait, without any write.
  a500::create_hdf(hdf, 20, true, true, "WB31");
  {
    a500::FfsVolume v(hdf, 0);
    v.add_file("C/IPrefs", bytes("x"), 0, {});
    v.add_file("S/Startup-Sequence", bytes("x"), 0, {});
    v.commit();
  }
  auto dirty = image();
  for (size_t b = 0; b + 512 <= dirty.size(); b += 512) {
    std::vector<uint8_t> blk(dirty.begin() + static_cast<std::ptrdiff_t>(b), dirty.begin() + static_cast<std::ptrdiff_t>(b + 512));
    if (be32(blk, 0) != 2 || be32(blk, 508) != 1) continue;
    put32(blk, 312, 0);
    put32(blk, 20, be32(blk, 20) - 1);  // the flag was -1, so the checksum moves by one
    std::copy(blk.begin(), blk.end(), dirty.begin() + static_cast<std::ptrdiff_t>(b));
  }
  {
    std::ofstream f(hdf, std::ios::binary);
    f.write(dirty.data(), static_cast<std::streamsize>(dirty.size()));
  }
  const auto wait = a500::patch_workbench_disk_for_aaa(hdf);
  expect(wait.workbench && !wait.applied && image() == dirty, "a volume that needs validating is not written");
  fs::remove(hdf);
}

static void write32(a500::Machine& mac, uint32_t addr, uint32_t v) {
  mac.write16(addr, static_cast<uint16_t>(v >> 16));
  mac.write16(addr + 2, static_cast<uint16_t>(v));
}

// Mode 7: an Amiga BitMap with the classic palette and sprite 0 as the pointer.
// The steps of Kickstart 3.1's filesystem that the patch replaces, once each or twice, as in the ROM.
static std::vector<std::pair<size_t, std::vector<uint8_t>>> add_filesystem(std::vector<uint8_t>& kick) {
  const std::vector<uint8_t> offset = {0x32, 0x2D, 0x00, 0x9E, 0xE3, 0xA8, 0xD0, 0xAD, 0x00, 0xA0, 0x23, 0x40, 0x00, 0x2C};
  const std::vector<uint8_t> do_io = {0x4E, 0xAE, 0xFE, 0x38, 0x20, 0x1F};
  const std::vector<uint8_t> place = {0x80, 0xED, 0x00, 0xB8, 0xE5, 0x48, 0x24, 0x6D, 0x00, 0xAC, 0xD4, 0xC0};
  const std::vector<uint8_t> bytes = {0x30, 0x2D, 0x00, 0xBA, 0x48, 0xC0, 0xE5, 0x88};
  const std::vector<uint8_t> count = {0x3B, 0x40, 0x00, 0xBA, 0x48, 0xC0, 0xE5, 0x88};
  const std::vector<uint8_t> bits = {0x30, 0x2D, 0x00, 0xB8, 0x48, 0xC0};
  const std::vector<std::pair<size_t, std::vector<uint8_t>>> steps = {
      {0x10032, offset}, {0x10100, offset}, {0x10000, do_io}, {0x10200, place}, {0x10220, place},
      {0x10240, bytes},  {0x10260, bytes},  {0x10280, count}, {0x102A0, bits},  {0x102C0, bits}};
  for (const auto& [at, code] : steps) std::copy(code.begin(), code.end(), kick.begin() + static_cast<std::ptrdiff_t>(at));
  return steps;
}

static void test_filesystem_patch() {
  auto kick = fake_kickstart();
  const auto steps = add_filesystem(kick);
  const auto before = kick;
  const auto r = a500::patch_kickstart_for_aaa(kick);
  expect(r.applied && r.large_disks && rom_sum(kick) == 0xFFFFFFFFu, "the ROM filesystem is patched for large disks");
  const int vectors[] = {0, 1, 2, 3, 3, 4, 4, 5, 6, 6};
  bool calls = true, rest = true;
  auto unpatched = kick;
  for (size_t i = 0; i < steps.size(); ++i) {
    const auto& [at, code] = steps[i];
    const uint32_t to = be32(kick, at + 2);
    const size_t vector = r.module_offset + 84 + 4 * static_cast<size_t>(vectors[i]);
    // jsr to a vector, which is a bra.w into the module; nops fill the rest
    calls = calls && kick[at] == 0x4E && kick[at + 1] == 0xB9 && to == 0x00F80000u + vector && kick[vector] == 0x60 && kick[vector + 1] == 0;
    for (size_t k = 6; k < code.size(); k += 2) calls = calls && kick[at + k] == 0x4E && kick[at + k + 1] == 0x71;
    std::copy(code.begin(), code.end(), unpatched.begin() + static_cast<std::ptrdiff_t>(at));
  }
  rest = std::equal(unpatched.begin(), unpatched.begin() + 0x7E000, before.begin());
  expect(calls, "each step of the filesystem calls its routine in the module");
  expect(rest, "nothing else in the filesystem changes");

  auto other = before;
  other[0x10280] ^= 1;  // a filesystem that is not the expected one
  const auto copy = other;
  const auto o = a500::patch_kickstart_for_aaa(other);
  expect(o.applied && !o.large_disks && std::equal(other.begin(), other.begin() + 0x7E000, copy.begin()),
         "an unknown filesystem is left alone");
}

// The table of mathieeesingbas.library 40.4 whose entries of IEEESPMul and IEEESPDiv are wrong.
static void test_ieee_math_patch() {
  auto kick = fake_kickstart();
  const std::vector<uint8_t> table = {0xFF, 0xFF, 0xFF, 0xE8, 0xFF, 0xF6, 0xFF, 0xE4, 0xFF, 0xC4, 0x0B, 0x1C, 0x0A, 0x76, 0xFF,
                                      0x18, 0xFF, 0x50, 0xFF, 0x00, 0xFF, 0x08, 0x07, 0x88, 0x07, 0x84, 0x00, 0x1A, 0x00, 0x1C};
  const std::vector<uint8_t> start = {0x20, 0x46, 0x22, 0x47, 0x2F, 0x02, 0x61};
  constexpr size_t kAt = 0x20000;
  std::copy(table.begin(), table.end(), kick.begin() + kAt);
  for (const size_t routine : {0x636u, 0x6A0u}) std::copy(start.begin(), start.end(), kick.begin() + static_cast<std::ptrdiff_t>(kAt + routine));
  auto other = kick;
  auto expected = kick;
  const auto r = a500::patch_kickstart_for_aaa(kick);
  expected[kAt + 26] = 0x06, expected[kAt + 27] = 0x36, expected[kAt + 28] = 0x06, expected[kAt + 29] = 0xA0;
  expect(r.ieee_math && rom_sum(kick) == 0xFFFFFFFFu && std::equal(kick.begin(), kick.begin() + 0x7E000, expected.begin()),
         "IEEESPMul and IEEESPDiv of the ROM lead to their routines");
  other[kAt + 0x6A0] ^= 1;
  const auto before = other;
  const auto o = a500::patch_kickstart_for_aaa(other);
  expect(o.applied && !o.ieee_math && std::equal(other.begin(), other.begin() + 0x7E000, before.begin()), "an unknown math library is left alone");
}

// A disk with two partitions: 2 GB, and the rest up to 100 GB marked "do not mount".
static std::vector<uint8_t> large_disk() {
  std::vector<uint8_t> d(3 * 512);
  const auto sum = [&](size_t at) {
    uint32_t v = 0;
    for (size_t i = 0; i < 64; ++i) v += be32(d, at + i * 4);
    put32(d, at + 8, 0u - v);
  };
  const auto set = [&](size_t at, std::initializer_list<uint32_t> w) {
    for (const uint32_t v : w) put32(d, at, v), at += 4;
  };
  const uint32_t none = 0xFFFFFFFFu;
  set(0, {0x5244534Bu, 64, 0, 7, 512, 0x17, none, 1, none, none});
  set(64, {51200, 256, 16});
  set(128, {0, 4095, 1, 51199, 4096});
  sum(0);
  const auto partition = [&](size_t at, uint32_t next, uint32_t flags, const char* name, uint32_t low, uint32_t high, uint32_t sectors) {
    set(at, {0x50415254u, 64, 0, 7, next, flags});
    d[at + 36] = static_cast<uint8_t>(std::strlen(name));
    std::memcpy(d.data() + at + 37, name, std::strlen(name));
    set(at + 128, {19, 128, 0, 16, sectors, 256, 2, 0, 0, low, high, 30, 0, 0x7FFFFFFFu, 0x7FFFFFFEu, 0, 0x444F5303u});
    sum(at);
  };
  partition(512, 2, 1, "DH0", 1, 1024, 1);
  partition(1024, none, 2, "Data", 1025, 51199, 8);
  return d;
}

static void test_large_disk() {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "groktoys_large_disk_test";
  fs::remove_all(dir);
  fs::create_directories(dir);
  const std::string hdf = (dir / "disk.hdf").string(), rom = (dir / "kick.rom").string();
  constexpr uint64_t kSize = 51200ull * 4096 * 512;
  const auto save = [](const std::string& path, const std::vector<uint8_t>& d) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
  };
  save(hdf, large_disk());
  a500::allow_holes(hdf);
  {
    std::ifstream f(hdf, std::ios::binary);
    expect(a500::rdb_disk_bytes(f) == kSize, "the partition table says how large the disk is");
  }
  auto kick = fake_kickstart();
  add_filesystem(kick);
  save(rom, kick);

  expect(a500::format_blank_partitions(hdf, {1, 2, 3}) == std::vector<std::string>{"Data"}, "a new partition is formatted");
  expect(a500::format_blank_partitions(hdf, {1, 2, 3}).empty(), "a formatted partition is left alone");
  {
    std::ifstream f(hdf, std::ios::binary);
    std::vector<uint8_t> first(1536), root(4096);
    f.read(reinterpret_cast<char*>(first.data()), 1536);
    expect(first == large_disk(), "formatting does not touch the start of the disk");
    const uint64_t blocks = (51199ull - 1025 + 1) * 4096 / 8;
    f.seekg(static_cast<std::streamoff>(1025ull * 4096 * 512 + (blocks - 1 + 2) / 2 * 4096));
    f.read(reinterpret_cast<char*>(root.data()), 4096);
    uint32_t sum = 0;
    for (size_t i = 0; i < root.size(); i += 4) sum += be32(root, i);
    expect(be32(root, 0) == 2 && be32(root, 4092) == 1 && sum == 0 && root[4096 - 80] == 4 && std::memcmp(&root[4096 - 79], "Data", 4) == 0,
           "its root block is in the middle, beyond 50 GB");
  }

  a500::Config cfg;
  cfg.a4000 = 2;
  cfg.aaa = true;
  cfg.cpu64 = true;
  cfg.cpu_override = 13;
  cfg.aaa_chip_mb = 16;
  cfg.aaa_fast_mb = 64;
  cfg.a2090 = true;
  cfg.commodore_scsi_ctrl = 5;
  cfg.kickstart = rom;
  cfg.scsi_hd0 = hdf;
  a500::Machine mac(cfg);
  auto& scsi = mac.gvp();
  expect(mac.aaa_patch_report().large_disks && scsi.target_size64(0) == kSize, "a disk whose file is shorter has its full size");

  std::vector<uint8_t> out(1024), in(1024);
  for (size_t i = 0; i < out.size(); ++i) out[i] = static_cast<uint8_t>(i * 3 + 1);
  bool all = true;
  for (const uint64_t at : {uint64_t{(4ull << 30) - 512}, uint64_t{50ull << 30}, uint64_t{kSize - 1024}}) {
    all = all && scsi.transfer_target(0, at, out.data(), 1024, true) == 0;
    std::fill(in.begin(), in.end(), uint8_t{0});
    all = all && scsi.transfer_target(0, at, in.data(), 1024, false) == 0 && in == out;
  }
  expect(all, "blocks across 4 GB, at 50 GB and at the very end are written and read back");
  expect(scsi.transfer_target(0, kSize - 512, out.data(), 1024, true) == -5 && scsi.transfer_target(0, 1, out.data(), 512, true) == -5 &&
             scsi.transfer_target(0, 0, out.data(), 100, true) == -4,
         "transfers outside the disk or of parts of sectors are refused");

  std::vector<uint8_t> table(1536);
  const auto valid = [&](size_t at) {
    uint32_t v = 0;
    for (size_t i = 0; i < 64; ++i) v += be32(table, at + i * 4);
    return v == 0;
  };
  scsi.transfer_target(0, 0, table.data(), 1536, false);
  expect(be32(table, 1024 + 20) == 0 && valid(1024), "the large partition is mounted");
  expect(be32(table, 20) == 0x17 && be32(table, 512 + 20) == 1, "other flags stay");
  scsi.attach_target(1, std::vector<uint8_t>(1 << 20), false);
  scsi.transfer_target(0, 0, table.data(), 1536, false);
  expect(be32(table, 20) == 0x12 && valid(0), "a second disk is found behind one that says it is the last");
  scsi.set_large_disks(false);
  scsi.transfer_target(0, 0, table.data(), 1536, false);
  expect(table == large_disk(), "without the large disk patch the partition table is as it is in the file");
  scsi.set_large_disks(true);

  // The disk port of the A4091, as guest/aaamodes/scsi64.c uses it
  auto& board = mac.a2090();
  uint8_t high = 0, low = 0;
  board.autoconfig_read(0xFF000004u, high);
  board.autoconfig_read(0xFF000104u, low);
  expect(((high ^ 0xF0) | ((low ^ 0xF0) >> 4)) == 0x54, "the board's product number reads in the Zorro III way");
  board.autoconfig_write(0xFF000044u, 0x40);
  const uint32_t port = board.base_addr() + 0x00A00000u, io = 0x20000u, data = 0x30000u;
  const auto long_at = [&](uint32_t a) { return (static_cast<uint32_t>(mac.read16(a)) << 16) | mac.read16(a + 2); };
  mac.write8(0xBFE201, 0x03);
  mac.write8(0xBFE001, 0x00);
  const auto request = [&](uint16_t command, uint64_t offset, uint32_t length) {
    mac.write16(io + 28, command);
    write32(mac, io + 32, static_cast<uint32_t>(offset >> 32));
    write32(mac, io + 36, length);
    write32(mac, io + 40, data);
    write32(mac, io + 44, static_cast<uint32_t>(offset));
    for (uint32_t i = 0; i < 4; ++i) board.mem_write8(port + 0x10 + i, static_cast<uint8_t>(io >> (24 - 8 * i)));
    return static_cast<int8_t>(mac.read8(io + 31));
  };
  uint8_t id[4] = {}, unit[3] = {};
  for (uint32_t i = 0; i < 4; ++i) board.mem_read8(port + i, id[i]);
  for (uint32_t i = 0; i < 3; ++i) board.mem_read8(port + 0x13 + 4 * i, unit[i]);
  expect(std::memcmp(id, "GT64", 4) == 0 && unit[0] == 1 && unit[1] == 1 && unit[2] == 0, "the disk port shows the disks");
  write32(mac, data, 0x12345678u);
  expect(request(25, 60ull << 30, 512) == 0 && long_at(io + 32) == 512, "TD_WRITE64 writes at 60 GB");
  write32(mac, data, 0);
  expect(request(0xC000, 60ull << 30, 512) == 0 && long_at(data) == 0x12345678u, "NSCMD_TD_READ64 reads it back");
  expect(request(2, 60ull << 30, 512) == 0 && long_at(data) == 0x5244534Bu, "the old CMD_READ ignores the upper half");
  expect(request(25, kSize, 512) == -5 && long_at(io + 32) == 0, "an address beyond the disk gives an error");

  // The RAM that the patched Kickstart adds: register $DFF498
  expect(long_at(0xDFF498) == ((14u << 16) | 4u), "the memory register shows 14 MB of Chip RAM and 64 MB of Fast RAM");
  write32(mac, 0xDFF498, 0x10000003u);
  write32(mac, 0x10000000u, 0xA1A1A1A1u);
  write32(mac, 0x12FFFFFCu, 0xB2B2B2B2u);
  expect(long_at(0x10000000u) == 0xA1A1A1A1u && long_at(0x12FFFFFCu) == 0xB2B2B2B2u && (long_at(0xDFF498) & 0xFFFF) == 1,
         "Fast RAM appears where the system wants it");
  write32(mac, 0xDFF498, 0x12000001u);
  write32(mac, 0xDFF498, 0x80000001u);
  expect((long_at(0xDFF498) & 0xFFFF) == 1, "a used place or one that is not for RAM is refused");
  write32(mac, 0xDFF498, 0x02000000u);
  write32(mac, 0x02200000u, 0xC3C3C3C3u);
  expect(long_at(0x02200000u) == 0xC3C3C3C3u && long_at(0x80000000u) != 0xC3C3C3C3u, "AAA Chip RAM above 2 MB moves to $02200000");
  write32(mac, 0xDFF498, 0);
  expect(long_at(0x80000000u) == 0xC3C3C3C3u, "and back to $80000000");
  expect((long_at(0xDFF498) & 0xFFFF) == 4 && long_at(0x10000000u) != 0xA1A1A1A1u, "a new start gives all of it back");

  // Routines of the module that count blocks, on the emulated processor
  const uint32_t vectors = 0x00F80000u + static_cast<uint32_t>(mac.aaa_patch_report().module_offset) + 84;
  auto& cpu = mac.cpu();
  const auto call = [&](uint32_t vector) {
    const uint32_t to = vectors + 4 * vector;
    const uint16_t code[] = {0x4EB9, static_cast<uint16_t>(to >> 16), static_cast<uint16_t>(to), 0x4E72, 0x2700};
    for (uint32_t i = 0; i < 5; ++i) mac.write16(0x21000u + 2 * i, code[i]);
    cpu.sr = 0x2700;
    cpu.a[7] = 0x28000u;
    cpu.pc = 0x21000u;
    cpu.stopped = false;
    for (int i = 0; i < 300 && !cpu.stopped; ++i) cpu.step();
    return cpu.stopped && cpu.a[7] == 0x28000u;
  };
  const uint32_t vars = 0x22000u;
  bool right = true;
  for (const uint32_t block : {0u, 4063u, 4064u, 8191u * 4064, 8192u * 4064 + 5, 40000u * 4064 + 4063, 70000u * 4064 + 33}) {
    write32(mac, vars + 172, 0x00100000u);
    mac.write16(vars + 184, 4064);
    cpu.a[5] = vars;
    cpu.d[0] = block;
    right = right && call(3) && cpu.a[2] == 0x00100000u + block / 4064 * 4 && cpu.d[0] >> 16 == block % 4064;
  }
  expect(right, "the filesystem finds the bitmap block of every block, also beyond 17 GB");
  cpu.d[0] = 50597;
  cpu.a[5] = vars;
  right = call(5) && mac.read16(vars + 186) == 50597 && cpu.d[0] == 50597 * 4;
  cpu.d[0] = 0;
  right = right && call(4) && cpu.d[0] == 50597 * 4;
  mac.write16(vars + 184, 65504);
  expect(right && call(6) && cpu.d[0] == 65504, "large numbers of bitmap blocks are not taken for negative ones");
  const auto title = [&](uint32_t blocks, uint32_t used, uint32_t size, uint32_t percent, uint32_t free, char free_unit, uint32_t in_use, char use_unit) {
    write32(mac, vars + 12, blocks);
    write32(mac, vars + 16, used);
    write32(mac, vars + 20, size);
    cpu.a[3] = vars;
    return call(7) && cpu.d[0] == percent && cpu.d[6] == free && cpu.d[5] == static_cast<uint32_t>(free_unit) && cpu.d[7] == in_use &&
           cpu.d[4] == static_cast<uint32_t>(use_unit);
  };
  expect(title(1758, 879, 512, 50, 439, 'K', 439, 'K') && title(1758, 1758, 488, 100, 0, 'K', 837, 'K') &&
             title(25689594, 786, 4096, 0, 100346, 'M', 3144, 'K') && title(205619200, 154214400, 512, 75, 25100, 'M', 75300, 'M') &&
             title(0, 0, 512, 0, 0, 'K', 0, 'K'),
         "the title of a disk window is right for small and large disks");

  expect(a500::patch_disk_tool(std::vector<uint8_t>(30000, 0x4E)).empty() && a500::patch_disk_tool({}).empty(),
         "only the known disk programs are patched");
  fs::remove_all(dir);
}

// Disks stay in their files: a large one opens at once, and every write is saved.
static void test_disk_files() {
  namespace fs = std::filesystem;
  const auto dir = fs::temp_directory_path() / "a500-disk-files";
  fs::remove_all(dir);
  fs::create_directories(dir);
  const auto make = [&](const char* name, uint64_t bytes) {
    const auto path = (dir / name).string();
    std::ofstream(path, std::ios::binary) << "first";
    a500::allow_holes(path);
    fs::resize_file(path, bytes);
    return path;
  };
  const auto at = [](const std::string& path, uint64_t offset) {
    std::ifstream in(path, std::ios::binary);
    in.seekg(static_cast<std::streamoff>(offset));
    return in.get();
  };
  constexpr uint64_t kLarge = 55ull << 30;
  const auto large = make("large.hdf", kLarge), small = make("small.hdf", 2u << 20);
  {
    auto disk = a500::DiskFile::open(large, false);
    std::array<uint8_t, 512> a{}, b{};
    a.fill(0x5A);
    const uint64_t last = kLarge / 512 - 1;
    bool right = disk && disk->size() == kLarge;
    for (const uint64_t sector : {uint64_t{7}, uint64_t{8388608}, last}) {
      disk->read_sector(sector, b.data());  // into the cache, which the write has to change too
      right = right && b[0] == 0 && disk->write_sector(sector, a.data()) && at(large, sector * 512) == 0x5A;
      disk->read_sector(sector, b.data());
      right = right && a == b;
    }
    disk->read_sector(8388609, b.data());
    right = right && b[0] == 0 && !disk->write_sector(last + 1, a.data());
    expect(right, "a 55 GB disk image is read and written in its file");
    auto locked = a500::DiskFile::open(small, true);
    expect(locked && locked->read_only() && !locked->write_sector(1, a.data()) && at(small, 512) == 0, "a read-only disk image is not written");
    expect(!a500::DiskFile::open((dir / "none.hdf").string(), false), "a disk image that is not there does not open");
  }

  a500::Config cfg;
  cfg.a4000 = 2;
  cfg.hdf = large;
  const auto start = std::chrono::steady_clock::now();
  {
    a500::Machine mac(cfg);
    expect(std::chrono::steady_clock::now() - start < std::chrono::seconds(20) && mac.hd_present(0) && mac.hd_bytes(0) == kLarge,
           "the IDE controller opens a 55 GB disk without loading it");
    const auto command = [&](uint32_t sector, uint8_t code) {
      mac.write8(0xDD202Au, 1);
      mac.write8(0xDD202Eu, static_cast<uint8_t>(sector));
      mac.write8(0xDD2032u, static_cast<uint8_t>(sector >> 8));
      mac.write8(0xDD2036u, static_cast<uint8_t>(sector >> 16));
      mac.write8(0xDD203Au, static_cast<uint8_t>(0xE0u | (sector >> 24)));
      mac.write8(0xDD203Eu, code);
    };
    const uint32_t sector = 100000000;
    command(sector, 0x30);
    for (int i = 0; i < 256; ++i) mac.write16(0xDD2020u, 0xC3C3);
    expect(at(large, uint64_t{sector} * 512) == 0xC3, "a write over IDE is in the file at once, also beyond 4 GB");
    command(sector, 0x20);
    bool right = true;
    for (int i = 0; i < 256; ++i) right = mac.read16(0xDD2020u) == 0xC3C3 && right;
    expect(right, "and IDE reads it back");
  }

  cfg.no_work_disk = true;
  expect(!a500::Machine(cfg).hd_present(1), "HD1 stays empty when the user detached it");

  // A partition beyond 4 GB must not be mounted over IDE, whose driver would wrap around.
  for (const bool far : {false, true}) {
    const auto path = make(far ? "far.hdf" : "near.hdf", 6ull << 30);
    std::array<uint8_t, 512> part{};
    const auto put = [&](size_t o, uint32_t v) {
      for (int i = 0; i < 4; ++i) part[o + i] = static_cast<uint8_t>(v >> (24 - 8 * i));
    };
    std::memcpy(part.data(), "PART", 4);
    put(4, 64);
    put(20, 1);
    put(128 + 3 * 4, 16);
    put(128 + 5 * 4, 128);
    put(128 + 10 * 4, far ? 4096 : 4095);
    a500::DiskFile::open(path, false)->write_sector(1, part.data());
    a500::Config with_ide;
    with_ide.aaa = true;
    with_ide.aaa_fast_mb = 64;
    with_ide.a4000 = 2;
    with_ide.hdf = path;
    a500::Machine ide(with_ide);
    ide.write8(0xDD202Au, 1);
    ide.write8(0xDD202Eu, 1);
    ide.write8(0xDD2032u, 0);
    ide.write8(0xDD2036u, 0);
    ide.write8(0xDD203Au, 0xE0);
    ide.write8(0xDD203Eu, 0x20);
    std::array<uint16_t, 256> got{};
    for (auto& word : got) word = ide.read16(0xDD2020u);
    uint32_t sum = 0;
    for (int i = 0; i < 128; i += 2) sum += (uint32_t{got[i]} << 16) | got[i + 1];
    expect(got[11] == (far ? 2 : 1) && (!far || sum == 0), far ? "IDE hides a partition beyond 4 GB" : "IDE leaves a partition up to 4 GB alone");
  }

  a500::Config aaa;
  aaa.aaa = true;
  aaa.a2090 = true;
  aaa.commodore_scsi_ctrl = 5;
  aaa.scsi_hd0 = small;
  auto settled = aaa;
  settled.hdf = (dir / "." / "small.hdf").string();
  settled.hd1 = small;
  settled.scsi_hd1 = small;
  a500::settle_hard_disks(settled);
  expect(settled.hdf.empty() && settled.hd1.empty() && settled.scsi_hd1.empty() && settled.scsi_hd0 == small, "a disk is attached only once");
  settled.hdf = large;
  a500::settle_hard_disks(settled);
  expect(settled.hdf == large && settled.scsi_hd0 == small, "a second disk stays on IDE");
  expect(a500::same_disk("media/x.hdz", "media/x.hdz.unpacked.hdf") && !a500::same_disk("media/x.hdz", "media/y.hdz") && !a500::same_disk("", ""),
         "an .hdz and its unpacked disk are the same");
  aaa.aaa_fast_mb = 64;
  a500::Machine mac(aaa);
  std::array<uint8_t, 512> block{};
  block.fill(0x77);
  expect(mac.gvp().transfer_target(0, 4096, block.data(), 512, true) == 0 && at(small, 4096) == 0x77, "a small SCSI disk saves what is written");
}

static void test_planar_mode(a500::Machine& mac) {
  const uint32_t C = 0x00DFF000u;
  const uint32_t plane = 0x00040000u, stride = 104;  // 832 pixels wide, 800 shown
  for (uint32_t a = 0; a < stride * 700 * 2; a += 4) write32(mac, plane + a, 0);
  for (uint32_t y = 0; y < 700; ++y) mac.write8(plane + y * stride + 50, 0x80);  // x = 400, colour 1
  mac.write8(plane + stride * 700 + 699 * stride + 103, 0x01);                   // x = 831, y = 699, colour 2
  mac.write16(C + 0x106, 0x0C00);
  mac.write16(C + 0x180, 0x0000);
  mac.write16(C + 0x182, 0x0F00);
  mac.write16(C + 0x184, 0x00F0);
  mac.write16(C + 0x1A2, 0x000F);  // sprite 0 colour 1
  write32(mac, C + 0x3E0, plane);
  write32(mac, C + 0x3E4, plane + stride * 700);
  write32(mac, C + 0x3C4, 0);
  write32(mac, C + 0x3C8, (600u << 16) | 800u);
  write32(mac, C + 0x3CC, stride);
  write32(mac, C + 0x3D4, 0);
  write32(mac, C + 0x3D8, (832u << 16) | 700u);
  write32(mac, C + 0x504, (7u << 8) | 2u);
  const auto px = [&mac](int x, int y) { return mac.framebuffer()[y * mac.fb_width() + x]; };
  mac.aaa_chipset().end_of_frame();
  expect(mac.fb_width() == 800 && mac.fb_height() == 600, "800x600 planar display is active");
  bool straight = true;
  for (int y = 0; y < 600; ++y) straight = straight && px(400, y) == 0xFF0000u && px(399, y) == 0 && px(401, y) == 0;
  expect(straight, "a vertical line is straight on every row");

  write32(mac, C + 0xC04, 0x00123456u);  // entry 1 of the 24-bit palette
  write32(mac, C + 0x504, (7u << 8) | 0x800u | 2u);
  mac.aaa_chipset().end_of_frame();
  expect(px(400, 300) == 0x123456u, "bitplanes can use the AAA palette");
  write32(mac, C + 0x504, (7u << 8) | 2u);

  write32(mac, C + 0x3D4, (37u << 16) | 150u);
  mac.aaa_chipset().end_of_frame();
  expect(px(363, 0) == 0xFF0000u && px(794, 549) == 0x00FF00u, "the display scrolls over a larger bitmap");
  expect(px(363, 549) == 0xFF0000u && px(363, 550) == 0, "nothing is shown past the bottom of the bitmap");
  write32(mac, C + 0x3D4, 0x0000FFD8u);  // dragged down 40 lines
  mac.aaa_chipset().end_of_frame();
  expect(px(400, 39) == 0 && px(400, 40) == 0xFF0000u, "a dragged screen starts lower");

  write32(mac, C + 0x3D4, 0);
  const uint32_t spr = 0x00030000u;
  mac.write16(spr, 0x2C40);      // VSTART 44
  mac.write16(spr + 2, 0x2D00);  // VSTOP 45
  mac.write16(spr + 4, 0x8000);
  mac.write16(spr + 6, 0x0000);
  mac.write16(C + 0x1FC, 0);
  write32(mac, C + 0x120, spr);
  mac.write16(C + 0x096, 0x8220);
  write32(mac, C + 0x3D0, (790u << 16) | 595u);
  mac.aaa_chipset().end_of_frame();
  expect(px(790, 595) == 0x0000FFu, "the pointer reaches the far corner");
  mac.write16(C + 0x096, 0x0020);
  write32(mac, C + 0x504, 0);
  expect(!mac.aaa_chipset().display_active(), "the native display comes back");
}

// The same picture in every other display mode, moved by the line table, with the
// display wrapping around the bitmap and a Monica sprite and its shadow on top.
static void test_scroll_and_sprites(a500::Machine& mac) {
  auto& aaa = mac.aaa_chipset();
  constexpr uint32_t kBits = 0x00040000u, kLines = 0x00030000u, kSprite = 0x00031000u, kShade = 0x00032000u,
                     kPalette = 0x00033000u;
  constexpr int kW = 64, kH = 16, kShownW = 320, kShownH = 200;  // bitmap and display
  constexpr uint32_t kPlane = 0x4000u, kColours[2] = {0x102030u, 0xFF8040u};
  const auto on = [](int x, int y) { return x / 4 == y / 4; };  // whole PACKLUT cells
  expect(aaa.read32(0x484) == 7u, "AAAFEATURES reports line scroll, sprites, Mary DMA, her eight voices and CLUT bitplanes");
  aaa.write32(0xC00, kColours[0]);
  aaa.write32(0xC04, kColours[1]);
  for (int i = 0; i < 8; ++i) write32(mac, kSprite + i * 4u, 0x02000202u);       // 4x8, colour 0 is transparent
  for (int i = 0; i < 8; ++i) write32(mac, kShade + i * 4u, 0x03030303u);
  for (int i = 0; i < 256; ++i) write32(mac, kPalette + i * 4u, 0);
  write32(mac, kPalette + 8, 0x00ABCDEFu);
  write32(mac, kPalette + 12, 0x01000000u);
  for (int y = 0; y < kShownH; ++y)
    write32(mac, kLines + y * 4u, (static_cast<uint32_t>(y * 9) << 16) | static_cast<uint32_t>(15 - (y & 15)));
  for (int mode = 1; mode <= 5; ++mode) {
    for (uint32_t a = 0; a < kPlane * 10; a += 4) write32(mac, kBits + a, 0);
    uint32_t stride = 0;
    for (int y = 0; y < kH; ++y) {
      for (int x = 0; x < kW; ++x) {
        const bool b = on(x, y);
        const uint32_t c = kColours[b];
        if (mode == 1) {  // HAM10, from the palette
          stride = kW / 8;
          const uint32_t at = kBits + static_cast<uint32_t>(y) * stride + static_cast<uint32_t>(x / 8);
          if (b) mac.write8(at, static_cast<uint8_t>(mac.read8(at) | (0x80 >> (x & 7))));
        } else if (mode == 2) {
          stride = kW;
          mac.write8(kBits + static_cast<uint32_t>(y * kW + x), b);
        } else if (mode == 3) {
          stride = kW * 2;
          mac.write16(kBits + static_cast<uint32_t>(y * kW + x) * 2, b ? 0x7FFF : 0);
        } else if (mode == 4) {
          stride = kW;
          for (uint32_t p = 0; p < 3; ++p)
            mac.write8(kBits + p * kPlane + static_cast<uint32_t>(y * kW + x), static_cast<uint8_t>(c >> (16 - 8 * p)));
        } else if (!(x & 3) && !(y & 3)) {
          stride = kW / 4 * 6;
          const uint32_t at = kBits + static_cast<uint32_t>(y / 4) * stride + static_cast<uint32_t>(x / 4) * 6;
          mac.write16(at, 0x0001);
          write32(mac, at + 2, b ? 0xFFFFFFFFu : 0);
        }
      }
    }
    for (uint32_t p = 0; p < 10; ++p) aaa.write32(p < 6 ? 0x3E0 + p * 4 : 0x5D8 + (p - 6) * 4, kBits + p * kPlane);
    aaa.write32(0x3C4, 0);
    aaa.write32(0x3C8, (static_cast<uint32_t>(kShownH) << 16) | kShownW);
    aaa.write32(0x3CC, stride);
    aaa.write32(0x3D8, (static_cast<uint32_t>(kW) << 16) | kH);
    aaa.write32(0x3DC, kLines);
    for (uint32_t n = 0; n < 8; ++n) aaa.write32(0x608 + n * 16, 0);
    const auto sprite = [&](uint32_t n, uint32_t image, int x, int y) {
      aaa.write32(0x600 + n * 16, image);
      aaa.write32(0x604 + n * 16, (static_cast<uint32_t>(x & 0xFFFF) << 16) | static_cast<uint32_t>(y & 0xFFFF));
      aaa.write32(0x608 + n * 16, (4u << 16) | 8u);
      aaa.write32(0x60C + n * 16, 4);
    };
    sprite(0, kSprite, 318, -3);  // over the right edge and the top
    sprite(1, kShade, 316, 4);
    aaa.write32(0x680, kPalette);
    aaa.write32(0x504, 0xF000u | (static_cast<uint32_t>(mode) << 8) | 10u);
    aaa.end_of_frame();
    bool same = mac.fb_width() == kShownW && mac.fb_height() == kShownH;
    for (int y = 0; same && y < kShownH; ++y) {
      for (int x = 0; x < kShownW; ++x) {
        const bool b = on((x + y * 9) % kW, 15 - (y & 15));
        uint32_t want = mode == 3 ? (b ? 0xFFFFFFu : 0) : kColours[b];
        if (x >= 316 && y >= 4 && y < 12) want = (want >> 1) & 0x7F7F7Fu;
        if (y < 5 && x == 318) want = 0xABCDEFu;
        same = same && mac.framebuffer()[y * kShownW + x] == want;
      }
    }
    expect(same, ("line scroll, wrapping, sprites and shadow in display mode " + std::to_string(mode)).c_str());
  }
  aaa.write32(0x504, 0);
}

// Mary's sample DMA: rate, 16-bit and 8-bit samples, stereo, and a new location at the end.
static void test_mary_dma(a500::Machine& mac) {
  auto& aaa = mac.aaa_chipset();
  const uint32_t first = 0x00012000u, next = 0x00012100u;
  for (uint32_t i = 0; i < 4; ++i) mac.write16(first + i * 2, static_cast<uint16_t>(0x1000 * (i + 1)));
  for (uint32_t i = 0; i < 4; ++i) mac.write16(next + i * 2, 0);
  const auto run = [&](int samples) {
    for (int i = 0; i < samples * 80; ++i) aaa.color_clock();
    std::vector<int16_t> pcm(static_cast<size_t>(samples) * 2, 0);
    aaa.mix_audio(pcm);
    return pcm;
  };
  run(1);
  aaa.write32(0x4B8, first);  // channel 5
  aaa.write32(0x4BC, 4);
  aaa.write32(0x4C0, 160);    // half the output rate: every sample twice
  aaa.write32(0x4C4, 32);     // half volume
  aaa.write32(0x4CC, 0xB);    // on, 16-bit, right
  aaa.write32(0x4B8, next);   // and then silence
  const auto pcm = run(12);
  bool ok = true;
  for (size_t i = 0; i < 12; ++i) {
    const int want = i < 8 ? static_cast<int>(i / 2 + 1) * 0x800 : 0;
    ok = ok && pcm[i * 2] == 0 && pcm[i * 2 + 1] == want;
  }
  expect(ok, "Mary plays a 16-bit sample once at its own rate and volume, on the right only");
  aaa.write32(0x4CC, 0);

  // Voices 0-3 have the same registers at $700, and do not disturb the others.
  aaa.write32(0x730, first);  // voice 2
  aaa.write32(0x734, 4);
  aaa.write32(0x738, 80);
  aaa.write32(0x73C, 64);
  aaa.write32(0x744, 0x7);  // on, 16-bit, left
  aaa.write32(0x4B8, first);
  aaa.write32(0x4C0, 80);
  aaa.write32(0x4C4, 64);
  aaa.write32(0x4CC, 0xB);
  const auto both = run(8);
  ok = true;
  for (size_t i = 0; i < 8; ++i) {
    const int want = static_cast<int>(i % 4 + 1) * 0x1000;
    ok = ok && both[i * 2] == want && both[i * 2 + 1] == want;
  }
  expect(ok, "a lower and an upper voice of Mary play together");
  aaa.write32(0x744, 0);
  aaa.write32(0x4CC, 0);
}

// The Kickstart 3.1 of the A4000T leaves the Workbench to the disk.
static void test_kickstart_without_workbench() {
  namespace fs = std::filesystem;
  auto t = fake_kickstart();
  put32(t, 12, (40u << 16) | 70u);
  expect(a500::kickstart_lacks_workbench(t) && !a500::kickstart_has_workbench_for_a4000(t), "a Kickstart without workbench.library is noticed");
  auto good = t;
  const auto resident = [&](size_t at, const char* name) {
    good[at] = 0x4A;
    good[at + 1] = 0xFC;
    put32(good, at + 2, 0x00F80000u + static_cast<uint32_t>(at));
    put32(good, at + 6, 0x00F80000u + static_cast<uint32_t>(at) + 64);
    put32(good, at + 14, 0x00F80000u + static_cast<uint32_t>(at) + 32);
    std::memcpy(good.data() + at + 32, name, std::strlen(name) + 1);
  };
  resident(0x5000, "workbench.library");
  expect(!a500::kickstart_lacks_workbench(good) && !a500::kickstart_has_workbench_for_a4000(good), "a Kickstart for another Amiga is not offered");
  resident(0x5100, "A4000 bonus");
  expect(a500::kickstart_has_workbench_for_a4000(good), "a Kickstart for the A4000 is recognised");
  expect(!a500::kickstart_lacks_workbench({}) && !a500::kickstart_has_workbench_for_a4000({}), "a missing ROM is not judged");

  const fs::path dir = fs::temp_directory_path() / "groktoys_kickstart_test";
  fs::remove_all(dir);
  fs::create_directories(dir);
  const auto save = [&](const char* name, const std::vector<uint8_t>& d) {
    std::ofstream(dir / name, std::ios::binary).write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
  };
  save("a.rom", t);
  save("b.rom", std::vector<uint8_t>(1000));
  expect(a500::find_kickstart_with_workbench({(dir / "none").string(), dir.string()}).empty(), "no Kickstart with a Workbench is found when there is none");
  save("c.rom", good);
  expect(a500::find_kickstart_with_workbench({(dir / "none").string(), dir.string()}) == (dir / "c.rom").string(), "the Kickstart with a Workbench is found");
  fs::remove_all(dir);
}

// The processors of the CPU menu.
static void test_cpu_choices() {
  using a500::CpuChoice;
  using Bus = a500::Bus;
  struct Want {
    CpuChoice choice;
    Bus::CpuModel cpu;
    Bus::FpuModel fpu;
    Bus::MmuModel mmu;
    bool is_64;
    const char* label;
  };
  const Want want[] = {
      {CpuChoice::M68030_68881, Bus::CpuModel::M68030, Bus::FpuModel::M68881, Bus::MmuModel::Internal68030, false, ": 68030 + 68881 ("},
      {CpuChoice::M68030_68882, Bus::CpuModel::M68030, Bus::FpuModel::M68882, Bus::MmuModel::Internal68030, false, ": 68030 + 68882 ("},
      {CpuChoice::M68040, Bus::CpuModel::M68040, Bus::FpuModel::Internal68040, Bus::MmuModel::Internal68040, false, ": 68040 ("},
      {CpuChoice::M68060, Bus::CpuModel::M68060, Bus::FpuModel::Internal68060, Bus::MmuModel::Internal68060, false, ": 68060 ("},
      {CpuChoice::M68060_64, Bus::CpuModel::M68060, Bus::FpuModel::Internal68060, Bus::MmuModel::Internal68060, true, ": 68060-64 ("},
  };
  a500::Config cfg;
  cfg.a4000 = 2;
  cfg.aaa = true;
  cfg.aaa_fast_mb = 64;
  cfg.no_work_disk = true;
  for (const Want& w : want) {
    cfg.mmu_override = 1;  // a choice from the full menus gives way
    a500::choose_cpu(cfg, w.choice);
    const auto m = std::make_unique<a500::Machine>(cfg);
    const auto label = m->cpu_label();
    expect(a500::cpu_choice(cfg) == w.choice && m->cpu_model() == w.cpu && m->fpu_model() == w.fpu && m->mmu_model() == w.mmu && m->cpu_mmu() &&
               m->cpu_64bit() == w.is_64 && (m->fast64_base() != 0) == w.is_64,
           "the chosen processor is in the Amiga");
    expect(label.find(w.label) != std::string::npos && label.find('[') == std::string::npos, "the status bar names it");
  }
  cfg.cpu_override = 0;
  expect(a500::Machine(cfg).cpu_64bit(), "without a choice it is the 68060-64");
  cfg.cpu_override = 11;
  expect(a500::cpu_choice(cfg) == CpuChoice::Other, "a processor without an FPU is not in the menu");
}

// The CD-ROM drive, SCSI unit 2 of the A4091.
static void test_scsi_cdrom() {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "groktoys_cdrom_test";
  fs::remove_all(dir);
  fs::create_directories(dir);
  const std::string one = (dir / "one.iso").string(), two = (dir / "two.iso").string();
  a500::create_iso9660(one, "ONE", {{"A.TXT", {1, 2, 3}}});
  a500::create_iso9660(two, "TWO", {{"B.TXT", {4, 5, 6}}});

  a500::Config cfg;
  cfg.a4000 = 2;
  cfg.aaa = true;
  cfg.cpu_override = 13;
  cfg.commodore_scsi_ctrl = 5;
  cfg.a2090 = true;
  cfg.aaa_fast_mb = 64;
  cfg.z3_ram_mb = 0;
  cfg.no_work_disk = true;
  a500::Machine first(cfg);
  auto& drive = first.gvp();
  const auto cmd = [&](std::vector<uint8_t> cdb, std::vector<uint8_t>& in) {
    cdb.resize(10);
    return drive.exec_cdrom_cdb(cdb.data(), 10, in);
  };
  std::vector<uint8_t> in;
  expect(cmd({0x12, 0, 0, 0, 36}, in) == 0 && in.size() == 36 && in[0] == 5 && in[1] == 0x80, "the drive says it is a CD-ROM drive");
  expect(cmd({0x00}, in) == 2 && cmd({0x03, 0, 0, 0, 18}, in) == 0 && in[2] == 2 && in[12] == 0x3A, "an empty drive is not ready");
  a500::CdRomImage cd;
  expect(a500::load_cdrom_image(one, cd), "the test CD loads");
  drive.insert_cdrom(std::move(cd), true);
  expect(cmd({0x00}, in) == 0 && cmd({0x28, 0, 0, 0, 0, 16, 0, 0, 1, 0}, in) == 0 && in.size() == 2048 && std::memcmp(&in[1], "CD001", 5) == 0,
         "sectors of 2048 bytes are read");
  // The driver divides by the geometry, so an answer without one stops the Amiga.
  expect(cmd({0x1A, 0, 4, 0, 254}, in) == 2 && in.empty() && cmd({0x03, 0, 0, 0, 18}, in) == 0 && in[2] == 5 && in[12] == 0x24,
         "the drive has no hard disk geometry");
  expect(cmd({0x1A, 0, 0x3F, 0, 254}, in) == 0 && in.size() > 12, "the pages of a CD-ROM drive are still there");
  expect(cmd({0x2A, 0, 0, 0, 0, 0, 0, 0, 1}, in) == 2, "the CD cannot be written");

  a500::Machine m(cfg);
  expect(m.gvp_cdrom_ready() && !m.cdrom_inserted(), "the A4000 with an A4091 has an empty CD-ROM drive");
  expect(m.insert_cdrom(one) && m.gvp().cdrom_inserted() && m.cdrom_volume_id() == "ONE", "a CD goes into the empty drive at once");
  expect(m.insert_cdrom(two) && m.cdrom_inserted() && !m.gvp().cdrom_inserted(), "a swapped CD leaves the drive empty first");
  for (int i = 0; i < 230; ++i) m.run_frame();
  expect(m.gvp().cdrom_inserted() && m.cdrom_volume_id() == "TWO", "then the new CD is in the drive");
  m.eject_cdrom();
  expect(!m.cdrom_inserted() && m.gvp_cdrom_ready(), "the CD is ejected");
  cfg.cdrom = one;
  const auto last = std::make_unique<a500::Machine>(cfg);
  expect(last->gvp().cdrom_inserted(), "a CD from the settings is in the drive at the start");

  // Near disk access a fast CPU may run ahead of time, which drops sound. So that must not happen
  // for a look into an empty drive, nor while something plays.
  cfg.cdrom.clear();
  cfg.cpu_mhz = a500::Config::kJit66;
  const auto fast = std::make_unique<a500::Machine>(cfg);
  const auto ask = [&](std::vector<uint8_t> cdb) {
    cdb.resize(10);
    fast->gvp().exec_cdrom_cdb(cdb.data(), 10, in);
    for (int i = 0; i < 2; ++i) fast->run_frame();
    return fast->turbo_io_active();
  };
  expect(!ask({0x00}) && !ask({0x03, 0, 0, 0, 18}) && !ask({0x25}) && !ask({0x43, 0, 0, 0, 0, 0, 0, 0, 12}),
         "a look for a CD in an empty drive is no disk access");
  a500::CdRomImage again;
  expect(a500::load_cdrom_image(one, again), "the test CD loads again");
  fast->gvp().insert_cdrom(std::move(again), true);
  const std::vector<uint8_t> read = {0x28, 0, 0, 0, 0, 16, 0, 0, 1, 0};
  expect(!ask({0x00}) && ask(read), "a silent Amiga hurries while the CD is read");
  auto& mary = fast->aaa_chipset();
  for (uint32_t i = 0; i < 256; ++i) fast->write16(0x12000 + i * 2, i & 16 ? 0x2000 : 0xE000);
  mary.write32(0x4B8, 0x12000);
  mary.write32(0x4BC, 256);
  mary.write32(0x4C0, 80);
  mary.write32(0x4C4, 64);
  mary.write32(0x4CC, 0xB);
  expect(!ask(read), "but not while sound plays");
  mary.write32(0x4CC, 0);
  for (int i = 0; i < 60; ++i) fast->run_frame();
  expect(ask(read), "and again when it is silent");
  fs::remove_all(dir);
}

// Compressed hard disk images: unpacking, damage, and a working disk that keeps the changes.
static void test_damaged_disk() {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "groktoys_damaged_disk_test";
  fs::remove_all(dir);
  fs::create_directories(dir);
  const std::string hdf = (dir / "disk.hdf").string();
  const auto d = large_disk();
  std::ofstream(hdf, std::ios::binary).write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
  a500::allow_holes(hdf);
  a500::format_blank_partitions(hdf, {1, 2, 3}, 0);
  uint32_t file = 0;
  {
    a500::FfsVolume v(hdf, 0);
    v.make_dir("S");
    v.add_file("S/Startup", std::vector<uint8_t>(100000, 65), 0, {1, 2, 3});
    v.commit();
    file = v.find("S/Startup").block;
  }
  const uint64_t start = 4096, root = (1024ull * 4096 - 1 + 2) / 2;
  const auto change = [&](uint64_t block, size_t at, uint32_t value) {  // and keep the checksum right
    std::fstream f(hdf, std::ios::binary | std::ios::in | std::ios::out);
    std::array<uint8_t, 512> b{};
    f.seekg(static_cast<std::streamoff>((start + block) * 512));
    f.read(reinterpret_cast<char*>(b.data()), 512);
    const auto get = [&](size_t o) { return (uint32_t{b[o]} << 24) | (uint32_t{b[o + 1]} << 16) | (uint32_t{b[o + 2]} << 8) | b[o + 3]; };
    const auto put = [&](size_t o, uint32_t v) {
      for (int i = 0; i < 4; ++i) b[o + i] = static_cast<uint8_t>(v >> (24 - 8 * i));
    };
    const uint32_t before = get(at);
    put(at, value);
    put(20, get(20) + before - value);
    f.seekp(static_cast<std::streamoff>((start + block) * 512));
    f.write(reinterpret_cast<const char*>(b.data()), 512);
    return before;
  };
  expect(a500::boot_volume_damage(hdf).empty(), "a good disk is not damaged");
  change(root, 78 * 4, 0);
  expect(a500::boot_volume_damage(hdf).empty(), "a disk that was in use when the emulator stopped is not damaged");
  const uint32_t type = change(file, 0, 0);
  expect(a500::boot_volume_damage(hdf).starts_with("block " + std::to_string(file)), "a lost file header is found");
  change(file, 0, type);
  const uint32_t more = change(file, 126 * 4, 77777);
  expect(more != 0 && a500::boot_volume_damage(hdf).starts_with("block 77777"), "a lost block list is found");
  change(file, 126 * 4, more);
  expect(a500::boot_volume_damage(hdf).empty(), "and the repaired disk is good again");
  expect(a500::boot_volume_damage((dir / "none.hdf").string()).empty(), "no disk, no damage");
}

static void test_hdz() {
  namespace fs = std::filesystem;
  // Made by zlib: letters, and zeros around a few digits, in Huffman codes of its own.
  static const uint8_t kPacked[] = {
      0x1F, 0x8B, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x03, 0xED, 0xD2, 0x4B, 0x0E, 0x90, 0x30, 0x14,
      0x86, 0x51, 0x97, 0xE4, 0x7B, 0x4E, 0x29, 0x2D, 0x14, 0x28, 0x6F, 0xBA, 0xFF, 0x9D, 0x18, 0x13, 0x13,
      0xA7, 0x3A, 0x34, 0x9E, 0x73, 0x07, 0xFF, 0xFC, 0xCB, 0xED, 0xBA, 0x9F, 0x42, 0xE8, 0xFB, 0x18, 0x87,
      0x94, 0xC7, 0xA9, 0xCC, 0xCB, 0x5A, 0xF7, 0xE3, 0xBA, 0xDF, 0x16, 0x62, 0x1A, 0xCB, 0x52, 0xF7, 0xF3,
      0x6E, 0x61, 0xC8, 0x65, 0xD9, 0xCE, 0xA7, 0x8B, 0xB9, 0xAC, 0xFB, 0xD5, 0xFA, 0x5C, 0xEA, 0xF1, 0x84,
      0x54, 0xEA, 0xF9, 0xF6, 0x79, 0xDE, 0xEF, 0x90, 0xE6, 0xED, 0x0E, 0x79, 0x39, 0xDE, 0x38, 0xD5, 0x2B,
      0xE4, 0xF5, 0xEC, 0xD2, 0x72, 0x76, 0x79, 0xBD, 0xC2, 0x58, 0xEF, 0x58, 0x8E, 0x96, 0xD7, 0x3B, 0xCE,
      0x67, 0x98, 0xF6, 0x96, 0xEB, 0x9B, 0xEA, 0x93, 0xD6, 0x27, 0xD5, 0x37, 0x6F, 0x6D, 0xDC, 0xBB, 0x72,
      0xC6, 0xE5, 0x49, 0x5B, 0x57, 0xAE, 0xA1, 0xB6, 0xE9, 0x8C, 0xB5, 0x95, 0x2B, 0x6D, 0x61, 0x79, 0xA7,
      0x2B, 0xED, 0xFD, 0xDA, 0xE6, 0x67, 0xBA, 0xF2, 0x31, 0xEC, 0x71, 0xEB, 0x6B, 0x58, 0xBB, 0xE5, 0xD7,
      0xAD, 0xA1, 0xF6, 0x5B, 0xDC, 0x87, 0x23, 0x5F, 0xD3, 0x33, 0xB7, 0xB5, 0xDF, 0xD3, 0x35, 0xBD, 0x4B,
      0xD8, 0xD2, 0x55, 0x5A, 0x8D, 0xE7, 0xD4, 0xEA, 0x70, 0x95, 0x6E, 0x4B, 0xCF, 0x12, 0xCF, 0xD2, 0xED,
      0x63, 0xDB, 0xF2, 0x5B, 0xD3, 0xB3, 0xA6, 0xA7, 0xA6, 0xB7, 0xE6, 0xB6, 0x4F, 0xE1, 0x9C, 0xE3, 0xBD,
      0xE6, 0x76, 0x94, 0x78, 0xD7, 0x31, 0x5C, 0x6B, 0xEE, 0xCE, 0x25, 0x75, 0xE7, 0x9A, 0xC3, 0x55, 0xA7,
      0xF8, 0x1E, 0x4B, 0x0E, 0xF7, 0x36, 0xA7, 0x70, 0xEF, 0x73, 0xEE, 0xDF, 0xB3, 0x96, 0x14, 0x9E, 0xA3,
      0x96, 0xDC, 0xB7, 0x6B, 0x5F, 0x4B, 0x8E, 0xDD, 0x73, 0x6E, 0x4B, 0xC9, 0x43, 0x68, 0xF7, 0xB9, 0xD7,
      0xA5, 0x8C, 0x29, 0x86, 0xF6, 0xDE, 0xD7, 0xB1, 0xD7, 0x75, 0x99, 0xCB, 0x34, 0xE6, 0x34, 0xC4, 0xD8,
      0xF7, 0x21, 0x74, 0xBF, 0xE9, 0xAD, 0xB7, 0xDE, 0x7A, 0xEB, 0xAD, 0xB7, 0xDE, 0x7A, 0xEB, 0xAD, 0xF7,
      0xDF, 0xF5, 0xFE, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFC, 0xB7, 0x3E, 0x7E, 0xFA,
      0xFC, 0xE5, 0xEB, 0xB7, 0xEF, 0xE6, 0x0F, 0xC6, 0xB7, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x82, 0x1F, 0x92, 0x5E, 0xE7, 0x86, 0xF0, 0x49, 0x02, 0x00};
  const std::vector<uint8_t> packed(std::begin(kPacked), std::end(kPacked));
  std::vector<uint8_t> plain(150000), out;
  for (size_t i = 0; i < 3000; ++i) plain[i] = static_cast<uint8_t>((i * i >> 5) % 23 + 65);
  for (size_t i = 0; i < 300; ++i) plain[100000 + i] = static_cast<uint8_t>(i % 7 + 48);
  expect(a500::gunzip(packed, out) && out == plain, "gzip data is unpacked");
  auto twice = packed;
  twice.insert(twice.end(), packed.begin(), packed.end());
  twice.resize(twice.size() + 100);
  expect(a500::gunzip(twice, out) && out.size() == plain.size() * 2, "two gzip members and padding are unpacked");
  auto wrong = packed;
  wrong[wrong.size() - 6] ^= 1;
  expect(!a500::gunzip(wrong, out), "a wrong checksum is noticed");
  const std::vector<uint8_t> cut(packed.begin(), packed.end() - 20);
  expect(!a500::gunzip(cut, out), "a file that is cut off is noticed");

  const fs::path dir = fs::temp_directory_path() / "groktoys_hdz_test";
  fs::remove_all(dir);
  fs::create_directories(dir);
  const std::string hdz = (dir / "disk.hdz").string(), work = hdz + ".unpacked.hdf";
  const auto save = [](const std::string& path, const std::vector<uint8_t>& d) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
  };
  const auto load = [](const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
  };
  save(hdz, packed);
  auto image = a500::open_hd_image(hdz);
  expect(!image.failed && image.path == work && load(work) == plain, "an .hdz is unpacked beside itself");

  // An Amiga 600 writes sector 2 of its IDE disk.
  {
    a500::Config cfg;
    cfg.a600 = true;
    cfg.side = 2;
    cfg.hdf = hdz;
    cfg.hd1 = hdz + ".none";
    cfg.cdrom_enabled = false;
    cfg.printer = false;
    a500::Machine mac(cfg);
    expect(mac.hd_present(0) && mac.hd_image_error().empty(), "the IDE controller takes an .hdz");
    mac.write8(0x00DA2018, 0xE0);
    mac.write8(0x00DA2008, 1);
    mac.write8(0x00DA200C, 2);
    mac.write8(0x00DA2010, 0);
    mac.write8(0x00DA2014, 0);
    mac.write8(0x00DA201C, 0x30);
    for (int i = 0; i < 256; ++i) mac.write16(0x00DA2000, 0x1234);
  }
  auto changed = plain;
  for (size_t i = 1024; i < 1536; ++i) changed[i] = i & 1 ? 0x34 : 0x12;
  expect(load(hdz) == packed, "writing to the disk leaves the .hdz alone");
  expect(load(work) == changed, "the working disk has what was written");

  fs::last_write_time(hdz, fs::last_write_time(work) + std::chrono::hours(1));
  image = a500::open_hd_image(hdz);
  expect(image.path == work && load(work) == changed, "a new copy of the same .hdz keeps the working disk");

  save(hdz, twice);
  fs::last_write_time(hdz, fs::last_write_time(work) - std::chrono::hours(1));
  image = a500::open_hd_image(hdz);
  expect(image.path == work && load(work).size() == plain.size() * 2, "another .hdz with that name is unpacked");
  expect(load(hdz + ".unpacked.old-1.hdf") == changed, "and the disk with the changes is kept");

  save(hdz, wrong);
  {
    a500::Config cfg;
    cfg.a600 = true;
    cfg.side = 2;
    cfg.hdf = hdz;
    cfg.hd1 = hdz + ".none";
    a500::Machine mac(cfg);
    expect(!mac.hd_present(0) && mac.hd_image_error().find("checksum") != std::string::npos, "a damaged .hdz is reported, not used");
    expect(mac.attach_hd_live(0, work, false) && mac.hd_image_error().empty(), "another disk can take its place");
  }
  expect(load(work).size() == plain.size() * 2 && !fs::exists(work + ".part"), "a damaged .hdz changes nothing on the disk");
  save(hdz, plain);
  expect(a500::open_hd_image(hdz).path == hdz, "an image that is not compressed is used as it is");
  fs::remove_all(dir);
}

static void test_genlock_probe(a500::Machine& mac) {
  const uint32_t C = 0x00DFF000u;
  const auto moves = [&] {
    const uint16_t a = mac.read16(C + 6);
    for (int i = 0; i < 50; ++i) mac.chipset().color_clock();
    return mac.read16(C + 6) != a;
  };
  mac.write16(C + 0x100, 0x0200);
  expect(moves(), "beam counter runs");
  mac.write16(C + 0x100, 0x0202);
  expect(!moves(), "beam counter stops on external sync without a genlock");
  mac.write16(C + 0x100, 0x0200);
  expect(moves(), "beam counter runs again");
}

int main() {
  a500::Config cfg;
  cfg.a4000 = 2;
  cfg.aaa = true;
  cfg.cpu64 = true;
  cfg.cpu_override = 13;
  cfg.a4000_ram_mb = 16;
  cfg.aaa_chip_mb = 16;
  cfg.aaa_fast_mb = 4096;
  cfg.z3_ram_mb = 4096;
  cfg.kickstart.clear();
  a500::Machine mac(cfg);

  // 1. Machine & CPU/MMU/FPU configuration
  expect(mac.aaa_active(), "AAA machine flag");
  expect(mac.chip_kb() == 16 * 1024, "AAA chip RAM is 16 MB (Andrea)");
  expect(mac.z3_ram_mb() == 4096, "68060-64 Fast RAM is full 4 GB (4096 MB)");
  expect(mac.cpu_model() == a500::Bus::CpuModel::M68060, "68060 selected");
  expect(mac.cpu_64bit(), "68060-64 64-bit extensions enabled");
  expect(mac.cpu_mmu() && mac.mmu_model() == a500::Bus::MmuModel::Internal68060, "Full 68060 paged MMU enabled");
  expect(mac.fpu_present() && mac.fpu_model() == a500::Bus::FpuModel::Internal68060, "Full 68060 FPU enabled");

  // 2. Andrea extra Chip RAM window at $80000000 + Monica CLUT & MONITORID
  mac.write16(0x80000100u, 0xCAFE);
  expect(mac.read16(0x80000100u) == 0xCAFE, "Andrea extended AAA Chip RAM read/write at $80000000");

  mac.write16(0xDFFC00, 0x0012);
  mac.write16(0xDFFC02, 0x3456);
  const uint16_t cr = mac.read16(0xDFFC00);
  const uint16_t cg = mac.read16(0xDFFC02);
  expect(cr == 0x0012 && cg == 0x3456, "Monica CLUT write/read COLOR0");
  expect(mac.aaa_chipset().read32(0xC00) == 0x00123456u, "Monica CLUT stores 25-bit COLOR0");

  mac.write16(0xDFF488, 0);
  expect(mac.read16(0xDFF488) == 0x0000, "MONITORID high word readable");
  expect(mac.read16(0xDFF48A) == 0x0AAA, "MONITORID reports AAA ($0AAA)");

  // 3. Linda + Monica AAA chunky display rendering test
  mac.write16(0x00010000u, 0x7C00);  // RGB555 pure red at pixel (0,0)
  mac.aaa_chipset().write32(0x3E0, 0x00010000u);  // BPL1PT = $10000
  mac.aaa_chipset().write32(0x3C4, 0x00000000u);  // DIWSTRT = (0,0)
  mac.aaa_chipset().write32(0x3C8, (200u << 16) | 320u);  // DIWSTOP = 320x200
  mac.aaa_chipset().write32(0x504, 3u << 8);      // mode 3 = 16-bit chunky
  mac.aaa_chipset().end_of_frame();
  expect(mac.aaa_chipset().display_active(), "Monica/Linda AAA display activates on mode=3");
  expect(mac.aaa_chipset().framebuffer()[0] == 0x00FF0000u, "Linda/Monica 16-bit chunky renders pixel RGB");
  mac.aaa_chipset().write32(0x504, 0u);           // back to compat mode

  // 4. Mary 16-bit 8-channel audio test
  mac.write16(0x00012000u, 0x4000);  // 16-bit positive PCM sample
  mac.aaa_chipset().write32(0x4A0, 0x00012000u);  // ch4 LC
  mac.aaa_chipset().write32(0x4A4, 1u);           // ch4 LEN = 1 sample
  mac.aaa_chipset().write32(0x4A8, 1u);           // ch4 PER = 1
  mac.aaa_chipset().write32(0x4AC, 64u);          // ch4 VOL = 64
  mac.aaa_chipset().write32(0x4B4, 0x0007u);      // ch4 CTL: enable + 16-bit wide + left
  mac.aaa_chipset().write32(0x490, 0x4D415259u);  // 'MARY' enable handshake
  for (int i = 0; i < 160; ++i) mac.aaa_chipset().color_clock();  // two output samples
  std::vector<int16_t> pcm(4, 0);
  mac.aaa_chipset().mix_audio(pcm);
  expect(mac.aaa_chipset().mary_audio_enabled() && pcm[0] == 0x4000 && pcm[1] == 0,
         "Mary 16-bit channel 4 mixes left stereo sample");
  mac.aaa_chipset().write32(0x4B4, 0u);
  mac.aaa_chipset().write32(0x504, 0u);

  // 5. Execute 68060-64 extended opcodes + full 4 GB Fast RAM access at top of 4 GB ($1_FFFF_FF00)
  // Clear CIA-A OVL so Chip RAM ($000000..$1FFFFF) is visible to CPU instruction fetch.
  mac.write8(0xBFE201, 0x03);
  mac.write8(0xBFE001, 0x00);
  // Place a small 68060-64 test routine in Chip RAM at $00020000:
  //   GETMEM64 base -> D0.Q   ($4E7C $A000)
  //   GETMEM64 size -> D1.Q   ($4E7C $A208)
  //   MOVE.L #$FFFFFF00, D2   ($243C $FFFFFF00)
  //   MOVEQ  #1, D4           ($7801)
  //   PACK64 D4 -> D2.H       ($4E7C $C404)   ; D2.Q = $00000001_FFFFFF00 (top of 4 GB Fast RAM!)
  //   MOVE.L #$11223344, D3   ($263C $11223344)
  //   MOVE.L #$55667788, D5   ($2A3C $55667788)
  //   PACK64 D5 -> D3.H       ($4E7C $C605)   ; D3.Q = $55667788_11223344
  //   ST64.Q D3.Q, (D2.Q)     ($4E7C $9602)   ; store quadword at top of 4 GB Fast RAM
  //   LD64.Q (D2.Q), D6.Q     ($4E7C $8C02)   ; load it back into D6.Q
  //   UNPACK64 D6.H -> D7.L   ($4E7C $DC07)   ; D7.L = $55667788, D6.L = $11223344
  //   STOP #$2700             ($4E72 $2700)
  const uint16_t prog[] = {
      0x4E7C, 0xA000,
      0x4E7C, 0xA208,
      0x243C, 0xFFFF, 0xFF00,
      0x7801,
      0x4E7C, 0xC404,
      0x263C, 0x1122, 0x3344,
      0x2A3C, 0x5566, 0x7788,
      0x4E7C, 0xC605,
      0x4E7C, 0x9602,
      0x4E7C, 0x8C02,
      0x4E7C, 0xDC07,
      0x4E72, 0x2700,
  };
  uint32_t pc = 0x00020000u;
  for (uint16_t w : prog) {
    mac.write16(pc, w);
    pc += 2;
  }
  mac.cpu().pc = 0x00020000u;
  mac.cpu().sr = 0x2700u;
  mac.cpu().stopped = false;
  for (int i = 0; i < 16 && !mac.cpu().stopped; ++i) mac.cpu().step();
  expect(mac.cpu().d64(0) == 0x0000000100000000ull, "68060-64 GETMEM64 reports 64-bit Fast RAM base $1_0000_0000");
  expect(mac.cpu().d64(1) == 0x0000000100000000ull, "68060-64 GETMEM64 reports full 4 GB Fast RAM size");
  expect(mac.cpu().d[6] == 0x11223344u && mac.cpu().d[7] == 0x55667788u,
         "68060-64 ST64.Q/LD64.Q round-trips 64-bit quadword at top of 4 GB Fast RAM");

  // 6. Verify Kickstart AAA patch & real AmigaOS hunk patch binaries
  test_kickstart_patch();
  test_filesystem_patch();
  test_ieee_math_patch();
  test_large_disk();
  test_disk_files();
  test_damaged_disk();
  test_kickstart_without_workbench();
  test_cpu_choices();
  test_scsi_cdrom();
  test_disk_patch();
  test_planar_mode(mac);
  test_scroll_and_sprites(mac);
  test_mary_dma(mac);
  test_genlock_probe(mac);

  const auto lib60 = a500::build_68060_library();
  const auto scr = a500::build_aaa_screenmodes();
  const auto mary = a500::build_aaa_mary_audio();
  expect(lib60.size() > 160 && be32(lib60, 0) == 0x000003F3u, "68060.library is valid Amiga HUNK executable");
  expect(scr.size() > 96 && be32(scr, 0) == 0x000003F3u, "AAAScreenModes is valid Amiga HUNK executable");
  expect(mary.size() > 120 && be32(mary, 0) == 0x000003F3u, "AAAMaryAudio is valid Amiga HUNK executable");
  // It may call the CPU a 68060 only after GETMEM64 (4E7C A010) has worked: exec crashes on a 68030 otherwise.
  const std::vector<uint8_t> probe = {0x4E, 0x7C, 0xA0, 0x10}, flags = {0x00, 0x6E, 0x00, 0xFF, 0x01, 0x28};
  const auto probed = std::search(lib60.begin(), lib60.end(), probe.begin(), probe.end());
  expect(probed != lib60.end() && std::search(lib60.begin(), probed, flags.begin(), flags.end()) == probed &&
             std::search(probed, lib60.end(), flags.begin(), flags.end()) != lib60.end(),
         "68060.library looks for a 68060-64 before it says so");

  // Check RT_MATCHWORD ($4AFC) inside 68060.library code hunk (offset 32 header + 4 bytes moveq/rts = 36)
  expect(lib60[36] == 0x4Au && lib60[37] == 0xFCu, "68060.library contains Exec Resident RomTag ($4AFC)");
  expect(a500::write_aaa_os_patches("build/aaa_patches"), "OS patch files written");

  // 7. Verify gzip (.adz/.hdz) detection
  std::vector<uint8_t> gz = {0x1F, 0x8B, 0x08, 0x00, 0, 0, 0, 0, 0, 0x03, 0x03, 0x00,
                             0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  expect(a500::is_gzip(gz), "gzip (.adz/.hdz) magic detected");
  test_hdz();

  if (g_fails) {
    std::cerr << g_fails << " failures\n";
    return 1;
  }
  std::cout << "all AAA tests passed\n";
  return 0;
}
