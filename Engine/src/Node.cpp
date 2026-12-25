#include "MostlyHarmless/Node.h"

#include "MostlyHarmless/BehaviourSystem.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Scene.h"

#include <algorithm>

namespace mh
{

Node::Node()
{
    static std::uint32_t s_nextGeneration = 1;
    m_generation = s_nextGeneration++;
}

Node::~Node()
{
    if (m_scene)
    {
        // Drop behaviours before child parent pointers are cleared, so onDestroy
        // still sees this subtree's world pose. removeChild nulls the top parent
        // earlier; Scene::destroyNode removes behaviours before that.
        if (BehaviourSystem* behaviours = m_scene->behaviourSystem())
        {
            behaviours->removeForSubtree(this);
        }
        m_scene->forgetNode(this);
    }
    m_local.clear();
    for (auto& object : m_objects)
    {
        if (object)
        {
            object->setNode(nullptr);
        }
    }
    for (auto& child : m_children)
    {
        if (child)
        {
            child->m_parent = nullptr;
        }
    }
}

Node* Node::find(const std::string& name)
{
    if (m_name == name)
    {
        return this;
    }
    for (const auto& child : m_children)
    {
        if (child)
        {
            if (Node* found = child->find(name))
            {
                return found;
            }
        }
    }
    return nullptr;
}

const Node* Node::find(const std::string& name) const
{
    if (m_name == name)
    {
        return this;
    }
    for (const auto& child : m_children)
    {
        if (child)
        {
            if (const Node* found = child->find(name))
            {
                return found;
            }
        }
    }
    return nullptr;
}

Node* Node::addChild(std::unique_ptr<Node>&& child)
{
    if (!child || child.get() == this || child->m_parent)
    {
        return nullptr;
    }
    // Reject parenting a node under its own descendant. That cycle makes worldMatrix recurse forever.
    for (const Node* ancestor = this; ancestor; ancestor = ancestor->m_parent)
    {
        if (ancestor == child.get())
        {
            return nullptr;
        }
    }

    Node* raw = child.get();
    raw->m_parent = this;
    raw->setScene(m_scene);
    raw->markWorldDirty();
    m_children.push_back(std::move(child));
    if (m_scene)
    {
        m_scene->noteStructureChanged();
    }
    return raw;
}

void Node::moveChild(Node* child, std::size_t index)
{
    auto it = std::find_if(m_children.begin(), m_children.end(), [child](const std::unique_ptr<Node>& node) {
        return node.get() == child;
    });
    if (it == m_children.end())
    {
        return;
    }
    std::unique_ptr<Node> owned = std::move(*it);
    m_children.erase(it);
    index = std::min(index, m_children.size());
    m_children.insert(m_children.begin() + static_cast<std::ptrdiff_t>(index), std::move(owned));
    if (m_scene)
    {
        m_scene->noteStructureChanged();
    }
}

std::unique_ptr<Node> Node::removeChild(Node* child)
{
    auto it = std::find_if(m_children.begin(), m_children.end(), [child](const std::unique_ptr<Node>& node) {
        return node.get() == child;
    });
    if (it == m_children.end())
    {
        return nullptr;
    }

    (*it)->m_parent = nullptr;
    std::unique_ptr<Node> owned = std::move(*it);
    owned->markWorldDirty();
    m_children.erase(it);
    if (m_scene)
    {
        m_scene->noteObjectsRemoved();
    }
    return owned;
}

NodeObject* Node::attach(std::unique_ptr<NodeObject> object)
{
    if (!object || object->node())
    {
        return nullptr;
    }

    NodeObject* raw = object.get();
    raw->setNode(this);
    m_objects.push_back(std::move(object));
    if (m_scene)
    {
        m_scene->noteStructureChanged();
    }
    return raw;
}

std::unique_ptr<NodeObject> Node::detach(NodeObject* object)
{
    auto it = std::find_if(m_objects.begin(), m_objects.end(), [object](const std::unique_ptr<NodeObject>& candidate) {
        return candidate.get() == object;
    });
    if (it == m_objects.end())
    {
        return nullptr;
    }

    if (m_scene)
    {
        m_scene->forgetObject(object);
    }
    (*it)->setNode(nullptr);
    std::unique_ptr<NodeObject> owned = std::move(*it);
    m_objects.erase(it);
    if (m_scene)
    {
        m_scene->noteObjectsRemoved();
    }
    return owned;
}

void Node::setPosition(const vector3& position)
{
    m_position = position;
    markLocalDirty();
}

void Node::translate(const vector3& delta)
{
    m_position += delta;
    markLocalDirty();
}

void Node::setRotation(const quaternion& rotation)
{
    m_rotation = rotation.normalized();
    markLocalDirty();
}

void Node::setEulerDegrees(const vector3& eulerYXZ)
{
    m_rotation = quaternion::fromEulerYXZ(eulerYXZ);
    markLocalDirty();
}

void Node::setScale(const vector3& scale)
{
    m_scale = scale;
    markLocalDirty();
}

void Node::rotateX(float degrees)
{
    rotateWorld({1.f, 0.f, 0.f}, degrees);
}

void Node::rotateY(float degrees)
{
    rotateWorld({0.f, 1.f, 0.f}, degrees);
}

void Node::rotateZ(float degrees)
{
    rotateWorld({0.f, 0.f, 1.f}, degrees);
}

void Node::rotateLocal(const vector3& axis, float degrees)
{
    m_rotation = (m_rotation * quaternion::fromAxisAngle(axis, degrees)).normalized();
    markLocalDirty();
}

void Node::rotateWorld(const vector3& axis, float degrees)
{
    m_rotation = (quaternion::fromAxisAngle(axis, degrees) * m_rotation).normalized();
    markLocalDirty();
}

void Node::markLocalDirty()
{
    m_localDirty = true;
    markWorldDirty();
}

void Node::markWorldDirty()
{
    if (m_worldDirty)
    {
        return;
    }
    m_worldDirty = true;
    for (const auto& child : m_children)
    {
        if (child)
        {
            child->markWorldDirty();
        }
    }
}

const Matrix4& Node::localMatrix() const
{
    if (m_localDirty)
    {
        m_localMatrix = Matrix4::translation(m_position) *
                        m_rotation.toMatrix() *
                        Matrix4::scale(m_scale);
        m_localDirty = false;
    }
    return m_localMatrix;
}

const Matrix4& Node::worldMatrix() const
{
    if (m_worldDirty)
    {
        if (m_parent)
        {
            m_worldMatrix = m_parent->worldMatrix() * localMatrix();
        }
        else
        {
            m_worldMatrix = localMatrix();
        }
        m_worldDirty = false;
        ++m_worldRevision;
    }
    return m_worldMatrix;
}

void Node::setActive(bool active)
{
    if (m_active == active)
    {
        return;
    }
    m_active = active;
    if (m_scene)
    {
        m_scene->noteStructureChanged();
        m_scene->syncSubtreeActivity(this);
    }
}

bool Node::activeInHierarchy() const
{
    for (const Node* current = this; current; current = current->m_parent)
    {
        if (!current->m_active)
        {
            return false;
        }
    }
    return true;
}

void Node::submit(RenderSystem& renderSystem)
{
    if (!m_active)
    {
        return;
    }
    const Matrix4& world = worldMatrix();
    for (const auto& object : m_objects)
    {
        if (GameObject* gameObject = object ? object->asGameObject() : nullptr)
        {
            gameObject->submit(renderSystem, world);
        }
    }
    for (const auto& child : m_children)
    {
        if (child)
        {
            child->submit(renderSystem);
        }
    }
}


void Node::setScene(Scene* scene)
{
    if (m_scene == scene)
    {
        for (auto& child : m_children)
        {
            if (child)
            {
                child->setScene(scene);
            }
        }
        return;
    }
    if (m_scene)
    {
        m_scene->forgetNode(this);
    }
    m_scene = scene;
    if (m_scene)
    {
        m_scene->rememberNode(this);
    }
    for (auto& child : m_children)
    {
        if (child)
        {
            child->setScene(scene);
        }
    }
}

bool Node::removeUnknownBehaviourAt(std::size_t index)
{
    if (index >= m_unknownBehaviours.size())
    {
        return false;
    }
    m_unknownBehaviours.erase(m_unknownBehaviours.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

} // namespace mh
