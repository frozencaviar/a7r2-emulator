"""The private calibration import accepts only the measured layout."""
import struct
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from a7r2_phase_fixture import PSD_SIZE, read_psd, read_settings_psd


def settings():
    image = bytearray(0xd00000)
    struct.pack_into("<HBHBHHBH", image, 11, 512, 32, 1, 1, 512, 26624, 248, 3)
    root = 4 * 512
    image[root:root + 11] = b"PSD     BIN"
    struct.pack_into("<HI", image, root + 26, 2, PSD_SIZE)
    block = 16384
    # Alternate even and odd FAT12 entries across a discontinuity.
    clusters = [2, 3] + list(range(10, 10 + (PSD_SIZE + block - 1) // block - 2))
    for index, cluster in enumerate(clusters):
        nxt = clusters[index + 1] if index + 1 < len(clusters) else 0xfff
        pos = 512 + cluster * 3 // 2
        old = struct.unpack_from("<H", image, pos)[0]
        value = (nxt << 4 | old & 15) if cluster & 1 else (nxt | old & 0xf000)
        struct.pack_into("<H", image, pos, value)
        image[36 * 512 + (cluster - 2) * block] = index
    return image


class PhaseFixture(unittest.TestCase):
    def test_fragmented_file(self):
        result = read_settings_psd(settings())
        self.assertEqual(len(result), PSD_SIZE)
        self.assertEqual(result[::16384], bytes(range(162)))

    def test_bad_chain(self):
        image = settings()
        for cluster in [0, 2, 4000, 0xfff]:
            struct.pack_into("<H", image, 515, cluster)
            with self.subTest(cluster=cluster), self.assertRaisesRegex(ValueError, "chain"):
                read_settings_psd(image)

    def test_other_files_and_layout_rejected(self):
        data = settings()
        data[4 * 512] = ord("X")
        with self.assertRaisesRegex(ValueError, "No PSD"):
            read_settings_psd(data)
        data[13] = 16
        with self.assertRaisesRegex(ValueError, "FAT12"):
            read_settings_psd(data)

    def test_raw_pf_checks_magic_and_size(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "test.bin"
            data = bytearray(PSD_SIZE)
            for magic, size in [(b"LF", PSD_SIZE), (b"PF", PSD_SIZE - 1)]:
                data[:2] = magic
                struct.pack_into("<I", data, 8, size)
                path.write_bytes(data)
                with self.assertRaisesRegex(ValueError, "PF header"):
                    read_psd(path)
            struct.pack_into("<I", data, 8, PSD_SIZE)
            path.write_bytes(data)
            self.assertEqual(read_psd(path), data)


if __name__ == "__main__":
    unittest.main()
