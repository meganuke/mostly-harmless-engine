#pragma once

#include "MostlyHarmless/Files.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace mh
{

// A JSON document comes as text (the project as the editor writes it) or as MessagePack (what
// a built game's pack carries). Every reader goes through here, so either is read.

enum class JsonRead
{
    Ok,
    // Neither on disk nor in a mounted pack.
    Missing,
    // There, and not a document. `error` says why.
    Invalid
};

bool looksLikeBinaryJson(const std::vector<std::uint8_t>& bytes);
bool parseJsonBytes(const std::vector<std::uint8_t>& bytes, nlohmann::json& out, std::string* error = nullptr);
// Through mh::files: a loose file or a pack entry.
JsonRead readJsonFile(const std::filesystem::path& path, nlohmann::json& out, std::string* error = nullptr);

// Used as a std::ifstream on a JSON file is: tested the same way, and `file >> json` throws
// what a stream does when the document is not valid.
class JsonFile
{
public:
    explicit JsonFile(const std::filesystem::path& path) { m_ok = files::read(path, m_bytes); }

    explicit operator bool() const { return m_ok; }
    bool operator!() const { return !m_ok; }

    JsonFile& operator>>(nlohmann::json& out)
    {
        out = parse();
        return *this;
    }
    // Throws nlohmann's exceptions.
    nlohmann::json parse() const;
    // The document as text: as it is when it is text, written out again when it is binary.
    std::string text() const;

private:
    std::vector<std::uint8_t> m_bytes;
    bool m_ok = false;
};

} // namespace mh
