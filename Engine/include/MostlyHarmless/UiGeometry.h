#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Vector2.h"
#include "MostlyHarmless/Vector3.h"

#include <vector>

namespace mh::ui
{

struct MH_API Geometry
{
    std::vector<vector3> verts;
    std::vector<vector2> uvs;
    std::vector<vector3> cols;
    std::vector<float> alphas;
    std::vector<vector3> rtp; // widget verts transformed into canvas space

    void clear();
    void applyTransform(const Matrix4& widgetToCanvas);
};

} // namespace mh::ui
