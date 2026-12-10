#pragma once

#include "MostlyHarmless/Api.h"

#include <vector>

namespace mh
{

enum class FramePassId
{
    Geometry,
    Shadows,
    Lighting,
    Transparent,
    Bloom,
    Tonemap,
    DebugGBuffer,
    DebugOverdraw
};

class MH_API FramePassList
{
public:
    FramePassList();

    void rebuild(bool debugGBuffer, bool bloomEnabled = false, bool debugOverdraw = false);
    const std::vector<FramePassId>& passes() const { return m_passes; }

private:
    std::vector<FramePassId> m_passes;
};

} // namespace mh
