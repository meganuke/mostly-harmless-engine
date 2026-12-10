#pragma once

#include "MostlyHarmless/Api.h"

#include <cstdint>
#include <functional>

namespace mh
{

// Work of one frame spread over the processors, fork and join: parallelFor returns when every
// item is done, so nothing a job reads can change under it and nothing outlives the call.
//
// The pool has one thread per logical processor, less the one that calls. It starts at the
// first call. MH_JOB_THREADS sets the number of pool threads; 0 runs everything on the caller.
// A web build has no pool.

// How many threads can run a body at once: the pool plus the caller. At least 1.
MH_API unsigned jobWorkerCount();

// Calls body(begin, end, worker) over [0, count), in pieces of grain items (the last may be
// shorter), on the calling thread and on the pool. worker is below jobWorkerCount() and no
// two bodies running at once have the same one: it indexes scratch memory kept per worker.
// The pieces run in no fixed order, so a body writes only what belongs to its own items.
//
// One call runs on the pool at a time. A call made from inside a body, or while another
// thread's call has the pool, or with no pool, is one piece on the caller: body(0, count,
// worker), as worker 0 (inside a body, as that body's worker). So is a count of grain or
// less: a grain as large as the count keeps a small job off the pool.
using JobBody = std::function<void(std::uint32_t begin, std::uint32_t end, unsigned worker)>;
MH_API void parallelFor(std::uint32_t count, std::uint32_t grain, const JobBody& body);

} // namespace mh
