#pragma once

#include <cstdint>

namespace a500 {

// Host-side consumer of Centronics bytes. The emulator core only reports
// the bytes the parallel-port handshake accepted. Job splitting, files and
// Ghostscript live in the host implementation of this interface.
class PrintSink {
 public:
  virtual ~PrintSink() = default;
  virtual void on_byte(uint8_t byte) = 0;
  // Absolute CPU-cycle counter, so the host can close a job that went idle.
  virtual void on_cycles(uint64_t cycles) = 0;
  virtual void flush() = 0;
};

}  // namespace a500
