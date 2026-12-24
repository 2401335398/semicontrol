
#include "serial_port.hpp"

#include <cerrno>
#include <climits>
#include <fcntl.h>
#include <poll.h>
#include <stdexcept>
#include <system_error>
#include <termios.h>
#include <unistd.h>

namespace {

// 检查系统调用是否失败
void check(
    int result,
    const char* operation
) {

    if (result < 0) {

        throw std::system_error(
            errno,
            std::generic_category(),
            operation
        );
    }
}

// 判断是否属于可以重试的错误
bool retry() {

    return errno == EINTR ||
           errno == EAGAIN ||
           errno == EWOULDBLOCK;
}

}

// ==================== 串口初始化 ====================

SerialPort::SerialPort(const char* path)

    : fd_(::open(
        path,
        O_RDWR |
        O_NOCTTY |
        O_NONBLOCK |
        O_CLOEXEC
    )) {

    check(fd_, "open");

    try {

        termios cfg{};

        // 获取当前串口配置
        check(
            tcgetattr(fd_, &cfg),
            "tcgetattr"
        );

        // 原始模式，避免终端处理二进制数据
        cfmakeraw(&cfg);

        // 设置输入波特率
        check(
            cfsetispeed(&cfg, B9600),
            "input speed"
        );

        // 设置输出波特率
        check(
            cfsetospeed(&cfg, B9600),
            "output speed"
        );

        // 清除原有数据位、校验位、停止位
        // 以及硬件流控设置
        cfg.c_cflag &= ~(
            CSIZE |
            PARENB |
            CSTOPB |
            CRTSCTS
        );

        // 8位数据、无校验、1位停止位
        cfg.c_cflag |= CS8 | CLOCAL | CREAD;

        // 非规范模式下的读取参数
        cfg.c_cc[VMIN] = 1;

        cfg.c_cc[VTIME] = 0;

        // 立即应用配置
        check(
            tcsetattr(fd_, TCSANOW, &cfg),
            "tcsetattr"
        );

    } catch (...) {

        // 构造失败时完整对象的析构函数不会执行
        // 因此必须主动关闭已经打开的FD
        ::close(fd_);

        throw;
    }
}

// ==================== 资源释放 ====================

SerialPort::~SerialPort() {

    ::close(fd_);
}

// ==================== 等待 I/O 就绪 ====================

void SerialPort::wait_ready(
    short event,
    Clock::time_point deadline
) {

    for (;;) {

        // 计算当前操作剩余的时间预算
        const auto left =
            std::chrono::ceil<
                std::chrono::milliseconds
            >(
                deadline - Clock::now()
            ).count();

        if (left <= 0) {

            throw std::runtime_error(
                "timeout"
            );
        }

        // poll 只需要监听当前串口FD
        pollfd p{fd_, event, 0};

        int result = ::poll(
            &p,
            1,
            left > INT_MAX
                ? INT_MAX
                : static_cast<int>(left)
        );

        // 被信号中断，重新等待
        if (result < 0 && errno == EINTR) {
            continue;
        }

        check(result, "poll");

        // poll 超时后重新检查 deadline
        if (result == 0) {
            continue;
        }

        // 目标事件已经就绪
        if (p.revents & event) {
            return;
        }

        throw std::runtime_error(
            "serial port closed or unavailable"
        );
    }
}

// ==================== 完整发送 ====================

void SerialPort::write_all(
    const Bytes& bytes,
    Clock::time_point deadline
) {

    std::size_t sent = 0;

    while (sent < bytes.size()) {

        // 等待串口可写
        wait_ready(POLLOUT, deadline);

        // 从尚未发送的位置继续写入
        auto n = ::write(
            fd_,
            bytes.data() + sent,
            bytes.size() - sent
        );

        // 非阻塞I/O暂时不可用，继续等待
        if (n < 0 && retry()) {
            continue;
        }

        check(n < 0 ? -1 : 0, "write");

        if (n == 0) {

            throw std::runtime_error(
                "write made no progress"
            );
        }

        // 更新已经发送的字节数量
        sent += static_cast<std::size_t>(n);
    }
}

// ==================== 精确读取 ====================

SerialPort::Bytes SerialPort::read_exact(
    std::size_t n,
    Clock::time_point deadline
) {

    // 提前分配指定大小的缓冲区
    Bytes buffer(n);

    std::size_t received = 0;

    while (received < n) {

        // 等待串口可读
        wait_ready(POLLIN, deadline);

        // 从缓冲区尚未填充的位置开始写入
        auto got = ::read(
            fd_,
            buffer.data() + received,
            n - received
        );

        if (got < 0 && retry()) {
            continue;
        }

        check(got < 0 ? -1 : 0, "read");

        if (got == 0) {

            throw std::runtime_error(
                "serial port closed"
            );
        }

        // 更新接收进度
        received +=
            static_cast<std::size_t>(got);
    }

    return buffer;
}