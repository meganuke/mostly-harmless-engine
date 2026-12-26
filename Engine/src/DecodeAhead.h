#pragma once

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace mh
{

// Makes a list of things on other threads while the caller takes them in order: a scene's
// files, decoded ahead of the thread that makes their meshes and textures.
//
// make(index) runs on a worker and returns the thing. weigh(thing) says how many bytes it
// holds until it is taken. No thing is started while the ones that wait weigh the cap or
// more: what waits is under the cap plus one thing a worker. With fewer than two workers
// take() makes the thing on the caller's thread and nothing waits.
template <typename Thing>
class DecodeAhead
{
public:
    using Make = std::function<Thing(std::size_t)>;
    using Weigh = std::function<std::size_t(const Thing&)>;

    DecodeAhead(std::size_t count, unsigned workers, std::size_t cap, Make make, Weigh weigh)
        : m_slots(count)
        , m_cap(std::max<std::size_t>(cap, 1))
        , m_make(std::move(make))
        , m_weigh(std::move(weigh))
    {
        if (workers < 2 || count < 2)
        {
            return;
        }
        workers = static_cast<unsigned>(std::min<std::size_t>(workers, count));
        m_threads.reserve(workers);
        for (unsigned worker = 0; worker < workers; ++worker)
        {
            m_threads.emplace_back([this] { work(); });
        }
    }

    // What was not taken is dropped. A thing that is being made is finished first.
    ~DecodeAhead()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stop = true;
        }
        m_wake.notify_all();
        for (std::thread& thread : m_threads)
        {
            thread.join();
        }
    }

    DecodeAhead(const DecodeAhead&) = delete;
    DecodeAhead& operator=(const DecodeAhead&) = delete;

    unsigned workers() const { return static_cast<unsigned>(m_threads.size()); }

    // The thing of this index, waited for when it is not made yet. Indices are taken in
    // rising order, and the ones passed over are dropped. False when the index was passed
    // already, or when making the thing threw.
    bool take(std::size_t index, Thing& out)
    {
        if (index >= m_slots.size())
        {
            return false;
        }
        if (m_threads.empty())
        {
            if (index < m_taken)
            {
                return false;
            }
            m_taken = index + 1;
            try
            {
                out = m_make(index);
            }
            catch (...)
            {
                return false;
            }
            return true;
        }

        // Freed outside the lock: a decoded picture is megabytes.
        std::vector<Thing> dropped;
        bool made = false;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            if (index < m_taken)
            {
                return false;
            }
            for (std::size_t passed = m_taken; passed < index; ++passed)
            {
                Slot& slot = m_slots[passed];
                if (slot.state == State::Made)
                {
                    m_held -= slot.weight;
                    dropped.push_back(std::move(slot.thing));
                }
                slot.state = State::Gone;
            }
            m_taken = index + 1;
            // Nothing below this index waits any more, and nothing above it was started
            // before it: a worker that the cap held back can go on, so this cannot wait
            // for ever.
            m_wake.notify_all();
            Slot& slot = m_slots[index];
            m_ready.wait(lock, [&slot] { return slot.state == State::Made || slot.state == State::Failed; });
            made = slot.state == State::Made;
            if (made)
            {
                m_held -= slot.weight;
                out = std::move(slot.thing);
            }
            slot.state = State::Gone;
        }
        m_wake.notify_all();
        return made;
    }

    // The most that waited at one time, in bytes.
    std::size_t peak() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_peak;
    }

    // What waits now, in bytes.
    std::size_t held() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_held;
    }

private:
    enum class State : std::uint8_t
    {
        Waiting,
        Making,
        Made,
        Failed,
        Gone,
    };

    struct Slot
    {
        State state = State::Waiting;
        std::size_t weight = 0;
        Thing thing{};
    };

    void work()
    {
        for (;;)
        {
            std::size_t index = 0;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_wake.wait(lock, [this] { return m_stop || m_claimed >= m_slots.size() || m_held < m_cap; });
                if (m_stop || m_claimed >= m_slots.size())
                {
                    return;
                }
                index = m_claimed++;
                if (m_slots[index].state == State::Gone)
                {
                    // Passed over before anybody started it.
                    continue;
                }
                m_slots[index].state = State::Making;
            }

            Thing thing{};
            bool made = true;
            std::size_t weight = 0;
            try
            {
                thing = m_make(index);
                weight = m_weigh(thing);
            }
            catch (...)
            {
                made = false;
            }

            {
                std::lock_guard<std::mutex> lock(m_mutex);
                Slot& slot = m_slots[index];
                if (slot.state == State::Making)
                {
                    if (made)
                    {
                        slot.thing = std::move(thing);
                        slot.weight = weight;
                        slot.state = State::Made;
                        m_held += weight;
                        m_peak = std::max(m_peak, m_held);
                    }
                    else
                    {
                        slot.state = State::Failed;
                    }
                }
                // Else it was passed over while it was being made: dropped below.
            }
            m_ready.notify_all();
        }
    }

    std::vector<Slot> m_slots;
    std::size_t m_cap = 1;
    Make m_make;
    Weigh m_weigh;
    std::vector<std::thread> m_threads;
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;  // the workers: room under the cap, or the end
    std::condition_variable m_ready; // the caller: its thing is made
    std::size_t m_claimed = 0;
    std::size_t m_taken = 0;
    std::size_t m_held = 0;
    std::size_t m_peak = 0;
    bool m_stop = false;
};

} // namespace mh
