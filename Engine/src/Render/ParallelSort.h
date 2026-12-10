#pragma once

#include "MostlyHarmless/Jobs.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <vector>

namespace mh
{

// std::stable_sort over the pool: the list is cut in runs, each run is sorted by a worker,
// and the runs are merged two by two, the pairs of one round on the pool too. The result is
// the one std::stable_sort gives, equal items in the order they came. A list shorter than
// spreadAt is sorted on the caller: waking the pool would cost more.
//
// scratch is the second buffer the merges need, kept by the caller so a frame does not
// allocate it again; what it holds afterwards is of no use. T is default constructible and
// movable.
template <typename T, typename Less>
void parallelStableSort(std::vector<T>& items, std::vector<T>& scratch, Less less, std::size_t spreadAt = 4096)
{
    constexpr std::size_t kMinRun = 1024;
    const std::size_t count = items.size();
    const unsigned workers = jobWorkerCount();
    // A power of two, so every round merges whole pairs.
    std::size_t runs = 1;
    while (runs * 2 <= workers && count / (runs * 2) >= kMinRun)
    {
        runs *= 2;
    }
    if (count < spreadAt || runs < 2)
    {
        std::stable_sort(items.begin(), items.end(), less);
        return;
    }
    const auto bound = [count, runs](std::size_t run) { return count * run / runs; };
    parallelFor(static_cast<std::uint32_t>(runs), 1, [&](std::uint32_t begin, std::uint32_t end, unsigned) {
        for (std::uint32_t run = begin; run < end; ++run)
        {
            std::stable_sort(
                items.begin() + static_cast<std::ptrdiff_t>(bound(run)),
                items.begin() + static_cast<std::ptrdiff_t>(bound(run + 1)),
                less);
        }
    });

    scratch.resize(count);
    std::vector<T>* from = &items;
    std::vector<T>* to = &scratch;
    for (std::size_t width = 1; width < runs; width *= 2)
    {
        const std::size_t pairs = runs / (width * 2);
        parallelFor(static_cast<std::uint32_t>(pairs), 1, [&](std::uint32_t begin, std::uint32_t end, unsigned) {
            for (std::uint32_t pair = begin; pair < end; ++pair)
            {
                const auto low = static_cast<std::ptrdiff_t>(bound(pair * 2 * width));
                const auto middle = static_cast<std::ptrdiff_t>(bound(pair * 2 * width + width));
                const auto high = static_cast<std::ptrdiff_t>(bound((pair + 1) * 2 * width));
                // std::merge keeps the first range's item before an equal one of the second.
                std::merge(
                    std::make_move_iterator(from->begin() + low),
                    std::make_move_iterator(from->begin() + middle),
                    std::make_move_iterator(from->begin() + middle),
                    std::make_move_iterator(from->begin() + high),
                    to->begin() + low,
                    less);
            }
        });
        std::swap(from, to);
    }
    if (from != &items)
    {
        items.swap(scratch);
    }
}

} // namespace mh
