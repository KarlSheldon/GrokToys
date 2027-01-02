#include "a500/aaa_disk_patch.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <exception>
#include <string_view>

#include "a500/aaa_patch.hpp"
#include "a500/disk_tools_patch.hpp"
#include "a500/ffs_volume.hpp"

namespace a500 {
namespace {

constexpr const char* kMarker = "S/AAA-FirstLaunch";
constexpr const char* kDemoMarker = "S/AAA-BoingDemo";
constexpr const char* kPaintMarker = "S/AAA-NyxPaint";
constexpr const char* kPlayMarker = "S/AAA-NyxPlay";
constexpr const char* kModelMarker = "S/AAA-Nyx3D";
constexpr const char* kScriptMarker = "S/AAA-NyxScripts";
constexpr const char* kPatchMarker = "S/AAA-NyxPatch";
constexpr const char* kPcMarker = "S/AAA-PCShare";
constexpr const char* kCdMarker = "S/AAA-CDROM";

// Workbench 3.1 has the CD filesystem but no mount file for it. The A4091 has the drive as unit 2.
constexpr std::string_view kCdMountFile =
    "/* The CD-ROM drive, SCSI unit 2 */\n"
    "FileSystem      = L:CDFileSystem\n"
    "Device          = scsi.device\n"
    "Unit            = 2\n"
    "Flags           = 0\n"
    "Surfaces        = 1\n"
    "SectorsPerTrack = 1\n"
    "SectorSize      = 2048\n"
    "Mask            = 0x7ffffffe\n"
    "MaxTransfer     = 0x20000\n"
    "Reserved        = 0\n"
    "Interleave      = 0\n"
    "LowCyl          = 0\n"
    "HighCyl         = 0\n"
    "Buffers         = 20\n"
    "BufMemType      = 1\n"
    "StackSize       = 4000\n"
    "Priority        = 10\n"
    "GlobVec         = -1\n"
    "DosType         = 0x43443031\n"
    "Activate        = 1\n";

constexpr std::string_view kPcMountFile =
    "/* A folder of the PC. In Windows it is the folder shared, next to the emulator. */\n"
    "Handler   = L:pc-handler\n"
    "StackSize = 4096\n"
    "Priority  = 5\n"
    "GlobVec   = -1\n"
    "Activate  = 1\n";

std::array<uint32_t, 3> amiga_now() {
  constexpr int64_t kAmigaEpoch = 252460800;  // 1 January 1978 in Unix time
  const int64_t s = std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::system_clock::now().time_since_epoch()).count() - kAmigaEpoch;
  if (s < 0) return {};
  return {static_cast<uint32_t>(s / 86400), static_cast<uint32_t>(s % 86400 / 60), static_cast<uint32_t>(s % 60 * 50)};
}

// A2024 needs its own monitor. VGAOnly changes the timing of the other modes for
// displays that cannot show PAL or NTSC.
bool wanted_monitor(std::string name) {
  const auto dot = name.rfind(".info");
  if (dot != std::string::npos && dot + 5 == name.size()) name.resize(dot);
  return name != "A2024" && name != "VGAOnly";
}

// Intuition's default IControl settings without Mode Promotion. With the DblPAL
// driver enabled, promotion would otherwise move every default PAL screen to DblPAL.
std::vector<uint8_t> icontrol_prefs() {
  return {'F', 'O', 'R', 'M', 0, 0, 0, 54, 'P', 'R', 'E', 'F',
          'P', 'R', 'H', 'D', 0, 0, 0, 6,  0,   0,   0,   0,   0, 0,
          'I', 'C', 'T', 'L', 0, 0, 0, 28, 0,   0,   0,   0,   0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
          0,   50,             // ic_TimeOut
          0,   0x40,           // ic_MetaDrag: left Amiga
          0,   0,   0,   0x0E,  // ic_Flags: avoid flicker, text gadget filter, menu snap
          'n', 'm', 'v', 'b'};
}

void patch_volume(FfsVolume& vol, AaaDiskReport& report) {
  if (vol.find(kMarker)) {
    report.message = "Workbench disk was already set up";
    return;
  }
  if (!vol.bitmap_valid()) {
    report.message = "Workbench disk needs validating first; setup will run at the next start";
    return;
  }
  const auto add = [&](const std::string& path, const std::vector<uint8_t>& data, uint32_t protection,
                       std::array<uint32_t, 3> date, const std::string& comment = {}) {
    if (vol.add_file(path, data, protection, date, comment)) report.added.push_back(path);
  };
  const auto now = amiga_now();
  for (const auto& e : vol.list("Storage/Monitors")) {
    if (e.is_dir || !wanted_monitor(e.name)) continue;
    add("Devs/Monitors/" + e.name, vol.read(e), e.protection, e.date, e.comment);
  }
  if (!report.added.empty()) add("Prefs/Env-Archive/Sys/icontrol.prefs", icontrol_prefs(), 0, now);
  add("Libs/68060.library", build_68060_library(), 0, now);
  add("C/AAAScreenModes", build_aaa_screenmodes(), 0, now);
  add("C/AAAMaryAudio", build_aaa_mary_audio(), 0, now);

  std::string note =
      "GrokToys set up this disk for the native AAA/Nyx screen modes.\n"
      "These files were added (nothing was replaced):\n";
  for (const auto& path : report.added) note += "  SYS:" + path + "\n";
  note += "Delete this file to run the setup again at the next start.\n";
  vol.add_file(kMarker, {note.begin(), note.end()}, 0, now);
  vol.commit();
  report.applied = true;
  report.message = "Workbench disk set up: " + std::to_string(report.added.size()) + " files added";
}

// Files that an earlier version put on the disk give way to the ones of this version, unless
// the user has changed them.
bool replace_known(FfsVolume& vol, const char* path, const std::vector<uint8_t>& now) {
  struct Known {
    const char* path;
    uint32_t size;
    uint64_t fnv1a;
  };
  static constexpr Known kEarlier[] = {
      {"AAABoing", 108584, 0x01153225903ABD1Full},  // one backdrop, no music
      {"AAABoing", 251488, 0x572D42F3F4756026ull},  // drew every picture again
      {"AAABoing", 250544, 0xB6D3E88CCE3597C1ull},  // M took effect only when the ball landed
      {"Libs/68060.library", 496, 0xA32B716034464C83ull},
      {"NyxPaint", 248460, 0x5B66A05CF32DB005ull},  // without PNG and JPEG
      {"NyxPaint", 299476, 0xC363B854FAE7CFA2ull},  // without NyxAnim and PDF
      {"NyxPaint", 335528, 0x2DCAEA6C82E202E4ull},  // without the toolbox of coloured pictures and the wheel
      {"NyxPlay", 224372, 0xD0851EFC2073F790ull},  // without the toolbox of coloured pictures and the wheel
      {"NyxPaint", 345036, 0xA61213B65A8BCD98ull},  // without ARexx and sound
      {"NyxPlay", 232824, 0x1AC02349E013E71Aull},  // without sound
      {"Nyx3D", 529236, 0xDA503D2AA1C6247Aull},  // without scripts, the library and most file formats
      {"L/pc-handler", 1012, 0x3243341322FEA7C7ull},  // needed a 68020
      {"Libs/68060.library", 1316, 0x9F2A668A7029D94Bull},  // called a 68030 a 68060
  };
  const auto file = vol.find(path);
  if (!file || file.is_dir) return false;
  for (const Known& known : kEarlier) {
    if (std::string_view(known.path) != path || file.size != known.size) continue;
    uint64_t hash = 0xCBF29CE484222325ull;
    for (const uint8_t b : vol.read(file)) hash = (hash ^ b) * 0x100000001B3ull;
    if (hash != known.fnv1a) continue;
    vol.replace_file(file, now, amiga_now());
    return true;
  }
  return false;
}

void update_files(FfsVolume& vol, AaaDiskReport& report) {
  if (!vol.bitmap_valid()) return;
  const bool demo = replace_known(vol, "AAABoing", aaa_boing_demo());
  const bool library = replace_known(vol, "Libs/68060.library", build_68060_library());
  const bool paint = replace_known(vol, "NyxPaint", nyx_paint());
  const bool play = replace_known(vol, "NyxPlay", nyx_play());
  const bool model = replace_known(vol, "Nyx3D", nyx_3d());
  if (!demo && !library && !paint && !play && !model) return;
  vol.commit();
  report.applied = true;
  if (demo) {
    report.added.push_back("AAABoing");
    report.message += "; AAABoing demo updated";
  }
  if (paint) {
    report.added.push_back("NyxPaint");
    report.message += "; NyxPaint updated";
  }
  if (play) {
    report.added.push_back("NyxPlay");
    report.message += "; NyxPlay updated";
  }
  if (model) {
    report.added.push_back("Nyx3D");
    report.message += "; Nyx3D updated";
  }
  if (library) {
    report.added.push_back("Libs/68060.library");
    report.message += "; 68060.library updated";
  }
}

// A program with its icon, once. Each has its own marker, so disks that an earlier version set up get it too.
void add_program(FfsVolume& vol, AaaDiskReport& report, const char* marker, const std::string& name, const std::string& what,
                 const std::vector<uint8_t>& program, const std::vector<uint8_t>& icon) {
  if (!vol.bitmap_valid()) return;
  if (vol.find(marker)) return;
  const auto now = amiga_now();
  std::vector<std::string> added;
  if (vol.add_file(name, program, 0, now)) added.push_back(name);
  if (vol.add_file(name + ".info", icon, 0, now)) added.push_back(name + ".info");
  const std::string note = "GrokToys added the " + what + " SYS:" + name + " to this disk.\nYou can delete the " + what +
                           ". Delete this file to get it again at the next start.\n";
  vol.add_file(marker, {note.begin(), note.end()}, 0, now);
  vol.commit();
  report.added.insert(report.added.end(), added.begin(), added.end());
  report.applied = true;
  report.message += "; " + name + " " + what + " added";
}

// Examples for ARexx and RPL, once.
void add_scripts(FfsVolume& vol, AaaDiskReport& report) {
  if (!vol.bitmap_valid() || vol.find(kScriptMarker)) return;
  const auto now = amiga_now();
  std::string note = "GrokToys added these example scripts for NyxPaint and Nyx3D:\n";
  for (const auto& [path, text] : nyx_scripts()) {
    if (!vol.add_file(path, text, 0, now)) continue;
    report.added.push_back(path);
    note += "  SYS:" + path + "\n";
  }
  note += "You can delete them. Delete this file to get them again at the next start.\n";
  vol.add_file(kScriptMarker, {note.begin(), note.end()}, 0, now);
  vol.commit();
  report.applied = true;
  report.message += "; example scripts added";
}

// The CD-ROM drive as CD0:, once, also on disks that an earlier version set up.
void add_cdrom(FfsVolume& vol, AaaDiskReport& report) {
  if (!vol.bitmap_valid() || vol.find(kCdMarker) || !vol.find("L/CDFileSystem") || !vol.find("Devs/DOSDrivers")) return;
  const auto now = amiga_now();
  const bool added = vol.add_file("Devs/DOSDrivers/CD0", {kCdMountFile.begin(), kCdMountFile.end()}, 0, now);
  const std::string note =
      "GrokToys added the CD-ROM drive DEVS:DOSDrivers/CD0 to this disk.\n"
      "You can delete it. Delete this file to get it again at the next start.\n";
  vol.add_file(kCdMarker, {note.begin(), note.end()}, 0, now);
  vol.commit();
  if (!added) return;
  report.added.push_back("Devs/DOSDrivers/CD0");
  report.applied = true;
  report.message += "; CD-ROM drive CD0: added";
}

// The PC's folder as PC:, once, also on disks that an earlier version set up.
void add_pc_share(FfsVolume& vol, AaaDiskReport& report) {
  if (vol.bitmap_valid() && replace_known(vol, "L/pc-handler", pc_share_handler())) {
    vol.commit();
    report.added.push_back("L/pc-handler");
    report.applied = true;
    report.message += "; L:pc-handler updated";
  }
  if (!vol.bitmap_valid() || vol.find(kPcMarker) || !vol.find("Devs/DOSDrivers") || !vol.find("L") || vol.find("Devs/DOSDrivers/PC")) return;
  const auto now = amiga_now();
  if (!vol.add_file("L/pc-handler", pc_share_handler(), 0, now)) return;
  vol.add_file("Devs/DOSDrivers/PC", {kPcMountFile.begin(), kPcMountFile.end()}, 0, now);
  const std::string note =
      "GrokToys added the PC's shared folder to this disk: DEVS:DOSDrivers/PC and L:pc-handler.\n"
      "You can delete them. Delete this file as well to get them again at the next start.\n";
  vol.add_file(kPcMarker, {note.begin(), note.end()}, 0, now);
  vol.commit();
  report.added.insert(report.added.end(), {"L/pc-handler", "Devs/DOSDrivers/PC"});
  report.applied = true;
  report.message += "; shared folder PC: added";
}

// Where C:NyxPatch is started: after the line that runs SetPatch, or first when there is none.
std::size_t after_setpatch(const std::string& script) {
  for (std::size_t at = 0; at < script.size();) {
    const auto end = std::min(script.find('\n', at), script.size() - 1) + 1;
    std::string word = script.substr(at, end - at);
    word.erase(0, word.find_first_not_of(" \t"));
    word = word.substr(0, word.find_first_of(" \t\r\n;"));
    word.erase(0, word.find_last_of(":/") + 1);
    for (char& c : word) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (word == "setpatch") return end;
    at = end;
  }
  return 0;
}

// What Workbench 3.1 lacks is added the way SetPatch does it: by a program that runs right after
// SetPatch and leaves its code in memory. Once, also on disks that an earlier version set up.
void add_start_patch(FfsVolume& vol, AaaDiskReport& report) {
  if (!vol.bitmap_valid() || vol.find(kPatchMarker)) return;
  const auto startup = vol.find("S/Startup-Sequence");
  if (!startup || startup.is_dir) return;
  const auto now = amiga_now();
  const bool added = vol.add_file("C/NyxPatch", nyx_patch(), 0, now);
  const auto old = vol.read(startup);
  std::string script(old.begin(), old.end());
  const bool has_it = script.find("C:NyxPatch") != std::string::npos;
  if (!has_it) {
    std::size_t at = after_setpatch(script);
    std::string lines = "If EXISTS C:NyxPatch\n  C:NyxPatch\nEndIf\n";
    if (at && script[at - 1] != '\n') lines = "\n" + lines;
    script.insert(at, lines);
    vol.replace_file(startup, {script.begin(), script.end()}, now);
  }
  const std::string note =
      "GrokToys added the program C:NyxPatch to this disk, and three lines to S:Startup-Sequence\n"
      "that start it after SetPatch. It makes the mouse wheel work in the windows of Workbench.\n"
      "You can delete C:NyxPatch. Delete this file as well to get it again at the next start.\n";
  vol.add_file(kPatchMarker, {note.begin(), note.end()}, 0, now);
  vol.commit();
  if (added) report.added.push_back("C/NyxPatch");
  if (!has_it) report.added.push_back("S/Startup-Sequence");
  report.applied = true;
  report.message += "; NyxPatch (mouse wheel) added after SetPatch";
}

// Repairs for disks above 4 GB in Workbench's own disk programs, and the name of the 68060 in
// C:CPU, on disks that were set up before too. Only files that are exactly what Commodore shipped are changed.
void update_disk_tools(FfsVolume& vol, AaaDiskReport& report) {
  if (!vol.bitmap_valid()) return;
  std::string names;
  for (const char* path : {"Tools/HDToolBox", "System/Format", "C/Info", "C/CPU"}) {
    const auto file = vol.find(path);
    if (!file || file.is_dir) continue;
    const auto patched = patch_disk_tool(vol.read(file));
    if (patched.empty()) continue;
    vol.replace_file(file, patched, file.date);
    names += (names.empty() ? "" : ", ") + file.name;
  }
  if (names.empty()) return;
  vol.commit();
  report.applied = true;
  report.message += "; " + names + " patched";
}

}  // namespace

