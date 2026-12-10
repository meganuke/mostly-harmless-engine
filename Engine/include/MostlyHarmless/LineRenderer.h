#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector3.h"

#include <vector>

namespace mh
{

class RenderSystem;
class Texture;

// Camera-facing ribbon through a list of points. Width and color blend from
// the first point to the last. Positions are local unless useWorldSpace is set.
class MH_API LineRenderer : public NodeObject
{
public:
    LineRenderer();

    void setPositionCount(int count);
    int positionCount() const { return static_cast<int>(m_positions.size()); }
    void setPosition(int index, const vector3& position);
    vector3 position(int index) const;
    void setPositions(std::vector<vector3> positions);
    const std::vector<vector3>& positions() const { return m_positions; }

    void setStartWidth(float width);
    void setEndWidth(float width);
    float startWidth() const { return m_startWidth; }
    float endWidth() const { return m_endWidth; }

    void setStartColor(const vector3& rgb, float alpha);
    void setEndColor(const vector3& rgb, float alpha);
    const vector3& startColor() const { return m_startColor; }
    const vector3& endColor() const { return m_endColor; }
    float startAlpha() const { return m_startAlpha; }
    float endAlpha() const { return m_endAlpha; }

    void setLoop(bool loop) { m_loop = loop; }
    bool loop() const { return m_loop; }

    void setUseWorldSpace(bool useWorldSpace) { m_useWorldSpace = useWorldSpace; }
    bool useWorldSpace() const { return m_useWorldSpace; }

    void submit(
        RenderSystem& renderSystem,
        Texture* texture,
        const Matrix4& view,
        const vector3& cameraPosition,
        const Matrix4& nodeWorld);

private:
    std::vector<vector3> m_positions;
    float m_startWidth = 0.1f;
    float m_endWidth = 0.1f;
    vector3 m_startColor{1.f, 1.f, 1.f};
    vector3 m_endColor{1.f, 1.f, 1.f};
    float m_startAlpha = 1.f;
    float m_endAlpha = 1.f;
    bool m_loop = false;
    bool m_useWorldSpace = false;
    Mesh m_mesh;
};

} // namespace mh
