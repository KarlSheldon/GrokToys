#pragma once

#include "a500/video_out.hpp"

#include <cstdint>

// Windows-only. The headless build uses VideoProcessor. This presents the
// same signal chain with a pixel shader and reads the result back so the
// existing GDI blit can show it. If the device or compiler is missing,
// ready() stays false and the caller uses the CPU pipeline.

struct HWND__;
using HWND = HWND__*;

namespace a500 {

class VideoD3D11 {
 public:
  VideoD3D11();
  ~VideoD3D11();
  VideoD3D11(const VideoD3D11&) = delete;
  VideoD3D11& operator=(const VideoD3D11&) = delete;

  bool init();
  bool ready() const { return ready_; }
  // Writes dst in 0x00RRGGBB, same packing as the chipset framebuffer.
  bool process(const uint32_t* src, uint32_t* dst, int w, int h, int frame, const VideoSettings& s);

 private:
  struct Gpu;
  Gpu* gpu_ = nullptr;
  bool ready_ = false;
  int w_ = 0;
  int h_ = 0;
};

}  // namespace a500
