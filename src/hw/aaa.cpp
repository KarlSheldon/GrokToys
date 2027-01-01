#include "a500/aaa.hpp"

#include "a500/machine.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>

namespace a500 {
namespace {

uint32_t be32(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

}  // namespace

AaaChipset::AaaChipset(Machine& m) : m_(m), fb_(1280 * 1024, 0) {
  reset();
}

void AaaChipset::reset() {
  std::memset(lreg_, 0, sizeof(lreg_));
  std::memset(aud_ctl_, 0, sizeof(aud_ctl_));
  std::memset(aud_lc_, 0, sizeof(aud_lc_));
  std::memset(aud_pt_, 0, sizeof(aud_pt_));
  std::memset(aud_len_, 0, sizeof(aud_len_));
  std::memset(aud_start_, 0, sizeof(aud_start_));
  std::memset(aud_end_, 0, sizeof(aud_end_));
  mary_div_ = 0;
  mary_wait_ = 0;
  mary_next_ = 1;
  mary_pcm_.clear();
  std::memset(aud_per_, 0, sizeof(aud_per_));
  std::memset(aud_vol_, 0, sizeof(aud_vol_));
  std::memset(aud_cnt_, 0, sizeof(aud_cnt_));
  std::memset(aud_sample_, 0, sizeof(aud_sample_));
  std::memset(bpl_pt_, 0, sizeof(bpl_pt_));
  for (int i = 0; i < 256; ++i) {
    const uint32_t g = static_cast<uint32_t>(i);
    clut_[i] = (g << 16) | (g << 8) | g;
  }
  display_active_ = false;
  mode_ = 0;
  planes_ = 0;
  fb_w_ = 640;
  fb_h_ = 480;
  ptr_hot_x_ = ptr_hot_y_ = ptr_still_frames_ = 0;
  ptr_last_pos_ = 0;
  mary_audio_ = true;
  screenmodes_registered_ = false;
}

bool AaaChipset::handles(uint32_t off12) const {
  off12 &= 0xFFFu;
  return off12 >= 0x200u;
}

uint16_t AaaChipset::read16(uint32_t off12) {
  off12 &= 0xFFEu;
  const uint32_t v = read32(off12 & ~3u);
  return (off12 & 2u) ? static_cast<uint16_t>(v) : static_cast<uint16_t>(v >> 16);
}

void AaaChipset::write16(uint32_t off12, uint16_t value) {
  off12 &= 0xFFEu;
  if (off12 == 0x498u) {
    ram_request_ = value;
    return;
  }
  if (off12 == 0x49Au) {
    m_.map_large_ram((static_cast<uint32_t>(ram_request_) << 16) | value);
    return;
  }
  uint32_t cur = read32(off12 & ~3u);
  if (off12 & 2u) cur = (cur & 0xFFFF0000u) | value;
  else cur = (cur & 0x0000FFFFu) | (static_cast<uint32_t>(value) << 16);
  write32(off12 & ~3u, cur);
}

uint32_t AaaChipset::read32(uint32_t off12) {
  off12 &= 0xFFCu;
  if (off12 >= 0x800u && off12 <= 0xBFCu) {
    return clut_[(off12 - 0x800u) >> 2];
  }
  if (off12 >= 0xC00u && off12 <= 0xFFCu) {
    return clut_[(off12 - 0xC00u) >> 2];
  }
  if (off12 == 0x400u) return 0x00000011u;  // RAM bank attributes: VRAM present
  if (off12 == 0x484u) return 0x00000007u;  // AAAFEATURES: 1 = line scroll and sprites, 2 = Mary sample DMA, 4 = 8 voices, CLUT planar
  if (off12 == 0x488u) return 0x00000AAAu;  // MONITORID: AAA
  if (off12 == 0x498u) return m_.large_ram_info();
  if (off12 >= 0x200u && off12 < 0x800u) {
    return lreg_[(off12 - 0x200u) >> 2];
  }
  return 0;
}

void AaaChipset::write32(uint32_t off12, uint32_t value) {
  off12 &= 0xFFCu;
  if (off12 >= 0xC00u && off12 <= 0xFFCu) {
    clut_[(off12 - 0xC00u) >> 2] = value & 0x01FFFFFFu;
    return;
  }
  if (off12 >= 0x800u && off12 <= 0xBFCu) {
    clut_[(off12 - 0x800u) >> 2] = value & 0x01FFFFFFu;
    return;
  }
  if (off12 < 0x200u || off12 >= 0x800u) return;
  lreg_[(off12 - 0x200u) >> 2] = value;

  if (off12 >= 0x3E0u && off12 <= 0x3F4u) {
    bpl_pt_[(off12 - 0x3E0u) >> 2] = value;
  }
  if (off12 >= 0x5D8u && off12 <= 0x5FCu) {
    bpl_pt_[6 + ((off12 - 0x5D8u) >> 2)] = value;
  }
  // Mary's 16-bit voices: 4-7 from $4A0, 0-3 from $700. The Paula channels are separate.
  const bool upper_voices = off12 >= 0x4A0u && off12 <= 0x4FCu;
  if (upper_voices || (off12 >= 0x700u && off12 <= 0x75Cu)) {
    const uint32_t bank = upper_voices ? 0x4A0u : 0x700u;
    const int ch = (upper_voices ? 4 : 0) + static_cast<int>((off12 - bank) / 0x18u);
    const uint32_t sub = (off12 - bank) % 0x18u;
    mary_catch_up();
    {
      if (sub == 0x00) aud_lc_[ch] = value;
      else if (sub == 0x04) aud_len_[ch] = static_cast<uint16_t>(value);
      else if (sub == 0x08) aud_per_[ch] = static_cast<uint16_t>(value ? value : 1);
      else if (sub == 0x0C) aud_vol_[ch] = static_cast<uint16_t>(value);
      else if (sub == 0x14) {
        if ((value & 1u) && !(aud_ctl_[ch] & 1u)) {
          start_channel(ch);
          aud_cnt_[ch] = 0;
        }
        aud_ctl_[ch] = static_cast<uint16_t>(value);
      }
    }
  }
  if (off12 == 0x48Cu) {
    // AAA ScreenMode patch handshake register ('AAA1' = enabled)
    screenmodes_registered_ = (value == 0x41414131u);
  }
  if (off12 == 0x490u) {
    // Mary enhanced audio patch handshake register ('MARY' = enabled, 0 = disabled)
    set_mary_audio(value == 0x4D415259u || (value & 1u) != 0);
  }
  if (off12 == 0x504u || off12 == 0x3C4u || off12 == 0x3C8u) decode_mode();
}

void AaaChipset::decode_mode() {
  const uint32_t bplcon = lreg_[(0x504u - 0x200u) >> 2];
  mode_ = static_cast<int>((bplcon >> 8) & 7u);
  planes_ = static_cast<int>(bplcon & 0x1Fu);
  if (planes_ > 16) planes_ = 16;
  display_active_ = mode_ != 0 || planes_ > 8;
  m_.chipset().hidden = display_active_;
  const uint32_t diwstrt = lreg_[(0x3C4u - 0x200u) >> 2];
  const uint32_t diwstop = lreg_[(0x3C8u - 0x200u) >> 2];
  int w = static_cast<int>((diwstop & 0xFFF) - (diwstrt & 0xFFF));
  int h = static_cast<int>(((diwstop >> 16) & 0x7FF) - ((diwstrt >> 16) & 0x7FF));
  if (w >= 320 && w <= 1280) fb_w_ = w;
  if (h >= 200 && h <= 1024) fb_h_ = h;
}

uint32_t AaaChipset::clut_rgb(int idx) const {
  const uint32_t c = clut_[idx & 255];
  return c & 0x00FFFFFFu;
}

uint8_t AaaChipset::chip_read8(uint32_t addr) const {
  return m_.chip_dma_read8(addr);
}

uint16_t AaaChipset::chip_read16(uint32_t addr) const {
  return static_cast<uint16_t>((chip_read8(addr) << 8) | chip_read8(addr + 1));
}

uint32_t AaaChipset::chip_read32(uint32_t addr) const {
  return (static_cast<uint32_t>(chip_read16(addr)) << 16) | chip_read16(addr + 2);
}

const uint8_t* AaaChipset::dma_row(uint32_t addr, size_t bytes, std::vector<uint8_t>& tmp) const {
  if (const uint8_t* p = m_.chip_dma_span(addr, bytes)) return p;
  tmp.resize(bytes);
  for (size_t i = 0; i < bytes; ++i) tmp[i] = chip_read8(addr + static_cast<uint32_t>(i));
  return tmp.data();
}

// Decode pixels x0..x1-1 of one bitmap row. `stride` is the distance between rows
// in bytes (for PACKLUT, between rows of 4x4 cells).
void AaaChipset::decode_row(int row, uint32_t stride, int x0, int x1, const uint32_t* pal, uint32_t* dst) {
  static const auto kSpread = [] {
    std::array<uint64_t, 256> t{};
    for (int b = 0; b < 256; ++b) {
      for (int i = 0; i < 8; ++i) {
        if (b & (0x80 >> i)) t[static_cast<size_t>(b)] |= uint64_t{1} << (i * 8);
      }
    }
    return t;
  }();
  const uint32_t at = static_cast<uint32_t>(row) * stride;
  const size_t n = static_cast<size_t>(x1);
  if (mode_ == 3) {  // 16-bit chunky
    const uint8_t* p = dma_row(bpl_pt_[0] + at, n * 2, row_tmp_[0]);
    static const auto kLevel = [] {
      std::array<uint32_t, 32> t{};
      for (uint32_t i = 0; i < 32; ++i) t[i] = i * 255u / 31u;
      return t;
    }();
    for (int x = x0; x < x1; ++x) {
      const uint32_t v = static_cast<uint32_t>((p[x * 2] << 8) | p[x * 2 + 1]);
      dst[x] = (kLevel[(v >> 10) & 31u] << 16) | (kLevel[(v >> 5) & 31u] << 8) | kLevel[v & 31u];
    }
    return;
  }
  if (mode_ == 4) {  // 24-bit hybrid: R plane, G plane, B plane
    const uint8_t* r = dma_row(bpl_pt_[0] + at, n, row_tmp_[0]);
    const uint8_t* g = dma_row(bpl_pt_[1] + at, n, row_tmp_[1]);
    const uint8_t* b = dma_row(bpl_pt_[2] + at, n, row_tmp_[2]);
    for (int x = x0; x < x1; ++x) {
      dst[x] = (static_cast<uint32_t>(r[x]) << 16) | (static_cast<uint32_t>(g[x]) << 8) | b[x];
    }
    return;
  }
  if (mode_ == 2) {  // 8-bit half-chunky
    const uint8_t* p = dma_row(bpl_pt_[0] + at, n, row_tmp_[0]);
    for (int x = x0; x < x1; ++x) dst[x] = pal[p[x]];
    return;
  }
  if (mode_ == 5) {  // PACKLUT: two colours and a 16-bit mask for each 4x4 cell
    const uint8_t* p = dma_row(bpl_pt_[0] + static_cast<uint32_t>(row / 4) * stride, (n + 3) / 4 * 6, row_tmp_[0]);
    for (int x = x0; x < x1; ++x) {
      const uint8_t* cell = p + x / 4 * 6;
      const int bit = ((row & 3) * 4) + (x & 3);
      dst[x] = pal[((cell[2 + (bit >> 3)] >> (bit & 7)) & 1) ? cell[1] : cell[0]];
    }
    return;
  }
  const bool ham = mode_ == 1 || (mode_ != 7 && planes_ >= 10);
  const int planes = ham ? 10 : mode_ == 7 ? std::min(planes_, 8) : planes_ > 0 ? std::min(planes_, 8) : 8;
  const uint8_t* pl[10];
  for (int p = 0; p < planes; ++p) {
    pl[p] = dma_row(bpl_pt_[p] + at, (n + 7) / 8, row_tmp_[static_cast<size_t>(p)]);
  }
  uint32_t hold = 0;
  // HAM10 holds colours from the start of the row, wherever the display begins.
  for (int x = ham ? 0 : x0 & ~7; x < x1; x += 8) {
    uint64_t px = 0;
    for (int p = 0; p < std::min(planes, 8); ++p) px |= kSpread[pl[p][x >> 3]] << p;
    const int last = std::min(8, x1 - x);
    if (!ham) {
      for (int i = std::max(0, x0 - x); i < last; ++i) dst[x + i] = pal[(px >> (i * 8)) & 0xFF];
      continue;
    }
    const uint64_t ctl = kSpread[pl[8][x >> 3]] | (kSpread[pl[9][x >> 3]] << 1);
    for (int i = 0; i < last; ++i) {
      const uint32_t v = static_cast<uint32_t>(px >> (i * 8)) & 0xFFu;
      switch ((ctl >> (i * 8)) & 3u) {
        case 0: hold = pal[v]; break;
        case 1: hold = (hold & 0xFFFF00u) | v; break;
        case 2: hold = (hold & 0x00FFFFu) | (v << 16); break;
        default: hold = (hold & 0xFF00FFu) | (v << 8); break;
      }
      if (x + i >= x0) dst[x + i] = hold;
    }
  }
}

// BPLCON ($504) bits above the mode select what moves the picture:
//   12 use BPLSTRIDE, BPLSCROLL and BPLSIZE (mode 7, the native screens, always does)
//   13 wrap around horizontally at the bitmap width
//   14 show the eight Monica sprites
//   15 BPLLINE ($3DC) points to one longword x:row for each display line
void AaaChipset::render_frame() {
  const auto reg = [this](uint32_t off) { return lreg_[(off - 0x200u) >> 2]; };
  const uint32_t con = reg(0x504);
  const bool scrolled = mode_ == 7 || (con & 0x1000u) != 0;
  const bool wrap = scrolled && (con & 0x2000u) != 0;
  const bool lines = scrolled && (con & 0x8000u) != 0;
  const uint32_t size = scrolled ? reg(0x3D8) : 0;
  const int bm_w = size ? std::clamp(static_cast<int>(size >> 16), 1, 16384) : fb_w_;
  const int bm_h = size ? static_cast<int>(size & 0xFFFFu) : fb_h_;
  uint32_t stride = scrolled ? reg(0x3CC) : 0;
  if (stride == 0) {
    const uint32_t w = static_cast<uint32_t>(bm_w);
    stride = mode_ == 3 ? w * 2 : mode_ == 4 || mode_ == 2 ? w : mode_ == 5 ? w / 4 * 6 : (w + 15) / 16 * 2;
  }
  uint32_t pal[256];
  for (int i = 0; i < 256; ++i) {
    pal[i] = mode_ == 7 && !(con & 0x0800u) ? m_.chipset().palette_rgb(i) & 0x00FFFFFFu : clut_rgb(i);
  }
  const uint32_t scroll = scrolled ? reg(0x3D4) : 0;
  const uint32_t back = scrolled ? pal[0] : 0;
  linda_.resize(static_cast<size_t>(bm_w));
  for (int y = 0; y < fb_h_; ++y) {
    uint32_t* out = fb_.data() + static_cast<size_t>(y) * static_cast<size_t>(fb_w_);
    const uint32_t pos = lines ? chip_read32(reg(0x3DC) + static_cast<uint32_t>(y * 4)) : scroll;
    int sx = static_cast<int16_t>(pos >> 16);
    const int row = static_cast<int16_t>(pos & 0xFFFFu) + (lines ? 0 : y);
    if (row < 0 || row >= bm_h) {
      std::fill_n(out, fb_w_, back);
      continue;
    }
    if (wrap) {
      sx %= bm_w;
      if (sx < 0) sx += bm_w;
      decode_row(row, stride, 0, bm_w, pal, linda_.data());
      for (int x = 0; x < fb_w_;) {
        const int run = std::min(fb_w_ - x, bm_w - sx);
        std::copy_n(linda_.data() + sx, run, out + x);
        x += run;
        sx = 0;
      }
      continue;
    }
    const int x0 = std::clamp(-sx, 0, fb_w_);
    const int x1 = std::clamp(bm_w - sx, x0, fb_w_);
    std::fill(out, out + x0, back);
    std::fill(out + x1, out + fb_w_, back);
    if (x1 > x0) {
      decode_row(row, stride, x0 + sx, x1 + sx, pal, linda_.data());
      std::copy(linda_.data() + x0 + sx, linda_.data() + x1 + sx, out + x0);
    }
  }
  if (con & 0x4000u) draw_sprites();
}

// Monica sprites: 8-bit chunky images of any size, sprite 0 in front. Registers from
// $600, 16 bytes each: pointer, position (signed x:y), size (w:h), bytes per row.
// SPRCPT ($680) points to their own 256 colours. Colour 0 is transparent, and a colour
// with bit 24 set halves the brightness of what is behind it.
void AaaChipset::draw_sprites() {
  const auto reg = [this](uint32_t off) { return lreg_[(off - 0x200u) >> 2]; };
  uint32_t pal[256];
  for (int i = 0; i < 256; ++i) pal[i] = chip_read32(reg(0x680) + static_cast<uint32_t>(i * 4));
  for (int n = 7; n >= 0; --n) {
    const uint32_t base = 0x600u + static_cast<uint32_t>(n) * 16u;
    const int w = static_cast<int>(reg(base + 8) >> 16);
    const int h = static_cast<int>(reg(base + 8) & 0xFFFFu);
    const int px = static_cast<int16_t>(reg(base + 4) >> 16);
    const int py = static_cast<int16_t>(reg(base + 4) & 0xFFFFu);
    const uint32_t stride = reg(base + 12) ? reg(base + 12) : static_cast<uint32_t>(w);
    const int x0 = std::max(0, -px);
    const int x1 = std::min(w, fb_w_ - px);
    if (x1 <= x0) continue;
    for (int y = std::max(0, -py); y < h && y + py < fb_h_; ++y) {
      const uint8_t* src = dma_row(reg(base) + static_cast<uint32_t>(y) * stride + static_cast<uint32_t>(x0),
                                   static_cast<size_t>(x1 - x0), row_tmp_[0]);
      uint32_t* out = fb_.data() + static_cast<size_t>(y + py) * static_cast<size_t>(fb_w_) + (x0 + px);
      for (int x = 0; x < x1 - x0; ++x) {
        if (src[x] == 0) continue;
        const uint32_t c = pal[src[x]];
        out[x] = (c & 0x01000000u) ? (out[x] >> 1) & 0x007F7F7Fu : c & 0x00FFFFFFu;
      }
    }
  }
}

// The classic sprite can only reach the classic display window, so the screen
// module passes the mouse position and the image is taken from sprite 0.
void AaaChipset::draw_pointer() {
  const uint32_t pos = lreg_[(0x3D0u - 0x200u) >> 2];
  const auto img = m_.chipset().pointer_image();
  if (img.w == 0) return;
  const int mx = static_cast<int16_t>(pos >> 16);
  const int my = static_cast<int16_t>(pos & 0xFFFFu);
  const int sx = std::max(1, img.shres_per_px / img.screen_shres_per_px);
  const int sy = img.lines_per_row;
  // A pointer image can start above and left of its hot spot. Learn that offset
  // while the mouse rests where the classic display can also reach. A screen that
  // is dragged down moves the classic display window, so wait until it is back.
  const bool dragged = (lreg_[(0x3D4u - 0x200u) >> 2] & 0x8000u) != 0;
  ptr_still_frames_ = pos == ptr_last_pos_ ? ptr_still_frames_ + 1 : 0;
  ptr_last_pos_ = pos;
  if (ptr_still_frames_ >= 3 && !dragged) {
    const int hx = img.x - mx;
    const int hy = img.y - my / sy * sy;
    if (hx >= -64 && hx <= 16 && hy >= -64 && hy <= 16) {
      ptr_hot_x_ = hx;
      ptr_hot_y_ = hy;
    }
  }
  for (int row = 0; row < img.h; ++row) {
    const uint32_t at = img.data + static_cast<uint32_t>(row * img.words * 4);
    for (int col = 0; col < img.w; ++col) {
      const uint32_t w = at + static_cast<uint32_t>(col / 16 * 2);
      const int bit = 15 - (col & 15);
      const int c = ((chip_read16(w) >> bit) & 1) |
                    (((chip_read16(w + static_cast<uint32_t>(img.words * 2)) >> bit) & 1) << 1);
      if (c == 0) continue;
      for (int yy = 0; yy < sy; ++yy) {
        for (int xx = 0; xx < sx; ++xx) {
          const int px = mx + ptr_hot_x_ + col * sx + xx;
          const int py = my + ptr_hot_y_ + row * sy + yy;
          if (px < 0 || py < 0 || px >= fb_w_ || py >= fb_h_) continue;
          fb_[static_cast<size_t>(py) * static_cast<size_t>(fb_w_) + static_cast<size_t>(px)] = img.colour[c];
        }
      }
    }
  }
}

// Counts the colour clocks that passed without an event, and looks again at the next one.
void AaaChipset::mary_catch_up() {
  for (int ch = 0; ch < 8; ++ch) {
    if (aud_ctl_[ch] & 1u) aud_cnt_[ch] -= mary_wait_;
  }
  mary_div_ += mary_wait_;
  mary_wait_ = 0;
  mary_next_ = 1;
}

// The colour clock in which a voice takes its next sample, or the output does.
void AaaChipset::mary_event() {
  --mary_wait_;
  mary_catch_up();
  mary_clock();
  mary_next_ = 80 - mary_div_;
  for (int ch = 0; ch < 8; ++ch) {
    if (aud_ctl_[ch] & 1u) mary_next_ = std::min(mary_next_, std::max(aud_cnt_[ch], 1));
  }
}

void AaaChipset::mary_clock() {
  for (int ch = 0; ch < 8; ++ch) {
    if ((aud_ctl_[ch] & 1u) == 0) continue;
    if (--aud_cnt_[ch] > 0) continue;
    aud_cnt_[ch] = aud_per_[ch] ? aud_per_[ch] : 64;
    const bool wide = (aud_ctl_[ch] & 2u) != 0;
    // Like Paula, a channel takes its location and length again when it has played to the end.
    if (aud_len_[ch] && (aud_pt_[ch] - aud_start_[ch]) / (wide ? 2u : 1u) >= aud_end_[ch]) start_channel(ch);
    if (wide) {
      aud_sample_[ch] = static_cast<int16_t>(chip_read16(aud_pt_[ch]));
      aud_pt_[ch] += 2;
    } else {
      aud_sample_[ch] = static_cast<int16_t>(static_cast<int8_t>(chip_read8(aud_pt_[ch])) << 8);
      aud_pt_[ch] += 1;
    }
  }
  if (++mary_div_ < 80) return;  // the sample rate of the machine's audio output
  mary_div_ = 0;
  int left = 0;
  int right = 0;
  for (int ch = 0; ch < 8; ++ch) {
    if ((aud_ctl_[ch] & 1u) == 0) continue;
    const int vol = aud_vol_[ch] ? aud_vol_[ch] : 64;
    const int s = (static_cast<int>(aud_sample_[ch]) * vol) / 64;
    const bool centre = (aud_ctl_[ch] & 0x0Cu) == 0;
    if (centre || (aud_ctl_[ch] & 4u)) left += s;
    if (centre || (aud_ctl_[ch] & 8u)) right += s;
  }
  mary_pcm_.push_back(std::clamp(left, -32768, 32767));
  mary_pcm_.push_back(std::clamp(right, -32768, 32767));
}

void AaaChipset::start_channel(int ch) {
  aud_pt_[ch] = aud_start_[ch] = aud_lc_[ch];
  aud_end_[ch] = aud_len_[ch];
}

void AaaChipset::end_of_frame() {
  if (!display_active_) return;
  render_frame();
  if (mode_ == 7) draw_pointer();
}

// Adds what Mary played since the last call to left/right pairs.
void AaaChipset::mix_audio(std::vector<int16_t>& pcm) {
  const size_t n = std::min(pcm.size() & ~size_t{1}, mary_pcm_.size());
  for (size_t i = 0; i < n; ++i) {
    pcm[i] = static_cast<int16_t>(std::clamp(static_cast<int>(pcm[i]) + mary_pcm_[i], -32768, 32767));
  }
  mary_pcm_.clear();
}

}  // namespace a500
