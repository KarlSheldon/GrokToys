#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace a500 {

bool is_gzip(const std::vector<uint8_t>& data);
bool gunzip(const std::vector<uint8_t>& in, std::vector<uint8_t>& out);
std::vector<uint8_t> load_maybe_gzip(const std::string& path);
bool path_is_gzip_image(const std::string& path);

}  // namespace a500
