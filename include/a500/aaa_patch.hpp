#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace a500 {

struct AaaPatchReport {
  bool applied = false;
  bool large_disks = false;    // the filesystem in this Kickstart reaches beyond 4 GB
  bool large_memory = false;   // it asks for the RAM that AmigaOS would not find by itself
  bool ieee_math = false;      // IEEESPMul and IEEESPDiv of its mathieeesingbas.library work on a 68040 and 68060
  uint32_t module_offset = 0;  // offset of the aaamodes resident inside the image
  std::string message;
};

// Add the aaamodes resident module (guest/aaamodes) to a loaded 512 KB
// Kickstart 3.x image and fix the ROM checksum. The module registers the
// native AAA/Nyx screen modes with graphics.library, so they appear in the
// standard ScreenMode preferences. Only the copy in memory changes; the ROM
// file is never written.
// The module also gives the scsi.device of an A4091 the 64-bit commands and fast transfers
// (guest/aaamodes/scsi64.c), and the ROM filesystem is changed to use them, so partitions can
// lie and reach beyond the first 4 GB of a disk. And it adds the machine's RAM to exec's memory
// list: everything that fits below $80000000, and the AAA Chip RAM above 2 MB (memory.c).
AaaPatchReport patch_kickstart_for_aaa(std::vector<uint8_t>& kick);

// Kickstart 3.x without its workbench.library: that of the A4000T, 40.70. LoadWB then needs
// LIBS:workbench.library, which only the A4000T's own Workbench disks have.
bool kickstart_lacks_workbench(const std::vector<uint8_t>& kick);
// A Kickstart 3.1 with workbench.library for an A4000, going by its modules.
bool kickstart_has_workbench_for_a4000(const std::vector<uint8_t>& kick);
// The first such ROM file in the folders, by name, or "".
std::string find_kickstart_with_workbench(const std::vector<std::string>& folders);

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

// NyxPaint (guest/paint): a paint program for the Amiga, and its Workbench icon.
std::vector<uint8_t> nyx_paint();
std::vector<uint8_t> pc_share_handler();  // L:pc-handler: see guest/pcshare
std::vector<uint8_t> nyx_paint_icon();

// NyxPlay, the player for animations, from the same sources.
std::vector<uint8_t> nyx_play();
std::vector<uint8_t> nyx_play_icon();

// The 3D program Nyx3D (guest/nyx3d), and the patch that starts after SetPatch: the mouse wheel (guest/nyxpatch).
std::vector<uint8_t> nyx_3d();
std::vector<uint8_t> nyx_3d_icon();
std::vector<uint8_t> nyx_3d_demo();  // a scene, with its icon
std::vector<uint8_t> nyx_3d_demo_icon();
std::vector<std::pair<std::string, std::vector<uint8_t>>> nyx_scripts();  // examples for ARexx and RPL: where they go, and what is in them
std::vector<uint8_t> nyx_patch();

// Write Amiga hunk executables and README into out_dir.
bool write_aaa_os_patches(const std::string& out_dir);

}  // namespace a500
