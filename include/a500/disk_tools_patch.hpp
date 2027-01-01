#pragma once

#include <cstdint>
#include <vector>

namespace a500 {

// HDToolBox, Format and C:Info of Workbench 3.1 count in bytes, in 32 bits. Above 4 GB HDToolBox
// and Info show wrong sizes, and a full format would start again at the beginning of the drive.
// Returns the program with this repaired, or nothing when it is not exactly one of those three.
std::vector<uint8_t> patch_disk_tool(const std::vector<uint8_t>& program);

}  // namespace a500
