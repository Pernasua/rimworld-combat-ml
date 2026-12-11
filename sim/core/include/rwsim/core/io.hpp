#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace rwsim::io {

// Throws std::runtime_error naming the path when the file cannot be read.
std::string read_file(const std::filesystem::path& path);

// Writes a temporary file beside the target and renames it into place, so a
// reader never sees a half-written file. Creates missing parent directories.
void write_file(const std::filesystem::path& path, std::string_view content);

}  // namespace rwsim::io
