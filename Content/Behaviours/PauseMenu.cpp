#include "Behaviours/PauseMenu.h"

#include "MostlyHarmless/Input.h"
#include "MostlyHarmless/InputMap.h"
#include "MostlyHarmless/InputRouter.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/SceneManager.h"
#include "MostlyHarmless/Session.h"
#include "MostlyHarmless/UiWidget.h"

namespace
{

bool documentHolds(mh::Scene& world, const mh::ui::Widget* widget)
{
    if (!widget)
    {
        return false;
    }
    for (const auto& owned : world.uiDocument().runtimeWidgets)
    {
        if (owned.get() == widget)
        {
            return true;
        }
    }
    return false;
}

bool sceneLoaded(const mh::Session& session, const mh::Scene* scene)
{
    if (!scene || !session.scenes)
    {
        return false;
    }
    for (const mh::WorldEntry& entry : session.scenes->worlds())
    {
        if (entry.scene == scene)
        {
            return true;
        }
    }
    return false;
}

void routeView(mh::Session& session, mh::Scene& world)
{
    if (!session.router)
    {
        return;
    }
    // Slots still point at canvases that are alive. A destroyed canvas already
    // dropped its slot, so this does not touch a freed address.
    session.router->clear();
    session.router->add(&world.uiCanvas(), []() { return true; });
}

} // namespace

PauseMenu::PauseMenu(mh::Session& session)
    : m_session(session)
{
}

void PauseMenu::bindPauseActions(mh::ui::ActionMap& actions)
{
    actions.bind("resume", [this]() { setOpen(false); });
    actions.bind("quit", [this]() {
        mh::logInfo("Quit from pause menu");
        m_session.quitRequested = true;
    });
}

void PauseMenu::onStart()
{
    mh::Scene* primary = m_session.scenes ? &m_session.scenes->primary() : nullptr;
    mh::ui::ActionMap& actions = primary ? primary->uiActions() : m_actions;
    if (m_session.scenes)
    {
        m_session.scenes->setUiActions(&actions);
    }
    bindPauseActions(actions);
    ensureAttached();
}

void PauseMenu::setTreeVisible(bool visible)
{
    for (mh::ui::Widget* widget : m_widgets)
    {
        if (widget)
        {
            widget->visible = visible;
        }
    }
}

void PauseMenu::ensureAttached()
{
    if (!m_session.scenes)
    {
        return;
    }
    mh::Scene& world = m_session.scenes->viewScene();
    routeView(m_session, world);
    auto& runtime = world.uiDocument().runtimeWidgets;
    bool live = !m_widgets.empty();
    if (live)
    {
        for (mh::ui::Widget* widget : m_widgets)
        {
            if (!documentHolds(world, widget))
            {
                live = false;
                break;
            }
        }
    }
    if (live)
    {
        m_attached = &world;
        return;
    }
    // These pointers are not all in this document. A matching address can be a
    // widget the allocator reused, so this document is left alone. Widgets that
    // are still in another loaded scene are the ones this menu created.
    if (m_attached && m_attached != &world && sceneLoaded(m_session, m_attached))
    {
        for (mh::ui::Widget* widget : m_widgets)
        {
            if (documentHolds(*m_attached, widget))
            {
                m_attached->destroy(widget);
            }
        }
        m_attached->uiCanvas().modal = false;
    }
    m_widgets.clear();
    m_attached = nullptr;
    if (m_missingLogged)
    {
        return;
    }
    bindPauseActions(world.uiActions());
    const std::size_t before = runtime.size();
    world.instantiate("pause", nullptr, {0.f, 0.f}, false);
    for (std::size_t i = before; i < runtime.size(); ++i)
    {
        if (!runtime[i])
        {
            continue;
        }
        runtime[i]->visible = m_open;
        m_widgets.push_back(runtime[i].get());
    }
    m_ready = !m_widgets.empty();
    m_attached = m_ready ? &world : nullptr;
    world.uiCanvas().modal = m_open && m_ready;
    if (!m_ready && !m_missingLogged)
    {
        m_missingLogged = true;
        mh::logError("Pause menu: prefab 'pause' was not instantiated");
    }
}

void PauseMenu::onUpdate(float /*dt*/)
{
    ensureAttached();
    if (!m_session.actions || !m_session.actions->pressed("pause"))
    {
        return;
    }
    setOpen(!m_open);
}

void PauseMenu::setOpen(bool open)
{
    if (m_open == open)
    {
        return;
    }
    m_open = open;
    m_session.paused = open;
    mh::ui::Canvas* canvas = nullptr;
    if (m_session.scenes)
    {
        canvas = &m_session.scenes->viewScene().uiCanvas();
        canvas->modal = open;
    }
    setTreeVisible(open);

    if (m_session.onPauseChanged)
    {
        m_session.onPauseChanged(open);
    }

    if (canvas)
    {
        // The panel keeps the last draw list until rebuild. Hiding widgets does not
        // drop them: geometry updates skip invisible widgets, so Resume left the menu
        // on screen while gameplay input already resumed.
        canvas->panel().markRebuild();
        if (open)
        {
            canvas->blur();
            mh::logInfo("Pause menu open from pause.json (Resume / Quit). Esc or P to resume.");
        }
        else
        {
            canvas->cancelPointer();
            mh::logInfo("Resumed");
        }
        if (m_session.device)
        {
            canvas->syncPointerButtons(*m_session.device);
        }
    }
}

void PauseMenu::onDestroy()
{
    if (m_session.router)
    {
        m_session.router->clear();
    }
    m_session.pauseCanvas = nullptr;
    if (m_attached && sceneLoaded(m_session, m_attached))
    {
        for (mh::ui::Widget* widget : m_widgets)
        {
            if (documentHolds(*m_attached, widget))
            {
                m_attached->destroy(widget);
            }
        }
        m_attached->flushDestroyed();
    }
    if (m_session.scenes)
    {
        m_session.scenes->setUiActions(nullptr);
    }
    m_widgets.clear();
    m_attached = nullptr;
    m_ready = false;
}
