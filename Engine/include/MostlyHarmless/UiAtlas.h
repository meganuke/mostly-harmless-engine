#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/Texture.h"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace mh
{
class RenderSystem;
}

namespace mh::ui
{

struct MH_API SpriteData
{
    std::string name;
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    int borderL = 0;
    int borderR = 0;
    int borderT = 0;
    int borderB = 0;
};

inline void spriteUv(const SpriteData& spr, int texW, int texH, float& u0, float& v0, float& u1, float& v1)
{
    const float tw = static_cast<float>(std::max(1, texW));
    const float th = static_cast<float>(std::max(1, texH));
    // Atlas xywh is image top-left pixels. MH stb->GPU upload is unflipped (v=0 = buffer row 0 = PNG top).
    // Canvas Y-up still maps widget-top to image-top via v1=y/th, v0=(y+h)/th. No vertical UV invert.
    u0 = static_cast<float>(spr.x) / tw;
    u1 = static_cast<float>(spr.x + spr.w) / tw;
    v1 = static_cast<float>(spr.y) / th;
    v0 = static_cast<float>(spr.y + spr.h) / th;
}

class MH_API Atlas
{
public:
    bool load(RenderSystem& renderSystem, Image image, std::vector<SpriteData> sprites);
    bool load(
        RenderSystem& renderSystem,
        const std::filesystem::path& imagePath,
        const std::vector<SpriteData>& sprites);
    bool load(
        RenderSystem& renderSystem,
        const std::string& imagePath,
        const std::vector<SpriteData>& sprites);

    const SpriteData* get(const std::string& name) const;
    Texture* texture() const { return m_texture.get(); }
    void reset();
    // The size the sprites are measured in: the image's, in pixels. A compressed copy of the
    // sheet may be smaller than that, and the texture with it.
    int textureWidth() const { return m_texture ? m_width : 0; }
    int textureHeight() const { return m_texture ? m_height : 0; }

private:
    void nameSprites(std::vector<SpriteData> sprites);

    std::unique_ptr<Texture> m_texture;
    int m_width = 0;
    int m_height = 0;
    std::vector<SpriteData> m_sprites;
    std::unordered_map<std::string, std::size_t> m_byName;
};

} // namespace mh::ui
