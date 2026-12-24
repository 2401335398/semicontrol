"""第33课。短连接建立、预热和进程启停不计入测量。仅启动本地仿真服务。"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import mean
from time import perf_counter_ns, sleep, monotonic
import argparse
import json
import math
import platform
import threading

from local_server import client, server


def stats(values):
    values = sorted(values)
    def quantile(q):
        return round(values[math.ceil(q * len(values)) - 1] / 1e6, 4)
    return dict(avg_ms=round(mean(values) / 1e6, 4), p50_ms=quantile(.50),
                p95_ms=quantile(.95), p99_ms=quantile(.99))


def once(exe, clients, n, transfers):
    # 单连接仅保留一个在途查询。搬运组的每台机器人一次只执行一单。
    gate = threading.Barrier(clients, timeout=10)
    delay = 10 if transfers else 0
    with server(exe, workers=2, capacity=8, delay=delay) as addr:
        def worker(i):
            with client(addr) as ask:
                commands = [('PING', 'OK PONG'), ('STATUS R1', 'OK R1:IDLE:1:DONE'),
                            ('STATS', 'OK queued=0 completed=1 rejected=0'),
                            ('TASK 1', 'OK TASK 1 DONE '), ('TASKS', 'OK TASKS 1:R1:DONE')]
                for _ in range(25):
                    if ask('PING') != 'OK PONG':
                        raise RuntimeError('warmup')
                elapsed = []
                gate.wait()
                start = perf_counter_ns()
                for j in range(n):
                    before = perf_counter_ns()
                    if transfers:
                        reply = ask(f'SUBMIT R{i} W{i} A B')
                        if not reply.startswith('OK TASK '):
                            raise RuntimeError(reply)
                        wait_done(ask, reply.split()[-1])
                    else:
                        command, expected = commands[j % len(commands)]
                        reply = ask(command)
                        if not reply.startswith(expected):
                            raise RuntimeError(reply)
                    elapsed.append(perf_counter_ns() - before)
                return start, perf_counter_ns(), elapsed

        if not transfers:
            with client(addr) as seed:
                if seed('SUBMIT R1 W001 A B') != 'OK TASK 1':
                    raise RuntimeError('seed')
                wait_done(seed, '1')
        with ThreadPoolExecutor(max_workers=clients) as pool:
            runs = list(pool.map(worker, range(1, clients + 1)))
        duration = (max(r[1] for r in runs) - min(r[0] for r in runs)) / 1e9
        times = [v for r in runs for v in r[2]]
        with client(addr) as verify:
            actual = verify('STATS')
            if actual != f'OK queued=0 completed={len(times) if transfers else 1} rejected=0':
                raise RuntimeError(actual)
    return dict(workload='transfer' if transfers else 'query', clients=clients,
                operations=len(times), elapsed_s=round(duration, 6),
                per_second=round(len(times)/duration, 2), **stats(times))


def wait_done(ask, task):
    until = monotonic() + 5
    while monotonic() < until:
        result = ask('TASK ' + task)
        if result.startswith(f'OK TASK {task} DONE '):
            return
        if not result.startswith((f'OK TASK {task} QUEUED ', f'OK TASK {task} RUNNING ')):
            raise RuntimeError(result)
        sleep(.001)
    raise TimeoutError(task)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('executable')
    parser.add_argument('--out', type=Path)
    parser.add_argument('--rounds', type=int, default=3)
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error('--rounds must be positive')
    data = dict(os=platform.system(), arch=platform.machine(), python=platform.python_version(),
                workers=2, capacity=8, transfer_delay_ms=10, runs=[])
    for iteration in range(1, args.rounds+1):
        for clients, n, transfers in [(1, 2000, False), (8, 1000, False),
                                       (32, 1000, False), (8, 25, True)]:
            row = dict(round=iteration, **once(args.executable, clients, n, transfers))
            data['runs'].append(row)
            print(row, flush=True)
    if args.out:
        args.out.write_text(json.dumps(data, indent=2) + '\n', encoding='utf-8')
