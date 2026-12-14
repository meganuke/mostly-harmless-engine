#pragma once

#include "MostlyHarmless/Vector3.h"

#include <vector>

namespace mh
{

class Node;
class PhysicsWorld;

// What a simulation on the GPU knows of the scene's colliders (Swarm, LiquidVolume): the
// ground as a height for each cell of a map of its box, and what moves in it as capsules.

// A character, or a body that is not static: its upright capsule about offset from its node.
// False for anything else (the ground, a wall, a trigger).
bool moverCapsule(const Node& node, float& radius, float& halfHeight, vector3& offset);

// The height of the ground in each cell of a width x depth map over the box from low to
// high (cell metres a side, rows along Z): what a ray from the top of the box finds first
// among the colliders that do not move, so a wall is a tall cell and nothing is under a
// bridge. Four rays a cell and the tallest of them, so a wall thinner than a cell is still
// found. A cell with nothing under it is low.y. Returns how many rays found ground.
int bakeGroundHeights(
    PhysicsWorld& physics,
    const vector3& low,
    const vector3& high,
    float cell,
    int width,
    int depth,
    std::vector<float>& heights);

// The same for the cells from (x0, z0) to (x1, z1) only, both included: the other heights
// are left as they are. The map has to be width x depth already.
int bakeGroundHeightsRegion(
    PhysicsWorld& physics,
    const vector3& low,
    const vector3& high,
    float cell,
    int width,
    int depth,
    int x0,
    int z0,
    int x1,
    int z1,
    std::vector<float>& heights);

} // namespace mh
