#pragma once

#include "MostlyHarmless/Behaviour.h"
#include "MostlyHarmless/Ui.h"

#include <vector>

namespace mh
{
class Scene;
struct Session;
}

// Session behaviour. Owns the pause document and toggles it from the "pause" action.
class PauseMenu : public mh::Behaviour
{
public:
    explicit PauseMenu(mh::Session& session);

    void onStart() override;
    void onUpdate(float dt) override;
    void onDestroy() override;
    bool tickWhilePaused() const override { return true; }

    bool open() const { return m_open; }

private:
    void setOpen(bool open);
    void setTreeVisible(bool visible);
    void ensureAttached();
    void bindPauseActions(mh::ui::ActionMap& actions);

    mh::Session& m_session;
    mh::ui::ActionMap m_actions;
    std::vector<mh::ui::Widget*> m_widgets;
    // Scene whose document received the last instantiate. Null after a drop.
    mh::Scene* m_attached = nullptr;
    bool m_open = false;
    bool m_ready = false;
    bool m_missingLogged = false;
};
