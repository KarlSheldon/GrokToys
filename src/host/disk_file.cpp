#include "a500/disk_file.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <system_error>

#include "a500/hdz_image.hpp"
#include "a500/machine.hpp"

namespace a500 {
namespace fs = std::filesystem;

std::unique_ptr<DiskFile> DiskFile::open(const std::string& path, bool read_only) {
  if (path.empty()) return nullptr;
  auto disk = std::make_unique<DiskFile>();
  const auto reading = std::ios::binary | std::ios::in;
  disk->read_only_ = read_only;
  if (!read_only) disk->file_.open(path, reading | std::ios::out);
  if (!disk->file_.is_open()) {
    disk->read_only_ = true;
    disk->file_.clear();
    disk->file_.open(path, reading);
  }
  if (!disk->file_.is_open()) return nullptr;
  disk->file_.seekg(0, std::ios::end);
  const auto end = static_cast<int64_t>(disk->file_.tellg());
  if (end <= 0) return nullptr;
  const auto bytes = static_cast<uint64_t>(end);
  disk->size_ = std::max(bytes, rdb_disk_bytes(disk->file_));
  if (disk->size_ > bytes && !disk->read_only_) allow_holes(path);
  return disk;
}

void DiskFile::read_sector(uint64_t sector, uint8_t* to) {
  std::memset(to, 0, 512);
  if (sector >= size_ / 512 + (size_ % 512 != 0)) return;
  const uint64_t number = sector * 512 / kLineBytes;
  Line& line = lines_[number % kLines];
  if (line.number != number) {
    line.number = UINT64_MAX;
    line.data.assign(kLineBytes, 0);
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(number * kLineBytes));
    file_.read(reinterpret_cast<char*>(line.data.data()), kLineBytes);  // less at the end of the file
    line.number = number;
  }
  std::memcpy(to, line.data.data() + sector * 512 % kLineBytes, 512);
}

bool DiskFile::write_sector(uint64_t sector, const uint8_t* from) {
  if (read_only_ || sector >= size_ / 512) return false;
  file_.clear();
  file_.seekp(static_cast<std::streamoff>(sector * 512));
  file_.write(reinterpret_cast<const char*>(from), 512);
  file_.flush();
  const uint64_t number = sector * 512 / kLineBytes;
  Line& line = lines_[number % kLines];
  if (line.number == number) {
    if (file_) std::memcpy(line.data.data() + sector * 512 % kLineBytes, from, 512);
    else line.number = UINT64_MAX;  // the file decides what is there now
  }
  return file_.good();
}

bool same_disk(const std::string& a, const std::string& b) {
  if (a.empty() || b.empty()) return false;
  const auto source = [](const std::string& path) {
    constexpr size_t kSuffix = sizeof(".unpacked.hdf") - 1;
    return is_unpacked_hd_image(path) ? path.substr(0, path.size() - kSuffix) : path;
  };
  const std::string x = source(a), y = source(b);
  if (x == y) return true;
  std::error_code ec;
  if (fs::equivalent(x, y, ec) && !ec) return true;
  return fs::equivalent(a, b, ec) && !ec;
}

void settle_hard_disks(Config& cfg) {
  if (same_disk(cfg.scsi_hd1, cfg.scsi_hd0)) cfg.scsi_hd1.clear();
  if (same_disk(cfg.hdf, cfg.scsi_hd0) || same_disk(cfg.hdf, cfg.scsi_hd1)) cfg.hdf.clear();
  if (same_disk(cfg.hd1, cfg.scsi_hd0) || same_disk(cfg.hd1, cfg.scsi_hd1) || same_disk(cfg.hd1, cfg.hdf)) cfg.hd1.clear();
}

}  // namespace a500
