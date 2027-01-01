#include "a500/print_spool.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace a500 {
namespace {

constexpr int kStockKhz = 7090;  // PAL 68000, about 7.09 MHz

bool contains_eof(const std::vector<uint8_t>& b) {
  const char* tag = "%%EOF";
  if (b.size() < 5) return false;
  for (size_t i = 0; i + 5 <= b.size(); ++i) {
    bool match = true;
    for (int k = 0; k < 5; ++k) {
      if (b[i + k] != static_cast<uint8_t>(tag[k])) {
        match = false;
        break;
      }
    }
    if (!match) continue;
    // Trailer, not a %%EOF buried before more PostScript operators.
    size_t n = i + 5;
    while (n < b.size() && (b[n] == '\n' || b[n] == '\r' || b[n] == ' ' || b[n] == '\t')) ++n;
    if (n == b.size()) return true;
  }
  return false;
}

std::string timestamp() {
  std::time_t t = std::time(nullptr);
  std::tm tm{};
#if defined(_WIN32)
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &tm);
  return buf;
}

std::string quote_arg(const std::string& s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"') o += "\\\"";
    else o += c;
  }
  o += '"';
  return o;
}

int run_command(const std::string& cmd) {
#if defined(_WIN32)
  return std::system(cmd.c_str());
#else
  return std::system(cmd.c_str());
#endif
}

bool file_exists(const std::string& p) {
  std::error_code ec;
  return std::filesystem::is_regular_file(p, ec);
}

std::string pdf_escape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (unsigned char c : s) {
    if (c == '(' || c == ')' || c == '\\') {
      out.push_back('\\');
      out.push_back(static_cast<char>(c));
    } else if (c >= 32 && c <= 126) {
      out.push_back(static_cast<char>(c));
    } else if (c >= 160) {
      char oct[8];
      std::snprintf(oct, sizeof(oct), "\\%03o", c);
      out += oct;
    }
  }
  return out;
}

}  // namespace

