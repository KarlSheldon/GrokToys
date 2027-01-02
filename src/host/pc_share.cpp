#include "a500/pc_share.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <system_error>

namespace a500 {
namespace fs = std::filesystem;
namespace {

constexpr uint32_t kTrue = 0xFFFFFFFFu;
enum : uint32_t {
  kNoMemory = 103, kInUse = 202, kExists = 203, kNoDir = 204, kNotFound = 205, kUnknown = 209, kBadName = 210, kBadLock = 211,
  kWrongType = 212, kNotEmpty = 216, kSeek = 219, kFull = 221, kProtected = 223, kNoMore = 232
};

uint8_t lower(uint8_t c) { return (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7) ? c + 32 : c; }
bool same(const std::string& a, const std::string& b) {
  return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return lower(static_cast<uint8_t>(x)) == lower(static_cast<uint8_t>(y)); });
}

// A file name as the Amiga sees it: Latin-1, at most 106 characters. Empty when it is no valid name at all.
std::string amiga_name(const fs::path& p) {
  std::string s;
  try {
    for (const char32_t c : p.filename().u32string()) s += c < 32 || c > 255 || c == ':' || c == '/' || (c >= 127 && c < 160) ? '_' : static_cast<char>(c);
  } catch (const std::exception&) {
    return {};
  }
  if (s.size() > 106) {
    const auto dot = s.rfind('.');
    const std::string end = dot != std::string::npos && s.size() - dot < 12 ? s.substr(dot) : "";
    s = s.substr(0, 106 - end.size()) + end;
  }
  return s;
}

// May a file with this name be made in Windows? Also keeps every step within the folder.
bool good_name(const std::string& s) {
  if (s.empty() || s.back() == '.' || s.back() == ' ') return false;
  for (const char c : s)
    if (static_cast<uint8_t>(c) < 32 || std::strchr("<>:\"/\\|?*", c)) return false;
  std::string stem = s.substr(0, s.find('.'));
  while (!stem.empty() && stem.back() == ' ') stem.pop_back();
  for (const char* device : {"con", "prn", "aux", "nul", "conin$", "conout$"})
    if (same(stem, device)) return false;
  if (stem.size() == 4 && (same(stem.substr(0, 3), "com") || same(stem.substr(0, 3), "lpt"))) {
    const auto c = static_cast<uint8_t>(stem[3]);
    if ((c >= '0' && c <= '9') || c == 0xB9 || c == 0xB2 || c == 0xB3) return false;
  }
  return true;
}

fs::path host_name(const std::string& s) {
  std::u32string u;
  for (const char c : s) u += static_cast<uint8_t>(c);
  return fs::path(u);
}

std::vector<fs::path> list(const fs::path& dir) {
  std::vector<fs::path> names;
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
    if (!amiga_name(it->path()).empty()) names.push_back(it->path());
  std::sort(names.begin(), names.end());
  return names;
}

std::FILE* open_file(const fs::path& p, const char* mode) {
#ifdef _WIN32
  return _wfopen(p.c_str(), fs::path(mode).c_str());
#else
  return std::fopen(p.c_str(), mode);
#endif
}
bool seek(std::FILE* f, int64_t at, int from = SEEK_SET) {
#ifdef _WIN32
  return _fseeki64(f, at, from) == 0;
#else
  return fseeko(f, at, from) == 0;
#endif
}
int64_t tell(std::FILE* f) {
#ifdef _WIN32
  return _ftelli64(f);
#else
  return ftello(f);
#endif
}

constexpr int64_t kEpoch = 252460800;  // 1 January 1978 in Unix time

