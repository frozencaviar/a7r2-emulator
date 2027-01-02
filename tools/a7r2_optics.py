#!/usr/bin/env python3
"""Exercise the A7R II lens and metering fixture through QMP."""
import argparse
import json
import os
import time

from a7r2key import QMP, key_event


def request(q, name, **params):
    result = q.cmd(name, params)
    if "error" in result:
        raise ValueError(result["error"]["desc"])
    return result["return"]


def exercise(q, args):
    # The optional SD controller changes the device numbers.
    root = "/machine/unattached"
    children = request(q, "qom-list", path=root)

    def device(kind):
        paths = [root + "/" + v["name"] for v in children if v["type"] == f"child<{kind}>"]
        if len(paths) != 1:
            raise ValueError(f"Expected one {kind}. Check -M lens=ekit and rebuild the overlay")
        return paths[0]

    lens, afe, opd = map(device, ("a5k-lens", "cxd90014-afe", "cxd90014-opd"))

    def set_value(path, prop, value):
        request(q, "qom-set", path=path, property="x-" + prop, value=value)

    def status():
        return {prop: request(q, "qom-get", path=path, property="x-" + prop)
                for path, props in [(lens, ("sync-frames", "focus", "focus-target", "focus-rate",
                                             "drive-status", "iris-av", "info1-fields", "info2-fields")),
                                    (afe, ("subject", "subject-right", "split")),
                                    (opd, ("live-metering",))]
                for prop in props}

    for path, prop in [(afe, "subject"), (afe, "subject-right"), (afe, "split"),
                       (opd, "live-metering")]:
        value = getattr(args, prop.replace("-", "_"))
        if value is not None:
            set_value(path, prop, value)
    if args.half is not None:
        request(q, "input-send-event", events=[key_event("s", args.half == "down")])
    if args.ring is not None:
        try:
            set_value(lens, "ring", args.ring & 255)
            time.sleep(args.seconds)
        finally:
            set_value(lens, "ring", 0)
    return status()


def parse_args(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--qmp", default=os.environ.get("A7R2_QMP", "/tmp/a7r2qmp"),
                    help="QMP socket path (defaults to A7R2_QMP or /tmp/a7r2qmp)")
    ap.add_argument("--half", choices=("down", "up"), help="hold or release the half shutter")
    for key in ("subject", "subject-right", "split", "live-metering", "ring"):
        ap.add_argument("--" + key, type=lambda s: int(s, 0))
    ap.add_argument("--seconds", type=float, default=0.6, help="host duration of a ring turn")
    args = ap.parse_args(argv)
    for key, low, high in (("subject", 0, 65535), ("subject_right", 0, 65535),
                            ("split", 0, 100), ("live_metering", 0, 65535),
                            ("ring", -128, 127), ("seconds", 0, 60)):
        value = getattr(args, key)
        if value is not None and not low <= value <= high:
            ap.error(f"{key} must be between {low} and {high}")
    return args


def main():
    args = parse_args()
    try:
        q = QMP(args.qmp)
        try:
            print(json.dumps(exercise(q, args), indent=2))
        finally:
            q.s.close()
    except (EOFError, ValueError, OSError) as exc:
        raise SystemExit(f"QMP: {exc}") from exc


if __name__ == "__main__":
    main()
