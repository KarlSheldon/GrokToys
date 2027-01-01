#include "a500/disk_image.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>
#endif

namespace a500 {
namespace {

std::string to_lower_ascii(std::string s) {
  for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  return s;
}

std::string to_upper_ascii(std::string s) {
  for (char& ch : s) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
  return s;
}

std::string trim_right_spaces(std::string s) {
  while (!s.empty() && (static_cast<unsigned char>(s.back()) <= 0x20)) s.pop_back();
  return s;
}

bool read_all_bytes(const std::string& path, std::vector<uint8_t>& out) {
  std::ifstream f(path, std::ios::binary | std::ios::ate);
  if (!f) return false;
  auto sz = f.tellg();
  if (sz <= 0) return false;
  out.resize(static_cast<size_t>(sz));
  f.seekg(0, std::ios::beg);
  return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), sz));
}

// As above for a file to be copied to an Amiga disk, which may be empty.
bool read_host_file(const std::string& path, std::vector<uint8_t>& out) {
  std::error_code ec;
  if (std::filesystem::is_regular_file(path, ec) && std::filesystem::file_size(path, ec) == 0 && !ec) {
    out.clear();
    return true;
  }
  return read_all_bytes(path, out);
}

bool has_cd_sync(const uint8_t* p) {
  static constexpr uint8_t kSync[12] = {0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};
  return std::memcmp(p, kSync, 12) == 0;
}

void put_le16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
}

void put_be16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v >> 8);
  p[1] = static_cast<uint8_t>(v);
}

void put_both16(uint8_t* p, uint16_t v) {
  put_le16(p, v);
  put_be16(p + 2, v);
}

void put_le32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
  p[2] = static_cast<uint8_t>(v >> 16);
  p[3] = static_cast<uint8_t>(v >> 24);
}

void put_be32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v >> 24);
  p[1] = static_cast<uint8_t>(v >> 16);
  p[2] = static_cast<uint8_t>(v >> 8);
  p[3] = static_cast<uint8_t>(v);
}

void put_both32(uint8_t* p, uint32_t v) {
  put_le32(p, v);
  put_be32(p + 4, v);
}

uint32_t write_iso_dir_record(uint8_t* dst, const std::string& id, uint32_t extent,
                              uint32_t data_len, uint8_t flags) {
  const uint8_t id_len = static_cast<uint8_t>(id.empty() ? 1 : id.size());
  uint8_t rec_len = static_cast<uint8_t>(33 + id_len);
  if (rec_len & 1u) ++rec_len;
  if (!dst) return rec_len;
  std::memset(dst, 0, rec_len);
  dst[0] = rec_len;
  put_both32(dst + 2, extent);
  put_both32(dst + 10, data_len);
  dst[18] = 126;  // Year 2026 - 1900
  dst[19] = 1;
  dst[20] = 1;
  dst[25] = flags;
  put_both16(dst + 28, 1);
  dst[32] = id_len;
  std::memcpy(dst + 33, id.data(), id_len);
  return rec_len;
}

bool parse_msf(const std::string& tok, uint32_t& frames_out) {
  int mm = 0, ss = 0, ff = 0;
  char c1 = 0, c2 = 0;
  std::istringstream iss(tok);
  if (!(iss >> mm >> c1 >> ss >> c2 >> ff) || c1 != ':' || c2 != ':') return false;
  if (mm < 0 || ss < 0 || ss >= 60 || ff < 0 || ff >= 75) return false;
  frames_out = static_cast<uint32_t>((mm * 60 + ss) * 75 + ff);
  return true;
}

uint32_t bsum(const uint32_t* w, int n) {
  uint32_t s = 0;
  for (int i = 0; i < n; ++i) s += w[i];
  return static_cast<uint32_t>(0u - s);
}

void put_long(std::vector<uint8_t>& b, int off, uint32_t v) {
  b[off] = static_cast<uint8_t>(v >> 24);
  b[off + 1] = static_cast<uint8_t>(v >> 16);
  b[off + 2] = static_cast<uint8_t>(v >> 8);
  b[off + 3] = static_cast<uint8_t>(v);
}

uint32_t get_long(const std::vector<uint8_t>& b, int off) {
  return (uint32_t)b[off] << 24 | (uint32_t)b[off + 1] << 16 | (uint32_t)b[off + 2] << 8 | b[off + 3];
}

void boot_block(std::vector<uint8_t>& img, int off, uint32_t dostype, uint32_t root_blk = 880u) {
  static constexpr uint8_t kStdBootCode[] = {
      0x43, 0xFA, 0x00, 0x3E, 0x70, 0x25, 0x4E, 0xAE, 0xFD, 0xD8, 0x4A, 0x80, 0x67, 0x0C, 0x22, 0x40,
      0x08, 0xE9, 0x00, 0x06, 0x00, 0x22, 0x70, 0x00, 0x4E, 0x75, 0x70, 0xFF, 0x4E, 0x75, 0x64, 0x6F,
      0x73, 0x2E, 0x6C, 0x69, 0x62, 0x72, 0x61, 0x72, 0x79, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x65, 0x78,
      0x70, 0x61, 0x6E, 0x73, 0x69, 0x6F, 0x6E, 0x2E, 0x6C, 0x69, 0x62, 0x72, 0x61, 0x72, 0x79, 0x00,
  };
  std::fill(img.begin() + off, img.begin() + off + 1024, 0);
  put_long(img, off, dostype);
  put_long(img, off + 8, root_blk);
  std::memcpy(img.data() + off + 12, kStdBootCode, sizeof(kStdBootCode));
  uint32_t words[256] = {};
  for (int i = 0; i < 256; ++i) words[i] = get_long(img, off + i * 4);
  words[1] = 0;
  uint32_t acc = 0;
  for (int i = 0; i < 256; ++i) {
    uint64_t nxt = static_cast<uint64_t>(acc) + words[i];
    if (nxt > 0xFFFFFFFFull) nxt = (nxt & 0xFFFFFFFFull) + 1ull;
    acc = static_cast<uint32_t>(nxt);
  }
  words[1] = ~acc;
  for (int i = 0; i < 256; ++i) put_long(img, off + i * 4, words[i]);
}

void write_name(std::vector<uint8_t>& blk, int off, const std::string& label) {
  std::string n = label.empty() ? "Empty" : label;
  if (n.size() > 30) n.resize(30);
  blk[off] = static_cast<uint8_t>(n.size());
  for (size_t i = 0; i < n.size(); ++i) blk[off + 1 + i] = static_cast<uint8_t>(n[i]);
}

bool save(const std::string& path, const std::vector<uint8_t>& img) {
  std::ofstream o(path, std::ios::binary);
  if (!o) return false;
  o.write(reinterpret_cast<const char*>(img.data()), static_cast<std::streamsize>(img.size()));
  return static_cast<bool>(o);
}

}  // namespace

bool create_adf(const std::string& path, AdfKind kind, const std::string& label, bool hd) {
  const int sectors_per_track = hd ? 22 : 11;
  const int total_blocks = 80 * 2 * sectors_per_track;  // 1760 (DD 880 KB) or 3520 (HD 1.76 MB)
  const int kBytes = total_blocks * 512;
  std::vector<uint8_t> img(static_cast<size_t>(kBytes), 0);
  if (kind == AdfKind::Unformatted) return save(path, img);
  uint32_t dostype = kind == AdfKind::Ffs ? 0x444F5301u : 0x444F5300u;
  const int kRoot = total_blocks / 2;  // 880 (DD) or 1760 (HD)
  const int kBmBlk = kRoot + 1;        // 881 (DD) or 1761 (HD)
  boot_block(img, 0, dostype, static_cast<uint32_t>(kRoot));

  std::vector<uint8_t> root(512, 0);
  put_long(root, 0, 2);
  put_long(root, 12, 72);
  write_name(root, 432, label.empty() ? "Empty" : label);
  put_long(root, 508, 1);           // ST_ROOT
  put_long(root, 312, 0xFFFFFFFFu); // bitmap valid
  put_long(root, 316, static_cast<uint32_t>(kBmBlk)); // bitmap block pointer
  uint32_t words[128];
  for (int i = 0; i < 128; ++i) words[i] = get_long(root, i * 4);
  words[5] = 0;
  words[5] = bsum(words, 128);
  for (int i = 0; i < 128; ++i) put_long(root, i * 4, words[i]);
  std::copy(root.begin(), root.end(), img.begin() + kRoot * 512);

  // AmigaDOS bitmap block: longword 0 is checksum, longwords 1..127 hold allocation bits for blocks 2..total_blocks-1
  std::vector<uint8_t> bm(512, 0);
  const int total_bits = total_blocks - 2;
  for (int b = 0; b < total_bits; ++b) {
    int lw = 1 + (b / 32);
    int bit = b % 32;
    uint32_t v = get_long(bm, lw * 4);
    v |= (1u << bit);
    put_long(bm, lw * 4, v);
  }
  auto clear_blk_bit = [&](int blk) {
    if (blk < 2 || blk >= total_blocks) return;
    int b = blk - 2;
    int lw = 1 + (b / 32);
    int bit = b % 32;
    uint32_t v = get_long(bm, lw * 4);
    v &= ~(1u << bit);
    put_long(bm, lw * 4, v);
  };
  clear_blk_bit(kRoot);
  clear_blk_bit(kBmBlk);
  uint32_t bw[128];
  for (int i = 0; i < 128; ++i) bw[i] = get_long(bm, i * 4);
  bw[0] = 0;
  bw[0] = bsum(bw, 128);
  for (int i = 0; i < 128; ++i) put_long(bm, i * 4, bw[i]);
  std::copy(bm.begin(), bm.end(), img.begin() + kBmBlk * 512);
  return save(path, img);
}

