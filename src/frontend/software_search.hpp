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
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")

#include <algorithm>
#include <atomic>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace a500::swsearch {

enum class SourceId : int {
  All = 0,
  Aminet = 1,
  TurranFtp = 2,
  Amiga500Archive = 3,
  ArchiveOrgAppsAdf = 4,
  LemonAmiga = 5,
  AmigaCity = 6,
  ClassicAmigaBooks = 7,
  CommodoreSoftwareManuals = 8,
  AmigaDbDocs = 9,
  BboahManualsOnline = 10,
  BigBookOfAmigaHardware = 11,
};

struct SourceDef {
  SourceId id;
  const wchar_t* name;
  const wchar_t* home_url;
};

inline constexpr SourceDef kSources[] = {
    {SourceId::All, L"All Active Sources (Software + Books + Manuals + Doc Disks)", L"https://grandis.nu/turran/FTP/"},
    {SourceId::TurranFtp, L"Turran FTP Archive (grandis.nu/turran/FTP/ — Drivers / TOSEC / Games / Apps)",
     L"https://grandis.nu/turran/FTP/"},
    {SourceId::Aminet, L"Aminet (aminet.net — LHA / ADF / Tools / Mods / Games / Docs)", L"https://aminet.net/"},
    {SourceId::Amiga500Archive, L"Amiga 500 Archive (amiga500archive.com — Games / Demos / Tools)",
     L"https://amiga500archive.com/"},
    {SourceId::ArchiveOrgAppsAdf, L"Archive.org — Commodore Amiga Applications ADF",
     L"https://archive.org/download/CommodoreAmigaApplicationsADF"},
    {SourceId::LemonAmiga, L"Lemon Amiga (lemonamiga.com — Games Database)", L"https://www.lemonamiga.com/games/"},
    {SourceId::AmigaCity, L"AmigaCity Downloads (amigacity.xyz)", L"https://amigacity.xyz/index.php/downloads"},
    {SourceId::ClassicAmigaBooks, L"ClassicAmiga Reference Books (wiki.classicamiga.com/Amiga_Reference_Books)",
     L"http://wiki.classicamiga.com/Amiga_Reference_Books"},
    {SourceId::CommodoreSoftwareManuals, L"Commodore.Software Amiga Manuals (commodore.software/downloads/category/919-amiga-manuals)",
     L"https://commodore.software/downloads/category/919-amiga-manuals"},
    {SourceId::AmigaDbDocs, L"AmigaDB Docs & Doc Disks (amigadb.net/category/10/docs)",
     L"https://amigadb.net/category/10/docs"},
    {SourceId::BboahManualsOnline, L"BBOAH Manuals Online Directory (bigbookofamigahardware.com/forum/yaf_postst23_Manuals-online.aspx)",
     L"https://bigbookofamigahardware.com/forum/yaf_postst23_Manuals-online.aspx"},
    {SourceId::BigBookOfAmigaHardware, L"Big Book of Amiga Hardware (bigbookofamigahardware.com/Default.aspx)",
     L"https://bigbookofamigahardware.com/Default.aspx"},
};

struct SearchResult {
  std::string title;
  std::string source;
  std::string category;
  std::string size_or_fmt;
  std::string description;
  std::string download_url;
  std::string page_url;
  std::string suggested_filename;
  bool browser_only = false;
  bool is_document = false;
  bool has_disk = false;
};

struct HostCallbacks {
  std::function<std::filesystem::path()> get_disks_dir;
  std::function<std::filesystem::path()> get_docs_dir;
  std::function<void(int unit, const std::string& path)> insert_adf;
  std::function<void(HWND owner, const std::string& path)> insert_cdrom;
  std::function<void(HWND owner, int unit)> browse_mount_lha;
  std::function<void()> reboot_amiga;
  std::function<void()> on_doc_downloaded;
};

// --- String & HTML Helpers ---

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

inline std::string trim_ascii(const std::string& s) {
  size_t b = 0;
  while (b < s.size() && static_cast<unsigned char>(s[b]) <= ' ') ++b;
  size_t e = s.size();
  while (e > b && static_cast<unsigned char>(s[e - 1]) <= ' ') --e;
  return s.substr(b, e - b);
}

inline std::string url_encode(const std::string& s) {
  static const char hex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(s.size() * 3);
  for (unsigned char c : s) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
        c == '.' || c == '~') {
      out.push_back(static_cast<char>(c));
    } else if (c == ' ') {
      out.push_back('+');
    } else {
      out.push_back('%');
      out.push_back(hex[(c >> 4) & 0xF]);
      out.push_back(hex[c & 0xF]);
    }
  }
  return out;
}

inline std::string url_decode(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size()) {
      auto hex_val = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
      };
      int hi = hex_val(s[i + 1]);
      int lo = hex_val(s[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    } else if (s[i] == '+') {
      out.push_back(' ');
      continue;
    }
    out.push_back(s[i]);
  }
  return out;
}

inline std::string html_decode(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '&') {
      if (s.compare(i, 5, "&amp;") == 0) {
        out.push_back('&');
        i += 4;
        continue;
      }
      if (s.compare(i, 4, "&lt;") == 0) {
        out.push_back('<');
        i += 3;
        continue;
      }
      if (s.compare(i, 4, "&gt;") == 0) {
        out.push_back('>');
        i += 3;
        continue;
      }
      if (s.compare(i, 6, "&quot;") == 0) {
        out.push_back('"');
        i += 5;
        continue;
      }
      if (s.compare(i, 6, "&nbsp;") == 0) {
        out.push_back(' ');
        i += 5;
        continue;
      }
      if (s.compare(i, 6, "&#039;") == 0 || s.compare(i, 5, "&#39;") == 0) {
        out.push_back('\'');
        i += (s[i + 2] == '0') ? 5 : 4;
        continue;
      }
    }
    out.push_back(s[i]);
  }
  return out;
}

inline std::string strip_tags(const std::string& html) {
  std::string out;
  out.reserve(html.size());
  bool in_tag = false;
  for (char c : html) {
    if (c == '<') {
      in_tag = true;
    } else if (c == '>') {
      in_tag = false;
    } else if (!in_tag) {
      out.push_back(c);
    }
  }
  return trim_ascii(html_decode(out));
}

inline std::string strip_html_tags(const std::string& html) {
  return strip_tags(html);
}

inline std::string sanitize_filename(std::string name) {
  for (char& c : name) {
    if (c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' || c == '?' || c == '*' ||
        static_cast<unsigned char>(c) < 32) {
      c = '_';
    }
  }
  name = trim_ascii(name);
  while (!name.empty() && name.back() == '.') name.pop_back();
  if (name.empty()) name = "download.bin";
  return name;
}

inline bool matches_all_words(const std::string& haystack_lower, const std::string& query) {
  std::string q = to_lower_ascii(trim_ascii(query));
  if (q.empty()) return true;
  size_t pos = 0;
  while (pos < q.size()) {
    while (pos < q.size() && q[pos] == ' ') ++pos;
    if (pos >= q.size()) break;
    size_t end = q.find(' ', pos);
    if (end == std::string::npos) end = q.size();
    std::string word = q.substr(pos, end - pos);
    if (!word.empty() && haystack_lower.find(word) == std::string::npos) return false;
    pos = end;
  }
  return true;
}

// --- WinHTTP Client ---

struct HttpResponse {
  DWORD status_code = 0;
  std::string body;
  std::string content_disposition;
  std::string error;
};

inline HttpResponse http_get(const std::string& url_utf8, int timeout_ms = 12000,
                             std::function<void(size_t, size_t)> progress_cb = nullptr) {
  HttpResponse resp;
  std::wstring wurl = to_wide(url_utf8);
  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof(uc);
  wchar_t host[256] = {};
  wchar_t path[2048] = {};
  uc.lpszHostName = host;
  uc.dwHostNameLength = _countof(host);
  uc.lpszUrlPath = path;
  uc.dwUrlPathLength = _countof(path);
  if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
    resp.error = "Invalid URL";
    return resp;
  }

  HINTERNET hSession = WinHttpOpen(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) Amiga500Emulator/1.0",
                                   WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!hSession) {
    resp.error = "WinHttpOpen failed";
    return resp;
  }
  WinHttpSetTimeouts(hSession, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

  HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
  if (!hConnect) {
    WinHttpCloseHandle(hSession);
    resp.error = "Connection failed";
    return resp;
  }

  DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
  HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                          WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
  if (!hRequest) {
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    resp.error = "OpenRequest failed";
    return resp;
  }

  if (uc.nScheme == INTERNET_SCHEME_HTTPS) {
    DWORD sec_flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                      SECURITY_FLAG_IGNORE_CERT_DATE_INVALID;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_SECURITY_FLAGS, &sec_flags, sizeof(sec_flags));
  }

  BOOL sent = WinHttpSendRequest(hRequest, L"Accept: text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8\r\n",
                                 -1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
  if (!sent || !WinHttpReceiveResponse(hRequest, nullptr)) {
    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    resp.error = "Request timed out or unreachable";
    return resp;
  }

  DWORD status = 0;
  DWORD status_sz = sizeof(status);
  WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                      &status, &status_sz, WINHTTP_NO_HEADER_INDEX);
  resp.status_code = status;

  DWORD content_len = 0;
  DWORD cl_sz = sizeof(content_len);
  WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                      &content_len, &cl_sz, WINHTTP_NO_HEADER_INDEX);

  wchar_t cd_buf[512] = {};
  DWORD cd_sz = sizeof(cd_buf);
  if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_DISPOSITION, WINHTTP_HEADER_NAME_BY_INDEX, cd_buf, &cd_sz,
                          WINHTTP_NO_HEADER_INDEX)) {
    resp.content_disposition = to_utf8(cd_buf);
  }

  DWORD avail = 0;
  while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
    size_t old_sz = resp.body.size();
    resp.body.resize(old_sz + avail);
    DWORD read = 0;
    if (!WinHttpReadData(hRequest, resp.body.data() + old_sz, avail, &read)) {
      resp.body.resize(old_sz);
      break;
    }
    resp.body.resize(old_sz + read);
    if (progress_cb) progress_cb(resp.body.size(), content_len);
  }

  WinHttpCloseHandle(hRequest);
  WinHttpCloseHandle(hConnect);
  WinHttpCloseHandle(hSession);
  return resp;
}

// --- Site Parsers ---

// 1. Aminet parser (https://aminet.net/search?query=...)
inline std::vector<SearchResult> search_aminet(const std::string& query, int category_idx) {
  std::vector<SearchResult> out;
  std::string q = trim_ascii(query);
  std::string path_filter;
  if (category_idx == 1) path_filter = "game";
  else if (category_idx == 2) path_filter = "demo";
  else if (category_idx == 3) path_filter = "util";
  if (q.empty()) {
    q = path_filter.empty() ? "amiga" : path_filter;
  }
  std::string url = "https://aminet.net/search?query=" + url_encode(q);
  if (!path_filter.empty()) url += "&path=" + path_filter;

  HttpResponse resp = http_get(url, 12000);
  if (resp.status_code != 200 || resp.body.empty()) return out;

  const std::string& h = resp.body;
  size_t pos = 0;
  while ((pos = h.find("class=\"name_col\"", pos)) != std::string::npos) {
    size_t tr_end = h.find("</tr>", pos);
    if (tr_end == std::string::npos) tr_end = std::min(h.size(), pos + 1500);
    std::string row = h.substr(pos, tr_end - pos);
    pos = tr_end;

    // Extract first <a href="/...">filename</a>
    size_t ah = row.find("href=\"/");
    if (ah == std::string::npos) continue;
    ah += 6;  // points at '/'
    size_t aq = row.find('"', ah);
    if (aq == std::string::npos) continue;
    std::string rel_href = row.substr(ah, aq - ah);  // e.g. /util/moni/SysInfo.lha
    size_t gt = row.find('>', aq);
    size_t lt = (gt != std::string::npos) ? row.find("</a>", gt) : std::string::npos;
    std::string fname = (gt != std::string::npos && lt != std::string::npos) ? strip_tags(row.substr(gt + 1, lt - gt - 1))
                                                                             : rel_href;

    // Category from path (e.g. util/moni)
    std::string cat;
    size_t last_slash = rel_href.rfind('/');
    if (last_slash != std::string::npos && last_slash > 1) {
      cat = rel_href.substr(1, last_slash - 1);
    }

    // Extract description from /package/... link
    std::string desc;
    std::string pkg_url = "https://aminet.net" + rel_href;
    size_t pkg_pos = row.find("href=\"/package/");
    if (pkg_pos != std::string::npos) {
      size_t pq = row.find('"', pkg_pos + 6);
      if (pq != std::string::npos) {
        pkg_url = "https://aminet.net" + row.substr(pkg_pos + 6, pq - (pkg_pos + 6));
        size_t pgt = row.find('>', pq);
        size_t plt = (pgt != std::string::npos) ? row.find("</a>", pgt) : std::string::npos;
        if (pgt != std::string::npos && plt != std::string::npos) {
          desc = strip_tags(row.substr(pgt + 1, plt - pgt - 1));
        }
      }
    }

    // Extract size cell if present (looks like >42K< or >1.2M<)
    std::string sz_str = "LHA/Arch";
    size_t dot = fname.rfind('.');
    if (dot != std::string::npos) {
      sz_str = to_lower_ascii(fname.substr(dot + 1));
      for (char& c : sz_str) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    for (size_t s_scan = 0; (s_scan = row.find("align=\"right\"", s_scan)) != std::string::npos; s_scan += 13) {
      size_t td_end = row.find("</td>", s_scan);
      if (td_end != std::string::npos) {
        std::string cell = strip_tags(row.substr(s_scan + 13, td_end - (s_scan + 13)));
        if (!cell.empty() && (cell.back() == 'K' || cell.back() == 'M' || cell.back() == 'B')) {
          sz_str += " (" + cell + ")";
          break;
        }
      }
    }

    SearchResult sr;
    sr.title = fname;
    sr.source = "Aminet";
    sr.category = cat;
    sr.size_or_fmt = sz_str;
    sr.description = desc.empty() ? fname : desc;
    sr.download_url = "https://aminet.net" + rel_href;
    sr.page_url = pkg_url;
    sr.suggested_filename = sanitize_filename(fname);
    out.push_back(std::move(sr));
  }
  return out;
}

// 2. Amiga 500 Archive parser (https://amiga500archive.com/)
inline std::vector<SearchResult> search_amiga500archive(const std::string& query, int category_idx) {
  std::vector<SearchResult> out;
  std::string q = trim_ascii(query);
  std::string url;
  if (!q.empty()) {
    url = "https://amiga500archive.com/items.php?search=" + url_encode(q);
  } else {
    const char* cat = "top";
    if (category_idx == 1) cat = "games";
    else if (category_idx == 2) cat = "demos";
    else if (category_idx == 3) cat = "tools";
    else if (category_idx == 4) cat = "originals";
    url = std::string("https://amiga500archive.com/items.php?category=") + cat;
  }

  HttpResponse resp = http_get(url, 12000);
  if (resp.status_code != 200 || resp.body.empty()) return out;

  const std::string& h = resp.body;
  size_t pos = 0;
  while ((pos = h.find("item-line", pos)) != std::string::npos) {
    size_t next_pos = h.find("item-line", pos + 9);
    std::string block = h.substr(pos, (next_pos != std::string::npos) ? (next_pos - pos) : (h.size() - pos));
    pos = (next_pos != std::string::npos) ? next_pos : h.size();

    // Category from files/_images/<cat>/
    std::string cat = "ADF / ZIP";
    size_t img_pos = block.find("files/_images/");
    if (img_pos != std::string::npos) {
      size_t s1 = img_pos + 14;
      size_t s2 = block.find('/', s1);
      if (s2 != std::string::npos && s2 > s1) {
        cat = block.substr(s1, s2 - s1);
        if (!cat.empty()) cat[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(cat[0])));
      }
    }

    // Title from <div class="title">...</div>
    std::string title;
    size_t t_pos = block.find("class=\"title\">");
    if (t_pos != std::string::npos) {
      size_t t_end = block.find("</div>", t_pos + 14);
      if (t_end != std::string::npos) {
        title = strip_tags(block.substr(t_pos + 14, t_end - (t_pos + 14)));
      }
    }

    // Group / authors from items.php?search=... links inside item-group
    std::string group;
    size_t g_pos = 0;
    while ((g_pos = block.find("items.php?search=", g_pos)) != std::string::npos) {
      size_t gt = block.find('>', g_pos);
      size_t lt = (gt != std::string::npos) ? block.find("</a>", gt) : std::string::npos;
      if (gt != std::string::npos && lt != std::string::npos) {
        std::string gname = strip_tags(block.substr(gt + 1, lt - gt - 1));
        if (!gname.empty()) {
          if (!group.empty()) group += " / ";
          group += gname;
        }
      }
      g_pos = (lt != std::string::npos) ? lt : (g_pos + 17);
    }

    // Download link from dl.php?id=...
    size_t dl_pos = block.find("dl.php?id=");
    if (dl_pos == std::string::npos) continue;
    size_t dl_end = block.find('"', dl_pos);
    if (dl_end == std::string::npos) continue;
    std::string dl_rel = block.substr(dl_pos, dl_end - dl_pos);

    if (title.empty()) title = dl_rel;

    SearchResult sr;
    sr.title = title;
    sr.source = "Amiga 500 Archive";
    sr.category = cat;
    sr.size_or_fmt = "ZIP (ADF)";
    sr.description = group.empty() ? ("Amiga 500 " + cat + " — " + title) : (group + " (" + cat + ")");
    sr.download_url = "https://amiga500archive.com/" + dl_rel;
    sr.page_url = url;
    sr.suggested_filename = sanitize_filename(title + ".zip");
    out.push_back(std::move(sr));
  }
  return out;
}

