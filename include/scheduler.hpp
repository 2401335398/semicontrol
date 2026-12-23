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
              const std::string& r1_port = "");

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

    struct ExecutionResult {

        // 设备是否允许重新分配
        bool reusable;

        // 本次任务的执行结果
        std::string result;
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
    std::vector<std::thread> workers_;

    const std::size_t capacity_;
    const int delay_ms_;

    bool stopping_ = false;

    std::uint64_t next_id_ = 1;
    std::uint64_t completed_ = 0, rejected_ = 0;
};

}