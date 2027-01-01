#include "a500/rom_file.hpp"

#include <cctype>
#include <fstream>
#include <vector>

namespace a500 {
namespace {

int hexval(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool parse_hex(const std::vector<char>& text, size_t& nbytes) {
  nbytes = 0;
  size_t i = 0;
  bool any = false;
  while (i < text.size()) {
    while (i < text.size() && (text[i] == '\r' || text[i] == '\n' || text[i] == ' ')) ++i;
    if (i >= text.size()) break;
    if (text[i] != ':') return false;
    ++i;
    if (i + 10 > text.size()) return false;
    int ll = (hexval(text[i]) << 4) | hexval(text[i + 1]);
    if (ll < 0) return false;
    int rec = 0;
    for (int k = 0; k < 4; ++k) rec = (rec << 4) | hexval(text[i + 4 + k]);
    (void)rec;
    int type = (hexval(text[i + 6]) << 4) | hexval(text[i + 7]);
    if (type < 0) return false;
    i += 8;
    int sum = ll + type;
    for (int b = 0; b < ll; ++b) {
      if (i + 2 > text.size()) return false;
      int v = (hexval(text[i]) << 4) | hexval(text[i + 1]);
      if (v < 0) return false;
      sum += v;
      i += 2;
      if (type == 0) ++nbytes;
    }
    if (i + 2 > text.size()) return false;
    int ck = (hexval(text[i]) << 4) | hexval(text[i + 1]);
    i += 2;
    if (ck < 0 || ((sum + ck) & 0xFF) != 0) return false;
    any = true;
    if (type == 1) break;
  }
  return any;
}

}  // namespace

RomCheck check_rom_file(const std::string& path, RomKind kind) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return RomCheck::Missing;
  std::vector<char> data((std::istreambuf_iterator<char>(in)), {});
  if (data.empty()) return RomCheck::Empty;
  bool hexish = data[0] == ':';
  if (kind == RomKind::Bios && hexish) {
    size_t n = 0;
    if (!parse_hex(data, n)) return RomCheck::BadHex;
    if (n & 1) return RomCheck::OddSize;
    return RomCheck::Ok;
  }
  if (hexish) return RomCheck::IntelHex;
  if (data.size() & 1) return RomCheck::OddSize;
  if (kind == RomKind::Kickstart && data.size() == 128 * 1024) return RomCheck::HalfImage;
  if (kind == RomKind::Extended && data.size() == 256 * 1024) return RomCheck::HalfImage;
  return RomCheck::Ok;
}

const char* rom_check_text(RomCheck c) {
  switch (c) {
    case RomCheck::Ok: return "ok";
    case RomCheck::Missing: return "file not found";
    case RomCheck::Empty: return "file is empty";
    case RomCheck::OddSize: return "size is odd; a ROM image is even";
    case RomCheck::HalfImage: return "this looks like one half of an even/odd pair; interleave them first";
    case RomCheck::IntelHex: return "this is Intel HEX; the slot wants a binary image";
    case RomCheck::NotHex: return "BIOS must be a binary or Intel HEX";
    case RomCheck::BadHex: return "Intel HEX checksum failed";
  }
  return "rejected";
}

}  // namespace a500
