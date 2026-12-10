#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Behaviour.h"
#include "MostlyHarmless/Vector3.h"

#include <cstddef>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace mh
{

class Input;
class InputMap;
class Scene;
struct Pointer;
struct Session;

enum class FieldKind
{
    Bool,
    Int,
    Float,
    String,
    Vec3,
    Enum
};

struct FieldDesc
{
    const char* name = nullptr;
    FieldKind kind = FieldKind::Float;
    float (*getFloat)(const Behaviour&) = nullptr;
    void (*setFloat)(Behaviour&, float) = nullptr;
    bool (*getBool)(const Behaviour&) = nullptr;
    void (*setBool)(Behaviour&, bool) = nullptr;
    int (*getInt)(const Behaviour&) = nullptr;
    void (*setInt)(Behaviour&, int) = nullptr;
    std::string (*getString)(const Behaviour&) = nullptr;
    void (*setString)(Behaviour&, const std::string&) = nullptr;
    vector3 (*getVec3)(const Behaviour&) = nullptr;
    void (*setVec3)(Behaviour&, const vector3&) = nullptr;
    float minValue = 0.f;
    float maxValue = 0.f;
    bool hasRange = false;
    const char* const* enumNames = nullptr;
    int enumCount = 0;
};

struct BehaviourCreateContext
{
    Input* input = nullptr;
    Scene* scene = nullptr;
    const InputMap* actions = nullptr;
    const Pointer* pointer = nullptr;
    Session* session = nullptr;
};

struct BehaviourDesc
{
    const char* typeId = nullptr;
    const char* displayName = nullptr;
    Behaviour* (*create)(const BehaviourCreateContext&) = nullptr;
    const FieldDesc* fields = nullptr;
    std::size_t fieldCount = 0;
    // Created only by BehaviourSystem::addSessionFromRegistry. Scene JSON and
    // "Add to node" must not spawn a second copy.
    bool sessionOnly = false;
};

class MH_API BehaviourRegistry
{
public:
    static BehaviourRegistry& instance();

    void registerType(BehaviourDesc desc);
    // Drops every registered type. Live behaviour objects must already be destroyed;
    // their factories and field functions belong to the module that registered them.
    void clear();
    const BehaviourDesc* find(const char* typeId) const;
    Behaviour* create(const char* typeId, const BehaviourCreateContext& ctx) const;
    std::vector<const BehaviourDesc*> listTypes() const;

    static void applyFields(Behaviour& behaviour, const BehaviourDesc& desc, const nlohmann::json& json);
    static nlohmann::json writeFields(const Behaviour& behaviour, const BehaviourDesc& desc);

private:
    BehaviourRegistry() = default;
    std::vector<BehaviourDesc> m_types;
};

} // namespace mh
