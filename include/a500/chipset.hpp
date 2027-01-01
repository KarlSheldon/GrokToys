#pragma once

#include <cstdint>
#include <functional>
#include <vector>

namespace a500 {

class Machine;

// OCS / ECS Agnus / Denise / Paula register file, copper, blitter, bitplanes,
// sprites, audio, floppy DMA, and Agnus chip-bus DMA contention model.
class Chipset {
 public:
  explicit Chipset(Machine& m);

  void reset();
  void write(uint32_t offset, uint16_t value);
  uint16_t read(uint32_t offset);
  void color_clock();  // one 280 ns PAL colour clock
  void end_of_frame_audio(std::vector<int16_t>& pcm);

  // Returns how many PAL colour clocks Agnus holds off a CPU chip-bus access
  // at the current (vpos, hpos) due to Bitplane, Blitter (BLITHOG / shared),
  // Copper, Refresh, Disk, Audio, or Sprite DMA contention.
  int cpu_chip_wait_ccks() const;

  const uint32_t* framebuffer() const { return fb_.data(); }
  uint32_t* framebuffer() { return fb_.data(); }
  static constexpr int FB_W = 640;
  static constexpr int FB_H = 312;
  static constexpr int MAX_FB_W = 1600;
  static constexpr int MAX_FB_H = 1280;

  int fb_width() const { return fb_w_; }
  int fb_height() const { return fb_h_; }
  int line_ccks() const { return htotal_ccks_; }
  int frame_lines() const;
  int remaining_frame_ccks() const;

  int hpos = 0;
  int vpos = 0;
  int frame = 0;
  bool long_frame = true;
  bool ecs = false;
  bool aga = false;
  bool aaa = false;
  bool ntsc = false;
  bool amber_flicker_fixer = false;
  bool turbo_floppy = false;
  bool no_ehb = false;  // MOS 8362R5 early A1000 OCS Denise (lacks Extra Half-Brite)
  uint8_t agnus_id_override = 0xFF;     // 0xFF = Auto from ecs/aga/ntsc, or explicit VPOSR[14:8] ID ($00,$10,$20,$30,$21,$31,$22,$32,$23,$33)
  uint16_t denise_id_override = 0x0000; // 0x0000 = Auto from ecs/aga, or explicit $DFF07C ($FFFF, $FFEC, $FFFC, $00F8)
  int paula_rev = 0;                    // 0 = Auto, 1 = MOS 8364R4, 2 = CSG 8364R7 DIP, 3 = CSG 8364R7 PLCC, 4 = Apollo SAGA Paula

  bool is_pal() const;
  void set_ntsc(bool on);
  double audio_sample_rate() const { return is_pal() ? (3546895.0 / 80.0) : (3579545.0 / 80.0); }

  uint16_t dmacon = 0;
  uint16_t intena = 0;
  uint16_t intreq = 0;
  uint16_t adkcon = 0;
  bool blitter_busy = false;
  bool blitter_zero = true;

  // Level-sensitive interrupt contributors outside INTREQ's latch.
  bool cia_a_irq = false;
  bool cia_b_irq = false;
  bool gvp_irq = false;
  bool hidden = false;  // another chip has the monitor, so the picture is not needed

  int interrupt_level() const;
  uint32_t palette_rgb(int idx) const { return (idx >= 0 && idx < 256) ? palette_rgb_[idx] : 0; }
  uint8_t bplam() const { return bplam_; }
  int bpl_fetch_words() const { return bpl_fetch_words_; }
  uint16_t custom_reg16(int off) const { return r_[(off & 0x1FE) >> 1]; }
  uint32_t cop1lc() const { return ((static_cast<uint32_t>(r_[0x080 >> 1]) << 16) | r_[0x082 >> 1]) & chip_mask_; }
  uint32_t cop2lc() const { return ((static_cast<uint32_t>(r_[0x084 >> 1]) << 16) | r_[0x086 >> 1]) & chip_mask_; }
  uint32_t cop_pc() const { return cop_pc_; }

  // The mouse pointer (sprite 0) as the copper list set it up for this frame,
  // for a display chip that scans the same screen out at another size.
  struct PointerImage {
    int w = 0, h = 0;              // in sprite pixels; 0 when there is no pointer
    int shres_per_px = 4;          // width of one sprite pixel
    int screen_shres_per_px = 2;   // width of one bitplane pixel
    int lines_per_row = 1;         // screen rows covered by one sprite row
    int x = 0, y = 0;              // from the top left of the display window, in screen pixels
    uint32_t data = 0;             // Chip RAM address of the first image row
    int words = 1;                 // words per plane in a row
    uint32_t colour[4]{};
  };
  PointerImage pointer_image() const;

  void set_key(uint8_t raw, bool down);

 private:
  Machine& m_;
  uint16_t r_[256]{};

