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
#include <set>

namespace semi {

class Scheduler {
public:
    // 构造函数：这里只声明，不实现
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
    enum class State {
        Idle,
        Queued,
        Running,
        Fault
    };

    // 日志对象引用
    Logger& logger_;

    // 晶圆信息
    struct Wafer {
        std::string location;     // 当前所在位置
        std::string reserved_to;  // 已预订的目标位置
    };

    // 晶圆编号 -> 晶圆信息
    std::map<std::string, Wafer> wafers_;

    // 设备中所有合法的存放位置
    std::set<std::string> positions_;

    struct Robot {
        State state = State::Idle;
        std::uint64_t last = 0;
        std::string result = "NONE";
    };

    struct Task {
        std::uint64_t id;
        std::string robot, wafer, from, to;
    };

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