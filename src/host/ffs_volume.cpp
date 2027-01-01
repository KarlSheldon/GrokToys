#include "a500/ffs_volume.hpp"

#include "a500/hdz_image.hpp"

#include <algorithm>

namespace a500 {
namespace {

constexpr int kHashSize = 72;
constexpr uint32_t kBitsPerBitmapBlock = 127 * 32;
constexpr uint32_t kTypeHeader = 2, kTypeList = 16;
constexpr uint32_t kSecRoot = 1, kSecDir = 2, kSecFile = 0xFFFFFFFDu;
constexpr int kOffName = 432, kOffComment = 328;

template <class B>
uint32_t get(const B& b, int word) {
  const size_t o = static_cast<size_t>(word) * 4;
  return (uint32_t{b[o]} << 24) | (uint32_t{b[o + 1]} << 16) | (uint32_t{b[o + 2]} << 8) | b[o + 3];
}

template <class B>
void put(B& b, int word, uint32_t v) {
  const size_t o = static_cast<size_t>(word) * 4;
  for (int i = 0; i < 4; ++i) b[o + static_cast<size_t>(i)] = static_cast<uint8_t>(v >> (24 - i * 8));
}

template <class B>
uint32_t sum(const B& b) {
  uint32_t s = 0;
  for (int i = 0; i < 128; ++i) s += get(b, i);
  return s;
}

template <class B>
std::string get_string(const B& b, int off, int max) {
  const int n = std::min<int>(b[static_cast<size_t>(off)], max);
  return {reinterpret_cast<const char*>(b.data()) + off + 1, static_cast<size_t>(n)};
}

template <class B>
void put_string(B& b, int off, const std::string& s, size_t max) {
  const size_t n = std::min(s.size(), max);
  b[static_cast<size_t>(off)] = static_cast<uint8_t>(n);
  std::copy_n(s.begin(), n, b.begin() + off + 1);
}

std::vector<std::string> split(const std::string& path) {
  std::vector<std::string> parts;
  std::string part;
  for (char c : path + "/") {
    if (c != '/') {
      part += c;
    } else if (!part.empty()) {
      parts.push_back(part);
      part.clear();
    }
  }
  return parts;
}

std::array<uint8_t, 512> read_sector(std::istream& in, uint64_t lba) {
  std::array<uint8_t, 512> b{};
  in.clear();
  in.seekg(static_cast<std::streamoff>(lba * 512));
  in.read(reinterpret_cast<char*>(b.data()), 512);  // past the end of a short image is zeros
  return b;
}

// Blocks holding the PART entries, in order.
std::vector<uint32_t> partition_blocks(std::istream& in) {
  std::vector<uint32_t> out;
  for (uint32_t lba = 0; lba < 16; ++lba) {
    const auto rdb = read_sector(in, lba);
    if (get(rdb, 0) != 0x5244534Bu) continue;  // RDSK
    uint32_t next = get(rdb, 7);
    while (next != 0xFFFFFFFFu && next != 0 && out.size() < 32) {
      const auto part = read_sector(in, next);
      if (get(part, 0) != 0x50415254u) break;  // PART
      out.push_back(next);
      next = get(part, 4);
    }
    break;
  }
  return out;
}

}  // namespace

std::vector<std::string> format_blank_partitions(const std::string& path, std::array<uint32_t, 3> date,
                                                 size_t first) {
  std::vector<std::string> done;
  std::ifstream in(path, std::ios::binary);
  const auto parts = in ? partition_blocks(in) : std::vector<uint32_t>{};
  for (size_t p = first; p < parts.size(); ++p) {
    const auto part = read_sector(in, parts[p]);
    const auto env = [&part](int i) { return get(part, 32 + i); };
    const uint32_t type = env(16), sectors = env(4), reserved = env(6);
    if (type != 0x444F5301u && type != 0x444F5303u) continue;
    if (env(1) != 128 || sectors == 0 || sectors > 64 || (sectors & (sectors - 1)) != 0) continue;
    const uint64_t cylinder = uint64_t{env(3)} * env(5);
    if (env(10) < env(9) || cylinder == 0 || reserved == 0) continue;
    const uint64_t blocks = (uint64_t{env(10)} - env(9) + 1) * cylinder / sectors;
    if (blocks < 64 || blocks > 0x7FFFFFFFu || reserved >= blocks) continue;
    const uint64_t start = env(9) * cylinder;
    const size_t size = sectors * 512;
    const int longs = static_cast<int>(size / 4);

    const auto blank = [&](uint64_t block) {
      std::vector<char> b(size);
      in.clear();
      in.seekg(static_cast<std::streamoff>(start * 512 + block * size));
      in.read(b.data(), static_cast<std::streamsize>(size));  // past the end of the file is zeros
      return std::all_of(b.begin(), b.end(), [](char c) { return c == 0; });
    };
    const uint32_t root = static_cast<uint32_t>((blocks - 1 + reserved) / 2);
    if (!blank(0)) continue;
    const bool has_root = !blank(root);  // then only the boot block is missing, see below

    if (!allow_holes(path)) break;  // without holes the file would really take up half the partition
    std::fstream out(path, std::ios::binary | std::ios::in | std::ios::out);
    const auto write = [&](uint64_t block, const std::vector<uint8_t>& b) {
      out.seekp(static_cast<std::streamoff>(start * 512 + block * size));
      out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    };
    const std::string name = get_string(part, 36, 30);
    if (!has_root) {
      // The bitmap follows the root: one bit for each block after the reserved ones, set when free.
      const uint64_t bits = static_cast<uint64_t>(longs - 1) * 32;
      const uint64_t maps = (blocks - reserved + bits - 1) / bits;
      const uint64_t first_map = uint64_t{root} + 1;
      const uint64_t lists = maps > 25 ? (maps - 25 + static_cast<uint64_t>(longs) - 2) / static_cast<uint64_t>(longs - 1) : 0;
      const uint64_t first_list = first_map + maps, used_end = first_list + lists;
      for (uint64_t m = 0; m < maps; ++m) {
        std::vector<uint8_t> b(size);
        for (int w = 1; w < longs; ++w) {
          uint32_t v = 0;
          const uint64_t at = reserved + m * bits + static_cast<uint64_t>(w - 1) * 32;
          for (uint64_t i = 0; i < 32; ++i) {
            if (at + i < blocks && (at + i < root || at + i >= used_end)) v |= 1u << i;
          }
          put(b, w, v);
        }
        uint32_t total = 0;
        for (int w = 1; w < longs; ++w) total += get(b, w);
        put(b, 0, 0u - total);
        write(first_map + m, b);
      }
      for (uint64_t l = 0; l < lists; ++l) {
        std::vector<uint8_t> b(size);
        for (int w = 0; w < longs - 1; ++w) {
          const uint64_t m = 25 + l * static_cast<uint64_t>(longs - 1) + static_cast<uint64_t>(w);
          if (m < maps) put(b, w, static_cast<uint32_t>(first_map + m));
        }
        if (l + 1 < lists) put(b, longs - 1, static_cast<uint32_t>(first_list + l + 1));
        write(first_list + l, b);
      }
      std::vector<uint8_t> b(size);
      put(b, 0, kTypeHeader);
      put(b, 3, static_cast<uint32_t>(longs - 56));  // the size of the hash table
      put(b, longs - 50, 0xFFFFFFFFu);               // the bitmap is valid
      for (int m = 0; m < 25 && static_cast<uint64_t>(m) < maps; ++m) put(b, longs - 49 + m, static_cast<uint32_t>(first_map) + static_cast<uint32_t>(m));
      if (lists != 0) put(b, longs - 24, static_cast<uint32_t>(first_list));
      put_string(b, static_cast<int>(size) - 80, name, 30);
      for (int i = 0; i < 3; ++i) {
        for (int at : {23, 10, 7}) put(b, longs - at + i, date[static_cast<size_t>(i)]);
      }
      put(b, longs - 1, kSecRoot);
      uint32_t total = 0;
      for (int w = 0; w < longs; ++w) total += get(b, w);
      put(b, 5, 0u - total);
      out.flush();
      write(root, b);
    }
    // Last, so that a partition is either blank or complete, whatever happens in between.
    std::vector<uint8_t> boot(size);
    put(boot, 0, type);
    out.flush();
    write(0, boot);
    out.flush();
    if (!out) break;
    done.push_back(name);
  }
  return done;
}

int FfsVolume::partition_count(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return in ? static_cast<int>(partition_blocks(in).size()) : 0;
}

FfsVolume::FfsVolume(const std::string& path, int partition) : path_(path), in_(path, std::ios::binary) {
  if (!in_) throw FfsError("cannot open the image");
  const auto parts = partition_blocks(in_);
  if (partition < 0 || partition >= static_cast<int>(parts.size())) throw FfsError("no such partition");
  const auto part = read_sector(in_, parts[static_cast<size_t>(partition)]);
  const auto env = [&part](int i) { return get(part, 32 + i); };
  const uint32_t dostype = env(16);
  if (dostype != 0x444F5301u && dostype != 0x444F5303u) throw FfsError("not an FFS partition (DOS\\1 or DOS\\3)");
  if (env(1) != 128 || env(4) != 1) throw FfsError("unsupported block size");
  intl_ = (dostype & 2) != 0;
  const uint64_t cylinder = uint64_t{env(3)} * env(5);
  if (env(10) < env(9) || cylinder == 0) throw FfsError("bad partition geometry");
  const uint64_t count = (uint64_t{env(10)} - env(9) + 1) * cylinder;
  if (count < 64 || count > 0xFFFFFFF0u) throw FfsError("bad partition geometry");
  start_ = env(9) * cylinder;
  blocks_ = static_cast<uint32_t>(count);
  reserved_ = env(6);
  if (reserved_ == 0 || reserved_ >= blocks_) throw FfsError("bad partition geometry");
  root_ = static_cast<uint32_t>((uint64_t{blocks_} - 1 + reserved_) / 2);
  const Block root = load_header(root_);
  if (get(root, 127) != kSecRoot) throw FfsError("no root block");
  cursor_ = reserved_;
}

FfsVolume::Block FfsVolume::load(uint32_t block) {
  if (block < reserved_ || block >= blocks_) throw FfsError("block pointer outside the partition");
  const auto it = staged_.find(block);
  return it != staged_.end() ? it->second : read_sector(in_, start_ + block);
}

FfsVolume::Block FfsVolume::load_header(uint32_t block) {
  const Block b = load(block);
  const uint32_t type = get(b, 0);
  if ((type != kTypeHeader && type != kTypeList) || sum(b) != 0) throw FfsError("damaged directory or file header");
  return b;
}

void FfsVolume::store_header(uint32_t block, Block b) {
  put(b, 5, 0);
  put(b, 5, 0u - sum(b));
  staged_[block] = b;
}

uint8_t FfsVolume::upper(uint8_t c) const {
  if (c >= 'a' && c <= 'z') return static_cast<uint8_t>(c - 32);
  if (intl_ && c >= 224 && c <= 254 && c != 247) return static_cast<uint8_t>(c - 32);
  return c;
}

bool FfsVolume::same_name(const std::string& a, const std::string& b) const {
  return std::equal(a.begin(), a.end(), b.begin(), b.end(), [this](char x, char y) {
    return upper(static_cast<uint8_t>(x)) == upper(static_cast<uint8_t>(y));
  });
}

uint32_t FfsVolume::bucket(const std::string& name) const {
  uint32_t h = static_cast<uint32_t>(name.size());
  for (char c : name) h = (h * 13 + upper(static_cast<uint8_t>(c))) & 0x7FF;
  return h % kHashSize;
}

FfsVolume::Entry FfsVolume::entry_from(uint32_t block, const Block& b) const {
  Entry e;
  e.block = block;
  e.is_dir = get(b, 127) == kSecDir || get(b, 127) == kSecRoot;
  e.name = get_string(b, kOffName, 30);
  e.protection = get(b, 80);
  e.size = get(b, 127) == kSecFile ? get(b, 81) : 0;
  e.date = {get(b, 105), get(b, 106), get(b, 107)};
  e.comment = get_string(b, kOffComment, 79);
  return e;
}

FfsVolume::Entry FfsVolume::find_in(uint32_t dir, const std::string& name) {
  uint32_t at = get(load_header(dir), 6 + static_cast<int>(bucket(name)));
  for (int guard = 0; at != 0; ++guard) {
    if (guard > 100000) throw FfsError("directory loop");
    const Block b = load_header(at);
    const Entry e = entry_from(at, b);
    if (same_name(e.name, name)) return e;
    at = get(b, 124);
  }
  return {};
}

FfsVolume::Entry FfsVolume::find(const std::string& path) {
  Entry e = entry_from(root_, load_header(root_));
  for (const auto& part : split(path)) {
    if (!e || !e.is_dir) return {};
    e = find_in(e.block, part);
  }
  return e;
}

std::vector<FfsVolume::Entry> FfsVolume::list(const std::string& dir) {
  std::vector<Entry> out;
  const Entry d = find(dir);
  if (!d || !d.is_dir) return out;
  const Block b = load_header(d.block);
  for (int i = 0; i < kHashSize; ++i) {
    uint32_t at = get(b, 6 + i);
    while (at != 0) {
      if (out.size() > 100000) throw FfsError("directory loop");
      const Block h = load_header(at);
      out.push_back(entry_from(at, h));
      at = get(h, 124);
    }
  }
  return out;
}

std::vector<uint8_t> FfsVolume::read(const Entry& file) {
  std::vector<uint8_t> out;
  if (!file || file.is_dir) throw FfsError("not a file");
  uint32_t at = file.block;
  while (out.size() < file.size) {
    if (at == 0) throw FfsError("file is shorter than its header says");
    const Block h = load_header(at);
    const size_t before = out.size();
    for (int i = 0; i < kHashSize && out.size() < file.size; ++i) {
      const Block d = load(get(h, 77 - i));
      const size_t n = std::min<size_t>(512, file.size - out.size());
      out.insert(out.end(), d.begin(), d.begin() + static_cast<std::ptrdiff_t>(n));
    }
    if (out.size() == before) throw FfsError("empty file extension");
    at = get(h, 126);
  }
  return out;
}

bool FfsVolume::bitmap_valid() { return get(load_header(root_), 78) == 0xFFFFFFFFu; }

void FfsVolume::check() {
  std::set<uint32_t> seen;
  std::vector<uint32_t> todo{root_};
  while (!todo.empty()) {
    const uint32_t at = todo.back();
    todo.pop_back();
    if (!seen.insert(at).second) throw FfsError("block " + std::to_string(at) + " is used twice");
    Block b;
    try {
      b = load_header(at);
    } catch (const FfsError&) {
      throw FfsError("block " + std::to_string(at) + " is not the directory or file it should be");
    }
    const uint32_t kind = get(b, 127);
    if (at != root_ && get(b, 124) != 0) todo.push_back(get(b, 124));
    if (kind == kSecRoot || kind == kSecDir) {
      for (int i = 0; i < kHashSize; ++i) {
        if (get(b, 6 + i) != 0) todo.push_back(get(b, 6 + i));
      }
    } else if (kind == kSecFile && get(b, 126) != 0) {
      todo.push_back(get(b, 126));  // more of its block list
    }
  }
}

std::string boot_volume_damage(const std::string& path) {
  if (FfsVolume::partition_count(path) == 0) return {};
  try {
    FfsVolume volume(path, 0);
    if (!volume.bitmap_valid()) volume.check();
  } catch (const FfsError& e) {
    const std::string why = e.what();
    return why.starts_with("block ") || why == "no root block" || why == "damaged directory or file header" ? why : std::string();
  }
  return {};
}

void FfsVolume::load_bitmap() {
  if (bitmap_loaded_) return;
  if (!bitmap_valid()) throw FfsError("the volume has not been validated yet");
  const Block root = load_header(root_);
  const size_t need = (blocks_ - reserved_ + kBitsPerBitmapBlock - 1) / kBitsPerBitmapBlock;
  for (int i = 0; i < 25 && bitmap_keys_.size() < need; ++i) bitmap_keys_.push_back(get(root, 79 + i));
  uint32_t ext = get(root, 104);
  while (bitmap_keys_.size() < need) {
    if (ext == 0) throw FfsError("incomplete bitmap");
    const Block e = load(ext);
    for (int i = 0; i < 127 && bitmap_keys_.size() < need; ++i) bitmap_keys_.push_back(get(e, i));
    ext = get(e, 127);
  }
  bitmap_loaded_ = true;
}

uint32_t FfsVolume::allocate() {
  load_bitmap();
  // commit() frees blocks only at its end, so the search only has to go forward.
  while (cursor_ < blocks_) {
    const uint32_t bit = cursor_ - reserved_;
    const uint32_t key = bitmap_keys_[bit / kBitsPerBitmapBlock];
    Block page = load(key);
    if (sum(page) != 0) throw FfsError("damaged bitmap");
    const uint32_t page_end = std::min(blocks_, cursor_ + (kBitsPerBitmapBlock - bit % kBitsPerBitmapBlock));
    for (; cursor_ < page_end; ++cursor_) {
      const uint32_t rel = (cursor_ - reserved_) % kBitsPerBitmapBlock;
      const int word = 1 + static_cast<int>(rel / 32);
      const uint32_t v = get(page, word);
      const uint32_t mask = 1u << (rel % 32);
      if ((v & mask) == 0) continue;
      put(page, word, v & ~mask);
      put(page, 0, 0);
      put(page, 0, 0u - sum(page));
      staged_[key] = page;
      dirty_bitmap_.insert(key);
      fresh_.insert(cursor_);
      return cursor_++;
    }
  }
  throw FfsError("the volume is full");
}

void FfsVolume::link(uint32_t dir, uint32_t block, Block header, const std::string& name) {
  const int slot = 6 + static_cast<int>(bucket(name));
  Block parent = load_header(dir);
  put(header, 124, get(parent, slot));
  put(header, 125, dir);
  store_header(block, header);
  put(parent, slot, block);
  store_header(dir, parent);
}

void FfsVolume::make_dir(const std::string& path) {
  uint32_t dir = root_;
  for (const auto& part : split(path)) {
    const Entry e = find_in(dir, part);
    if (e) {
      if (!e.is_dir) throw FfsError(part + " is not a drawer");
      dir = e.block;
      continue;
    }
    if (part.size() > 30) throw FfsError("name too long");
    const uint32_t block = allocate();
    Block b{};
    put(b, 0, kTypeHeader);
    put(b, 1, block);
    put_string(b, kOffName, part, 30);
    put(b, 127, kSecDir);
    link(dir, block, b, part);
    dir = block;
  }
}

bool FfsVolume::add_file(const std::string& path, const std::vector<uint8_t>& data, uint32_t protection,
                         std::array<uint32_t, 3> date, const std::string& comment) {
  const auto slash = path.find_last_of('/');
  const std::string dir_path = slash == std::string::npos ? "" : path.substr(0, slash);
  const std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
  if (name.empty() || name.size() > 30) throw FfsError("bad file name");
  make_dir(dir_path);
  const Entry dir = find(dir_path);
  if (find_in(dir.block, name)) return false;

  const uint32_t header = allocate();
  Block file{};
  store_data(file, header, data, date);
  put(file, 80, protection);
  put_string(file, kOffComment, comment, 79);
  put_string(file, kOffName, name, 30);
  link(dir.block, header, file, name);
  return true;
}

void FfsVolume::replace_file(const Entry& file, const std::vector<uint8_t>& data, std::array<uint32_t, 3> date) {
  if (!file || file.is_dir) throw FfsError("not a file");
  std::vector<uint32_t> old;
  Block header = load_header(file.block);
  Block h = header;
  for (uint32_t left = (file.size + 511) / 512;;) {
    for (int i = 0; i < kHashSize && left != 0; ++i, --left) old.push_back(get(h, 77 - i));
    const uint32_t next = get(h, 126);
    if (next == 0) break;
    if (old.size() > blocks_) throw FfsError("damaged file");
    old.push_back(next);
    h = load_header(next);
  }
  store_data(header, file.block, data, date);
  store_header(file.block, header);
  retired_.insert(retired_.end(), old.begin(), old.end());
}

// The data of a file in new blocks, with their list in its header and as many more as it needs.
void FfsVolume::store_data(Block& header, uint32_t block, const std::vector<uint8_t>& data,
                           std::array<uint32_t, 3> date) {
  std::vector<uint32_t> blocks((data.size() + 511) / 512);
  for (size_t i = 0; i < blocks.size(); ++i) {
    blocks[i] = allocate();
    Block b{};
    std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(i * 512), std::min<size_t>(512, data.size() - i * 512),
                b.begin());
    staged_[blocks[i]] = b;
  }
  uint32_t at = block;
  Block extension{};
  for (size_t done = 0;;) {
    Block& h = at == block ? header : extension;
    const size_t n = std::min<size_t>(kHashSize, blocks.size() - done);
    put(h, 0, at == block ? kTypeHeader : kTypeList);
    put(h, 1, at);
    put(h, 2, static_cast<uint32_t>(n));
    for (size_t i = 0; i < kHashSize; ++i) put(h, 77 - static_cast<int>(i), i < n ? blocks[done + i] : 0);
    put(h, 127, kSecFile);
    done += n;
    const uint32_t next = done < blocks.size() ? allocate() : 0;
    put(h, 126, next);
    if (at != block) {
      put(h, 125, block);
      store_header(at, h);
    }
    if (next == 0) break;
    at = next;
    extension = Block{};
  }
  put(header, 4, blocks.empty() ? 0 : blocks[0]);
  put(header, 81, static_cast<uint32_t>(data.size()));
  for (int i = 0; i < 3; ++i) put(header, 105 + i, date[static_cast<size_t>(i)]);
}

