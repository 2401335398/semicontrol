import socket
import subprocess
import sys
import time


# ========================================
# 1. 发送命令并接收响应
# ========================================

def ask(sock, reader, command):

    # 发送 TCP 指令
    sock.sendall((command + "\n").encode())

    # 读取服务端返回的一行数据
    result = reader.readline().strip()

    print(f"> {command}", flush=True)
    print(f"< {result}", flush=True)

    return result


# ========================================
# 2. 检查实际结果是否符合预期
# ========================================

def expect(sock, reader, command, expected):

    actual = ask(sock, reader, command)

    assert actual == expected, (
        f"\n命令: {command}"
        f"\n预期: {expected}"
        f"\n实际: {actual}"
    )


# ========================================
# 3. 等待任务进入指定状态
# ========================================

def wait_task(sock, reader, task_id,
              state, timeout=8):

    deadline = time.monotonic() + timeout

    while time.monotonic() < deadline:

        result = ask(
            sock,
            reader,
            f"TASK {task_id}"
        )

        prefix = f"OK TASK {task_id} {state} "

        if result.startswith(prefix):
            return result

        time.sleep(0.05)

    raise AssertionError(
        f"任务 {task_id} 未进入 {state} 状态"
    )


# ========================================
# 4. 启动服务端
# ========================================

def main():

    # 获取 C++ 可执行文件路径
    executable = sys.argv[1]

    # 端口0：由操作系统自动分配端口
    # 1个工作线程
    # 队列容量4
    # 每次搬运耗时3秒
    proc = subprocess.Popen(
        [executable, "0", "1", "4", "3000"],
        stdout=subprocess.PIPE,
        text=True
    )

    try:

        # 读取服务端启动信息
        ready = proc.stdout.readline().strip()

        print(ready)

        assert ready.startswith("READY ")

        # 从 READY 信息中提取端口
        port = int(ready.rsplit(":", 1)[1])

        # 建立 TCP 连接
        with socket.create_connection(
            ("127.0.0.1", port),
            timeout=5
        ) as sock:

            with sock.makefile("r") as reader:

                # =========================
                # 5. 基础功能测试
                # =========================

                expect(
                    sock, reader,
                    "PING",
                    "OK PONG"
                )

                expect(
                    sock, reader,
                    "HISTORY",
                    "OK HISTORY"
                )

                expect(
                    sock, reader,
                    "TASK 999",
                    "ERR NO_TASK"
                )

                expect(
                    sock, reader,
                    "TASK abc",
                    "ERR INVALID_ID"
                )

                expect(
                    sock, reader,
                    "TASK -1",
                    "ERR INVALID_ID"
                )

                expect(
                    sock, reader,
                    "TASK 0",
                    "ERR INVALID_ID"
                )

                expect(
                    sock, reader,
                    "CANCEL 999",
                    "ERR NO_TASK"
                )

                # =========================
                # 6. 提交第一个任务
                # =========================

                expect(
                    sock, reader,
                    "SUBMIT R1 W001 PORT1:SLOT01 CHAMBER1",
                    "OK TASK 1"
                )

                # 等待 Task 1 占用工作线程
                wait_task(
                    sock, reader,
                    1, "RUNNING"
                )

                # 运行中的任务不能取消
                expect(
                    sock, reader,
                    "CANCEL 1",
                    "ERR NOT_QUEUED"
                )

                # =========================
                # 7. 提交第二个任务
                # =========================

                expect(
                    sock, reader,
                    "SUBMIT R2 W002 PORT1:SLOT02 CHAMBER2",
                    "OK TASK 2"
                )

                # 第二个任务应该正在排队
                expect(
                    sock, reader,
                    "TASK 2",
                    "OK TASK 2 QUEUED R2 W002 "
                    "PORT1:SLOT02 CHAMBER2"
                )

                # =========================
                # 8. 测试设备互锁
                # =========================

                # CHAMBER1 正在被搬运任务使用
                expect(
                    sock, reader,
                    "SETCHAMBER CHAMBER1 FAULT",
                    "ERR CHAMBER_BUSY"
                )

                # CHAMBER2 已经被排队任务预订
                expect(
                    sock, reader,
                    "SETCHAMBER CHAMBER2 FAULT",
                    "ERR CHAMBER_BUSY"
                )

                # CHAMBER5 与当前任务无关
                expect(
                    sock, reader,
                    "SETCHAMBER CHAMBER5 FAULT",
                    "OK CHAMBER5 FAULT"
                )

                # =========================
                # 9. 取消第二个任务
                # =========================

                expect(
                    sock, reader,
                    "CANCEL 2",
                    "OK CANCELLED 2"
                )

                # 查询取消后的任务记录
                expect(
                    sock, reader,
                    "TASK 2",
                    "OK TASK 2 CANCELLED R2 W002 "
                    "PORT1:SLOT02 CHAMBER2"
                )

                # 检查机器人是否恢复空闲
                expect(
                    sock, reader,
                    "STATUS R2",
                    "OK R2:IDLE:2:CANCELLED"
                )

                # 检查晶圆是否保持原位
                expect(
                    sock, reader,
                    "LOCATE W002",
                    "OK W002 PORT1:SLOT02"
                )

                # 不能重复取消
                expect(
                    sock, reader,
                    "CANCEL 2",
                    "ERR NOT_QUEUED"
                )

                # =========================
                # 10. 检查目标位置是否释放
                # =========================

                expect(
                    sock, reader,
                    "SETCHAMBER CHAMBER2 FAULT",
                    "OK CHAMBER2 FAULT"
                )

                expect(
                    sock, reader,
                    "SETCHAMBER CHAMBER2 READY",
                    "OK CHAMBER2 READY"
                )

                # =========================
                # 11. 等待第一个任务完成
                # =========================

                wait_task(
                    sock, reader,
                    1, "DONE"
                )

                expect(
                    sock, reader,
                    "LOCATE W001",
                    "OK W001 CHAMBER1"
                )

                # 已完成任务不能取消
                expect(
                    sock, reader,
                    "CANCEL 1",
                    "ERR NOT_QUEUED"
                )

                # =========================
                # 12. 查询历史记录
                # =========================

                expect(
                    sock, reader,
                    "HISTORY",
                    "OK HISTORY"
                    " | 2 CANCELLED R2 W002 "
                    "PORT1:SLOT02 CHAMBER2"
                    " | 1 DONE R1 W001 "
                    "PORT1:SLOT01 CHAMBER1"
                )

                # =========================
                # 13. 重新提交被取消的任务
                # =========================

                expect(
                    sock, reader,
                    "SUBMIT R2 W002 PORT1:SLOT02 CHAMBER2",
                    "OK TASK 3"
                )

                wait_task(
                    sock, reader,
                    3, "DONE"
                )

                expect(
                    sock, reader,
                    "LOCATE W002",
                    "OK W002 CHAMBER2"
                )

                # 检查任务统计
                expect(
                    sock, reader,
                    "STATS",
                    "OK queued=0 completed=2 rejected=0"
                )

        print("\nAll task management tests passed!")

    finally:

        # 无论测试成功还是失败
        # 都需要关闭服务端进程
        if proc.poll() is None:

            proc.terminate()

            try:
                proc.wait(timeout=10)

            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()


if __name__ == "__main__":
    main()