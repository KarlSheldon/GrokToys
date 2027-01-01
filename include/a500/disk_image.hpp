#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace a500 {

enum class AdfKind { Unformatted, Ofs, Ffs };

// 880 KB double-density (hd=false) or 1.76 MB / 1.44M high-density (hd=true) 3.5" floppy image.
// OFS and FFS get an empty formatted volume with boot block, root block, and checksummed bitmap block.
bool create_adf(const std::string& path, AdfKind kind, const std::string& label, bool hd = false);

// size_mb is the whole file. rdb true writes a one-partition Rigid Disk Block
// using OFS (dostype DOS\0) or FFS (DOS\1).
bool create_hdf(const std::string& path, int size_mb, bool rdb, bool ffs, const std::string& label,
                bool bootable = true);
bool create_hdf_sparse(const std::string& path, int size_gb, bool ffs, const std::string& label);

// Ensure the shared 80 MB FFS-formatted secondary hard drive image (disks/work.hdf, mounted as WORK:) exists.
std::string ensure_work_hdf(const std::string& preferred_path = "");

// Copy a host file directly into the root directory of an RDB FFS/OFS hard drive image (e.g. disks/work.hdf -> WORK:).
// Replaces any existing file with the same name and updates the AmigaDOS root hash table and bitmap checksums.
bool copy_file_to_ffs_hdf(const std::string& hdf_path, const std::string& host_file_path,
                          const std::string& amiga_name = "");

struct CdRomTrack {
  int number = 1;
  bool is_data = true;
  uint32_t sector_size = 2048;
  uint32_t data_offset = 0;
  uint32_t lba_start = 0;
  uint32_t lba_count = 0;
  std::vector<uint8_t> data;
};

struct CdRomImage {
  std::vector<CdRomTrack> tracks;
  uint32_t total_sectors = 0;
  std::string volume_id;
  std::string source_path;
  bool valid() const { return total_sectors > 0 && !tracks.empty(); }
  bool read_sector(uint32_t lba, uint8_t* dst2048) const;
};

bool load_cdrom_image(const std::string& path, CdRomImage& out);

struct IsoFileEntry {
  std::string name;
  std::vector<uint8_t> data;
};

bool create_iso9660(const std::string& path, const std::string& volume_id, const std::vector<IsoFileEntry>& files);

struct LhaEntry {
  std::string path;      // Relative Amiga path using '/' separators
  std::string comment;   // Optional Amiga filenote
  bool is_dir = false;
  std::vector<uint8_t> data;
};

// Parse and decompress an Amiga .lha / .lzh archive (-lh0-, -lh1-, -lh4-, -lh5-, -lh6-, -lh7-, -lzs-, -lz5-).
bool extract_lha_archive(const std::vector<uint8_t>& lha_bytes, std::vector<LhaEntry>& out_entries);
bool extract_lha_file(const std::string& lha_path, std::vector<LhaEntry>& out_entries);

// Convert an .lha / .lzh / .lhz archive directly into a mountable AmigaDOS OFS/FFS .adf virtual drive image.
bool create_adf_from_lha(const std::string& lha_path, const std::string& out_adf_path,
                         std::string* out_volume_label = nullptr);

// Wrap raw 680x0 machine code bytes into an AmigaDOS HUNK_HEADER / HUNK_CODE / HUNK_END executable binary.
std::vector<uint8_t> wrap_amiga_hunk_executable(const std::vector<uint8_t>& code_bytes);

// Create a bootable 880 KB AmigaDOS OFS .adf floppy disk image containing assembled 680x0 code
// (as an AmigaDOS Hunk executable, raw .bin, .asm source, and optionally as a direct trackloader bootblock).
bool create_adf_with_assembled_code(const std::string& out_adf_path, const std::string& prog_name,
                                    const std::vector<uint8_t>& code_bytes, const std::string& asm_source,
                                    bool as_bootblock = false);

