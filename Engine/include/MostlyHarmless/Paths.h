#pragma once

#include "MostlyHarmless/Api.h"

#include <filesystem>

namespace mh
{

MH_API std::filesystem::path contentDir();
// Narrow conversions that do not throw when a path is outside the ANSI code page.
MH_API std::string pathToUtf8(const std::filesystem::path& path);
MH_API std::filesystem::path pathFromUtf8(const std::string& text);
// Points later loads at a project folder (the directory that contains project.json).
MH_API void setContentDir(const std::filesystem::path& path);
MH_API bool contentDirOverridden();
MH_API void clearContentDirOverride();
// True when path is a directory that contains project.json.
MH_API bool isProjectDirectory(const std::filesystem::path& path);
// Uses path, or path/Content, when that folder has project.json and scene.json.
MH_API bool tryUseProjectDirectory(const std::filesystem::path& path);
MH_API std::filesystem::path resolveResourcePath(const std::filesystem::path& path);
// ui/pause.json from the active content folder, beside the executable, or engine Content/.
MH_API std::filesystem::path builtinPauseDocument();

} // namespace mh
