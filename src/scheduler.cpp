#include "scheduler.hpp"

#include <chrono>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <algorithm>
namespace semi {

// ========================================
// 1. 构造函数：初始化设备和工作线程
// ========================================

Scheduler::Scheduler(std::size_t robots,
                     std::size_t workers,
                     std::size_t capacity,
                     int delay_ms,
                     Logger& logger)
    : logger_(logger),
      capacity_(capacity),
      delay_ms_(delay_ms) {

    // 检查配置参数是否合法
    if (!robots || !workers || !capacity || delay_ms < 0) {
        throw std::invalid_argument(
            "invalid scheduler configuration"
        );
    }

    // 初始化机器人
    for (std::size_t i = 1; i <= robots; ++i) {
        robots_.emplace(
            "R" + std::to_string(i),
            Robot{}
        );
    }

    // 初始化晶圆、合法位置和腔室
    for (int i = 1; i <= 5; ++i) {

        const auto n = std::to_string(i);

        const auto slot = "PORT1:SLOT0" + n;
        const auto chamber = "CHAMBER" + n;

        // 第20课：初始化晶圆
        wafers_.emplace(
            "W00" + n,
            Wafer{slot, ""}
        );

        // 第20课：初始化合法位置
        positions_.insert(slot);
        positions_.insert(chamber);

        // 第21课：初始化腔室状态
        chambers_.emplace(
            chamber,
            ChamberState::Ready
        );
    }

    // 创建设备调度工作线程
    try {
        for (std::size_t i = 0; i < workers; ++i) {
            workers_.emplace_back(
                &Scheduler::worker,
                this
            );
        }

    } catch (...) {

        // 如果线程创建失败，安全停止已创建的线程
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }

        cv_.notify_all();

        for (auto& t : workers_) {
            t.join();
        }

        throw;
    }
}

// ========================================
// 2. 析构函数：安全关闭工作线程
// ========================================

Scheduler::~Scheduler() {

    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }

    // 唤醒所有等待中的工作线程
    cv_.notify_all();

    // 等待已接受的任务执行完成
    for (auto& t : workers_) {
        t.join();
    }
}

// ========================================
// 3. 机器人状态转换
// ========================================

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
    }

    return "UNKNOWN";
}

// ========================================
// 4. 腔室状态转换（第21课）
// ========================================

const char* Scheduler::name(ChamberState state) {

    switch (state) {

    case ChamberState::Ready:
        return "READY";

    case ChamberState::Processing:
        return "PROCESSING";

    case ChamberState::Fault:
        return "FAULT";
    }

    return "UNKNOWN";
}

// ========================================
// 5. 设备互锁检查（第21课）
// ========================================

const char* Scheduler::name(TaskState state) {
    switch (state) {

    case TaskState::Queued:
        return "QUEUED";

    case TaskState::Running:
        return "RUNNING";

    case TaskState::Done:
        return "DONE";

    case TaskState::Cancelled:
        return "CANCELLED";
    case TaskState::RecoveryRequired:
        return "RECOVERY_REQUIRED";
 
    case TaskState::Failed:
        return "FAILED";

    
    }
    return "UNKNOWN";
}

std::string Scheduler::describe_task(
    const TaskRecord& record
) const {

    const auto& task = record.task;

    return std::to_string(task.id)
        + " " + name(record.state)
        + " " + task.robot
        + " " + task.wafer
        + " " + task.from
        + " " + task.to;
}
bool Scheduler::transfer_allowed(
    const std::string& position
) const {

    // 查询该位置是否为加工腔室
    auto it = chambers_.find(position);

    // 如果不是腔室，本课不增加额外互锁
    // 例如 PORT1:SLOT01
    if (it == chambers_.end()) {
        return true;
    }

    // 如果是腔室，必须处于 Ready 状态
    return it->second == ChamberState::Ready;
}

// ========================================
// 6. 生成机器人状态描述
// ========================================

std::string Scheduler::describe(
    const std::string& id,
    const Robot& r
) const {

    return id
        + ":" + name(r.state)
        + ":" + std::to_string(r.last)
        + ":" + r.result;
}

// ========================================
// 7. 客户端命令处理入口
// ========================================

