#include "Report.h"

#include <cmath>
#include <fstream>
#include <iostream>

namespace bench
{

void CaseResult::check(bool ok, std::string name, std::string detail)
{
    checks.push_back(Check{std::move(name), ok, std::move(detail)});
    if (!ok)
    {
        pass = false;
    }
}

void printResult(const CaseResult& result)
{
    std::cout << (result.pass ? "pass  " : "fail  ") << result.id;
    if (!result.renderer.empty())
    {
        std::cout << "  " << result.renderer;
    }
    std::cout << "\n";
    for (const Check& item : result.checks)
    {
        std::cout << "  " << (item.pass ? "ok   " : "no   ") << item.name;
        if (!item.detail.empty())
        {
            std::cout << "  " << item.detail;
        }
        std::cout << "\n";
    }
}

void writeResult(const CaseResult& result, const std::filesystem::path& directory)
{
    if (directory.empty() || result.id.empty())
    {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    const std::string backend = result.renderer.empty() ? "cpu" : result.renderer;
    const std::filesystem::path path = directory / ("bench-" + backend + "-" + result.id + ".json");

    nlohmann::json json = result.extra;
    json["id"] = result.id;
    json["pass"] = result.pass;
    json["renderer"] = result.renderer;
    if (result.medianWallMs >= 0.f)
    {
        json["medianWallMs"] = result.medianWallMs;
    }
    nlohmann::json checks = nlohmann::json::array();
    for (const Check& item : result.checks)
    {
        checks.push_back({
            {"name", item.name},
            {"pass", item.pass},
            {"detail", item.detail},
        });
    }
    json["checks"] = std::move(checks);

    std::ofstream out(path, std::ios::trunc);
    if (out)
    {
        out << json.dump(2) << "\n";
    }
}

void noteBackendGap(
    CaseResult& result,
    const std::filesystem::path& directory,
    const std::string& id,
    const std::string& renderer,
    float medianWallMs)
{
    if (directory.empty() || !(medianWallMs > 0.f))
    {
        return;
    }
    const char* other = (renderer == "vulkan") ? "opengl" : "vulkan";
    const std::filesystem::path path = directory / ("bench-" + std::string(other) + "-" + id + ".json");
    std::ifstream in(path);
    if (!in)
    {
        result.check(true, "backends", std::string("missing bench-") + other + "-" + id + ".json");
        return;
    }
    nlohmann::json json;
    try
    {
        in >> json;
    }
    catch (const std::exception&)
    {
        result.check(true, "backends", "the JSON of the other backend could not be read");
        return;
    }
    const float otherMedian = json.value("medianWallMs", 0.f);
    if (!(otherMedian > 0.f))
    {
        result.check(true, "backends", "the other backend saved no median");
        return;
    }
    const float span = std::fabs(medianWallMs - otherMedian);
    const float base = medianWallMs > otherMedian ? medianWallMs : otherMedian;
    const float ratio = span / base;
    const bool ok = ratio <= 0.15f;
    result.check(
        ok,
        "backends",
        "median " + std::to_string(medianWallMs) + " ms against " + other + " " +
            std::to_string(otherMedian) + " ms (" + std::to_string(ratio * 100.f) + " %)");
}

} // namespace bench
