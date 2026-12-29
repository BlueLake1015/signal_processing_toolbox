#include "ThreadPool.h"

#include <algorithm>
#include <system_error>

namespace xvsig {

static int usefulThreads()
{
    // Memory bandwidth is the limit beyond this
    return std::clamp(int(std::thread::hardware_concurrency()), 1, 16);
}

ThreadPool::ThreadPool(int threads) : m_size(threads > 0 ? std::min(threads, 64) : usefulThreads()) { }

ThreadPool::~ThreadPool()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_quit = true;
    }
    m_wake.notify_all();
    for (std::thread &thread : m_threads)
        thread.join();
}

void ThreadPool::start()
{
    if (!m_threads.empty())
        return;
    m_threads.reserve(size_t(m_size - 1));
    try {
        for (int i = 1; i < m_size; ++i)
            m_threads.emplace_back([this, i] { work(i); });
    } catch (const std::system_error &) {
        // The system has no more threads: go on with those that exist
    }
}

void ThreadPool::take(int worker)
{
    for (int i = m_next.fetch_add(1); i < m_count; i = m_next.fetch_add(1))
        (*m_part)(i, worker);
}

void ThreadPool::work(int worker)
{
    unsigned seen = 0;
    std::unique_lock<std::mutex> lock(m_mutex);
    for (;;) {
        m_wake.wait(lock, [&] { return m_quit || m_job != seen; });
        if (m_quit)
            return;
        seen = m_job;
        lock.unlock();
        take(worker);
        lock.lock();
        if (--m_busy == 0)
            m_done.notify_one();
    }
}

void ThreadPool::run(int count, const std::function<void(int, int)> &part)
{
    if (count <= 1 || m_size == 1) {
        for (int i = 0; i < count; ++i)
            part(i, 0);
        return;
    }
    start();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_part = &part;
        m_count = count;
        m_next = 0;
        m_busy = int(m_threads.size());
        ++m_job;
    }
    m_wake.notify_all();
    take(0);
    std::unique_lock<std::mutex> lock(m_mutex);
    m_done.wait(lock, [&] { return m_busy == 0; });
}

} // namespace xvsig
