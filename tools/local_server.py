"""测试与压测共用的本机服务进程。使用随机端口、临时日志和纯软件设备。"""
from contextlib import contextmanager
import os
from pathlib import Path
import select
import socket
import subprocess
import tempfile


@contextmanager
def server(exe, workers=2, capacity=4, delay=0, interlock=False):
    env = dict(os.environ, SEMICONTROL_R1_PORT='',
               SEMICONTROL_INTERLOCK='1' if interlock else '0')
    args = [str(Path(exe).resolve()), '0', str(workers), str(capacity), str(delay)]
    with tempfile.TemporaryDirectory() as temp, subprocess.Popen(
            args, cwd=temp, env=env, stdout=subprocess.PIPE, text=True) as proc:
        try:
            if not select.select([proc.stdout], [], [], 10)[0]:
                raise TimeoutError('启动超时')
            ready = proc.stdout.readline().strip()
            if not ready.startswith('READY 127.0.0.1:'):
                raise RuntimeError('服务启动失败 ' + ready)
            yield ('127.0.0.1', int(ready.rsplit(':', 1)[1]))
        finally:
            if proc.poll() is None:
                proc.terminate()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
                raise
        if proc.returncode:
            raise RuntimeError(f'退出码 {proc.returncode}')


@contextmanager
def client(address):
    with socket.create_connection(address, timeout=5) as sock, sock.makefile('rb') as f:
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        def ask(command):
            sock.sendall((command + '\n').encode())
            result = f.readline()
            if not result.endswith(b'\n'):
                raise ConnectionError('未收到完整响应')
            return result.decode().strip()
        yield ask
