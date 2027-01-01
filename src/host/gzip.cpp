#include "a500/gzip.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>

namespace a500 {
namespace {

struct BitIn {
  const uint8_t* p = nullptr;
  size_t n = 0;
  size_t i = 0;
  uint32_t acc = 0;
  int bits = 0;
  bool fail = false;

  int get(int k) {
    while (bits < k) {
      if (i >= n) {
        fail = true;
        return 0;
      }
      acc |= static_cast<uint32_t>(p[i++]) << bits;
      bits += 8;
    }
    const int v = static_cast<int>(acc & ((1u << k) - 1u));
    acc >>= k;
    bits -= k;
    return v;
  }
};

struct Huff {
  int count[16]{};
  int symbol[288]{};
};

bool build_huff(Huff& h, const int* lengths, int n) {
  for (int i = 0; i < 16; ++i) h.count[i] = 0;
  for (int i = 0; i < n; ++i) {
    if (lengths[i] < 0 || lengths[i] > 15) return false;
    if (lengths[i]) h.count[lengths[i]]++;
  }
  int offs[16]{};
  for (int i = 1; i < 15; ++i) offs[i + 1] = offs[i] + h.count[i];
  for (int i = 0; i < n; ++i) {
    if (lengths[i]) h.symbol[offs[lengths[i]]++] = i;
  }
  return true;
}

int decode_huff(BitIn& b, const Huff& h) {
  int code = 0, first = 0, index = 0;
  for (int len = 1; len <= 15; ++len) {
    code |= b.get(1);
    const int count = h.count[len];
    if (code - first < count) return h.symbol[index + (code - first)];
    index += count;
    first = (first + count) << 1;
    code <<= 1;
  }
  b.fail = true;
  return 0;
}

const int kLenBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                          31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const int kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const int kDistBase[30] = {1,    2,    3,    4,    5,    7,    9,    13,    17,    25,    33,    49,    65,    97,    129,
                           193,  257,  385,  513,  769,  1025, 1537, 2049,  3073,  4097,  6145,  8193,  12289, 16385, 24577};
const int kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

bool inflate_block(BitIn& b, std::vector<uint8_t>& out, const Huff& lit, const Huff& dist) {
  for (;;) {
    const int sym = decode_huff(b, lit);
    if (b.fail) return false;
    if (sym < 256) {
      out.push_back(static_cast<uint8_t>(sym));
      continue;
    }
    if (sym == 256) return true;
    const int li = sym - 257;
    if (li < 0 || li >= 29) return false;
    int len = kLenBase[li] + b.get(kLenExtra[li]);
    const int ds = decode_huff(b, dist);
    if (ds < 0 || ds >= 30) return false;
    int distv = kDistBase[ds] + b.get(kDistExtra[ds]);
    if (distv <= 0 || static_cast<size_t>(distv) > out.size()) return false;
    while (len--) out.push_back(out[out.size() - static_cast<size_t>(distv)]);
  }
}

bool inflate_raw(const uint8_t* p, size_t n, std::vector<uint8_t>& out) {
  BitIn b{p, n};
  bool last = false;
  while (!last) {
    last = b.get(1) != 0;
    const int type = b.get(2);
    if (type == 0) {
      b.acc = 0;
      b.bits = 0;
      if (b.i + 4 > b.n) return false;
      const int len = b.p[b.i] | (b.p[b.i + 1] << 8);
      const int nlen = b.p[b.i + 2] | (b.p[b.i + 3] << 8);
      b.i += 4;
      if ((len ^ 0xFFFF) != nlen) return false;
      if (b.i + static_cast<size_t>(len) > b.n) return false;
      out.insert(out.end(), b.p + b.i, b.p + b.i + len);
      b.i += static_cast<size_t>(len);
    } else if (type == 1 || type == 2) {
      Huff lit, dist;
      int ll[288]{}, dl[32]{};
      if (type == 1) {
        for (int i = 0; i <= 143; ++i) ll[i] = 8;
        for (int i = 144; i <= 255; ++i) ll[i] = 9;
        for (int i = 256; i <= 279; ++i) ll[i] = 7;
        for (int i = 280; i <= 287; ++i) ll[i] = 8;
        for (int i = 0; i < 32; ++i) dl[i] = 5;
      } else {
        const int hlit = b.get(5) + 257;
        const int hdist = b.get(5) + 1;
        const int hclen = b.get(4) + 4;
        static const int order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        int cl[19]{};
        for (int i = 0; i < hclen; ++i) cl[order[i]] = b.get(3);
        Huff ch;
        if (!build_huff(ch, cl, 19)) return false;
        int lens[320]{};
        int filled = 0;
        const int total = hlit + hdist;
        while (filled < total) {
          const int s = decode_huff(b, ch);
          if (s < 16) lens[filled++] = s;
          else if (s == 16) {
            if (filled == 0) return false;
            int rep = 3 + b.get(2);
            while (rep-- && filled < total) {
              lens[filled] = lens[filled - 1];
              ++filled;
            }
          } else if (s == 17) {
            int rep = 3 + b.get(3);
            while (rep-- && filled < total) lens[filled++] = 0;
          } else if (s == 18) {
            int rep = 11 + b.get(7);
            while (rep-- && filled < total) lens[filled++] = 0;
          } else {
            return false;
          }
        }
        for (int i = 0; i < hlit; ++i) ll[i] = lens[i];
        for (int i = 0; i < hdist; ++i) dl[i] = lens[hlit + i];
      }
      if (!build_huff(lit, ll, 288) || !build_huff(dist, dl, 32)) return false;
      if (!inflate_block(b, out, lit, dist)) return false;
    } else {
      return false;
    }
    if (b.fail) return false;
  }
  return true;
}

}  // namespace

bool is_gzip(const std::vector<uint8_t>& data) {
  return data.size() >= 18 && data[0] == 0x1F && data[1] == 0x8B;
}

bool gunzip(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
  out.clear();
  if (!is_gzip(in) || in[2] != 8) return false;
  size_t i = 10;
  const uint8_t flg = in[3];
  if (flg & 4) {
    if (i + 2 > in.size()) return false;
    const int xlen = in[i] | (in[i + 1] << 8);
    i += 2 + static_cast<size_t>(xlen);
  }
  if (flg & 8) {
    while (i < in.size() && in[i]) ++i;
    ++i;
  }
  if (flg & 16) {
    while (i < in.size() && in[i]) ++i;
    ++i;
  }
  if (flg & 2) i += 2;
  if (i + 8 > in.size()) return false;
  return inflate_raw(in.data() + i, in.size() - i - 8, out);
}

std::vector<uint8_t> load_maybe_gzip(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return {};
  std::vector<uint8_t> raw((std::istreambuf_iterator<char>(in)), {});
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
