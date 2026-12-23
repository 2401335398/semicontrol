#include "device_controller.hpp"

#include <algorithm>
#include <stdexcept>
#include <thread>

namespace semi {

using namespace std::chrono_literals;

// 匿名命名空间：寄存器定义仅供本文件使用
namespace {

constexpr std::uint8_t SLAVE = 1;

// ==================== 寄存器地址 ====================

constexpr std::uint16_t COMMAND = 0;
constexpr std::uint16_t STATUS = 1;
constexpr std::uint16_t SOURCE = 2;
constexpr std::uint16_t TARGET = 3;

// ==================== 控制命令 ====================

constexpr std::uint16_t START = 1;
constexpr std::uint16_t RESET = 2;

// 单次通信超时时间
constexpr auto IO_TIMEOUT = 1s;

// 设备状态查询间隔
constexpr auto POLL_INTERVAL = 250ms;

}

// ==================== 构造函数 ====================

DeviceController::DeviceController(
    SerialPort& port
)
    : port_(port)
{
}

// ==================== 请求响应 ====================

modbus::Frame DeviceController::exchange_frame(
    const modbus::Frame& request,
    std::size_t normal_size,
    Clock::time_point deadline
) {

    // 请求和响应共用一个deadline
    port_.write_all(request, deadline);

    // 首先读取设备地址和功能码
    auto response = port_.read_exact(
        2,
        deadline
    );

    // Modbus异常响应固定为5字节
    const std::size_t total =
        (response[1] & 0x80)
        ? 5
        : normal_size;

    // 读取剩余数据
    auto tail = port_.read_exact(
        total - 2,
        deadline
    );

    // 拼接完整响应帧
    response.insert(
        response.end(),
        tail.begin(),
        tail.end()
    );

    return response;
}

// ==================== 写寄存器 ====================

void DeviceController::write_reg(
    std::uint16_t address,
    std::uint16_t value
) {

    // 构造Modbus 06请求
    auto request =
        modbus::build_write_request(
            SLAVE,
            address,
            value
        );

    // 正常写入响应固定为8字节
    auto response = exchange_frame(
        request,
        8,
        Clock::now() + IO_TIMEOUT
    );

    // 校验CRC、功能码、地址和写入值
    modbus::parse_write_response(
        response,
        SLAVE,
        address,
        value
    );
}

// ==================== 内部状态查询 ====================

DeviceSnapshot DeviceController::read_snapshot(
    Clock::time_point deadline
) {

    // 从STATUS寄存器开始连续读取5个寄存器
    auto request =
        modbus::build_read_request(
            SLAVE,
            STATUS,
            5
        );

    // 正常响应共15字节
    auto response = exchange_frame(
        request,
        15,
        deadline
    );

    auto values =
        modbus::parse_read_response(
            response,
            SLAVE,
            5
        );

    // 防止设备返回未知状态
    if (
        values[0] >
        static_cast<std::uint16_t>(
            DeviceState::Fault
        )
    ) {

        throw std::runtime_error(
            "unknown device state"
        );
    }

    return {
        static_cast<DeviceState>(values[0]),
        values[1],  // SOURCE
        values[2],  // TARGET
        values[3],  // ALARM
        values[4]   // POSITION
    };
}

// ==================== 公共状态查询 ====================

DeviceSnapshot DeviceController::snapshot() {

    std::lock_guard<std::mutex> lock(mutex_);

    return read_snapshot(
        Clock::now() + IO_TIMEOUT
    );
}

// ==================== 完整搬运流程 ====================

TransferResult DeviceController::transfer(
    std::uint16_t source,
    std::uint16_t target,
    std::chrono::milliseconds timeout
) {

    // 保护整个搬运流程，防止其他线程修改参数
    std::lock_guard<std::mutex> lock(mutex_);

    // 尚未发送START
    bool start_attempted = false;

    // 检查业务参数
    if (source == target || timeout.count() <= 0) {

        return {
            TransferStatus::NotStarted,
            "invalid transfer parameters"
        };
    }

    try {

        // ==================== 1. 检查初始状态 ====================

        auto initial = read_snapshot(
            Clock::now() + IO_TIMEOUT
        );

        if (initial.state != DeviceState::Idle) {

            return {
                TransferStatus::NotStarted,
                "device is not idle"
            };
        }

        if (initial.alarm != 0) {

            return {
                TransferStatus::NotStarted,
                "device has active alarm"
            };
        }

        // ==================== 2. 设置搬运参数 ====================

        write_reg(SOURCE, source);

        write_reg(TARGET, target);

        // ==================== 3. 启动设备 ====================

        // 必须在发送之前标记
        // 因为请求可能已经到达设备，
        // 但响应可能丢失
        start_attempted = true;

        write_reg(COMMAND, START);

        // ==================== 4. 等待动作完成 ====================

        // 动作等待时间从START确认后开始
        const auto deadline =
            Clock::now() + timeout;

        while (Clock::now() < deadline) {

            // 单次通信不能超过剩余动作等待预算
            const auto io_deadline = std::min(
                deadline,
                Clock::now() + IO_TIMEOUT
            );

            auto s = read_snapshot(io_deadline);

            // ==================== 正常完成 ====================

            if (s.state == DeviceState::Done) {

                // 不仅检查DONE，还检查实际位置和报警
                if (
                    s.position != target ||
                    s.alarm != 0
                ) {

                    return {
                        TransferStatus::Unknown,
                        "DONE with inconsistent feedback"
                    };
                }

                return {
                    TransferStatus::Done,
                    "transfer completed"
                };
            }

            // ==================== 设备故障 ====================

            if (s.state == DeviceState::Fault) {

                return {
                    TransferStatus::Fault,
                    "device alarm: "
                    + std::to_string(s.alarm)
                };
            }

            // START成功后只允许RUNNING或终止状态
            if (s.state != DeviceState::Running) {

                return {
                    TransferStatus::Unknown,
                    "unexpected device state"
                };
            }

            // 等待下一次查询，避免忙轮询
            std::this_thread::sleep_until(
                std::min(
                    deadline,
                    Clock::now() + POLL_INTERVAL
                )
            );
        }

        // ==================== 动作超时 ====================

        // 超时不代表设备停止，不自动重试或复位
        return {
            TransferStatus::Timeout,
            "action timeout, result unknown"
        };

    } catch (const std::exception& e) {

        // 根据是否尝试发送START区分异常阶段
        return {
            start_attempted
                ? TransferStatus::Unknown
                : TransferStatus::NotStarted,

            e.what()
        };
    }
}

// ==================== 设备复位 ====================

void DeviceController::reset() {

    std::lock_guard<std::mutex> lock(mutex_);

    auto before = read_snapshot(
        Clock::now() + IO_TIMEOUT
    );

    // 当前实验只允许终止状态复位
    if (
        before.state != DeviceState::Done &&
        before.state != DeviceState::Fault
    ) {

        throw std::runtime_error(
            "reset requires terminal state"
        );
    }

    // 发送复位指令
    write_reg(COMMAND, RESET);

    auto after = read_snapshot(
        Clock::now() + IO_TIMEOUT
    );

    // 确认复位成功，并验证实际位置未改变
    if (
        after.state != DeviceState::Idle ||
        after.alarm != 0 ||
        after.position != before.position
    ) {

        throw std::runtime_error(
            "reset verification failed"
        );
    }
}

} // namespace semi