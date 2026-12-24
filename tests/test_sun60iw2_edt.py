from pathlib import Path
import struct
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "platform" / "device-tree"))

from appledt import DeviceTree
from sun60iw2_edt import BOARDS, build_sun60iw2_adt


class Sun60iw2EdtTests(unittest.TestCase):
    def test_all_boards_round_trip(self):
        for key, board in BOARDS.items():
            blob = build_sun60iw2_adt(key)
            dt = DeviceTree(blob)
            self.assertIn("/device-tree", dt.nodes)
            self.assertIn("/device-tree/chosen", dt.nodes)
            self.assertIn("/device-tree/cpus", dt.nodes)
            self.assertEqual(
                dt.nodes["/device-tree"]["model"].value.rstrip(b"\0").decode(),
                board.name,
            )
            self.assertEqual(len(dt.children["/device-tree/cpus"]), 8)
            uart_reg = dt.nodes["/device-tree/arm-io/uart0"]["reg"].value
            self.assertEqual(struct.unpack("<QQ", uart_reg), (0x02500000, 0x400))
            aic_reg = dt.nodes["/device-tree/arm-io/aic"]["reg"].value
            self.assertEqual(
                struct.unpack("<QQQQ", aic_reg),
                (0x03400000, 0x10000, 0x03460000, 0x100000),
            )
            disp_reg = dt.nodes["/device-tree/arm-io/display"]["reg"].value
            self.assertEqual(struct.unpack("<QQ", disp_reg), (0xFF7F7000, 1920 * 1080 * 4))


if __name__ == "__main__":
    unittest.main()
