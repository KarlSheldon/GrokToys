#include "a500/hdz_image.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <system_error>

#include "a500/gzip.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>
#endif

namespace a500 {
namespace {
namespace fs = std::filesystem;

constexpr const char* kSuffix = ".unpacked.hdf";

// The size, checksum and length that the .hdz ends with; empty when it is not gzip data.
std::string identity(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::array<char, 8> end{};
  char magic[2]{};
  if (!in.read(magic, 2) || magic[0] != '\x1F' || magic[1] != '\x8B') return {};
  in.seekg(0, std::ios::end);
  const auto size = static_cast<int64_t>(in.tellg());
  if (size >= 18) {
    in.seekg(-8, std::ios::end);
    in.read(end.data(), 8);
  }
  std::string id = std::to_string(size);
  for (const char c : end) id += " " + std::to_string(static_cast<unsigned>(static_cast<uint8_t>(c)));
  return id;
}

std::string read_line(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::string line;
  std::getline(in, line);
  return line;
}

std::string unpack(const std::string& from, const std::string& to) {  // empty, or what went wrong
  std::ifstream in(from, std::ios::binary);
  std::ofstream(to, std::ios::binary | std::ios::trunc).close();
  allow_holes(to);
  std::fstream out(to, std::ios::binary | std::ios::in | std::ios::out);
  if (!in) return "it cannot be read";
  if (!out) return "no file can be written beside it";
  uint64_t size = 0;
  auto error = gunzip_stream(
      [&](uint8_t* p, size_t n) {
        in.read(reinterpret_cast<char*>(p), static_cast<std::streamsize>(n));
        return static_cast<size_t>(in.gcount());
      },
      [&](const uint8_t* p, size_t n) {
        constexpr size_t kPiece = 65536;
        for (size_t i = 0; i < n; i += kPiece) {
          const size_t m = std::min(kPiece, n - i);
          if (std::any_of(p + i, p + i + m, [](uint8_t b) { return b != 0; })) {
            out.seekp(static_cast<std::streamoff>(size));
            out.write(reinterpret_cast<const char*>(p + i), static_cast<std::streamsize>(m));
            if (!out) return false;
          }
          size += m;
        }
        return true;
      });
  out.close();
  if (error == "writing failed" || (error.empty() && !out)) return "the unpacked disk does not fit on this drive";
  if (!error.empty()) return error;
  if (size < 512) return "there is no disk in it";
  std::error_code ec;
  fs::resize_file(to, size, ec);  // zeros at the end were not written
  return ec ? "the unpacked disk does not fit on this drive" : "";
}

bool is_current(const std::string& path, const std::string& id) {
  std::error_code ec;
  const std::string work = path + kSuffix;
  if (!fs::exists(work, ec)) return false;
  const std::string from = read_line(path + ".unpacked.id");
  // Working disks of earlier versions have no id: for those, the newer file counts.
  return !from.empty() ? from == id : fs::last_write_time(work, ec) >= fs::last_write_time(path, ec);
}

}  // namespace

std::string current_hd_image(const std::string& path) {
  const std::string id = path.empty() ? std::string() : identity(path);
  if (id.empty()) return path;
  return is_current(path, id) ? path + kSuffix : std::string();
}

std::string set_aside_hd_image(const std::string& path) {
  std::error_code ec;
  std::string old;
  for (int i = 1; old.empty() || fs::exists(old, ec); ++i) old = path + ".unpacked.old-" + std::to_string(i) + ".hdf";
  fs::rename(path + kSuffix, old, ec);
  return ec ? std::string() : fs::path(old).filename().string();
}

bool is_unpacked_hd_image(const std::string& path) { return path.ends_with(kSuffix); }

HdImage open_hd_image(const std::string& path) {
  HdImage image{path, {}, false};
  const std::string id = path.empty() ? std::string() : identity(path);
  if (id.empty()) return image;
  const std::string work = path + kSuffix, part = work + ".part", id_file = path + ".unpacked.id";
  const std::string name = fs::path(path).filename().string();
  const auto remember = [&] { std::ofstream(id_file, std::ios::binary) << id << "\n"; };
  const auto fail = [&](const std::string& why) {
    std::error_code ec;
    fs::remove(part, ec);
    return HdImage{path + ".unreadable", name + " could not be opened: " + why + ".", true};
  };

  std::error_code ec;
  const bool have = fs::exists(work, ec);
  if (is_current(path, id)) {
    if (read_line(id_file).empty()) remember();
    image.path = work;
    return image;
  }

  if (const auto error = unpack(path, part); !error.empty()) return fail(error);
  image.message = name + " unpacked to " + fs::path(work).filename().string();
  if (have) {
    const std::string old = set_aside_hd_image(path);
    if (old.empty()) return fail("the working disk of the previous " + name + " is in use");
    image.message += "; the disk of the previous one is now " + old;
  }
  fs::rename(part, work, ec);
  if (ec) return fail("no file can be written beside it");
  remember();
  image.path = work;
  return image;
}

bool allow_holes([[maybe_unused]] const std::string& path) {
#ifdef _WIN32
  const HANDLE h = CreateFileW(fs::path(path).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                               OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD n = 0;
  const bool ok = DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &n, nullptr) != 0;
  CloseHandle(h);
  return ok;
#else
  return true;
#endif
}

uint64_t rdb_disk_bytes(std::istream& in) {
  for (int lba = 0; lba < 16; ++lba) {
    uint8_t b[256];
    in.clear();
    in.seekg(lba * 512);
    if (!in.read(reinterpret_cast<char*>(b), sizeof b)) break;
    const auto word = [&](int i) {
      return (uint32_t{b[i * 4]} << 24) | (uint32_t{b[i * 4 + 1]} << 16) | (uint32_t{b[i * 4 + 2]} << 8) | b[i * 4 + 3];
    };
    if (word(0) != 0x5244534Bu || word(1) != 64) continue;  // RDSK, and its length in longs
    uint32_t sum = 0;
    for (int i = 0; i < 64; ++i) sum += word(i);
    if (sum != 0 || word(4) != 512) continue;
    const uint64_t cylinders = word(16), sectors = word(17), heads = word(18);
    if (sectors == 0 || heads == 0 || sectors > 65535 || heads > 65535) continue;
    constexpr uint64_t kMaxSectors = uint64_t{1} << 32;  // what the SCSI commands can reach: 2 TB
    return std::min(cylinders, kMaxSectors / (sectors * heads)) * sectors * heads * 512;
  }
  in.clear();
  return 0;
}

}  // namespace a500
