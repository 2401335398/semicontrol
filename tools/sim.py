
"""
通过 PTY 创建虚拟串口，
连接 C++ 上位机和 Python 虚拟机械臂。
"""

import os
import pty
import select
import subprocess
import sys
import time

from pathlib import Path
from robot import Robot
from protocol import reply

# ==================== 选择测试模式 ====================

mode = sys.argv[1] if len(sys.argv) > 1 else 'normal'

if mode not in ('normal', 'fault', 'slow'):

    raise SystemExit(
        'choose normal / fault / slow'
    )

# slow模式下，动作需要5秒完成
# 其他模式需要1秒
robot = Robot(
    duration=5 if mode == 'slow' else 1
)

# ==================== 创建虚拟串口 ====================

master, slave = pty.openpty()

# 获取Slave设备路径，例如 /dev/pts/3
slave_path = os.ttyname(slave)

# 项目根目录
root = Path(__file__).resolve().parents[1]

# CMake编译后的C++程序
exe = root / 'build' / 'robot_demo'

try:

    # 启动C++上位机
    with subprocess.Popen([
        str(exe),
        slave_path,
        mode
    ]) as proc:

        # 接收缓冲区
        buf = bytearray()

        # 防止测试程序永久运行
        stop = time.monotonic() + 8

        # ==================== 事件循环 ====================

        while proc.poll() is None:

            if time.monotonic() > stop:

                proc.kill()

                raise RuntimeError(
                    'demo stalled'
                )

            # 推进机械臂状态
            robot.tick()

            # 等待Master端可读
            # 最多等待20毫秒
            readable = select.select(
                [master],
                [],
                [],
                0.02
            )[0]

            if not readable:

                continue

            # 读取字节并追加到缓冲区
            buf.extend(
                os.read(master, 256)
            )

            # 本实验只处理固定8字节的03/06请求
            while len(buf) >= 8:

                request = bytes(buf[:8])

                del buf[:8]

                # 解析请求并执行设备操作
                response = reply(
                    robot,
                    request
                )

                # 可选：打印完整通信报文
                if os.getenv('TRACE') == '1':

                    print(
                        'TX',
                        request.hex(' '),
                        'RX',
                        response.hex(' '),
                        flush=True
                    )

                # 处理部分写入
                while response:

                    n = os.write(
                        master,
                        response
                    )

                    if n <= 0:

                        raise RuntimeError(
                            'PTY write made no progress'
                        )

                    response = response[n:]

        # 检查C++程序退出状态
        if proc.returncode:

            raise SystemExit(
                proc.returncode
            )

finally:

    # 无论是否发生异常都关闭FD
    os.close(master)

    os.close(slave)