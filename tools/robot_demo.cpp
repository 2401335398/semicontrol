
#include "modbus.hpp"
#include "serial_port.hpp"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

using namespace semi::modbus;

using namespace std::chrono_literals;

using Clock = SerialPort::Clock;

// ==================== 寄存器地址 ====================

constexpr std::uint16_t COMMAND = 0;
constexpr std::uint16_t STATUS = 1;
constexpr std::uint16_t SOURCE = 2;
constexpr std::uint16_t TARGET = 3;
constexpr std::uint16_t ALARM = 4;
constexpr std::uint16_t POSITION = 5;

// ==================== 设备状态 ====================

constexpr std::uint16_t IDLE = 0;
constexpr std::uint16_t RUNNING = 1;
constexpr std::uint16_t DONE = 2;
constexpr std::uint16_t FAULT = 3;

// ==================== 控制命令 ====================

constexpr std::uint16_t START = 1;
constexpr std::uint16_t RESET = 2;

// 设备状态快照
struct Snapshot {

    std::uint16_t status;

    std::uint16_t source;

    std::uint16_t target;

    std::uint16_t alarm;

    std::uint16_t position;
};

// ==================== 请求响应 ====================

// 完成一次完整的Modbus请求响应过程
Frame exchange_frame(
    SerialPort& port,
    const Frame& request,
    std::size_t normal_size
) {

    // 整个通信过程共用1秒时间预算
    const auto deadline = Clock::now() + 1s;

    // 发送完整请求
    port.write_all(
        request,
        deadline
    );

    // 先读取设备地址和功能码
    auto response = port.read_exact(
        2,
        deadline
    );

    // 异常响应固定为5字节
    // 正常响应长度由当前请求确定
    const auto total =
        (response[1] & 0x80)
        ? 5u
        : normal_size;

    // 读取剩余部分
    auto tail = port.read_exact(
        total - 2,
        deadline
    );

    // 拼接为完整响应帧
    response.insert(
        response.end(),
        tail.begin(),
        tail.end()
    );

    return response;
}

// ==================== 写寄存器 ====================

void write_reg(
    SerialPort& port,
    std::uint16_t address,
    std::uint16_t value
) {

    // 构造06请求
    auto request = build_write_request(
        1,
        address,
        value
    );

    // 06正常响应固定8字节
    auto response = exchange_frame(
        port,
        request,
        8
    );

    // 验证设备是否正确确认写入
    parse_write_response(
        response,
        1,
        address,
        value
    );
}

// ==================== 读取设备快照 ====================

Snapshot snapshot(SerialPort& port) {

    // 从STATUS开始读取5个连续寄存器
    auto request = build_read_request(
        1,
        STATUS,
        5
    );

    // 正常响应长度：
    // 设备地址1 + 功能码1 + 字节数1
    // + 寄存器数据10 + CRC2 = 15
    auto response = exchange_frame(
        port,
        request,
        15
    );

    auto v = parse_read_response(
        response,
        1,
        5
    );

    return {
        v[0],  // STATUS
        v[1],  // SOURCE
        v[2],  // TARGET
        v[3],  // ALARM
        v[4]   // POSITION
    };
}

// ==================== 状态显示 ====================

void show(Snapshot s) {

    const char* names[] = {
        "IDLE",
        "RUNNING",
        "DONE",
        "FAULT"
    };

    if (s.status > FAULT) {

        throw std::runtime_error(
            "unknown status"
        );
    }

    std::cout
        << names[s.status]
        << "  position=" << s.position
        << "  alarm=" << s.alarm
        << std::endl;
}

// ==================== 主程序 ====================

int main(int argc, char** argv) {

    // 当前实验只允许连接PTY虚拟串口
    if (
        argc != 3 ||
        std::string(argv[1]).find("/dev/pts/") != 0
    ) {

        std::cerr
            << "Usage: robot_demo /dev/pts/N "
            << "normal|fault|slow\n";

        return 2;
    }

    try {

        const std::string mode = argv[2];

        if (
            mode != "normal" &&
            mode != "fault" &&
            mode != "slow"
        ) {

            throw std::invalid_argument(
                "invalid mode"
            );
        }

        // 打开串口
        SerialPort port(argv[1]);

        // ==================== 初始化检查 ====================

        auto initial = snapshot(port);

        show(initial);

        if (
            initial.status != IDLE ||
            initial.position != 1
        ) {

            throw std::runtime_error(
                "unexpected initial state"
            );
        }

        // fault模式故意设置错误起点
        const std::uint16_t source =
            mode == "fault" ? 9 : 1;

        // ==================== 下发搬运指令 ====================

        write_reg(port, SOURCE, source);

        write_reg(port, TARGET, 101);

        write_reg(port, COMMAND, START);

        std::cout
            << "START acknowledged"
            << std::endl;

        // ==================== 等待设备完成 ====================

        // 注意：这是动作超时
        // 与单次Modbus通信超时不同
        const auto deadline = Clock::now() + 3s;

        while (Clock::now() < deadline) {

            // 读取设备状态
            auto s = snapshot(port);

            show(s);

            // 设备进入终止状态
            if (
                s.status == DONE ||
                s.status == FAULT
            ) {

                // 验证实际结果是否符合测试预期
                bool valid =
                    mode == "fault"

                    ? (
                        s.status == FAULT &&
                        s.alarm == 1 &&
                        s.position == 1
                    )

                    : (
                        mode == "normal" &&
                        s.status == DONE &&
                        s.alarm == 0 &&
                        s.position == 101
                    );

                if (!valid) {

                    throw std::runtime_error(
                        "unexpected result"
                    );
                }

                // ==================== 设备复位 ====================

                write_reg(
                    port,
                    COMMAND,
                    RESET
                );

                auto reset = snapshot(port);

                show(reset);

                // 验证复位后状态
                // 注意：物理位置应该保持不变
                if (
                    reset.status != IDLE ||
                    reset.alarm != 0 ||
                    reset.position != s.position
                ) {

                    throw std::runtime_error(
                        "reset failed"
                    );
                }

                return 0;
            }

            // 除终止状态外，只允许RUNNING
            if (s.status != RUNNING) {

                throw std::runtime_error(
                    "unexpected status"
                );
            }

            // 每250毫秒查询一次设备状态
            std::this_thread::sleep_for(250ms);
        }

        // ==================== 动作超时 ====================

        // 超时不代表设备已经停止
        // 因此不能直接重复发送START
        std::cout
            << "TIMEOUT: result unknown, no retry"
            << std::endl;

        // slow模式预期出现超时，因此返回0
        return mode == "slow" ? 0 : 1;

    } catch (const std::exception& e) {

        std::cerr << e.what() << '\n';

        return 1;
    }
}