// 3. Archive.org CommodoreAmigaApplicationsADF cached directory parser
inline std::mutex g_archive_cache_mtx;
inline std::vector<std::pair<std::string, std::string>> g_archive_apps_cache;  // (href, decoded_title)

inline std::vector<SearchResult> search_archive_org_apps(const std::string& query) {
  std::vector<SearchResult> out;
  {
    std::lock_guard<std::mutex> lk(g_archive_cache_mtx);
    if (g_archive_apps_cache.empty()) {
      HttpResponse resp = http_get("https://archive.org/download/CommodoreAmigaApplicationsADF", 18000);
      if (resp.status_code == 200 && !resp.body.empty()) {
        const std::string& h = resp.body;
        size_t pos = 0;
        while ((pos = h.find("href=\"", pos)) != std::string::npos) {
          pos += 6;
          size_t q = h.find('"', pos);
          if (q == std::string::npos) break;
          std::string href = h.substr(pos, q - pos);
          pos = q + 1;
          if (href.size() > 4 && href[0] != '/' && href[0] != '#' && href.find("://") == std::string::npos &&
              href.back() != '/') {
            std::string low = to_lower_ascii(href);
            if (low.ends_with(".zip") || low.ends_with(".adf") || low.ends_with(".dms") || low.ends_with(".lha")) {
              std::string decoded = url_decode(href);
              g_archive_apps_cache.emplace_back(href, decoded);
            }
          }
        }
      }
    }
  }

  std::lock_guard<std::mutex> lk(g_archive_cache_mtx);
  for (const auto& [href, decoded] : g_archive_apps_cache) {
    std::string low = to_lower_ascii(decoded);
    if (!matches_all_words(low, query)) continue;
    std::string title = decoded;
    if (title.size() > 4 && to_lower_ascii(title.substr(title.size() - 4)) == ".zip") {
      title.resize(title.size() - 4);
    }
    SearchResult sr;
    sr.title = title;
    sr.source = "Archive.org ADF";
    sr.category = "Applications";
    sr.size_or_fmt = "ZIP (ADF)";
    sr.description = decoded;
    sr.download_url = "https://archive.org/download/CommodoreAmigaApplicationsADF/" + href;
    sr.page_url = "https://archive.org/details/CommodoreAmigaApplicationsADF";
    sr.suggested_filename = sanitize_filename(decoded);
    out.push_back(std::move(sr));
    if (out.size() >= 300) break;
  }
  return out;
}

// 4. Lemon Amiga parser (https://www.lemonamiga.com/games/list.php?list_title=...)
inline std::vector<SearchResult> search_lemon_amiga(const std::string& query) {
  std::vector<SearchResult> out;
  std::string q = trim_ascii(query);
  std::string search_url = q.empty() ? "https://www.lemonamiga.com/games/"
                                     : ("https://www.lemonamiga.com/games/list.php?list_title=" + url_encode(q));
  HttpResponse resp = http_get(search_url, 8000);
  if (resp.status_code == 200 && !resp.body.empty()) {
    const std::string& h = resp.body;
    size_t pos = 0;
    while ((pos = h.find("details.php?id=", pos)) != std::string::npos) {
      size_t q_end = h.find_first_of("\"' >", pos);
      if (q_end == std::string::npos) break;
      std::string rel = h.substr(pos, q_end - pos);
      size_t gt = h.find('>', q_end);
      size_t lt = (gt != std::string::npos) ? h.find("</a>", gt) : std::string::npos;
      std::string title =
          (gt != std::string::npos && lt != std::string::npos) ? strip_tags(h.substr(gt + 1, lt - gt - 1)) : "";
      pos = (lt != std::string::npos) ? lt : (q_end + 1);
      if (title.empty()) continue;
      std::string full_page = "https://www.lemonamiga.com/games/" + rel;
      bool dup = false;
      for (const auto& existing : out) {
        if (existing.page_url == full_page) {
          dup = true;
          break;
        }
      }
      if (dup) continue;
      SearchResult sr;
      sr.title = title;
      sr.source = "Lemon Amiga";
      sr.category = "Games";
      sr.size_or_fmt = "Web Page";
      sr.description = "Lemon Amiga Game Entry (Double-click to open game page)";
      sr.download_url = full_page;
      sr.page_url = full_page;
      sr.browser_only = true;
      out.push_back(std::move(sr));
    }
  }
  if (out.empty()) {
    SearchResult sr;
    sr.title = q.empty() ? "Browse Lemon Amiga Games Database" : ("Search Lemon Amiga for \"" + q + "\"");
    sr.source = "Lemon Amiga";
    sr.category = "Games DB";
    sr.size_or_fmt = "Browser";
    sr.description = "Open Lemon Amiga search in your browser (Cloudflare protected)";
    sr.download_url = search_url;
    sr.page_url = search_url;
    sr.browser_only = true;
    out.push_back(std::move(sr));
  }
  return out;
}

// 5. AmigaCity parser (https://amigacity.xyz/index.php/downloads)
inline std::vector<SearchResult> search_amigacity(const std::string& query) {
  std::vector<SearchResult> out;
  const std::string base_url = "https://amigacity.xyz/index.php/downloads";
  HttpResponse resp = http_get(base_url, 6000);
  if (resp.status_code == 200 && !resp.body.empty()) {
    const std::string& h = resp.body;
    size_t pos = 0;
    while ((pos = h.find("<a ", pos)) != std::string::npos) {
      size_t href_p = h.find("href=\"", pos);
      if (href_p == std::string::npos || href_p > pos + 200) {
        pos += 3;
        continue;
      }
      href_p += 6;
      size_t q_end = h.find('"', href_p);
      if (q_end == std::string::npos) break;
      std::string href = h.substr(href_p, q_end - href_p);
      size_t gt = h.find('>', q_end);
      size_t lt = (gt != std::string::npos) ? h.find("</a>", gt) : std::string::npos;
      std::string text =
          (gt != std::string::npos && lt != std::string::npos) ? strip_tags(h.substr(gt + 1, lt - gt - 1)) : "";
      pos = (lt != std::string::npos) ? lt : (q_end + 1);
      std::string low_href = to_lower_ascii(href);
      if (text.empty()) continue;
      bool is_dl = low_href.find("download") != std::string::npos || low_href.ends_with(".adf") ||
                   low_href.ends_with(".lha") || low_href.ends_with(".zip") || low_href.ends_with(".iso") ||
                   low_href.ends_with(".hdf") || low_href.ends_with(".hdz");
      if (!is_dl) continue;
      if (!matches_all_words(to_lower_ascii(text + " " + href), query)) continue;
      std::string full_url = href.starts_with("http")
                                 ? href
                                 : (href.starts_with("/") ? ("https://amigacity.xyz" + href)
                                                          : ("https://amigacity.xyz/" + href));
      bool direct_file = low_href.ends_with(".adf") || low_href.ends_with(".lha") || low_href.ends_with(".zip") ||
                         low_href.ends_with(".iso") || low_href.ends_with(".dms");
      SearchResult sr;
      sr.title = text;
      sr.source = "AmigaCity";
      sr.category = "Downloads";
      sr.size_or_fmt = direct_file ? "Archive" : "Web Page";
      sr.description = full_url;
      sr.download_url = full_url;
      sr.page_url = full_url;
      sr.suggested_filename = sanitize_filename(text);
      sr.browser_only = !direct_file;
      out.push_back(std::move(sr));
    }
  }
  if (out.empty()) {
    SearchResult sr;
    sr.title = query.empty() ? "Browse AmigaCity Downloads" : ("Browse AmigaCity Downloads for \"" + query + "\"");
    sr.source = "AmigaCity";
    sr.category = "Downloads";
    sr.size_or_fmt = "Browser";
    sr.description = "Open https://amigacity.xyz/index.php/downloads in your browser";
    sr.download_url = base_url;
    sr.page_url = base_url;
    sr.browser_only = true;
    out.push_back(std::move(sr));
  }
  return out;
}

// Encode a slash-delimited relative path for https://grandis.nu/turran/FTP/
inline std::string url_encode_turran_path(const std::string& rel_path) {
  static const char hex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(rel_path.size() * 2);
  for (unsigned char c : rel_path) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~' || c == '/') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(hex[(c >> 4) & 0xF]);
      out.push_back(hex[c & 0xF]);
    }
  }
  return out;
}

// 6. Turran FTP Archive parser (https://grandis.nu/turran/FTP/ & https://grandis.nu/turransearch/)
inline std::vector<SearchResult> search_turran_ftp(const std::string& query, int category_idx) {
  std::vector<SearchResult> out;
  std::string q = trim_ascii(query);

  if (!q.empty()) {
    std::string url = "https://grandis.nu/turransearch/search.php?_search_=1&search=" + url_encode(q);
    if (category_idx == 1) url += "&category_id=GameBase+Amiga+2";
    else if (category_idx == 3) url += "&category_id=Non+TOSEC+Applications";
    HttpResponse resp = http_get(url, 12000);
    if (resp.status_code == 200 && !resp.body.empty()) {
      const std::string& h = resp.body;
      size_t pos = 0;
      const std::string prefix = "href=\"ftp://ftp:any@ftp2.grandis.nu/";
      while ((pos = h.find(prefix, pos)) != std::string::npos) {
        pos += prefix.size();
        size_t q_end = h.find('"', pos);
        if (q_end == std::string::npos) break;
        std::string rel_path = html_decode(h.substr(pos, q_end - pos));
        pos = q_end + 1;
        if (rel_path.empty()) continue;

        size_t slash = rel_path.rfind('/');
        std::string fname = (slash != std::string::npos) ? rel_path.substr(slash + 1) : rel_path;
        std::string folder = (slash != std::string::npos) ? rel_path.substr(0, slash) : "FTP";
        if (fname.empty()) continue;

        std::string ext = "FILE";
        size_t dot = fname.rfind('.');
        if (dot != std::string::npos) {
          ext = fname.substr(dot + 1);
          for (char& ch : ext) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        }
        std::string https_url = "https://grandis.nu/turran/FTP/" + url_encode_turran_path(rel_path);
        std::string dir_url = "https://grandis.nu/turran/FTP/" + url_encode_turran_path(folder) + "/";

        SearchResult sr;
        sr.title = fname;
        sr.source = "Turran FTP";
        sr.category = folder.substr(0, std::min<size_t>(28, folder.size()));
        sr.size_or_fmt = ext;
        sr.description = "/" + rel_path;
        sr.download_url = https_url;
        sr.page_url = dir_url;
        sr.suggested_filename = sanitize_filename(fname);
        out.push_back(std::move(sr));
      }
    }
  } else {
    // When query is empty, list the Turran FTP Amiga Hardware Driver Disks directory
    // (https://grandis.nu/turran/FTP/Non%20TOSEC%20Applications/Disk/Driver/)
    const std::string drv_url = "https://grandis.nu/turran/FTP/Non%20TOSEC%20Applications/Disk/Driver/";
    HttpResponse resp = http_get(drv_url, 12000);
    if (resp.status_code == 200 && !resp.body.empty()) {
      const std::string& h = resp.body;
      size_t pos = 0;
      while ((pos = h.find("<a href=\"", pos)) != std::string::npos) {
        pos += 9;
        size_t q_end = h.find('"', pos);
        if (q_end == std::string::npos) break;
        std::string href = h.substr(pos, q_end - pos);
        pos = q_end + 1;
        if (href.empty() || href[0] == '?' || href[0] == '/' || href.back() == '/') continue;
        std::string decoded = url_decode(href);
        std::string low = to_lower_ascii(decoded);
        if (low.ends_with(".dms") || low.ends_with(".adf") || low.ends_with(".lha") || low.ends_with(".zip")) {
          std::string ext = decoded.substr(decoded.rfind('.') + 1);
          for (char& ch : ext) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
          SearchResult sr;
          sr.title = decoded;
          sr.source = "Turran FTP";
          sr.category = "Disk/Driver";
          sr.size_or_fmt = ext;
          sr.description = "Turran FTP Amiga Hardware Expansion Driver Disk (/Non TOSEC Applications/Disk/Driver/" + decoded + ")";
          sr.download_url = drv_url + href;
          sr.page_url = drv_url;
          sr.suggested_filename = sanitize_filename(decoded);
          out.push_back(std::move(sr));
          if (out.size() >= 180) break;
        }
      }
    }
  }

  if (out.empty()) {
    SearchResult sr;
    sr.title = q.empty() ? "Browse Turran FTP Archive (grandis.nu/turran/FTP/)"
                         : ("Search Turran FTP for \"" + q + "\"");
    sr.source = "Turran FTP";
    sr.category = "FTP Archive";
    sr.size_or_fmt = "Browser";
    sr.description = "https://grandis.nu/turran/FTP/ — The Ultimate Retro Repository for Amiga Nuts";
    sr.download_url = "https://grandis.nu/turran/FTP/";
    sr.page_url = "https://grandis.nu/turran/FTP/";
    sr.browser_only = true;
    out.push_back(std::move(sr));
  }
  return out;
}

