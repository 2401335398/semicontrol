#include "scheduler.hpp"
#include <chrono>
#include <sstream>
#include <stdexcept>
#include <utility>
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
    const std::string& r1_port,
     bool interlock_enabled
)
    : logger_(logger),
      interlock_enabled_(interlock_enabled),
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

    // ==================== 初始化晶圆与工位 ====================
    if (interlock_enabled_) {
        stations_.emplace("A", Station{"W001", 0});
        stations_.emplace("B", Station{"", 0});
        stations_.emplace("C", Station{"W002", 0});
        stations_.emplace("D", Station{"", 0});
        wafers_.emplace("W001", Wafer{"A", 0, false});
        wafers_.emplace("W002", Wafer{"C", 0, false});
        logger_.info("Wafer resource interlock enabled");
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

    case State::Idle:
        return "IDLE";

    case State::Queued:
        return "QUEUED";

    case State::Running:
        return "RUNNING";

    case State::Fault:
        return "FAULT";

    case State::Recovering:
        return "RECOVERING";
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

    if (cmd == "TASK" || cmd == "TASKS") return history_.query(args);

    // 第31课：与 SUBMIT 共用同一把锁。这里不进行串口操作。
    if (cmd == "PENDING" || cmd == "RECONCILE") {
        if (args.size() != (cmd == "PENDING" ? 2u : 5u)) return "ERR SYNTAX";
        if (!interlock_enabled_) return "ERR INTERLOCK_DISABLED";
        if (!robots_.count(args[1])) return "ERR NO_DEVICE";
        if (cmd == "PENDING") return describe_pending(args[1]);

        auto response = reconcile(args);
        lock.unlock();
        if (response.compare(0, 3, "OK ") == 0) logger_.info(response);
        return response;
    }

    // 资源查询必须在通用设备指令参数检查之前处理。
    if (cmd == "WAFER" || cmd == "WAFERS") {
        if (args.size() != (cmd == "WAFER" ? 2u : 1u))
            return "ERR SYNTAX";
        if (!interlock_enabled_) return "ERR INTERLOCK_DISABLED";
        if (cmd == "WAFER") {
            auto it = wafers_.find(args[1]);
            if (it == wafers_.end()) return "ERR NO_WAFER";
            const auto& w = it->second;
            return "OK " + args[1] + " position=" + w.position
                + " reserved_by=" + std::to_string(w.reserved_by)
                + " uncertain=" + (w.uncertain ? "1" : "0");
        }
        std::string response = "OK";
        for (const auto& [id, w] : wafers_) {
            response += " " + id + ":" + w.position + ":"
                + std::to_string(w.reserved_by) + ":" + (w.uncertain ? "1" : "0");
        }
        return response;
    }
    if (cmd == "STATION" || cmd == "STATIONS") {
        if (args.size() != (cmd == "STATION" ? 2u : 1u))
            return "ERR SYNTAX";
        if (!interlock_enabled_) return "ERR INTERLOCK_DISABLED";
        if (cmd == "STATION") {
            auto it = stations_.find(args[1]);
            if (it == stations_.end()) return "ERR NO_STATION";
            const auto& st = it->second;
            return "OK " + args[1] + " wafer="
                + (st.wafer.empty() ? "EMPTY" : st.wafer)
                + " reserved_by=" + std::to_string(st.reserved_by);
        }
        std::string response = "OK";
        for (const auto& [id, st] : stations_) {
            response += " " + id + ":" + (st.wafer.empty() ? "EMPTY" : st.wafer)
                + ":" + std::to_string(st.reserved_by);
        }
        return response;
    }
    if (cmd == "PING" && args.size() == 1) return "OK PONG";
    if(cmd == "HELP" && args.size() == 1) return "OK COMMANDS PING LIST STATS STATUS SUBMIT FAULT RESET RECOVERY WAFER WAFERS STATION STATIONS PENDING RECONCILE TASK TASKS HELP";
    if (cmd == "LIST" && args.size() == 1) {
        std::string result = "OK";
        for (const auto& [id, robot] : robots_) result += " " + describe(id, robot);
        return result;
    }
    if (cmd == "STATS" && args.size() == 1) {
        return "OK queued=" + std::to_string(queue_.size()) + " completed=" + std::to_string(completed_) + " rejected=" + std::to_string(rejected_);
    }
    if (!((cmd == "STATUS" || cmd == "FAULT" || cmd == "RESET"||
    cmd == "RECOVERY") && args.size() == 2) && !(cmd == "SUBMIT" && args.size() == 5)) return "ERR SYNTAX";
    auto it = robots_.find(args[1]);
    if (it == robots_.end()) return "ERR NO_DEVICE";
    auto& r = it->second;
    if (cmd == "RECOVERY") {

        return "OK "
            + args[1]
            + ":"
            + r.recovery;
}
    if (cmd == "STATUS") return "OK " + describe(it->first, r);

    if (cmd == "FAULT") {
        if (args[1] == "R1" && r1_controller_)
            return "ERR DEVICE_RECOVERY_REQUIRED";
        if (r.state != State::Idle)
            return "ERR NOT_IDLE";
        r.state = State::Fault;
        r.recovery = "NONE";
        lock.unlock();
        logger_.warn("Robot " + args[1] + " entered simulated FAULT");
        return "OK ALARM SIMULATED_FAULT";
    }

    if (cmd == "RESET") {

    // ==================== 检查设备状态 ====================

    if (r.state == State::Recovering) {

        return "ERR RECOVERY_IN_PROGRESS";
    }

    if (r.state != State::Fault) {

        return "ERR NOT_FAULT";
    }

    // ==================== Modbus设备恢复 ====================

    if (args[1] == "R1" && r1_controller_) {

        if (r.recovery == "RECOVERY_UNKNOWN" ||
            r.recovery == "MANUAL_RECOVERY_REQUIRED") {
            return "ERR MANUAL_RECOVERY_REQUIRED";
        }

        // 当前只恢复通信链路仍可信的故障
        if (
            r.result != "FAILED" &&
            r.result != "TIMEOUT"
        ) {

            return "ERR MANUAL_RECOVERY_REQUIRED";
        }

        // 恢复任务同样受到队列容量限制
        if (queue_.size() >= capacity_) {

            return "ERR QUEUE_FULL";
        }

        if (stopping_) {

            return "ERR STOPPING";
        }

        // 创建恢复任务
        // 使用最近一次搬运任务的编号进行关联
        // 不分配新的搬运任务编号
        queue_.push_back(
            Task{
                r.last,
                args[1],
                "",
                "",
                "",
                TaskKind::Recovery
            }
        );

        // 预占设备，防止重复恢复
        r.state = State::Recovering;

        r.recovery = "PENDING";

        // 释放Scheduler锁
        lock.unlock();

        // 通知Worker
        cv_.notify_one();

        logger_.info(
            "Recovery queued: " + args[1]
        );

        return "OK RECOVERY";
    }

    // ==================== 原有模拟设备复位 ====================

    r.state = State::Idle;

    r.recovery = "RECOVERED";

    lock.unlock();

    logger_.info(
        "Device reset: " + args[1]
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
    // 设备可能已经恢复空闲，但前一笔搬运尚未完成对账。
    if (pending_.count(args[1])) {
        ++rejected_;
        return "ERR RECONCILIATION_REQUIRED";
    }
    if (queue_.size() >= capacity_) { ++rejected_; return "ERR QUEUE_FULL"; }
    if (stopping_) { ++rejected_; return "ERR STOPPING"; }
    // Check and reserve the device under the same lock; no duplicate assignment.
    const auto id = next_id_;
    Task task{id, args[1], args[2], args[3], args[4], TaskKind::Transfer};
    // 检查和预占必须在同一把Scheduler锁内完成。
    auto error = check_resources(task);
    if (!error.empty()) {
        ++rejected_;
        return error;
    }
    queue_.push_back(task);
    try {
        history_.accept(id, task.robot, task.wafer, task.from, task.to);
    } catch (...) {
        queue_.pop_back();
        throw;
    }
    reserve_resources(task);
    ++next_id_;
    r.state = State::Queued;
    r.last = id;
    r.result = "PENDING";
    r.recovery = "NONE";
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
                        "DONE_RESET_FAILED", 0, e.what()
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
                    "FAILED", 0, result.message
                };

            // ==================== 动作超时 ====================

            case TransferStatus::Timeout:

                logger_.warn(
                    "R1 action timeout: "
                    + result.message
                );

                return {
                    false,
                    "TIMEOUT", 0, result.message
                };

            // ==================== 未发送START ====================

            case TransferStatus::NotStarted:

                logger_.warn(
                    "R1 transfer not started: "
                    + result.message
                );

                return {
                    false,
                    "NOT_STARTED", 0, result.message
                };

            // ==================== 结果未知 ====================

            case TransferStatus::Unknown:

                logger_.error(
                    "R1 result unknown: "
                    + result.message
                );

                return {
                    false,
                    "UNKNOWN", 0, result.message
                };
        }

    } catch (const std::exception& e) {

        logger_.error(
            "R1 execution exception: "
            + std::string(e.what())
        );

        return {
            false,
            "UNKNOWN", 0, e.what()
        };
    }

    return {
        false,
        "UNKNOWN", 0, "unrecognized transfer status"
    };
}


