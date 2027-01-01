#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace a500 {

struct AaaPatchReport {
  bool applied = false;
  uint32_t module_offset = 0;  // offset of the aaamodes resident inside the image
  std::string message;
};

// Add the aaamodes resident module (guest/aaamodes) to a loaded 512 KB
// Kickstart 3.x image and fix the ROM checksum. The module registers the
// native AAA/Nyx screen modes with graphics.library, so they appear in the
// standard ScreenMode preferences. Only the copy in memory changes; the ROM
// file is never written.
AaaPatchReport patch_kickstart_for_aaa(std::vector<uint8_t>& kick);

// Generate real AmigaOS 68k hunk binaries for the GrokToys Ai-AAA environment:
// - 68060.library: Exec Resident library exposing 68060-64 4 GB extended memory
//   and 64-bit data-path vectors (Get64MemInfo, Read64Ext, Write64Ext, Copy64Ext)
// - AAAScreenModes: WBStartup/CLI tool activating AAA ScreenMode support & Monica CLUT
// - AAAMaryAudio: WBStartup/CLI tool enabling Mary 16-bit 8-channel audio on KS 3.1/3.2
std::vector<uint8_t> build_68060_library();
std::vector<uint8_t> build_aaa_screenmodes();
std::vector<uint8_t> build_aaa_mary_audio();

// The AAABoing demo (guest/boing): an AmigaDOS program and its Workbench icon.
std::vector<uint8_t> aaa_boing_demo();
std::vector<uint8_t> aaa_boing_demo_icon();

// Write Amiga hunk executables and README into out_dir.
bool write_aaa_os_patches(const std::string& out_dir);

}  // namespace a500
