#pragma once

#include <array>
#include <cstdint>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace a500 {

// One FFS partition (DOS\1 or DOS\3, 512-byte blocks) inside a hard disk image
// with a Rigid Disk Block. Changes stay in memory until commit(), and every
// member throws FfsError on damaged or unsupported data, so a failure part of
// the way through leaves the image untouched.
struct FfsError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// Quick-format the FFS partitions after the first one that have never been used: their boot
// block and root block are zeros. A compressed disk can then leave out everything after its
// first partition. Any block size up to 32 KB. The volume gets the partition's name.
// Returns the names of what was formatted. Another first partition is for making new disks.
std::vector<std::string> format_blank_partitions(const std::string& path, std::array<uint32_t, 3> date,
                                                 size_t first = 1);

// Why AmigaOS cannot start from the first partition of this disk image, or nothing. Only a
// volume that AmigaOS would have to validate is looked through, and only FFS volumes.
std::string boot_volume_damage(const std::string& path);

class FfsVolume {
 public:
  struct Entry {
    uint32_t block = 0;  // 0 when the path does not exist
    bool is_dir = false;
    std::string name;
    uint32_t protection = 0;
    uint32_t size = 0;
    std::array<uint32_t, 3> date{};  // days since 1978, minutes, ticks
    std::string comment;
    explicit operator bool() const { return block != 0; }
  };

  // Number of partitions listed in the Rigid Disk Block; 0 without one.
  static int partition_count(const std::string& path);

  FfsVolume(const std::string& path, int partition);

  Entry find(const std::string& path);
  std::vector<Entry> list(const std::string& dir);
  std::vector<uint8_t> read(const Entry& file);

  // These add entries and never replace one: an existing directory is reused,
  // and add_file returns false when the name is taken.
  void make_dir(const std::string& path);
  bool add_file(const std::string& path, const std::vector<uint8_t>& data, uint32_t protection,
                std::array<uint32_t, 3> date, const std::string& comment = {});
  // New contents for an existing file, which keeps its name, comment and protection.
  // The old blocks become free only after commit() has written everything else.
  void replace_file(const Entry& file, const std::vector<uint8_t>& data, std::array<uint32_t, 3> date);

  bool bitmap_valid();
  // Go through all directories and file headers, as AmigaOS does to validate the volume.
  void check();
  // Write new blocks first, then the bitmap, then the directories that refer to
  // them: an interruption can only leave unused blocks behind.
  void commit();

 private:
  using Block = std::array<uint8_t, 512>;

  std::string path_;
  std::ifstream in_;
  uint64_t start_ = 0;   // first block of the partition in the image
  uint32_t blocks_ = 0;
  uint32_t reserved_ = 2;
  uint32_t root_ = 0;
  bool intl_ = false;
  bool bitmap_loaded_ = false;
  std::vector<uint32_t> bitmap_keys_;
  uint32_t cursor_ = 0;
  std::map<uint32_t, Block> staged_;
  std::set<uint32_t> fresh_;
  std::set<uint32_t> dirty_bitmap_;
  std::vector<uint32_t> retired_;

  Block load(uint32_t block);
  Block load_header(uint32_t block);
  void store_header(uint32_t block, Block b);
  Entry entry_from(uint32_t block, const Block& b) const;
  Entry find_in(uint32_t dir, const std::string& name);
  uint8_t upper(uint8_t c) const;
  bool same_name(const std::string& a, const std::string& b) const;
  uint32_t bucket(const std::string& name) const;
  void load_bitmap();
  uint32_t allocate();
  void release(uint32_t block);
  void store_data(Block& header, uint32_t block, const std::vector<uint8_t>& data, std::array<uint32_t, 3> date);
  void write_staged();
  void link(uint32_t dir, uint32_t block, Block header, const std::string& name);
};

}  // namespace a500
