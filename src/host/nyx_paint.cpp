#include "a500/aaa_patch.hpp"

#include <iterator>

namespace a500 {
namespace {
#include "nyx_paint.inc"
}

std::vector<uint8_t> nyx_paint() { return {std::begin(kNyxPaint), std::end(kNyxPaint)}; }
std::vector<uint8_t> nyx_paint_icon() { return {std::begin(kNyxPaintIcon), std::end(kNyxPaintIcon)}; }

}  // namespace a500
