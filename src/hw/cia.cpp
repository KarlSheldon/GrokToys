#include "a500/cia.hpp"

namespace a500 {

void Cia::reset() {
  pra_ = prb_ = ddra_ = ddrb_ = 0;
  ta_latch_ = tb_latch_ = ta_ = tb_ = 0xFFFF;
  tod_low_ = tod_mid_ = tod_high_ = 0;
  alm_low_ = alm_mid_ = alm_high_ = 0;
  sdr_ = 0;
  icr_mask_ = icr_data_ = 0;
  cra_ = crb_ = 0;
  irq_ = false;
  tod_latch_ = false;
  tod_write_armed_ = false;
  pc_strobe_ = false;
  kbd_ack_ = false;
  sp_out_e_ = 0;
}

void Cia::tod_tick() {
  if (tod_write_armed_) return;
  if (++tod_low_ == 0) {
    if (++tod_mid_ == 0) {
      ++tod_high_;
    }
  }
  if (tod_low_ == alm_low_ && tod_mid_ == alm_mid_ && tod_high_ == alm_high_) {
    icr_data_ = static_cast<uint8_t>(icr_data_ | 0x04);
    recalc_irq();
  }
}

void Cia::recalc_irq() {
  irq_ = (icr_data_ & icr_mask_ & 0x1F) != 0;
}

void Cia::underflow(bool timer_a) {
  icr_data_ = static_cast<uint8_t>(icr_data_ | (timer_a ? 0x01 : 0x02));
  recalc_irq();
  if (timer_a) {
    ta_ = ta_latch_;
    if (cra_ & 0x08) cra_ &= static_cast<uint8_t>(~0x01);  // one-shot
    // Timer B counts timer A underflows when INMODE is 01 or 11.
    int inmode = (crb_ >> 5) & 3;
    if ((crb_ & 1) && (inmode == 1 || inmode == 3)) {
      if (tb_ == 0) {
        tb_ = tb_latch_;
        underflow(false);
      } else {
        --tb_;
      }
    }
  } else {
    tb_ = tb_latch_;
    if (crb_ & 0x08) crb_ &= static_cast<uint8_t>(~0x01);
  }
}

void Cia::advance_eclocks(int eclocks) {
  if (eclocks <= 0) return;
  if (sp_out_e_ > 0) {
    sp_out_e_ -= eclocks;
    if (sp_out_e_ <= 0) {
      sp_out_e_ = 0;
      icr_data_ = static_cast<uint8_t>(icr_data_ | 0x08);
      recalc_irq();
    }
  }
  int inmode = (crb_ >> 5) & 3;
  bool run_a = (cra_ & 0x01) != 0;
  bool run_b = (crb_ & 0x01) != 0 && inmode == 0;
  if (!run_a && !run_b) return;
  if (run_a && !run_b && ((crb_ & 0x01) == 0 || (inmode != 1 && inmode != 3)) && ta_ >= eclocks) {
    ta_ = static_cast<uint16_t>(ta_ - eclocks);
    return;
  }
  if (!run_a && run_b && tb_ >= eclocks) {
    tb_ = static_cast<uint16_t>(tb_ - eclocks);
    return;
  }
  if (run_a && run_b && ta_ >= eclocks && tb_ >= eclocks) {
    ta_ = static_cast<uint16_t>(ta_ - eclocks);
    tb_ = static_cast<uint16_t>(tb_ - eclocks);
    return;
  }
  for (int i = 0; i < eclocks; ++i) {
    if (cra_ & 0x01) {
      if (ta_ == 0) {
        underflow(true);
      } else {
        --ta_;
      }
    }
    inmode = (crb_ >> 5) & 3;
    if ((crb_ & 0x01) && inmode == 0) {
      if (tb_ == 0) underflow(false);
      else --tb_;
    }
  }
}

uint8_t Cia::read(int reg) {
  switch (reg & 0xF) {
    case 0: {
      uint8_t v = (pra_ & ddra_) | (pa_input & static_cast<uint8_t>(~ddra_));
      return v;
    }
    case 1:
      return (prb_ & ddrb_) | (pb_input & static_cast<uint8_t>(~ddrb_));
    case 2: return ddra_;
    case 3: return ddrb_;
    case 4: return static_cast<uint8_t>(ta_);
    case 5: return static_cast<uint8_t>(ta_ >> 8);
    case 6: return static_cast<uint8_t>(tb_);
    case 7: return static_cast<uint8_t>(tb_ >> 8);
    case 8: {
      uint8_t v = tod_latch_ ? tod_latch_l_ : tod_low_;
      tod_latch_ = false;
      return v;
    }
    case 9: return tod_latch_ ? tod_latch_m_ : tod_mid_;
    case 10:
      if (tod_latch_) return tod_latch_h_;
      tod_latch_ = true;
      tod_latch_l_ = tod_low_;
      tod_latch_m_ = tod_mid_;
      tod_latch_h_ = tod_high_;
      return tod_high_;
    case 12: return sdr_;
    case 13: {
      uint8_t v = icr_data_;
      if (irq_) v |= 0x80;
      icr_data_ = 0;
      irq_ = false;
      return v;
    }
    case 14: return cra_ & static_cast<uint8_t>(~0x10);
    case 15: return crb_ & static_cast<uint8_t>(~0x10);
    default: return 0;
  }
}

void Cia::write(int reg, uint8_t value) {
  switch (reg & 0xF) {
    case 0: pra_ = value; break;
    case 1:
      prb_ = value;
      // PC (/STROBE) pulses after a Port B write. Reads do not, so polling
      // the data latch cannot false-trigger the printer.
      pc_strobe_ = true;
      break;
    case 2: ddra_ = value; break;
    case 3: ddrb_ = value; break;
    case 4: ta_latch_ = static_cast<uint16_t>((ta_latch_ & 0xFF00) | value); break;
    case 5:
      ta_latch_ = static_cast<uint16_t>((ta_latch_ & 0x00FF) | (value << 8));
      if ((cra_ & 0x01) == 0 || (cra_ & 0x08) != 0) ta_ = ta_latch_;
      if (cra_ & 0x08) cra_ |= 0x01;
      break;
    case 6: tb_latch_ = static_cast<uint16_t>((tb_latch_ & 0xFF00) | value); break;
    case 7:
      tb_latch_ = static_cast<uint16_t>((tb_latch_ & 0x00FF) | (value << 8));
      if ((crb_ & 0x01) == 0 || (crb_ & 0x08) != 0) tb_ = tb_latch_;
      if (crb_ & 0x08) crb_ |= 0x01;
      break;
    case 8:
      if (crb_ & 0x80) alm_low_ = value;
      else {
        tod_low_ = value;
        tod_write_armed_ = false;
      }
      if (tod_low_ == alm_low_ && tod_mid_ == alm_mid_ && tod_high_ == alm_high_) {
        icr_data_ = static_cast<uint8_t>(icr_data_ | 0x04);
        recalc_irq();
      }
      break;
    case 9:
      if (crb_ & 0x80) alm_mid_ = value;
      else {
        tod_mid_ = value;
        tod_write_armed_ = true;
      }
      if (tod_low_ == alm_low_ && tod_mid_ == alm_mid_ && tod_high_ == alm_high_) {
        icr_data_ = static_cast<uint8_t>(icr_data_ | 0x04);
        recalc_irq();
      }
      break;
    case 10:
      if (crb_ & 0x80) alm_high_ = value;
      else {
        tod_high_ = value;
        tod_write_armed_ = true;
      }
      if (tod_low_ == alm_low_ && tod_mid_ == alm_mid_ && tod_high_ == alm_high_) {
        icr_data_ = static_cast<uint8_t>(icr_data_ | 0x04);
        recalc_irq();
      }
      break;
    case 12:
      sdr_ = value;
      // 8520 serial output mode (SPMODE = CRA bit 6): shifts 8 bits out at Timer A/2 rate, then sets SP IRQ.
      if (cra_ & 0x40) {
        int bit_e = ((cra_ & 0x01) && ta_latch_ > 0) ? static_cast<int>(ta_latch_ * 2u) : 8;
        if (bit_e < 4) bit_e = 4;
        if (bit_e > 128) bit_e = 128;
        sp_out_e_ = bit_e * 8;
      }
      break;
    case 13:
      if (value & 0x80) icr_mask_ = static_cast<uint8_t>(icr_mask_ | (value & 0x1F));
      else icr_mask_ = static_cast<uint8_t>(icr_mask_ & ~(value & 0x1F));
      recalc_irq();
      break;
    case 14: {
      bool was_sp_out = (cra_ & 0x40) != 0;
      cra_ = static_cast<uint8_t>((cra_ & 0x10) | (value & 0xEF));
      if (value & 0x10) ta_ = ta_latch_;
      cra_ = static_cast<uint8_t>(cra_ & ~0x10);
      if (was_sp_out && (cra_ & 0x40) == 0) {
        kbd_ack_ = true;
        sp_out_e_ = 0;
      }
      break;
    }
    case 15:
      crb_ = static_cast<uint8_t>((value & 0xEF));
      if (value & 0x10) tb_ = tb_latch_;
      crb_ &= static_cast<uint8_t>(~0x10);
      break;
    default: break;
  }
}

void Cia::receive_serial(uint8_t byte) {
  sdr_ = byte;
  icr_data_ = static_cast<uint8_t>(icr_data_ | 0x08);
  recalc_irq();
}

bool Cia::consume_kbd_ack() {
  bool a = kbd_ack_;
  kbd_ack_ = false;
  return a;
}

void Cia::flag_falling() {
  icr_data_ = static_cast<uint8_t>(icr_data_ | 0x10);
  recalc_irq();
}

bool Cia::consume_pc_strobe() {
  bool p = pc_strobe_;
  pc_strobe_ = false;
  return p;
}

uint8_t Cia::port_b_pins() const {
  return static_cast<uint8_t>((prb_ & ddrb_) | (pb_input & static_cast<uint8_t>(~ddrb_)));
}

}  // namespace a500
