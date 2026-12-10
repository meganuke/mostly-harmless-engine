#pragma once

namespace mh
{

// A GPU wait longer than this has not finished. Windows resets the driver
// after about 2s, so 5s still sees that reset and a wait that never returns still ends.
constexpr unsigned long long kGpuWaitNs = 5000000000ull;

// Logs the call, shows one message, and exits the process. Does not return.
[[noreturn]] void gpuLost(const char* what, int code);

} // namespace mh
