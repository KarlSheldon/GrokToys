#pragma once

#include <cstdint>
#include <istream>
#include <string>

namespace a500 {

// A hard disk image that the emulated controllers can read and write in place.
struct HdImage {
  std::string path;
  std::string message;  // what was unpacked, or what is wrong; often empty
  bool failed = false;  // path then names a file that does not exist
};

// A compressed image (.hdz, which is a gzipped .hdf) is unpacked to a working disk beside it,
// "<name>.hdz.unpacked.hdf". The Amiga's changes stay in that disk, and the .hdz is never
// written. "<name>.hdz.unpacked.id" remembers which .hdz it came from: when another one takes
// its place, the working disk is renamed to "<name>.hdz.unpacked.old-1.hdf" and so on.
// Any other image comes back as it is.
HdImage open_hd_image(const std::string& path);

// The working disk that open_hd_image would use for this path, without unpacking anything:
// the path itself for other images, and empty when a new working disk would be unpacked.
std::string current_hd_image(const std::string& path);

// Rename the working disk of an .hdz, so that the next open_hd_image unpacks a fresh one.
// Returns the file name it has now, or nothing when that failed.
std::string set_aside_hd_image(const std::string& path);

// Whether open_hd_image made this path.
bool is_unpacked_hd_image(const std::string& path);

// Let the zeros of a file take no space. Returns false where the file system cannot do that.
bool allow_holes(const std::string& path);

// The size of the whole disk according to its Rigid Disk Block, or 0 without one.
uint64_t rdb_disk_bytes(std::istream& in);

}  // namespace a500
