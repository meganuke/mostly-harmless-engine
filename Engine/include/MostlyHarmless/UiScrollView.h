#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/UiWidget.h"
#include "MostlyHarmless/Vector2.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mh::ui
{

struct Document;

// Pure raycast scroll surface. Empty onFill - SoftClip stays fixed;
// drag moves listed content widgets via setPosition (base + scroll). Prefer one content
// parent id (its subtree follows); multi-id flat siblings still work.
// Prefer Anchor::None on content. Drag on Button/Slider steals capture; backdrop works.
class MH_API ScrollView : public Widget
{
public:
    enum class Movement : std::uint8_t
    {
        Vertical = 0,
        Horizontal,
        Both
    };

    Movement movement = Movement::Vertical;
    std::vector<std::string> contentNames;
    bool restrictWithin = true;
    vector2 scroll{};

    ScrollView() { raycastTarget = true; }

    void setMovement(Movement m);
    void setRestrictWithin(bool v);
    // Marks need rebind; call bind() after (e.g. end of instantiate).
    void setContentNames(std::vector<std::string> names);

    // Resolve contentNames via parallel doc.widgets[i].id <-> doc.runtimeWidgets[i].
    // Captures base poses at current positions (call after applyAnchors).
    void bind(const Document& doc);

    void onFill(Geometry& /*g*/) override {}
    void onDrag(float dx, float dy) override;
    void noteContentPose(Widget* moved) override;

private:
    struct Bound
    {
        Widget* widget = nullptr;
        float baseX = 0.f;
        float baseY = 0.f;
    };
    std::vector<Bound> m_bound;
    bool m_needRebind = true;
    bool m_warnedNoSoftClip = false;

    void clampScroll();
    void applyToContent();
};

} // namespace mh::ui
