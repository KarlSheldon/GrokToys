#include "a500/floppy.hpp"
#include "a500/disk_image.hpp"

#include <cstring>

namespace a500 {
namespace {

// Encode 16 data bits (sitting at even bit positions 30, 28, ..., 2, 0) into a
// 32-bit MFM longword MSB-first, matching trackdisk.device (HRM Appendix C).
// Clock bit (2k+1) is 1 iff both adjacent data bits (left and right) are 0.
inline uint32_t mfm_encode_half(uint32_t even_bits, int& prev) {
  uint32_t d = even_bits & 0x55555555u;
  uint32_t inv = d ^ 0x55555555u;
  uint32_t left = (inv >> 1) | (prev ? 0u : 0x80000000u);
  uint32_t right = inv << 1;
  uint32_t clocks = left & right & 0xAAAAAAAAu;
  prev = static_cast<int>(d & 1u);
  return d | clocks;
}

inline void put_u32(uint16_t*& dst, uint32_t lw) {
  dst[0] = static_cast<uint16_t>(lw >> 16);
  dst[1] = static_cast<uint16_t>(lw);
  dst += 2;
}

inline void put_long_mfm(uint16_t*& dst, uint32_t lw, int& prev, uint32_t* csum_accum = nullptr) {
  uint32_t odd = mfm_encode_half((lw >> 1) & 0x55555555u, prev);
  uint32_t even = mfm_encode_half(lw & 0x55555555u, prev);
  if (csum_accum) *csum_accum ^= odd ^ even;
  put_u32(dst, odd);
  put_u32(dst, even);
}

}  // namespace

void Floppy::insert(std::vector<uint8_t> adf, bool write_protected, bool initial_boot) {
  if (adf.empty()) {
    eject();
    return;
  }
  if (adf.size() >= 56 && adf[0] == 'D' && adf[1] == 'M' && adf[2] == 'S' && adf[3] == '!') {
    std::vector<uint8_t> unpacked;
    if (decompress_dms_archive(adf, unpacked) && !unpacked.empty()) {
      adf = std::move(unpacked);
    }
  }
  if (adf.size() == 901120u) {
    repair_and_enrich_driver_adf(adf);
  }
  track_dirty_ = false;
  adf_ = std::move(adf);
  if (adf_.size() >= 1802240u) {
    hd_capable_ = true;
    id_ = 0x55555555u;
  } else {
    id_ = 0xFFFFFFFFu;
  }
  protect_ = write_protected;
  inserted_ = true;
  changed_ = !initial_boot;
  if (initial_boot) {
    cyl_ = 0;
    side_ = 0;
  }
  built_track_ = -1;
  build_track();
}

void Floppy::eject() {
  flush_dirty_track();
  inserted_ = false;
  changed_ = true;
  track_dirty_ = false;
  built_track_ = -1;
  adf_.clear();
  track_.clear();
}

void Floppy::reset() {
  flush_dirty_track();
  motor_ = false;
  selected_ = false;
  id_mode_ = false;
  id_ready_ = false;
  id_ = is_hd_disk() ? 0x55555555u : 0xFFFFFFFFu;
  id_clocks_ = 0;
  id_bit_ = true;
}

void Floppy::set_cia_lines(bool selected, bool motor_signal) {
  const bool rising_sel = selected && !selected_;
  const bool was_motor = motor_;
  if (selected) {
    motor_ = motor_signal;
    if (external_ && was_motor && !motor_) {
      id_mode_ = true;
      id_clocks_ = 0;
      id_ready_ = false;
    } else if (motor_) {
      id_mode_ = false;
      id_clocks_ = 0;
      id_ready_ = false;
    } else if (external_ && rising_sel && id_mode_) {
      if (id_clocks_ < 32) {
        id_ready_ = true;
        ++id_clocks_;
      } else {
        id_mode_ = false;
        id_ready_ = false;
      }
    }
  } else {
    id_ready_ = false;
  }
  if (!external_) {
    if (rising_sel && !motor_ && id_clocks_ < 32) {
      id_bit_ = (id_ & 0x80000000u) != 0;
      id_ <<= 1;
      ++id_clocks_;
    }
    if (!motor_signal && was_motor && selected) {
      id_ = is_hd_disk() ? 0x55555555u : 0xFFFFFFFFu;
      id_clocks_ = 0;
      id_bit_ = true;
    }
  }
  selected_ = selected;
}

void Floppy::select(bool on) {
  set_cia_lines(on, motor_);
}

void Floppy::set_motor(bool on) {
  set_cia_lines(selected_, on);
}

bool Floppy::ready() const {
  if (external_ && id_ready_ && !motor_) return true;
  if (!motor_) return false;
  return inserted_;
}

void Floppy::set_side(int side) {
  int ns = side ? 1 : 0;
  if (side_ != ns) {
    flush_dirty_track();
    side_ = ns;
    build_track();
  }
}

void Floppy::step(int direction_towards_zero) {
  if (!selected_) return;
  flush_dirty_track();
  if (inserted_) changed_ = false;
  if (direction_towards_zero) {
    if (cyl_ > 0) --cyl_;
  } else if (cyl_ < 79) {
    ++cyl_;
  }
  build_track();
}

void Floppy::build_track() {
  bit_index_ = 0;
  if (!inserted_ || adf_.size() < 512) {
    track_.clear();
    built_track_ = -1;
    return;
  }
  int track = cyl_ * 2 + side_;
  const size_t expected_words = is_hd_disk() ? 12680u : 6340u;
  if (track == built_track_ && track_.size() == expected_words) {
    return;
  }
  built_track_ = track;
  const int sectors = is_hd_disk() ? 22 : 11;
  const size_t track_words = is_hd_disk() ? 12680u : 6340u;
  track_.resize(track_words);
  uint16_t* dst = track_.data();
  uint16_t* end = dst + track_words;

  const uint8_t* base = nullptr;
  const size_t min_sz = static_cast<size_t>(sectors) * 160u * 512u;
  if (adf_.size() >= min_sz) {
    size_t off = static_cast<size_t>(track) * static_cast<size_t>(sectors) * 512u;
    if (off + static_cast<size_t>(sectors) * 512u <= adf_.size()) base = adf_.data() + off;
  }
  int prev = 0;
  uint8_t zero_sec[512]{};
  for (int sec = 0; sec < sectors; ++sec) {
    put_u32(dst, mfm_encode_half(0, prev));
    *dst++ = 0x4489;
    *dst++ = 0x4489;
    prev = 1;

    uint32_t hsum = 0;
    uint32_t info = 0xFF000000u | (static_cast<uint32_t>(track) << 16) |
                    (static_cast<uint32_t>(sec) << 8) | static_cast<uint32_t>(sectors - sec);
    put_long_mfm(dst, info, prev, &hsum);
    for (int i = 0; i < 8; ++i) put_u32(dst, mfm_encode_half(0, prev));
    hsum &= 0x55555555u;
    put_long_mfm(dst, hsum, prev);

    const uint8_t* raw = base ? (base + sec * 512) : zero_sec;
    uint32_t longs[128];
    uint32_t dsum = 0;
    for (int i = 0; i < 128; ++i) {
      uint32_t lw = (static_cast<uint32_t>(raw[i * 4]) << 24) |
                    (static_cast<uint32_t>(raw[i * 4 + 1]) << 16) |
                    (static_cast<uint32_t>(raw[i * 4 + 2]) << 8) |
                    static_cast<uint32_t>(raw[i * 4 + 3]);
      longs[i] = lw;
      dsum ^= ((lw >> 1) & 0x55555555u) ^ (lw & 0x55555555u);
    }
    dsum &= 0x55555555u;
    put_long_mfm(dst, dsum, prev);

    for (int i = 0; i < 128; ++i) {
      put_u32(dst, mfm_encode_half((longs[i] >> 1) & 0x55555555u, prev));
    }
    for (int i = 0; i < 128; ++i) {
      put_u32(dst, mfm_encode_half(longs[i] & 0x55555555u, prev));
    }
  }
  while (dst + 2 <= end) {
    put_u32(dst, mfm_encode_half(0, prev));
  }
  if (dst < end) *dst = 0xAAAA;
}

bool Floppy::dma_word(uint16_t& word, bool writing) {
  if (!selected_ || !inserted_ || !motor_ || track_.empty()) return false;
  if (writing) {
    if (protect_) return false;
    track_[bit_index_] = word;
    track_dirty_ = true;
    built_track_ = -1;
  } else {
    word = track_[bit_index_];
  }
  if (++bit_index_ >= track_.size()) bit_index_ = 0;
  return true;
}

bool Floppy::flush_dirty_track() {
  if (!track_dirty_ || !inserted_ || protect_ || track_.empty() || adf_.size() < 512) {
    track_dirty_ = false;
    return false;
  }
  const int track = cyl_ * 2 + side_;
  const size_t sectors = is_hd_disk() ? 22u : 11u;
  if (track < 0 || static_cast<size_t>(track + 1) * sectors * 512u > adf_.size()) {
    track_dirty_ = false;
    return false;
  }

  const size_t n = track_.size();
  const size_t total_bits = n * 16u;
  auto read_mfm16 = [&](size_t bit_pos) -> uint16_t {
    const size_t bp = bit_pos % total_bits;
    const size_t wi = bp >> 4;
    const unsigned bo = static_cast<unsigned>(bp & 15u);
    if (bo == 0) return track_[wi];
    const uint32_t pair = (static_cast<uint32_t>(track_[wi]) << 16) | track_[(wi + 1u) % n];
    return static_cast<uint16_t>(pair >> (16u - bo));
  };
  auto read_mfm32 = [&](size_t bit_pos) -> uint32_t {
    return (static_cast<uint32_t>(read_mfm16(bit_pos)) << 16) | read_mfm16(bit_pos + 16u);
  };

  bool any_written = false;
  uint32_t sr = 0;
  for (size_t b = 0; b < total_bits + 32u; ++b) {
    const size_t bp = b % total_bits;
    const uint16_t w = track_[bp >> 4];
    const unsigned bit = (w >> (15u - (bp & 15u))) & 1u;
    sr = (sr << 1) | bit;
    if (sr != 0x44894489u) continue;

    const size_t pos = b + 1u;
    const uint32_t info_odd = read_mfm32(pos);
    const uint32_t info_even = read_mfm32(pos + 32u);
    const uint32_t info = ((info_odd & 0x55555555u) << 1) | (info_even & 0x55555555u);
    const uint32_t fmt = (info >> 24) & 0xFFu;
    const uint32_t trk = (info >> 16) & 0xFFu;
    const uint32_t sec = (info >> 8) & 0xFFu;
    const uint32_t rem = info & 0xFFu;
    if (fmt != 0xFFu || trk != static_cast<uint32_t>(track) || sec >= sectors || rem != sectors - sec) {
      continue;
    }

    uint32_t hsum = (info_odd ^ info_even) & 0x55555555u;
    for (size_t i = 0; i < 8u; ++i) {
      hsum ^= read_mfm32(pos + 64u + i * 32u) & 0x55555555u;
    }
    const uint32_t hs_odd = read_mfm32(pos + 320u);
    const uint32_t hs_even = read_mfm32(pos + 352u);
    const uint32_t hsum_stored = ((hs_odd & 0x55555555u) << 1) | (hs_even & 0x55555555u);
    if ((hsum & 0x55555555u) != (hsum_stored & 0x55555555u)) continue;

    const uint32_t ds_odd = read_mfm32(pos + 384u);
    const uint32_t ds_even = read_mfm32(pos + 416u);
    const uint32_t dsum_stored = ((ds_odd & 0x55555555u) << 1) | (ds_even & 0x55555555u);

    uint8_t sec_buf[512];
    uint32_t dsum = 0;
    for (size_t i = 0; i < 128u; ++i) {
      const uint32_t mo = read_mfm32(pos + 448u + i * 32u);
      const uint32_t me = read_mfm32(pos + 4544u + i * 32u);
      dsum ^= (mo ^ me) & 0x55555555u;
      const uint32_t lw = ((mo & 0x55555555u) << 1) | (me & 0x55555555u);
      sec_buf[i * 4u + 0u] = static_cast<uint8_t>(lw >> 24);
      sec_buf[i * 4u + 1u] = static_cast<uint8_t>(lw >> 16);
      sec_buf[i * 4u + 2u] = static_cast<uint8_t>(lw >> 8);
      sec_buf[i * 4u + 3u] = static_cast<uint8_t>(lw);
    }
    if ((dsum & 0x55555555u) != (dsum_stored & 0x55555555u)) continue;

    std::memcpy(adf_.data() + (static_cast<size_t>(track) * sectors + sec) * 512u, sec_buf, 512u);
    any_written = true;
  }
  track_dirty_ = false;
  built_track_ = -1;
  return any_written;
}

}  // namespace a500
