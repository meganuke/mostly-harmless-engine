#include <Jolt/Jolt.h>

#include "Physics/JoltDebugRenderer.h"

#include "Physics/JoltMath.h"

namespace mh::physics
{

void JoltDebugRenderer::DrawLine(JPH::RVec3Arg inFrom, JPH::RVec3Arg inTo, JPH::ColorArg inColor)
{
    if (!m_lines)
    {
        return;
    }
    DebugLine line;
    line.a = fromJolt(inFrom);
    line.b = fromJolt(inTo);
    line.color = {
        static_cast<float>(inColor.r) / 255.f,
        static_cast<float>(inColor.g) / 255.f,
        static_cast<float>(inColor.b) / 255.f};
    line.highlight = m_highlight;
    m_lines->push_back(line);
}

void JoltDebugRenderer::DrawText3D(
    JPH::RVec3Arg,
    const JPH::string_view&,
    JPH::ColorArg,
    float)
{
}

} // namespace mh::physics
