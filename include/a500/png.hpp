#pragma once

#include <cstdint>
#include <string>

namespace a500 {

// rgb is tightly packed R,G,B.
bool write_png(const std::string& path, const uint8_t* rgb, int width, int height);

}  // namespace a500
