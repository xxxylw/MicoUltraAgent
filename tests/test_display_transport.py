"""Exercise the real C++ display endpoint with RFC6455 frames; no board connection."""
import base64
import json
import os
from pathlib import Path
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time


def exact(sock, count):
    data = b''
    while len(data) < count:
        try:
            part = sock.recv(count - len(data))
        except ConnectionResetError as error:
            raise EOFError('socket reset') from error
        if not part:
            raise EOFError('closed socket')
        data += part
    return data


def send(sock, value, opcode=1):
    payload = json.dumps(value).encode() if not isinstance(value, bytes) else value
    mask = os.urandom(4)
    header = bytes([0x80 | opcode])
    if len(payload) < 126:
        header += bytes([0x80 | len(payload)])
    else:
        header += bytes([0xfe]) + struct.pack('!H', len(payload))
    sock.sendall(header + mask + bytes(v ^ mask[i % 4] for i, v in enumerate(payload)))


def receive(sock):
    while True:
        first, second = exact(sock, 2)
        length = second & 127
        if length == 126:
            length = struct.unpack('!H', exact(sock, 2))[0]
        assert length < 8192 and not (second & 128)
        payload = exact(sock, length)
        if (first & 15) == 9:
            send(sock, payload, 10)
            continue
        if (first & 15) == 8:
            raise EOFError('websocket closed')
        assert (first & 15) == 1
        return json.loads(payload)


def connect(port, token):
    sock = socket.create_connection(('127.0.0.1', port), timeout=3)
    key = base64.b64encode(os.urandom(16)).decode()
    sock.sendall((f'GET /presentation?token={token} HTTP/1.1\r\nHost: localhost\r\n'
                  f'Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: {key}\r\n'
                  'Sec-WebSocket-Version: 13\r\n\r\n').encode())
    response = b''
    while not response.endswith(b'\r\n\r\n'):
        part = sock.recv(1)
        if not part:
            sock.close()
            raise EOFError('handshake rejected')
        response += part
    assert b'101 Switching Protocols' in response
    return sock


def ack(sock, value):
    send(sock, {k: value[k] for k in ('version', 'runtime_epoch', 'sequence', 'theme')} |
         {'type': 'presentation.applied'})


def main():
    executable = str(Path(sys.argv[1]).resolve())
    probe = socket.socket()
    probe.bind(('127.0.0.1', 0))
    port = probe.getsockname()[1]
    probe.close()
    with tempfile.TemporaryDirectory() as directory:
        config = Path(directory) / 'config.json'
        config.write_text(json.dumps({'display': {'enabled': True, 'port': port,
                                                'token': 'display-test-token'}}))
        with socket.socket() as occupied:
            occupied.bind(('127.0.0.1', 0))
            occupied.listen(1)
            busy = Path(directory) / 'busy.json'
            busy.write_text(json.dumps({'display': {'enabled': True, 'port': occupied.getsockname()[1]}}))
            degraded = subprocess.run([executable, '--offline', '--config', str(busy), '--run-for-ms', '100'],
                                      capture_output=True, text=True, timeout=3)
            assert degraded.returncode == 0 and 'display.unavailable' in degraded.stderr
        with (Path(directory) / 'events.jsonl').open('w+') as log:
            process = subprocess.Popen([executable, '--offline', '--config', str(config),
                                        '--run-for-ms', '18000'], stderr=log)
            try:
                for _ in range(100):
                    try:
                        sock = connect(port, 'display-test-token')
                        break
                    except (ConnectionRefusedError, OSError):
                        if process.poll() is not None:
                            raise AssertionError('Runtime exited before listening')
                        time.sleep(.03)
                else:
                    raise AssertionError('Display endpoint not ready')
                with sock:
                    first = receive(sock)
                    assert first['state'] == 'idle' and first['reason'] == 'offline_preview'
                    assert first['ttl_ms'] == 4000 and first['gaze'] is None
                    ack(sock, first)
                    second = receive(sock)
                    assert second['sequence'] > first['sequence']
                    assert second['runtime_epoch'] == first['runtime_epoch']
                    ack(sock, second)
                try:
                    connect(port, 'wrong-token')
                    raise AssertionError('Bad token accepted')
                except EOFError:
                    pass
                with connect(port, 'display-test-token') as sock:
                    assert receive(sock)['runtime_epoch'] == first['runtime_epoch']
                    send(sock, b'{"type":null}')
                    try:
                        receive(sock)
                        raise AssertionError('Malformed ACK accepted')
                    except EOFError:
                        pass
                # A successful TCP/WebSocket handshake cannot hold a slot without applied ACKs.
                with connect(port, 'display-test-token') as sock:
                    deadline = time.monotonic() + 11
                    while True:
                        try:
                            receive(sock)
                            assert time.monotonic() < deadline, 'Missing ACK was not timed out'
                        except EOFError:
                            break
                with connect(port, 'display-test-token') as sock:
                    value = receive(sock)
                    assert value['sequence'] > second['sequence']
                    ack(sock, value)
                    process.send_signal(signal.SIGTERM)
                    assert process.wait(timeout=3) == 0
                log.seek(0)
                events = log.read()
                assert 'display.applied' in events and 'display-test-token' not in events
            finally:
                if process.poll() is None:
                    process.terminate()
                    process.wait(timeout=3)
    print('Display handshake, authentication, snapshots, ACK timeout and shutdown passed')


if __name__ == '__main__':
    main()
