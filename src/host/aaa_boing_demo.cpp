#include "a500/aaa_patch.hpp"

#include <iterator>

namespace a500 {
namespace {
#include "aaa_boing_demo.inc"
}

std::vector<uint8_t> aaa_boing_demo() { return {std::begin(kAaaBoing), std::end(kAaaBoing)}; }
std::vector<uint8_t> aaa_boing_demo_icon() { return {std::begin(kAaaBoingIcon), std::end(kAaaBoingIcon)}; }

}  // namespace a500
