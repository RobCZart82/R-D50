import unittest
from tools.io_sites import f8_sequences, sites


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

    def test_f8_sequences(self):
        image = bytearray(65536)
        stores = [bytes([9, 0xf1, i, 0xf8]) for i in range(5)]
        plain = b"".join(stores)
        mixed = (stores[0] + bytes([0xb9, 0]) + stores[1] + stores[2]
                 + bytes([0xb9, 0x42]) + stores[3] + stores[4])
        image[0x3000:0x3000+len(plain)] = plain
        image[-len(mixed):] = mixed
        self.assertEqual(list(f8_sequences(image)), [
            (0x3000, (None,)*5), (65536-len(mixed), (None, 0, 0, 66, 66))])
        image[0x3006] = 2  # skipped address
        image[-3] = 0xf0  # read instead of write
        image[0xbff8:0xbff8+len(plain)] = plain  # crosses bank boundary
        self.assertEqual(list(f8_sequences(image)), [])
