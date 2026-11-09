#!/usr/bin/env python3
"""Describe and checksum the exact public release files, never local credentials."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    args = parser.parse_args()
    version = (ROOT / 'VERSION').read_text().strip()
    directory = args.directory
    expected = {f'micoultra-agent_{version}_amd64.deb',
                f'micoultra-agent_{version}_arm64.deb',
                f'mico-expressions-{version}.apk', 'INSTALL.md'}
    if not expected.issubset({p.name for p in directory.iterdir()}):
        raise RuntimeError('Missing release payloads')
    revision = subprocess.check_output(['git', '-C', str(ROOT), 'rev-parse', 'HEAD'], text=True).strip()
    def digest(path):
        return hashlib.sha256(path.read_bytes()).hexdigest()
    payloads = sorted(p for p in directory.iterdir() if p.name not in ['SHA256SUMS', 'release-manifest.json'])
    if {p.name for p in payloads} != expected:
        raise RuntimeError('Unexpected release files')
    manifest = {'version': version, 'source_commit': revision, 'presentation_protocol': 1,
                'linux': {'architectures': ['amd64', 'arm64'], 'distribution': 'Ubuntu 22.04',
                          'debian_version': version.replace('-', '~', 1),
                          'adapters': ['RDK 2.1', 'AMR 1.0.0']},
                'android': {'min_sdk': 26, 'target_sdk': 32,
                            'signing_certificate_sha256': (ROOT / 'display/android/release-cert.sha256').read_text().strip(),
                            'version_code': int((ROOT / 'display/android/VERSION_CODE').read_text())},
                'files': {p.name: {'bytes': p.stat().st_size, 'sha256': digest(p)} for p in payloads}}
    (directory / 'release-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    files = sorted(p for p in directory.iterdir() if p.name != 'SHA256SUMS')
    (directory / 'SHA256SUMS').write_text(''.join(f'{digest(p)}  {p.name}\n' for p in files))


if __name__ == '__main__':
    main()
