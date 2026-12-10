#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/UiSprite.h"
#include "MostlyHarmless/Vector3.h"

#include <functional>
#include <string>
#include <vector>

namespace mh::ui
{

// Boolean toggle. Optional exclusive group (size>1): turning one on turns siblings off.
// A group of one acts like a plain checkbox (can turn off).
// Optional onSprite/offSprite; empty keeps the cached normal sprite and uses colors only.
class MH_API Toggle : public SpriteWidget
{
public:
    bool value = false;
    std::vector<Toggle*>* group = nullptr; // optional exclusive set (includes this)
    vector3 offColor{0.45f, 0.45f, 0.5f};
    vector3 onColor{0.35f, 0.75f, 0.45f};
    std::string onSprite;
    std::string offSprite;
    std::function<void(bool)> onChanged;

    ~Toggle() override;

    void setNormalSprite(std::string name) { m_normalSprite = std::move(name); }
    const std::string& normalSprite() const { return m_normalSprite; }

    void setValue(bool v, bool notify = true);
    void onClick() override;
    bool acceptsNavigation() const override { return true; }
    void syncVisual();

private:
    std::string m_normalSprite;
};

} // namespace mh::ui
