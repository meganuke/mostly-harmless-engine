#include "Behaviours/DevCommands.h"

#include "MostlyHarmless/InputMap.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/SceneManager.h"
#include "MostlyHarmless/Session.h"

DevCommands::DevCommands(mh::Session& session)
    : m_session(session)
{
}

void DevCommands::onUpdate(float /*dt*/)
{
    mh::InputMap* actions = m_session.actions;
    if (!actions)
    {
        return;
    }

    if (mh::SceneManager* scenes = m_session.scenes)
    {
        if (actions->pressed("debugSceneReload"))
        {
            mh::logInfo("F11 loadScene(scene.json, Single)");
            if (scenes->loadScene("scene.json", mh::LoadMode::Single))
            {
                if (m_session.afterSceneLoad)
                {
                    m_session.afterSceneLoad();
                }
                mh::logInfo("Reloaded scene.json");
            }
        }
    }
}