int64_t zone(int64_t t) {  // seconds between local time and UTC
  const std::time_t v = t;
  const std::tm* l = std::localtime(&v);
  if (!l) return 0;
  const std::tm a = *l;
  const std::tm* g = std::gmtime(&v);
  if (!g) return 0;
  int days = a.tm_year != g->tm_year ? a.tm_year - g->tm_year : a.tm_yday - g->tm_yday;
  return ((days * 24 + a.tm_hour - g->tm_hour) * 60 + a.tm_min - g->tm_min) * 60;
}
int64_t unix_time(fs::file_time_type t) {
  return std::chrono::duration_cast<std::chrono::seconds>((std::chrono::system_clock::now() + (t - fs::file_time_type::clock::now())).time_since_epoch()).count();
}

}  // namespace

PcShare::Window::Window(const PcShare& share, uint32_t addr, size_t bytes, bool write)
    : share_(share), addr_(addr), write_(write), p_(share.span_(addr, bytes)) {
  constexpr size_t kMost = 16u << 20;  // no card has more
  if (p_ || !share.copy_ || bytes == 0 || bytes > kMost) return;
  copy_.resize(bytes);
  if (share.copy_(addr, copy_.data(), bytes, false)) p_ = copy_.data();
}
PcShare::Window::~Window() {
  if (p_ && write_ && !copy_.empty()) share_.copy_(addr_, copy_.data(), copy_.size(), true);
}

void PcShare::configure(const std::string& folder, Span span, Copy copy) {
  reset();
  root_.clear();
  span_ = std::move(span);
  copy_ = std::move(copy);
  std::error_code ec;
  if (folder.empty()) return;
#ifdef __cpp_char8_t
  const fs::path p(std::u8string(folder.begin(), folder.end()));
#else
  const fs::path p = fs::u8path(folder);
#endif
  if (!fs::is_directory(p, ec)) return;
  root_ = fs::canonical(p, ec);
  if (ec) root_ = fs::absolute(p, ec);
}

void PcShare::reset() {
  entries_.clear();
  control_ = 0;
}

uint32_t PcShare::long_at(uint32_t addr) const {
  const Window w(*this, addr, 4, false);
  const uint8_t* p = w.get();
  return p ? static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3] : 0;
}
void PcShare::put_long(uint32_t addr, uint32_t v) const {
  const Window w(*this, addr, 4, true);
  if (uint8_t* p = w.get()) p[0] = static_cast<uint8_t>(v >> 24), p[1] = static_cast<uint8_t>(v >> 16), p[2] = static_cast<uint8_t>(v >> 8), p[3] = static_cast<uint8_t>(v);
}
std::string PcShare::name_at(uint32_t bptr) const {
  const Window length(*this, bptr << 2, 1, false);
  if (!length.get() || !*length.get()) return {};
  const Window text(*this, (bptr << 2) + 1, *length.get(), false);
  return text.get() ? std::string(reinterpret_cast<const char*>(text.get()), *length.get()) : std::string();
}

PcShare::Entry* PcShare::of_file(uint32_t id) {
  const auto it = entries_.find(id);
  return it != entries_.end() && it->second.file ? &it->second : nullptr;
}
PcShare::Entry* PcShare::of_lock(uint32_t lock) {
  const auto it = lock ? entries_.find(long_at((lock << 2) + 4)) : entries_.end();
  return it != entries_.end() && !it->second.file ? &it->second : nullptr;
}
const fs::path* PcShare::dir_of(uint32_t lock) const {  // no lock: the root
  if (!lock) return &root_;
  const auto it = entries_.find(long_at((lock << 2) + 4));
  return it != entries_.end() ? &it->second.path : nullptr;
}

