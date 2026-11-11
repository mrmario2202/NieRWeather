"""Read-only weather checkpoint inspection; no game, compiler, GPU or third-party packages."""
import argparse
import json
import math
import os
from pathlib import Path
import struct

ZONES = ("None", "CityRuins", "ResistanceCamp", "Factory", "AmusementPark",
         "PascalsVillage", "Desert", "Forest", "FloodedCity")
KINDS = ("clear", "normal", "snow", "storm")
LAYOUT = struct.Struct("<6I6f18f3fI")  # SavedWeather v1, Windows x64, nine zones


def checksum(data):
    value = 2166136261
    for byte in data:
        value = ((value ^ byte) * 16777619) & 0xFFFFFFFF
    return value


def inspect(data):
    if len(data) != LAYOUT.size:
        raise ValueError(f"Expected {LAYOUT.size} bytes; file is truncated or has trailing data")
    fields = LAYOUT.unpack(data)
    magic, version, zones, rng, kind, shown = fields[:6]
    if magic != 0x5453574E:
        raise ValueError("Not a NieRWeather checkpoint")
    if version != 1 or zones != len(ZONES):
        raise ValueError("Unsupported checkpoint version or zone layout")
    if fields[-1] != checksum(data[:-4]):
        raise ValueError("Checkpoint checksum mismatch")
    if not rng or kind > 3 or shown > 3:
        raise ValueError("Invalid RNG or weather kind")
    left, next_roll, level, fade, age, duration = fields[6:12]
    limits = ((left, 0, 36000), (next_roll, 0, 45000), (level, 0, 1),
              (fade, 1, 600), (age, 0, 108001), (duration, 0, 36000),
              (fields[30], 0, 2), (fields[31], 0, 2.5), (fields[32], -1, 1))
    if any(not math.isfinite(value) or not low <= value <= high for value, low, high in limits):
        raise ValueError("Nonfinite or out-of-range timing/dynamics")
    if (kind and (not shown or left <= 0 or duration <= 0 or kind != shown)) or (not shown and level > 0):
        raise ValueError("Inconsistent active event/fade state")
    wet, snow = fields[12:21], fields[21:30]
    if any(not math.isfinite(v) or not 0 <= v <= 1 for v in (*wet, *snow)):
        raise ValueError("Nonfinite or out-of-range surface state")
    return {"valid": True, "version": version, "event": KINDS[kind], "shown": KINDS[shown],
            "remaining_seconds": round(left, 3), "next_roll_seconds": round(next_roll, 3),
            "fade_level": round(level, 4), "fade_seconds": round(fade, 3),
            "event_age_seconds": round(age, 3), "event_duration_seconds": round(duration, 3),
            "surfaces": {name: {"wetness": round(wet[i], 4), "snow": round(snow[i], 4)}
                         for i, name in enumerate(ZONES) if i}}


def main(argv=None):
    default = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Steam/steamapps/common/NieRAutomata/data/mods/plugins/NieRWeather/NieRWeather.state"
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", nargs="?", type=Path, default=default)
    args = parser.parse_args(argv)
    try:
        # Bound reads even if the selected file is enormous or corrupt.
        with args.path.open("rb") as source:
            result = inspect(source.read(LAYOUT.size + 1))
        result["path"] = str(args.path)
        code = 0
    except (OSError, ValueError) as error:
        result = {"valid": False, "path": str(args.path), "error": str(error)}
        code = 2
    print(json.dumps(result, indent=2, allow_nan=False))
    return code


if __name__ == "__main__":
    raise SystemExit(main())
