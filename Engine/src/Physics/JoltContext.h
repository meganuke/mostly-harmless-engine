#pragma once

namespace mh::physics
{

class JoltDebugRenderer;

class JoltContext
{
public:
    static void acquire();
    static void release();
    // One renderer for the process. Jolt asserts if a second DebugRenderer is constructed.
    static JoltDebugRenderer& debugRenderer();
};

} // namespace mh::physics
