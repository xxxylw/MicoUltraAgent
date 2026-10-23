#!/usr/bin/env python3
"""Bounded AIUI TCP probe. Logs raw JSON; does not execute robot actions."""
import argparse
import gzip
import json
import socket
import struct
import time


def frame(kind, ident, payload):
    """Build an AIUI frame with length, message ID and checksum."""
    data = struct.pack('<BBBHH', 0xA5, 1, kind, len(payload), ident) + payload
    return data + bytes([(-sum(data)) & 255])


def main():
    """Listen for a fixed duration and optionally send one TTS request."""
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--host', default='10.42.0.50')
    p.add_argument('--port', type=int, default=19199)
    p.add_argument('--seconds', type=float, default=20)
    p.add_argument('--tts', help='Speak this text once, after handshake ACK')
    args = p.parse_args()
    if not 0 < args.seconds <= 600:
        p.error('--seconds must be in (0, 600]')
    handshake = frame(1, 1, b'\xa5\x00\x00\x00')
    with socket.create_connection((args.host, args.port), timeout=3) as conn:
        conn.settimeout(0.05)
        print(f'CONNECTED {args.host}:{args.port}', flush=True)
        buf = bytearray()
        deadline = time.monotonic() + args.seconds
        ready = False
        attempts = 0
        last_send = 0
        sent_tts = False
        seen = set()
        while time.monotonic() < deadline:
            now = time.monotonic()
            if not ready and attempts < 4 and now - last_send >= 0.3:
                conn.sendall(handshake)
                attempts += 1
                last_send = now
                print(f'TX handshake attempt={attempts}', flush=True)
            if ready and args.tts and not sent_tts:
                payload = json.dumps({'type': 'tts', 'content': {
                    'action': 'start', 'text': args.tts}}, ensure_ascii=False).encode()
                conn.sendall(frame(5, 2, payload))
                sent_tts = True
                print('TX TTS (once; ACK does not prove playback)', flush=True)
            try:
                chunk = conn.recv(65536)
            except socket.timeout:
                continue
            if not chunk:
                print('PEER CLOSED', flush=True)
                break
            buf.extend(chunk)
            while len(buf) >= 8:
                start = buf.find(b'\xa5\x01')
                if start < 0:
                    print('UNFRAMED', bytes(buf[:128]).hex(), flush=True)
                    buf[:] = buf[-1:] if buf[-1:] == b'\xa5' else b''
                    break
                if start:
                    del buf[:start]
                if len(buf) < 8:
                    break
                _, _, kind, length, ident = struct.unpack('<BBBHH', buf[:7])
                total = length + 8
                if len(buf) < total:
                    break
                packet = bytes(buf[:total])
                if sum(packet) & 255:
                    print('BAD CHECKSUM', packet[:32].hex(), flush=True)
                    del buf[0]
                    continue
                del buf[:total]
                payload = packet[7:-1]
                if kind == 255:
                    print(f'RX ACK id={ident}', flush=True)
                    if ident == 1:
                        ready = True
                    continue
                conn.sendall(frame(255, ident, b'\xa5\x00\x00\x00'))
                key = (kind, ident, payload)
                if key in seen:
                    continue
                seen.add(key)
                print(f'RX type=0x{kind:02x} id={ident}', flush=True)
                if kind == 1:
                    continue
                try:
                    if payload.startswith(b'\x1f\x8b'):
                        payload = gzip.decompress(payload)
                    print(payload.decode('utf-8'), flush=True)
                except (OSError, EOFError, UnicodeError) as exc:
                    print('DECODE ERROR', str(exc), payload[:128].hex(), flush=True)
        print(f'DONE handshake_ack={ready} tts_sent={sent_tts}', flush=True)


if __name__ == '__main__':
    try:
        main()
    except (OSError, KeyboardInterrupt) as exc:
        raise SystemExit(str(exc))