bool PrintSpool::render_postscript_to_pdf(const std::vector<uint8_t>& ps_data, const std::string& pdf_path) {
  if (pdf_path.empty()) return false;
  std::error_code ec;
  auto parent = std::filesystem::path(pdf_path).parent_path();
  if (!parent.empty()) std::filesystem::create_directories(parent, ec);

  // Parse PostScript tokens (numbers, names, parenthesized strings, operators) or plain text into PDF pages
  std::vector<std::string> pages;
  std::ostringstream cur_stream;
  double cur_x = 54.0, cur_y = 770.0;
  double font_sz = 11.0;
  std::string font_tag = "/F1";  // /F1=Helvetica, /F2=Courier, /F3=Times-Roman
  bool has_ps_ops = false;
  bool page_dirty = false;

  std::string raw(reinterpret_cast<const char*>(ps_data.data()), ps_data.size());
  if (!raw.empty() && raw.back() == 0x04) raw.pop_back();
  const bool looks_like_ps = (raw.find("%!PS") != std::string::npos) ||
                             (raw.find("showpage") != std::string::npos) ||
                             (raw.find("moveto") != std::string::npos);

  if (looks_like_ps) {
    std::vector<double> num_stack;
    std::string last_str;
    std::string last_font_name;
    size_t i = 0;
    const size_t n = raw.size();
    auto pop_num = [&](double def_val = 0.0) -> double {
      if (num_stack.empty()) return def_val;
      double v = num_stack.back();
      num_stack.pop_back();
      return v;
    };
    while (i < n) {
      unsigned char ch = static_cast<unsigned char>(raw[i]);
      if (std::isspace(ch)) {
        ++i;
        continue;
      }
      if (ch == '%') {
        while (i < n && raw[i] != '\n' && raw[i] != '\r') ++i;
        continue;
      }
      if (ch == '(') {
        ++i;
        int depth = 1;
        std::string s;
        while (i < n && depth > 0) {
          char c = raw[i++];
          if (c == '\\' && i < n) {
            char esc = raw[i++];
            if (esc == 'n') s.push_back('\n');
            else if (esc == 'r') s.push_back('\r');
            else if (esc == 't') s.push_back(' ');
            else if (esc >= '0' && esc <= '7') {
              int val = esc - '0';
              for (int k = 0; k < 2 && i < n && raw[i] >= '0' && raw[i] <= '7'; ++k) {
                val = val * 8 + (raw[i++] - '0');
              }
              s.push_back(static_cast<char>(val));
            } else {
              s.push_back(esc);
            }
          } else if (c == '(') {
            ++depth;
            s.push_back('(');
          } else if (c == ')') {
            --depth;
            if (depth > 0) s.push_back(')');
          } else {
            s.push_back(c);
          }
        }
        last_str = s;
        continue;
      }
      if (ch == '{' || ch == '}' || ch == '[' || ch == ']') {
        ++i;
        continue;
      }
      if (ch == '/') {
        ++i;
        size_t start = i;
        while (i < n && !std::isspace(static_cast<unsigned char>(raw[i])) &&
               raw[i] != '(' && raw[i] != ')' && raw[i] != '/' && raw[i] != '{' && raw[i] != '}') {
          ++i;
        }
        last_font_name = raw.substr(start, i - start);
        continue;
      }
      size_t start = i;
      while (i < n && !std::isspace(static_cast<unsigned char>(raw[i])) &&
             raw[i] != '(' && raw[i] != ')' && raw[i] != '/' && raw[i] != '%' &&
             raw[i] != '{' && raw[i] != '}' && raw[i] != '[' && raw[i] != ']') {
        ++i;
      }
      std::string tok = raw.substr(start, i - start);
      char* endp = nullptr;
      double val = std::strtod(tok.c_str(), &endp);
      if (endp && *endp == '\0' && !tok.empty()) {
        num_stack.push_back(val);
        continue;
      }
      if (tok == "moveto") {
        double y = pop_num(cur_y);
        double x = pop_num(cur_x);
        cur_x = x;
        cur_y = y;
        has_ps_ops = true;
      } else if (tok == "rmoveto") {
        double dy = pop_num(0.0);
        double dx = pop_num(0.0);
        cur_x += dx;
        cur_y += dy;
        has_ps_ops = true;
      } else if (tok == "scalefont" || tok == "selectfont") {
        double sz = pop_num(11.0);
        if (sz >= 4.0 && sz <= 144.0) font_sz = sz;
        std::string fn_low = last_font_name;
        for (char& c : fn_low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (fn_low.find("courier") != std::string::npos || fn_low.find("mono") != std::string::npos) font_tag = "/F2";
        else if (fn_low.find("times") != std::string::npos) font_tag = "/F3";
        else font_tag = "/F1";
        has_ps_ops = true;
      } else if (tok == "show" || tok == "ashow" || tok == "widthshow" || tok == "awidthshow" || tok == "kshow") {
        if (tok == "ashow") { pop_num(); pop_num(); }
        else if (tok == "widthshow") { pop_num(); pop_num(); pop_num(); }
        else if (tok == "awidthshow") { pop_num(); pop_num(); pop_num(); pop_num(); pop_num(); }
        if (!last_str.empty()) {
          char cmd[128];
          std::snprintf(cmd, sizeof(cmd), "BT %s %.2f Tf %.2f %.2f Td (", font_tag.c_str(), font_sz, cur_x, cur_y);
          cur_stream << cmd << pdf_escape(last_str) << ") Tj ET\n";
          cur_x += static_cast<double>(last_str.size()) * (font_sz * 0.52);
          last_str.clear();
          page_dirty = true;
        }
        has_ps_ops = true;
      } else if (tok == "lineto") {
        double y2 = pop_num(cur_y);
        double x2 = pop_num(cur_x);
        char cmd[128];
        std::snprintf(cmd, sizeof(cmd), "%.2f %.2f m %.2f %.2f l S\n", cur_x, cur_y, x2, y2);
        cur_stream << cmd;
        cur_x = x2;
        cur_y = y2;
        page_dirty = true;
        has_ps_ops = true;
      } else if (tok == "rlineto") {
        double dy = pop_num(0.0);
        double dx = pop_num(0.0);
        char cmd[128];
        std::snprintf(cmd, sizeof(cmd), "%.2f %.2f m %.2f %.2f l S\n", cur_x, cur_y, cur_x + dx, cur_y + dy);
        cur_stream << cmd;
        cur_x += dx;
        cur_y += dy;
        page_dirty = true;
        has_ps_ops = true;
      } else if (tok == "rectfill" || tok == "rectstroke") {
        double h = pop_num(0.0);
        double w = pop_num(0.0);
        double y = pop_num(0.0);
        double x = pop_num(0.0);
        char cmd[128];
        std::snprintf(cmd, sizeof(cmd), "%.2f %.2f %.2f %.2f re %c\n", x, y, w, h, (tok == "rectfill" ? 'f' : 'S'));
        cur_stream << cmd;
        page_dirty = true;
        has_ps_ops = true;
      } else if (tok == "setgray") {
        double g = std::clamp(pop_num(0.0), 0.0, 1.0);
        char cmd[64];
        std::snprintf(cmd, sizeof(cmd), "%.3f g %.3f G\n", g, g);
        cur_stream << cmd;
      } else if (tok == "setrgbcolor") {
        double b = std::clamp(pop_num(0.0), 0.0, 1.0);
        double g = std::clamp(pop_num(0.0), 0.0, 1.0);
        double r = std::clamp(pop_num(0.0), 0.0, 1.0);
        char cmd[96];
        std::snprintf(cmd, sizeof(cmd), "%.3f %.3f %.3f rg %.3f %.3f %.3f RG\n", r, g, b, r, g, b);
        cur_stream << cmd;
      } else if (tok == "setlinewidth") {
        double w = std::max(0.1, pop_num(1.0));
        char cmd[64];
        std::snprintf(cmd, sizeof(cmd), "%.2f w\n", w);
        cur_stream << cmd;
      } else if (tok == "showpage") {
        pages.push_back(cur_stream.str());
        cur_stream.str("");
        cur_stream.clear();
        cur_x = 54.0;
        cur_y = 770.0;
        page_dirty = false;
        has_ps_ops = true;
      }
    }
    if (page_dirty || pages.empty()) {
      pages.push_back(cur_stream.str());
    }
  }

  // If plain text (or PostScript with no rendered text/graphics streams and non-empty text lines), paginate as Courier text
  if (!looks_like_ps || (!has_ps_ops && pages.size() == 1 && pages[0].empty())) {
    pages.clear();
    std::istringstream iss(raw);
    std::string line;
    std::ostringstream pg;
    double y = 780.0;
    int lines_on_page = 0;
    while (std::getline(iss, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      // Strip raw ESC/CSI sequences if any
      std::string clean;
      for (size_t k = 0; k < line.size(); ++k) {
        unsigned char c = static_cast<unsigned char>(line[k]);
        if (c == 0x1B) {
          if (k + 1 < line.size() && line[k + 1] == '[') {
            k += 2;
            while (k < line.size() && (line[k] < 0x40 || line[k] > 0x7E)) ++k;
          } else {
            ++k;
          }
          continue;
        }
        if (c == '\f') {
          pages.push_back(pg.str());
          pg.str("");
          pg.clear();
          y = 780.0;
          lines_on_page = 0;
          continue;
        }
        if (c >= 32 || c == '\t') clean.push_back(c == '\t' ? ' ' : static_cast<char>(c));
      }
      char cmd[96];
      std::snprintf(cmd, sizeof(cmd), "BT /F2 10.00 Tf 48.00 %.2f Td (", y);
      pg << cmd << pdf_escape(clean) << ") Tj ET\n";
      y -= 12.0;
      if (++lines_on_page >= 60) {
        pages.push_back(pg.str());
        pg.str("");
        pg.clear();
        y = 780.0;
        lines_on_page = 0;
      }
    }
    if (lines_on_page > 0 || pages.empty()) {
      pages.push_back(pg.str());
    }
  }

  // Assemble multi-page PDF-1.4 file
  // Object layout:
  // 1: Catalog
  // 2: Pages
  // 3: Font /F1 (Helvetica)
  // 4: Font /F2 (Courier)
  // 5: Font /F3 (Times-Roman)
  // 6 + 2*p: Page p
  // 6 + 2*p + 1: Contents stream for Page p
  const int num_pages = static_cast<int>(pages.size());
  const int total_objs = 5 + num_pages * 2;
  std::vector<size_t> offsets(total_objs + 1, 0);
  std::ostringstream pdf;
  pdf << "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";

  auto begin_obj = [&](int id) {
    offsets[id] = static_cast<size_t>(pdf.tellp());
    pdf << id << " 0 obj\n";
  };
  auto end_obj = [&]() { pdf << "endobj\n"; };

  begin_obj(1);
  pdf << "<< /Type /Catalog /Pages 2 0 R >>\n";
  end_obj();

  begin_obj(2);
  pdf << "<< /Type /Pages /Kids [ ";
  for (int p = 0; p < num_pages; ++p) pdf << (6 + p * 2) << " 0 R ";
  pdf << "] /Count " << num_pages << " >>\n";
  end_obj();

  begin_obj(3);
  pdf << "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>\n";
  end_obj();

  begin_obj(4);
  pdf << "<< /Type /Font /Subtype /Type1 /BaseFont /Courier >>\n";
  end_obj();

  begin_obj(5);
  pdf << "<< /Type /Font /Subtype /Type1 /BaseFont /Times-Roman >>\n";
  end_obj();

  for (int p = 0; p < num_pages; ++p) {
    const int page_obj = 6 + p * 2;
    const int cont_obj = page_obj + 1;
    begin_obj(page_obj);
    pdf << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] "
        << "/Resources << /Font << /F1 3 0 R /F2 4 0 R /F3 5 0 R >> >> "
        << "/Contents " << cont_obj << " 0 R >>\n";
    end_obj();

    const std::string& stream_data = pages[p];
    begin_obj(cont_obj);
    pdf << "<< /Length " << stream_data.size() << " >>\nstream\n" << stream_data << "endstream\n";
    end_obj();
  }

  const size_t xref_off = static_cast<size_t>(pdf.tellp());
  pdf << "xref\n0 " << (total_objs + 1) << "\n0000000000 65535 f \n";
  for (int id = 1; id <= total_objs; ++id) {
    char line[32];
    std::snprintf(line, sizeof(line), "%010zu 00000 n \n", offsets[id]);
    pdf << line;
  }
  pdf << "trailer\n<< /Size " << (total_objs + 1) << " /Root 1 0 R >>\n"
      << "startxref\n" << xref_off << "\n%%EOF\n";

  std::string out_bytes = pdf.str();
  std::ofstream out(pdf_path, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  out.write(out_bytes.data(), static_cast<std::streamsize>(out_bytes.size()));
  return out.good();
}

namespace {

// Built-in 8x8 ASCII bitmap font (0x20..0x7E) for Epson ESC/P, Star, HP DeskJet PCL, and Canon BJ text rendering
static const uint8_t kFont8x8[95][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, // ' '
    {0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00}, // '!'
    {0x6C,0x6C,0x24,0x00,0x00,0x00,0x00,0x00}, // '"'
    {0x6C,0x6C,0xFE,0x6C,0xFE,0x6C,0x6C,0x00}, // '#'
    {0x18,0x3E,0x60,0x3C,0x06,0x7C,0x18,0x00}, // '$'
    {0x00,0xC6,0xCC,0x18,0x30,0x66,0xC6,0x00}, // '%'
    {0x38,0x6C,0x38,0x76,0xDC,0xCC,0x76,0x00}, // '&'
    {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00}, // '\''
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00}, // '('
    {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00}, // ')'
    {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00}, // '*'
    {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00}, // '+'
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30}, // ','
    {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00}, // '-'
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, // '.'
    {0x06,0x0C,0x18,0x30,0x60,0xC0,0x80,0x00}, // '/'
    {0x3C,0x66,0x6E,0x76,0x66,0x66,0x3C,0x00}, // '0'
    {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00}, // '1'
    {0x3C,0x66,0x06,0x1C,0x30,0x66,0x7E,0x00}, // '2'
    {0x3C,0x66,0x06,0x1C,0x06,0x66,0x3C,0x00}, // '3'
    {0x1C,0x3C,0x6C,0xCC,0xFE,0x0C,0x1E,0x00}, // '4'
    {0x7E,0x60,0x7C,0x06,0x06,0x66,0x3C,0x00}, // '5'
    {0x1C,0x30,0x60,0x7C,0x66,0x66,0x3C,0x00}, // '6'
    {0x7E,0x66,0x06,0x0C,0x18,0x18,0x18,0x00}, // '7'
    {0x3C,0x66,0x66,0x3C,0x66,0x66,0x3C,0x00}, // '8'
    {0x3C,0x66,0x66,0x3E,0x06,0x0C,0x38,0x00}, // '9'
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}, // ':'
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x30}, // ';'
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00}, // '<'
    {0x00,0x00,0x7E,0x00,0x00,0x7E,0x00,0x00}, // '='
    {0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x00}, // '>'
    {0x3C,0x66,0x06,0x0C,0x18,0x00,0x18,0x00}, // '?'
    {0x3C,0x66,0x6E,0x6E,0x60,0x62,0x3C,0x00}, // '@'
    {0x18,0x3C,0x66,0x66,0x7E,0x66,0x66,0x00}, // 'A'
    {0x7C,0x66,0x66,0x7C,0x66,0x66,0x7C,0x00}, // 'B'
    {0x3C,0x66,0x60,0x60,0x60,0x66,0x3C,0x00}, // 'C'
    {0x78,0x6C,0x66,0x66,0x66,0x6C,0x78,0x00}, // 'D'
    {0x7E,0x60,0x60,0x7C,0x60,0x60,0x7E,0x00}, // 'E'
    {0x7E,0x60,0x60,0x7C,0x60,0x60,0x60,0x00}, // 'F'
    {0x3C,0x66,0x60,0x6E,0x66,0x66,0x3E,0x00}, // 'G'
    {0x66,0x66,0x66,0x7E,0x66,0x66,0x66,0x00}, // 'H'
    {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, // 'I'
    {0x1E,0x0C,0x0C,0x0C,0xCC,0xCC,0x78,0x00}, // 'J'
    {0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0x00}, // 'K'
    {0x60,0x60,0x60,0x60,0x60,0x66,0x7E,0x00}, // 'L'
    {0xC6,0xEE,0xFE,0xD6,0xC6,0xC6,0xC6,0x00}, // 'M'
    {0x66,0x76,0x7E,0x7E,0x6E,0x66,0x66,0x00}, // 'N'
    {0x3C,0x66,0x66,0x66,0x66,0x66,0x3C,0x00}, // 'O'
    {0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0x00}, // 'P'
    {0x3C,0x66,0x66,0x66,0x6A,0x6C,0x36,0x00}, // 'Q'
    {0x7C,0x66,0x66,0x7C,0x6C,0x66,0x66,0x00}, // 'R'
    {0x3C,0x66,0x60,0x3C,0x06,0x66,0x3C,0x00}, // 'S'
    {0x7E,0x5A,0x18,0x18,0x18,0x18,0x3C,0x00}, // 'T'
    {0x66,0x66,0x66,0x66,0x66,0x66,0x3C,0x00}, // 'U'
    {0x66,0x66,0x66,0x66,0x66,0x3C,0x18,0x00}, // 'V'
    {0xC6,0xC6,0xC6,0xD6,0xFE,0xEE,0xC6,0x00}, // 'W'
    {0x66,0x66,0x3C,0x18,0x3C,0x66,0x66,0x00}, // 'X'
    {0x66,0x66,0x66,0x3C,0x18,0x18,0x3C,0x00}, // 'Y'
    {0x7E,0x06,0x0C,0x18,0x30,0x60,0x7E,0x00}, // 'Z'
    {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00}, // '['
    {0xC0,0x60,0x30,0x18,0x0C,0x06,0x02,0x00}, // '\\'
    {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00}, // ']'
    {0x10,0x38,0x6C,0xC6,0x00,0x00,0x00,0x00}, // '^'
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF}, // '_'
    {0x30,0x18,0x0C,0x00,0x00,0x00,0x00,0x00}, // '`'
    {0x00,0x00,0x3C,0x06,0x3E,0x66,0x3E,0x00}, // 'a'
    {0x60,0x60,0x7C,0x66,0x66,0x66,0x7C,0x00}, // 'b'
    {0x00,0x00,0x3C,0x66,0x60,0x66,0x3C,0x00}, // 'c'
    {0x06,0x06,0x3E,0x66,0x66,0x66,0x3E,0x00}, // 'd'
    {0x00,0x00,0x3C,0x66,0x7E,0x60,0x3C,0x00}, // 'e'
    {0x1C,0x36,0x30,0x78,0x30,0x30,0x78,0x00}, // 'f'
    {0x00,0x00,0x3E,0x66,0x66,0x3E,0x06,0x7C}, // 'g'
    {0x60,0x60,0x7C,0x66,0x66,0x66,0x66,0x00}, // 'h'
    {0x18,0x00,0x38,0x18,0x18,0x18,0x3C,0x00}, // 'i'
    {0x06,0x00,0x0E,0x06,0x06,0x66,0x66,0x3C}, // 'j'
    {0x60,0x60,0x66,0x6C,0x78,0x6C,0x66,0x00}, // 'k'
    {0x38,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, // 'l'
    {0x00,0x00,0xEC,0xFE,0xD6,0xC6,0xC6,0x00}, // 'm'
    {0x00,0x00,0x7C,0x66,0x66,0x66,0x66,0x00}, // 'n'
    {0x00,0x00,0x3C,0x66,0x66,0x66,0x3C,0x00}, // 'o'
    {0x00,0x00,0x7C,0x66,0x66,0x7C,0x60,0x60}, // 'p'
    {0x00,0x00,0x3E,0x66,0x66,0x3E,0x06,0x06}, // 'q'
    {0x00,0x00,0x7C,0x66,0x60,0x60,0x60,0x00}, // 'r'
    {0x00,0x00,0x3E,0x60,0x3C,0x06,0x7C,0x00}, // 's'
    {0x30,0x30,0x7C,0x30,0x30,0x36,0x1C,0x00}, // 't'
    {0x00,0x00,0x66,0x66,0x66,0x66,0x3E,0x00}, // 'u'
    {0x00,0x00,0x66,0x66,0x66,0x3C,0x18,0x00}, // 'v'
    {0x00,0x00,0xC6,0xC6,0xD6,0xFE,0x6C,0x00}, // 'w'
    {0x00,0x00,0x66,0x3C,0x18,0x3C,0x66,0x00}, // 'x'
    {0x00,0x00,0x66,0x66,0x66,0x3E,0x06,0x7C}, // 'y'
    {0x00,0x00,0x7E,0x0C,0x18,0x30,0x7E,0x00}, // 'z'
    {0x0E,0x18,0x18,0x70,0x18,0x18,0x0E,0x00}, // '{'
    {0x18,0x18,0x18,0x18,0x18,0x18,0x18,0x00}, // '|'
    {0x70,0x18,0x18,0x0E,0x18,0x18,0x70,0x00}, // '}'
    {0x76,0xDC,0x00,0x00,0x00,0x00,0x00,0x00}, // '~'
};

