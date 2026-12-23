
#pragma once

#include "modbus.hpp"
#include "serial_port.hpp"

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>

namespace semi {

// ==================== 设备状态 ====================

// 与Python虚拟机械臂的STATUS寄存器对应
enum class DeviceState : std::uint16_t {
    Idle = 0,
    Running = 1,
    Done = 2,
    Fault = 3
};

// ==================== 设备快照 ====================

struct DeviceSnapshot {

    DeviceState state;

    std::uint16_t source;

    std::uint16_t target;

    std::uint16_t alarm;

    std::uint16_t position;
};

// ==================== 搬运结果 ====================

enum class TransferStatus {
    Done,
    Fault,
    NotStarted,
    Timeout,
    Unknown
};

struct TransferResult {

    TransferStatus status;

    std::string message;
};

// ==================== 设备控制器 ====================

class DeviceController {

public:

    using Clock = SerialPort::Clock;

    // 使用外部已经打开的串口
    explicit DeviceController(
        SerialPort& port
    );

    // 查询设备当前状态
    DeviceSnapshot snapshot();

    // 执行一次完整搬运
    TransferResult transfer(
        std::uint16_t source,
        std::uint16_t target,
        std::chrono::milliseconds timeout =
            std::chrono::milliseconds(3000)
    );

    // 对已进入终止状态的设备进行复位
    void reset();

private:

    // 借用串口对象，不负责关闭串口
    SerialPort& port_;

    // 保护完整设备操作
    std::mutex mutex_;

    // 执行一次Modbus请求响应
    modbus::Frame exchange_frame(
        const modbus::Frame& request,
        std::size_t normal_size,
        Clock::time_point deadline
    );

    // 写入单个寄存器
    void write_reg(
        std::uint16_t address,
        std::uint16_t value
    );

    // 内部查询接口，由调用者负责持有锁
    DeviceSnapshot read_snapshot(
        Clock::time_point deadline
    );
};

} // namespace semi