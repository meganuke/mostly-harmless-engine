// Per-instance matrices for the Vulkan geometry, depth pre-pass and shadow vertex
// shaders. They arrive on vertex binding 2 at instance rate (InstanceRecord).
// A single draw uses instance 0 and keeps the two push-constant matrices as they
// are. A batch starts at instance 1 or later.
//
// Camera passes: the batch takes its clip matrix from aInstanceMvp, which the CPU
// computed exactly as it computes a single draw's. Multiplying the view-projection
// by the world matrix here gives the same matrix to within a bit, and that bit is
// enough to fail the depth test of every pass that draws the mesh again over its
// own depth: the highlight and dissolve-edge overlays, motion vectors, the outline
// mask.
//
// Shadow passes: the push constants hold the light's matrices without the object,
// and each is multiplied by this instance's world matrix. Nothing is drawn over a
// shadow map, so the last bit does not matter there.

layout(location = 8) in mat4 aInstanceWorld;
layout(location = 12) in mat4 aInstanceMvp;

// The depth pre-pass and the base pass draw the same batch with different shaders and the
// base pass tests depth for equality, so both must produce the same position bit for bit.
invariant gl_Position;

// Camera passes.
mat4 mhInstanceMvp(mat4 pushMvp)
{
    return gl_InstanceIndex == 0 ? pushMvp : aInstanceMvp;
}

// Shadow passes: pushMvp is the light's view-projection.
mat4 mhInstanceLightMvp(mat4 pushMvp)
{
    return gl_InstanceIndex == 0 ? pushMvp : pushMvp * aInstanceWorld;
}

// The push constant is the identity for a camera batch, and the light view for a
// shadow batch.
mat4 mhInstanceModel(mat4 pushModel)
{
    return gl_InstanceIndex == 0 ? pushModel : pushModel * aInstanceWorld;
}
