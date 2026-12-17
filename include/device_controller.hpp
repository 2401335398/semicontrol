#pragma once

namespace semi {

// ======================================
// 1. 模拟设备运行模式
// ======================================

enum class DeviceMode {

    Normal,       // 正常响应

    NoResponse,   // 模拟设备无响应

    Fault         // 模拟设备执行故障
};

// ======================================
// 2. 设备执行结果
// ======================================

enum class DeviceResult {

    Done,         // 执行成功

    Timeout,      // 等待设备响应超时

    Fault         // 收到设备故障反馈
};

// ======================================
// 3. 模拟设备控制器
// ======================================

class DeviceController {

public:

    // 执行一次模拟搬运动作
    DeviceResult transfer(
        int delay_ms,
        int timeout_ms,
        DeviceMode mode
    ) const;
};

}