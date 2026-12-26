import unittest
from tools.io_sites import sites


class SiteTests(unittest.TestCase):
    def test_windows_and_directions(self):
        image = bytearray(65536)
        for offset in (0, 0x2000, 0xbfff, 0xfffc):
            image[offset:offset+4] = bytes([9, 0xf0, 0xbf, 0xf9])
        image[0x2004:0x2008] = bytes([9, 0xf1, 0, 0xf8])
        self.assertEqual(list(sites(image, {0xf9bf, 0xf800})), [
            (0x2000, "read", 0xf9bf), (0x2004, "write", 0xf800),
            (0xfffc, "read", 0xf9bf)])
        self.assertEqual(list(sites(image, {0xf801})), [])
        with self.assertRaises(ValueError):
            list(sites(image[:-1], set()))
