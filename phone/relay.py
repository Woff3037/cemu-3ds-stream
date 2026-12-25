#!/usr/bin/env python3
"""Lets a 3DS on an Android phone's hotspot reach a PC over Tailscale.

A phone does not send its hotspot's traffic through Tailscale, only that of its
own apps. So this runs as an app (in Termux) and passes the stream on.

Usage: python relay.py PC [--hotspot ADDRESS] [--port 47989]
  PC   the PC's Tailscale address, such as 100.101.102.103
"""
import argparse
import fcntl
import ipaddress
import selectors
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time

IDLE_SECONDS = 60


def interfaces():
    """Every network interface that has an IPv4 address."""
    found = {}
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        for _, name in socket.if_nameindex():
            try:
                reply = fcntl.ioctl(s, 0x8915, struct.pack("256s", name[:15].encode()))
                found[name] = socket.inet_ntoa(reply[20:24])
            except OSError:
                pass
    return found


def find_hotspot():
    try:
        found = interfaces()
    except OSError as err:
        sys.exit(f"Cannot list the network interfaces ({err}).\n"
                 "Look up the hotspot's address with ifconfig and add: --hotspot ADDRESS")
    names = [n for n in found if n.startswith(("ap", "swlan", "softap", "wlan"))]
    # With both Wi-Fi and the hotspot on, "wlan0" is usually the Wi-Fi.
    if len(names) > 1:
        names = [n for n in names if n != "wlan0"]
    if len(names) == 1:
        return found[names[0]]
    print("Which one is the hotspot? Turn it on first, then add: --hotspot ADDRESS")
    for name, address in found.items():
        print(f"  {name:12} {address}")
    sys.exit(1)


def pump(source, target):
    try:
        while data := source.recv(65536):
            target.sendall(data)
    except OSError:
        pass
    # Close both ways: Sunshine waits for this, and answers nobody else until then.
    for s in (source, target):
        try:
            s.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass


def serve_tcp(listener, pc, port):
    def handle(client):
        with client:
            try:
                upstream = socket.create_connection((pc, port), 10)
            except OSError as err:
                print(f"Cannot reach the PC on port {port}: {err}. Is Tailscale on?", flush=True)
                return
            with upstream:
                upstream.settimeout(None)
                for s in (client, upstream):
                    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                back = threading.Thread(target=pump, args=(upstream, client), daemon=True)
                back.start()
                pump(client, upstream)
                back.join()

    while True:
        client, address = listener.accept()
        print(f"{time.strftime('%T')} request from {address[0]}, port {port}", flush=True)
        threading.Thread(target=handle, args=(client,), daemon=True).start()


def bigger_buffers(s):
    for option in (socket.SO_RCVBUF, socket.SO_SNDBUF):
        s.setsockopt(socket.SOL_SOCKET, option, 1 << 20)


def serve_udp(listeners, pc):
    """listeners: {port: socket}. Every client gets its own socket to the PC."""
    poll = selectors.DefaultSelector()
    routes = {}  # (port, client) -> [socket to the PC, last used]
    for port, listener in listeners.items():
        poll.register(listener, selectors.EVENT_READ, (port, None))
    next_cleanup = time.monotonic() + IDLE_SECONDS

    while True:
        for key, _ in poll.select(5):
            port, client = key.data
            try:
                while True:  # everything that is waiting
                    if client is None:
                        data, sender = key.fileobj.recvfrom(65536)
                        route = routes.get((port, sender))
                        if route is None:
                            upstream = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                            bigger_buffers(upstream)
                            upstream.setblocking(False)
                            upstream.connect((pc, port))
                            poll.register(upstream, selectors.EVENT_READ, (port, sender))
                            route = routes[port, sender] = [upstream, 0]
                        route[1] = time.monotonic()
                        route[0].send(data)
                    else:
                        listeners[port].sendto(key.fileobj.recv(65536), client)
            except OSError:
                pass  # nothing left to read, or a packet got lost, which UDP allows
        if time.monotonic() > next_cleanup:
            next_cleanup = time.monotonic() + IDLE_SECONDS
            for name, (upstream, used) in list(routes.items()):
                if time.monotonic() - used > IDLE_SECONDS:
                    poll.unregister(upstream)
                    upstream.close()
                    del routes[name]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("pc")
    parser.add_argument("--hotspot", help="the phone's own address on its hotspot")
    parser.add_argument("--port", type=int, default=47989, help="Sunshine's port")
    args = parser.parse_args()

    # Only listen on the hotspot, not on the mobile network
    hotspot = args.hotspot or find_hotspot()
    if not ipaddress.ip_address(hotspot).is_private:
        sys.exit(f"{hotspot} is not a hotspot address.")
    pc = socket.gethostbyname(args.pc)
    base = args.port
    listeners = {}
    try:
        for port in (base - 5, base, base + 21):  # secure requests, requests, stream set-up
            listener = socket.create_server((hotspot, port))
            threading.Thread(target=serve_tcp, args=(listener, pc, port), daemon=True).start()
        for port in (base + 9, base + 10, base + 11, base + 13):  # picture, buttons, sound, microphone
            listeners[port] = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            bigger_buffers(listeners[port])
            listeners[port].setblocking(False)
            listeners[port].bind((hotspot, port))
    except OSError as err:
        sys.exit(f"Cannot listen on {hotspot}: {err}. Is the relay already running?")

    if shutil.which("termux-wake-lock"):
        subprocess.run(["termux-wake-lock"], check=False)  # keep running with the screen off
    try:
        socket.create_connection((pc, base), 5).close()
        print("The PC answers.")
    except OSError as err:
        print(f"The PC does not answer yet ({err}). Is Tailscale on, and the PC's streaming host running?")
    print(f"On the 3DS, choose \"new\" and enter:  {hotspot}" + ("" if base == 47989 else f":{base}"))
    print("Leave this running while you play. Ctrl+C stops it.", flush=True)
    try:
        serve_udp(listeners, pc)
    except KeyboardInterrupt:
        pass
    finally:
        if shutil.which("termux-wake-unlock"):
            subprocess.run(["termux-wake-unlock"], check=False)


if __name__ == "__main__":
    main()
