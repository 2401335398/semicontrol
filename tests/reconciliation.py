"""第31课。使用真正的 TCP 服务端、PTY 和项目内的模拟器，不接触硬件。"""
import os
import pty
import select
import socket
import subprocess
import sys
import threading
import time
from contextlib import contextmanager
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from protocol import reply
from robot import Robot, COMMAND, START, STATUS, ALARM, RUNNING, FAULT, IDLE


class TestArm(Robot):
    """只在测试进程注入结果。慢速模式由事件控制，避免猜测硬件的完成时刻。"""
    def __init__(self, mode):
        self.finish = threading.Event()
        self.mode = mode
        super().__init__(duration=1, clock=lambda: 2 if self.finish.is_set() else 0)

    def write(self, address, value):
        super().write(address, value)
        if (address, value) != (COMMAND, START) or self.reg[STATUS] != RUNNING:
            return
        if self.mode == 'slow' and self.finish.is_set():
            self.finish_at = self.clock()  # 后续返程立即完成
        if self.mode == 'fault':
            self.reg[STATUS] = FAULT  # 启动后原地报警，位置寄存器保持不变
            self.reg[ALARM] = 1
        elif self.mode == 'unknown':
            self.reg[STATUS] = IDLE  # START 后出现意外状态，不能走普通 RESET


def serve_device(master, arm, stop):
    buf = bytearray()
    while not stop.is_set():
        if not select.select([master], [], [], 0.02)[0]:
            continue
        buf.extend(os.read(master, 256))
        while len(buf) >= 8:
            out = reply(arm, bytes(buf[:8]))
            del buf[:8]
            while out:
                out = out[os.write(master, out):]


@contextmanager
def server(exe, mode):
    master, slave = pty.openpty()
    arm, stop = TestArm(mode), threading.Event()
    worker = threading.Thread(target=serve_device, args=(master, arm, stop), daemon=True)
    worker.start()
    env = dict(os.environ, SEMICONTROL_INTERLOCK='1' if mode else '0',
               SEMICONTROL_R1_PORT=os.ttyname(slave) if mode else '')
    try:
        with subprocess.Popen([exe, '0'], stdout=subprocess.PIPE, text=True, env=env) as proc:
            try:
                if not select.select([proc.stdout], [], [], 5)[0]:
                    raise TimeoutError('server startup')
                ready = proc.stdout.readline().strip()
                assert ready.startswith('READY '), ready
                port = int(ready.rsplit(':', 1)[1])
                with socket.create_connection(('127.0.0.1', port), timeout=3) as conn, \
                        conn.makefile('rb') as reader:
                    def ask(cmd, expected=None):
                        conn.sendall((cmd + '\n').encode())
                        result = reader.readline().decode().strip()
                        if expected is not None and result != expected:
                            raise AssertionError((cmd, result, expected))
                        return result
                    yield ask, arm
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        raise
            assert proc.returncode == 0, proc.returncode
    finally:
        stop.set()
        worker.join(timeout=1)
        os.close(master)
        os.close(slave)


def wait_for(ask, cmd, expected):
    deadline = time.monotonic() + 7
    while True:
        result = ask(cmd)
        if result == expected:
            return
        if time.monotonic() >= deadline:
            raise AssertionError((cmd, result, expected))
        time.sleep(0.025)


def frozen(ask, number):
    ask('WAFER W001', f'OK W001 position=A reserved_by={number} uncertain=1')
    ask('STATION A', f'OK A wafer=W001 reserved_by={number}')
    ask('STATION B', f'OK B wafer=EMPTY reserved_by={number}')


