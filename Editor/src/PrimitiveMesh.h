#pragma once

#include <filesystem>
#include <string>

enum class PrimitiveKind
{
    Cube,
    Pyramid,
    Sphere,
    Cone
};

const char* primitiveId(PrimitiveKind kind);
const char* primitiveFileName(PrimitiveKind kind);
bool writePrimitiveMesh(const std::filesystem::path& path, PrimitiveKind kind);
