
#include "modbus.hpp"

#include <iostream>
#include <stdexcept>

using namespace semi::modbus;

// 自定义断言
void require(
    bool condition,
    const char* message
) {

    if (!condition) {

        throw std::runtime_error(message);
    }
}

// 验证指定操作是否抛出预期异常
template<typename Error, typename Func>
void expect_error(Func func) {

    try {

        func();

    } catch (const Error&) {

        return;
    }

    throw std::runtime_error(
        "Expected error was not thrown"
    );
}

int main() {

    // ==================== 1. CRC测试 ====================

    Frame data{
        0x01, 0x03,
        0x00, 0x01,
        0x00, 0x01
    };

    require(
        crc16(data) == 0xCAD5,
        "CRC failed"
    );

    // CRC16/MODBUS标准测试数据
    Frame standard{
        '1','2','3','4','5',
        '6','7','8','9'
    };

    require(
        crc16(standard) == 0x4B37,
        "Standard CRC failed"
    );

    append_crc(data);

    require(
        data == Frame{
            0x01,0x03,0x00,0x01,
            0x00,0x01,0xD5,0xCA
        },
        "Append CRC failed"
    );

    require(
        check_crc(data),
        "CRC check failed"
    );

    // 故意破坏报文
    data[3] ^= 0x01;

    require(
        !check_crc(data),
        "Corrupted frame accepted"
    );

    require(
        !check_crc(Frame{}),
        "Empty frame accepted"
    );

    require(
        !check_crc(Frame{0x01,0x03,0x00}),
        "Short frame accepted"
    );

    // ==================== 2. 请求构造测试 ====================

    require(
        build_read_request(1, 1, 1) ==
        Frame{
            0x01,0x03,0x00,0x01,
            0x00,0x01,0xD5,0xCA
        },
        "Read request failed"
    );

    const Frame write_response{
        0x01,0x06,0x00,0x03,
        0x00,0x65,0xB9,0xE1
    };

    require(
        build_write_request(1, 3, 101)
        == write_response,
        "Write request failed"
    );

    // ==================== 3. 读取响应测试 ====================

    const Frame read_response{
        0x01,0x03,0x02,
        0x00,0x01,0x79,0x84
    };

    require(
        parse_read_response(
            read_response, 1, 1
        ) == std::vector<std::uint16_t>{1},
        "Read response failed"
    );

    // 一次读取多个寄存器
    Frame multi{
        0x01,0x03,0x04,
        0x00,0x01,
        0x00,0x65
    };

    append_crc(multi);

    require(
        parse_read_response(multi, 1, 2)
        == std::vector<std::uint16_t>{1, 101},
        "Multiple registers failed"
    );

    // ==================== 4. 写入响应测试 ====================

    parse_write_response(
        write_response,
        1,
        3,
        101
    );

    // ==================== 5. 非法参数测试 ====================

    expect_error<std::invalid_argument>([] {

        build_read_request(0, 1, 1);
    });

    expect_error<std::invalid_argument>([] {

        build_write_request(248, 1, 1);
    });

    expect_error<std::invalid_argument>([] {

        build_read_request(1, 1, 0);
    });

    expect_error<std::invalid_argument>([] {

        build_read_request(1, 1, 126);
    });

    expect_error<std::invalid_argument>([] {

        build_read_request(1, 65535, 2);
    });

    // 最后一个寄存器可以正常读取
    (void)build_read_request(1, 65535, 1);

    // ==================== 6. 异常响应测试 ====================

    // CRC错误
    Frame broken = read_response;

    broken[4] ^= 0x01;

    expect_error<std::runtime_error>([&] {

        parse_read_response(broken, 1, 1);
    });

    // 设备地址错误
    expect_error<std::runtime_error>([&] {

        parse_read_response(
            read_response, 2, 1
        );
    });

    // 寄存器数量错误
    expect_error<std::runtime_error>([&] {

        parse_read_response(
            read_response, 1, 2
        );
    });

    // 功能码错误
    expect_error<std::runtime_error>([&] {

        parse_read_response(
            write_response, 1, 1
        );
    });

    // 响应长度错误
    Frame truncated{
        0x01,0x03,0x02,0x00
    };

    append_crc(truncated);

    expect_error<std::runtime_error>([&] {

        parse_read_response(
            truncated, 1, 1
        );
    });

    // Modbus异常响应
    const Frame exception{
        0x01,0x83,0x02,0xC0,0xF1
    };

    expect_error<std::runtime_error>([&] {

        parse_read_response(
            exception, 1, 1
        );
    });

    // 写入数值回显错误
    expect_error<std::runtime_error>([&] {

        parse_write_response(
            write_response, 1, 3, 102
        );
    });

    // 写入地址回显错误
    expect_error<std::runtime_error>([&] {

        parse_write_response(
            write_response, 1, 4, 101
        );
    });

    std::cout
        << "All Modbus tests PASSED\n";

    return 0;
}