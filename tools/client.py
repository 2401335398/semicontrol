"""Interactive terminal client. Usage: python3 tools/client.py [port]."""
import socket
import sys

port = int(sys.argv[1]) if len(sys.argv) > 1 else 9000
with socket.create_connection(('127.0.0.1', port), timeout=5) as sock:
    with sock.makefile('rb') as reader:
        print('Connected. Commands: PING, LIST, STATUS R1, SUBMIT R1 W001 PORT1 CHAMBER1, FAULT R1, RESET R1, STATS; quit to exit.')
        while True:
            try:
                command = input('SemiControl> ').strip()
            except (EOFError, KeyboardInterrupt):
                break
            if command.lower() == 'quit':
                break
            if not command:
                continue
            sock.sendall((command + '\n').encode())
            response = reader.readline()
            if not response:
                print('Server disconnected')
                break
            print(response.decode().rstrip())
