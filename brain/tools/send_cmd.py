#!/usr/bin/env python3
"""send_cmd.py host:port '<json>' [delay_s '<json>' ...] - send hub-style commands to a brain."""
import socket, sys, time
host, port = sys.argv[1].rsplit(':', 1)
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
args = sys.argv[2:]
i = 0
while i < len(args):
    a = args[i]
    try:
        time.sleep(float(a)); i += 1; continue
    except ValueError:
        pass
    s.sendto(a.encode(), (host, int(port)))
    print(f"{time.strftime('%H:%M:%S')} sent {a}", flush=True)
    i += 1
