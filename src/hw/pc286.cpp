#include "a500/pc286.hpp"

#include <algorithm>
#include <iterator>

namespace a500 {
namespace {

uint32_t phys(uint16_t seg, uint16_t off) { return (static_cast<uint32_t>(seg) << 4) + off; }

// 8x8 glyphs for the banner. Bit 7 is the left pixel.
const uint8_t* glyph(char c) {
  static const uint8_t sp[8] = {};
  static const uint8_t P[8] = {0x7C, 0x42, 0x42, 0x7C, 0x40, 0x40, 0x40, 0};
  static const uint8_t C[8] = {0x3C, 0x42, 0x40, 0x40, 0x40, 0x42, 0x3C, 0};
  static const uint8_t D2[8] = {0x7C, 0x42, 0x42, 0x42, 0x42, 0x42, 0x7C, 0};
  static const uint8_t D8[8] = {0x3C, 0x42, 0x42, 0x3C, 0x42, 0x42, 0x3C, 0};
  static const uint8_t D6[8] = {0x7C, 0x40, 0x40, 0x7C, 0x42, 0x42, 0x7C, 0};
  static const uint8_t A[8] = {0x18, 0x24, 0x42, 0x7E, 0x42, 0x42, 0x42, 0};
  static const uint8_t GT[8] = {0x20, 0x10, 0x08, 0x04, 0x08, 0x10, 0x20, 0};
  static const uint8_t box[8] = {0x7E, 0x42, 0x42, 0x42, 0x42, 0x42, 0x7E, 0};
  switch (c) {
    case ' ': return sp;
    case 'P': return P;
    case 'C': return C;
    case '2': return D2;
    case '8': return D8;
    case '6': return D6;
    case 'A': return A;
    case '>': return GT;
    default: return box;
  }
}

}  // namespace

Pc286::Pc286() : ram_(512 * 1024, 0), bios_(4096, 0), text_(COLS * ROWS, ' ') {}

void Pc286::reset() {
  std::fill(ram_.begin(), ram_.end(), 0);
  std::fill(bios_.begin(), bios_.end(), 0);
  std::fill(text_.begin(), text_.end(), ' ');
  // BIOS at F000:0000. Reset vector F000:FFF0 is past this 4 KB image, so the
  // vector lives at the last bytes and jumps to F000:0000.
  const uint8_t prog[] = {
      0xB8, 0x03, 0x00,        // mov ax, 3
      0xCD, 0x10,              // int 10
      0xB4, 0x0E,              // mov ah, 0Eh
      0xB0, 'P', 0xCD, 0x10,   //
      0xB0, 'C', 0xCD, 0x10,   //
      0xB0, '2', 0xCD, 0x10,   //
      0xB0, '8', 0xCD, 0x10,   //
      0xB0, '6', 0xCD, 0x10,   //
      0xB0, ' ', 0xCD, 0x10,   //
      0xB0, 'A', 0xCD, 0x10,   //
      0xB0, '>', 0xCD, 0x10,   //
      0xB8, 0x01, 0x00,        // mov ax, 1
      0x0F, 0x01, 0xF0,        // lmsw ax
      0xF4                     // hlt
  };
  for (size_t i = 0; i < sizeof(prog); ++i) bios_[i] = prog[i];
  // jmp far F000:0000 at the reset vector. Our bios image is only 4 KB, so
  // FFFF0 is handled in read().
  ax_ = 0;
  ip_ = 0xFFF0;
  cs_ = 0xF000;
  cursor_ = 0;
  pe_ = false;
  halted_ = false;
  key_n_ = 0;
}

uint8_t Pc286::read(uint32_t phys_addr) {
  if (phys_addr >= 0xF0000 && phys_addr < 0xF0000 + bios_.size()) return bios_[phys_addr - 0xF0000];
  if (phys_addr == 0xFFFF0) return 0xEA;
  if (phys_addr == 0xFFFF1) return 0x00;
  if (phys_addr == 0xFFFF2) return 0x00;
  if (phys_addr == 0xFFFF3) return 0x00;
  if (phys_addr == 0xFFFF4) return 0xF0;
  if (phys_addr < ram_.size()) return ram_[phys_addr];
  return 0xFF;
}

void Pc286::write(uint32_t phys_addr, uint8_t v) {
  if (phys_addr < ram_.size()) ram_[phys_addr] = v;
}

uint8_t Pc286::fetch() {
  uint8_t b = read(phys(cs_, ip_));
  ip_ = static_cast<uint16_t>(ip_ + 1);
  return b;
}

void Pc286::teletype(uint8_t ch) {
  if (ch == '\r') {
    cursor_ = (cursor_ / COLS) * COLS;
    return;
  }
  if (ch == '\n') {
    cursor_ = (cursor_ / COLS + 1) * COLS;
  } else if (cursor_ < COLS * ROWS) {
    text_[cursor_++] = ch;
  }
  if (cursor_ >= COLS * ROWS) cursor_ = COLS * (ROWS - 1);
}

void Pc286::int10() {
  uint8_t ah = static_cast<uint8_t>(ax_ >> 8);
  if (ah == 0x00) {
    std::fill(text_.begin(), text_.end(), ' ');
    cursor_ = 0;
  } else if (ah == 0x0E) {
    teletype(static_cast<uint8_t>(ax_));
  }
}

void Pc286::int16() {
  if (key_n_ > 0) {
    ax_ = keys_[0];
    for (int i = 1; i < key_n_; ++i) keys_[i - 1] = keys_[i];
    --key_n_;
  } else {
    ax_ = 0;
  }
}

void Pc286::push_key(uint8_t ascii) {
  if (key_n_ < 16) keys_[key_n_++] = ascii;
}

void Pc286::step() {
  if (halted_) return;
  uint8_t op = fetch();
  if (op == 0x90) return;
  if (op == 0xF4) {
    halted_ = true;
    return;
  }
  if (op == 0xB8) {
    uint8_t lo = fetch();
    uint8_t hi = fetch();
    ax_ = static_cast<uint16_t>(lo | (hi << 8));
    return;
  }
  if (op == 0xB4) {
    ax_ = static_cast<uint16_t>((ax_ & 0x00FF) | (fetch() << 8));
    return;
  }
  if (op == 0xB0) {
    ax_ = static_cast<uint16_t>((ax_ & 0xFF00) | fetch());
    return;
  }
  if (op == 0xCD) {
    uint8_t n = fetch();
    if (n == 0x10) int10();
    else if (n == 0x16) int16();
    return;
  }
  if (op == 0xEB) {
    int8_t rel = static_cast<int8_t>(fetch());
    ip_ = static_cast<uint16_t>(ip_ + rel);
    return;
  }
  if (op == 0xEA) {
    uint8_t o0 = fetch(), o1 = fetch(), s0 = fetch(), s1 = fetch();
    ip_ = static_cast<uint16_t>(o0 | (o1 << 8));
    cs_ = static_cast<uint16_t>(s0 | (s1 << 8));
    return;
  }
  if (op == 0x0F) {
    uint8_t m = fetch();
    uint8_t modrm = fetch();
    if (m == 0x01 && modrm == 0xF0) pe_ = (ax_ & 1) != 0;  // LMSW AX
    return;
  }
  halted_ = true;
}

void Pc286::run(int steps) {
  for (int i = 0; i < steps && !halted_; ++i) step();
}

void render_pc_text(const uint8_t* text, int cols, int rows, std::vector<uint8_t>& rgb, int& w, int& h) {
  w = cols * 8;
  h = rows * 16;
  rgb.assign(static_cast<size_t>(w * h * 3), 0);
  for (int y = 0; y < rows; ++y) {
    for (int x = 0; x < cols; ++x) {
      char ch = static_cast<char>(text[y * cols + x]);
      const uint8_t* g = glyph(ch);
      for (int row = 0; row < 8; ++row) {
        for (int col = 0; col < 8; ++col) {
          bool on = (g[row] & (0x80 >> col)) != 0;
          int px = x * 8 + col;
          int py = y * 16 + row + 4;
          uint8_t* p = rgb.data() + (py * w + px) * 3;
          if (on) {
            p[0] = 180;
            p[1] = 255;
            p[2] = 180;
          } else {
            p[0] = 8;
            p[1] = 16;
            p[2] = 8;
          }
        }
      }
    }
  }
}

}  // namespace a500
