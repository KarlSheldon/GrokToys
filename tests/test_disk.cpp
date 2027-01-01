// Files the emulator puts on Amiga disks, read back the way AmigaDOS reads them: by name through the
// directory hash, then along the chain of extension blocks that every file over 72 blocks has.
#include "a500/disk_image.hpp"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

int g_failed = 0;

void expect(bool cond, const std::string& msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL %s\n", msg.c_str());
    ++g_failed;
  }
}

// Long-word positions in a 512-byte header block.
constexpr int kTable = 6, kHashChain = 124, kParent = 125, kExtension = 126, kSecType = 127;
constexpr uint32_t kFile = 0xFFFFFFFDu;

class Volume {
 public:
  Volume(const Bytes& img, size_t start, uint32_t blocks, bool ffs)
      : img_(img), start_(start), blocks_(blocks), ffs_(ffs) {}

  // The partition of a hard disk image with a Rigid Disk Block.
  static Volume partition(const Bytes& img) {
    const Volume disk(img, 0, static_cast<uint32_t>(img.size() / 512), true);
    const uint32_t part = disk.at(0, 7);
    const auto env = [&](int i) { return disk.at(part, 32 + i); };
    const uint32_t per_cylinder = env(3) * env(5);
    return Volume(img, static_cast<size_t>(env(9)) * per_cylinder, (env(10) - env(9) + 1) * per_cylinder,
                  (env(16) & 1u) != 0);
  }

  uint32_t at(uint32_t block, int index) const {
    const size_t p = (start_ + block) * 512 + static_cast<size_t>(index) * 4;
    if (p + 4 > img_.size()) return 0;
    return static_cast<uint32_t>(img_[p]) << 24 | img_[p + 1] << 16 | img_[p + 2] << 8 | img_[p + 3];
  }

  // Header block of a file in the root directory, or 0.
  uint32_t find(const std::string& name) const {
    uint32_t h = static_cast<uint32_t>(name.size());
    for (const char c : name) h = (h * 13 + static_cast<uint32_t>(std::toupper(c))) & 0x7FF;
    const uint32_t root = (blocks_ - 1 + 2) / 2;
    uint32_t b = at(root, kTable + static_cast<int>(h % 72));
    for (int guard = 0; b != 0 && guard < 1000; ++guard, b = at(b, kHashChain)) {
      const uint8_t* n = &img_[(start_ + b) * 512 + 432];
      if (n[0] == name.size() && std::equal(name.begin(), name.end(), n + 1)) return b;
    }
    return 0;
  }

  bool read(const std::string& name, Bytes& out) const {
    out.clear();
    const uint32_t header = find(name);
    if (header == 0 || at(header, kSecType) != kFile || !checksum_ok(header)) return false;
    for (uint32_t b = header; b != 0; b = at(b, kExtension)) {
      if (b >= blocks_ || !checksum_ok(b) || (b != header && at(b, kParent) != header)) return false;
      for (uint32_t i = 0; i < at(b, 2); ++i) {
        const uint32_t data = at(b, kTable + 71 - static_cast<int>(i));
        const size_t from = (start_ + data) * 512 + (ffs_ ? 0 : 24);
        const size_t n = ffs_ ? 512 : at(data, 3);
        if (data == 0 || data >= blocks_ || from + n > img_.size()) return false;
        out.insert(out.end(), img_.begin() + static_cast<std::ptrdiff_t>(from),
                   img_.begin() + static_cast<std::ptrdiff_t>(from + n));
      }
    }
    const size_t size = at(header, 81);
    if (out.size() < size) return false;
    out.resize(size);
    return true;
  }

 private:
  bool checksum_ok(uint32_t block) const {
    uint32_t sum = 0;
    for (int i = 0; i < 128; ++i) sum += at(block, i);
    return sum == 0;
  }

  const Bytes& img_;
  size_t start_;
  uint32_t blocks_;
  bool ffs_;
};

Bytes pattern(size_t n) {
  Bytes d(n);
  uint32_t x = static_cast<uint32_t>(n) | 1u;
  for (uint8_t& b : d) {
    x = x * 1103515245u + 12345u;
    b = static_cast<uint8_t>(x >> 16);
  }
  return d;
}

Bytes load(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return Bytes(std::istreambuf_iterator<char>(f), {});
}

void save(const fs::path& p, const Bytes& d) {
  std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
}

// Just under, at and over what fits in the file header, and files with several extension blocks.
const size_t kSizes[] = {0, 1, 488 * 72, 488 * 72 + 1, 512 * 72, 512 * 72 + 1, 100000, 200001};

void check(const Volume& v, const std::string& name, const Bytes& want, const std::string& where) {
  Bytes got;
  expect(v.read(name, got) && got == want, where + ": " + name + " reads back whole");
}

}  // namespace

int main() {
  const fs::path dir = fs::temp_directory_path() / "aiaaa_disk_tests";
  std::error_code ec;
  fs::create_directories(dir / "share", ec);
  const std::string hdf = (dir / "disk.hdf").string();

  std::vector<a500::LhaEntry> entries;
  for (const size_t n : kSizes) {
    a500::LhaEntry e;
    e.path = "f" + std::to_string(n);
    e.data = pattern(n);
    save(dir / "share" / e.path, e.data);
    entries.push_back(std::move(e));
  }

  Bytes adf;
  expect(a500::build_amiga_ofs_adf_bytes("Test", entries, adf) && adf.size() == 901120, "a floppy image is built");
  for (const auto& e : entries) check(Volume(adf, 0, 1760, false), e.path, e.data, "floppy");

  for (const bool ffs : {false, true}) {
    const std::string where = ffs ? "FFS hard disk" : "OFS hard disk";
    expect(a500::create_hdf(hdf, 20, true, ffs, "Test"), where + " is created");
    // The second round replaces every file, which frees and reuses its blocks.
    for (int round = 0; round < 2; ++round) {
      for (const auto& e : entries) {
        expect(a500::copy_file_to_ffs_hdf(hdf, (dir / "share" / e.path).string(), e.path), where + ": copies " + e.path);
      }
      const Bytes img = load(hdf);
      for (const auto& e : entries) check(Volume::partition(img), e.path, e.data, where);
    }
  }

  expect(a500::create_hdf_from_host_folder((dir / "share").string(), hdf), "a shared folder becomes a hard disk");
  const Bytes shared = load(hdf);
  for (const auto& e : entries) check(Volume::partition(shared), e.path, e.data, "shared folder");

  fs::remove_all(dir, ec);
  if (g_failed) {
    std::fprintf(stderr, "%d disk checks failed\n", g_failed);
    return 1;
  }
  std::puts("disk tests passed");
  return 0;
}
