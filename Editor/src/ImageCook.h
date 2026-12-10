#pragma once

#include "MostlyHarmless/Image.h"

#include <filesystem>
#include <string>

// Forward-slash UTF-8. Does not throw when a path is outside the ANSI code page.
std::string genericUtf8Path(const std::filesystem::path& path);

// Project-relative forward-slash UTF-8, or empty if the file is not inside the project.
std::string projectRelativeUtf8(const std::filesystem::path& projectDir, const std::filesystem::path& file);

// Copies original into <project>/Source/<relativeUnderSource>. An existing identical file is kept.
// relativeOut is Source/... with forward slashes.
// createdNew is set only after a copy; an identical file already in Source leaves it false.
bool archiveProjectSource(
    const std::filesystem::path& projectDir,
    const std::filesystem::path& original,
    const std::filesystem::path& relativeUnderSource,
    std::string& relativeOut,
    std::string& error,
    bool* createdNew = nullptr);

// Decodes source and writes a PNG. TIFF is decoded here; the runtime only sees the PNG.
// directXNormal flips the green channel after decode (tangent-space DirectX to OpenGL).
bool cookImageFile(
    const std::filesystem::path& source,
    const std::filesystem::path& destPng,
    mh::ColorSpace colorSpace,
    bool directXNormal,
    std::string& error);

const char* colorSpaceJsonId(mh::ColorSpace colorSpace);
mh::ColorSpace colorSpaceFromJsonId(const std::string& id);
