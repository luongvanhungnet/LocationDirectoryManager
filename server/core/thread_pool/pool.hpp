#pragma once
#include <condition_variable>
#include <functional>
#include <mutex>
#include <pthread.h>
#include <queue>
#include <stdexcept>
#include <vector>
class Pool {
    std::mutex mutex;
    std::condition_variable ready;
    bool stop = false;
    std::queue<std::function<void()>> tasks;
    std::vector<pthread_t> threads;
    static void *run(void *p) {
        static_cast<Pool *>(p)->loop();
        return nullptr;
    }
    void loop() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock lock(mutex);
                ready.wait(lock, [&] { return stop || !tasks.empty(); });
                if (stop && tasks.empty())
                    return;
                job = std::move(tasks.front());
                tasks.pop();
            }
            job();
        }
    }

  public:
    explicit Pool(int count) {
        for (int i = 0; i < count; i++) {
            pthread_t t;
            if (pthread_create(&t, nullptr, run, this))
                throw std::runtime_error("pthread_create");
            threads.push_back(t);
        }
    }
    bool submit(std::function<void()> task) {
        std::lock_guard lock(mutex);
        if (tasks.size() >= 256)
            return false;
        tasks.push(std::move(task));
        ready.notify_one();
        return true;
    }
    ~Pool() {
        {
            std::lock_guard lock(mutex);
            stop = true;
        }
        ready.notify_all();
        for (auto t : threads)
            pthread_join(t, nullptr);
    }
};