bool create_hdf(const std::string& path, int size_mb, bool rdb, bool ffs, const std::string& label,
                bool bootable) {
  if (size_mb < 1) size_mb = 1;
  if (size_mb > 2048) size_mb = 2048;
  const uint64_t bytes = static_cast<uint64_t>(size_mb) * 1024u * 1024u;
  std::vector<uint8_t> img(static_cast<size_t>(bytes), 0);
  if (!rdb) return save(path, img);
  constexpr int kHeads = 4;
  constexpr int kSpt = 32;
  const int cyl = static_cast<int>(bytes / (kHeads * kSpt * 512));
  auto put = [&](int block, const uint32_t* w, int n) {
    for (int i = 0; i < n; ++i) put_long(img, block * 512 + i * 4, w[i]);
  };

  // For FFS (DOS\1) RDB volumes, embed Commodore L:FastFileSystem (v34.4) in FSHD (block 2) + LSEG (blocks 3..N)
  // so Kickstart 1.3 (GVP / A2091 / GuruROM) can load DOS\1 directly from RDB while Kickstart 2.0+ uses its ROM v37+ FFS.
  static std::vector<uint8_t> s_ffs_hunk = []() -> std::vector<uint8_t> {
    const char* cands[] = {"disks/wb13_workbench.adf", "../../../disks/wb13_workbench.adf"};
    for (const char* c : cands) {
      std::ifstream f(c, std::ios::binary);
      if (!f) continue;
      std::vector<uint8_t> adf((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
      const size_t nblks = adf.size() / 512u;
      for (size_t b = 0; b < nblks; ++b) {
        const uint8_t* blk = adf.data() + b * 512u;
        if (blk[432] == 14 && std::memcmp(blk + 433, "FastFileSystem", 14) == 0) {
          uint32_t fsize = (static_cast<uint32_t>(blk[324]) << 24) |
                           (static_cast<uint32_t>(blk[325]) << 16) |
                           (static_cast<uint32_t>(blk[326]) << 8) | blk[327];
          uint32_t cur = (static_cast<uint32_t>(blk[16]) << 24) |
                         (static_cast<uint32_t>(blk[17]) << 16) |
                         (static_cast<uint32_t>(blk[18]) << 8) | blk[19];
          std::vector<uint8_t> out;
          out.reserve(fsize);
          int guard = 0;
          while (cur > 0 && cur < nblks && out.size() < fsize && guard++ < 256) {
            const uint8_t* db = adf.data() + static_cast<size_t>(cur) * 512u;
            uint32_t sz = (static_cast<uint32_t>(db[12]) << 24) |
                          (static_cast<uint32_t>(db[13]) << 16) |
                          (static_cast<uint32_t>(db[14]) << 8) | db[15];
            if (sz == 0 || sz > 488u) break;
            size_t take = std::min<size_t>(sz, fsize - out.size());
            out.insert(out.end(), db + 24, db + 24 + take);
            cur = (static_cast<uint32_t>(db[16]) << 24) |
                  (static_cast<uint32_t>(db[17]) << 16) |
                  (static_cast<uint32_t>(db[18]) << 8) | db[19];
          }
          if (out.size() == fsize && fsize >= 4096u) return out;
        }
      }
    }
    return {};
  }();

  int high_rdsk_blk = 1;
  uint32_t fshd_list_blk = 0xFFFFFFFFu;
  if (ffs && !s_ffs_hunk.empty() && img.size() >= 64u * 512u) {
    const size_t total_longs = (s_ffs_hunk.size() + 3u) / 4u;
    const int num_lseg = static_cast<int>((total_longs + 122u) / 123u);
    if (2 + num_lseg < 64) {
      fshd_list_blk = 2u;
      high_rdsk_blk = 2 + num_lseg;
      uint32_t fshd[64] = {};
      fshd[0] = 0x46534844u;        // 'FSHD'
      fshd[1] = 64u;                // fhb_SummedLongs
      fshd[3] = 7u;                 // fhb_HostID
      fshd[4] = 0xFFFFFFFFu;        // fhb_Next
      fshd[8] = 0x444F5301u;        // fhb_DosType = 'DOS\1'
      fshd[9] = (34u << 16) | 4u;   // fhb_Version = 34.4
      fshd[10] = 0x00000180u;       // fhb_PatchFlags: de_SegList | de_GlobalVec
      fshd[15] = 4096u;             // fhb_StackSize
      fshd[16] = 10u;               // fhb_Priority
      fshd[18] = 3u;                // fhb_SegListBlocks (first LSEG at block 3)
      fshd[19] = 0xFFFFFFFFu;       // fhb_GlobalVec = -1
      fshd[2] = bsum(fshd, 64);
      put(2, fshd, 64);

      size_t byte_pos = 0;
      for (int s = 0; s < num_lseg; ++s) {
        const int blk_no = 3 + s;
        const size_t rem_bytes = s_ffs_hunk.size() - byte_pos;
        const int data_longs = static_cast<int>(std::min<size_t>(123u, (rem_bytes + 3u) / 4u));
        uint32_t lseg[128] = {};
        lseg[0] = 0x4C534547u;      // 'LSEG'
        lseg[1] = static_cast<uint32_t>(5 + data_longs);
        lseg[3] = 7u;               // lsb_HostID
        lseg[4] = (s + 1 < num_lseg) ? static_cast<uint32_t>(blk_no + 1) : 0xFFFFFFFFu;
        for (int i = 0; i < data_longs; ++i) {
          uint32_t v = 0;
          for (int b = 0; b < 4; ++b) {
            v = (v << 8) | ((byte_pos < s_ffs_hunk.size()) ? s_ffs_hunk[byte_pos++] : 0u);
          }
          lseg[5 + i] = v;
        }
        lseg[2] = bsum(lseg, static_cast<int>(lseg[1]));
        put(blk_no, lseg, 128);
      }
    }
  }

  uint32_t rdbw[64] = {};
  rdbw[0] = 0x5244534B;
  rdbw[1] = 64;
  rdbw[3] = 7;
  rdbw[4] = 512;
  rdbw[5] = 0x07;  // RDBFF_LAST | RDBFF_LASTLUN | RDBFF_LASTTID
  rdbw[6] = 0xFFFFFFFF;
  rdbw[7] = 1;
  rdbw[8] = fshd_list_blk;
  rdbw[16] = static_cast<uint32_t>(cyl);
  rdbw[17] = kSpt;
  rdbw[18] = kHeads;
  rdbw[32] = 0;
  rdbw[33] = 63;
  rdbw[34] = 2;
  rdbw[35] = static_cast<uint32_t>(cyl - 1);
  rdbw[36] = kHeads * kSpt;
  rdbw[38] = static_cast<uint32_t>(high_rdsk_blk);
  rdbw[2] = bsum(rdbw, 64);
  put(0, rdbw, 64);

  uint32_t part[64] = {};
  part[0] = 0x50415254;
  part[1] = 64;
  part[3] = 7;
  part[4] = 0xFFFFFFFF;
  part[5] = bootable ? 1u : 0u;
  uint8_t raw[512] = {};
  for (int i = 0; i < 16; ++i) {
    raw[i * 4] = static_cast<uint8_t>(part[i] >> 24);
    raw[i * 4 + 1] = static_cast<uint8_t>(part[i] >> 16);
    raw[i * 4 + 2] = static_cast<uint8_t>(part[i] >> 8);
    raw[i * 4 + 3] = static_cast<uint8_t>(part[i]);
  }
  std::string name = label.empty() ? "DH0" : label;
  if (name.size() > 30) name.resize(30);
  raw[36] = static_cast<uint8_t>(name.size());
  for (size_t i = 0; i < name.size(); ++i) raw[37 + i] = static_cast<uint8_t>(name[i]);
  const int low = 2;
  const int high = cyl - 1;
  uint32_t env[17] = {16, 128, 0, kHeads, 1, kSpt, 2, 0, 0, static_cast<uint32_t>(low),
                      static_cast<uint32_t>(high), 20, 0, 0x7FFFFFFE, 0x00FFFFFE, 0,
                      ffs ? 0x444F5301u : 0x444F5300u};
  for (int i = 0; i < 17; ++i) {
    int off = 128 + i * 4;
    raw[off] = static_cast<uint8_t>(env[i] >> 24);
    raw[off + 1] = static_cast<uint8_t>(env[i] >> 16);
    raw[off + 2] = static_cast<uint8_t>(env[i] >> 8);
    raw[off + 3] = static_cast<uint8_t>(env[i]);
  }
  uint32_t pw[64] = {};
  for (int i = 0; i < 64; ++i)
    pw[i] = (uint32_t)raw[i * 4] << 24 | (uint32_t)raw[i * 4 + 1] << 16 | (uint32_t)raw[i * 4 + 2] << 8 |
            raw[i * 4 + 3];
  pw[2] = bsum(pw, 64);
  for (int i = 0; i < 64; ++i) put_long(img, 512 + i * 4, pw[i]);

  // Also format the partition (cylinders low..high) with a Boot Block, Root Block, and Bitmap.
  const int part_start_blk = low * kHeads * kSpt;
  const int part_blocks = (high - low + 1) * kHeads * kSpt;
  if (part_blocks >= 16) {
    uint32_t dostype = ffs ? 0x444F5301u : 0x444F5300u;
    const int root_rel = (part_blocks - 1 + 2) / 2;
    boot_block(img, part_start_blk * 512, dostype, static_cast<uint32_t>(root_rel));
    const int bm_bits = part_blocks - 2;
    const int bm_pages = (bm_bits + 4063) / 4064;
    const int root_bm_pages = std::min(25, bm_pages);
    const int bm_ext_blk = (bm_pages > 25) ? (root_rel + 1 + bm_pages) : 0;
    std::vector<uint8_t> root(512, 0);
    put_long(root, 0, 2);
    put_long(root, 12, 72);
    put_long(root, 420, 6200);   // r_days (AmigaDOS date)
    put_long(root, 424, 720);    // r_mins
    put_long(root, 428, 0);      // r_ticks
    write_name(root, 432, name);
    put_long(root, 472, 6200);   // v_days (last disk alteration)
    put_long(root, 476, 720);    // v_mins
    put_long(root, 480, 0);      // v_ticks
    put_long(root, 484, 6200);   // c_days (volume creation date)
    put_long(root, 488, 720);    // c_mins
    put_long(root, 492, 0);      // c_ticks
    put_long(root, 508, 1);      // ST_ROOT
    put_long(root, 312, 0xFFFFFFFFu);
    for (int p = 0; p < root_bm_pages; ++p) {
      put_long(root, 316 + p * 4, static_cast<uint32_t>(root_rel + 1 + p));
    }
    if (bm_ext_blk > 0) {
      put_long(root, 416, static_cast<uint32_t>(bm_ext_blk));
      std::vector<uint8_t> ext(512, 0);
      for (int p = 25; p < bm_pages && (p - 25) < 127; ++p) {
        put_long(ext, (p - 25) * 4, static_cast<uint32_t>(root_rel + 1 + p));
      }
      std::copy(ext.begin(), ext.end(), img.begin() + (part_start_blk + bm_ext_blk) * 512);
    }
    uint32_t rw[128];
    for (int i = 0; i < 128; ++i) rw[i] = get_long(root, i * 4);
    rw[5] = 0;
    rw[5] = bsum(rw, 128);
    for (int i = 0; i < 128; ++i) put_long(root, i * 4, rw[i]);
    std::copy(root.begin(), root.end(), img.begin() + (part_start_blk + root_rel) * 512);

    std::vector<std::vector<uint8_t>> bms(bm_pages, std::vector<uint8_t>(512, 0xFF));
    auto clear_bit = [&](int rel_blk) {
      if (rel_blk < 2) return;
      int bit_idx = rel_blk - 2;
      int page = bit_idx / 4064;
      int rem = bit_idx % 4064;
      int lw = 1 + (rem / 32);
      int bit = rem % 32;
      if (page < bm_pages) {
        uint32_t v = get_long(bms[page], lw * 4);
        v &= ~(1u << bit);
        put_long(bms[page], lw * 4, v);
      }
    };
    clear_bit(root_rel);
    for (int p = 0; p < bm_pages; ++p) clear_bit(root_rel + 1 + p);
    if (bm_ext_blk > 0) clear_bit(bm_ext_blk);
    for (int b = bm_bits; b < bm_pages * 4064; ++b) {
      clear_bit(b + 2);
    }
    for (int p = 0; p < bm_pages; ++p) {
      uint32_t bw[128];
      for (int i = 0; i < 128; ++i) bw[i] = get_long(bms[p], i * 4);
      bw[0] = 0;
      bw[0] = bsum(bw, 128);
      for (int i = 0; i < 128; ++i) put_long(bms[p], i * 4, bw[i]);
      std::copy(bms[p].begin(), bms[p].end(), img.begin() + (part_start_blk + root_rel + 1 + p) * 512);
    }
  }
  return save(path, img);
}

std::string ensure_work_hdf(const std::string& preferred_path) {
  namespace fs = std::filesystem;
  std::error_code ec;
  fs::path target = preferred_path.empty() ? fs::path("disks/work.hdf") : fs::path(preferred_path);
  if (preferred_path.empty() && !fs::exists("disks", ec) && fs::exists("../../../disks", ec)) {
    target = fs::path("../../../disks/work.hdf");
  }
  constexpr uint64_t kWorkBytes = 80ull * 1024ull * 1024ull;
  bool valid = false;
  if (fs::exists(target, ec) && fs::file_size(target, ec) == kWorkBytes) {
    std::ifstream in(target, std::ios::binary);
    uint8_t hdr[1536] = {};
    if (in && in.read(reinterpret_cast<char*>(hdr), sizeof(hdr))) {
      if (std::memcmp(hdr, "RDSK", 4) == 0 &&
          std::memcmp(hdr + 512, "PART", 4) == 0 &&
          hdr[512 + 36] == 4 && std::memcmp(hdr + 512 + 37, "WORK", 4) == 0 &&
          std::memcmp(hdr + 512 + 128 + 16 * 4, "DOS\x01", 4) == 0 &&
          std::memcmp(hdr + 1024, "FSHD", 4) == 0) {
        valid = true;
      }
    }
  }
  if (!valid) {
    if (target.has_parent_path()) {
      fs::create_directories(target.parent_path(), ec);
    }
    create_hdf(target.string(), 80, true, true, "WORK", false);
    fs::path backup_dir = target.has_parent_path() ? (target.parent_path().parent_path() / "backups") : fs::path("backups");
    if (fs::exists(backup_dir, ec)) {
      fs::copy_file(target, backup_dir / "work.hdf", fs::copy_options::overwrite_existing, ec);
    }
  }
  return target.string();
}

bool copy_file_to_ffs_hdf(const std::string& hdf_path, const std::string& host_file_path,
                          const std::string& amiga_name) {
  std::vector<uint8_t> fdata;
  if (!read_host_file(host_file_path, fdata)) return false;

  std::string fname = amiga_name;
  if (fname.empty()) {
    fname = std::filesystem::path(host_file_path).filename().string();
  }
  for (char& c : fname) {
    if (c == ':' || c == '/' || c == '\\' || static_cast<unsigned char>(c) < 32) c = '_';
  }
  if (fname.empty()) fname = "file.lha";
  if (fname.size() > 30) fname.resize(30);

  std::fstream f(hdf_path, std::ios::in | std::ios::out | std::ios::binary);
  if (!f) return false;

  auto read_blk = [&](uint64_t lba, std::vector<uint8_t>& blk) -> bool {
    blk.assign(512, 0);
    f.clear();
    f.seekg(static_cast<std::streamoff>(lba * 512ull), std::ios::beg);
    f.read(reinterpret_cast<char*>(blk.data()), 512);
    return f.gcount() == 512;
  };
  auto write_blk = [&](uint64_t lba, const std::vector<uint8_t>& blk) -> bool {
    f.clear();
    f.seekp(static_cast<std::streamoff>(lba * 512ull), std::ios::beg);
    f.write(reinterpret_cast<const char*>(blk.data()), 512);
    return f.good();
  };
  auto amiga_hash = [](const std::string& s) -> int {
    uint32_t h = static_cast<uint32_t>(s.size());
    for (unsigned char c : s) {
      unsigned char u = (c >= 'a' && c <= 'z') ? static_cast<unsigned char>(c - 32) : c;
      h = ((h * 13u) + u) & 0x7FFu;
    }
    return static_cast<int>(h % 72u);
  };
  auto cksum_header = [](std::vector<uint8_t>& blk) {
    uint32_t w[128]{};
    for (int i = 0; i < 128; ++i) w[i] = get_long(blk, i * 4);
    w[5] = 0;
    w[5] = bsum(w, 128);
    for (int i = 0; i < 128; ++i) put_long(blk, i * 4, w[i]);
  };
  auto cksum_bm = [](std::vector<uint8_t>& blk) {
    uint32_t w[128]{};
    for (int i = 0; i < 128; ++i) w[i] = get_long(blk, i * 4);
    w[0] = 0;
    w[0] = bsum(w, 128);
    for (int i = 0; i < 128; ++i) put_long(blk, i * 4, w[i]);
  };

  std::vector<uint8_t> rdb, part;
  if (!read_blk(0, rdb) || std::memcmp(rdb.data(), "RDSK", 4) != 0) return false;
  uint32_t pblk = get_long(rdb, 28);
  if (pblk == 0xFFFFFFFFu || !read_blk(pblk, part) || std::memcmp(part.data(), "PART", 4) != 0) return false;

  uint32_t heads = get_long(part, 128 + 3 * 4);
  uint32_t spt = get_long(part, 128 + 5 * 4);
  uint32_t res = get_long(part, 128 + 6 * 4);
  uint32_t low = get_long(part, 128 + 9 * 4);
  uint32_t high = get_long(part, 128 + 10 * 4);
  uint32_t dostype = get_long(part, 128 + 16 * 4);
  if (heads == 0 || spt == 0 || high < low) return false;

  const uint64_t part_start = static_cast<uint64_t>(low) * heads * spt;
  const uint32_t part_blocks = (high - low + 1u) * heads * spt;
  const uint32_t root_rel = (part_blocks - 1u + res) / 2u;
  const bool is_ffs = (dostype & 1u) != 0;
  const size_t data_per_blk = is_ffs ? 512u : 488u;

  std::vector<uint8_t> root;
  if (!read_blk(part_start + root_rel, root) || get_long(root, 0) != 2u || get_long(root, 508) != 1u) {
    return false;
  }

  // Gather all bitmap blocks (25 in root + bm_ext chain)
  std::vector<uint32_t> bm_blks;
  for (int i = 0; i < 25; ++i) {
    uint32_t b = get_long(root, 316 + i * 4);
    if (b != 0) bm_blks.push_back(b);
  }
  uint32_t ext_b = get_long(root, 416);
  int ext_guard = 0;
  while (ext_b != 0 && ext_b < part_blocks && ext_guard++ < 64) {
    std::vector<uint8_t> eb;
    if (!read_blk(part_start + ext_b, eb)) break;
    for (int i = 0; i < 127; ++i) {
      uint32_t b = get_long(eb, i * 4);
      if (b != 0) bm_blks.push_back(b);
    }
    ext_b = get_long(eb, 127 * 4);
  }
  if (bm_blks.empty()) return false;

  std::vector<std::vector<uint8_t>> bms(bm_blks.size());
  std::vector<bool> bm_dirty(bm_blks.size(), false);
  for (size_t i = 0; i < bm_blks.size(); ++i) {
    if (!read_blk(part_start + bm_blks[i], bms[i])) return false;
  }

  auto set_bit_free = [&](uint32_t rel_blk, bool is_free) {
    if (rel_blk < 2u || rel_blk >= part_blocks) return;
    uint32_t bit_idx = rel_blk - 2u;
    size_t page = bit_idx / 4064u;
    uint32_t rem = bit_idx % 4064u;
    int lw = 1 + static_cast<int>(rem / 32u);
    int bit = static_cast<int>(rem % 32u);
    if (page < bms.size()) {
      uint32_t v = get_long(bms[page], lw * 4);
      if (is_free) v |= (1u << bit);
      else v &= ~(1u << bit);
      put_long(bms[page], lw * 4, v);
      bm_dirty[page] = true;
    }
  };
  auto alloc_block = [&]() -> uint32_t {
    for (size_t page = 0; page < bms.size(); ++page) {
      for (int lw = 1; lw < 128; ++lw) {
        uint32_t v = get_long(bms[page], lw * 4);
        if (v != 0) {
          for (int bit = 0; bit < 32; ++bit) {
            if ((v & (1u << bit)) != 0) {
              uint32_t rel = 2u + static_cast<uint32_t>(page) * 4064u + static_cast<uint32_t>((lw - 1) * 32 + bit);
              if (rel < part_blocks) {
                v &= ~(1u << bit);
                put_long(bms[page], lw * 4, v);
                bm_dirty[page] = true;
                return rel;
              }
            }
          }
        }
      }
    }
    return 0u;
  };

  // If a file with the same name already exists in root, unlink it and free its blocks
  const int h = amiga_hash(fname);
  const std::string target_low = to_lower_ascii(fname);
  uint32_t prev_blk = 0;
  uint32_t cur_blk = get_long(root, 24 + h * 4);
  int guard = 0;
  while (cur_blk != 0 && cur_blk < part_blocks && guard++ < 512) {
    std::vector<uint8_t> eb;
    if (!read_blk(part_start + cur_blk, eb)) break;
    uint32_t next_blk = get_long(eb, 496);
    uint8_t nl = eb[432];
    std::string nm(reinterpret_cast<const char*>(eb.data() + 433), std::min<int>(nl, 30));
    if (to_lower_ascii(nm) == target_low && get_long(eb, 508) == 0xFFFFFFFDu) {
      // Unlink from hash chain
      if (prev_blk == 0) {
        put_long(root, 24 + h * 4, next_blk);
      } else {
        std::vector<uint8_t> pb;
        if (read_blk(part_start + prev_blk, pb)) {
          put_long(pb, 496, next_blk);
          cksum_header(pb);
          write_blk(part_start + prev_blk, pb);
        }
      }
      // Free its data blocks + extension blocks + header block
      uint32_t hseq = get_long(eb, 8);
      for (uint32_t i = 0; i < std::min<uint32_t>(hseq, 72u); ++i) {
        set_bit_free(get_long(eb, 24 + static_cast<int>(71 - i) * 4), true);
      }
      uint32_t eblk = get_long(eb, 504);
      int eguard = 0;
      while (eblk != 0 && eblk < part_blocks && eguard++ < 4096) {
        std::vector<uint8_t> ex;
        if (!read_blk(part_start + eblk, ex)) break;
        uint32_t eseq = get_long(ex, 8);
        for (uint32_t i = 0; i < std::min<uint32_t>(eseq, 72u); ++i) {
          set_bit_free(get_long(ex, 24 + static_cast<int>(71 - i) * 4), true);
        }
        uint32_t next_ex = get_long(ex, 504);
        set_bit_free(eblk, true);
        eblk = next_ex;
      }
      set_bit_free(cur_blk, true);
      break;
    }
    prev_blk = cur_blk;
    cur_blk = next_blk;
  }

  // Allocate header, data, and extension blocks
  uint32_t fhdr = alloc_block();
  if (fhdr == 0) return false;
  const size_t num_data = fdata.empty() ? 0u : ((fdata.size() + data_per_blk - 1u) / data_per_blk);
  const size_t num_ext = (num_data > 72u) ? ((num_data - 72u + 71u) / 72u) : 0u;

  std::vector<uint32_t> dblocks;
  dblocks.reserve(num_data);
  for (size_t i = 0; i < num_data; ++i) {
    uint32_t db = alloc_block();
    if (db == 0) return false;
    dblocks.push_back(db);
  }
  std::vector<uint32_t> ext_blocks;
  ext_blocks.reserve(num_ext);
  for (size_t i = 0; i < num_ext; ++i) {
    uint32_t eb = alloc_block();
    if (eb == 0) return false;
    ext_blocks.push_back(eb);
  }

  // Write data blocks
  for (size_t i = 0; i < dblocks.size(); ++i) {
    size_t off = i * data_per_blk;
    size_t len = std::min(data_per_blk, fdata.size() - off);
    std::vector<uint8_t> db(512, 0);
    if (is_ffs) {
      std::memcpy(db.data(), fdata.data() + off, len);
    } else {
      put_long(db, 0, 8u);
      put_long(db, 4, fhdr);
      put_long(db, 8, static_cast<uint32_t>(i + 1));
      put_long(db, 12, static_cast<uint32_t>(len));
      put_long(db, 16, (i + 1 < dblocks.size()) ? dblocks[i + 1] : 0u);
      std::memcpy(db.data() + 24, fdata.data() + off, len);
      cksum_header(db);
    }
    if (!write_blk(part_start + dblocks[i], db)) return false;
  }

  // Write file extension blocks
  for (size_t e = 0; e < ext_blocks.size(); ++e) {
    std::vector<uint8_t> ex(512, 0);
    size_t start_i = 72u + e * 72u;
    size_t cnt = std::min<size_t>(72u, dblocks.size() - start_i);
    put_long(ex, 0, 16u);  // T_LIST
    put_long(ex, 4, ext_blocks[e]);
    put_long(ex, 8, static_cast<uint32_t>(cnt));
    for (size_t i = 0; i < cnt; ++i) {
      put_long(ex, 24 + static_cast<int>(71 - i) * 4, dblocks[start_i + i]);
    }
    put_long(ex, 504, (e + 1 < ext_blocks.size()) ? ext_blocks[e + 1] : 0u);
    put_long(ex, 500, fhdr);
    put_long(ex, 508, 0xFFFFFFFDu);  // ST_FILE
    cksum_header(ex);
    if (!write_blk(part_start + ext_blocks[e], ex)) return false;
  }

  // Write file header block and link into root hash bucket
  uint32_t old_head = get_long(root, 24 + h * 4);
  std::vector<uint8_t> hdr(512, 0);
  put_long(hdr, 0, 2u);  // T_HEADER
  put_long(hdr, 4, fhdr);
  size_t hdr_cnt = std::min<size_t>(72u, dblocks.size());
  put_long(hdr, 8, static_cast<uint32_t>(hdr_cnt));
  put_long(hdr, 16, dblocks.empty() ? 0u : dblocks[0]);
  for (size_t i = 0; i < hdr_cnt; ++i) {
    put_long(hdr, 24 + static_cast<int>(71 - i) * 4, dblocks[i]);
  }
  put_long(hdr, 324, static_cast<uint32_t>(fdata.size()));
  put_long(hdr, 420, 6200u);
  put_long(hdr, 424, 720u);
  write_name(hdr, 432, fname);
  put_long(hdr, 504, ext_blocks.empty() ? 0u : ext_blocks[0]);
  put_long(hdr, 496, old_head);
  put_long(hdr, 500, root_rel);
  put_long(hdr, 508, 0xFFFFFFFDu);  // ST_FILE
  cksum_header(hdr);
  if (!write_blk(part_start + fhdr, hdr)) return false;

  // Update root block hash bucket, alteration timestamp, and checksum
  put_long(root, 24 + h * 4, fhdr);
  put_long(root, 424, get_long(root, 424) + 1u);  // bump r_mins
  cksum_header(root);
  if (!write_blk(part_start + root_rel, root)) return false;

  // Write back dirty bitmap pages with updated checksums
  for (size_t i = 0; i < bms.size(); ++i) {
    if (bm_dirty[i]) {
      cksum_bm(bms[i]);
      if (!write_blk(part_start + bm_blks[i], bms[i])) return false;
    }
  }
  f.flush();
  return f.good();
}

bool CdRomImage::read_sector(uint32_t lba, uint8_t* dst2048) const {
  if (!dst2048) return false;
  for (const auto& tr : tracks) {
    if (lba >= tr.lba_start && lba < tr.lba_start + tr.lba_count) {
      if (!tr.is_data || tr.sector_size == 0) {
        std::memset(dst2048, 0, 2048);
        return false;
      }
      const size_t sec_idx = static_cast<size_t>(lba - tr.lba_start);
      const size_t raw_off = sec_idx * tr.sector_size;
      if (raw_off + tr.sector_size > tr.data.size()) return false;
      uint32_t doff = tr.data_offset;
      if (tr.sector_size == 2352u && raw_off + 24u <= tr.data.size()) {
        const uint8_t mode = tr.data[raw_off + 15u];
        if (mode == 2u) doff = 24u;
        else if (mode == 1u) doff = 16u;
      }
      if (raw_off + doff + 2048u > tr.data.size()) return false;
      std::memcpy(dst2048, tr.data.data() + raw_off + doff, 2048u);
      return true;
    }
  }
  return false;
}

namespace {

std::string extract_iso_volume_id(const CdRomImage& img) {
  uint8_t sec[2048];
  if (img.read_sector(16u, sec) && sec[0] == 1u && std::memcmp(sec + 1, "CD001", 5) == 0) {
    std::string id(reinterpret_cast<const char*>(sec + 40), 32);
    return trim_right_spaces(id);
  }
  return {};
}

bool load_raw_disc_file(const std::string& path, CdRomImage& out) {
  std::vector<uint8_t> raw;
  if (!read_all_bytes(path, raw) || raw.size() < 2048u) return false;

  uint32_t sector_size = 2048u;
  uint32_t data_offset = 0u;
  const bool has_pvd_2048 =
      raw.size() >= 17u * 2048u && raw[16u * 2048u] == 1u && std::memcmp(&raw[16u * 2048u + 1u], "CD001", 5) == 0;
  if (!has_pvd_2048 && (raw.size() % 2352u) == 0 && has_cd_sync(raw.data())) {
    sector_size = 2352u;
    data_offset = (raw[15] == 2u) ? 24u : 16u;
  } else if ((raw.size() % 2048u) != 0 && (raw.size() % 2352u) == 0) {
    sector_size = 2352u;
    data_offset = (raw[15] == 2u) ? 24u : 16u;
  }

  const uint32_t count = static_cast<uint32_t>(raw.size() / sector_size);
  if (count == 0u) return false;

  CdRomTrack tr;
  tr.number = 1;
  tr.is_data = true;
  tr.sector_size = sector_size;
  tr.data_offset = data_offset;
  tr.lba_start = 0;
  tr.lba_count = count;
  tr.data = std::move(raw);

  out.tracks.clear();
  out.tracks.push_back(std::move(tr));
  out.total_sectors = count;
  out.source_path = path;
  out.volume_id = extract_iso_volume_id(out);
  return true;
}

bool load_cue_disc_file(const std::string& cue_path, CdRomImage& out) {
  std::ifstream f(cue_path);
  if (!f) return false;

  struct CueTrackSpec {
    std::filesystem::path file_path;
    int number = 1;
    bool is_data = true;
    uint32_t sector_size = 2352;
    uint32_t data_offset = 16;
    bool has_idx00 = false;
    uint32_t idx00_frame = 0;
    bool has_idx01 = false;
    uint32_t idx01_frame = 0;
  };

  const std::filesystem::path base_dir = std::filesystem::path(cue_path).parent_path();
  std::filesystem::path cur_file;
  std::vector<CueTrackSpec> specs;

  std::string line;
  while (std::getline(f, line)) {
    std::istringstream iss(line);
    std::string cmd;
    if (!(iss >> cmd)) continue;
    cmd = to_upper_ascii(cmd);
    if (cmd == "FILE") {
      std::string rest;
      std::getline(iss, rest);
      size_t q1 = rest.find('"');
      std::string fname;
      if (q1 != std::string::npos) {
        size_t q2 = rest.find('"', q1 + 1);
        if (q2 != std::string::npos) fname = rest.substr(q1 + 1, q2 - q1 - 1);
      } else {
        std::istringstream r2(rest);
        r2 >> fname;
      }
      if (!fname.empty()) {
        std::filesystem::path fp(fname);
        cur_file = fp.is_absolute() ? fp : (base_dir / fp);
      }
    } else if (cmd == "TRACK") {
      int num = 0;
      std::string mode;
      if (!(iss >> num >> mode)) continue;
      mode = to_upper_ascii(mode);
      CueTrackSpec spec;
      spec.file_path = cur_file;
      spec.number = num;
      if (mode == "MODE1/2048") {
        spec.is_data = true;
        spec.sector_size = 2048;
        spec.data_offset = 0;
      } else if (mode == "MODE1/2352") {
        spec.is_data = true;
        spec.sector_size = 2352;
        spec.data_offset = 16;
      } else if (mode.rfind("MODE2/", 0) == 0) {
        spec.is_data = true;
        spec.sector_size = 2352;
        spec.data_offset = 24;
      } else if (mode == "AUDIO") {
        spec.is_data = false;
        spec.sector_size = 2352;
        spec.data_offset = 0;
      } else {
        continue;
      }
      specs.push_back(std::move(spec));
    } else if (cmd == "INDEX" && !specs.empty()) {
      int idx_num = -1;
      std::string msf;
      if (!(iss >> idx_num >> msf)) continue;
      uint32_t fr = 0;
      if (!parse_msf(msf, fr)) continue;
      if (idx_num == 0) {
        specs.back().has_idx00 = true;
        specs.back().idx00_frame = fr;
      } else if (idx_num == 1) {
        specs.back().has_idx01 = true;
        specs.back().idx01_frame = fr;
      }
    }
  }

  if (specs.empty()) return false;

  out.tracks.clear();
  out.total_sectors = 0;
  std::filesystem::path cached_path;
  std::vector<uint8_t> cached_bytes;

  for (size_t i = 0; i < specs.size(); ++i) {
    const auto& s = specs[i];
    if (s.file_path.empty()) return false;
    if (s.file_path != cached_path) {
      if (!read_all_bytes(s.file_path.string(), cached_bytes)) return false;
      cached_path = s.file_path;
    }
    const uint32_t start_frame = s.has_idx01 ? s.idx01_frame : s.idx00_frame;
    const size_t start_byte = static_cast<size_t>(start_frame) * s.sector_size;
    if (start_byte >= cached_bytes.size()) return false;

    size_t end_byte = cached_bytes.size();
    if (i + 1 < specs.size() && specs[i + 1].file_path == s.file_path) {
      const auto& nxt = specs[i + 1];
      const uint32_t nxt_frame = nxt.has_idx00 ? nxt.idx00_frame : nxt.idx01_frame;
      const size_t nxt_byte = static_cast<size_t>(nxt_frame) * s.sector_size;
      if (nxt_byte > start_byte && nxt_byte <= cached_bytes.size()) {
        end_byte = nxt_byte;
      }
    }

    const uint32_t count = static_cast<uint32_t>((end_byte - start_byte) / s.sector_size);
    if (count == 0) continue;

    CdRomTrack tr;
    tr.number = s.number;
    tr.is_data = s.is_data;
    tr.sector_size = s.sector_size;
    tr.data_offset = s.data_offset;
    tr.lba_start = out.total_sectors;
    tr.lba_count = count;
    tr.data.assign(cached_bytes.begin() + static_cast<ptrdiff_t>(start_byte),
                   cached_bytes.begin() + static_cast<ptrdiff_t>(start_byte + static_cast<size_t>(count) * s.sector_size));
    out.total_sectors += count;
    out.tracks.push_back(std::move(tr));
  }

  if (!out.valid()) return false;
  out.source_path = cue_path;
  out.volume_id = extract_iso_volume_id(out);
  return true;
}

}  // namespace

bool load_cdrom_image(const std::string& path, CdRomImage& out) {
  out = CdRomImage{};
  if (path.empty()) return false;
  std::string ext = to_lower_ascii(std::filesystem::path(path).extension().string());
  if (ext == ".cue") return load_cue_disc_file(path, out);
  return load_raw_disc_file(path, out);
}

bool create_iso9660(const std::string& path, const std::string& volume_id, const std::vector<IsoFileEntry>& files) {
  struct NormFile {
    std::string iso_name;
    const std::vector<uint8_t>* data = nullptr;
    uint32_t extent = 0;
  };

  std::vector<NormFile> norm;
  norm.reserve(files.size());
  for (const auto& f : files) {
    std::string n = to_upper_ascii(f.name);
    if (n.find(';') == std::string::npos) n += ";1";
    norm.push_back(NormFile{n, &f.data, 0});
  }
  std::sort(norm.begin(), norm.end(),
            [](const NormFile& a, const NormFile& b) { return a.iso_name < b.iso_name; });

  // Measure root directory sector count ensuring records never cross 2048-byte boundaries.
  constexpr uint32_t kRootDirLba = 20u;
  uint32_t dir_pos = 68u;  // "." (34) + ".." (34)
  for (const auto& nf : norm) {
    const uint32_t rec_len = write_iso_dir_record(nullptr, nf.iso_name, 0, 0, 0);
    if ((dir_pos / 2048u) != ((dir_pos + rec_len - 1u) / 2048u)) {
      dir_pos = ((dir_pos / 2048u) + 1u) * 2048u;
    }
    dir_pos += rec_len;
  }
  const uint32_t dir_sectors = std::max(1u, (dir_pos + 2047u) / 2048u);
  const uint32_t dir_bytes = dir_sectors * 2048u;

  uint32_t next_lba = kRootDirLba + dir_sectors;
  for (auto& nf : norm) {
    nf.extent = next_lba;
    const uint32_t sz = static_cast<uint32_t>(nf.data->size());
    next_lba += (sz == 0u) ? 1u : ((sz + 2047u) / 2048u);
  }
  const uint32_t total_sectors = std::max(next_lba, 32u);

  std::vector<uint8_t> img(static_cast<size_t>(total_sectors) * 2048u, 0);

  // LBA 16: Primary Volume Descriptor.
  uint8_t* pvd = img.data() + 16u * 2048u;
  pvd[0] = 0x01;
  std::memcpy(pvd + 1, "CD001", 5);
  pvd[6] = 0x01;
  std::memset(pvd + 8, ' ', 64);
  std::memcpy(pvd + 8, "AMIGA", 5);
  std::string vid = to_upper_ascii(volume_id.empty() ? "AMIGA_CD" : volume_id);
  if (vid.size() > 32u) vid.resize(32u);
  std::memcpy(pvd + 40, vid.data(), vid.size());
  put_both32(pvd + 80, total_sectors);
  put_both16(pvd + 120, 1);
  put_both16(pvd + 124, 1);
  put_both16(pvd + 128, 2048);
  put_both32(pvd + 132, 10);
  put_le32(pvd + 140, 18);  // Type L Path Table LBA
  put_be32(pvd + 148, 19);  // Type M Path Table LBA
  write_iso_dir_record(pvd + 156, std::string(1, '\0'), kRootDirLba, dir_bytes, 0x02);
  std::memset(pvd + 190, ' ', 128 + 128 + 128 + 37 + 37 + 37);
  static constexpr char kDate16[17] = "2026010100000000";
  std::memcpy(pvd + 813, kDate16, 17);
  std::memcpy(pvd + 830, kDate16, 17);
  std::memset(pvd + 847, '0', 16);
  std::memcpy(pvd + 864, kDate16, 17);
  pvd[881] = 0x01;

  // LBA 17: Volume Descriptor Set Terminator.
  uint8_t* vdst = img.data() + 17u * 2048u;
  vdst[0] = 0xFF;
  std::memcpy(vdst + 1, "CD001", 5);
  vdst[6] = 0x01;

  // LBA 18 & 19: Root-only L-Path and M-Path tables.
  uint8_t* lpt = img.data() + 18u * 2048u;
  lpt[0] = 1;
  put_le32(lpt + 2, kRootDirLba);
  put_le16(lpt + 6, 1);
  uint8_t* mpt = img.data() + 19u * 2048u;
  mpt[0] = 1;
  put_be32(mpt + 2, kRootDirLba);
  put_be16(mpt + 6, 1);

  // LBA 20..: Root directory + file data.
  uint8_t* rdir = img.data() + kRootDirLba * 2048u;
  uint32_t off = 0;
  off += write_iso_dir_record(rdir + off, std::string(1, '\0'), kRootDirLba, dir_bytes, 0x02);
  off += write_iso_dir_record(rdir + off, std::string(1, '\x01'), kRootDirLba, dir_bytes, 0x02);
  for (const auto& nf : norm) {
    const uint32_t rec_len = write_iso_dir_record(nullptr, nf.iso_name, 0, 0, 0);
    if ((off / 2048u) != ((off + rec_len - 1u) / 2048u)) {
      off = ((off / 2048u) + 1u) * 2048u;
    }
    const uint32_t fsize = static_cast<uint32_t>(nf.data->size());
    off += write_iso_dir_record(rdir + off, nf.iso_name, nf.extent, fsize, 0x00);
    if (!nf.data->empty()) {
      std::memcpy(img.data() + static_cast<size_t>(nf.extent) * 2048u, nf.data->data(), fsize);
    }
  }
  return save(path, img);
}

namespace {

uint16_t get_le16_raw(const uint8_t* p) {
  return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t get_le32_raw(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) |
         (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

// LHA -lh4- / -lh5- / -lh6- / -lh7- BitReader & Canonical Huffman + LZSS Decoder
struct LzhBitReader {
  const uint8_t* src = nullptr;
  size_t size = 0;
  size_t pos = 0;
  uint32_t bitbuf = 0;
  int bitcount = 0;

  void init(const uint8_t* s, size_t n) {
    src = s;
    size = n;
    pos = 0;
    bitbuf = 0;
    bitcount = 0;
    fill(24);
  }

  void fill(int need) {
    while (bitcount <= 24) {
      uint8_t b = (pos < size) ? src[pos++] : 0;
      bitbuf |= static_cast<uint32_t>(b) << (24 - bitcount);
      bitcount += 8;
    }
    (void)need;
  }

  uint32_t peek(int n) {
    if (n <= 0) return 0;
    if (bitcount < n) fill(n);
    return bitbuf >> (32 - n);
  }

  void drop(int n) {
    if (n <= 0) return;
    if (bitcount < n) fill(n);
    bitbuf <<= n;
    bitcount -= n;
    fill(24);
  }

  uint32_t get(int n) {
    if (n <= 0) return 0;
    uint32_t v = peek(n);
    drop(n);
    return v;
  }
};

struct LzhHuffTable {
  int tablebits = 8;
  std::vector<uint8_t> bitlen;
  std::vector<uint16_t> table;
  std::vector<uint16_t> left;
  std::vector<uint16_t> right;

  bool build(int nchar, const uint8_t* len, int tbl_bits) {
    tablebits = tbl_bits;
    bitlen.assign(len, len + nchar);
    table.assign(1u << tablebits, 0);
    left.assign(2 * nchar + 16, 0);
    right.assign(2 * nchar + 16, 0);

    uint32_t count[17]{};
    for (int i = 0; i < nchar; ++i) {
      if (len[i] > 16) return false;
      ++count[len[i]];
    }
    uint32_t start[18]{};
    start[1] = 0;
    for (int i = 1; i <= 16; ++i) {
      start[i + 1] = start[i] + (count[i] << (16 - i));
    }
    if ((start[17] & 0xFFFFu) != 0 && start[17] != 0x10000u && start[17] != 0) {
      // Allow incomplete or single-symbol LHA trees
    }
    uint32_t jutbits = 16 - tablebits;
    uint32_t weight[17]{};
    for (int i = 1; i <= tablebits; ++i) {
      start[i] >>= jutbits;
      weight[i] = 1u << (tablebits - i);
    }
    for (int i = tablebits + 1; i <= 16; ++i) {
      weight[i] = 1u << (16 - i);
    }
    uint32_t j = start[tablebits + 1] >> jutbits;
    if (j != 0) {
      uint32_t k = 1u << tablebits;
      while (j < k && j < table.size()) table[j++] = 0;
    }
    uint16_t avail = static_cast<uint16_t>(nchar);
    uint32_t mask = 1u << (15 - tablebits);
    for (int ch = 0; ch < nchar; ++ch) {
      int l = len[ch];
      if (l == 0) continue;
      uint32_t nextcode = start[l] + weight[l];
      if (l <= tablebits) {
        for (uint32_t i = start[l]; i < nextcode && i < table.size(); ++i) {
          table[i] = static_cast<uint16_t>(ch);
        }
      } else {
        uint32_t k = start[l];
        uint32_t idx = k >> jutbits;
        if (idx >= table.size()) return false;
        uint16_t* p = &table[idx];
        int i = l - tablebits;
        while (i != 0) {
          if (*p == 0) {
            if (avail >= left.size()) return false;
            right[avail] = left[avail] = 0;
            *p = avail++;
          }
          if (k & mask) p = &right[*p];
          else p = &left[*p];
          k <<= 1;
          --i;
        }
        *p = static_cast<uint16_t>(ch);
      }
      start[l] = nextcode;
    }
    return true;
  }

  uint16_t decode(LzhBitReader& br) const {
    uint32_t peek16 = br.peek(16);
    uint16_t j = table[peek16 >> (16 - tablebits)];
    if (j >= bitlen.size()) {
      uint32_t mask = 1u << (15 - tablebits);
      do {
        if (peek16 & mask) j = right[j];
        else j = left[j];
        mask >>= 1;
      } while (j >= bitlen.size() && mask != 0);
    }
    int l = (j < bitlen.size()) ? bitlen[j] : 0;
    br.drop(l);
    return j;
  }
};

bool decompress_lh5_family(const uint8_t* src, size_t packed_size, size_t orig_size,
                           int dicbit, std::vector<uint8_t>& out) {
  out.clear();
  out.reserve(orig_size);
  if (orig_size == 0) return true;

  constexpr int kNc = 510;
  constexpr int kNt = 19;
  const int np = (dicbit <= 13) ? 14 : (dicbit == 15 ? 16 : 17);
  const int pbit = (dicbit <= 13) ? 4 : 5;
  const size_t dicsiz = 1ull << dicbit;
  const size_t dicmask = dicsiz - 1;
  std::vector<uint8_t> dict(dicsiz, 0x20);  // LHA initializes sliding window to 0x20 (' ')
  size_t loc = 0;

  LzhBitReader br;
  br.init(src, packed_size);
  LzhHuffTable pt_tbl, c_tbl;
  std::vector<uint8_t> pt_len(32, 0);
  std::vector<uint8_t> c_len(kNc, 0);

  auto read_pt_len = [&](int nn, int nbit, int i_special) -> bool {
    int n = static_cast<int>(br.get(nbit));
    if (n == 0) {
      uint16_t c = static_cast<uint16_t>(br.get(nbit));
      std::fill(pt_len.begin(), pt_len.end(), 0);
      pt_tbl.bitlen.assign(nn, 0);
      pt_tbl.table.assign(256, c);
      pt_tbl.tablebits = 8;
      return true;
    }
    int i = 0;
    while (i < n && i < nn) {
      uint32_t b = br.peek(16);
      int c = static_cast<int>(b >> 13);
      if (c == 7) {
        uint32_t mask = 1u << 12;
        while (b & mask) {
          mask >>= 1;
          ++c;
        }
        br.drop(c - 3);
      } else {
        br.drop(3);
      }
      pt_len[i++] = static_cast<uint8_t>(c);
      if (i == i_special) {
        int z = static_cast<int>(br.get(2));
        while (--z >= 0 && i < nn) pt_len[i++] = 0;
      }
    }
    while (i < nn) pt_len[i++] = 0;
    return pt_tbl.build(nn, pt_len.data(), 8);
  };

  auto read_c_len = [&]() -> bool {
    int n = static_cast<int>(br.get(9));
    if (n == 0) {
      uint16_t c = static_cast<uint16_t>(br.get(9));
      std::fill(c_len.begin(), c_len.end(), 0);
      c_tbl.bitlen.assign(kNc, 0);
      c_tbl.table.assign(4096, c);
      c_tbl.tablebits = 12;
      return true;
    }
    int i = 0;
    while (i < n && i < kNc) {
      uint16_t c = pt_tbl.decode(br);
      if (c <= 2) {
        int run = (c == 0) ? 1 : (c == 1 ? static_cast<int>(br.get(4)) + 3 : static_cast<int>(br.get(9)) + 20);
        while (--run >= 0 && i < kNc) c_len[i++] = 0;
      } else {
        c_len[i++] = static_cast<uint8_t>(c - 2);
      }
    }
    while (i < kNc) c_len[i++] = 0;
    return c_tbl.build(kNc, c_len.data(), 12);
  };

  uint32_t blocksize = 0;
  while (out.size() < orig_size) {
    if (blocksize == 0) {
      blocksize = br.get(16);
      if (blocksize == 0) break;
      if (!read_pt_len(kNt, 5, 3)) return false;
      if (!read_c_len()) return false;
      if (!read_pt_len(np, pbit, -1)) return false;
    }
    --blocksize;
    uint16_t c = c_tbl.decode(br);
    if (c < 256) {
      uint8_t b = static_cast<uint8_t>(c);
      out.push_back(b);
      dict[loc] = b;
      loc = (loc + 1) & dicmask;
    } else {
      int match_len = static_cast<int>(c) - 256 + 3;
      uint16_t p = pt_tbl.decode(br);
      uint32_t match_off = p;
      if (p > 1) {
        match_off = (1u << (p - 1)) + br.get(p - 1);
      }
      size_t src_pos = (loc - match_off - 1) & dicmask;
      for (int k = 0; k < match_len && out.size() < orig_size; ++k) {
        uint8_t b = dict[(src_pos + k) & dicmask];
        out.push_back(b);
        dict[loc] = b;
        loc = (loc + 1) & dicmask;
      }
    }
  }
  return out.size() == orig_size;
}

bool decompress_lz5(const uint8_t* src, size_t packed_size, size_t orig_size, std::vector<uint8_t>& out) {
  out.clear();
  out.reserve(orig_size);
  std::vector<uint8_t> ring(4096, 0x20);
  size_t r = 4096 - 18;
  size_t pos = 0;
  while (out.size() < orig_size && pos < packed_size) {
    uint8_t flags = src[pos++];
    for (int bit = 0; bit < 8 && out.size() < orig_size; ++bit) {
      if (flags & (1u << bit)) {
        if (pos >= packed_size) break;
        uint8_t b = src[pos++];
        out.push_back(b);
        ring[r] = b;
        r = (r + 1) & 0xFFFu;
      } else {
        if (pos + 1 >= packed_size) break;
        uint8_t b0 = src[pos++];
        uint8_t b1 = src[pos++];
        size_t mpos = b0 | (static_cast<size_t>(b1 & 0xF0u) << 4);
        int mlen = (b1 & 0x0Fu) + 3;
        for (int k = 0; k < mlen && out.size() < orig_size; ++k) {
          uint8_t b = ring[(mpos + k) & 0xFFFu];
          out.push_back(b);
          ring[r] = b;
          r = (r + 1) & 0xFFFu;
        }
      }
    }
  }
  return out.size() == orig_size;
}

std::string normalize_lha_path(std::string p) {
  for (char& c : p) {
    if (c == '\\' || static_cast<unsigned char>(c) == 0xFF) c = '/';
  }
  while (!p.empty() && p.front() == '/') p.erase(p.begin());
  return p;
}

}  // namespace

bool extract_lha_archive(const std::vector<uint8_t>& lha_bytes, std::vector<LhaEntry>& out_entries) {
  out_entries.clear();
  if (lha_bytes.size() < 24) return false;

  // Scan for first valid LHA header signature ("-lh" or "-lz" at offset +2)
  size_t pos = 0;
  while (pos + 7 < lha_bytes.size()) {
    if (lha_bytes[pos + 2] == '-' && (lha_bytes[pos + 3] == 'l' || lha_bytes[pos + 3] == 'L') &&
        lha_bytes[pos + 6] == '-') {
      break;
    }
    ++pos;
  }
  if (pos + 21 >= lha_bytes.size()) return false;

  while (pos + 21 <= lha_bytes.size()) {
    uint8_t hdr_size = lha_bytes[pos];
    if (hdr_size == 0) break;  // End of LHA archive

    if (pos + 7 > lha_bytes.size() || lha_bytes[pos + 2] != '-' || lha_bytes[pos + 6] != '-') {
      break;
    }
    std::string method = to_lower_ascii(std::string(reinterpret_cast<const char*>(lha_bytes.data() + pos + 2), 5));
    uint32_t packed_size = get_le32_raw(lha_bytes.data() + pos + 7);
    uint32_t orig_size = get_le32_raw(lha_bytes.data() + pos + 11);
    uint8_t level = lha_bytes[pos + 20];

    std::string fname;
    std::string dname;
    std::string comment;
    size_t data_offset = 0;

    if (level == 0 || level == 1) {
      size_t base_hdr_end = pos + 2 + hdr_size;
      if (base_hdr_end > lha_bytes.size()) break;
      uint8_t name_len = lha_bytes[pos + 21];
      if (pos + 22 + name_len <= base_hdr_end) {
        std::string raw_name(reinterpret_cast<const char*>(lha_bytes.data() + pos + 22), name_len);
        size_t nul = raw_name.find('\0');
        if (nul != std::string::npos) {
          comment = raw_name.substr(nul + 1);
          raw_name.resize(nul);
        }
        fname = raw_name;
      }
      data_offset = base_hdr_end;
      if (level == 1) {
        size_t ext_total = 0;
        while (data_offset + 2 <= lha_bytes.size()) {
          uint16_t ext_sz = get_le16_raw(lha_bytes.data() + data_offset - 2);
          if (ext_sz == 0) break;
          if (data_offset - 2 + ext_sz > lha_bytes.size()) break;
          uint8_t ext_type = lha_bytes[data_offset];
          if (ext_type == 0x01 && ext_sz > 3) {
            fname.assign(reinterpret_cast<const char*>(lha_bytes.data() + data_offset + 1), ext_sz - 3);
          } else if (ext_type == 0x02 && ext_sz > 3) {
            dname.assign(reinterpret_cast<const char*>(lha_bytes.data() + data_offset + 1), ext_sz - 3);
          } else if (ext_type == 0x71 && ext_sz > 3) {
            comment.assign(reinterpret_cast<const char*>(lha_bytes.data() + data_offset + 1), ext_sz - 3);
          }
          ext_total += ext_sz;
          data_offset += ext_sz;
        }
        if (packed_size >= ext_total) packed_size -= static_cast<uint32_t>(ext_total);
      }
    } else if (level == 2) {
      uint16_t total_hdr = get_le16_raw(lha_bytes.data() + pos);
      if (total_hdr < 26 || pos + total_hdr > lha_bytes.size()) break;
      size_t ext_pos = pos + 24;
      while (ext_pos + 2 <= pos + total_hdr) {
        uint16_t ext_sz = get_le16_raw(lha_bytes.data() + ext_pos);
        if (ext_sz == 0 || ext_pos + ext_sz > pos + total_hdr) break;
        uint8_t ext_type = lha_bytes[ext_pos + 2];
        if (ext_type == 0x01 && ext_sz > 5) {
          fname.assign(reinterpret_cast<const char*>(lha_bytes.data() + ext_pos + 3), ext_sz - 5);
        } else if (ext_type == 0x02 && ext_sz > 5) {
          dname.assign(reinterpret_cast<const char*>(lha_bytes.data() + ext_pos + 3), ext_sz - 5);
        } else if (ext_type == 0x71 && ext_sz > 5) {
          comment.assign(reinterpret_cast<const char*>(lha_bytes.data() + ext_pos + 3), ext_sz - 5);
        }
        ext_pos += ext_sz;
      }
      data_offset = pos + total_hdr;
    } else {
      break;
    }

    if (data_offset + packed_size > lha_bytes.size()) break;

    std::string full_path = normalize_lha_path(dname);
    if (!full_path.empty() && full_path.back() != '/') full_path += '/';
    full_path += normalize_lha_path(fname);

    LhaEntry entry;
    entry.path = full_path;
    entry.comment = comment;
    entry.is_dir = (method == "-lhd-") || (!full_path.empty() && full_path.back() == '/');
    if (entry.is_dir) {
      while (!entry.path.empty() && entry.path.back() == '/') entry.path.pop_back();
      if (!entry.path.empty()) out_entries.push_back(std::move(entry));
    } else if (!entry.path.empty()) {
      const uint8_t* pdata = lha_bytes.data() + data_offset;
      bool ok = false;
      if (method == "-lh0-" || method == "-lz4-") {
        if (packed_size >= orig_size) {
          entry.data.assign(pdata, pdata + orig_size);
          ok = true;
        }
      } else if (method == "-lh4-") {
        ok = decompress_lh5_family(pdata, packed_size, orig_size, 12, entry.data);
      } else if (method == "-lh5-") {
        ok = decompress_lh5_family(pdata, packed_size, orig_size, 13, entry.data);
      } else if (method == "-lh6-") {
        ok = decompress_lh5_family(pdata, packed_size, orig_size, 15, entry.data);
      } else if (method == "-lh7-") {
        ok = decompress_lh5_family(pdata, packed_size, orig_size, 16, entry.data);
      } else if (method == "-lz5-") {
        ok = decompress_lz5(pdata, packed_size, orig_size, entry.data);
      }
      if (!ok) {
        // Fallback: store raw payload so archive entry is still accessible on the virtual drive
        entry.data.assign(pdata, pdata + packed_size);
      }
      out_entries.push_back(std::move(entry));
    }

    pos = data_offset + packed_size;
  }

  return !out_entries.empty();
}

bool extract_lha_file(const std::string& lha_path, std::vector<LhaEntry>& out_entries) {
  std::vector<uint8_t> raw;
  if (!read_all_bytes(lha_path, raw)) return false;
  return extract_lha_archive(raw, out_entries);
}

bool build_amiga_ofs_adf_bytes(const std::string& raw_label, const std::vector<LhaEntry>& entries,
                               std::vector<uint8_t>& img) {
  std::string label = raw_label;
  for (char& c : label) {
    if (c == ':' || c == '/' || c == '\\' || static_cast<unsigned char>(c) < 32) c = '_';
  }
  if (label.empty()) label = "Catweasel_Disk";
  if (label.size() > 25) label.resize(25);

  // Estimate required OFS blocks so archives > 820 KB automatically use a 1.76 MB HD OFS disk
  // (3520 blocks, root 1760, bitmap 1761) instead of silently overflowing an 880 KB DD floppy.
  size_t est_blocks = 32;  // root, bitmap, Disk.info, directories
  for (const auto& e : entries) {
    if (e.is_dir) {
      est_blocks += 2;
    } else {
      size_t dbs = (e.data.size() + 487u) / 488u;
      size_t exts = (dbs > 72u) ? ((dbs - 72u + 71u) / 72u) : 0u;
      est_blocks += 1u + dbs + exts;
    }
  }
  const bool use_hd = (est_blocks > 1700u);
  const int kTotalBlocks = use_hd ? 3520 : 1760;
  const int kRootBlock = use_hd ? 1760 : 880;
  const int kBitmapBlock = use_hd ? 1761 : 881;
  img.assign(static_cast<size_t>(kTotalBlocks) * 512u, 0);
  put_long(img, 0, 0x444F5300u);

  std::vector<bool> used(kTotalBlocks, false);
  used[0] = used[1] = used[kRootBlock] = used[kBitmapBlock] = true;
  int next_Search = 2;
  auto alloc_block = [&]() -> int {
    for (int i = 0; i < kTotalBlocks; ++i) {
      int b = (next_Search + i) % kTotalBlocks;
      if (b >= 2 && !used[b]) {
        used[b] = true;
        next_Search = b + 1;
        return b;
      }
    }
    return -1;
  };

  auto amiga_hash = [](const std::string& name) -> int {
    uint32_t h = static_cast<uint32_t>(name.size());
    for (unsigned char c : name) {
      unsigned char u = (c >= 'a' && c <= 'z') ? static_cast<unsigned char>(c - 32) : c;
      h = ((h * 13u) + u) & 0x7FFu;
    }
    return static_cast<int>(h % 72u);
  };

  auto checksum_block = [&](int blk) {
    uint32_t words[128]{};
    int base = blk * 512;
    for (int i = 0; i < 128; ++i) words[i] = get_long(img, base + i * 4);
    words[5] = 0;
    words[5] = bsum(words, 128);
    for (int i = 0; i < 128; ++i) put_long(img, base + i * 4, words[i]);
  };

  // Initialize Root Block (880)
  {
    std::vector<uint8_t> root(512, 0);
    put_long(root, 0, 2);             // T_HEADER
    put_long(root, 12, 72);           // ht_size
    put_long(root, 312, 0xFFFFFFFFu); // bm_flag = valid
    put_long(root, 316, kBitmapBlock);
    put_long(root, 420, 5000);
    write_name(root, 432, label);
    put_long(root, 472, 5000);
    put_long(root, 484, 5000);
    put_long(root, 508, 1);           // ST_ROOT
    std::copy(root.begin(), root.end(), img.begin() + kRootBlock * 512);
  }

  auto has_entry_in_dir = [&](int dir_blk, const std::string& name) -> bool {
    int h = amiga_hash(name);
    uint32_t cur = get_long(img, dir_blk * 512 + 24 + h * 4);
    std::string target_low = to_lower_ascii(name);
    int guard = 0;
    while (cur != 0 && guard++ < 256) {
      int eoff = static_cast<int>(cur) * 512;
      uint8_t nl = img[eoff + 432];
      std::string nm(reinterpret_cast<const char*>(img.data() + eoff + 433), std::min<int>(nl, 30));
      if (to_lower_ascii(nm) == target_low) return true;
      cur = get_long(img, eoff + 496);
    }
    return false;
  };

  auto link_into_dir = [&](int dir_blk, int child_blk, const std::string& name) {
    int h = amiga_hash(name);
    int slot_off = dir_blk * 512 + 24 + h * 4;
    uint32_t prev = get_long(img, slot_off);
    if (prev == 0) {
      put_long(img, slot_off, static_cast<uint32_t>(child_blk));
    } else {
      uint32_t cur = prev;
      int guard = 0;
      while (guard++ < 256) {
        uint32_t nxt = get_long(img, static_cast<int>(cur) * 512 + 496);
        if (nxt == 0) {
          put_long(img, static_cast<int>(cur) * 512 + 496, static_cast<uint32_t>(child_blk));
          break;
        }
        cur = nxt;
      }
    }
    put_long(img, child_blk * 512 + 500, static_cast<uint32_t>(dir_blk));  // parent
  };

  struct DirNode {
    std::string path_lower;
    std::string leaf_name;
    int parent_blk = 0;
    int blk = 0;
  };
  std::vector<DirNode> dirs = {{"", "", kRootBlock, kRootBlock}};

  auto get_or_create_dir = [&](const std::string& rel_dir, auto& self_ref) -> int {
    std::string clean = normalize_lha_path(rel_dir);
    while (!clean.empty() && clean.back() == '/') clean.pop_back();
    if (clean.empty()) return kRootBlock;
    std::string low = to_lower_ascii(clean);
    for (const auto& d : dirs) {
      if (d.path_lower == low) return d.blk;
    }
    size_t slash = clean.rfind('/');
    std::string parent_path = (slash == std::string::npos) ? "" : clean.substr(0, slash);
    std::string leaf = (slash == std::string::npos) ? clean : clean.substr(slash + 1);
    if (leaf.size() > 30) leaf.resize(30);
    int parent_blk = self_ref(parent_path, self_ref);
    if (parent_blk < 0) return -1;
    int dblk = alloc_block();
    if (dblk < 0) return -1;
    int base = dblk * 512;
    put_long(img, base + 0, 2);  // T_HEADER
    put_long(img, base + 4, static_cast<uint32_t>(dblk));
    put_long(img, base + 420, 5000);
    std::vector<uint8_t> tmp(512, 0);
    write_name(tmp, 432, leaf);
    std::copy(tmp.begin() + 432, tmp.begin() + 464, img.begin() + base + 432);
    put_long(img, base + 508, 2);  // ST_USERDIR = 2
    link_into_dir(parent_blk, dblk, leaf);
    dirs.push_back({low, leaf, parent_blk, dblk});
    return dblk;
  };

  auto write_ofs_file = [&](int dir_blk, std::string fname, const std::vector<uint8_t>& fdata) -> bool {
    if (fname.empty()) return false;
    if (fname.size() > 30) fname.resize(30);
    if (has_entry_in_dir(dir_blk, fname)) return true;
    int fhdr = alloc_block();
    if (fhdr < 0) return false;

    std::vector<int> dblocks;
    size_t pos = 0;
    do {
      if (fdata.empty()) break;
      int db = alloc_block();
      if (db < 0) break;
      dblocks.push_back(db);
      pos += std::min<size_t>(488, fdata.size() - pos);
    } while (pos < fdata.size());

    // Allocate file extension blocks (T_LIST = 16, ST_FILE = -3) if > 72 data blocks
    std::vector<int> ext_blocks;
    if (dblocks.size() > 72) {
      size_t rem = dblocks.size() - 72;
      size_t need_ext = (rem + 71) / 72;
      for (size_t e = 0; e < need_ext; ++e) {
        int eb = alloc_block();
        if (eb < 0) {
          dblocks.resize(72 + e * 72);
          break;
        }
        ext_blocks.push_back(eb);
      }
    }

    size_t actual_bytes = 0;
    for (size_t i = 0; i < dblocks.size(); ++i) {
      int db = dblocks[i];
      size_t chunk_off = i * 488;
      size_t chunk_len = std::min<size_t>(488, fdata.size() - chunk_off);
      actual_bytes += chunk_len;
      int next_db = (i + 1 < dblocks.size()) ? dblocks[i + 1] : 0;
      int dbase = db * 512;
      put_long(img, dbase + 0, 8);  // T_DATA = 8
      put_long(img, dbase + 4, static_cast<uint32_t>(fhdr));
      put_long(img, dbase + 8, static_cast<uint32_t>(i + 1));
      put_long(img, dbase + 12, static_cast<uint32_t>(chunk_len));
      put_long(img, dbase + 16, static_cast<uint32_t>(next_db));
      std::memcpy(img.data() + dbase + 24, fdata.data() + chunk_off, chunk_len);
      checksum_block(db);
    }

    // Populate File Header block
    int fbase = fhdr * 512;
    put_long(img, fbase + 0, 2);  // T_HEADER
    put_long(img, fbase + 4, static_cast<uint32_t>(fhdr));
    size_t hdr_cnt = std::min<size_t>(72, dblocks.size());
    put_long(img, fbase + 8, static_cast<uint32_t>(hdr_cnt));
    put_long(img, fbase + 16, dblocks.empty() ? 0u : static_cast<uint32_t>(dblocks[0]));
    for (size_t i = 0; i < hdr_cnt; ++i) {
      put_long(img, fbase + 24 + static_cast<int>(71 - i) * 4, static_cast<uint32_t>(dblocks[i]));
    }
    put_long(img, fbase + 324, static_cast<uint32_t>(actual_bytes));
    put_long(img, fbase + 420, 5000);
    std::vector<uint8_t> tmp(512, 0);
    write_name(tmp, 432, fname);
    std::copy(tmp.begin() + 432, tmp.begin() + 464, img.begin() + fbase + 432);
    put_long(img, fbase + 504, ext_blocks.empty() ? 0u : static_cast<uint32_t>(ext_blocks[0]));
    put_long(img, fbase + 508, 0xFFFFFFFDu);  // ST_FILE = -3
    link_into_dir(dir_blk, fhdr, fname);

    // Populate File Extension blocks if any
    for (size_t e = 0; e < ext_blocks.size(); ++e) {
      int eb = ext_blocks[e];
      int ebase = eb * 512;
      size_t start_idx = 72 + e * 72;
      size_t cnt = std::min<size_t>(72, dblocks.size() - start_idx);
      put_long(img, ebase + 0, 16);  // T_LIST = 16
      put_long(img, ebase + 4, static_cast<uint32_t>(eb));
      put_long(img, ebase + 8, static_cast<uint32_t>(cnt));
      for (size_t i = 0; i < cnt; ++i) {
        put_long(img, ebase + 24 + static_cast<int>(71 - i) * 4, static_cast<uint32_t>(dblocks[start_idx + i]));
      }
      put_long(img, ebase + 504, (e + 1 < ext_blocks.size()) ? static_cast<uint32_t>(ext_blocks[e + 1]) : 0u);
      put_long(img, ebase + 500, static_cast<uint32_t>(fhdr));
      put_long(img, ebase + 508, 0xFFFFFFFDu);  // ST_FILE = -3
      checksum_block(eb);
    }
    return true;
  };

  // Check if archive has a root-level S/Startup-Sequence; if so, place all files inside a folder
  // named `<label>` so the disk is purely a folder/archive disk and never auto-executes a script.
  bool wrap_in_folder = false;
  for (const auto& e : entries) {
    if (to_lower_ascii(normalize_lha_path(e.path)) == "s/startup-sequence") {
      wrap_in_folder = true;
      break;
    }
  }

  // Prioritize root-level files, .info icons, and Setup/Install/Installer entries first
  // so icons and installers are never dropped even if a very large archive exceeds 1.76 MB.
  std::vector<size_t> order(entries.size());
  for (size_t i = 0; i < entries.size(); ++i) order[i] = i;
  auto entry_priority = [&](size_t idx) -> int {
    const auto& e = entries[idx];
    if (e.is_dir) return 0;
    std::string p = normalize_lha_path(e.path);
    std::string low = to_lower_ascii(p);
    bool is_root = (p.find('/') == std::string::npos);
    bool is_info = (low.size() >= 5 && low.substr(low.size() - 5) == ".info");
    bool is_inst = (low.find("setup") != std::string::npos || low.find("install") != std::string::npos);
    if (is_root && is_info) return 1;
    if (is_root) return 2;
    if (is_inst && is_info) return 3;
    if (is_inst) return 4;
    if (is_info) return 5;
    return 6;
  };
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    return entry_priority(a) < entry_priority(b);
  });

  for (size_t idx : order) {
    const auto& e = entries[idx];
    std::string p = normalize_lha_path(e.path);
    if (wrap_in_folder && !p.empty()) p = label + "/" + p;
    if (e.is_dir) {
      get_or_create_dir(p, get_or_create_dir);
    } else {
      size_t slash = p.rfind('/');
      std::string dpath = (slash == std::string::npos) ? "" : p.substr(0, slash);
      std::string fname = (slash == std::string::npos) ? p : p.substr(slash + 1);
      int dblk = get_or_create_dir(dpath, get_or_create_dir);
      if (dblk >= 0) {
        write_ofs_file(dblk, fname, e.data);
      }
    }
  }

  // Synthesize a valid Amiga Workbench Disk.info (WBDISK=1) and Drawer .info (WBDRAWER=2)
  // with DDFLAGS_SHOWALL (dd_Flags=2) so opening the mounted LHA disk on Workbench
  // immediately shows all folders and files inside the window without needing unlha or Show All Files.
  auto make_wb_drawer_or_disk_info = [](uint8_t wb_type) -> std::vector<uint8_t> {
    static const uint8_t kDiskInfoTemplate[376] = {
        0xe3,0x10,0x00,0x01,0x00,0x00,0x00,0x00,0x00,0x20,0x00,0x15,0x00,0x23,0x00,0x10,
        0x00,0x05,0x00,0x03,0x00,0x01,0x07,0xc1,0x4f,0x38,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x01,0x00,0x07,0xc1,0x4f,0xc0,0x00,0x00,0x00,0x00,0x80,0x00,0x00,0x00,0x80,0x00,
        0x00,0x00,0x07,0xd5,0xbb,0xd0,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x50,
        0x00,0x28,0x01,0xc0,0x00,0xb0,0xff,0xff,0x00,0x00,0x00,0x00,0x02,0x40,0x02,0x7f,
        0x00,0x01,0xca,0x64,0x00,0x00,0x00,0x00,0x00,0x20,0x02,0xe0,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x5a,0x00,0x28,0xff,0xff,0xff,0xff,0x00,0x01,0x00,0x00,
        0x00,0x00,0x00,0x02,0x00,0x01,0x00,0x00,0x00,0x00,0x00,0x23,0x00,0x10,0x00,0x02,
        0x00,0x01,0x06,0x10,0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x7f,0xff,0xc0,0x00,0x00,
        0x00,0x7f,0xe1,0xc0,0x00,0x00,0x00,0x7f,0xe1,0xc0,0x00,0x00,0x00,0x7f,0xe1,0xc0,
        0x00,0x00,0x00,0x7f,0xff,0xc0,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x03,0xfa,0xa8,0xf0,0x00,0x00,0x03,0xf5,0x44,0x78,0x00,0x00,
        0x03,0xea,0xa2,0x38,0x00,0x00,0x03,0xd5,0x71,0x18,0x00,0x00,0x03,0xaa,0xff,0xf8,
        0x00,0x00,0x03,0x55,0xff,0xf8,0x00,0x00,0x02,0xab,0xff,0xf8,0x00,0x00,0x03,0xff,
        0xff,0xf8,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xff,0xff,0xff,0xff,0x80,0x00,
        0xff,0xff,0xff,0xff,0xc0,0x00,0xff,0xff,0xff,0xff,0xe0,0x00,0xff,0xff,0xff,0xff,
        0xe0,0x00,0xff,0xff,0xff,0xff,0xe0,0x00,0xff,0xff,0xff,0xff,0xe0,0x00,0xff,0xff,
        0xff,0xff,0xe0,0x00,0xfc,0x07,0xf5,0x0f,0xe0,0x00,0xfc,0x0e,0xea,0x87,0xe0,0x00,
        0xfc,0x1d,0xd5,0x47,0xe0,0x00,0xfc,0x3b,0x8a,0xa7,0xe0,0x00,0xfc,0x77,0x00,0x07,
        0xe0,0x00,0xfc,0xee,0x00,0x07,0xe0,0x00,0xcd,0xdc,0x00,0x07,0xe0,0x00,0xfc,0x00,
        0x00,0x07,0xe0,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x14,0x53,0x59,
        0x53,0x3a,0x53,0x79,0x73,0x74,0x65,0x6d,0x2f,0x44,0x69,0x73,0x6b,0x43,0x6f,0x70,
        0x79,0x00,0x00,0x00,0x00,0x00,0x00,0x00
    };
    std::vector<uint8_t> ic(kDiskInfoTemplate, kDiskInfoTemplate + sizeof(kDiskInfoTemplate));
    ic[48] = wb_type;  // 1 = WBDISK, 2 = WBDRAWER
    if (wb_type == 1) {
      // Set DrawerData2 dd_Flags = DDFLAGS_SHOWALL (2), dd_ViewModes = DDVM_BYICON (1)
      ic[370] = 0x00; ic[371] = 0x00; ic[372] = 0x00; ic[373] = 0x02;
      ic[374] = 0x00; ic[375] = 0x01;
    } else if (wb_type == 2) {
      ic[50] = 0; ic[51] = 0; ic[52] = 0; ic[53] = 0;  // do_DefaultTool = NULL for Drawer
      ic.resize(346);  // exact end of Image planar bitmap (strip DiskCopy string + length prefix)
      // Append valid 6-byte DrawerData2 (dd_Flags = DDFLAGS_SHOWALL=2, dd_ViewModes = DDVM_BYICON=1)
      static const uint8_t kDd2[6] = {0x00, 0x00, 0x00, 0x02, 0x00, 0x01};
      ic.insert(ic.end(), kDd2, kDd2 + 6);
    }
    return ic;
  };

  // Synthesize a valid Amiga Workbench Tool/Project icon (WBTOOL=3 or WBPROJECT=4) so that
  // even on Workbench 1.1/1.2/1.3 (which does not support DDFLAGS_SHOWALL in Disk.info/Drawer.info),
  // every file on the disk has a visible clickable icon in the Workbench window.
  auto make_wb_file_info = [](const std::string& fname, const std::vector<uint8_t>& fdata) -> std::vector<uint8_t> {
    static const uint8_t kToolInfoBase[] = {
        0xe3,0x10,0x00,0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x30,0x00,0x14,
        0x00,0x04,0x00,0x01,0x00,0x01,0x00,0x22,0x00,0xe8,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x01,
        0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x80,0x00,0x00,0x00,0x80,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x10,0x00,
        // struct Image (20 bytes) + 2-bitplane 48x20 planar bitmap (240 bytes)
        0x00,0x00,0x00,0x00,0x00,0x30,0x00,0x14,0x00,0x02,0x00,0x04,0x07,0x80,0x03,0x00,0x00,0x00,0x00,0x00,
        0xff,0xff,0xff,0xff,0xff,0xff,0xc0,0x00,0x00,0x00,0x00,0x03,0xc0,0x00,0x00,0x00,0x00,0x03,
        0xc7,0xff,0xff,0xff,0xfe,0x03,0xc4,0x00,0x00,0x00,0x02,0x03,0xc5,0x55,0x55,0x55,0x52,0x03,
        0xc4,0x00,0x00,0x00,0x02,0x03,0xc5,0xff,0xff,0xff,0xfa,0x03,0xc4,0x00,0x00,0x00,0x02,0x03,
        0xc5,0xff,0xff,0xff,0xfa,0x03,0xc4,0x00,0x00,0x00,0x02,0x03,0xc5,0xff,0xff,0xff,0xfa,0x03,
        0xc4,0x00,0x00,0x00,0x02,0x03,0xc5,0xff,0xff,0xff,0xfa,0x03,0xc4,0x00,0x00,0x00,0x02,0x03,
        0xc7,0xff,0xff,0xff,0xfe,0x03,0xc0,0x00,0x00,0x00,0x00,0x03,0xc0,0x00,0x00,0x00,0x00,0x03,
        0x7f,0xff,0xff,0xff,0xff,0xfe,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x3f,0xff,0xff,0xff,0xff,0xfc,0x3f,0xff,0xff,0xff,0xff,0xfc,
        0x38,0x00,0x00,0x00,0x01,0xfc,0x3b,0xff,0xff,0xff,0xfd,0xfc,0x3a,0xaa,0xaa,0xaa,0xad,0xfc,
        0x3b,0xff,0xff,0xff,0xfd,0xfc,0x3a,0x00,0x00,0x00,0x05,0xfc,0x3b,0xff,0xff,0xff,0xfd,0xfc,
        0x3a,0x00,0x00,0x00,0x05,0xfc,0x3b,0xff,0xff,0xff,0xfd,0xfc,0x3a,0x00,0x00,0x00,0x05,0xfc,
        0x3b,0xff,0xff,0xff,0xfd,0xfc,0x3a,0x00,0x00,0x00,0x05,0xfc,0x3b,0xff,0xff,0xff,0xfd,0xfc,
        0x38,0x00,0x00,0x00,0x01,0xfc,0x3f,0xff,0xff,0xff,0xff,0xfc,0x3f,0xff,0xff,0xff,0xff,0xfc,
        0x80,0x00,0x00,0x00,0x00,0x01,0xff,0xff,0xff,0xff,0xff,0xff
    };
    std::vector<uint8_t> ic(kToolInfoBase, kToolInfoBase + sizeof(kToolInfoBase));
    const bool is_hunk = (fdata.size() >= 4 && fdata[0] == 0x00 && fdata[1] == 0x00 &&
                          fdata[2] == 0x03 && fdata[3] == 0xF3);
    std::string low = to_lower_ascii(fname);
    const bool is_script = !is_hunk && (low.find("install") != std::string::npos ||
                                        low.rfind(".bat") != std::string::npos ||
                                        low.rfind(".script") != std::string::npos);
    if (!is_hunk) {
      ic[48] = 4;  // WBPROJECT = 4
      ic[50] = 0; ic[51] = 0; ic[52] = 0; ic[53] = 1;  // do_DefaultTool non-NULL
      const std::string tool = is_script ? "C:IconX" : "SYS:Utilities/More";
      uint32_t tlen = static_cast<uint32_t>(tool.size() + 1);
      ic.push_back(static_cast<uint8_t>((tlen >> 24) & 0xFF));
      ic.push_back(static_cast<uint8_t>((tlen >> 16) & 0xFF));
      ic.push_back(static_cast<uint8_t>((tlen >> 8) & 0xFF));
      ic.push_back(static_cast<uint8_t>(tlen & 0xFF));
      ic.insert(ic.end(), tool.begin(), tool.end());
      ic.push_back(0);
    }
    return ic;
  };

  if (!has_entry_in_dir(kRootBlock, "Disk.info")) {
    write_ofs_file(kRootBlock, "Disk.info", make_wb_drawer_or_disk_info(1));
  }
  for (const auto& d : dirs) {
    if (d.blk == kRootBlock || d.leaf_name.empty()) continue;
    std::string info_name = d.leaf_name + ".info";
    if (info_name.size() <= 30 && !has_entry_in_dir(d.parent_blk, info_name)) {
      write_ofs_file(d.parent_blk, info_name, make_wb_drawer_or_disk_info(2));
    }
  }
  // Also create <file>.info icons for files when space permits so Workbench 1.3 shows every file!
  auto count_free_blocks = [&]() -> int {
    int free_cnt = 0;
    for (int b = 2; b < kTotalBlocks; ++b) {
      if (!used[b]) ++free_cnt;
    }
    return free_cnt;
  };
  for (const auto& e : entries) {
    if (e.is_dir) continue;
    if (count_free_blocks() < 8) break;
    std::string p = normalize_lha_path(e.path);
    if (wrap_in_folder && !p.empty()) p = label + "/" + p;
    size_t slash = p.rfind('/');
    std::string dpath = (slash == std::string::npos) ? "" : p.substr(0, slash);
    std::string fname = (slash == std::string::npos) ? p : p.substr(slash + 1);
    if (fname.empty() || fname.size() > 25) continue;
    std::string low = to_lower_ascii(fname);
    if (low.size() >= 5 && low.substr(low.size() - 5) == ".info") continue;
    int dblk = get_or_create_dir(dpath, get_or_create_dir);
    if (dblk >= 0 && !has_entry_in_dir(dblk, fname + ".info")) {
      write_ofs_file(dblk, fname + ".info", make_wb_file_info(fname, e.data));
    }
  }

  // Recompute checksums on all directory and file header blocks
  for (int b = 2; b < kTotalBlocks; ++b) {
    if (!used[b] || b == kBitmapBlock) continue;
    uint32_t t = get_long(img, b * 512);
    if (t == 2 || t == 16) checksum_block(b);
  }
  checksum_block(kRootBlock);

  // Write Bitmap block (881 for DD, 1761 for HD): bits 0..(kTotalBlocks-3) represent blocks 2..(kTotalBlocks-1)
  {
    std::vector<uint8_t> bm(512, 0);
    uint32_t bwords[128]{};
    const int total_bits = kTotalBlocks - 2;
    for (int b = 0; b < total_bits; ++b) {
      int w_idx = 1 + (b / 32);
      int b_pos = b % 32;
      bwords[w_idx] |= (1u << b_pos);
    }
    for (int b = 2; b < kTotalBlocks; ++b) {
      if (used[b]) {
        int bit_idx = b - 2;
        int w_idx = 1 + (bit_idx / 32);
        int b_pos = bit_idx % 32;
        bwords[w_idx] &= ~(1u << b_pos);
      }
    }
    bwords[0] = bsum(bwords + 1, 127);
    for (int i = 0; i < 128; ++i) put_long(bm, i * 4, bwords[i]);
    std::copy(bm.begin(), bm.end(), img.begin() + kBitmapBlock * 512);
  }

  return true;
}

bool repair_and_enrich_driver_adf(std::vector<uint8_t>& adf, const std::string& fallback_label) {
  constexpr int kTotalBlocks = 1760;
  constexpr int kRootBlock = 880;
  constexpr int kBitmapBlock = 881;
  if (adf.size() != static_cast<size_t>(kTotalBlocks * 512)) return false;
  if (adf[0] != 'D' || adf[1] != 'O' || adf[2] != 'S') return false;

  const bool is_ffs = (adf[3] & 1u) != 0;
  const int rbase = kRootBlock * 512;
  if (get_long(adf, rbase + 0) != 2u || get_long(adf, rbase + 508) != 1u) return false;

  bool has_broken_parent = false;
  bool has_self_hash_loop = false;
  bool has_slash_filename = false;
  bool has_disk_info = false;
  bool has_uniconed_entry = false;
  int root_entries = 0;

  std::vector<std::string> root_names_lower;
  for (int h = 0; h < 72; ++h) {
    uint32_t cur = get_long(adf, rbase + 24 + h * 4);
    int guard = 0;
    while (cur >= 2 && cur < static_cast<uint32_t>(kTotalBlocks) && cur != kRootBlock && guard++ < 256) {
      int bbase = static_cast<int>(cur) * 512;
      if (get_long(adf, bbase + 0) != 2u) break;
      ++root_entries;
      uint8_t nl = adf[bbase + 432];
      std::string nm(reinterpret_cast<const char*>(adf.data() + bbase + 433), std::min<int>(nl, 30));
      if (nm.find('/') != std::string::npos) has_slash_filename = true;
      std::string low = to_lower_ascii(nm);
      root_names_lower.push_back(low);
      if (low == "disk.info") has_disk_info = true;
      uint32_t hchain = get_long(adf, bbase + 496);
      uint32_t parent = get_long(adf, bbase + 500);
      if (parent != static_cast<uint32_t>(kRootBlock)) has_broken_parent = true;
      if (hchain == static_cast<uint32_t>(kRootBlock) || hchain == cur) {
        has_self_hash_loop = true;
        break;
      }
      cur = hchain;
    }
  }
  for (const auto& nm : root_names_lower) {
    if (nm == "disk.info" || (nm.size() >= 5 && nm.substr(nm.size() - 5) == ".info")) continue;
    std::string want_info = nm + ".info";
    if (std::find(root_names_lower.begin(), root_names_lower.end(), want_info) == root_names_lower.end()) {
      has_uniconed_entry = true;
      break;
    }
  }

  // Also check if any orphan file headers exist in blocks 2..1759 that weren't reached from root hash table
  // (e.g. when two files hashed to the same bucket in an image where hash_chain had 880).
  int total_header_blocks = 0;
  for (int b = 2; b < kTotalBlocks; ++b) {
    if (b == kRootBlock || b == kBitmapBlock) continue;
    int bbase = b * 512;
    uint32_t t = get_long(adf, bbase + 0);
    uint32_t hk = get_long(adf, bbase + 4);
    uint32_t st = get_long(adf, bbase + 508);
    if (t == 2u && (hk == static_cast<uint32_t>(b) || hk == 0u) &&
        (st == 0xFFFFFFFDu || st == 2u) && adf[bbase + 432] >= 1 && adf[bbase + 432] <= 30) {
      ++total_header_blocks;
      uint8_t nl = adf[bbase + 432];
      std::string nm(reinterpret_cast<const char*>(adf.data() + bbase + 433), std::min<int>(nl, 30));
      if (nm.find('/') != std::string::npos) has_slash_filename = true;
      uint32_t p = get_long(adf, bbase + 500);
      uint32_t hc = get_long(adf, bbase + 496);
      if (p == 0 || hc == static_cast<uint32_t>(kRootBlock)) {
        has_broken_parent = true;
      }
    }
  }

  // Check for unlinked raw ASCII text at block 882 (e.g. bridge_*_install.adf)
  bool has_raw_text_882 = false;
  if (root_entries == 0 && total_header_blocks == 0) {
    int off882 = 882 * 512;
    if (adf[off882] >= 32 && adf[off882] < 127) {
      has_raw_text_882 = true;
    }
  }

  // Only skip if it is a complete bootable OS disk (many entries, no slash-in-filename, valid parents, and Disk.info)
  if (!has_broken_parent && !has_self_hash_loop && !has_raw_text_882 && !has_slash_filename &&
      has_disk_info && !has_uniconed_entry && total_header_blocks <= root_entries) {
    return false;
  }
  if (!has_broken_parent && !has_self_hash_loop && !has_raw_text_882 && !has_slash_filename &&
      total_header_blocks > 40) {
    return false;  // Full Workbench / OS system disk
  }

  // Extract volume label from Root block
  uint8_t rnl = adf[rbase + 432];
  std::string label(reinterpret_cast<const char*>(adf.data() + rbase + 433), std::min<int>(rnl, 30));
  if (label.empty()) label = fallback_label.empty() ? "Driver_Disk" : fallback_label;

  std::vector<LhaEntry> extracted;
  if (has_raw_text_882) {
    std::string raw_txt;
    for (size_t pos = 882u * 512u; pos < adf.size(); ++pos) {
      uint8_t ch = adf[pos];
      if (ch == 0) break;
      raw_txt.push_back(static_cast<char>(ch));
    }
    if (!raw_txt.empty()) {
      LhaEntry e1;
      e1.path = "ReadMe_Manual.txt";
      e1.data.assign(raw_txt.begin(), raw_txt.end());
      extracted.push_back(std::move(e1));

      std::string script =
          "; Amiga Bridgeboard / Co-Processor Expansion Setup Script\n"
          "Echo \"========================================================\"\n"
          "Echo \" " + label + " Expansion Driver & Documentation Disk\"\n"
          "Echo \"========================================================\"\n"
          "Type ReadMe_Manual.txt\n";
      LhaEntry e2;
      e2.path = "Install_" + label;
      e2.data.assign(script.begin(), script.end());
      extracted.push_back(std::move(e2));
    }
  } else {
    // Reconstruct directory paths for all ST_USERDIR (2) and ST_FILE (-3) header blocks
    struct HdrInfo {
      int blk = 0;
      bool is_dir = false;
      int parent_blk = kRootBlock;
      std::string name;
    };
    std::vector<HdrInfo> hdrs;
    for (int b = 2; b < kTotalBlocks; ++b) {
      if (b == kRootBlock || b == kBitmapBlock) continue;
      int bbase = b * 512;
      uint32_t t = get_long(adf, bbase + 0);
      uint32_t st = get_long(adf, bbase + 508);
      if (t != 2u || (st != 0xFFFFFFFDu && st != 2u)) continue;
      uint8_t nl = adf[bbase + 432];
      if (nl == 0 || nl > 30) continue;
      std::string nm(reinterpret_cast<const char*>(adf.data() + bbase + 433), nl);
      bool printable = true;
      for (unsigned char c : nm) {
        if (c < 32 || c == ':') { printable = false; break; }
      }
      if (!printable) continue;

      uint32_t p = get_long(adf, bbase + 500);
      uint32_t hc = get_long(adf, bbase + 496);
      int pblk = kRootBlock;
      if (p >= 2 && p < static_cast<uint32_t>(kTotalBlocks) && p != static_cast<uint32_t>(b)) {
        pblk = static_cast<int>(p);
      } else if (hc == static_cast<uint32_t>(kRootBlock)) {
        pblk = kRootBlock;
      }
      hdrs.push_back({b, st == 2u, pblk, nm});
    }

    // Also link children discovered in any ST_USERDIR hash tables whose parent field was 0
    for (const auto& d : hdrs) {
      if (!d.is_dir) continue;
      int dbase = d.blk * 512;
      for (int h = 0; h < 72; ++h) {
        uint32_t cur = get_long(adf, dbase + 24 + h * 4);
        int guard = 0;
        while (cur >= 2 && cur < static_cast<uint32_t>(kTotalBlocks) && cur != static_cast<uint32_t>(d.blk) && guard++ < 128) {
          for (auto& ch : hdrs) {
            if (ch.blk == static_cast<int>(cur) && ch.parent_blk == kRootBlock) {
              ch.parent_blk = d.blk;
            }
          }
          uint32_t nxt = get_long(adf, static_cast<int>(cur) * 512 + 496);
          if (nxt == static_cast<uint32_t>(d.blk) || nxt == static_cast<uint32_t>(kRootBlock) || nxt == cur) break;
          cur = nxt;
        }
      }
    }

    auto build_rel_path = [&](const HdrInfo& item) -> std::string {
      std::string path = item.name;
      int cur_p = item.parent_blk;
      int guard = 0;
      while (cur_p != kRootBlock && guard++ < 16) {
        bool found = false;
        for (const auto& d : hdrs) {
          if (d.is_dir && d.blk == cur_p) {
            path = d.name + "/" + path;
            cur_p = d.parent_blk;
            found = true;
            break;
          }
        }
        if (!found) break;
      }
      return path;
    };

    auto read_file_bytes = [&](int fblk) -> std::vector<uint8_t> {
      int fbase = fblk * 512;
      uint32_t fsize = get_long(adf, fbase + 324);
      std::vector<uint8_t> out;
      if (fsize == 0 || fsize > 900000u) return out;
      out.reserve(fsize);

      // Collect data block pointers from file header + extension blocks
      std::vector<uint32_t> dptrs;
      int cur_list_blk = fblk;
      int ext_guard = 0;
      while (cur_list_blk >= 2 && cur_list_blk < kTotalBlocks && ext_guard++ < 32) {
        int lbase = cur_list_blk * 512;
        uint32_t cnt = std::min<uint32_t>(72u, get_long(adf, lbase + 8));
        if (cnt == 0) {
          for (int i = 0; i < 72; ++i) {
            uint32_t db = get_long(adf, lbase + 24 + (71 - i) * 4);
            if (db >= 2 && db < static_cast<uint32_t>(kTotalBlocks)) dptrs.push_back(db);
          }
        } else {
          for (uint32_t i = 0; i < cnt; ++i) {
            uint32_t db = get_long(adf, lbase + 24 + static_cast<int>(71 - i) * 4);
            if (db >= 2 && db < static_cast<uint32_t>(kTotalBlocks)) dptrs.push_back(db);
          }
        }
        uint32_t ext = get_long(adf, lbase + 504);
        if (ext < 2 || ext >= static_cast<uint32_t>(kTotalBlocks) || ext == static_cast<uint32_t>(cur_list_blk)) break;
        cur_list_blk = static_cast<int>(ext);
      }

      if (!dptrs.empty()) {
        for (uint32_t db : dptrs) {
          if (out.size() >= fsize) break;
          int dbase = static_cast<int>(db) * 512;
          if (!is_ffs && get_long(adf, dbase + 0) == 8u) {
            uint32_t dsz = std::min<uint32_t>(488u, get_long(adf, dbase + 12));
            size_t take = std::min<size_t>(dsz, fsize - out.size());
            out.insert(out.end(), adf.begin() + dbase + 24, adf.begin() + dbase + 24 + take);
          } else {
            size_t take = std::min<size_t>(is_ffs ? 512u : 488u, fsize - out.size());
            int off = is_ffs ? 0 : 24;
            out.insert(out.end(), adf.begin() + dbase + off, adf.begin() + dbase + off + take);
          }
        }
      } else {
        // Fallback: follow OFS first_data (+16) -> next_data (+16) chain
        uint32_t db = get_long(adf, fbase + 16);
        int dguard = 0;
        while (db >= 2 && db < static_cast<uint32_t>(kTotalBlocks) && out.size() < fsize && dguard++ < 2000) {
          int dbase = static_cast<int>(db) * 512;
          uint32_t dsz = std::min<uint32_t>(488u, get_long(adf, dbase + 12));
          if (dsz == 0) dsz = std::min<uint32_t>(488u, static_cast<uint32_t>(fsize - out.size()));
          size_t take = std::min<size_t>(dsz, fsize - out.size());
          out.insert(out.end(), adf.begin() + dbase + 24, adf.begin() + dbase + 24 + take);
          db = get_long(adf, dbase + 16);
        }
      }
      return out;
    };

    for (const auto& h : hdrs) {
      LhaEntry e;
      e.path = build_rel_path(h);
      if (to_lower_ascii(normalize_lha_path(e.path)) == "s/startup-sequence") {
        e.path = "Install_" + label;
      }
      e.is_dir = h.is_dir;
      if (!h.is_dir) {
        e.data = read_file_bytes(h.blk);
      }
      extracted.push_back(std::move(e));
    }
  }

  if (extracted.empty()) return false;
  std::vector<uint8_t> rebuilt;
  if (!build_amiga_ofs_adf_bytes(label, extracted, rebuilt)) return false;
  adf = std::move(rebuilt);
  return true;
}

bool create_adf_from_lha(const std::string& lha_path, const std::string& out_adf_path,
                         std::string* out_volume_label) {
  std::vector<LhaEntry> entries;
  if (!extract_lha_file(lha_path, entries)) return false;

  std::string label = std::filesystem::path(lha_path).stem().string();
  for (char& c : label) {
    if (c == ':' || c == '/' || c == '\\' || static_cast<unsigned char>(c) < 32) c = '_';
  }
  if (label.empty()) label = "LHA_Drive";
  if (label.size() > 25) label.resize(25);
  if (out_volume_label) *out_volume_label = label;

  std::vector<uint8_t> img;
  if (!build_amiga_ofs_adf_bytes(label, entries, img)) return false;
  return save(out_adf_path, img);
}

std::vector<uint8_t> wrap_amiga_hunk_executable(const std::vector<uint8_t>& code_bytes) {
  // If already an AmigaDOS Hunk executable ($000003F3), return as-is.
  if (code_bytes.size() >= 32 && code_bytes[0] == 0x00 && code_bytes[1] == 0x00 &&
      code_bytes[2] == 0x03 && code_bytes[3] == 0xF3) {
    return code_bytes;
  }
  const uint32_t nlongs = static_cast<uint32_t>((code_bytes.size() + 3u) / 4u);
  std::vector<uint8_t> out(32u + nlongs * 4u + 4u, 0);
  put_long(out, 0, 0x000003F3u);   // HUNK_HEADER
  put_long(out, 4, 0u);            // No resident library names
  put_long(out, 8, 1u);            // Table size = 1 hunk
  put_long(out, 12, 0u);           // First hunk = 0
  put_long(out, 16, 0u);           // Last hunk = 0
  put_long(out, 20, nlongs);       // Hunk 0 size in longwords
  put_long(out, 24, 0x000003E9u);  // HUNK_CODE
  put_long(out, 28, nlongs);       // Code size in longwords
  if (!code_bytes.empty()) {
    std::memcpy(out.data() + 32, code_bytes.data(), code_bytes.size());
  }
  put_long(out, 32 + static_cast<int>(nlongs * 4u), 0x000003F2u);  // HUNK_END
  return out;
}

bool create_adf_with_assembled_code(const std::string& out_adf_path, const std::string& prog_name,
                                    const std::vector<uint8_t>& code_bytes, const std::string& asm_source,
                                    bool as_bootblock) {
  std::string clean_name = prog_name.empty() ? "program" : prog_name;
  for (char& c : clean_name) {
    if (c == ':' || c == '/' || c == '\\' || c == ' ' || static_cast<unsigned char>(c) < 32) c = '_';
  }
  if (clean_name.size() > 20) clean_name.resize(20);

  std::vector<uint8_t> hunk_exe = wrap_amiga_hunk_executable(code_bytes);
  std::vector<LhaEntry> entries;
  entries.push_back({clean_name, "Assembled 680x0 AmigaDOS Executable", false, hunk_exe});
  entries.push_back({"C/" + clean_name, "Assembled 680x0 CLI Command", false, hunk_exe});
  entries.push_back({clean_name + ".bin", "Raw 680x0 Machine Code Binary", false, code_bytes});
  if (!asm_source.empty()) {
    std::vector<uint8_t> src_bytes(asm_source.begin(), asm_source.end());
    entries.push_back({clean_name + ".asm", "680x0 Assembly Source Code", false, std::move(src_bytes)});
  }

  std::vector<uint8_t> img;
  if (!build_amiga_ofs_adf_bytes(clean_name + "_Disk", entries, img)) return false;

  // Populate bootblock (sectors 0..1 = 1024 bytes) and compute 32-bit ones'-complement checksum at offset 4..7.
  put_long(img, 0, 0x444F5300u);  // "DOS\0"
  put_long(img, 4, 0u);
  put_long(img, 8, 880u);         // Root block = 880
  if (as_bootblock && !code_bytes.empty()) {
    if (code_bytes.size() >= 12 && code_bytes[0] == 'D' && code_bytes[1] == 'O' && code_bytes[2] == 'S') {
      size_t copy_n = std::min<size_t>(1024u, code_bytes.size());
      std::memcpy(img.data(), code_bytes.data(), copy_n);
      put_long(img, 4, 0u);
    } else {
      size_t copy_n = std::min<size_t>(1012u, code_bytes.size());
      std::memcpy(img.data() + 12, code_bytes.data(), copy_n);
    }
  } else {
    // Standard AmigaDOS 1.3/2.0/3.1 bootblock code: OpenResident("dos.library")
    static const uint8_t kStdBootCode[] = {
        0x43, 0xFA, 0x00, 0x18, 0x4E, 0xAE, 0xFF, 0xA0, 0x4A, 0x80, 0x67, 0x0A,
        0x20, 0x40, 0x20, 0x68, 0x00, 0x16, 0x70, 0x00, 0x4E, 0x75, 0x70, 0xFF,
        0x4E, 0x75, 0x64, 0x6F, 0x73, 0x2E, 0x6C, 0x69, 0x62, 0x72, 0x61, 0x72,
        0x79, 0x00
    };
    std::memcpy(img.data() + 12, kStdBootCode, sizeof(kStdBootCode));
  }
  uint32_t bb_sum = 0;
  for (int i = 0; i < 256; ++i) {
    if (i == 1) continue;
    uint32_t w = get_long(img, i * 4);
    uint32_t next = bb_sum + w;
    if (next < bb_sum) ++next;
    bb_sum = next;
  }
  put_long(img, 4, ~bb_sum);

  return save(out_adf_path, img);
}

namespace {

// --- Native Amiga .DMS (Disk Masher System) Decompressor (Modes 0..6: NOCOMP, RLE, QUICK, MEDIUM, DEEP, HEAVY1/2) ---

static const uint8_t kDmsDCode[256] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02,
    0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03,
    0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05,
    0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x09, 0x09, 0x09, 0x09, 0x09, 0x09, 0x09, 0x09,
    0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0A, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B, 0x0B,
    0x0C, 0x0C, 0x0C, 0x0C, 0x0D, 0x0D, 0x0D, 0x0D, 0x0E, 0x0E, 0x0E, 0x0E, 0x0F, 0x0F, 0x0F, 0x0F,
    0x10, 0x10, 0x10, 0x10, 0x11, 0x11, 0x11, 0x11, 0x12, 0x12, 0x12, 0x12, 0x13, 0x13, 0x13, 0x13,
    0x14, 0x14, 0x14, 0x14, 0x15, 0x15, 0x15, 0x15, 0x16, 0x16, 0x16, 0x16, 0x17, 0x17, 0x17, 0x17,
    0x18, 0x18, 0x19, 0x19, 0x1A, 0x1A, 0x1B, 0x1B, 0x1C, 0x1C, 0x1D, 0x1D, 0x1E, 0x1E, 0x1F, 0x1F,
    0x20, 0x20, 0x21, 0x21, 0x22, 0x22, 0x23, 0x23, 0x24, 0x24, 0x25, 0x25, 0x26, 0x26, 0x27, 0x27,
    0x28, 0x28, 0x29, 0x29, 0x2A, 0x2A, 0x2B, 0x2B, 0x2C, 0x2C, 0x2D, 0x2D, 0x2E, 0x2E, 0x2F, 0x2F,
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F,
};

static const uint8_t kDmsDLen[256] = {
    0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03,
    0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03,
    0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04,
    0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04,
    0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04,
    0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05,
    0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05,
    0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05,
    0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05, 0x05,
    0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06,
    0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06,
    0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06, 0x06,
    0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07,
    0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07,
    0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07, 0x07,
    0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08,
};

struct DmsUnpacker {
  static constexpr int kNC = 510;
  static constexpr int kNPT = 20;
  static constexpr int kN1 = 510;
  static constexpr int kOffset = 253;

  static constexpr int kDeepF = 60;
  static constexpr int kDeepThreshold = 2;
  static constexpr int kDeepNChar = 256 - kDeepThreshold + kDeepF;
  static constexpr int kDeepT = kDeepNChar * 2 - 1;
  static constexpr int kDeepR = kDeepT - 1;
  static constexpr uint16_t kDeepMaxFreq = 0x8000;

  std::vector<uint8_t> text;
  uint16_t quick_text_loc = 251;
  uint16_t medium_text_loc = 0x3fbe;
  uint16_t deep_text_loc = 0x3fc4;
  uint16_t heavy_text_loc = 0;
  bool init_deep_tabs = true;

  uint16_t freq[kDeepT + 1]{};
  uint16_t prnt[kDeepT + kDeepNChar]{};
  uint16_t son[kDeepT]{};

  uint16_t left[2 * kNC - 1 + 16]{};
  uint16_t right[2 * kNC - 1 + 32]{};
  uint8_t c_len[kNC]{};
  uint8_t pt_len[kNPT]{};
  uint16_t c_table[4096]{};
  uint16_t pt_table[256]{};
  uint16_t lastlen = 0;
  uint16_t np = 14;

  // Bitreader state
  const uint8_t* indata = nullptr;
  const uint8_t* inend = nullptr;
  uint32_t bitbuf = 0;
  int bitcount = 0;

  // maketbl state
  int16_t tbl_c = 0;
  uint16_t tbl_n = 0, tbl_siz = 0, tbl_len = 0, tbl_depth = 0, tbl_maxdepth = 0, tbl_avail = 0;
  uint16_t tbl_codeword = 0, tbl_bit = 0, tbl_err = 0;
  uint16_t* tbl_ptr = nullptr;
  const uint8_t* tbl_blen = nullptr;

  DmsUnpacker() : text(32768, 0) { init_decrunchers(); }

  void init_decrunchers() {
    std::fill(text.begin(), text.end(), 0);
    quick_text_loc = 251;
    medium_text_loc = 0x3fbe;
    deep_text_loc = 0x3fc4;
    heavy_text_loc = 0;
    init_deep_tabs = true;
  }

  void initbitbuf(const uint8_t* in, size_t len) {
    indata = in;
    inend = in + len;
    bitbuf = 0;
    bitcount = 0;
    dropbits(0);
  }

  uint16_t getbits(int n) const {
    if (n <= 0) return 0;
    return static_cast<uint16_t>((bitbuf >> (bitcount - n)) & ((1u << n) - 1u));
  }

  void dropbits(int n) {
    bitcount -= n;
    if (bitcount < 0) bitcount = 0;
    bitbuf &= (bitcount == 0) ? 0u : ((1u << bitcount) - 1u);
    while (bitcount < 16) {
      uint8_t b = (indata < inend) ? *indata++ : 0;
      bitbuf = (bitbuf << 8) | b;
      bitcount += 8;
    }
  }

  uint16_t mktbl() {
    uint16_t i = 0;
    if (tbl_err) return 0;
    if (tbl_len == tbl_depth) {
      while (++tbl_c < static_cast<int16_t>(tbl_n)) {
        if (tbl_blen[tbl_c] == tbl_len) {
          i = tbl_codeword;
          tbl_codeword += tbl_bit;
          if (tbl_codeword > tbl_siz) {
            tbl_err = 1;
            return 0;
          }
          while (i < tbl_codeword) tbl_ptr[i++] = static_cast<uint16_t>(tbl_c);
          return static_cast<uint16_t>(tbl_c);
        }
      }
      tbl_c = -1;
      tbl_len++;
      tbl_bit >>= 1;
    }
    tbl_depth++;
    if (tbl_depth < tbl_maxdepth) {
      mktbl();
      mktbl();
    } else if (tbl_depth > 32) {
      tbl_err = 2;
      return 0;
    } else {
      i = tbl_avail++;
      if (i >= 2 * tbl_n - 1) {
        tbl_err = 3;
        return 0;
      }
      left[i] = mktbl();
      right[i] = mktbl();
      if (tbl_codeword >= tbl_siz) {
        tbl_err = 4;
        return 0;
      }
      if (tbl_depth == tbl_maxdepth) tbl_ptr[tbl_codeword++] = i;
    }
    tbl_depth--;
    return i;
  }

  uint16_t make_table(uint16_t nchar, const uint8_t* bitlen, uint16_t tablebits, uint16_t* table) {
    tbl_n = tbl_avail = nchar;
    tbl_blen = bitlen;
    tbl_ptr = table;
    tbl_siz = static_cast<uint16_t>(1u << tablebits);
    tbl_bit = static_cast<uint16_t>(tbl_siz / 2);
    tbl_maxdepth = static_cast<uint16_t>(tablebits + 1);
    tbl_depth = tbl_len = 1;
    tbl_c = -1;
    tbl_codeword = 0;
    tbl_err = 0;
    mktbl();
    if (tbl_err) return tbl_err;
    mktbl();
    if (tbl_err) return tbl_err;
    if (tbl_codeword != tbl_siz) return 5;
    return 0;
  }

  static bool unpack_rle(const uint8_t* in, size_t in_len, uint8_t* out, size_t origsize) {
    const uint8_t* inend = in + in_len;
    uint8_t* outend = out + origsize;
    while (out < outend && in < inend) {
      uint8_t a = *in++;
      if (a != 0x90) {
        *out++ = a;
      } else {
        if (in >= inend) break;
        uint8_t b = *in++;
        if (b == 0) {
          *out++ = a;
        } else {
          if (in >= inend) return false;
          a = *in++;
          size_t n = b;
          if (b == 0xff) {
            if (in + 1 >= inend) return false;
            n = (static_cast<size_t>(in[0]) << 8) | in[1];
            in += 2;
          }
          if (out + n > outend) return false;
          std::memset(out, a, n);
          out += n;
        }
      }
    }
    return out == outend;
  }

  void unpack_quick(const uint8_t* in, size_t in_len, uint8_t* out, size_t origsize) {
    initbitbuf(in, in_len);
    uint8_t* outend = out + origsize;
    while (out < outend) {
      if (getbits(1) != 0) {
        dropbits(1);
        uint8_t b = static_cast<uint8_t>(getbits(8));
        dropbits(8);
        *out++ = text[quick_text_loc++ & 0xff] = b;
      } else {
        dropbits(1);
        uint16_t j = static_cast<uint16_t>(getbits(2) + 2);
        dropbits(2);
        uint16_t i = static_cast<uint16_t>(quick_text_loc - getbits(8) - 1);
        dropbits(8);
        while (j-- && out < outend) {
          *out++ = text[quick_text_loc++ & 0xff] = text[i++ & 0xff];
        }
      }
    }
    quick_text_loc = static_cast<uint16_t>((quick_text_loc + 5) & 0xff);
  }

  void unpack_medium(const uint8_t* in, size_t in_len, uint8_t* out, size_t origsize) {
    initbitbuf(in, in_len);
    uint8_t* outend = out + origsize;
    while (out < outend) {
      if (getbits(1) != 0) {
        dropbits(1);
        uint8_t b = static_cast<uint8_t>(getbits(8));
        dropbits(8);
        *out++ = text[medium_text_loc++ & 0x3fff] = b;
      } else {
        dropbits(1);
        uint16_t c = getbits(8);
        dropbits(8);
        uint16_t j = static_cast<uint16_t>(kDmsDCode[c] + 3);
        uint8_t u = kDmsDLen[c];
        c = static_cast<uint16_t>(((c << u) | getbits(u)) & 0xff);
        dropbits(u);
        u = kDmsDLen[c];
        c = static_cast<uint16_t>((kDmsDCode[c] << 8) | (((c << u) | getbits(u)) & 0xff));
        dropbits(u);
        uint16_t i = static_cast<uint16_t>(medium_text_loc - c - 1);
        while (j-- && out < outend) {
          *out++ = text[medium_text_loc++ & 0x3fff] = text[i++ & 0x3fff];
        }
      }
    }
    medium_text_loc = static_cast<uint16_t>((medium_text_loc + 66) & 0x3fff);
  }

  void init_deep_tables() {
    for (uint16_t i = 0; i < kDeepNChar; ++i) {
      freq[i] = 1;
      son[i] = static_cast<uint16_t>(i + kDeepT);
      prnt[i + kDeepT] = i;
    }
    uint16_t i = 0, j = kDeepNChar;
    while (j <= kDeepR) {
      freq[j] = static_cast<uint16_t>(freq[i] + freq[i + 1]);
      son[j] = i;
      prnt[i] = prnt[i + 1] = j;
      i += 2;
      j++;
    }
    freq[kDeepT] = 0xffff;
    prnt[kDeepR] = 0;
    init_deep_tabs = false;
  }

  void reconst_deep() {
    uint16_t j = 0;
    for (uint16_t i = 0; i < kDeepT; ++i) {
      if (son[i] >= kDeepT) {
        freq[j] = static_cast<uint16_t>((freq[i] + 1) / 2);
        son[j] = son[i];
        j++;
      }
    }
    for (uint16_t i = 0, jj = kDeepNChar; jj < kDeepT; i += 2, jj++) {
      uint16_t k = static_cast<uint16_t>(i + 1);
      uint16_t f = freq[jj] = static_cast<uint16_t>(freq[i] + freq[k]);
      for (k = static_cast<uint16_t>(jj - 1); f < freq[k]; k--) {}
      k++;
      size_t l = (jj - k) * sizeof(uint16_t);
      std::memmove(&freq[k + 1], &freq[k], l);
      freq[k] = f;
      std::memmove(&son[k + 1], &son[k], l);
      son[k] = i;
    }
    for (uint16_t i = 0; i < kDeepT; ++i) {
      uint16_t k = son[i];
      if (k >= kDeepT) prnt[k] = i;
      else prnt[k] = prnt[k + 1] = i;
    }
  }

  void update_deep(uint16_t c) {
    if (freq[kDeepR] == kDeepMaxFreq) reconst_deep();
    c = prnt[c + kDeepT];
    do {
      uint16_t k = ++freq[c];
      uint16_t l = static_cast<uint16_t>(c + 1);
      if (k > freq[l]) {
        while (k > freq[++l]) {}
        l--;
        freq[c] = freq[l];
        freq[l] = k;
        uint16_t i = son[c];
        prnt[i] = l;
        if (i < kDeepT) prnt[i + 1] = l;
        uint16_t j = son[l];
        son[l] = i;
        prnt[j] = c;
        if (j < kDeepT) prnt[j + 1] = c;
        son[c] = j;
        c = l;
      }
      c = prnt[c];
    } while (c != 0);
  }

  void unpack_deep(const uint8_t* in, size_t in_len, uint8_t* out, size_t origsize) {
    initbitbuf(in, in_len);
    if (init_deep_tabs) init_deep_tables();
    uint8_t* outend = out + origsize;
    while (out < outend) {
      uint16_t c = son[kDeepR];
      while (c < kDeepT) {
        c = son[c + getbits(1)];
        dropbits(1);
      }
      c -= kDeepT;
      update_deep(c);
      if (c < 256) {
        *out++ = text[deep_text_loc++ & 0x3fff] = static_cast<uint8_t>(c);
      } else {
        uint16_t j = static_cast<uint16_t>(c - 255 + kDeepThreshold);
        uint16_t ii = getbits(8);
        dropbits(8);
        uint16_t pos_c = static_cast<uint16_t>(kDmsDCode[ii] << 8);
        uint8_t dlen = kDmsDLen[ii];
        ii = static_cast<uint16_t>(((ii << dlen) | getbits(dlen)) & 0xff);
        dropbits(dlen);
        uint16_t i = static_cast<uint16_t>(deep_text_loc - (pos_c | ii) - 1);
        while (j-- && out < outend) {
          *out++ = text[deep_text_loc++ & 0x3fff] = text[i++ & 0x3fff];
        }
      }
    }
    deep_text_loc = static_cast<uint16_t>((deep_text_loc + 60) & 0x3fff);
  }

  bool read_tree_c() {
    uint16_t n = getbits(9);
    dropbits(9);
    if (n > 0) {
      if (n > kNC) return false;
      for (uint16_t i = 0; i < n; ++i) {
        c_len[i] = static_cast<uint8_t>(getbits(5));
        dropbits(5);
      }
      for (uint16_t i = n; i < kNC; ++i) c_len[i] = 0;
      if (make_table(kNC, c_len, 12, c_table)) return false;
    } else {
      n = getbits(9);
      dropbits(9);
      std::memset(c_len, 0, sizeof(c_len));
      for (int i = 0; i < 4096; ++i) c_table[i] = n;
    }
    return true;
  }

  bool read_tree_p() {
    uint16_t n = getbits(5);
    dropbits(5);
    if (n > 0) {
      if (n > np) return false;
      for (uint16_t i = 0; i < n; ++i) {
        pt_len[i] = static_cast<uint8_t>(getbits(4));
        dropbits(4);
      }
      for (uint16_t i = n; i < np; ++i) pt_len[i] = 0;
      if (make_table(np, pt_len, 8, pt_table)) return false;
    } else {
      n = getbits(5);
      dropbits(5);
      std::memset(pt_len, 0, sizeof(pt_len));
      for (int i = 0; i < 256; ++i) pt_table[i] = n;
    }
    return true;
  }

  uint16_t decode_c() {
    uint16_t j = c_table[getbits(12)];
    if (j < kN1) {
      dropbits(c_len[j]);
    } else {
      dropbits(12);
      uint16_t i = getbits(16);
      uint16_t m = 0x8000;
      int guard = 0;
      do {
        if (j >= 2 * kNC - 1 + 16) return 0;
        if (i & m) j = right[j];
        else j = left[j];
        m >>= 1;
      } while (j >= kN1 && ++guard < 32);
      if (j < kN1 && c_len[j] > 12) dropbits(c_len[j] - 12);
    }
    return j;
  }

  uint16_t decode_p() {
    uint16_t j = pt_table[getbits(8)];
    if (j < np) {
      dropbits(pt_len[j]);
    } else {
      dropbits(8);
      uint16_t i = getbits(16);
      uint16_t m = 0x8000;
      int guard = 0;
      do {
        if (j >= 2 * kNC - 1 + 16) return 0;
        if (i & m) j = right[j];
        else j = left[j];
        m >>= 1;
      } while (j >= np && ++guard < 32);
      if (j < np && pt_len[j] > 8) dropbits(pt_len[j] - 8);
    }
    if (j != np - 1) {
      if (j > 0) {
        uint16_t bits = static_cast<uint16_t>(j - 1);
        j = static_cast<uint16_t>(getbits(bits) | (1u << bits));
        dropbits(bits);
      }
      lastlen = j;
    }
    return lastlen;
  }

  bool unpack_heavy(const uint8_t* in, size_t in_len, uint8_t* out, uint8_t flags, size_t origsize) {
    uint16_t bitmask;
    if (flags & 8) {
      np = 15;
      bitmask = 0x1fff;
    } else {
      np = 14;
      bitmask = 0x0fff;
    }
    initbitbuf(in, in_len);
    if (flags & 2) {
      if (!read_tree_c()) return false;
      if (!read_tree_p()) return false;
    }
    uint8_t* outend = out + origsize;
    while (out < outend) {
      uint16_t c = decode_c();
      if (c < 256) {
        *out++ = text[heavy_text_loc++ & bitmask] = static_cast<uint8_t>(c);
      } else {
        uint16_t j = static_cast<uint16_t>(c - kOffset);
        uint16_t i = static_cast<uint16_t>(heavy_text_loc - decode_p() - 1);
        while (j-- && out < outend) {
          *out++ = text[heavy_text_loc++ & bitmask] = text[i++ & bitmask];
        }
      }
    }
    return true;
  }
};

}  // namespace

bool decompress_dms_archive(const std::vector<uint8_t>& dms_bytes, std::vector<uint8_t>& out_adf) {
  out_adf.clear();
  if (dms_bytes.size() < 56) return false;

  // If the file is already a raw 880 KB or 1.76 MB ADF image with a .dms extension, pass it through directly
  if ((dms_bytes.size() == 901120u || dms_bytes.size() == 1802240u) &&
      dms_bytes[0] == 'D' && dms_bytes[1] == 'O' && dms_bytes[2] == 'S') {
    out_adf = dms_bytes;
    return true;
  }
  if (dms_bytes[0] != 'D' || dms_bytes[1] != 'M' || dms_bytes[2] != 'S' || dms_bytes[3] != '!') {
    return false;
  }

  const uint16_t geninfo = (static_cast<uint16_t>(dms_bytes[10]) << 8) | dms_bytes[11];
  const bool is_hd = (geninfo & 16u) != 0;
  const size_t disk_size = is_hd ? 1802240u : 901120u;
  out_adf.assign(disk_size, 0);

  DmsUnpacker unpacker;
  std::vector<uint8_t> b1(32768, 0);
  std::vector<uint8_t> b2(32768, 0);

  size_t pos = 56;
  int unpacked_tracks = 0;

  while (pos + 20 <= dms_bytes.size()) {
    const uint8_t* th = dms_bytes.data() + pos;
    if (th[0] != 'T' || th[1] != 'R') break;

    uint16_t track_num = (static_cast<uint16_t>(th[2]) << 8) | th[3];
    uint16_t pklen1 = (static_cast<uint16_t>(th[6]) << 8) | th[7];
    uint16_t pklen2 = (static_cast<uint16_t>(th[8]) << 8) | th[9];
    uint16_t unpklen = (static_cast<uint16_t>(th[10]) << 8) | th[11];
    uint8_t flags = th[12];
    uint8_t cmode = th[13];

    pos += 20;
    if (pos + pklen1 > dms_bytes.size()) break;
    if (pklen1 > 32000 || pklen2 > 32000 || unpklen > 32000) break;

    std::memcpy(b1.data(), dms_bytes.data() + pos, pklen1);
    pos += pklen1;

    // Skip banner/FILE_ID.DIZ tracks (track 80, 0xFFFF, or 1024-byte fake bootblock)
    if (track_num >= 80 || unpklen <= 2048) {
      continue;
    }

    bool ok = true;
    switch (cmode) {
      case 0:
        if (unpklen <= pklen1) std::memcpy(b2.data(), b1.data(), unpklen);
        else ok = false;
        break;
      case 1:
        ok = DmsUnpacker::unpack_rle(b1.data(), pklen1, b2.data(), unpklen);
        break;
      case 2:
        unpacker.unpack_quick(b1.data(), pklen1, b2.data(), pklen2);
        ok = DmsUnpacker::unpack_rle(b2.data(), pklen2, b1.data(), unpklen);
        if (ok) std::memcpy(b2.data(), b1.data(), unpklen);
        break;
      case 3:
        unpacker.unpack_medium(b1.data(), pklen1, b2.data(), pklen2);
        ok = DmsUnpacker::unpack_rle(b2.data(), pklen2, b1.data(), unpklen);
        if (ok) std::memcpy(b2.data(), b1.data(), unpklen);
        break;
      case 4:
        unpacker.unpack_deep(b1.data(), pklen1, b2.data(), pklen2);
        ok = DmsUnpacker::unpack_rle(b2.data(), pklen2, b1.data(), unpklen);
        if (ok) std::memcpy(b2.data(), b1.data(), unpklen);
        break;
      case 5:
      case 6: {
        uint8_t hflags = (cmode == 5) ? static_cast<uint8_t>(flags & 7u) : static_cast<uint8_t>(flags | 8u);
        size_t stage1_len = (flags & 4u) ? pklen2 : unpklen;
        ok = unpacker.unpack_heavy(b1.data(), pklen1, b2.data(), hflags, stage1_len);
        if (ok && (flags & 4u)) {
          ok = DmsUnpacker::unpack_rle(b2.data(), pklen2, b1.data(), unpklen);
          if (ok) std::memcpy(b2.data(), b1.data(), unpklen);
        }
        break;
      }
      default:
        ok = false;
        break;
    }

    if (!(flags & 1u)) {
      unpacker.init_decrunchers();
    }

    if (ok) {
      size_t track_off = static_cast<size_t>(track_num) * (is_hd ? 22528u : 11264u);
      if (track_off + unpklen <= out_adf.size()) {
        std::memcpy(out_adf.data() + track_off, b2.data(), unpklen);
        ++unpacked_tracks;
      }
    }
  }

  return unpacked_tracks > 0;
}

bool convert_dms_to_adf(const std::string& dms_path, const std::string& out_adf_path) {
  std::vector<uint8_t> dms_bytes;
  if (!read_all_bytes(dms_path, dms_bytes)) return false;
  std::vector<uint8_t> adf_bytes;
  if (!decompress_dms_archive(dms_bytes, adf_bytes)) return false;
  return save(out_adf_path, adf_bytes);
}

bool create_freedos_20mb_hd(const std::string& out_img_path) {
  constexpr size_t kTotalBytes = 20u * 1024u * 1024u;  // 20 MB = 40,960 sectors
  constexpr uint32_t kTotalSectors = 40960u;
  constexpr uint32_t kPartStartLba = 63u;
  constexpr uint32_t kPartSectors = kTotalSectors - kPartStartLba;  // 40,897 sectors
  std::vector<uint8_t> img(kTotalBytes, 0);

  // 1. Master Boot Record (LBA 0)
  img[446 + 0] = 0x80;  // Active bootable partition
  img[446 + 1] = 1;     // Start head
  img[446 + 2] = 1;     // Start sector
  img[446 + 3] = 0;     // Start cylinder
  img[446 + 4] = 0x06;  // Partition type 0x06 = FAT16
  img[446 + 5] = 15;    // End head
  img[446 + 6] = 63;    // End sector
  img[446 + 7] = 40;    // End cylinder
  put_le32(&img[446 + 8], kPartStartLba);
  put_le32(&img[446 + 12], kPartSectors);
  img[510] = 0x55;
  img[511] = 0xAA;

  // 2. FAT16 Partition Boot Record (LBA 63)
  uint8_t* vbr = img.data() + kPartStartLba * 512u;
  vbr[0] = 0xEB; vbr[1] = 0x3C; vbr[2] = 0x90;
  std::memcpy(vbr + 3, "FRDOS5.1", 8);
  put_le16(vbr + 11, 512);   // Bytes per sector
  vbr[13] = 4;               // Sectors per cluster (2 KB clusters)
  put_le16(vbr + 14, 1);     // Reserved sectors
  vbr[16] = 2;               // Number of FATs
  put_le16(vbr + 17, 512);   // Max root directory entries (32 sectors)
  put_le16(vbr + 19, static_cast<uint16_t>(kPartSectors));
  vbr[21] = 0xF8;            // Media descriptor (Hard disk)
  put_le16(vbr + 22, 42);    // Sectors per FAT
  put_le16(vbr + 24, 63);    // Sectors per track
  put_le16(vbr + 26, 16);    // Heads
  put_le32(vbr + 28, kPartStartLba);
  put_le32(vbr + 32, kPartSectors);
  vbr[36] = 0x80;            // Drive number (C:)
  vbr[38] = 0x29;            // Extended boot signature
  put_le32(vbr + 39, 0x19920513u);
  std::memcpy(vbr + 43, "FREEDOS20M ", 11);
  std::memcpy(vbr + 54, "FAT16   ", 8);
  vbr[510] = 0x55;
  vbr[511] = 0xAA;

  // 3. FAT1 and FAT2 tables (LBA 64..105 and LBA 106..147)
  uint8_t* fat1 = img.data() + (kPartStartLba + 1u) * 512u;
  uint8_t* fat2 = img.data() + (kPartStartLba + 43u) * 512u;
  put_le16(fat1 + 0, 0xFFF8u);
  put_le16(fat1 + 2, 0xFFFFu);

  // Root directory starts at LBA 63 + 1 + 84 = LBA 148 (32 sectors = 512 entries)
  // Data clusters (cluster 2+) start at LBA 148 + 32 = LBA 180
  uint8_t* root_dir = img.data() + (kPartStartLba + 85u) * 512u;
  const uint32_t data_start_lba = kPartStartLba + 117u;
  uint16_t next_cluster = 2;
  int dir_idx = 0;

  auto add_dos_entry = [&](const char* name8, const char* ext3, uint8_t attr, const std::string& content) {
    if (dir_idx >= 512) return;
    uint8_t* de = root_dir + dir_idx * 32;
    ++dir_idx;
    std::memset(de, ' ', 11);
    std::memcpy(de, name8, std::min<size_t>(8, std::strlen(name8)));
    std::memcpy(de + 8, ext3, std::min<size_t>(3, std::strlen(ext3)));
    de[11] = attr;
    put_le16(de + 22, 0x6000u);  // 12:00:00
    put_le16(de + 24, 0x5C72u);  // Date
    if (attr == 0x08) return;    // Volume label
    uint16_t start_cl = next_cluster;
    size_t rem = content.size();
    size_t pos = 0;
    uint16_t cl = start_cl;
    do {
      uint32_t cl_lba = data_start_lba + static_cast<uint32_t>(cl - 2) * 4u;
      size_t chunk = std::min<size_t>(2048u, rem);
      if (chunk > 0 && (cl_lba + 4u) * 512u <= img.size()) {
        std::memcpy(img.data() + cl_lba * 512u, content.data() + pos, chunk);
      }
      pos += chunk;
      rem -= chunk;
      uint16_t next_c = (rem > 0) ? static_cast<uint16_t>(cl + 1) : 0xFFFFu;
      put_le16(fat1 + cl * 2, next_c);
      cl = static_cast<uint16_t>(cl + 1);
    } while (rem > 0);
    next_cluster = cl;
    put_le16(de + 26, start_cl);
    put_le32(de + 28, static_cast<uint32_t>(content.size()));
  };

  add_dos_entry("FREEDOS2", "0M ", 0x08, "");  // Volume label FREEDOS20M
  add_dos_entry("KERNEL  ", "SYS", 0x27,
                "FreeDOS Kernel 2043 (Amiga Bridgeboard / Janus / ATonce / GoldenGate Edition)\r\n");
  add_dos_entry("COMMAND ", "COM", 0x20,
                "FreeCOM v0.85a - FreeDOS Command Interpreter for Amiga PC Bridgeboards\r\n");
  add_dos_entry("FDCONFIG", "SYS", 0x20,
                "DOS=HIGH,UMB\r\nFILES=40\r\nBUFFERS=20\r\n"
                "DEVICE=C:\\AMIGACD.SYS /D:AMIGACD0\r\n"
                "DEVICE=C:\\JDISK.SYS\r\n");
  add_dos_entry("CONFIG  ", "SYS", 0x20,
                "DOS=HIGH,UMB\r\nFILES=40\r\nBUFFERS=20\r\n"
                "DEVICE=C:\\AMIGACD.SYS /D:AMIGACD0\r\n");
  add_dos_entry("AUTOEXEC", "BAT", 0x20,
                "@ECHO OFF\r\n"
                "PROMPT $P$G\r\n"
                "PATH C:\\;D:\\\r\n"
                "ECHO Booting FreeDOS 1.3 on Amiga Bridgeboard (20 MB Hard Disk C:)...\r\n"
                "LH MSCDEX /D:AMIGACD0 /L:E\r\n"
                "JLINK D: /HOST\r\n"
                "VER\r\n");
  add_dos_entry("JLINK   ", "EXE", 0x20,
                "Commodore Janus / Bridgeboard Host Drive Linker v2.1 (Maps Host Transfer Folder to D:)\r\n");
  add_dos_entry("AMIGACD ", "SYS", 0x20,
                "Amiga Bridgeboard CD-ROM Redirector Driver (AMIGACD0 -> E:)\r\n");
  add_dos_entry("ARED    ", "EXE", 0x20,
                "Amiga Bridgeboard Shared Drive Redirector (ARED v2.1)\r\n");
  add_dos_entry("AWI     ", "COM", 0x20,
                "ATonce / GoldenGate / GVP PC286 Window & Display Setup Utility\r\n");
  add_dos_entry("README  ", "TXT", 0x20,
                "======================================================================\r\n"
                "FREEDOS 20 MB HARD DISK (C:) FOR AMIGA PC BRIDGEBOARDS\r\n"
                "======================================================================\r\n"
                "Drive C: - 20 MB Pre-Installed FreeDOS Boot Hard Drive (FAT16)\r\n"
                "Drive D: - Host Windows Folder Transfer Drive (pc_shared/)\r\n"
                "Drive E: - Emulated Amiga CD-ROM Drive Bridge (AMIGACD0)\r\n"
                "\r\n"
                "Available Commands in the PC Bridgeboard Console:\r\n"
                "  DIR [C:|D:|E:]  - List files on FreeDOS HD (C:), Host Folder (D:), or CD-ROM (E:)\r\n"
                "  C: / D: / E:    - Switch active drive between C:, D:, and E:\r\n"
                "  TYPE <file>     - Display contents of a text file on C:, D:, or E:\r\n"
                "  COPY <a> <b>    - Copy files between C: (FreeDOS) and D: (Host Windows Folder)\r\n"
                "  VER / MEM / VOL - Display FreeDOS version, PC memory, and volume info\r\n"
                "  JLINK / FDISK   - Inspect Bridgeboard Janus drives and partition table\r\n"
                "  CLS / HELP      - Clear screen or list commands\r\n"
                "======================================================================\r\n");

  std::memcpy(fat2, fat1, 42u * 512u);
  return save(out_img_path, img);
}

bool create_hdf_from_host_folder(const std::string& folder_path, const std::string& out_hdf_path,
                                 const std::string& vol_label, int size_mb) {
  namespace fs = std::filesystem;
  std::error_code ec;
  if (folder_path.empty() || !fs::exists(fs::path(folder_path), ec)) return false;

  std::string clean_label = vol_label.empty() ? "HostShared" : vol_label;
  if (clean_label.size() > 30) clean_label.resize(30);
  if (!create_hdf(out_hdf_path, std::clamp(size_mb, 4, 256), true, true, clean_label, false)) {
    return false;
  }
  std::vector<uint8_t> img;
  if (!read_all_bytes(out_hdf_path, img)) return false;

  constexpr int kHeads = 4;
  constexpr int kSpt = 32;
  const int cyl = static_cast<int>(img.size() / (kHeads * kSpt * 512));
  const int low = 2;
  const int high = cyl - 1;
  const int part_start_blk = low * kHeads * kSpt;
  const int part_blocks = (high - low + 1) * kHeads * kSpt;
  if (part_blocks < 32) return false;

  const int root_rel = part_blocks / 2;
  const int bm_bits = part_blocks - 2;
  const int bm_pages = (bm_bits + 4063) / 4064;
  const int bm_ext_blk = (bm_pages > 25) ? (root_rel + 1 + bm_pages) : 0;

  std::vector<bool> used(static_cast<size_t>(part_blocks), false);
  used[0] = used[1] = used[root_rel] = true;
  for (int p = 0; p < bm_pages; ++p) {
    if (root_rel + 1 + p < part_blocks) used[root_rel + 1 + p] = true;
  }
  if (bm_ext_blk > 0 && bm_ext_blk < part_blocks) used[bm_ext_blk] = true;

  int next_search = 2;
  auto alloc_rel = [&]() -> int {
    for (int i = 0; i < part_blocks; ++i) {
      int b = (next_search + i) % part_blocks;
      if (b >= 2 && !used[b]) {
        used[b] = true;
        next_search = b + 1;
        return b;
      }
    }
    return -1;
  };

  auto amiga_hash = [](const std::string& name) -> int {
    uint32_t h = static_cast<uint32_t>(name.size());
    for (unsigned char c : name) {
      unsigned char u = (c >= 'a' && c <= 'z') ? static_cast<unsigned char>(c - 32) : c;
      h = ((h * 13u) + u) & 0x7FFu;
    }
    return static_cast<int>(h % 72u);
  };

  auto checksum_rel = [&](int rel_blk) {
    uint32_t words[128]{};
    int base = (part_start_blk + rel_blk) * 512;
    for (int i = 0; i < 128; ++i) words[i] = get_long(img, base + i * 4);
    words[5] = 0;
    words[5] = bsum(words, 128);
    for (int i = 0; i < 128; ++i) put_long(img, base + i * 4, words[i]);
  };

  auto link_into_dir = [&](int dir_rel, int child_rel, const std::string& name) {
    int h = amiga_hash(name);
    int slot_off = (part_start_blk + dir_rel) * 512 + 24 + h * 4;
    uint32_t prev = get_long(img, slot_off);
    if (prev == 0) {
      put_long(img, slot_off, static_cast<uint32_t>(child_rel));
    } else {
      uint32_t cur = prev;
      int guard = 0;
      while (guard++ < 512) {
        int coff = (part_start_blk + static_cast<int>(cur)) * 512;
        uint32_t nxt = get_long(img, coff + 496);
        if (nxt == 0) {
          put_long(img, coff + 496, static_cast<uint32_t>(child_rel));
          checksum_rel(static_cast<int>(cur));
          break;
        }
        cur = nxt;
      }
    }
    put_long(img, (part_start_blk + child_rel) * 512 + 500, static_cast<uint32_t>(dir_rel));
  };

  auto write_ffs_file = [&](int dir_rel, std::string fname, const std::vector<uint8_t>& fdata) -> bool {
    if (fname.empty()) return false;
    if (fname.size() > 30) fname.resize(30);
    int fhdr = alloc_rel();
    if (fhdr < 0) return false;

    std::vector<int> dblocks;
    size_t pos = 0;
    while (pos < fdata.size()) {
      int db = alloc_rel();
      if (db < 0) break;
      dblocks.push_back(db);
      pos += std::min<size_t>(512u, fdata.size() - pos);
    }

    std::vector<int> ext_blocks;
    if (dblocks.size() > 72) {
      size_t rem = dblocks.size() - 72;
      size_t need_ext = (rem + 71) / 72;
      for (size_t e = 0; e < need_ext; ++e) {
        int eb = alloc_rel();
        if (eb < 0) {
          dblocks.resize(72 + e * 72);
          break;
        }
        ext_blocks.push_back(eb);
      }
    }

    size_t actual_bytes = 0;
    for (size_t i = 0; i < dblocks.size(); ++i) {
      int db = dblocks[i];
      size_t chunk_off = i * 512u;
      size_t chunk_len = std::min<size_t>(512u, fdata.size() - chunk_off);
      actual_bytes += chunk_len;
      int dbase = (part_start_blk + db) * 512;
      std::memcpy(img.data() + dbase, fdata.data() + chunk_off, chunk_len);
    }

    int fbase = (part_start_blk + fhdr) * 512;
    put_long(img, fbase + 0, 2);  // T_HEADER
    put_long(img, fbase + 4, static_cast<uint32_t>(fhdr));
    size_t hdr_cnt = std::min<size_t>(72, dblocks.size());
    put_long(img, fbase + 8, static_cast<uint32_t>(hdr_cnt));
    put_long(img, fbase + 16, dblocks.empty() ? 0u : static_cast<uint32_t>(dblocks[0]));
    for (size_t i = 0; i < hdr_cnt; ++i) {
      put_long(img, fbase + 24 + static_cast<int>(71 - i) * 4, static_cast<uint32_t>(dblocks[i]));
    }
    put_long(img, fbase + 324, static_cast<uint32_t>(actual_bytes));
    put_long(img, fbase + 420, 5000);
    std::vector<uint8_t> tmp(512, 0);
    write_name(tmp, 432, fname);
    std::copy(tmp.begin() + 432, tmp.begin() + 464, img.begin() + fbase + 432);
    put_long(img, fbase + 504, ext_blocks.empty() ? 0u : static_cast<uint32_t>(ext_blocks[0]));
    put_long(img, fbase + 508, 0xFFFFFFFDu);  // ST_FILE = -3
    link_into_dir(dir_rel, fhdr, fname);
    checksum_rel(fhdr);

    for (size_t e = 0; e < ext_blocks.size(); ++e) {
      int eb = ext_blocks[e];
      int ebase = (part_start_blk + eb) * 512;
      size_t start_idx = 72 + e * 72;
      size_t cnt = std::min<size_t>(72, dblocks.size() - start_idx);
      put_long(img, ebase + 0, 16);  // T_LIST = 16
      put_long(img, ebase + 4, static_cast<uint32_t>(eb));
      put_long(img, ebase + 8, static_cast<uint32_t>(cnt));
      for (size_t i = 0; i < cnt; ++i) {
        put_long(img, ebase + 24 + static_cast<int>(71 - i) * 4, static_cast<uint32_t>(dblocks[start_idx + i]));
      }
      put_long(img, ebase + 504, (e + 1 < ext_blocks.size()) ? static_cast<uint32_t>(ext_blocks[e + 1]) : 0u);
      put_long(img, ebase + 500, static_cast<uint32_t>(fhdr));
      put_long(img, ebase + 508, 0xFFFFFFFDu);
      checksum_rel(eb);
    }
    return true;
  };

  fs::path base_dir(folder_path);
  for (const auto& entry : fs::directory_iterator(base_dir, ec)) {
    if (ec) break;
    if (entry.is_regular_file(ec)) {
      std::string fname = entry.path().filename().string();
      std::vector<uint8_t> fbytes;
      if (read_host_file(entry.path().string(), fbytes)) {
        write_ffs_file(root_rel, fname, fbytes);
      }
    }
  }
  checksum_rel(root_rel);

  // Update partition bitmap blocks
  std::vector<std::vector<uint8_t>> bms(bm_pages, std::vector<uint8_t>(512, 0xFF));
  auto clear_bit = [&](int rel_blk) {
    if (rel_blk < 2) return;
    int bit_idx = rel_blk - 2;
    int page = bit_idx / 4064;
    int rem = bit_idx % 4064;
    int lw = 1 + (rem / 32);
    int bit = rem % 32;
    if (page < bm_pages) {
      uint32_t v = get_long(bms[page], lw * 4);
      v &= ~(1u << bit);
      put_long(bms[page], lw * 4, v);
    }
  };
  for (int b = 2; b < part_blocks; ++b) {
    if (used[b]) clear_bit(b);
  }
  for (int b = bm_bits; b < bm_pages * 4064; ++b) {
    clear_bit(b + 2);
  }
  for (int p = 0; p < bm_pages; ++p) {
    uint32_t bw[128];
    for (int i = 0; i < 128; ++i) bw[i] = get_long(bms[p], i * 4);
    bw[0] = 0;
    bw[0] = bsum(bw, 128);
    for (int i = 0; i < 128; ++i) put_long(bms[p], i * 4, bw[i]);
    std::copy(bms[p].begin(), bms[p].end(), img.begin() + (part_start_blk + root_rel + 1 + p) * 512);
  }

  return save(out_hdf_path, img);
}

bool create_pistorm_rpi_sdcard_img(const std::string& out_img_path) {
  namespace fs = std::filesystem;
  std::error_code ec;
  if (fs::exists(fs::path(out_img_path), ec) &&
      fs::file_size(fs::path(out_img_path), ec) == 20u * 1024u * 1024u) {
    return true;
  }

  constexpr uint32_t kTotalSectors = 40960u;  // 20 MB (40,960 * 512)
  constexpr uint32_t kPart1Start   = 63u;
  constexpr uint32_t kPart1Sectors = 16321u;  // ~8 MB FAT16 RPi Boot Partition
  constexpr uint32_t kPart2Start   = 16384u;
  constexpr uint32_t kPart2Sectors = kTotalSectors - kPart2Start;  // 12 MB Type 0x76 Amiga RDB Partition
  std::vector<uint8_t> img(kTotalSectors * 512u, 0);

  auto put_le16 = [](uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
  };
  auto put_le32 = [](uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
  };

  // 1. MBR Sector 0: Partition 1 (0x0C FAT32/16 Boot) + Partition 2 (0x76 Emu68 Amiga RDB)
  uint8_t* mbr = img.data();
  put_le32(mbr + 440, 0x33415049u);  // Disk signature 'PI3A'
  uint8_t* pte1 = mbr + 446;
  pte1[0] = 0x80;                    // Active / Bootable
  pte1[1] = 1; pte1[2] = 1; pte1[3] = 0;
  pte1[4] = 0x0C;                    // Partition Type 0x0C (FAT32/FAT16 LBA RPi Boot)
  pte1[5] = 15; pte1[6] = 63; pte1[7] = 15;
  put_le32(pte1 + 8, kPart1Start);
  put_le32(pte1 + 12, kPart1Sectors);

  uint8_t* pte2 = mbr + 462;
  pte2[0] = 0x00;
  pte2[1] = 0; pte2[2] = 1; pte2[3] = 16;
  pte2[4] = 0x76;                    // Partition Type 0x76 (Emu68 Amiga RDB Partition)
  pte2[5] = 15; pte2[6] = 63; pte2[7] = 39;
  put_le32(pte2 + 8, kPart2Start);
  put_le32(pte2 + 12, kPart2Sectors);
  mbr[510] = 0x55;
  mbr[511] = 0xAA;

  // 2. Partition 1 (LBA 63): FAT16 Boot Sector + Raspberry Pi 3A+ / Emu68 / PiStorm Boot Files
  uint8_t* vbr = img.data() + kPart1Start * 512u;
  vbr[0] = 0xEB; vbr[1] = 0x3C; vbr[2] = 0x90;
  std::memcpy(vbr + 3, "RPI3A+2G", 8);
  put_le16(vbr + 11, 512);           // Bytes per sector
  vbr[13] = 4;                       // Sectors per cluster (2 KB)
  put_le16(vbr + 14, 1);             // Reserved sectors
  vbr[16] = 2;                       // Number of FATs
  put_le16(vbr + 17, 512);           // Max root dir entries (32 sectors)
  put_le16(vbr + 19, static_cast<uint16_t>(kPart1Sectors));
  vbr[21] = 0xF8;                    // Fixed media
  put_le16(vbr + 22, 20);            // Sectors per FAT
  put_le16(vbr + 24, 63);
  put_le16(vbr + 26, 16);
  put_le32(vbr + 28, kPart1Start);
  put_le32(vbr + 32, kPart1Sectors);
  vbr[36] = 0x80;
  vbr[38] = 0x29;
  put_le32(vbr + 39, 0x2026144Bu);
  std::memcpy(vbr + 43, "PISTORM_SD ", 11);
  std::memcpy(vbr + 54, "FAT16   ", 8);
  vbr[510] = 0x55;
  vbr[511] = 0xAA;

  uint8_t* fat1 = img.data() + (kPart1Start + 1u) * 512u;
  uint8_t* fat2 = img.data() + (kPart1Start + 21u) * 512u;
  uint8_t* root = img.data() + (kPart1Start + 41u) * 512u;
  uint32_t data_start_lba = kPart1Start + 73u;
  put_le16(fat1 + 0, 0xFFF8u);
  put_le16(fat1 + 2, 0xFFFFu);

  int dir_idx = 0;
  uint16_t next_cluster = 2;
  auto add_sd_file = [&](const char* name8, const char* ext3, uint8_t attr, const std::string& content) {
    uint8_t* de = root + dir_idx * 32;
    ++dir_idx;
    std::memcpy(de + 0, name8, 8);
    std::memcpy(de + 8, ext3, 3);
    de[11] = attr;
    put_le16(de + 22, (12u << 11) | (0u << 5));
    put_le16(de + 24, ((2026u - 1980u) << 9) | (11u << 5) | 18u);
    if (content.empty()) return;
    uint16_t start_cl = next_cluster;
    size_t rem = content.size();
    size_t off = 0;
    uint16_t cl = start_cl;
    do {
      uint32_t lba = data_start_lba + static_cast<uint32_t>(cl - 2) * 4u;
      size_t chunk = std::min<size_t>(rem, 2048u);
      if (lba * 512u + chunk <= img.size()) {
        std::memcpy(img.data() + lba * 512u, content.data() + off, chunk);
      }
      off += chunk;
      rem -= chunk;
      uint16_t next_c = (rem > 0) ? static_cast<uint16_t>(cl + 1) : 0xFFFFu;
      put_le16(fat1 + cl * 2, next_c);
      cl = static_cast<uint16_t>(cl + 1);
    } while (rem > 0);
    next_cluster = cl;
    put_le16(de + 26, start_cl);
    put_le32(de + 28, static_cast<uint32_t>(content.size()));
  };

  add_sd_file("PISTORM_", "SD ", 0x08, "");  // Volume label PISTORM_SD
  add_sd_file("BOOTCODE", "BIN", 0x20, "RPI3A+_STAGE1_BOOTCODE_BCM2837B0_2GB\r\n");
  add_sd_file("START   ", "ELF", 0x20, "VIDEOCORE_IV_GPU_FIRMWARE_START_ELF\r\n");
  add_sd_file("FIXUP   ", "DAT", 0x20, "SDRAM_2048MB_LPDDR2_FIXUP_DAT\r\n");
  add_sd_file("EMU68   ", "GZ ", 0x20, "EMU68_V1.1.0_BARE_METAL_ARM64_68040_JIT_KERNEL_FOR_PISTORM\r\n");
  add_sd_file("BCM2710 ", "DTB", 0x20, "BCM2710_RPI_3_A_PLUS_DEVICETREE_WIFI_BCM43455\r\n");
  add_sd_file("CONFIG  ", "TXT", 0x20,
              "# PiStorm / Emu68 Raspberry Pi 3 Model A+ (2 GB RAM + BCM43455 WiFi)\r\n"
              "arm_64bit=1\r\n"
              "kernel=Emu68-pistorm.gz\r\n"
              "initramfs kick.rom\r\n"
              "gpu_mem=64\r\n"
              "arm_freq=1400\r\n"
              "dtoverlay=emu68\r\n"
              "dtoverlay=sdhc\r\n"
              "dtoverlay=emmc\r\n"
              "dtoverlay=unicam\r\n"
              "cmdline=buptest=512 rtg_mem=64 z2_ram_size=8 wifi_ssid=AmigaPiStorm_WiFi\r\n");
  add_sd_file("KICK    ", "ROM", 0x20, "AMIGA_KICKSTART_3.1_MAPROM_IMAGE\r\n");
  add_sd_file("WPA_SUPP", "CNF", 0x20,
              "ctrl_interface=DIR=/var/run/wpa_supplicant GROUP=netdev\r\n"
              "country=GB\r\n"
              "network={\r\n"
              "    ssid=\"AmigaPiStorm_WiFi\"\r\n"
              "    psk=\"amiga1200\"\r\n"
              "}\r\n");
  add_sd_file("DEFAULT ", "CFG", 0x20,
              "cpu 68040\r\n"
              "platform amiga\r\n"
              "map type=rom address=0xF80000 size=0x80000 file=kick.rom ovl=0\r\n"
              "map type=ram address=0x08000000 size=512M id=cpu_slot_ram\r\n"
              "map type=register address=0xD80000 size=0x80000\r\n"
              "setvar piscsi0 pistorm.hdf\r\n"
              "setvar rtg\r\n"
              "setvar pi-net\r\n"
              "setvar pi-ahi\r\n");
  add_sd_file("VIDEOCOR", "CRD", 0x20, "Picasso96 VideoCore.card (5195/1 Broadcom VideoCore IV RTG)\r\n");
  add_sd_file("WIFIPI  ", "DEV", 0x20, "SANA-II wifipi.device (5195/3 Cypress BCM43455 802.11ac WiFi)\r\n");
  add_sd_file("README  ", "TXT", 0x20,
              "PiStorm + Emu68 Ready-to-Run Raspberry Pi 3A+ (2GB RAM + WiFi) SD Card Image.\r\n"
              "Partition 1 (0x0C FAT16): RPi Boot + Emu68 + VideoCore.card + wifipi.device.\r\n"
              "Partition 2 (0x76 RDB)  : Amiga RDB Hard Disk Partition (PI0: / PiStormSD:).\r\n");
  std::memcpy(fat2, fat1, 20u * 512u);

  // 3. Partition 2 (LBA 16384, Type 0x76): Amiga RDB (RDSK + PART) header for brcm-sdhc.device / pi-scsi.device
  int rdb_off = static_cast<int>(kPart2Start * 512u);
  put_long(img, rdb_off + 0, 0x5244534Bu);  // 'RDSK'
  put_long(img, rdb_off + 4, 64);
  put_long(img, rdb_off + 16, 512);
  put_long(img, rdb_off + 24, 1u);          // PART at relative block 1
  put_long(img, rdb_off + 64, 192u);        // Cylinders
  put_long(img, rdb_off + 68, 32u);         // Sectors
  put_long(img, rdb_off + 72, 4u);          // Heads
  {
    uint32_t w[64]{};
    for (int i = 0; i < 64; ++i) w[i] = get_long(img, rdb_off + i * 4);
    w[2] = bsum(w, 64);
    put_long(img, rdb_off + 8, w[2]);
  }
  int part_off = rdb_off + 512;
  put_long(img, part_off + 0, 0x50415254u); // 'PART'
  put_long(img, part_off + 4, 64);
  put_long(img, part_off + 12, 0xFFFFFFFFu);
  put_long(img, part_off + 32, 1u);         // Bootable
  img[part_off + 36] = 3;
  img[part_off + 37] = 'P'; img[part_off + 38] = 'I'; img[part_off + 39] = '0';
  put_long(img, part_off + 128 + 36, 2u);   // LowCyl = 2
  put_long(img, part_off + 128 + 40, 191u); // HighCyl = 191
  put_long(img, part_off + 128 + 64, 0x444F5301u);  // DOS\1 (FFS)
  {
    uint32_t w[64]{};
    for (int i = 0; i < 64; ++i) w[i] = get_long(img, part_off + i * 4);
    w[2] = bsum(w, 64);
    put_long(img, part_off + 8, w[2]);
  }

  return save(out_img_path, img);
}

// ============================================================================
// Catweasel Universal Floppy Controller Multi-Format Disk Image Support
// ============================================================================
namespace {

uint16_t cw_be16(const uint8_t* p) {
  return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}
uint32_t cw_be32(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

std::string clean_amiga_fname(std::string s) {
  while (!s.empty() && (s.back() == ' ' || static_cast<unsigned char>(s.back()) == 0xA0 || s.back() == '\0')) {
    s.pop_back();
  }
  while (!s.empty() && (s.front() == ' ' || s.front() == '/' || s.front() == '\\')) {
    s.erase(s.begin());
  }
  for (char& c : s) {
    unsigned char u = static_cast<unsigned char>(c);
    if (u >= 0x80) u &= 0x7Fu;
    if (u < 32 || c == ':' || c == '/' || c == '\\' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
      c = '_';
    } else {
      c = static_cast<char>(u);
    }
  }
  if (s.size() > 28) s.resize(28);
  return s;
}

int cbm_1541_sectors_on_track(int trk_1based) {
  int t = trk_1based;
  if (t > 35) t -= 35;  // 1571 side 2 tracks 36..70 mirror tracks 1..35
  if (t >= 1 && t <= 17) return 21;
  if (t >= 18 && t <= 24) return 19;
  if (t >= 25 && t <= 30) return 18;
  if (t >= 31 && t <= 42) return 17;
  return 0;
}

int cbm_1541_ts_offset(int trk_1based, int sec, size_t img_size) {
  int max_trk = (img_size >= 349696) ? 70 : (img_size >= 196608 ? 40 : 35);
  if (trk_1based < 1 || trk_1based > max_trk) return -1;
  int spt = cbm_1541_sectors_on_track(trk_1based);
  if (sec < 0 || sec >= spt) return -1;
  int prev_secs = 0;
  for (int t = 1; t < trk_1based; ++t) prev_secs += cbm_1541_sectors_on_track(t);
  int byte_off = (prev_secs + sec) * 256;
  if (byte_off + 256 > static_cast<int>(img_size)) return -1;
  return byte_off;
}

bool unpack_atari_msa(const std::vector<uint8_t>& msa, std::vector<uint8_t>& out_st,
                      uint32_t& out_cyls, uint32_t& out_heads, uint32_t& out_spt) {
  if (msa.size() < 12 || msa[0] != 0x0E || msa[1] != 0x0F) return false;
  uint16_t spt = cw_be16(msa.data() + 2);
  uint16_t sides_m1 = cw_be16(msa.data() + 4);
  uint16_t start_trk = cw_be16(msa.data() + 6);
  uint16_t end_trk = cw_be16(msa.data() + 8);
  if (spt < 8 || spt > 36 || sides_m1 > 1 || end_trk < start_trk || end_trk > 85) return false;
  uint32_t heads = static_cast<uint32_t>(sides_m1) + 1u;
  uint32_t cyls = static_cast<uint32_t>(end_trk) + 1u;
  uint32_t trk_bytes = static_cast<uint32_t>(spt) * 512u;
  out_st.assign(cyls * heads * trk_bytes, 0);
  size_t pos = 10;
  for (uint32_t t = start_trk; t <= end_trk; ++t) {
    for (uint32_t h = 0; h < heads; ++h) {
      if (pos + 2 > msa.size()) break;
      uint16_t dlen = cw_be16(msa.data() + pos);
      pos += 2;
      if (pos + dlen > msa.size()) break;
      uint8_t* dst = out_st.data() + (t * heads + h) * trk_bytes;
      if (dlen == trk_bytes) {
        std::memcpy(dst, msa.data() + pos, trk_bytes);
      } else {
        size_t sp = 0, dp = 0;
        while (sp < dlen && dp < trk_bytes) {
          uint8_t b = msa[pos + sp++];
          if (b == 0xE5 && sp + 3 <= dlen) {
            uint8_t val = msa[pos + sp++];
            uint16_t cnt = cw_be16(msa.data() + pos + sp);
            sp += 2;
            for (uint16_t k = 0; k < cnt && dp < trk_bytes; ++k) dst[dp++] = val;
          } else {
            dst[dp++] = b;
          }
        }
      }
      pos += dlen;
    }
  }
  out_cyls = cyls;
  out_heads = heads;
  out_spt = spt;
  return true;
}

void parse_fat12_image(const std::vector<uint8_t>& raw, std::string& out_vol_label,
                       std::vector<LhaEntry>& out_files) {
  if (raw.size() < 4096) return;
  uint16_t bps = get_le16_raw(raw.data() + 11);
  uint8_t spc = raw[13];
  uint16_t res_sec = get_le16_raw(raw.data() + 14);
  uint8_t nfats = raw[16];
  uint16_t root_ents = get_le16_raw(raw.data() + 17);
  uint16_t spf = get_le16_raw(raw.data() + 22);
  if (bps != 512 || spc == 0 || spc > 16 || res_sec == 0 || nfats == 0 || nfats > 2 ||
      root_ents == 0 || root_ents > 512 || spf == 0 || spf > 32) {
    // Fallback standard geometry by disk size
    bps = 512;
    res_sec = 1;
    nfats = 2;
    if (raw.size() == 368640) { spc = 2; root_ents = 112; spf = 2; }
    else if (raw.size() == 1228800) { spc = 1; root_ents = 224; spf = 7; }
    else if (raw.size() == 1474560) { spc = 1; root_ents = 224; spf = 9; }
    else { spc = 2; root_ents = 112; spf = 3; }
  }
  size_t fat_off = static_cast<size_t>(res_sec) * 512u;
  size_t root_off = fat_off + static_cast<size_t>(nfats) * spf * 512u;
  size_t root_bytes = static_cast<size_t>(root_ents) * 32u;
  size_t data_off = root_off + ((root_bytes + 511u) & ~size_t(511u));
  if (data_off >= raw.size()) return;

  // Check Extended BPB volume label at offset 43
  if (raw[38] == 0x29) {
    std::string v(reinterpret_cast<const char*>(raw.data() + 43), 11);
    v = clean_amiga_fname(v);
    if (!v.empty() && v != "NO_NAME") out_vol_label = v;
  }

  auto read_fat12 = [&](uint16_t cl) -> uint16_t {
    size_t idx = fat_off + cl + (cl / 2);
    if (idx + 1 >= raw.size()) return 0xFFFu;
    uint16_t w = get_le16_raw(raw.data() + idx);
    return (cl & 1u) ? static_cast<uint16_t>((w >> 4) & 0xFFFu) : static_cast<uint16_t>(w & 0xFFFu);
  };

  auto read_chain = [&](uint16_t start_cl, uint32_t fsize) -> std::vector<uint8_t> {
    std::vector<uint8_t> buf;
    if (start_cl < 2 || fsize == 0) return buf;
    buf.reserve(std::min<uint32_t>(fsize, 512u * 1024u));
    uint16_t cl = start_cl;
    int guard = 0;
    size_t cl_bytes = static_cast<size_t>(spc) * 512u;
    while (cl >= 2 && cl < 0xFF0u && buf.size() < fsize && guard++ < 4096) {
      size_t off = data_off + static_cast<size_t>(cl - 2) * cl_bytes;
      if (off >= raw.size()) break;
      size_t take = std::min<size_t>({cl_bytes, static_cast<size_t>(fsize) - buf.size(), raw.size() - off});
      buf.insert(buf.end(), raw.begin() + off, raw.begin() + off + take);
      cl = read_fat12(cl);
    }
    return buf;
  };

  auto parse_dir_block = [&](const uint8_t* dir_ptr, size_t num_entries, const std::string& prefix, auto& self_ref) -> void {
    for (size_t i = 0; i < num_entries; ++i) {
      const uint8_t* de = dir_ptr + i * 32u;
      if (de[0] == 0x00) break;
      if (de[0] == 0xE5 || de[0] == '.' || de[11] == 0x0F) continue;
      uint8_t attr = de[11];
      std::string base(reinterpret_cast<const char*>(de), 8);
      if (static_cast<uint8_t>(base[0]) == 0x05) base[0] = static_cast<char>(0xE5);
      base = clean_amiga_fname(base);
      std::string ext(reinterpret_cast<const char*>(de + 8), 3);
      ext = clean_amiga_fname(ext);
      if ((attr & 0x08u) != 0) {
        std::string v = clean_amiga_fname(std::string(reinterpret_cast<const char*>(de), 11));
        if (!v.empty()) out_vol_label = v;
        continue;
      }
      std::string fname = ext.empty() ? base : (base + "." + ext);
      if (fname.empty()) continue;
      uint16_t start_cl = get_le16_raw(de + 26);
      uint32_t fsize = get_le32_raw(de + 28);
      std::string full_rel = prefix.empty() ? fname : (prefix + "/" + fname);
      if ((attr & 0x10u) != 0) {
        LhaEntry dentry;
        dentry.path = full_rel;
        dentry.is_dir = true;
        out_files.push_back(std::move(dentry));
        if (prefix.empty() && start_cl >= 2) {
          auto sub = read_chain(start_cl, static_cast<uint32_t>(spc) * 512u * 4u);
          if (sub.size() >= 32) {
            self_ref(sub.data(), sub.size() / 32u, full_rel, self_ref);
          }
        }
      } else {
        LhaEntry fentry;
        fentry.path = full_rel;
        fentry.is_dir = false;
        fentry.data = read_chain(start_cl, fsize);
        out_files.push_back(std::move(fentry));
      }
    }
  };

  size_t max_root = std::min<size_t>(root_ents, (raw.size() - root_off) / 32u);
  parse_dir_block(raw.data() + root_off, max_root, "", parse_dir_block);
}

}  // namespace

bool load_catweasel_disk_image(const std::string& path, CatweaselDiskInfo& out) {
  out = CatweaselDiskInfo{};
  out.source_path = path;
  std::vector<uint8_t> file_bytes;
  if (!read_all_bytes(path, file_bytes) || file_bytes.empty()) return false;

  std::string ext = to_lower_ascii(std::filesystem::path(path).extension().string());
  std::string stem = clean_amiga_fname(std::filesystem::path(path).stem().string());
  if (stem.empty()) stem = "CW_DISK";

  // 1. Check for Amiga .DMS archive
  if (ext == ".dms" || (file_bytes.size() > 56 && file_bytes[0] == 'D' && file_bytes[1] == 'M' &&
                        file_bytes[2] == 'S' && file_bytes[3] == '!')) {
    std::vector<uint8_t> adf;
    if (!decompress_dms_archive(file_bytes, adf) || adf.empty()) return false;
    file_bytes = std::move(adf);
    ext = ".adf";
  }

  // 2. Check for Atari ST .MSA (Magic Shadow Archiver) compressed disk image
  uint32_t msa_cyls = 0, msa_heads = 0, msa_spt = 0;
  bool is_msa = false;
  if (ext == ".msa" || (file_bytes.size() > 12 && file_bytes[0] == 0x0E && file_bytes[1] == 0x0F &&
                        cw_be16(file_bytes.data() + 2) >= 8 && cw_be16(file_bytes.data() + 2) <= 22)) {
    std::vector<uint8_t> st_raw;
    if (unpack_atari_msa(file_bytes, st_raw, msa_cyls, msa_heads, msa_spt)) {
      file_bytes = std::move(st_raw);
      is_msa = true;
      ext = ".st";
    }
  }

  // 3. Check for Apple DiskCopy 4.2 (.dc42 / .dsk / .mac) 84-byte header
  std::string dc42_label;
  if (file_bytes.size() > 84 && file_bytes[82] == 0x01 && file_bytes[83] == 0x00) {
    uint32_t dsz = cw_be32(file_bytes.data() + 64);
    if ((dsz == 409600u || dsz == 819200u || dsz == 737280u || dsz == 1474560u) &&
        84u + dsz <= file_bytes.size()) {
      uint8_t nlen = std::min<uint8_t>(file_bytes[0], 63);
      dc42_label = clean_amiga_fname(std::string(reinterpret_cast<const char*>(file_bytes.data() + 1), nlen));
      file_bytes.erase(file_bytes.begin(), file_bytes.begin() + 84);
      if (ext != ".mac") ext = ".mac";
    }
  }

  out.raw_image_bytes = static_cast<uint32_t>(file_bytes.size());
  std::vector<LhaEntry> extracted;

  // 4. Check for Amstrad CPC / ZX Spectrum +3 DSK container ("MV - CPC" or "EXTENDED CPC DSK")
  if (file_bytes.size() >= 512 &&
      (std::memcmp(file_bytes.data(), "MV - CPC", 8) == 0 ||
       std::memcmp(file_bytes.data(), "EXTENDED CPC DSK", 16) == 0)) {
    bool is_ext_dsk = (std::memcmp(file_bytes.data(), "EXTENDED CPC DSK", 16) == 0);
    uint8_t ntracks = file_bytes[48] ? file_bytes[48] : 40;
    uint8_t nsides = file_bytes[49] ? file_bytes[49] : 1;
    uint16_t std_trk_sz = get_le16_raw(file_bytes.data() + 50);
    out.format = CatweaselDiskFormat::AmstradCpc_DSK;
    out.format_name = "Amstrad CPC / Spectrum +3 DSK (" + std::to_string(ntracks) + "T/" + std::to_string(nsides) + "S)";
    out.filesystem_name = "AMSDOS / CP/M 2.2 Directory";
    out.volume_label = "CPC_" + stem;
    out.dos_driver_name = "CPC0: (multidisk.device unit 0)";
    out.cylinders = ntracks;
    out.heads = nsides;
    out.sectors_per_track = 9;
    out.sector_bytes = 512;
    out.encoding_type = 1;  // NEC uPD765 IBM MFM
    out.rpm_mode = 0;       // 300 RPM
    out.multidisk_flags = 2;

    size_t pos = 256;
    int trk_idx = 0;
    for (int t = 0; t < ntracks * nsides && pos + 256 <= file_bytes.size(); ++t, ++trk_idx) {
      uint32_t tsz = is_ext_dsk ? (static_cast<uint32_t>(file_bytes[52 + trk_idx]) * 256u) : std_trk_sz;
      if (tsz == 0) continue;
      if (pos + tsz > file_bytes.size()) tsz = static_cast<uint32_t>(file_bytes.size() - pos);
      if (std::memcmp(file_bytes.data() + pos, "Track-Info", 10) == 0 && tsz > 256) {
        uint8_t spt = file_bytes[pos + 21];
        if (spt > 0 && t == 0) out.sectors_per_track = spt;
        out.linear_sectors.insert(out.linear_sectors.end(),
                                  file_bytes.begin() + pos + 256,
                                  file_bytes.begin() + pos + tsz);
      }
      pos += tsz;
    }
    out.total_sectors = static_cast<uint32_t>(out.linear_sectors.size() / 512u);

    // Parse CP/M / AMSDOS 32-byte directory entries from Track 0 (or Track 2 on system disks)
    size_t dir_off = 0;
    if (out.linear_sectors.size() >= 9 * 512 * 3 &&
        (out.linear_sectors[0] == 0xE5 || out.linear_sectors[0] > 15) &&
        out.linear_sectors[2 * 9 * 512] <= 15 && out.linear_sectors[2 * 9 * 512 + 1] >= 0x20) {
      dir_off = 2 * 9 * 512;
    }
    for (size_t i = 0; i < 64 && dir_off + (i + 1) * 32 <= out.linear_sectors.size(); ++i) {
      const uint8_t* de = out.linear_sectors.data() + dir_off + i * 32;
      if (de[0] > 15 || de[1] < 0x20 || de[1] == 0xE5) continue;
      if (de[12] != 0) continue;  // Extent 0
      std::string nm = clean_amiga_fname(std::string(reinterpret_cast<const char*>(de + 1), 8));
      std::string ex = clean_amiga_fname(std::string(reinterpret_cast<const char*>(de + 9), 3));
      std::string fn = ex.empty() ? nm : (nm + "." + ex);
      if (fn.empty()) continue;
      uint8_t rc = de[15];
      size_t fbytes = static_cast<size_t>(rc) * 128u;
      LhaEntry fe;
      fe.path = fn;
      for (int b = 0; b < 16 && fe.data.size() < fbytes; ++b) {
        uint8_t blk = de[16 + b];
        if (blk == 0) break;
        size_t boff = dir_off + static_cast<size_t>(blk) * 1024u;
        if (boff < out.linear_sectors.size()) {
          size_t take = std::min<size_t>({1024u, fbytes - fe.data.size(), out.linear_sectors.size() - boff});
          fe.data.insert(fe.data.end(), out.linear_sectors.begin() + boff, out.linear_sectors.begin() + boff + take);
        }
      }
      extracted.push_back(std::move(fe));
    }
  }
  // 5. Check for Commodore 64 / 128 1541 (.d64) & 1571 (.d71) GCR Disk Images
  else if (ext == ".d64" || ext == ".d71" ||
           file_bytes.size() == 174848u || file_bytes.size() == 175531u ||
           file_bytes.size() == 196608u || file_bytes.size() == 349696u) {
    bool is_1571 = (ext == ".d71" || file_bytes.size() >= 349696u);
    out.format = is_1571 ? CatweaselDiskFormat::Cbm1571_341K_D71 : CatweaselDiskFormat::Cbm1541_170K_D64;
    out.format_name = is_1571 ? "Commodore 1571 5.25\" GCR 341 KB (.D71)"
                              : "Commodore 1541 5.25\" GCR 170 KB (.D64)";
    out.filesystem_name = is_1571 ? "CBM DOS 3.0 (1571 Double-Sided GCR)"
                                  : "CBM DOS 2.6 (1541 Single-Sided GCR)";
    out.dos_driver_name = is_1571 ? "CB1: (multidisk.device flags 15)" : "CB0: (multidisk.device flags 14)";
    out.cylinders = 35;
    out.heads = is_1571 ? 2 : 1;
    out.sectors_per_track = 19;  // Variable 17..21 GCR sectors/track (avg 19.5)
    out.sector_bytes = 256;
    out.total_sectors = is_1571 ? 1366 : 683;
    out.encoding_type = 2;  // Commodore GCR
    out.rpm_mode = 0;       // 300 RPM
    out.multidisk_flags = is_1571 ? 15 : 14;
    out.linear_sectors = file_bytes;

    int bam_off = cbm_1541_ts_offset(18, 0, file_bytes.size());
    if (bam_off >= 0) {
      std::string dname(reinterpret_cast<const char*>(file_bytes.data() + bam_off + 0x90), 16);
      out.volume_label = clean_amiga_fname(dname);
    }
    if (out.volume_label.empty()) out.volume_label = "C64_" + stem;

    // Walk Track 18 Sector 1..18 Directory Chain
    int dir_t = 18, dir_s = 1, dir_guard = 0;
    while (dir_t != 0 && dir_guard++ < 32) {
      int doff = cbm_1541_ts_offset(dir_t, dir_s, file_bytes.size());
      if (doff < 0) break;
      int next_dt = file_bytes[doff + 0];
      int next_ds = file_bytes[doff + 1];
      for (int e = 0; e < 8; ++e) {
        const uint8_t* de = file_bytes.data() + doff + e * 32;
        uint8_t ftype = de[2];
        if ((ftype & 0x80u) == 0 || (ftype & 0x07u) == 0 || (ftype & 0x07u) > 4) continue;
        int ft = de[3], fs = de[4];
        std::string fn(reinterpret_cast<const char*>(de + 5), 16);
        fn = clean_amiga_fname(fn);
        if (fn.empty()) continue;
        const char* ext_str = ".PRG";
        if ((ftype & 0x07u) == 1) ext_str = ".SEQ";
        else if ((ftype & 0x07u) == 3) ext_str = ".USR";
        else if ((ftype & 0x07u) == 4) ext_str = ".REL";
        fn += ext_str;

        LhaEntry fe;
        fe.path = fn;
        int ct = ft, cs = fs, fguard = 0;
        while (ct != 0 && fguard++ < 1400) {
          int soff = cbm_1541_ts_offset(ct, cs, file_bytes.size());
          if (soff < 0) break;
          int nt = file_bytes[soff + 0];
          int ns = file_bytes[soff + 1];
          int take = (nt == 0) ? std::clamp(ns - 1, 0, 254) : 254;
          if (take > 0) {
            fe.data.insert(fe.data.end(), file_bytes.begin() + soff + 2, file_bytes.begin() + soff + 2 + take);
          }
          ct = nt;
          cs = ns;
        }
        extracted.push_back(std::move(fe));
      }
      dir_t = next_dt;
      dir_s = next_ds;
    }
  }
  // 6. Check for Commodore 1581 3.5" 800 KB MFM (.d81)
  else if (ext == ".d81" || (file_bytes.size() == 819200u && file_bytes[399360 + 2] == 'D')) {
    out.format = CatweaselDiskFormat::Cbm1581_800K_D81;
    out.format_name = "Commodore 1581 3.5\" MFM 800 KB (.D81)";
    out.filesystem_name = "CBM DOS 10 (1581 80-Track MFM)";
    out.dos_driver_name = "CB2: (multidisk.device flags 16)";
    out.cylinders = 80;
    out.heads = 2;
    out.sectors_per_track = 20;  // 40 logical 256B sectors per cylinder (10 physical 512B sectors/side)
    out.sector_bytes = 256;
    out.total_sectors = 3200;
    out.encoding_type = 1;  // ISO MFM
    out.rpm_mode = 0;       // 300 RPM
    out.multidisk_flags = 16;
    out.linear_sectors = file_bytes;

    auto ts1581 = [&](int t, int s) -> int {
      if (t < 1 || t > 80 || s < 0 || s >= 40) return -1;
      int off = ((t - 1) * 40 + s) * 256;
      return (off + 256 <= static_cast<int>(file_bytes.size())) ? off : -1;
    };
    int hdr_off = ts1581(40, 0);
    if (hdr_off >= 0) {
      std::string dname(reinterpret_cast<const char*>(file_bytes.data() + hdr_off + 4), 16);
      out.volume_label = clean_amiga_fname(dname);
    }
    if (out.volume_label.empty()) out.volume_label = "CBM1581_" + stem;

    int dir_t = 40, dir_s = 3, dir_guard = 0;
    while (dir_t != 0 && dir_guard++ < 64) {
      int doff = ts1581(dir_t, dir_s);
      if (doff < 0) break;
      int next_dt = file_bytes[doff + 0];
      int next_ds = file_bytes[doff + 1];
      for (int e = 0; e < 8; ++e) {
        const uint8_t* de = file_bytes.data() + doff + e * 32;
        uint8_t ftype = de[2];
        if ((ftype & 0x80u) == 0 || (ftype & 0x07u) == 0 || (ftype & 0x07u) > 4) continue;
        int ft = de[3], fs = de[4];
        std::string fn = clean_amiga_fname(std::string(reinterpret_cast<const char*>(de + 5), 16));
        if (fn.empty()) continue;
        fn += ((ftype & 0x07u) == 1) ? ".SEQ" : ".PRG";
        LhaEntry fe;
        fe.path = fn;
        int ct = ft, cs = fs, fguard = 0;
        while (ct != 0 && fguard++ < 3200) {
          int soff = ts1581(ct, cs);
          if (soff < 0) break;
          int nt = file_bytes[soff + 0];
          int ns = file_bytes[soff + 1];
          int take = (nt == 0) ? std::clamp(ns - 1, 0, 254) : 254;
          if (take > 0) {
            fe.data.insert(fe.data.end(), file_bytes.begin() + soff + 2, file_bytes.begin() + soff + 2 + take);
          }
          ct = nt;
          cs = ns;
        }
        extracted.push_back(std::move(fe));
      }
      dir_t = next_dt;
      dir_s = next_ds;
    }
  }
  // 7. Check for Apple II 5.25" 140 KB GCR (.dsk, .do, .po, .nib)
  else if (ext == ".do" || ext == ".po" || ext == ".nib" ||
           file_bytes.size() == 143360u || file_bytes.size() == 232960u) {
    bool is_prodos = (ext == ".po") ||
                     (file_bytes.size() >= 1536 && file_bytes[1024] == 0x00 && file_bytes[1025] == 0x00 &&
                      (file_bytes[1028] & 0xF0u) == 0xF0u && (file_bytes[1028] & 0x0Fu) >= 1);
    out.format = is_prodos ? CatweaselDiskFormat::AppleII_140K_ProDOS : CatweaselDiskFormat::AppleII_140K_DOS33;
    out.format_name = is_prodos ? "Apple II 5.25\" GCR 140 KB (ProDOS .PO)"
                                : "Apple II 5.25\" GCR 140 KB (DOS 3.3 .DSK/.DO)";
    out.filesystem_name = is_prodos ? "Apple ProDOS Volume Directory" : "Apple DOS 3.3 VTOC & Catalog";
    out.dos_driver_name = "AP0: (multidisk.device flags 12)";
    out.cylinders = 35;
    out.heads = 1;
    out.sectors_per_track = 16;
    out.sector_bytes = 256;
    out.total_sectors = 560;
    out.encoding_type = 3;  // Apple 6-and-2 GCR
    out.rpm_mode = 0;       // 300 RPM
    out.multidisk_flags = 12;
    out.linear_sectors = file_bytes;

    if (is_prodos && file_bytes.size() >= 2048) {
      uint8_t vlen = file_bytes[1028] & 0x0Fu;
      out.volume_label = clean_amiga_fname(std::string(reinterpret_cast<const char*>(file_bytes.data() + 1029), vlen));
      // Parse ProDOS Volume Directory entries in blocks 2..5 (each block 512 bytes, 39-byte entries starting at +4)
      for (int blk = 2; blk <= 5 && static_cast<size_t>((blk + 1) * 512) <= file_bytes.size(); ++blk) {
        size_t boff = static_cast<size_t>(blk) * 512u;
        size_t epos = (blk == 2) ? (4u + 39u) : 4u;
        while (epos + 39u <= 512u) {
          const uint8_t* de = file_bytes.data() + boff + epos;
          uint8_t stype = (de[0] >> 4) & 0x0Fu;
          uint8_t nlen = de[0] & 0x0Fu;
          if ((stype == 1 || stype == 2) && nlen >= 1 && nlen <= 15) {
            std::string fn = clean_amiga_fname(std::string(reinterpret_cast<const char*>(de + 1), nlen));
            uint16_t key_blk = get_le16_raw(de + 17);
            uint32_t eof_len = de[21] | (static_cast<uint32_t>(de[22]) << 8) | (static_cast<uint32_t>(de[23]) << 16);
            LhaEntry fe;
            fe.path = fn;
            if (stype == 1 && static_cast<size_t>(key_blk + 1) * 512u <= file_bytes.size()) {
              size_t take = std::min<size_t>(512u, eof_len);
              fe.data.assign(file_bytes.begin() + key_blk * 512u, file_bytes.begin() + key_blk * 512u + take);
            } else if (stype == 2 && static_cast<size_t>(key_blk + 1) * 512u <= file_bytes.size()) {
              const uint8_t* idx_blk = file_bytes.data() + key_blk * 512u;
              for (int k = 0; k < 256 && fe.data.size() < eof_len; ++k) {
                uint16_t dblk = static_cast<uint16_t>(idx_blk[k] | (static_cast<uint16_t>(idx_blk[256 + k]) << 8));
                if (dblk == 0 || static_cast<size_t>(dblk + 1) * 512u > file_bytes.size()) break;
                size_t take = std::min<size_t>(512u, eof_len - fe.data.size());
                fe.data.insert(fe.data.end(), file_bytes.begin() + dblk * 512u, file_bytes.begin() + dblk * 512u + take);
              }
            }
            extracted.push_back(std::move(fe));
          }
          epos += 39u;
        }
      }
    } else if (file_bytes.size() >= 143360u) {
      // Apple DOS 3.3 VTOC at Track 17 Sector 0 (offset 17 * 16 * 256 = 69632)
      auto ts_a2 = [&](int t, int s) -> int {
        if (t < 0 || t >= 35 || s < 0 || s >= 16) return -1;
        return (t * 16 + s) * 256;
      };
      int vtoc = ts_a2(17, 0);
      int cat_t = (vtoc >= 0 && file_bytes[vtoc + 1] == 17) ? 17 : 17;
      int cat_s = (vtoc >= 0 && file_bytes[vtoc + 2] >= 1 && file_bytes[vtoc + 2] <= 15) ? file_bytes[vtoc + 2] : 15;
      out.volume_label = "APPLE2_VOL" + std::to_string(vtoc >= 0 ? file_bytes[vtoc + 6] : 254);
      int cguard = 0;
      while (cat_t != 0 && cguard++ < 16) {
        int coff = ts_a2(cat_t, cat_s);
        if (coff < 0) break;
        int next_ct = file_bytes[coff + 1];
        int next_cs = file_bytes[coff + 2];
        for (int e = 0; e < 7; ++e) {
          const uint8_t* de = file_bytes.data() + coff + 11 + e * 35;
          uint8_t tsl_t = de[0], tsl_s = de[1], ftype = de[2];
          if (tsl_t == 0 || tsl_t == 0xFF || tsl_t >= 35 || tsl_s >= 16) continue;
          std::string raw_nm;
          for (int k = 0; k < 30; ++k) raw_nm.push_back(static_cast<char>(de[3 + k] & 0x7Fu));
          std::string fn = clean_amiga_fname(raw_nm);
          if (fn.empty()) continue;
          if ((ftype & 0x7Fu) == 0x00) fn += ".TXT";
          else if ((ftype & 0x7Fu) == 0x01) fn += ".INT";
          else if ((ftype & 0x7Fu) == 0x02) fn += ".BAS";
          else if ((ftype & 0x7Fu) == 0x04) fn += ".BIN";
          int tsl_off = ts_a2(tsl_t, tsl_s);
          if (tsl_off >= 0) {
            LhaEntry fe;
            fe.path = fn;
            for (int p = 12; p + 1 < 256; p += 2) {
              uint8_t dt = file_bytes[tsl_off + p];
              uint8_t ds = file_bytes[tsl_off + p + 1];
              if (dt == 0 && ds == 0) break;
              int doff = ts_a2(dt, ds);
              if (doff >= 0) {
                fe.data.insert(fe.data.end(), file_bytes.begin() + doff, file_bytes.begin() + doff + 256);
              }
            }
            extracted.push_back(std::move(fe));
          }
        }
        cat_t = next_ct;
        cat_s = next_cs;
      }
    }
    if (out.volume_label.empty()) out.volume_label = "APPLE2_" + stem;
  }
  // 8. Check for Acorn BBC Micro / Electron DFS (.ssd, .dsd)
  else if (ext == ".ssd" || ext == ".dsd" || file_bytes.size() == 102400u || file_bytes.size() == 204800u) {
    bool is_dsd = (ext == ".dsd" || file_bytes.size() > 204800u);
    out.format = CatweaselDiskFormat::AcornBbc_SSD_DSD;
    out.format_name = is_dsd ? "Acorn BBC Micro 5.25\" Double-Sided DFS (.DSD)"
                             : "Acorn BBC Micro 5.25\" Single-Sided DFS (.SSD)";
    out.filesystem_name = "Acorn DFS 8271 / 1770 Catalog";
    out.dos_driver_name = "BBC0: (multidisk.device unit 0)";
    out.cylinders = (file_bytes.size() <= 102400u) ? 40 : 80;
    out.heads = is_dsd ? 2 : 1;
    out.sectors_per_track = 10;
    out.sector_bytes = 256;
    out.total_sectors = static_cast<uint32_t>(file_bytes.size() / 256u);
    out.encoding_type = 4;  // Single-Density FM
    out.rpm_mode = 0;       // 300 RPM
    out.multidisk_flags = 2;
    out.linear_sectors = file_bytes;

    if (file_bytes.size() >= 512) {
      std::string title;
      for (int i = 0; i < 8 && file_bytes[i] >= 32; ++i) title.push_back(static_cast<char>(file_bytes[i]));
      for (int i = 0; i < 4 && file_bytes[256 + i] >= 32; ++i) title.push_back(static_cast<char>(file_bytes[256 + i]));
      out.volume_label = clean_amiga_fname(title);
      int nfiles = std::min<int>(file_bytes[256 + 5] / 8, 31);
      for (int i = 1; i <= nfiles; ++i) {
        std::string nm(reinterpret_cast<const char*>(file_bytes.data() + i * 8), 7);
        char dir_ch = static_cast<char>(file_bytes[i * 8 + 7] & 0x7Fu);
        nm = clean_amiga_fname(nm);
        if (nm.empty()) continue;
        if (dir_ch >= 33 && dir_ch <= 126 && dir_ch != '$') {
          nm = std::string(1, dir_ch) + "_" + nm;
        }
        uint32_t flen = file_bytes[256 + i * 8 + 4] |
                        (static_cast<uint32_t>(file_bytes[256 + i * 8 + 5]) << 8) |
                        (static_cast<uint32_t>((file_bytes[256 + i * 8 + 6] >> 4) & 0x03u) << 16);
        uint32_t start_sec = file_bytes[256 + i * 8 + 7] |
                             (static_cast<uint32_t>(file_bytes[256 + i * 8 + 6] & 0x03u) << 8);
        size_t boff = static_cast<size_t>(start_sec) * 256u;
        if (boff < file_bytes.size()) {
          size_t take = std::min<size_t>(flen, file_bytes.size() - boff);
          LhaEntry fe;
          fe.path = nm;
          fe.data.assign(file_bytes.begin() + boff, file_bytes.begin() + boff + take);
          extracted.push_back(std::move(fe));
        }
      }
    }
    if (out.volume_label.empty()) out.volume_label = "BBC_" + stem;
  }
  // 9. Check for Apple Macintosh 400 KB / 800 KB GCR & 1.44 MB HFS (.mac, .dc42, or MFS 0xD2D7 / HFS 'BD' at offset 1024)
  else if (ext == ".mac" || ext == ".dc42" || file_bytes.size() == 409600u ||
           (file_bytes.size() >= 2048 &&
            ((file_bytes[1024] == 0xD2 && file_bytes[1025] == 0xD7) ||
             (file_bytes[1024] == 'B' && file_bytes[1025] == 'D')))) {
    bool is_400k = (file_bytes.size() <= 409600u);
    bool is_1440k = (file_bytes.size() >= 1474560u);
    out.format = is_400k ? CatweaselDiskFormat::Macintosh400K_GCR
                         : (is_1440k ? CatweaselDiskFormat::Macintosh1440K_HFS
                                     : CatweaselDiskFormat::Macintosh800K_GCR);
    out.format_name = is_400k ? "Apple Macintosh 3.5\" GCR 400 KB (.MAC/.DSK)"
                              : (is_1440k ? "Apple Macintosh 3.5\" SuperDrive MFM 1440 KB (.MAC)"
                                          : "Apple Macintosh 3.5\" GCR 800 KB (.MAC/.DSK)");
    bool is_mfs = (file_bytes.size() >= 2048 && file_bytes[1024] == 0xD2 && file_bytes[1025] == 0xD7);
    bool is_hfs = (file_bytes.size() >= 2048 && file_bytes[1024] == 'B' && file_bytes[1025] == 'D');
    out.filesystem_name = is_mfs ? "Apple Macintosh MFS (Master Directory Block $D2D7)"
                                 : (is_hfs ? "Apple Macintosh HFS (Hierarchical File System 'BD')"
                                           : "Apple Macintosh Disk Image");
    out.dos_driver_name = "MAC0: (multidisk.device flags 8)";
    out.cylinders = 80;
    out.heads = is_400k ? 1 : 2;
    out.sectors_per_track = is_1440k ? 18 : 10;  // Variable 8..12 GCR sectors/track on 400K/800K (avg 10)
    out.sector_bytes = 512;
    out.total_sectors = static_cast<uint32_t>(file_bytes.size() / 512u);
    out.encoding_type = is_1440k ? 1 : 3;  // MFM for 1440K, Apple GCR for 400K/800K
    out.rpm_mode = is_1440k ? 0 : 2;       // Variable speed GCR (394..590 RPM)
    out.multidisk_flags = 8;
    out.linear_sectors = file_bytes;

    if ((is_mfs || is_hfs) && file_bytes.size() >= 1100) {
      uint8_t nlen = std::min<uint8_t>(file_bytes[1024 + 36], 27);
      out.volume_label = clean_amiga_fname(std::string(reinterpret_cast<const char*>(file_bytes.data() + 1024 + 37), nlen));
    }
    if (out.volume_label.empty()) out.volume_label = !dc42_label.empty() ? dc42_label : ("MAC_" + stem);

    if (is_mfs && file_bytes.size() >= 4096) {
      uint16_t dir_st = cw_be16(file_bytes.data() + 1024 + 16);
      uint16_t dir_blks = cw_be16(file_bytes.data() + 1024 + 18);
      uint16_t alloc_st = cw_be16(file_bytes.data() + 1024 + 28);
      uint32_t al_blk_sz = cw_be32(file_bytes.data() + 1024 + 20);
      if (al_blk_sz == 0) al_blk_sz = 1024;
      for (uint16_t b = 0; b < dir_blks; ++b) {
        size_t boff = static_cast<size_t>(dir_st + b) * 512u;
        if (boff + 512u > file_bytes.size()) break;
        size_t pos = 0;
        while (pos + 52 <= 512u) {
          const uint8_t* de = file_bytes.data() + boff + pos;
          if ((de[0] & 0x80u) == 0) break;
          uint8_t nlen = de[50];
          if (pos + 51 + nlen > 512u) break;
          std::string fn = clean_amiga_fname(std::string(reinterpret_cast<const char*>(de + 51), nlen));
          uint16_t st_blk = cw_be16(de + 24);
          uint32_t df_len = cw_be32(de + 26);
          if (!fn.empty()) {
            LhaEntry fe;
            fe.path = fn;
            if (st_blk >= 2 && df_len > 0) {
              size_t foff = static_cast<size_t>(alloc_st) * 512u + static_cast<size_t>(st_blk - 2) * al_blk_sz;
              if (foff < file_bytes.size()) {
                size_t take = std::min<size_t>(df_len, file_bytes.size() - foff);
                fe.data.assign(file_bytes.begin() + foff, file_bytes.begin() + foff + take);
              }
            }
            extracted.push_back(std::move(fe));
          }
          size_t entry_sz = 51u + nlen;
          if (entry_sz & 1u) ++entry_sz;
          pos += entry_sz;
        }
      }
    }
  }
  // 10. Check for Amiga DD (880 KB), Amiga HD (1760 KB), or Catweasel Extra DD (1160 KB) / HD (2380 KB)
  else if (ext == ".adf" || ext == ".adz" || ext == ".cw" ||
           file_bytes.size() == 901120u || file_bytes.size() == 1802240u ||
           file_bytes.size() == 1187840u || file_bytes.size() == 2437120u) {
    bool is_cw_extra_dd = (file_bytes.size() == 1187840u);
    bool is_cw_extra_hd = (file_bytes.size() == 2437120u);
    bool is_hd = (file_bytes.size() == 1802240u);
    if (is_cw_extra_dd || is_cw_extra_hd) {
      out.format = is_cw_extra_hd ? CatweaselDiskFormat::CatweaselExtraHD_2380K
                                  : CatweaselDiskFormat::CatweaselExtraDD_1160K;
      out.format_name = is_cw_extra_hd ? "Catweasel Extra 3.5\" HD 2380 KB (.ADF/.CW)"
                                       : "Catweasel Extra 3.5\" DD 1160 KB (.ADF/.CW)";
      out.filesystem_name = "Amiga OFS / FFS (Catweasel High-Capacity Format)";
      out.dos_driver_name = is_cw_extra_hd ? "CW1: (multidisk.device Extra 2380K)" : "CW0: (multidisk.device Extra 1160K)";
      out.cylinders = 80;
      out.heads = 2;
      out.sectors_per_track = is_cw_extra_hd ? 29 : 14;
      out.sector_bytes = 512;
      out.total_sectors = static_cast<uint32_t>(file_bytes.size() / 512u);
      out.encoding_type = 0;  // Amiga MFM
      out.rpm_mode = 0;       // 300 RPM
      out.multidisk_flags = is_cw_extra_hd ? 5 : 4;
      out.volume_label = "CW_EXTRA_" + stem;
      out.linear_sectors = file_bytes;
    } else {
      out.format = is_hd ? CatweaselDiskFormat::AmigaHD_1760K : CatweaselDiskFormat::AmigaDD_880K;
      out.format_name = is_hd ? "Amiga 3.5\" High Density 1760 KB (.ADF/.DMS)"
                              : "Amiga 3.5\" Double Density 880 KB (.ADF/.DMS)";
      out.filesystem_name = (file_bytes.size() >= 4 && file_bytes[0] == 'D' && file_bytes[1] == 'O' && file_bytes[2] == 'S')
                                ? ((file_bytes[3] & 1) ? "AmigaDOS Fast File System (FFS)" : "AmigaDOS Old File System (OFS)")
                                : "Amiga Trackdisk MFM (Custom / Bootable)";
      out.dos_driver_name = is_hd ? "MD0: (multidisk.device flags 1, 300 RPM HD)" : "MD0: (multidisk.device flags 0)";
      out.cylinders = 80;
      out.heads = 2;
      out.sectors_per_track = is_hd ? 22 : 11;
      out.sector_bytes = 512;
      out.total_sectors = is_hd ? 3520 : 1760;
      out.encoding_type = 0;  // Amiga MFM
      out.rpm_mode = 0;       // Catweasel spins Amiga HD disks at 300 RPM (1.3x faster than standard 150 RPM!)
      out.multidisk_flags = is_hd ? 1 : 0;
      out.volume_label = stem;
      size_t root_off = (is_hd ? 1760u : 880u) * 512u;
      if (root_off + 512u <= file_bytes.size() && get_long(file_bytes, static_cast<int>(root_off)) == 2u) {
        uint8_t nl = file_bytes[root_off + 432];
        if (nl >= 1 && nl <= 30) {
          out.volume_label = clean_amiga_fname(std::string(reinterpret_cast<const char*>(file_bytes.data() + root_off + 433), nl));
        }
      }
      out.linear_sectors = file_bytes;
      out.amiga_adf_image = file_bytes;
      return true;
    }
  }
  // 11. Otherwise: IBM PC / MS-DOS (.img, .ima, .vfd, .flp) or Atari ST (.st, .msa) FAT12 Disk Image
  else {
    bool is_atari = is_msa || (ext == ".st") ||
                    (file_bytes.size() >= 512 && file_bytes[0] == 0x60 &&
                     get_le16_raw(file_bytes.data() + 11) == 512);
    uint32_t spt = 9, heads = 2, cyls = 80;
    if (is_msa && msa_spt > 0) {
      cyls = msa_cyls;
      heads = msa_heads;
      spt = msa_spt;
    } else if (file_bytes.size() == 368640u) {
      cyls = 40; heads = 2; spt = 9;
    } else if (file_bytes.size() == 737280u) {
      cyls = 80; heads = 2; spt = 9;
    } else if (file_bytes.size() == 819200u) {
      cyls = 80; heads = 2; spt = 10;
    } else if (file_bytes.size() == 1228800u) {
      cyls = 80; heads = 2; spt = 15;
    } else if (file_bytes.size() >= 1474560u) {
      cyls = 80; heads = 2; spt = 18;
    } else if (file_bytes.size() >= 512 && get_le16_raw(file_bytes.data() + 24) >= 8 &&
               get_le16_raw(file_bytes.data() + 24) <= 36) {
      spt = get_le16_raw(file_bytes.data() + 24);
      heads = std::clamp<uint32_t>(get_le16_raw(file_bytes.data() + 26), 1u, 2u);
      cyls = std::max<uint32_t>(1u, static_cast<uint32_t>(file_bytes.size() / (512u * spt * heads)));
    }

    if (is_atari) {
      if (spt >= 18) {
        out.format = CatweaselDiskFormat::AtariSt1440K;
        out.format_name = "Atari ST 3.5\" HD 1440 KB (.ST/.MSA)";
      } else if (spt == 10) {
        out.format = CatweaselDiskFormat::AtariSt800K;
        out.format_name = "Atari ST 3.5\" DD 800 KB 10-Sector (.ST/.MSA)";
      } else {
        out.format = CatweaselDiskFormat::AtariSt720K;
        out.format_name = "Atari ST 3.5\" DD 720 KB (.ST/.MSA)";
      }
      out.filesystem_name = "Atari TOS / GEMDOS FAT12";
      out.dos_driver_name = "ST0: (multidisk.device flags 6)";
      out.multidisk_flags = 6;
    } else {
      if (cyls == 40 && spt == 9) {
        out.format = CatweaselDiskFormat::MsDos360K_525;
        out.format_name = "MS-DOS 5.25\" DD 360 KB (.IMG/.IMA)";
      } else if (spt == 10) {
        out.format = CatweaselDiskFormat::MsDos800K;
        out.format_name = "MS-DOS 3.5\"/5.25\" DD 800 KB (.IMG/.IMA)";
      } else if (spt == 15) {
        out.format = CatweaselDiskFormat::MsDos1200K_525;
        out.format_name = "MS-DOS 5.25\" HD 1200 KB (.IMG/.IMA)";
      } else if (spt >= 18) {
        out.format = CatweaselDiskFormat::MsDos1440K_35;
        out.format_name = "MS-DOS 3.5\" HD 1440 KB (.IMG/.IMA)";
      } else {
        out.format = CatweaselDiskFormat::MsDos720K_35;
        out.format_name = "MS-DOS 3.5\" DD 720 KB (.IMG/.IMA)";
      }
      out.filesystem_name = "IBM PC / MS-DOS FAT12 (CrossDOS / multidisk.device)";
      out.dos_driver_name = (spt >= 15) ? "PH0: (multidisk.device flags 3)" : "PC0: (multidisk.device flags 2)";
      out.multidisk_flags = (spt >= 15) ? 3 : 2;
    }
    out.cylinders = cyls;
    out.heads = heads;
    out.sectors_per_track = spt;
    out.sector_bytes = 512;
    out.total_sectors = static_cast<uint32_t>(file_bytes.size() / 512u);
    out.encoding_type = 1;  // IBM/ISO MFM
    out.rpm_mode = (spt == 15) ? 1 : 0;  // 360 RPM for 5.25" 1.2 MB HD, 300 RPM otherwise
    out.linear_sectors = file_bytes;

    parse_fat12_image(file_bytes, out.volume_label, extracted);
    if (out.volume_label.empty()) out.volume_label = (is_atari ? "ATARIST_" : "MSDOS_") + stem;
  }

  out.extracted_files = static_cast<uint32_t>(extracted.size());

  // Build CATWEASEL_DISK_INFO.TXT manifest and mountable 880 KB AmigaDOS OFS bridge ADF volume
  std::string info_txt =
      "========================================================================\r\n"
      " INDIVIDUAL COMPUTERS CATWEASEL UNIVERSAL FLOPPY CONTROLLER\r\n"
      " Multi-Format Foreign Disk Image Mounted via multidisk.device\r\n"
      "========================================================================\r\n"
      "Source Image     : " + std::filesystem::path(path).filename().string() + "\r\n"
      "Detected Format  : " + out.format_name + "\r\n"
      "File System      : " + out.filesystem_name + "\r\n"
      "Volume Label     : " + out.volume_label + "\r\n"
      "Amiga DOSDriver  : " + out.dos_driver_name + "\r\n"
      "Disk Geometry    : " + std::to_string(out.cylinders) + " Cylinders x " +
      std::to_string(out.heads) + " Heads x " + std::to_string(out.sectors_per_track) +
      " Sectors x " + std::to_string(out.sector_bytes) + " Bytes\r\n"
      "Total Capacity   : " + std::to_string(out.raw_image_bytes / 1024u) + " KB (" +
      std::to_string(out.total_sectors) + " sectors)\r\n"
      "Extracted Files  : " + std::to_string(out.extracted_files) + "\r\n"
      "------------------------------------------------------------------------\r\n"
      "DIRECTORY LISTING:\r\n";
  for (const auto& e : extracted) {
    if (e.is_dir) {
      info_txt += "  [DIR]  " + e.path + "\r\n";
    } else {
      info_txt += "  [FILE] " + e.path + " (" + std::to_string(e.data.size()) + " bytes)\r\n";
    }
  }
  info_txt += "========================================================================\r\n";

  LhaEntry manifest;
  manifest.path = "CATWEASEL_DISK_INFO.TXT";
  manifest.data.assign(info_txt.begin(), info_txt.end());
  extracted.push_back(std::move(manifest));

  return build_amiga_ofs_adf_bytes(out.volume_label, extracted, out.amiga_adf_image);
}

bool create_sample_catweasel_disk_image(CatweaselDiskFormat fmt, const std::string& out_path) {
  std::error_code ec;
  auto parent = std::filesystem::path(out_path).parent_path();
  if (!parent.empty()) std::filesystem::create_directories(parent, ec);

  auto build_fat12_sample = [&](uint32_t cyls, uint32_t heads, uint32_t spt, bool is_atari,
                                const char* vol_name11, const char* readme_name,
                                const std::string& readme_body) -> bool {
    uint32_t tot_sec = cyls * heads * spt;
    std::vector<uint8_t> img(tot_sec * 512u, 0);
    if (is_atari) {
      img[0] = 0x60; img[1] = 0x38;  // 68000 BRA.S
      std::memcpy(img.data() + 2, "TOS 1.04", 8);
      img[8] = 0x12; img[9] = 0x34; img[10] = 0x56;  // 24-bit Atari ST disk serial
    } else {
      img[0] = 0xEB; img[1] = 0x3C; img[2] = 0x90;  // x86 JMP SHORT
      std::memcpy(img.data() + 3, "MSDOS5.0", 8);
    }
    uint8_t spc = (tot_sec <= 1600) ? 2 : 1;
    uint16_t spf = (tot_sec <= 720) ? 2 : (tot_sec <= 1600 ? 3 : (spt == 15 ? 7 : 9));
    uint16_t root_ents = (tot_sec <= 1600) ? 112 : 224;
    put_le16(img.data() + 11, 512);
    img[13] = spc;
    put_le16(img.data() + 14, 1);
    img[16] = 2;
    put_le16(img.data() + 17, root_ents);
    put_le16(img.data() + 19, static_cast<uint16_t>(tot_sec));
    img[21] = (cyls == 40) ? 0xFD : (spt >= 15 ? 0xF0 : 0xF9);
    put_le16(img.data() + 22, spf);
    put_le16(img.data() + 24, static_cast<uint16_t>(spt));
    put_le16(img.data() + 26, static_cast<uint16_t>(heads));
    img[38] = 0x29;
    put_le32(img.data() + 39, 0x19974626u);
    std::memcpy(img.data() + 43, vol_name11, 11);
    std::memcpy(img.data() + 54, "FAT12   ", 8);
    img[510] = 0x55; img[511] = 0xAA;

    uint8_t* fat1 = img.data() + 512u;
    uint8_t* fat2 = img.data() + (1u + spf) * 512u;
    uint8_t* root = img.data() + (1u + 2u * spf) * 512u;
    uint32_t root_secs = (root_ents * 32u + 511u) / 512u;
    uint32_t data_sec = 1u + 2u * spf + root_secs;

    // FAT12 reserved clusters 0 & 1 + cluster 2 = EOF (0xFFF)
    fat1[0] = img[21]; fat1[1] = 0xFF; fat1[2] = 0xFF;
    fat1[3] = 0xFF;    fat1[4] = 0x0F;
    std::memcpy(fat2, fat1, spf * 512u);

    // Entry 0: Volume Label
    std::memcpy(root + 0, vol_name11, 11);
    root[11] = 0x08;
    // Entry 1: README file in Cluster 2
    std::memcpy(root + 32, readme_name, 11);
    root[32 + 11] = 0x20;
    put_le16(root + 32 + 26, 2);
    put_le32(root + 32 + 28, static_cast<uint32_t>(readme_body.size()));
    std::memcpy(img.data() + data_sec * 512u, readme_body.data(),
                std::min<size_t>(readme_body.size(), static_cast<size_t>(spc) * 512u));
    return save(out_path, img);
  };

  switch (fmt) {
    case CatweaselDiskFormat::AmigaDD_880K:
      return create_adf(out_path, AdfKind::Ofs, "Catweasel_AmigaDD", false);
    case CatweaselDiskFormat::AmigaHD_1760K:
      return create_adf(out_path, AdfKind::Ffs, "Catweasel_AmigaHD", true);
    case CatweaselDiskFormat::CatweaselExtraDD_1160K: {
      std::vector<uint8_t> img(1187840u, 0);
      put_long(img, 0, 0x444F5300u);
      return save(out_path, img);
    }
    case CatweaselDiskFormat::CatweaselExtraHD_2380K: {
      std::vector<uint8_t> img(2437120u, 0);
      put_long(img, 0, 0x444F5301u);
      return save(out_path, img);
    }
    case CatweaselDiskFormat::MsDos360K_525:
      return build_fat12_sample(40, 2, 9, false, "CW_PC360KB ", "README  TXT",
                                "Catweasel MS-DOS 5.25\" 360 KB DD Floppy Disk Image (PC0: multidisk.device).\r\n");
    case CatweaselDiskFormat::MsDos720K_35:
      return build_fat12_sample(80, 2, 9, false, "CW_PC720KB ", "README  TXT",
                                "Catweasel MS-DOS 3.5\" 720 KB DD Floppy Disk Image (PC0: multidisk.device).\r\n");
    case CatweaselDiskFormat::MsDos800K:
      return build_fat12_sample(80, 2, 10, false, "CW_PC800KB ", "README  TXT",
                                "Catweasel MS-DOS 800 KB 10-Sector Floppy Disk Image (PC0: multidisk.device).\r\n");
    case CatweaselDiskFormat::MsDos1200K_525:
      return build_fat12_sample(80, 2, 15, false, "CW_PC1200K ", "README  TXT",
                                "Catweasel MS-DOS 5.25\" 1.2 MB HD Floppy Disk Image (PH0: multidisk.device).\r\n");
    case CatweaselDiskFormat::MsDos1440K_35:
      return build_fat12_sample(80, 2, 18, false, "CW_PC1440K ", "README  TXT",
                                "Catweasel MS-DOS 3.5\" 1.44 MB HD Floppy Disk Image (PH0: multidisk.device).\r\n");
    case CatweaselDiskFormat::AtariSt720K:
    case CatweaselDiskFormat::AtariSt800K:
    case CatweaselDiskFormat::AtariSt1440K: {
      uint32_t spt = (fmt == CatweaselDiskFormat::AtariSt1440K) ? 18 : (fmt == CatweaselDiskFormat::AtariSt800K ? 10 : 9);
      return build_fat12_sample(80, 2, spt, true, "CW_ATARIST ", "READ_ME TOS",
                                "Catweasel Atari ST TOS/GEMDOS Floppy Disk Image (ST0: multidisk.device).\r\n");
    }
    case CatweaselDiskFormat::Cbm1541_170K_D64:
    case CatweaselDiskFormat::Cbm1571_341K_D71: {
      bool is_71 = (fmt == CatweaselDiskFormat::Cbm1571_341K_D71);
      std::vector<uint8_t> img(is_71 ? 349696u : 174848u, 0);
      int bam = cbm_1541_ts_offset(18, 0, img.size());
      img[bam + 0] = 18; img[bam + 1] = 1; img[bam + 2] = 'A'; img[bam + 3] = is_71 ? 0x80 : 0x00;
      std::memset(img.data() + bam + 0x90, 0xA0, 27);
      const char* dname = is_71 ? "CATWEASEL 1571" : "CATWEASEL 1541";
      std::memcpy(img.data() + bam + 0x90, dname, std::strlen(dname));
      img[bam + 0xA2] = 'C'; img[bam + 0xA3] = 'W'; img[bam + 0xA5] = '2'; img[bam + 0xA6] = 'A';
      int dir = cbm_1541_ts_offset(18, 1, img.size());
      img[dir + 0] = 0; img[dir + 1] = 0xFF;
      img[dir + 2] = 0x82;  // Closed PRG
      img[dir + 3] = 1; img[dir + 4] = 0;  // Track 1 Sector 0
      std::memset(img.data() + dir + 5, 0xA0, 16);
      const char* fname = "C64 CATWEASEL";
      std::memcpy(img.data() + dir + 5, fname, std::strlen(fname));
      img[dir + 30] = 1; img[dir + 31] = 0;
      // Write C64 BASIC PRG at Track 1 Sector 0 (offset 0)
      const std::string prg_payload = "\x01\x08\x0B\x08\x0A\x00\x99\"CATWEASEL C64 1541/1571 DISK READY\"\x00\x00\x00";
      img[0] = 0; img[1] = static_cast<uint8_t>(prg_payload.size() + 1);
      std::memcpy(img.data() + 2, prg_payload.data(), prg_payload.size());
      return save(out_path, img);
    }
    case CatweaselDiskFormat::Cbm1581_800K_D81: {
      std::vector<uint8_t> img(819200u, 0);
      int hdr = (39 * 40 + 0) * 256;
      img[hdr + 0] = 40; img[hdr + 1] = 3; img[hdr + 2] = 'D';
      std::memset(img.data() + hdr + 4, 0xA0, 25);
      std::memcpy(img.data() + hdr + 4, "CATWEASEL 1581", 14);
      img[hdr + 0x16] = 'C'; img[hdr + 0x17] = 'W'; img[hdr + 0x19] = '3'; img[hdr + 0x1A] = 'D';
      int dir = (39 * 40 + 3) * 256;
      img[dir + 0] = 0; img[dir + 1] = 0xFF;
      img[dir + 2] = 0x82;  // Closed PRG
      img[dir + 3] = 1; img[dir + 4] = 0;
      std::memset(img.data() + dir + 5, 0xA0, 16);
      std::memcpy(img.data() + dir + 5, "C128 DEMO", 9);
      img[dir + 30] = 1; img[dir + 31] = 0;
      const char* msg = "\x01\x08" "CATWEASEL CBM 1581 800KB MFM DISK IMAGE";
      img[0] = 0; img[1] = 42;
      std::memcpy(img.data() + 2, msg, 41);
      return save(out_path, img);
    }
    case CatweaselDiskFormat::AppleII_140K_DOS33: {
      std::vector<uint8_t> img(143360u, 0);
      int vtoc = (17 * 16 + 0) * 256;
      img[vtoc + 1] = 17; img[vtoc + 2] = 15; img[vtoc + 3] = 3; img[vtoc + 6] = 254;
      img[vtoc + 0x34] = 35; img[vtoc + 0x35] = 16; put_le16(img.data() + vtoc + 0x36, 256);
      int cat = (17 * 16 + 15) * 256;
      img[cat + 1] = 0; img[cat + 2] = 0;
      uint8_t* de = img.data() + cat + 11;
      de[0] = 1; de[1] = 0; de[2] = 0x80;  // Locked TXT file, T/S list at T1 S0
      std::memset(de + 3, ' ' | 0x80, 30);
      const char* fn = "HELLO_APPLE2";
      for (size_t i = 0; fn[i]; ++i) de[3 + i] = static_cast<uint8_t>(fn[i]) | 0x80u;
      de[33] = 2; de[34] = 0;
      int tsl = (1 * 16 + 0) * 256;
      img[tsl + 12] = 1; img[tsl + 13] = 1;  // Data at T1 S1
      int dat = (1 * 16 + 1) * 256;
      const char* txt = "CATWEASEL APPLE II 5.25\" 140KB DOS 3.3 GCR DISK READY.\r\n";
      std::memcpy(img.data() + dat, txt, std::strlen(txt));
      return save(out_path, img);
    }
    case CatweaselDiskFormat::AppleII_140K_ProDOS: {
      std::vector<uint8_t> img(143360u, 0);
      img[1024 + 4] = 0xF0 | 10;
      std::memcpy(img.data() + 1024 + 5, "CW.PRODOS.", 10);
      img[1024 + 0x23] = 39; img[1024 + 0x24] = 13;
      uint8_t* fe = img.data() + 1024 + 4 + 39;
      fe[0] = 0x10 | 10;  // Seedling file, 10-char name
      std::memcpy(fe + 1, "README.TXT", 10);
      fe[16] = 0x04;  // TXT
      put_le16(fe + 17, 6);  // Key block 6
      const char* txt = "Catweasel Apple II ProDOS 140KB GCR Disk Image.\r\n";
      fe[21] = static_cast<uint8_t>(std::strlen(txt));
      std::memcpy(img.data() + 6 * 512, txt, std::strlen(txt));
      return save(out_path, img);
    }
    case CatweaselDiskFormat::Macintosh400K_GCR:
    case CatweaselDiskFormat::Macintosh800K_GCR:
    case CatweaselDiskFormat::Macintosh1440K_HFS: {
      size_t dsz = (fmt == CatweaselDiskFormat::Macintosh400K_GCR) ? 409600u
                 : (fmt == CatweaselDiskFormat::Macintosh1440K_HFS ? 1474560u : 819200u);
      std::vector<uint8_t> img(dsz, 0);
      // Write Macintosh MFS ($D2D7) Master Directory Block at offset 1024 + 1 file in Block 4
      img[1024 + 0] = 0xD2; img[1024 + 1] = 0xD7;
      img[1024 + 12] = 0; img[1024 + 13] = 1;  // 1 file
      img[1024 + 16] = 0; img[1024 + 17] = 4;  // Directory starts at sector 4
      img[1024 + 18] = 0; img[1024 + 19] = 2;  // 2 directory sectors
      img[1024 + 20] = 0; img[1024 + 21] = 0; img[1024 + 22] = 0x04; img[1024 + 23] = 0x00;  // 1024B alloc blk
      img[1024 + 28] = 0; img[1024 + 29] = 6;  // Alloc blocks start at sector 6
      const char* vname = "CatweaselMac";
      img[1024 + 36] = static_cast<uint8_t>(std::strlen(vname));
      std::memcpy(img.data() + 1024 + 37, vname, std::strlen(vname));
      uint8_t* de = img.data() + 4 * 512;
      de[0] = 0x80;
      std::memcpy(de + 4, "TEXTCWFL", 8);
      de[24] = 0; de[25] = 2;  // Start alloc block 2
      const char* mtxt = "Catweasel Apple Macintosh 400K/800K GCR Disk Image (MAC0: multidisk.device).\r\n";
      uint32_t mlen = static_cast<uint32_t>(std::strlen(mtxt));
      de[28] = static_cast<uint8_t>((mlen >> 8) & 0xFFu);
      de[29] = static_cast<uint8_t>(mlen & 0xFFu);
      const char* mfn = "Mac_Catweasel_ReadMe.txt";
      de[50] = static_cast<uint8_t>(std::strlen(mfn));
      std::memcpy(de + 51, mfn, std::strlen(mfn));
      std::memcpy(img.data() + 6 * 512, mtxt, mlen);
      return save(out_path, img);
    }
    case CatweaselDiskFormat::AmstradCpc_DSK: {
      std::vector<uint8_t> img(256 + 40 * (256 + 9 * 512), 0);
      std::memcpy(img.data(), "MV - CPCEMU Disk-File\r\nDisk-Info\r\nCatweasel", 43);
      img[48] = 40; img[49] = 1;
      put_le16(img.data() + 50, 256 + 9 * 512);
      for (int t = 0; t < 40; ++t) {
        size_t toff = 256 + static_cast<size_t>(t) * (256 + 9 * 512);
        std::memcpy(img.data() + toff, "Track-Info\r\n", 12);
        img[toff + 16] = static_cast<uint8_t>(t);
        img[toff + 20] = 2; img[toff + 21] = 9; img[toff + 22] = 0x4E; img[toff + 23] = 0xE5;
        std::memset(img.data() + toff + 256, 0xE5, 9 * 512);
      }
      // Put 1 CP/M file entry in Track 0 Sector 0
      uint8_t* de = img.data() + 256 + 256;
      de[0] = 0;
      std::memcpy(de + 1, "CATWEASL", 8);
      std::memcpy(de + 9, "TXT", 3);
      de[12] = 0; de[15] = 1; de[16] = 2;
      const char* ctxt = "Catweasel Amstrad CPC / Spectrum +3 DSK Image Ready.\r\n";
      std::memcpy(de + 2 * 1024, ctxt, std::strlen(ctxt));
      return save(out_path, img);
    }
    case CatweaselDiskFormat::AcornBbc_SSD_DSD: {
      std::vector<uint8_t> img(102400u, 0);
      std::memcpy(img.data(), "CW_ACORN", 8);
      std::memcpy(img.data() + 256, "BBC ", 4);
      img[256 + 5] = 8;  // 1 file (1 * 8)
      img[256 + 6] = 0x01; img[256 + 7] = 0x90;  // 400 sectors
      std::memcpy(img.data() + 8, "!BOOT  $", 8);
      const char* btxt = "*CAT\r\nPRINT \"CATWEASEL ACORN BBC MICRO DFS DISK READY\"\r\n";
      uint16_t blen = static_cast<uint16_t>(std::strlen(btxt));
      put_le16(img.data() + 256 + 8 + 4, blen);
      img[256 + 8 + 7] = 2;  // Start sector 2
      std::memcpy(img.data() + 2 * 256, btxt, blen);
      return save(out_path, img);
    }
    default:
      return false;
  }
}

void ensure_sample_catweasel_disks(const std::string& dir_path) {
  struct SampleDef {
    CatweaselDiskFormat fmt;
    const char* filename;
  };
  static const SampleDef kSamples[] = {
      {CatweaselDiskFormat::MsDos720K_35, "msdos_720k_dd.img"},
      {CatweaselDiskFormat::MsDos1440K_35, "msdos_1440k_hd.ima"},
      {CatweaselDiskFormat::AtariSt720K, "atarist_720k_tos.st"},
      {CatweaselDiskFormat::Cbm1541_170K_D64, "c64_1541_170k.d64"},
      {CatweaselDiskFormat::Cbm1571_341K_D71, "c128_1571_341k.d71"},
      {CatweaselDiskFormat::Cbm1581_800K_D81, "cbm_1581_800k.d81"},
      {CatweaselDiskFormat::AppleII_140K_DOS33, "apple2_dos33_140k.dsk"},
      {CatweaselDiskFormat::AppleII_140K_ProDOS, "apple2_prodos_140k.po"},
      {CatweaselDiskFormat::Macintosh800K_GCR, "macintosh_800k_gcr.mac"},
      {CatweaselDiskFormat::AmstradCpc_DSK, "amstrad_cpc_cpm.dsk"},
      {CatweaselDiskFormat::AcornBbc_SSD_DSD, "acorn_bbc_dfs.ssd"},
      {CatweaselDiskFormat::CatweaselExtraDD_1160K, "catweasel_extra_1160k.cw"},
  };
  std::error_code ec;
  std::filesystem::create_directories(dir_path, ec);
  for (const auto& s : kSamples) {
    std::string full = dir_path + "/" + s.filename;
    if (!std::filesystem::exists(full, ec)) {
      create_sample_catweasel_disk_image(s.fmt, full);
    }
  }
}

bool create_hdf_sparse(const std::string& path, int size_gb, bool ffs, const std::string& label) {
  if (size_gb < 1) size_gb = 1;
  if (size_gb > 100) size_gb = 100;
  const uint64_t bytes = static_cast<uint64_t>(size_gb) * 1024ull * 1024ull * 1024ull;
#ifdef _WIN32
  HANDLE h = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD dummy = 0;
  DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &dummy, nullptr);
  LARGE_INTEGER li;
  li.QuadPart = static_cast<LONGLONG>(bytes);
  if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN) || !SetEndOfFile(h)) {
    CloseHandle(h);
    return false;
  }
  CloseHandle(h);
