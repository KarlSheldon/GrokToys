#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace a500 {

struct Config;

// A hard disk image that stays on the host's disk. Reads go through a small cache of fixed size,
// and writes go to the file at once, so an image of any size opens immediately.
class DiskFile {
 public:
  // Null when the file is empty or cannot be read. An image that cannot be written is read only.
  static std::unique_ptr<DiskFile> open(const std::string& path, bool read_only);

  // The size of the disk. The file may be shorter: the rest reads as zeros, and the file grows.
  uint64_t size() const { return size_; }
  bool read_only() const { return read_only_; }
  void read_sector(uint64_t sector, uint8_t* to);  // 512 bytes; zeros beyond the end
  bool write_sector(uint64_t sector, const uint8_t* from);

 private:
  static constexpr size_t kLineBytes = 65536;
  static constexpr size_t kLines = 64;  // 4 MB in all
  struct Line {
    uint64_t number = UINT64_MAX;
    std::vector<uint8_t> data;
  };
  std::fstream file_;
  uint64_t size_ = 0;
  bool read_only_ = false;
  std::array<Line, kLines> lines_;
};

// Whether two paths name the same disk. An .hdz and the disk unpacked from it are the same.
bool same_disk(const std::string& a, const std::string& b);

// A disk may be attached only once: two drivers that write to the same volume destroy it. The
// place on SCSI is the one that stays.
void settle_hard_disks(Config& cfg);

}  // namespace a500
