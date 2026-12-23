
#pragma once

#include <cstdint>
#include <vector>

namespace semi::modbus {

// Modbus 报文，本质上就是一个字节数组
using Frame = std::vector<std::uint8_t>;

// CRC16 校验相关接口
std::uint16_t crc16(const Frame& data);

void append_crc(Frame& frame);

bool check_crc(const Frame& frame);

// 构造 03 功能码请求：读取保持寄存器
Frame build_read_request(
    std::uint8_t slave,
    std::uint16_t address,
    std::uint16_t count
);

// 构造 06 功能码请求：写入单个保持寄存器
Frame build_write_request(
    std::uint8_t slave,
    std::uint16_t address,
    std::uint16_t value
);

// 解析读取响应，返回寄存器数值
std::vector<std::uint16_t> parse_read_response(
    const Frame& frame,
    std::uint8_t slave,
    std::uint16_t count
);

// 校验写入响应是否与请求一致
void parse_write_response(
    const Frame& frame,
    std::uint8_t slave,
    std::uint16_t address,
    std::uint16_t value
);

}