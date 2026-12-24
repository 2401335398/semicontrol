
#include "modbus.hpp"

#include <stdexcept>
#include <string>

namespace semi::modbus {

// ==================== CRC 校验 ====================

// CRC-16/MODBUS 标准算法
std::uint16_t crc16(const Frame& data) {

    std::uint16_t crc = 0xFFFF;

    for (std::uint8_t byte : data) {

        crc ^= byte;

        for (int i = 0; i < 8; ++i) {

            if ((crc & 0x0001) != 0) {

                crc = (crc >> 1) ^ 0xA001;

            } else {

                crc >>= 1;
            }
        }
    }

    return crc;
}

// 将 CRC 添加到报文末尾
// Modbus RTU 的 CRC 采用低字节在前
void append_crc(Frame& frame) {

    const auto crc = crc16(frame);

    frame.push_back(
        static_cast<std::uint8_t>(crc & 0xFF)
    );

    frame.push_back(
        static_cast<std::uint8_t>(crc >> 8)
    );
}

// 检查接收到的报文是否通过 CRC 校验
bool check_crc(const Frame& frame) {

    if (frame.size() < 4) {
        return false;
    }

    const auto n = frame.size();

    // 去掉最后两个 CRC 字节
    const Frame data(
        frame.begin(),
        frame.end() - 2
    );

    const auto calculated = crc16(data);

    // 将收到的两个 CRC 字节组合为16位整数
    const auto received =
        static_cast<std::uint16_t>(
            frame[n - 2] |
            (
                static_cast<std::uint16_t>(
                    frame[n - 1]
                ) << 8
            )
        );

    return calculated == received;
}

// 匿名命名空间：内部辅助函数不对外暴露
namespace {

// ==================== 编码与解码 ====================

// 将16位整数拆成两个字节
// 寄存器字段使用大端编码
void append_u16(
    Frame& frame,
    std::uint16_t value
) {

    // 高字节
    frame.push_back(
        static_cast<std::uint8_t>(value >> 8)
    );

    // 低字节
    frame.push_back(
        static_cast<std::uint8_t>(value & 0xFF)
    );
}

// 从指定位置读取两个字节，组合为16位整数
std::uint16_t read_u16(
    const Frame& frame,
    std::size_t pos
) {

    return static_cast<std::uint16_t>(
        (
            static_cast<std::uint16_t>(
                frame.at(pos)
            ) << 8
        )
        | frame.at(pos + 1)
    );
}

// ==================== 参数校验 ====================

void check_slave(std::uint8_t slave) {

    if (slave < 1 || slave > 247) {

        throw std::invalid_argument(
            "Invalid slave address"
        );
    }
}

void check_count(std::uint16_t count) {

    if (count < 1 || count > 125) {

        throw std::invalid_argument(
            "Invalid register count"
        );
    }
}

// 读取响应和写入响应共有的校验逻辑
void check_response(
    const Frame& frame,
    std::uint8_t slave,
    std::uint8_t function
) {

    // 1. 检查报文长度
    if (frame.size() < 5 || frame.size() > 256) {

        throw std::runtime_error(
            "Invalid response length"
        );
    }

    // 2. 检查 CRC
    if (!check_crc(frame)) {

        throw std::runtime_error(
            "CRC mismatch"
        );
    }

    // 3. 检查设备地址
    if (frame[0] != slave) {

        throw std::runtime_error(
            "Slave address mismatch"
        );
    }

    // 4. 检查是否为 Modbus 异常响应
    // 例如正常功能码03，异常功能码83
    if (frame[1] == (function | 0x80)) {

        if (frame.size() != 5) {

            throw std::runtime_error(
                "Invalid exception response"
            );
        }

        throw std::runtime_error(
            "Modbus exception code: "
            + std::to_string(frame[2])
        );
    }

    // 5. 检查正常功能码
    if (frame[1] != function) {

        throw std::runtime_error(
            "Function code mismatch"
        );
    }
}

} // 匿名命名空间

// ==================== 请求构造 ====================

// 03：读取保持寄存器
Frame build_read_request(
    std::uint8_t slave,
    std::uint16_t address,
    std::uint16_t count
) {

    check_slave(slave);

    check_count(count);

    // 防止寄存器地址范围溢出
    if (
        static_cast<std::uint32_t>(address)
        + count > 65536u
    ) {

        throw std::invalid_argument(
            "Register address overflow"
        );
    }

    // 设备地址 + 功能码
    Frame frame{slave, 0x03};

    // 起始地址
    append_u16(frame, address);

    // 读取数量
    append_u16(frame, count);

    // CRC
    append_crc(frame);

    return frame;
}

// 06：写入单个保持寄存器
Frame build_write_request(
    std::uint8_t slave,
    std::uint16_t address,
    std::uint16_t value
) {

    check_slave(slave);

    Frame frame{slave, 0x06};

    append_u16(frame, address);

    append_u16(frame, value);

    append_crc(frame);

    return frame;
}

// ==================== 响应解析 ====================

// 解析03功能码响应
std::vector<std::uint16_t> parse_read_response(
    const Frame& frame,
    std::uint8_t slave,
    std::uint16_t count
) {

    check_slave(slave);

    check_count(count);

    // 公共校验
    check_response(frame, slave, 0x03);

    // 每个寄存器占两个字节
    const std::size_t expected_bytes =
        static_cast<std::size_t>(count) * 2;

    // 检查响应中的字节数量
    if (frame[2] != expected_bytes) {

        throw std::runtime_error(
            "Byte count mismatch"
        );
    }

    // 地址1字节 + 功能码1字节 + 字节数1字节
    // + 寄存器数据 + CRC2字节
    if (frame.size() != expected_bytes + 5) {

        throw std::runtime_error(
            "Read response length mismatch"
        );
    }

    std::vector<std::uint16_t> registers;

    registers.reserve(count);

    // 逐个解析寄存器
    for (std::size_t i = 0; i < count; ++i) {

        registers.push_back(
            read_u16(frame, 3 + i * 2)
        );
    }

    return registers;
}

// 解析06功能码响应
void parse_write_response(
    const Frame& frame,
    std::uint8_t slave,
    std::uint16_t address,
    std::uint16_t value
) {

    check_slave(slave);

    check_response(frame, slave, 0x06);

    // 06正常响应固定为8字节
    if (frame.size() != 8) {

        throw std::runtime_error(
            "Write response length mismatch"
        );
    }

    // 正常响应应回显写入地址和数值
    if (
        read_u16(frame, 2) != address ||
        read_u16(frame, 4) != value
    ) {

        throw std::runtime_error(
            "Write response echo mismatch"
        );
    }
}

} // namespace semi::modbus