#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace a500 {

bool is_gzip(const std::vector<uint8_t>& data);
bool gunzip(const std::vector<uint8_t>& in, std::vector<uint8_t>& out);
std::vector<uint8_t> load_maybe_gzip(const std::string& path);
bool path_is_gzip_image(const std::string& path);

// Unpacks gzip data of any size in a small, fixed amount of memory. `read` returns how many
// bytes it delivered, 0 at the end; `write` returns false to stop. The result is empty when
// everything was unpacked and the checksum and length are right, or else says what is wrong.
std::string gunzip_stream(const std::function<size_t(uint8_t*, size_t)>& read,
                          const std::function<bool(const uint8_t*, size_t)>& write);

}  // namespace a500