std::string Scheduler::execute(
    const std::string& line
) {

    // ------------------------------------
    // 7.1 解析客户端命令
    // ------------------------------------

    std::istringstream in(line);
    std::vector<std::string> args;

    for (std::string word; in >> word;) {
        args.push_back(std::move(word));
    }

    if (args.empty()) {
        return "ERR EMPTY";
    }

    const auto& cmd = args[0];

    // 保护机器人、晶圆、腔室和任务队列
    std::unique_lock<std::mutex> lock(mutex_);

    // ------------------------------------
    // 7.2 PING：连接测试
    // ------------------------------------

    if (cmd == "PING" && args.size() == 1) {
        return "OK PONG";
    }

    // ------------------------------------
    // 7.3 HELP：查看支持的命令
    // ------------------------------------

    if (cmd == "HELP" && args.size() == 1) {
    return "OK COMMANDS PING LIST STATS STATUS "
           "SUBMIT FAULT RESET HELP LOCATE "
           "CHAMBER SETCHAMBER TASK HISTORY CANCEL "
           "ALARM RECOVER";
}
    

    // ------------------------------------
    // 7.4 LIST：查询所有机器人
    // ------------------------------------

    if (cmd == "LIST" && args.size() == 1) {

        std::string result = "OK";

        for (const auto& [id, robot] : robots_) {
            result += " " + describe(id, robot);
        }

        return result;
    }

    // ------------------------------------
    // 7.5 STATS：查询任务统计
    // ------------------------------------

    if (cmd == "STATS" && args.size() == 1) {

        return "OK queued="
            + std::to_string(queue_.size())
            + " completed="
            + std::to_string(completed_)
            + " rejected="
            + std::to_string(rejected_);
    }

    // ------------------------------------
    // 7.6 LOCATE：查询晶圆位置（第20课）
    // ------------------------------------

    if (cmd == "LOCATE" && args.size() == 2) {

        auto it = wafers_.find(args[1]);

        if (it == wafers_.end()) {
            return "ERR NO_WAFER";
        }

        return "OK " + it->first
            + " " + it->second.location;
    }

    // ------------------------------------
    // 7.7 CHAMBER：查询腔室状态（第21课）
    // ------------------------------------

    if (cmd == "CHAMBER" && args.size() == 2) {

        auto it = chambers_.find(args[1]);

        if (it == chambers_.end()) {
            return "ERR NO_CHAMBER";
        }

        return "OK " + it->first
            + " " + name(it->second);
    }

    // 查询单个任务
    if (cmd == "TASK" && args.size() == 2) {

        std::uint64_t id;

        try {
            std::size_t end = 0;

            if (args[1].find_first_not_of(
                    "0123456789"
                ) != std::string::npos) {
                return "ERR INVALID_ID";
            }

            id = std::stoull(args[1], &end);

            if (end != args[1].size() || id == 0) {
                return "ERR INVALID_ID";
            }

        } catch (const std::invalid_argument&) {
            return "ERR INVALID_ID";

        } catch (const std::out_of_range&) {
            return "ERR INVALID_ID";
        }

        auto it = tasks_.find(id);

        if (it == tasks_.end()) {
            return "ERR NO_TASK";
        }

        return "OK TASK " + describe_task(it->second);
    }

    // 查询最近接受的20个任务
    if (cmd == "HISTORY" && args.size() == 1) {

        std::string result = "OK HISTORY";

        std::size_t count = 0;

        for (auto it = tasks_.rbegin();
            it != tasks_.rend() && count < 20;
            ++it, ++count) {

            result += " | "
                + describe_task(it->second);
        }

        return result;
    }

        if (cmd == "CANCEL" && args.size() == 2) {

        // 1. 解析任务编号
        std::uint64_t id;

        try {
            std::size_t end = 0;

            if (args[1].find_first_not_of(
                    "0123456789"
                ) != std::string::npos) {
                return "ERR INVALID_ID";
            }

            id = std::stoull(args[1], &end);

            if (end != args[1].size() || id == 0) {
                return "ERR INVALID_ID";
            }

        } catch (const std::invalid_argument&) {
            return "ERR INVALID_ID";

        } catch (const std::out_of_range&) {
            return "ERR INVALID_ID";
        }

        // 2. 查找任务记录
        auto it = tasks_.find(id);

        if (it == tasks_.end()) {
            return "ERR NO_TASK";
        }

        auto& record = it->second;

        // 3. 只有排队任务允许取消
        if (record.state != TaskState::Queued) {
            return "ERR NOT_QUEUED";
        }

        // 4. 在任务队列中查找该任务
        auto qit = std::find_if(
            queue_.begin(),
            queue_.end(),
            [id](const Task& task) {
                return task.id == id;
            }
        );

        if (qit == queue_.end()) {
            return "ERR INTERNAL_STATE";
        }

        // 5. 获取任务相关的机器人和晶圆
        auto& robot = robots_.at(record.task.robot);

        auto& wafer = wafers_.at(record.task.wafer);

        // 6. 从等待队列删除任务
        queue_.erase(qit);

        // 7. 恢复机器人状态
        robot.state = State::Idle;
        robot.result = "CANCELLED";

        // 8. 解除晶圆和目标位置预订
        wafer.reserved_to.clear();

        // 9. 更新任务历史记录
        record.state = TaskState::Cancelled;

        // 如果取消的是尚未运行的超时模拟任务
        // 则解除隔离状态
        if (recovery_task_ == id) {
            recovery_task_ = 0;
        }

        // 10. 释放锁
        lock.unlock();

        // 11. 记录取消日志
        logger_.info(
            "Task " + std::to_string(id)
            + " cancelled"
        );

        return "OK CANCELLED " + std::to_string(id);
    }

    // ------------------------------------
    // 7.8 SETCHAMBER：模拟修改腔室状态
    // 第21课新增
    // ------------------------------------

    if (cmd == "SETCHAMBER" && args.size() == 3) {

        // 异常任务隔离期间禁止修改腔室状态
        if (recovery_task_ != 0) {
            return "ERR RECOVERY_REQUIRED";
        }
        
        // 第一步：检查腔室是否存在
        auto it = chambers_.find(args[1]);

        if (it == chambers_.end()) {
            return "ERR NO_CHAMBER";
        }

        // 第二步：解析目标状态
        ChamberState next;

        if (args[2] == "READY") {

            next = ChamberState::Ready;

        } else if (args[2] == "PROCESSING") {

            next = ChamberState::Processing;

        } else if (args[2] == "FAULT") {

            next = ChamberState::Fault;

        } else {

            return "ERR INVALID_STATE";
        }

        // 第三步：检查晶圆和资源占用情况
        bool has_wafer = false;

        for (const auto& [id, wafer] : wafers_) {

            // 判断腔室中是否存在晶圆
            if (wafer.location == args[1]) {
                has_wafer = true;
            }

            // 如果腔室已经被搬运任务预订
            // 则禁止修改状态
            if (wafer.reserved_to == args[1]) {
                return "ERR CHAMBER_BUSY";
            }

            // 如果晶圆正在等待从该腔室搬出
            // 同样禁止修改状态
            if (wafer.location == args[1] &&
                !wafer.reserved_to.empty()) {

                return "ERR CHAMBER_BUSY";
            }
        }

        // 第四步：检查正在运行的搬运任务
        //
        // 当前采用保守策略：
        // 只要存在运行中的机器人，
        // 就暂时禁止修改任何腔室状态。
        //
        // 后续加入任务历史后再进行精细化管理。

        // 精确检查与当前腔室相关的搬运任务
    for (const auto& [id, record] : tasks_) {

        if (record.state != TaskState::Queued &&
            record.state != TaskState::Running) {
            continue;
        }

        const auto& task = record.task;

        if (task.from == args[1] ||
            task.to == args[1]) {

            return "ERR CHAMBER_BUSY";
        }
    }

        // 第五步：检查状态转换是否合法
        //
        // 不允许 PROCESSING 和 FAULT 直接互转
        // 必须先经过 READY

        if (it->second != ChamberState::Ready &&
            next != ChamberState::Ready &&
            it->second != next) {

            return "ERR INVALID_TRANSITION";
        }

        // 第六步：没有晶圆不能开始加工
        if (next == ChamberState::Processing &&
            !has_wafer) {

            return "ERR NO_WAFER_IN_CHAMBER";
        }

        // 第七步：更新腔室状态
        it->second = next;

        // 释放调度器锁
        lock.unlock();

        // 记录日志
        logger_.info(
            "Chamber " + args[1]
            + " state=" + args[2]
        );

        return "OK " + args[1]
            + " " + args[2];
    }

    // ------------------------------------
    // 7.9 检查剩余命令的语法
    // ------------------------------------

    if (!(
    ((cmd == "STATUS" ||
      cmd == "FAULT" ||
      cmd == "RESET" ||
      cmd == "ALARM") &&
     args.size() == 2)

    ||

    (cmd == "RECOVER" &&
     args.size() == 3)

    ||

    (cmd == "SUBMIT" &&
     (args.size() == 5 ||
      (args.size() == 6 &&
       (args[5] == "TIMEOUT" ||
        args[5] == "FAULT"))))

)) {
    return "ERR SYNTAX";
}

    // ------------------------------------
    // 7.10 查询机器人是否存在
    // ------------------------------------

    auto it = robots_.find(args[1]);

    if (it == robots_.end()) {
        return "ERR NO_DEVICE";
    }

    auto& r = it->second;

    // 第23课：查询设备当前报警
    if (cmd == "ALARM") {

        return "OK ALARM "
            + args[1]
            + " "
            + r.alarm;
    }

    // 第23课：人工确认晶圆位置并恢复业务数据
    if (cmd == "RECOVER") {

        // 1. 检查机器人是否存在待恢复任务
        if (r.state != State::Fault ||
            recovery_task_ == 0 ||
            r.last != recovery_task_) {

            return "ERR NO_RECOVERY";
        }

        // 2. 获取异常任务记录
        auto& record = tasks_.at(r.last);

        if (record.state != TaskState::RecoveryRequired) {
            return "ERR NO_RECOVERY";
        }

        // 3. 获取任务相关的晶圆
        auto& wafer = wafers_.at(record.task.wafer);

        // 4. 根据人工确认结果恢复晶圆位置
        if (args[2] == "SOURCE") {

            wafer.location = record.task.from;

        } else if (args[2] == "TARGET") {

            wafer.location = record.task.to;

        } else {

            return "ERR INVALID_POSITION";
        }

        // 5. 解除资源预订
        wafer.reserved_to.clear();

        // 6. 结束异常任务
        record.state = TaskState::Failed;

        // 7. 解除异常任务隔离
        recovery_task_ = 0;

        // 注意：机器人仍然处于 Fault
        // 报警仍然保留，等待 RESET

        // 在释放锁之前复制晶圆位置
        const auto position = wafer.location;

        lock.unlock();

        // 8. 记录故障恢复日志
        logger_.info(
            "Robot " + args[1]
            + " recovered wafer at " + position
        );

        return "OK RECOVERED "
            + args[1]
            + " " + position;
    }


    // ------------------------------------
    // 7.11 STATUS：查询机器人状态
    // ------------------------------------

    if (cmd == "STATUS") {

        return "OK "
            + describe(it->first, r);
    }

    // ------------------------------------
    // 7.12 FAULT：模拟机器人故障
    // ------------------------------------

    if (cmd == "FAULT") {

        if (r.state != State::Idle) {
            return "ERR NOT_IDLE";
        }

        r.state = State::Fault;

        r.alarm = "SIMULATED_FAULT";

        lock.unlock();

        logger_.warn(
            "Robot " + args[1]
            + " entered simulated FAULT"
        );

        return "OK ALARM SIMULATED_FAULT";
    }

    // ------------------------------------
    // 7.13 RESET：机器人故障复位
    // ------------------------------------

    if (cmd == "RESET") {

        if (r.state != State::Fault) {
            return "ERR NOT_FAULT";
        }

        // 尚未恢复业务数据，不允许复位
        if (recovery_task_ != 0 &&
            r.last == recovery_task_) {

            return "ERR RECOVERY_REQUIRED";
        }

        // 恢复机器人空闲状态
        r.state = State::Idle;

        // 清除当前设备报警
        r.alarm = "NONE";

        lock.unlock();

        logger_.info(
            "Robot " + args[1] + " reset"
        );

        return "OK RESET";
}

// 第25课：存在隔离任务时禁止提交新任务
if (recovery_task_ != 0) {
    return "ERR RECOVERY_REQUIRED";
}

// 默认使用正常运行模式
DeviceMode mode = DeviceMode::Normal;

// 解析第六个参数
if (args.size() == 6) {

    if (args[5] == "TIMEOUT") {

        mode = DeviceMode::NoResponse;

    } else {

        mode = DeviceMode::Fault;
    }
}

// 异常模拟任务必须独立运行
if (mode != DeviceMode::Normal) {

    // 检查等待队列
    if (!queue_.empty()) {
        return "ERR SYSTEM_BUSY";
    }

    // 检查是否存在其他正在执行的任务
    for (const auto& [id, robot] : robots_) {

        if (robot.state == State::Queued ||
            robot.state == State::Running) {

            return "ERR SYSTEM_BUSY";
        }
    }
}

    // ====================================
    // 7.14 SUBMIT：提交晶圆搬运任务
    // ====================================

    // 第一层：基础调度检查

    // 起点和目标不能相同
    if (args[3] == args[4]) {
        return "ERR SAME_POSITION";
    }

    // 机器人必须处于空闲状态
    if (r.state != State::Idle) {

        ++rejected_;

        return "ERR DEVICE_UNAVAILABLE";
    }

    // 检查任务队列容量
    if (queue_.size() >= capacity_) {

        ++rejected_;

        return "ERR QUEUE_FULL";
    }

    // 检查调度器是否正在停止
    if (stopping_) {

        ++rejected_;

        return "ERR STOPPING";
    }

    // ------------------------------------
    // 第二层：晶圆资源检查（第20课）
    // ------------------------------------

    // 检查晶圆是否存在
    auto wit = wafers_.find(args[2]);

    if (wit == wafers_.end()) {
        return "ERR NO_WAFER";
    }

    auto& wafer = wit->second;

    // 检查晶圆是否已经被其他任务占用
    if (!wafer.reserved_to.empty()) {
        return "ERR WAFER_BUSY";
    }

    // 检查晶圆实际位置是否与起点一致
    if (wafer.location != args[3]) {
        return "ERR WRONG_SOURCE";
    }

    // 检查目标位置是否合法
    if (positions_.count(args[4]) == 0) {
        return "ERR NO_POSITION";
    }

    // 检查目标位置是否被占用或预订
    for (const auto& [id, other] : wafers_) {

        if (other.location == args[4]) {
            return "ERR TARGET_OCCUPIED";
        }

        if (other.reserved_to == args[4]) {
            return "ERR TARGET_RESERVED";
        }
    }

    // ------------------------------------
    // 第三层：设备互锁检查（第21课）
    // ------------------------------------

    // 检查起点是否允许取片
    if (!transfer_allowed(args[3])) {
        return "ERR SOURCE_INTERLOCK";
    }

    // 检查目标是否允许放片
    if (!transfer_allowed(args[4])) {
        return "ERR TARGET_INTERLOCK";
    }

    // ------------------------------------
    // 第四层：创建任务并预订资源
    // ------------------------------------

    std::string target = args[4];

    const auto id = next_id_;

    // 创建任务对象
    Task task{
        id,
        args[1],
        args[2],
        args[3],
        args[4],
        mode
    };

    // 创建任务历史记录
    tasks_.emplace(
        id,
        TaskRecord{task, TaskState::Queued}
    );

    // 将任务加入等待队列
    try {
        queue_.push_back(task);
    } catch (...) {

        // 如果入队失败，撤销任务记录
        tasks_.erase(id);

        throw;
    }

    // 预订目标位置
    wafer.reserved_to.swap(target);

    ++next_id_;

    // 更新机器人状态
    r.state = State::Queued;
    r.last = id;
    r.result = "PENDING";
    // 如果是超时模拟任务，则开启任务隔离
    // 超时或故障模拟任务开启隔离
    if (mode != DeviceMode::Normal) {

        recovery_task_ = id;
    }
    // 释放调度器锁
    lock.unlock();

    // 唤醒工作线程
    cv_.notify_one();

    // 记录任务接受日志
    logger_.info(
        "Task " + std::to_string(id)
        + " accepted: " + args[1]
        + " " + args[2]
    );

    // 返回任务编号
    return "OK TASK " + std::to_string(id);
}

