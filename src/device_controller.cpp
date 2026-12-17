#include "device_controller.hpp"

#include <chrono>
#include <thread>

namespace semi {

DeviceResult DeviceController::transfer(
    int delay_ms,
    int timeout_ms,
    DeviceMode mode
) const {

    // 使用单调时钟，避免系统时间调整
    // 影响设备超时判断
    using Clock = std::chrono::steady_clock;

    using Milliseconds =
        std::chrono::milliseconds;

    // 1. 记录动作开始时间
    const auto start = Clock::now();

    // 2. 计算模拟设备反馈时间
    const auto response_at =
        start + Milliseconds(delay_ms);

    // 3. 计算最大等待期限
    const auto deadline =
        start + Milliseconds(timeout_ms);

    // 4. 判断是否能够在期限之前收到反馈
    if (mode == DeviceMode::NoResponse ||
        response_at >= deadline) {

        // 等待到超时期限
        std::this_thread::sleep_until(
            deadline
        );

        return DeviceResult::Timeout;
    }

    // 5. 等待模拟设备返回反馈
    std::this_thread::sleep_until(
        response_at
    );

    // 6. 设备返回故障结果
    if (mode == DeviceMode::Fault) {

        return DeviceResult::Fault;
    }

    // 7. 设备正常完成动作
    return DeviceResult::Done;
}

}