// Decompress an Amiga .dms (Disk Masher System) disk archive (modes 0..6: NOCOMP, RLE, QUICK, MEDIUM, DEEP, HEAVY1/2)
// into a standard 880 KB (or 1.76 MB HD) .adf disk image.
bool decompress_dms_archive(const std::vector<uint8_t>& dms_bytes, std::vector<uint8_t>& out_adf);
bool convert_dms_to_adf(const std::string& dms_path, const std::string& out_adf_path);

// Create a bootable 20 MB PC MBR + FAT16 hard drive image with FreeDOS and Amiga Janus/Bridgeboard tools pre-installed.
bool create_freedos_20mb_hd(const std::string& out_img_path);

// Build a mountable AmigaOS RDB + FFS hardfile (.hdf) populated from a host Windows directory for host<->Amiga file transfer.
bool create_hdf_from_host_folder(const std::string& folder_path, const std::string& out_hdf_path,
                                 const std::string& vol_label = "HostShared", int size_mb = 20);

// Create a ready-to-run 20 MB Raspberry Pi 3A+ (2GB RAM + BCM43455 WiFi) microSD card image
// with Partition 1 = FAT16/32 Raspberry Pi Boot (bootcode.bin, start.elf, Emu68-pistorm.gz, config.txt, kick.rom, wpa_supplicant.conf)
// and Partition 2 = Type 0x76 Emu68 Amiga RDB hard disk partition (PI0: / PiStormSD:).
bool create_pistorm_rpi_sdcard_img(const std::string& out_img_path);

// ============================================================================
// Catweasel Universal Floppy Controller Multi-Format Disk Image Support
// (Supports all Catweasel Mk1 / Mk2 / Mk3 Flipper / Z-II / Z-II Mk2 / S-Class
// disk formats & file systems as their equivalent disk image files)
// ============================================================================
enum class CatweaselDiskFormat : uint8_t {
  None = 0,
  AmigaDD_880K = 1,          // Amiga 3.5" DD 880 KB (80x2x11x512, Amiga OFS/FFS) - .adf, .dms, .adz
  AmigaHD_1760K = 2,         // Amiga 3.5" HD 1760 KB (80x2x22x512, Amiga OFS/FFS) - .adf, .dms, .adz
  CatweaselExtraDD_1160K = 3,// Catweasel Extra 3.5" DD 1160 KB (80x2x14x512, OFS/FFS) - .adf, .cw
  CatweaselExtraHD_2380K = 4,// Catweasel Extra 3.5" HD 2380 KB (80x2x29x512, OFS/FFS) - .adf, .cw
  MsDos360K_525 = 5,         // MS-DOS 5.25" DD 360 KB (40x2x9x512, PC FAT12) - .img, .ima, .vfd, .flp
  MsDos720K_35 = 6,          // MS-DOS 3.5"/5.25" DD 720 KB (80x2x9x512, PC FAT12) - .img, .ima, .vfd, .flp
  MsDos800K = 7,             // MS-DOS 3.5"/5.25" DD 800 KB (80x2x10x512, PC FAT12) - .img, .ima
  MsDos1200K_525 = 8,        // MS-DOS 5.25" HD 1200 KB (80x2x15x512, PC FAT12) - .img, .ima
  MsDos1440K_35 = 9,         // MS-DOS 3.5" HD 1440 KB (80x2x18x512, PC FAT12) - .img, .ima, .vfd, .flp
  AtariSt720K = 10,          // Atari ST 3.5" DD 720 KB (80x2x9x512, Atari TOS FAT12) - .st, .msa
  AtariSt800K = 11,          // Atari ST 3.5" DD 800 KB (80x2x10x512, Atari TOS FAT12) - .st, .msa
  AtariSt1440K = 12,         // Atari ST 3.5" HD 1440 KB (80x2x18x512, Atari TOS FAT12) - .st, .msa
  Macintosh400K_GCR = 13,    // Apple Macintosh 3.5" GCR 400 KB (80x1x8..12x512, MFS/HFS) - .mac, .dc42, .dsk, .img
  Macintosh800K_GCR = 14,    // Apple Macintosh 3.5" GCR 800 KB (80x2x8..12x512, MFS/HFS) - .mac, .dc42, .dsk, .img
  Macintosh1440K_HFS = 15,   // Apple Macintosh 3.5" MFM 1440 KB (80x2x18x512, HFS/FAT12) - .mac, .dc42, .dsk, .img
  AppleII_140K_DOS33 = 16,   // Apple II 5.25" GCR 140 KB (35x1x16x256, Apple DOS 3.3) - .dsk, .do, .nib
  AppleII_140K_ProDOS = 17,  // Apple II 5.25" GCR 140 KB (35x1x16x256, Apple ProDOS) - .po, .dsk
  Cbm1541_170K_D64 = 18,     // Commodore 1541 5.25" GCR 170 KB (35x1x17..21x256, CBM DOS 2.6) - .d64
  Cbm1571_341K_D71 = 19,     // Commodore 1571 5.25" GCR 341 KB (70x2x17..21x256, CBM DOS 3.0) - .d71
  Cbm1581_800K_D81 = 20,     // Commodore 1581 3.5" MFM 800 KB (80x2x40x256, CBM DOS 10) - .d81
  AmstradCpc_DSK = 21,       // Amstrad CPC / ZX Spectrum +3 3" DSK (40x1..2x9x512, AMSDOS/CP/M) - .dsk
  AcornBbc_SSD_DSD = 22,     // Acorn BBC Micro / Electron 5.25" DFS (40/80x1..2x10x256, Acorn DFS) - .ssd, .dsd
};

