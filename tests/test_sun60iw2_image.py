from pathlib import Path
import struct
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "kernel"))
sys.path.insert(0, str(ROOT / "platform" / "device-tree"))

from appledt import DeviceTree
from image import BootArguments, align64
from sun60iw2_edt import build_sun60iw2_adt
from sun60iw2_pack import ARM64_IMAGE_MAGIC, HEADER_SIZE, pack_image


class Sun60iw2ImageTests(unittest.TestCase):
    def test_pack_arm64_image_layout(self):
        adt = build_sun60iw2_adt("bananapi-m8")
        fake_kc = b"\x1f\x20\x03\xd5" * 16  # 64 bytes of ARM64 NOPs
        img = pack_image(fake_kc, adt)

        # Verify ARM64 Image header magic and size
        self.assertEqual(img[0x38:0x3C], ARM64_IMAGE_MAGIC)
        text_off, image_size = struct.unpack_from("<QQ", img, 0x08)
        self.assertEqual(text_off, 0x80000)
        self.assertEqual(image_size, len(img))

        # Verify embedded ADT parses cleanly at expected offset
        adt_off = align64(HEADER_SIZE + len(fake_kc))
        dt = DeviceTree(img[adt_off:adt_off + len(adt)])
        self.assertEqual(
            dt.nodes["/device-tree"]["model"].value.rstrip(b"\0").decode(),
            "Banana Pi BPI-M8",
        )

        # Verify BootArguments header (revision=2, version=2) at args_off
        args_off = align64(adt_off + len(adt))
        rev, ver = struct.unpack_from("<HH", img, args_off)
        self.assertEqual((rev, ver), (2, 2))
        self.assertGreaterEqual(len(img) - args_off, BootArguments._wire.size)


if __name__ == "__main__":
    unittest.main()
