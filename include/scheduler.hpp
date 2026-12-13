#pragma once
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace semi {
// All robot state and queue changes share one mutex: admission is atomic.
class Scheduler {
public:
    Scheduler(std::size_t robots, std::size_t workers, std::size_t capacity, int delay_ms);
    ~Scheduler();
    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;
    std::string execute(const std::string& line);
private:
    enum class State { Idle, Queued, Running, Fault };
    struct Robot { State state = State::Idle; std::uint64_t last = 0; std::string result = "NONE"; };
    struct Task { std::uint64_t id; std::string robot, wafer, from, to; };
    static const char* name(State state);
    void worker();
    std::string describe(const std::string& id, const Robot& robot) const;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::map<std::string, Robot> robots_;
    std::deque<Task> queue_;
    std::vector<std::thread> workers_;
    const std::size_t capacity_;
    const int delay_ms_;
    bool stopping_ = false;
    std::uint64_t next_id_ = 1;
    std::uint64_t completed_ = 0, rejected_ = 0;
};
}