#else
  {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
  }
  std::error_code rec;
  std::filesystem::resize_file(path, bytes, rec);
  if (rec) return false;
#endif
  // 2 GB bootable FFS partition is large enough for Workbench 3.1; the file itself is 100 GB.
  const std::string tmp = path + ".rdbtmp";
  if (!create_hdf(tmp, 2048, true, ffs, label, true)) return false;
  std::ifstream in(tmp, std::ios::binary);
  std::vector<uint8_t> hdr((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  in.close();
  std::error_code ec;
  std::filesystem::remove(tmp, ec);
  if (hdr.size() < 1024) return false;

  constexpr int kHeads = 4;
  constexpr int kSpt = 32;
  const uint32_t cyl = static_cast<uint32_t>(bytes / (static_cast<uint64_t>(kHeads) * kSpt * 512ull));
  auto get_long = [](const std::vector<uint8_t>& img, size_t off) -> uint32_t {
    return (static_cast<uint32_t>(img[off]) << 24) | (static_cast<uint32_t>(img[off + 1]) << 16) |
           (static_cast<uint32_t>(img[off + 2]) << 8) | img[off + 3];
  };
  auto put_long = [](std::vector<uint8_t>& img, size_t off, uint32_t v) {
    img[off] = static_cast<uint8_t>(v >> 24);
    img[off + 1] = static_cast<uint8_t>(v >> 16);
    img[off + 2] = static_cast<uint8_t>(v >> 8);
    img[off + 3] = static_cast<uint8_t>(v);
  };
  uint32_t rdbw[64];
  for (int i = 0; i < 64; ++i) rdbw[i] = get_long(hdr, static_cast<size_t>(i) * 4);
  rdbw[16] = cyl;
  rdbw[35] = cyl ? cyl - 1 : 0;
  rdbw[2] = 0;
  rdbw[2] = bsum(rdbw, 64);
  for (int i = 0; i < 64; ++i) put_long(hdr, static_cast<size_t>(i) * 4, rdbw[i]);

  std::fstream io(path, std::ios::binary | std::ios::in | std::ios::out);
  if (!io) return false;
  io.write(reinterpret_cast<const char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));
  return static_cast<bool>(io);
}

}  // namespace a500
