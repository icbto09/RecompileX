import pathlib
import struct
import sys
import zlib

if len(sys.argv) < 3:
    sys.exit("usage: shader_trials.py <output> <whole|part>:<name>=<Metal source> ...")
packed = [struct.pack("<II", 0x54585253, len(sys.argv) - 2)]
for argument in sys.argv[2:]:
    label, path = argument.split("=", 1)
    kind, name = label.split(":", 1)
    if kind not in ("whole", "part"):
        sys.exit(f"unknown kind {kind}")
    shrink = zlib.compressobj(9, zlib.DEFLATED, -15)
    source = shrink.compress(pathlib.Path(path).read_bytes()) + shrink.flush()
    text = name.encode() + b"\0"
    packed += [struct.pack("<III", len(text), len(source), kind == "whole"), text, source]
pathlib.Path(sys.argv[1]).write_bytes(b"".join(packed))
