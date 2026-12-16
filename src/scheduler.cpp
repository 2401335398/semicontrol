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

    // 初始化5片晶圆以及合法位置
    for (int i = 1; i <= 5; ++i) {

        const auto n = std::to_string(i);

        const auto slot = "PORT1:SLOT0" + n;

        wafers_.emplace(
            "W00" + n,
            Wafer{slot, ""}
        );

        positions_.insert(slot);
        positions_.insert("CHAMBER" + n);
    }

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

    if (cmd == "LOCATE" && args.size() == 2) {

    auto it = wafers_.find(args[1]);

    if (it == wafers_.end()) {
        return "ERR NO_WAFER";
    }

    return "OK " + it->first
           + " " + it->second.location;
}

    if (cmd == "PING" && args.size() == 1) return "OK PONG";
    if(cmd == "HELP" && args.size() == 1) return "OK COMMANDS PING LIST STATS STATUS SUBMIT FAULT RESET HELP LOCATE";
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
    

// 1. 检查晶圆是否存在
auto wit = wafers_.find(args[2]);

if (wit == wafers_.end()) {
    return "ERR NO_WAFER";
}

auto& wafer = wit->second;

// 2. 检查晶圆是否已经被其他任务占用
if (!wafer.reserved_to.empty()) {
    return "ERR WAFER_BUSY";
}

// 3. 检查起点是否正确
if (wafer.location != args[3]) {
    return "ERR WRONG_SOURCE";
}

// 4. 检查目标位置是否合法
if (positions_.count(args[4]) == 0) {
    return "ERR NO_POSITION";
}

// 5. 检查目标位置是否被占用或预订
for (const auto& [wafer_id, other] : wafers_) {

    if (other.location == args[4]) {
        return "ERR TARGET_OCCUPIED";
    }

    if (other.reserved_to == args[4]) {
        return "ERR TARGET_RESERVED";
    }
}
    std::string target = args[4];

    const auto id = next_id_;

    queue_.push_back(
        Task{id, args[1], args[2], args[3], args[4]}
    );

    // 预订目标位置
    wafer.reserved_to.swap(target);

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
            
            wafers_.at(task.wafer).location =
                "ROBOT:" + task.robot;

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

            auto& wafer = wafers_.at(task.wafer);

            // 将晶圆当前位置更新为预订的目标位置
            wafer.location.swap(wafer.reserved_to);

            // 解除任务占用
            wafer.reserved_to.clear();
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
