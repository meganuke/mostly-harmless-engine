#pragma once

#include "MostlyHarmless/Paths.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace mh
{

std::filesystem::path executableDir();
bool readTextFile(const std::filesystem::path& path, std::string& out);
bool readBinaryFile(const std::filesystem::path& path, std::vector<std::uint32_t>& out);

} // namespace mh
