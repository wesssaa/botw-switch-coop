#!/usr/bin/env python3
"""Proef voor "host weg" met een spel op deze pc : een nep-host komt en gaat.

    python tools/relay.py --host-rule 1 --host-address 127.0.0.2
    python tools/nep_host.py 60 20 60 330      (60 s erbij, 20 s weg, 60 s erbij, 330 s weg)
"""
import argparse
import sys
import time

from test_relay import Fake


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("seconds", type=float, nargs="+", help="om en om erbij en weg")
    parser.add_argument("--port", type=int, default=47800)
    parser.add_argument("--password", default="-")
    args = parser.parse_args()
    for i, seconds in enumerate(args.seconds):
        print(time.strftime("%H:%M:%S"), "de host is", "er" if i % 2 == 0 else "weg", f"({seconds:.0f} s)", flush=True)
        if i % 2:
            time.sleep(seconds)
            continue
        host = Fake(args.port, password=args.password, source="127.0.0.2")
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            host.pump(0.5)   # stuurt geen plek, zoals een spel op het titelscherm
            host.lines.clear()
        host.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
