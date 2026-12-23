#pragma once

#include "MostlyHarmless/RenderSystem.h"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace mh
{

// Emissive is a same-surface overlay. It draws before alpha, multiply, and additive.
// Order inside each group stays. An opaque draw stays with the later group.
template <typename Draw>
void partitionEmissiveFirst(std::vector<Draw>& draws)
{
    std::vector<Draw> emissive;
    std::vector<Draw> rest;
    emissive.reserve(draws.size());
    rest.reserve(draws.size());
    for (Draw& draw : draws)
    {
        if (!draw.opaque && draw.blend == TransparentBlend::Emissive)
        {
            emissive.push_back(std::move(draw));
        }
        else
        {
            rest.push_back(std::move(draw));
        }
    }
    if (emissive.empty())
    {
        draws.swap(rest);
        return;
    }
    std::vector<Draw> ordered;
    ordered.reserve(draws.size());
    for (Draw& draw : emissive)
    {
        ordered.push_back(std::move(draw));
    }
    for (Draw& draw : rest)
    {
        ordered.push_back(std::move(draw));
    }
    draws.swap(ordered);
}

// Sorts the draws that blend or multiply far to near, inside the slots they already
// occupy. A draw that adds keeps its slot, but for one tagged sorted
// (RenderSystem::tagTransparentSorted), which is sorted with them. Opaque draws and those
// with a sprite order keep their slots. Draws equally far keep the order they came in, so
// the draws of one thing stay as it queued them. distanceSquared says how far a draw is.
template <typename Draw, typename DistanceSquared>
void sortTransparentByDistance(std::vector<Draw>& draws, DistanceSquared distanceSquared)
{
    std::vector<std::size_t> slots;
    std::vector<Draw> picked;
    slots.reserve(draws.size());
    picked.reserve(draws.size());
    for (std::size_t i = 0; i < draws.size(); ++i)
    {
        const Draw& draw = draws[i];
        if (!draw.opaque && !draw.manualOrder &&
            (draw.blend == TransparentBlend::Alpha || draw.blend == TransparentBlend::Multiply ||
             (draw.sorted && draw.blend == TransparentBlend::Additive)))
        {
            slots.push_back(i);
            picked.push_back(draw);
        }
    }
    if (picked.size() < 2)
    {
        return;
    }
    std::stable_sort(picked.begin(), picked.end(), [&distanceSquared](const Draw& a, const Draw& b) {
        return distanceSquared(a) > distanceSquared(b);
    });
    for (std::size_t k = 0; k < slots.size(); ++k)
    {
        draws[slots[k]] = std::move(picked[k]);
    }
}

// Reorders draws that opted into sprite order. Lower order is behind. A higher tie
// is behind, so Y sort passes world Y. Opaque draws stay in the depth pass.
template <typename Draw>
void sortSpriteOrder(std::vector<Draw>& draws)
{
    std::vector<std::size_t> slots;
    std::vector<Draw> picked;
    slots.reserve(draws.size());
    picked.reserve(draws.size());
    for (std::size_t i = 0; i < draws.size(); ++i)
    {
        if (draws[i].manualOrder && !draws[i].opaque)
        {
            slots.push_back(i);
            picked.push_back(draws[i]);
        }
    }
    if (picked.size() < 2)
    {
        return;
    }
    std::stable_sort(picked.begin(), picked.end(), [](const Draw& a, const Draw& b) {
        if (a.sortOrder != b.sortOrder)
        {
            return a.sortOrder < b.sortOrder;
        }
        return a.sortTie > b.sortTie;
    });
    for (std::size_t k = 0; k < slots.size(); ++k)
    {
        draws[slots[k]] = std::move(picked[k]);
    }
}

} // namespace mh
