// A thread of its own for slow work (the database, password hashing), so that the server never waits for it.
// Jobs run one after another, in the order they were posted. What a job returns runs later on the owner's thread, in
// Poll. Destroying the worker finishes every posted job first: nothing that was asked to be saved is lost.
#pragma once
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace mdmp::db {

class Worker {
public:
    using Done = std::function<void()>;     // on the owner's thread
    using Job = std::function<Done()>;      // on the worker's thread
    Worker() : thread_([this] { Loop(); }) {}
    ~Worker() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }
    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    void Post(Job job) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            jobs_.push_back(std::move(job));
            waiting_++;
        }
        wake_.notify_all();
    }
    // Runs what finished jobs returned.
    void Poll() {
        std::deque<Done> ready;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ready.swap(done_);
        }
        for (Done& done : ready) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                waiting_--;
            }
            if (done) done();
        }
    }
    size_t Pending() const {  // posted and not yet handed back by Poll
        std::lock_guard<std::mutex> lock(mutex_);
        return waiting_;
    }
    // Waits until every job has run (for shutting down and for tests). What they returned still waits for Poll.
    void Wait() {
        std::unique_lock<std::mutex> lock(mutex_);
        idle_.wait(lock, [this] { return jobs_.empty() && !busy_; });
    }

private:
    void Loop() {
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                wake_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
                if (jobs_.empty()) return;  // stopping, and nothing left to do
                job = std::move(jobs_.front());
                jobs_.pop_front();
                busy_ = true;
            }
            Done done;
            try {
                done = job();
            } catch (...) {
            }
            {
                std::lock_guard<std::mutex> lock(mutex_);
                done_.push_back(std::move(done));
                busy_ = false;
            }
            idle_.notify_all();
        }
    }

    mutable std::mutex mutex_;
    std::condition_variable wake_, idle_;
    std::deque<Job> jobs_;
    std::deque<Done> done_;
    size_t waiting_ = 0;
    bool busy_ = false, stopping_ = false;
    std::thread thread_;  // last: it uses everything above
};

}  // namespace mdmp::db
