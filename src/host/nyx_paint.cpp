#include "a500/aaa_patch.hpp"

#include <iterator>

namespace a500 {
namespace {
#include "nyx_paint.inc"
#include "nyx_3d.inc"
#include "nyx_patch.inc"
#include "pc_handler.inc"
}

std::vector<uint8_t> nyx_paint() { return {std::begin(kNyxPaint), std::end(kNyxPaint)}; }
std::vector<uint8_t> pc_share_handler() { return {std::begin(kPcHandler), std::end(kPcHandler)}; }
std::vector<uint8_t> nyx_3d() { return {std::begin(kNyx3D), std::end(kNyx3D)}; }
std::vector<uint8_t> nyx_3d_icon() { return {std::begin(kNyx3DIcon), std::end(kNyx3DIcon)}; }
std::vector<uint8_t> nyx_3d_demo() { return {std::begin(kNyx3DDemo), std::end(kNyx3DDemo)}; }
std::vector<std::pair<std::string, std::vector<uint8_t>>> nyx_scripts() {
  return {{"S/NyxPaint-Rosette.rexx", {std::begin(kRosette), std::end(kRosette)}},
          {"S/Nyx3D-Domino.rexx", {std::begin(kDomino), std::end(kDomino)}},
          {"S/Nyx3D-Stairs.rpl", {std::begin(kStairs), std::end(kStairs)}}};
}
std::vector<uint8_t> nyx_3d_demo_icon() { return {std::begin(kNyx3DDemoIcon), std::end(kNyx3DDemoIcon)}; }
std::vector<uint8_t> nyx_patch() { return {std::begin(kNyxPatch), std::end(kNyxPatch)}; }
std::vector<uint8_t> nyx_play() { return {std::begin(kNyxPlay), std::end(kNyxPlay)}; }
std::vector<uint8_t> nyx_play_icon() { return {std::begin(kNyxPlayIcon), std::end(kNyxPlayIcon)}; }
std::vector<uint8_t> nyx_paint_icon() { return {std::begin(kNyxPaintIcon), std::end(kNyxPaintIcon)}; }

}  // namespace a500
