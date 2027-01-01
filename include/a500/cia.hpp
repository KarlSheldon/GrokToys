#pragma once

#include <cstdint>

namespace a500 {

// MOS 8520 Complex Interface Adapter, as documented in the 8520 datasheet
// and the Amiga Hardware Reference Manual. One instance is CIA-A, one is CIA-B.
class Cia {
 public:
  void reset();
  void advance_eclocks(int eclocks);
  void tod_tick();

  uint8_t read(int reg);
  void write(int reg, uint8_t value);

  // External pin levels for port A inputs (1 = high). Bits follow PRA.
  uint8_t pa_input = 0xFF;
  uint8_t pb_input = 0xFF;

  bool irq_line() const { return irq_; }

  uint8_t pra() const { return pra_; }
  uint8_t ddra() const { return ddra_; }
  uint8_t prb() const { return prb_; }
  uint8_t ddrb() const { return ddrb_; }
  uint8_t sdr() const { return sdr_; }
  uint8_t cra() const { return cra_; }

  // Keyboard / serial: place a byte and raise the SP interrupt.
  void receive_serial(uint8_t byte);
  bool consume_kbd_ack();

  // Centronics /ACK is wired to the FLAG pin. A falling edge latches ICR bit 4
  // (8520 datasheet, FLAG). The Amiga parallel /STROBE is the PC pin, which the
  // 8520 pulses for one cycle after a Port B access. We pulse PC on a Port B
  // write — that is the printer driver's data strobe (HRM parallel port).
  void flag_falling();
  bool consume_pc_strobe();
  // Pin levels actually on port B: output latch where DDR is 1, else the input.
  uint8_t port_b_pins() const;

 private:
  void underflow(bool timer_a);
  void recalc_irq();

  uint8_t pra_ = 0;
  uint8_t prb_ = 0;
  uint8_t ddra_ = 0;
  uint8_t ddrb_ = 0;
  uint16_t ta_latch_ = 0xFFFF;
  uint16_t tb_latch_ = 0xFFFF;
  uint16_t ta_ = 0xFFFF;
  uint16_t tb_ = 0xFFFF;
  uint8_t tod_low_ = 0, tod_mid_ = 0, tod_high_ = 0;
  uint8_t alm_low_ = 0, alm_mid_ = 0, alm_high_ = 0;
  uint8_t sdr_ = 0;
  uint8_t icr_mask_ = 0;
  uint8_t icr_data_ = 0;
  uint8_t cra_ = 0;
  uint8_t crb_ = 0;
  bool irq_ = false;
  bool tod_latch_ = false;
  uint8_t tod_latch_l_ = 0, tod_latch_m_ = 0, tod_latch_h_ = 0;
  bool tod_write_armed_ = false;
  bool pc_strobe_ = false;
  bool kbd_ack_ = false;
  int sp_out_e_ = 0;
};

}  // namespace a500
