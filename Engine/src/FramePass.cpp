#include "MostlyHarmless/FramePass.h"

namespace mh
{

FramePassList::FramePassList()
{
    rebuild(false, false);
}

void FramePassList::rebuild(bool debugGBuffer, bool bloomEnabled, bool debugOverdraw)
{
    m_passes.clear();
    m_passes.push_back(FramePassId::Geometry);
    if (debugGBuffer)
    {
        m_passes.push_back(FramePassId::DebugGBuffer);
    }
    else if (debugOverdraw)
    {
        m_passes.push_back(FramePassId::DebugOverdraw);
    }
    else
    {
        m_passes.push_back(FramePassId::Shadows);
        m_passes.push_back(FramePassId::Lighting);
        m_passes.push_back(FramePassId::Transparent);
        if (bloomEnabled)
        {
            m_passes.push_back(FramePassId::Bloom);
        }
        m_passes.push_back(FramePassId::Tonemap);
    }
}

} // namespace mh
