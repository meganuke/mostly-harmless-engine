#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/UiAtlas.h"
#include "MostlyHarmless/UiFont.h"
#include "MostlyHarmless/UiWidget.h"
#include "MostlyHarmless/Vector2.h"
#include "MostlyHarmless/Vector3.h"

#include <filesystem>
#include <functional>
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

class Canvas;
class Toggle;

struct MH_API DocumentAtlas
{
    std::string id;
    std::string image;
    std::vector<SpriteData> sprites;
};

struct MH_API DocumentWidget
{
    std::string id;
    std::string type; // sprite | button | toggle | slider | label | scrollview | input | puppet | video | group
    // Empty = root under Panel. Runtime wire via Widget::setParent after create.
    std::string parentId;
    int depth = 0;
    float x = 0.f;
    float y = 0.f;
    float w = 100.f;
    float h = 100.f;
    float alpha = 1.f;
    vector3 color{1.f, 1.f, 1.f};
    bool visible = true;
    bool raycastTarget = true;
    bool enabled = true;
    // none|center|left|right|top|bottom|tl|tr|bl|br|fill|stretchTop|stretchBottom|stretchLeft|stretchRight
    std::string anchor;
    float anchorOffsetX = 0.f;
    float anchorOffsetY = 0.f;
    // left, bottom, right, top: what fill and the stretch anchors leave free. Omitted from
    // JSON when all are 0.
    float anchorMargin[4] = {0.f, 0.f, 0.f, 0.f};
    // How the widget arranges its children: none | row | column | grid. Empty means none,
    // and then none of the layout fields is in the JSON.
    std::string layout;
    float layoutSpacing = 0.f;
    // left, bottom, right, top.
    float layoutPadding[4] = {0.f, 0.f, 0.f, 0.f};
    // start | center | end | stretch. Empty means start.
    std::string layoutAlign;
    int layoutColumns = 2;
    bool layoutFit = false;
    std::string atlas;
    std::string sprite;
    std::string spriteType; // simple | sliced | tiled | filled
    // Filled only (defaults match SpriteWidget). Omitted from JSON when not filled.
    float fillAmount = 1.f;
    // horizontal | vertical | radial90 | radial180 | radial360 (empty -> horizontal)
    std::string fillDirection;
    bool fillInvert = false;
    // none | horizontal | vertical | both. Empty means none and is omitted from JSON.
    std::string flip;

    vector3 normalColor{0.78f, 0.78f, 0.82f};
    vector3 hoverColor{0.95f, 0.95f, 1.f};
    vector3 pressedColor{0.55f, 0.55f, 0.65f};
    vector3 disabledColor{0.45f, 0.45f, 0.5f};
    std::string hoverSprite;
    std::string pressedSprite;
    std::string disabledSprite;
    std::string onClick;

    bool value = false;
    vector3 offColor{0.45f, 0.45f, 0.5f};
    vector3 onColor{0.35f, 0.75f, 0.45f};
    std::string onSprite;
    std::string offSprite;
    std::string group;
    std::string onChanged;

    float sliderValue = 0.f;
    vector3 trackColor{0.25f, 0.25f, 0.3f};
    vector3 fillColor{0.4f, 0.7f, 0.95f};
    // Same atlas as sprite. Empty omits the knob. thumbSize <= 0 uses the bar height.
    std::string thumb;
    float thumbSize = 0.f;
    vector3 thumbColor{1.f, 1.f, 1.f};

    // label / input
    std::string text;
    // label: a key into locale/<language>.json. The label shows that key's string in the current
    // language, and text when no language has it. Omitted from JSON when empty.
    std::string textKey;
    std::string font; // Content-relative .fnt / .ttf / .otf (extension optional for BMFont)
    float fontSize = 28.f;
    std::string align; // left | center | right
    // label effect — none|shadow|outline; geometry multiply, not FT stroke
    std::string effect; // empty -> none
    vector3 effectColor{0.f, 0.f, 0.f};
    float effectDistance = 1.f;
    float maxWidth = 0.f; // 0 = no wrap
    // input
    int characterLimit = 0; // 0 = unlimited
    std::string placeholder;
    // input: placeholder's key, as textKey.
    std::string placeholderKey;
    std::string onSubmit; // void ActionMap id

    // puppet: the .mhpuppet it draws (a path from the project's folder), and the
    // expression it starts with ("" for none).
    std::string puppet;
    std::string puppetExpression;

    // video: the .mpg it plays (a path from the project's folder) and how (UiVideo.h).
    std::string video;
    bool videoLoop = false;
    bool videoAutoplay = true;
    float videoVolume = 1.f;
    bool videoMuted = false;
    std::string videoFit = "contain"; // stretch | contain | cover

    // scrollview. movement empty -> vertical; content = widget ids.
    std::string scrollMovement; // vertical | horizontal | both
    std::vector<std::string> scrollContent;
    bool restrictWithin = true;

    // Hover tip. Empty = none.
    std::string tooltip;
    // tooltip's key, as textKey. Any widget type.
    std::string tooltipKey;

