#include "MostlyHarmless/PostProcess.h"

namespace mh
{

void PostProcessStack::add(std::string name)
{
    if (name.empty())
    {
        return;
    }
    PostProcessPass pass;
    pass.name = std::move(name);
    m_passes.push_back(std::move(pass));
}

bool PostProcessStack::isPassEnabled(const std::string& name) const
{
    if (!m_enabled)
    {
        return false;
    }
    for (const auto& pass : m_passes)
    {
        if (pass.name == name)
        {
            return pass.enabled;
        }
    }
    return false;
}

void PostProcessStack::setPassEnabled(const std::string& name, bool enabled)
{
    for (auto& pass : m_passes)
    {
        if (pass.name == name)
        {
            pass.enabled = enabled;
            return;
        }
    }
}

} // namespace mh
