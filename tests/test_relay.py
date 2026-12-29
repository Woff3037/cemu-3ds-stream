#!/usr/bin/env python3
"""Checks that phone/relay.py answers the app's question, and passes on everything else."""
import os
import socket
import sys
import threading
import urllib.request

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../phone"))
import relay

HERE = "127.0.0.1"
seen = []


def pc(listener):
    """Sends everything back, and notes what arrived."""
    while True:
        client = listener.accept()[0]
        with client:
            data = b""
            while part := client.recv(65536):
                data += part
                client.sendall(part)
            seen.append(data)


def start(answers):
    behind, front = socket.create_server((HERE, 0)), socket.create_server((HERE, 0))
    threading.Thread(target=pc, args=(behind,), daemon=True).start()
    threading.Thread(target=relay.serve_tcp, args=(front, HERE, behind.getsockname()[1], answers),
                     daemon=True).start()
    return front.getsockname()


def ask(address, data):
    with socket.create_connection(address, 5) as s:
        threading.Thread(target=s.sendall, args=(data,), daemon=True).start()
        reply = b""
        while len(reply) < len(data) and (part := s.recv(65536)):
            reply += part
        return reply


def check(ok, what):
    print("PASS" if ok else "FAIL", "", what)
    if not ok:
        sys.exit(1)


relay.print = lambda *args, **options: None  # no log lines between the results
question = relay.QUESTION + b"HTTP/1.1\r\nHost: phone\r\n\r\n"
address = start(True)
with urllib.request.urlopen("http://%s:%d/cemu-3ds-relay" % address, timeout=5) as page:
    answer = page.read()
check(answer == relay.ANSWER and not seen, "relay: answers the app's question itself")
request = b"GET /serverinfo?uniqueid=1 HTTP/1.1\r\n\r\n"
check(ask(address, request) == request, "relay: passes other requests on")
big = os.urandom(300000)
check(ask(address, big) == big, "relay: passes much data on without a change")
check(ask(start(False), question) == question, "relay: leaves the other ports alone")
