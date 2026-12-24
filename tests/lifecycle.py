"""第32课。真实 TCP 请求，测试生命周期、历史容量和互锁竞争。"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import sys
import threading
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from local_server import client, server


def wait_for(ask, number, state, timeout=5):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = ask(f'TASK {number}')
        if result.startswith(f'OK TASK {number} {state} '):
            return dict(pair.split('=', 1) for pair in result.split()[4:])
        time.sleep(.005)
    raise AssertionError((number, state, result))


def run(exe):
    with server(exe, workers=1, capacity=1, delay=400) as addr, client(addr) as ask:
        assert ask('TASKS') == 'OK TASKS'
        for x in ('0', '-1', '1.2', '1x', '18446744073709551616'):
            assert ask('TASK ' + x) == 'ERR INVALID_ID'
            assert ask('TASKS ' + x) == 'ERR INVALID_LIMIT'
        assert ask('TASKS 101') == 'ERR INVALID_LIMIT'
        assert ask('TASKS 1 2') == ask('TASK') == 'ERR SYNTAX'
        assert ask('TASK 42') == 'ERR NO_TASK'
        assert ask('SUBMIT R1 W001 A B') == 'OK TASK 1'
        running = wait_for(ask, 1, 'RUNNING')
        assert int(running['started_ms']) > 0 and running['run_ms'] == '-'
        assert ask('SUBMIT R2 W002 C D') == 'OK TASK 2'
        queued = wait_for(ask, 2, 'QUEUED')
        assert queued['started_ms'] == queued['finished_ms'] == '-'
        assert ask('SUBMIT R3 W003 E F') == 'ERR QUEUE_FULL'
        assert ask('TASKS') == 'OK TASKS 2:R2:QUEUED 1:R1:RUNNING'
        end = wait_for(ask, 2, 'DONE')
        assert end['accepted_ms'] == queued['accepted_ms']
        assert int(end['wait_ms']) > 0 and int(end['run_ms']) >= 400
        assert int(end['finished_ms']) > 0 and end['reason'] == '-'
        assert (end['robot'], end['wafer'], end['from'], end['to']) == ('R2','W002','C','D')
        assert ask('TASKS 1') == 'OK TASKS 2:R2:DONE'
        assert ask('TASK 3') == 'ERR NO_TASK'
    print('PASS lifecycle: queue, timestamps, rejection, parsing')

    with server(exe) as addr, client(addr) as ask:
        for i in range(1, 106):
            assert ask(f'SUBMIT R1 W{i} A B') == f'OK TASK {i}'
            wait_for(ask, i, 'DONE')
        assert ask('TASK 5') == 'ERR NO_TASK'
        assert 'wafer=W6 ' in ask('TASK 6')
        assert len(ask('TASKS 100').split()[2:]) == 100
        assert ask('TASKS').split()[2:] == [f'{i}:R1:DONE' for i in range(105, 95, -1)]
    print('PASS history: newest 100 finished transfers retained')

    with server(exe, workers=2, capacity=8, delay=500, interlock=True) as addr:
        gate = threading.Barrier(8, timeout=8)
        def submit(i):
            with client(addr) as ask:
                gate.wait()
                return ask(f'SUBMIT R{i} W001 A B')
        with ThreadPoolExecutor(max_workers=8) as pool:
            replies = list(pool.map(submit, range(1,9)))
        assert replies.count('OK TASK 1') == 1, replies
        assert replies.count('ERR WAFER_RESERVED') == 7, replies
        with client(addr) as ask:
            free = replies.index('ERR WAFER_RESERVED') + 1
            assert ask(f'SUBMIT R{free} W002 C B') == 'ERR TARGET_RESERVED'
            assert ask(f'SUBMIT R{free} W002 C D') == 'OK TASK 2'
            wait_for(ask, 1, 'DONE')
            wait_for(ask, 2, 'DONE')
            assert ask('STATIONS') == 'OK A:EMPTY:0 B:W001:0 C:EMPTY:0 D:W002:0'
            assert ask('STATS') == 'OK queued=0 completed=2 rejected=8'
    print('PASS interlock: 8 clients, 1 owner, independent transfer succeeds')


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('Run without python -O')
    run(sys.argv[1])