    // Color-only effects. Same ids as a world sprite. JSON omits uiFx when none are live
    // and uiFxColor when it is white or there is no effect. Label effect stays separate.
    SpriteFxOp uiFx[Sprite::kMaxSpriteFx]{};
    vector3 uiFxColor{1.f, 1.f, 1.f};

    // Saved tween components. style once publishes "finished" on the widget bus when it ends.
    struct TweenDesc
    {
        std::string property; // position | alpha | scale
        std::string style; // once | loop | pingpong
        std::string ease; // linear | easeIn | easeOut | easeInOut
        float duration = 1.f;
        float fromX = 0.f;
        float fromY = 0.f;
        float toX = 0.f;
        float toY = 0.f;
        float from = 0.f;
        float to = 1.f;
        bool playOnStart = true;
    };
    std::vector<TweenDesc> tweens;
};

struct MH_API Document
{
    Document() = default;
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;
    Document(Document&&) noexcept = default;
    Document& operator=(Document&&) noexcept = default;

    std::string name;
    // Empty for a normal document. "ui" for a widget-subtree prefab file.
    std::string kind;
    int referenceHeight = 720;
    bool modal = false;
    float dragThreshold = 8.f;
    // Canvas hover settle before Show (seconds). 0 = immediate.
    float tooltipDelay = 0.5f;
    // The box behind the tip: a sprite of one of this document's atlases, tinted dark. Both
    // empty: the tip is text alone.
    std::string tooltipAtlas;
    std::string tooltipSprite;
    // SoftClip hard-rect. Applied to Canvas::panel on instantiate. Default off.
    bool clipping = false;
    // Outside the rect, a widget keeps the click and does not run it. Omitted when false.
    bool clipOcclude = false;
    vector2 clipCenter{};
    vector2 clipSize{};
    vector2 clipOffset{}; // reserved; optional in JSON
    // Directory of the loaded JSON (for resolving relative atlas images). Empty if not from loadDocument.
    std::string sourceDirectory;
    std::vector<DocumentAtlas> atlases;
    std::vector<DocumentWidget> widgets;

    // Unlinks parent links (setParent null) then Panel membership, then destroys.
    void clearRuntime();

    std::unordered_map<std::string, std::unique_ptr<Atlas>> runtimeAtlases;
    std::unordered_map<std::string, std::unique_ptr<Font>> runtimeFonts;
    std::vector<std::unique_ptr<Widget>> runtimeWidgets;
    std::unordered_map<std::string, std::vector<Toggle*>> runtimeToggleGroups;
};

struct MH_API ActionMap
{
    void bind(const std::string& id, std::function<void()> fn);
    void bindBool(const std::string& id, std::function<void(bool)> fn);
    void bindFloat(const std::string& id, std::function<void(float)> fn);

    std::function<void()> get(const std::string& id) const;
    std::function<void(bool)> getBool(const std::string& id) const;
    std::function<void(float)> getFloat(const std::string& id) const;

    // Replaces this map with a copy of other's bindings. Used so a scene loaded on
    // another thread still fires the actions bound on the live scene.
    void copyFrom(const ActionMap& other);

private:
    std::unordered_map<std::string, std::function<void()>> m_void;
    std::unordered_map<std::string, std::function<void(bool)>> m_bool;
    std::unordered_map<std::string, std::function<void(float)>> m_float;
};

// Called from registerGameBehaviours. The player runs it before the startup
// scene, so that document's onClick ids already exist. A session script can
// replace the callback afterwards.
using StartupActionBinder = void (*)(ActionMap&);
MH_API void setStartupActionBinder(StartupActionBinder binder);
MH_API StartupActionBinder startupActionBinder();

MH_API bool loadDocument(const std::string& path, Document& out, std::string& error);
MH_API bool saveDocument(const std::string& path, const Document& doc, std::string& error);

// Atlas image string to store in a document that lives in toDirectory.
// fromDirectory is the directory the current string is relative to.
// A missing file is returned unchanged. Slashes are '/'.
MH_API std::string atlasImagePathForDocument(
    const std::string& image,
    const std::filesystem::path& fromDirectory,
    const std::filesystem::path& toDirectory);
MH_API bool instantiate(Document& doc, Canvas& canvas, const ActionMap& actions, RenderSystem& rs);
// Append a UI prefab file onto an existing document and canvas. Does not clear either.
// The prefab root is placed at (canvasX, canvasY). Returns that root widget.
MH_API Widget* instantiateUiPrefab(
    Document& owner,
    Canvas& canvas,
    const std::filesystem::path& path,
    float canvasX,
    float canvasY,
    const ActionMap& actions,
    RenderSystem& rs,
    std::string& error);

// Canonicalize aliases (topleft/top-left/...) to combo tokens (tl/tr/...). Empty/unknown -> false.
MH_API bool parseAnchor(const std::string& raw, Anchor& out, std::string& error);
MH_API std::string anchorToString(Anchor a);
// none | row | column | grid, and start | center | end | stretch. Empty is the first of each.
MH_API bool parseLayout(const std::string& raw, Layout& out, std::string& error);
MH_API std::string layoutToString(Layout layout);
MH_API bool parseLayoutAlign(const std::string& raw, LayoutAlign& out, std::string& error);
MH_API std::string layoutAlignToString(LayoutAlign align);

} // namespace mh::ui