// ========================================
// 8. 工作线程：执行晶圆搬运任务
// ========================================

void Scheduler::worker() {

    for (;;) {

        Task task;

        // --------------------------------
        // 8.1 等待任务并取出任务
        // --------------------------------

        {
            std::unique_lock<std::mutex> lock(mutex_);

            cv_.wait(lock, [this] {

                return stopping_
                    || !queue_.empty();
            });

            // 停止状态且没有剩余任务
            if (queue_.empty() && stopping_) {
                return;
            }

            // 从队列中取出任务
            task = std::move(queue_.front());

            queue_.pop_front();

            // 机器人进入运行状态
            robots_.at(task.robot).state =
                State::Running;

            // 第22课：更新任务记录
            tasks_.at(task.id).state =
                TaskState::Running;

            // 晶圆进入机器人
            wafers_.at(task.wafer).location =
                "ROBOT:" + task.robot;
        }

        // --------------------------------
        // 8.2 记录任务开始日志
        // --------------------------------

        logger_.info(
            "Task " + std::to_string(task.id)
            + " started: " + task.robot
            + " " + task.wafer
            + " from=" + task.from
            + " to=" + task.to
        );

        // --------------------------------
        // 8.3 模拟机器人搬运
        // --------------------------------

        // 注意：这里没有持有调度器互斥锁
// --------------------------------
// 8.3 调用模拟设备控制器
// --------------------------------

// 最大等待时间比正常模拟耗时多200ms
const int timeout_ms = delay_ms_ + 200;

// 执行模拟设备动作
// 注意：此时没有持有 Scheduler 的互斥锁
const auto result = device_controller_.transfer(
    delay_ms_,
    timeout_ms,
    task.mode
);

// --------------------------------
// 第25课：处理设备异常
// --------------------------------

if (result != DeviceResult::Done) {

    // 判断异常类型
    const bool timeout =
        result == DeviceResult::Timeout;

    // 根据异常类型确定任务结果
    const char* reason =
        timeout ? "TIMEOUT" : "DEVICE_FAULT";

    // 根据异常类型确定报警信息
    const char* alarm =
        timeout ? "TRANSFER_TIMEOUT"
                : "TRANSFER_FAULT";

    {
        // 保护共享业务数据
        std::lock_guard<std::mutex> lock(mutex_);

        auto& robot = robots_.at(task.robot);
        auto& wafer = wafers_.at(task.wafer);
        auto& record = tasks_.at(task.id);

        // 1. 机器人进入故障状态
        robot.state = State::Fault;

        // 2. 保存设备执行结果
        robot.result = reason;

        // 3. 保存报警信息
        robot.alarm = alarm;

        // 4. 晶圆位置暂时无法确定
        wafer.location = "UNKNOWN";

        // 5. 保留目标位置预订

        // 6. 任务进入等待恢复状态
        record.state =
            TaskState::RecoveryRequired;
    }

    // 7. 记录异常日志
    logger_.error(
        "Task " + std::to_string(task.id)
        + " " + alarm
        + ": " + task.robot
        + " " + task.wafer
    );

    // 8. 跳过正常完成逻辑
    continue;
}

        // --------------------------------
        // 8.4 搬运完成，更新共享数据
        // --------------------------------

        {
            std::lock_guard<std::mutex> lock(mutex_);

            auto& wafer = wafers_.at(task.wafer);

            // 将晶圆位置更新为目标位置
            wafer.location.swap(wafer.reserved_to);

            // 解除晶圆和目标位置的预订
            wafer.reserved_to.clear();

            // 更新机器人状态
            auto& robot = robots_.at(task.robot);

            robot.result = "DONE";
            robot.state = State::Idle;

            // 完成任务数量加一
            ++completed_;

            // 第22课：任务执行完成
            tasks_.at(task.id).state =
                TaskState::Done;
        }

        // --------------------------------
        // 8.5 记录任务完成日志
        // --------------------------------

        logger_.info(
            "Task " + std::to_string(task.id)
            + " completed: " + task.robot
            + " " + task.wafer
        );
    }
}

}