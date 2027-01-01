#include "a500/gzip.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iterator>

namespace a500 {
namespace {

constexpr size_t kWindow = 32768;
constexpr size_t kMaxMatch = 258;
constexpr int kFastBits = 10;

uint32_t crc32(uint32_t crc, const uint8_t* p, size_t n) {
  static const auto tables = [] {
    std::array<std::array<uint32_t, 256>, 8> t{};
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c >> 1) ^ ((c & 1u) ? 0xEDB88320u : 0u);
      t[0][i] = c;
    }
    for (size_t k = 1; k < 8; ++k) {
      for (size_t i = 0; i < 256; ++i) t[k][i] = (t[k - 1][i] >> 8) ^ t[0][t[k - 1][i] & 0xFFu];
    }
    return t;
  }();
  crc = ~crc;
  for (; n >= 8; n -= 8, p += 8) {
    crc ^= static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
           static_cast<uint32_t>(p[3]) << 24;
    crc = tables[7][crc & 0xFFu] ^ tables[6][(crc >> 8) & 0xFFu] ^ tables[5][(crc >> 16) & 0xFFu] ^
          tables[4][crc >> 24] ^ tables[3][p[4]] ^ tables[2][p[5]] ^ tables[1][p[6]] ^ tables[0][p[7]];
  }
  for (; n != 0; --n, ++p) crc = (crc >> 8) ^ tables[0][(crc ^ *p) & 0xFFu];
  return ~crc;
}

struct Huff {
  uint16_t count[16]{};
  uint16_t symbol[320]{};
  uint16_t fast[1 << kFastBits]{};  // symbol << 4 | length, 0 for a longer code

  bool build(const uint8_t* lengths, int n) {
    std::fill(std::begin(count), std::end(count), uint16_t{0});
    std::fill(std::begin(fast), std::end(fast), uint16_t{0});
    for (int i = 0; i < n; ++i) ++count[lengths[i]];
    count[0] = 0;
    int left = 1, offset[16]{}, next[16]{};
    for (int len = 1; len < 16; ++len) {
      left = left * 2 - count[len];
      if (left < 0) return false;  // more codes than there can be
      if (len < 15) {
        offset[len + 1] = offset[len] + count[len];
        next[len + 1] = (next[len] + count[len]) << 1;
      }
    }
    for (int i = 0; i < n; ++i) {
      const int len = lengths[i];
      if (len == 0) continue;
      symbol[offset[len]++] = static_cast<uint16_t>(i);
      const int code = next[len]++;
      if (len > kFastBits) continue;
      int reversed = 0;
      for (int k = 0; k < len; ++k) reversed |= ((code >> k) & 1) << (len - 1 - k);
      for (int k = reversed; k < (1 << kFastBits); k += 1 << len) fast[k] = static_cast<uint16_t>(i << 4 | len);
    }
    return true;
  }
};

constexpr int kLenBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                              31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr int kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr int kDistBase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                               193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr int kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

class Inflater {
 public:
  Inflater(const std::function<size_t(uint8_t*, size_t)>& read, const std::function<bool(const uint8_t*, size_t)>& write)
      : read_(read), write_(write), in_(65536), out_(kWindow * 8) {}

  std::string run() {
    for (bool first = true;; first = false) {
      // A file can hold several gzip members one after another; padding after them is ignored.
      const int a = byte(), b = byte();
      if (a != 0x1F || b != 0x8B) return first ? "it is not gzip data" : "";
      if (!header()) return ended_ ? "the file is cut off" : "it is packed in an unknown way";
      crc_ = 0;
      length_ = 0;
      at_ = flushed_ = 0;
      if (!blocks() || !flush()) {
        return stopped_ ? "writing failed" : ended_ ? "the file is cut off" : "the packed data is damaged";
      }
      acc_ >>= bits_ & 7;
      bits_ -= bits_ & 7;
      const uint32_t crc = le32(), length = le32();
      if (ended_) return "the file is cut off";
      if (crc != crc_ || length != static_cast<uint32_t>(length_)) return "its checksum is wrong";
    }
  }