uint32_t PcShare::find(uint32_t lock, const std::string& full, fs::path& out, bool to_create) const {
  const fs::path* from = dir_of(lock);
  if (!from) return kBadLock;
  std::string name = full;
  const auto colon = name.rfind(':');
  out = colon == std::string::npos ? *from : root_;
  if (colon != std::string::npos) name.erase(0, colon + 1);
  std::error_code ec;
  while (!name.empty()) {
    const auto slash = name.find('/');
    const std::string part = name.substr(0, slash);
    const bool last = slash == std::string::npos;
    name.erase(0, last ? name.size() : slash + 1);
    if (part.empty()) {  // "/" is the drawer above
      if (out == root_) return kNotFound;
      out = out.parent_path();
      continue;
    }
    if (!fs::is_directory(out, ec)) return fs::exists(out, ec) ? kWrongType : kNoDir;
#ifndef _WIN32  // Windows finds names in any case, but a file should have only one name here
    if (good_name(part) && fs::exists(out / host_name(part), ec)) {
      out /= host_name(part);
      continue;
    }
#endif
    // another case, or a name that had to be changed for the Amiga
    const auto names = list(out);
    const auto it = std::find_if(names.begin(), names.end(), [&](const fs::path& p) { return same(amiga_name(p), part); });
    if (it != names.end()) out = *it;
    else if (!last) return kNoDir;
    else if (!to_create) return kNotFound;
    else if (!good_name(part) || part.size() > 106) return kBadName;
    else out /= host_name(part);
  }
  return 0;
}

bool PcShare::busy(const fs::path& p, bool exclusive) const {
  return std::any_of(entries_.begin(), entries_.end(), [&](const auto& e) { return (exclusive || e.second.exclusive) && e.second.path == p; });
}

PcShare::Result PcShare::lock_new(const fs::path& p, bool exclusive) {
  const uint32_t at = long_at(control_ + 4);
  if (!at) return {0, kNoMemory};
  const uint32_t id = next_id_++;
  Entry& e = entries_[id];
  e.path = p;
  e.exclusive = exclusive;
  put_long(at, 0);
  put_long(at + 4, id);
  put_long(at + 8, exclusive ? 0xFFFFFFFFu : 0xFFFFFFFEu);
  put_long(at + 12, long_at(control_ + 16));
  put_long(at + 16, long_at(control_ + 12));
  put_long(control_ + 4, 0);
  return {at >> 2, 0};
}

PcShare::Result PcShare::open(uint32_t type, uint32_t handle, uint32_t lock, const std::string& name) {
  const bool fresh = type == 1006, old = type == 1005;
  fs::path p;
  if (const uint32_t error = find(lock, name, p, !old)) return {0, error};
  std::error_code ec;
  if (fs::is_directory(p, ec)) return {0, kWrongType};
  if (busy(p, fresh)) return {0, kInUse};
  const bool there = fs::exists(p, ec);
  std::FILE* f = open_file(p, fresh || !there ? "w+b" : "r+b");
  const bool writable = f != nullptr;
  if (!f && !fresh && there) f = open_file(p, "rb");
  if (!f) return {0, old ? kNotFound : kProtected};
  const uint32_t id = next_id_++;
  Entry& e = entries_[id];
  e.path = p;
  e.exclusive = fresh;
  e.file.reset(f);
  e.writable = writable;
  put_long((handle << 2) + 36, id);
  return {kTrue, 0};
}

PcShare::Result PcShare::describe(const fs::path& p, uint32_t fib, uint32_t key) const {
  std::error_code ec;
  const bool dir = fs::is_directory(p, ec);
  if (!dir && !fs::exists(p, ec)) return {0, kNotFound};
  const auto size = dir ? 0 : fs::file_size(p, ec);
  const uint32_t bytes = ec ? 0 : static_cast<uint32_t>(std::min<uintmax_t>(size, 0x7FFFFFFF));
  const auto time = fs::last_write_time(p, ec);
  int64_t t = ec ? 0 : unix_time(time);
  t = std::max<int64_t>(t + zone(t) - kEpoch, 0);
  const auto perms = fs::status(p, ec).permissions();
  const std::string name = p == root_ ? "PC" : amiga_name(p);
  const uint32_t at = fib << 2;
  {
    const Window w(*this, at, 260, true);
    uint8_t* b = w.get();
    if (!b) return {0, kNoMemory};
    std::memset(b, 0, 224);
    b[8] = static_cast<uint8_t>(name.size());
    std::memcpy(b + 9, name.data(), name.size());
  }
  put_long(at, key);
  put_long(at + 4, dir ? (p == root_ ? 1 : 2) : static_cast<uint32_t>(-3));
  put_long(at + 116, !ec && (perms & fs::perms::owner_write) == fs::perms::none ? 5 : 0);  // cannot be written or deleted
  put_long(at + 120, long_at(at + 4));
  put_long(at + 124, bytes);
  put_long(at + 128, (bytes + 511) / 512);
  put_long(at + 132, static_cast<uint32_t>(t / 86400));
  put_long(at + 136, static_cast<uint32_t>(t % 86400 / 60));
  put_long(at + 140, static_cast<uint32_t>(t % 60 * 50));
  return {kTrue, 0};
}

