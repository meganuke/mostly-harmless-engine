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