void FfsVolume::release(uint32_t block) {
  load_bitmap();
  if (block < reserved_ || block >= blocks_) throw FfsError("damaged file");
  const uint32_t bit = block - reserved_;
  const uint32_t key = bitmap_keys_[bit / kBitsPerBitmapBlock];
  Block page = load(key);
  if (sum(page) != 0) throw FfsError("damaged bitmap");
  const int word = 1 + static_cast<int>(bit % kBitsPerBitmapBlock / 32);
  put(page, word, get(page, word) | 1u << (bit % 32));
  put(page, 0, 0);
  put(page, 0, 0u - sum(page));
  staged_[key] = page;
  dirty_bitmap_.insert(key);
}

void FfsVolume::commit() {
  write_staged();
  for (const uint32_t block : retired_) release(block);
  retired_.clear();
  write_staged();
}

void FfsVolume::write_staged() {
  if (staged_.empty()) return;
  std::fstream out(path_, std::ios::binary | std::ios::in | std::ios::out);
  if (!out) throw FfsError("the image is write protected");
  const auto pass = [&](auto&& wanted) {
    for (const auto& [block, data] : staged_) {
      if (!wanted(block)) continue;
      out.seekp(static_cast<std::streamoff>((start_ + block) * 512));
      out.write(reinterpret_cast<const char*>(data.data()), 512);
    }
    out.flush();
    if (!out) throw FfsError("writing to the image failed");
  };
  const auto is_fresh = [&](uint32_t b) { return fresh_.count(b) != 0; };
  const auto is_bitmap = [&](uint32_t b) { return dirty_bitmap_.count(b) != 0; };
  pass(is_fresh);
  pass(is_bitmap);
  pass([&](uint32_t b) { return !is_fresh(b) && !is_bitmap(b); });
  staged_.clear();
  fresh_.clear();
  dirty_bitmap_.clear();
}

}  // namespace a500
