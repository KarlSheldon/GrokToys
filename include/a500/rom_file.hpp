#pragma once

#include <string>

namespace a500 {

enum class RomKind { Kickstart, Extended, Boot, Bios };

enum class RomCheck { Ok, Missing, Empty, OddSize, HalfImage, IntelHex, NotHex, BadHex };

// Kickstart, extended and boot ROMs must be a combined even/odd image.
// A 128 KB or 256 KB file that is exactly half of the usual size is reported
// as HalfImage so the two halves can be interleaved first. PC BIOS may be a
// raw image or Intel HEX.
RomCheck check_rom_file(const std::string& path, RomKind kind);

const char* rom_check_text(RomCheck c);

}  // namespace a500