struct RasterPageCanvas {
  int width = 1440;
  int height = 1980;
  bool is_color = true;
  bool dirty = false;
  std::vector<uint8_t> pixels;
  std::string text_log;

  RasterPageCanvas(int w, int h, bool color)
      : width(w), height(h), is_color(color),
        pixels(static_cast<size_t>(w) * static_cast<size_t>(h) * (color ? 3u : 1u), 255u) {}

  void blend_dot(int x, int y, uint8_t r, uint8_t g, uint8_t b, int dot_w = 1, int dot_h = 1) {
    if (r == 255u && g == 255u && b == 255u) return;
    for (int dy = 0; dy < dot_h; ++dy) {
      int py = y + dy;
      if (py < 0 || py >= height) continue;
      for (int dx = 0; dx < dot_w; ++dx) {
        int px = x + dx;
        if (px < 0 || px >= width) continue;
        dirty = true;
        if (is_color) {
          size_t idx = (static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(px)) * 3u;
          pixels[idx + 0] = static_cast<uint8_t>((static_cast<uint32_t>(pixels[idx + 0]) * r) / 255u);
          pixels[idx + 1] = static_cast<uint8_t>((static_cast<uint32_t>(pixels[idx + 1]) * g) / 255u);
          pixels[idx + 2] = static_cast<uint8_t>((static_cast<uint32_t>(pixels[idx + 2]) * b) / 255u);
        } else {
          size_t idx = static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(px);
          uint8_t lum = static_cast<uint8_t>((77u * r + 150u * g + 29u * b) >> 8);
          pixels[idx] = static_cast<uint8_t>((static_cast<uint32_t>(pixels[idx]) * lum) / 255u);
        }
      }
    }
  }

  void draw_char(int x, int y, char ch, uint8_t r, uint8_t g, uint8_t b,
                 int scale_x, int scale_y, bool bold, bool italic, bool underline) {
    unsigned char uc = static_cast<unsigned char>(ch);
    if (uc < 0x20u || uc > 0x7Eu) uc = 0x20u;
    text_log.push_back(static_cast<char>(uc));
    const uint8_t* glyph = kFont8x8[uc - 0x20u];
    for (int row = 0; row < 8; ++row) {
      uint8_t bits = glyph[row];
      int skew = italic ? ((7 - row) * scale_x) / 3 : 0;
      for (int col = 0; col < 8; ++col) {
        if ((bits & (0x80u >> col)) != 0) {
          int px = x + col * scale_x + skew;
          int py = y + row * scale_y;
          blend_dot(px, py, r, g, b, bold ? (scale_x + 1) : scale_x, scale_y);
        }
      }
    }
    if (underline) {
      blend_dot(x, y + 8 * scale_y, r, g, b, 8 * scale_x, std::max(1, scale_y / 2));
    }
  }
};

// Standard PDF 1.4 /RunLengthDecode (PackBits) encoder
std::vector<uint8_t> pdf_runlength_encode(const std::vector<uint8_t>& src) {
  std::vector<uint8_t> out;
  out.reserve(src.size() / 4 + 64);
  const size_t n = src.size();
  size_t i = 0;
  while (i < n) {
    size_t run = 1;
    while (i + run < n && run < 128u && src[i + run] == src[i]) ++run;
    if (run >= 2) {
      out.push_back(static_cast<uint8_t>(257u - run));
      out.push_back(src[i]);
      i += run;
    } else {
      size_t lit_start = i;
      size_t lit_len = 0;
      while (i < n && lit_len < 128u) {
        if (i + 2 < n && src[i] == src[i + 1] && src[i] == src[i + 2]) break;
        ++i;
        ++lit_len;
      }
      out.push_back(static_cast<uint8_t>(lit_len - 1u));
      out.insert(out.end(), src.begin() + static_cast<std::ptrdiff_t>(lit_start),
                 src.begin() + static_cast<std::ptrdiff_t>(lit_start + lit_len));
    }
  }
  out.push_back(128u);  // EOD marker
  return out;
}

