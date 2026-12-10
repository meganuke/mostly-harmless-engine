#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/Texture.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct FT_LibraryRec_;
struct FT_FaceRec_;
typedef struct FT_LibraryRec_* FT_Library;
typedef struct FT_FaceRec_* FT_Face;

extern "C"
{
struct hb_font_t;
}

namespace mh
{
class RenderSystem;
}

namespace mh::ui
{

struct MH_API Glyph
{
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    int offsetX = 0;
    int offsetY = 0;
    int advance = 0;
};

// One positioned glyph from Font::shape. Offsets and xAdvance are in face pixels.
// cluster is a UTF-8 byte index into the string that was shaped.
struct MH_API ShapedGlyph
{
    int glyphId = 0;
    int cluster = 0;
    int codepoint = 0;
    float xOffset = 0.f;
    float yOffset = 0.f;
    float xAdvance = 0.f;
};

// AngelCode BMFont (text .fnt) or FreeType face -> dynamic glyph atlas.
// Multi-page / packed-channel BMFonts fail to load.
// FreeType faces are shaped with HarfBuzz. BMFont stays one record per codepoint.
class MH_API Font
{
public:
    Font() = default;
    ~Font();

    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;

    bool load(RenderSystem& renderSystem, const std::string& fntPath);
    // TTF/OTF: rasterize glyphs on demand into a growing atlas page.
    bool loadFace(RenderSystem& renderSystem, const std::string& facePath, int pixelSize);
    // Same face init as loadFace, without an atlas. Tests shape through this.
    bool openFace(const std::string& facePath, int pixelSize);
    // pixelSize above is the canvas font size. This rasterizes that face at
    // round(pixelSize * scale). Canvas::setScreen passes screen height / reference height.
    // The same scale again keeps the atlas. A BMFont ignores it.
    void applyScreenScale(float scale);
    void reset();

    // BMFont: table lookup. FreeType: rasterize+pack missing codepoints (mutable cache).
    const Glyph* get(int codepoint) const;
    // Dynamic faces cache by glyph id. Those ids collide with Unicode codepoints, so this
    // map is separate from get(). BMFont treats the id as a codepoint.
    const Glyph* getGlyph(int glyphId) const;
    // Newlines and CR are unshaped breaks. A FreeType face uses HarfBuzz; anything else
    // emits one record per codepoint. A missing BMFont glyph advances half an em.
    void shape(const std::string& utf8, std::vector<ShapedGlyph>& out) const;
    Texture* texture() const { return m_texture.get(); }
    int pageWidth() const { return m_pageW; }
    int pageHeight() const { return m_pageH; }
    int charSize() const { return m_charSize; }
    int lineHeight() const { return m_lineHeight; }
    int base() const { return m_base; }
    const std::string& sourcePath() const { return m_sourcePath; }
    bool isDynamic() const { return m_dynamic; }
    // Bumps when dynamic atlas pixel size grows; Labels remap UVs when this changes.
    std::uint32_t atlasSerial() const { return m_atlasSerial; }

private:
    bool initFace(const std::string& facePath);
    bool ensureAtlasTexture() const;
    bool growAtlas(int minW, int minH) const;
    bool packGlyph(int gw, int gh, int& outX, int& outY) const;
    const Glyph* cacheLoadedSlot(
        int key,
        std::unordered_map<int, Glyph>& dest,
        std::unordered_set<int>& failed,
        bool unicodeLabel) const;
    const Glyph* rasterize(int codepoint) const;
    const Glyph* rasterizeGlyph(int glyphId) const;
    void shapeRange(const char* utf8, int length, int clusterBase, std::vector<ShapedGlyph>& out) const;

    mutable std::unique_ptr<Texture> m_texture;
    mutable std::unordered_map<int, Glyph> m_glyphs;
    mutable std::unordered_map<int, Glyph> m_glyphIds;
    mutable Image m_atlasImage;
    mutable int m_packX = 1;
    mutable int m_packY = 1;
    mutable int m_packRowH = 0;

    mutable int m_pageW = 0;
    mutable int m_pageH = 0;
    mutable std::uint32_t m_atlasSerial = 0;
    mutable std::unordered_set<int> m_failedGlyphs;
    mutable std::unordered_set<int> m_failedGlyphIds;
    int m_authoredPx = 0;
    int m_charSize = 16;
    int m_lineHeight = 16;
    int m_base = 12;
    std::string m_sourcePath;
    mutable bool m_warnedMissingGlyph = false;

    bool m_dynamic = false;
    RenderSystem* m_rs = nullptr;
    std::vector<std::uint8_t> m_faceBytes;
    FT_Library m_ft = nullptr;
    FT_Face m_face = nullptr;
    // Destroyed before m_face. Null destroy func: HarfBuzz must not FT_Done_Face.
    hb_font_t* m_hbFont = nullptr;
};

} // namespace mh::ui
