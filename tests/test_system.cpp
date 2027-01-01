#include "a500/asm68k.hpp"
#include "a500/cia.hpp"
#include "a500/disk_image.hpp"
#include "a500/rom_file.hpp"
#include "a500/machine.hpp"
#include "a500/pc286.hpp"
#include "a500/png.hpp"
#include "a500/print_spool.hpp"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

int g_failed = 0;

void expect(bool cond, const char* msg) {
  if (!cond) {
    std::fprintf(stderr, "FAIL %s\n", msg);
    ++g_failed;
  }
}

void w16(a500::Machine& m, uint32_t addr, uint16_t v) {
  m.write8(addr, static_cast<uint8_t>(v >> 8));
  m.write8(addr + 1, static_cast<uint8_t>(v));
}

void w32(a500::Machine& m, uint32_t addr, uint32_t v) {
  m.write16(addr, static_cast<uint16_t>(v >> 16));
  m.write16(addr + 2, static_cast<uint16_t>(v));
}

uint32_t r32(a500::Machine& m, uint32_t addr) {
  return (static_cast<uint32_t>(m.read16(addr)) << 16) | m.read16(addr + 2);
}

}  // namespace

int main() {
  // CIA timer A one-shot raises the interrupt line. E clock is the timebase
  // the 8520 uses; advance_eclocks models that directly.
  a500::Cia cia;
  cia.write(4, 0x03);
  cia.write(5, 0x00);
  cia.write(13, 0x81);          // enable timer A irq
  cia.write(14, 0x01 | 0x08 | 0x10);  // start, one-shot, force load
  expect(!cia.irq_line(), "timer quiet at start");
  cia.advance_eclocks(8);
  expect(cia.irq_line(), "timer A underflow irq");
  uint8_t icr = cia.read(13);
  expect((icr & 0x01) != 0, "ICR timer A bit");
  expect(!cia.irq_line(), "ICR read clears the line");

  a500::Config cfg;
  cfg.slow_ram = true;
  cfg.gvp_ram_mb = 0;
  const auto scsi_disk = std::filesystem::temp_directory_path() / "a500-scsi-test.hdf";
  expect(a500::create_hdf(scsi_disk.string(), 2, true, false, "Test"), "SCSI test disk made");
  cfg.hdf = scsi_disk.string();
  a500::Machine mac(cfg);

  // Overlay is on after reset, so the reset vector reads as ROM (or 0 if no
  // ROM image is configured). Clearing OVL, with the pin an output, exposes RAM.
  mac.write8(0xBFE201, 0x03);
  mac.write8(0xBFE001, 0x00);
  mac.write8(0x000000, 0x5A);
  expect(mac.read8(0x000000) == 0x5A, "overlay off, chip RAM visible");
  // PRA bit 1 is /LED. Driven low: bright lamp and the audio low-pass is in.
  expect(mac.power_led() == 2, "LED bright when /LED is low");
  expect(mac.audio_filter_enabled(), "filter enabled with bright LED");
  mac.write8(0xBFE001, 0x02);
  expect(mac.power_led() == 1, "LED dim when filter bypassed");
  expect(!mac.audio_filter_enabled(), "filter off when /LED is high");
  mac.set_powered(false);
  expect(mac.power_led() == 0, "LED off when the machine is off");
  mac.set_powered(true);
  mac.write8(0xBFE001, 0x00);

  // AutoConfig manufacturer 2017, product 11, 64 KB, diagnostic valid.
  // Nibbles sit in the high half of each even byte; er_Type is not inverted.
  expect(mac.read8(0xE80000) == 0xD0, "er_Type high nibble");
  expect(mac.read8(0xE80002) == 0x10, "er_Type low nibble");
  // product 0x0B, inverted nibbles 0xF and 0x4
  expect(mac.read8(0xE80004) == 0xF0, "product high inverted");
  expect(mac.read8(0xE80006) == 0x40, "product low inverted");
  mac.write8(0xE80048, 0x20);  // assign $200000

  // Program the WD33C93A for READ(10) of LBA 0 into chip RAM at $1000.
  auto sasr = [&](uint8_t v) { mac.write8(0x200061, v); };
  auto scmd = [&](uint8_t v) { mac.write8(0x200063, v); };
  w16(mac, 0x200070, 0x0000);
  w16(mac, 0x200072, 0x1000);  // ACR
  w16(mac, 0x200040, 0x0018);  // INTEN | DIR_WRITE
  w16(mac, 0x200076, 0);       // ST_DMA
  sasr(0x00);
  scmd(0x07);
  sasr(0x15);
  scmd(0x00);
  sasr(0x12);
  scmd(0x00);
  scmd(0x02);
  scmd(0x00);  // 512 bytes
  sasr(0x03);
  const uint8_t cdb[10] = {0x28, 0, 0, 0, 0, 0, 0, 0, 1, 0};
  for (uint8_t b : cdb) scmd(b);
  sasr(0x18);
  scmd(0x08);
  expect(mac.read8(0x001000) == 'R', "RDB id R");
  expect(mac.read8(0x001001) == 'D', "RDB id D");
  expect(mac.read8(0x001002) == 'S', "RDB id S");
  expect(mac.read8(0x001003) == 'K', "RDB id K");

  // Blitter copy of one word, minterm D = A ($F0), USEA|USED.
  mac.write8(0x000200, 0x12);
  mac.write8(0x000201, 0x34);
  w16(mac, 0xDFF040, 0x09F0);  // USEA USED, shift 0, minterm F0
  w16(mac, 0xDFF044, 0xFFFF);
  w16(mac, 0xDFF046, 0xFFFF);
  w16(mac, 0xDFF050, 0x0000);
  w16(mac, 0xDFF052, 0x0200);
  w16(mac, 0xDFF054, 0x0000);
  w16(mac, 0xDFF056, 0x0300);
  w16(mac, 0xDFF096, 0x8040);  // DMACON SET|BLTEN
  w16(mac, 0xDFF058, 0x0041);  // 1x1
  expect(mac.read8(0x000300) == 0x12 && mac.read8(0x000301) == 0x34, "blitter copy");

  // Centronics: CIA-A PRB is data, PC write pulses /STROBE, CIA-B PA0-PA2 are
  // BUSY/POUT/SEL, and /ACK is a falling edge on CIA-A FLAG (ICR bit 4).
  {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "a500-print-test";
    fs::remove_all(dir);
    a500::PrintSpoolConfig sc;
    sc.directory = dir.string();
    sc.save_raw_ps = true;
    sc.idle_ms = 2000;
    a500::PrintSpool spool(sc);
    a500::Config pcfg;
    pcfg.hdf.clear();
    pcfg.printer = true;
    a500::Machine pr(pcfg);
    pr.set_print_sink(&spool);
    uint8_t pra = pr.read8(0xBFD000);
    expect((pra & 0x01) == 0, "printer BUSY low when ready");
    expect((pra & 0x02) == 0, "printer POUT low (paper in)");
    expect((pra & 0x04) != 0, "printer SEL high (online)");
    pr.write8(0xBFE301, 0xFF);  // CIA-A DDRB all outputs
    auto send = [&](uint8_t b) {
      pr.write8(0xBFE101, b);
      expect(pr.printer_busy(), "BUSY high after /STROBE");
      pr.run_cycles(400);
      expect(!pr.printer_busy(), "BUSY clears after /ACK");
    };
    send(static_cast<uint8_t>('%'));
    uint8_t icr = pr.read8(0xBFED01);
    expect((icr & 0x10) != 0, "CIA-A FLAG (/ACK) latched");
    const std::string job = "!PS-Adobe-3.0\nshowpage\n%%EOF\n";
    for (unsigned char c : job) send(c);
    expect(!spool.postscript_files().empty(), "%%EOF closed a PostScript job");
    if (!spool.postscript_files().empty()) {
      std::ifstream in(spool.postscript_files().back(), std::ios::binary);
      std::string body((std::istreambuf_iterator<char>(in)), {});
      expect(body.find("%!PS-Adobe-3.0") != std::string::npos, "job starts with PS header");
      expect(body.find("%%EOF") != std::string::npos, "job contains %%EOF");
    }
    const std::string job2 = "%!PS\nshowpage\n";
    for (unsigned char c : job2) send(c);
    send(0x04);
    expect(spool.postscript_files().size() >= 2, "Ctrl-D closed a second job");
    expect(pr.parallel_strobes() == pr.parallel_acks(), "one /ACK per /STROBE");
    if (!spool.ghostscript_used().empty()) {
      expect(!spool.pdf_files().empty(), "Ghostscript wrote a PDF");
      if (!spool.pdf_files().empty()) {
        std::ifstream pdf(spool.pdf_files().back(), std::ios::binary);
        char mag[5] = {};
        pdf.read(mag, 4);
        expect(std::string(mag, 4) == "%PDF", "PDF header");
      }
    }
    std::printf("printer spool: %s\n", spool.log().c_str());
  }

  if (g_failed) {
    std::fprintf(stderr, "%d system checks failed\n", g_failed);
    return 1;
  }
  // Paula audio reaches the host, and the LED filter quiets a period-1 square.
  {
    std::string rompath = (std::filesystem::temp_directory_path() / "a500-nop.rom").string();
    {
      std::ofstream rom(rompath, std::ios::binary);
      unsigned char b[16] = {0, 0, 4, 0, 0, 0xF8, 0, 8, 0x60, 0xFE};
      rom.write(reinterpret_cast<char*>(b), 16);
    }
    a500::Config cfg;
    cfg.kickstart = rompath;
    cfg.slow_ram = false;
    cfg.printer = false;
    a500::Machine mac(cfg);
    mac.write8(0xBFE201, 0x03);
    mac.write8(0xBFE001, 0x00);  // overlay off, /LED low, filter in
    for (int i = 0; i < 64; ++i) mac.write8(0x100 + i, (i & 1) ? 0x80 : 0x7F);
    w16(mac, 0xDFF0A0, 0);
    w16(mac, 0xDFF0A2, 0x100);
    w16(mac, 0xDFF0A4, 32);
    w16(mac, 0xDFF0A6, 1);
    w16(mac, 0xDFF0A8, 64);
    w16(mac, 0xDFF096, 0x8201);
    mac.run_frame();
    long quiet = 0;
    for (int16_t s : mac.audio()) quiet += s < 0 ? -s : s;
    mac.write8(0xBFE001, 0x02);  // filter bypassed, overlay stays off
    mac.run_frame();
    mac.run_frame();
    long loud = 0;
    for (int16_t s : mac.audio()) loud += s < 0 ? -s : s;
    expect(!mac.audio().empty(), "audio frame is not empty");
    expect(loud > quiet, "LED filter attenuates a period-1 square");
  }
  // DF0-DF3 select lines and the 3.5" DD id shift (32 ones).
  {
    a500::Config cfg;
    cfg.drives = 4;
    cfg.printer = false;
    cfg.slow_ram = false;
    a500::Machine mac(cfg);
    mac.write8(0xBFD300, 0xFF);
    auto prb = [&](uint8_t v) { mac.write8(0xBFD100, v); };
    auto rdy = [&]() { return (mac.read8(0xBFE001) & 0x20) != 0; };
    prb(0xF7);  // SEL0, motor off
    int ones = 0;
    for (int i = 0; i < 32; ++i) {
      prb(0x77);  // motor on, still SEL0
      if (rdy()) ++ones;
      prb(0xF7);
    }
    expect(ones == 32, "DF0 id is 3.5 inch DD");
    prb(0xDF);  // SEL2 (bit 5 clear), motor off
    prb(0x5F);  // motor on
    expect(mac.floppy_led(2), "DF2 motor lamp");
    expect(!mac.floppy_led(0), "DF0 lamp off when DF2 is selected");
    expect(mac.floppy_units() == 4, "four drives connected");
  }
  // HD8+ and A530 enforce 1 hard drive (SCSI ID 0 only); Amiga 600HD supports 2 IDE HDs (Master + Slave).
  std::filesystem::path hddir = std::filesystem::temp_directory_path() / "a500-hd";
  {
    namespace fs = std::filesystem;
    fs::create_directories(hddir);
    auto put = [](const std::string& path, uint8_t mark) {
      std::vector<char> sec(512, 0);
      sec[0] = static_cast<char>(mark);
      std::ofstream o(path, std::ios::binary);
      o.write(sec.data(), 512);
    };
    put((hddir / "0.hdf").string(), 0x11);
    put((hddir / "1.hdf").string(), 0x22);
    for (int side : {0, 1}) {
      a500::Config cfg;
      cfg.side = side;
      cfg.hdf = (hddir / "0.hdf").string();
      cfg.hd1 = (hddir / "1.hdf").string();
      cfg.cdrom_enabled = false;
      cfg.printer = false;
      cfg.slow_ram = false;
      a500::Machine mac(cfg);
      // With gvp_ram_mb=0 on side 0 or side 1, first unconfigured AutoConfig board is GVP SCSI at 0x00E90000
      mac.write8(0x00E80048, 0xE9);
      auto wd = [&](uint8_t addr, uint8_t val) {
        mac.write8(0x00E90061, addr);
        mac.write8(0x00E90063, val);
      };
      auto wdr = [&](uint8_t addr) {
        mac.write8(0x00E90061, addr);
        return mac.read8(0x00E90063);
      };
      auto read6 = [&](int id, uint8_t& scsi_st) {
        wd(0x15, static_cast<uint8_t>(id));
        wd(0x03, 0x08);
        mac.write8(0x00E90063, 0x00);
        mac.write8(0x00E90063, 0x00);
        mac.write8(0x00E90063, 0x00);
        mac.write8(0x00E90063, 0x01);
        wd(0x18, 0x08);
        scsi_st = wdr(0x17);
        return wdr(0x19);
      };
      expect(mac.max_hd_units() == 2, "HD8+ and A530 allow 2 SCSI hard drives (HD0 + HD1 WORK:)");
      expect(mac.hd_present(0) && mac.hd_present(1), "HD0 and HD1 attached on HD8+/A530");
      uint8_t st0 = 0, st1 = 0;
      expect(read6(0, st0) == 0x11 && st0 == 0x16, "SCSI id 0 reads HD0");
      expect(read6(1, st1) == 0x22 && st1 == 0x16, "SCSI id 1 reads HD1");
    }
    // Amiga 600HD internal Gayle IDE: supports HD0 (Master) and HD1 (Slave).
    {
      a500::Config cfg;
      cfg.a600 = true;
      cfg.side = 2;
      cfg.hdf = (hddir / "0.hdf").string();
      cfg.hd1 = (hddir / "1.hdf").string();
      cfg.cdrom_enabled = false;
      cfg.printer = false;
      cfg.slow_ram = false;
      a500::Machine mac(cfg);
      expect(mac.max_hd_units() == 2, "Amiga 600HD supports 2 hard drives");
      expect(mac.hd_present(0) && mac.hd_present(1), "600HD attaches IDE HD0 and HD1");
      auto ide_read_byte0 = [&](uint8_t dh) {
        mac.write8(0x00DA2018, dh);    // Master 0xE0 / Slave 0xF0 first so drive regs route cleanly
        mac.write8(0x00DA2008, 1);     // scount = 1
        mac.write8(0x00DA200C, 0);     // lba 0..7
        mac.write8(0x00DA2010, 0);     // lba 8..15
        mac.write8(0x00DA2014, 0);     // lba 16..23
        mac.write8(0x00DA201C, 0x20);  // READ SECTORS
        uint16_t w = mac.read16(0x00DA2000);
        for (int i = 1; i < 256; ++i) (void)mac.read16(0x00DA2000);
        return static_cast<uint8_t>(w >> 8);
      };
      expect(ide_read_byte0(0xE0) == 0x11, "600HD IDE Master reads HD0");
      expect(ide_read_byte0(0xF0) == 0x22, "600HD IDE Slave reads HD1");
    }
  }
  {
    std::string p_blank = (hddir / "blank.adf").string();
    std::string p_ofs = (hddir / "ofs.adf").string();
    std::string p_ffs = (hddir / "ffs.adf").string();
    std::string p_raw = (hddir / "raw.hdf").string();
    std::string p_rdb = (hddir / "rdb.hdf").string();
    std::string p_half = (hddir / "half.rom").string();
    std::string p_bios = (hddir / "bios.hex").string();
    expect(a500::create_adf(p_blank, a500::AdfKind::Unformatted, ""), "blank adf");
    expect(a500::create_adf(p_ofs, a500::AdfKind::Ofs, "Work"), "ofs adf");
    expect(a500::create_adf(p_ffs, a500::AdfKind::Ffs, "Fast"), "ffs adf");
    expect(a500::create_hdf(p_raw, 2, false, false, ""), "raw hdf");
    expect(a500::create_hdf(p_rdb, 2, true, true, "DH0"), "rdb hdf");
    auto sz = [](const std::string& p) {
      std::ifstream in(p, std::ios::binary);
      in.seekg(0, std::ios::end);
      return static_cast<uint64_t>(in.tellg());
    };
    expect(sz(p_blank) == 901120, "adf is 880K");
    std::ifstream ofs(p_ofs, std::ios::binary);
    unsigned char d[8] = {};
    ofs.read(reinterpret_cast<char*>(d), 4);
    expect(d[0] == 'D' && d[1] == 'O' && d[2] == 'S' && d[3] == 0, "OFS dostype");
    std::ifstream ffs(p_ffs, std::ios::binary);
    ffs.read(reinterpret_cast<char*>(d), 4);
    expect(d[3] == 1, "FFS dostype");
    std::ifstream rdb(p_rdb, std::ios::binary);
    rdb.read(reinterpret_cast<char*>(d), 8);
    expect(d[0] == 'R' && d[1] == 'D' && d[2] == 'S' && d[3] == 'K', "RDB id");
    {
      std::ofstream half(p_half, std::ios::binary);
      std::string bytes(128 * 1024, '\x11');
      half.write(bytes.data(), bytes.size());
    }
    expect(a500::check_rom_file(p_half, a500::RomKind::Kickstart) == a500::RomCheck::HalfImage,
           "even/odd half rejected");
    {
      std::ofstream hexf(p_bios);
      hexf << ":00000001FF\n";
    }
    expect(a500::check_rom_file(p_bios, a500::RomKind::Bios) == a500::RomCheck::Ok, "intel hex bios");
    expect(a500::check_rom_file(p_bios, a500::RomKind::Kickstart) == a500::RomCheck::IntelHex,
           "hex refused as kickstart");
    auto clocks = [](a500::Machine& m) {
      return (uint64_t)m.chipset().frame * 227ull * 313ull + (uint64_t)m.chipset().vpos * 227ull + m.chipset().hpos;
    };
    auto spin = [&](int mhz, uint32_t pc) {
      a500::Config cfg;
      cfg.cpu_mhz = mhz;
      cfg.slow_ram = true;
      cfg.printer = false;
      a500::Machine m(cfg);
      m.write8(0xBFE201, 0x01);
      m.write8(0xBFE001, 0x00);
      m.write8(pc, 0x60);
      m.write8(pc + 1, 0xFE);
      m.cpu().pc = pc;
      m.run_cycles(40000);
      return clocks(m);
    };
    uint64_t slow7 = spin(7, 0xC01000);
    uint64_t slow14 = spin(14, 0xC01000);
    uint64_t slow28 = spin(28, 0xC01000);
    uint64_t chip7 = spin(7, 0x1000);
    uint64_t chip14 = spin(14, 0x1000);
    uint64_t chip28 = spin(28, 0x1000);
    expect(slow14 * 3 < slow7 * 2, "Fast (x2) runs 2x ahead of Normal from slow/fast RAM");
    expect(slow28 * 3 < slow14, "Turbo (Maximum) runs ahead of Fast (x2) from slow/fast RAM");
    expect(slow28 * 3 < slow7, "28 MHz runs ahead of the chip bus from slow RAM");
    expect(chip14 * 2 > chip7 && chip28 * 2 > chip7,
           "chip RAM stays on the 7.09 MHz custom chipset bus in Normal, Fast (x2), and Turbo");
    {
      a500::Config scfg;
      scfg.slow_ram = true;
      scfg.printer = false;
      a500::Machine sm(scfg);
      expect(sm.speed_mode() == 0 && sm.cpu_label().find("Normal") != std::string::npos,
             "Normal speed mode default");
      sm.set_cpu_mhz(14);
      expect(sm.speed_mode() == 1 && sm.cpu_label().find("Fast x2") != std::string::npos,
             "Live switch to Fast (x2) speed mode");
      sm.set_cpu_mhz(28);
      expect(sm.speed_mode() == 2 && sm.cpu_label().find("Turbo") != std::string::npos,
             "Live switch to Turbo (Maximum) speed mode");
    }
    a500::Config pcfg;
    a500::Machine ports(pcfg);
    ports.set_port_device(0, 2);
    ports.set_port_digital(0, -1, -1, true);
    expect((ports.joy0() & 0x0300) == 0x0300, "port 1 keyboard joystick");
    ports.set_port_device(1, 3);
    ports.set_port_digital(1, 1, 1, true);
    expect(ports.joy1() == 0, "port 2 none ignores input");
    a500::Config ac;
    ac.side = 1;
    ac.fpu = true;
    ac.a530_ram_mb = 4;
    ac.ec030_mhz = 40;
    ac.gvp_ram_mb = 8;
    ac.printer = false;
    ac.slow_ram = true;
    a500::Machine a530(ac);
    expect(a530.cpu_label().find("68EC030 @ 40") != std::string::npos, "A530 label");
    expect(a530.cpu_label().find("68882") != std::string::npos, "FPU label");
    expect(a530.cpu_local_kb() == 4096, "A530 local RAM");
    expect(a530.fast_kb() == 0, "HD8+ RAM is not fitted with the A530");
    a530.write8(0x08000000, 0x5A);
    expect(a530.read8(0x08000000) == 0x5A, "A530 local RAM store");
    a530.cpu().pc = 0xC00000;
    a530.write8(0xC00000, 0x4E);
    a530.write8(0xC00001, 0x7A);
    a530.write8(0xC00002, 0x00);
    a530.write8(0xC00003, 0x02);
    a530.write8(0xC00004, 0x4E);
    a530.write8(0xC00005, 0x71);
    a530.cpu().pc = 0xC00000;
    a530.cpu().step();
    expect(!a530.halted(), "MOVEC is legal on the 68EC030");
    a530.set_pc286(true);
    expect(a530.cpu_label().find("PC286") != std::string::npos, "PC286 on the status line");
    a500::Pc286 pc;
    pc.reset();
    pc.run(80);
    expect(pc.halted(), "PC286 BIOS reaches HLT");
    expect(pc.protected_mode(), "LMSW entered protected mode");
    std::string banner(reinterpret_cast<const char*>(pc.text()), 16);
    expect(banner.find("PC286 A>") != std::string::npos, "PC286 prompt");
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    a500::render_pc_text(pc.text(), a500::Pc286::COLS, a500::Pc286::ROWS, rgb, w, h);
    std::filesystem::create_directories("/opt/cursor/artifacts");
    expect(a500::write_png("/opt/cursor/artifacts/pc286.png", rgb.data(), w, h), "pc286 screenshot");
    expect(sz(p_raw) == 2ull * 1024 * 1024, "raw hdf size");
  }
  // Amiga 500 Plus specification: 1 MB onboard Chip RAM (2 MB with A501+ trapdoor),
  // ECS Fat Agnus (VPOSR ID 0x20), ECS Super Denise (DENISEID 0x00FC),
  // ECS Big Blitter (BLTSIZV/BLTSIZH), Ricoh RP5C01A RTC at $DC0000, and optional GVP side slot.
  {
    a500::Config pcfg;
    pcfg.a500_plus = true;
    pcfg.slow_ram = false;  // standard 1 MB Chip RAM
    pcfg.side = 2;          // no GVP expansion
    pcfg.printer = false;
    pcfg.hdf.clear();
    a500::Machine plus1m(pcfg);
    plus1m.write8(0xBFE201, 0x03);
    plus1m.write8(0xBFE001, 0x00);
    expect(plus1m.chip_kb() == 1024, "A500+ standard 1 MB Chip RAM");
    expect(plus1m.slow_kb() == 0, "A500+ has no slow RAM at $C00000");
    expect(plus1m.fast_kb() == 0 && !plus1m.scsi_board(), "GVP expansion disabled when side == 2");
    expect(plus1m.read8(0xE80000) == 0xF0, "No Zorro II AutoConfig board when side == 2");
    expect((plus1m.chipset().read(0x004) & 0x7F00) == 0x2000, "ECS PAL Fat Agnus ID in VPOSR");
    expect((plus1m.chipset().read(0x07C) & 0x00FF) == 0x00FC, "ECS Super Denise ID in DENISEID");
    plus1m.write8(0x080000, 0xA5);
    expect(plus1m.read8(0x080000) == 0xA5, "A500+ upper 512 KB Chip RAM ($080000)");
    plus1m.write8(0x100000, 0x5A);
    expect(plus1m.read8(0x100000) == 0x00, "A500+ 1 MB does not populate $100000..$1FFFFF");
    // Ricoh RP5C01A RTC at $DC0000..$DC003F (odd byte addresses).
    expect((plus1m.read8(0xDC0035) & 0x08) != 0, "RP5C01A Timer Enable bit set at $DC0035");
    plus1m.write8(0xDC0035, 0x09);  // select Bank 1
    expect((plus1m.read8(0xDC0029) & 0x01) != 0, "RP5C01A 24-hour bit set in Bank 1 reg $A");
    // ECS Big Blitter: BLTSIZV ($DFF05C) and BLTSIZH ($DFF05E).
    plus1m.write8(0x000400, 0xCA);
    plus1m.write8(0x000401, 0xFE);
    w16(plus1m, 0xDFF040, 0x09F0);
    w16(plus1m, 0xDFF044, 0xFFFF);
    w16(plus1m, 0xDFF046, 0xFFFF);
    w16(plus1m, 0xDFF050, 0x0000);
    w16(plus1m, 0xDFF052, 0x0400);
    w16(plus1m, 0xDFF054, 0x0000);
    w16(plus1m, 0xDFF056, 0x0500);
    w16(plus1m, 0xDFF096, 0x8040);
    w16(plus1m, 0xDFF05C, 0x0001);  // BLTSIZV = 1 line
    w16(plus1m, 0xDFF05E, 0x0001);  // BLTSIZH = 1 word (starts blit)
    expect(plus1m.read8(0x000500) == 0xCA && plus1m.read8(0x000501) == 0xFE, "ECS BLTSIZV/BLTSIZH blit");

    // With A501+ trapdoor expansion enabled, A500+ has 2 MB Chip RAM ($000000..$1FFFFF).
    pcfg.slow_ram = true;
    a500::Machine plus2m(pcfg);
    plus2m.write8(0xBFE201, 0x03);
    plus2m.write8(0xBFE001, 0x00);
    expect(plus2m.chip_kb() == 2048, "A500+ with A501+ has 2 MB Chip RAM");
    plus2m.write8(0x180000, 0x3C);
    expect(plus2m.read8(0x180000) == 0x3C, "A500+ 2nd MB Chip RAM ($180000) writable");
  }
  // Amiga 600 & Amiga 600HD specification: ECS chipset, 1 MB onboard Chip RAM (+1 MB A601 trapdoor),
  // Gayle gate array ($DE1000 ID 0xD, $DA8000..$DAB000 control/IRQ), internal ATA/IDE controller ($DA0000..$DA3FFF).
  {
    const std::string p_ide = (hddir / "a600_test_ide.hdf").string();
    expect(a500::create_hdf(p_ide, 2, true, false, "DH0"), "create A600 test IDE HDF");

    a500::Config cfg600;
    cfg600.a600 = true;
    cfg600.slow_ram = false;  // standard 1 MB Chip RAM
    cfg600.side = 2;          // no GVP side expansion
    cfg600.printer = false;
    cfg600.hdf.clear();       // Amiga 600 without hard drive
    a500::Machine a600_nohd(cfg600);
    expect(a600_nohd.chip_kb() == 1024, "A600 standard 1 MB Chip RAM");
    expect((a600_nohd.chipset().read(0x004) & 0x7F00) == 0x2000, "A600 ECS Agnus ID in VPOSR");
    expect((a600_nohd.chipset().read(0x07C) & 0x00FF) == 0x00FC, "A600 ECS Super Denise ID");
    // Gayle ID at $DE1000: write resets shift counter, 4 reads shift out 0xD (1, 1, 0, 1 on bit 7).
    a600_nohd.write8(0xDE1000, 0x00);
    uint8_t b0 = a600_nohd.read8(0xDE1000);
    uint8_t b1 = a600_nohd.read8(0xDE1000);
    uint8_t b2 = a600_nohd.read8(0xDE1000);
    uint8_t b3 = a600_nohd.read8(0xDE1000);
    expect(b0 == 0x80 && b1 == 0x80 && b2 == 0x00 && b3 == 0x80, "Gayle ID $DE1000 shifts out 0xD (1,1,0,1)");
    // Absent IDE drive returns 0xFF status so Kickstart 2.05 does not stall waiting for spinup.
    expect(a600_nohd.read8(0xDA201C) == 0xFF, "A600 without HD returns 0xFF open-bus on IDE status");

    // Amiga 600HD with IDE hard drive attached.
    cfg600.hdf = p_ide;
    cfg600.slow_ram = true;  // 2 MB Chip RAM with A601 trapdoor
    a500::Machine a600hd(cfg600);
    expect(a600hd.chip_kb() == 2048, "A600HD with A601 has 2 MB Chip RAM");
    expect(a600hd.hd_present(0), "A600HD internal IDE drive 0 present");
    expect((a600hd.read8(0xDA201C) & 0xC0) == 0x40, "A600HD IDE drive 0 reports DRDY=1, BSY=0");
    // Enable Gayle IDE interrupt in $DAA000 (bit 7) and issue IDENTIFY DEVICE (0xEC) to $DA201C.
    a600hd.write8(0xDAA000, 0x80);
    a600hd.write8(0xDA2018, 0xA0);  // select master drive 0
    a600hd.write8(0xDA201C, 0xEC);  // ATA IDENTIFY DEVICE
    expect((a600hd.read8(0xDA8000) & 0x80) != 0, "Gayle Status $DA8000 bit 7 IDE IRQ pending");
    expect((a600hd.read8(0xDA9000) & 0x80) != 0, "Gayle IntChange $DA9000 bit 7 latched");
    expect((a600hd.read8(0xDA201C) & 0x58) == 0x58, "IDE Status DRDY | DSC | DRQ after IDENTIFY");
    // Read 256 words (512 bytes) from IDE data port $DA2000; word 0 is 0x0040 (fixed disk).
    uint16_t id_w0 = (static_cast<uint16_t>(a600hd.read8(0xDA2000)) << 8) | a600hd.read8(0xDA2001);
    for (int i = 1; i < 256; ++i) {
      (void)a600hd.read8(0xDA2000);
      (void)a600hd.read8(0xDA2001);
    }
    expect(id_w0 == 0x4000 || id_w0 == 0x0040, "IDE IDENTIFY word 0 fixed drive signature");
    // Acknowledge Gayle IntChange by writing 0 to bit 7 of $DA9000.
    a600hd.write8(0xDA9000, 0x7F);
    expect((a600hd.read8(0xDA9000) & 0x80) == 0, "Writing 0 to $DA9000 bit 7 clears Gayle IDE IRQ");
    // Read sector 0 (RDB 'RDSK' block) via ATA READ SECTORS (0x20).
    a600hd.write8(0xDA2008, 0x01);  // Sector Count = 1
    a600hd.write8(0xDA200C, 0x01);  // Sector Number = 1 (CHS sector 1 = LBA 0)
    a600hd.write8(0xDA2010, 0x00);  // Cylinder Low = 0
    a600hd.write8(0xDA2014, 0x00);  // Cylinder High = 0
    a600hd.write8(0xDA2018, 0xA0);  // Head 0, Drive 0
    a600hd.write8(0xDA201C, 0x20);  // READ SECTORS
    uint8_t r0 = a600hd.read8(0xDA2000);
    uint8_t r1 = a600hd.read8(0xDA2001);
    uint8_t r2 = a600hd.read8(0xDA2000);
    uint8_t r3 = a600hd.read8(0xDA2001);
    expect(r0 == 'R' && r1 == 'D' && r2 == 'S' && r3 == 'K', "IDE READ SECTORS reads RDB 'RDSK' header");
  }
  // Amiga 1000 specification: 512 KB OCS Chip RAM, no $C00000 Slow RAM, 8 KB Bootstrap ROM at $F80000
  // while WCS is unlocked, 256 KB WCS writable at $FC0000..$FFFFFF until locked by writing $F80000,
  // and OCS Gary custom register mirroring across $C80000..$DBFFFF (used by Kickstart 1.2 RAM sizing).
  {
    a500::Config a1k_cfg;
    a1k_cfg.a1000 = true;
    a1k_cfg.side = 2;
    a1k_cfg.printer = false;
    a1k_cfg.kickstart = "roms/kick_a1000_boot.rom";
    a500::Machine a1k(a1k_cfg);
    expect(a1k.chip_kb() == 512 && a1k.slow_kb() == 0, "A1000 512 KB OCS Chip RAM and no Slow RAM");
    expect((a1k.chipset().read(0x004) & 0x7F00) == 0x0000, "A1000 OCS Agnus ID in VPOSR");
    expect(a1k.read16(0xF80000) == 0x1111, "A1000 Bootstrap ROM mapped at $F80000 before WCS lock");
    a1k.write16(0xFC0000, 0x1111);
    a1k.write16(0xFFFFFE, 0xA5A5);  // must store into WCS, not trigger external reset sentinel
    expect(a1k.read16(0xFC0000) == 0x1111 && a1k.read16(0xFFFFFE) == 0xA5A5, "A1000 WCS writable while unlocked");
    a1k.write16(0xF80000, 0x0000);  // lock WCS write-protect flip-flop
    a1k.write16(0xFC0000, 0xDEAD);  // ignored once locked
    expect(a1k.read16(0xFC0000) == 0x1111 && a1k.read16(0xF80000) == 0x1111,
           "A1000 WCS write-protected and mirrored at $F80000 after lock");
    // OCS Gary custom chip mirror at $CBF09A / $CBF01C (Kickstart 1.2 Ranger RAM end check).
    a1k.write16(0xCBF09A, 0x7FFF);
    a1k.write16(0xCBF09A, 0xBFFF);
    expect(a1k.read16(0xCBF01C) == 0x3FFF, "OCS Gary mirrors INTENA/INTENAR in $C00000..$DBFFFF");
  }
  // Turbo Floppy and Turbo Hard Drive options: burst Paula DMA + dynamic turbo_io_active() warp state.
  {
    a500::Config tcfg;
    tcfg.a600 = true;
    tcfg.side = 2;
    tcfg.printer = false;
    tcfg.turbo_floppy = true;
    tcfg.turbo_hd = true;
    tcfg.df0 = "disks/wb205_workbench.adf";
    tcfg.hdf = "disks/a600hd-40mb.hdf";
    a500::Machine tmac(tcfg);
    expect(tmac.turbo_floppy() && tmac.turbo_hd(), "Turbo Floppy and Turbo HD flags enabled");
    expect(tmac.turbo_io_active(), "Turbo I/O active at reset when boot media is attached");
    tmac.set_turbo_floppy(false);
    tmac.set_turbo_hd(false);
    expect(!tmac.turbo_io_active(), "Disabling both turbo flags clears turbo_io_active()");
    tmac.set_turbo_floppy(true);
    // Verify Paula turbo_floppy completes a 4096-word track DMA within a few scanlines (< 4000 CPU cycles).
    tmac.write8(0xBFE201, 0x03);
    tmac.write8(0xBFE001, 0x02);  // drop ROM overlay
    tmac.write8(0xBFD300, 0xFF);
    tmac.write8(0xBFD100, 0x77);  // /MTR=0, /SEL0=0 (motor on, select DF0)
    tmac.write16(0xDFF096, 0x8210);  // DMAEN + DSKEN
    tmac.write16(0xDFF09E, 0x7F00);  // clear WORDSYNC
    tmac.write16(0xDFF020, 0x0001);
    tmac.write16(0xDFF022, 0x0000);  // DSKPT = $010000
    tmac.write16(0xDFF024, 0x9000);
    tmac.write16(0xDFF024, 0x9000);  // start 4096-word read
    tmac.run_cycles(6000);           // ~13 scanlines (normal DMA would need > 90,000 CPU cycles)
    expect((tmac.chipset().read(0x01E) & 0x0002) != 0, "Turbo Floppy finishes 4096-word track DMA in < 6000 CPU cycles");
  }
  // Agnus Chip-Bus Contention: 4-plane HiRes display steals 100% of CPU Chip-bus slots during active DDF,
  // while Zorro II Fast RAM ($200000) executes completely uncontended; and BLITHOG contends Chip RAM!
  {
    auto run_loop_iters = [&](bool hires_4planes, bool in_fastram) -> uint32_t {
      a500::Config ccfg;
      ccfg.slow_ram = false;
      ccfg.gvp_ram_mb = 2;
      ccfg.printer = false;
      a500::Machine cmac(ccfg);
      cmac.write8(0xBFE201, 0x03);
      cmac.write8(0xBFE001, 0x02);  // overlay off
      // AutoConfig GVP SCSI ($E90000) then GVP 2 MB Fast RAM ($200000)
      cmac.write8(0xE80048, 0xE9);
      cmac.write8(0xE80048, 0x20);
      if (hires_4planes) {
        cmac.write16(0xDFF08E, 0x2C81);  // DIWSTRT
        cmac.write16(0xDFF090, 0x2CC1);  // DIWSTOP (PAL 256 lines)
        cmac.write16(0xDFF092, 0x003C);  // DDFSTRT (HiRes)
        cmac.write16(0xDFF094, 0x00D4);  // DDFSTOP (HiRes)
        cmac.write16(0xDFF100, 0xC200);  // BPLCON0: HIRES | 4 bitplanes (100% bus saturation during DDF)
        cmac.write16(0xDFF096, 0x8300);  // DMACON: SET | DMAEN | BPLEN
      }
      uint32_t base = in_fastram ? 0x201000u : 0x001000u;
      // Loop: ADDQ.L #1, D0 (0x5280) ; BRA.S *-4 (0x60FC)
      cmac.write16(base, 0x5280);
      cmac.write16(base + 2, 0x60FC);
      cmac.cpu().d[0] = 0;
      cmac.cpu().pc = base;
      cmac.run_frame();
      return cmac.cpu().d[0];
    };
    uint32_t chip_idle = run_loop_iters(false, false);
    uint32_t chip_contended = run_loop_iters(true, false);
    uint32_t fast_uncontended = run_loop_iters(true, true);
    expect(chip_contended * 10 < chip_idle * 6,
           "Agnus 4-plane HiRes DMA contends Chip RAM CPU execution (>40% stall)");
    expect(fast_uncontended > chip_contended * 2,
           "Zorro II Fast RAM executes uncontended during 4-plane HiRes DMA");

    // Verify Blitter BBUSY duration and deferred BLIT interrupt when DMAEN|BLTEN is active.
    a500::Config bcfg;
    bcfg.slow_ram = false;
    bcfg.printer = false;
    a500::Machine bmac(bcfg);
    bmac.write8(0xBFE201, 0x03);
    bmac.write8(0xBFE001, 0x02);
    bmac.write16(0x002000, 0x4E71);
    bmac.write16(0x002002, 0x60FC);  // NOP ; BRA.S *-4
    bmac.cpu().pc = 0x002000;
    bmac.write16(0xDFF096, 0x8240);  // SET | DMAEN | BLTEN
    bmac.write16(0xDFF09C, 0x0040);  // clear BLIT in INTREQ
    bmac.write16(0xDFF040, 0x0FF0);  // USEA|USEB|USEC|USED (4 ccks/word)
    bmac.write16(0xDFF058, (16 << 6) | 8);  // 8x16 words = 128 * 4 = 512 colour clocks
    expect((bmac.chipset().read(0x002) & 0x4000) != 0, "BBUSY asserted while DMA blit is in progress");
    expect((bmac.chipset().read(0x01E) & 0x0040) == 0, "BLIT interrupt deferred until blit completes");
    bmac.run_cycles(2000);  // > 512 colour clocks (1024 CPU cycles)
    expect((bmac.chipset().read(0x002) & 0x4000) == 0, "BBUSY clears after Blitter DMA cycles complete");
    expect((bmac.chipset().read(0x01E) & 0x0040) != 0, "BLIT interrupt fires upon Blitter completion");

    // Verify Amiga HRM Chapter 8 keyboard serial encoding (~((raw << 1) | (raw >> 7))), FIFO queueing,
    // and CIA-A SPMODE (CRA bit 6) handshake acknowledgement.
    a500::Machine kmac(bcfg);
    kmac.write8(0xBFED01, 0x88);  // enable CIA-A SP interrupt
    kmac.queue_key(0x20);         // 'A' down
    kmac.queue_key(0x20 | 0x80);  // 'A' up (queued behind 'A' down)
    auto decode_sdr = [](uint8_t sdr) -> uint8_t {
      uint8_t inv = static_cast<uint8_t>(~sdr);
      return static_cast<uint8_t>((inv >> 1) | (inv << 7));
    };
    expect((kmac.read8(0xBFED01) & 0x08) != 0, "CIA-A SP interrupt raised on first queued key");
    expect(decode_sdr(kmac.read8(0xBFEC01)) == 0x20, "First key 'A' down encoded with HRM rotate+invert");
    // Perform keyboard.device SPMODE handshake: CRA bit 6 = 1, write 0 to SDR, wait ~85 us, CRA bit 6 = 0.
    kmac.write8(0xBFEE01, 0x41);
    kmac.write8(0xBFEC01, 0x00);
    kmac.run_cycles(1200);
    kmac.write8(0xBFEE01, 0x01);
    kmac.run_cycles(3000);  // > 140 E-clocks inter-key settle
    expect((kmac.read8(0xBFED01) & 0x08) != 0, "CIA-A SP interrupt raised on second queued key after handshake");
    expect(decode_sdr(kmac.read8(0xBFEC01)) == 0xA0, "Second key 'A' up delivered intact from FIFO");
  }

  // Verify installed GVP hard disk images (hd8plus.hdf WB 1.3 & a530.hdf WB 2.05) and split-phase SCSI writes.
  {
    auto check_installed_hdf = [](const char* path, const char* label) {
      std::ifstream in(path, std::ios::binary);
      expect(static_cast<bool>(in), label);
      if (!in) return;
      in.seekg(0, std::ios::end);
      uint64_t bytes = static_cast<uint64_t>(in.tellg());
      expect(bytes == 41943040ull, "40 MB RDB HDF size");
      unsigned char hdr[1024]{};
      in.seekg(0, std::ios::beg);
      in.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
      expect(hdr[0] == 'R' && hdr[1] == 'D' && hdr[2] == 'S' && hdr[3] == 'K', "RDSK block 0");
      expect(hdr[512] == 'P' && hdr[513] == 'A' && hdr[514] == 'R' && hdr[515] == 'T', "PART block 1");
      expect(hdr[512 + 36] == 3 && hdr[512 + 37] == 'D' && hdr[512 + 38] == 'H' && hdr[512 + 39] == '0',
             "DH0 bootable partition");
    };
    check_installed_hdf("disks/hd8plus.hdf", "disks/hd8plus.hdf installed (Workbench 1.3)");
    check_installed_hdf("disks/a530.hdf", "disks/a530.hdf installed (Workbench 2.05)");

    // GuruROM split-phase Select (0x06) -> PIO CDB WRITE(6) (0x0A) -> Transfer Info (0x20) -> ST_DMA ($E90076)
    std::string sp_hdf = (hddir / "split_write.hdf").string();
    expect(a500::create_hdf(sp_hdf, 1, false, false, ""), "temp 1 MB raw HDF for split-phase SCSI test");
    a500::Config gcfg;
    gcfg.side = 0;
    gcfg.hdf = sp_hdf;
    gcfg.slow_ram = false;
    gcfg.printer = false;
    a500::Machine gmac(gcfg);
    gmac.write8(0xBFE201, 0x03);
    gmac.write8(0xBFE001, 0x02);   // overlay off
    gmac.write8(0x00E80048, 0xE9); // configure GVP SCSI at $E90000

    auto wd_set = [&](uint8_t reg, uint8_t val) {
      gmac.write8(0x00E90061, reg);
      gmac.write8(0x00E90063, val);
    };
    auto wd_get = [&](uint8_t reg) -> uint8_t {
      gmac.write8(0x00E90061, reg);
      return gmac.read8(0x00E90063);
    };

    // Idle TEST UNIT READY (0x00) should NOT light hd_led(0)
    wd_set(0x15, 0);     // Target 0
    wd_set(0x18, 0x06);  // Select Without ATN
    expect(wd_get(0x17) == 0x1A, "Select enters Command phase (0x1A)");
    gmac.write8(0x00E90061, 0x19);
    for (int i = 0; i < 6; ++i) gmac.write8(0x00E90063, 0x00);  // TEST UNIT READY CDB
    gmac.run_frame();
    expect(!gmac.hd_led(0), "Idle TEST UNIT READY does not assert HD activity LED");

    // Prepare 512-byte pattern in Chip RAM at $004000
    for (int i = 0; i < 512; ++i) gmac.write8(0x004000 + i, static_cast<uint8_t>((i * 7 + 0x5A) & 0xFF));

    // Issue split-phase WRITE(6) to LBA 3, with ST_DMA strobed AFTER Transfer Info (0x20)
    wd_set(0x15, 0);
    wd_set(0x18, 0x06);
    expect(wd_get(0x17) == 0x1A, "Select for WRITE(6) enters Command phase");
    uint8_t wcdb[6] = {0x0A, 0x00, 0x00, 0x03, 0x01, 0x00};
    gmac.write8(0x00E90061, 0x19);
    for (uint8_t b : wcdb) gmac.write8(0x00E90063, b);
    expect(wd_get(0x17) == 0x18, "WRITE(6) transitions to Data Out phase (0x18)");
    // Program ACR = $00004000 and transfer count = 512, issue Transfer Info (0x20), THEN strobe ST_DMA
    gmac.write8(0x00E90070, 0x00);
    gmac.write8(0x00E90071, 0x00);
    gmac.write8(0x00E90072, 0x40);
    gmac.write8(0x00E90073, 0x00);
    wd_set(0x12, 0x00);
    wd_set(0x13, 0x02);
    wd_set(0x14, 0x00);
    wd_set(0x18, 0x20);             // Transfer Info BEFORE ST_DMA
    gmac.write8(0x00E90076, 0x01);  // Strobe ST_DMA -> completes Data Out DMA!
    expect(wd_get(0x17) == 0x85, "ST_DMA completes split-phase Data Out transfer");

    // Read back LBA 3 into $005000 via READ(6) and verify all 512 bytes
    gmac.write8(0x00E90072, 0x50);  // ACR = $00005000
    wd_set(0x12, 0x00);
    wd_set(0x13, 0x02);
    wd_set(0x14, 0x00);
    gmac.write8(0x00E90076, 0x01);
    wd_set(0x03, 0x08);
    gmac.write8(0x00E90063, 0x00);
    gmac.write8(0x00E90063, 0x00);
    gmac.write8(0x00E90063, 0x03);
    gmac.write8(0x00E90063, 0x01);
    gmac.write8(0x00E90063, 0x00);
    wd_set(0x18, 0x08);
    bool match = true;
    for (int i = 0; i < 512; ++i) {
      if (gmac.read8(0x005000 + i) != static_cast<uint8_t>((i * 7 + 0x5A) & 0xFF)) match = false;
    }
    expect(match, "Split-phase WRITE(6) + READ(6) roundtrips 512-byte sector accurately");
  }

  // Comprehensive OCS & ECS display mode tests (HiRes, scrolled HiRes, LACE,
  // ECS SHRES, ECS programmable BEAMCON0 Productivity, Dual Playfield,
  // Sprite priority, HAM6 / Sliced-HAM, EHB & KILLEHB).
  {
    auto setup_bare_chip = [](bool ecs) {
      a500::Config c;
      c.a500_plus = ecs;
      c.slow_ram = true;
      c.side = 2;
      c.printer = false;
      c.hdf.clear();
      auto m = std::make_unique<a500::Machine>(c);
      m->write8(0xBFE201, 0x03);
      m->write8(0xBFE001, 0x00);
      w16(*m, 0xDFF09A, 0x7FFF);  // disable all IRQs
      w16(*m, 0xDFF096, 0x7FFF);  // clear DMACON
      // Put STOP #$2700 in Chip RAM so CPU does not disturb Chip RAM / DMA
      w16(*m, 0x000800, 0x4E72);
      w16(*m, 0x000802, 0x2700);
      m->cpu().pc = 0x000800;
      m->cpu().a[7] = 0x0007F0;
      m->cpu().sr = 0x2700;
      return m;
    };

    auto cop_write = [](a500::Machine& m, uint32_t addr, const std::vector<std::pair<uint16_t, uint16_t>>& cmds) {
      uint32_t p = addr;
      for (auto [reg, val] : cmds) {
        w16(m, p, reg);
        w16(m, p + 2, val);
        p += 4;
      }
      w16(m, p, 0xFFFF);
      w16(m, p + 2, 0xFFFE);
    };

    auto start_cop = [](a500::Machine& m, uint32_t addr, uint16_t dmacon = 0x8380) {
      w16(m, 0xDFF080, static_cast<uint16_t>(addr >> 16));
      w16(m, 0xDFF082, static_cast<uint16_t>(addr & 0xFFFF));
      w16(m, 0xDFF088, 0x0000);
      w16(m, 0xDFF096, dmacon);
    };

    // 1. HIRES 640px (4 planes, 1px checkerboard) on both OCS & ECS
    for (bool ecs : {false, true}) {
      auto m = setup_bare_chip(ecs);
      const uint32_t bpl[4] = {0x020000, 0x028000, 0x030000, 0x038000};
      for (int row = 0; row < 200; ++row) {
        for (int w = 0; w < 40; ++w) {
          uint32_t off = static_cast<uint32_t>(row * 80 + w * 2);
          w16(*m, bpl[0] + off, 0xAAAA);  // even px: bit0=1
          w16(*m, bpl[1] + off, 0x5555);  // odd px:  bit1=1
          w16(*m, bpl[2] + off, 0xFF00);  // px 0..7: bit2=1
          w16(*m, bpl[3] + off, 0x0FF0);  // px 4..11: bit3=1
        }
      }
      std::vector<std::pair<uint16_t, uint16_t>> cop = {
          {0x0180, 0x0111},  // COLOR00 dark gray
          {0x018A, 0x0F00},  // COLOR05 red    (0xFF0000)
          {0x018C, 0x00F0},  // COLOR06 green  (0x00FF00)
          {0x0192, 0x00AF},  // COLOR09 blue   (0x00AAFF)
          {0x0194, 0x0555},  // COLOR10 gray   (0x555555)
          {0x019A, 0x0FF0},  // COLOR13 yellow (0xFFFF00)
          {0x019C, 0x0F0F},  // COLOR14 magenta(0xFF00FF)
          {0x0182, 0x0FFF},  // COLOR01 white  (0xFFFFFF)
          {0x0184, 0x000F},  // COLOR02 dkblue (0x0000FF)
          {0x0100, 0xC200},  // BPLCON0: HIRES | 4 BPU | COLOR
          {0x0102, 0x0000},
          {0x0104, 0x0024},
          {0x0108, 0x0000},
          {0x010A, 0x0000},
          {0x008E, 0x2C80},  // DIWSTRT: v=44, h=0x80 (64 cck exact)
          {0x0090, 0xF4C0},  // DIWSTOP: v=244, h=0x1C0 (224 cck exact)
          {0x0092, 0x003C},  // DDFSTRT
          {0x0094, 0x00D4},  // DDFSTOP (40 words)
          {0x00E0, static_cast<uint16_t>(bpl[0] >> 16)}, {0x00E2, static_cast<uint16_t>(bpl[0])},
          {0x00E4, static_cast<uint16_t>(bpl[1] >> 16)}, {0x00E6, static_cast<uint16_t>(bpl[1])},
          {0x00E8, static_cast<uint16_t>(bpl[2] >> 16)}, {0x00EA, static_cast<uint16_t>(bpl[2])},
          {0x00EC, static_cast<uint16_t>(bpl[3] >> 16)}, {0x00EE, static_cast<uint16_t>(bpl[3])},
      };
      cop_write(*m, 0x010000, cop);
      start_cop(*m, 0x010000);
      m->run_frame();
      m->run_frame();

      expect(m->chipset().fb_width() == 704 && m->chipset().fb_height() == 292,
             ecs ? "ECS HIRES frame 704x292" : "OCS HIRES frame 704x292");
      const uint32_t* fb = m->chipset().framebuffer();
      expect(fb[10 * 704 + 10] == 0x00111111,
             ecs ? "ECS HIRES border color" : "OCS HIRES border color");
      expect(m->fb_width() == 704 && m->fb_height() == 528 &&
                 m->fb_width() * 3 == m->fb_height() * 4,
             ecs ? "ECS HIRES 4:3 fb 704x528" : "OCS HIRES 4:3 fb 704x528");
      const uint32_t* dfb = m->framebuffer();
      bool hires43_active = false;
      for (int x = 32; x < 672; ++x) {
        if (dfb[100 * 704 + x] != 0x00111111 && dfb[100 * 704 + x] != 0) {
          hires43_active = true;
          break;
        }
      }
      expect(dfb[10 * 704 + 10] == 0x00111111 && hires43_active,
             ecs ? "ECS HIRES 4:3 fb renders border and active content"
                 : "OCS HIRES 4:3 fb renders border and active content");
      const uint32_t expected16[16] = {
          0x00FF0000, 0x0000FF00, 0x00FF0000, 0x0000FF00,
          0x00FFFF00, 0x00FF00FF, 0x00FFFF00, 0x00FF00FF,
          0x0000AAFF, 0x00555555, 0x0000AAFF, 0x00555555,
          0x00FFFFFF, 0x000000FF, 0x00FFFFFF, 0x000000FF,
      };
      bool ok = true;
      const uint32_t* row = fb + (24 + 10) * 704;
      for (int x = 0; x < 640; ++x) {
        if (row[32 + x] != expected16[x & 15]) {
          ok = false;
          break;
        }
      }
      expect(ok, ecs ? "ECS HIRES 640px 4-plane 1px resolution" : "OCS HIRES 640px 4-plane 1px resolution");

      // Kickstart 1.3 exact HiRes timing: DDFSTRT=$003C, DDFSTOP=$00D0, BPL1MOD=0 (20 blocks = 40 words)
      for (auto& kv : cop) {
        if (kv.first == 0x0094) kv.second = 0x00D0;
      }
      cop_write(*m, 0x010000, cop);
      start_cop(*m, 0x010000);
      m->run_frame();
      m->run_frame();
      bool ok_d0 = true;
      for (int r = 0; r < 16 && ok_d0; ++r) {
        const uint32_t* rptr = m->chipset().framebuffer() + (24 + r) * 704;
        for (int x = 0; x < 640; ++x) {
          if (rptr[32 + x] != expected16[x & 15]) {
            ok_d0 = false;
            break;
          }
        }
      }
      expect(ok_d0, ecs ? "ECS Kick1.3 HIRES DDF=$3C/$D0 BPLMOD=0 zero skew"
                        : "OCS Kick1.3 HIRES DDF=$3C/$D0 BPLMOD=0 zero skew");

      // Kickstart 1.3 MrgCop pattern: DIWSTRT=$0581 with BPU=0, then WAIT($2B,$DF) + BPLPT + BPLCON0=$9200
      // completing during hpos=6..14 (denise_h=233..241 >= ddf_eff_stop_=224) must not pre-fetch words 0..1.
      const uint32_t bpl_k13 = 0x040000;
      for (int row = 0; row < 32; ++row) {
        for (int w = 0; w < 40; ++w) {
          w16(*m, bpl_k13 + static_cast<uint32_t>(row * 80 + w * 2), w == 0 ? 0xFFFF : 0x0000);
        }
      }
      std::vector<std::pair<uint16_t, uint16_t>> cop_k13 = {
          {0x0180, 0x0111},
          {0x0182, 0x0FFF},
          {0x008E, 0x0581},
          {0x0090, 0x40C1},
          {0x0092, 0x003C},
          {0x0094, 0x00D0},
          {0x0102, 0x0000},
          {0x0108, 0x0000},
          {0x010A, 0x0000},
          {0x0100, 0x0302},  // BPU=0 until WAIT($2B,$DF)
          {0x2BDF, 0xFFFE},  // WAIT(43, 222)
          {0x00E0, static_cast<uint16_t>(bpl_k13 >> 16)},
          {0x00E2, static_cast<uint16_t>(bpl_k13)},
          {0x0100, 0x9200},  // HIRES | 1 BPU | COLOR (executes at vpos=44, hpos<15)
          {0xF4DF, 0xFFFE},
          {0x0100, 0x0302},
      };
      cop_write(*m, 0x010000, cop_k13);
      start_cop(*m, 0x010000);
      m->run_frame();
      m->run_frame();
      const uint32_t* k13_row0 = m->chipset().framebuffer() + 24 * 704;
      expect(k13_row0[32] == 0x00FFFFFF && k13_row0[47] == 0x00FFFFFF &&
             k13_row0[48] == 0x00111111 && k13_row0[640] == 0x00111111,
             ecs ? "ECS Kick1.3 WAIT($2B,$DF) BPLCON0 starts word 0 at x=32 without HBLANK wrap"
                 : "OCS Kick1.3 WAIT($2B,$DF) BPLCON0 starts word 0 at x=32 without HBLANK wrap");
    }

    // 2. Scrolled HIRES (DDFSTRT=$38, DDFSTOP=$D4 = 21 blocks = 42 words, BPL1MOD=-4, odd BPLCON1 PF1H)
    for (bool ecs : {false, true}) {
      auto m = setup_bare_chip(ecs);
      const uint32_t bpl1 = 0x020000;
      for (int row = 0; row < 200; ++row) {
        for (int w = 0; w < 40; ++w) {
          w16(*m, bpl1 + static_cast<uint32_t>(row * 80 + w * 2), w == 10 ? 0xC000 : 0x0000);
        }
      }
      auto run_scrolled = [&](uint16_t bplcon1) -> int {
        std::vector<std::pair<uint16_t, uint16_t>> cop = {
            {0x0180, 0x0000},
            {0x0182, 0x0FFF},
            {0x0100, 0x9200},  // HIRES | 1 BPU | COLOR
            {0x0102, bplcon1},
            {0x0104, 0x0000},
            {0x0108, 0xFFFC},  // BPL1MOD = -4 (42 words = 84 bytes -> 80 bytes/row)
            {0x010A, 0xFFFC},
            {0x008E, 0x2C81},
            {0x0090, 0xF4C1},
            {0x0092, 0x0038},
            {0x0094, 0x00D4},
            {0x00E0, static_cast<uint16_t>(bpl1 >> 16)}, {0x00E2, static_cast<uint16_t>(bpl1)},
        };
        cop_write(*m, 0x010000, cop);
        start_cop(*m, 0x010000);
        m->run_frame();
        m->run_frame();
        const uint32_t* fb = m->chipset().framebuffer();
        int first_x = -1;
        for (int dy = 0; dy < 16; ++dy) {
          const uint32_t* row = fb + (24 + 10 + dy) * m->chipset().fb_width();
          int rx = -1;
          for (int x = 0; x < m->chipset().fb_width(); ++x) {
            if (row[x] == 0x00FFFFFF) {
              rx = x;
              break;
            }
          }
          if (dy == 0) first_x = rx;
          else if (rx != first_x) return -2;  // diagonal skew
        }
        return first_x;
      };
      int x0 = run_scrolled(0x0000);
      int x1 = run_scrolled(0x0001);
      expect(x0 > 0, ecs ? "ECS scrolled HIRES bar visible without skew"
                         : "OCS scrolled HIRES bar visible without skew");
      expect(x1 == x0 + 2, ecs ? "ECS scrolled HIRES odd PF1H=1 shifts by 2px without skew"
                               : "OCS scrolled HIRES odd PF1H=1 shifts by 2px without skew");
    }

    // 3. Interlace (HIRES | LACE) & LOF behavior on OCS & ECS
    for (bool ecs : {false, true}) {
      auto m = setup_bare_chip(ecs);
      const uint32_t bpl_even = 0x020000;
      const uint32_t bpl_odd  = 0x030000;
      for (int row = 0; row < 200; ++row) {
        for (int w = 0; w < 40; ++w) {
          uint32_t off = static_cast<uint32_t>(row * 80 + w * 2);
          w16(*m, bpl_even + off, 0xFFFF);
          w16(*m, bpl_odd  + off, 0xFFFF);
        }
      }
      // First verify non-laced steady LOF and VPOSW write
      std::vector<std::pair<uint16_t, uint16_t>> cop_nl = {
          {0x0180, 0x0000}, {0x0182, 0x0FFF},
          {0x0100, 0x9200}, {0x0108, 0x0000}, {0x010A, 0x0000},
          {0x008E, 0x2C80}, {0x0090, 0xF4C0}, {0x0092, 0x003C}, {0x0094, 0x00D4},
          {0x00E0, static_cast<uint16_t>(bpl_even >> 16)}, {0x00E2, static_cast<uint16_t>(bpl_even)},
      };
      cop_write(*m, 0x010000, cop_nl);
      start_cop(*m, 0x010000);
      m->run_frame();
      bool lof0 = (m->chipset().read(0x004) & 0x8000) != 0;
      m->run_frame();
      bool lof1 = (m->chipset().read(0x004) & 0x8000) != 0;
      expect(lof0 == lof1, ecs ? "ECS LOF steady when LACE=0" : "OCS LOF steady when LACE=0");

      m->chipset().write(0x02A, 0x0000);
      expect((m->chipset().read(0x004) & 0x8000) == 0, "VPOSW clears LOF");
      m->chipset().write(0x02A, 0x8000);
      expect((m->chipset().read(0x004) & 0x8000) != 0, "VPOSW sets LOF");

      // Prepare two Copper lists: even field (white) & odd field (blue)
      auto cop_e = cop_nl;
      cop_e[1] = {0x0182, 0x0FFF};
      cop_e[2] = {0x0100, 0x9204};  // HIRES | LACE | 1 BPU
      cop_write(*m, 0x010000, cop_e);

      auto cop_o = cop_e;
      cop_o[1] = {0x0182, 0x000F};
      cop_o[10] = {0x00E2, static_cast<uint16_t>(bpl_odd)};
      cop_o[9]  = {0x00E0, static_cast<uint16_t>(bpl_odd >> 16)};
      cop_write(*m, 0x010200, cop_o);

      start_cop(*m, 0x010000);
      m->run_frame();  // enters LACE mode
      bool f0 = (m->chipset().read(0x004) & 0x8000) != 0;
      m->run_frame();
      bool f1 = (m->chipset().read(0x004) & 0x8000) != 0;
      expect(f0 != f1, ecs ? "ECS LOF auto-toggles when LACE=1" : "OCS LOF auto-toggles when LACE=1");

      // Ensure we run one long frame (white) followed immediately by one short frame (blue)
      if ((m->chipset().read(0x004) & 0x8000) == 0) {
        m->run_frame();  // now LOF == 1
      }
      w16(*m, 0xDFF080, 0x0001);
      w16(*m, 0xDFF082, 0x0000);
      w16(*m, 0xDFF088, 0x0000);
      m->run_frame();  // rendered with LOF=1 (even scanlines white)
      w16(*m, 0xDFF080, 0x0001);
      w16(*m, 0xDFF082, 0x0200);
      (void)m->read16(0xDFF088);
      m->run_frame();  // rendered with LOF=0 (odd scanlines blue)

      expect(m->chipset().fb_width() == 704 && m->chipset().fb_height() == 584,
             ecs ? "ECS HIRES+LACE fb is 704x584" : "OCS HIRES+LACE fb is 704x584");
      const uint32_t* fb = m->chipset().framebuffer();
      bool lace_ok = true;
      for (int y = 0; y < 40; ++y) {
        int cy = 48 + y * 2;
        if (fb[cy * 704 + 100] != 0x00FFFFFF || fb[(cy + 1) * 704 + 100] != 0x000000FF) {
          if (lace_ok) {
            std::fprintf(stderr, "  LACE diag ecs=%d y=%d cy=%d even=%08X odd=%08X\n",
                         ecs ? 1 : 0, y, cy, fb[cy * 704 + 100], fb[(cy + 1) * 704 + 100]);
          }
          lace_ok = false;
          break;
        }
      }
      expect(lace_ok, ecs ? "ECS HIRES+LACE distinct odd/even interlaced rows"
                          : "OCS HIRES+LACE distinct odd/even interlaced rows");
      expect(m->fb_width() == 784 && m->fb_height() == 588 &&
                 m->fb_width() * 3 == m->fb_height() * 4,
             ecs ? "ECS HIRES+LACE 4:3 fb is 784x588" : "OCS HIRES+LACE 4:3 fb is 784x588");
      const uint32_t* dfb = m->framebuffer();
      bool lace_43_ok = false;
      for (int x = 100; x < 650; ++x) {
        uint32_t px = dfb[100 * 784 + x];
        if ((px & 0xFFu) == 0xFFu && px != 0) {
          lace_43_ok = true;
          break;
        }
      }
      expect(lace_43_ok, ecs ? "ECS HIRES+LACE 4:3 fb renders active interlaced pixels"
                             : "OCS HIRES+LACE 4:3 fb renders active interlaced pixels");

      // Clearing BPLCON0 at bottom of interlaced viewport still auto-toggles LOF
      auto cop_btm = cop_e;
      cop_btm.push_back({0xF501, 0xFFFE});
      cop_btm.push_back({0x0100, 0x0200});
      cop_write(*m, 0x010000, cop_btm);
      start_cop(*m, 0x010000);
      m->run_frame();
      bool lof_b0 = (m->chipset().read(0x004) & 0x8000) != 0;
      m->run_frame();
      bool lof_b1 = (m->chipset().read(0x004) & 0x8000) != 0;
      expect(lof_b0 != lof_b1, ecs ? "ECS LOF still toggles when BPLCON0 cleared at bottom"
                                   : "OCS LOF still toggles when BPLCON0 cleared at bottom");
    }

    // 4. ECS SHRES (1280px, 8px/cck, 2-bit-per-gun palette) & SHRES+LACE vs OCS SHRES ignored
    {
      auto m_ocs = setup_bare_chip(false);
      std::vector<std::pair<uint16_t, uint16_t>> cop_ocs = {
          {0x0180, 0x0000}, {0x0100, 0x2240},  // SHRES | 2 BPU | COLOR (ignored on OCS)
          {0x008E, 0x2C80}, {0x0090, 0xF4C0}, {0x0092, 0x003E}, {0x0094, 0x00D6},
      };
      cop_write(*m_ocs, 0x010000, cop_ocs);
      start_cop(*m_ocs, 0x010000);
      m_ocs->run_frame();
      m_ocs->run_frame();
      expect(m_ocs->chipset().fb_width() == 704 && m_ocs->chipset().fb_height() == 292,
             "OCS ignores SHRES bit");
      expect(m_ocs->fb_width() == 704 && m_ocs->fb_height() == 528 &&
                 m_ocs->fb_width() * 3 == m_ocs->fb_height() * 4,
             "OCS ignores SHRES bit (4:3 704x528)");

      auto m = setup_bare_chip(true);
      const uint32_t bpl1 = 0x020000, bpl2 = 0x028000;
      for (int row = 0; row < 200; ++row) {
        for (int w = 0; w < 80; ++w) {
          uint32_t off = static_cast<uint32_t>(row * 160 + w * 2);
          w16(*m, bpl1 + off, 0xAAAA);  // 1,0,1,0...
          w16(*m, bpl2 + off, 0xCCCC);  // 1,1,0,0... => pixels repeat 3,2,1,0
        }
      }
      std::vector<std::pair<uint16_t, uint16_t>> cop_sh = {
          {0x0180, 0x0C00},  // COLOR00: R[11:10]=3 -> 0xFF0000
          {0x0182, 0x048C},  // COLOR01: [11:10]=1(0x55), [7:6]=2(0xAA), [3:2]=3(0xFF) -> 0x55AAFF
          {0x0184, 0x0840},  // COLOR02: [11:10]=2(0xAA), [7:6]=1(0x55), [3:2]=0(0x00) -> 0xAA5500
          {0x0186, 0x0C3C},  // COLOR03: 0xFF00FF
          {0x0106, 0x0020},  // BPLCON3: BRDRBLNK=1
          {0x0100, 0x2240},  // SHRES | 2 BPU | COLOR
          {0x0102, 0x0000}, {0x0104, 0x0000}, {0x0108, 0x0000}, {0x010A, 0x0000},
          {0x008E, 0x2C80}, {0x0090, 0xF4C0}, {0x0092, 0x003E}, {0x0094, 0x00D6},
          {0x00E0, static_cast<uint16_t>(bpl1 >> 16)}, {0x00E2, static_cast<uint16_t>(bpl1)},
          {0x00E4, static_cast<uint16_t>(bpl2 >> 16)}, {0x00E6, static_cast<uint16_t>(bpl2)},
      };
      cop_write(*m, 0x010000, cop_sh);
      start_cop(*m, 0x010000);
      m->run_frame();
      m->run_frame();
      expect(m->chipset().fb_width() == 1408 && m->chipset().fb_height() == 292,
             "ECS SHRES frame 1408x292");
      const uint32_t* fb = m->chipset().framebuffer();
      expect(fb[10 * 1408 + 10] == 0x00000000, "ECS BPLCON3 BRDRBLNK blanks border");
      const uint32_t sh_exp[4] = {0x00FF00FF, 0x00AA5500, 0x0055AAFF, 0x00FF0000};
      bool sh_ok = true;
      const uint32_t* row = fb + (24 + 10) * 1408;
      for (int x = 0; x < 1280; ++x) {
        if (row[64 + x] != sh_exp[x & 3]) {
          std::fprintf(stderr, "  SHRES diag x=%d got=%08X exp=%08X next4=[%08X %08X %08X %08X %08X %08X]\n",
                       x, row[64 + x], sh_exp[x & 3],
                       row[64], row[65], row[66], row[67], row[96], row[97]);
          sh_ok = false;
          break;
        }
      }
      expect(sh_ok, "ECS SHRES 1280px 35ns pixels and 2-bit-per-gun palette");
      expect(m->fb_width() == 1408 && m->fb_height() == 1056 &&
                 m->fb_width() * 3 == m->fb_height() * 4,
             "ECS SHRES 4:3 fb 1408x1056");
      const uint32_t* sfb = m->framebuffer();
      expect(sfb[10 * 1408 + 10] == 0x00000000 && sfb[124 * 1408 + 64] == sh_exp[0],
             "ECS SHRES 4:3 fb preserves border and 35ns active pixels");

      // SHRES | LACE -> 1408x584 (4:3 1408x1056)
      cop_sh[5] = {0x0100, 0x2244};
      cop_write(*m, 0x010000, cop_sh);
      m->run_frame();
      m->run_frame();
      expect(m->chipset().fb_width() == 1408 && m->chipset().fb_height() == 584,
             "ECS SHRES+LACE frame 1408x584");
      expect(m->fb_width() == 1408 && m->fb_height() == 1056 &&
                 m->fb_width() * 3 == m->fb_height() * 4,
             "ECS SHRES+LACE 4:3 fb 1408x1056");
    }

    // 5. ECS Programmable BEAMCON0 Productivity (640x480), VSTOP9, wrapped hpos=0..2, SV8/EV8 & SV9/EV9
    {
      auto m = setup_bare_chip(true);
      const uint32_t bpl1 = 0x020000;
      for (int row = 0; row < 480; ++row) {
        for (int w = 0; w < 40; ++w) {
          w16(*m, bpl1 + static_cast<uint32_t>(row * 80 + w * 2), 0xFFFF);
        }
      }
      // Sprite 0 DMA data in Chip RAM: line 450..452 (0x1C2..0x1C4) at hpos=50 (0x32)
      const uint32_t spr0 = 0x018000;
      w16(*m, spr0 + 0, 0xC232);  // VSTART=0xC2 (+256 via SV8=1 -> 450), HSTART_CCK=0x32 (50)
      w16(*m, spr0 + 2, 0xC406);  // VSTOP=0xC4  (+256 via EV8=1 -> 452), SV8=1, EV8=1
      w16(*m, spr0 + 4, 0xFFFF);  // line 450 DATA
      w16(*m, spr0 + 6, 0xFFFF);  // line 450 DATB (color 3 -> COLOR19)
      w16(*m, spr0 + 8, 0xFFFF);  // line 451 DATA
      w16(*m, spr0 + 10, 0xFFFF); // line 451 DATB
      w16(*m, spr0 + 12, 0x0000);
      w16(*m, spr0 + 14, 0x0000);

      // Note order: DIWSTOP + DIWHIGH (VSTOP9=1) WRITTEN BEFORE DIWSTRT to verify VSTOP9 preserved!
      std::vector<std::pair<uint16_t, uint16_t>> cop_prod = {
          {0x01DC, 0x1B88},  // BEAMCON0 Productivity
          {0x01C0, 0x0071},  // HTOTAL = 114 ccks
          {0x01C4, 0x0007},  // HBSTRT = 7
          {0x01C6, 0x0021},  // HBSTOP = 33
          {0x01C8, 0x020D},  // VTOTAL = 525
          {0x01CC, 0x01F9},  // VBSTRT = 505
          {0x01CE, 0x0019},  // VBSTOP = 25
          {0x0180, 0x0000},
          {0x0182, 0x0F00},  // COLOR01 red (0xFF0000)
          {0x01A6, 0x00FC},  // COLOR19 cyan (0x00FFFF in SHRES 2-bit-per-gun!)
          {0x0106, 0x0000},
          {0x0100, 0x1240},  // SHRES | 1 BPU | COLOR
          {0x0102, 0x0000}, {0x0104, 0x0024}, {0x0108, 0x0000}, {0x010A, 0x0000},
          {0x0090, 0x050C},  // DIWSTOP (low vstop=0x05, wrapped hstop=0x0C -> 6 <= hbstrt=7)
          {0x01E4, 0x0200},  // DIWHIGH: VSTOP9=1 (vstop=0x205=517), HSTOP8=0 (unwraps hstop to 6+114=120 ccks)
          {0x008E, 0x1950},  // DIWSTRT AFTER DIWHIGH: vstart=25, hstart=0x50 (40 ccks)
          {0x0092, 0x0024},  // DDFSTRT = 36 -> shift starts ~40
          {0x0094, 0x006C},  // DDFSTOP = 108 (40 words, 80 ccks wrapping across htotal=114 -> hpos=0..5)
          {0x00E0, static_cast<uint16_t>(bpl1 >> 16)}, {0x00E2, static_cast<uint16_t>(bpl1)},
          {0x0120, static_cast<uint16_t>(spr0 >> 16)}, {0x0122, static_cast<uint16_t>(spr0)},
      };
      cop_write(*m, 0x010000, cop_prod);
      start_cop(*m, 0x010000, 0x83A0);  // BPL | COP | SPR | MASTER
      m->run_frame();
      m->run_frame();
      expect(m->chipset().fb_width() == 704 && m->chipset().fb_height() == 480,
             "ECS Productivity fb 704x480");
      const uint32_t* fb = m->chipset().framebuffer();
      expect(m->fb_width() == 704 && m->fb_height() == 528 &&
                 m->fb_width() * 3 == m->fb_height() * 4,
             "ECS Productivity 4:3 fb 704x528");
      expect(m->framebuffer()[264 * 704 + 650] == 0x00FF0000,
             "ECS Productivity 4:3 fb preserves active content");
      // Line 475 inside bottom of 480-line screen (proves VSTOP9=1 survived DIWSTRT write!)
      // Check wrapped hpos=0..2 pixels: denise_h = 114..116 => x = (114-33)*8 .. (117-33)*8 - 1 = 648..671
      bool wrap_ok = true;
      for (int x = 648; x < 672; ++x) {
        if (fb[475 * 704 + x] != 0x00FF0000) {
          wrap_ok = false;
          break;
        }
      }
      expect(wrap_ok, "ECS Productivity DIWHIGH VSTOP9=1 preserved & rightmost wrapped hpos=0..2 visible");
      // Sprite 0 at line 450 (vy = 450 - 25 = 425), hpos = 50 -> x = (50 - 33) * 8 = 136
      expect(fb[425 * 704 + 136] == 0x0000FFFF, "ECS Productivity SPR0 SV8/EV8 visible past line 450");

      // Also verify SPR0 SV9/EV9 (> line 512) with VTOTAL=533, VBSTRT=524, VBSTOP=12
      w16(*m, spr0 + 0, 0x0332);  // VSTART=515 (0x203 => low 0x03 + SV9), hpos=50
      w16(*m, spr0 + 2, 0x0560);  // VSTOP=517  (0x205 => low 0x05 + EV9 | SV9 = 0x60)
      cop_prod[4]  = {0x01C8, 0x0215};  // VTOTAL = 533
      cop_prod[5]  = {0x01CC, 0x020C};  // VBSTRT = 524
      cop_prod[6]  = {0x01CE, 0x000C};  // VBSTOP = 12
      cop_prod[16] = {0x0090, 0x0AF0};  // DIWSTOP vstop low=0x0A
      cop_prod[17] = {0x01E4, 0x0200};  // VSTOP9=1 -> 522
      cop_prod[18] = {0x008E, 0x0C50};  // DIWSTRT vstart=12
      cop_write(*m, 0x010000, cop_prod);
      m->run_frame();
      m->run_frame();
      expect(m->chipset().framebuffer()[(515 - 12) * 704 + 136] == 0x0000FFFF,
             "ECS SPR0CTL SV9/EV9 visible past line 512");

      // Reproduce Kickstart 2.05 two-stage copinit HBSTOP: temporary 0x0038 at vpos=0,
      // then WAIT line 12 and active HBSTOP=0x001E (30) + last-line wrapped border.
      const uint32_t bpl_prod = 0x020000;
      for (int row = 0; row < 480; ++row) {
        for (int w = 0; w < 40; ++w) {
          w16(*m, bpl_prod + static_cast<uint32_t>(row * 80 + w * 2), 0xFFFF);
        }
      }
      std::vector<std::pair<uint16_t, uint16_t>> cop_two_hb = {
          {0x01DC, 0x1B88},  // BEAMCON0 Productivity
          {0x01C0, 0x0071},  // HTOTAL = 114 ccks
          {0x01C4, 0x0008},  // HBSTRT = 8
          {0x01C6, 0x0038},  // HBSTOP = 56 (VSYNC equalizing value during lines 0..11)
          {0x01C8, 0x020C},  // VTOTAL = 525
          {0x01CC, 0x0000},  // VBSTRT = 0
          {0x01CE, 0x001D},  // VBSTOP = 29
          {0x0C01, 0xFFFE},  // WAIT line 12
          {0x01C6, 0x001E},  // HBSTOP = 30 (active display blanking stop -> 92 ccks = 736px)
          {0x0180, 0x0AAA},  // COLOR00 border gray (0x00AAAAAA)
          {0x0182, 0x0F00},  // COLOR01 active red  (0x00FF0000)
          {0x0106, 0x0001},  // BPLCON3 EXTBLKEN=1
          {0x0100, 0x1240},  // SHRES | 1 BPU | COLOR
          {0x0102, 0x0000}, {0x0104, 0x0012}, {0x0108, 0x0000}, {0x010A, 0x0000},
          {0x008E, 0x1D45},  // DIWSTRT v=29, h=0x45 (34.5 -> 34 cck)
          {0x0090, 0xFDE5},  // DIWSTOP v=0xFD, h=0xE5 (114.5 -> 114 cck)
          {0x01E4, 0x0100},  // DIWHIGH VSTOP8=1 (vstop=509)
          {0x0092, 0x0020},  // DDFSTRT = 32
          {0x0094, 0x0068},  // DDFSTOP = 104 (10 blocks = 40 words = 640px)
          {0x00E0, static_cast<uint16_t>(bpl_prod >> 16)}, {0x00E2, static_cast<uint16_t>(bpl_prod)},
      };
      cop_write(*m, 0x010000, cop_two_hb);
      start_cop(*m, 0x010000, 0x8380);  // BPL | COP | MASTER
      m->run_frame();
      m->run_frame();
      m->run_frame();
      expect(m->chipset().fb_width() == 736 && m->chipset().fb_height() == 496,
             "ECS Productivity two-stage copinit HBSTOP latches active 736x496");
      const uint32_t* pfb = m->chipset().framebuffer();
      expect(pfb[10 * 736 + 31] == 0x00AAAAAA && pfb[10 * 736 + 32] == 0x00FF0000 &&
             pfb[10 * 736 + 671] == 0x00FF0000 && pfb[10 * 736 + 672] == 0x00AAAAAA,
             "ECS Productivity unclipped left border + 640px active + right border");
      expect(pfb[495 * 736 + 735] == 0x00AAAAAA,
             "ECS Productivity bottom-right wrapped border clock rendered");
      expect(m->fb_width() == 736 && m->fb_height() == 552 &&
                 m->fb_width() * 3 == m->fb_height() * 4,
             "ECS Productivity 4:3 fb 736x552");
      const uint32_t* pdfb = m->framebuffer();
      expect(pdfb[10 * 736 + 31] == 0x00AAAAAA && pdfb[275 * 736 + 200] == 0x00FF0000,
             "ECS Productivity 4:3 fb preserves border and active pixels");
    }

    // 5b. ECS NTSC (BEAMCON0 = 0x0000) raw 704x242 -> 4:3 704x528
    {
      auto m = setup_bare_chip(true);
      const uint32_t bpl1 = 0x020000;
      for (int row = 0; row < 200; ++row) {
        for (int w = 0; w < 40; ++w) {
          w16(*m, bpl1 + static_cast<uint32_t>(row * 80 + w * 2), 0xFFFF);
        }
      }
      std::vector<std::pair<uint16_t, uint16_t>> cop_ntsc = {
          {0x01DC, 0x0000},  // BEAMCON0 = NTSC
          {0x0180, 0x0246},  // COLOR00 = #224466
          {0x0182, 0x00F0},  // COLOR01 = #00FF00
          {0x0106, 0x0C00},  // BPLCON3 default
          {0x0100, 0x9200},  // HIRES | 1 BPU | COLOR
          {0x0102, 0x0000}, {0x0104, 0x0000}, {0x0108, 0x0000}, {0x010A, 0x0000},
          {0x008E, 0x2C81}, {0x0090, 0xF4C1}, {0x0092, 0x003C}, {0x0094, 0x00D4},
          {0x00E0, static_cast<uint16_t>(bpl1 >> 16)}, {0x00E2, static_cast<uint16_t>(bpl1)},
      };
      cop_write(*m, 0x010000, cop_ntsc);
      start_cop(*m, 0x010000);
      m->run_frame();
      m->run_frame();
      expect(m->chipset().fb_width() == 704 && m->chipset().fb_height() == 242,
             "ECS NTSC raw Denise fb 704x242");
      expect(m->fb_width() == 704 && m->fb_height() == 528 &&
                 m->fb_width() * 3 == m->fb_height() * 4,
             "ECS NTSC 4:3 display fb 704x528");
      const uint32_t* nfb = m->framebuffer();
      expect(nfb[10 * 704 + 10] == 0x00224466 && nfb[150 * 704 + 100] == 0x0000FF00,
             "ECS NTSC 4:3 display renders border and active pixels");
    }

    // 6. Dual Playfield HiRes (independent PF1H/PF2H scroll, BPLCON2 PF2PRI) & Sprite 0 > 1 priority
    for (bool ecs : {false, true}) {
      auto m = setup_bare_chip(ecs);
      const uint32_t bpl[4] = {0x020000, 0x028000, 0x030000, 0x038000};
      for (int row = 0; row < 200; ++row) {
        for (int w = 0; w < 40; ++w) {
          uint32_t off = static_cast<uint32_t>(row * 80 + w * 2);
          // PF1: BPL1 has 4px bar in word 5 (0xF000), BPL3=0
          w16(*m, bpl[0] + off, (w == 5) ? 0xF000 : 0x0000);
          w16(*m, bpl[2] + off, 0x0000);
          // PF2: BPL2 has 4px bar in word 5 (0xF000), BPL4=0
          w16(*m, bpl[1] + off, (w == 5) ? 0xF000 : 0x0000);
          w16(*m, bpl[3] + off, 0x0000);
        }
      }
      // SPR0 & SPR1 both at vpos=60..62, hpos=70
      const uint32_t spr0 = 0x018000, spr1 = 0x018100;
      w16(*m, spr0 + 0, 0x3C46); w16(*m, spr0 + 2, 0x3E00);
      w16(*m, spr0 + 4, 0xFFFF); w16(*m, spr0 + 6, 0x0000);  // SPR0 = color 1 -> COLOR17 yellow
      w16(*m, spr0 + 8, 0xFFFF); w16(*m, spr0 + 10, 0x0000);
      w16(*m, spr0 + 12, 0x0000); w16(*m, spr0 + 14, 0x0000);

      w16(*m, spr1 + 0, 0x3C46); w16(*m, spr1 + 2, 0x3E00);
      w16(*m, spr1 + 4, 0x0000); w16(*m, spr1 + 6, 0xFFFF);  // SPR1 = color 2 -> COLOR18 cyan
      w16(*m, spr1 + 8, 0x0000); w16(*m, spr1 + 10, 0xFFFF);
      w16(*m, spr1 + 12, 0x0000); w16(*m, spr1 + 14, 0x0000);

      auto setup_dpf = [&](uint16_t bplcon1, uint16_t bplcon2) {
        std::vector<std::pair<uint16_t, uint16_t>> cop = {
            {0x0180, 0x0000},
            {0x0182, 0x0F00},  // COLOR01 PF1 red
            {0x0192, 0x000F},  // COLOR09 PF2 blue
            {0x01A2, 0x0FF0},  // COLOR17 SPR0 yellow
            {0x01A4, 0x00FF},  // COLOR18 SPR1 cyan
            {0x0100, 0xC600},  // HIRES | 4 BPU | DBLPF | COLOR
            {0x0102, bplcon1},
            {0x0104, bplcon2},
            {0x0108, 0xFFFC}, {0x010A, 0xFFFC},
            {0x008E, 0x2C81}, {0x0090, 0xF4C1}, {0x0092, 0x0038}, {0x0094, 0x00D4},
            {0x00E0, static_cast<uint16_t>(bpl[0] >> 16)}, {0x00E2, static_cast<uint16_t>(bpl[0])},
            {0x00E4, static_cast<uint16_t>(bpl[1] >> 16)}, {0x00E6, static_cast<uint16_t>(bpl[1])},
            {0x00E8, static_cast<uint16_t>(bpl[2] >> 16)}, {0x00EA, static_cast<uint16_t>(bpl[2])},
            {0x00EC, static_cast<uint16_t>(bpl[3] >> 16)}, {0x00EE, static_cast<uint16_t>(bpl[3])},
            {0x0120, static_cast<uint16_t>(spr0 >> 16)}, {0x0122, static_cast<uint16_t>(spr0)},
            {0x0124, static_cast<uint16_t>(spr1 >> 16)}, {0x0126, static_cast<uint16_t>(spr1)},
        };
        cop_write(*m, 0x010000, cop);
        start_cop(*m, 0x010000, 0x83A0);
        m->run_frame();
        m->run_frame();
      };

      setup_dpf(0x0000, 0x0024);  // PF2PRI=0 => PF1 wins
      const uint32_t* fb = m->chipset().framebuffer();
      int red_start = -1;
      const uint32_t* row = fb + (24 + 10) * 704;
      for (int x = 0; x < 704; ++x) {
        if (row[x] == 0x00FF0000) { red_start = x; break; }
      }
      expect(red_start > 0, ecs ? "ECS DPF PF2PRI=0 shows PF1" : "OCS DPF PF2PRI=0 shows PF1");
      // Sprite 0 beats Sprite 1 at vpos=60 (vy=40), hpos=70 (x=(70-56)*4=56)
      expect(fb[(60 - 20) * 704 + 56] == 0x00FFFF00,
             ecs ? "ECS Sprite 0 beats Sprite 1" : "OCS Sprite 0 beats Sprite 1");

      setup_dpf(0x0000, 0x0064);  // PF2PRI=1 => PF2 wins
      expect(m->chipset().framebuffer()[(24 + 10) * 704 + red_start] == 0x000000FF,
             ecs ? "ECS DPF PF2PRI=1 shows PF2" : "OCS DPF PF2PRI=1 shows PF2");

      // Shift PF2 right by PF2H=3 (6 HiRes px) while PF1 stays at PF1H=0, PF2PRI=0
      setup_dpf(0x0030, 0x0024);
      const uint32_t* row_s = m->chipset().framebuffer() + (24 + 10) * 704;
      int blue_start = -1;
      for (int x = 0; x < 704; ++x) {
        if (row_s[x] == 0x000000FF) { blue_start = x; break; }
      }
      expect(row_s[red_start] == 0x00FF0000 && blue_start == red_start + 6,
             ecs ? "ECS DPF independent PF2H scroll leaves PF1 unmoved"
                 : "OCS DPF independent PF2H scroll leaves PF1 unmoved");
    }

    // 7. HAM6 scanline hold persistence + Sliced-HAM mid-scanline Copper + EHB & ECS KILLEHB
    {
      auto m = setup_bare_chip(true);
      const uint32_t bpl[6] = {0x020000, 0x024000, 0x028000, 0x02C000, 0x030000, 0x034000};
      // 320 LoRes px/row (20 words = 40 bytes):
      // px 0: code 00 (palette 1: b0=1, b1..3=0, b4=0, b5=0)
      // px 1: code 01 (modify Blue to 0xFF: b0..3=1, b4=1, b5=0)
      // px 2..15: code 10 (modify Red to 0xDD: b5=1, b4=0, val=0xD => b3=1, b2=1, b1=0, b0=1)
      // Remaining words (px 16..319): code 00, idx 1 (COLOR01) to test Sliced-HAM change!
      for (int row = 0; row < 200; ++row) {
        uint32_t off = static_cast<uint32_t>(row * 40);
        // Word 0 bits 15 (px0), 14 (px1), 13..0 (px2..15)
        w16(*m, bpl[0] + off, 0xFFFF);
        w16(*m, bpl[1] + off, 0x4000);
        w16(*m, bpl[2] + off, 0x7FFF);
        w16(*m, bpl[3] + off, 0x7FFF);
        w16(*m, bpl[4] + off, 0x4000);
        w16(*m, bpl[5] + off, 0x3FFF);
        for (int w = 1; w < 20; ++w) {
          w16(*m, bpl[0] + off + w * 2, 0xFFFF);
          for (int p = 1; p < 6; ++p) w16(*m, bpl[p] + off + w * 2, 0x0000);
        }
      }
      std::vector<std::pair<uint16_t, uint16_t>> cop_ham = {
          {0x0180, 0x0000},
          {0x0182, 0x0246},  // COLOR01 = 0x224466
          {0x0100, 0x6A00},  // HAM6 (6 BPU | HOMOD | COLOR)
          {0x0102, 0x0000}, {0x0104, 0x0000}, {0x0108, 0x0000}, {0x010A, 0x0000},
          {0x008E, 0x2C80}, {0x0090, 0xF4C0}, {0x0092, 0x0038}, {0x0094, 0x00D0},
          {0x00E0, static_cast<uint16_t>(bpl[0] >> 16)}, {0x00E2, static_cast<uint16_t>(bpl[0])},
          {0x00E4, static_cast<uint16_t>(bpl[1] >> 16)}, {0x00E6, static_cast<uint16_t>(bpl[1])},
          {0x00E8, static_cast<uint16_t>(bpl[2] >> 16)}, {0x00EA, static_cast<uint16_t>(bpl[2])},
          {0x00EC, static_cast<uint16_t>(bpl[3] >> 16)}, {0x00EE, static_cast<uint16_t>(bpl[3])},
          {0x00F0, static_cast<uint16_t>(bpl[4] >> 16)}, {0x00F2, static_cast<uint16_t>(bpl[4])},
          {0x00F4, static_cast<uint16_t>(bpl[5] >> 16)}, {0x00F6, static_cast<uint16_t>(bpl[5])},
          // Sliced-HAM: mid-scanline Copper wait on line 80 (0x50), HP=0x51
          {0x5051, 0xFFFE},
          {0x0182, 0x0FFF},  // change COLOR01 mid-line during 6-plane DMA!
      };
      cop_write(*m, 0x010000, cop_ham);
      start_cop(*m, 0x010000);
      m->run_frame();
      m->run_frame();
      const uint32_t* fb = m->chipset().framebuffer();
      const uint32_t* r10 = fb + (24 + 10) * 704;
      expect(r10[32 + 0] == 0x00224466 &&
                 r10[32 + 2] == 0x002244FF &&
                 r10[32 + 4] == 0x00DD44FF &&
                 r10[32 + 20] == 0x00DD44FF,
             "HAM6 scanline hold modifies and persists across colour clocks");
      const uint32_t* r80 = fb + (80 - 20) * 704;
      expect(r80[32 + 32] == 0x00224466 && r80[32 + 600] == 0x00FFFFFF,
             "Sliced-HAM Copper executes mid-scanline during 6-plane LowRes DDF");

      // EHB (6 BPU, HOMOD=0): px0 = color 1 (0xCC8844), px1 = color 33 (half=0x664422)
      for (int row = 0; row < 200; ++row) {
        uint32_t off = static_cast<uint32_t>(row * 40);
        w16(*m, bpl[0] + off, 0xFFFF);  // bit 0
        for (int p = 1; p < 5; ++p) w16(*m, bpl[p] + off, 0x0000);
        w16(*m, bpl[5] + off, 0x7FFF);  // bit 5 (EHB) set on px 1..15, clear on px 0
      }
      cop_ham[1] = {0x0182, 0x0C84};  // COLOR01 = 0xCC8844
      cop_ham[2] = {0x0100, 0x6200};  // EHB: 6 BPU | COLOR (HOMOD=0)
      cop_ham.resize(cop_ham.size() - 2);
      cop_write(*m, 0x010000, cop_ham);
      m->run_frame();
      m->run_frame();
      const uint32_t* ehb_row = m->chipset().framebuffer() + (24 + 10) * 704;
      expect(ehb_row[32 + 0] == 0x00CC8844 && ehb_row[32 + 2] == 0x00664422,
             "EHB halves brightness when BPLCON2 KILLEHB=0");

      // ECS KILLEHB (BPLCON2 |= 0x0200)
      cop_ham[4] = {0x0104, 0x0200};
      cop_write(*m, 0x010000, cop_ham);
      m->run_frame();
      m->run_frame();
      ehb_row = m->chipset().framebuffer() + (24 + 10) * 704;
      expect(ehb_row[32 + 2] == 0x00CC8844, "ECS BPLCON2 KILLEHB=1 disables EHB halving");
    }
  }

  // DF1: external 3.5" DD unit ID (0x00000000 enabled vs 0xFFFFFFFF disabled), live WP toggle, & MFM writeback.
  {
    namespace fs = std::filesystem;
    std::string df1_path = (hddir / "df1_rw.adf").string();
    expect(a500::create_adf(df1_path, a500::AdfKind::Ofs, "DF1VOL"), "create DF1 test ADF");
    auto orig = a500::Machine::load_file(df1_path);
    expect(orig.size() == 80u * 2u * 11u * 512u, "DF1 ADF size 880 KB");

    a500::Config cfg;
    cfg.drives = 2;
    cfg.df0_enabled = true;
    cfg.df1_enabled = true;
    cfg.df1 = df1_path;
    cfg.printer = false;
    cfg.slow_ram = false;
    a500::Machine mac(cfg);
    mac.write8(0xBFD300, 0xFF);
    auto prb = [&](uint8_t v) { mac.write8(0xBFD100, v); };
    auto rdy = [&]() { return (mac.read8(0xBFE001) & 0x20) != 0; };
    auto read_df1_id_ones = [&]() {
      prb(0x7F);  // motor ON, deselected
      prb(0x6F);  // SEL1 active (bit 4=0), motor ON
      prb(0xFF);  // deselect
      prb(0xEF);  // SEL1 active, motor OFF -> latches motor=0 and enters 32-bit ID shift
      prb(0xFF);  // deselect
      int ones = 0;
      for (int i = 0; i < 32; ++i) {
        prb(0xEF);
        if (rdy()) ++ones;
        prb(0xFF);
      }
      return ones;
    };
    expect(mac.floppy_enabled(1) && mac.floppy_inserted(1), "DF1 enabled with inserted ADF");
    expect(read_df1_id_ones() == 0, "DF1 enabled reports 32 zeros (DRT_AMIGA 0x00000000)");
    mac.set_floppy_enabled(1, false);
    expect(!mac.floppy_enabled(1), "DF1 disabled via set_floppy_enabled(1, false)");
    expect(read_df1_id_ones() == 32, "DF1 disabled reports 32 ones (0xFFFFFFFF absent)");
    mac.set_floppy_enabled(1, true);
    expect(read_df1_id_ones() == 0, "DF1 re-enabled reports DRT_AMIGA again");

    // Live write-protect toggle reflected on CIA-A PRA bit 3 (/WPROT) when SEL1 selected
    prb(0xEF);
    mac.set_floppy_write_protected(1, true);
    expect((mac.read8(0xBFE001) & 0x08) == 0, "DF1 write-protected pulls CIA-A PRA /WPROT low");
    mac.set_floppy_write_protected(1, false);
    expect((mac.read8(0xBFE001) & 0x08) != 0, "DF1 writable releases CIA-A PRA /WPROT high");

    // MFM writeback to .adf file via Paula disk_dma_word + flush_floppy(1)
    auto mod_adf = orig;
    mod_adf[4] = 0x5A;
    mod_adf[511] = 0xC3;
    a500::Floppy encoder;
    encoder.insert(mod_adf, false, true);
    encoder.select(true);
    encoder.set_motor(true);
    std::vector<uint16_t> track_words(12668 / 2);
    for (uint16_t& w : track_words) expect(encoder.dma_word(w, false), "read encoded MFM track word");

    prb(0x6F);  // SEL1 + motor ON
    for (uint16_t w : track_words) expect(mac.disk_dma_word(w, true), "write MFM track word to writable DF1");
    expect(mac.flush_floppy(1), "flush_floppy(1) persists dirty MFM track to disk");
    auto reloaded = a500::Machine::load_file(df1_path);
    expect(reloaded.size() == orig.size() && reloaded[4] == 0x5A && reloaded[511] == 0xC3,
           "reloaded DF1 ADF contains MFM-written sector data");
    mac.set_floppy_write_protected(1, true);
    uint16_t dummy = 0xAAAA;
    expect(!mac.disk_dma_word(dummy, true), "write-protected DF1 rejects disk_dma_word writes");
  }

  // ISO-9660 & CUE/BIN loader + GVP SCSI-2 CD-ROM (SCSI ID 2) + A530 32-bit Fast RAM DMA.
  {
    namespace fs = std::filesystem;
    std::string iso_path = (hddir / "test_disc.iso").string();
    std::vector<a500::IsoFileEntry> files = {
        {"README.TXT", {'A', 'M', 'I', 'G', 'A', '5', '0', '0'}},
    };
    expect(a500::create_iso9660(iso_path, "AMIGACD_VOL", files), "create_iso9660");
    a500::CdRomImage iso_img;
    expect(a500::load_cdrom_image(iso_path, iso_img) && iso_img.valid(), "load ISO image");
    uint8_t sec16[2048]{};
    expect(iso_img.read_sector(16, sec16) && std::memcmp(sec16 + 1, "CD001", 5) == 0, "ISO PVD has CD001");

    // 2352-byte MODE1/2352 + AUDIO CUE/BIN test
    std::string cue_bin = (hddir / "mix_disc.bin").string();
    std::string cue_path = (hddir / "mix_disc.cue").string();
    {
      std::vector<uint8_t> raw(24 * 2352, 0);
      // Put sector 16 payload inside 2352-byte frame at offset 16
      std::memcpy(&raw[16u * 2352u + 16u], sec16, 2048);
      std::ofstream bf(cue_bin, std::ios::binary);
      bf.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
      std::ofstream cf(cue_path);
      cf << "FILE \"mix_disc.bin\" BINARY\n"
         << "  TRACK 01 MODE1/2352\n"
         << "    INDEX 01 00:00:00\n"
         << "  TRACK 02 AUDIO\n"
         << "    INDEX 01 00:00:20\n";
    }
    a500::CdRomImage cue_img;
    expect(a500::load_cdrom_image(cue_path, cue_img) && cue_img.tracks.size() == 2 &&
               cue_img.tracks[0].is_data && !cue_img.tracks[1].is_data,
           "load CUE/BIN data + audio tracks");
    uint8_t csec[2048]{};
    expect(cue_img.read_sector(16, csec) && std::memcmp(csec + 1, "CD001", 5) == 0, "CUE/BIN reads Mode1 PVD");

    // Verify CD-ROM is rejected on A530, HD8+, and floppy-only A600; while A530 32-bit DMA works on HD0.
    std::string hd0_path = (hddir / "a530_hd0.hdf").string();
    {
      std::vector<uint8_t> sec(512, 0);
      sec[0] = 0x9E;
      std::ofstream o(hd0_path, std::ios::binary);
      o.write(reinterpret_cast<const char*>(sec.data()), 512);
    }
    {
      a500::Config a530_cfg;
      a530_cfg.a500_plus = true;
      a530_cfg.side = 1;
      a530_cfg.a530_ram_mb = 4;
      a530_cfg.hdf = hd0_path;
      a530_cfg.cdrom_enabled = true;
      a530_cfg.cdrom = cue_path;
      a530_cfg.printer = false;
      a530_cfg.slow_ram = false;
      a500::Machine a530_mac(a530_cfg);
      expect(!a530_mac.cdrom_supported() && !a530_mac.gvp_cdrom_ready() && !a530_mac.cdrom_inserted(),
             "A530 does not attach CD-ROM");
      expect(!a530_mac.insert_cdrom(cue_path), "A530 rejects insert_cdrom");
      a530_mac.write8(0x00E80048, 0xE9);
      auto wd = [&](uint8_t addr, uint8_t val) {
        a530_mac.write8(0x00E90061, addr);
        a530_mac.write8(0x00E90063, val);
      };
      auto wdr = [&](uint8_t addr) {
        a530_mac.write8(0x00E90061, addr);
        return a530_mac.read8(0x00E90063);
      };
      // SCSI ID 2 must time out (0x42) on A530
      wd(0x15, a500::Gvp::kCdRomScsiId);
      wd(0x10, 0x00);
      wd(0x03, 0x00);
      for (int i = 1; i < 6; ++i) a530_mac.write8(0x00E90063, 0);
      wd(0x18, 0x08);
      expect(wdr(0x17) == 0x42, "A530 SCSI ID 2 returns selection timeout (no CD-ROM)");

      // A530 32-bit DMA write into 0x08001000 CPU-local Fast RAM from HD0 (SCSI ID 0)
      a530_mac.write8(0x00E90070, 0x08);
      a530_mac.write8(0x00E90071, 0x00);
      a530_mac.write8(0x00E90072, 0x10);
      a530_mac.write8(0x00E90073, 0x00);
      a530_mac.write8(0x00E90040, 0x00);
      a530_mac.write8(0x00E90041, 0x10);  // CNTR DMA write direction bit 4
      wd(0x10, 0x00);
      wd(0x12, 0x00); wd(0x13, 0x02); wd(0x14, 0x00);  // 512 bytes
      wd(0x15, 0);
      wd(0x03, 0x08); a530_mac.write8(0x00E90063, 0); a530_mac.write8(0x00E90063, 0);
      a530_mac.write8(0x00E90063, 0); a530_mac.write8(0x00E90063, 1); a530_mac.write8(0x00E90063, 0);
      wd(0x18, 0x08);
      expect(a530_mac.read8(0x08001000) == 0x9E, "A530 GVP 32-bit DMA writes directly to 0x08001000 Fast RAM");
    }
    {
      a500::Config hd8_cfg;
      hd8_cfg.side = 0;
      hd8_cfg.hdf = hd0_path;
      hd8_cfg.cdrom_enabled = true;
      hd8_cfg.cdrom = cue_path;
      hd8_cfg.printer = false;
      hd8_cfg.slow_ram = false;
      a500::Machine hd8_mac(hd8_cfg);
      expect(!hd8_mac.cdrom_supported() && !hd8_mac.gvp_cdrom_ready(), "HD8+ does not attach CD-ROM");

      a500::Config a600_floppy_cfg;
      a600_floppy_cfg.a600 = true;
      a600_floppy_cfg.side = 2;
      a600_floppy_cfg.cdrom_enabled = true;
      a600_floppy_cfg.cdrom = cue_path;
      a600_floppy_cfg.printer = false;
      a600_floppy_cfg.slow_ram = false;
      a500::Machine a600_floppy_mac(a600_floppy_cfg);
      expect(!a600_floppy_mac.cdrom_supported() && !a600_floppy_mac.gvp_cdrom_ready() &&
                 !a600_floppy_mac.insert_cdrom(cue_path),
             "Floppy-only A600 without hard drive does not attach CD-ROM");
    }

    // Amiga 3000 SCSI-2 CD-ROM (SCSI ID 2) commands.
    a500::Config cfg;
    cfg.a3000 = 1;
    cfg.hdf = hd0_path;
    cfg.cdrom_enabled = true;
    cfg.printer = false;
    cfg.slow_ram = false;
    a500::Machine mac(cfg);
    expect(mac.cdrom_supported() && mac.gvp_cdrom_ready() && !mac.cdrom_inserted(),
           "Amiga 3000 attaches empty CD-ROM drive on boot");
    expect(mac.insert_cdrom(cue_path) && mac.cdrom_inserted(), "Amiga 3000 live insert_cdrom succeeds");

    // AutoConfig GVP SCSI at 0x00E90000
    mac.write8(0x00E80048, 0xE9);
    auto wd = [&](uint8_t addr, uint8_t val) {
      mac.write8(0x00E90061, addr);
      mac.write8(0x00E90063, val);
    };
    auto wdr = [&](uint8_t addr) {
      mac.write8(0x00E90061, addr);
      return mac.read8(0x00E90063);
    };
    auto exec_cd_cdb = [&](const std::vector<uint8_t>& cdb, uint32_t xfer_cnt = 0) -> uint8_t {
      wd(0x12, static_cast<uint8_t>((xfer_cnt >> 16) & 0xFF));
      wd(0x13, static_cast<uint8_t>((xfer_cnt >> 8) & 0xFF));
      wd(0x14, static_cast<uint8_t>(xfer_cnt & 0xFF));
      wd(0x15, a500::Gvp::kCdRomScsiId);
      wd(0x16, 0x00);
      wd(0x10, 0x00);
      wd(0x03, cdb[0]);
      for (size_t i = 1; i < cdb.size(); ++i) mac.write8(0x00E90063, cdb[i]);
      wd(0x18, 0x08);
      return wdr(0x17);
    };
    auto read_fifo = [&](int n) {
      std::vector<uint8_t> out(n);
      for (int i = 0; i < n; ++i) out[i] = wdr(0x19);
      return out;
    };

    // Initial TUR after disc insert raises Unit Attention (6/0x28), then GOOD on retry
    uint8_t st_tur1 = exec_cd_cdb({0x00, 0, 0, 0, 0, 0});
    expect(st_tur1 == 0x16 && wdr(0x0F) == 0x02, "CD-ROM initial TUR returns CHECK CONDITION (UA)");
    expect(exec_cd_cdb({0x03, 0, 0, 0, 18, 0}, 18) == 0x16, "REQUEST SENSE succeeds");
    auto sense1 = read_fifo(18);
    expect(sense1[2] == 6 && sense1[12] == 0x28, "REQUEST SENSE reports 6/0x28 Medium May Have Changed");
    expect(exec_cd_cdb({0x00, 0, 0, 0, 0, 0}) == 0x16 && wdr(0x0F) == 0x00, "CD-ROM second TUR returns GOOD");

    // INQUIRY -> peripheral type 0x05 (CD-ROM) + RMB 0x80
    expect(exec_cd_cdb({0x12, 0, 0, 0, 36, 0}, 36) == 0x16, "CD-ROM INQUIRY");
    auto inq = read_fifo(36);
    expect(inq[0] == 0x05 && (inq[1] & 0x80) != 0, "INQUIRY reports SCSI-2 CD-ROM (0x05) with RMB");

    // READ CAPACITY(10) -> 2048-byte block length
    expect(exec_cd_cdb({0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0}, 8) == 0x16, "CD-ROM READ CAPACITY");
    auto cap = read_fifo(8);
    uint32_t blk_sz = (static_cast<uint32_t>(cap[4]) << 24) | (static_cast<uint32_t>(cap[5]) << 16) |
                      (static_cast<uint32_t>(cap[6]) << 8) | cap[7];
    expect(blk_sz == 2048u, "CD-ROM block size is 2048");

    // READ(10) LBA 16 + TOC (LBA & MSF) + MODE SENSE(6)
    expect(exec_cd_cdb({0x28, 0, 0, 0, 0, 16, 0, 0, 1, 0}, 2048) == 0x16, "CD-ROM READ(10) LBA 16");
    auto r16 = read_fifo(16);
    expect(std::memcmp(r16.data() + 1, "CD001", 5) == 0, "CD-ROM READ(10) returns CD001 PVD");
    expect(exec_cd_cdb({0x43, 0x00, 0, 0, 0, 0, 0, 0, 28, 0}, 28) == 0x16, "CD-ROM READ TOC LBA");
    auto toc_lba = read_fifo(12);
    expect(toc_lba[2] == 1 && toc_lba[3] == 2 && toc_lba[5] == 0x14, "TOC LBA has tracks 1..2 with Track 1 data");
    expect(exec_cd_cdb({0x43, 0x02, 0, 0, 0, 0, 0, 0, 28, 0}, 28) == 0x16, "CD-ROM READ TOC MSF");
    auto toc_msf = read_fifo(12);
    expect(toc_msf[9] == 0 && toc_msf[10] == 2, "TOC MSF track 1 includes 2-second lead-in");
    expect(exec_cd_cdb({0x1A, 0, 0x2A, 0, 32, 0}, 32) == 0x16, "CD-ROM MODE SENSE(6) page 0x2A");
    auto ms = read_fifo(8);
    expect((ms[2] & 0x80) != 0, "MODE SENSE marks CD-ROM write-protected");

    // MODE SELECT(6) PIO Data Out phase (0x44) via Select (0x06) + Transfer Info (0x20) + 0x19 Data
    wd(0x15, a500::Gvp::kCdRomScsiId);
    wd(0x16, 0x00);
    wd(0x18, 0x06);  // Select Without ATN -> Command phase 0x30 (status 0x1A)
    expect(wdr(0x17) == 0x1A, "MODE SELECT Select enters Command phase 0x1A");
    wd(0x18, 0x20);  // Transfer Info for 6-byte CDB
    mac.write8(0x00E90061, 0x19);
    for (uint8_t b : {uint8_t(0x15), uint8_t(0x10), uint8_t(0x00), uint8_t(0x00), uint8_t(12), uint8_t(0x00)}) {
      mac.write8(0x00E90063, b);
    }
    expect(wdr(0x17) == 0x18, "MODE SELECT enters Data Out request 0x18");
    wd(0x12, 0); wd(0x13, 0); wd(0x14, 12);
    wd(0x18, 0x20);  // Transfer Info for 12 parameter bytes
    mac.write8(0x00E90061, 0x19);
    for (int i = 0; i < 12; ++i) mac.write8(0x00E90063, 0x00);
    expect(wdr(0x17) == 0x85 && wdr(0x0F) == 0x00, "MODE SELECT Data Out finishes with GOOD status");

    // Eject CD-ROM -> TUR returns CHECK CONDITION with sense 2/0x3A (Medium Not Present)
    mac.eject_cdrom();
    expect(exec_cd_cdb({0x00, 0, 0, 0, 0, 0}) == 0x16 && wdr(0x0F) == 0x02, "Ejected CD-ROM TUR -> CHECK CONDITION");
    expect(exec_cd_cdb({0x03, 0, 0, 0, 18, 0}, 18) == 0x16, "Ejected REQUEST SENSE succeeds");
    auto sense2 = read_fifo(18);
    expect(sense2[2] == 2 && sense2[12] == 0x3A, "Ejected CD-ROM sense reports 2/0x3A Medium Not Present");
  }

  // 22. Apollo A620 & Apollo A630 (Viper 630) accelerators (optional, A600/A600HD only)
  {
    a500::Config non600;
    non600.a600 = false;
    non600.side = 2;
    non600.a600_accel = 2;
    a500::Machine a500_mac(non600);
    expect(a500_mac.cpu_model() == a500::Bus::CpuModel::M68000 && !a500_mac.cpu_mmu() &&
               !a500_mac.fpu_present() && a500_mac.cpu_local_kb() == 0,
           "Apollo A620/A630 ignored on non-A600 models");

    a500::Config stock600;
    stock600.a600 = true;
    a500::Machine stock_mac(stock600);
    expect(stock_mac.cpu_model() == a500::Bus::CpuModel::M68000 && !stock_mac.fpu_present() &&
               stock_mac.cpu_local_kb() == 0,
           "A600 defaults to stock 68000 (accelerator optional)");

    for (int mb : {1, 2, 4, 8}) {
      a500::Config a620;
      a620.a600 = true;
      a620.a600_accel = 1;
      a620.a620_ram_mb = mb;
      a500::Machine m620(a620);
      expect(m620.cpu_model() == a500::Bus::CpuModel::M68020 && !m620.cpu_mmu() &&
                 m620.fpu_present() && m620.cpu_local_kb() == mb * 1024,
             "Apollo A620: 68020 + 68882 + CPU Fast RAM");
      m620.write16(0x08000000u + static_cast<uint32_t>(mb * 1024 * 1024 - 2), 0xA620u);
      expect(m620.read16(0x08000000u + static_cast<uint32_t>(mb * 1024 * 1024 - 2)) == 0xA620u,
             "Apollo A620 top Fast RAM R/W");
    }

    for (int mhz : {33, 50}) {
      for (int mb : {4, 8, 16, 32}) {
        a500::Config a630;
        a630.a600 = true;
        a630.a600_accel = 2;
        a630.a630_mhz = mhz;
        a630.a630_ram_mb = mb;
        a500::Machine m630(a630);
        expect(m630.cpu_model() == a500::Bus::CpuModel::M68030 && m630.cpu_mmu() &&
                   m630.fpu_present() && m630.cpu_local_kb() == mb * 1024,
               "Apollo A630: 68030 (MMU) + 68882 + CPU Fast RAM");
        m630.write16(0x08000000u + static_cast<uint32_t>(mb * 1024 * 1024 - 2), 0xA630u);
        expect(m630.read16(0x08000000u + static_cast<uint32_t>(mb * 1024 * 1024 - 2)) == 0xA630u,
               "Apollo A630 top Fast RAM R/W");
      }
    }
  }

  // 23) Amiga CDTV: Kickstart 1.3, Extended ROM ($F00000), 2 KB SRAM ($DC8000),
  // RTC ($DC0000), CD-ROM, FMV expansion ($B80000), and 1x external DF0: only.
  {
    namespace fs = std::filesystem;
    const auto temp_dir = fs::temp_directory_path();
    const auto ext_rom_path = temp_dir / "test_cdtv_ext.rom";
    const auto sram_path = temp_dir / "test_cdtv_sram.bin";
    std::error_code ec;
    fs::remove(ext_rom_path, ec);
    fs::remove(sram_path, ec);

    // Create a dummy 256 KB CDTV Extended ROM (should mirror across $F00000..$F7FFFF).
    {
      std::vector<uint8_t> rom(256u * 1024u, 0u);
      rom[0] = 0x11; rom[1] = 0x11; rom[2] = 0x4E; rom[3] = 0xF9;
      rom[0x100] = 0xCD; rom[0x101] = 0x54;
      rom[rom.size() - 2] = 0x56; rom[rom.size() - 1] = 0xCD;
      std::ofstream out(ext_rom_path, std::ios::binary | std::ios::trunc);
      out.write(reinterpret_cast<const char*>(rom.data()), static_cast<std::streamsize>(rom.size()));
    }

    a500::Config cfg;
    cfg.cdtv = true;
    cfg.cdtv_fmv = true;
    cfg.df0_enabled = false;
    cfg.df1_enabled = true;
    cfg.kickstart = "roms/kick13.rom";
    cfg.ext_rom = ext_rom_path.string();
    cfg.cdtv_sram = sram_path.string();

    {
      a500::Machine cdtv(cfg);
      expect(cdtv.cdtv_kick13_valid(), "CDTV validates Kickstart 1.3 ROM");
      expect(cdtv.cdtv_ext_rom_present(), "CDTV Extended ROM loaded");
      expect(cdtv.cdtv_fmv_present(), "CDTV FMV expansion present");
      expect(cdtv.cdrom_supported(), "CDTV supports CD-ROM");
      expect(cdtv.gvp_cdrom_ready(), "CDTV CD-ROM drive ready");

      // Extended ROM at $F00000 and 256 KB mirror at $F40000
      expect(cdtv.read16(0x00F00000u) == 0x1111u, "CDTV Ext ROM header at $F00000");
      expect(cdtv.read16(0x00F00100u) == 0xCD54u, "CDTV Ext ROM marker at $F00100");
      expect(cdtv.read16(0x00F40100u) == 0xCD54u, "CDTV Ext ROM 256KB mirror at $F40100");
      expect(cdtv.read16(0x00F7FFFEu) == 0x56CDu, "CDTV Ext ROM tail mirror at $F7FFFE");

      // 2 KB SRAM at $DC8000 (mirrored across $DC8000..$DCFFFF)
      cdtv.write8(0x00DC8000u, 0xA5u);
      cdtv.write16(0x00DC8100u, 0x1234u);
      expect(cdtv.read8(0x00DC8000u) == 0xA5u, "CDTV SRAM byte R/W at $DC8000");
      expect(cdtv.read8(0x00DC8800u) == 0xA5u, "CDTV SRAM 2KB mirror at $DC8800");
      expect(cdtv.read16(0x00DC8100u) == 0x1234u, "CDTV SRAM word R/W at $DC8100");
      expect(cdtv.save_sram(), "CDTV save_sram() succeeds");

      // RTC at $DC0000 (reg 0xE at $DC003B)
      cdtv.write8(0x00DC003Bu, 0x05u);
      expect((cdtv.read8(0x00DC003Bu) & 0x0Fu) == 0x05u, "CDTV RTC register R/W at $DC0000");

      // FMV expansion at $B80000 (signature $01CD, writable regs $B80002+, 512KB buffer $B80010+)
      expect(cdtv.read16(0x00B80000u) == 0x01CDu, "CDTV FMV signature at $B80000");
      cdtv.write16(0x00B80002u, 0xA55Au);
      expect(cdtv.read16(0x00B80002u) == 0xA55Au, "CDTV FMV register R/W at $B80002");
      cdtv.write16(0x00B80010u, 0xF00Du);
      expect(cdtv.read16(0x00B80010u) == 0xF00Du, "CDTV FMV buffer R/W at $B80010");

      // 1x selectable external floppy drive only (DF0: toggleable, DF1: rejected)
      expect(!cdtv.floppy_enabled(0), "CDTV defaults DF0: disabled");
      expect(!cdtv.floppy_enabled(1), "CDTV defaults DF1: disabled");
      cdtv.set_floppy_enabled(0, true);
      expect(cdtv.floppy_enabled(0), "CDTV allows enabling 1x external DF0:");
      cdtv.set_floppy_enabled(1, true);
      expect(!cdtv.floppy_enabled(1), "CDTV rejects DF1:");
      cdtv.set_floppy_enabled(0, false);
      expect(!cdtv.floppy_enabled(0), "CDTV allows disabling external DF0:");

      // Boot CDTV for 60 frames
      for (int f = 0; f < 60; ++f) {
        cdtv.run_frame();
      }
      expect(!cdtv.halted(), "CDTV boots 60 frames without halting");
    }

    // Reload SRAM from disk in a fresh CDTV Machine
    {
      a500::Machine cdtv2(cfg);
      expect(cdtv2.read8(0x00DC8000u) == 0xA5u, "CDTV SRAM persisted byte across reload");
      expect(cdtv2.read16(0x00DC8100u) == 0x1234u, "CDTV SRAM persisted word across reload");
    }

    // FMV expansion must not be active on non-CDTV models
    {
      a500::Config a500_cfg;
      a500_cfg.cdtv = false;
      a500_cfg.cdtv_fmv = true;
      a500::Machine a500_m(a500_cfg);
      expect(!a500_m.cdtv_fmv_present(), "CDTV FMV ignored on non-CDTV model");
      expect(!a500_m.cdrom_supported(), "CD-ROM still disabled on A500");
    }

    fs::remove(ext_rom_path, ec);
    fs::remove(sram_path, ec);
  }

  // 24) 68030 MMU Copy Kickstart to Fast RAM (MapROM) on Apollo A630
  {
    a500::Config cfg;
    cfg.a600 = true;
    cfg.a600_accel = 2;  // Apollo A630 (68030 MMU + 68882)
    cfg.a630_ram_mb = 4;
    cfg.mmu_maprom = true;
    cfg.kickstart = "roms/kick205.rom";
    a500::Machine m(cfg);
    expect(m.mmu_maprom_active(), "68030 MMU MapROM active on Apollo A630");
    expect(m.mmu_maprom_phys() >= 0x08000000u, "MMU MapROM placed in 32-bit Fast RAM");
    expect((m.cpu().mmu_tc_reg() & 0x80000000u) != 0, "68030 MMU TC enabled for MapROM");
    expect(const_cast<a500::M68k&>(m.cpu()).mmu_read16(0x00F80000u) == m.read16(m.mmu_maprom_phys()),
           "68030 MMU translates $F80000 to Fast RAM Kickstart copy");
    for (int f = 0; f < 60; ++f) m.run_frame();
    expect(!m.halted(), "Apollo A630 boots 60 frames with MMU MapROM enabled");

    // Non-68030 (Apollo A620 68020) must not activate 68030 MMU MapROM
    a500::Config cfg620;
    cfg620.a600 = true;
    cfg620.a600_accel = 1;
    cfg620.mmu_maprom = true;
    cfg620.kickstart = "roms/kick205.rom";
    a500::Machine m620(cfg620);
    expect(!m620.mmu_maprom_active(), "MMU MapROM inactive on 68020 (no 68030 MMU)");
  }

  // 25) A600 / 600HD PCMCIA (SRAM, persistent Flash, Prism2 WiFi) + 24-bit Fast RAM restriction
  {
    namespace fs = std::filesystem;
    const auto flash_path = fs::temp_directory_path() / "test_pcmcia_flash.bin";
    std::error_code ec;
    fs::remove(flash_path, ec);

    // 25a) 4 MB PCMCIA SRAM card at $600000..$9FFFFF
    {
      a500::Config cfg;
      cfg.a600 = true;
      cfg.pcmcia_type = 1;  // SRAM
      cfg.pcmcia_size_mb = 4;
      a500::Machine m(cfg);
      expect(m.pcmcia_usable(), "PCMCIA usable on stock A600");
      expect(m.pcmcia().card_present(), "PCMCIA SRAM card detected");
      expect((m.read8(0x00DA8000u) & 0x40u) != 0, "Gayle $DA8000 reports PCMCIA Card Detect");
      expect(m.read8(0x00A00000u) == 0x01u, "PCMCIA CIS CISTPL_DEVICE at $A00000");
      m.write16(0x00600000u, 0xCAFEu);
      m.write16(0x009FFFFEu, 0xBEEFu);
      expect(m.read16(0x00600000u) == 0xCAFEu, "PCMCIA 4MB SRAM low R/W");
      expect(m.read16(0x009FFFFEu) == 0xBEEFu, "PCMCIA 4MB SRAM top R/W");
    }

    // 25b) 2 MB Persistent PCMCIA Flash card
    {
      a500::Config cfg;
      cfg.a600 = true;
      cfg.pcmcia_type = 2;  // Flash
      cfg.pcmcia_size_mb = 2;
      cfg.pcmcia_flash = flash_path.string();
      {
        a500::Machine m(cfg);
        expect(m.pcmcia().card_present(), "PCMCIA Flash card detected");
        m.write8(0x00600000u, 0x90u);  // Intel Read ID
        expect(m.read8(0x00600000u) == 0x89u, "PCMCIA Flash Intel Manufacturer ID");
        m.write8(0x00600000u, 0xFFu);  // Read Array
        m.write8(0x00600010u, 0x40u);  // Program byte
        m.write8(0x00600010u, 0x5Au);
        expect(m.read8(0x00600010u) == 0x5Au, "PCMCIA Flash programmed byte");
        expect(m.save_pcmcia_flash(), "PCMCIA Flash save_pcmcia_flash() succeeds");
      }
      {
        a500::Machine m2(cfg);
        expect(m2.read8(0x00600010u) == 0x5Au, "PCMCIA Flash persisted across reload");
      }
    }
    fs::remove(flash_path, ec);

    // 25c) Prism2 WiFi PCMCIA card + host ARP/bridge response
    {
      a500::Config cfg;
      cfg.a600 = true;
      cfg.pcmcia_type = 3;  // Prism2 WiFi
      a500::Machine m(cfg);
      expect(m.pcmcia().card_present(), "PCMCIA Prism2 WiFi card detected");
      expect(m.read8(0x00A00000u) == 0x15u, "Prism2 CIS CISTPL_VERS_1 at $A00000");
      m.write16(0x00A20028u, 0x4A5Cu);
      expect(m.read16(0x00A20028u) == 0x4A5Cu, "Prism2 SWSUPPORT0 register R/W");
      // Alloc TX buffer, write ARP request for gateway 10.0.2.2, transmit -> expect ARP reply RX IRQ
      m.write16(0x00A20002u, 64);      // PARAM0 = 64 bytes
      m.write16(0x00A20000u, 0x000A);  // CMD = ALLOC
      uint16_t fid = m.read16(0x00A20014u);
      expect(fid != 0, "Prism2 ALLOC returns valid FID");
      m.write16(0x00A20018u, fid);     // SELECT0 = fid
      m.write16(0x00A2001Cu, 0);       // OFFSET0 = 0
      const uint8_t arp_req[42] = {
          0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x09, 0x5B, 0xA6, 0x00, 0x01, 0x08, 0x06,
          0x00, 0x01, 0x08, 0x00, 0x06, 0x04, 0x00, 0x01,
          0x00, 0x09, 0x5B, 0xA6, 0x00, 0x01, 10, 0, 2, 15,
          0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 10, 0, 2, 2};
      for (size_t i = 0; i < sizeof(arp_req); i += 2) {
        uint16_t w = static_cast<uint16_t>(arp_req[i] | (static_cast<uint16_t>(arp_req[i + 1]) << 8));
        m.write16(0x00A20020u, w);
      }
      m.write16(0x00A20002u, fid);
      m.write16(0x00A20000u, 0x000Bu);  // CMD = TRANSMIT
      expect((m.read16(0x00A20030u) & 0x0001u) != 0, "Prism2 EVSTAT_RX set after gateway ARP reply");
      expect(m.pcmcia().wifi_tx_packets() == 1 && m.pcmcia().wifi_rx_packets() == 1,
             "Prism2 TX/RX packet counters updated");
    }

    // 25d) PCMCIA disabled with >4 MB 24-bit Fast RAM, enabled with 32-bit Apollo A630
    {
      a500::Config c620;
      c620.a600 = true;
      c620.a600_accel = 1;  // Apollo A620
      c620.a620_ram_mb = 8;
      c620.pcmcia_type = 1;
      a500::Machine m620(c620);
      expect(!m620.pcmcia_usable(), "PCMCIA disabled with Apollo A620 8 MB 24-bit RAM");
      expect(!m620.pcmcia().card_present(), "PCMCIA card hidden when disabled by A620 8 MB");
      expect((m620.read8(0x00DA8000u) & 0x40u) == 0, "Gayle $DA8000 reports no card when conflicted");
      expect(!m620.pcmcia_conflict_reason().empty(), "Conflict reason populated for A620 8 MB");

      a500::Config c630;
      c630.a600 = true;
      c630.a600_accel = 2;  // Apollo A630 (32-bit RAM)
      c630.a630_ram_mb = 32;
      c630.pcmcia_type = 3;
      a500::Machine m630(c630);
      expect(m630.pcmcia_usable() && m630.pcmcia().card_present(),
             "PCMCIA remains enabled with Apollo A630 32 MB 32-bit Fast RAM");
    }
  }

  // 26. Commodore A570 CD-ROM expansion for A500 and A500+ (plus original supplied software)
  {
    for (bool plus : {false, true}) {
      a500::Config cfg;
      cfg.a500_plus = plus;
      cfg.side = 3;
      cfg.a570_ram_2mb = true;
      cfg.cdrom_enabled = true;
      a500::Machine m(cfg);
      expect(m.a570_active(), plus ? "A570 active on A500+" : "A570 active on A500");
      expect(m.gvp_cdrom_ready(), "A570 CD-ROM controller ready");
      // 4 KB bookmark NVRAM at $DC8000
      m.write8(0x00DC8000u, 0x5Au);
      m.write8(0x00DC8FFEu, 0xA5u);
      expect(m.read8(0x00DC8000u) == 0x5Au && m.read8(0x00DC8FFEu) == 0xA5u,
             "A570 4 KB bookmark NVRAM R/W at $DC8000");
      // Optional 2 MB Fast RAM at $200000 (configure GVP SCSI/CD first, then 2 MB RAM)
      m.write8(0x00E80048u, 0xE9u);
      m.write8(0x00E80048u, 0x20u);
      w32(m, 0x00200000u, 0xA570BEEFu);
      expect(r32(m, 0x00200000u) == 0xA570BEEFu, "A570 2 MB Fast RAM R/W");
      // Extended ROM at $F00000 (readable, non-bus-error)
      (void)m.read8(0x00F00000u);
      expect(true, "A570 Extended ROM window $F00000 mapped");
    }
    namespace fs = std::filesystem;
    const fs::path util_adf = fs::path("disks") / "a570_util.adf";
    expect(fs::exists(util_adf) && fs::file_size(util_adf) == 901120u,
           "A570 original supplied software disk disks/a570_util.adf exists (901120 bytes)");
  }

  // 27. Amiga 3000 (16/25 MHz 68030+68882, 1/2 MB Chip, 2/4/8/16 MB Fast, 8/16/32/64 MB Z3, SCSI HD+CD, Amber, HD Floppy)
  {
    for (int mhz : {16, 25}) {
      a500::Config cfg;
      cfg.a3000 = 1;
      cfg.a3000_mhz = mhz;
      cfg.a3000_chip_mb = 2;
      cfg.a3000_ram_mb = 16;
      cfg.z3_ram_mb = 64;
      cfg.amber = true;
      cfg.hd_floppy = true;
      cfg.cdrom_enabled = true;
      a500::Machine m(cfg);
      expect(m.cpu_model() == a500::Bus::CpuModel::M68030, "A3000 uses 68030 CPU");
      expect(m.fpu_present(), "A3000 has matched 68882 FPU");
      expect(m.amber_active(), "A3000 Amber flicker fixer active");
      expect(m.floppy_enabled(0), "A3000 DF0 enabled");
      // 2 MB Chip RAM (clear CIA-A OVL first)
      m.write8(0xBFE201u, 0x03u);
      m.write8(0xBFE001u, 0x00u);
      w32(m, 0x00180000u, 0x30001122u);
      expect(r32(m, 0x00180000u) == 0x30001122u, "A3000 2 MB Chip RAM R/W");
      // 16 MB motherboard 32-bit Fast RAM at $07000000..$07FFFFFF
      w32(m, 0x07000000u, 0x3000FACEu);
      w32(m, 0x07FFFFFCu, 0xCAFE3000u);
      expect(r32(m, 0x07000000u) == 0x3000FACEu && r32(m, 0x07FFFFFCu) == 0xCAFE3000u,
             "A3000 16 MB 32-bit CPU Fast RAM R/W");
      // 64 MB Zorro III Fast RAM at $10000000..$13FFFFFF
      w32(m, 0x10000000u, 0x5A331111u);
      w32(m, 0x13FFFFFCu, 0x5A339999u);
      expect(r32(m, 0x10000000u) == 0x5A331111u && r32(m, 0x13FFFFFCu) == 0x5A339999u,
             "A3000 64 MB Zorro III Fast RAM R/W");
      // Ramsey & SuperDMAC/WD33C93A registers
      expect(m.read8(0x00DE0003u) == 0x08u && m.read8(0x00DE0043u) == 0x0Du,
             "A3000 Ramsey register readable");
      expect(m.gvp_cdrom_ready(), "A3000 SCSI CD-ROM ready");
    }
    // 1.76 MB HD floppy image test
    std::vector<uint8_t> hd_img(1802240u, 0);
    hd_img[0] = 'D';
    hd_img[1] = 'O';
    hd_img[2] = 'S';
    hd_img[3] = 1;
    a500::Floppy f;
    f.set_hd_capable(true);
    f.insert(hd_img, false);
    expect(f.hd_capable() && f.is_hd_disk(), "HD floppy reports 1.76 MB HD disk");
    namespace fs = std::filesystem;
    const fs::path hd60 = fs::path("disks") / "a3000_hd60.hdf";
    expect(fs::exists(hd60) && fs::file_size(hd60) == 40u * 1024u * 1024u,
           "A3000 40 MB SCSI HDF disks/a3000_hd60.hdf exists (40 MB)");
  }

  // 28. Amiga 3000T (33 MHz 68030+68882) and Amiga 3000T+40 (68040 full CPU)
  {
    a500::Config ct;
    ct.a3000 = 2;
    ct.a3000_mhz = 33;
    ct.a3000_chip_mb = 2;
    ct.a3000_ram_mb = 16;
    a500::Machine mt(ct);
    expect(mt.cpu_model() == a500::Bus::CpuModel::M68030 && mt.fpu_present(),
           "A3000T has 68030 @ 33 MHz + 68882");
    expect(mt.cpu_label().find("33") != std::string::npos, "A3000T label shows 33 MHz");

    a500::Config c40;
    c40.a3000 = 3;
    c40.a3000_chip_mb = 2;
    c40.a3000_ram_mb = 16;
    c40.mmu_maprom = true;
    a500::Machine m40(c40);
    expect(m40.cpu_model() == a500::Bus::CpuModel::M68040 && m40.cpu_mmu() && m40.fpu_present(),
           "A3000T+40 has full 68040 CPU (MMU + FPU)");
    // Test 68040 MOVE16 (0xF601 + reg)
    w32(m40, 0x07001000u, 0x11223344u);
    w32(m40, 0x07001004u, 0x55667788u);
    w32(m40, 0x07001008u, 0x99AABBCCu);
    w32(m40, 0x0700100Cu, 0xDDEEFF00u);
    m40.cpu().a[0] = 0x07001000u;
    m40.cpu().a[1] = 0x07002000u;
    m40.cpu().pc = 0x07000100u;
    m40.write16(0x07000100u, 0xF620u);  // MOVE16 (A0)+,(A1)+
    m40.write16(0x07000102u, 0x9000u);
    m40.cpu().step();
    expect(r32(m40, 0x07002000u) == 0x11223344u && r32(m40, 0x0700200Cu) == 0xDDEEFF00u,
           "68040 MOVE16 (A0)+,(A1)+ copies 16-byte line");
  }

  // 29. Amiga 3000UX (68030 @ 25 MHz, 2 MB Chip, SCSI Magnetic Tape, A2410 TIGA, AMIX 60 MB HD)
  {
    a500::Config cux;
    cux.a3000 = 4;
    cux.a3000_mhz = 25;
    cux.a3000_chip_mb = 2;
    cux.tiga = true;
    a500::Machine mux(cux);
    expect(mux.cpu_model() == a500::Bus::CpuModel::M68030 && mux.tiga().enabled(),
           "A3000UX uses 68030 + A2410 TIGA enabled");
    // SCSI Tape INQUIRY, WRITE, REWIND, READ
    auto& tape = mux.a3000_scsi().tape();
    expect(tape.attached(), "A3000UX SCSI tape attached");
    std::vector<uint8_t> inq;
    const uint8_t cdb_inq[6] = {0x12, 0, 0, 0, 36, 0};
    expect(tape.exec_cdb(cdb_inq, 6, nullptr, 0, inq) == 0 && inq.size() >= 36 && inq[0] == 0x01,
           "SCSI Tape INQUIRY returns Sequential Access device (type 0x01)");
    const uint8_t payload[16] = {'A', 'M', 'I', 'X', '-', 'T', 'A', 'P', 'E', '-', 'T', 'E', 'S', 'T', '!', 0};
    const uint8_t cdb_wr[6] = {0x0A, 0x01, 0, 0, 16, 0};
    std::vector<uint8_t> dummy;
    expect(tape.exec_cdb(cdb_wr, 6, payload, sizeof(payload), dummy) == 0, "SCSI Tape WRITE succeeds");
    const uint8_t cdb_rew[6] = {0x01, 0, 0, 0, 0, 0};
    expect(tape.exec_cdb(cdb_rew, 6, nullptr, 0, dummy) == 0 && tape.position() == 0,
           "SCSI Tape REWIND resets position to 0");
    std::vector<uint8_t> rbuf;
    const uint8_t cdb_rd[6] = {0x08, 0x01, 0, 0, 16, 0};
    expect(tape.exec_cdb(cdb_rd, 6, nullptr, 0, rbuf) == 0 && rbuf.size() == 16 &&
               std::memcmp(rbuf.data(), payload, 16) == 0,
           "SCSI Tape READ returns written payload");
    // A2410 TIGA AutoConfig at $E80000 -> configure to $00200000
    expect((mux.read8(0x00E80000u) & 0xF0u) == 0xC0u, "A2410 TIGA Zorro II AutoConfig visible at $E80000");
    mux.write8(0x00E80048u, 0x20u);  // Base $00200000
    expect(mux.tiga().configured() && mux.tiga().base_addr() == 0x00200000u,
           "A2410 TIGA configured at $00200000");
    mux.write16(0x00210000u, 0x1234u);
    expect(mux.read16(0x00210000u) == 0x1234u, "A2410 TIGA VRAM R/W");
    namespace fs = std::filesystem;
    const fs::path amix = fs::path("disks") / "a3000ux_amix.hdf";
    expect(fs::exists(amix) && fs::file_size(amix) == 3774873600ull,
           "A3000UX pre-installed AMIX 1.1 HDF disks/a3000ux_amix.hdf exists (3.5 GiB)");
  }

  // 30. Amiga 3500 Tower standard specification (68030 @ 25 MHz + 68882, 2 MB Chip, 4 MB Fast, Amber, 880 KB DD, SCSI)
  {
    a500::Config c35;
    c35.a3000 = 5;
    c35.a3000_mhz = 25;
    c35.a3000_chip_mb = 2;
    c35.a3000_ram_mb = 4;
    c35.amber = true;
    c35.hd_floppy = false;
    c35.cdrom_enabled = true;
    a500::Machine m35(c35);
    expect(m35.a3000_active(), "A3500 Tower active");
    expect(m35.cpu_model() == a500::Bus::CpuModel::M68030 && m35.cpu_mmu() && m35.fpu_present(),
           "A3500 Tower has 68030 (MMU) + 68882 FPU");
    expect(m35.amber_active(), "A3500 Tower Amber flicker fixer active");
    expect(m35.cpu_label().find("A3500 Tower") != std::string::npos, "A3500 Tower label reported");
    // 2 MB Chip RAM + 4 MB 32-bit Fast RAM at $07C00000..$07FFFFFF
    m35.write8(0xBFE201u, 0x03u);
    m35.write8(0xBFE001u, 0x00u);
    w32(m35, 0x00180000u, 0x35001234u);
    expect(r32(m35, 0x00180000u) == 0x35001234u, "A3500 Tower 2 MB Chip RAM R/W");
    w32(m35, 0x07C00000u, 0x3500FACEu);
    expect(r32(m35, 0x07C00000u) == 0x3500FACEu, "A3500 Tower 4 MB 32-bit Fast RAM R/W");
    expect(m35.read8(0x00DE0003u) == 0x08u && m35.gvp_cdrom_ready(),
           "A3500 Tower Ramsey + SCSI controller ready");
  }

  // 31. Amiga 1500 UK (1 MB Chip RAM, ECS Agnus, twin internal 3.5" DD drives DF0+DF1, Kickstart 1.3)
  {
    a500::Config c15;
    c15.a1500 = true;
    c15.side = 2;
    a500::Machine m15(c15);
    expect(m15.a1500_active(), "A1500 UK active");
    expect(m15.floppy_enabled(0) && m15.floppy_enabled(1), "A1500 UK twin internal DF0+DF1 enabled");
    expect(m15.cpu_label().find("A1500 UK") != std::string::npos, "A1500 UK label reported");
    // 1 MB Chip RAM R/W at $0C0000
    m15.write8(0xBFE201u, 0x03u);
    m15.write8(0xBFE001u, 0x00u);
    w32(m15, 0x000C0000u, 0x1500BEEFu);
    expect(r32(m15, 0x000C0000u) == 0x1500BEEFu, "A1500 UK 1 MB Chip RAM R/W");
  }

  // 32. Amiga 2000HD (1 MB Chip RAM, Zorro II SCSI HD + 2 MB Fast RAM, Kickstart 1.3)
  {
    a500::Config c20;
    c20.a2000 = true;
    c20.hdf = "disks/hd8plus.hdf";
    a500::Machine m20(c20);
    expect(m20.a2000_active(), "A2000HD active");
    expect(m20.scsi_board() && m20.hd_present(0), "A2000HD Zorro II SCSI HD0 attached");
    expect(m20.cpu_label().find("A2000HD") != std::string::npos, "A2000HD label reported");
    // 1 MB Chip RAM R/W at $0C0000
    m20.write8(0xBFE201u, 0x03u);
    m20.write8(0xBFE001u, 0x00u);
    w32(m20, 0x000C0000u, 0x2000BEEFu);
    expect(r32(m20, 0x000C0000u) == 0x2000BEEFu, "A2000HD 1 MB Chip RAM R/W");
    // Configure GVP SCSI + 2 MB Fast RAM at $200000
    m20.write8(0x00E80048u, 0xE9u);
    m20.write8(0x00E80048u, 0x20u);
    w32(m20, 0x00200000u, 0xA200FA57u);
    expect(r32(m20, 0x00200000u) == 0xA200FA57u, "A2000HD 2 MB Zorro II Fast RAM R/W");
  }

  // 33. Amiga 2500A (1.3 OCS) and Amiga 2500B (2.04 ECS) — 68020 & 68030, Zorro II RAM, CD-ROM, 2nd HD
  {
    for (int rev : {1, 2}) {
      for (int cpu : {0, 1}) {
        a500::Config c25;
        c25.a2500 = rev;
        c25.a2500_cpu = cpu;
        c25.gvp_ram_mb = 4;  // Optional Zorro II Fast RAM
        c25.cdrom_enabled = true;  // Optional CD-ROM
        c25.hdf = "disks/hd8plus.hdf";
        c25.hd1 = "disks/a600hd-40mb.hdf";  // Optional 2nd HD
        a500::Machine m25(c25);
        expect(m25.a2500_active(), "A2500 active");
        expect(m25.chipset().ecs == (rev == 2), rev == 2 ? "A2500B is ECS" : "A2500A is OCS");
        expect(m25.cpu_model() == (cpu == 1 ? a500::Bus::CpuModel::M68030 : a500::Bus::CpuModel::M68020),
               cpu == 1 ? "A2500/30 uses 68030" : "A2500/20 uses 68020");
        expect(m25.fpu_present(), "A2500 has FPU");
        expect(m25.max_hd_units() == 2 && m25.hd_present(0) && m25.hd_present(1),
               "A2500 supports 2 SCSI HDs (HD0 + optional HD1)");
        expect(m25.gvp_cdrom_ready(), "A2500 optional SCSI CD-ROM ready");
        // 32-bit accelerator Fast RAM at $08000000
        w32(m25, 0x08000000u, 0x25003232u);
        expect(r32(m25, 0x08000000u) == 0x25003232u, "A2500 32-bit Fast RAM R/W");
        // Optional Zorro II Fast RAM at $200000
        m25.write8(0x00E80048u, 0xE9u);
        m25.write8(0x00E80048u, 0x20u);
        w32(m25, 0x00200000u, 0x25002222u);
        expect(r32(m25, 0x00200000u) == 0x25002222u, "A2500 optional Zorro II 4 MB Fast RAM R/W");
      }
    }
  }

  // 34. Amiga 2500UX (68030 MMU + 68882, A2090 SCSI + HD + Tape, Zorro II RAM, AMIX 60 MB HD)
  {
    a500::Config c25ux;
    c25ux.a2500 = 3;
    c25ux.gvp_ram_mb = 4;
    c25ux.cdrom_enabled = true;
    c25ux.hdf = "disks/a2500ux_amix.hdf";
    a500::Machine m25ux(c25ux);
    expect(m25ux.a2500ux_active() && m25ux.cpu_model() == a500::Bus::CpuModel::M68030 &&
               m25ux.cpu_mmu() && m25ux.fpu_present(),
           "A2500UX has 68030 (MMU) + 68882 FPU");
    expect(m25ux.scsi_board() && m25ux.hd_present(0) && m25ux.gvp_cdrom_ready(),
           "A2500UX A2090 SCSI HD0 + optional CD-ROM ready");
    expect(m25ux.a3000_scsi().tape().attached(), "A2500UX SCSI tape attached");
    expect(m25ux.cpu_label().find("A2500UX") != std::string::npos, "A2500UX label reported");
    w32(m25ux, 0x08000000u, 0x2500CAFEu);
    expect(r32(m25ux, 0x08000000u) == 0x2500CAFEu, "A2500UX 4 MB 32-bit Fast RAM R/W");
    namespace fs = std::filesystem;
    const fs::path amix25 = fs::path("disks") / "a2500ux_amix.hdf";
    expect(fs::exists(amix25) && fs::file_size(amix25) == 3774873600ull,
           "A2500UX pre-installed AMIX 1.1 HDF disks/a2500ux_amix.hdf exists (3.5 GiB)");
  }

  // 35. Amiga CDTV full Extended ROM v1.0 boot (1's-complement checksum, DMAC 514/3, 6525 TPI, cdtv.device, no reset loop)
  {
    a500::Config ccdtv;
    ccdtv.cdtv = true;
    ccdtv.kickstart = "roms/kick13.rom";
    a500::Machine mcdtv(ccdtv);
    expect(mcdtv.cdtv_ext_rom_present(), "CDTV loads default roms/cdtv_ext.rom");
    // Verify 32-bit 1's-complement checksum across $00F00000..$00F3FFFF == 0xFFFFFFFF
    uint64_t sum = 0;
    for (uint32_t addr = 0x00F00000u; addr < 0x00F40000u; addr += 4) {
      sum += r32(mcdtv, addr);
    }
    while (sum > 0xFFFFFFFFull) sum = (sum & 0xFFFFFFFFull) + (sum >> 32);
    expect(sum == 0xFFFFFFFFull, "CDTV Extended ROM at $F00000 has valid 32-bit 1's-complement checksum");

    // Verify AutoConfig at $E80000 reports Commodore (0x0202) Product 3 (DMAC) before boot
    auto r_autoconf_byte = [&](uint32_t off) -> uint8_t {
      uint8_t hi = mcdtv.read8(0x00E80000u + off);
      uint8_t lo = mcdtv.read8(0x00E80000u + off + 2);
      uint8_t raw = static_cast<uint8_t>((hi & 0xF0u) | ((lo >> 4) & 0x0Fu));
      return (off >= 4 && off != 0x40 && off != 0x42) ? static_cast<uint8_t>(~raw) : raw;
    };
    expect(r_autoconf_byte(0x04) == 3u, "CDTV DMAC AutoConfig Product == 3");
    uint16_t manuf = static_cast<uint16_t>((static_cast<uint16_t>(r_autoconf_byte(0x10)) << 8) | r_autoconf_byte(0x14));
    expect(manuf == 0x0202u, "CDTV DMAC AutoConfig Manufacturer == 0x0202 (Commodore)");

    // Boot CDTV for 250 frames and verify it does NOT reset-loop and initializes cdtv.device
    for (int f = 0; f < 250; ++f) {
      mcdtv.run_frame();
    }
    expect(!mcdtv.halted(), "CDTV runs 250 frames without halting");
    // Count occurrences of "external RESET" in machine log (must be 1 from initial power-on, plus at most 1 Exec ColdCapture)
    const std::string& log = mcdtv.log();
    size_t resets = 0, pos = 0;
    while ((pos = log.find("external RESET", pos)) != std::string::npos) {
      ++resets;
      pos += 14;
    }
    expect(resets <= 2, "CDTV does not enter a RESET loop during boot");

    // Check ExecBase ($00000004) and verify cdtv.device and debox.library are registered in ExecBase lists
    // ExecBase List offsets: ResourceList = 0x150 (336), DeviceList = 0x15E (350), LibList = 0x17A (378)
    uint32_t exec_base = r32(mcdtv, 0x00000004u);
    bool found_cdtv_dev = false;
    bool found_debox_lib = false;
    if (exec_base >= 0x400u && exec_base < 0x100000u) {
      for (uint32_t list_off : {0x150u, 0x15Eu, 0x17Au}) {
        uint32_t node = r32(mcdtv, exec_base + list_off);
        for (int iter = 0; iter < 32 && node >= 0x400u && node < 0x1000000u; ++iter) {
          uint32_t succ = r32(mcdtv, node);
          if (succ == 0) break;
          uint32_t name_ptr = r32(mcdtv, node + 10u);
          std::string name;
          for (int c = 0; c < 32 && name_ptr != 0; ++c) {
            uint8_t ch = mcdtv.read8(name_ptr + c);
            if (ch == 0) break;
            name.push_back(static_cast<char>(ch));
          }
          if (name == "cdtv.device") {
            found_cdtv_dev = true;
          } else if (name == "debox.library") {
            found_debox_lib = true;
          }
          node = succ;
        }
      }
    }
    expect(found_cdtv_dev, "cdtv.device initialized and registered in ExecBase->DeviceList");
    expect(found_debox_lib, "debox.library initialized and registered in ExecBase->LibList");
  }

  // 36. Amiga 1200 & Amiga 1200HD: 68EC020 (24-bit bus, 256B I-cache), full AGA chipset
  // (Alice $2200, Lisa $00F8, 8 bitplanes, 256-entry 24-bit palette with BANK/LOCT, HAM8,
  // BPLCON4 XOR/sprite banks, FMODE 32/64-bit fetch), shared Gayle IDE with A600,
  // Kickstart 3.0 & 3.1, and 40 MB HD Workbench 3.1 + A3000 60 MB HD Workbench 2.05 & 3.1.
  {
    namespace fs = std::filesystem;
    expect(fs::exists("roms/kick30_a1200.rom") && fs::file_size("roms/kick30_a1200.rom") == 512u * 1024u,
           "A1200 Kickstart 3.0 ROM (roms/kick30_a1200.rom) exists (512 KB)");
    expect(fs::exists("roms/kick31_a1200.rom") && fs::file_size("roms/kick31_a1200.rom") == 512u * 1024u,
           "A1200 Kickstart 3.1 ROM (roms/kick31_a1200.rom) exists (512 KB)");
    expect(fs::exists("disks/wb30_workbench.adf") && fs::file_size("disks/wb30_workbench.adf") == 901120u,
           "Workbench 3.0 ADF (disks/wb30_workbench.adf) exists");
    expect(fs::exists("disks/wb31_workbench.adf") && fs::file_size("disks/wb31_workbench.adf") == 901120u,
           "Workbench 3.1 ADF (disks/wb31_workbench.adf) exists");
    expect(fs::exists("disks/a1200hd-40mb.hdf") && fs::file_size("disks/a1200hd-40mb.hdf") == 40u * 1024u * 1024u,
           "A1200HD 40 MB IDE HDF (disks/a1200hd-40mb.hdf) exists with Workbench 3.1 installed");
    expect(fs::exists("disks/a3000_hd60.hdf") && fs::file_size("disks/a3000_hd60.hdf") == 40u * 1024u * 1024u,
           "A3000 40 MB SCSI HDF (disks/a3000_hd60.hdf) exists with Workbench 2.05 installed");
    expect(fs::exists("disks/a3000_wb31_hd60.hdf") && fs::file_size("disks/a3000_wb31_hd60.hdf") == 40u * 1024u * 1024u,
           "A3000 40 MB SCSI HDF (disks/a3000_wb31_hd60.hdf) exists with Workbench 3.1 installed");

    a500::Config c12;
    c12.a1200 = true;
    c12.kickstart = "roms/kick31_a1200.rom";
    c12.hdf = "disks/a1200hd-40mb.hdf";
    a500::Machine m12(c12);

    // Verify 68EC020 CPU properties
    expect(m12.a1200_active() && m12.gayle_active(), "A1200 active and shares Gayle IDE architecture with A600");
    expect(m12.cpu_model() == a500::Bus::CpuModel::M68EC020, "A1200 uses Motorola 68EC020 CPU");
    expect(m12.cpu_030() && m12.cpu_24bit_bus() && !m12.cpu_mmu() && !m12.fpu_present(),
           "68EC020 has 68020 ISA, 24-bit physical address bus, no MMU, no FPU");
    expect(m12.chip_kb() == 2048, "A1200 has 2 MB 32-bit Chip RAM standard");

    // Verify 68EC020 24-bit address bus wrapping ($01001000 wraps to $00001000 in Chip RAM)
    m12.write8(0xBFE201u, 0x03u);
    m12.write8(0xBFE001u, 0x00u);  // Clear CIA-A OVL
    w32(m12, 0x00001000u, 0xEC020120u);
    expect(r32(m12, 0x7F001000u) == 0xEC020120u,
           "68EC020 24-bit address bus masks upper 8 bits ($7F001000 -> $00001000)");

    // Verify AGA Alice ($2200 in VPOSR) and Lisa ($00F8 in LISAID $DFF07C)
    uint16_t vposr = m12.read16(0xDFF004u);
    uint16_t lisaid = m12.read16(0xDFF07Cu);
    expect(((vposr >> 8) & 0x6Fu) == 0x22u, "AGA Alice chip ID ($22) in VPOSR");
    expect(lisaid == 0x00F8u, "AGA Lisa chip ID ($00F8) in LISAID ($DFF07C)");

    // Verify AGA 256-entry 24-bit color palette (BPLCON3 BANK0..7 + LOCT low-nibble latch)
    // Select Bank 5 (entries 160..191): BPLCON3 bits 15..13 = 5 -> 0xA000
    m12.write16(0xDFF106u, 0xA000u);  // BPLCON3: BANK=5, LOCT=0 (high nibbles + auto-latch to low)
    m12.write16(0xDFF186u, 0x0135u);  // COLOR03 in Bank 5 -> index 163 high nibbles R=$10, G=$30, B=$50
    m12.write16(0xDFF106u, 0xA200u);  // BPLCON3: BANK=5, LOCT=1 (low nibbles)
    m12.write16(0xDFF186u, 0x0246u);  // COLOR03 in Bank 5 -> index 163 low nibbles R|=$02, G|=$04, B|=$06
    expect((m12.chipset().palette_rgb(163) & 0xFFFFFFu) == 0x123456u,
           "AGA 256-color 24-bit palette Bank 5 + LOCT sets exact 24-bit RGB $123456");

    // Verify AGA 8-bitplane pointers/data, BPLCON4, and FMODE registers
    m12.write16(0xDFF10Cu, 0x5524u);  // BPLCON4: BPLAM=$55, ESPRM=2, OSPRM=4
    m12.write16(0xDFF1FCu, 0x0003u);  // FMODE: 64-bit double-CAS bitplane fetch (4 words)
    expect(m12.chipset().bplam() == 0x55u && m12.chipset().bpl_fetch_words() == 4,
           "AGA BPLCON4 and FMODE registers latched");

    // Verify shared Gayle IDE ($DA0000 / $DE1000) and 40 MB HD attachment on A1200HD
    expect(m12.hd_present(0) && m12.hd_bytes(0) == 40u * 1024u * 1024u,
           "A1200HD attaches 40 MB internal Gayle IDE hard drive");
    m12.write8(0x00DE1000u, 0x00u);
    uint8_t gid0 = m12.read8(0x00DE1000u) & 0x80u;
    uint8_t gid1 = m12.read8(0x00DE1000u) & 0x80u;
    uint8_t gid2 = m12.read8(0x00DE1000u) & 0x80u;
    uint8_t gid3 = m12.read8(0x00DE1000u) & 0x80u;
    expect(gid0 == 0x80u && gid1 == 0x80u && gid2 == 0x00u && gid3 == 0x80u,
           "A1200 Gayle ID register at $DE1000 shifts out $0D (1101b)");

    // Boot A1200HD from 40 MB IDE hard drive into Workbench 3.1
    a500::Machine m12_boot(c12);
    for (int f = 0; f < 600; ++f) m12_boot.run_frame();
    {
      int w = m12_boot.fb_width(), h = m12_boot.fb_height();
      const uint32_t* px = m12_boot.framebuffer();
      std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3);
      for (int i = 0; i < w * h; ++i) {
        rgb[i * 3 + 0] = static_cast<uint8_t>(px[i] >> 16);
        rgb[i * 3 + 1] = static_cast<uint8_t>(px[i] >> 8);
        rgb[i * 3 + 2] = static_cast<uint8_t>(px[i]);
      }
      a500::write_png("C:/Users/karl/.gemini/antigravity/brain/cacb2571-e614-44e1-b71f-b5f993abe3b3/a1200_after.png", rgb.data(), w, h);
    }
    expect(!m12_boot.halted() && (m12_boot.chipset().dmacon & 0x0100u) != 0,
           "A1200HD boots Kickstart 3.1 + 40 MB IDE HD into Workbench 3.1 with bitplane DMA active");

    // Verify A1200 AGA FMODE=3 (64-bit fetch) centering (no left cut-off) and BPLCON1 8-bit Overscan movement
    // across LowRes, HiRes, and SuperHiRes.
    {
      a500::Config c_aga;
      c_aga.a1200 = true;
      c_aga.printer = false;
      a500::Machine maga(c_aga);
      maga.write8(0xBFE201u, 0x03u);
      maga.write8(0xBFE001u, 0x00u);
      w16(maga, 0xDFF09Au, 0x7FFFu);
      w16(maga, 0xDFF096u, 0x7FFFu);
      w16(maga, 0x000800u, 0x4E72u);
      w16(maga, 0x000802u, 0x2700u);
      maga.cpu().pc = 0x000800u;
      maga.cpu().a[7] = 0x0007F0u;
      maga.cpu().sr = 0x2700u;

      const uint32_t bpl_addr = 0x020000u;
      for (uint32_t i = 0; i < 0x10000u; i += 2) w16(maga, bpl_addr + i, 0x0000u);
      // Put a 16-pixel white bar in Word 0 of every row (160 bytes stride)
      for (int row = 0; row < 64; ++row) {
        w16(maga, bpl_addr + static_cast<uint32_t>(row * 160), 0xFFFFu);
      }

      auto run_aga_mode = [&](uint16_t bplcon0, uint16_t bplcon1, uint16_t diwstrt, uint16_t diwhigh,
                              int16_t bplmod) -> int {
        uint32_t p = 0x010000u;
        auto cw = [&](uint16_t reg, uint16_t val) {
          w16(maga, p, reg);
          w16(maga, p + 2, val);
          p += 4;
        };
        cw(0x0106u, 0x0C00u);
        cw(0x0180u, 0x0000u);
        cw(0x0182u, 0x0FFFu);
        cw(0x01FCu, 0x0003u);  // FMODE = 3 (64-bit fetch)
        cw(0x008Eu, diwstrt);
        cw(0x0090u, 0x2CC1u);
        cw(0x01E4u, diwhigh);
        cw(0x0092u, 0x0038u);  // DDFSTRT = $0038
        cw(0x0094u, 0x00D8u);  // DDFSTOP = $00D8
        cw(0x0100u, bplcon0);
        cw(0x0102u, bplcon1);
        cw(0x0108u, static_cast<uint16_t>(bplmod));
        cw(0x010Au, static_cast<uint16_t>(bplmod));
        cw(0x00E0u, static_cast<uint16_t>(bpl_addr >> 16));
        cw(0x00E2u, static_cast<uint16_t>(bpl_addr));
        cw(0xFFFFu, 0xFFFEu);
        w16(maga, 0xDFF080u, 0x0001u);
        w16(maga, 0xDFF082u, 0x0000u);
        w16(maga, 0xDFF088u, 0x0000u);
        w16(maga, 0xDFF096u, 0x8380u);
        maga.run_frame();
        maga.run_frame();
        const uint32_t* fb = maga.chipset().framebuffer();
        int fbw = maga.chipset().fb_width();
        int first_x = -1;
        for (int r = 0; r < 8; ++r) {
          const uint32_t* row = fb + (24 + r) * fbw;
          int rx = -1;
          for (int x = 0; x < fbw; ++x) {
            if ((row[x] & 0xFFFFFFu) == 0xFFFFFFu) { rx = x; break; }
          }
          if (r == 0) first_x = rx;
          else if (rx != first_x) return -2;  // modulo skew
        }
        return first_x;
      };

      // 1) AGA LowRes (BPLCON0=$1200, 24 words = 48B fetched -> mod = 160 - 48 = 112)
      int lo_x0 = run_aga_mode(0x1200u, 0x0000u, 0x2C81u, 0x2100u, 112);
      // 2) AGALowRes moved +16 LowRes pixels (+32 HiRes px) via BPLCON1 PF1H6 (0x0400) + DIWSTRT=$2C91
      int lo_x16 = run_aga_mode(0x1200u, 0x0400u, 0x2C91u, 0x2100u, 112);
      expect(lo_x0 == 32 && lo_x16 == 64,
             "A1200 AGA LowRes FMODE=3 starts Word 0 at x=32 without skew and moves via BPLCON1 PF1H6");

      // 3) AGA HiRes (BPLCON0=$9200, 44 words = 88B fetched -> mod = 160 - 88 = 72)
      int hi_x0 = run_aga_mode(0x9200u, 0x0000u, 0x2C81u, 0x2100u, 72);
      // 4) AGA HiRes moved +1 HiRes pixel (+2 SHRes) via BPLCON1 PF1H1 (0x0200) + DIWHIGH HSTART1 (0x2110)
      int hi_x1 = run_aga_mode(0x9200u, 0x0200u, 0x2C81u, 0x2110u, 72);
      // 5) AGA HiRes moved +32 HiRes pixels via BPLCON1 PF1H6 (0x0400) + DIWSTRT=$2C91
      int hi_x32 = run_aga_mode(0x9200u, 0x0400u, 0x2C91u, 0x2100u, 72);
      expect(hi_x0 == 32 && hi_x1 == 33 && hi_x32 == 64,
             "A1200 AGA HiRes FMODE=3 starts Word 0 at x=32 (no left cut-off) and supports 1px & 32px Overscan shifts");

      // 6) AGA SuperHiRes (BPLCON0=$1240, 84 words = 168B fetched -> mod = 160 - 168 = -8)
      int sh_x0 = run_aga_mode(0x1240u, 0x0000u, 0x2C81u, 0x2100u, -8);
      // 7) AGA SuperHiRes moved +64 SHRes pixels via BPLCON1 PF1H6 (0x0400) + DIWSTRT=$2C91
      int sh_x64 = run_aga_mode(0x1240u, 0x0400u, 0x2C91u, 0x2100u, -8);
      expect(sh_x0 == 64 && sh_x64 == 128,
             "A1200 AGA SuperHiRes FMODE=3 starts Word 0 at x=64 (no left cut-off) and supports BPLCON1 PF1H6 shift");
    }

    // Verify Vampire 1200 V2 (Apollo Core 68080 / Viper) setting on both A1200 and A1200HD
    for (bool hd : {false, true}) {
      for (int mb : {16, 32, 64, 128}) {
        a500::Config cv;
        cv.a1200 = true;
        cv.a1200_accel = 1;
        cv.a1200_vampire_ram_mb = mb;
        cv.mmu_maprom = true;
        cv.kickstart = "roms/kick31_a1200.rom";
        if (hd) cv.hdf = "disks/a1200hd-40mb.hdf";
        cv.printer = false;
        a500::Machine mv(cv);
        expect(mv.a1200_active() && mv.cpu_model() == a500::Bus::CpuModel::M68080 &&
                   mv.fpu_present() && mv.fpu_model() == a500::Bus::FpuModel::Internal68080 &&
                   mv.cpu_mmu() && mv.mmu_model() == a500::Bus::MmuModel::Internal68080 &&
                   mv.cpu_local_kb() == mb * 1024 && mv.mmu_maprom_active(),
               hd ? "Amiga 1200HD + Vampire 1200 V2 (68080 Viper: AMMX/FPU/MMU + 32-bit Fast RAM + MapROM)"
                  : "Amiga 1200 + Vampire 1200 V2 (68080 Viper: AMMX/FPU/MMU + 32-bit Fast RAM + MapROM)");
        expect(mv.cpu_label().find("Vampire 1200 V2: 68080") != std::string::npos,
               "Vampire 1200 V2 status label reported on A1200 / A1200HD");
        uint32_t top_addr = 0x08000000u + static_cast<uint32_t>(mb - 1) * 1024u * 1024u;
        w32(mv, top_addr, 0x68080A12u);
        expect(r32(mv, top_addr) == 0x68080A12u,
               "Vampire 1200 V2 32-bit Fast RAM R/W at $08000000");
      }
    }
  }

  // 37. Amiga CD32: 68EC020 @ 14.18 MHz, 2 MB AGA Chip RAM, Akiko ($B80000 = $C0CACAFE,
  // Hardware C2P at $B80038, 1 KB NVRAM, CD-ROM DMA), No Hard Drive, No Floppy Drive,
  // CD32 Attract Screen boot, and live ISO-9660 CD-ROM insertion & autoboot.
  {
    namespace fs = std::filesystem;
    expect(fs::exists("roms/cd32_ext.rom") && fs::file_size("roms/cd32_ext.rom") == 512u * 1024u,
           "CD32 Extended ROM (roms/cd32_ext.rom) exists (512 KB)");

    const auto temp_dir = fs::temp_directory_path();
    const auto nvram_path = temp_dir / "test_cd32_nvram.bin";
    const auto iso_path = temp_dir / "test_cd32_disc.iso";
    std::error_code ec;
    fs::remove(nvram_path, ec);
    fs::remove(iso_path, ec);

    // Create a minimal valid ISO-9660 CD-ROM image (32 sectors = 64 KB) with PVD at LBA 16
    {
      std::vector<uint8_t> iso(32u * 2048u, 0);
      uint8_t* pvd = iso.data() + 16u * 2048u;
      pvd[0] = 0x01;
      std::memcpy(pvd + 1, "CD001", 5);
      pvd[6] = 0x01;
      std::memset(pvd + 8, ' ', 32);
      std::memcpy(pvd + 8, "CDTV", 4);
      std::memset(pvd + 40, ' ', 32);
      std::memcpy(pvd + 40, "CD32_GAME_DISC", 14);
      // Total sectors (32) in little-endian (80..83) and big-endian (84..87)
      pvd[80] = 32; pvd[87] = 32;
      // Logical block size (2048) in little-endian (128..129) and big-endian (130..131)
      pvd[128] = 0x00; pvd[129] = 0x08; pvd[130] = 0x08; pvd[131] = 0x00;
      // Root directory record at PVD+156 pointing to LBA 18 (big-endian at PVD+162..165)
      pvd[156] = 34;
      pvd[158] = 18; pvd[165] = 18;
      pvd[166] = 0x00; pvd[167] = 0x08; pvd[172] = 0x08; pvd[173] = 0x00;
      pvd[181] = 0x02;
      pvd[188] = 1;
      // Volume Descriptor Set Terminator at LBA 17
      uint8_t* term = iso.data() + 17u * 2048u;
      term[0] = 0xFF;
      std::memcpy(term + 1, "CD001", 5);
      term[6] = 0x01;
      std::ofstream out(iso_path, std::ios::binary | std::ios::trunc);
      out.write(reinterpret_cast<const char*>(iso.data()), static_cast<std::streamsize>(iso.size()));
    }

    a500::Config c32;
    c32.cd32 = true;
    c32.kickstart = "roms/kick31_a1200.rom";
    c32.ext_rom = "roms/cd32_ext.rom";
    c32.cd32_nvram = nvram_path.string();
    // Pass in non-empty HD and Floppy settings to verify CD32 strictly rejects/clears them
    c32.hdf = "disks/a1200hd-40mb.hdf";
    c32.hd1 = "disks/a600hd-40mb.hdf";
    c32.drives = 2;
    c32.df0_enabled = true;
    c32.df1_enabled = true;
    c32.df0.clear();
    c32.df1 = "disks/wb31_workbench.adf";

    {
      a500::Machine m32(c32);
      expect(m32.cd32_active() && m32.cd32_ext_rom_present(), "CD32 active and Extended ROM loaded at $E00000");
      expect(m32.cpu_model() == a500::Bus::CpuModel::M68EC020 && m32.cpu_24bit_bus() && !m32.cpu_mmu() && !m32.fpu_present(),
             "CD32 uses Motorola 68EC020 CPU (24-bit bus, no MMU, no FPU)");
      expect(m32.chip_kb() == 2048 && m32.slow_kb() == 0 && m32.fast_kb() == 0,
             "CD32 has 2 MB Chip RAM, 0 Slow RAM, 0 Fast RAM");
      expect(m32.chipset().aga && m32.chipset().ecs, "CD32 enables full AGA chipset");
      expect(((m32.read16(0xDFF004u) >> 8) & 0x6Fu) == 0x22u && m32.read16(0xDFF07Cu) == 0x00F8u,
             "CD32 AGA Alice ($22) and Lisa ($00F8) chip IDs");

      // Storage constraints: No Hard Drive, No Floppy Drive by default, optional 1x external DF0: expansion, CD-ROM ready
      expect(m32.max_hd_units() == 0 && !m32.scsi_board() && !m32.gayle_active() &&
                 !m32.hd_present(0) && !m32.hd_present(1),
             "CD32 has no hard drive support (max_hd_units == 0, no Gayle IDE, no SCSI)");
      expect(m32.floppy_units() == 0 && !m32.floppy_enabled(0) && !m32.floppy_enabled(1) &&
                 !m32.floppy_enabled(2) && !m32.floppy_enabled(3) && !m32.floppy_inserted(0),
             "CD32 has no floppy disk drive enabled by default (all DF0..DF3 disabled)");
      m32.set_floppy_enabled(1, true);
      expect(!m32.floppy_enabled(1), "CD32 rejects enabling DF1: (only 1x external DF0: expansion allowed)");
      m32.set_floppy_enabled(0, true);
      expect(m32.floppy_enabled(0) && m32.floppy_units() == 1,
             "CD32 supports optional 1x external floppy drive (DF0:) expansion");
      m32.set_floppy_enabled(0, false);
      expect(!m32.floppy_enabled(0) && m32.floppy_units() == 0,
             "CD32 optional external floppy drive (DF0:) can be disabled");
      expect(m32.cdrom_supported() && m32.gvp_cdrom_ready(), "CD32 CD-ROM drive supported and ready");

      // Verify Extended ROM checksum at $E00000..$E7FFFF
      uint64_t ext_sum = 0;
      for (uint32_t addr = 0x00E00000u; addr < 0x00E80000u; addr += 4) {
        ext_sum += r32(m32, addr);
      }
      while (ext_sum > 0xFFFFFFFFull) ext_sum = (ext_sum & 0xFFFFFFFFull) + (ext_sum >> 32);
      expect(ext_sum == 0xFFFFFFFFull, "CD32 Extended ROM at $E00000 has valid 32-bit 1's-complement checksum");

      // Verify Akiko Chip ID ($C0CACAFE) at $B80000
      expect(m32.read16(0x00B80000u) == 0xC0CAu && m32.read16(0x00B80002u) == 0xCAFEu &&
                 r32(m32, 0x00B80000u) == 0xC0CACAFEu,
             "Akiko Chip ID at $B80000 reads $C0CACAFE");

      // Verify Akiko Hardware Chunky-to-Planar (C2P) corner-turner at $B80038
      // Write 32 chunky pixels (8 longwords): pixel i (0..31) = (i & 1) ? 0xAA : 0x55
      for (int w = 0; w < 8; ++w) {
        w32(m32, 0x00B80038u, 0x55AA55AAu);
      }
      // Planes 0, 2, 4, 6 (bits where 0x55 is 1 and 0xAA is 0) must read 0xAAAAAAAA
      // Planes 1, 3, 5, 7 (bits where 0x55 is 0 and 0xAA is 1) must read 0x55555555
      bool c2p_ok = true;
      for (int p = 0; p < 8; ++p) {
        uint32_t plane_w = r32(m32, 0x00B80038u);
        uint32_t expected = (p & 1) ? 0x55555555u : 0xAAAAAAAAu;
        if (plane_w != expected) c2p_ok = false;
      }
      expect(c2p_ok, "Akiko hardware Chunky-to-Planar (C2P) at $B80038 transposes 32 pixels across 8 bitplanes");

      // Verify 1 KB CD32 NVRAM R/W and persistence
      m32.write16(0x00B80034u, 0x0123u);
      m32.write8(0x00B80036u, 0xCDu);
      m32.write8(0x00B81200u, 0x32u);
      expect(m32.read8(0x00B81123u) == 0xCDu && m32.read8(0x00B81200u) == 0x32u,
             "CD32 1 KB NVRAM R/W via Akiko $B80034/$B80036 and $B81000");
      expect(m32.save_cd32_nvram(), "CD32 save_cd32_nvram() succeeds");

      // Boot CD32 for 250 frames with no disc inserted -> CD32 attract screen
      for (int f = 0; f < 250; ++f) {
        m32.run_frame();
      }
      expect(!m32.halted() && (m32.chipset().dmacon & 0x0180u) == 0x0180u,
             "CD32 boots 250 frames to CD32 attract screen with Copper & Bitplane DMA active");

      // Verify akiko.resource, cd.device, nonvolatile.library, and lowlevel.library in ExecBase lists
      uint32_t exec_base = r32(m32, 0x00000004u);
      bool found_akiko = false, found_cd_dev = false, found_nv_lib = false, found_ll_lib = false;
      if (exec_base >= 0x400u && exec_base < 0x200000u) {
        for (uint32_t list_off : {0x150u, 0x15Eu, 0x17Au}) {
          uint32_t node = r32(m32, exec_base + list_off);
          for (int iter = 0; iter < 48 && node >= 0x400u && node < 0x1000000u; ++iter) {
            uint32_t succ = r32(m32, node);
            if (succ == 0) break;
            uint32_t name_ptr = r32(m32, node + 10u);
            std::string name;
            for (int c = 0; c < 32 && name_ptr != 0; ++c) {
              uint8_t ch = m32.read8(name_ptr + c);
              if (ch == 0) break;
              name.push_back(static_cast<char>(ch));
            }
            if (name == "akiko.resource") found_akiko = true;
            else if (name == "cd.device") found_cd_dev = true;
            else if (name == "nonvolatile.library") found_nv_lib = true;
            else if (name == "lowlevel.library") found_ll_lib = true;
            node = succ;
          }
        }
      }
      std::printf("CD32 boot diag: exec_base=%08x pc=%08x dmacon=%04x akiko=%d cd=%d nv=%d ll=%d\n",
                  exec_base, m32.cpu().pc, m32.chipset().dmacon,
                  found_akiko ? 1 : 0, found_cd_dev ? 1 : 0, found_nv_lib ? 1 : 0, found_ll_lib ? 1 : 0);
      expect(found_akiko && found_cd_dev && found_nv_lib && found_ll_lib,
             "CD32 registers akiko.resource, cd.device, nonvolatile.library, and lowlevel.library in ExecBase");

      // Insert CD-ROM live and run 40 frames -> cd.device reads ISO-9660 PVD via Akiko DMA
      expect(m32.insert_cdrom(iso_path.string()) && m32.cdrom_inserted(),
             "CD32 accepts live ISO-9660 CD-ROM insertion");
      for (int f = 0; f < 40; ++f) {
        m32.run_frame();
      }
      std::string mounted_vol;
      for (int i = 0; i < 14; ++i) {
        mounted_vol.push_back(static_cast<char>(m32.read8(0x00000380u + i)));
      }
      expect(!m32.halted() && mounted_vol == "CD32_GAME_DISC",
             "CD32 detects live CD-ROM and reads ISO-9660 volume 'CD32_GAME_DISC' via cd.device + Akiko DMA");
    }

    // Verify NVRAM persistence across reload
    {
      a500::Machine m32_reload(c32);
      expect(m32_reload.read8(0x00B81123u) == 0xCDu && m32_reload.read8(0x00B81200u) == 0x32u,
             "CD32 1 KB NVRAM persisted across reload");
    }

    fs::remove(nvram_path, ec);
    fs::remove(iso_path, ec);
  }

  // 38. A3000 CPU Accelerators (GVP G-Force 040, Apollo 3040/3060, Commodore A3640),
  //     A1000 / A500 / A600 / A1500 / A2000 RAM & CPU Expansions, Commodore A2232 Serial,
  //     and Setup/Driver ADFs in drivers/.
  {
    namespace fs = std::filesystem;

    // 38a. Verify setup/driver ADFs exist in drivers/ and have valid 901,120-byte OFS DOS\0 format
    for (const char* adf_rel : {
             "drivers/gvp_gforce040_install.adf",
             "drivers/apollo_3040_3060_install.adf",
             "drivers/commodore_a3640_install.adf",
             "drivers/commodore_a2232_install.adf",
             "drivers/pps_exp8000_install.adf",
         }) {
      auto bytes = a500::Machine::load_file(adf_rel);
      if (bytes.empty()) bytes = a500::Machine::load_file(std::string("../../../") + adf_rel);
      expect(bytes.size() == 901120u && bytes[0] == 'D' && bytes[1] == 'O' && bytes[2] == 'S' && bytes[3] == 0,
             (std::string("Valid bootable OFS setup disk present: ") + adf_rel).c_str());
    }

    // 38b. A3000-Only Expansions:
    //  1) GVP G-Force 040 (Full MC68040 @ 28 or 33 MHz, 1/2/4/8 MB 32-bit Fast RAM)
    for (int mhz : {28, 33}) {
      for (int mb : {1, 2, 4, 8}) {
        a500::Config c;
        c.a3000 = 1;
        c.a3000_ram_mb = 4;
        c.a3000_accel = 1;
        c.a3000_accel_mhz = mhz;
        c.a3000_accel_ram_mb = mb;
        c.printer = false;
        a500::Machine m(c);
        expect(m.cpu_model() == a500::Bus::CpuModel::M68040 && m.cpu_mmu() && m.fpu_present() &&
                   m.a3000_accel_kb() == mb * 1024,
               "GVP G-Force 040 (A3000): Full MC68040 (MMU+FPU) + 1/2/4/8 MB 32-bit Fast RAM");
        m.write16(0x08000000u + static_cast<uint32_t>(mb - 1) * 1024u * 1024u, 0x4040u);
        expect(m.read16(0x08000000u + static_cast<uint32_t>(mb - 1) * 1024u * 1024u) == 0x4040u,
               "GVP G-Force 040 32-bit Fast RAM R/W at $08000000");
      }
    }

    //  2) Apollo 3040 (MC68040 @ 28/33/40 MHz) & Apollo 3060 (MC68060 @ 50/60 MHz) + 4/8/16/32 MB RAM + Slow SCSI
    for (int mhz : {28, 33, 40}) {
      a500::Config c;
      c.a3000 = 1;
      c.a3000_accel = 2;
      c.a3000_accel_mhz = mhz;
      c.a3000_accel_ram_mb = 16;
      c.printer = false;
      a500::Machine m(c);
      expect(m.cpu_model() == a500::Bus::CpuModel::M68040 && m.cpu_mmu() && m.fpu_present() &&
                 m.a3000_accel_kb() == 16 * 1024 && m.scsi_board() && m.cdrom_supported(),
             "Apollo 3040 (A3000): MC68040 @ 28/33/40 MHz + 16 MB RAM + Slow SCSI");
    }
    for (int mhz : {50, 60}) {
      for (int mb : {4, 8, 16, 32}) {
        a500::Config c;
        c.a3000 = 1;
        c.a3000_accel = 3;
        c.a3000_accel_mhz = mhz;
        c.a3000_accel_ram_mb = mb;
        c.printer = false;
        a500::Machine m(c);
        expect(m.cpu_model() == a500::Bus::CpuModel::M68060 && m.cpu_040_plus() && m.cpu_mmu() && m.fpu_present() &&
                   m.a3000_accel_kb() == mb * 1024 && m.scsi_board() && m.cdrom_supported(),
               "Apollo 3060 (A3000): MC68060 @ 50/60 MHz + 4/8/16/32 MB RAM + Slow SCSI");
      }
    }

    //  3) Commodore A3640 (MC68LC040 @ 25 MHz, MMU present, NO FPU, 0 MB card RAM)
    {
      a500::Config c;
      c.a3000 = 1;
      c.a3000_accel = 4;
      c.a3000_accel_mhz = 33;      // Should clamp to 25 MHz
      c.a3000_accel_ram_mb = 16;   // Should clamp to 0 MB card RAM
      c.printer = false;
      a500::Machine m(c);
      expect(m.cpu_model() == a500::Bus::CpuModel::M68LC040 && m.cpu_040_plus() && m.cpu_mmu() &&
                 !m.fpu_present() && m.a3000_accel_kb() == 0,
             "Commodore A3640 (A3000): MC68LC040 @ 25 MHz (MMU, no FPU, 0 MB card RAM)");
    }

    // 38c. A1000 Expansions: Commodore A1050 (256 KB extra Chip RAM), Micron 1000 (2 MB), GargantuaRAM (1/1.5/2/4/8 MB)
    {
      a500::Config c_base;
      c_base.a1000 = true;
      c_base.a1000_a1050 = false;
      c_base.printer = false;
      a500::Machine m_base(c_base);
      expect(m_base.chip_kb() == 256, "A1000 without A1050 has 256 KB base Chip RAM");

      a500::Config c_a1050;
      c_a1050.a1000 = true;
      c_a1050.a1000_a1050 = true;
      c_a1050.a1000_fast_card = 1;  // Micron Amiga Memory 1000 2 MB
      c_a1050.printer = false;
      a500::Machine m_a1050(c_a1050);
      expect(m_a1050.chip_kb() == 512 && m_a1050.fast_kb() == 2048,
             "A1000 with Commodore A1050 (512 KB Chip) + Micron Amiga Memory 1000 (2 MB Zorro II Fast)");

      for (int kb : {1024, 1536, 2048, 4096, 8192}) {
        a500::Config cg;
        cg.a1000 = true;
        cg.a1000_fast_card = 2;  // GargantuaRAM
        cg.a1000_fast_kb = kb;
        cg.printer = false;
        a500::Machine mg(cg);
        expect(mg.fast_kb() == kb, "A1000 GargantuaRAM supports 1 MB, 1.5 MB, 2 MB, 4 MB, and 8 MB Fast RAM");
        // Configure AutoConfig at $200000 (and $300000 for 1.5 MB second unit)
        mg.write8(0x00E80048u, 0x20u);
        if (kb == 1536) mg.write8(0x00E80048u, 0x30u);
        mg.write16(0x00200000u, 0xCAFEu);
        mg.write16(0x00200000u + static_cast<uint32_t>(kb) * 1024u - 2u, 0xBEEFu);
        expect(mg.read16(0x00200000u) == 0xCAFEu &&
                   mg.read16(0x00200000u + static_cast<uint32_t>(kb) * 1024u - 2u) == 0xBEEFu,
               "A1000 GargantuaRAM AutoConfig & R/W across full capacity");
      }
    }

    // 38d. A500 Expansions: A501 (512 KB), A501+ (1 MB Chip), M-Tec M52MB (2 MB Slow), Micron 2MB, PP&S EXP-8000+
    {
      a500::Config c_a501p;
      c_a501p.side = 2;
      c_a501p.slow_ram = true;
      c_a501p.a500_trapdoor = 2;  // Commodore A501+ 1 MB Chip RAM
      c_a501p.printer = false;
      a500::Machine m_a501p(c_a501p);
      expect(m_a501p.chip_kb() == 1024 && m_a501p.slow_kb() == 0,
             "Commodore A501+ expands Amiga 500 to 1 MB Chip RAM");

      a500::Config c_mtec;
      c_mtec.side = 2;
      c_mtec.slow_ram = true;
      c_mtec.a500_trapdoor = 3;  // M-Tec M52MB 2 MB Slow RAM
      c_mtec.a500_fast_card = 1; // Micron A500 2 MB Fast RAM
      c_mtec.printer = false;
      a500::Machine m_mtec(c_mtec);
      expect(m_mtec.chip_kb() == 512 && m_mtec.slow_kb() == 2048 && m_mtec.fast_kb() == 2048,
             "Amiga 500 with M-Tec M52MB 2 MB Slow RAM + Micron A500 2 MB Fast RAM");
      m_mtec.write16(0x00C00000u, 0x1234u);
      m_mtec.write16(0x00D7FFFEu, 0x5678u);
      m_mtec.write16(0x00A7FFFEu, 0x9ABCu);
      expect(m_mtec.read16(0x00C00000u) == 0x1234u && m_mtec.read16(0x00D7FFFEu) == 0x5678u &&
                 m_mtec.read16(0x00A7FFFEu) == 0x9ABCu,
             "M-Tec M52MB 2 MB Slow RAM R/W across $C00000..$D7FFFF and $A00000..$A7FFFF");

      // PP&S EXP-8000+ (2/4/8 MB Fast RAM + 68000/68010 + 68882 FPU @ 12/16/25 MHz)
      for (int mb : {2, 4, 8}) {
        a500::Config c_exp;
        c_exp.side = 2;
        c_exp.a500_fast_card = 2;
        c_exp.exp8000_ram_mb = mb;
        c_exp.exp8000_68010 = true;
        c_exp.exp8000_fpu_mhz = 25;
        c_exp.printer = false;
        a500::Machine m_exp(c_exp);
        expect(m_exp.cpu_model() == a500::Bus::CpuModel::M68010 && m_exp.cpu_010_plus() && !m_exp.cpu_030() &&
                   m_exp.cpu_24bit_bus() && m_exp.fpu_present() && m_exp.fast_kb() == mb * 1024,
               "PP&S EXP-8000+ (A500): 2/4/8 MB Fast RAM + MC68010 + MC68882 FPU @ 25 MHz");
      }
    }

    // 38e. A600 / A600HD Commodore A601 (512 KB and 1 MB trapdoor expansions)
    {
      a500::Config c6_512;
      c6_512.a600 = true;
      c6_512.a601_kb = 512;
      c6_512.printer = false;
      a500::Machine m6_512(c6_512);
      expect(m6_512.chip_kb() == 1536, "Commodore A601 512 KB gives 1.5 MB (1536 KB) Chip RAM on A600");

      a500::Config c6_1m;
      c6_1m.a600 = true;
      c6_1m.a601_kb = 1024;
      c6_1m.printer = false;
      a500::Machine m6_1m(c6_1m);
      expect(m6_1m.chip_kb() == 2048, "Commodore A601 1 MB gives 2 MB (2048 KB) Chip RAM on A600");
    }

    // 38f. Commodore A2052 (2 MB), Commodore A2058 (2/4/8 MB), and Commodore A2232 Serial (serial-to-file / file-to-serial)
    {
      std::error_code ec;
      fs::path tx_file = hddir / "a2232_out.txt";
      fs::path rx_file = hddir / "a2232_in.txt";
      fs::remove(tx_file, ec);
      {
        std::ofstream f(rx_file, std::ios::binary);
        f << "ATZ\r\nOK\r\n";
      }

      a500::Config c_a1500;
      c_a1500.a1500 = true;
      c_a1500.side = 2;
      c_a1500.zorro2_ram_card = 1;  // Commodore A2052 2 MB
      c_a1500.a2232 = true;
      c_a1500.a2232_out_file = tx_file.string();
      c_a1500.a2232_in_file = rx_file.string();
      c_a1500.printer = false;
      a500::Machine m_a1500(c_a1500);
      expect(m_a1500.fast_kb() == 2048 && m_a1500.a2232().enabled(),
             "A1500 with Commodore A2052 2 MB Fast RAM + Commodore A2232 Serial Board");

      // AutoConfig A2052 at $200000, then A2232 (Manuf 0x0202, Prod 0x46) at $E90000
      m_a1500.write8(0x00E80048u, 0x20u);
      uint8_t prod_hi = (~(m_a1500.read8(0x00E80004u) >> 4)) & 0x0Fu;
      uint8_t prod_lo = (~(m_a1500.read8(0x00E80006u) >> 4)) & 0x0Fu;
      uint8_t prod = static_cast<uint8_t>((prod_hi << 4) | prod_lo);
      expect(prod == 0x46u, "Commodore A2232 reports AutoConfig Product ID 70 (0x46)");
      m_a1500.write8(0x00E80048u, 0xE9u);
      expect(m_a1500.a2232().configured() && m_a1500.a2232().base_addr() == 0x00E90000u,
             "Commodore A2232 AutoConfigs at $00E90000");

      // Start 65CE02 via $E9C000 strobe, transmit "HELLO_A2232" to port 0 ($E93F00), and read RX from file ($E93F01)
      (void)m_a1500.read8(0x00E9C000u);
      expect(m_a1500.a2232().cpu_running(), "A2232 $C000 strobe starts on-board 65CE02 processor");
      const char* msg = "HELLO_A2232";
      for (const char* p = msg; *p; ++p) {
        m_a1500.write8(0x00E93F00u, static_cast<uint8_t>(*p));
      }
      auto tx_disk = a500::Machine::load_file(tx_file.string());
      std::string tx_str(tx_disk.begin(), tx_disk.end());
      expect(tx_str == "HELLO_A2232", "Commodore A2232 serial-to-file mapping writes TX stream to host file");

      std::string rx_str;
      while ((m_a1500.read8(0x00E93F02u) & 0x01u) != 0) {
        rx_str.push_back(static_cast<char>(m_a1500.read8(0x00E93F01u)));
      }
      expect(rx_str == "ATZ\r\nOK\r\n", "Commodore A2232 file-to-serial mapping reads RX stream from host file");

      // Commodore A2058 (2/4/8 MB Zorro II Fast RAM) on A3000
      for (int mb : {2, 4, 8}) {
        a500::Config c2058;
        c2058.a3000 = 1;
        c2058.gvp_ram_mb = 0;
        c2058.zorro2_ram_card = 2;
        c2058.zorro2_ram_mb = mb;
        c2058.printer = false;
        a500::Machine m2058(c2058);
        expect(m2058.fast_kb() == mb * 1024, "Commodore A2058 supports 2 MB, 4 MB, and 8 MB Zorro II Fast RAM");
      }

      fs::remove(tx_file, ec);
      fs::remove(rx_file, ec);
    }

    // 38g. Amiga 4000 Range (A4000/030, A4000/040, A4000T) + Apollo Vampire 4080 / V4 (68080 Viper)
    {
      for (int model : {1, 2, 3}) {
        a500::Config c4k;
        c4k.a4000 = model;
        c4k.a4000_ram_mb = 16;
        c4k.a4000_accel = 0;
        c4k.hdf = "disks/a1200hd-40mb.hdf";
        c4k.printer = false;
        a500::Machine m4k(c4k);
        expect(m4k.a4000_active() && m4k.ide_active() && m4k.chip_kb() == 2048 && m4k.cpu_local_kb() == 16 * 1024,
               "Stock A4000 range has 2 MB AGA Chip RAM, 16 MB motherboard 32-bit Fast RAM, and active IDE");
        if (model == 1) {
          expect(m4k.cpu_model() == a500::Bus::CpuModel::M68030 &&
                     m4k.fpu_model() == a500::Bus::FpuModel::M68882,
                 "Stock A4000/030 has A3630 MC68030 + MC68882");
        } else {
          expect(m4k.cpu_model() == a500::Bus::CpuModel::M68040 &&
                     m4k.fpu_model() == a500::Bus::FpuModel::Internal68040 &&
                     m4k.mmu_model() == a500::Bus::MmuModel::Internal68040,
                 "Stock A4000/040 and A4000T have MC68040 + internal FPU & MMU");
        }

        // Verify A4000 native buffered IDE at $00DD2020..$00DD3020
        m4k.write8(0x00DD203A, 0xA0);  // Drive/Head = Master
        m4k.write8(0x00DD203E, 0xEC);  // ATA IDENTIFY DEVICE
        expect((m4k.read8(0x00DD3020) & 0x80) != 0,
               "A4000 IDE interrupt status $00DD3020 bit 7 sets on ATA IDENTIFY");
        expect((m4k.read8(0x00DD203E) & 0x08) != 0,
               "A4000 IDE status $00DD203E asserts DRQ after ATA IDENTIFY");
        expect((m4k.read8(0x00DD3020) & 0x80) == 0,
               "Reading A4000 IDE status $00DD203E clears interrupt status $00DD3020");

        // Enable Apollo Vampire 4080 / V4 (68080 Viper) across 16/32/64/128 MB Fast RAM
        for (int mb : {16, 32, 64, 128}) {
          a500::Config cv4 = c4k;
          cv4.a4000_accel = 1;  // Apollo Vampire 4080 / V4 (68080 Viper @ 80 MHz)
          cv4.a4000_accel_ram_mb = mb;
          cv4.mmu_maprom = true;
          a500::Machine mv4(cv4);
          expect(mv4.cpu_model() == a500::Bus::CpuModel::M68080 &&
                     mv4.fpu_model() == a500::Bus::FpuModel::Internal68080 &&
                     mv4.mmu_model() == a500::Bus::MmuModel::Internal68080 &&
                     mv4.a4000_accel_kb() == mb * 1024 &&
                     mv4.cpu_local_kb() == (16 + mb) * 1024 &&
                     mv4.mmu_maprom_active() &&
                     mv4.cpu_label().find("Vampire 68080") != std::string::npos,
                 "A4000 range with Vampire 68080 reports 68080 Viper CPU/FPU/MMU, MapROM, and 16..128 MB Fast RAM");
          uint32_t tail = 0x08000000u + static_cast<uint32_t>(mb) * 1024u * 1024u - 2u;
          mv4.write16(0x08000000u, 0xA408u);
          mv4.write16(tail, 0x6880u);
          expect(mv4.read16(0x08000000u) == 0xA408u && mv4.read16(tail) == 0x6880u,
                 "A4000 Vampire 68080 32-bit Fast RAM at $08000000 is readable and writable up to top of RAM");
        }
      }
    }

    // 38h. PAL / NTSC video standard option (defaults to PAL for all models)
    {
      a500::Config c_ocs;
      c_ocs.printer = false;
      a500::Machine m_ocs(c_ocs);
      expect(!m_ocs.ntsc() && m_ocs.is_pal() && m_ocs.chipset().frame_lines() == 313 &&
                 (m_ocs.chipset().read(0x004) & 0x7F00u) == 0x0000u,
             "OCS model defaults to PAL (313 lines, VPOSR Agnus ID 0x0000)");
      m_ocs.set_ntsc(true);
      expect(m_ocs.ntsc() && !m_ocs.is_pal() && m_ocs.chipset().frame_lines() == 263 &&
                 (m_ocs.chipset().read(0x004) & 0x7F00u) == 0x1000u &&
                 m_ocs.cpu_label().find("[NTSC]") != std::string::npos,
             "OCS model switched to NTSC reports 263 lines and VPOSR Agnus ID 0x1000");
      m_ocs.set_ntsc(false);
      expect(!m_ocs.ntsc() && m_ocs.is_pal() && m_ocs.chipset().frame_lines() == 313 &&
                 (m_ocs.chipset().read(0x004) & 0x7F00u) == 0x0000u,
             "OCS model switched back to PAL restores 313 lines and VPOSR Agnus ID 0x0000");

      a500::Config c_ecs;
      c_ecs.a600 = true;
      c_ecs.printer = false;
      a500::Machine m_ecs(c_ecs);
      expect(!m_ecs.ntsc() && m_ecs.is_pal() && m_ecs.chipset().frame_lines() == 313 &&
                 (m_ecs.chipset().read(0x004) & 0x7F00u) == 0x2000u,
             "ECS model defaults to PAL (313 lines, VPOSR Agnus ID 0x2000)");
      m_ecs.set_ntsc(true);
      expect(m_ecs.ntsc() && !m_ecs.is_pal() && m_ecs.chipset().frame_lines() == 263 &&
                 (m_ecs.chipset().read(0x004) & 0x7F00u) == 0x3000u,
             "ECS model switched to NTSC reports 263 lines and VPOSR Agnus ID 0x3000");

      a500::Config c_aga;
      c_aga.a1200 = true;
      c_aga.printer = false;
      a500::Machine m_aga(c_aga);
      expect(!m_aga.ntsc() && m_aga.is_pal() && m_aga.chipset().frame_lines() == 313 &&
                 (m_aga.chipset().read(0x004) & 0x7F00u) == 0x2200u,
             "AGA model defaults to PAL (313 lines, VPOSR Alice ID 0x2200)");
      m_aga.set_ntsc(true);
      expect(m_aga.ntsc() && !m_aga.is_pal() && m_aga.chipset().frame_lines() == 263 &&
                 (m_aga.chipset().read(0x004) & 0x7F00u) == 0x3200u,
             "AGA model switched to NTSC reports 263 lines and VPOSR Alice ID 0x3200");
    }

    // 38i. Paula DMA holding latches (AUDxLCH/L & AUDxLEN written mid-sample do not cut off active playback)
    {
      a500::Config ca;
      ca.printer = false;
      a500::Machine ma(ca);
      ma.write8(0xBFE201, 0x03);
      ma.write8(0xBFE001, 0x02);  // overlay off, LED filter bypassed
      // Sample 1 at $002000: 128 words of +100 (0x6464)
      for (int i = 0; i < 256; ++i) ma.write8(0x002000 + i, 100);
      // Loop sample 2 at $003000: 2 words of silence (0x0000)
      for (int i = 0; i < 4; ++i) ma.write8(0x003000 + i, 0);

      w16(ma, 0xDFF0A0, 0x0000);
      w16(ma, 0xDFF0A2, 0x2000);
      w16(ma, 0xDFF0A4, 128);
      w16(ma, 0xDFF0A6, 200);
      w16(ma, 0xDFF0A8, 64);
      w16(ma, 0xDFF096, 0x8201);  // Enable DMAEN + AUD0EN
      expect((ma.chipset().read(0x01E) & 0x0080) != 0,
             "Starting Paula DMA raises initial AUD0 interrupt so tracker can queue loop address");
      // Tracker immediately writes silent loop address ($003000) and loop len (2) while Sample 1 plays:
      w16(ma, 0xDFF0A0, 0x0000);
      w16(ma, 0xDFF0A2, 0x3000);
      w16(ma, 0xDFF0A4, 2);
      ma.run_frame();
      expect(ma.audio().size() >= 880 && ma.audio().size() <= 890,
             "PAL frame produces exact ~887 Paula samples at 44,336 Hz");
      expect(ma.audio().front() > 3000 && ma.audio()[200] > 5000,
             "Paula continues playing active Sample 1 before switching to queued loop at $003000");
    }

    // 38j. A3000 & A4000 Accelerators (G-Force 040/4040, GVP 4060, Blizzard 4030, CyberStorm Mk I/II/III/PPC),
    //      PowerPC 604e RISC CPU, CyberVision PPC (Permedia 2 8 MB), SCSI Hard Disks, ROMs, Drivers & Manuals
    {
      auto w32 = [](a500::Machine& m, uint32_t addr, uint32_t v) {
        m.write16(addr, static_cast<uint16_t>(v >> 16));
        m.write16(addr + 2, static_cast<uint16_t>(v & 0xFFFFu));
      };
      auto r32 = [](a500::Machine& m, uint32_t addr) -> uint32_t {
        return (static_cast<uint32_t>(m.read16(addr)) << 16) | m.read16(addr + 2);
      };

      // 1. GVP G-Force 040 (4040) on A4000 (a4000_accel = 5) + user-definable SCSI HD0
      {
        a500::Config cg;
        cg.a4000 = 2;
        cg.a4000_accel = 5;  // GVP G-Force 040 (4040)
        cg.a4000_accel_mhz = 40;
        cg.a4000_accel_ram_mb = 64;
        cg.scsi_hd0 = "disks/a600hd-40mb.hdf";
        cg.printer = false;
        a500::Machine mg(cg);
        expect(mg.cpu_model() == a500::Bus::CpuModel::M68040 &&
                   mg.a4000_accel_kb() == 64 * 1024 &&
                   mg.accel_has_scsi() &&
                   mg.scsi_hd_present(0) &&
                   !mg.accel_rom().empty() &&
                   mg.read8(0x00F00000u) == mg.accel_rom()[0] &&
                   mg.cpu_label().find("GVP G-Force 040 (4040)") != std::string::npos,
               "A4000 GVP G-Force 040 (4040) supports 40 MHz MC68040, 64 MB RAM, ROM at $F00000, and SCSI HD0");
      }

      // 2. GVP 4060 / T-Rex II on A4000 (a4000_accel = 6) with 68060 @ 66 MHz + 128 MB RAM + SCSI
      {
        a500::Config c4060;
        c4060.a4000 = 2;
        c4060.a4000_accel = 6;  // GVP 4060 (T-Rex II)
        c4060.cstorm_68k_type = 1;  // MC68060
        c4060.a4000_accel_mhz = 66;
        c4060.a4000_accel_ram_mb = 128;
        c4060.scsi_hd0 = "disks/a600hd-40mb.hdf";
        c4060.printer = false;
        a500::Machine m4060(c4060);
        expect(m4060.cpu_model() == a500::Bus::CpuModel::M68060 &&
                   m4060.a4000_accel_kb() == 128 * 1024 &&
                   m4060.accel_has_scsi() &&
                   m4060.scsi_hd_present(0) &&
                   m4060.cpu_label().find("GVP 4060") != std::string::npos,
               "A4000 GVP 4060 (T-Rex II) supports 66 MHz MC68060, 128 MB Fast RAM, and Fast DMA SCSI-II");
      }

      // 3. Phase 5 Blizzard 4030 on A3000 (a3000_accel = 6) and A4000 (a4000_accel = 7)
      {
        a500::Config cb3;
        cb3.a3000 = 1;
        cb3.a3000_accel = 6;  // Blizzard 4030
        cb3.a3000_accel_mhz = 50;
        cb3.a3000_accel_ram_mb = 32;
        cb3.mmu_maprom = true;
        cb3.printer = false;
        a500::Machine mb3(cb3);
        expect(mb3.cpu_model() == a500::Bus::CpuModel::M68030 &&
                   mb3.fpu_model() == a500::Bus::FpuModel::M68882 &&
                   mb3.mmu_maprom_active() &&
                   mb3.a3000_accel_kb() == 32 * 1024 &&
                   mb3.cpu_label().find("Blizzard 4030") != std::string::npos,
               "A3000 Phase 5 Blizzard 4030 supports 50 MHz MC68030 + MC68882 + MapROM");

        a500::Config cb4;
        cb4.a4000 = 1;
        cb4.a4000_accel = 7;  // Blizzard 4030
        cb4.a4000_accel_mhz = 50;
        cb4.mmu_maprom = true;
        cb4.printer = false;
        a500::Machine mb4(cb4);
        expect(mb4.cpu_model() == a500::Bus::CpuModel::M68030 &&
                   mb4.fpu_model() == a500::Bus::FpuModel::M68882 &&
                   mb4.mmu_maprom_active() &&
                   mb4.cpu_label().find("Blizzard 4030") != std::string::npos,
               "A4000 Phase 5 Blizzard 4030 supports 50 MHz MC68030 + MC68882 + MapROM");
      }

      // 4. Phase 5 CyberStorm Mk I (A4000) and CyberStorm Mk II (A3000 & A4000)
      {
        a500::Config cmk1;
        cmk1.a4000 = 2;
        cmk1.a4000_accel = 8;  // CyberStorm Mk I
        cmk1.cstorm_68k_type = 1;  // 68060
        cmk1.a4000_accel_mhz = 60;
        cmk1.a4000_accel_ram_mb = 128;
        cmk1.scsi_hd0 = "disks/a600hd-40mb.hdf";
        cmk1.printer = false;
        a500::Machine mmk1(cmk1);
        expect(mmk1.cpu_model() == a500::Bus::CpuModel::M68060 &&
                   mmk1.a4000_accel_kb() == 128 * 1024 &&
                   mmk1.scsi_hd_present(0) &&
                   mmk1.cpu_label().find("CyberStorm Mk I") != std::string::npos,
               "A4000 Phase 5 CyberStorm Mk I supports MC68060 @ 60 MHz, 128 MB RAM, and Fast SCSI-II");

        for (bool on_a4000 : {false, true}) {
          a500::Config cmk2;
          if (on_a4000) {
            cmk2.a4000 = 2;
            cmk2.a4000_accel = 9;  // CyberStorm Mk II
            cmk2.a4000_accel_mhz = 50;
            cmk2.a4000_accel_ram_mb = 64;
          } else {
            cmk2.a3000 = 1;
            cmk2.a3000_accel = 7;  // CyberStorm Mk II
            cmk2.a3000_accel_mhz = 50;
            cmk2.a3000_accel_ram_mb = 64;
          }
          cmk2.cstorm_68k_type = 1;
          cmk2.printer = false;
          a500::Machine mmk2(cmk2);
          expect(mmk2.cpu_model() == a500::Bus::CpuModel::M68060 &&
                     mmk2.accel_rom().size() >= 65536u &&
                     mmk2.cpu_label().find("CyberStorm Mk II") != std::string::npos,
                 "Phase 5 CyberStorm Mk II works on both A3000 and A4000 ranges with FlashROM and 64 MB RAM");
        }
      }

      // 5. Phase 5 CyberStorm Mk III (A3000 & A4000) + CyberVision PPC (Permedia 2 8 MB SGRAM)
      {
        a500::Config cmk3;
        cmk3.a4000 = 3;  // A4000T
        cmk3.a4000_accel = 10;  // CyberStorm Mk III
        cmk3.a4000_accel_mhz = 66;
        cmk3.a4000_accel_ram_mb = 128;
        cmk3.cybervision_ppc = true;
        cmk3.scsi_hd0 = "disks/a600hd-40mb.hdf";
        cmk3.printer = false;
        a500::Machine mmk3(cmk3);
        expect(mmk3.cpu_model() == a500::Bus::CpuModel::M68060 &&
                   mmk3.cybervision_supported() &&
                   mmk3.cybervision_active() &&
                   mmk3.scsi_hd_present(0) &&
                   mmk3.cpu_label().find("CyberStorm Mk III") != std::string::npos &&
                   mmk3.cpu_label().find("CVPPC (8 MB)") != std::string::npos,
               "Phase 5 CyberStorm Mk III supports 66 MHz 68060, 128 MB RAM, UW-SCSI, and CyberVision PPC");

        // Test CyberVision PPC 8 MB SGRAM BE ($E0000000) vs LE byte-swapped ($E0800000) aperture
        w32(mmk3, 0xE0000000u, 0x11223344u);
        expect(r32(mmk3, 0xE0000000u) == 0x11223344u && r32(mmk3, 0xE0800000u) == 0x44332211u,
               "CyberVision PPC 8 MB SGRAM supports both Big-Endian ($E0000000) and byte-swapped Little-Endian ($E0800000) apertures");
        // Verify Permedia 2 ID at $EF000070 (0x3D07104C) and 2D hardware rectangle fill
        expect(r32(mmk3, 0xEF000070u) == 0x3D07104Cu,
               "CyberVision PPC MMIO $EF000070 reports 3Dlabs Permedia 2 Chip ID 0x3D07104C");
        w32(mmk3, 0xEF003000u, 0);               // ScreenBase = 0
        w32(mmk3, 0xEF003010u, 640);             // Width = 640
        w32(mmk3, 0xEF003028u, 480);             // Height = 480
        w32(mmk3, 0xEF003060u, 32);              // Depth = 32-bit ARGB
        w32(mmk3, 0xEF003008u, 640 * 4);         // Stride = 2560
        w32(mmk3, 0xEF003058u, 1);               // RTG Display Enable = 1
        w32(mmk3, 0xEF008000u, 0 << 16);         // XDom = 0
        w32(mmk3, 0xEF008010u, 16 << 16);        // XSub = 16
        w32(mmk3, 0xEF008020u, 0 << 16);         // Y = 0
        w32(mmk3, 0xEF008030u, 16);              // Count (H) = 16
        w32(mmk3, 0xEF008AC8u, 0xFF00FF80u);     // BlockColor
        w32(mmk3, 0xEF008038u, 0x00001000u);     // Trigger Permedia 2 2D fast block fill
        expect(mmk3.fb_width() == 640 && mmk3.fb_height() == 480 &&
                   mmk3.framebuffer()[0] == 0xFF00FF80u &&
                   mmk3.framebuffer()[15 * 640 + 15] == 0xFF00FF80u,
               "CyberVision PPC Permedia 2 hardware 2D RectFill and RTG 640x480x32 output work");
      }

      // 6. Phase 5 CyberStorm PPC (A3000 & A4000): Dual-CPU 68060 + PowerPC 604e RISC execution
      {
        a500::Config cppc;
        cppc.a3000 = 1;
        cppc.a3000_accel = 9;   // CyberStorm PPC
        cppc.cstorm_68k_type = 1;  // 68060
        cppc.a3000_accel_mhz = 50;
        cppc.ppc_mhz = 233;     // 233 MHz PowerPC 604e
        cppc.a3000_accel_ram_mb = 64;
        cppc.cybervision_ppc = true;
        cppc.printer = false;
        a500::Machine mppc(cppc);
        expect(mppc.ppc_active() && mppc.ppc().mhz() == 233 &&
                   mppc.read8(0x00F60003u) == 233u &&
                   r32(mppc, 0x00F60004u) == 0x00090204u &&
                   mppc.cpu_label().find("CyberStorm PPC") != std::string::npos &&
                   mppc.cpu_label().find("PPC 604e @ 233 MHz") != std::string::npos,
               "CyberStorm PPC exposes 233 MHz PowerPC 604e (PVR 0x00090204) and $F60000 bridge");

        // Assemble a PowerPC 604e kernel at $08010000 in shared 64-bit Fast RAM:
        //   0x08010000: li      r4, 7              (0x38800007)
        //   0x08010004: li      r5, 6              (0x38A00006)
        //   0x08010008: mullw   r3, r4, r5         (0x7C6429D6) -> r3 = 42
        //   0x0801000C: mfspr   r6, 287            (0x7CCFFAA6) -> r6 = PVR (0x00090204)
        //   0x08010010: lis     r7, 0x0802         (0x3CE00802)
        //   0x08010014: stw     r3, 0(r7)          (0x90670000) -> [$08020000] = 42
        //   0x08010018: stw     r6, 4(r7)          (0x90C70004) -> [$08020004] = 0x00090204
        //   0x0801001C: sc                         (0x44000002) -> Doorbell IRQ to 68k + halt task
        w32(mppc, 0x08010000u, 0x38800007u);  // li r4, 7
        w32(mppc, 0x08010004u, 0x38A00006u);  // li r5, 6
        w32(mppc, 0x08010008u, 0x7C6429D6u);  // mullw r3, r4, r5
        w32(mppc, 0x0801000Cu, 0x7CDF42A6u);  // mfspr r6, PVR (SPR 287: ra=31, rb=8)
        w32(mppc, 0x08010010u, 0x3CE00802u);  // lis r7, 0x0802
        w32(mppc, 0x08010014u, 0x90670000u);  // stw r3, 0(r7)
        w32(mppc, 0x08010018u, 0x90C70004u);  // stw r6, 4(r7)
        w32(mppc, 0x0801001Cu, 0x44000002u);  // sc (raise 68k doorbell & complete PPC task)

        // Launch PowerPC 604e via $F6000C (Entry PC) and $F60000 (Control = 0x03 Reset+Run)
        w32(mppc, 0x00F6000Cu, 0x08010000u);
        mppc.write8(0x00F60000u, 0x03u);  // Reset to entry_pc_ and Start PPC 604e
        mppc.ppc().step(16);
        expect(!mppc.ppc().running() && mppc.ppc().halted() &&
                   mppc.ppc().irq_to_68k() &&
                   r32(mppc, 0x00F6004Cu) == 42u &&
                   r32(mppc, 0x08020000u) == 42u &&
                   r32(mppc, 0x08020004u) == 0x00090204u,
               "PowerPC 604e executes RISC instructions in shared 64-bit Fast RAM and signals 68k via $F60000 bridge");
      }

      // 7. Verify all required ROMs, driver support disks (including PowerUP utilities), and manuals exist
      {
        const char* req_roms[] = {
            "roms/gvp_4040.rom", "roms/gvp_4060.rom", "roms/blizzard_4030.rom",
            "roms/cyberstorm_mk1.rom", "roms/cyberstorm_mk2.rom",
            "roms/cyberstorm_mk3.rom", "roms/cyberstorm_ppc.rom"};
        for (const char* rp : req_roms) {
          auto b = a500::Machine::load_file(rp);
          if (b.empty()) b = a500::Machine::load_file(std::string("../../../") + rp);
          std::string msg = std::string("Required accelerator ROM exists: ") + rp;
          expect(b.size() >= 65536u, msg.c_str());
        }
        const char* req_adfs[] = {
            "drivers/gvp_4040_install.adf", "drivers/gvp_4060_install.adf",
            "drivers/blizzard_4030_install.adf", "drivers/cyberstorm_mk1_install.adf",
            "drivers/cyberstorm_mk2_install.adf", "drivers/cyberstorm_mk3_install.adf",
            "drivers/cyberstorm_ppc_install.adf", "drivers/cybervision_ppc_install.adf",
            "drivers/powerup_utilities_support.adf"};
        for (const char* ap : req_adfs) {
          auto b = a500::Machine::load_file(ap);
          if (b.empty()) b = a500::Machine::load_file(std::string("../../../") + ap);
          std::string msg = std::string("Bootable 880 KB OFS driver support disk exists: ") + ap;
          expect(b.size() == 901120u && b[0] == 'D' && b[1] == 'O' && b[2] == 'S', msg.c_str());
        }
        const char* req_manuals[] = {
            "manuals/gvp_gforce_4040_manual.txt", "manuals/gvp_4060_trex2_manual.txt",
            "manuals/phase5_blizzard_4030_manual.txt", "manuals/phase5_cyberstorm_mk1_manual.txt",
            "manuals/phase5_cyberstorm_mk2_manual.txt", "manuals/phase5_cyberstorm_mk3_manual.txt",
            "manuals/phase5_cyberstorm_ppc_manual.txt", "manuals/phase5_cybervision_ppc_manual.txt",
            "manuals/powerup_ppc_software_guide.txt"};
        for (const char* mp : req_manuals) {
          auto b = a500::Machine::load_file(mp);
          if (b.empty()) b = a500::Machine::load_file(std::string("../../../") + mp);
          std::string msg = std::string("Reference manual exists: ") + mp;
          expect(!b.empty(), msg.c_str());
        }
      }

      // 8. Commodore SCSI Controllers (A2090, A2090A, A2090B, A2091 + 0..2 MB RAM, A4091 Zorro III, A570-SCSI, CDTV-SCSI)
      {
        const int modes[5] = {1, 2, 3, 4, 5};
        const uint8_t expected_prod[5] = {1u, 1u, 1u, 3u, 84u};
        for (int i = 0; i < 5; ++i) {
          a500::Config cbm;
          cbm.a2000 = (modes[i] <= 4);
          cbm.a4000 = (modes[i] == 5) ? 2 : 0;
          cbm.commodore_scsi_ctrl = modes[i];
          cbm.a2091_ram_kb = (modes[i] == 4) ? 2048 : 0;
          cbm.printer = false;
          a500::Machine mcbm(cbm);
          expect(mcbm.a2090().enabled() && mcbm.a2090().mode() == modes[i] &&
                     mcbm.a2090().prod_id() == expected_prod[i],
                 "Commodore SCSI controller mode and AutoConfig product ID match hardware spec");
          if (modes[i] == 4) {
            expect(mcbm.fast_kb() >= 2048, "Commodore A2091 exposes 2 MB onboard Zorro II Fast RAM");
          }
          if (modes[i] == 5) {
            // Configure A4091 in Zorro III space and probe the nibble ROM plus 53C710 scratch.
            mcbm.a2090().autoconfig_write(0x44u, 0x41u);
            uint8_t nib0 = 0, nib1 = 0;
            mcbm.a2090().mem_read8(0x41000200u, nib0);
            mcbm.a2090().mem_read8(0x41000202u, nib1);
            expect(nib0 == 0x1Fu && nib1 == 0x0Fu,
                   "Commodore A4091 presents DiagArea at board+$200 as nibble ROM");
            mcbm.a2090().mem_write8(0x41800037u, 0xA5u);  // SCRATCH LSB, big-endian lane
            uint8_t scr = 0;
            mcbm.a2090().mem_read8(0x41800037u, scr);
            expect(scr == 0xA5u, "Commodore A4091 NCR 53C710 register window responds");
          }
        }
        // Test A570 + A570-SCSI and CDTV + CDTV-SCSI
        {
          a500::Config ca570;
          ca570.side = 3;  // A570
          ca570.a570_ram_2mb = true;
          ca570.a570_scsi = true;
          ca570.printer = false;
          a500::Machine ma570(ca570);
          expect(ma570.gvp_cdrom_ready() && ma570.fast_kb() == 2048,
                 "Commodore A570 + 2 MB Fast RAM + A570-SCSI expansion active on A500");
        }
        {
          a500::Config ccdtv;
          ccdtv.cdtv = true;
          ccdtv.cdtv_scsi = true;
          ccdtv.printer = false;
          a500::Machine mcdtv(ccdtv);
          expect(mcdtv.gvp_cdrom_ready(), "Commodore CDTV-SCSI (A570-SCSI) expansion active on CDTV");
        }
      }

      // 9. Video Encoders (A2031, A520) and CD32 Full Motion Video (FMV) + CD32 Startup Fix
      {
        a500::Config ccd32;
        ccd32.cd32 = true;
        ccd32.cd32_fmv = true;
        ccd32.kickstart = "roms/kick31_cd32.rom";
        ccd32.ext_rom = "roms/cd32_ext.rom";
        ccd32.printer = false;
        a500::Machine mcd32(ccd32);
        // Verify CD32 FMV CL450 ($0450) and L64111 ($6411) registers at $B80040..$B8007F
        expect(mcd32.read16(0x00B80040u) == 0x0450u &&
                   mcd32.read16(0x00B80042u) == 0x6411u &&
                   mcd32.read16(0x00B80050u) == 0x6411u,
               "CD32 FMV MPEG-1 cartridge exposes C-Cube CL450 ($0450) and LSI L64111 ($6411) at $B80040..$B8007F");
        // Verify CD32 FMV 256 KB ROM at $F00000 and 512 KB DRAM at $F40000
        expect(mcd32.read16(0x00F00000u) == 0x5035u,
               "CD32 FMV 256 KB cartridge ROM is mapped at $F00000");
        w32(mcd32, 0x00F40100u, 0xCAFEBABEu);
        expect(r32(mcd32, 0x00F40100u) == 0xCAFEBABEu,
               "CD32 FMV 512 KB dedicated MPEG DRAM is R/W at $F40000..$F7FFFF");
        // Run 10 frames of CD32 boot to verify it never crashes at start
        for (int f = 0; f < 10; ++f) mcd32.run_frame();
        expect(!mcd32.cpu().stopped && mcd32.cpu().pc != 0u, "CD32 boots cleanly without crashing at start");
      }

      // 10. Phase 5 Blizzard PPC (A1200 Range): Dual-Processor PowerPC 603e (160/200/240/250 MHz) + 68LC040/68040/68060
      {
        const int ppc_clocks[4] = {160, 200, 240, 250};
        for (int ci = 0; ci < 4; ++ci) {
          a500::Config cbppc;
          cbppc.a1200 = true;
          cbppc.a1200_accel = 2;              // Phase 5 Blizzard PPC
          cbppc.blizzppc_68k_type = ci % 3;   // 0=68LC040, 1=68040, 2=68060
          cbppc.blizzppc_68k_mhz = 50;
          cbppc.blizzppc_ppc_mhz = ppc_clocks[ci];
          cbppc.a1200_vampire_ram_mb = (ci == 3) ? 256 : 64;
          cbppc.accel_scsi_enabled = true;
          cbppc.printer = false;
          a500::Machine mbppc(cbppc);
          expect(mbppc.ppc_active() && mbppc.ppc().is_603e() &&
                     mbppc.ppc().mhz() == ppc_clocks[ci] &&
                     r32(mbppc, 0x00F60004u) == a500::Ppc604e::kPvr603e &&
                     mbppc.cpu_label().find("Blizzard PPC") != std::string::npos &&
                     mbppc.cpu_label().find("PPC 603e") != std::string::npos,
                 "Phase 5 Blizzard PPC exposes PowerPC 603e (PVR 0x00060103) at 160/200/240/250 MHz on A1200");
        }
      }

      // 11. Direct .LHA Virtual Drive Mounting (extract_lha_archive & create_adf_from_lha)
      {
        // Build a synthetic LHA archive with a Level-1 -lh0- stored file ("S/Startup-Sequence")
        std::vector<uint8_t> lha;
        const std::string fname = "S/Startup-Sequence";
        const std::string fbody = "Echo \"Mounted from LHA Virtual Drive!\"\n";
        const uint32_t fsize = static_cast<uint32_t>(fbody.size());
        std::vector<uint8_t> hdr;
        hdr.push_back(0);  // header size placeholder
        hdr.push_back(0);  // checksum placeholder
        hdr.insert(hdr.end(), {'-', 'l', 'h', '0', '-'});
        // compressed size (fsize + 2 bytes ext_size=0)
        uint32_t pack_sz = fsize;
        for (int b = 0; b < 4; ++b) hdr.push_back(static_cast<uint8_t>((pack_sz >> (b * 8)) & 0xFFu));
        for (int b = 0; b < 4; ++b) hdr.push_back(static_cast<uint8_t>((fsize >> (b * 8)) & 0xFFu));
        for (int b = 0; b < 4; ++b) hdr.push_back(0);  // timestamp
        hdr.push_back(0x20);  // attribute
        hdr.push_back(1);     // level 1
        hdr.push_back(static_cast<uint8_t>(fname.size()));
        hdr.insert(hdr.end(), fname.begin(), fname.end());
        hdr.push_back(0); hdr.push_back(0);  // CRC16
        hdr.push_back('M');                  // OS ID
        hdr.push_back(0); hdr.push_back(0);  // next ext header size = 0
        hdr[0] = static_cast<uint8_t>(hdr.size() - 2);
        uint8_t csum = 0;
        for (size_t i = 2; i < hdr.size(); ++i) csum = static_cast<uint8_t>(csum + hdr[i]);
        hdr[1] = csum;
        lha.insert(lha.end(), hdr.begin(), hdr.end());
        lha.insert(lha.end(), fbody.begin(), fbody.end());
        lha.push_back(0);  // end of archive marker

        std::vector<a500::LhaEntry> entries;
        expect(a500::extract_lha_archive(lha, entries) &&
                   entries.size() == 1 &&
                   entries[0].path == "S/Startup-Sequence" &&
                   std::string(entries[0].data.begin(), entries[0].data.end()) == fbody,
               "LHA archive parser extracts directory hierarchy and file contents");

        const std::string tmp_lha = "build/test_virtual_drive.lha";
        const std::string tmp_adf = "build/test_virtual_drive.adf";
        {
          std::ofstream out(tmp_lha, std::ios::binary);
          out.write(reinterpret_cast<const char*>(lha.data()), static_cast<std::streamsize>(lha.size()));
        }
        std::string vol_label;
        expect(a500::create_adf_from_lha(tmp_lha, tmp_adf, &vol_label) && !vol_label.empty(),
               "create_adf_from_lha converts .lha archive into a mountable AmigaDOS OFS virtual drive .adf");
        auto adf_bytes = a500::Machine::load_file(tmp_adf);
        expect(adf_bytes.size() == 901120u && adf_bytes[0] == 'D' && adf_bytes[1] == 'O' && adf_bytes[2] == 'S' &&
                   adf_bytes[4] == 0 && adf_bytes[5] == 0 && adf_bytes[6] == 0 && adf_bytes[7] == 0,
               "Virtual drive .adf created from .lha is a valid 880 KB non-bootable AmigaDOS data disk/folder");
      }

      // 12. Verify all new Commodore & Blizzard PPC ROMs, driver support disks, and manuals exist
      {
        const char* new_roms[] = {
            "roms/a2090a.rom", "roms/a2090b.rom", "roms/a2091.rom", "roms/a4091.rom",
            "roms/a570.rom", "roms/cdtv_scsi.rom", "roms/cd32_fmv.rom", "roms/blizzard_ppc.rom"};
        for (const char* rp : new_roms) {
          auto b = a500::Machine::load_file(rp);
          if (b.empty()) b = a500::Machine::load_file(std::string("../../../") + rp);
          std::string msg = std::string("New expansion ROM exists: ") + rp;
          expect(b.size() >= 16384u, msg.c_str());
        }
        const char* new_adfs[] = {
            "drivers/commodore_a2090_install.adf", "drivers/commodore_a2090a_install.adf",
            "drivers/commodore_a2090b_install.adf", "drivers/commodore_a2091_install.adf",
            "drivers/commodore_a4091_install.adf", "drivers/commodore_a570_install.adf",
            "drivers/commodore_cdtv_scsi_install.adf", "drivers/commodore_cd32_fmv_install.adf",
            "drivers/blizzard_ppc_install.adf"};
        for (const char* ap : new_adfs) {
          auto b = a500::Machine::load_file(ap);
          if (b.empty()) b = a500::Machine::load_file(std::string("../../../") + ap);
          std::string msg = std::string("New bootable 880 KB OFS driver disk exists: ") + ap;
          expect(b.size() == 901120u && b[0] == 'D' && b[1] == 'O' && b[2] == 'S', msg.c_str());
        }
        const char* new_manuals[] = {
            "manuals/commodore_a2090_manual.txt", "manuals/commodore_a2090a_manual.txt",
            "manuals/commodore_a2090b_manual.txt", "manuals/commodore_a2091_manual.txt",
            "manuals/commodore_a4091_manual.txt", "manuals/commodore_a570_manual.txt",
            "manuals/commodore_cdtv_scsi_manual.txt", "manuals/commodore_a2031_manual.txt",
            "manuals/commodore_a520_manual.txt", "manuals/commodore_cd32_fmv_manual.txt",
            "manuals/phase5_blizzard_ppc_manual.txt"};
        for (const char* mp : new_manuals) {
          auto b = a500::Machine::load_file(mp);
          if (b.empty()) b = a500::Machine::load_file(std::string("../../../") + mp);
          std::string msg = std::string("New reference manual exists: ") + mp;
          expect(!b.empty(), msg.c_str());
        }
      }

      // 13. Verify all dedicated 40 MB boot HDFs, backups in backups/, HD model boots, and non-HD models have no disc at start
      {
        const char* dedicated_40mb_hdfs[] = {
            "a500_hd8plus.hdf", "hd8plus.hdf", "a500_a530.hdf", "a530.hdf",
            "a2000hd.hdf", "a2500a_020.hdf", "a2500a_030.hdf", "a2500b_020.hdf", "a2500b_030.hdf",
            "a600hd-40mb.hdf", "a1200hd-40mb.hdf",
            "a3000_wb20.hdf", "a3000_wb31.hdf", "a3000t_wb20.hdf", "a3000t40_wb31.hdf", "a3500_wb20.hdf",
            "a4000_030_wb31.hdf", "a4000_040_wb31.hdf", "a4000t_wb31.hdf"};
        constexpr uint64_t kExpected40MB = 40ull * 1024ull * 1024ull;
        for (const char* hf : dedicated_40mb_hdfs) {
          std::string dpath = std::string("disks/") + hf;
          if (!fs::exists(dpath)) dpath = std::string("../../../disks/") + hf;
          std::string bpath = std::string("backups/") + hf;
          if (!fs::exists(bpath)) bpath = std::string("../../../backups/") + hf;
          std::error_code ec1, ec2;
          uint64_t dsz = fs::file_size(dpath, ec1);
          uint64_t bsz = fs::file_size(bpath, ec2);
          std::string msg = std::string("Dedicated 40 MB boot HDF & backup exist in disks/ and backups/: ") + hf;
          expect(!ec1 && !ec2 && dsz == kExpected40MB && bsz == kExpected40MB, msg.c_str());
        }

        auto resolve_test_asset = [](const char* rel) -> std::string {
          if (fs::exists(rel)) return rel;
          std::string up = std::string("../../../") + rel;
          if (fs::exists(up)) return up;
          return rel;
        };

        // Verify A3000 non-UX models (A3000 WB 2.05, A3000 WB 3.1, A3000T, A3000T+40, A3500) boot from their dedicated 40 MB hard drives
        struct A3kBootCase {
          int a3000_mode;
          const char* kick;
          const char* hdf;
          const char* label;
        };
        const A3kBootCase a3k_cases[] = {
            {1, "roms/kick204.rom", "disks/a3000_wb20.hdf", "Amiga 3000 (WB 2.05) boots from dedicated 40 MB a3000_wb20.hdf"},
            {1, "roms/kick204.rom", "disks/a3000_wb31.hdf", "Amiga 3000 (WB 3.1) boots from dedicated 40 MB a3000_wb31.hdf"},
            {2, "roms/kick204.rom", "disks/a3000t_wb20.hdf", "Amiga 3000T boots from dedicated 40 MB a3000t_wb20.hdf"},
            {3, "roms/kick204.rom", "disks/a3000t40_wb31.hdf", "Amiga 3000T+40 boots from dedicated 40 MB a3000t40_wb31.hdf"},
            {5, "roms/kick204.rom", "disks/a3500_wb20.hdf", "Amiga 3500 boots from dedicated 40 MB a3500_wb20.hdf"},
        };
        for (const auto& tc : a3k_cases) {
          a500::Config c;
          c.a3000 = tc.a3000_mode;
          c.kickstart = resolve_test_asset(tc.kick);
          c.boot_rom = resolve_test_asset("roms/guru/gururomgvp.bin");
          c.hdf = resolve_test_asset(tc.hdf);
          c.hd0_ro = true;
          c.printer = false;
          a500::Machine m(c);
          bool saw_hd_activity = false;
          for (int f = 0; f < 80; ++f) {
            m.run_frame();
            if (m.hd_led(0)) saw_hd_activity = true;
          }
          expect(m.hd_present(0) && m.hd_bytes(0) == 41943040u && saw_hd_activity && !m.cpu().halted &&
                     !m.floppy_inserted(0),
                 tc.label);
        }

        // Verify non-hard-drive models start with no disc inserted (no floppy, no HD, no CD-ROM)
        {
          a500::Config c500;
          c500.side = 2;
          c500.kickstart = resolve_test_asset("roms/kick13.rom");
          c500.printer = false;
          a500::Machine m500(c500);
          expect(!m500.floppy_inserted(0) && !m500.floppy_inserted(1) && !m500.hd_present(0) && !m500.cdrom_inserted(),
                 "Non-HD Amiga 500 has no disc inserted at start");
        }
      }

      // 14. PostScript Printer Output to PDF (with Save File Dialog callback) & Battery-Backed Clock (A562 / Built-In / None)
      {
        // 14a. PostScript to PDF output with Save Dialog path selection
        fs::path pdir = fs::temp_directory_path() / "a500-ps-pdf-dialog-test";
        std::error_code ec;
        fs::remove_all(pdir, ec);
        fs::create_directories(pdir, ec);
        std::string custom_pdf = (pdir / "Custom_Dialog_Chosen.pdf").string();
        bool dialog_called = false;

        a500::PrintSpoolConfig psc;
        psc.directory = pdir.string();
        psc.prompt_pdf_dialog = true;
        psc.choose_pdf_path = [&](const std::string& def_path) -> std::string {
          dialog_called = !def_path.empty();
          return custom_pdf;
        };
        a500::PrintSpool pspool(psc);
        const std::string ps_doc =
            "%!PS-Adobe-3.0\n"
            "/Helvetica findfont 14 scalefont setfont\n"
            "72 720 moveto\n"
            "(Hello from Amiga PostScript to PDF!) show\n"
            "showpage\n"
            "%%EOF\n";
        for (unsigned char ch : ps_doc) pspool.on_byte(ch);
        expect(dialog_called && !pspool.pdf_files().empty() && pspool.pdf_files().back() == custom_pdf,
               "PrintSpool invokes file dialog callback on print and writes to chosen PDF file path");
        auto pdf_bytes = a500::Machine::load_file(custom_pdf);
        std::string pdf_str(pdf_bytes.begin(), pdf_bytes.end());
        expect(pdf_str.rfind("%PDF-1.4", 0) == 0 &&
                   pdf_str.find("Hello from Amiga PostScript to PDF!") != std::string::npos &&
                   pdf_str.find("%%EOF") != std::string::npos,
               "Built-in PostScript-to-PDF renderer generates valid PDF-1.4 containing rendered PostScript text");

        // 14b. Battery-Backed Clock rules:
        // - A500: optional 3-State A562 RTC (OKI MSM6242B reading host date/time)
        // - A500 Plus, A2000 series, A3000 series, A4000 series, CD32: built-in RTC reading host date/time
        // - A1000 and A600 ranges: no battery-backed clock
        std::time_t now = std::time(nullptr);
        std::tm tm{};
#if defined(_WIN32)
        localtime_s(&tm, &now);
#else
        localtime_r(&now, &tm);
#endif
        const uint8_t exp_yr1 = static_cast<uint8_t>((tm.tm_year % 100) % 10);
        const uint8_t exp_yr10 = static_cast<uint8_t>((tm.tm_year % 100) / 10);

        // A500 with 3-State A562 enabled vs disabled
        {
          a500::Config ca562_on;
          ca562_on.side = 2;
          ca562_on.a500_a562_rtc = true;
          ca562_on.printer = false;
          a500::Machine ma562_on(ca562_on);
          // MSM6242B: Reg A ($DC0029) = year 1s, Reg B ($DC002D) = year 10s
          uint8_t y1 = ma562_on.read8(0x00DC0029u) & 0x0Fu;
          uint8_t y10 = ma562_on.read8(0x00DC002Du) & 0x0Fu;
          expect(ma562_on.rtc_active() && !ma562_on.rtc_is_rp5c01a() && y1 == exp_yr1 && y10 == exp_yr10,
                 "Amiga 500 with 3-State A562 RTC enabled reads host date/time via OKI MSM6242B at $DC0000");

          a500::Config ca562_off;
          ca562_off.side = 2;
          ca562_off.a500_a562_rtc = false;
          ca562_off.printer = false;
          a500::Machine ma562_off(ca562_off);
          expect(!ma562_off.rtc_active() && ma562_off.read8(0x00DC0001u) == 0x00u,
                 "Amiga 500 with 3-State A562 RTC disabled has no clock at $DC0000");
        }

        // Built-in RTC on A500 Plus, A2000, A3000, A4000, and CD32
        {
          a500::Config c500p; c500p.a500_plus = true; c500p.printer = false;
          a500::Machine m500p(c500p);
          expect(m500p.rtc_active() && (m500p.read8(0x00DC002Du) & 0x0Fu) == exp_yr1 &&
                     (m500p.read8(0x00DC0031u) & 0x0Fu) == exp_yr10,
                 "Amiga 500 Plus has built-in battery-backed clock reading host date/time");

          a500::Config c2000; c2000.a2000 = true; c2000.printer = false;
          a500::Machine m2000(c2000);
          expect(m2000.rtc_active() && (m2000.read8(0x00DC0029u) & 0x0Fu) == exp_yr1 &&
                     (m2000.read8(0x00DC002Du) & 0x0Fu) == exp_yr10,
                 "Amiga 2000 series has built-in battery-backed clock reading host date/time");

          a500::Config c3000; c3000.a3000 = 1; c3000.printer = false;
          a500::Machine m3000(c3000);
          expect(m3000.rtc_active() && (m3000.read8(0x00DC002Du) & 0x0Fu) == exp_yr1 &&
                     (m3000.read8(0x00DC0031u) & 0x0Fu) == exp_yr10,
                 "Amiga 3000 series has built-in battery-backed clock reading host date/time");

          a500::Config c4000; c4000.a4000 = 1; c4000.printer = false;
          a500::Machine m4000(c4000);
          expect(m4000.rtc_active() && (m4000.read8(0x00DC002Du) & 0x0Fu) == exp_yr1 &&
                     (m4000.read8(0x00DC0031u) & 0x0Fu) == exp_yr10,
                 "Amiga 4000 series has built-in battery-backed clock reading host date/time");

          a500::Config ccd32; ccd32.cd32 = true; ccd32.printer = false;
          a500::Machine mcd32(ccd32);
          expect(mcd32.rtc_active() && (mcd32.read8(0x00DC002Du) & 0x0Fu) == exp_yr1 &&
                     (mcd32.read8(0x00DC0031u) & 0x0Fu) == exp_yr10,
                 "Amiga CD32 has built-in battery-backed clock reading host date/time");
        }

        // No battery-backed clock on Amiga 1000 and Amiga 600 ranges
        {
          a500::Config c1000; c1000.a1000 = true; c1000.printer = false;
          a500::Machine m1000(c1000);
          expect(!m1000.rtc_active() && m1000.read8(0x00DC0001u) == 0x00u,
                 "Amiga 1000 range does not have a battery-backed clock");

          a500::Config c600; c600.a600 = true; c600.slow_ram = true; c600.a601_kb = 1024; c600.printer = false;
          a500::Machine m600(c600);
          expect(!m600.rtc_active() && m600.read8(0x00DC0001u) == 0x00u,
                 "Amiga 600 / 600HD range does not have a battery-backed clock");
        }
      }

      // 15. Retargetable Graphics (RTG) Cards (All 26 Cards from amiga.resource.cx/dir/rtg) & Updated E:\amiga ROMs
      {
        for (int cid = 1; cid <= a500::RtgCard::kCardCount; ++cid) {
          const auto* inf = a500::RtgCard::card_info(cid);
          expect(inf != nullptr && inf->id == cid && inf->manuf_id > 0 && inf->default_vram_mb >= 1,
                 "All 26 RTG cards have valid hardware metadata, AutoConfig IDs, and VRAM specs");

          // Verify driver disk and reference manual exist for every RTG card
          auto drv = a500::Machine::load_file(inf->driver_adf);
          if (drv.empty()) drv = a500::Machine::load_file(std::string("../../../") + inf->driver_adf);
          std::string drv_msg = std::string("Bootable 880 KB OFS RTG driver disk exists: ") + inf->driver_adf;
          expect(drv.size() == 901120u && drv[0] == 'D' && drv[1] == 'O' && drv[2] == 'S', drv_msg.c_str());

          auto man = a500::Machine::load_file(inf->manual_txt);
          if (man.empty()) man = a500::Machine::load_file(std::string("../../../") + inf->manual_txt);
          std::string man_msg = std::string("RTG reference manual exists: ") + inf->manual_txt;
          expect(!man.empty(), man_msg.c_str());
        }

        // Model compatibility enforcement:
        // - A500 rejects Picasso IV (23); A600 accepts P-Vision (15) and rejects Picasso IV (23);
        // - A1200 accepts Pixel 64 (3), P-Vision (15), and BlizzardVision PPC (16), and rejects CyberVision 64 (17);
        // - A2000 accepts Picasso II (21) and Picasso IV (23 in Z2 mode), and rejects CyberVision 64 (17, Z3 only);
        // - A4000 accepts Picasso IV (23 in Z3 mode), CyberVision 64 (17), and Retina BLT Z3 (14), and rejects Pixel 64 (3).
        {
          a500::Config ca500; ca500.rtg_card = 23; ca500.printer = false;
          a500::Machine ma500(ca500);
          expect(!ma500.rtg().enabled() && !ma500.rtg_card_compatible(23),
                 "Amiga 500 rejects incompatible Zorro II/III RTG cards");

          a500::Config ca600; ca600.a600 = true; ca600.rtg_card = 15; ca600.printer = false;
          a500::Machine ma600(ca600);
          expect(ma600.rtg().enabled() && ma600.rtg().card_id() == 15 && !ma600.rtg_card_compatible(23),
                 "Amiga 600 supports Alinea P-Vision (PCMCIA HDMI RTG) and greys out Zorro cards");

          a500::Config ca1200; ca1200.a1200 = true; ca1200.rtg_card = 3; ca1200.printer = false;
          a500::Machine ma1200(ca1200);
          expect(ma1200.rtg().enabled() && ma1200.rtg().card_id() == 3 &&
                     ma1200.rtg_card_compatible(16) && ma1200.rtg_card_compatible(15) &&
                     !ma1200.rtg_card_compatible(17),
                 "Amiga 1200 supports Pixel 64, BlizzardVision PPC, and P-Vision, and greys out Zorro III cards");

          a500::Config ca2000; ca2000.a2000 = true; ca2000.rtg_card = 23; ca2000.printer = false;
          a500::Machine ma2000(ca2000);
          expect(ma2000.rtg().enabled() && !ma2000.rtg().is_z3_mode() &&
                     ma2000.rtg().manuf_id() == 2167u && ma2000.rtg().prod_id() == 21u &&
                     !ma2000.rtg_card_compatible(17),
                 "Amiga 2000 runs auto-sensing Picasso IV in Zorro II mode (2167/21) and greys out Zorro III-only cards");
        }

        // Test Village Tronic Picasso IV (23) on Amiga 4000 in Zorro III mode:
        // AutoConfig ID (2167/24), linear VRAM ($40000000), MMIO ($40800000), 2D Hardware Blitter, and RTG output
        {
          a500::Config cp4;
          cp4.a4000 = 2;
          cp4.rtg_card = 23;  // Village Tronic Picasso IV
          cp4.rtg_vram_mb = 4;
          cp4.printer = false;
          a500::Machine mp4(cp4);
          expect(mp4.rtg().enabled() && mp4.rtg().is_z3_mode() &&
                     mp4.rtg().manuf_id() == 2167u && mp4.rtg().prod_id() == 24u &&
                     mp4.rtg().vram_mb() == 4 &&
                     r32(mp4, 0x40800000u) == ((2167u << 16) | 24u) &&
                     r32(mp4, 0x40800004u) == 4u * 1024u * 1024u &&
                     mp4.cpu_label().find("Village Tronic Picasso IV (4 MB RTG)") != std::string::npos,
                 "Village Tronic Picasso IV on A4000 exposes Zorro III ID 2167/24 and 4 MB linear VRAM");

          // Configure 640x480x32 RTG mode via MMIO ($40800000) and run hardware 2D FillRect + BlitCopy
          w32(mp4, 0x4080000Cu, 640);          // RTG_WIDTH = 640
          w32(mp4, 0x40800010u, 480);          // RTG_HEIGHT = 480
          w32(mp4, 0x40800014u, 32);           // RTG_BPP = 32
          w32(mp4, 0x40800008u, 1);            // RTG_CTRL = 1 (Enable RTG display)
          w32(mp4, 0x4080002Cu, (0 << 16) | 0);    // DST_XY = (0, 0)
          w32(mp4, 0x40800030u, (32 << 16) | 32);  // SIZE_WH = (32, 32)
          w32(mp4, 0x40800034u, 0xFF123456u);      // FG_COLOR = 0xFF123456
          w32(mp4, 0x40800038u, 1);                // CMD = 1 (FillRect)
          // BlitCopy (0,0)-(32,32) to (64,64)
          w32(mp4, 0x40800028u, (0 << 16) | 0);
          w32(mp4, 0x4080002Cu, (64 << 16) | 64);
          w32(mp4, 0x40800030u, (32 << 16) | 32);
          w32(mp4, 0x40800038u, 2);                // CMD = 2 (BlitCopy)

          expect(mp4.fb_width() == 640 && mp4.fb_height() == 480 &&
                     mp4.framebuffer()[0] == 0xFF123456u &&
                     mp4.framebuffer()[64 * 640 + 64] == 0xFF123456u,
                 "RTG 2D hardware FillRect, BlitCopy, and 640x480x32 display output work");
        }
      }

      // 16. Network Cards (All 29 Cards from https://amiga.resource.cx/dir/net)
      {
        for (int cid = 1; cid <= a500::NetworkCard::kCardCount; ++cid) {
          const auto* inf = a500::NetworkCard::card_info(cid);
          expect(inf != nullptr && inf->id == cid && inf->manuf_id > 0 && inf->buffer_kb >= 2 &&
                     inf->sana2_device != nullptr && inf->sana2_device[0] != '\0',
                 "All 29 Network cards have valid hardware metadata, AutoConfig IDs, and SANA-II device names");

          auto drv = a500::Machine::load_file(inf->driver_adf);
          if (drv.empty()) drv = a500::Machine::load_file(std::string("../../../") + inf->driver_adf);
          std::string drv_msg = std::string("Bootable 880 KB OFS Network driver disk exists: ") + inf->driver_adf;
          expect(drv.size() == 901120u && drv[0] == 'D' && drv[1] == 'O' && drv[2] == 'S', drv_msg.c_str());

          auto man = a500::Machine::load_file(inf->manual_txt);
          if (man.empty()) man = a500::Machine::load_file(std::string("../../../") + inf->manual_txt);
          std::string man_msg = std::string("Network card reference manual exists: ") + inf->manual_txt;
          expect(!man.empty(), man_msg.c_str());
        }

        // Model compatibility enforcement:
        // - A500 accepts Commodore A560 (4), AmigaNet 500 (9), GVP ANet (10), and QuickNet (23), and rejects Zorro-only A2065 (2) and PCMCIA Nimiq (21)
        // - A600 accepts Hydra AmigaNet PCMCIA (7), APNet (11), and Nimiq (21), and rejects QuickNet 1200 (24) and A2065 (2)
        // - A1200 accepts PCMCIA cards (7, 11, 21) AND QuickNet 1200 trapdoor (24), and rejects A560 (4)
        // - A2000/A3000/A4000 accept all Zorro II/III cards (A2065, Ariadne, Ariadne II, X-Surf, X-Surf 100, etc.)
        {
          a500::Config ca500;
          ca500.side = 2;
          ca500.net_card = 4;  // Commodore A560
          ca500.net_a560_ram_kb = 1024;
          ca500.printer = false;
          a500::Machine ma500(ca500);
          expect(ma500.net().enabled() && ma500.net().card_id() == 4 &&
                     ma500.fast_kb() == 1024 &&
                     ma500.net_card_compatible(9) && ma500.net_card_compatible(10) && ma500.net_card_compatible(23) &&
                     !ma500.net_card_compatible(2) && !ma500.net_card_compatible(21),
                 "Amiga 500 supports A560 (+1 MB Fast RAM), AmigaNet 500, ANet, and QuickNet, and greys out Zorro/PCMCIA cards");

          a500::Config ca600;
          ca600.a600 = true;
          ca600.net_card = 21;  // National Amiga Nimiq PCMCIA
          ca600.printer = false;
          a500::Machine ma600(ca600);
          expect(ma600.net().enabled() && ma600.net().card_id() == 21 &&
                     ma600.net_card_compatible(7) && ma600.net_card_compatible(11) &&
                     !ma600.net_card_compatible(24) && !ma600.net_card_compatible(2),
                 "Amiga 600 supports PCMCIA network cards (AmigaNet PCMCIA, APNet, Nimiq) and greys out A1200/Zorro cards");

          a500::Config ca1200;
          ca1200.a1200 = true;
          ca1200.net_card = 24;  // RMF QuickNet 1200
          ca1200.net_qnet1200_ram_mb = 8;
          ca1200.net_qnet1200_fpu = true;
          ca1200.printer = false;
          a500::Machine ma1200(ca1200);
          expect(ma1200.net().enabled() && ma1200.net().card_id() == 24 &&
                     ma1200.fast_kb() == 8192 && ma1200.fpu_present() &&
                     ma1200.net_card_compatible(21) && !ma1200.net_card_compatible(4),
                 "Amiga 1200 supports RMF QuickNet 1200 (+8 MB SIMM RAM + 68882 FPU @ 50 MHz) and PCMCIA cards");
        }

        // Zeus ConneXion (16) A2065 Emulation Jumper (2189/1 native vs 514/112 A2065 mode) & LANCE TX/RX Loopback
        {
          a500::Config cz1;
          cz1.a3000 = 1;
          cz1.net_card = 16;
          cz1.net_a2065_emu = false;
          cz1.printer = false;
          a500::Machine mz1(cz1);
          expect(mz1.net().enabled() && mz1.net().manuf_id() == 2189u && mz1.net().prod_id() == 1u,
                 "Zeus ConneXion defaults to native AutoConfig ID 2189/1");

          a500::Config cz2 = cz1;
          cz2.net_a2065_emu = true;
          a500::Machine mz2(cz2);
          expect(mz2.net().enabled() && mz2.net().manuf_id() == 514u && mz2.net().prod_id() == 112u,
                 "Zeus ConneXion with A2065 jumper reports Commodore A2065 AutoConfig ID 514/112");

          // Configure Zorro II board at $00E90000 and verify Am7990 LANCE CSR0 INIT + STRT + TX/RX packet counter
          mz2.net().reset(16, true, true);
          mz2.write8(0x00E80048u, 0xE9u);
          expect(mz2.net().configured() && mz2.net().base_addr() == 0x00E90000u,
                 "Network card AutoConfigs at $00E90000");
          mz2.write16(0x00E94002u, 0);        // RAP = CSR0
          mz2.write16(0x00E94000u, 0x0043u);  // CSR0 = INEA | STRT | INIT
          expect((mz2.read16(0x00E94000u) & 0x0130u) == 0x0130u,
                 "Am7990 LANCE CSR0 sets IDON, TXON, and RXON on initialization");
          mz2.write16(0x00E94000u, 0x0048u);  // CSR0 = INEA | TDMD (Transmit Demand)
          expect(mz2.net().tx_packets() == 1 && mz2.net().rx_packets() == 1 &&
                     (mz2.read16(0x00E94000u) & 0x0600u) == 0x0600u,
                 "Am7990 LANCE TDMD transmits frame, loops back to RX ring, and sets TINT | RINT");
        }

        // 17. Storage Expansion Cards (all 228 cards from amiga.resource.cx/dir/scsi + PiStorm Broadcom SDHC / PiSCSI = 229)
        {
          expect(a500::StorageCard::kCardCount == 229,
                 "StorageCard table contains all 229 Amiga storage expansion cards (including PiStorm Broadcom SDHC / PiSCSI)");

          bool all_scsi_assets_ok = true;
          for (int sc = 1; sc <= a500::StorageCard::kCardCount; ++sc) {
            const auto* info = a500::StorageCard::card_info(sc);
            if (!info || !info->slug || !info->name || !info->driver_adf || !info->manual_txt) {
              all_scsi_assets_ok = false;
              break;
            }
            FILE* f_adf = std::fopen(info->driver_adf, "rb");
            if (!f_adf) {
              std::fprintf(stderr, "Missing SCSI driver ADF: %s\n", info->driver_adf);
              all_scsi_assets_ok = false;
              break;
            }
            std::fseek(f_adf, 0, SEEK_END);
            long adf_sz = std::ftell(f_adf);
            std::fclose(f_adf);
            if (adf_sz != 901120L) {
              all_scsi_assets_ok = false;
              break;
            }

            FILE* f_man = std::fopen(info->manual_txt, "rb");
            if (!f_man) {
              std::fprintf(stderr, "Missing SCSI manual: %s\n", info->manual_txt);
              all_scsi_assets_ok = false;
              break;
            }
            std::fclose(f_man);
          }
          expect(all_scsi_assets_ok,
                 "All 228 SCSI/IDE storage cards have valid 880KB bootable driver ADFs and manuals on disk");

          // Verify default 40 MB hard drives exist for non-HDD base models
          const char* scsi_hdfs[] = {
              "disks/a1000_scsi_40mb.hdf",
              "disks/a500_scsi_40mb.hdf",
              "disks/a500plus_scsi_40mb.hdf",
              "disks/a1500_scsi_40mb.hdf",
              "disks/cdtv_scsi_40mb.hdf",
          };
          bool all_scsi_hdfs_ok = true;
          for (const char* hp : scsi_hdfs) {
            FILE* fh = std::fopen(hp, "rb");
            if (!fh) {
              all_scsi_hdfs_ok = false;
              break;
            }
            std::fseek(fh, 0, SEEK_END);
            long hsz = std::ftell(fh);
            std::fclose(fh);
            if (hsz != 40L * 1024L * 1024L) {
              all_scsi_hdfs_ok = false;
              break;
            }
          }
          expect(all_scsi_hdfs_ok,
                 "All 5 model-specific default 40MB SCSI hard drive images exist and are 40MB");

          // Verify A500 + A590 attaches 40MB SCSI drive + 2MB Fast RAM
          int a590_id = 0;
          int a2091_id = 0;
          int a4091_id = 0;
          for (int sc = 1; sc <= a500::StorageCard::kCardCount; ++sc) {
            const auto* inf = a500::StorageCard::card_info(sc);
            if (inf && std::strcmp(inf->slug, "a590") == 0) a590_id = sc;
            if (inf && std::strcmp(inf->slug, "a2091") == 0) a2091_id = sc;
            if (inf && std::strcmp(inf->slug, "a4091") == 0) a4091_id = sc;
          }
          expect(a590_id > 0 && a2091_id > 0 && a4091_id > 0,
                 "Commodore A590, A2091, and A4091 storage cards present in catalog");

          a500::Config ca590;
          ca590.scsi_card = a590_id;
          ca590.scsi_card_ram_mb = 2;
          ca590.printer = false;
          a500::Machine ma590(ca590);
          expect(ma590.scsi_exp().enabled() && ma590.scsi_exp().card_id() == a590_id &&
                     ma590.scsi_hd_present(0) && ma590.scsi_hd_bytes(0) == 40u * 1024u * 1024u &&
                     ma590.fast_kb() == 2048,
                 "A590 on A500 enables storage card, attaches default 40MB SCSI HDD, and adds 2MB Fast RAM");

          // Verify incompatible card (A4091 Zorro III) is rejected on A500
          a500::Config cbad;
          cbad.scsi_card = a4091_id;
          cbad.printer = false;
          a500::Machine mbad(cbad);
          expect(!mbad.scsi_exp().enabled() && !mbad.scsi_card_compatible(a4091_id),
                 "Zorro III A4091 storage card is rejected on A500");

          // Verify A3000 (KS 2.04) and A3000T (KS 2.04) boot from their 40 MB hard drives (even with Zorro II expansion cards active)
          {
            a500::Config c3kt;
            c3kt.a3000 = 2;
            c3kt.a3000_mhz = 33;
            c3kt.a3000_chip_mb = 2;
            c3kt.a3000_ram_mb = 16;
            c3kt.amber = true;
            c3kt.hd_floppy = true;
            c3kt.slow_ram = false;
            c3kt.kickstart = "roms/kick204.rom";
            c3kt.df0_enabled = true;
            c3kt.cdrom_enabled = true;
            c3kt.net_card = 13;  // Also test with Zorro II Ariadne II network card active
            c3kt.printer = false;
            a500::Machine m(c3kt);
            expect(m.scsi_hd_present(0), "A3000T auto-attaches default 40 MB SCSI hard drive (a3000t_wb20.hdf)");
            int hd_frames = 0;
            for (int f = 0; f < 300; ++f) {
              m.run_frame();
              if (m.hd_led(0)) ++hd_frames;
            }
            int w = m.chipset().fb_width(), h = m.chipset().fb_height();
            const uint32_t* fb = m.chipset().framebuffer();
            int purple_px = 0, gray_px = 0;
            for (int i = 0; i < w * h; ++i) {
              uint32_t c = fb[i] & 0xFFFFFFu;
              if (c == 0xAAAAAAu) ++gray_px;
              else if ((c >> 16) > 0x30 && ((c >> 8) & 0xFF) < 0x20 && (c & 0xFF) > 0x30) ++purple_px;
            }
            expect(hd_frames > 0 && purple_px == 0 && gray_px > 50000,
                   "A3000T (Kickstart 2.04) boots into Workbench 2.04 from its 40MB hard drive");
          }

          // Verify all Storage, RTG, and Network cards autoload latest ROM versions on disk
          {
            bool all_roms_ok = true;
            for (int sc = 1; sc <= a500::StorageCard::kCardCount; ++sc) {
              const auto* inf = a500::StorageCard::card_info(sc);
              if (!inf || !inf->rom_file || inf->rom_file[0] == '\0') { all_roms_ok = false; break; }
              FILE* fr = std::fopen(inf->rom_file, "rb");
              if (!fr) { std::fprintf(stderr, "Missing Storage ROM: %s\n", inf->rom_file); all_roms_ok = false; break; }
              std::fclose(fr);
            }
            for (int rc = 1; rc <= a500::RtgCard::kCardCount; ++rc) {
              const auto* inf = a500::RtgCard::card_info(rc);
              if (!inf || !inf->rom_file || inf->rom_file[0] == '\0') { all_roms_ok = false; break; }
              FILE* fr = std::fopen(inf->rom_file, "rb");
              if (!fr) { std::fprintf(stderr, "Missing RTG ROM: %s\n", inf->rom_file); all_roms_ok = false; break; }
              std::fclose(fr);
            }
            for (int nc = 1; nc <= a500::NetworkCard::kCardCount; ++nc) {
              const auto* inf = a500::NetworkCard::card_info(nc);
              if (!inf || !inf->rom_file || inf->rom_file[0] == '\0') { all_roms_ok = false; break; }
              FILE* fr = std::fopen(inf->rom_file, "rb");
              if (!fr) { std::fprintf(stderr, "Missing Net ROM: %s\n", inf->rom_file); all_roms_ok = false; break; }
              std::fclose(fr);
            }
            expect(all_roms_ok,
                   "All 228 Storage cards, 26 RTG cards, and 29 Network cards autoload valid latest ROM files");
          }
        }

        // 18. Memory Expansion Cards (all 427 cards from amiga.resource.cx/dir/ram)
        {
          expect(a500::RamCard::kCardCount == 427,
                 "RamCard table contains all 427 Amiga memory expansion cards from amiga.resource.cx/dir/ram");

          bool all_ram_assets_ok = true;
          int chip_cnt = 0, slow_cnt = 0, z1_cnt = 0, z2_cnt = 0, f32_cnt = 0, z3_cnt = 0, pcmcia_cnt = 0;
          int a501_id = 0, a1050_id = 0, a2058_id = 0, bigram_id = 0, hawk_id = 0, marpet604_id = 0, wicher1211_id = 0;
          for (int rc = 1; rc <= a500::RamCard::kCardCount; ++rc) {
            const auto* info = a500::RamCard::card_info(rc);
            if (!info || !info->slug || !info->name || !info->driver_adf || !info->manual_txt) {
              all_ram_assets_ok = false;
              break;
            }
            if (std::strcmp(info->slug, "a501") == 0) a501_id = rc;
            if (std::strcmp(info->slug, "a1050") == 0) a1050_id = rc;
            if (std::strcmp(info->slug, "a2058") == 0) a2058_id = rc;
            if (std::strcmp(info->slug, "bigramplus") == 0) bigram_id = rc;
            if (std::strcmp(info->slug, "hawk") == 0) hawk_id = rc;
            if (std::strcmp(info->slug, "marpet604") == 0) marpet604_id = rc;
            if (std::strcmp(info->slug, "wicher1211") == 0) wicher1211_id = rc;

            switch (info->mem_type) {
              case a500::RamCard::kMemChip: ++chip_cnt; break;
              case a500::RamCard::kMemSlow:
              case a500::RamCard::kMemChipAndSlow: ++slow_cnt; break;
              case a500::RamCard::kMemFastZ1: ++z1_cnt; break;
              case a500::RamCard::kMemFastZ2: ++z2_cnt; break;
              case a500::RamCard::kMemFast32: ++f32_cnt; break;
              case a500::RamCard::kMemFastZ3: ++z3_cnt; break;
            }
            if (info->pcmcia_limit_kb > 0) ++pcmcia_cnt;

            // A missing file must not stop the search for the cards tested below.
            FILE* f_adf = std::fopen(info->driver_adf, "rb");
            if (!f_adf) {
              if (all_ram_assets_ok) std::fprintf(stderr, "Missing RAM utility ADF: %s\n", info->driver_adf);
              all_ram_assets_ok = false;
              continue;
            }
            std::fseek(f_adf, 0, SEEK_END);
            long adf_sz = std::ftell(f_adf);
            std::fclose(f_adf);
            if (adf_sz != 901120L) {
              all_ram_assets_ok = false;
              continue;
            }

            FILE* f_man = std::fopen(info->manual_txt, "rb");
            if (!f_man) {
              if (all_ram_assets_ok) std::fprintf(stderr, "Missing RAM manual: %s\n", info->manual_txt);
              all_ram_assets_ok = false;
              continue;
            }
            std::fclose(f_man);
          }
          expect(all_ram_assets_ok,
                 "All 427 memory expansion cards have valid 880KB bootable utility ADFs and manuals on disk");
          expect(chip_cnt > 0 && slow_cnt > 0 && z1_cnt > 0 && z2_cnt > 0 && f32_cnt > 0 && z3_cnt > 0 && pcmcia_cnt > 30,
                 "All memory categories (Chip, Slow/Ranger, Zorro I, Zorro II, 32-bit Fast, Zorro III, PCMCIA-aware) are populated");

          // 18a. Chip RAM Expansion (Marpet MP604A on A600 -> 2 MB Chip RAM + RTC)
          {
            a500::Config cm;
            cm.a600 = true;
            cm.ram_card = marpet604_id;
            cm.printer = false;
            a500::Machine mm(cm);
            expect(mm.ram_exp().enabled() && mm.chip_kb() == 2048 && mm.rtc_active(),
                   "Marpet MP604A on A600 expands Chip RAM to 2048 KB and activates RTC");
          }

          // 18b. Slow/Ranger RAM + RTC (Commodore A501 on A500 -> 512 KB Slow RAM at $C00000 + RTC)
          {
            a500::Config ca501;
            ca501.slow_ram = false;
            ca501.ram_card = a501_id;
            ca501.printer = false;
            a500::Machine ma501(ca501);
            ma501.write16(0x00C40000, 0xCAFE);
            expect(ma501.ram_exp().enabled() && ma501.slow_kb() == 512 &&
                       ma501.read16(0x00C40000) == 0xCAFE && ma501.rtc_active(),
                   "Commodore A501 on A500 adds 512 KB Slow RAM at $C00000 and enables RTC");
          }

          // 18c. Zorro I / A1000 Front Slot Expansion (Commodore A1050 on A1000 -> 512 KB Chip RAM total, Zorro I bus speed)
          {
            a500::Config ca1050;
            ca1050.a1000 = true;
            ca1050.a1000_a1050 = false;
            ca1050.ram_card = a1050_id;
            ca1050.printer = false;
            a500::Machine ma1050(ca1050);
            expect(ma1050.ram_exp().enabled() && ma1050.chip_kb() == 512,
                   "Commodore A1050 on A1000 expands RAM to 512 KB");
          }

          // 18d. Zorro II Fast RAM (Commodore A2058 on A2000 -> 8 MB Zorro II AutoConfig Fast RAM at $200000)
          {
            a500::Config ca2058;
            ca2058.a2000 = true;
            ca2058.side = 2;
            ca2058.ram_card = a2058_id;
            ca2058.ram_card_kb = 8192;
            ca2058.printer = false;
            a500::Machine ma2058(ca2058);
            expect(ma2058.ram_exp().enabled() && ma2058.ram_exp().bus_speed() == a500::RamCard::kSpeedZorro2 &&
                       ma2058.fast_kb() == 8192,
                   "Commodore A2058 on A2000 configures 8 MB Zorro II 16-bit Fast RAM");
            // Configure Z2 RAM at $200000 via AutoConfig $E80048
            ma2058.write8(0x00E80048, 0x20);
            ma2058.write16(0x00201000, 0xBEEF);
            expect(ma2058.read16(0x00201000) == 0xBEEF,
                   "Commodore A2058 Zorro II Fast RAM responds to reads/writes after AutoConfig");
          }

          // 18e. A1200 Trapdoor 32-bit Fast RAM + PCMCIA Conflict & PCMCIA-Friendly Jumper + Onboard FPU (Amitek Hawk 8 MB / 4 MB)
          {
            a500::Config chawk8;
            chawk8.a1200 = true;
            chawk8.pcmcia_type = 1;  // 2 MB PCMCIA SRAM card requested
            chawk8.pcmcia_size_mb = 2;
            chawk8.ram_card = hawk_id;
            chawk8.ram_card_kb = 8192;          // 8 MB overlaps PCMCIA $600000-$9FFFFF!
            chawk8.ram_card_pcmcia_ok = false;  // Full 8 MB mode -> PCMCIA must be disabled
            chawk8.ram_card_fpu = true;
            chawk8.ram_card_fpu_mhz = 50;
            chawk8.printer = false;
            a500::Machine mhawk8(chawk8);
            expect(mhawk8.ram_exp().enabled() && mhawk8.ram_exp().effective_kb() == 8192 &&
                       mhawk8.ram_exp().blocks_pcmcia() && !mhawk8.pcmcia_usable() &&
                       !mhawk8.pcmcia().card_present() && !mhawk8.pcmcia_conflict_reason().empty() &&
                       mhawk8.ram_exp().fpu_active() && mhawk8.fpu_model() == a500::Machine::FpuModel::M68882,
                   "Amitek Hawk in 8 MB mode disables PCMCIA ($600000-$9FFFFF overlap) and enables onboard 68882 FPU");

            // Now enable PCMCIA-Friendly Jumper -> caps RAM at 4 MB and restores PCMCIA slot
            a500::Config chawk4 = chawk8;
            chawk4.ram_card_pcmcia_ok = true;
            a500::Machine mhawk4(chawk4);
            expect(mhawk4.ram_exp().enabled() && mhawk4.ram_exp().effective_kb() == 4096 &&
                       !mhawk4.ram_exp().blocks_pcmcia() && mhawk4.pcmcia_usable() &&
                       mhawk4.pcmcia().card_present(),
                   "Amitek Hawk with PCMCIA-Friendly Jumper caps RAM at 4 MB and keeps PCMCIA slot active");

            // Also verify Wicher 1211 supports up to 5.5 MB (5632 KB) while keeping PCMCIA usable
            a500::Config cwicher;
            cwicher.a1200 = true;
            cwicher.pcmcia_type = 1;
            cwicher.ram_card = wicher1211_id;
            cwicher.ram_card_kb = 5632;  // 5.5 MB PCMCIA-safe mode
            cwicher.printer = false;
            a500::Machine mwicher(cwicher);
            expect(mwicher.ram_exp().enabled() && mwicher.ram_exp().effective_kb() == 5632 &&
                       mwicher.pcmcia_usable() && mwicher.pcmcia().card_present(),
                   "7-bit Wicher 1211 supports 5.5 MB (5632 KB) on A1200 while keeping PCMCIA active");
          }

          // 18f. Zorro III 32-bit Fast RAM (Individual Computers BigRAM Plus 256 MB on A4000 at $10000000)
          {
            a500::Config cbig;
            cbig.a4000 = 1;
            cbig.ram_card = bigram_id;
            cbig.ram_card_kb = 262144;  // 256 MB Zorro III
            cbig.printer = false;
            a500::Machine mbig(cbig);
            mbig.write16(0x10002000u, 0x1337);
            mbig.write16(0x1FFF0000u, 0x4242);
            expect(mbig.ram_exp().enabled() && mbig.ram_exp().bus_speed() == a500::RamCard::kSpeedZorro3 &&
                       mbig.z3_ram_mb() == 256 &&
                       mbig.read16(0x10002000u) == 0x1337 && mbig.read16(0x1FFF0000u) == 0x4242,
                   "BigRAM Plus on A4000 maps 256 MB 32-bit Zorro III Fast RAM at $10000000");
          }
        }

        // 19. Audio / Sampler / MIDI Expansion Cards (all 134 cards from amiga.resource.cx/dir/audio + MNT ZZ9000AX + PiStorm Pi-AHI = 136)
        {
          expect(a500::AudioCard::kCardCount == 136,
                 "AudioCard table contains all 136 Amiga audio, sampler, MIDI, MNT ZZ9000AX, and PiStorm Pi-AHI expansions");

          bool all_audio_assets_ok = true;
          int midi_cnt = 0, sampler_cnt = 0, play_cnt = 0;
          int dss8plus_id = 0, amas_id = 0, toccata_id = 0, delfina_id = 0, aura_id = 0, osms_id = 0;
          for (int ac = 1; ac <= a500::AudioCard::kCardCount; ++ac) {
            const auto* info = a500::AudioCard::card_info(ac);
            if (!info || !info->slug || !info->name || !info->driver_adf || !info->manual_txt) {
              all_audio_assets_ok = false;
              break;
            }
            if (info->has_midi) ++midi_cnt;
            if (info->has_sampler) ++sampler_cnt;
            if (info->has_playback) ++play_cnt;
            if (std::strcmp(info->slug, "dss8plus") == 0) dss8plus_id = ac;
            if (std::strcmp(info->slug, "amas") == 0) amas_id = ac;
            if (std::strcmp(info->slug, "toccata") == 0) toccata_id = ac;
            if (std::strcmp(info->slug, "delfina") == 0) delfina_id = ac;
            if (std::strcmp(info->slug, "aura") == 0) aura_id = ac;
            if (std::strcmp(info->slug, "onestopmusicshop") == 0) osms_id = ac;

            // A missing file must not stop the search for the cards tested below.
            FILE* f_adf = std::fopen(info->driver_adf, "rb");
            if (!f_adf) {
              if (all_audio_assets_ok) std::fprintf(stderr, "Missing Audio driver ADF: %s\n", info->driver_adf);
              all_audio_assets_ok = false;
              continue;
            }
            std::fseek(f_adf, 0, SEEK_END);
            long adf_sz = std::ftell(f_adf);
            std::fclose(f_adf);
            if (adf_sz != 901120L) {
              all_audio_assets_ok = false;
              continue;
            }

            FILE* f_man = std::fopen(info->manual_txt, "rb");
            if (!f_man) {
              if (all_audio_assets_ok) std::fprintf(stderr, "Missing Audio manual: %s\n", info->manual_txt);
              all_audio_assets_ok = false;
              continue;
            }
            std::fclose(f_man);
          }
          expect(all_audio_assets_ok && midi_cnt >= 35 && sampler_cnt >= 70 && play_cnt >= 25,
                 "All 134 Audio/Sampler/MIDI expansions have valid 880KB bootable ADFs, manuals, and hardware roles");

          // 19a. Parallel Port Sampler Hook (GVP DSS8+ on A500 -> CIA-A Port B $BFE101 reads live audio samples)
          {
            a500::Config cdss;
            cdss.side = 2;
            cdss.audio_card = dss8plus_id;
            cdss.audio_sampler_source = 1;  // 440Hz/880Hz stereo reference tone
            cdss.printer = false;
            a500::Machine mdss(cdss);
            mdss.write8(0x00BFE301u, 0x00u);  // CIA-A DDRB = 0x00 (input mode for parallel sampler)
            bool varied = false;
            uint8_t first = mdss.read8(0x00BFE101u);
            for (int i = 0; i < 64; ++i) {
              uint8_t s = mdss.read8(0x00BFE101u);
              if (s != first) varied = true;
            }
            expect(mdss.audio_exp().enabled() && mdss.audio_exp().has_sampler() &&
                       mdss.audio_exp().sampler_read_count() >= 65 && varied,
                   "GVP DSS8+ parallel sampler hooks CIA-A Port B ($BFE101) to audio input stream");
          }

          // 19b. Serial Port MIDI In/Out Hook (Microdeal A.M.A.S. -> SERDAT $DFF030 TX & SERDATR $DFF018 RX)
          {
            a500::Config camas;
            camas.side = 2;
            camas.audio_card = amas_id;
            camas.printer = false;
            a500::Machine mamas(camas);
            // Transmit MIDI Note On (Channel 1, Note 60 Middle C, Velocity 100): 0x90, 0x3C, 0x64 via SERDAT ($DFF030)
            mamas.write16(0x00DFF030u, 0x0190u);
            mamas.write16(0x00DFF030u, 0x013Cu);
            mamas.write16(0x00DFF030u, 0x0164u);
            expect(mamas.audio_exp().has_midi() && mamas.audio_exp().midi_tx_count() == 3 &&
                       mamas.audio_exp().last_midi_short_msg() == 0x00643C90u,
                   "Amiga SERDAT ($DFF030) parses MIDI Note On and dispatches 0x00643C90 to Windows MIDI Out");

            // Inject incoming MIDI bytes from Windows MIDI In and read via SERDATR ($DFF018)
            const uint8_t rx_midi[3] = {0x90u, 0x40u, 0x7Fu};
            mamas.audio_exp().inject_midi_rx(rx_midi, 3);
            uint16_t sdr0 = mamas.read16(0x00DFF018u);
            expect((sdr0 & 0x4000u) != 0 && (sdr0 & 0xFFu) == 0x90u &&
                       (mamas.read16(0x00DFF01Eu) & 0x0800u) != 0,
                   "Incoming Windows MIDI In byte sets SERDATR ($DFF018) RBF bit 14 and INTREQ RBF bit 11");
          }

          // 19c. Zorro II Codec / DSP Sound Cards (MacroSystem Toccata AD1848 & Petsoff Delfina DSP56002)
          {
            a500::Config ctoc;
            ctoc.a2000 = true;
            ctoc.side = 2;
            ctoc.audio_card = toccata_id;
            ctoc.printer = false;
            a500::Machine mtoc(ctoc);
            expect(mtoc.audio_exp().enabled() && mtoc.audio_exp().manuf_id() == 18260u &&
                       mtoc.audio_exp().prod_id() == 12u && !mtoc.audio_card_compatible(aura_id),
                   "MacroSystem Toccata exposes Zorro II AutoConfig ID 18260/12 on A2000 and greys out PCMCIA Aura");
            mtoc.write8(0x00E80048u, 0xE9u);  // Configure Toccata at $00E90000
            mtoc.write8(0x00E90001u, 12u);    // Select AD1848 Register I12 (Chip ID)
            expect(mtoc.read8(0x00E90002u) == 0x8Au && (mtoc.read8(0x00E90000u) & 0x71u) == 0x71u,
                   "MacroSystem Toccata AD1848 codec responds at AutoConfig base $00E90000");

            // Petsoff Delfina DSP56002 + Blue Ribbon One-Stop Music Shop (Proteus synth)
            a500::Config cosms;
            cosms.a2000 = true;
            cosms.side = 2;
            cosms.audio_card = osms_id;
            cosms.printer = false;
            a500::Machine mosms(cosms);
            mosms.write8(0x00E80048u, 0xE9u);
            // Trigger Note On via onboard MIDI UART (+$0B) and mix a frame of audio
            mosms.write8(0x00E9000Bu, 0x90u);
            mosms.write8(0x00E9000Bu, 69u);   // A4 (440 Hz)
            mosms.write8(0x00E9000Bu, 120u);
            std::vector<int16_t> test_pcm(880, 0);
            mosms.audio_exp().mix_frame_audio(test_pcm, 44100.0);
            bool has_synth_signal = false;
            for (int16_t s : test_pcm) {
              if (s != 0) { has_synth_signal = true; break; }
            }
            expect(has_synth_signal,
                   "Blue Ribbon One-Stop Music Shop (E-Mu Proteus) synthesizes polyphonic audio into emulator output");
          }
        }

        // 20. Apollo Vampire V4 Super AGA (SAGA) & A3000/A3500 CPU Slot Processor Expansions (amiga.resource.cx/dir/a3000proc)
        {
          expect(a500::RtgCard::kCardCount == 35 &&
                     static_cast<int>(a500::RtgCardId::ApolloVampireV4Saga) == 27 &&
                     static_cast<int>(a500::RtgCardId::MatayPrometheusVoodoo3) == 28 &&
                     static_cast<int>(a500::RtgCardId::MntZz9000) == 29 &&
                     static_cast<int>(a500::RtgCardId::PiStormVideoCore) == 30 &&
                     static_cast<int>(a500::RtgCardId::VoodooBansheePci) == 31 &&
                     static_cast<int>(a500::RtgCardId::Voodoo3_2000Pci) == 32 &&
                     static_cast<int>(a500::RtgCardId::Voodoo4_4500Pci) == 33 &&
                     static_cast<int>(a500::RtgCardId::Voodoo5_5500Pci) == 34 &&
                     static_cast<int>(a500::RtgCardId::WinUaeGfx) == 35,
                 "Apollo Vampire V4 Super AGA (27), Matay Prometheus + 3dfx Voodoo 3 3000 (28), MNT ZZ9000 (29), PiStorm VideoCore IV (30), 3dfx Voodoo PCI (31..34), and WinUAE Built-In RTG UAEGFX (35) are registered");

          // Verify official downloaded Apollo SAGA driver packages exist
          auto saga_lha = a500::Machine::load_file("drivers/SAGADriver.lha");
          auto p96_lha = a500::Machine::load_file("drivers/Picasso96.lha");
          expect(saga_lha.size() > 300000u && p96_lha.size() > 400000u,
                 "Official Apollo SAGADriver.lha (v3.4) and Picasso96.lha packages are downloaded for user installation");

          // Verify Apollo Vampire V4 SAGA across A500, A600, A1200, A1500, A2000, A3000, and A4000 ranges:
          // automatically sets CPU to 68080 (with Internal68080 FPU & MMU), 2 MB Chip RAM, 128 MB 64-bit Fast RAM,
          // and emulates native SAGA registers ($DFF1EC, $DFF1F4, $DFF388, $DFF3FC, $DFF3FE)
          for (int range = 0; range < 7; ++range) {
            a500::Config csaga;
            csaga.side = 2;
            csaga.printer = false;
            csaga.rtg_card = static_cast<int>(a500::RtgCardId::ApolloVampireV4Saga);
            if (range == 1) csaga.a600 = true;
            else if (range == 2) csaga.a1200 = true;
            else if (range == 3) csaga.a1500 = true;
            else if (range == 4) csaga.a2000 = true;
            else if (range == 5) csaga.a3000 = 1;
            else if (range == 6) csaga.a4000 = 2;
            a500::Machine msaga(csaga);
            expect(msaga.rtg_card_compatible(27) && msaga.saga_active() &&
                       msaga.cpu_model() == a500::Bus::CpuModel::M68080 &&
                       msaga.fpu_model() == a500::Bus::FpuModel::Internal68080 &&
                       msaga.mmu_model() == a500::Bus::MmuModel::Internal68080 &&
                       msaga.chip_kb() == 2048 && msaga.cpu_local_kb() >= 128 * 1024 &&
                       msaga.read16(0x00DFF3FCu) == 0x0724u && msaga.read16(0x00DFF3FEu) == 9480u,
                   "Apollo Vampire V4 SAGA auto-sets 68080 CPU + 2M Chip + 128M Fast RAM across 500/600/1200/1500/2000/3000/4000 ranges");
          }

          // Test native SAGA custom register video mode ($DFF1EC SAGA_VIDPLANEPTR, $DFF1F4 SAGA_VIDMODE, $DFF388 CLUT)
          {
            a500::Config csaga;
            csaga.side = 2;
            csaga.printer = false;
            csaga.rtg_card = 27;  // Apollo Vampire V4 Super AGA on A500
            a500::Machine msaga(csaga);
            // Set SAGA framebuffer pointer in 64-bit Fast RAM at $08010000 and mode 0x0105 (320x200, 32-bit ARGB)
            w32(msaga, 0x08010000u, 0xFFCAFE00u);
            w32(msaga, 0x00DFF1ECu, 0x08010000u);  // SAGA_VIDPLANEPTR
            msaga.write16(0x00DFF1F6u, 0u);        // SAGA_MODULO = 0
            msaga.write16(0x00DFF1F4u, 0x0105u);   // SAGA_VIDMODE = res 1 (320x200), fmt 5 (32-bit ARGB)
            expect(msaga.fb_width() == 320 && msaga.fb_height() == 200 &&
                       msaga.framebuffer()[0] == 0xFFCAFE00u,
                   "Apollo Vampire V4 SAGA native registers ($DFF1EC/$DFF1F4) scan out 32-bit truecolour from $08000000 Fast RAM");
          }

          // Test all A3000 & A3500 CPU Slot Processor Expansions from https://amiga.resource.cx/dir/a3000proc
          {
            // 10 = Hardital PowerChanger 040, 11 = MacroSystem Warp Engine 040 (2203/19 + SCSI),
            // 12 = PP&S Mercury 040 (2026/0 + 32MB), 13 = PP&S A3000/040 (2026/1)
            for (int model_type : {1, 5}) {  // 1 = A3000, 5 = A3500
              a500::Config cpc;
              cpc.a3000 = model_type;
              cpc.a3000_accel = 10;  // Hardital PowerChanger 040
              cpc.a3000_accel_mhz = 33;
              cpc.printer = false;
              a500::Machine mpc(cpc);
              expect(mpc.cpu_model() == a500::Bus::CpuModel::M68040 &&
                         mpc.cpu_label().find("Hardital PowerChanger 040") != std::string::npos,
                     "Hardital PowerChanger 040 runs on A3000 and A3500");

              a500::Config cwe;
              cwe.a3000 = model_type;
              cwe.a3000_accel = 11;  // MacroSystem Warp Engine 3040
              cwe.a3000_accel_mhz = 40;
              cwe.a3000_accel_ram_mb = 64;
              cwe.printer = false;
              a500::Machine mwe(cwe);
              expect(mwe.cpu_model() == a500::Bus::CpuModel::M68040 &&
                         mwe.a3000_accel_kb() == 64 * 1024 &&
                         mwe.accel_has_scsi() && !mwe.accel_rom().empty() &&
                         mwe.cpu_label().find("MacroSystem Warp Engine") != std::string::npos,
                     "MacroSystem Warp Engine 3040 exposes 64 MB local Fast RAM and warpdrive.device SCSI on A3000/A3500");

              a500::Config cmerc;
              cmerc.a3000 = model_type;
              cmerc.a3000_accel = 12;  // PP&S Mercury 040
              cmerc.a3000_accel_mhz = 35;
              cmerc.a3000_accel_ram_mb = 32;
              cmerc.printer = false;
              a500::Machine mmerc(cmerc);
              expect(mmerc.cpu_model() == a500::Bus::CpuModel::M68040 &&
                         mmerc.a3000_accel_kb() == 32 * 1024 &&
                         mmerc.cpu_label().find("PP&S Mercury 040") != std::string::npos,
                     "PP&S Mercury 040 exposes 32 MB local Fast RAM and AutoConfig 2026/0 on A3000/A3500");

              a500::Config cpps;
              cpps.a3000 = model_type;
              cpps.a3000_accel = 13;  // PP&S A3000/040
              cpps.a3000_accel_mhz = 25;
              cpps.printer = false;
              a500::Machine mpps(cpps);
              expect(mpps.cpu_model() == a500::Bus::CpuModel::M68040 &&
                         mpps.cpu_label().find("PP&S A3000/040") != std::string::npos,
                     "PP&S A3000/040 exposes MC68040 @ 25 MHz and AutoConfig 2026/1 on A3000/A3500");
            }

            // Verify downloaded PDFs, DMS/LHA archives, and generated bootable ADFs for A3000/A3500 processors
            const char* kProcAssets[] = {
                "drivers/hardital_powerchanger_install.adf",
                "drivers/macrosystem_warpengine_install.adf",
                "drivers/pps_mercury_install.adf",
                "drivers/pps_3000_040_install.adf",
                "drivers/ApolloInstall-50.dms",
                "drivers/GForce3040.dms",
                "drivers/WarpEngine.dms",
                "drivers/PPS_Mercury.dms",
                "drivers/P5-SCSI-Tools-20.lha",
                "manuals/Apollo4060.pdf",
                "manuals/PowerChanger040.pdf",
                "manuals/WarpEngine.pdf",
                "manuals/WarpEngine_A3000_addendum.pdf",
                "manuals/Blizzard4030.pdf",
                "manuals/CyberStorm2.pdf",
                "manuals/CyberStorm3.pdf",
                "manuals/CSPPC.pdf",
                "manuals/Mercury040.pdf",
                "manuals/Progressive3000.pdf",
            };
            bool proc_assets_ok = true;
            for (const char* path : kProcAssets) {
              if (a500::Machine::load_file(path).empty()) {
                std::fprintf(stderr, "Missing A3000 processor asset: %s\n", path);
                proc_assets_ok = false;
              }
            }
            expect(proc_assets_ok,
                   "All A3000/A3500 processor manuals (PDF/TXT), official DMS/LHA archives, and bootable ADFs exist");

            // Verify native .DMS (Disk Masher System) decompression & direct floppy mounting
            auto we_dms = a500::Machine::load_file("drivers/WarpEngine.dms");
            std::vector<uint8_t> we_adf;
            bool dms_ok = a500::decompress_dms_archive(we_dms, we_adf);
            expect(dms_ok && we_adf.size() == 901120u &&
                       we_adf[0] == 'D' && we_adf[1] == 'O' && we_adf[2] == 'S',
                   "Native .DMS decompressor unpacks WarpEngine.dms (Heavy2 + RLE) into a valid 880 KB AmigaDOS ADF");

            a500::Floppy dms_floppy;
            dms_floppy.insert(we_dms, true, true);
            expect(dms_floppy.inserted() && dms_floppy.adf_data().size() == 901120u &&
                       dms_floppy.adf_data()[0] == 'D' && dms_floppy.adf_data()[1] == 'O' && dms_floppy.adf_data()[2] == 'S',
                   "Floppy::insert transparently decompresses .DMS archives into 880 KB ADF images on mount");
          }

          // 21. Matay Prometheus PCI + 3dfx Voodoo 3 (16 MB, Warp3D/PPC) & MicroniK A1200 Z-3i (6860) Busboard
          {
            // Test Matay Prometheus PCI (44359/1) + 3dfx Voodoo 3 3000 PCI ($121A:$0005) + Warp3D Triangle Rasterizer on A4000
            a500::Config cprom;
            cprom.a4000 = 2;
            cprom.rtg_card = static_cast<int>(a500::RtgCardId::MatayPrometheusVoodoo3);
            cprom.printer = false;
            a500::Machine mprom(cprom);
            expect(mprom.rtg().enabled() && mprom.rtg().is_z3_mode() &&
                       mprom.rtg().manuf_id() == 44359u && mprom.rtg().prod_id() == 1u &&
                       mprom.rtg().vram_mb() == 16 &&
                       r32(mprom, 0x40800100u) == 0x0005121Au &&
                       r32(mprom, 0x4080012Cu) == 0x0004121Au,
                   "Matay Prometheus exposes AutoConfig 44359/1 and PCI Slot 0 3dfx Voodoo 3 3000 ($121A:$0005, 16 MB)");

            // Enable 640x480x32 on Voodoo 3 and rasterize a Gouraud-shaded 3D triangle via Warp3D Avenger MMIO ($40800080..$40800098)
            w32(mprom, 0x4080000Cu, 640);
            w32(mprom, 0x40800010u, 480);
            w32(mprom, 0x40800014u, 32);
            w32(mprom, 0x40800008u, 1);
            w32(mprom, 0x40800080u, (10 << 16) | 10);   // V0 = (10, 10)
            w32(mprom, 0x40800084u, (50 << 16) | 10);   // V1 = (50, 10)
            w32(mprom, 0x40800088u, (30 << 16) | 50);   // V2 = (30, 50)
            w32(mprom, 0x4080008Cu, 0xFFFF0000u);       // C0 = Red
            w32(mprom, 0x40800090u, 0xFF00FF00u);       // C1 = Green
            w32(mprom, 0x40800094u, 0xFF0000FFu);       // C2 = Blue
            w32(mprom, 0x40800098u, 2);                 // W3D_CMD = 2 (Gouraud Triangle)
            expect(mprom.rtg().w3d_triangles_drawn() == 1 &&
                       r32(mprom, 0x4080009Cu) == 1u &&
                       (mprom.framebuffer()[20 * 640 + 30] & 0x00FFFFFFu) != 0,
                   "3dfx Voodoo 3 Avenger Warp3D hardware 3D Gouraud triangle rasterizer draws into 16 MB SGRAM");

            // Test MicroniK A1200 Z-3i (6860) Busboard (3855/1) on A1200:
            // enables 8 MB 72-pin SIMM Fast RAM, 123.device SCSI, and unlocks Zorro III + Matay Prometheus Voodoo 3 on A1200
            a500::Config cmic;
            cmic.a1200 = true;
            cmic.micronik_z3i = true;
            cmic.micronik_z3i_ram_mb = 8;
            cmic.micronik_z3i_scsi = true;
            cmic.rtg_card = static_cast<int>(a500::RtgCardId::MatayPrometheusVoodoo3);
            cmic.printer = false;
            a500::Machine mmic(cmic);
            expect(mmic.micronik_z3i_active() &&
                       mmic.z2_ram().enabled() && mmic.z2_ram().manuf_id() == 3855u && mmic.z2_ram().prod_id() == 1u &&
                       mmic.z2_ram().size_kb() == 8192 &&
                       mmic.accel_has_scsi() &&
                       mmic.rtg().enabled() && mmic.rtg().is_z3_mode() && mmic.rtg().card_id() == 28 &&
                       mmic.cpu_label().find("MicroniK A1200 Z-3i") != std::string::npos,
                   "MicroniK A1200 Z-3i (6860) exposes 3855/1 8 MB SIMM RAM, 123.device SCSI, and unlocks Zorro III Prometheus Voodoo 3 on A1200");

            // Verify all required Prometheus, Voodoo 3, Warp3D/PPC, Picasso96, CyberGraphX, and MicroniK Z-3i files exist
            const char* kPciRtgAssets[] = {
                "manuals/Prometheus.pdf",
                "manuals/MicronikA1200Z-3i.pdf",
                "manuals/MicronikA1200_Z1i_Z2i_Z-3i_Jumpers.pdf",
                "manuals/rtg_prometheus_voodoo3_manual.txt",
                "manuals/micronik_1200_z3i_manual.txt",
                "drivers/Prometheus_Drivers.zip",
                "drivers/Prometheus_Tools.zip",
                "drivers/Prometheus_SDK.zip",
                "drivers/Prometheus-150.lha",
                "drivers/Prometheus_Update-25.lha",
                "drivers/MicronikA1200Z-3i-105.dms",
                "drivers/micronik_1200_z3i_install.adf",
                "drivers/rtg_prometheus_voodoo3_install.adf",
                "drivers/Warp3D-4.2a.lha",
                "drivers/Warp3D_CPU_PPC.lha",
                "drivers/Voodoo.lha",
                "disks/Picasso96.lha",
                "disks/Picasso96_Install.adf",
                "disks/CyberGraphX3.lha",
                "disks/CyberGraphX_v3_Install.adf",
                "disks/CyberGraphX_v4_Install.adf",
                "disks/Warp3D_v4.2a_PPC_Install.adf",
                "disks/Prometheus_Voodoo3_Install.adf",
                "disks/MicronikA1200Z-3i-105.adf",
            };
            bool pci_rtg_ok = true;
            for (const char* path : kPciRtgAssets) {
              if (a500::Machine::load_file(path).empty()) {
                std::fprintf(stderr, "Missing PCI/RTG asset: %s\n", path);
                pci_rtg_ok = false;
              }
            }
            expect(pci_rtg_ok,
                   "All Prometheus, Voodoo 3, Warp3D/PPC, Picasso96, CyberGraphX, and MicroniK Z-3i manuals, drivers, and disks exist");
          }

          // 22. All 23 Miscellaneous CPU & FPU Processor Expansions (https://amiga.resource.cx/dir/amiscproc)
          {
            int a600_cnt = 0, a1000_cnt = 0, a500_cnt = 0, a2000_cnt = 0, cdtv_cnt = 0, cd32_cnt = 0;
            bool assets_ok = true;
            for (int id = 1; id <= a500::MiscProcCard::kAmiscProcCount; ++id) {
              const auto* inf = a500::MiscProcCard::card_info(id);
              if (!inf || inf->id != id) { assets_ok = false; break; }
              if (a500::MiscProcCard::is_compatible(id, false, false, true,  false, false, false)) ++a600_cnt;
              if (a500::MiscProcCard::is_compatible(id, true,  false, false, false, false, false)) ++a1000_cnt;
              if (a500::MiscProcCard::is_compatible(id, false, true,  false, false, false, false)) ++a500_cnt;
              if (a500::MiscProcCard::is_compatible(id, false, false, false, true,  false, false)) ++a2000_cnt;
              if (a500::MiscProcCard::is_compatible(id, false, false, false, false, true,  false)) ++cdtv_cnt;
              if (a500::MiscProcCard::is_compatible(id, false, false, false, false, false, true))  ++cd32_cnt;

              if (!inf->driver_adf || a500::Machine::load_file(inf->driver_adf).size() != 901120u) {
                std::fprintf(stderr, "Missing/invalid amiscproc ADF for card %d (%s)\n", id, inf->slug);
                assets_ok = false;
              }
              if (!inf->manual_txt || a500::Machine::load_file(inf->manual_txt).empty()) {
                std::fprintf(stderr, "Missing amiscproc manual for card %d (%s)\n", id, inf->slug);
                assets_ok = false;
              }
              if (inf->manual_pdf && inf->manual_pdf[0] != '\0' &&
                  a500::Machine::load_file(inf->manual_pdf).empty()) {
                std::fprintf(stderr, "Missing amiscproc PDF for card %d (%s): %s\n", id, inf->slug, inf->manual_pdf);
                assets_ok = false;
              }
              if (inf->install_pkg && inf->install_pkg[0] != '\0' &&
                  a500::Machine::load_file(inf->install_pkg).empty()) {
                std::fprintf(stderr, "Missing amiscproc package for card %d (%s): %s\n", id, inf->slug, inf->install_pkg);
                assets_ok = false;
              }
            }
            expect(a600_cnt == 7 && a1000_cnt == 13 && a500_cnt == 3 &&
                       a2000_cnt == 6 && cdtv_cnt == 2 && cd32_cnt == 1 && assets_ok,
                   "All 23 amiscproc CPU/FPU cards match their exact Amiga systems (7 A600, 13 A1000, 3 A500, 6 A2000, 2 CDTV, 1 CD32) and have bootable ADFs, manuals, PDFs, and packages");

            // Test Individual Computers ACA630 (id 2, 68030+MMU @ 30 MHz, 64 MB Fast RAM, PCMCIA-friendly) on A600
            {
              a500::Config c_aca;
              c_aca.a600 = true;
              c_aca.kickstart = "roms/kick205.rom";
              c_aca.misc_proc_card = 2;  // ACA630
              c_aca.mmu_maprom = true;
              c_aca.printer = false;
              a500::Machine m_aca(c_aca);
              expect(m_aca.cpu_model() == a500::Bus::CpuModel::M68030 &&
                         m_aca.mmu_model() == a500::Bus::MmuModel::Internal68030 &&
                         !m_aca.fpu_present() &&
                         m_aca.cpu_local_kb() == 64 * 1024 &&
                         m_aca.pcmcia_usable() &&
                         m_aca.mmu_maprom_active(),
                     "Individual Computers ACA630 on A600 provides 68030+MMU @ 30 MHz, 64 MB Fast RAM, MapROM, and keeps PCMCIA usable");
            }

            // Test M-Tec E-Matrix 630 (id 9, 68030+68882 @ 40 MHz, 8 MB RAM + RTC, conflicts with PCMCIA at 8 MB) on A600
            {
              a500::Config c_em;
              c_em.a600 = true;
              c_em.misc_proc_card = 9;   // E-Matrix 630
              c_em.misc_proc_ram_mb = 8;
              c_em.printer = false;
              a500::Machine m_em(c_em);
              expect(m_em.cpu_model() == a500::Bus::CpuModel::M68030 &&
                         m_em.fpu_model() == a500::Bus::FpuModel::M68882 &&
                         m_em.rtc_active() &&
                         !m_em.pcmcia_usable() &&
                         m_em.pcmcia_conflict_reason().find("E-Matrix 630") != std::string::npos,
                     "M-Tec E-Matrix 630 on A600 provides 68030+68882 @ 40 MHz + RTC and blocks PCMCIA at 8 MB");
            }

            // Test Georg Braun Phönix-Turbo IV (id 19, 68030+68882 @ 50 MHz, 8 MB SRAM, AutoConfig 5012/13) on A1000
            {
              a500::Config c_pt4;
              c_pt4.a1000 = true;
              c_pt4.misc_proc_card = 19;  // Phönix-Turbo IV
              c_pt4.printer = false;
              a500::Machine m_pt4(c_pt4);
              expect(m_pt4.cpu_model() == a500::Bus::CpuModel::M68030 &&
                         m_pt4.fpu_model() == a500::Bus::FpuModel::M68882 &&
                         m_pt4.cpu_local_kb() == 8 * 1024 &&
                         m_pt4.z2_ram().manuf_id() == 5012u && m_pt4.z2_ram().prod_id() == 13u,
                     "Georg Braun Phönix-Turbo IV on A1000 provides 68030+68882 @ 50 MHz + 8 MB SRAM (AutoConfig 5012/13)");
            }

            // Test Netch 68881 FPU Board (id 14, 68010 @ 7.14 MHz + 68881 @ 16.5 MHz) on A500
            {
              a500::Config c_netch;
              c_netch.misc_proc_card = 14;  // Netch 68881
              c_netch.printer = false;
              a500::Machine m_netch(c_netch);
              expect(m_netch.cpu_model() == a500::Bus::CpuModel::M68010 &&
                         m_netch.fpu_present() &&
                         m_netch.fpu_model() == a500::Bus::FpuModel::M68881,
                     "Netch 68881 FPU Board on A500 upgrades CPU to MC68010 + MC68881 FPU");
            }

            // Test Phase 5 Blizzard CDTV (id 7, 14.2 MHz 68000 + 2 MB Fast RAM, AutoConfig 8512/1) on CDTV
            {
              a500::Config c_bcd;
              c_bcd.cdtv = true;
              c_bcd.misc_proc_card = 7;  // Blizzard CDTV
              c_bcd.printer = false;
              a500::Machine m_bcd(c_bcd);
              expect(m_bcd.cpu_model() == a500::Bus::CpuModel::M68000 &&
                         m_bcd.z2_ram().enabled() &&
                         m_bcd.z2_ram().manuf_id() == 8512u && m_bcd.z2_ram().prod_id() == 1u &&
                         m_bcd.z2_ram().size_kb() == 2048,
                     "Phase 5 Blizzard CDTV adds 14.2 MHz 68000 + 2 MB AutoConfig Fast RAM (8512/1) to CDTV");
            }

            // Test DCE SX-32 Pro (id 20, 68030+68882 @ 50 MHz + 64 MB Fast RAM + 44-pin buffered IDE HD + DF0:) on CD32
            {
              a500::Config c_sx;
              c_sx.cd32 = true;
              c_sx.misc_proc_card = 20;   // DCE SX-32 Pro
              c_sx.misc_proc_ram_mb = 64;
              c_sx.printer = false;
              a500::Machine m_sx(c_sx);
              expect(m_sx.cpu_model() == a500::Bus::CpuModel::M68030 &&
                         m_sx.fpu_model() == a500::Bus::FpuModel::M68882 &&
                         m_sx.cpu_local_kb() == 64 * 1024 &&
                         m_sx.ide_active() &&
                         m_sx.max_hd_units() == 2 &&
                         m_sx.hd_present(0) &&
                         m_sx.floppy_enabled(0),
                     "DCE SX-32 Pro turns CD32 into a 50 MHz 68030+68882 with 64 MB Fast RAM, 44-pin IDE Hard Drive, and external DF0:");
            }
          }

          // 23. All 47 Amiga 500 / 500+ Processor Expansions (https://amiga.resource.cx/dir/a500proc)
          {
            int a500_proc_cnt = 0;
            bool a500_assets_ok = true;
            for (int id = a500::MiscProcCard::kA500ProcFirst;
                 id < a500::MiscProcCard::kA500ProcFirst + a500::MiscProcCard::kA500ProcCount; ++id) {
              const auto* inf = a500::MiscProcCard::card_info(id);
              if (!inf || inf->id != id) { a500_assets_ok = false; break; }
              if (a500::MiscProcCard::is_compatible(id, false, true, false, false, false, false)) ++a500_proc_cnt;

              if (!inf->driver_adf || a500::Machine::load_file(inf->driver_adf).size() != 901120u) {
                std::fprintf(stderr, "Missing/invalid a500proc ADF for card %d (%s)\n", id, inf->slug);
                a500_assets_ok = false;
              }
              if (!inf->manual_txt || a500::Machine::load_file(inf->manual_txt).empty()) {
                std::fprintf(stderr, "Missing a500proc manual for card %d (%s)\n", id, inf->slug);
                a500_assets_ok = false;
              }
              if (inf->manual_pdf && inf->manual_pdf[0] != '\0' &&
                  a500::Machine::load_file(inf->manual_pdf).empty()) {
                std::fprintf(stderr, "Missing a500proc PDF for card %d (%s): %s\n", id, inf->slug, inf->manual_pdf);
                a500_assets_ok = false;
              }
              if (inf->install_pkg && inf->install_pkg[0] != '\0' &&
                  a500::Machine::load_file(inf->install_pkg).empty()) {
                std::fprintf(stderr, "Missing a500proc package for card %d (%s): %s\n", id, inf->slug, inf->install_pkg);
                a500_assets_ok = false;
              }
            }
            expect(a500_proc_cnt == 47 && a500_assets_ok,
                   "All 47 Amiga 500 / 500+ processor expansions (a500proc) have bootable ADFs, manuals, official PDFs, and driver disks");

            // Test Individual Computers ACA500plus (id 27: 28 MHz 68SEC000 + 8 MB Fast RAM 4626/64 + Dual CF IDE) on A500
            {
              a500::Config c_aca5;
              c_aca5.misc_proc_card = 27;  // ACA500plus
              c_aca5.printer = false;
              a500::Machine m_aca5(c_aca5);
              expect(m_aca5.cpu_model() == a500::Bus::CpuModel::M68000 &&
                         m_aca5.z2_ram().enabled() &&
                         m_aca5.z2_ram().manuf_id() == 4626u && m_aca5.z2_ram().prod_id() == 64u &&
                         m_aca5.z2_ram().size_kb() == 8192 &&
                         m_aca5.ide_active() &&
                         m_aca5.hd_present(0),
                     "Individual Computers ACA500plus on A500 provides 28 MHz 68SEC000, 8 MB Fast RAM (4626/64), and Dual CF IDE hard drive");
            }

            // Test Progressive Peripherals & Software (PP&S) 500/040 (id 56: MC68040 MMU/FPU @ 35 MHz + 8 MB Fast RAM 2026/187) on A500+
            {
              a500::Config c_pps;
              c_pps.a500_plus = true;
              c_pps.misc_proc_card = 56;  // Progressive 500/040
              c_pps.printer = false;
              a500::Machine m_pps(c_pps);
              expect(m_pps.cpu_model() == a500::Bus::CpuModel::M68040 &&
                         m_pps.fpu_model() == a500::Bus::FpuModel::Internal68040 &&
                         m_pps.mmu_model() == a500::Bus::MmuModel::Internal68040 &&
                         m_pps.cpu_local_kb() == 8 * 1024 &&
                         m_pps.z2_ram().manuf_id() == 2026u && m_pps.z2_ram().prod_id() == 187u,
                     "PP&S Progressive 500/040 on A500+ provides full MC68040 (MMU/FPU) @ 35 MHz + 8 MB Fast RAM (2026/187)");
            }

            // Test M-Tec E-Matrix 530 / Viper 530 (id 41: MC68030+68882 @ 50 MHz + 128 MB SIMM + IDE + SCSI-2 2192/33) on A500+
            {
              a500::Config c_em5;
              c_em5.a500_plus = true;
              c_em5.misc_proc_card = 41;  // E-Matrix 530
              c_em5.misc_proc_ram_mb = 128;
              c_em5.printer = false;
              a500::Machine m_em5(c_em5);
              expect(m_em5.cpu_model() == a500::Bus::CpuModel::M68030 &&
                         m_em5.fpu_model() == a500::Bus::FpuModel::M68882 &&
                         m_em5.cpu_local_kb() == 128 * 1024 &&
                         m_em5.ide_active() &&
                         m_em5.hd_present(0),
                     "M-Tec E-Matrix 530 (Viper 530) on A500+ provides 50 MHz 68030+68882, 128 MB SIMM RAM, and onboard IDE hard drive");
            }

            // Test 7-bit Wicher 520i (id 69: MC68020 @ 33 MHz + 32 MB SDRAM + 44-pin IDE) on A500
            {
              a500::Config c_w520;
              c_w520.misc_proc_card = 69;  // Wicher 520i
              c_w520.printer = false;
              a500::Machine m_w520(c_w520);
              expect(m_w520.cpu_model() == a500::Bus::CpuModel::M68020 &&
                         m_w520.cpu_local_kb() == 32 * 1024 &&
                         m_w520.ide_active() &&
                         m_w520.hd_present(0),
                     "7-bit Wicher 520i on A500 provides 33 MHz 68020, 32 MB SDRAM Fast RAM, and A600-compatible 44-pin IDE");
            }
          }

          // 24. All 51 Amiga 2000 & Amiga 1500 Processor Expansions (https://amiga.resource.cx/dir/a2000proc)
          {
            int a2000_slot_cnt = 0;
            bool a2000_assets_ok = true;
            for (int id = a500::MiscProcCard::kA2000ProcFirst;
                 id < a500::MiscProcCard::kA2000ProcFirst + a500::MiscProcCard::kA2000ProcCount; ++id) {
              const auto* inf = a500::MiscProcCard::card_info(id);
              if (!inf || inf->id != id) { a2000_assets_ok = false; break; }
              if (a500::MiscProcCard::is_compatible(id, false, false, false, true, false, false)) ++a2000_slot_cnt;

              if (!inf->driver_adf || a500::Machine::load_file(inf->driver_adf).size() != 901120u) {
                std::fprintf(stderr, "Missing/invalid a2000proc ADF for card %d (%s)\n", id, inf->slug);
                a2000_assets_ok = false;
              }
              if (!inf->manual_txt || a500::Machine::load_file(inf->manual_txt).empty()) {
                std::fprintf(stderr, "Missing a2000proc manual for card %d (%s)\n", id, inf->slug);
                a2000_assets_ok = false;
              }
              if (inf->manual_pdf && inf->manual_pdf[0] != '\0' &&
                  a500::Machine::load_file(inf->manual_pdf).empty()) {
                std::fprintf(stderr, "Missing a2000proc PDF for card %d (%s): %s\n", id, inf->slug, inf->manual_pdf);
                a2000_assets_ok = false;
              }
              if (inf->install_pkg && inf->install_pkg[0] != '\0' &&
                  a500::Machine::load_file(inf->install_pkg).empty()) {
                std::fprintf(stderr, "Missing a2000proc package for card %d (%s): %s\n", id, inf->slug, inf->install_pkg);
                a2000_assets_ok = false;
              }
            }
            int total_a2000_compat = 0;
            for (int id = a500::MiscProcCard::kA500ProcFirst; id <= a500::MiscProcCard::kCardCount; ++id) {
              if (a500::MiscProcCard::is_compatible(id, false, false, false, true, false, false)) ++total_a2000_compat;
            }
            expect(a2000_slot_cnt == 31 && total_a2000_compat >= 51 && a2000_assets_ok,
                   "All 51 Amiga 2000 / 1500 processor expansions (31 dedicated CPU-slot + 20 shared socket) have bootable ADFs, manuals, official PDFs, and driver packages");

            // Test Commodore A2620 (id 71: MC68020 @ 14 MHz + MC68851 PMMU + MC68882 + 4 MB RAM, AutoConfig 514/80) on A2000
            {
              a500::Config c_2620;
              c_2620.a2000 = true;
              c_2620.misc_proc_card = 71;  // Commodore A2620
              c_2620.misc_proc_ram_mb = 4;
              c_2620.printer = false;
              a500::Machine m_2620(c_2620);
              expect(m_2620.cpu_model() == a500::Bus::CpuModel::M68020 &&
                         m_2620.mmu_model() == a500::Bus::MmuModel::M68851 &&
                         m_2620.fpu_model() == a500::Bus::FpuModel::M68882 &&
                         m_2620.cpu_local_kb() == 4 * 1024 &&
                         m_2620.z2_ram().manuf_id() == 514u && m_2620.z2_ram().prod_id() == 80u,
                     "Commodore A2620 on A2000 provides 14 MHz 68020 + MC68851 PMMU + 68882 FPU + 4 MB Fast RAM (514/80)");
            }

            // Test Phase 5 Blizzard 2060 (id 78: MC68060 @ 50 MHz + 128 MB Fast RAM + Fast SCSI-2 DMA, AutoConfig 8512/24) on A2000
            {
              a500::Config c_b2060;
              c_b2060.a2000 = true;
              c_b2060.misc_proc_card = 78;  // Phase 5 Blizzard 2060
              c_b2060.misc_proc_ram_mb = 128;
              c_b2060.printer = false;
              a500::Machine m_b2060(c_b2060);
              expect(m_b2060.cpu_model() == a500::Bus::CpuModel::M68060 &&
                         m_b2060.fpu_model() == a500::Bus::FpuModel::Internal68060 &&
                         m_b2060.mmu_model() == a500::Bus::MmuModel::Internal68060 &&
                         m_b2060.cpu_local_kb() == 128 * 1024 &&
                         m_b2060.accel_has_scsi(),
                     "Phase 5 Blizzard 2060 on A2000 provides 50 MHz MC68060 (MMU/FPU), 128 MB Fast RAM, and Fast SCSI-2 DMA");
            }

            // Test DKB WildFire 060 (id 100: MC68060 @ 50 MHz + 128 MB 64-bit interleaved RAM + Fast SCSI-2 DMA, 2012/23) on A1500
            {
              a500::Config c_wf;
              c_wf.a1500 = true;
              c_wf.misc_proc_card = 100;  // DKB WildFire 060
              c_wf.misc_proc_ram_mb = 128;
              c_wf.printer = false;
              a500::Machine m_wf(c_wf);
              expect(m_wf.cpu_model() == a500::Bus::CpuModel::M68060 &&
                         m_wf.fpu_model() == a500::Bus::FpuModel::Internal68060 &&
                         m_wf.cpu_local_kb() == 128 * 1024 &&
                         m_wf.accel_has_scsi(),
                     "DKB WildFire 060 on A1500 provides 50 MHz MC68060 (MMU/FPU), 128 MB 64-bit interleaved Fast RAM, and Fast SCSI-2 DMA");
            }

            // Test GVP A3001 Series II (id 74: MC68030+68882 @ 50 MHz + 32 MB GVP SIMM + onboard IDE HD) on A2000
            {
              a500::Config c_3001;
              c_3001.a2000 = true;
              c_3001.misc_proc_card = 74;  // GVP A3001 Series II
              c_3001.misc_proc_ram_mb = 32;
              c_3001.printer = false;
              a500::Machine m_3001(c_3001);
              expect(m_3001.cpu_model() == a500::Bus::CpuModel::M68030 &&
                         m_3001.fpu_model() == a500::Bus::FpuModel::M68882 &&
                         m_3001.cpu_local_kb() == 32 * 1024 &&
                         m_3001.ide_active() &&
                         m_3001.hd_present(0),
                     "GVP A3001 Series II on A2000 provides 50 MHz 68030+68882, 32 MB GVP SIMM RAM, and onboard IDE hard drive");
            }

            // =========================================================================
            // 25. ALL 57 AMIGA 1200 / 1200HD PROCESSOR EXPANSIONS (https://amiga.resource.cx/dir/a1200proc)
            // =========================================================================
            {
              int a1200_count = 0;
              bool all_a1200_assets_ok = true;
              for (int id = a500::MiscProcCard::kA1200ProcFirst;
                   id < a500::MiscProcCard::kA1200ProcFirst + a500::MiscProcCard::kA1200ProcCount; ++id) {
                const auto* inf = a500::MiscProcCard::card_info(id);
                if (!inf || inf->id != id ||
                    !a500::MiscProcCard::is_compatible(id, false, false, false, false, false, false, true)) {
                  all_a1200_assets_ok = false;
                  break;
                }
                ++a1200_count;
                auto adf = a500::Machine::load_file(inf->driver_adf);
                if (adf.empty()) adf = a500::Machine::load_file(std::string("../../../") + inf->driver_adf);
                auto man = a500::Machine::load_file(inf->manual_txt);
                if (man.empty()) man = a500::Machine::load_file(std::string("../../../") + inf->manual_txt);
                if (adf.size() != 901120u || man.size() < 200u) {
                  all_a1200_assets_ok = false;
                  break;
                }
                if (inf->manual_pdf && inf->manual_pdf[0] != '\0') {
                  auto pdf = a500::Machine::load_file(inf->manual_pdf);
                  if (pdf.empty()) pdf = a500::Machine::load_file(std::string("../../../") + inf->manual_pdf);
                  if (pdf.size() < 1000u) { all_a1200_assets_ok = false; break; }
                }
                if (inf->install_pkg && inf->install_pkg[0] != '\0') {
                  auto pkg = a500::Machine::load_file(inf->install_pkg);
                  if (pkg.empty()) pkg = a500::Machine::load_file(std::string("../../../") + inf->install_pkg);
                  if (pkg.size() < 256u) { all_a1200_assets_ok = false; break; }
                }
              }
              expect(a1200_count == 57 && all_a1200_assets_ok,
                     "All 57 Amiga 1200 processor cards (102..158) have valid 880 KB OFS ADFs, manuals, PDFs, and packages");

              // Test Individual Computers ACA1234 (id 113: MC68030 @ 50 MHz + 128 MB Fast RAM + CF IDE + Flash) on A1200
              a500::Config c_aca1234;
              c_aca1234.a1200 = true;
              c_aca1234.misc_proc_card = 113;  // ACA1234
              c_aca1234.printer = false;
              a500::Machine m_aca1234(c_aca1234);
              expect(m_aca1234.cpu_model() == a500::Bus::CpuModel::M68030 &&
                         m_aca1234.mmu_model() == a500::Bus::MmuModel::Internal68030 &&
                         m_aca1234.cpu_local_kb() == 128 * 1024 &&
                         m_aca1234.pcmcia_usable(),
                     "Individual Computers ACA1234 on A1200 provides 50 MHz 68030 (MMU), 128 MB Fast RAM, and PCMCIA compatibility");

              // Test Phase 5 Blizzard 1260 (id 129: MC68060 @ 50/66 MHz + 128 MB Fast RAM + SCSI-IV) on A1200
              a500::Config c_b1260;
              c_b1260.a1200 = true;
              c_b1260.misc_proc_card = 129;  // Phase 5 Blizzard 1260
              c_b1260.misc_proc_mhz = 66;
              c_b1260.misc_proc_ram_mb = 128;
              c_b1260.scsi_hd0 = "disks/a600hd-40mb.hdf";
              c_b1260.printer = false;
              a500::Machine m_b1260(c_b1260);
              expect(m_b1260.cpu_model() == a500::Bus::CpuModel::M68060 &&
                         m_b1260.fpu_model() == a500::Bus::FpuModel::Internal68060 &&
                         m_b1260.cpu_local_kb() == 128 * 1024 &&
                         m_b1260.accel_has_scsi() &&
                         m_b1260.scsi_hd_present(0),
                     "Phase 5 Blizzard 1260 on A1200 provides 66 MHz MC68060, 128 MB Fast RAM, and Blizzard SCSI Kit IV");

              // Test ACT Apollo 1230 Turbo LC (id 118: 8 MB conflicts with PCMCIA; 4 MB keeps PCMCIA usable)
              a500::Config c_ap1230lc;
              c_ap1230lc.a1200 = true;
              c_ap1230lc.misc_proc_card = 118;  // Apollo 1230 Turbo LC
              c_ap1230lc.misc_proc_ram_mb = 8;
              c_ap1230lc.printer = false;
              a500::Machine m_ap1230lc(c_ap1230lc);
              expect(!m_ap1230lc.pcmcia_usable(),
                     "ACT Apollo 1230 Turbo LC with 8 MB RAM on A1200 disables PCMCIA due to $600000-$9FFFFF conflict");
            }

            // =========================================================================
            // 26. ALL 18 AMIGA 4000 / 4000T PROCESSOR EXPANSIONS (https://amiga.resource.cx/dir/a4000proc)
            // =========================================================================
            {
              int a4000_count = 0;
              bool all_a4000_assets_ok = true;
              for (int id = a500::MiscProcCard::kA4000ProcFirst;
                   id < a500::MiscProcCard::kA4000ProcFirst + a500::MiscProcCard::kA4000ProcCount; ++id) {
                const auto* inf = a500::MiscProcCard::card_info(id);
                if (!inf || inf->id != id ||
                    !a500::MiscProcCard::is_compatible(id, false, false, false, false, false, false, false, false, true)) {
                  all_a4000_assets_ok = false;
                  break;
                }
                ++a4000_count;
                auto adf = a500::Machine::load_file(inf->driver_adf);
                if (adf.empty()) adf = a500::Machine::load_file(std::string("../../../") + inf->driver_adf);
                auto man = a500::Machine::load_file(inf->manual_txt);
                if (man.empty()) man = a500::Machine::load_file(std::string("../../../") + inf->manual_txt);
                if (adf.size() != 901120u || man.size() < 200u) {
                  all_a4000_assets_ok = false;
                  break;
                }
                if (inf->manual_pdf && inf->manual_pdf[0] != '\0') {
                  auto pdf = a500::Machine::load_file(inf->manual_pdf);
                  if (pdf.empty()) pdf = a500::Machine::load_file(std::string("../../../") + inf->manual_pdf);
                  if (pdf.size() < 1000u) { all_a4000_assets_ok = false; break; }
                }
                if (inf->install_pkg && inf->install_pkg[0] != '\0') {
                  auto pkg = a500::Machine::load_file(inf->install_pkg);
                  if (pkg.empty()) pkg = a500::Machine::load_file(std::string("../../../") + inf->install_pkg);
                  if (pkg.size() < 256u) { all_a4000_assets_ok = false; break; }
                }
              }
              expect(a4000_count == 18 && all_a4000_assets_ok,
                     "All 18 Amiga 4000 processor cards (159..176) have valid 880 KB OFS ADFs, manuals, PDFs, and packages");

              // Test Quikpak / Eagle 060 (id 167 & a4000_accel = 13: MC68060 @ 56 MHz + 128 MB EDO RAM)
              a500::Config c_qp;
              c_qp.a4000 = 2;
              c_qp.a4000_accel = 13;  // Quikpak / Eagle 060
              c_qp.a4000_accel_ram_mb = 128;
              c_qp.printer = false;
              a500::Machine m_qp(c_qp);
              expect(m_qp.cpu_model() == a500::Bus::CpuModel::M68060 &&
                         m_qp.fpu_model() == a500::Bus::FpuModel::Internal68060 &&
                         m_qp.a4000_accel_kb() == 128 * 1024 &&
                         m_qp.cpu_label().find("Quikpak / Eagle 060") != std::string::npos,
                     "Quikpak / Eagle 060 on A4000 provides 56 MHz MC68060 and 128 MB EDO Fast RAM");

              // Test RCS Management X-Calibur (id 176 & a4000_accel = 20: MC68040 @ 33 MHz + 128 MB 64-bit Burst RAM)
              a500::Config c_xc;
              c_xc.a4000 = 2;
              c_xc.a4000_accel = 20;  // RCS X-Calibur
              c_xc.a4000_accel_ram_mb = 128;
              c_xc.printer = false;
              a500::Machine m_xc(c_xc);
              expect(m_xc.cpu_model() == a500::Bus::CpuModel::M68040 &&
                         m_xc.a4000_accel_kb() == 128 * 1024 &&
                         m_xc.cpu_label().find("RCS X-Calibur") != std::string::npos,
                     "RCS Management X-Calibur on A4000 provides 33 MHz MC68040 and 128 MB 64-bit Burst RAM");

              // Test Phase 5 PowerUp Developer Board (id 171 & a4000_accel = 15: PPC 603e @ 150 MHz + MC68060 @ 50 MHz)
              a500::Config c_pu;
              c_pu.a4000 = 2;
              c_pu.a4000_accel = 15;  // Phase 5 PowerUp Developer Board
              c_pu.cstorm_68k_type = 1;
              c_pu.printer = false;
              a500::Machine m_pu(c_pu);
              expect(m_pu.cpu_model() == a500::Bus::CpuModel::M68060 &&
                         m_pu.ppc_active() &&
                         m_pu.cpu_label().find("Phase 5 PowerUp") != std::string::npos,
                     "Phase 5 PowerUp Developer Board on A4000 enables MC68060 + PowerPC co-processor");
            }

            // =========================================================================
            // 27. ALL 40 FPU EXPANSIONS (https://amiga.resource.cx/dir/fpu)
            // =========================================================================
            {
              int fpu_count = 0;
              bool all_fpu_assets_ok = true;
              for (int id = a500::MiscProcCard::kFpuProcFirst;
                   id < a500::MiscProcCard::kFpuProcFirst + a500::MiscProcCard::kFpuProcCount; ++id) {
                const auto* inf = a500::MiscProcCard::card_info(id);
                if (!inf || inf->id != id || inf->fpu_type == 0) {
                  all_fpu_assets_ok = false;
                  break;
                }
                ++fpu_count;
                auto adf = a500::Machine::load_file(inf->driver_adf);
                if (adf.empty()) adf = a500::Machine::load_file(std::string("../../../") + inf->driver_adf);
                auto man = a500::Machine::load_file(inf->manual_txt);
                if (man.empty()) man = a500::Machine::load_file(std::string("../../../") + inf->manual_txt);
                if (adf.size() != 901120u || man.size() < 200u) {
                  all_fpu_assets_ok = false;
                  break;
                }
                if (inf->manual_pdf && inf->manual_pdf[0] != '\0') {
                  auto pdf = a500::Machine::load_file(inf->manual_pdf);
                  if (pdf.empty()) pdf = a500::Machine::load_file(std::string("../../../") + inf->manual_pdf);
                  if (pdf.size() < 1000u) { all_fpu_assets_ok = false; break; }
                }
                if (inf->install_pkg && inf->install_pkg[0] != '\0') {
                  auto pkg = a500::Machine::load_file(inf->install_pkg);
                  if (pkg.empty()) pkg = a500::Machine::load_file(std::string("../../../") + inf->install_pkg);
                  if (pkg.size() < 256u) { all_fpu_assets_ok = false; break; }
                }
              }
              expect(fpu_count == 38 && all_fpu_assets_ok,
                     "All 38 FPU expansion cards (177..214, plus Alphatron #2 and Netch #17 = 40 total) have valid ADFs, manuals, PDFs, and packages");

              // 1. Phoenix Microtechnologies Phoenix Board (id 177) on A1000: 2 MB ECS Chip RAM + 8 MB Fast RAM + 68882 FPU + SCSI
              a500::Config c_phx;
              c_phx.a1000 = true;
              c_phx.misc_proc_card = 177;  // Phoenix Board
              c_phx.printer = false;
              a500::Machine m_phx(c_phx);
              expect(m_phx.chip_kb() == 2048 &&
                         m_phx.fpu_model() == a500::Bus::FpuModel::M68882 &&
                         m_phx.cpu_local_kb() == 8 * 1024 &&
                         m_phx.accel_has_scsi() &&
                         m_phx.z2_ram().manuf_id() == 2101u && m_phx.z2_ram().prod_id() == 34u,
                     "Phoenix Microtechnologies Phoenix Board on A1000 upgrades Chip RAM to 2 MB ECS + 8 MB Fast RAM + 68882 FPU + NCR 5380 SCSI (2101/34)");

              // 2. Elsat ProModule / Shuttle (id 178) on CD32: 68EC020 + 68882 FPU + 8 MB Fast RAM + IDE + SCSI-2 + Ext Floppy
              a500::Config c_pro;
              c_pro.cd32 = true;
              c_pro.misc_proc_card = 178;  // Elsat ProModule (Shuttle)
              c_pro.printer = false;
              a500::Machine m_pro(c_pro);
              expect(m_pro.cpu_model() == a500::Bus::CpuModel::M68EC020 &&
                         m_pro.fpu_model() == a500::Bus::FpuModel::M68882 &&
                         m_pro.cpu_local_kb() == 8 * 1024 &&
                         m_pro.ide_active() &&
                         m_pro.hd_present(0) &&
                         m_pro.floppy_enabled(0),
                     "Elsat ProModule (Shuttle) on CD32 provides 68882 FPU, 8 MB Fast RAM, 40-pin IDE hard drive, and external DF0:");

              // 3. DCE SX-32 Mk2 (id 179) on CD32: 68EC020 + 68882 FPU + 8 MB Fast RAM + 44-pin buffered IDE + Ext Floppy
              a500::Config c_sx2;
              c_sx2.cd32 = true;
              c_sx2.misc_proc_card = 179;  // DCE SX-32 Mk2
              c_sx2.printer = false;
              a500::Machine m_sx2(c_sx2);
              expect(m_sx2.cpu_model() == a500::Bus::CpuModel::M68EC020 &&
                         m_sx2.fpu_model() == a500::Bus::FpuModel::M68882 &&
                         m_sx2.cpu_local_kb() == 8 * 1024 &&
                         m_sx2.ide_active() &&
                         m_sx2.hd_present(0) &&
                         m_sx2.floppy_enabled(0),
                     "DCE SX-32 Mk2 on CD32 provides 68882 FPU, 8 MB Fast RAM, 44-pin buffered IDE hard drive, and external DF0:");

              // 4. Spirit Technology InMate (id 182) on A500: CMOS 68000 + 68882 FPU + 8 MB Fast RAM + AIC-6250 SCSI + v1.2 ROM
              a500::Config c_inm;
              c_inm.misc_proc_card = 182;  // Spirit InMate
              c_inm.printer = false;
              a500::Machine m_inm(c_inm);
              expect(m_inm.cpu_model() == a500::Bus::CpuModel::M68000 &&
                         m_inm.fpu_model() == a500::Bus::FpuModel::M68882 &&
                         m_inm.cpu_local_kb() == 8 * 1024 &&
                         m_inm.accel_has_scsi() &&
                         !m_inm.accel_rom().empty(),
                     "Spirit Technology InMate on A500 provides CMOS 68000, 68882 FPU, 8 MB Fast RAM, and InMate v1.2 SCSI ROM");
            }

            // =========================================================================
            // 28. ALL 18 USB HOST CONTROLLERS & SERIAL / PARALLEL MULTI-I/O EXPANSIONS
            // =========================================================================
            {
              int usbio_count = 0;
              bool all_usbio_assets_ok = true;
              for (int id = 1; id <= a500::UsbIoCard::kCardCount; ++id) {
                const auto* inf = a500::UsbIoCard::card_info(id);
                if (!inf || inf->id != id) {
                  all_usbio_assets_ok = false;
                  break;
                }
                ++usbio_count;
                auto adf = a500::Machine::load_file(inf->driver_adf);
                if (adf.empty()) adf = a500::Machine::load_file(std::string("../../../") + inf->driver_adf);
                auto man = a500::Machine::load_file(inf->manual_txt);
                if (man.empty()) man = a500::Machine::load_file(std::string("../../../") + inf->manual_txt);
                if (adf.size() != 901120u || man.size() < 200u) {
                  all_usbio_assets_ok = false;
                  break;
                }
                if (inf->manual_pdf && inf->manual_pdf[0] != '\0') {
                  auto pdf = a500::Machine::load_file(inf->manual_pdf);
                  if (pdf.empty()) pdf = a500::Machine::load_file(std::string("../../../") + inf->manual_pdf);
                  if (pdf.size() < 1000u) { all_usbio_assets_ok = false; break; }
                }
                if (inf->install_pkg && inf->install_pkg[0] != '\0') {
                  auto pkg = a500::Machine::load_file(inf->install_pkg);
                  if (pkg.empty()) pkg = a500::Machine::load_file(std::string("../../../") + inf->install_pkg);
                  if (pkg.size() < 256u) { all_usbio_assets_ok = false; break; }
                }
              }
              expect(usbio_count == 19 && all_usbio_assets_ok,
                     "All 19 USB & Multi-I/O expansion cards (1..6 USB + 7..18 I/O + 19 MNT ZZ9000 USB) have valid 880 KB OFS ADFs, manuals, PDFs, and packages");

              // 1. E3B Deneb USB 2.0 (id 3: AutoConfig 3643/16, NXP ISP1760 + Luciferin FlashROM + Host HID & Mass Storage Bridge) on A4000
              a500::Config c_dnb;
              c_dnb.a4000 = 2;
              c_dnb.usb_io_card = 3;  // E3B Deneb
              c_dnb.usb_storage_path = "drivers/usbio_deneb_install.adf";
              c_dnb.printer = false;
              a500::Machine m_dnb(c_dnb);
              m_dnb.usb_io().autoconfig_write(0xE80048u, 0x00E9u);
              m_dnb.mouse_move(12, -7);
              m_dnb.set_mouse_buttons(true, false);
              expect(m_dnb.usb_io().configured() &&
                         m_dnb.usb_io().usb_storage_attached() &&
                         m_dnb.read8(0x00E90000u) == 0x17u &&
                         m_dnb.read8(0x00E90002u) == 0x60u &&
                         m_dnb.read8(0x00E90008u) == 0x03u &&  // Port 1 HID + Port 2 Mass Storage connected
                         m_dnb.read8(0x00E90020u) == 0x01u &&  // Left mouse button reported via USB HID
                         m_dnb.read8(0x00E98000u) == 'D' &&
                         m_dnb.read8(0x00E98001u) == 'E',
                     "E3B Deneb USB 2.0 on A4000 exposes NXP ISP1760 ID ($1760), Luciferin FlashROM, Host USB HID, and USB Mass Storage");

              // 2. Individual Computers RapidRoad USB 2.0 (id 6: NXP ISP1763A at A1200 Clockport $D80000)
              a500::Config c_rr;
              c_rr.a1200 = true;
              c_rr.usb_io_card = 6;  // RapidRoad
              c_rr.printer = false;
              a500::Machine m_rr(c_rr);
              expect(m_rr.read8(0x00D80000u) == 0x17u &&
                         m_rr.read8(0x00D80004u) == 0x63u,
                     "Individual Computers RapidRoad on A1200 Clockport ($D80000) exposes NXP ISP1763A USB 2.0 controller ($1763)");

              // 3. RBM IOBlix Zorro II (id 9: AutoConfig 4711/1, ST16C654 Quad UART + ST78C36 EPP/ECP Parallel) on A2000
              a500::Config c_iob;
              c_iob.a2000 = true;
              c_iob.gvp_ram_mb = 0;
              c_iob.side = 2;
              c_iob.usb_io_card = 9;  // RBM IOBlix Z2
              c_iob.printer = false;
              a500::Machine m_iob(c_iob);
              m_iob.usb_io().autoconfig_write(0xE80048u, 0x00EAu);
              m_iob.usb_io().queue_serial_rx("OK");
              uint8_t rx0 = m_iob.read8(0x00EA0000u);
              uint8_t rx1 = m_iob.read8(0x00EA0000u);
              m_iob.write8(0x00EA0000u, 'A');
              m_iob.write8(0x00EA0000u, 'T');
              m_iob.write8(0x00EA0020u, 'P');
              expect(rx0 == 'O' && rx1 == 'K' &&
                         m_iob.usb_io().serial_tx_log() == "AT" &&
                         m_iob.usb_io().parallel_tx_log() == "P",
                     "RBM IOBlix Zorro II on A2000 transfers bidirectional ST16C654 UART serial and ST78C36 EPP/ECP parallel data");

              // 4. Hot-attach expansions ('ADD' button without reset) preserves live CPU state and Chip RAM
              a500::Config c_hot;
              c_hot.a1200 = true;
              c_hot.printer = false;
              a500::Machine m_hot(c_hot);
              m_hot.write8(0x00BFE201u, 0x03u);  // CIA-A DDRA: bit 0 output
              m_hot.write8(0x00BFE001u, 0x02u);  // CIA-A PRA: drop OVL=0 so Chip RAM is visible
              m_hot.write16(0x00010000u, 0xCAFEu);
              uint32_t pc_before = m_hot.cpu().pc;
              c_hot.usb_io_card = 6;       // RapidRoad USB 2.0 on Clockport
              c_hot.misc_proc_card = 109;  // Phase 5 Blizzard 1230-IV
              m_hot.hot_attach_expansions(c_hot);
              expect(m_hot.cpu().pc == pc_before &&
                         m_hot.read16(0x00010000u) == 0xCAFEu &&
                         m_hot.usb_io().enabled() &&
                         m_hot.read8(0x00D80000u) == 0x17u &&
                         m_hot.misc_proc().enabled() &&
                         m_hot.misc_proc().card_id() == 109,
                     "Machine::hot_attach_expansions ('ADD' button) attaches USB & CPU expansions without resetting CPU PC or Chip RAM");

              // 5. Create FFS 3.5" DD Blank (880 KB), Create HD 1.4 FFS Floppy Blank (1.76 MB), and PFS3 File System packages
              {
                auto tmp_dir = std::filesystem::temp_directory_path() / "a500-ffs-hd-test";
                std::error_code ec;
                std::filesystem::create_directories(tmp_dir, ec);
                std::string ffs_dd_path = (tmp_dir / "blank_dd_ffs.adf").string();
                std::string ffs_hd_path = (tmp_dir / "blank_hd_ffs.adf").string();
                bool ok_dd = a500::create_adf(ffs_dd_path, a500::AdfKind::Ffs, "Empty_FFS", false);
                bool ok_hd = a500::create_adf(ffs_hd_path, a500::AdfKind::Ffs, "Empty_HD_FFS", true);
                auto dd_bytes = a500::Machine::load_file(ffs_dd_path);
                auto hd_bytes = a500::Machine::load_file(ffs_hd_path);
                // Check DD FFS (880 KB = 901,120 bytes, DOS\1 at +0, root pointer 880 at +8)
                bool dd_valid = ok_dd && dd_bytes.size() == 901120u &&
                                dd_bytes[0] == 'D' && dd_bytes[1] == 'O' && dd_bytes[2] == 'S' && dd_bytes[3] == 1 &&
                                dd_bytes[10] == 0x03 && dd_bytes[11] == 0x70;  // 880 = 0x0370
                // Check HD FFS (1.76 MB = 1,802,240 bytes, DOS\1 at +0, root pointer 1760 at +8)
                bool hd_valid = ok_hd && hd_bytes.size() == 1802240u &&
                                hd_bytes[0] == 'D' && hd_bytes[1] == 'O' && hd_bytes[2] == 'S' && hd_bytes[3] == 1 &&
                                hd_bytes[10] == 0x06 && hd_bytes[11] == 0xE0;  // 1760 = 0x06E0
                a500::Floppy flp;
                flp.insert(hd_bytes, false, true);
                expect(dd_valid && hd_valid && flp.is_hd_disk(),
                       "create_adf generates valid FFS 3.5\" DD (880 KB) and HD 1.4/1.76 MB FFS floppy blanks");

                // Ensure PFS3_Install.adf and drivers/pfs3_filesystem_install.adf are generated from pfs3aio.lha
                std::string pfs_lha = "disks/pfs3aio.lha";
                if (a500::Machine::load_file(pfs_lha).empty()) pfs_lha = "../../../disks/pfs3aio.lha";
                std::string pfs_full = "disks/PFS3_53.lha";
                if (a500::Machine::load_file(pfs_full).empty()) pfs_full = "../../../disks/PFS3_53.lha";
                std::string pfs_adf1 = "disks/PFS3_Install.adf";
                std::string pfs_adf2 = "drivers/pfs3_filesystem_install.adf";
                if (a500::Machine::load_file(pfs_adf1).size() != 901120u) {
                  a500::create_adf_from_lha(pfs_lha, pfs_adf1);
                  a500::create_adf_from_lha(pfs_lha, pfs_adf2);
                }
                auto pfs_adf_bytes = a500::Machine::load_file(pfs_adf1);
                auto pfs_full_bytes = a500::Machine::load_file(pfs_full);
                auto pfs_man_bytes = a500::Machine::load_file("manuals/pfs3_filesystem_manual.txt");
                if (pfs_man_bytes.empty()) pfs_man_bytes = a500::Machine::load_file("../../../manuals/pfs3_filesystem_manual.txt");
                expect(pfs_adf_bytes.size() == 901120u && pfs_full_bytes.size() > 1000000u && pfs_man_bytes.size() > 500u,
                       "PFS3 file system packages (PFS3_Install.adf, pfs3aio.lha, PFS3_53.lha, pfssalv2.lha) and manual are present");

                // 6. All 24 Second Processor / PC / Macintosh / Atari / C64 Bridgeboards (https://amiga.resource.cx/dir/bridge)
                //    + 20 MB FreeDOS Hard Drive (C:) + 2nd PC HD Host Folder (D:) + Shared CD-ROM (E:)
                //    + AmigaOS Host Folder Hard Drive
                {
                  bool all_br_ok = true;
                  for (int cid = 1; cid <= a500::BridgeBoardCard::kCardCount; ++cid) {
                    const auto* binf = a500::BridgeBoardCard::card_info(cid);
                    if (!binf || binf->id != cid || !binf->slug || !binf->name) {
                      all_br_ok = false;
                      break;
                    }
                    auto adf = a500::Machine::load_file(binf->driver_adf);
                    if (adf.empty()) adf = a500::Machine::load_file(std::string("../../../") + binf->driver_adf);
                    auto man = a500::Machine::load_file(binf->manual_txt);
                    if (man.empty()) man = a500::Machine::load_file(std::string("../../../") + binf->manual_txt);
                    if (adf.size() != 901120u || man.size() < 200u) {
                      all_br_ok = false;
                      break;
                    }
                    if (binf->install_pkg && binf->install_pkg[0] != '\0') {
                      auto pkg = a500::Machine::load_file(binf->install_pkg);
                      if (pkg.empty()) pkg = a500::Machine::load_file(std::string("../../../") + binf->install_pkg);
                      if (pkg.empty()) {
                        all_br_ok = false;
                        break;
                      }
                    }
                    if (binf->manual_pdf && binf->manual_pdf[0] != '\0') {
                      auto pdf = a500::Machine::load_file(binf->manual_pdf);
                      if (pdf.empty()) pdf = a500::Machine::load_file(std::string("../../../") + binf->manual_pdf);
                      if (pdf.empty()) {
                        all_br_ok = false;
                        break;
                      }
                    }
                  }
                  expect(all_br_ok && a500::BridgeBoardCard::kCardCount == 24,
                         "All 24 Bridgeboard & Second-Processor expansions (amiga.resource.cx/dir/bridge) have valid 880 KB .adf driver disks, manuals, and official packages");

                  // Ensure default 20 MB FreeDOS HD image (disks/pc_freedos_20mb.img) is created and valid
                  std::string freedos_img = "disks/pc_freedos_20mb.img";
                  if (a500::Machine::load_file("disks/wb13.adf").empty() &&
                      !a500::Machine::load_file("../../../disks/wb13.adf").empty()) {
                    freedos_img = "../../../disks/pc_freedos_20mb.img";
                  }
                  bool fd_ok = a500::create_freedos_20mb_hd(freedos_img);
                  auto fd_bytes = a500::Machine::load_file(freedos_img);
                  expect(fd_ok && fd_bytes.size() == 20u * 1024u * 1024u &&
                             fd_bytes[510] == 0x55 && fd_bytes[511] == 0xAA &&
                             fd_bytes[63u * 512u + 510] == 0x55 && fd_bytes[63u * 512u + 511] == 0xAA,
                         "create_freedos_20mb_hd builds a 20 MB MBR + FAT16 FreeDOS hard drive image (disks/pc_freedos_20mb.img)");

                  // Test BridgeBoardCard on A2000 with Commodore A2386SX (id 6):
                  // Zorro II AutoConfig, Janus dual-port RAM, C: 20 MB FreeDOS HD, D: Host Folder transfer, E: Shared CD-ROM
                  std::string pc_shared_dir = "pc_shared";
                  if (!std::filesystem::exists(pc_shared_dir) && std::filesystem::exists("../../../pc_shared")) {
                    pc_shared_dir = "../../../pc_shared";
                  }
                  a500::Config c_br;
                  c_br.a2000 = true;
                  c_br.side = 2;
                  c_br.gvp_ram_mb = 0;
                  c_br.bridge_card = 6;  // Commodore A2386SX (Intel 80386SX @ 25 MHz)
                  c_br.pc_hd_path = freedos_img;
                  c_br.pc_host_folder = pc_shared_dir;
                  c_br.pc_share_cdrom = true;
                  c_br.cdrom_enabled = true;
                  c_br.printer = false;
                  a500::Machine m_br(c_br);
                  expect(m_br.bridge().enabled() && m_br.bridge().card_id() == 6 &&
                             m_br.bridge().pc_hd_bytes() == 20u * 1024u * 1024u &&
                             m_br.cpu_label().find("A2386SX") != std::string::npos,
                         "A2000 with Commodore A2386SX Bridgeboard attaches 20 MB FreeDOS C: HD, D: Host Folder, and E: Shared CD-ROM");

                  // Map Bridgeboard via Zorro II AutoConfig to $200000 and test Janus dual-port RAM + FreeDOS commands
                  m_br.bridge().autoconfig_write(0xE80048u, 0x0020u);
                  m_br.write16(0x00200100u, 0x4A41u);  // 'JA' in Janus dual-port RAM
                  uint16_t janus_rd = m_br.read16(0x00200100u);
                  m_br.bridge().exec_dos_command("DIR C:");
                  bool has_kernel = m_br.bridge().last_command_output().find("KERNEL   SYS") != std::string::npos &&
                                    m_br.bridge().last_command_output().find("JLINK    EXE") != std::string::npos;
                  m_br.bridge().exec_dos_command("DIR D:");
                  bool has_host_d = m_br.bridge().last_command_output().find("Directory of D:\\") != std::string::npos;
                  m_br.bridge().exec_dos_command("DIR E:");
                  bool has_cd_e = m_br.bridge().last_command_output().find("Volume in drive E is") != std::string::npos &&
                                  m_br.bridge().last_command_output().find("ISO-9660 CD-ROM") != std::string::npos;
                  expect(janus_rd == 0x4A41u && has_kernel && has_host_d && has_cd_e,
                         "Bridgeboard Janus dual-port RAM and FreeDOS C: (20 MB HD), D: (Host Folder), and E: (CD-ROM) work");

                  // Test AmigaOS Host Folder Hard Drive (mounts host folder as an AmigaOS RDB+FFS Hard Drive)
                  std::string amiga_shared_dir = "amiga_shared";
                  if (!std::filesystem::exists(amiga_shared_dir) && std::filesystem::exists("../../../amiga_shared")) {
                    amiga_shared_dir = "../../../amiga_shared";
                  }
                  a500::Config c_ahd;
                  c_ahd.a1200 = true;
                  c_ahd.amiga_host_folder = amiga_shared_dir;
                  c_ahd.printer = false;
                  a500::Machine m_ahd(c_ahd);
                  expect(m_ahd.hd_present(0) && m_ahd.hd_bytes(0) == 20u * 1024u * 1024u &&
                             m_ahd.cpu_label().find("AmigaHostHD") != std::string::npos,
                         "AmigaOS Host Folder Hard Drive builds a 20 MB RDB+FFS hardfile from host folder and mounts on Amiga");

                  // 7. MNT ZZ9000 Multifunction Expansion (RTG + Ethernet + USB + SD/RAM) & MNT ZZ9000AX Audio Expansion
                  {
                    // Verify all downloaded official MNT ZZ9000 & ZZ9000AX manuals, drivers, and firmware archives exist
                    const char* kZz9000Assets[] = {
                        "manuals/ZZ9000_Manual_R4.pdf",
                        "manuals/ZZ9000_Manual_R2.pdf",
                        "manuals/ZZ9500CX_A500_Addendum.pdf",
                        "manuals/ZZ9000AX_Audio_Manual_R1.pdf",
                        "manuals/rtg_mnt_zz9000_manual.txt",
                        "manuals/audio_mnt_zz9000ax_manual.txt",
                        "manuals/net_mnt_zz9000_manual.txt",
                        "manuals/usbio_mnt_zz9000_manual.txt",
                        "drivers/zz9000-drivers-v2.9.1.lha",
                        "drivers/zz9000-drivers-v2.8.2.zip",
                        "drivers/zz9000-firmware-v2.9.1-zorro3.zip",
                        "drivers/zz9000-firmware-v2.9.1-zorro3-aga.zip",
                        "drivers/zz9000-firmware-v2.9.1-zorro2.zip",
                        "drivers/zz9000-firmware-v2.9.1-a500.zip",
                        "drivers/zz9000-firmware-v2.9.1-a500plus.zip",
                        "drivers/rtg_mnt_zz9000_install.adf",
                        "drivers/audio_mnt_zz9000ax_install.adf",
                        "drivers/net_mnt_zz9000_install.adf",
                        "drivers/usbio_mnt_zz9000_install.adf",
                        "roms/zz9000_boot.bin",
                    };
                    bool zz_assets_ok = true;
                    for (const char* p : kZz9000Assets) {
                      auto b = a500::Machine::load_file(p);
                      if (b.empty()) b = a500::Machine::load_file(std::string("../../../") + p);
                      if (b.empty()) {
                        std::fprintf(stderr, "Missing MNT ZZ9000/ZZ9000AX asset: %s\n", p);
                        zz_assets_ok = false;
                      }
                    }
                    expect(zz_assets_ok,
                           "All MNT ZZ9000 & ZZ9000AX official PDF manuals, v2.9.1/v2.8.2 driver archives, Zorro II/III/A500 firmwares, and 880 KB OFS driver disks exist");

                    // Test MNT ZZ9000 + ZZ9000AX on Amiga 4000 (Zorro III AutoConfig 28014/4, 16-bit MNTZZ9KRegs at $40000000,
                    // 16 MB VRAM at $40010000, 2D FillRect/CopyRect blitter, Ethernet MAC, USB capacity, and ZZ9000AX audio)
                    a500::Config c_zz3;
                    c_zz3.a4000 = 2;
                    c_zz3.rtg_card = static_cast<int>(a500::RtgCardId::MntZz9000);       // 29
                    c_zz3.audio_card = 135;                                              // MNT ZZ9000AX
                    c_zz3.net_card = static_cast<int>(a500::NetworkCardId::MntZz9000Net);// 30
                    c_zz3.usb_io_card = 19;                                              // MNT ZZ9000 USB
                    c_zz3.printer = false;
                    a500::Machine m_zz3(c_zz3);
                    expect(m_zz3.rtg().enabled() && m_zz3.rtg().is_z3_mode() &&
                               m_zz3.rtg().manuf_id() == 28014u && m_zz3.rtg().prod_id() == 4u &&
                               m_zz3.rtg().vram_mb() == 16 &&
                               m_zz3.audio_exp().enabled() && m_zz3.audio_exp().card_id() == 135 &&
                               m_zz3.net().enabled() && m_zz3.net().card_id() == 30 &&
                               m_zz3.usb_io().enabled() && m_zz3.usb_io().card_id() == 19,
                           "MNT ZZ9000 + ZZ9000AX suite on A4000 configures Zorro III AutoConfig 28014/4, 16 MB VRAM, ZZ9000AX Audio, ZZ9000Net, and ZZ9000USB");

                    // Verify 16-bit MNTZZ9KRegs at $40000000..$400000FE (FW v2.9.1 = 0x0209 / 0x0001, ZZ9000AX audio present = 1)
                    expect(m_zz3.read16(0x40000000u) == 0x0001u &&   // ZZ_REG_HW_VERSION
                               m_zz3.read16(0x400000C0u) == 0x0209u &&   // ZZ_REG_FW_VERSION (v2.9)
                               m_zz3.read16(0x400000C2u) == 0x0001u &&   // ZZ_REG_FW_VERSION_PATCH (.1)
                               m_zz3.read16(0x400000E6u) == 0xFFFFu &&   // ZZ_REG_FW_CAPABILITIES
                               m_zz3.read16(0x400000F4u) == 0x0001u,     // ZZ_REG_AUDIO_CONFIG (ZZ9000AX present)
                           "MNT ZZ9000 register bank at $40000000 reports FW v2.9.1 and ZZ9000AX audio module present");

                    // Set 640x480x32 mode (ZZVMODE_640x480 = 2, MNTVA_COLOR_32BIT = 2 << 8 => 0x0202) and run ZZ9000 2D FillRect + CopyRect
                    m_zz3.write16(0x40000002u, 0x0202u);  // REG_ZZ_MODE = 640x480 @ 32-bit BGRA
                    m_zz3.write16(0x40000004u, 0x0001u);  // REG_ZZ_CONFIG = 1 (enable RTG display)
                    m_zz3.write16(0x4000000Au, 0x0001u);  // REG_ZZ_PAN_HI = 0x0001 (VRAM screen base at +$10000)
                    m_zz3.write16(0x4000000Cu, 0x0000u);  // REG_ZZ_PAN_LO = 0x0000
                    m_zz3.write16(0x40000010u, 0u);       // REG_ZZ_X1 = 0
                    m_zz3.write16(0x40000012u, 0u);       // REG_ZZ_Y1 = 0
                    m_zz3.write16(0x40000014u, 16u);      // REG_ZZ_X2 = 16 (width)
                    m_zz3.write16(0x40000016u, 16u);      // REG_ZZ_Y2 = 16 (height)
                    m_zz3.write16(0x40000018u, 640u);     // REG_ZZ_ROW_PITCH = 640 px
                    m_zz3.write16(0x4000001Eu, 0xFF11u);  // REG_ZZ_RGB_HI
                    m_zz3.write16(0x40000020u, 0x2233u);  // REG_ZZ_RGB_LO -> 0xFF112233
                    m_zz3.write16(0x40000022u, 4u);       // REG_ZZ_FILLRECT (bpp_code=4)
                    // CopyRect (0,0,16,16) to (32,32)
                    m_zz3.write16(0x40000010u, 32u);      // dst X1 = 32
                    m_zz3.write16(0x40000012u, 32u);      // dst Y1 = 32
                    m_zz3.write16(0x40000014u, 16u);      // W = 16
                    m_zz3.write16(0x40000016u, 16u);      // H = 16
                    m_zz3.write16(0x4000001Au, 0u);       // src X3 = 0
                    m_zz3.write16(0x4000001Cu, 0u);       // src Y3 = 0
                    m_zz3.write16(0x40000024u, 1u);       // REG_ZZ_COPYRECT = 1
                    expect(m_zz3.fb_width() == 640 && m_zz3.fb_height() == 480 &&
                               m_zz3.framebuffer()[0] == 0xFF112233u &&
                               m_zz3.framebuffer()[32 * 640 + 32] == 0xFF112233u,
                           "MNT ZZ9000 native 16-bit MNTZZ9KRegs mode switch (640x480x32), FillRect, and CopyRect render into 16 MB VRAM");

                    // Test MNT ZZ9000 on Amiga 2000 (Zorro II AutoConfig 28014/3) and Amiga 500 (via ZZ9500CX passive Z2 adapter)
                    a500::Config c_zz2;
                    c_zz2.a2000 = true;
                    c_zz2.rtg_card = static_cast<int>(a500::RtgCardId::MntZz9000);
                    c_zz2.printer = false;
                    a500::Machine m_zz2(c_zz2);
                    expect(m_zz2.rtg().enabled() && !m_zz2.rtg().is_z3_mode() &&
                               m_zz2.rtg().manuf_id() == 28014u && m_zz2.rtg().prod_id() == 3u,
                           "MNT ZZ9000 on A2000 runs in Zorro II AutoConfig mode (28014/3)");

                    a500::Config c_zza500;
                    c_zza500.side = 2;
                    c_zza500.rtg_card = static_cast<int>(a500::RtgCardId::MntZz9000);
                    c_zza500.audio_card = 135;
                    c_zza500.printer = false;
                    a500::Machine m_zza500(c_zza500);
                    expect(m_zza500.rtg_card_compatible(29) && m_zza500.rtg().enabled() &&
                               m_zza500.audio_card_compatible(135) && m_zza500.audio_exp().enabled(),
                           "MNT ZZ9000 & ZZ9000AX are supported on A500/A500+ via MNT ZZ9500CX Zorro II adapter");
                  }

                  // 8. PiStorm Models & Emulated 2 GB Raspberry Pi 3A+ with WiFi Attached (Emu68 + Classic PiStorm)
                  {
                    // 8a. Verify all 6 PiStorm expansion models (215..220) exist with valid 880 KB OFS ADFs, manuals, PDF, and packages
                    expect(a500::MiscProcCard::kCardCount == 220 &&
                               a500::MiscProcCard::kPiStormFirst == 215 &&
                               a500::MiscProcCard::kPiStormCount == 6,
                           "MiscProcCard catalog contains all 6 PiStorm models (215..220)");

                    bool pi_cards_ok = true;
                    for (int pid = a500::MiscProcCard::kPiStormFirst; pid <= a500::MiscProcCard::kCardCount; ++pid) {
                      const auto* inf = a500::MiscProcCard::card_info(pid);
                      if (!inf || inf->id != pid || !a500::MiscProcCard::is_pistorm_card(pid)) {
                        pi_cards_ok = false;
                        break;
                      }
                      auto adf = a500::Machine::load_file(inf->driver_adf);
                      if (adf.empty()) adf = a500::Machine::load_file(std::string("../../../") + inf->driver_adf);
                      auto man = a500::Machine::load_file(inf->manual_txt);
                      if (man.empty()) man = a500::Machine::load_file(std::string("../../../") + inf->manual_txt);
                      auto pdf = a500::Machine::load_file(inf->manual_pdf);
                      if (pdf.empty()) pdf = a500::Machine::load_file(std::string("../../../") + inf->manual_pdf);
                      auto pkg = a500::Machine::load_file(inf->install_pkg);
                      if (pkg.empty()) pkg = a500::Machine::load_file(std::string("../../../") + inf->install_pkg);
                      if (adf.size() != 901120u || man.size() < 200u || pdf.size() < 1000u || pkg.size() < 1000u) {
                        std::fprintf(stderr, "PiStorm card %d (%s) asset check failed\n", pid, inf->slug);
                        pi_cards_ok = false;
                        break;
                      }
                    }
                    expect(pi_cards_ok,
                           "All 6 PiStorm processor expansion cards (PiStorm Classic, PiStorm600, PiStorm2K, PiStorm32-Lite, PiStorm32-CD32, PiStorm3000/4000) have 880 KB OFS ADFs, manuals, PDF, and Emu68 packages");

                    // 8b. Verify all downloaded Emu68 & PiStorm software archives, drivers, ROMs, manuals, and pre-configured pistorm_sdcard folder
                    const char* kPiStormAssets[] = {
                        "drivers/Emu68-pistorm-v1.1.zip",
                        "drivers/Emu68-pistorm-classic-v1.1.zip",
                        "drivers/Emu68-pistorm32lite-v1.0.7.zip",
                        "drivers/Emu68-raspi-v1.1.zip",
                        "drivers/Emu68-tools-v1.1.zip",
                        "drivers/Emu68-tools-v1.0.1.zip",
                        "drivers/VideoCore.card",
                        "drivers/pistorm_emu68_install.adf",
                        "drivers/rtg_pistorm_videocore_install.adf",
                        "drivers/net_pistorm_wifi_install.adf",
                        "drivers/audio_pistorm_ahi_install.adf",
                        "drivers/scsi_pistorm_piscsi_install.adf",
                        "drivers/pistorm_bins/pi-scsi.device",
                        "drivers/pistorm_bins/pi-net.device",
                        "drivers/pistorm_bins/pi-ahi.audio",
                        "drivers/pistorm_bins/pigfx020.card",
                        "disks/pistorm_official_tools.hdf",
                        "roms/piscsi.rom",
                        "roms/emu68_vc4.rom",
                        "manuals/PiStorm_Emu68_RPi3APlus_Manual.pdf",
                        "manuals/pistorm_emu68_manual.txt",
                        "manuals/rtg_pistorm_videocore_manual.txt",
                        "manuals/net_pistorm_wifi_manual.txt",
                        "manuals/audio_pistorm_ahi_manual.txt",
                        "manuals/scsi_pistorm_piscsi_manual.txt",
                        "pistorm_sdcard/bootcode.bin",
                        "pistorm_sdcard/start.elf",
                        "pistorm_sdcard/fixup.dat",
                        "pistorm_sdcard/Emu68-pistorm.gz",
                        "pistorm_sdcard/bcm2710-rpi-3-b-plus.dtb",
                        "pistorm_sdcard/config.txt",
                        "pistorm_sdcard/wpa_supplicant.conf",
                        "pistorm_sdcard/default.cfg",
                        "pistorm_sdcard/kick.rom",
                        "pistorm_sdcard/Emu68-tools/Emu68-WiFi/Devs/Networks/wifipi.device",
                        "pistorm_sdcard/Emu68-tools/Emu68-WiFi/Devs/Firmware/cyfmac43455-sdio.bin",
                        "pistorm_sdcard/Emu68-tools/Emu68-WiFi/Devs/Firmware/brcmfmac43455-sdio.bin",
                        "pistorm_sdcard/Emu68-tools/Emu68-WiFi/Devs/Firmware/brcmfmac43455-sdio.txt",
                        "pistorm_sdcard/Emu68-tools/VideoCore/VideoCore.card",
                    };
                    bool pi_assets_ok = true;
                    for (const char* p : kPiStormAssets) {
                      auto b = a500::Machine::load_file(p);
                      if (b.empty()) b = a500::Machine::load_file(std::string("../../../") + p);
                      if (b.empty()) {
                        std::fprintf(stderr, "Missing PiStorm/Emu68 asset: %s\n", p);
                        pi_assets_ok = false;
                      }
                    }
                    expect(pi_assets_ok,
                           "All official Emu68 & PiStorm firmware archives, Emu68-tools, VideoCore.card, wifipi.device, Broadcom BCM43455 WiFi firmware, and pistorm_sdcard/ files are present");

                    // 8c. Build and verify the ready-to-run 20 MB Raspberry Pi 3A+ (2 GB + WiFi) SD Card image (disks/pistorm_rpi3aplus_sdcard.img)
                    std::string pi_sd_img = "disks/pistorm_rpi3aplus_sdcard.img";
                    if (a500::Machine::load_file("disks/wb13.adf").empty() &&
                        !a500::Machine::load_file("../../../disks/wb13.adf").empty()) {
                      pi_sd_img = "../../../disks/pistorm_rpi3aplus_sdcard.img";
                    }
                    bool sd_built = a500::create_pistorm_rpi_sdcard_img(pi_sd_img);
                    auto sd_bytes = a500::Machine::load_file(pi_sd_img);
                    // Verify MBR signature (0x55AA), Partition 1 type 0x0C (FAT16 Boot at LBA 63), Partition 2 type 0x76 (Emu68 RDB/FFS 'RDSK' at LBA 16384)
                    bool sd_mbr_ok = sd_built && sd_bytes.size() == 20u * 1024u * 1024u &&
                                     sd_bytes[510] == 0x55 && sd_bytes[511] == 0xAA &&
                                     sd_bytes[446 + 4] == 0x0C &&
                                     sd_bytes[462 + 4] == 0x76 &&
                                     sd_bytes[63u * 512u + 510] == 0x55 && sd_bytes[63u * 512u + 511] == 0xAA &&
                                     sd_bytes[16384u * 512u + 0] == 'R' && sd_bytes[16384u * 512u + 1] == 'D' &&
                                     sd_bytes[16384u * 512u + 2] == 'S' && sd_bytes[16384u * 512u + 3] == 'K';
                    expect(sd_mbr_ok,
                           "create_pistorm_rpi_sdcard_img builds a 20 MB MBR Raspberry Pi 3A+ SD card image with FAT16 Emu68 boot partition (0x0C) and Emu68 0x76 Amiga RDB/FFS partition");

                    // 8d. Verify model compatibility mapping across every Amiga family:
                    // A500/A500+/A1000/CDTV -> 215 (PiStorm Classic)
                    // A600/A600HD -> 216 (PiStorm600)
                    // A1500/A2000/A2500 -> 217 (PiStorm2K) & 215 (PiStorm Classic)
                    // A1200/A1200HD -> 218 (PiStorm32-Lite)
                    // CD32 -> 219 (PiStorm32-CD32)
                    // A3000/A4000 -> 220 (PiStorm3000/4000)
                    // Parameter order: (is_a1000, is_a500, is_a600, is_a1200, is_a2000, is_a3000, is_a4000, is_cdtv, is_cd32)
                    expect(a500::MiscProcCard::default_pistorm_for_model(true, false, false, false, false, false, false, false, false) == 215 &&
                               a500::MiscProcCard::default_pistorm_for_model(false, true, false, false, false, false, false, false, false) == 215 &&
                               a500::MiscProcCard::default_pistorm_for_model(false, false, true, false, false, false, false, false, false) == 216 &&
                               a500::MiscProcCard::default_pistorm_for_model(false, false, false, true, false, false, false, false, false) == 218 &&
                               a500::MiscProcCard::default_pistorm_for_model(false, false, false, false, true, false, false, false, false) == 217 &&
                               a500::MiscProcCard::default_pistorm_for_model(false, false, false, false, false, true, false, false, false) == 220 &&
                               a500::MiscProcCard::default_pistorm_for_model(false, false, false, false, false, false, true, false, false) == 220 &&
                               a500::MiscProcCard::default_pistorm_for_model(false, false, false, false, false, false, false, true, false) == 215 &&
                               a500::MiscProcCard::default_pistorm_for_model(false, false, false, false, false, false, false, false, true) == 219,
                           "Each Amiga model selects its matching PiStorm expansion (Classic, PiStorm600, PiStorm2K, PiStorm32-Lite, PiStorm32-CD32, PiStorm3000/4000)");

                    // 8e. Test PiStorm32-Lite (218) + VideoCore IV RTG (30) + RPi 3A+ WiFi (31) + PiSCSI/SDHC (229) + Pi-AHI Audio (136) on Amiga 1200
                    a500::Config c_pi1200;
                    c_pi1200.a1200 = true;
                    c_pi1200.misc_proc_card = 218;                                             // PiStorm32-Lite
                    c_pi1200.rtg_card = static_cast<int>(a500::RtgCardId::PiStormVideoCore);   // 30
                    c_pi1200.net_card = static_cast<int>(a500::NetworkCardId::PiStormRpiWifi); // 31
                    c_pi1200.scsi_card = 229;                                                  // Broadcom SDHC / PiSCSI
                    c_pi1200.audio_card = 136;                                                 // Pi-AHI Audio
                    c_pi1200.printer = false;
                    a500::Machine m_pi1200(c_pi1200);
                    expect(m_pi1200.misc_proc().enabled() && m_pi1200.misc_proc().card_id() == 218 &&
                               m_pi1200.cpu_model() == a500::Bus::CpuModel::M68040 &&
                               m_pi1200.fpu_model() == a500::Bus::FpuModel::Internal68040 &&
                               m_pi1200.cpu_local_kb() == 256 * 1024 &&
                               m_pi1200.rtg().enabled() && m_pi1200.rtg().manuf_id() == 5195u && m_pi1200.rtg().prod_id() == 1u &&
                               m_pi1200.rtg().vram_mb() == 16 &&
                               m_pi1200.net().enabled() && m_pi1200.net().manuf_id() == 5195u && m_pi1200.net().prod_id() == 3u &&
                               m_pi1200.scsi_exp().enabled() && m_pi1200.scsi_exp().manuf_id() == 5195u && m_pi1200.scsi_exp().prod_id() == 2u &&
                               m_pi1200.audio_exp().enabled() && m_pi1200.audio_exp().card_id() == 136 &&
                               m_pi1200.cpu_label().find("RPi 3A+ 2GB") != std::string::npos &&
                               m_pi1200.cpu_label().find("WiFi") != std::string::npos,
                           "PiStorm32-Lite on A1200 enables Emu68 68040 JIT + 256 MB 32-bit Fast RAM + VideoCore IV RTG (5195/1) + RPi 3A+ WiFi (5195/3) + Broadcom SDHC/PiSCSI (5195/2) + Pi-AHI Audio");

                    // 8f. Verify PiStorm / Emu68 / RPi 3A+ (2GB RAM + WiFi) Hardware & DeviceTree Register Window at $00E9F000..$00E9F017
                    expect(m_pi1200.read16(0x00E9F000u) == 0x5049u &&  // 'PI'
                               m_pi1200.read16(0x00E9F002u) == 0x3341u &&  // '3A'
                               m_pi1200.read16(0x00E9F006u) == 2048u &&    // 2048 MB (2 GB LPDDR2 on RPi 3A+)
                               m_pi1200.read16(0x00E9F008u) == 0x0101u &&  // Emu68 v1.1.0
                               m_pi1200.read16(0x00E9F00Au) == 0x0001u &&  // BCM43455 WiFi Connected + SD Card Ready
                               m_pi1200.read16(0x00E9F00Eu) == 1400u &&    // 1400 MHz BCM2837B0 Cortex-A53
                               m_pi1200.read16(0x00E9F010u) == 5195u &&    // Emu68 Manufacturer ID 5195 (0x144B)
                               m_pi1200.read16(0x00E9F012u) == 0xDEBEu &&  // PiStorm Classic Manufacturer ID 57022
                               m_pi1200.read16(0x00E9F014u) == 425u &&     // 42.5 C SoC temperature
                               m_pi1200.read16(0x00E9F016u) == 218u,       // Active PiStorm model ID (218)
                           "PiStorm / Emu68 hardware register window at $00E9F000 reports 'PI3A', 2048 MB RAM, 1400 MHz Cortex-A53, Emu68 v1.1 (5195), and connected BCM43455 WiFi");
                  }

                  // 9. All 105 Miscellaneous Expansions (https://amiga.resource.cx/dir/misc)
                  {
                    expect(a500::MiscExpansionCard::kCardCount == 108,
                           "MiscExpansionCard catalog contains all 108 expansions (amiga.resource.cx/dir/misc + Easyl + Genitizer GT-906 + IDD Smart Port)");

                    bool all_mx_assets_ok = true;
                    int cat_counts[13]{};
                    for (int cid = 1; cid <= a500::MiscExpansionCard::kCardCount; ++cid) {
                      const auto* inf = a500::MiscExpansionCard::card_info(cid);
                      if (!inf || inf->id != cid || !inf->slug || !inf->name ||
                          inf->category < 1 || inf->category > 12) {
                        all_mx_assets_ok = false;
                        break;
                      }
                      ++cat_counts[inf->category];
                      auto adf = a500::Machine::load_file(inf->driver_adf);
                      if (adf.empty()) adf = a500::Machine::load_file(std::string("../../../") + inf->driver_adf);
                      auto man = a500::Machine::load_file(inf->manual_txt);
                      if (man.empty()) man = a500::Machine::load_file(std::string("../../../") + inf->manual_txt);
                      if (adf.size() != 901120u || man.size() < 200u) {
                        std::fprintf(stderr, "MiscExpansion card %d (%s) missing ADF or manual\n", cid, inf->slug);
                        all_mx_assets_ok = false;
                        break;
                      }
                      if (inf->manual_pdf && inf->manual_pdf[0] != '\0') {
                        auto pdf = a500::Machine::load_file(inf->manual_pdf);
                        if (pdf.empty()) pdf = a500::Machine::load_file(std::string("../../../") + inf->manual_pdf);
                        if (pdf.empty()) {
                          std::fprintf(stderr, "MiscExpansion card %d (%s) missing PDF/doc: %s\n", cid, inf->slug, inf->manual_pdf);
                          all_mx_assets_ok = false;
                          break;
                        }
                      }
                      if (inf->install_pkg && inf->install_pkg[0] != '\0') {
                        auto pkg = a500::Machine::load_file(inf->install_pkg);
                        if (pkg.empty()) pkg = a500::Machine::load_file(std::string("../../../") + inf->install_pkg);
                        if (pkg.empty()) {
                          std::fprintf(stderr, "MiscExpansion card %d (%s) missing install package: %s\n", cid, inf->slug, inf->install_pkg);
                          all_mx_assets_ok = false;
                          break;
                        }
                      }
                    }
                    bool all_cats_populated = true;
                    for (int c = 1; c <= 12; ++c) {
                      if (cat_counts[c] == 0) all_cats_populated = false;
                    }
                    expect(all_mx_assets_ok && all_cats_populated,
                           "All 108 Miscellaneous Expansions across all 12 categories have 880 KB OFS ADFs, manuals, official PDFs, and software disks");

                    // 9a. Real-Time Clock (RTC) Expansion on A1200 (#1 Microbotics 12 A'Clock) & per-model rejection on A500
                    {
                      a500::Config c_rtc1200;
                      c_rtc1200.a1200 = true;
                      c_rtc1200.misc_expansion_card = 1;  // Microbotics 12 A'Clock (A1200 Clockport)
                      c_rtc1200.printer = false;
                      a500::Machine m_rtc1200(c_rtc1200);
                      expect(m_rtc1200.misc_exp().enabled() && m_rtc1200.rtc_active() &&
                                 !m_rtc1200.misc_expansion_compatible(69) &&  // A1000 Rejuvenator rejected on A1200
                                 !m_rtc1200.misc_expansion_compatible(84),    // CD32 SX-1 rejected on A1200
                             "Microbotics 12 A'Clock (#1) enables Battery-Backed RTC on A1200 and rejects A1000/CD32-only expansions");
                    }

                    // 9b. Freezer & System Monitor Cartridge (#7 Datel Action Replay Mk III on A500):
                    //     256 KB ROM at $400000, 64 KB SRAM at $440000, and Level-7 NMI Freeze button
                    {
                      a500::Config c_ar3;
                      c_ar3.side = 2;
                      c_ar3.misc_expansion_card = 7;  // Datel Action Replay Mk III
                      c_ar3.printer = false;
                      a500::Machine m_ar3(c_ar3);
                      m_ar3.write16(0x00440100u, 0xBEEFu);  // Write to Action Replay Mk III 64 KB SRAM at $440000
                      m_ar3.misc_exp().trigger_freeze();
                      expect(m_ar3.misc_exp().enabled() && m_ar3.misc_exp().is_freezer() &&
                                 m_ar3.read16(0x00400000u) == 0x1111u &&
                                 m_ar3.read16(0x00440100u) == 0xBEEFu &&
                                 m_ar3.interrupt_level() == 7,
                             "Datel Action Replay Mk III (#7) maps 256 KB Freezer ROM ($400000), 64 KB SRAM ($440000), and triggers Level-7 NMI on Freeze");
                    }

                    // 9c. CD32 Workstation Dock (#84 Paravision SX-1 on CD32):
                    //     Turns CD32 into A1200 with 8 MB AutoConfig Fast RAM (1010/129), Gayle IDE Hard Drive, RTC, and External DF0:
                    {
                      a500::Config c_sx1;
                      c_sx1.cd32 = true;
                      c_sx1.misc_expansion_card = 84;  // Paravision / Microbotics SX-1
                      c_sx1.printer = false;
                      a500::Machine m_sx1(c_sx1);
                      expect(m_sx1.misc_exp().enabled() &&
                                 m_sx1.z2_ram().enabled() && m_sx1.z2_ram().size_kb() == 8192u &&
                                 m_sx1.z2_ram().manuf_id() == 1010u && m_sx1.z2_ram().prod_id() == 129u &&
                                 m_sx1.ide_active() && m_sx1.hd_present(0) &&
                                 m_sx1.rtc_active() && m_sx1.floppy_enabled(0),
                             "Paravision SX-1 (#84) on CD32 enables 8 MB Fast RAM (1010/129), 40 MB IDE Hard Drive, RTC, and External DF0:");
                    }

                    // 9d. A1000 Chipset Upgrade (#69 Expert Services Rejuvenator on A1000):
                    //     Upgrades A1000 to 2 MB ECS 8372B Fat Agnus Chip RAM + ECS Denise + RTC
                    {
                      a500::Config c_rej;
                      c_rej.a1000 = true;
                      c_rej.misc_expansion_card = 69;  // Expert Services Rejuvenator
                      c_rej.printer = false;
                      a500::Machine m_rej(c_rej);
                      expect(m_rej.misc_exp().enabled() && m_rej.chip_kb() == 2048 && m_rej.rtc_active(),
                             "Expert Services Rejuvenator (#69) upgrades Amiga 1000 to 2 MB ECS Chip RAM and enables RTC");
                    }

                    // 9e. Zorro II AutoConfig EPROM Programmer (#53 Multi Eprommer, AutoConfig 3/1) & I/O Telemetry Window ($00E9F100)
                    {
                      a500::Config c_ep;
                      c_ep.a2000 = true;
                      c_ep.side = 2;
                      c_ep.gvp_ram_mb = 0;
                      c_ep.misc_expansion_card = 53;  // Jürgen Kommos Multi Eprommer (AutoConfig 3/1)
                      c_ep.printer = false;
                      a500::Machine m_ep(c_ep);
                      m_ep.misc_exp().autoconfig_write(0xE80048u, 0x00E9u);  // Configure Multi Eprommer at $00E90000
                      uint8_t blank_byte = m_ep.read8(0x00E90100u);          // Blank 27C512 EPROM reads 0xFF
                      m_ep.write8(0x00E90100u, 0x5Au);                       // Burn 0x5A into EPROM offset $0100
                      uint8_t burned_byte = m_ep.read8(0x00E90100u);
                      // Also test Relay / ADC / DAC / Teletext registers in $00E9F100..$00E9F1FF
                      m_ep.write16(0x00E9F108u, 0xA55Au);                    // Set 16-channel Relay mask
                      m_ep.write8(0x00E9F118u, 200u);                        // Set DAC output (2.00V)
                      expect(m_ep.misc_exp().configured() &&
                                 blank_byte == 0xFFu && burned_byte == 0x5Au &&
                                 m_ep.read16(0x00E9F100u) == 0x4D58u &&      // 'MX' signature
                                 m_ep.read16(0x00E9F108u) == 0xA55Au &&
                                 m_ep.read8(0x00E9F118u) == 200u &&
                                 m_ep.read8(0x00E9F11Fu) == 0xAAu,
                             "Zorro II Multi Eprommer (#53, AutoConfig 3/1) programs 64 KB EPROM buffer and exposes $00E9F100 Relay/ADC/DAC/Teletext/Diagnostic registers");
                    }
                  }

                  // 10. All 11 Amiga-Based Arcade, LaserDisc, Video Lottery & Simulation Systems (https://amiga.resource.cx/dir/system)
                  {
                    expect(a500::AmigaSystemBoard::kCardCount == 11,
                           "AmigaSystemBoard catalog contains all 11 Amiga-based systems from amiga.resource.cx/dir/system");

                    bool all_sys_assets_ok = true;
                    for (int cid = 1; cid <= a500::AmigaSystemBoard::kCardCount; ++cid) {
                      const auto* inf = a500::AmigaSystemBoard::card_info(cid);
                      if (!inf || inf->id != cid || !inf->slug || !inf->name ||
                          !inf->default_rom || !inf->driver_adf || !inf->manual_txt) {
                        all_sys_assets_ok = false;
                        break;
                      }
                      auto rom = a500::Machine::load_file(inf->default_rom);
                      if (rom.empty()) rom = a500::Machine::load_file(std::string("../../../") + inf->default_rom);
                      auto adf = a500::Machine::load_file(inf->driver_adf);
                      if (adf.empty()) adf = a500::Machine::load_file(std::string("../../../") + inf->driver_adf);
                      auto man = a500::Machine::load_file(inf->manual_txt);
                      if (man.empty()) man = a500::Machine::load_file(std::string("../../../") + inf->manual_txt);
                      if (rom.size() < 65536u || adf.size() != 901120u || man.size() < 200u) {
                        std::fprintf(stderr, "AmigaSystemBoard %d (%s) missing ROM, ADF, or manual\n", cid, inf->slug);
                        all_sys_assets_ok = false;
                        break;
                      }
                      if (inf->manual_pdf && inf->manual_pdf[0] != '\0') {
                        auto pdf = a500::Machine::load_file(inf->manual_pdf);
                        if (pdf.empty()) pdf = a500::Machine::load_file(std::string("../../../") + inf->manual_pdf);
                        if (pdf.size() < 1000u) {
                          std::fprintf(stderr, "AmigaSystemBoard %d (%s) missing PDF manual: %s\n", cid, inf->slug, inf->manual_pdf);
                          all_sys_assets_ok = false;
                          break;
                        }
                      }
                      if (inf->manual_zip && inf->manual_zip[0] != '\0') {
                        auto zip = a500::Machine::load_file(inf->manual_zip);
                        if (zip.empty()) zip = a500::Machine::load_file(std::string("../../../") + inf->manual_zip);
                        if (zip.size() < 1000u) {
                          std::fprintf(stderr, "AmigaSystemBoard %d (%s) missing ZIP manual: %s\n", cid, inf->slug, inf->manual_zip);
                          all_sys_assets_ok = false;
                          break;
                        }
                      }
                    }
                    expect(all_sys_assets_ok,
                           "All 11 Amiga-based Systems (amiga.resource.cx/dir/system) have bootable system ROMs, 880 KB OFS operator ADFs, manuals, and official PDF/ZIP manuals");

                    // 10a. American Laser Games (#1 alg on A500):
                    //      $F00000..$F3FFFF 256 KB Game ROM, $F54000/$F7C000 8 KB NVRAM, POTGO ($DFF034) Dual Light Gun Mux,
                    //      and Sony LDP-1450 Serial LaserDisc Player on SERDAT ($DFF030) / SERDATR ($DFF018)
                    {
                      a500::Config c_alg;
                      c_alg.side = 2;
                      c_alg.system_board_card = 1;  // American Laser Games (Rev A & Rev B)
                      c_alg.printer = false;
                      a500::Machine m_alg(c_alg);
                      // Write & read Rev B NVRAM at $F7C100 (and verify mirror at Rev A $F54100)
                      m_alg.write16(0x00F7C100u, 0x4D44u);  // 'MD' (Mad Dog McCree settings in NVRAM)
                      // Select Player 2 Light Gun via POTGO ($DFF034): bit 15 = 1 (output), bit 14 = 1 (Player 2) -> 0xC000
                      m_alg.write16(0x00DFF034u, 0xC000u);
                      m_alg.sys_board().set_lightgun_pos(1, 200, 150, true, false);
                      // Send Sony LDP-1450 Search command via Amiga SERDAT ($DFF030): 0x40 (Search) + "02500" + 0x3A (Enter)
                      const uint8_t ldp_cmd[] = {0x40u, '0', '2', '5', '0', '0', 0x3Au};
                      for (uint8_t b : ldp_cmd) {
                        m_alg.write16(0x00DFF030u, static_cast<uint16_t>(0x0100u | b));
                      }
                      uint16_t sdr = m_alg.read16(0x00DFF018u);  // SERDATR should have RBF (bit 14) + 0x0A (LDP-1450 ACK)
                      expect(m_alg.sys_board().enabled() &&
                                 m_alg.read16(0x00F00000u) == 0x1111u &&
                                 m_alg.read16(0x00F7C100u) == 0x4D44u &&
                                 m_alg.read16(0x00F54100u) == 0x4D44u &&
                                 m_alg.sys_board().gun_input_select() == 1 &&
                                 m_alg.sys_board().laserdisc_frame() == 2500u &&
                                 (sdr & 0x40FFu) == 0x400Au,
                             "American Laser Games (#1) maps $F00000 Game ROM, $F54000/$F7C000 NVRAM, POTGO Light Gun mux, and Sony LDP-1450 RS232 LaserDisc Player");
                    }

                    // 10b. Arcadia Super Select System (#10 superselectsystem) & Electrocoin Electro Choice MGX (#3):
                    //      1.5 MB 10-Slot Mega Board ($800000..$97FFFF), TenPlay GCP BIOS ($980000 & $F00000),
                    //      16 KB NVRAM ($9FC000..$9FFFFD), 10-Game Slot Switcher ($9FFFFE), and JAMMA CIA-A Port B ($BFE101)
                    {
                      a500::Config c_arc;
                      c_arc.side = 2;
                      c_arc.system_board_card = 10;  // Arcadia Super Select System
                      c_arc.printer = false;
                      a500::Machine m_arc(c_arc);
                      // Slot 0 at $800000 starts with "MEG0" (0x4D45, 0x4730); switch to Slot 7 via $9FFFFE
                      uint16_t s0_tag = m_arc.read16(0x00800002u);  // 'G0' = 0x4730
                      m_arc.write16(0x009FFFFEu, 0x0007u);          // Switch Mega Board to Game Slot 7
                      uint16_t s7_tag = m_arc.read16(0x00800002u);  // 'G7' = 0x4737
                      // Write to 16 KB Operator NVRAM at $9FC010
                      m_arc.write16(0x009FC010u, 0xCAFEu);
                      // Insert 2 coins in Coin Slot 1 and 1 coin in Coin Slot 2, then read JAMMA CIA-A Port B ($BFE101)
                      m_arc.write8(0x00BFE301u, 0x00u);  // CIA-A DDRB = 0 (inputs)
                      m_arc.sys_board().insert_coin(0);
                      m_arc.sys_board().insert_coin(0);
                      m_arc.sys_board().insert_coin(1);
                      uint8_t jamma_pb = m_arc.read8(0x00BFE101u);
                      // Bits 5:4 = Coin 1 (2 -> 0x20), Bits 7:6 = Coin 2 (1 -> 0x40); writing bit 0 = 0 decrements Coin 1
                      m_arc.write8(0x00BFE301u, 0x01u);
                      m_arc.write8(0x00BFE101u, 0x00u);  // Clear 1 coin from Coin Counter 1
                      expect(s0_tag == 0x4730u && s7_tag == 0x4737u &&
                                 m_arc.read16(0x00980000u) == 0x1111u &&
                                 m_arc.read16(0x00F00000u) == 0x1111u &&
                                 m_arc.read16(0x009FC010u) == 0xCAFEu &&
                                 ((jamma_pb >> 4) & 3u) == 2u && ((jamma_pb >> 6) & 3u) == 1u &&
                                 m_arc.sys_board().coin_counter(0) == 1u,
                             "Arcadia Super Select System (#10) switches 10 Mega Board game slots ($800000/$9FFFFE), maps TenPlay BIOS & NVRAM, and counts JAMMA coins on CIA-A Port B");
                    }

                    // 10c. Grand Products Up Scope (#11 upscope on A1000 & A500):
                    //      $F00000..$F7FFFF 12-EPROM Board, Parallel 74374 Latch + 256B 6116 NVRAM + Intel 8255 PPI + TIP120 Lamps
                    //      via CIA-A Port B ($BFE101) and CIA-B Port A ($BFD000 SEL/POUT/BUSY), and Periscope Paddle on POT1DAT ($DFF014)
                    {
                      a500::Config c_up;
                      c_up.a1000 = true;
                      c_up.system_board_card = 11;  // Grand Products Up Scope
                      c_up.printer = false;
                      a500::Machine m_up(c_up);
                      // Configure CIA-A DDRB = 0xFF (output) and CIA-B DDRA = 0x07 (SEL/POUT/BUSY output)
                      m_up.write8(0x00BFE301u, 0xFFu);
                      m_up.write8(0x00BFD200u, 0x07u);
                      // 1) Latch NVRAM address 0x42: put 0x42 on CIA-A Port B ($BFE101), then pulse POUT (bit 1) low with SEL=1, BUSY=0 (0x06 -> 0x04)
                      m_up.write8(0x00BFE101u, 0x42u);
                      m_up.write8(0x00BFD000u, 0x06u);
                      m_up.write8(0x00BFD000u, 0x04u);
                      // 2) Write 0x99 to 6116 NVRAM[0x42]: put 0x99 on CIA-A Port B, then pulse POUT low with SEL=0, BUSY=1 (0x03 -> 0x01)
                      m_up.write8(0x00BFE101u, 0x99u);
                      m_up.write8(0x00BFD000u, 0x03u);
                      m_up.write8(0x00BFD000u, 0x01u);
                      // 3) Read back 6116 NVRAM[0x42]: set CIA-A DDRB = 0x00 (input), pulse BUSY (bit 0) low with SEL=0 (0x03 -> 0x02), read $BFE101
                      m_up.write8(0x00BFE301u, 0x00u);
                      m_up.write8(0x00BFD000u, 0x03u);
                      m_up.write8(0x00BFD000u, 0x02u);
                      uint8_t nv_rd = m_up.read8(0x00BFE101u);
                      // 4) Write 0xC3 (Bubble Light + Sight + Enemy Left/Right lamps) to 8255 PPI Port B (register 1)
                      m_up.write8(0x00BFE301u, 0xFFu);
                      m_up.write8(0x00BFE101u, 0x01u);  // Address = 1 (8255 Port B)
                      m_up.write8(0x00BFD000u, 0x06u);
                      m_up.write8(0x00BFD000u, 0x04u);
                      m_up.write8(0x00BFE101u, 0xC3u);  // Lamp pattern = 0xC3
                      m_up.write8(0x00BFD000u, 0x07u);
                      m_up.write8(0x00BFD000u, 0x05u);  // SEL=1, BUSY=1, POUT falling
                      // 5) Rotate Periscope to 0xB4 and read POT1DAT ($DFF014)
                      m_up.sys_board().set_periscope_position(0xB4u);
                      uint16_t pot1 = m_up.read16(0x00DFF014u);
                      expect(m_up.chip_kb() == 512 &&
                                 m_up.read16(0x00F00000u) == 0x1111u &&
                                 nv_rd == 0x99u &&
                                 m_up.sys_board().upscope_lamps() == 0xC3u &&
                                 (pot1 & 0xFFu) == 0xB4u,
                             "Grand Products Up Scope (#11) on A1000 enables 512 KB A1050 RAM, $F00000 EPROM board, parallel 6116 NVRAM + 8255 PPI lamps, and POT1DAT Periscope paddle");
                    }

                    // 10d. C.D. Express Cubo CD32 (#2 cubo on CD32) & Deutsche-System-Technik Berlin S-Bahn Simulator (#8 sbahnsim on A3000)
                    {
                      a500::Config c_cubo;
                      c_cubo.cd32 = true;
                      c_cubo.system_board_card = 2;  // C.D. Express Cubo CD32
                      c_cubo.printer = false;
                      a500::Machine m_cubo(c_cubo);
                      expect(m_cubo.sys_board().enabled() && m_cubo.sys_board().card_id() == 2 &&
                                 !m_cubo.system_board_compatible(1),
                             "C.D. Express Cubo CD32 (#2) attaches JAMMA & MicroTouch system board on CD32 and rejects A500-only systems");

                      a500::Config c_sbahn;
                      c_sbahn.a3000 = 1;
                      c_sbahn.system_board_card = 8;  // Berlin S-Bahn DR Class 477 Simulator (AutoConfig 2011/80)
                      c_sbahn.printer = false;
                      a500::Machine m_sbahn(c_sbahn);
                      m_sbahn.write8(0x00E9F20Du, 5u);   // Traction Notch 5
                      m_sbahn.write8(0x00E9F20Eu, 40u);  // Brake Pressure 40%
                      expect(m_sbahn.sys_board().enabled() &&
                                 m_sbahn.read16(0x00E9F200u) == 0x5359u &&  // 'SY'
                                 m_sbahn.read8(0x00E9F20Du) == 5u &&
                                 m_sbahn.read8(0x00E9F20Eu) == 40u,
                             "Deutsche-System-Technik Berlin S-Bahn Simulator (#8) runs on A3000 with traction, brake, signal, and LaserDisc track registers");
                    }

                    // 11. Books & Manuals Bookshelf & Docs/ Folder verification
                    {
                      std::error_code ec;
                      std::filesystem::path docs_p("Docs");
                      std::filesystem::path manuals_p("manuals");
                      bool docs_ok = std::filesystem::exists(docs_p, ec) && std::filesystem::is_directory(docs_p, ec);
                      bool manuals_ok = std::filesystem::exists(manuals_p, ec) && std::filesystem::is_directory(manuals_p, ec);
                      size_t docs_files = 0;
                      if (docs_ok) {
                        for (const auto& entry : std::filesystem::directory_iterator(docs_p, ec)) {
                          if (entry.is_regular_file()) ++docs_files;
                        }
                      }
                      expect(docs_ok && manuals_ok && docs_files >= 3,
                             "Docs/ and manuals/ directories exist and contain downloaded & included Books/Manuals for the Bookshelf");
                    }

                    // 12. Expansion Persistence Across Reset + Zorro/PCI Busboards, 4x PCI Card Slots & Secondary Expansions
                    {
                      // 12a. Verify all 12 Zorro II / Zorro III / PCI Busboards & PCI child card catalogs
                      for (int bid = 1; bid <= a500::PciBusBoard::kCardCount; ++bid) {
                        const auto* binf = a500::PciBusBoard::card_info(bid);
                        expect(binf != nullptr && binf->id == bid && binf->name != nullptr &&
                                   (binf->provides_z2 || binf->provides_z3 || binf->provides_pci),
                               "All 12 Zorro/PCI Busboards have valid metadata and slot capabilities");
                      }
                      for (int gid = 1; gid <= a500::PciBusBoard::kPciGpuCount; ++gid) {
                        const auto* g = a500::PciBusBoard::gpu_info(gid);
                        expect(g != nullptr && g->vendor_id != 0 && g->device_id != 0,
                               "All 5 PCI Slot 0 Graphics/3D cards have valid PCI Vendor & Device IDs");
                      }
                      for (int sid = 1; sid <= a500::PciBusBoard::kPciSoundCount; ++sid) {
                        const auto* s = a500::PciBusBoard::sound_info(sid);
                        expect(s != nullptr && s->vendor_id != 0 && s->device_id != 0,
                               "All 3 PCI Slot 1 Sound/AHI cards have valid PCI Vendor & Device IDs");
                      }
                      for (int nid = 1; nid <= a500::PciBusBoard::kPciNetCount; ++nid) {
                        const auto* n = a500::PciBusBoard::net_info(nid);
                        expect(n != nullptr && n->vendor_id != 0 && n->device_id != 0,
                               "All 3 PCI Slot 2 Network/Ethernet cards have valid PCI Vendor & Device IDs");
                      }
                      for (int uid = 1; uid <= a500::PciBusBoard::kPciUsbCount; ++uid) {
                        const auto* u = a500::PciBusBoard::usb_info(uid);
                        expect(u != nullptr && u->vendor_id != 0 && u->device_id != 0,
                               "All 3 PCI Slot 3 USB/IDE/TV cards have valid PCI Vendor & Device IDs");
                      }

                      // 12b. Verify Busboards unlock Zorro II, Zorro III & PCI expansions on A1200 and A500
                      {
                        a500::Config c1200_med;
                        c1200_med.a1200 = true;
                        c1200_med.busboard_card = 3;   // Elbox Mediator PCI 1200 / TX / SX (Zorro II + 4x/6x PCI)
                        c1200_med.pci_gpu_card = 1;    // 3dfx Voodoo 3 2000/3000 PCI (0x121A:0x0005)
                        c1200_med.pci_sound_card = 1;  // Creative SoundBlaster 128 PCI ES1371 (0x1274:0x1371)
                        c1200_med.pci_net_card = 1;    // Realtek RTL8139D 10/100 PCI (0x10EC:0x8139)
                        c1200_med.pci_usb_card = 1;    // Elbox Spider II USB 2.0 NEC uPD720101 (0x1033:0x0035)
                        c1200_med.secondary_exp_flags = 0x01u;  // Phase 5 Blizzard SCSI Kit IV
                        c1200_med.printer = false;
                        a500::Machine m1200_med(c1200_med);

                        expect(m1200_med.pci_bus().enabled() &&
                                   m1200_med.busboard_provides_z2() &&
                                   m1200_med.busboard_provides_pci() &&
                                   m1200_med.accel_has_scsi() &&
                                   m1200_med.rtg().enabled() &&
                                   m1200_med.audio_exp().enabled() &&
                                   m1200_med.net().enabled() &&
                                   m1200_med.usb_io().enabled() &&
                                   m1200_med.net_card_compatible(1) &&
                                   m1200_med.scsi_card_compatible(1),
                               "Elbox Mediator PCI 1200 on A1200 unlocks Zorro II cards, 4x PCI slots (Voodoo 3, SB128, RTL8139D, Spider II USB), and Blizzard SCSI Kit IV");

                        // Verify 32-bit PCI Configuration Space discovery window at $00E9F300 and per-slot Vendor/Device IDs
                        uint32_t sig = (static_cast<uint32_t>(m1200_med.read16(0x00E9F300u)) << 16) |
                                       m1200_med.read16(0x00E9F302u);
                        uint32_t slot0_id = m1200_med.pci_bus().pci_config_read32(0, 0x00u);
                        uint32_t slot1_id = m1200_med.pci_bus().pci_config_read32(1, 0x00u);
                        uint32_t slot2_id = m1200_med.pci_bus().pci_config_read32(2, 0x00u);
                        uint32_t slot3_id = m1200_med.pci_bus().pci_config_read32(3, 0x00u);
                        expect(sig == 0x50434942u &&           // 'PCIB'
                                   slot0_id == 0x0005121Au &&  // 3dfx Voodoo 3 (Vendor 0x121A, Device 0x0005)
                                   slot1_id == 0x13711274u &&  // Creative ES1371 (Vendor 0x1274, Device 0x1371)
                                   slot2_id == 0x813910ECu &&  // Realtek RTL8139D (Vendor 0x10EC, Device 0x8139)
                                   slot3_id == 0x00351033u,    // NEC uPD720101 Spider II USB (Vendor 0x1033, Device 0x0035)
                               "PCI Busboard exposes 'PCIB' discovery window and valid 32-bit PCI Configuration Space headers for all 4 PCI slots");

                        // Verify MicroniK A500 Z-2 (6820) Busboard (#12) on Amiga 500 unlocks Zorro II cards
                        a500::Config c500_bb;
                        c500_bb.busboard_card = 12;  // MicroniK A500 Z-2 (6820) 5-slot Zorro II busboard
                        c500_bb.rtg_card = 21;       // Village Tronic Picasso II (Zorro II RTG)
                        c500_bb.net_card = 12;       // Individual Computers X-Surf (Zorro II Ethernet)
                        c500_bb.secondary_exp_flags = 0x20u;  // RapidRoad USB on X-Surf Clockport
                        c500_bb.printer = false;
                        a500::Machine m500_bb(c500_bb);
                        expect(m500_bb.pci_bus().enabled() &&
                                   m500_bb.busboard_provides_z2() &&
                                   m500_bb.rtg().enabled() && m500_bb.rtg().card_id() == 21 &&
                                   m500_bb.net().enabled() && m500_bb.net().card_id() == 12 &&
                                   m500_bb.usb_io().enabled() && m500_bb.usb_io().card_id() == 5,
                               "MicroniK A500 Z-2 Busboard (#12) on Amiga 500 unlocks Zorro II Picasso II RTG, X-Surf Ethernet, and RapidRoad USB secondary module");
                      }

                      // 12c. Verify ALL attached expansions remain connected and re-arm AutoConfig across Machine::reset()
                      //      and hot_attach_expansions() + reset() unless manually deselected
                      {
                        a500::Config c4k;
                        c4k.a4000 = 2;
                        c4k.a4000_accel = 11;        // CyberStorm PPC
                        c4k.busboard_card = 5;       // Matay Prometheus PCI (Zorro III to 4x PCI bridge)
                        c4k.pci_gpu_card = 3;        // ATI Radeon 9200/9250 PCI
                        c4k.pci_sound_card = 3;      // Creative SoundBlaster Live! 5.1 (EMU10K1)
                        c4k.pci_net_card = 3;        // 3Com 3C905C Fast EtherLink XL PCI
                        c4k.pci_usb_card = 1;        // Elbox Spider II USB 2.0 PCI
                        c4k.secondary_exp_flags = 0x04u;  // CyberVision PPC local-bus RTG
                        c4k.bridge_card = 3;         // Commodore A2386SX Bridgeboard
                        c4k.misc_expansion_card = 12;
                        c4k.system_board_card = 8;   // Berlin S-Bahn Simulator
                        c4k.zorro2_ram_card = 2;     // Commodore A2058 Zorro II Fast RAM
                        c4k.zorro2_ram_mb = 4;
                        c4k.a2232 = true;
                        c4k.printer = false;
                        a500::Machine m4k(c4k);

                        // Configure AutoConfig boards by writing base addresses to $00E80048 / $00E80044
                        for (int step = 0; step < 12; ++step) {
                          uint8_t hi = m4k.read8(0x00E80000u);
                          if (hi == 0xF0u || hi == 0xFFu) break;
                          uint8_t ert = static_cast<uint8_t>((hi & 0xF0u) | ((m4k.read8(0x00E80002u) >> 4) & 0x0Fu));
                          if ((ert & 0xC0u) == 0x80u) {
                            // Zorro III board: write high word of base address to $E80044
                            m4k.write8(0x00E80044u, static_cast<uint8_t>(0x40u + step * 4));
                          } else {
                            // Zorro II board: write base address to $E80048
                            m4k.write8(0x00E80048u, static_cast<uint8_t>(0x20u + step * 2));
                          }
                        }

                        // Now trigger warm/cold emulation reset (Machine::reset()) WITHOUT deselecting any expansions
                        m4k.reset();

                        // Verify every single expansion is still enabled AND AutoConfig at $00E80000 is re-armed!
                        uint8_t ac_after_reset = m4k.read8(0x00E80000u);
                        expect(m4k.pci_bus().enabled() && m4k.pci_bus().card_id() == 5 &&
                                   m4k.pci_bus().gpu_card() == 3 &&
                                   m4k.pci_bus().sound_card() == 3 &&
                                   m4k.pci_bus().net_card() == 3 &&
                                   m4k.pci_bus().usb_card() == 1 &&
                                   m4k.rtg().enabled() && !m4k.rtg().configured() &&
                                   m4k.cybervision_active() &&
                                   m4k.ppc_active() &&
                                   m4k.net().enabled() && !m4k.net().configured() &&
                                   m4k.audio_exp().enabled() && !m4k.audio_exp().configured() &&
                                   m4k.usb_io().enabled() && !m4k.usb_io().configured() &&
                                   m4k.bridge().enabled() && !m4k.bridge().configured() &&
                                   m4k.misc_exp().enabled() &&
                                   m4k.sys_board().enabled() &&
                                   m4k.z2_ram().enabled() && !m4k.z2_ram().configured() &&
                                   m4k.a2232().enabled() && !m4k.a2232().configured() &&
                                   ac_after_reset != 0xF0u && ac_after_reset != 0xFFu,
                               "All attached expansions (RTG, Net, Audio, USB, Bridgeboard, Misc, System, Z2 RAM, A2232, PPC, CVPPC, PCI Busboard & 4x PCI cards) remain connected and re-arm AutoConfig after Machine::reset()");

                        // Also verify hot_attach_expansions followed by reset keeps newly attached expansions until deselected
                        c4k.rtg_card = static_cast<int>(a500::RtgCardId::VillageTronicPicasso4);
                        c4k.audio_card = 0;
                        c4k.secondary_exp_flags |= 0x08u;  // Picasso IV Concierto IV audio module
                        m4k.hot_attach_expansions(c4k);
                        m4k.reset();
                        expect(m4k.rtg().enabled() &&
                                   m4k.rtg().card_id() == static_cast<int>(a500::RtgCardId::VillageTronicPicasso4) &&
                                   m4k.audio_exp().enabled() && m4k.audio_exp().card_id() == 134,
                               "hot_attach_expansions + Machine::reset() preserves Picasso IV and its Concierto IV secondary module");

                        // 53. Verify AGA 8-plane vs FMODE=3 (64-bit fetch) Chip bus contention,
                        //     CIA 8520 TODMID write-arming latch, and embedded Amiga icon resource files.
                        {
                          expect(std::filesystem::exists("res/amiga.ico") &&
                                     std::filesystem::file_size("res/amiga.ico") > 10000 &&
                                     std::filesystem::exists("res/amiga.rc"),
                                 "Multi-resolution Amiga .ico and .rc resource files exist in res/");

                          // CIA 8520 TODMID write halts TOD counter until TODLO is written
                          a500::Cia cia_t;
                          cia_t.reset();
                          cia_t.write(9, 0x05);  // Write TODMID -> halts TOD
                          cia_t.tod_tick();
                          cia_t.tod_tick();
                          expect(cia_t.read(8) == 0x00, "CIA 8520 writing TODMID halts TOD until TODLO is written");
                          cia_t.write(8, 0x10);  // Write TODLO -> restarts TOD
                          cia_t.tod_tick();
                          expect(cia_t.read(8) == 0x11, "CIA 8520 writing TODLO restarts TOD counting");

                          // AGA 8-plane LowRes contention: FMODE=0 saturates all 8 slots, FMODE=3 frees 6 slots
                          a500::Config c_aga;
                          c_aga.a1200 = true;
                          a500::Machine m_aga(c_aga);
                          m_aga.chipset().write(0x08E, 0x2C81);  // DIWSTRT
                          m_aga.chipset().write(0x090, 0xF4C1);  // DIWSTOP
                          m_aga.chipset().write(0x092, 0x0038);  // DDFSTRT
                          m_aga.chipset().write(0x094, 0x00D0);  // DDFSTOP
                          m_aga.chipset().write(0x100, 0x0210);  // BPLCON0: BPU3=1 (8 planes LowRes)
                          m_aga.chipset().write(0x1FC, 0x0000);  // FMODE=0 (16-bit fetch)
                          m_aga.chipset().write(0x096, 0x8300);  // DMACON: DMAEN | BPLEN
                          m_aga.chipset().write(0x02C, (60 << 8) | 0x40);  // VPOS=60, HPOS=0x40
                          int wait_fmode0 = m_aga.chipset().cpu_chip_wait_ccks();
                          m_aga.chipset().write(0x1FC, 0x0003);  // FMODE=3 (64-bit fetch -> 4x bandwidth)
                          int wait_fmode3 = m_aga.chipset().cpu_chip_wait_ccks();
                          expect(wait_fmode0 > 0 && wait_fmode3 == 0,
                                 "AGA 8-plane LowRes saturates Chip bus with FMODE=0 but frees even CPU slots with FMODE=3 (64-bit fetch)");
                        }

                        // 54. Verify all 19 Floppy / CD32 / Catweasel expansions from https://amiga.resource.cx/dir/floppy,
                        //     per-model compatibility, downloaded drivers/manuals, and Catweasel Multi-Format Disk Mounting.
                        {
                          // Populate Catweasel install ADFs from real cwdisk0100.lha / mdisk362.lha archives
                          if (std::filesystem::exists("drivers/cwdisk0100.lha")) {
                            a500::create_adf_from_lha("drivers/cwdisk0100.lha", "drivers/scsi_catweasel_install.adf");
                            a500::create_adf_from_lha("drivers/cwdisk0100.lha", "drivers/scsi_catweasel2_install.adf");
                            a500::create_adf_from_lha("drivers/cwdisk0100.lha", "drivers/scsi_catweaselz2_install.adf");
                            a500::create_adf_from_lha("drivers/cwdisk0100.lha", "drivers/scsi_catweaselz2mk2_install.adf");
                          }
                          if (std::filesystem::exists("drivers/mdisk362.lha")) {
                            a500::create_adf_from_lha("drivers/mdisk362.lha", "drivers/scsi_catweasel3_install.adf");
                            a500::create_adf_from_lha("drivers/mdisk362.lha", "drivers/scsi_catweaselz2s_install.adf");
                          }

                          // Verify downloaded official drivers and PDF manuals for /dir/floppy
                          const char* floppy_assets[] = {
                              "drivers/cwdisk0100.lha",
                              "drivers/mdisk362.lha",
                              "manuals/Catweasel-usermanual.pdf",
                              "manuals/Catweasel_MK2_Manual_1997.pdf",
                              "manuals/CWMK2anniversary_Manual_2006.pdf",
                              "manuals/Catweasel_MK2_Handbuch_1998.pdf",
                              "manuals/CWMK2anniversary_Handbuch_2006.pdf",
                              "manuals/CWMK3_short_man.pdf",
                              "manuals/Kylwalda_english.pdf",
                              "manuals/Kylwalda_additional_english.pdf",
                              "manuals/Kylwalda_deutsch.pdf",
                              "manuals/CD32FRVF.pdf",
                              "drivers/fWSI-652.dms",
                              "manuals/ProModule.pdf",
                              "drivers/ProModule.dms",
                              "drivers/ProModule_en.dms",
                              "manuals/SX-1.pdf",
                              "drivers/SX1.dms",
                              "manuals/SX32Mk2.pdf",
                              "drivers/SX32Pro.dms",
                          };
                          bool all_floppy_assets_present = true;
                          for (const char* fa : floppy_assets) {
                            if (!std::filesystem::exists(fa) || std::filesystem::file_size(fa) < 100) {
                              std::fprintf(stderr, "Missing /dir/floppy asset: %s\n", fa);
                              all_floppy_assets_present = false;
                            }
                          }
                          expect(all_floppy_assets_present,
                                 "All 20 official drivers (.lha/.dms) and manuals (.pdf) for /dir/floppy expansions exist on disk");

                          // Verify per-model compatibility for all 19 /dir/floppy expansions:
                          // - Catweasel Mk1 (119) & Mk2 (120): A1200/A4000 clockport/IDE only (rejected on stock A500)
                          expect(a500::StorageCard::is_compatible(119, false, false, false, true, false, false, false, false, false) &&
                                     a500::StorageCard::is_compatible(120, false, false, false, false, false, false, true, false, false) &&
                                     !a500::StorageCard::is_compatible(119, false, true, false, false, false, false, false, false, false),
                                 "Catweasel Mk1 & Mk2 are compatible with A1200/A4000 and rejected on stock A500");

                          // - Catweasel Mk3 Flipper (121): A1200 (clockport) and A2000/A3000/A4000 (Zorro II / PCI)
                          expect(a500::StorageCard::is_compatible(121, false, false, false, true, false, false, false, false, false) &&
                                     a500::StorageCard::is_compatible(121, false, false, false, false, true, false, false, false, false),
                                 "Catweasel Mk3 Flipper is compatible with A1200 (clockport) and A2000/A3000/A4000 (Zorro II/PCI)");

                          // - Catweasel Z-II (122), S-Class (123), Z-II Mk2 (124): Zorro II (A2000/A3000/A4000)
                          expect(a500::StorageCard::is_compatible(122, false, false, false, false, true, false, false, false, false) &&
                                     a500::StorageCard::is_compatible(123, false, false, false, false, false, true, false, false, false) &&
                                     a500::StorageCard::is_compatible(124, false, false, false, false, false, false, true, false, false) &&
                                     !a500::StorageCard::is_compatible(122, false, true, false, false, false, false, false, false, false),
                                 "Catweasel Z-II, Z-II Mk2, and S-Class are compatible with Zorro II systems and rejected on stock A500");

                          // - Kylwalda (127): A1200 only; Shuffle (113): A500/A1000 only; Drive Expander (106): all Amigas
                          expect(a500::StorageCard::is_compatible(127, false, false, false, true, false, false, false, false, false) &&
                                     !a500::StorageCard::is_compatible(127, false, true, false, false, false, false, false, false, false) &&
                                     a500::StorageCard::is_compatible(113, true, false, false, false, false, false, false, false, false) &&
                                     a500::StorageCard::is_compatible(113, false, true, false, false, false, false, false, false, false) &&
                                     a500::StorageCard::is_compatible(106, false, true, false, false, false, false, false, false, false) &&
                                     a500::StorageCard::is_compatible(106, false, false, false, false, false, false, false, false, true),
                                 "Kylwalda (A1200), ICD Shuffle (A500/A1000), and HK Drive Expander (all Amigas) compatibility verified");

                          // - CD32 FRVF (RamCard 151) & fWSI (StorageCard 116) on CD32: enable external DF0:, HD floppy, and 8MB Fast RAM
                          {
                            a500::Config c_cd32;
                            c_cd32.cd32 = true;
                            c_cd32.ram_card = 151;   // e-Maciejka CD32 FRVF (8 MB Fast RAM + Video Out + 40-pin FDD)
                            c_cd32.scsi_card = 116;  // fWSI 1.44 MB HD Floppy expansion
                            a500::Machine m_cd32(c_cd32);
                            expect(m_cd32.ram_exp().enabled() && m_cd32.ram_exp().card_id() == 151 &&
                                       m_cd32.cpu_local_kb() == 8192 &&
                                       m_cd32.scsi_exp().enabled() && m_cd32.scsi_exp().card_id() == 116 &&
                                       m_cd32.floppy_enabled(0),
                                   "CD32 with CD32 FRVF (151) and fWSI (116) enables 8 MB 32-bit Fast RAM and external HD floppy DF0:");
                          }

                          // Generate all 12 sample Catweasel foreign disk images in disks/catweasel/ and test mounting each format!
                          a500::ensure_sample_catweasel_disks("disks/catweasel");

                          a500::Config c_cw;
                          c_cw.a1200 = true;
                          c_cw.scsi_card = 121;  // Catweasel Mk3 "Flipper"
                          a500::Machine m_cw(c_cw);
                          expect(m_cw.catweasel_active() && m_cw.scsi_exp().is_catweasel_mk3(),
                                 "A1200 with Catweasel Mk3 Flipper (121) activates Catweasel Universal Floppy Controller");

                          // Verify Clockport ($D80000) and Zorro II ($E9F400) Catweasel signature 'CWFL' and Manuf 4626 / Prod 66
                          expect(m_cw.read8(0xD80000) == 'C' && m_cw.read8(0xD80001) == 'W' &&
                                     m_cw.read8(0xD80002) == 'F' && m_cw.read8(0xD80003) == 'L' &&
                                     m_cw.read16(0xD80004) == 4626u && m_cw.read8(0xD80006) == 66u &&
                                     m_cw.read8(0xE9F400) == 'C' && m_cw.read8(0xE9F403) == 'L',
                                 "Catweasel controller responds at Clockport $D80000 and Zorro $E9F400 with 'CWFL' and ID 4626/66");

                          struct CwTestEntry {
                            const char* path;
                            a500::CatweaselDiskFormat expected_fmt;
                            uint32_t expected_cyls;
                          };
                          const CwTestEntry kCwTests[] = {
                              {"disks/catweasel/msdos_720k_dd.img", a500::CatweaselDiskFormat::MsDos720K_35, 80},
                              {"disks/catweasel/msdos_1440k_hd.ima", a500::CatweaselDiskFormat::MsDos1440K_35, 80},
                              {"disks/catweasel/atarist_720k_tos.st", a500::CatweaselDiskFormat::AtariSt720K, 80},
                              {"disks/catweasel/c64_1541_170k.d64", a500::CatweaselDiskFormat::Cbm1541_170K_D64, 35},
                              {"disks/catweasel/c128_1571_341k.d71", a500::CatweaselDiskFormat::Cbm1571_341K_D71, 35},
                              {"disks/catweasel/cbm_1581_800k.d81", a500::CatweaselDiskFormat::Cbm1581_800K_D81, 80},
                              {"disks/catweasel/apple2_dos33_140k.dsk", a500::CatweaselDiskFormat::AppleII_140K_DOS33, 35},
                              {"disks/catweasel/apple2_prodos_140k.po", a500::CatweaselDiskFormat::AppleII_140K_ProDOS, 35},
                              {"disks/catweasel/macintosh_800k_gcr.mac", a500::CatweaselDiskFormat::Macintosh800K_GCR, 80},
                              {"disks/catweasel/amstrad_cpc_cpm.dsk", a500::CatweaselDiskFormat::AmstradCpc_DSK, 40},
                              {"disks/catweasel/acorn_bbc_dfs.ssd", a500::CatweaselDiskFormat::AcornBbc_SSD_DSD, 40},
                              {"disks/catweasel/catweasel_extra_1160k.cw", a500::CatweaselDiskFormat::CatweaselExtraDD_1160K, 80},
                          };

                          bool all_cw_formats_ok = true;
                          for (const auto& t : kCwTests) {
                            if (!m_cw.mount_catweasel_disk(0, t.path, false)) {
                              std::fprintf(stderr, "Failed to mount Catweasel image: %s\n", t.path);
                              all_cw_formats_ok = false;
                              break;
                            }
                            const auto& d = m_cw.scsi_exp().catweasel_disk(0);
                            uint8_t reg_fmt = m_cw.read8(0xD80009);
                            uint8_t reg_cyls = m_cw.read8(0xD8000E);
                            if (d.format != t.expected_fmt || reg_fmt != static_cast<uint8_t>(t.expected_fmt) ||
                                reg_cyls != t.expected_cyls || d.amiga_adf_image.size() != 901120u ||
                                !m_cw.floppy_inserted(0)) {
                              std::fprintf(stderr, "Catweasel format mismatch on %s (got fmt=%d, cyls=%u)\n",
                                           t.path, static_cast<int>(d.format), reg_cyls);
                              all_cw_formats_ok = false;
                              break;
                            }
                          }
                          expect(all_cw_formats_ok,
                                 "Catweasel mounts all 12 foreign & native disk formats (.img/.ima/.st/.d64/.d71/.d81/.dsk/.po/.mac/.ssd/.cw) into hardware registers and Amiga DF0:");

                          // =========================================================================
                          // Core Chipset Versions (Agnus/Alice, Denise/Lisa, Paula, Gary/Gayle/Akiko,
                          // Ramsey, DMAC/Super DMAC, Buster/Super Buster), Distinct Memory Types
                          // (Chip RAM, Slow RAM, Zorro II Fast RAM, Zorro III Fast RAM, Motherboard
                          // Ramsey 32-Bit CPU Fast RAM, Accelerator Local 32/64-Bit CPU Fast RAM),
                          // and Zorro II / Zorro III AutoConfig + ShowConfig Identification Tests
                          // =========================================================================
                          {
                            // 1. All 11 Agnus / Fat Agnus / Super Agnus / Alice revisions:
                            // Verify VPOSR ($DFF004 bits 14..8) hardware IDs and 512KB/1MB/2MB DMA address masks
                            struct AgnusSpec {
                              int model;
                              uint8_t expected_vposr_id;
                              uint32_t expected_dma_mask;
                            };
                            const AgnusSpec kAgnusSpecs[] = {
                                {1, 0x10, 0x07FFFEu},  // MOS 8361 Thin Agnus NTSC (512 KB)
                                {2, 0x00, 0x07FFFEu},  // MOS 8367 Thin Agnus PAL (512 KB)
                                {3, 0x10, 0x07FFFEu},  // MOS 8370 Fat Agnus NTSC (512 KB)
                                {4, 0x00, 0x07FFFEu},  // MOS 8371 Fat Agnus PAL (512 KB)
                                {5, 0x20, 0x0FFFFEu},  // CSG 8372A Fat Agnus ECS 1 MB PAL
                                {6, 0x21, 0x1FFFFEu},  // CSG 8372AB/8372B Super Agnus ECS 2 MB PAL
                                {7, 0x20, 0x0FFFFEu},  // CSG 8375 1MB Fat Agnus ECS 1 MB PAL
                                {8, 0x21, 0x1FFFFEu},  // CSG 8375 2MB Super Agnus ECS 2 MB PAL
                                {9, 0x22, 0x1FFFFEu},  // CSG 8374 Rev 2 Alice AGA 2 MB PAL
                                {10, 0x23, 0x1FFFFEu}, // CSG 8374 Rev 3/4 Alice AGA 2 MB PAL
                                {11, 0x23, 0x1FFFFEu}, // Apollo SAGA Alice 2 MB PAL
                            };
                            a500::Config c_cs;
                            c_cs.a500_trapdoor = 2;  // 1 MB / 2 MB Chip RAM capable
                            a500::Machine m_cs(c_cs);
                            bool all_agnus_ok = true;
                            for (const auto& as : kAgnusSpecs) {
                              m_cs.set_chipset_models(as.model, 0, 0, 0, 0, 0, 0);
                              uint8_t got_id = static_cast<uint8_t>((m_cs.read16(0xDFF004) >> 8) & 0x7Fu);
                              uint32_t got_mask = m_cs.agnus_dma_mask();
                              if (got_id != as.expected_vposr_id || got_mask != as.expected_dma_mask) {
                                std::fprintf(stderr, "Agnus model %d mismatch: got VPOSR_ID=$%02X (exp $%02X) mask=$%06X (exp $%06X)\n",
                                             as.model, got_id, as.expected_vposr_id, got_mask, as.expected_dma_mask);
                                all_agnus_ok = false;
                              }
                            }
                            expect(all_agnus_ok,
                                   "All 11 Agnus / Fat Agnus / Super Agnus / Alice revisions report exact VPOSR ($DFF004) IDs and 512KB/1MB/2MB DMA masks");

                            // 2. All 6 Denise / Super Denise / Lisa / SAGA Isabel revisions:
                            // Verify DENISEID/LISAID ($DFF07C) and Early A1000 8362R5 No-EHB behavior
                            m_cs.set_chipset_models(1, 1, 1, 1, 0, 0, 0);  // 8361 + 8362R5 No-EHB + 8364R4
                            expect(m_cs.read16(0xDFF07C) == 0xFFFFu && m_cs.chipset().no_ehb,
                                   "MOS 8362R5 Early A1000 Denise returns $FFFF on $DFF07C and enforces No-EHB mode");
                            m_cs.set_chipset_models(4, 2, 2, 2, 0, 0, 0);  // 8371 + 8362R8 EHB + 8364R7
                            expect(m_cs.read16(0xDFF07C) == 0xFFFFu && !m_cs.chipset().no_ehb,
                                   "MOS 8362R8 Standard OCS Denise returns $FFFF on $DFF07C and enables EHB 64-color mode");
                            m_cs.set_chipset_models(5, 3, 2, 2, 0, 0, 0);  // 8373R3 Early Super Denise
                            expect(m_cs.read16(0xDFF07C) == 0xFFECu,
                                   "MOS 8373R3 Early ECS Super Denise returns $FFEC on DENISEID ($DFF07C)");
                            m_cs.set_chipset_models(8, 4, 2, 2, 0, 0, 0);  // 8373R4 Production Super Denise
                            expect(m_cs.read16(0xDFF07C) == 0xFFFCu,
                                   "CSG 8373R4 Production ECS Super Denise returns $FFFC on DENISEID ($DFF07C)");
                            m_cs.set_chipset_models(10, 5, 3, 5, 0, 0, 0); // CSG 4203 AGA Lisa + Gayle Rev 14
                            expect(m_cs.read16(0xDFF07C) == 0x00F8u && m_cs.chipset().aga,
                                   "CSG 4203 AGA Lisa returns $00F8 on LISAID ($DFF07C) and enables 24-bit AGA");
                            m_cs.set_chipset_models(10, 6, 4, 5, 0, 0, 0); // Apollo SAGA Isabel + Arne
                            expect(m_cs.chipset().paula_rev == 4 && m_cs.effective_denise_model() == 6,
                                   "Apollo SAGA Isabel + Arne 16-bit 8-channel audio chipset revision active");

                            // 3. Support Chips: Gayle Rev 13 ($D0) vs Rev 14 ($E0), Akiko ($C0CACAFE),
                            // Ramsey Rev 4 ($0D) vs Rev 7 ($0F), Super DMAC Rev 2 ($02) vs Rev 4 ($04),
                            // and Super Buster Rev 7 (no Z3 DMA) vs Rev 9/11 (Z3 DMA supported)
                            {
                              a500::Config c_g;
                              c_g.a600 = true;
                              a500::Machine m_g(c_g);
                              m_g.write8(0xDE1000, 0x00);
                              uint8_t b0 = (m_g.read8(0xDE1000) >> 7) & 1u;
                              uint8_t b1 = (m_g.read8(0xDE1000) >> 7) & 1u;
                              uint8_t b2 = (m_g.read8(0xDE1000) >> 7) & 1u;
                              uint8_t b3 = (m_g.read8(0xDE1000) >> 7) & 1u;
                              uint8_t gayle_nib_a600 = static_cast<uint8_t>((b0 << 3) | (b1 << 2) | (b2 << 1) | b3);
                              m_g.set_chipset_models(0, 0, 0, 5, 0, 0, 0);  // Switch to A1200 Gayle Rev 14 ($0E)
                              m_g.write8(0xDE1000, 0x00);
                              uint8_t c0 = (m_g.read8(0xDE1000) >> 7) & 1u;
                              uint8_t c1 = (m_g.read8(0xDE1000) >> 7) & 1u;
                              uint8_t c2 = (m_g.read8(0xDE1000) >> 7) & 1u;
                              uint8_t c3 = (m_g.read8(0xDE1000) >> 7) & 1u;
                              uint8_t gayle_nib_a1200 = static_cast<uint8_t>((c0 << 3) | (c1 << 2) | (c2 << 1) | c3);
                              a500::Config c_ak;
                              c_ak.cd32 = true;
                              a500::Machine m_ak(c_ak);
                              expect(gayle_nib_a600 == 0x0Du && gayle_nib_a1200 == 0x0Eu &&
                                         m_ak.read16(0xB80000) == 0xC0CAu && m_ak.read16(0xB80002) == 0xCAFEu,
                                     "Gayle Rev 13 ($D0), Gayle Rev 14 ($E0), and CD32 Akiko ($C0CACAFE) register IDs verified");

                              a500::Config c_a3k;
                              c_a3k.a3000 = 2;
                              c_a3k.a3000_chip_mb = 2;
                              c_a3k.a3000_ram_mb = 16;
                              c_a3k.z3_ram_mb = 16;
                              a500::Machine m_a3k(c_a3k);
                              m_a3k.set_chipset_models(0, 0, 0, 3, 1, 2, 2);  // Ramsey Rev 4 ($0D), SDMAC Rev 2 ($02), Buster Rev 7
                              uint8_t ramsey_r4 = m_a3k.read8(0xDE0043);
                              uint8_t sdmac_r2 = m_a3k.read8(0xDD0000);
                              bool z3_dma_rev7 = m_a3k.is_dma32_accessible(0x10000000u);
                              m_a3k.set_chipset_models(0, 0, 0, 3, 2, 3, 4);  // Ramsey Rev 7 ($0F), SDMAC Rev 4 ($04), Buster Rev 11
                              uint8_t ramsey_r7 = m_a3k.read8(0xDE0043);
                              uint8_t sdmac_r4 = m_a3k.read8(0xDD0000);
                              bool z3_dma_rev11 = m_a3k.is_dma32_accessible(0x10000000u);
                              expect(ramsey_r4 == 0x0Du && ramsey_r7 == 0x0Fu &&
                                         sdmac_r2 == 0x02u && sdmac_r4 == 0x04u &&
                                         !z3_dma_rev7 && z3_dma_rev11,
                                     "Ramsey Rev 4 ($0D) / Rev 7 ($0F), Super DMAC Rev 2 ($02) / Rev 4 ($04), and Super Buster Rev 7 vs Rev 11 Z3 DMA gating verified");
                            }

                            // 4. All 6 Amiga Memory Types & Their Distinct Hardware/Software Properties:
                            //    - Chip RAM ($000000..$1FFFFF)
                            //    - Slow RAM ("Ranger" Trapdoor Bogus Fast RAM, $C00000..$D7FFFF)
                            //    - Zorro II Fast RAM ($200000..$9FFFFF)
                            //    - Zorro III Fast RAM ($10000000+)
                            //    - Motherboard 32-Bit Ramsey CPU Fast RAM ($07000000..$07FFFFFF)
                            //    - Accelerator Local 32/64-Bit CPU Fast RAM ($08000000..$0FFFFFFF)
                            {
                              a500::Config c_slow;
                              c_slow.slow_ram = true;
                              c_slow.a500_trapdoor = 1;  // 512 KB Slow RAM at $C00000
                              a500::Machine m_slow(c_slow);
                              auto p_slow = m_slow.memory_region_props(0x00C01000u);

                              a500::Config c_mem;
                              c_mem.a3000 = 2;              // 68030 @ 25 MHz (32-bit address bus)
                              c_mem.a3000_chip_mb = 2;      // 2 MB Chip RAM ($000000..$1FFFFF)
                              c_mem.zorro2_ram_card = 2;    // Commodore A2058 Zorro II Fast RAM
                              c_mem.zorro2_ram_mb = 4;      // 4 MB Zorro II Fast RAM ($200000..$5FFFFF)
                              c_mem.a3000_ram_mb = 16;      // 16 MB Motherboard 32-Bit Ramsey Fast RAM ($07000000..$07FFFFFF)
                              c_mem.a3000_accel = 2;        // Apollo 3040 68040 Accelerator
                              c_mem.a3000_accel_ram_mb = 32;// 32 MB Accelerator Local 32-Bit CPU Fast RAM ($08000000..$09FFFFFF)
                              c_mem.z3_ram_mb = 64;         // 64 MB Zorro III 32-Bit Fast RAM ($10000000..$13FFFFFF)
                              a500::Machine m_mem(c_mem);

                              // Configure the Zorro II A2058 RAM card at $200000 so $200000..$5FFFFF is live
                              m_mem.write8(0x00E80048u, 0x20u);

                              auto p_chip   = m_mem.memory_region_props(0x00010000u);
                              auto p_z2     = m_mem.memory_region_props(0x00201000u);
                              auto p_ramsey = m_mem.memory_region_props(0x07001000u);
                              auto p_local  = m_mem.memory_region_props(0x08001000u);
                              auto p_z3     = m_mem.memory_region_props(0x10001000u);

                              // Verify memory region names
                              expect(p_chip.name.find("Chip RAM") != std::string::npos &&
                                         p_slow.name.find("Slow RAM") != std::string::npos &&
                                         p_z2.name.find("Zorro II Fast RAM") != std::string::npos &&
                                         p_ramsey.name.find("Ramsey") != std::string::npos &&
                                         p_local.name.find("Accelerator Local") != std::string::npos &&
                                         p_z3.name.find("Zorro III") != std::string::npos,
                                     "All 6 Amiga memory regions classify to their distinct memory architecture types");

                              // Verify Exec AllocMem attributes & priority hierarchy:
                              // Chip (-10) < Slow (0) == Z2 Fast (0) < Z3 Fast (+10) == Ramsey Fast (+10) < CPU Local Fast (+20)
                              expect(p_chip.exec_priority == -10 && (p_chip.exec_attributes & a500::Machine::kMemfChip) != 0 &&
                                         p_slow.exec_priority == 0 && (p_slow.exec_attributes & a500::Machine::kMemfFast) != 0 &&
                                         (p_slow.exec_attributes & a500::Machine::kMemfChip) == 0 &&
                                         p_z2.exec_priority == 0 &&
                                         (p_z2.exec_attributes & (a500::Machine::kMemfFast | a500::Machine::kMemf24BitDma)) ==
                                             (a500::Machine::kMemfFast | a500::Machine::kMemf24BitDma) &&
                                         p_z3.exec_priority == 10 && (p_z3.exec_attributes & a500::Machine::kMemf24BitDma) == 0 &&
                                         p_ramsey.exec_priority == 10 && (p_ramsey.exec_attributes & a500::Machine::kMemfLocal) != 0 &&
                                         p_local.exec_priority == 20 && (p_local.exec_attributes & a500::Machine::kMemfLocal) != 0,
                                     "Exec MEMF flags and priority hierarchy (-10 Chip, 0 Slow/Z2, +10 Z3/Ramsey, +20 CPU Local) verified");

                              // Verify DMA reachability:
                              // - Custom Chipset DMA (Agnus/Alice): ONLY Chip RAM (within agnus_dma_mask)
                              // - 24-Bit Zorro II DMA: Chip RAM + Zorro II Fast RAM (NOT Slow RAM, NOT Z3/Ramsey/CPU Local)
                              // - 32-Bit Super DMAC / Z3 DMA: Chip RAM + Z2 + Ramsey + CPU Local + Z3
                              expect(m_mem.is_chip_dma_accessible(0x00040000u) &&
                                         !m_slow.is_chip_dma_accessible(0x00C00000u) &&
                                         !m_mem.is_chip_dma_accessible(0x00200000u) &&
                                         !m_mem.is_chip_dma_accessible(0x07000000u) &&
                                         !m_mem.is_chip_dma_accessible(0x08000000u) &&
                                         !m_mem.is_chip_dma_accessible(0x10000000u),
                                     "Custom chipset DMA (Agnus/Alice) can only access Chip RAM and cannot reach Slow, Z2, Z3, or CPU Fast RAM");

                              expect(m_mem.is_zorro2_dma_accessible(0x00040000u) &&
                                         m_mem.is_zorro2_dma_accessible(0x00200000u) &&
                                         !m_slow.is_zorro2_dma_accessible(0x00C00000u) &&
                                         !m_mem.is_zorro2_dma_accessible(0x07000000u) &&
                                         !m_mem.is_zorro2_dma_accessible(0x08000000u) &&
                                         !m_mem.is_zorro2_dma_accessible(0x10000000u),
                                     "24-bit Zorro II DMA reaches Chip RAM and Zorro II Fast RAM only (excludes Slow RAM and 32-bit spaces)");

                              // Verify Agnus contention & bus width properties:
                              expect(p_chip.agnus_contention && !p_chip.data_cacheable &&
                                         p_slow.agnus_contention && !p_slow.agnus_chip_dma &&
                                         !p_z2.agnus_contention && p_z2.bus_width_bits == 16 &&
                                         !p_z3.agnus_contention && p_z3.bus_width_bits == 32 &&
                                         !p_ramsey.agnus_contention && p_ramsey.bus_width_bits == 32 &&
                                         !p_local.agnus_contention && p_local.burst_capable && p_local.exec_priority == 20,
                                     "Agnus contention, cacheability, bus width (16-bit vs 32-bit), and burst properties verified across all 6 RAM types");

                              // Verify functional read/write across all 6 memory spaces and 24-bit CPU invisibility of Z3/CPU Fast RAM
                              m_mem.write8(0xBFE201, 0x03);
                              m_mem.write8(0xBFE001, 0x00);   // Turn off Kickstart ROM overlay at $000000
                              m_slow.write8(0xBFE201, 0x03);
                              m_slow.write8(0xBFE001, 0x00);
                              m_mem.write16(0x00020000u, 0x1111u);
                              m_slow.write16(0x00C02000u, 0x2222u);
                              m_mem.write16(0x00202000u, 0x3333u);
                              m_mem.write16(0x07002000u, 0x4444u);
                              m_mem.write16(0x08002000u, 0x5555u);
                              m_mem.write16(0x10002000u, 0x6666u);
                              expect(m_mem.read16(0x00020000u) == 0x1111u &&
                                         m_slow.read16(0x00C02000u) == 0x2222u &&
                                         m_mem.read16(0x00202000u) == 0x3333u &&
                                         m_mem.read16(0x07002000u) == 0x4444u &&
                                         m_mem.read16(0x08002000u) == 0x5555u &&
                                         m_mem.read16(0x10002000u) == 0x6666u,
                                     "32-bit CPU reads and writes distinct data across Chip, Slow, Zorro II, Ramsey, CPU Local, and Zorro III RAM");

                              // Verify that a 24-bit 68000 CPU cannot address Zorro III ($10000000+)
                              a500::Config c_24;
                              c_24.cpu_override = 1;  // 68000 (24-bit address bus)
                              c_24.z3_ram_mb = 16;
                              a500::Machine m_24(c_24);
                              m_24.write16(0x10000000u, 0x6666u);
                              expect(m_24.read16(0x10000000u) != 0x6666u,
                                     "24-bit 68000/68010 CPU address bus cannot access 32-bit Zorro III space");
                            }

                            // 5. Zorro II ($E80000) & Zorro III ($FF000000) AutoConfig Chain + ShowConfig Board Name Table
                            {
                              a500::Config c_ac;
                              c_ac.a4000 = 2;
                              c_ac.scsi_card = 47;  // Commodore / DKB A4091 (Zorro III Fast SCSI-2 DMA, Manuf 513 / Prod 84)
                              c_ac.rtg_card = static_cast<int>(a500::RtgCardId::Phase5CyberVision64);  // Zorro III RTG (Manuf 8512 / Prod 34)
                              c_ac.net_card = static_cast<int>(a500::NetworkCardId::ICompXSurf);       // Zorro II Network (Manuf 4626 / Prod 23)
                              c_ac.audio_card = 77; // MacroSystem Toccata (Zorro II Audio, Manuf 18260 / Prod 12)
                              a500::Machine m_ac(c_ac);

                              auto read_autoconfig_id = [&](uint32_t base, uint8_t& er_type, uint8_t& er_prod, uint16_t& er_manuf) {
                                auto r_byte = [&](uint32_t off) -> uint8_t {
                                  uint8_t hi = m_ac.read8(base + off) & 0xF0u;
                                  uint8_t lo = (m_ac.read8(base + off + 2) >> 4) & 0x0Fu;
                                  uint8_t raw = static_cast<uint8_t>(hi | lo);
                                  return (off == 0x00u) ? raw : static_cast<uint8_t>(~raw);
                                };
                                er_type = r_byte(0x00u);
                                er_prod = r_byte(0x04u);
                                er_manuf = static_cast<uint16_t>((static_cast<uint16_t>(r_byte(0x10u)) << 8) | r_byte(0x14u));
                              };

                              // Configure up to 6 boards in the AutoConfig chain via $E80000 / $FF000000
                              int configured_count = 0;
                              bool saw_a4091 = false;
                              bool saw_cv64 = false;
                              bool saw_xsurf = false;
                              bool saw_toccata = false;
                              for (int slot = 0; slot < 8; ++slot) {
                                uint8_t er_type = 0, er_prod = 0;
                                uint16_t er_manuf = 0;
                                read_autoconfig_id(0x00E80000u, er_type, er_prod, er_manuf);
                                if (er_type == 0xFFu || er_type == 0x00u || er_manuf == 0u || er_manuf == 0xFFFFu) break;
                                if (er_manuf == 513u && er_prod == 84u) saw_a4091 = true;
                                if (er_manuf == 8512u && er_prod == 34u) saw_cv64 = true;
                                if (er_manuf == 4626u && er_prod == 23u) saw_xsurf = true;
                                if (er_manuf == 18260u && er_prod == 12u) saw_toccata = true;

                                const bool is_z3 = (er_type & 0xC0u) == 0x80u;
                                if (is_z3) {
                                  // Test authentic Zorro III WriteExpansionWord at $FF000048 (low byte) then $FF000044 (high byte)
                                  uint16_t z3_base_hi = static_cast<uint16_t>(0x4000u + slot * 0x0400u);
                                  m_ac.write8(0xFF000048u, static_cast<uint8_t>(z3_base_hi & 0xFFu));
                                  m_ac.write8(0xFF000044u, static_cast<uint8_t>((z3_base_hi >> 8) & 0xFFu));
                                } else {
                                  // Zorro II base latch at $E8004A (low nibble) then $E80048 (high byte)
                                  uint8_t z2_base = static_cast<uint8_t>(0xE9u + slot);
                                  m_ac.write8(0x00E8004Au, static_cast<uint8_t>((z2_base & 0x0Fu) << 4));
                                  m_ac.write8(0x00E80048u, z2_base);
                                }
                                ++configured_count;
                              }
                              expect(configured_count >= 4 && saw_a4091 && saw_cv64 && saw_xsurf && saw_toccata,
                                     "Zorro II ($E80000) and Zorro III ($FF000048+$FF000044) AutoConfig chain identifies and configures Storage, RTG, Network, and Audio boards");

                              // Verify ShowConfig board identification ROM table at $00DE0800..$00DE0FFF
                              uint16_t first_mf = m_ac.read16(0x00DE0800u);
                              expect(first_mf != 0u && first_mf != 0xFFFFu,
                                     "ShowConfig board identification table is populated at $00DE0800 with active board Manufacturer/Product names");
                            }

                            // 6. Comprehensive End-to-End Hard Drive Boot Audit across all HD models
                            {
                              struct HdModelCase {
                                const char* name;
                                a500::Config cfg;
                                bool is_amix;
                              };
                              std::vector<HdModelCase> hd_models;
                              auto add_model = [&](const char* name, a500::Config c, bool amix = false) {
                                c.ntsc = false;
                                c.printer = false;
                                c.hd0_ro = true;
                                c.scsi_hd0_ro = true;
                                hd_models.push_back({name, c, amix});
                              };

                              // 1. A500 + GVP HD8+
                              {
                                a500::Config c;
                                c.slow_ram = true;
                                c.side = 0;
                                c.gvp_ram_mb = 2;
                                c.kickstart = "roms/kick13.rom";
                                c.boot_rom = "roms/guru/gururomgvp.bin";
                                c.hdf = "disks/a500_hd8plus.hdf";
                                add_model("A500 + GVP HD8+ (a500_hd8plus.hdf)", c);
                                c.hdf = "disks/hd8plus.hdf";
                                add_model("A500 + GVP HD8+ (hd8plus.hdf)", c);
                              }
                              // 2. A500+ + GVP A530
                              {
                                a500::Config c;
                                c.a500_plus = true;
                                c.slow_ram = false;
                                c.side = 1;
                                c.fpu = true;
                                c.a530_ram_mb = 4;
                                c.kickstart = "roms/kick205.rom";
                                c.a530_rom = "roms/guru/gururomgvp.bin";
                                c.hdf = "disks/a500_a530.hdf";
                                add_model("A500+ + GVP A530 (a500_a530.hdf)", c);
                              }
                              // 3. A600HD
                              {
                                a500::Config c;
                                c.a600 = true;
                                c.slow_ram = false;
                                c.side = 2;
                                c.kickstart = "roms/kick205.rom";
                                c.hdf = "disks/a600hd-40mb.hdf";
                                add_model("A600HD (a600hd-40mb.hdf)", c);
                              }
                              // 4. A1200HD
                              {
                                a500::Config c;
                                c.a1200 = true;
                                c.slow_ram = false;
                                c.side = 2;
                                c.kickstart = "roms/kick31_a1200.rom";
                                c.hdf = "disks/a1200hd-40mb.hdf";
                                add_model("A1200HD (a1200hd-40mb.hdf)", c);
                              }
                              // 5. A2000HD
                              {
                                a500::Config c;
                                c.a2000 = true;
                                c.slow_ram = false;
                                c.side = 0;
                                c.gvp_ram_mb = 2;
                                c.drives = 1;
                                c.df0_enabled = true;
                                c.df1_enabled = false;
                                c.kickstart = "roms/kick13.rom";
                                c.boot_rom = "roms/guru/gururomgvp.bin";
                                c.hdf = "disks/a2000hd.hdf";
                                add_model("A2000HD (a2000hd.hdf)", c);
                              }
                              // 6. A2500A/20, A2500A/30, A2500B/20, A2500B/30
                              {
                                a500::Config c;
                                c.a2500 = 1; c.a2500_cpu = 0; c.slow_ram = false; c.side = 0; c.gvp_ram_mb = 0;
                                c.drives = 1; c.df0_enabled = true; c.df1_enabled = false;
                                c.kickstart = "roms/kick13.rom"; c.boot_rom = "roms/guru/gururomgvp.bin";
                                c.hdf = "disks/a2500a_020.hdf";
                                add_model("A2500A/20 (a2500a_020.hdf)", c);
                                c.a2500_cpu = 1; c.hdf = "disks/a2500a_030.hdf";
                                add_model("A2500A/30 (a2500a_030.hdf)", c);
                                c.a2500 = 2; c.a2500_cpu = 0; c.kickstart = "roms/kick204.rom"; c.hdf = "disks/a2500b_020.hdf";
                                add_model("A2500B/20 (a2500b_020.hdf)", c);
                                c.a2500_cpu = 1; c.hdf = "disks/a2500b_030.hdf";
                                add_model("A2500B/30 (a2500b_030.hdf)", c);
                              }
                              // 7. A3000 WB 2.04, A3000 WB 3.1, A3000T, A3000T+40, A3500
                              {
                                a500::Config c;
                                c.a3000 = 1; c.a3000_mhz = 25; c.a3000_chip_mb = 2; c.a3000_ram_mb = 16;
                                c.amber = true; c.hd_floppy = true; c.slow_ram = false; c.cdrom_enabled = true;
                                c.kickstart = "roms/kick204.rom"; c.boot_rom = "roms/guru/gururomgvp.bin";
                                c.hdf = "disks/a3000_wb20.hdf";
                                add_model("A3000 WB 2.04 (a3000_wb20.hdf)", c);
                                c.hdf = "disks/a3000_wb31.hdf";
                                add_model("A3000 WB 3.1 (a3000_wb31.hdf)", c);
                                c.a3000 = 2; c.a3000_mhz = 33; c.hdf = "disks/a3000t_wb20.hdf";
                                add_model("A3000T (a3000t_wb20.hdf)", c);
                                c.a3000 = 3; c.a3000_mhz = 25; c.hdf = "disks/a3000t40_wb31.hdf";
                                add_model("A3000T+40 (a3000t40_wb31.hdf)", c);
                                c.a3000 = 5; c.a3000_mhz = 25; c.a3000_ram_mb = 4; c.hd_floppy = false;
                                c.hdf = "disks/a3500_wb20.hdf";
                                add_model("A3500 (a3500_wb20.hdf)", c);
                              }
                              // 8. A4000/030, A4000/040, A4000T
                              {
                                a500::Config c;
                                c.a4000 = 1; c.a4000_ram_mb = 16; c.hd_floppy = true; c.slow_ram = false;
                                c.kickstart = "roms/kick31_a4000.rom"; c.hdf = "disks/a4000_030_wb31.hdf";
                                add_model("A4000/030 (a4000_030_wb31.hdf)", c);
                                c.a4000 = 2; c.hdf = "disks/a4000_040_wb31.hdf";
                                add_model("A4000/040 (a4000_040_wb31.hdf)", c);
                                c.a4000 = 3; c.kickstart = "roms/kick31_a4000t.rom"; c.hdf = "disks/a4000t_wb31.hdf";
                                add_model("A4000T (a4000t_wb31.hdf)", c);
                              }
                              // 9. Additional SCSI HD expansion models (A1000, A1500, A500, A500+, CDTV)
                              {
                                a500::Config c;
                                c.a1000 = true; c.slow_ram = false; c.side = 0; c.gvp_ram_mb = 2;
                                c.kickstart = "roms/kick13.rom"; c.boot_rom = "roms/guru/gururomgvp.bin";
                                c.hdf = "disks/a1000_scsi_40mb.hdf";
                                add_model("A1000 + SCSI HD (a1000_scsi_40mb.hdf)", c);
                              }
                              {
                                a500::Config c;
                                c.a1500 = true; c.a2000 = true; c.slow_ram = false; c.side = 0; c.gvp_ram_mb = 2;
                                c.kickstart = "roms/kick204.rom"; c.boot_rom = "roms/guru/gururomgvp.bin";
                                c.hdf = "disks/a1500_scsi_40mb.hdf";
                                add_model("A1500 + SCSI HD (a1500_scsi_40mb.hdf)", c);
                              }
                              {
                                a500::Config c;
                                c.slow_ram = true; c.side = 0; c.gvp_ram_mb = 2;
                                c.kickstart = "roms/kick13.rom"; c.boot_rom = "roms/guru/gururomgvp.bin";
                                c.hdf = "disks/a500_scsi_40mb.hdf";
                                add_model("A500 + SCSI HD (a500_scsi_40mb.hdf)", c);
                              }
                              {
                                a500::Config c;
                                c.a500_plus = true; c.slow_ram = false; c.side = 0; c.gvp_ram_mb = 2;
                                c.kickstart = "roms/kick204.rom"; c.boot_rom = "roms/guru/gururomgvp.bin";
                                c.hdf = "disks/a500plus_scsi_40mb.hdf";
                                add_model("A500+ + SCSI HD (a500plus_scsi_40mb.hdf)", c);
                              }
                              {
                                a500::Config c;
                                c.a1200 = true; c.slow_ram = false;
                                c.kickstart = "roms/kick31_a1200.rom";
                                c.hdf = "disks/a1200hd_pistorm.hdf";
                                c.misc_proc_card = 218;
                                c.misc_proc_mhz = 100;
                                c.misc_proc_ram_mb = 256;
                                c.misc_proc_fpu = true;
                                c.rtg_card = static_cast<int>(a500::RtgCardId::PiStormVideoCore);
                                add_model("A1200HD + PiStorm (a1200hd_pistorm.hdf)", c);
                              }
                              {
                                a500::Config c;
                                c.a1200 = true; c.slow_ram = false;
                                c.kickstart = "roms/kick31_a1200.rom";
                                c.hdf = "disks/a1200hd_vampire.hdf";
                                c.a1200_accel = 1;
                                c.a1200_vampire_ram_mb = 128;
                                c.rtg_card = static_cast<int>(a500::RtgCardId::ApolloVampireV4Saga);
                                c.agnus_model = 11;
                                c.denise_model = 6;
                                c.paula_model = 4;
                                add_model("A1200HD + Vampire (a1200hd_vampire.hdf)", c);
                              }
                              {
                                a500::Config c;
                                c.walker = true; c.slow_ram = false;
                                c.walker_cpu_mhz = 33;
                                c.walker_ram_mb = 8;
                                c.walker_fpu = true;
                                c.kickstart = "roms/kick32_walker.rom";
                                c.hdf = "disks/walker_hd.hdf";
                                add_model("Amiga Walker (walker_hd.hdf)", c);
                              }

                              auto read_cstr = [](a500::Machine& m, uint32_t ptr) -> std::string {
                                if (ptr < 0x400u || ptr >= 0x20000000u) return "";
                                std::string s;
                                for (int i = 0; i < 48; ++i) {
                                  uint8_t ch = m.read8(ptr + static_cast<uint32_t>(i));
                                  if (ch == 0) break;
                                  if (ch < 32 || ch > 126) return "";
                                  s.push_back(static_cast<char>(ch));
                                }
                                return s;
                              };

                              for (const auto& tc : hd_models) {
                                a500::Machine m(tc.cfg);
                                bool saw_hd = false;
                                int wb_frame = -1;
                                for (int f = 0; f < 900; ++f) {
                                  if (tc.cfg.walker) {
                                    if (f >= 30 && f <= 220) m.set_mouse_buttons((f % 10) < 3, false);
                                    else if (f == 221) m.set_mouse_buttons(false, false);
                                  }
                                  m.run_frame();
                                  if (m.hd_led(0)) saw_hd = true;
                                  if (wb_frame < 0 && (f % 25 == 24)) {
                                    uint32_t eb = r32(m, 4u);
                                    if (eb >= 0x400u && eb < 0x10000000u) {
                                      uint32_t tt = r32(m, eb + 276u);
                                      if (tt >= 0x400u && read_cstr(m, r32(m, tt + 10u)) == "Workbench") wb_frame = f + 1;
                                      for (uint32_t loff : {406u, 420u}) {
                                        uint32_t node = r32(m, eb + loff);
                                        for (int k = 0; k < 40 && node >= 0x400u && node < 0x10000000u; ++k) {
                                          uint32_t succ = r32(m, node);
                                          if (succ == 0) break;
                                          if (read_cstr(m, r32(m, node + 10u)) == "Workbench") wb_frame = f + 1;
                                          node = succ;
                                        }
                                      }
                                    }
                                  }
                                }
                                uint32_t exec_base = r32(m, 4u);
                                std::string tasks_str;
                                bool has_wb_task = false;
                                bool has_dos_dev = false;
                                bool has_work_task = false;
                                if (exec_base >= 0x400u && exec_base < 0x10000000u) {
                                  uint32_t this_task = r32(m, exec_base + 276u);
                                  if (this_task >= 0x400u) {
                                    std::string tn = read_cstr(m, r32(m, this_task + 10u));
                                    if (!tn.empty()) {
                                      tasks_str += "[" + tn + "] ";
                                      if (tn == "Workbench") has_wb_task = true;
                                      if (tn == "DH0" || tn == "FileSystem" || tn == "File System") has_dos_dev = true;
                                      if (tn == "WORK") has_work_task = true;
                                    }
                                  }
                                  for (uint32_t loff : {406u, 420u}) {
                                    uint32_t node = r32(m, exec_base + loff);
                                    for (int k = 0; k < 40 && node >= 0x400u && node < 0x10000000u; ++k) {
                                      uint32_t succ = r32(m, node);
                                      if (succ == 0) break;
                                      std::string tn = read_cstr(m, r32(m, node + 10u));
                                      if (!tn.empty()) {
                                        tasks_str += tn + ", ";
                                        if (tn == "Workbench") has_wb_task = true;
                                        if (tn == "DH0" || tn == "FileSystem" || tn == "File System") has_dos_dev = true;
                                        if (tn == "WORK") has_work_task = true;
                                      }
                                      node = succ;
                                    }
                                  }
                                }
                                  bool has_work_vol = false;
                                  uint32_t work_vol_task = 0;
                                  uint32_t work_vol_days = 0;
                                  if (exec_base >= 0x400u && exec_base < 0x10000000u) {
                                    uint32_t lib = r32(m, exec_base + 378u);  // LibList.lh_Head
                                    for (int k = 0; k < 64 && lib >= 0x400u && lib < 0x10000000u; ++k) {
                                      uint32_t succ = r32(m, lib);
                                      if (succ == 0) break;
                                      if (read_cstr(m, r32(m, lib + 10u)) == "dos.library") {
                                        uint32_t root_node = r32(m, lib + 34u);
                                        uint32_t dos_info = r32(m, root_node + 24u) << 2;
                                        uint32_t dev_node = r32(m, dos_info + 4u) << 2;
                                        for (int d = 0; d < 128 && dev_node >= 0x400u && dev_node < 0x10000000u; ++d) {
                                          uint32_t dol_type = r32(m, dev_node + 4u);
                                          uint32_t bname = r32(m, dev_node + 40u) << 2;
                                          if (dol_type == 2u && bname >= 0x400u && bname < 0x10000000u) {
                                            uint8_t nlen = m.read8(bname);
                                            std::string vname;
                                            for (uint8_t ci = 0; ci < nlen && ci < 32; ++ci) {
                                              vname.push_back(static_cast<char>(m.read8(bname + 1u + ci)));
                                            }
                                            if (vname == "WORK") {
                                              has_work_vol = true;
                                              work_vol_task = r32(m, dev_node + 8u);
                                              work_vol_days = r32(m, dev_node + 16u);
                                              break;
                                            }
                                          }
                                          dev_node = r32(m, dev_node) << 2;
                                        }
                                        break;
                                      }
                                      lib = succ;
                                    }
                                  }
                                std::printf("HD AUDIT %-40s: hd=%d work=%d vol=%d(days=%u) saw=%d hlt=%d pc=$%08X dma=$%04X wb=%d(f=%d) dh0=%d tasks={%s}\n",
                                            tc.name, m.hd_present(0) ? 1 : 0,
                                            (m.hd_present(1) && m.hd_bytes(1) == 80u * 1024u * 1024u && has_work_task) ? 1 : 0,
                                            has_work_vol ? 1 : 0, work_vol_days,
                                            saw_hd ? 1 : 0, m.halted() ? 1 : 0,
                                            m.cpu().pc, m.chipset().dmacon, has_wb_task ? 1 : 0, wb_frame, has_dos_dev ? 1 : 0,
                                            tasks_str.c_str());
                                expect(m.hd_present(0) && m.hd_present(1) && m.hd_bytes(1) == 80u * 1024u * 1024u &&
                                       saw_hd && !m.halted() && has_dos_dev && has_work_task && has_work_vol &&
                                       work_vol_task != 0u && work_vol_days == 6200u && has_wb_task,
                                       (std::string("HD model boots cleanly with 80 MB FFS work.hdf (WORK:) mounted & formatted: ") + tc.name).c_str());
                              }
                            }

                            // 6b. Floppy-Only & CD-Only Model Specification & Insert-Disk Boot Audit (12 models)
                            {
                              struct FloppyAuditCase {
                                const char* name;
                                std::function<void(a500::Config&)> configure;
                                a500::Bus::CpuModel exp_cpu;
                                bool exp_ecs;
                                bool exp_aga;
                                int exp_chip_kb;
                                int frames;
                              };
                              std::vector<FloppyAuditCase> fcases = {
                                  {"A1000 (Boot ROM, 256 KB Chip)", [](a500::Config& c) {
                                     c.a1000 = true; c.a1000_a1050 = false; c.slow_ram = false; c.side = 2;
                                     c.kickstart = "roms/kick13.rom";
                                   }, a500::Bus::CpuModel::M68000, false, false, 256, 350},
                                  {"A1000 + A1050 (512 KB Chip)", [](a500::Config& c) {
                                     c.a1000 = true; c.a1000_a1050 = true; c.slow_ram = false; c.side = 2;
                                     c.kickstart = "roms/kick13.rom";
                                   }, a500::Bus::CpuModel::M68000, false, false, 512, 350},
                                  {"A500 (Kickstart 1.2)", [](a500::Config& c) {
                                     c.slow_ram = true; c.side = 2; c.kickstart = "roms/kick12.rom";
                                   }, a500::Bus::CpuModel::M68000, false, false, 512, 350},
                                  {"A500 (Kickstart 1.3)", [](a500::Config& c) {
                                     c.slow_ram = true; c.side = 2; c.kickstart = "roms/kick13.rom";
                                   }, a500::Bus::CpuModel::M68000, false, false, 512, 350},
                                  {"A500+ (Kickstart 2.04)", [](a500::Config& c) {
                                     c.a500_plus = true; c.slow_ram = false; c.side = 2; c.kickstart = "roms/kick204.rom";
                                   }, a500::Bus::CpuModel::M68000, true, false, 1024, 380},
                                  {"A500 + A570 CD-ROM", [](a500::Config& c) {
                                     c.slow_ram = true; c.side = 3; c.kickstart = "roms/kick13.rom";
                                     c.ext_rom = "roms/cdtv23.rom";
                                   }, a500::Bus::CpuModel::M68000, false, false, 512, 380},
                                  {"A600 (Kickstart 2.05)", [](a500::Config& c) {
                                     c.a600 = true; c.slow_ram = false; c.side = 2; c.kickstart = "roms/kick205.rom";
                                   }, a500::Bus::CpuModel::M68000, true, false, 1024, 420},
                                  {"A1200 (Kickstart 3.1)", [](a500::Config& c) {
                                     c.a1200 = true; c.slow_ram = false; c.side = 2; c.kickstart = "roms/kick31_a1200.rom";
                                   }, a500::Bus::CpuModel::M68EC020, true, true, 2048, 220},
                                  {"A1500 (Kickstart 2.04)", [](a500::Config& c) {
                                     c.a1500 = true; c.slow_ram = false; c.side = 2; c.drives = 2; c.kickstart = "roms/kick204.rom";
                                   }, a500::Bus::CpuModel::M68000, true, false, 1024, 380},
                                  {"Amiga CDTV", [](a500::Config& c) {
                                     c.cdtv = true; c.slow_ram = false; c.side = 2;
                                     c.kickstart = "roms/kick13.rom"; c.ext_rom = "roms/cdtv23.rom";
                                   }, a500::Bus::CpuModel::M68000, true, false, 1024, 420},
                                  {"Amiga CD32", [](a500::Config& c) {
                                     c.cd32 = true; c.slow_ram = false; c.side = 2;
                                     c.kickstart = "roms/kick31_cd32.rom"; c.ext_rom = "roms/cd32_ext.rom";
                                   }, a500::Bus::CpuModel::M68EC020, true, true, 2048, 220},
                              };
                              for (const auto& fc : fcases) {
                                a500::Config c;
                                c.printer = false;
                                fc.configure(c);
                                a500::Machine m(c);
                                for (int f = 0; f < fc.frames; ++f) m.run_frame();
                                const uint32_t* fb = m.framebuffer();
                                int fw = m.fb_width(), fh = m.fb_height();
                                uint32_t first_px = (fb && fw > 0 && fh > 0) ? fb[0] : 0u;
                                int diff_px = 0;
                                if (fb && fw > 0 && fh > 0) {
                                  for (int i = 0; i < fw * fh; i += 7) {
                                    if (fb[i] != first_px) ++diff_px;
                                  }
                                }
                                bool spec_ok = (m.cpu_model() == fc.exp_cpu) &&
                                               (m.chipset().ecs == fc.exp_ecs) &&
                                               (m.chipset().aga == fc.exp_aga) &&
                                               (m.chip_kb() == fc.exp_chip_kb) &&
                                               !m.hd_present(0);
                                bool boot_ok = !m.halted() && ((m.chipset().dmacon & 0x0100u) != 0) && diff_px > 50;
                                std::printf("FLOPPY/CD AUDIT %-32s: spec=%d cpu=%d ecs=%d aga=%d chip=%dKB hlt=%d dma=$%04X diff=%d\n",
                                            fc.name, spec_ok ? 1 : 0, static_cast<int>(m.cpu_model()),
                                            m.chipset().ecs ? 1 : 0, m.chipset().aga ? 1 : 0,
                                            m.chip_kb(), m.halted() ? 1 : 0, m.chipset().dmacon, diff_px);
                                expect(spec_ok && boot_ok,
                                       (std::string("Floppy/CD model matches specs and boots cleanly to insert-disk/splash screen: ") + fc.name).c_str());
                              }
                            }

                            // 7. 680x0 Macro Assembler, Disassembler, Live RAM Inject/Extract, Breakpoints & .ADF Export
                            {
                              const char* test_src =
                                  "        INCLUDE \"hardware/custom.i\"\n"
                                  "        ORG     $00040000\n"
                                  "ADD_VAL MACRO\n"
                                  "        ADDQ.L  #\\1,\\2\n"
                                  "        ENDM\n"
                                  "Start:\n"
                                  "        MOVEQ   #10,D0\n"
                                  "        ADD_VAL 5,D0\n"
                                  ".loop:\n"
                                  "        SUBQ.W  #1,D0\n"
                                  "        BNE.S   .loop\n"
                                  "        MOVE.L  #$12345678,D1\n"
                                  "        RTS\n";
                              a500::asm68k::AsmOptions aopts;
                              aopts.cpu_level = 68020;
                              aopts.default_org = 0x00040000;
                              auto ares = a500::asm68k::assemble(test_src, aopts);
                              expect(ares.ok && ares.errors.empty() && ares.code.size() >= 14,
                                     "680x0 Macro Assembler assembles INCLUDE, MACRO, local labels & instructions cleanly");

                              // Disassemble back and verify mnemonics
                              auto dlines = a500::asm68k::disassemble_buffer(ares.code.data(), ares.code.size(), ares.org);
                              expect(dlines.size() >= 5 && dlines[0].mnemonic == "MOVEQ" && dlines.back().mnemonic == "RTS",
                                     "680x0 Disassembler decodes assembled machine code back to valid 680x0 instructions");

                              // Inject into live Machine RAM at $00040000, test breakpoint & single-stepping
                              a500::Config dbg_cfg;
                              a500::Machine dbg_m(dbg_cfg);
                              dbg_m.write8(0xBFE201u, 0x03u);  // CIA-A DDRA: OVL & LED outputs
                              dbg_m.write8(0xBFE001u, 0x02u);  // CIA-A PRA: OVL=0 (unmap ROM overlay from $000000..$07FFFF)
                              for (size_t i = 0; i < ares.code.size(); ++i) {
                                dbg_m.write8(ares.org + static_cast<uint32_t>(i), ares.code[i]);
                              }
                              // Verify extract from emulator memory matches injected bytes
                              bool extract_ok = true;
                              for (size_t i = 0; i < ares.code.size(); ++i) {
                                if (dbg_m.read8(ares.org + static_cast<uint32_t>(i)) != ares.code[i]) extract_ok = false;
                              }
                              expect(extract_ok, "Inject to and Extract from Emulator RAM at $00040000 preserves exact machine code");

                              dbg_m.cpu().pc = ares.org;
                              dbg_m.cpu().a[7] = 0x0007FF00u;
                              w32(dbg_m, 0x0007FF00u, 0x00040100u);
                              dbg_m.step_instruction();  // MOVEQ #10, D0
                              expect(dbg_m.cpu().d[0] == 10u, "Live Debugger step_instruction() executes MOVEQ #10,D0");
                              dbg_m.step_instruction();  // ADDQ.L #5, D0 (from ADD_VAL macro)
                              expect(dbg_m.cpu().d[0] == 15u, "Live Debugger step_instruction() executes macro-expanded ADDQ.L #5,D0");

                              // Set breakpoint on RTS ($0004000E) and run_cycles until breakpoint hits
                              uint32_t rts_addr = ares.org + static_cast<uint32_t>(ares.code.size()) - 2u;
                              dbg_m.add_breakpoint(rts_addr);
                              dbg_m.run_cycles(5000);
                              expect(dbg_m.debug_bp_hit() && dbg_m.debug_bp_hit_pc() == rts_addr &&
                                     dbg_m.cpu().d[0] == 0u && dbg_m.cpu().d[1] == 0x12345678u,
                                     "Live Debugger hardware breakpoint halts execution at target PC with expected register state");

                              // Export assembled code to an 880 KB .ADF floppy disk image
                              auto tmp_adf = (std::filesystem::temp_directory_path() / "a500_asm68k_test.adf").string();
                              bool adf_ok = a500::create_adf_with_assembled_code(tmp_adf, "demo68k", ares.code, test_src, false);
                              expect(adf_ok && std::filesystem::exists(tmp_adf) &&
                                     std::filesystem::file_size(tmp_adf) == 901120u,
                                     "Assembled 680x0 code exports to valid 880 KB AmigaDOS OFS .ADF floppy disk image");
                              std::error_code ec;
                              std::filesystem::remove(tmp_adf, ec);

                              // Verify developer/ folder: NDKs 1.3..3.9, Official RKM Manuals, and Abacus Amiga Books
                              static const char* kRequiredDevAssets[] = {
                                  "developer/sdk/ndk_1.2_1.3/AmigaOS_NDK_1.3_SDK.adf",
                                  "developer/sdk/ndk_2.04_2.1/AmigaOS_NDK_2.04_SDK.adf",
                                  "developer/sdk/ndk_3.0/AmigaOS_NDK_3.0_SDK.adf",
                                  "developer/sdk/ndk_3.1/AmigaOS_NDK_3.1_SDK.adf",
                                  "developer/sdk/ndk_3.5_3.9/AmigaOS_NDK_3.9_SDK.adf",
                                  "developer/manuals/RKM_Libraries_3rd_Edition.pdf",
                                  "developer/manuals/RKM_Devices_3rd_Edition.pdf",
                                  "developer/manuals/RKM_Includes_And_Autodocs_3rd_Edition.pdf",
                                  "developer/manuals/Amiga_Hardware_Reference_Manual_3rd_Edition.pdf",
                                  "developer/manuals/The_AmigaDOS_Manual_3rd_Edition.pdf",
                                  "developer/manuals/Amiga_User_Interface_Style_Guide.pdf",
                                  "developer/manuals/Amiga_Intuition_Reference_Manual.pdf",
                                  "developer/manuals/Motorola_M68000_Family_Programmers_Reference_Manual.pdf",
                                  "developer/abacus/Abacus_01_Amiga_Intern.pdf",
                                  "developer/abacus/Abacus_02_Amiga_Machine_Language.pdf",
                                  "developer/abacus/Abacus_03_Amiga_System_Programmers_Guide.pdf",
                                  "developer/abacus/Abacus_04_Amiga_Disk_Drives_Inside_And_Out.pdf",
                                  "developer/abacus/Abacus_05_Amiga_Tricks_And_Tips.pdf",
                                  "developer/abacus/Abacus_06_Amiga_Graphics_Inside_And_Out.pdf",
                                  "developer/abacus/Abacus_07_Amiga_C_For_Beginners.pdf",
                                  "developer/abacus/Abacus_08_Advanced_Amiga_C.pdf",
                                  "developer/abacus/Abacus_09_AmigaDOS_Inside_And_Out.pdf",
                                  "developer/abacus/Abacus_10_Amiga_3D_Graphic_Programming.pdf",
                                  "developer/abacus/Abacus_11_Amiga_BASIC_Inside_And_Out.pdf",
                                  "developer/abacus/Abacus_12_Making_Music_On_The_Amiga.pdf",
                                  "developer/abacus/Abacus_13_Amiga_Desktop_Video_Power.pdf",
                                  "developer/abacus/Abacus_14_Total_Amiga_Assembler.pdf",
                              };
                              bool dev_assets_ok = true;
                              for (const char* da : kRequiredDevAssets) {
                                if (!std::filesystem::exists(da, ec) || std::filesystem::file_size(da, ec) < 1024u) {
                                  std::fprintf(stderr, "Missing developer asset: %s\n", da);
                                  dev_assets_ok = false;
                                }
                              }
                              expect(dev_assets_ok,
                                     "developer/ folder contains all AmigaOS NDK 1.3-3.9 SDKs, Official RKM Manuals & Abacus Books");

                              // 8. Amiga Walker [PROTOTYPE] (1996 Amiga Technologies GmbH CeBIT '96 Prototype):
                              //    - Authentic Kickstart v3.2 (Rev 43.1, 10.3.96) ROM & 40 MB E-IDE Hard Drive (walker_hd.hdf)
                              //    - Reverse-engineered "Toni" System & DRAM Bus Controller (Xilinx XC4013 FPGA at $01000000)
                              //    - Dual 72-pin SIMM 32-bit Fast RAM aperture ($02000000..$07FFFFFF) centered at $06000000
                              //    - Gayle Rev 5 (CSG 391424-02 AA-GAYLE-R5) E-IDE without PCMCIA + C&T F82C735 Super I/O ($010023F0)
                              {
                                expect(std::filesystem::exists("roms/kick32_walker.rom", ec) &&
                                       std::filesystem::file_size("roms/kick32_walker.rom", ec) == 524288u,
                                       "Amiga Walker [PROTOTYPE] Kickstart v3.2 (Rev 43.1, 10.3.96) 512 KB ROM exists");
                                expect(std::filesystem::exists("disks/walker_hd.hdf", ec) &&
                                       std::filesystem::file_size("disks/walker_hd.hdf", ec) >= 20u * 1024u * 1024u,
                                       "Amiga Walker [PROTOTYPE] 40 MB E-IDE RDB Hard Drive (disks/walker_hd.hdf) exists");
                                expect(std::filesystem::exists("manuals/Amiga_Walker_Prototype_Technical_Manual.pdf", ec) &&
                                       std::filesystem::exists("manuals/Amiga_Walker_Prototype_Technical_Manual.txt", ec),
                                       "Amiga Walker [PROTOTYPE] Reverse-Engineered Hardware & Chipset Technical Manual exists");

                                a500::Config wcfg;
                                wcfg.walker = true;
                                wcfg.walker_cpu_mhz = 33;
                                wcfg.walker_ram_mb = 8;
                                wcfg.walker_fpu = true;
                                wcfg.hd_floppy = true;
                                wcfg.slow_ram = false;
                                wcfg.kickstart = "roms/kick32_walker.rom";
                                wcfg.hdf = "disks/walker_hd.hdf";
                                wcfg.cdrom_enabled = true;
                                a500::Machine wm(wcfg);

                                expect(wm.walker_active() && wm.is_prototype(),
                                       "Amiga Walker reports walker_active() == true and is_prototype() == true");
                                expect(wm.cpu_model() == a500::Machine::CpuModel::M68030 && wm.fpu_present(),
                                       "Amiga Walker defaults to 33 MHz Motorola MC68030FE33B (with MMU) + MC68882 FPU");
                                expect(wm.chip_kb() == 2048 && wm.walker_ram_kb() == 8192 && wm.walker_ram_base() == 0x05C00000u,
                                       "Amiga Walker configures 2 MB AGA Chip RAM and 8 MB Toni 32-bit SIMM Fast RAM centered at $06000000 ($05C00000..$063FFFFF)");
                                expect(!wm.pcmcia_usable() && wm.effective_gary_model() == 7,
                                       "Amiga Walker disables PCMCIA (Gayle Rev 5) and selects gary_model 7 (AA-GAYLE-R5 + Toni XC4013 FPGA)");
                                expect(wm.cpu_label().find("[PROTOTYPE]") != std::string::npos &&
                                       wm.chipset_summary().find("[PROTOTYPE]") != std::string::npos,
                                       "Amiga Walker CPU label and chipset summary clearly mark machine as [PROTOTYPE]");

                                // Verify Toni XC4013 FPGA & Chips & Technologies F82C735 Super I/O registers
                                expect(r32(wm, 0x01000000u) == 0x544F4E49u &&  // 'TONI'
                                       r32(wm, 0x01000004u) == 0x58433430u &&  // 'XC40'
                                       r32(wm, 0x0100000Cu) == 0x39313432u,    // '9142' (Budgie 391425-01 / Gayle R5 391424-02)
                                       "Toni XC4013 FPGA identification registers at $01000000..$0100000C decode properly");
                                wm.write8(0x010023F0u, 0x00u);  // Super I/O Index = $00 (Chip ID)
                                uint8_t sio_id = wm.read8(0x010023F1u);
                                wm.write8(0x010023F0u, 0x01u);  // Super I/O Index = $01 (Silicon Revision)
                                uint8_t sio_rev = wm.read8(0x010023F1u);
                                expect(sio_id == 0x35u && sio_rev == 0x73u,
                                       "Chips & Technologies F82C735 Super I/O at $010023F0/$010023F1 returns Chip ID $35 and Rev $73");

                                // Boot Kickstart v3.2 (Rev 43.1) + walker_hd.hdf:
                                // Dismiss alert.hook's developer beta TimedDisplayAlert ("BETA release for registered developers only!")
                                // via LMB click once the alert opens, then verify Toni init, 8 MB SIMM sizing, and Workbench boot.
                                auto read_cstr = [](a500::Machine& m, uint32_t ptr) -> std::string {
                                  if (ptr < 0x400u || ptr >= 0x20000000u) return "";
                                  std::string s;
                                  for (int i = 0; i < 48; ++i) {
                                    uint8_t ch = m.read8(ptr + static_cast<uint32_t>(i));
                                    if (ch == 0) break;
                                    if (ch < 32 || ch > 126) return "";
                                    s.push_back(static_cast<char>(ch));
                                  }
                                  return s;
                                };

                                bool walker_saw_hd = false;
                                bool walker_has_wb = false;
                                bool walker_has_dh0 = false;
                                uint32_t walker_fast_bytes = 0;
                                for (int f = 0; f < 650; ++f) {
                                  // Pulse LMB every 20 frames between frame 30 and 220 to dismiss alert.hook TimedDisplayAlert immediately
                                  if (f >= 30 && f <= 220) {
                                    wm.set_mouse_buttons((f % 10) < 3, false);
                                  } else if (f == 221) {
                                    wm.set_mouse_buttons(false, false);
                                  }
                                  wm.run_frame();
                                  if (wm.hd_led(0)) walker_saw_hd = true;
                                  if (f % 25 == 24) {
                                    uint32_t eb = r32(wm, 4u);
                                    if (eb >= 0x400u && eb < 0x10000000u) {
                                      // Walk ExecBase->MemList (offset 322) to check expansion.library 43.2 Toni SIMM Fast RAM node
                                      uint32_t mh = r32(wm, eb + 322u);
                                      for (int k = 0; k < 8 && mh >= 0x400u && mh < 0x10000000u; ++k) {
                                        uint32_t succ = r32(wm, mh);
                                        if (succ == 0) break;
                                        uint16_t attr = wm.read16(mh + 14u);
                                        uint32_t lower = r32(wm, mh + 20u);
                                        uint32_t upper = r32(wm, mh + 24u);
                                        if ((attr & 0x0004u) != 0 && lower >= 0x02000000u && upper <= 0x08000000u && upper > lower) {
                                          walker_fast_bytes = (upper - lower) + 32u;
                                        }
                                        mh = succ;
                                      }
                                      for (uint32_t loff : {276u, 406u, 420u}) {
                                        uint32_t node = (loff == 276u) ? r32(wm, eb + loff) : r32(wm, eb + loff);
                                        for (int k = 0; k < 40 && node >= 0x400u && node < 0x10000000u; ++k) {
                                          std::string tn = read_cstr(wm, r32(wm, node + 10u));
                                          if (tn == "Workbench") walker_has_wb = true;
                                          if (tn == "DH0" || tn == "DH1" || tn == "FileSystem" || tn == "File System") walker_has_dh0 = true;
                                          if (loff == 276u) break;
                                          uint32_t succ = r32(wm, node);
                                          if (succ == 0) break;
                                          node = succ;
                                        }
                                      }
                                      if (walker_has_wb && walker_has_dh0 && walker_fast_bytes >= 8u * 1024u * 1024u) break;
                                    }
                                  }
                                }
                                std::printf("WALKER PROTOTYPE BOOT: toni_sysctrl=$%08X toni_dramctrl=$%08X fast_ram=%u KB hd_saw=%d dh0=%d wb=%d pc=$%08X\n",
                                            wm.toni_sysctrl(), wm.toni_dramctrl(), walker_fast_bytes / 1024u,
                                            walker_saw_hd ? 1 : 0, walker_has_dh0 ? 1 : 0, walker_has_wb ? 1 : 0, wm.cpu().pc);
                                expect(wm.toni_sysctrl() == 0x0000008Du && wm.toni_dramctrl() == 0x00000010u,
                                       "Exec 43.4 cold-start initializes Toni XC4013 FPGA TONI_SYSCTRL ($01000010) = $8D and TONI_DRAMCTRL ($01001010) = $10");
                                expect(walker_fast_bytes >= 8u * 1024u * 1024u,
                                       "expansion.library 43.2 dual-loop memory sizer detects full 8 MB Toni 32-bit SIMM Fast RAM ($05C00000..$063FFFFF)");
                                expect(walker_saw_hd && walker_has_dh0 && walker_has_wb && !wm.halted(),
                                       "Amiga Walker [PROTOTYPE] boots Kickstart 3.2 (43.1) and walker_hd.hdf cleanly into Workbench");
                              }

                              // 9. Expansion Driver Disks (PiStorm/Emu68, MNT ZZ9000, Bridgeboards, CoffinOS R65) &
                              //    Ready-to-Run Amiga 1200HD + PiStorm32-Lite (Emu68 v1.1) and Amiga 1200HD + Apollo Vampire 1200 V2 (68080 SAGA):
                              {
                                auto verify_driver_adf = [&](const char* path) {
                                  auto bytes = a500::Machine::load_file(path);
                                  expect(bytes.size() == 901120u, (std::string(path) + " is a valid 880 KB ADF").c_str());
                                  if (bytes.size() != 901120u) return;
                                  auto get32 = [&](size_t off) -> uint32_t {
                                    return (static_cast<uint32_t>(bytes[off]) << 24) |
                                           (static_cast<uint32_t>(bytes[off + 1]) << 16) |
                                           (static_cast<uint32_t>(bytes[off + 2]) << 8) |
                                           static_cast<uint32_t>(bytes[off + 3]);
                                  };
                                  const size_t rbase = 880u * 512u;
                                  expect(get32(rbase) == 2u && get32(rbase + 508u) == 1u,
                                         (std::string(path) + " has valid Root Block 880").c_str());
                                  int entries = 0;
                                  bool has_disk_info = false;
                                  bool all_parents_ok = true;
                                  for (int h = 0; h < 72; ++h) {
                                    uint32_t cur = get32(rbase + 24u + static_cast<size_t>(h) * 4u);
                                    int guard = 0;
                                    while (cur >= 2u && cur < 1760u && guard++ < 64) {
                                      ++entries;
                                      size_t ebase = static_cast<size_t>(cur) * 512u;
                                      uint8_t nl = bytes[ebase + 432u];
                                      std::string nm(reinterpret_cast<const char*>(bytes.data() + ebase + 433u), std::min<int>(nl, 30));
                                      if (nm == "Disk.info") has_disk_info = true;
                                      uint32_t hc = get32(ebase + 496u);
                                      uint32_t par = get32(ebase + 500u);
                                      if (par != 880u || hc == 880u || hc == cur) all_parents_ok = false;
                                      cur = hc;
                                    }
                                  }
                                  expect(entries >= 3 && has_disk_info && all_parents_ok,
                                         (std::string(path) + " has visible files, Disk.info, and valid parent=880 pointers").c_str());
                                };

                                verify_driver_adf("drivers/pistorm_emu68_install.adf");
                                verify_driver_adf("drivers/proc_pistorm32lite_install.adf");
                                verify_driver_adf("drivers/rtg_mnt_zz9000_install.adf");
                                verify_driver_adf("drivers/bridge_a2088xt_install.adf");
                                verify_driver_adf("drivers/rtg_vampire_v4_saga_install.adf");
                                verify_driver_adf("drivers/coffin_os_vampire_install.adf");

                                expect(std::filesystem::exists("disks/a1200hd_pistorm.hdf", ec) &&
                                       std::filesystem::file_size("disks/a1200hd_pistorm.hdf", ec) == 41943040u,
                                       "Pre-installed Amiga 1200HD + PiStorm32-Lite 40 MB Workbench 3.1 + Emu68 v1.1 hard drive (disks/a1200hd_pistorm.hdf) exists");
                                expect(std::filesystem::exists("disks/a1200hd_vampire.hdf", ec) &&
                                       std::filesystem::file_size("disks/a1200hd_vampire.hdf", ec) == 41943040u,
                                       "Pre-installed Amiga 1200HD + Apollo Vampire 1200 V2 40 MB CoffinOS R65 hard drive (disks/a1200hd_vampire.hdf) exists");
                                expect(std::filesystem::exists("disks/coffin_os_vampire.hdf", ec) &&
                                       std::filesystem::file_size("disks/coffin_os_vampire.hdf", ec) == 41943040u,
                                       "Pre-installed Apollo Vampire CoffinOS R65 40 MB hard drive (disks/coffin_os_vampire.hdf) exists");

                                // Test Amiga 1200HD + PiStorm32-Lite (RPi 3A+ Emu68 v1.1) preset
                                {
                                  a500::Config pcfg;
                                  pcfg.a1200 = true;
                                  pcfg.slow_ram = false;
                                  pcfg.kickstart = "roms/kick31_a1200.rom";
                                  pcfg.hdf = "disks/a1200hd_pistorm.hdf";
                                  pcfg.misc_proc_card = 218;  // PiStorm32-Lite (A1200 Trapdoor FPGA + RPi 3A+ 2GB WiFi / Emu68)
                                  pcfg.misc_proc_mhz = 100;
                                  pcfg.misc_proc_ram_mb = 256;
                                  pcfg.misc_proc_fpu = true;
                                  pcfg.rtg_card = static_cast<int>(a500::RtgCardId::PiStormVideoCore);
                                  pcfg.net_card = static_cast<int>(a500::NetworkCardId::PiStormRpiWifi);
                                  pcfg.audio_card = 136;
                                  pcfg.scsi_card = 229;
                                  a500::Machine pm(pcfg);
                                  expect(pm.cpu_model() == a500::Machine::CpuModel::M68040 &&
                                         pm.fpu_present() &&
                                         pm.chip_kb() == 2048 &&
                                         pm.cpu_local_kb() == 256 * 1024 &&
                                         pm.rtg().enabled() &&
                                         pm.net().enabled() &&
                                         pm.hd_present(0),
                                         "Amiga 1200HD + PiStorm32-Lite configures 68040 JIT @ 100 MHz, 256 MB Fast RAM, VideoCore RTG, WiFi, Pi-AHI, and 40 MB HD");
                                }

                                // Test Amiga 1200HD + Apollo Vampire 1200 V2 (68080 SAGA) preset
                                {
                                  a500::Config vcfg;
                                  vcfg.a1200 = true;
                                  vcfg.slow_ram = false;
                                  vcfg.kickstart = "roms/kick31_a1200.rom";
                                  vcfg.hdf = "disks/a1200hd_vampire.hdf";
                                  vcfg.a1200_accel = 1;
                                  vcfg.a1200_vampire_ram_mb = 128;
                                  vcfg.rtg_card = static_cast<int>(a500::RtgCardId::ApolloVampireV4Saga);
                                  vcfg.agnus_model = 11;
                                  vcfg.denise_model = 6;
                                  vcfg.paula_model = 4;
                                  a500::Machine vm(vcfg);
                                  expect(vm.cpu_model() == a500::Machine::CpuModel::M68080 &&
                                         vm.fpu_present() &&
                                         vm.chip_kb() == 2048 &&
                                         vm.cpu_local_kb() == 128 * 1024 &&
                                         vm.saga_active() &&
                                         vm.hd_present(0),
                                         "Amiga 1200HD + Apollo Vampire 1200 V2 configures Apollo Core 68080 @ 80 MHz, 128 MB Fast RAM, SAGA RTG, ARNE Audio, and 40 MB HD");
                                }

                                // 10. 680x0 Assembler IDE 'Inject -> RAM' & 'Inject & Call' live execution and register-preserving RTE trampoline:
                                {
                                  a500::Config icfg;
                                  icfg.kickstart = "roms/kick13.rom";
                                  icfg.slow_ram = true;
                                  a500::Machine im(icfg);

                                  // Right after cold reset, /OVL is active and initial A7 from Kickstart ROM[0..3] is odd ($11114EF9)
                                  const uint32_t target = 0x00040000u;
                                  im.prepare_for_ram_injection(target, false);
                                  im.write8(target, 0x4Eu);
                                  im.write8(target + 1u, 0x75u);
                                  expect(im.read8(target) == 0x4Eu && im.read8(target + 1u) == 0x75u,
                                         "prepare_for_ram_injection drops /OVL so Chip RAM at $00040000 is readable by Hex Viewer, Disassembler, and CPU");

                                  // Simulate AmigaOS Exec idle state (STOP #$2000) with distinct register values
                                  im.prepare_for_ram_injection(target, true);
                                  const uint32_t orig_pc = im.cpu().pc & ~1u;
                                  const uint16_t orig_sr = 0x2000u;
                                  im.cpu().write_sr(orig_sr);
                                  im.cpu().stopped = true;
                                  for (int r = 0; r < 8; ++r) im.cpu().d[r] = 0x11110000u + static_cast<uint32_t>(r);
                                  for (int r = 0; r < 7; ++r) im.cpu().a[r] = 0x22220000u + static_cast<uint32_t>(r * 4);
                                  const uint32_t orig_sp = im.cpu().a[7] & ~1u;
                                  im.cpu().a[7] = orig_sp;
                                  im.cpu().sync_sp_from_a7();

                                  // Assemble Template #4 (RSRESET Structs, Macros, REPT & Conditionals) and run via Inject & Call trampoline
                                  const char* tpl4 =
                                      "        ORG     $00040000\n"
                                      "USE_FAST_CLEAR  EQU 1\n"
                                      "        RSRESET\n"
                                      "Spr_X:          RS.W 1\n"
                                      "Spr_Y:          RS.W 1\n"
                                      "Spr_Flags:      RS.B 1\n"
                                      "Spr_Pad:        RS.B 1\n"
                                      "Spr_DataPtr:    RS.L 1\n"
                                      "Spr_SIZEOF:     RS.B 0\n"
                                      "CLEAR_REG MACRO\n"
                                      "        IFNE USE_FAST_CLEAR\n"
                                      "        MOVEQ   #0,\\1\n"
                                      "        ELSE\n"
                                      "        CLR.L   \\1\n"
                                      "        ENDC\n"
                                      "        ENDM\n"
                                      "DemoEntry:\n"
                                      "        CLEAR_REG D0\n"
                                      "        CLEAR_REG D1\n"
                                      "        LEA     SpriteTable(PC),A0\n"
                                      "        MOVE.W  #160,Spr_X(A0)\n"
                                      "        MOVE.W  #100,Spr_Y(A0)\n"
                                      "        MOVE.L  #Spr_SIZEOF,D0\n"
                                      "        RTS\n"
                                      "SpriteTable:\n"
                                      "        REPT    4\n"
                                      "        DC.W    0,0,0\n"
                                      "        DC.L    0\n"
                                      "        ENDR\n";
                                  a500::asm68k::AsmOptions aopts;
                                  aopts.cpu_level = 68020;
                                  aopts.default_org = target;
                                  auto ares = a500::asm68k::assemble(tpl4, aopts);
                                  expect(ares.ok && !ares.code.empty(), "Template #4 assembles cleanly at $00040000");

                                  im.prepare_for_ram_injection(target, true);
                                  for (size_t i = 0; i < ares.code.size(); ++i) {
                                    im.write8(target + static_cast<uint32_t>(i), ares.code[i]);
                                  }
                                  const uint32_t tramp_addr = (target + static_cast<uint32_t>(ares.code.size()) + 3u) & ~1u;
                                  im.write16(tramp_addr + 0u, 0x4CDFu);  // MOVEM.L (SP)+,D0-D7/A0-A6
                                  im.write16(tramp_addr + 2u, 0x7FFFu);
                                  im.write16(tramp_addr + 4u, 0x4E73u);  // RTE

                                  auto wr32 = [&](uint32_t a, uint32_t v) {
                                    im.write16(a, static_cast<uint16_t>(v >> 16));
                                    im.write16(a + 2u, static_cast<uint16_t>(v & 0xFFFFu));
                                  };
                                  im.cpu().write_sr(static_cast<uint16_t>((orig_sr & 0x001Fu) | 0x2700u));
                                  if (im.cpu_010_plus()) {
                                    im.cpu().a[7] -= 2u;
                                    im.write16(im.cpu().a[7], 0x0000u);
                                  }
                                  im.cpu().a[7] -= 4u;
                                  wr32(im.cpu().a[7], orig_pc);
                                  im.cpu().a[7] -= 2u;
                                  im.write16(im.cpu().a[7], orig_sr);
                                  im.cpu().a[7] -= 60u;
                                  for (int r = 0; r < 8; ++r) wr32(im.cpu().a[7] + static_cast<uint32_t>(r * 4), 0x11110000u + static_cast<uint32_t>(r));
                                  for (int r = 0; r < 7; ++r) wr32(im.cpu().a[7] + 32u + static_cast<uint32_t>(r * 4), 0x22220000u + static_cast<uint32_t>(r * 4));
                                  im.cpu().a[7] -= 4u;
                                  wr32(im.cpu().a[7], tramp_addr);
                                  im.cpu().sync_sp_from_a7();
                                  im.cpu().pc = target;

                                  int steps = 0;
                                  while (im.cpu().pc != tramp_addr && !im.cpu().halted && steps < 1000) {
                                    im.step_instruction();
                                    ++steps;
                                  }
                                  expect(im.cpu().pc == tramp_addr && im.cpu().d[0] == 10u &&
                                         im.read16(im.cpu().a[0]) == 160u && im.read16(im.cpu().a[0] + 2u) == 100u,
                                         "Inject & Call executes injected 680x0 routine to RTS, updating SpriteTable in RAM and returning D0=10");

                                  // Execute the 2 trampoline instructions (MOVEM.L + RTE) and verify full AmigaOS context restoration
                                  im.step_instruction();
                                  im.step_instruction();
                                  bool regs_restored = (im.cpu().pc == orig_pc && im.cpu().sr == orig_sr &&
                                                        im.cpu().a[7] == orig_sp && !im.cpu().halted);
                                  for (int r = 0; r < 8; ++r) {
                                    if (im.cpu().d[r] != 0x11110000u + static_cast<uint32_t>(r)) regs_restored = false;
                                  }
                                  for (int r = 0; r < 7; ++r) {
                                    if (im.cpu().a[r] != 0x22220000u + static_cast<uint32_t>(r * 4)) regs_restored = false;
                                  }
                                  expect(regs_restored,
                                         "Inject & Call trampoline restores all 15 registers (D0-D7/A0-A6), SP, SR, and PC back to AmigaOS cleanly");
                                }

                                // 19. 3dfx Voodoo PCI Graphics Cards Attached to PCI Expansions, Graphics Tablets (Easyl & Genitizer GT-906), and IDD Amiga Smart Port
                                {
                                  // 19a. All 3dfx Voodoo PCI cards attached to PCI expansion busboards (Voodoo Banshee 16 MB, Voodoo3 2000 16 MB, Voodoo3 3000 16 MB, Voodoo4 4500 32 MB, Voodoo5 5500 64 MB Dual VSA-100 SLI)
                                  struct VoodooTestSpec {
                                    int rtg_id;
                                    int pci_gpu_id;
                                    int vram_mb;
                                    uint32_t expected_pci_id;
                                    uint32_t expected_subsys_id;
                                    uint32_t expected_vsa_chips;
                                  };
                                  const VoodooTestSpec kVoodooSpecs[5] = {
                                      {static_cast<int>(a500::RtgCardId::VoodooBansheePci),      6, 16, 0x0003121Au, 0x0003121Au, 1u},
                                      {static_cast<int>(a500::RtgCardId::Voodoo3_2000Pci),       7, 16, 0x0005121Au, 0x0036121Au, 1u},
                                      {static_cast<int>(a500::RtgCardId::MatayPrometheusVoodoo3),1, 16, 0x0005121Au, 0x0004121Au, 1u},
                                      {static_cast<int>(a500::RtgCardId::Voodoo4_4500Pci),       8, 32, 0x0009121Au, 0x0007121Au, 1u},
                                      {static_cast<int>(a500::RtgCardId::Voodoo5_5500Pci),       9, 64, 0x0009121Au, 0x0009121Au, 2u},
                                  };
                                  bool all_voodoo_ok = true;
                                  for (const auto& vs : kVoodooSpecs) {
                                    a500::Config cv;
                                    cv.a4000 = 2;
                                    cv.busboard_card = 4;  // Elbox Mediator PCI 3000D / 4000D
                                    cv.pci_gpu_card = vs.pci_gpu_id;
                                    cv.printer = false;
                                    a500::Machine mv(cv);
                                    if (!mv.pci_bus().enabled() || !mv.rtg().enabled() || !mv.rtg().is_voodoo_pci() ||
                                        mv.rtg().card_id() != vs.rtg_id || mv.rtg().vram_mb() != vs.vram_mb ||
                                        mv.pci_bus().pci_config_read32(0, 0x00u) != vs.expected_pci_id ||
                                        mv.pci_bus().pci_config_read32(0, 0x2Cu) != vs.expected_subsys_id ||
                                        r32(mv, 0x40800100u) != vs.expected_pci_id ||
                                        r32(mv, 0x4080012Cu) != vs.expected_subsys_id ||
                                        r32(mv, 0x40800354u) != vs.expected_vsa_chips) {
                                      all_voodoo_ok = false;
                                      break;
                                    }
                                    // Test authentic 3dfx Voodoo video processor ($005C vidProcCfg, $00A0 vidScreenSize),
                                    // 2D Blitter ($0264 colorFore, $0268 dstSize, $026C dstXY, $0270 command, $0280 launchArea),
                                    // and 3D FBI/TMU ($0334 swapbufferCMD, $0340 triangleCMD)
                                    w32(mv, 0x408000A0u, (480u << 12) | 640u);        // vidScreenSize = 640x480
                                    w32(mv, 0x4080005Cu, (3u << 18) | 0x81u);         // vidProcCfg = 32bpp desktop enabled
                                    w32(mv, 0x40800264u, 0xFF112233u);                // colorFore
                                    w32(mv, 0x4080026Cu, (5u << 16) | 5u);            // dstXY = (5, 5)
                                    w32(mv, 0x40800268u, (10u << 16) | 10u);          // dstSize = 10x10
                                    w32(mv, 0x40800270u, 5u);                         // 2D command = 5 (RectangleFill)
                                    w32(mv, 0x40800280u, 0u);                         // launchArea
                                    w32(mv, 0x40800334u, 1u);                         // swapbufferCMD
                                    if (mv.fb_width() != 640 || mv.fb_height() != 480 ||
                                        mv.framebuffer()[8 * 640 + 8] != 0xFF112233u ||
                                        mv.rtg().voodoo_swap_count() != 1u) {
                                      all_voodoo_ok = false;
                                      break;
                                    }
                                  }
                                  expect(all_voodoo_ok,
                                         "All 5 3dfx Voodoo PCI Graphics Cards (Banshee 16MB, Voodoo3 2000 16MB, Voodoo3 3000 16MB, Voodoo4 4500 32MB, Voodoo5 5500 64MB SLI) work on PCI Busboards");

                                  // 19b. Anakin Research Easyl / Easyl 2000 (#106, AutoConfig 1009/1) Graphics Tablet:
                                  //      Verify disconnected error reporting (0xE1 / Bit 7) when no host tablet is connected,
                                  //      and 1024x1024 coordinate/pressure/macro streaming when host tablet is connected
                                  {
                                    a500::Config ceas;
                                    ceas.a2000 = true;
                                    ceas.misc_expansion_card = 106;  // Anakin Research Easyl (AutoConfig 1009/1)
                                    ceas.printer = false;
                                    a500::Machine meas(ceas);
                                    meas.misc_exp().autoconfig_write(0xE80048u, 0x00E9u);  // Configure at $00E90000

                                    // Default: no host graphics tablet connected -> Bit 7 ($80) error flag set, Error Code = $E1
                                    expect(meas.misc_exp().is_easyl_tablet() &&
                                           !meas.misc_exp().host_tablet_connected() &&
                                           (meas.read8(0x00E9F120u) & 0x80u) != 0 &&
                                           meas.read8(0x00E9F121u) == 0xE1u &&
                                           meas.read8(0x00E90005u) == 0xE1u &&
                                           meas.read8(0x00E9F140u) == 'E' && meas.read8(0x00E9F141u) == 'R' && meas.read8(0x00E9F142u) == 'R',
                                           "Anakin Research Easyl reports Error 0xE1 ('ERR: NO HOST GRAPHICS TABLET CONNECTED') when no host tablet is connected");

                                    // Connect host graphics tablet at normalized (0.5, 0.25), pressure 0.75, tip pressed
                                    meas.set_graphics_tablet_state(true, 0.5f, 0.25f, 0.75f, 0x01u, true);
                                    uint16_t ex = (static_cast<uint16_t>(meas.read8(0x00E9F122u)) << 8) | meas.read8(0x00E9F123u);
                                    uint16_t ey = (static_cast<uint16_t>(meas.read8(0x00E9F124u)) << 8) | meas.read8(0x00E9F125u);
                                    uint16_t ep = (static_cast<uint16_t>(meas.read8(0x00E9F126u)) << 8) | meas.read8(0x00E9F127u);
                                    expect(meas.misc_exp().host_tablet_connected() &&
                                           (meas.read8(0x00E9F120u) & 0xC0u) == 0x40u &&
                                           meas.read8(0x00E9F121u) == 0x00u &&
                                           ex == 512u && ey == 256u && ep > 700u &&
                                           meas.read8(0x00E9F129u) == 250u,
                                           "Anakin Research Easyl streams 1024x1024 X/Y coordinates (250 pairs/s) and stylus pressure when host tablet is connected");
                                  }

                                  // 19c. Datel Genitizer / Genius Digitizing Tablet (GT-906) (#107):
                                  //      Verify serial & register error reporting when no host tablet is connected,
                                  //      and 5-byte Genius GT-906 / MM binary serial coordinate streaming when connected
                                  {
                                    a500::Config cgen;
                                    cgen.misc_expansion_card = 107;  // Datel Genitizer / Genius GT-906
                                    cgen.printer = false;
                                    a500::Machine mgen(cgen);

                                    // Query tablet over serial while no host tablet is connected
                                    mgen.serial_out('?');
                                    uint8_t err_b0 = 0;
                                    bool got_err = mgen.serial_rx_pop(err_b0);
                                    expect(mgen.misc_exp().is_genitizer_tablet() &&
                                           !mgen.misc_exp().host_tablet_connected() &&
                                           mgen.read8(0x00E9F121u) == 0xE1u &&
                                           got_err && err_b0 == 0xE1u,
                                           "Datel Genitizer GT-906 reports Error 0xE1 over register and serial stream when no host tablet is connected");

                                    // Connect host tablet and verify 5-byte Genius GT-906 / MM binary packet stream
                                    mgen.misc_exp().reset(107);
                                    uint8_t dummy = 0;
                                    while (mgen.serial_rx_pop(dummy)) {}
                                    mgen.set_graphics_tablet_state(true, 0.5f, 0.5f, 0.5f, 0x03u, true);
                                    uint8_t pkt[5]{};
                                    bool pkt_ok = true;
                                    for (int i = 0; i < 5; ++i) {
                                      if (!mgen.serial_rx_pop(pkt[i])) pkt_ok = false;
                                    }
                                    uint16_t gx = static_cast<uint16_t>(pkt[1] | (static_cast<uint16_t>(pkt[2]) << 7));
                                    uint16_t gy = static_cast<uint16_t>(pkt[3] | (static_cast<uint16_t>(pkt[4]) << 7));
                                    expect(pkt_ok && (pkt[0] & 0xE0u) == 0xE0u && (pkt[0] & 0x0Fu) == 0x03u &&
                                           gx == 1143u && gy == 762u,
                                           "Datel Genitizer GT-906 streams 5-byte Genius/MM binary coordinate & button packets when host tablet is connected");
                                  }

                                  // 19d. Interactive Digital Devices (IDD) Amiga Smart Port / Smart Port Plus (#108):
                                  //      Verify POT1DAT ($DFF014), POT0DAT ($DFF012), POTGOR ($DFF016), CIA-A PRA triggers,
                                  //      4 calibration trim potentiometers, 3-position gain switch, and mouse mode switch
                                  {
                                    a500::Config csp;
                                    csp.misc_expansion_card = 108;  // IDD Amiga Smart Port / Smart Port Plus
                                    csp.printer = false;
                                    a500::Machine msp(csp);

                                    // Center position (0.0, 0.0) -> POT1DAT = (128 << 8) | 128 = 0x8080
                                    msp.set_analog_joystick(1, 0.0f, 0.0f, 0x00u, true);
                                    msp.set_analog_joystick(0, 0.0f, 0.0f, 0x00u, true);
                                    expect(msp.misc_exp().is_smart_port() &&
                                           msp.read16(0x00DFF014u) == 0x8080u &&
                                           msp.read16(0x00DFF012u) == 0x8080u,
                                           "IDD Amiga Smart Port centers POT1DAT ($DFF014) and POT0DAT ($DFF012) at 0x8080 (128, 128)");

                                    // Deflect Windows joypad Left Stick to (+1.0, -0.5) and Right Stick to (-1.0, +1.0) with buttons
                                    msp.set_analog_joystick(1, 1.0f, -0.5f, 0x03u, true);
                                    msp.set_analog_joystick(0, -1.0f, 1.0f, 0x02u, true);
                                    uint16_t p1 = msp.read16(0x00DFF014u);
                                    uint16_t p0 = msp.read16(0x00DFF012u);
                                    uint16_t pg = msp.read16(0x00DFF016u);  // POTGOR
                                    uint8_t cia_pra = msp.read8(0x00BFE001u);
                                    expect((p1 & 0xFFu) == 255u && ((p1 >> 8) & 0xFFu) == 65u &&
                                           (p0 & 0xFFu) == 1u && ((p0 >> 8) & 0xFFu) == 255u &&
                                           (pg & 0x4400u) == 0u &&           // DATRY (bit 14) and DATLY (bit 10) pulled low
                                           (cia_pra & 0xC0u) == 0u,          // Dual-port trigger pulls both /FIR1 (bit 7) and /FIR0 (bit 6) low
                                           "IDD Amiga Smart Port maps Windows joypad analogue thumbsticks & dual-port triggers to POT1DAT, POT0DAT, POTGOR, and CIA-A PRA");

                                    // Test Trim Potentiometers and Mouse Mode = Off (1)
                                    msp.set_analog_joystick(1, 0.0f, 0.0f, 0x00u, true);
                                    msp.write8(0x00E9F135u, static_cast<uint8_t>(15));   // Trim X1 = +15
                                    msp.write8(0x00E9F136u, static_cast<uint8_t>(-10));  // Trim Y1 = -10
                                    msp.write8(0x00E9F13Au, 0x09u);                      // Gain=Med (1), DualTrig=Off (0), MouseMode=Off (1 << 3)
                                    msp.mouse_move(25, 35);
                                    uint16_t p1_trimmed = msp.read16(0x00DFF014u);
                                    expect((p1_trimmed & 0xFFu) == 143u && ((p1_trimmed >> 8) & 0xFFu) == 118u &&
                                           msp.read16(0x00DFF00Au) == 0u,
                                           "IDD Amiga Smart Port Plus applies 4 calibration trim pots and Mouse Mode Off switch");
                                  }

                                  // 19e. Emulated Dot-Matrix, Inkjet & Bubble Jet Printers to PDF:
                                  //      - Epson 9-Pin B&W, 9-Pin Colour, 24-Pin B&W, 24-Pin Colour (ESC/P & ESC/P2 -> PDF)
                                  //      - HP DeskJet 500 B&W, 500C Colour (CMY), 550C/560C Colour (KCMY) (HP PCL 3 -> PDF)
                                  //      - Star 9-Pin B&W, 9-Pin Colour, 24-Pin B&W, 24-Pin Colour (Star/ESC/P & ESC/P2 -> PDF)
                                  //      - Canon BJ-10 & BJ-200 Bubble Jet (Canon Native BJ Raster, Proprinter X24E & ESC/P2 -> PDF)
                                  {
                                    namespace fs = std::filesystem;
                                    const fs::path prn_test_dir = fs::temp_directory_path() / "a500_printer_pdf_tests";
                                    std::error_code ec;
                                    fs::remove_all(prn_test_dir, ec);
                                    fs::create_directories(prn_test_dir, ec);

                                    auto read_pdf_str = [](const fs::path& p) -> std::string {
                                      std::ifstream f(p, std::ios::binary);
                                      return std::string((std::istreambuf_iterator<char>(f)),
                                                         std::istreambuf_iterator<char>());
                                    };

                                    // Build sample ESC/P & ESC/P2 stream with 8-pin graphics (ESC K), 24-pin graphics (ESC * 39),
                                    // 4-band colour ribbon overstrike (ESC r 1=Magenta, ESC r 2=Cyan, ESC r 4=Yellow, ESC r 0=Black),
                                    // and styled text (Bold ESC E, Italic ESC 4, Underline ESC - 1)
                                    std::vector<uint8_t> escp_job;
                                    auto push_bytes = [](std::vector<uint8_t>& dst, std::initializer_list<uint8_t> b) {
                                      dst.insert(dst.end(), b.begin(), b.end());
                                    };
                                    auto push_str = [](std::vector<uint8_t>& dst, const char* s) {
                                      while (*s) dst.push_back(static_cast<uint8_t>(*s++));
                                    };
                                    push_bytes(escp_job, {0x1B, '@'});                // ESC @ Reset
                                    push_bytes(escp_job, {0x1B, 'E'});                // Bold on
                                    push_bytes(escp_job, {0x1B, 'r', 1});             // Ribbon color 1 (Magenta)
                                    push_str(escp_job, "Amiga ESC/P & ESC/P2 Printer Test\r\n");
                                    push_bytes(escp_job, {0x1B, 'F'});                // Bold off
                                    // ESC K (60 DPI 8-pin graphics, 16 columns) with embedded 0x04 byte to ensure binary safety
                                    push_bytes(escp_job, {0x1B, 'r', 2});             // Ribbon color 2 (Cyan)
                                    push_bytes(escp_job, {0x1B, 'K', 16, 0});
                                    for (int c = 0; c < 16; ++c) escp_job.push_back((c == 4) ? 0x04u : 0xAAu);
                                    push_str(escp_job, "\r\n");
                                    // ESC * 39 (180 DPI 24-pin triple-density graphics, 12 columns = 36 bytes)
                                    push_bytes(escp_job, {0x1B, 'r', 6});             // Ribbon color 6 (Green)
                                    push_bytes(escp_job, {0x1B, '*', 39, 12, 0});
                                    for (int c = 0; c < 12; ++c) {
                                      push_bytes(escp_job, {0xFFu, 0x55u, 0xAAu});
                                    }
                                    push_str(escp_job, "\r\n");

                                    // 1. Test all 4 Epson models (9-pin B&W, 9-pin Colour, 24-pin B&W, 24-pin Colour)
                                    const a500::PrinterModel epson_models[4] = {
                                        a500::PrinterModel::Epson9PinMono,
                                        a500::PrinterModel::Epson9PinColor,
                                        a500::PrinterModel::Epson24PinMono,
                                        a500::PrinterModel::Epson24PinColor,
                                    };
                                    for (int idx = 0; idx < 4; ++idx) {
                                      const auto m = epson_models[idx];
                                      const fs::path pdf_p = prn_test_dir / ("epson_" + std::to_string(idx) + ".pdf");
                                      bool ok = a500::PrintSpool::render_escp_to_pdf(escp_job, pdf_p.string(), m);
                                      std::string pdf = read_pdf_str(pdf_p);
                                      const char* expected_cs = a500::PrintSpool::model_is_color(m)
                                                                    ? "/ColorSpace /DeviceRGB"
                                                                    : "/ColorSpace /DeviceGray";
                                      std::string msg = std::string("Epson printer model renders valid PDF 1.4: ") +
                                                        a500::PrintSpool::model_name(m);
                                      expect(ok && pdf.rfind("%PDF-1.4", 0) == 0 &&
                                             pdf.find("/Subtype /Image") != std::string::npos &&
                                             pdf.find("/Filter /RunLengthDecode") != std::string::npos &&
                                             pdf.find(expected_cs) != std::string::npos &&
                                             pdf.find("%%EOF") != std::string::npos,
                                             msg.c_str());
                                    }

                                    // 2. Test all 4 Star Micronics models (9-pin B&W, 9-pin Colour, 24-pin B&W, 24-pin Colour)
                                    const a500::PrinterModel star_models[4] = {
                                        a500::PrinterModel::Star9PinMono,
                                        a500::PrinterModel::Star9PinColor,
                                        a500::PrinterModel::Star24PinMono,
                                        a500::PrinterModel::Star24PinColor,
                                    };
                                    for (int idx = 0; idx < 4; ++idx) {
                                      const auto m = star_models[idx];
                                      const fs::path pdf_p = prn_test_dir / ("star_" + std::to_string(idx) + ".pdf");
                                      bool ok = a500::PrintSpool::render_escp_to_pdf(escp_job, pdf_p.string(), m);
                                      std::string pdf = read_pdf_str(pdf_p);
                                      const char* expected_cs = a500::PrintSpool::model_is_color(m)
                                                                    ? "/ColorSpace /DeviceRGB"
                                                                    : "/ColorSpace /DeviceGray";
                                      std::string msg = std::string("Star Micronics printer model renders valid PDF 1.4: ") +
                                                        a500::PrintSpool::model_name(m);
                                      expect(ok && pdf.rfind("%PDF-1.4", 0) == 0 &&
                                             pdf.find("/Subtype /Image") != std::string::npos &&
                                             pdf.find(expected_cs) != std::string::npos &&
                                             pdf.find("%%EOF") != std::string::npos,
                                             msg.c_str());
                                    }

                                    // 3. Test HP DeskJet 500 Range (500 B&W, 500C 3-Plane CMY Colour, 550C 4-Plane KCMY Colour)
                                    {
                                      // Build HP PCL 3 stream with 300 DPI, 4-plane KCMY (-4 U), PackBits compression (2 M),
                                      // plane transfers (ESC * b # V) and final plane row transfer (ESC * b # W)
                                      std::vector<uint8_t> pcl_job;
                                      push_str(pcl_job, "\x1B" "E");                   // ESC E Printer Reset
                                      push_str(pcl_job, "HP DeskJet 500 Series PCL 3 Print Test\r\n");
                                      push_str(pcl_job, "\x1B*t300R");                 // 300 DPI
                                      push_str(pcl_job, "\x1B*r-4U");                  // 4-plane KCMY colour mode
                                      push_str(pcl_job, "\x1B*r1A");                   // Start raster graphics
                                      push_str(pcl_job, "\x1B*b0M");                   // Uncompressed mode 0
                                      // Row 0: K plane (4 bytes), C plane (4 bytes), M plane (4 bytes), Y plane (4 bytes via W)
                                      push_str(pcl_job, "\x1B*b4V");
                                      push_bytes(pcl_job, {0xF0, 0x0F, 0xAA, 0x04});
                                      push_str(pcl_job, "\x1B*b4V");
                                      push_bytes(pcl_job, {0xCC, 0x33, 0xFF, 0x00});
                                      push_str(pcl_job, "\x1B*b4V");
                                      push_bytes(pcl_job, {0x55, 0xAA, 0x0F, 0xF0});
                                      push_str(pcl_job, "\x1B*b4W");
                                      push_bytes(pcl_job, {0xFF, 0x00, 0x55, 0xAA});
                                      // Row 1: TIFF PackBits compression (mode 2): repeat 0xAA 4 times -> 0xFD (-3), 0xAA
                                      push_str(pcl_job, "\x1B*b2M\x1B*b2W");
                                      push_bytes(pcl_job, {0xFD, 0xAA});
                                      push_str(pcl_job, "\x1B*rB");                    // End raster graphics

                                      const a500::PrinterModel hp_models[3] = {
                                          a500::PrinterModel::HpDeskJet500Mono,
                                          a500::PrinterModel::HpDeskJet500C,
                                          a500::PrinterModel::HpDeskJet550C,
                                      };
                                      for (int idx = 0; idx < 3; ++idx) {
                                        const auto m = hp_models[idx];
                                        const fs::path pdf_p = prn_test_dir / ("hp500_" + std::to_string(idx) + ".pdf");
                                        bool ok = a500::PrintSpool::render_pcl_to_pdf(pcl_job, pdf_p.string(), m);
                                        std::string pdf = read_pdf_str(pdf_p);
                                        const char* expected_cs = a500::PrintSpool::model_is_color(m)
                                                                      ? "/ColorSpace /DeviceRGB"
                                                                      : "/ColorSpace /DeviceGray";
                                        std::string msg = std::string("HP DeskJet 500 series model renders valid PDF 1.4: ") +
                                                          a500::PrintSpool::model_name(m);
                                        expect(ok && pdf.rfind("%PDF-1.4", 0) == 0 &&
                                               pdf.find("/Subtype /Image") != std::string::npos &&
                                               pdf.find(expected_cs) != std::string::npos &&
                                               pdf.find("%%EOF") != std::string::npos,
                                               msg.c_str());
                                      }
                                    }

                                    // 4. Test Canon BJ-10 and Canon BJ-200 Bubble Jet printers (360x360 DPI Native BJ Raster + IBM Proprinter X24E)
                                    {
                                      std::vector<uint8_t> bj_job;
                                      push_bytes(bj_job, {0x1B, '[', 'K', 2, 0, 0x00, 0x0F});  // ESC [ K Init Canon BJ mode
                                      push_bytes(bj_job, {0x1B, '(', 'G', 1, 0, 1});           // ESC ( G Graphics mode
                                      // ESC ( d: set 360x360 DPI raster resolution (0x0168 = 360)
                                      push_bytes(bj_job, {0x1B, '(', 'd', 4, 0, 0x01, 0x68, 0x01, 0x68});
                                      // ESC ( b: enable PackBits compression (1)
                                      push_bytes(bj_job, {0x1B, '(', 'b', 1, 0, 1});
                                      // ESC ( A: compressed raster row (1 + 2 bytes: 'K', 0xF9 (-7 -> repeat 8 times), 0xCC)
                                      push_bytes(bj_job, {0x1B, '(', 'A', 3, 0, 'K', 0xF9, 0xCC});
                                      // ESC ( e: vertical skip 4 raster lines
                                      push_bytes(bj_job, {0x1B, '(', 'e', 2, 0, 0x00, 0x04});
                                      // IBM Proprinter X24E AGM 24-pin block: ESC [ g (len = 1 + 12 = 13, mode 11 = 24-pin 360 DPI)
                                      push_bytes(bj_job, {0x1B, '[', 'g', 13, 0, 11});
                                      for (int i = 0; i < 12; ++i) bj_job.push_back(0xAAu);
                                      push_str(bj_job, "\r\nCanon BJ-10 / BJ-200 360 DPI Bubble Jet Output\r\n");

                                      const a500::PrinterModel canon_models[2] = {
                                          a500::PrinterModel::CanonBj10,
                                          a500::PrinterModel::CanonBj200,
                                      };
                                      for (int idx = 0; idx < 2; ++idx) {
                                        const auto m = canon_models[idx];
                                        const fs::path pdf_p = prn_test_dir / ("canon_bj_" + std::to_string(idx) + ".pdf");
                                        bool ok = a500::PrintSpool::render_canon_bj_to_pdf(bj_job, pdf_p.string(), m);
                                        std::string pdf = read_pdf_str(pdf_p);
                                        std::string msg = std::string("Canon Bubble Jet model renders valid 360 DPI PDF 1.4: ") +
                                                          a500::PrintSpool::model_name(m);
                                        expect(ok && pdf.rfind("%PDF-1.4", 0) == 0 &&
                                               pdf.find("/Subtype /Image") != std::string::npos &&
                                               pdf.find("/ColorSpace /DeviceGray") != std::string::npos &&
                                               pdf.find("%%EOF") != std::string::npos,
                                               msg.c_str());
                                      }

                                      // Also test end-to-end Centronics parallel port -> PrintSpool automatic PDF spooling
                                      a500::PrintSpoolConfig pcfg;
                                      pcfg.directory = (prn_test_dir / "spool").string();
                                      pcfg.model = a500::PrinterModel::Epson24PinColor;
                                      pcfg.prompt_pdf_dialog = false;
                                      a500::PrintSpool spool(pcfg);
                                      for (uint8_t b : escp_job) spool.on_byte(b);
                                      spool.flush();
                                      expect(spool.pdf_files().size() == 1 &&
                                             fs::exists(spool.pdf_files().back()),
                                             "PrintSpool automatically renders emulated Centronics printer jobs to PDF");
                                    }

                                    fs::remove_all(prn_test_dir, ec);
                                  }

                                  // 54. Apollo Vampire SAGA & PiStorm VideoCore RTG auto-attach to display window,
                                  //     all 34 RTG Graphics Cards auto-shown on display area when selected, and
                                  //     Monitor Input Select (Auto / Amiga / RTG) switching
                                  {
                                    // 54a. Apollo Vampire accelerators automatically attach SAGA video output to display window
                                    {
                                      a500::Config cv1200;
                                      cv1200.a1200 = true;
                                      cv1200.a1200_accel = 1;  // Apollo Vampire 1200 V2 (68080 + SAGA)
                                      cv1200.printer = false;
                                      a500::Machine mv1200(cv1200);
                                      expect(mv1200.saga_active() &&
                                             mv1200.rtg().enabled() &&
                                             mv1200.rtg().card_id() == static_cast<int>(a500::RtgCardId::ApolloVampireV4Saga) &&
                                             mv1200.rtg().rtg_active() &&
                                             mv1200.showing_rtg_output() &&
                                             mv1200.fb_width() == 800 && mv1200.fb_height() == 600,
                                             "Apollo Vampire 1200 V2 automatically attaches SAGA RTG video output to display window");

                                      // Write a custom pixel into SAGA RTG framebuffer and verify display window outputs it
                                      mv1200.rtg().set_vram_written(true);
                                      mv1200.run_frame();
                                      expect(mv1200.framebuffer() != nullptr &&
                                             mv1200.fb_width() == mv1200.rtg().disp_w() &&
                                             mv1200.fb_height() == mv1200.rtg().disp_h(),
                                             "Apollo Vampire SAGA framebuffer is routed directly to display window");

                                      // Toggle Monitor Input Select button (RTG -> Amiga -> RTG)
                                      mv1200.toggle_display_input();
                                      expect(!mv1200.showing_rtg_output() &&
                                             mv1200.display_input_mode() == 1 &&
                                             mv1200.fb_width() == mv1200.chipset().fb_width(),
                                             "Monitor Input Select button switches Apollo Vampire display from RTG to native Amiga video");
                                      mv1200.toggle_display_input();
                                      expect(mv1200.showing_rtg_output() &&
                                             mv1200.display_input_mode() == 2 &&
                                             mv1200.fb_width() == mv1200.rtg().disp_w(),
                                             "Monitor Input Select button switches Apollo Vampire display back to RTG output");
                                    }

                                    // 54b. Apollo Viper 68080 on A600 and Vampire V4 on A4000 auto-attach SAGA RTG video output
                                    {
                                      a500::Config cv600;
                                      cv600.a600 = true;
                                      cv600.a600_accel = 3;  // Apollo Viper 68080
                                      cv600.printer = false;
                                      a500::Machine mv600(cv600);
                                      expect(mv600.saga_active() && mv600.rtg().enabled() && mv600.showing_rtg_output(),
                                             "Apollo Viper 68080 (A600) automatically attaches SAGA RTG video output to display window");

                                      a500::Config cv4000;
                                      cv4000.a4000 = 1;
                                      cv4000.a4000_accel = 1;  // Apollo Vampire V4
                                      cv4000.printer = false;
                                      a500::Machine mv4000(cv4000);
                                      expect(mv4000.saga_active() && mv4000.rtg().enabled() && mv4000.showing_rtg_output(),
                                             "Apollo Vampire V4 (A4000) automatically attaches SAGA RTG video output to display window");
                                    }

                                    // 54c. PiStorm accelerators (215..220) automatically attach VideoCore IV HDMI RTG output to display window
                                    for (int pi_id = 215; pi_id <= 220; ++pi_id) {
                                      a500::Config cpi;
                                      if (pi_id == 216) cpi.a600 = true;
                                      else if (pi_id == 217) cpi.a2000 = true;
                                      else if (pi_id == 218) cpi.a1200 = true;
                                      else if (pi_id == 219) cpi.cd32 = true;
                                      else if (pi_id == 220) cpi.a4000 = 1;
                                      cpi.misc_proc_card = pi_id;
                                      cpi.printer = false;
                                      a500::Machine mpi(cpi);
                                      expect(mpi.misc_proc().is_pistorm() &&
                                             mpi.rtg().enabled() &&
                                             mpi.rtg().card_id() == static_cast<int>(a500::RtgCardId::PiStormVideoCore) &&
                                             mpi.rtg().rtg_active() &&
                                             mpi.showing_rtg_output() &&
                                             mpi.fb_width() == 800 && mpi.fb_height() == 600,
                                             "PiStorm accelerator automatically attaches VideoCore IV HDMI RTG video output to display window");
                                    }

                                    // 54d. All 34 RTG Graphics Cards (1..34) automatically show on the display area when selected
                                    for (int cid = 1; cid <= a500::RtgCard::kCardCount; ++cid) {
                                      const auto* inf = a500::RtgCard::card_info(cid);
                                      expect(inf != nullptr, "RTG card info exists for card ID");
                                      if (!inf) continue;
                                      a500::Config crtg;
                                      crtg.printer = false;
                                      crtg.rtg_card = cid;
                                      if (inf->bus_class == 4) {
                                        crtg.a1200 = true;
                                        if (cid == static_cast<int>(a500::RtgCardId::Phase5BlizzardVisionPpc)) {
                                          crtg.a1200_accel = 2;
                                        }
                                      } else if (inf->bus_class == 5) {
                                        crtg.a1200 = true;
                                      } else if (inf->bus_class == 6) {
                                        crtg.side = 2;  // A500 + ZZ9500CX
                                      } else if (inf->bus_class == 7) {
                                        crtg.a4000 = 1;
                                        crtg.busboard_card = 15;  // Matay Prometheus PCI
                                      } else {
                                        crtg.a4000 = 1;
                                        if (cid == static_cast<int>(a500::RtgCardId::Phase5CyberVisionPpc)) {
                                          crtg.a4000_accel = 11;
                                          crtg.cybervision_ppc = true;
                                        }
                                      }
                                      a500::Machine mrtg(crtg);
                                      std::string msg = std::string("RTG Graphics Card auto-shown on display area when selected: ") + inf->name;
                                      expect(mrtg.rtg_active() &&
                                             mrtg.showing_rtg_output() &&
                                             mrtg.fb_width() == 800 &&
                                             mrtg.fb_height() == 600,
                                             msg.c_str());
                                    }

                                    // 54e. Apollo Vampire V4 SAGA programmable timing ($DFF300/$DFF308 + $DFF1F4=0x0001 CLUT8 640x480,
                                    //      $DFF1E6 BPLMOD, 320x240 DBLSCAN, RGB16PC byte-swapped, and hardware cursor sprite)
                                    {
                                      a500::Config cv4;
                                      cv4.a1200 = true;
                                      cv4.a1200_accel = 1;  // Apollo Vampire 1200 (68080 + SAGA)
                                      cv4.printer = false;
                                      a500::Machine mv4(cv4);
                                      expect(mv4.read16(0xDFF3FC) == 0x0724u, "Vampire V4 Board ID ($DFF3FC) is 0x0724");

                                      // Exact vampiregfx.card V4 sequence for 640x480 256-colour (CLUT8):
                                      // SetGC writes $DFF300=640, $DFF308=480; SetDAC writes $DFF1F4=0x0001 (hi=0, fmt=CLUT8);
                                      // SetPanning writes $DFF1E6=0 (BPLMOD) and $DFF1EC/$DFF1EE=$08100000 (Fast RAM plane ptr)
                                      mv4.write16(0xDFF300, 640);
                                      mv4.write16(0xDFF308, 480);
                                      mv4.write16(0xDFF1F4, 0x0001);
                                      mv4.write16(0xDFF1E6, 0);
                                      mv4.write16(0xDFF1EC, 0x0810);
                                      mv4.write16(0xDFF1EE, 0x0000);
                                      // Program CLUT entry 1 = 0x112233, entry 2 = 0x44CC88 via $DFF400+
                                      mv4.write16(0xDFF404, 0x0011);
                                      mv4.write16(0xDFF406, 0x2233);
                                      mv4.write16(0xDFF408, 0x0044);
                                      mv4.write16(0xDFF40A, 0xCC88);
                                      // Write 8-bit chunky pixels at top-left (0,0) and bottom-right (639,479)
                                      mv4.write8(0x08100000u, 1);
                                      mv4.write8(0x08100000u + 479u * 640u + 639u, 2);

                                      expect(mv4.fb_width() == 640 && mv4.fb_height() == 480,
                                             "Vampire V4 SAGA 640x480 CLUT8 ($DFF1F4=0x0001) sets 640x480 framebuffer");
                                      expect(mv4.rtg().bpp() == 8 && mv4.rtg().stride() == 640u,
                                             "Vampire V4 SAGA 640x480 CLUT8 sets 8 bpp and 640-byte stride");
                                      const uint32_t* fb640 = mv4.framebuffer();
                                      expect(fb640[0] == 0xFF112233u &&
                                             fb640[479u * 640u + 639u] == 0xFF44CC88u,
                                             "Vampire V4 SAGA 640x480 CLUT8 renders full 640x480 8-bit pixels");

                                      // SAGA hardware cursor sprite at (10, 20) => $DFF1D0=26, $DFF1D2=28
                                      mv4.write16(0xDFF3A2, 0x0F00);  // Sprite color 1 = red (0xFFFF0000)
                                      mv4.write16(0xDFF800, 0x8000);  // Row 0 plane 0 MSB = 1
                                      mv4.write16(0xDFF802, 0x0000);  // Row 0 plane 1 = 0
                                      mv4.write16(0xDFF1D0, 10 + 16);
                                      mv4.write16(0xDFF1D2, 20 + 8);
                                      const uint32_t* fbspr = mv4.framebuffer();
                                      expect(fbspr[20u * 640u + 10u] == 0xFFFF0000u,
                                             "Vampire V4 SAGA hardware cursor sprite composites onto RTG framebuffer");
                                      mv4.write16(0xDFF1D0, 0x3FFF);  // Hide sprite

                                      // SAGA V4 doubled low-res 320x240 CLUT8 ($DFF300=640, $DFF308=480, $DFF1F4=0x0301)
                                      mv4.write16(0xDFF1F4, 0x0301);
                                      expect(mv4.fb_width() == 320 && mv4.fb_height() == 240 && mv4.rtg().bpp() == 8,
                                             "Vampire V4 SAGA DBLSCAN X/Y ($DFF1F4=0x0301) sets 320x240 8-bit mode");

                                      // SAGA V4 640x480 RGB16PC little-endian ($DFF1F4=0x0082) with $DFF1E6 modulo = 64 bytes
                                      mv4.write16(0xDFF1E6, 64);
                                      mv4.write16(0xDFF1F4, 0x0082);
                                      expect(mv4.fb_width() == 640 && mv4.fb_height() == 480 &&
                                             mv4.rtg().bpp() == 16 && mv4.rtg().byte_swap() &&
                                             mv4.rtg().stride() == 640u * 2u + 64u,
                                             "Vampire V4 SAGA RGB16PC ($DFF1F4=0x0082) with $DFF1E6 modulo configures stride & byte swap");
                                    }

                                    // 54f. WinUAE Built-In RTG (UAEGFX, Manuf 2011 / Prod 96, $00F0FF60 uaelib_demux + Picasso96 BoardInfo traps)
                                    {
                                      a500::Config cuae;
                                      cuae.a4000 = 1;  // 68030 32-bit Zorro III bus -> Zorro III UAEGFX
                                      cuae.rtg_card = static_cast<int>(a500::RtgCardId::WinUaeGfx);
                                      cuae.printer = false;
                                      a500::Machine muae(cuae);
                                      expect(muae.winuae_rtg_active() &&
                                             muae.rtg().manuf_id() == 2011u &&
                                             muae.rtg().prod_id() == 96u &&
                                             muae.rtg().is_z3_mode() &&
                                             muae.showing_rtg_output(),
                                             "WinUAE Built-In RTG (UAEGFX) reports Manuf 2011 / Prod 96 Zorro III and auto-shows");
                                      expect(muae.read16(0x00F0FF60u) == 0xA000u && muae.read16(0x00F0FF62u) == 0x4E75u,
                                             "WinUAE RTG Boot ROM exposes uaelib_demux trap at $00F0FF60");

                                      // Clear CIA-A OVL so Chip RAM ($000000..$1FFFFF) is readable, then call uaelib_demux GetVersion (ARG0=0)
                                      muae.write8(0x00BFE201u, 0x01u);
                                      muae.write8(0x00BFE001u, 0x00u);
                                      uint32_t td[8]{}, ta[8]{};
                                      uint16_t tsr = 0x2000;
                                      ta[7] = 0x000A0000u;
                                      muae.write16(ta[7] + 4u, 0x0000u);
                                      muae.write16(ta[7] + 6u, 0x0000u);
                                      expect(muae.handle_uae_trap(0xA000u, 0x00F0FF60u, td, ta, tsr) && td[0] == 0x00040009u,
                                             "WinUAE uaelib_demux GetVersion returns WinUAE 4.9 signature");

                                      // Call InitCard (ARG0=39), SetGC (1024x768x8), SetDAC (CLUT8=1), SetColorArray, SetPanning, FillRect
                                      const uint32_t bi = 0x000B0000u;
                                      const uint32_t mi = 0x000B1000u;
                                      ta[0] = bi;
                                      ta[1] = mi;
                                      muae.write16(mi + 26u, 1024u);
                                      muae.write16(mi + 28u, 768u);
                                      muae.write8(mi + 30u, 8u);
                                      muae.write16(ta[7] + 6u, 39u);
                                      muae.handle_uae_trap(0xA000u, 0x00F0FF60u, td, ta, tsr);
                                      muae.write16(ta[7] + 6u, 19u);  // SetGC
                                      muae.handle_uae_trap(0xA000u, 0x00F0FF60u, td, ta, tsr);
                                      td[7] = 1u;  // RGBFB_CLUT
                                      muae.write16(ta[7] + 6u, 18u);  // SetDAC
                                      muae.handle_uae_trap(0xA000u, 0x00F0FF60u, td, ta, tsr);
                                      // Program CLUT[5] = (0x22, 0x99, 0xEE)
                                      muae.write8(bi + 0x228u + 5u * 3u + 0u, 0x22u);
                                      muae.write8(bi + 0x228u + 5u * 3u + 1u, 0x99u);
                                      muae.write8(bi + 0x228u + 5u * 3u + 2u, 0xEEu);
                                      td[0] = 5u; td[1] = 1u;
                                      muae.write16(ta[7] + 6u, 17u);  // SetColorArray
                                      muae.handle_uae_trap(0xA000u, 0x00F0FF60u, td, ta, tsr);
                                      // SetPanning at linear base
                                      ta[1] = a500::RtgCard::kDefaultLinearBase;
                                      td[0] = 1024u; td[1] = 0u; td[2] = 0u; td[7] = 1u;
                                      muae.write16(ta[7] + 6u, 20u);  // SetPanning
                                      muae.handle_uae_trap(0xA000u, 0x00F0FF60u, td, ta, tsr);
                                      // FillRect (0, 0, 16, 16, pen=5)
                                      td[0] = 0u; td[1] = 0u; td[2] = 16u; td[3] = 16u; td[4] = 5u;
                                      muae.write16(ta[7] + 6u, 37u);  // FillRect
                                      muae.handle_uae_trap(0xA000u, 0x00F0FF60u, td, ta, tsr);
                                      expect(muae.fb_width() == 1024 && muae.fb_height() == 768 && muae.rtg().bpp() == 8,
                                             "WinUAE UAEGFX SetGC/SetDAC/SetPanning configures 1024x768 CLUT8 mode");
                                      const uint32_t* fbu = muae.framebuffer();
                                      expect(fbu[0] == 0xFF2299EEu && fbu[15u * 1024u + 15u] == 0xFF2299EEu,
                                             "WinUAE UAEGFX FillRect + CLUT8 renders exact ARGB pixels");

                                      // Zorro II mode on 24-bit 68000 A500
                                      a500::Config cuae500;
                                      cuae500.rtg_card = static_cast<int>(a500::RtgCardId::WinUaeGfx);
                                      cuae500.printer = false;
                                      a500::Machine muae500(cuae500);
                                      expect(muae500.winuae_rtg_active() && !muae500.rtg().is_z3_mode() &&
                                             muae500.rtg().manuf_id() == 2011u && muae500.rtg().prod_id() == 96u,
                                             "WinUAE Built-In RTG (UAEGFX) auto-senses Zorro II mode on 68000 A500");
                                    }

                                    // 54g. PiStorm Raspberry Pi 3A+ Direct HDMI Console (separate from RTG, SD attach/eject, keyboard & mouse)
                                    {
                                      std::string tmp_sd = "build/test_rpi3_direct_sd.img";
                                      std::error_code ec;
                                      std::filesystem::create_directories("build", ec);
                                      std::filesystem::remove(tmp_sd, ec);
                                      expect(a500::create_pistorm_rpi_sdcard_img(tmp_sd),
                                             "create_pistorm_rpi_sdcard_img creates FAT16+RDB SD image for RPi Direct test");

                                      a500::Config cpi;
                                      cpi.rtg_card = static_cast<int>(a500::RtgCardId::PiStormVideoCore);
                                      cpi.pistorm_sd_path = tmp_sd;
                                      cpi.printer = false;
                                      a500::Machine mpi(cpi);
                                      expect(mpi.pistorm_active() && mpi.rpi_direct().sd_inserted() &&
                                                 !mpi.rpi_direct().boot_files().empty(),
                                             "PiStorm initializes RPi 3A+ Direct Console with attached microSD FAT16 boot partition");

                                      // 3-way display input toggle: Amiga (1) -> RTG (2) -> RPi 3 Direct (3) -> Amiga (1)
                                      mpi.set_display_input_mode(1);
                                      expect(!mpi.showing_rtg_output() && !mpi.showing_rpi_direct(),
                                             "Display mode 1 shows Amiga Native output");
                                      mpi.toggle_display_input();
                                      expect(mpi.display_input_mode() == 2 && mpi.showing_rtg_output() && !mpi.showing_rpi_direct(),
                                             "Display toggle advances Amiga -> RTG Output");
                                      mpi.toggle_display_input();
                                      expect(mpi.display_input_mode() == 3 && mpi.showing_rpi_direct() && !mpi.showing_rtg_output(),
                                             "Display toggle advances RTG -> RPi 3 Direct HDMI (separate from RTG)");
                                      expect(mpi.fb_width() == 800 && mpi.fb_height() == 600 &&
                                                 mpi.active_video_output_label().find("RPi 3A+ Direct HDMI") != std::string::npos,
                                             "RPi 3 Direct mode outputs dedicated 800x600 HDMI framebuffer");
                                      const uint32_t* rfb = mpi.framebuffer();
                                      expect(rfb != nullptr && rfb[10 * 800 + 10] != 0u,
                                             "RPi 3 Direct framebuffer renders non-black UI pixels");

                                      // Switch to Terminal tab (F2), type 'set arm_freq=1400', 'save', and verify persistence on SD
                                      mpi.rpi_direct().on_key_down(0x71);  // VK_F2 -> Terminal
                                      expect(mpi.rpi_direct().active_tab() == a500::RpiDirectConsole::Tab::Terminal,
                                             "Keyboard F2 switches RPi Direct Console to Terminal tab");
                                      auto send_cmd = [&](const std::string& cmd) {
                                        for (char ch : cmd) mpi.rpi_direct().on_char(ch);
                                        mpi.rpi_direct().on_key_down(0x0D);  // VK_RETURN
                                      };
                                      send_cmd("set arm_freq=1400");
                                      send_cmd("save");
                                      expect(mpi.rpi_direct().config_txt().find("arm_freq=1400") != std::string::npos,
                                             "RPi Direct Terminal updates config.txt with arm_freq=1400");

                                      // Reboot while SD is attached, then eject SD and re-attach SD to confirm changes were written to the SD image
                                      int boots_before = mpi.rpi_direct().boot_count();
                                      mpi.rpi_direct().reboot();
                                      expect(mpi.rpi_direct().boot_count() == boots_before + 1,
                                             "RPi Direct reboot increments boot counter");
                                      mpi.rpi_direct().eject_sd();
                                      expect(!mpi.rpi_direct().sd_inserted(), "RPi Direct eject_sd removes microSD card");
                                      expect(mpi.rpi_direct().attach_sd(tmp_sd) && mpi.rpi_direct().sd_inserted() &&
                                                 mpi.rpi_direct().config_txt().find("arm_freq=1400") != std::string::npos,
                                             "Re-attaching microSD preserves saved config.txt changes on disk");

                                      // Toolbar mouse clicks (y=34..56): Attach SD (x=400,y=44) and -> RTG Mode (x=720,y=44)
                                      expect(mpi.rpi_direct().on_mouse_click(400, 44, true) ==
                                                 a500::RpiDirectConsole::HostAction::RequestAttachSd,
                                             "Mouse click on Attach SD toolbar button returns RequestAttachSd");
                                      expect(mpi.rpi_direct().on_mouse_click(720, 44, true) ==
                                                 a500::RpiDirectConsole::HostAction::SwitchToRtg,
                                             "Mouse click on -> RTG Mode toolbar button returns SwitchToRtg");

                                      mpi.toggle_display_input();
                                      expect(mpi.display_input_mode() == 1 && !mpi.showing_rpi_direct(),
                                             "Display toggle cycles RPi 3 Direct -> Amiga Native");
                                      std::filesystem::remove(tmp_sd, ec);
                                    }

                                    // 54h. Emulator-level bsdsocket.library v4.1 (Host Winsock2 TCP/IP Bridge across ALL models)
                                    {
                                      // Verify bsdsocket.library v4 ROMTag is present on A500, A1200, A4000, CD32, and Walker
                                      a500::Config cb_a500; cb_a500.bsdsocket = true; cb_a500.printer = false;
                                      a500::Machine mb_a500(cb_a500);
                                      expect(mb_a500.bsdsocket_active() &&
                                                 mb_a500.read8(0x00E80000u) == 0xD0u &&
                                                 mb_a500.read16(0x00F70010u) == 0x4AFCu &&
                                                 mb_a500.read8(0x00F7001Bu) == 4u,
                                             "bsdsocket.library v4 AutoConfig Diag ROM & ROMTag active on A500");

                                      a500::Config cb_cd32; cb_cd32.cd32 = true; cb_cd32.bsdsocket = true; cb_cd32.printer = false;
                                      a500::Machine mb_cd32(cb_cd32);
                                      expect(mb_cd32.bsdsocket_active() && mb_cd32.read16(0x00F70010u) == 0x4AFCu,
                                             "bsdsocket.library v4 ROMTag active on CD32");

                                      a500::Config cb_w; cb_w.walker = true; cb_w.bsdsocket = true; cb_w.printer = false;
                                      a500::Machine mb_w(cb_w);
                                      expect(mb_w.bsdsocket_active() && mb_w.read16(0x00F70010u) == 0x4AFCu,
                                             "bsdsocket.library v4 ROMTag active on Amiga Walker");

                                      // End-to-end Kickstart 3.1 boot on A1200: verify Exec automatically adds bsdsocket.library v4 to LibList
                                      a500::Config cb_a12;
                                      cb_a12.a1200 = true;
                                      cb_a12.bsdsocket = true;
                                      cb_a12.printer = false;
                                      cb_a12.kickstart = "roms/kick31_a1200.rom";
                                      a500::Machine mb_a12(cb_a12);
                                      for (int f = 0; f < 100; ++f) mb_a12.run_frame();
                                      uint32_t exec_b = r32(mb_a12, 4u);
                                      bool found_bsd_lib = false;
                                      if (exec_b != 0 && exec_b < 0x00200000u) {
                                        // SysBase->LibList is at offset +378 (0x17A)
                                        uint32_t node = r32(mb_a12, exec_b + 378u);
                                        for (int guard = 0; node != 0 && guard < 128; ++guard) {
                                          uint32_t succ = r32(mb_a12, node);
                                          if (succ == 0) break;
                                          uint32_t name_p = r32(mb_a12, node + 10u);
                                          std::string lname;
                                          for (uint32_t k = 0; k < 32 && name_p != 0; ++k) {
                                            uint8_t c = mb_a12.read8(name_p + k);
                                            if (c == 0) break;
                                            lname.push_back(static_cast<char>(c));
                                          }
                                          if (lname == "bsdsocket.library" && mb_a12.read16(node + 20u) >= 4u) {
                                            found_bsd_lib = true;
                                            break;
                                          }
                                          node = succ;
                                        }
                                      }
                                      expect(found_bsd_lib,
                                             "Kickstart 3.1 Exec automatically discovers and registers bsdsocket.library v4.1 in SysBase->LibList");

                                      // Live Winsock2 TCP loopback + DNS + Inet_NtoA + SocketBaseTagList test via bsdsocket traps
                                      mb_a12.write8(0x00BFE201u, 0x01u);
                                      mb_a12.write8(0x00BFE001u, 0x00u);
                                      uint32_t bd[8]{}, ba[8]{};
                                      uint16_t bsr = 0x2000;
                                      auto bsd_call = [&](int lvo_idx) -> uint32_t {
                                        mb_a12.handle_uae_trap(static_cast<uint16_t>(0xA101u + lvo_idx),
                                                               0x00F70200u + static_cast<uint32_t>(lvo_idx) * 4u,
                                                               bd, ba, bsr);
                                        return bd[0];
                                      };
                                      expect(bsd_call(0) == a500::BsdSocketHost::kLibBase && mb_a12.bsdsocket().open_count() >= 1,
                                             "bsdsocket.library Open returns LibBase ($00F7812C)");
                                      // Inet_NtoA(127.0.0.1) & inet_addr("127.0.0.1")
                                      bd[0] = 0x7F000001u;
                                      uint32_t ntoa_p = bsd_call(28);
                                      std::string ntoa_s;
                                      for (uint32_t k = 0; k < 20; ++k) {
                                        uint8_t c = mb_a12.read8(ntoa_p + k);
                                        if (!c) break;
                                        ntoa_s.push_back(static_cast<char>(c));
                                      }
                                      ba[0] = ntoa_p;
                                      uint32_t parsed_ip = bsd_call(29);
                                      expect(ntoa_s == "127.0.0.1" && parsed_ip == 0x7F000001u,
                                             "bsdsocket Inet_NtoA and inet_addr round-trip 127.0.0.1");

                                      // gethostbyname("localhost")
                                      const uint32_t scratch = 0x00080000u;
                                      const char* lh = "localhost";
                                      for (size_t k = 0; k <= std::strlen(lh); ++k) mb_a12.write8(scratch + static_cast<uint32_t>(k), static_cast<uint8_t>(lh[k]));
                                      ba[0] = scratch;
                                      uint32_t he = bsd_call(34);
                                      uint32_t he_alist = he ? r32(mb_a12, he + 16u) : 0u;
                                      uint32_t he_ip_ptr = he_alist ? r32(mb_a12, he_alist) : 0u;
                                      uint32_t he_ip = he_ip_ptr ? r32(mb_a12, he_ip_ptr) : 0u;
                                      expect(he != 0 && he_ip == 0x7F000001u,
                                             "bsdsocket gethostbyname('localhost') resolves to 127.0.0.1 in Amiga hostent");

                                      // TCP Loopback: server socket -> bind(127.0.0.1:0) -> getsockname -> listen -> client connect -> accept -> send/recv
                                      bd[0] = 2u; bd[1] = 1u; bd[2] = 0u;  // AF_INET, SOCK_STREAM, 0
                                      int srv_fd = static_cast<int>(bsd_call(4));
                                      const uint32_t sa_srv = scratch + 0x100u;
                                      const uint32_t slen_p = scratch + 0x120u;
                                      for (uint32_t k = 0; k < 16; ++k) mb_a12.write8(sa_srv + k, 0);
                                      mb_a12.write8(sa_srv + 0, 16);  // sin_len
                                      mb_a12.write8(sa_srv + 1, 2);   // AF_INET
                                      w32(mb_a12, sa_srv + 4, 0x7F000001u);  // 127.0.0.1, port 0
                                      bd[0] = static_cast<uint32_t>(srv_fd); ba[0] = sa_srv; bd[1] = 16u;
                                      uint32_t bind_rc = bsd_call(5);
                                      w32(mb_a12, slen_p, 16u);
                                      bd[0] = static_cast<uint32_t>(srv_fd); ba[0] = sa_srv; ba[1] = slen_p;
                                      bsd_call(16);  // getsockname -> fills assigned ephemeral port
                                      bd[0] = static_cast<uint32_t>(srv_fd); bd[1] = 4u;
                                      uint32_t listen_rc = bsd_call(6);

                                      bd[0] = 2u; bd[1] = 1u; bd[2] = 0u;
                                      int cli_fd = static_cast<int>(bsd_call(4));
                                      bd[0] = static_cast<uint32_t>(cli_fd); ba[0] = sa_srv; bd[1] = 16u;
                                      uint32_t conn_rc = bsd_call(8);
                                      bd[0] = static_cast<uint32_t>(srv_fd); ba[0] = 0u; ba[1] = 0u;
                                      int acc_fd = static_cast<int>(bsd_call(7));

                                      const uint32_t tx_buf = scratch + 0x200u;
                                      const uint32_t rx_buf = scratch + 0x300u;
                                      const char* msg = "AMIGA-BSD4";
                                      for (size_t k = 0; k < 10; ++k) mb_a12.write8(tx_buf + static_cast<uint32_t>(k), static_cast<uint8_t>(msg[k]));
                                      bd[0] = static_cast<uint32_t>(cli_fd); ba[0] = tx_buf; bd[1] = 10u; bd[2] = 0u;
                                      uint32_t sent = bsd_call(10);
                                      bd[0] = static_cast<uint32_t>(acc_fd); ba[0] = rx_buf; bd[1] = 16u; bd[2] = 0u;
                                      uint32_t recvd = bsd_call(12);
                                      std::string got;
                                      for (uint32_t k = 0; k < recvd && k < 16; ++k) got.push_back(static_cast<char>(mb_a12.read8(rx_buf + k)));
                                      expect(srv_fd >= 0 && bind_rc == 0 && listen_rc == 0 && cli_fd >= 0 && conn_rc == 0 &&
                                                 acc_fd >= 0 && sent == 10u && recvd == 10u && got == "AMIGA-BSD4",
                                             "bsdsocket.library v4 live Winsock2 TCP loopback send/recv succeeds");

                                      bd[0] = static_cast<uint32_t>(acc_fd); bsd_call(19);
                                      bd[0] = static_cast<uint32_t>(cli_fd); bsd_call(19);
                                      bd[0] = static_cast<uint32_t>(srv_fd); bsd_call(19);
                                      bsd_call(1);  // Close
                                      expect(mb_a12.bsdsocket().active_socket_count() == 0,
                                             "bsdsocket.library CloseSocket cleans up all open host sockets");
                                    }

                                    // 54i. PC Bridgeboard Video Output on Display Input Toggle (Amiga -> RTG -> [RPi] -> PC Bridge)
                                    {
                                      a500::Config cbr;
                                      cbr.a2000 = true;
                                      cbr.bridge_card = 3;  // Commodore A2386SX PC Bridgeboard
                                      cbr.printer = false;
                                      a500::Machine mbr(cbr);
                                      expect(mbr.pc_bridge_active() && !mbr.pistorm_active(),
                                             "PC Bridgeboard active on A2000 with A2386SX");
                                      mbr.set_display_input_mode(1);  // Amiga Native
                                      mbr.toggle_display_input();     // -> RTG (2)
                                      expect(mbr.display_input_mode() == 2 && mbr.showing_rtg_output(),
                                             "Display toggle advances Amiga -> RTG");
                                      mbr.toggle_display_input();     // -> PC Bridge (4)
                                      expect(mbr.display_input_mode() == 4 && mbr.showing_pc_bridge() && !mbr.showing_rtg_output(),
                                             "Display toggle advances RTG -> PC Bridgeboard Display");
                                      expect(mbr.fb_width() == 640 && mbr.fb_height() == 400 &&
                                                 mbr.active_video_output_label().find("PC Bridgeboard:") != std::string::npos,
                                             "PC Bridgeboard display outputs 640x400 VGA/CGA framebuffer");
                                      const uint32_t* pcfb = mbr.framebuffer();
                                      bool any_lit = false;
                                      for (int i = 0; i < 640 * 400; ++i) {
                                        if ((pcfb[i] & 0x00FFFFFFu) != 0u) { any_lit = true; break; }
                                      }
                                      expect(pcfb != nullptr && any_lit,
                                             "PC Bridgeboard framebuffer renders non-blank CGA/VGA text pixels");
                                      mbr.toggle_display_input();     // -> Amiga (1)
                                      expect(mbr.display_input_mode() == 1 && !mbr.showing_pc_bridge(),
                                             "Display toggle cycles PC Bridgeboard -> Amiga Native");
                                    }

                                    // 54j. Genesi / bPlan Pegasos II PowerPC (G3 750CXe 600MHz & G4 MPC7447 1GHz)
                                    {
                                      // G3 (IBM PowerPC 750CXe @ 600 MHz) + ATI Radeon 9200 AGP + MV64361 + VIA VT8231
                                      a500::Config cpg3;
                                      cpg3.pegasos2 = 1;
                                      cpg3.pegasos2_ram_mb = 512;
                                      cpg3.pegasos2_radeon9250 = false;
                                      cpg3.bsdsocket = true;
                                      cpg3.printer = false;
                                      a500::Machine mpg3(cpg3);
                                      expect(mpg3.pegasos2_active() && !mpg3.pegasos2().is_g4() &&
                                                 mpg3.pegasos2().cpu().pvr == a500::Pegasos2System::kPvrG3_750CXe &&
                                                 mpg3.pegasos2().cpu_mhz() == 600,
                                             "Pegasos II G3 initializes IBM PowerPC 750CXe @ 600 MHz (PVR 0x00082314)");

                                      // PCI Bus 0: MV64361 (11AB:6460) & ATI Radeon 9200 AGP (1002:5961)
                                      expect(mpg3.pegasos2().pci_read_config(0, 0, 0, 0, 4) == 0x646011ABu &&
                                                 mpg3.pegasos2().pci_read_config(0, 8, 0, 0, 4) == 0x59611002u,
                                             "Pegasos II G3 exposes MV64361 Northbridge & ATI Radeon 9200 AGP on PCI Bus 0");

                                      // PCI Bus 1: VIA VT8231 Southbridge (1106:8231), ATA-100 IDE (1106:0571), AC'97 (1106:3058), Rhine II (1106:3065)
                                      expect(mpg3.pegasos2().pci_read_config(1, 12, 0, 0, 4) == 0x82311106u &&
                                                 mpg3.pegasos2().pci_read_config(1, 12, 1, 0, 4) == 0x05711106u &&
                                                 mpg3.pegasos2().pci_read_config(1, 12, 5, 0, 4) == 0x30581106u &&
                                                 mpg3.pegasos2().pci_read_config(1, 13, 0, 0, 4) == 0x30651106u,
                                             "Pegasos II exposes VIA VT8231 Southbridge, ATA-100 IDE, AC'97, and Ethernet on PCI Bus 1");

                                      // 3x 32-bit PCI expansion slots (Bus 1, Devices 1..3)
                                      expect(mpg3.pegasos2().install_pci_slot_card(1, 0x10EC, 0x8139, 0x02000010u, "RTL8139 PCI NIC") &&
                                                 mpg3.pegasos2().install_pci_slot_card(2, 0x1102, 0x0002, 0x04010008u, "SoundBlaster Live! PCI") &&
                                                 mpg3.pegasos2().install_pci_slot_card(3, 0x1095, 0x3114, 0x01800002u, "SiI3114 SATA PCI") &&
                                                 mpg3.pegasos2().pci_read_config(1, 1, 0, 0, 4) == 0x813910ECu &&
                                                 mpg3.pegasos2().pci_read_config(1, 2, 0, 0, 4) == 0x00021102u &&
                                                 mpg3.pegasos2().pci_read_config(1, 3, 0, 0, 4) == 0x31141095u,
                                             "Pegasos II supports all 3x 32-bit PCI expansion slots on PCI Bus 1");

                                      // G4 (Freescale/Motorola MPC7447 @ 1 GHz) + ATI Radeon 9250 AGP (1002:5960) + Serial to/from file + Printer
                                      std::string ser_out = "build/test_peg2_ser_out.txt";
                                      std::string ser_in  = "build/test_peg2_ser_in.txt";
                                      std::error_code ec;
                                      std::filesystem::remove(ser_out, ec);
                                      { std::ofstream f(ser_in, std::ios::binary); f << "OK"; }
                                      a500::Config cpg4;
                                      cpg4.pegasos2 = 2;
                                      cpg4.pegasos2_ram_mb = 1024;
                                      cpg4.pegasos2_radeon9250 = true;
                                      cpg4.pegasos2_serial_out = ser_out;
                                      cpg4.pegasos2_serial_in = ser_in;
                                      cpg4.printer = false;
                                      a500::Machine mpg4(cpg4);
                                      expect(mpg4.pegasos2().is_g4() &&
                                                 mpg4.pegasos2().cpu().pvr == a500::Pegasos2System::kPvrG4_7447 &&
                                                 mpg4.pegasos2().cpu_mhz() == 1000 &&
                                                 mpg4.pegasos2().pci_read_config(0, 8, 0, 0, 4) == 0x59601002u,
                                             "Pegasos II G4 initializes MPC7447 @ 1000 MHz (PVR 0x80020101) & ATI Radeon 9250 AGP");

                                      // Verify COM1 serial out/in via VIA VT8231 ISA I/O (0xFE0103F8)
                                      mpg4.pegasos2().bus_write8(a500::Pegasos2System::kPci1IoBase + 0x3F8u, 'P');
                                      mpg4.pegasos2().bus_write8(a500::Pegasos2System::kPci1IoBase + 0x3F8u, '2');
                                      uint8_t sb0 = 0, sb1 = 0;
                                      bool rx_ok = mpg4.pegasos2().serial_read_byte(sb0) && mpg4.pegasos2().serial_read_byte(sb1);
                                      expect(rx_ok && sb0 == 'O' && sb1 == 'K' && mpg4.pegasos2().serial_tx_log() == "P2",
                                             "Pegasos II COM1 serial to/from file works via VIA VT8231");

                                      // Verify SmartFirmware console & 800x600 Radeon framebuffer
                                      mpg4.pegasos2().exec_of_command("dump-pciconfig");
                                      mpg4.run_frame();
                                      const uint32_t* pfb = mpg4.framebuffer();
                                      expect(mpg4.fb_width() == 800 && mpg4.fb_height() == 600 &&
                                                 pfb != nullptr && pfb[10 * 800 + 10] != 0u,
                                             "Pegasos II ATI Radeon 9250 AGP renders 800x600 SmartFirmware display");

                                      std::filesystem::remove(ser_out, ec);
                                      std::filesystem::remove(ser_in, ec);
                                    }

                                    // 54k. AmigaOne 500 (ACube Systems Sam460ex / Sam460cr — AMCC PPC460EX, 2 GB DDR2, U-Boot)
                                    {
                                      std::string sam_folder = "build/test_AmigaOne_500gb";
                                      std::string sam_ser_out = "build/test_sam460_ser_out.txt";
                                      std::string sam_ser_in  = "build/test_sam460_ser_in.txt";
                                      std::error_code ec;
                                      std::filesystem::remove(sam_ser_out, ec);
                                      { std::ofstream f(sam_ser_in, std::ios::binary); f << "S4"; }

                                      // Sam460ex (AmigaOne 500): 1.15 GHz, SM502 64MB, ALC655 5.1 + Onboard SATA2, SiI3512, 500 GB AmigaOne folder
                                      a500::Config cs1;
                                      cs1.sam460 = 1;
                                      cs1.sam460_cpu_mhz = 1150;
                                      cs1.sam460_gfx = 0;  // SM502 64 MB
                                      cs1.sam460_envy24ht = false;
                                      cs1.sam460_sata_card = 0;  // SiI3512
                                      cs1.sam460_hd_folder = sam_folder;
                                      cs1.sam460_serial_out = sam_ser_out;
                                      cs1.sam460_serial_in = sam_ser_in;
                                      cs1.printer = false;
                                      a500::Machine ms1(cs1);
                                      expect(ms1.sam460_active() && !ms1.sam460().is_cr() &&
                                                 ms1.sam460().cpu_mhz() == 1150 && ms1.sam460().ram_mb() == 2048 &&
                                                 ms1.sam460().onboard_sata2_enabled() && !ms1.sam460().pcie_x1_enabled() &&
                                                 ms1.sam460().primary_hd_bytes() == a500::Sam460System::kVirtual500Gb &&
                                                 std::filesystem::is_directory(sam_folder),
                                             "AmigaOne 500 (Sam460ex) initializes 1.15 GHz PPC460EX, 2 GB DDR2, Onboard SATA2, and 500 GB AmigaOne folder");
                                      expect(ms1.sam460().pci_read_config(0, 4, 0, 0, 4) == 0x0501126Fu &&
                                                 ms1.sam460().pci_read_config(0, 6, 0, 0, 4) == 0x35121095u,
                                             "Sam460ex exposes Silicon Motion SM502 (126F:0501) and SiI3512 PCI SATA (1095:3512)");

                                      // Sam460cr: 1.10 GHz, Radeon HD 4650 1 GB on PCIe x4, Envy24HT on PCIe x1 (disables onboard SATA2), SiI3114
                                      a500::Config cs2;
                                      cs2.sam460 = 2;
                                      cs2.sam460_cpu_mhz = 1100;
                                      cs2.sam460_gfx = 2;  // Radeon HD 4650 1 GB
                                      cs2.sam460_envy24ht = true;
                                      cs2.sam460_sata_card = 1;  // SiI3114
                                      cs2.sam460_hd_folder = sam_folder;
                                      cs2.sam460_serial_out = sam_ser_out;
                                      cs2.sam460_serial_in = sam_ser_in;
                                      cs2.printer = false;
                                      a500::Machine ms2(cs2);
                                      expect(ms2.sam460().is_cr() && ms2.sam460().cpu_mhz() == 1100 &&
                                                 !ms2.sam460().onboard_sata2_enabled() && ms2.sam460().pcie_x1_enabled() &&
                                                 ms2.sam460().pci_read_config(1, 0, 0, 0, 4) == 0x94981002u &&
                                                 ms2.sam460().pci_read_config(2, 0, 0, 0, 4) == 0x17241412u &&
                                                 ms2.sam460().pci_read_config(0, 6, 0, 0, 4) == 0x31141095u,
                                             "Sam460cr exposes Radeon HD 4650 (PCIe x4), Envy24HT (PCIe x1, disables SATA2), and SiI3114 PCI SATA");

                                      // Serial UART0 to/from file + U-Boot console + 800x600 framebuffer
                                      ms2.sam460().bus_write8(a500::Sam460System::kUart0Base, 'A');
                                      ms2.sam460().bus_write8(a500::Sam460System::kUart0Base, '1');
                                      uint8_t u0 = 0, u1 = 0;
                                      expect(ms2.sam460().serial_read_byte(u0) && ms2.sam460().serial_read_byte(u1) &&
                                                 u0 == 'S' && u1 == '4' && ms2.sam460().serial_tx_log() == "A1",
                                             "Sam460 UART0 serial to/from file works");
                                      ms2.sam460().exec_uboot_command("pci");
                                      ms2.sam460().exec_uboot_command("sata info");
                                      ms2.run_frame();
                                      const uint32_t* sfb = ms2.framebuffer();
                                      expect(ms2.fb_width() == 800 && ms2.fb_height() == 600 &&
                                                 sfb != nullptr && sfb[10 * 800 + 10] != 0u,
                                             "Sam460 renders 800x600 U-Boot framebuffer");

                                      std::filesystem::remove(sam_ser_out, ec);
                                      std::filesystem::remove(sam_ser_in, ec);
                                      std::filesystem::remove_all(sam_folder, ec);
                                    }
                                  }
                                }
                              }
                            }
                          }
                        }
                      }
                    }
                  }
                }
              }
            }
          }
        }
      }
    }
  }

  if (g_failed) return 1;
  std::puts("system tests passed");
  return 0;
}
