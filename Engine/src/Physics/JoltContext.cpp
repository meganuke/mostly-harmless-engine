#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/IssueReporting.h>
#include <Jolt/Core/Memory.h>
#include <Jolt/RegisterTypes.h>

#include "Physics/JoltContext.h"

#include "Physics/JoltDebugRenderer.h"

#include "MostlyHarmless/Log.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <memory>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace mh::physics
{
namespace
{

std::atomic<int> g_refs{0};
std::unique_ptr<JoltDebugRenderer> g_debugRenderer;

void traceImpl(const char* fmt, ...)
{
    char buffer[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof(buffer), fmt ? fmt : "", args);
    va_end(args);
    logInfo("[jolt] %s", buffer);
}

#ifdef JPH_ENABLE_ASSERTS
bool assertFailedImpl(const char* expression, const char* message, const char* file, JPH::uint line)
{
    logError("[jolt assert] %s:%u: %s (%s)",
        file ? file : "",
        static_cast<unsigned>(line),
        expression ? expression : "",
        message ? message : "");
#if defined(_WIN32)
    if (IsDebuggerPresent())
    {
        return true;
    }
#endif
    return false;
}
#endif

} // namespace

void JoltContext::acquire()
{
    if (g_refs.fetch_add(1, std::memory_order_acq_rel) != 0)
    {
        return;
    }

    JPH::RegisterDefaultAllocator();
    JPH::Trace = traceImpl;
    JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = assertFailedImpl;)
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
    g_debugRenderer = std::make_unique<JoltDebugRenderer>();
}

void JoltContext::release()
{
    const int previous = g_refs.fetch_sub(1, std::memory_order_acq_rel);
    if (previous <= 0)
    {
        g_refs.store(0, std::memory_order_release);
        logError("JoltContext::release called with no live worlds");
        return;
    }
    if (previous != 1)
    {
        return;
    }

    g_debugRenderer.reset();
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
}

JoltDebugRenderer& JoltContext::debugRenderer()
{
    return *g_debugRenderer;
}

} // namespace mh::physics
