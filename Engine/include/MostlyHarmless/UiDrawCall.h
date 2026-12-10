#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/RenderSystem.h"

#include <memory>

namespace mh
{
class Texture;
}

namespace mh::ui
{

struct MH_API DrawCall
{
    Texture* texture = nullptr;
    std::unique_ptr<Mesh> mesh = std::make_unique<Mesh>();
    // color.a is the live op count. Zero keeps this draw on the plain ui shader path.
    SpriteFxBlock fx{};
};

} // namespace mh::ui
