#include "Cases.h"
#include "Report.h"
#include "Session.h"

#undef main

#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace
{

void printUsage()
{
    std::cout
        << "Bench is the benchmark of Mostly Harmless. Each test is launched on its own.\n"
        << "It is not part of ctest. Times are valid in Release, at 1920x1080, with vsync off.\n"
        << "\n"
        << "  Bench list\n"
        << "  Bench T0\n"
        << "  Bench vulkan T0 T1\n"
        << "  Bench gl T1\n"
        << "  Bench shown T12\n"
        << "  Bench all\n"
        << "\n"
        << "vulkan is the default backend, because GPU times are real there.\n"
        << "gl leaves gpu*Ms at 0. shown opens the window. all skips C1 and T10.\n"
        << "C1 is still pending. T10 is report only and takes long.\n"
        << "The JSON is left next to the executable: bench-<backend>-<id>.json\n\n";
    int count = 0;
    const bench::CaseDesc* list = bench::caseList(count);
    for (int i = 0; i < count; ++i)
    {
        std::cout << "  " << list[i].id << "  " << list[i].blurb << "\n";
    }
}

std::filesystem::path executableDirectory()
{
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length > 0 && length < buffer.size())
    {
        buffer.resize(length);
        return std::filesystem::path(buffer).parent_path();
    }
#endif
#if defined(__APPLE__)
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string text(size + 1u, '\0');
    std::error_code ec;
    if (_NSGetExecutablePath(text.data(), &size) == 0)
    {
        const std::filesystem::path self = std::filesystem::canonical(text.c_str(), ec);
        if (!ec && !self.empty())
        {
            return self.parent_path();
        }
    }
#endif
    return std::filesystem::current_path();
}

} // namespace

int main(int argc, char** argv)
{
    bool shown = false;
    mh::RendererType renderer = mh::RendererType::Vulkan;
    bool all = false;
    std::vector<const bench::CaseDesc*> selected;
    bool sawCase = false;

    for (int i = 1; i < argc; ++i)
    {
        const std::string arg = argv[i];
        if (arg == "list" || arg == "help" || arg == "-h" || arg == "--help")
        {
            printUsage();
            return 0;
        }
        if (arg == "shown")
        {
            shown = true;
            continue;
        }
        if (arg == "gl" || arg == "opengl")
        {
            renderer = mh::RendererType::OpenGL;
            continue;
        }
        if (arg == "vulkan")
        {
            renderer = mh::RendererType::Vulkan;
            continue;
        }
        if (arg == "webgpu")
        {
            renderer = mh::RendererType::WebGPU;
            continue;
        }
        if (arg == "all")
        {
            all = true;
            sawCase = true;
            continue;
        }
        const bench::CaseDesc* found = bench::findCase(arg.c_str());
        if (!found)
        {
            std::cout << "Unknown test " << arg << ".\n";
            printUsage();
            return 2;
        }
        selected.push_back(found);
        sawCase = true;
    }

    if (!sawCase)
    {
        printUsage();
        return 0;
    }

    if (all)
    {
        int count = 0;
        const bench::CaseDesc* list = bench::caseList(count);
        for (int i = 0; i < count; ++i)
        {
            if (list[i].inAll)
            {
                selected.push_back(&list[i]);
            }
        }
    }

    bool needsGpu = false;
    for (const bench::CaseDesc* item : selected)
    {
        needsGpu = needsGpu || item->gpu;
    }

    bench::Session session;
    if (needsGpu && !session.open(renderer, shown))
    {
        std::cout << "Could not open the renderer.\n";
        return 1;
    }

    int failed = 0;
    for (const bench::CaseDesc* item : selected)
    {
        bench::CaseResult result = item->run(item->gpu ? &session : nullptr);
        if (result.renderer.empty() && session.ready())
        {
            result.renderer = session.rendererName();
        }
        bench::printResult(result);
        const std::filesystem::path reportDir =
            session.ready() ? session.executableDir() : executableDirectory();
        bench::writeResult(result, reportDir);
        if (!result.pass)
        {
            ++failed;
        }
    }

    std::cout << (failed == 0 ? "All requested tests passed.\n" : "Failed: " + std::to_string(failed) + ".\n");
    return failed == 0 ? 0 : 1;
}
