"""Run with python3 -B tests/packaging/windows_installer_tests.py."""

import hashlib
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
import unittest


installer = runpy.run_path(str(Path(__file__).resolve().parents[2] / "tools/build-windows-installer.py"))


class WindowsInstallerTests(unittest.TestCase):
    def setUp(self):
        self.directory = TemporaryDirectory(prefix="mdgui-installer-test-")
        self.addCleanup(self.directory.cleanup)
        self.bundle = Path(self.directory.name)
        for name in (
            "mdgui.exe", "mmdr.exe", "plugins/platforms/qwindows.dll",
            "licenses/mmdr-LICENSE.txt", "README.txt", "PE-IMPORTS.txt", "VERSION",
        ):
            path = self.bundle / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"0.2.0\n" if name == "VERSION" else b"fixture")
        hashes = []
        for path in sorted(self.bundle.rglob("*")):
            if path.is_file():
                digest = hashlib.sha256(path.read_bytes()).hexdigest()
                hashes.append(f"{digest}  {path.relative_to(self.bundle).as_posix()}")
        (self.bundle / "SHA256SUMS").write_text("\n".join(hashes) + "\n")

    def test_verified_bundle(self):
        self.assertEqual(len(installer["bundle_files"](self.bundle)), 8)
        self.assertEqual(installer["bundle_version"](self.bundle), "0.2.0")

    def test_changed_binary_is_rejected(self):
        (self.bundle / "mmdr.exe").write_bytes(b"corrupted")
        with self.assertRaisesRegex(ValueError, "Checksum mismatch"):
            installer["bundle_files"](self.bundle)

    def test_unlisted_file_is_rejected(self):
        (self.bundle / "personal.md").write_text("user document")
        with self.assertRaisesRegex(ValueError, "contents differ"):
            installer["bundle_files"](self.bundle)

    def test_mismatching_version_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "differs"):
            installer["bundle_version"](self.bundle, "0.1.0")

    def test_invalid_windows_versions_are_rejected(self):
        for version in ("0.2", "01.2.3", "1.2.65536", "1.2.3\nFile /r *"):
            with self.subTest(version=version):
                (self.bundle / "VERSION").write_text(version)
                with self.assertRaises(ValueError):
                    installer["bundle_version"](self.bundle)


if __name__ == "__main__":
    unittest.main()