bool disk_has_workbench_library(const std::string& hdf_path) {
  const int partitions = FfsVolume::partition_count(hdf_path);
  for (int i = 0; i < partitions; ++i) {
    try {
      FfsVolume vol(hdf_path, i);
      if (vol.find("S/Startup-Sequence")) return static_cast<bool>(vol.find("Libs/workbench.library"));
    } catch (const std::exception&) {
    }
  }
  return false;
}

std::string format_new_workbench_partitions(const std::string& hdf_path) {
  std::string names;
  for (const auto& name : format_blank_partitions(hdf_path, amiga_now())) names += (names.empty() ? "" : ", ") + name;
  return names.empty() ? names : "new partition formatted: " + names;
}

AaaDiskReport patch_workbench_disk_for_aaa(const std::string& hdf_path) {
  AaaDiskReport report;
  const int partitions = FfsVolume::partition_count(hdf_path);
  for (int i = 0; i < partitions; ++i) {
    try {
      FfsVolume vol(hdf_path, i);
      if (!vol.find("C/IPrefs") || !vol.find("S/Startup-Sequence")) continue;
      report.workbench = true;
      patch_volume(vol, report);
    } catch (const std::exception& e) {
      if (!report.workbench) continue;  // some other partition, in a format we do not handle
      report.applied = false;
      report.added.clear();
      report.message = std::string("Workbench disk not changed: ") + e.what();
      return report;
    }
    try {
      FfsVolume vol(hdf_path, i);
      add_program(vol, report, kDemoMarker, "AAABoing", "demo", aaa_boing_demo(), aaa_boing_demo_icon());
      add_cdrom(vol, report);
      update_files(vol, report);
    } catch (const std::exception& e) {
      report.message += std::string("; AAABoing demo not added: ") + e.what();
    }
    try {
      FfsVolume vol(hdf_path, i);
      add_pc_share(vol, report);
    } catch (const std::exception& e) {
      report.message += std::string("; shared folder not added: ") + e.what();
    }
    try {
      FfsVolume vol(hdf_path, i);
      add_program(vol, report, kPaintMarker, "NyxPaint", "paint program", nyx_paint(), nyx_paint_icon());
      add_program(vol, report, kPlayMarker, "NyxPlay", "player", nyx_play(), nyx_play_icon());
      if (vol.bitmap_valid() && !vol.find(kModelMarker)) { // an example, in the same commit as the program
        vol.add_file("Nyx3D-Demo.n3d", nyx_3d_demo(), 0, amiga_now());
        vol.add_file("Nyx3D-Demo.n3d.info", nyx_3d_demo_icon(), 0, amiga_now());
      }
      add_program(vol, report, kModelMarker, "Nyx3D", "3D program", nyx_3d(), nyx_3d_icon());
      add_scripts(vol, report);
    } catch (const std::exception& e) {
      report.message += std::string("; NyxPaint, NyxPlay or Nyx3D not added: ") + e.what();
    }
    try {
      FfsVolume vol(hdf_path, i);
      add_start_patch(vol, report);
    } catch (const std::exception& e) {
      report.message += std::string("; NyxPatch not added: ") + e.what();
    }
    try {
      FfsVolume vol(hdf_path, i);
      update_disk_tools(vol, report);
    } catch (const std::exception& e) {
      report.message += std::string("; disk programs not patched: ") + e.what();
    }
    return report;
  }
  report.message = "no Workbench partition found";
  return report;
}

AaaDiskReport add_pc_share_to_disk(const std::string& hdf_path) {
  AaaDiskReport report;
  const int partitions = FfsVolume::partition_count(hdf_path);
  for (int i = 0; i < partitions; ++i) {
    try {
      FfsVolume vol(hdf_path, i);
      if (!vol.find("S/Startup-Sequence")) continue;
      report.workbench = true;
      add_pc_share(vol, report);
      if (report.message.starts_with("; ")) report.message.erase(0, 2);
      break;
    } catch (const std::exception& e) {
      if (report.workbench) report.message = std::string("shared folder not added: ") + e.what();
    }
  }
  return report;
}

}  // namespace a500
