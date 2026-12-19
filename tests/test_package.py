"""Run against the actual linked game and exercise failure cases."""
from pathlib import Path
import sys
import unittest
from tempfile import TemporaryDirectory

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tools"))
import package


class ImageTests(unittest.TestCase):
    image = (root / "slow-trail.3dsx").read_bytes()
    icon = (root / "slow-trail.smdh").read_bytes()

    def test_roundtrip(self):
        with TemporaryDirectory() as d:
            a, b = [Path(d) / name for name in ("a.zip", "b.zip")]
            package.pack(root, a)
            package.pack(root, b)
            self.assertEqual(a.read_bytes(), b.read_bytes())

    def test_invalid_images(self):
        for invalid in (b"", self.image[:43], self.image[:-1], self.image + bytes(package.IMAGE_LIMIT)):
            with self.assertRaises(ValueError):
                package.validate(invalid, self.icon)

    def test_broken_header_or_embedded_icon(self):
        for pos in [0, 4, 6, 8, 12, 19, 23, 31, 32, 36, 40, -1]:
            with self.subTest(byte=pos), self.assertRaises(ValueError):
                data = bytearray(self.image)
                data[pos] ^= 0x80
                package.validate(data, self.icon)

if __name__ == "__main__":
    unittest.main()
