"""Check the extracted Debian payload without installing or starting real services."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

PACKAGE = Path(sys.argv.pop(1)).resolve()
ROOT = Path(__file__).resolve().parents[1]


class DebianTests(unittest.TestCase):
    def test_payload_and_runtime(self):
        version = (ROOT / 'VERSION').read_text().strip()
        architecture = subprocess.check_output(['dpkg-deb', '-f', str(PACKAGE), 'Architecture'], text=True).strip()
        self.assertIn(architecture, ['amd64', 'arm64'])
        self.assertEqual(PACKAGE.name, f'micoultra-agent_{version}_{architecture}.deb')
        self.assertNotIn('~', PACKAGE.name)
        metadata_version = subprocess.check_output(['dpkg-deb', '-f', str(PACKAGE), 'Version'], text=True).strip()
        self.assertEqual(metadata_version, version.replace('-', '~', 1))
        with tempfile.TemporaryDirectory(prefix='mico-deb-check-') as temp:
            root = Path(temp)
            subprocess.run(['dpkg-deb', '-x', str(PACKAGE), str(root)], check=True)
            subprocess.run(['dpkg-deb', '-e', str(PACKAGE), str(root / 'control')], check=True)
            payload = root / 'usr/lib/micoultra'
            executable = payload / 'bin/micoultra-agent'
            config = payload / 'config/example.json'
            machine = {'amd64': 62, 'arm64': 183}[architecture]
            for binary in [executable, *list((payload / 'lib').glob('*.so*'))]:
                header = binary.read_bytes()[:20]
                self.assertEqual(header[:6], b'\x7fELF\x02\x01', str(binary))
                self.assertEqual(int.from_bytes(header[18:20], 'little'), machine, str(binary))
            for arguments in [['--help'], ['--config', str(config), '--check-config'],
                              ['--config', str(config), '--offline', '--run-for-ms', '20']]:
                result = subprocess.run([str(executable), *arguments], cwd=payload,
                                        capture_output=True, text=True, timeout=5)
                self.assertEqual(result.returncode, 0, result.stderr)
            help_text = subprocess.check_output([str(executable), '--help'], text=True)
            self.assertIn((ROOT / 'VERSION').read_text().strip(), help_text)
            self.assertEqual(json.loads((payload / 'build-info.json').read_text())['presentation_protocol'], 1)
            for private in ['local.json', '*.keystore', '*.jks', '*.cpp', '*.a', '*.pyc']:
                self.assertFalse(list(root.rglob(private)), private)
            self.assertTrue((payload / 'web/server.py').is_file())
            self.assertTrue((root / 'usr/share/doc/micoultra-agent/INSTALL.md').is_file())
            for name in ['micoultra-agent.service', 'micoultra-web.service']:
                unit = (root / 'lib/systemd/system' / name).read_text()
                self.assertIn('User=micoultra', unit)
                self.assertIn('Restart=on-failure', unit)
                self.assertIn('Conflicts=', unit)
            for name in ['postinst', 'prerm', 'postrm']:
                subprocess.run(['sh', '-n', str(root / 'control' / name)], check=True)


if __name__ == '__main__':
    unittest.main()
