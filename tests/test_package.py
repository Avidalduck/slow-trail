"""Run against the actual linked game and exercise failure cases."""
from pathlib import Path
import struct
import sys
import unittest
from tempfile import TemporaryDirectory

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tools"))
import package


class ImageTests(unittest.TestCase):
    image = (root / "slow-trail.3dsx").read_bytes()
    icon = (root / "slow-trail.smdh").read_bytes()

    def test_world_shader(self):
        # Inspect the linked launch shader, not just the assembler source.
        # Texture coordinate outputs require testing on both handhelds
        # before changing this layout. Emulation accepted the previous one.
        shader = (root / "build/vshader.shbin").read_bytes()
        self.assertIn(shader, self.image)
        self.assertEqual(shader[:4], b"DVLB")
        dvle, = struct.unpack_from("<I", shader, 8)
        self.assertEqual(shader[dvle:dvle + 4], b"DVLE")
        offset, count = struct.unpack_from("<II", shader, dvle + 40)
        outputs = [struct.unpack_from("<HHB", shader, dvle + offset + 8 * i)
                   for i in range(count)]
        self.assertEqual(outputs, [(0, 0, 15), (2, 1, 15)])  # position, RGBA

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
