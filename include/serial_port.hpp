
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

class SerialPort {

public:

    using Bytes = std::vector<std::uint8_t>;

    // 单调时钟，适合计算超时
    using Clock = std::chrono::steady_clock;

    // 打开并配置串口
    explicit SerialPort(const char* path);

    // RAII：自动关闭串口
    ~SerialPort();

    // 禁止拷贝，防止重复关闭同一个FD
    SerialPort(const SerialPort&) = delete;

    SerialPort& operator=(
        const SerialPort&
    ) = delete;

    // 发送全部字节
    void write_all(
        const Bytes& bytes,
        Clock::time_point deadline
    );

    // 精确读取指定数量的字节
    Bytes read_exact(
        std::size_t n,
        Clock::time_point deadline
    );

private:

    // 串口文件描述符
    int fd_;

    // 等待串口可读或可写
    void wait_ready(
        short event,
        Clock::time_point deadline
    );
};