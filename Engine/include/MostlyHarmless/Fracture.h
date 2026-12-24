#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Types.h"
#include "MostlyHarmless/Vector3.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace mh
{

class Mesh;

// Cutting meshes: the faces that close a solid where a plane goes through it, and a mesh
// broken into pieces that fit together. A Destructible uses both: the faces on the cuts of
// a model cut into blocks, and the fragments a block of each kind breaks into.
//
// A mesh is a solid here when its triangles close: every one of them has a neighbour
// across each edge, facing the same way round. Where a plane goes through a solid the
// triangles it crosses leave closed lines on it, and what is inside them is what the cut
// shows: a line round the solid, less the lines round the hollows in it (a room in a
// building that is one closed mesh with its walls' two sides). That goes line by line,
// not mesh by mesh: a sheet of one side in the same mesh as a solid, or a shell with a hole,
// leaves a line that does not close, and only that line gets no face.

// A run of indices: a part of a mesh, drawn with one material.
struct FractureRange
{
    std::uint32_t offset = 0;
    std::uint32_t count = 0;
};

// Triangles to cut: vertices, indices three a triangle, and the parts they are drawn in
// (none: all of them are one part).
struct FractureSource
{
    const Vertex* vertices = nullptr;
    std::size_t vertexCount = 0;
    const std::uint32_t* indices = nullptr;
    std::size_t indexCount = 0;
    const FractureRange* parts = nullptr;
    int partCount = 0;
    // Whether it is a solid, when whoever gives it knows: 1 it is, 0 it is not. -1: found
    // out from its edges (isSolid), which a mesh that was itself cut does not pass, its
    // corners being a digit apart, though it closes.
    int solid = -1;
};

// Every edge of the source has its return: the same two corners, to the bit, the other way.
MH_API bool isSolid(const FractureSource& source);

// The faces of the source's section by a plane (the points p where dot(normal, p) is
// offset), as vertices three a triangle appended to `triangles`. They face along the
// normal: they close what is kept on the side the normal points away from. What is inside
// each closed line the triangles leave on the plane is filled, less the hollows in it (the
// bore of a pipe is left open). The ends of the lines are joined when they are next to
// nothing apart, so a mesh whose corners are a digit off closes too. Texture coordinates
// are the place on the plane times uvScale, so a texture repeats every 1 / uvScale units.
// Returns how many triangles it added.
MH_API int meshSection(const FractureSource& source, const vector3& normal, float offset, float uvScale, std::vector<Vertex>& triangles);

struct FractureSettings
{
    // How many pieces, 2 to 64.
    int pieces = 8;
    // Another number gives other pieces of the same mesh.
    std::uint32_t seed = 1;
    // Of the faces inside (meshSection).
    float uvScale = 1.f;
    // With `within`, only what the mesh has in this box is broken up: the pieces are those
    // of that part, spread over what the mesh has there and not over the box, and where a
    // side of the box goes through the solid they have a face there too. Every plane is
    // still looked for through the whole mesh: for a large one, cut the part out first.
    bool within = false;
    vector3 withinMin;
    vector3 withinMax;
};

// One piece of a fractured mesh.
struct FracturePiece
{
    // Its triangles in Fractured::indices: a run for each part of the source, in their
    // order, and a last one for the faces inside.
    std::vector<FractureRange> ranges;
    // The box round it, in the mesh's own space.
    vector3 centre;
    vector3 halfExtents;
    // What it holds, in cubic units, when the source is a solid. 0 otherwise.
    float volume = 0.f;
};

struct Fractured
{
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<FracturePiece> pieces;
    // The parts of the source. The faces inside are one more, the last.
    int parts = 0;
    // The source was a solid, so each piece is one too: its own surface closes.
    bool solid = false;
};

// Breaks a mesh into pieces that fit together as the mesh was: the cells nearest each of
// settings.pieces points spread through its box. A piece keeps the part of the surface in
// its cell, cut at the cell's sides, and has faces inside where it touched its neighbours:
// the source's own section there. Where a source that is not a solid closes no line on the
// plane between two pieces, they get the section of its box instead, unless that box is
// flat. False, with `out` empty, when the source has no triangle. A piece that got nothing
// is left out, so there may be fewer than asked.
MH_API bool fracture(const FractureSource& source, const FractureSettings& settings, Fractured& out);
// The same of a mesh, its parts being its sub-meshes.
MH_API bool fractureMesh(const Mesh& mesh, const FractureSettings& settings, Fractured& out);

// What a closed surface holds, in cubic units: the triangles of one run. Of a surface
// that does not close it is no volume of anything.
MH_API float enclosedVolume(const Vertex* vertices, const std::uint32_t* indices, std::size_t indexCount);

} // namespace mh
