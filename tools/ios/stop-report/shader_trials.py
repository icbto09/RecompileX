import pathlib
import struct
import sys
import zlib

FLAGS = {"use": 1, "before": 2, "during": 4, "fresh": 8}

if len(sys.argv) < 3:
    sys.exit("usage: shader_trials.py <output> <use+before+during+fresh>:<name>=<Metal source> ...")
packed = [struct.pack("<II", 0x32585253, len(sys.argv) - 2)]
for argument in sys.argv[2:]:
    label, path = argument.split("=", 1)
    words, name = label.split(":", 1)
    if any(word not in FLAGS for word in words.split("+")):
        sys.exit(f"unknown word in {words}")
    shrink = zlib.compressobj(9, zlib.DEFLATED, -15)
    source = shrink.compress(pathlib.Path(path).read_bytes()) + shrink.flush()
    text = name.encode() + b"\0"
    packed += [struct.pack("<III", len(text), len(source), sum(FLAGS[word] for word in set(words.split("+")))), text, source]
pathlib.Path(sys.argv[1]).write_bytes(b"".join(packed))
