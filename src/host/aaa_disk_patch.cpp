#include "a500/aaa_disk_patch.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <exception>

#include "a500/aaa_patch.hpp"
#include "a500/ffs_volume.hpp"

namespace a500 {
namespace {

constexpr const char* kMarker = "S/AAA-FirstLaunch";
constexpr const char* kDemoMarker = "S/AAA-BoingDemo";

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

// An earlier version of the demo that is still as the emulator wrote it becomes the current one.
void update_demo(FfsVolume& vol, AaaDiskReport& report) {
  struct Known {
    uint32_t size;
    uint64_t fnv1a;
  };
  static constexpr Known kEarlier[] = {{108584, 0x01153225903ABD1Full}};  // one backdrop, no music
  const auto file = vol.find("AAABoing");
  for (const Known& known : kEarlier) {
    if (!file || file.is_dir || file.size != known.size) continue;
    uint64_t hash = 0xCBF29CE484222325ull;
    for (const uint8_t b : vol.read(file)) hash = (hash ^ b) * 0x100000001B3ull;
    if (hash != known.fnv1a) continue;
    vol.replace_file(file, aaa_boing_demo(), amiga_now());
    vol.commit();
    report.added.push_back("AAABoing");
    report.applied = true;
    report.message += "; AAABoing demo updated";
    return;
  }
}

// The demo has its own marker, so disks that an earlier version set up get it too.
void add_demo(FfsVolume& vol, AaaDiskReport& report) {
  if (!vol.bitmap_valid()) return;
  if (vol.find(kDemoMarker)) {
    update_demo(vol, report);
    return;
  }
  const auto now = amiga_now();
  std::vector<std::string> added;
  if (vol.add_file("AAABoing", aaa_boing_demo(), 0, now)) added.push_back("AAABoing");
  if (vol.add_file("AAABoing.info", aaa_boing_demo_icon(), 0, now)) added.push_back("AAABoing.info");
  const std::string note =
      "GrokToys added the demo SYS:AAABoing to this disk.\n"
      "You can delete the demo. Delete this file to get it again at the next start.\n";
  vol.add_file(kDemoMarker, {note.begin(), note.end()}, 0, now);
  vol.commit();
  report.added.insert(report.added.end(), added.begin(), added.end());
  report.applied = true;
  report.message += "; AAABoing demo added";
}

}  // namespace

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
      add_demo(vol, report);
    } catch (const std::exception& e) {
      report.message += std::string("; AAABoing demo not added: ") + e.what();
    }
    return report;
  }
  report.message = "no Workbench partition found";
  return report;
}

}  // namespace a500
