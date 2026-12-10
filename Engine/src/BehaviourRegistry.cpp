#include "MostlyHarmless/BehaviourRegistry.h"

#include "MostlyHarmless/Log.h"

#include <cstring>

namespace mh
{
namespace
{

const BehaviourDesc* findDesc(const std::vector<BehaviourDesc>& types, const char* typeId)
{
    if (!typeId || !typeId[0])
    {
        return nullptr;
    }
    for (const auto& desc : types)
    {
        if (desc.typeId && std::strcmp(desc.typeId, typeId) == 0)
        {
            return &desc;
        }
    }
    return nullptr;
}

} // namespace

BehaviourRegistry& BehaviourRegistry::instance()
{
    static BehaviourRegistry registry;
    return registry;
}

void BehaviourRegistry::registerType(BehaviourDesc desc)
{
    if (!desc.typeId || !desc.typeId[0] || !desc.create)
    {
        logError("BehaviourRegistry::registerType: typeId and create are required");
        return;
    }
    if (findDesc(m_types, desc.typeId))
    {
        logError("BehaviourRegistry::registerType: duplicate type '%s'", desc.typeId);
        return;
    }
    if (!desc.displayName || !desc.displayName[0])
    {
        desc.displayName = desc.typeId;
    }
    m_types.push_back(desc);
}

void BehaviourRegistry::clear()
{
    m_types.clear();
}

const BehaviourDesc* BehaviourRegistry::find(const char* typeId) const
{
    return findDesc(m_types, typeId);
}

Behaviour* BehaviourRegistry::create(const char* typeId, const BehaviourCreateContext& ctx) const
{
    const BehaviourDesc* desc = find(typeId);
    if (!desc || !desc->create)
    {
        return nullptr;
    }
    return desc->create(ctx);
}

std::vector<const BehaviourDesc*> BehaviourRegistry::listTypes() const
{
    std::vector<const BehaviourDesc*> out;
    out.reserve(m_types.size());
    for (const auto& desc : m_types)
    {
        out.push_back(&desc);
    }
    return out;
}

void BehaviourRegistry::applyFields(Behaviour& behaviour, const BehaviourDesc& desc, const nlohmann::json& json)
{
    if (!desc.fields || desc.fieldCount == 0)
    {
        return;
    }
    for (std::size_t i = 0; i < desc.fieldCount; ++i)
    {
        const FieldDesc& field = desc.fields[i];
        if (!field.name || !json.contains(field.name))
        {
            continue;
        }
        const nlohmann::json& value = json[field.name];
        switch (field.kind)
        {
        case FieldKind::Bool:
            if (field.setBool && value.is_boolean())
            {
                field.setBool(behaviour, value.get<bool>());
            }
            break;
        case FieldKind::Int:
        case FieldKind::Enum:
            if (field.setInt && value.is_number_integer())
            {
                int v = value.get<int>();
                if (field.hasRange)
                {
                    const int lo = static_cast<int>(field.minValue);
                    const int hi = static_cast<int>(field.maxValue);
                    if (v < lo)
                    {
                        v = lo;
                    }
                    if (v > hi)
                    {
                        v = hi;
                    }
                }
                field.setInt(behaviour, v);
            }
            break;
        case FieldKind::Float:
            if (field.setFloat && value.is_number())
            {
                float v = value.get<float>();
                if (field.hasRange)
                {
                    if (v < field.minValue)
                    {
                        v = field.minValue;
                    }
                    if (v > field.maxValue)
                    {
                        v = field.maxValue;
                    }
                }
                field.setFloat(behaviour, v);
            }
            break;
        case FieldKind::String:
            if (field.setString && value.is_string())
            {
                field.setString(behaviour, value.get<std::string>());
            }
            break;
        case FieldKind::Vec3:
            if (field.setVec3 && value.is_array() && value.size() >= 3 && value[0].is_number()
                && value[1].is_number() && value[2].is_number())
            {
                field.setVec3(
                    behaviour,
                    vector3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()});
            }
            break;
        }
    }
}

nlohmann::json BehaviourRegistry::writeFields(const Behaviour& behaviour, const BehaviourDesc& desc)
{
    nlohmann::json json = nlohmann::json::object();
    if (!desc.fields)
    {
        return json;
    }
    for (std::size_t i = 0; i < desc.fieldCount; ++i)
    {
        const FieldDesc& field = desc.fields[i];
        if (!field.name)
        {
            continue;
        }
        switch (field.kind)
        {
        case FieldKind::Bool:
            if (field.getBool)
            {
                json[field.name] = field.getBool(behaviour);
            }
            break;
        case FieldKind::Int:
        case FieldKind::Enum:
            if (field.getInt)
            {
                json[field.name] = field.getInt(behaviour);
            }
            break;
        case FieldKind::Float:
            if (field.getFloat)
            {
                json[field.name] = field.getFloat(behaviour);
            }
            break;
        case FieldKind::String:
            if (field.getString)
            {
                json[field.name] = field.getString(behaviour);
            }
            break;
        case FieldKind::Vec3:
            if (field.getVec3)
            {
                const vector3 v = field.getVec3(behaviour);
                json[field.name] = nlohmann::json::array({v.x, v.y, v.z});
            }
            break;
        }
    }
    return json;
}

} // namespace mh