bool write_raster_pages_to_pdf(const std::vector<RasterPageCanvas>& pages_in,
                               const std::string& pdf_path,
                               PrinterModel model) {
  if (pdf_path.empty()) return false;
  std::error_code ec;
  auto parent = std::filesystem::path(pdf_path).parent_path();
  if (!parent.empty()) std::filesystem::create_directories(parent, ec);

  std::vector<const RasterPageCanvas*> pages;
  for (const auto& pg : pages_in) {
    if (pg.dirty) pages.push_back(&pg);
  }
  RasterPageCanvas fallback(1440, 1980, PrintSpool::model_is_color(model));
  if (pages.empty()) {
    pages.push_back(&fallback);
  }

  // Object layout:
  // 1: Catalog
  // 2: Pages
  // 3: Font /F1 (Courier)
  // For each page p (0..num_pages-1):
  //   4 + p*3 + 0: Page object
  //   4 + p*3 + 1: Contents stream
  //   4 + p*3 + 2: Image XObject (/Im0)
  const int num_pages = static_cast<int>(pages.size());
  const int total_objs = 3 + num_pages * 3;
  std::vector<size_t> offsets(total_objs + 1, 0);
  std::string pdf;
  pdf.reserve(65536);
  pdf += "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
  pdf += "% Printer Model: ";
  pdf += PrintSpool::model_name(model);
  pdf += "\n";

  auto begin_obj = [&](int id) {
    offsets[id] = pdf.size();
    pdf += std::to_string(id) + " 0 obj\n";
  };
  auto end_obj = [&]() { pdf += "endobj\n"; };

  begin_obj(1);
  pdf += "<< /Type /Catalog /Pages 2 0 R >>\n";
  end_obj();

  begin_obj(2);
  pdf += "<< /Type /Pages /Kids [ ";
  for (int p = 0; p < num_pages; ++p) {
    pdf += std::to_string(4 + p * 3) + " 0 R ";
  }
  pdf += "] /Count " + std::to_string(num_pages) + " >>\n";
  end_obj();

  begin_obj(3);
  pdf += "<< /Type /Font /Subtype /Type1 /BaseFont /Courier >>\n";
  end_obj();

  for (int p = 0; p < num_pages; ++p) {
    const RasterPageCanvas* pg = pages[p];
    const int page_obj = 4 + p * 3;
    const int cont_obj = page_obj + 1;
    const int img_obj  = page_obj + 2;

    begin_obj(page_obj);
    pdf += "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] "
           "/Resources << /Font << /F1 3 0 R >> /XObject << /Im0 " +
           std::to_string(img_obj) + " 0 R >> >> /Contents " +
           std::to_string(cont_obj) + " 0 R >>\n";
    end_obj();

    std::ostringstream cs;
    cs << "q\n535 0 0 770 30 36 cm\n/Im0 Do\nQ\n";
    if (!pg->text_log.empty()) {
      // Invisible searchable text overlay (3 Tr = neither fill nor stroke)
      cs << "BT\n/F1 1 Tf\n3 Tr\n30 800 Td\n(" << pdf_escape(pg->text_log.substr(0, 512)) << ") Tj\nET\n";
    }
    std::string cont_str = cs.str();
    begin_obj(cont_obj);
    pdf += "<< /Length " + std::to_string(cont_str.size()) + " >>\nstream\n" + cont_str + "endstream\n";
    end_obj();

    std::vector<uint8_t> rle = pdf_runlength_encode(pg->pixels);
    const char* cspace = pg->is_color ? "/DeviceRGB" : "/DeviceGray";
    begin_obj(img_obj);
    pdf += "<< /Type /XObject /Subtype /Image /Width " + std::to_string(pg->width) +
           " /Height " + std::to_string(pg->height) +
           " /ColorSpace " + cspace +
           " /BitsPerComponent 8 /Filter /RunLengthDecode /Length " +
           std::to_string(rle.size()) + " >>\nstream\n";
    pdf.append(reinterpret_cast<const char*>(rle.data()), rle.size());
    pdf += "\nendstream\n";
    end_obj();
  }

  const size_t xref_off = pdf.size();
  pdf += "xref\n0 " + std::to_string(total_objs + 1) + "\n0000000000 65535 f \n";
  for (int id = 1; id <= total_objs; ++id) {
    char line[32];
    std::snprintf(line, sizeof(line), "%010zu 00000 n \n", offsets[id]);
    pdf += line;
  }
  pdf += "trailer\n<< /Size " + std::to_string(total_objs + 1) + " /Root 1 0 R >>\nstartxref\n" +
         std::to_string(xref_off) + "\n%%EOF\n";

  std::ofstream out(pdf_path, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  out.write(pdf.data(), static_cast<std::streamsize>(pdf.size()));
  return out.good();
}

void ribbon_code_to_rgb(uint8_t code, uint8_t& r, uint8_t& g, uint8_t& b) {
  switch (code & 7u) {
    case 0: r = 0;   g = 0;   b = 0;   break;  // Black
    case 1: r = 225; g = 15;  b = 115; break;  // Magenta
    case 2: r = 10;  g = 175; b = 235; break;  // Cyan
    case 3: r = 50;  g = 40;  b = 205; break;  // Violet (Cyan + Magenta)
    case 4: r = 248; g = 228; b = 10;  break;  // Yellow
    case 5: r = 235; g = 50;  b = 10;  break;  // Red / Orange (Magenta + Yellow)
    case 6: r = 15;  g = 175; b = 45;  break;  // Green (Cyan + Yellow)
    default: r = 0;  g = 0;   b = 0;   break;
  }
}

// Decodes TIFF PackBits stream used by HP PCL Compression Mode 2 and Canon BJ Native Raster Compression
void decode_packbits(const uint8_t* src, size_t src_len, std::vector<uint8_t>& dst, size_t max_out) {
  size_t i = 0;
  while (i < src_len && dst.size() < max_out) {
    int8_t n = static_cast<int8_t>(src[i++]);
    if (n >= 0) {
      size_t count = static_cast<size_t>(n) + 1u;
      for (size_t k = 0; k < count && i < src_len && dst.size() < max_out; ++k) {
        dst.push_back(src[i++]);
      }
    } else if (n != -128) {
      size_t count = static_cast<size_t>(1 - static_cast<int>(n));
      if (i < src_len) {
        uint8_t val = src[i++];
        for (size_t k = 0; k < count && dst.size() < max_out; ++k) {
          dst.push_back(val);
        }
      }
    }
  }
}

}  // namespace

const char* PrintSpool::model_name(PrinterModel m) {
  switch (m) {
    case PrinterModel::PostScript:       return "PostScript / Auto-Detect Laser Printer (PDF)";
    case PrinterModel::Epson9PinMono:    return "Epson 9-Pin Black & White (FX-80 / LX-800 -> PDF)";
    case PrinterModel::Epson9PinColor:   return "Epson 9-Pin Colour (JX-80 / EX-800 Colour -> PDF)";
    case PrinterModel::Epson24PinMono:   return "Epson 24-Pin Black & White (LQ-850 / LQ-570 -> PDF)";
    case PrinterModel::Epson24PinColor:  return "Epson 24-Pin Colour (LQ-860 / LQ-2550 Colour -> PDF)";
    case PrinterModel::HpDeskJet500Mono: return "HP DeskJet 500 / 510 / 520 Black & White Inkjet (PCL 3 -> PDF)";
    case PrinterModel::HpDeskJet500C:    return "HP DeskJet 500C / 540C Colour Inkjet (3-Plane CMY PCL 3 -> PDF)";
    case PrinterModel::HpDeskJet550C:    return "HP DeskJet 550C / 560C Colour Inkjet (4-Plane KCMY PCL 3 -> PDF)";
    case PrinterModel::Star9PinMono:     return "Star 9-Pin Black & White (NL-10 / LC-10 / NX-1000 -> PDF)";
    case PrinterModel::Star9PinColor:    return "Star 9-Pin Colour (LC-10 Colour / NX-1000 Rainbow -> PDF)";
    case PrinterModel::Star24PinMono:    return "Star 24-Pin Black & White (LC-24-10 / LC-24-200 -> PDF)";
    case PrinterModel::Star24PinColor:   return "Star 24-Pin Colour (LC-24-200 Colour / XB-24-10 -> PDF)";
    case PrinterModel::CanonBj10:        return "Canon BJ-10 / BJ-10e / BJ-10ex Bubble Jet (360 DPI -> PDF)";
    case PrinterModel::CanonBj200:       return "Canon BJ-200 / BJ-200e / BJ-200ex Bubble Jet (360 DPI -> PDF)";
    default:                             return "PostScript / Auto-Detect Printer (PDF)";
  }
}

bool PrintSpool::model_is_color(PrinterModel m) {
  return m == PrinterModel::Epson9PinColor ||
         m == PrinterModel::Epson24PinColor ||
         m == PrinterModel::HpDeskJet500C ||
         m == PrinterModel::HpDeskJet550C ||
         m == PrinterModel::Star9PinColor ||
         m == PrinterModel::Star24PinColor;
}

bool PrintSpool::model_is_24pin(PrinterModel m) {
  return m == PrinterModel::Epson24PinMono ||
         m == PrinterModel::Epson24PinColor ||
         m == PrinterModel::Star24PinMono ||
         m == PrinterModel::Star24PinColor ||
         m == PrinterModel::CanonBj10 ||
         m == PrinterModel::CanonBj200;
}

bool PrintSpool::model_is_pcl(PrinterModel m) {
  return m == PrinterModel::HpDeskJet500Mono ||
         m == PrinterModel::HpDeskJet500C ||
         m == PrinterModel::HpDeskJet550C;
}

bool PrintSpool::model_is_escp(PrinterModel m) {
  return m == PrinterModel::Epson9PinMono ||
         m == PrinterModel::Epson9PinColor ||
         m == PrinterModel::Epson24PinMono ||
         m == PrinterModel::Epson24PinColor ||
         m == PrinterModel::Star9PinMono ||
         m == PrinterModel::Star9PinColor ||
         m == PrinterModel::Star24PinMono ||
         m == PrinterModel::Star24PinColor;
}

bool PrintSpool::model_is_canon_bj(PrinterModel m) {
  return m == PrinterModel::CanonBj10 ||
         m == PrinterModel::CanonBj200;
}

