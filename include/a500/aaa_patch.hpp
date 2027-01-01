#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace a500 {

struct AaaPatchReport {
  int kick_id_patches = 0;
  int graphics_id_patches = 0;
  bool applied = false;
};

// Patch a locally loaded Kickstart image so KS 3.1/3.2 can initialise AAA
// instead of requiring AGA Alice/Lisa IDs. The original file is never written.
AaaPatchReport patch_kickstart_for_aaa(std::vector<uint8_t>& kick);

// Generate real AmigaOS 68k hunk binaries for the GrokToys Ai-AAA environment:
// - 68060.library: Exec Resident library exposing 68060-64 4 GB extended memory
//   and 64-bit data-path vectors (Get64MemInfo, Read64Ext, Write64Ext, Copy64Ext)
// - AAAScreenModes: WBStartup/CLI tool activating AAA ScreenMode support & Monica CLUT
// - AAAMaryAudio: WBStartup/CLI tool enabling Mary 16-bit 8-channel audio on KS 3.1/3.2
std::vector<uint8_t> build_68060_library();
std::vector<uint8_t> build_aaa_screenmodes();
std::vector<uint8_t> build_aaa_mary_audio();

// Write Amiga hunk executables and README into out_dir.
bool write_aaa_os_patches(const std::string& out_dir);

}  // namespace a500
