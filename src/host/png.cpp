#include "a500/png.hpp"

#include <fstream>
#include <vector>

namespace a500 {
namespace {

uint32_t crc_table[256];
bool crc_ready = false;

void crc_init() {
  if (crc_ready) return;
  for (uint32_t i = 0; i < 256; ++i) {
    uint32_t c = i;
    for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
    crc_table[i] = c;
  }
  crc_ready = true;
}

uint32_t crc32(const uint8_t* data, size_t n, uint32_t crc = 0) {
  crc_init();
  crc = ~crc;
  for (size_t i = 0; i < n; ++i) crc = crc_table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
  return ~crc;
}

void be32(std::vector<uint8_t>& o, uint32_t v) {
  o.push_back(static_cast<uint8_t>(v >> 24));
  o.push_back(static_cast<uint8_t>(v >> 16));
  o.push_back(static_cast<uint8_t>(v >> 8));
  o.push_back(static_cast<uint8_t>(v));
}

void chunk(std::vector<uint8_t>& o, const char* type, const std::vector<uint8_t>& data) {
  be32(o, static_cast<uint32_t>(data.size()));
  size_t start = o.size();
  o.insert(o.end(), type, type + 4);
  o.insert(o.end(), data.begin(), data.end());
  be32(o, crc32(o.data() + start, 4 + data.size()));
}

}  // namespace

bool write_png(const std::string& path, const uint8_t* rgb, int w, int h) {
  std::vector<uint8_t> raw;
  raw.reserve(static_cast<size_t>(h) * (1 + w * 3));
  for (int y = 0; y < h; ++y) {
    raw.push_back(0);  // filter none
    const uint8_t* row = rgb + static_cast<size_t>(y) * w * 3;
    raw.insert(raw.end(), row, row + w * 3);
  }
  // zlib stored blocks (no compression) so the tool has no zlib dependency.
  std::vector<uint8_t> z;
  z.push_back(0x78);
  z.push_back(0x01);
  size_t i = 0;
  uint32_t adler = 1;
  uint32_t s1 = 1, s2 = 0;
  while (i < raw.size()) {
    size_t n = std::min<size_t>(65535, raw.size() - i);
    bool last = i + n == raw.size();
    z.push_back(last ? 1 : 0);
    z.push_back(static_cast<uint8_t>(n));
    z.push_back(static_cast<uint8_t>(n >> 8));
    uint16_t nlen = static_cast<uint16_t>(~static_cast<uint16_t>(n));
    z.push_back(static_cast<uint8_t>(nlen));
    z.push_back(static_cast<uint8_t>(nlen >> 8));
    z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(i),
             raw.begin() + static_cast<std::ptrdiff_t>(i + n));
    for (size_t k = 0; k < n; ++k) {
      s1 = (s1 + raw[i + k]) % 65521;
      s2 = (s2 + s1) % 65521;
    }
    i += n;
  }
  adler = (s2 << 16) | s1;
  be32(z, adler);

  std::vector<uint8_t> png = {137, 80, 78, 71, 13, 10, 26, 10};
  std::vector<uint8_t> ihdr;
  be32(ihdr, static_cast<uint32_t>(w));
  be32(ihdr, static_cast<uint32_t>(h));
  ihdr.push_back(8);
  ihdr.push_back(2);  // truecolor
  ihdr.push_back(0);
  ihdr.push_back(0);
  ihdr.push_back(0);
  chunk(png, "IHDR", ihdr);
  chunk(png, "IDAT", z);
  chunk(png, "IEND", {});
  std::ofstream out(path, std::ios::binary);
  if (!out) return false;
  out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
  return static_cast<bool>(out);
}

}  // namespace a500