// ============================================================================
// Epson 9-Pin / 24-Pin (B&W and Colour) & Star 9-Pin / 24-Pin (B&W and Colour)
// ESC/P & ESC/P2 Dot-Matrix Printer Emulation to PDF
// ============================================================================
bool PrintSpool::render_escp_to_pdf(const std::vector<uint8_t>& data, const std::string& pdf_path,
                                    PrinterModel model) {
  const bool color_cap = model_is_color(model);
  const bool pin24 = model_is_24pin(model);
  // Canvas is 1440 x 1980 (180 DPI x 8.0" x 11.0")
  constexpr int kCanvasW = 1440;
  constexpr int kCanvasH = 1980;
  constexpr int kLeftMargin = 36;
  constexpr int kTopMargin = 36;

  std::vector<RasterPageCanvas> pages;
  pages.emplace_back(kCanvasW, kCanvasH, color_cap);

  int cur_x = kLeftMargin;
  int cur_y = kTopMargin;
  int line_feed_px = 30;  // 1/6" at 180 DPI = 30 px
  uint8_t rib_r = 0, rib_g = 0, rib_b = 0;
  bool bold = false;
  bool italic = false;
  bool underline = false;
  bool double_w = false;
  bool condensed = false;
  bool elite = false;

  auto new_page = [&]() {
    pages.emplace_back(kCanvasW, kCanvasH, color_cap);
    cur_x = kLeftMargin;
    cur_y = kTopMargin;
  };

  auto render_bit_image = [&](int mode, int n_cols, const uint8_t* bytes, size_t avail) -> size_t {
    int bytes_per_col = 1;
    int col_dpi = 60;
    int pin_h = 3;  // 8-pin at 60/72 DPI -> 3 canvas pixels per pin (24 px tall band = 8/60" at 180 DPI)
    if (mode >= 32 && mode <= 40) {
      bytes_per_col = 3;  // 24-pin (3 bytes = 24 vertical pins per column)
      pin_h = 1;          // 1/180" per pin
      if (mode == 32) col_dpi = 60;
      else if (mode == 33) col_dpi = 120;
      else if (mode == 38) col_dpi = 90;
      else if (mode == 39) col_dpi = 180;
      else if (mode == 40) col_dpi = 360;
    } else if (mode >= 71 && mode <= 73) {
      bytes_per_col = 6;  // 48-nozzle ESC/P2 / Canon BJ
      pin_h = 1;
      col_dpi = (mode == 71) ? 180 : 360;
    } else if (mode == 100) {
      bytes_per_col = 2;  // ESC ^ 9-pin mode (9 vertical pins)
      pin_h = 3;
      col_dpi = 60;
    } else {
      bytes_per_col = 1;  // 8-pin modes 0..6
      pin_h = 3;
      if (mode == 0) col_dpi = 60;
      else if (mode == 1 || mode == 2) col_dpi = 120;
      else if (mode == 3) col_dpi = 240;
      else if (mode == 4) col_dpi = 80;
      else if (mode == 5) col_dpi = 72;
      else if (mode == 6) col_dpi = 90;
    }

    size_t needed = static_cast<size_t>(n_cols) * static_cast<size_t>(bytes_per_col);
    size_t actual_bytes = std::min(needed, avail);
    int actual_cols = static_cast<int>(actual_bytes / static_cast<size_t>(bytes_per_col));
    int dot_w = std::max(1, 180 / col_dpi);

    for (int col = 0; col < actual_cols; ++col) {
      int px = cur_x + (col * 180) / col_dpi;
      const uint8_t* cptr = bytes + static_cast<size_t>(col * bytes_per_col);
      for (int b = 0; b < bytes_per_col; ++b) {
        uint8_t mask = cptr[b];
        int max_bit = (mode == 100 && b == 1) ? 1 : 8;
        for (int bit = 0; bit < max_bit; ++bit) {
          if ((mask & (0x80u >> bit)) != 0) {
            int pin_idx = b * 8 + bit;
            int py = cur_y + pin_idx * pin_h;
            pages.back().blend_dot(px, py, rib_r, rib_g, rib_b, dot_w, pin_h);
          }
        }
      }
    }
    cur_x += (actual_cols * 180) / col_dpi;
    return needed;
  };

  size_t i = 0;
  const size_t n = data.size();
  while (i < n) {
    uint8_t b = data[i++];
    if (b == 0x0Du) {  // CR
      cur_x = kLeftMargin;
    } else if (b == 0x0Au) {  // LF
      cur_y += line_feed_px;
      if (cur_y >= kCanvasH - 36) new_page();
    } else if (b == 0x0Cu) {  // FF
      new_page();
    } else if (b == 0x0Eu) {  // SO (Double-width on for 1 line)
      double_w = true;
    } else if (b == 0x14u) {  // DC4 (Double-width off)
      double_w = false;
    } else if (b == 0x0Fu) {  // SI (Condensed on)
      condensed = true;
    } else if (b == 0x12u) {  // DC2 (Condensed off)
      condensed = false;
    } else if (b == 0x1Bu && i < n) {  // ESC
      uint8_t cmd = data[i++];
      switch (cmd) {
        case '@':  // Reset printer
          cur_x = kLeftMargin;
          line_feed_px = 30;
          rib_r = rib_g = rib_b = 0;
          bold = italic = underline = double_w = condensed = elite = false;
          break;
        case 'r':  // ESC r n: Select Ribbon Colour (0=Black, 1=Magenta, 2=Cyan, 3=Violet, 4=Yellow, 5=Red, 6=Green)
          if (i < n) {
            ribbon_code_to_rgb(data[i++], rib_r, rib_g, rib_b);
          }
          break;
        case 'K':  // ESC K nL nH (60 DPI 8-pin)
        case 'L':  // ESC L nL nH (120 DPI 8-pin)
        case 'Y':  // ESC Y nL nH (120 DPI high-speed 8-pin)
        case 'Z':  // ESC Z nL nH (240 DPI 8-pin)
          if (i + 1 < n) {
            int cols = data[i] | (static_cast<int>(data[i + 1]) << 8);
            i += 2;
            int m = (cmd == 'K') ? 0 : ((cmd == 'L') ? 1 : ((cmd == 'Y') ? 2 : 3));
            size_t adv = render_bit_image(m, cols, data.data() + i, n - i);
            i = std::min(n, i + adv);
          }
          break;
        case '*':  // ESC * m nL nH (8-pin, 24-pin, or 48-nozzle bit image)
          if (i + 2 < n) {
            int m = data[i];
            int cols = data[i + 1] | (static_cast<int>(data[i + 2]) << 8);
            i += 3;
            size_t adv = render_bit_image(m, cols, data.data() + i, n - i);
            i = std::min(n, i + adv);
          }
          break;
        case '^':  // ESC ^ m nL nH (9-pin bit image, 2 bytes/col)
          if (i + 2 < n) {
            int cols = data[i + 1] | (static_cast<int>(data[i + 2]) << 8);
            i += 3;
            size_t adv = render_bit_image(100, cols, data.data() + i, n - i);
            i = std::min(n, i + adv);
          }
          break;
        case '[':  // ESC [ g nL nH m (IBM Proprinter X24E / Canon BJ AGM bit image)
          if (i < n && data[i] == 'g' && i + 3 < n) {
            int count = data[i + 1] | (static_cast<int>(data[i + 2]) << 8);
            int m = data[i + 3];
            i += 4;
            int data_bytes = std::max(0, count - 1);
            int bpc = (m >= 8) ? 3 : 1;
            int cols = data_bytes / bpc;
            int em = (m >= 8) ? ((m == 12) ? 40 : ((m == 11) ? 39 : ((m == 9) ? 33 : 32))) : (m & 3);
            render_bit_image(em, cols, data.data() + i, std::min<size_t>(data_bytes, n - i));
            i = std::min(n, i + static_cast<size_t>(data_bytes));
          }
          break;
        case '0':  // 1/8" line spacing (22.5 px at 180 DPI)
          line_feed_px = 22;
          break;
        case '1':  // 7/72" line spacing (17.5 px at 180 DPI)
          line_feed_px = 18;
          break;
        case '2':  // 1/6" line spacing (30 px at 180 DPI)
          line_feed_px = 30;
          break;
        case '3':  // ESC 3 n: n/216" (9-pin) or n/180" (24-pin) line spacing
          if (i < n) {
            int v = data[i++];
            line_feed_px = pin24 ? std::max(1, v) : std::max(1, (v * 180 + 108) / 216);
          }
          break;
        case 'A':  // ESC A n: n/72" (9-pin) or n/60" (24-pin) line spacing
          if (i < n) {
            int v = data[i++];
            line_feed_px = pin24 ? std::max(1, v * 3) : std::max(1, (v * 180 + 36) / 72);
          }
          break;
        case '+':  // ESC + n: n/360" line spacing (ESC/P2 & Canon BJ)
          if (i < n) {
            int v = data[i++];
            line_feed_px = std::max(1, (v + 1) / 2);
          }
          break;
        case 'J':  // ESC J n: Immediate paper advance by n/216" (9-pin) or n/180" (24-pin)
          if (i < n) {
            int v = data[i++];
            cur_y += pin24 ? v : ((v * 180 + 108) / 216);
            if (cur_y >= kCanvasH - 36) new_page();
          }
          break;
        case '$':  // ESC $ nL nH: Absolute horizontal position in 1/60" units
          if (i + 1 < n) {
            int pos = data[i] | (static_cast<int>(data[i + 1]) << 8);
            i += 2;
            cur_x = kLeftMargin + pos * 3;
          }
          break;
        case '\\':  // ESC \ nL nH: Relative horizontal position
          if (i + 1 < n) {
            int16_t rel = static_cast<int16_t>(data[i] | (static_cast<uint16_t>(data[i + 1]) << 8));
            i += 2;
            cur_x = std::clamp(cur_x + static_cast<int>(rel), kLeftMargin, kCanvasW - 16);
          }
          break;
        case 'E': bold = true; break;
        case 'F': bold = false; break;
        case 'G': bold = true; break;
        case 'H': bold = false; break;
        case '4': italic = true; break;
        case '5': italic = false; break;
        case 'M': elite = true; break;
        case 'P': elite = false; break;
        case '-':
          if (i < n) underline = (data[i++] & 1u) != 0;
          break;
        case 'W':
          if (i < n) double_w = (data[i++] & 1u) != 0;
          break;
        case 'x':
        case 'I':
        case 'R':
        case 't':
        case 'S':
          if (i < n) ++i;  // 1-byte argument commands
          break;
        case '(':  // ESC/P2 extended command: ESC ( c nL nH <payload>
          if (i + 2 < n) {
            uint8_t sub = data[i];
            int plen = data[i + 1] | (static_cast<int>(data[i + 2]) << 8);
            i += 3;
            if ((sub == 'V' || sub == 'v') && plen >= 2 && i + 1 < n) {
              int16_t v = static_cast<int16_t>(data[i] | (static_cast<uint16_t>(data[i + 1]) << 8));
              if (sub == 'V') cur_y = kTopMargin + std::max(0, static_cast<int>(v));
              else cur_y += v;
              if (cur_y >= kCanvasH - 36) new_page();
            }
            i = std::min(n, i + static_cast<size_t>(plen));
          }
          break;
        default:
          break;
      }
    } else if (b >= 0x20u && b <= 0x7Eu) {
      int char_w = condensed ? 10 : (elite ? 15 : 18);  // 17 CPI = 10px, 12 CPI = 15px, 10 CPI = 18px at 180 DPI
      if (double_w) char_w *= 2;
      int sx = std::max(1, char_w / 8);
      int sy = 3;  // 24 px character cell height at 180 DPI
      if (cur_x + char_w > kCanvasW - kLeftMargin) {
        cur_x = kLeftMargin;
        cur_y += line_feed_px;
        if (cur_y >= kCanvasH - 36) new_page();
      }
      pages.back().draw_char(cur_x, cur_y, static_cast<char>(b), rib_r, rib_g, rib_b,
                             sx, sy, bold, italic, underline);
      cur_x += char_w;
    }
  }

  return write_raster_pages_to_pdf(pages, pdf_path, model);
}

