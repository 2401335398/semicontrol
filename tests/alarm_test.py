import select
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def run(executable):
    # 使用端口 0，让系统分配空闲端口；独立目录避免影响原日志。
    executable = str(Path(executable).resolve())
    with tempfile.TemporaryDirectory() as workdir:
        server = subprocess.Popen(
            [executable, "0", "1", "4", "500"],
            stdout=subprocess.PIPE, text=True, cwd=workdir
        )
        try:
            if not select.select([server.stdout], [], [], 5)[0]:
                raise RuntimeError("Server startup timeout")
            ready = server.stdout.readline().strip()
            assert ready.startswith("READY 127.0.0.1:"), ready
            port = int(ready.rsplit(":", 1)[1])

            with socket.create_connection(("127.0.0.1", port), timeout=5) as sock:
                with sock.makefile("rb") as reader:
                    def ask(command):
                        sock.sendall((command + "\n").encode())
                        reply = reader.readline()
                        assert reply, "Server disconnected"
                        return reply.decode().rstrip("\r\n")

                    def expect(command, expected):
                        actual = ask(command)
                        assert actual == expected, (
                            f"{command}: expected {expected!r}, got {actual!r}"
                        )

                    def wait_task(task_id, state):
                        deadline = time.monotonic() + 5
                        while True:
                            result = ask(f"TASK {task_id}")
                            if result.startswith(f"OK TASK {task_id} {state} "):
                                return
                            assert time.monotonic() < deadline, result
                            time.sleep(0.02)

                    # 1. 普通故障和报警复位。
                    expect("ALARM R1", "OK ALARM R1 NONE")
                    expect("FAULT R1", "OK ALARM SIMULATED_FAULT")
                    expect("STATUS R1", "OK R1:FAULT:0:NONE")
                    expect("ALARM R1", "OK ALARM R1 SIMULATED_FAULT")
                    expect("RESET R1", "OK RESET")
                    expect("ALARM R1", "OK ALARM R1 NONE")
                    print("PASS: simulated fault and reset")

                    # 2. 超时之后必须隔离，不能直接复位。
                    expect("SUBMIT R1 W001 PORT1:SLOT01 CHAMBER1 TIMEOUT", "OK TASK 1")
                    wait_task(1, "RECOVERY_REQUIRED")
                    expect("TASK 1", "OK TASK 1 RECOVERY_REQUIRED R1 W001 PORT1:SLOT01 CHAMBER1")
                    expect("STATUS R1", "OK R1:FAULT:1:TIMEOUT")
                    expect("ALARM R1", "OK ALARM R1 TRANSFER_TIMEOUT")
                    expect("LOCATE W001", "OK W001 UNKNOWN")
                    expect("RESET R1", "ERR RECOVERY_REQUIRED")
                    expect("SUBMIT R2 W002 PORT1:SLOT02 CHAMBER2", "ERR RECOVERY_REQUIRED")
                    expect("SETCHAMBER CHAMBER1 FAULT", "ERR RECOVERY_REQUIRED")
                    print("PASS: timeout and isolation")

                    # 3. 确认晶圆在起点，恢复后重新执行任务。
                    expect("RECOVER R1 SOURCE", "OK RECOVERED R1 PORT1:SLOT01")
                    expect("LOCATE W001", "OK W001 PORT1:SLOT01")
                    expect("TASK 1", "OK TASK 1 FAILED R1 W001 PORT1:SLOT01 CHAMBER1")
                    expect("ALARM R1", "OK ALARM R1 TRANSFER_TIMEOUT")
                    expect("STATUS R1", "OK R1:FAULT:1:TIMEOUT")
                    expect("RESET R1", "OK RESET")
                    expect("ALARM R1", "OK ALARM R1 NONE")
                    expect("STATUS R1", "OK R1:IDLE:1:TIMEOUT")
                    expect("SUBMIT R1 W001 PORT1:SLOT01 CHAMBER1", "OK TASK 2")
                    wait_task(2, "DONE")
                    expect("LOCATE W001", "OK W001 CHAMBER1")
                    print("PASS: source recovery and normal transfer")

                    # 4. 确认晶圆已经到达目标位置。
                    expect("SUBMIT R2 W002 PORT1:SLOT02 CHAMBER2 TIMEOUT", "OK TASK 3")
                    wait_task(3, "RECOVERY_REQUIRED")
                    expect("RECOVER R2 TARGET", "OK RECOVERED R2 CHAMBER2")
                    expect("LOCATE W002", "OK W002 CHAMBER2")
                    expect("TASK 3", "OK TASK 3 FAILED R2 W002 PORT1:SLOT02 CHAMBER2")
                    expect("RESET R2", "OK RESET")
                    expect("STATS", "OK queued=0 completed=1 rejected=0")
                    print("PASS: target recovery and statistics")
        finally:
            # 即使断言失败，也关闭本次测试启动的服务端。
            if server.poll() is None:
                server.terminate()
                try:
                    server.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    server.kill()
                    server.wait()
            server.stdout.close()
    print("PASS: all alarm and recovery tests")


if __name__ == "__main__":
    run(sys.argv[1])