// --- 6. ClassicAmiga Reference Books (http://wiki.classicamiga.com/Amiga_Reference_Books) ---
inline std::vector<SearchResult> search_classicamiga_books(const std::string& query) {
  std::vector<SearchResult> out;
  std::string q = trim_ascii(query);
  std::string q_low = to_lower_ascii(q);

  HttpResponse resp = http_get("http://wiki.classicamiga.com/Amiga_Reference_Books", 15000);
  if (resp.status_code == 200 && !resp.body.empty()) {
    size_t body_start = resp.body.find("Amiga_Reference_Book_list");
    if (body_start == std::string::npos) body_start = 0;
    std::string publisher = "Amiga Reference Books";
    size_t pos = body_start;
    while (pos < resp.body.size() && out.size() < 250) {
      size_t next_h3 = resp.body.find("<h3", pos);
      size_t next_li = resp.body.find("<li>", pos);
      if (next_li == std::string::npos) break;
      if (next_h3 != std::string::npos && next_h3 < next_li) {
        size_t h3_end = resp.body.find("</h3>", next_h3);
        if (h3_end != std::string::npos) {
          std::string h_txt = trim_ascii(strip_html_tags(resp.body.substr(next_h3, h3_end - next_h3)));
          if (!h_txt.empty()) publisher = h_txt;
          pos = h3_end + 5;
          continue;
        }
      }
      size_t li_end = resp.body.find("</li>", next_li);
      size_t sub_ul = resp.body.find("<ul>", next_li + 4);
      size_t stop_at = (li_end != std::string::npos) ? li_end : (next_li + 300);
      if (sub_ul != std::string::npos && sub_ul < stop_at) stop_at = sub_ul;
      std::string raw = resp.body.substr(next_li + 4, stop_at - (next_li + 4));
      pos = (sub_ul != std::string::npos && sub_ul < li_end) ? sub_ul + 4 : ((li_end != std::string::npos) ? li_end + 5 : stop_at);

      std::string text = trim_ascii(strip_html_tags(raw));
      if (text.size() < 4 || text.find("? ") != std::string::npos || text.back() == '?') continue;
      if (text.find("tocnumber") != std::string::npos) continue;

      std::string title = text;
      std::string details = "Publisher: " + publisher;
      size_t dash = text.find(" - ");
      if (dash != std::string::npos && dash > 3) {
        std::string left = trim_ascii(text.substr(0, dash));
        std::string right = trim_ascii(text.substr(dash + 3));
        if (left.rfind("Book #", 0) == 0) {
          size_t dash2 = right.find(" - ");
          if (dash2 != std::string::npos) {
            title = left + ": " + trim_ascii(right.substr(0, dash2));
            details = publisher + " — " + trim_ascii(right.substr(dash2 + 3));
          } else {
            title = left + ": " + right;
          }
        } else {
          title = left;
          details = publisher + " — " + right;
        }
      }

      if (!q_low.empty()) {
        std::string hay = to_lower_ascii(title + " " + details + " " + publisher);
        if (hay.find(q_low) == std::string::npos) continue;
      }

      SearchResult sr;
      sr.title = title;
      sr.source = "ClassicAmiga Books";
      sr.category = "Reference Book";
      sr.size_or_fmt = "Book / HTML";
      sr.description = details + " (wiki.classicamiga.com/Amiga_Reference_Books)";
      sr.download_url = "http://wiki.classicamiga.com/Amiga_Reference_Books#" + url_encode(title);
      sr.page_url = "http://wiki.classicamiga.com/Amiga_Reference_Books";
      sr.suggested_filename = sanitize_filename("Book_" + title + ".html");
      sr.is_document = true;
      out.push_back(std::move(sr));
    }
  }
  return out;
}

// --- 7. Commodore.Software Amiga Manuals (https://commodore.software/downloads/category/919-amiga-manuals) ---
inline std::vector<SearchResult> search_commodore_software_manuals(const std::string& query) {
  std::vector<SearchResult> out;
  std::string q = trim_ascii(query);
  std::string q_low = to_lower_ascii(q);

  struct SubCat {
    const char* path;
    const char* label;
  };
  static constexpr SubCat kSubCats[] = {
      {"/downloads/category/921-amiga-hardware-manuals?limit=0", "Hardware Manual"},
      {"/downloads/category/922-amiga-software-manuals?limit=0", "Software Manual"},
      {"/downloads/category/923-amiga-game-manuals?limit=0", "Game Manual"},
      {"/downloads/category/924-amiga-service-manuals?limit=0", "Service Manual"},
  };

  for (const auto& sc : kSubCats) {
    std::string url = std::string("https://commodore.software") + sc.path;
    HttpResponse resp = http_get(url, 15000);
    if (resp.status_code != 200 || resp.body.empty()) continue;

    size_t pos = 0;
    while (pos < resp.body.size() && out.size() < 220) {
      size_t dl_pos = resp.body.find("href=\"/downloads/download/", pos);
      if (dl_pos == std::string::npos) break;
      size_t href_start = dl_pos + 6;
      size_t href_end = resp.body.find('"', href_start);
      if (href_end == std::string::npos) break;
      std::string rel_dl = resp.body.substr(href_start, href_end - href_start);
      size_t gt = resp.body.find('>', href_end);
      size_t a_end = (gt != std::string::npos) ? resp.body.find("</a>", gt) : std::string::npos;
      if (gt == std::string::npos || a_end == std::string::npos) {
        pos = href_end + 1;
        continue;
      }
      std::string title = trim_ascii(strip_html_tags(resp.body.substr(gt + 1, a_end - (gt + 1))));
      pos = a_end + 4;
      if (title.empty() || title == "Download") continue;

      // Convert /downloads/download/<cat>/<slug> to direct download endpoint /downloads/send/<cat>/<slug>
      std::string send_rel = rel_dl;
      size_t d_idx = send_rel.find("/downloads/download/");
      if (d_idx != std::string::npos) {
        send_rel.replace(d_idx, 20, "/downloads/send/");
      }
      // Look ahead for short description or file size
      std::string snippet = resp.body.substr(pos, std::min<size_t>(900, resp.body.size() - pos));
      std::string desc = std::string(sc.label) + " — Commodore.Software Amiga Manuals Repository";
      size_t desc_div = snippet.find("jd_files_desc");
      if (desc_div != std::string::npos) {
        size_t p_end = snippet.find("</div>", desc_div);
        if (p_end != std::string::npos) {
          std::string d_txt = trim_ascii(strip_html_tags(snippet.substr(desc_div + 15, p_end - (desc_div + 15))));
          if (!d_txt.empty()) desc = d_txt;
        }
      }

      if (!q_low.empty()) {
        std::string hay = to_lower_ascii(title + " " + desc + " " + sc.label);
        if (hay.find(q_low) == std::string::npos) continue;
      }

      SearchResult sr;
      sr.title = title;
      sr.source = "Commodore.Software";
      sr.category = sc.label;
      sr.size_or_fmt = "PDF / Manual";
      sr.description = desc;
      sr.download_url = "https://commodore.software" + send_rel;
      sr.page_url = "https://commodore.software" + rel_dl;
      sr.suggested_filename = sanitize_filename(title + ".pdf");
      sr.is_document = true;
      out.push_back(std::move(sr));
    }
  }
  return out;
}

// --- 8. AmigaDB Docs & Doc Disks (https://amigadb.net/category/10/docs) ---
inline std::string unescape_json_str(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\\' && i + 1 < s.size()) {
      char n = s[i + 1];
      if (n == '/' || n == '"' || n == '\\') {
        out.push_back(n);
        ++i;
        continue;
      }
      if (n == 'u' && i + 5 < s.size()) {
        std::string hex = s.substr(i + 2, 4);
        if (hex == "00b7" || hex == "2013" || hex == "2014") {
          out += " - ";
        } else if (hex == "0026") {
          out.push_back('&');
        }
        i += 5;
        continue;
      }
    }
    out.push_back(s[i]);
  }
  return out;
}

inline std::string extract_json_str_field(const std::string& obj, const std::string& key) {
  std::string pat = "\"" + key + "\":\"";
  size_t p = obj.find(pat);
  if (p == std::string::npos) return "";
  p += pat.size();
  std::string val;
  while (p < obj.size()) {
    if (obj[p] == '\\' && p + 1 < obj.size()) {
      val.push_back(obj[p]);
      val.push_back(obj[p + 1]);
      p += 2;
      continue;
    }
    if (obj[p] == '"') break;
    val.push_back(obj[p]);
    ++p;
  }
  return unescape_json_str(val);
}

inline std::vector<SearchResult> search_amigadb_docs(const std::string& query) {
  std::vector<SearchResult> out;
  std::string q = trim_ascii(query);
  std::string q_low = to_lower_ascii(q);

  for (int page = 1; page <= 4; ++page) {
    std::string url = (page == 1) ? "https://amigadb.net/category/10/docs"
                                  : ("https://amigadb.net/category/10/docs?page=" + std::to_string(page));
    HttpResponse resp = http_get(url, 15000);
    if (resp.status_code != 200 || resp.body.empty()) break;

    size_t jstart = resp.body.find("id=\"amigadb-archive-gallery-data\">");
    if (jstart == std::string::npos) break;
    jstart += 34;
    size_t jend = resp.body.find("</script>", jstart);
    if (jend == std::string::npos) break;
    std::string json = resp.body.substr(jstart, jend - jstart);

    size_t items_pos = json.find("\"items\":[");
    if (items_pos == std::string::npos) break;
    size_t pos = items_pos + 9;
    while (pos < json.size()) {
      size_t obj_start = json.find("{\"id\":", pos);
      if (obj_start == std::string::npos) break;
      size_t obj_end = json.find(",\"context\":\"archive\"}", obj_start);
      if (obj_end == std::string::npos) obj_end = json.find("},{\"id\":", obj_start);
      if (obj_end == std::string::npos) break;
      std::string obj = json.substr(obj_start, obj_end - obj_start + 1);
      pos = obj_end + 1;

      std::string title = extract_json_str_field(obj, "title");
      std::string item_url = extract_json_str_field(obj, "url");
      std::string group = extract_json_str_field(obj, "group");
      std::string pub = extract_json_str_field(obj, "published");
      bool has_disk = obj.find("\"hasDisk\":true") != std::string::npos;

      if (title.empty() || item_url.empty()) continue;
      std::string full_title = group.empty() ? title : (title + " (" + group + ")");
      std::string desc = "Amiga Scene Doc Disk / Magazine by " + (group.empty() ? "Unknown" : group);
      if (!pub.empty()) desc += " (" + pub + ")";
      desc += " — Supports both Download & Read (Docs/) and Mount Disk (DF0:/DF1:)";

      if (!q_low.empty()) {
        std::string hay = to_lower_ascii(full_title + " " + desc);
        if (hay.find(q_low) == std::string::npos) continue;
      }

      SearchResult sr;
      sr.title = full_title;
      sr.source = "AmigaDB Docs";
      sr.category = "Docs & Disk";
      sr.size_or_fmt = has_disk ? "ADF / DMS + Doc" : "DMS Disk + Doc";
      sr.description = desc;
      sr.download_url = item_url;
      sr.page_url = item_url;
      sr.suggested_filename = sanitize_filename(full_title + ".dms");
      sr.is_document = true;
      sr.has_disk = true;
      out.push_back(std::move(sr));
    }
    if (q_low.empty() && out.size() >= 60) break;
  }
  return out;
}

// --- 9. BBOAH Manuals Online Forum Directory (https://bigbookofamigahardware.com/forum/yaf_postst23_Manuals-online.aspx) ---
inline std::vector<SearchResult> search_bboah_manuals_online(const std::string& query) {
  std::vector<SearchResult> out;
  std::string q = trim_ascii(query);
  std::string q_low = to_lower_ascii(q);

  HttpResponse resp = http_get("https://bigbookofamigahardware.com/forum/yaf_postst23_Manuals-online.aspx", 15000);
  if (resp.status_code == 200 && !resp.body.empty()) {
    size_t pos = 0;
    while (pos < resp.body.size() && out.size() < 260) {
      size_t b_start = resp.body.find("<b>", pos);
      if (b_start == std::string::npos) break;
      size_t b_end = resp.body.find("</b>", b_start + 3);
      if (b_end == std::string::npos) break;
      std::string hw_name = trim_ascii(strip_html_tags(resp.body.substr(b_start + 3, b_end - (b_start + 3))));
      size_t br = resp.body.find("<br", b_end + 4);
      size_t p_end = resp.body.find("</p>", b_end + 4);
      size_t line_end = std::min(br != std::string::npos ? br : resp.body.size(),
                                 p_end != std::string::npos ? p_end : resp.body.size());
      std::string desc_part = trim_ascii(strip_html_tags(resp.body.substr(b_end + 4, std::min<size_t>(180, line_end - (b_end + 4)))));
      pos = (br != std::string::npos && br < b_end + 250) ? br + 4 : (b_end + 4);

      if (hw_name.empty() || desc_part.empty()) continue;
      if (desc_part.find("Download") == std::string::npos && desc_part.find("Manual") == std::string::npos &&
          desc_part.find("Pin Assignments") == std::string::npos) {
        continue;
      }

      std::string full_title = hw_name + " — " + desc_part;
      if (!q_low.empty()) {
        std::string hay = to_lower_ascii(full_title);
        if (hay.find(q_low) == std::string::npos) continue;
      }

      std::string fmt = "Manual / Doc";
      if (desc_part.find("PDF") != std::string::npos) fmt = "PDF Manual";
      else if (desc_part.find("JPG") != std::string::npos || desc_part.find("PNG") != std::string::npos ||
               desc_part.find("GIF") != std::string::npos) fmt = "Scanned Manual";
      else if (desc_part.find("Text") != std::string::npos) fmt = "TXT Manual";
      else if (desc_part.find("HTML") != std::string::npos) fmt = "HTML Manual";

      SearchResult sr;
      sr.title = full_title;
      sr.source = "BBOAH Manuals";
      sr.category = "Hardware Manual";
      sr.size_or_fmt = fmt;
      sr.description = "Big Book of Amiga Hardware Online Manual (" + hw_name + ": " + desc_part + ")";
      sr.download_url = "https://bigbookofamigahardware.com/bboah/categorylist.aspx?se=" + url_encode(hw_name);
      sr.page_url = "https://bigbookofamigahardware.com/forum/yaf_postst23_Manuals-online.aspx";
      sr.suggested_filename = sanitize_filename("BBOAH_" + hw_name + "_Manual.html");
      sr.is_document = true;
      out.push_back(std::move(sr));
    }
  }
  return out;
}