// ============================================================================
// HP DeskJet 500 / 510 / 520 (B&W) & HP DeskJet 500C / 540C / 550C / 560C (Colour)
// HP PCL 3 Inkjet Printer Emulation to PDF (75 / 100 / 150 / 300 DPI, Modes 0..3,
// 1-Plane K, 3-Plane CMY, 4-Plane KCMY, and 3-Plane RGB)
// ============================================================================
bool PrintSpool::render_pcl_to_pdf(const std::vector<uint8_t>& data, const std::string& pdf_path,
                                   PrinterModel model) {
  const bool color_cap = model_is_color(model);
  // Canvas is 1200 x 1650 (150 DPI x 8.0" x 11.0")
  constexpr int kCanvasW = 1200;
  constexpr int kCanvasH = 1650;
  constexpr int kLeftMargin = 30;
  constexpr int kTopMargin = 30;

  std::vector<RasterPageCanvas> pages;
  pages.emplace_back(kCanvasW, kCanvasH, color_cap);

  int cur_x = kLeftMargin;
  int cur_y = kTopMargin;
  int line_feed_px = 25;  // 1/6" at 150 DPI = 25 px
  int raster_dpi = 300;
  int num_planes = (model == PrinterModel::HpDeskJet550C) ? 4 : (model == PrinterModel::HpDeskJet500C ? 3 : 1);
  bool planes_k_first = (model == PrinterModel::HpDeskJet550C);
  bool planes_rgb = false;
  int comp_mode = 0;  // 0=Unencoded, 1=RLE, 2=TIFF PackBits, 3=Delta Row
  int cur_plane = 0;
  bool bold = false;
  bool italic = false;
  bool underline = false;
  std::vector<uint8_t> plane_rows[4];
  std::vector<uint8_t> seed_rows[4];

  for (int p = 0; p < 4; ++p) {
    plane_rows[p].assign(300, 0);
    seed_rows[p].assign(300, 0);
  }

  auto new_page = [&]() {
    pages.emplace_back(kCanvasW, kCanvasH, color_cap);
    cur_x = kLeftMargin;
    cur_y = kTopMargin;
    cur_plane = 0;
    for (int p = 0; p < 4; ++p) {
      std::fill(plane_rows[p].begin(), plane_rows[p].end(), 0);
      std::fill(seed_rows[p].begin(), seed_rows[p].end(), 0);
    }
  };

  auto decode_pcl_row = [&](int plane, const uint8_t* src, size_t len) {
    int p = plane & 3;
    std::vector<uint8_t>& dst = plane_rows[p];
    if (comp_mode == 3) {
      // Mode 3: Delta Row Compression modifies seed_rows[p]
      dst = seed_rows[p];
      size_t idx = 0;
      size_t si = 0;
      while (si < len) {
        uint8_t cmd = src[si++];
        size_t repl_cnt = static_cast<size_t>((cmd >> 5) & 7u) + 1u;
        size_t off = static_cast<size_t>(cmd & 31u);
        if (off == 31u) {
          while (si < len) {
            uint8_t ext = src[si++];
            off += ext;
            if (ext != 255u) break;
          }
        }
        idx += off;
        if (idx + repl_cnt > dst.size()) dst.resize(idx + repl_cnt, 0);
        for (size_t k = 0; k < repl_cnt && si < len; ++k) {
          dst[idx++] = src[si++];
        }
      }
      seed_rows[p] = dst;
      return;
    }

    dst.clear();
    if (comp_mode == 0) {
      dst.insert(dst.end(), src, src + len);
    } else if (comp_mode == 1) {
      // Mode 1: RLE (repeat_count, byte) pairs
      for (size_t si = 0; si + 1 < len && dst.size() < 600u; si += 2) {
        size_t rep = static_cast<size_t>(src[si]) + 1u;
        uint8_t val = src[si + 1];
        dst.insert(dst.end(), rep, val);
      }
    } else if (comp_mode == 2) {
      decode_packbits(src, len, dst, 600u);
    }
    seed_rows[p] = dst;
  };

  auto flush_pcl_raster_row = [&]() {
    size_t max_bytes = 0;
    for (int p = 0; p < num_planes; ++p) {
      max_bytes = std::max(max_bytes, plane_rows[p].size());
    }
    int dot_scale = std::max(1, 150 / std::max(75, raster_dpi));
    for (size_t b_idx = 0; b_idx < max_bytes; ++b_idx) {
      uint8_t b0 = (b_idx < plane_rows[0].size()) ? plane_rows[0][b_idx] : 0u;
      uint8_t b1 = (b_idx < plane_rows[1].size()) ? plane_rows[1][b_idx] : 0u;
      uint8_t b2 = (b_idx < plane_rows[2].size()) ? plane_rows[2][b_idx] : 0u;
      uint8_t b3 = (b_idx < plane_rows[3].size()) ? plane_rows[3][b_idx] : 0u;
      if ((b0 | b1 | b2 | b3) == 0u) continue;
      for (int bit = 0; bit < 8; ++bit) {
        uint8_t m = static_cast<uint8_t>(0x80u >> bit);
        int src_x = static_cast<int>(b_idx * 8u + static_cast<size_t>(bit));
        int px = cur_x + (src_x * 150) / std::max(75, raster_dpi);
        bool k_on = false, c_on = false, m_on = false, y_on = false;
        if (num_planes == 1) {
          k_on = (b0 & m) != 0;
        } else if (planes_rgb) {
          c_on = (b0 & m) == 0;
          m_on = (b1 & m) == 0;
          y_on = (b2 & m) == 0;
        } else if (num_planes == 3 || !planes_k_first) {
          c_on = (b0 & m) != 0;
          m_on = (b1 & m) != 0;
          y_on = (b2 & m) != 0;
        } else {
          k_on = (b0 & m) != 0;
          c_on = (b1 & m) != 0;
          m_on = (b2 & m) != 0;
          y_on = (b3 & m) != 0;
        }
        if (!k_on && !c_on && !m_on && !y_on) continue;
        uint8_t r = 255u, g = 255u, b = 255u;
        if (k_on) {
          r = g = b = 0u;
        } else {
          if (c_on) { r = 15u;  g = std::min<uint8_t>(g, 185u); }
          if (m_on) { g = 15u;  b = std::min<uint8_t>(b, 130u); }
          if (y_on) { b = 15u; }
          if (c_on && m_on && !y_on) { r = 40u; g = 35u; b = 210u; }
          if (c_on && y_on && !m_on) { r = 15u; g = 175u; b = 40u; }
          if (m_on && y_on && !c_on) { r = 230u; g = 35u; b = 15u; }
          if (c_on && m_on && y_on)  { r = 25u; g = 25u; b = 25u; }
        }
        pages.back().blend_dot(px, cur_y, r, g, b, dot_scale, dot_scale);
      }
    }
    for (int p = 0; p < 4; ++p) plane_rows[p].clear();
    cur_plane = 0;
    cur_y += dot_scale;
    if (cur_y >= kCanvasH - 30) new_page();
  };

  size_t i = 0;
  const size_t n = data.size();
  while (i < n) {
    uint8_t b = data[i++];
    if (b == 0x0Du) {
      cur_x = kLeftMargin;
    } else if (b == 0x0Au) {
      cur_y += line_feed_px;
      if (cur_y >= kCanvasH - 30) new_page();
    } else if (b == 0x0Cu) {
      new_page();
    } else if (b == 0x1Bu && i < n) {
      uint8_t c1 = data[i++];
      if (c1 == 'E') {  // ESC E: Printer Reset
        cur_x = kLeftMargin;
        cur_y = kTopMargin;
        comp_mode = 0;
        cur_plane = 0;
        bold = italic = underline = false;
      } else if ((c1 == '*' || c1 == '&' || c1 == '(' || c1 == ')') && i < n) {
        uint8_t grp = data[i++];
        while (i < n) {
          int sign = 1;
          if (data[i] == '+') { sign = 1; ++i; }
          else if (data[i] == '-') { sign = -1; ++i; }
          int val = 0;
          while (i < n && std::isdigit(data[i])) {
            val = val * 10 + (data[i++] - '0');
          }
          if (i < n && data[i] == '.') {
            ++i;
            while (i < n && std::isdigit(data[i])) ++i;
          }
          val *= sign;
          if (i >= n) break;
          uint8_t term = data[i++];
          uint8_t up = static_cast<uint8_t>(std::toupper(term));

          if (c1 == '*' && grp == 't' && up == 'R') {
            if (val >= 75 && val <= 600) raster_dpi = val;
          } else if (c1 == '*' && grp == 'r') {
            if (up == 'U') {
              if (val == -4 || val == 4) { num_planes = 4; planes_k_first = true; planes_rgb = false; }
              else if (val == -3) { num_planes = 3; planes_k_first = false; planes_rgb = false; }
              else if (val == 3) { num_planes = 3; planes_k_first = false; planes_rgb = true; }
              else { num_planes = 1; planes_k_first = true; planes_rgb = false; }
            } else if (up == 'A') {
              cur_plane = 0;
              for (int p = 0; p < 4; ++p) {
                plane_rows[p].clear();
                seed_rows[p].assign(300, 0);
              }
            } else if (up == 'B' || up == 'C') {
              cur_plane = 0;
            }
          } else if (c1 == '*' && grp == 'b') {
            if (up == 'M') {
              comp_mode = std::clamp(val, 0, 3);
            } else if (up == 'Y') {
              int skip = std::max(0, val);
              cur_y += std::max(1, (skip * 150) / std::max(75, raster_dpi));
              for (int p = 0; p < 4; ++p) std::fill(seed_rows[p].begin(), seed_rows[p].end(), 0);
              if (cur_y >= kCanvasH - 30) new_page();
            } else if (up == 'V' || up == 'W') {
              size_t count = static_cast<size_t>(std::max(0, val));
              size_t avail = std::min(count, n - i);
              decode_pcl_row(cur_plane, data.data() + i, avail);
              i += avail;
              if (up == 'V') {
                cur_plane = (cur_plane + 1) % std::max(1, num_planes);
              } else {
                flush_pcl_raster_row();
              }
            }
          } else if (c1 == '*' && grp == 'p') {
            if (up == 'X') cur_x = kLeftMargin + (std::max(0, val) * 150) / 300;
            else if (up == 'Y') cur_y = kTopMargin + (std::max(0, val) * 150) / 300;
          } else if (c1 == '&' && grp == 'l') {
            if (up == 'D' && val > 0) line_feed_px = std::max(4, 150 / val);
          } else if (c1 == '&' && grp == 'd') {
            if (up == 'D') underline = true;
            else if (up == '@') underline = false;
          } else if (c1 == '(' && grp == 's') {
            if (up == 'B') bold = (val > 0);
            else if (up == 'S') italic = (val == 1);
          }

          if (term >= 'A' && term <= 'Z') break;
          if (term == '@') break;
        }
      }
    } else if (b >= 0x20u && b <= 0x7Eu) {
      int char_w = 15;  // 10 CPI at 150 DPI
      if (cur_x + char_w > kCanvasW - kLeftMargin) {
        cur_x = kLeftMargin;
        cur_y += line_feed_px;
        if (cur_y >= kCanvasH - 30) new_page();
      }
      pages.back().draw_char(cur_x, cur_y, static_cast<char>(b), 0, 0, 0,
                             2, 2, bold, italic, underline);
      cur_x += char_w;
    }
  }

  return write_raster_pages_to_pdf(pages, pdf_path, model);
}