Scheduler::ExecutionResult Scheduler::recover_device(
    const Task& task
) {

    // ==================== 检查设备绑定 ====================

    if (
        task.robot != "R1" ||
        !r1_controller_
    ) {

        return {
            false,
            "RECOVERY_UNSUPPORTED"
        };
    }

    try {

        // ==================== 1. 查询设备实际状态 ====================

        auto before =
            r1_controller_->snapshot();

        logger_.info(
            "Recovery snapshot: "
            + task.robot
            + " state="
            + std::to_string(
                static_cast<std::uint16_t>(
                    before.state
                )
            )
            + " position="
            + std::to_string(before.position)
            + " alarm="
            + std::to_string(before.alarm)
        );

        // ==================== 2. 设备仍然运行 ====================

        if (
            before.state ==
            DeviceState::Running
        ) {

            // 不强制停止，不发送RESET
            return {
                false,
                "DEVICE_STILL_RUNNING"
            };
        }

        // 当前教学设备只支持位置A和B
        if (
            before.position != 1 &&
            before.position != 101
        ) {

            return {
                false,
                "MANUAL_RECOVERY_REQUIRED"
            };
        }

        // ==================== 3. 设备已处于空闲 ====================

        if (
            before.state ==
            DeviceState::Idle
        ) {

            if (before.alarm != 0) {

                return {
                    false,
                    "MANUAL_RECOVERY_REQUIRED"
                };
            }

            // 当前模拟器中，空闲且无报警
            // 表示设备可以接受新任务
            return {true, "RECOVERED", before.position};
        }

        // ==================== 4. 设备处于终止状态 ====================

        if (
            before.state ==
                DeviceState::Done ||
            before.state ==
                DeviceState::Fault
        ) {

            // reset内部会验证：
            // 状态为IDLE
            // 报警码为0
            // 当前位置未发生改变
            r1_controller_->reset();

            // 只传递经过核对的快照，不在串口线程中修改资源表。
            const auto after = r1_controller_->snapshot();
            if (after.state != DeviceState::Idle || after.alarm != 0 ||
                after.position != before.position) {
                return {false, "MANUAL_RECOVERY_REQUIRED"};
            }
            return {true, "RECOVERED", after.position};
        }

        // ==================== 5. 其他异常状态 ====================

        return {
            false,
            "MANUAL_RECOVERY_REQUIRED"
        };

    } catch (const std::exception& e) {

        logger_.error(
            "Recovery failed: "
            + task.robot
            + " reason="
            + std::string(e.what())
        );

        // 恢复过程中通信异常
        // 不允许继续盲目发送恢复指令
        return {
            false,
            "RECOVERY_UNKNOWN"
        };
    }
}


