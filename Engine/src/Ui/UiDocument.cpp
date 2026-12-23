#include "MostlyHarmless/UiDocument.h"
#include "MostlyHarmless/Files.h"
#include "FilesJson.h"
#include "MostlyHarmless/Localization.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/UiButton.h"
#include "MostlyHarmless/UiFont.h"
#include "MostlyHarmless/UiInput.h"
#include "MostlyHarmless/UiLabel.h"
#include "MostlyHarmless/UiCanvas.h"
#include "MostlyHarmless/UiPanel.h"
#include "MostlyHarmless/UiScrollView.h"
#include "MostlyHarmless/UiSlider.h"
#include "MostlyHarmless/UiPuppet.h"
#include "MostlyHarmless/UiVideo.h"
#include "MostlyHarmless/UiSprite.h"
#include "MostlyHarmless/UiToggle.h"

#include "Platform.h"

#include <nlohmann/json.hpp>

#include <cctype>
#include <cmath>
#include <filesystem>
#include <cmath>
#include <cstring>
#include <fstream>
#include <unordered_map>
#include <unordered_set>

namespace mh::ui
{
namespace
{

using json = nlohmann::json;

std::string toLowerCopy(std::string s)
{
    for (char& c : s)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

json toJsonNumber(float value)
{
    if (std::isfinite(value) && std::fabs(value - std::round(value)) < 1e-5f)
    {
        return static_cast<int>(std::lround(value));
    }
    return value;
}

json toJsonVec3(const vector3& v)
{
    return json::array({toJsonNumber(v.x), toJsonNumber(v.y), toJsonNumber(v.z)});
}

bool tryReadVec3(const json& j, const char* key, vector3& out)
{
    if (!j.contains(key) || !j.at(key).is_array() || j.at(key).size() < 3)
    {
        return false;
    }
    out.x = j.at(key).at(0).get<float>();
    out.y = j.at(key).at(1).get<float>();
    out.z = j.at(key).at(2).get<float>();
    return true;
}

bool parseSpriteType(const std::string& raw, SpriteWidget::Type& out, std::string& error)
{
    const std::string t = toLowerCopy(raw);
    if (t.empty() || t == "simple")
    {
        out = SpriteWidget::Type::Simple;
        return true;
    }
    if (t == "sliced")
    {
        out = SpriteWidget::Type::Sliced;
        return true;
    }
    if (t == "tiled")
    {
        out = SpriteWidget::Type::Tiled;
        return true;
    }
    if (t == "filled")
    {
        out = SpriteWidget::Type::Filled;
        return true;
    }
    error = "Unknown spriteType '" + raw + "' (expected simple|sliced|tiled|filled)";
    return false;
}

bool parseFillDirection(const std::string& raw, SpriteWidget::FillDirection& out, std::string& error)
{
    const std::string d = toLowerCopy(raw);
    if (d.empty() || d == "horizontal" || d == "horz" || d == "h")
    {
        out = SpriteWidget::FillDirection::Horizontal;
        return true;
    }
    if (d == "vertical" || d == "vert" || d == "v")
    {
        out = SpriteWidget::FillDirection::Vertical;
        return true;
    }
    if (d == "radial90" || d == "radial_90" || d == "r90")
    {
        out = SpriteWidget::FillDirection::Radial90;
        return true;
    }
    if (d == "radial180" || d == "radial_180" || d == "r180")
    {
        out = SpriteWidget::FillDirection::Radial180;
        return true;
    }
    if (d == "radial360" || d == "radial_360" || d == "r360")
    {
        out = SpriteWidget::FillDirection::Radial360;
        return true;
    }
    error = "Unknown fillDirection '" + raw + "' (expected horizontal|vertical|radial90|radial180|radial360)";
    return false;
}

bool parseSpriteFlip(const std::string& raw, SpriteWidget::Flip& out, std::string& error)
{
    const std::string f = toLowerCopy(raw);
    if (f.empty() || f == "none")
    {
        out = SpriteWidget::Flip::None;
        return true;
    }
    if (f == "horizontal" || f == "horz" || f == "h")
    {
        out = SpriteWidget::Flip::Horizontal;
        return true;
    }
    if (f == "vertical" || f == "vert" || f == "v")
    {
        out = SpriteWidget::Flip::Vertical;
        return true;
    }
    if (f == "both")
    {
        out = SpriteWidget::Flip::Both;
        return true;
    }
    error = "Unknown flip '" + raw + "' (expected none|horizontal|vertical|both)";
    return false;
}

const char* fillDirectionName(SpriteWidget::FillDirection dir)
{
    switch (dir)
    {
    case SpriteWidget::FillDirection::Vertical:
        return "vertical";
    case SpriteWidget::FillDirection::Radial90:
        return "radial90";
    case SpriteWidget::FillDirection::Radial180:
        return "radial180";
    case SpriteWidget::FillDirection::Radial360:
        return "radial360";
    case SpriteWidget::FillDirection::Horizontal:
        break;
    }
    return "horizontal";
}


bool parseLabelAlign(const std::string& raw, LabelAlign& out, std::string& error)
{
    const std::string a = toLowerCopy(raw);
    if (a.empty() || a == "left")
    {
        out = LabelAlign::Left;
        return true;
    }
    if (a == "center")
    {
        out = LabelAlign::Center;
        return true;
    }
    if (a == "right")
    {
        out = LabelAlign::Right;
        return true;
    }
    error = "Unknown align '" + raw + "' (expected left|center|right)";
    return false;
}


bool endsWithLower(const std::string& lower, const char* ext)
{
    const std::size_t n = std::strlen(ext);
    return lower.size() >= n && lower.compare(lower.size() - n, n, ext) == 0;
}

bool isFaceFontPath(const std::string& path)
{
    const std::string lower = toLowerCopy(path);
    return endsWithLower(lower, ".ttf") || endsWithLower(lower, ".otf") || endsWithLower(lower, ".ttc");
}

bool isBmFontPath(const std::string& path)
{
    return endsWithLower(toLowerCopy(path), ".fnt");
}

std::filesystem::path resolveFontPath(
    const std::string& font,
    const std::filesystem::path& documentDir)
{
    std::string rel = font;
    const std::string lower = toLowerCopy(rel);
    const bool hasExt = isFaceFontPath(rel) || isBmFontPath(rel);
    if (!hasExt)
    {
        // Bare id: prefer existing .ttf/.otf beside doc / in Content, else BMFont .fnt.
        const char* faceExts[] = {".ttf", ".otf", ".TTC", ".ttc"};
        std::error_code ec;
        for (const char* ext : faceExts)
        {
            const std::string candidate = rel + ext;
            std::filesystem::path f(candidate);
            if (!documentDir.empty())
            {
                const auto beside = documentDir / f;
                if (mh::files::exists(beside))
                {
                    return beside;
                }
            }
            const auto resolved = resolveResourcePath(f);
            if (mh::files::exists(resolved))
            {
                return resolved;
            }
        }
        rel += ".fnt";
    }
    std::filesystem::path f(rel);
    if (f.is_absolute())
    {
        return f;
    }
    std::error_code ec;
    if (!documentDir.empty())
    {
        const auto beside = documentDir / f;
        if (mh::files::exists(beside))
        {
            return beside;
        }
    }
    return resolveResourcePath(f);
}

bool parseLabelEffect(const std::string& raw, LabelEffect& out, std::string& error)
{
    const std::string t = toLowerCopy(raw);
    if (t.empty() || t == "none")
    {
        out = LabelEffect::None;
        return true;
    }
    if (t == "shadow")
    {
        out = LabelEffect::Shadow;
        return true;
    }
    if (t == "outline")
    {
        out = LabelEffect::Outline;
        return true;
    }
    error = "Unknown effect '" + raw + "' (expected none|shadow|outline)";
    return false;
}

bool loadFontForDocument(
    Font& font,
    RenderSystem& rs,
    const std::filesystem::path& fontPath,
    float fontSize)
{
    const std::string pathStr = fontPath.string();
    if (isFaceFontPath(pathStr))
    {
        const int px = std::max(1, static_cast<int>(std::lround(fontSize > 0.f ? fontSize : 32.f)));
        return font.loadFace(rs, pathStr, px);
    }
    return font.load(rs, pathStr);
}

// FreeType faces are keyed by path#px so FT_Set_Pixel_Sizes is not shared incorrectly.
// BMFont pages ignore pixel size (Label scales in fill) and keep the document font id.
std::string fontRuntimeCacheKey(
    const std::string& fontId,
    const std::filesystem::path& fontPath,
    float fontSize)
{
    const std::string pathStr = fontPath.string();
    if (isFaceFontPath(pathStr))
    {
        const int px = std::max(1, static_cast<int>(std::lround(fontSize > 0.f ? fontSize : 32.f)));
        return pathStr + "#" + std::to_string(px);
    }
    return fontId;
}


bool parseScrollMovement(const std::string& raw, ScrollView::Movement& out, std::string& error)
{
    const std::string t = toLowerCopy(raw);
    if (t.empty() || t == "vertical" || t == "vert" || t == "v")
    {
        out = ScrollView::Movement::Vertical;
        return true;
    }
    if (t == "horizontal" || t == "horz" || t == "h")
    {
        out = ScrollView::Movement::Horizontal;
        return true;
    }
    if (t == "both" || t == "unrestricted")
    {
        out = ScrollView::Movement::Both;
        return true;
    }
    error = "unknown scroll movement '" + raw + "' (expected vertical|horizontal|both)";
    return false;
}

bool isKnownWidgetType(const std::string& type)
{
    const std::string t = toLowerCopy(type);
    return t == "sprite" || t == "button" || t == "toggle" || t == "slider" || t == "label" ||
           t == "scrollview" || t == "input" || t == "puppet" || t == "video" || t == "group";
}

bool validateDocument(const Document& doc, std::string& error)
{
    std::unordered_map<std::string, std::size_t> atlasIndex;
    for (std::size_t i = 0; i < doc.atlases.size(); ++i)
    {
        const DocumentAtlas& a = doc.atlases[i];
        if (a.id.empty())
        {
            error = "Atlas entry missing id";
            return false;
        }
        if (!atlasIndex.emplace(a.id, i).second)
        {
            error = "Duplicate atlas id '" + a.id + "'";
            return false;
        }
        if (a.image.empty())
        {
            error = "Atlas '" + a.id + "' missing image";
            return false;
        }
        std::unordered_set<std::string> names;
        for (const SpriteData& spr : a.sprites)
        {
            if (spr.name.empty())
            {
                error = "Atlas '" + a.id + "' has a sprite with empty name";
                return false;
            }
            if (!names.insert(spr.name).second)
            {
                error = "Atlas '" + a.id + "' duplicate sprite '" + spr.name + "'";
                return false;
            }
        }
    }

    std::unordered_set<std::string> widgetIds;
    for (const DocumentWidget& w : doc.widgets)
    {
        if (w.id.empty())
        {
            error = "Widget entry missing id";
            return false;
        }
        if (!widgetIds.insert(w.id).second)
        {
            error = "Duplicate widget id '" + w.id + "'";
            return false;
        }
        if (!isKnownWidgetType(w.type))
        {
            error = "Widget '" + w.id + "' has unknown type '" + w.type + "'";
            return false;
        }
        for (const auto& [field, key] : {std::pair<const char*, const std::string*>{"textKey", &w.textKey},
                 {"placeholderKey", &w.placeholderKey},
                 {"tooltipKey", &w.tooltipKey}})
        {
            if (!key->empty() && !isLocaleKey(*key))
            {
                error = "Widget '" + w.id + "': " + field + " '" + *key
                    + "' is not a key (letters, digits, '.', '_' and '-', up to 128)";
                return false;
            }
        }
        if (!w.anchor.empty())
        {
            Anchor unusedAnchor{};
            std::string anchorErr;
            if (!parseAnchor(w.anchor, unusedAnchor, anchorErr))
            {
                error = "Widget '" + w.id + "': " + anchorErr;
                return false;
            }
        }
        {
            Layout unusedLayout{};
            LayoutAlign unusedAlign{};
            std::string layoutErr;
            if (!parseLayout(w.layout, unusedLayout, layoutErr) || !parseLayoutAlign(w.layoutAlign, unusedAlign, layoutErr))
            {
                error = "Widget '" + w.id + "': " + layoutErr;
                return false;
            }
        }
        const std::string t = toLowerCopy(w.type);
        if (t == "puppet")
        {
            // It draws its own picture: no atlas, no font.
            if (w.puppet.empty())
            {
                error = "Widget '" + w.id + "' (puppet) missing puppet";
                return false;
            }
            continue;
        }
        if (t == "group")
        {
            // Nothing of its own: it holds other widgets.
            continue;
        }
        if (t == "video")
        {
            // Its own picture too.
            if (w.video.empty())
            {
                error = "Widget '" + w.id + "' (video) missing video";
                return false;
            }
            ui::VideoFit fit = ui::VideoFit::Contain;
            if (!ui::parseVideoFit(w.videoFit, fit))
            {
                error = "Widget '" + w.id + "' (video): fit '" + w.videoFit + "' is not stretch, contain or cover";
                return false;
            }
            if (!(w.videoVolume >= 0.f && w.videoVolume <= 1.f))
            {
                error = "Widget '" + w.id + "' (video): volume goes from 0 to 1";
                return false;
            }
            continue;
        }
        if (t == "label" || t == "input")
        {
            if (w.font.empty())
            {
                error = "Widget '" + w.id + "' (" + t + ") missing font";
                return false;
            }
            if (!w.align.empty())
            {
                LabelAlign unused{};
                std::string alignErr;
                if (!parseLabelAlign(w.align, unused, alignErr))
                {
                    error = "Widget '" + w.id + "': " + alignErr;
                    return false;
                }
            }
            if (t == "label" && !w.effect.empty())
            {
                LabelEffect unusedFx{};
                std::string fxErr;
                if (!parseLabelEffect(w.effect, unusedFx, fxErr))
                {
                    error = "Widget '" + w.id + "': " + fxErr;
                    return false;
                }
            }
            continue;
        }
        if (t == "scrollview")
        {
            ScrollView::Movement unusedMov{};
            std::string movErr;
            if (!parseScrollMovement(w.scrollMovement, unusedMov, movErr))
            {
                error = "Widget '" + w.id + "': " + movErr;
                return false;
            }
            // Missing content ids: warn at bind time (logError skip), not validate fail.
            continue;
        }
        // All drawable types (including slider) need an atlas so Panel can batch them.
        if (w.atlas.empty())
        {
            error = "Widget '" + w.id + "' missing atlas";
            return false;
        }
        const auto it = atlasIndex.find(w.atlas);
        if (it == atlasIndex.end())
        {
            error = "Widget '" + w.id + "' references unknown atlas '" + w.atlas + "'";
            return false;
        }
        if (!w.sprite.empty())
        {
            bool found = false;
            for (const SpriteData& spr : doc.atlases[it->second].sprites)
            {
                if (spr.name == w.sprite)
                {
                    found = true;
                    break;
                }
            }
            if (!found)
            {
                error = "Widget '" + w.id + "' references unknown sprite '" + w.sprite +
                        "' in atlas '" + w.atlas + "'";
                return false;
            }
        }
        if (!w.spriteType.empty())
        {
            SpriteWidget::Type unused{};
            std::string spriteErr;
            if (!parseSpriteType(w.spriteType, unused, spriteErr))
            {
                error = "Widget '" + w.id + "': " + spriteErr;
                return false;
            }
            if (unused == SpriteWidget::Type::Filled)
            {
                if (!std::isfinite(w.fillAmount))
                {
                    error = "Widget '" + w.id + "': fillAmount is not finite";
                    return false;
                }
                if (!w.fillDirection.empty())
                {
                    SpriteWidget::FillDirection unusedDir{};
                    std::string dirErr;
                    if (!parseFillDirection(w.fillDirection, unusedDir, dirErr))
                    {
                        error = "Widget '" + w.id + "': " + dirErr;
                        return false;
                    }
                }
            }
        }
    }

    // parentId graph: unknown parent fails validate; cycles fail validate.
    for (const DocumentWidget& w : doc.widgets)
    {
        if (w.parentId.empty())
        {
            continue;
        }
        if (w.parentId == w.id)
        {
            error = "Widget '" + w.id + "' parentId references itself";
            return false;
        }
        if (widgetIds.find(w.parentId) == widgetIds.end())
        {
            error = "Widget '" + w.id + "' references unknown parentId '" + w.parentId + "'";
            return false;
        }
    }
    {
        std::unordered_map<std::string, std::string> parentOf;
        for (const DocumentWidget& w : doc.widgets)
        {
            if (!w.parentId.empty())
            {
                parentOf[w.id] = w.parentId;
            }
        }
        for (const DocumentWidget& w : doc.widgets)
        {
            std::unordered_set<std::string> seen;
            std::string cur = w.id;
            while (parentOf.count(cur))
            {
                if (!seen.insert(cur).second)
                {
                    error = "Widget parentId cycle involving '" + w.id + "'";
                    return false;
                }
                cur = parentOf[cur];
            }
        }
    }
    return true;
}

std::filesystem::path resolveDocumentPath(const std::string& path)
{
    std::filesystem::path p(path);
    if (p.is_absolute())
    {
        return p;
    }
    return resolveResourcePath(p);
}

std::filesystem::path resolveAtlasImagePath(
    const std::string& image,
    const std::filesystem::path& documentDir)
{
    std::filesystem::path img(image);
    if (img.is_absolute())
    {
        return img;
    }
    std::error_code ec;
    if (!documentDir.empty())
    {
        const auto beside = documentDir / img;
        if (mh::files::exists(beside))
        {
            return beside;
        }
    }
    // A UI document stores the sheet as a bare filename next to the json in ui/.
    // A prefab in prefabs/ keeps that filename. Look in ui/ before the project root.
    if (!img.empty() && !img.has_parent_path())
    {
        const auto inUi = contentDir() / "ui" / img;
        if (mh::files::exists(inUi))
        {
            return inUi;
        }
    }
    return resolveResourcePath(img);
}

void applyCommon(Widget& w, const DocumentWidget& desc)
{
    w.setDepth(desc.depth);
    w.setPosition(desc.x, desc.y);
    w.setSize(desc.w, desc.h);
    w.setAlpha(desc.alpha);
    w.setColor(desc.color);
    w.visible = desc.visible;
    w.raycastTarget = desc.raycastTarget;
    w.enabled = desc.enabled;
    w.tooltip = desc.tooltip;
    w.tooltipKey = desc.tooltipKey;
    Anchor a = Anchor::None;
    std::string anchorErr;
    parseAnchor(desc.anchor, a, anchorErr);
    w.anchor = a;
    w.anchorOffsetX = desc.anchorOffsetX;
    w.anchorOffsetY = desc.anchorOffsetY;
    std::string layoutErr;
    parseLayout(desc.layout, w.layout, layoutErr);
    parseLayoutAlign(desc.layoutAlign, w.layoutAlign, layoutErr);
    for (int side = 0; side < 4; ++side)
    {
        w.anchorMargin[side] = desc.anchorMargin[side];
        w.layoutPadding[side] = desc.layoutPadding[side];
    }
    w.layoutSpacing = desc.layoutSpacing;
    w.layoutColumns = desc.layoutColumns;
    w.layoutFit = desc.layoutFit;
    w.clearUiFx();
    for (int slot = 0; slot < Sprite::kMaxSpriteFx; ++slot)
    {
        const SpriteFxOp& op = desc.uiFx[slot];
        w.setUiFx(slot, op.id, op.amount, op.speed);
    }
    w.setUiFxColor(desc.uiFxColor);
}

void applySpriteFields(SpriteWidget& w, const DocumentWidget& desc, Atlas* atlas)
{
    applyCommon(w, desc);
    w.setAtlas(atlas);
    if (!desc.sprite.empty())
    {
        w.setSprite(desc.sprite);
    }
    SpriteWidget::Type st = SpriteWidget::Type::Simple;
    std::string err;
    parseSpriteType(desc.spriteType, st, err);
    w.setType(st);
    if (st == SpriteWidget::Type::Filled)
    {
        w.setFillAmount(desc.fillAmount);
        SpriteWidget::FillDirection fd = SpriteWidget::FillDirection::Horizontal;
        parseFillDirection(desc.fillDirection, fd, err);
        w.setFillDirection(fd);
        w.setFillInvert(desc.fillInvert);
    }
    SpriteWidget::Flip flip = SpriteWidget::Flip::None;
    parseSpriteFlip(desc.flip, flip, err);
    w.setFlip(flip);
}

Ease parseTweenEase(const std::string& raw)
{
    const std::string s = toLowerCopy(raw);
    if (s == "easein" || s == "in")
    {
        return Ease::EaseIn;
    }
    if (s == "easeout" || s == "out")
    {
        return Ease::EaseOut;
    }
    if (s == "easeinout" || s == "inout")
    {
        return Ease::EaseInOut;
    }
    if (s == "bouncein" || s == "inbounce")
    {
        return Ease::BounceIn;
    }
    if (s == "bounceout" || s == "bounce" || s == "outbounce")
    {
        return Ease::BounceOut;
    }
    if (s == "bounceinout" || s == "inoutbounce")
    {
        return Ease::BounceInOut;
    }
    return Ease::Linear;
}

TweenStyle parseTweenStyle(const std::string& raw)
{
    const std::string s = toLowerCopy(raw);
    if (s == "loop")
    {
        return TweenStyle::Loop;
    }
    if (s == "pingpong" || s == "ping-pong")
    {
        return TweenStyle::PingPong;
    }
    return TweenStyle::Once;
}

const char* tweenEaseName(Ease ease)
{
    switch (ease)
    {
    case Ease::EaseIn:
        return "easeIn";
    case Ease::EaseOut:
        return "easeOut";
    case Ease::EaseInOut:
        return "easeInOut";
    case Ease::BounceIn:
        return "bounceIn";
    case Ease::BounceOut:
        return "bounceOut";
    case Ease::BounceInOut:
        return "bounceInOut";
    case Ease::Linear:
    default:
        return "linear";
    }
}

const char* tweenStyleName(TweenStyle style)
{
    switch (style)
    {
    case TweenStyle::Loop:
        return "loop";
    case TweenStyle::PingPong:
        return "pingpong";
    case TweenStyle::Once:
    default:
        return "once";
    }
}

void readTweens(const nlohmann::json& wJson, std::vector<DocumentWidget::TweenDesc>& out)
{
    if (!wJson.contains("tweens") || !wJson["tweens"].is_array())
    {
        return;
    }
    for (const auto& entry : wJson["tweens"])
    {
        if (!entry.is_object())
        {
            continue;
        }
        DocumentWidget::TweenDesc tween;
        const std::string property = toLowerCopy(entry.value("property", std::string{"position"}));
        tween.property = (property == "alpha" || property == "scale") ? property : "position";
        tween.style = tweenStyleName(parseTweenStyle(entry.value("style", std::string{"once"})));
        tween.ease = tweenEaseName(parseTweenEase(entry.value("ease", std::string{"linear"})));
        tween.duration = entry.value("duration", 1.f);
        tween.fromX = entry.value("fromX", 0.f);
        tween.fromY = entry.value("fromY", 0.f);
        tween.toX = entry.value("toX", 0.f);
        tween.toY = entry.value("toY", 0.f);
        tween.from = entry.value("from", 0.f);
        tween.to = entry.value("to", 1.f);
        tween.playOnStart = entry.value("playOnStart", true);
        out.push_back(std::move(tween));
    }
}

void writeTweens(nlohmann::json& wJson, const std::vector<DocumentWidget::TweenDesc>& tweens)
{
    if (tweens.empty())
    {
        return;
    }
    nlohmann::json array = nlohmann::json::array();
    for (const DocumentWidget::TweenDesc& tween : tweens)
    {
        nlohmann::json entry = nlohmann::json::object();
        const std::string property = toLowerCopy(tween.property);
        entry["property"] = (property == "alpha" || property == "scale") ? property : "position";
        entry["style"] = tweenStyleName(parseTweenStyle(tween.style));
        entry["ease"] = tweenEaseName(parseTweenEase(tween.ease));
        entry["duration"] = toJsonNumber(tween.duration);
        entry["playOnStart"] = tween.playOnStart;
        if (property == "alpha" || property == "scale")
        {
            entry["from"] = toJsonNumber(tween.from);
            entry["to"] = toJsonNumber(tween.to);
        }
        else
        {
            entry["fromX"] = toJsonNumber(tween.fromX);
            entry["fromY"] = toJsonNumber(tween.fromY);
            entry["toX"] = toJsonNumber(tween.toX);
            entry["toY"] = toJsonNumber(tween.toY);
        }
        array.push_back(std::move(entry));
    }
    wJson["tweens"] = std::move(array);
}

void applyDocumentTweens(Widget& widget, const DocumentWidget& desc)
{
    widget.tweens().clear();
    for (const DocumentWidget::TweenDesc& src : desc.tweens)
    {
        Tween tween;
        tween.duration = src.duration;
        tween.ease = parseTweenEase(src.ease);
        tween.style = parseTweenStyle(src.style);
        const std::string property = toLowerCopy(src.property);
        if (property == "alpha")
        {
            tween.bindAlpha(&widget, src.from, src.to);
        }
        else if (property == "scale")
        {
            tween.bindScale(&widget, src.from, src.to);
        }
        else
        {
            tween.bindPosition(&widget, src.fromX, src.fromY, src.toX, src.toY);
        }
        if (src.playOnStart)
        {
            tween.play();
        }
        widget.tweens().push_back(std::move(tween));
    }
}
} // namespace

bool parseAnchor(const std::string& raw, Anchor& out, std::string& error)
{
    std::string a = raw;
    for (char& c : a)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (a.empty() || a == "none")
    {
        out = Anchor::None;
        return true;
    }
    if (a == "center")
    {
        out = Anchor::Center;
        return true;
    }
    if (a == "left")
    {
        out = Anchor::Left;
        return true;
    }
    if (a == "right")
    {
        out = Anchor::Right;
        return true;
    }
    if (a == "top")
    {
        out = Anchor::Top;
        return true;
    }
    if (a == "bottom")
    {
        out = Anchor::Bottom;
        return true;
    }
    if (a == "tl" || a == "topleft" || a == "top-left")
    {
        out = Anchor::TopLeft;
        return true;
    }
    if (a == "tr" || a == "topright" || a == "top-right")
    {
        out = Anchor::TopRight;
        return true;
    }
    if (a == "bl" || a == "bottomleft" || a == "bottom-left")
    {
        out = Anchor::BottomLeft;
        return true;
    }
    if (a == "br" || a == "bottomright" || a == "bottom-right")
    {
        out = Anchor::BottomRight;
        return true;
    }
    if (a == "fill")
    {
        out = Anchor::Fill;
        return true;
    }
    if (a == "stretchtop" || a == "stretch-top")
    {
        out = Anchor::StretchTop;
        return true;
    }
    if (a == "stretchbottom" || a == "stretch-bottom")
    {
        out = Anchor::StretchBottom;
        return true;
    }
    if (a == "stretchleft" || a == "stretch-left")
    {
        out = Anchor::StretchLeft;
        return true;
    }
    if (a == "stretchright" || a == "stretch-right")
    {
        out = Anchor::StretchRight;
        return true;
    }
    error = "Unknown anchor '" + raw +
            "' (expected none|center|left|right|top|bottom|tl|tr|bl|br|fill|stretchTop|stretchBottom|stretchLeft|stretchRight)";
    return false;
}

bool parseLayout(const std::string& raw, Layout& out, std::string& error)
{
    const std::string a = toLowerCopy(raw);
    if (a.empty() || a == "none")
    {
        out = Layout::None;
        return true;
    }
    if (a == "row")
    {
        out = Layout::Row;
        return true;
    }
    if (a == "column")
    {
        out = Layout::Column;
        return true;
    }
    if (a == "grid")
    {
        out = Layout::Grid;
        return true;
    }
    error = "Unknown layout '" + raw + "' (expected none|row|column|grid)";
    return false;
}

std::string layoutToString(Layout layout)
{
    switch (layout)
    {
    case Layout::Row: return "row";
    case Layout::Column: return "column";
    case Layout::Grid: return "grid";
    case Layout::None:
    default: return "none";
    }
}

bool parseLayoutAlign(const std::string& raw, LayoutAlign& out, std::string& error)
{
    const std::string a = toLowerCopy(raw);
    if (a.empty() || a == "start")
    {
        out = LayoutAlign::Start;
        return true;
    }
    if (a == "center")
    {
        out = LayoutAlign::Center;
        return true;
    }
    if (a == "end")
    {
        out = LayoutAlign::End;
        return true;
    }
    if (a == "stretch")
    {
        out = LayoutAlign::Stretch;
        return true;
    }
    error = "Unknown layoutAlign '" + raw + "' (expected start|center|end|stretch)";
    return false;
}

std::string layoutAlignToString(LayoutAlign align)
{
    switch (align)
    {
    case LayoutAlign::Center: return "center";
    case LayoutAlign::End: return "end";
    case LayoutAlign::Stretch: return "stretch";
    case LayoutAlign::Start:
    default: return "start";
    }
}

std::string anchorToString(Anchor a)
{
    switch (a)
    {
    case Anchor::Center: return "center";
    case Anchor::Left: return "left";
    case Anchor::Right: return "right";
    case Anchor::Top: return "top";
    case Anchor::Bottom: return "bottom";
    case Anchor::TopLeft: return "tl";
    case Anchor::TopRight: return "tr";
    case Anchor::BottomLeft: return "bl";
    case Anchor::BottomRight: return "br";
    case Anchor::Fill: return "fill";
    case Anchor::StretchTop: return "stretchTop";
    case Anchor::StretchBottom: return "stretchBottom";
    case Anchor::StretchLeft: return "stretchLeft";
    case Anchor::StretchRight: return "stretchRight";
    case Anchor::None:
    default: return "none";
    }
}



void Document::clearRuntime()
{
    // Unlink parent tree first so destructors do not walk half-destroyed siblings.
    for (std::unique_ptr<Widget>& owned : runtimeWidgets)
    {
        if (owned)
        {
            owned->setParent(nullptr);
        }
    }
    // Unlink before destroy so Panel never holds dangling Widget*.
    for (std::unique_ptr<Widget>& owned : runtimeWidgets)
    {
        if (!owned)
        {
            continue;
        }
        if (Panel* p = owned->panel())
        {
            p->remove(owned.get());
        }
    }
    runtimeWidgets.clear();
    runtimeAtlases.clear();
    runtimeFonts.clear();
    runtimeToggleGroups.clear();
}

StartupActionBinder g_startupActionBinder = nullptr;

void setStartupActionBinder(StartupActionBinder binder)
{
    g_startupActionBinder = binder;
}

StartupActionBinder startupActionBinder()
{
    return g_startupActionBinder;
}

void ActionMap::bind(const std::string& id, std::function<void()> fn)
{
    if (!id.empty())
    {
        m_void[id] = std::move(fn);
    }
}

void ActionMap::bindBool(const std::string& id, std::function<void(bool)> fn)
{
    if (!id.empty())
    {
        m_bool[id] = std::move(fn);
    }
}

void ActionMap::bindFloat(const std::string& id, std::function<void(float)> fn)
{
    if (!id.empty())
    {
        m_float[id] = std::move(fn);
    }
}

void ActionMap::copyFrom(const ActionMap& other)
{
    if (this == &other)
    {
        return;
    }
    m_void = other.m_void;
    m_bool = other.m_bool;
    m_float = other.m_float;
}

std::function<void()> ActionMap::get(const std::string& id) const
{
    const auto it = m_void.find(id);
    return it == m_void.end() ? std::function<void()>{} : it->second;
}

std::function<void(bool)> ActionMap::getBool(const std::string& id) const
{
    const auto it = m_bool.find(id);
    return it == m_bool.end() ? std::function<void(bool)>{} : it->second;
}

std::function<void(float)> ActionMap::getFloat(const std::string& id) const
{
    const auto it = m_float.find(id);
    return it == m_float.end() ? std::function<void(float)>{} : it->second;
}

std::string atlasImagePathForDocument(
    const std::string& image,
    const std::filesystem::path& fromDirectory,
    const std::filesystem::path& toDirectory)
{
    if (image.empty() || toDirectory.empty())
    {
        return image;
    }
    const std::filesystem::path resolved = resolveAtlasImagePath(image, fromDirectory);
    std::error_code ec;
    if (!mh::files::exists(resolved))
    {
        return image;
    }
    const std::filesystem::path from = std::filesystem::absolute(resolved, ec);
    if (ec)
    {
        return image;
    }
    const std::filesystem::path to = std::filesystem::absolute(toDirectory, ec);
    if (ec)
    {
        return image;
    }
    const std::filesystem::path relative = std::filesystem::relative(from, to, ec);
    if (ec || relative.empty())
    {
        return image;
    }
    std::string text = pathToUtf8(relative);
    for (char& c : text)
    {
        if (c == '\\')
        {
            c = '/';
        }
    }
    return text;
}

bool loadDocument(const std::string& path, Document& out, std::string& error)
{
    error.clear();
    const std::filesystem::path resolved = resolveDocumentPath(path);
    mh::JsonFile in(resolved);
    if (!in)
    {
        error = "Could not open UI document: " + pathToUtf8(resolved);
        return false;
    }

    json root;
    try
    {
        in >> root;
    }
    catch (const std::exception& ex)
    {
        error = std::string("UI document JSON parse failed: ") + ex.what();
        return false;
    }

    if (!root.is_object())
    {
        error = "UI document root must be an object";
        return false;
    }

    out.clearRuntime();
    out.atlases.clear();
    out.widgets.clear();
    out.name.clear();
    out.kind.clear();
    out.sourceDirectory = pathToUtf8(resolved.parent_path());
    out.referenceHeight = 720;
    out.modal = false;
    out.dragThreshold = 8.f;
    out.clipping = false;
    out.clipOcclude = false;
    out.clipCenter = {};
    out.clipSize = {};
    out.clipOffset = {};

    try
    {
        out.name = root.value("name", std::string{});
        out.kind = root.value("kind", std::string{});
        out.referenceHeight = root.value("referenceHeight", 720);
        out.modal = root.value("modal", false);
        out.dragThreshold = root.value("dragThreshold", 8.f);
        out.tooltipDelay = root.value("tooltipDelay", 0.5f);
        out.tooltipAtlas = root.value("tooltipAtlas", std::string{});
        out.tooltipSprite = root.value("tooltipSprite", std::string{});
        out.clipping = root.value("clipping", false);
        out.clipOcclude = root.value("clipOcclude", false);
        out.clipCenter = {};
        out.clipSize = {};
        out.clipOffset = {};
        if (root.contains("clipCenter") && root["clipCenter"].is_array() && root["clipCenter"].size() >= 2)
        {
            out.clipCenter.x = root["clipCenter"].at(0).get<float>();
            out.clipCenter.y = root["clipCenter"].at(1).get<float>();
        }
        if (root.contains("clipSize") && root["clipSize"].is_array() && root["clipSize"].size() >= 2)
        {
            out.clipSize.x = root["clipSize"].at(0).get<float>();
            out.clipSize.y = root["clipSize"].at(1).get<float>();
        }
        if (root.contains("clipOffset") && root["clipOffset"].is_array() && root["clipOffset"].size() >= 2)
        {
            out.clipOffset.x = root["clipOffset"].at(0).get<float>();
            out.clipOffset.y = root["clipOffset"].at(1).get<float>();
        }

        if (root.contains("atlases") && root["atlases"].is_array())
        {
            for (const auto& aJson : root["atlases"])
            {
                DocumentAtlas atlas;
                atlas.id = aJson.value("id", std::string{});
                atlas.image = aJson.value("image", std::string{});
                if (aJson.contains("sprites") && aJson["sprites"].is_array())
                {
                    for (const auto& sJson : aJson["sprites"])
                    {
                        SpriteData spr;
                        spr.name = sJson.value("name", std::string{});
                        spr.x = sJson.value("x", 0);
                        spr.y = sJson.value("y", 0);
                        spr.w = sJson.value("w", 0);
                        spr.h = sJson.value("h", 0);
                        spr.borderL = sJson.value("borderL", 0);
                        spr.borderR = sJson.value("borderR", 0);
                        spr.borderT = sJson.value("borderT", 0);
                        spr.borderB = sJson.value("borderB", 0);
                        atlas.sprites.push_back(std::move(spr));
                    }
                }
                out.atlases.push_back(std::move(atlas));
            }
        }

        if (root.contains("widgets") && root["widgets"].is_array())
        {
            for (const auto& wJson : root["widgets"])
            {
                DocumentWidget w;
                w.id = wJson.value("id", std::string{});
                w.type = wJson.value("type", std::string{});
                w.parentId = wJson.value("parentId", std::string{});
                w.depth = wJson.value("depth", 0);
                w.x = wJson.value("x", 0.f);
                w.y = wJson.value("y", 0.f);
                w.w = wJson.value("w", 100.f);
                w.h = wJson.value("h", 100.f);
                w.alpha = wJson.value("alpha", 1.f);
                tryReadVec3(wJson, "color", w.color);
                w.visible = wJson.value("visible", true);
                w.raycastTarget = wJson.value("raycastTarget", true);
                w.enabled = wJson.value("enabled", true);
                w.tooltip = wJson.value("tooltip", std::string{});
                w.tooltipKey = wJson.value("tooltipKey", std::string{});
                readTweens(wJson, w.tweens);
                w.anchor = wJson.value("anchor", std::string{});
                {
                    // Canonicalize aliases (topleft -> tl) so Inspector combo matches runtime.
                    Anchor loadedAnchor = Anchor::None;
                    std::string anchorNormErr;
                    if (parseAnchor(w.anchor, loadedAnchor, anchorNormErr))
                    {
                        w.anchor = anchorToString(loadedAnchor);
                    }
                }
                w.anchorOffsetX = wJson.value("anchorOffsetX", 0.f);
                w.anchorOffsetY = wJson.value("anchorOffsetY", 0.f);
                {
                    // Four numbers a side: left, bottom, right, top. Anything else is no margin.
                    const auto sides = [&wJson](const char* key, float out[4]) {
                        if (wJson.contains(key) && wJson[key].is_array() && wJson[key].size() == 4)
                        {
                            for (std::size_t side = 0; side < 4; ++side)
                            {
                                out[side] = wJson[key][side].is_number() ? wJson[key][side].get<float>() : 0.f;
                            }
                        }
                    };
                    sides("anchorMargin", w.anchorMargin);
                    sides("layoutPadding", w.layoutPadding);
                }
                w.layout = wJson.value("layout", std::string{});
                w.layoutSpacing = wJson.value("layoutSpacing", 0.f);
                w.layoutAlign = wJson.value("layoutAlign", std::string{});
                w.layoutColumns = std::max(1, wJson.value("layoutColumns", 2));
                w.layoutFit = wJson.value("layoutFit", false);
                w.atlas = wJson.value("atlas", std::string{});
                w.sprite = wJson.value("sprite", std::string{});
                w.puppet = wJson.value("puppet", std::string{});
                w.puppetExpression = wJson.value("expression", std::string{});
                w.video = wJson.value("video", std::string{});
                w.videoLoop = wJson.value("loop", false);
                w.videoAutoplay = wJson.value("autoplay", true);
                w.videoVolume = wJson.value("volume", 1.f);
                w.videoMuted = wJson.value("muted", false);
                w.videoFit = wJson.value("fit", std::string("contain"));
                w.spriteType = wJson.value("spriteType", std::string{});
                w.fillAmount = wJson.value("fillAmount", 1.f);
                w.fillDirection = wJson.value("fillDirection", std::string{});
                w.fillInvert = wJson.value("fillInvert", false);
                w.flip = wJson.value("flip", std::string{});

                tryReadVec3(wJson, "normalColor", w.normalColor);
                tryReadVec3(wJson, "hoverColor", w.hoverColor);
                tryReadVec3(wJson, "pressedColor", w.pressedColor);
                tryReadVec3(wJson, "disabledColor", w.disabledColor);
                w.hoverSprite = wJson.value("hoverSprite", std::string{});
                w.pressedSprite = wJson.value("pressedSprite", std::string{});
                w.disabledSprite = wJson.value("disabledSprite", std::string{});
                w.onClick = wJson.value("onClick", std::string{});

                tryReadVec3(wJson, "offColor", w.offColor);
                tryReadVec3(wJson, "onColor", w.onColor);
                w.onSprite = wJson.value("onSprite", std::string{});
                w.offSprite = wJson.value("offSprite", std::string{});
                w.group = wJson.value("group", std::string{});
                w.onChanged = wJson.value("onChanged", std::string{});

                // Toggle keeps bool "value"; slider uses "sliderValue" (a float "value" is accepted too).
                {
                    const std::string widgetType = toLowerCopy(w.type);
                    if (widgetType == "toggle")
                    {
                        w.value = wJson.value("value", false);
                    }
                    else if (widgetType == "slider")
                    {
                        if (wJson.contains("sliderValue"))
                        {
                            w.sliderValue = wJson.value("sliderValue", 0.f);
                        }
                        else
                        {
                            w.sliderValue = wJson.value("value", 0.f);
                        }
                        w.value = false;
                    }
                }
                tryReadVec3(wJson, "trackColor", w.trackColor);
                tryReadVec3(wJson, "fillColor", w.fillColor);
                w.thumb = wJson.value("thumb", std::string{});
                w.thumbSize = wJson.value("thumbSize", 0.f);
                tryReadVec3(wJson, "thumbColor", w.thumbColor);

                w.text = wJson.value("text", std::string{});
                w.textKey = wJson.value("textKey", std::string{});
                w.font = wJson.value("font", std::string{});
                w.fontSize = wJson.value("fontSize", 28.f);
                w.align = wJson.value("align", std::string{});
                w.effect = wJson.value("effect", std::string{});
                if (wJson.contains("effectColor") && wJson["effectColor"].is_array() && wJson["effectColor"].size() >= 3)
                {
                    w.effectColor = {
                        wJson["effectColor"][0].get<float>(),
                        wJson["effectColor"][1].get<float>(),
                        wJson["effectColor"][2].get<float>()};
                }
                w.effectDistance = wJson.value("effectDistance", 1.f);
                w.maxWidth = wJson.value("maxWidth", 0.f);
                if (wJson.contains("uiFx") && wJson["uiFx"].is_array())
                {
                    int slot = 0;
                    for (const auto& entry : wJson["uiFx"])
                    {
                        if (slot >= Sprite::kMaxSpriteFx)
                        {
                            break;
                        }
                        if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string())
                        {
                            continue;
                        }
                        const std::string fxName = entry["name"].get<std::string>();
                        const SpriteFx fxId = Sprite::fxFromName(fxName.c_str());
                        if (!uiColorFxAllowed(fxId) || (fxId == SpriteFx::None && fxName != "none"))
                        {
                            continue;
                        }
                        float amount = 1.f;
                        float speed = 1.f;
                        if (entry.contains("amount") && entry["amount"].is_number())
                        {
                            amount = entry["amount"].get<float>();
                        }
                        if (entry.contains("speed") && entry["speed"].is_number())
                        {
                            speed = entry["speed"].get<float>();
                        }
                        if (amount < 0.f)
                        {
                            amount = 0.f;
                        }
                        if (amount > 1.f)
                        {
                            amount = 1.f;
                        }
                        if (speed < 0.f)
                        {
                            speed = 0.f;
                        }
                        if (speed > 8.f)
                        {
                            speed = 8.f;
                        }
                        w.uiFx[slot].id = fxId;
                        w.uiFx[slot].amount = amount;
                        w.uiFx[slot].speed = speed;
                        ++slot;
                    }
                }
                tryReadVec3(wJson, "uiFxColor", w.uiFxColor);
                w.characterLimit = wJson.value("characterLimit", 0);
                w.placeholder = wJson.value("placeholder", std::string{});
                w.placeholderKey = wJson.value("placeholderKey", std::string{});
                w.onSubmit = wJson.value("onSubmit", std::string{});

                w.scrollMovement = wJson.value("movement", std::string{});
                w.restrictWithin = wJson.value("restrictWithin", true);
                w.scrollContent.clear();
                if (wJson.contains("content") && wJson["content"].is_array())
                {
                    for (const auto& c : wJson["content"])
                    {
                        if (c.is_string())
                        {
                            w.scrollContent.push_back(c.get<std::string>());
                        }
                    }
                }

                out.widgets.push_back(std::move(w));
            }
        }
    }
    catch (const std::exception& ex)
    {
        error = std::string("UI document field error: ") + ex.what();
        out.atlases.clear();
        out.widgets.clear();
        return false;
    }

