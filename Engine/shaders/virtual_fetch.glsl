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

// Twelve floats a vertex: position, normal, uv, tangent with the bitangent's sign.
vec3 virtualPosition(uint vertex)
{
    uint at = vertex * 12u;
    return vec3(uVertices.data[at], uVertices.data[at + 1u], uVertices.data[at + 2u]);
}

// The three vertices of a triangle of a cluster.
uvec3 virtualTriangle(uint vertexOffset, uint triangleOffset, uint triangle)
{
    uint places = uLinks.data[triangleOffset + triangle];
    return uvec3(
        uLinks.data[vertexOffset + (places & 255u)], uLinks.data[vertexOffset + ((places >> 8u) & 255u)],
        uLinks.data[vertexOffset + ((places >> 16u) & 255u)]);
}
