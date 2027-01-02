"""Exercise the optics controller with a simulated QMP connection."""
import contextlib
import io
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from a7r2_optics import exercise, parse_args


class Camera:
    def __init__(self):
        self.children = [
            {"name": f"device[{number}]", "type": f"child<{kind}>"}
            for number, kind in ((5, "cxd90014-opd"), (83, "a5k-lens"),
                                 (0, "other"), (32, "cxd90014-afe"))]
        self.writes = []
        self.events = []

    def cmd(self, command, params):
        if command == "qom-list":
            return {"return": self.children}
        if command == "input-send-event":
            self.events += params["events"]
            return {"return": {}}
        if command == "qom-set":
            self.writes.append((params["path"].split("/")[-1],
                                params["property"], params["value"]))
            return {"return": {}}
        if command == "qom-get":
            return {"return": params["path"].split("/")[-1]}
        raise AssertionError(command)


class Optics(unittest.TestCase):
    def test_socket_override(self):
        with patch.dict("os.environ", {"A7R2_QMP": "/tmp/private/qmp"}):
            self.assertEqual(parse_args([]).qmp, "/tmp/private/qmp")
            self.assertEqual(parse_args(["--qmp", "other"]).qmp, "other")

    def test_numbering_and_shutter(self):
        camera = Camera()
        state = exercise(camera, parse_args([
            "--subject", "0x4400", "--subject-right", "19000", "--split", "0",
            "--live-metering", "15", "--half", "down"]))
        self.assertEqual(camera.writes, [
            ("device[32]", "x-subject", 17408),
            ("device[32]", "x-subject-right", 19000),
            ("device[32]", "x-split", 0), ("device[5]", "x-live-metering", 15)])
        self.assertEqual(state["focus"], "device[83]")
        self.assertEqual(state["subject"], "device[32]")
        self.assertEqual(state["live-metering"], "device[5]")
        exercise(camera, parse_args(["--half", "up"]))
        self.assertEqual([e["data"]["down"] for e in camera.events], [True, False])
        self.assertTrue(all(e["data"]["key"]["data"] == "s" for e in camera.events))

    def test_ring_released_on_interrupt(self):
        camera = Camera()
        with patch("a7r2_optics.time.sleep", side_effect=KeyboardInterrupt):
            with self.assertRaises(KeyboardInterrupt):
                exercise(camera, parse_args(["--ring", "-128"]))
        self.assertEqual(camera.writes, [
            ("device[83]", "x-ring", 128), ("device[83]", "x-ring", 0)])

    def test_require_unique_devices_before_input(self):
        for duplicate in (True, False):
            camera = Camera()
            if duplicate:
                camera.children.append(camera.children[1])
            else:
                camera.children.pop(1)
            with self.assertRaisesRegex(ValueError, "one a5k-lens"):
                exercise(camera, parse_args(["--half", "down"]))
            self.assertFalse(camera.events)

    def test_reject_invalid_controls(self):
        for option, value in (("--ring", "128"), ("--ring", "-129"),
                              ("--seconds", "nan"), ("--seconds", "-1"),
                              ("--subject", "-1"), ("--subject-right", "65536"),
                              ("--split", "101"), ("--live-metering", "-1")):
            with self.subTest(option=option, value=value):
                with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                    parse_args([option, value])


if __name__ == "__main__":
    unittest.main()
