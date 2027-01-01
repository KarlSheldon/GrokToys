#pragma once

#include "a500/print_sink.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace a500 {

enum class PrinterModel : int {
  PostScript       = 0,  // PostScript / Auto-Detect Laser Printer (PS / ESC/P / HP PCL / Canon BJ -> PDF)
  Epson9PinMono    = 1,  // Epson 9-Pin Black & White (FX-80 / LX-800, ESC/P -> PDF)
  Epson9PinColor   = 2,  // Epson 9-Pin Colour (JX-80 / EX-800 / LX-850 4-Band Colour Ribbon, ESC/P -> PDF)
  Epson24PinMono   = 3,  // Epson 24-Pin Black & White (LQ-850 / LQ-570, ESC/P2 -> PDF)
  Epson24PinColor  = 4,  // Epson 24-Pin Colour (LQ-860 / LQ-1060 / LQ-2550 4-Band Colour Ribbon, ESC/P2 -> PDF)
  HpDeskJet500Mono = 5,  // HP DeskJet 500 / 510 / 520 Black & White Inkjet (300 DPI HP PCL 3 -> PDF)
  HpDeskJet500C    = 6,  // HP DeskJet 500C / 540C Colour Inkjet (3-Plane CMY 300 DPI HP PCL 3 -> PDF)
  HpDeskJet550C    = 7,  // HP DeskJet 550C / 560C Colour Inkjet (4-Plane KCMY Dual-Cartridge 300 DPI HP PCL 3 -> PDF)
  Star9PinMono     = 8,  // Star 9-Pin Black & White (NL-10 / LC-10 / NX-1000, Star/ESC/P -> PDF)
  Star9PinColor    = 9,  // Star 9-Pin Colour (LC-10 Colour / NX-1000 Rainbow 4-Band Ribbon, Star/ESC/P -> PDF)
  Star24PinMono    = 10, // Star 24-Pin Black & White (LC-24-10 / LC-24-200 / NB24-10, Star/ESC/P2 -> PDF)
  Star24PinColor   = 11, // Star 24-Pin Colour (LC-24-200 Colour / XB-24-10 / XB-24-200 4-Band Ribbon -> PDF)
  CanonBj10        = 12, // Canon BJ-10 / BJ-10e / BJ-10ex / BJ-20 Bubble Jet (360x360 DPI 64-Nozzle -> PDF)
  CanonBj200       = 13, // Canon BJ-200 / BJ-200e / BJ-200ex Bubble Jet (360x360 DPI High-Speed 64-Nozzle -> PDF)
  Count            = 14
};

struct PrintSpoolConfig {
  std::string directory = "prints";
  PrinterModel model = PrinterModel::PostScript;
  bool save_raw_ps = true;
  bool prompt_pdf_dialog = false;  // When true, invokes choose_pdf_path on print job completion
  std::function<std::string(const std::string& default_pdf_path)> choose_pdf_path;
  std::string ghostscript;  // empty: auto-detect gswin64c.exe or gs; built-in PS/ESC-P/PCL->PDF always available
  int idle_ms = 2000;
};

// Buffers one PostScript / Epson ESC-P / Star / HP DeskJet PCL printer job at a time.
// A job ends on %%EOF, on Ctrl-D (0x04), or after idle_ms of emulated time with no further bytes.
// Converts PostScript, Epson 9-pin/24-pin (B&W and Colour), Star 9-pin/24-pin (B&W and Colour),
// and HP DeskJet 500/500C/550C/560C PCL 3 (B&W and Colour) output directly to PDF 1.4.
class PrintSpool : public PrintSink {
 public:
  static constexpr int kModelCount = static_cast<int>(PrinterModel::Count);
  static const char* model_name(PrinterModel m);
  static bool model_is_color(PrinterModel m);
  static bool model_is_24pin(PrinterModel m);
  static bool model_is_pcl(PrinterModel m);
  static bool model_is_escp(PrinterModel m);
  static bool model_is_canon_bj(PrinterModel m);

  explicit PrintSpool(PrintSpoolConfig cfg);

  void on_byte(uint8_t byte) override;
  void on_cycles(uint64_t cycles) override;
  void flush() override;

  void set_model(PrinterModel m) { cfg_.model = m; }
  PrinterModel model() const { return cfg_.model; }
  void set_prompt_pdf_dialog(bool en) { cfg_.prompt_pdf_dialog = en; }
  bool prompt_pdf_dialog() const { return cfg_.prompt_pdf_dialog; }
  const std::vector<std::string>& postscript_files() const { return ps_files_; }
  const std::vector<std::string>& pdf_files() const { return pdf_files_; }
  const std::string& ghostscript_used() const { return gs_used_; }
  const std::string& log() const { return log_; }

  static std::string detect_ghostscript(const std::string& configured);
  static bool render_postscript_to_pdf(const std::vector<uint8_t>& ps_data, const std::string& pdf_path);
  static bool render_escp_to_pdf(const std::vector<uint8_t>& data, const std::string& pdf_path,
                                 PrinterModel model);
  static bool render_pcl_to_pdf(const std::vector<uint8_t>& data, const std::string& pdf_path,
                                PrinterModel model);
  static bool render_canon_bj_to_pdf(const std::vector<uint8_t>& data, const std::string& pdf_path,
                                     PrinterModel model);
  static bool render_job_to_pdf(const std::vector<uint8_t>& data, const std::string& pdf_path,
                                PrinterModel model);

 private:
  void finish();
  bool seen_eof() const;

  PrintSpoolConfig cfg_;
  std::vector<uint8_t> buf_;
  bool open_ = false;
  uint64_t now_ = 0;
  uint64_t last_byte_cycle_ = 0;
  uint64_t idle_cycles_ = 0;
  std::vector<std::string> ps_files_;
  std::vector<std::string> pdf_files_;
  std::string gs_used_;
  std::string log_;
};

}  // namespace a500