    if (!validateDocument(out, error))
    {
        out.atlases.clear();
        out.widgets.clear();
        return false;
    }
    return true;
}

bool saveDocument(const std::string& path, const Document& doc, std::string& error)
{
    error.clear();
    if (!validateDocument(doc, error))
    {
        return false;
    }

    json root = json::object();
    root["name"] = doc.name;
    if (!doc.kind.empty())
    {
        root["kind"] = doc.kind;
    }
    root["referenceHeight"] = doc.referenceHeight;
    root["modal"] = doc.modal;
    root["dragThreshold"] = toJsonNumber(doc.dragThreshold);
    if (doc.tooltipDelay != 0.5f)
    {
        root["tooltipDelay"] = toJsonNumber(doc.tooltipDelay);
    }
    if (!doc.tooltipAtlas.empty())
    {
        root["tooltipAtlas"] = doc.tooltipAtlas;
    }
    if (!doc.tooltipSprite.empty())
    {
        root["tooltipSprite"] = doc.tooltipSprite;
    }
    // Omit SoftClip fields when default (clipping off + center/size/offset zero) so open+save
    // does not dirty stock docs like pause.json.
    const bool clipNonDefault = doc.clipping
        || doc.clipOcclude
        || doc.clipCenter.x != 0.f || doc.clipCenter.y != 0.f
        || doc.clipSize.x != 0.f || doc.clipSize.y != 0.f
        || doc.clipOffset.x != 0.f || doc.clipOffset.y != 0.f;
    if (clipNonDefault)
    {
        root["clipping"] = doc.clipping;
        if (doc.clipOcclude)
        {
            root["clipOcclude"] = true;
        }
        root["clipCenter"] = json::array({toJsonNumber(doc.clipCenter.x), toJsonNumber(doc.clipCenter.y)});
        root["clipSize"] = json::array({toJsonNumber(doc.clipSize.x), toJsonNumber(doc.clipSize.y)});
        if (doc.clipOffset.x != 0.f || doc.clipOffset.y != 0.f)
        {
            root["clipOffset"] = json::array({toJsonNumber(doc.clipOffset.x), toJsonNumber(doc.clipOffset.y)});
        }
    }

    json atlases = json::array();
    for (const DocumentAtlas& a : doc.atlases)
    {
        json aJson = json::object();
        aJson["id"] = a.id;
        aJson["image"] = a.image;
        json sprites = json::array();
        for (const SpriteData& spr : a.sprites)
        {
            json sJson = json::object();
            sJson["name"] = spr.name;
            sJson["x"] = spr.x;
            sJson["y"] = spr.y;
            sJson["w"] = spr.w;
            sJson["h"] = spr.h;
            sJson["borderL"] = spr.borderL;
            sJson["borderR"] = spr.borderR;
            sJson["borderT"] = spr.borderT;
            sJson["borderB"] = spr.borderB;
            sprites.push_back(std::move(sJson));
        }
        aJson["sprites"] = std::move(sprites);
        atlases.push_back(std::move(aJson));
    }
    root["atlases"] = std::move(atlases);

    json widgets = json::array();
    for (const DocumentWidget& w : doc.widgets)
    {
        const std::string t = toLowerCopy(w.type);
        json wJson = json::object();
        wJson["id"] = w.id;
        wJson["type"] = t;
        if (!w.parentId.empty())
        {
            wJson["parentId"] = w.parentId;
        }
        wJson["depth"] = w.depth;
        wJson["x"] = toJsonNumber(w.x);
        wJson["y"] = toJsonNumber(w.y);
        wJson["w"] = toJsonNumber(w.w);
        wJson["h"] = toJsonNumber(w.h);
        wJson["alpha"] = toJsonNumber(w.alpha);
        wJson["color"] = toJsonVec3(w.color);
        wJson["visible"] = w.visible;
        wJson["raycastTarget"] = w.raycastTarget;
        if (!w.tooltip.empty())
        {
            wJson["tooltip"] = w.tooltip;
        }
        if (!w.tooltipKey.empty())
        {
            wJson["tooltipKey"] = w.tooltipKey;
        }
        {
            json uiFx = json::array();
            for (const SpriteFxOp& op : w.uiFx)
            {
                if (op.id == SpriteFx::None || op.amount <= 0.f || !uiColorFxAllowed(op.id))
                {
                    continue;
                }
                uiFx.push_back({
                    {"name", Sprite::fxName(op.id)},
                    {"amount", toJsonNumber(op.amount)},
                    {"speed", toJsonNumber(op.speed)},
                });
            }
            if (!uiFx.empty())
            {
                wJson["uiFx"] = std::move(uiFx);
                const bool white = w.uiFxColor.x == 1.f && w.uiFxColor.y == 1.f && w.uiFxColor.z == 1.f;
                if (!white)
                {
                    wJson["uiFxColor"] = toJsonVec3(w.uiFxColor);
                }
            }
        }
        writeTweens(wJson, w.tweens);
        // Omit enabled when true (load default) so tint-only docs stay compact.
        if (!w.enabled)
        {
            wJson["enabled"] = false;
        }
        {
            Anchor a = Anchor::None;
            std::string anchorErr;
            parseAnchor(w.anchor, a, anchorErr);
            // Omit none (and unused offsets) - load defaults empty/0 to None.
            if (a != Anchor::None)
            {
                wJson["anchor"] = anchorToString(a);
                wJson["anchorOffsetX"] = toJsonNumber(w.anchorOffsetX);
                wJson["anchorOffsetY"] = toJsonNumber(w.anchorOffsetY);
                if (w.anchorMargin[0] != 0.f || w.anchorMargin[1] != 0.f || w.anchorMargin[2] != 0.f || w.anchorMargin[3] != 0.f)
                {
                    wJson["anchorMargin"] = {
                        toJsonNumber(w.anchorMargin[0]),
                        toJsonNumber(w.anchorMargin[1]),
                        toJsonNumber(w.anchorMargin[2]),
                        toJsonNumber(w.anchorMargin[3])};
                }
            }
            // A widget that arranges nothing writes none of the layout fields.
            Layout layout = Layout::None;
            LayoutAlign align = LayoutAlign::Start;
            std::string layoutErr;
            parseLayout(w.layout, layout, layoutErr);
            parseLayoutAlign(w.layoutAlign, align, layoutErr);
            if (layout != Layout::None)
            {
                wJson["layout"] = layoutToString(layout);
                if (w.layoutSpacing != 0.f)
                {
                    wJson["layoutSpacing"] = toJsonNumber(w.layoutSpacing);
                }
                if (w.layoutPadding[0] != 0.f || w.layoutPadding[1] != 0.f || w.layoutPadding[2] != 0.f || w.layoutPadding[3] != 0.f)
                {
                    wJson["layoutPadding"] = {
                        toJsonNumber(w.layoutPadding[0]),
                        toJsonNumber(w.layoutPadding[1]),
                        toJsonNumber(w.layoutPadding[2]),
                        toJsonNumber(w.layoutPadding[3])};
                }
                if (align != LayoutAlign::Start)
                {
                    wJson["layoutAlign"] = layoutAlignToString(align);
                }
                if (layout == Layout::Grid)
                {
                    wJson["layoutColumns"] = std::max(1, w.layoutColumns);
                }
                if (w.layoutFit)
                {
                    wJson["layoutFit"] = true;
                }
            }
        }

        if (t == "label")
        {
            wJson["text"] = w.text;
            if (!w.textKey.empty())
            {
                wJson["textKey"] = w.textKey;
            }
            wJson["font"] = w.font;
            wJson["fontSize"] = toJsonNumber(w.fontSize);
            wJson["align"] = w.align.empty() ? "left" : toLowerCopy(w.align);
            const std::string fx = toLowerCopy(w.effect);
            if (!fx.empty() && fx != "none")
            {
                wJson["effect"] = fx;
                wJson["effectColor"] = {w.effectColor.x, w.effectColor.y, w.effectColor.z};
                wJson["effectDistance"] = toJsonNumber(w.effectDistance);
            }
            if (w.maxWidth > 0.f)
            {
                wJson["maxWidth"] = toJsonNumber(w.maxWidth);
            }
        }
        else if (t == "input")
        {
            wJson["text"] = w.text;
            wJson["font"] = w.font;
            wJson["fontSize"] = toJsonNumber(w.fontSize);
            wJson["align"] = w.align.empty() ? "left" : toLowerCopy(w.align);
            if (w.characterLimit > 0)
            {
                wJson["characterLimit"] = w.characterLimit;
            }
            if (!w.placeholder.empty())
            {
                wJson["placeholder"] = w.placeholder;
            }
            if (!w.placeholderKey.empty())
            {
                wJson["placeholderKey"] = w.placeholderKey;
            }
            if (!w.onSubmit.empty())
            {
                wJson["onSubmit"] = w.onSubmit;
            }
        }
        else if (t == "video")
        {
            wJson["video"] = w.video;
            wJson["loop"] = w.videoLoop;
            wJson["autoplay"] = w.videoAutoplay;
            wJson["volume"] = w.videoVolume;
            wJson["muted"] = w.videoMuted;
            wJson["fit"] = w.videoFit;
        }
        else if (t == "puppet")
        {
            wJson["puppet"] = w.puppet;
            if (!w.puppetExpression.empty())
            {
                wJson["expression"] = w.puppetExpression;
            }
        }
        else if (t == "scrollview")
        {
            ScrollView::Movement mov = ScrollView::Movement::Vertical;
            std::string movErr;
            parseScrollMovement(w.scrollMovement, mov, movErr);
            if (mov == ScrollView::Movement::Horizontal)
            {
                wJson["movement"] = "horizontal";
            }
            else if (mov == ScrollView::Movement::Both)
            {
                wJson["movement"] = "both";
            }
            // omit movement when vertical (default)
            if (!w.scrollContent.empty())
            {
                wJson["content"] = w.scrollContent;
            }
            if (!w.restrictWithin)
            {
                wJson["restrictWithin"] = false;
            }
        }
        else if (t == "group")
        {
            // Nothing of its own to write.
        }
        else
        {
            // All drawable types (including slider) need atlas fields for validate/load round-trip.
            wJson["atlas"] = w.atlas;
            wJson["sprite"] = w.sprite;
            wJson["spriteType"] = w.spriteType.empty() ? "simple" : toLowerCopy(w.spriteType);
            if (toLowerCopy(wJson["spriteType"].get<std::string>()) == "filled")
            {
                wJson["fillAmount"] = toJsonNumber(w.fillAmount);
                SpriteWidget::FillDirection fd = SpriteWidget::FillDirection::Horizontal;
                std::string dirErr;
                parseFillDirection(w.fillDirection, fd, dirErr);
                wJson["fillDirection"] = fillDirectionName(fd);
                wJson["fillInvert"] = w.fillInvert;
            }
            SpriteWidget::Flip flip = SpriteWidget::Flip::None;
            std::string flipErr;
            parseSpriteFlip(w.flip, flip, flipErr);
            if (flip == SpriteWidget::Flip::Horizontal)
            {
                wJson["flip"] = "horizontal";
            }
            else if (flip == SpriteWidget::Flip::Vertical)
            {
                wJson["flip"] = "vertical";
            }
            else if (flip == SpriteWidget::Flip::Both)
            {
                wJson["flip"] = "both";
            }
        }

        if (t == "button")
        {
            wJson["normalColor"] = toJsonVec3(w.normalColor);
            wJson["hoverColor"] = toJsonVec3(w.hoverColor);
            wJson["pressedColor"] = toJsonVec3(w.pressedColor);
            wJson["disabledColor"] = toJsonVec3(w.disabledColor);
            if (!w.hoverSprite.empty())
            {
                wJson["hoverSprite"] = w.hoverSprite;
            }
            if (!w.pressedSprite.empty())
            {
                wJson["pressedSprite"] = w.pressedSprite;
            }
            if (!w.disabledSprite.empty())
            {
                wJson["disabledSprite"] = w.disabledSprite;
            }
            wJson["onClick"] = w.onClick;
        }
        else if (t == "toggle")
        {
            wJson["value"] = w.value;
            wJson["offColor"] = toJsonVec3(w.offColor);
            wJson["onColor"] = toJsonVec3(w.onColor);
            if (!w.onSprite.empty())
            {
                wJson["onSprite"] = w.onSprite;
            }
            if (!w.offSprite.empty())
            {
                wJson["offSprite"] = w.offSprite;
            }
            if (!w.group.empty())
            {
                wJson["group"] = w.group;
            }
            wJson["onChanged"] = w.onChanged;
        }
        else if (t == "slider")
        {
            wJson["sliderValue"] = toJsonNumber(w.sliderValue);
            wJson["trackColor"] = toJsonVec3(w.trackColor);
            wJson["fillColor"] = toJsonVec3(w.fillColor);
            if (!w.thumb.empty())
            {
                wJson["thumb"] = w.thumb;
                wJson["thumbSize"] = toJsonNumber(w.thumbSize);
                wJson["thumbColor"] = toJsonVec3(w.thumbColor);
            }
            wJson["onChanged"] = w.onChanged;
        }

        widgets.push_back(std::move(wJson));
    }
    root["widgets"] = std::move(widgets);

    const std::filesystem::path resolved = resolveDocumentPath(path);
    std::error_code ec;
    std::filesystem::create_directories(resolved.parent_path(), ec);
    std::ofstream out(resolved);
    if (!out)
    {
        error = "Could not write UI document: " + pathToUtf8(resolved);
        return false;
    }
    out << root.dump(2) << '\n';
    if (!out)
    {
        error = "Failed while writing UI document: " + pathToUtf8(resolved);
        return false;
    }
    return true;
}

bool instantiateFrom(
    Document& doc,
    Canvas& canvas,
    const ActionMap& actions,
    RenderSystem& rs,
    std::size_t widgetBegin,
    bool append)
{
    std::string error;
    if (!validateDocument(doc, error))
    {
        logError("ui::instantiate: %s", error.c_str());
        return false;
    }

    // Build into temporaries first so a failure never mutates the live Canvas / prior widgets.
    std::unordered_map<std::string, std::unique_ptr<Atlas>> newAtlases;
    std::unordered_map<std::string, std::unique_ptr<Font>> newFonts;
    std::vector<std::unique_ptr<Widget>> newWidgets;
    std::unordered_map<std::string, std::vector<Toggle*>> newGroups;

    const std::filesystem::path docDir = !doc.sourceDirectory.empty()
        ? pathFromUtf8(doc.sourceDirectory)
        : (contentDir() / "ui");

    for (const DocumentAtlas& desc : doc.atlases)
    {
        if (append)
        {
            const auto existing = doc.runtimeAtlases.find(desc.id);
            if (existing != doc.runtimeAtlases.end() && existing->second)
            {
                continue;
            }
        }
        auto atlas = std::make_unique<Atlas>();
        const std::filesystem::path imagePath = resolveAtlasImagePath(desc.image, docDir);
        if (!atlas->load(rs, imagePath, desc.sprites))
        {
            logError(
                "ui::instantiate: failed to load atlas '%s' image '%s' (resolved '%s')",
                desc.id.c_str(),
                desc.image.c_str(),
                pathToUtf8(imagePath).c_str());
            return false;
        }
        newAtlases.emplace(desc.id, std::move(atlas));
    }

    for (std::size_t widgetIndex = widgetBegin; widgetIndex < doc.widgets.size(); ++widgetIndex)
    {
        const DocumentWidget& desc = doc.widgets[widgetIndex];
        if (toLowerCopy(desc.type) == "toggle" && !desc.group.empty())
        {
            newGroups[desc.group];
        }
    }

    for (std::size_t widgetIndex = widgetBegin; widgetIndex < doc.widgets.size(); ++widgetIndex)
    {
        const DocumentWidget& desc = doc.widgets[widgetIndex];
        const std::string t = toLowerCopy(desc.type);
        Atlas* atlas = nullptr;
        if (t != "label" && t != "scrollview" && t != "input" && t != "puppet" && t != "video" && t != "group")
        {
            const auto atlasIt = newAtlases.find(desc.atlas);
            if (atlasIt != newAtlases.end())
            {
                atlas = atlasIt->second.get();
            }
            else if (append)
            {
                const auto existing = doc.runtimeAtlases.find(desc.atlas);
                if (existing != doc.runtimeAtlases.end() && existing->second)
                {
                    atlas = existing->second.get();
                }
            }
            if (!atlas)
            {
                logError("ui::instantiate: atlas '%s' missing at runtime", desc.atlas.c_str());
                return false;
            }
        }

        std::unique_ptr<Widget> owned;
        if (t == "label")
        {
            auto label = std::make_unique<Label>();
            applyCommon(*label, desc);
            label->raycastTarget = desc.raycastTarget; // applyCommon already set; keep explicit default false in ctor
            label->setText(desc.text);
            if (!desc.textKey.empty())
            {
                label->setTextKey(desc.textKey, desc.text);
            }
            label->setFontSize(desc.fontSize > 0.f ? desc.fontSize : 28.f);
            LabelAlign la = LabelAlign::Left;
            std::string alignErr;
            parseLabelAlign(desc.align, la, alignErr);
            label->setAlign(la);
            LabelEffect fx = LabelEffect::None;
            std::string fxErr;
            parseLabelEffect(desc.effect, fx, fxErr);
            label->setEffect(fx);
            label->setEffectColor(desc.effectColor);
            label->setEffectDistance(desc.effectDistance);
            label->setMaxWidth(desc.maxWidth);

            Font* font = nullptr;
            const float labelSize = desc.fontSize > 0.f ? desc.fontSize : 28.f;
            const std::filesystem::path fontPath = resolveFontPath(desc.font, docDir);
            const std::string fontKey = fontRuntimeCacheKey(desc.font, fontPath, labelSize);
            const auto fontIt = newFonts.find(fontKey);
            if (fontIt != newFonts.end())
            {
                font = fontIt->second.get();
            }
            else if (append)
            {
                const auto existing = doc.runtimeFonts.find(fontKey);
                if (existing != doc.runtimeFonts.end() && existing->second)
                {
                    font = existing->second.get();
                }
            }
            if (!font)
            {
                auto loaded = std::make_unique<Font>();
                if (!loadFontForDocument(*loaded, rs, fontPath, labelSize))
                {
                    logError(
                        "ui::instantiate: failed to load font '%s' (resolved '%s') for label '%s'",
                        desc.font.c_str(),
                        fontPath.string().c_str(),
                        desc.id.c_str());
                    // Keep label (invisible) rather than failing the whole document.
                }
                else
                {
                    loaded->applyScreenScale(canvas.canvasScale());
                    font = loaded.get();
                    newFonts.emplace(fontKey, std::move(loaded));
                }
            }
            label->setFont(font);
            owned = std::move(label);
        }
        else if (t == "input")
        {
            auto field = std::make_unique<TextInput>();
            applyCommon(*field, desc);
            field->raycastTarget = desc.raycastTarget;
            field->setValue(desc.text);
            field->setPlaceholder(desc.placeholder);
            if (!desc.placeholderKey.empty())
            {
                field->setPlaceholderKey(desc.placeholderKey, desc.placeholder);
            }
            field->setFontSize(desc.fontSize > 0.f ? desc.fontSize : 28.f);
            field->setCharacterLimit(desc.characterLimit);
            LabelAlign la = LabelAlign::Left;
            std::string alignErr;
            parseLabelAlign(desc.align, la, alignErr);
            field->setAlign(la);

            Font* font = nullptr;
            const float fieldSize = desc.fontSize > 0.f ? desc.fontSize : 28.f;
            const std::filesystem::path fontPath = resolveFontPath(desc.font, docDir);
            const std::string fontKey = fontRuntimeCacheKey(desc.font, fontPath, fieldSize);
            const auto fontIt = newFonts.find(fontKey);
            if (fontIt != newFonts.end())
            {
                font = fontIt->second.get();
            }
            else if (append)
            {
                const auto existing = doc.runtimeFonts.find(fontKey);
                if (existing != doc.runtimeFonts.end() && existing->second)
                {
                    font = existing->second.get();
                }
            }
            if (!font)
            {
                auto loaded = std::make_unique<Font>();
                if (!loadFontForDocument(*loaded, rs, fontPath, fieldSize))
                {
                    logError(
                        "ui::instantiate: failed to load font '%s' (resolved '%s') for input '%s'",
                        desc.font.c_str(),
                        fontPath.string().c_str(),
                        desc.id.c_str());
                }
                else
                {
                    loaded->applyScreenScale(canvas.canvasScale());
                    font = loaded.get();
                    newFonts.emplace(fontKey, std::move(loaded));
                }
            }
            field->setFont(font);
            if (!desc.onSubmit.empty())
            {
                field->onSubmitFn = actions.get(desc.onSubmit);
                if (!field->onSubmitFn)
                {
                    logError(
                        "ui::instantiate: ActionMap missing void action '%s' for input '%s'",
                        desc.onSubmit.c_str(),
                        desc.id.c_str());
                }
            }
            owned = std::move(field);
        }
        else if (t == "video")
        {
            auto video = std::make_unique<VideoWidget>();
            applyCommon(*video, desc);
            VideoFit fit = VideoFit::Contain;
            parseVideoFit(desc.videoFit, fit);
            video->setFit(fit);
            video->setAutoplay(desc.videoAutoplay);
            video->stream().setLoop(desc.videoLoop);
            video->stream().setVolume(desc.videoVolume);
            video->stream().setMuted(desc.videoMuted);
            // A video that cannot be read is an empty widget, as a puppet.
            video->load(desc.video, rs);
            owned = std::move(video);
        }
        else if (t == "puppet")
        {
            auto puppet = std::make_unique<PuppetWidget>();
            applyCommon(*puppet, desc);
            // A puppet that cannot be read is an empty widget, as a sprite with no picture.
            if (puppet->load(desc.puppet, rs) && !desc.puppetExpression.empty())
            {
                puppet->rig().setExpression(desc.puppetExpression, 0.f);
            }
            owned = std::move(puppet);
        }
        else if (t == "group")
        {
            auto group = std::make_unique<Group>();
            applyCommon(*group, desc);
            owned = std::move(group);
        }
        else if (t == "sprite")

        {
            auto sprite = std::make_unique<SpriteWidget>();
            applySpriteFields(*sprite, desc, atlas);
            owned = std::move(sprite);
        }
        else if (t == "button")
        {
            auto button = std::make_unique<Button>();
            applySpriteFields(*button, desc, atlas);
            button->setNormalSprite(desc.sprite);
            button->normalColor = desc.normalColor;
            button->hoverColor = desc.hoverColor;
            button->pressedColor = desc.pressedColor;
            button->disabledColor = desc.disabledColor;
            button->hoverSprite = desc.hoverSprite;
            button->pressedSprite = desc.pressedSprite;
            button->disabledSprite = desc.disabledSprite;
            button->syncVisual();
            if (!desc.onClick.empty())
            {
                button->onClickFn = actions.get(desc.onClick);
                if (!button->onClickFn)
                {
                    logError(
                        "ui::instantiate: ActionMap missing void action '%s' for button '%s'",
                        desc.onClick.c_str(),
                        desc.id.c_str());
                }
            }
            owned = std::move(button);
        }
        else if (t == "toggle")
        {
            auto toggle = std::make_unique<Toggle>();
            applySpriteFields(*toggle, desc, atlas);
            toggle->setNormalSprite(desc.sprite);
            toggle->offColor = desc.offColor;
            toggle->onColor = desc.onColor;
            toggle->onSprite = desc.onSprite;
            toggle->offSprite = desc.offSprite;
            toggle->group = (!desc.group.empty()) ? &newGroups[desc.group] : nullptr;
            if (!desc.onChanged.empty())
            {
                toggle->onChanged = actions.getBool(desc.onChanged);
                if (!toggle->onChanged)
                {
                    logError(
                        "ui::instantiate: ActionMap missing bool action '%s' for toggle '%s'",
                        desc.onChanged.c_str(),
                        desc.id.c_str());
                }
            }
            toggle->setValue(desc.value, false);
            owned = std::move(toggle);
        }
        else if (t == "slider")
        {
            auto slider = std::make_unique<Slider>();
            applyCommon(*slider, desc);
            slider->setAtlas(atlas);
            if (!desc.sprite.empty())
            {
                slider->setSpriteName(desc.sprite);
            }
            slider->trackColor = desc.trackColor;
            slider->fillColor = desc.fillColor;
            slider->thumb = desc.thumb;
            slider->thumbSize = desc.thumbSize;
            slider->thumbColor = desc.thumbColor;
            if (!desc.onChanged.empty())
            {
                slider->onChanged = actions.getFloat(desc.onChanged);
                if (!slider->onChanged)
                {
                    logError(
                        "ui::instantiate: ActionMap missing float action '%s' for slider '%s'",
                        desc.onChanged.c_str(),
                        desc.id.c_str());
                }
            }
            slider->setValue(desc.sliderValue, false);
            owned = std::move(slider);
        }
        else if (t == "scrollview")
        {
            auto scroll = std::make_unique<ScrollView>();
            applyCommon(*scroll, desc);
            ScrollView::Movement mov = ScrollView::Movement::Vertical;
            std::string movErr;
            parseScrollMovement(desc.scrollMovement, mov, movErr);
            scroll->setMovement(mov);
            scroll->setRestrictWithin(desc.restrictWithin);
            scroll->setContentNames(desc.scrollContent);
            owned = std::move(scroll);
        }
        else
        {
            logError("ui::instantiate: unsupported type '%s'", desc.type.c_str());
            return false;
        }

        Widget* raw = owned.get();
        newWidgets.push_back(std::move(owned));
        if (t == "toggle" && !desc.group.empty())
        {
            newGroups[desc.group].push_back(static_cast<Toggle*>(raw));
        }
    }

    // Commit: unlink previous runtime of THIS document, then publish new widgets.
    // Do not Panel::clear() - other owners (Game code menu) may share the canvas.
    if (!append)
    {
        canvas.cancelPointer();
        doc.clearRuntime();
        canvas.referenceHeight = doc.referenceHeight;
        canvas.modal = doc.modal;
        canvas.dragThreshold = doc.dragThreshold;
        canvas.tooltipDelay = doc.tooltipDelay;
        canvas.panel().clipping = doc.clipping;
        canvas.panel().clipOcclude = doc.clipOcclude;
        canvas.panel().clipCenter = doc.clipCenter;
        canvas.panel().clipSize = doc.clipSize;
        canvas.panel().clipOffset = doc.clipOffset;
        doc.runtimeAtlases = std::move(newAtlases);
        doc.runtimeFonts = std::move(newFonts);
        doc.runtimeToggleGroups = std::move(newGroups);
    }
    else
    {
        for (auto& entry : newAtlases)
        {
            if (doc.runtimeAtlases.find(entry.first) == doc.runtimeAtlases.end())
            {
                doc.runtimeAtlases.emplace(entry.first, std::move(entry.second));
            }
        }
        for (auto& entry : newFonts)
        {
            if (doc.runtimeFonts.find(entry.first) == doc.runtimeFonts.end())
            {
                doc.runtimeFonts.emplace(entry.first, std::move(entry.second));
            }
        }
        for (auto& entry : newGroups)
        {
            if (doc.runtimeToggleGroups.find(entry.first) == doc.runtimeToggleGroups.end())
            {
                doc.runtimeToggleGroups.emplace(entry.first, std::vector<Toggle*>{});
            }
        }
    }
    for (std::unique_ptr<Widget>& owned : newWidgets)
    {
        Widget* raw = owned.get();
        doc.runtimeWidgets.push_back(std::move(owned));
        canvas.panel().add(raw);
    }
    // Wire parentId after all widgets exist and are on the panel (still flat).
    {
        std::unordered_map<std::string, Widget*> byId;
        const std::size_t n = std::min(doc.widgets.size(), doc.runtimeWidgets.size());
        const std::size_t wiredFrom = append ? widgetBegin : 0;
        for (std::size_t i = wiredFrom; i < n; ++i)
        {
            if (!doc.widgets[i].id.empty() && doc.runtimeWidgets[i])
            {
                byId[doc.widgets[i].id] = doc.runtimeWidgets[i].get();
            }
        }
        for (std::size_t i = wiredFrom; i < n; ++i)
        {
            const DocumentWidget& desc = doc.widgets[i];
            Widget* child = doc.runtimeWidgets[i].get();
            if (!child || desc.parentId.empty())
            {
                continue;
            }
            const auto pit = byId.find(desc.parentId);
            if (pit == byId.end() || !pit->second)
            {
                logWarn(
                    "ui::instantiate: widget '%s' parentId '%s' missing; leaving root",
                    desc.id.c_str(),
                    desc.parentId.c_str());
                continue;
            }
            child->setParent(pit->second);
            if (child->parent() != pit->second)
            {
                logError(
                    "ui::instantiate: widget '%s' parentId '%s' rejected (cycle); leaving root",
                    desc.id.c_str(),
                    desc.parentId.c_str());
            }
        }
    }
    // Re-bind every toggle after the group map is finished growing: operator[] during
    // append may rehash and leave earlier toggles pointing at freed vectors.
    for (auto& entry : doc.runtimeToggleGroups)
    {
        entry.second.clear();
    }
    for (std::size_t i = 0; i < doc.widgets.size() && i < doc.runtimeWidgets.size(); ++i)
    {
        const DocumentWidget& desc = doc.widgets[i];
        if (toLowerCopy(desc.type) != "toggle" || desc.group.empty() || !doc.runtimeWidgets[i])
        {
            continue;
        }
        const auto groupIt = doc.runtimeToggleGroups.find(desc.group);
        if (groupIt == doc.runtimeToggleGroups.end())
        {
            continue;
        }
        Toggle* toggle = static_cast<Toggle*>(doc.runtimeWidgets[i].get());
        toggle->group = &groupIt->second;
        groupIt->second.push_back(toggle);
    }
    for (auto& entry : doc.runtimeToggleGroups)
    {
        Toggle* keep = nullptr;
        for (Toggle* toggle : entry.second)
        {
            if (!toggle || !toggle->value)
            {
                continue;
            }
            if (!keep)
            {
                keep = toggle;
                continue;
            }
            toggle->value = false;
            toggle->syncVisual();
        }
    }

    canvas.panel().markRebuild();
    canvas.applyAnchors();
    for (std::size_t i = append ? widgetBegin : 0; i < doc.runtimeWidgets.size() && i < doc.widgets.size(); ++i)
    {
        if (doc.runtimeWidgets[i])
        {
            applyDocumentTweens(*doc.runtimeWidgets[i], doc.widgets[i]);
        }
    }
    // Bind the tooltip overlay to a loaded font (text-only is fine). A FreeType
    // face first: it has the accents a translated tip needs, where a bitmap sheet may be ASCII.
    // If runtimeFonts empty / all null, load ui/fonts/default so tip Label can draw.
    {
        Font* tipFont = nullptr;
        for (auto& entry : doc.runtimeFonts)
        {
            if (entry.second && (!tipFont || (entry.second->isDynamic() && !tipFont->isDynamic())))
            {
                tipFont = entry.second.get();
            }
        }
        if (!tipFont)
        {
            constexpr float kTipFallbackSize = 22.f;
            const std::filesystem::path fallbackPath = resolveFontPath("ui/fonts/default", docDir);
            const std::string fallbackKey =
                fontRuntimeCacheKey("ui/fonts/default", fallbackPath, kTipFallbackSize);
            auto loaded = std::make_unique<Font>();
            if (loadFontForDocument(*loaded, rs, fallbackPath, kTipFallbackSize))
            {
                loaded->applyScreenScale(canvas.canvasScale());
                tipFont = loaded.get();
                doc.runtimeFonts.emplace(fallbackKey, std::move(loaded));
            }
            else
            {
                logWarn(
                    "ui::instantiate: tooltip font fallback failed for 'ui/fonts/default' (resolved '%s')",
                    fallbackPath.string().c_str());
            }
        }
        if (!append || !canvas.tooltip().font())
        {
            // An appended prefab on a canvas whose tip has no face yet (a scene with no UI
            // file, then the pause menu) sets the tip up as a whole document would.
            // The tip's box, when the document names one. The atlas lives as long as the
            // font: both belong to this document's runtime.
            Atlas* tipAtlas = nullptr;
            if (!doc.tooltipSprite.empty())
            {
                const auto found = doc.runtimeAtlases.find(doc.tooltipAtlas);
                if (found != doc.runtimeAtlases.end() && found->second)
                {
                    tipAtlas = found->second.get();
                }
                else
                {
                    logWarn("ui::instantiate: tooltipAtlas '%s' is not an atlas of the document", doc.tooltipAtlas.c_str());
                }
            }
            canvas.tooltip().ensure(canvas.panel(), tipFont, tipAtlas, tipAtlas ? doc.tooltipSprite : std::string{});
        }
        else if (tipFont && tipFont->isDynamic() && canvas.tooltip().font() && !canvas.tooltip().font()->isDynamic())
        {
            // A prefab that brings the first FreeType face (a menu over a bitmap-font HUD) gives
            // the canvas tip its face.
            canvas.tooltip().setFont(tipFont);
        }
    }

    // Bind ScrollView content after all widgets exist and anchors are baked.
    for (std::size_t i = append ? widgetBegin : 0; i < doc.runtimeWidgets.size() && i < doc.widgets.size(); ++i)
    {
        if (toLowerCopy(doc.widgets[i].type) != "scrollview")
        {
            continue;
        }
        static_cast<ScrollView*>(doc.runtimeWidgets[i].get())->bind(doc);
    }
    return true;
}

bool instantiate(Document& doc, Canvas& canvas, const ActionMap& actions, RenderSystem& rs)
{
    return instantiateFrom(doc, canvas, actions, rs, 0, false);
}

Widget* instantiateUiPrefab(
    Document& owner,
    Canvas& canvas,
    const std::filesystem::path& path,
    float canvasX,
    float canvasY,
    const ActionMap& actions,
    RenderSystem& rs,
    std::string& error)
{
    Document loaded;
    if (!loadDocument(path.string(), loaded, error))
    {
        return nullptr;
    }
    if (loaded.kind != "ui" && loaded.widgets.empty())
    {
        error = "Not a UI prefab: " + path.string();
        return nullptr;
    }

    std::unordered_set<std::string> usedIds;
    for (const DocumentWidget& widget : owner.widgets)
    {
        if (!widget.id.empty())
        {
            usedIds.insert(widget.id);
        }
    }
    std::unordered_map<std::string, std::string> renamed;
    for (DocumentWidget& widget : loaded.widgets)
    {
        std::string id = widget.id;
        if (usedIds.count(id) != 0)
        {
            const std::string base = id;
            for (int i = 2; i < 10000; ++i)
            {
                const std::string candidate = base + "_" + std::to_string(i);
                if (usedIds.count(candidate) == 0)
                {
                    id = candidate;
                    break;
                }
            }
        }
        renamed[widget.id] = id;
        usedIds.insert(id);
        widget.id = id;
    }
    for (DocumentWidget& widget : loaded.widgets)
    {
        if (!widget.parentId.empty())
        {
            const auto it = renamed.find(widget.parentId);
            if (it != renamed.end())
            {
                widget.parentId = it->second;
            }
        }
        for (std::string& contentId : widget.scrollContent)
        {
            const auto it = renamed.find(contentId);
            if (it != renamed.end())
            {
                contentId = it->second;
            }
        }
    }

    std::unordered_set<std::string> usedGroups;
    for (const DocumentWidget& widget : owner.widgets)
    {
        if (!widget.group.empty())
        {
            usedGroups.insert(widget.group);
        }
    }
    for (const auto& entry : owner.runtimeToggleGroups)
    {
        usedGroups.insert(entry.first);
    }
    std::unordered_map<std::string, std::string> renamedGroups;
    for (const DocumentWidget& widget : loaded.widgets)
    {
        if (widget.group.empty() || renamedGroups.count(widget.group) != 0)
        {
            continue;
        }
        std::string name = widget.group;
        if (usedGroups.count(name) != 0)
        {
            const std::string base = name;
            for (int i = 2; i < 10000; ++i)
            {
                const std::string candidate = base + "_" + std::to_string(i);
                if (usedGroups.count(candidate) == 0)
                {
                    name = candidate;
                    break;
                }
            }
        }
        renamedGroups.emplace(widget.group, name);
        usedGroups.insert(name);
    }
    for (DocumentWidget& widget : loaded.widgets)
    {
        if (widget.group.empty())
        {
            continue;
        }
        const auto it = renamedGroups.find(widget.group);
        if (it != renamedGroups.end())
        {
            widget.group = it->second;
        }
    }

    auto spritesMatch = [](const DocumentAtlas& a, const DocumentAtlas& b) {
        if (a.sprites.size() != b.sprites.size())
        {
            return false;
        }
        for (const SpriteData& sprite : a.sprites)
        {
            const SpriteData* other = nullptr;
            for (const SpriteData& candidate : b.sprites)
            {
                if (candidate.name == sprite.name)
                {
                    other = &candidate;
                    break;
                }
            }
            if (!other || other->x != sprite.x || other->y != sprite.y || other->w != sprite.w ||
                other->h != sprite.h || other->borderL != sprite.borderL || other->borderR != sprite.borderR ||
                other->borderT != sprite.borderT || other->borderB != sprite.borderB)
            {
                return false;
            }
        }
        return std::filesystem::path(a.image).filename() == std::filesystem::path(b.image).filename();
    };
    std::unordered_set<std::string> usedAtlasIds;
    for (const DocumentAtlas& atlas : owner.atlases)
    {
        usedAtlasIds.insert(atlas.id);
    }
    for (DocumentAtlas& atlas : loaded.atlases)
    {
        const std::filesystem::path resolved = resolveAtlasImagePath(atlas.image, pathFromUtf8(loaded.sourceDirectory));
        std::error_code ec;
        if (mh::files::exists(resolved))
        {
            const std::filesystem::path relative = std::filesystem::relative(resolved, contentDir(), ec);
            const std::filesystem::path chosen = (!ec && !relative.empty()) ? relative : resolved;
            std::string generic = pathToUtf8(chosen);
            for (char& c : generic)
            {
                if (c == '\\')
                {
                    c = '/';
                }
            }
            atlas.image = std::move(generic);
        }
        const DocumentAtlas* existing = nullptr;
        for (const DocumentAtlas& candidate : owner.atlases)
        {
            if (candidate.id == atlas.id)
            {
                existing = &candidate;
                break;
            }
        }
        if (!existing)
        {
            usedAtlasIds.insert(atlas.id);
            continue;
        }
        if (spritesMatch(*existing, atlas))
        {
            atlas.id.clear();
            continue;
        }
        const std::string base = atlas.id;
        std::string renamedId = base;
        for (int i = 2; i < 10000; ++i)
        {
            const std::string candidate = base + "_" + std::to_string(i);
            if (usedAtlasIds.count(candidate) == 0)
            {
                renamedId = candidate;
                break;
            }
        }
        for (DocumentWidget& widget : loaded.widgets)
        {
            if (widget.atlas == base)
            {
                widget.atlas = renamedId;
            }
        }
        atlas.id = renamedId;
        usedAtlasIds.insert(renamedId);
    }

    DocumentWidget* rootDesc = nullptr;
    for (DocumentWidget& widget : loaded.widgets)
    {
        if (widget.parentId.empty())
        {
            rootDesc = &widget;
            break;
        }
    }
    if (!rootDesc)
    {
        error = "UI prefab has no root widget";
        return nullptr;
    }
    const std::string rootId = rootDesc->id;
    const float dx = canvasX - rootDesc->x;
    const float dy = canvasY - rootDesc->y;
    rootDesc->x = canvasX;
    rootDesc->y = canvasY;
    for (DocumentWidget::TweenDesc& tween : rootDesc->tweens)
    {
        if (toLowerCopy(tween.property) == "position")
        {
            tween.fromX += dx;
            tween.fromY += dy;
            tween.toX += dx;
            tween.toY += dy;
        }
    }
    Anchor rootAnchor = Anchor::None;
    std::string anchorErr;
    if (parseAnchor(rootDesc->anchor, rootAnchor, anchorErr) && rootAnchor != Anchor::None)
    {
        // With its margins, as applyAnchor puts it back: left out, a stretched root would be
        // placed a margin further in.
        computeAnchorOffsets(
            rootAnchor,
            rootDesc->x,
            rootDesc->y,
            rootDesc->w,
            rootDesc->h,
            canvas.canvasWidth(),
            canvas.canvasHeight(),
            rootDesc->anchorMargin,
            rootDesc->anchorOffsetX,
            rootDesc->anchorOffsetY);
    }

    const std::size_t begin = owner.widgets.size();
    const std::size_t atlasBegin = owner.atlases.size();
    std::unordered_set<std::string> runtimeAtlasIds;
    std::unordered_set<std::string> runtimeFontIds;
    for (const auto& entry : owner.runtimeAtlases)
    {
        runtimeAtlasIds.insert(entry.first);
    }
    for (const auto& entry : owner.runtimeFonts)
    {
        runtimeFontIds.insert(entry.first);
    }
    for (DocumentWidget& widget : loaded.widgets)
    {
        owner.widgets.push_back(std::move(widget));
    }
    for (DocumentAtlas& atlas : loaded.atlases)
    {
        if (atlas.id.empty())
        {
            continue;
        }
        bool exists = false;
        for (const DocumentAtlas& existing : owner.atlases)
        {
            if (existing.id == atlas.id)
            {
                exists = true;
                break;
            }
        }
        if (!exists)
        {
            owner.atlases.push_back(std::move(atlas));
        }
    }

    // instantiateFrom may give the canvas tip a face this prefab brought; a rollback frees it.
    Font* const tipFontBefore = canvas.tooltip().font();
    auto rollback = [&]() {
        canvas.tooltip().setFont(tipFontBefore);
        owner.widgets.resize(begin);
        owner.atlases.resize(atlasBegin);
        while (owner.runtimeWidgets.size() > begin)
        {
            Widget* extra = owner.runtimeWidgets.back().get();
            if (extra)
            {
                if (Panel* panel = extra->panel())
                {
                    panel->remove(extra);
                }
            }
            owner.runtimeWidgets.pop_back();
        }
        for (auto it = owner.runtimeAtlases.begin(); it != owner.runtimeAtlases.end();)
        {
            if (runtimeAtlasIds.count(it->first) == 0)
            {
                it = owner.runtimeAtlases.erase(it);
            }
            else
            {
                ++it;
            }
        }
        for (auto it = owner.runtimeFonts.begin(); it != owner.runtimeFonts.end();)
        {
            if (runtimeFontIds.count(it->first) == 0)
            {
                it = owner.runtimeFonts.erase(it);
            }
            else
            {
                ++it;
            }
        }
    };

    if (!instantiateFrom(owner, canvas, actions, rs, begin, true))
    {
        rollback();
        error = "Could not instantiate UI prefab " + path.string();
        return nullptr;
    }
    if (begin >= owner.runtimeWidgets.size() || begin >= owner.widgets.size())
    {
        rollback();
        error = "UI prefab produced no widgets";
        return nullptr;
    }
    for (std::size_t i = begin; i < owner.widgets.size() && i < owner.runtimeWidgets.size(); ++i)
    {
        if (owner.widgets[i].id == rootId && owner.runtimeWidgets[i])
        {
            return owner.runtimeWidgets[i].get();
        }
    }
    return owner.runtimeWidgets[begin].get();
}

} // namespace mh::ui
