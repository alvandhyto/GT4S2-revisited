#pragma once

// Threads for the store's work, each with a connection of its own. A task runs on one and gives back what is to be done with its
// result, which poll() does on the caller's thread: nothing else crosses.

#include "gt4r/store/http.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace gt4r::store {

class Worker {
public:
    using Done = std::function<void()>;
    using Stop = std::function<bool()>;
    // What a task has of its own must be copies: it may outlive the Worker by a moment.
    using Task = std::function<Done(http::Client&, const Stop&)>;

    explicit Worker(int threads) : threads_(threads) {}
    ~Worker();
    Worker(const Worker&) = delete;

    void add(Task task);
    void poll();
    int busy() const; // tasks waiting, running or not yet polled

private:
    struct Shared {
        std::mutex m;
        std::condition_variable wake, ended;
        std::deque<Task> tasks;
        std::vector<Done> done;
        int busy = 0, running = 0;
        std::atomic<bool> stop{false};
    };
    int threads_, started_ = 0;
    std::shared_ptr<Shared> s_ = std::make_shared<Shared>();
};

} // namespace gt4r::store
