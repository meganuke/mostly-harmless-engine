#include "MostlyHarmless/UiFont.h"
#include "MostlyHarmless/Files.h"

#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/RenderSystem.h"

#include <ft2build.h>
#include FT_FREETYPE_H

#include <hb.h>
#include <hb-ft.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace mh::ui
{
namespace
{

std::string trimCopy(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
    {
        s.erase(s.begin());
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
    {
        s.pop_back();
    }
    return s;
}

bool parseKv(const std::string& token, std::string& key, std::string& value)
{
    const auto eq = token.find('=');
    if (eq == std::string::npos || eq == 0)
    {
        return false;
    }
    key = token.substr(0, eq);
    value = token.substr(eq + 1);
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
    {
        value = value.substr(1, value.size() - 2);
    }
    return true;
}

int parseInt(const std::string& s, int fallback = 0)
{
    try
    {
        return std::stoi(s);
    }
    catch (...)
    {
        return fallback;
    }
}

constexpr int kAtlasPad = 1;
constexpr int kAtlasStart = 512;
constexpr int kAtlasMax = 4096;

// Local UTF-8 decode so this file does not include UiLabel.h (that header includes UiFont.h).
int utf8At(const char* text, int length, int offset, int& codepoint)
{
    if (!text || offset < 0 || offset >= length)
    {
        codepoint = 0;
        return 0;
    }
    const auto at = [&](int i) -> unsigned char {
        return static_cast<unsigned char>(text[i]);
    };
    const unsigned char c0 = at(offset);
    if (c0 < 0x80)
    {
        codepoint = c0;
        return 1;
    }
    if ((c0 & 0xE0) == 0xC0 && offset + 1 < length)
    {
        const unsigned char c1 = at(offset + 1);
        if ((c1 & 0xC0) == 0x80)
        {
            codepoint = ((c0 & 0x1F) << 6) | (c1 & 0x3F);
            return 2;
        }
    }
    if ((c0 & 0xF0) == 0xE0 && offset + 2 < length)
    {
        const unsigned char c1 = at(offset + 1);
        const unsigned char c2 = at(offset + 2);
        if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80)
        {
            codepoint = ((c0 & 0x0F) << 12) | ((c1 & 0x3F) << 6) | (c2 & 0x3F);
            return 3;
        }
    }
    if ((c0 & 0xF8) == 0xF0 && offset + 3 < length)
    {
        const unsigned char c1 = at(offset + 1);
        const unsigned char c2 = at(offset + 2);
        const unsigned char c3 = at(offset + 3);
        if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80 && (c3 & 0xC0) == 0x80)
        {
            codepoint = ((c0 & 0x07) << 18) | ((c1 & 0x3F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F);
            return 4;
        }
    }
    codepoint = static_cast<int>(c0);
    return 1;
}

int nextAtlasDim(int current, int minNeeded)
{
    int n = std::max(current, 1);
    while (n < minNeeded)
    {
        if (n >= kAtlasMax)
        {
            return kAtlasMax;
        }
        const int doubled = n * 2;
        n = doubled > kAtlasMax ? kAtlasMax : doubled;
    }
    return n;
}

} // namespace

Font::~Font()
{
    reset();
}

bool Font::load(RenderSystem& renderSystem, const std::string& fntPath)
{
    reset();
    m_sourcePath = fntPath;
    m_rs = &renderSystem;
    m_dynamic = false;

    mh::files::Stream in(fntPath);
    if (!in)
    {
        logError("Ui Font: could not open '%s'", fntPath.c_str());
        return false;
    }

    std::string pageFile;
    int pages = -1;
    int packed = 0;
    bool sawCommon = false;

    std::string line;
    while (std::getline(in, line))
    {
        line = trimCopy(line);
        if (line.empty())
        {
            continue;
        }

        std::istringstream iss(line);
        std::string tag;
        iss >> tag;

        if (tag == "info")
        {
            std::string token;
            while (iss >> token)
            {
                std::string key;
                std::string value;
                if (!parseKv(token, key, value))
                {
                    continue;
                }
                if (key == "size")
                {
                    m_charSize = std::max(1, parseInt(value, m_charSize));
                }
            }
        }
        else if (tag == "common")
        {
            sawCommon = true;
            std::string token;
            while (iss >> token)
            {
                std::string key;
                std::string value;
                if (!parseKv(token, key, value))
                {
                    continue;
                }
                if (key == "lineHeight")
                {
                    m_lineHeight = std::max(1, parseInt(value, m_lineHeight));
                }
                else if (key == "base")
                {
                    m_base = std::max(1, parseInt(value, m_base));
                }
                else if (key == "scaleW")
                {
                    m_pageW = parseInt(value, 0);
                }
                else if (key == "scaleH")
                {
                    m_pageH = parseInt(value, 0);
                }
                else if (key == "pages")
                {
                    pages = parseInt(value, -1);
                }
                else if (key == "packed")
                {
                    packed = parseInt(value, 0);
                }
            }
        }
        else if (tag == "page")
        {
            std::string token;
            int pageId = 0;
            std::string file;
            while (iss >> token)
            {
                std::string key;
                std::string value;
                if (token.find('=') == std::string::npos)
                {
                    continue;
                }
                if (!parseKv(token, key, value))
                {
                    continue;
                }
                if (key == "id")
                {
                    pageId = parseInt(value, 0);
                }
                else if (key == "file")
                {
                    file = value;
                    if (!file.empty() && file.front() == '"' && (file.size() < 2 || file.back() != '"'))
                    {
                        std::string rest;
                        while (iss >> rest)
                        {
                            file += ' ';
                            file += rest;
                            if (!rest.empty() && rest.back() == '"')
                            {
                                break;
                            }
                        }
                        if (file.size() >= 2 && file.front() == '"' && file.back() == '"')
                        {
                            file = file.substr(1, file.size() - 2);
                        }
                    }
                }
            }
            if (pageId == 0 && !file.empty())
            {
                pageFile = file;
            }
            else if (pageId != 0)
            {
                logError("Ui Font: multi-page font not supported ('%s' page id %d)", fntPath.c_str(), pageId);
                reset();
                return false;
            }
        }
        else if (tag == "char")
        {
            Glyph g;
            int id = -1;
            int page = 0;
            int chnl = 15;
            std::string token;
            while (iss >> token)
            {
                std::string key;
                std::string value;
                if (!parseKv(token, key, value))
                {
                    continue;
                }
                if (key == "id")
                {
                    id = parseInt(value, -1);
                }
                else if (key == "x")
                {
                    g.x = parseInt(value);
                }
                else if (key == "y")
                {
                    g.y = parseInt(value);
                }
                else if (key == "width")
                {
                    g.w = parseInt(value);
                }
                else if (key == "height")
                {
                    g.h = parseInt(value);
                }
                else if (key == "xoffset")
                {
                    g.offsetX = parseInt(value);
                }
                else if (key == "yoffset")
                {
                    g.offsetY = parseInt(value);
                }
                else if (key == "xadvance")
                {
                    g.advance = parseInt(value);
                }
                else if (key == "page")
                {
                    page = parseInt(value);
                }
                else if (key == "chnl")
                {
                    chnl = parseInt(value, 15);
                }
            }
            if (id < 0)
            {
                continue;
            }
            if (page != 0)
            {
                logError("Ui Font: glyph id %d references page %d (only page 0 supported)", id, page);
                reset();
                return false;
            }
            (void)chnl;
            m_glyphs[id] = g;
        }
    }

    if (!sawCommon)
    {
        logError("Ui Font: missing common block in '%s'", fntPath.c_str());
        reset();
        return false;
    }
    if (pages > 1)
    {
        logError("Ui Font: multi-page fonts not supported (pages=%d) in '%s'", pages, fntPath.c_str());
        reset();
        return false;
    }
    if (packed != 0)
    {
        logError("Ui Font: packed-channel fonts not supported in '%s'", fntPath.c_str());
        reset();
        return false;
    }
    if (pageFile.empty())
    {
        logError("Ui Font: no page file in '%s'", fntPath.c_str());
        reset();
        return false;
    }

    const std::filesystem::path fntFs(fntPath);
    const std::filesystem::path pagePath = fntFs.parent_path() / pageFile;
    Image image;
    if (!loadImage(pagePath, image, ColorSpace::sRGB))
    {
        logError(
            "Ui Font: failed to load page '%s' for '%s'",
            pagePath.string().c_str(),
            fntPath.c_str());
        reset();
        return false;
    }
    if (m_pageW <= 0)
    {
        m_pageW = image.width;
    }
    if (m_pageH <= 0)
    {
        m_pageH = image.height;
    }

    m_texture = renderSystem.createTexture(image, GpuSamplerMode::ClampLinear);
    if (!m_texture)
    {
        logError("Ui Font: createTexture failed for '%s'", pagePath.string().c_str());
        reset();
        return false;
    }
    return true;
}

bool Font::initFace(const std::string& facePath)
{
    mh::files::Stream in(facePath);
    if (!in)
    {
        logError("Ui Font: could not open face '%s'", facePath.c_str());
        return false;
    }
    in.seekg(0, std::ios::end);
    const auto sz = in.tellg();
    if (sz <= 0)
    {
        logError("Ui Font: empty face '%s'", facePath.c_str());
        return false;
    }
    in.seekg(0, std::ios::beg);
    m_faceBytes.resize(static_cast<std::size_t>(sz));
    if (!in.read(reinterpret_cast<char*>(m_faceBytes.data()), sz))
    {
        logError("Ui Font: failed reading face '%s'", facePath.c_str());
        return false;
    }

    if (FT_Init_FreeType(&m_ft) != 0)
    {
        logError("Ui Font: FT_Init_FreeType failed");
        return false;
    }
    if (FT_New_Memory_Face(
            m_ft,
            m_faceBytes.data(),
            static_cast<FT_Long>(m_faceBytes.size()),
            0,
            &m_face) != 0)
    {
        logError("Ui Font: FT_New_Memory_Face failed for '%s'", facePath.c_str());
        return false;
    }
    if (FT_Set_Pixel_Sizes(m_face, 0, static_cast<FT_UInt>(m_charSize)) != 0)
    {
        logError("Ui Font: FT_Set_Pixel_Sizes(%d) failed for '%s'", m_charSize, facePath.c_str());
        return false;
    }

    const FT_Size_Metrics& metrics = m_face->size->metrics;
    m_lineHeight = std::max(1, static_cast<int>((metrics.height + 63) >> 6));
    m_base = std::max(1, static_cast<int>((metrics.ascender + 63) >> 6));

    // Captures the current pixel size. applyScreenScale changes it and calls
    // hb_ft_font_changed. Null destroy: HarfBuzz must not FT_Done_Face.
    // reset() destroys this first.
    m_hbFont = hb_ft_font_create(m_face, nullptr);
    if (!m_hbFont)
    {
        logError("Ui Font: hb_ft_font_create failed for '%s'", facePath.c_str());
        return false;
    }
    return true;
}

bool Font::openFace(const std::string& facePath, int pixelSize)
{
    reset();
    m_sourcePath = facePath;
    m_dynamic = true;
    m_authoredPx = std::max(1, pixelSize);
    m_charSize = m_authoredPx;
    if (!initFace(facePath))
    {
        reset();
        return false;
    }
    return true;
}

bool Font::loadFace(RenderSystem& renderSystem, const std::string& facePath, int pixelSize)
{
    reset();
    m_sourcePath = facePath;
    m_rs = &renderSystem;
    m_dynamic = true;
    m_authoredPx = std::max(1, pixelSize);
    m_charSize = m_authoredPx;
    if (!initFace(facePath))
    {
        reset();
        return false;
    }

    m_atlasImage.width = kAtlasStart;
    m_atlasImage.height = kAtlasStart;
    m_atlasImage.format = PixelFormat::RGBA8Srgb;
    m_atlasImage.pixels.assign(
        static_cast<std::size_t>(kAtlasStart * kAtlasStart * Image::bytesPerPixel()), 0);
    m_pageW = kAtlasStart;
    m_pageH = kAtlasStart;
    m_packX = kAtlasPad;
    m_packY = kAtlasPad;
    m_packRowH = 0;

    if (!ensureAtlasTexture())
    {
        logError("Ui Font: createTexture failed for face atlas '%s'", facePath.c_str());
        reset();
        return false;
    }
    return true;
}

void Font::applyScreenScale(float scale)
{
    if (!m_dynamic || !m_face || m_authoredPx < 1)
    {
        return;
    }
    if (!(scale > 0.f))
    {
        scale = 1.f;
    }
    const int raster = std::max(
        1, static_cast<int>(std::lround(static_cast<float>(m_authoredPx) * scale)));
    if (raster == m_charSize)
    {
        return;
    }
    if (FT_Set_Pixel_Sizes(m_face, 0, static_cast<FT_UInt>(raster)) != 0)
    {
        logError("Ui Font: FT_Set_Pixel_Sizes(%d) failed for '%s'", raster, m_sourcePath.c_str());
        return;
    }
    m_charSize = raster;
    const FT_Size_Metrics& metrics = m_face->size->metrics;
    m_lineHeight = std::max(1, static_cast<int>((metrics.height + 63) >> 6));
    m_base = std::max(1, static_cast<int>((metrics.ascender + 63) >> 6));
    if (m_hbFont)
    {
        hb_ft_font_changed(m_hbFont);
    }

    m_glyphs.clear();
    m_glyphIds.clear();
    m_failedGlyphs.clear();
    m_failedGlyphIds.clear();
    m_packX = kAtlasPad;
    m_packY = kAtlasPad;
    m_packRowH = 0;
    if (!m_atlasImage.empty())
    {
        m_atlasImage.width = kAtlasStart;
        m_atlasImage.height = kAtlasStart;
        m_atlasImage.pixels.assign(
            static_cast<std::size_t>(kAtlasStart * kAtlasStart * Image::bytesPerPixel()), 0);
        m_pageW = kAtlasStart;
        m_pageH = kAtlasStart;
        ensureAtlasTexture();
    }
    ++m_atlasSerial;
}

void Font::reset()
{
    if (m_hbFont)
    {
        hb_font_destroy(m_hbFont);
        m_hbFont = nullptr;
    }
    if (m_face)
    {
        FT_Done_Face(m_face);
        m_face = nullptr;
    }
    if (m_ft)
    {
        FT_Done_FreeType(m_ft);
        m_ft = nullptr;
    }
    m_faceBytes.clear();
    m_texture.reset();
    m_glyphs.clear();
    m_glyphIds.clear();
    m_failedGlyphs.clear();
    m_failedGlyphIds.clear();
    m_atlasImage = Image{};
    m_packX = kAtlasPad;
    m_packY = kAtlasPad;
    m_packRowH = 0;
    m_pageW = 0;
    m_pageH = 0;
    m_atlasSerial = 0;
    m_authoredPx = 0;
    m_charSize = 16;
    m_lineHeight = 16;
    m_base = 12;
    m_sourcePath.clear();
    m_dynamic = false;
    m_rs = nullptr;
}

bool Font::ensureAtlasTexture() const
{
    if (!m_rs || m_atlasImage.empty())
    {
        return false;
    }
    if (!m_texture)
    {
        m_texture = m_rs->createTexture(m_atlasImage, GpuSamplerMode::ClampLinear);
        return m_texture != nullptr;
    }
    GpuTexture* gpu = m_texture->gpu();
    if (!gpu)
    {
        return false;
    }
    // The Texture* stays so Label batchTexture remains valid. Same page size keeps the
    // GPU image. A larger page replaces it, and Vulkan rewrites the descriptor to the new view.
    return gpu->allocate(
        m_atlasImage.width,
        m_atlasImage.height,
        gpuTextureFormatFromPixel(m_atlasImage.format),
        m_atlasImage.pixels.data(),
        GpuSamplerMode::ClampLinear);
}

bool Font::growAtlas(int minW, int minH) const
{
    const int nw = nextAtlasDim(m_pageW, minW);
    const int nh = nextAtlasDim(m_pageH, minH);
    // Size unchanged: do not recreate GPU texture / CPU canvas.
    if (nw == m_pageW && nh == m_pageH)
    {
        // Still too small after cap — caller must fail pack.
        return minW <= m_pageW && minH <= m_pageH;
    }
    if (nw < minW || nh < minH)
    {
        logError(
            "Ui Font: atlas grow capped at %dx%d (need %dx%d)",
            kAtlasMax,
            kAtlasMax,
            minW,
            minH);
        return false;
    }
    // Grow without repacking: blit old pixels to top-left of larger canvas.
    Image bigger;
    bigger.width = nw;
    bigger.height = nh;
    bigger.format = m_atlasImage.format;
    bigger.pixels.assign(static_cast<std::size_t>(nw * nh * Image::bytesPerPixel()), 0);
    for (int y = 0; y < m_pageH; ++y)
    {
        const std::uint8_t* src =
            m_atlasImage.pixels.data() + static_cast<std::size_t>(y * m_pageW * 4);
        std::uint8_t* dst = bigger.pixels.data() + static_cast<std::size_t>(y * nw * 4);
        std::memcpy(dst, src, static_cast<std::size_t>(m_pageW * 4));
    }
    m_atlasImage = std::move(bigger);
    m_pageW = nw;
    m_pageH = nh;
    ++m_atlasSerial;
    return ensureAtlasTexture();
}

bool Font::packGlyph(int gw, int gh, int& outX, int& outY) const
{
    const int needW = gw + kAtlasPad;
    const int needH = gh + kAtlasPad;
    if (gw <= 0 || gh <= 0)
    {
        outX = 0;
        outY = 0;
        return true;
    }

    auto tryPlace = [&]() -> bool {
        if (m_packX + needW > m_pageW)
        {
            m_packX = kAtlasPad;
            m_packY += m_packRowH + kAtlasPad;
            m_packRowH = 0;
        }
        if (m_packY + needH > m_pageH)
        {
            return false;
        }
        outX = m_packX;
        outY = m_packY;
        m_packX += needW;
        m_packRowH = std::max(m_packRowH, needH);
        return true;
    };

    if (tryPlace())
    {
        return true;
    }
    // Need growth: place after expanding so the glyph fits in a fresh row or page.
    const int wantW = std::max(m_pageW * 2, m_packX + needW + kAtlasPad);
    const int wantH = std::max(m_pageH * 2, m_packY + m_packRowH + needH + kAtlasPad * 2);
    if (!growAtlas(wantW, wantH))
    {
        return false;
    }
    // Atlas serial bumped on size grow; Labels remap UVs. Continue packing below prior rows.
    if (m_packX + needW > m_pageW)
    {
        m_packX = kAtlasPad;
        m_packY += m_packRowH + kAtlasPad;
        m_packRowH = 0;
    }
    if (m_packY + needH > m_pageH)
    {
        // Still too tall vertically — expand height again.
        if (!growAtlas(m_pageW, m_packY + needH + kAtlasPad))
        {
            return false;
        }
    }
    return tryPlace();
}

const Glyph* Font::cacheLoadedSlot(
    int key,
    std::unordered_map<int, Glyph>& dest,
    std::unordered_set<int>& failed,
    bool unicodeLabel) const
{
    if (!m_face || !m_rs)
    {
        return nullptr;
    }

    const FT_GlyphSlot slot = m_face->glyph;
    const FT_Bitmap& bmp = slot->bitmap;
    const int gw = static_cast<int>(bmp.width);
    const int gh = static_cast<int>(bmp.rows);

    Glyph g;
    g.w = gw;
    g.h = gh;
    g.offsetX = slot->bitmap_left;
    // AngelCode yoffset: distance from top of line to top of glyph.
    g.offsetY = m_base - slot->bitmap_top;
    g.advance = static_cast<int>((slot->advance.x + 32) >> 6);
    if (g.advance <= 0 && gw > 0)
    {
        g.advance = gw + 1;
    }

    int x = 0;
    int y = 0;
    if (!packGlyph(gw, gh, x, y))
    {
        if (unicodeLabel)
        {
            logError("Ui Font: atlas pack failed for U+%04X", key);
        }
        else
        {
            logError("Ui Font: atlas pack failed for glyph %d", key);
        }
        failed.insert(key);
        return nullptr;
    }
    g.x = x;
    g.y = y;

    if (gw > 0 && gh > 0 && bmp.buffer)
    {
        const int pitch = bmp.pitch;
        for (int row = 0; row < gh; ++row)
        {
            const std::uint8_t* src = bmp.buffer + static_cast<std::ptrdiff_t>(row) * pitch;
            std::uint8_t* dst =
                m_atlasImage.pixels.data() +
                static_cast<std::size_t>(((y + row) * m_pageW + x) * 4);
            for (int col = 0; col < gw; ++col)
            {
                const std::uint8_t a = src[col];
                dst[col * 4 + 0] = 255;
                dst[col * 4 + 1] = 255;
                dst[col * 4 + 2] = 255;
                dst[col * 4 + 3] = a;
            }
        }
        if (!ensureAtlasTexture())
        {
            if (unicodeLabel)
            {
                logError("Ui Font: atlas upload failed for U+%04X", key);
            }
            else
            {
                logError("Ui Font: atlas upload failed for glyph %d", key);
            }
            failed.insert(key);
            return nullptr;
        }
    }

    const auto [it, ok] = dest.emplace(key, g);
    (void)ok;
    return &it->second;
}

const Glyph* Font::rasterize(int codepoint) const
{
    if (!m_face || !m_rs)
    {
        return nullptr;
    }
    if (FT_Load_Char(m_face, static_cast<FT_ULong>(codepoint), FT_LOAD_RENDER) != 0)
    {
        m_failedGlyphs.insert(codepoint);
        return nullptr;
    }
    return cacheLoadedSlot(codepoint, m_glyphs, m_failedGlyphs, true);
}

const Glyph* Font::rasterizeGlyph(int glyphId) const
{
    if (!m_face || !m_rs || glyphId < 0)
    {
        return nullptr;
    }
    if (FT_Load_Glyph(m_face, static_cast<FT_UInt>(glyphId), FT_LOAD_RENDER) != 0)
    {
        m_failedGlyphIds.insert(glyphId);
        return nullptr;
    }
    return cacheLoadedSlot(glyphId, m_glyphIds, m_failedGlyphIds, false);
}

const Glyph* Font::get(int codepoint) const
{
    const auto it = m_glyphs.find(codepoint);
    if (it != m_glyphs.end())
    {
        return &it->second;
    }
    if (m_dynamic)
    {
        if (m_failedGlyphs.count(codepoint) != 0)
        {
            return nullptr;
        }
        return rasterize(codepoint);
    }
    return nullptr;
}

const Glyph* Font::getGlyph(int glyphId) const
{
    if (!m_dynamic || !m_face)
    {
        return get(glyphId);
    }
    const auto it = m_glyphIds.find(glyphId);
    if (it != m_glyphIds.end())
    {
        return &it->second;
    }
    if (m_failedGlyphIds.count(glyphId) != 0)
    {
        return nullptr;
    }
    return rasterizeGlyph(glyphId);
}

void Font::shapeRange(const char* utf8, int length, int clusterBase, std::vector<ShapedGlyph>& out) const
{
    if (!utf8 || length <= 0)
    {
        return;
    }

    if (m_dynamic && m_hbFont && m_face)
    {
        hb_buffer_t* buf = hb_buffer_create();
        hb_buffer_add_utf8(buf, utf8, length, 0, length);
        hb_buffer_guess_segment_properties(buf);
        hb_shape(m_hbFont, buf, nullptr, 0);
        unsigned int count = 0;
        hb_glyph_info_t* infos = hb_buffer_get_glyph_infos(buf, &count);
        hb_glyph_position_t* positions = hb_buffer_get_glyph_positions(buf, &count);
        if (infos && positions)
        {
            for (unsigned int i = 0; i < count; ++i)
            {
                ShapedGlyph g;
                g.glyphId = static_cast<int>(infos[i].codepoint);
                g.cluster = clusterBase + static_cast<int>(infos[i].cluster);
                int cp = 0;
                utf8At(utf8, length, static_cast<int>(infos[i].cluster), cp);
                g.codepoint = cp;
                // HarfBuzz positions are 26.6. y_offset positive is up, matching canvas Y.
                g.xOffset = static_cast<float>(positions[i].x_offset) / 64.f;
                g.yOffset = static_cast<float>(positions[i].y_offset) / 64.f;
                g.xAdvance = static_cast<float>(positions[i].x_advance) / 64.f;
                out.push_back(g);
            }
        }
        hb_buffer_destroy(buf);
        return;
    }

    int offset = 0;
    while (offset < length)
    {
        int cp = 0;
        const int n = std::max(1, utf8At(utf8, length, offset, cp));
        ShapedGlyph g;
        g.glyphId = cp;
        g.cluster = clusterBase + offset;
        g.codepoint = cp;
        const Glyph* glyph = get(cp);
        if (glyph)
        {
            g.xAdvance = static_cast<float>(glyph->advance);
        }
        else
        {
            g.xAdvance = 0.5f * static_cast<float>(m_charSize);
            // Once per font: a translated string is where an accent first meets an ASCII sheet.
            if (cp > 32 && !m_warnedMissingGlyph)
            {
                m_warnedMissingGlyph = true;
                logWarn(
                    "Ui Font: %s has no glyph for U+%04X, drawn as a gap. A .ttf font (ui/fonts/DejaVuSans.ttf) has accents and more.",
                    m_sourcePath.c_str(),
                    static_cast<unsigned>(cp));
            }
        }
        out.push_back(g);
        offset += n;
    }
}

void Font::shape(const std::string& utf8, std::vector<ShapedGlyph>& out) const
{
    out.clear();
    std::size_t seg = 0;
    for (std::size_t i = 0; i < utf8.size(); ++i)
    {
        const char c = utf8[i];
        if (c != '\n' && c != '\r')
        {
            continue;
        }
        shapeRange(utf8.data() + seg, static_cast<int>(i - seg), static_cast<int>(seg), out);
        ShapedGlyph br;
        br.glyphId = static_cast<int>(static_cast<unsigned char>(c));
        br.cluster = static_cast<int>(i);
        br.codepoint = br.glyphId;
        out.push_back(br);
        seg = i + 1;
    }
    shapeRange(
        utf8.data() + seg,
        static_cast<int>(utf8.size() - seg),
        static_cast<int>(seg),
        out);
}

} // namespace mh::ui
