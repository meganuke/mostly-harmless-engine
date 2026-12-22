// Virtualized geometry: reading the shared buffers. Included after uVertices (float data[]),
// uLinks (uint data[]) and uInstances (uint data[]) are declared.

float virtualInstanceFloat(uint instance, uint word)
{
    return uintBitsToFloat(uInstances.data[instance * kVirtualInstanceWords + word]);
}

uint virtualInstanceWord(uint instance, uint word)
{
    return uInstances.data[instance * kVirtualInstanceWords + word];
}

mat4 virtualInstanceMatrix(uint instance, uint first)
{
    uint at = instance * kVirtualInstanceWords + first;
    return mat4(
        uintBitsToFloat(uInstances.data[at]), uintBitsToFloat(uInstances.data[at + 1u]), uintBitsToFloat(uInstances.data[at + 2u]),
        uintBitsToFloat(uInstances.data[at + 3u]), uintBitsToFloat(uInstances.data[at + 4u]), uintBitsToFloat(uInstances.data[at + 5u]),
        uintBitsToFloat(uInstances.data[at + 6u]), uintBitsToFloat(uInstances.data[at + 7u]), uintBitsToFloat(uInstances.data[at + 8u]),
        uintBitsToFloat(uInstances.data[at + 9u]), uintBitsToFloat(uInstances.data[at + 10u]), uintBitsToFloat(uInstances.data[at + 11u]),
        uintBitsToFloat(uInstances.data[at + 12u]), uintBitsToFloat(uInstances.data[at + 13u]), uintBitsToFloat(uInstances.data[at + 14u]),
        uintBitsToFloat(uInstances.data[at + 15u]));
}

// Twelve words a vertex: position, normal, uv, tangent, and a word with the bitangent's sign
// and the vertex's colour (VirtualMesh.h, packVirtualShade).
vec3 virtualPosition(uint vertex)
{
    uint at = vertex * 12u;
    return vec3(uVertices.data[at], uVertices.data[at + 1u], uVertices.data[at + 2u]);
}

// The sign of a vertex's bitangent: its last word, read as a float, is an ordinary number of
// that sign.
float virtualHanded(uint vertex)
{
    return uVertices.data[vertex * 12u + 11u] < 0.0 ? -1.0 : 1.0;
}

// A vertex's colour: ten bits a channel in that word, each the square root of the channel.
vec3 virtualColor(uint vertex)
{
    uint word = floatBitsToUint(uVertices.data[vertex * 12u + 11u]);
    vec3 root = vec3(float(word & 1023u), float((word >> 10u) & 1023u), float((word >> 20u) & 1023u)) * (1.0 / 1023.0);
    return root * root;
}

// Whether a draw takes a cluster of this material of this instance: draws is the draw's
// parameter, with kVirtualDrawOneSided or kVirtualDrawTwoSided in it when the draw is of the
// materials of one kind (virtual_types.glsl).
bool virtualDrawTakes(uint draws, uint instance, uint material)
{
    if ((draws & (kVirtualDrawOneSided | kVirtualDrawTwoSided)) == 0u)
    {
        return true;
    }
    bool twoSided = (uInstances.data[virtualInstanceWord(instance, 41u) + material] & kVirtualMaterialTwoSided) != 0u;
    return ((draws & kVirtualDrawTwoSided) != 0u) == twoSided;
}

// The three vertices of a triangle of a cluster.
uvec3 virtualTriangle(uint vertexOffset, uint triangleOffset, uint triangle)
{
    uint places = uLinks.data[triangleOffset + triangle];
    return uvec3(
        uLinks.data[vertexOffset + (places & 255u)], uLinks.data[vertexOffset + ((places >> 8u) & 255u)],
        uLinks.data[vertexOffset + ((places >> 16u) & 255u)]);
}
