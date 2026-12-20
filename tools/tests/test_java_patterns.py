"""Android's regular expressions read "[:" as a POSIX class and reject it; the PC's Java does not."""
from pathlib import Path
import re
import unittest

SOURCES = Path(__file__).resolve().parents[2] / "android/app/java"


class JavaPatternTest(unittest.TestCase):
    def test_no_character_class_starts_with_a_colon(self):
        found = []
        for path in sorted(SOURCES.rglob("*.java")):
            for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                code = line.split("//", 1)[0] if line.lstrip().startswith("//") else line
                if any("[:" in text for text in re.findall(r'"((?:[^"\\]|\\.)*)"', code)):
                    found.append(f"{path.name}:{number}")
        self.assertEqual(found, [])


if __name__ == "__main__":
    unittest.main()
