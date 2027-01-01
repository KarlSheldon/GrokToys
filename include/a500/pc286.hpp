#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace a500 {

// GVP PC286 mini-slot: a 16-bit real-mode core with the 286 LMSW entry to
// protected mode, 512 KB of RAM, a teletype BIOS and a CGA text page.
// The instruction set is the part the built-in BIOS and a one-line prompt use.
class Pc286 {
 public:
  Pc286();
  void reset();
  void step();
  void run(int steps);
  void push_key(uint8_t ascii);

  bool halted() const { return halted_; }
  bool protected_mode() const { return pe_; }
  const uint8_t* text() const { return text_.data(); }
  static constexpr int COLS = 80;
  static constexpr int ROWS = 25;

 private:
  uint8_t read(uint32_t phys);
  void write(uint32_t phys, uint8_t v);
  uint8_t fetch();
  void teletype(uint8_t ch);
  void int10();
  void int16();

  std::vector<uint8_t> ram_;
  std::vector<uint8_t> bios_;
  std::vector<uint8_t> text_;
  uint8_t keys_[16]{};
  int key_n_ = 0;
  uint16_t ax_ = 0, ip_ = 0, cs_ = 0;
  int cursor_ = 0;
  bool pe_ = false;
  bool halted_ = false;
};

// Render the text page to an RGB buffer (8x16 cells) for a screenshot.
void render_pc_text(const uint8_t* text, int cols, int rows, std::vector<uint8_t>& rgb, int& w, int& h);

}  // namespace a500
