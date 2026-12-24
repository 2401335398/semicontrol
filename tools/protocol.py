
"""
Modbus RTU 模拟设备协议模块。

本实验只处理：
03：读取保持寄存器
06：写入单个保持寄存器

设备地址固定为1。
"""

from robot import DeviceError

# ==================== CRC 编码 ====================

def frame(data):

    crc = 0xffff

    for byte in data:

        crc ^= byte

        for _ in range(8):

            if crc & 1:

                crc = (crc >> 1) ^ 0xa001

            else:

                crc >>= 1

    # CRC低字节在前
    return data + crc.to_bytes(2, 'little')

# ==================== 请求处理 ====================

def reply(robot, request):

    # 检查报文长度、设备地址和CRC
    if (
        len(request) != 8
        or request[0] != 1
        or frame(request[:-2]) != request
    ):

        # 非法报文直接丢弃
        return b''

    # 功能码
    fn = request[1]

    # 解析寄存器地址
    address = int.from_bytes(
        request[2:4],
        'big'
    )

    # 对于03表示读取数量
    # 对于06表示写入数值
    arg = int.from_bytes(
        request[4:6],
        'big'
    )

    try:

        # ==================== 写寄存器 ====================

        if fn == 0x06:

            robot.write(address, arg)

            # 06正常响应回显原始请求
            return request

        # ==================== 读寄存器 ====================

        if fn == 0x03:

            values = robot.read(address, arg)

            # 将每个16位寄存器转换为两个字节
            data = b''.join(
                v.to_bytes(2, 'big')
                for v in values
            )

            # 地址 + 功能码 + 数据字节数 + 数据
            response = (
                bytes([1, fn, len(data)])
                + data
            )

            return frame(response)

        # 不支持的功能码
        raise DeviceError(1)

    except DeviceError as error:

        # Modbus异常响应：
        # 设备地址 + 异常功能码 + 异常码 + CRC
        return frame(
            bytes([
                1,
                fn | 0x80,
                error.args[0]
            ])
        )