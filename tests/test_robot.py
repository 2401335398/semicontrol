
import sys
import unittest

from pathlib import Path

# 将tools目录加入Python模块搜索路径
sys.path.insert(
    0,
    str(
        Path(__file__).resolve().parents[1]
        / 'tools'
    )
)

from robot import (
    Robot,
    STATUS,
    TARGET,
    POSITION,
    COMMAND,
    START,
    RESET,
    DONE,
    RUNNING,
    IDLE
)

from protocol import frame, reply

class TestRobot(unittest.TestCase):

    def setUp(self):

        # 使用可控的虚拟时钟
        self.now = 0

        self.arm = Robot(
            clock=lambda: self.now
        )

    # 构造并发送06写入请求
    def write(self, addr, value):

        req = frame(
            bytes([1, 6])
            + addr.to_bytes(2, 'big')
            + value.to_bytes(2, 'big')
        )

        return reply(self.arm, req)

    # ==================== 运行期间禁止写入 ====================

    def test_busy(self):

        self.write(COMMAND, START)

        for a, v in [
            (TARGET, 99),
            (COMMAND, START),
            (COMMAND, RESET)
        ]:

            self.assertEqual(
                self.write(a, v),
                frame(bytes([1, 0x86, 6]))
            )

        # 目标位置不应被修改
        self.assertEqual(
            self.arm.reg[TARGET],
            101
        )

    # ==================== 状态机时间测试 ====================

    def test_clock(self):

        self.write(TARGET, 77)

        self.write(COMMAND, START)

        # 还没有达到完成时间
        self.now = 0.99

        self.assertEqual(
            self.arm.read(STATUS, 1),
            [RUNNING]
        )

        # 达到完成时间
        self.now = 1

        self.assertEqual(
            self.arm.read(STATUS, 1),
            [DONE]
        )

        self.write(COMMAND, RESET)

        self.assertEqual(
            self.arm.reg[STATUS],
            IDLE
        )

        # 复位不能改变工件实际位置
        self.assertEqual(
            self.arm.reg[POSITION],
            77
        )

    # ==================== 读写一致性 ====================

    def test_roundtrip(self):

        self.write(TARGET, 77)

        req = frame(
            bytes([1, 3, 0, TARGET, 0, 1])
        )

        self.assertEqual(
            reply(self.arm, req),
            frame(bytes([1, 3, 2, 0, 77]))
        )

    # ==================== 只读寄存器保护 ====================

    def test_readonly(self):

        self.assertEqual(
            self.write(STATUS, 2),
            frame(bytes([1, 0x86, 2]))
        )

        self.assertEqual(
            self.arm.reg[STATUS],
            IDLE
        )

    # ==================== CRC错误测试 ====================

    def test_bad_crc(self):

        bad = bytearray(
            frame(bytes([1, 6, 0, 0, 0, 1]))
        )

        # 故意破坏CRC
        bad[-1] ^= 1

        self.assertEqual(
            reply(self.arm, bad),
            b''
        )

        # 错误报文不能启动设备
        self.assertEqual(
            self.arm.reg[STATUS],
            IDLE
        )

if __name__ == '__main__':

    unittest.main()