// ==================== 第31课：晶圆位置对账 ====================
// 调用方 execute 已持有 mutex_。仅适用本项目 A/B 单工件模拟器。
std::string Scheduler::describe_pending(const std::string& robot) const {
    const auto it = pending_.find(robot);
    if (it == pending_.end()) return "OK NONE";

    const auto& task = it->second.task;
    const auto code = it->second.position_code;
    const std::string observed = code == 1 ? "A" : code == 101 ? "B" : "UNKNOWN";
    return "OK " + robot + " task=" + std::to_string(task.id)
        + " wafer=" + task.wafer + " from=" + task.from + " to=" + task.to
        + " observed=" + observed;
}

// RECONCILE R1 1 W001 B
// 调用者确认设备恢复时读到的位置，不能任意指定新位置。
std::string Scheduler::reconcile(const std::vector<std::string>& args) {
    const auto& robot_id = args[1];
    const auto& expected_id = args[2];
    const auto& wafer_id = args[3];
    const auto& actual = args[4];

    // 1. 锁定原任务，拒绝旧命令、重复确认和错误晶圆。
    auto it = pending_.find(robot_id);
    if (it == pending_.end()) return "ERR NO_PENDING";
    const auto& task = it->second.task;
    const auto& robot = robots_.at(robot_id);
    if (expected_id != std::to_string(task.id) || robot.last != task.id)
        return "ERR TASK_MISMATCH";
    if (wafer_id != task.wafer) return "ERR WAFER_MISMATCH";

    // 2. RESET 入队不代表恢复成功。必须已经读到有效位置。
    if (robot.state != State::Idle || robot.recovery != "RECOVERED" ||
        it->second.position_code == 0) return "ERR RECOVERY_REQUIRED";
    if (actual != task.from && actual != task.to) return "ERR INVALID_POSITION";
    if (position_code(actual) != it->second.position_code)
        return "ERR POSITION_MISMATCH";

    // 3. 先整体校验，再做任何修改。防止只解开一部分预占。
    auto& wafer = wafers_.at(task.wafer);
    auto& source = stations_.at(task.from);
    auto& target = stations_.at(task.to);
    if (!wafer.uncertain || !task.id || wafer.reserved_by != task.id ||
        source.reserved_by != task.id || target.reserved_by != task.id)
        return "ERR RESERVATION_MISMATCH";
    if (wafer.position != task.from || source.wafer != wafer_id ||
        !target.wafer.empty()) return "ERR RESOURCE_MISMATCH";

    // 4. 仍在源工位就保留原记录。已到达目标才同步两张表。
    // 先准备返回值和新位置，提交阶段使用不抛异常的 swap。
    auto response = "OK RECONCILED " + robot_id + " task=" + expected_id
        + " wafer=" + wafer_id + " position=" + actual;
    if (actual == task.to) {
        auto new_position = actual;
        target.wafer.swap(source.wafer);
        wafer.position.swap(new_position);
    }
    wafer.uncertain = false;
    release_resources(task);
    pending_.erase(it);  // 释放后不再使用 task 引用
    // 不改写原任务的 TIMEOUT/FAILED，不重复计入 completed_。
    return response;
}

