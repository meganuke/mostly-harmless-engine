#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/EventBus.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace mh
{

class RenderSystem;
class Scene;
class BehaviourSystem;

class MH_API Node
{
public:
    Node();
    ~Node();

    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    // Takes ownership only on success; on reject the caller's unique_ptr stays valid.
    Node* addChild(std::unique_ptr<Node>&& child);
    std::unique_ptr<Node> removeChild(Node* child);
    // Puts a child at another place among its siblings; an index past the end is the last.
    void moveChild(Node* child, std::size_t index);

    void setName(std::string name) { m_name = std::move(name); }
    const std::string& name() const { return m_name; }
    Node* find(const std::string& name);
    const Node* find(const std::string& name) const;

    Node* parent() const { return m_parent; }
    const std::vector<std::unique_ptr<Node>>& children() const { return m_children; }

    NodeObject* attach(std::unique_ptr<NodeObject> object);
    std::unique_ptr<NodeObject> detach(NodeObject* object);
    const std::vector<std::unique_ptr<NodeObject>>& objects() const { return m_objects; }

    void setPosition(const vector3& position);
    const vector3& position() const { return m_position; }
    void translate(const vector3& delta);

    void setRotation(const quaternion& rotation);
    const quaternion& rotation() const { return m_rotation; }
    void setEulerDegrees(const vector3& eulerYXZ);
    vector3 eulerDegrees() const { return m_rotation.toEulerYXZ(); }
    void rotateX(float degrees);
    void rotateY(float degrees);
    void rotateZ(float degrees);
    void rotateLocal(const vector3& axis, float degrees);
    void rotateWorld(const vector3& axis, float degrees);

    void setScale(const vector3& scale);
    const vector3& scale() const { return m_scale; }

    // Self flag. Descendants of an inactive node are out of the world too.
    void setActive(bool active);
    bool active() const { return m_active; }
    bool activeInHierarchy() const;
    std::uint32_t generation() const { return m_generation; }

    const Matrix4& localMatrix() const;
    const Matrix4& worldMatrix() const;
    // Changes every time the world matrix is recomputed (this node or an ancestor moved,
    // rescaled or was reparented). Equal values mean the world pose did not change.
    std::uint64_t worldRevision() const
    {
        worldMatrix();
        return m_worldRevision;
    }

    void submit(RenderSystem& renderSystem);

    EventBus& local() { return m_local; }
    const EventBus& local() const { return m_local; }

    Scene* scene() const { return m_scene; }
    void setScene(Scene* scene);

    // Opaque behaviour JSON entries for types not registered in this process.
    const std::vector<nlohmann::json>& unknownBehaviours() const { return m_unknownBehaviours; }
    void setUnknownBehaviours(std::vector<nlohmann::json> payloads) { m_unknownBehaviours = std::move(payloads); }
    void addUnknownBehaviour(nlohmann::json payload) { m_unknownBehaviours.push_back(std::move(payload)); }
    void clearUnknownBehaviours() { m_unknownBehaviours.clear(); }
    bool removeUnknownBehaviourAt(std::size_t index);

    // The prefab of the project this node is a linked instance of, by id; "" for a node of
    // its own. A scene file keeps a linked node as that id, its name, its place, whether it
    // is active, and what else differs from the prefab ("overrides"); loading builds it from
    // the prefab as its file is then (Scene::expandPrefabLinks). Setting the id links a node
    // that is already there: what it holds that the prefab does not becomes its overrides.
    const std::string& prefabLink() const { return m_prefabLink; }
    void setPrefabLink(std::string id) { m_prefabLink = std::move(id); }
    // A linked node as a scene file brought it, before the scene builds it from its prefab:
    // empty, with the differences it is to be given. It stays so when its prefab is missing,
    // and is saved as it was read.
    bool prefabPending() const { return m_prefabPending; }
    const nlohmann::json& prefabOverrides() const { return m_prefabOverrides; }
    void setPrefabPending(bool pending, nlohmann::json overrides = nlohmann::json())
    {
        m_prefabPending = pending;
        m_prefabOverrides = std::move(overrides);
    }

private:
    void markLocalDirty();
    void markWorldDirty();

    std::string m_name;
    bool m_active = true;
    std::uint32_t m_generation = 0;
    vector3 m_position;
    quaternion m_rotation;
    vector3 m_scale{1.f, 1.f, 1.f};

    mutable Matrix4 m_localMatrix = Matrix4::identity();
    mutable Matrix4 m_worldMatrix = Matrix4::identity();
    mutable bool m_localDirty = true;
    mutable bool m_worldDirty = true;
    mutable std::uint64_t m_worldRevision = 0;

    Node* m_parent = nullptr;
    std::vector<std::unique_ptr<Node>> m_children;
    std::vector<std::unique_ptr<NodeObject>> m_objects;
    EventBus m_local;
    Scene* m_scene = nullptr;
    std::vector<nlohmann::json> m_unknownBehaviours;
    std::string m_prefabLink;
    nlohmann::json m_prefabOverrides;
    bool m_prefabPending = false;
};

} // namespace mh
