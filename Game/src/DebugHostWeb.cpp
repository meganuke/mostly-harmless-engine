#include "DebugHost.h"

DebugHost::~DebugHost() = default;

bool DebugHost::start(unsigned short, std::string& error)
{
    error = "The web player has no debug port";
    return false;
}

void DebugHost::stop() {}

void DebugHost::flush(const Handler&) {}

bool DebugHost::hasDeferred()
{
    return false;
}

void DebugHost::completeDeferred(nlohmann::json) {}