std::string Scheduler::check_resources(
    const Task& task
) const {

    // 普通模式不进行资源互锁检查
    if (!interlock_enabled_) {

        return "";
    }

    // ==================== 1. 查找晶圆 ====================

    auto wafer_it =
        wafers_.find(task.wafer);

    if (wafer_it == wafers_.end()) {

        return "ERR NO_WAFER";
    }

    const auto& wafer =
        wafer_it->second;

    // ==================== 2. 查找工位 ====================

    auto from_it =
        stations_.find(task.from);

    auto to_it =
        stations_.find(task.to);

    if (
        from_it == stations_.end() ||
        to_it == stations_.end()
    ) {

        return "ERR NO_STATION";
    }

    const auto& source =
        from_it->second;

    const auto& target =
        to_it->second;

    // ==================== 3. 检查晶圆可信状态 ====================

    if (wafer.uncertain) {

        return "ERR WAFER_UNCERTAIN";
    }

    // ==================== 4. 检查晶圆预占 ====================

    if (wafer.reserved_by != 0) {

        return "ERR WAFER_RESERVED";
    }

    // ==================== 5. 检查晶圆位置 ====================

    if (wafer.position != task.from) {

        return "ERR WAFER_POSITION_MISMATCH";
    }

    if (source.wafer != task.wafer) {

        return "ERR SOURCE_WAFER_MISMATCH";
    }

    // ==================== 6. 检查工位预占 ====================

    if (source.reserved_by != 0) {

        return "ERR SOURCE_RESERVED";
    }

    if (target.reserved_by != 0) {

        return "ERR TARGET_RESERVED";
    }

    // ==================== 7. 检查目标工位容量 ====================

    if (!target.wafer.empty()) {

        return "ERR TARGET_OCCUPIED";
    }

    // 空字符串表示全部检查通过
    return "";
}

void Scheduler::reserve_resources(
    const Task& task
) {

    if (!interlock_enabled_) {

        return;
    }

    // 预占晶圆
    wafers_.at(task.wafer).reserved_by =
        task.id;

    // 预占源工位
    stations_.at(task.from).reserved_by =
        task.id;

    // 预占目标工位
    stations_.at(task.to).reserved_by =
        task.id;
}

void Scheduler::release_resources(
    const Task& task
) {

    if (!interlock_enabled_) {

        return;
    }

    auto& wafer =
        wafers_.at(task.wafer);

    auto& source =
        stations_.at(task.from);

    auto& target =
        stations_.at(task.to);

    // 只释放属于当前任务的资源

    if (wafer.reserved_by == task.id) {

        wafer.reserved_by = 0;
    }

    if (source.reserved_by == task.id) {

        source.reserved_by = 0;
    }

    if (target.reserved_by == task.id) {

        target.reserved_by = 0;
    }
}


