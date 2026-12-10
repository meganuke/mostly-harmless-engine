#pragma once

#include <Jolt/Jolt.h>

#include <Jolt/Renderer/DebugRendererSimple.h>

#include "MostlyHarmless/PhysicsWorld.h"

#include <vector>

namespace mh::physics
{

class JoltDebugRenderer final : public JPH::DebugRendererSimple
{
public:
    void setLines(std::vector<DebugLine>* lines) { m_lines = lines; }
    void setHighlight(bool highlight) { m_highlight = highlight; }

    void DrawLine(JPH::RVec3Arg inFrom, JPH::RVec3Arg inTo, JPH::ColorArg inColor) override;
    void DrawText3D(JPH::RVec3Arg inPosition, const JPH::string_view& inString, JPH::ColorArg inColor, float inHeight) override;

private:
    std::vector<DebugLine>* m_lines = nullptr;
    bool m_highlight = false;
};

} // namespace mh::physics
