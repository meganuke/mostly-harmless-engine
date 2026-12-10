#include "MostlyHarmless/Jobs.h"

#include "MostlyHarmless/Hardware.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>

#if !defined(__EMSCRIPTEN__)
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#if defined(_MSC_VER)
#include <intrin.h>
#elif defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#endif
#endif

namespace mh
{

#if defined(__EMSCRIPTEN__)

unsigned jobWorkerCount()
{
    return 1;
}

void parallelFor(std::uint32_t count, std::uint32_t, const JobBody& body)
{
    if (count > 0)
    {
        body(0, count, 0);
    }
}

#else

namespace
{

constexpr unsigned kMaxPoolThreads = 31;
// How long a pool thread keeps looking for the next call before it sleeps. The jobs of one
// frame come one after another, and waking a sleeping thread costs more than a short job.
constexpr int kSpinsBeforeSleep = 4000;

// The worker a body on this thread runs as. 0 outside any body.
thread_local unsigned t_worker = 0;
thread_local bool t_inBody = false;

void relax()
{
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    _mm_pause();
#elif defined(__x86_64__) || defined(__i386__)
    _mm_pause();
#else
    std::this_thread::yield();
#endif
}

unsigned poolThreadsWanted()
{
    unsigned wanted = hardwareThreadCount() > 1 ? hardwareThreadCount() - 1 : 0;
    if (const char* text = std::getenv("MH_JOB_THREADS"))
    {
        char* end = nullptr;
        const long value = std::strtol(text, &end, 10);
        if (end != text && value >= 0)
        {
            wanted = static_cast<unsigned>(value);
        }
    }
    return std::min(wanted, kMaxPoolThreads);
}

struct Job
{
    const JobBody* body = nullptr;
    std::uint32_t count = 0;
    std::uint32_t grain = 1;
    std::atomic<std::uint32_t> next{0};
};

void runPieces(Job& job, unsigned worker)
{
    const unsigned outerWorker = t_worker;
    const bool outerInBody = t_inBody;
    t_worker = worker;
    t_inBody = true;
    for (;;)
    {
        const std::uint32_t begin = job.next.fetch_add(job.grain, std::memory_order_relaxed);
        if (begin >= job.count)
        {
            break;
        }
        (*job.body)(begin, std::min(job.count, begin + job.grain), worker);
    }
    t_worker = outerWorker;
    t_inBody = outerInBody;
}

// Wakes as many sleeping threads as it is told to, and no more.
class WakeCount
{
public:
    void release(int count)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_count += count;
        }
        for (int i = 0; i < count; ++i)
        {
            m_changed.notify_one();
        }
    }

    void acquire()
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_changed.wait(lock, [this] { return m_count > 0; });
        --m_count;
    }

private:
    std::mutex m_mutex;
    std::condition_variable m_changed;
    int m_count = 0;
};

class Pool
{
public:
    Pool()
    {
        const unsigned threads = poolThreadsWanted();
        m_threads.reserve(threads);
        for (unsigned i = 0; i < threads; ++i)
        {
            // The caller is worker 0.
            m_threads.emplace_back([this, i] { threadMain(i + 1); });
        }
    }

    ~Pool()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stop = true;
            m_generation.fetch_add(1);
        }
        m_wake.release(static_cast<int>(m_threads.size()));
        for (std::thread& thread : m_threads)
        {
            thread.join();
        }
    }

    unsigned workers() const { return static_cast<unsigned>(m_threads.size()) + 1; }

    void run(std::uint32_t count, std::uint32_t grain, const JobBody& body)
    {
        std::unique_lock<std::mutex> one(m_runMutex, std::try_to_lock);
        if (!one.owns_lock())
        {
            // Another thread's call has the pool.
            body(0, count, 0);
            return;
        }
        Job job;
        job.body = &body;
        job.count = count;
        job.grain = grain;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_job = &job;
            m_generation.fetch_add(1);
        }
        // The threads still looking for a call see the new generation by themselves. Of the
        // ones asleep, as many are woken as there are pieces besides the caller's: waking a
        // thread costs the caller several microseconds, and a short job has few pieces.
        const std::uint32_t pieces = (count + grain - 1) / grain;
        const int asleep = m_asleep.load();
        const int wanted = static_cast<int>(std::min<std::uint32_t>(pieces - 1, static_cast<std::uint32_t>(m_threads.size())));
        const int wake = std::min(asleep, wanted);
        if (wake > 0)
        {
            m_wake.release(wake);
        }
        runPieces(job, 0);
        // No piece is left to take. A thread that already joined finishes the one it has.
        std::unique_lock<std::mutex> lock(m_mutex);
        m_job = nullptr;
        m_done.wait(lock, [this] { return m_inside == 0; });
    }

private:
    void threadMain(unsigned worker)
    {
        std::uint64_t seen = 0;
        for (;;)
        {
            for (int spin = 0; spin < kSpinsBeforeSleep; ++spin)
            {
                if (m_generation.load(std::memory_order_acquire) != seen)
                {
                    break;
                }
                relax();
            }
            if (m_generation.load() == seen)
            {
                // Counted as asleep before looking once more: either this thread sees the
                // call that came meanwhile, or that call sees this thread and wakes it.
                m_asleep.fetch_add(1);
                if (m_generation.load() == seen)
                {
                    m_wake.acquire();
                }
                m_asleep.fetch_sub(1);
            }
            Job* job = nullptr;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                // A wake can be left over from a call that ended: m_job is then null, or a
                // call this thread already ran dry.
                seen = m_generation.load();
                if (m_stop)
                {
                    return;
                }
                // Null when the call ended before this thread woke.
                job = m_job;
                if (job)
                {
                    ++m_inside;
                }
            }
            if (!job)
            {
                continue;
            }
            runPieces(*job, worker);
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                --m_inside;
            }
            m_done.notify_one();
        }
    }

    std::vector<std::thread> m_threads;
    std::mutex m_runMutex;
    std::mutex m_mutex;
    WakeCount m_wake;
    std::atomic<int> m_asleep{0};
    std::condition_variable m_done;
    std::atomic<std::uint64_t> m_generation{0};
    Job* m_job = nullptr;
    int m_inside = 0;
    bool m_stop = false;
};

Pool& pool()
{
    // Leaked on purpose: a thread joined from a static destructor inside a DLL that is being
    // unloaded deadlocks on Windows. The threads sleep until the process ends.
    static Pool* instance = new Pool();
    return *instance;
}

} // namespace

unsigned jobWorkerCount()
{
    return pool().workers();
}

void parallelFor(std::uint32_t count, std::uint32_t grain, const JobBody& body)
{
    if (count == 0)
    {
        return;
    }
    if (grain == 0)
    {
        grain = 1;
    }
    if (t_inBody)
    {
        // Inside a body: the pool is busy with the call this one is part of.
        body(0, count, t_worker);
        return;
    }
    Pool& shared = pool();
    if (count <= grain || shared.workers() == 1)
    {
        body(0, count, 0);
        return;
    }
    shared.run(count, grain, body);
}

#endif

} // namespace mh
