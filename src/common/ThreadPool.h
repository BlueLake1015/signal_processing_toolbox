#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace xvsig {

// Runs the parts of one job on several threads. Every object owns its threads instead of sharing
// global ones: those could not be ended safely when a program unloads the DLL.
class ThreadPool {
public:
    explicit ThreadPool(int threads); // 0: as many as useful
    ~ThreadPool();
    ThreadPool(const ThreadPool &) = delete;
    ThreadPool &operator=(const ThreadPool &) = delete;

    int size() const { return m_size; }

    // Calls part(index, worker) for 0 <= index < count and waits for all of them. The calling thread
    // takes part as worker 0. Parts must not throw.
    void run(int count, const std::function<void(int index, int worker)> &part);

private:
    void start();
    void work(int worker);
    void take(int worker);

    const int m_size;
    std::vector<std::thread> m_threads; // started by the first job that needs them
    std::mutex m_mutex;
    std::condition_variable m_wake, m_done;
    const std::function<void(int, int)> *m_part = nullptr;
    std::atomic<int> m_next{0};
    int m_count = 0;
    int m_busy = 0;
    unsigned m_job = 0;
    bool m_quit = false;
};

} // namespace xvsig
