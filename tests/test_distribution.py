"""Install and move the CLI package; no source tree or loader overrides are required."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

BUILD = Path(sys.argv.pop(1)).resolve()
ROOT = Path(__file__).resolve().parents[1]


class DistributionTests(unittest.TestCase):
    def test_relocated_binary_package(self):
        """Bundled runtime libraries load after moving the package, with no source or secrets."""
        with tempfile.TemporaryDirectory(prefix='mico-runtime-') as directory:
            stage = Path(directory) / 'stage'
            relocated = Path(directory) / 'relocated package'
            result = subprocess.run(['cmake', '--install', str(BUILD), '--prefix', str(stage)],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            shutil.move(stage, relocated)
            executable = relocated / 'bin/micoultra-agent'
            config = relocated / 'config/example.json'
            environment = os.environ.copy()
            environment.pop('LD_LIBRARY_PATH', None)
            environment.pop('LD_PRELOAD', None)
            for args in [ ['--help'], ['--config', str(config), '--check-config'],
                          ['--config', str(config), '--offline', '--run-for-ms', '20'] ]:
                result = subprocess.run([str(executable), *args], env=environment,
                                        capture_output=True, text=True, timeout=10)
                self.assertEqual(result.returncode, 0, result.stderr)
            dynamic = subprocess.check_output(['readelf', '-d', str(executable)], text=True)
            runpath = '\n'.join(line for line in dynamic.splitlines() if 'RUNPATH' in line or 'RPATH' in line)
            self.assertIn('$ORIGIN/../lib', runpath)
            self.assertNotIn(str(ROOT), runpath)
            self.assertNotIn(str(BUILD), runpath)
            libraries = subprocess.check_output(['ldd', str(executable)], env=environment, text=True)
            self.assertNotIn('not found', libraries)
            self.assertNotIn('.deps/', libraries)
            for system_project_library in ('libssl.so', 'libcrypto.so', 'libz.so', 'libfmt.so'):
                self.assertNotIn(system_project_library, libraries)
            for line in libraries.splitlines():
                if any(name in line for name in ('libzenohc-', 'libspdlog-', 'libRBDyn-', 'libRBDynParsers-', 'libtinyxml2-', 'libyaml-cpp-')):
                    resolved = line.split(' => ', 1)[1].rsplit(' (', 1)[0].strip()
                    self.assertTrue(Path(resolved).resolve().is_relative_to((relocated / 'lib').resolve()), line)
            self.assertFalse(list(relocated.rglob('*.cpp')))
            self.assertFalse(list(relocated.rglob('*.a')))
            self.assertFalse(list(relocated.rglob('local.json')))
            self.assertFalse((relocated / 'src').exists())
            self.assertTrue((relocated / 'knowledge/content/project/mico-ultra-build.md').is_file())
            self.assertFalse(json.loads(config.read_text())['llm']['enabled'])


if __name__ == '__main__':
    unittest.main()
