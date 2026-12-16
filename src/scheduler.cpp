#include "scheduler.hpp"
#include <chrono>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace semi {
Scheduler::Scheduler(std::size_t robots,
                     std::size_t workers,
                     std::size_t capacity,
                     int delay_ms,
                     Logger& logger)
    : logger_(logger),
      capacity_(capacity),
      delay_ms_(delay_ms) {
    if (!robots || !workers || !capacity || delay_ms < 0) throw std::invalid_argument("invalid scheduler configuration");
    for (std::size_t i = 1; i <= robots; ++i) robots_.emplace("R" + std::to_string(i), Robot{});
    try {
        for (std::size_t i = 0; i < workers; ++i) workers_.emplace_back(&Scheduler::worker, this);
    } catch (...) {
        { std::lock_guard<std::mutex> lock(mutex_); stopping_ = true; }
        cv_.notify_all();
        for (auto& t : workers_) t.join();
        throw;
    }
}
Scheduler::~Scheduler() {
    { std::lock_guard<std::mutex> lock(mutex_); stopping_ = true; }
    cv_.notify_all();
    // Drain admitted jobs, then join before destroying shared state.
    for (auto& t : workers_) t.join();
}
const char* Scheduler::name(State state) {
    switch (state) {
    case State::Idle: return "IDLE";
    case State::Queued: return "QUEUED";
    case State::Running: return "RUNNING";
    case State::Fault: return "FAULT";
    }
    return "UNKNOWN";
}
std::string Scheduler::describe(const std::string& id, const Robot& r) const {
    return id + ":" + name(r.state) + ":" + std::to_string(r.last) + ":" + r.result;
}
std::string Scheduler::execute(const std::string& line) {
    std::istringstream in(line);
    std::vector<std::string> args;
    for (std::string word; in >> word;) args.push_back(std::move(word));
    if (args.empty()) return "ERR EMPTY";
    const auto& cmd = args[0];
    std::unique_lock<std::mutex> lock(mutex_);
    if (cmd == "PING" && args.size() == 1) return "OK PONG";
    if(cmd == "HELP" && args.size() == 1) return "OK COMMANDS PING LIST STATS STATUS SUBMIT FAULT RESET HELP";
    if (cmd == "LIST" && args.size() == 1) {
        std::string result = "OK";
        for (const auto& [id, robot] : robots_) result += " " + describe(id, robot);
        return result;
    }
    if (cmd == "STATS" && args.size() == 1) {
        return "OK queued=" + std::to_string(queue_.size()) + " completed=" + std::to_string(completed_) + " rejected=" + std::to_string(rejected_);
    }
    if (!((cmd == "STATUS" || cmd == "FAULT" || cmd == "RESET") && args.size() == 2) && !(cmd == "SUBMIT" && args.size() == 5)) return "ERR SYNTAX";
    auto it = robots_.find(args[1]);
    if (it == robots_.end()) return "ERR NO_DEVICE";
    auto& r = it->second;
    if (cmd == "STATUS") return "OK " + describe(it->first, r);
    if (cmd == "FAULT") {
        if (r.state != State::Idle)
            return "ERR NOT_IDLE";

        r.state = State::Fault;

        lock.unlock();

        logger_.warn(
            "Robot " + args[1]
            + " entered simulated FAULT"
        );

    return "OK ALARM SIMULATED_FAULT";
}
    if (cmd == "RESET") {
        if (r.state != State::Fault)
            return "ERR NOT_FAULT";

        r.state = State::Idle;

        lock.unlock();

        logger_.info(
            "Robot " + args[1] + " reset"
        );

        return "OK RESET";
}
    if (args[3] == args[4]) return "ERR SAME_POSITION";
    if (r.state != State::Idle) { ++rejected_; return "ERR DEVICE_UNAVAILABLE"; }
    if (queue_.size() >= capacity_) { ++rejected_; return "ERR QUEUE_FULL"; }
    if (stopping_) { ++rejected_; return "ERR STOPPING"; }
    // Check and reserve the device under the same lock; no duplicate assignment.
    const auto id = next_id_;
    queue_.push_back(Task{id, args[1], args[2], args[3], args[4]});
    ++next_id_;
    r.state = State::Queued;
    r.last = id;
    r.result = "PENDING";
    lock.unlock();

    // 新增日志
    logger_.info(
        "Task " + std::to_string(id)
        + " accepted: " + args[1]
        + " " + args[2]
    );

    cv_.notify_one();
    return "OK TASK " + std::to_string(id);
}
void Scheduler::worker() {
    for (;;) {
        Task task;

        {
            std::unique_lock<std::mutex> lock(mutex_);

            cv_.wait(lock, [this] {
                return stopping_ || !queue_.empty();
            });

            if (queue_.empty() && stopping_)
                return;

            task = std::move(queue_.front());

            queue_.pop_front();

            robots_.at(task.robot).state =
                State::Running;
        }

        // 新增：记录任务开始
        logger_.info(
            "Task " + std::to_string(task.id)
            + " started: " + task.robot
            + " " + task.wafer
            + " from=" + task.from
            + " to=" + task.to
        );

        std::this_thread::sleep_for(
            std::chrono::milliseconds(delay_ms_)
        );

        {
            std::lock_guard<std::mutex> lock(mutex_);

            auto& robot = robots_.at(task.robot);

            robot.result = "DONE";
            robot.state = State::Idle;

            ++completed_;
        }

        // 新增：记录任务完成
        logger_.info(
            "Task " + std::to_string(task.id)
            + " completed: " + task.robot
            + " " + task.wafer
        );
    }
}
}
