#pragma once

#include "MostlyHarmless/Behaviour.h"

namespace mh
{
struct Session;
}

// Session behaviour for the F11 scene reload key in input.json.
class DevCommands : public mh::Behaviour
{
public:
    explicit DevCommands(mh::Session& session);

    void onUpdate(float dt) override;
    bool tickWhilePaused() const override { return true; }

private:
    mh::Session& m_session;
};
