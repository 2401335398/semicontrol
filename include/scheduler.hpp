#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "logger.hpp"
#include "device_controller.hpp"
namespace semi {

class Scheduler {
public:
    // 构造函数
    Scheduler(std::size_t robots,
              std::size_t workers,
              std::size_t capacity,
              int delay_ms,
              Logger& logger);

    // 析构函数
    ~Scheduler();

    // 禁止复制
    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    // 执行客户端指令
    std::string execute(const std::string& line);

private:

    // ==============================
    // 1. 机器人数据模型
    // ==============================

    enum class State {
        Idle,
        Queued,
        Running,
        Fault
    };

    struct Robot {
        State state = State::Idle;
        std::uint64_t last = 0;
        std::string result = "NONE";
        // 第23课：当前设备报警
        std::string alarm = "NONE";
    };

    // ==============================
    // 2. 晶圆数据模型（第20课）
    // ==============================

    struct Wafer {
        std::string location;     // 当前所在位置
        std::string reserved_to;  // 已预订的目标位置
    };

    // ==============================
    // 3. 腔室数据模型（第21课）
    // ==============================

    enum class ChamberState {
        Ready,
        Processing,
        Fault
    };

    // ==============================
    // 4. 搬运任务数据模型
    // ==============================

    struct Task {

    std::uint64_t id;
    std::string robot;
    std::string wafer;
    std::string from;
    std::string to;

    // 第25课：设备模拟运行模式
    DeviceMode mode = DeviceMode::Normal;
};

    // 第22课：任务生命周期
    // 任务生命周期
enum class TaskState {
    Queued,
    Running,
    Done,
    Cancelled,

    // 第23课：等待故障恢复
    RecoveryRequired,

    // 第23课：异常任务已结束
    Failed
};

    // 任务记录
    struct TaskRecord {
        Task task;
        TaskState state;
    };

    // 任务编号 -> 任务记录
    std::map<std::uint64_t, TaskRecord> tasks_;

    // 任务状态转字符串
    static const char* name(TaskState state);

    // 生成任务描述
    std::string describe_task(
        const TaskRecord& record
    ) const;

    // ==============================
    // 5. 内部辅助函数
    // ==============================

    // 机器人状态转字符串
    static const char* name(State state);

    // 腔室状态转字符串（第21课）
    static const char* name(ChamberState state);

    // 判断指定位置是否允许搬运（第21课）
    // 调用者必须已经持有 mutex_
    bool transfer_allowed(
        const std::string& position
    ) const;

    // 生成机器人状态描述
    std::string describe(
        const std::string& id,
        const Robot& robot
    ) const;

    // 工作线程入口函数
    void worker();

    // ==============================
    // 6. 日志模块
    // ==============================

    Logger& logger_;

    // 第25课：模拟设备控制器
    DeviceController device_controller_;

    // ==============================
    // 7. 并发控制
    // ==============================

    std::mutex mutex_;
    std::condition_variable cv_;

    // ==============================
    // 8. 设备与资源管理
    // ==============================

    // 机器人编号 -> 机器人信息
    std::map<std::string, Robot> robots_;

    // 晶圆编号 -> 晶圆信息
    std::map<std::string, Wafer> wafers_;

    // 腔室编号 -> 腔室状态
    std::map<std::string, ChamberState> chambers_;

    // 所有合法的晶圆存放位置
    std::set<std::string> positions_;

    // ==============================
    // 9. 任务调度
    // ==============================

    std::deque<Task> queue_;
    std::vector<std::thread> workers_;

    const std::size_t capacity_;
    const int delay_ms_;

    bool stopping_ = false;

    // 第23课：当前隔离的超时模拟任务编号
    // 0 表示不存在隔离任务
    // 由 mutex_ 保护
    // std::uint64_t timeout_task_ = 0;
    
    // 第25课：当前需要隔离的异常任务
    // 0 表示不存在隔离任务
    // 由 mutex_ 保护
    std::uint64_t recovery_task_ = 0;

    // ==============================
    // 10. 任务统计
    // ==============================

    std::uint64_t next_id_ = 1;
    std::uint64_t completed_ = 0;
    std::uint64_t rejected_ = 0;
};

}