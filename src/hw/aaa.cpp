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
  linda_[0].assign(1280, 0);
  linda_[1].assign(1280, 0);
  reset();
}

void AaaChipset::reset() {
  std::memset(lreg_, 0, sizeof(lreg_));
  std::memset(aud_ctl_, 0, sizeof(aud_ctl_));
  std::memset(aud_lc_, 0, sizeof(aud_lc_));
  std::memset(aud_pt_, 0, sizeof(aud_pt_));
  std::memset(aud_len_, 0, sizeof(aud_len_));
  std::memset(aud_per_, 0, sizeof(aud_per_));
  std::memset(aud_vol_, 0, sizeof(aud_vol_));
  std::memset(aud_cnt_, 0, sizeof(aud_cnt_));
  std::memset(aud_sample_, 0, sizeof(aud_sample_));
  std::memset(bpl_pt_, 0, sizeof(bpl_pt_));
  std::memset(spr_pt_, 0, sizeof(spr_pt_));
  for (int i = 0; i < 256; ++i) {
    const uint32_t g = static_cast<uint32_t>(i);
    clut_[i] = (g << 16) | (g << 8) | g;
  }
  display_active_ = false;
  mode_ = 0;
  planes_ = 0;
  fb_w_ = 640;
  fb_h_ = 480;
  hpos_ = vpos_ = 0;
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
  if (off12 == 0x488u) return 0x00000AAAu;  // MONITORID: AAA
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
  if (off12 >= 0x4A0u && off12 <= 0x4FCu) {
    const int ch = 4 + static_cast<int>((off12 - 0x4A0u) / 0x18u);
    const uint32_t sub = (off12 - 0x4A0u) % 0x18u;
    if (ch >= 4 && ch < 8) {
      if (sub == 0x00) { aud_lc_[ch] = value; aud_pt_[ch] = value; }
      else if (sub == 0x04) aud_len_[ch] = static_cast<uint16_t>(value);
      else if (sub == 0x08) aud_per_[ch] = static_cast<uint16_t>(value ? value : 1);
      else if (sub == 0x0C) aud_vol_[ch] = static_cast<uint16_t>(value);
      else if (sub == 0x14) aud_ctl_[ch] = static_cast<uint16_t>(value);
    }
  }
  if (off12 == 0x48Cu) {
    // AAA ScreenMode patch handshake register ('AAA1' = enabled)
    screenmodes_registered_ = (value == 0x41414131u);
  }
  if (off12 == 0x490u) {
    // Mary enhanced audio patch handshake register ('MARY' = enabled, 0 = disabled)
    mary_audio_ = (value == 0x4D415259u || (value & 1u) != 0);
  }
  if (off12 == 0x504u || off12 == 0x3C4u || off12 == 0x3C8u) decode_mode();
}

