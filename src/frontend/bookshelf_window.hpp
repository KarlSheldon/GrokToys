#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "a500/a3000_hw.hpp"

namespace a500::bookshelf {

enum class ShelfCategory : int {
  All = 0,
  DownloadedDocs = 1,
  OfficialPdfOnly = 2,
  ReferenceAndSystem = 3,
  AcceleratorsAndCpu = 4,
  RtgAndVideo = 5,
  StorageAndFs = 6,
  MemoryExpansions = 7,
  AudioAndMidi = 8,
  NetworkUsbIo = 9,
  Bridgeboards = 10,
  MiscAndArcade = 11,
  OfficialRkmManuals = 12,
  AbacusAmigaBooks = 13,
  AmigaOsNdksAndSdks = 14,
};

enum class FormatFilter : int {
  AllFormats = 0,
  PdfOnly = 1,
  TxtAndMd = 2,
  HtmlAndGuide = 3,
  ImagesAndScans = 4,
};

struct BookEntry {
  std::string title;
  std::string subtitle;       // Manufacturer, author, or collection
  std::string category_name;
  ShelfCategory category = ShelfCategory::ReferenceAndSystem;
  bool from_docs_folder = false;

  std::filesystem::path primary_path;   // Preferred file to open in host default viewer (.pdf if available, else .html/.txt/...)
  std::filesystem::path pdf_path;       // Official .pdf manual if available
  std::filesystem::path txt_path;       // .txt / .md / .html guide if available
  std::string format_badge;             // e.g. "PDF + TXT", "PDF", "HTML", "TXT", "JPG"
  uintmax_t file_size_bytes = 0;
  std::string search_key;               // Lowercase concatenation for fast instant search
};

struct BookshelfCallbacks {
  std::function<std::filesystem::path()> get_docs_dir;
  std::function<std::filesystem::path()> get_manuals_dir;
  std::function<void()> open_online_book_search;
};

// --- String Helpers ---

inline std::wstring to_wide(const std::string& s) {
  if (s.empty()) return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
  if (n <= 0) {
    n = MultiByteToWideChar(1252, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(1252, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
  }
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

inline std::string to_utf8(const std::wstring& w) {
  if (w.empty()) return "";
  int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

inline std::string to_lower_ascii(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

inline std::string prettify_stem(std::string stem) {
  // Strip trailing _manual
  if (stem.size() > 7 && to_lower_ascii(stem.substr(stem.size() - 7)) == "_manual") {
    stem.resize(stem.size() - 7);
  }
  for (char& c : stem) {
    if (c == '_' || c == '-') c = ' ';
  }
  bool cap_next = true;
  for (size_t i = 0; i < stem.size(); ++i) {
    if (stem[i] == ' ') {
      cap_next = true;
    } else if (cap_next) {
      stem[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(stem[i])));
      cap_next = false;
    }
  }
  return stem;
}

inline std::string format_size_str(uintmax_t bytes) {
  if (bytes == 0) return "Local Doc";
  if (bytes >= 1024 * 1024) {
    uintmax_t mb10 = (bytes * 10) / (1024 * 1024);
    return std::to_string(mb10 / 10) + "." + std::to_string(mb10 % 10) + " MB";
  }
  uintmax_t kb = std::max<uintmax_t>(1, bytes / 1024);
  return std::to_string(kb) + " KB";
}

// --- Control IDs ---

constexpr int kCtrlSearchEdit = 4501;
constexpr int kCtrlClearSearchBtn = 4502;
constexpr int kCtrlShelfCatCombo = 4503;
constexpr int kCtrlFormatCombo = 4504;
constexpr int kCtrlOnlineSearchBtn = 4505;
constexpr int kCtrlOpenDocsDirBtn = 4506;
constexpr int kCtrlOpenManualsDirBtn = 4507;
constexpr int kCtrlRefreshBtn = 4508;
constexpr int kCtrlOpenBestBtn = 4509;
constexpr int kCtrlOpenPdfBtn = 4510;
constexpr int kCtrlOpenTxtBtn = 4511;
constexpr int kCtrlRevealBtn = 4512;

struct BookshelfState {
  HWND hwnd = nullptr;
  HWND search_edit = nullptr;
  HWND clear_btn = nullptr;
  HWND cat_combo = nullptr;
  HWND fmt_combo = nullptr;
  HWND online_btn = nullptr;
  HWND docs_dir_btn = nullptr;
  HWND manuals_dir_btn = nullptr;
  HWND refresh_btn = nullptr;
  HWND open_best_btn = nullptr;
  HWND open_pdf_btn = nullptr;
  HWND open_txt_btn = nullptr;
  HWND reveal_btn = nullptr;

  HFONT font_ui = nullptr;
  HFONT font_bold = nullptr;
  HFONT font_shelf_hdr = nullptr;
  HFONT font_book_title = nullptr;
  HFONT font_book_sub = nullptr;
  HFONT font_badge = nullptr;
  HFONT font_mono = nullptr;

  BookshelfCallbacks cb{};
  std::vector<BookEntry> all_books;
  std::vector<int> filtered_indices;
  int selected_filtered_idx = -1;
  int hover_filtered_idx = -1;
  int scroll_y = 0;
  int max_scroll_y = 0;
  std::string preview_snippet;
};

inline BookshelfState g_bs;

// Open any file in the host system's default viewer
inline void open_in_host_default_viewer(HWND hwnd, const std::filesystem::path& p) {
  std::error_code ec;
  if (p.empty() || !std::filesystem::exists(p, ec)) {
    MessageBoxW(hwnd, (L"File not found:\n" + p.wstring()).c_str(), L"Books & Manuals Viewer", MB_OK | MB_ICONWARNING);
    return;
  }
  ShellExecuteW(hwnd, L"open", p.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

inline void load_preview_for_selected() {
  g_bs.preview_snippet.clear();
  if (g_bs.selected_filtered_idx < 0 ||
      g_bs.selected_filtered_idx >= static_cast<int>(g_bs.filtered_indices.size())) {
    if (g_bs.open_best_btn) EnableWindow(g_bs.open_best_btn, FALSE);
    if (g_bs.open_pdf_btn) EnableWindow(g_bs.open_pdf_btn, FALSE);
    if (g_bs.open_txt_btn) EnableWindow(g_bs.open_txt_btn, FALSE);
    if (g_bs.reveal_btn) EnableWindow(g_bs.reveal_btn, FALSE);
    return;
  }
  const BookEntry& b = g_bs.all_books[g_bs.filtered_indices[g_bs.selected_filtered_idx]];
  if (g_bs.open_best_btn) EnableWindow(g_bs.open_best_btn, TRUE);
  if (g_bs.open_pdf_btn) EnableWindow(g_bs.open_pdf_btn, !b.pdf_path.empty());
  if (g_bs.open_txt_btn) EnableWindow(g_bs.open_txt_btn, !b.txt_path.empty());
  if (g_bs.reveal_btn) EnableWindow(g_bs.reveal_btn, TRUE);

  std::filesystem::path read_p = !b.txt_path.empty() ? b.txt_path : b.primary_path;
  std::string ext = to_lower_ascii(read_p.extension().string());
  if (ext == ".txt" || ext == ".md" || ext == ".html" || ext == ".htm" || ext == ".guide") {
    std::ifstream ifs(read_p, std::ios::binary);
    if (ifs) {
      std::string buf(1400, '\0');
      ifs.read(buf.data(), static_cast<std::streamsize>(buf.size()));
      buf.resize(static_cast<size_t>(ifs.gcount()));
      // Strip HTML tags if HTML
      if (ext == ".html" || ext == ".htm") {
        std::string clean;
        bool in_tag = false;
        for (char c : buf) {
          if (c == '<') in_tag = true;
          else if (c == '>') in_tag = false;
          else if (!in_tag) clean.push_back(c);
        }
        buf = std::move(clean);
      }
      g_bs.preview_snippet = buf;
    }
  } else if (ext == ".pdf") {
    g_bs.preview_snippet = "Official Adobe PDF Manual / Book (" + b.primary_path.filename().string() +
                           ", " + format_size_str(b.file_size_bytes) + ").\r\n\r\n"
                           "Double-click the book on the shelf or click 'Open in Host Default Viewer' to read the full PDF manual.";
  } else {
    g_bs.preview_snippet = "Document file: " + b.primary_path.filename().string() + " (" +
                           format_size_str(b.file_size_bytes) + ").\r\n\r\n"
                           "Click 'Open in Host Default Viewer' to view.";
  }
}

// Scan Docs/ and manuals/ and cross-reference all expansion catalogs
inline void scan_local_library() {
  g_bs.all_books.clear();
  std::filesystem::path docs_dir = g_bs.cb.get_docs_dir ? g_bs.cb.get_docs_dir() : std::filesystem::path("Docs");
  std::filesystem::path manuals_dir = g_bs.cb.get_manuals_dir ? g_bs.cb.get_manuals_dir() : std::filesystem::path("manuals");
  std::error_code ec;
  std::filesystem::create_directories(docs_dir, ec);

  std::set<std::wstring> claimed_files;

  auto mark_claimed = [&](const std::filesystem::path& p) {
    if (!p.empty()) {
      std::error_code cec;
      auto abs_p = std::filesystem::weakly_canonical(p, cec);
      claimed_files.insert(to_wide(to_lower_ascii(abs_p.string())));
    }
  };
  auto is_claimed = [&](const std::filesystem::path& p) -> bool {
    std::error_code cec;
    auto abs_p = std::filesystem::weakly_canonical(p, cec);
    return claimed_files.count(to_wide(to_lower_ascii(abs_p.string()))) > 0;
  };

  auto resolve_manual_rel = [&](const char* rel) -> std::filesystem::path {
    if (!rel || rel[0] == '\0') return {};
    std::string s(rel);
    if (s.rfind("manuals/", 0) == 0) s = s.substr(8);
    std::filesystem::path p = manuals_dir / to_wide(s);
    if (std::filesystem::exists(p, ec)) return p;
    return {};
  };

  auto add_catalog_book = [&](const std::string& title, const std::string& mfg, const std::string& cat_label,
                              ShelfCategory cat, const char* txt_rel, const char* pdf_rel) {
    std::filesystem::path tp = resolve_manual_rel(txt_rel);
    std::filesystem::path pp = resolve_manual_rel(pdf_rel);
    if (tp.empty() && pp.empty()) return;
    if (!tp.empty() && is_claimed(tp) && (pp.empty() || is_claimed(pp))) return;
    mark_claimed(tp);
    mark_claimed(pp);

    BookEntry b;
    b.title = title;
    b.subtitle = mfg;
    b.category_name = cat_label;
    b.category = cat;
    b.from_docs_folder = false;
    b.pdf_path = pp;
    b.txt_path = tp;
    b.primary_path = !pp.empty() ? pp : tp;
    if (!pp.empty() && !tp.empty()) b.format_badge = "PDF + TXT";
    else if (!pp.empty()) b.format_badge = "PDF";
    else b.format_badge = "TXT";

    std::error_code fec;
    b.file_size_bytes = std::filesystem::file_size(b.primary_path, fec);
    b.search_key = to_lower_ascii(b.title + " " + b.subtitle + " " + b.category_name + " " +
                                  b.format_badge + " " + b.primary_path.filename().string());
    g_bs.all_books.push_back(std::move(b));
  };

  // 1. Scan Downloaded Docs/ Folder first (top priority on shelf)
  if (std::filesystem::exists(docs_dir, ec)) {
    for (const auto& entry : std::filesystem::recursive_directory_iterator(docs_dir, ec)) {
      if (!entry.is_regular_file()) continue;
      std::string ext = to_lower_ascii(entry.path().extension().string());
      if (ext == ".tmp" || ext == ".lha" || ext == ".dms" || ext == ".gz") continue;
      mark_claimed(entry.path());

      BookEntry b;
      b.title = prettify_stem(entry.path().stem().string());
      b.subtitle = "Downloaded (Docs/ Folder)";
      b.category_name = "Downloaded Docs/";
      b.category = ShelfCategory::DownloadedDocs;
      b.from_docs_folder = true;
      b.primary_path = entry.path();
      if (ext == ".pdf") b.pdf_path = entry.path();
      else b.txt_path = entry.path();

      std::string badge = ext.empty() ? "DOC" : ext.substr(1);
      for (char& c : badge) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      b.format_badge = "DOCS / " + badge;
      b.file_size_bytes = entry.file_size(ec);
      b.search_key = to_lower_ascii(b.title + " " + b.subtitle + " " + b.category_name + " " +
                                    b.format_badge + " " + entry.path().filename().string());
      g_bs.all_books.push_back(std::move(b));
    }
  }

  // 2. Index hardware expansion catalogs with paired PDF + TXT manuals
  for (int i = 1; i <= a500::RtgCard::kCardCount; ++i) {
    if (const auto* inf = a500::RtgCard::card_info(i)) {
      add_catalog_book(inf->name, "RTG Graphics Card", "RTG Graphics & Video",
                       ShelfCategory::RtgAndVideo, inf->manual_txt, inf->manual_pdf);
    }
  }
  for (int i = 1; i <= a500::NetworkCard::kCardCount; ++i) {
    if (const auto* inf = a500::NetworkCard::card_info(i)) {
      add_catalog_book(inf->name, "Amiga Network Adapter", "Network, USB & Multi-I/O",
                       ShelfCategory::NetworkUsbIo, inf->manual_txt, inf->manual_pdf);
    }
  }
  for (int i = 1; i <= a500::UsbIoCard::kCardCount; ++i) {
    if (const auto* inf = a500::UsbIoCard::card_info(i)) {
      add_catalog_book(std::string(inf->manufacturer) + " " + inf->name, inf->manufacturer,
                       "Network, USB & Multi-I/O", ShelfCategory::NetworkUsbIo, inf->manual_txt, inf->manual_pdf);
    }
  }
  for (int i = 1; i <= a500::StorageCard::kCardCount; ++i) {
    if (const auto* inf = a500::StorageCard::card_info(i)) {
      add_catalog_book(std::string(inf->manufacturer) + " " + inf->name, inf->manufacturer,
                       "SCSI / IDE / Floppy Storage", ShelfCategory::StorageAndFs, inf->manual_txt, inf->manual_pdf);
    }
  }
  for (int i = 1; i <= a500::RamCard::kCardCount; ++i) {
    if (const auto* inf = a500::RamCard::card_info(i)) {
      add_catalog_book(std::string(inf->manufacturer) + " " + inf->name, inf->manufacturer,
                       "Memory / RAM Expansions", ShelfCategory::MemoryExpansions, inf->manual_txt, inf->manual_pdf);
    }
  }
  for (int i = 1; i <= a500::AudioCard::kCardCount; ++i) {
    if (const auto* inf = a500::AudioCard::card_info(i)) {
      add_catalog_book(std::string(inf->manufacturer) + " " + inf->name, inf->manufacturer,
                       "Audio, Sound & Samplers", ShelfCategory::AudioAndMidi, inf->manual_txt, inf->manual_pdf);
    }
  }
  for (int i = 1; i <= a500::MiscProcCard::kCardCount; ++i) {
    if (const auto* inf = a500::MiscProcCard::card_info(i)) {
      add_catalog_book(std::string(inf->manufacturer) + " " + inf->name, inf->manufacturer,
                       "Accelerators, CPU/FPU & PiStorm", ShelfCategory::AcceleratorsAndCpu, inf->manual_txt, inf->manual_pdf);
    }
  }
  for (int i = 1; i <= a500::BridgeBoardCard::kCardCount; ++i) {
    if (const auto* inf = a500::BridgeBoardCard::card_info(i)) {
      add_catalog_book(std::string(inf->manufacturer) + " " + inf->name, inf->manufacturer,
                       "PC / Mac Bridgeboards", ShelfCategory::Bridgeboards, inf->manual_txt, inf->manual_pdf);
    }
  }
  for (int i = 1; i <= a500::MiscExpansionCard::kCardCount; ++i) {
    if (const auto* inf = a500::MiscExpansionCard::card_info(i)) {
      add_catalog_book(std::string(inf->manufacturer) + " " + inf->name, inf->manufacturer,
                       "Misc Hardware & Diagnostics", ShelfCategory::MiscAndArcade, inf->manual_txt, inf->manual_pdf);
    }
  }
  for (int i = 1; i <= a500::AmigaSystemBoard::kCardCount; ++i) {
    if (const auto* inf = a500::AmigaSystemBoard::card_info(i)) {
      add_catalog_book(std::string(inf->manufacturer) + " " + inf->name, inf->manufacturer,
                       "Arcade / LaserDisc Systems", ShelfCategory::MiscAndArcade, inf->manual_txt, inf->manual_pdf);
    }
  }

  // 3. Scan any remaining standalone PDFs, TXTs, MDs, or images in manuals/
  if (std::filesystem::exists(manuals_dir, ec)) {
    for (const auto& entry : std::filesystem::directory_iterator(manuals_dir, ec)) {
      if (!entry.is_regular_file()) continue;
      if (is_claimed(entry.path())) continue;
      std::string ext = to_lower_ascii(entry.path().extension().string());
      if (ext == ".zip") continue;
      mark_claimed(entry.path());

      std::string stem = entry.path().stem().string();
      std::string low_stem = to_lower_ascii(stem);
      ShelfCategory cat = ShelfCategory::ReferenceAndSystem;
      std::string cat_label = "System & Reference Manuals";
      if (low_stem.find("rtg_") == 0 || low_stem.find("picasso") != std::string::npos ||
          low_stem.find("cybervision") != std::string::npos || low_stem.find("zz9") != std::string::npos) {
        cat = ShelfCategory::RtgAndVideo;
        cat_label = "RTG Graphics & Video";
      } else if (low_stem.find("scsi_") == 0 || low_stem.find("pfs3") != std::string::npos ||
                 low_stem.find("a209") != std::string::npos || low_stem.find("a4091") != std::string::npos) {
        cat = ShelfCategory::StorageAndFs;
        cat_label = "SCSI / IDE / File Systems";
      } else if (low_stem.find("ram_") == 0) {
        cat = ShelfCategory::MemoryExpansions;
        cat_label = "Memory / RAM Expansions";
      } else if (low_stem.find("audio_") == 0) {
        cat = ShelfCategory::AudioAndMidi;
        cat_label = "Audio, Sound & Samplers";
      } else if (low_stem.find("proc_") == 0 || low_stem.find("pistorm") != std::string::npos ||
                 low_stem.find("blizzard") != std::string::npos || low_stem.find("cyberstorm") != std::string::npos ||
                 low_stem.find("gforce") != std::string::npos || low_stem.find("apollo") != std::string::npos ||
                 low_stem.find("warpengine") != std::string::npos || low_stem.find("powerup") != std::string::npos) {
        cat = ShelfCategory::AcceleratorsAndCpu;
        cat_label = "Accelerators, CPU/FPU & PiStorm";
      } else if (low_stem.find("net_") == 0 || low_stem.find("usbio_") == 0) {
        cat = ShelfCategory::NetworkUsbIo;
        cat_label = "Network, USB & Multi-I/O";
      } else if (low_stem.find("bridge_") == 0) {
        cat = ShelfCategory::Bridgeboards;
        cat_label = "PC / Mac Bridgeboards";
      } else if (low_stem.find("misc_") == 0 || low_stem.find("system_") == 0) {
        cat = ShelfCategory::MiscAndArcade;
        cat_label = "Misc Hardware & Arcade";
      }

      BookEntry b;
      b.title = prettify_stem(stem);
      b.subtitle = (ext == ".pdf") ? "Official PDF Manual (manuals/)" : "Included Manual (manuals/)";
      b.category_name = cat_label;
      b.category = cat;
      b.from_docs_folder = false;
      b.primary_path = entry.path();
      if (ext == ".pdf") b.pdf_path = entry.path();
      else b.txt_path = entry.path();
      std::string badge = ext.empty() ? "DOC" : ext.substr(1);
      for (char& c : badge) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      b.format_badge = badge;
      b.file_size_bytes = entry.file_size(ec);
      b.search_key = to_lower_ascii(b.title + " " + b.subtitle + " " + b.category_name + " " +
                                    b.format_badge + " " + entry.path().filename().string());
      g_bs.all_books.push_back(std::move(b));
    }
  }

  // 4. Scan developer/ folder (Official RKM Reference Manuals, Abacus Amiga Books & AmigaOS NDK 1.3-3.9 SDKs)
  std::filesystem::path dev_dir = manuals_dir.parent_path() / L"developer";
  if (!std::filesystem::exists(dev_dir, ec)) {
    dev_dir = std::filesystem::path(L"developer");
  }
  if (!std::filesystem::exists(dev_dir, ec)) {
    dev_dir = std::filesystem::path(L"../../../developer");
  }
  auto scan_dev_subdir = [&](const std::filesystem::path& sdir, ShelfCategory cat,
                             const std::string& sub_label, const std::string& cat_label) {
    if (!std::filesystem::exists(sdir, ec)) return;
    // First pair .pdf files with matching .txt files
    for (const auto& entry : std::filesystem::recursive_directory_iterator(sdir, ec)) {
      if (!entry.is_regular_file()) continue;
      if (is_claimed(entry.path())) continue;
      std::string ext = to_lower_ascii(entry.path().extension().string());
      if (ext != ".pdf") continue;
      mark_claimed(entry.path());

      std::filesystem::path companion_txt = entry.path();
      companion_txt.replace_extension(L".txt");
      bool has_txt = std::filesystem::exists(companion_txt, ec);
      if (has_txt) mark_claimed(companion_txt);

      BookEntry b;
      b.title = prettify_stem(entry.path().stem().string());
      b.subtitle = sub_label;
      b.category_name = cat_label;
      b.category = cat;
      b.from_docs_folder = false;
      b.primary_path = entry.path();
      b.pdf_path = entry.path();
      if (has_txt) b.txt_path = companion_txt;
      b.format_badge = has_txt ? "PDF + TXT" : "PDF";
      b.file_size_bytes = entry.file_size(ec);
      b.search_key = to_lower_ascii(b.title + " " + b.subtitle + " " + b.category_name + " " +
                                    b.format_badge + " " + entry.path().filename().string());
      g_bs.all_books.push_back(std::move(b));
    }
    // Next add remaining .txt, .doc (Autodocs), .html, .guide files
    for (const auto& entry : std::filesystem::recursive_directory_iterator(sdir, ec)) {
      if (!entry.is_regular_file()) continue;
      if (is_claimed(entry.path())) continue;
      std::string ext = to_lower_ascii(entry.path().extension().string());
      if (ext != ".txt" && ext != ".doc" && ext != ".md" && ext != ".guide" && ext != ".html") continue;
      mark_claimed(entry.path());

      BookEntry b;
      b.title = prettify_stem(entry.path().stem().string());
      b.subtitle = sub_label;
      b.category_name = cat_label;
      b.category = cat;
      b.from_docs_folder = false;
      b.primary_path = entry.path();
      b.txt_path = entry.path();
      std::string badge = ext.substr(1);
      for (char& c : badge) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      b.format_badge = badge;
      b.file_size_bytes = entry.file_size(ec);
      b.search_key = to_lower_ascii(b.title + " " + b.subtitle + " " + b.category_name + " " +
                                    b.format_badge + " " + entry.path().filename().string());
      g_bs.all_books.push_back(std::move(b));
    }
  };
  scan_dev_subdir(dev_dir / L"manuals", ShelfCategory::OfficialRkmManuals,
                  "Commodore-Amiga Official Developer Manual (developer/manuals/)", "Official Amiga RKM & Dev Manuals");
  scan_dev_subdir(dev_dir / L"abacus", ShelfCategory::AbacusAmigaBooks,
                  "Abacus / Data Becker Amiga Book Series (developer/abacus/)", "Abacus Amiga Programming Books");
  scan_dev_subdir(dev_dir / L"sdk", ShelfCategory::AmigaOsNdksAndSdks,
                  "AmigaOS Native Developer Kit 1.3–3.9 (developer/sdk/)", "AmigaOS NDKs & SDK Autodocs");

  // Sort: Downloaded Docs first, then entries with Official PDFs, then alphabetically by title
  std::sort(g_bs.all_books.begin(), g_bs.all_books.end(), [](const BookEntry& a, const BookEntry& b) {
    if (a.from_docs_folder != b.from_docs_folder) return a.from_docs_folder > b.from_docs_folder;
    bool a_pdf = !a.pdf_path.empty();
    bool b_pdf = !b.pdf_path.empty();
    if (a_pdf != b_pdf) return a_pdf > b_pdf;
    return a.title < b.title;
  });
}

inline void apply_bookshelf_filter() {
  g_bs.filtered_indices.clear();

  wchar_t qbuf[256] = {};
  if (g_bs.search_edit) GetWindowTextW(g_bs.search_edit, qbuf, _countof(qbuf));
  std::string q = to_lower_ascii(to_utf8(qbuf));

  // Split query into space-separated tokens so multi-word queries ("phase 5 ppc pdf", "a3000 scsi") match naturally
  std::vector<std::string> tokens;
  {
    std::string cur;
    for (char c : q) {
      if (std::isspace(static_cast<unsigned char>(c))) {
        if (!cur.empty()) {
          tokens.push_back(cur);
          cur.clear();
        }
      } else {
        cur.push_back(c);
      }
    }
    if (!cur.empty()) tokens.push_back(cur);
  }

  int cat_sel = g_bs.cat_combo ? static_cast<int>(SendMessageW(g_bs.cat_combo, CB_GETCURSEL, 0, 0)) : 0;
  if (cat_sel < 0) cat_sel = 0;
  ShelfCategory want_cat = static_cast<ShelfCategory>(cat_sel);

  int fmt_sel = g_bs.fmt_combo ? static_cast<int>(SendMessageW(g_bs.fmt_combo, CB_GETCURSEL, 0, 0)) : 0;
  if (fmt_sel < 0) fmt_sel = 0;
  FormatFilter want_fmt = static_cast<FormatFilter>(fmt_sel);

  for (size_t i = 0; i < g_bs.all_books.size(); ++i) {
    const auto& b = g_bs.all_books[i];
    if (want_cat == ShelfCategory::DownloadedDocs && !b.from_docs_folder) continue;
    if (want_cat == ShelfCategory::OfficialPdfOnly && b.pdf_path.empty()) continue;
    if (want_cat != ShelfCategory::All && want_cat != ShelfCategory::DownloadedDocs &&
        want_cat != ShelfCategory::OfficialPdfOnly && b.category != want_cat) {
      continue;
    }

    std::string ext = to_lower_ascii(b.primary_path.extension().string());
    if (want_fmt == FormatFilter::PdfOnly && b.pdf_path.empty()) continue;
    if (want_fmt == FormatFilter::TxtAndMd && b.txt_path.empty() && ext != ".txt" && ext != ".md") continue;
    if (want_fmt == FormatFilter::HtmlAndGuide && ext != ".html" && ext != ".htm" && ext != ".guide" && ext != ".doc") continue;
    if (want_fmt == FormatFilter::ImagesAndScans && ext != ".jpg" && ext != ".jpeg" && ext != ".png" && ext != ".gif") continue;

    bool match = true;
    for (const auto& tk : tokens) {
      if (b.search_key.find(tk) == std::string::npos) {
        match = false;
        break;
      }
    }
    if (!match) continue;
    g_bs.filtered_indices.push_back(static_cast<int>(i));
  }

  if (g_bs.filtered_indices.empty()) {
    g_bs.selected_filtered_idx = -1;
  } else if (g_bs.selected_filtered_idx < 0 ||
             g_bs.selected_filtered_idx >= static_cast<int>(g_bs.filtered_indices.size())) {
    g_bs.selected_filtered_idx = 0;
  }
  g_bs.hover_filtered_idx = -1;
  g_bs.scroll_y = 0;
  load_preview_for_selected();
  if (g_bs.hwnd) InvalidateRect(g_bs.hwnd, nullptr, FALSE);
}

// --- Graphical Bookshelf Layout Metrics ---

constexpr int kTopBarH = 52;
constexpr int kInspectorW = 340;
constexpr int kBookW = 132;
constexpr int kBookH = 166;
constexpr int kBookGapX = 18;
constexpr int kShelfRowH = 212;
constexpr int kShelfTopPad = 18;

inline void get_book_colors(const BookEntry& b, COLORREF& out_cover, COLORREF& out_spine, COLORREF& out_foil) {
  out_foil = RGB(236, 198, 108);
  if (b.from_docs_folder) {
    out_cover = RGB(28, 78, 148);   // Royal Sapphire Blue for Downloaded Docs/
    out_spine = RGB(16, 50, 102);
    out_foil = RGB(255, 218, 110);
    return;
  }
  switch (b.category) {
    case ShelfCategory::AcceleratorsAndCpu:
      out_cover = RGB(96, 40, 122); // Imperial Purple
      out_spine = RGB(62, 22, 82);
      break;
    case ShelfCategory::RtgAndVideo:
      out_cover = RGB(22, 108, 106);// Deep Teal
      out_spine = RGB(12, 72, 70);
      break;
    case ShelfCategory::StorageAndFs:
      out_cover = RGB(34, 102, 58); // Forest Emerald
      out_spine = RGB(20, 68, 36);
      break;
    case ShelfCategory::MemoryExpansions:
      out_cover = RGB(44, 72, 126); // Oxford Navy
      out_spine = RGB(26, 46, 86);
      break;
    case ShelfCategory::AudioAndMidi:
      out_cover = RGB(148, 68, 28); // Burnished Copper
      out_spine = RGB(102, 44, 16);
      break;
    case ShelfCategory::NetworkUsbIo:
      out_cover = RGB(36, 96, 134); // Cerulean Slate
      out_spine = RGB(20, 62, 92);
      break;
    case ShelfCategory::Bridgeboards:
      out_cover = RGB(132, 92, 28); // Antique Bronze / Amber
      out_spine = RGB(88, 60, 14);
      break;
    case ShelfCategory::MiscAndArcade:
      out_cover = RGB(128, 36, 68); // Burgundy Wine
      out_spine = RGB(84, 20, 44);
      break;
    case ShelfCategory::OfficialRkmManuals:
      out_cover = RGB(24, 68, 128); // Addison-Wesley RKM Navy Blue
      out_spine = RGB(14, 44, 88);
      out_foil = RGB(255, 215, 100);
      break;
    case ShelfCategory::AbacusAmigaBooks:
      out_cover = RGB(158, 36, 36); // Classic Abacus Crimson Red
      out_spine = RGB(108, 20, 20);
      out_foil = RGB(255, 224, 120);
      break;
    case ShelfCategory::AmigaOsNdksAndSdks:
      out_cover = RGB(38, 96, 86);  // Developer SDK Slate Emerald
      out_spine = RGB(22, 62, 54);
      break;
    default:
      out_cover = RGB(142, 38, 34); // Classic Leather Crimson
      out_spine = RGB(96, 22, 18);
      break;
  }
  if (!b.pdf_path.empty()) {
    out_foil = RGB(255, 215, 100);  // Bright gold foil for official PDFs
  }
}

inline void draw_single_book(HDC hdc, const RECT& rc, const BookEntry& b, bool selected, bool hovered) {
  COLORREF cover_col, spine_col, foil_col;
  get_book_colors(b, cover_col, spine_col, foil_col);
  if (hovered && !selected) {
    cover_col = RGB(std::min(255, static_cast<int>(GetRValue(cover_col)) + 22),
                    std::min(255, static_cast<int>(GetGValue(cover_col)) + 22),
                    std::min(255, static_cast<int>(GetBValue(cover_col)) + 22));
  }

  // Drop shadow on shelf
  RECT sh_rc = {rc.left + 5, rc.top + 5, rc.right + 5, rc.bottom + 3};
  HBRUSH sh_br = CreateSolidBrush(RGB(18, 12, 8));
  FillRect(hdc, &sh_rc, sh_br);
  DeleteObject(sh_br);

  // Top 3D ivory page block edge
  POINT top_pts[4] = {
      {rc.left + 2, rc.top + 4},
      {rc.left + 8, rc.top},
      {rc.right - 2, rc.top},
      {rc.right - 6, rc.top + 4},
  };
  HBRUSH page_br = CreateSolidBrush(RGB(238, 230, 208));
  HPEN page_pen = CreatePen(PS_SOLID, 1, RGB(175, 162, 136));
  HGDIOBJ old_br = SelectObject(hdc, page_br);
  HGDIOBJ old_pen = SelectObject(hdc, page_pen);
  Polygon(hdc, top_pts, 4);
  SelectObject(hdc, old_br);
  SelectObject(hdc, old_pen);
  DeleteObject(page_br);
  DeleteObject(page_pen);

  // Main book body
  RECT body = {rc.left, rc.top + 4, rc.right - 4, rc.bottom};
  HBRUSH cov_br = CreateSolidBrush(cover_col);
  FillRect(hdc, &body, cov_br);
  DeleteObject(cov_br);

  // Left book spine with raised ribs
  RECT spine = {body.left, body.top, body.left + 14, body.bottom};
  HBRUSH sp_br = CreateSolidBrush(spine_col);
  FillRect(hdc, &spine, sp_br);
  DeleteObject(sp_br);

  HPEN rib_pen = CreatePen(PS_SOLID, 1, foil_col);
  old_pen = SelectObject(hdc, rib_pen);
  for (int ry : {body.top + 14, body.top + 28, body.bottom - 28, body.bottom - 14}) {
    MoveToEx(hdc, spine.left + 2, ry, nullptr);
    LineTo(hdc, spine.right - 2, ry);
  }
  MoveToEx(hdc, spine.right, body.top, nullptr);
  LineTo(hdc, spine.right, body.bottom);
  SelectObject(hdc, old_pen);
  DeleteObject(rib_pen);

  // Gold/foil inner decorative frame on cover
  RECT frame = {spine.right + 5, body.top + 6, body.right - 5, body.bottom - 6};
  HPEN foil_pen = CreatePen(PS_SOLID, selected ? 2 : 1, selected ? RGB(255, 235, 120) : foil_col);
  old_pen = SelectObject(hdc, foil_pen);
  old_br = SelectObject(hdc, GetStockObject(NULL_BRUSH));
  Rectangle(hdc, frame.left, frame.top, frame.right, frame.bottom);
  SelectObject(hdc, old_br);
  SelectObject(hdc, old_pen);
  DeleteObject(foil_pen);

  // Outer selection glow if selected
  if (selected) {
    RECT sel_rc = {body.left - 2, rc.top - 2, body.right + 2, body.bottom + 2};
    HPEN sel_pen = CreatePen(PS_SOLID, 2, RGB(255, 215, 64));
    old_pen = SelectObject(hdc, sel_pen);
    old_br = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    RoundRect(hdc, sel_rc.left, sel_rc.top, sel_rc.right, sel_rc.bottom, 6, 6);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);
    DeleteObject(sel_pen);
  }

  SetBkMode(hdc, TRANSPARENT);

  // Top subtitle / manufacturer banner
  RECT sub_rc = {frame.left + 4, frame.top + 4, frame.right - 4, frame.top + 22};
  SetTextColor(hdc, foil_col);
  HGDIOBJ old_font = SelectObject(hdc, g_bs.font_book_sub);
  std::wstring wsub = to_wide(b.from_docs_folder ? "DOCS/ LIBRARY" : b.subtitle);
  DrawTextW(hdc, wsub.c_str(), -1, &sub_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);

  // Book title (wrapped in center of cover)
  RECT title_rc = {frame.left + 5, frame.top + 24, frame.right - 5, frame.bottom - 28};
  SetTextColor(hdc, RGB(255, 250, 240));
  SelectObject(hdc, g_bs.font_book_title);
  std::wstring wtitle = to_wide(b.title);
  DrawTextW(hdc, wtitle.c_str(), -1, &title_rc, DT_WORDBREAK | DT_CENTER | DT_EDITCONTROL | DT_END_ELLIPSIS | DT_NOPREFIX);

  // Format ribbon badge at bottom of book cover
  RECT badge_rc = {frame.left + 6, frame.bottom - 23, frame.right - 6, frame.bottom - 5};
  COLORREF badge_bg = !b.pdf_path.empty() ? RGB(186, 42, 38) : (b.from_docs_folder ? RGB(24, 128, 92) : RGB(52, 58, 72));
  HBRUSH b_br = CreateSolidBrush(badge_bg);
  HPEN b_pen = CreatePen(PS_SOLID, 1, foil_col);
  old_br = SelectObject(hdc, b_br);
  old_pen = SelectObject(hdc, b_pen);
  RoundRect(hdc, badge_rc.left, badge_rc.top, badge_rc.right, badge_rc.bottom, 5, 5);
  SelectObject(hdc, old_br);
  SelectObject(hdc, old_pen);
  DeleteObject(b_br);
  DeleteObject(b_pen);

  SetTextColor(hdc, RGB(255, 255, 255));
  SelectObject(hdc, g_bs.font_badge);
  std::wstring wbadge = to_wide(b.format_badge);
  DrawTextW(hdc, wbadge.c_str(), -1, &badge_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);

  SelectObject(hdc, old_font);
}

inline void paint_bookshelf_window(HWND hwnd, HDC hdc_win) {
  RECT client{};
  GetClientRect(hwnd, &client);
  int cw = std::max(1, static_cast<int>(client.right));
  int ch = std::max(1, static_cast<int>(client.bottom));

  HDC hdc = CreateCompatibleDC(hdc_win);
  HBITMAP bmp = CreateCompatibleBitmap(hdc_win, cw, ch);
  HGDIOBJ old_bmp = SelectObject(hdc, bmp);

  // 1. Top toolbar background (Commodore 1084 ABS plastic cabinet top bar)
  RECT top_rc = {0, 0, cw, kTopBarH};
  HBRUSH top_br = CreateSolidBrush(RGB(190, 184, 169));
  FillRect(hdc, &top_rc, top_br);
  DeleteObject(top_br);

  HPEN seam_line = CreatePen(PS_SOLID, 2, RGB(130, 122, 108));
  HGDIOBJ old_pen = SelectObject(hdc, seam_line);
  MoveToEx(hdc, 0, kTopBarH - 1, nullptr);
  LineTo(hdc, cw, kTopBarH - 1);
  SelectObject(hdc, old_pen);
  DeleteObject(seam_line);

  // 2. Bookshelf area (left, 1084 ABS shell) and Inspector area (right, 1084 raised panel)
  int shelf_area_w = std::max(320, cw - kInspectorW);
  RECT shelf_bg_rc = {0, kTopBarH, shelf_area_w, ch};
  HBRUSH wall_br = CreateSolidBrush(RGB(198, 191, 175));
  FillRect(hdc, &shelf_bg_rc, wall_br);
  DeleteObject(wall_br);

  // Clip to bookshelf viewport
  int saved_dc = SaveDC(hdc);
  IntersectClipRect(hdc, 0, kTopBarH, shelf_area_w, ch);

  int usable_w = std::max(kBookW + 24, shelf_area_w - 36);
  int cols = std::max(1, (usable_w + kBookGapX) / (kBookW + kBookGapX));
  int total_books = static_cast<int>(g_bs.filtered_indices.size());
  int total_rows = std::max(3, (total_books + cols - 1) / cols);

  for (int row = 0; row < total_rows; ++row) {
    int row_top = kTopBarH + kShelfTopPad + row * kShelfRowH - g_bs.scroll_y;
    int plank_top = row_top + kBookH + 2;
    int plank_bot = plank_top + 22;
    if (plank_bot < kTopBarH || row_top > ch) continue;

    // Backboard recess shadow above plank (1084 chamfer shadow)
    RECT back_sh = {10, plank_top - 10, shelf_area_w - 10, plank_top};
    HBRUSH bsh_br = CreateSolidBrush(RGB(164, 157, 143));
    FillRect(hdc, &back_sh, bsh_br);
    DeleteObject(bsh_br);

    // Draw books on this shelf row
    for (int col = 0; col < cols; ++col) {
      int f_idx = row * cols + col;
      if (f_idx >= total_books) break;
      int bx = 22 + col * (kBookW + kBookGapX);
      RECT b_rc = {bx, row_top, bx + kBookW, row_top + kBookH};
      const BookEntry& b = g_bs.all_books[g_bs.filtered_indices[f_idx]];
      draw_single_book(hdc, b_rc, b, f_idx == g_bs.selected_filtered_idx, f_idx == g_bs.hover_filtered_idx);
    }

    // 1084 molded 3D ABS shelf ledge + dark anthracite 1084 nameplate plaque
    RECT plank_top_bevel = {8, plank_top, shelf_area_w - 8, plank_top + 5};
    RECT plank_face = {8, plank_top + 5, shelf_area_w - 8, plank_bot - 4};
    RECT plank_bot_bevel = {8, plank_bot - 4, shelf_area_w - 8, plank_bot};
    RECT under_shadow = {8, plank_bot, shelf_area_w - 8, plank_bot + 7};

    HBRUSH pt_br = CreateSolidBrush(RGB(225, 220, 208));
    HBRUSH pf_br = CreateSolidBrush(RGB(178, 171, 156));
    HBRUSH pb_br = CreateSolidBrush(RGB(138, 131, 118));
    HBRUSH us_br = CreateSolidBrush(RGB(154, 146, 134));
    FillRect(hdc, &plank_top_bevel, pt_br);
    FillRect(hdc, &plank_face, pf_br);
    FillRect(hdc, &plank_bot_bevel, pb_br);
    FillRect(hdc, &under_shadow, us_br);
    DeleteObject(pt_br);
    DeleteObject(pf_br);
    DeleteObject(pb_br);
    DeleteObject(us_br);

    // 1084 anodized badge plaque in center of shelf plank
    if (row * cols < total_books) {
      const BookEntry& first_b = g_bs.all_books[g_bs.filtered_indices[row * cols]];
      std::wstring plate_txt = to_wide("Shelf " + std::to_string(row + 1) + " — " + first_b.category_name);
      RECT plate_rc = {shelf_area_w / 2 - 140, plank_top + 4, shelf_area_w / 2 + 140, plank_bot - 3};
      HBRUSH pl_br = CreateSolidBrush(RGB(44, 42, 40));
      HPEN pl_pen = CreatePen(PS_SOLID, 1, RGB(120, 113, 101));
      HGDIOBJ ob = SelectObject(hdc, pl_br);
      HGDIOBJ op = SelectObject(hdc, pl_pen);
      RoundRect(hdc, plate_rc.left, plate_rc.top, plate_rc.right, plate_rc.bottom, 4, 4);
      SelectObject(hdc, ob);
      SelectObject(hdc, op);
      DeleteObject(pl_br);
      DeleteObject(pl_pen);

      SetBkMode(hdc, TRANSPARENT);
      SetTextColor(hdc, RGB(236, 230, 218));
      HGDIOBJ of = SelectObject(hdc, g_bs.font_badge);
      DrawTextW(hdc, plate_txt.c_str(), -1, &plate_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
      SelectObject(hdc, of);
    }
  }

  if (total_books == 0) {
    RECT empty_rc = {40, kTopBarH + 60, shelf_area_w - 40, kTopBarH + 180};
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(44, 40, 35));
    HGDIOBJ of = SelectObject(hdc, g_bs.font_shelf_hdr);
    DrawTextW(hdc,
              L"No local books or manuals match the current search filter.\n"
              L"Click 'Search & Download Online...' to download books & manuals into Docs/.",
              -1, &empty_rc, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(hdc, of);
  }

  RestoreDC(hdc, saved_dc);

  // 3. Right-hand Book Inspector Panel (1084 ABS plastic panel)
  RECT insp_rc = {shelf_area_w, kTopBarH, cw, ch};
  HBRUSH insp_br = CreateSolidBrush(RGB(205, 198, 182));
  FillRect(hdc, &insp_rc, insp_br);
  DeleteObject(insp_br);

  HPEN div_pen = CreatePen(PS_SOLID, 2, RGB(130, 122, 108));
  old_pen = SelectObject(hdc, div_pen);
  MoveToEx(hdc, shelf_area_w, kTopBarH, nullptr);
  LineTo(hdc, shelf_area_w, ch);
  SelectObject(hdc, old_pen);
  DeleteObject(div_pen);

  SetBkMode(hdc, TRANSPARENT);
  HGDIOBJ old_font = SelectObject(hdc, g_bs.font_shelf_hdr);

  // Library count header in inspector
  RECT count_rc = {shelf_area_w + 14, kTopBarH + 10, cw - 14, kTopBarH + 34};
  SetTextColor(hdc, RGB(30, 92, 184));
  wchar_t cnt_buf[128];
  wsprintfW(cnt_buf, L"Showing %d of %d Books & Manuals",
            static_cast<int>(g_bs.filtered_indices.size()), static_cast<int>(g_bs.all_books.size()));
  DrawTextW(hdc, cnt_buf, -1, &count_rc, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

  if (g_bs.selected_filtered_idx >= 0 &&
      g_bs.selected_filtered_idx < static_cast<int>(g_bs.filtered_indices.size())) {
    const BookEntry& sel = g_bs.all_books[g_bs.filtered_indices[g_bs.selected_filtered_idx]];

    // Draw selected book miniature on left of inspector top
    RECT mini_rc = {shelf_area_w + 16, kTopBarH + 40, shelf_area_w + 16 + 96, kTopBarH + 40 + 122};
    draw_single_book(hdc, mini_rc, sel, true, false);

    // Book metadata next to miniature
    RECT meta_rc = {mini_rc.right + 12, kTopBarH + 40, cw - 12, kTopBarH + 170};
    SetTextColor(hdc, RGB(36, 33, 29));
    SelectObject(hdc, g_bs.font_bold);
    std::wstring meta_txt = to_wide(sel.title + "\r\n\r\n" +
                                    "Category: " + sel.category_name + "\r\n" +
                                    "Format: " + sel.format_badge + "\r\n" +
                                    "Size: " + format_size_str(sel.file_size_bytes) + "\r\n" +
                                    "Folder: " + (sel.from_docs_folder ? "Docs/" : "manuals/"));
    DrawTextW(hdc, meta_txt.c_str(), -1, &meta_rc, DT_WORDBREAK | DT_LEFT | DT_NOPREFIX);

    // Preview box below action buttons (1084 CRT anthracite screen well)
    int prev_top = kTopBarH + 320;
    if (prev_top < ch - 40) {
      RECT prev_hdr = {shelf_area_w + 14, prev_top - 22, cw - 14, prev_top - 2};
      SetTextColor(hdc, RGB(44, 40, 35));
      SelectObject(hdc, g_bs.font_bold);
      DrawTextW(hdc, L"Document / Manual Preview:", -1, &prev_hdr, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);

      RECT prev_box = {shelf_area_w + 14, prev_top, cw - 14, ch - 14};
      HBRUSH pbox_br = CreateSolidBrush(RGB(28, 29, 33));
      HPEN pbox_pen = CreatePen(PS_SOLID, 1, RGB(120, 113, 101));
      HGDIOBJ ob = SelectObject(hdc, pbox_br);
      HGDIOBJ op = SelectObject(hdc, pbox_pen);
      Rectangle(hdc, prev_box.left, prev_box.top, prev_box.right, prev_box.bottom);
      SelectObject(hdc, ob);
      SelectObject(hdc, op);
      DeleteObject(pbox_br);
      DeleteObject(pbox_pen);

      RECT prev_txt_rc = {prev_box.left + 8, prev_box.top + 8, prev_box.right - 8, prev_box.bottom - 8};
      SetTextColor(hdc, RGB(230, 224, 212));
      SelectObject(hdc, g_bs.font_mono);
      std::wstring wprev = to_wide(g_bs.preview_snippet);
      DrawTextW(hdc, wprev.c_str(), -1, &prev_txt_rc, DT_WORDBREAK | DT_LEFT | DT_NOPREFIX);
    }
  }

  SelectObject(hdc, old_font);

  BitBlt(hdc_win, 0, 0, cw, ch, hdc, 0, 0, SRCCOPY);
  SelectObject(hdc, old_bmp);
  DeleteObject(bmp);
  DeleteDC(hdc);
}

inline void update_scrollbar(HWND hwnd) {
  RECT rc{};
  GetClientRect(hwnd, &rc);
  int cw = std::max(1, static_cast<int>(rc.right));
  int ch = std::max(1, static_cast<int>(rc.bottom));
  int shelf_area_w = std::max(320, cw - kInspectorW);
  int usable_w = std::max(kBookW + 24, shelf_area_w - 36);
  int cols = std::max(1, (usable_w + kBookGapX) / (kBookW + kBookGapX));
  int total_books = static_cast<int>(g_bs.filtered_indices.size());
  int total_rows = std::max(3, (total_books + cols - 1) / cols);
  int content_h = kShelfTopPad + total_rows * kShelfRowH + 24;
  int view_h = std::max(100, ch - kTopBarH);
  g_bs.max_scroll_y = std::max(0, content_h - view_h);
  g_bs.scroll_y = std::clamp(g_bs.scroll_y, 0, g_bs.max_scroll_y);

  SCROLLINFO si{};
  si.cbSize = sizeof(si);
  si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
  si.nMin = 0;
  si.nMax = content_h;
  si.nPage = static_cast<UINT>(view_h);
  si.nPos = g_bs.scroll_y;
  SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
}

inline int hit_test_book(HWND hwnd, int mx, int my) {
  RECT rc{};
  GetClientRect(hwnd, &rc);
  int cw = std::max(1, static_cast<int>(rc.right));
  int shelf_area_w = std::max(320, cw - kInspectorW);
  if (mx < 0 || mx >= shelf_area_w || my < kTopBarH) return -1;

  int usable_w = std::max(kBookW + 24, shelf_area_w - 36);
  int cols = std::max(1, (usable_w + kBookGapX) / (kBookW + kBookGapX));
  int total_books = static_cast<int>(g_bs.filtered_indices.size());

  for (int i = 0; i < total_books; ++i) {
    int row = i / cols;
    int col = i % cols;
    int bx = 22 + col * (kBookW + kBookGapX);
    int by = kTopBarH + kShelfTopPad + row * kShelfRowH - g_bs.scroll_y;
    if (mx >= bx && mx <= bx + kBookW && my >= by && my <= by + kBookH) {
      return i;
    }
  }
  return -1;
}

inline void layout_bookshelf_controls(HWND hwnd) {
  RECT rc{};
  GetClientRect(hwnd, &rc);
  int cw = std::max(940, static_cast<int>(rc.right));

  // Top bar controls with generous button widths so no label is clipped
  const int w_clear = 58;
  const int w_cat = 216;
  const int w_fmt = 160;
  const int w_online = 208;
  const int w_docs = 98;
  const int w_manuals = 114;
  const int w_refresh = 74;
  const int fixed_right = 4 + w_clear + 6 + w_cat + 6 + w_fmt + 6 + w_online + 6 + w_docs + 4 + w_manuals + 4 + w_refresh + 12;

  int x = 12;
  int y = 12;
  int search_w = std::max(150, cw - x - fixed_right);
  if (g_bs.search_edit) MoveWindow(g_bs.search_edit, x, y, search_w, 26, TRUE);
  x += search_w + 4;
  if (g_bs.clear_btn) MoveWindow(g_bs.clear_btn, x, y, w_clear, 26, TRUE);
  x += w_clear + 6;
  if (g_bs.cat_combo) MoveWindow(g_bs.cat_combo, x, y, w_cat, 320, TRUE);
  x += w_cat + 6;
  if (g_bs.fmt_combo) MoveWindow(g_bs.fmt_combo, x, y, w_fmt, 220, TRUE);
  x += w_fmt + 6;
  if (g_bs.online_btn) MoveWindow(g_bs.online_btn, x, y, w_online, 26, TRUE);
  x += w_online + 6;
  if (g_bs.docs_dir_btn) MoveWindow(g_bs.docs_dir_btn, x, y, w_docs, 26, TRUE);
  x += w_docs + 4;
  if (g_bs.manuals_dir_btn) MoveWindow(g_bs.manuals_dir_btn, x, y, w_manuals, 26, TRUE);
  x += w_manuals + 4;
  if (g_bs.refresh_btn) MoveWindow(g_bs.refresh_btn, x, y, w_refresh, 26, TRUE);

  // Right inspector action buttons
  int shelf_area_w = std::max(320, cw - kInspectorW);
  int ix = shelf_area_w + 14;
  int iw = kInspectorW - 28;
  int iy = kTopBarH + 174;
  if (g_bs.open_best_btn) MoveWindow(g_bs.open_best_btn, ix, iy, iw, 32, TRUE);
  iy += 36;
  int half_w = (iw - 6) / 2;
  if (g_bs.open_pdf_btn) MoveWindow(g_bs.open_pdf_btn, ix, iy, half_w, 28, TRUE);
  if (g_bs.open_txt_btn) MoveWindow(g_bs.open_txt_btn, ix + half_w + 6, iy, half_w, 28, TRUE);
  iy += 34;
  if (g_bs.reveal_btn) MoveWindow(g_bs.reveal_btn, ix, iy, iw, 28, TRUE);

  update_scrollbar(hwnd);
}

inline LRESULT CALLBACK bookshelf_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  static HBRUSH s_edit_br = CreateSolidBrush(RGB(236, 230, 218));
  switch (msg) {
    case WM_SIZE:
      if (wp != SIZE_MINIMIZED) {
        layout_bookshelf_controls(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;

    case WM_CTLCOLOREDIT: {
      HDC hdc = reinterpret_cast<HDC>(wp);
      SetTextColor(hdc, RGB(32, 29, 25));
      SetBkColor(hdc, RGB(236, 230, 218));
      return reinterpret_cast<LRESULT>(s_edit_br);
    }

    case WM_ERASEBKGND:
      return 1;

    case WM_PAINT: {
      PAINTSTRUCT ps{};
      HDC hdc = BeginPaint(hwnd, &ps);
      paint_bookshelf_window(hwnd, hdc);
      EndPaint(hwnd, &ps);
      return 0;
    }

    case WM_VSCROLL: {
      SCROLLINFO si{};
      si.cbSize = sizeof(si);
      si.fMask = SIF_ALL;
      GetScrollInfo(hwnd, SB_VERT, &si);
      int pos = g_bs.scroll_y;
      switch (LOWORD(wp)) {
        case SB_LINEUP: pos -= 48; break;
        case SB_LINEDOWN: pos += 48; break;
        case SB_PAGEUP: pos -= static_cast<int>(si.nPage); break;
        case SB_PAGEDOWN: pos += static_cast<int>(si.nPage); break;
        case SB_THUMBTRACK: pos = si.nTrackPos; break;
        default: break;
      }
      g_bs.scroll_y = std::clamp(pos, 0, g_bs.max_scroll_y);
      update_scrollbar(hwnd);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    case WM_MOUSEWHEEL: {
      int delta = GET_WHEEL_DELTA_WPARAM(wp);
      g_bs.scroll_y = std::clamp(g_bs.scroll_y - (delta / 120) * 64, 0, g_bs.max_scroll_y);
      update_scrollbar(hwnd);
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }

    case WM_MOUSEMOVE: {
      int mx = static_cast<short>(LOWORD(lp));
      int my = static_cast<short>(HIWORD(lp));
      int hit = hit_test_book(hwnd, mx, my);
      if (hit != g_bs.hover_filtered_idx) {
        g_bs.hover_filtered_idx = hit;
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;
    }

    case WM_LBUTTONDOWN: {
      int mx = static_cast<short>(LOWORD(lp));
      int my = static_cast<short>(HIWORD(lp));
      int hit = hit_test_book(hwnd, mx, my);
      if (hit >= 0) {
        g_bs.selected_filtered_idx = hit;
        load_preview_for_selected();
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      SetFocus(hwnd);
      return 0;
    }

    case WM_LBUTTONDBLCLK: {
      int mx = static_cast<short>(LOWORD(lp));
      int my = static_cast<short>(HIWORD(lp));
      int hit = hit_test_book(hwnd, mx, my);
      if (hit >= 0) {
        g_bs.selected_filtered_idx = hit;
        load_preview_for_selected();
        InvalidateRect(hwnd, nullptr, FALSE);
        const BookEntry& b = g_bs.all_books[g_bs.filtered_indices[hit]];
        open_in_host_default_viewer(hwnd, b.primary_path);
      }
      return 0;
    }

    case WM_COMMAND: {
      int id = LOWORD(wp);
      int code = HIWORD(wp);
      if (id == kCtrlSearchEdit && code == EN_CHANGE) {
        apply_bookshelf_filter();
        update_scrollbar(hwnd);
        return 0;
      }
      if (id == kCtrlClearSearchBtn) {
        SetWindowTextW(g_bs.search_edit, L"");
        apply_bookshelf_filter();
        update_scrollbar(hwnd);
        return 0;
      }
      if ((id == kCtrlShelfCatCombo || id == kCtrlFormatCombo) && code == CBN_SELCHANGE) {
        apply_bookshelf_filter();
        update_scrollbar(hwnd);
        return 0;
      }
      if (id == kCtrlOnlineSearchBtn) {
        if (g_bs.cb.open_online_book_search) g_bs.cb.open_online_book_search();
        return 0;
      }
      if (id == kCtrlOpenDocsDirBtn) {
        std::filesystem::path p = g_bs.cb.get_docs_dir ? g_bs.cb.get_docs_dir() : std::filesystem::path("Docs");
        std::error_code ec;
        std::filesystem::create_directories(p, ec);
        ShellExecuteW(hwnd, L"open", p.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return 0;
      }
      if (id == kCtrlOpenManualsDirBtn) {
        std::filesystem::path p = g_bs.cb.get_manuals_dir ? g_bs.cb.get_manuals_dir() : std::filesystem::path("manuals");
        ShellExecuteW(hwnd, L"open", p.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return 0;
      }
      if (id == kCtrlRefreshBtn) {
        scan_local_library();
        apply_bookshelf_filter();
        update_scrollbar(hwnd);
        return 0;
      }
      if (id == kCtrlOpenBestBtn || id == kCtrlOpenPdfBtn || id == kCtrlOpenTxtBtn || id == kCtrlRevealBtn) {
        if (g_bs.selected_filtered_idx >= 0 &&
            g_bs.selected_filtered_idx < static_cast<int>(g_bs.filtered_indices.size())) {
          const BookEntry& b = g_bs.all_books[g_bs.filtered_indices[g_bs.selected_filtered_idx]];
          if (id == kCtrlOpenBestBtn) {
            open_in_host_default_viewer(hwnd, b.primary_path);
          } else if (id == kCtrlOpenPdfBtn && !b.pdf_path.empty()) {
            open_in_host_default_viewer(hwnd, b.pdf_path);
          } else if (id == kCtrlOpenTxtBtn && !b.txt_path.empty()) {
            open_in_host_default_viewer(hwnd, b.txt_path);
          } else if (id == kCtrlRevealBtn) {
            std::wstring param = L"/select,\"" + b.primary_path.wstring() + L"\"";
            ShellExecuteW(hwnd, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
          }
        }
        return 0;
      }
      break;
    }

    case WM_CLOSE:
      ShowWindow(hwnd, SW_HIDE);
      return 0;

    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

inline void refresh_if_open() {
  if (g_bs.hwnd && IsWindow(g_bs.hwnd)) {
    scan_local_library();
    apply_bookshelf_filter();
    update_scrollbar(g_bs.hwnd);
  }
}

inline void open_window(HWND owner, const BookshelfCallbacks& callbacks) {
  g_bs.cb = callbacks;
  if (g_bs.hwnd && IsWindow(g_bs.hwnd)) {
    scan_local_library();
    apply_bookshelf_filter();
    update_scrollbar(g_bs.hwnd);
    ShowWindow(g_bs.hwnd, SW_SHOW);
    SetForegroundWindow(g_bs.hwnd);
    return;
  }

  INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
  InitCommonControlsEx(&icc);

  static bool registered = false;
  if (!registered) {
    WNDCLASSW wc{};
    wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = bookshelf_wnd_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"A500BookshelfWnd";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    RegisterClassW(&wc);
    registered = true;
  }

  RECT wr{0, 0, 1220, 720};
  const DWORD style = WS_OVERLAPPEDWINDOW | WS_VSCROLL | WS_CLIPCHILDREN;
  AdjustWindowRect(&wr, style, FALSE);
  HINSTANCE inst = GetModuleHandleW(nullptr);
  g_bs.hwnd = CreateWindowExW(
      0, L"A500BookshelfWnd",
      L"Amiga Books & Manuals Bookshelf — Local Documentation Library (Docs/ & manuals/)",
      style, CW_USEDEFAULT, CW_USEDEFAULT, wr.right - wr.left, wr.bottom - wr.top, owner, nullptr, inst, nullptr);

  g_bs.font_ui = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
  g_bs.font_bold = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
  g_bs.font_shelf_hdr = CreateFontW(-15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                    CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
  g_bs.font_book_title = CreateFontW(-12, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                     CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_ROMAN, L"Georgia");
  g_bs.font_book_sub = CreateFontW(-10, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                   CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
  g_bs.font_badge = CreateFontW(-11, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
  g_bs.font_mono = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

  g_bs.search_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                     0, 0, 0, 0, g_bs.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlSearchEdit)),
                                     inst, nullptr);
  SendMessageW(g_bs.search_edit, EM_SETCUEBANNER, TRUE,
               reinterpret_cast<LPARAM>(L"Local search books & manuals (e.g. a3000, blizzard, zz9000, pistorm, pdf)..."));

  g_bs.clear_btn = CreateWindowW(L"BUTTON", L"Clear", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0, g_bs.hwnd,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlClearSearchBtn)), inst, nullptr);

  g_bs.cat_combo = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST, 0, 0, 0, 0,
                                 g_bs.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlShelfCatCombo)), inst, nullptr);
  const wchar_t* shelf_cats[] = {
      L"All Shelves (Docs/ + manuals/ + developer/)",
      L"Downloaded Docs/ Folder",
      L"Official PDF Manuals (.pdf)",
      L"System & Reference Books",
      L"Accelerators, CPU/FPU & PiStorm",
      L"RTG Graphics, ZZ9000 & Video",
      L"SCSI / IDE Storage & PFS3",
      L"Memory / RAM Expansions",
      L"Audio, Sound & Samplers",
      L"Network, USB & Multi-I/O",
      L"PC / Mac Bridgeboards",
      L"Misc Hardware & Arcade Systems",
      L"Official Amiga RKM & Dev Manuals (developer/manuals/)",
      L"Abacus Amiga Programming Books (developer/abacus/)",
      L"AmigaOS NDKs & SDKs 1.3–3.9 (developer/sdk/)",
  };
  for (const wchar_t* c : shelf_cats) {
    SendMessageW(g_bs.cat_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(c));
  }
  SendMessageW(g_bs.cat_combo, CB_SETCURSEL, 0, 0);

  g_bs.fmt_combo = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST, 0, 0, 0, 0,
                                 g_bs.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlFormatCombo)), inst, nullptr);
  const wchar_t* fmts[] = {
      L"All Formats (Best Available)",
      L"PDF Books & Manuals (.pdf)",
      L"Text & Guides (.txt / .md)",
      L"Web / AmigaGuide (.html / .doc)",
      L"Schematics & Scans (.jpg / .png)",
  };
  for (const wchar_t* f : fmts) {
    SendMessageW(g_bs.fmt_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(f));
  }
  SendMessageW(g_bs.fmt_combo, CB_SETCURSEL, 0, 0);

  g_bs.online_btn = CreateWindowW(L"BUTTON", L"Search && Download Online...", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                  0, 0, 0, 0, g_bs.hwnd,
                                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlOnlineSearchBtn)), inst, nullptr);
  g_bs.docs_dir_btn = CreateWindowW(L"BUTTON", L"Docs/ Folder", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0,
                                    g_bs.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlOpenDocsDirBtn)), inst, nullptr);
  g_bs.manuals_dir_btn = CreateWindowW(L"BUTTON", L"manuals/ Folder", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0,
                                       g_bs.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlOpenManualsDirBtn)), inst, nullptr);
  g_bs.refresh_btn = CreateWindowW(L"BUTTON", L"Refresh", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0, g_bs.hwnd,
                                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlRefreshBtn)), inst, nullptr);

  g_bs.open_best_btn = CreateWindowW(L"BUTTON", L"Open in Host Default Viewer", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                     0, 0, 0, 0, g_bs.hwnd,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlOpenBestBtn)), inst, nullptr);
  g_bs.open_pdf_btn = CreateWindowW(L"BUTTON", L"Open .PDF Format", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                    0, 0, 0, 0, g_bs.hwnd,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlOpenPdfBtn)), inst, nullptr);
  g_bs.open_txt_btn = CreateWindowW(L"BUTTON", L"Open .TXT / Guide", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                    0, 0, 0, 0, g_bs.hwnd,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlOpenTxtBtn)), inst, nullptr);
  g_bs.reveal_btn = CreateWindowW(L"BUTTON", L"Show File in Windows Explorer", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                  0, 0, 0, 0, g_bs.hwnd,
                                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlRevealBtn)), inst, nullptr);

  for (HWND ctrl : {g_bs.search_edit, g_bs.clear_btn, g_bs.cat_combo, g_bs.fmt_combo, g_bs.docs_dir_btn,
                    g_bs.manuals_dir_btn, g_bs.refresh_btn, g_bs.open_pdf_btn, g_bs.open_txt_btn, g_bs.reveal_btn}) {
    if (ctrl) SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(g_bs.font_ui), TRUE);
  }
  for (HWND ctrl : {g_bs.online_btn, g_bs.open_best_btn}) {
    if (ctrl) SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(g_bs.font_bold), TRUE);
  }

  scan_local_library();
  apply_bookshelf_filter();
  layout_bookshelf_controls(g_bs.hwnd);
  ShowWindow(g_bs.hwnd, SW_SHOW);
  SetFocus(g_bs.search_edit);
}

}  // namespace a500::bookshelf