def run(exe):
    with server(exe, '') as (ask, _):
        ask('PENDING R1', 'ERR INTERLOCK_DISABLED')
        ask('RECONCILE R1 1 W001 A', 'ERR INTERLOCK_DISABLED')

    for mode, result, actual in [('slow', 'TIMEOUT', 'B'), ('fault', 'FAILED', 'A'),
                                 ('unknown', 'UNKNOWN', None)]:
        with server(exe, mode) as (ask, arm):
            ask('PENDING R1', 'OK NONE')
            ask('PENDING R99', 'ERR NO_DEVICE')
            ask('RECONCILE R1 W001 B', 'ERR SYNTAX')
            ask('SUBMIT R1 W001 A B', 'OK TASK 1')
            wait_for(ask, 'STATUS R1', f'OK R1:FAULT:1:{result}')
            pending = 'OK R1 task=1 wafer=W001 from=A to=B observed='
            ask('PENDING R1', pending + 'UNKNOWN')
            ask('RECONCILE R1 1 W001 B', 'ERR RECOVERY_REQUIRED')
            ask('SUBMIT R2 W001 A B', 'ERR WAFER_UNCERTAIN')
            ask('SUBMIT R2 W002 C B', 'ERR TARGET_RESERVED')
            frozen(ask, 1)
            if mode == 'unknown':
                ask('RESET R1', 'ERR MANUAL_RECOVERY_REQUIRED')
                frozen(ask, 1)
                print('PASS UNKNOWN -> remains reserved')
                continue
            if mode == 'slow':
                ask('RESET R1', 'OK RECOVERY')
                wait_for(ask, 'RECOVERY R1', 'OK R1:DEVICE_STILL_RUNNING')
                ask('RECONCILE R1 1 W001 B', 'ERR RECOVERY_REQUIRED')
                frozen(ask, 1)
                arm.finish.set()  # 在服务端已超时后，允许机械臂真正到达 B
            ask('RESET R1', 'OK RECOVERY')
            wait_for(ask, 'RECOVERY R1', 'OK R1:RECOVERED')
            ask('PENDING R1', pending + actual)
            ask('SUBMIT R1 W001 A B', 'ERR RECONCILIATION_REQUIRED')
            ask('RECONCILE R1 99 W001 B', 'ERR TASK_MISMATCH')
            ask('RECONCILE R1 1 W002 B', 'ERR WAFER_MISMATCH')
            ask('RECONCILE R1 1 W001 D', 'ERR INVALID_POSITION')
            wrong = 'A' if actual == 'B' else 'B'
            ask('RECONCILE R1 1 W001 ' + wrong, 'ERR POSITION_MISMATCH')
            frozen(ask, 1)
            confirm = 'RECONCILE R1 1 W001 ' + actual
            ask(confirm, 'OK RECONCILED R1 task=1 wafer=W001 position=' + actual)
            ask(confirm, 'ERR NO_PENDING')
            ask('PENDING R1', 'OK NONE')
            ask('STATUS R1', 'OK R1:IDLE:1:' + result)
            ask('WAFER W001', f'OK W001 position={actual} reserved_by=0 uncertain=0')
            ask('STATION ' + actual, f'OK {actual} wafer=W001 reserved_by=0')
            ask('STATION ' + wrong, f'OK {wrong} wafer=EMPTY reserved_by=0')
            ask('STATION C', 'OK C wafer=W002 reserved_by=0')
            assert 'completed=0 ' in ask('STATS')
            # 同一设备再次受理。旧确认不能解除新任务的锁。
            ask(f'SUBMIT R1 W001 {actual} {wrong}', 'OK TASK 2')
            if mode == 'fault':
                wait_for(ask, 'STATUS R1', 'OK R1:FAULT:2:FAILED')
                ask(confirm, 'ERR TASK_MISMATCH')
                frozen(ask, 2)
            else:
                wait_for(ask, 'STATUS R1', 'OK R1:IDLE:2:DONE')
                ask('WAFER W001', 'OK W001 position=A reserved_by=0 uncertain=0')
            print(f'PASS {result} -> {actual}, ownership, stale commands and next task')


def practice(exe, mode):
    """先演示故障，再把命令行交给学习者。只使用测试进程的 PTY。"""
    with server(exe, mode) as (ask, arm):
        def show(cmd):
            print('> ' + cmd)
            print(ask(cmd))

        print('第 31 课 · 虚拟机械臂 | W001 从 A 出发，目的地为 B')
        show('WAFER W001')
        show('SUBMIT R1 W001 A B')
        result = 'TIMEOUT' if mode == 'slow' else 'FAILED'
        print('等待原任务返回结果…')
        wait_for(ask, 'STATUS R1', 'OK R1:FAULT:1:' + result)
        show('STATUS R1')
        show('WAFER W001')
        show('PENDING R1')
        if mode == 'slow':
            print('先试一次过早复位。模拟器尚在运行。')
            show('RESET R1')
            wait_for(ask, 'RECOVERY R1', 'OK R1:DEVICE_STILL_RUNNING')
            show('RECOVERY R1')
            arm.finish.set()
        print('现在模拟器已停止运动。请观察恢复后还有哪些资源被预占。')
        show('RESET R1')
        wait_for(ask, 'RECOVERY R1', 'OK R1:RECOVERED')
        for cmd in ('RECOVERY R1', 'STATUS R1', 'WAFER W001', 'STATIONS'):
            show(cmd)
        print('轮到你了。请先输入 PENDING R1，查看 observed。')
        print('再输入 RECONCILE R1 1 W001 <位置>，用 A 或 B 替换 <位置>。')
        print('用 WAFER W001、STATIONS 和 STATUS R1 验证。输入 quit 结束。')
        passed = False
        while True:
            try:
                command = input('SemiControl> ').strip()
            except (EOFError, KeyboardInterrupt):
                break
            if command.lower() == 'quit':
                break
            if not command:
                continue
            response = ask(command)
            print(response)
            if response == 'ERR POSITION_MISMATCH':
                print('确认位置与恢复快照不一致。请查 PENDING R1 和 STATIONS。')
            if response.startswith('OK RECONCILED') and not passed:
                pos = 'B' if mode == 'slow' else 'A'
                other = 'A' if pos == 'B' else 'B'
                ask('PENDING R1', 'OK NONE')
                ask('WAFER W001', f'OK W001 position={pos} reserved_by=0 uncertain=0')
                ask('STATION ' + pos, f'OK {pos} wafer=W001 reserved_by=0')
                ask('STATION ' + other, f'OK {other} wafer=EMPTY reserved_by=0')
                ask('STATUS R1', 'OK R1:IDLE:1:' + result)
                passed = True
                print('通过！晶圆和两工位记录一致，三项预占已解除，原搬运结果仍然保留。')
                print('想一想，重复发送刚才的确认命令会怎样？')


if __name__ == '__main__':
    if len(sys.argv) == 2:
        run(sys.argv[1])
    elif len(sys.argv) == 4 and sys.argv[2] == '--practice' and sys.argv[3] in ('slow', 'fault'):
        practice(sys.argv[1], sys.argv[3])
    else:
        raise SystemExit('Usage: python3 tests/reconciliation.py <executable> [--practice slow|fault]')