void AaaChipset::decode_mode() {
  const uint32_t bplcon = lreg_[(0x504u - 0x200u) >> 2];
  mode_ = static_cast<int>((bplcon >> 8) & 7u);
  planes_ = static_cast<int>(bplcon & 0x1Fu);
  if (planes_ > 16) planes_ = 16;
  display_active_ = mode_ != 0 || planes_ > 8;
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

void AaaChipset::fetch_linda_line(int y, std::vector<uint32_t>& dst) {
  dst.assign(static_cast<size_t>(fb_w_), 0);
  if (fb_w_ <= 0) return;
  if (mode_ == 3) {  // 16-bit chunky
    uint32_t pt = bpl_pt_[0] + static_cast<uint32_t>(y * fb_w_ * 2);
    for (int x = 0; x < fb_w_; ++x) {
      const uint16_t p = chip_read16(pt + static_cast<uint32_t>(x * 2));
      const uint32_t r = ((p >> 10) & 31u) * 255u / 31u;
      const uint32_t g = ((p >> 5) & 31u) * 255u / 31u;
      const uint32_t b = (p & 31u) * 255u / 31u;
      dst[static_cast<size_t>(x)] = (r << 16) | (g << 8) | b;
    }
    return;
  }
  if (mode_ == 4) {  // 24-bit hybrid: R plane, G plane, B plane
    uint32_t pr = bpl_pt_[0] + static_cast<uint32_t>(y * fb_w_);
    uint32_t pg = bpl_pt_[1] + static_cast<uint32_t>(y * fb_w_);
    uint32_t pb = bpl_pt_[2] + static_cast<uint32_t>(y * fb_w_);
    for (int x = 0; x < fb_w_; ++x) {
      dst[static_cast<size_t>(x)] = (static_cast<uint32_t>(chip_read8(pr + x)) << 16) |
                                    (static_cast<uint32_t>(chip_read8(pg + x)) << 8) |
                                    chip_read8(pb + x);
    }
    return;
  }
  if (mode_ == 2) {  // 8-bit half-chunky
    uint32_t pt = bpl_pt_[0] + static_cast<uint32_t>(y * fb_w_);
    for (int x = 0; x < fb_w_; ++x) dst[static_cast<size_t>(x)] = clut_rgb(chip_read8(pt + x));
    return;
  }
  if (mode_ == 5) {  // PACKLUT 4x4
    uint32_t pt = bpl_pt_[0] + static_cast<uint32_t>((y / 4) * ((fb_w_ / 4) * 6));
    for (int x = 0; x < fb_w_; ++x) {
      const int cell = x / 4;
      const uint32_t base = pt + static_cast<uint32_t>(cell * 6);
      const uint8_t c0 = chip_read8(base);
      const uint8_t c1 = chip_read8(base + 1);
      const int bit = ((y & 3) * 4) + (x & 3);
      const uint8_t bits = chip_read8(base + 2 + (bit >> 3));
      const int idx = (bits >> (bit & 7)) & 1 ? c1 : c0;
      dst[static_cast<size_t>(x)] = clut_rgb(idx);
    }
    return;
  }
  if (mode_ == 1 || planes_ >= 10) {  // HAM10
    uint32_t hold = 0;
    for (int x = 0; x < fb_w_; ++x) {
      int pix = 0;
      for (int p = 0; p < 10; ++p) {
        const uint32_t pt = bpl_pt_[p] + static_cast<uint32_t>(y * ((fb_w_ + 15) / 16) * 2);
        const uint16_t w = chip_read16(pt + static_cast<uint32_t>((x / 16) * 2));
        if (w & (0x8000u >> (x & 15))) pix |= 1 << p;
      }
      const int ctl = (pix >> 8) & 3;
      const int val = pix & 255;
      if (ctl == 0) hold = clut_rgb(val);
      else if (ctl == 1) hold = (hold & 0x00FF00u) | (hold & 0xFF0000u) | static_cast<uint32_t>(val);
      else if (ctl == 2) hold = (hold & 0x00FFFFu) | (static_cast<uint32_t>(val) << 16);
      else hold = (hold & 0xFF00FFu) | (static_cast<uint32_t>(val) << 8);
      dst[static_cast<size_t>(x)] = hold;
    }
    return;
  }
  // Planar up to 16 planes through CLUT
  const int planes = planes_ > 0 ? planes_ : 8;
  for (int x = 0; x < fb_w_; ++x) {
    int pix = 0;
    for (int p = 0; p < planes; ++p) {
      const uint32_t pt = bpl_pt_[p] + static_cast<uint32_t>(y * ((fb_w_ + 15) / 16) * 2);
      const uint16_t w = chip_read16(pt + static_cast<uint32_t>((x / 16) * 2));
      if (w & (0x8000u >> (x & 15))) pix |= 1 << p;
    }
    dst[static_cast<size_t>(x)] = clut_rgb(pix);
  }
}

void AaaChipset::render_line(int y) {
  if (y < 0 || y >= fb_h_) return;
  linda_front_ ^= 1;
  fetch_linda_line(y, linda_[linda_front_]);
  const auto& src = linda_[linda_front_];
  // Rows are packed at fb_w_, which is how every framebuffer() user reads them.
  std::copy_n(src.begin(), fb_w_, fb_.begin() + static_cast<ptrdiff_t>(y) * fb_w_);
}

// Mode 7: an ordinary Amiga BitMap of 1-8 planes, coloured by the classic
// colour registers the copper list keeps loading. BPLSTRIDE ($3CC) is the distance
// between rows, so interleaved bitmaps work too. BPLSCROLL ($3D4, x:y) is the bitmap
// pixel at the top left and BPLSIZE ($3D8, w:h) its size; outside it is colour 0.
void AaaChipset::render_planar_frame() {
  static const auto kSpread = [] {
    std::array<uint64_t, 256> t{};
    for (int b = 0; b < 256; ++b) {
      for (int i = 0; i < 8; ++i) {
        if (b & (0x80 >> i)) t[static_cast<size_t>(b)] |= uint64_t{1} << (i * 8);
      }
    }
    return t;
  }();
  uint32_t pal[256];
  for (int i = 0; i < 256; ++i) pal[i] = m_.chipset().palette_rgb(i) & 0x00FFFFFFu;
  const auto reg = [this](uint32_t off) { return lreg_[(off - 0x200u) >> 2]; };
  const uint32_t scroll = reg(0x3D4);
  const int sx = static_cast<int16_t>(scroll >> 16);
  const int sy = static_cast<int16_t>(scroll & 0xFFFFu);
  const int bm_w = reg(0x3D8) ? static_cast<int>(reg(0x3D8) >> 16) : fb_w_;
  const int bm_h = reg(0x3D8) ? static_cast<int>(reg(0x3D8) & 0xFFFFu) : fb_h_;
  const uint32_t stride = reg(0x3CC) ? reg(0x3CC) : static_cast<uint32_t>((bm_w + 15) / 16 * 2);
  const int planes = std::min(planes_, 8);
  const int x0 = std::max(0, -sx);
  const int x1 = std::min(fb_w_, bm_w - sx);
  for (int y = 0; y < fb_h_; ++y) {
    uint32_t* out = fb_.data() + static_cast<size_t>(y) * static_cast<size_t>(fb_w_);
    const int row = y + sy;
    if (row < 0 || row >= bm_h || x1 <= x0) {
      std::fill_n(out, fb_w_, pal[0]);
      continue;
    }
    std::fill(out, out + x0, pal[0]);
    std::fill(out + x1, out + fb_w_, pal[0]);
    const uint32_t line = static_cast<uint32_t>(row) * stride;
    int x = x0;
    while (x < x1) {
      const int bit = (x + sx) & 7;
      const uint32_t at = line + static_cast<uint32_t>((x + sx) >> 3);
      uint64_t px = 0;
      for (int p = 0; p < planes; ++p) px |= kSpread[chip_read8(bpl_pt_[p] + at)] << p;
      for (int i = bit; i < 8 && x < x1; ++i, ++x) out[x] = pal[(px >> (i * 8)) & 0xFF];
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

void AaaChipset::color_clock() {
  if (!display_active_) return;
  if (++hpos_ >= 227) {
    hpos_ = 0;
    if (mode_ != 7 && vpos_ < fb_h_) render_line(vpos_);
    if (++vpos_ >= 312) vpos_ = 0;
  }
  if (!mary_audio_) return;
  for (int ch = 4; ch < 8; ++ch) {
    if ((aud_ctl_[ch] & 1u) == 0) continue;
    if (--aud_cnt_[ch] > 0) continue;
    aud_cnt_[ch] = aud_per_[ch] ? aud_per_[ch] : 64;
    const bool wide = (aud_ctl_[ch] & 2u) != 0;
    if (wide) {
      aud_sample_[ch] = static_cast<int16_t>(chip_read16(aud_pt_[ch]));
      aud_pt_[ch] += 2;
    } else {
      aud_sample_[ch] = static_cast<int16_t>(static_cast<int8_t>(chip_read8(aud_pt_[ch])) << 8);
      aud_pt_[ch] += 1;
    }
    if (aud_len_[ch] && ((aud_pt_[ch] - aud_lc_[ch]) / (wide ? 2u : 1u) >= aud_len_[ch])) {
      aud_pt_[ch] = aud_lc_[ch];
    }
  }
}

void AaaChipset::end_of_frame() {
  if (!display_active_) return;
  if (mode_ == 7) {
    render_planar_frame();
    draw_pointer();
    return;
  }
  for (int y = 0; y < fb_h_; ++y) render_line(y);
}

void AaaChipset::mix_audio(std::vector<int16_t>& pcm) {
  if (!mary_audio_ || pcm.empty()) return;
  for (size_t i = 0; i + 1 < pcm.size(); i += 2) {
    int left = pcm[i];
    int right = pcm[i + 1];
    for (int ch = 4; ch < 8; ++ch) {
      if ((aud_ctl_[ch] & 1u) == 0) continue;
      const int vol = aud_vol_[ch] ? aud_vol_[ch] : 64;
      const int s = (static_cast<int>(aud_sample_[ch]) * vol) / 64;
      if (aud_ctl_[ch] & 4u) left += s;
      if (aud_ctl_[ch] & 8u) right += s;
      if ((aud_ctl_[ch] & 0x0Cu) == 0) {
        left += s;
        right += s;
      }
    }
    if (left > 32767) left = 32767;
    if (left < -32768) left = -32768;
    if (right > 32767) right = 32767;
    if (right < -32768) right = -32768;
    pcm[i] = static_cast<int16_t>(left);
    pcm[i + 1] = static_cast<int16_t>(right);
  }
}

}  // namespace a500
