#include "Behaviours/SelfRotate.h"

#include "MostlyHarmless/Node.h"

void SelfRotate::setDegreesPerSecond(float degrees)
{
    m_degreesPerSecond = degrees;
}

void SelfRotate::onUpdate(float dt)
{
    if (!alive() || !m_node)
    {
        return;
    }
    m_node->rotateY(m_degreesPerSecond * dt);
}
