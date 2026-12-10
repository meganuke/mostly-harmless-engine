#include "MostlyHarmless/Decal.h"

#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Texture.h"

namespace mh
{

int mhPrepareDecalDraw(
    const Mesh* mesh,
    const Material* material,
    const void* effectObject,
    Aabb* localOut,
    vector3* colorOut,
    Texture** albedoOut,
    Texture** normalOut)
{
    if (!mesh || !material)
    {
        return 0;
    }
    const auto* object = static_cast<const GameObject*>(effectObject);
    const bool meshDecal = object && object->decal();
    if (!meshDecal && !isDecalShader(material->shader().c_str()))
    {
        return 0;
    }
    const Aabb local = mesh->bounds();
    Matrix4 toWorld;
    Matrix4 inv;
    if (!decalToWorld(Matrix4::identity(), local, toWorld, inv))
    {
        return 2;
    }
    if (localOut)
    {
        *localOut = local;
    }
    if (colorOut)
    {
        *colorOut = material->albedoColor();
    }
    if (albedoOut)
    {
        *albedoOut = material->albedo();
    }
    if (normalOut)
    {
        *normalOut = material->normal();
    }
    return 1;
}

} // namespace mh
