#include "MostlyHarmless/UiGeometry.h"

namespace mh::ui
{
namespace
{

vector3 transformPoint(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

} // namespace

void Geometry::clear()
{
    verts.clear();
    uvs.clear();
    cols.clear();
    alphas.clear();
    rtp.clear();
}

void Geometry::applyTransform(const Matrix4& widgetToCanvas)
{
    rtp.resize(verts.size());
    for (std::size_t i = 0; i < verts.size(); ++i)
    {
        rtp[i] = transformPoint(widgetToCanvas, verts[i]);
    }
}

} // namespace mh::ui
