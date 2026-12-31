import re
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[1] / "build-moltenvk.sh"

VERIFIED = {
    "revision": "b93bdef3e3a218a2a670c9a25f65682967ebdc85",
    "cross_revision": "6c09849fe88c48eaed08413aa022aaa136a3a057",
    "cross_fixes_from": "aa217aeb6c9f0ace7a0ab233b28807edf45eb165",
    "cross_fixes_to": "3220300a3da593cf46e45cecdee526b6d974e1d1",
}


class MeshPositionOrientation(unittest.TestCase):
    def test_pinned_converter_is_the_verified_one(self):
        text = SCRIPT.read_text()
        for name, value in VERIFIED.items():
            found = re.search(rf"^{name}=([0-9a-f]{{40}})$", text, re.MULTILINE)
            self.assertIsNotNone(found, name)
            self.assertEqual(
                found.group(1),
                value,
                f"{name} changed: convert a mesh shader whose position is a variable of its own with vertex flipping on. "
                "If the converter now flips it, LooseMeshPositionsInverted must stop mirroring the viewport for this MoltenVK",
            )


if __name__ == "__main__":
    unittest.main()