// --- 10. Big Book of Amiga Hardware (https://bigbookofamigahardware.com/Default.aspx) ---
inline std::vector<SearchResult> search_bboah_hardware(const std::string& query) {
  std::vector<SearchResult> out;
  std::string q = trim_ascii(query);
  std::string q_low = to_lower_ascii(q);

  std::vector<std::string> urls;
  if (!q.empty()) {
    urls.push_back("https://bigbookofamigahardware.com/bboah/categorylist.aspx?se=" + url_encode(q));
  } else {
    urls.push_back("https://bigbookofamigahardware.com/bboah/CategoryList.aspx?id=1");
    urls.push_back("https://bigbookofamigahardware.com/bboah/CategoryList.aspx?id=5");
    urls.push_back("https://bigbookofamigahardware.com/bboah/CategoryList.aspx?id=16");
    urls.push_back("https://bigbookofamigahardware.com/bboah/CategoryList.aspx?id=31");
  }

  for (const auto& u : urls) {
    HttpResponse resp = http_get(u, 15000);
    if (resp.status_code != 200 || resp.body.empty()) continue;

    size_t pos = 0;
    while (pos < resp.body.size() && out.size() < 200) {
      size_t tr = resp.body.find("<tr>", pos);
      if (tr == std::string::npos) break;
      size_t tr_end = resp.body.find("</tr>", tr);
      if (tr_end == std::string::npos) break;
      std::string row = resp.body.substr(tr, tr_end - tr);
      pos = tr_end + 5;

      size_t prod_pos = row.find("product.aspx?id=");
      if (prod_pos == std::string::npos) prod_pos = row.find("Product.aspx?id=");
      if (prod_pos == std::string::npos) continue;

      size_t q_end = row.find('"', prod_pos);
      if (q_end == std::string::npos) continue;
      std::string prod_rel = row.substr(prod_pos, q_end - prod_pos);
      size_t gt = row.find('>', q_end);
      size_t a_end = (gt != std::string::npos) ? row.find("</a>", gt) : std::string::npos;
      if (gt == std::string::npos || a_end == std::string::npos) continue;
      std::string prod_name = trim_ascii(strip_html_tags(row.substr(gt + 1, a_end - (gt + 1))));
      if (prod_name.empty()) continue;

      std::string mfg;
      size_t m_pos = row.find("hlManufacturer");
      if (m_pos != std::string::npos) {
        size_t m_gt = row.find('>', m_pos);
        size_t m_end = (m_gt != std::string::npos) ? row.find("</a>", m_gt) : std::string::npos;
        if (m_gt != std::string::npos && m_end != std::string::npos) {
          mfg = trim_ascii(strip_html_tags(row.substr(m_gt + 1, m_end - (m_gt + 1))));
        }
      }
      std::string cat = "Amiga Hardware";
      size_t c_pos = row.find("hlCategory");
      if (c_pos != std::string::npos) {
        size_t c_gt = row.find('>', c_pos);
        size_t c_end = (c_gt != std::string::npos) ? row.find("</a>", c_gt) : std::string::npos;
        if (c_gt != std::string::npos && c_end != std::string::npos) {
          std::string c_txt = trim_ascii(strip_html_tags(row.substr(c_gt + 1, c_end - (c_gt + 1))));
          if (!c_txt.empty()) cat = c_txt;
        }
      }

      std::string full_title = mfg.empty() ? prod_name : (mfg + " " + prod_name);
      if (!q_low.empty()) {
        std::string hay = to_lower_ascii(full_title + " " + cat);
        if (hay.find(q_low) == std::string::npos) continue;
      }

      std::string full_url = "https://bigbookofamigahardware.com/bboah/" + prod_rel;
      SearchResult sr;
      sr.title = full_title;
      sr.source = "BBOAH Hardware";
      sr.category = cat;
      sr.size_or_fmt = "Manual / Spec Sheet";
      sr.description = "Big Book of Amiga Hardware Reference & Manual Downloads — " + full_title + " (" + cat + ")";
      sr.download_url = full_url;
      sr.page_url = full_url;
      sr.suggested_filename = sanitize_filename("BBOAH_" + full_title + ".html");
      sr.is_document = true;
      out.push_back(std::move(sr));
    }
  }
  return out;
}