PcShare::Result PcShare::next(Entry& e, uint32_t fib) {
  if (!e.listed) e.names = list(e.path), e.listed = true;
  for (uint32_t key = long_at(fib << 2); key < e.names.size(); ++key) {
    const Result r = describe(e.names[key], fib, key + 1);
    if (r.value || r.error != kNotFound) return r;  // one that has gone meanwhile is left out
  }
  return {0, kNoMore};
}

PcShare::Result PcShare::info(uint32_t bptr) const {
  const uint32_t at = bptr << 2;
  if (!Window(*this, at, 36, false).get()) return {0, kNoMemory};
  std::error_code ec;
  const auto space = fs::space(root_, ec);
  uintmax_t all = ec ? 0 : space.capacity, free = ec ? 0 : space.available;
  uint32_t block = 512;
  while (block < 32768 && all / block > 0x3FFFFF) block *= 2;
  all = std::min<uintmax_t>(all / block, 0x7FFFFFFF);
  free = std::min<uintmax_t>(free / block, all);
  const uint32_t v[9] = {0, 0, 82, static_cast<uint32_t>(all), static_cast<uint32_t>(all - free), block, 0x444F5300, long_at(control_ + 12), !entries_.empty()};
  for (uint32_t i = 0; i < 9; ++i) put_long(at + i * 4, v[i]);
  return {kTrue, 0};
}