 private:
  const std::function<size_t(uint8_t*, size_t)>& read_;
  const std::function<bool(const uint8_t*, size_t)>& write_;
  std::vector<uint8_t> in_, out_;
  size_t in_at_ = 0, in_end_ = 0;
  size_t at_ = 0, flushed_ = 0;  // in out_, which keeps the last 32 KB
  uint64_t acc_ = 0, length_ = 0;
  int bits_ = 0;
  uint32_t crc_ = 0;
  bool no_more_ = false, ended_ = false, stopped_ = false;
  Huff lit_, dist_;

  void fill() {
    while (bits_ <= 56) {
      if (in_at_ == in_end_) {
        if (no_more_) return;
        in_at_ = 0;
        in_end_ = read_(in_.data(), in_.size());
        if (in_end_ == 0) {
          no_more_ = true;
          return;
        }
      }
      acc_ |= static_cast<uint64_t>(in_[in_at_++]) << bits_;
      bits_ += 8;
    }
  }
  int get(int n) {
    if (bits_ < n) fill();
    if (bits_ < n) {
      ended_ = true;
      return 0;
    }
    const int v = static_cast<int>(acc_ & ((uint64_t{1} << n) - 1));
    acc_ >>= n;
    bits_ -= n;
    return v;
  }
  int byte() { return get(8); }
  uint32_t le32() {
    const uint32_t low = static_cast<uint32_t>(get(16));
    return low | static_cast<uint32_t>(get(16)) << 16;
  }

  int decode(const Huff& h) {
    if (bits_ < 15) fill();
    const uint16_t f = h.fast[acc_ & ((1u << kFastBits) - 1)];
    if (f != 0 && (f & 15) <= bits_) {
      acc_ >>= f & 15;
      bits_ -= f & 15;
      return f >> 4;
    }
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; ++len) {
      code |= get(1);
      if (ended_) return -1;
      if (code - first < h.count[len]) return h.symbol[index + code - first];
      index += h.count[len];
      first = (first + h.count[len]) << 1;
      code <<= 1;
    }
    return -1;
  }

  bool header() {
    if (byte() != 8) return false;
    const int flags = byte();
    for (int i = 0; i < 6; ++i) byte();
    if (flags & 4) {
      for (int n = get(16); n > 0 && !ended_; --n) byte();
    }
    for (const int field : {8, 16}) {  // name and comment
      if (flags & field) {
        while (byte() != 0 && !ended_) {}
      }
    }
    if (flags & 2) get(16);
    return !ended_;
  }

  bool flush() {
    const size_t n = at_ - flushed_;
    if (n != 0) {
      crc_ = crc32(crc_, out_.data() + flushed_, n);
      length_ += n;
      if (!write_(out_.data() + flushed_, n)) {
        stopped_ = true;
        return false;
      }
    }
    if (at_ > kWindow) {
      std::memmove(out_.data(), out_.data() + at_ - kWindow, kWindow);
      at_ = kWindow;
    }
    flushed_ = at_;
    return true;
  }
  bool room(size_t n) { return at_ + n <= out_.size() || flush(); }

  bool blocks() {
    for (bool last = false; !last;) {
      last = get(1) != 0;
      const int type = get(2);
      if (ended_) return false;
      if (type == 0) {
        if (!stored()) return false;
      } else if (type == 3 || !tables(type == 1) || !codes()) {
        return false;
      }
    }
    return true;
  }

  bool stored() {
    acc_ >>= bits_ & 7;
    bits_ -= bits_ & 7;
    int n = get(16);
    if (const int check = get(16); ended_ || (n ^ 0xFFFF) != check) return false;
    while (n-- > 0) {
      if (!room(1)) return false;
      out_[at_++] = static_cast<uint8_t>(byte());
      if (ended_) return false;
    }
    return true;
  }

  bool tables(bool fixed) {
    uint8_t len[320]{};
    if (fixed) {
      for (int i = 0; i < 288; ++i) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
      std::fill(len + 288, len + 320, uint8_t{5});
      return lit_.build(len, 288) && dist_.build(len + 288, 32);
    }
    const int nlit = get(5) + 257, ndist = get(5) + 1, ncode = get(4) + 4;
    static constexpr int kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    for (int i = 0; i < ncode; ++i) len[kOrder[i]] = static_cast<uint8_t>(get(3));
    if (ended_ || !lit_.build(len, 19)) return false;
    std::fill(std::begin(len), std::end(len), uint8_t{0});
    for (int n = 0; n < nlit + ndist;) {
      const int s = decode(lit_);
      if (s < 0) return false;
      if (s < 16) {
        len[n++] = static_cast<uint8_t>(s);
        continue;
      }
      if (s == 16 && n == 0) return false;
      const uint8_t value = s == 16 ? len[n - 1] : uint8_t{0};
      const int repeat = s == 16 ? 3 + get(2) : s == 17 ? 3 + get(3) : 11 + get(7);
      if (ended_ || n + repeat > nlit + ndist) return false;
      std::fill_n(len + n, repeat, value);
      n += repeat;
    }
    return lit_.build(len, nlit) && dist_.build(len + nlit, ndist);
  }

  bool codes() {
    for (;;) {
      const int s = decode(lit_);
      if (s < 0 || s > 285 || !room(kMaxMatch)) return false;
      if (s < 256) {
        out_[at_++] = static_cast<uint8_t>(s);
        continue;
      }
      if (s == 256) return true;
      const int n = kLenBase[s - 257] + get(kLenExtra[s - 257]);
      const int d = decode(dist_);
      if (d < 0 || d > 29) return false;
      const size_t back = static_cast<size_t>(kDistBase[d] + get(kDistExtra[d]));
      if (ended_ || back > at_) return false;
      uint8_t* to = out_.data() + at_;
      if (back == 1) std::memset(to, to[-1], static_cast<size_t>(n));
      else for (int i = 0; i < n; ++i) to[i] = to[static_cast<std::ptrdiff_t>(i) - static_cast<std::ptrdiff_t>(back)];
      at_ += static_cast<size_t>(n);
    }
  }
};

}  // namespace

