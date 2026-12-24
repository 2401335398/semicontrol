
#include <iostream>
#include <thread>
#include <chrono>

// ======================================
// 1. PLC 输入信号
// ======================================

struct InputSignals {

    // 安全门是否关闭
    bool door_closed = true;

    // 伺服是否准备好
    bool servo_ready = true;

    // 是否检测到晶圆
    bool wafer_present = true;

    // 腔室是否准备好
    bool chamber_ready = true;
};

// ======================================
// 2. PLC 输出及状态信号
// ======================================

struct OutputSignals {

    // 启动搬运请求
    bool start = false;

    // 搬运正在执行
    bool busy = false;

    // 搬运执行完成
    bool done = false;

    // 是否存在报警
    bool alarm = false;
};

// ======================================
// 3. 判断互锁条件
// ======================================

bool transfer_allowed(
    const InputSignals& input
) {

    return input.door_closed
        && input.servo_ready
        && input.wafer_present
        && input.chamber_ready;
}

// ======================================
// 4. 打印设备状态
// ======================================

void print_status(
    const OutputSignals& output
) {

    std::cout
        << "START=" << output.start
        << " BUSY=" << output.busy
        << " DONE=" << output.done
        << " ALARM=" << output.alarm
        << '\n';
}

// ======================================
// 5. 模拟一次设备搬运
// ======================================

void transfer(
    const InputSignals& input,
    OutputSignals& output
) {

    // 初始化本次动作的状态
    output = OutputSignals{};

    // 第一步：互锁检查
    if (!transfer_allowed(input)) {

        output.alarm = true;

        std::cout
            << "ERR INTERLOCK\n";

        print_status(output);

        return;
    }

    // 第二步：发送启动信号
    output.start = true;

    std::cout << "Start transfer\n";

    print_status(output);

    // 第三步：模拟设备接受命令
    output.busy = true;
    output.start = false;

    print_status(output);

    // 第四步：模拟设备动作
    std::this_thread::sleep_for(
        std::chrono::milliseconds(1000)
    );

    // 第五步：模拟设备反馈完成
    output.busy = false;
    output.done = true;

    std::cout << "Transfer completed\n";

    print_status(output);
}

// ======================================
// 6. 主函数
// ======================================

int main() {

    InputSignals input;
    OutputSignals output;

    // 测试1：正常搬运
    std::cout
        << "\n=== Test 1: Normal ===\n";

    transfer(input, output);

    // 测试2：安全门未关闭
    std::cout
        << "\n=== Test 2: Door open ===\n";

    input.door_closed = false;

    transfer(input, output);

    // 测试3：没有检测到晶圆
    std::cout
        << "\n=== Test 3: No wafer ===\n";

    input.door_closed = true;
    input.wafer_present = false;

    transfer(input, output);

    // 测试4：恢复正常条件
    std::cout
        << "\n=== Test 4: Recovery ===\n";

    input.wafer_present = true;

    transfer(input, output);

    return 0;
}
