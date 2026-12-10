#include "MostlyHarmless/Hardware.h"

#include <thread>

namespace mh
{

unsigned hardwareThreadCount()
{
    static const unsigned count = [] {
        const unsigned reported = std::thread::hardware_concurrency();
        return reported == 0 ? 1u : reported;
    }();
    return count;
}

} // namespace mh
