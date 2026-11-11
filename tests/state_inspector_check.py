"""Small stdlib-only fixtures: no DLL build, game, audio, GPU or repository-wide scan."""
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location("inspect_state", Path(__file__).resolve().parents[1] / "tools/inspect_state.py")
state = importlib.util.module_from_spec(spec)
spec.loader.exec_module(state)


def record(**changes):
    fields = [0x5453574E, 1, 9, 123, 2, 2, 45.0, 120.0, 0.8, 60.0, 15.0, 60.0]
    fields += [0.0, 0.4, 0.4, 0.0, 0.2, 0.1, 0.0, 0.1, 0.3]
    fields += [0.0, 0.6, 0.6, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0]
    fields += [1.0, 1.0, 0.0, 0]
    for index, value in changes.items():
        fields[int(index)] = value
    raw = state.LAYOUT.pack(*fields)
    fields[-1] = state.checksum(raw[:-4])
    return state.LAYOUT.pack(*fields)


class Checks(unittest.TestCase):
    def test_valid(self):
        result = state.inspect(record())
        self.assertEqual((result["event"], result["remaining_seconds"]), ("snow", 45))
        self.assertEqual(result["surfaces"]["CityRuins"], {"wetness": 0.4, "snow": 0.6})
        self.assertEqual(result["surfaces"]["Desert"]["snow"], 0)

    def test_fading(self):
        self.assertEqual(state.inspect(record(**{"4": 0, "6": 0}))["shown"], "snow")

    def test_layout_and_corruption(self):
        for data in (b"", record()[:-1], record() + b"x", record()[:-1] + b"x"):
            with self.subTest(length=len(data)), self.assertRaises(ValueError):
                state.inspect(data)

    def test_bounded_fields(self):
        for index, value in ((0, 0), (1, 2), (2, 10), (3, 0), (4, 99), (5, 0), (6, 0),
                             (8, float("nan")), (9, 0), (12, 1.1), (21, float("inf")), (31, 3)):
            with self.subTest(index=index), self.assertRaises(ValueError):
                state.inspect(record(**{str(index): value}))

    def test_read_only_cli(self):
        with tempfile.TemporaryDirectory(prefix="nw-state-reader-") as directory:
            path = Path(directory) / "weather.state"
            original = record()
            path.write_bytes(original)
            with contextlib.redirect_stdout(io.StringIO()) as output:
                code = state.main([str(path)])
            self.assertEqual(code, 0)
            self.assertTrue(json.loads(output.getvalue())["valid"])
            self.assertEqual(path.read_bytes(), original)
            self.assertEqual([p.name for p in Path(directory).iterdir()], ["weather.state"])
            with contextlib.redirect_stdout(io.StringIO()) as output:
                code = state.main([str(path.with_name("missing"))])
            self.assertEqual(code, 2)
            self.assertFalse(json.loads(output.getvalue())["valid"])


if __name__ == "__main__":
    unittest.main()