// Extract .zip archive into dest_dir using Windows built-in tar.exe and return extracted disk images or docs
inline std::vector<std::filesystem::path> extract_zip_to_disks(const std::filesystem::path& zip_path,
                                                               const std::filesystem::path& dest_dir,
                                                               bool include_docs = false) {
  std::vector<std::filesystem::path> extracted_files;
  std::error_code ec;
  std::filesystem::path temp_extract = dest_dir / "_extract_tmp";
  std::filesystem::remove_all(temp_extract, ec);
  std::filesystem::create_directories(temp_extract, ec);

  std::wstring cmd = L"tar.exe -xf \"" + zip_path.wstring() + L"\" -C \"" + temp_extract.wstring() + L"\"";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi{};
  std::vector<wchar_t> cmd_buf(cmd.begin(), cmd.end());
  cmd_buf.push_back(L'\0');
  if (CreateProcessW(nullptr, cmd_buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    WaitForSingleObject(pi.hProcess, 15000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
  }

  if (std::filesystem::exists(temp_extract, ec)) {
    for (const auto& entry : std::filesystem::recursive_directory_iterator(temp_extract, ec)) {
      if (!entry.is_regular_file()) continue;
      std::string ext = to_lower_ascii(entry.path().extension().string());
      bool is_disk = (ext == ".adf" || ext == ".dms" || ext == ".lha" || ext == ".lzh" || ext == ".lhz" ||
                      ext == ".iso" || ext == ".cue" || ext == ".bin" || ext == ".hdf" ||
                      ext == ".hdz");
      bool is_doc = (ext == ".pdf" || ext == ".txt" || ext == ".doc" || ext == ".rtf" || ext == ".html" ||
                     ext == ".htm" || ext == ".guide" || ext == ".md" || ext == ".jpg" || ext == ".jpeg" ||
                     ext == ".png" || ext == ".gif" || ext == ".tiff" || ext == ".pcx");
      if (is_disk || (include_docs && is_doc)) {
        std::filesystem::path target = dest_dir / entry.path().filename();
        std::filesystem::copy_file(entry.path(), target, std::filesystem::copy_options::overwrite_existing, ec);
        if (!ec) {
          if (!include_docs && ext == ".dms") {
            std::filesystem::path dms_adf = dest_dir / (target.stem().wstring() + L"_dms.adf");
            if (a500::convert_dms_to_adf(target.string(), dms_adf.string())) {
              extracted_files.push_back(dms_adf);
            } else {
              extracted_files.push_back(target);
            }
          } else if (!include_docs && (ext == ".lha" || ext == ".lzh" || ext == ".lhz")) {
            std::filesystem::path vdrv = dest_dir / (target.stem().wstring() + L"_lha_drive.adf");
            if (a500::create_adf_from_lha(target.string(), vdrv.string())) {
              extracted_files.push_back(vdrv);
            } else {
              extracted_files.push_back(target);
            }
          } else {
            extracted_files.push_back(target);
          }
        }
      }
    }
    std::filesystem::remove_all(temp_extract, ec);
  }
  std::sort(extracted_files.begin(), extracted_files.end());
  return extracted_files;
}

// Extract documents from an .lha / .lzh archive into docs_dir
inline std::vector<std::filesystem::path> extract_lha_to_docs(const std::filesystem::path& lha_path,
                                                              const std::filesystem::path& docs_dir) {
  std::vector<std::filesystem::path> out;
  std::vector<a500::LhaEntry> entries;
  if (!a500::extract_lha_file(lha_path.string(), entries)) return out;
  for (const auto& e : entries) {
    if (e.is_dir || e.data.empty()) continue;
    std::filesystem::path rel_p(to_wide(e.path));
    std::string fn = sanitize_filename(rel_p.filename().string());
    if (fn.empty()) continue;
    std::filesystem::path dst = docs_dir / to_wide(fn);
    std::ofstream ofs(dst, std::ios::binary);
    ofs.write(reinterpret_cast<const char*>(e.data.data()), static_cast<std::streamsize>(e.data.size()));
    ofs.close();
    out.push_back(dst);
  }
  return out;
}

// Extract readable ASCII text blocks from an Amiga doc disk (.adf / .dms) into a readable .txt file in Docs/
inline std::filesystem::path extract_readable_text_from_disk_to_docs(const std::string& title,
                                                                     const std::filesystem::path& disk_path,
                                                                     const std::filesystem::path& docs_dir) {
  std::ifstream ifs(disk_path, std::ios::binary);
  std::vector<uint8_t> buf((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
  std::string out_txt = "========================================================================\r\n"
                        " AMIGA DOC DISK READER EXPORT: " + title + "\r\n"
                        " Source Disk Image: " + disk_path.filename().string() + "\r\n"
                        "========================================================================\r\n\r\n";
  std::string run;
  size_t extracted_blocks = 0;
  for (uint8_t b : buf) {
    if ((b >= 32 && b <= 126) || b == '\r' || b == '\n' || b == '\t') {
      if (b == '\n' && (run.empty() || run.back() != '\r')) run.push_back('\r');
      run.push_back(static_cast<char>(b));
    } else {
      if (run.size() >= 28) {
        out_txt += run + "\r\n";
        ++extracted_blocks;
        if (out_txt.size() > 512 * 1024) break;
      }
      run.clear();
    }
  }
  if (run.size() >= 28) out_txt += run + "\r\n";
  if (extracted_blocks == 0) {
    out_txt += "(Binary / custom-packed Amiga Doc Disk. Mount this disk in DF0: to run its interactive Amiga viewer!)\r\n";
  }
  std::string safe = sanitize_filename(title);
  if (safe.size() > 4 && (safe.substr(safe.size() - 4) == ".dms" || safe.substr(safe.size() - 4) == ".adf")) {
    safe.resize(safe.size() - 4);
  }
  std::filesystem::path txt_path = docs_dir / to_wide(safe + "_DocDisk_Text.txt");
  std::ofstream ofs(txt_path, std::ios::binary);
  ofs.write(out_txt.data(), static_cast<std::streamsize>(out_txt.size()));
  return txt_path;
}

// Decompress a .gz file (e.g. .adf.gz from AmigaDB) using PowerShell GZipStream
inline bool gunzip_file(const std::filesystem::path& gz_path, const std::filesystem::path& out_path) {
  std::wstring cmd = L"powershell.exe -NoProfile -NonInteractive -Command \""
                     L"$in = [System.IO.File]::OpenRead('" + gz_path.wstring() + L"'); "
                     L"$gz = New-Object System.IO.Compression.GZipStream($in, [System.IO.Compression.CompressionMode]::Decompress); "
                     L"$out = [System.IO.File]::Create('" + out_path.wstring() + L"'); "
                     L"$gz.CopyTo($out); $out.Close(); $gz.Close(); $in.Close()\"";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi{};
  std::vector<wchar_t> cmd_buf(cmd.begin(), cmd.end());
  cmd_buf.push_back(L'\0');
  if (CreateProcessW(nullptr, cmd_buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    WaitForSingleObject(pi.hProcess, 15000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
  }
  std::error_code ec;
  return std::filesystem::exists(out_path, ec) && std::filesystem::file_size(out_path, ec) > 0;
}

// --- Win32 Pop-Out Window State & Controls ---

constexpr int kCtrlSourceCombo = 4001;
constexpr int kCtrlCatCombo = 4002;
constexpr int kCtrlQueryEdit = 4003;
constexpr int kCtrlSearchBtn = 4004;
constexpr int kCtrlListView = 4005;
constexpr int kCtrlDlMountBtn = 4006;       // Mount Disk Only (No Reboot)
constexpr int kCtrlDlOnlyBtn = 4007;        // Download Only
constexpr int kCtrlOpenPageBtn = 4008;
constexpr int kCtrlOpenFolderBtn = 4009;
constexpr int kCtrlProgress = 4010;
constexpr int kCtrlStatusText = 4011;
constexpr int kCtrlMountLhaBtn = 4012;      // Mount .LHA / .LHZ as Folder/Drive on current system
constexpr int kCtrlMountRebootBtn = 4013;   // Mount Disk & Reboot (.ADF / .DMS / .ZIP)
constexpr int kCtrlIndicatorBadge = 4014;   // Activity indicator pill ('READY' / 'SEARCHING' / 'DOWNLOADING' / 'UNZIPPING')
constexpr int kCtrlDlReadDocBtn = 4015;     // Download & Read (Docs/ Folder -> Host Default Viewer)
constexpr int kCtrlOpenDocsFolderBtn = 4016;// Open Docs/ Folder

constexpr UINT WM_SWSEARCH_DONE = WM_APP + 210;
constexpr UINT WM_SWDOWNLOAD_PROGRESS = WM_APP + 211;
constexpr UINT WM_SWDOWNLOAD_DONE = WM_APP + 212;
constexpr UINT WM_SWUNZIPPING = WM_APP + 213;

enum class ActivityState : int {
  Idle = 0,
  Searching = 1,
  Downloading = 2,
  Unzipping = 3,
};

enum class MountAction : int {
  DownloadOnly = 0,
  MountOnly = 1,
  MountAndReboot = 2,
  MountLhaFolder = 3,
  DownloadAndReadDoc = 4,
};

struct DownloadOutcome {
  bool ok = false;
  MountAction action = MountAction::DownloadOnly;
  std::string message;
  std::vector<std::filesystem::path> files;
  std::filesystem::path doc_to_open;
};

struct WindowState {
  HWND hwnd = nullptr;
  HWND src_combo = nullptr;
  HWND cat_combo = nullptr;
  HWND query_edit = nullptr;
  HWND search_btn = nullptr;
  HWND indicator_badge = nullptr;
  HWND list_view = nullptr;
  HWND mount_reboot_btn = nullptr;
  HWND dl_mount_btn = nullptr;
  HWND mount_lha_btn = nullptr;
  HWND dl_read_doc_btn = nullptr;
  HWND dl_only_btn = nullptr;
  HWND open_page_btn = nullptr;
  HWND open_folder_btn = nullptr;
  HWND open_docs_folder_btn = nullptr;
  HWND progress_bar = nullptr;
  HWND status_label = nullptr;
  HFONT ui_font = nullptr;
  HFONT bold_font = nullptr;
  WNDPROC orig_edit_proc = nullptr;

  ActivityState activity = ActivityState::Idle;
  std::wstring activity_detail;

  HostCallbacks host{};
  std::mutex mtx;
  std::vector<SearchResult> results;
  std::vector<SearchResult> pending_results;
  DownloadOutcome pending_dl;
  std::atomic<bool> busy{false};
};

inline WindowState g_sw;

inline void set_activity(ActivityState st, const std::wstring& detail = L"") {
  g_sw.activity = st;
  g_sw.activity_detail = detail;
  if (g_sw.indicator_badge) {
    const wchar_t* label = L"READY";
    if (st == ActivityState::Searching) label = L"SEARCHING...";
    else if (st == ActivityState::Downloading) label = detail.empty() ? L"DOWNLOADING..." : detail.c_str();
    else if (st == ActivityState::Unzipping) label = detail.empty() ? L"UNZIPPING..." : detail.c_str();
    SetWindowTextW(g_sw.indicator_badge, label);
    InvalidateRect(g_sw.indicator_badge, nullptr, TRUE);
    UpdateWindow(g_sw.indicator_badge);
  }
}

inline void set_status(const std::wstring& text) {
  if (g_sw.status_label) {
    SetWindowTextW(g_sw.status_label, text.c_str());
    UpdateWindow(g_sw.status_label);
  }
}

inline int selected_result_index() {
  if (!g_sw.list_view) return -1;
  int sel = ListView_GetNextItem(g_sw.list_view, -1, LVNI_SELECTED);
  if (sel < 0 || sel >= static_cast<int>(g_sw.results.size())) return -1;
  return sel;
}

inline std::string item_ext_lower(const SearchResult& r) {
  std::string fn = !r.suggested_filename.empty() ? r.suggested_filename : r.download_url;
  size_t q = fn.find('?');
  if (q != std::string::npos) fn.resize(q);
  size_t dot = fn.rfind('.');
  if (dot == std::string::npos) return "";
  return to_lower_ascii(fn.substr(dot));
}

inline bool item_is_lha_family(const SearchResult& r) {
  if (r.is_document && !r.has_disk) return false;
  std::string ext = item_ext_lower(r);
  if (ext == ".lha" || ext == ".lzh" || ext == ".lhz") return true;
  std::string fmt = to_lower_ascii(r.size_or_fmt);
  return fmt.find("lha") != std::string::npos || fmt.find("lzh") != std::string::npos ||
         fmt.find("lhz") != std::string::npos;
}

inline bool item_is_document_or_book(const SearchResult& r) {
  if (r.is_document) return true;
  std::string ext = item_ext_lower(r);
  if (ext == ".pdf" || ext == ".txt" || ext == ".doc" || ext == ".rtf" || ext == ".guide" || ext == ".html") return true;
  std::string cat = to_lower_ascii(r.category);
  return cat.find("manual") != std::string::npos || cat.find("book") != std::string::npos ||
         cat.find("doc") != std::string::npos;
}

inline bool item_is_disk_or_zip(const SearchResult& r) {
  if (r.has_disk) return true;
  std::string ext = item_ext_lower(r);
  if (ext == ".adf" || ext == ".dms" || ext == ".zip") return true;
  std::string fmt = to_lower_ascii(r.size_or_fmt);
  return fmt.find("adf") != std::string::npos || fmt.find("dms") != std::string::npos ||
         fmt.find("zip") != std::string::npos;
}

inline void layout_controls(HWND hwnd);

inline void update_action_buttons_for_selection() {
  if (g_sw.busy.load()) return;
  int idx = selected_result_index();
  if (idx < 0) {
    if (g_sw.mount_reboot_btn) SetWindowTextW(g_sw.mount_reboot_btn, L"Mount Disk && Reboot (DF0:)");
    if (g_sw.dl_mount_btn) SetWindowTextW(g_sw.dl_mount_btn, L"Mount Disk Only (No Reboot)");
    if (g_sw.mount_lha_btn) SetWindowTextW(g_sw.mount_lha_btn, L"Mount .LHA/.LHZ as Folder/Drive...");
    if (g_sw.dl_read_doc_btn) SetWindowTextW(g_sw.dl_read_doc_btn, L"Download && Read (Docs/)");
    if (g_sw.mount_reboot_btn) EnableWindow(g_sw.mount_reboot_btn, TRUE);
    if (g_sw.dl_mount_btn) EnableWindow(g_sw.dl_mount_btn, TRUE);
    if (g_sw.mount_lha_btn) EnableWindow(g_sw.mount_lha_btn, TRUE);
    if (g_sw.dl_read_doc_btn) EnableWindow(g_sw.dl_read_doc_btn, TRUE);
    if (g_sw.hwnd) layout_controls(g_sw.hwnd);
    return;
  }
  const auto& item = g_sw.results[idx];
  std::string ext = item_ext_lower(item);
  bool is_lha = item_is_lha_family(item);
  bool is_doc = item_is_document_or_book(item);
  if (g_sw.dl_read_doc_btn) {
    SetWindowTextW(g_sw.dl_read_doc_btn, is_doc ? L"Download && Read (Docs/)" : L"Save to Docs/ && Open");
    EnableWindow(g_sw.dl_read_doc_btn, TRUE);
  }
  if (is_doc && !item.has_disk && ext != ".adf" && ext != ".dms") {
    if (g_sw.mount_reboot_btn) {
      SetWindowTextW(g_sw.mount_reboot_btn, L"Mount Disk && Reboot (DF0:)");
      EnableWindow(g_sw.mount_reboot_btn, FALSE);
    }
    if (g_sw.dl_mount_btn) {
      SetWindowTextW(g_sw.dl_mount_btn, L"Download && Read in Host Viewer");
      EnableWindow(g_sw.dl_mount_btn, TRUE);
    }
    if (g_sw.mount_lha_btn) {
      SetWindowTextW(g_sw.mount_lha_btn, L"Browse Local .LHA/.LHZ Folder...");
      EnableWindow(g_sw.mount_lha_btn, TRUE);
    }
  } else if (is_lha) {
    if (g_sw.mount_reboot_btn) {
      SetWindowTextW(g_sw.mount_reboot_btn, L"Mount Disk && Reboot (.ADF/.DMS)");
      EnableWindow(g_sw.mount_reboot_btn, FALSE);
    }
    if (g_sw.dl_mount_btn) {
      SetWindowTextW(g_sw.dl_mount_btn, L"Mount .LHA/.LHZ as Folder/Drive");
      EnableWindow(g_sw.dl_mount_btn, TRUE);
    }
    if (g_sw.mount_lha_btn) {
      SetWindowTextW(g_sw.mount_lha_btn, L"Mount .LHA/.LHZ on Current System");
      EnableWindow(g_sw.mount_lha_btn, TRUE);
    }
  } else if (ext == ".dms" || item.has_disk) {
    if (g_sw.mount_reboot_btn) {
      SetWindowTextW(g_sw.mount_reboot_btn, L"Mount Doc/Disk && Reboot (DF0:)");
      EnableWindow(g_sw.mount_reboot_btn, TRUE);
    }
    if (g_sw.dl_mount_btn) {
      SetWindowTextW(g_sw.dl_mount_btn, L"Mount Doc/Disk Only (No Reboot)");
      EnableWindow(g_sw.dl_mount_btn, TRUE);
    }
    if (g_sw.mount_lha_btn) {
      SetWindowTextW(g_sw.mount_lha_btn, L"Browse Local .LHA/.LHZ Folder...");
      EnableWindow(g_sw.mount_lha_btn, TRUE);
    }
  } else if (ext == ".zip") {
    if (g_sw.mount_reboot_btn) {
      SetWindowTextW(g_sw.mount_reboot_btn, L"Unzip && Mount (.ADF/.DMS) + Reboot");
      EnableWindow(g_sw.mount_reboot_btn, TRUE);
    }
    if (g_sw.dl_mount_btn) {
      SetWindowTextW(g_sw.dl_mount_btn, L"Unzip && Mount Disk Only (No Reboot)");
      EnableWindow(g_sw.dl_mount_btn, TRUE);
    }
    if (g_sw.mount_lha_btn) {
      SetWindowTextW(g_sw.mount_lha_btn, L"Browse Local .LHA/.LHZ Folder...");
      EnableWindow(g_sw.mount_lha_btn, TRUE);
    }
  } else {
    if (g_sw.mount_reboot_btn) {
      SetWindowTextW(g_sw.mount_reboot_btn, L"Mount .ADF Disk && Reboot (DF0:)");
      EnableWindow(g_sw.mount_reboot_btn, TRUE);
    }
    if (g_sw.dl_mount_btn) {
      SetWindowTextW(g_sw.dl_mount_btn, L"Mount .ADF Disk Only (No Reboot)");
      EnableWindow(g_sw.dl_mount_btn, TRUE);
    }
    if (g_sw.mount_lha_btn) {
      SetWindowTextW(g_sw.mount_lha_btn, L"Browse Local .LHA/.LHZ Folder...");
      EnableWindow(g_sw.mount_lha_btn, TRUE);
    }
  }
  if (g_sw.hwnd) layout_controls(g_sw.hwnd);
}

inline void populate_listview() {
  if (!g_sw.list_view) return;
  SendMessageW(g_sw.list_view, WM_SETREDRAW, FALSE, 0);
  ListView_DeleteAllItems(g_sw.list_view);
  for (size_t i = 0; i < g_sw.results.size(); ++i) {
    const auto& r = g_sw.results[i];
    std::wstring wtitle = to_wide(r.title);
    std::wstring wsrc = to_wide(r.source);
    std::wstring wcat = to_wide(r.category);
    std::wstring wfmt = to_wide(r.size_or_fmt);
    std::wstring wdesc = to_wide(r.description);

    LVITEMW lvi{};
    lvi.mask = LVIF_TEXT | LVIF_PARAM;
    lvi.iItem = static_cast<int>(i);
    lvi.iSubItem = 0;
    lvi.pszText = wtitle.data();
    lvi.lParam = static_cast<LPARAM>(i);
    int idx = ListView_InsertItem(g_sw.list_view, &lvi);
    if (idx >= 0) {
      ListView_SetItemText(g_sw.list_view, idx, 1, wsrc.data());
      ListView_SetItemText(g_sw.list_view, idx, 2, wcat.data());
      ListView_SetItemText(g_sw.list_view, idx, 3, wfmt.data());
      ListView_SetItemText(g_sw.list_view, idx, 4, wdesc.data());
    }
  }
  SendMessageW(g_sw.list_view, WM_SETREDRAW, TRUE, 0);
  InvalidateRect(g_sw.list_view, nullptr, TRUE);
  update_action_buttons_for_selection();
}

inline void start_search() {
  if (g_sw.busy.exchange(true)) return;
  int src_idx = static_cast<int>(SendMessageW(g_sw.src_combo, CB_GETCURSEL, 0, 0));
  if (src_idx < 0 || src_idx >= static_cast<int>(std::size(kSources))) src_idx = 0;
  SourceId sid = kSources[src_idx].id;

  int cat_idx = static_cast<int>(SendMessageW(g_sw.cat_combo, CB_GETCURSEL, 0, 0));
  if (cat_idx < 0) cat_idx = 0;

  wchar_t qbuf[256] = {};
  GetWindowTextW(g_sw.query_edit, qbuf, _countof(qbuf));
  std::string query = to_utf8(qbuf);

  EnableWindow(g_sw.search_btn, FALSE);
  SendMessageW(g_sw.progress_bar, PBM_SETPOS, 25, 0);
  set_activity(ActivityState::Searching, L"SEARCHING...");
  set_status(L"[SEARCHING] Searching Amiga software, book & manual repositories...");

  std::thread([sid, cat_idx, query]() {
    std::vector<SearchResult> combined;
    auto append = [&](std::vector<SearchResult>&& v) {
      for (auto& item : v) combined.push_back(std::move(item));
    };

    const bool docs_only_cat = (cat_idx == 5);  // "Books / Manuals / Docs"

    if (!docs_only_cat) {
      if (sid == SourceId::All || sid == SourceId::TurranFtp) {
        append(search_turran_ftp(query, cat_idx));
      }
      if (sid == SourceId::All || sid == SourceId::Amiga500Archive) {
        append(search_amiga500archive(query, cat_idx));
      }
      if (sid == SourceId::All || sid == SourceId::Aminet) {
        append(search_aminet(query, cat_idx));
      }
      if (sid == SourceId::All || sid == SourceId::ArchiveOrgAppsAdf) {
        if (cat_idx == 0 || cat_idx == 3) {
          append(search_archive_org_apps(query));
        }
      }
      if (sid == SourceId::LemonAmiga) {
        append(search_lemon_amiga(query));
      }
      if (sid == SourceId::AmigaCity) {
        append(search_amigacity(query));
      }
    }

    // Books, Manuals & Docs sources (ClassicAmiga, Commodore.Software, AmigaDB Docs, BBOAH Manuals & Hardware)
    if (docs_only_cat || sid == SourceId::All || sid == SourceId::ClassicAmigaBooks) {
      if (docs_only_cat || sid == SourceId::ClassicAmigaBooks || !query.empty()) {
        append(search_classicamiga_books(query));
      }
    }
    if (docs_only_cat || sid == SourceId::All || sid == SourceId::CommodoreSoftwareManuals) {
      append(search_commodore_software_manuals(query));
    }
    if (docs_only_cat || sid == SourceId::All || sid == SourceId::AmigaDbDocs) {
      append(search_amigadb_docs(query));
    }
    if (docs_only_cat || sid == SourceId::All || sid == SourceId::BboahManualsOnline) {
      if (docs_only_cat || sid == SourceId::BboahManualsOnline || !query.empty()) {
        append(search_bboah_manuals_online(query));
      }
    }
    if (docs_only_cat || sid == SourceId::BigBookOfAmigaHardware) {
      append(search_bboah_hardware(query));
    }

    {
      std::lock_guard<std::mutex> lk(g_sw.mtx);
      g_sw.pending_results = std::move(combined);
    }
    if (g_sw.hwnd) PostMessageW(g_sw.hwnd, WM_SWSEARCH_DONE, 0, 0);
  }).detach();
}

inline void start_download(MountAction action) {
  int idx = selected_result_index();
  if (idx < 0) {
    MessageBoxW(g_sw.hwnd, L"Select a software package, book, or manual from the list first.",
                L"Software, Books & Manuals Search", MB_OK | MB_ICONINFORMATION);
    return;
  }
  const SearchResult item = g_sw.results[idx];
  if (item.browser_only && action != MountAction::DownloadAndReadDoc) {
    ShellExecuteW(g_sw.hwnd, L"open", to_wide(item.page_url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    set_status(L"Opened page in default web browser.");
    return;
  }
  if (g_sw.busy.exchange(true)) return;

  // If the item is a pure document/book (not a disk) and the user clicked a mount button, route to DownloadAndReadDoc
  if (item.is_document && !item.has_disk && action != MountAction::DownloadOnly) {
    action = MountAction::DownloadAndReadDoc;
  } else if (action != MountAction::DownloadOnly && action != MountAction::DownloadAndReadDoc && item_is_lha_family(item)) {
    action = MountAction::MountLhaFolder;
  }

  std::filesystem::path disks_dir = g_sw.host.get_disks_dir ? g_sw.host.get_disks_dir() : std::filesystem::path("disks");
  std::filesystem::path docs_dir = g_sw.host.get_docs_dir ? g_sw.host.get_docs_dir() : std::filesystem::path("Docs");
  std::error_code ec;
  std::filesystem::create_directories(disks_dir, ec);
  std::filesystem::create_directories(docs_dir, ec);

  if (g_sw.mount_reboot_btn) EnableWindow(g_sw.mount_reboot_btn, FALSE);
  if (g_sw.dl_mount_btn) EnableWindow(g_sw.dl_mount_btn, FALSE);
  if (g_sw.mount_lha_btn) EnableWindow(g_sw.mount_lha_btn, FALSE);
  if (g_sw.dl_read_doc_btn) EnableWindow(g_sw.dl_read_doc_btn, FALSE);
  if (g_sw.dl_only_btn) EnableWindow(g_sw.dl_only_btn, FALSE);
  SendMessageW(g_sw.progress_bar, PBM_SETPOS, 5, 0);
  set_activity(ActivityState::Downloading, L"DOWNLOADING...");
  set_status(L"[DOWNLOADING] Downloading " + to_wide(item.title) + L"...");

  std::thread([item, action, disks_dir, docs_dir]() {
    DownloadOutcome out;
    out.action = action;

    auto progress_cb = [](size_t got, size_t total) {
      int pct = (total > 0) ? static_cast<int>((got * 85) / total) : std::min(80, static_cast<int>(got / 8192));
      if (g_sw.hwnd) PostMessageW(g_sw.hwnd, WM_SWDOWNLOAD_PROGRESS, static_cast<WPARAM>(pct), static_cast<LPARAM>(got));
    };

    std::string target_url = item.download_url;
    std::string resolved_bboah_html;

    // Special resolution for AmigaDB demo/doc-disk detail pages (https://amigadb.net/demo/<id>/<slug>)
    if (target_url.find("amigadb.net/demo/") != std::string::npos) {
      HttpResponse dresp = http_get(target_url, 25000);
      if (dresp.status_code == 200 && !dresp.body.empty()) {
        size_t jpos = dresp.body.find("id=\"amigadb-demo-detail-data\">");
        if (jpos != std::string::npos) {
          size_t jend = dresp.body.find("</script>", jpos);
          std::string j = dresp.body.substr(jpos, (jend != std::string::npos ? jend : dresp.body.size()) - jpos);
          // Check for direct Amiga Scene FTP .DMS / .ADF / .LHA link or amigadb /download/demo-disk/ link
          size_t ftp_pos = j.find("http:\\/\\/ftp.amigascne.org\\/");
          size_t dl_pos = j.find("https:\\/\\/amigadb.net\\/download\\/demo-disk\\/");
          if (ftp_pos != std::string::npos) {
            size_t q_end = j.find('"', ftp_pos);
            if (q_end != std::string::npos) {
              target_url = unescape_json_str(j.substr(ftp_pos, q_end - ftp_pos));
            }
          } else if (dl_pos != std::string::npos) {
            size_t q_end = j.find('"', dl_pos);
            if (q_end != std::string::npos) {
              target_url = unescape_json_str(j.substr(dl_pos, q_end - dl_pos));
            }
          }
        }
      }
    }

    // Special resolution for BBOAH search or product pages (bigbookofamigahardware.com/bboah/...)
    if (target_url.find("bigbookofamigahardware.com/bboah/") != std::string::npos) {
      HttpResponse bresp = http_get(target_url, 25000);
      if (bresp.status_code == 200 && !bresp.body.empty()) {
        // If this was a categorylist.aspx?se=... search URL, follow the first product.aspx?id=... link
        if (target_url.find("categorylist.aspx") != std::string::npos ||
            target_url.find("CategoryList.aspx") != std::string::npos) {
          size_t p_pos = bresp.body.find("product.aspx?id=");
          if (p_pos == std::string::npos) p_pos = bresp.body.find("Product.aspx?id=");
          if (p_pos != std::string::npos) {
            size_t q_end = bresp.body.find('"', p_pos);
            if (q_end != std::string::npos) {
              std::string prod_url = "https://bigbookofamigahardware.com/bboah/" + bresp.body.substr(p_pos, q_end - p_pos);
              HttpResponse presp = http_get(prod_url, 25000);
              if (presp.status_code == 200 && !presp.body.empty()) {
                bresp = std::move(presp);
                target_url = prod_url;
              }
            }
          }
        }
        resolved_bboah_html = bresp.body;
        // Look for a direct manual download link on the BBOAH product page (href="media/manuals/...")
        size_t m_pos = bresp.body.find("href=\"media/manuals/");
        if (m_pos != std::string::npos) {
          size_t h_start = m_pos + 6;
          size_t h_end = bresp.body.find('"', h_start);
          if (h_end != std::string::npos) {
            target_url = "https://bigbookofamigahardware.com/bboah/" + bresp.body.substr(h_start, h_end - h_start);
          }
        }
      }
    }

    // Special case for ClassicAmiga Reference Books entry: generate a rich standalone HTML book reference card + full catalog in Docs/
    if (item.source == "ClassicAmiga Books") {
      std::filesystem::path book_html = docs_dir / to_wide(item.suggested_filename.empty()
                                                               ? sanitize_filename(item.title + ".html")
                                                               : item.suggested_filename);
      std::string html_doc =
          "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>" + item.title +
          " — Amiga Reference Book</title>"
          "<style>body{font-family:'Segoe UI',Georgia,serif;background:#1a1612;color:#f5ebd6;margin:32px;line-height:1.6;}"
          ".card{max-width:820px;margin:auto;background:#26201a;border:2px solid #c89b3c;border-radius:10px;padding:28px;box-shadow:0 8px 24px rgba(0,0,0,0.6);}"
          "h1{color:#ffd269;margin-top:0;border-bottom:1px solid #5c4827;padding-bottom:12px;}"
          ".meta{background:#332a20;padding:14px 18px;border-left:4px solid #c89b3c;border-radius:4px;margin:16px 0;}"
          "a{color:#7cc5ff;}</style></head><body><div class=\"card\">"
          "<h1>" + item.title + "</h1>"
          "<div class=\"meta\"><strong>Source:</strong> ClassicAmiga Amiga Reference Book Library Archive (ARBLA)<br>"
          "<strong>Category:</strong> " + item.category + "<br>"
          "<strong>Bibliographic Details:</strong> " + item.description + "</div>"
          "<p>Online Archive Reference: <a href=\"" + item.page_url + "\">" + item.page_url + "</a></p>"
          "<p> Full ClassicAmiga Reference Book Catalog is also available in your local <code>Docs/ClassicAmiga_Amiga_Reference_Books_Catalog.html</code> file.</p>"
          "</div></body></html>";
      std::ofstream ofs(book_html, std::ios::binary);
      ofs.write(html_doc.data(), static_cast<std::streamsize>(html_doc.size()));
      ofs.close();
      out.ok = true;
      out.files.push_back(book_html);
      out.doc_to_open = book_html;
      out.message = "Saved book reference \"" + book_html.filename().string() + "\" to Docs/ and opened in default viewer";
      {
        std::lock_guard<std::mutex> lk(g_sw.mtx);
        g_sw.pending_dl = std::move(out);
      }
      if (g_sw.hwnd) PostMessageW(g_sw.hwnd, WM_SWDOWNLOAD_DONE, 0, 0);
      return;
    }

    HttpResponse resp = http_get(target_url, 60000, progress_cb);

    if (resp.status_code != 200 || resp.body.empty()) {
      out.ok = false;
      out.message = "Download failed (HTTP " + std::to_string(resp.status_code) + ") from " + target_url;
    } else {
      const bool save_to_docs = (action == MountAction::DownloadAndReadDoc || (item.is_document && !item.has_disk));
      std::filesystem::path base_dir = save_to_docs ? docs_dir : disks_dir;

      std::string fname = item.suggested_filename;
      // Check if target_url has a more specific file extension (e.g. .lha, .pdf, .dms, .adf.gz)
      {
        std::string url_path = target_url;
        size_t q = url_path.find('?');
        if (q != std::string::npos) url_path.resize(q);
        size_t sl = url_path.rfind('/');
        std::string url_fn = (sl != std::string::npos) ? url_path.substr(sl + 1) : url_path;
        if (url_fn.find('.') != std::string::npos &&
            url_fn.find(".aspx") == std::string::npos &&
            url_fn.find(".php") == std::string::npos) {
          fname = sanitize_filename(url_decode(url_fn));
        }
      }
      if (!resp.content_disposition.empty()) {
        size_t fn_pos = resp.content_disposition.find("filename=");
        if (fn_pos != std::string::npos) {
          std::string cd_fn = resp.content_disposition.substr(fn_pos + 9);
          if (!cd_fn.empty() && cd_fn.front() == '"') cd_fn.erase(0, 1);
          size_t semi = cd_fn.find_first_of("\";\r\n");
          if (semi != std::string::npos) cd_fn.resize(semi);
          cd_fn = sanitize_filename(cd_fn);
          if (!cd_fn.empty()) fname = cd_fn;
        }
      }
      if (fname.empty()) fname = sanitize_filename(item.title + (save_to_docs ? ".pdf" : ".adf"));

      // If it's a BBOAH HTML product page (no binary manual attached), rewrite relative image/style URLs to absolute so it renders cleanly offline in Docs/
      if (target_url.find("bigbookofamigahardware.com/bboah/product.aspx") != std::string::npos ||
          target_url.find("bigbookofamigahardware.com/bboah/Product.aspx") != std::string::npos) {
        if (fname.find(".html") == std::string::npos) fname = sanitize_filename("BBOAH_" + item.title + ".html");
        std::string body_fixed = "<base href=\"https://bigbookofamigahardware.com/bboah/\">\r\n" + resp.body;
        resp.body = std::move(body_fixed);
      }

      std::filesystem::path saved_path = base_dir / to_wide(fname);
      {
        std::ofstream ofs(saved_path, std::ios::binary);
        ofs.write(resp.body.data(), static_cast<std::streamsize>(resp.body.size()));
      }
      out.ok = true;
      std::string ext = to_lower_ascii(saved_path.extension().string());

      // Handle .adf.gz (e.g. from AmigaDB)
      if (ext == ".gz") {
        std::filesystem::path ungz_path = disks_dir / saved_path.stem();
        if (gunzip_file(saved_path, ungz_path)) {
          saved_path = ungz_path;
          ext = to_lower_ascii(saved_path.extension().string());
        }
      }

      if (ext == ".zip") {
        if (g_sw.hwnd) PostMessageW(g_sw.hwnd, WM_SWUNZIPPING, 0, 0);
        auto extracted = extract_zip_to_disks(saved_path, base_dir, save_to_docs);
        if (!extracted.empty()) {
          out.files = std::move(extracted);
          if (save_to_docs) {
            out.doc_to_open = out.files.front();
            for (const auto& f : out.files) {
              std::string fext = to_lower_ascii(f.extension().string());
              if (fext == ".pdf" || fext == ".html" || fext == ".txt" || fext == ".doc") {
                out.doc_to_open = f;
                break;
              }
            }
          }
          out.message = "Downloaded & unzipped " + out.files.front().filename().string() +
                        (save_to_docs ? " to Docs/" : " to disks/");
        } else {
          out.files.push_back(saved_path);
          if (save_to_docs) out.doc_to_open = saved_path;
          out.message = "Saved " + saved_path.filename().string() + (save_to_docs ? " to Docs/" : " to disks/");
        }
      } else if (ext == ".dms") {
        if (g_sw.hwnd) PostMessageW(g_sw.hwnd, WM_SWUNZIPPING, 1, 0);
        std::filesystem::path dms_adf_path = disks_dir / (saved_path.stem().wstring() + L"_dms.adf");
        if (a500::convert_dms_to_adf(saved_path.string(), dms_adf_path.string())) {
          out.files.push_back(dms_adf_path);
          out.files.push_back(saved_path);
          if (save_to_docs) {
            out.doc_to_open = extract_readable_text_from_disk_to_docs(item.title, dms_adf_path, docs_dir);
            out.message = "Extracted Doc Disk text to Docs/" + out.doc_to_open.filename().string() +
                          " & unpacked " + dms_adf_path.filename().string();
          } else {
            out.message = "Downloaded & unpacked DMS disk " + saved_path.filename().string() +
                          " -> " + dms_adf_path.filename().string();
          }
        } else {
          out.files.push_back(saved_path);
          if (save_to_docs) {
            out.doc_to_open = extract_readable_text_from_disk_to_docs(item.title, saved_path, docs_dir);
          }
          out.message = "Saved " + saved_path.filename().string() + " (" +
                        std::to_string(resp.body.size() / 1024) + " KB)";
        }
      } else if (ext == ".lha" || ext == ".lzh" || ext == ".lhz") {
        if (g_sw.hwnd) PostMessageW(g_sw.hwnd, WM_SWUNZIPPING, 2, 0);
        if (save_to_docs) {
          auto extracted_docs = extract_lha_to_docs(saved_path, docs_dir);
          if (!extracted_docs.empty()) {
            out.files = std::move(extracted_docs);
            out.doc_to_open = out.files.front();
            for (const auto& f : out.files) {
              std::string fext = to_lower_ascii(f.extension().string());
              if (fext == ".pdf" || fext == ".html" || fext == ".txt" || fext == ".guide" || fext == ".jpg" || fext == ".png") {
                out.doc_to_open = f;
                break;
              }
            }
            out.message = "Downloaded & extracted manual " + out.doc_to_open.filename().string() + " to Docs/";
          } else {
            out.files.push_back(saved_path);
            out.doc_to_open = saved_path;
            out.message = "Saved " + saved_path.filename().string() + " to Docs/";
          }
        } else {
          std::filesystem::path vdrv_path =
              disks_dir / (saved_path.stem().wstring() + L"_lha_drive.adf");
          std::string vlabel;
          if (a500::create_adf_from_lha(saved_path.string(), vdrv_path.string(), &vlabel)) {
            out.files.push_back(vdrv_path);
            out.files.push_back(saved_path);
            out.message = "Unpacked " + saved_path.filename().string() +
                          " as Amiga folder/drive " + vdrv_path.filename().string() + " (" + vlabel + ":)";
          } else {
            out.files.push_back(saved_path);
            out.message = "Saved " + saved_path.filename().string() + " (" +
                          std::to_string(resp.body.size() / 1024) + " KB) to disks/";
          }
        }
      } else if (ext == ".adf" && save_to_docs) {
        // Also copy the .adf to disks_dir so it can be mounted, and extract readable doc text to Docs/
        std::filesystem::path disk_copy = disks_dir / saved_path.filename();
        std::error_code cp_ec;
        if (saved_path != disk_copy) {
          std::filesystem::copy_file(saved_path, disk_copy, std::filesystem::copy_options::overwrite_existing, cp_ec);
        }
        out.files.push_back(disk_copy);
        out.doc_to_open = extract_readable_text_from_disk_to_docs(item.title, saved_path, docs_dir);
        out.message = "Extracted Doc Disk text to Docs/" + out.doc_to_open.filename().string();
      } else {
        out.files.push_back(saved_path);
        if (save_to_docs) out.doc_to_open = saved_path;
        out.message = "Saved " + saved_path.filename().string() + " (" +
                      std::to_string(resp.body.size() / 1024) + " KB) to " +
                      (save_to_docs ? "Docs/" : "disks/");
      }
    }

    {
      std::lock_guard<std::mutex> lk(g_sw.mtx);
      g_sw.pending_dl = std::move(out);
    }
    if (g_sw.hwnd) PostMessageW(g_sw.hwnd, WM_SWDOWNLOAD_DONE, 0, 0);
  }).detach();
}

inline LRESULT CALLBACK query_edit_subclass_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_KEYDOWN && wp == VK_RETURN) {
    start_search();
    return 0;
  }
  return CallWindowProcW(g_sw.orig_edit_proc, hwnd, msg, wp, lp);
}

inline void layout_controls(HWND hwnd) {
  RECT rc{};
  GetClientRect(hwnd, &rc);
  int w = std::max(820, static_cast<int>(rc.right));
  int h = std::max(380, static_cast<int>(rc.bottom));

  HDC mdc = CreateCompatibleDC(nullptr);
  auto measure_ctrl_w = [&](HWND ctrl, HFONT fnt, int min_w, int pad = 26) -> int {
    if (!ctrl || !mdc) return min_w;
    wchar_t buf[256] = {};
    int len = GetWindowTextW(ctrl, buf, _countof(buf));
    if (len <= 0) return min_w;
    // Collapse "&&" to "&" for display width measurement
    std::wstring disp;
    disp.reserve(static_cast<size_t>(len));
    for (int i = 0; i < len; ++i) {
      if (buf[i] == L'&' && i + 1 < len && buf[i + 1] == L'&') {
        disp.push_back(L'&');
        ++i;
      } else {
        disp.push_back(buf[i]);
      }
    }
    SelectObject(mdc, fnt ? fnt : GetStockObject(DEFAULT_GUI_FONT));
    SIZE sz{};
    if (GetTextExtentPoint32W(mdc, disp.c_str(), static_cast<int>(disp.size()), &sz)) {
      return std::max(min_w, static_cast<int>(sz.cx) + pad);
    }
    return min_w;
  };

  // Top row (y = 10): Source combo, Category combo, Query edit, Search button, Activity Indicator badge
  int x = 12;
  int y = 10;
  int src_w = 250;
  int cat_w = 155;
  int btn_w = measure_ctrl_w(g_sw.search_btn, g_sw.bold_font, 84);
  int badge_w = 154;
  int edit_w = std::max(110, w - (x + src_w + 6 + cat_w + 6 + btn_w + 6 + badge_w + 6 + 12));

  if (g_sw.src_combo) MoveWindow(g_sw.src_combo, x, y, src_w, 320, TRUE);
  x += src_w + 6;
  if (g_sw.cat_combo) MoveWindow(g_sw.cat_combo, x, y, cat_w, 220, TRUE);
  x += cat_w + 6;
  if (g_sw.query_edit) MoveWindow(g_sw.query_edit, x, y, edit_w, 25, TRUE);
  x += edit_w + 6;
  if (g_sw.search_btn) MoveWindow(g_sw.search_btn, x, y - 1, btn_w, 27, TRUE);
  x += btn_w + 6;
  if (g_sw.indicator_badge) MoveWindow(g_sw.indicator_badge, x, y - 1, badge_w, 27, TRUE);

  // Measure all 8 bottom action buttons so every button label fits completely
  struct BtnSpec {
    HWND hwnd;
    HFONT font;
    int min_w;
    int w;
  };
  BtnSpec btns[8] = {
      {g_sw.dl_read_doc_btn,      g_sw.bold_font, 170, 0},
      {g_sw.mount_reboot_btn,     g_sw.bold_font, 190, 0},
      {g_sw.dl_mount_btn,         g_sw.ui_font,   180, 0},
      {g_sw.mount_lha_btn,        g_sw.ui_font,   195, 0},
      {g_sw.dl_only_btn,          g_sw.ui_font,   110, 0},
      {g_sw.open_page_btn,        g_sw.ui_font,   114, 0},
      {g_sw.open_docs_folder_btn, g_sw.ui_font,   100, 0},
      {g_sw.open_folder_btn,      g_sw.ui_font,   100, 0},
  };
  int total_btn_w = 0;
  for (int i = 0; i < 8; ++i) {
    btns[i].w = measure_ctrl_w(btns[i].hwnd, btns[i].font, btns[i].min_w, 24);
    total_btn_w += btns[i].w + (i > 0 ? 5 : 0);
  }
  if (mdc) DeleteDC(mdc);

  const bool two_rows = (total_btn_w > (w - 24));
  const int lv_top = 46;
  const int bottom_bar_h = two_rows ? 108 : 74;
  const int lv_h = std::max(140, h - lv_top - bottom_bar_h);
  if (g_sw.list_view) MoveWindow(g_sw.list_view, 12, lv_top, w - 24, lv_h, TRUE);

  // Bottom row 1: Progress bar + status text
  int py = lv_top + lv_h + 8;
  if (g_sw.progress_bar) MoveWindow(g_sw.progress_bar, 12, py, 200, 18, TRUE);
  if (g_sw.status_label) MoveWindow(g_sw.status_label, 222, py, std::max(100, w - 234), 20, TRUE);

  // Bottom action buttons (auto-wrapping to 2nd row if needed so no button is ever clipped)
  int by = py + 26;
  int bx = 12;
  const int max_rx = w - 12;
  for (int i = 0; i < 8; ++i) {
    if (!btns[i].hwnd) continue;
    if (bx > 12 && bx + btns[i].w > max_rx) {
      bx = 12;
      by += 34;
    }
    MoveWindow(btns[i].hwnd, bx, by, btns[i].w, 30, TRUE);
    bx += btns[i].w + 5;
  }
}

inline LRESULT CALLBACK sw_search_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  static HBRUSH s_bezel_br = CreateSolidBrush(RGB(198, 191, 175));
  static HBRUSH s_edit_br = CreateSolidBrush(RGB(236, 230, 218));
  switch (msg) {
    case WM_SIZE:
      if (wp != SIZE_MINIMIZED) {
        layout_controls(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return 0;

    case WM_CTLCOLORSTATIC: {
      HDC hdc = reinterpret_cast<HDC>(wp);
      SetTextColor(hdc, RGB(36, 33, 29));
      SetBkColor(hdc, RGB(198, 191, 175));
      return reinterpret_cast<LRESULT>(s_bezel_br);
    }

    case WM_CTLCOLOREDIT: {
      HDC hdc = reinterpret_cast<HDC>(wp);
      SetTextColor(hdc, RGB(32, 29, 25));
      SetBkColor(hdc, RGB(236, 230, 218));
      return reinterpret_cast<LRESULT>(s_edit_br);
    }

    case WM_PAINT: {
      PAINTSTRUCT ps{};
      HDC dc = BeginPaint(hwnd, &ps);
      RECT rc{};
      GetClientRect(hwnd, &rc);
      FillRect(dc, &rc, s_bezel_br);
      // 1084 outer cabinet 3D bevel highlight & shadow
      HPEN hi = CreatePen(PS_SOLID, 2, RGB(225, 220, 208));
      HPEN lo = CreatePen(PS_SOLID, 2, RGB(120, 113, 101));
      HGDIOBJ op = SelectObject(dc, hi);
      MoveToEx(dc, 1, rc.bottom - 2, nullptr);
      LineTo(dc, 1, 1);
      LineTo(dc, rc.right - 2, 1);
      SelectObject(dc, lo);
      MoveToEx(dc, rc.right - 2, 1, nullptr);
      LineTo(dc, rc.right - 2, rc.bottom - 2);
      LineTo(dc, 1, rc.bottom - 2);
      SelectObject(dc, op);
      DeleteObject(hi);
      DeleteObject(lo);
      EndPaint(hwnd, &ps);
      return 0;
    }

    case WM_DRAWITEM: {
      auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
      if (dis && dis->CtlID == kCtrlIndicatorBadge) {
        COLORREF bg = RGB(42, 110, 68);      // Ready: green
        COLORREF border = RGB(24, 72, 42);
        if (g_sw.activity == ActivityState::Searching) {
          bg = RGB(204, 118, 18);            // Searching: amber
          border = RGB(140, 76, 8);
        } else if (g_sw.activity == ActivityState::Downloading) {
          bg = RGB(26, 108, 196);            // Downloading: blue
          border = RGB(14, 68, 132);
        } else if (g_sw.activity == ActivityState::Unzipping) {
          bg = RGB(142, 54, 184);            // Unzipping: purple
          border = RGB(92, 30, 124);
        }
        HBRUSH br = CreateSolidBrush(bg);
        HPEN pen = CreatePen(PS_SOLID, 1, border);
        HGDIOBJ old_br = SelectObject(dis->hDC, br);
        HGDIOBJ old_pen = SelectObject(dis->hDC, pen);
        RoundRect(dis->hDC, dis->rcItem.left, dis->rcItem.top, dis->rcItem.right, dis->rcItem.bottom, 8, 8);
        SelectObject(dis->hDC, old_pen);
        SelectObject(dis->hDC, old_br);
        DeleteObject(pen);
        DeleteObject(br);

        wchar_t text[128] = {};
        GetWindowTextW(dis->hwndItem, text, _countof(text));
        SetBkMode(dis->hDC, TRANSPARENT);
        SetTextColor(dis->hDC, RGB(255, 255, 255));
        HGDIOBJ old_font = SelectObject(dis->hDC, g_sw.bold_font ? g_sw.bold_font : GetStockObject(DEFAULT_GUI_FONT));
        RECT trc = dis->rcItem;
        DrawTextW(dis->hDC, text, -1, &trc, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
        SelectObject(dis->hDC, old_font);
        return TRUE;
      }
      break;
    }

    case WM_COMMAND: {
      int id = LOWORD(wp);
      int code = HIWORD(wp);
      if (id == kCtrlSearchBtn) {
        start_search();
        return 0;
      }
      if ((id == kCtrlSourceCombo || id == kCtrlCatCombo) && code == CBN_SELCHANGE) {
        start_search();
        return 0;
      }
      if (id == kCtrlDlReadDocBtn) {
        start_download(MountAction::DownloadAndReadDoc);
        return 0;
      }
      if (id == kCtrlMountRebootBtn) {
        start_download(MountAction::MountAndReboot);
        return 0;
      }
      if (id == kCtrlDlMountBtn) {
        int idx = selected_result_index();
        if (idx >= 0 && g_sw.results[idx].is_document && !g_sw.results[idx].has_disk) {
          start_download(MountAction::DownloadAndReadDoc);
        } else if (idx >= 0 && item_is_lha_family(g_sw.results[idx])) {
          start_download(MountAction::MountLhaFolder);
        } else {
          start_download(MountAction::MountOnly);
        }
        return 0;
      }
      if (id == kCtrlDlOnlyBtn) {
        start_download(MountAction::DownloadOnly);
        return 0;
      }
      if (id == kCtrlMountLhaBtn) {
        int idx = selected_result_index();
        if (idx >= 0 && item_is_lha_family(g_sw.results[idx])) {
          start_download(MountAction::MountLhaFolder);
        } else if (g_sw.host.browse_mount_lha) {
          g_sw.host.browse_mount_lha(hwnd, 0);
        }
        return 0;
      }
      if (id == kCtrlOpenPageBtn) {
        int idx = selected_result_index();
        if (idx >= 0) {
          ShellExecuteW(hwnd, L"open", to_wide(g_sw.results[idx].page_url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else {
          int src_idx = static_cast<int>(SendMessageW(g_sw.src_combo, CB_GETCURSEL, 0, 0));
          if (src_idx < 0 || src_idx >= static_cast<int>(std::size(kSources))) src_idx = 0;
          ShellExecuteW(hwnd, L"open", kSources[src_idx].home_url, nullptr, nullptr, SW_SHOWNORMAL);
        }
        return 0;
      }
      if (id == kCtrlOpenDocsFolderBtn) {
        std::filesystem::path docs_dir =
            g_sw.host.get_docs_dir ? g_sw.host.get_docs_dir() : std::filesystem::path("Docs");
        std::error_code ec;
        std::filesystem::create_directories(docs_dir, ec);
        ShellExecuteW(hwnd, L"open", docs_dir.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return 0;
      }
      if (id == kCtrlOpenFolderBtn) {
        std::filesystem::path disks_dir =
            g_sw.host.get_disks_dir ? g_sw.host.get_disks_dir() : std::filesystem::path("disks");
        std::error_code ec;
        std::filesystem::create_directories(disks_dir, ec);
        ShellExecuteW(hwnd, L"open", disks_dir.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return 0;
      }
      break;
    }

    case WM_NOTIFY: {
      auto* nm = reinterpret_cast<NMHDR*>(lp);
      if (nm && nm->idFrom == kCtrlListView) {
        if (nm->code == LVN_ITEMCHANGED) {
          auto* nmlv = reinterpret_cast<NMLISTVIEW*>(lp);
          if ((nmlv->uChanged & LVIF_STATE) && (nmlv->uNewState & LVIS_SELECTED)) {
            update_action_buttons_for_selection();
          }
          return 0;
        }
        if (nm->code == NM_DBLCLK) {
          int idx = selected_result_index();
          if (idx >= 0) {
            const auto& item = g_sw.results[idx];
            if (item.is_document && !item.has_disk) {
              // Books, manuals & documentation immediately download to Docs/ and open in host's default viewer
              start_download(MountAction::DownloadAndReadDoc);
              return 0;
            }
            if (item.is_document && item.has_disk) {
              // AmigaDB doc disks support both Download & Read (Docs/) and Mount Disk (DF0:)
              std::wstring prompt = L"Doc Disk / Publication: " + to_wide(item.title) + L" (" + to_wide(item.size_or_fmt) + L")\n\n"
                                    L"Click [Yes] to Download && Read in Host System's Default Viewer (saved to Docs/)\n"
                                    L"Click [No] to Mount Disk in Amiga Floppy Drive DF0:\n"
                                    L"Click [Cancel] to abort";
              int ans = MessageBoxW(hwnd, prompt.c_str(), L"Doc Disk — Download & Read or Mount Disk",
                                    MB_YESNOCANCEL | MB_ICONQUESTION);
              if (ans == IDYES) {
                start_download(MountAction::DownloadAndReadDoc);
              } else if (ans == IDNO) {
                start_download(MountAction::MountOnly);
              }
              return 0;
            }
            if (item.browser_only) {
              start_download(MountAction::DownloadOnly);
              return 0;
            }
            if (item_is_lha_family(item)) {
              start_download(MountAction::MountLhaFolder);
              return 0;
            }
            std::wstring prompt = L"Package: " + to_wide(item.title) + L" (" + to_wide(item.size_or_fmt) + L")\n\n"
                                  L"Click [Yes] to Mount Disk && Reboot Amiga now (DF0:)\n"
                                  L"Click [No] to Mount Disk Only on current system (no reboot)\n"
                                  L"Click [Cancel] to abort";
            int ans = MessageBoxW(hwnd, prompt.c_str(), L"Mount Disk (.ADF / .DMS / .ZIP)",
                                  MB_YESNOCANCEL | MB_ICONQUESTION);
            if (ans == IDYES) {
              start_download(MountAction::MountAndReboot);
            } else if (ans == IDNO) {
              start_download(MountAction::MountOnly);
            }
          }
          return 0;
        }
      }
      break;
    }

    case WM_SWSEARCH_DONE: {
      {
        std::lock_guard<std::mutex> lk(g_sw.mtx);
        g_sw.results = std::move(g_sw.pending_results);
      }
      g_sw.busy = false;
      populate_listview();
      SendMessageW(g_sw.progress_bar, PBM_SETPOS, 100, 0);
      EnableWindow(g_sw.search_btn, TRUE);
      set_activity(ActivityState::Idle, L"READY");
      wchar_t msg_buf[240];
      wsprintfW(msg_buf, L"Found %d item(s). Use 'Download & Read (Docs/)' to open books/manuals in your default viewer, or Mount Disk.",
                static_cast<int>(g_sw.results.size()));
      set_status(msg_buf);
      return 0;
    }

    case WM_SWDOWNLOAD_PROGRESS: {
      int pct = static_cast<int>(wp);
      size_t kb = static_cast<size_t>(lp) / 1024;
      SendMessageW(g_sw.progress_bar, PBM_SETPOS, pct, 0);
      wchar_t badge_buf[64];
      wsprintfW(badge_buf, L"DOWNLOADING %u KB", static_cast<unsigned>(kb));
      set_activity(ActivityState::Downloading, badge_buf);
      wchar_t msg_buf[128];
      wsprintfW(msg_buf, L"[DOWNLOADING] %u KB received...", static_cast<unsigned>(kb));
      set_status(msg_buf);
      return 0;
    }

    case WM_SWUNZIPPING: {
      SendMessageW(g_sw.progress_bar, PBM_SETPOS, 92, 0);
      const wchar_t* kind = (wp == 1) ? L"UNPACKING .DMS..." : (wp == 2 ? L"UNZIPPING .LHA..." : L"UNZIPPING .ZIP...");
      set_activity(ActivityState::Unzipping, kind);
      set_status(std::wstring(L"[UNZIPPING] Extracting & preparing package (") + kind + L")...");
      return 0;
    }

    case WM_SWDOWNLOAD_DONE: {
      DownloadOutcome out;
      {
        std::lock_guard<std::mutex> lk(g_sw.mtx);
        out = std::move(g_sw.pending_dl);
      }
      if (g_sw.dl_only_btn) EnableWindow(g_sw.dl_only_btn, TRUE);
      if (g_sw.dl_read_doc_btn) EnableWindow(g_sw.dl_read_doc_btn, TRUE);
      SendMessageW(g_sw.progress_bar, PBM_SETPOS, out.ok ? 100 : 0, 0);
      g_sw.busy = false;
      set_activity(ActivityState::Idle, L"READY");
      update_action_buttons_for_selection();

      std::wstring status = to_wide(out.message);
      if (out.ok && !out.doc_to_open.empty()) {
        // Open downloaded book / manual / document in the host system's default viewer
        ShellExecuteW(hwnd, L"open", out.doc_to_open.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        status += L"  [Opened in Host Default Viewer]";
        if (g_sw.host.on_doc_downloaded) {
          g_sw.host.on_doc_downloaded();
        }
      } else if (out.ok && out.action != MountAction::DownloadOnly && !out.files.empty()) {
        int adf_unit = 0;
        bool mounted_any = false;
        bool any_lha_vdrv = false;
        for (const auto& f : out.files) {
          std::string ext = to_lower_ascii(f.extension().string());
          if ((ext == ".adf" || ext == ".dms") && adf_unit < 2 && g_sw.host.insert_adf) {
            bool is_lha_vdrv = (f.string().find("_lha_drive.adf") != std::string::npos);
            if (is_lha_vdrv) any_lha_vdrv = true;
            g_sw.host.insert_adf(adf_unit, f.string());
            status += is_lha_vdrv ? L"  [Mounted as Folder/Drive on Current System]"
                                  : ((adf_unit == 0) ? L"  [Mounted DF0:]" : L"  [Mounted DF1:]");
            ++adf_unit;
            mounted_any = true;
          } else if ((ext == ".iso" || ext == ".cue") && !mounted_any && g_sw.host.insert_cdrom) {
            g_sw.host.insert_cdrom(hwnd, f.string());
            status += L"  [Mounted CD-ROM]";
            mounted_any = true;
          }
        }
        if (mounted_any && out.action == MountAction::MountAndReboot && !any_lha_vdrv && g_sw.host.reboot_amiga) {
          g_sw.host.reboot_amiga();
          status += L"  [Rebooted Amiga]";
        }
      }
      set_status(status);
      if (!out.ok) {
        MessageBoxW(hwnd, status.c_str(), L"Download Error", MB_OK | MB_ICONWARNING);
      }
      return 0;
    }

    case WM_CLOSE:
      ShowWindow(hwnd, SW_HIDE);
      return 0;

    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

inline void open_window(HWND owner, const HostCallbacks& callbacks, int initial_source_idx = -1, int initial_cat_idx = -1) {
  g_sw.host = callbacks;
  if (g_sw.hwnd) {
    ShowWindow(g_sw.hwnd, SW_SHOW);
    SetForegroundWindow(g_sw.hwnd);
    bool changed = false;
    if (initial_source_idx >= 0 && initial_source_idx < static_cast<int>(std::size(kSources))) {
      SendMessageW(g_sw.src_combo, CB_SETCURSEL, initial_source_idx, 0);
      changed = true;
    }
    if (initial_cat_idx >= 0) {
      SendMessageW(g_sw.cat_combo, CB_SETCURSEL, initial_cat_idx, 0);
      changed = true;
    }
    if (changed) start_search();
    return;
  }

  INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
  InitCommonControlsEx(&icc);

  static bool registered = false;
  if (!registered) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = sw_search_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"A500SwSearchWnd";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(198, 191, 175));
    RegisterClassW(&wc);
    registered = true;
  }

  RECT wr{0, 0, 1320, 600};
  const DWORD style = WS_OVERLAPPEDWINDOW;
  AdjustWindowRect(&wr, style, FALSE);
  g_sw.hwnd = CreateWindowExW(
      0, L"A500SwSearchWnd",
      L"Amiga Software, Books & Manuals Search (Aminet / Turran / ClassicAmiga / Commodore.Software / AmigaDB Docs / BBOAH)", style,
      CW_USEDEFAULT, CW_USEDEFAULT, wr.right - wr.left, wr.bottom - wr.top, owner, nullptr, GetModuleHandleW(nullptr),
      nullptr);

  g_sw.ui_font = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
  g_sw.bold_font = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

  HINSTANCE inst = GetModuleHandleW(nullptr);
  g_sw.src_combo = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST, 0, 0, 0, 0,
                                 g_sw.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlSourceCombo)), inst, nullptr);
  for (const auto& s : kSources) {
    SendMessageW(g_sw.src_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.name));
  }
  SendMessageW(g_sw.src_combo, CB_SETCURSEL,
               (initial_source_idx >= 0 && initial_source_idx < static_cast<int>(std::size(kSources))) ? initial_source_idx : 0, 0);

  g_sw.cat_combo = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST, 0, 0, 0, 0,
                                 g_sw.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlCatCombo)), inst, nullptr);
  const wchar_t* cats[] = {L"All Categories", L"Games", L"Demos", L"Tools / Apps", L"Originals", L"Books / Manuals / Docs"};
  for (const wchar_t* c : cats) {
    SendMessageW(g_sw.cat_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(c));
  }
  SendMessageW(g_sw.cat_combo, CB_SETCURSEL, (initial_cat_idx >= 0 && initial_cat_idx < 6) ? initial_cat_idx : 0, 0);

  g_sw.query_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                    0, 0, 0, 0, g_sw.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlQueryEdit)),
                                    inst, nullptr);
  SendMessageW(g_sw.query_edit, EM_SETCUEBANNER, TRUE,
               reinterpret_cast<LPARAM>(L"Search software, books, manuals, or doc disks (e.g. a3000, blizzard, amigados, lsd)..."));
  g_sw.orig_edit_proc = reinterpret_cast<WNDPROC>(
      SetWindowLongPtrW(g_sw.query_edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(query_edit_subclass_proc)));

  g_sw.search_btn = CreateWindowW(L"BUTTON", L"Search", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 0, 0, 0,
                                  g_sw.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlSearchBtn)), inst, nullptr);

  g_sw.indicator_badge = CreateWindowW(
      L"BUTTON", L"READY", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 0, 0, g_sw.hwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlIndicatorBadge)), inst, nullptr);

  g_sw.list_view = CreateWindowExW(
      WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, 0, 0, 0, 0, g_sw.hwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlListView)), inst, nullptr);
  ListView_SetExtendedListViewStyle(g_sw.list_view, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
  ListView_SetBkColor(g_sw.list_view, RGB(236, 230, 218));
  ListView_SetTextBkColor(g_sw.list_view, RGB(236, 230, 218));
  ListView_SetTextColor(g_sw.list_view, RGB(32, 29, 25));

  auto add_col = [](int idx, const wchar_t* text, int width) {
    LVCOLUMNW col{};
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    col.cx = width;
    col.pszText = const_cast<wchar_t*>(text);
    col.iSubItem = idx;
    ListView_InsertColumn(g_sw.list_view, idx, &col);
  };
  add_col(0, L"Title / Book / Manual / Package", 310);
  add_col(1, L"Source", 145);
  add_col(2, L"Category", 125);
  add_col(3, L"Format / Size", 120);
  add_col(4, L"Description / Details", 420);

  g_sw.progress_bar = CreateWindowExW(0, PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, g_sw.hwnd,
                                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlProgress)), inst, nullptr);
  SendMessageW(g_sw.progress_bar, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

  g_sw.status_label = CreateWindowW(
      L"STATIC", L"Ready. Select a source or type a query and press Enter / Search.", WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP,
      0, 0, 0, 0, g_sw.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlStatusText)), inst, nullptr);

  g_sw.dl_read_doc_btn = CreateWindowW(
      L"BUTTON", L"Download && Read (Docs/)", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0, g_sw.hwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlDlReadDocBtn)), inst, nullptr);
  g_sw.mount_reboot_btn = CreateWindowW(
      L"BUTTON", L"Mount Disk && Reboot (DF0:)", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0, g_sw.hwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlMountRebootBtn)), inst, nullptr);
  g_sw.dl_mount_btn = CreateWindowW(L"BUTTON", L"Mount Disk Only (No Reboot)", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                    0, 0, 0, 0, g_sw.hwnd,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlDlMountBtn)), inst, nullptr);
  g_sw.mount_lha_btn = CreateWindowW(L"BUTTON", L"Mount .LHA/.LHZ as Folder/Drive...", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                     0, 0, 0, 0, g_sw.hwnd,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlMountLhaBtn)), inst, nullptr);
  g_sw.dl_only_btn = CreateWindowW(L"BUTTON", L"Download Only", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0,
                                   g_sw.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlDlOnlyBtn)), inst, nullptr);
  g_sw.open_page_btn = CreateWindowW(L"BUTTON", L"Open Web Page", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0,
                                     0, g_sw.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlOpenPageBtn)), inst,
                                     nullptr);
  g_sw.open_docs_folder_btn = CreateWindowW(L"BUTTON", L"Docs/ Folder", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0,
                                            g_sw.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlOpenDocsFolderBtn)),
                                            inst, nullptr);
  g_sw.open_folder_btn = CreateWindowW(L"BUTTON", L"disks/ Folder", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0,
                                       g_sw.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCtrlOpenFolderBtn)),
                                       inst, nullptr);

  for (HWND ctrl : {g_sw.src_combo, g_sw.cat_combo, g_sw.query_edit, g_sw.list_view, g_sw.status_label,
                    g_sw.dl_mount_btn, g_sw.mount_lha_btn, g_sw.dl_only_btn, g_sw.open_page_btn,
                    g_sw.open_docs_folder_btn, g_sw.open_folder_btn}) {
    if (ctrl) SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(g_sw.ui_font), TRUE);
  }
  for (HWND ctrl : {g_sw.search_btn, g_sw.dl_read_doc_btn, g_sw.mount_reboot_btn, g_sw.indicator_badge}) {
    if (ctrl) SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(g_sw.bold_font), TRUE);
  }

  layout_controls(g_sw.hwnd);
  ShowWindow(g_sw.hwnd, SW_SHOW);
  SetFocus(g_sw.query_edit);
  start_search();
}

}  // namespace a500::swsearch
