#pragma once

#include <string>
#include <vector>

namespace a500 {

struct AaaDiskReport {
  bool workbench = false;          // a Workbench volume was found
  bool applied = false;            // files were added now
  std::vector<std::string> added;  // Amiga paths of the files added
  std::string message;
};

// First-launch setup of a Workbench 3.x hard disk image for the native screen
// modes: enables the monitor drivers that Workbench ships in Storage/Monitors
// by copying them to Devs/Monitors, and adds 68060.library and the AAA tools
// when they are missing. It only adds files. S/AAA-FirstLaunch records that it
// ran, so drivers the user removes afterwards stay removed. The AAABoing demo is
// added in the same way, with S/AAA-BoingDemo as its record.
AaaDiskReport patch_workbench_disk_for_aaa(const std::string& hdf_path);

}  // namespace a500
