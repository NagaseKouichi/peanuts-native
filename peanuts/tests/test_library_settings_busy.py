"""Settings › Library, against the sources: Free up space's row says that it deletes and takes no second tap (a second tap asked again and then
could not delete), and a firmware zip copied from a cloud app says how far the copy is (it said "Copying the firmware zip…" until the end)."""
import unittest
from pathlib import Path

SRC = Path(__file__).resolve().parents[2] / 'android/app/src/main/java/dev/peanuts/ui/LibrarySettings.java'


class Busy(unittest.TestCase):
    def setUp(self):
        self.src = SRC.read_text(encoding='utf-8')

    def test_free_up_space_row(self):
        free = self.src[self.src.index('static void freeUpSpace('):self.src.index('static void error(')]
        delete = free[free.index('"Delete", () -> {'):free.index('new Thread(() -> {')]
        self.assertIn('row[0].value("Deleting " + f.getName() + "…");', delete, 'the row says it deletes before the thread starts')
        self.assertIn('row[0].view.setEnabled(false);', delete, 'and takes no second tap')
        self.assertIn('box.row(row[0].view);', free)

    def test_firmware_copy_counts(self):
        copy = self.src[self.src.index('private static void pickedFirmwareZip('):self.src.index('private static String displayName(')]
        self.assertIn('long size = sizeOf(a, u);', copy)
        self.assertIn('if (now - shown >= 500) {', copy, 'twice a second, not for every MB')
        self.assertIn('"Copying the firmware zip, " + (total >> 20) + (size > 0 ? " of " + (size >> 20) : "") + " MB"', copy)
        self.assertIn('fontsState.startsWith("Copying the firmware zip")', copy, 'a late line never covers what came after the copy')
        self.assertIn('OpenableColumns.SIZE', self.src[self.src.index('private static long sizeOf('):])


if __name__ == '__main__':
    unittest.main()