// ============================================================================
// Canon BJ-10 / BJ-10e / BJ-10ex & Canon BJ-200 / BJ-200e / BJ-200ex
// 360x360 DPI 64-Nozzle Bubble Jet Printer Emulation to PDF
// Supports:
//  1. Canon Native Bubble Jet Raster Mode (ESC [ K, ESC ( G, ESC ( b, ESC ( d, ESC ( e, ESC ( A)
//  2. IBM Proprinter X24E / AGM 24-Pin / 48-Nozzle Mode (ESC [ g nL nH m)
//  3. Epson LQ-850 / ESC/P2 24-Pin & 48-Nozzle Mode (ESC * m nL nH, ESC K/L/Y/Z, ESC + n, ESC J n)
// ============================================================================
bool PrintSpool::render_canon_bj_to_pdf(const std::vector<uint8_t>& data, const std::string& pdf_path,
                                        PrinterModel model) {
  constexpr int kCanvasW = 1440;
  constexpr int kCanvasH = 1980;
  constexpr int kLeftMargin = 36;
  constexpr int kTopMargin = 36;

  std::vector<RasterPageCanvas> pages;
  pages.emplace_back(kCanvasW, kCanvasH, false);  // Canon BJ-10 & BJ-200 are 360 DPI Monochrome Bubble Jets

  int cur_x = kLeftMargin;
  int cur_y = kTopMargin;
  int line_feed_px = 30;
  int raster_dpi_x = 360;
  int raster_dpi_y = 360;
  bool bj_packbits = true;  // Canon BJ native ESC ( A defaults to PackBits unless ESC ( b sets 0
  bool bold = false;
  bool italic = false;
  bool underline = false;

  auto new_page = [&]() {
    pages.emplace_back(kCanvasW, kCanvasH, false);
    cur_x = kLeftMargin;
    cur_y = kTopMargin;
  };

  size_t i = 0;
  const size_t n = data.size();
  while (i < n) {
    uint8_t b = data[i++];
    if (b == 0x0Du) {
      cur_x = kLeftMargin;
    } else if (b == 0x0Au) {
      cur_y += line_feed_px;
      if (cur_y >= kCanvasH - 36) new_page();
    } else if (b == 0x0Cu) {
      new_page();
    } else if (b == 0x1Bu && i < n) {
      uint8_t cmd = data[i++];
      if (cmd == '(' && i + 2 < n) {
        uint8_t sub = data[i];
        int plen = data[i + 1] | (static_cast<int>(data[i + 2]) << 8);
        i += 3;
        size_t avail = std::min<size_t>(static_cast<size_t>(plen), n - i);
        const uint8_t* p = data.data() + i;
        if (sub == 'b' && avail >= 1) {
          bj_packbits = (p[0] != 0);
        } else if (sub == 'd' && avail >= 4) {
          int dy = (static_cast<int>(p[0]) << 8) | p[1];
          int dx = (static_cast<int>(p[2]) << 8) | p[3];
          if (dx >= 60 && dx <= 720) raster_dpi_x = dx;
          if (dy >= 60 && dy <= 720) raster_dpi_y = dy;
        } else if (sub == 'e' && avail >= 2) {
          int skip = (static_cast<int>(p[0]) << 8) | p[1];
          cur_y += std::max(1, (skip * 180 + (raster_dpi_y / 2)) / std::max(60, raster_dpi_y));
          if (cur_y >= kCanvasH - 36) new_page();
        } else if (sub == 'A' && avail >= 1) {
          // Canon BJ Raster Line: ESC ( A nL nH [optional 'K'/'C'/'M'/'Y'] <PackBits or Raw bytes>
          size_t off = 0;
          if (avail >= 2 && (p[0] == 'K' || p[0] == 'C' || p[0] == 'M' || p[0] == 'Y')) {
            off = 1;
          }
          std::vector<uint8_t> row_bytes;
          if (bj_packbits) {
            decode_packbits(p + off, avail - off, row_bytes, 600u);
          } else {
            row_bytes.assign(p + off, p + avail);
          }
          for (size_t bi = 0; bi < row_bytes.size(); ++bi) {
            uint8_t mask = row_bytes[bi];
            if (mask == 0u) continue;
            for (int bit = 0; bit < 8; ++bit) {
              if ((mask & (0x80u >> bit)) != 0) {
                int src_x = static_cast<int>(bi * 8u + static_cast<size_t>(bit));
                int px = cur_x + (src_x * 180) / std::max(60, raster_dpi_x);
                pages.back().blend_dot(px, cur_y, 0, 0, 0, 1, 1);
              }
            }
          }
          cur_y += 1;
          if (cur_y >= kCanvasH - 36) new_page();
        } else if ((sub == 'V' || sub == 'v') && avail >= 2) {
          int16_t v = static_cast<int16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
          if (sub == 'V') cur_y = kTopMargin + std::max(0, static_cast<int>(v));
          else cur_y += v;
          if (cur_y >= kCanvasH - 36) new_page();
        }
        i += avail;
      } else {
        // Delegate standard IBM Proprinter X24E (ESC [ g) and Epson LQ ESC/P2 commands to render_escp_to_pdf
        // if no native Canon ESC ( A raster commands are used, or handle inline:
        if (cmd == '[') {
          if (i < n && data[i] == 'K' && i + 2 < n) {
            int plen = data[i + 1] | (static_cast<int>(data[i + 2]) << 8);
            i = std::min(n, i + 3 + static_cast<size_t>(plen));
          } else if (i < n && data[i] == 'g' && i + 3 < n) {
            int count = data[i + 1] | (static_cast<int>(data[i + 2]) << 8);
            int m = data[i + 3];
            i += 4;
            int data_bytes = std::max(0, count - 1);
            int bpc = (m >= 8) ? 3 : 1;
            int cols = data_bytes / bpc;
            int col_dpi = (m == 12) ? 360 : ((m == 11) ? 180 : ((m == 9 || m == 1 || m == 2) ? 120 : 60));
            int pin_h = (bpc == 3) ? 1 : 3;
            size_t avail = std::min<size_t>(static_cast<size_t>(data_bytes), n - i);
            int actual_cols = static_cast<int>(avail / static_cast<size_t>(bpc));
            for (int c = 0; c < actual_cols; ++c) {
              int px = cur_x + (c * 180) / col_dpi;
              for (int by = 0; by < bpc; ++by) {
                uint8_t mask = data[i + static_cast<size_t>(c * bpc + by)];
                for (int bit = 0; bit < 8; ++bit) {
                  if ((mask & (0x80u >> bit)) != 0) {
                    pages.back().blend_dot(px, cur_y + (by * 8 + bit) * pin_h, 0, 0, 0,
                                           std::max(1, 180 / col_dpi), pin_h);
                  }
                }
              }
            }
            cur_x += (actual_cols * 180) / col_dpi;
            i += avail;
          }
        } else if (cmd == '*' && i + 2 < n) {
          int m = data[i];
          int cols = data[i + 1] | (static_cast<int>(data[i + 2]) << 8);
          i += 3;
          int bpc = (m >= 71) ? 6 : ((m >= 32) ? 3 : 1);
          int col_dpi = (m == 40 || m == 72 || m == 73) ? 360 : ((m == 39 || m == 71) ? 180 : ((m == 33 || m == 1 || m == 2) ? 120 : 60));
          int pin_h = (bpc >= 3) ? 1 : 3;
          size_t needed = static_cast<size_t>(cols) * static_cast<size_t>(bpc);
          size_t avail = std::min(needed, n - i);
          int actual_cols = static_cast<int>(avail / static_cast<size_t>(bpc));
          for (int c = 0; c < actual_cols; ++c) {
            int px = cur_x + (c * 180) / col_dpi;
            for (int by = 0; by < bpc; ++by) {
              uint8_t mask = data[i + static_cast<size_t>(c * bpc + by)];
              for (int bit = 0; bit < 8; ++bit) {
                if ((mask & (0x80u >> bit)) != 0) {
                  pages.back().blend_dot(px, cur_y + (by * 8 + bit) * pin_h, 0, 0, 0,
                                         std::max(1, 180 / col_dpi), pin_h);
                }
              }
            }
          }
          cur_x += (actual_cols * 180) / col_dpi;
          i = std::min(n, i + needed);
        } else if (cmd == 'J' && i < n) {
          int v = data[i++];
          cur_y += v;
          if (cur_y >= kCanvasH - 36) new_page();
        } else if (cmd == '3' && i < n) {
          line_feed_px = std::max(1, static_cast<int>(data[i++]));
        } else if (cmd == '+' && i < n) {
          line_feed_px = std::max(1, (static_cast<int>(data[i++]) + 1) / 2);
        } else if (cmd == 'E' || cmd == 'G') {
          bold = true;
        } else if (cmd == 'F' || cmd == 'H') {
          bold = false;
        } else if (cmd == '4') {
          italic = true;
        } else if (cmd == '5') {
          italic = false;
        } else if (cmd == '-' && i < n) {
          underline = (data[i++] & 1u) != 0;
        }
      }
    } else if (b >= 0x20u && b <= 0x7Eu) {
      int char_w = 18;
      if (cur_x + char_w > kCanvasW - kLeftMargin) {
        cur_x = kLeftMargin;
        cur_y += line_feed_px;
        if (cur_y >= kCanvasH - 36) new_page();
      }
      pages.back().draw_char(cur_x, cur_y, static_cast<char>(b), 0, 0, 0,
                             2, 3, bold, italic, underline);
      cur_x += char_w;
    }
  }

  return write_raster_pages_to_pdf(pages, pdf_path, model);
}

