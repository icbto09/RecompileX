import contextlib
import io
import pathlib
import struct
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/ios"))
import set_linked_sdk


def version(major, minor):
    return major << 16 | minor << 8


def build_version(sdk, platform=2, minimum=version(18, 0)):
    return struct.pack("<IIIIIIII", 0x32, 32, platform, minimum, sdk, 1, 3, version(27200, 0) & 0xFFFFFFFF)


def macho(*commands, tail=b"code"):
    body = b"".join(commands)
    return struct.pack("<IIIIIIII", 0xFEEDFACF, 0x0100000C, 0, 2, len(commands), len(body), 0, 0) + body + tail


def uuid():
    return struct.pack("<II", 0x1B, 24) + bytes(range(16))


class SetLinkedSdkTests(unittest.TestCase):
    def test_changes_only_the_sdk_version(self):
        original = macho(uuid(), build_version(version(27, 3)))
        changed, before, after = set_linked_sdk.set_linked_sdk(original, "26.5")
        self.assertEqual(changed, macho(uuid(), build_version(version(26, 5))))
        self.assertEqual((before, after), (version(27, 3), version(26, 5)))

    def test_keeps_an_older_or_equal_sdk(self):
        for sdk in (version(26, 5), version(18, 0)):
            original = macho(build_version(sdk))
            self.assertEqual(set_linked_sdk.set_linked_sdk(original, "26.5"), (original, sdk, sdk))

    def test_refuses_what_it_cannot_change_safely(self):
        current = build_version(version(27, 3))
        signature = struct.pack("<IIII", 0x1D, 16, 0, 0)
        cases = ((macho(current, signature), "26.5", "signed"),
                 (macho(uuid()), "26.5", "found 0"),
                 (macho(current, current), "26.5", "found 2"),
                 (macho(build_version(version(27, 3), platform=7)), "26.5", "platform 7"),
                 (macho(current), "17.0", "older than the minimum system 18.0"),
                 (macho(current), "26.x", "not a version"),
                 (macho(current)[:40], "26.5", "past the end"),
                 (macho(struct.pack("<II", 0x32, 4)), "26.5", "invalid size"),
                 (b"PK", "26.5", "not a 64-bit Mach-O"))
        for data, wanted, pattern in cases:
            with self.subTest(pattern=pattern), self.assertRaisesRegex(ValueError, pattern):
                set_linked_sdk.set_linked_sdk(data, wanted)

    def test_command_defaults_to_the_player_sdk_and_leaves_a_refused_file_alone(self):
        with tempfile.TemporaryDirectory() as directory:
            player = pathlib.Path(directory) / "RxPlayer"
            player.write_bytes(macho(build_version(version(27, 3))))
            player.chmod(0o755)
            with contextlib.redirect_stdout(io.StringIO()) as output:
                self.assertEqual(set_linked_sdk.main([str(player)]), 0)
            self.assertIn("27.3 -> 26.5", output.getvalue())
            self.assertEqual(player.read_bytes(), macho(build_version(version(26, 5))))
            self.assertEqual(player.stat().st_mode & 0o777, 0o755)
            player.write_bytes(b"PK")
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(set_linked_sdk.main([str(player)]), 1)
            self.assertEqual(player.read_bytes(), b"PK")

    def test_both_player_packages_use_it(self):
        self.assertIn('set_linked_sdk.py" "$work/Payload/RxPlayer.app/RxPlayer"', (ROOT / "tools/ios/package-player.sh").read_text())
        self.assertIn('set_linked_sdk.py" "${rx_player_update}/RxPlayer"', (ROOT / "tools/ios/probe/CMakeLists.txt").read_text())


if __name__ == "__main__":
    unittest.main()
