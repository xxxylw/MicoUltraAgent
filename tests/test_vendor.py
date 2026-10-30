"""Dependency payload integrity checks; no package managers or network are used."""
import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('verify_vendor', ROOT / 'scripts/verify-vendor.py')
verifier = importlib.util.module_from_spec(spec)
spec.loader.exec_module(verifier)


class VendorTests(unittest.TestCase):
    def fixture(self, root):
        """Create a minimal distribution payload with a frozen checksum inventory."""
        package = root / 'example'
        package.mkdir()
        (package / 'VERSION').write_text('1.0\n')
        (package / 'LICENSE').write_text('Fixture license\n')
        (package / 'library.a').write_bytes(b'fixture library')
        (root / 'manifest.json').write_text(json.dumps({'format': 1, 'platform': 'fixture',
            'dependencies': [{'directory': 'example', 'version': '1.0'}]}))
        (root / 'SHA256SUMS').write_text(''.join(hashlib.sha256(p.read_bytes()).hexdigest() +
            '  ' + p.relative_to(root).as_posix() + '\n' for p in sorted(package.iterdir())))

    def test_checkout_payload(self):
        """The actual checked-in headers, archives and shared dependencies are complete."""
        verifier.verify(ROOT / 'vendor')

    def test_incomplete_or_changed_distribution_is_rejected(self):
        """Detect corruption, missing archives, unlisted files and version drift."""
        for change in ('corrupt', 'missing', 'extra', 'version', 'license'):
            with self.subTest(change=change), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                self.fixture(root)
                if change == 'corrupt': (root / 'example/library.a').write_bytes(b'corrupted')
                elif change == 'missing': (root / 'example/library.a').unlink()
                elif change == 'extra': (root / 'example/extra.a').write_bytes(b'unlisted')
                elif change == 'version': (root / 'example/VERSION').write_text('2.0\n')
                else: (root / 'example/LICENSE').unlink()
                with self.assertRaises((ValueError, OSError)):
                    verifier.verify(root)

    def test_unsafe_inventory_path_is_rejected(self):
        """An inventory must not name paths outside its distribution root."""
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.fixture(root)
            with (root / 'SHA256SUMS').open('a') as output:
                output.write('0' * 64 + '  ../outside\n')
            with self.assertRaises(ValueError):
                verifier.verify(root)


if __name__ == '__main__':
    unittest.main()
