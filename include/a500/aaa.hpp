#pragma once

#include <cstdint>
#include <vector>

namespace a500 {

class Machine;

// Commodore AAA / Nyx chipset: Andrea, Linda, Monica, Mary.
// ECS-compatible $DFF000 word registers stay on the classic Chipset.
// AAA longword registers occupy $DFF200-$DFF7FC and the 256-entry CLUT
// occupies $DFF800-$DFFFFC, matching Haynie/Redfield public notes.
class AaaChipset {
 public:
  explicit AaaChipset(Machine& m);

  void reset();
  bool handles(uint32_t off12) const;
  uint16_t read16(uint32_t off12);
  void write16(uint32_t off12, uint16_t value);
  uint32_t read32(uint32_t off12);
  void write32(uint32_t off12, uint32_t value);

  void color_clock();
  void end_of_frame();
  void mix_audio(std::vector<int16_t>& pcm);

  bool display_active() const { return display_active_; }
  int fb_width() const { return fb_w_; }
  int fb_height() const { return fb_h_; }
  const uint32_t* framebuffer() const { return fb_.data(); }

  uint16_t andrea_id() const { return 0x2400; }  // interpreted AAA Andrea PAL id
  uint16_t monica_id() const { return 0x0AAA; }

  // Mary audio / disk extras & AAA ScreenMode registration state
  bool mary_audio_enabled() const { return mary_audio_; }
  void set_mary_audio(bool on) { mary_audio_ = on; }
  bool screenmodes_registered() const { return screenmodes_registered_; }

 private:
  Machine& m_;
  uint32_t lreg_[384]{};
  uint32_t clut_[256]{};
  uint32_t bpl_pt_[16]{};
  uint32_t spr_pt_[8]{};
  uint16_t aud_ctl_[8]{};
  uint32_t aud_lc_[8]{};
  uint32_t aud_pt_[8]{};
  uint16_t aud_len_[8]{};
  uint16_t aud_per_[8]{};
  uint16_t aud_vol_[8]{};
  int aud_cnt_[8]{};
  int16_t aud_sample_[8]{};
  bool mary_audio_ = true;
  bool screenmodes_registered_ = false;
  bool display_active_ = false;
  // 0=compat bitplanes, 1=HAM10, 2=half-chunky, 3=chunky16, 4=hybrid24, 5=packlut, 6=packhy,
  // 7=planar 1-8 with the classic palette and sprite 0 (the native screen modes)
  int mode_ = 0;
  int planes_ = 0;
  int fb_w_ = 640;
  int fb_h_ = 480;
  int hpos_ = 0;
  int vpos_ = 0;
  std::vector<uint32_t> fb_;
  std::vector<uint32_t> linda_[2];
  int linda_front_ = 0;
  int ptr_hot_x_ = 0;  // pointer image offset from the mouse position
  int ptr_hot_y_ = 0;
  uint32_t ptr_last_pos_ = 0;
  int ptr_still_frames_ = 0;

  uint32_t clut_rgb(int idx) const;
  void decode_mode();
  void render_line(int y);
  void render_planar_frame();
  void draw_pointer();
  void fetch_linda_line(int y, std::vector<uint32_t>& dst);
  uint8_t chip_read8(uint32_t addr) const;
  uint16_t chip_read16(uint32_t addr) const;
  uint32_t chip_read32(uint32_t addr) const;
};

}  // namespace a500