PcShare::Result PcShare::act(uint32_t packet) {
  const uint32_t type = long_at(packet + 8);
  const auto arg = [&](uint32_t n) { return long_at(packet + 16 + 4 * n); };
  std::error_code ec;
  fs::path p;
  const auto failed = [&](uint32_t otherwise) -> Result {
    if (ec == std::errc::no_space_on_device) return {0, kFull};
    if (ec == std::errc::directory_not_empty) return {0, kNotEmpty};
    if (ec == std::errc::permission_denied) return {0, kProtected};
    return {0, otherwise};
  };
  switch (type) {
    case 8:  // LOCATE_OBJECT
      if (const uint32_t error = find(arg(1), name_at(arg(2)), p, false)) return {0, error};
      if (busy(p, arg(3) == 0xFFFFFFFFu)) return {0, kInUse};
      return lock_new(p, arg(3) == 0xFFFFFFFFu);
    case 15: {  // FREE_LOCK
      if (!arg(1)) return {kTrue, 0};
      if (!of_lock(arg(1))) return {0, kBadLock};
      entries_.erase(long_at((arg(1) << 2) + 4));
      put_long((arg(1) << 2) + 4, 0);
      put_long(control_ + 8, arg(1) << 2);
      return {kTrue, 0};
    }
    case 19:    // COPY_DIR
    case 1030:  // COPY_DIR_FH
    case 1031:  // PARENT_FH
    case 29: {  // PARENT
      if (type == 19 && !arg(1)) return {0, 0};
      const Entry* e = type >= 1030 ? of_file(arg(1)) : of_lock(arg(1));
      if (arg(1) && !e) return {0, kBadLock};
      if (!e || ((type == 29 || type == 1031) && e->path == root_)) return {0, 0};
      if (type == 19 && e->exclusive) return {0, kInUse};
      return lock_new(type == 29 || type == 1031 ? e->path.parent_path() : e->path, false);
    }
    case 16: {  // DELETE_OBJECT
      if (const uint32_t error = find(arg(1), name_at(arg(2)), p, false)) return {0, error};
      if (p == root_ || busy(p, true)) return {0, kInUse};
      if (fs::is_directory(p, ec) && !fs::is_symlink(p, ec) && !fs::is_empty(p, ec)) return {0, kNotEmpty};
      return fs::remove(p, ec) ? Result{kTrue, 0} : failed(222);
    }
    case 17: {  // RENAME_OBJECT
      fs::path to;
      if (const uint32_t error = find(arg(1), name_at(arg(2)), p, false)) return {0, error};
      if (const uint32_t error = find(arg(3), name_at(arg(4)), to, true)) return {0, error};
      if (p == root_ || busy(p, true)) return {0, kInUse};
      if (fs::exists(to, ec)) {
        if (!fs::equivalent(p, to, ec)) return {0, kExists};
        std::string name = name_at(arg(4));  // only the case of the letters changes
        name.erase(0, name.find_last_of(":/") + 1);
        if (!good_name(name)) return {0, kBadName};
        to = to.parent_path() / host_name(name);
      }
      fs::rename(p, to, ec);
      return ec ? failed(kInUse) : Result{kTrue, 0};
    }
    case 22: {  // CREATE_DIR
      if (const uint32_t error = find(arg(1), name_at(arg(2)), p, true)) return {0, error};
      if (fs::exists(p, ec)) return {0, kExists};
      if (!long_at(control_ + 4)) return {0, kNoMemory};
      return fs::create_directory(p, ec) ? lock_new(p, true) : failed(kProtected);
    }
    case 23:  // EXAMINE_OBJECT
      if (arg(1)) {
        Entry* e = of_lock(arg(1));
        if (!e) return {0, kBadLock};
        e->names.clear();
        e->listed = false;
        return describe(e->path, arg(2), 0);
      }
      return describe(root_, arg(2), 0);
    case 24:  // EXAMINE_NEXT
      if (Entry* e = of_lock(arg(1))) return fs::is_directory(e->path, ec) ? next(*e, arg(2)) : Result{0, kWrongType};
      return {0, kBadLock};
    case 1034:  // EXAMINE_FH
      if (const Entry* e = of_file(arg(1))) {
        std::fflush(e->file.get());
        return describe(e->path, arg(2), 0);
      }
      return {0, kBadLock};
    case 25: return info(arg(1));  // DISK_INFO
    case 26: return info(arg(2));  // INFO
    case 7: return {long_at(control_ + 12), 0};  // CURRENT_VOLUME
    case 40: {  // SAME_LOCK
      const fs::path *a = dir_of(arg(1)), *b = dir_of(arg(2));
      return {a && b && *a == *b ? kTrue : 0, 0};
    }
    case 21:    // SET_PROTECT
    case 28:    // SET_COMMENT: not kept, but no reason to stop copying
    case 27:    // FLUSH
    case 31:    // INHIBIT
    case 1027:  // IS_FILESYSTEM
      return {kTrue, 0};
    case 34: {  // SET_DATE
      if (const uint32_t error = find(arg(2), name_at(arg(3)), p, false)) return {0, error};
      int64_t t = int64_t{long_at(arg(4))} * 86400 + int64_t{long_at(arg(4) + 4)} * 60 + long_at(arg(4) + 8) / 50 + kEpoch;
      t -= zone(t - zone(t));
      fs::last_write_time(p, fs::file_time_type::clock::now() + std::chrono::duration_cast<fs::file_time_type::duration>(std::chrono::system_clock::time_point(std::chrono::seconds(t)) - std::chrono::system_clock::now()), ec);
      return {kTrue, 0};
    }
    case 1004: case 1005: case 1006: return open(type, arg(1), arg(2), name_at(arg(3)));  // FINDUPDATE, FINDINPUT, FINDOUTPUT
    case 1026: {  // FH_FROM_LOCK
      Entry* e = of_lock(arg(2));
      if (!e) return {0, kBadLock};
      const uint32_t id = long_at((arg(2) << 2) + 4);
      if (fs::is_directory(e->path, ec)) return {0, kWrongType};
      std::FILE* f = open_file(e->path, "r+b");
      e->writable = f != nullptr;
      if (!f) f = open_file(e->path, "rb");
      if (!f) return {0, kNotFound};
      e->file.reset(f);
      put_long((arg(1) << 2) + 36, id);
      put_long(control_ + 8, arg(2) << 2);
      return {kTrue, 0};
    }
    case 1007: {  // END
      Entry* e = of_file(arg(1));
      if (!e) return {0, kBadLock};
      const bool ok = std::fclose(e->file.release()) == 0;
      entries_.erase(arg(1));
      return ok ? Result{kTrue, 0} : Result{0, kFull};
    }
    case 'R':
    case 'W': {
      Entry* e = of_file(arg(1));
      const uint32_t n = arg(3);
      if (!e) return {kTrue, kBadLock};
      if (!n) return {0, 0};
      if (n >= 0x80000000u) return {kTrue, kNoMemory};
      Window w(*this, arg(2), n, type == 'R');
      uint8_t* m = w.get();
      if (!m) return {kTrue, kNoMemory};
      if (type == 'W' && !e->writable) return {kTrue, kProtected};
      if (!seek(e->file.get(), e->pos)) return {kTrue, kSeek};
      const size_t done = type == 'R' ? std::fread(m, 1, n, e->file.get()) : std::fwrite(m, 1, n, e->file.get());
      e->pos += static_cast<int64_t>(done);
      if (type == 'W' && (done != n || std::fflush(e->file.get()))) return {kTrue, kFull};
      if (type == 'R' && !done && std::ferror(e->file.get())) return {kTrue, kNotFound};
      return {static_cast<uint32_t>(done), 0};
    }
    case 1008:    // SEEK
    case 1022: {  // SET_FILE_SIZE
      Entry* e = of_file(arg(1));
      if (!e) return {kTrue, kBadLock};
      if (!seek(e->file.get(), 0, SEEK_END)) return {kTrue, kSeek};
      const int64_t size = tell(e->file.get()), was = e->pos;
      const int64_t to = static_cast<int32_t>(arg(2)) + (arg(3) == 0xFFFFFFFFu ? 0 : arg(3) ? size : e->pos);
      if (to < 0 || to > 0x7FFFFFFF || (type == 1008 && to > size)) return {kTrue, kSeek};
      if (type == 1008) {
        e->pos = to;
        return {static_cast<uint32_t>(was), 0};
      }
      if (!e->writable) return {kTrue, kProtected};
      std::fflush(e->file.get());
      fs::resize_file(e->path, static_cast<uintmax_t>(to), ec);
      if (ec) return {kTrue, kFull};
      e->pos = std::min(e->pos, to);
      return {static_cast<uint32_t>(to), 0};
    }
    default: return {0, kUnknown};
  }
}

void PcShare::call(uint32_t control) {
  if (!on() || !span_ || !Window(*this, control, 20, false).get()) return;
  const uint32_t packet = long_at(control);
  if (!packet) {  // the handler has just started
    reset();
    return;
  }
  control_ = control;
  Result r;
  try {
    r = act(packet);
  } catch (const std::exception&) {
    r = {0, kNotFound};
  }
  put_long(packet + 12, r.value);
  put_long(packet + 16, r.error);
}

}  // namespace a500
