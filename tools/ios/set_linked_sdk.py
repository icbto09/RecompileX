#!/usr/bin/env python3
import argparse
import struct
import sys
from pathlib import Path

MAGIC_64 = 0xFEEDFACF
LC_CODE_SIGNATURE = 0x1D
LC_BUILD_VERSION = 0x32
PLATFORM_IOS = 2
PLAYER_SDK = "26.5"
HEADER_SIZE = 32


def encode_version(text):
    parts = text.split(".")
    if not 1 <= len(parts) <= 3 or not all(part.isdecimal() for part in parts):
        raise ValueError(f"not a version: {text}")
    major, minor, patch = (int(part) for part in parts + ["0"] * (3 - len(parts)))
    if major > 0xFFFF or minor > 0xFF or patch > 0xFF:
        raise ValueError(f"version out of range: {text}")
    return major << 16 | minor << 8 | patch


def decode_version(value):
    text = f"{value >> 16}.{value >> 8 & 0xFF}"
    return f"{text}.{value & 0xFF}" if value & 0xFF else text


def load_commands(data):
    if len(data) < HEADER_SIZE or struct.unpack_from("<I", data)[0] != MAGIC_64:
        raise ValueError("not a 64-bit Mach-O file")
    count, size = struct.unpack_from("<II", data, 16)
    offset, end = HEADER_SIZE, HEADER_SIZE + size
    if end > len(data):
        raise ValueError("the load commands reach past the end of the file")
    for _ in range(count):
        if offset + 8 > end:
            raise ValueError("a load command reaches past the load commands")
        command, length = struct.unpack_from("<II", data, offset)
        if length < 8 or offset + length > end:
            raise ValueError("a load command has an invalid size")
        yield command, offset, length
        offset += length


def set_linked_sdk(data, version):
    wanted = encode_version(version)
    found = []
    for command, offset, length in load_commands(data):
        if command == LC_CODE_SIGNATURE:
            raise ValueError("the file is signed; change the SDK version before signing")
        if command == LC_BUILD_VERSION:
            if length < 24:
                raise ValueError("the build version command is too short")
            found.append(offset)
    if len(found) != 1:
        raise ValueError(f"expected one build version command, found {len(found)}")
    platform, minimum, current = struct.unpack_from("<III", data, found[0] + 8)
    if platform != PLATFORM_IOS:
        raise ValueError(f"expected an iOS file, found platform {platform}")
    if wanted < minimum:
        raise ValueError(f"SDK {version} is older than the minimum system {decode_version(minimum)}")
    if current <= wanted:
        return bytes(data), current, current
    changed = bytearray(data)
    struct.pack_into("<I", changed, found[0] + 16, wanted)
    return bytes(changed), current, wanted


def main(arguments=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("file", type=Path)
    parser.add_argument("version", nargs="?", default=PLAYER_SDK)
    options = parser.parse_args(arguments)
    try:
        original = options.file.read_bytes()
        changed, before, after = set_linked_sdk(original, options.version)
    except (OSError, ValueError) as error:
        print(f"{options.file}: {error}", file=sys.stderr)
        return 1
    if changed != original:
        options.file.write_bytes(changed)
    print(f"{options.file.name}: linked SDK {decode_version(before)} -> {decode_version(after)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