std::string gunzip_stream(const std::function<size_t(uint8_t*, size_t)>& read,
                          const std::function<bool(const uint8_t*, size_t)>& write) {
  return Inflater(read, write).run();
}

bool is_gzip(const std::vector<uint8_t>& data) {
  return data.size() >= 18 && data[0] == 0x1F && data[1] == 0x8B;
}

bool gunzip(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
  out.clear();
  size_t at = 0;
  const auto error = gunzip_stream(
      [&](uint8_t* p, size_t n) {
        n = std::min(n, in.size() - at);
        std::copy_n(in.begin() + static_cast<std::ptrdiff_t>(at), n, p);
        at += n;
        return n;
      },
      [&](const uint8_t* p, size_t n) {
        out.insert(out.end(), p, p + n);
        return true;
      });
  return error.empty();
}

std::vector<uint8_t> load_maybe_gzip(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  in.seekg(0, std::ios::end);
  const auto size = static_cast<int64_t>(in.tellg());
  if (size <= 0) return {};
  std::vector<uint8_t> raw(static_cast<size_t>(size));
  in.seekg(0);
  in.read(reinterpret_cast<char*>(raw.data()), size);
  raw.resize(static_cast<size_t>(in.gcount()));
  if (!is_gzip(raw)) return raw;
  std::vector<uint8_t> out;
  if (!gunzip(raw, out)) return {};
  return out;
}

bool path_is_gzip_image(const std::string& path) {
  if (path.size() >= 4) {
    const auto ext = path.substr(path.size() - 4);
    if (ext == ".adz" || ext == ".ADZ" || ext == ".hdz" || ext == ".HDZ") return true;
  }
  return false;
}

}  // namespace a500
