#include "a500/aaa.hpp"
#include "a500/aaa_patch.hpp"
#include "a500/disk_image.hpp"
#include "a500/gzip.hpp"
#include "a500/machine.hpp"

#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

static int g_fails = 0;

static void expect(bool ok, const char* msg) {
  if (!ok) {
    std::cerr << "FAIL: " << msg << "\n";
    ++g_fails;
  } else {
    std::cout << "OK: " << msg << "\n";
  }
}

static uint32_t be32(const std::vector<uint8_t>& b, size_t off) {
  return (static_cast<uint32_t>(b[off]) << 24) | (static_cast<uint32_t>(b[off + 1]) << 16) |
         (static_cast<uint32_t>(b[off + 2]) << 8) | b[off + 3];
}

int main() {
  a500::Config cfg;
  cfg.a4000 = 2;
  cfg.aaa = true;
  cfg.cpu64 = true;
  cfg.cpu_override = 13;
  cfg.a4000_ram_mb = 16;
  cfg.aaa_chip_mb = 16;
  cfg.aaa_fast_mb = 4096;
  cfg.z3_ram_mb = 4096;
  cfg.kickstart.clear();
  a500::Machine mac(cfg);

  // 1. Machine & CPU/MMU/FPU configuration
  expect(mac.aaa_active(), "AAA machine flag");
  expect(mac.chip_kb() == 16 * 1024, "AAA chip RAM is 16 MB (Andrea)");
  expect(mac.z3_ram_mb() == 4096, "68060-64 Fast RAM is full 4 GB (4096 MB)");
  expect(mac.cpu_model() == a500::Bus::CpuModel::M68060, "68060 selected");
  expect(mac.cpu_64bit(), "68060-64 64-bit extensions enabled");
  expect(mac.cpu_mmu() && mac.mmu_model() == a500::Bus::MmuModel::Internal68060, "Full 68060 paged MMU enabled");
  expect(mac.fpu_present() && mac.fpu_model() == a500::Bus::FpuModel::Internal68060, "Full 68060 FPU enabled");

  // 2. Andrea extra Chip RAM window at $80000000 + Monica CLUT & MONITORID
  mac.write16(0x80000100u, 0xCAFE);
  expect(mac.read16(0x80000100u) == 0xCAFE, "Andrea extended AAA Chip RAM read/write at $80000000");

  mac.write16(0xDFFC00, 0x0012);
  mac.write16(0xDFFC02, 0x3456);
  const uint16_t cr = mac.read16(0xDFFC00);
  const uint16_t cg = mac.read16(0xDFFC02);
  expect(cr == 0x0012 && cg == 0x3456, "Monica CLUT write/read COLOR0");
  expect(mac.aaa_chipset().read32(0xC00) == 0x00123456u, "Monica CLUT stores 25-bit COLOR0");

  mac.write16(0xDFF488, 0);
  expect(mac.read16(0xDFF488) == 0x0000, "MONITORID high word readable");
  expect(mac.read16(0xDFF48A) == 0x0AAA, "MONITORID reports AAA ($0AAA)");

  // 3. Linda + Monica AAA chunky display rendering test
  mac.write16(0x00010000u, 0x7C00);  // RGB555 pure red at pixel (0,0)
  mac.aaa_chipset().write32(0x3E0, 0x00010000u);  // BPL1PT = $10000
  mac.aaa_chipset().write32(0x3C4, 0x00000000u);  // DIWSTRT = (0,0)
  mac.aaa_chipset().write32(0x3C8, (200u << 16) | 320u);  // DIWSTOP = 320x200
  mac.aaa_chipset().write32(0x504, 3u << 8);      // mode 3 = 16-bit chunky
  mac.aaa_chipset().end_of_frame();
  expect(mac.aaa_chipset().display_active(), "Monica/Linda AAA display activates on mode=3");
  expect(mac.aaa_chipset().framebuffer()[0] == 0x00FF0000u, "Linda/Monica 16-bit chunky renders pixel RGB");
  mac.aaa_chipset().write32(0x504, 0u);           // back to compat mode

  // 4. Mary 16-bit 8-channel audio test
  mac.write16(0x00012000u, 0x4000);  // 16-bit positive PCM sample
  mac.aaa_chipset().write32(0x4A0, 0x00012000u);  // ch4 LC
  mac.aaa_chipset().write32(0x4A4, 1u);           // ch4 LEN = 1 sample
  mac.aaa_chipset().write32(0x4A8, 1u);           // ch4 PER = 1
  mac.aaa_chipset().write32(0x4AC, 64u);          // ch4 VOL = 64
  mac.aaa_chipset().write32(0x4B4, 0x0007u);      // ch4 CTL: enable + 16-bit wide + left
  mac.aaa_chipset().write32(0x490, 0x4D415259u);  // 'MARY' enable handshake
  mac.aaa_chipset().write32(0x504, 3u << 8);      // briefly active so color_clock steps Mary
  mac.aaa_chipset().color_clock();
  std::vector<int16_t> pcm(4, 0);
  mac.aaa_chipset().mix_audio(pcm);
  expect(mac.aaa_chipset().mary_audio_enabled() && pcm[0] == 0x4000 && pcm[1] == 0,
         "Mary 16-bit channel 4 mixes left stereo sample");
  mac.aaa_chipset().write32(0x4B4, 0u);
  mac.aaa_chipset().write32(0x504, 0u);

  // 5. Execute 68060-64 extended opcodes + full 4 GB Fast RAM access at top of 4 GB ($1_FFFF_FF00)
  // Clear CIA-A OVL so Chip RAM ($000000..$1FFFFF) is visible to CPU instruction fetch.
  mac.write8(0xBFE201, 0x03);
  mac.write8(0xBFE001, 0x00);
  // Place a small 68060-64 test routine in Chip RAM at $00020000:
  //   GETMEM64 base -> D0.Q   ($4E7C $A000)
  //   GETMEM64 size -> D1.Q   ($4E7C $A208)
  //   MOVE.L #$FFFFFF00, D2   ($243C $FFFFFF00)
  //   MOVEQ  #1, D4           ($7801)
  //   PACK64 D4 -> D2.H       ($4E7C $C404)   ; D2.Q = $00000001_FFFFFF00 (top of 4 GB Fast RAM!)
  //   MOVE.L #$11223344, D3   ($263C $11223344)
  //   MOVE.L #$55667788, D5   ($2A3C $55667788)
  //   PACK64 D5 -> D3.H       ($4E7C $C605)   ; D3.Q = $55667788_11223344
  //   ST64.Q D3.Q, (D2.Q)     ($4E7C $9602)   ; store quadword at top of 4 GB Fast RAM
  //   LD64.Q (D2.Q), D6.Q     ($4E7C $8C02)   ; load it back into D6.Q
  //   UNPACK64 D6.H -> D7.L   ($4E7C $DC07)   ; D7.L = $55667788, D6.L = $11223344
  //   STOP #$2700             ($4E72 $2700)
  const uint16_t prog[] = {
      0x4E7C, 0xA000,
      0x4E7C, 0xA208,
      0x243C, 0xFFFF, 0xFF00,
      0x7801,
      0x4E7C, 0xC404,
      0x263C, 0x1122, 0x3344,
      0x2A3C, 0x5566, 0x7788,
      0x4E7C, 0xC605,
      0x4E7C, 0x9602,
      0x4E7C, 0x8C02,
      0x4E7C, 0xDC07,
      0x4E72, 0x2700,
  };
  uint32_t pc = 0x00020000u;
  for (uint16_t w : prog) {
    mac.write16(pc, w);
    pc += 2;
  }
  mac.cpu().pc = 0x00020000u;
  mac.cpu().sr = 0x2700u;
  mac.cpu().stopped = false;
  for (int i = 0; i < 16 && !mac.cpu().stopped; ++i) mac.cpu().step();
  expect(mac.cpu().d64(0) == 0x0000000100000000ull, "68060-64 GETMEM64 reports 64-bit Fast RAM base $1_0000_0000");
  expect(mac.cpu().d64(1) == 0x0000000100000000ull, "68060-64 GETMEM64 reports full 4 GB Fast RAM size");
  expect(mac.cpu().d[6] == 0x11223344u && mac.cpu().d[7] == 0x55667788u,
         "68060-64 ST64.Q/LD64.Q round-trips 64-bit quadword at top of 4 GB Fast RAM");

  // 6. Verify Kickstart AAA patch & real AmigaOS hunk patch binaries
  std::vector<uint8_t> kick(512 * 1024, 0);
  kick[4] = 0x00;
  kick[5] = 0xF8;
  kick[6] = 0x00;
  kick[7] = 0xD2;
  auto pr = a500::patch_kickstart_for_aaa(kick);
  expect(pr.applied, "Kickstart AAA patch applied");
  expect(kick[4] == 0x00 && kick[5] == 0xF8, "reset vector unchanged & checksum-clean");

  const auto lib60 = a500::build_68060_library();
  const auto scr = a500::build_aaa_screenmodes();
  const auto mary = a500::build_aaa_mary_audio();
  expect(lib60.size() > 160 && be32(lib60, 0) == 0x000003F3u, "68060.library is valid Amiga HUNK executable");
  expect(scr.size() > 96 && be32(scr, 0) == 0x000003F3u, "AAAScreenModes is valid Amiga HUNK executable");
  expect(mary.size() > 120 && be32(mary, 0) == 0x000003F3u, "AAAMaryAudio is valid Amiga HUNK executable");
  // Check RT_MATCHWORD ($4AFC) inside 68060.library code hunk (offset 32 header + 4 bytes moveq/rts = 36)
  expect(lib60[36] == 0x4Au && lib60[37] == 0xFCu, "68060.library contains Exec Resident RomTag ($4AFC)");
  expect(a500::write_aaa_os_patches("build/aaa_patches"), "OS patch files written");

  // 7. Verify gzip (.adz/.hdz) detection
  std::vector<uint8_t> gz = {0x1F, 0x8B, 0x08, 0x00, 0, 0, 0, 0, 0, 0x03, 0x03, 0x00,
                             0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  expect(a500::is_gzip(gz), "gzip (.adz/.hdz) magic detected");

  if (g_fails) {
    std::cerr << g_fails << " failures\n";
    return 1;
  }
  std::cout << "all AAA tests passed\n";
  return 0;
}
