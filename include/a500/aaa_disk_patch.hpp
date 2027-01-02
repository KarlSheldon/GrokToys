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
// when they are missing. S/AAA-FirstLaunch records that it ran, so drivers the user
// removes afterwards stay removed. The AAABoing demo and the programs NyxPaint and
// NyxPlay are added in the same way, with S/AAA-BoingDemo, S/AAA-NyxPaint and S/AAA-NyxPlay as their records. At every start it also brings its own files from earlier
// versions up to date, and repairs HDToolBox, Format and Info for large disks. Both only
// touch files that are byte for byte the expected ones.
AaaDiskReport patch_workbench_disk_for_aaa(const std::string& hdf_path);

// Only the PC's shared folder as the volume PC:, for the other Amiga models. Needs a Workbench from 2.1 on.
AaaDiskReport add_pc_share_to_disk(const std::string& hdf_path);

// Whether the boot disk has LIBS:workbench.library, which a Kickstart without it needs.
bool disk_has_workbench_library(const std::string& hdf_path);

// Formats the other partitions of a Workbench disk that have never been used. Returns a message, or nothing.
std::string format_new_workbench_partitions(const std::string& hdf_path);

}  // namespace a500
