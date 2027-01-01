#include "a500/disk_tools_patch.hpp"

#include <cstddef>

namespace a500 {
namespace {

struct Edit {
  uint32_t offset;
  uint32_t size;
  const uint8_t* bytes;
};

struct Program {
  uint32_t size;
  uint64_t fnv1a;
  uint32_t hunk;         // offset of the contents of the first hunk
  uint32_t hunk_size;
  const Edit* edits;
  uint32_t edit_count;
  const uint8_t* tail;   // code to put behind the first hunk
  uint32_t tail_size;
};

#include "disk_tools_patch.inc"

void add_longs(std::vector<uint8_t>& d, size_t at, uint32_t longs) {
  uint32_t v = (uint32_t{d[at]} << 24) | (uint32_t{d[at + 1]} << 16) | (uint32_t{d[at + 2]} << 8) | d[at + 3];
  v += longs;
  for (int i = 0; i < 4; ++i) d[at + i] = static_cast<uint8_t>(v >> (24 - 8 * i));
}

}  // namespace

std::vector<uint8_t> patch_disk_tool(const std::vector<uint8_t>& program) {
  for (const Program& p : kPrograms) {
    if (program.size() != p.size) continue;
    uint64_t hash = 0xCBF29CE484222325ull;
    for (const uint8_t b : program) hash = (hash ^ b) * 0x100000001B3ull;
    if (hash != p.fnv1a) continue;
    std::vector<uint8_t> out = program;
    for (uint32_t i = 0; i < p.edit_count; ++i) {
      for (uint32_t k = 0; k < p.edits[i].size; ++k) out[p.edits[i].offset + k] = p.edits[i].bytes[k];
    }
    add_longs(out, 20, p.tail_size / 4);          // its memory, in the file header
    add_longs(out, p.hunk - 4, p.tail_size / 4);  // its contents
    out.insert(out.begin() + p.hunk + p.hunk_size, p.tail, p.tail + p.tail_size);
    return out;
  }
  return {};
}

}  // namespace a500
