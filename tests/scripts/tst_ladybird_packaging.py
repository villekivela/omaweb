#!/usr/bin/env python3
"""What the Ladybird packages say about where they install and what they leave alone.

`omaweb-ladybird` is meant to sit beside `omaweb`: both installed, both running. That holds only
while neither package owns a path, a name or a package relation of the other's, and while the
engine's files stay under a directory of their own. A build of Ladybird takes hours, so the lines
that decide it are read instead of built.
"""

from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
PKGBUILD = (ROOT / "packaging" / "ladybird" / "PKGBUILD").read_text(encoding="utf-8")
DESKTOP = (ROOT / "packaging" / "ladybird" / "omaweb-ladybird.desktop").read_text(encoding="utf-8")
QT_PKGBUILD = (ROOT / "packaging" / "PKGBUILD").read_text(encoding="utf-8")
QT_DESKTOP = (ROOT / "packaging" / "omaweb.desktop").read_text(encoding="utf-8")
README = (ROOT / "README.md").read_text(encoding="utf-8")
PIN = (ROOT / "third_party" / "content-blocker" / "LADYBIRD_REVISION").read_text(encoding="utf-8")


def array(text: str, name: str) -> list[str]:
    body = re.search(rf"^{name}=\((.*?)\)", text, re.MULTILINE | re.DOTALL)
    if not body:
        raise AssertionError(f"no {name} array")
    return re.findall(r"'([^']+)'", body.group(1))


def entry(text: str, key: str) -> str:
    found = re.search(rf"^{key}=(.*)$", text, re.MULTILINE)
    if not found:
        raise AssertionError(f"no {key} line")
    return found.group(1)


class LadybirdPackaging(unittest.TestCase):
    def test_one_build_makes_the_engine_and_the_browser(self):
        self.assertEqual(array(PKGBUILD, "pkgname"), ["omaweb-ladybird-engine", "omaweb-ladybird"])

    def test_the_engine_installs_under_a_directory_of_its_own(self):
        self.assertIn("/usr/lib/omaweb-ladybird", PKGBUILD)
        self.assertNotIn("/usr/lib/omaweb\n", PKGBUILD)
        self.assertNotIn("/usr/lib/omaweb/", PKGBUILD)

    def test_the_engine_is_built_from_the_pinned_revision(self):
        self.assertIn("2026.47.7", PKGBUILD)
        self.assertRegex(PIN.strip(), r"^[0-9a-f]{40}$")

    def test_the_browser_needs_its_engine_and_not_the_qt_one(self):
        browser = PKGBUILD[PKGBUILD.index("package_omaweb-ladybird()") :]
        self.assertIn("omaweb-ladybird-engine=$pkgver", browser)
        self.assertNotIn("omaweb-qtwebengine", browser)

    def test_neither_package_conflicts_with_or_replaces_omaweb(self):
        for relation in ("conflicts", "provides", "replaces"):
            for found in re.findall(rf"{relation}=\(([^)]*)\)", PKGBUILD):
                self.assertNotRegex(found, r"'omaweb(-git|-cli(-git)?)?'", relation)

    def test_the_launcher_entry_is_its_own_and_says_experimental(self):
        self.assertEqual(entry(DESKTOP, "Name"), "Omaweb (Ladybird, experimental)")
        self.assertEqual(entry(DESKTOP, "Comment"), "Experimental Omaweb on the Ladybird engine")
        self.assertEqual(entry(DESKTOP, "Exec"), "omaweb-ladybird %u")
        self.assertEqual(entry(DESKTOP, "StartupWMClass"), "omaweb-ladybird")
        self.assertNotEqual(entry(DESKTOP, "Icon"), entry(QT_DESKTOP, "Icon"))
        # It is not offered as the default browser: the Qt one is.
        self.assertNotIn("x-scheme-handler/http", DESKTOP)

    def test_the_readme_documents_how_to_install_it(self):
        self.assertIn("--ladybird", README)
        self.assertIn("omaweb-ladybird", README)

    def test_the_qt_package_knows_nothing_of_it(self):
        self.assertNotIn("ladybird", QT_PKGBUILD.lower())


if __name__ == "__main__":
    unittest.main()
