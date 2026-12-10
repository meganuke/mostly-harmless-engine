#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace bench
{

struct Check
{
    std::string name;
    bool pass = false;
    std::string detail;
};

struct CaseResult
{
    std::string id;
    bool pass = true;
    std::string renderer;
    float medianWallMs = -1.f;
    nlohmann::json extra = nlohmann::json::object();
    std::vector<Check> checks;

    void check(bool ok, std::string name, std::string detail);
};

void printResult(const CaseResult& result);
void writeResult(const CaseResult& result, const std::filesystem::path& directory);

// Looks for the other backend's JSON. A missing file is not a failure.
// A median gap above 15 percent fails the check.
void noteBackendGap(
    CaseResult& result,
    const std::filesystem::path& directory,
    const std::string& id,
    const std::string& renderer,
    float medianWallMs);

} // namespace bench
