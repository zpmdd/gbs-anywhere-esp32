"""Extract the two existing 1x RGB565 levels for boards with 4 MiB app slots."""
from pathlib import Path
import sys

source, destination = map(Path, sys.argv[1:])
data = source.read_bytes()
zoom = (344 * 344 + 146 * 374) * 2
native = (160 * 160 + 66 * 170) * 2
if len(data) != zoom + native:
    raise SystemExit("Unexpected equipment artwork size")
destination.write_bytes(data[zoom:])