  // Cached decoded display / bitplane / palette state (updated on register writes).
  uint32_t palette_rgb_[256]{};
  uint32_t palette_ehb_[32]{};
  uint32_t palette_shres_[32]{};
  uint32_t bpl_pt_[8]{};
  int bpu_ = 0;
  int dma_bpu_ = 0;
  int pal_bank_ = 0;
  bool pal_loct_ = false;
  int pf2_offset_ = 8;
  uint8_t bplam_ = 0;
  int esprm_ = 1;
  int osprm_ = 1;
  int bpl_fetch_words_ = 1;
  int spr_fetch_words_ = 1;
  bool hires_ = false;
  bool shres_ = false;
  bool lace_ = false;
  bool ham_ = false;
  bool dual_ = false;
  bool ehb_ = false;
  bool pf2pri_ = false;
  bool brdrblnk_ = false;
  int spr_shift_ = 2;
  int pf1p_ = 4;
  int pf2p_ = 4;
  int pf1_delay_ = 0;
  int pf2_delay_ = 0;
  int diw_vstart_ = 0;
  int diw_vstop_ = 0;
  int diw_hstart_ = 0;
  int diw_hstop_ = 0;
  int diw_hstart_shres_ = 0;
  int diw_hstop_shres_ = 0;
  int ddf_strt_ = 0;
  int ddf_stop_ = 0;
  int ddf_period_ = 8;
  int ddf_max_words_ = 0;
  int ddf_eff_start_ = 0;
  int ddf_fetch_stop_ = 0;
  int ddf_eff_stop_ = 0;
  bool varbeam_ = false;
  int htotal_ccks_ = 227;
  int vtotal_short_ = 312;
  int vtotal_long_ = 313;
  int hbstrt_cck_ = 15;
  int hbstop_cck_ = 47;
  int vbstrt_ = 0;
  int vbstop_ = 20;

  // Frame-latched raster geometry and scanline tracking
  int fb_w_ = 704;
  int fb_h_ = 292;
  int frame_px_per_cck_ = 4;
  bool frame_laced_ = false;
  bool seen_shres_ = false;
  bool seen_lace_ = false;
  bool frame_latched_ = false;
  bool field_long_ = true;
  int frame_h_start_ = 56;
  int frame_h_ccks_ = 176;
  int frame_v_start_ = 20;
  int frame_v_lines_ = 292;
  int line_vpos_ = 0;
  uint16_t ham_hold_ = 0;
  uint32_t ham24_hold_ = 0;
  uint8_t active_spr_mask_ = 0;
  uint16_t ersy_vhpos_ = 0;  // beam position when BPLCON0 ERSY was switched on
  uint32_t spr0_list_ = 0;  // SPR0PT as last written, before sprite DMA advances it

  // Copper state
  uint32_t cop_pc_ = 0;
  uint32_t chip_mask_ = 0x1FFFFEu;  // for the copper and audio pointers: 2 MB, 16 MB with AAA
  bool cop_wait_ = true;
  bool cop_halted_ = false;
  uint16_t cop_wait_pos_ = 0;
  uint16_t cop_wait_mask_ = 0;
  bool cop_skip_ = false;
  uint8_t cop_fetch_phase_ = 0;

  // Blitter DMA cycle accounting
  int blitter_ccks_left_ = 0;
  bool blit_has_free_slot_ = false;

  struct Sprite {
    uint32_t ptr = 0;
    int vstart = 0, vstop = 0, hstart_shres = 0;
    bool scan_double = false;
    uint16_t data = 0, datb = 0;
    uint64_t data64 = 0, datb64 = 0;
    int width_px = 16;
    bool armed = false;
    bool active = false;
    bool attach = false;
  } spr_[8];

  struct Audio {
    uint32_t ptr = 0;
    uint32_t lc = 0;  // AUDxLC, the loop point. DMA does not move it.
    uint16_t len = 0, per = 0, vol = 0;
    uint16_t llen = 0;
    uint32_t words_left = 0;
    uint16_t period_cnt = 0;
    uint16_t cur = 0;
    int byte_phase = 0;
    int8_t sample = 0;
    bool dma_on = false;
    bool manual_active = false;
  } aud_[4];

  std::vector<uint32_t> fb_;
  int ser_busy_ = 0;
  int audio_acc_ = 0;
  int audio_n_ = 0;
  int filter_y_ = 0;
  int audio_div_ = 0;
  std::vector<int16_t> audio_frame_;

  uint64_t bpl_shift_[8][5]{};
  int bpl_bits_pf1_ = 0;
  int bpl_bits_pf2_ = 0;
  uint16_t bpl_words_fetched_ = 0;
  uint8_t bpl_need_mod_mask_ = 0;

  // Floppy DMA
  uint32_t dsk_pt_ = 0;
  int dsk_len_ = 0;
  int dsk_delay_ = 0;
  int dsk_sync_writes_ = 0;
  bool dsk_dma_ = false;
  bool dsk_write_ = false;
  bool dsk_synced_ = true;

  void w16(int off, uint16_t v) { r_[(off & 0x1FE) >> 1] = v; }
  uint16_t r16(int off) const { return r_[(off & 0x1FE) >> 1]; }
  void update_display_cache();
  void latch_frame_geometry(bool clear_on_resize);
  void upgrade_frame_to_shres();
  void upgrade_frame_to_laced();
  void load_bpl_shifters();
  void apply_bpl_modulo(uint8_t mask);
  void start_hblank();
  void decode_sprite_posctl(int sp);
  void setclr(uint16_t& reg, uint16_t value, uint16_t writable);
  bool copper_step();
  bool copper_match() const;
  bool in_bpl_fetch_window() const;
  bool bpl_steals_all_slots() const;
  void render_pixels_for_clock();
  void drop_shifted_bits(int count);
  bool clxdat_read_ = false;  // a program wants the collisions, which come from drawing
  void end_line();
  void blit();
  uint16_t blit_minterm(uint16_t a, uint16_t b, uint16_t c) const;
  void poke_custom(uint16_t off, uint16_t value);
  static uint32_t color_to_rgb(uint16_t c);
  static uint32_t shres_color_to_rgb(uint16_t c);
  void fetch_bitplanes_if_due();
  void audio_clock();
  void disk_clock();
  void latch_interrupts();
};

}  // namespace a500
