
#include "device_controller.hpp"
#include "serial_port.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace semi;

// ==================== 状态名称转换 ====================

const char* state_name(DeviceState state) {

    switch (state) {

        case DeviceState::Idle:
            return "IDLE";

        case DeviceState::Running:
            return "RUNNING";

        case DeviceState::Done:
            return "DONE";

        case DeviceState::Fault:
            return "FAULT";
    }

    return "UNKNOWN";
}

const char* result_name(TransferStatus status) {

    switch (status) {

        case TransferStatus::Done:
            return "DONE";

        case TransferStatus::Fault:
            return "FAULT";

        case TransferStatus::NotStarted:
            return "NOT_STARTED";

        case TransferStatus::Timeout:
            return "TIMEOUT";

        case TransferStatus::Unknown:
            return "UNKNOWN";
    }

    return "UNKNOWN";
}

// ==================== 显示设备快照 ====================

void show(const DeviceSnapshot& s) {

    std::cout
        << state_name(s.state)
        << " position=" << s.position
        << " alarm=" << s.alarm
        << std::endl;
}

// ==================== 主程序 ====================

int main(int argc, char** argv) {

    // 教学实验只连接PTY虚拟串口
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

        // SerialPort负责资源管理
        SerialPort port(argv[1]);

        // DeviceController负责设备控制
        DeviceController controller(port);

        // ==================== 查询初始状态 ====================

        auto initial = controller.snapshot();

        show(initial);

        if (
            initial.state != DeviceState::Idle ||
            initial.position != 1
        ) {

            throw std::runtime_error(
                "unexpected initial state"
            );
        }

        // fault模式故意设置错误起点
        const std::uint16_t source =
            mode == "fault" ? 9 : 1;

        // ==================== 执行搬运 ====================

        std::cout
            << "Transfer "
            << source
            << " -> 101"
            << std::endl;

        auto result = controller.transfer(
            source,
            101
        );

        // 输出搬运结果
        std::cout
            << result_name(result.status)
            << ": "
            << result.message
            << std::endl;

        // ==================== 超时实验 ====================

        if (mode == "slow") {

            // 超时后不自动复位或重试
            return result.status ==
                TransferStatus::Timeout
                ? 0
                : 1;
        }

        // ==================== 验证搬运结果 ====================

        const auto expected =
            mode == "fault"
            ? TransferStatus::Fault
            : TransferStatus::Done;

        if (result.status != expected) {

            throw std::runtime_error(
                "unexpected transfer result"
            );
        }

        auto terminal = controller.snapshot();

        show(terminal);

        if (mode == "normal") {

            if (
                terminal.state != DeviceState::Done ||
                terminal.position != 101 ||
                terminal.alarm != 0
            ) {

                throw std::runtime_error(
                    "invalid completion feedback"
                );
            }

        } else {

            if (
                terminal.state != DeviceState::Fault ||
                terminal.position != 1 ||
                terminal.alarm != 1
            ) {

                throw std::runtime_error(
                    "invalid fault feedback"
                );
            }
        }

        // ==================== 设备复位 ====================

        // 仅在实验确认终止状态后主动复位
        controller.reset();

        show(controller.snapshot());

        return 0;

    } catch (const std::exception& e) {

        std::cerr
            << e.what()
            << '\n';

        return 1;
    }
}