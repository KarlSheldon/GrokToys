#include "a500/aaa_patch.hpp"

#include <iterator>

namespace a500 {
namespace {
#include "nyx_paint.inc"
#include "pc_handler.inc"
}

std::vector<uint8_t> nyx_paint() { return {std::begin(kNyxPaint), std::end(kNyxPaint)}; }
std::vector<uint8_t> pc_share_handler() { return {std::begin(kPcHandler), std::end(kPcHandler)}; }
std::vector<uint8_t> nyx_play() { return {std::begin(kNyxPlay), std::end(kNyxPlay)}; }
std::vector<uint8_t> nyx_play_icon() { return {std::begin(kNyxPlayIcon), std::end(kNyxPlayIcon)}; }
std::vector<uint8_t> nyx_paint_icon() { return {std::begin(kNyxPaintIcon), std::end(kNyxPaintIcon)}; }

}  // namespace a500
