
import os
import pty
import select
import sys

from robot import Robot
from protocol import reply

def main():

    # 支持正常速度和慢速设备实验
    mode = sys.argv[1] if len(sys.argv) > 1 else "normal"

    if mode not in ("normal", "slow"):
        raise ValueError("invalid mode")

    duration = 5.0 if mode == "slow" else 1.0

    robot = Robot(duration=duration)

    # 创建虚拟串口对
    master_fd, slave_fd = pty.openpty()

    slave_path = os.ttyname(slave_fd)

    buffer = bytearray()

    print(
        f"DEVICE READY {slave_path}",
        flush=True
    )

    try:

        while True:

            # 推进设备内部状态
            robot.tick()

            # 等待串口数据
            readable, _, _ = select.select(
                [master_fd],
                [],
                [],
                0.02
            )

            if not readable:
                continue

            data = os.read(
                master_fd,
                4096
            )

            if not data:
                break

            buffer.extend(data)

            # 当前只支持03和06的固定8字节请求
            while len(buffer) >= 8:

                request = bytes(buffer[:8])

                del buffer[:8]

                print(
                    "RX:",
                    request.hex(" "),
                    flush=True
                )

                response = reply(robot, request)

                if not response:
                    continue

                # 处理部分写入
                remaining = memoryview(response)

                while remaining:

                    n = os.write(
                        master_fd,
                        remaining
                    )

                    if n <= 0:
                        raise RuntimeError(
                            "PTY write failed"
                        )

                    remaining = remaining[n:]

                print(
                    "TX:",
                    response.hex(" "),
                    flush=True
                )

    except KeyboardInterrupt:

        print("\nDevice stopped")

    finally:

        os.close(master_fd)

        os.close(slave_fd)

if __name__ == "__main__":

    main()