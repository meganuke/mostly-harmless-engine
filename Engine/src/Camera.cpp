#include "MostlyHarmless/Camera.h"

#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Quaternion.h"

namespace mh
{

DepthOfFieldSettings Camera::focusedDepthOfField() const
{
    const Node* top = node();
    if (!top)
    {
        return m_depthOfField;
    }
    while (top->parent())
    {
        top = top->parent();
    }
    return focusedDepthOfField(*top);
}

DepthOfFieldSettings Camera::focusedDepthOfField(const Node& root) const
{
    DepthOfFieldSettings settings = m_depthOfField;
    const Node* self = node();
    if (m_focusNode.empty() || !self)
    {
        return settings;
    }
    // A path names the node from the root down; a plain name is the first node of that name.
    const Node* target = nullptr;
    if (m_focusNode.find('/') != std::string::npos)
    {
        target = &root;
        std::size_t from = 0;
        bool first = true;
        while (target && from <= m_focusNode.size())
        {
            const std::size_t slash = m_focusNode.find('/', from);
            const std::string part = m_focusNode.substr(from, slash == std::string::npos ? std::string::npos : slash - from);
            from = slash == std::string::npos ? m_focusNode.size() + 1 : slash + 1;
            if (part.empty() || (first && part == root.name()))
            {
                first = false;
                continue;
            }
            first = false;
            const Node* next = nullptr;
            for (const auto& child : target->children())
            {
                if (child && child->name() == part)
                {
                    next = child.get();
                    break;
                }
            }
            target = next;
        }
    }
    else
    {
        target = root.find(m_focusNode);
    }
    if (!target)
    {
        return settings;
    }
    const Matrix4& mine = self->worldMatrix();
    const Matrix4& theirs = target->worldMatrix();
    const vector3 eye{mine.m[12], mine.m[13], mine.m[14]};
    const vector3 there{theirs.m[12], theirs.m[13], theirs.m[14]};
    // The camera looks down its own -Z.
    vector3 forward{-mine.m[8], -mine.m[9], -mine.m[10]};
    if (forward.lengthSquared() <= 0.f)
    {
        return settings;
    }
    forward = forward.normalized();
    // Behind the camera there is nothing to focus on: the nearest it gets is the lens.
    const float along = dot(there - eye, forward);
    settings.focusDistance = along > 0.f ? along : 0.f;
    return settings;
}

void Camera::setPerspective(float fovYDegrees, float aspect, float zNear, float zFar)
{
    m_fovY = fovYDegrees;
    m_aspect = aspect;
    m_near = zNear;
    m_far = zFar;
}

void Camera::setAspect(float aspect)
{
    m_aspect = aspect;
}

void Camera::lookAt(const vector3& target, const vector3& up)
{
    Node* n = node();
    if (!n)
    {
        return;
    }
    const vector3 eye = worldPosition();
    vector3 to = target - eye;
    if (to.lengthSquared() < 1.0e-12f)
    {
        return;
    }
    vector3 upDir = up;
    if (upDir.lengthSquared() < 1.0e-12f)
    {
        upDir = {0.f, 1.f, 0.f};
    }
    const Matrix4 view = Matrix4::lookAt(eye, target, upDir);
    Matrix4 world = view.inverse();
    if (n->parent())
    {
        world = n->parent()->worldMatrix().inverse() * world;
    }

    Matrix4 rotation = Matrix4::identity();
    rotation.m[0] = world.m[0];
    rotation.m[1] = world.m[1];
    rotation.m[2] = world.m[2];
    rotation.m[4] = world.m[4];
    rotation.m[5] = world.m[5];
    rotation.m[6] = world.m[6];
    rotation.m[8] = world.m[8];
    rotation.m[9] = world.m[9];
    rotation.m[10] = world.m[10];
    n->setRotation(quaternion::fromMatrix(rotation));
}

vector3 Camera::worldPosition() const
{
    if (const Node* n = node())
    {
        const Matrix4 world = n->worldMatrix();
        return {world.m[12], world.m[13], world.m[14]};
    }
    return {};
}

Matrix4 Camera::viewMatrix() const
{
    if (const Node* n = node())
    {
        return n->worldMatrix().inverse();
    }
    return Matrix4::identity();
}

Matrix4 Camera::projectionMatrix() const
{
    if (m_orthographic)
    {
        float halfHeight = m_orthoSize;
        if (m_pixelsPerUnit >= 1.f && m_viewportHeight > 0)
        {
            halfHeight = static_cast<float>(m_viewportHeight) /
                         (2.f * m_pixelsPerUnit * static_cast<float>(m_integerZoom));
        }
        const float halfWidth = halfHeight * (m_aspect > 0.f ? m_aspect : 1.f);
        return Matrix4::orthoReversed(-halfWidth, halfWidth, -halfHeight, halfHeight, m_near, m_far);
    }
    return Matrix4::perspectiveReversed(m_fovY, m_aspect, m_near, m_far);
}

} // namespace mh
