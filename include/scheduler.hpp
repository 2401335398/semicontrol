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
#include "logger.hpp"
#include "task_history.hpp"
#include "device_controller.hpp"

#include <memory>
namespace semi {

class Scheduler {
public:
    // 构造函数：这里只声明，不实现
    Scheduler(std::size_t robots,
              std::size_t workers,
              std::size_t capacity,
              int delay_ms,
              Logger& logger,
              const std::string& r1_port = "",
               bool interlock_enabled = false
            );
              

    // 析构函数
    ~Scheduler();

    // 禁止复制
    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    // 执行客户端指令
    std::string execute(const std::string& line);

private:
    enum class State {
        Idle,
        Queued,
        Running,
        Fault,
        Recovering
    };
    struct Station {

    // 工位上记录的晶圆
    // 空字符串表示没有晶圆
    std::string wafer;

    // 预占该工位的任务编号
    // 0表示没有预占
    std::uint64_t reserved_by = 0;
};

    struct Wafer {

    // 最近一次确认的位置
    std::string position;

    // 预占该晶圆的任务编号
    std::uint64_t reserved_by = 0;

    // 晶圆位置是否存在不确定性
    bool uncertain = false;
};

    // 日志对象引用
    Logger& logger_;

    struct Robot {
        State state = State::Idle;
        std::uint64_t last = 0;
        std::string result = "NONE";
         std::string recovery = "NONE";
    };
    // R1的串口资源
    std::unique_ptr<SerialPort> r1_port_;

    // R1的设备控制器
    std::unique_ptr<DeviceController> r1_controller_;
    
    enum class TaskKind {
        Transfer,
        Recovery
    };
    
    struct Task {

    std::uint64_t id;

    std::string robot;

    std::string wafer;

    std::string from;

    std::string to;

    // 默认是普通搬运任务
    TaskKind kind = TaskKind::Transfer;
};

    // 第31课：只保留结果不确定的原搬运任务。按设备索引，禁止覆盖。
    // 所有读写都在 mutex_ 下进行。位置码 0 表示尚无可信的恢复快照。
    struct PendingTransfer {
        Task task;
        std::uint16_t position_code = 0;
    };
    std::map<std::string, PendingTransfer> pending_;

    std::string describe_pending(const std::string& robot) const;
    std::string reconcile(const std::vector<std::string>& args);

    // 检查资源是否满足任务准入条件
    std::string check_resources(
        const Task& task
    ) const;

    // 预占任务需要的资源
    void reserve_resources(
        const Task& task
    );

    // 释放任务预占的资源
    void release_resources(
        const Task& task
    );

    // 根据执行结果更新晶圆资源
    void finish_resources(
        const Task& task,
        const std::string& result
    );

    struct ExecutionResult {

        // 设备是否允许重新分配
        bool reusable;

        // 本次任务的执行结果
        std::string result;

        // 仅设备恢复成功时携带模拟器的位置码
        std::uint16_t recovered_position = 0;
        std::string detail{};
    }; 
    
    ExecutionResult execute_task(
        const Task& task
    );
    ExecutionResult recover_device(
        const Task& task
    );

    static const char* name(State state);

    void worker();

    std::string describe(
        const std::string& id,
        const Robot& robot
    ) const;

    std::mutex mutex_;
    std::condition_variable cv_;

    std::map<std::string, Robot> robots_;
    std::deque<Task> queue_;
    TaskHistory history_;
    std::vector<std::thread> workers_;

    // 是否启用晶圆资源互锁
    const bool interlock_enabled_;

    // 工位资源表
    std::map<std::string, Station> stations_;

    // 晶圆资源表
    std::map<std::string, Wafer> wafers_;

    const std::size_t capacity_;
    const int delay_ms_;

    bool stopping_ = false;

    std::uint64_t next_id_ = 1;
    std::uint64_t completed_ = 0, rejected_ = 0;
};

}