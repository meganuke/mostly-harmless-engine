#include "MostlyHarmless/UiToggle.h"

#include "MostlyHarmless/UiAtlas.h"

#include <algorithm>

namespace mh::ui
{

namespace
{

void setStateSprite(Toggle& t, const std::string& name)
{
    if (t.atlas && !t.atlas->get(name))
    {
        t.setSpriteName(t.normalSprite());
        return;
    }
    t.setSpriteName(name);
}

} // namespace

Toggle::~Toggle()
{
    if (!group)
    {
        return;
    }
    const auto it = std::find(group->begin(), group->end(), this);
    if (it != group->end())
    {
        group->erase(it);
    }
    group = nullptr;
}

void Toggle::syncVisual()
{
    if (value)
    {
        setStateSprite(*this, onSprite.empty() ? m_normalSprite : onSprite);
        setColor(onColor);
    }
    else
    {
        setStateSprite(*this, offSprite.empty() ? m_normalSprite : offSprite);
        setColor(offColor);
    }
}

void Toggle::setValue(bool v, bool notify)
{
    if (value == v)
    {
        syncVisual();
        return;
    }
    value = v;
    if (value && group && group->size() > 1)
    {
        for (Toggle* t : *group)
        {
            if (t && t != this && t->value)
            {
                t->value = false;
                t->syncVisual();
                if (notify && t->onChanged)
                {
                    t->onChanged(false);
                }
            }
        }
    }
    syncVisual();
    if (notify && onChanged)
    {
        onChanged(value);
    }
}

void Toggle::onClick()
{
    // Exclusive group (2+): clicking an already-on toggle leaves it on.
    // A group of one (or null) behaves like a plain checkbox.
    if (group && group->size() > 1 && value)
    {
        return;
    }
    setValue(!value, true);
}

} // namespace mh::ui
