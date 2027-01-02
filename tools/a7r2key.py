#!/usr/bin/env python3
"""Send camera keys to a running sony-a7r2 QEMU over QMP.

The HMP "sendkey" path drops key-down events when the guest is busy (the
av-cam engine loop starves QEMU's input queue), so use QMP input-send-event:
it delivers down and up directly to the machine's input handler.

Start QEMU with a QMP socket, e.g.:

    qemu-system-arm ... -qmp unix:/tmp/a7r2qmp,server,nowait

then:

    python3 tools/a7r2key.py --qmp /tmp/a7r2qmp m
    python3 tools/a7r2key.py --qmp /tmp/a7r2qmp right right right
    python3 tools/a7r2key.py --qmp /tmp/a7r2qmp --hold 0.4 s

Keys are QEMU qcodes: m (MENU), p (PLAY), ret (centre), up/down/left/right,
delete, r (MOVIE), s (shutter half), t/w (zoom), o (power lever).
"""
from __future__ import annotations

import argparse
import json
import socket
import time


class QMP:
    def __init__(self, path: str):
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.s.connect(path)
        self.s.settimeout(10)
        self.buf = b""
        self._read()
        self.cmd("qmp_capabilities")

    def _read(self):
        while True:
            while b"\n" not in self.buf:
                d = self.s.recv(65536)
                if not d:
                    raise EOFError("QMP closed")
                self.buf += d
            line, self.buf = self.buf.split(b"\n", 1)
            if line.strip():
                return json.loads(line)

    def cmd(self, name: str, args=None):
        msg = {"execute": name}
        if args is not None:
            msg["arguments"] = args
        self.s.sendall((json.dumps(msg) + "\n").encode())
        while True:
            r = self._read()
            if "return" in r or "error" in r:
                return r


def key_event(qcode: str, down: bool):
    return {"type": "key",
            "data": {"down": down, "key": {"type": "qcode", "data": qcode}}}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--qmp", default="/tmp/a7r2qmp", help="QMP unix socket")
    ap.add_argument("--hold", type=float, default=0.35,
                    help="seconds to hold each key (default 0.35)")
    ap.add_argument("--gap", type=float, default=0.25,
                    help="seconds between keys (default 0.25)")
    ap.add_argument("keys", nargs="+", help="QEMU qcodes, e.g. m right ret")
    a = ap.parse_args()

    q = QMP(a.qmp)
    for k in a.keys:
        r = q.cmd("input-send-event", {"events": [key_event(k, True)]})
        if "error" in r:
            print(f"{k}: {r['error']}")
            return 1
        time.sleep(a.hold)
        q.cmd("input-send-event", {"events": [key_event(k, False)]})
        time.sleep(a.gap)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