bool PrintSpool::render_job_to_pdf(const std::vector<uint8_t>& data, const std::string& pdf_path,
                                   PrinterModel model) {
  if (model_is_escp(model)) {
    return render_escp_to_pdf(data, pdf_path, model);
  }
  if (model_is_pcl(model)) {
    return render_pcl_to_pdf(data, pdf_path, model);
  }
  if (model_is_canon_bj(model)) {
    return render_canon_bj_to_pdf(data, pdf_path, model);
  }

  // Auto-detect ESC/P, HP PCL 3, or Canon BJ if model == PrinterModel::PostScript and stream has ESC sequences
  bool has_ps_header = (data.size() >= 2 && data[0] == '%' && data[1] == '!');
  if (!has_ps_header) {
    for (size_t i = 0; i + 2 < data.size(); ++i) {
      if (data[i] == 0x1Bu) {
        uint8_t c1 = data[i + 1];
        uint8_t c2 = data[i + 2];
        if (c1 == '*' && (c2 == 'r' || c2 == 't' || c2 == 'b' || c2 == 'p')) {
          return render_pcl_to_pdf(data, pdf_path, PrinterModel::HpDeskJet550C);
        }
        if ((c1 == '(' && (c2 == 'A' || c2 == 'b' || c2 == 'd' || c2 == 'e')) ||
            (c1 == '[' && (c2 == 'K' || c2 == 'g'))) {
          return render_canon_bj_to_pdf(data, pdf_path, PrinterModel::CanonBj200);
        }
        if (c1 == '@' || c1 == '*' || c1 == 'K' || c1 == 'L' || c1 == 'Y' || c1 == 'Z' || c1 == 'r') {
          return render_escp_to_pdf(data, pdf_path, PrinterModel::Epson24PinColor);
        }
      }
    }
  }
  return render_postscript_to_pdf(data, pdf_path);
}

std::string PrintSpool::detect_ghostscript(const std::string& configured) {
  if (!configured.empty() && file_exists(configured)) return configured;
#if defined(_WIN32)
  char found[MAX_PATH];
  if (SearchPathA(nullptr, "gswin64c.exe", nullptr, MAX_PATH, found, nullptr)) return found;
  const char* roots[] = {"C:\\Program Files\\gs", "C:\\Program Files (x86)\\gs"};
  for (const char* root : roots) {
    std::error_code ec;
    if (!std::filesystem::exists(root, ec)) continue;
    for (auto it = std::filesystem::directory_iterator(root, ec); !ec && it != std::filesystem::directory_iterator();
         it.increment(ec)) {
      auto exe = it->path() / "bin" / "gswin64c.exe";
      if (std::filesystem::is_regular_file(exe, ec)) return exe.string();
    }
  }
  return {};
#else
  const char* path = std::getenv("PATH");
  if (!path) return {};
  std::stringstream ss(path);
  std::string dir;
  while (std::getline(ss, dir, ':')) {
    if (dir.empty()) continue;
    std::string p = dir + "/gs";
    if (file_exists(p)) return p;
  }
  return {};
#endif
}

PrintSpool::PrintSpool(PrintSpoolConfig cfg) : cfg_(std::move(cfg)) {
  if (cfg_.idle_ms < 100) cfg_.idle_ms = 100;
  idle_cycles_ = static_cast<uint64_t>(cfg_.idle_ms) * kStockKhz;
  gs_used_ = detect_ghostscript(cfg_.ghostscript);
  std::error_code ec;
  std::filesystem::create_directories(cfg_.directory, ec);
}

void PrintSpool::on_byte(uint8_t byte) {
  open_ = true;
  buf_.push_back(byte);
  last_byte_cycle_ = now_;
  if (cfg_.model == PrinterModel::PostScript) {
    bool is_ps = (buf_.size() >= 2 && buf_[0] == '%' && buf_[1] == '!');
    if ((is_ps && byte == 0x04) || contains_eof(buf_)) finish();
    else if (!is_ps && byte == 0x04 && std::find(buf_.begin(), buf_.end(), 0x1Bu) == buf_.end()) finish();
  }
}

void PrintSpool::on_cycles(uint64_t cycles) {
  now_ = cycles;
  if (!open_ || buf_.empty()) return;
  if (cycles - last_byte_cycle_ >= idle_cycles_) finish();
}

void PrintSpool::flush() {
  if (open_ && !buf_.empty()) finish();
}

void PrintSpool::finish() {
  if (buf_.empty()) {
    open_ = false;
    return;
  }
  std::error_code ec;
  std::filesystem::create_directories(cfg_.directory, ec);
  std::string stamp = timestamp();
  std::string base = cfg_.directory + "/Amiga_Print_" + stamp;
  int n = 2;
  while (file_exists(base + ".ps") || file_exists(base + ".pdf")) {
    base = cfg_.directory + "/Amiga_Print_" + stamp + "_" + std::to_string(n);
    ++n;
  }
  std::string ps_path = base + ".ps";
  {
    std::ofstream out(ps_path, std::ios::binary);
    if (!out) {
      log_ += "failed to write " + ps_path + "\n";
      buf_.clear();
      open_ = false;
      return;
    }
    out.write(reinterpret_cast<const char*>(buf_.data()), static_cast<std::streamsize>(buf_.size()));
  }
  ps_files_.push_back(ps_path);
  log_ += "postscript " + ps_path + "\n";

  std::string pdf_path = base + ".pdf";
  if (cfg_.prompt_pdf_dialog && cfg_.choose_pdf_path) {
    std::string chosen = cfg_.choose_pdf_path(pdf_path);
    if (!chosen.empty()) {
      pdf_path = chosen;
    }
  }

  bool pdf_ok = false;
  const bool use_ps_gs = (cfg_.model == PrinterModel::PostScript) &&
                         !gs_used_.empty() &&
                         (buf_.size() >= 2 && buf_[0] == '%' && buf_[1] == '!');
  if (use_ps_gs) {
    std::string cmd = quote_arg(gs_used_) + " -q -dNOPAUSE -dBATCH -dSAFER -sDEVICE=pdfwrite -sOutputFile=" +
                      quote_arg(pdf_path) + " " + quote_arg(ps_path);
    int rc = run_command(cmd);
    if (rc == 0 && file_exists(pdf_path)) {
      pdf_ok = true;
      pdf_files_.push_back(pdf_path);
      log_ += "pdf " + pdf_path + "\n";
    } else {
      std::filesystem::remove(pdf_path, ec);
    }
  }
  if (!pdf_ok) {
    if (render_job_to_pdf(buf_, pdf_path, cfg_.model)) {
      pdf_ok = true;
      pdf_files_.push_back(pdf_path);
      log_ += std::string("pdf (") + model_name(cfg_.model) + ") " + pdf_path + "\n";
    }
  }
  if (pdf_ok && !cfg_.save_raw_ps) {
    std::filesystem::remove(ps_path, ec);
    if (!ps_files_.empty()) ps_files_.pop_back();
  }
  buf_.clear();
  open_ = false;
}

}  // namespace a500
