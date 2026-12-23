#include "scheduler.hpp"
#include <chrono>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <stdexcept>
#include <chrono>
#include <thread>


namespace semi {

namespace {

std::uint16_t position_code(
    const std::string& position
) {

    if (position == "A")
        return 1;

    if (position == "B")
        return 101;

    throw std::invalid_argument(
        "unknown position: " + position
    );
}

} // anonymous namespace

Scheduler::Scheduler(
    std::size_t robots,
    std::size_t workers,
    std::size_t capacity,
    int delay_ms,
    Logger& logger,
    const std::string& r1_port
)
    : logger_(logger),
      capacity_(capacity),
      delay_ms_(delay_ms)
{

    // ==================== 参数检查 ====================

    if (
        !robots ||
        !workers ||
        !capacity ||
        delay_ms < 0
    ) {

        throw std::invalid_argument(
            "invalid scheduler parameters"
        );
    }

    // ==================== 创建设备 ====================

    for (std::size_t i = 1; i <= robots; ++i) {

        robots_.emplace(
            "R" + std::to_string(i),
            Robot{}
        );
    }

    // ==================== 初始化R1控制器 ====================

    if (!r1_port.empty()) {

        // 本阶段只允许连接PTY模拟设备
        if (r1_port.find("/dev/pts/") != 0) {

            throw std::invalid_argument(
                "R1 requires a PTY device"
            );
        }

        r1_port_ =
            std::make_unique<SerialPort>(
                r1_port.c_str()
            );

        r1_controller_ =
            std::make_unique<DeviceController>(
                *r1_port_
            );

        // 启动时检查设备状态
        auto initial =
            r1_controller_->snapshot();

        if (
            initial.state != DeviceState::Idle ||
            initial.alarm != 0
        ) {

            robots_.at("R1").state =
                State::Fault;

            robots_.at("R1").result =
                "DEVICE_NOT_READY";

            logger_.warn(
                "R1 is not ready"
            );
        }

        logger_.info(
            "R1 connected to " + r1_port
        );
    }

    // ==================== 启动线程池 ====================

    try {

        for (
            std::size_t i = 0;
            i < workers;
            ++i
        ) {

            workers_.emplace_back(
                &Scheduler::worker,
                this
            );
        }

    } catch (...) {

        {
            std::lock_guard<std::mutex>
                lock(mutex_);

            stopping_ = true;
        }

        cv_.notify_all();

        for (auto& t : workers_) {

            if (t.joinable())
                t.join();
        }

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

    if (args[1] == "R1" && r1_controller_) {

        return "ERR DEVICE_FAULT_INJECTION_UNSUPPORTED";
    }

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

    if (args[1] == "R1" && r1_controller_) {

        return "ERR DEVICE_RECOVERY_REQUIRED";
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

// R1使用Modbus设备时，检查位置映射
    if (args[1] == "R1" && r1_controller_) {

        try {

            position_code(args[3]);

            position_code(args[4]);

        } catch (const std::invalid_argument&) {

            return "ERR INVALID_POSITION";
        }
    }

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


Scheduler::ExecutionResult Scheduler::execute_task(
    const Task& task
) {

    // ==================== 原有模拟模式 ====================

    if (
        task.robot != "R1" ||
        !r1_controller_
    ) {

        std::this_thread::sleep_for(
            std::chrono::milliseconds(delay_ms_)
        );

        return {
            true,
            "DONE"
        };
    }

    // ==================== Modbus设备模式 ====================

    try {

        // 将业务位置转换成设备位置编号
        const auto source =
            position_code(task.from);

        const auto target =
            position_code(task.to);

        // 执行实际的模拟设备通信流程
        auto result =
            r1_controller_->transfer(
                source,
                target
            );

        switch (result.status) {

            // ==================== 搬运成功 ====================

            case TransferStatus::Done: {

                // 搬运完成后，确认设备能够恢复空闲
                try {

                    r1_controller_->reset();

                } catch (const std::exception& e) {

                    logger_.error(
                        "R1 reset failed: "
                        + std::string(e.what())
                    );

                    // 搬运已经完成，但设备不能重新分配
                    return {
                        false,
                        "DONE_RESET_FAILED"
                    };
                }

                return {
                    true,
                    "DONE"
                };
            }

            // ==================== 设备故障 ====================

            case TransferStatus::Fault:

                logger_.warn(
                    "R1 device fault: "
                    + result.message
                );

                return {
                    false,
                    "FAILED"
                };

            // ==================== 动作超时 ====================

            case TransferStatus::Timeout:

                logger_.warn(
                    "R1 action timeout: "
                    + result.message
                );

                return {
                    false,
                    "TIMEOUT"
                };

            // ==================== 未发送START ====================

            case TransferStatus::NotStarted:

                logger_.warn(
                    "R1 transfer not started: "
                    + result.message
                );

                return {
                    false,
                    "NOT_STARTED"
                };

            // ==================== 结果未知 ====================

            case TransferStatus::Unknown:

                logger_.error(
                    "R1 result unknown: "
                    + result.message
                );

                return {
                    false,
                    "UNKNOWN"
                };
        }

    } catch (const std::exception& e) {

        logger_.error(
            "R1 execution exception: "
            + std::string(e.what())
        );

        return {
            false,
            "UNKNOWN"
        };
    }

    return {
        false,
        "UNKNOWN"
    };
}


void Scheduler::worker() {

    for (;;) {

        Task task;

        // ==================== 1. 取出任务 ====================

        {
            std::unique_lock<std::mutex>
                lock(mutex_);

            cv_.wait(lock, [this] {

                return stopping_ ||
                       !queue_.empty();
            });

            // 关闭系统且没有剩余任务
            if (
                queue_.empty() &&
                stopping_
            ) {

                return;
            }

            task = std::move(
                queue_.front()
            );

            queue_.pop_front();

            robots_.at(task.robot).state =
                State::Running;
        }

        // 离开作用域，自动释放Scheduler锁

        logger_.info(
            "Task " + std::to_string(task.id)
            + " started: " + task.robot
            + " " + task.wafer
            + " from=" + task.from
            + " to=" + task.to
        );

        // ==================== 2. 执行任务 ====================

        // 注意：此时没有持有Scheduler的mutex
        auto execution = execute_task(task);

        // ==================== 3. 更新执行结果 ====================

        {
            std::lock_guard<std::mutex>
                lock(mutex_);

            auto& robot =
                robots_.at(task.robot);

            robot.result =
                execution.result;

            robot.state =
                execution.reusable
                ? State::Idle
                : State::Fault;

            // 已经确认搬运完成的任务计入完成数
            if (
                execution.result == "DONE" ||
                execution.result == "DONE_RESET_FAILED"
            ) {

                ++completed_;
            }
        }

        // ==================== 4. 记录日志 ====================

        logger_.info(
            "Task " + std::to_string(task.id)
            + " finished: " + task.robot
            + " result=" + execution.result
        );
    }
}

}