struct CatweaselDiskInfo {
  CatweaselDiskFormat format = CatweaselDiskFormat::None;
  std::string source_path;
  std::string format_name;       // e.g. "Commodore 1541 5.25\" GCR 170 KB (.D64)"
  std::string filesystem_name;   // e.g. "CBM DOS 2.6 (1541 BAM & Directory)"
  std::string volume_label;      // e.g. "C64_GAMES"
  std::string dos_driver_name;   // e.g. "CB0: (multidisk.device unit 0, flags 14)"
  uint32_t cylinders = 0;
  uint32_t heads = 0;
  uint32_t sectors_per_track = 0;
  uint32_t sector_bytes = 512;
  uint32_t total_sectors = 0;
  uint32_t raw_image_bytes = 0;
  uint32_t extracted_files = 0;
  uint8_t encoding_type = 0;     // 0=Amiga MFM, 1=IBM/ISO MFM, 2=Commodore GCR, 3=Apple GCR, 4=FM
  uint8_t rpm_mode = 0;          // 0=300 RPM, 1=360 RPM, 2=Variable speed GCR
  uint8_t multidisk_flags = 0;   // multidisk.device MountList Flags value (0=Amiga DD, 1=Amiga HD, 2=PC DD, 3=PC HD, 6=Atari, 8=Mac, 12=Apple II, 14=1541, 15=1571, 16=1581)
  std::vector<uint8_t> linear_sectors;  // Decoded linear sector buffer for Catweasel track/sector hardware FIFO
  std::vector<uint8_t> amiga_adf_image; // Equivalent 880 KB or 1.76 MB AmigaDOS OFS/FFS ADF image with all files & manifest
};

bool build_amiga_ofs_adf_bytes(const std::string& label, const std::vector<LhaEntry>& entries,
                               std::vector<uint8_t>& out_img);

// Inspect an 880 KB OFS/FFS .adf image and repair any broken file/dir parent pointers (+500),
// self-looping hash_chain pointers (+496), unlinked raw text manuals, or missing Disk.info / <Drawer>.info / <File>.info
// icons so all files and drawers are immediately visible on Workbench 1.3, 2.0, 3.0, 3.1, and 3.2.
// Returns true if the image was modified/rebuilt.
bool repair_and_enrich_driver_adf(std::vector<uint8_t>& adf_bytes, const std::string& fallback_label = "");

bool load_catweasel_disk_image(const std::string& path, CatweaselDiskInfo& out);

bool create_sample_catweasel_disk_image(CatweaselDiskFormat fmt, const std::string& out_path);

// Ensure the standard library of sample Catweasel foreign disk images exists in disks/catweasel/.
void ensure_sample_catweasel_disks(const std::string& dir_path = "disks/catweasel");

}  // namespace a500