void Scheduler::finish_resources(
    const Task& task,
    const std::string& result
) {

    if (!interlock_enabled_) {

        return;
    }

    auto& wafer =
        wafers_.at(task.wafer);

    auto& source =
        stations_.at(task.from);

    auto& target =
        stations_.at(task.to);

    // ==================== 1. 确认搬运完成 ====================

    if (
        result == "DONE" ||
        result == "DONE_RESET_FAILED"
    ) {

        // 更新业务资源位置
        target.wafer = task.wafer;

        source.wafer.clear();

        wafer.position = task.to;

        wafer.uncertain = false;

        // 释放资源预占
        release_resources(task);

        return;
    }

    // ==================== 2. 确认没有启动搬运 ====================

    if (result == "NOT_STARTED") {

        // 晶圆仍然保留原位置
        wafer.uncertain = false;

        release_resources(task);

        return;
    }

    // ==================== 3. 结果不确定 ====================

    // 包括FAILED、TIMEOUT、UNKNOWN等情况

    // SUBMIT 已阻止本设备在对账前接收新任务。保存完整路线，
    // 因为队列中的原 Task 即将离开 worker 的作用域。
    pending_.emplace(task.robot, PendingTransfer{task, 0});
    wafer.uncertain = true;

    // 保留最近一次确认的位置
    // 不将晶圆直接移动到目标工位

    // 不释放晶圆预占
    // 不释放源工位预占
    // 不释放目标工位预占

    // 等待后续业务对账和人工确认
}

void Scheduler::worker() {

    for (;;) {

        Task task;

        // ==================== 1. 获取任务 ====================

        {
            std::unique_lock<std::mutex>
                lock(mutex_);

            cv_.wait(lock, [this] {

                return stopping_ ||
                       !queue_.empty();
            });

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

            auto& robot =
                robots_.at(task.robot);

            if (
                task.kind ==
                TaskKind::Transfer
            ) {

                history_.start(task.id);
                robot.state =
                    State::Running;

            } else {

                robot.state =
                    State::Recovering;
            }
        }

        // ==================== 2. 执行恢复任务 ====================

        if (
            task.kind ==
            TaskKind::Recovery
        ) {

            logger_.info(
                "Recovery started: "
                + task.robot
            );

            // 不持有Scheduler锁
            auto recovery =
                recover_device(task);

            {
                std::lock_guard<std::mutex>
                    lock(mutex_);

                auto& robot =
                    robots_.at(task.robot);

                // 单独保存恢复结果
                robot.recovery =
                    recovery.result;

                // 根据恢复结果决定设备是否可用
                robot.state =
                    recovery.reusable
                    ? State::Idle
                    : State::Fault;

                // 快照只能关联本次恢复对应的旧任务。失败时继续保留预占。
                auto p = pending_.find(task.robot);
                if (p != pending_.end() && p->second.task.id == task.id) {
                    p->second.position_code = recovery.reusable
                        ? recovery.recovered_position : 0;
                }

                // 不修改robot.result
                // 不修改robot.last
                // 不增加completed_
            }

            logger_.info(
                "Recovery finished: "
                + task.robot
                + " result="
                + recovery.result
            );

            // 恢复任务已经处理完毕
            // 返回循环等待下一项任务
            continue;
        }

        // ==================== 3. 执行搬运任务 ====================

        logger_.info(
            "Task "
            + std::to_string(task.id)
            + " started: "
            + task.robot
            + " "
            + task.wafer
            + " from="
            + task.from
            + " to="
            + task.to
        );

        // 第28课实现的任务执行函数
        auto execution =
            execute_task(task);

        // ==================== 4. 更新搬运结果 ====================

        {
            std::lock_guard<std::mutex>
                lock(mutex_);

            auto& robot =
                robots_.at(task.robot);

            // 仅搬运任务更新业务资源；恢复任务不释放不确定资源。
            finish_resources(task, execution.result);
            history_.finish(task.id, execution.result, execution.detail);

            robot.result =
                execution.result;

            robot.state =
                execution.reusable
                ? State::Idle
                : State::Fault;

            // 新的搬运结果产生后
            // 清除上一轮恢复操作的结果
            robot.recovery = "NONE";

            if (
                execution.result == "DONE" ||
                execution.result ==
                    "DONE_RESET_FAILED"
            ) {

                ++completed_;
            }
        }

        logger_.info(
            "Task "
            + std::to_string(task.id)
            + " finished: "
            + task.robot
            + " result="
            + execution.result
        );
    }
}

}
