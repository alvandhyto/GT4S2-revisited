#include "gt4r/store/worker.h"

#include "base/log.h"

#include <chrono>
#include <exception>
#include <thread>
#include <utility>

namespace gt4r::store {

// Told to stop, the threads end within a moment; one that hangs in the system's network code is left to itself (it holds nothing
// but its own copies), so closing the game never waits for a dead connection.
Worker::~Worker() {
    std::unique_lock lock(s_->m);
    s_->stop = true;
    s_->tasks.clear();
    s_->wake.notify_all();
    if (!s_->ended.wait_for(lock, std::chrono::seconds(3), [this] { return s_->running == 0; })) LOG_WARN("Mod store: a connection did not end in time");
}

void Worker::add(Task task) {
    std::lock_guard lock(s_->m);
    s_->tasks.push_back(std::move(task));
    ++s_->busy;
    s_->wake.notify_one();
    if (started_ >= threads_ || s_->busy <= started_) return;
    ++started_, ++s_->running;
    std::thread([s = s_] {
        {
            http::Client client;
            const Stop stop = [s] { return s->stop.load(std::memory_order_relaxed); };
            std::unique_lock l(s->m);
            for (;;) {
                s->wake.wait(l, [&] { return s->stop || !s->tasks.empty(); });
                if (s->stop) break;
                Task t = std::move(s->tasks.front());
                s->tasks.pop_front();
                l.unlock();
                Done done;
                try {
                    done = t(client, stop);
                } catch (const std::exception& e) {
                    LOG_WARN("Mod store: %s", e.what()); // (the tasks catch their own: this is a last net)
                }
                t = nullptr;
                l.lock();
                s->done.push_back(std::move(done));
            }
        }
        std::lock_guard l(s->m);
        --s->running;
        s->ended.notify_all();
    }).detach();
}

void Worker::poll() {
    std::vector<Done> done;
    {
        std::lock_guard lock(s_->m);
        done.swap(s_->done);
        s_->busy -= int(done.size());
    }
    for (const Done& d : done)
        if (d) d();
}

int Worker::busy() const {
    std::lock_guard lock(s_->m);
    return s_->busy;
}

} // namespace gt4r::store
