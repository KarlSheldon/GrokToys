#include "a500/chipset.hpp"

#include "a500/machine.hpp"

#include <array>
#include <algorithm>
#include <cstring>

namespace a500 {

Chipset::Chipset(Machine& m) : m_(m), fb_(MAX_FB_W * MAX_FB_H, 0) {
  audio_frame_.reserve(1024);
  reset();
}

void Chipset::reset() {
  clxdat_read_ = false;
  chip_mask_ = m_.agnus_dma_mask() | 0x1FFFFEu;
  std::memset(r_, 0, sizeof(r_));
  std::memset(palette_rgb_, 0, sizeof(palette_rgb_));
  std::memset(palette_ehb_, 0, sizeof(palette_ehb_));
  std::memset(palette_shres_, 0, sizeof(palette_shres_));
  std::memset(bpl_pt_, 0, sizeof(bpl_pt_));
  std::memset(bpl_shift_, 0, sizeof(bpl_shift_));
  dmacon = intena = intreq = adkcon = 0;
  blitter_busy = false;
  blitter_zero = true;
  blitter_ccks_left_ = 0;
  blit_has_free_slot_ = false;
  cop_pc_ = 0;
  cop_wait_ = true;
  cop_halted_ = false;
  cop_wait_pos_ = 0;
  cop_wait_mask_ = 0x8000;
  cop_skip_ = false;
  cop_fetch_phase_ = 0;
  hpos = vpos = 0;
  line_vpos_ = -1;
  frame = 0;
  long_frame = true;
  field_long_ = true;
  dsk_dma_ = false;
  dsk_sync_writes_ = 0;
  dsk_delay_ = 0;
  active_spr_mask_ = 0;
  bpl_bits_pf1_ = 0;
  bpl_bits_pf2_ = 0;
  bpl_words_fetched_ = 0;
  bpl_need_mod_mask_ = 0;
  ham_hold_ = 0;
  ham24_hold_ = 0;
  seen_shres_ = false;
  seen_lace_ = false;
  frame_latched_ = false;
  frame_px_per_cck_ = 4;
  frame_laced_ = false;
  for (auto& s : spr_) s = {};
  for (auto& a : aud_) a = {};
  filter_y_ = 0;
  audio_div_ = 0;
  audio_frame_.clear();
  audio_frame_.reserve(1024);
  // Power-on defaults for ECS/AGA programmable registers and DIWHIGH.
  w16(0x1DC, ntsc ? 0x0000 : 0x0020);  // BEAMCON0 = PAL (0x0020) or NTSC (0x0000)
  w16(0x106, 0x0C00);  // BPLCON3 default (PF2OF = 3 -> offset 8)
  w16(0x10C, 0x0011);  // BPLCON4 default (BPLAM = 0, ESPRM = 1, OSPRM = 1)
  w16(0x1FC, 0x0000);  // FMODE default (16-bit bitplane & sprite fetch)
  w16(0x1E4, 0x2100);  // DIWHIGH default
  update_display_cache();
  latch_frame_geometry(true);
}

bool Chipset::is_pal() const {
  if (!ecs && !aga) return !ntsc;
  return (r16(0x1DC) & 0x0020) != 0;
}

void Chipset::set_ntsc(bool on) {
  ntsc = on;
  uint16_t bc0 = r16(0x1DC);
  if (ntsc) bc0 = static_cast<uint16_t>(bc0 & ~0x0020u);
  else bc0 = static_cast<uint16_t>(bc0 | 0x0020u);
  w16(0x1DC, bc0);
  update_display_cache();
  latch_frame_geometry(true);
}

void Chipset::setclr(uint16_t& reg, uint16_t value, uint16_t writable) {
  uint16_t bits = value & writable;
  if (value & 0x8000) reg = static_cast<uint16_t>(reg | bits);
  else reg = static_cast<uint16_t>(reg & ~bits);
}

int Chipset::interrupt_level() const {
  uint16_t ena = intena;
  if ((ena & 0x4000) == 0) return 0;
  uint16_t req = intreq;
  if (cia_a_irq || gvp_irq) req = static_cast<uint16_t>(req | 0x0008);
  if (cia_b_irq) req = static_cast<uint16_t>(req | 0x2000);
  uint16_t p = static_cast<uint16_t>(ena & req & 0x3FFF);
  if (p == 0) return 0;
  if (p & 0x2000) return 6;
  if (p & 0x1800) return 5;
  if (p & 0x0780) return 4;
  if (p & 0x0070) return 3;
  if (p & 0x0008) return 2;
  return 1;
}

void Chipset::latch_interrupts() {
  if (cia_a_irq || gvp_irq) intreq = static_cast<uint16_t>(intreq | 0x0008);
  if (cia_b_irq) intreq = static_cast<uint16_t>(intreq | 0x2000);
}

uint32_t Chipset::color_to_rgb(uint16_t c) {
  uint32_t r = (c >> 8) & 0xFu;
  uint32_t g = (c >> 4) & 0xFu;
  uint32_t b = c & 0xFu;
  r |= (r << 4);
  g |= (g << 4);
  b |= (b << 4);
  return (r << 16) | (g << 8) | b;
}

uint32_t Chipset::shres_color_to_rgb(uint16_t c) {
  // ECS Super Denise (8373) SHRES extracts 2 bits per gun from [11:10, 7:6, 3:2] of COLORxx.
  uint32_t r = ((c >> 10) & 3u) * 0x55u;
  uint32_t g = ((c >> 6) & 3u) * 0x55u;
  uint32_t b = ((c >> 2) & 3u) * 0x55u;
  return (r << 16) | (g << 8) | b;
}

int Chipset::frame_lines() const {
  return long_frame ? vtotal_long_ : vtotal_short_;
}

int Chipset::remaining_frame_ccks() const {
  int rem = frame_lines() * htotal_ccks_ - (vpos * htotal_ccks_ + hpos);
  return rem < 1 ? 1 : rem;
}

void Chipset::upgrade_frame_to_shres() {
  if (frame_px_per_cck_ >= 8) return;
  int old_w = frame_h_ccks_ * 4;
  int new_w = frame_h_ccks_ * 8;
  for (int y = fb_h_ - 1; y >= 0; --y) {
    const uint32_t* src = fb_.data() + y * old_w;
    uint32_t* dst = fb_.data() + y * new_w;
    for (int x = old_w - 1; x >= 0; --x) {
      uint32_t p = src[x];
      dst[x * 2 + 1] = p;
      dst[x * 2] = p;
    }
  }
  frame_px_per_cck_ = 8;
  fb_w_ = new_w;
}

void Chipset::upgrade_frame_to_laced() {
  if (frame_laced_) return;
  int lines = frame_v_lines_;
  for (int y = lines - 1; y >= 0; --y) {
    const uint32_t* src = fb_.data() + y * fb_w_;
    uint32_t* dst0 = fb_.data() + (y * 2) * fb_w_;
    uint32_t* dst1 = dst0 + fb_w_;
    if (dst1 != src) std::copy(src, src + fb_w_, dst1);
    if (dst0 != src) std::copy(src, src + fb_w_, dst0);
  }
  frame_laced_ = true;
  fb_h_ = lines * 2;
}

void Chipset::latch_frame_geometry(bool clear_on_resize) {
  int h_start = 56;
  int h_ccks = 176;
  int v_start = 20;
  int v_lines = vtotal_short_ - 20;
  if (varbeam_) {
    int raw_hbstrt = r16(0x1C4) & 0x00FF;
    int raw_hbstop = r16(0x1C6) & 0x00FF;
    h_start = hbstop_cck_;
    if (raw_hbstrt > raw_hbstop && raw_hbstrt <= htotal_ccks_) {
      h_ccks = std::clamp(raw_hbstrt - hbstop_cck_, 16, MAX_FB_W / 8);
    } else {
      h_ccks = std::clamp((htotal_ccks_ - hbstop_cck_) + hbstrt_cck_, 16, MAX_FB_W / 8);
    }
    int vend = (vbstrt_ > vbstop_ && vbstrt_ <= vtotal_short_) ? vbstrt_ : vtotal_short_;
    v_start = vbstop_;
    v_lines = std::clamp(vend - vbstop_, 16, MAX_FB_H / 2);
  } else {
    h_ccks = std::clamp(176, 16, MAX_FB_W / 8);
    v_lines = std::clamp(vtotal_short_ - 20, 16, MAX_FB_H / 2);
  }

  frame_px_per_cck_ = (shres_ || seen_shres_) ? 8 : 4;
  const bool laced = lace_ || seen_lace_;
  // The blanking of the two fields of a laced programmable mode can differ by one
  // line. That is not a new size, and must not clear the other field.
  if (laced && frame_laced_ && v_start == frame_v_start_ && v_lines + 1 == frame_v_lines_) ++v_lines;
  frame_laced_ = laced;
  int new_w = h_ccks * frame_px_per_cck_;
  int new_h = v_lines * (frame_laced_ ? 2 : 1);

  if (clear_on_resize && (new_w != fb_w_ || new_h != fb_h_)) {
    std::fill_n(fb_.data(), static_cast<size_t>(new_w) * new_h, 0u);
  }
  frame_h_start_ = h_start;
  frame_h_ccks_ = h_ccks;
  frame_v_start_ = v_start;
  frame_v_lines_ = v_lines;
  fb_w_ = new_w;
  fb_h_ = new_h;
  seen_shres_ = shres_;
  seen_lace_ = lace_;
}

void Chipset::update_display_cache() {
  uint16_t bplcon0 = r16(0x100);
  int bpu_raw = (bplcon0 >> 12) & 7;
  if (aga) {
    bpu_ = std::min(8, ((bplcon0 & 0x0010) ? 8 : 0) | bpu_raw);
  } else {
    bpu_ = (bpu_raw == 7) ? 6 : bpu_raw;
  }
  shres_ = (ecs || aga) && (bplcon0 & 0x0040) != 0;
  hires_ = !shres_ && (bplcon0 & 0x8000) != 0;
  lace_ = (bplcon0 & 0x0004) != 0;
  ham_ = (bplcon0 & 0x0800) != 0;
  dual_ = (bplcon0 & 0x0400) != 0;
  if (aga) {
    dma_bpu_ = bpu_;
  } else {
    int max_dma = shres_ ? 2 : (hires_ ? 4 : 6);
    dma_bpu_ = std::min((bpu_raw == 7) ? 4 : bpu_raw, max_dma);
  }

  uint16_t bplcon2 = r16(0x104);
  uint16_t bplcon3 = (ecs || aga) ? r16(0x106) : 0;
  uint16_t bplcon4 = aga ? r16(0x10C) : 0x0011;
  uint16_t fmode = aga ? r16(0x1FC) : 0;
  bool killehb = no_ehb || ((ecs || aga) && (bplcon2 & 0x0200) != 0);
  ehb_ = (bpu_ == 6 && !ham_ && !dual_ && !killehb);
  pf2pri_ = (bplcon2 & 0x0040) != 0;
  pf1p_ = bplcon2 & 7;
  pf2p_ = (bplcon2 >> 3) & 7;
  brdrblnk_ = (ecs || aga) && (bplcon3 & 0x0020) != 0;

  pal_bank_ = aga ? ((bplcon3 >> 13) & 7) : 0;
  pal_loct_ = aga && ((bplcon3 & 0x0200) != 0);
  static constexpr int kPf2Offsets[8] = {0, 2, 4, 8, 16, 32, 64, 128};
  pf2_offset_ = aga ? kPf2Offsets[(bplcon3 >> 10) & 7] : 8;
  bplam_ = aga ? static_cast<uint8_t>((bplcon4 >> 8) & 0xFF) : 0;
  esprm_ = aga ? ((bplcon4 >> 4) & 0x0F) : 1;
  osprm_ = aga ? (bplcon4 & 0x0F) : 1;
  int bm = fmode & 3;
  bpl_fetch_words_ = (bm == 3) ? 4 : (bm != 0 ? 2 : 1);
  int sm = (fmode >> 2) & 3;
  spr_fetch_words_ = (sm == 3) ? 4 : (sm != 0 ? 2 : 1);

  if (!ecs && !aga) {
    spr_shift_ = 2;  // OCS sprites always 140ns (4 SHRES px per bit)
  } else {
    int spres = (bplcon3 >> 6) & 3;
    if (spres == 0) spr_shift_ = shres_ ? 1 : 2;
    else if (spres == 1) spr_shift_ = 2;
    else if (spres == 2) spr_shift_ = 1;
    else spr_shift_ = 0;
  }

  uint16_t beamcon0 = (ecs || aga) ? r16(0x1DC) : (ntsc ? 0x0000 : 0x0020);
  varbeam_ = (ecs || aga) && (beamcon0 & 0x0080) != 0;
  if (varbeam_) {
    htotal_ccks_ = std::clamp((r16(0x1C0) & 0x00FF) + 1, 32, 256);
    vtotal_short_ = std::clamp((r16(0x1C8) & 0x07FF) + 1, 32, 640);
    vtotal_long_ = (lace_ || seen_lace_) ? std::min(640, vtotal_short_ + 1) : vtotal_short_;
    int raw_hbstrt = r16(0x1C4) & 0x00FF;
    int raw_hbstop = r16(0x1C6) & 0x00FF;
    if (raw_hbstrt > raw_hbstop && raw_hbstrt <= htotal_ccks_) {
      hbstop_cck_ = std::clamp(raw_hbstop, 4, htotal_ccks_ - 16);
      hbstrt_cck_ = std::min(4, hbstop_cck_ - 1);
    } else {
      hbstrt_cck_ = (raw_hbstrt > 0 && raw_hbstrt < htotal_ccks_ / 2)
                        ? raw_hbstrt
                        : std::max(4, htotal_ccks_ / 16);
      hbstop_cck_ = std::clamp(raw_hbstop, hbstrt_cck_ + 4, htotal_ccks_ - 16);
    }
    vbstrt_ = r16(0x1CC) & 0x07FF;
    vbstop_ = std::clamp(r16(0x1CE) & 0x07FF, 0, vtotal_short_ - 16);
  } else {
    bool pal = (!ecs && !aga) ? !ntsc : ((beamcon0 & 0x0020) != 0);
    htotal_ccks_ = 227;
    vtotal_short_ = pal ? 312 : 262;
    vtotal_long_ = pal ? 313 : 263;
    hbstrt_cck_ = 15;
    hbstop_cck_ = 47;
    vbstrt_ = 0;
    vbstop_ = 20;
  }

  uint16_t diwhigh = (ecs || aga) ? r16(0x1E4)
                                  : static_cast<uint16_t>(0x2000 | ((r16(0x090) & 0x8000) ? 0 : 0x0100));
  diw_vstart_ = ((r16(0x08E) >> 8) & 0xFF) | ((diwhigh & 0x0007) << 8);
  diw_vstop_ = ((r16(0x090) >> 8) & 0xFF) | (((diwhigh >> 8) & 0x0007) << 8);
  int raw_hstart_lo = (r16(0x08E) & 0xFF) | ((diwhigh & 0x0020) << 3);
  int raw_hstop_lo = (r16(0x090) & 0xFF) | ((diwhigh & 0x2000) >> 5);
  diw_hstart_ = raw_hstart_lo >> 1;
  diw_hstop_ = raw_hstop_lo >> 1;
  if (diw_hstop_ < diw_hstart_ && diw_hstop_ <= hbstop_cck_) {
    diw_hstop_ += htotal_ccks_;
  }
  if (aga) {
    diw_hstart_shres_ = ((raw_hstart_lo << 2) | ((diwhigh >> 3) & 3)) - 4;
    diw_hstop_shres_ = ((raw_hstop_lo << 2) | ((diwhigh >> 11) & 3)) - 4;
    if (diw_hstop_shres_ < diw_hstart_shres_ && (diw_hstop_shres_ >> 3) <= hbstop_cck_) {
      diw_hstop_shres_ += htotal_ccks_ * 8;
    }
    diw_hstart_ = diw_hstart_shres_ >> 3;
    diw_hstop_ = (diw_hstop_shres_ + 7) >> 3;
  } else {
    diw_hstart_shres_ = diw_hstart_ * 8;
    diw_hstop_shres_ = diw_hstop_ * 8;
  }

  bool harddis = (ecs || aga) && (varbeam_ || (beamcon0 & 0x4000) != 0);
  int min_ddf = harddis ? 0x04 : 0x18;
  ddf_strt_ = std::max(min_ddf, r16(0x092) & ((ecs || aga) ? 0xFE : 0xFC));
  ddf_stop_ = r16(0x094) & ((ecs || aga) ? 0xFE : 0xFC);
  if (!harddis && ddf_stop_ > 0xD8) ddf_stop_ = 0xD8;
  int eff_ddf_stop = (varbeam_ && ddf_stop_ < ddf_strt_ && ddf_stop_ <= hbstop_cck_)
                         ? (ddf_stop_ + htotal_ccks_)
                         : ddf_stop_;
  ddf_period_ = shres_ ? 2 : (hires_ ? 4 : 8);
  int block_ccks = aga ? std::max(8, ddf_period_ * bpl_fetch_words_) : 8;
  if (eff_ddf_stop >= ddf_strt_) {
    int ddf_blocks = ((eff_ddf_stop - ddf_strt_ + (block_ccks - 1)) / block_ccks) + 1;
    ddf_max_words_ = ddf_blocks * (block_ccks / ddf_period_);
  } else {
    ddf_max_words_ = 0;
  }
  int first_fetch_delay = (aga && bpl_fetch_words_ > 1) ? 8 : ddf_period_;
  ddf_eff_start_ = ddf_strt_ + first_fetch_delay;
  ddf_fetch_stop_ = std::min(htotal_ccks_, ddf_strt_ + ddf_max_words_ * ddf_period_);
  ddf_eff_stop_ = std::min(htotal_ccks_ + hbstrt_cck_, ddf_eff_start_ + ddf_max_words_ * ddf_period_);

  uint16_t bplcon1 = r16(0x102);
  int pf1_shres = ((bplcon1 & 0x000F) << 2) |
                  (aga ? (((bplcon1 & 0x0300) >> 8) | ((bplcon1 & 0x0C00) >> 4)) : 0);
  int pf2_shres = ((bplcon1 & 0x00F0) >> 2) |
                  (aga ? (((bplcon1 & 0x3000) >> 12) | ((bplcon1 & 0xC000) >> 8)) : 0);
  pf1_delay_ = shres_ ? pf1_shres : (hires_ ? (pf1_shres >> 1) : (pf1_shres >> 2));
  pf2_delay_ = shres_ ? pf2_shres : (hires_ ? (pf2_shres >> 1) : (pf2_shres >> 2));

  if (shres_ && frame_latched_) {
    seen_shres_ = true;
    if (frame_px_per_cck_ < 8) upgrade_frame_to_shres();
  }
  if (lace_ && frame_latched_) {
    seen_lace_ = true;
    if (!frame_laced_) upgrade_frame_to_laced();
  }
}

void Chipset::poke_custom(uint16_t off, uint16_t value) {
  off &= 0x1FE;
  if (off == 0x096) {
    uint16_t old_dma = dmacon;
    setclr(dmacon, value, 0x07FF);
    w16(off, dmacon);
    for (int ch = 0; ch < 4; ++ch) {
      bool was_on = (old_dma & 0x0200u) != 0 && (old_dma & (1u << ch)) != 0;
      bool now_on = (dmacon & 0x0200u) != 0 && (dmacon & (1u << ch)) != 0;
      if (!was_on && now_on) {
        Audio& a = aud_[ch];
        a.dma_on = true;
        a.manual_active = false;
        a.ptr = a.lc & chip_mask_;
        a.words_left = a.llen ? a.llen : (a.len ? a.len : 65536u);
        a.period_cnt = 1;
        a.byte_phase = 0;
        intreq = static_cast<uint16_t>(intreq | (0x0080u << ch));
      } else if (was_on && !now_on) {
        aud_[ch].dma_on = false;
        aud_[ch].sample = 0;
      }
    }
    return;
  }
  if (off == 0x09A) {
    setclr(intena, value, 0x7FFF);
    w16(off, intena);
    return;
  }
  if (off == 0x09C) {
    setclr(intreq, value, 0x3FFF);
    latch_interrupts();
    w16(off, intreq);
    return;
  }
  if (off == 0x09E) {
    setclr(adkcon, value, 0x7FFF);
    w16(off, adkcon);
    return;
  }
  if (off == 0x024) {  // DSKLEN, write twice with DMAEN to start
    w16(off, value);
    bool dma = (value & 0x8000) != 0;
    if (!dma) {
      dsk_dma_ = false;
      dsk_sync_writes_ = 0;
      return;
    }
    if (dsk_sync_writes_ >= 1) {
      dsk_dma_ = true;
      dsk_len_ = value & 0x3FFF;
      // Give CPU ~180 colour clocks (~360 CPU cycles) after the 2nd DSKLEN write before
      // bursting in turbo mode so Kickstart 1.1/1.2/1.3 finishes clearing stale INTREQ
      // and enabling DSKBLK in INTENA before DMA completes!
      dsk_delay_ = turbo_floppy ? 180 : 0;
      dsk_write_ = (value & 0x4000) != 0;
      dsk_synced_ = (adkcon & 0x0400) == 0;
      dsk_pt_ = (static_cast<uint32_t>(r16(0x020)) << 16) | r16(0x022);
      dsk_sync_writes_ = 0;
    } else {
      dsk_sync_writes_ = 1;
    }
    return;
  }
  if (off == 0x058) {  // BLTSIZE
    w16(off, value);
    w16(0x05C, 0);
    w16(0x05E, 0);
    blit();
    return;
  }
  if (ecs && off == 0x05A) {  // BLTCON0L (ECS)
    w16(0x040, static_cast<uint16_t>((r16(0x040) & 0xFF00) | (value & 0x00FF)));
    w16(0x05A, value & 0x00FF);
    return;
  }
  if (ecs && off == 0x05C) {  // BLTSIZV (ECS)
    w16(off, value & 0x7FFF);
    return;
  }
  if (ecs && off == 0x05E) {  // BLTSIZH (ECS) triggers blit
    w16(off, value & 0x07FF);
    blit();
    return;
  }
  if (off == 0x088) {
    cop_pc_ = ((static_cast<uint32_t>(r16(0x080)) << 16) | r16(0x082)) & chip_mask_;
    cop_wait_ = false;
    cop_halted_ = false;
    cop_skip_ = false;
    cop_fetch_phase_ = 0;
    return;
  }
  if (off == 0x08A) {
    cop_pc_ = ((static_cast<uint32_t>(r16(0x084)) << 16) | r16(0x086)) & chip_mask_;
    cop_wait_ = false;
    cop_halted_ = false;
    cop_skip_ = false;
    cop_fetch_phase_ = 0;
    return;
  }
  if (off == 0x030) {
    w16(off, value);
    ser_busy_ = std::max<int>(r16(0x032), 4);
    m_.serial_out(static_cast<uint8_t>(value));
    return;
  }
  if (off == 0x02A || off == 0x02C) {
    if (off == 0x02C) {
      hpos = value & 0xFF;
      vpos = (vpos & ~0xFF) | ((value >> 8) & 0xFF);
      line_vpos_ = vpos;
    }
    if (off == 0x02A) {
      long_frame = (value & 0x8000) != 0;
      if (vpos < 25 || hpos < hbstop_cck_) field_long_ = long_frame;
      int vhi_mask = ecs ? 7 : 1;
      vpos = (vpos & 0xFF) | ((value & vhi_mask) << 8);
      line_vpos_ = vpos;
    }
    return;
  }
  if (off == 0x08E) {  // DIWSTRT: clears HSTART8 / VSTART8..10 in DIWHIGH on ECS
    w16(off, value);
    if (ecs) w16(0x1E4, static_cast<uint16_t>(r16(0x1E4) & 0xFF00u));
    update_display_cache();
    if (frame == 0 && vpos == 0 && hpos == 0) latch_frame_geometry(true);
    return;
  }
  if (off == 0x090) {  // DIWSTOP: sets default HSTOP8=1, VSTOP8=!V7 in DIWHIGH on ECS
    w16(off, value);
    uint16_t vstop8 = (value & 0x8000) ? 0x0000 : 0x0100;
    w16(0x1E4, static_cast<uint16_t>((r16(0x1E4) & 0x00FFu) | 0x2000u | vstop8));
    update_display_cache();
    if (frame == 0 && vpos == 0 && hpos == 0) latch_frame_geometry(true);
    return;
  }
  if (off == 0x1E4) {
    if (ecs) {
      w16(0x1E4, value);
      update_display_cache();
      if (frame == 0 && vpos == 0 && hpos == 0) latch_frame_geometry(true);
    }
    return;
  }
  if (off == 0x110) {  // BPL1DAT arms Denise bitplane shifters directly when poked
    w16(off, value);
    load_bpl_shifters();
    return;
  }

  if (off == 0x100 && (value & 0x0002) && !(r16(0x100) & 0x0002)) {
    ersy_vhpos_ = static_cast<uint16_t>(((vpos & 0xFF) << 8) | (hpos & 0xFF));
  }
  w16(off, value);

  if (off >= 0x180 && off < 0x1C0) {
    int reg = (off - 0x180) >> 1;
    int idx = (aga ? (pal_bank_ * 32) : 0) + reg;
    uint16_t c12 = value & 0x0FFFu;
    if (aga && pal_loct_) {
      uint32_t cur = palette_rgb_[idx];
      uint32_t r_lo = (c12 >> 8) & 0xFu;
      uint32_t g_lo = (c12 >> 4) & 0xFu;
      uint32_t b_lo = c12 & 0xFu;
      palette_rgb_[idx] = (cur & 0xF0F0F0u) | (r_lo << 16) | (g_lo << 8) | b_lo;
    } else {
      palette_rgb_[idx] = color_to_rgb(c12);
      if (idx < 32) {
        palette_ehb_[idx] = color_to_rgb(static_cast<uint16_t>((c12 >> 1) & 0x0777u));
        palette_shres_[idx] = shres_color_to_rgb(c12);
      }
    }
    return;
  }
  if (off == 0x092 || off == 0x094 || off == 0x100 || off == 0x102 || off == 0x104 ||
      ((ecs || aga) && (off == 0x106 || off == 0x1C0 || off == 0x1C4 || off == 0x1C6 ||
                        off == 0x1C8 || off == 0x1CC || off == 0x1CE || off == 0x1DC)) ||
      (aga && (off == 0x10C || off == 0x1FC))) {
    update_display_cache();
    if (frame == 0 && vpos == 0 && hpos == 0) latch_frame_geometry(true);
    return;
  }
  if (off >= 0x0E0 && off < (aga ? 0x100 : 0x0F8)) {
    int p = (off - 0x0E0) >> 2;
    bpl_pt_[p] = (static_cast<uint32_t>(r16(0x0E0 + p * 4)) << 16) | r16(0x0E2 + p * 4);
    bpl_need_mod_mask_ = static_cast<uint8_t>(bpl_need_mod_mask_ & ~(1u << p));
    return;
  }
  if (off >= 0x0A0 && off < 0x0E0) {
    int ch = (off - 0x0A0) / 0x10;
    int sub = (off - 0x0A0) % 0x10;
    if (sub == 0 || sub == 2) {
      aud_[ch].lc = ((static_cast<uint32_t>(r16(0x0A0 + ch * 0x10)) << 16) |
                     r16(0x0A2 + ch * 0x10)) & chip_mask_;
      if (!aud_[ch].dma_on) aud_[ch].ptr = aud_[ch].lc;
    } else if (sub == 4) {
      aud_[ch].len = value;
      aud_[ch].llen = value;
      if (!aud_[ch].dma_on) aud_[ch].words_left = value ? value : 65536u;
    } else if (sub == 6) {
      aud_[ch].per = value ? value : 124;
    } else if (sub == 8) {
      aud_[ch].vol = value & 0x40 ? 64 : (value & 0x3F);
    } else if (sub == 10) {
      aud_[ch].cur = value;
      aud_[ch].byte_phase = 0;
      if (!aud_[ch].dma_on) {
        aud_[ch].manual_active = true;
        if (aud_[ch].period_cnt == 0) aud_[ch].period_cnt = 1;
      }
    }
  } else if (off >= 0x120 && off < 0x140) {
    int sp = (off - 0x120) / 4;
    spr_[sp].armed = false;
    spr_[sp].active = false;
    active_spr_mask_ = static_cast<uint8_t>(active_spr_mask_ & ~(1u << sp));
    if (sp == 0) spr0_list_ = ((static_cast<uint32_t>(r16(0x120)) << 16) | r16(0x122)) & ~1u;
  } else if (off >= 0x140 && off < 0x180) {
    int sp = (off - 0x140) / 8;
    int sub = (off - 0x140) % 8;
    if (sub == 0 || sub == 2) {
      decode_sprite_posctl(sp);
      if (sub == 2) {
        spr_[sp].active = false;
        active_spr_mask_ = static_cast<uint8_t>(active_spr_mask_ & ~(1u << sp));
      }
    } else if (sub == 4) {
      spr_[sp].data = value;
      spr_[sp].data64 = value;
      spr_[sp].width_px = 16;
      spr_[sp].active = true;
      active_spr_mask_ = static_cast<uint8_t>(active_spr_mask_ | (1u << sp));
    } else if (sub == 6) {
      spr_[sp].datb = value;
      spr_[sp].datb64 = value;
    }
  }
}

Chipset::PointerImage Chipset::pointer_image() const {
  PointerImage p;
  if (spr0_list_ == 0 || (dmacon & 0x0220) != 0x0220) return p;
  const int words = aga ? spr_fetch_words_ : 1;
  const uint16_t pos = m_.chip_read16(spr0_list_);
  const uint16_t ctl = m_.chip_read16(spr0_list_ + static_cast<uint32_t>(words * 2));
  const int vstart = (pos >> 8) | ((ctl & 0x0004) ? 0x100 : 0) | ((ctl & 0x0040) ? 0x200 : 0);
  const int vstop = (ctl >> 8) | ((ctl & 0x0002) ? 0x100 : 0) | ((ctl & 0x0020) ? 0x200 : 0);
  const uint16_t fmode = aga ? r16(0x1FC) : 0;
  const int hstart = ((pos & ((fmode & 0x8000) ? 0x7F : 0xFF)) << 3) | ((ctl & 1) << 2) | ((ctl >> 3) & 3);
  if (vstop <= vstart || vstop - vstart > 256) return p;
  const int sprite_double = ((fmode & 0x8000) && (pos & 0x80)) ? 2 : 1;
  const int screen_double = (fmode & 0x4000) ? 2 : 1;
  const int fields = lace_ ? 2 : 1;
  p.w = words * 16;
  p.h = (vstop - vstart) / sprite_double;
  p.shres_per_px = 1 << spr_shift_;
  p.screen_shres_per_px = shres_ ? 1 : (hires_ ? 2 : 4);
  p.lines_per_row = std::max(1, sprite_double * fields / screen_double);
  p.x = (hstart - diw_hstart_shres_) / p.screen_shres_per_px;
  p.y = (vstart - diw_vstart_) / screen_double * fields;
  p.words = words;
  p.data = spr0_list_ + static_cast<uint32_t>(words * 4);
  for (int i = 1; i < 4; ++i) p.colour[i] = palette_rgb_[(esprm_ * 16 + i) & 255];
  return p;
}

void Chipset::decode_sprite_posctl(int sp) {
  uint16_t pos = r16(0x140 + sp * 8);
  uint16_t ctl = r16(0x142 + sp * 8);
  spr_[sp].vstart = (pos >> 8) | ((ctl & 0x0004) ? 0x100 : 0) | (((ecs || aga) && (ctl & 0x0040)) ? 0x200 : 0);
  spr_[sp].vstop = (ctl >> 8) | ((ctl & 0x0002) ? 0x100 : 0) | (((ecs || aga) && (ctl & 0x0020)) ? 0x200 : 0);
  // With FMODE SSCAN2, SH10 stops being a position bit and selects scan doubling.
  const bool sscan2 = aga && (r16(0x1FC) & 0x8000) != 0;
  spr_[sp].scan_double = sscan2 && (pos & 0x80) != 0;
  spr_[sp].hstart_shres =
      ((pos & (sscan2 ? 0x7F : 0xFF)) << 3) | ((ctl & 1) << 2) | ((ecs || aga) ? ((ctl >> 3) & 3) : 0);
  spr_[sp].attach = (ctl & 0x0080) != 0;
}

void Chipset::write(uint32_t offset, uint16_t value) { poke_custom(static_cast<uint16_t>(offset), value); }

uint16_t Chipset::read(uint32_t offset) {
  offset &= 0x1FE;
  switch (offset) {
    case 0x002: {
      uint16_t v = dmacon & 0x07FF;
      if (blitter_busy) v |= 0x4000;
      if (blitter_zero) v |= 0x2000;
      return v;
    }
    case 0x004: {
      uint16_t id = 0;
      if (agnus_id_override != 0xFF) {
        uint8_t base_id = agnus_id_override & 0x6Fu;
        bool cur_pal = (!ecs && !aga) ? !ntsc : (((r16(0x1DC) & 0x0020) != 0) || varbeam_);
        // Bit 4 of VPOSR ID ($10 / $30 / $31 / $32 / $33) reflects NTSC vs PAL unless Thin/Fat OCS fixed:
        if (agnus_id_override == 0x00 || agnus_id_override == 0x10) {
          id = static_cast<uint16_t>(agnus_id_override) << 8;
        } else {
          uint8_t dynamic_id = static_cast<uint8_t>(base_id | (cur_pal ? 0x00u : 0x10u));
          id = static_cast<uint16_t>(dynamic_id) << 8;
        }
      } else if (aaa) {
        // Kickstart 3.1 A4000 reads VPOSR ID during early init. Report Alice-compatible
        // IDs on the classic register; Andrea identity is MONITORID $0AAA.
        id = ((r16(0x1DC) & 0x0020) || varbeam_) ? 0x2300u : 0x3300u;
      } else if (aga) {
        id = ((r16(0x1DC) & 0x0020) || varbeam_) ? 0x2300u : 0x3300u;
      } else if (ecs) {
        id = ((r16(0x1DC) & 0x0020) || varbeam_) ? 0x2000u : 0x3000u;
      } else {
        id = ntsc ? 0x1000u : 0x0000u;
      }
      uint16_t vhi = static_cast<uint16_t>((vpos >> 8) & ((ecs || aga) ? 7 : 1));
      uint16_t v = static_cast<uint16_t>(id | vhi);
      if (long_frame) v |= 0x8000u;
      return v;
    }
    case 0x006:
      // External sync (BPLCON0 ERSY) stops the beam counters until a genlock supplies
      // one. Kickstart looks for a genlock this way, and hides the programmable
      // ECS/AGA monitors when it finds one.
      if ((ecs || aga) && (r16(0x100) & 0x0002) && !m_.has_genlock()) return ersy_vhpos_;
      return static_cast<uint16_t>(((vpos & 0xFF) << 8) | (hpos & 0xFF));
    case 0x00A: return m_.joy0();
    case 0x00C: return m_.joy1();
    case 0x00E: {
      uint16_t v = r16(0x00E);
      w16(0x00E, 0);
      clxdat_read_ = true;
      return v;
    }
    case 0x010: return adkcon;
    case 0x012: return m_.pot0dat();
    case 0x014: return m_.pot1dat();
    case 0x016: return m_.potgor();
    case 0x018: {
      if ((intreq & 0x0800u) == 0 && m_.serial_rx_available()) {
        uint8_t rx = 0;
        if (m_.serial_rx_pop(rx)) {
          w16(0x018, static_cast<uint16_t>(0x0100u | rx));
          intreq = static_cast<uint16_t>(intreq | 0x0800u);  // RBF
        }
      }
      uint16_t v = r16(0x018) & 0x07FFu;
      if (intreq & 0x0800u) v |= 0x4000u;  // RBF (Receive Buffer Full)
      if (ser_busy_ == 0) v |= 0x3000u;    // TBE | TSRE
      return v;
    }
    case 0x01C: return intena;
    case 0x01E:
      latch_interrupts();
      return intreq & 0x3FFF;
    case 0x07C:
      if (denise_id_override != 0x0000) return denise_id_override;
      if (aaa) return 0x00F8;  // KS 3.1 DENISEID path; Monica ID is MONITORID $0AAA
      return aga ? 0x00F8 : (ecs ? 0xFFFC : 0xFFFF);
    case 0x088:
    case 0x08A:
      poke_custom(static_cast<uint16_t>(offset), 0);
      return 0;
    default:
      return r16(static_cast<int>(offset));
  }
}

inline bool Chipset::in_bpl_fetch_window() const {
  return dma_bpu_ > 0 && (dmacon & 0x0300) == 0x0300 &&
         line_vpos_ >= diw_vstart_ && line_vpos_ < diw_vstop_ &&
         hpos >= ddf_strt_ && hpos < ddf_fetch_stop_;
}

inline bool Chipset::bpl_steals_all_slots() const {
  if (!in_bpl_fetch_window()) return false;
  int eff_planes = (bpl_fetch_words_ > 1) ? ((dma_bpu_ + bpl_fetch_words_ - 1) / bpl_fetch_words_) : dma_bpu_;
  if ((shres_ && eff_planes >= 2) || (hires_ && eff_planes >= 4) || (!shres_ && !hires_ && eff_planes >= 8))
    return true;
  if (hires_ && eff_planes == 3) {
    return ((hpos - ddf_strt_) & 3) < 2;
  }
  if (!shres_ && !hires_ && eff_planes >= 5) {
    int stolen_even = (eff_planes - 4) * 2;
    return ((hpos - ddf_strt_) & 7) < stolen_even;
  }
  return false;
}

int Chipset::cpu_chip_wait_ccks() const {
  // 1) Bitplane DMA contention when SHRES/HiRes/5-8 LowRes planes saturate even slots.
  if (in_bpl_fetch_window()) {
    int eff_planes = (bpl_fetch_words_ > 1) ? ((dma_bpu_ + bpl_fetch_words_ - 1) / bpl_fetch_words_) : dma_bpu_;
    if ((shres_ && eff_planes >= 2) || (hires_ && eff_planes >= 4) || (!shres_ && !hires_ && eff_planes >= 8)) {
      return ddf_fetch_stop_ - hpos;
    }
    if (hires_ && eff_planes == 3) {
      if (((hpos - ddf_strt_) & 3) < 2) return 2;
    } else if (!shres_ && !hires_ && eff_planes == 7) {
      if (((hpos - ddf_strt_) & 7) < 6) return 6;
    } else if (!shres_ && !hires_ && eff_planes == 6) {
      if (((hpos - ddf_strt_) & 7) < 4) return 4;
    } else if (!shres_ && !hires_ && eff_planes == 5) {
      if (((hpos - ddf_strt_) & 7) < 2) return 2;
    }
  }
  // 2) Active Copper fetch on an even colour clock (Copper has priority over Blitter & CPU).
  if (!cop_halted_ && !cop_wait_ && (dmacon & 0x0280) == 0x0280 && (hpos & 1) == 0 && hpos >= 4) {
    return 1;
  }
  // 3) Blitter DMA contention (BLITHOG = DMACON bit 10).
  if (blitter_ccks_left_ > 0 && (dmacon & 0x0240) == 0x0240) {
    if ((dmacon & 0x0400) != 0 && !blit_has_free_slot_) {
      return std::min(blitter_ccks_left_, 64);
    }
    return blit_has_free_slot_ ? 1 : 3;
  }
  // 4) Fixed horizontal blanking Agnus DMA slots (Refresh, Disk, Audio, Sprites).
  if (hpos < 4 && (hpos & 1) == 0) return 1;
  if ((hpos & 1) == 1) {
    if (hpos >= 6 && hpos < 12 && dsk_dma_) return 1;
    if (hpos >= 12 && hpos < 20 && (dmacon & 0x020F) > 0x0200) return 1;
    int spr_vfirst = varbeam_ ? 16 : 20;
    if (hpos >= 20 && hpos < 52 && vpos >= spr_vfirst && (dmacon & 0x0220) == 0x0220 && active_spr_mask_ != 0)
      return 1;
  }
  return 0;
}

bool Chipset::copper_match() const {
  uint16_t beam = static_cast<uint16_t>(((vpos & 0xFF) << 8) | (hpos & 0xFE));
  uint16_t mask = static_cast<uint16_t>((cop_wait_mask_ | 0x8000) & 0xFFFE);
  return (beam & mask) >= (cop_wait_pos_ & mask);
}

bool Chipset::copper_step() {
  if ((hpos & 1) != 0 || cop_halted_ || (dmacon & 0x0280) != 0x0280 || hpos < 4) return false;
  if (cop_wait_) {
    // Fast scanline reject for standard vertical WAITs (mask VP = 0x7F).
    if ((cop_wait_mask_ & 0x7F00) == 0x7F00 &&
        (vpos & 0xFF) < ((cop_wait_pos_ >> 8) & 0xFF)) {
      return false;
    }
    bool blitter_ok = (cop_wait_mask_ & 0x8000) || !blitter_busy;
    if (copper_match() && blitter_ok) {
      cop_wait_ = false;
      cop_fetch_phase_ = 0;
    } else {
      return false;
    }
  }
  // Copper only runs on even colour clocks and yields to 4-plane HiRes / 6-plane LowRes bitplane DMA.
  if (bpl_steals_all_slots()) return false;
  if (cop_fetch_phase_ == 0) {
    cop_fetch_phase_ = 1;  // First word fetch (even slot 1 of 2)
    return true;
  }
  cop_fetch_phase_ = 0;    // Second word fetch (even slot 2 of 2) -> execute instruction
  uint16_t w1 = m_.chip_read16(cop_pc_);
  uint16_t w2 = m_.chip_read16(cop_pc_ + 2);
  cop_pc_ = (cop_pc_ + 4) & chip_mask_;
  if (cop_skip_) {
    cop_skip_ = false;
    return true;
  }
  if ((w1 & 1) == 0) {
    uint16_t dest = w1 & 0x1FE;
    bool danger = (r16(0x02E) & 2) != 0 || (ecs && (r16(0x02E) & 1) != 0);
    if (dest >= 0x80 || (danger && dest >= 0x40)) {
      poke_custom(dest, w2);
    } else {
      cop_wait_ = true;
      cop_halted_ = true;
      cop_wait_pos_ = 0xFFFF;
      cop_wait_mask_ = 0xFFFE;
    }
  } else {
    cop_wait_pos_ = w1;
    cop_wait_mask_ = w2;
    if (w2 & 1) {
      bool blitter_ok = (w2 & 0x8000) || !blitter_busy;
      if (copper_match() && blitter_ok) cop_skip_ = true;
    } else {
      cop_wait_ = true;
      if (w1 == 0xFFFF && (w2 & 0xFFFE) == 0xFFFE) {
        cop_halted_ = true;
      }
    }
  }
  return true;
}

uint16_t Chipset::blit_minterm(uint16_t a, uint16_t b, uint16_t c) const {
  uint8_t lf = static_cast<uint8_t>(r16(0x040));
  if (lf == 0xF0) return a;
  if (lf == 0xCC) return b;
  if (lf == 0xAA) return c;
  if (lf == 0x00) return 0;
  if (lf == 0xFF) return 0xFFFF;
  if (lf == 0xCA) return static_cast<uint16_t>((a & b) | (~a & c));
  uint16_t na = static_cast<uint16_t>(~a);
  uint16_t nb = static_cast<uint16_t>(~b);
  uint16_t nc = static_cast<uint16_t>(~c);
  uint16_t o = 0;
  if (lf & 0x01) o |= na & nb & nc;
  if (lf & 0x02) o |= na & nb & c;
  if (lf & 0x04) o |= na & b & nc;
  if (lf & 0x08) o |= na & b & c;
  if (lf & 0x10) o |= a & nb & nc;
  if (lf & 0x20) o |= a & nb & c;
  if (lf & 0x40) o |= a & b & nc;
  if (lf & 0x80) o |= a & b & c;
  return o;
}

void Chipset::blit() {
  if (blitter_ccks_left_ > 0) {
    intreq = static_cast<uint16_t>(intreq | 0x0040);
    blitter_ccks_left_ = 0;
  }
  uint16_t con0 = r16(0x040);
  uint16_t con1 = r16(0x042);
  int ash = (con0 >> 12) & 15;
  int bsh = (con1 >> 12) & 15;
  bool usea = (con0 & 0x0800) != 0;
  bool useb = (con0 & 0x0400) != 0;
  bool usec = (con0 & 0x0200) != 0;
  bool used = (con0 & 0x0100) != 0;
  bool desc = (con1 & 0x0002) != 0;
  bool line = (con1 & 0x0001) != 0;
  bool ife = (con1 & 0x0008) != 0;
  bool efe = (con1 & 0x0010) != 0;
  bool fci = (con1 & 0x0004) != 0;
  int width = r16(0x058) & 0x3F;
  if (width == 0) width = 64;
  int height = (r16(0x058) >> 6) & 0x3FF;
  if (height == 0) height = 1024;
  if (ecs && (r16(0x05C) != 0 || r16(0x05E) != 0)) {
    width = r16(0x05E) & 0x07FF;
    if (width == 0) width = 2048;
    height = r16(0x05C) & 0x7FFF;
    if (height == 0) height = 32768;
  }
  auto ptr = [&](int off) {
    return (static_cast<uint32_t>(r16(off)) << 16) | r16(off + 2);
  };
  uint32_t apt = ptr(0x050), bpt = ptr(0x04C) & ~1u, cpt = ptr(0x048) & ~1u, dpt = ptr(0x054) & ~1u;
  int amod = static_cast<int16_t>(r16(0x064));
  int bmod = static_cast<int16_t>(r16(0x062));
  int cmod = static_cast<int16_t>(r16(0x060));
  int dmod = static_cast<int16_t>(r16(0x066));
  int step = desc ? -2 : 2;
  blitter_busy = true;
  blitter_zero = true;

  int total_ccks = 0;
  if (line) {
    int pixels = height;
    total_ccks = pixels * 4;
    blit_has_free_slot_ = !usec;
    int xbit = ash;
    int32_t err = static_cast<int16_t>(apt & 0xFFFF);
    bool x_major = (con1 & 0x0010) != 0;
    int inc_sometimes = (con1 & 0x0008) ? -1 : 1;
    int inc_always = (con1 & 0x0004) ? -1 : 1;
    bool onedot = (con1 & 0x0002) != 0;
    bool ovflag = false;
    uint16_t adat = r16(0x074) ? (r16(0x074) & r16(0x044)) : 0x8000;
    uint16_t texture = r16(0x072);
    int row_bytes = cmod;
    uint32_t cur_cpt = cpt;
    uint32_t cur_dpt = dpt;
    for (int i = 0; i < pixels; ++i) {
      bool sign = err < 0;
      bool y_steps = !x_major || !sign;
      uint16_t a = (onedot && ovflag) ? 0 : static_cast<uint16_t>(adat >> (xbit & 15));
      uint16_t b = ((texture >> (15 - ((bsh + i) & 15))) & 1) ? 0xFFFF : 0x0000;
      uint16_t c = usec ? m_.chip_read16(cur_cpt) : r16(0x070);
      uint16_t out = blit_minterm(a, b, c);
      if (out) blitter_zero = false;
      if (used) m_.chip_write16(cur_dpt, out);
      ovflag = !y_steps;
      auto step_x = [&](int dx) {
        xbit += dx;
        if (xbit >= 16) { xbit -= 16; cur_cpt += 2; }
        else if (xbit < 0) { xbit += 16; cur_cpt -= 2; }
      };
      auto step_y = [&](int dy) {
        cur_cpt = static_cast<uint32_t>(static_cast<int32_t>(cur_cpt) + dy * row_bytes);
      };
      if (sign) {
        err += bmod;
      } else {
        err += amod;
        if (x_major) step_y(inc_sometimes);
        else step_x(inc_sometimes);
      }
      if (x_major) step_x(inc_always);
      else step_y(inc_always);
      cur_dpt = cur_cpt;
    }
    apt = (apt & 0xFFFF0000u) | (static_cast<uint32_t>(err) & 0xFFFFu);
    cpt = cur_cpt;
    dpt = cur_dpt;
  } else {
    // HRM Table 6-2 Blitter cycle sequence per word:
    int nch = (usea ? 1 : 0) + (useb ? 1 : 0) + (usec ? 1 : 0) + (used ? 1 : 0);
    int ccks_per_word = 2;
    blit_has_free_slot_ = false;
    if (nch == 4 || (!usea && useb && usec && used)) {
      ccks_per_word = 4;
      blit_has_free_slot_ = !usea;
    } else if (nch == 3) {
      ccks_per_word = 3;
      blit_has_free_slot_ = false;
    } else if (nch == 2) {
      if (useb && (usec || used)) {
        ccks_per_word = 3;
        blit_has_free_slot_ = true;
      } else {
        ccks_per_word = 2;
        blit_has_free_slot_ = false;
      }
    } else {
      ccks_per_word = 2;
      blit_has_free_slot_ = true;
    }
    total_ccks = width * height * ccks_per_word;

    apt &= ~1u;
    uint16_t afwm = r16(0x044);
    uint16_t alwm = r16(0x046);
    uint16_t a_const = r16(0x074);
    uint16_t b_const = r16(0x072);
    uint16_t c_const = r16(0x070);
    for (int y = 0; y < height; ++y) {
      uint16_t aprev = 0, bprev = 0;
      bool fill_carry = fci;
      for (int x = 0; x < width; ++x) {
        uint16_t a = 0, b = 0, c = 0;
        {
          uint16_t in = usea ? m_.chip_read16(apt) : a_const;
          if (x == 0) in &= afwm;
          if (x == width - 1) in &= alwm;
          if (ash == 0) {
            a = in;
          } else if (desc) {
            uint32_t wide = (static_cast<uint32_t>(in) << 16) | aprev;
            a = static_cast<uint16_t>(wide >> (16 - ash));
          } else {
            uint32_t wide = (static_cast<uint32_t>(aprev) << 16) | in;
            a = static_cast<uint16_t>(wide >> ash);
          }
          aprev = in;
          if (usea) apt = static_cast<uint32_t>(static_cast<int32_t>(apt) + step);
        }
        {
          uint16_t in = useb ? m_.chip_read16(bpt) : b_const;
          if (bsh == 0) {
            b = in;
          } else if (desc) {
            uint32_t wide = (static_cast<uint32_t>(in) << 16) | bprev;
            b = static_cast<uint16_t>(wide >> (16 - bsh));
          } else {
            uint32_t wide = (static_cast<uint32_t>(bprev) << 16) | in;
            b = static_cast<uint16_t>(wide >> bsh);
          }
          bprev = in;
          if (useb) bpt = static_cast<uint32_t>(static_cast<int32_t>(bpt) + step);
        }
        if (usec) {
          c = m_.chip_read16(cpt);
          cpt = static_cast<uint32_t>(static_cast<int32_t>(cpt) + step);
        } else {
          c = c_const;
        }
        uint16_t d = blit_minterm(a, b, c);
        if ((ife || efe) && desc) {
          uint16_t out = 0;
          for (int bit = 0; bit < 16; ++bit) {
            bool pix = (d >> bit) & 1;
            bool bit_out;
            if (efe) {
              if (pix) fill_carry = !fill_carry;
              bit_out = fill_carry;
            } else {
              bit_out = fill_carry || pix;
              if (pix) fill_carry = !fill_carry;
            }
            if (bit_out) out = static_cast<uint16_t>(out | (1u << bit));
          }
          d = out;
        }
        if (d) blitter_zero = false;
        if (used) {
          m_.chip_write16(dpt, d);
          dpt = static_cast<uint32_t>(static_cast<int32_t>(dpt) + step);
        }
      }
      if (usea) apt = static_cast<uint32_t>(static_cast<int32_t>(apt) + (desc ? -amod : amod));
      if (useb) bpt = static_cast<uint32_t>(static_cast<int32_t>(bpt) + (desc ? -bmod : bmod));
      if (usec) cpt = static_cast<uint32_t>(static_cast<int32_t>(cpt) + (desc ? -cmod : cmod));
      if (used) dpt = static_cast<uint32_t>(static_cast<int32_t>(dpt) + (desc ? -dmod : dmod));
    }
  }
  auto store = [&](int off, uint32_t p) {
    w16(off, static_cast<uint16_t>(p >> 16));
    w16(off + 2, static_cast<uint16_t>(p));
  };
  store(0x050, apt);
  store(0x04C, bpt);
  store(0x048, cpt);
  store(0x054, dpt);

  if ((dmacon & 0x0240) == 0x0240 && total_ccks > 0) {
    blitter_ccks_left_ = total_ccks;
    blitter_busy = true;
  } else {
    blitter_ccks_left_ = 0;
    blitter_busy = false;
    if ((dmacon & 0x0240) == 0x0240) {
      intreq = static_cast<uint16_t>(intreq | 0x0040);
    }
  }
}

void Chipset::apply_bpl_modulo(uint8_t mask) {
  if (mask == 0) return;
  int mod_even = static_cast<int16_t>(r16(0x108));
  int mod_odd = static_cast<int16_t>(r16(0x10A));
  int rem_bytes = (aga && bpl_words_fetched_ < ddf_max_words_)
                      ? ((ddf_max_words_ - static_cast<int>(bpl_words_fetched_)) * 2)
                      : 0;
  int nplanes = aga ? 8 : 6;
  // FMODE BSCAN2: every plane uses BPL1MOD on one line and BPL2MOD on the next, so
  // that a monitor driver can show each line twice.
  if (aga && (r16(0x1FC) & 0x4000) != 0) {
    const bool second = (((r16(0x08E) >> 8) ^ line_vpos_) & 1) != 0;
    mod_even = mod_odd = second ? mod_odd : mod_even;
  }
  for (int p = 0; p < nplanes; ++p) {
    if ((mask & (1u << p)) == 0) continue;
    int mod = ((p & 1) ? mod_odd : mod_even) + rem_bytes;
    uint32_t pt = static_cast<uint32_t>(static_cast<int32_t>(bpl_pt_[p]) + mod);
    bpl_pt_[p] = pt;
    w16(0x0E0 + p * 4, static_cast<uint16_t>(pt >> 16));
    w16(0x0E2 + p * 4, static_cast<uint16_t>(pt));
  }
}

void Chipset::load_bpl_shifters() {
  for (int p = 0; p < bpu_; ++p) {
    uint16_t w = r16(0x110 + p * 2);
    uint32_t rw = w;
    rw = ((rw & 0xAAAAu) >> 1) | ((rw & 0x5555u) << 1);
    rw = ((rw & 0xCCCCu) >> 2) | ((rw & 0x3333u) << 2);
    rw = ((rw & 0xF0F0u) >> 4) | ((rw & 0x0F0Fu) << 4);
    rw = ((rw & 0xFF00u) >> 8) | ((rw & 0x00FFu) << 8);
    int delay = (p & 1) ? pf2_delay_ : pf1_delay_;
    int w_idx = delay >> 6;
    int b_off = delay & 63;
    if (w_idx < 5) {
      bpl_shift_[p][w_idx] |= static_cast<uint64_t>(rw) << b_off;
      if (b_off > 48 && w_idx + 1 < 5) {
        bpl_shift_[p][w_idx + 1] |= static_cast<uint64_t>(rw) >> (64 - b_off);
      }
    }
  }
  bpl_bits_pf1_ = std::max(bpl_bits_pf1_, 16 + pf1_delay_);
  bpl_bits_pf2_ = std::max(bpl_bits_pf2_, 16 + pf2_delay_);
}

void Chipset::start_hblank() {
  if (bpl_need_mod_mask_ != 0) {
    apply_bpl_modulo(bpl_need_mod_mask_);
    bpl_need_mod_mask_ = 0;
  }
  bpl_bits_pf1_ = 0;
  bpl_bits_pf2_ = 0;
  bpl_words_fetched_ = 0;
  std::memset(bpl_shift_, 0, sizeof(bpl_shift_));
  ham_hold_ = r16(0x180) & 0x0FFFu;
  ham24_hold_ = palette_rgb_[0];

  line_vpos_ = vpos;
  field_long_ = long_frame;

  if (vpos == 0) {
    frame_latched_ = false;
    if ((varbeam_ ? vbstop_ : 20) <= 0) {
      latch_frame_geometry(true);
      frame_latched_ = true;
    }
    for (int i = 0; i < 8; ++i) {
      spr_[i].armed = false;
      spr_[i].active = false;
    }
    active_spr_mask_ = 0;
    return;
  }
  if (!frame_latched_ && vpos >= (varbeam_ ? vbstop_ : 20)) {
    latch_frame_geometry(true);
    frame_latched_ = true;
  }
  bool pal = is_pal();
  int spr_vfirst = varbeam_ ? 16 : (pal ? 25 : 20);
  if (vpos >= spr_vfirst && (dmacon & 0x0220) == 0x0220) {
    uint8_t mask = 0;
    int sw = aga ? spr_fetch_words_ : 1;
    for (int i = 0; i < 8; ++i) {
      uint32_t pt = (static_cast<uint32_t>(r16(0x120 + i * 4)) << 16) | r16(0x122 + i * 4);
      auto load_ctl = [&]() {
        uint16_t pos = m_.chip_read16(pt);
        uint16_t ctl = m_.chip_read16(pt + static_cast<uint32_t>(sw * 2));
        pt += static_cast<uint32_t>(sw * 4);
        w16(0x140 + i * 8, pos);
        w16(0x142 + i * 8, ctl);
        decode_sprite_posctl(i);
        spr_[i].armed = true;
      };
      if (!spr_[i].armed) {
        load_ctl();
      } else if (spr_[i].active && vpos >= spr_[i].vstop) {
        spr_[i].active = false;
        load_ctl();
      }
      if (spr_[i].armed && !spr_[i].active && vpos == spr_[i].vstart && spr_[i].vstart != spr_[i].vstop) {
        spr_[i].active = true;
      }
      if (spr_[i].active && vpos < spr_[i].vstop) {
        if (spr_[i].scan_double && ((vpos ^ spr_[i].vstart) & 1)) {
          // The second line of a doubled pair shows the same data again.
        } else if (sw == 1) {
          spr_[i].data = m_.chip_read16(pt);
          spr_[i].datb = m_.chip_read16(pt + 2);
          spr_[i].data64 = spr_[i].data;
          spr_[i].datb64 = spr_[i].datb;
          spr_[i].width_px = 16;
          pt += 4;
        } else if (sw == 2) {
          uint32_t da = (static_cast<uint32_t>(m_.chip_read16(pt)) << 16) | m_.chip_read16(pt + 2);
          uint32_t db = (static_cast<uint32_t>(m_.chip_read16(pt + 4)) << 16) | m_.chip_read16(pt + 6);
          spr_[i].data = static_cast<uint16_t>(da >> 16);
          spr_[i].datb = static_cast<uint16_t>(db >> 16);
          spr_[i].data64 = da;
          spr_[i].datb64 = db;
          spr_[i].width_px = 32;
          pt += 8;
        } else {
          uint64_t da = (static_cast<uint64_t>(m_.chip_read16(pt)) << 48) |
                        (static_cast<uint64_t>(m_.chip_read16(pt + 2)) << 32) |
                        (static_cast<uint64_t>(m_.chip_read16(pt + 4)) << 16) | m_.chip_read16(pt + 6);
          uint64_t db = (static_cast<uint64_t>(m_.chip_read16(pt + 8)) << 48) |
                        (static_cast<uint64_t>(m_.chip_read16(pt + 10)) << 32) |
                        (static_cast<uint64_t>(m_.chip_read16(pt + 12)) << 16) | m_.chip_read16(pt + 14);
          spr_[i].data = static_cast<uint16_t>(da >> 48);
          spr_[i].datb = static_cast<uint16_t>(db >> 48);
          spr_[i].data64 = da;
          spr_[i].datb64 = db;
          spr_[i].width_px = 64;
          pt += 16;
        }
        w16(0x144 + i * 8, spr_[i].data);
        w16(0x146 + i * 8, spr_[i].datb);
        mask |= static_cast<uint8_t>(1u << i);
      }
      w16(0x120 + i * 4, static_cast<uint16_t>(pt >> 16));
      w16(0x122 + i * 4, static_cast<uint16_t>(pt));
    }
    active_spr_mask_ = mask;
  }
}

void Chipset::fetch_bitplanes_if_due() {
  if (dma_bpu_ == 0 || (dmacon & 0x0300) != 0x0300) return;
  if (line_vpos_ < diw_vstart_ || line_vpos_ >= diw_vstop_) return;
  if (bpl_words_fetched_ >= ddf_max_words_) return;
  int denise_h = (hpos < hbstrt_cck_) ? (hpos + htotal_ccks_) : hpos;
  if (denise_h < ddf_eff_start_ || denise_h >= ddf_eff_stop_) return;
  if (((denise_h - ddf_eff_start_) & (ddf_period_ - 1)) != 0) return;

  for (int p = 0; p < dma_bpu_; ++p) {
    uint32_t pt = bpl_pt_[p];
    uint16_t w = m_.chip_read16(pt);
    pt += 2;
    bpl_pt_[p] = pt;
    w16(0x0E0 + p * 4, static_cast<uint16_t>(pt >> 16));
    w16(0x0E2 + p * 4, static_cast<uint16_t>(pt));
    w16(0x110 + p * 2, w);
    bpl_need_mod_mask_ |= static_cast<uint8_t>(1u << p);
  }
  load_bpl_shifters();
  if (++bpl_words_fetched_ >= ddf_max_words_) {
    apply_bpl_modulo(bpl_need_mod_mask_);
    bpl_need_mod_mask_ = 0;
  }
}

// Bit n of a byte as bit 0 of byte n
static constexpr auto kSpreadBits = [] {
  std::array<uint64_t, 256> t{};
  for (int v = 0; v < 256; ++v) {
    for (int b = 0; b < 8; ++b) t[static_cast<size_t>(v)] |= static_cast<uint64_t>((v >> b) & 1) << (b * 8);
  }
  return t;
}();

void Chipset::drop_shifted_bits(int count) {
  for (int odd = 0; odd < 2; ++odd) {
    int& bits = odd ? bpl_bits_pf2_ : bpl_bits_pf1_;
    const int n = std::min(count, bits);
    if (n <= 0) continue;
    for (int p = odd; p < bpu_; p += 2) {
      uint64_t* s = bpl_shift_[p];
      if (bits <= 64) {
        s[0] >>= n;
        continue;
      }
      for (int k = 0; k < 4; ++k) s[k] = (s[k] >> n) | (s[k + 1] << (64 - n));
      s[4] >>= n;
    }
    bits -= n;
  }
}

void Chipset::render_pixels_for_clock() {
  if (frame == 0 && vpos == 0 && hpos < hbstrt_cck_) return;
  int denise_h = (hpos < hbstrt_cck_) ? (hpos + htotal_ccks_) : hpos;
  int h_rel = denise_h - frame_h_start_;
  int vy = line_vpos_ - frame_v_start_;
  bool on_screen = (static_cast<unsigned>(vy) < static_cast<unsigned>(frame_v_lines_)) &&
                   (static_cast<unsigned>(h_rel) < static_cast<unsigned>(frame_h_ccks_));

  bool in_v = (line_vpos_ >= diw_vstart_ && line_vpos_ < diw_vstop_);
  bool in_h = (denise_h >= diw_hstart_ && denise_h < diw_hstop_);
  bool in_diw = in_v && in_h;
  bool shift_active = (bpu_ > 0) && (bpl_bits_pf1_ > 0 || bpl_bits_pf2_ > 0);

  if (!on_screen && !shift_active) return;

  if (hidden && !clxdat_read_) {
    // The AAA display is on the monitor. Nothing here can be seen, but the bits have to go.
    if (shift_active) drop_shifted_bits(shres_ ? 8 : (hires_ ? 4 : 2));
    return;
  }

  const uint32_t* pal = (shres_ && !aga) ? palette_shres_ : palette_rgb_;
  uint32_t bg_color = pal[bplam_];
  uint32_t border_rgb = brdrblnk_ ? 0x000000u : bg_color;
  if (!in_diw) {
    ham_hold_ = r16(0x180) & 0x0FFFu;
    ham24_hold_ = bg_color;
  }

  uint32_t* row0 = nullptr;
  uint32_t* row1 = nullptr;
  int x0 = 0;
  bool spr_here = false;
  bool whole_cck = false;
  if (on_screen) {
    x0 = h_rel * frame_px_per_cck_;
    if (!frame_laced_) {
      row0 = fb_.data() + static_cast<size_t>(vy) * fb_w_;
    } else if (lace_) {
      row0 = fb_.data() + static_cast<size_t>(vy * 2 + (field_long_ ? 0 : 1)) * fb_w_;
    } else {
      row0 = fb_.data() + static_cast<size_t>(vy * 2) * fb_w_;
      row1 = row0 + fb_w_;
    }
    bool spr_visible = (active_spr_mask_ != 0) && (in_diw || !brdrblnk_);
    if (spr_visible) {
      bool any_spr_in_cck = false;
      const int cck_sh0 = denise_h * 8;
      const int cck_sh1 = cck_sh0 + 8;
      for (int s = 0; s < 8; ++s) {
        if ((active_spr_mask_ & (1u << s)) == 0) continue;
        const int sp_sh0 = spr_[s].hstart_shres;
        const int sp_sh1 = sp_sh0 + (spr_[s].width_px << spr_shift_);
        if (cck_sh1 > sp_sh0 && cck_sh0 < sp_sh1) {
          any_spr_in_cck = true;
          break;
        }
      }
      if (!any_spr_in_cck) spr_visible = false;
    }
    bool whole_cck_diw = !in_diw || (denise_h * 8 >= diw_hstart_shres_ && denise_h * 8 + 8 <= diw_hstop_shres_);
    spr_here = spr_visible;
    whole_cck = whole_cck_diw;
    if (!shift_active && !spr_visible && whole_cck_diw) {
      uint32_t fill = in_diw ? bg_color : border_rgb;
      for (int k = 0; k < frame_px_per_cck_; ++k) row0[x0 + k] = fill;
      if (row1) {
        for (int k = 0; k < frame_px_per_cck_; ++k) row1[x0 + k] = fill;
      }
      return;
    }
  }

  int count = shres_ ? 8 : (hires_ ? 4 : 2);
  int px_rep = frame_px_per_cck_ / count;

  // Plain bitplanes without a sprite: gather the colour numbers of all pixels at once.
  if (on_screen && !spr_here && whole_cck && !ham_ && !dual_ && !ehb_ && !(shres_ && !aga)) {
    uint64_t pixels = 0;  // one byte each, the first pixel in the lowest
    if (in_diw) {
      for (int p = 0; p < bpu_; ++p) {
        const int n = std::min(count, (p & 1) ? bpl_bits_pf2_ : bpl_bits_pf1_);
        if (n > 0) pixels |= kSpreadBits[bpl_shift_[p][0] & ((1u << n) - 1u)] << p;
      }
    }
    drop_shifted_bits(count);
    const uint32_t pal_mask = aga ? 0xFF : 0x1F;
    uint32_t* out0 = row0 + x0;
    uint32_t* out1 = row1 ? row1 + x0 : nullptr;
    for (int i = 0; i < count; ++i, pixels >>= 8) {
      const uint32_t pix = static_cast<uint32_t>(pixels & 0xFFu);
      const uint32_t rgb = pix ? pal[(pix ^ bplam_) & pal_mask] : in_diw ? bg_color : border_rgb;
      for (int k = 0; k < px_rep; ++k) *out0++ = rgb;
      if (out1) {
        for (int k = 0; k < px_rep; ++k) *out1++ = rgb;
      }
    }
    return;
  }

  bool spr_visible = on_screen && (active_spr_mask_ != 0) && (in_diw || !brdrblnk_);
  if (spr_visible) {
    bool any_spr_in_cck = false;
    const int cck_sh0 = denise_h * 8;
    const int cck_sh1 = cck_sh0 + 8;
    for (int s = 0; s < 8; ++s) {
      if ((active_spr_mask_ & (1u << s)) == 0) continue;
      const int sp_sh0 = spr_[s].hstart_shres;
      const int sp_sh1 = sp_sh0 + (spr_[s].width_px << spr_shift_);
      if (cck_sh1 > sp_sh0 && cck_sh0 < sp_sh1) {
        any_spr_in_cck = true;
        break;
      }
    }
    if (!any_spr_in_cck) spr_visible = false;
  }

  for (int i = 0; i < count; ++i) {
    int sx_shres = denise_h * 8 + i * (8 / count);
    bool px_in_diw = in_v && (sx_shres >= diw_hstart_shres_ && sx_shres < diw_hstop_shres_);
    int pix = 0;
    if (shift_active) {
      if (bpl_bits_pf1_ > 0) {
        for (int p = 0; p < bpu_; p += 2) {
          uint64_t s0 = bpl_shift_[p][0];
          pix |= static_cast<int>(s0 & 1u) << p;
          if (bpl_bits_pf1_ <= 64) {
            bpl_shift_[p][0] = s0 >> 1;
          } else {
            uint64_t s1 = bpl_shift_[p][1];
            uint64_t s2 = bpl_shift_[p][2];
            uint64_t s3 = bpl_shift_[p][3];
            uint64_t s4 = bpl_shift_[p][4];
            bpl_shift_[p][0] = (s0 >> 1) | ((s1 & 1u) << 63);
            bpl_shift_[p][1] = (s1 >> 1) | ((s2 & 1u) << 63);
            bpl_shift_[p][2] = (s2 >> 1) | ((s3 & 1u) << 63);
            bpl_shift_[p][3] = (s3 >> 1) | ((s4 & 1u) << 63);
            bpl_shift_[p][4] = s4 >> 1;
          }
        }
        --bpl_bits_pf1_;
      }
      if (bpl_bits_pf2_ > 0) {
        for (int p = 1; p < bpu_; p += 2) {
          uint64_t s0 = bpl_shift_[p][0];
          pix |= static_cast<int>(s0 & 1u) << p;
          if (bpl_bits_pf2_ <= 64) {
            bpl_shift_[p][0] = s0 >> 1;
          } else {
            uint64_t s1 = bpl_shift_[p][1];
            uint64_t s2 = bpl_shift_[p][2];
            uint64_t s3 = bpl_shift_[p][3];
            uint64_t s4 = bpl_shift_[p][4];
            bpl_shift_[p][0] = (s0 >> 1) | ((s1 & 1u) << 63);
            bpl_shift_[p][1] = (s1 >> 1) | ((s2 & 1u) << 63);
            bpl_shift_[p][2] = (s2 >> 1) | ((s3 & 1u) << 63);
            bpl_shift_[p][3] = (s3 >> 1) | ((s4 & 1u) << 63);
            bpl_shift_[p][4] = s4 >> 1;
          }
        }
        --bpl_bits_pf2_;
      }
      if (!px_in_diw) pix = 0;
    }

    uint32_t rgb = px_in_diw ? bg_color : border_rgb;
    bool pf_opaque = false;
    int pf_pri = pf2p_;

    if (px_in_diw) {
      if (shres_ && !aga) {
        if (dual_) {
          int pf1 = (pix & 1) | ((pix & 4) >> 1);
          int pf2 = ((pix & 2) >> 1) | ((pix & 8) >> 2);
          if (pf2pri_) {
            if (pf2) { rgb = pal[(8 + pf2) & 31]; pf_opaque = true; pf_pri = pf2p_; }
            else if (pf1) { rgb = pal[pf1 & 31]; pf_opaque = true; pf_pri = pf1p_; }
          } else {
            if (pf1) { rgb = pal[pf1 & 31]; pf_opaque = true; pf_pri = pf1p_; }
            else if (pf2) { rgb = pal[(8 + pf2) & 31]; pf_opaque = true; pf_pri = pf2p_; }
          }
        } else {
          rgb = pal[pix & 3];
          pf_opaque = (pix != 0);
        }
      } else if (ham_ && bpu_ >= 5) {
        if (aga && bpu_ >= 7) {
          // AGA HAM8: planes 1..2 (bits 0..1) are control, planes 3..8 (bits 2..7) are 6-bit data/index.
          int ctl = pix & 3;
          uint32_t data6 = static_cast<uint32_t>((pix >> 2) & 0x3F);
          if (ctl == 0) {
            ham24_hold_ = palette_rgb_[(data6 ^ bplam_) & 0xFFu];
          } else if (ctl == 1) {
            ham24_hold_ = (ham24_hold_ & 0xFFFF03u) | (data6 << 2);
          } else if (ctl == 2) {
            ham24_hold_ = (ham24_hold_ & 0x03FFFFu) | (data6 << 18);
          } else {
            ham24_hold_ = (ham24_hold_ & 0xFF03FFu) | (data6 << 10);
          }
          rgb = ham24_hold_;
        } else {
          int ctl = (pix >> 4) & 3;
          int data = pix & 0xF;
          if (ctl == 0) {
            ham_hold_ = r16(0x180 + data * 2) & 0x0FFFu;
            ham24_hold_ = palette_rgb_[(data ^ bplam_) & 0xFFu];
            rgb = ham24_hold_;
          } else {
            uint32_t c8 = static_cast<uint32_t>((data << 4) | data);
            if (ctl == 1) {
              ham_hold_ = static_cast<uint16_t>((ham_hold_ & 0xFF0u) | data);
              ham24_hold_ = (ham24_hold_ & 0xFFFF00u) | c8;
            } else if (ctl == 2) {
              ham_hold_ = static_cast<uint16_t>((ham_hold_ & 0x0FFu) | (data << 8));
              ham24_hold_ = (ham24_hold_ & 0x00FFFFu) | (c8 << 16);
            } else {
              ham_hold_ = static_cast<uint16_t>((ham_hold_ & 0xF0Fu) | (data << 4));
              ham24_hold_ = (ham24_hold_ & 0xFF00FFu) | (c8 << 8);
            }
            rgb = aga ? ham24_hold_ : color_to_rgb(ham_hold_);
          }
        }
        pf_opaque = (pix != 0);
      } else if (dual_) {
        int pf1 = (pix & 1) | ((pix & 4) >> 1) | ((pix & 16) >> 2) | ((pix & 64) >> 3);
        int pf2 = ((pix & 2) >> 1) | ((pix & 8) >> 2) | ((pix & 32) >> 3) | ((pix & 128) >> 4);
        int pf2_base = aga ? pf2_offset_ : 8;
        int pal_mask = aga ? 0xFF : 0x1F;
        if (pf2pri_) {
          if (pf2) { rgb = pal[((pf2_base + pf2) ^ bplam_) & pal_mask]; pf_opaque = true; pf_pri = pf2p_; }
          else if (pf1) { rgb = pal[(pf1 ^ bplam_) & pal_mask]; pf_opaque = true; pf_pri = pf1p_; }
        } else {
          if (pf1) { rgb = pal[(pf1 ^ bplam_) & pal_mask]; pf_opaque = true; pf_pri = pf1p_; }
          else if (pf2) { rgb = pal[((pf2_base + pf2) ^ bplam_) & pal_mask]; pf_opaque = true; pf_pri = pf2p_; }
        }
      } else if (ehb_ && (pix & 0x20)) {
        rgb = palette_ehb_[pix & 0x1F];
        pf_opaque = true;
      } else if (pix) {
        int pal_mask = aga ? 0xFF : 0x1F;
        rgb = pal[(pix ^ bplam_) & pal_mask];
        pf_opaque = true;
      }
    }

    if (!on_screen) continue;

    if (spr_visible) {
      bool spr_hit = false;
      for (int s = 0; s < 8; s += 2) {
        if ((active_spr_mask_ & (3u << s)) == 0) continue;
        auto paint = [&](Sprite& sp, int base_color, bool attached, Sprite* other) {
          if (!sp.active) return;
          int local = (sx_shres - sp.hstart_shres) >> spr_shift_;
          if (static_cast<unsigned>(local) >= static_cast<unsigned>(sp.width_px)) return;
          int bit = (sp.width_px - 1) - local;
          int c1 = static_cast<int>((sp.data64 >> bit) & 1u);
          int c2 = static_cast<int>((sp.datb64 >> bit) & 1u);
          int idx = (c2 << 1) | c1;
          if (attached && other && other->active) {
            int o1 = static_cast<int>((other->data64 >> bit) & 1u);
            int o2 = static_cast<int>((other->datb64 >> bit) & 1u);
            idx = (o2 << 3) | (o1 << 2) | idx;
          }
          if (idx) {
            if (pf_opaque) {
              w16(0x00E, static_cast<uint16_t>(r16(0x00E) | (1u << (s >> 1))));
            }
            if (!spr_hit && (!pf_opaque || (s >> 1) < pf_pri || pf_pri > 4)) {
              int pal_mask = aga ? 0xFF : 0x1F;
              rgb = pal[(base_color + idx) & pal_mask];
              spr_hit = true;
            }
          }
        };
        int even_base = (aga ? (esprm_ << 4) : 16) + (s >> 1) * 4;
        int odd_base = (aga ? (osprm_ << 4) : 16) + (s >> 1) * 4;
        if (spr_[s + 1].attach) {
          paint(spr_[s], aga ? (esprm_ << 4) : 16, true, &spr_[s + 1]);
        } else {
          paint(spr_[s], even_base, false, nullptr);
          paint(spr_[s + 1], odd_base, false, nullptr);
        }
      }
    }

    int px_base = x0 + i * px_rep;
    for (int k = 0; k < px_rep; ++k) {
      row0[px_base + k] = rgb;
      if (row1) row1[px_base + k] = rgb;
    }
  }
}

void Chipset::end_line() {
  m_.cia_a_tod();
}

void Chipset::audio_clock() {
  if (((dmacon & 0x0200u) == 0 || (dmacon & 0x000Fu) == 0) &&
      !(aud_[0].manual_active | aud_[1].manual_active | aud_[2].manual_active | aud_[3].manual_active)) {
    filter_y_ = 0;
    audio_acc_ = 0;
    audio_n_ = 0;
    if (++audio_div_ >= 80) {
      audio_div_ = 0;
      audio_frame_.push_back(0);
    }
    return;
  }
  bool any_active = false;
  int mix = 0;
  for (int i = 0; i < 4; ++i) {
    Audio& a = aud_[i];
    if (a.dma_on && (dmacon & 0x0200u) != 0 && (dmacon & (1u << i)) != 0) {
      any_active = true;
      if (a.per == 0) a.per = 124;
      if (a.period_cnt == 0) a.period_cnt = a.per;
      if (--a.period_cnt == 0) {
        a.period_cnt = a.per;
        if (a.byte_phase == 0) {
          if (a.words_left == 0) {
            a.words_left = a.llen ? a.llen : (a.len ? a.len : 65536u);
            a.ptr = a.lc & chip_mask_;
            intreq = static_cast<uint16_t>(intreq | (0x0080u << i));
          }
          if (a.words_left > 0) {
            a.cur = m_.chip_read16(a.ptr);
            a.ptr = (a.ptr + 2) & chip_mask_;
            --a.words_left;
          }
          a.sample = static_cast<int8_t>(a.cur >> 8);
          a.byte_phase = 1;
        } else {
          a.sample = static_cast<int8_t>(a.cur & 0xFF);
          a.byte_phase = 0;
        }
      }
      mix += static_cast<int>(a.sample) * static_cast<int>(a.vol);
    } else if (a.manual_active) {
      any_active = true;
      if (a.per == 0) a.per = 124;
      if (a.period_cnt == 0) a.period_cnt = a.per;
      if (--a.period_cnt == 0) {
        a.period_cnt = a.per;
        if (a.byte_phase == 0) {
          a.sample = static_cast<int8_t>(a.cur >> 8);
          a.byte_phase = 1;
        } else {
          a.sample = static_cast<int8_t>(a.cur & 0xFF);
          a.byte_phase = 0;
          a.manual_active = false;
          intreq = static_cast<uint16_t>(intreq | (0x0080u << i));
        }
      }
      mix += static_cast<int>(a.sample) * static_cast<int>(a.vol);
    }
  }
  if (!any_active) {
    filter_y_ = 0;
    audio_acc_ = 0;
    audio_n_ = 0;
    if (++audio_div_ >= 80) {
      audio_div_ = 0;
      audio_frame_.push_back(0);
    }
    return;
  }
  if (m_.audio_filter_enabled()) {
    filter_y_ += ((mix << 8) - filter_y_) >> 8;
    mix = filter_y_ >> 8;
  } else {
    filter_y_ += ((mix << 8) - filter_y_) >> 3;
    mix = filter_y_ >> 8;
  }
  audio_acc_ += mix;
  audio_n_++;
  if (++audio_div_ >= 80) {
    audio_div_ = 0;
    int s = mix;
    audio_acc_ = 0;
    audio_n_ = 0;
    if (s > 32767) s = 32767;
    if (s < -32768) s = -32768;
    audio_frame_.push_back(static_cast<int16_t>(s));
  }
}

void Chipset::disk_clock() {
  if (!dsk_dma_ || dsk_len_ <= 0) return;
  if ((dmacon & 0x0210) != 0x0210) return;
  int burst = 1;
  if (turbo_floppy) {
    if (dsk_delay_ > 0) {
      --dsk_delay_;
      return;
    }
    burst = 4;
  } else {
    if ((hpos % 11) != 0) return;
  }
  uint16_t sync_reg = r16(0x07E);
  for (int b = 0; b < burst && dsk_dma_ && dsk_len_ > 0; ++b) {
    uint16_t word = 0;
    if (!dsk_write_) {
      if (!m_.disk_dma_word(word, false)) return;
      if (word == sync_reg && sync_reg != 0) {
        intreq = static_cast<uint16_t>(intreq | 0x1000);  // DSKSYN
      }
      if (!dsk_synced_) {
        if (word == sync_reg || sync_reg == 0) {
          dsk_synced_ = true;
          if (sync_reg != 0) continue;  // First sync word starts sync; DMA begins on next word
        } else {
          continue;
        }
      }
      m_.chip_write16(dsk_pt_, word);
    } else {
      word = m_.chip_read16(dsk_pt_);
      if (!m_.disk_dma_word(word, true)) return;
    }
    dsk_pt_ += 2;
    if (--dsk_len_ <= 0) {
      dsk_dma_ = false;
      dsk_sync_writes_ = 0;
      intreq = static_cast<uint16_t>(intreq | 0x0002);
      w16(0x024, static_cast<uint16_t>(r16(0x024) & 0x3FFF));
      break;
    }
  }
  w16(0x020, static_cast<uint16_t>(dsk_pt_ >> 16));
  w16(0x022, static_cast<uint16_t>(dsk_pt_));
}

void Chipset::color_clock() {
  if (ser_busy_ > 0) {
    if (--ser_busy_ == 0) {
      intreq = static_cast<uint16_t>(intreq | 0x0001u);  // TBE (Serial Transmit Buffer Empty)
    }
  }
  if (hpos == 0 && (intreq & 0x0800u) == 0 && m_.serial_rx_available()) {
    uint8_t rx = 0;
    if (m_.serial_rx_pop(rx)) {
      w16(0x018, static_cast<uint16_t>(0x0100u | rx));
      intreq = static_cast<uint16_t>(intreq | 0x0800u);  // RBF (Serial Receive Buffer Full)
    }
  }
  if (hpos >= hbstrt_cck_ && line_vpos_ != vpos) {
    start_hblank();
  }
  bool cop_used = copper_step();
  fetch_bitplanes_if_due();
  if (blitter_ccks_left_ > 0 && (dmacon & 0x0240) == 0x0240) {
    bool slot_free = !cop_used && hpos >= 4;
    if (slot_free && in_bpl_fetch_window()) {
      int phase = (hpos - ddf_strt_) & (ddf_period_ - 1);
      if (phase < dma_bpu_) slot_free = false;
    }
    if (slot_free) {
      if (--blitter_ccks_left_ <= 0) {
        blitter_ccks_left_ = 0;
        blitter_busy = false;
        intreq = static_cast<uint16_t>(intreq | 0x0040);
      }
    }
  }
  render_pixels_for_clock();
  audio_clock();
  if (dsk_dma_) disk_clock();
  if (++hpos >= htotal_ccks_) {
    hpos = 0;
    end_line();
    int vmax = frame_lines();
    if (++vpos >= vmax) {
      if (bpl_need_mod_mask_ != 0) {
        apply_bpl_modulo(bpl_need_mod_mask_);
        bpl_need_mod_mask_ = 0;
      }
      vpos = 0;
      if (lace_ || seen_lace_) {
        long_frame = !long_frame;
      }
      frame++;
      for (int i = 0; i < 8; ++i) {
        spr_[i].armed = false;
        spr_[i].active = false;
      }
      active_spr_mask_ = 0;
      intreq = static_cast<uint16_t>(intreq | 0x0020);  // VERTB
      if ((dmacon & 0x0280) == 0x0280) {
        cop_pc_ = ((static_cast<uint32_t>(r16(0x080)) << 16) | r16(0x082)) & chip_mask_;
        cop_wait_ = false;
        cop_halted_ = false;
        cop_skip_ = false;
        cop_fetch_phase_ = 0;
      }
      m_.end_of_frame();
    }
  }
}

void Chipset::end_of_frame_audio(std::vector<int16_t>& pcm) {
  pcm.swap(audio_frame_);
  audio_frame_.clear();
  if (audio_frame_.capacity() < 1024) audio_frame_.reserve(1024);
}

void Chipset::set_key(uint8_t raw, bool down) {
  m_.queue_key(static_cast<uint8_t>(raw | (down ? 0 : 0x80)));
}

}  // namespace a500
