"""Real TCP integration test; no external packages needed."""
import socket
import subprocess
import sys
import time


def run(executable):
    proc = subprocess.Popen([executable, '0', '1', '1', '700'], stdout=subprocess.PIPE, text=True)
    try:
        ready = proc.stdout.readline().strip()
        assert ready.startswith('READY '), ready
        port = int(ready.rsplit(':', 1)[1])
        with socket.create_connection(('127.0.0.1', port), timeout=3) as a, \
             socket.create_connection(('127.0.0.1', port), timeout=3) as b:
            with a.makefile('rb') as ar, b.makefile('rb') as br:
                def ask(sock, reader, line):
                    sock.sendall((line + '\n').encode())
                    return reader.readline().decode().strip()
                a.sendall(b'PI')
                a.sendall(b'NG\nLIST\n')
                assert ar.readline().strip() == b'OK PONG'
                assert len(ar.readline().split()) == 9

                # 测试 HELP 正常指令
                assert ask(a, ar, 'HELP') == 'OK COMMANDS PING LIST STATS STATUS SUBMIT FAULT RESET RECOVERY WAFER WAFERS STATION STATIONS PENDING RECONCILE HELP'

                # 测试 HELP 携带多余参数
                assert ask(a, ar, 'HELP R1') == 'ERR SYNTAX'

                # 测试指令大小写
                assert ask(a, ar, 'help') == 'ERR SYNTAX'

                assert ask(a, ar, 'SUBMIT R1 W001 PORT1 CHAMBER1') == 'OK TASK 1'
                # Wait until the single worker takes R1, then fill the one-slot queue.
                deadline = time.monotonic() + 2
                while ':RUNNING:' not in ask(b, br, 'STATUS R1'):
                    assert time.monotonic() < deadline
                    time.sleep(.01)
                assert ask(b, br, 'SUBMIT R1 W002 P1 P2') == 'ERR DEVICE_UNAVAILABLE'
                assert ask(b, br, 'SUBMIT R2 W002 P1 P2') == 'OK TASK 2'
                assert ask(a, ar, 'SUBMIT R3 W003 P1 P2') == 'ERR QUEUE_FULL'
                assert ask(a, ar, 'FAULT R4') == 'OK ALARM SIMULATED_FAULT'
                assert ask(a, ar, 'SUBMIT R4 W004 P1 P2') == 'ERR DEVICE_UNAVAILABLE'
                assert ask(a, ar, 'RESET R4') == 'OK RESET'
                assert ask(b, br, 'STATUS R99') == 'ERR NO_DEVICE'
                assert ask(a, ar, 'SUBMIT R4 W004 P1 P1') == 'ERR SAME_POSITION'
                assert ask(a, ar, 'SUBMIT R4') == 'ERR SYNTAX'
                deadline = time.monotonic() + 4
                while ':DONE' not in ask(a, ar, 'STATUS R2'):
                    assert time.monotonic() < deadline
                    time.sleep(.05)
                assert ask(a, ar, 'STATS') == 'OK queued=0 completed=2 rejected=3'
                with socket.create_connection(('127.0.0.1', port), timeout=3) as c:
                    c.sendall(b'x' * 4097)
                    assert c.recv(1) == b''
                # Shutdown must drain this accepted job before process exit.
                assert ask(b, br, 'SUBMIT R5 W005 P1 P2') == 'OK TASK 3'
        proc.terminate()
        assert proc.wait(timeout=4) == 0
        assert 'STOP:' in proc.stdout.read()
        print('PASS: TCP framing, multi-client access, queue limit, device exclusion, fault/reset, status, oversized input and shutdown')
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()


if __name__ == '__main__':
    run(sys.argv[1])
